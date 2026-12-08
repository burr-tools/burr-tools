/* Tests for btui's shape operations: the inspector's Transform (C04), Fit &
 * scale (C03) and Repair & surface (C05), per voxel type (C14), against
 * the spec's acceptance criteria and legacy's commands.
 */
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "../src/uicore/shapeops.h"
#include "../src/uicore/voxeledit.h"

#include "../src/lib/puzzle.h"
#include "../src/lib/voxel.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <string>

using namespace btui;

namespace {

  /* a puzzle of the type with one shape of the size */
  std::unique_ptr<puzzle_c> puzzleWith(gridType_c::gridType t, unsigned x, unsigned y, unsigned z) {
    auto p = std::make_unique<puzzle_c>(new gridType_c(t));
    p->addShape(x, y, z);
    return p;
  }

  int count(const voxel_c & v) {
    return int(v.countState(voxel_c::VX_FILLED) + v.countState(voxel_c::VX_VARIABLE));
  }

  const TransformButton & button(gridType_c::gridType t, std::string_view id) {
    for (const TransformButton & b : opsDescriptor(t).buttons)
      if (b.id == id)
        return b;
    FAIL("no button " << id);
    return opsDescriptor(t).buttons.front();
  }

  // an asymmetric piece: an L with a tail, so no rotation maps it onto itself
  void fillL(voxel_c & v) {
    v.setState(0, 0, 0, voxel_c::VX_FILLED);
    v.setState(1, 0, 0, voxel_c::VX_FILLED);
    v.setState(2, 0, 0, voxel_c::VX_VARIABLE);
    v.setState(0, 1, 0, voxel_c::VX_FILLED);
    v.setState(0, 1, 1, voxel_c::VX_FILLED);
    v.setColor(1, 0, 0, 2);
  }
}

TEST_CASE("each voxel type offers its legacy Transform buttons", "[ui][shapeops]") {
  // AC-C04-01, AC-C14-03: Brick 15; Spheres 3 flip + 6 rotate + 12 nudge;
  // Triangular Prism 3 flip + 4 rotate + 8 nudge; every task the type's own
  auto tally = [](gridType_c::gridType t) {
    std::map<OpKind, int> n;
    std::set<std::string_view> ids;
    std::set<int> tasks;
    for (const TransformButton & b : opsDescriptor(t).buttons) {
      n[b.kind]++;
      CHECK(ids.insert(b.id).second);
      CHECK(tasks.insert(b.task).second);
      CHECK_FALSE(b.tooltip.empty());
    }
    return n;
  };
  for (gridType_c::gridType t : { gridType_c::GT_BRICKS, gridType_c::GT_RHOMBIC, gridType_c::GT_TETRA_OCTA }) {
    auto n = tally(t);
    CHECK(n[OpKind::Flip] == 3);
    CHECK(n[OpKind::Rotate] == 6);
    CHECK(n[OpKind::Nudge] == 6);
    CHECK_FALSE(opsDescriptor(t).pads);
  }
  auto s = tally(gridType_c::GT_SPHERES);
  CHECK(s[OpKind::Flip] == 3);
  CHECK(s[OpKind::Rotate] == 6);
  CHECK(s[OpKind::Nudge] == 12);
  auto pr = tally(gridType_c::GT_TRIANGULAR_PRISM);
  CHECK(pr[OpKind::Flip] == 3);
  CHECK(pr[OpKind::Rotate] == 6);
  CHECK(pr[OpKind::Nudge] == 6);
  CHECK(opsDescriptor(gridType_c::GT_SPHERES).pads);
  CHECK_FALSE(opsDescriptor(gridType_c::GT_TRIANGULAR_PRISM).pads);
  // AC-C14-04 and the library: spheres, hex and cairo do not scale; only bricks minimize
  CHECK_FALSE(opsDescriptor(gridType_c::GT_SPHERES).scale);
  CHECK(opsDescriptor(gridType_c::GT_TRIANGULAR_PRISM).scale);
  CHECK_FALSE(opsDescriptor(gridType_c::GT_HEXAGONAL_PRISM).scale);
  CHECK_FALSE(opsDescriptor(gridType_c::GT_CAIRO_PRISM).scale);
  CHECK(opsDescriptor(gridType_c::GT_RHOMBIC_TETRAHEDRA).scale);
  CHECK(opsDescriptor(gridType_c::GT_OCTAHEDRAL_TETRAHEDRA).scale);
  CHECK(opsDescriptor(gridType_c::GT_BRICKS).minimize);
  CHECK_FALSE(opsDescriptor(gridType_c::GT_RHOMBIC).minimize);
}

