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
#include "scenemesh.h"

#include "../lib/bt_assert.h"
#include "../lib/gridtype.h"
#include "../lib/voxel.h"
#include "../halfedge/polyhedron.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>

namespace btui {

  namespace {

    std::uint8_t channel(float f) {
      return std::uint8_t(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f);
    }

    Rgba8 rgba(float r, float g, float b, float a = 1.0f) {
      return { channel(r), channel(g), channel(b), channel(a) };
    }

    Vec3 toVec(const Vector3Df & v) { return { v.x(), v.y(), v.z() }; }

    /* legacy voxelframe.cpp: the variable-voxel marker is the face shrunk by
     * SHRINK toward its incentre and lifted by MY along its normal */
    constexpr float SHRINK = 0.13f;
    constexpr float MY = 0.005f;

    Vec3 shrinkCorner(Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n) {
      // incentre and inradius of the triangle (p1, p2, p3); returns p2 moved
      // toward the incentre so the shrunk triangle's sides are SHRINK inside
      const float c = length(p2 - p1), b = length(p3 - p1), a = length(p2 - p3);
      const float per = a + b + c;
      if (per <= 1e-9f) return p2;
      const Vec3 ic = p1 * (a / per) + p2 * (b / per) + p3 * (c / per);
      const float s = per / 2;
      const float r = std::sqrt(std::max(0.0f, (s - a) * (s - b) * (s - c) / s));
      if (r <= 1e-9f) return p2;
      // a face whose inradius is under SHRINK (a small facet, a sphere mesh)
      // shrinks to its incentre, not through it into an inverted marker
      const float k = std::max(0.0f, (r - SHRINK) / r);
      return ic + (p2 - ic) * k + n * MY;
    }

    /* Which edges were seen, by a key of six numbers: a hash table with open
     * addressing, as a shape has tens of thousands and a stroke in the
     * editor rebuilds them every frame (a std::set took an allocation and a
     * dozen comparisons for each). */
    class EdgeSet {
    public:
      using Key = std::array<std::int64_t, 6>;
      /* false when it was there */
      bool insert(const Key & key) {
        if (2 * (m_keys.size() + 1) > m_slots.size())
          grow();
        std::uint32_t & slot = find(key);
        if (slot)
          return false;
        m_keys.push_back(key);
        slot = std::uint32_t(m_keys.size());
        return true;
      }
    private:
      std::vector<Key> m_keys;
      std::vector<std::uint32_t> m_slots;    ///< a key's place in m_keys and one, 0 free; a power of two
      // the key's slot, or the free one it would take
      std::uint32_t & find(const Key & key) {
        std::uint64_t h = 0;
        for (const std::int64_t k : key) {
          h = (h ^ std::uint64_t(k)) * 0x9E3779B97F4A7C15ull;
          h ^= h >> 32;
        }
        const size_t mask = m_slots.size() - 1;
        size_t i = size_t(h) & mask;
        while (m_slots[i] && m_keys[m_slots[i] - 1] != key)
          i = (i + 1) & mask;
        return m_slots[i];
      }
      void grow(void) {
        m_slots.assign(std::max<size_t>(256, m_slots.size() * 2), 0);
        for (size_t k = 0; k < m_keys.size(); k++)
          find(m_keys[k]) = std::uint32_t(k + 1);
      }
    };

    struct Builder {
      const voxel_c & shape;
      const MeshOptions & opt;
      ShapeMesh & out;
      /* each variable voxel a cell of its own, every face and every edge
       * drawn (a ghost), rather than the variable region as one body */
      bool cellsApart = false;
      /* the variable voxels' edges drawn so far, by their ends rounded to
       * 1/1024: an edge two faces or two voxels share is one line */
      using EdgeKey = EdgeSet::Key;
      EdgeSet edgesSeen{};

      Vec3 cellOf(std::uint32_t voxel) const {
        unsigned int x, y, z;
        if (shape.indexToXYZ(voxel, &x, &y, &z))
          return { float(x), float(y), float(z) };
        return { -1e4f, -1e4f, -1e4f };
      }

      /* room for `more` vertices, an eighth more than needed when it has to be
       * taken: used again (MeshPool), it then takes the next stroke's too */
      static void makeRoom(std::vector<MeshVertex> & v, size_t more) {
        if (v.capacity() < v.size() + more)
          v.reserve(v.size() + more + more / 8);
      }

      void push(std::vector<MeshVertex> & v, Vec3 p, Vec3 n, Rgba8 c, Vec3 cell) {
        MeshVertex m;
        m.pos[0] = p.x; m.pos[1] = p.y; m.pos[2] = p.z;
        m.normal[0] = n.x; m.normal[1] = n.y; m.normal[2] = n.z;
        m.color = c;
        m.cell[0] = cell.x; m.cell[1] = cell.y; m.cell[2] = cell.z;
        v.push_back(m);
      }

      void push(std::vector<MeshVertex> & v, Vec3 p, Vec3 n, Rgba8 c, Vec3 cell, float e0, float e1, float e2, float dashed) {
        push(v, p, n, c, cell);
        float * e = v.back().edge;
        e[0] = e0; e[1] = e1; e[2] = e2; e[3] = dashed;
      }

      std::vector<Vec3> cornersOf(const Face * f) const {
        std::vector<Vec3> corners;
        Face::const_edge_circulator e = f->begin();
        Face::const_edge_circulator sentinel = e;
        do {
          corners.push_back(toVec((*e)->dst()->position()));
          ++e;
        } while (e != sentinel);
        return corners;
      }

      /* the flat style's colour: the voxel's colour or the shape's, as is --
       * no light and dark alternation; a variable voxel's the lighter tint,
       * see-through */
      Rgba8 flatColor(unsigned int color, bool variable) const {
        Rgb base = opt.piece;
        if (opt.colors == ColorMode::Voxel && color > 0 && color <= opt.palette.size())
          base = opt.palette[color - 1];
        if (variable)
          base = variableTint(base, kVariableTint3D);
        Rgba8 c = rgba(base.r, base.g, base.b);
        if (variable)
          c.a = channel(opt.variableAlpha);
        return c;
      }

      /* A drawing-mesh face (spheres) in the flat style: one colour, no
       * outline over its many small facets. */
      void addFlatFace(const Face * f) {
        if (f->hole() || (f->_flags & FF_INSIDE_FACE))
          return;
        const bool variable = shape.getState(f->_fb_index) == voxel_c::VX_VARIABLE;
        const std::vector<Vec3> corners = cornersOf(f);
        std::vector<float> outline(corners.size(), kNoOutline);
        addFlatPolygon(corners.data(), corners.size(), toVec(f->normal()), flatColor(f->_color, variable),
                       cellOf(f->_fb_index), variable, outline.data());
      }

