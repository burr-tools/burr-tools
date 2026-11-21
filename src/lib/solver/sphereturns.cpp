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

#include "../bt_assert.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <stdexcept>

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
