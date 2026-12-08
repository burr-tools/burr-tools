/* Tests for the per-shape sphere turns (src/lib/solver/sphereturns.*, step C4
 * of design/2026-11-19-ng-merge-plan.md, section 5.8), against today's table
 * of 120 turns (tabs_2/rotmatrix.inc), which is complete for pieces of
 * touching balls that do not lie on a line.
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/solver/sphereturns.h"
#include "lib/assembler.h"
#include "lib/assembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "lib/solver/solversession.h"
#include "lib/solver/solverspec.h"
#include "lib/voxel.h"

#include <array>
#include <cmath>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <vector>

namespace {

using vec3 = BurrTools::Maths::Vector<int64_t>;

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

bool valid(const sphereTurn_t & t, const std::vector<vec3> & balls) {
  for (const vec3 & b : balls) {
    const auto r = t.apply(b - balls[0]);
    if (!r || !onSpherePacking(*r))
      return false;
  }
  return true;
}

/* the shape turned, moved so its smallest ball is at 0 */
std::vector<vec3> image(const sphereTurn_t & t, const std::vector<vec3> & balls) {
  std::vector<vec3> out;
  for (const vec3 & b : balls)
    out.push_back(*t.apply(b - balls[0]));
  std::sort(out.begin(), out.end());
  const vec3 o = out.front();
  for (vec3 & p : out) p = p - o;
  return out;
}

const vec3 kTouching[12] = {
  { 1, 1, 0 }, { 1, -1, 0 }, { -1, 1, 0 }, { -1, -1, 0 },
  { 1, 0, 1 }, { 1, 0, -1 }, { -1, 0, 1 }, { -1, 0, -1 },
  { 0, 1, 1 }, { 0, 1, -1 }, { 0, -1, 1 }, { 0, -1, -1 },
};

/* a random cluster of n touching balls */
std::vector<vec3> cluster(std::mt19937 & rng, unsigned int n) {
  std::set<vec3> s{ { 0, 0, 0 } };
  std::vector<vec3> v{ { 0, 0, 0 } };
  while (v.size() < n) {
    const vec3 p = v[rng() % v.size()] + kTouching[rng() % 12];
    if (s.insert(p).second)
      v.push_back(p);
  }
  return v;
}

