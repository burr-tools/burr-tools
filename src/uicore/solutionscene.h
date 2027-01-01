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
#ifndef BTUI_SOLUTIONSCENE_H
#define BTUI_SOLUTIONSCENE_H

#include "scenemesh.h"
#include "solver.h"

#include <memory>
#include <vector>

class assembly_c;
class gridType_c;
class piecePositions_c;
class problem_c;
class voxel_c;

/* The Solver's 3D scene (C21): one assembly, every piece where the
 * disassembly puts it at the player's position, each solid, wireframe or
 * hidden. The pieces' meshes are built once per assembly and voxel style,
 * and once more for every other orientation a disassembly with rotation
 * moves turns a piece to, when first shown; a move position only moves and
 * turns them (compose), so the player can redraw every frame (AC-C20-02).
 */
namespace btui {

  class SolutionScene {

  public:

    SolutionScene(void);
    ~SolutionScene(void);
    SolutionScene(SolutionScene &&) noexcept;
    SolutionScene & operator=(SolutionScene &&) noexcept;

    /* The assembly's pieces in the problem's shapes, each in its shape's
     * colour (options.shapeColours, a copy by its copy number) and the
     * options' voxel style; pieces the assembly does not place are left out.
     * Empty for no assembly or no valid result. Assembler states (C21) are
     * assemblies too, with fewer pieces placed. */
    static SolutionScene build(const problem_c & prob, const assembly_c * assembly, const MeshOptions & options);

    bool empty(void) const { return pieces.empty(); }
    /* the pieces placed, by their number in the assembly */
    int pieceCount(void) const { return int(pieces.size()); }

    /* What the camera frames: the assembled pieces. */
    Vec3 centre{ 0, 0, 0 };
    float radius = 0.5f;

    /* One frame: the pieces at `positions` (null: assembled; a piece whose
     * alpha there is 0 has left), in the orientation they give
     * (piecePositions_c::getTrans) and, mid rotation move, turned about the
     * move's pivot (getTurn), in `states` by piece number (missing ones
     * solid). Solid pieces are their mesh in the options' voxel style;
     * wireframe ones are only the outlines the Entities view draws round
     * variable voxels (the flat style's dashes on every voxel face's
     * sides, or on the piece's edges alone in the edges style) in the
     * piece's colour, whatever the colour view, and no faces -- spheres, which have
     * no outline there, the variable voxels' tint instead. The outlines are
     * in `mesh.edges`, depth-tested like the solids', or with `wireOnTop` in
     * `wire`, for the view to draw over the solids (Show through solid
     * pieces); hidden ones nothing. The bounds take in the outlines. `mesh`
     * and `wire` are cleared first. */
    void compose(ShapeMesh & mesh, std::vector<LineSeg> & wire, piecePositions_c * positions,
                 const std::vector<PieceState> & states, bool wireOnTop) const;

    /* The solid piece a ray meets first in the frame compose() draws with the
     * same `positions` and `states`, by its number in the assembly; -1 where
     * it meets none. Wireframe pieces have no faces to meet. */
    int pieceAt(Vec3 origin, Vec3 dir, piecePositions_c * positions, const std::vector<PieceState> & states) const;

  private:

    struct Pose;
    struct Piece;
    std::shared_ptr<const gridType_c> grid;   ///< a copy: the pieces' shapes point to it
    std::vector<std::unique_ptr<Piece>> pieces;
  };
}

#endif
