/* Tests for btui's Solver scene: an assembly's pieces at a step of their
 * disassembly, solid, wireframe or hidden (C21).
 */
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"
#include "turn_helpers.h"

#include "../src/uicore/solutionscene.h"

#include "../src/lib/disasmtomoves.h"
#include "../src/lib/disassembly.h"
#include "../src/lib/problem.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/solution.h"
#include "../src/lib/solvethread.h"
#include "../src/lib/voxel.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <memory>
#include <thread>

using namespace btui;

namespace {

  /* Pelikan Burr, solved with its disassembly */
  std::unique_ptr<puzzle_c> solvedPelikan(void) {
    auto p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
    REQUIRE(p);
    problem_c & prob = *p->getProblem(0);
    prob.removeAllSolutions();
    solveThread_c t(prob, solveThread_c::PAR_REDUCE | solveThread_c::PAR_DISASSM, bttest::withThreads(1));
    REQUIRE(t.start());
    while (t.currentAction() != solveThread_c::ACT_FINISHED && t.currentAction() != solveThread_c::ACT_ERROR)
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    REQUIRE(prob.getNumberOfSavedSolutions() == 1);
    return p;
  }

  size_t vertices(const ShapeMesh & m) { return m.opaque.size() + m.translucent.size(); }
}

TEST_CASE("an assembly scene holds each placed piece, framed on the whole", "[ui][solutionscene]") {
  auto p = solvedPelikan();
  const problem_c & prob = *p->getProblem(0);
  const assembly_c * a = prob.getSavedSolution(0)->getAssembly();
  const SolutionScene scene = SolutionScene::build(prob, a, MeshOptions{});
  REQUIRE_FALSE(scene.empty());
  CHECK(scene.pieceCount() == 7);
  CHECK(scene.radius > 1.0f);

  ShapeMesh m;
  std::vector<LineSeg> wire;
  scene.compose(m, wire, nullptr, {}, true);
  const size_t all = vertices(m);
  CHECK(all > 0);
  CHECK(wire.empty());
  CHECK(m.translucent.empty());
  const size_t solidEdges = m.edges.size();     // none: Pelikan's pieces have no variable voxels
  CHECK(solidEdges == 0);

  SECTION("a ray meets the piece in front, and the one behind it once that is hidden") {
    std::vector<PieceState> states(7, PieceState::Solid);
    const Vec3 dir{ 0, 0, -1 };
    const Vec3 from = scene.centre + Vec3{ 0.1f, 0.1f, 100.0f };
    std::vector<int> met;
    for (int i = 0; i < 7; i++) {
      const int n = scene.pieceAt(from, dir, nullptr, states);
      if (n < 0)
        break;
      REQUIRE(n < 7);
      CHECK(states[size_t(n)] == PieceState::Solid);      // never one already hidden
      met.push_back(n);
      // a wireframe lets the ray through as well
      states[size_t(n)] = met.size() % 2 ? PieceState::Hidden : PieceState::Wireframe;
    }
    CHECK(met.size() >= 2);
    CHECK(scene.pieceAt(from, dir, nullptr, states) == -1);
    CHECK(scene.pieceAt(from, Vec3{ 0, 0, 1 }, nullptr, {}) == -1);   // away from it
  }

  SECTION("a hidden piece is not drawn") {
    std::vector<PieceState> states(7, PieceState::Solid);
    states[0] = PieceState::Hidden;
    scene.compose(m, wire, nullptr, states, true);
    CHECK(vertices(m) < all);
    CHECK(wire.empty());
  }

  SECTION("a wireframe piece is the outlines the Entities view draws round variable voxels, no faces") {
    std::vector<PieceState> states(7, PieceState::Solid);
    states[3] = PieceState::Wireframe;
    scene.compose(m, wire, nullptr, states, false);
    CHECK(vertices(m) < all);
    CHECK(m.translucent.empty());
    // every voxel face's dashed outline, in the piece's (its chip's) colour,
    // depth-tested as the mesh's own edges
    REQUIRE_FALSE(m.edges.empty());
    CHECK(wire.empty());
    const size_t edges = m.edges.size();
    const Rgba8 chip = m.edges.front().color;
    CHECK(chip.a == 255);
    CHECK_FALSE((chip.r == 0 && chip.g == 0 && chip.b == 0));
    for (const LineSeg & e : m.edges) {
      CHECK(e.dashDp > 0);
      CHECK(e.color == chip);
    }
    // a second wireframe piece: its own colour
    states[4] = PieceState::Wireframe;
    scene.compose(m, wire, nullptr, states, false);
    CHECK(std::any_of(m.edges.begin(), m.edges.end(), [&](const LineSeg & e) { return !(e.color == chip); }));
    states[4] = PieceState::Solid;

    // over the solids (Show through solid pieces): the same outlines, apart
    scene.compose(m, wire, nullptr, states, true);
    CHECK(m.edges.empty());
    CHECK(wire.size() == edges);
  }

  SECTION("a scene of wireframes alone is framed by their outlines") {
    const ShapeMesh solid = m;
    scene.compose(m, wire, nullptr, std::vector<PieceState>(7, PieceState::Wireframe), false);
    CHECK(m.empty());
    CHECK_FALSE(m.edges.empty());
    CHECK(m.boundsMin.x == solid.boundsMin.x);
    CHECK(m.boundsMax.x == solid.boundsMax.x);
    CHECK(m.boundsMax.y == solid.boundsMax.y);
    CHECK(m.boundsMax.z == solid.boundsMax.z);
  }

  SECTION("the wireframe looks the same whatever the voxel style") {
    std::vector<PieceState> states(7, PieceState::Wireframe);
    scene.compose(m, wire, nullptr, states, false);
    MeshOptions legacy;
    legacy.style = VoxelStyle::Legacy;
    const SolutionScene other = SolutionScene::build(prob, a, legacy);
    ShapeMesh n;
    std::vector<LineSeg> w;
    other.compose(n, w, nullptr, states, false);
    CHECK(n.empty());
    REQUIRE(n.edges.size() == m.edges.size());
    for (size_t i = 0; i < n.edges.size(); i++) {
      CHECK(n.edges[i].a.x == m.edges[i].a.x);
      CHECK(n.edges[i].b.z == m.edges[i].b.z);
    }
  }

  SECTION("at the end of the disassembly the pieces have moved apart or left") {
    const separation_c * d = prob.getSavedSolution(0)->getDisassembly();
    REQUIRE(d);
    disasmToMoves_c moves(d, 2 * getResultShape(prob)->getBiggestDimension(), prob.getNumberOfPieces());
    moves.setStep(0, false, true);
    ShapeMesh at0;
    scene.compose(at0, wire, &moves, {}, true);
    CHECK(vertices(at0) == all);
    CHECK(at0.boundsMin.x == m.boundsMin.x);   // step 0 is the assembly

    moves.setStep(float(d->sumMoves()) / 2, false, true);
    ShapeMesh half;
    scene.compose(half, wire, &moves, {}, true);
    const bool moved = half.boundsMin.x != m.boundsMin.x || half.boundsMax.x != m.boundsMax.x
                    || half.boundsMin.y != m.boundsMin.y || half.boundsMax.y != m.boundsMax.y
                    || half.boundsMin.z != m.boundsMin.z || half.boundsMax.z != m.boundsMax.z
                    || vertices(half) != all;
    CHECK(moved);
  }

  CHECK(SolutionScene::build(prob, nullptr, MeshOptions{}).empty());
}

