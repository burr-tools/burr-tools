/* Tests for the per-shape sphere turns (src/lib/solver/sphereturns.*, step C4
 * of design/2026-11-19-ng-merge-plan.md, section 5.8), against today's table
 * of 120 turns (tabs_2/rotmatrix.inc), which is complete for pieces of
 * touching balls that do not lie on a line.
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/solver/sphereturns.h"

#include <cmath>
#include <random>
#include <set>
#include <vector>

namespace {

using v3 = BurrTools::Maths::Vector<int64_t>;

const double kTable[240][9] = {
#include "lib/tabs_2/rotmatrix.inc"
};

/* table entry k as an exact turn (its entries are thirds) */
sphereTurn_t tableTurn(unsigned int k) {
  int64_t m[9];
  for (int i = 0; i < 9; i++)
    m[i] = static_cast<int64_t>(std::llround(kTable[k][i] * 3));
  return sphereTurn_t::fromMatrix(m, 3);
}

bool valid(const sphereTurn_t & t, const std::vector<v3> & balls) {
  for (const v3 & b : balls) {
    const auto r = t.apply(b - balls[0]);
    if (!r || !onSpherePacking(*r))
      return false;
  }
  return true;
}

/* the shape turned, moved so its smallest ball is at 0 */
std::vector<v3> image(const sphereTurn_t & t, const std::vector<v3> & balls) {
  std::vector<v3> out;
  for (const v3 & b : balls)
    out.push_back(*t.apply(b - balls[0]));
  std::sort(out.begin(), out.end());
  const v3 o = out.front();
  for (v3 & p : out) p = p - o;
  return out;
}

const v3 kTouching[12] = {
  { 1, 1, 0 }, { 1, -1, 0 }, { -1, 1, 0 }, { -1, -1, 0 },
  { 1, 0, 1 }, { 1, 0, -1 }, { -1, 0, 1 }, { -1, 0, -1 },
  { 0, 1, 1 }, { 0, 1, -1 }, { 0, -1, 1 }, { 0, -1, -1 },
};

/* a random cluster of n touching balls */
std::vector<v3> cluster(std::mt19937 & rng, unsigned int n) {
  std::set<v3> s{ { 0, 0, 0 } };
  std::vector<v3> v{ { 0, 0, 0 } };
  while (v.size() < n) {
    const v3 p = v[rng() % v.size()] + kTouching[rng() % 12];
    if (s.insert(p).second)
      v.push_back(p);
  }
  return v;
}

bool onALine(const std::vector<v3> & balls) {
  const v3 a = balls[1] - balls[0];
  for (const v3 & b : balls) {
    const v3 d = b - balls[0];
    if (a.y() * d.z() - a.z() * d.y() != 0 || a.z() * d.x() - a.x() * d.z() != 0 || a.x() * d.y() - a.y() * d.x() != 0)
      return false;
  }
  return true;
}

} // namespace

TEST_CASE("sphere turns: the 120 are rotations with small quaternions", "[spheres][sphereturns]") {
  std::set<sphereTurn_t> all;
  for (unsigned int k = 0; k < 240; k++) {
    const sphereTurn_t t = tableTurn(k);
    INFO("table entry " << k);
    CHECK(t.mirror == (k >= 120));
    int64_t norm = 0;
    for (int64_t c : t.q) {
      CHECK(std::llabs(c) <= 3);
      norm += c * c;
    }
    CHECK(norm >= 1);
    CHECK(norm <= 12);
    // the matrix comes back exactly
    int64_t m[9], den;
    t.matrix(m, den);
    for (int i = 0; i < 9; i++)
      CHECK(m[i] * 3 == static_cast<int64_t>(std::llround(kTable[k][i] * 3)) * den);
    all.insert(t);
  }
  CHECK(all.size() == 240);
  CHECK(tableTurn(0) == sphereTurn_t{});
}