bool onALine(const std::vector<vec3> & balls) {
  const vec3 a = balls[1] - balls[0];
  for (const vec3 & b : balls) {
    const vec3 d = b - balls[0];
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
      const std::vector<vec3> balls = cluster(rng, n);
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
  for (const vec3 & d : kTouching)
    for (unsigned int n = 2; n <= 4; n++) {
      std::vector<vec3> balls;
      for (unsigned int i = 0; i < n; i++)
        balls.push_back(d * static_cast<int64_t>(i));
      std::set<std::vector<vec3>> fromTable, computed;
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
  const std::vector<vec3> pair{ { 0, 0, 0 }, { 5, 5, 0 } };
  std::set<std::vector<vec3>> images, tableImages;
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
    if (t.apply({ 5, 5, 0 }) == vec3{ 7, 1, 0 })
      found = true;
  CHECK(found);

  // spread pieces not on a line: every table turn that is valid is found,
  // and every turn found is valid
  std::mt19937 rng(777);
  for (int rep = 0; rep < 100; rep++) {
    std::vector<vec3> balls{ { 0, 0, 0 } };
    while (balls.size() < static_cast<size_t>(3 + rep % 3)) {
      vec3 p{ static_cast<int64_t>(rng() % 9) - 4, static_cast<int64_t>(rng() % 9) - 4,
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

TEST_CASE("sphere turns: a hotspot's offset does not depend on the ball it is measured from",
          "[spheres][sphereturns]") {
  /* the assembler measures a hotspot from a piece's first cell, the voxel
   * space's transform from its first ball: two balls of the piece. Turned,
   * the offsets must differ by the turned vector between the balls, also
   * where an off-ball hotspot snaps onto the packing between equally near
   * points (no rounding may decide such a tie) */
  const gridType_c gt(gridType_c::GT_SPHERES);
  const std::vector<vec3> balls{ { 0, 0, 0 }, { 5, 5, 0 }, { 7, 1, 0 } };
  std::mt19937 rng(4242);
  unsigned int extra = 0;
  for (const sphereTurn_t & st : sphereShapeTurns(balls, true)) {
    const trans_t t = gt.registerSphereTurn(st);
    if (t < 240)
      continue;
    extra++;
    for (size_t b = 1; b < balls.size(); b++) {
      const vec3 turned = *st.apply(balls[b]);
      const BurrTools::Maths::Vector<int> delta{ int(balls[b].x()), int(balls[b].y()), int(balls[b].z()) };
      for (int rep = 0; rep < 200; rep++) {
        const BurrTools::Maths::Vector<int> d{ int(rng() % 41) - 20, int(rng() % 41) - 20, int(rng() % 41) - 20 };
        const auto o1 = gt.sphereTransformOffset(d, t), o2 = gt.sphereTransformOffset(d + delta, t);
        INFO("turn " << t << " d " << d.x() << " " << d.y() << " " << d.z());
        CHECK((o1.x() + o1.y() + o1.z()) % 2 == 0);
        CHECK(o2.x() - o1.x() == turned.x());
        CHECK(o2.y() - o1.y() == turned.y());
        CHECK(o2.z() - o1.z() == turned.z());
      }
    }
  }
  CHECK(extra > 0);
}

TEST_CASE("sphere turns: a single ball and bad input", "[spheres][sphereturns]") {
  const std::vector<vec3> one{ { 2, 0, 0 } };
  CHECK(sphereShapeTurns(one, false) == std::vector<sphereTurn_t>{ sphereTurn_t{} });
  CHECK(sphereShapeTurns(one, true).size() == 2);
  CHECK_THROWS(sphereShapeTurns({}, false));
  CHECK_THROWS(sphereShapeTurns({ { 1, 0, 0 } }, false));
  const int64_t notRotation[9] = { 2, 0, 0, 0, 1, 0, 0, 0, 1 };
  CHECK_THROWS(sphereTurn_t::fromMatrix(notRotation, 1));
}

TEST_CASE("C4+E: spread sphere piece solves with turn outside tabs_2 (>255) and round-trips in v3",
          "[spheres][sphereturns][v3]") {
  // Piece: two balls at (0,0,0) and (5,5,0) (length^2 = 50 -> 42 directions,
  // 36 of which are outside tabs_2, pushing sphereTurnCount() > 255).
  // Result: two balls at (0,0,0) and (7,1,0) (also length^2 = 50, unreachable by tabs_2).
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_SPHERES));
  unsigned int sPiece = p.addShape(8, 8, 2);
  p.getShape(sPiece)->setState(0, 0, 0, voxel_c::VX_FILLED);
  p.getShape(sPiece)->setState(5, 5, 0, voxel_c::VX_FILLED);

  unsigned int sRes = p.addShape(8, 8, 2);
  p.getShape(sRes)->setState(0, 0, 0, voxel_c::VX_FILLED);
  p.getShape(sRes)->setState(7, 1, 0, voxel_c::VX_FILLED);

  unsigned int prIdx = p.addProblem();
  problem_c * pr = p.getProblem(prIdx);
  pr->setResultId(sRes);
  pr->setShapeMinimum(sPiece, 1);
  pr->setShapeMaximum(sPiece, 1);

  solverOptions_t opts;
  opts.disassemble = false;
  auto spec = makeSolverSpec(*pr);
  solverSession_c sess(spec, opts);
  sess.start();
  pr->setAssembler(std::unique_ptr<assembler_c>());
  while (auto r = sess.pop())
    pr->addSolution(r->assembly.release());
  sess.join();
  pr->finishedSolving();

  REQUIRE(pr->getNumberOfSavedSolutions() == 1);
  // Registered turns for (5,5,0) exceed 255 (240 + 36 = 276)
  CHECK(p.getGridType()->sphereTurnCount() > 255);
  const assembly_c * assm = pr->getSavedSolution(0)->getAssembly();
  REQUIRE(assm != nullptr);
  const trans_t tr = assm->getTransformation(0);
  CHECK(tr >= 240);

  // Turning the piece by tr via voxel_2_c::transform lands on the result shape
  std::unique_ptr<voxel_c> turned(p.getGridType()->getVoxel(p.getShape(sPiece)));
  REQUIRE(turned->transform(tr));
  int hx = 0, hy = 0, hz = 0;
  REQUIRE(p.getShape(sPiece)->getHotspot(tr, &hx, &hy, &hz));
  CHECK(hx == turned->getHx());
  CHECK(hy == turned->getHy());
  CHECK(hz == turned->getHz());

  // the puzzle needs v3: v2 has no number for a turn from 240 up
  CHECK(p.needsV3());
  std::ostringstream out;
  p.save(out);
  REQUIRE(out.str().find("<burrtools version=\"3\">") != std::string::npos);

  // Loading back restores the puzzle, registers the quaternion turn, and re-saves identically
  std::istringstream in(out.str());
  auto back = puzzle_c::load(in);
  REQUIRE(back->getGridType()->getType() == gridType_c::GT_SPHERES);
  REQUIRE(back->getNumberOfProblems() == 1);
  REQUIRE(back->getProblem(0)->getNumberOfSavedSolutions() == 1);
  const trans_t trBack = back->getProblem(0)->getSavedSolution(0)->getAssembly()->getTransformation(0);
  CHECK(trBack >= 240);
  CHECK(back->getGridType()->sphereTurnOf(trBack) == p.getGridType()->sphereTurnOf(tr));

  std::ostringstream out2;
  back->save(out2);
  CHECK(out.str() == out2.str());
}

namespace {

/* the C4+E puzzle above, solved, as written in v3 */
std::string spreadPuzzleV3(void) {
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_SPHERES));
  unsigned int sPiece = p.addShape(8, 8, 2);
  p.getShape(sPiece)->setState(0, 0, 0, voxel_c::VX_FILLED);
  p.getShape(sPiece)->setState(5, 5, 0, voxel_c::VX_FILLED);
  unsigned int sRes = p.addShape(8, 8, 2);
  p.getShape(sRes)->setState(0, 0, 0, voxel_c::VX_FILLED);
  p.getShape(sRes)->setState(7, 1, 0, voxel_c::VX_FILLED);
  problem_c * pr = p.getProblem(p.addProblem());
  pr->setResultId(sRes);
  pr->setShapeMinimum(sPiece, 1);
  pr->setShapeMaximum(sPiece, 1);
  solverOptions_t opts;
  opts.disassemble = false;
  solverSession_c sess(makeSolverSpec(*pr), opts);
  sess.start();
  pr->setAssembler(std::unique_ptr<assembler_c>());
  while (auto r = sess.pop())
    pr->addSolution(r->assembly.release());
  sess.join();
  pr->finishedSolving();
  std::ostringstream out;
  p.save(out);
  return out.str();
}

std::array<int64_t, 4> quatMul(const std::array<int64_t, 4> & a, const std::array<int64_t, 4> & b) {
  return { a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
           a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
           a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1],
           a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0] };
}

std::unique_ptr<puzzle_c> loadText(const std::string & text) {
  std::istringstream in(text);
  return puzzle_c::load(in);
}

std::string assemblerState(const puzzle_c & p) {
  auto a = p.getGridType()->findAssembler(makeSolverSpec(*p.getProblem(0)), solverSettings_t{});
  a->createMatrix(false);
  return a->saveState().first;
}

}

