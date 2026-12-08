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
#include "xmpuzzle_v3_bridge.h"

#include "v3_grids.h"
#include "xmpuzzle_v3.h"

#include "../assembler.h"
#include "../assembly.h"
#include "../cylindergrid.h"
#include "../disassembly.h"
#include "../gridtype.h"
#include "../latticegridinfo.h"
#include "../problem.h"
#include "../solver/sphereturns.h"
#include "../puzzle.h"
#include "../rotationgeometry.h"
#include "../rotationtables.h"
#include "../solution.h"
#include "../symmetries.h"
#include "../voxel.h"

#include "../../tools/xml.h"

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>

namespace v3 {

/* ===================================================================== */
/* access to internals                                                    */
/* ===================================================================== */

struct BridgeAccess {
  /* problem_c's solve record */
  static solveState_e solveState(const problem_c & p) { return p.solveState.load(); }
  static unsigned long numAssemblies(const problem_c & p) { return p.numAssemblies.load(); }
  static unsigned long numSolutions(const problem_c & p) { return p.numSolutions.load(); }
  static unsigned long usedTime(const problem_c & p) { return p.usedTime.load(); }
  static std::optional<std::string> rotationMode(const problem_c & p)
  {
    std::lock_guard<std::recursive_mutex> guard(p.solutionMutex);
    if (p.solveRotationModeMixed)
      return std::string("mixed");
    if (p.solveRotationMode)
      return std::string(rotationModeName(*p.solveRotationMode));
    return std::nullopt;
  }
  /* engine and state of the paused search, the live assembler's or the one
   * kept from loading */
  static bool resumeState(const problem_c & p, std::string * engine, std::string * state)
  {
    if (p.assm) {
      auto [eng, st] = p.assm->saveState();
      if (eng.empty())
        return false;
      *engine = std::move(eng);
      *state = std::move(st);
      return true;
    }
    if (!p.resumeData_.state.empty() && !p.resumeData_.engine.empty()) {
      *engine = p.resumeData_.engine;
      *state = p.resumeData_.state;
      return true;
    }
    return false;
  }
  static const std::vector<std::unique_ptr<assembly_c>> & stash(const problem_c & p) { return p.resumeData_.pending; }
  /* the paused search's next discovery index, counted from 0 (as v2 keeps it) */
  static std::uint64_t nextSeq(const problem_c & p) { return p.resumeData_.nextSeq; }
  static void setNextSeq(problem_c & p, std::uint64_t n) { p.resumeData_.nextSeq = n; }

  static void setSolveRecord(problem_c & p, solveState_e st, unsigned long assemblies, unsigned long solutions,
                             unsigned long time, const std::optional<std::string> & mode)
  {
    p.solveState = st;
    p.numAssemblies = assemblies;
    p.numSolutions = solutions;
    p.usedTime = time;
    p.solveRotationModeMixed = false;
    p.solveRotationMode.reset();
    if (mode) {
      if (*mode == "mixed")
        p.solveRotationModeMixed = true;
      else
        p.solveRotationMode = rotationModeFromName(*mode);
    }
  }
  static void setResume(problem_c & p, const std::string & engine, const std::string & state)
  {
    p.resumeData_.engine = engine;
    p.resumeData_.state = state;
  }
  static void addStash(problem_c & p, std::unique_ptr<assembly_c> a) { p.resumeData_.pending.push_back(std::move(a)); }
  static void addSolution(problem_c & p, std::unique_ptr<solution_c> s) { p.solutions.push_back(std::move(s)); }

  static bool turnedBefore(const problem_c & p) { return p.turnedBefore(); }

  static const std::vector<unsigned int> & summaryValues(const separationInfo_c & s) { return s.values; }
  static const std::vector<unsigned int> & summaryRotations(const separationInfo_c & s) { return s.rotations; }
};

namespace {

/* the <workspace><param> with a shape's box on the grids other than bricks */
constexpr std::string_view kBoxParam = "box";

[[noreturn]] void unsupported(const std::string & what)
{
  throw FormatError("this puzzle uses " + what + ", which this version of BurrTools cannot hold yet");
}

using grids::Cell;
using N3 = std::array<int, 3>;

/* ===================================================================== */
/* the master grids and their cells                                       */
/* ===================================================================== */

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

class NativeGrid {
  public:
    explicit NativeGrid(const gridType_c * g) : gt(g), type(g->getType())
    {
      auto latticePeriod = [](gridType_c::gridType t) -> N3 {
        const auto & info = latticeGridInfo_c::get(t);
        N3 p = {1, 1, 1};
        for (int a = 0; a < 3; a++) {
          for (int k = 1; k <= 64; k++) {
            int v[3] = {0, 0, 0};
            v[a] = k;
            if (info.isLatticeVector(v[0], v[1], v[2])) {
              p[a] = k;
              break;
            }
          }
        }
        return p;
      };
      switch (type) {
        case gridType_c::GT_BRICKS: id = GridId::Bricks; period = {1, 1, 1}; break;
        case gridType_c::GT_TRIANGULAR_PRISM:
          id = GridId::TriangularPrism;
          period = latticePeriod(type);
          break;
        case gridType_c::GT_HEXAGONAL_PRISM:
          id = GridId::HexagonalPrism;
          period = latticePeriod(type);
          break;
        case gridType_c::GT_CAIRO_PRISM:
          id = GridId::CairoPrism;
          period = latticePeriod(type);
          break;
        case gridType_c::GT_SPHERES: id = GridId::Spheres; period = {2, 2, 2}; break;
        case gridType_c::GT_RHOMBIC: id = GridId::RhombicTetrahedra; period = {5, 5, 5}; break;
        case gridType_c::GT_RHOMBIC_TETRAHEDRA:
          id = GridId::RhombicTetrahedra;
          period = latticePeriod(type);
          break;
        case gridType_c::GT_TETRA_OCTA: id = GridId::OctahedralTetrahedra; period = {6, 6, 6}; break;
        case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA:
          id = GridId::OctahedralTetrahedra;
          period = latticePeriod(type);
          break;
        case gridType_c::GT_CYLINDER: id = GridId::Cylinder; period = {1, 1, 1}; break;
        default: throw FormatError("unknown grid type");
      }
    }

    const gridType_c * gt;
    gridType_c::gridType type;
    GridId id;
    N3 period;

    bool spheres(void) const { return id == GridId::Spheres; }
    bool bricks(void) const { return id == GridId::Bricks; }
    bool cylinder(void) const { return id == GridId::Cylinder; }

    /* the v3 cells of a native cell (two for rhombic) */
    void cells(int x, int y, int z, std::vector<Cell> & out) const
    {
      out.clear();
      switch (type) {
        case gridType_c::GT_BRICKS:
          out.push_back({{x, y, z}, 0});
          return;
        case gridType_c::GT_CYLINDER:
          out.push_back({{gt->cylinder().wrap(x), z, 0}, (unsigned int)y});
          return;
        case gridType_c::GT_SPHERES: {
          auto n = grids::sphereCell({x, y, z});
          if (!n) throw FormatError("a sphere at an odd coordinate");
          out.push_back({*n, 0});
          return;
        }
        case gridType_c::GT_TETRA_OCTA:
        case gridType_c::GT_TRIANGULAR_PRISM:
        case gridType_c::GT_HEXAGONAL_PRISM:
        case gridType_c::GT_CAIRO_PRISM:
        case gridType_c::GT_RHOMBIC_TETRAHEDRA:
        case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA:
          push({x, y, z}, out);
          return;
        case gridType_c::GT_RHOMBIC: {
          /* NG's importer: each native cell is two of NG's */
          const int qx = floorDiv(x, 5), qy = floorDiv(y, 5), qz = floorDiv(z, 5);
          int xr = x - 5 * qx, yr = y - 5 * qy, zr = z - 5 * qz;
          if (xr > 2) xr++;
          if (yr > 2) yr++;
          if (zr > 2) zr++;
          const int bx = 6 * qx + xr, by = 6 * qy + yr, bz = 6 * qz + zr;
          if (xr == 2) { push({bx, by, bz}, out); push({bx + 1, by, bz}, out); }
          if (yr == 2) { push({bx, by, bz}, out); push({bx, by + 1, bz}, out); }
          if (zr == 2) { push({bx, by, bz}, out); push({bx, by, bz + 1}, out); }
          if (out.size() != 2) throw FormatError("not a rhombic cell");
          return;
        }
        default:
          throw FormatError("unknown grid type");
      }
    }

    /* the native cell a v3 cell belongs to */
    N3 native(const Cell & c) const
    {
      N3 r;
      switch (type) {
        case gridType_c::GT_BRICKS:
          return c.n;
        case gridType_c::GT_CYLINDER:
          return {c.n[0], (int)c.k, c.n[1]};
        case gridType_c::GT_SPHERES:
          return grids::sphereCentre(c.n);
        case gridType_c::GT_TETRA_OCTA:
        case gridType_c::GT_TRIANGULAR_PRISM:
        case gridType_c::GT_HEXAGONAL_PRISM:
        case gridType_c::GT_CAIRO_PRISM:
        case gridType_c::GT_RHOMBIC_TETRAHEDRA:
        case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA:
          return grids::embedded(id, c);
        case gridType_c::GT_RHOMBIC: {
          const IVec3 e = grids::embedded(id, c);
          for (int i = 0; i < 3; i++) {
            const int q = floorDiv(e[i], 6), rr = e[i] - 6 * q;
            r[i] = 5 * q + (rr < 2 ? rr : rr <= 3 ? 2 : rr - 1);
          }
          std::vector<Cell> tmp;
          cells(r[0], r[1], r[2], tmp);
          if (std::find(tmp.begin(), tmp.end(), c) == tmp.end())
            unsupported("a rhombic tetrahedron that is not half of one of its rhombic cells");
          return r;
        }
        default:
          throw FormatError("unknown grid type");
      }
    }

