#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "lib/problem.h"
#include "lib/problemsolve.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "tools/xml.h"
#include "test_helpers.h"

#include <chrono>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

/* What problemSolve_c writes to the problem: the session's own behaviour is in
 * test_solver_session.cpp. */

namespace {

using namespace std::chrono_literals;

std::unique_ptr<puzzle_c> unsolved(const char * path) {
  auto p = puzzle_c::load(path);
  REQUIRE(p);
  p->getProblem(0)->removeAllSolutions();
  return p;
}

std::unique_ptr<problemSolve_c> makeSolve(problem_c & problem, bool disassemble, bool keepAssembler,
                                          size_t queue = 1) {
  solverOptions_t s;
  s.disassemble = disassemble;
  s.queueCapacity = queue;
  s.settings = bttest::withThreads(2);
  problemCollectorOptions_t c;
  c.disassemble = disassemble;
  return std::make_unique<problemSolve_c>(problem, std::move(s), c, keepAssembler);
}

std::unique_ptr<puzzle_c> savedAndLoaded(const puzzle_c & p) {
  std::ostringstream out;
  {
    xmlWriter_c xml(out);
    p.save(xml);
  }
  std::istringstream in(out.str());
  return puzzle_c::load(in);
}

} // namespace

TEST_CASE("problemSolve_c: run() needs nobody who takes the results", "[problemsolve]") {
  // a front end that only looks now and then must not hold up the search
  auto p = unsolved("examples/SolidSixPieceBurrs.xmpuzzle");
  problem_c & problem = *p->getProblem(0);
  auto solve = makeSolve(problem, GENERATE(false, true), GENERATE(false, true));
  REQUIRE(solve->run());
  REQUIRE(solve->waitFor(120s));
  CHECK_FALSE(solve->isRunning());
  CHECK(solve->sessionState() == solverState_e::Finished);
  CHECK(solve->currentAction() == solverSession_c::ACT_FINISHED);
  CHECK(solve->getProgress() == 1.0f);
  CHECK(problem.getSolveState() == SS_SOLVED);
  CHECK(problem.getNumAssemblies() == 588);
  CHECK(problem.getNumberOfSavedSolutions() == 10);
}

TEST_CASE("problemSolve_c: start() and finish() on the caller's thread", "[problemsolve]") {
  auto p = unsolved("examples/SolidSixPieceBurrs.xmpuzzle");
  problem_c & problem = *p->getProblem(0);
  auto solve = makeSolve(problem, false, false);
  REQUIRE(solve->start());
  solve->finish();
  CHECK(solve->sessionState() == solverState_e::Finished);
  CHECK(problem.getSolveState() == SS_SOLVED);
  CHECK(problem.getNumAssemblies() == 588);
}

TEST_CASE("problemSolve_c: stopped and continued until the end, nothing lost or doubled", "[problemsolve]") {
  const bool keep = GENERATE(false, true);
  const bool file = GENERATE(false, true);
  const bool disassemble = GENERATE(false, true);
  auto p = unsolved("examples/SolidSixPieceBurrs.xmpuzzle");
  unsigned int pauses = 0;
  for (int round = 0; round < 100; round++) {
    problem_c & problem = *p->getProblem(0);
    const unsigned long before = problem.numAssembliesKnown() ? problem.getNumAssemblies() : 0;
    auto solve = makeSolve(problem, disassemble, keep);
    REQUIRE(solve->run());
    // the first two at once, before the session has started; then whenever
    // there are some more results, however long that takes
    while (round >= 2 && !solve->waitFor(1ms) &&
           !(problem.numAssembliesKnown() && problem.getNumAssemblies() >= before + 60)) {}
    solve->requestPause();
    solve->finish();
    REQUIRE_FALSE(solve->isRunning());
    if (solve->sessionState() == solverState_e::Finished)
      break;
    REQUIRE(solve->sessionState() == solverState_e::Paused);
    REQUIRE(solve->currentAction() == solverSession_c::ACT_PAUSING);
    REQUIRE(problem.getSolveState() == SS_SOLVING);
    REQUIRE(problem.canStartSolving());
    REQUIRE((problem.getAssembler() != nullptr) == keep);
    pauses++;
    solve.reset();
    if (file)
      p = savedAndLoaded(*p);
    REQUIRE(p);
  }
  CHECK(pauses >= 2);
  CHECK(p->getProblem(0)->getSolveState() == SS_SOLVED);
  CHECK(p->getProblem(0)->getNumAssemblies() == 588);
}

