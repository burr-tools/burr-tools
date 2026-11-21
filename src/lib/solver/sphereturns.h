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
#ifndef __SOLVER_SPHERETURNS_H__
#define __SOLVER_SPHERETURNS_H__

/* The valid turns of a shape of spheres, computed per shape (step C4 of
 * design/2026-11-19-ng-merge-plan.md, section 5.8).
 *
 * BurrTools puts a sphere on every (x, y, z) with x + y + z even, the
 * face-centred cubic packing. A turn of a shape is valid when every ball
 * lands on the packing again (after a translation that keeps the packing).
 * Over all shapes there are infinitely many such turns, so there is no
 * fixed list: today's 120 (tabs_2) are exactly the rotations that take two
 * non-parallel pairs of touching balls to touching pairs, complete for
 * pieces of touching balls that do not lie on a line and not for spread
 * pieces.
 *
 * Every valid turn is a rational rotation, written as a primitive integer
 * quaternion q (the rotation v -> q v q* / |q|^2; sign: the first nonzero
 * component positive) and a mirror flag (the turn then composed with the
 * point reflection v -> -v, which keeps the packing).
 *
 * Everything here is exact integer arithmetic.
 */

#include "../maths/algebra.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

/* A turn of the sphere packing: a rational rotation, optionally followed by
 * the point reflection. */
struct sphereTurn_t {
  std::array<int64_t, 4> q{ 1, 0, 0, 0 };  // w, x, y, z; primitive, sign rule
  bool mirror = false;

  constexpr bool operator==(const sphereTurn_t &) const = default;
  constexpr auto operator<=>(const sphereTurn_t &) const = default;

  /* the matrix as integers over a common denominator: m / den */
  void matrix(int64_t m[9], int64_t & den) const;

  /* v turned, or nothing when it does not land on integers */
  std::optional<BurrTools::Maths::Vector<int64_t>> apply(const BurrTools::Maths::Vector<int64_t> & v) const;

  /* the turn of the integer matrix m / den (a rotation, or a rotation
   * times -1 with mirror); throws when m / den is no such matrix */
  static sphereTurn_t fromMatrix(const int64_t m[9], int64_t den);
};

/* Is v a vector of the packing (integer, even coordinate sum)? */
inline bool onSpherePacking(const BurrTools::Maths::Vector<int64_t> & v) {
  return ((v.x() + v.y() + v.z()) & 1) == 0;
}

/* Every valid turn of the shape (ball positions on the packing, at least
 * one), mirrors included when `mirrors`; each turn once, sorted. Two turns
 * that give the same image are both listed when they differ (a shape with
 * symmetry has several turns per image).
 *
 * A shape on a line has infinitely many valid turns (any rotation about
 * the line); it gets one canonical turn per image direction instead: the
 * half-turn about d + d' that takes the line's direction d to d', or for
 * d' = -d a half-turn about an integer axis perpendicular to d. A single
 * ball gets the identity (and, with mirrors, the point reflection).
 */
std::vector<sphereTurn_t> sphereShapeTurns(const std::vector<BurrTools::Maths::Vector<int64_t>> & balls, bool mirrors);

#endif
