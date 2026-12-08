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
#include "solutionscene.h"

#include "piecemotion.h"

#include "../lib/assembly.h"
#include "../lib/disasmtomoves.h"
#include "../lib/gridtype.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace btui {

  namespace {

    std::uint8_t scaled(std::uint8_t c, float f) {
      return std::uint8_t(std::clamp(c * f + 0.5f, 0.0f, 255.0f));
    }

    void growBox(Vec3 & lo, Vec3 & hi, Vec3 p) {
      lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
      hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
    }
  }

  /* A piece in one orientation: its shape so turned, and the meshes drawn
   * from it, with the voxel space's origin at 0. */
  struct SolutionScene::Pose {
    int trans = 0;                   ///< the orientation (voxel_c::transform)
    std::unique_ptr<voxel_c> voxel;  ///< the shape in it, for drawing-space positions
    Vec3 hotspot{};                  ///< in drawing space
    ShapeMesh mesh;
    ShapeMesh wire;                  ///< the same as a wireframe: the outlines of its voxels made variable
  };

  struct SolutionScene::Piece {
    int number = 0;                  ///< in the assembly
    std::unique_ptr<voxel_c> base;   ///< the part's shape before any orientation
    MeshOptions options;             ///< the scene's, in the piece's colour
    int trans = 0;                   ///< the orientation the assembly gives it
    Vec3 at{};                       ///< where the assembly puts the mesh's origin
    /* the orientations drawn so far, the assembly's first: a disassembly
     * with rotation moves reaches a few more, built when first shown */
    mutable std::vector<std::unique_ptr<Pose>> poses;

    const Pose * pose(int t) const {
      for (const auto & p : poses)
        if (p->trans == t)
          return p.get();
      auto p = std::make_unique<Pose>();
      p->trans = t;
      p->voxel.reset(base->getGridType()->getVoxel(*base));
      if (!p->voxel->transform(unsigned(t)))
        return nullptr;
      float hx = float(p->voxel->getHx()), hy = float(p->voxel->getHy()), hz = float(p->voxel->getHz());
      p->voxel->recalcSpaceCoordinates(&hx, &hy, &hz);
      p->hotspot = { hx, hy, hz };
      p->mesh = buildShapeMesh(*p->voxel, options);
      /* the wireframe: the outlines the Entities view draws round variable
       * voxels in the flat style, whatever the voxel style -- every voxel
       * made variable, the faces left out -- in the piece's colour, its
       * chip's (not the voxel colour view's), so that wireframes tell
       * apart. Spheres have no such outline (their round mesh is not
       * outlined): they keep the faces' tint. */
      {
        std::unique_ptr<voxel_c> all(base->getGridType()->getVoxel(*p->voxel));
        for (unsigned i = 0; i < all->getXYZ(); i++)
          if (all->getState(i) != voxel_c::VX_EMPTY)
            all->setState(i, voxel_c::VX_VARIABLE);
        MeshOptions flat = options;
        flat.style = VoxelStyle::Flat;
        flat.variableAlpha = kVariableAlpha;
        p->wire = buildShapeMesh(*all, flat);
        if (!p->wire.edges.empty()) {
          p->wire.opaque.clear();
          p->wire.translucent.clear();
        }
        const Rgba8 colour{ scaled(255, options.piece.r), scaled(255, options.piece.g), scaled(255, options.piece.b), 255 };
        for (LineSeg & e : p->wire.edges)
          e.color = colour;
      }
      // the layer dimming must not touch an assembly
      for (ShapeMesh * m : { &p->mesh, &p->wire })
        for (auto * list : { &m->opaque, &m->translucent })
          for (MeshVertex & v : *list)
            v.cell[0] = v.cell[1] = v.cell[2] = -1e4f;
      poses.push_back(std::move(p));
      return poses.back().get();
    }
  };

  SolutionScene::SolutionScene(void) = default;
  SolutionScene::~SolutionScene(void) = default;
  SolutionScene::SolutionScene(SolutionScene &&) noexcept = default;
  SolutionScene & SolutionScene::operator=(SolutionScene &&) noexcept = default;

  SolutionScene SolutionScene::build(const problem_c & prob, const assembly_c * assm, const MeshOptions & options) {
    SolutionScene scene;
    if (!assm || !prob.resultValid())
      return scene;
    const puzzle_c & puz = prob.getPuzzle();
    // the scene's own: it outlives neither the puzzle's edits nor its replacement
    scene.grid = std::make_shared<gridType_c>(*puz.getGridType());

    Vec3 lo{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
    Vec3 hi = lo * -1.0f;
    unsigned int number = 0;
    for (unsigned p = 0; p < prob.getNumberOfParts(); p++)
      for (unsigned q = 0; q < prob.getPartMaximum(p); q++, number++) {
        if (number >= assm->placementCount() || !assm->isPlaced(number))
          continue;
        auto piece = std::make_unique<Piece>();
        piece->number = int(number);
        piece->base.reset(scene.grid->getVoxel(prob.getPartShape(p)));
        piece->options = options;
        piece->options.piece = options.shapeColours.of(int(prob.getShapeIdOfPart(p)), int(q));
        piece->trans = int(assm->getTransformation(number));
        const Pose * pose = piece->pose(piece->trans);
        if (!pose)
          continue;

        // at its place: legacy setSpacePosition() less the hotspot
        float x = float(assm->getX(number)), y = float(assm->getY(number)), z = float(assm->getZ(number));
        pose->voxel->recalcSpaceCoordinates(&x, &y, &z);
        piece->at = Vec3{ x, y, z } - pose->hotspot;

        // the frame is the solids'
        for (const auto * list : { &pose->mesh.opaque, &pose->mesh.translucent })
          for (const MeshVertex & v : *list)
            growBox(lo, hi, Vec3{ v.pos[0], v.pos[1], v.pos[2] } + piece->at);
        scene.pieces.push_back(std::move(piece));
      }

    if (!scene.pieces.empty()) {
      scene.centre = (lo + hi) * 0.5f;
      scene.radius = std::max(0.5f, length(hi - lo) * 0.5f);
    }
    return scene;
  }

  void SolutionScene::compose(ShapeMesh & mesh, std::vector<LineSeg> & wire, piecePositions_c * positions,
                              const std::vector<PieceState> & states, bool wireOnTop) const {
    mesh.opaque.clear();
    mesh.translucent.clear();
    mesh.edges.clear();
    wire.clear();
    Vec3 lo{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
    Vec3 hi = lo * -1.0f;

    for (const auto & piece : pieces) {
      const PieceState state = size_t(piece->number) < states.size() ? states[size_t(piece->number)] : PieceState::Solid;
      if (state == PieceState::Hidden)
        continue;

      const Pose * pose = piece->pose(piece->trans);   // built with the scene
      if (!pose)
        continue;
      PieceMotion motion(piece->at);
      float alpha = 1;
      if (positions) {
        const unsigned n = unsigned(piece->number);
        alpha = positions->getA(n);
        if (alpha <= 0)
          continue;
        // a disassembly with rotation moves turns the piece over
        const int t = positions->getTrans(n);
        if (t >= 0 && t != piece->trans)
          if (const Pose * other = piece->pose(t))
            pose = other;
        // where the disassembly has it
        float x = positions->getX(n), y = positions->getY(n), z = positions->getZ(n);
        pose->voxel->recalcSpaceCoordinates(&x, &y, &z);
        // and, mid rotation move or on a cylinder, the turn it has there
        motion = PieceMotion(Vec3{ x, y, z } - pose->hotspot, *positions, n);
      }

      const bool wireframe = state == PieceState::Wireframe;
      const ShapeMesh & from = wireframe ? pose->wire : pose->mesh;
      for (const auto * list : { &from.opaque, &from.translucent }) {
        const bool fromTranslucent = list == &from.translucent;
        for (MeshVertex v : *list) {
          motion.apply(v);
          if (alpha < 1.0f)
            v.color.a = scaled(v.color.a, alpha);
          growBox(lo, hi, { v.pos[0], v.pos[1], v.pos[2] });
          (fromTranslucent || alpha < 1.0f ? mesh.translucent : mesh.opaque).push_back(v);
        }
      }
      std::vector<LineSeg> & lines = wireframe && wireOnTop ? wire : mesh.edges;
      for (LineSeg e : from.edges) {
        motion.apply(e);
        if (alpha < 1.0f)
          e.color.a = scaled(e.color.a, alpha);
        // a wireframe has no faces: its outline is its extent
        growBox(lo, hi, e.a);
        growBox(lo, hi, e.b);
        lines.push_back(e);
      }
    }
    if (lo.x <= hi.x) {
      mesh.boundsMin = lo;
      mesh.boundsMax = hi;
    } else
      mesh.boundsMin = mesh.boundsMax = centre;
  }
}
