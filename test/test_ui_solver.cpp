/* Tests for btui's solver rules: what the Solver workspace's cards ask of the
 * solver and show of its results (C19, C20).
 */
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "../src/uicore/solver.h"

#include "../src/lib/assembly.h"
#include "../src/lib/disassembler_0.h"
#include "../src/lib/disassembly.h"
#include "../src/lib/disasmtomoves.h"
#include "../src/lib/problem.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/rotationtables.h"
#include "../src/lib/solution.h"
#include "../src/lib/solvethread.h"
#include "../src/lib/voxel.h"
#include "../src/tools/xml.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <memory>
#include <random>
#include <sstream>
#include <thread>
#include <unordered_map>

using namespace btui;

namespace {

  /* the problem solved to the end with these options, as the GUI would */
  void solve(problem_c & prob, const SolverOptions & o) {
    const SolverParameters par = solverParameters(o);
    solveThread_c t(prob, par.flags, bttest::withThreads(1));
    t.setSortMethod(par.sortMethod);
    t.setSolutionLimits(par.limit, par.drop);
    t.setLiveSort(par.liveSort);
    REQUIRE(t.start());
    while (t.currentAction() != solveThread_c::ACT_FINISHED && t.currentAction() != solveThread_c::ACT_ERROR)
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    REQUIRE(t.currentAction() == solveThread_c::ACT_FINISHED);
  }

  SolutionFacts fact(int index, unsigned assembly, int pieces, int moves = -1, std::vector<unsigned> level = {}) {
    SolutionFacts f;
    f.index = index;
    f.assembly = assembly;
    f.pieces = pieces;
    f.moves = moves;
    f.level = std::move(level);
    f.da = moves >= 0 ? DaState::Stored : DaState::NotChecked;
    return f;
  }
}

// --- the search options -----------------------------------------------------

TEST_CASE("Don't keep the disassemblies implies the disassembly check", "[ui][solver]") {
  // AC-C19-02
  SolverOptions o;
  CHECK_FALSE(checksDisassembly(o));
  o.dropDisassemblies = true;
  CHECK(checksDisassembly(o));
  CHECK(normalised(o).disassemble);
  const SolverParameters p = solverParameters(o);
  CHECK((p.flags & solveThread_c::PAR_DISASSM) != 0);
  CHECK((p.flags & solveThread_c::PAR_DROP_DISASSEMBLIES) != 0);
}

TEST_CASE("Level and Moves need the disassembly and fall back to the search order", "[ui][solver]") {
  // AC-C19-03
  SolverOptions o;
  CHECK(o.sort == SearchSort::Moves);                  // the default
  CHECK_FALSE(searchSortAvailable(o, SearchSort::Level));
  CHECK_FALSE(searchSortAvailable(o, SearchSort::Moves));
  CHECK(searchSortAvailable(o, SearchSort::Pieces));
  CHECK(effectiveSort(o) == SearchSort::Id);
  CHECK(solverParameters(o).sortMethod == solveThread_c::SRT_UNSORT);
  o.disassemble = true;
  CHECK(effectiveSort(o) == SearchSort::Moves);
  CHECK(solverParameters(o).sortMethod == solveThread_c::SRT_COMPLETE_MOVES);
  o.sort = SearchSort::Level;
  CHECK(solverParameters(o).sortMethod == solveThread_c::SRT_LEVEL);
  o.sort = SearchSort::Pieces;
  CHECK(solverParameters(o).sortMethod == solveThread_c::SRT_UNSORT);
  CHECK(solverParameters(o).liveSort == 3);
}

TEST_CASE("the options map onto the solver's flags and limits", "[ui][solver]") {
  SolverOptions o;
  CHECK(solverParameters(o).flags == solveThread_c::PAR_REDUCE);
  o.thoroughRotation = true;
  o.keepEvery = 3;
  o.limit = 0;                                         // below the solver's bounds
  const SolverParameters p = solverParameters(o);
  // Just count, Keep mirror and Keep rotated are not offered (#226 drops the last two)
  CHECK(p.flags == (solveThread_c::PAR_REDUCE | solveThread_c::PAR_COMPLETE_ROTATIONS));
  CHECK(p.drop == 3);
  CHECK(p.limit == 1);
}

TEST_CASE("the Search options count the rows changed from their defaults", "[ui][solver]") {
  // AC-C19-03: "· n changed"
  SolverOptions o;
  CHECK(changedOptions(o) == 0);
  o.disassemble = true;                                // not a Search options row
  CHECK(changedOptions(o) == 0);
  o.thoroughRotation = true;
  o.limit = 50;
  o.sort = SearchSort::Level;
  CHECK(changedOptions(o) == 3);
  o.dropDisassemblies = true;                          // a Search options row since 2026-12-10
  CHECK(changedOptions(o) == 4);
}

TEST_CASE("the facts carry the play a disassembly was measured to need", "[ui][solver][rotations]") {
  auto p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  auto g = prob.lockSolutions();
  CHECK(solutionFacts(prob)[0].turns > 0);
  CHECK_FALSE(solutionFacts(prob)[0].play);

  solutionPlay_t play;
  play.upper = 0.004;
  play.lower = 0.0021;
  play.bevel = 0.03;
  prob.getSavedSolution(0)->setPlay(play);
  REQUIRE(solutionFacts(prob)[0].play);
  CHECK(*solutionFacts(prob)[0].play == MeasuredPlay{ 0.004, 0.0021, 0.03, false, 0, 0, 0 });

  play.hasBevel = true;
  play.bevelPlay = 0.002;
  play.bevelUpper = 0.05;
  play.bevelLower = 0.04;
  prob.getSavedSolution(0)->setPlay(play);
  CHECK(*solutionFacts(prob)[0].play == MeasuredPlay{ 0.004, 0.0021, 0.03, true, 0.05, 0.04, 0.002 });
}

TEST_CASE("the rotation search is a Search options row only where the pieces may rotate", "[ui][solver][rotations]") {
  SolverOptions o;
  CHECK(o.rotation == RotationSearch::Balanced);
  o.rotation = RotationSearch::Slow;
  CHECK(changedOptions(o) == 0);
  CHECK(changedOptions(o, true) == 1);
}

TEST_CASE("the rotation search gives the mode, and turns only with the disassembly checked", "[ui][solver][rotations]") {
  SolverOptions o;
  CHECK(rotationMode(o, false) == ROTATION_OFF);
  CHECK(rotationMode(o, true) == ROTATION_BALANCED);
  o.rotation = RotationSearch::Fast;
  CHECK(rotationMode(o, true) == ROTATION_FAST);
  o.rotation = RotationSearch::Slow;
  CHECK(rotationMode(o, true) == ROTATION_SLOW);

  // assemblies only: nothing to turn
  CHECK_FALSE(solverParameters(o, true).flags & solveThread_c::PAR_ROTATION_MOVES);
  o.disassemble = true;
  CHECK(solverParameters(o, true).flags & solveThread_c::PAR_ROTATION_MOVES);
  CHECK_FALSE(solverParameters(o, false).flags & solveThread_c::PAR_ROTATION_MOVES);
  CHECK_FALSE(solverParameters(o).flags & solveThread_c::PAR_ROTATION_MOVES);
}

// --- the run ------------------------------------------------------------------

