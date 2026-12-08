/* Tests for btui::buildShapeMesh, picking and the overlay geometry, on every
 * grid type. Example puzzles are read from the project root.
 */
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "../src/uicore/camera.h"
#include "../src/uicore/gridcells.h"
#include "../src/uicore/piecemotion.h"
#include "../src/uicore/scenemesh.h"
#include "../src/uicore/voxeledit.h"

#include "test_helpers.h"

#include "../src/halfedge/polyhedron.h"
#include "../src/lib/cylindergrid.h"
#include "../src/lib/stl.h"
#include "../src/tools/gzstream.h"
#include "../src/tools/xml.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>

using namespace btui;
using Catch::Matchers::WithinAbs;

namespace {

  MeshOptions blue(void) {
    MeshOptions o;
    o.piece = { 0, 0, 1 };
    return o;
  }

  // a channel as the mesh stores it (scenemesh.cpp's rgba)
  std::uint8_t channel8(float v) { return std::uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

  std::unique_ptr<puzzle_c> loadPuzzle(const char * file) {
    auto str = openGzFile(file);
    if (!str) return nullptr;
    return puzzle_c::load(*str);
  }

  bool inside(const ShapeMesh & m, const MeshVertex & v) {
    const float e = 0.51f;   // the voxel style's bevels stay inside, the variable marker lifts by 0.005
    return v.pos[0] >= m.boundsMin.x - e && v.pos[0] <= m.boundsMax.x + e &&
           v.pos[1] >= m.boundsMin.y - e && v.pos[1] <= m.boundsMax.y + e &&
           v.pos[2] >= m.boundsMin.z - e && v.pos[2] <= m.boundsMax.z + e;
  }
}

TEST_CASE("an empty shape gives an empty mesh", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 3, 3, 3);
  ShapeMesh m = buildShapeMesh(*v, blue());
  CHECK(m.empty());
  CHECK(buildPickMesh(*v).empty());
}

TEST_CASE("every grid type builds triangles inside its bounds", "[ui][scenemesh]") {
  for (auto t : bttest::NATIVE_GRIDS) {
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 4, 4, 4);
    // a few filled cells, wherever the grid has valid ones
    int placed = 0;
    for (unsigned x = 0; x < 4 && placed < 4; x++)
      for (unsigned y = 0; y < 4 && placed < 4; y++)
        for (unsigned z = 0; z < 4 && placed < 4; z++)
          if (v->validCoordinate(x, y, z)) { v->setState(x, y, z, voxel_c::VX_FILLED); placed++; }
    REQUIRE(placed > 0);

    ShapeMesh m = buildShapeMesh(*v, blue());
    INFO(bttest::gridName(t));
    CHECK_FALSE(m.opaque.empty());
    CHECK(m.translucent.empty());
    CHECK(m.opaque.size() % 3 == 0);
    for (const auto & vert : m.opaque) {
      CHECK(inside(m, vert));
      CHECK_THAT(std::hypot(vert.normal[0], vert.normal[1], vert.normal[2]), WithinAbs(1.0, 1e-3));
    }
    CHECK_FALSE(buildPickMesh(*v).empty());
  }
}

TEST_CASE("an STL exporter mesh is drawn grey, or see-through with its insides", "[ui][scenemesh]") {
  for (auto t : bttest::NATIVE_GRIDS) {
    gridType_c gt(t);
    if (!(gt.getCapabilities() & gridType_c::CAP_STLEXPORT))
      continue;
    INFO(bttest::gridName(t));
    auto v = bttest::makeVoxel(gt, 3, 3, 3);
    int placed = 0;
    for (unsigned x = 0; x < 3 && placed < 2; x++)
      for (unsigned y = 0; y < 3 && placed < 2; y++)
        for (unsigned z = 0; z < 3 && placed < 2; z++)
          if (v->validCoordinate(x, y, z)) { v->setState(x, y, z, voxel_c::VX_FILLED); placed++; }
    std::unique_ptr<stlExporter_c> stl(gt.getStlExporter());
    REQUIRE(stl);
    std::unique_ptr<Polyhedron> poly(stl->getMesh(*v));
    REQUIRE(poly);

    const ShapeMesh solid = buildPolyhedronMesh(*poly, false);
    CHECK_FALSE(solid.opaque.empty());
    CHECK(solid.translucent.empty());
    CHECK(solid.opaque.size() % 3 == 0);
    CHECK(solid.boundsMax.x > solid.boundsMin.x);
    CHECK(solid.opaque.front().color.r == solid.opaque.front().color.g);
    CHECK(solid.opaque.front().color.a == 255);
    for (const auto & vert : solid.opaque) {
      CHECK(vert.pos[0] >= solid.boundsMin.x - 1e-4f);
      CHECK(vert.pos[0] <= solid.boundsMax.x + 1e-4f);
    }

    const ShapeMesh xray = buildPolyhedronMesh(*poly, true);
    CHECK(xray.opaque.empty());
    CHECK(xray.translucent.size() == solid.opaque.size());
    CHECK(xray.translucent.front().color.a == 26);    // 10 %
  }
}

TEST_CASE("classic style: variable voxels are opaque and carry the black marker", "[ui][scenemesh]") {
  // as legacy voxelframe draws them: solid, told apart by the marker
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  MeshOptions o = blue();
  o.style = VoxelStyle::Legacy;
  ShapeMesh m = buildShapeMesh(*v, o);
  CHECK(m.translucent.empty());
  REQUIRE_FALSE(m.opaque.empty());
  bool marker = false, variableFace = false;
  for (const auto & vert : m.opaque) {
    CHECK(vert.color.a == 255);
    if (vert.cell[0] == 1.0f) {
      variableFace = true;
      if (vert.color.r == 0 && vert.color.g == 0 && vert.color.b == 0)
        marker = true;
    }
  }
  CHECK(variableFace);
  CHECK(marker);
}

TEST_CASE("classic style: a problem's play and bevel shape its pieces, the flat style keeps the voxels", "[ui][scenemesh]") {
  // design/2026-12-13-qtgui-rotations.md, D5: the STL and legacy styles draw
  // the pieces rotation moves are checked for; the flat style the voxels
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 1, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  auto lowest = [](const ShapeMesh & m) {
    float lo = 1e9f;
    for (const auto & vert : m.opaque)
      lo = std::min(lo, vert.pos[0]);
    return lo;
  };
  MeshOptions o = blue();
  o.style = VoxelStyle::Legacy;
  const float own = lowest(buildShapeMesh(*v, o));
  o.stlModel = rotationGeometry::model_t{ 0.2, 0.05 };
  const float model = lowest(buildShapeMesh(*v, o));
  CHECK_THAT(own, Catch::Matchers::WithinAbs(0.005, 1e-5));
  CHECK_THAT(model, Catch::Matchers::WithinAbs(0.1, 1e-5));

  o.style = VoxelStyle::Flat;
  CHECK_THAT(lowest(buildShapeMesh(*v, o)), Catch::Matchers::WithinAbs(0.0, 1e-5));
}
TEST_CASE("classic style: piece colour alternates the legacy light and dark shades", "[ui][scenemesh]") {
  // legacy's voxel style checker: neighbouring voxels take opposite shades
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  MeshOptions o;
  o.style = VoxelStyle::Legacy;
  o.piece = { 0.0f, 1.0f, 0.0f };
  ShapeMesh m = buildShapeMesh(*v, o);
  std::set<int> greens0, greens1;
  for (const auto & vert : m.opaque) {
    CHECK(vert.color.r <= 26);   // light shade of 0 is 0.1
    (vert.cell[0] == 0 ? greens0 : greens1).insert(vert.color.g);
  }
  // dark shade 0.9 * 1 -> 230, light shade 1.0 -> 255, one per voxel
  REQUIRE(greens0.size() == 1);
  REQUIRE(greens1.size() == 1);
  CHECK(*greens0.begin() != *greens1.begin());
  for (int g : { *greens0.begin(), *greens1.begin() })
    CHECK((g == 230 || g == 255));
}

