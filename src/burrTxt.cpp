/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */

#include "lib/puzzle.h"
#include "lib/puzzlecad.h"
#include "lib/problem.h"
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <optional>
#include "lib/assembler.h"
#include "lib/assembly.h"
#include "lib/disassembler.h"
#include "lib/disassembler_0.h"
#include "lib/disassemblerpool.h"
#include "lib/disassembly.h"
#include "lib/print.h"
#include "lib/rotationtables.h"
#include "lib/voxel.h"
#include "lib/solution.h"
#include <stdexcept>
#include "tools/xml.h"
#include "tools/gzstream.h"
#include "tools/envvars.h"
#include "tools/cliargs.h"

#include <stdio.h>
#include <stdlib.h>

#include <fstream>
#include <iostream>
#include <atomic>

using namespace std;

bool disassemble;
bool allProblems;
bool printDisassemble;
bool printSolutions;
bool quiet;
bool rotationMoves;
bool reportPlay;
/* what the command line chooses; resolved against the environment and the
 * defaults once the arguments are read */
solverConfig_t solverConfig;
/* -m: the model of the pieces, in place of what the puzzle file stores */
std::optional<rotationGeometry::model_t> cliModel;
/* -w: the file the solved puzzle is written to, nullptr without it */
const char * writeFile = nullptr;
/* --v3: -w writes the v3 format whatever the puzzle holds */
bool writeV3 = false;
solverSettings_t settings;

std::unique_ptr<disassembler_c> d;

/* with -P, the play a disassembly with turns needs; this also replaces
 * the turns' paths by those with the most room (see optimizeTurns). Slow:
 * only when the play is printed or stored (used) */
static std::optional<turnPlay_t> measurePlay(separation_c * da, const assembly_c * a, const problem_c & problem, bool used) {
  if (!reportPlay || !used || !da->sumRotations())
    return std::nullopt;
  return optimizeTurns(da, a, problem, settings.rotation);
}

/* the level line, with the number of rotation moves when there are any,
 * and the play measurePlay found */
static void printLevel(const std::string & level, const separation_c * da, const std::optional<turnPlay_t> & play) {
  unsigned int rotations = da->sumRotations();
  if (!rotations) {
    printf("level: %s\n", level.c_str());
    return;
  }
  printf("level: %s, %u rotation%s", level.c_str(), rotations, rotations == 1 ? "" : "s");
  if (play) {
    if (play->failed)
      printf(", a turn needs more play than the planner tries");
    else
      printf(", works at play %.4f, not below %.4f", play->upper, play->lower);
    if (play->bevelFailed)
      printf("; at this play no bevel makes every turn");
    else
      printf("; at this play it works with bevel %.4f, not below %.4f", play->bevelUpper, play->bevelLower);
  }
  printf("\n");
}

/* -w: keep the measured play with the solution, at the problem's bevel,
 * and the bevel at its play */
static void keepPlay(solution_c * s, const std::optional<turnPlay_t> & play, const problem_c & problem) {
  if (play && !play->failed) {
    const rotationGeometry::model_t model = rotationSettingsFor(problem, settings.rotation).model;
    solutionPlay_t p{ play->upper, play->lower, model.chamfer };
    if (!play->bevelFailed) {
      p.hasBevel = true;
      p.bevelUpper = play->bevelUpper;
      p.bevelLower = play->bevelLower;
      p.bevelPlay = model.play;
    }
    s->setPlay(p);
  }
}

/* the rotation context for -R, nullptr without it: then no rotation code runs */
static std::shared_ptr<rotationContext_c> rotationContext(const problem_c & problem) {
  if (!rotationMoves)
    return nullptr;
  auto context = rotationContextFor(problem, settings.rotation);
  if (!context && settings.rotation.mode != ROTATION_OFF)
    cerr << "rotation moves are only available for cube grids, ignoring -R\n";
  return context;
}

