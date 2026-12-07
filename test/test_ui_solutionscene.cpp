/* Tests for btui's Solver scene: an assembly's pieces at a step of their
 * disassembly, solid, wireframe or hidden (C21).
 */
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "../src/uicore/solutionscene.h"

#include "../src/lib/disasmtomoves.h"
#include "../src/lib/disassembly.h"
#include "../src/lib/problem.h"
#include "../src/lib/problemsolve.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/solution.h"
#include "../src/lib/voxel.h"

#include <algorithm>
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
    solverOptions_t sopts;
    sopts.reduce = true;
    sopts.disassemble = true;
    sopts.settings = bttest::withThreads(1);
    problemCollectorOptions_t copts;
    copts.disassemble = true;
    problemSolve_c t(prob, std::move(sopts), copts, /*keepAssembler=*/false);
    REQUIRE(t.start());
    while (t.isRunning())
      t.drainFor(std::chrono::milliseconds(2));
    t.finish();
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
