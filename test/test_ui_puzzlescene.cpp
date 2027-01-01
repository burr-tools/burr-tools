/* Tests for btui's Puzzle scene (C18): which objects it holds, and where. */
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "../src/uicore/problemlist.h"
#include "../src/uicore/puzzlescene.h"

#include "../src/lib/problem.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/voxel.h"

#include <algorithm>
#include <array>
#include <set>
#include <memory>

using namespace btui;

namespace {

  /* shapes(n) of bars, a problem whose result is shape 0 */
  std::unique_ptr<puzzle_c> puzzle(unsigned n, gridType_c::gridType type = gridType_c::GT_BRICKS) {
    auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(type));
    for (unsigned k = 0; k < n; k++) {
      const unsigned i = p->addShape(k + 6, 6, 6);
      voxel_c * s = p->getShape(i);
      for (unsigned z = 0; z < s->getZ(); z++)
        for (unsigned y = 0; y < s->getY(); y++)
          for (unsigned x = 0; x < s->getX(); x++)
            if (s->validCoordinate(int(x), int(y), int(z)))
              s->setState(x, y, z, voxel_c::VX_FILLED);
    }
    newProblem(*p);
    setResult(*p, 0, 0);
    return p;
  }

  long count(const PuzzleScene & s, SceneRole role) {
    return std::count_if(s.objects.begin(), s.objects.end(), [&](const SceneObject & o) { return o.role == role; });
  }
}

TEST_CASE("the scene holds the result and every copy, a shape's copies in one run", "[ui][puzzlescene]") {
  auto p = puzzle(3);
  setPieceCount(*p, 0, 1, 3, 3);
  setPieceCount(*p, 0, 2, 1, 1);

  // AC-C18-01; the selected piece has no slot of its own (2026-11-17)
  const PuzzleScene s = buildPuzzleScene(*p, 0, 2, MeshOptions{});
  CHECK(count(s, SceneRole::Goal) == 1);
  CHECK(count(s, SceneRole::Piece) == 4);
  REQUIRE(s.objects.size() == 5);
  CHECK(s.objects[0].shape == 0);
  CHECK(s.objects[0].run == -1);
  CHECK(s.objects[1].shape == 1);
  CHECK(s.objects[1].copy == 0);
  CHECK(s.objects[3].copy == 2);
  CHECK(s.objects[3].copies == 3);
  CHECK(s.objects[4].shape == 2);
  CHECK(s.shapes == 2);
  CHECK(s.copies == 4);
  CHECK(s.optional == 0);

  REQUIRE(s.runs.size() == 2);
  CHECK(s.runs[0].shape == 1);
  CHECK(s.runs[0].first == 1);
  CHECK(s.runs[0].count == 3);
  CHECK_FALSE(s.runs[0].continued);
  CHECK(s.runs[1].shape == 2);
  CHECK(s.runs[1].first == 4);
  CHECK(s.runs[1].count == 1);
  for (int i = 1; i < 4; i++)
    CHECK(s.objects[size_t(i)].run == 0);
}

TEST_CASE("a selected piece's copies stay as they are and the other pieces step back", "[ui][puzzlescene]") {
  auto p = puzzle(3);
  setPieceCount(*p, 0, 1, 2, 2);
  setPieceCount(*p, 0, 2, 1, 1);
  const PuzzleScene plain = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  CHECK_FALSE(plain.emphasis);
  CHECK(plain.mesh.translucent.empty());

  const PuzzleScene s = buildPuzzleScene(*p, 0, 2, MeshOptions{});
  CHECK(s.emphasis);
  REQUIRE(s.objects.size() == 4);
  CHECK(s.objects[3].radius == plain.objects[3].radius);
  CHECK(s.objects[1].radius == plain.objects[1].radius);
  // drawn at their own size: the opaque faces, the selected piece's and the
  // result's, are the plain scene's own vertices
  std::set<std::array<float, 5>> drawn;
  for (const MeshVertex & w : plain.mesh.opaque)
    drawn.insert({ w.pos[0], w.pos[1], w.pos[2], w.cell[0], w.cell[1] });
  size_t missing = 0;
  for (const MeshVertex & v : s.mesh.opaque)
    missing += drawn.count({ v.pos[0], v.pos[1], v.pos[2], v.cell[0], v.cell[1] }) ? 0 : 1;
  CHECK(missing == 0);
  // the result and the selected piece stay opaque; S2's two copies fade
  CHECK_FALSE(s.mesh.translucent.empty());
  const auto at = [](const MeshVertex & v, const SceneObject & o) { return v.cell[0] == o.anchor.x && v.cell[1] == o.anchor.y; };
  for (const MeshVertex & v : s.mesh.translucent) {
    CHECK((at(v, s.objects[1]) || at(v, s.objects[2])));
    CHECK(int(v.color.a) == int(255 * othersAlpha + 0.5f));
  }
  CHECK(s.mesh.opaque.size() + s.mesh.translucent.size() == plain.mesh.opaque.size());

  // the result, a piece not in the problem, none: nothing steps back
  CHECK_FALSE(buildPuzzleScene(*p, 0, 0, MeshOptions{}).emphasis);
  CHECK_FALSE(buildPuzzleScene(*p, 0, 9, MeshOptions{}).emphasis);
  setPieceCount(*p, 0, 2, 0, 0);
  CHECK(buildPuzzleScene(*p, 0, 2, MeshOptions{}).mesh.translucent.empty());
}

