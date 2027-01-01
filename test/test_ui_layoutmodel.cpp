/* Tests for btui::LayoutModel: collapse, focus and the column widths of
 * spec C11 / foundations/density.md.
 */
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "../src/uicore/layoutmodel.h"

using namespace btui;
using Catch::Matchers::WithinAbs;

TEST_CASE("column widths at the 1600 dp reference match density.md", "[ui][layout]") {
  LayoutModel m;

  // T-DEN-2 / C11 narrow-window table, Standard
  auto c = m.columns(1600, Density::Standard);
  CHECK_THAT(c.left, WithinAbs(320, 0.01));
  CHECK_THAT(c.centre, WithinAbs(864, 0.01));
  CHECK_THAT(c.right, WithinAbs(340, 0.01));

  m.setRightCollapsed(true);
  c = m.columns(1600, Density::Standard);
  CHECK(c.rightIsRail);
  CHECK_THAT(c.right, WithinAbs(48, 0.01));
  CHECK_THAT(c.centre, WithinAbs(1156, 0.01));

  m.setLeftCollapsed(true);
  c = m.columns(1600, Density::Standard);
  CHECK_THAT(c.centre, WithinAbs(1428, 0.01));   // the spec rounds this to "about 1410"

  // Minimal
  LayoutModel n;
  c = n.columns(1600, Density::Minimal);
  CHECK_THAT(c.left, WithinAbs(264, 0.01));
  CHECK_THAT(c.centre, WithinAbs(970, 0.01));
  CHECK_THAT(c.right, WithinAbs(320, 0.01));
  n.setRightCollapsed(true);
  CHECK_THAT(n.columns(1600, Density::Minimal).centre, WithinAbs(1250, 0.01));
}

TEST_CASE("focus modes override the collapse flags without changing them", "[ui][layout]") {
  LayoutModel m;
  m.setLeftCollapsed(true);

  m.toggleFocus3d();
  CHECK(m.focus() == Focus::Focus3d);
  CHECK(m.leftShownAsRail());
  CHECK(m.rightShownAsRail());
  CHECK(m.leftCollapsed());
  CHECK_FALSE(m.rightCollapsed());

  // Esc leaves focus and the earlier layout returns
  CHECK(m.escape());
  CHECK(m.focus() == Focus::None);
  CHECK(m.leftShownAsRail());
  CHECK_FALSE(m.rightShownAsRail());
  CHECK_FALSE(m.escape());
}

TEST_CASE("Focus 2D gives the voxel editor most of the width, the 3D view the rest", "[ui][layout]") {
  // C11: the 3D view keeps 360 dp; the editor takes 80 % of what is left
  // (user decision 2026-10-28: 20 % narrower than all of it), the 3D view the rest
  LayoutModel m;
  m.toggleFocus2d();
  REQUIRE(m.focus() == Focus::Focus2d);
  auto c = m.columns(1600, Density::Standard);
  CHECK(c.leftIsRail);
  CHECK_FALSE(c.rightIsRail);
  const double share = 1600 - 76 - 48 - 360;            // all of it, before
  CHECK_THAT(c.right, WithinAbs(0.8 * share, 0.01));
  CHECK_THAT(c.centre, WithinAbs(360 + 0.2 * share, 0.01));
  // at any width: the columns still fill the window
  for (double w : { 960.0, 1280.0, 2560.0 }) {
    const auto k = m.columns(w, Density::Standard);
    CHECK_THAT(k.left + k.centre + k.right, WithinAbs(w - 60 - 2 * 4 - 2 * 4, 0.01));
    CHECK(k.centre >= 360);
  }

  // entering Focus 3D replaces it
  m.toggleFocus3d();
  CHECK(m.focus() == Focus::Focus3d);
}

TEST_CASE("a card shown as its rail lets the window's content be narrower", "[ui][layout]") {
  for (const Density d : { Density::Standard, Density::Minimal }) {
    LayoutModel m;
    CHECK(m.leastWidth(d) == kDesignWidth);
    const double centre = m.columns(kDesignWidth, d).centre;
    m.setLeftCollapsed(true);
    const double one = m.leastWidth(d);
    CHECK(one < kDesignWidth);
    // never at the 3D view's cost
    CHECK(m.columns(one, d).centre >= centre);
    m.setRightCollapsed(true);
    CHECK(m.leastWidth(d) == kLeastWidth);
    CHECK(m.columns(kLeastWidth, d).centre >= centre);
    m.toggleFocus2d();
    CHECK(m.leastWidth(d) == kDesignWidth);
  }
}

TEST_CASE("Focus 2D exists only in Entities", "[ui][layout]") {
  LayoutModel m;
  m.setWorkspace(Workspace::Puzzle);
  m.toggleFocus2d();
  CHECK(m.focus() == Focus::None);
  m.toggleFocus3d();
  CHECK(m.focus() == Focus::Focus3d);
}

TEST_CASE("collapse state is per workspace and switching resets focus", "[ui][layout]") {
  LayoutModel m;
  m.setRightCollapsed(true);
  m.toggleFocus3d();

  m.setWorkspace(Workspace::Solver);
  CHECK(m.focus() == Focus::None);
  CHECK_FALSE(m.rightCollapsed());
  m.setLeftCollapsed(true);

  m.setWorkspace(Workspace::Entities);
  CHECK(m.rightCollapsed());
  CHECK_FALSE(m.leftCollapsed());
  CHECK(m.leftCollapsed(Workspace::Solver));
}

