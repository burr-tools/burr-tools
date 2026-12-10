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
#ifndef __MOVEMENTCACHE_H__
#define __MOVEMENTCACHE_H__

#include "symmetries.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

class voxel_c;
struct solverSpec_t;
class gridType_c;

/** What a movement direction of a grid does (design/2026-11-19-ng-merge-plan.md, 5.9) */
enum class movementKind_e : uint8_t {
  Slide, ///< a straight step; a piece nothing stops has left the puzzle
  Turn,  ///< a step about the grid's axis: the x coordinate is cyclic (cyclicX()), a piece nothing stops turns for ever
  Exit,  ///< a push after which the piece is out; no steps: a piece blocks (0) or not (32000)
};

/**
 * Calculates and stores the information required for movement analysis
 *
 * The movement cache calculates the following value:
 * - How far can one piece be moved relative to another piece, used by normal movement analysis
 *
 * Because calculating this information is expensive all the values
 * gained are stored in a table for later retrieval. That is why it
 * is called cache
 *
 * Internally this class holds a hash table for the stored values and
 * calls abstract functions for the calculation of the values, when they
 * are not inside the table.
 *
 * So only the derived classes do actually calculate something.
 */
class movementCache_c {

  private:

  /** the grid's movement directions, fixed at construction */
  const unsigned int directions;

  /**
   * The table: open addressing, one slot of moSlotWords 16-bit words per
   * entry, key and values together, so that a lookup reads one place.
   * Words 0..6 are the key: the two shapes, the offset of the 2nd piece
   * (dx, dy, dz) and the two orientations, all of them 16-bit numbers as a
   * disassembler node holds them; word 7 is 1 for a used slot; the values
   * follow, one per direction (at most 32000): 22 bytes per entry on the
   * cube grid. A key or a value that does not fit is not stored, only
   * calculated (none does in practice).
   *
   * The disassembly workers of a pool share one cache (see
   * disassemblerPool_c), so it is safe to use from several threads: the
   * table is split into shards by hash; a lookup takes no lock (the used
   * flag is stored last, with release, and read with acquire, and a slot
   * is never changed once used; every word is a std::atomic, the others
   * accessed relaxed, so that a reader and the writer never race on a
   * plain word); an insert takes its shard's mutex, and a
   * shard grows into a new table published atomically. Readers may still
   * be in the old one, so the old tables stay until the cache goes; they
   * are at most as large as the live one.
   */
  static constexpr unsigned int moKeyWords = 7;
  static constexpr unsigned int moShardBits = 6;
  const unsigned int moSlotWords;

  struct moTable_t {
    std::unique_ptr<std::atomic<uint16_t>[]> slots;   // value-initialised: 0
    size_t mask;
    moTable_t(size_t cap, unsigned int slotWords) : slots(new std::atomic<uint16_t>[cap * slotWords]()), mask(cap - 1) {}
  };
  struct moShard_t {
    std::atomic<moTable_t *> table{nullptr};
    std::mutex insertMutex;
    size_t count = 0;                           // under insertMutex
    std::vector<std::unique_ptr<moTable_t>> tables;   // the live one last
  };
  std::unique_ptr<moShard_t[]> moShards;

  /** the values of the key in table t, written to movements; false: not there */
  bool moFind(const moTable_t & t, const uint16_t * key, unsigned int hash, unsigned int * movements) const;

  /**
   * Saves the shapes in all orientations.
   * The voxel spaces are calculated on demand. The entry at the zero-th position are
   * pointers into the puzzle, so we must not free them
   */
  std::unique_ptr<std::atomic<const voxel_c *>[]> shapes;   // num_shapes * num_transformations, filled by CAS

  /** the mapping of piece numbers to shape ids */
  std::vector<unsigned int> pieces;

  /** number of shapes */
  unsigned int num_shapes;

  /** number of possible transformations for each shape */
  unsigned int num_transformations;

  /**
   * when the entry is not inside the table, this function calculates the
   * values for the movement info: one per direction, move.size() ==
   * numDirections()
   */
  virtual void moCalcValues(const voxel_c * sh1, const voxel_c * sh2, int dx, int dy, int dz, std::span<unsigned int> move) = 0;

  /// the gridtype used. We need this to make copies and transformations of the shapes
  const gridType_c * gt;

  /// the problem; the untransformed shapes above point into it
  std::shared_ptr<const solverSpec_t> spec;

  /// get the transformed shape from the shapes array, calculating missing ones
  const voxel_c * getTransformedShape(unsigned int s, trans_t t);

public:

  /** create the cache. The cache is then fixed to the puzzle and the problem, it can
   * and should be reused to analyse all assemblies found but can not be used for another puzzle.
   * directions is the number of movement directions of the grid; it throws
   * when there are none, or more orientations than a disassembler node holds
   */
  movementCache_c(std::shared_ptr<const solverSpec_t> puz, unsigned int directions);

  virtual ~movementCache_c(void);

  /**
   * return the values, that are:
   * how far can the 2nd piece be moved in positive x, y and z direction, when
   * the 2nd piece is offset by dx, dy and dz relative to the first,
   * the 2 pieces are the pieces p1 and p2 from the puzzle and problem defined in the constructor
   * and the 2 pieces are transformed by t1 and t2
   */
  void getMoValue(int dx, int dy, int dz, trans_t t1, trans_t t2, unsigned int p1, unsigned int p2, unsigned int * movements);

  /**
   * return the number of different directions of movement that are possible within
   * the space grid that that movement cache is for
   */
  unsigned int numDirections(void) const { return directions; }

  /** return the movement vector of the given direction */
  virtual void getDirection(unsigned int dir, int * x, int * y, int * z) = 0;

  /** what the given direction does */
  virtual movementKind_e getKind(unsigned int /*dir*/) const { return movementKind_e::Slide; }

  /** the number of steps after which the x coordinate is back where it was;
   *  0 for a grid without an axis, where it never is. With one, getMoValue()
   *  takes dx in [0, cyclicX()), and as dy where piece p1 is, also in that
   *  range: placements have no y there, and which exits a piece blocks
   *  depends on it, as their directions are fixed in space. Orientations
   *  are without their turn about the axis, which is in the x coordinate
   *  (movementAnalysator_c::normaliseStart) */
  virtual unsigned int cyclicX(void) const { return 0; }

  // no copying and assigning
  movementCache_c(const movementCache_c&) = delete;
  movementCache_c& operator=(const movementCache_c&) = delete;
};

#endif
