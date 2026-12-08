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
#include "voxeledit.h"
#include "layermodel.h"

#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace btui {

  namespace {
    std::array<int, 3> dimsOf(const voxel_c & v) {
      return { int(v.getX()), int(v.getY()), int(v.getZ()) };
    }

    bool inside(const voxel_c & v, const Cell3 & c) {
      return c.x >= 0 && c.y >= 0 && c.z >= 0 &&
             c.x < int(v.getX()) && c.y < int(v.getY()) && c.z < int(v.getZ()) &&
             v.validCoordinate(c.x, c.y, c.z);
    }

    /* the bounding box once, after a batch of changes, not per voxel */
    struct BatchedBounds {
      voxel_c & v;
      explicit BatchedBounds(voxel_c & s) : v(s) { v.skipRecalcBoundingBox(true); }
      ~BatchedBounds() { v.skipRecalcBoundingBox(false); }
      BatchedBounds(const BatchedBounds &) = delete;
      BatchedBounds & operator=(const BatchedBounds &) = delete;
    };
  }

  PlaneAxes planeAxes(Plane p) {
    switch (p) {
      case Plane::XY: return { 0, 1, 2 };
      case Plane::XZ: return { 0, 2, 1 };
      case Plane::YZ: return { 2, 1, 0 };
    }
    return { 0, 1, 2 };
  }

  Cell3 voxelAt(Plane p, int col, int row, int layer) {
    const PlaneAxes a = planeAxes(p);
    int c[3] = { 0, 0, 0 };
    c[a.col] = col;
    c[a.row] = row;
    c[a.layer] = layer;
    return { c[0], c[1], c[2] };
  }

  Cell3 voxelAt(const voxel_c & shape, Plane p, int layer, int col, int row) {
    if (shape.getGridType()->isDescribed()) {
      if (p != Plane::XY || layer < 0 || col < 0 || row != 0)
        return { -1, -1, -1 };
      const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
      const auto & cs = lm.cells(unsigned(layer));
      if (unsigned(col) >= cs.size())
        return { -1, -1, -1 };
      const auto & v = cs[size_t(col)].voxel;
      return { v[0], v[1], v[2] };
    }
    return voxelAt(p, col, row, layer);
  }

  bool planeAvailable(gridType_c::gridType type, Plane p) {
    if (gridType_c::isDescribed(type) || type == gridType_c::GT_LEGACY_TRIANGULAR_PRISM)
      return p == Plane::XY;
    if (type == gridType_c::GT_CYLINDER)
      return p != Plane::YZ;
    return true;
  }

  int mirrorAxes(gridType_c::gridType type) { return type == gridType_c::GT_CYLINDER ? 1 | 4 : 7; }

  int sizeAxes(gridType_c::gridType type) { return type == gridType_c::GT_CYLINDER ? 4 : 7; }

  char axisLetter(int axis) {
    return axis == 0 ? 'X' : axis == 1 ? 'Y' : 'Z';
  }

  namespace {
    unsigned int layerTools(const Modifiers & m) {
      unsigned int t = 0;
      if (m.mirror[0]) t |= LayerModel::TOOL_MIRROR_X;
      if (m.mirror[1]) t |= LayerModel::TOOL_MIRROR_Y;
      if (m.mirror[2]) t |= LayerModel::TOOL_MIRROR_Z;
      if (m.span[0])   t |= LayerModel::TOOL_STACK_X;
      if (m.span[1])   t |= LayerModel::TOOL_STACK_Y;
      if (m.span[2])   t |= LayerModel::TOOL_STACK_Z;
      return t;
    }

    std::vector<Cell3> refsToCells(const LayerModel & lm, const std::vector<CellRef> & refs) {
      std::vector<Cell3> out;
      out.reserve(refs.size());
      for (const CellRef & r : refs) {
        const auto & v = lm.cells(r.layer)[r.index].voxel;
        out.push_back({ v[0], v[1], v[2] });
      }
      std::sort(out.begin(), out.end());
      out.erase(std::unique(out.begin(), out.end()), out.end());
      return out;
    }
  }

  bool layerHasVoxels(const voxel_c & shape, Plane p, int layer) {
    if (shape.getGridType()->isDescribed()) {
      if (p != Plane::XY || layer < 0)
        return false;
      const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
      for (const LayerCell & c : lm.cells(unsigned(layer)))
        if (shape.getState(unsigned(c.voxel[0]), unsigned(c.voxel[1]), unsigned(c.voxel[2])) != voxel_c::VX_EMPTY)
          return true;
      return false;
    }
    const PlaneAxes a = planeAxes(p);
    const std::array<int, 3> d = dimsOf(shape);
    if (layer < 0 || layer >= d[size_t(a.layer)])
      return false;
    for (int r = 0; r < d[size_t(a.row)]; r++)
      for (int c = 0; c < d[size_t(a.col)]; c++) {
        const Cell3 v = voxelAt(p, c, r, layer);
        if (shape.getState(unsigned(v.x), unsigned(v.y), unsigned(v.z)) != voxel_c::VX_EMPTY)
          return true;
      }
    return false;
  }

  std::optional<Tool> quickTool(Platform p, ModifierKeys m) {
    /* macOS: Command (Qt's control) is Variable and Option (Qt's alt)
     * erases -- not Control, whose click is the secondary click there
     * (overview/04 section 6; product decision 2026-10-28) */
    const bool erase = p == Platform::Mac ? m.alt : m.control;
    const bool variable = p == Platform::Mac ? m.control : m.alt;
    if (erase)
      return Tool::Erase;
    if (variable)
      return Tool::Variable;
    if (m.shift)
      return Tool::Fixed;
    return std::nullopt;
  }

  Tool toolInEffect(Tool active, Platform p, ModifierKeys m, bool rightButton) {
    if (rightButton)
      return Tool::Erase;
    return quickTool(p, m).value_or(active);
  }

  std::vector<Cell3> areaCells(const voxel_c & shape, Plane p, int layer, int c0, int r0, int c1, int r1,
                               const Modifiers & m) {
    if (shape.getGridType()->isDescribed()) {
      if (p != Plane::XY || layer < 0 || c0 < 0 || c1 < 0)
        return {};
      const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
      const unsigned int n = static_cast<unsigned int>(lm.cells(unsigned(layer)).size());
      if (unsigned(c0) >= n || unsigned(c1) >= n)
        return {};
      return refsToCells(lm, lm.region(unsigned(layer), lm.centre(unsigned(layer), unsigned(c0)),
                                       lm.centre(unsigned(layer), unsigned(c1)), layerTools(m)));
    }
    const std::array<int, 3> dims{ int(shape.getX()), int(shape.getY()), int(shape.getZ()) };
    auto inside = [&](const Cell3 & c) {
      return c.x >= 0 && c.y >= 0 && c.z >= 0 && c.x < dims[0] && c.y < dims[1] && c.z < dims[2] &&
             shape.validCoordinate(c.x, c.y, c.z);
    };
    int from = std::min(c0, c1), to = std::max(c0, c1);
    const bool disc = shape.getGridType()->getType() == gridType_c::GT_CYLINDER && p == Plane::XY;
    if (disc && 2 * (to - from) > dims[0]) {
      // shorter across sector 0
      std::swap(from, to);
      to += dims[0];
    }
    std::set<Cell3> out;
    for (int col = from; col <= to; col++)
      for (int row = std::min(r0, r1); row <= std::max(r0, r1); row++) {
        const Cell3 t = voxelAt(p, disc ? col % dims[0] : col, row, layer);
        if (!inside(t))
          continue;
        for (const Cell3 & c : expand(shape, t, m))
          if (inside(c))
            out.insert(c);
      }
    return { out.begin(), out.end() };
  }

  std::vector<Cell3> expand(const voxel_c & shape, Cell3 t, const Modifiers & m) {
    if (shape.getGridType()->isDescribed()) {
      const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
      const int l = lm.layerOf(t.x, t.y, t.z);
      if (l < 0)
        return inside(shape, t) ? std::vector<Cell3>{ t } : std::vector<Cell3>{};
      const auto & cs = lm.cells(unsigned(l));
      for (unsigned int i = 0; i < cs.size(); i++)
        if (cs[i].voxel[0] == t.x && cs[i].voxel[1] == t.y && cs[i].voxel[2] == t.z) {
          const Point2 c = lm.centre(unsigned(l), i);
          return refsToCells(lm, lm.region(unsigned(l), c, c, layerTools(m)));
        }
      return inside(shape, t) ? std::vector<Cell3>{ t } : std::vector<Cell3>{};
    }
    Modifiers has = m;
    for (int a = 0; a < 3; a++)
      has.mirror[size_t(a)] = m.mirror[size_t(a)] && (mirrorAxes(shape.getGridType()->getType()) & (1 << a));
    return expand(t, dimsOf(shape), has);
  }

  std::vector<Cell3> expandCell(const voxel_c & shape, Plane p, int layer, int col, int row, const Modifiers & m) {
    if (shape.getGridType()->isDescribed()) {
      if (p != Plane::XY || layer < 0 || col < 0 || row != 0)
        return {};
      const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
      if (unsigned(col) >= lm.cells(unsigned(layer)).size())
        return {};
      const Point2 c = lm.centre(unsigned(layer), unsigned(col));
      return refsToCells(lm, lm.region(unsigned(layer), c, c, layerTools(m)));
    }
    return expand(shape, voxelAt(p, col, row, layer), m);
  }

  CellPlace cellPlace(const voxel_c & shape, Plane p, int layer, int col, int row) {
    if (col < 0 || row < 0)
      return {};
    if (!shape.getGridType()->isDescribed())
      return { double(col), double(row), true };
    if (p != Plane::XY || layer < 0 || row != 0)
      return {};
    const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
    if (unsigned(col) >= lm.cells(unsigned(layer)).size())
      return {};
    const Point2 c = lm.centre(unsigned(layer), unsigned(col));
    return { c.x, c.y, true };
  }

  CellNumber cellNear(const voxel_c & shape, Plane p, int layer, CellPlace at) {
    if (!at.valid)
      return {};
    if (!shape.getGridType()->isDescribed())
      return { int(std::lround(at.x)), int(std::lround(at.y)) };
    if (p != Plane::XY || layer < 0)
      return {};
    const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
    CellNumber best;
    double bestD = 0;
    for (unsigned int i = 0; i < lm.cells(unsigned(layer)).size(); i++) {
      const Point2 c = lm.centre(unsigned(layer), i);
      const double d = std::hypot(c.x - at.x, c.y - at.y);
      if (best.col < 0 || d < bestD - 1e-9) {
        best = { int(i), 0 };
        bestD = d;
      }
    }
    return best;
  }

  bool mirrorAvailable(const voxel_c & shape, int axis) {
    if (axis < 0 || axis > 2)
      return false;
    if (!shape.getGridType()->isDescribed())
      return true;
    Modifiers m;
    m.mirror[size_t(axis)] = true;
    return cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ()).hasMirror(layerTools(m));
  }

  int missingMirrors(const voxel_c & shape, Plane p, int layer, int col, int row, const Modifiers & m) {
    if (!shape.getGridType()->isDescribed() || p != Plane::XY || layer < 0 || col < 0 || row != 0)
      return 0;
    const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
    if (unsigned(col) >= lm.cells(unsigned(layer)).size())
      return 0;
    const Point2 c = lm.centre(unsigned(layer), unsigned(col));
    unsigned int missing = 0;
    lm.region(unsigned(layer), c, c, layerTools(m), &missing);
    return int(missing);
  }

  std::vector<Cell3> expand(Cell3 t, std::array<int, 3> dims, const Modifiers & m) {
    std::vector<Cell3> s;
    for (int a = 0; a < 3; a++)
      if (dims[size_t(a)] <= 0)
        return s;
    s.push_back(t);
    // Span first: the whole line along each spanned axis
    for (int a = 0; a < 3; a++) {
      if (!m.span[size_t(a)])
        continue;
      std::vector<Cell3> next;
      for (const Cell3 & c : s)
        for (int v = 0; v < dims[size_t(a)]; v++) {
          Cell3 n = c;
          (a == 0 ? n.x : a == 1 ? n.y : n.z) = v;
          next.push_back(n);
        }
      s = std::move(next);
    }
    // then Mirror about each mirrored axis's centre plane
    for (int a = 0; a < 3; a++) {
      if (!m.mirror[size_t(a)])
        continue;
      const size_t n = s.size();
      for (size_t i = 0; i < n; i++) {
        Cell3 c = s[i];
        int & v = (a == 0 ? c.x : a == 1 ? c.y : c.z);
        v = dims[size_t(a)] - 1 - v;
        s.push_back(c);
      }
    }
    std::erase_if(s, [&](const Cell3 & c) {
      return c.x < 0 || c.y < 0 || c.z < 0 || c.x >= dims[0] || c.y >= dims[1] || c.z >= dims[2];
    });
    std::sort(s.begin(), s.end());
    s.erase(std::unique(s.begin(), s.end()), s.end());
    return s;
  }

  bool applyTool(voxel_c & shape, const std::vector<Cell3> & cells, Tool t, unsigned int colour) {
    if (colour >= 64)
      colour = 0;
    bool changed = false;
    BatchedBounds batch(shape);
    for (const Cell3 & c : cells) {
      if (!inside(shape, c))
        continue;
      const unsigned x = unsigned(c.x), y = unsigned(c.y), z = unsigned(c.z);
      const int state = shape.getState(x, y, z);
      switch (t) {
        case Tool::Fixed:
        case Tool::Variable: {
          const int want = t == Tool::Fixed ? voxel_c::VX_FILLED : voxel_c::VX_VARIABLE;
          if (state != want) {
            shape.setState(x, y, z, want);
            changed = true;
          }
          if (shape.getColor(x, y, z) != colour) {
            shape.setColor(x, y, z, colour);
            changed = true;
          }
          break;
        }
        case Tool::Erase:
          if (state != voxel_c::VX_EMPTY) {
            shape.setState(x, y, z, voxel_c::VX_EMPTY);
            shape.setColor(x, y, z, 0);
            changed = true;
          }
          break;
        case Tool::Paint:
          if (state != voxel_c::VX_EMPTY && shape.getColor(x, y, z) != colour) {
            shape.setColor(x, y, z, colour);
            changed = true;
          }
          break;
      }
    }
    return changed;
  }

  Cell3 originCell(const voxel_c & shape) {
    // the nearest cell to the origin, by the sum of its coordinates
    const int n = int(shape.getX() + shape.getY() + shape.getZ());
    for (int s = 0; s <= n; s++)
      for (int x = 0; x <= s && x < int(shape.getX()); x++)
        for (int y = 0; x + y <= s && y < int(shape.getY()); y++) {
          const int z = s - x - y;
          if (z < int(shape.getZ()) && shape.validCoordinate(x, y, z))
            return { x, y, z };
        }
    return { 0, 0, 0 };
  }

  std::unique_ptr<voxel_c> layerCells(const voxel_c & shape, Plane p, int layer) {
    std::unique_ptr<voxel_c> v(shape.getGridType()->getVoxel(shape.getX(), shape.getY(), shape.getZ(), voxel_c::VX_EMPTY));
    if (shape.getGridType()->isDescribed()) {
      if (p != Plane::XY || layer < 0)
        return v;
      const LayerModel & lm = cachedLayerModel(*shape.getGridType(), shape.getX(), shape.getY(), shape.getZ());
      for (const LayerCell & c : lm.cells(unsigned(layer)))
        v->setState(unsigned(c.voxel[0]), unsigned(c.voxel[1]), unsigned(c.voxel[2]), voxel_c::VX_FILLED);
      return v;
    }
    const int axis = layerAxis(p);
    const int dims[3] = { int(shape.getX()), int(shape.getY()), int(shape.getZ()) };
    if (layer < 0 || layer >= dims[axis])
      return v;
    int c[3];
    c[axis] = layer;
    const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    for (c[a1] = 0; c[a1] < dims[a1]; c[a1]++)
      for (c[a2] = 0; c[a2] < dims[a2]; c[a2]++)
        if (v->validCoordinate(c[0], c[1], c[2]))
          v->setState(unsigned(c[0]), unsigned(c[1]), unsigned(c[2]), voxel_c::VX_FILLED);
    return v;
  }

  Target3d target3d(const voxel_c & shape, Tool t, const PickHit & voxel, const PickHit & slab, bool slabShown) {
    Target3d out;
    auto cellOf = [&](std::uint32_t index) {
      unsigned int x = 0, y = 0, z = 0;
      shape.indexToXYZ(index, &x, &y, &z);
      return Cell3{ int(x), int(y), int(z) };
    };
    const bool useSlab = slabShown && slab.hit;
    // a voxel under the pointer decides, wherever the slab is (product
    // decision 2026-10-28): the face the pointer is on
    if (voxel.hit) {
      const Cell3 hit = cellOf(voxel.voxel);
      out.voxel = voxel.voxel;
      out.face = voxel.face;
      if (t == Tool::Erase || t == Tool::Paint) {
        out.source = TargetSource::Face;
        out.cell = hit;
        return out;
      }
      int nx, ny, nz;
      if (shape.getNeighbor(unsigned(voxel.face), 0, hit.x, hit.y, hit.z, &nx, &ny, &nz) && inside(shape, { nx, ny, nz })) {
        out.source = TargetSource::Face;
        out.cell = { nx, ny, nz };
      } else {
        out.source = TargetSource::Rejected;
        out.cell = hit;
      }
      return out;
    }
    if (useSlab) {
      out.source = TargetSource::Slab;
      out.cell = cellOf(slab.voxel);
      return out;
    }
    if (!slabShown && shape.countState(voxel_c::VX_FILLED) + shape.countState(voxel_c::VX_VARIABLE) == 0) {
      out.source = TargetSource::Origin;
      out.cell = originCell(shape);
    }
    return out;
  }

  std::vector<GhostCell> previewTool(const voxel_c & shape, const std::vector<Cell3> & cells, Tool t, unsigned int colour) {
    if (colour >= 64)
      colour = 0;
    std::vector<GhostCell> out;
    for (const Cell3 & c : cells) {
      if (!inside(shape, c))
        continue;
      const unsigned x = unsigned(c.x), y = unsigned(c.y), z = unsigned(c.z);
      const int state = shape.getState(x, y, z);
      const bool sameColour = shape.getColor(x, y, z) == colour;
      switch (t) {
        case Tool::Fixed:
        case Tool::Variable: {
          const int want = t == Tool::Fixed ? voxel_c::VX_FILLED : voxel_c::VX_VARIABLE;
          if (state == voxel_c::VX_EMPTY)
            out.push_back({ c, GhostKind::Place });
          else if (state != want || !sameColour)
            out.push_back({ c, GhostKind::Replace });
          break;
        }
        case Tool::Erase:
          if (state != voxel_c::VX_EMPTY)
            out.push_back({ c, GhostKind::Erase });
          break;
        case Tool::Paint:
          if (state != voxel_c::VX_EMPTY && !sameColour)
            out.push_back({ c, GhostKind::Paint });
          break;
      }
    }
    return out;
  }

  int cellSize(double areaW, double areaH, double unitsW, double unitsH, double cellUnits) {
    if (unitsW <= 0 || unitsH <= 0)
      return 16;
    const double s = std::floor(std::min((areaW - 70) / unitsW, (areaH - 60) / unitsH));
    return int(std::clamp(s, std::ceil(16.0 / std::max(1.0, cellUnits)), 120.0));
  }

  int sizeStep(gridType_c::gridType type) {
    switch (type) {
      case gridType_c::GT_RHOMBIC: return 5;
      case gridType_c::GT_TETRA_OCTA: return 3;
      case gridType_c::GT_BRICKS:
      case gridType_c::GT_TRIANGULAR_PRISM:
      case gridType_c::GT_SPHERES:
      // the described grids, and the legacy prism grid, which no loaded puzzle has
      case gridType_c::GT_HEXAGONAL_PRISM:
      case gridType_c::GT_CAIRO_PRISM:
      case gridType_c::GT_RHOMBIC_TETRAHEDRA:
      case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA:
      case gridType_c::GT_DESCRIBED_BRICKS:
      case gridType_c::GT_LEGACY_TRIANGULAR_PRISM:
      case gridType_c::GT_CYLINDER:
      case gridType_c::GT_NUM_GRIDS:
        return 1;
    }
    return 1;
  }

  int gridSteps(const voxel_c & shape, int axis) {
    const int step = sizeStep(shape.getGridType()->getType());
    const std::array<int, 3> d = dimsOf(shape);
    return (d[size_t(std::clamp(axis, 0, 2))] + step - 1) / step;
  }

  ResizeResult resizeShape(voxel_c & shape, int axis, int steps) {
    if (axis < 0 || axis > 2 || !(sizeAxes(shape.getGridType()->getType()) & (1 << axis)))
      return ResizeResult::Unchanged;
    const int step = sizeStep(shape.getGridType()->getType());
    std::array<int, 3> d = dimsOf(shape);
    const int want = std::clamp(steps, 1, maxGridSteps) * step;
    if (want == d[size_t(axis)])
      return ResizeResult::Unchanged;
    // a shrink must not cut a voxel off (OQ-5: refuse, do not clip)
    const bool empty = shape.countState(voxel_c::VX_EMPTY) == shape.getXYZ();
    if (want < d[size_t(axis)] && !empty) {
      const int top = axis == 0 ? int(shape.boundX2()) : axis == 1 ? int(shape.boundY2()) : int(shape.boundZ2());
      if (top >= want)
        return ResizeResult::Blocked;
    }
    d[size_t(axis)] = want;
    shape.resize(unsigned(d[0]), unsigned(d[1]), unsigned(d[2]), 0);
    return ResizeResult::Changed;
  }

  ResizeAllResult resizeAllShapes(puzzle_c & p, int axis, int deltaSteps) {
    ResizeAllResult r;
    if (deltaSteps == 0 || axis < 0 || axis > 2)
      return r;
    for (unsigned s = 0; s < p.getNumberOfShapes(); s++) {
      voxel_c & v = *p.getShape(s);
      switch (resizeShape(v, axis, gridSteps(v, axis) + deltaSteps)) {
        case ResizeResult::Changed: r.changed++; break;
        case ResizeResult::Blocked: r.blocked++; break;
        case ResizeResult::Unchanged: break;
      }
    }
    return r;
  }
}
