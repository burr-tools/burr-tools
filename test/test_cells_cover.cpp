/* Tests of the Dancing Cells exact cover engine (CellsCover), driven
 * directly on small hand-built matrices.
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/cells_cover.h"
#include "test_helpers.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <set>
#include <stop_token>
#include <vector>

/* ---- the engine on hand-built matrices ---------------------------------- */

namespace {

using Rows = std::vector<std::vector<unsigned int>>;

/* Every column is a voxel column (exactly once) unless said otherwise;
 * node ids are 100 + the row's index. */
std::unique_ptr<CellsCover> makeCover(unsigned int cols, const Rows & rows,
                                      const std::vector<unsigned int> & optional = {},
                                      unsigned int holes = 0) {
  auto cover = std::make_unique<CellsCover>(cols, 1, bttest::settings());
  for (unsigned int c = 1; c <= cols; c++) {
    const bool opt = std::find(optional.begin(), optional.end(), c) != optional.end();
    cover->setColumnBounds(c, opt ? 0 : 1, 1, true, false, false, opt);
  }
  cover->setHoles(holes);
  for (size_t i = 0; i < rows.size(); i++)
    cover->addRow(100 + static_cast<unsigned int>(i), 0, 0, static_cast<unsigned int>(i), 0, rows[i],
                  std::vector<unsigned int>(rows[i].size(), 1));
  return cover;
}

using Sols = std::set<std::vector<unsigned int>>;

/* solutions as sorted node id lists; also the number of reports */
Sols solveAllRows(const ISimdHuangCover & cover, size_t * reports = nullptr) {
  Sols out;
  size_t n = 0;
  std::atomic<uint64_t> iterations{0};
  cover.solve([&](const std::vector<unsigned int> & s) {
    std::vector<unsigned int> v = s;
    std::sort(v.begin(), v.end());
    out.insert(v);
    n++;
    return true;
  }, std::stop_token{}, iterations);
  if (reports)
    *reports = n;
  return out;
}

/* tilings of an h x w board by dominoes: one column per cell */
Rows dominoRows(unsigned int h, unsigned int w) {
  Rows rows;
  for (unsigned int y = 0; y < h; y++)
    for (unsigned int x = 0; x < w; x++) {
      const unsigned int c = y * w + x + 1;
      if (x + 1 < w)
        rows.push_back({c, c + 1});
      if (y + 1 < h)
        rows.push_back({c, c + w});
    }
  return rows;
}

HuangSeed makeSeed(std::vector<unsigned int> nodes, std::vector<uint8_t> kinds) {
  HuangSeed s;
  s.prefix = std::move(nodes);
  s.pivotShape = std::move(kinds);
  return s;
}

} // namespace

TEST_CASE("CellsCover solves plain exact cover problems", "[cells][cover]") {
  SECTION("Knuth's seven-column example has exactly one solution") {
    // A B C D E F G = 1..7
    const Rows rows = {{3, 5, 6}, {1, 4, 7}, {2, 3, 6}, {1, 4}, {2, 7}, {4, 5, 7}};
    auto cover = makeCover(7, rows);
    size_t reports = 0;
    const Sols s = solveAllRows(*cover, &reports);
    CHECK(reports == 1);
    REQUIRE(s.size() == 1);
    // rows 3, 0 and 4: {1,4} {3,5,6} {2,7}
    CHECK(*s.begin() == std::vector<unsigned int>{100, 103, 104});
  }
  SECTION("domino tilings") {
    const struct { unsigned int h, w, count; } boards[] = {
      {2, 2, 2}, {2, 3, 3}, {3, 3, 0}, {2, 4, 5}, {4, 4, 36}, {3, 4, 11},
    };
    for (const auto & b : boards) {
      INFO(b.h << "x" << b.w);
      auto cover = makeCover(b.h * b.w, dominoRows(b.h, b.w));
      size_t reports = 0;
      const Sols s = solveAllRows(*cover, &reports);
      CHECK(reports == b.count);
      CHECK(s.size() == b.count);
    }
  }
  SECTION("a search can be repeated on the same engine") {
    auto cover = makeCover(6, dominoRows(2, 3));
    CHECK(solveAllRows(*cover).size() == 3);
    CHECK(solveAllRows(*cover).size() == 3);
  }
  SECTION("a stopping callback ends the search") {
    auto cover = makeCover(16, dominoRows(4, 4));
    size_t n = 0;
    std::atomic<uint64_t> iterations{0};
    cover->solve([&](const std::vector<unsigned int> &) { return ++n < 5; },
                 std::stop_token{}, iterations);
    CHECK(n == 5);
    CHECK(iterations.load() > 0);
  }
  SECTION("a stop request is honoured") {
    auto cover = makeCover(16, dominoRows(4, 4));
    std::stop_source src;
    src.request_stop();
    size_t n = 0;
    std::atomic<uint64_t> iterations{0};
    cover->solve([&](const std::vector<unsigned int> &) { n++; return true; },
                 src.get_token(), iterations);
    CHECK(n == 0);
  }
}

