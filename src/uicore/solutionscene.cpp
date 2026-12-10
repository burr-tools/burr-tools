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

#include "../lib/assembly.h"
#include "../lib/disasmtomoves.h"
#include "../lib/gridtype.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include <algorithm>
#include <limits>

namespace btui {

  namespace {

    std::uint8_t scaled(std::uint8_t c, float f) {
      return std::uint8_t(std::clamp(c * f + 0.5f, 0.0f, 255.0f));
    }
  }

  struct SolutionScene::Piece {
    int number = 0;                  ///< in the assembly
    std::unique_ptr<voxel_c> voxel;  ///< the shape as placed, for drawing-space positions
    Vec3 hotspot{};                  ///< in drawing space
    Vec3 at{};                       ///< where the assembly puts the mesh's origin
    ShapeMesh mesh;                  ///< at its place in the assembly
    ShapeMesh wire;                  ///< the same as a wireframe: the outlines of its voxels made variable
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

    Vec3 lo{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
    Vec3 hi = lo * -1.0f;
    unsigned int number = 0;
    for (unsigned p = 0; p < prob.getNumberOfParts(); p++)
      for (unsigned q = 0; q < prob.getPartMaximum(p); q++, number++) {
        if (number >= assm->placementCount() || !assm->isPlaced(number))
          continue;
        auto piece = std::make_unique<Piece>();
        piece->number = int(number);
        piece->voxel.reset(puz.getGridType()->getVoxel(prob.getPartShape(p)));
        if (!piece->voxel->transform(assm->getTransformation(number)))
          continue;
        float hx = float(piece->voxel->getHx()), hy = float(piece->voxel->getHy()), hz = float(piece->voxel->getHz());
        piece->voxel->recalcSpaceCoordinates(&hx, &hy, &hz);
        piece->hotspot = { hx, hy, hz };

        // at its place: legacy setSpacePosition() less the hotspot
        float x = float(assm->getX(number)), y = float(assm->getY(number)), z = float(assm->getZ(number));
        piece->voxel->recalcSpaceCoordinates(&x, &y, &z);
        const Vec3 at = Vec3{ x, y, z } - piece->hotspot;
        piece->at = at;

        MeshOptions opt = options;
        const int shape = int(prob.getShapeIdOfPart(p));
        const Rgb c = opt.shapeColours.of(shape, int(q));
        opt.piece = c;
        piece->mesh = buildShapeMesh(*piece->voxel, opt);
        /* the wireframe: the outlines the Entities view draws round variable
         * voxels in the flat style, whatever the voxel style -- every voxel
         * made variable, the faces left out -- in the piece's colour, its
         * chip's (not the voxel colour view's), so that wireframes tell
         * apart. Spheres have no such outline (their round mesh is not
         * outlined): they keep the faces' tint. */
        {
          std::unique_ptr<voxel_c> all(puz.getGridType()->getVoxel(*piece->voxel));
          for (unsigned i = 0; i < all->getXYZ(); i++)
            if (all->getState(i) != voxel_c::VX_EMPTY)
              all->setState(i, voxel_c::VX_VARIABLE);
          MeshOptions flat = opt;
          flat.style = VoxelStyle::Flat;
          flat.variableAlpha = kVariableAlpha;
          piece->wire = buildShapeMesh(*all, flat);
          if (!piece->wire.edges.empty()) {
            piece->wire.opaque.clear();
            piece->wire.translucent.clear();
          }
          const Rgba8 colour{ scaled(255, c.r), scaled(255, c.g), scaled(255, c.b), 255 };
          for (LineSeg & e : piece->wire.edges)
            e.color = colour;
        }
        for (ShapeMesh * m : { &piece->mesh, &piece->wire }) {
          const bool shown = m == &piece->mesh;     // the frame is the solids'
          for (auto * list : { &m->opaque, &m->translucent })
            for (MeshVertex & v : *list) {
              v.pos[0] += at.x;
              v.pos[1] += at.y;
              v.pos[2] += at.z;
              // the layer dimming must not touch an assembly
              v.cell[0] = v.cell[1] = v.cell[2] = -1e4f;
              if (shown) {
                lo = { std::min(lo.x, v.pos[0]), std::min(lo.y, v.pos[1]), std::min(lo.z, v.pos[2]) };
                hi = { std::max(hi.x, v.pos[0]), std::max(hi.y, v.pos[1]), std::max(hi.z, v.pos[2]) };
              }
            }
          for (LineSeg & e : m->edges) {
            e.a = e.a + at;
            e.b = e.b + at;
          }
        }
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

      Vec3 offset{ 0, 0, 0 };
      float alpha = 1;
      if (positions) {
        const unsigned n = unsigned(piece->number);
        alpha = positions->getA(n);
        if (alpha <= 0)
          continue;
        // where the disassembly has it, less where the assembly does
        float x = positions->getX(n), y = positions->getY(n), z = positions->getZ(n);
        piece->voxel->recalcSpaceCoordinates(&x, &y, &z);
        // the mesh lies at the assembled place already: move by the difference
        const Vec3 now = Vec3{ x, y, z } - piece->hotspot;
        offset = now - piece->at;
      }

      const bool wireframe = state == PieceState::Wireframe;
      const ShapeMesh & from = wireframe ? piece->wire : piece->mesh;
      for (const auto * list : { &from.opaque, &from.translucent }) {
        const bool fromTranslucent = list == &from.translucent;
        for (MeshVertex v : *list) {
          v.pos[0] += offset.x;
          v.pos[1] += offset.y;
          v.pos[2] += offset.z;
          if (alpha < 1.0f)
            v.color.a = scaled(v.color.a, alpha);
          lo = { std::min(lo.x, v.pos[0]), std::min(lo.y, v.pos[1]), std::min(lo.z, v.pos[2]) };
          hi = { std::max(hi.x, v.pos[0]), std::max(hi.y, v.pos[1]), std::max(hi.z, v.pos[2]) };
          (fromTranslucent || alpha < 1.0f ? mesh.translucent : mesh.opaque).push_back(v);
        }
      }
      std::vector<LineSeg> & lines = wireframe && wireOnTop ? wire : mesh.edges;
      for (LineSeg e : from.edges) {
        e.a = e.a + offset;
        e.b = e.b + offset;
        if (alpha < 1.0f)
          e.color.a = scaled(e.color.a, alpha);
        // a wireframe has no faces: its outline is its extent
        lo = { std::min({ lo.x, e.a.x, e.b.x }), std::min({ lo.y, e.a.y, e.b.y }), std::min({ lo.z, e.a.z, e.b.z }) };
        hi = { std::max({ hi.x, e.a.x, e.b.x }), std::max({ hi.y, e.a.y, e.b.y }), std::max({ hi.z, e.a.z, e.b.z }) };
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
