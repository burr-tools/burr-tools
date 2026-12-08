/* Tests for btui's 2D grid cells: one cell per voxel of a layer, in the
 * shape of its voxel type, none overlapping, every one found by a hit test
 * at its centre (C08).
 */
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.h"

#include "../src/uicore/gridcells.h"
#include "../src/uicore/voxeledit.h"

#include "../src/lib/voxel.h"

#include <set>
#include <utility>
#include <vector>

using namespace btui;
using Catch::Matchers::WithinAbs;

namespace {
  Pt centroid(const GridCell & c) {
    if (c.round)
      return c.centre;
    Pt s;
    for (const Pt & p : c.outline) {
      s.x += p.x;
      s.y += p.y;
    }
    return { s.x / double(c.outline.size()), s.y / double(c.outline.size()) };
  }

  double area(const std::vector<Pt> & poly) {
    double a = 0;
    for (size_t i = 0; i < poly.size(); i++) {
      const Pt & p = poly[i];
      const Pt & q = poly[(i + 1) % poly.size()];
      a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
  }

  /* the voxels of a layer the voxel type has */
  int validInLayer(const voxel_c & v, Plane p, int layer) {
    const PlaneAxes a = planeAxes(p);
    const int d[3] = { int(v.getX()), int(v.getY()), int(v.getZ()) };
    int n = 0;
    for (int r = 0; r < d[a.row]; r++)
      for (int c = 0; c < d[a.col]; c++) {
        const Cell3 x = voxelAt(p, c, r, layer);
        n += v.validCoordinate(x.x, x.y, x.z) ? 1 : 0;
      }
    return n;
  }
}

TEST_CASE("a brick layer is cols x rows unit squares, numbered for rulers", "[ui][gridcells]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 4, 3, 5);
  GridLayout l = gridLayout(*v, Plane::XZ, 2);
  CHECK(l.squares);
  CHECK(l.cols == 4);
  CHECK(l.rows == 5);
  CHECK(l.width == 4);
  CHECK(l.height == 5);
  REQUIRE(l.cells.size() == 20);
  const int i = cellAt(l, { 1.5, 3.5 });
  REQUIRE(i >= 0);
  CHECK(l.cells[size_t(i)].voxel == Cell3{ 1, 2, 3 });
  CHECK(cellAt(l, { -0.5, 1 }) == -1);
  CHECK(cellAt(l, { 2, 5.5 }) == -1);
}

TEST_CASE("every voxel type's layer: one cell per voxel, counter-clockwise, inside the layout, hit at its centre", "[ui][gridcells]") {
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    const unsigned s = unsigned(sizeStep(t));
    auto v = bttest::makeVoxel(gt, 2 * s + (s > 1 ? 0 : 3), 2 * s + (s > 1 ? 0 : 2), 2 * s);
    for (int layer = 0; layer < int(v->getZ()); layer++) {
      INFO("layer " << layer);
      GridLayout l = gridLayout(*v, Plane::XY, layer);
      CHECK(int(l.cells.size()) == validInLayer(*v, Plane::XY, layer));
      CHECK_FALSE(l.cells.empty());
      for (size_t i = 0; i < l.cells.size(); i++) {
        const GridCell & c = l.cells[i];
        CHECK(area(c.outline) > 0);
        for (const Pt & p : c.outline) {
          CHECK(p.x >= -1e-9);
          CHECK(p.y >= -1e-9);
          CHECK(p.x <= l.width + 1e-9);
          CHECK(p.y <= l.height + 1e-9);
        }
        CHECK(cellAt(l, centroid(c)) == int(i));
      }
    }
  }
}