namespace {

  /* the sides of triangle i of a vertex list that carry an outline: a side's
   * coordinate stays below kNoOutline at all three corners */
  // the sides of a triangle drawn with a full line (edge offset 0)
  int outlinedSides(const std::vector<MeshVertex> & v, size_t tri) {
    int n = 0;
    for (int side = 0; side < 3; side++) {
      bool outlined = true;
      for (size_t k = 0; k < 3; k++)
        if (v[3 * tri + k].edge[side] >= 1.5f)
          outlined = false;
      n += outlined ? 1 : 0;
    }
    return n;
  }
}

TEST_CASE("flat style: each exposed face in the shape's own colour, no checker or bevels", "[ui][scenemesh]") {
  // C06 / the mock's render3d: plain faces, the colour as is
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  MeshOptions o;
  o.piece = { 0.0f, 1.0f, 0.0f };
  REQUIRE(o.style == VoxelStyle::Flat);             // the default
  const ShapeMesh m = buildShapeMesh(*v, o);
  CHECK(m.translucent.empty());
  // two cubes side by side: 10 outer faces, two triangles each, nothing else
  CHECK(m.opaque.size() == 10 * 2 * 3);
  for (const auto & vert : m.opaque) {
    CHECK(vert.color.r == 0);
    CHECK(vert.color.g == 255);
    CHECK(vert.color.b == 0);
    CHECK(vert.edge[3] == 0.0f);                    // solid outlines
  }
}

TEST_CASE("flat style: the outline follows each face's sides, not the fan's diagonals", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 1, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  const ShapeMesh m = buildShapeMesh(*v, blue());
  REQUIRE(m.opaque.size() == 6 * 2 * 3);
  // every square face is two triangles; each has two of the square's sides
  // outlined and the shared diagonal not
  for (size_t tri = 0; tri < m.opaque.size() / 3; tri++)
    CHECK(outlinedSides(m.opaque, tri) == 2);
  // the barycentric part: each corner is 1 for its own side's coordinate
  const MeshVertex & a = m.opaque[0];
  CHECK((a.edge[0] == 1.0f || a.edge[0] == 1.0f + kNoOutline));

  // a lone triangular prism: its triangular end faces are outlined all round
  gridType_c tri(gridType_c::GT_TRIANGULAR_PRISM);
  // (NG's grid: not every coordinate of the box is a prism; the first is)
  auto p = bttest::makeVoxel(tri, 4, 4, 4);
  bool placed = false;
  for (unsigned x = 0; x < 4 && !placed; x++)
    for (unsigned y = 0; y < 4 && !placed; y++)
      for (unsigned z = 0; z < 4 && !placed; z++)
        if (p->validCoordinate(x, y, z)) {
          p->setState(x, y, z, voxel_c::VX_FILLED);
          placed = true;
        }
  REQUIRE(placed);
  const ShapeMesh pm = buildShapeMesh(*p, blue());
  REQUIRE_FALSE(pm.opaque.empty());
  int full = 0;
  for (size_t t = 0; t < pm.opaque.size() / 3; t++)
    full += outlinedSides(pm.opaque, t) == 3 ? 1 : 0;
  CHECK(full == 2);
}

TEST_CASE("flat style: every voxel face is outlined, inside a flat region too", "[ui][scenemesh]") {
  // two cubes side by side: ten exposed faces, twenty triangles, each with
  // two of its square's sides outlined -- the sides the two top faces
  // (front, back, bottom) share as well as the box's own edges
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  const ShapeMesh m = buildShapeMesh(*v, blue());
  REQUIRE(m.opaque.size() == 10 * 2 * 3);
  int outlined = 0;
  for (size_t t = 0; t < m.opaque.size() / 3; t++)
    outlined += outlinedSides(m.opaque, t);
  CHECK(outlined == 40);

  // a fixed voxel next to a variable one: the colour changes at the
  // boundary, so the boundary is outlined like an edge (the fixed cube
  // keeps all six faces, seen through the variable one; the variable one
  // has five, none against the fixed one, its full lines drawn as dashed
  // lines rather than by the face shader)
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  const ShapeMesh b = buildShapeMesh(*v, blue());
  outlined = 0;
  for (const auto * list : { &b.opaque, &b.translucent })
    for (size_t t = 0; t < list->size() / 3; t++)
      outlined += outlinedSides(*list, t);
  CHECK(outlined == 6 * 4);
  CHECK(b.edges.size() == 12);

  // a concave corner is an edge too: an L of three cubes
  auto l = bttest::makeVoxel(gt, 2, 2, 1);
  l->setState(0, 0, 0, voxel_c::VX_FILLED);
  l->setState(1, 0, 0, voxel_c::VX_FILLED);
  l->setState(0, 1, 0, voxel_c::VX_FILLED);
  const ShapeMesh lm = buildShapeMesh(*l, blue());
  // the inner corner's two faces meet at a right angle: both their sides there are outlined
  bool innerOutlined = false;
  for (size_t t = 0; t < lm.opaque.size() / 3; t++) {
    const MeshVertex * tv = &lm.opaque[3 * t];
    // a face of cube (1,0,0) facing +y, or of cube (0,1,0) facing +x
    const bool inner = (tv->cell[0] == 1.0f && tv->normal[1] > 0.9f) || (tv->cell[1] == 1.0f && tv->normal[0] > 0.9f);
    if (inner && outlinedSides(lm.opaque, t) == 2)
      innerOutlined = true;
  }
  CHECK(innerOutlined);
}

TEST_CASE("flat style: variable voxels are a lighter tint of the hue, see-through, one solid", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  const ShapeMesh m = buildShapeMesh(*v, blue());
  REQUIRE_FALSE(m.translucent.empty());
  const Rgb tint = variableTint({ 0, 0, 1 }, kVariableTint3D);
  CHECK(tint.r > 0.2f);                              // towards white
  CHECK(tint.b == 1.0f);                             // still blue
  CHECK(m.edges.size() == 12);                       // the dashed outline: lines, one per edge
  for (const auto & vert : m.translucent) {
    CHECK(vert.cell[0] == 1.0f);
    CHECK(vert.edge[3] == 0.0f);                     // no dashes: the tint and the alpha mark it
    CHECK(vert.color.a == channel8(kVariableAlpha));
    CHECK(vert.color.r == channel8(tint.r));
    CHECK(vert.color.g == channel8(tint.g));
    CHECK(vert.color.b == 255);
  }
  for (const auto & vert : m.opaque) {
    CHECK(vert.color.a == 255);
    CHECK(vert.color.b == 255);
    CHECK(vert.color.r == 0);
  }
  // the fixed voxel stays a closed cube, seen through its variable
  // neighbour; the variable one has no face against it
  CHECK(m.opaque.size() == 6 * 2 * 3);
  CHECK(m.translucent.size() == 5 * 2 * 3);

  // variableAlpha 1: the variable voxels an opaque solid of the tint
  MeshOptions o = blue();
  o.variableAlpha = 1.0f;
  const ShapeMesh solid = buildShapeMesh(*v, o);
  CHECK(solid.translucent.empty());
  CHECK(solid.opaque.size() == (6 + 5) * 2 * 3);
}