TEST_CASE("CellsCover refuses a matrix it would misread", "[cells][cover]") {
  CellsCover cover(3, 1, bttest::settings());
  for (unsigned int c = 1; c <= 2; c++)
    cover.setColumnBounds(c, 1, 1, true, false, false, false);
  SECTION("a row with more columns than weights") {
    CHECK_THROWS(cover.addRow(100, 0, 0, 0, 0, {1, 2}, {1}));
  }
  SECTION("the range column declared after a row") {
    cover.addRow(100, 0, 0, 0, 0, {1, 2}, {1, 1});
    CHECK_THROWS(cover.setColumnBounds(3, 0, 2, false, false, true, false));
  }
  SECTION("a second range column") {
    cover.setColumnBounds(3, 0, 2, false, false, true, false);
    CHECK_NOTHROW(cover.setColumnBounds(3, 0, 3, false, false, true, false));
    CHECK_THROWS(cover.setColumnBounds(2, 0, 2, false, false, true, false));
  }
  SECTION("a column whose min is above its max") {
    CHECK_THROWS(cover.setColumnBounds(1, 2, 1, true, false, false, false));
  }
  SECTION("a refused row leaves nothing behind") {
    CHECK_THROWS(cover.addRow(100, 0, 0, 0, 0, {1, 7}, {1, 1}));
    CHECK_THROWS(cover.addRow(100, 0, 0, 0, 0, {2, 1}, {1, 2}));
    cover.addRow(101, 0, 0, 0, 0, {1, 2}, {1, 1});
    CHECK(solveAllRows(cover) == Sols{{101}});
  }
}

TEST_CASE("CellsCover reports a set of identical pieces once, not once per order",
          "[cells][cover]") {
  /* Two copies of one piece (column 1, used 0..2 times) and three of
   * another (column 2, 0..3 times), each covering one voxel: every voxel
   * (columns 3..5) is given to one of the two. All 2^3 assignments but
   * the one that gives all three to the two-copy piece are solutions.
   */
  CellsCover cover(5, 2, bttest::settings());
  cover.setColumnBounds(1, 0, 2, false, true, false, false);
  cover.setColumnBounds(2, 0, 3, false, true, false, false);
  for (unsigned int c = 3; c <= 5; c++)
    cover.setColumnBounds(c, 1, 1, true, false, false, false);
  unsigned int id = 100;
  for (unsigned int shape = 0; shape < 2; shape++)
    for (unsigned int v = 3; v <= 5; v++)
      cover.addRow(id++, shape, shape + 1, 0, 0, {shape + 1, v}, {1, 1});

  size_t reports = 0;
  const Sols s = solveAllRows(cover, &reports);
  CHECK(reports == 7);
  CHECK(s.size() == 7);
  for (const auto & sol : s) {
    CHECK(sol.size() == 3);
    size_t first = std::count_if(sol.begin(), sol.end(), [](unsigned int n) { return n < 103; });
    CHECK(first <= 2);
  }
}

TEST_CASE("CellsCover limits the unfilled optional columns with setHoles",
          "[cells][cover]") {
  /* voxels 1, 2 are required; holes 3, 4 may stay empty. A fills voxel 1
   * and hole 3, B voxel 2 and hole 4, C and D fill the voxels alone. */
  const Rows rows = {{1, 3}, {2, 4}, {1}, {2}};
  const struct { unsigned int holes; size_t count; } cases[] = {{0, 1}, {1, 3}, {2, 4}};
  for (const auto & c : cases) {
    INFO(c.holes << " holes");
    auto cover = makeCover(4, rows, {3, 4}, c.holes);
    size_t reports = 0;
    const Sols s = solveAllRows(*cover, &reports);
    CHECK(reports == c.count);
    CHECK(s.size() == c.count);
  }
}

TEST_CASE("CellsCover never selects a row of a column that takes nothing",
          "[cells][cover]") {
  /* column 1 a voxel, column 2 a hole, column 3 a shape column with a
   * maximum of 0. Row 100 fills the voxel; row 101 fills the hole and
   * would place the shape: it must never be part of a solution. */
  auto make = [](unsigned int shapeMin) {
    auto cover = std::make_unique<CellsCover>(3, 1, bttest::settings());
    cover->setColumnBounds(1, 1, 1, true, false, false, false);
    cover->setColumnBounds(2, 0, 1, true, false, false, true);
    cover->setColumnBounds(3, shapeMin, 0, false, true, false, false);
    cover->setHoles(1);
    cover->addRow(100, 0, 0, 0, 0, {1}, {1});
    cover->addRow(101, 0, 3, 0, 0, {2, 3}, {1, 1});
    return cover;
  };
  CHECK(solveAllRows(*make(0)) == Sols{{100}});
  // a column that wants something and takes nothing: no solution
  CHECK(solveAllRows(*make(1)).empty());
}