  private:
    void push(const IVec3 & e, std::vector<Cell> & out) const
    {
      auto c = grids::cellAt(id, e);
      if (!c) throw FormatError("a native cell that is no cell of the v3 grid");
      out.push_back(*c);
    }
};

/* ===================================================================== */
/* frames: affine maps on cells (rotations only on bricks)                */
/* ===================================================================== */

struct Frame {
  int R[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  IVec3 T = {0, 0, 0};

  IVec3 vec(const IVec3 & v) const
  {
    return {R[0] * v[0] + R[1] * v[1] + R[2] * v[2], R[3] * v[0] + R[4] * v[1] + R[5] * v[2],
            R[6] * v[0] + R[7] * v[1] + R[8] * v[2]};
  }
  Cell operator()(const Cell & c) const
  {
    IVec3 n = vec(c.n);
    return {{n[0] + T[0], n[1] + T[1], n[2] + T[2]}, c.k};
  }
  bool identityRotation(void) const
  {
    static const int I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    return std::equal(R, R + 9, I);
  }
  /* this after o */
  Frame operator*(const Frame & o) const
  {
    Frame r;
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) {
        r.R[3 * i + j] = 0;
        for (int k = 0; k < 3; k++)
          r.R[3 * i + j] += R[3 * i + k] * o.R[3 * k + j];
      }
    IVec3 t = vec(o.T);
    for (int i = 0; i < 3; i++)
      r.T[i] = t[i] + T[i];
    return r;
  }
  Frame inverse(void) const
  {
    Frame r;
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++)
        r.R[3 * i + j] = R[3 * j + i];   // orthogonal
    IVec3 t = r.vec(T);
    for (int i = 0; i < 3; i++)
      r.T[i] = -t[i];
    return r;
  }
  static Frame translation(const IVec3 & d)
  {
    Frame f;
    f.T = d;
    return f;
  }
};

/* a quarter turn about axis through a doubled pivot (the 3D doubled point,
 * its axial coordinate unused) as a frame on brick cells */
Frame quarterTurnFrame(unsigned int axis, int hx, int hy, int hz, unsigned int sense)
{
  Frame f;
  for (int j = 0; j < 3; j++) {
    int v[3] = {0, 0, 0};
    v[j] = 1;
    rotationGeometry::quarterTurn(&v[0], &v[1], &v[2], axis, sense);
    for (int i = 0; i < 3; i++)
      f.R[3 * i + j] = v[i];
  }
  int x = 0, y = 0, z = 0;
  rotationGeometry::turnAbout(&x, &y, &z, hx, hy, hz, axis, sense);
  f.T = {x, y, z};
  return f;
}

/* in-plane frames: x -> (y, z), y -> (z, x), z -> (x, y) */
void planeAxes(unsigned int axis, unsigned int * u, unsigned int * v)
{
  *u = (axis + 1) % 3;
  *v = (axis + 2) % 3;
}

/* A turn's description, in some frame. */
struct TurnDesc {
  unsigned int axis = 0;
  double pivotU = 0, pivotV = 0;   ///< physical units (cell centres at n)
  double angle = 90;               ///< degrees
  std::vector<DVec3> waypoints;    ///< theta du dv, possibly empty
};

/* the same turn seen through a frame f (rotation part only matters for
 * the directions, the whole frame for the pivot) */
TurnDesc transformTurn(const Frame & f, const TurnDesc & t)
{
  if (f.identityRotation() && f.T == IVec3{0, 0, 0})
    return t;
  unsigned int u, v;
  planeAxes(t.axis, &u, &v);
  IVec3 ea = {0, 0, 0};
  ea[t.axis] = 1;
  IVec3 na = f.vec(ea);
  unsigned int axis2 = 0;
  int s = 1;
  for (unsigned int i = 0; i < 3; i++)
    if (na[i] != 0) { axis2 = i; s = na[i]; }
  unsigned int u2, v2;
  planeAxes(axis2, &u2, &v2);
  IVec3 eu = {0, 0, 0}, ev = {0, 0, 0};
  eu[u] = 1;
  ev[v] = 1;
  const IVec3 fu = f.vec(eu), fv = f.vec(ev);
  /* 2D map (du, dv) -> (du', dv') */
  const int m00 = fu[u2], m01 = fv[u2], m10 = fu[v2], m11 = fv[v2];

  TurnDesc r;
  r.axis = axis2;
  r.angle = s * t.angle;
  /* the pivot, a point with axial coordinate 0 */
  double p[3] = {0, 0, 0};
  p[u] = t.pivotU;
  p[v] = t.pivotV;
  double q[3];
  for (int i = 0; i < 3; i++)
    q[i] = f.R[3 * i] * p[0] + f.R[3 * i + 1] * p[1] + f.R[3 * i + 2] * p[2] + f.T[i];
  r.pivotU = q[u2];
  r.pivotV = q[v2];
  for (const auto & w : t.waypoints)
    r.waypoints.push_back({s * w[0], m00 * w[1] + m01 * w[2], m10 * w[1] + m11 * w[2]});
  return r;
}

/* the doubled pivot of a turn as integers; throws unless it is at a cube
 * centre or corner */
void doubledPivot(const TurnDesc & t, int * hx, int * hy, int * hz)
{
  const double du = t.pivotU * 2, dv = t.pivotV * 2;
  const long long iu = std::llround(du), iv = std::llround(dv);
  if (std::abs(du - iu) > 1e-9 || std::abs(dv - iv) > 1e-9 || std::abs(iu) > (1 << 20) || std::abs(iv) > (1 << 20) ||
      ((iu ^ iv) & 1))
    unsupported("a turn about a pivot other than a cube centre or corner");
  rotationGeometry::pivotOf(t.axis, static_cast<int>(iu), static_cast<int>(iv), hx, hy, hz);
}

/* ===================================================================== */
/* shapes, placements                                                     */
/* ===================================================================== */

struct Transformed {
  std::vector<N3> cells;   ///< sorted, in the transformed space
  N3 hot = {0, 0, 0};
};

class ShapeCache {
  public:
    ShapeCache(const puzzle_c & p, const NativeGrid & g) : puz(p), grid(g) {}

    /* the filled and variable native cells of a shape, sorted */
    const std::vector<N3> & native(unsigned int shape)
    {
      auto it = nat.find(shape);
      if (it != nat.end())
        return it->second;
      std::vector<N3> c;
      const voxel_c * v = puz.getShape(shape);
      for (unsigned int z = 0; z < v->getZ(); z++)
        for (unsigned int y = 0; y < v->getY(); y++)
          for (unsigned int x = 0; x < v->getX(); x++)
            if (!v->isEmpty(x, y, z))
              c.push_back({(int)x, (int)y, (int)z});
      std::sort(c.begin(), c.end());
      return nat.emplace(shape, std::move(c)).first->second;
    }

    /* the shape's v3 cells, sorted */
    const std::vector<Cell> & cells(unsigned int shape)
    {
      auto it = v3c.find(shape);
      if (it != v3c.end())
        return it->second;
      std::vector<Cell> r, tmp;
      for (const auto & n : native(shape)) {
        grid.cells(n[0], n[1], n[2], tmp);
        r.insert(r.end(), tmp.begin(), tmp.end());
      }
      std::sort(r.begin(), r.end());
      return v3c.emplace(shape, std::move(r)).first->second;
    }

    const Transformed & transformed(unsigned int shape, unsigned int trans)
    {
      auto key = std::make_pair(shape, trans);
      auto it = tr.find(key);
      if (it != tr.end())
        return it->second;
      std::unique_ptr<voxel_c> t(grid.gt->getVoxel(puz.getShape(shape)));
      if (!t->transform(trans))
        throw FormatError("a shape that cannot be turned");
      Transformed r;
      for (unsigned int z = 0; z < t->getZ(); z++)
        for (unsigned int y = 0; y < t->getY(); y++)
          for (unsigned int x = 0; x < t->getX(); x++)
            if (!t->isEmpty(x, y, z))
              r.cells.push_back({(int)x, (int)y, (int)z});
      std::sort(r.cells.begin(), r.cells.end());
      r.hot = {t->getHx(), t->getHy(), t->getHz()};
      return tr.emplace(key, std::move(r)).first->second;
    }

    /* the native world cells of a piece placed with (trans, pos), sorted */
    std::vector<N3> world(unsigned int shape, unsigned int trans, const N3 & pos)
    {
      const Transformed & t = transformed(shape, trans);
      std::vector<N3> r;
      r.reserve(t.cells.size());
      for (const auto & c : t.cells)
        r.push_back({c[0] + pos[0] - t.hot[0], c[1] + pos[1] - t.hot[1], c[2] + pos[2] - t.hot[2]});
      return r;
    }

    /* the native placement (trans, pos) that puts the shape onto exactly
     * the native world cells w (sorted), trying `prefer` first; false if
     * none does */
    bool solve(unsigned int shape, const std::vector<N3> & w, unsigned int prefer, unsigned int * trans, N3 * pos)
    {
      const unsigned int nt = grid.gt->getSymmetries()->getNumTransformations();
      const unsigned int maxPrefer = grid.spheres() ? grid.gt->sphereTurnCount() : nt;
      for (unsigned int i = 0; i <= nt; i++) {
        const unsigned int t = (i == 0) ? prefer : i - 1;
        if (i > 0 && t == prefer)
          continue;
        if (i == 0 ? t >= maxPrefer : t >= nt)
          continue;
        const Transformed & tc = transformed(shape, t);
        if (tc.cells.size() != w.size())
          return false;
        if (w.empty()) {
          *trans = t;
          *pos = tc.hot;
          return true;
        }
        const N3 d = {w[0][0] - tc.cells[0][0], w[0][1] - tc.cells[0][1], w[0][2] - tc.cells[0][2]};
        bool ok = true;
        for (size_t j = 0; j < w.size() && ok; j++)
          for (int a = 0; a < 3; a++)
            if (w[j][a] != tc.cells[j][a] + d[a])
              ok = false;
        /* pieces are only shifted along the axis of a cylinder */
        if (grid.cylinder() && (d[0] != 0 || d[1] != 0))
          ok = false;
        if (ok) {
          *trans = t;
          *pos = {d[0] + tc.hot[0], d[1] + tc.hot[1], d[2] + tc.hot[2]};
          return true;
        }
      }
      return false;
    }

  private:
    const puzzle_c & puz;
    const NativeGrid & grid;
    std::map<unsigned int, std::vector<N3>> nat;
    std::map<unsigned int, std::vector<Cell>> v3c;
    std::map<std::pair<unsigned int, unsigned int>, Transformed> tr;
};

std::vector<Cell> toCells(const NativeGrid & g, const std::vector<N3> & w)
{
  std::vector<Cell> r, tmp;
  for (const auto & n : w) {
    g.cells(n[0], n[1], n[2], tmp);
    r.insert(r.end(), tmp.begin(), tmp.end());
  }
  std::sort(r.begin(), r.end());
  return r;
}

std::vector<N3> toNative(const NativeGrid & g, const std::vector<Cell> & c)
{
  std::set<N3> s;
  for (const auto & x : c)
    s.insert(g.native(x));
  std::vector<N3> r(s.begin(), s.end());
  if (toCells(g, r) != c)
    unsupported("a rhombic tetrahedron without the other half of its rhombic cell");
  return r;
}

/* the translation d with b == a + d, none if there is none (both sorted) */
std::optional<IVec3> translationBetween(const std::vector<Cell> & a, const std::vector<Cell> & b)
{
  if (a.size() != b.size())
    return std::nullopt;
  if (a.empty())
    return IVec3{0, 0, 0};
  if (a[0].k != b[0].k)
    return std::nullopt;
  IVec3 d = {b[0].n[0] - a[0].n[0], b[0].n[1] - a[0].n[1], b[0].n[2] - a[0].n[2]};
  for (size_t i = 0; i < a.size(); i++)
    if (a[i].k != b[i].k || b[i].n[0] != a[i].n[0] + d[0] || b[i].n[1] != a[i].n[1] + d[1] ||
        b[i].n[2] != a[i].n[2] + d[2])
      return std::nullopt;
  return d;
}

/* refuses cells moved too far for the arithmetic of the moves after them */
void farAway(const std::vector<Cell> & cells)
{
  constexpr int kFar = 1 << 26;
  for (const auto & c : cells)
    if (std::abs(c.n[0]) > kFar || std::abs(c.n[1]) > kFar || std::abs(c.n[2]) > kFar)
      unsupported("a piece moved more than 2^26 cells away");
}

std::vector<Cell> applyFrame(const Frame & f, const std::vector<Cell> & c)
{
  std::vector<Cell> r;
  r.reserve(c.size());
  for (const auto & x : c)
    r.push_back(f(x));
  std::sort(r.begin(), r.end());
  return r;
}

/* ---- the native transformations and the v3 turns ---- */

struct TurnMap {
  std::vector<int> toTurn;                 ///< finite grids: per native transformation
  std::map<unsigned int, unsigned int> toTrans;
  std::vector<IntQuat> toQuat;             ///< spheres
  std::map<IntQuat, unsigned int> quatToTrans;
};

IntQuat quaternionOfMatrix(const double * m)
{
  /* Shepperd's method, then the smallest integer multiple */
  double w, x, y, z;
  const double tr = m[0] + m[4] + m[8];
  if (tr > 0) {
    double s = std::sqrt(tr + 1) * 2;
    w = s / 4; x = (m[7] - m[5]) / s; y = (m[2] - m[6]) / s; z = (m[3] - m[1]) / s;
  } else if (m[0] > m[4] && m[0] > m[8]) {
    double s = std::sqrt(1 + m[0] - m[4] - m[8]) * 2;
    w = (m[7] - m[5]) / s; x = s / 4; y = (m[1] + m[3]) / s; z = (m[2] + m[6]) / s;
  } else if (m[4] > m[8]) {
    double s = std::sqrt(1 + m[4] - m[0] - m[8]) * 2;
    w = (m[2] - m[6]) / s; x = (m[1] + m[3]) / s; y = s / 4; z = (m[5] + m[7]) / s;
  } else {
    double s = std::sqrt(1 + m[8] - m[0] - m[4]) * 2;
    w = (m[3] - m[1]) / s; x = (m[2] + m[6]) / s; y = (m[5] + m[7]) / s; z = s / 4;
  }
  for (long long n2 = 1; n2 <= 10000; n2++) {
    const double sc = std::sqrt((double)n2);
    IntQuat q = {std::llround(w * sc), std::llround(x * sc), std::llround(y * sc), std::llround(z * sc)};
    if (std::abs(w * sc - q[0]) > 1e-6 || std::abs(x * sc - q[1]) > 1e-6 || std::abs(y * sc - q[2]) > 1e-6 ||
        std::abs(z * sc - q[3]) > 1e-6)
      continue;
    if (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] != n2)
      continue;
    for (long long c : q)
      if (c != 0) {
        if (c < 0)
          for (auto & d : q) d = -d;
        break;
      }
    if (!canonicalQuaternion(q))
      continue;
    return q;
  }
  throw FormatError("a sphere transformation that is no rational rotation");
}