TEST_CASE("cellAt finds what a scan of every cell would, through its buckets", "[ui][gridcells]") {
  // PR 181 review: cellAt looks in the point's unit square only; the cell
  // it finds is the first, in order, that holds the point -- edges and
  // corners included, where neighbours meet -- and none outside every cell
  auto scan = [](const GridLayout & l, Pt p) {
    for (size_t i = 0; i < l.cells.size(); i++) {
      const GridCell & c = l.cells[i];
      if (c.round) {
        const double dx = p.x - c.centre.x, dy = p.y - c.centre.y;
        if (dx * dx + dy * dy <= c.radius * c.radius)
          return int(i);
        continue;
      }
      bool in = true;
      for (size_t k = 0; k < c.outline.size() && in; k++) {
        const Pt & a = c.outline[k];
        const Pt & b = c.outline[(k + 1) % c.outline.size()];
        in = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) >= -1e-9;
      }
      if (in)
        return int(i);
    }
    return -1;
  };
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    const unsigned s = unsigned(sizeStep(t));
    auto v = bttest::makeVoxel(gt, 3 * s + (s > 1 ? 0 : 4), 2 * s + (s > 1 ? 0 : 3), 2 * s);
    for (int layer = 0; layer < int(v->getZ()); layer++) {
      const GridLayout l = gridLayout(*v, Plane::XY, layer);
      REQUIRE_FALSE(l.cells.empty());
      int hits = 0, checked = 0;
      // a fine sweep, every edge and corner of the unit squares, a margin outside
      for (double y = -0.5; y <= l.height + 0.5; y += 1.0 / 24)
        for (double x = -0.5; x <= l.width + 0.5; x += 1.0 / 24) {
          const Pt p{ x, y };
          const int want = scan(l, p);
          if (cellAt(l, p) != want) {
            INFO("layer " << layer << " at " << x << ", " << y);
            CHECK(cellAt(l, p) == want);
          }
          hits += want >= 0;
          checked++;
        }
      CHECK(hits > 0);
      CHECK(checked > 0);
      // every corner of every cell: on edges they share
      for (const GridCell & c : l.cells)
        for (const Pt & q : c.outline)
          CHECK(cellAt(l, q) == scan(l, q));
    }
  }
  CHECK(cellAt(GridLayout{}, { 0.5, 0.5 }) == -1);
}

TEST_CASE("described grids lay out their horizontal layers via LayerModel", "[ui][gridcells]") {
  for (gridType_c::gridType t : { gridType_c::GT_TRIANGULAR_PRISM, gridType_c::GT_HEXAGONAL_PRISM,
                                  gridType_c::GT_CAIRO_PRISM, gridType_c::GT_RHOMBIC_TETRAHEDRA,
                                  gridType_c::GT_OCTAHEDRAL_TETRAHEDRA }) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 6, 6, 3);
    GridLayout l = gridLayout(*v, Plane::XY, 0);
    CHECK(l.width > 0.0);
    CHECK(l.height > 0.0);
    REQUIRE(!l.cells.empty());
    // every cell's centroid hits that cell, and its voxel is valid
    for (size_t i = 0; i < l.cells.size(); i++) {
      const GridCell & c = l.cells[i];
      CHECK(c.col == int(i));
      CHECK(c.row == 0);
      CHECK(v->validCoordinate(c.voxel.x, c.voxel.y, c.voxel.z));
      CHECK(cellAt(l, cellCentre(c)) == int(i));
    }
    // XZ and YZ are unavailable for described grids
    CHECK(gridLayout(*v, Plane::XZ, 0).cells.empty());
    CHECK(gridLayout(*v, Plane::YZ, 0).cells.empty());
  }
}

TEST_CASE("sphere layers hold the voxels whose x+y+z is even, as touching circles", "[ui][gridcells]") {
  gridType_c gt(gridType_c::GT_SPHERES);
  auto v = bttest::makeVoxel(gt, 3, 3, 2);
  GridLayout l0 = gridLayout(*v, Plane::XY, 0);
  GridLayout l1 = gridLayout(*v, Plane::XY, 1);
  CHECK(l0.cells.size() == 5);
  CHECK(l1.cells.size() == 4);
  for (const GridCell & c : l0.cells)
    CHECK(c.round);
}