      /* Every voxel's faces in the flat style. A face is drawn where the
       * neighbour is empty. The fixed and the variable voxels are two
       * solids: a fixed voxel also faces a variable neighbour, so the fixed
       * solid stays closed and shows through the see-through variable
       * region; a variable voxel faces neither kind of neighbour, so the
       * variable region is one body whose nearest surface is what the
       * renderer blends (the library's flat mesh treats both kinds as
       * filled and draws no face between them). With cellsApart a variable
       * voxel also faces a variable neighbour. */
      void addFlatVoxels(void) {
        /* The voxels with a face to draw, and which (a bit per neighbour),
         * from the cells' states alone: no geometry for a voxel inside a
         * solid, and the vertices' room taken at once. */
        struct Exposed { unsigned int x = 0, y = 0, z = 0; std::uint32_t faces = 0; bool variable = false; };
        std::vector<Exposed> voxels;
        size_t fixedFaces = 0, variableFaces = 0;
        int nx, ny, nz;
        for (unsigned int z = 0; z < shape.getZ(); z++)
          for (unsigned int y = 0; y < shape.getY(); y++)
            for (unsigned int x = 0; x < shape.getX(); x++) {
              if (shape.isEmpty(x, y, z))
                continue;
              const bool variable = shape.isVariable(x, y, z);
              std::uint32_t mask = 0;
              unsigned int count = 0;
              for (unsigned int n = 0; shape.getNeighbor(n, 0, int(x), int(y), int(z), &nx, &ny, &nz); n++) {
                bt_assert(n < 32);
                const int other = shape.getState2(nx, ny, nz);
                if (other == voxel_c::VX_EMPTY || (other == voxel_c::VX_VARIABLE && (!variable || cellsApart))) {
                  mask |= std::uint32_t(1) << n;
                  count++;
                }
              }
              if (!mask)
                continue;
              voxels.push_back({ x, y, z, mask, variable });
              (variable ? variableFaces : fixedFaces) += count;
            }
        // a square face is two triangles; the other grids' have one at least
        const size_t perFace = shape.getGridType()->getType() == gridType_c::GT_BRICKS ? 6 : 3;
        const bool seeThrough = channel(opt.variableAlpha) < 255;
        makeRoom(out.opaque, perFace * (fixedFaces + (seeThrough ? 0 : variableFaces)));
        if (seeThrough)
          makeRoom(out.translucent, perFace * variableFaces);

        /* one voxel's sides, their corners in sidePts: flat lists, so a
         * face costs no allocation */
        struct Side { std::uint32_t first = 0, count = 0; bool drawn = false; };
        std::vector<Side> sides;
        std::vector<Vec3> sidePts;
        std::vector<float> fc, outline;
        // the Edges style's faces, their corners in pts: drawn once all are known
        std::vector<FlatFace> faces;
        std::vector<Vec3> pts;
        for (const Exposed & v : voxels) {
          sides.clear();
          sidePts.clear();
          Vec3 centre{ 0, 0, 0 };
          for (unsigned int n = 0; shape.getNeighbor(n, 0, int(v.x), int(v.y), int(v.z), &nx, &ny, &nz); n++) {
            fc.clear();
            shape.getConnectionFace(int(v.x), int(v.y), int(v.z), int(n), 0, 0, fc);
            if (fc.size() < 9)
              continue;
            Side s{ std::uint32_t(sidePts.size()), 0, (v.faces >> n & 1) != 0 };
            Vec3 mid{ 0, 0, 0 };
            for (size_t i = 0; i + 2 < fc.size(); i += 3) {
              sidePts.push_back({ fc[i], fc[i + 1], fc[i + 2] });
              mid = mid + sidePts.back();
            }
            s.count = std::uint32_t(sidePts.size()) - s.first;
            centre = centre + mid * (1.0f / float(s.count));
            sides.push_back(s);
          }
          if (sides.empty())
            continue;
          centre = centre * (1.0f / float(sides.size()));

          const Rgba8 col = flatColor(shape.getColor(v.x, v.y, v.z), v.variable);
          const Vec3 cell{ float(v.x), float(v.y), float(v.z) };
          for (const Side & s : sides) {
            if (!s.drawn)
              continue;
            const Vec3 * c = sidePts.data() + s.first;
            // outward: away from the voxel's centre
            Vec3 nrm = cross(c[1] - c[0], c[2] - c[0]);
            const float len = length(nrm);
            if (len <= 1e-9f)
              continue;
            nrm = nrm * (1.0f / len);
            if (dot(nrm, c[0] - centre) < 0)
              nrm = nrm * -1.0f;
            if (opt.style == VoxelStyle::Edges) {
              faces.push_back({ std::uint32_t(pts.size()), s.count, nrm, col, cell, v.variable });
              pts.insert(pts.end(), c, c + s.count);
              continue;
            }
            /* every side of every exposed face is outlined in full, a thin
             * outline round every voxel face (C06, the mock's render3d) */
            outline.assign(s.count, 0.0f);
            addFlatPolygon(c, s.count, nrm, col, cell, v.variable, outline.data());
          }
        }
        addRegions(faces, pts);
      }

      /* an exposed face of the Edges style; its corners are pts[first] on */
      struct FlatFace { std::uint32_t first = 0, count = 0; Vec3 normal; Rgba8 col; Vec3 cell; bool variable = false; };

      /* The Edges style: the faces outlined as the flat style's, but for the
       * sides inside a flat region. */
      void addRegions(const std::vector<FlatFace> & faces, const std::vector<Vec3> & pts) {
        std::vector<float> outlines(pts.size(), 0.0f);
        struct SideOf { EdgeKey key; std::uint32_t side, face; };
        std::vector<SideOf> all;
        all.reserve(pts.size());
        for (std::uint32_t f = 0; f < faces.size(); f++)
          for (std::uint32_t i = 0; i < faces[f].count; i++)
            all.push_back({ edgeKey(pts[faces[f].first + i], pts[faces[f].first + (i + 1) % faces[f].count]),
                            faces[f].first + i, f });
        std::sort(all.begin(), all.end(), [](const SideOf & a, const SideOf & b) { return a.key < b.key; });
        // the few faces that meet at one edge: two of one kind facing the
        // same way continue each other
        for (size_t i = 0; i < all.size(); i++)
          for (size_t j = i + 1; j < all.size() && all[j].key == all[i].key; j++) {
            const FlatFace & a = faces[all[i].face], & b = faces[all[j].face];
            if (a.variable == b.variable && dot(a.normal, b.normal) > 0.999f)
              outlines[all[i].side] = outlines[all[j].side] = kNoOutline;
          }
        for (const FlatFace & f : faces)
          addFlatPolygon(pts.data() + f.first, f.count, f.normal, f.col, f.cell, f.variable, outlines.data() + f.first);
      }

      /* A flat-style polygon, fanned into triangles. `outline` gives for
       * each of the polygon's sides (side i runs from corner i to corner
       * i+1) the edge offset it is drawn with: 0 a line, kNoOutline none;
       * the fan's diagonals get kNoOutline: in each triangle
       * (0, i, i+1) the side opposite corner 0 is side i of the polygon, the
       * one opposite corner i is the last side, only in the last triangle,
       * the one opposite corner i+1 is side 0, only in the first. A
       * variable voxel's full lines are dashed lines (ShapeMesh::edges)
       * instead of the face shader's outline (`outline` is changed to say
       * so). */
      void addFlatPolygon(const Vec3 * corners, size_t k, Vec3 n, Rgba8 col, Vec3 cell, bool variable,
                          float * outline) {
        std::vector<MeshVertex> & dst = variable && col.a < 255 ? out.translucent : out.opaque;
        if (variable)
          for (size_t i = 0; i < k; i++)
            if (outline[i] == 0.0f) {
              addEdge(corners[i], corners[(i + 1) % k]);
              outline[i] = kNoOutline;
            }
        const float dashed = 0.0f;
        for (size_t i = 1; i + 1 < k; i++) {
          const float o0 = outline[i];
          const float o1 = i + 1 == k - 1 ? outline[k - 1] : kNoOutline;
          const float o2 = i == 1 ? outline[0] : kNoOutline;
          push(dst, corners[0], n, col, cell, 1 + o0, o1, o2, dashed);
          push(dst, corners[i], n, col, cell, o0, 1 + o1, o2, dashed);
          push(dst, corners[i + 1], n, col, cell, o0, o1, 1 + o2, dashed);
        }
      }

