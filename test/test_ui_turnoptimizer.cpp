/* Tests for btui's Optimize turns (R6 of design/2026-12-13-qtgui-rotations.md):
 * the report the dialog words, and the worker that measures a disassembly's
 * turns on copies, with progress and a cancel that never waits.
 */
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.h"

#include "../src/uicore/turnoptimizer.h"

#include "../src/lib/assembly.h"
#include "../src/lib/disassembler_0.h"
#include "../src/lib/disassembly.h"
#include "../src/lib/problem.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/rotationtables.h"
#include "../src/lib/solution.h"

#include <chrono>
#include <memory>
#include <thread>

using namespace btui;
using Catch::Matchers::WithinAbs;

namespace {

  /* AAA_most_rotations, its one assembly disassembled at the loose model
   * the library's own tests use (withPlanner): measuring that takes
   * seconds. The stored disassembly of turning-disassembly.xmpuzzle, found
   * at play 0.002, takes minutes to measure */
  struct turning_t {
    std::unique_ptr<puzzle_c> puzzle;
    std::unique_ptr<solution_c> solution;
  };
  const turning_t & turning(void) {
    static const turning_t t = [] {
      turning_t r;
      r.puzzle = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
      REQUIRE(r.puzzle);
      problem_c & prob = *r.puzzle->getProblem(0);
      prob.adoptRotationModel(rotationGeometry::model_t{ 0.081, 0.032 });
      rotationSettings_t rs = bttest::settings().rotation;
      rs.mode = ROTATION_BALANCED;
      const assembly_c * a = prob.getSavedSolution(0)->getAssembly();
      std::unique_ptr<separation_c> tree(
        disassembler_0_c(makeSolverSpec(prob), bttest::settings(), rotationContextFor(makeSolverSpec(prob), rs)).disassemble(a));
      REQUIRE(tree);
      REQUIRE(tree->sumRotations() > 0);
      r.solution = std::make_unique<solution_c>(std::make_unique<assembly_c>(a), 0, std::move(tree), 0);
      return r;
    }();
    return t;
  }
  rotationSettings_t balanced(void) {
    rotationSettings_t s = bttest::settings().rotation;
    s.mode = ROTATION_BALANCED;
    return s;
  }

  bool waitFor(const TurnOptimizer & o, std::chrono::seconds limit) {
    const auto until = std::chrono::steady_clock::now() + limit;
    while (!o.finished() && std::chrono::steady_clock::now() < until)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return o.finished();
  }

}

TEST_CASE("optimizeReport: what was measured, the margins and what Keep stores", "[ui][optimize]") {
  rotationGeometry::model_t model;
  model.play = 0.01;
  model.chamfer = 0.03;

  turnPlay_t m;
  m.rotations = true;
  m.upper = 0.004;
  m.lower = 0.002;
  m.bevelUpper = 0.02;
  m.bevelLower = 0.01;
  OptimizeReport r = optimizeReport(m, model);
  CHECK(r.outcome == OptimizeOutcome::Measured);
  CHECK_THAT(r.playMargin(), WithinAbs(0.006, 1e-12));
  CHECK_THAT(r.bevelMargin(), WithinAbs(0.01, 1e-12));
  CHECK(r.bevelMeasured());
  // the play at the problem's bevel, the bevel at its play
  CHECK(r.play.upper == 0.004);
  CHECK(r.play.lower == 0.002);
  CHECK(r.play.bevel == 0.03);
  CHECK(r.play.hasBevel);
  CHECK(r.play.bevelUpper == 0.02);
  CHECK(r.play.bevelLower == 0.01);
  CHECK(r.play.bevelPlay == 0.01);

  SECTION("a play larger than the problem's: a negative margin") {
    m.upper = 0.015;
    CHECK(optimizeReport(m, model).playMargin() < 0);
  }
  SECTION("no bevel makes every turn: the play is kept without one") {
    m.bevelFailed = true;
    r = optimizeReport(m, model);
    CHECK(r.outcome == OptimizeOutcome::Measured);
    CHECK_FALSE(r.bevelMeasured());
    CHECK_FALSE(r.play.hasBevel);
    CHECK(r.play.upper == 0.004);
  }
  SECTION("a turn needs more than the planner tries: nothing to keep") {
    m.failed = true;
    CHECK(optimizeReport(m, model).outcome == OptimizeOutcome::Unproven);
  }
  SECTION("nothing turns") {
    m.rotations = false;
    CHECK(optimizeReport(m, model).outcome == OptimizeOutcome::Unproven);
  }
  SECTION("stopped") {
    m.stopped = true;
    CHECK(optimizeReport(m, model).outcome == OptimizeOutcome::Stopped);
  }
}

TEST_CASE("Optimize turns measures a copy and leaves the solution as it was", "[ui][optimize]") {
  const problem_c & prob = *turning().puzzle->getProblem(0);
  const solution_c & s = *turning().solution;
  const separation_c * before = s.getDisassembly();
  REQUIRE(before);
  const unsigned turns = before->sumRotations();
  REQUIRE(turns > 0);

  TurnOptimizer o(prob, s, balanced());
  CHECK(o.turns() == turns);
  REQUIRE(waitFor(o, std::chrono::seconds(120)));
  o.wait();

  const OptimizeReport & r = o.report();
  REQUIRE(r.outcome == OptimizeOutcome::Measured);
  CHECK(o.done() == turns);
  CHECK(r.measured.upper > 0);
  CHECK(r.measured.lower <= r.measured.upper);
  CHECK(r.model.play == rotationModelOf(prob).play);
  CHECK(r.play.upper == r.measured.upper);

  // the solution still holds its own disassembly; the copy is handed over once
  CHECK(s.getDisassembly() == before);
  std::unique_ptr<separation_c> kept = o.takeDisassembly();
  REQUIRE(kept);
  CHECK(kept->sumRotations() == turns);
  CHECK(kept->sumMoves() == before->sumMoves());
  CHECK_FALSE(o.takeDisassembly());
}

TEST_CASE("Optimize turns cancelled gives nothing to keep, and never waits long", "[ui][optimize]") {
  const problem_c & prob = *turning().puzzle->getProblem(0);
  const solution_c & s = *turning().solution;

  SECTION("cancelled at once") {
    TurnOptimizer o(prob, s, balanced());
    o.cancel();
    REQUIRE(waitFor(o, std::chrono::seconds(30)));
    o.wait();
    CHECK(o.report().outcome == OptimizeOutcome::Stopped);
    CHECK_FALSE(o.takeDisassembly());
  }
  SECTION("cancelled while it measures: the planner returns within a run") {
    TurnOptimizer o(prob, s, balanced());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto t0 = std::chrono::steady_clock::now();
    o.cancel();
    REQUIRE(waitFor(o, std::chrono::seconds(10)));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
    o.wait();
    CHECK_FALSE(o.takeDisassembly());
  }
  SECTION("destroyed while it measures") {
    const auto t0 = std::chrono::steady_clock::now();
    {
      TurnOptimizer o(prob, s, balanced());
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  }
}

TEST_CASE("Optimize turns of a solution without a disassembly is unproven", "[ui][optimize]") {
  std::unique_ptr<puzzle_c> p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  problem_c & prob = *p->getProblem(0);
  prob.getSavedSolution(0)->removeDisassembly();
  TurnOptimizer o(prob, *prob.getSavedSolution(0), balanced());
  CHECK(o.turns() == 0);
  REQUIRE(waitFor(o, std::chrono::seconds(30)));
  CHECK(o.report().outcome == OptimizeOutcome::Unproven);
  CHECK_FALSE(o.takeDisassembly());
}