/* say so when limits made the search skip rotation moves */
static void reportSkippedRotations(const rotationContext_c * context) {
  if (!context)
    return;
  if (context->getSkipped() & rotationContext_c::SKIP_RADIUS)
    cerr << "note: turns about pivots more than " << context->radius()
         << " cells from a turning cube were not checked (the reach of the rotation tables),\n"
            "      so turns of pieces that have slid far out may have been missed\n";
  if (context->getSkipped() & rotationContext_c::SKIP_PLANNER)
    cerr << "note: the planner left some turns undecided, which may have been missed\n";
  if (context->getSkipped() & rotationContext_c::SKIP_PIECES)
    cerr << "note: rotation moves were not considered in (sub)problems of more than 32 pieces\n";
  if (context->getSkipped() & rotationContext_c::SKIP_GROUPS)
    cerr << "note: with very many loosely blocked pieces, turns of several groups together were not tried\n";

  /* BURRTOOLS_ROT_STATS=1: how the turns were decided (benchmarking) */
  if (settings.rotation.stats) {
    const rotationContext_c::stats_t st = context->getStats();
    fprintf(stderr, "rotation stats: candidates %llu family %llu gate %llu planned %llu possible %llu impossible %llu "
            "undecided %llu planner %.3f s impossible %.3f s worst %.3f s\n",
            (unsigned long long)st.candidates, (unsigned long long)st.family, (unsigned long long)st.gate,
            (unsigned long long)st.planned, (unsigned long long)st.possible, (unsigned long long)st.impossible,
            (unsigned long long)st.undecided, st.plannerSeconds, st.impossibleSeconds, st.worstSeconds);
  }
}

class asm_cb : public assembler_cb {

public:

  std::atomic<int> Assemblies{0};
  std::atomic<int> Solutions{0};
  int pn;
  problem_c * puzzle;
  std::unique_ptr<disassemblerPool_c> pool;

  explicit asm_cb(problem_c * p) : pn(p->getNumberOfPieces()), puzzle(p) {
    if (disassemble) {
      pool = std::make_unique<disassemblerPool_c>(
        *p,
        settings,
        [this](uint64_t /*seqNo*/, std::unique_ptr<assembly_c> a, std::unique_ptr<separation_c> da) {
          if (da) {
            Solutions++;
            const std::optional<turnPlay_t> play = measurePlay(da.get(), a.get(), *puzzle, !quiet || allProblems || writeFile);

            if (printSolutions)
              print(a.get(), puzzle);

            if (!quiet || allProblems)
            {
              printLevel(da->movesText(), da.get(), play);
            }

            if (printDisassemble)
              print(da.get(), a.get(), puzzle);

            if (writeFile) {
              /* added, then counted, as the GUI's solve thread does */
              auto guard = puzzle->lockSolutions();
              puzzle->addSolution(a.release(), da.release());
              keepPlay(puzzle->getSavedSolution(puzzle->getNumberOfSavedSolutions() - 1), play, *puzzle);
              puzzle->incNumSolutions();
            }
          }
          if (writeFile)
            puzzle->incNumAssemblies();
        },
        rotationContext(*p)
      );
    }
  }

  bool assembly(std::unique_ptr<assembly_c> a) override {

    Assemblies++;

    if (disassemble) {
      pool->submit(std::move(a));
    } else {
      if (printSolutions)
        print(a.get(), puzzle);
      if (writeFile) {
        puzzle->addSolution(a.release());
        puzzle->incNumAssemblies();
      }
    }

    return true;
  }

  void finish() {
    if (pool)
      pool->finish();
  }
};

void exportUsage(std::ostream & out) {
  out << "burrTxt export puzzlecad [options] <file>\n\n";
  out << "  file: puzzle file (.xmpuzzle), compressed or not; \"-\" reads from standard input\n\n";
  out << "  -h, --help         this help\n";
  out << "  -o, --output file  output .scad file (default: <input-stem>.scad, or \"-\" for stdout)\n";
  out << "  -p, --problem n    export parts of 1-based problem n (default when puzzle has problems: 1)\n";
  out << "  --non-result       export all non-result shapes (default when puzzle has no problems)\n";
  out << "  --shape n          export single 1-based shape n\n";
  out << "  --no-duplicates    emit each part once even if problem count > 1\n";
  out << "  --scale mm         override $burr_scale (default: auto)\n";
  out << "  --inset mm         override $burr_inset (default: rotation model if set, else omit)\n";
  out << "  --bevel mm         override $burr_bevel (default: rotation model if set, else omit)\n";
  out << "  --no-auto-layout   set $auto_layout = false (bricks only)\n";
  out << "  --unit-beveled     set $unit_beveled = true\n";
  out << "  --detached-joints  set $detached_joints = true\n";
  out << "  --header file      custom header file replacing generated parameters\n";
}