TEST_CASE("the voxel colour view draws the solution's pieces in their voxels' colours", "[ui][solutionscene]") {
  // Diagonal Cube: one colour, 128 52 59, on some of the pieces' voxels
  auto p = puzzle_c::load("examples/DiagonalCube.xmpuzzle");
  REQUIRE(p);
  const problem_c & prob = *p->getProblem(0);
  REQUIRE(prob.getNumberOfSavedSolutions() > 0);
  const assembly_c * a = prob.getSavedSolution(0)->getAssembly();
  const Rgba8 colour{ 128, 52, 59, 255 };
  auto shows = [&](const SolutionScene & scene, PieceState state) {
    ShapeMesh m;
    std::vector<LineSeg> wire;
    scene.compose(m, wire, nullptr, std::vector<PieceState>(size_t(scene.pieceCount()), state), true);
    for (const auto * list : { &m.opaque, &m.translucent })
      for (const MeshVertex & v : *list)
        if (v.color.r == colour.r && v.color.g == colour.g && v.color.b == colour.b)
          return true;
    return false;
  };

  MeshOptions opt;
  opt.palette = { Rgb{ 128 / 255.0f, 52 / 255.0f, 59 / 255.0f } };
  CHECK_FALSE(shows(SolutionScene::build(prob, a, opt), PieceState::Solid));
  opt.colors = ColorMode::Voxel;
  const SolutionScene coloured = SolutionScene::build(prob, a, opt);
  CHECK(shows(coloured, PieceState::Solid));
  // a wireframe is its outlines, in its piece's colour in either view
  CHECK_FALSE(shows(coloured, PieceState::Wireframe));
  {
    ShapeMesh m;
    std::vector<LineSeg> wire;
    coloured.compose(m, wire, nullptr, std::vector<PieceState>(size_t(coloured.pieceCount()), PieceState::Wireframe), true);
    REQUIRE_FALSE(wire.empty());
    for (const LineSeg & e : wire)
      CHECK_FALSE((e.color.r == colour.r && e.color.g == colour.g && e.color.b == colour.b));
  }
}