TEST_CASE("flat style: variable neighbours are one body, no face between them", "[ui][scenemesh]") {
  // the renderer blends the body's nearest surface only (the layer rule),
  // so a face inside it would never show; legacy's classic style draws
  // its own surface
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_VARIABLE);
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  const ShapeMesh m = buildShapeMesh(*v, blue());
  CHECK(m.opaque.empty());
  CHECK(m.translucent.size() == 10 * 2 * 3);         // the outer faces only

  // the classic style keeps legacy's surface only
  MeshOptions classic = blue();
  classic.style = VoxelStyle::Legacy;
  const ShapeMesh c = buildShapeMesh(*v, classic);
  CHECK(c.translucent.empty());
}

TEST_CASE("flat style: spheres stay round and draw no facet lines", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_SPHERES);
  auto v = bttest::makeVoxel(gt, 2, 2, 2);
  int placed = 0;
  for (unsigned x = 0; x < 2; x++)
    for (unsigned y = 0; y < 2; y++)
      for (unsigned z = 0; z < 2; z++)
        if (v->validCoordinate(x, y, z)) { v->setState(x, y, z, voxel_c::VX_FILLED); placed++; }
  REQUIRE(placed > 0);
  const ShapeMesh flat = buildShapeMesh(*v, blue());
  MeshOptions classic = blue();
  classic.style = VoxelStyle::Legacy;
  const ShapeMesh old = buildShapeMesh(*v, classic);
  CHECK(flat.opaque.size() == old.opaque.size());    // the same round mesh
  for (const auto & vert : flat.opaque) {
    CHECK(vert.edge[0] >= 1.5f);
    CHECK(vert.edge[1] >= 1.5f);
    CHECK(vert.edge[2] >= 1.5f);
    CHECK(vert.color.b == 255);                      // one colour, no checker
  }
}

namespace {
  /* a ball through points with their outward normals: p = c + r n, the centre
   * and radius by least squares. A ball of a packing is drawn only in part
   * (where it touches another there is nothing to draw), so the points' mean is
   * no centre; the normals still point away from it. */
  struct Ball { Vec3 centre; float radius; };
  Ball fitBall(const std::vector<std::pair<Vec3, Vec3>> & pointsAndNormals) {
    double a[4][5] = {};
    for (const auto & [p, n] : pointsAndNormals) {
      // three equations a row: p_k = c_k + r n_k
      const double pk[3] = { p.x, p.y, p.z }, nk[3] = { n.x, n.y, n.z };
      for (int k = 0; k < 3; k++) {
        double row[4] = { 0, 0, 0, nk[k] };
        row[k] = 1;
        for (int i = 0; i < 4; i++) {
          for (int j = 0; j < 4; j++)
            a[i][j] += row[i] * row[j];
          a[i][4] += row[i] * pk[k];
        }
      }
    }
    for (int i = 0; i < 4; i++) {
      int pivot = i;
      for (int r = i + 1; r < 4; r++)
        if (std::fabs(a[r][i]) > std::fabs(a[pivot][i]))
          pivot = r;
      for (int j = 0; j < 5; j++)
        std::swap(a[i][j], a[pivot][j]);
      for (int r = 0; r < 4; r++)
        if (r != i) {
          const double f = a[r][i] / a[i][i];
          for (int j = i; j < 5; j++)
            a[r][j] -= f * a[i][j];
        }
    }
    return { Vec3(float(a[0][4] / a[0][0]), float(a[1][4] / a[1][1]), float(a[2][4] / a[2][2])),
             float(a[3][4] / a[3][3]) };
  }
}

TEST_CASE("spheres side by side touch, in every style", "[ui][scenemesh]") {
  // AC-C18-05 ("spheres touching"), C14: closely packed, as the 3D views draw them
  gridType_c gt(gridType_c::GT_SPHERES);
  auto v = bttest::makeVoxel(gt, 3, 3, 3);
  for (unsigned x = 0; x < 3; x++)
    for (unsigned y = 0; y < 3; y++)
      for (unsigned z = 0; z < 3; z++)
        if (v->validCoordinate(x, y, z))
          v->setState(x, y, z, voxel_c::VX_FILLED);
  for (const VoxelStyle style : { VoxelStyle::Flat, VoxelStyle::Legacy }) {
    MeshOptions o = blue();
    o.style = style;
    const ShapeMesh m = buildShapeMesh(*v, o);
    // each ball's vertices by the cell they carry
    std::map<std::array<float, 3>, std::vector<std::pair<Vec3, Vec3>>> cells;
    for (const MeshVertex & mv : m.opaque)
      cells[{ mv.cell[0], mv.cell[1], mv.cell[2] }].push_back(
          { Vec3(mv.pos[0], mv.pos[1], mv.pos[2]), Vec3(mv.normal[0], mv.normal[1], mv.normal[2]) });
    REQUIRE(cells.size() >= 2);
    std::vector<Ball> balls;
    for (const auto & [cell, points] : cells)
      balls.push_back(fitBall(points));
    float nearest = 1e9f, radius = 0;
    for (size_t i = 0; i < balls.size(); i++) {
      radius = std::max(radius, balls[i].radius);
      for (size_t j = i + 1; j < balls.size(); j++)
        nearest = std::min(nearest, length(balls[i].centre - balls[j].centre));
    }
    INFO("style " << int(style) << ": " << balls.size() << " balls, nearest centres " << nearest
                  << " apart, radius " << radius);
    // touching: two radii apart, within the tessellation's few percent -- not apart, not merged
    CHECK(nearest <= 2 * radius * 1.05f);
    CHECK(nearest >= 2 * radius * 0.95f);
  }
}

TEST_CASE("STL style: the fixed voxels chamfered in the shape's colour, the variable ones a see-through tinted solid", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  MeshOptions o = blue();
  o.style = VoxelStyle::Stl;
  ShapeMesh m = buildShapeMesh(*v, o);
  REQUIRE_FALSE(m.opaque.empty());
  REQUIRE_FALSE(m.translucent.empty());
  CHECK(m.opaque.size() > 6 * 2 * 3);              // the chamfers: more than a plain cube's faces
  for (const auto & vert : m.translucent)
    CHECK(vert.color.a == channel8(kVariableAlpha));
  // the two solids looked at together below
  m.opaque.insert(m.opaque.end(), m.translucent.begin(), m.translucent.end());
  const std::uint8_t shadeB = 255, tintR = channel8(variableTint({ 0, 0, 1 }, kVariableTint3D).r);
  float lo[2][3] = { { 1e9f, 1e9f, 1e9f }, { 1e9f, 1e9f, 1e9f } }, hi[2][3] = { { -1e9f, -1e9f, -1e9f }, { -1e9f, -1e9f, -1e9f } };
  size_t count[2] = { 0, 0 };
  for (const auto & vert : m.opaque) {
    CHECK(vert.edge[0] == kNoOutline);              // no outlines
    CHECK(vert.cell[1] == 0.0f);                    // each face on its own voxel, for Dim other layers
    CHECK(vert.cell[2] == 0.0f);
    const int part = vert.cell[0] == 0.0f ? 0 : 1;   // the fixed voxel's solid or the variable one's
    CHECK(vert.cell[0] == float(part));
    CHECK(vert.color.b == shadeB);
    CHECK(vert.color.r == (part == 0 ? 0 : tintR));
    CHECK(vert.color.a == (part == 0 ? 255 : channel8(kVariableAlpha)));
    CHECK_THAT(std::hypot(vert.normal[0], vert.normal[1], vert.normal[2]), WithinAbs(1.0, 1e-3));
    count[part]++;
    for (int k = 0; k < 3; k++) {
      lo[part][k] = std::min(lo[part][k], vert.pos[k]);
      hi[part][k] = std::max(hi[part][k], vert.pos[k]);
    }
  }
  // two solids on the voxel grid, in the shape's own units, each inset by
  // the view's gap (0.02): the fixed cube and, next to it, the variable one
  CHECK(count[0] > 0);
  CHECK(count[1] > 0);
  for (int k = 0; k < 3; k++) {
    CHECK_THAT(lo[0][k], WithinAbs(0.0, 0.03));
    CHECK_THAT(hi[0][k], WithinAbs(1.0, 0.03));
    CHECK_THAT(lo[1][k], WithinAbs(k == 0 ? 1.0 : 0.0, 0.03));
    CHECK_THAT(hi[1][k], WithinAbs(k == 0 ? 2.0 : 1.0, 0.03));
  }
  // the view's bounds stay the whole shape's, so switching styles keeps the camera
  CHECK_THAT(m.boundsMax.x, WithinAbs(2.0, 1e-6));

  // only variable voxels: the tinted solid alone
  auto w = bttest::makeVoxel(gt, 1, 1, 1);
  w->setState(0, 0, 0, voxel_c::VX_VARIABLE);
  const ShapeMesh onlyVariable = buildShapeMesh(*w, o);
  CHECK(onlyVariable.opaque.empty());
  REQUIRE_FALSE(onlyVariable.translucent.empty());
  CHECK(onlyVariable.translucent.front().color.r == tintR);
}

