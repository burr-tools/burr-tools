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
#ifndef __SYMMETRIES_CYLINDER_H__
#define __SYMMETRIES_CYLINDER_H__

#include "symmetries.h"
#include "cylindergrid.h"

#include <map>
#include <vector>

/**
 * The symmetries of a cylindrical grid, made for its number of sectors.
 *
 * All subgroups of the grid's turns can be written down: the turns about
 * the axis in one are the multiples of a step that divides the number of
 * sectors, and each of the other three kinds of turn (cylindergrid.h) is
 * either not in it, or with one offset, up to that step.
 */
class symmetries_cylinder_c : public symmetries_c {

  public:

    explicit symmetries_cylinder_c(const cylinderGrid_t & grid);

    unsigned int getNumTransformations(void) const override { return grid.rotations(); }
    unsigned int getNumTransformationsMirror(void) const override { return n; }
    bool symmetrieContainsTransformation(symmetries_t s, unsigned int t) const override;
    bool isTransformationUnique(symmetries_t s, unsigned int t) const override;
    trans_t transAdd(trans_t t1, trans_t t2) const override { return grid.product(t1, t2); }
    trans_t minimizeTransformation(symmetries_t s, trans_t trans) const override;
    unsigned int countSymmetryIntersection(symmetries_t resultSym, symmetries_t s2) const override;
    bool symmetriesLeft(symmetries_t resultSym, symmetries_t s2) const override;
    bool symmetryContainsMirror(symmetries_t s) const override;
    symmetries_t calculateSymmetry(const voxel_c * pp) const override;
    bool symmetryKnown(const voxel_c * pp) const override;

    /** the number of symmetry groups */
    unsigned int numGroups(void) const { return groups.size(); }

  private:

    typedef std::vector<bool> set_t;   ///< one entry per turn

    struct group_s {
      set_t turns;                     ///< the turns in the group
      set_t conjugates;                ///< those in the group of the shape in any orientation
      std::vector<trans_t> minimal;    ///< per turn the first one that gives the same orientation
    };

    set_t selfSet(const voxel_c * pp) const;
    void addGroup(const std::vector<trans_t> & turns);

    const cylinderGrid_t grid;
    const unsigned int n;
    std::vector<trans_t> inverse;      ///< per turn its inverse
    std::vector<group_s> groups;
    std::map<set_t, symmetries_t> byTurns;
};

#endif