TEST_CASE("the Run buttons follow the state table", "[ui][solver]") {
  // AC-C19-04, OQ-29
  RunFacts f;
  f.problem = f.solvable = true;
  f.solveState = SS_UNSOLVED;
  CHECK(runState(f) == RunState::Idle);
  CHECK(runButtons(f) == RunButtons{ true, true, false, false });

  f.threadHere = true;
  f.action = solveThread_c::ACT_PREPARATION;
  CHECK(runState(f) == RunState::Preparing);
  CHECK(runButtons(f) == RunButtons{ false, false, false, true });

  f.action = solveThread_c::ACT_ASSEMBLING;
  CHECK(runState(f) == RunState::Running);
  CHECK(runButtons(f).stop);
  CHECK(activity(f) == Activity::Assembling);

  f.action = solveThread_c::ACT_WAIT_TO_STOP;
  CHECK(runState(f) == RunState::Stopping);
  CHECK(runButtons(f) == RunButtons{});

  // stopped: Continue resumes
  f.threadHere = false;
  f.action = -1;
  f.solveState = SS_SOLVING;
  f.canContinue = true;
  CHECK(runState(f) == RunState::Paused);
  CHECK(runButtons(f) == RunButtons{ true, true, true, false });

  // prepared: the same buttons, the state named Ready
  f.prepared = true;
  CHECK(runState(f) == RunState::Ready);
  CHECK(activity(f) == Activity::Ready);
  CHECK(runButtons(f).cont);

  f.prepared = false;
  f.solveState = SS_SOLVED;
  CHECK(runState(f) == RunState::Finished);
  CHECK(runButtons(f) == RunButtons{ true, true, false, false });
}

TEST_CASE("nothing runs while another problem is solved or an analysis runs", "[ui][solver]") {
  RunFacts f;
  f.problem = f.solvable = true;
  f.threadElsewhere = true;
  CHECK(runButtons(f) == RunButtons{});
  f.threadElsewhere = false;
  f.busy = true;
  CHECK(runButtons(f) == RunButtons{});
  f.busy = false;
  f.solvable = false;
  CHECK_FALSE(runButtons(f).start);
}

TEST_CASE("an analysis is stopped with Stop, from any problem, and nothing else runs meanwhile", "[ui][solver]") {
  RunFacts f;
  f.problem = f.solvable = true;
  f.solveState = SS_SOLVED;
  f.busy = f.analysing = true;
  CHECK(runButtons(f) == RunButtons{ false, false, false, true });
  // another problem selected meanwhile, unsolved: still Stop, and only Stop
  f.solveState = SS_UNSOLVED;
  CHECK(runButtons(f) == RunButtons{ false, false, false, true });
  // told to stop: nothing to press until it has
  f.analysing = false;
  CHECK(runButtons(f) == RunButtons{});
  // nothing without a problem, whatever else is said
  f.problem = false;
  f.analysing = true;
  CHECK(runButtons(f) == RunButtons{});
}

TEST_CASE("time is said in the largest unit that fits, as legacy", "[ui][solver]") {
  using U = TimeText::Unit;
  CHECK(timeText(0) == TimeText{ U::Seconds, 0 });
  CHECK(timeText(59.9) == TimeText{ U::Seconds, 59 });
  CHECK(timeText(90) == TimeText{ U::Minutes, 1.5 });
  CHECK(timeText(3 * 3600) == TimeText{ U::Hours, 3 });
  CHECK(timeText(36 * 3600) == TimeText{ U::Days, 1.5 });
  CHECK(timeText(1e30).unit == U::Ages);
  CHECK(timeText(-5) == TimeText{ U::Seconds, 0 });
}

TEST_CASE("time left is estimated once the progress passes about 6 percent", "[ui][solver]") {
  CHECK_FALSE(timeLeft(10, 0).has_value());
  CHECK_FALSE(timeLeft(10, 0.05).has_value());
  REQUIRE(timeLeft(10, 0.1).has_value());
  CHECK(*timeLeft(10, 0.1) == 90);
  CHECK(*timeLeft(10, 1.0) == 0);
}

// --- the solutions --------------------------------------------------------------

TEST_CASE("a click on the active column reverses, another starts in its own direction", "[ui][solver]") {
  ListSort s;
  CHECK(s == ListSort{ ListKey::Number, false });
  s = clickSort(s, ListKey::Number);
  CHECK(s == ListSort{ ListKey::Number, true });
  s = clickSort(s, ListKey::Moves);
  CHECK(s == ListSort{ ListKey::Moves, true });       // best first
  s = clickSort(s, ListKey::Moves);
  CHECK(s == ListSort{ ListKey::Moves, false });
  CHECK(clickSort(s, ListKey::Pieces) == ListSort{ ListKey::Pieces, true });
  CHECK(clickSort(s, ListKey::Level) == ListSort{ ListKey::Level, true });
}

TEST_CASE("the list shows what can be taken apart when the disassembly is checked", "[ui][solver]") {
  // AC-C20-03
  std::vector<SolutionFacts> all = { fact(0, 4, 3, 10, { 9, 1 }), fact(1, 2, 3), fact(2, 7, 4, 6, { 4, 2 }) };
  all[1].da = DaState::Cannot;
  CHECK(shownSolutions(all, false, {}) == std::vector<int>{ 1, 0, 2 });     // by number
  CHECK(shownSolutions(all, true, {}) == std::vector<int>{ 0, 2 });
  CHECK(shownSolutions(all, true, { ListKey::Moves, true }) == std::vector<int>{ 0, 2 });
  CHECK(shownSolutions(all, true, { ListKey::Moves, false }) == std::vector<int>{ 2, 0 });
  CHECK(shownSolutions(all, false, { ListKey::Pieces, true }) == std::vector<int>{ 2, 1, 0 });   // ties by number
  CHECK(shownSolutions({}, true, {}).empty());
}

TEST_CASE("sorting by level compares the moves piece by piece, unknown last when best first", "[ui][solver]") {
  std::vector<SolutionFacts> all = { fact(0, 1, 3, 5, { 3, 2 }), fact(1, 2, 3, 5, { 3, 1, 1 }), fact(2, 3, 3),
                                     fact(3, 4, 3, 4, { 4 }) };
  CHECK(shownSolutions(all, false, { ListKey::Level, true }) == std::vector<int>{ 3, 0, 1, 2 });
}

TEST_CASE("the best row is the sort's best by level or moves, and a tie stays where it is", "[ui][solver]") {
  std::vector<SolutionFacts> all = { fact(0, 1, 3, 5, { 3, 2 }), fact(1, 2, 3, 6, { 4, 2 }), fact(2, 3, 3, 9, { 4, 2 }),
                                     fact(3, 4, 3) };
  CHECK(startSort == ListSort{ ListKey::Level, true });
  // by level: solutions 2 and 3 are equally good
  std::vector<int> shown = shownSolutions(all, false, startSort);
  REQUIRE(shown == std::vector<int>{ 1, 2, 0, 3 });
  CHECK(bestRow(all, shown, startSort, -1) == 0);
  CHECK(bestRow(all, shown, startSort, 0) == 0);
  CHECK(bestRow(all, shown, startSort, 1) == 1);      // as good: it stays
  CHECK(bestRow(all, shown, startSort, 2) == 0);
  CHECK(bestRow(all, shown, startSort, 99) == 0);
  // worst first: the best is at the end
  const ListSort up{ ListKey::Moves, false };
  shown = shownSolutions(all, false, up);
  REQUIRE(shown == std::vector<int>{ 3, 0, 1, 2 });
  CHECK(bestRow(all, shown, up, 0) == 3);
  // nothing better or worse by number or pieces, nor without a disassembly
  CHECK(bestRow(all, shown, { ListKey::Number, true }, 0) == -1);
  CHECK(bestRow(all, shown, { ListKey::Pieces, true }, 0) == -1);
  CHECK(bestRow({}, {}, startSort, -1) == -1);
  const std::vector<SolutionFacts> plain = { fact(0, 1, 3), fact(1, 2, 3) };
  CHECK(sortInEffect(plain, startSort) == ListSort{ ListKey::Number, false });
  CHECK(bestRow(plain, { 0, 1 }, startSort, 0) == -1);
}

