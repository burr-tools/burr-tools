/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "sphereturns.h"

#include "shape.h"
#include "solverspec.h"
#include "../assembly.h"
#include "../bt_assert.h"
#include "../gridtype.h"
#include "../voxel.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <stdexcept>

using BurrTools::Maths::Vector;

namespace {

using v3 = BurrTools::Maths::Vector<int64_t>;

int64_t dot(const v3 & a, const v3 & b) { return a.x() * b.x() + a.y() * b.y() + a.z() * b.z(); }

v3 cross(const v3 & a, const v3 & b) {
  return { a.y() * b.z() - a.z() * b.y(), a.z() * b.x() - a.x() * b.z(), a.x() * b.y() - a.y() * b.x() };
}

bool isZero(const v3 & a) { return a.x() == 0 && a.y() == 0 && a.z() == 0; }

int64_t gcd64(int64_t a, int64_t b) { return std::gcd(a < 0 ? -a : a, b < 0 ? -b : b); }

/* the packing vectors (integer, even sum) of squared length n */
std::vector<v3> packingVectors(int64_t n) {
  std::vector<v3> out;
  const int64_t r = static_cast<int64_t>(std::sqrt(static_cast<double>(n))) + 1;
  for (int64_t x = -r; x <= r; x++)
    for (int64_t y = -r; y <= r; y++) {
      const int64_t rest = n - x * x - y * y;
      if (rest < 0)
        continue;
      int64_t z = static_cast<int64_t>(std::llround(std::sqrt(static_cast<double>(rest))));
      while (z * z > rest) z--;
      while ((z + 1) * (z + 1) <= rest) z++;
      if (z * z != rest)
        continue;
      for (int64_t s : { z, -z }) {
        const v3 v{ x, y, s };
        if (onSpherePacking(v))
          out.push_back(v);
        if (z == 0)
          break;
      }
    }
  return out;
}

/* a rational 3x3 matrix m / den, reduced */
struct ratMat {
  int64_t m[9];
  int64_t den;

  void reduce() {
    if (den < 0) {
      den = -den;
      for (int64_t & e : m) e = -e;
    }
    int64_t g = den;
    for (int64_t e : m) g = gcd64(g, e);
    if (g > 1) {
      den /= g;
      for (int64_t & e : m) e /= g;
    }
  }

  /* m v / den, if integer */
  std::optional<v3> apply(const v3 & v) const {
    const int64_t x = m[0] * v.x() + m[1] * v.y() + m[2] * v.z();
    const int64_t y = m[3] * v.x() + m[4] * v.y() + m[5] * v.z();
    const int64_t z = m[6] * v.x() + m[7] * v.y() + m[8] * v.z();
    if (x % den != 0 || y % den != 0 || z % den != 0)
      return std::nullopt;
    return v3{ x / den, y / den, z / den };
  }
};

/* the rotation taking a to a2, b to b2 and a x b to a2 x b2 (a, b not
 * parallel; |a| = |a2|, |b| = |b2|, a.b = a2.b2): [a2 b2 c2] adj([a b c]) / det */
ratMat rotationFromPairs(const v3 & a, const v3 & b, const v3 & a2, const v3 & b2) {
  const v3 c = cross(a, b), c2 = cross(a2, b2);
  // columns of M = a, b, c; M^-1 = adj(M) / det(M), adj rows = the cross
  // products of M's columns
  const v3 r0 = cross(b, c), r1 = cross(c, a), r2 = cross(a, b);
  const int64_t det = dot(a, r0);
  ratMat out;
  const v3 cols[3] = { a2, b2, c2 };
  const v3 rows[3] = { r0, r1, r2 };
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) {
      // (M' adj(M))_ij = sum_k M'_ik adj_kj, M'_ik = cols[k][i], adj_kj = rows[k][j]
      int64_t s = 0;
      for (int k = 0; k < 3; k++)
        s += cols[k][i] * rows[k][j];
      out.m[i * 3 + j] = s;
    }
  out.den = det;
  out.reduce();
  return out;
}