TEST_CASE("arrow keys step to the next cell in their direction, for every voxel type", "[ui][gridcells]") {
  // the grid by keyboard (WCAG 2.1.1): from a cell, each arrow reaches a
  // neighbour or stops at the edge; every cell is reachable
  auto at = [](const GridLayout & l, int col, int row) {
    for (size_t i = 0; i < l.cells.size(); i++)
      if (l.cells[i].col == col && l.cells[i].row == row)
        return int(i);
    return -1;
  };
  gridType_c bricks(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(bricks, 3, 3, 1);
  const GridLayout l = gridLayout(*v, Plane::XY, 0);
  const int mid = at(l, 1, 1);
  CHECK(stepCell(l, mid, 1, 0) == at(l, 2, 1));
  CHECK(stepCell(l, mid, -1, 0) == at(l, 0, 1));
  CHECK(stepCell(l, mid, 0, 1) == at(l, 1, 2));          // up: rows count upward
  CHECK(stepCell(l, mid, 0, -1) == at(l, 1, 0));
  CHECK(stepCell(l, at(l, 2, 1), 1, 0) == -1);           // the edge
  CHECK(nearestCell(l, { 1.5, 1.5 }) == mid);

  // from the first cell, the four arrows reach every cell
  auto reached = [](const GridLayout & g) {
    std::set<int> seen{ 0 };
    std::vector<int> todo{ 0 };
    while (!todo.empty()) {
      const int c = todo.back();
      todo.pop_back();
      for (auto [dx, dy] : { std::pair{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) {
        const int n = stepCell(g, c, dx, dy);
        if (n >= 0 && seen.insert(n).second)
          todo.push_back(n);
      }
    }
    return seen.size();
  };
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    for (unsigned int x = 1; x <= 6; x++)
      for (unsigned int y = 1; y <= 6; y++) {
        auto w = bttest::makeVoxel(gt, x, y, 6);
        for (int layer = 0; layer < 6; layer++) {
          const GridLayout g = gridLayout(*w, Plane::XY, layer);
          INFO(x << " x " << y << ", layer " << layer);
          if (!g.cells.empty())
            CHECK(reached(g) == g.cells.size());
        }
      }
  }
  for (gridType_c::gridType t : { gridType_c::GT_TRIANGULAR_PRISM, gridType_c::GT_HEXAGONAL_PRISM,
                                  gridType_c::GT_CAIRO_PRISM, gridType_c::GT_RHOMBIC_TETRAHEDRA,
                                  gridType_c::GT_OCTAHEDRAL_TETRAHEDRA }) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    for (unsigned int x = 1; x <= 6; x++)
      for (unsigned int y = 1; y <= 6; y++) {
        auto w = bttest::makeVoxel(gt, x, y, 6);
        for (int layer = 0; layer < layerCount(*w, Plane::XY); layer++) {
          const GridLayout g = gridLayout(*w, Plane::XY, layer);
          INFO(x << " x " << y << ", layer " << layer);
          if (!g.cells.empty())
            CHECK(reached(g) == g.cells.size());
        }
      }
  }
}

TEST_CASE("the prism's other planes, and layers out of range, have no cells", "[ui][gridcells]") {
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 5, 5, 5);
    CHECK(gridLayout(*v, Plane::XY, -1).cells.empty());
    CHECK(gridLayout(*v, Plane::XY, 5).cells.empty());
    CHECK(gridLayout(*v, Plane::XZ, 5).cells.empty());
    CHECK(gridLayout(*v, Plane::XZ, 0).cells.empty() == (t == gridType_c::GT_TRIANGULAR_PRISM));
    CHECK(gridLayout(*v, Plane::YZ, 0).cells.empty() == (t == gridType_c::GT_TRIANGULAR_PRISM));
  }
}

TEST_CASE("an XZ or YZ layer of a symmetric grid is the XY layer with the axes swapped", "[ui][gridcells]") {
  // spheres, rhombic and tetra-octa: the same drawing, the cells' voxels
  // with the plane's axes; each cell hit at its own centre
  for (gridType_c::gridType t : { gridType_c::GT_SPHERES, gridType_c::GT_RHOMBIC, gridType_c::GT_TETRA_OCTA }) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 10, 10, 10);
    for (int layer : { 0, 1, 2, 3, 7 }) {
      INFO("layer " << layer);
      const GridLayout xy = gridLayout(*v, Plane::XY, layer);
      for (Plane p : { Plane::XZ, Plane::YZ }) {
        const GridLayout l = gridLayout(*v, p, layer);
        REQUIRE(l.cells.size() == xy.cells.size());
        CHECK(l.width == xy.width);
        CHECK(l.height == xy.height);
        for (size_t i = 0; i < l.cells.size(); i++) {
          const GridCell & a = l.cells[i];
          const GridCell & b = xy.cells[i];
          CHECK(a.col == b.col);
          CHECK(a.row == b.row);
          CHECK(a.voxel == voxelAt(p, a.col, a.row, layer));
          CHECK(v->validCoordinate(a.voxel.x, a.voxel.y, a.voxel.z));
          REQUIRE(a.outline.size() == b.outline.size());
          Pt m{ 0, 0 };
          for (const Pt & q : a.outline) {
            m.x += q.x / double(a.outline.size());
            m.y += q.y / double(a.outline.size());
          }
          CHECK(cellAt(l, m) == int(i));
        }
      }
    }
  }
}

