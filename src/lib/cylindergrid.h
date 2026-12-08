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
#ifndef __CYLINDER_GRID_H__
#define __CYLINDER_GRID_H__

#include "symmetries.h"

#include <vector>

/**
 * The parameters of a cylindrical grid and its turns
 * (design/2026-11-19-ng-merge-plan.md, 5.9).
 *
 * A cell is (sector, ring, layer): sectors count about the axis, 0 to
 * sectors-1 and round again, rings from the axis outwards, layers along it.
 * In a voxel space these are x, y and z.
 *
 * Turn numbers, N being the number of sectors:
 *
 *     a        sector s -> s + a   layer z -> z     a turn about the axis
 *     N + a    sector s -> a - s   layer z -> -z    the same with the flip, a half turn about a horizontal axis
 *   2*N + a    sector s -> a - s   layer z -> z     mirrored
 *   3*N + a    sector s -> s + a   layer z -> -z    mirrored
 *
 * The ring never changes.
 */
struct cylinderGrid_t {

  static constexpr unsigned int minSectors = 2, maxSectors = 96, maxRings = 16;
  /* in layers; a ring is at least minRingWidth times the outer radius wide */
  static constexpr double minOuterRadius = 1e-3, maxRadius = 1e4, minRingWidth = 1e-6;

  unsigned int sectors = 6;
  /** the radii of the borders between the rings, from the inside of the
   *  innermost ring to the outside of the outermost, in units of the height
   *  of a layer: one more than there are rings */
  std::vector<double> radii = { 1, 2, 3 };

  bool operator==(const cylinderGrid_t &) const = default;

  unsigned int rings(void) const { return radii.size() - 1; }

  /** why the parameters describe no grid, null if they do */
  const char * problem(void) const;

  unsigned int rotations(void) const { return 2 * sectors; }
  unsigned int transformations(void) const { return 4 * sectors; }

  /** a number of sectors brought into [0, sectors) */
  int wrap(int s) const {
    const int n = (int)sectors;
    s %= n;
    return s < 0 ? s + n : s;
  }

  static constexpr bool reversesSectors(unsigned int quarter) { return quarter == 1 || quarter == 2; }
  static constexpr bool reversesLayers(unsigned int quarter) { return quarter == 1 || quarter == 3; }
  bool turnReversesSectors(unsigned int turn) const { return reversesSectors(turn / sectors); }
  bool turnReversesLayers(unsigned int turn) const { return reversesLayers(turn / sectors); }

  /** the sector that the turn takes a sector to */
  int turnSector(unsigned int turn, int s) const {
    return wrap((int)(turn % sectors) + (turnReversesSectors(turn) ? -s : s));
  }

  /** the turn that is first t1 and then t2 */
  trans_t product(trans_t t1, trans_t t2) const;

  /** \name Exits
   * Straight pushes across the axis after which a piece has left. There are
   * exits() directions, half a sector apart: direction e points to the angle
   * e * pi / sectors, so the even ones along the borders between sectors
   * and the odd ones through their middles. */
  //@{
  unsigned int exits(void) const { return 2 * sectors; }

  /** A piece that left by an exit has this y coordinate in a state of a
   *  disassembly (other grids: a multiple of the direction it left in). */
  static constexpr int exitState(unsigned int exit) { return 20000 + (int)exit; }
  /** the exit of such a y coordinate, -1 for the y of any other piece */
  static constexpr int exitOfState(int y) { return y >= 20000 ? y - 20000 : -1; }
  //@}

  /** the turn in space, row by row; the axis is z and sector 0 starts at the x axis */
  void physicalMatrix(unsigned int turn, double m[9]) const;
};

/**
 * Which cells stand in the way of an exit: those of the same layer that a
 * cell passes through when it is pushed out in a direction.
 */
class cylinderSweeps_c {

  public:

    struct cell_s { int sector, ring; };

    explicit cylinderSweeps_c(const cylinderGrid_t & grid);

    /** the cells that the cell of sector 0 and the given ring sweeps on its
     *  way out by the exit. For another sector s take the exit 2*s before
     *  (round again at exits()) and add s to the sectors. */
    const std::vector<cell_s> & swept(unsigned int ring, unsigned int exit) const { return table[exit + exits * ring]; }

  private:

    unsigned int exits;
    std::vector<std::vector<cell_s>> table;
};

#endif