      /* an edge by its ends rounded to 1/1024, the same either way round;
       * `swapped` says that b comes first */
      static EdgeKey edgeKey(Vec3 a, Vec3 b, bool * swapped = nullptr) {
        auto q = [](float v) { return std::int64_t(std::llround(double(v) * 1024.0)); };
        EdgeKey key{ q(a.x), q(a.y), q(a.z), q(b.x), q(b.y), q(b.z) };
        const bool s = std::lexicographical_compare(key.begin() + 3, key.end(), key.begin(), key.begin() + 3);
        if (s)
          std::swap_ranges(key.begin(), key.begin() + 3, key.begin() + 3);
        if (swapped)
          *swapped = s;
        return key;
      }

      void addEdge(Vec3 a, Vec3 b) {
        bool swapped = false;
        if (!edgesSeen.insert(edgeKey(a, b, &swapped)))
          return;
        if (swapped)
          std::swap(a, b);
        // the face outline's look (C06, the mock's render3d): black at 32 %,
        // 1.2 dp, dashes of 3 dp
        out.edges.push_back({ a, b, Rgba8{ 0, 0, 0, 82 }, 1.2f, 3.0f, 3.0f });
      }

      /* the colour legacy drawShape() gives a face in the voxel style */
      Rgba8 faceColor(std::uint32_t flags, unsigned int color) const {
        if (opt.colors == ColorMode::Voxel && color > 0 && color <= opt.palette.size() &&
            !(flags & FF_VARIABLE_FACE)) {
          const Rgb & c = opt.palette[color - 1];
          return rgba(c.r, c.g, c.b);
        }
        if (flags & FF_VARIABLE_FACE)
          return rgba(0, 0, 0);
        if (flags & FF_COLOR_LIGHT)
          return rgba(lightShade(opt.piece.r), lightShade(opt.piece.g), lightShade(opt.piece.b));
        return rgba(darkShade(opt.piece.r), darkShade(opt.piece.g), darkShade(opt.piece.b));
      }

      void addFace(const Face * f) {
        if (f->hole() || (f->_flags & FF_INSIDE_FACE))
          return;

        const std::vector<Vec3> corners = cornersOf(f);
        if (corners.size() < 3)
          return;
        addPolygon(corners.data(), corners.size(), toVec(f->normal()), faceColor(f->_flags, f->_color),
                   cellOf(f->_fb_index), (f->_flags & FF_VARIABLE_MARK) != 0);
      }

      /* one face of the Classic style, with the marker of a variable voxel */
      void addPolygon(const Vec3 * corners, size_t k, Vec3 n, Rgba8 col, Vec3 cell, bool marked) {
        // legacy draws variable voxels opaque, told apart by the black marker
        std::vector<MeshVertex> & dst = out.opaque;

        // a fan over the face, as legacy draws it
        for (size_t i = 1; i + 1 < k; i++) {
          push(dst, corners[0], n, col, cell);
          push(dst, corners[i], n, col, cell);
          push(dst, corners[i + 1], n, col, cell);
        }

        // the black marker on variable voxels (FF_VARIABLE_MARK); legacy
        // handles triangles and quadrilaterals only, and so does this
        if (marked && (k == 3 || k == 4)) {
          const Rgba8 black = rgba(0, 0, 0);
          std::array<Vec3, 4> s;
          for (size_t i = 0; i < k; i++)
            s[i] = shrinkCorner(corners[(i + k - 1) % k], corners[i], corners[(i + 1) % k], n);
          for (size_t i = 1; i + 1 < k; i++) {
            push(dst, s[0], n, black, cell);
            push(dst, s[i], n, black, cell);
            push(dst, s[i + 1], n, black, cell);
          }
        }
      }

      /* The Classic style of every grid but the spheres: the faces of the
       * library's drawing mesh (voxel_c::getMeshInternal, the fast one), in
       * its order and with its flags, straight from the voxels. The library
       * builds a half-edge mesh of them -- an allocation for every corner and
       * a search for every vertex -- which only the export needs, and which
       * took twenty times as long as the rest of an edit. */
      void addClassicVoxels(double bevel, double offset) {
        // the library's own limits
        if (bevel < 1e-5) bevel = 0;
        if (offset < 1e-5) offset = 0;
        std::vector<float> fc;

        // the voxels that show: one with no empty neighbour shows nothing.
        // Collected first, so the vertices get their room in one piece
        struct Shown { unsigned int x, y, z; std::uint32_t first, count; };
        std::vector<Shown> shown;
        std::vector<int> open;
        for (unsigned int z = 0; z < shape.getZ(); z++)
          for (unsigned int y = 0; y < shape.getY(); y++)
            for (unsigned int x = 0; x < shape.getX(); x++) {
              if (shape.isEmpty(x, y, z))
                continue;
              const std::uint32_t first = std::uint32_t(open.size());
              int nx, ny, nz;
              for (int n = 0; shape.getNeighbor(n, 0, int(x), int(y), int(z), &nx, &ny, &nz); n++)
                if (shape.isEmpty2(nx, ny, nz))
                  open.push_back(n);
              if (open.size() > first)
                shown.push_back({ x, y, z, first, std::uint32_t(open.size()) - first });
            }

        // a face of a voxel, side n or bevel -n; no corners when there is none
        struct Polygon { std::vector<Vec3> pts; Vec3 normal; };
        auto polygon = [&](int x, int y, int z, int n, Polygon & p) {
          fc.clear();
          shape.getConnectionFace(x, y, z, n, bevel, offset, fc);
          p.pts.clear();
          for (size_t i = 0; i + 2 < fc.size(); i += 3)
            p.pts.push_back({ fc[i], fc[i + 1], fc[i + 2] });
          if (p.pts.size() < 3)
            return false;
          p.normal = cross(p.pts[1] - p.pts[0], p.pts[2] - p.pts[0]);
          const float len = length(p.normal);
          p.normal = len > 0 ? p.normal * (1.0f / len) : Vec3{ 0, 0, 0 };
          return true;
        };

        /* Cubes are all alike: their faces are worked out once, at the
         * origin, and moved to each voxel. The other grids' cells differ. */
        const bool alike = shape.getGridType()->getType() == gridType_c::GT_BRICKS;
        Polygon one;
        // all bevels, each side, and each side with the marker
        std::vector<MeshVertex> bevels;
        std::vector<std::vector<MeshVertex>> sides, markedSides;
        if (alike) {
          std::vector<MeshVertex> room = std::exchange(out.opaque, {});   // the caller's memory, kept for the mesh
          const Vec3 origin{ 0, 0, 0 };
          auto made = [&](bool marked) {   // `one` as addPolygon draws it
            addPolygon(one.pts.data(), one.pts.size(), one.normal, Rgba8{ 255, 255, 255, 255 }, origin, marked);
            return std::exchange(out.opaque, {});
          };
          if (bevel > 0)
            for (int n = 1; polygon(0, 0, 0, -n, one); n++) {
              const std::vector<MeshVertex> b = made(false);
              bevels.insert(bevels.end(), b.begin(), b.end());
            }
          for (int n = 0; polygon(0, 0, 0, n, one); n++) {
            sides.push_back(made(false));
            markedSides.push_back(made(true));
          }
          // a side is two triangles; the markers of variable voxels are extra
          out.opaque = std::move(room);
          makeRoom(out.opaque, shown.size() * bevels.size() + open.size() * 6);
        }
        // `count` of the vertices in the voxel's colour, the rest (the marker) black
        auto addMoved = [this](const std::vector<MeshVertex> & part, size_t count, Rgba8 col, Vec3 cell) {
          const size_t first = out.opaque.size();
          out.opaque.insert(out.opaque.end(), part.begin(), part.end());
          MeshVertex * v = out.opaque.data() + first;
          for (size_t i = 0; i < part.size(); i++) {
            v[i].pos[0] += cell.x; v[i].pos[1] += cell.y; v[i].pos[2] += cell.z;
            v[i].cell[0] = cell.x; v[i].cell[1] = cell.y; v[i].cell[2] = cell.z;
            if (i < count)
              v[i].color = col;
          }
        };

        for (const Shown & v : shown) {
          const int x = int(v.x), y = int(v.y), z = int(v.z);
          const std::uint32_t light = ((v.x + v.y + v.z) & 1) == 0 ? FF_COLOR_LIGHT : 0;
          const Rgba8 col = faceColor(light, shape.getColor(v.x, v.y, v.z));
          const Vec3 cell{ float(v.x), float(v.y), float(v.z) };
          const bool variable = shape.isVariable(v.x, v.y, v.z);
          const int * side = open.data() + v.first;
          if (alike) {
            addMoved(bevels, bevels.size(), col, cell);
            for (std::uint32_t i = 0; i < v.count; i++) {
              const size_t n = size_t(side[i]);
              addMoved(variable ? markedSides[n] : sides[n], sides[n].size(), col, cell);
            }
            continue;
          }
          if (bevel > 0)
            for (int n = 1; polygon(x, y, z, -n, one); n++)
              addPolygon(one.pts.data(), one.pts.size(), one.normal, col, cell, false);
          for (std::uint32_t i = 0; i < v.count; i++)
            if (polygon(x, y, z, side[i], one))
              addPolygon(one.pts.data(), one.pts.size(), one.normal, col, cell, variable);
        }
      }
    };
  }