/* the half-turn about u: (2 u u^T - |u|^2 I) / |u|^2 */
ratMat halfTurn(const v3 & u) {
  const int64_t n = dot(u, u);
  ratMat out;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      out.m[i * 3 + j] = 2 * u[i] * u[j] - (i == j ? n : 0);
  out.den = n;
  out.reduce();
  return out;
}

bool validFor(const ratMat & r, const std::vector<v3> & diffs) {
  for (const v3 & d : diffs) {
    const auto t = r.apply(d);
    if (!t || !onSpherePacking(*t))
      return false;
  }
  return true;
}

} // namespace

void sphereTurn_t::matrix(int64_t m[9], int64_t & den) const {
  const int64_t w = q[0], x = q[1], y = q[2], z = q[3];
  den = w * w + x * x + y * y + z * z;
  m[0] = w * w + x * x - y * y - z * z;
  m[1] = 2 * (x * y - w * z);
  m[2] = 2 * (x * z + w * y);
  m[3] = 2 * (x * y + w * z);
  m[4] = w * w - x * x + y * y - z * z;
  m[5] = 2 * (y * z - w * x);
  m[6] = 2 * (x * z - w * y);
  m[7] = 2 * (y * z + w * x);
  m[8] = w * w - x * x - y * y + z * z;
  if (mirror)
    for (int i = 0; i < 9; i++) m[i] = -m[i];
}

std::optional<v3> sphereTurn_t::apply(const v3 & v) const {
  ratMat r;
  matrix(r.m, r.den);
  return r.apply(v);
}

sphereTurn_t sphereTurn_t::fromMatrix(const int64_t min[9], int64_t den) {
  if (den == 0)
    throw std::invalid_argument("sphereTurn_t::fromMatrix: denominator 0");
  ratMat r;
  std::copy(min, min + 9, r.m);
  r.den = den;
  r.reduce();
  const int64_t * m = r.m;
  const int64_t d = r.den;
  // det(m) / d^3 is +1 or -1; its sign says whether a reflection is in it
  // (in 128 bits: the minors of arbitrary 64-bit entries overflow 64)
  auto minor = [&](int a, int b, int c, int d) {
    return static_cast<__int128>(m[a]) * m[b] - static_cast<__int128>(m[c]) * m[d];
  };
  const __int128 det = m[0] * minor(4, 8, 5, 7) - m[1] * minor(3, 8, 5, 6) + m[2] * minor(3, 7, 4, 6);
  sphereTurn_t t;
  t.mirror = det < 0;
  int64_t a[9];
  for (int i = 0; i < 9; i++) a[i] = t.mirror ? -m[i] : m[i];

  /* q is proportional to each of these four vectors (each one is q times
   * 4 d times one of q's components); take the one with the largest such
   * component, which is not 0 */
  const int64_t cand[4][4] = {
    { d + a[0] + a[4] + a[8], a[7] - a[5], a[2] - a[6], a[3] - a[1] },
    { a[7] - a[5], d + a[0] - a[4] - a[8], a[1] + a[3], a[2] + a[6] },
    { a[2] - a[6], a[1] + a[3], d - a[0] + a[4] - a[8], a[5] + a[7] },
    { a[3] - a[1], a[2] + a[6], a[5] + a[7], d - a[0] - a[4] + a[8] },
  };
  int best = 0;
  for (int k = 1; k < 4; k++)
    if (cand[k][k] > cand[best][best])
      best = k;
  int64_t g = 0;
  for (int k = 0; k < 4; k++) g = gcd64(g, cand[best][k]);
  if (g == 0)
    throw std::invalid_argument("sphereTurn_t::fromMatrix: not a rotation");
  for (int k = 0; k < 4; k++) t.q[k] = cand[best][k] / g;
  for (int k = 0; k < 4; k++)
    if (t.q[k] != 0) {
      if (t.q[k] < 0)
        for (int64_t & e : t.q) e = -e;
      break;
    }

  // the quaternion's rotation must be the matrix: otherwise it was none
  ratMat back;
  t.matrix(back.m, back.den);
  back.reduce();
  for (int i = 0; i < 9; i++)
    if (static_cast<__int128>(back.m[i]) * d != static_cast<__int128>(m[i]) * back.den)
      throw std::invalid_argument("sphereTurn_t::fromMatrix: not a rotation");
  return t;
}