namespace {

  /* one piece's solid mesh at `step` of the player, the others hidden */
  struct Drawn {
    Vec3 lo, hi, mean;
    size_t count = 0;
  };

  Drawn drawnPiece(const SolutionScene & scene, disasmToMoves_c & moves, int pieces, unsigned piece, float step) {
    moves.setStep(step, true, true);
    std::vector<PieceState> states(size_t(pieces), PieceState::Hidden);
    states[piece] = PieceState::Solid;
    ShapeMesh m;
    std::vector<LineSeg> wire;
    scene.compose(m, wire, &moves, states, true);
    Drawn d;
    d.lo = { 1e9f, 1e9f, 1e9f };
    d.hi = d.lo * -1.0f;
    Vec3 sum{ 0, 0, 0 };
    for (const auto * list : { &m.opaque, &m.translucent })
      for (const MeshVertex & v : *list) {
        const Vec3 p{ v.pos[0], v.pos[1], v.pos[2] };
        d.lo = { std::min(d.lo.x, p.x), std::min(d.lo.y, p.y), std::min(d.lo.z, p.z) };
        d.hi = { std::max(d.hi.x, p.x), std::max(d.hi.y, p.y), std::max(d.hi.z, p.z) };
        sum = sum + p;
        d.count++;
      }
    if (d.count)
      d.mean = sum * (1.0f / float(d.count));
    return d;
  }

  bool near(Vec3 a, Vec3 b, float eps) {
    return std::abs(a.x - b.x) < eps && std::abs(a.y - b.y) < eps && std::abs(a.z - b.z) < eps;
  }
}