  namespace {

    /* `shape` without its variable voxels */
    std::unique_ptr<voxel_c> fixedVoxels(const voxel_c & shape) {
      std::unique_ptr<voxel_c> v(shape.getGridType()->getVoxel(shape));
      for (unsigned int i = 0; i < v->getXYZ(); i++)
        if (v->getState(i) == voxel_c::VX_VARIABLE)
          v->setState(i, voxel_c::VX_EMPTY);
      return v;
    }

    /* `shape`'s variable voxels alone, as filled ones: the meshers take the
     * filled voxels, so this is the variable region as a solid of its own */
    std::unique_ptr<voxel_c> variableVoxels(const voxel_c & shape) {
      std::unique_ptr<voxel_c> v(shape.getGridType()->getVoxel(shape));
      for (unsigned int i = 0; i < v->getXYZ(); i++)
        switch (v->getState(i)) {
          case voxel_c::VX_FILLED:   v->setState(i, voxel_c::VX_EMPTY);  break;
          case voxel_c::VX_VARIABLE: v->setState(i, voxel_c::VX_FILLED); break;
          default: break;
        }
      return v;
    }

    /* Bricks' STL faces are merged across voxels -- a column's side is one
     * face -- so a face would dim as a whole under Dim other layers. Cut at
     * every cell boundary it crosses (bricks: whole units of the grid), each
     * piece takes the cell it lies in: its centre, nudged inward from the
     * face, rounded down. */
    void splitAtCells(std::vector<MeshVertex> & tris, const voxel_c & shape) {
      const int dims[3] = { int(shape.getX()), int(shape.getY()), int(shape.getZ()) };
      using Poly = std::vector<MeshVertex>;
      auto lerp = [](const MeshVertex & a, const MeshVertex & b, float t) {
        MeshVertex m = a;
        for (int k = 0; k < 3; k++)
          m.pos[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * t;
        return m;
      };
      // the part of a convex polygon on one side of pos[axis] = at
      auto clip = [&](const Poly & poly, int axis, float at, bool below) {
        Poly out;
        for (size_t i = 0; i < poly.size(); i++) {
          const MeshVertex & a = poly[i], & b = poly[(i + 1) % poly.size()];
          const float da = a.pos[axis] - at, db = b.pos[axis] - at;
          const bool ina = below ? da <= 0 : da >= 0, inb = below ? db <= 0 : db >= 0;
          if (ina)
            out.push_back(a);
          if (ina != inb && std::fabs(da - db) > 1e-9f)
            out.push_back(lerp(a, b, da / (da - db)));
        }
        return out;
      };
      std::vector<Poly> polys;
      for (size_t i = 0; i + 2 < tris.size(); i += 3)
        polys.push_back({ tris[i], tris[i + 1], tris[i + 2] });
      for (int axis = 0; axis < 3; axis++) {
        std::vector<Poly> next;
        for (Poly & poly : polys) {
          float lo = 1e30f, hi = -1e30f;
          for (const MeshVertex & v : poly) {
            lo = std::min(lo, v.pos[axis]);
            hi = std::max(hi, v.pos[axis]);
          }
          Poly rest = std::move(poly);
          for (int k = int(std::floor(lo + 1e-4f)) + 1; float(k) < hi - 1e-4f; k++) {
            Poly part = clip(rest, axis, float(k), true);
            if (part.size() >= 3)
              next.push_back(std::move(part));
            rest = clip(rest, axis, float(k), false);
          }
          if (rest.size() >= 3)
            next.push_back(std::move(rest));
        }
        polys = std::move(next);
      }
      tris.clear();
      for (const Poly & poly : polys) {
        Vec3 c{ 0, 0, 0 };
        for (const MeshVertex & v : poly)
          c += Vec3(v.pos[0], v.pos[1], v.pos[2]);
        c = c * (1.0f / float(poly.size()));
        const Vec3 n{ poly[0].normal[0], poly[0].normal[1], poly[0].normal[2] };
        float cell[3];
        for (int k = 0; k < 3; k++)
          cell[k] = float(std::clamp(int(std::floor(c[k] - n[k] * 1e-3f)), 0, dims[k] - 1));
        for (size_t i = 1; i + 1 < poly.size(); i++)
          for (const MeshVertex * v : { &poly[0], &poly[i], &poly[i + 1] }) {
            MeshVertex m = *v;
            m.cell[0] = cell[0]; m.cell[1] = cell[1]; m.cell[2] = cell[2];
            tris.push_back(m);
          }
      }
    }

    /* The prism, rhombic and tetra-octa grids' STL faces are merged across
     * cells too, and their cells are no whole units of the drawing: each
     * face is cut by the walls of the filled cells it crosses -- a cell is
     * the convex polyhedron of its connection faces, as the flat mesh draws
     * it -- and each piece takes its cell. The mesher's surface lies inside
     * the filled cells (its gap); a face they do not cover, to rounding,
     * stays whole with the voxel the mesher gave it. */
    void splitAtCellWalls(std::vector<MeshVertex> & tris, const voxel_c & shape) {
      using Poly = std::vector<MeshVertex>;
      struct Plane { Vec3 n; float d = 0; };                 // inside: dot(n, p) <= d
      struct Cell { float at[3]{}; Vec3 lo, hi; std::vector<Plane> walls; };
      std::vector<Cell> cells;
      std::vector<float> corners;
      for (unsigned int z = 0; z < shape.getZ(); z++)
        for (unsigned int y = 0; y < shape.getY(); y++)
          for (unsigned int x = 0; x < shape.getX(); x++) {
            if (shape.getState(x, y, z) != voxel_c::VX_FILLED)
              continue;
            std::vector<std::vector<Vec3>> faces;
            int nx, ny, nz;
            for (unsigned int n = 0; shape.getNeighbor(n, 0, int(x), int(y), int(z), &nx, &ny, &nz); n++) {
              corners.clear();
              shape.getConnectionFace(int(x), int(y), int(z), int(n), 0, 0, corners);
              std::vector<Vec3> f;
              for (size_t k = 0; k + 2 < corners.size(); k += 3)
                f.push_back({ corners[k], corners[k + 1], corners[k + 2] });
              if (f.size() >= 3)
                faces.push_back(std::move(f));
            }
            if (faces.size() < 4)                         // no closed cell: leave the faces whole
              return;
            Cell c{ { float(x), float(y), float(z) }, { 1e30f, 1e30f, 1e30f }, { -1e30f, -1e30f, -1e30f }, {} };
            Vec3 mid{ 0, 0, 0 };
            int count = 0;
            for (const auto & f : faces)
              for (const Vec3 & v : f) {
                mid += v;
                count++;
                c.lo = { std::min(c.lo.x, v.x), std::min(c.lo.y, v.y), std::min(c.lo.z, v.z) };
                c.hi = { std::max(c.hi.x, v.x), std::max(c.hi.y, v.y), std::max(c.hi.z, v.z) };
              }
            mid = mid * (1.0f / float(count));
            for (const auto & f : faces) {
              Vec3 n = normalize(cross(f[1] - f[0], f[2] - f[0]));
              if (length(n) < 0.5f)
                continue;
              if (dot(n, mid - f[0]) > 0)                 // outward
                n = -n;
              c.walls.push_back({ n, dot(n, f[0]) });
            }
            cells.push_back(std::move(c));
          }
      if (cells.empty())
        return;

      auto lerp = [](const MeshVertex & a, const MeshVertex & b, float t) {
        MeshVertex m = a;
        for (int k = 0; k < 3; k++)
          m.pos[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * t;
        return m;
      };
      auto posOf = [](const MeshVertex & v) { return Vec3(v.pos[0], v.pos[1], v.pos[2]); };
      // the part of a convex polygon inside a wall
      auto clip = [&](const Poly & poly, const Plane & w) {
        Poly out;
        for (size_t i = 0; i < poly.size(); i++) {
          const MeshVertex & a = poly[i], & b = poly[(i + 1) % poly.size()];
          const float da = dot(w.n, posOf(a)) - w.d, db = dot(w.n, posOf(b)) - w.d;
          if (da <= 1e-6f)
            out.push_back(a);
          if ((da <= 1e-6f) != (db <= 1e-6f) && std::fabs(da - db) > 1e-12f)
            out.push_back(lerp(a, b, da / (da - db)));
        }
        return out;
      };
      auto area = [&](const Poly & poly) {
        Vec3 sum{ 0, 0, 0 };
        for (size_t i = 1; i + 1 < poly.size(); i++)
          sum += cross(posOf(poly[i]) - posOf(poly[0]), posOf(poly[i + 1]) - posOf(poly[0]));
        return 0.5f * length(sum);
      };

      std::vector<MeshVertex> out;
      out.reserve(tris.size() * 4);
      std::vector<std::pair<Poly, const Cell *>> pieces;
      for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        const Poly tri{ tris[i], tris[i + 1], tris[i + 2] };
        const Vec3 a = posOf(tri[0]), b = posOf(tri[1]), c = posOf(tri[2]);
        const Vec3 lo{ std::min({ a.x, b.x, c.x }), std::min({ a.y, b.y, c.y }), std::min({ a.z, b.z, c.z }) };
        const Vec3 hi{ std::max({ a.x, b.x, c.x }), std::max({ a.y, b.y, c.y }), std::max({ a.z, b.z, c.z }) };
        const Vec3 n = normalize(cross(b - a, c - a));
        const float whole = area(tri);
        pieces.clear();
        float covered = 0;
        for (const Cell & cell : cells) {
          if (cell.hi.x < lo.x || cell.lo.x > hi.x || cell.hi.y < lo.y || cell.lo.y > hi.y ||
              cell.hi.z < lo.z || cell.lo.z > hi.z)
            continue;
          // the face's plane through the cell's box
          const Vec3 centre = (cell.lo + cell.hi) * 0.5f, half = (cell.hi - cell.lo) * 0.5f;
          if (std::fabs(dot(n, centre - a)) > std::fabs(n.x) * half.x + std::fabs(n.y) * half.y + std::fabs(n.z) * half.z)
            continue;
          Poly piece = tri;
          for (const Plane & w : cell.walls) {
            piece = clip(piece, w);
            if (piece.size() < 3)
              break;
          }
          const float part = piece.size() >= 3 ? area(piece) : 0.0f;
          if (part <= whole * 1e-6f)
            continue;
          covered += part;
          pieces.emplace_back(std::move(piece), &cell);
        }
        if (whole <= 0 || covered < whole * 0.98f) {
          out.insert(out.end(), tri.begin(), tri.end());
          continue;
        }
        for (const auto & [poly, cell] : pieces)
          for (size_t k = 1; k + 1 < poly.size(); k++)
            for (const MeshVertex * v : { &poly[0], &poly[k], &poly[k + 1] }) {
              MeshVertex m = *v;
              m.cell[0] = cell->at[0]; m.cell[1] = cell->at[1]; m.cell[2] = cell->at[2];
              out.push_back(m);
            }
      }
      tris = std::move(out);
    }

    /* The STL style's faces of one solid, `part`, in `colour`: the library's
     * STL-look mesh -- the export's meshers at the view's defaults, in the
     * shape's own units, each face tagged with its voxel
     * (voxel_c::getSTLMesh, or getSTLMeshFor when `model` is set; it falls
     * back to the flat mesh itself when a mesher fails), appended to `out`. False when even that is not to be
     * had, and the caller draws the voxels flat instead. */
    bool addStlFaces(const voxel_c & part, const std::optional<rotationGeometry::model_t> & model,
                     const Rgb & colour, float alpha, ShapeMesh & out) {
      bool filled = false;
      for (unsigned int i = 0; i < part.getXYZ() && !filled; i++)
        filled = part.getState(i) == voxel_c::VX_FILLED;
      if (!filled)
        return true;                                  // nothing to draw

      const std::unique_ptr<Polyhedron> poly(model ? part.getSTLMeshFor(*model) : part.getSTLMesh());
      if (!poly || poly->vBegin() == poly->vEnd())
        return false;
      ShapeMesh m = buildPolyhedronMesh(*poly, false, &colour, &part);
      switch (part.getGridType()->getType()) {
        case gridType_c::GT_BRICKS:
          splitAtCells(m.opaque, part);
          break;
        case gridType_c::GT_TRIANGULAR_PRISM:
        case gridType_c::GT_RHOMBIC:
        case gridType_c::GT_TETRA_OCTA:
          splitAtCellWalls(m.opaque, part);
          break;
        case gridType_c::GT_SPHERES:                    // a ball's faces are its own already
        case gridType_c::GT_NUM_GRIDS:
          break;
      }
      if (alpha >= 1.0f) {
        out.opaque.insert(out.opaque.end(), m.opaque.begin(), m.opaque.end());
      } else {
        const std::uint8_t a = std::uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
        for (MeshVertex & v : m.opaque)
          v.color.a = a;
        out.translucent.insert(out.translucent.end(), m.opaque.begin(), m.opaque.end());
      }
      return true;
    }
  }