static bool parsePositiveUintArg(const char * s, unsigned int & out) {
  if (!s || s[0] == '\0') return false;
  const char * end = s + strlen(s);
  unsigned int val = 0;
  auto [ptr, ec] = std::from_chars(s, end, val);
  if (ec != std::errc{} || ptr != end || val == 0)
    return false;
  out = val;
  return true;
}

static int runExport(int argc, char * argv[]) {
  if (argc == 0) {
    cerr << "No export format given (supported: puzzlecad)\n";
    exportUsage(cerr);
    return 2;
  }

  if (strcmp(argv[0], "-h") == 0 || strcmp(argv[0], "--help") == 0) {
    exportUsage(cout);
    return 0;
  }

  if (strcmp(argv[0], "puzzlecad") != 0) {
    cerr << "Unknown export format: " << argv[0] << " (supported: puzzlecad)\n";
    exportUsage(cerr);
    return 2;
  }

  puzzlecadOptions_t opts;
  bool selectionExplicit = false;
  std::string outputPath;
  std::string inputPath;
  std::string headerPath;

  for (int i = 1; i < argc; i++) {
    const char * a = argv[i];
    if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
      exportUsage(cout);
      return 0;
    } else if (strcmp(a, "-o") == 0 || strcmp(a, "--output") == 0) {
      if (i + 1 >= argc) { cerr << a << " requires a file path\n"; return 2; }
      outputPath = argv[++i];
    } else if (strcmp(a, "-p") == 0 || strcmp(a, "--problem") == 0) {
      unsigned int n = 0;
      if (i + 1 >= argc || !parsePositiveUintArg(argv[i + 1], n)) {
        cerr << a << " requires a positive 1-based problem number\n";
        return 2;
      }
      i++;
      opts.selection = puzzlecadOptions_t::SelectionMode::Problem;
      opts.problemIndex = n - 1;
      selectionExplicit = true;
    } else if (strcmp(a, "--non-result") == 0) {
      opts.selection = puzzlecadOptions_t::SelectionMode::NonResultShapes;
      selectionExplicit = true;
    } else if (strcmp(a, "--shape") == 0) {
      unsigned int n = 0;
      if (i + 1 >= argc || !parsePositiveUintArg(argv[i + 1], n)) {
        cerr << a << " requires a positive 1-based shape number\n";
        return 2;
      }
      i++;
      opts.selection = puzzlecadOptions_t::SelectionMode::SingleShape;
      opts.shapeIndex = n - 1;
      selectionExplicit = true;
    } else if (strcmp(a, "--no-duplicates") == 0) {
      opts.includeDuplicates = false;
    } else if (strcmp(a, "--scale") == 0) {
      double v = 0;
      if (i + 1 >= argc || !parsePuzzleCadNumber(argv[i + 1], v) || v <= 0.0) {
        cerr << "--scale requires a positive number\n";
        return 2;
      }
      i++;
      opts.burrScale = v;
    } else if (strcmp(a, "--inset") == 0) {
      double v = 0;
      if (i + 1 >= argc || !parsePuzzleCadNumber(argv[i + 1], v)) {
        cerr << "--inset requires a number\n";
        return 2;
      }
      i++;
      opts.burrInset = v;
    } else if (strcmp(a, "--bevel") == 0) {
      double v = 0;
      if (i + 1 >= argc || !parsePuzzleCadNumber(argv[i + 1], v) || v < 0.0) {
        cerr << "--bevel requires a non-negative number\n";
        return 2;
      }
      i++;
      opts.burrBevel = v;
    } else if (strcmp(a, "--no-auto-layout") == 0) {
      opts.autoLayout = false;
    } else if (strcmp(a, "--unit-beveled") == 0) {
      opts.unitBeveled = true;
    } else if (strcmp(a, "--detached-joints") == 0) {
      opts.detachedJoints = true;
    } else if (strcmp(a, "--header") == 0) {
      if (i + 1 >= argc) { cerr << "--header requires a file path\n"; return 2; }
      headerPath = argv[++i];
    } else if (a[0] == '-' && a[1] != '\0') {
      cerr << "Unknown option: " << a << "\n";
      return 2;
    } else if (inputPath.empty()) {
      inputPath = a;
    } else {
      cerr << "Unexpected argument: " << a << "\n";
      return 2;
    }
  }

  if (inputPath.empty()) {
    cerr << "No input puzzle file specified\n";
    exportUsage(cerr);
    return 2;
  }

  if (!headerPath.empty()) {
    ifstream hfs(headerPath);
    if (!hfs) {
      cerr << "Could not open header file: " << headerPath << "\n";
      return 2;
    }
    opts.customHeader.assign((std::istreambuf_iterator<char>(hfs)), std::istreambuf_iterator<char>());
  }

  std::unique_ptr<puzzle_c> puzzle;
  std::string sourceName;
  try {
    if (inputPath == "-") {
      std::string stdinError;
      bool damaged = false;
      auto str = btcli::openStdin(stdinError, damaged);
      if (!str) {
        cerr << "Could not load puzzle from stdin" << (stdinError.empty() ? "" : ": " + stdinError) << "\n";
        return 2;
      }
      puzzle = puzzle_c::load(*str);
    } else {
      puzzle = puzzle_c::load(inputPath);
      sourceName = std::filesystem::path(inputPath).filename().string();
    }
  } catch (const std::exception & e) {
    cerr << "Could not load puzzle: " << e.what() << "\n";
    return 2;
  }

  if (!selectionExplicit) {
    opts.selection = puzzle->getNumberOfProblems() > 0
        ? puzzlecadOptions_t::SelectionMode::Problem
        : puzzlecadOptions_t::SelectionMode::NonResultShapes;
  }

  try {
    if (outputPath == "-" || (outputPath.empty() && inputPath == "-")) {
      exportPuzzleCad(*puzzle, opts, cout, sourceName);
    } else {
      const std::filesystem::path outFile = outputPath.empty()
          ? std::filesystem::path(std::filesystem::path(inputPath).stem().string() + ".scad")
          : std::filesystem::path(outputPath);
      std::error_code ec;
      if (inputPath != "-" && std::filesystem::equivalent(inputPath, outFile, ec)) {
        cerr << "The output would replace the puzzle file: " << outFile.string() << "\n";
        return 2;
      }
      const puzzlecadResult_t res = exportPuzzleCad(*puzzle, opts, outFile, sourceName);
      cerr << "Exported " << res.exportedPieces << " piece(s) to " << outFile.string() << "\n";
    }
  } catch (const std::exception & e) {
    cerr << "Export failed: " << e.what() << "\n";
    return 1;
  }

  return 0;
}