TEST_CASE("flips and rotations undo themselves; rotations swap the grid's sides", "[ui][shapeops]") {
  // AC-C04-02, AC-C04-04
  gridType_c gt(gridType_c::GT_BRICKS);
  auto v = bttest::makeVoxel(gt, 4, 3, 5);
  fillL(*v);
  auto same = [&](const voxel_c & a) { return a.identicalInBB(v.get(), true) && count(a) == count(*v); };
  for (std::string_view flip : { "flip.x", "flip.y", "flip.z" }) {
    auto c = bttest::makeVoxel(gt, 4, 3, 5);
    fillL(*c);
    applyTask(*c, button(gridType_c::GT_BRICKS, flip).task);
    CHECK_FALSE(same(*c));
    applyTask(*c, button(gridType_c::GT_BRICKS, flip).task);
    CHECK(same(*c));
  }
  for (char a : { 'x', 'y', 'z' }) {
    const std::string pos = std::string("rotate.") + a + ".pos", neg = std::string("rotate.") + a + ".neg";
    auto c = bttest::makeVoxel(gt, 4, 3, 5);
    fillL(*c);
    applyTask(*c, button(gridType_c::GT_BRICKS, pos).task);
    applyTask(*c, button(gridType_c::GT_BRICKS, neg).task);
    CHECK(same(*c));
    for (int i = 0; i < 4; i++)
      applyTask(*c, button(gridType_c::GT_BRICKS, pos).task);
    CHECK(same(*c));
  }
  // about Y, X and Z swap; about X, Y and Z; about Z, X and Y
  auto dims = [&](std::string_view id) {
    auto c = bttest::makeVoxel(gt, 4, 3, 5);
    fillL(*c);
    applyTask(*c, button(gridType_c::GT_BRICKS, id).task);
    return std::array<unsigned, 3>{ c->getX(), c->getY(), c->getZ() };
  };
  CHECK(dims("rotate.y.pos") == std::array<unsigned, 3>{ 5, 3, 4 });
  CHECK(dims("rotate.x.pos") == std::array<unsigned, 3>{ 4, 5, 3 });
  CHECK(dims("rotate.z.pos") == std::array<unsigned, 3>{ 3, 4, 5 });
}

TEST_CASE("a nudge to the edge goes, one more is blocked and changes nothing", "[ui][shapeops]") {
  // AC-C04-03 (OQ-7: the spec blocks; legacy dropped the voxels)
  auto p = puzzleWith(gridType_c::GT_BRICKS, 4, 3, 3);
  p->getShape(0)->setState(1, 1, 1, voxel_c::VX_FILLED);
  const int right = button(gridType_c::GT_BRICKS, "nudge.x.pos").task;
  for (int i = 0; i < 2; i++) {
    REQUIRE(checkTask(*p, { 0 }, right).allowed);
    CHECK(runTask(*p, { 0 }, right).changed);
  }
  CHECK(p->getShape(0)->getState(3, 1, 1) == voxel_c::VX_FILLED);
  const OpCheck c = checkTask(*p, { 0 }, right);
  CHECK_FALSE(c.allowed);
  CHECK(c.reason == "Blocked: the piece would leave the grid");
  // an empty shape: allowed, nothing happens (C04)
  auto e = puzzleWith(gridType_c::GT_BRICKS, 2, 2, 2);
  CHECK(checkTask(*e, { 0 }, right).allowed);
  CHECK_FALSE(runTask(*e, { 0 }, right).changed);
}

