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
#pragma once

#include <cassert>

namespace BurrTools::PuzzleLibrary {

// check if two given voxels-arrays/sets/... are symmetric along a certain transformation,
// meaning that the shape is identical when transformed by this transformation
template <class V, class R>
[[nodiscard]] bool isSymmetricAlong(const V & v, const R & t)
{
    // iterate over the non-empty voxels
    // and check if we transform the voxel position if we
    // end up at a position that has the same value
    // if the contents at that position is different, the
    // contained shape is not symmetric along that transformation
    for (auto [pos, val] : v)
    {
        // calculate the transformed position, get the whole and fractional part
        // the fractional part should always be zero
        auto [whole, fraction] = (t * pos).getWholeFraction();
        assert(fraction.isZero());
        if (v.get(whole) != val) return false;
    }

    return true;
}

} // namespace BurrTools::PuzzleLibrary
