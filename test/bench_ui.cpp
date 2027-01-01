/* Micro-benchmarks of the redesigned GUI's hot paths in src/uicore: building
 * a shape's mesh, the 3D view's depth sort, vector export.
 *
 * Hidden ([.]): `just test` skips them. `just bench-ui` runs them, and CI
 * reports them without failing on them -- shared runners are too noisy to
 * gate on time. Compare runs on one machine (design/2026-10-08-qtgui-
 * performance-backlog.md, "Measuring").
 */
#include <catch2/catch_test_macros.hpp>
#include <catch2/benchmark/catch_benchmark.hpp>

#include "../src/lib/gridtype.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/voxel.h"
#include "../src/uicore/camera.h"
#include "../src/uicore/depthsort.h"
#include "../src/uicore/problemlist.h"
#include "../src/uicore/puzzlescene.h"
#include "../src/uicore/scenemesh.h"
#include "../src/uicore/solutionscene.h"
#include "../src/uicore/vectorexport.h"
#include "../src/lib/assembly.h"
#include "../src/lib/solution.h"
#include "../src/tools/gzstream.h"
#include "../src/tools/xml.h"

#include "test_helpers.h"

#include <random>
#include <string>

using namespace btui;

namespace {

  /* an edge^3 brick shape, filled; with `core`, a shell of fixed voxels
   * round a core of variable ones (a puzzle's result shape) */
  std::unique_ptr<voxel_c> cube(const gridType_c & gt, unsigned edge, bool core = false) {
    auto v = bttest::makeVoxel(gt, edge, edge, edge);
    v->setAll(voxel_c::VX_FILLED);
    if (core)
      for (unsigned z = 1; z + 1 < edge; z++)
        for (unsigned y = 1; y + 1 < edge; y++)
          for (unsigned x = 1; x + 1 < edge; x++)
            v->setState(x, y, z, voxel_c::VX_VARIABLE);
    return v;
  }

  MeshOptions blue(void) {
    MeshOptions o;
    o.piece = { 0, 0, 1 };
    return o;
  }

  /* the default voxel style, Classic: the library's half-edge drawing mesh */
  MeshOptions classic(void) {
    MeshOptions o = blue();
    o.style = VoxelStyle::Legacy;
    return o;
  }
}

TEST_CASE("building a shape's mesh", "[.][bench][scenemesh]") {
  const gridType_c gt(gridType_c::GT_BRICKS);
  const auto solid8 = cube(gt, 8), solid20 = cube(gt, 20), shell20 = cube(gt, 20, true), solid50 = cube(gt, 50);
  BENCHMARK("8^3 solid") { return buildShapeMesh(*solid8, blue()).opaque.size(); };
  BENCHMARK("20^3 solid") { return buildShapeMesh(*solid20, blue()).opaque.size(); };
  BENCHMARK("20^3 shell round a variable core") { return buildShapeMesh(*shell20, blue()).opaque.size(); };
  BENCHMARK("50^3 solid") { return buildShapeMesh(*solid50, blue()).opaque.size(); };
  // the editor's stroke budget scene (theViewIsReadyInTimeAfterAStrokeSegment):
  // every other voxel of 16^3, a fifth of them variable, every face exposed
  auto chequer = bttest::makeVoxel(gt, 16, 16, 16);
  for (unsigned x = 0; x < 16; x++)
    for (unsigned y = 0; y < 16; y++)
      for (unsigned z = 0; z < 16; z++)
        if ((x + y + z) % 2 == 0)
          chequer->setState(x, y, z, (x + y) % 5 == 0 ? voxel_c::VX_VARIABLE : voxel_c::VX_FILLED);
  BENCHMARK("16^3 chequerboard, every face exposed") { return buildShapeMesh(*chequer, blue()).opaque.size(); };
  BENCHMARK("Classic, 8^3 solid") { return buildShapeMesh(*solid8, classic()).opaque.size(); };
  BENCHMARK("Classic, 20^3 solid") { return buildShapeMesh(*solid20, classic()).opaque.size(); };
  BENCHMARK("Classic, 16^3 chequerboard") { return buildShapeMesh(*chequer, classic()).opaque.size(); };
}