TEST_CASE("a group's members stand together, before the ungrouped pieces", "[ui][puzzlescene]") {
  auto p = puzzle(4);
  for (int s = 1; s <= 3; s++)
    setPieceCount(*p, 0, s, 1, 1);
  REQUIRE(setPieceGroupCount(*p, 0, 3, 1, 1));
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.runs.size() == 3);
  CHECK(s.runs[0].shape == 3);
  CHECK(s.runs[0].group == 1);
  CHECK(s.runs[1].shape == 1);
  CHECK(s.runs[1].group == 0);
  CHECK(s.runs[2].shape == 2);
}

TEST_CASE("a run goes to the next row whole, and splits only when no row holds it", "[ui][puzzlescene]") {
  auto p = puzzle(3);
  setPieceCount(*p, 0, 1, 3, 3);
  setPieceCount(*p, 0, 2, 3, 3);
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.runs.size() == 2);
  CHECK(s.runs[0].row == 0);
  CHECK(s.runs[1].row == 1);
  CHECK_FALSE(s.runs[1].continued);

  setPieceCount(*p, 0, 2, 0, 0);
  setPieceCount(*p, 0, 1, 7, 7);
  const PuzzleScene long_ = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(long_.runs.size() == 2);
  CHECK(long_.runs[0].count == 5);
  CHECK(long_.runs[1].count == 2);
  CHECK(long_.runs[1].continued);
  CHECK(long_.runs[1].row == 1);
}

TEST_CASE("small pieces stand closer together than large ones", "[ui][puzzlescene]") {
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  for (const unsigned n : { 4u, 1u, 4u }) {
    const unsigned i = p->addShape(n, n, n);
    for (unsigned z = 0; z < n; z++)
      for (unsigned y = 0; y < n; y++)
        for (unsigned x = 0; x < n; x++)
          p->getShape(i)->setState(x, y, z, voxel_c::VX_FILLED);
  }
  newProblem(*p);
  setResult(*p, 0, 0);
  setPieceCount(*p, 0, 1, 3, 3);
  setPieceCount(*p, 0, 2, 2, 2);
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.objects.size() == 6);
  const float small = s.objects[2].anchor.x - s.objects[1].anchor.x;
  const float large = s.objects[5].anchor.x - s.objects[4].anchor.x;
  CHECK(small > 0);
  CHECK(small < large / 2);
}

TEST_CASE("a range's copies beyond its minimum are optional and drawn as the others", "[ui][puzzlescene]") {
  // product decision 2026-11-14: not C18's translucent dashed copies; its run's name says so
  auto p = puzzle(2);
  setPieceCount(*p, 0, 1, 1, 3);

  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.objects.size() == 4);
  CHECK_FALSE(s.objects[1].optional);
  CHECK(s.objects[2].optional);
  CHECK(s.objects[3].optional);
  CHECK(s.mesh.translucent.empty());
  for (const MeshVertex & v : s.mesh.opaque) {
    CHECK(int(v.color.a) == 255);
    CHECK(v.edge[3] == 0.0f);        // no dashed outline
  }

  setPieceCount(*p, 0, 1, 3, 3);    // the same copies, all fixed: the same mesh
  const PuzzleScene fixed = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  CHECK(fixed.mesh.opaque.size() == s.mesh.opaque.size());
}

