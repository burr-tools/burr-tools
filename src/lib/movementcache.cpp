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
#include <cstdint>
#include <utility>

/* the hash function. I don't know how well it performs, but it seems to be okay */
static unsigned int moHashValue(unsigned int s1, unsigned int s2, int dx, int dy, int dz, trans_t t1, trans_t t2) {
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
    moSlotWords(moKeyWords + 1 + dirs),
    moShards(new moShard_t[size_t(1) << moShardBits]),
    pieces(puz->getNumberOfPieces()),
    num_shapes(puz->getNumberOfParts()),
    num_transformations(puz->getGridType()->getSymmetries()->getNumTransformations()),
    gt(puz->getGridType()),
    spec(std::move(puz)) {

  if (directions == 0)
    bt_te("movementCache_c: a grid without movement directions");
  /* disassembler nodes, and so getMoValue, carry orientations as trans_t (0xFFFF reserved for removed) */
  if (num_transformations > 0xFFFF)
    bt_te("movementCache_c: more orientations than a disassembler node can hold");

  const solverSpec_t & puzzle = *spec;

  /* Initialise the shape array with the shapes from the
   * puzzle problem. The shape with transformation 0 is just
   * a pointer into the puzzle, so don't delete them later on
   */
  shapes.reset(new std::atomic<const voxel_c *>[(size_t)num_shapes * num_transformations]);
  for (size_t i = 0; i < (size_t)num_shapes * num_transformations; i++)
    shapes[i].store(nullptr, std::memory_order_relaxed);
  for (unsigned int s = 0; s < num_shapes; s++) {
    shapes[(size_t)s * num_transformations].store(puzzle.getPartShape(s), std::memory_order_relaxed);
  }

  for (size_t i = 0; i < (size_t(1) << moShardBits); i++) {
    moShards[i].tables.push_back(std::make_unique<moTable_t>(64, moSlotWords));
    moShards[i].table.store(moShards[i].tables.back().get(), std::memory_order_release);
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
      delete shapes[(size_t)s * num_transformations + t].load(std::memory_order_relaxed);
  }
}

const voxel_c * movementCache_c::getTransformedShape(unsigned int s, trans_t t) {

  std::atomic<const voxel_c *> & slot = shapes[(size_t)s * num_transformations + t];
  const voxel_c * have = slot.load(std::memory_order_acquire);
  if (have)
    return have;

  // our required orientation doesn't exist, so we calculate it; of two
  // threads doing so at once the first to store wins
  voxel_c * sh = gt->getVoxel(shapes[(size_t)s * num_transformations].load(std::memory_order_relaxed));
  bt_assert2(sh->transform(t));
  if (slot.compare_exchange_strong(have, sh, std::memory_order_acq_rel, std::memory_order_acquire))
    return sh;
  delete sh;
  return have;
}

bool movementCache_c::moFind(const moTable_t & tab, const uint16_t * key, unsigned int hash, unsigned int * movements) const {
  constexpr auto rx = std::memory_order_relaxed;
  for (size_t idx = hash & tab.mask; ; idx = (idx + 1) & tab.mask) {
    const std::atomic<uint16_t> * e = &tab.slots[idx * moSlotWords];
    if (!e[moKeyWords].load(std::memory_order_acquire))
      return false;
    unsigned int k = 0;
    while (k < moKeyWords && e[k].load(rx) == key[k])
      k++;
    if (k == moKeyWords) {
      for (unsigned int d = 0; d < directions; d++)
        movements[d] = e[moKeyWords + 1 + d].load(rx);
      return true;
    }
  }
}

void movementCache_c::getMoValue(int dx, int dy, int dz, trans_t t1, trans_t t2, unsigned int p1, unsigned int p2, unsigned int * movements)
{
  /* find out the shapes that the pieces have */
  unsigned int s1 = pieces[p1];
  unsigned int s2 = pieces[p2];

  auto fits = [](int v) { return v >= INT16_MIN && v <= INT16_MAX; };
  if (s1 > 0xFFFF || s2 > 0xFFFF || !fits(dx) || !fits(dy) || !fits(dz)) [[unlikely]] {
    moCalcValues(getTransformedShape(s1, t1), getTransformedShape(s2, t2), dx, dy, dz,
                 std::span<unsigned int>(movements, directions));
    return;
  }

  const uint16_t key[moKeyWords] = { uint16_t(s1), uint16_t(s2), uint16_t(dx), uint16_t(dy), uint16_t(dz), t1, t2 };
  const unsigned int hash = moHashValue(s1, s2, dx, dy, dz, t1, t2);
  moShard_t & shard = moShards[(hash * 2654435769u) >> (32 - moShardBits)];

  if (moFind(*shard.table.load(std::memory_order_acquire), key, hash, movements))
    return;

  /* key not found, calculate (outside the lock: the subclasses' calculation
   * is safe from several threads) and enter it */
  moCalcValues(getTransformedShape(s1, t1), getTransformedShape(s2, t2), dx, dy, dz,
               std::span<unsigned int>(movements, directions));
  if (std::any_of(movements, movements + directions, [](unsigned int v) { return v > 0xFFFF; })) [[unlikely]]
    return;

  /* under the mutex only this thread stores, so relaxed loads see the table as it is */
  constexpr auto rx = std::memory_order_relaxed;
  auto sameKey = [&](const std::atomic<uint16_t> * e) {
    for (unsigned int k = 0; k < moKeyWords; k++)
      if (e[k].load(rx) != key[k])
        return false;
    return true;
  };
  std::lock_guard<std::mutex> lock(shard.insertMutex);
  moTable_t * tab = shard.table.load(rx);
  size_t idx = hash & tab->mask;
  for (;; idx = (idx + 1) & tab->mask) {
    const std::atomic<uint16_t> * e = &tab->slots[idx * moSlotWords];
    if (!e[moKeyWords].load(rx))
      break;
    if (sameKey(e))
      return;   // another thread entered it meanwhile
  }
  std::atomic<uint16_t> * e = &tab->slots[idx * moSlotWords];
  for (unsigned int k = 0; k < moKeyWords; k++)
    e[k].store(key[k], rx);
  for (unsigned int d = 0; d < directions; d++)
    e[moKeyWords + 1 + d].store((uint16_t)movements[d], rx);
  e[moKeyWords].store(1, std::memory_order_release);
  shard.count++;

  if (shard.count * 10 >= (tab->mask + 1) * 7) {
    /* a new table, twice the size, filled before it is published (with
     * release); readers still in the old one find what it holds, and what
     * it lacks they calculate and enter here */
    auto grown = std::make_unique<moTable_t>((tab->mask + 1) * 2, moSlotWords);
    for (size_t from = 0; from <= tab->mask; from++) {
      const std::atomic<uint16_t> * o = &tab->slots[from * moSlotWords];
      if (!o[moKeyWords].load(rx))
        continue;
      uint16_t w[moKeyWords];
      for (unsigned int k = 0; k < moKeyWords; k++)
        w[k] = o[k].load(rx);
      size_t to = moHashValue(w[0], w[1], int16_t(w[2]), int16_t(w[3]), int16_t(w[4]), w[5], w[6]) & grown->mask;
      while (grown->slots[to * moSlotWords + moKeyWords].load(rx))
        to = (to + 1) & grown->mask;
      std::atomic<uint16_t> * g = &grown->slots[to * moSlotWords];
      for (unsigned int i = 0; i < moSlotWords; i++)
        g[i].store(o[i].load(rx), rx);
    }
    shard.table.store(grown.get(), std::memory_order_release);
    shard.tables.push_back(std::move(grown));
  }
}