TEST_CASE("prune, centre and to origin place the piece as legacy does", "[ui][shapeops]") {
  // AC-C03-02
  auto p = puzzleWith(gridType_c::GT_BRICKS, 7, 6, 5);
  voxel_c & v = *p->getShape(0);
  v.setState(4, 3, 2, voxel_c::VX_FILLED);
  v.setState(5, 3, 2, voxel_c::VX_FILLED);
  // to origin: the box's corner at 0, 0, 0; the grid as it was
  runTask(*p, { 0 }, task::Origin);
  CHECK(p->getShape(0)->boundX1() == 0);
  CHECK(p->getShape(0)->boundY1() == 0);
  CHECK(p->getShape(0)->boundZ1() == 0);
  CHECK(p->getShape(0)->getX() == 7);
  // centre: an even margin either side (the grid grows a cell where it is odd: legacy)
  runTask(*p, { 0 }, task::Center);
  const voxel_c & c = *p->getShape(0);
  CHECK(c.boundX1() == c.getX() - 1 - c.boundX2());
  CHECK(c.boundY1() == c.getY() - 1 - c.boundY2());
  CHECK(c.boundZ1() == c.getZ() - 1 - c.boundZ2());
  // prune: the grid is the piece's box
  runTask(*p, { 0 }, task::Prune);
  CHECK(p->getShape(0)->getX() == 2);
  CHECK(p->getShape(0)->getY() == 1);
  CHECK(p->getShape(0)->getZ() == 1);
  CHECK(count(*p->getShape(0)) == 2);
  // an empty shape: nothing to fit -- a 1x1x1 one too, whose bounding box does not say so
  for (unsigned n : { 3u, 1u }) {
    auto e = puzzleWith(gridType_c::GT_BRICKS, n, n, n);
    for (int t : { task::Prune, task::Center, task::Origin }) {
      const OpCheck ce = checkTask(*e, { 0 }, t);
      CHECK_FALSE(ce.allowed);
      CHECK(ce.reason == "The shape is empty");
    }
  }
}

TEST_CASE("x2 and x3 then Minimize give the shape back; Minimize says when it cannot", "[ui][shapeops]") {
  // AC-C03-03, -04, -05
  for (int scale : { task::Scale2, task::Scale3 }) {
    const int n = scale == task::Scale2 ? 2 : 3;
    auto p = puzzleWith(gridType_c::GT_BRICKS, 3, 2, 2);
    fillL(*p->getShape(0));
    const int before = count(*p->getShape(0));
    auto orig = std::unique_ptr<voxel_c>(p->getGridType()->getVoxel(*p->getShape(0)));
    REQUIRE(checkTask(*p, { 0 }, scale).allowed);
    runTask(*p, { 0 }, scale);
    CHECK(count(*p->getShape(0)) == before * n * n * n);
    CHECK(p->getShape(0)->getX() == 3u * unsigned(n));
    CHECK(minimizeFactor(*p, { 0 }) == n);
    REQUIRE(checkTask(*p, { 0 }, task::Minimize).allowed);
    const OpResult r = runTask(*p, { 0 }, task::Minimize);
    CHECK(r.message == "Resolution reduced ÷" + std::to_string(n));
    CHECK(p->getShape(0)->getX() == 3);
    CHECK(p->getShape(0)->identicalInBB(orig.get(), true));
  }
  // nothing to divide: disabled, and why
  auto p = puzzleWith(gridType_c::GT_BRICKS, 3, 2, 2);
  fillL(*p->getShape(0));
  const OpCheck m = checkTask(*p, { 0 }, task::Minimize);
  CHECK_FALSE(m.allowed);
  CHECK(m.reason == "Already at minimum resolution");
  // a factor two shapes share: x2 and x4 minimize together by 2 (Apply to all)
  p->addShape(1, 1, 1);
  p->getShape(1)->setState(0, 0, 0, voxel_c::VX_FILLED);
  runTask(*p, { 0 }, task::Scale2);
  runTask(*p, { 0 }, task::Scale2);
  runTask(*p, { 1 }, task::Scale2);
  CHECK(minimizeFactor(*p, { 0 }) == 4);
  CHECK(minimizeFactor(*p, { 0, 1 }) == 2);
  // x2 and x3 stop at 60 along any axis, well before the steppers' 1000
  auto at20 = puzzleWith(gridType_c::GT_BRICKS, 2, 20, 1);
  CHECK(checkTask(*at20, { 0 }, task::Scale3).allowed);           // to 60: allowed
  auto at21 = puzzleWith(gridType_c::GT_BRICKS, 2, 1, 21);
  const OpCheck b = checkTask(*at21, { 0 }, task::Scale3);
  CHECK_FALSE(b.allowed);
  CHECK(b.reason == "Blocked: grid would exceed 60");
  CHECK(checkTask(*puzzleWith(gridType_c::GT_BRICKS, 30, 1, 1), { 0 }, task::Scale2).allowed);
  CHECK_FALSE(checkTask(*puzzleWith(gridType_c::GT_BRICKS, 31, 1, 1), { 0 }, task::Scale2).allowed);
  // described grids: a step is one voxel, most of them no cells
  CHECK(checkTask(*puzzleWith(gridType_c::GT_RHOMBIC_TETRAHEDRA, 48, 48, 48), { 0 }, task::Scale2).allowed);
  CHECK(checkTask(*puzzleWith(gridType_c::GT_OCTAHEDRAL_TETRAHEDRA, 51, 6, 6), { 0 }, task::Scale2).reason ==
        "Blocked: grid would exceed 100");
  // with Apply to all, one shape too big blocks them all
  auto two = puzzleWith(gridType_c::GT_BRICKS, 2, 2, 2);
  two->addShape(40, 1, 1);
  CHECK(checkTask(*two, { 0 }, task::Scale2).allowed);
  CHECK_FALSE(checkTask(*two, { 0, 1 }, task::Scale2).allowed);
  // counted in the steppers' steps: tetra-octa sizes in 3s, 20 steps x3 is 60
  auto to = puzzleWith(gridType_c::GT_TETRA_OCTA, 60, 3, 3);
  CHECK(checkTask(*to, { 0 }, task::Scale3).allowed);
  auto to2 = puzzleWith(gridType_c::GT_TETRA_OCTA, 63, 3, 3);
  CHECK_FALSE(checkTask(*to2, { 0 }, task::Scale3).allowed);
  // spheres do not scale; rhombic shapes do not minimize
  auto sp = puzzleWith(gridType_c::GT_SPHERES, 2, 2, 2);
  CHECK(checkTask(*sp, { 0 }, task::Scale2).reason == "Not available for this voxel type");
  auto rh = puzzleWith(gridType_c::GT_RHOMBIC, 5, 5, 5);
  CHECK(checkTask(*rh, { 0 }, task::Minimize).reason == "Not available for this voxel type");
}