/* The usage; with full (-h, --help) the environment variables too, which
 * a wrong command line would only scroll the usage away with. */
void usage(bool full = false) {

  cout << "burrTxt [options] [file] [options]\n";
  cout << "burrTxt export puzzlecad [options] <file>\n\n";
  cout << "  file: puzzle file with the puzzle definition to solve, compressed or\n";
  cout << "        not; \"-\" or no file at all reads it from standard input\n\n";
  cout << "  -h, --help  this help, with the environment variables\n";
  cout << "  -d    try to disassemble and only print solutions that do disassemble\n";
  cout << "  -p    print the disassembly plan\n";
  cout << "  -r    reduce the placements bevore starting to solve the puzzle\n";
  cout << "  -R [fast|balanced|slow]  with -d or -x: also allow pieces to turn by 90 degrees\n";
  cout << "        (cube grids). Every mode takes only turns proven at the model's play:\n";
  cout << "          fast      the fixed paths only\n";
  cout << "          balanced  (without a mode, unless BURRTOOLS_ROT_MODE says otherwise) also\n";
  cout << "                    plans turns the fixed paths make with more play\n";
  cout << "          slow      also plans every other turn whose end pose is free; can take\n";
  cout << "                    long, and up to about 1 GB of memory\n";
  cout << "  -m play,bevel  physical model for -R, in cube sizes, for every problem, in place of\n";
  cout << "        the one it stores (else 0.02,0.05; -P measures what a disassembly needs):\n";
  cout << "        gap between cubes, length a 45 degree bevel cuts\n";
  cout << "        off each face; from puzzlecad's $burr_inset i, $burr_bevel b, $burr_scale s:\n";
  cout << "        play 2 i / s, bevel b / (1.414 s). Every cube is checked as a body of its own:\n";
  cout << "        a print that fuses a piece's cubes can miss a certified turn by up to about\n";
  cout << "        play / 2 at its joints, unless the joints are beveled too\n";
  cout << "  -P    with -R: print the play each disassembly needs, and the bevel at the model's play,\n";
  cout << "        with optimized turn paths: it works at the upper value, no motion the planner\n";
  cout << "        tries works below the lower\n";
  cout << "  -w file  write the puzzle to file: the solutions found (or with -x, those\n";
  cout << "        disassembled again), the model they are for and with -P the measured play\n";
  cout << "  --v3  with -w: write the v3 file format (else v3 only when the puzzle has turns\n";
  cout << "        or measured play, which only v3 keeps)\n";
  cout << "  -s    print the assemby\n";
  cout << "  -q    be quiet and only print statistics\n";
  cout << "  -n    don't print a newline at the end of the line\n";
  cout << "  -o n  select the problem to solve\n";
  cout << "  -o all solves all problems in file\n";
  cout << "  -t n  set number of worker threads for solver (without -t or with 0: BURRTOOLS_THREADS, else all cores)\n";
  cout << "  -x    only redisassemble the given solutions\n";
  cout << "  -a    ask for information about the current puzzle, the next letters must be:\n";
  cout << "     s0 print solutions with the only the used pieces\n";
  cout << "     s1 print solutions including the assemblies\n";
  cout << "     c  print comment\n";
  if (full)
    btenv::print(cout, { btenv::Scope::Solver });
}

