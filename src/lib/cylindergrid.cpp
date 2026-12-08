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
#include "cylindergrid.h"

#include "bt_assert.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

const char * cylinderGrid_t::problem(void) const {
  if (sectors < minSectors || sectors > maxSectors)
    return "a cylinder has 2 to 96 sectors";
  if (radii.size() < 2 || radii.size() > maxRings + 1)
    return "a cylinder has 1 to 16 rings";
  if (!(radii[0] >= 0))
    return "the inner radius of a cylinder can not be negative";
  for (size_t i = 0; i < radii.size(); i++)
    if (!std::isfinite(radii[i]) || (i > 0 && !(radii[i] > radii[i-1])))
      return "the radii of a cylinder have to grow from ring to ring";
  /* the sweeps square the radii and take anything thinner than a part of
   * the outer radius for touching (cylinderSweeps_c) */
  if (radii.back() > maxRadius || radii.back() < minOuterRadius)
    return "the outer radius of a cylinder is 0.001 to 10000 layers";
  for (size_t i = 1; i < radii.size(); i++)
    if (radii[i] - radii[i-1] < minRingWidth * radii.back())
      return "a ring of a cylinder is at least a millionth of the outer radius wide";
  return nullptr;
}

trans_t cylinderGrid_t::product(trans_t t1, trans_t t2) const {
  bt_assert(t1 < transformations() && t2 < transformations());

  const bool sec = turnReversesSectors(t1) != turnReversesSectors(t2);
  const bool lay = turnReversesLayers(t1) != turnReversesLayers(t2);
  const unsigned int quarter = sec ? (lay ? 1 : 2) : (lay ? 3 : 0);

  // where sector 0 ends up is the offset of the product
  return (trans_t)(quarter * sectors + turnSector(t2, turnSector(t1, 0)));
}

void cylinderGrid_t::physicalMatrix(unsigned int turn, double m[9]) const {
  bt_assert(turn < transformations());

  /* reversed, sector s, from s to s+1, goes to a-s, so the angle w goes to a+1-w */
  const bool rev = turnReversesSectors(turn);
  const double w = 2 * std::numbers::pi / sectors * (turn % sectors + (rev ? 1 : 0));
  const double c = std::cos(w), s = std::sin(w);

  m[0] = c;  m[1] = rev ? s : -s;  m[2] = 0;
  m[3] = s;  m[4] = rev ? -c : c;  m[5] = 0;
  m[6] = 0;  m[7] = 0;             m[8] = turnReversesLayers(turn) ? -1 : 1;
}

namespace {

/* lengths below this are rounding: cells that only touch do not meet */
constexpr double kTouch = 1e-9;

/* a cell of one layer in space, its angles counted from the direction of a push, which is x */
struct ringCell_s {

  double from, to;       // angles, to - from <= pi
  double in, out;        // radii

  bool contains(double x, double y) const {
    const double r = std::hypot(x, y);
    if (r <= in || r >= out) return false;
    double w = std::atan2(y, x) - from;
    w -= 2 * std::numbers::pi * std::floor(w / (2 * std::numbers::pi));
    return w < to - from;
  }

  /* the smallest and largest y, or x, of the cell: at its corners, or on
   * the outer arc where it crosses the axis. The y are among heights() */
  bool spans(double w) const {
    w -= from;
    w -= 2 * std::numbers::pi * std::floor(w / (2 * std::numbers::pi));
    return w <= to - from;
  }
  void extent(bool alongY, double & lo, double & hi) const {
    lo = hi = in * (alongY ? std::sin(from) : std::cos(from));
    for (double r : { in, out })
      for (double w : { from, to }) {
        const double v = r * (alongY ? std::sin(w) : std::cos(w));
        lo = std::min(lo, v);
        hi = std::max(hi, v);
      }
    const double half = std::numbers::pi / 2;
    if (spans(alongY ? half : 0)) hi = out;
    if (spans(alongY ? -half : std::numbers::pi)) lo = -out;
  }

  /* the heights y where what a line along x meets of the cell changes */
  void heights(std::vector<double> & h) const {
    for (double r : { in, out }) {
      h.push_back(r * std::sin(from));
      h.push_back(r * std::sin(to));
      h.push_back(r);
      h.push_back(-r);
    }
  }

  /* the part of the line at height y inside the cell, from its first to its last point */
  bool onLine(double y, double & first, double & last) const {
    std::array<double, 6> x;    // sorted
    unsigned int n = 0;
    auto add = [&](double v) {
      unsigned int i = n++;
      for (; i > 0 && x[i-1] > v; i--) x[i] = x[i-1];
      x[i] = v;
    };
    for (double r : { in, out })
      if (r > std::fabs(y)) {
        const double half = std::sqrt(r * r - y * y);
        add(-half);
        add(half);
      }
    for (double w : { from, to })
      if (std::fabs(std::sin(w)) > 1e-12)
        add(y * std::cos(w) / std::sin(w));

    bool any = false;
    for (unsigned int i = 0; i + 1 < n; i++)
      if (x[i+1] - x[i] > kTouch * out && contains((x[i] + x[i+1]) / 2, y)) {
        if (!any) first = x[i];
        last = x[i+1];
        any = true;
      }
    return any;
  }
};

} // namespace

cylinderSweeps_c::cylinderSweeps_c(const cylinderGrid_t & grid) : exits(grid.exits()), table(exits * grid.rings()) {

  const double step = std::numbers::pi / grid.sectors;    // half a sector
  auto cell = [&](int sector, unsigned int ring, unsigned int exit) {
    return ringCell_s{ step * (2 * sector - (int)exit), step * (2 * sector + 2 - (int)exit), grid.radii[ring], grid.radii[ring+1] };
  };

  std::vector<double> h;
  for (unsigned int ring = 0; ring < grid.rings(); ring++)
    for (unsigned int exit = 0; exit < exits; exit++) {
      const ringCell_s a = cell(0, ring, exit);
      double aylo, ayhi, axlo, axhi;
      a.extent(true, aylo, ayhi);
      a.extent(false, axlo, axhi);

      for (unsigned int ring2 = 0; ring2 < grid.rings(); ring2++)
        for (unsigned int s = 0; s < grid.sectors; s++) {
          const ringCell_s b = cell((int)s, ring2, exit);

          /* most pairs never meet: their heights overlap less than the
           * narrowest strip the lines below look at, or b lies wholly behind
           * a's first point (up to rounding, which the margin covers) */
          double bylo, byhi, bxlo, bxhi;
          b.extent(true, bylo, byhi);
          if (std::min(ayhi, byhi) - std::max(aylo, bylo) < kTouch * grid.radii.back())
            continue;
          b.extent(false, bxlo, bxhi);
          if (bxhi + 1e-12 * grid.radii.back() < axlo)
            continue;

          /* Between two of the heights the points where a line along the push
           * enters and leaves the cells move, but never past each other, as
           * the cells do not overlap: one line of each strip tells */
          h.clear();
          a.heights(h);
          b.heights(h);
          std::sort(h.begin(), h.end());

          bool hit = false;
          for (size_t i = 0; i + 1 < h.size() && !hit; i++) {
            if (h[i+1] - h[i] < kTouch * grid.radii.back()) continue;
            const double y = (h[i] + h[i+1]) / 2;
            double a1, a2, b1, b2;
            hit = a.onLine(y, a1, a2) && b.onLine(y, b1, b2) && b2 > a1 + kTouch * grid.radii.back();
          }
          if (hit)
            table[exit + exits * ring].push_back({ (int)s, (int)ring2 });
        }
    }
}