TEST_CASE("STL style: a face across several layers is cut at them, so Dim other layers dims only theirs", "[ui][scenemesh]") {
  // the exporter merges a column's sides into one face; each layer gets its own pieces
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 1, 1, 3);
  v->setAll(voxel_c::VX_FILLED);
  MeshOptions o = blue();
  o.style = VoxelStyle::Stl;
  const ShapeMesh m = buildShapeMesh(*v, o);
  REQUIRE(m.opaque.size() % 3 == 0);
  std::set<int> layers;
  for (size_t i = 0; i < m.opaque.size(); i += 3) {
    const float cz = m.opaque[i].cell[2];
    layers.insert(int(cz));
    for (size_t k = 0; k < 3; k++) {
      const MeshVertex & mv = m.opaque[i + k];
      CHECK(mv.cell[2] == cz);                              // one cell a triangle
      CHECK(mv.pos[2] >= cz - 1e-3f);                       // and within its layer
      CHECK(mv.pos[2] <= cz + 1.0f + 1e-3f);
    }
  }
  CHECK(layers == std::set<int>{ 0, 1, 2 });
}

TEST_CASE("STL style: every voxel type's faces are cut at its cells' walls, so Dim other layers dims only theirs", "[ui][scenemesh]") {
  // the prism, rhombic and tetra-octa meshers merge faces across cells as
  // the brick exporter does; spheres' faces are each ball's own. Every
  // triangle lies in the one cell it names -- the cell's extent from a
  // shape holding that voxel alone; a cell the surface only grazes at a
  // corner may hold a piece of the chamfer -- and every layer with a cell
  // on the surface has pieces of its own
  MeshOptions o = blue();
  o.style = VoxelStyle::Stl;
  for (auto t : bttest::NATIVE_GRIDS) {
    gridType_c gt(t);
    INFO(bttest::gridName(t));
    const unsigned n = t == gridType_c::GT_RHOMBIC ? 15 : t == gridType_c::GT_TETRA_OCTA ? 12 : 4;
    auto v = bttest::makeVoxel(gt, n, n, n);
    for (unsigned x = 0; x < n; x++)
      for (unsigned y = 0; y < n; y++)
        for (unsigned z = 0; z < n; z++)
          if (v->validCoordinate(x, y, z))
            v->setState(x, y, z, voxel_c::VX_FILLED);

    // the layers with a cell on the surface, and a cell's extent
    MeshOptions flat = blue();
    flat.style = VoxelStyle::Flat;
    std::set<int> surfaceLayers;
    for (const MeshVertex & mv : buildShapeMesh(*v, flat).opaque)
      surfaceLayers.insert(int(mv.cell[2]));
    std::map<std::array<int, 3>, std::array<float, 6>> extent;
    auto extentOf = [&](const std::array<int, 3> & c) {
      auto it = extent.find(c);
      if (it != extent.end())
        return it->second;
      auto one = bttest::makeVoxel(gt, n, n, n);
      one->setState(unsigned(c[0]), unsigned(c[1]), unsigned(c[2]), voxel_c::VX_FILLED);
      std::array<float, 6> box{ 1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f };
      for (const MeshVertex & w : buildShapeMesh(*one, flat).opaque)
        for (int k = 0; k < 3; k++) {
          box[size_t(k)] = std::min(box[size_t(k)], w.pos[k]);
          box[size_t(k) + 3] = std::max(box[size_t(k) + 3], w.pos[k]);
        }
      extent[c] = box;
      return box;
    };

    const ShapeMesh m = buildShapeMesh(*v, o);
    REQUIRE(m.opaque.size() % 3 == 0);
    std::set<int> layers;
    int outside = 0;
    for (size_t i = 0; i < m.opaque.size(); i += 3) {
      const MeshVertex * tri = &m.opaque[i];
      const std::array<int, 3> c{ int(tri[0].cell[0]), int(tri[0].cell[1]), int(tri[0].cell[2]) };
      layers.insert(c[2]);
      for (int k = 0; k < 3; k++)
        REQUIRE((tri[k].cell[0] == tri[0].cell[0] && tri[k].cell[1] == tri[0].cell[1] && tri[k].cell[2] == tri[0].cell[2]));
      REQUIRE(v->getState(unsigned(c[0]), unsigned(c[1]), unsigned(c[2])) == voxel_c::VX_FILLED);
      const std::array<float, 6> box = extentOf(c);
      for (int k = 0; k < 3; k++)
        for (int a = 0; a < 3; a++)
          if (tri[k].pos[a] < box[size_t(a)] - 1e-3f || tri[k].pos[a] > box[size_t(a) + 3] + 1e-3f)
            outside++;
    }
    CHECK(outside == 0);
    for (const int l : surfaceLayers)
      CHECK(layers.count(l) == 1);
  }
}

TEST_CASE("STL style: every grid builds its mesh inside the bounds, each face on its voxel", "[ui][scenemesh]") {
  MeshOptions o = blue();
  o.style = VoxelStyle::Stl;
  for (auto t : bttest::NATIVE_GRIDS) {
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 4, 4, 4);
    int placed = 0;
    for (unsigned x = 0; x < 4 && placed < 4; x++)
      for (unsigned y = 0; y < 4 && placed < 4; y++)
        for (unsigned z = 0; z < 4 && placed < 4; z++)
          if (v->validCoordinate(x, y, z)) { v->setState(x, y, z, voxel_c::VX_FILLED); placed++; }
    REQUIRE(placed > 0);
    INFO(bttest::gridName(t));
    const ShapeMesh m = buildShapeMesh(*v, o);
    CHECK_FALSE(m.opaque.empty());
    CHECK(m.translucent.empty());
    for (const auto & vert : m.opaque)
      CHECK(inside(m, vert));
    // each face knows its voxel, a filled one (Dim other layers)
    for (const auto & vert : m.opaque) {
      REQUIRE(vert.cell[0] >= 0.0f);
      CHECK(v->getState(unsigned(vert.cell[0]), unsigned(vert.cell[1]), unsigned(vert.cell[2])) == voxel_c::VX_FILLED);
    }
  }
}