TEST_CASE("the card keys toggle, and inside a focus mode they show the card", "[ui][layout]") {
  LayoutModel m;
  m.toggleRight();
  CHECK(m.rightCollapsed());
  m.toggleRight();
  CHECK_FALSE(m.rightCollapsed());

  m.setLeftCollapsed(false);
  m.toggleFocus3d();
  m.toggleLeft();
  CHECK(m.focus() == Focus::None);
  CHECK_FALSE(m.leftCollapsed());

  // expanding from a rail leaves focus too
  m.toggleFocus3d();
  m.setRightCollapsed(false);
  CHECK(m.focus() == Focus::None);
}

TEST_CASE("editorVisible follows the layout and the workspace", "[ui][layout]") {
  LayoutModel m;
  CHECK(m.editorVisible());

  m.setRightCollapsed(true);
  CHECK_FALSE(m.editorVisible());

  m.toggleFocus2d();
  CHECK(m.editorVisible());

  m.toggleFocus3d();
  CHECK_FALSE(m.editorVisible());

  m.escape();
  m.setRightCollapsed(false);
  m.setWorkspace(Workspace::Puzzle);
  CHECK_FALSE(m.editorVisible());
}

TEST_CASE("restored collapse flags apply to the right workspace", "[ui][layout]") {
  LayoutModel m;
  m.restoreCollapsed(Workspace::Puzzle, true, false);
  CHECK_FALSE(m.leftCollapsed());
  CHECK(m.leftCollapsed(Workspace::Puzzle));
}

TEST_CASE("Minimal's metrics are density.md's narrower ones", "[ui][layout]") {
  const DensityMetrics & s = densityMetrics(Density::Standard);
  const DensityMetrics & m = densityMetrics(Density::Minimal);
  CHECK(&s != &m);
  CHECK(m.leftCard < s.leftCard);
  CHECK(m.rightCard <= s.rightCard);
  CHECK(m.workspaceRail < s.workspaceRail);
}

TEST_CASE("the Movements explorer folds the Solver's left card and lets its right card widen", "[ui][layout]") {
  LayoutModel m;
  m.setWorkspace(Workspace::Solver);
  // closed, the right card keeps its width, whatever was dragged before
  m.setExploreWidth(500);
  CHECK_FALSE(m.rightResizable());
  CHECK_THAT(m.columns(1600, Density::Standard).right, WithinAbs(340, 0.01));

  m.setExploring(true);
  CHECK(m.leftShownAsRail());
  CHECK_FALSE(m.leftCollapsed());            // a fold, not the remembered collapse
  CHECK(m.rightResizable());
  auto c = m.columns(1600, Density::Standard);
  CHECK(c.leftIsRail);
  CHECK_THAT(c.left, WithinAbs(48, 0.01));
  CHECK_THAT(c.right, WithinAbs(500, 0.01));
  CHECK_THAT(c.centre, WithinAbs(1524 - 48 - 500, 0.01));

  // never narrower than the card, never leaving the 3D view less than the player needs
  m.setExploreWidth(100);
  CHECK_THAT(m.columns(1600, Density::Standard).right, WithinAbs(340, 0.01));
  m.setExploreWidth(5000);
  CHECK_THAT(m.columns(1600, Density::Standard).right, WithinAbs(1524 - 48 - kMinExploreCentre, 0.01));
  CHECK_THAT(m.columns(1600, Density::Standard).centre, WithinAbs(kMinExploreCentre, 0.01));

  // only the Solver's: the other workspaces keep their cards
  m.setWorkspace(Workspace::Puzzle);
  CHECK_FALSE(m.leftShownAsRail());
  CHECK_FALSE(m.rightResizable());
  m.setWorkspace(Workspace::Solver);
  CHECK(m.leftShownAsRail());

  // the right card a rail: nothing to widen
  m.setRightCollapsed(true);
  CHECK_FALSE(m.rightResizable());
  m.setRightCollapsed(false);

  // closed, the left card is back
  m.setExploring(false);
  CHECK_FALSE(m.leftShownAsRail());
  CHECK_FALSE(m.rightResizable());
}

TEST_CASE("expanded from its rail, the folded left card stays until the explorer opens again", "[ui][layout]") {
  LayoutModel m;
  m.setWorkspace(Workspace::Solver);
  m.setExploring(true);
  m.setLeftCollapsed(false);                 // the rail's expand
  CHECK_FALSE(m.leftShownAsRail());
  m.setExploring(true);                      // still open: no change
  CHECK_FALSE(m.leftShownAsRail());
  m.setExploring(false);
  m.setExploring(true);
  CHECK(m.leftShownAsRail());
  // Ctrl+[ shows it too, and does not collapse it
  m.toggleLeft();
  CHECK_FALSE(m.leftShownAsRail());
  CHECK_FALSE(m.leftCollapsed());
  // a card the user had collapsed stays collapsed after the explorer
  m.toggleLeft();
  CHECK(m.leftCollapsed());
  m.setExploring(false);
  CHECK(m.leftShownAsRail());
}