std::vector<sphereTurn_t> sphereShapeTurns(const std::vector<v3> & ballsIn, bool mirrors) {
  std::vector<v3> balls(ballsIn);
  std::sort(balls.begin(), balls.end());
  balls.erase(std::unique(balls.begin(), balls.end()), balls.end());
  if (balls.empty())
    throw std::invalid_argument("sphereShapeTurns: no ball");
  for (const v3 & b : balls)
    if (!onSpherePacking(b))
      throw std::invalid_argument("sphereShapeTurns: a ball off the packing");

  std::vector<v3> diffs;
  for (size_t i = 1; i < balls.size(); i++)
    diffs.push_back(balls[i] - balls[0]);

  std::set<sphereTurn_t> turns;
  auto add = [&](const ratMat & r) {
    if (validFor(r, diffs))
      turns.insert(sphereTurn_t::fromMatrix(r.m, r.den));
  };

  if (balls.size() == 1) {
    turns.insert(sphereTurn_t{});
  } else {
    /* a: the shortest difference; b: the shortest one not parallel to it.
     * A valid turn takes them to packing vectors of the same lengths and
     * angle, and is fixed by where they go. */
    v3 a{}, b{};
    int64_t la = 0, lb = 0;
    for (size_t i = 0; i < balls.size(); i++)
      for (size_t j = i + 1; j < balls.size(); j++) {
        const v3 d = balls[j] - balls[i];
        const int64_t l = dot(d, d);
        if (la == 0 || l < la) {
          la = l;
          a = d;
        }
      }
    for (size_t i = 0; i < balls.size(); i++)
      for (size_t j = i + 1; j < balls.size(); j++) {
        const v3 d = balls[j] - balls[i];
        if (isZero(cross(a, d)))
          continue;
        const int64_t l = dot(d, d);
        if (lb == 0 || l < lb) {
          lb = l;
          b = d;
        }
      }

    const std::vector<v3> va = packingVectors(la);
    if (lb != 0) {
      const std::vector<v3> vb = packingVectors(lb);
      const int64_t ab = dot(a, b);
      for (const v3 & a2 : va)
        for (const v3 & b2 : vb)
          if (dot(a2, b2) == ab)
            add(rotationFromPairs(a, b, a2, b2));
    } else {
      // on a line: one canonical turn per image direction
      for (const v3 & a2 : va) {
        if (a2 == a) {
          turns.insert(sphereTurn_t{});
        } else if (a2 == -a) {
          // a half-turn about an integer axis perpendicular to a
          int k = 0;
          for (int i = 1; i < 3; i++)
            if (std::llabs(a[i]) < std::llabs(a[k]))
              k = i;
          const v3 e{ k == 0 ? 1 : 0, k == 1 ? 1 : 0, k == 2 ? 1 : 0 };
          add(halfTurn(cross(a, e)));
        } else {
          add(halfTurn(a + a2));
        }
      }
    }
  }

  std::vector<sphereTurn_t> out(turns.begin(), turns.end());
  if (mirrors) {
    const size_t n = out.size();
    for (size_t i = 0; i < n; i++) {
      sphereTurn_t m = out[i];
      m.mirror = true;
      out.push_back(m);
    }
    std::sort(out.begin(), out.end());
  }
  return out;
}

/* =========================================================================
 * sphereProblem_c: per-problem sphere turns and exact duplicate check (C4)
 * ========================================================================= */