TEST_CASE("a cylinder is the disc of a layer, or the wall of a ring unrolled", "[ui][gridcells][cylinder]") {
  for (const unsigned sectors : { 2u, 3u, 6u, 17u, 96u })
    for (const bool post : { false, true }) {
      INFO(sectors << " sectors, " << (post ? "from the axis" : "a hole at the axis"));
      cylinderGrid_t g;
      g.sectors = sectors;
      g.radii = { post ? 0.0 : 1.0, 2, 3.5 };
      const gridType_c gt(g);
      std::unique_ptr<voxel_c> v(gt.getVoxel(0, 0, 4, voxel_c::VX_EMPTY));

      const GridLayout disc = gridLayout(*v, Plane::XY, 3);
      CHECK(disc.disc);
      CHECK_FALSE(disc.squares);
      CHECK(disc.cols == int(sectors));
      CHECK(disc.rows == 2);
      CHECK(disc.width == kDiscUnits);     // the outer radius 3.5, scaled
      // it shrinks to fit a short editor (Qt's at 1280 x 800: 180 dp),
      // with room left for the sector numbers round it
      CHECK(cellSize(340, 180, disc.width, disc.height, disc.cellUnits) * disc.height <= 180 - 50);
      const double k = kDiscUnits / 7, m = kDiscUnits / 2;
      REQUIRE(disc.cells.size() == 2 * sectors);
      for (size_t i = 0; i < disc.cells.size(); i++) {
        const GridCell & c = disc.cells[i];
        CHECK(c.voxel == Cell3{ c.col, c.row, 3 });
        // the middle of the cell, which the corners' mean need not be in
        const double w = 2 * 3.14159265358979 * (c.col + 0.5) / sectors;
        const double r = k * (g.radii[size_t(c.row)] + g.radii[size_t(c.row) + 1]) / 2;
        CHECK(cellAt(disc, { m + r * std::cos(w), m + r * std::sin(w) }) == int(i));
      }
      CHECK(cellAt(disc, { 0.1, 0.1 }) == -1);
      if (!post)
        CHECK(cellAt(disc, { m, m + 0.1 }) == -1);

      const GridLayout wall = gridLayout(*v, Plane::XZ, 1);
      CHECK(wall.squares);
      CHECK_FALSE(wall.disc);
      CHECK(wall.cols == int(sectors));
      CHECK(wall.rows == 4);
      const int i = cellAt(wall, { 1.5, 2.5 });
      REQUIRE(i >= 0);
      CHECK(wall.cells[size_t(i)].voxel == Cell3{ 1, 1, 2 });

      CHECK(gridLayout(*v, Plane::XZ, 2).cells.empty());     // no such ring
      CHECK(gridLayout(*v, Plane::YZ, 0).cells.empty());
    }
}

TEST_CASE("a cylinder's disc has the same size at any radius, and finds its cells", "[ui][gridcells][cylinder]") {
  for (const double R : { 0.001, 3.0, 1000.0, 10000.0 })
    for (const unsigned sectors : { 6u, 96u }) {
      INFO("radius " << R << ", " << sectors << " sectors");
      cylinderGrid_t g;
      g.sectors = sectors;
      g.radii = { 0, R / 2, R };
      const gridType_c gt(g);
      std::unique_ptr<voxel_c> v(gt.getVoxel(0, 0, 1, voxel_c::VX_EMPTY));
      const GridLayout disc = gridLayout(*v, Plane::XY, 0);
      CHECK(disc.width == kDiscUnits);
      CHECK(disc.height == kDiscUnits);
      REQUIRE(disc.cells.size() == 2 * sectors);
      CHECK(size_t(disc.bucketCols) * size_t(disc.bucketRows) <= 144);     // its index too
      const double m = kDiscUnits / 2;
      for (size_t i = 0; i < disc.cells.size(); i++) {
        const GridCell & c = disc.cells[i];
        const double w = 2 * 3.14159265358979 * (c.col + 0.5) / sectors;
        const double r = m * (c.row + 0.5) / 2;
        CHECK(cellAt(disc, { m + r * std::cos(w), m + r * std::sin(w) }) == int(i));
      }
      CHECK(cellAt(disc, { 0.1, 0.1 }) == -1);
    }
}
