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

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "movementcache.h"

#include "bt_assert.h"
#include "voxel.h"
#include "solver/solverspec.h"

#include <algorithm>
#include <utility>

/* the hash function. I don't know how well it performs, but it seems to be okay */
static unsigned int moHashValue(unsigned int s1, unsigned int s2, int dx, int dy, int dz, unsigned char t1, unsigned char t2) {
  /* unsigned constants so the multiplications are done in unsigned
   * arithmetic; with signed int operands dx/dy/dz these products overflowed,
   * which is undefined behaviour. The computed hash is unchanged: two's
   * complement +/- and * agree with unsigned arithmetic modulo 2^32.
   */
  unsigned int val = dx * 0x10101010u;
  val +=             dy * 0x14814814u;
  val +=             dz * 0x95145951u;
  val +=             t1 * 0x1A54941Au;
  val +=             t2 * 0x5AA59401u;
  val +=             s1 * 0x01059a04u;
  val +=             s2 * 0x9af42682u;
  return val;
}

movementCache_c::movementCache_c(std::shared_ptr<const solverSpec_t> puz, unsigned int dirs)
  : directions(dirs),
    moTable(1024),
    moMask(1023),
    moValues(moTable.size() * directions),
    shapes(puz->getNumberOfParts(), std::vector<const voxel_c*>(puz->getGridType()->getSymmetries()->getNumTransformations(), nullptr)),
    pieces(puz->getNumberOfPieces()),
    num_shapes(puz->getNumberOfParts()),
    num_transformations(puz->getGridType()->getSymmetries()->getNumTransformations()),
    gt(puz->getGridType()),
    spec(std::move(puz)) {

  if (directions == 0)
    bt_te("movementCache_c: a grid without movement directions");
  /* disassembler nodes, and so getMoValue, carry orientations as unsigned char */
  if (num_transformations > 256)
    bt_te("movementCache_c: more orientations than a disassembler node can hold");

  const solverSpec_t & puzzle = *spec;

  /* Initialise the shape array with the shapes from the
   * puzzle problem. The shape with transformation 0 is just
   * a pointer into the puzzle, so don't delete them later on
   */
  for (unsigned int s = 0; s < num_shapes; s++) {
    shapes[s][0] = puzzle.getPartShape(s);
  }

  /* Initialise the piece array */
  int pos = 0;

  for (unsigned int s = 0; s < puzzle.getNumberOfParts(); s++)
    for (unsigned int i = 0; i < puzzle.getPartMaximum(s); i++)
      pieces[pos++] = s;
}

movementCache_c::~movementCache_c() {

  /* the shape with transformation 0 is just
   * a pointer into the puzzle, so don't delete them
   *
   * but all the others are created by us, so we free them
   */
  for (unsigned int s = 0; s < num_shapes; s++) {
    for (unsigned int t = 1; t < num_transformations; t++)
      if (shapes[s][t])
        delete shapes[s][t];
  }
}

const voxel_c * movementCache_c::getTransformedShape(unsigned int s, unsigned char t) {

  if (!shapes[s][t])
  {
    // our required orientation doesn't exist, so we calculate it

    voxel_c * sh = gt->getVoxel(shapes[s][0]);
    bt_assert2(sh->transform(t));

    // in the single threaded case simply enter our new shape
    shapes[s][t] = sh;
  }

  return shapes[s][t];
}

void movementCache_c::rehashMoTable(size_t new_cap) {
  std::vector<moEntry> old_table = std::exchange(moTable, std::vector<moEntry>(new_cap));
  std::vector<unsigned int> old_values = std::exchange(moValues, std::vector<unsigned int>(new_cap * directions));
  moMask = new_cap - 1;

  for (size_t slot = 0; slot < old_table.size(); slot++) {
    const moEntry & entry = old_table[slot];
    if (!entry.occupied)
      continue;
    const moKey & k = entry.key;
    size_t idx = moHashValue(k.s1, k.s2, k.dx, k.dy, k.dz, k.t1, k.t2) & moMask;
    while (moTable[idx].occupied)
      idx = (idx + 1) & moMask;
    moTable[idx] = entry;
    std::copy_n(old_values.begin() + slot * directions, directions, moValues.begin() + idx * directions);
  }
}

void movementCache_c::getMoValue(int dx, int dy, int dz, unsigned char t1, unsigned char t2, unsigned int p1, unsigned int p2, unsigned int * movements)
{
  /* find out the shapes that the pieces have */
  unsigned int s1 = pieces[p1];
  unsigned int s2 = pieces[p2];

  moKey key{s1, s2, dx, dy, dz, t1, t2};
  size_t idx = moHashValue(s1, s2, dx, dy, dz, t1, t2) & moMask;

  while (moTable[idx].occupied) {
    if (moTable[idx].key == key) {
      std::copy_n(moValues.begin() + idx * directions, directions, movements);
      return;
    }
    idx = (idx + 1) & moMask;
  }

  /* key not found, calculate and enter a new entry into the table */
  moCalcValues(getTransformedShape(s1, t1), getTransformedShape(s2, t2), dx, dy, dz,
               std::span<unsigned int>(movements, directions));
  moTable[idx].occupied = true;
  moTable[idx].key = key;
  std::copy_n(movements, directions, moValues.begin() + idx * directions);
  moCount++;

  if (moCount * 10 >= moTable.size() * 7) {
    rehashMoTable(moTable.size() * 2);
  }
}