TEST_CASE("Fill interior holes fills the cavity and says how much", "[ui][shapeops]") {
  // AC-C05-01: a hollow 5x5x5 shell
  auto p = puzzleWith(gridType_c::GT_BRICKS, 5, 5, 5);
  voxel_c & v = *p->getShape(0);
  for (unsigned x = 0; x < 5; x++)
    for (unsigned y = 0; y < 5; y++)
      for (unsigned z = 0; z < 5; z++)
        if (x == 0 || y == 0 || z == 0 || x == 4 || y == 4 || z == 4)
          v.setState(x, y, z, voxel_c::VX_FILLED);
  OpResult r = runTask(*p, { 0 }, task::FillHoles);
  CHECK(count(*p->getShape(0)) == 125);
  CHECK(r.message == "Filled 27 interior voxels");
  r = runTask(*p, { 0 }, task::FillHoles);
  CHECK_FALSE(r.changed);
  CHECK(r.message == "No interior holes found");
}

TEST_CASE("the surface sets: outer touches the outside, cavity walls are inner", "[ui][shapeops]") {
  // AC-C05-02: a solid 3x3x3 cube, 26 outer and 1 inner
  auto p = puzzleWith(gridType_c::GT_BRICKS, 3, 3, 3);
  p->getShape(0)->setAll(voxel_c::VX_FILLED);
  auto outer = outerVoxels(*p->getShape(0));
  CHECK(std::count(outer.begin(), outer.end(), true) == 26);
  OpResult r = runTask(*p, { 0 }, task::VariableInner);
  CHECK(r.message == "1 inner voxel updated");
  CHECK(p->getShape(0)->getState(1, 1, 1) == voxel_c::VX_VARIABLE);
  CHECK(p->getShape(0)->countState(voxel_c::VX_VARIABLE) == 1);
  // AC-C05-03: Clear colour > Outer leaves the inner colour
  for (unsigned i = 0; i < p->getShape(0)->getXYZ(); i++)
    p->getShape(0)->setColor(i, 3);
  r = runTask(*p, { 0 }, task::ClearOuter);
  CHECK(r.message == "26 outer voxels updated");
  CHECK(p->getShape(0)->getColor(1, 1, 1) == 3);
  CHECK(p->getShape(0)->getColor(0, 0, 0) == 0);
  // AC-C05-04: around an enclosed cavity the walls are inner
  auto q = puzzleWith(gridType_c::GT_BRICKS, 5, 5, 5);
  q->getShape(0)->setAll(voxel_c::VX_FILLED);
  q->getShape(0)->setState(2, 2, 2, voxel_c::VX_EMPTY);
  outer = outerVoxels(*q->getShape(0));
  CHECK_FALSE(outer[unsigned(q->getShape(0)->getIndex(2, 2, 1))]);
  CHECK(std::count(outer.begin(), outer.end(), true) == 98);
}