namespace {

using CBall = sphereProblem_c::coloredBall_t;

std::vector<CBall> extractColoredBalls(const voxel_c & v) {
  std::vector<CBall> balls;
  for (unsigned int z = 0; z < v.getZ(); z++)
    for (unsigned int y = 0; y < v.getY(); y++)
      for (unsigned int x = 0; x < v.getX(); x++)
        if (!v.isEmpty(x, y, z))
          balls.push_back({ static_cast<int64_t>(x), static_cast<int64_t>(y), static_cast<int64_t>(z),
                            static_cast<uint8_t>(v.getState(x, y, z)),
                            static_cast<uint8_t>(v.getColor(x, y, z)) });
  std::sort(balls.begin(), balls.end());
  return balls;
}

std::vector<CBall> extractColoredBalls(const shape_c & s, const gridType_c & g) {
  std::vector<CBall> balls;
  balls.reserve(s.cells().size());
  for (const auto & e : s.cells()) {
    const auto v = g.cellToVoxel(e.cell);
    balls.push_back({ static_cast<int64_t>(v.x()), static_cast<int64_t>(v.y()), static_cast<int64_t>(v.z()),
                      static_cast<uint8_t>(e.state), static_cast<uint8_t>(e.color) });
  }
  std::sort(balls.begin(), balls.end());
  return balls;
}

std::vector<CBall> normalizeColoredBalls(std::vector<CBall> balls) {
  if (balls.empty())
    return balls;
  std::sort(balls.begin(), balls.end());
  const int64_t x0 = balls[0].x, y0 = balls[0].y, z0 = balls[0].z;
  for (auto & b : balls) {
    b.x -= x0;
    b.y -= y0;
    b.z -= z0;
  }
  return balls;
}

std::vector<Vector<int64_t>> positionsOf(const std::vector<CBall> & balls) {
  std::vector<Vector<int64_t>> pos;
  pos.reserve(balls.size());
  for (const auto & b : balls)
    pos.push_back({ b.x, b.y, b.z });
  return pos;
}

/* p turned about a ball. About the origin of the coordinates a valid turn can
 * take the balls off the packing: whether a turn by thirds keeps them on
 * integers depends on where the shape is. Between two balls it does not. */
std::optional<Vector<int64_t>> turnAbout(const sphereTurn_t & r, const Vector<int64_t> & centre, const Vector<int64_t> & p) {
  const auto m = r.apply(p - centre);
  if (!m || !onSpherePacking(*m))
    return std::nullopt;
  return *m + centre;
}

/* the balls turned about the first one */
std::optional<std::vector<CBall>> applyTurnToBalls(const sphereTurn_t & r, const std::vector<CBall> & balls) {
  std::vector<CBall> out;
  out.reserve(balls.size());
  for (const auto & b : balls) {
    const auto m = turnAbout(r, { balls[0].x, balls[0].y, balls[0].z }, { b.x, b.y, b.z });
    if (!m)
      return std::nullopt;
    out.push_back({ m->x(), m->y(), m->z(), b.state, b.color });
  }
  std::sort(out.begin(), out.end());
  return out;
}

} // namespace

