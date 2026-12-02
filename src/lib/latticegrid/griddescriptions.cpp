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

/* The six lattice grids defined as C++ initialisers rather than loaded from
 * external scripts (editor snap points omitted).
 */
#include "griddescriptions.h"

#include <cmath>
#include <mutex>
#include <stdexcept>

namespace BurrTools::PuzzleLibrary {

using BurrTools::Maths::Vector;

namespace {

Grid::Polyhedron tetrahedron(std::vector<Vector<float>> v)
{
    // the winding of grid.tetrahedron in NG's lua_functions.cpp
    return Grid::Polyhedron{std::move(v), {{0, 1, 2}, {1, 0, 3}, {2, 1, 3}, {0, 2, 3}}, {0, 0, 0}};
}

} // namespace

// The six descriptions of NG's data/scripts/grid_*.lua (fdae7951), without
// editor snap points.
std::vector<Grid::RegisterInformation> ngGridDescriptions()
{
    const float EQT = std::sqrt(0.75f);

    std::vector<Grid::RegisterInformation> g;

    g.push_back({
        .storageId             = {0},
        .name                  = "Cubes",
        .translationalSymmetry = {1, 0, 0, 0, 1, 0, 0, 0, 1},
        .physicalTranslations  = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0},
        .movementVectors       = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
        .physicalShapes        = {prism({{-0.5, -0.5, -0.5}, {-0.5, 0.5, -0.5}, {0.5, 0.5, -0.5}, {0.5, -0.5, -0.5}}, {0.0, 0.0, 1.0})},
        .basePositions         = {{0, 0, 0}},
        .gridSnaps             = {},
    });

    g.push_back({
        .storageId             = {4},
        .name                  = "Triangle prisms",
        .translationalSymmetry = {2, 1, 1, -1, 1, 1, -1, -2, 1},
        .physicalTranslations  = {1.0, 0.5, 0.0, 0.0, EQT, 0.0, 0.0, 0.0, 1.0},
        .movementVectors       = {{1, 1, 1}, {2, -1, -1}, {1, 1, -2}, {-1, 2, -1}},
        .physicalShapes        = {prism({{0.0, 0.0, -0.5}, {0.5, EQT, -0.5}, {1.0, 0.0, -0.5}}, {0.0, 0.0, 1.0}),
                                  prism({{1.0, 0.0, -0.5}, {0.5, EQT, -0.5}, {1.5, EQT, -0.5}}, {0.0, 0.0, 1.0})},
        .basePositions         = {{1, 0, -1}, {2, 0, -2}},
        .gridSnaps             = {},
    });

    g.push_back({
        .storageId             = {3},
        .name                  = "Hexagonal prisms",
        .translationalSymmetry = {1, 1, 1, -1, 0, 1, 0, -1, 1},
        .physicalTranslations  = {2 * EQT, EQT, 0.0, 0, 1.5, 0.0, 0, 0.0, 1.0},
        .movementVectors       = {},
        .physicalShapes        = {prism({{EQT, 0.5, -0.5}, {EQT, -0.5, -0.5}, {0.0, -1.0, -0.5}, {-EQT, -0.5, -0.5}, {-EQT, 0.5, -0.5}, {0.0, 1.0, -0.5}},
                                        {0.0, 0.0, 1.0})},
        .basePositions         = {{0, 0, 0}},
        .gridSnaps             = {},
    });