TEST_CASE("CellsCover decides whether a seed replays", "[cells][cover]") {
  // two tilings of a 2x2 board: rows 0, 1 = the horizontal pair, rows 2, 3 = the vertical
  const Rows rows = {{1, 2}, {3, 4}, {1, 3}, {2, 4}};
  auto cover = makeCover(4, rows);
  using K = CellsCover;

  CHECK(cover->seedReplays(HuangSeed{}));
  CHECK(cover->seedReplays(makeSeed({100}, {K::STEP_SELECT})));
  CHECK(cover->seedReplays(makeSeed({100}, {K::STEP_SELECT_OPEN})));
  CHECK(cover->seedReplays(makeSeed({100, 101}, {K::STEP_SELECT, K::STEP_SELECT})));
  CHECK(cover->seedReplays(makeSeed({102}, {K::STEP_DISCARD})));
  CHECK(cover->seedReplays(makeSeed({102, 100}, {K::STEP_DISCARD, K::STEP_SELECT})));
  /* a seed that leaves a column without any row is dead, not invalid */
  CHECK(cover->seedReplays(makeSeed({100, 101}, {K::STEP_DISCARD, K::STEP_DISCARD})));

  /* a row the matrix does not have */
  CHECK_FALSE(cover->seedReplays(makeSeed({999}, {K::STEP_SELECT})));
  CHECK_FALSE(cover->seedReplays(makeSeed({100, 999}, {K::STEP_SELECT, K::STEP_SELECT})));
  /* two rows that conflict (both cover column 1) */
  CHECK_FALSE(cover->seedReplays(makeSeed({100, 102}, {K::STEP_SELECT, K::STEP_SELECT})));
  /* the same row twice */
  CHECK_FALSE(cover->seedReplays(makeSeed({100, 100}, {K::STEP_SELECT, K::STEP_SELECT})));
  /* a kind that does not exist, and kinds missing */
  CHECK_FALSE(cover->seedReplays(makeSeed({100}, {3})));
  CHECK_FALSE(cover->seedReplays(makeSeed({100}, {})));
}

TEST_CASE("CellsCover::solveSubtree searches only what its prefix and hidden rows leave",
          "[cells][cover]") {
  /* 4x4 dominoes: 36 tilings. The tilings with a given row are those the
   * unrestricted search reports that contain it. */
  auto cover = makeCover(16, dominoRows(4, 4));
  const Sols all = solveAllRows(*cover);
  REQUIRE(all.size() == 36);

  auto subtree = [&](std::vector<unsigned int> prefix, std::vector<unsigned int> hidden) {
    Sols out;
    std::atomic<uint64_t> iterations{0};
    size_t n = 0;
    cover->solveSubtree(prefix, hidden, [&](const std::vector<unsigned int> & s) {
      std::vector<unsigned int> v = s;
      std::sort(v.begin(), v.end());
      out.insert(v);
      n++;
      return true;
    }, std::stop_token{}, iterations);
    CHECK(n == out.size());
    return out;
  };
  auto has = [](const std::vector<unsigned int> & sol, unsigned int node) {
    return std::find(sol.begin(), sol.end(), node) != sol.end();
  };

  /* row 0 = {1,2}, row 1 = {1,5}; row 2 = {2,3} */
  const Sols withRow0 = subtree({100}, {});
  Sols expected;
  for (const auto & s : all)
    if (has(s, 100))
      expected.insert(s);
  REQUIRE(!expected.empty());
  CHECK(withRow0 == expected);

  const Sols hiddenRow1 = subtree({}, {101});
  expected.clear();
  for (const auto & s : all)
    if (!has(s, 101))
      expected.insert(s);
  CHECK(hiddenRow1 == expected);

  const Sols both = subtree({100}, {104});
  expected.clear();
  for (const auto & s : all)
    if (has(s, 100) && !has(s, 104))
      expected.insert(s);
  REQUIRE(!expected.empty());
  CHECK(both == expected);
  CHECK(both.size() < withRow0.size());

  /* the prefix and its complement partition the search */
  const Sols without0 = subtree({}, {100});
  CHECK(without0.size() + withRow0.size() == all.size());

  /* rows that do not fit together are an error, not a silent empty result */
  CHECK_THROWS(subtree({100, 101}, {}));
}
