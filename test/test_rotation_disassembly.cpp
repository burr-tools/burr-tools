#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "test_helpers.h"
#include "turn_helpers.h"
#include "lib/assembler.h"
#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/converter.h"
#include "lib/disasmtomoves.h"
#include "lib/disassembler_0.h"
#include "lib/disassembly.h"
#include "lib/disassemblernode.h"
#include "lib/disassemblerpool.h"
#include "lib/movementanalysator.h"
#include "lib/symmetries.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationgeometry.h"
#include "lib/rotationtables.h"
#include "lib/solution.h"
#include "lib/solvethread.h"
#include "lib/voxel.h"
#include "tools/xml.h"

#include "../src/uicore/puzzlehistory.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <filesystem>
#include <future>
#include <map>
#include <mutex>
#include <numbers>
#include <memory>
#include <set>
#include <sstream>
#include <thread>
#include <tuple>
#include <vector>

using namespace rotationGeometry;

namespace {

/* the default settings (balanced), at play 0.081 with a bevel of 0.032
 * (PR #50's play, puzzlecad's bevel), which these tests were written for;
 * the default is the STL export's tight one, made for slides. Balanced's
 * gate reaches the planned turn of AAA_most_rotations (a gate of 0.02 more
 * play did not), so its disassembly has a planned path, which the replay
 * and animation tests then cover. */
rotationSettings_t withPlanner(void) {
  rotationSettings_t s = rotationSettings_t{};
  s.model = { 0.081, 0.032 };
  s.mode = ROTATION_BALANCED;
  return s;
}

/* the same in another mode */
rotationSettings_t inMode(rotationMode_e mode) {
  rotationSettings_t s = withPlanner();
  s.mode = mode;
  return s;
}

typedef std::tuple<int, int, int> key_t;

class collect_c : public assembler_cb {
  public:
    std::vector<std::unique_ptr<assembly_c>> assemblies;
    bool assembly(std::unique_ptr<assembly_c> a) override {
      assemblies.push_back(std::move(a));
      return true;
    }
};

std::vector<std::unique_ptr<assembly_c>> assembleAll(problem_c & problem) {
  std::unique_ptr<assembler_c> assm = problem.getPuzzle().getGridType()->findAssembler(problem, bttest::settings());
  REQUIRE(assm != nullptr);
  REQUIRE(assm->createMatrix(false) == assembler_c::ERR_NONE);
  collect_c cb;
  assm->assemble(&cb);
  return std::move(cb.assemblies);
}

/* Independent replay of a disassembly: rebuilds every piece's cells from the
 * recorded positions and orientations and checks each step geometrically. */
class replay_c {

  public:

    replay_c(const problem_c & p, const model_t & m) : problem(p), model(m) {
      for (unsigned int i = 0; i < p.getNumberOfParts(); i++)
        for (unsigned int j = 0; j < p.getPartMaximum(i); j++)
          shapes.push_back(p.getPartShape(i));
    }

    unsigned int rotations = 0;

    void check(const separation_c & s) {
      for (unsigned int k = 0; k <= s.getMoves(); k++) {
        const state_c * st = s.getState(k);
        REQUIRE(st->hasTrans());
        checkDisjoint(s, k);
        if (k > 0)
          checkStep(s, k);
      }
      if (s.getRemoved())
        check(*s.getRemoved());
      if (s.getLeft())
        check(*s.getLeft());
    }

  private:

    const problem_c & problem;
    model_t model;
    std::vector<const voxel_c *> shapes;

    std::vector<cell_t> cells(const separation_c & s, unsigned int k, unsigned int pc) {
      const state_c * st = s.getState(k);
      std::unique_ptr<voxel_c> v(problem.getPuzzle().getGridType()->getVoxel(*shapes[s.getPieceName(pc)]));
      REQUIRE(v->transform(st->getTrans(pc)));
      std::vector<cell_t> out;
      for (unsigned int z = 0; z < v->getZ(); z++)
        for (unsigned int y = 0; y < v->getY(); y++)
          for (unsigned int x = 0; x < v->getX(); x++)
            if (v->isFilled(x, y, z))
              out.push_back({ st->getX(pc) + (int)x - v->getHx(),
                              st->getY(pc) + (int)y - v->getHy(),
                              st->getZ(pc) + (int)z - v->getHz() });
      return out;
    }

    static std::set<key_t> keys(const std::vector<cell_t> & cs) {
      std::set<key_t> out;
      for (const cell_t & c : cs)
        out.insert({ c.x, c.y, c.z });
      return out;
    }

    void checkDisjoint(const separation_c & s, unsigned int k) {
      std::set<key_t> seen;
      for (unsigned int pc = 0; pc < s.getPieceNumber(); pc++) {
        if (s.getState(k)->pieceRemoved(pc))
          continue;
        for (const cell_t & c : cells(s, k, pc)) {
          INFO("state " << k << " piece " << s.getPieceName(pc));
          CHECK(seen.insert({ c.x, c.y, c.z }).second);
        }
      }
    }

    void checkStep(const separation_c & s, unsigned int k) {

      const state_c * prev = s.getState(k - 1);
      const state_c * st = s.getState(k);
      const stateRotation_t * r = st->getRotation();

      if (!r) {
        /* translations never turn a piece */
        for (unsigned int pc = 0; pc < s.getPieceNumber(); pc++)
          CHECK(st->getTrans(pc) == prev->getTrans(pc));
        return;
      }

      rotations++;
      int hx, hy, hz;
      if (r->axis == 0)      { hx = 0; hy = r->pivotU; hz = r->pivotV; }
      else if (r->axis == 1) { hx = r->pivotV; hy = 0; hz = r->pivotU; }
      else                   { hx = r->pivotU; hy = r->pivotV; hz = 0; }

      std::vector<cell_t> moving, stat;
      unsigned int turned = 0;
      for (unsigned int pc = 0; pc < s.getPieceNumber(); pc++) {
        INFO("rotation into state " << k << " piece " << s.getPieceName(pc));
        REQUIRE_FALSE(st->pieceRemoved(pc));
        std::vector<cell_t> before = cells(s, k - 1, pc);
        std::vector<cell_t> after = cells(s, k, pc);

        if (!r->turns(pc)) {
          /* not turning: stays exactly where it is */
          CHECK(st->getTrans(pc) == prev->getTrans(pc));
          CHECK(keys(after) == keys(before));
          stat.insert(stat.end(), before.begin(), before.end());
          continue;
        }

        /* turning: lands on its start cells turned about the pivot */
        turned++;
        std::vector<cell_t> expected;
        for (cell_t c : before) {
          int dx = 2 * c.x - hx, dy = 2 * c.y - hy, dz = 2 * c.z - hz;
          quarterTurn(&dx, &dy, &dz, r->axis, r->turnSense());
          REQUIRE((hx + dx) % 2 == 0);
          REQUIRE((hy + dy) % 2 == 0);
          REQUIRE((hz + dz) % 2 == 0);
          expected.push_back({ (hx + dx) / 2, (hy + dy) / 2, (hz + dz) / 2 });
        }
        CHECK(keys(after) == keys(expected));
        moving.insert(moving.end(), before.begin(), before.end());
      }
      CHECK(turned > 0);

      /* the recorded path is collision-free, decided by the checker itself
       * rather than through the tables the solver used; inverted, the other
       * pieces followed it */
      planarScene_c scene(r->inverse ? stat : moving, r->inverse ? moving : stat, r->axis, hx, hy, hz, model);
      CHECK(scene.certifyPath(makePath(r->path)) == PATH_CLEAR);
    }
};

/* AAA_most_rotations solved once for all sections below */
struct aaa_t {
  std::unique_ptr<puzzle_c> puzzle;
  std::vector<std::unique_ptr<assembly_c>> assemblies;
  std::unique_ptr<separation_c> withoutRotations, withRotations;
};

const aaa_t & aaa(void) {
  static const aaa_t result = [] {
    aaa_t r;
    r.puzzle = puzzle_c::load("examples/AAA_most_rotations.xmpuzzle");
    REQUIRE(r.puzzle != nullptr);
    problem_c & problem = *r.puzzle->getProblem(0);
    r.assemblies = assembleAll(problem);
    REQUIRE(r.assemblies.size() == 1);
    r.withoutRotations = disassembler_0_c(problem, bttest::settings()).disassemble(r.assemblies[0].get());
    r.withRotations = disassembler_0_c(problem, bttest::settings(), rotationContextFor(problem, withPlanner()))
                        .disassemble(r.assemblies[0].get());
    return r;
  }();
  return result;
}

/* AlPackino assembled once, and its tables for the default settings,
 * held for the whole run so that each case using them builds neither
 * again (a radius-7 table set is among the largest the cases need).
 * Whichever case comes first pays; neither depends on the other. */
struct alPackino_t {
  std::unique_ptr<puzzle_c> puzzle;
  std::vector<std::unique_ptr<assembly_c>> assemblies;
  std::shared_ptr<const rotationGeometry::rotationTables_c> tables;
};

const alPackino_t & alPackino(void) {
  static const alPackino_t result = [] {
    alPackino_t r;
    r.puzzle = puzzle_c::load("examples/AlPackino.xmpuzzle");
    REQUIRE(r.puzzle != nullptr);
    problem_c & problem = *r.puzzle->getProblem(0);
    r.assemblies = assembleAll(problem);
    REQUIRE(r.assemblies.size() == 1);
    r.tables = rotationTablesFor(problem, rotationSettings_t{});
    REQUIRE(r.tables != nullptr);
    return r;
  }();
  return result;
}

}

namespace {

/* a disassembly as text, for comparing two: the positions as the v2 file
 * has them and every state's orientations and turn */
void describeStates(const separation_c & s, std::ostream & out)
{
  for (unsigned int i = 0; i <= s.getMoves(); i++) {
    const state_c * st = s.getState(i);
    out << "\nstate";
    for (unsigned int p = 0; p < s.getPieceNumber(); p++) {
      out << " " << st->getX(p) << "," << st->getY(p) << "," << st->getZ(p);
      if (st->hasTrans())
        out << "@" << st->getTrans(p);
    }
    if (const stateRotation_t * r = st->getRotation()) {
      out << " turn " << r->axis << " " << r->pivotU << " " << r->pivotV << " " << r->path.sense
          << (r->inverse ? " inverse" : "");
      for (unsigned int p : r->pieces)
        out << " " << p;
      for (const auto & w : rotationGeometry::makePath(r->path))
        out << " " << w.theta << "/" << w.du << "/" << w.dv;
    }
  }
  for (const separation_c * c : { s.getRemoved(), s.getLeft() })
    if (c) {
      out << "\n(";
      describeStates(*c, out);
      out << ")";
    }
}

std::string disassemblyText(const separation_c * s)
{
  std::ostringstream out;
  if (s)
    describeStates(*s, out);
  return out.str();
}

}