/* a pseudo random shape without symmetries for telling turns apart */
std::unique_ptr<voxel_c> probeShape(const NativeGrid & g, unsigned int seed)
{
  const unsigned int size = 12;
  std::unique_ptr<voxel_c> v(g.gt->getVoxel(size, size, size, voxel_c::VX_EMPTY));
  unsigned int s = seed * 2654435761u + 12345;
  unsigned int placed = 0;
  for (int tries = 0; tries < 10000 && placed < 9; tries++) {
    s = s * 1103515245u + 12345;
    const int x = (s >> 8) % size, y = (s >> 13) % size, z = (s >> 18) % size;
    if (v->validCoordinate(x, y, z) && v->isEmpty(x, y, z)) {
      v->setState(x, y, z, voxel_c::VX_FILLED);
      placed++;
    }
  }
  return v;
}

const TurnMap & turnMap(const NativeGrid & g)
{
  static std::mutex mtx;
  static std::map<gridType_c::gridType, TurnMap> cache;
  std::lock_guard<std::mutex> lock(mtx);
  auto it = cache.find(g.type);
  if (it != cache.end())
    return it->second;

  TurnMap m;
  const unsigned int nt = g.gt->getSymmetries()->getNumTransformations();

  if (g.spheres()) {
    std::unique_ptr<voxel_c> v(g.gt->getVoxel(1, 1, 1, voxel_c::VX_EMPTY));
    for (unsigned int t = 0; t < nt; t++) {
      double mat[9];
      v->getTransformMatrix(t, mat);
      IntQuat q = quaternionOfMatrix(mat);
      m.toQuat.push_back(q);
      m.quatToTrans.emplace(q, t);
    }
    return cache.emplace(g.type, std::move(m)).first->second;
  }

  const unsigned int nTurns = turnNames(turnGroup(g.id)).size();
  for (unsigned int seed = 1; seed < 64; seed++) {
    auto probe = probeShape(g, seed);
    std::vector<N3> nat;
    for (unsigned int z = 0; z < probe->getZ(); z++)
      for (unsigned int y = 0; y < probe->getY(); y++)
        for (unsigned int x = 0; x < probe->getX(); x++)
          if (!probe->isEmpty(x, y, z))
            nat.push_back({(int)x, (int)y, (int)z});
    const std::vector<Cell> base = toCells(g, nat);
    std::vector<int> res(nt, -1);
    bool ok = true;
    for (unsigned int t = 0; t < nt && ok; t++) {
      std::unique_ptr<voxel_c> c(g.gt->getVoxel(probe.get()));
      if (!c->transform(t)) { ok = false; break; }
      std::vector<N3> w;
      for (unsigned int z = 0; z < c->getZ(); z++)
        for (unsigned int y = 0; y < c->getY(); y++)
          for (unsigned int x = 0; x < c->getX(); x++)
            if (!c->isEmpty(x, y, z))
              w.push_back({(int)x, (int)y, (int)z});
      const std::vector<Cell> wc = toCells(g, w);
      int found = -1;
      for (unsigned int k = 0; k < nTurns; k++) {
        std::vector<Cell> tc;
        for (const auto & b : base)
          tc.push_back(grids::turnCell(g.id, k, b));
        std::sort(tc.begin(), tc.end());
        if (translationBetween(tc, wc)) {
          if (found >= 0) { ok = false; break; }   // the probe is symmetric
          found = static_cast<int>(k);
        }
      }
      if (found < 0)
        ok = false;
      res[t] = found;
    }
    if (!ok)
      continue;
    m.toTurn = res;
    for (unsigned int t = 0; t < nt; t++)
      m.toTrans.emplace(static_cast<unsigned int>(res[t]), t);
    if (m.toTrans.size() != nt)
      throw FormatError(std::string("the native turns of the ") + gridName(g.id) + " grid are not the v3 turns");
    return cache.emplace(g.type, std::move(m)).first->second;
  }
  throw FormatError(std::string("cannot match the native turns of the ") + gridName(g.id) + " grid");
}

/* ---- v3 placements ---- */

/* the v3 cells of a shape placed with a v3 orientation and t */
std::vector<Cell> placedCells(const NativeGrid & g, const std::vector<Cell> & shape, const Place & p)
{
  std::vector<Cell> r;
  r.reserve(shape.size());
  if (g.spheres()) {
    if (shape.empty())
      return r;
    long long n2;
    const auto M = grids::quaternionMatrixScaled(*p.q, &n2);
    const IVec3 v0 = grids::sphereCentre(shape[0].n);
    const IVec3 bt = grids::sphereCentre(p.t);
    for (const auto & c : shape) {
      const IVec3 v = grids::sphereCentre(c.n);
      const long long d[3] = {(long long)v[0] - v0[0], (long long)v[1] - v0[1], (long long)v[2] - v0[2]};
      IVec3 w;
      for (int i = 0; i < 3; i++) {
        const __int128 s = (__int128)M[3 * i] * d[0] + (__int128)M[3 * i + 1] * d[1] + (__int128)M[3 * i + 2] * d[2];
        if (s % n2 != 0)
          unsupported("a sphere turn that does not keep the piece on the sphere packing");
        const __int128 to = s / n2 + bt[i];
        if (to < INT_MIN || to > INT_MAX)
          unsupported("a piece placed further out than this program counts");
        w[i] = static_cast<int>(to);
      }
      auto n = grids::sphereCell(w);
      if (!n)
        unsupported("a sphere turn that does not keep the piece on the sphere packing");
      r.push_back({*n, 0});
    }
  } else if (g.cylinder()) {
    const cylinderGrid_t & cyl = g.gt->cylinder();
    const int dir = *p.rot == "flip" ? -1 : 1;
    for (const auto & c : shape)
      r.push_back({{cyl.wrap(dir * c.n[0] + p.t[0]), dir * c.n[1] + p.t[1], 0}, c.k});
  } else {
    const unsigned int turn = *grids::turnIndex(g.id, *p.rot);
    for (const auto & c : shape) {
      Cell x = grids::turnCell(g.id, turn, c);
      for (int i = 0; i < 3; i++)
        x.n[i] += p.t[i];
      r.push_back(x);
    }
  }
  std::sort(r.begin(), r.end());
  return r;
}

/* the v3 orientation and t of a native placement */
void toPlace(const NativeGrid & g, ShapeCache & sc, unsigned int shape, unsigned int trans, const N3 & pos, Place & out)
{
  const std::vector<Cell> & cells = sc.cells(shape);
  const std::vector<Cell> w = toCells(g, sc.world(shape, trans, pos));
  if (g.cylinder()) {
    const cylinderGrid_t & cyl = g.gt->cylinder();
    if (trans >= cyl.rotations())
      throw FormatError("a mirrored placement on a cylinder cannot be written");
    out.rot = trans >= cyl.sectors ? "flip" : "id";
    out.q.reset();
    out.t = {(int)(trans % cyl.sectors), 0, 0};
    const auto d = translationBetween(placedCells(g, cells, out), w);
    if (!d || (*d)[0] != 0)
      throw FormatError("a placement that is no turn of its shape");
    out.t[1] = (*d)[1];
    return;
  }
  if (g.spheres()) {
    const sphereTurn_t st = g.gt->sphereTurnOf(static_cast<trans_t>(trans));
    if (st.mirror)
      throw FormatError("a mirrored sphere placement cannot be written");
    out.q = IntQuat{ st.q[0], st.q[1], st.q[2], st.q[3] };
    out.rot.reset();
    if (cells.empty()) {
      out.t = {0, 0, 0};
      return;
    }
    Place probe = out;
    probe.t = {0, 0, 0};
    const std::vector<Cell> at0 = placedCells(g, cells, probe);
    auto d = translationBetween(at0, w);
    if (!d)
      throw FormatError("a sphere placement that is no turn of its shape");
    out.t = *d;
    return;
  }
  out.rot = turnNames(turnGroup(g.id))[turnMap(g).toTurn.at(trans)];
  out.q.reset();
  if (cells.empty()) {
    out.t = {0, 0, 0};
    return;
  }
  Place probe = out;
  probe.t = {0, 0, 0};
  auto d = translationBetween(placedCells(g, cells, probe), w);
  if (!d)
    throw FormatError("a placement that is no turn of its shape");
  out.t = *d;
}

/* ===================================================================== */
/* text                                                                   */
/* ===================================================================== */

/* text for an XML 1.0 file: older versions wrote comments and names in the
 * platform's 8-bit encoding, so text that is not UTF-8 (by isXmlText's rules:
 * no overlong forms, surrogates or code points above U+10FFFF) is taken as
 * Latin-1; the characters XML does not allow are dropped. So that
 * isXmlText(xmlText(s)) holds for every s, and a file can always be saved. */