TEST_CASE("voxel colour uses the puzzle palette for coloured voxels", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  v->setColor(1, 0, 0, 1);
  MeshOptions o = blue();
  o.colors = ColorMode::Voxel;
  o.palette = { { 1, 0, 0 } };
  ShapeMesh m = buildShapeMesh(*v, o);
  bool red = false;
  for (const auto & vert : m.opaque)
    if (vert.color.r == 255 && vert.color.b == 0)
      red = true;
  CHECK(red);
}

TEST_CASE("picking a cube from outside finds the voxel and face under the ray", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 3, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(2, 0, 0, voxel_c::VX_FILLED);
  auto pm = buildPickMesh(*v);

  // straight down the -Z axis onto the voxel at x = 2
  PickHit h = pick(pm, { 2.5f, 0.5f, 10 }, { 0, 0, -1 });
  REQUIRE(h.hit);
  unsigned x, y, z;
  REQUIRE(v->indexToXYZ(h.voxel, &x, &y, &z));
  CHECK(x == 2);
  CHECK_THAT(h.point.z, WithinAbs(1.0, 1e-4));

  // the face's neighbour index leads to the cell in front of it
  int nx, ny, nz;
  REQUIRE(v->getNeighbor(unsigned(h.face), 0, int(x), int(y), int(z), &nx, &ny, &nz));
  CHECK(nx == 2);
  CHECK(nz == 1);

  // along the X axis the near voxel shadows the far one
  PickHit near = pick(pm, { -5, 0.5f, 0.5f }, { 1, 0, 0 });
  REQUIRE(near.hit);
  REQUIRE(v->indexToXYZ(near.voxel, &x, &y, &z));
  CHECK(x == 0);

  // and the gap between them is empty
  CHECK_FALSE(pick(pm, { 1.5f, 0.5f, 10 }, { 0, 0, -1 }).hit);
}

TEST_CASE("the fast pick mesh picks what the library's flat mesh does, for every voxel type", "[ui][scenemesh]") {
  // rays from every side through a scattered shape (variable voxels among
  // the fixed ones) meet the same voxel and face in both
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 6, 6, 6);
    for (int x = 0; x < 6; x++)
      for (int y = 0; y < 6; y++)
        for (int z = 0; z < 6; z++)
          if (v->validCoordinate(x, y, z) && (x * 7 + y * 3 + z * 5) % 4 != 0)
            v->setState(unsigned(x), unsigned(y), unsigned(z),
                        (x + y + z) % 5 == 0 ? voxel_c::VX_VARIABLE : voxel_c::VX_FILLED);
    const auto fast = buildPickMesh(*v);
    const auto slow = buildPickMeshFromFlatMesh(*v);
    REQUIRE(!fast.empty());
    float cx, cy, cz;
    v->calculateSize(&cx, &cy, &cz);
    int compared = 0, hits = 0;
    const Vec3 dirs[6] = { { 0, 0, -1 }, { 0, 0, 1 }, { 0, -1, 0 }, { 0, 1, 0 }, { -1, 0, 0 }, { 1, 0, 0 } };
    for (const Vec3 & d : dirs)
      for (int i = 0; i < 12; i++)
        for (int j = 0; j < 12; j++) {
          // a grid of rays across the box, off the cells' edges
          const float u = (i + 0.37f) / 12.0f, w = (j + 0.61f) / 12.0f;
          Vec3 o{ u * cx, w * cy, w * cz };
          if (d.z != 0) o = { u * cx, w * cy, d.z < 0 ? cz + 5 : -5 };
          if (d.y != 0) o = { u * cx, d.y < 0 ? cy + 5 : -5, w * cz };
          if (d.x != 0) o = { d.x < 0 ? cx + 5 : -5, u * cy, w * cz };
          const PickHit a = pick(fast, o, d), b = pick(slow, o, d);
          compared++;
          CHECK(a.hit == b.hit);
          if (a.hit && b.hit) {
            hits++;
            CHECK(std::abs(a.t - b.t) < 1e-3f);
            CHECK(a.voxel == b.voxel);
            CHECK(a.face == b.face);
          }
        }
    CHECK(hits > compared / 4);
  }
}

TEST_CASE("picking works through the camera on an example of every grid", "[ui][scenemesh]") {
  // one example per grid type from examples/; a ray through the centre of the
  // view of a framed, non-empty shape always meets it
  const char * files[] = {
    "examples/PelikanBurr.xmpuzzle",            // bricks
    "examples/Bermuda.xmpuzzle",                // triangular prisms
    "examples/BallRoom.xmpuzzle",               // spheres
    "examples/12PieceSeparation.xmpuzzle",      // rhombic tetrahedra
    "examples/FourPieceTetrahedron.xmpuzzle",   // tetrahedra-octahedra
  };
  for (const char * f : files) {
    auto puz = loadPuzzle(f);
    INFO(f);
    REQUIRE(puz);
    const puzzle_c & p = *puz;
    for (unsigned s = 0; s < p.getNumberOfShapes(); s++) {
      const voxel_c * v = p.getShape(s);
      if (v->countState(voxel_c::VX_FILLED) + v->countState(voxel_c::VX_VARIABLE) == 0)
        continue;
      auto pm = buildPickMesh(*v);
      ShapeMesh m = buildShapeMesh(*v, blue());
      REQUIRE_FALSE(m.empty());
      // aim at a triangle's centroid from outside, along its normal
      const auto & t = pm.front();
      Vec3 c = (t.a + t.b + t.c) * (1.0f / 3.0f);
      Vec3 n = normalize(cross(t.b - t.a, t.c - t.a));
      PickHit h = pick(pm, c + n * 50.0f, -n);
      CHECK(h.hit);
      break;
    }
  }
}

TEST_CASE("the layer slab is one layer thick and spans the grid", "[ui][scenemesh]") {
  // T-C06-9 (geometry): a 4x3x5 shape, XY layer 2 spans 4x3 and z in [1, 2]
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 4, 3, 5);
  Box s = layerSlab(*v, Plane::XY, 1);
  CHECK_THAT(s.min.x, WithinAbs(0, 1e-6));
  CHECK_THAT(s.max.x, WithinAbs(4, 1e-6));
  CHECK_THAT(s.max.y, WithinAbs(3, 1e-6));
  CHECK_THAT(s.min.z, WithinAbs(1, 1e-6));
  CHECK_THAT(s.max.z, WithinAbs(2, 1e-6));

  Box x = layerSlab(*v, Plane::YZ, 3);
  CHECK_THAT(x.min.x, WithinAbs(3, 1e-6));
  CHECK_THAT(x.max.x, WithinAbs(4, 1e-6));
  CHECK_THAT(x.max.z, WithinAbs(5, 1e-6));

  // C08 / T-C08-1: layer counts per plane
  CHECK(layerCount(*v, Plane::XY) == 5);
  CHECK(layerCount(*v, Plane::XZ) == 3);
  CHECK(layerCount(*v, Plane::YZ) == 4);
}

TEST_CASE("the layer slab holds every voxel of its layer as drawn, of every voxel type", "[ui][scenemesh]") {
  // the spheres of one layer reach into the next (centres sqrt(0.5) apart,
  // radius 0.5): the slab is as thick as they are, not as the layer step
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    gridType_c gt(t);
    auto v = bttest::makeVoxel(gt, 6, 6, 6);
    for (int layer = 0; layer < 6; layer++) {
      INFO(bttest::gridName(t) << ", layer " << layer);
      auto only = bttest::makeVoxel(gt, 6, 6, 6);
      for (int x = 0; x < 6; x++)
        for (int y = 0; y < 6; y++)
          if (only->validCoordinate(x, y, layer))
            only->setState(unsigned(x), unsigned(y), unsigned(layer), voxel_c::VX_FILLED);
      MeshOptions o;
      o.style = VoxelStyle::Flat;
      const ShapeMesh m = buildShapeMesh(*only, o);
      if (m.opaque.empty())
        continue;
      float lo = 1e30f, hi = -1e30f;
      for (const MeshVertex & mv : m.opaque) {
        lo = std::min(lo, mv.pos[2]);
        hi = std::max(hi, mv.pos[2]);
      }
      const Box s = layerSlab(*v, Plane::XY, layer);
      CHECK(s.min.z <= lo + 1e-3f);
      CHECK(s.max.z >= hi - 1e-3f);
      // and no thicker than they are
      CHECK(s.min.z >= lo - 0.02f);
      CHECK(s.max.z <= hi + 0.02f);
    }
  }
}

