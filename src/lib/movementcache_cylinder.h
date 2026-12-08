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
#ifndef __MOVEMENTCACHE_CYLINDER_H__
#define __MOVEMENTCACHE_CYLINDER_H__

#include "cylindergrid.h"
#include "movementcache.h"

/**
 * Movement cache of a cylindrical grid (cylindergrid.h): a turn about the
 * axis, a step along it, and the exits. The exits come in opposite pairs,
 * and a direction stands for both, so there are as many as sectors.
 */
class movementCache_cylinder_c : public movementCache_c {

  public:

    movementCache_cylinder_c(std::shared_ptr<const solverSpec_t> puz, const cylinderGrid_t & grid, const cylinderSweeps_c & sweeps);

    void getDirection(unsigned int dir, int * x, int * y, int * z) override;
    movementKind_e getKind(unsigned int dir) const override;
    unsigned int cyclicX(void) const override { return grid.sectors; }

  private:

    void moCalcValues(const voxel_c * sh1, const voxel_c * sh2, int dx, int angle, int dz, std::span<unsigned int> move) override;

    const cylinderGrid_t & grid;
    const cylinderSweeps_c & sweeps;
};

#endif