  ShapeMesh buildShapeMesh(const voxel_c & shape, const MeshOptions & opt, ShapeMesh room) {
    ShapeMesh out = std::move(room);
    out.clear();
    float cx, cy, cz;
    shape.calculateSize(&cx, &cy, &cz);
    out.boundsMin = { 0, 0, 0 };
    out.boundsMax = { cx, cy, cz };

    if (opt.style == VoxelStyle::Stl) {
      /* two solids, the fixed and the variable voxels, so the boundary
       * between them gets the export's gap like any other surface and the
       * variable region is occluded like any other solid */
      const std::unique_ptr<voxel_c> fixed = fixedVoxels(shape);
      const std::unique_ptr<voxel_c> variable = variableVoxels(shape);
      const Rgb tint = variableTint(opt.piece, kVariableTint3D);
      if (!addStlFaces(*fixed, opt.stlModel, opt.piece, 1.0f, out) || !addStlFaces(*variable, opt.stlModel, tint, opt.variableAlpha, out)) {
        out.opaque.clear();
        out.translucent.clear();
        MeshOptions flat = opt;
        flat.style = VoxelStyle::Flat;
        Builder f{ shape, flat, out };
        f.addFlatVoxels();
      }
      return out;
    }
    Builder b{ shape, opt, out };
    if (opt.style == VoxelStyle::Legacy) {
      if (shape.getGridType()->getType() != gridType_c::GT_SPHERES) {
        // with a problem's play and bevel, its pieces as they are checked
        // (D5); the numbers of getDrawingMeshFor and getDrawingMesh
        if (opt.stlModel && shape.getGridType()->getType() == gridType_c::GT_BRICKS)
          b.addClassicVoxels(opt.stlModel->chamfer, 0.5 * opt.stlModel->play);
        else
          b.addClassicVoxels(0.03, 0.005);
        return out;
      }
      std::unique_ptr<Polyhedron> poly(shape.getDrawingMesh());
      if (poly)
        for (Polyhedron::const_face_iterator it = poly->fBegin(); it != poly->fEnd(); ++it)
          b.addFace(*it);
      return out;
    }

    /* Flat: the voxel faces themselves. Spheres keep their round drawing
     * mesh -- the mock draws them as smooth balls -- without outlining its
     * many small facets. */
    if (shape.getGridType()->getType() == gridType_c::GT_SPHERES) {
      std::unique_ptr<Polyhedron> poly(shape.getDrawingMesh());
      if (poly)
        for (Polyhedron::const_face_iterator it = poly->fBegin(); it != poly->fEnd(); ++it)
          b.addFlatFace(*it);
      return out;
    }
    b.addFlatVoxels();
    return out;
  }