TEST_CASE("Level and Moves are offered once some solution has disassembly information", "[ui][solver]") {
  std::vector<SolutionFacts> all = { fact(0, 1, 3), fact(1, 2, 3) };
  CHECK_FALSE(listKeyAvailable(all, ListKey::Level));
  CHECK(listKeyAvailable(all, ListKey::Pieces));
  // an unavailable key sorts by number
  CHECK(shownSolutions(all, false, { ListKey::Moves, true }) == std::vector<int>{ 0, 1 });
  all[1].moves = 3;
  CHECK(listKeyAvailable(all, ListKey::Moves));
}

TEST_CASE("Before and After follow the list as shown, All and w/o DA reach hidden rows", "[ui][solver]") {
  // OQ-25 and the product owner's rule for Before / After
  std::vector<SolutionFacts> all = { fact(0, 1, 3, 9, { 9 }), fact(1, 2, 3), fact(2, 3, 3, 2, { 2 }),
                                     fact(3, 4, 3, 5, { 5 }) };
  const std::vector<int> shown = shownSolutions(all, true, { ListKey::Moves, true });   // 0, 3, 2
  REQUIRE(shown == std::vector<int>{ 0, 3, 2 });
  CHECK(toRemove(all, shown, 1, RemoveKind::At) == std::vector<int>{ 3 });
  CHECK(toRemove(all, shown, 1, RemoveKind::Before) == std::vector<int>{ 0 });
  CHECK(toRemove(all, shown, 1, RemoveKind::After) == std::vector<int>{ 2 });
  CHECK(toRemove(all, shown, 1, RemoveKind::WithoutDisassembly) == std::vector<int>{ 1 });
  CHECK(toRemove(all, shown, 1, RemoveKind::All) == std::vector<int>{ 0, 1, 2, 3 });
  // nothing selected: the row-relative ones remove nothing
  CHECK(toRemove(all, shown, -1, RemoveKind::At).empty());
  CHECK(toRemove(all, shown, 7, RemoveKind::After).empty());
}

TEST_CASE("after a removal the selection keeps its solution or takes the next", "[ui][solver]") {
  CHECK(rowAfterRemoval(3, 3, 5) == 0);    // Before
  CHECK(rowAfterRemoval(3, 0, 5) == 3);    // At: the next one took its place
  CHECK(rowAfterRemoval(4, 0, 4) == 3);    // At the last: the new last
  CHECK(rowAfterRemoval(2, 0, 0) == -1);
}

TEST_CASE("a removal counts the rows above the selection and says whether it goes", "[ui][solver]") {
  std::vector<SolutionFacts> all = { fact(0, 1, 3, 9, { 9 }), fact(1, 2, 3), fact(2, 3, 3, 2, { 2 }),
                                     fact(3, 4, 3, 5, { 5 }) };
  const std::vector<int> shown = shownSolutions(all, true, { ListKey::Moves, true });   // rows: 0, 3, 2
  // the second row (saved 3) selected
  Removal r = removal(all, shown, 1, RemoveKind::Before, 3);
  CHECK(r.gone == std::vector<int>{ 0 });
  CHECK(r.above == 1);
  CHECK_FALSE(r.selectedGone);
  CHECK(rowAfterRemoval(1, r.above, 2) == 0);      // it keeps its solution, a row up
  r = removal(all, shown, 1, RemoveKind::At, 3);
  CHECK(r.above == 0);
  CHECK(r.selectedGone);
  r = removal(all, shown, 1, RemoveKind::After, 3);
  CHECK(r.gone == std::vector<int>{ 2 });
  CHECK(r.above == 0);
  CHECK_FALSE(r.selectedGone);
  // w/o DA takes a hidden one: no row above it goes
  r = removal(all, shown, 1, RemoveKind::WithoutDisassembly, 3);
  CHECK(r.gone == std::vector<int>{ 1 });
  CHECK(r.above == 0);
  r = removal(all, shown, 2, RemoveKind::All, 2);
  CHECK(r.above == 2);
  CHECK(r.selectedGone);
  // nothing selected
  r = removal(all, shown, -1, RemoveKind::All, -1);
  CHECK(r.gone.size() == 4);
  CHECK(r.above == 0);
  CHECK_FALSE(r.selectedGone);
}

TEST_CASE("the list without rows says why", "[ui][solver]") {
  ListFacts f;
  CHECK(emptyList(f) == EmptyList::NoProblem);
  f.problem = true;
  f.rowsShown = true;
  CHECK(emptyList(f) == EmptyList::NotEmpty);
  f.rowsShown = false;
  f.threadHere = true;
  CHECK(emptyList(f) == EmptyList::Searching);
  f.threadHere = false;
  f.anySaved = true;                      // saved, all hidden by the check
  CHECK(emptyList(f) == EmptyList::NoneDisassemblable);
  f.anySaved = false;
  f.solveState = SS_UNSOLVED;
  CHECK(emptyList(f) == EmptyList::NeverRun);
  f.solveState = SS_UNKNOWN;
  CHECK(emptyList(f) == EmptyList::NeverRun);
  f.solveState = SS_SOLVING;              // prepared, or stopped before the first
  CHECK(emptyList(f) == EmptyList::NotFinished);
  f.solveState = SS_SOLVED;
  CHECK(emptyList(f) == EmptyList::NoAssemblies);
  f.assemblies = 12;
  f.checksDisassembly = true;
  CHECK(emptyList(f) == EmptyList::NoneDisassemblable);
  f.solutions = 1;
  CHECK(emptyList(f) == EmptyList::NoneKept);
  f.checksDisassembly = false;
  f.solutions = 0;
  CHECK(emptyList(f) == EmptyList::NoneKept);
  f.solveState = SS_SOLVING;              // stopped after some were found, none kept
  CHECK(emptyList(f) == EmptyList::NoneKept);
}

TEST_CASE("no solution shown: why, and how many assemblies were found", "[ui][solver]") {
  std::vector<SolutionFacts> all = { fact(0, 1, 3), fact(1, 2, 3) };
  CHECK(noneShown(all, false, 7ul) == NoneShownWhy{ NoneShown::NotKept, 2 });
  CHECK(noneShown(all, true, 7ul) == NoneShownWhy{ NoneShown::NotChecked, 2 });
  all[0].da = all[1].da = DaState::Cannot;
  CHECK(noneShown(all, true, std::nullopt) == NoneShownWhy{ NoneShown::NoneApart, 2 });
  // none saved: the problem's count, when it is known
  CHECK(noneShown({}, true, 7ul).found == 7);
  CHECK(noneShown({}, true, std::nullopt).found == 0);
}