TEST_CASE("x2 then x3 minimizes by 6, back to the shape", "[ui][shapeops]") {
  // AC-C03-03 with both scales: the factor is every prime that divides the
  // blocks -- 2 and 3 -- and Minimize gives the original back
  auto p = puzzleWith(gridType_c::GT_BRICKS, 3, 3, 3);
  p->getShape(0)->setState(1, 1, 0, voxel_c::VX_FILLED);
  auto orig = std::unique_ptr<voxel_c>(p->getGridType()->getVoxel(*p->getShape(0)));
  runTask(*p, { 0 }, task::Scale2);
  runTask(*p, { 0 }, task::Scale3);
  CHECK(count(*p->getShape(0)) == 216);
  CHECK(minimizeFactor(*p, { 0 }) == 6);
  const OpResult r = runTask(*p, { 0 }, task::Minimize);
  CHECK(r.message == "Resolution reduced ÷6");
  CHECK(count(*p->getShape(0)) == 1);
  CHECK(p->getShape(0)->identicalInBB(orig.get(), true));

  // an empty shape has nothing to reduce, however its grid divides
  auto e = puzzleWith(gridType_c::GT_BRICKS, 6, 6, 6);
  const OpCheck ce = checkTask(*e, { 0 }, task::Minimize);
  CHECK_FALSE(ce.allowed);
  CHECK(ce.reason == "The shape is empty");
}

TEST_CASE("Minimize with Apply to all: the empty shapes take no part", "[ui][shapeops]") {
  // PR 181 review: an empty grid only divides while it is `prime` cells
  // wide, so an empty shape among the others used to cap the factor -- a
  // 1x1x1 one blocked Minimize, a fresh 6x6x6 one capped it at 4 (or 6)
  auto p = puzzleWith(gridType_c::GT_BRICKS, 3, 3, 3);
  p->getShape(0)->setState(1, 1, 0, voxel_c::VX_FILLED);
  runTask(*p, { 0 }, task::Scale2);
  runTask(*p, { 0 }, task::Scale2);
  runTask(*p, { 0 }, task::Scale3);                     // 36 wide, factor 12
  p->addShape(1, 1, 1);                                 // empty, 1 x 1 x 1
  p->addShape(6, 6, 6);                                 // empty, a fresh New shape
  const std::vector<unsigned int> all = { 0, 1, 2 };
  CHECK(minimizeFactor(*p, all) == 12);
  REQUIRE(checkTask(*p, all, task::Minimize).allowed);
  const OpResult r = runTask(*p, all, task::Minimize);
  CHECK(r.message == "Resolution reduced ÷12");
  CHECK(p->getShape(0)->getX() == 3);
  CHECK(count(*p->getShape(0)) == 1);
  // the empty ones as they were
  CHECK(p->getShape(1)->getX() == 1);
  CHECK(p->getShape(2)->getX() == 6);
  CHECK(p->getShape(2)->getZ() == 6);
  // empty shapes alone: still nothing to reduce
  CHECK(checkTask(*p, { 1, 2 }, task::Minimize).reason == "The shape is empty");
  CHECK(minimizeFactor(*p, { 1, 2 }) == 1);
}