TEST_CASE("the Puzzle scene", "[.][bench][puzzlescene]") {
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p->addShape(1, 1, 1);
  const unsigned s = p->addShape(16, 16, 16);
  for (unsigned z = 0; z < 16; z++)
    for (unsigned y = 0; y < 16; y++)
      for (unsigned x = 0; x < 16; x++)
        if ((x + y + z) % 2 == 0)
          p->getShape(s)->setState(x, y, z, voxel_c::VX_FILLED);
  btui::newProblem(*p);
  btui::setResult(*p, 0, 0);
  btui::setPieceCount(*p, 0, int(s), 100, 100);
  BENCHMARK("a selection: 16^3 checkerboard, 100 copies") {
    return btui::buildPuzzleScene(*p, 0, -1, btui::MeshOptions{}).objects.size();
  };
}

// what a click on another piece costs in the examples
TEST_CASE("the Puzzle scene of an example", "[.][bench][puzzlescene]") {
  for (const char * file : { "examples/PelikanBurr.xmpuzzle", "examples/SolidSixPieceBurrs.xmpuzzle" }) {
    auto str = openGzFile(file);
    REQUIRE(str);
    const auto p_ptr = puzzle_c::load(*str);
    const puzzle_c & p = *p_ptr;
    int selected = 0;
    BENCHMARK(std::string("another piece selected: ") + file) {
      selected = (selected + 1) % int(p.getNumberOfShapes());
      return btui::buildPuzzleScene(p, 0, selected, btui::MeshOptions{}).objects.size();
    };
  }
}

// what each frame of an eased move costs in the Solver: every piece's
// vertices placed anew
TEST_CASE("the Solver scene's frame", "[.][bench][solutionscene]") {
  auto str = openGzFile("examples/PelikanBurr.xmpuzzle");
  REQUIRE(str);
  const auto p = puzzle_c::load(*str);
  const problem_c & pr = *p->getProblem(0);
  REQUIRE(pr.getNumberOfSavedSolutions() > 0);
  for (const VoxelStyle style : { VoxelStyle::Flat, VoxelStyle::Legacy }) {
    MeshOptions o;
    o.style = style;
    const SolutionScene scene = SolutionScene::build(pr, pr.getSavedSolution(0)->getAssembly(), o);
    ShapeMesh kept;
    std::vector<LineSeg> wire;
    const std::string name = style == VoxelStyle::Flat ? "flat" : "legacy";
    BENCHMARK("compose, a new mesh, " + name) {
      ShapeMesh m;
      scene.compose(m, wire, nullptr, {}, false);
      return m.opaque.size();
    };
    BENCHMARK("compose, the mesh kept, " + name) {
      scene.compose(kept, wire, nullptr, {}, false);
      return kept.opaque.size();
    };
    printf("vertices %zu\n", kept.opaque.size());
  }
}

TEST_CASE("the 3D view's depth sort", "[.][bench][depthsort]") {
  // what an orbit asks for every frame: the order again for a turned view
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> d(-10.0f, 10.0f);
  std::vector<Vec3> centres(80000);
  for (Vec3 & c : centres)
    c = { d(rng), d(rng), d(rng) };
  Camera cam;
  cam.setViewport(800, 600);
  cam.setScene({ 0, 0, 0 }, 17.0f);
  DepthSorter sorter;
  std::vector<std::uint32_t> idx;
  int step = 0;
  BENCHMARK("80k triangles, a turned view") {
    const float a = float(step++) * 0.01f;
    cam.setOrientation(Camera::lookFrom({ std::sin(a), 0.4f, std::cos(a) }, 0));
    sorter.sort(centres, cam.viewMatrix(), 0, idx);
    return idx.size();
  };
}

TEST_CASE("vector export", "[.][bench][vectorexport]") {
  const gridType_c gt(gridType_c::GT_BRICKS);
  const auto shape = cube(gt, 20, true);
  const ShapeMesh mesh = buildShapeMesh(*shape, blue());
  std::vector<LineSeg> lines;
  addBoxEdges(lines, gridBounds(*shape), Rgba8{ 10, 20, 30, 255 }, 1.0f, 4.0f, 4.0f);
  Camera cam;
  cam.setViewport(800, 600);
  cam.setScene((mesh.boundsMin + mesh.boundsMax) * 0.5f, length(mesh.boundsMax - mesh.boundsMin) * 0.5f);
  VectorInput in;
  in.mesh = &mesh;
  in.lines = &lines;
  in.view = cam.viewMatrix();
  in.projection = cam.projectionMatrix();
  in.width = 800;
  in.height = 600;
  BENCHMARK("project a 20^3 shape") { return projectScene(in).prims.size(); };
  const VectorPage page = projectScene(in);
  BENCHMARK("write it as SVG") { return writeVector(page, VectorFormat::SVG, "bench").size(); };
}