TEST_CASE("a problem's first options check the disassembly when its file did", "[ui][solver]") {
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  CHECK(defaultOptions(prob, true).disassemble);
  CHECK(defaultOptions(prob, false) == SolverOptions{});      // the grid cannot take pieces apart
  prob.removeAllSolutions();
  CHECK(defaultOptions(prob, true) == SolverOptions{});
  solve(prob, SolverOptions{});                               // assemblies only: nothing checked
  CHECK_FALSE(defaultOptions(prob, true).disassemble);

  // what its search was run with, whatever that found
  searchSettings_t set;
  set.disassemble = true;
  set.keepDisassemblies = false;
  set.thoroughRotationCheck = true;
  set.sort = SEARCH_SORT_PIECES;
  set.limit = 1000;
  set.keepEvery = 3;
  prob.noteSearchSettings(set);
  const SolverOptions o = defaultOptions(prob, true);
  CHECK((o.disassemble && o.dropDisassemblies && o.thoroughRotation));
  CHECK((o.sort == SearchSort::Pieces && o.limit == 1000 && o.keepEvery == 3));
  CHECK_FALSE(checksDisassembly(defaultOptions(prob, false)));    // the grid cannot take pieces apart
}

TEST_CASE("an analysis's results go to their solutions by assembly number", "[ui][solver]") {
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.removeAllSolutions();
  solve(prob, SolverOptions{});
  auto g = prob.lockSolutions();
  REQUIRE(prob.getNumberOfSavedSolutions() == 12);
  // what the worker hands over: each assembly's disassembly, or none
  auto analyse = [&](std::vector<unsigned> indices) {
    std::vector<AnalysisResult> out;
    disassembler_0_c dis(prob, bttest::settings());
    for (unsigned i : indices) {
      assembly_c a(prob.getSavedSolution(i)->getAssembly());
      out.push_back({ i, prob.getSavedSolution(i)->getAssemblyNumber(), dis.disassemble(&a) });
    }
    return out;
  };
  std::vector<SolutionKey> cannot;
  std::vector<AnalysisResult> results = analyse({ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 });
  const int apart = int(std::count_if(results.begin(), results.end(), [](const AnalysisResult & r) { return r.tree != nullptr; }));
  CHECK(apart == 1);                      // Pelikan: one of the twelve comes apart
  std::vector<unsigned> numbers;
  for (const AnalysisResult & r : results)
    numbers.push_back(r.assembly);
  const StoredAnalysis first = storeAnalysis(prob, results, cannot);
  CHECK(first.assemblies == numbers);
  CHECK(first.kept == 0);
  CHECK(cannot.size() == 11);
  CHECK(std::is_sorted(cannot.begin(), cannot.end()));
  const std::vector<SolutionKey> keys = solutionKeys(prob);
  for (unsigned i = 0; i < 12; i++) {
    const solution_c * s = prob.getSavedSolution(i);
    CHECK((s->getDisassembly() != nullptr) == !std::binary_search(cannot.begin(), cannot.end(), keys[i]));
  }

  // a result whose solution is no longer where it was copied from is dropped
  results = analyse({ 0, 5 });
  const unsigned fifth = prob.getSavedSolution(5)->getAssemblyNumber();
  prob.removeSolution(0);
  results[1].index = 4;                   // the fifth moved up: where the caller would look
  const StoredAnalysis second = storeAnalysis(prob, results, cannot);
  CHECK(second.assemblies == std::vector<unsigned>{ fifth });
  CHECK(std::binary_search(cannot.begin(), cannot.end(), SolutionKey{ fifth, 0 })
        == (prob.getSavedSolution(4)->getDisassembly() == nullptr));
}

TEST_CASE("an analysis that finds nothing keeps a stored disassembly", "[ui][solver]") {
  /* A disassembly found with turns, which this analysis does not search
   * (#231): legacy keeps it (cb_AddDisasm only ever sets one), and so does
   * storeAnalysis, without calling the assembly one that cannot come apart. */
  auto p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  auto g = prob.lockSolutions();
  REQUIRE(prob.getNumberOfSavedSolutions() == 1);
  const separation_c * stored = prob.getSavedSolution(0)->getDisassembly();
  REQUIRE(stored != nullptr);
  REQUIRE(stored->sumRotations() > 0);
  const std::string level = stored->movesText();

  std::vector<AnalysisResult> results;
  {
    disassembler_0_c dis(prob, bttest::settings());
    assembly_c a(prob.getSavedSolution(0)->getAssembly());
    results.push_back({ 0, prob.getSavedSolution(0)->getAssemblyNumber(), dis.disassemble(&a) });
  }
  REQUIRE(results[0].tree == nullptr);    // without turns it does not come apart
  std::vector<SolutionKey> cannot;
  const StoredAnalysis out = storeAnalysis(prob, results, cannot);
  CHECK(out.kept == 1);
  CHECK(out.assemblies.size() == 1);
  CHECK(cannot.empty());
  REQUIRE(prob.getSavedSolution(0)->getDisassembly() != nullptr);
  CHECK(prob.getSavedSolution(0)->getDisassembly()->movesText() == level);
  // the list says how many turns it has
  CHECK(solutionFacts(prob)[0].turns == stored->sumRotations());
  CHECK(solutionFacts(prob)[0].da == DaState::Stored);

  SECTION("a level kept without its moves is kept too") {
    prob.getSavedSolution(0)->removeDisassembly();      // keeps the level
    REQUIRE(prob.getSavedSolution(0)->getDisassemblyInfo() != nullptr);
    disassembler_0_c dis(prob, bttest::settings());
    assembly_c a(prob.getSavedSolution(0)->getAssembly());
    results.clear();
    results.push_back({ 0, prob.getSavedSolution(0)->getAssemblyNumber(), dis.disassemble(&a) });
    CHECK(storeAnalysis(prob, results, cannot).kept == 1);
    CHECK(cannot.empty());
    CHECK(solutionFacts(prob)[0].da == DaState::LevelOnly);
  }
}

TEST_CASE("an analysis that skipped turns gives no final verdict", "[ui][solver]") {
  /* a limit kept turns out of the search (rotationContext_c::getSkipped):
   * none found says nothing then, and takes back what was said before */
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.removeAllSolutions();
  solve(prob, SolverOptions{});
  auto g = prob.lockSolutions();
  REQUIRE(prob.getNumberOfSavedSolutions() == 12);
  const std::vector<SolutionKey> keys = solutionKeys(prob);
  auto none = [&](unsigned i, bool skipped) {
    return AnalysisResult{ i, prob.getSavedSolution(i)->getAssemblyNumber(), nullptr, 0, skipped };
  };
  std::vector<SolutionKey> cannot;
  std::vector<AnalysisResult> results;
  results.push_back(none(0, false));
  results.push_back(none(1, true));
  results.push_back(none(2, false));
  const StoredAnalysis first = storeAnalysis(prob, results, cannot);
  CHECK(first.assemblies.size() == 3);
  CHECK(first.open == 1);
  CHECK(first.kept == 0);
  CHECK(cannot == std::vector<SolutionKey>{ keys[0], keys[2] });
  CHECK(solutionFacts(prob, cannot)[1].da == DaState::NotChecked);

  results.clear();
  results.push_back(none(0, true));
  CHECK(storeAnalysis(prob, results, cannot).open == 1);
  CHECK(cannot == std::vector<SolutionKey>{ keys[2] });
}

namespace {
  /* the puzzle as a file without asmNum would bring it (older files): saved,
   * its solutions' numbers taken out, read again -- every one reads as 0 */
  std::unique_ptr<puzzle_c> withoutAssemblyNumbers(const puzzle_c & p) {
    std::ostringstream out;
    p.save(out);
    std::string text = out.str();
    const std::string attr = " asmNum=\"";
    for (size_t at = text.find(attr); at != std::string::npos; at = text.find(attr, at))
      text.erase(at, text.find('"', at + attr.size()) + 1 - at);
    std::istringstream in(text);
    return puzzle_c::load(in);
  }
}