TEST_CASE("the outside reaches round a piece smaller than its grid, and into an open pocket", "[ui][shapeops]") {
  // C05 Semantics: exterior space is every empty cell the outside reaches,
  // not only the grid's edge -- a piece inside a bigger grid, a tunnel to a cavity
  auto p = puzzleWith(gridType_c::GT_BRICKS, 5, 5, 5);
  voxel_c & v = *p->getShape(0);
  for (unsigned x = 1; x < 4; x++)
    for (unsigned y = 1; y < 4; y++)
      for (unsigned z = 1; z < 4; z++)
        v.setState(x, y, z, voxel_c::VX_VARIABLE);
  auto outer = outerVoxels(v);
  CHECK(std::count(outer.begin(), outer.end(), true) == 26);
  CHECK_FALSE(outer[unsigned(v.getIndex(2, 2, 2))]);
  // Make fixed > Outer: the shell fixed, the core left variable
  OpResult r = runTask(*p, { 0 }, task::FixedOuter);
  CHECK(r.message == "26 outer voxels updated");
  CHECK(p->getShape(0)->countState(voxel_c::VX_FILLED) == 26);
  CHECK(p->getShape(0)->getState(2, 2, 2) == voxel_c::VX_VARIABLE);
  r = runTask(*p, { 0 }, task::FixedOuter);                 // nothing left to change
  CHECK_FALSE(r.changed);
  CHECK(r.message == "No outer voxel to change");

  // a cavity with a tunnel to the top is outside: its walls are outer
  auto q = puzzleWith(gridType_c::GT_BRICKS, 5, 5, 5);
  voxel_c & w = *q->getShape(0);
  w.setAll(voxel_c::VX_FILLED);
  for (unsigned z = 2; z < 5; z++)
    w.setState(2, 2, z, voxel_c::VX_EMPTY);
  outer = outerVoxels(w);
  CHECK(outer[unsigned(w.getIndex(2, 2, 1))]);              // the cavity's floor
  CHECK(outer[unsigned(w.getIndex(1, 2, 2))]);              // its wall
  CHECK_FALSE(outer[unsigned(w.getIndex(1, 1, 1))]);        // deep inside
  r = runTask(*q, { 0 }, task::FillHoles);                  // nothing enclosed to fill
  CHECK(r.message == "No interior holes found");
  // a cup: every voxel touches the outside, none is inner
  r = runTask(*q, { 0 }, task::VariableInner);
  CHECK(r.changed);
  auto cup = puzzleWith(gridType_c::GT_BRICKS, 3, 3, 2);
  cup->getShape(0)->setAll(voxel_c::VX_FILLED);
  cup->getShape(0)->setState(1, 1, 1, voxel_c::VX_EMPTY);
  r = runTask(*cup, { 0 }, task::VariableInner);
  CHECK_FALSE(r.changed);
  CHECK(r.message == "No inner voxel to change");
}

TEST_CASE("To origin and Center keep each lattice's cells: the piece moves, it does not change", "[ui][shapeops]") {
  // legacy's per-type rules: prisms move by an even X + Y (else the
  // triangles turn over), spheres by an even X + Y + Z, rhombic and
  // tetra-octa shapes by whole cells (5 and 6 units)
  struct Lattice { gridType_c::gridType t; int unit; unsigned size; };
  for (const Lattice l : { Lattice{ gridType_c::GT_TRIANGULAR_PRISM, 2, 12 }, Lattice{ gridType_c::GT_SPHERES, 2, 12 },
                           Lattice{ gridType_c::GT_RHOMBIC, 5, 40 }, Lattice{ gridType_c::GT_TETRA_OCTA, 6, 48 } }) {
    INFO(bttest::gridName(l.t));
    auto p = puzzleWith(l.t, l.size, l.size, l.size);
    voxel_c & v = *p->getShape(0);
    // a small piece off-centre, toward the far corner: the valid cells of a box
    const int lo = int(l.size) / 2 + 1, hi = lo + 2 * l.unit;
    std::set<std::array<int, 3>> before;
    for (int x = lo; x < hi; x++)
      for (int y = lo; y < hi - l.unit; y++)
        for (int z = lo; z < lo + l.unit; z++)
          if (v.validCoordinate(x, y, z)) {
            v.setState(unsigned(x), unsigned(y), unsigned(z), voxel_c::VX_FILLED);
            before.insert({ x, y, z });
          }
    REQUIRE(before.size() >= 2);

    // the cells after, and the one move that takes every cell there
    auto moved = [&](const voxel_c & s) {
      std::set<std::array<int, 3>> after;
      for (unsigned z = 0; z < s.getZ(); z++)
        for (unsigned y = 0; y < s.getY(); y++)
          for (unsigned x = 0; x < s.getX(); x++)
            if (s.getState(x, y, z) != voxel_c::VX_EMPTY) {
              after.insert({ int(x), int(y), int(z) });
              CHECK(s.validCoordinate(int(x), int(y), int(z)));
            }
      REQUIRE(after.size() == before.size());
      const auto & b = *before.begin(), & a = *after.begin();
      const std::array<int, 3> d{ a[0] - b[0], a[1] - b[1], a[2] - b[2] };
      for (const auto & c : before)
        CHECK(after.count({ c[0] + d[0], c[1] + d[1], c[2] + d[2] }) == 1);
      switch (l.t) {
        case gridType_c::GT_TRIANGULAR_PRISM: break;  // described lattice: moveToOrigin/centreInBox use lattice vectors
        case gridType_c::GT_SPHERES: CHECK((d[0] + d[1] + d[2]) % 2 == 0); break;
        default: for (int k : d) CHECK(k % l.unit == 0); break;
      }
      return after;
    };

    REQUIRE(checkTask(*p, { 0 }, task::Origin).allowed);
    CHECK(runTask(*p, { 0 }, task::Origin).changed);
    moved(*p->getShape(0));
    if (!gridType_c::isDescribed(l.t)) {
      // as close to the corner as the lattice lets it
      CHECK(int(p->getShape(0)->boundX1()) < l.unit);
      CHECK(int(p->getShape(0)->boundY1()) < l.unit);
      CHECK(int(p->getShape(0)->boundZ1()) < l.unit);
    }

    CHECK(runTask(*p, { 0 }, task::Center).changed);
    moved(*p->getShape(0));
    // the free space either side within a lattice step of even
    const voxel_c & c = *p->getShape(0);
    const int bounds[3][3] = { { int(c.boundX1()), int(c.boundX2()), int(c.getX()) },
                               { int(c.boundY1()), int(c.boundY2()), int(c.getY()) },
                               { int(c.boundZ1()), int(c.boundZ2()), int(c.getZ()) } };
    if (!gridType_c::isDescribed(l.t))
      for (const auto & b : bounds)
        CHECK(std::abs(b[0] - (b[2] - 1 - b[1])) <= l.unit);
  }
}