sphereProblem_c::sphereProblem_c(const solverSpec_t & spec, bool rangeSymBreaker)
  : grid_(spec.getGridType()) {
  const voxel_c * res = spec.getResultShape();
  resultBalls_ = extractColoredBalls(*res);
  colorAllowed_.assign(64 * 64, false);
  const unsigned int colours = std::min(spec.colorNumber(), 63u);
  for (unsigned int p = 0; p <= colours; p++)
    for (unsigned int r = 0; r <= colours; r++)
      colorAllowed_[p * 64 + r] = spec.placementAllowed(p, r);
  for (const auto & b : resultBalls_)
    resultColor_[{ b.x, b.y, b.z }] = b.color;

  // 1. Exact result symmetry group (including mirrors)
  resultSyms_.push_back({ sphereTurn_t{}, { 0, 0, 0 } });
  if (!resultBalls_.empty()) {
    const auto rTurns = sphereShapeTurns(positionsOf(resultBalls_), /*mirrors=*/true);
    for (const auto & r : rTurns) {
      if (r == sphereTurn_t{})
        continue;
      const auto mapped = applyTurnToBalls(r, resultBalls_);
      if (!mapped)
        continue;
      const Vector<int64_t> shift{
        resultBalls_[0].x - (*mapped)[0].x,
        resultBalls_[0].y - (*mapped)[0].y,
        resultBalls_[0].z - (*mapped)[0].z
      };
      if (!onSpherePacking(shift))
        continue;
      bool match = true;
      for (size_t i = 0; i < resultBalls_.size(); i++) {
        if ((*mapped)[i].x + shift.x() != resultBalls_[i].x ||
            (*mapped)[i].y + shift.y() != resultBalls_[i].y ||
            (*mapped)[i].z + shift.z() != resultBalls_[i].z ||
            (*mapped)[i].state != resultBalls_[i].state ||
            (*mapped)[i].color != resultBalls_[i].color) {
          match = false;
          break;
        }
      }
      if (match)
        resultSyms_.push_back({ r, shift });
    }
  }

  // 2. Per-part valid proper turns, registered on gridType_c
  const unsigned int nParts = spec.getNumberOfParts();
  parts_.resize(nParts);
  bool hasRanges = false;
  for (unsigned int pc = 0; pc < nParts; pc++) {
    const voxel_c * pv = spec.getPartShape(pc);
    partInfo_t & pi = parts_[pc];
    pi.baseBalls = extractColoredBalls(*pv);
    pi.baseHotspot = { pv->getHx(), pv->getHy(), pv->getHz() };
    pi.minCount = spec.getPartMinimum(pc);
    pi.maxCount = spec.getPartMaximum(pc);
    if (pi.minCount != pi.maxCount)
      hasRanges = true;

    const shape_c partShape = shape_c::fromVoxel(*pv);
    if (!partShape.empty()) {
      pi.firstBall = grid_->cellToVoxel(partShape.cells().front().cell);
      const auto pTurns = sphereShapeTurns(positionsOf(pi.baseBalls), /*mirrors=*/false);
      /* in the order of the turns themselves (sphereShapeTurns sorts
       * them), not of their numbers: those depend on what the puzzle
       * registered before, and the matrix, its rows and the saved search
       * state must not */
      pi.turns.reserve(pTurns.size());
      for (const auto & t : pTurns) {
        const trans_t n = grid_->registerSphereTurn(t);
        if (std::find(pi.turns.begin(), pi.turns.end(), n) == pi.turns.end()) {
          pi.turns.push_back(n);
          pi.turnInfo.emplace(n, std::make_pair(grid_->sphereTurnOf(n),
                                                grid_->sphereTransformOffset(pi.baseHotspot - pi.firstBall, n)));
        }
      }
    }
  }

  // 3. Mirror partners between parts (including self-mirroring)
  std::vector<std::set<std::vector<CBall>>> normOrients(nParts);
  for (unsigned int pc = 0; pc < nParts; pc++) {
    for (trans_t t : parts_[pc].turns) {
      const auto mapped = applyTurnToBalls(grid_->sphereTurnOf(t), parts_[pc].baseBalls);
      if (mapped)
        normOrients[pc].insert(normalizeColoredBalls(*mapped));
    }
  }
  for (unsigned int i = 0; i < nParts; i++) {
    std::vector<CBall> mirrored = parts_[i].baseBalls;
    for (auto & b : mirrored) {
      b.x = -b.x;
      b.y = -b.y;
      b.z = -b.z;
    }
    const auto normMir = normalizeColoredBalls(std::move(mirrored));
    if (normOrients[i].count(normMir)) {
      parts_[i].mirrorPartner = i;
      continue;
    }
    for (unsigned int j = 0; j < nParts; j++) {
      if (j != i && parts_[j].baseBalls.size() == parts_[i].baseBalls.size() &&
          normOrients[j].count(normMir)) {
        parts_[i].mirrorPartner = j;
        break;
      }
    }
  }

  // 4. Symmetry breaker shape selection (only when result has symmetries)
  if (resultSyms_.size() > 1 && (!hasRanges || rangeSymBreaker)) {
    unsigned int bestOverlap = 0xFFFFFFFF;
    for (unsigned int i = 0; i < nParts; i++) {
      if (parts_[i].minCount != 1 || parts_[i].maxCount != 1)
        continue;
      const auto normBase = normalizeColoredBalls(parts_[i].baseBalls);
      unsigned int overlap = 0;
      for (const auto & op : resultSyms_) {
        if (op.turn.mirror)
          continue;
        const auto mapped = applyTurnToBalls(op.turn, parts_[i].baseBalls);
        if (mapped && normalizeColoredBalls(*mapped) == normBase)
          overlap++;
      }
      if (symBreakerShape_ == 0xFFFFFFFF || overlap < bestOverlap) {
        bestOverlap = overlap;
        symBreakerShape_ = i;
      }
    }
  }
}