TEST_CASE("sphere turns: touching pieces not on a line get exactly the table's valid turns",
          "[spheres][sphereturns]") {
  std::mt19937 rng(12345);
  unsigned int checked = 0;
  for (unsigned int n = 3; n <= 7; n++)
    for (int rep = 0; rep < 60; rep++) {
      const std::vector<v3> balls = cluster(rng, n);
      if (onALine(balls))
        continue;
      INFO("cluster of " << n << ", rep " << rep);
      for (bool mirrors : { false, true }) {
        std::set<sphereTurn_t> table;
        for (unsigned int k = 0; k < (mirrors ? 240u : 120u); k++)
          if (valid(tableTurn(k), balls))
            table.insert(tableTurn(k));
        const std::vector<sphereTurn_t> computed = sphereShapeTurns(balls, mirrors);
        CHECK(std::set<sphereTurn_t>(computed.begin(), computed.end()) == table);
      }
      checked++;
    }
  CHECK(checked > 200);
}

TEST_CASE("sphere turns: straight pieces reach the table's images", "[spheres][sphereturns]") {
  for (const v3 & d : kTouching)
    for (unsigned int n = 2; n <= 4; n++) {
      std::vector<v3> balls;
      for (unsigned int i = 0; i < n; i++)
        balls.push_back(d * static_cast<int64_t>(i));
      std::set<std::vector<v3>> fromTable, computed;
      for (unsigned int k = 0; k < 240; k++)
        if (valid(tableTurn(k), balls))
          fromTable.insert(image(tableTurn(k), balls));
      for (const sphereTurn_t & t : sphereShapeTurns(balls, true)) {
        CHECK(valid(t, balls));
        computed.insert(image(t, balls));
      }
      CHECK(computed == fromTable);
    }
}

TEST_CASE("sphere turns: spread pieces get turns the table lacks", "[spheres][sphereturns]") {
  // two balls 5*sqrt(2) apart: 84 packing vectors of that length, of which
  // the table reaches 12 (design note 5.8)
  const std::vector<v3> pair{ { 0, 0, 0 }, { 5, 5, 0 } };
  std::set<std::vector<v3>> images, tableImages;
  for (const sphereTurn_t & t : sphereShapeTurns(pair, false)) {
    CHECK(valid(t, pair));
    images.insert(image(t, pair));
  }
  for (unsigned int k = 0; k < 120; k++)
    if (valid(tableTurn(k), pair))
      tableImages.insert(image(tableTurn(k), pair));
  // a pair and its reverse are one image: 84 directions, 42 images
  CHECK(images.size() == 42);
  CHECK(tableImages.size() == 6);
  // the turn that puts the second ball on (7, 1, 0)
  bool found = false;
  for (const sphereTurn_t & t : sphereShapeTurns(pair, false))
    if (t.apply({ 5, 5, 0 }) == v3{ 7, 1, 0 })
      found = true;
  CHECK(found);

  // spread pieces not on a line: every table turn that is valid is found,
  // and every turn found is valid
  std::mt19937 rng(777);
  for (int rep = 0; rep < 100; rep++) {
    std::vector<v3> balls{ { 0, 0, 0 } };
    while (balls.size() < static_cast<size_t>(3 + rep % 3)) {
      v3 p{ static_cast<int64_t>(rng() % 9) - 4, static_cast<int64_t>(rng() % 9) - 4,
            static_cast<int64_t>(rng() % 9) - 4 };
      if (onSpherePacking(p) && std::find(balls.begin(), balls.end(), p) == balls.end())
        balls.push_back(p);
    }
    if (onALine(balls))
      continue;
    INFO("spread piece " << rep);
    const std::vector<sphereTurn_t> turns = sphereShapeTurns(balls, true);
    const std::set<sphereTurn_t> found(turns.begin(), turns.end());
    for (const sphereTurn_t & t : turns)
      CHECK(valid(t, balls));
    for (unsigned int k = 0; k < 240; k++)
      if (valid(tableTurn(k), balls))
        CHECK(found.count(tableTurn(k)) == 1);
  }
}

TEST_CASE("sphere turns: a single ball and bad input", "[spheres][sphereturns]") {
  const std::vector<v3> one{ { 2, 0, 0 } };
  CHECK(sphereShapeTurns(one, false) == std::vector<sphereTurn_t>{ sphereTurn_t{} });
  CHECK(sphereShapeTurns(one, true).size() == 2);
  CHECK_THROWS(sphereShapeTurns({}, false));
  CHECK_THROWS(sphereShapeTurns({ { 1, 0, 0 } }, false));
  const int64_t notRotation[9] = { 2, 0, 0, 0, 1, 0, 0, 0, 1 };
  CHECK_THROWS(sphereTurn_t::fromMatrix(notRotation, 1));
}