TEST_CASE("pieces lie five to a row under the goal, none on another", "[ui][puzzlescene]") {
  auto p = puzzle(2);
  setPieceCount(*p, 0, 1, 7, 7);

  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.objects.size() == 8);
  const float row1 = s.objects[1].anchor.y;
  CHECK(s.objects[0].anchor.y > row1);
  CHECK(s.objects[5].anchor.y == row1);
  CHECK(s.objects[6].anchor.y < row1);
  for (size_t a = 0; a < s.objects.size(); a++)
    for (size_t b = a + 1; b < s.objects.size(); b++)
      CHECK(length(s.objects[a].anchor - s.objects[b].anchor) >= s.objects[a].radius + s.objects[b].radius - 1e-3f);
}

TEST_CASE("selecting a piece moves no row, no other piece and no framing", "[ui][puzzlescene]") {
  auto p = puzzle(2);
  setPieceCount(*p, 0, 1, 7, 7);

  const PuzzleScene plain = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  const PuzzleScene s = buildPuzzleScene(*p, 0, 1, MeshOptions{});
  REQUIRE(s.emphasis);
  REQUIRE(s.objects.size() == plain.objects.size());
  REQUIRE(s.objects[6].anchor.y < s.objects[1].anchor.y);    // two rows of S1
  for (size_t i = 0; i < s.objects.size(); i++) {
    CHECK(s.objects[i].anchor.x == plain.objects[i].anchor.x);
    CHECK(s.objects[i].anchor.y == plain.objects[i].anchor.y);
  }
  CHECK(s.radius == plain.radius);
  for (size_t i = 0; i < s.objects.size(); i++)
    CHECK(s.objects[i].radius == plain.objects[i].radius);
}

TEST_CASE("the whole arrangement fits the scene's radius", "[ui][puzzlescene]") {
  auto p = puzzle(3);
  setPieceCount(*p, 0, 1, 9, 9);
  setPieceCount(*p, 0, 2, 4, 4);
  const PuzzleScene s = buildPuzzleScene(*p, 0, 1, MeshOptions{});
  for (const SceneObject & o : s.objects) {
    CHECK(std::abs(o.anchor.x) + o.radius <= s.radius * 1.01f);
    CHECK(std::abs(o.anchor.y) + o.radius <= s.radius * 1.01f);
  }
}

TEST_CASE("each object's vertices lie around its centre and carry its anchor", "[ui][puzzlescene]") {
  auto p = puzzle(2);
  setPieceCount(*p, 0, 1, 2, 2);
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  for (const MeshVertex & v : s.mesh.opaque) {
    const SceneObject * own = nullptr;
    for (const SceneObject & o : s.objects)
      if (o.anchor.x == v.cell[0] && o.anchor.y == v.cell[1])
        own = &o;
    REQUIRE(own);
    CHECK(length(Vec3{ v.pos[0], v.pos[1], v.pos[2] }) <= own->radius + 1e-3f);
  }
}

TEST_CASE("more copies than can be shown are counted, not drawn", "[ui][puzzlescene]") {
  auto p = puzzle(2);
  setPieceCount(*p, 0, 1, maxSceneObjects + 25, maxSceneObjects + 25);
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  CHECK(count(s, SceneRole::Piece) == maxSceneObjects);
  CHECK(s.hidden == 25);
}

TEST_CASE("no problem or no result still gives a scene", "[ui][puzzlescene]") {
  auto p = puzzle(2);
  CHECK(buildPuzzleScene(*p, -1, -1, MeshOptions{}).objects.empty());
  CHECK(buildPuzzleScene(*p, 5, -1, MeshOptions{}).objects.empty());
  p->addProblem();
  stepPiece(*p, 1, 1, 1);
  CHECK(count(buildPuzzleScene(*p, 1, -1, MeshOptions{}), SceneRole::Goal) == 0);
  CHECK(count(buildPuzzleScene(*p, 1, -1, MeshOptions{}), SceneRole::Piece) == 1);
}

TEST_CASE("every voxel type and style makes its scene", "[ui][puzzlescene]") {
  // AC-C18-05
  for (const gridType_c::gridType type : bttest::ALL_GRIDS)
    for (const VoxelStyle style : { VoxelStyle::Flat, VoxelStyle::Legacy }) {
      auto p = puzzle(2, type);
      setPieceCount(*p, 0, 1, 1, 2);
      MeshOptions o;
      o.style = style;
      const PuzzleScene s = buildPuzzleScene(*p, 0, -1, o);
      CHECK(s.objects.size() == 3);
      CHECK_FALSE(s.mesh.empty());
    }
}