TEST_CASE("rotation moves do not grow the search node", "[rotations][disasm]") {
  /* pivot and turning group live in what was alignment padding */
  if (sizeof(void *) == 8)
    CHECK(sizeof(disassemblerNode_c) == 48);
}

TEST_CASE("the planner copes with family tables larger than its relaxed ones", "[rotations][disasm]") {

  /* The cache serves a request from any tables of the same settings with
   * at least the requested radius, so a context can get family tables
   * larger than its relaxed ones. The search must then only turn cubes
   * both cover (it threw "cube outside the tables" before), and find what
   * it finds with tables of the problem's own radius. One more than the
   * problem's radius is enough for that: the search threw with it too,
   * and the tables' cost grows steeply with their radius. */
  auto puzzle = puzzle_c::load("examples/AAA_most_rotations.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  problem_c & problem = *puzzle->getProblem(0);
  const rotationSettings_t settings = withPlanner();
  const int radius = rotationRadiusFor(problem);

  releaseRotationTables();
  /* the relaxed tables are derived from the family's, at their radius,
   * unless the cache has them already: here at the problem's */
  rotationSettings_t relaxedSettings = settings;
  relaxedSettings.model.play = rotationGatePlay(settings.model);
  auto relaxed = sharedRotationTables(relaxedSettings, radius);
  auto larger = sharedRotationTables(settings, radius + 1);
  auto context = rotationContextFor(problem, settings);
  REQUIRE(context != nullptr);
  REQUIRE(context->tables().getRadius() > context->closureTables().getRadius());

  auto assemblies = assembleAll(problem);
  REQUIRE(assemblies.size() == 1);
  auto da = disassembler_0_c(problem, bttest::settings(), context).disassemble(assemblies[0].get());
  REQUIRE(da != nullptr);
  CHECK(da->movesText() == "2.3");

  releaseRotationTables();
}

TEST_CASE("AAA_most_rotations comes apart only with rotation moves", "[rotations][disasm]") {

  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const rotationSettings_t settings = withPlanner();

  /* translations alone cannot take it apart */
  CHECK(aaa().withoutRotations == nullptr);

  const separation_c * da = aaa().withRotations.get();
  REQUIRE(da != nullptr);

  /* the shortest disassembly the breadth-first search finds, with the
   * planner; changes when the default model, the path family or the
   * planner changes (2.4 with the compass family alone: the planner, like
   * the wide family, finds a turn that saves a move) */
  CHECK(da->movesText() == "2.3");
  CHECK(da->sumRotations() == 2);

  /* one of its turns is planned: what the replay below covers */
  {
    unsigned int planned = 0;
    std::vector<const separation_c *> todo = { da };
    while (!todo.empty()) {
      const separation_c * s = todo.back();
      todo.pop_back();
      for (unsigned int i = 0; i <= s->getMoves(); i++)
        if (s->getState(i)->getRotation() && s->getState(i)->getRotation()->path.kind == PATH_PLANNED)
          planned++;
      for (const separation_c * c : { s->getLeft(), s->getRemoved() })
        if (c)
          todo.push_back(c);
    }
    CHECK(planned >= 1);
  }

  SECTION("every step replays as a valid motion") {
    replay_c replay(problem, settings.model);
    replay.check(*da);
    CHECK(replay.rotations == da->sumRotations());
  }

  /* the puzzle with this solution, saved (as v3: only v3 keeps turns) */
  puzzle_c withTurn(aaa().puzzle.get());
  {
    problem_c & pr = *withTurn.getProblem(0);
    pr.setAssembler(std::unique_ptr<assembler_c>());
    pr.addSolution(new assembly_c(aaa().assemblies[0].get()), new separation_c(da));
    pr.finishedSolving();
  }
  std::ostringstream saved;
  withTurn.save(saved);
  const std::string file = saved.str();
  auto load = [](const std::string & text) {
    std::istringstream in(text);
    return puzzle_c::load(in);
  };

  SECTION("orientations and rotations survive saving and loading") {
    CHECK(withTurn.needsV3());
    CHECK(file.find("<puzzle version=\"2\">") != std::string::npos);
    CHECK(file.find("<puzzle version=\"3\">") != std::string::npos);
    CHECK(file.find("<rotation ") != std::string::npos);

    auto reloaded = load(file);
    REQUIRE(reloaded->getProblem(0)->getNumberOfSavedSolutions() == 1);
    const separation_c * back = reloaded->getProblem(0)->getSavedSolution(0)->getDisassembly();
    REQUIRE(back != nullptr);

    CHECK(back->movesText() == da->movesText());
    CHECK(back->sumRotations() == da->sumRotations());
    /* every position, orientation and turn, the polylines bit for bit */
    CHECK(disassemblyText(back) == disassemblyText(da));

    replay_c replay(problem, settings.model);
    replay.check(*back);
    CHECK(replay.rotations == da->sumRotations());

    /* and saved again it is the same file */
    std::ostringstream again;
    reloaded->save(again);
    CHECK(again.str() == file);

    /* a newer major version is refused, as is the unreleased <puzzle version="3"> */
    std::string v4 = file;
    v4.replace(v4.find("<puzzle version=\"3\">"), 23, "<puzzle version=\"4\">");
    CHECK_THROWS_AS(load(v4), xmlParserException_c);
    CHECK_THROWS_AS(load("<?xml version=\"1.0\"?>\n<puzzle version=\"3\"><gridType type=\"0\"/></puzzle>"),
                    xmlParserException_c);
  }

  /* the first <rotation>'s attribute `name` replaced by edit(its value) */
  using edit_t = std::string (*)(const std::string &);
  auto edited = [](std::string text, const std::string & name, edit_t edit) {
    const size_t turn = text.find("<rotation ");
    REQUIRE(turn != std::string::npos);
    const size_t at = text.find(" " + name + "=\"", turn);
    REQUIRE(at != std::string::npos);
    const size_t first = at + name.size() + 3, end = text.find('"', first);
    text.replace(first, end - first, edit(text.substr(first, end - first)));
    return text;
  };

  SECTION("a placement with a turn the grid does not have is rejected") {
    std::string bad = file;
    const size_t rot = bad.find(" rot=\"");
    REQUIRE(rot != std::string::npos);
    bad.replace(rot + 6, bad.find('"', rot + 6) - rot - 6, "z60");
    CHECK_THROWS_AS(load(bad), xmlParserException_c);
  }

  SECTION("a turn about an edge midpoint or naming a piece twice is rejected") {
    CHECK_NOTHROW(load(file));
    /* one coordinate half a cube off: an edge midpoint */
    const edit_t uOff = [](const std::string & v) {
      std::istringstream in(v);
      double u, w;
      in >> u >> w;
      std::ostringstream out;
      out << u + 0.5 << " " << w;
      return out.str();
    };
    const edit_t bothOff = [](const std::string & v) {
      std::istringstream in(v);
      double u, w;
      in >> u >> w;
      std::ostringstream out;
      out << u + 0.5 << " " << w + 0.5;
      return out.str();
    };
    CHECK_THROWS_AS(load(edited(file, "pivot", uOff)), xmlParserException_c);
    /* both off: a centre became a corner, still a pivot */
    CHECK_NOTHROW(load(edited(file, "pivot", bothOff)));
    /* the first listed piece once more */
    CHECK_THROWS_AS(load(edited(file, "pieces", [](const std::string & v) { return v + " " + v.substr(0, v.find(' ')); })),
                    xmlParserException_c);
  }
}

namespace {

/* Centres of a piece's cubes as the GUI draws them at the current step of
 * the animation: cube (x, y, z) spans [x, x+1], a turning piece is turned
 * about the pivot and shifted, exactly like voxelFrame_c's transform. */
std::vector<std::array<double, 3>> drawnCentres(disasmToMoves_c & anim, const problem_c & problem,
                                                const std::vector<const voxel_c *> & shapes, unsigned int p) {
  std::unique_ptr<voxel_c> v(problem.getPuzzle().getGridType()->getVoxel(*shapes[p]));
  REQUIRE(anim.getTrans(p) >= 0);
  REQUIRE(v->transform(anim.getTrans(p)));

  piecePositions_c::turn_t turn;
  bool turning = anim.getTurn(p, &turn);
  const double a = turning ? turn.angle * std::numbers::pi / 180 : 0;
  const int u = (turning && turn.axis == 0) ? 1 : (turning && turn.axis == 1) ? 2 : 0;
  const int w = (turning && turn.axis == 0) ? 2 : (turning && turn.axis == 1) ? 0 : 1;

  std::vector<std::array<double, 3>> out;
  for (unsigned int z = 0; z < v->getZ(); z++)
    for (unsigned int y = 0; y < v->getY(); y++)
      for (unsigned int x = 0; x < v->getX(); x++)
        if (v->isFilled(x, y, z)) {
          std::array<double, 3> c = { anim.getX(p) + (int)x - v->getHx() + 0.5,
                                      anim.getY(p) + (int)y - v->getHy() + 0.5,
                                      anim.getZ(p) + (int)z - v->getHz() + 0.5 };
          if (turning) {
            double du = c[u] - turn.pivot[u], dv = c[w] - turn.pivot[w];
            c[u] = turn.pivot[u] + du * std::cos(a) - dv * std::sin(a) + turn.shift[u];
            c[w] = turn.pivot[w] + du * std::sin(a) + dv * std::cos(a) + turn.shift[w];
          }
          out.push_back(c);
        }
  std::sort(out.begin(), out.end());
  return out;
}

bool sameCentres(std::vector<std::array<double, 3>> a, std::vector<std::array<double, 3>> b) {
  if (a.size() != b.size())
    return false;
  /* match each centre of a to a centre of b within a small tolerance */
  for (const auto & c : a) {
    auto it = std::find_if(b.begin(), b.end(), [&c](const std::array<double, 3> & d) {
      return std::fabs(c[0] - d[0]) < 1e-3 && std::fabs(c[1] - d[1]) < 1e-3 && std::fabs(c[2] - d[2]) < 1e-3;
    });
    if (it == b.end())
      return false;
    b.erase(it);
  }
  return true;
}

}

TEST_CASE("the animation traces every kind of turn about every axis, either way, from state to state", "[rotations][disasm]") {

  /* AAA_most_rotations turns about x only, and its paths are what its solve
   * found: hand-made turns cover the rest (test/turn_helpers.h) */
  const problem_c & problem = *aaa().puzzle->getProblem(0);
  std::vector<const voxel_c *> shapes;
  for (unsigned int i = 0; i < problem.getNumberOfParts(); i++)
    for (unsigned int j = 0; j < problem.getPartMaximum(i); j++)
      shapes.push_back(problem.getPartShape(i));

  const std::vector<bttest::turnCase_t> cases = bttest::everyTurn();
  CHECK(cases.size() == 3 * 2 * 2 * 5);
  for (const bttest::turnCase_t & c : cases) {
    INFO(c.name());
    auto sep = bttest::handTurn(problem, c);
    const stateRotation_t & r = *sep->getState(1)->getRotation();
    const int pu = r.pivotU, pv = r.pivotV;
    disasmToMoves_c anim(sep.get(), 20, problem.getNumberOfPieces());

    anim.setStep(0);
    const auto start = drawnCentres(anim, problem, shapes, 1);
    anim.setStep(1);
    const auto end = drawnCentres(anim, problem, shapes, 1);
    CHECK_FALSE(sameCentres(start, end));

    /* it starts where the piece is and ends where the next state has it */
    anim.setStep(1e-6f);
    CHECK(sameCentres(drawnCentres(anim, problem, shapes, 1), start));
    anim.setStep(1 - 1e-6f);
    CHECK(sameCentres(drawnCentres(anim, problem, shapes, 1), end));

    /* on the way: the start's cells turned by the path's pose about the
     * pivot, in the axis' plane (X -> (y, z), Y -> (z, x), Z -> (x, y)) */
    int hx, hy, hz;
    rotationGeometry::pivotOf(c.axis, pu, pv, &hx, &hy, &hz);
    const double pivot[3] = { hx / 2.0 + 0.5, hy / 2.0 + 0.5, hz / 2.0 + 0.5 };
    const unsigned int u = (c.axis + 1) % 3, v = (c.axis + 2) % 3;
    const rotationGeometry::path_t path = rotationGeometry::makePath(c.path);
    for (int k = 1; k < 20; k++) {
      INFO("at " << k << "/20");
      rotationGeometry::pose_t pose = rotationGeometry::poseAt(path, k / 20.0);
      if (c.inverse)
        pose = rotationGeometry::inversePose(pose);
      std::vector<std::array<double, 3>> want = start;
      for (auto & p : want) {
        const double du = p[u] - pivot[u], dv = p[v] - pivot[v];
        p[u] = pivot[u] + du * std::cos(pose.theta) - dv * std::sin(pose.theta) + pose.du;
        p[v] = pivot[v] + du * std::sin(pose.theta) + dv * std::cos(pose.theta) + pose.dv;
      }
      anim.setStep(k / 20.0f);
      CHECK(sameCentres(drawnCentres(anim, problem, shapes, 1), want));
    }
  }
}

TEST_CASE("a group that can come out is not also turned at every pivot, when partial removals are skipped", "[rotations][disasm]") {

  /* the state before the turning file's first removal: the group about to
   * leave is free, and turns about every pivot it reaches */
  auto puzzle = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  const problem_c & problem = *puzzle->getProblem(0);
  const separation_c * sep = problem.getSavedSolution(0)->getDisassembly();
  REQUIRE(sep != nullptr);
  const unsigned int m = sep->getMoves();
  REQUIRE(m >= 1);
  const state_c * st = sep->getState(m - 1);
  REQUIRE(st->hasTrans());
  const unsigned int pn = sep->getPieceNumber();
  std::vector<unsigned int> pieces;
  disassemblerNodePtr node = makeDisassemblerNode(pn);
  for (unsigned int i = 0; i < pn; i++) {
    pieces.push_back(sep->getPieceName(i));
    node->set(i, st->getX(i), st->getY(i), st->getZ(i), st->getTrans(i));
  }
  rotationSettings_t fast;
  fast.mode = ROTATION_FAST;
  auto context = rotationContextFor(problem, fast);
  REQUIRE(context != nullptr);

  const uint32_t all = (1u << pn) - 1;
  struct found_t { std::set<uint32_t> removals; std::vector<uint32_t> turns; };
  auto search = [&](bool skip) {
    movementAnalysator_c a(problem, bttest::settings(), context);
    a.setSkipPartialRemovals(skip);
    a.init_find(node, pieces);
    found_t f;
    std::vector<disassemblerNodePtr> held;
    while (disassemblerNodePtr n = a.find()) {
      held.push_back(n);
      uint32_t group = 0;
      for (unsigned int i = 0; i < pn; i++)
        if (n->is_piece_removed(i))
          group |= 1u << i;
      if (group)
        f.removals.insert(group);
      else if (n->isRotation())
        f.turns.push_back(n->getRotationGroup());
    }
    return f;
  };
  auto turnsOfRemovable = [&](const found_t & f) {
    return std::count_if(f.turns.begin(), f.turns.end(), [&](uint32_t g) {
      return f.removals.count(g) || f.removals.count(all & ~g);
    });
  };

  const found_t every = search(false);
  REQUIRE_FALSE(every.removals.empty());
  CHECK(turnsOfRemovable(every) > 0);

  const found_t skipped = search(true);
  CHECK(skipped.removals == every.removals);
  CHECK(turnsOfRemovable(skipped) == 0);
  // the other turns stay
  CHECK(skipped.turns.size() == every.turns.size() - size_t(turnsOfRemovable(every)));
}

TEST_CASE("a rotation model change resets the problem, and a tighter one drops the disassemblies that turn",
          "[rotations][disasm]") {

  /* turns are proven for the model they were found with; less play or a
   * smaller bevel adds material, more of either only removes some. Any
   * change makes the solutions unknown, so that the user solves again */
  auto solvedWithTurns = [] {
    auto puzzle = puzzle_c::load("examples/AAA_most_rotations.xmpuzzle");
    REQUIRE(puzzle != nullptr);
    problem_c & problem = *puzzle->getProblem(0);
    problem.setRotationModel(withPlanner().model);
    auto assemblies = assembleAll(problem);
    REQUIRE(assemblies.size() == 1);
    auto da = disassembler_0_c(problem, bttest::settings(), rotationContextFor(problem, inMode(ROTATION_FAST)))
                .disassemble(assemblies[0].get());
    REQUIRE(da != nullptr);
    REQUIRE(da->sumRotations() > 0);
    problem.setAssembler(std::make_unique<assembler_1_c>(problem, bttest::settings()));
    problem.addSolution(new assembly_c(assemblies[0].get()), da.release());
    problem.incNumAssemblies();
    problem.incNumSolutions();
    problem.finishedSolving();
    return puzzle;
  };
  const rotationGeometry::model_t model = withPlanner().model;

  for (rotationGeometry::model_t tighter : { rotationGeometry::model_t{ 0.9 * model.play, model.chamfer },
                                             rotationGeometry::model_t{ model.play, 0.9 * model.chamfer } }) {
    auto puzzle = solvedWithTurns();
    problem_c & problem = *puzzle->getProblem(0);
    REQUIRE(problem.getSolveState() == SS_SOLVED);
    /* a front end asks first */
    CHECK(problem.droppedByRotationModel(tighter) == 1);
    problem.setRotationModel(tighter);
    CHECK(problem.droppedByRotationModel(tighter) == 0);
    CHECK(problem.getSolveState() == SS_UNKNOWN);
    REQUIRE(problem.getNumberOfSavedSolutions() == 1);
    CHECK(problem.getSavedSolution(0)->getDisassembly() == nullptr);
    CHECK(problem.getSavedSolution(0)->getAssembly() != nullptr);
  }

  /* more play keeps the turns, but the problem is unknown all the same */
  auto puzzle = solvedWithTurns();
  problem_c & problem = *puzzle->getProblem(0);
  CHECK(problem.droppedByRotationModel({ model.play * 2, model.chamfer }) == 0);
  problem.setRotationModel({ model.play * 2, model.chamfer });
  CHECK(problem.getSolveState() == SS_UNKNOWN);
  CHECK(problem.getSavedSolution(0)->getDisassembly() != nullptr);
  /* back to the default from more play: tighter again */
  problem.clearRotationModel();
  CHECK(problem.getSavedSolution(0)->getDisassembly() == nullptr);

  /* undo and redo restore models too: a front end asks first for them as
   * well, so they say what restoring drops */
  {
    auto p = solvedWithTurns();
    puzzleHistory_c history;
    history.reset(p.get());
    const rotationGeometry::model_t looser = { model.play * 2, model.chamfer };
    p->getProblem(0)->setRotationModel(looser);
    history.record(p.get(), puzzleHistory_c::AK_PROBLEM_STRUCTURAL);
    problem_c & pr = *p->getProblem(0);
    CHECK_FALSE(history.lostByRedo(*p).any());
    /* undo goes back to the tighter model: the disassembly that turns is
     * dropped; the search went with the edit already */
    CHECK(history.lostByUndo(*p).dropped == 1);
    CHECK(history.lostByUndo(*p).searches == 0);
    history.undo(p.get());
    CHECK(pr.getSavedSolution(0)->getDisassembly() == nullptr);
    CHECK_FALSE(history.lostByUndo(*p).any());
    /* redo, to more play, drops nothing (and brings nothing back) */
    CHECK_FALSE(history.lostByRedo(*p).any());

    /* solved again, it starts the search over (review of #247, 2026-12-25) */
    pr.removeAllSolutions();
    pr.setAssembler(std::make_unique<assembler_1_c>(pr, bttest::settings()));
    pr.finishedSolving();
    REQUIRE(pr.getSolveState() == SS_SOLVED);
    CHECK(history.lostByRedo(*p).searches == 1);
    CHECK(history.lostByRedo(*p).dropped == 0);
    history.redo(p.get());
    CHECK(pr.getSolveState() == SS_UNKNOWN);
  }
}

namespace {
  /* a file of its own in the temporary folder, gone after the test */
  struct TempFile {
    std::filesystem::path path;
    explicit TempFile(const char * name)
        : path(std::filesystem::temp_directory_path() /
               (std::string("burrtools-") + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + name)) {}
    ~TempFile() {
      std::error_code ec;
      std::filesystem::remove(path, ec);
    }
  };
}

TEST_CASE("pieces that may not turn stay so through a save, though a solve turned them", "[rotations][disasm]") {

  /* the turning file's disassembly turns: a file that does not say whether
   * the pieces may turn (from before it was the problem's) infers they may,
   * but one switched off says so */
  auto puzzle = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  REQUIRE(puzzle->getProblem(0)->getRotations());
  puzzle->getProblem(0)->setRotations(false);
  TempFile f("off.xmpuzzle");
  puzzle->save(f.path);
  auto back = puzzle_c::load(f.path);
  REQUIRE(back != nullptr);
  CHECK_FALSE(back->getProblem(0)->getRotations());
  CHECK(back->getProblem(0)->getSavedSolution(0)->getDisassembly()->sumRotations() > 0);

  // and on again, on
  back->getProblem(0)->setRotations(true);
  back->save(f.path);
  CHECK(puzzle_c::load(f.path)->getProblem(0)->getRotations());
}

TEST_CASE("a conversion to another grid drops the problems' turns, which only cubes have", "[rotations][disasm]") {
  puzzle_c p(new gridType_c(gridType_c::GT_BRICKS));
  const unsigned int shape = p.addShape(2, 2, 2);
  p.getShape(shape)->setAll(voxel_c::VX_FILLED);
  problem_c * prob = p.getProblem(p.addProblem());
  prob->setRotations(true);
  prob->setRotationModel({ 0.05, 0.03 });
  for (gridType_c::gridType to : { gridType_c::GT_RHOMBIC, gridType_c::GT_TETRA_OCTA }) {
    std::unique_ptr<puzzle_c> c(doConvert(&p, to));
    REQUIRE(c != nullptr);
    CHECK_FALSE(c->getProblem(0)->getRotations());
    CHECK_FALSE(c->getProblem(0)->getRotationModel());
    // the converted file loads
    TempFile f("converted.xmpuzzle");
    c->save(f.path);
    CHECK(puzzle_c::load(f.path) != nullptr);
  }
}

TEST_CASE("round trip: a puzzle comes apart again at the play and the bevel its disassembly needs",
          "[rotations][disasm]") {

  /* solve at a model, measure what the disassembly needs, solve again
   * there: the search and the measurement ask the same question, so the
   * puzzle must come apart (the acceptance test of answerTurn's use in
   * both, design/2026-11-11-rotation-consistent-solver.md step 4) */
  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const separation_c * found = aaa().withRotations.get();
  REQUIRE(found != nullptr);
  const rotationSettings_t settings = withPlanner();

  separation_c copy(found);
  const turnPlay_t need = optimizeTurns(&copy, aaa().assemblies[0].get(), problem, settings);
  REQUIRE_FALSE(need.failed);
  REQUIRE_FALSE(need.bevelFailed);
  CHECK(need.upper <= settings.model.play);
  CHECK(need.bevelUpper <= settings.model.chamfer);

  for (const model_t & m : { model_t{ need.upper, settings.model.chamfer }, model_t{ settings.model.play, need.bevelUpper } }) {
    INFO("play " << m.play << " bevel " << m.chamfer);
    rotationSettings_t at = settings;
    at.model = m;   // the puzzle stores none, so the settings' model applies
    auto da = disassembler_0_c(problem, bttest::settings(), rotationContextFor(problem, at))
                .disassemble(aaa().assemblies[0].get());
    CHECK(da != nullptr);
  }
}

TEST_CASE("the animation of every rotation starts and ends on the recorded states", "[rotations][disasm]") {

  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const separation_c * da = aaa().withRotations.get();
  REQUIRE(da != nullptr);

  std::vector<const voxel_c *> shapes;
  for (unsigned int i = 0; i < problem.getNumberOfParts(); i++)
    for (unsigned int j = 0; j < problem.getPartMaximum(i); j++)
      shapes.push_back(problem.getPartShape(i));

  disasmToMoves_c anim(da, 20, problem.getNumberOfPieces());

  unsigned int turnSteps = 0;
  for (unsigned int step = 0; step < da->sumMoves(); step++) {

    anim.setStep(step + 0.5f);
    std::vector<unsigned int> turning;
    for (unsigned int p = 0; p < problem.getNumberOfPieces(); p++) {
      piecePositions_c::turn_t t;
      if (anim.getTurn(p, &t))
        turning.push_back(p);
    }
    if (turning.empty())
      continue;
    turnSteps++;

    for (unsigned int p : turning) {
      INFO("step " << step << " piece " << p);

      anim.setStep((float)step);
      auto start = drawnCentres(anim, problem, shapes, p);
      anim.setStep(step + 1.0f);
      auto end = drawnCentres(anim, problem, shapes, p);

      /* the turn starts where the piece is and ends where the next state has it */
      anim.setStep(step + 1e-6f);
      CHECK(sameCentres(drawnCentres(anim, problem, shapes, p), start));
      anim.setStep(step + 1 - 1e-6f);
      CHECK(sameCentres(drawnCentres(anim, problem, shapes, p), end));
    }
  }

  CHECK(turnSteps == da->sumRotations());
}

namespace {

/* The cells of every piece: the moves are compared by where the pieces
 * are, not by position and orientation, as the search keeps symmetric
 * pieces in a canonical orientation with its own hotspot. */
typedef std::vector<std::set<key_t>> config_t;

std::vector<std::vector<cell_t>> worldCells(const problem_c & problem, const disassemblerNode_c * n) {
  const gridType_c * gt = problem.getPuzzle().getGridType();
  std::vector<const voxel_c *> shapes;
  for (unsigned int i = 0; i < problem.getNumberOfParts(); i++)
    for (unsigned int j = 0; j < problem.getPartMaximum(i); j++)
      shapes.push_back(problem.getPartShape(i));

  std::vector<std::vector<cell_t>> world(n->getPiecenumber());
  for (unsigned int i = 0; i < n->getPiecenumber(); i++) {
    if (n->getTrans(i) == 0xFF)   // removed: no cells, unlike any turned state
      continue;
    std::unique_ptr<voxel_c> v(gt->getVoxel(*shapes[i]));
    REQUIRE(v->transform(n->getTrans(i)));
    for (unsigned int z = 0; z < v->getZ(); z++)
      for (unsigned int y = 0; y < v->getY(); y++)
        for (unsigned int x = 0; x < v->getX(); x++)
          if (v->isFilled(x, y, z))
            world[i].push_back({ n->getX(i) + (int)x - v->getHx(),
                                 n->getY(i) + (int)y - v->getHy(),
                                 n->getZ(i) + (int)z - v->getHz() });
  }
  return world;
}

/* relative to piece 0's first cell: a translation of piece 0 is the
 * opposite one of the rest, and a turn can end as either */
config_t configOf(const std::vector<std::vector<cell_t>> & world) {
  cell_t o = { 0, 0, 0 };
  if (!world.empty() && !world[0].empty())
    o = *std::min_element(world[0].begin(), world[0].end(), [](const cell_t & a, const cell_t & b) {
      return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
    });
  config_t c(world.size());
  for (size_t i = 0; i < world.size(); i++)
    for (const cell_t & cell : world[i])
      c[i].insert({ cell.x - o.x, cell.y - o.y, cell.z - o.z });
  return c;
}

config_t configOf(const problem_c & problem, const disassemblerNode_c * n) {
  return configOf(worldCells(problem, n));
}

/* Every rotation move of a node by brute force: all groups but the whole,
 * all centre and corner pivots in the group's footprint, both senses about
 * all axes, end pose free and not a no-op, some path of the family clear.
 * Piece 0 stays in place: a group with it ends as the rest turned the other
 * way. */
std::set<config_t> bruteRotations(const problem_c & problem, rotationContext_c & context,
                                  const disassemblerNode_c * node, unsigned int * canonicalized) {
  const rotationTables_c & tables = context.tables();
  const symmetries_c * sym = problem.getPuzzle().getGridType()->getSymmetries();
  const unsigned int pn = node->getPiecenumber();
  const std::vector<std::vector<cell_t>> world = worldCells(problem, node);

  auto turn = [](int & x, int & y, int & z, int hx, int hy, int hz, unsigned int axis, unsigned int sense) {
    int dx = 2 * x - hx, dy = 2 * y - hy, dz = 2 * z - hz;
    quarterTurn(&dx, &dy, &dz, axis, sense);
    x = (hx + dx) / 2; y = (hy + dy) / 2; z = (hz + dz) / 2;
  };

  std::set<config_t> out;
  const int reach = 2 * std::min(tables.getRadius(), context.closureTables().getRadius());
  for (uint32_t group = 1; group + 1 < (1u << pn); group++)
    for (unsigned int axis = 0; axis < 3; axis++) {
      std::vector<cell_t> moving, stat;
      std::vector<unsigned int> owner;
      for (unsigned int i = 0; i < pn; i++)
        for (const cell_t & c : world[i]) {
          if (group & (1u << i)) { moving.push_back(c); owner.push_back(i); }
          else stat.push_back(c);
        }
      auto uv = [axis](const cell_t & c, int & u, int & v) {
        if (axis == 0)      { u = 2 * c.y; v = 2 * c.z; }
        else if (axis == 1) { u = 2 * c.z; v = 2 * c.x; }
        else                { u = 2 * c.x; v = 2 * c.y; }
      };
      int umin = INT_MAX, umax = INT_MIN, vmin = INT_MAX, vmax = INT_MIN;
      for (const cell_t & c : moving) {
        int u, v;
        uv(c, u, v);
        umin = std::min(umin, u); umax = std::max(umax, u);
        vmin = std::min(vmin, v); vmax = std::max(vmax, v);
      }
      std::set<key_t> occupied = {}, start;
      for (const cell_t & c : stat) occupied.insert({ c.x, c.y, c.z });
      for (int pu = umin - 1; pu <= umax + 1; pu++)
        for (int pv = vmin - 1; pv <= vmax + 1; pv++) {
          if (((pu ^ pv) & 1) || umax - pu > reach || pu - umin > reach || vmax - pv > reach || pv - vmin > reach)
            continue;
          int hx, hy, hz;
          if (axis == 0)      { hx = 0; hy = pu; hz = pv; }
          else if (axis == 1) { hx = pv; hy = 0; hz = pu; }
          else                { hx = pu; hy = pv; hz = 0; }
          for (unsigned int sense = 0; sense < 2; sense++) {
            bool blocked = false, unchanged = true;
            for (size_t k = 0; k < moving.size(); k++) {
              cell_t e = moving[k];
              turn(e.x, e.y, e.z, hx, hy, hz, axis, sense);
              blocked = blocked || occupied.count({ e.x, e.y, e.z });
              bool own = false;
              for (const cell_t & c : world[owner[k]])
                own = own || (c.x == e.x && c.y == e.y && c.z == e.z);
              unchanged = unchanged && own;
            }
            /* the same question the search asks: the family, and with the
             * planner the turns the gate lets through */
            if (blocked || unchanged || context.turnPath(moving, stat, occupancy_c(stat), axis, hx, hy, hz, sense) < 0)
              continue;
            /* the cells turned about the pivot */
            std::vector<std::vector<cell_t>> after = world;
            const bool withFirst = group & 1u;
            bool symmetric = false;
            for (unsigned int i = 0; i < pn; i++)
              if (bool(group & (1u << i)) != withFirst) {
                for (cell_t & e : after[i])
                  turn(e.x, e.y, e.z, hx, hy, hz, axis, sense ^ (withFirst ? 1 : 0));
                /* the search stores this piece in another orientation */
                const unsigned char t = sym->transAdd((unsigned char)node->getTrans(i),
                                                      quarterTurnTrans(axis, sense ^ (withFirst ? 1 : 0)));
                symmetric |= context.canonical(i, t).trans != t;
              }
            *canonicalized += out.insert(configOf(after)).second && symmetric;
          }
        }
    }
  return out;
}

/* A 3x1x1 bar of a cube and a domino, problem 0: both pieces are
 * symmetric, and the domino can turn about its outer end. */
std::unique_ptr<puzzle_c> cubeAndDominoBar(void) {
  auto puzzle = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const unsigned int result = puzzle->addShape(3, 1, 1);
  const unsigned int cube = puzzle->addShape(1, 1, 1);
  const unsigned int domino = puzzle->addShape(2, 1, 1);
  for (unsigned int x = 0; x < 3; x++)
    puzzle->getShape(result)->set(x, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(cube)->set(0, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(domino)->set(0, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(domino)->set(1, 0, 0, voxel_c::VX_FILLED);
  problem_c & problem = *puzzle->getProblem(puzzle->addProblem());
  problem.setResultId(result);
  problem.setShapeMaximum(cube, 1);
  problem.setShapeMaximum(domino, 1);
  return puzzle;
}

/* Returns how many of the exhaustive moves turn a symmetric piece into an
 * orientation the search replaces by its canonical one. */
unsigned int checkAgainstBruteForce(const problem_c & problem, const assembly_c * assembly, unsigned int maxNodes,
                                    bool expectRotations, const rotationSettings_t & settings = {}) {

  auto context = rotationContextFor(problem, settings);
  REQUIRE(context != nullptr);
  movementAnalysator_c analysator(problem, bttest::settings(), context);

  std::vector<unsigned int> pieces;
  for (unsigned int i = 0; i < assembly->placementCount(); i++)
    pieces.push_back(i);

  /* breadth-first over a few search states, rotations and translations */
  std::vector<disassemblerNodePtr> nodes = { makeDisassemblerNode(assembly) };
  unsigned int rotationsSeen = 0, canonicalized = 0;
  for (size_t at = 0; at < nodes.size() && at < maxNodes; at++) {
    std::vector<disassemblerNodePtr> found;
    analysator.completeFind(nodes[at], pieces, &found);

    std::set<config_t> all, generated;
    for (const disassemblerNodePtr & n : found) {
      all.insert(configOf(problem, n.get()));
      if (n->isRotation())
        generated.insert(configOf(problem, n.get()));
    }
    std::set<config_t> brute = bruteRotations(problem, *context, nodes[at].get(), &canonicalized);
    rotationsSeen += brute.size();

    INFO("search state " << at);
    for (const config_t & c : generated)
      CHECK(brute.count(c) == 1);
    for (const config_t & c : brute)
      CHECK(all.count(c) == 1);

    for (disassemblerNodePtr & n : found)
      if (!n->is_separation() && nodes.size() < maxNodes)
        nodes.push_back(std::move(n));
  }

  CHECK((rotationsSeen > 0) == expectRotations);
  return canonicalized;
}

}

TEST_CASE("the closure-based rotation search finds exactly the moves of an exhaustive one", "[rotations][disasm]") {
  checkAgainstBruteForce(*aaa().puzzle->getProblem(0), aaa().assemblies[0].get(), 15, true);
}

TEST_CASE("turns skipped for pieces beyond the radius are reported when other pieces are in reach",
          "[rotations][disasm]") {
  /* three unit cubes in a row of three: radius 4, so the tables reach 4
   * cells from a pivot. Seven cells apart, every pivot between them has
   * one cube in reach, so no pivot has none; but at the middle cube's
   * pivots the outer two, a proper group with the pivot in its footprint,
   * are out of reach and never tried. */
  auto puzzle = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const unsigned int result = puzzle->addShape(3, 1, 1);
  const unsigned int cube = puzzle->addShape(1, 1, 1);
  for (unsigned int x = 0; x < 3; x++)
    puzzle->getShape(result)->set(x, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(cube)->set(0, 0, 0, voxel_c::VX_FILLED);
  problem_c & problem = *puzzle->getProblem(puzzle->addProblem());
  problem.setResultId(result);
  problem.setShapeMaximum(cube, 3);
  REQUIRE(rotationRadiusFor(problem) == 4);

  auto context = rotationContextFor(problem, rotationSettings_t{});
  REQUIRE(context != nullptr);
  movementAnalysator_c analysator(problem, bttest::settings(), context);

  disassemblerNodePtr node = makeDisassemblerNode(3);
  node->set(0, 0, 0, 0, 0);
  node->set(1, 7, 0, 0, 0);
  node->set(2, -7, 0, 0, 0);
  std::vector<disassemblerNodePtr> found;
  analysator.completeFind(node, { 0, 1, 2 }, &found);

  CHECK((context->getSkipped() & rotationContext_c::SKIP_RADIUS) != 0);
}

TEST_CASE("a hotspot far outside its shape is refused, not written out of bounds", "[rotations][disasm]") {
  /* hotspots come from files unchecked; doubled offsets from this one do
   * not fit the 16 bits of a pivot set */
  auto puzzle = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const unsigned int result = puzzle->addShape(2, 1, 1);
  const unsigned int cube = puzzle->addShape(1, 1, 1);
  puzzle->getShape(result)->set(0, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(result)->set(1, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(cube)->set(0, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(cube)->setHotspot(20000, 0, 0);
  problem_c & problem = *puzzle->getProblem(puzzle->addProblem());
  problem.setResultId(result);
  problem.setShapeMaximum(cube, 2);

  auto context = rotationContextFor(problem, rotationSettings_t{});
  REQUIRE(context != nullptr);
  movementAnalysator_c analysator(problem, bttest::settings(), context);

  disassemblerNodePtr node = makeDisassemblerNode(2);
  node->set(0, 20000, 0, 0, 0);
  node->set(1, 20001, 0, 0, 0);
  std::vector<disassemblerNodePtr> found;
  CHECK_THROWS_AS(analysator.completeFind(node, { 0, 1 }, &found), assert_exception);
}

/* completeFind looks for single steps only; a find() after one that threw
 * must look for longer moves again */
TEST_CASE("the step limit of completeFind is lifted when it throws", "[rotations][disasm]") {
  /* a cube between the raised ends of a bar, free to slide by two. Its
   * hotspot makes the search for turns throw, as in the case above. */
  auto puzzle = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const unsigned int result = puzzle->addShape(5, 2, 1);
  const unsigned int bar = puzzle->addShape(5, 2, 1);
  const unsigned int cube = puzzle->addShape(1, 1, 1);
  for (unsigned int x = 0; x < 5; x++) {
    puzzle->getShape(result)->set(x, 0, 0, voxel_c::VX_FILLED);
    puzzle->getShape(result)->set(x, 1, 0, voxel_c::VX_FILLED);
    puzzle->getShape(bar)->set(x, 0, 0, voxel_c::VX_FILLED);
  }
  puzzle->getShape(bar)->set(0, 1, 0, voxel_c::VX_FILLED);
  puzzle->getShape(bar)->set(4, 1, 0, voxel_c::VX_FILLED);
  puzzle->getShape(cube)->set(0, 0, 0, voxel_c::VX_FILLED);
  puzzle->getShape(cube)->setHotspot(20000, 0, 0);
  problem_c & problem = *puzzle->getProblem(puzzle->addProblem());
  problem.setResultId(result);
  problem.setShapeMaximum(bar, 1);
  problem.setShapeMaximum(cube, 1);

  auto context = rotationContextFor(problem, rotationSettings_t{});
  REQUIRE(context != nullptr);
  movementAnalysator_c analysator(problem, bttest::settings(), context);

  disassemblerNodePtr node = makeDisassemblerNode(2);
  node->set(0, 0, 0, 0, 0);
  node->set(1, 20001, 1, 0, 0);
  const std::vector<unsigned int> pieces = { 0, 1 };
  std::vector<disassemblerNodePtr> found;
  REQUIRE_THROWS_AS(analysator.completeFind(node, pieces, &found), assert_exception);

  analysator.init_find(node, pieces);
  bool longMove = false;
  while (!longMove) {
    disassemblerNodePtr n = analysator.find();
    REQUIRE(n);
    longMove = !n->is_separation() && n->getAmount() == 2;
  }
  CHECK(longMove);
}

/* with the planner the groups come from the relaxed tables' relation, and
 * a turn no family path makes can be planned: still exactly the moves an
 * exhaustive search asking the same question finds */
TEST_CASE("the closure-based rotation search with the planner finds exactly the moves of an exhaustive one",
          "[rotations][disasm]") {
  checkAgainstBruteForce(*aaa().puzzle->getProblem(0), aaa().assemblies[0].get(), 15, true, withPlanner());
  auto puzzle = cubeAndDominoBar();
  problem_c & problem = *puzzle->getProblem(0);
  auto assemblies = assembleAll(problem);
  REQUIRE_FALSE(assemblies.empty());
  for (const auto & a : assemblies)
    checkAgainstBruteForce(problem, a.get(), 15, true, withPlanner());
}

/* slow takes its groups from the end pose alone and plans every turn the
 * family misses: still exactly the moves of an exhaustive search asking
 * the same question, so the end-pose relation loses no group */
TEST_CASE("the closure-based rotation search in slow mode finds exactly the moves of an exhaustive one",
          "[rotations][disasm]") {
  checkAgainstBruteForce(*aaa().puzzle->getProblem(0), aaa().assemblies[0].get(), 6, true, inMode(ROTATION_SLOW));
  auto puzzle = cubeAndDominoBar();
  problem_c & problem = *puzzle->getProblem(0);
  auto assemblies = assembleAll(problem);
  REQUIRE_FALSE(assemblies.empty());
  for (const auto & a : assemblies)
    checkAgainstBruteForce(problem, a.get(), 15, true, inMode(ROTATION_SLOW));
}

/* The end-pose relation: every family path is blocked where a cube turns
 * onto another, so the pivot endPosePivot names is one of those the tables
 * list for the pair, and turning the moving cube about it lands on the
 * static one. */
TEST_CASE("endPosePivot is where a turning cube lands on another", "[rotations]") {
  const rotationTables_c & tables = *sharedRotationTables(inMode(ROTATION_FAST), 3);
  for (unsigned int sense = 0; sense < 2; sense++)
    for (int du = -6; du <= 6; du += 2)
      for (int dv = -6; dv <= 6; dv += 2) {
        if (!du && !dv)
          continue;
        int ou, ov;
        REQUIRE(endPosePivot(sense, du, dv, &ou, &ov));
        INFO("sense " << sense << " offset " << du << "," << dv << " pivot offset " << ou << "," << ov);
        /* turning the moving cube (at ou, ov from the pivot) about axis Z */
        int x = 0, y = 0, z = 0;
        turnAbout(&x, &y, &z, -ou, -ov, 0, 2, sense);
        CHECK(2 * x == du);
        CHECK(2 * y == dv);
        const auto & pivots = tables.pivotsBlockedAt(sense, du, dv);
        CHECK(std::find(pivots.begin(), pivots.end(), std::pair<int, int>{ ou, ov }) != pivots.end());
      }
  int ou, ov;
  CHECK_FALSE(endPosePivot(0, 1, 2, &ou, &ov));
}

/* Each mode finds what the one before it finds: fast's turns are clear on
 * a family path at the play, balanced plans the turns its gate passes,
 * slow every turn with a free end pose. So in every state the turns are
 * nested, and a puzzle that comes apart in one comes apart in the next. */
TEST_CASE("fast, balanced and slow find nested sets of turns", "[rotations][disasm]") {
  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const assembly_c * assembly = aaa().assemblies[0].get();
  const rotationMode_e modes[] = { ROTATION_FAST, ROTATION_BALANCED, ROTATION_SLOW };

  std::vector<std::shared_ptr<rotationContext_c>> contexts;
  for (rotationMode_e m : modes)
    contexts.push_back(rotationContextFor(problem, inMode(m)));

  /* the states translations reach, each mode's turns there */
  std::vector<unsigned int> pieces;
  for (unsigned int i = 0; i < assembly->placementCount(); i++)
    pieces.push_back(i);
  movementAnalysator_c walk(problem, bttest::settings(), contexts[0]);
  std::vector<disassemblerNodePtr> nodes = { makeDisassemblerNode(assembly) };
  size_t turns[3] = { 0, 0, 0 }, moreThanBalanced = 0;
  for (size_t at = 0; at < nodes.size() && at < 12; at++) {
    std::set<config_t> found[3];
    for (size_t m = 0; m < 3; m++) {
      movementAnalysator_c analysator(problem, bttest::settings(), contexts[m]);
      std::vector<disassemblerNodePtr> next;
      analysator.completeFind(nodes[at], pieces, &next);
      for (disassemblerNodePtr & n : next) {
        if (n->isRotation())
          found[m].insert(configOf(problem, n.get()));
        if (m == 0 && !n->isRotation() && !n->is_separation() && nodes.size() < 12)
          nodes.push_back(std::move(n));
      }
      turns[m] += found[m].size();
    }
    INFO("search state " << at);
    CHECK(std::includes(found[1].begin(), found[1].end(), found[0].begin(), found[0].end()));
    CHECK(std::includes(found[2].begin(), found[2].end(), found[1].begin(), found[1].end()));
    moreThanBalanced += found[2].size() - found[1].size();
  }
  /* each mode adds turns here (2026-11-13, 12 states: fast 11, balanced
   * 56, slow 79): balanced the planned turns its gate passes, slow turns
   * no family path makes even at the gate's play */
  INFO("fast " << turns[0] << ", balanced " << turns[1] << ", slow " << turns[2]);
  CHECK(turns[1] > turns[0]);
  CHECK(moreThanBalanced > 0);

  /* what comes apart */
  bool apart[3];
  for (size_t m = 0; m < 3; m++)
    apart[m] = disassembler_0_c(problem, bttest::settings(), contexts[m]).disassemble(assembly) != nullptr;
  CHECK((!apart[0] || apart[1]));
  CHECK((!apart[1] || apart[2]));
  CHECK(apart[1]);
}

/* A front end that runs one disassembly after another on a context asks
 * each one whether it skipped turns (takeSkipped). The planner's answers are
 * kept between them, so a turn left undecided is noted by every search that
 * meets it, not only by the one that ran the planner. */
TEST_CASE("every search that meets an undecided turn notes it", "[rotations][disasm]") {
  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const assembly_c * assembly = aaa().assemblies[0].get();
  rotationSettings_t settings = inMode(ROTATION_SLOW);
  settings.decide.maxBoxes = 1;                 // gives up on every turn
  std::shared_ptr<rotationContext_c> context = rotationContextFor(problem, settings);

  std::vector<unsigned int> pieces;
  for (unsigned int i = 0; i < assembly->placementCount(); i++)
    pieces.push_back(i);
  uint64_t planned = 0;
  for (int search = 0; search < 2; search++) {
    INFO("search " << search);
    movementAnalysator_c analysator(problem, bttest::settings(), context);
    std::vector<disassemblerNodePtr> next;
    analysator.completeFind(makeDisassemblerNode(assembly), pieces, &next);
    const rotationContext_c::stats_t stats = context->getStats();
    CHECK(stats.undecided > 0);
    if (search == 1)
      CHECK(stats.planned == planned);          // all from the cache
    planned = stats.planned;
    CHECK((context->getSkipped() & rotationContext_c::SKIP_PLANNER) != 0);
    CHECK((context->takeSkipped() & rotationContext_c::SKIP_PLANNER) != 0);
    CHECK(context->getSkipped() == 0);
  }
}

/* A solve torn down while it runs stops its context: the turns handed to
 * the planner are skipped without a run, and none is reported as skipped
 * for a limit. */
TEST_CASE("a stopped context runs the planner no more", "[rotations][disasm]") {
  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const assembly_c * assembly = aaa().assemblies[0].get();
  std::shared_ptr<rotationContext_c> context = rotationContextFor(problem, inMode(ROTATION_SLOW));
  context->stop();

  std::vector<unsigned int> pieces;
  for (unsigned int i = 0; i < assembly->placementCount(); i++)
    pieces.push_back(i);
  movementAnalysator_c analysator(problem, bttest::settings(), context);
  disassemblerNodePtr start = makeDisassemblerNode(assembly);
  std::vector<disassemblerNodePtr> next;
  analysator.completeFind(start, pieces, &next);

  const rotationContext_c::stats_t stats = context->getStats();
  CHECK(stats.gate > 0);
  CHECK(stats.planned == 0);
  CHECK((context->getSkipped() & rotationContext_c::SKIP_PLANNER) == 0);
}

/* the bar's pieces are symmetric: most turns end in an orientation that the
 * search replaces by its canonical one, with its own hotspot */
TEST_CASE("the closure-based rotation search agrees on symmetric pieces", "[rotations][disasm]") {
  auto puzzle = cubeAndDominoBar();
  problem_c & problem = *puzzle->getProblem(0);
  auto assemblies = assembleAll(problem);
  REQUIRE_FALSE(assemblies.empty());
  for (const auto & a : assemblies)
    CHECK(checkAgainstBruteForce(problem, a.get(), 15, true) > 0);
}

/* a tight burr: no piece can turn in the first states, and the closures must
 * agree with the exhaustive search on that. Its tables are large (radius
 * 9), so the compass family: without the 16-direction extension they cost
 * a fraction, the search reaches the same states (translations only), and
 * the exhaustive search checks the paths the closures use */
TEST_CASE("the closure-based rotation search agrees on a tight burr", "[rotations][disasm][stress]") {
  auto puzzle = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  problem_c & problem = *puzzle->getProblem(0);
  auto assemblies = assembleAll(problem);
  REQUIRE_FALSE(assemblies.empty());
  rotationSettings_t compass;
  compass.wideAmounts = {};
  checkAgainstBruteForce(problem, assemblies[0].get(), 3, false, compass);
}

TEST_CASE("disassemblies without rotation moves record no orientations", "[rotations][disasm]") {

  /* rotation data stays behind one pointer so translation-only states don't pay for it */
  STATIC_REQUIRE(sizeof(state_c) <= 3 * sizeof(std::vector<int>) + sizeof(void *));

  /* the default solver output, and its saved files, do not change */
  auto puzzle = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  problem_c & problem = *puzzle->getProblem(0);

  for (const auto & a : assembleAll(problem)) {
    std::unique_ptr<separation_c> da = disassembler_0_c(problem, bttest::settings()).disassemble(a.get());
    if (!da)
      continue;
    CHECK(da->sumRotations() == 0);
    CHECK_FALSE(da->getState(0)->hasTrans());

    std::ostringstream out;
    {
      xmlWriter_c xml(out);
      da->save(xml);
    }
    CHECK(out.str().find("<dt>") == std::string::npos);
    CHECK(out.str().find("<rotation") == std::string::npos);
  }
}

TEST_CASE("a disassembly that uses no rotation records no orientations, rotations allowed or not", "[rotations][disasm]") {

  /* a 3x1x1 bar of a cube and a domino: the first move takes it apart, so
   * no turn is part of the shortest disassembly */
  auto puzzle = cubeAndDominoBar();
  problem_c & problem = *puzzle->getProblem(0);

  auto assemblies = assembleAll(problem);
  REQUIRE_FALSE(assemblies.empty());
  /* a family of a few paths (one compass amount, no 16-direction
   * extension): which turns there are does not matter here */
  auto context = rotationContextFor(problem, { { 0.081, 0 }, { 0.2 }, {} });
  REQUIRE(context != nullptr);

  for (bool rotations : { false, true }) {
    INFO("rotation moves " << rotations);
    std::unique_ptr<separation_c> da =
      disassembler_0_c(problem, bttest::settings(), rotations ? context : nullptr).disassemble(assemblies[0].get());
    REQUIRE(da != nullptr);
    CHECK(da->sumRotations() == 0);
    CHECK_FALSE(da->getState(0)->hasTrans());

    std::ostringstream out;
    {
      xmlWriter_c xml(out);
      da->save(xml);
    }
    CHECK(out.str().find("<dt>") == std::string::npos);
  }
}

TEST_CASE("dropping a rotation context does not wait for its tables", "[rotations][disasm]") {

  /* A stop right after a start drops the context while its tables are
   * still being built; that must not block (the GUI thread does it). The
   * build here is a std::async task held at a gate that opens only after
   * the drop. Dropping the last reference to such a future blocks until
   * its task ends, so a context that waited for (or dropped) its tables
   * would not return from the reset until the gate opens: it never passes
   * by the machine's speed. The reset runs on a thread of its own, so
   * that such a fault fails the case (after a generous 60 s, for a reset
   * that takes microseconds) instead of hanging it. */
  auto puzzle = puzzle_c::load("examples/AAA_most_rotations.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  const problem_c & problem = *puzzle->getProblem(0);

  std::promise<void> gate, done;
  std::future<void> finished = done.get_future();
  auto context = std::make_shared<rotationContext_c>(problem, rotationSettings_t{},
    std::async(std::launch::async, [open = gate.get_future(), done = std::move(done)]() mutable {
      open.wait();
      done.set_value();
      return std::shared_ptr<const rotationGeometry::rotationTables_c>();
    }).share());

  std::promise<void> reset;
  std::future<void> returned = reset.get_future();
  std::thread dropper([&context, &reset] {
    context.reset();
    reset.set_value();
  });
  const bool dropped = returned.wait_for(std::chrono::seconds(60)) == std::future_status::ready;
  /* the build is still held at the gate */
  const bool held = finished.wait_for(std::chrono::seconds(0)) == std::future_status::timeout;

  gate.set_value();
  dropper.join();
  finished.wait();
  if (!dropped)
    FAIL("dropping the rotation context waited for its table build: no return within 60 s while the build was held");
  CHECK(held);
}

TEST_CASE("rotation moves between identical pieces in different orientations", "[rotations][disasm]") {

  /* AlPackino has several copies of a piece: pairing two of them in
   * different orientations once read the cubes of one from a cache entry
   * that looking up the other had moved */
  const problem_c & problem = *alPackino().puzzle->getProblem(0);
  const std::vector<std::unique_ptr<assembly_c>> & assemblies = alPackino().assemblies;

  const rotationSettings_t settings = rotationSettings_t{};
  std::unique_ptr<separation_c> da =
    disassembler_0_c(problem, bttest::settings(), rotationContextFor(problem, settings)).disassemble(assemblies[0].get());
  REQUIRE(da != nullptr);
  if (da->sumRotations() > 0) {
    replay_c replay(problem, settings.model);
    replay.check(*da);
  }
}

/* For the ThreadSanitizer job: pool workers share one rotation context,
 * its pair cache and its tables. The tables come from the cache (the
 * fixture holds them), through the background path a solve takes, so the
 * workers find them built; a build still running when they start is not
 * what this case covers. AlPackino has identical pieces in different
 * orientations, so the cache holds pairs of symmetric pieces and the
 * search canonicalizes. */
TEST_CASE("pool workers sharing a rotation context disassemble like one", "[rotations][disasm][parallel]") {
  const problem_c & problem = *alPackino().puzzle->getProblem(0);
  const std::vector<std::unique_ptr<assembly_c>> & assemblies = alPackino().assemblies;

  auto text = [](const separation_c * s) { return disassemblyText(s); };
  const std::string serial = text(disassembler_0_c(problem, bttest::settings(), rotationContextFor(problem, rotationSettings_t{}))
                                    .disassemble(assemblies[0].get()).get());
  REQUIRE_FALSE(serial.empty());

  const unsigned int copies = 8;
  std::vector<std::string> results;
  std::mutex resultsMutex;
  {
    disassemblerPool_c pool(problem, bttest::withThreads(4),
      [&](uint64_t, std::unique_ptr<assembly_c>, std::unique_ptr<separation_c> s) {
        std::lock_guard<std::mutex> lock(resultsMutex);
        results.push_back(text(s.get()));
      },
      rotationContextFor(problem, rotationSettings_t{}, true));
    for (unsigned int i = 0; i < copies; i++)
      pool.submit(std::make_unique<assembly_c>(assemblies[0].get()));
    pool.finish();
  }

  REQUIRE(results.size() == copies);
  for (const std::string & r : results)
    CHECK(r == serial);
}

/* For the ThreadSanitizer job: pool workers that start while the rotation
 * tables are still being built. The build is a std::async task held at a
 * gate that opens only once the pool's workers are running and every
 * assembly is submitted, so the tables cannot be ready before then; the
 * workers wait for them in the context and read them once the build
 * publishes them. AAA_most_rotations comes apart only with turns, so
 * the tables are read; the compass family keeps them cheap. What is
 * asserted does not depend on the schedule: the pool's disassemblies, as
 * a multiset, are the serial ones. */
TEST_CASE("pool workers that start before their rotation tables are built disassemble like one",
          "[rotations][disasm][parallel]") {
  auto puzzle = puzzle_c::load("examples/AAA_most_rotations.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  const problem_c & problem = *puzzle->getProblem(0);
  auto assemblies = assembleAll(*puzzle->getProblem(0));
  REQUIRE(assemblies.size() == 1);
  rotationSettings_t settings = rotationSettings_t{};
  settings.model.play = 0.0813;   // tables no other case builds
  settings.wideAmounts = {};      // the compass family: cheap to build
  settings.mode = ROTATION_FAST;  // one set of tables, which the context waits for

  auto text = [](const separation_c * s) { return disassemblyText(s); };

  const unsigned int copies = 4;
  std::multiset<std::string> pooled;
  std::mutex pooledMutex;
  {
    std::promise<void> gate;
    std::shared_future<void> open = gate.get_future().share();
    auto context = std::make_shared<rotationContext_c>(problem, settings,
      std::async(std::launch::async, [&problem, settings, open] {
        open.wait();
        return rotationTablesFor(problem, settings);
      }).share());
    disassemblerPool_c pool(problem, bttest::withThreads(4),
      [&](uint64_t, std::unique_ptr<assembly_c>, std::unique_ptr<separation_c> s) {
        std::lock_guard<std::mutex> lock(pooledMutex);
        pooled.insert(text(s.get()));
      },
      context);
    context.reset();
    for (unsigned int i = 0; i < copies; i++)
      for (const auto & a : assemblies)
        pool.submit(std::make_unique<assembly_c>(a.get()));
    gate.set_value();
    pool.finish();
  }

  std::multiset<std::string> serial;
  for (const auto & a : assemblies) {
    const std::string one = text(disassembler_0_c(problem, bttest::settings(), rotationContextFor(problem, settings)).disassemble(a.get()).get());
    for (unsigned int i = 0; i < copies; i++)
      serial.insert(one);
  }
  CHECK(pooled == serial);
  /* it turns: the tables were read, not only waited for */
  CHECK(std::any_of(serial.begin(), serial.end(), [](const std::string & d) { return d.find(" turn ") != std::string::npos; }));
}

/* the cells piece p occupies in an assembly */
static std::set<std::tuple<int, int, int>> placedCells(const problem_c & problem, unsigned int p, const assembly_c & a) {
  std::unique_ptr<voxel_c> v(problem.getPuzzle().getGridType()->getVoxel(*problem.getPartShape(problem.getPartIdToPieceId(p))));
  bt_assert2(v->transform(a.getTransformation(p)));
  std::set<std::tuple<int, int, int>> cells;
  for (unsigned int z = 0; z < v->getZ(); z++)
    for (unsigned int y = 0; y < v->getY(); y++)
      for (unsigned int x = 0; x < v->getX(); x++)
        if (v->isFilled(x, y, z))
          cells.insert({ a.getX(p) + (int)x - v->getHx(), a.getY(p) + (int)y - v->getHy(), a.getZ(p) + (int)z - v->getHz() });
  return cells;
}

TEST_CASE("pieces placed in a symmetric orientation come back in it when no rotation is used", "[rotations][disasm]") {

  /* the bar of the test above, with every piece placed in another
   * orientation that has the same cells: the search holds them in their
   * canonical orientations, the result must not show it */
  auto puzzle = cubeAndDominoBar();
  problem_c & problem = *puzzle->getProblem(0);

  auto assemblies = assembleAll(problem);
  REQUIRE_FALSE(assemblies.empty());
  /* a family of a few paths (one compass amount, no 16-direction
   * extension): which turns there are does not matter here */
  auto context = rotationContextFor(problem, { { 0.081, 0 }, { 0.2 }, {} });
  REQUIRE(context != nullptr);
  const unsigned int orientations = puzzle->getGridType()->getSymmetries()->getNumTransformations();

  for (const auto & a : assemblies) {

    /* the last other orientation of each piece with the same cells */
    assembly_c turned(puzzle->getGridType());
    bool reoriented = false;
    for (unsigned int p = 0; p < a->placementCount(); p++) {
      const rotationContext_c::canonical_t ca = context->canonical(p, a->getTransformation(p));
      unsigned int t = a->getTransformation(p);
      rotationContext_c::canonical_t ct = ca;
      for (unsigned int u = 0; u < orientations; u++) {
        const rotationContext_c::canonical_t cu = context->canonical(p, u);
        if (u != a->getTransformation(p) && cu.trans == ca.trans) {
          t = u;
          ct = cu;
        }
      }
      reoriented |= t != a->getTransformation(p);
      /* same cells: the hotspot moves by the difference of the offsets */
      turned.addPlacement(t, a->getX(p) + ca.dx - ct.dx, a->getY(p) + ca.dy - ct.dy, a->getZ(p) + ca.dz - ct.dz);
    }
    REQUIRE(reoriented);
    for (unsigned int p = 0; p < a->placementCount(); p++)
      REQUIRE(placedCells(problem, p, turned) == placedCells(problem, p, *a));

    std::string saved[2];
    for (bool rotations : { false, true }) {
      INFO("rotation moves " << rotations);
      std::unique_ptr<separation_c> da =
        disassembler_0_c(problem, bttest::settings(), rotations ? context : nullptr).disassemble(&turned);
      REQUIRE(da != nullptr);
      CHECK(da->sumRotations() == 0);
      CHECK_FALSE(da->getState(0)->hasTrans());

      std::ostringstream out;
      {
        xmlWriter_c xml(out);
        da->save(xml);
      }
      saved[rotations] = out.str();
    }
    CHECK(saved[1] == saved[0]);
  }
}

TEST_CASE("rotation moves do not depend on which piece comes first", "[rotations][disasm][stress]") {

  /* Piece 0 stays in place in every search state, so a group with it turns
   * as the rest turning the other way. That rest is generally not in the
   * path family (an inverted wiggle or slide turns its shift along), and
   * its footprint decides pivots and reach: searched only as the rest,
   * PelikanBurr came apart in 5, 6 or 7 turns depending on the piece order.
   *
   * The disassembly itself may still depend on the order: when several
   * move sequences are equally short, the search keeps the first it finds.
   * What must not depend on it is which turns a search state offers. So for
   * every piece order, walk the states reachable by translations (they keep
   * piece 0 as the frame), written in the original piece order relative to
   * the original first piece, and collect their distinct rotation moves modulo rigid
   * motions; a state reached under several orders must offer the same
   * turns under each. */
  const char * file = "examples/AAA_most_rotations.xmpuzzle";
  const unsigned int parts = puzzle_c::load(file)->getProblem(0)->getNumberOfParts();
  std::vector<std::map<config_t, std::set<config_t>>> turnsAt(parts);
  /* in every mode */
  const rotationMode_e mode = GENERATE(ROTATION_FAST, ROTATION_BALANCED, ROTATION_SLOW);
  rotationSettings_t settings = inMode(mode);
  if (mode == ROTATION_FAST)
    settings.model = rotationSettings_t{}.model;
  INFO("mode " << rotationModeName(mode));

  for (unsigned int first = 0; first < parts; first++) {
    auto puzzle = puzzle_c::load(file);
    REQUIRE(puzzle != nullptr);
    problem_c & problem = *puzzle->getProblem(0);
    /* exchangeParts swaps neighbours: bubble the part to the front */
    for (unsigned int j = first; j > 0; j--)
      problem.exchangeParts(j - 1, j);
    auto context = rotationContextFor(problem, settings);
    REQUIRE(context != nullptr);

    /* it comes apart only with turns, so states reached by translations
     * offer some */
    auto assemblies = assembleAll(problem);
    REQUIRE(assemblies.size() == 1);
    const std::unique_ptr<assembly_c> & assembly = assemblies[0];
    CHECK(disassembler_0_c(problem, bttest::settings(), context).disassemble(assembly.get()) != nullptr);

    /* piece p of this order is original piece orig(p) */
    auto orig = [&](unsigned int p) { return p == 0 ? first : (p <= first ? p - 1 : p); };
    auto normalized = [&](const disassemblerNode_c * n) {
      const std::vector<std::vector<cell_t>> w = worldCells(problem, n);
      std::vector<std::vector<cell_t>> o(w.size());
      for (unsigned int i = 0; i < w.size(); i++)
        o[orig(i)] = w[i];
      return configOf(o);
    };
    /* a turn result modulo rigid motions: a turn of a group with piece 0
     * is stored as the rest turning the other way, which differs from the
     * other order's result by a rotation and translation of everything.
     * configOf removes the translation; take the least of the 24 rotations */
    auto canonical = [&](const disassemblerNode_c * n) {
      const std::vector<std::vector<cell_t>> w = worldCells(problem, n);
      std::vector<std::vector<cell_t>> o(w.size());
      for (unsigned int i = 0; i < w.size(); i++)
        o[orig(i)] = w[i];
      config_t best;
      bool have = false;
      static const int perms[6][3] = { {0,1,2}, {0,2,1}, {1,0,2}, {1,2,0}, {2,0,1}, {2,1,0} };
      static const int parity[6] = { 1, -1, -1, 1, 1, -1 };
      for (int p = 0; p < 6; p++)
        for (int sg = 0; sg < 8; sg++) {
          const int sx = sg & 1 ? -1 : 1, sy = sg & 2 ? -1 : 1, sz = sg & 4 ? -1 : 1;
          if (parity[p] * sx * sy * sz != 1)
            continue;
          std::vector<std::vector<cell_t>> r(o.size());
          for (size_t i = 0; i < o.size(); i++)
            for (const cell_t & c : o[i]) {
              const int v[3] = { c.x, c.y, c.z };
              r[i].push_back({ sx * v[perms[p][0]], sy * v[perms[p][1]], sz * v[perms[p][2]] });
            }
          config_t c = configOf(r);
          if (!have || c < best) {
            best = c;
            have = true;
          }
        }
      return best;
    };

    movementAnalysator_c analysator(problem, bttest::settings(), context);
    std::vector<unsigned int> pieces;
    for (unsigned int i = 0; i < assembly->placementCount(); i++)
      pieces.push_back(i);

    std::vector<disassemblerNodePtr> nodes = { makeDisassemblerNode(assembly.get()) };
    std::set<config_t> seen = { normalized(nodes[0].get()) };
    for (size_t at = 0; at < nodes.size(); at++) {
      std::vector<disassemblerNodePtr> found;
      analysator.completeFind(nodes[at], pieces, &found);
      std::set<config_t> turns;
      for (const disassemblerNodePtr & n : found)
        if (n->isRotation())
          turns.insert(canonical(n.get()));
      turnsAt[first][normalized(nodes[at].get())] = turns;
      for (disassemblerNodePtr & n : found)
        if (!n->isRotation() && !n->is_separation() && nodes.size() < 400 && seen.insert(normalized(n.get())).second)
          nodes.push_back(std::move(n));
    }
  }

  size_t compared = 0, withTurns = 0;
  for (unsigned int first = 1; first < parts; first++)
    for (const auto & [state, turns] : turnsAt[first]) {
      auto it = turnsAt[0].find(state);
      if (it == turnsAt[0].end())
        continue;
      INFO("piece order " << first);
      if (turns != it->second) {
        size_t onlyHere = 0, onlyThere = 0;
        for (const config_t & t : turns)
          onlyHere += !it->second.count(t);
        for (const config_t & t : it->second)
          onlyThere += !turns.count(t);
        INFO("turns: " << turns.size() << " here, " << it->second.size() << " in order 0; "
             << onlyHere << " only here, " << onlyThere << " only in order 0");
        CHECK(turns == it->second);
      }
      compared++;
      withTurns += !turns.empty();
    }
  /* the orders must share enough states, and some of them must offer turns */
  CHECK(compared >= 2 * (parts - 1));
  CHECK(withTurns > 0);
}

TEST_CASE("optimizeTurns never measures more play than the turns were found at", "[rotations][disasm]") {

  /* the planner can miss a path the disassembly recorded (it wants its
   * margin); the recorded path still proves the turn at the model's play.
   * A planner given a single box decides nothing, so only the recorded
   * paths can prove the turns here */
  const problem_c & problem = *aaa().puzzle->getProblem(0);
  rotationSettings_t settings = withPlanner();
  settings.decide.maxBoxes = 1;
  REQUIRE(aaa().withRotations != nullptr);
  separation_c copy(aaa().withRotations.get());
  REQUIRE(copy.sumRotations() > 0);

  const turnPlay_t play = optimizeTurns(&copy, aaa().assemblies[0].get(), problem, settings);
  CHECK_FALSE(play.failed);
  CHECK(play.upper <= settings.model.play);
  CHECK(play.lower <= play.upper);
}

TEST_CASE("optimizeTurns reports its progress and stops when asked", "[rotations][disasm]") {

  const problem_c & problem = *aaa().puzzle->getProblem(0);
  const rotationSettings_t settings = withPlanner();
  const separation_c * found = aaa().withRotations.get();
  REQUIRE(found != nullptr);
  const unsigned int turns = found->sumRotations();
  REQUIRE(turns > 0);
  const assembly_c * assembly = aaa().assemblies[0].get();

  /* every turn counted, bounds measured, and the paths it keeps replay
   * clear at the model's play */
  {
    separation_c copy(found);
    std::atomic<unsigned int> done{ 0 };
    optimizeControl_t control;
    control.done = &done;
    const turnPlay_t play = optimizeTurns(&copy, assembly, problem, settings, control);
    CHECK(done == turns);
    CHECK_FALSE(play.stopped);
    CHECK(play.rotations);
    CHECK(play.upper > 0);
    CHECK(play.lower <= play.upper);
    CHECK(copy.movesText() == found->movesText());
    replay_c replay(problem, settings.model);
    replay.check(copy);
    CHECK(replay.rotations == turns);
  }

  /* stopped before the first turn: nothing done, nothing valid */
  {
    separation_c copy(found);
    std::atomic<bool> stop{ true };
    std::atomic<unsigned int> done{ 0 };
    optimizeControl_t control;
    control.stop = &stop;
    control.done = &done;
    const turnPlay_t play = optimizeTurns(&copy, assembly, problem, settings, control);
    CHECK(play.stopped);
    CHECK(done == 0);
  }
}

/* R4 of design/2026-12-13-qtgui-rotations.md: Stop of a slow solve that
 * turns pieces never waits on the planner. One disassembly of
 * AAA_most_rotations takes seconds in slow mode (minutes in larger
 * puzzles); a pause gives it up, stashes its assembly, and the next run
 * disassembles it again (disassemblerPool_c::requestStop). Measured
 * 2026-12-14: 12 s before, 16 ms after */
TEST_CASE("a slow solve of a puzzle that needs turns stops within a bound", "[rotations][disasm]") {
  std::unique_ptr<puzzle_c> p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  problem_c & problem = *p->getProblem(0);
  problem.removeAllSolutions();
  solverSettings_t s = bttest::withThreads(GENERATE(1u, 2u));
  s.rotation.mode = ROTATION_SLOW;
  const int flags = solveThread_c::PAR_REDUCE | solveThread_c::PAR_DISASSM | solveThread_c::PAR_ROTATION_MOVES;
  /* the tables first, held for the test: a stop does not cut their build
   * short (a disassembler waits for them, rotationContext_c::tables), and
   * under coverage the build outlasts the wait below. What is bounded here
   * is the planner. */
  const std::shared_ptr<rotationContext_c> tables = rotationContextFor(problem, s.rotation);
  REQUIRE(tables);
  tables->tables();
  {
    solveThread_c t(problem, flags, s);
    REQUIRE(t.start());
    // the one assembly is found at once; its disassembly takes the rest
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    REQUIRE(t.currentAction() != solveThread_c::ACT_FINISHED);
    const auto t0 = std::chrono::steady_clock::now();
    t.stop();
    while (t.currentAction() != solveThread_c::ACT_PAUSING && t.currentAction() != solveThread_c::ACT_FINISHED
           && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60))
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2));
    CHECK(t.currentAction() == solveThread_c::ACT_PAUSING);
  }
  // nothing given up was kept as a result: no solution, the assembly stashed
  CHECK(problem.getNumberOfSavedSolutions() == 0);
  CHECK(problem.getSolveState() == SS_SOLVING);

  // the next run disassembles it, as one that was never stopped
  solveThread_c again(problem, flags, s);
  REQUIRE(again.start());
  // some 20 s here; a slow CI runner needed over 120 s under coverage (2026-12-22)
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(400);
  while (again.currentAction() != solveThread_c::ACT_FINISHED && again.currentAction() != solveThread_c::ACT_PAUSING
         && std::chrono::steady_clock::now() < until)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  REQUIRE(again.currentAction() == solveThread_c::ACT_FINISHED);
  REQUIRE(problem.getNumberOfSavedSolutions() == 1);
  REQUIRE(problem.getSavedSolution(0)->getDisassembly() != nullptr);
  CHECK(problem.getSavedSolution(0)->getDisassembly()->sumRotations() > 0);
  CHECK(problem.getNumSolutions() == 1);
}