    {
        const float OFS = 4.0f / 3 - std::sqrt(7.0f) / 3;
        g.push_back({
            .storageId             = {5},
            .name                  = "Cairo prisms",
            .translationalSymmetry = {2, -2, 0, 2, 2, 0, 0, 0, 1},
            .physicalTranslations  = {2, -2, 0, 2, 2, 0, 0, 0, 1},
            .movementVectors       = {},
            .physicalShapes =
                {
                    prism({{0, 0, -0.5}, {1, -OFS, -0.5}, {1, -2 + OFS, -0.5}, {0, -2, -0.5}, {-OFS, -1, -0.5}}, {0, 0, 1}),
                    prism({{0, 0, -0.5}, {OFS, 1, -0.5}, {2 - OFS, 1, -0.5}, {2, 0, -0.5}, {1, -OFS, -0.5}}, {0, 0, 1}),
                    prism({{0, 0, -0.5}, {-OFS, -1, -0.5}, {-2 + OFS, -1, -0.5}, {-2, 0, -0.5}, {-1, OFS, -0.5}}, {0, 0, 1}),
                    prism({{0, 0, -0.5}, {-1, OFS, -0.5}, {-1, 2 - OFS, -0.5}, {0, 2, -0.5}, {OFS, 1, -0.5}}, {0, 0, 1}),
                },
            .basePositions = {{0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}},
            .gridSnaps     = {},
        });
    }