TEST_CASE("every voxel type's buttons run, and preview what they will do", "[ui][shapeops]") {
  // legacy previewTransform: rotations an axis, flips a plane, nudges a direction
  for (gridType_c::gridType t : bttest::NATIVE_GRIDS) {
    INFO(bttest::gridName(t));
    gridType_c gt(t);
    const int big = t == gridType_c::GT_RHOMBIC ? 20 : t == gridType_c::GT_TETRA_OCTA ? 24 : 8;
    auto v = bttest::makeVoxel(gt, unsigned(big), unsigned(big), unsigned(big));
    // the cell of the type nearest the middle
    int best = -1, bx = 0, by = 0, bz = 0;
    for (int x = 0; x < big; x++)
      for (int y = 0; y < big; y++)
        for (int z = 0; z < big; z++)
          if (v->validCoordinate(x, y, z)) {
            const int d = std::abs(2 * x - big) + std::abs(2 * y - big) + std::abs(2 * z - big);
            if (best < 0 || d < best) {
              best = d;
              bx = x; by = y; bz = z;
            }
          }
    REQUIRE(best >= 0);
    v->setState(unsigned(bx), unsigned(by), unsigned(bz), voxel_c::VX_FILLED);
    for (const TransformButton & b : opsDescriptor(t).buttons) {
      INFO(b.id);
      const TaskPreview pv = previewTask(*v, b.task);
      CHECK_FALSE(pv.blocked);
      REQUIRE(pv.result);
      CHECK(count(*pv.result) == 1);
      switch (b.kind) {
        case OpKind::Flip: CHECK(pv.hint == TaskPreview::Hint::Mirror); break;
        case OpKind::Rotate: CHECK(pv.hint == TaskPreview::Hint::Rotate); break;
        case OpKind::Nudge: CHECK(pv.hint == TaskPreview::Hint::Nudge); break;
      }
      CHECK(std::abs(length(pv.axis) - 1.0f) < 1e-3f);
    }
  }
}

TEST_CASE("each surface action reaches its set of voxels through the preview path too", "[ui][shapeops]") {
  // applyTask, as the hover preview runs it: a solid 3x3x3, one inner voxel
  auto p = puzzleWith(gridType_c::GT_BRICKS, 3, 3, 3);
  voxel_c & base = *p->getShape(0);
  base.setAll(voxel_c::VX_FILLED);
  auto fresh = [&] { return std::unique_ptr<voxel_c>(base.getGridType()->getVoxel(base)); };

  auto v = fresh();
  REQUIRE(applyTask(*v, task::VariableInner));
  CHECK(v->countState(voxel_c::VX_VARIABLE) == 1);
  v = fresh();
  REQUIRE(applyTask(*v, task::VariableOuter));
  CHECK(v->countState(voxel_c::VX_VARIABLE) == 26);
  REQUIRE(applyTask(*v, task::FixedOuter));
  CHECK(v->countState(voxel_c::VX_VARIABLE) == 0);
  REQUIRE(applyTask(*v, task::VariableInner));
  REQUIRE(applyTask(*v, task::FixedInner));
  CHECK(v->countState(voxel_c::VX_VARIABLE) == 0);
  for (unsigned i = 0; i < v->getXYZ(); i++)
    v->setColor(i, 2);
  REQUIRE(applyTask(*v, task::ClearInner));
  CHECK(v->getColor(1, 1, 1) == 0);
  CHECK(v->getColor(0, 0, 0) == 2);
  REQUIRE(applyTask(*v, task::ClearOuter));
  CHECK(v->getColor(0, 0, 0) == 0);
}

