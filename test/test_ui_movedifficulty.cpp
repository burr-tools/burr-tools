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
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "lib/assembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationtables.h"
#include "lib/solution.h"
#include "lib/voxel.h"
#include "uicore/movedifficulty.h"
#include "uicore/movementtree.h"

#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <thread>
#include <vector>

using namespace btui;
using Catch::Approx;

namespace {

  /* A made-up puzzle: a way of `n` moves, every move can be taken back, and
   * at each `every`th state of it `dead` dead ends of one move, a blind
   * branch of `blind` moves, a ring of `loop` moves back to the state. The
   * table of design/2026-12-22-movements-difficulty.md. */
  struct Made { int n = 0, dead = 0, blind = 0, loop = 0, every = 1; };

  MoveGraph make(const Made & m) {
    std::map<int, std::set<int>> next;
    int fresh = m.n;                         // 0 .. n-1 the way; the last move goes out
    const auto edge = [&](int a, int b) {
      next[a].insert(b);
      next[b].insert(a);
    };
    for (int i = 0; i + 1 < m.n; i++)
      edge(i, i + 1);
    next[m.n - 1].insert(MoveGraph::kOut);
    for (int i = 0; i < m.n; i += m.every) {
      for (int k = 0; k < m.dead; k++)
        edge(i, fresh++);
      int a = i;
      for (int k = 0; k < m.blind; k++)
        edge(std::exchange(a, fresh), fresh), fresh++;
      a = i;
      for (int k = 0; k + 1 < m.loop; k++)
        edge(std::exchange(a, fresh), fresh), fresh++;
      if (m.loop)
        edge(a, i);
    }
    MoveGraph g;
    for (int s = 0; s < fresh; s++) {
      std::vector<std::vector<int>> choices;
      for (int t : next[s])
        choices.push_back({ t });
      g.addState(choices);
    }
    return g;
  }

  double expectedOf(const Made & m) {
    const auto w = walkGraph(make(m));
    REQUIRE(w);
    CHECK(w->moves == m.n);
    CHECK(int(w->way.size()) == m.n);
    return w->expected;
  }

  std::unique_ptr<MovementTree> treeOf(const problem_c & prob, bool withSolution = true) {
    const solution_c * s = prob.getSavedSolution(0);
    return std::make_unique<MovementTree>(prob, *s->getAssembly(), withSolution ? s->getDisassembly() : nullptr,
                                          bttest::settings(), 20);
  }

  std::unique_ptr<puzzle_c> example(const char * name) {
    std::unique_ptr<puzzle_c> p = puzzle_c::load(std::string("examples/") + name + ".xmpuzzle");
    REQUIRE(p);
    REQUIRE(p->getProblem(0)->getNumberOfSavedSolutions() > 0);
    REQUIRE(p->getProblem(0)->getSavedSolution(0)->getDisassembly());
    return p;
  }
}

TEST_CASE("a way without a choice is as hard as it is long", "[ui][difficulty]") {
  for (int n : { 1, 10, 20, 40, 400 })
    CHECK(expectedOf({ .n = n }) == Approx(n).epsilon(1e-6));
}

TEST_CASE("choices, blind branches and loops make a way harder, the longer the more", "[ui][difficulty]") {
  // the design document's table, to its digits
  CHECK(expectedOf({ .n = 20, .dead = 1 }) == Approx(37).margin(0.5));
  CHECK(expectedOf({ .n = 20, .dead = 4 }) == Approx(84).margin(0.5));
  CHECK(expectedOf({ .n = 20, .blind = 6 }) == Approx(98).margin(0.5));
  CHECK(expectedOf({ .n = 20, .loop = 3 }) == Approx(66).margin(0.5));
  CHECK(expectedOf({ .n = 20, .loop = 8 }) == Approx(131).margin(0.5));
  CHECK(expectedOf({ .n = 20, .loop = 16 }) == Approx(235).margin(0.5));
  CHECK(expectedOf({ .n = 20, .loop = 8, .every = 4 }) == Approx(49).margin(0.5));
}

TEST_CASE("one choice of several distances counts once, by the nearest", "[ui][difficulty]") {
  // from 0 a slide of 1, 2 or 3 units: 3 is where the way out is
  MoveGraph g;
  g.addState({ { 1, 2, 3 } });
  g.addState({ { 0 }, { 2, 3 } });
  g.addState({ { 0, 1 }, { 3 } });
  g.addState({ { 0, 1, 2 }, { MoveGraph::kOut } });
  const auto w = walkGraph(g);
  REQUIRE(w);
  CHECK(w->moves == 2);
  CHECK(w->expected == Approx(2));
  CHECK(w->way == std::vector<int>{ 0, 3 });
  CHECK(w->choices == Approx(1.5));
}