    g.push_back({
        .storageId             = {1},
        .name                  = "Rhombic Tetrahedra",
        .translationalSymmetry = {6, 0, 3, 0, 6, 3, 0, 0, 3},
        .physicalTranslations  = {2.0, 0.0, 1.0, 0.0, 2.0, 1.0, 0.0, 0.0, 1.0},
        .physicalOffset        = {0.5, 0.5, 0.5},
        .movementVectors       = {{6, 0, 0}, {0, 6, 0}, {0, 0, 6}, {6, 6, 0}, {6, 0, 6}, {0, 6, 6}, {6, -6, 0},
                                  {6, 0, -6}, {0, 6, -6}, {3, 3, 3}, {3, -3, 3}, {3, -3, -3}, {3, 3, -3}},
        .physicalShapes =
            {
                tetrahedron({{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 1, 1}}), tetrahedron({{0, 1, 0}, {0, 2, 0}, {1, 1, 0}, {1, 1, 1}}),
                tetrahedron({{1, 0, 0}, {0, 0, 0}, {1, 1, 0}, {1, 1, 1}}), tetrahedron({{0, 2, 0}, {1, 2, 0}, {1, 1, 0}, {1, 1, 1}}),
                tetrahedron({{2, 0, 0}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}}), tetrahedron({{1, 2, 0}, {2, 2, 0}, {1, 1, 0}, {1, 1, 1}}),
                tetrahedron({{2, 1, 0}, {2, 0, 0}, {1, 1, 0}, {1, 1, 1}}), tetrahedron({{2, 2, 0}, {2, 1, 0}, {1, 1, 0}, {1, 1, 1}}),

                tetrahedron({{0, 0, 1}, {0, 0, 0}, {1, 0, 1}, {1, 1, 1}}), tetrahedron({{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {1, 1, 1}}),
                tetrahedron({{1, 0, 0}, {2, 0, 0}, {1, 0, 1}, {1, 1, 1}}), tetrahedron({{2, 0, 0}, {2, 0, 1}, {1, 0, 1}, {1, 1, 1}}),

                tetrahedron({{0, 2, 0}, {0, 2, 1}, {1, 2, 1}, {1, 1, 1}}), tetrahedron({{1, 2, 0}, {0, 2, 0}, {1, 2, 1}, {1, 1, 1}}),
                tetrahedron({{2, 2, 0}, {1, 2, 0}, {1, 2, 1}, {1, 1, 1}}), tetrahedron({{2, 2, 1}, {2, 2, 0}, {1, 2, 1}, {1, 1, 1}}),

                tetrahedron({{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {1, 1, 1}}), tetrahedron({{0, 1, 0}, {0, 0, 0}, {0, 1, 1}, {1, 1, 1}}),
                tetrahedron({{0, 2, 0}, {0, 1, 0}, {0, 1, 1}, {1, 1, 1}}), tetrahedron({{0, 2, 1}, {0, 2, 0}, {0, 1, 1}, {1, 1, 1}}),

                tetrahedron({{2, 0, 1}, {2, 0, 0}, {2, 1, 1}, {1, 1, 1}}), tetrahedron({{2, 0, 0}, {2, 1, 0}, {2, 1, 1}, {1, 1, 1}}),
                tetrahedron({{2, 1, 0}, {2, 2, 0}, {2, 1, 1}, {1, 1, 1}}), tetrahedron({{2, 2, 0}, {2, 2, 1}, {2, 1, 1}, {1, 1, 1}}),
            },
        .basePositions = {{1, 2, 0}, {1, 3, 0}, {2, 1, 0}, {2, 4, 0}, {3, 1, 0}, {3, 4, 0}, {4, 2, 0}, {4, 3, 0},
                          {1, 0, 2}, {2, 0, 1}, {3, 0, 1}, {4, 0, 2}, {1, 5, 2}, {2, 5, 1}, {3, 5, 1}, {4, 5, 2},
                          {0, 1, 2}, {0, 2, 1}, {0, 3, 1}, {0, 4, 2}, {5, 1, 2}, {5, 2, 1}, {5, 3, 1}, {5, 4, 2}},
        .gridSnaps     = {},
    });

    g.push_back({
        .storageId             = {2},
        .name                  = "Octahedral tetrahedra",
        .translationalSymmetry = {3, 3, 3, -3, 3, 0, 0, 0, 3},
        .physicalTranslations  = {1.0, 1.0, 1.0, -1.0, 1.0, 0.0, 0.0, 0.0, 1.0},
        .physicalOffset        = {0.5, 0.5, 0.5},
        .movementVectors       = {{6, 0, 0}, {0, 6, 0}, {0, 0, 6}, {3, 3, 0}, {3, -3, 0}, {3, 0, 3}, {3, 0, -3}, {0, 3, 3}, {0, 3, -3}},
        .physicalShapes =
            {
                tetrahedron({{0.0, 1.0, 0.0}, {1.0, 1.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 1.0, 1.0}}),
                tetrahedron({{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {1.0, 0.0, 1.0}, {1.0, 1.0, 0.0}}),
                tetrahedron({{0.0, 0.0, 0.0}, {1.0, 1.0, 0.0}, {1.0, 0.0, 1.0}, {0.0, 1.0, 1.0}}),
                tetrahedron({{0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {0.0, 1.0, 1.0}, {0.0, 0.0, 0.0}}),
                tetrahedron({{1.0, 1.0, 1.0}, {0.0, 1.0, 1.0}, {1.0, 0.0, 1.0}, {1.0, 1.0, 0.0}}),
                tetrahedron({{1.0, 1.0, 1.0}, {1.0, 0.0, 1.0}, {2.0, 1.0, 1.0}, {1.0, 1.0, 0.0}}),
                tetrahedron({{2.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {2.0, 0.0, 0.0}, {2.0, 1.0, 1.0}}),
                tetrahedron({{2.0, 1.0, 1.0}, {1.0, 0.0, 1.0}, {2.0, 0.0, 0.0}, {1.0, 1.0, 0.0}}),
                tetrahedron({{1.0, 0.0, 0.0}, {2.0, 0.0, 0.0}, {1.0, 0.0, 1.0}, {1.0, 1.0, 0.0}}),
                tetrahedron({{2.0, 1.0, 0.0}, {2.0, 1.0, 1.0}, {2.0, 0.0, 0.0}, {1.0, 1.0, 0.0}}),
            },
        .basePositions = {{0, 2, 0}, {2, 0, 0}, {1, 1, 1}, {0, 0, 2}, {2, 2, 2}, {3, 2, 2}, {5, 0, 2}, {4, 1, 1}, {3, 0, 0}, {5, 2, 0}},
        .gridSnaps     = {},
    });

    return g;
}


void registerNgGrids()
{
    static std::once_flag once;
    std::call_once(once, [] {
        TRotation::init_tables();
        RotationalSymmetryGroup::init_tables();
        for (auto & g : ngGridDescriptions())
        {
            const std::string name = g.name;
            if (auto e = Grid::registerGrid(std::move(g)); !e.empty())
                throw std::runtime_error("registering grid " + name + ": " + e);
        }
    });
}

} // namespace BurrTools::PuzzleLibrary
