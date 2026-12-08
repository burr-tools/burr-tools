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