  ShapeMesh buildPolyhedronMesh(const Polyhedron & poly, bool insides, const Rgb * colour, const voxel_c * cells) {
    ShapeMesh out;
    bool first = true;
    for (Polyhedron::const_vertex_iterator it = poly.vBegin(); it != poly.vEnd(); ++it) {
      const Vec3 p = toVec((*it)->position());
      if (first) {
        out.boundsMin = out.boundsMax = p;
        first = false;
      }
      out.boundsMin = { std::min(out.boundsMin.x, p.x), std::min(out.boundsMin.y, p.y), std::min(out.boundsMin.z, p.z) };
      out.boundsMax = { std::max(out.boundsMax.x, p.x), std::max(out.boundsMax.y, p.y), std::max(out.boundsMax.z, p.z) };
    }

    const float grey = darkShade(0.5f);
    const Rgba8 col = colour ? rgba(colour->r, colour->g, colour->b, insides ? 0.1f : 1.0f)
                             : rgba(grey, grey, grey, insides ? 0.1f : 1.0f);
    const Vec3 noCell{ -1e4f, -1e4f, -1e4f };
    std::vector<MeshVertex> & dst = insides ? out.translucent : out.opaque;

    auto push = [&dst, col](Vec3 p, Vec3 n, Vec3 cell) {
      MeshVertex m;
      m.pos[0] = p.x; m.pos[1] = p.y; m.pos[2] = p.z;
      m.normal[0] = n.x; m.normal[1] = n.y; m.normal[2] = n.z;
      m.color = col;
      m.cell[0] = cell.x; m.cell[1] = cell.y; m.cell[2] = cell.z;
      dst.push_back(m);
    };

    std::vector<Vec3> corners;
    for (Polyhedron::const_face_iterator it = poly.fBegin(); it != poly.fEnd(); ++it) {
      const Face * f = *it;
      // no exporter sets FF_INSIDE_FACE today; legacy hides such faces
      // unless the insides show, and so does this
      if (f->hole() || ((f->_flags & FF_INSIDE_FACE) && !insides))
        continue;
      Vec3 n = toVec(f->normal());
      if (f->_flags & FF_INSIDE_FACE)
        n = n * -1.0f;
      Vec3 cell = noCell;
      unsigned int x, y, z;
      if (cells && cells->indexToXYZ(f->_fb_index, &x, &y, &z))
        cell = Vec3(float(x), float(y), float(z));
      corners.clear();
      Face::const_edge_circulator e = f->begin();
      Face::const_edge_circulator sentinel = e;
      do {
        corners.push_back(toVec((*e)->dst()->position()));
        ++e;
      } while (e != sentinel);
      for (size_t i = 1; i + 1 < corners.size(); i++) {
        push(corners[0], n, cell);
        push(corners[i], n, cell);
        push(corners[i + 1], n, cell);
      }
    }
    return out;
  }

  std::vector<PickTriangle> buildPickMesh(const voxel_c & shape) {
    if (shape.getGridType()->getType() == gridType_c::GT_SPHERES)
      return buildPickMeshFromFlatMesh(shape);
    std::vector<PickTriangle> out;
    std::vector<float> fc;
    std::vector<Vec3> c;
    for (unsigned int z = 0; z < shape.getZ(); z++)
      for (unsigned int y = 0; y < shape.getY(); y++)
        for (unsigned int x = 0; x < shape.getX(); x++) {
          if (shape.isEmpty(x, y, z))
            continue;
          const std::uint32_t index = shape.getIndex(x, y, z);
          int nx, ny, nz;
          for (unsigned int n = 0; shape.getNeighbor(n, 0, int(x), int(y), int(z), &nx, &ny, &nz); n++) {
            // a face shows where the neighbour is empty or outside the grid
            if (shape.getState2(nx, ny, nz) != voxel_c::VX_EMPTY)
              continue;
            fc.clear();
            shape.getConnectionFace(int(x), int(y), int(z), int(n), 0, 0, fc);
            c.clear();
            for (size_t i = 0; i + 2 < fc.size(); i += 3)
              c.push_back({ fc[i], fc[i + 1], fc[i + 2] });
            for (size_t i = 1; i + 1 < c.size(); i++)
              out.push_back({ c[0], c[i], c[i + 1], index, std::int32_t(n) });
          }
        }
    return out;
  }

  std::vector<PickTriangle> buildPickMeshFromFlatMesh(const voxel_c & shape) {
    std::vector<PickTriangle> out;
    std::unique_ptr<Polyhedron> poly(shape.getFlatMesh());
    if (!poly)
      return out;

    for (Polyhedron::const_face_iterator it = poly->fBegin(); it != poly->fEnd(); ++it) {
      const Face * f = *it;
      if (f->hole() || (f->_flags & FF_INSIDE_FACE))
        continue;
      std::vector<Vec3> c;
      Face::const_edge_circulator e = f->begin();
      Face::const_edge_circulator sentinel = e;
      do {
        c.push_back(toVec((*e)->dst()->position()));
        ++e;
      } while (e != sentinel);
      for (size_t i = 1; i + 1 < c.size(); i++)
        out.push_back({ c[0], c[i], c[i + 1], f->_fb_index, f->_fb_face });
    }
    return out;
  }

