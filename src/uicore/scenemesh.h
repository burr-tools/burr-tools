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
#ifndef BTUI_SCENEMESH_H
#define BTUI_SCENEMESH_H

#include "palette.h"
#include "shapecolours.h"
#include "vecmath.h"

#include "../lib/rotationgeometry.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class voxel_c;
class Polyhedron;

/* GPU-ready geometry of a shape for the 3D view, plus picking and the
 * overlays (axes, grid boundary, layer slab).
 *
 * The geometry comes from the library's own meshes, so every grid type --
 * cubes, prisms, spheres, both tetrahedral grids -- has its true shape. Two
 * looks (VoxelStyle): the spec's flat faces in one colour, each voxel face
 * outlined (C06, the mock's render3d), or legacy's voxel style
 * (getDrawingMesh(): each voxel with its bevels and the alternating light
 * and dark shade). Picking uses the flat mesh, as legacy does, so a click
 * lands on the same voxel and face whichever style is shown.
 *
 * Coordinates are the shape's drawing space: the shape spans
 * [0, calculateSize()] on each axis.
 */
namespace btui {

  struct Rgba8 {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Rgba8 &) const = default;
  };

  /* the scene's light direction, in view space (C13); the renderer and the
   * vector export both shade with it */
  inline constexpr float kSceneLight[3] = { -0.35f, 0.75f, 0.55f };

  /* One vertex as the renderer's vertex buffer holds it. `cell` is the grid
   * coordinate of the voxel the face belongs to, so the shader can dim the
   * voxels outside the active layer without rebuilding the mesh.
   *
   * `edge` draws the face outlines in the shader: xyz are the vertex's
   * barycentric coordinates in its triangle -- each is the distance to the
   * opposite edge -- plus kNoOutline where that edge is not part of a face's
   * outline (the diagonals of a fanned face); w is 1 for a dashed outline.
   * The default is no outline at all.
   *
   * `shift` moves the vertex on the view by that many dp (x right, y down)
   * after the projection, in a scene whose `cell` is the object's place
   * (SceneFrame::anchored): the room the Puzzle scene keeps for its text,
   * which does not grow or shrink with the zoom (PuzzleLayout). */
  inline constexpr float kNoOutline = 2.0f;
  struct MeshVertex {
    float pos[3]{};
    float normal[3]{};
    Rgba8 color;
    float cell[3]{};
    float edge[4]{ kNoOutline, kNoOutline, kNoOutline, 0.0f };
    float shift[2]{};
  };
  static_assert(sizeof(MeshVertex) == 64, "the renderer's vertex layout assumes 64 bytes");

  enum class ColorMode { Piece, Voxel };

  /* How voxels look (Settings ▸ 3D view ▸ Voxel style). In the flat and STL
   * styles a variable voxel is a lighter tint of the piece's hue, see-through
   * (variableTint, kVariableAlpha), drawn as one layer with the nearest-
   * surface rule (SceneFrame::translucentLayers off): variable voxels hide
   * each other, the fixed voxels and the background show through them, and
   * the fixed voxels in front hide them -- as the FLTK GUI draws them.
   *   Flat    the redesign's: plain faces in the voxel's colour, a thin
   *           outline round every voxel face
   *   Edges   Flat with outlines only at the shape's edges: none between
   *           voxels whose faces lie in one plane (Display ▸ Real edges only)
   *   Legacy  legacy BurrTools': bevelled voxels in alternating light and
   *           dark shades, variable voxels opaque with a black marker; with
   *           MeshOptions::stlModel, at its play and bevel (getDrawingMeshFor)
   *   Stl     the shape as Export ▸ STL makes it (voxel_c::getSTLMeshFor with
   *           MeshOptions::stlModel, else getSTLMesh and the view's bevel
   *           and gap): chamfered edges, no outlines, the shape's
   *           colour; the fixed voxels as one solid and the variable voxels
   *           as another, see-through, with the export's gap between them */
  enum class VoxelStyle { Flat, Edges, Legacy, Stl };
  struct MeshOptions {
    VoxelStyle style = VoxelStyle::Flat;
    ColorMode colors = ColorMode::Piece;
    Rgb piece{ 0.5f, 0.5f, 0.5f };   ///< the shape's colour
    ShapeColours shapeColours;       ///< for a scene of many shapes: which colours they take
    std::vector<Rgb> palette;        ///< the puzzle's colours; voxel colour i uses palette[i-1]
    /* the alpha of the variable voxels in the flat and STL styles; 1 draws
     * them opaque, a solid like the fixed voxels */
    float variableAlpha = kVariableAlpha;
    /* the Stl and Legacy styles' pieces: the play and bevel rotation moves
     * are checked for, when the problem shown stores them
     * (drawnRotationModel); unset, the view's own. The Flat style draws the
     * voxels as they are (design/2026-12-13-qtgui-rotations.md, D5) */
    std::optional<rotationGeometry::model_t> stlModel;
  };
  /* A line for the overlay pass: drawn as a screen-space quad of widthDp,
   * dashed when dashDp > 0. */
  struct LineSeg {
    Vec3 a, b;
    Rgba8 color;
    float widthDp = 1;
    float dashDp = 0, gapDp = 0;
    Vec3 offset{};                ///< added after the view's rotation (SceneFrame::anchored); else none
    float shift[2]{};             ///< dp on the view after the projection, as MeshVertex::shift
  };

  struct ShapeMesh {
    std::vector<MeshVertex> opaque;       ///< fixed voxels, triangles
    std::vector<MeshVertex> translucent;  ///< variable voxels, triangles, alpha from MeshOptions
    /* The flat style's variable voxels: the variable region's edges as
     * dashed lines, each once. Dashes drawn as lines run evenly along an edge, the same
     * on both faces that meet there; the face shader's outline dashes
     * could not (they restart in every triangle). */
    std::vector<LineSeg> edges;
    Vec3 boundsMin, boundsMax;            ///< the shape's drawing-space box, [0, calculateSize]
    bool empty(void) const { return opaque.empty() && translucent.empty(); }
    /* nothing drawn; the memory is kept */
    void clear(void) {
      opaque.clear();
      translucent.clear();
      edges.clear();
      boundsMin = boundsMax = Vec3{};
    }
  };

  /* into `room`'s memory, its contents dropped (MeshPool), when given */
  ShapeMesh buildShapeMesh(const voxel_c & shape, const MeshOptions & opt, ShapeMesh room = {});

  /* Meshes made again every frame or so -- a move eased, a stroke drawn in
   * the editor -- in memory used before: fresh memory costs more than the
   * vertices written to it (a move's frame in the legacy style, 40,000
   * vertices: 1.5 ms, 0.2 ms reused; 2026-12-22). A mesh is taken again once
   * nobody else holds it: the view shows one, the renderer may still hold
   * the one before, so three go round. One thread takes; the others only
   * read and let go. */
  class MeshPool {
  public:
    /* an empty mesh, with room when there is one to reuse */
    std::shared_ptr<ShapeMesh> take(void) {
      std::shared_ptr<ShapeMesh> * slot = nullptr;
      for (auto & m : m_meshes)
        if (!m || m.use_count() == 1) {
          slot = &m;
          if (m)
            break;
        }
      if (!slot)
        return std::make_shared<ShapeMesh>();     // more held than expected: one of its own
      // what the last holder read of it is done before it is written
      std::atomic_thread_fence(std::memory_order_acquire);
      if (!*slot || oversized(**slot))
        *slot = std::make_shared<ShapeMesh>();
      (*slot)->clear();
      return *slot;
    }
  private:
    // room for much more than it held: a large shape's, no longer shown
    static bool oversized(const ShapeMesh & m) {
      constexpr size_t kKeep = 1 << 16;           // vertices, 4 MB
      const size_t room = m.opaque.capacity() + m.translucent.capacity();
      return room > kKeep && room / 4 > m.opaque.size() + m.translucent.size();
    }
    std::array<std::shared_ptr<ShapeMesh>, 3> m_meshes;
  };

  /* An externally made mesh -- the STL exporter's -- the way legacy
   * voxelFrame_c::showMesh() draws it: one grey, the dark shade, no checker.
   * With insides, every face goes to the translucent list at 10 % for the
   * renderer's x-ray pass (legacy setInsideVisible). Bounds are the
   * vertices' box. A `colour` replaces the grey (the STL voxel style
   * draws a shape in its own). With `cells` -- the shape the mesh was made
   * from -- each face's vertices carry the grid coordinate of the voxel the
   * exporter made it for (Face::_fb_index), as the voxel styles' do, for
   * Dim other layers; without, none. */
  ShapeMesh buildPolyhedronMesh(const Polyhedron & poly, bool insides, const Rgb * colour = nullptr,
                                const voxel_c * cells = nullptr);

  // --- picking --------------------------------------------------------------

  struct PickTriangle {
    Vec3 a, b, c;
    std::uint32_t voxel = 0;   ///< voxel index in the shape
    std::int32_t face = 0;     ///< the face's neighbour index, as voxel_c::getNeighbor() takes it
  };

  struct PickHit {
    bool hit = false;
    float t = 0;           ///< ray parameter of the hit
    Vec3 point;
    std::uint32_t voxel = 0;
    std::int32_t face = 0;
  };

  /* What a ray is picked against: every voxel's faces toward an empty cell
   * or out of the grid (variable voxels count as voxels), fanned into
   * triangles. Built from the cells' faces as the flat style draws them --
   * fast, ~ the visible mesh's cost; spheres, whose drawn surface is not
   * their cells' faces, from the library's flat mesh. */
  std::vector<PickTriangle> buildPickMesh(const voxel_c & shape);

  /* the same from the library's flat mesh (voxel_c::getFlatMesh), for every
   * voxel type: the reference the fast one is tested against -- it costs a
   * hundred times more on a large shape */
  std::vector<PickTriangle> buildPickMeshFromFlatMesh(const voxel_c & shape);

  /* the front-most triangle the ray meets (legacy: smallest depth) */
  PickHit pick(const std::vector<PickTriangle> & mesh, Vec3 origin, Vec3 dir);

  /* The voxel of a cubic grid that a ray from outside meets first, followed
   * from cell to cell: for a readout at every move of the pointer, which
   * needs no face, and no pick mesh made anew after each edit. */
  std::optional<std::uint32_t> cubeOnRay(const voxel_c & shape, Vec3 origin, Vec3 dir);

  // --- overlays -------------------------------------------------------------

  struct Box { Vec3 min, max; };

  /* the 2D editing planes; the layer runs along Z, Y and X respectively */
  enum class Plane { XY = 0, XZ = 1, YZ = 2 };

  /* the grid axis a plane's layers run along (0 X, 1 Y, 2 Z) */
  int layerAxis(Plane p);

  /* number of layers of a shape for a plane */
  int layerCount(const voxel_c & shape, Plane p);

  Box gridBounds(const voxel_c & shape);

  /* The active-layer slab (C06): the whole layer, one layer thick, in
   * drawing space -- for every grid type, through the shape's own grid to
   * drawing-space mapping. */
  Box layerSlab(const voxel_c & shape, Plane p, int layer);

  /* the 12 edges of a box */
  void addBoxEdges(std::vector<LineSeg> & out, const Box & b, Rgba8 color, float widthDp, float dashDp = 0, float gapDp = 0);

  /* the six faces of a box as triangles (36 vertices), one flat colour */
  void addBoxFaces(std::vector<MeshVertex> & out, const Box & b, Rgba8 color);

  /* Ghosts (C06's hover preview): cells of a shape's grid as faces in `fill`
   * and their edges as lines in `outline`, every face whatever is next to
   * it. Made by the flat style's builder, so a ghost has its voxel type's
   * shape; spheres have no edges. Never dimmed. */
  struct GhostStyle {
    Rgba8 fill, outline;
    float widthDp = 2, dashDp = 0, gapDp = 0;
  };
  void addGhost(std::vector<MeshVertex> & faces, std::vector<LineSeg> & lines, const voxel_c & shape,
                const std::vector<std::array<int, 3>> & cells, const GhostStyle & style, Vec3 offset = {});

  /* The outline of one voxel face as picking sees it (C06: a face whose
   * far side is outside the grid, outlined): the sides of its triangles
   * that no other of its triangles shares, in the style's outline. */
  void addFaceOutline(std::vector<LineSeg> & lines, const std::vector<PickTriangle> & pick, std::uint32_t voxel,
                      std::int32_t face, const GhostStyle & style);

  /* the axes from the origin, reaching 0.7 of a cell beyond the grid (C06) */
  void addAxes(std::vector<LineSeg> & out, const voxel_c & shape, Rgba8 x, Rgba8 y, Rgba8 z, float widthDp);

  /* A Transform button's hover preview (C04; legacy previewTransform):
   * every voxel of `result` as a ghost, its box centred where `shape`'s is
   * -- a rotation that swaps the grid's sizes turns about the middle, as
   * legacy draws it -- and none when result is null (the task is blocked). */
  void addResultGhost(std::vector<MeshVertex> & faces, std::vector<LineSeg> & lines, const voxel_c & shape,
                      const voxel_c * result, const GhostStyle & style);

  /* Its hint, legacy's: an arc with an arrowhead around a rotation's axis
   * (sweeping the angle, 60°-300°), a double arrow along a mirror's plane
   * normal, an arrow along a nudge's direction -- centred on `centre`,
   * `radius` legacy's min(0.4 * the shape's radius + 0.5, 2). */
  enum class TransformHint { Rotate, Mirror, Nudge };
  float transformHintRadius(const voxel_c & shape);
  void addTransformHint(std::vector<LineSeg> & out, Vec3 centre, float radius, TransformHint kind, Vec3 axis,
                        float angleDeg, Rgba8 color, float widthDp);
}

#endif
