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
#include "symmetries_cylinder.h"

#include "bt_assert.h"
#include "gridtype.h"
#include "voxel.h"

#include <algorithm>
#include <memory>

symmetries_cylinder_c::symmetries_cylinder_c(const cylinderGrid_t & g) : grid(g), n(g.transformations()) {

  const unsigned int N = grid.sectors;

  inverse.resize(n);
  for (unsigned int r = 0; r < n; r++) {
    trans_t inv = 0;
    while (grid.product(r, inv) != 0) inv++;
    inverse[r] = inv;
  }

  // step N first: without any turn about the axis, so the trivial group is group 0
  for (unsigned int step = N; step > 0; step--) {
    if (N % step) continue;

    /* the group with the turns of the kinds (quarters) at the offsets */
    auto add = [&](std::initializer_list<std::pair<unsigned int, unsigned int>> kinds) {
      std::vector<trans_t> turns;
      for (unsigned int a = 0; a < N; a += step) {
        turns.push_back((trans_t)a);
        for (const auto & [quarter, offset] : kinds)
          turns.push_back((trans_t)(quarter * N + (offset + a) % N));
      }
      addGroup(turns);
    };

    add({});
    for (unsigned int a = 0; a < step; a++) {
      add({{1, a}});
      add({{2, a}});
      // twice a turn that keeps the sectors' order is a turn about the axis
      if (2 * a % step == 0) {
        add({{3, a}});
        // all kinds: two of them give the third
        for (unsigned int b = 0; b < step; b++)
          add({{1, b}, {2, (a + b) % step}, {3, a}});
      }
    }
  }

  bt_assert(groups.size() < symmetryInvalid());
}

void symmetries_cylinder_c::addGroup(const std::vector<trans_t> & turns) {

  group_s g;
  g.turns.resize(n);
  for (trans_t t : turns) g.turns[t] = true;

  // the group of the shape turned by r is r^-1, t, r for every t
  g.conjugates.resize(n);
  for (unsigned int r = 0; r < n; r++) {
    for (trans_t t : turns)
      g.conjugates[grid.product(grid.product(inverse[r], t), r)] = true;
  }

  // first a symmetry and then t gives the orientation t
  g.minimal.resize(n);
  for (unsigned int t = 0; t < n; t++) {
    trans_t m = (trans_t)t;
    for (trans_t s : turns) m = std::min(m, grid.product(s, t));
    g.minimal[t] = m;
  }

  byTurns.emplace(g.turns, (symmetries_t)groups.size());
  groups.push_back(std::move(g));
}

bool symmetries_cylinder_c::symmetrieContainsTransformation(symmetries_t s, unsigned int t) const {
  bt_assert(s < groups.size() && t < n);
  return groups[s].turns[t];
}

bool symmetries_cylinder_c::isTransformationUnique(symmetries_t s, unsigned int t) const {
  bt_assert(s < groups.size() && t < n);
  return groups[s].minimal[t] == t;
}

trans_t symmetries_cylinder_c::minimizeTransformation(symmetries_t s, trans_t trans) const {
  bt_assert(s < groups.size() && trans < n);
  return groups[s].minimal[trans];
}

unsigned int symmetries_cylinder_c::countSymmetryIntersection(symmetries_t resultSym, symmetries_t s2) const {
  bt_assert(resultSym < groups.size() && s2 < groups.size());
  unsigned int count = 0;
  for (unsigned int t = 0; t < n; t++)
    count += groups[resultSym].conjugates[t] && groups[s2].turns[t];
  return count;
}

bool symmetries_cylinder_c::symmetriesLeft(symmetries_t resultSym, symmetries_t s2) const {
  bt_assert(resultSym < groups.size() && s2 < groups.size());
  for (unsigned int t = 1; t < n; t++)
    if (groups[resultSym].turns[t] && groups[s2].conjugates[t]) return true;
  return false;
}

bool symmetries_cylinder_c::symmetryContainsMirror(symmetries_t s) const {
  bt_assert(s < groups.size());
  const set_t & t = groups[s].turns;
  return std::find(t.begin() + grid.rotations(), t.end(), true) != t.end();
}

symmetries_cylinder_c::set_t symmetries_cylinder_c::selfSet(const voxel_c * pp) const {
  set_t s(n);
  s[0] = true;
  for (unsigned int t = 1; t < n; t++) {
    std::unique_ptr<voxel_c> v(pp->getGridType()->getVoxel(pp));
    s[t] = v->transform(t) && pp->identicalInBB(v.get());
  }
  return s;
}

bool symmetries_cylinder_c::symmetryKnown(const voxel_c * pp) const {
  return byTurns.count(selfSet(pp)) != 0;
}

symmetries_t symmetries_cylinder_c::calculateSymmetry(const voxel_c * pp) const {
  bt_assert(pp);
  const auto it = byTurns.find(selfSet(pp));
  if (it == byTurns.end())
    bt_te("symmetries_cylinder_c::calculateSymmetry: the shape's symmetries are no group");
  return it->second;
}