TEST_CASE("box overlays have 12 edges and 36 face vertices; axes reach past the grid", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 4, 3, 5);
  std::vector<LineSeg> lines;
  addBoxEdges(lines, gridBounds(*v), {}, 1, 4, 4);
  CHECK(lines.size() == 12);
  CHECK(lines.front().dashDp == 4);

  std::vector<MeshVertex> faces;
  addBoxFaces(faces, gridBounds(*v), {});
  CHECK(faces.size() == 36);

  std::vector<LineSeg> axes;
  addAxes(axes, *v, {}, {}, {}, 2.5f);
  REQUIRE(axes.size() == 3);
  CHECK_THAT(axes[0].b.x, WithinAbs(4.7, 1e-5));
  CHECK_THAT(axes[2].b.z, WithinAbs(5.7, 1e-5));
}

TEST_CASE("a ghost is its cells' every face and edge, in its style, never dimmed", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 3, 3, 3);
  v->setAll(voxel_c::VX_FILLED);              // the shape's voxels hide no face of a ghost
  std::vector<MeshVertex> faces;
  std::vector<LineSeg> lines;
  const GhostStyle s{ Rgba8{ 10, 20, 30, 140 }, Rgba8{ 1, 2, 3, 255 }, 2.0f, 5.0f, 4.0f };
  addGhost(faces, lines, *v, { { 1, 1, 1 } }, s);
  CHECK(faces.size() == 36);                  // 6 faces, 2 triangles each
  REQUIRE(lines.size() == 12);
  for (const MeshVertex & m : faces) {
    CHECK(m.color == s.fill);
    CHECK(m.cell[0] < -1000);
    CHECK(m.pos[0] >= 1.0f - 1e-5f);
    CHECK(m.pos[0] <= 2.0f + 1e-5f);
  }
  for (const LineSeg & l : lines) {
    CHECK(l.color == s.outline);
    CHECK(l.widthDp == 2.0f);
    CHECK(l.dashDp == 5.0f);
  }
  // two neighbours: both cubes whole, their shared edges once
  faces.clear();
  lines.clear();
  addGhost(faces, lines, *v, { { 0, 0, 0 }, { 1, 0, 0 } }, s);
  CHECK(faces.size() == 72);
  CHECK(lines.size() == 20);
  // every voxel type has a ghost; none for no cells, nor for a coordinate
  // that is no cell of the type
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c g(t);
    auto w = bttest::makeVoxel(g, 3, 3, 3);
    std::array<int, 3> cell{ -1, -1, -1 }, notCell{ -1, -1, -1 };
    for (int i = 0; i < 27; i++)
      (w->validCoordinate(i % 3, i / 3 % 3, i / 9) ? cell : notCell) = std::array<int, 3>{ i % 3, i / 3 % 3, i / 9 };
    faces.clear();
    lines.clear();
    addGhost(faces, lines, *w, { cell }, s);
    CHECK(faces.size() >= 12);
    const size_t n = faces.size();
    addGhost(faces, lines, *w, {}, s);
    addGhost(faces, lines, *w, { notCell, { 7, 0, 0 } }, s);
    CHECK(faces.size() == n);
  }
}

TEST_CASE("a transform's preview: the result centred on the shape, and legacy's hint", "[ui][scenemesh]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 4, 2, 2);
  auto r = bttest::makeVoxel(gt, 2, 4, 2);    // as a turn about Z leaves it
  r->setState(0, 0, 0, voxel_c::VX_FILLED);
  r->setState(1, 3, 1, voxel_c::VX_VARIABLE);
  std::vector<MeshVertex> faces;
  std::vector<LineSeg> lines;
  const GhostStyle s{ Rgba8{ 10, 20, 30, 128 }, Rgba8{ 1, 2, 3, 255 } };
  addResultGhost(faces, lines, *v, r.get(), s);
  CHECK(faces.size() == 72);                  // both voxels, fixed and variable
  // the result's box (2 x 4 x 2) centred on the shape's (4 x 2 x 2): x from 1, y from -1
  float lo[3] = { 1e9f, 1e9f, 1e9f };
  for (const MeshVertex & m : faces)
    for (int k = 0; k < 3; k++)
      lo[k] = std::min(lo[k], m.pos[k]);
  CHECK_THAT(lo[0], WithinAbs(1.0, 1e-4));
  CHECK_THAT(lo[1], WithinAbs(-1.0, 1e-4));
  CHECK_THAT(lo[2], WithinAbs(0.0, 1e-4));
  faces.clear();
  addResultGhost(faces, lines, *v, nullptr, s);   // blocked: no ghost
  CHECK(faces.empty());

  // legacy's radius: min(0.4 * the box's half diagonal + 0.5, 2)
  CHECK_THAT(transformHintRadius(*v), WithinAbs(0.4 * std::sqrt(24.0) / 2 + 0.5, 1e-4));
  CHECK(transformHintRadius(*bttest::makeVoxel(gt, 20, 20, 20)) == 2.0f);

  const Vec3 c{ 2, 1, 1 };
  const float rad = 1.5f;
  const Rgba8 col{ 255, 0, 0, 255 };
  auto within = [&](const std::vector<LineSeg> & ls) {
    for (const LineSeg & l : ls)
      for (Vec3 p : { l.a, l.b })
        if (length(p - c) > rad + 1e-4f)
          return false;
    return true;
  };
  // a rotation: an arc of 32 strokes about the axis, in its plane, and a head of 2
  std::vector<LineSeg> h;
  addTransformHint(h, c, rad, TransformHint::Rotate, { 0, 0, 1 }, 90, col, 3);
  REQUIRE(h.size() == 34);
  for (int i = 0; i < 32; i++) {
    CHECK_THAT(h[size_t(i)].a.z, WithinAbs(1.0, 1e-5));
    CHECK_THAT(length(h[size_t(i)].a - c), WithinAbs(rad, 1e-4));
  }
  CHECK(h[0].color == col);
  CHECK(h[0].widthDp == 3.0f);
  // a mirror: the shaft along the normal and a head at each end; a nudge one head
  h.clear();
  addTransformHint(h, c, rad, TransformHint::Mirror, { 2, 0, 0 }, 0, col, 3);
  REQUIRE(h.size() == 5);
  CHECK_THAT(h[0].a.x, WithinAbs(c.x - rad, 1e-5));
  CHECK_THAT(h[0].b.x, WithinAbs(c.x + rad, 1e-5));
  CHECK(within(h));
  h.clear();
  addTransformHint(h, c, rad, TransformHint::Nudge, { 0, 1, 0 }, 0, col, 3);
  CHECK(h.size() == 3);
  h.clear();
  addTransformHint(h, c, rad, TransformHint::Nudge, { 0, 0, 0 }, 0, col, 3);   // no direction: nothing
  CHECK(h.empty());
}