TEST_CASE("copies past what a click can wait for are counted, not drawn", "[ui][puzzlescene]") {
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p->addShape(1, 1, 1);
  const unsigned s = p->addShape(24, 24, 24);
  voxel_c * v = p->getShape(s);
  for (unsigned z = 0; z < 24; z++)
    for (unsigned y = 0; y < 24; y++)
      for (unsigned x = 0; x < 24; x++)
        if ((x + y + z) % 2 == 0)
          v->setState(x, y, z, voxel_c::VX_FILLED);
  newProblem(*p);
  setResult(*p, 0, 0);
  setPieceCount(*p, 0, int(s), 100, 100);

  const PuzzleScene scene = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  CHECK(scene.mesh.opaque.size() + scene.mesh.translucent.size() <= maxSceneVertices);
  CHECK(scene.hidden > 0);
  CHECK(int(scene.objects.size()) - 1 + scene.hidden == 100);
}

TEST_CASE("past 16 copies a shape's copies stand in one stack, every copy drawn", "[ui][puzzlescene]") {
  // product decision 2026-11-28: option B, stacked past 16 copies, all drawn
  auto p = puzzle(4);
  setPieceCount(*p, 0, 1, 0, 6);
  setPieceCount(*p, 0, 2, 6, 6);
  setPieceCount(*p, 0, 3, 0, 5);
  const PuzzleLayout layout;
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{}, layout);
  REQUIRE(s.copies == 17);
  CHECK(s.hidden == 0);
  REQUIRE(s.runs.size() == 3);
  for (const SceneRun & r : s.runs) {
    INFO("S" << r.shape + 1);
    CHECK(r.stacked);
    CHECK_FALSE(r.continued);
    CHECK(r.count == (r.shape == 3 ? 5 : 6));
    const SceneObject & front = s.objects[size_t(r.first)];
    const SceneObject & back = s.objects[size_t(r.first + r.count - 1)];
    const float d = 2 * front.radius;
    for (int k = r.first + 1; k < r.first + r.count; k++) {
      const SceneObject & a = s.objects[size_t(k - 1)], & b = s.objects[size_t(k)];
      // each next copy a diameter further back: however they turn, the one before stays in front
      CHECK(a.anchor.z - b.anchor.z >= d);
      CHECK(b.anchor.x > a.anchor.x);    // to the right
      CHECK(b.anchor.y > a.anchor.y);    // and up
      CHECK(b.shade < a.shade);          // and darker
    }
    // more copies share option B's spread of three steps
    CHECK(back.anchor.x - front.anchor.x == Catch::Approx(layout.steps * layout.step * d).epsilon(1e-4));
    CHECK(back.anchor.y - front.anchor.y == Catch::Approx(layout.steps * layout.rise * d).epsilon(1e-4));
    CHECK(front.shade == 1.0f);
    CHECK(back.shade == Catch::Approx(1 - layout.steps * layout.shade));
  }
  // every stack in a column as wide as the others, side by side
  const float column = s.runs[0].slotRight - s.runs[0].slotLeft;
  for (size_t i = 1; i < s.runs.size(); i++) {
    CHECK(s.runs[i].slotRight - s.runs[i].slotLeft == Catch::Approx(column));
    if (s.runs[i].row == s.runs[i - 1].row)
      CHECK(s.runs[i].slotLeft >= s.runs[i - 1].slotRight - 1e-4f);
  }
  // the clip planes hold the stacks' depth
  for (const SceneObject & o : s.objects)
    CHECK(std::abs(o.anchor.z) + o.radius <= s.reach + 1e-4f);
}

TEST_CASE("a stack's depth sizes the clip planes, not the framing", "[ui][puzzlescene]") {
  /* PR 213 review: 25 copies of one shape made the framing sphere a dozen
   * diameters deep and the scene a dot in the middle of the view. A copy
   * further back is drawn as at the target's depth: it takes no room. */
  auto p = puzzle(2);
  setPieceCount(*p, 0, 1, 25, 25);
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.runs.size() == 1);
  REQUIRE(s.runs[0].stacked);
  float across = 0, deep = 0;
  for (const SceneObject & o : s.objects) {
    across = std::max({ across, std::abs(o.anchor.x) + o.radius, std::abs(o.anchor.y) + o.radius });
    deep = std::max(deep, std::abs(o.anchor.z) + o.radius);
  }
  CHECK(deep > 5 * across);                  // the stack is deep ...
  CHECK(s.radius < 1.5f * across);           // ... and framed by what shows across the view
  CHECK(s.reach >= deep - 1e-4f);
  CHECK(s.mesh.boundsMax.z >= deep - 1e-4f);
}

