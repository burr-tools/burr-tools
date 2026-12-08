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
#include "movementcache_cylinder.h"

#include "bt_assert.h"
#include "voxel.h"

#include <cstdlib>

static constexpr unsigned int FREE = 32000;

movementCache_cylinder_c::movementCache_cylinder_c(std::shared_ptr<const solverSpec_t> puz, const cylinderGrid_t & g, const cylinderSweeps_c & s)
  : movementCache_c(std::move(puz), 2 + g.sectors), grid(g), sweeps(s) { }

movementKind_e movementCache_cylinder_c::getKind(unsigned int dir) const {
  return dir == 0 ? movementKind_e::Turn : dir == 1 ? movementKind_e::Slide : movementKind_e::Exit;
}

void movementCache_cylinder_c::getDirection(unsigned int dir, int * x, int * y, int * z) {
  bt_assert(dir < numDirections());
  // an exit is no step: its number, from 1, so that the opposite one is its negative
  *x = dir == 0;
  *y = dir >= 2 ? (int)dir - 1 : 0;
  *z = dir == 1;
}

void movementCache_cylinder_c::moCalcValues(const voxel_c * sh1, const voxel_c * sh2, int dx, int angle, int dz, std::span<unsigned int> move) {

  dz += sh1->getHz() - sh2->getHz();

  for (unsigned int & m : move) m = FREE;

  const int lift = (int)sh2->getZ();

  for (int z = 0; z < (int)sh1->getZ(); z++)
    for (int y = 0; y < (int)sh1->getY(); y++)
      for (int x = 0; x < (int)sh1->getX(); x++) {
        if (!sh1->isFilled(x, y, z)) continue;

        // where the cell is in the second shape
        const int z2 = z - dz;
        auto blocked = [&](int sector, int ring, int layer) {
          return sh2->isFilled2(grid.wrap(sector - dx), ring, layer);
        };

        for (unsigned int s = 0; s < move[0] && s + 1 < grid.sectors; s++)
          if (blocked(x + (int)s + 1, y, z2)) move[0] = s;

        for (int s = std::max(0, -1 - z2); s < (int)move[1] && z2 + s + 1 < lift; s++)
          if (blocked(x, y, z2 + s + 1)) move[1] = s;

        if (z2 < 0 || z2 >= lift) continue;
        for (unsigned int e = 0; e < grid.sectors; e++) {
          if (!move[2 + e]) continue;
          // the directions are fixed in space, the table starts at the cell
          const int exits = (int)grid.exits();
          const int rel = (((int)e - 2 * (x + angle)) % exits + exits) % exits;
          for (const auto & c : sweeps.swept(y, rel))
            if (blocked(x + c.sector, c.ring, z2)) {
              move[2 + e] = 0;
              break;
            }
        }
      }
}