  PickHit pick(const std::vector<PickTriangle> & mesh, Vec3 o, Vec3 d) {
    PickHit best;
    // Moeller-Trumbore, both sides: the flat mesh's faces point outward and
    // a ray from outside meets the front of the nearest one
    for (const PickTriangle & tr : mesh) {
      const Vec3 e1 = tr.b - tr.a, e2 = tr.c - tr.a;
      const Vec3 p = cross(d, e2);
      const float det = dot(e1, p);
      if (std::fabs(det) < 1e-12f)
        continue;
      const float inv = 1.0f / det;
      const Vec3 s = o - tr.a;
      const float u = dot(s, p) * inv;
      if (u < 0 || u > 1)
        continue;
      const Vec3 q = cross(s, e1);
      const float v = dot(d, q) * inv;
      if (v < 0 || u + v > 1)
        continue;
      const float t = dot(e2, q) * inv;
      if (t <= 0)
        continue;
      if (!best.hit || t < best.t) {
        best.hit = true;
        best.t = t;
        best.point = o + d * t;
        best.voxel = tr.voxel;
        best.face = tr.face;
      }
    }
    return best;
  }

  std::optional<std::uint32_t> cubeOnRay(const voxel_c & shape, Vec3 origin, Vec3 dir) {
    bt_assert(shape.getGridType()->getType() == gridType_c::GT_BRICKS);
    const double o[3] = { origin.x, origin.y, origin.z }, d[3] = { dir.x, dir.y, dir.z };
    const int dims[3] = { int(shape.getX()), int(shape.getY()), int(shape.getZ()) };
    // where it enters the grid and where it leaves
    double in = 0, out = 1e30;
    for (int a = 0; a < 3; a++) {
      if (std::abs(d[a]) < 1e-12) {
        if (o[a] < 0 || o[a] > dims[a])
          return std::nullopt;
        continue;
      }
      const double t0 = -o[a] / d[a], t1 = (dims[a] - o[a]) / d[a];
      in = std::max(in, std::min(t0, t1));
      out = std::min(out, std::max(t0, t1));
    }
    if (in > out)
      return std::nullopt;
    int c[3];
    double next[3], step[3];             // the ray parameter of the next cell's side, and from one to the next
    for (int a = 0; a < 3; a++) {
      c[a] = std::clamp(int(std::floor(o[a] + d[a] * in)), 0, dims[a] - 1);
      const bool still = std::abs(d[a]) < 1e-12;
      step[a] = still ? 1e30 : 1 / std::abs(d[a]);
      next[a] = still ? 1e30 : (c[a] + (d[a] > 0 ? 1 : 0) - o[a]) / d[a];
    }
    for (;;) {
      if (!shape.isEmpty(unsigned(c[0]), unsigned(c[1]), unsigned(c[2])))
        return std::uint32_t(shape.getIndex(unsigned(c[0]), unsigned(c[1]), unsigned(c[2])));
      const int a = next[0] <= next[1] && next[0] <= next[2] ? 0 : next[1] <= next[2] ? 1 : 2;
      c[a] += d[a] > 0 ? 1 : -1;
      if (c[a] < 0 || c[a] >= dims[a])
        return std::nullopt;
      next[a] += step[a];
    }
  }

  int layerAxis(Plane p) {
    switch (p) {
      case Plane::XY: return 2;
      case Plane::XZ: return 1;
      default:        return 0;
    }
  }

  int layerCount(const voxel_c & shape, Plane p) {
    switch (layerAxis(p)) {
      case 0:  return int(shape.getX());
      case 1:  return int(shape.getY());
      default: return int(shape.getZ());
    }
  }

  Box gridBounds(const voxel_c & shape) {
    float cx, cy, cz;
    shape.calculateSize(&cx, &cy, &cz);
    return { { 0, 0, 0 }, { cx, cy, cz } };
  }

  Box layerSlab(const voxel_c & shape, Plane p, int layer) {
    const int axis = layerAxis(p);

    /* Along the layer axis: the layer's cells as they are drawn, which is
     * more than one layer step where cells reach into the next layer
     * (spheres, rhombic and tetra-octa cells). A cell is the faces round it
     * as the flat style draws them (getConnectionFace); a sphere is a ball
     * of radius 0.5 round its centre (the drawing mesh's). Every voxel type
     * repeats within 10 cells, so a window of the plane that size will do. */
    const int dims[3] = { int(shape.getX()), int(shape.getY()), int(shape.getZ()) };
    const bool spheres = shape.getGridType()->getType() == gridType_c::GT_SPHERES;
    float lo = 1e30f, hi = -1e30f;
    auto take = [&](float v) { lo = std::min(lo, v); hi = std::max(hi, v); };
    int c[3];
    std::vector<float> fc;
    const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    c[axis] = layer;
    for (c[a1] = 0; c[a1] < std::min(dims[a1], 10); c[a1]++)
      for (c[a2] = 0; c[a2] < std::min(dims[a2], 10); c[a2]++) {
        if (!shape.validCoordinate(c[0], c[1], c[2]))
          continue;
        if (spheres) {
          float m[3] = { float(c[0]), float(c[1]), float(c[2]) };
          shape.recalcSpaceCoordinates(&m[0], &m[1], &m[2]);
          // the centre is half a unit in from the mapped coordinate
          take(m[axis]);
          take(m[axis] + 1.0f);
          continue;
        }
        int nx, ny, nz;
        for (unsigned int n = 0; shape.getNeighbor(n, 0, c[0], c[1], c[2], &nx, &ny, &nz); n++) {
          fc.clear();
          shape.getConnectionFace(c[0], c[1], c[2], int(n), 0, 0, fc);
          for (size_t i = 0; i + 2 < fc.size(); i += 3)
            take(fc[i + size_t(axis)]);
        }
      }
    if (lo > hi) {
      // no cell of the type in the layer: its step, mapped to drawing space
      float s[3] = { 0, 0, 0 }, e[3] = { 0, 0, 0 };
      s[axis] = float(layer);
      e[axis] = float(layer + 1);
      shape.recalcSpaceCoordinates(&s[0], &s[1], &s[2]);
      shape.recalcSpaceCoordinates(&e[0], &e[1], &e[2]);
      lo = s[axis];
      hi = e[axis];
    }

    // the in-plane extent is the whole grid as drawn
    Box b = gridBounds(shape);
    (axis == 0 ? b.min.x : axis == 1 ? b.min.y : b.min.z) = lo;
    (axis == 0 ? b.max.x : axis == 1 ? b.max.y : b.max.z) = hi;
    return b;
  }