TEST_CASE("solutions sharing an assembly number are told apart by their twin", "[ui][solver]") {
  auto solved = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(solved);
  solved->getProblem(0)->removeAllSolutions();
  solve(*solved->getProblem(0), SolverOptions{});
  auto p = withoutAssemblyNumbers(*solved);
  problem_c & prob = *p->getProblem(0);
  auto g = prob.lockSolutions();
  const std::vector<SolutionKey> keys = solutionKeys(prob);
  REQUIRE(keys.size() == 12);
  for (unsigned i = 0; i < 12; i++)
    CHECK(keys[i] == SolutionKey{ 0, i });
  CHECK(savedIndexOf(keys, { 0, 5 }) == 5);
  CHECK(savedIndexOf(keys, { 0, 12 }) == -1);

  // the facts carry it, and a "cannot" mark names one of them only
  const auto marked = solutionFacts(prob, { SolutionKey{ 0, 5 } });
  for (unsigned i = 0; i < 12; i++) {
    CHECK(marked[i].twin == i);
    CHECK((marked[i].da == DaState::Cannot) == (i == 5));
  }

  // the list reads them whole (one number twelve times) and keeps them apart
  SolutionList list;
  list.read(prob, {}, false, {});
  REQUIRE(list.all().size() == 12);
  for (int r = 0; r < 12; r++)
    CHECK(list.all()[size_t(list.shown()[size_t(r)])].index == r);   // twins in their saved order
  list.read(prob, {}, false, { ListKey::Number, true });
  CHECK(list.all()[size_t(list.shown()[0])].index == 11);            // and reversed with the numbers

  // an analysis's result goes to the solution it was copied from, not the first
  std::vector<AnalysisResult> results;
  {
    disassembler_0_c dis(prob, bttest::settings());
    for (unsigned i : { 5u, 7u }) {
      assembly_c a(prob.getSavedSolution(i)->getAssembly());
      results.push_back({ i, 0, dis.disassemble(&a), i });   // the twin it carries
    }
  }
  std::vector<bool> apart;
  for (const AnalysisResult & r : results)
    apart.push_back(r.tree != nullptr);
  std::vector<SolutionKey> cannot;
  storeAnalysis(prob, results, cannot);
  for (unsigned i = 0; i < 12; i++) {
    const bool analysed = i == 5 || i == 7;
    const bool found = analysed && apart[i == 5 ? 0 : 1];
    CHECK((prob.getSavedSolution(i)->getDisassembly() != nullptr) == found);
    CHECK(std::binary_search(cannot.begin(), cannot.end(), SolutionKey{ 0, i }) == (analysed && !found));
  }
}

TEST_CASE("keys move up when an earlier twin is removed", "[ui][solver]") {
  // numbers 4, 0, 0, 7, 0: the zeros are twins 0, 1, 2
  const std::vector<SolutionKey> before = { { 4, 0 }, { 0, 0 }, { 0, 1 }, { 7, 0 }, { 0, 2 } };
  // the first zero and the 7 removed: the other zeros become twins 0 and 1
  CHECK(keysAfterRemoval(before, { 1, 3 }, { { 0, 1 }, { 0, 2 }, { 4, 0 } })
        == std::vector<SolutionKey>{ { 0, 0 }, { 0, 1 }, { 4, 0 } });
  // a key removed is left out; one not there at all too
  CHECK(keysAfterRemoval(before, { 1 }, { { 0, 0 }, { 9, 0 } }).empty());
  // nothing removed: the same keys, ascending
  CHECK(keysAfterRemoval(before, {}, { { 7, 0 }, { 0, 2 } }) == std::vector<SolutionKey>{ { 0, 2 }, { 7, 0 } });
}

// --- the list kept between reads ------------------------------------------------

namespace {

  /* a saved list as a solve leaves it, for SolutionList::read */
  struct FakeList {
    std::vector<SolutionFacts> saved;
    int factsRead = 0;
    SolutionList::Basis basis;

    SolutionList::Source source(void) {
      SolutionList::Source s;
      s.count = unsigned(saved.size());
      s.assembly = [this](unsigned i) { return saved[i].assembly; };
      s.facts = [this](unsigned i, unsigned twin) { factsRead++; SolutionFacts f = saved[i]; f.twin = twin; return f; };
      return s;
    }
    SolutionList::Change read(SolutionList & l, bool only, ListSort sort) {
      return l.read(source(), basis, only, sort);
    }
  };

  /* the rows as assembly numbers */
  std::vector<unsigned> rowsOf(const std::vector<SolutionFacts> & all, const std::vector<int> & shown) {
    std::vector<unsigned> out;
    for (int r : shown)
      out.push_back(all[size_t(r)].assembly);
    return out;
  }

  /* what a view does with a Change: the rows it had, made the rows now */
  void apply(std::vector<unsigned> & rows, const SolutionList::Change & ch, const std::vector<unsigned> & now) {
    if (ch.reset) {
      rows = now;
      return;
    }
    for (auto it = ch.removed.rbegin(); it != ch.removed.rend(); ++it)
      rows.erase(rows.begin() + *it);
    for (int r : ch.inserted)
      rows.insert(rows.begin() + r, now[size_t(r)]);
  }
}

TEST_CASE("the kept list's rows are shownSolutions' through adds, removals and sorts", "[ui][solver]") {
  // a solve adding solutions at any place of the saved list, some removed at
  // the limit, the sort and the filter changed now and then: the rows always
  // shownSolutions' over the list, and the changes reported make them
  std::mt19937 rng(20261115);
  FakeList src;
  SolutionList list;
  std::vector<unsigned> view;
  unsigned next = 0;
  ListSort sort;
  bool only = false;
  const ListSort sorts[] = { {}, { ListKey::Number, true }, { ListKey::Moves, true }, { ListKey::Moves, false },
                             { ListKey::Level, true }, { ListKey::Pieces, true }, { ListKey::Pieces, false } };
  for (int step = 0; step < 400; step++) {
    const int adds = int(rng() % 12);
    for (int k = 0; k < adds; k++) {
      // assembly numbers mostly rising, as a solve finds them; moves known once past the first steps
      next += 1 + rng() % 3;
      const bool known = step > 20 || rng() % 2;
      SolutionFacts f = fact(0, next, int(3 + rng() % 3), known ? int(rng() % 9) : -1,
                             known ? std::vector<unsigned>{ unsigned(rng() % 4), unsigned(rng() % 3) } : std::vector<unsigned>{});
      if (known && rng() % 5 == 0)
        f.da = DaState::LevelOnly;
      const size_t at = src.saved.empty() ? 0 : rng() % (src.saved.size() + 1);
      src.saved.insert(src.saved.begin() + std::ptrdiff_t(at), f);
    }
    if (!src.saved.empty() && rng() % 3 == 0) {
      const int drops = 1 + int(rng() % 3);
      for (int k = 0; k < drops && !src.saved.empty(); k++)
        src.saved.erase(src.saved.begin() + std::ptrdiff_t(rng() % src.saved.size()));
    }
    if (rng() % 40 == 0)
      sort = sorts[rng() % std::size(sorts)];
    if (rng() % 60 == 0)
      only = !only;

    const auto ch = src.read(list, only, sort);
    const std::vector<unsigned> want = rowsOf(src.saved, shownSolutions(src.saved, only, sort));
    const std::vector<unsigned> now = rowsOf(list.all(), list.shown());
    REQUIRE(now == want);
    apply(view, ch, now);
    REQUIRE(view == want);
    // every solution's place in the saved list as it is now
    for (const SolutionFacts & f : list.all())
      REQUIRE(src.saved[size_t(f.index)].assembly == f.assembly);
    REQUIRE(list.all().size() == src.saved.size());
  }
}