void sphereProblem_c::noteBreakerOrient(const shape_c & rotShape) {
  keptBreakerOrients_.insert(normalizeColoredBalls(extractColoredBalls(rotShape, *grid_)));
}

bool sphereProblem_c::applyResultTurn(const sphereTurn_t & r, shape_c & s) const {
  if (s.empty())
    return true;
  auto cells = s.cells();
  const auto v0 = grid_->cellToVoxel(cells[0].cell);
  for (auto & e : cells) {
    const auto v = grid_->cellToVoxel(e.cell);
    const auto m = r.apply({ v.x() - v0.x(), v.y() - v0.y(), v.z() - v0.z() });
    if (!m || !onSpherePacking(*m))
      return false;
    auto addr = grid_->voxelToCell({ static_cast<int>(m->x()), static_cast<int>(m->y()), static_cast<int>(m->z()) });
    if (!addr)
      return false;
    e.cell = *addr;
  }
  s = shape_c(std::move(cells));
  return true;
}

bool sphereProblem_c::isDuplicate(const assembly_c & assm, bool complete) const {
  if (!complete && resultSyms_.size() <= 1)
    return false;

  const unsigned int nParts = static_cast<unsigned int>(parts_.size());
  using PartPieces = std::vector<std::vector<CBall>>;
  std::vector<PartPieces> worldByPart(nParts);

  unsigned int pIdx = 0;
  for (unsigned int pc = 0; pc < nParts; pc++) {
    const partInfo_t & pi = parts_[pc];
    for (unsigned int copy = 0; copy < pi.maxCount; copy++, pIdx++) {
      if (!assm.isPlaced(pIdx))
        continue;
      const trans_t t = assm.getTransformation(pIdx);
      const auto ti = pi.turnInfo.find(t);
      const sphereTurn_t st = ti != pi.turnInfo.end() ? ti->second.first : grid_->sphereTurnOf(t);
      const Vector<int> hotOff = ti != pi.turnInfo.end() ? ti->second.second
                                                         : grid_->sphereTransformOffset(pi.baseHotspot - pi.firstBall, t);
      const int64_t dx = static_cast<int64_t>(assm.getX(pIdx)) - hotOff.x();
      const int64_t dy = static_cast<int64_t>(assm.getY(pIdx)) - hotOff.y();
      const int64_t dz = static_cast<int64_t>(assm.getZ(pIdx)) - hotOff.z();

      std::vector<CBall> w;
      w.reserve(pi.baseBalls.size());
      for (const auto & b : pi.baseBalls) {
        const auto m = st.apply({ b.x - pi.firstBall.x(), b.y - pi.firstBall.y(), b.z - pi.firstBall.z() });
        if (!m)
          return false;
        w.push_back({ m->x() + dx, m->y() + dy, m->z() + dz, b.state, b.color });
      }
      std::sort(w.begin(), w.end());
      worldByPart[pc].push_back(std::move(w));
    }
    std::sort(worldByPart[pc].begin(), worldByPart[pc].end());
  }

  // an operation turns about the centre and then shifts
  auto checkOps = [&](const std::vector<symOp_t> & ops, const Vector<int64_t> & centre) -> bool {
    std::vector<PartPieces> mappedByPart(nParts);
    for (const auto & op : ops) {
      if (op.turn == sphereTurn_t{} && op.shift.x() == 0 && op.shift.y() == 0 && op.shift.z() == 0)
        continue;
      for (auto & mp : mappedByPart)
        mp.clear();

      bool valid = true;
      for (unsigned int pc = 0; pc < nParts && valid; pc++) {
        if (worldByPart[pc].empty())
          continue;
        const unsigned int dstPart = op.turn.mirror ? parts_[pc].mirrorPartner : pc;
        if (dstPart == 0xFFFFFFFF) {
          valid = false;
          break;
        }
        for (const auto & w : worldByPart[pc]) {
          std::vector<CBall> mw;
          mw.reserve(w.size());
          for (const auto & b : w) {
            const auto m = turnAbout(op.turn, centre, { b.x, b.y, b.z });
            if (!m) {
              valid = false;
              break;
            }
            const std::array<int64_t, 3> at{ m->x() + op.shift.x(), m->y() + op.shift.y(), m->z() + op.shift.z() };
            /* an image that breaks a colour rule is no assembly, and so
             * no reason to drop this one (the complete operations look at
             * the cells only) */
            const auto rc = resultColor_.find(at);
            if (rc == resultColor_.end() || !colorAllowed_[b.color * 64u + rc->second]) {
              valid = false;
              break;
            }
            mw.push_back({ at[0], at[1], at[2], b.state, b.color });
          }
          if (!valid)
            break;
          std::sort(mw.begin(), mw.end());
          mappedByPart[dstPart].push_back(std::move(mw));
        }
      }
      if (!valid)
        continue;

      if (op.turn.mirror) {
        for (unsigned int pc = 0; pc < nParts; pc++) {
          const size_t cnt = mappedByPart[pc].size();
          if (cnt < parts_[pc].minCount || cnt > parts_[pc].maxCount) {
            valid = false;
            break;
          }
        }
        if (!valid)
          continue;
      }

      if (symBreakerShape_ != 0xFFFFFFFF) {
        if (mappedByPart[symBreakerShape_].empty())
          continue;
        const auto norm = normalizeColoredBalls(mappedByPart[symBreakerShape_][0]);
        if (!keptBreakerOrients_.count(norm))
          continue;
      }

      for (unsigned int pc = 0; pc < nParts; pc++)
        std::sort(mappedByPart[pc].begin(), mappedByPart[pc].end());

      if (mappedByPart < worldByPart)
        return true;
    }
    return false;
  };

  if (!complete)
    return checkOps(resultSyms_, { resultBalls_[0].x, resultBalls_[0].y, resultBalls_[0].z });

  std::vector<Vector<int64_t>> filled;
  for (const auto & pp : worldByPart)
    for (const auto & w : pp)
      for (const auto & b : w)
        filled.push_back({ b.x, b.y, b.z });
  if (filled.empty())
    return false;
  std::sort(filled.begin(), filled.end());
  return checkOps(*completeOps(filled), filled[0]);
}