TEST_CASE("the slab holds its layer in every plane the voxel type has", "[ui][scenemesh]") {
  // C06 / C08: XZ and YZ for all types but the prism (2026-10-28) -- the
  // slab along Y or X holds that layer's cells as drawn, as the XY one does
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    gridType_c gt(t);
    const unsigned n = t == gridType_c::GT_RHOMBIC ? 15 : t == gridType_c::GT_TETRA_OCTA ? 12 : 5;
    auto v = bttest::makeVoxel(gt, n, n, n);
    for (const Plane plane : { Plane::XY, Plane::XZ, Plane::YZ }) {
      if (!planeAvailable(t, plane))
        continue;
      const int axis = layerAxis(plane);
      int seen = 0;
      for (int layer = 0; layer < layerCount(*v, plane); layer++) {
        INFO(bttest::gridName(t) << ", plane " << int(plane) << ", layer " << layer);
        const auto only = layerCells(*v, plane, layer);
        MeshOptions o;
        o.style = VoxelStyle::Flat;
        const ShapeMesh m = buildShapeMesh(*only, o);
        if (m.opaque.empty())
          continue;
        seen++;
        float lo = 1e30f, hi = -1e30f;
        for (const MeshVertex & mv : m.opaque) {
          lo = std::min(lo, mv.pos[axis]);
          hi = std::max(hi, mv.pos[axis]);
        }
        const Box s = layerSlab(*v, plane, layer);
        CHECK(s.min[axis] <= lo + 1e-3f);
        CHECK(s.max[axis] >= hi - 1e-3f);
        // across the layer it spans the grid
        const Box g = gridBounds(*v);
        for (int k = 0; k < 3; k++)
          if (k != axis) {
            CHECK(s.min[k] <= g.min[k] + 1e-3f);
            CHECK(s.max[k] >= g.max[k] - 1e-3f);
          }
      }
      INFO(bttest::gridName(t) << ", plane " << int(plane));
      CHECK(seen >= 2);
    }
  }
}

TEST_CASE("flat style: a variable voxel's edges are dashed lines, each edge once", "[ui][scenemesh]") {
  // the outline dashes run along an edge as one line, the same seen from
  // both faces that meet there, not restarting in every triangle
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 3, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_VARIABLE);
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  v->setState(2, 0, 0, voxel_c::VX_FILLED);
  MeshOptions o = blue();
  o.style = VoxelStyle::Flat;
  ShapeMesh m = buildShapeMesh(*v, o);
  // two unit cubes side by side, one body: 8 edges along X, 4 across at
  // each of x = 0, 1 and 2 -- the boundary between the two voxels is
  // outlined as every voxel face is
  REQUIRE(m.edges.size() == 20);
  int across = 0;
  for (const LineSeg & e : m.edges)
    across += std::abs(e.a.x - 1.0f) < 1e-4f && std::abs(e.b.x - 1.0f) < 1e-4f ? 1 : 0;
  CHECK(across == 4);
  std::set<std::array<float, 6>> seen;
  for (const LineSeg & e : m.edges) {
    CHECK(e.dashDp > 0);
    CHECK(e.gapDp > 0);
    CHECK(e.color.a < 255);
    CHECK(std::abs(length(e.b - e.a) - 1.0f) < 1e-4f);
    std::array<float, 6> k{ e.a.x, e.a.y, e.a.z, e.b.x, e.b.y, e.b.z };
    std::array<float, 6> r{ e.b.x, e.b.y, e.b.z, e.a.x, e.a.y, e.a.z };
    CHECK(seen.count(r) == 0);
    CHECK(seen.insert(k).second);
  }
  // their faces carry no outline of their own; the fixed voxel's still do
  for (const auto & vert : m.translucent)
    for (int i = 0; i < 3; i++)
      CHECK(vert.edge[i] > 0.5f);
  bool fixedOutlined = false;
  for (const auto & vert : m.opaque)
    fixedOutlined |= vert.edge[0] < 1.5f;     // the side opposite corner 0 is a polygon side
  CHECK(fixedOutlined);

  // no variable voxel, no lines; the other styles draw none either
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  CHECK(buildShapeMesh(*v, o).edges.empty());
  v->setState(0, 0, 0, voxel_c::VX_VARIABLE);
  o.style = VoxelStyle::Legacy;
  CHECK(buildShapeMesh(*v, o).edges.empty());
}

TEST_CASE("classic style: voxel colour paints a coloured voxel in the palette's colour", "[ui][scenemesh]") {
  // legacy drawShape(): the colour constraint's colour, not the shade checker
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  v->setColor(1, 0, 0, 1);
  MeshOptions o = blue();
  o.style = VoxelStyle::Legacy;
  o.colors = ColorMode::Voxel;
  o.palette = { { 1, 0, 0 } };
  ShapeMesh m = buildShapeMesh(*v, o);
  bool red = false, other = false;
  for (const auto & vert : m.opaque) {
    if (vert.cell[0] == 1.0f && vert.color.r == 255 && vert.color.g == 0 && vert.color.b == 0)
      red = true;
    if (vert.cell[0] == 0.0f && !(vert.color.r == 255 && vert.color.g == 0))
      other = true;
  }
  CHECK(red);
  CHECK(other);       // the uncoloured voxel keeps the piece's shades
}

TEST_CASE("a layer past the last cells is one layer step thick", "[ui][scenemesh]") {
  // the slab of a layer with no cell of the grid in it: its step, mapped
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 4, 3, 5);
  const Box s = layerSlab(*v, Plane::XY, 5);
  CHECK_THAT(s.min.z, WithinAbs(5, 1e-6));
  CHECK_THAT(s.max.z, WithinAbs(6, 1e-6));
  CHECK_THAT(s.max.x, WithinAbs(4, 1e-6));
}

TEST_CASE("a described grid's faces carry the layer of their voxel, for Dim other layers", "[ui][scenemesh]") {
  for (gridType_c::gridType t : { gridType_c::GT_TRIANGULAR_PRISM, gridType_c::GT_HEXAGONAL_PRISM,
                                  gridType_c::GT_CAIRO_PRISM, gridType_c::GT_RHOMBIC_TETRAHEDRA,
                                  gridType_c::GT_OCTAHEDRAL_TETRAHEDRA }) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    const int n = 6;
    const int layers = layerCount(*bttest::makeVoxel(gt, n, n, n), Plane::XY);
    REQUIRE(layers > 1);
    for (VoxelStyle style : { VoxelStyle::Flat, VoxelStyle::Legacy, VoxelStyle::Stl })
      for (int l = 0; l < layers; l++) {
        auto v = bttest::makeVoxel(gt, n, n, n);
        for (const GridCell & c : gridLayout(*v, Plane::XY, l).cells)
          v->setState(unsigned(c.voxel.x), unsigned(c.voxel.y), unsigned(c.voxel.z), voxel_c::VX_FILLED);
        MeshOptions opt;
        opt.style = style;
        const ShapeMesh m = buildShapeMesh(*v, opt);
        REQUIRE(!m.opaque.empty());
        for (const MeshVertex & vert : m.opaque)
          if (vert.cell[0] >= 0)
            REQUIRE(int(vert.cell[2]) == l);
      }
  }
}