TEST_CASE("an analysis's solutions read again move only their rows", "[ui][solver]") {
  // a list read once, then batches of its solutions given (or robbed of) a
  // disassembly, as Manage > Analyse stores them: the rows always
  // shownSolutions' over the list, the changes reported make them, and only
  // the changed solutions' facts are read again
  std::mt19937 rng(20261116);
  FakeList src;
  for (unsigned a = 0; a < 300; a++)
    src.saved.push_back(fact(0, a * 2 + 1, int(3 + rng() % 3)));       // none checked yet
  for (size_t i = 0; i < src.saved.size(); i++)
    src.saved[i].index = int(i);
  const ListSort sorts[] = { {}, { ListKey::Number, true }, { ListKey::Moves, true }, { ListKey::Moves, false },
                             { ListKey::Level, true }, { ListKey::Pieces, false } };
  for (bool only : { false, true })
    for (const ListSort & sort : sorts) {
      SolutionList list;
      src.read(list, only, sort);
      std::vector<unsigned> view = rowsOf(list.all(), list.shown());
      for (int step = 0; step < 40; step++) {
        std::vector<unsigned> analysed;
        const int n = 1 + int(rng() % 25);
        for (int k = 0; k < n; k++) {
          SolutionFacts & f = src.saved[rng() % src.saved.size()];
          if (rng() % 4 == 0) {
            f.da = DaState::Cannot;
            f.moves = -1;
            f.level.clear();
          } else {
            f.da = DaState::Stored;
            f.moves = int(rng() % 9);
            f.level = { unsigned(f.moves), unsigned(rng() % 3) };
          }
          analysed.push_back(f.assembly);
        }
        src.factsRead = 0;
        src.basis.changes++;
        const auto ch = list.readChanged(src.source(), src.basis, analysed, only, sort);
        const std::vector<unsigned> want = rowsOf(src.saved, shownSolutions(src.saved, only, sort));
        const std::vector<unsigned> now = rowsOf(list.all(), list.shown());
        REQUIRE(now == want);
        apply(view, ch, now);
        REQUIRE(view == want);
        if (!ch.reset)
          REQUIRE(src.factsRead <= n);
      }
    }
}

TEST_CASE("readChanged reads everything when it cannot be sure", "[ui][solver]") {
  FakeList src;
  for (unsigned a = 0; a < 10; a++)
    src.saved.push_back(fact(0, a, 3));
  for (size_t i = 0; i < src.saved.size(); i++)
    src.saved[i].index = int(i);
  SolutionList list;
  // not read before
  auto ch = list.readChanged(src.source(), src.basis, { 3 }, false, {});
  CHECK(ch.reset);
  CHECK(list.shown().size() == 10);
  // a number it does not know
  src.factsRead = 0;
  ch = list.readChanged(src.source(), src.basis, { 99 }, false, {});
  CHECK(ch.reset);
  CHECK(src.factsRead == 10);
  // the list grew meanwhile
  src.saved.push_back(fact(0, 10, 3));
  src.saved.back().index = 10;
  ch = list.readChanged(src.source(), src.basis, { 3 }, false, {});
  CHECK(ch.reset);
  CHECK(list.shown().size() == 11);
}

TEST_CASE("the kept list reads the facts of new solutions only", "[ui][solver]") {
  FakeList src;
  for (unsigned a = 0; a < 100; a++)
    src.saved.push_back(fact(0, a, 3, int(a % 7), { a % 7 }));
  SolutionList list;
  const ListSort byMoves{ ListKey::Moves, true };
  CHECK(src.read(list, true, byMoves).reset);
  CHECK(src.factsRead == 100);

  // three new ones in the middle of the saved list, one gone
  src.saved.insert(src.saved.begin() + 10, fact(0, 200, 3, 6, { 6 }));
  src.saved.insert(src.saved.begin() + 50, fact(0, 201, 3, 0, { 0 }));
  src.saved.push_back(fact(0, 202, 3, 3, { 3 }));
  src.saved.erase(src.saved.begin() + 70);
  const auto ch = src.read(list, true, byMoves);
  CHECK_FALSE(ch.reset);
  CHECK(src.factsRead == 103);
  CHECK(ch.removed.size() == 1);
  CHECK(ch.inserted.size() == 3);

  // nothing new: nothing read, nothing changed
  CHECK(src.read(list, true, byMoves).none());
  CHECK(src.factsRead == 103);

  // a solution's own facts may have changed (an analysis): everything again
  src.basis.changes++;
  CHECK(src.read(list, true, byMoves).reset);
  CHECK(src.factsRead == 103 + 102);

  // another sort: the rows anew, the facts kept
  CHECK(src.read(list, true, { ListKey::Number, false }).reset);
  CHECK(src.factsRead == 205);

  // cleared: the next read reads everything
  CHECK(list.clear().reset);
  CHECK(list.all().empty());
  CHECK(src.read(list, true, byMoves).reset);
  CHECK(src.factsRead == 307);
}

TEST_CASE("the kept list reads everything while two solutions share a number", "[ui][solver]") {
  FakeList src;
  src.saved = { fact(0, 5, 3, 2, { 2 }), fact(0, 5, 3, 1, { 1 }), fact(0, 7, 3, 4, { 4 }) };
  SolutionList list;
  CHECK(src.read(list, false, {}).reset);
  src.saved.push_back(fact(0, 9, 3, 1, { 1 }));
  CHECK(src.read(list, false, {}).reset);
  CHECK(rowsOf(list.all(), list.shown()) == rowsOf(src.saved, shownSolutions(src.saved, false, {})));
  // a new one with a number already there: read anew, the rows still right
  FakeList b;
  b.saved = { fact(0, 1, 3), fact(0, 2, 3) };
  SolutionList l2;
  b.read(l2, false, {});
  b.saved.push_back(fact(0, 2, 4));
  CHECK(b.read(l2, false, {}).reset);
  CHECK(l2.all().size() == 3);
}

TEST_CASE("the kept list follows a problem's saved solutions", "[ui][solver]") {
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.removeAllSolutions();
  solve(prob, SolverOptions{});
  auto g = prob.lockSolutions();
  SolutionList list;
  CHECK(list.read(prob, {}, false, {}).reset);
  REQUIRE(list.shown().size() == 12);
  const unsigned third = prob.getSavedSolution(3)->getAssemblyNumber();
  prob.removeSolution(3);
  auto ch = list.read(prob, {}, false, {});
  CHECK_FALSE(ch.reset);
  CHECK(ch.removed == std::vector<int>{ 3 });
  CHECK(list.shown().size() == 11);
  // an analysis's verdict changes a fact: read anew
  ch = list.read(prob, { SolutionKey{ prob.getSavedSolution(0)->getAssemblyNumber(), 0 } }, false, {});
  CHECK(ch.reset);
  CHECK(list.all()[size_t(list.shown()[0])].da == DaState::Cannot);
  // a disassembly deleted counts as a change inside a solution
  ch = list.read(prob, { SolutionKey{ prob.getSavedSolution(0)->getAssemblyNumber(), 0 } }, false, {});
  CHECK(ch.none());
  prob.getSavedSolution(1)->removeDisassembly();
  CHECK(list.read(prob, { SolutionKey{ prob.getSavedSolution(0)->getAssemblyNumber(), 0 } }, false, {}).reset);
  for (const SolutionFacts & f : list.all())
    CHECK(f.assembly != third);
}