TEST_CASE("sphere turns: a file's quaternion counts as the piece's own turn", "[spheres][sphereturns][v3]") {
  const std::string text = spreadPuzzleV3();
  const auto qAt = text.find(" rot=\"") + 2;   // npos + 2 is never a position
  REQUIRE(qAt + 4 < text.size());
  const auto qEnd = text.find('"', qAt + 4);
  std::array<int64_t, 4> q{};
  std::istringstream(text.substr(qAt + 4, qEnd - qAt - 4)) >> q[0] >> q[1] >> q[2] >> q[3];
  auto withQ = [&](const std::string & s) {
    return text.substr(0, qAt + 4) + s + text.substr(qEnd);
  };

  auto orig = loadText(text);
  const trans_t t0 = orig->getProblem(0)->getSavedSolution(0)->getAssembly()->getTransformation(0);
  const sphereTurn_t turn0 = orig->getGridType()->sphereTurnOf(t0);

  SECTION("another quaternion with the same image of the piece is read as its own turn") {
    /* the piece is a line along (1, 1, 0): a turn about that line first
     * changes no ball */
    auto r = quatMul(q, { 1, 1, 1, 0 });
    int64_t g = 0;
    for (int64_t c : r)
      g = std::gcd(g, c);
    for (auto & c : r)
      c /= g;
    if (r[0] < 0 || (r[0] == 0 && (r[1] < 0 || (r[1] == 0 && (r[2] < 0 || (r[2] == 0 && r[3] < 0))))))
      for (auto & c : r)
        c = -c;
    std::ostringstream s;
    s << r[0] << ' ' << r[1] << ' ' << r[2] << ' ' << r[3];
    auto back = loadText(withQ(s.str()));
    const trans_t t = back->getProblem(0)->getSavedSolution(0)->getAssembly()->getTransformation(0);
    CHECK(back->getGridType()->sphereTurnOf(t) == turn0);
    CHECK(back->getGridType()->sphereTurnCount() == orig->getGridType()->sphereTurnCount());
  }
  SECTION("a quaternion that is no turn of the piece is refused") {
    CHECK_THROWS(loadText(withQ("4 1 0 0")));
  }
  SECTION("a huge quaternion is refused, not overflowed") {
    CHECK_THROWS(loadText(withQ("2000000001 1 0 0")));
    CHECK_THROWS(loadText(withQ("1099511627775 1 0 0")));
  }
}

