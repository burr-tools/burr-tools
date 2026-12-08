/* Tests for btui's cylinder settings: what the user enters for a new puzzle
 * on a cylinder.
 */
#include <catch2/catch_test_macros.hpp>

#include "../src/uicore/cylinderform.h"

using namespace btui;
using Radii = std::vector<double>;

TEST_CASE("radii are read and written as text", "[ui][cylinderform][cylinder]") {
  CHECK(radiiText({ 1, 2.5, 3 }) == "1, 2.5, 3");
  CHECK(parseRadii("1, 2.5, 3") == Radii{ 1, 2.5, 3 });
  CHECK(parseRadii(" 0 1;2 ,3 ") == Radii{ 0, 1, 2, 3 });
  CHECK(parseRadii("").empty());
  CHECK(parseRadii("1, two").empty());
  CHECK(parseRadii("1, 2x").empty());
}

TEST_CASE("another number of rings keeps the widths", "[ui][cylinderform][cylinder]") {
  CHECK(withRings({ 1, 2, 3 }, 4) == Radii{ 1, 2, 3, 4, 5 });
  CHECK(withRings({ 1, 2, 3 }, 1) == Radii{ 1, 2 });
  CHECK(withRings({ 0, 1, 3 }, 3) == Radii{ 0, 1, 3, 5 });
  CHECK(withRings({ 2, 1 }, 2) == Radii{ 2, 1, 2 });    // typed radii that do not rise: steps of 1
  CHECK(withRings({ 1, 2, 3 }, 0).size() == 2);
  CHECK(withRings({ 1, 2, 3 }, 99).size() == cylinderGrid_t::maxRings + 1);
  // nothing usable was entered: from the default
  CHECK(withRings({}, 3) == Radii{ 1, 2, 3, 4 });
}

TEST_CASE("a cylinder is read or refused with the reason", "[ui][cylinderform][cylinder]") {
  cylinderGrid_t g;
  CHECK(readCylinder(8, "0, 1, 2.5", g).empty());
  CHECK(g.sectors == 8);
  CHECK(g.radii == Radii{ 0, 1, 2.5 });

  const cylinderGrid_t before = g;
  CHECK_FALSE(readCylinder(1, "1, 2", g).empty());
  CHECK_FALSE(readCylinder(-3, "1, 2", g).empty());
  CHECK_FALSE(readCylinder(6, "2, 1", g).empty());
  CHECK_FALSE(readCylinder(6, "1", g).empty());
  CHECK_FALSE(readCylinder(6, "abc", g).empty());
  CHECK(g == before);
}