TEST_CASE("a solved problem's solutions read with their disassembly state", "[ui][solver]") {
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.removeAllSolutions();

  SECTION("assemblies only: every assembly kept, none checked") {
    SolverOptions o;
    solve(prob, o);
    auto g = prob.lockSolutions();
    const auto all = solutionFacts(prob);
    CHECK(all.size() == 12);
    for (const SolutionFacts & f : all) {
      CHECK(f.da == DaState::NotChecked);
      CHECK(f.moves == -1);
      CHECK(f.pieces == 7);
    }
    CHECK(shownSolutions(all, true, {}).empty());
    // an analysis that failed marks its assembly
    const auto marked = solutionFacts(prob, { all[2].key() });
    CHECK(marked[2].da == DaState::Cannot);
  }

  SECTION("with the disassembly: the one solution, stored, its level read") {
    SolverOptions o;
    o.disassemble = true;
    solve(prob, o);
    auto g = prob.lockSolutions();
    const auto all = solutionFacts(prob);
    REQUIRE(all.size() == 1);
    CHECK(all[0].da == DaState::Stored);
    CHECK(all[0].levelText == "98.2.4.2");
    CHECK(all[0].level == std::vector<unsigned>{ 98, 2, 4, 2 });
    CHECK(all[0].moves > 0);
  }

  SECTION("without keeping the disassemblies: level only") {
    SolverOptions o;
    o.dropDisassemblies = true;
    solve(prob, o);
    auto g = prob.lockSolutions();
    const auto all = solutionFacts(prob);
    REQUIRE(all.size() == 1);
    CHECK(all[0].da == DaState::LevelOnly);
    CHECK(all[0].levelText == "98.2.4.2");
  }
}

// --- the pieces ---------------------------------------------------------------------

TEST_CASE("pieces are named by shape, copies of one shape S5.1, S5.2", "[ui][solver]") {
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.removeAllSolutions();
  solve(prob, SolverOptions{});
  auto g = prob.lockSolutions();
  REQUIRE(prob.getNumberOfSavedSolutions() > 0);
  const auto chips = pieceChips(prob, prob.getSavedSolution(0)->getAssembly());
  REQUIRE(chips.size() == 7);
  // one id per piece, in the assembly's piece order
  for (size_t i = 0; i < chips.size(); i++) {
    CHECK(chips[i].piece == int(i));
    const unsigned copies = [&] {
      for (unsigned k = 0; k < prob.getNumberOfParts(); k++)
        if (int(prob.getShapeIdOfPart(k)) == chips[i].shape)
          return prob.getPartMaximum(k);
      return 0u;
    }();
    const std::string base = "S" + std::to_string(chips[i].shape + 1);
    CHECK(chips[i].id == (copies > 1 ? base + "." + std::to_string(chips[i].copy + 1) : base));
  }
  CHECK(pieceChips(prob, nullptr).empty());
}

TEST_CASE("a solution's STL files are one per placed shape, named safely", "[ui][solver]") {
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.removeAllSolutions();
  solve(prob, SolverOptions{});
  auto g = prob.lockSolutions();
  const auto shapes = placedShapes(prob, prob.getSavedSolution(0)->getAssembly());
  REQUIRE_FALSE(shapes.empty());
  CHECK(std::is_sorted(shapes.begin(), shapes.end()));
  CHECK(std::adjacent_find(shapes.begin(), shapes.end()) == shapes.end());
  CHECK(placedShapes(prob, nullptr).empty());
  // their files' names: test_ui_stlnames.cpp
}

TEST_CASE("a chip cycles solid, wireframe, hidden", "[ui][solver]") {
  CHECK(nextPieceState(PieceState::Solid) == PieceState::Wireframe);
  CHECK(nextPieceState(PieceState::Wireframe) == PieceState::Hidden);
  CHECK(nextPieceState(PieceState::Hidden) == PieceState::Solid);
}

// --- the player ------------------------------------------------------------------------

TEST_CASE("playing runs at 1.2 moves a second times the speed and stops at the end", "[ui][solver]") {
  CHECK(playedTo(0, 19, 1, 1) == 1.2);
  CHECK(playedTo(0, 19, 1, 8) == 9.6);
  CHECK(playedTo(18, 19, 5, 2) == 19);
  CHECK(playedTo(3, 0, 1, 1) == 0);
}

TEST_CASE("a step goes to the next whole move", "[ui][solver]") {
  CHECK(stepMove(14.2, 19, -1) == 14);
  CHECK(stepMove(14.2, 19, 1) == 15);
  CHECK(stepMove(14, 19, -1) == 13);
  CHECK(stepMove(14, 19, 1) == 15);
  CHECK(stepMove(0, 19, -1) == 0);
  CHECK(stepMove(19, 19, 1) == 19);
}

// --- the keys -----------------------------------------------------------------------------

TEST_CASE("the list, the solution slider and the seekbar share one key map", "[ui][solver]") {
  // AC-C20-07, overview/04 §8
  for (KeyContext c : { KeyContext::List, KeyContext::Slider, KeyContext::Seekbar }) {
    CHECK(solverKey(c, SolverKey::Space, false) == SolverAction::TogglePlay);
    CHECK(solverKey(c, SolverKey::Enter, false) == SolverAction::TogglePlay);
    CHECK(solverKey(c, SolverKey::Left, false) == SolverAction::MoveBack);
    CHECK(solverKey(c, SolverKey::Right, true) == SolverAction::ToDisassembled);
    CHECK(solverKey(c, SolverKey::Left, true) == SolverAction::ToAssembled);
    CHECK(solverKey(c, SolverKey::Up, false) == SolverAction::Previous);
    CHECK(solverKey(c, SolverKey::PageDown, false) == SolverAction::PageForward);
    CHECK(solverKey(c, SolverKey::Escape, false) == SolverAction::Pause);
  }
  // Home / End: solutions, but the seekbar's moves
  CHECK(solverKey(KeyContext::List, SolverKey::Home, false) == SolverAction::First);
  CHECK(solverKey(KeyContext::Slider, SolverKey::End, false) == SolverAction::Last);
  CHECK(solverKey(KeyContext::Seekbar, SolverKey::Home, false) == SolverAction::ToAssembled);
  CHECK(solverKey(KeyContext::Seekbar, SolverKey::End, false) == SolverAction::ToDisassembled);
  // Delete removes from the list only
  CHECK(solverKey(KeyContext::List, SolverKey::Delete, false) == SolverAction::Remove);
  CHECK(solverKey(KeyContext::List, SolverKey::Backspace, false) == SolverAction::Remove);
  CHECK(solverKey(KeyContext::Slider, SolverKey::Delete, false) == SolverAction::None);
}

TEST_CASE("solution moves stay in the list", "[ui][solver]") {
  CHECK(rowAfter(SolverAction::Next, 3, 5) == 4);
  CHECK(rowAfter(SolverAction::Next, 4, 5) == 4);
  CHECK(rowAfter(SolverAction::Previous, 0, 5) == 0);
  CHECK(rowAfter(SolverAction::PageForward, 1, 20) == 9);
  CHECK(rowAfter(SolverAction::PageBack, 3, 20) == 0);
  CHECK(rowAfter(SolverAction::Last, 0, 20) == 19);
  CHECK(rowAfter(SolverAction::First, 7, 20) == 0);
  CHECK(rowAfter(SolverAction::TogglePlay, 7, 20) == 7);
  CHECK(rowAfter(SolverAction::Next, -1, 0) == -1);
}