TEST_CASE("a graph without a way out has none; its farthest state can be the goal", "[ui][difficulty]") {
  MoveGraph g;
  g.addState({ { 1 }, { 3 } });
  g.addState({ { 0 }, { 2 } });
  g.addState({ { 1 } });
  g.addState({ { 0 }, { 7 } });      // 7 was never searched: no choice that counts
  CHECK_FALSE(walkGraph(g));
  CHECK(farthestState(g) == 2);
  const auto w = walkGraph(g, 2);
  REQUIRE(w);
  CHECK(w->moves == 2);
  CHECK(w->expected > 2);
  // nothing moves
  MoveGraph still;
  still.addState({});
  CHECK(farthestState(still) == 0);
  CHECK_FALSE(walkGraph(still));
  CHECK_FALSE(walkGraph(MoveGraph{}));
  // stopped
  CHECK_FALSE(walkGraph(make({ .n = 20, .loop = 8 }), MoveGraph::kOut, [] { return true; }));
}

TEST_CASE("feels like: the moves without a choice, twice them at ten times the effort", "[ui][difficulty]") {
  CHECK(solutionDifficulty_t::feelsLike(20, 20) == Approx(20));
  CHECK(solutionDifficulty_t::feelsLike(20, 200) == Approx(40));
  CHECK(solutionDifficulty_t::feelsLike(0, 0) == 0);
  // worth saying from a tenth above the moves on (user decision 2026-12-23)
  const auto one = [](unsigned moves, double expected) {
    solutionDifficulty_t d;
    d.stages.push_back({ .moves = moves, .expected = expected });
    return d;
  };
  CHECK_FALSE(feelsHarder(one(17, 18)));
  CHECK_FALSE(feelsHarder(one(100, 125)));    // 109.7
  CHECK(feelsHarder(one(100, 127)));          // 110.4
}

TEST_CASE("an example's rating: its stages, its moves, the same every time", "[ui][difficulty]") {
  const std::unique_ptr<puzzle_c> p = example("BigMazeNCubes");
  const problem_c & prob = *p->getProblem(0);
  const auto a = MoveDifficulty(treeOf(prob)).run();
  REQUIRE(a);
  CHECK(a->apart);
  CHECK_FALSE(a->turns);
  CHECK(a->moves() == 76);
  CHECK(a->stages.size() == 2);
  CHECK(a->feelsLike() == Approx(112).margin(1));
  CHECK(feelsHarder(*a));
  const auto b = MoveDifficulty(treeOf(prob)).run();
  REQUIRE(b);
  CHECK(*a == *b);
  // without the stored disassembly it finds the way itself
  const auto c = MoveDifficulty(treeOf(prob, false)).run();
  REQUIRE(c);
  CHECK(c->apart);
  CHECK(c->moves() == 76);
  CHECK(c->feelsLike() == Approx(112).margin(1));
}

TEST_CASE("a part whose pieces may stay together is no stage", "[ui][difficulty]") {
  const std::unique_ptr<puzzle_c> p = example("CubeInCage");
  const auto d = MoveDifficulty(treeOf(*p->getProblem(0))).run();
  REQUIRE(d);
  CHECK(d->apart);
  CHECK(d->moves() == 16);
}

TEST_CASE("with no time left the stored way alone is rated, and says it is not complete", "[ui][difficulty]") {
  const std::unique_ptr<puzzle_c> p = example("BigMazeNCubes");
  const auto d = MoveDifficulty(treeOf(*p->getProblem(0))).run(std::chrono::milliseconds(0));
  REQUIRE(d);
  CHECK(d->apart);
  CHECK(d->moves() == 76);
  CHECK(d->expected() == Approx(76));
  CHECK_FALSE(d->complete());
  // without a stored one nothing is known
  const auto none = MoveDifficulty(treeOf(*p->getProblem(0), false)).run(std::chrono::milliseconds(0));
  REQUIRE(none);
  CHECK_FALSE(none->apart);
  CHECK_FALSE(none->complete());
}

TEST_CASE("a rating is dropped, or finished early, from another thread", "[ui][difficulty]") {
  const std::unique_ptr<puzzle_c> p = example("PelikanBurr");
  for (const auto how : { MoveDifficulty::Halt::Drop, MoveDifficulty::Halt::Finish }) {
    MoveDifficulty rating(treeOf(*p->getProblem(0)));
    std::optional<solutionDifficulty_t> d;
    std::jthread worker([&] { d = rating.run(); });
    while (rating.positions() < 20)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    rating.halt(how);
    worker.join();
    CHECK(d.has_value() == (how == MoveDifficulty::Halt::Finish));
    if (d) {
      CHECK(d->apart);
      CHECK(d->moves() == 108);
      CHECK_FALSE(d->complete());
    }
  }
}