  void addBoxEdges(std::vector<LineSeg> & out, const Box & b, Rgba8 color, float widthDp, float dashDp, float gapDp) {
    auto corner = [&](int i) {
      return Vec3{ (i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z };
    };
    static const int edges[12][2] = {
      { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 },   // along X
      { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 },   // along Y
      { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 },   // along Z
    };
    for (const auto & e : edges)
      out.push_back({ corner(e[0]), corner(e[1]), color, widthDp, dashDp, gapDp });
  }

  void addBoxFaces(std::vector<MeshVertex> & out, const Box & b, Rgba8 color) {
    auto corner = [&](int i) {
      return Vec3{ (i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z };
    };
    // each face as two triangles, counter-clockwise seen from outside
    static const int quads[6][4] = {
      { 1, 3, 7, 5 }, { 0, 4, 6, 2 },   // +X, -X
      { 2, 6, 7, 3 }, { 0, 1, 5, 4 },   // +Y, -Y
      { 4, 5, 7, 6 }, { 0, 2, 3, 1 },   // +Z, -Z
    };
    static const Vec3 normals[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int f = 0; f < 6; f++) {
      const int idx[6] = { quads[f][0], quads[f][1], quads[f][2], quads[f][0], quads[f][2], quads[f][3] };
      for (int i : idx) {
        MeshVertex v;
        Vec3 p = corner(i);
        v.pos[0] = p.x; v.pos[1] = p.y; v.pos[2] = p.z;
        v.normal[0] = normals[f].x; v.normal[1] = normals[f].y; v.normal[2] = normals[f].z;
        v.color = color;
        // never inside a dimmed layer test: the slab is always drawn as is
        v.cell[0] = v.cell[1] = v.cell[2] = -1e4f;
        out.push_back(v);
      }
    }
  }

  void addGhost(std::vector<MeshVertex> & faces, std::vector<LineSeg> & lines, const voxel_c & shape,
                const std::vector<std::array<int, 3>> & cells, const GhostStyle & style, Vec3 offset) {
    if (cells.empty())
      return;
    /* the cells alone, as variable voxels kept apart: the flat builder
     * draws every face of each (a variable neighbour hides none) and its
     * edges */
    std::unique_ptr<voxel_c> g(shape.getGridType()->getVoxel(shape.getX(), shape.getY(), shape.getZ(), voxel_c::VX_EMPTY));
    for (const auto & c : cells)
      if (c[0] >= 0 && c[1] >= 0 && c[2] >= 0 && unsigned(c[0]) < g->getX() && unsigned(c[1]) < g->getY() &&
          unsigned(c[2]) < g->getZ() && g->validCoordinate(c[0], c[1], c[2]))
        g->setState(unsigned(c[0]), unsigned(c[1]), unsigned(c[2]), voxel_c::VX_VARIABLE);
    MeshOptions opt;
    opt.style = VoxelStyle::Flat;
    opt.variableAlpha = 1;
    ShapeMesh m;
    if (g->getGridType()->getType() == gridType_c::GT_SPHERES) {
      m = buildShapeMesh(*g, opt);                   // balls: their round drawing mesh
    } else {
      Builder b{ *g, opt, m };
      b.cellsApart = true;
      b.addFlatVoxels();
    }
    for (const auto * list : { &m.opaque, &m.translucent })
      for (MeshVertex v : *list) {
        v.color = style.fill;
        v.edge[0] = v.edge[1] = v.edge[2] = kNoOutline;
        v.cell[0] = v.cell[1] = v.cell[2] = -1e4f;
        v.pos[0] += offset.x;
        v.pos[1] += offset.y;
        v.pos[2] += offset.z;
        faces.push_back(v);
      }
    for (LineSeg e : m.edges) {
      e.a += offset;
      e.b += offset;
      e.color = style.outline;
      e.widthDp = style.widthDp;
      e.dashDp = style.dashDp;
      e.gapDp = style.gapDp;
      lines.push_back(e);
    }
  }

  void addFaceOutline(std::vector<LineSeg> & lines, const std::vector<PickTriangle> & pick, std::uint32_t voxel,
                      std::int32_t face, const GhostStyle & style) {
    auto q = [](float v) { return std::int64_t(std::llround(double(v) * 1024.0)); };
    // each side by its ends rounded to 1/1024, either way round, and how often it occurs
    std::map<std::array<std::int64_t, 6>, std::pair<std::pair<Vec3, Vec3>, int>> sides;
    for (const PickTriangle & t : pick) {
      if (t.voxel != voxel || t.face != face)
        continue;
      const Vec3 p[3] = { t.a, t.b, t.c };
      for (int i = 0; i < 3; i++) {
        Vec3 a = p[i], b = p[(i + 1) % 3];
        std::array<std::int64_t, 6> k{ q(a.x), q(a.y), q(a.z), q(b.x), q(b.y), q(b.z) };
        if (std::lexicographical_compare(k.begin() + 3, k.end(), k.begin(), k.begin() + 3)) {
          std::swap_ranges(k.begin(), k.begin() + 3, k.begin() + 3);
          std::swap(a, b);
        }
        auto & e = sides[k];
        e.first = { a, b };
        e.second++;
      }
    }
    for (const auto & [k, e] : sides)
      if (e.second == 1)
        lines.push_back({ e.first.first, e.first.second, style.outline, style.widthDp, style.dashDp, style.gapDp });
  }

  void addAxes(std::vector<LineSeg> & out, const voxel_c & shape, Rgba8 x, Rgba8 y, Rgba8 z, float widthDp) {
    const Box g = gridBounds(shape);
    const float extra = 0.7f;
    out.push_back({ { 0, 0, 0 }, { g.max.x + extra, 0, 0 }, x, widthDp });
    out.push_back({ { 0, 0, 0 }, { 0, g.max.y + extra, 0 }, y, widthDp });
    out.push_back({ { 0, 0, 0 }, { 0, 0, g.max.z + extra }, z, widthDp });
  }

  namespace {
    Vec3 centreOf(const Box & b) { return (b.min + b.max) * 0.5f; }

    /* a unit vector at right angles to a unit axis (legacy's choice of it) */
    Vec3 sideOf(Vec3 axis) {
      const Vec3 ref = std::fabs(axis.z) > 0.9f ? Vec3(1, 0, 0) : Vec3(0, 0, 1);
      const Vec3 s = normalize(cross(ref, axis));
      return length(s) > 0.5f ? s : Vec3(1, 0, 0);
    }

    /* an arrowhead as two strokes back from the tip */
    void arrowHead(std::vector<LineSeg> & out, Vec3 tip, Vec3 dir, Vec3 side, float size, Rgba8 color, float widthDp) {
      const Vec3 back = tip - dir * size;
      out.push_back({ tip, back + side * (size * 0.5f), color, widthDp });
      out.push_back({ tip, back - side * (size * 0.5f), color, widthDp });
    }
  }

  void addResultGhost(std::vector<MeshVertex> & faces, std::vector<LineSeg> & lines, const voxel_c & shape,
                      const voxel_c * result, const GhostStyle & style) {
    if (!result)
      return;
    std::vector<std::array<int, 3>> cells;
    for (unsigned int z = 0; z < result->getZ(); z++)
      for (unsigned int y = 0; y < result->getY(); y++)
        for (unsigned int x = 0; x < result->getX(); x++)
          if (result->getState(x, y, z) != voxel_c::VX_EMPTY)
            cells.push_back({ int(x), int(y), int(z) });
    addGhost(faces, lines, *result, cells, style, centreOf(gridBounds(shape)) - centreOf(gridBounds(*result)));
  }

  float transformHintRadius(const voxel_c & shape) {
    const Box g = gridBounds(shape);
    return std::min(0.4f * length(g.max - g.min) * 0.5f + 0.5f, 2.0f);
  }

  void addTransformHint(std::vector<LineSeg> & out, Vec3 centre, float radius, TransformHint kind, Vec3 axis,
                        float angleDeg, Rgba8 color, float widthDp) {
    axis = normalize(axis);
    if (length(axis) < 0.5f)
      return;
    const Vec3 u = sideOf(axis);
    if (kind == TransformHint::Rotate) {
      const Vec3 v = cross(axis, u);
      const float sweep = radians(std::clamp(angleDeg, 60.0f, 300.0f));
      constexpr int segs = 32;
      auto at = [&](float a) { return centre + (u * std::cos(a) + v * std::sin(a)) * radius; };
      for (int i = 0; i < segs; i++)
        out.push_back({ at(sweep * float(i) / segs), at(sweep * float(i + 1) / segs), color, widthDp });
      // the head at the arc's leading end, along the sweep
      const Vec3 radial = u * std::cos(sweep) + v * std::sin(sweep);
      const Vec3 tangent = v * std::cos(sweep) - u * std::sin(sweep);
      arrowHead(out, at(sweep), tangent, radial, radius * 0.22f, color, widthDp);
      return;
    }
    const Vec3 a = centre - axis * radius, b = centre + axis * radius;
    out.push_back({ a, b, color, widthDp });
    arrowHead(out, b, axis, u, radius * 0.3f, color, widthDp);
    if (kind == TransformHint::Mirror)
      arrowHead(out, a, -axis, u, radius * 0.3f, color, widthDp);
  }
}
