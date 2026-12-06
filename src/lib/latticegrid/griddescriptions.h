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

#include "grid.h"
#include "symmetry.h"
#include "transformation.h"

#include <vector>

namespace BurrTools::PuzzleLibrary {

// NG's storage ids; they are what NG writes into its files, so they never change
enum ngGridId : size_t {
    NG_GRID_CUBES                 = 0,
    NG_GRID_RHOMBIC_TETRAHEDRA    = 1,
    NG_GRID_OCTAHEDRAL_TETRAHEDRA = 2,
    NG_GRID_HEXAGONAL_PRISMS      = 3,
    NG_GRID_TRIANGULAR_PRISMS     = 4,
    NG_GRID_CAIRO_PRISMS          = 5,
};

// the descriptions of NG's data/scripts/grid_*.lua, without editor snap points,
// in the order cubes, triangular prisms, hexagonal prisms, Cairo prisms,
// rhombic tetrahedra, octahedral tetrahedra
std::vector<Grid::RegisterInformation> ngGridDescriptions();

// initialises the transformation and symmetry tables and registers the six
// grids, once per process; safe to call from several threads. Throws
// std::runtime_error if a description does not register.
void registerNgGrids();

} // namespace BurrTools::PuzzleLibrary