TEST_CASE("the room for the text is in dp: zones and rows stand apart by their names at any zoom", "[ui][puzzlescene]") {
  /* the headings, captions and names are drawn at a fixed size: the room
   * for them is a shift on the view in dp, not scene units that shrink
   * when the view zooms out (PR 213 review) */
  for (const bool stacked : { false, true }) {
    INFO((stacked ? "stacks" : "runs"));
    auto p = puzzle(8);
    for (int s = 1; s < 8; s++)
      setPieceCount(*p, 0, s, stacked ? 3 : 1, stacked ? 3 : 1);
    const PuzzleLayout l;
    const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{}, l);
    REQUIRE(s.runs.size() == 7);
    REQUIRE(s.runs.front().stacked == stacked);
    const float nameRoom = stacked ? l.stackNameDp : l.nameDp;
    const SceneObject & goal = s.objects[0];
    REQUIRE(goal.role == SceneRole::Goal);
    // between the goal and the first row: the goal's name, the zone's edge, a gap, the pieces' heading
    CHECK(s.objects[1].shift[1] - goal.shift[1] == Catch::Approx(l.captionDp + l.padDp / 2 + l.zoneGapDp + l.headingDp));
    int rows = 0;
    for (const SceneRun & r : s.runs) {
      rows = std::max(rows, r.row + 1);
      for (int k = r.first; k < r.first + r.count; k++) {
        CHECK(s.objects[size_t(k)].shift[1] == r.shift[1]);
        CHECK(s.objects[size_t(k)].shift[0] == r.shift[0]);
      }
      if (r.row > 0)
        CHECK(r.shift[1] - s.runs[0].shift[1] == Catch::Approx(float(r.row) * (nameRoom + l.rowGapDp)));
    }
    REQUIRE(rows > 1);
    // the vertices carry it, as the anchor
    for (const MeshVertex & v : s.mesh.opaque)
      CHECK((v.shift[1] == goal.shift[1] || std::any_of(s.runs.begin(), s.runs.end(), [&](const SceneRun & r) { return r.shift[1] == v.shift[1]; })));
    for (const LineSeg & e : s.mesh.edges)
      CHECK((e.shift[1] == goal.shift[1] || std::any_of(s.runs.begin(), s.runs.end(), [&](const SceneRun & r) { return r.shift[1] == e.shift[1]; })));
    // centred: as much room above the goal as below the last row's names
    const float top = goal.shift[1] - l.headingDp;
    const float bottom = s.runs.back().shift[1] + nameRoom + l.padDp / 2;
    CHECK(top == Catch::Approx(-bottom));
    CHECK(s.reserveHeight == Catch::Approx(bottom - top));
  }
}

TEST_CASE("a stack's column is its text's width wider on the view", "[ui][puzzlescene]") {
  /* its two lines, name and count, fit at every zoom: the view measures
   * them (stackTextDp), the column gets that much in dp */
  auto p = puzzle(5);
  for (int s = 1; s < 5; s++)
    setPieceCount(*p, 0, s, 5, 5);
  PuzzleLayout l;
  l.stackTextDp = 120;
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{}, l);
  REQUIRE(s.runs.size() == 4);
  REQUIRE(s.runs[0].stacked);
  REQUIRE(s.runs[0].row == s.runs[1].row);
  for (const SceneRun & r : s.runs)
    CHECK(r.columnDp == 120);
  CHECK(s.runs[1].shift[0] - s.runs[0].shift[0] == Catch::Approx(120));
  CHECK(s.runs[0].shift[0] == Catch::Approx(-60));                // two columns a row, centred
  CHECK(s.reserveWidth == Catch::Approx(2 * l.padDp + 2 * 120));
  // side by side, the copies keep no dp apart
  auto q = puzzle(3);
  setPieceCount(*q, 0, 1, 2, 2);
  const PuzzleScene runs = buildPuzzleScene(*q, 0, -1, MeshOptions{}, l);
  REQUIRE_FALSE(runs.runs.empty());
  for (const SceneRun & r : runs.runs)
    CHECK(r.columnDp == 0);
}

namespace {
  /* the dp a scene unit gets when the camera frames it in a view this
   * size (Camera::fitDistance with the extent, the margin aside) */
  float framedScale(const PuzzleScene & s, float vw, float vh) {
    const float across = std::max(0.25f * vw, vw - s.reserveWidth);
    const float down = std::max(0.25f * vh, vh - s.reserveHeight);
    return std::min(across / (2 * s.halfWidth), down / (2 * s.halfHeight));
  }
}