TEST_CASE("sphere turns: the saved search state does not depend on the turns' numbers",
          "[spheres][sphereturns][v3]") {
  const std::string text = spreadPuzzleV3();
  auto a = loadText(text);
  auto b = loadText(text);
  /* b numbers its turns otherwise: another shape's turns come first */
  const std::vector<vec3> other{ { 0, 0, 0 }, { 7, 1, 0 }, { 8, 2, 2 } };
  for (const auto & t : sphereShapeTurns(other, false))
    b->getGridType()->registerSphereTurn(t);
  REQUIRE(b->getGridType()->sphereTurnCount() > a->getGridType()->sphereTurnCount());
  CHECK(assemblerState(*a) == assemblerState(*b));
}

TEST_CASE("sphere turns: the complete check keeps to the colour rules", "[spheres][sphereturns]") {
  /* a result of 4 balls, red at one end and blue at the other, red only on
   * red and blue only on blue; piece X: a red ball and a plain one, piece
   * Y: two plain balls. 3 assemblies, 2 when turned copies are removed
   * (worked out by hand in the review of PR 14). Without the colour rules
   * the complete check took an image that puts red on blue for an assembly
   * and kept 1 */
  const std::string text =
      "<?xml version=\"1.0\"?><puzzle version=\"2\"><gridType type=\"2\"/>"
      "<colors><color red=\"255\" green=\"0\" blue=\"0\"/><color red=\"0\" green=\"0\" blue=\"255\"/></colors><shapes>"
      "<voxel x=\"4\" y=\"4\" z=\"1\" type=\"0\">#2____#____#____#1</voxel>"
      "<voxel x=\"2\" y=\"2\" z=\"1\" type=\"0\">#1__#</voxel><voxel x=\"2\" y=\"2\" z=\"1\" type=\"0\">#__#</voxel>"
      "</shapes><problems><problem><shapes><shape id=\"1\" count=\"1\"/><shape id=\"2\" count=\"1\"/></shapes>"
      "<result id=\"0\"/><bitmap><pair piece=\"0\" result=\"0\"/><pair piece=\"1\" result=\"1\"/></bitmap>"
      "</problem></problems><comment/></puzzle>";
  std::istringstream in(text);
  auto p = puzzle_c::load(in);
  for (bool complete : { false, true }) {
    INFO("complete " << complete);
    solverOptions_t opts;
    opts.disassemble = false;
    opts.countOnly = true;
    opts.completeRotations = complete;
    solverSession_c sess(makeSolverSpec(*p->getProblem(0)), opts);
    sess.start();
    while (auto r = sess.pop()) {}
    sess.join();
    CHECK(sess.assembliesFound() == (complete ? 2u : 3u));
  }
}

TEST_CASE("C4: BallRoom counts stay 2, 1, 3 and stay v2-compatible", "[spheres][sphereturns]") {
  auto p = puzzle_c::load("examples/BallRoom.xmpuzzle");
  REQUIRE(p->getNumberOfProblems() == 3);
  const unsigned int expected[3] = { 2, 1, 3 };
  for (unsigned int i = 0; i < 3; i++) {
    problem_c * pr = p->getProblem(i);
    pr->removeAllSolutions();
    solverOptions_t opts;
    opts.disassemble = false;
    solverSession_c sess(makeSolverSpec(*pr), opts);
    sess.start();
    pr->setAssembler(std::unique_ptr<assembler_c>());
    while (auto r = sess.pop())
      pr->addSolution(r->assembly.release());
    sess.join();
    pr->finishedSolving();
    CHECK(pr->getNumberOfSavedSolutions() == expected[i]);
  }
  CHECK_FALSE(p->needsV3());
}