TEST_CASE("scenemesh: round cells are outlined cell by cell", "[ui][scenemesh][cylinder]") {
  cylinderGrid_t g;
  g.sectors = 6;
  g.radii = { 1, 2, 3 };
  const gridType_c gt(g);
  std::unique_ptr<voxel_c> v(gt.getVoxel(1, 1, 1, voxel_c::VX_EMPTY));
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_VARIABLE);

  btui::MeshOptions opt;
  opt.style = btui::VoxelStyle::Flat;
  opt.variableAlpha = 0.5f;
  const btui::ShapeMesh m = btui::buildShapeMesh(*v, opt);

  // the fixed cell is closed: each of its faces is there, also towards the variable one
  const auto inCell = [](const btui::MeshVertex & p, float sector) { return p.cell[0] == sector && p.cell[1] == 0 && p.cell[2] == 0; };
  REQUIRE_FALSE(m.opaque.empty());
  REQUIRE_FALSE(m.translucent.empty());
  CHECK(std::all_of(m.opaque.begin(), m.opaque.end(), [&](const auto & p) { return inCell(p, 0); }));
  CHECK(std::all_of(m.translucent.begin(), m.translucent.end(), [&](const auto & p) { return inCell(p, 1); }));

  // on the border between the two, at 60 degrees, only the fixed cell has a face
  const auto onBorder = [](const std::vector<btui::MeshVertex> & t) {
    int n = 0;
    for (size_t i = 0; i + 2 < t.size(); i += 3) {
      bool all = true;
      for (size_t k = i; k < i + 3; k++)
        all = all && std::fabs(std::atan2(t[k].pos[1] - 3, t[k].pos[0] - 3) - 1.0471976f) < 1e-3f;
      n += all;
    }
    return n;
  };
  CHECK(onBorder(m.opaque) == 2);
  CHECK(onBorder(m.translucent) == 0);

  // the variable cell's dashed lines: 4 arcs of 12 pieces, 4 upright edges and 4 from ring to ring
  CHECK(m.edges.size() == 4 * 12 + 4 + 4);

  const auto hit = btui::pick(btui::buildPickMesh(*v), { 4.3f, 3.75f, 5 }, { 0, 0, -1 });
  REQUIRE(hit.hit);
  CHECK(hit.voxel == std::uint32_t(v->getIndex(0, 0, 0)));
  CHECK(hit.face == 5);
}

TEST_CASE("the slab of a cylinder's layer is round, and holds the layer", "[ui][scenemesh][cylinder]") {
  cylinderGrid_t g;
  g.sectors = 6;
  g.radii = { 1, 2, 3 };
  const gridType_c gt(g);
  std::unique_ptr<voxel_c> v(gt.getVoxel(0, 0, 4, voxel_c::VX_EMPTY));
  for (const Plane plane : { Plane::XY, Plane::XZ })
    for (int layer = 0; layer < layerCount(*v, plane); layer++) {
      INFO("plane " << int(plane) << ", layer " << layer);
      const auto tube = layerTube(*v, plane, layer);
      REQUIRE(tube);
      // the same radii and heights as the cells of the layer have
      MeshOptions o;
      o.style = VoxelStyle::Flat;
      float lo[2] = { 1e9f, 1e9f }, hi[2] = { 0, 0 };
      for (const MeshVertex & m : buildShapeMesh(*layerCells(*v, plane, layer), o).opaque) {
        const float at[2] = { std::hypot(m.pos[0] - tube->centre.x, m.pos[1] - tube->centre.y), m.pos[2] };
        for (int k = 0; k < 2; k++) {
          lo[k] = std::min(lo[k], at[k]);
          hi[k] = std::max(hi[k], at[k]);
        }
      }
      CHECK_THAT(tube->inner, WithinAbs(lo[0], 1e-4));
      CHECK_THAT(tube->outer, WithinAbs(hi[0], 1e-4));
      CHECK_THAT(tube->z0, WithinAbs(lo[1], 1e-4));
      CHECK_THAT(tube->z1, WithinAbs(hi[1], 1e-4));

      std::vector<MeshVertex> faces;
      std::vector<LineSeg> lines;
      addTube(faces, lines, *tube, { 1, 2, 3, 4 }, { 5, 6, 7, 8 }, 2);
      CHECK(lines.size() == 4 * 72);
      for (size_t i = 0; i + 2 < faces.size(); i += 3) {
        auto p = [&](size_t k) { return Vec3{ faces[k].pos[0], faces[k].pos[1], faces[k].pos[2] }; };
        const Vec3 n{ faces[i].normal[0], faces[i].normal[1], faces[i].normal[2] };
        CHECK(dot(cross(p(i + 1) - p(i), p(i + 2) - p(i)), n) > 0);
      }
    }
  CHECK_FALSE(layerTube(*v, Plane::XY, 4));
  CHECK_FALSE(layerTube(*v, Plane::YZ, 0));
  gridType_c cubes(gridType_c::GT_BRICKS);
  CHECK_FALSE(layerTube(*bttest::makeVoxel(cubes, 2, 2, 2), Plane::XY, 0));

  // a ghost follows the arcs too
  std::vector<MeshVertex> faces;
  std::vector<LineSeg> lines;
  addGhost(faces, lines, *v, { { 0, 1, 0 } }, {});
  REQUIRE_FALSE(faces.empty());
  CHECK(std::any_of(faces.begin(), faces.end(), [](const MeshVertex & m) {
    const double w = std::atan2(m.pos[1] - 3, m.pos[0] - 3);
    return std::hypot(m.pos[0] - 3, m.pos[1] - 3) > 2.99 && w > 0.3 && w < 0.7;
  }));
}

namespace {
/* one piece turning by 90 degrees about z through (1, 1, 0), then lifted by 2;
 * the other only shifted */
struct oneTurn_c : public piecePositions_c {
  float getX(unsigned int) override { return 0; }
  float getY(unsigned int) override { return 0; }
  float getZ(unsigned int) override { return 0; }
  float getA(unsigned int) override { return 1; }
  bool moving(unsigned int) override { return true; }
  bool fadingOut(unsigned int) override { return false; }
  bool getTurn(unsigned int piece, turn_t * t) override {
    if (piece != 0) return false;
    *t = { 90, 2, { 1, 1, 0 }, { 0, 0, 2 } };
    return true;
  }
};
}

TEST_CASE("a piece's motion: shifted, then turned about its pivot, normals turned too", "[ui][scenemesh][cylinder]") {
  oneTurn_c pos;
  using Catch::Matchers::WithinAbs;

  const btui::PieceMotion turning({ 1, 0, 0 }, pos, 0);
  btui::MeshVertex v;
  v.pos[0] = 2; v.pos[1] = 1; v.pos[2] = 0;
  v.normal[0] = 1; v.normal[1] = 0; v.normal[2] = 0;
  turning.apply(v);
  // (2,1,0) + (1,0,0) = (3,1,0); about (1,1,0) by 90 degrees: (1,3,0); lifted: (1,3,2)
  CHECK_THAT(v.pos[0], WithinAbs(1, 1e-5));
  CHECK_THAT(v.pos[1], WithinAbs(3, 1e-5));
  CHECK_THAT(v.pos[2], WithinAbs(2, 1e-5));
  CHECK_THAT(v.normal[0], WithinAbs(0, 1e-5));
  CHECK_THAT(v.normal[1], WithinAbs(1, 1e-5));
  CHECK_THAT(v.normal[2], WithinAbs(0, 1e-5));

  const btui::PieceMotion shifting({ 1, 0, 0 }, pos, 1);
  btui::MeshVertex w = v;
  shifting.apply(w);
  CHECK_THAT(w.pos[0], WithinAbs(2, 1e-5));
  CHECK_THAT(w.normal[1], WithinAbs(1, 1e-5));

  btui::LineSeg e;
  e.a = { 3, 1, 0 };
  e.b = { 1, 1, 0 };
  btui::PieceMotion({}, pos, 0).apply(e);
  CHECK_THAT(e.a.y, WithinAbs(3, 1e-5));       // turned
  CHECK_THAT(e.b.x, WithinAbs(1, 1e-5));       // the pivot stays
  CHECK_THAT(e.b.z, WithinAbs(2, 1e-5));
}