TEST_CASE("To origin keeps a described prism's triangles valid and intact", "[ui][shapeops]") {
  auto p = puzzleWith(gridType_c::GT_TRIANGULAR_PRISM, 10, 10, 1);
  voxel_c & v = *p->getShape(0);
  unsigned placed = 0;
  for (unsigned y = 4; y < 8 && placed < 2; y++)
    for (unsigned x = 4; x < 8 && placed < 2; x++)
      if (v.validCoordinate(int(x), int(y), 0)) {
        v.setState(x, y, 0, voxel_c::VX_FILLED);
        placed++;
      }
  REQUIRE(placed == 2);
  runTask(*p, { 0 }, task::Origin);
  CHECK(v.countState(voxel_c::VX_FILLED) == 2);
  for (unsigned y = 0; y < v.getY(); y++)
    for (unsigned x = 0; x < v.getX(); x++)
      if (v.getState(x, y, 0) != voxel_c::VX_EMPTY)
        CHECK(v.validCoordinate(int(x), int(y), 0));
}

TEST_CASE("a cylinder's operations turn by a sector and move along the axis", "[ui][shapeops][cylinder]") {
  cylinderGrid_t g;
  g.sectors = 5;
  g.radii = { 0, 1, 2 };
  puzzle_c p(new gridType_c(g));
  voxel_c & v = *p.getShape(p.addShape(0, 0, 4));
  v.setState(1, 1, 0, voxel_c::VX_FILLED);
  v.setState(2, 1, 1, voxel_c::VX_FILLED);
  v.initHotspot();
  const auto at = [&](int x, int y, int z) { return v.getState(unsigned(x), unsigned(y), unsigned(z)) == voxel_c::VX_FILLED; };

  const OpsDescriptor & d = opsDescriptor(gridType_c::GT_CYLINDER);
  CHECK_FALSE(d.scale);
  CHECK_FALSE(d.minimize);
  REQUIRE(d.buttons.size() == 7);
  for (const TransformButton & b : d.buttons) {
    INFO(b.id);
    const TaskPreview preview = previewTask(v, b.task);
    const bool down = b.kind == OpKind::Nudge && b.sign < 0;      // it stands on the bottom
    CHECK(preview.blocked == down);
    CHECK(checkTask(p, { 0 }, b.task).allowed == !down);
    CHECK(preview.hint != TaskPreview::Hint::None);
    // what does not move it up or down leaves two voxels where rings are
    if (preview.result)
      CHECK(preview.result->countState(voxel_c::VX_FILLED) == 2);
  }

  REQUIRE(applyTask(v, 11));
  CHECK(at(2, 1, 0));
  CHECK(at(3, 1, 1));
  REQUIRE(applyTask(v, 10));
  REQUIRE(applyTask(v, 10));
  REQUIRE(applyTask(v, 10));
  CHECK(at(4, 1, 0));            // round past sector 0
  CHECK(at(0, 1, 1));
  REQUIRE(applyTask(v, 7));      // sector s to 4 - s, upside down
  CHECK(at(0, 1, 3));
  CHECK(at(4, 1, 2));

  REQUIRE(applyTask(v, task::Origin));
  CHECK(at(0, 1, 1));
  CHECK(at(4, 1, 0));
  REQUIRE(applyTask(v, task::Center));
  CHECK(at(0, 1, 2));
  CHECK(v.getZ() == 4);
  REQUIRE(applyTask(v, task::Prune));
  CHECK(v.getX() == 5);
  CHECK(v.getY() == 2);
  CHECK(v.getZ() == 2);
  REQUIRE(applyTask(v, 4));     // out of the grid: checkTask is what refuses
}

TEST_CASE("a cylinder's axis is not its outside", "[ui][shapeops][cylinder]") {
  cylinderGrid_t g;
  g.sectors = 4;
  g.radii = { 0, 1, 2 };
  puzzle_c p(new gridType_c(g));
  voxel_c & v = *p.getShape(p.addShape(0, 0, 3));
  v.setAll(voxel_c::VX_FILLED);
  for (unsigned s = 0; s < 4; s++)
    CHECK_FALSE(outerVoxels(v)[unsigned(v.getIndex(s, 0, 1))]);
  v.setState(0, 0, 1, voxel_c::VX_EMPTY);
  CHECK(runTask(p, { 0 }, task::FillHoles).message == "Filled 1 interior voxel");
}