TEST_CASE("stacks stand in the columns that frame them largest in the view", "[ui][puzzlescene]") {
  // 25 stacks (SolidSixPieceBurrs): 5 columns, unless the view's size says otherwise
  auto p = puzzle(26);
  for (int s = 1; s < 26; s++)
    setPieceCount(*p, 0, s, 0, 6);
  PuzzleLayout l;
  l.stackTextDp = 105;
  CHECK(buildPuzzleScene(*p, 0, -1, MeshOptions{}, l).columns == 5);

  // a view narrow for its text (1080p, both side cards), a wide one, one of a toolbar's room
  struct View { float w, h, top; };
  for (const View v : { View{ 650, 800, 0 }, View{ 2400, 700, 0 }, View{ 650, 800, 80 } }) {
    CAPTURE(v.w, v.h, v.top);
    l.viewWidthDp = v.w;
    l.viewHeightDp = v.h;
    l.topInsetDp = v.top;
    l.columns = 0;
    const PuzzleScene chosen = buildPuzzleScene(*p, 0, -1, MeshOptions{}, l);
    CHECK(stackColumns(chosen, v.w, v.h) == chosen.columns);
    if (v.w < v.h)
      CHECK(chosen.columns < 5);
    else
      CHECK(chosen.columns > 5);
    // as large as any other count frames them, laid out for real
    const float best = framedScale(chosen, v.w, v.h);
    for (int c = 1; c <= 25; c++) {
      l.columns = c;
      const PuzzleScene forced = buildPuzzleScene(*p, 0, -1, MeshOptions{}, l);
      CAPTURE(c);
      CHECK(forced.columns == c);
      CHECK(framedScale(forced, v.w, v.h) <= best * 1.001f);
    }
  }
  // a scene of runs has none to choose
  auto q = puzzle(3);
  CHECK(buildPuzzleScene(*q, 0, -1, MeshOptions{}, l).columns == 0);
}

TEST_CASE("two groups side by side stand a gap of dp apart", "[ui][puzzlescene]") {
  auto p = puzzle(4);
  for (int s = 1; s < 4; s++)
    setPieceCount(*p, 0, s, 1, 1);
  setPieceGroupCount(*p, 0, 1, 1, 1);
  setPieceGroupCount(*p, 0, 2, 2, 1);
  const PuzzleLayout l;
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{}, l);
  REQUIRE(s.runs.size() == 3);
  REQUIRE(s.runs[0].row == s.runs[2].row);
  // G1, G2, ungrouped: a gap before each group that changes
  CHECK(s.runs[1].shift[0] - s.runs[0].shift[0] == Catch::Approx(l.groupGapDp));
  CHECK(s.runs[2].shift[0] - s.runs[1].shift[0] == Catch::Approx(l.groupGapDp));
  CHECK(s.runs[0].shift[0] == Catch::Approx(-l.groupGapDp));   // centred
  CHECK(s.reserveWidth == Catch::Approx(2 * l.padDp + 2 * l.groupGapDp));
}

TEST_CASE("a stack of few copies keeps option B's step", "[ui][puzzlescene]") {
  auto p = puzzle(3);
  setPieceCount(*p, 0, 1, 2, 2);
  setPieceCount(*p, 0, 2, 15, 15);
  const PuzzleLayout layout;
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{}, layout);
  REQUIRE(s.runs.size() == 2);
  const SceneRun & two = s.runs[0];
  REQUIRE(two.count == 2);
  const SceneObject & a = s.objects[size_t(two.first)], & b = s.objects[size_t(two.first + 1)];
  CHECK(b.anchor.x - a.anchor.x == Catch::Approx(layout.step * 2 * a.radius).epsilon(1e-4));
  // fifteen copies: all drawn, in the same spread
  CHECK(s.runs[1].count == 15);
}

TEST_CASE("up to 16 copies the copies stand side by side in rows", "[ui][puzzlescene]") {
  auto p = puzzle(3);
  setPieceCount(*p, 0, 1, 8, 8);
  setPieceCount(*p, 0, 2, 0, 8);
  const PuzzleScene s = buildPuzzleScene(*p, 0, -1, MeshOptions{});
  REQUIRE(s.copies == 16);
  for (const SceneRun & r : s.runs)
    CHECK_FALSE(r.stacked);
  for (const SceneObject & o : s.objects) {
    CHECK(o.anchor.z == 0.0f);
    CHECK(o.shade == 1.0f);
  }
}