std::string xmlText(const std::string & in)
{
  std::vector<std::uint32_t> cps;
  bool utf8 = true;
  for (size_t i = 0; i < in.size() && utf8;) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    const size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (len == 0 || i + len > in.size()) {
      utf8 = false;
      break;
    }
    std::uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
    for (size_t k = 1; k < len; k++) {
      const unsigned char d = static_cast<unsigned char>(in[i + k]);
      if ((d >> 6) != 2)
        utf8 = false;
      cp = cp << 6 | (d & 0x3F);
    }
    const std::uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < minimum[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
      utf8 = false;
    cps.push_back(cp);
    i += len;
  }
  if (!utf8)
    cps.assign(reinterpret_cast<const unsigned char *>(in.data()),
               reinterpret_cast<const unsigned char *>(in.data()) + in.size());   // Latin-1

  std::string out;
  for (std::uint32_t cp : cps) {
    if ((cp < 0x20 && cp != '\t' && cp != '\n' && cp != '\r') || cp == 0xFFFE || cp == 0xFFFF)
      continue;
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  return out;
}

/* ===================================================================== */
/* ids                                                                    */
/* ===================================================================== */

std::string colorId(unsigned int i) { return "c" + std::to_string(i + 1); }     // 0-based index
std::string shapeId(unsigned int i) { return "s" + std::to_string(i + 1); }
std::string partId(unsigned int i) { return "p" + std::to_string(i + 1); }

/* the piece ids of a problem, per global piece number */
std::vector<std::string> pieceIds(const problem_c & pr)
{
  std::vector<std::string> r;
  for (unsigned int p = 0; p < pr.getNumberOfParts(); p++) {
    const unsigned int mx = pr.getPartMaximum(p);
    for (unsigned int c = 0; c < mx; c++)
      r.push_back(mx == 1 ? partId(p) : partId(p) + "." + std::to_string(c + 1));
  }
  return r;
}

/* ===================================================================== */
/* toV3                                                                   */
/* ===================================================================== */

Shape toShape(const NativeGrid & g, const voxel_c & v, unsigned int idx)
{
  Shape s;
  s.id = shapeId(idx);
  if (!v.getName().empty())
    s.name = xmlText(v.getName());
  s.weight = v.getWeight();
  if (g.bricks())
    s.workspace = Workspace{IVec3{0, 0, 0}, IVec3{(int)v.getX(), (int)v.getY(), (int)v.getZ()}, {}};
  else          // the box is no box of cells here: BurrTools' own, in its voxels
    s.workspace = Workspace{std::nullopt, std::nullopt,
                            {{std::string(kBoxParam), std::to_string(v.getX()) + " " + std::to_string(v.getY()) + " " +
                                                          std::to_string(v.getZ())}}};

  if (g.cylinder())
    s.workspace = Workspace{IVec3{0, 0, 0}, IVec3{(int)v.getX(), (int)v.getZ(), 1}, {}};

  std::vector<Cell> tmp;
  for (unsigned int z = 0; z < v.getZ(); z++)
    for (unsigned int y = 0; y < v.getY(); y++)
      for (unsigned int x = 0; x < v.getX(); x++) {
        if (v.isEmpty(x, y, z))
          continue;
        g.cells(x, y, z, tmp);
        const unsigned int col = v.getColor(x, y, z);
        for (const auto & c : tmp) {
          ShapeCell sc;
          sc.n = c.n;
          sc.k = c.k;
          sc.state = v.getState(x, y, z) == voxel_c::VX_VARIABLE ? CellState::Variable : CellState::Filled;
          if (col)
            sc.color = colorId(col - 1);
          s.cells.push_back(sc);
        }
      }
  std::sort(s.cells.begin(), s.cells.end(), [](const ShapeCell & a, const ShapeCell & b) {
    return a.n != b.n ? a.n < b.n : a.k < b.k;
  });
  return s;
}

class ToV3 {
  public:
    ToV3(const puzzle_c & p) : puz(p), grid(p.getGridType()), shapes(p, grid) {}
    Document run(void);

  private:
    const puzzle_c & puz;
    NativeGrid grid;
    ShapeCache shapes;

    Problem problem(const problem_c & pr, unsigned int idx);
    Assembly assembly(const problem_c & pr, const assembly_c & a, const std::vector<std::string> & ids);
    Stage stage(const problem_c & pr, const assembly_c & a, const separation_c & s, Frame F,
                const std::vector<std::string> & ids);
    Stage cylinderStage(const separation_c & s, const std::vector<std::string> & ids);
};

Document ToV3::run(void)
{
  Document doc;
  doc.grid = grid.id;
  if (grid.cylinder())
    doc.cylinder = Cylinder{grid.gt->cylinder().sectors, grid.gt->cylinder().radii};

  Meta m;
  m.generator = Generator{"BurrTools", burrToolsVersion(), std::string(releasesUrl)};
  if (!puz.getComment().empty())
    m.comment = Comment{xmlText(puz.getComment()), puz.getCommentPopup()};
  doc.meta = m;

  for (unsigned int i = 0; i < puz.colorNumber(); i++) {
    unsigned char r, gg, b;
    puz.getColor(i, &r, &gg, &b);
    doc.colors.push_back({colorId(i), (std::uint32_t)r << 16 | (std::uint32_t)gg << 8 | b, std::nullopt});
  }

  for (unsigned int i = 0; i < puz.getNumberOfShapes(); i++)
    doc.shapes.push_back(toShape(grid, *puz.getShape(i), i));

  for (unsigned int i = 0; i < puz.getNumberOfProblems(); i++)
    doc.problems.push_back(problem(*puz.getProblem(i), i));

  return doc;
}

Assembly ToV3::assembly(const problem_c & pr, const assembly_c & a, const std::vector<std::string> & ids)
{
  Assembly r;
  for (unsigned int i = 0; i < a.placementCount() && i < ids.size(); i++) {
    if (!a.isPlaced(i))
      continue;
    const unsigned int part = pr.getPartIdToPieceId(i);
    Place p;
    p.id = ids[i];
    p.part = partId(part);
    toPlace(grid, shapes, pr.getShapeIdOfPart(part), a.getTransformation(i), {a.getX(i), a.getY(i), a.getZ(i)}, p);
    r.places.push_back(std::move(p));
  }
  return r;
}

Stage ToV3::stage(const problem_c & pr, const assembly_c & a, const separation_c & s, Frame F,
                  const std::vector<std::string> & ids)
{
  const unsigned int np = s.getPieceNumber();
  Stage st;
  for (unsigned int j = 0; j < np; j++)
    st.pieces.push_back(ids.at(s.getPieceName(j)));

  auto shapeOf = [&](unsigned int j) { return pr.getShapeIdOfPart(pr.getPartIdToPieceId(s.getPieceName(j))); };
  auto transOf = [&](const state_c * state, unsigned int j) {
    return state->hasTrans() ? state->getTrans(j) : (unsigned int)a.getTransformation(s.getPieceName(j));
  };
  /* the master world cells and the v3 cells of every piece in a state */
  auto masterCells = [&](unsigned int i, unsigned int j) {
    const state_c * state = s.getState(i);
    return toCells(grid, shapes.world(shapeOf(j), transOf(state, j), {state->getX(j), state->getY(j), state->getZ(j)}));
  };

  const unsigned int moves = s.getMoves();
  std::vector<std::vector<Cell>> cur(np);
  for (unsigned int j = 0; j < np; j++)
    cur[j] = applyFrame(F, masterCells(0, j));

  for (unsigned int i = 0; i + 1 < moves; i++) {
    const state_c * next = s.getState(i + 1);
    std::optional<Move> move;
    const stateRotation_t * r = next->getRotation();
    Frame Fnext = F;
    std::vector<bool> movedV3(np, false);
    if (r) {
      if (!grid.bricks())
        throw FormatError("a turn off the cube grid");
      /* the pieces that follow the certified path: inverted, the others */
      std::vector<bool> inR(np, false);
      for (unsigned int p : r->pieces)
        if (p < np) inR[p] = true;
      Turn t;
      for (unsigned int j = 0; j < np; j++)
        if (inR[j] != r->inverse) {
          t.pieces.push_back(st.pieces[j]);
          movedV3[j] = true;
        }
      TurnDesc d;
      d.axis = r->axis;
      d.pivotU = r->pivotU / 2.0;
      d.pivotV = r->pivotV / 2.0;
      d.angle = r->path.sense == 0 ? 90 : -90;
      if (r->path.kind != rotationGeometry::PATH_PURE || !r->path.waypoints.empty()) {
        /* the file's angles are in degrees; the ends are exact */
        for (const auto & w : rotationGeometry::makePath(r->path))
          d.waypoints.push_back({w.theta * (180 / std::numbers::pi) + 0.0, w.du + 0.0, w.dv + 0.0});
        if (d.waypoints.size() >= 2) {
          d.waypoints.front() = {0, 0, 0};
          d.waypoints.back() = {d.angle, 0, 0};
        }
        if (d.waypoints.size() == 2)
          d.waypoints.clear();   // the pure turn
      }
      const TurnDesc v = transformTurn(F, d);
      t.axis = v.axis;
      t.pivotU = v.pivotU;
      t.pivotV = v.pivotV;
      t.angle = v.angle;
      t.waypoints = v.waypoints;
      /* the master frame's motion of the path's pieces; inverted, master
       * moved the others the other way, and the v3 frame follows */
      int hx, hy, hz;
      rotationGeometry::pivotOf(r->axis, r->pivotU, r->pivotV, &hx, &hy, &hz);
      const Frame fwd = quarterTurnFrame(r->axis, hx, hy, hz, r->path.sense);
      if (r->inverse)
        Fnext = F * fwd;
      move = std::move(t);

      /* check: the v3 turn's pieces turned, the others stayed */
      int vx, vy, vz;
      doubledPivot(v, &vx, &vy, &vz);
      const Frame v3turn = quarterTurnFrame(v.axis, vx, vy, vz, v.angle > 0 ? 0 : 1);
      for (unsigned int j = 0; j < np; j++) {
        const std::vector<Cell> now = applyFrame(Fnext, masterCells(i + 1, j));
        const std::vector<Cell> expect = movedV3[j] ? applyFrame(v3turn, cur[j]) : cur[j];
        if (now != expect)
          throw FormatError("a turn in a disassembly does not match its states");
        cur[j] = now;
      }
    } else {
      std::vector<std::vector<Cell>> now(np);
      std::vector<IVec3> delta(np);
      bool stays = false;
      for (unsigned int j = 0; j < np; j++) {
        now[j] = applyFrame(F, masterCells(i + 1, j));
        std::optional<IVec3> d = translationBetween(cur[j], now[j]);
        if (!d)
          throw FormatError("a piece that changes shape between two states of a disassembly");
        delta[j] = *d;
        stays = stays || *d == IVec3{0, 0, 0};
      }
      /* when every piece moved (older files move both halves apart), the
       * first piece's motion is the frame's: the others move relative to it */
      if (!stays) {
        const IVec3 d0 = delta[0];
        Fnext = Frame::translation({-d0[0], -d0[1], -d0[2]}) * F;
        for (unsigned int j = 0; j < np; j++) {
          for (int c = 0; c < 3; c++)
            delta[j][c] -= d0[c];
          now[j] = applyFrame(Fnext, masterCells(i + 1, j));
        }
      }
      std::map<IVec3, PieceList> byDelta;
      for (unsigned int j = 0; j < np; j++) {
        if (delta[j] != IVec3{0, 0, 0})
          byDelta[delta[j]].push_back(st.pieces[j]);
        cur[j] = std::move(now[j]);
      }
      if (byDelta.size() > 1) {
        CoordinatedStep cs;
        for (const auto & [dn, pcs] : byDelta)
          cs.moves.emplace_back(Slide{pcs, dn});
        move = std::move(cs);
      } else if (!byDelta.empty()) {
        move = Slide{byDelta.begin()->second, byDelta.begin()->first};
      }
    }
    F = Fnext;
    if (move)
      st.moves.push_back(std::move(*move));
  }

  /* the separation: removed pieces moved by 20000 times their direction */
  {
    const state_c * last = s.getState(moves);
    const state_c * prev = s.getState(moves - 1);
    std::map<IVec3, PieceList> byDir;
    for (unsigned int j = 0; j < np; j++) {
      if (!last->pieceRemoved(j))
        continue;
      /* this version adds 20000 times the direction; older ones added
       * 10000 or 30000 in the direction's sign (the animation goes by the
       * sign, disasmToMoves_c) */
      const int dd[3] = {last->getX(j) - prev->getX(j), last->getY(j) - prev->getY(j), last->getZ(j) - prev->getZ(j)};
      const int lv[3] = {last->getX(j), last->getY(j), last->getZ(j)};
      IVec3 exact, sign;
      bool divisible = true;
      for (int a = 0; a < 3; a++) {
        divisible = divisible && dd[a] % 20000 == 0;
        exact[a] = dd[a] / 20000;
        sign[a] = lv[a] > 10000 ? 1 : lv[a] < -10000 ? -1 : 0;
      }
      std::vector<IVec3> candidates;
      if (divisible && exact != IVec3{0, 0, 0})
        candidates.push_back(exact);
      for (int m = 1; m <= 6; m++)
        candidates.push_back({sign[0] * m, sign[1] * m, sign[2] * m});
      std::optional<IVec3> dn;
      if (grid.bricks()) {
        dn = F.vec(candidates.front());
      } else {
        /* the lattice vector of the native move, from one cell of the piece */
        const unsigned int sh = shapeOf(j);
        const std::vector<N3> w = shapes.world(sh, transOf(prev, j), {prev->getX(j), prev->getY(j), prev->getZ(j)});
        if (w.empty())
          throw FormatError("an empty piece in a disassembly");
        std::vector<Cell> pc = toCells(grid, w);
        for (const IVec3 & dm : candidates) {
          std::vector<N3> moved;
          for (const auto & c : w)
            moved.push_back({c[0] + dm[0], c[1] + dm[1], c[2] + dm[2]});
          std::vector<Cell> mc;
          try {
            mc = toCells(grid, moved);
          } catch (const FormatError &) {
            continue;
          }
          if (auto d = translationBetween(pc, mc)) {
            dn = F.vec(*d);
            break;
          }
        }
        if (!dn)
          throw FormatError("a removal direction that is no lattice translation");
      }
      if (*dn == IVec3{0, 0, 0})
        throw FormatError("a removal without a direction");
      /* only the direction counts: the shortest lattice vector along it */
      const int g = std::gcd(std::gcd(std::abs((*dn)[0]), std::abs((*dn)[1])), std::abs((*dn)[2]));
      for (int a = 0; a < 3; a++)
        (*dn)[a] /= g;
      byDir[*dn].push_back(st.pieces[j]);
    }
    if (byDir.size() != 1)
      throw FormatError("a separation that removes nothing or in several directions");
    st.exit = Exit{byDir.begin()->second, byDir.begin()->first};
  }

  if (s.getRemoved())
    st.children.push_back(stage(pr, a, *s.getRemoved(), F, ids));
  if (s.getLeft())
    st.children.push_back(stage(pr, a, *s.getLeft(), F, ids));
  return st;
}

/* The states of a cylinder: x is the angle in sectors, unwrapped so that it
 * says which way round a piece went, and z the layer. All stages are in one
 * frame, the assembly's; only a multiple of a full turn can be between a
 * stage's end and its child's start, and the cells are the same. */
Stage ToV3::cylinderStage(const separation_c & s, const std::vector<std::string> & ids)
{
  const unsigned int np = s.getPieceNumber();
  Stage st;
  for (unsigned int j = 0; j < np; j++)
    st.pieces.push_back(ids.at(s.getPieceName(j)));

  const unsigned int moves = s.getMoves();
  for (unsigned int i = 0; i + 1 < moves; i++) {
    const state_c & a = *s.getState(i), & b = *s.getState(i + 1);
    std::map<IVec3, PieceList> byDelta;
    bool stays = false;
    for (unsigned int j = 0; j < np; j++) {
      const IVec3 d = {b.getX(j) - a.getX(j), b.getZ(j) - a.getZ(j), 0};
      if (d == IVec3{0, 0, 0})
        stays = true;
      else
        byDelta[d].push_back(st.pieces[j]);
    }
    /* the disassembler moves one group; a file read may have moved several
     * at once (fromV3 takes a <step>), which goes back as one; a <slide>
     * of every piece is no move in the format */
    if (byDelta.empty() || (byDelta.size() == 1 && !stays))
      throw FormatError("a step of a cylinder's disassembly that moves no piece, or every piece alike");
    if (byDelta.size() > 1) {
      CoordinatedStep cs;
      for (const auto & [dn, pcs] : byDelta)
        cs.moves.emplace_back(Slide{pcs, dn});
      st.moves.emplace_back(std::move(cs));
    } else {
      st.moves.emplace_back(Slide{byDelta.begin()->second, byDelta.begin()->first});
    }
  }

  const state_c & last = *s.getState(moves), & prev = *s.getState(moves - 1);
  std::optional<std::pair<int, int>> way;   // the exit or -1, the direction along the axis
  for (unsigned int j = 0; j < np; j++) {
    if (!last.pieceRemoved(j))
      continue;
    const int exit = cylinderGrid_t::exitOfState(last.getY(j)), dz = last.getZ(j) - prev.getZ(j);
    const std::pair<int, int> w = {exit, exit >= 0 ? 0 : (dz > 0) - (dz < 0)};
    if ((way && *way != w) || (exit < 0 && dz == 0) || exit >= (int)grid.gt->cylinder().exits())
      throw FormatError("a separation without a direction or in several");
    way = w;
    st.exit.pieces.push_back(st.pieces[j]);
  }
  if (!way)
    throw FormatError("a separation that removes nothing");
  if (way->first >= 0)
    st.exit.outward = (unsigned int)way->first;
  else
    st.exit.dn = {0, way->second, 0};

  if (s.getRemoved())
    st.children.push_back(cylinderStage(*s.getRemoved(), ids));
  if (s.getLeft())
    st.children.push_back(cylinderStage(*s.getLeft(), ids));
  return st;
}

SummaryNode summaryNode(const std::vector<unsigned int> & v, const std::vector<unsigned int> & rot, size_t & i)
{
  if (i >= v.size() || i >= rot.size() || v[i] < 2 || rot[i] > v[i] - 2)
    throw FormatError("a corrupt disassembly summary");
  SummaryNode n;
  n.rotations = rot[i];
  n.moves = v[i++] - 1;
  /* separationInfo_c: the left part (staying), then the removed one */
  for (SummaryPart part : {SummaryPart::Rest, SummaryPart::Exit}) {
    if (i >= v.size())
      throw FormatError("a corrupt disassembly summary");
    if (v[i] == 0) {
      i++;
    } else {
      n.children.push_back(summaryNode(v, rot, i));
      n.children.back().part = part;
    }
  }
  return n;
}

Problem ToV3::problem(const problem_c & pr, unsigned int idx)
{
  Problem p;
  p.id = "prob" + std::to_string(idx + 1);
  if (!pr.getName().empty())
    p.name = xmlText(pr.getName());
  if (pr.maxHolesDefined())
    p.maxHoles = pr.getMaxHoles();
  /* off although a solve turned them: said, or the load would infer them on */
  if (pr.getRotations() || BridgeAccess::turnedBefore(pr))
    p.rotations = pr.getRotations();
  if (const auto & rm = pr.getRotationModel())
    p.physicalModel = PhysicalModel{rm->play, rm->chamfer};
  if (pr.resultValid())
    p.result = shapeId(pr.getResultId());

  for (unsigned int i = 0; i < pr.getNumberOfParts(); i++) {
    if (pr.getPartMaximum(i) == 0)
      continue;
    Part part;
    part.id = partId(i);
    part.shape = shapeId(pr.getShapeIdOfPart(i));
    part.min = pr.getPartMinimum(i);
    part.max = pr.getPartMaximum(i);
    for (unsigned int g = 0; g < pr.getNumberOfPartGroups(i); g++)
      if (pr.getPartGroupId(i, g) != 0 && pr.getPartGroupCount(i, g) != 0)
        part.groups.push_back({"g" + std::to_string(pr.getPartGroupId(i, g)), pr.getPartGroupCount(i, g)});
    p.parts.push_back(std::move(part));
  }

  for (uint32_t c : pr.getColorConstraints())
    p.colorRules.push_back({colorId(c >> 16), colorId(c & 0xFFFF)});

  const solveState_e st = BridgeAccess::solveState(pr);
  if (st != SS_UNSOLVED) {
    SolveStatus s;
    s.state = st == SS_SOLVING ? SolveState::Solving : st == SS_SOLVED ? SolveState::Solved : SolveState::Unknown;
    s.assemblies = BridgeAccess::numAssemblies(pr);
    s.solutions = BridgeAccess::numSolutions(pr);
    s.elapsedSeconds = static_cast<double>(BridgeAccess::usedTime(pr));
    if (st == SS_SOLVING || st == SS_SOLVED)
      if (const auto mode = BridgeAccess::rotationMode(pr))
        s.turns = *mode != "off";
    p.solveStatus = s;
  }

  const std::vector<std::string> ids = pieceIds(pr);

  if (st == SS_SOLVING) {
    Resume r;
    std::string engine, state;
    if (BridgeAccess::resumeState(pr, &engine, &state)) {
      r.engine = engine;
      r.state = state;
    }
    for (const auto & a : BridgeAccess::stash(pr))
      r.pending.push_back({std::nullopt, assembly(pr, *a, ids)});
    /* v3 counts from 1 */
    if (BridgeAccess::nextSeq(pr) < UINT64_MAX)
      r.nextSeq = BridgeAccess::nextSeq(pr) + 1;
    if (r.state || !r.pending.empty()) {
      if (r.engine.empty())
        r.engine = "assembler";
      r.rotationMode = BridgeAccess::rotationMode(pr);
      p.resume = std::move(r);
    }
  }

  for (unsigned int i = 0; i < pr.getNumberOfSavedSolutions(); i++) {
    const solution_c & sol = *pr.getSavedSolution(i);
    Solution s;
    if (sol.getAssemblyNumber())
      s.assemblySeq = sol.getAssemblyNumber();
    if ((sol.getDisassembly() || sol.getDisassemblyInfo()) && sol.getSolutionNumber())
      s.solutionSeq = sol.getSolutionNumber();
    if (const auto & pl = sol.getPlay()) {
      Clearance c;
      c.play = PlayBound{pl->lower, pl->upper, pl->bevel};
      if (pl->hasBevel)
        c.bevel = BevelBound{pl->bevelLower, pl->bevelUpper, pl->bevelPlay};
      s.clearance = c;
    }
    s.assembly = assembly(pr, *sol.getAssembly(), ids);
    if (const separation_c * d = sol.getDisassembly()) {
      Disassembly dis;
      dis.root = grid.cylinder() ? cylinderStage(*d, ids) : stage(pr, *sol.getAssembly(), *d, Frame(), ids);
      s.disassembly = std::move(dis);
    } else if (const auto * info = dynamic_cast<const separationInfo_c *>(sol.getDisassemblyInfo())) {
      DisassemblySummary sum;
      size_t at = 0;
      sum.root = summaryNode(BridgeAccess::summaryValues(*info), BridgeAccess::summaryRotations(*info), at);
      s.summary = std::move(sum);
    }
    p.solutions.push_back(std::move(s));
  }
  return p;
}

/* ===================================================================== */
/* fromV3                                                                 */
/* ===================================================================== */

struct PieceState {
  std::vector<Cell> cells;   ///< v3 frame
  unsigned int trans = 0;    ///< master
  N3 pos = {0, 0, 0};        ///< master
};

/* the cells of a document shape, sorted */
std::vector<Cell> shapeCells(const Shape & s)
{
  std::vector<Cell> r;
  for (const auto & c : s.cells)
    r.push_back({c.n, c.k});
  std::sort(r.begin(), r.end());
  return r;
}

bool hasTurn(const Stage & s)
{
  for (const auto & m : s.moves) {
    if (std::holds_alternative<Turn>(m))
      return true;
    if (const auto * cs = std::get_if<CoordinatedStep>(&m))
      for (const auto & sub : cs->moves)
        if (std::holds_alternative<Turn>(sub))
          return true;
  }
  for (const auto & c : s.children)
    if (hasTurn(c))
      return true;
  return false;
}

void summaryValues(const SummaryNode & n, std::vector<unsigned int> & v, std::vector<unsigned int> & rot)
{
  v.push_back(n.moves + 1);
  rot.push_back(n.rotations);
  for (SummaryPart part : {SummaryPart::Rest, SummaryPart::Exit}) {
    auto c = std::find_if(n.children.begin(), n.children.end(), [&](const SummaryNode & x) { return x.part == part; });
    if (c != n.children.end())
      summaryValues(*c, v, rot);
    else {
      v.push_back(0);
      rot.push_back(0);
    }
  }
}

class FromV3 {
  public:
    FromV3(const Document & d) : doc(d) {}
    std::unique_ptr<puzzle_c> run(void);

  private:
    const Document & doc;
    std::unique_ptr<puzzle_c> puz;
    std::unique_ptr<NativeGrid> grid;
    std::unique_ptr<ShapeCache> shapes;
    std::map<std::string, unsigned int> colorIdx;   ///< 1-based
    std::map<std::string, unsigned int> shapeIdx;
    /* the image of each sphere shape's turns (its balls turned about the
     * first, then moved to the origin), per shape; see sphereTurnFor() */
    std::map<unsigned int, std::map<std::vector<std::array<int64_t, 3>>, sphereTurn_t>> sphereImages;
    std::map<unsigned int, std::set<sphereTurn_t>> sphereTurnsOfShape;
    trans_t sphereTurnFor(unsigned int shape, const IntQuat & q);
    std::vector<std::vector<Cell>> docCells;         ///< the document's cells of each shape

    void problem(const Problem & p);

    /* per solution */
    struct Pieces {
      std::map<std::string, unsigned int> global;   ///< place id -> global piece number
      std::map<unsigned int, unsigned int> shape;   ///< global piece number -> puzzle shape
      std::map<unsigned int, PieceState> state;
      bool anyTurn = false;
    };
    std::unique_ptr<assembly_c> assembly(const Problem & p, const problem_c & pr, const Assembly & a, Pieces & pcs);
    std::unique_ptr<separation_c> stage(const Stage & s, Frame G, Pieces & pcs);
    std::unique_ptr<separation_c> cylinderStage(const Stage & s, Pieces & pcs);
    std::unique_ptr<separation_c> separation(const Stage & s, const std::vector<unsigned int> & glob,
                                             const std::set<unsigned int> & removed,
                                             std::vector<std::unique_ptr<state_c>> states,
                                             const std::function<std::unique_ptr<separation_c>(const Stage &)> & child);
    void solveMaster(Pieces & pcs, unsigned int g, const Frame & G);
};

namespace {

using BurrTools::Maths::Vector;

/* balls turned about the first one and moved to the origin, sorted; none
 * when a ball leaves the packing */
std::optional<std::vector<std::array<int64_t, 3>>> sphereImage(const sphereTurn_t & t,
                                                               const std::vector<Vector<int64_t>> & balls)
{
  std::vector<std::array<int64_t, 3>> r;
  for (const auto & b : balls) {
    const auto m = t.apply({ b.x() - balls[0].x(), b.y() - balls[0].y(), b.z() - balls[0].z() });
    if (!m || ((m->x() + m->y() + m->z()) & 1))
      return std::nullopt;
    r.push_back({ m->x(), m->y(), m->z() });
  }
  std::sort(r.begin(), r.end());
  const auto o = r.front();
  for (auto & p : r)
    for (int a = 0; a < 3; a++)
      p[a] -= o[a];
  return r;
}

}

/* the transformation of a sphere placement's quaternion: a turn of the
 * fixed table keeps its number; any other must turn the piece as one of the
 * piece's own turns (sphereShapeTurns) does, and that turn is registered.
 * Not every quaternion is a turn of the packing, and large ones overflow
 * the turn's arithmetic */
trans_t FromV3::sphereTurnFor(unsigned int shape, const IntQuat & q)
{
  for (long long c : q)
    if (c > (1 << 20) || c < -(1 << 20))
      unsupported("a sphere turn with a quaternion component above 2^20");
  const sphereTurn_t st{ { q[0], q[1], q[2], q[3] }, false };
  const gridType_c * gt = puz->getGridType();
  if (auto t = gt->tableSphereTurn(st))
    return *t;
  if (auto known = sphereTurnsOfShape.find(shape); known != sphereTurnsOfShape.end() && known->second.count(st))
    return gt->registerSphereTurn(st);       // as written, the shape's turns already known

  auto & images = sphereImages[shape];
  const voxel_c & v = *puz->getShape(shape);
  std::vector<Vector<int64_t>> balls;
  for (unsigned int z = 0; z < v.getZ(); z++)
    for (unsigned int y = 0; y < v.getY(); y++)
      for (unsigned int x = 0; x < v.getX(); x++)
        if (!v.isEmpty(x, y, z))
          balls.push_back({ (int64_t)x, (int64_t)y, (int64_t)z });
  if (balls.empty())
    throw FormatError("a placement of an empty sphere shape");
  auto & own = sphereTurnsOfShape[shape];
  if (images.empty())
    for (const auto & t : sphereShapeTurns(balls, false)) {
      own.insert(t);
      if (auto im = sphereImage(t, balls))
        images.emplace(std::move(*im), t);   // the first turn of an image
    }
  if (own.count(st))
    return gt->registerSphereTurn(st);       // as written
  const auto im = sphereImage(st, balls);
  const auto it = im ? images.find(*im) : images.end();
  if (it == images.end())
    throw FormatError("a sphere turn that is no turn of its piece");
  return gt->registerSphereTurn(it->second);
}

std::unique_ptr<puzzle_c> FromV3::run(void)
{
  gridType_c::gridType gt = gridType_c::GT_CYLINDER;
  switch (doc.grid) {
    case GridId::Cylinder: break;
    case GridId::Bricks: gt = gridType_c::GT_BRICKS; break;
    case GridId::TriangularPrism: gt = gridType_c::GT_TRIANGULAR_PRISM; break;
    case GridId::HexagonalPrism: gt = gridType_c::GT_HEXAGONAL_PRISM; break;
    case GridId::CairoPrism: gt = gridType_c::GT_CAIRO_PRISM; break;
    case GridId::Spheres: gt = gridType_c::GT_SPHERES; break;
    case GridId::RhombicTetrahedra: gt = gridType_c::GT_RHOMBIC_TETRAHEDRA; break;
    case GridId::OctahedralTetrahedra: gt = gridType_c::GT_OCTAHEDRAL_TETRAHEDRA; break;
    default: unsupported(std::string("the ") + gridName(doc.grid) + " grid");
  }
  if (doc.cylinder) {
    cylinderGrid_t cyl;
    cyl.sectors = doc.cylinder->sectors;
    cyl.radii = doc.cylinder->radii;
    if (const char * why = cyl.problem())
      unsupported(std::string("this cylinder (") + why + ")");
    puz = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(cyl));
  } else {
    puz = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gt));
  }
  grid = std::make_unique<NativeGrid>(puz->getGridType());

  if (doc.meta && doc.meta->generator) {
    /* the writer goes into messages for the user (newerVersionNotice): one
     * short line, without '@', which FLTK's messages take for a symbol */
    auto printable = [](const std::string & t) {
      return t.size() < 100 && std::none_of(t.begin(), t.end(), [](char c) {
               return static_cast<unsigned char>(c) < ' ' || c == '\x7f' || c == '@';
             }) ? t : std::string();
    };
    puz->setWriter(printable(doc.meta->generator->name), printable(doc.meta->generator->version.value_or("")),
                   doc.meta->generator->url.value_or(""));
  }

  if (doc.meta && doc.meta->comment) {
    puz->setComment(doc.meta->comment->text);
    puz->setCommentPopup(doc.meta->comment->popup);
  }

  if (doc.colors.size() > 63)
    unsupported("more than 63 colours");
  for (size_t i = 0; i < doc.colors.size(); i++) {
    const std::uint32_t c = doc.colors[i].rgb;
    puz->addColor((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
    colorIdx[doc.colors[i].id] = static_cast<unsigned int>(i + 1);
  }

  for (size_t si = 0; si < doc.shapes.size(); si++) {
    const Shape & s = doc.shapes[si];
    /* the native cells, each with all of its v3 cells, state and colour */
    std::map<N3, std::pair<std::vector<Cell>, voxel_type>> nat;
    for (const auto & b : s.cells) {
      const voxel_type vt = (b.state == CellState::Variable ? voxel_c::VX_VARIABLE : voxel_c::VX_FILLED) |
                            ((b.color ? colorIdx.at(*b.color) : 0) << 2);
      const Cell c{b.n, b.k};
      auto & e = nat[grid->native(c)];
      if (!e.first.empty() && e.second != vt)
        unsupported("the two halves of a rhombic cell in different states or colours");
      e.first.push_back(c);
      e.second = vt;
    }
    N3 mn = {0, 0, 0}, mx = {0, 0, 0};
    bool first = true;
    std::vector<Cell> tmp;
    for (auto & [n, e] : nat) {
      grid->cells(n[0], n[1], n[2], tmp);
      std::sort(tmp.begin(), tmp.end());
      std::sort(e.first.begin(), e.first.end());
      if (tmp != e.first)
        unsupported("a rhombic tetrahedron without the other half of its rhombic cell");
      for (int a = 0; a < 3; a++) {
        mn[a] = first ? n[a] : std::min(mn[a], n[a]);
        mx[a] = first ? n[a] : std::max(mx[a], n[a]);
      }
      first = false;
    }
    /* the editor's box: on bricks the workspace is it exactly (the other
     * grids' boxes are no boxes of cells, and are not written) */
    bool sized = !nat.empty();
    if (s.workspace && s.workspace->n && s.workspace->size && grid->bricks()) {
      for (int a = 0; a < 3; a++) {
        const int lo = (*s.workspace->n)[a], hi = (*s.workspace->n)[a] + (*s.workspace->size)[a] - 1;
        mn[a] = sized ? std::min(mn[a], lo) : lo;
        mx[a] = sized ? std::max(mx[a], hi) : hi;
      }
      sized = true;
    }
    if (s.workspace && s.workspace->n && s.workspace->size && grid->cylinder()) {
      const int lo = (*s.workspace->n)[1], hi = lo + (*s.workspace->size)[1] - 1;
      mn[2] = sized ? std::min(mn[2], lo) : lo;
      mx[2] = sized ? std::max(mx[2], hi) : hi;
      sized = true;
    }
    /* keep the coordinates, shifted by whole periods where they are negative */
    N3 shift = {0, 0, 0};
    for (int a = 0; a < 3; a++)
      if (mn[a] < 0) {
        const int p = grid->period[a];
        shift[a] = ((-mn[a] + p - 1) / p) * p;
      }
    /* on the other grids BurrTools' box, in its own voxels, as written by
     * toShape(); another program's workspace says nothing about it */
    std::optional<std::array<long long, 3>> box;
    if (s.workspace && !grid->bricks())
      for (const auto & pm : s.workspace->params)
        if (pm.name == kBoxParam) {
          std::array<long long, 3> b{};
          std::istringstream in(pm.value);
          if (in >> b[0] >> b[1] >> b[2] && (in >> std::ws).eof() && b[0] >= 1 && b[1] >= 1 && b[2] >= 1 &&
              b[0] <= 4096 && b[1] <= 4096 && b[2] <= 4096)
            box = b;
        }
    unsigned int size[3];
    for (int a = 0; a < 3; a++) {
      long long v = sized ? (long long)mx[a] + shift[a] + 1 : 1;
      if (box)
        v = sized ? std::max(v, (*box)[a]) : (*box)[a];
      if (v > 4096)
        unsupported("a shape larger than 4096 cells along an axis");
      size[a] = static_cast<unsigned int>(v);
    }
    // as the v2 reader: voxel_c counts its voxels in 32 bits
    if ((unsigned long long)size[0] * size[1] * size[2] > 0x40000000ull)
      unsupported("a shape with more than 2^30 voxels");
    std::unique_ptr<voxel_c> v(puz->getGridType()->getVoxel(size[0], size[1], size[2], voxel_c::VX_EMPTY));
    v->skipRecalcBoundingBox(true);
    for (const auto & [n, e] : nat) {
      const int x = n[0] + shift[0], y = n[1] + shift[1], z = n[2] + shift[2];
      if (!v->validCoordinate(x, y, z))
        throw FormatError("a cell the grid cannot hold");
      v->set(x, y, z, e.second);
    }
    v->skipRecalcBoundingBox(false);
    if (s.name)
      v->setName(*s.name);
    v->setWeight(s.weight);
    shapeIdx[s.id] = puz->addShape(std::move(v));
    docCells.push_back(shapeCells(s));
  }
  shapes = std::make_unique<ShapeCache>(*puz, *grid);

  for (const auto & p : doc.problems) {
    problem(p);
    if (p.skippedResults)
      puz->addSkippedResults(p.name.value_or(p.id), *p.skippedResults);
  }

  return std::move(puz);
}

void FromV3::solveMaster(Pieces & pcs, unsigned int g, const Frame & G)
{
  PieceState & ps = pcs.state.at(g);
  const std::vector<N3> w = toNative(*grid, applyFrame(G, ps.cells));
  unsigned int t;
  N3 pos;
  if (!shapes->solve(pcs.shape.at(g), w, ps.trans, &t, &pos))
    throw FormatError("a disassembly step that changes a piece's shape");
  ps.trans = t;
  ps.pos = pos;
}

std::unique_ptr<assembly_c> FromV3::assembly(const Problem & p, const problem_c & pr, const Assembly & a, Pieces & pcs)
{
  std::vector<unsigned int> first;
  unsigned int total = 0;
  for (unsigned int i = 0; i < pr.getNumberOfParts(); i++) {
    first.push_back(total);
    total += pr.getPartMaximum(i);
  }
  std::vector<std::optional<std::pair<unsigned int, N3>>> placed(total);

  for (size_t pi = 0; pi < p.parts.size(); pi++) {
    const Part & part = p.parts[pi];
    std::vector<const Place *> mine;
    for (const auto & pl : a.places)
      if (pl.part == part.id)
        mine.push_back(&pl);
    /* copies by the id convention (p2.3 is the third), else in order */
    std::vector<unsigned int> copy(mine.size());
    bool conv = true;
    std::set<unsigned int> used;
    for (size_t i = 0; i < mine.size() && conv; i++) {
      const std::string & id = mine[i]->id;
      unsigned int c = 0;
      if (part.max == 1 && id == part.id) {
        c = 0;
      } else if (id.size() > part.id.size() + 1 && id.compare(0, part.id.size(), part.id) == 0 &&
                 id[part.id.size()] == '.') {
        const std::string rest = id.substr(part.id.size() + 1);
        if (rest.empty() || rest.size() > 6 || rest[0] == '0' ||
            !std::all_of(rest.begin(), rest.end(), [](char ch) { return ch >= '0' && ch <= '9'; })) {
          conv = false;
          break;
        }
        c = static_cast<unsigned int>(std::stoul(rest)) - 1;
      } else {
        conv = false;
        break;
      }
      if (c >= part.max || !used.insert(c).second)
        conv = false;
      copy[i] = c;
    }
    if (!conv)
      for (size_t i = 0; i < mine.size(); i++)
        copy[i] = static_cast<unsigned int>(i);

    const unsigned int sh = shapeIdx.at(part.shape);
    const size_t docShape = std::find_if(doc.shapes.begin(), doc.shapes.end(),
                                         [&](const Shape & s) { return s.id == part.shape; }) - doc.shapes.begin();
    for (size_t i = 0; i < mine.size(); i++) {
      const Place & pl = *mine[i];
      const unsigned int g = first[pi] + copy[i];
      unsigned int prefer;
      if (grid->spheres()) {
        prefer = sphereTurnFor(sh, *pl.q);
      } else if (grid->cylinder()) {
        prefer = (*pl.rot == "flip" ? grid->gt->cylinder().sectors : 0) + pl.t[0];
      } else {
        prefer = turnMap(*grid).toTrans.at(*grids::turnIndex(grid->id, *pl.rot));
      }
      PieceState ps;
      ps.cells = placedCells(*grid, docCells[docShape], pl);
      const std::vector<N3> w = toNative(*grid, ps.cells);
      if (!shapes->solve(sh, w, prefer, &ps.trans, &ps.pos))
        throw FormatError("a placement that is no turn of its shape");
      if (std::abs(ps.pos[0]) > 30000 || std::abs(ps.pos[1]) > 30000 || std::abs(ps.pos[2]) > 30000)
        unsupported("a piece placed more than 30000 cells away");
      placed[g] = std::make_pair(ps.trans, ps.pos);
      pcs.global[pl.id] = g;
      pcs.shape[g] = sh;
      pcs.state[g] = std::move(ps);
    }
  }

  auto r = std::make_unique<assembly_c>(puz->getGridType());
  for (unsigned int g = 0; g < total; g++) {
    if (placed[g])
      r->addPlacement(static_cast<trans_t>(placed[g]->first), placed[g]->second[0], placed[g]->second[1],
                      placed[g]->second[2]);
    else
      r->addNonPlacement();
  }
  return r;
}

std::unique_ptr<separation_c> FromV3::stage(const Stage & s, Frame G, Pieces & pcs)
{
  /* the stage's pieces in the file's order (master's local numbers) */
  std::vector<unsigned int> glob;
  for (const auto & id : s.pieces)
    glob.push_back(pcs.global.at(id));
  const unsigned int np = static_cast<unsigned int>(glob.size());
  std::map<unsigned int, unsigned int> local;
  for (unsigned int j = 0; j < np; j++)
    local[glob[j]] = j;
  /* the piece a turn keeps in place: when it turns, master turns the
   * others the other way (stateRotation_t::inverse) */
  const unsigned int zero = glob[0];

  std::vector<std::unique_ptr<state_c>> states;
  auto snapshot = [&](const stateRotation_t * rot) {
    auto st = std::make_unique<state_c>(np);
    for (unsigned int j = 0; j < np; j++) {
      const PieceState & ps = pcs.state.at(glob[j]);
      st->set(j, ps.pos[0], ps.pos[1], ps.pos[2]);
      if (pcs.anyTurn)
        st->setTrans(j, ps.trans);
    }
    if (rot)
      st->setRotation(*rot);
    return st;
  };
  states.push_back(snapshot(nullptr));

  for (const Move & mo : s.moves) {
    if (const auto * cs = std::get_if<CoordinatedStep>(&mo)) {
      for (const auto & sub : cs->moves) {
        const auto * sl = std::get_if<Slide>(&sub);
        if (!sl)
          unsupported("simultaneous rotation moves in a disassembly step");
        const Frame X = Frame::translation(sl->dn);
        for (const auto & id : sl->pieces) {
          const unsigned int g = pcs.global.at(id);
          pcs.state.at(g).cells = applyFrame(X, pcs.state.at(g).cells);
          farAway(pcs.state.at(g).cells);
        }
      }
      for (unsigned int g : glob)
        solveMaster(pcs, g, G);
      states.push_back(snapshot(nullptr));
      continue;
    }
    std::vector<unsigned int> moving;
    Frame X;
    std::optional<TurnDesc> turn;
    if (const auto * sl = std::get_if<Slide>(&mo)) {
      for (const auto & id : sl->pieces)
        moving.push_back(pcs.global.at(id));
      X = Frame::translation(sl->dn);
    } else {
      const auto * t = &std::get<Turn>(mo);
      if (!grid->bricks())
        unsupported("turns off the cube grid");
      if (t->angle != 90 && t->angle != -90)
        unsupported("turns other than quarter turns");
      for (const auto & id : t->pieces)
        moving.push_back(pcs.global.at(id));
      TurnDesc d;
      d.axis = t->axis;
      d.pivotU = t->pivotU;
      d.pivotV = t->pivotV;
      d.angle = t->angle;
      d.waypoints = t->waypoints;
      int hx, hy, hz;
      doubledPivot(d, &hx, &hy, &hz);
      X = quarterTurnFrame(d.axis, hx, hy, hz, d.angle > 0 ? 0 : 1);
      turn = d;
    }
    for (unsigned int g : moving)
      pcs.state.at(g).cells = applyFrame(X, pcs.state.at(g).cells);
    /* each move adds at most a few 2^24 (the reader's limit on vectors and
     * pivots): checked after every one, the sums cannot overflow */
    for (unsigned int g : moving)
      farAway(pcs.state.at(g).cells);

    const bool zeroMoves = turn && std::find(moving.begin(), moving.end(), zero) != moving.end();
    const Frame Gold = G;
    if (zeroMoves) {
      G = G * X.inverse();
      if (std::abs(G.T[0]) > (1 << 26) || std::abs(G.T[1]) > (1 << 26) || std::abs(G.T[2]) > (1 << 26))
        unsupported("a piece moved more than 2^26 cells away");
    }
    for (unsigned int g : glob)
      solveMaster(pcs, g, G);

    std::optional<stateRotation_t> rot;
    if (turn) {
      const TurnDesc m = transformTurn(Gold, *turn);
      stateRotation_t r;
      r.axis = m.axis;
      int hx, hy, hz;
      doubledPivot(m, &hx, &hy, &hz);   // checks the pivot
      r.pivotU = static_cast<int>(std::llround(m.pivotU * 2));
      r.pivotV = static_cast<int>(std::llround(m.pivotV * 2));
      r.path.sense = m.angle > 0 ? 0 : 1;
      if (m.waypoints.empty()) {
        r.path.kind = rotationGeometry::PATH_PURE;
      } else {
        r.path.kind = rotationGeometry::PATH_PLANNED;
        for (const auto & w : m.waypoints)
          r.path.waypoints.push_back({w[0] * (std::numbers::pi / 180), w[1], w[2]});
        r.path.waypoints.front() = {0, 0, 0};
        r.path.waypoints.back() = {(r.path.sense == 0 ? 0.5 : -0.5) * std::numbers::pi, 0, 0};
      }
      for (unsigned int j = 0; j < np; j++) {
        const bool inMoving = std::find(moving.begin(), moving.end(), glob[j]) != moving.end();
        if (inMoving != zeroMoves)
          r.pieces.push_back(j);
      }
      r.inverse = zeroMoves;
      rot = r;
    }
    states.push_back(snapshot(rot ? &*rot : nullptr));
  }

  /* the separation into the exit and the rest */
  const Exit & ex = s.exit;
  std::set<unsigned int> exitSet;
  for (const auto & id : ex.pieces)
    exitSet.insert(pcs.global.at(id));
  std::set<unsigned int> rest;
  for (unsigned int g : glob)
    if (!exitSet.count(g))
      rest.insert(g);
  if (rest.empty())
    throw FormatError("an exit of every piece of a stage");   // the reader refuses it
  const std::set<unsigned int> & removed = exitSet;
  const IVec3 dm = G.vec(ex.dn);
  IVec3 dnat = dm;
  if (!grid->bricks()) {
    bool found = false;
    for (unsigned int g : removed) {
      const std::vector<Cell> mc = applyFrame(G, pcs.state.at(g).cells);
      if (mc.empty())
        continue;
      Cell moved = mc[0];
      for (int a = 0; a < 3; a++)
        moved.n[a] += dm[a];
      const N3 a0 = grid->native(mc[0]), a1 = grid->native(moved);
      dnat = {a1[0] - a0[0], a1[1] - a0[1], a1[2] - a0[2]};
      found = true;
      break;
    }
    if (!found)
      throw FormatError("a separation of empty pieces");
  }
  // 20000 times the direction below: what the old format can hold
  if (std::abs(dnat[0]) > 10000 || std::abs(dnat[1]) > 10000 || std::abs(dnat[2]) > 10000)
    unsupported("an exit direction longer than 10000 cells");
  {
    auto st = snapshot(nullptr);
    for (unsigned int g : removed) {
      const unsigned int j = local[g];
      const PieceState & ps = pcs.state.at(g);
      st->set(j, ps.pos[0] + 20000 * dnat[0], ps.pos[1] + 20000 * dnat[1], ps.pos[2] + 20000 * dnat[2]);
    }
    states.push_back(std::move(st));
  }

  return separation(s, glob, removed, std::move(states), [&](const Stage & ch) { return stage(ch, G, pcs); });
}

std::unique_ptr<separation_c> FromV3::separation(const Stage & s, const std::vector<unsigned int> & glob,
                                                 const std::set<unsigned int> & removed,
                                                 std::vector<std::unique_ptr<state_c>> states,
                                                 const std::function<std::unique_ptr<separation_c>(const Stage &)> & child)
{
  std::unique_ptr<separation_c> removedSep, leftSep;
  std::set<unsigned int> leftSet;
  for (unsigned int g : glob)
    if (!removed.count(g))
      leftSet.insert(g);
  for (const auto & ch : s.children) {
    const std::set<std::string> ids(ch.pieces.begin(), ch.pieces.end());
    std::set<unsigned int> cs;
    for (size_t j = 0; j < glob.size(); j++)
      if (ids.count(s.pieces[j]))
        cs.insert(glob[j]);
    if (cs == removed)
      removedSep = child(ch);
    else if (cs == leftSet)
      leftSep = child(ch);
    else
      throw FormatError("a child stage that is no part of its separation");
  }

  auto sep = std::make_unique<separation_c>(std::move(removedSep), std::move(leftSep), glob);
  std::vector<state_c> stateVec;
  stateVec.reserve(states.size());
  for (auto & st : states)
    stateVec.push_back(std::move(*st));
  sep->addstates(std::move(stateVec));
  return sep;
}

/* The states as the disassembler writes them: at the start of a stage the
 * angles are wrapped, the first piece's into [0, sectors) and the others'
 * into the full turn from there, and then they count on. */
std::unique_ptr<separation_c> FromV3::cylinderStage(const Stage & s, Pieces & pcs)
{
  const cylinderGrid_t & cyl = grid->gt->cylinder();
  std::vector<unsigned int> glob;
  std::map<std::string, unsigned int> local;
  std::vector<int> x, z;
  for (const auto & id : s.pieces) {
    local[id] = static_cast<unsigned int>(glob.size());
    glob.push_back(pcs.global.at(id));
    const PieceState & ps = pcs.state.at(glob.back());
    const int angle = (int)(ps.trans % cyl.sectors);
    x.push_back(x.empty() ? angle : x[0] + cyl.wrap(angle - x[0]));
    z.push_back(ps.pos[2]);
  }

  std::vector<std::unique_ptr<state_c>> states;
  auto snapshot = [&](void) {
    auto st = std::make_unique<state_c>(static_cast<unsigned int>(glob.size()));
    for (unsigned int j = 0; j < glob.size(); j++)
      st->set(j, x[j], 0, z[j]);
    states.push_back(std::move(st));
  };
  auto slide = [&](const SubMove & m) {
    const Slide & sl = std::get<Slide>(m);   // the validator refuses turns off the cube grid
    for (const auto & id : sl.pieces) {
      int & px = x[local.at(id)], & pz = z[local.at(id)];
      // further away is where the states have the pieces that left
      if (std::abs((long long)px + sl.dn[0]) > 10000 || std::abs((long long)pz + sl.dn[1]) > 10000)
        unsupported("a piece moved by more than 10000 sectors or layers");
      px += sl.dn[0];
      pz += sl.dn[1];
    }
  };

  snapshot();
  for (const Move & mo : s.moves) {
    if (const auto * cs = std::get_if<CoordinatedStep>(&mo))
      for (const SubMove & sub : cs->moves)
        slide(sub);
    else
      slide(std::get<Slide>(mo));
    snapshot();
  }

  snapshot();
  std::set<unsigned int> removed;
  for (const auto & id : s.exit.pieces) {
    const unsigned int j = local.at(id);
    removed.insert(glob[j]);
    if (s.exit.outward)
      states.back()->set(j, x[j], cylinderGrid_t::exitState(*s.exit.outward), z[j]);
    else
      states.back()->set(j, x[j], 0, z[j] + 20000 * s.exit.dn[1]);
  }

  /* where the children start: the angle is part of a placement's turn */
  for (unsigned int j = 0; j < glob.size(); j++) {
    PieceState & ps = pcs.state.at(glob[j]);
    ps.trans = ps.trans - ps.trans % cyl.sectors + cyl.wrap(x[j]);
    ps.pos[2] = z[j];
  }
  return separation(s, glob, removed, std::move(states), [&](const Stage & ch) { return cylinderStage(ch, pcs); });
}

void FromV3::problem(const Problem & p)
{
  problem_c & pr = *puz->getProblem(puz->addProblem());
  if (p.name)
    pr.setName(*p.name);

  /* group numbers: g<N> keeps N, other ids get unused numbers */
  std::map<std::string, unsigned int> groupNum;
  std::set<unsigned int> taken;
  for (const auto & part : p.parts)
    for (const auto & g : part.groups)
      if (g.id.size() > 1 && g.id[0] == 'g' && g.id[1] != '0' && g.id.size() <= 6 &&
          std::all_of(g.id.begin() + 1, g.id.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const unsigned int n = static_cast<unsigned int>(std::stoul(g.id.substr(1)));
        if (n >= 1 && n <= 65535) {
          groupNum[g.id] = n;
          taken.insert(n);
        }
      }
  unsigned int next = 1;
  for (const auto & part : p.parts)
    for (const auto & g : part.groups)
      if (!groupNum.count(g.id)) {
        while (taken.count(next)) next++;
        if (next > 65535)
          unsupported("more than 65535 piece groups");
        groupNum[g.id] = next;
        taken.insert(next);
      }

  /* a solution lists only the pieces placed, and each gets all of the
   * problem's: without a limit a small file would make gigabytes of
   * placements (the largest known puzzles have about a thousand pieces) */
  unsigned long long pieces = 0;
  for (const auto & part : p.parts)
    pieces += part.max;
  if (pieces > 10000)
    unsupported("a problem of more than 10000 pieces");

  std::set<unsigned int> usedShapes;
  for (size_t i = 0; i < p.parts.size(); i++) {
    const Part & part = p.parts[i];
    const unsigned int sh = shapeIdx.at(part.shape);
    if (!usedShapes.insert(sh).second)
      unsupported("two parts of the same shape in one problem");
    if (part.max > 65535)
      unsupported("more than 65535 copies of a part");
    pr.setShapeMaximum(sh, part.max);
    pr.setShapeMinimum(sh, part.min);
    for (const auto & g : part.groups)
      pr.setPartGroup(static_cast<unsigned int>(i), static_cast<unsigned short>(groupNum.at(g.id)),
                      static_cast<unsigned short>(std::min(g.count, 65535u)));
  }

  if (p.result)
    pr.setResultId(shapeIdx.at(*p.result));
  if (p.maxHoles) {
    if (*p.maxHoles >= 0xFFFFFFFFull)
      unsupported("a hole limit of 2^32 or more");
    pr.setMaxHoles(static_cast<unsigned int>(*p.maxHoles));
  }
  if (p.rotations.value_or(false)) {
    if (!grid->bricks())
      unsupported("turning pieces off the cube grid");
    pr.setRotations(true);
  }
  if (p.physicalModel) {
    if (!grid->bricks())
      unsupported("a physical model off the cube grid");
    const rotationGeometry::model_t m = {p.physicalModel->play, p.physicalModel->bevel};
    if (!problem_c::validRotationModel(m))
      unsupported("a physical model with a play below 0.001");
    pr.adoptRotationModel(m);
  }
  {
    std::set<uint32_t> cc;
    for (const auto & r : p.colorRules)
      cc.insert((colorIdx.at(r.piece) - 1) << 16 | (colorIdx.at(r.result) - 1));
    pr.setColorConstraints(std::move(cc));
  }

  auto seq = [](const std::optional<std::uint64_t> & v) -> unsigned int {
    if (!v) return 0;
    if (*v > 0xFFFFFFFFull) unsupported("sequence numbers of 2^32 or more");
    return static_cast<unsigned int>(*v);
  };

  for (const auto & sol : p.solutions) {
    Pieces pcs;
    auto assm = assembly(p, pr, sol.assembly, pcs);
    std::unique_ptr<solution_c> s;
    if (sol.disassembly && sol.disassembly->root) {
      pcs.anyTurn = hasTurn(*sol.disassembly->root);
      auto sep = grid->cylinder() ? cylinderStage(*sol.disassembly->root, pcs)
                                  : stage(*sol.disassembly->root, Frame(), pcs);
      s = std::make_unique<solution_c>(std::move(assm), seq(sol.assemblySeq), std::move(sep), seq(sol.solutionSeq));
    } else if (sol.summary && sol.summary->root) {
      std::vector<unsigned int> v, rot;
      summaryValues(*sol.summary->root, v, rot);
      s = std::make_unique<solution_c>(std::move(assm), seq(sol.assemblySeq),
                                       std::make_unique<separationInfo_c>(std::move(v), std::move(rot)),
                                       seq(sol.solutionSeq));
    } else {
      s = std::make_unique<solution_c>(std::move(assm), seq(sol.assemblySeq));
    }
    if (sol.clearance) {
      if (!sol.clearance->play)
        unsupported("a clearance without <play>");
      solutionPlay_t sp;
      sp.upper = sol.clearance->play->upper;
      sp.lower = sol.clearance->play->lower;
      sp.bevel = sol.clearance->play->atBevel;
      if (sol.clearance->bevel) {
        sp.hasBevel = true;
        sp.bevelUpper = sol.clearance->bevel->upper;
        sp.bevelLower = sol.clearance->bevel->lower;
        sp.bevelPlay = sol.clearance->bevel->atPlay;
      }
      try {
        s->setPlay(sp);
      } catch (const std::exception & e) {
        throw FormatError(std::string("a clearance this BurrTools refuses: ") + e.what());
      }
    }
    BridgeAccess::addSolution(pr, std::move(s));
  }

  if (p.resume) {
    for (const auto & it : p.resume->pending) {
      Pieces pcs;
      BridgeAccess::addStash(pr, assembly(p, pr, it.assembly, pcs));
    }
    if (p.resume->state)
      BridgeAccess::setResume(pr, p.resume->engine, *p.resume->state);
    BridgeAccess::setNextSeq(pr, p.resume->nextSeq - 1);   // at least 1, validated
  }

  if (p.solveStatus) {
    const SolveStatus & st = *p.solveStatus;
    auto clampUl = [](std::uint64_t v) {
      return v > std::numeric_limits<unsigned long>::max() ? std::numeric_limits<unsigned long>::max()
                                                           : static_cast<unsigned long>(v);
    };
    // a quarter: half of 64-bit ULONG_MAX, as a double, is 2^63, beyond llround
    const double t = std::min(st.elapsedSeconds, (double)std::numeric_limits<unsigned long>::max() / 4);
    /* the paused search's mode; else a search without turns is "off" */
    std::optional<std::string> mode;
    if (p.resume && p.resume->rotationMode)
      mode = p.resume->rotationMode;
    else if (st.turns && !*st.turns)
      mode = "off";
    BridgeAccess::setSolveRecord(pr,
                                 st.state == SolveState::Solving ? SS_SOLVING
                                 : st.state == SolveState::Solved ? SS_SOLVED
                                                                  : SS_UNKNOWN,
                                 clampUl(st.assemblies), clampUl(st.solutions),
                                 static_cast<unsigned long>(std::llround(t)), mode);
  }

  /* results with turns: the pieces may turn where the file does not say. A
   * model the file does not give stays unchosen (section 3.4), unlike in a v2
   * file, which may be from before models were stored */
  if (!p.rotations && grid->bricks() && BridgeAccess::turnedBefore(pr))
    pr.setRotations(true);
}

bool hasRotationData(const separation_c * s)
{
  if (!s)
    return false;
  for (unsigned int i = 0; i <= s->getMoves(); i++)
    if (s->getState(i)->hasTrans() || s->getState(i)->getRotation())
      return true;
  return hasRotationData(s->getLeft()) || hasRotationData(s->getRemoved());
}

} // namespace

Document toV3(const puzzle_c & puzzle)
{
  return ToV3(puzzle).run();
}

std::unique_ptr<puzzle_c> fromV3(const Document & doc)
{
  return FromV3(doc).run();
}

bool needsV3(const puzzle_c & puzzle)
{
  /* NG's described grids do not exist in released BurrTools 0.8 */
  switch (puzzle.getGridType()->getType()) {
    case gridType_c::GT_HEXAGONAL_PRISM:
    case gridType_c::GT_CAIRO_PRISM:
    case gridType_c::GT_RHOMBIC_TETRAHEDRA:
    case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA:
    case gridType_c::GT_TRIANGULAR_PRISM:
    case gridType_c::GT_CYLINDER:
      return true;
    default:
      break;
  }
  const bool isSpheres = puzzle.getGridType()->getType() == gridType_c::GT_SPHERES;
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++) {
    const problem_c & pr = *puzzle.getProblem(i);
    for (unsigned int s = 0; s < pr.getNumberOfSavedSolutions(); s++) {
      const solution_c * sol = pr.getSavedSolution(s);
      if (isSpheres && sol->getAssembly()) {
        const assembly_c * a = sol->getAssembly();
        for (unsigned int p = 0; p < a->placementCount(); p++)
          if (a->isPlaced(p) && a->getTransformation(p) >= 120)
            return true;
      }
      if (sol->getPlay() || hasRotationData(sol->getDisassembly()))
        return true;
      if (const auto * info = dynamic_cast<const separationInfo_c *>(sol->getDisassemblyInfo()))
        if (info->hasTurns())
          return true;
    }
  }
  return false;
}

} // namespace v3