TEST_CASE("problemSolve_c: Prepare leaves a search that can be continued", "[problemsolve]") {
  auto p = unsolved("examples/SolidSixPieceBurrs.xmpuzzle");
  problem_c & problem = *p->getProblem(0);
  const bool keep = GENERATE(false, true);
  auto solve = makeSolve(problem, false, keep);
  REQUIRE(solve->run(/*prepOnly=*/true));
  solve->finish();
  CHECK(solve->currentAction() == solverSession_c::ACT_PAUSING);
  CHECK(problem.getSolveState() == SS_SOLVING);
  CHECK(problem.getNumAssemblies() == 0);
  solve = makeSolve(problem, false, keep);
  REQUIRE(solve->run());
  solve->finish();
  CHECK(problem.getSolveState() == SS_SOLVED);
  CHECK(problem.getNumAssemblies() == 588);
}

TEST_CASE("problemSolve_c: a solved problem is refused and left alone", "[problemsolve]") {
  auto p = unsolved("examples/PelikanBurr.xmpuzzle");
  problem_c & problem = *p->getProblem(0);
  auto solve = makeSolve(problem, true, true);
  REQUIRE(solve->run());
  solve->finish();
  REQUIRE(problem.getSolveState() == SS_SOLVED);
  const unsigned long assemblies = problem.getNumAssemblies();
  const unsigned int saved = problem.getNumberOfSavedSolutions();

  solve = makeSolve(problem, true, true);
  if (GENERATE(false, true)) {
    REQUIRE(solve->run());
  } else {
    REQUIRE_FALSE(solve->start());
  }
  solve->finish();
  CHECK(solve->sessionState() == solverState_e::Error);
  CHECK(solve->currentAction() == solverSession_c::ACT_ERROR);
  CHECK(solve->getErrorState() == assembler_c::ERR_CAN_NOT_START);
  CHECK(solve->getErrorParam() == SS_SOLVED);
  CHECK(problem.getSolveState() == SS_SOLVED);
  CHECK(problem.getNumAssemblies() == assemblies);
  CHECK(problem.getNumberOfSavedSolutions() == saved);
}

TEST_CASE("problemSolve_c: a saved search that does not fit loses only its state", "[problemsolve]") {
  auto p = unsolved("examples/SolidSixPieceBurrs.xmpuzzle");
  problem_c & problem = *p->getProblem(0);
  problem.beginSolving();
  problem.incNumAssemblies();
  resumeData_t other;
  other.engine = "1.0";
  other.state = "of another version";
  problem.setResumeData(std::move(other));
  REQUIRE(problem.canStartSolving());

  auto solve = makeSolve(problem, false, GENERATE(false, true));
  REQUIRE(solve->run());
  solve->finish();
  CHECK(solve->currentAction() == solverSession_c::ACT_ERROR);
  CHECK(solve->getErrorState() == assembler_c::ERR_CAN_NOT_RESTORE_VERSION);
  CHECK(problem.getSolveState() == SS_SOLVING);
  CHECK(problem.getNumAssemblies() == 1);
  CHECK_FALSE(problem.canStartSolving());
}

TEST_CASE("problemSolve_c: a failed preparation of a saved search keeps the search", "[problemsolve]") {
  // a position that is no cell of the sphere grid: building the matrix throws
  puzzle_c puzzle(std::make_unique<gridType_c>(gridType_c::GT_SPHERES));
  const unsigned int id = puzzle.addShape(3, 1, 1);
  puzzle.getShape(id)->setAll(voxel_c::VX_FILLED);
  puzzle.getShape(id)->initHotspot();
  problem_c & problem = *puzzle.getProblem(puzzle.addProblem());
  problem.setResultId(id);
  problem.setShapeMaximum(id, 1);
  problem.setShapeMinimum(id, 1);
  problem.beginSolving();
  problem.incNumAssemblies();
  resumeData_t saved;
  saved.engine = "2.2";
  saved.state = "some state";
  problem.setResumeData(std::move(saved));

  auto solve = makeSolve(problem, false, true);
  if (GENERATE(false, true)) {
    REQUIRE(solve->run());
  } else {
    REQUIRE_FALSE(solve->start());
  }
  solve->finish();
  CHECK(solve->sessionState() == solverState_e::Error);
  CHECK(problem.getSolveState() == SS_SOLVING);
  CHECK(problem.getNumAssemblies() == 1);
  CHECK(problem.canStartSolving());
}

TEST_CASE("problemSolve_c: destroyed at any moment", "[problemsolve]") {
  auto p = unsolved("examples/SolidSixPieceBurrs.xmpuzzle");
  for (int ms : { 0, 0, 1, 2, 5, 10, 20, 50 }) {
    problem_c & problem = *p->getProblem(0);
    problem.removeAllSolutions();
    auto solve = makeSolve(problem, true, ms % 2);
    REQUIRE(solve->run());
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    solve.reset();
  }
  SUCCEED();
}