std::shared_ptr<const std::vector<sphereProblem_c::symOp_t>> sphereProblem_c::completeOps(const std::vector<Vector<int64_t>> & filled) const {
  {
    std::lock_guard<std::mutex> lock(opsMtx_);
    if (auto it = opsCache_.find(filled); it != opsCache_.end())
      return it->second;
  }

  std::set<std::array<int64_t, 3>> resAllowed, resFixed;
  for (const auto & b : resultBalls_) {
    resAllowed.insert({ b.x, b.y, b.z });
    if (b.state == voxel_c::VX_FILLED)
      resFixed.insert({ b.x, b.y, b.z });
  }

  auto completeOps = std::make_shared<std::vector<symOp_t>>();
  const auto fTurns = sphereShapeTurns(filled, /*mirrors=*/true);
  for (const auto & r : fTurns) {
    std::vector<Vector<int64_t>> mf;
    mf.reserve(filled.size());
    bool ok = true;
    for (const auto & p : filled) {
      const auto m = turnAbout(r, filled[0], p);
      if (!m) {
        ok = false;
        break;
      }
      mf.push_back(*m);
    }
    if (!ok)
      continue;
    std::sort(mf.begin(), mf.end());
    for (const auto & rb : resultBalls_) {
      const Vector<int64_t> sh{ rb.x - mf[0].x(), rb.y - mf[0].y(), rb.z - mf[0].z() };
      if (!onSpherePacking(sh))
        continue;
      bool fits = true;
      size_t fixedCovered = 0;
      for (const auto & p : mf) {
        const std::array<int64_t, 3> q{ p.x() + sh.x(), p.y() + sh.y(), p.z() + sh.z() };
        if (!resAllowed.count(q)) {
          fits = false;
          break;
        }
        if (resFixed.count(q))
          fixedCovered++;
      }
      if (fits && fixedCovered == resFixed.size())
        completeOps->push_back({ r, sh });
    }
  }
  std::lock_guard<std::mutex> lock(opsMtx_);
  if (opsCache_.size() < kMaxCachedOps)
    opsCache_.emplace(filled, completeOps);
  return completeOps;
}