TEST_CASE("a piece turns through a rotation move without a jump", "[ui][solutionscene]") {
  /* the stored disassembly turns pieces (#231): every turn starts where the
   * piece is drawn at its state and ends where the next state draws it,
   * in the next orientation, and moves only a little at a time between */
  auto p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  const problem_c & prob = *p->getProblem(0);
  auto lock = prob.lockSolutions();
  REQUIRE(prob.getNumberOfSavedSolutions() >= 1);
  const solution_c * sol = prob.getSavedSolution(0);
  const separation_c * da = sol->getDisassembly();
  REQUIRE(da != nullptr);
  REQUIRE(da->sumRotations() > 0);

  const SolutionScene scene = SolutionScene::build(prob, sol->getAssembly(), MeshOptions{});
  REQUIRE_FALSE(scene.empty());
  const int pieces = int(prob.getNumberOfPieces());
  disasmToMoves_c moves(da, 20, unsigned(pieces));

  unsigned turnSteps = 0;
  for (unsigned step = 0; step < da->sumMoves(); step++) {
    moves.setStep(step + 0.5f, true, true);
    std::vector<unsigned> turning;
    for (unsigned q = 0; q < unsigned(pieces); q++) {
      piecePositions_c::turn_t t;
      if (moves.getTurn(q, &t))
        turning.push_back(q);
    }
    if (turning.empty())
      continue;
    turnSteps++;

    for (unsigned q : turning) {
      INFO("step " << step << " piece " << q);
      const Drawn start = drawnPiece(scene, moves, pieces, q, float(step));
      const Drawn end = drawnPiece(scene, moves, pieces, q, float(step + 1));
      REQUIRE(start.count > 0);
      REQUIRE(end.count > 0);

      const Drawn justAfter = drawnPiece(scene, moves, pieces, q, step + 1e-4f);
      CHECK(near(justAfter.lo, start.lo, 1e-2f));
      CHECK(near(justAfter.hi, start.hi, 1e-2f));
      CHECK(near(justAfter.mean, start.mean, 1e-2f));
      const Drawn justBefore = drawnPiece(scene, moves, pieces, q, step + 1 - 1e-4f);
      CHECK(near(justBefore.lo, end.lo, 1e-2f));
      CHECK(near(justBefore.hi, end.hi, 1e-2f));
      CHECK(near(justBefore.mean, end.mean, 1e-2f));

      // on the way, no jump: the mesh's middle moves a little per twentieth
      Drawn prev = start;
      for (int k = 1; k <= 20; k++) {
        const Drawn now = drawnPiece(scene, moves, pieces, q, step + k / 20.0f);
        CHECK(length(now.mean - prev.mean) < 1.0f);
        prev = now;
      }
    }

    // a turned normal stays a unit vector
    moves.setStep(step + 0.37f, true, true);
    ShapeMesh m;
    std::vector<LineSeg> wire;
    scene.compose(m, wire, &moves, {}, true);
    for (const MeshVertex & v : m.opaque) {
      const float n = std::sqrt(v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2]);
      if (n > 0)
        CHECK(std::abs(n - 1.0f) < 1e-4f);
    }
  }
  CHECK(turnSteps == da->sumRotations());
}

TEST_CASE("the scene turns a piece about every axis, either way, along every kind of path", "[ui][solutionscene][rotations]") {
  /* the solved file turns about x only: hand-made turns cover the rest
   * (test/turn_helpers.h), drawn as the player draws them */
  auto p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  const problem_c & prob = *p->getProblem(0);
  auto lock = prob.lockSolutions();
  const SolutionScene scene = SolutionScene::build(prob, prob.getSavedSolution(0)->getAssembly(), MeshOptions{});
  REQUIRE_FALSE(scene.empty());
  const int pieces = int(prob.getNumberOfPieces());

  for (const bttest::turnCase_t & c : bttest::everyTurn()) {
    INFO(c.name());
    auto sep = bttest::handTurn(prob, c);
    disasmToMoves_c moves(sep.get(), 20, unsigned(pieces));
    const Drawn start = drawnPiece(scene, moves, pieces, 1, 0);
    const Drawn end = drawnPiece(scene, moves, pieces, 1, 1);
    REQUIRE(start.count > 0);
    REQUIRE(end.count == start.count);
    CHECK_FALSE(near(start.mean, end.mean, 1e-2f));

    const Drawn justAfter = drawnPiece(scene, moves, pieces, 1, 1e-4f);
    CHECK(near(justAfter.lo, start.lo, 1e-2f));
    CHECK(near(justAfter.hi, start.hi, 1e-2f));
    const Drawn justBefore = drawnPiece(scene, moves, pieces, 1, 1 - 1e-4f);
    CHECK(near(justBefore.lo, end.lo, 1e-2f));
    CHECK(near(justBefore.hi, end.hi, 1e-2f));
    CHECK(near(justBefore.mean, end.mean, 1e-2f));

    // no jump on the way; the piece keeps its size
    Drawn prev = start;
    for (int k = 1; k <= 20; k++) {
      const Drawn now = drawnPiece(scene, moves, pieces, 1, k / 20.0f);
      CHECK(now.count == start.count);
      CHECK(length(now.mean - prev.mean) < 1.0f);
      prev = now;
    }
  }
}