TEST_CASE("the activity says when the results come from another rotation search, or skipped turns",
          "[ui][solver][rotations]") {
  RunFacts f;
  f.problem = f.solvable = true;
  f.solveState = SS_SOLVED;
  CHECK(runNote(f) == RunNote::None);
  f.otherRotationMoves = true;
  CHECK(runNote(f) == RunNote::OtherRotationMoves);
  f.solveState = SS_SOLVING;                     // paused part way
  CHECK(runNote(f) == RunNote::OtherRotationMoves);
  f.solveState = SS_UNSOLVED;                    // nothing to say it of
  CHECK(runNote(f) == RunNote::None);

  // a search that finished here, having skipped turns
  f.otherRotationMoves = false;
  f.threadHere = true;
  f.action = solveThread_c::ACT_FINISHED;
  f.turnsSkipped = true;
  CHECK(runNote(f) == RunNote::TurnsMayBeMissing);
  f.otherRotationMoves = true;                   // the choice changed since: that comes first
  CHECK(runNote(f) == RunNote::OtherRotationMoves);
  f.otherRotationMoves = false;
  f.action = solveThread_c::ACT_ASSEMBLING;      // still going
  CHECK(runNote(f) == RunNote::None);

  // its thread has ended: still said, as long as the solve stands
  f.threadHere = false;
  f.action = -1;
  f.solveState = SS_SOLVED;
  CHECK(runNote(f) == RunNote::TurnsMayBeMissing);
  f.turnsSkipped = false;
  CHECK(runNote(f) == RunNote::None);
}

TEST_CASE("the reasons turns were skipped, in burrTxt's order", "[ui][solver][rotations]") {
  CHECK(skippedTurns(0).empty());
  CHECK(skippedTurns(rotationContext_c::SKIP_PLANNER) == std::vector<SkippedTurns>{ SkippedTurns::Planner });
  CHECK(skippedTurns(rotationContext_c::SKIP_GROUPS | rotationContext_c::SKIP_RADIUS)
        == std::vector<SkippedTurns>{ SkippedTurns::Radius, SkippedTurns::Groups });
  CHECK(skippedTurns(rotationContext_c::SKIP_RADIUS | rotationContext_c::SKIP_PLANNER | rotationContext_c::SKIP_PIECES
                     | rotationContext_c::SKIP_GROUPS).size() == 4);
}

TEST_CASE("the thread's every action names the run and its activity", "[ui][solver]") {
  RunFacts f;
  f.problem = f.solvable = f.threadHere = true;
  f.solveState = SS_SOLVING;

  f.action = solveThread_c::ACT_DISASSEMBLING;
  CHECK(runState(f) == RunState::Running);
  CHECK(activity(f) == Activity::Disassembling);

  f.action = solveThread_c::ACT_REDUCE;
  CHECK(runState(f) == RunState::Preparing);
  CHECK(activity(f) == Activity::Optimising);

  f.action = solveThread_c::ACT_WAIT_TO_STOP;
  CHECK(activity(f) == Activity::Stopping);

  // the thread has stopped and not yet been retired
  f.action = solveThread_c::ACT_PAUSING;
  CHECK(runState(f) == RunState::Paused);
  CHECK(activity(f) == Activity::Paused);
  f.prepared = true;
  CHECK(runState(f) == RunState::Ready);
  CHECK(activity(f) == Activity::Ready);
  f.prepared = false;

  f.action = solveThread_c::ACT_FINISHED;
  CHECK(runState(f) == RunState::Finished);
  CHECK(activity(f) == Activity::Finished);

  // an error or an internal error ends the run
  for (int a : { int(solveThread_c::ACT_ERROR), int(solveThread_c::ACT_ASSERT) }) {
    f.action = a;
    CHECK(runState(f) == RunState::Idle);
    CHECK(activity(f) == Activity::Error);
  }

  // without a thread, a changed problem reads as partial; no problem as nothing
  f.threadHere = false;
  f.action = -1;
  f.solveState = SS_UNKNOWN;
  CHECK(runState(f) == RunState::Idle);
  CHECK(activity(f) == Activity::Partial);
  f.problem = false;
  CHECK(activity(f) == Activity::None);
  CHECK(runButtons(f) == RunButtons{});
}

TEST_CASE("PageUp goes back a page of solutions in every context", "[ui][solver]") {
  for (KeyContext c : { KeyContext::List, KeyContext::Slider, KeyContext::Seekbar })
    CHECK(solverKey(c, SolverKey::PageUp, false) == SolverAction::PageBack);
  CHECK(rowAfter(SolverAction::PageBack, 20, 30) == 12);
}

TEST_CASE("Keep every and Limit are held to the solver's bounds", "[ui][solver]") {
  SolverOptions o;
  o.keepEvery = 0;
  o.limit = maxSolverCount + 5;
  const SolverOptions n = normalised(o);
  CHECK(n.keepEvery == 1);
  CHECK(n.limit == maxSolverCount);
  // a time in each unit legacy uses
  using U = TimeText::Unit;
  CHECK(timeText(40 * 86400.0).unit == U::Months);
  CHECK(timeText(3 * 365.2422 * 86400).unit == U::Years);
  CHECK(timeText(5000 * 365.2422 * 86400).unit == U::Millennia);
  CHECK_FALSE(timeLeft(-1, 0.5).has_value());
  CHECK_FALSE(timeLeft(10, 1.5).has_value());
}

TEST_CASE("a heavier shape stays put while the lighter pieces move (AC-C21-06, T-C21-4)", "[ui][solver]") {
  /* The player shows the stored disassembly as it is: the disassembler
   * keeps the heavier side of each separation still (movementAnalysator_c).
   * A piece that moves with all weights equal stays where it is once its
   * shape weighs more than the others, at every step the player shows. */
  auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  REQUIRE(p);
  problem_c * pr = p->getProblem(0);
  REQUIRE(pr->getNumberOfSavedSolutions() > 0);
  const assembly_c * assembled = pr->getSavedSolution(0)->getAssembly();
  REQUIRE(assembled);

  // pieces are numbered part by part, each part's copies together
  auto shapeOf = [&](unsigned piece) {
    for (unsigned part = 0; part < pr->getNumberOfParts(); part++) {
      if (piece < pr->getPartMaximum(part))
        return pr->getShapeIdOfPart(part);
      piece -= pr->getPartMaximum(part);
    }
    return 0u;
  };
  // whether the piece leaves its assembled place at some step of the disassembly
  auto moves = [&](unsigned piece) {
    disassembler_0_c dis(*pr, bttest::settings());
    std::unique_ptr<separation_c> tree = dis.disassemble(assembled);
    REQUIRE(tree);
    disasmToMoves_c player(tree.get(), 20, pr->getNumberOfPieces());
    player.setStep(0, false);
    const float x = player.getX(piece), y = player.getY(piece), z = player.getZ(piece);
    for (unsigned step = 1; step <= tree->sumMoves(); step++) {
      player.setStep(float(step), false);
      if (player.getX(piece) != x || player.getY(piece) != y || player.getZ(piece) != z)
        return true;
    }
    return false;
  };

  unsigned mover = pr->getNumberOfPieces();
  for (unsigned i = 0; i < pr->getNumberOfPieces() && mover == pr->getNumberOfPieces(); i++)
    if (moves(i))
      mover = i;
  REQUIRE(mover < pr->getNumberOfPieces());
  for (unsigned s = 0; s < p->getNumberOfShapes(); s++)
    p->getShape(s)->setWeight(1);
  p->getShape(shapeOf(mover))->setWeight(3);
  CHECK_FALSE(moves(mover));
}
