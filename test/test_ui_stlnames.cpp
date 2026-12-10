/* Tests for btui::pieceFileNames, Export Solution to STL's file names in
 * both GUIs: the FLTK GUI's src/gui/stlexportsolution.cpp calls it too, so
 * these tests cover its names as well.
 */
#include <catch2/catch_test_macros.hpp>

#include "../src/uicore/stlnames.h"

#include <set>
#include <string>
#include <vector>

using namespace btui;

namespace {
  // the names lower-cased, as a file system that ignores case sees them
  std::set<std::string> folded(const std::vector<std::string> & names) {
    std::set<std::string> out;
    for (std::string n : names) {
      for (char & c : n)
        if (c >= 'A' && c <= 'Z')
          c = char(c - 'A' + 'a');
      out.insert(n);
    }
    return out;
  }
}

TEST_CASE("a shape's name is made safe for a file system", "[ui][stlnames]") {
  // legacy safeName(): only letters, digits, '-' and '_'
  CHECK(safeFileName("Cage 2/b") == "Cage_2_b");
  CHECK(safeFileName("a-b_c") == "a-b_c");
  CHECK(safeFileName("\xc3\xa9") == "__");     // a UTF-8 letter is two bytes
  CHECK(safeFileName("") == "");
}

TEST_CASE("piece files are named after their shapes, S<n> without a name", "[ui][stlnames]") {
  CHECK(pieceFileNames({ "Cage", "", "Key piece" }, { 1, 3, 7 })
        == std::vector<std::string>{ "Cage", "S3", "Key_piece" });
  CHECK(pieceFileNames({}, {}).empty());
}

TEST_CASE("shapes whose names clash get files of their own", "[ui][stlnames]") {
  SECTION("the same name: each gets its number in front") {
    const auto out = pieceFileNames({ "piece", "piece", "piece" }, { 1, 2, 4 });
    CHECK(out == std::vector<std::string>{ "S1_piece", "S2_piece", "S4_piece" });
  }
  SECTION("names that become one once made safe") {
    const auto out = pieceFileNames({ "a b", "a_b", "c" }, { 1, 2, 3 });
    CHECK(out == std::vector<std::string>{ "S1_a_b", "S2_a_b", "c" });
  }
  SECTION("names that differ only in case, for a file system that ignores it") {
    const auto out = pieceFileNames({ "Piece", "piece" }, { 5, 6 });
    CHECK(out == std::vector<std::string>{ "S5_Piece", "S6_piece" });
  }
  SECTION("a name like another's numbered one is kept apart too") {
    // "a" twice becomes S1_a and S2_a; a shape called "S1_a" then clashes
    const auto out = pieceFileNames({ "a", "a", "S1_a" }, { 1, 2, 3 });
    CHECK(folded(out).size() == 3);
    CHECK(out[0] == "S1_a");
    CHECK(out[1] == "S2_a");
    CHECK(out[2] == "S3_S1_a");
  }
  SECTION("a nameless shape keeps S<n>; a named one called S<n> moves aside") {
    const auto out = pieceFileNames({ "", "S1" }, { 1, 2 });
    CHECK(folded(out).size() == 2);
    CHECK(out[0] == "S1");
    CHECK(out[1] == "S2_S1");
  }
  SECTION("many shapes, never one file for two") {
    std::vector<std::string> names;
    std::vector<unsigned> numbers;
    for (unsigned i = 0; i < 40; i++) {
      names.push_back(i % 3 == 0 ? "x" : i % 3 == 1 ? "X" : "");
      numbers.push_back(i + 1);
    }
    CHECK(folded(pieceFileNames(names, numbers)).size() == names.size());
  }
}