int main(int argv, char* args[]) {

  if (argv < 1) {
    usage();
    return 2;
  }

  if (argv >= 2 && strcmp(args[1], "export") == 0) {
    return runExport(argv - 2, args + 2);
  }

  if (btcli::wantsHelp(argv, args)) {
    usage(true);
    return 0;
  }

  int state = 0;
  disassemble = false;
  allProblems = false;
  printDisassemble = false;
  printSolutions = false;
  quiet = false;
  rotationMoves = false;
  reportPlay = false;
  bool turnOptions = false;   // -m or -P, which act on rotation moves
  bool assemble = true;
  unsigned int problem = 0;
  unsigned int firstProblem = 0;
  unsigned int lastProblem = 0;
  int filenumber = 0;
  bool reduce = false;
  bool newline = true;
  bool ask = false;
  enum {
    W_NUM_SOLUTIONS,
    W_SOLUTION_PIECES,
    W_SOLUTION_ASSM,
    W_COMMENT
  } what = W_COMMENT;

  for(int i = 1; i < argv; i++) {

    switch (state) {

    case 0:

      if (strcmp(args[i], "-d") == 0)
        disassemble = true;
      else if (strcmp(args[i], "-p") == 0)
        printDisassemble = true;
      else if (strcmp(args[i], "-s") == 0)
        printSolutions = true;
      else if (strcmp(args[i], "-r") == 0)
        reduce = true;
      else if (strcmp(args[i], "-R") == 0) {
        rotationMoves = true;
        /* an optional mode; without one BURRTOOLS_ROT_MODE, else balanced */
        if (i+1 < argv) {
          const std::optional<rotationMode_e> mode = rotationModeFromName(args[i+1]);
          if (mode) {
            solverConfig.rotation.mode = *mode;
            i++;
          }
        }
      }
      else if (strcmp(args[i], "-P") == 0)
        reportPlay = turnOptions = true;
      else if (strcmp(args[i], "-m") == 0) {
        double play, chamfer;
        char rest;
        if (i+1 >= argv || sscanf(args[i+1], "%lf,%lf%c", &play, &chamfer, &rest) != 2 ||
            !problem_c::validRotationModel({ play, chamfer })) {
          cout << "-m requires play,bevel with 0.001 <= play < 1 and the bevel below half a cube\n";
          return 1;
        }
        cliModel = rotationGeometry::model_t{ play, chamfer };
        turnOptions = true;
        i++;
      }
      else if (strcmp(args[i], "-n") == 0)
        newline = false;
      else if (strcmp(args[i], "-w") == 0) {
        if (i+1 >= argv) {
          cout << "-w requires a file name\n";
          return 1;
        }
        writeFile = args[++i];
      }
      else if (strcmp(args[i], "--v3") == 0)
        writeV3 = true;
      else if (strcmp(args[i], "-x") == 0)
        assemble = false;
      else if (strcmp(args[i], "-t") == 0) {
        /* args[argv] is the null terminator, so the bound has to be checked
         * before dereferencing; strtol rather than atoi so that a negative or
         * non-numeric argument is rejected instead of wrapping to a huge
         * unsigned thread count
         */
        if (i+1 >= argv) {
          cout << "-t requires a numeric argument\n";
          return 1;
        }
        char * end = 0;
        long t = strtol(args[i+1], &end, 10);
        if ((end == args[i+1]) || (*end != '\0') || (t < 0) || (t > (long)solverConfig_t::maxThreads)) {
          cout << "-t requires a number from 0 to 4096\n";
          return 1;
        }
        /* 0 chooses nothing, as threads=0 in Python and the GUI */
        if (t > 0)
          solverConfig.threads = (unsigned int)t;
        i++;
      } else if (strcmp(args[i], "-o") == 0) {
        if (strcmp(args[i+1],"all")==0)
          allProblems = true;
        else
          problem = atoi(args[i+1]);
        i++;
      } else if (strcmp(args[i], "-q") == 0) {
        quiet = true;
        printDisassemble = false;
        printSolutions = false;
      } else if (strcmp(args[i], "-a") == 0) {

        ask = true;
        what = W_NUM_SOLUTIONS;

        if (strcmp(args[i+1], "s0") == 0)
          what = W_SOLUTION_PIECES;
        else if (strcmp(args[i+1], "s1") == 0)
          what = W_SOLUTION_ASSM;
        else if (strcmp(args[i+1], "c") == 0)
          what = W_COMMENT;
        else
        {
          usage();
          return 2;
        }

        i++;

      } else
        filenumber = i;

      break;
    }
  }

  if (writeV3 && !writeFile) {
    cout << "--v3 needs -w\n";
    return 1;
  }

  const char * file = filenumber ? args[filenumber] : nullptr;
  const bool fromStdin = btcli::solverReadsStdin(file);

  if (!file && !fromStdin) {
    usage();
    return 1;
  }

  if (turnOptions && !(rotationMoves && (disassemble || !assemble)))
    cerr << "note: -m and -P only act with -R and -d or -x, ignoring them\n";

  try {
    settings = solverConfig.resolve();
  } catch (const std::invalid_argument & e) {
    cerr << e.what() << "\n";
    return 1;
  }

  std::string stdinError;
  bool damaged = false;
  auto str = fromStdin ? btcli::openStdin(stdinError, damaged) : openGzFile(file);
  if (!str) {
    if (damaged) {
      cout << "could not load the puzzle: " << stdinError << "\n";
      return 2;
    }
    if (fromStdin) {
      cout << stdinError << "\n\n";
      usage();
      return 1;
    }
    printf("could not open input file \"%s\"\n", file);
    return 2;
  }
  std::unique_ptr<puzzle_c> loaded;

  try {
    loaded = puzzle_c::load(*str);
  }
  catch (const xmlParserException_c & e) {
    cout << "could not load the puzzle: " << e.what() << "\n";
    return 2;
  }

  puzzle_c & p = *loaded;
  /* -m: the pieces as they are, every problem's model, replacing the file's.
   * Only cubes turn, and no file keeps a model on another grid */
  if (cliModel && p.getGridType()->getType() != gridType_c::GT_BRICKS) {
    cerr << "-m: the pieces' play and bevel exist only on the cube grid\n";
    return 1;
  }
  if (cliModel)
    for (unsigned int i = 0; i < p.getNumberOfProblems(); i++)
      p.getProblem(i)->setRotationModel(*cliModel);

  if (ask) {

    switch (what) {
      case W_COMMENT:
        printf("%s\n", p.getComment().c_str());
        break;
      case W_NUM_SOLUTIONS:
        for (unsigned int i = 0; i < p.getNumberOfProblems(); i++)
          printf("number of solutions for problem %u: %lu\n", i, p.getProblem(i)->getNumSolutions());
        break;
      case W_SOLUTION_PIECES:
      case W_SOLUTION_ASSM:
        for (unsigned int i = 0; i < p.getNumberOfProblems(); i++) {
          printf("problem %u\n", i);
          for (unsigned int s = 0; s < p.getProblem(i)->getNumSolutions(); s++) {

            printf("%03u: ", s+1);
            const assembly_c * a = p.getProblem(i)->getSavedSolution(s)->getAssembly();

            unsigned int pnum = 0;

            for (unsigned int pie = 0; pie < p.getProblem(i)->getNumberOfParts(); pie++) {
              for (unsigned int pp = 0; pp < p.getProblem(i)->getPartMaximum(pie); pp++) {
                if (a->isPlaced(pnum)) {
                  printf("S%u ", p.getProblem(i)->getShapeIdOfPart(pie)+1);
                }
                pnum++;
              }
            }

            printf("\n");
            if (what == W_SOLUTION_ASSM)
              print(a, p.getProblem(i));
          }
        }


        break;

    }

    return 0;
  }

  /* not every space grid has a solver, and fewer still have a disassembler:
   * building one for such a grid fails on the missing movement cache inside
   * a worker, where nothing catches it */
  const unsigned int caps = p.getGridType()->getCapabilities();

  if (assemble && !(caps & gridType_c::CAP_ASSEMBLE)) {
    cout << "Sorry, this space grid doesn't have an assembler (yet)\n";
    return 2;
  }

  if ((disassemble || !assemble) && !(caps & gridType_c::CAP_DISASSEMBLE)) {
    cout << "Sorry, this space grid doesn't have a disassembler (yet)\n";
    if (assemble)
      cout << "drop -d to just assemble the puzzle\n";
    return 2;
  }

  if (allProblems)
    {
      firstProblem = 0;
      lastProblem = p.getNumberOfProblems();
    }
  else
    {
      firstProblem = problem;
      lastProblem = problem+1;
    }

  /* once, for every problem that checks turns (-d or -x) */
  bool defaultModel = false;
  for (unsigned int pr = firstProblem; pr < lastProblem && pr < p.getNumberOfProblems(); pr++)
    defaultModel = defaultModel || !p.getProblem(pr)->getRotationModel();
  if (rotationMoves && settings.rotation.mode != ROTATION_OFF && (disassemble || !assemble) && defaultModel)
    cerr << "note: turns are checked for the default play 0.02 and bevel 0.05: set the pieces' with -m\n";

  if (assemble) {

    for (unsigned int i = 0; i < p.getNumberOfShapes(); i++)
      p.getShape(i)->initHotspot();

    if (!quiet) {
      cout << " The puzzle:\n\n";
      print(&p);
    }




    for (unsigned int pr = firstProblem ; pr < lastProblem ; pr++) {

      problem_c * problem = p.getProblem(pr);

      if (writeFile) {
        /* the file says which pieces its disassemblies are for */
        const bool turns = rotationMoves && disassemble && settings.rotation.mode != ROTATION_OFF &&
            p.getGridType()->getType() == gridType_c::GT_BRICKS;
        if (turns)
          storeSolveRotationModel(*problem, settings.rotation);
        problem->removeAllSolutions();
        /* the file says whether other pieces can change what was found */
        problem->noteSolveRotationMode(turns ? settings.rotation.mode : ROTATION_OFF);
      }

      auto assm = p.getGridType()->findAssembler(*problem, settings);

      switch (assm->createMatrix(false, false, false)) {
      case assembler_c::ERR_TOO_MANY_UNITS:
        printf("%i units too many for the result shape\n", assm->getErrorsParam());
        return 0;
      case assembler_c::ERR_TOO_FEW_UNITS:
        printf("%i units too few for the result shape\n", assm->getErrorsParam());
        return 0;
      case assembler_c::ERR_CAN_NOT_PLACE:
        printf("Piece %i can be place nowhere in the result shape\n", assm->getErrorsParam());
        return 0;
      case assembler_c::ERR_NONE:
        /* no error case */
        break;
      case assembler_c::ERR_PUZZLE_UNHANDABLE:
        printf("The puzzles contains features not yet supported by burrTxt\n");
        return 0;
      case assembler_c::ERR_CAN_NOT_RESTORE_VERSION:
      case assembler_c::ERR_CAN_NOT_RESTORE_SYNTAX:
      case assembler_c::ERR_CAN_NOT_RESTORE_INTERRUPTED:
      case assembler_c::ERR_CAN_NOT_START:
        /* all other errors should not occur (CAN_NOT_START is rejected at
         * run/setAssembler level, never by matrix creation) */
        printf("Oops internal error\n");
        return 0;
      }

      if (reduce) {
        if (!quiet)
          cout << "start reduce\n\n";
        assm->reduce();
        if (!quiet)
          cout << "finished reduce\n\n";
      }

      if (allProblems)
        cout << "problem: " << problem->getName() << endl;

      /* with -w the problem runs the assembler, so it is solving while the
       * solutions come in, and solved after */
      assembler_c * run = assm.get();
      if (writeFile) {
        problem->setAssembler(std::move(assm));
        run = problem->getAssembler();
      }

      asm_cb a(problem);

      run->assemble(&a);
      a.finish();
      if (a.pool)
        reportSkippedRotations(a.pool->getRotationContext());

      cout << a.Assemblies.load() << " assemblies and " << a.Solutions.load() << " solutions found with " << run->getIterations() << " iterations ";
      if (writeFile)
        problem->finishedSolving();

      if (newline)
        cout << endl;
    }
  } else {

    for (unsigned int pr = firstProblem ; pr < lastProblem; pr ++) {

      problem_c * problem = p.getProblem(pr);
      auto context = rotationContext(*problem);
      /* as when assembling: with -w the file says which pieces its
       * disassemblies are for */
      if (context && writeFile)
        storeSolveRotationModel(*problem, settings.rotation);

      d = std::make_unique<disassembler_0_c>(*problem, settings, context);

      for (unsigned int sol = 0; sol < problem->getNumberOfSavedSolutions(); sol++) {

        solution_c * solution = problem->getSavedSolution(sol);
        if (solution->getAssembly()) {

          auto da = d->disassemble(solution->getAssembly());

          /* no longer comes apart: the old disassembly was for other pieces
           * or other moves, and goes */
          if (!da && writeFile)
            solution->setDisassembly(std::unique_ptr<separation_c>());

          if (da) {
            const std::optional<turnPlay_t> play = measurePlay(da.get(), solution->getAssembly(), *problem, !quiet || writeFile);

            if (printSolutions)
              print(solution->getAssembly(), problem);

            if (!quiet)
              printLevel(std::to_string(da->getMoves()), da.get(), play);

            if (printDisassemble)
              print(da.get(), solution->getAssembly(), problem);

            if (writeFile) {
              solution->setDisassembly(std::move(da));
              keepPlay(solution, play, *problem);
            }
          }
        }
      }

      d.reset();
      reportSkippedRotations(context.get());
    }
  }

  if (writeFile) {
    try {
      p.save(writeFile, writeV3 ? puzzleSaveFormat_e::V3 : puzzleSaveFormat_e::Auto);
    } catch (const std::exception & e) {
      cerr << e.what() << "\n";
      return 2;
    }
  }

  return 0;
}