TEST_CASE("where the pieces may turn, the turns are among the choices", "[ui][difficulty][rotations]") {
  const std::unique_ptr<puzzle_c> p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  const problem_c & prob = *p->getProblem(0);
  const solution_c & s = *prob.getSavedSolution(0);
  solverSettings_t settings = bttest::settings();
  settings.rotation.mode = ROTATION_FAST;
  const std::shared_ptr<rotationContext_c> context = rotationContextFor(prob, settings.rotation);
  const auto tree = [&](bool turns) {
    return std::make_unique<MovementTree>(prob, *s.getAssembly(), s.getDisassembly(), settings, 20, turns ? context : nullptr);
  };
  const int stored = tree(true)->solutionMoves();
  const auto d = MoveDifficulty(tree(true)).run(std::chrono::milliseconds(3000));
  REQUIRE(d);
  CHECK(d->turns);
  CHECK(d->apart);
  CHECK(int(d->moves()) <= stored);
  CHECK(d->expected() >= d->moves());
  // only slid it does not follow the stored disassembly past its first turn
  const auto slid = MoveDifficulty(tree(false)).run(std::chrono::milliseconds(3000));
  REQUIRE(slid);
  CHECK_FALSE(slid->turns);
  CHECK_FALSE(slid->apart);
}

TEST_CASE("an assembly that does not come apart is rated to its deepest move", "[ui][difficulty]") {
  // the last four pieces of CubeInCage move, but no move takes one out
  const std::unique_ptr<puzzle_c> p = example("CubeInCage");
  const problem_c & prob = *p->getProblem(0);
  const auto d = MoveDifficulty(treeOf(prob, false)).run();
  REQUIRE(d);
  // without the stored disassembly the part that stays together counts
  CHECK_FALSE(d->apart);
  CHECK(d->moves() == 19);
}

TEST_CASE("a rating that had to skip turns is not complete", "[ui][difficulty][rotations]") {
  /* two links of a chain, each a frame of 4 x 4 with one side through the
   * other's hole: they slide and turn a little and never come apart */
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const unsigned result = p->addShape(6, 4, 4), flat = p->addShape(4, 4, 1), upright = p->addShape(4, 1, 4);
  for (unsigned a = 0; a < 4; a++)
    for (unsigned b = 0; b < 4; b++)
      if (a == 0 || a == 3 || b == 0 || b == 3) {
        p->getShape(flat)->set(a, b, 0, voxel_c::VX_FILLED);
        p->getShape(upright)->set(a, 0, b, voxel_c::VX_FILLED);
        p->getShape(result)->set(a, b, 1, voxel_c::VX_FILLED);
        p->getShape(result)->set(a + 2, 1, b, voxel_c::VX_FILLED);
      }
  problem_c & prob = *p->getProblem(p->addProblem());
  prob.setResultId(result);
  prob.setShapeMaximum(flat, 1);
  prob.setShapeMaximum(upright, 1);
  assembly_c assembly(p->getGridType());
  assembly.addPlacement(0, 0, 0, 1);
  assembly.addPlacement(0, 2, 1, 0);

  solverSettings_t settings = bttest::settings();
  const auto rated = [&](std::shared_ptr<rotationContext_c> context) {
    const auto d = MoveDifficulty(std::make_unique<MovementTree>(prob, assembly, nullptr, settings, 20, context)).run();
    REQUIRE(d);
    CHECK_FALSE(d->apart);
    return d->complete();
  };
  CHECK(rated(nullptr));                       // only slid
  settings.rotation.mode = ROTATION_SLOW;
  const std::shared_ptr<rotationContext_c> all = rotationContextFor(prob, settings.rotation);
  CHECK(rated(all));
  CHECK(all->getSkipped() == 0);
  // the planner gives up at once: a turn left undecided may be the way apart
  settings.rotation.decide.maxBoxes = 1;
  const std::shared_ptr<rotationContext_c> some = rotationContextFor(prob, settings.rotation);
  CHECK_FALSE(rated(some));
  CHECK(some->getSkipped() == rotationContext_c::SKIP_PLANNER);
}

/* what a rating of the examples says and takes */
TEST_CASE("ratings of the examples", "[.][difficulty][bench]") {
  for (const char * name : { "AlPackino", "Prisgon", "CubeInCage", "DraculasDentalDesaster", "BigMazeNCubes",
                             "Dereks_Dozen", "PelikanBurr" }) {
    const std::unique_ptr<puzzle_c> p = example(name);
    MoveDifficulty r(treeOf(*p->getProblem(0)));
    const auto t0 = std::chrono::steady_clock::now();
    const auto d = r.run();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(d);
    WARN(name << ": " << d->moves() << " moves, expected " << d->expected() << ", feels like " << d->feelsLike()
              << (feelsHarder(*d) ? "" : " (not said)") << ", " << r.positions() << " states, " << d->stages.size()
              << " stages" << (d->complete() ? ", complete" : "") << ", " << s << " s");
  }
}
