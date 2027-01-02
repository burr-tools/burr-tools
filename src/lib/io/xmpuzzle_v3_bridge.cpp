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
#include "xmpuzzle_v3_ids.h"

#include "v3_grids.h"
#include "xmpuzzle_v3.h"

#include "../assembler.h"
#include "../assembly.h"
#include "../bt_assert.h"
#include "../disassembly.h"
#include "../gridtype.h"
#include "../problem.h"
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
#include <map>
#include <mutex>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <utility>
#include <tuple>

namespace v3 {

/* ===================================================================== */
/* access to internals                                                    */
/* ===================================================================== */

/* the file's names of searchSort_e, in its order */
constexpr const char * searchSortNames[] = {"found", "moves", "level", "pieces"};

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
  /* the search is known to have used turns */
  static bool searchedWithTurns(const problem_c & p)
  {
    const solveState_e st = solveState(p);
    const std::optional<std::string> mode = rotationMode(p);
    return (st == SS_SOLVING || st == SS_SOLVED) && mode && *mode != "off";
  }
  /* engine and state of the paused search, the live assembler's or the one
   * kept from loading */
  static bool resumeState(const problem_c & p, std::string * engine, std::string * state)
  {
    if (p.assm) {
      std::ostringstream s;
      {
        xmlWriter_c xml(s);
        p.assm->save(xml);
      }
      pugi::xml_document d;
      if (!d.load_string(s.str().c_str()))
        return false;
      auto a = d.child("assembler");
      std::string v = a.attribute("version").value();
      if (v.empty())
        return false;
      *engine = v;
      *state = a.child_value();
      return true;
    }
    if (!p.assemblerState.empty() && !p.assemblerVersion.empty()) {
      *engine = p.assemblerVersion;
      *state = p.assemblerState;
      return true;
    }
    return false;
  }
  static const std::vector<std::unique_ptr<assembly_c>> & stash(const problem_c & p) { return p.stashedAssemblies; }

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
    p.assemblerVersion = engine;
    p.assemblerState = state;
  }
  static void addStash(problem_c & p, std::unique_ptr<assembly_c> a) { p.stashedAssemblies.push_back(std::move(a)); }
  static void addSolution(problem_c & p, std::unique_ptr<solution_c> s) { p.solutions.push_back(std::move(s)); }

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

/* How many separations may lie one below the other in separation_c's tree,
 * where those of a list are each other's left parts: BurrTools goes down it
 * recursively, and each holds the states of all pieces that are there. */
constexpr unsigned int maxSeparations = 1000;

[[noreturn]] void tooManySeparations(void)
{
  unsupported("a disassembly of more than " + std::to_string(maxSeparations) + " separations one below the other");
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
      switch (type) {
        case gridType_c::GT_BRICKS: id = GridId::Bricks; period = {1, 1, 1}; break;
        case gridType_c::GT_TRIANGULAR_PRISM: id = GridId::TriangularPrism; period = {2, 2, 1}; break;
        case gridType_c::GT_SPHERES: id = GridId::Spheres; period = {2, 2, 2}; break;
        case gridType_c::GT_RHOMBIC: id = GridId::RhombicTetrahedra; period = {5, 5, 5}; break;
        case gridType_c::GT_TETRA_OCTA: id = GridId::OctahedralTetrahedra; period = {6, 6, 6}; break;
        default: throw FormatError("unknown grid type");
      }
    }

    const gridType_c * gt;
    gridType_c::gridType type;
    GridId id;
    N3 period;

    bool spheres(void) const { return id == GridId::Spheres; }
    bool bricks(void) const { return id == GridId::Bricks; }

    /* the v3 cells of a native cell (two for rhombic) */
    void cells(int x, int y, int z, std::vector<Cell> & out) const
    {
      out.clear();
      switch (type) {
        case gridType_c::GT_BRICKS:
          out.push_back({{x, y, z}, 0});
          return;
        case gridType_c::GT_SPHERES: {
          auto n = grids::sphereCell({x, y, z});
          if (!n) throw FormatError("a sphere at an odd coordinate");
          out.push_back({*n, 0});
          return;
        }
        case gridType_c::GT_TETRA_OCTA:
          push({x, y, z}, out);
          return;
        case gridType_c::GT_TRIANGULAR_PRISM: {
          /* NG's importer (import.cpp at fdae7951), floored for negative cells */
          const int ymod = ((y % 2) + 2) % 2;
          const int xn = x + 1;
          const int yn = floorDiv(3 * y + 1, 2) - floorDiv(x + ymod, 2);
          const int zn = -xn - yn;
          push({xn + z, yn + z, zn + z}, out);
          return;
        }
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
        case gridType_c::GT_SPHERES:
          return grids::sphereCentre(c.n);
        case gridType_c::GT_TETRA_OCTA:
          return grids::embedded(id, c);
        case gridType_c::GT_TRIANGULAR_PRISM: {
          const IVec3 e = grids::embedded(id, c);
          const long long s = (long long)e[0] + e[1] + e[2];
          if (s % 3 != 0) throw FormatError("not a prism cell");
          const int z = static_cast<int>(s / 3);
          const int x = e[0] - z - 1;
          const int yn = e[1] - z;
          const int y0 = (2 * yn + x) / 3;
          std::vector<Cell> tmp;
          for (int y = y0 - 4; y <= y0 + 4; y++) {
            cells(x, y, z, tmp);
            if (tmp.size() == 1 && tmp[0] == c)
              return {x, y, z};
          }
          throw FormatError("a prism cell without a native cell");
        }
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
      for (unsigned int i = 0; i <= nt; i++) {
        const unsigned int t = (i == 0) ? prefer : i - 1;
        if (i > 0 && t == prefer)
          continue;
        if (t >= nt)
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

/* ---- the poses of pieces ---- */

/* Where a piece is in the v3 frame: an orientation (a number, for the cells
 * of its shape turned some way) and a shift. Two poses of a shape are the
 * same cells exactly when they are equal. */
struct Pose {
  unsigned int orientation = 0;
  IVec3 shift = {0, 0, 0};

  bool operator==(const Pose & o) const { return orientation == o.orientation && shift == o.shift; }
};

/* Converts between native placements and poses. The same shapes come in the
 * same few orientations over and over, in every solution and after every
 * move, so what takes going through their cells is done once for each. */
class PoseCache {
  public:
    PoseCache(const NativeGrid & g, ShapeCache & sc) : grid(g), shapes(sc)
    {
      /* native() is not linear in the shift on every grid, but it repeats:
       * shifting a cell by kLatticePeriod along a lattice axis shifts its
       * native cell by the same vector wherever the cell is (rhombic cells
       * repeat every 6 embedded units, prisms every 2 native cells). Bricks
       * and spheres are linear, so every shift is a period there */
      period = grid.bricks() || grid.spheres() ? 1 : kLatticePeriod;
    }

    /* the pose of a shape turned by the v3 turn of native transformation
     * `trans`, at no shift; `cells` makes its sorted cells the first time */
    template<typename F>
    const Pose & turnedShape(unsigned int shape, unsigned int trans, F && cells)
    {
      std::optional<Pose> & p = slot(slot(byTurn, shape), trans);
      if (!p)
        p = add(shape, cells());
      return *p;
    }

    /* the pose of a native placement */
    Pose ofNative(unsigned int shape, unsigned int trans, const N3 & pos)
    {
      N3 whole, rest;
      for (int a = 0; a < 3; a++) {
        whole[a] = floorDiv(pos[a], grid.period[a]);
        rest[a] = pos[a] - grid.period[a] * whole[a];
      }
      auto & known = slot(slot(byPlacement, shape), trans);
      std::optional<Pose> & p = slot(known, (rest[0] * grid.period[1] + rest[1]) * grid.period[2] + rest[2]);
      if (!p)
        p = add(shape, toCells(grid, shapes.world(shape, trans, rest)));
      Pose r = *p;
      if (!orientations[r.orientation].cells.empty())
        for (int a = 0; a < 3; a++)
          for (int i = 0; i < 3; i++)
            r.shift[i] += whole[a] * latticeStep[a][i];
      return r;
    }

    /* a pose seen through a frame */
    Pose through(const Frame & f, const Pose & p)
    {
      if (orientations[p.orientation].cells.empty())
        return p;
      const IVec3 at = f.vec(p.shift);
      Pose r{p.orientation, {at[0] + f.T[0], at[1] + f.T[1], at[2] + f.T[2]}};
      if (f.identityRotation())
        return r;
      std::array<int, 9> R;
      std::copy(f.R, f.R + 9, R.begin());
      const auto key = std::make_pair(p.orientation, R);
      auto it = byRotation.find(key);
      if (it == byRotation.end()) {
        Frame rot = f;
        rot.T = {0, 0, 0};
        const Orientation & o = orientations[p.orientation];
        it = byRotation.emplace(key, add(o.shape, applyFrame(rot, o.cells))).first;
      }
      r.orientation = it->second.orientation;
      for (int i = 0; i < 3; i++)
        r.shift[i] += it->second.shift[i];
      return r;
    }

    /* refuses cells moved too far for the arithmetic of the moves after them */
    void checkNear(const Pose & p) const
    {
      constexpr int kFar = 1 << 26;
      const Orientation & o = orientations[p.orientation];
      if (o.cells.empty())
        return;
      for (int a = 0; a < 3; a++)
        if (o.lo[a] + p.shift[a] < -kFar || o.hi[a] + p.shift[a] > kFar)
          unsupported("a piece moved more than 2^26 cells away");
    }

    /* the first cell of a pose, none for an empty shape */
    std::optional<Cell> firstCell(const Pose & p) const
    {
      if (orientations[p.orientation].cells.empty())
        return std::nullopt;
      Cell c = orientations[p.orientation].cells[0];
      for (int a = 0; a < 3; a++)
        c.n[a] += p.shift[a];
      return c;
    }

    /* the native placement of a pose, trying the transformation `prefer`
     * first; false if there is none (see ShapeCache::solve) */
    bool toNative(const Pose & p, unsigned int prefer, unsigned int * trans, N3 * pos)
    {
      Orientation & o = orientations[p.orientation];
      IVec3 whole, rest;
      for (int a = 0; a < 3; a++) {
        whole[a] = floorDiv(p.shift[a], period);
        rest[a] = p.shift[a] - period * whole[a];
      }
      std::vector<Placement> & known = slot(o.placements, (rest[0] * period + rest[1]) * period + rest[2]);
      auto it = std::find_if(known.begin(), known.end(), [&](const Placement & x) { return x.prefer == prefer; });
      if (it == known.end()) {
        std::vector<Cell> w = o.cells;
        shift(w, rest);
        Placement n;
        n.prefer = prefer;
        if (!shapes.solve(o.shape, v3::toNative(grid, w), prefer, &n.trans, &n.pos))
          return false;
        known.push_back(n);
        it = known.end() - 1;
      }
      *trans = it->trans;
      *pos = it->pos;
      if (!o.cells.empty())   // an empty shape is at the same place always
        for (int a = 0; a < 3; a++)
          for (int i = 0; i < 3; i++)
            (*pos)[i] += whole[a] * nativeStep[a][i];
      return true;
    }

  private:
    static constexpr int kLatticePeriod = 6;

    struct Placement {
      unsigned int prefer = 0;
      unsigned int trans = 0;
      N3 pos = {0, 0, 0};
    };
    struct Orientation {
      unsigned int shape = 0;
      std::vector<Cell> cells;   ///< sorted, the first one at 0 0 0
      IVec3 lo = {0, 0, 0}, hi = {0, 0, 0};
      std::vector<std::vector<Placement>> placements;   ///< per shift within a period
    };

    template<typename T>
    static T & slot(std::vector<T> & v, size_t i)
    {
      if (i >= v.size())
        v.resize(i + 1);
      return v[i];
    }

    static void shift(std::vector<Cell> & cells, const IVec3 & t)
    {
      for (auto & c : cells)   // stays sorted
        for (int a = 0; a < 3; a++)
          c.n[a] += t[a];
    }

    /* the pose with these sorted cells, its orientation a new one if no
     * other has the same cells (a symmetric piece comes back to itself) */
    Pose add(unsigned int shape, std::vector<Cell> cells)
    {
      Pose p;
      if (!cells.empty()) {
        p.shift = cells[0].n;
        shift(cells, {-p.shift[0], -p.shift[1], -p.shift[2]});
      }
      for (; p.orientation < orientations.size(); p.orientation++)
        if (orientations[p.orientation].shape == shape && orientations[p.orientation].cells == cells)
          return p;
      if (!cells.empty() && !stepsKnown)
        findSteps(cells[0]);
      Orientation o;
      o.shape = shape;
      for (const auto & c : cells)
        for (int a = 0; a < 3; a++) {
          o.lo[a] = std::min(o.lo[a], c.n[a]);
          o.hi[a] = std::max(o.hi[a], c.n[a]);
        }
      o.cells = std::move(cells);
      orientations.push_back(std::move(o));
      return p;
    }

    /* how far a period along each axis goes on the other side */
    void findSteps(const Cell & c)
    {
      const N3 at = grid.native(c);
      std::vector<Cell> from, to;
      grid.cells(at[0], at[1], at[2], from);
      for (int a = 0; a < 3; a++) {
        Cell moved = c;
        moved.n[a] += period;
        const N3 n = grid.native(moved);
        N3 far = at;
        far[a] += grid.period[a];
        grid.cells(far[0], far[1], far[2], to);
        for (int i = 0; i < 3; i++) {
          nativeStep[a][i] = n[i] - at[i];
          latticeStep[a][i] = to[0].n[i] - from[0].n[i];
        }
      }
      stepsKnown = true;
    }

    const NativeGrid & grid;
    ShapeCache & shapes;
    int period;
    bool stepsKnown = false;
    std::array<N3, 3> nativeStep{};      ///< of `period` along each lattice axis
    std::array<IVec3, 3> latticeStep{};  ///< of the grid's period along each native axis
    std::vector<Orientation> orientations;
    std::vector<std::vector<std::optional<Pose>>> byTurn;                     ///< shape, transformation
    std::vector<std::vector<std::vector<std::optional<Pose>>>> byPlacement;   ///< and position in a period
    std::map<std::pair<unsigned int, std::array<int, 9>>, Pose> byRotation;
};

/* the v3 orientation and t of a native placement */
void toPlace(const NativeGrid & g, ShapeCache & sc, PoseCache & poses, unsigned int shape, unsigned int trans,
             const N3 & pos, Place & out)
{
  const TurnMap & tm = turnMap(g);
  const Pose w = poses.ofNative(shape, trans, pos);
  if (g.spheres()) {
    out.q = tm.toQuat.at(trans);
    out.rot.reset();
  } else {
    out.rot = turnNames(turnGroup(g.id))[tm.toTurn.at(trans)];
    out.q.reset();
  }
  out.t = {0, 0, 0};
  const std::vector<Cell> & cells = sc.cells(shape);
  if (cells.empty())
    return;
  const Pose & atOrigin = poses.turnedShape(shape, trans, [&] { return placedCells(g, cells, out); });
  if (atOrigin.orientation != w.orientation)
    throw FormatError(g.spheres() ? "a sphere placement that is no turn of its shape"
                                  : "a placement that is no turn of its shape");
  for (int a = 0; a < 3; a++)
    out.t[a] = w.shift[a] - atOrigin.shift[a];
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

/* what the pieces of a problem are, per global piece number */
struct PieceInfo {
  std::string id;
  std::string part;
  unsigned int shape = 0;
};

std::vector<PieceInfo> pieceInfos(const problem_c & pr)
{
  std::vector<PieceInfo> r;
  for (unsigned int p = 0; p < pr.getNumberOfParts(); p++) {
    const unsigned int mx = pr.getPartMaximum(p);
    for (unsigned int c = 0; c < mx; c++)
      r.push_back({mx == 1 ? partId(p) : partId(p) + "." + std::to_string(c + 1), partId(p), pr.getShapeIdOfPart(p)});
  }
  return r;
}

/* ===================================================================== */
/* toV3                                                                   */
/* ===================================================================== */

Shape toShape(const NativeGrid & g, const voxel_c & v, unsigned int idx)
{
  if (v.getX() > 4096 || v.getY() > 4096 || v.getZ() > 4096)
    unsupported("a shape larger than 4096 cells along an axis");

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

  auto cell = [&](const Cell & c, voxel_type vt) {
    ShapeCell sc;
    sc.n = c.n;
    sc.k = c.k;
    sc.state = (vt & 3) == voxel_c::VX_VARIABLE ? CellState::Variable : CellState::Filled;
    if (vt >> 2)
      sc.color = colorId((vt >> 2) - 1u);
    s.cells.push_back(std::move(sc));
  };
  if (g.bricks()) {       // runs of equal cells
    for (unsigned int x = 0; x < v.getX(); x++)
      for (unsigned int y = 0; y < v.getY(); y++) {
        voxel_type run = voxel_c::VX_EMPTY;
        for (unsigned int z = 0; z < v.getZ(); z++) {
          const voxel_type vt = v.isEmpty(x, y, z) ? voxel_type(voxel_c::VX_EMPTY) : v.get(x, y, z);
          if (vt == voxel_c::VX_EMPTY)
            ;
          else if (vt == run)
            s.cells.back().size[2]++;
          else
            cell({{(int)x, (int)y, (int)z}, 0}, vt);
          run = vt;
        }
      }
    return s;
  }
  std::vector<Cell> tmp;
  for (unsigned int z = 0; z < v.getZ(); z++)
    for (unsigned int y = 0; y < v.getY(); y++)
      for (unsigned int x = 0; x < v.getX(); x++) {
        if (v.isEmpty(x, y, z))
          continue;
        g.cells(x, y, z, tmp);
        for (const auto & c : tmp)
          cell(c, v.get(x, y, z));
      }
  std::sort(s.cells.begin(), s.cells.end(), [](const ShapeCell & a, const ShapeCell & b) {
    return a.n != b.n ? a.n < b.n : a.k < b.k;
  });
  return s;
}

class ToV3 {
  public:
    ToV3(const puzzle_c & p) : puz(p), grid(p.getGridType()), shapes(p, grid), poses(grid, shapes) {}
    Document run(bool includeSolutions = true);
    Solution convertSolution(const solution_c & sol, const std::vector<PieceInfo> & infos);

  private:
    const puzzle_c & puz;
    NativeGrid grid;
    ShapeCache shapes;
    PoseCache poses;

    Problem problem(const problem_c & pr, unsigned int idx, bool includeSolutions);
    Assembly assembly(const assembly_c & a, const std::vector<PieceInfo> & infos);

    /* The pieces a disassembly has at some point: those whose groupOf is the
     * number. The file does not say which are there, so they must be right. */
    struct Group {
      unsigned int number;
      size_t count;
    };
    std::vector<unsigned int> groupOf;   ///< by global piece number
    unsigned int lastGroup = 0;
    std::vector<Separation> moveList(const assembly_c & a, const separation_c & first, Group there, Frame F,
                                     const std::vector<PieceInfo> & infos, unsigned int level);
    Separation separation(const assembly_c & a, const separation_c & s, Group & there, Group & removed, Frame & F,
                          const std::vector<PieceInfo> & infos);
};

Document ToV3::run(bool includeSolutions)
{
  Document doc;
  doc.grid = grid.id;

  Meta m;
  m.generator = Generator{"BurrTools", burrToolsVersion()};
  if (!puz.getComment().empty())
    m.comment = Comment{xmlText(puz.getComment()), puz.getCommentPopup()};
  doc.meta = m;

  if (puz.colorNumber() > 63)
    unsupported("more than 63 colours");
  for (unsigned int i = 0; i < puz.colorNumber(); i++) {
    unsigned char r, gg, b;
    puz.getColor(i, &r, &gg, &b);
    doc.colors.push_back({colorId(i), (std::uint32_t)r << 16 | (std::uint32_t)gg << 8 | b});
  }

  for (unsigned int i = 0; i < puz.getNumberOfShapes(); i++)
    doc.shapes.push_back(toShape(grid, *puz.getShape(i), i));

  for (unsigned int i = 0; i < puz.getNumberOfProblems(); i++)
    doc.problems.push_back(problem(*puz.getProblem(i), i, includeSolutions));

  return doc;
}

Assembly ToV3::assembly(const assembly_c & a, const std::vector<PieceInfo> & infos)
{
  Assembly r;
  for (unsigned int i = 0; i < a.placementCount() && i < infos.size(); i++) {
    if (!a.isPlaced(i))
      continue;
    Place p;
    p.id = infos[i].id;
    p.part = infos[i].part;
    toPlace(grid, shapes, poses, infos[i].shape, a.getTransformation(i), {a.getX(i), a.getY(i), a.getZ(i)}, p);
    r.places.push_back(std::move(p));
  }
  return r;
}

/* A separation_c and what becomes of the pieces that stay (its left part, and
 * that one's) are one list; what becomes of the removed pieces is inside their
 * exit. `there` are the pieces to take apart, `level` how many separations are
 * above. */
std::vector<Separation> ToV3::moveList(const assembly_c & a, const separation_c & first, Group there, Frame F,
                                       const std::vector<PieceInfo> & infos, unsigned int level)
{
  std::vector<Separation> list;
  for (const separation_c * s = &first; s; s = s->getLeft()) {
    if (++level > maxSeparations)
      tooManySeparations();
    Group removed;
    list.push_back(separation(a, *s, there, removed, F, infos));
    if (s->getRemoved())
      list.back().inside = moveList(a, *s->getRemoved(), removed, F, infos, level);
  }
  return list;
}

/* the moves and the exit of one separation, which splits `there` into the
 * pieces that stay and `removed` */
Separation ToV3::separation(const assembly_c & a, const separation_c & s, Group & there, Group & removed, Frame & F,
                            const std::vector<PieceInfo> & infos)
{
  const unsigned int np = s.getPieceNumber();
  Separation st;
  PieceList names;
  names.reserve(np);
  const Group own{++lastGroup, np};
  bool same = np == there.count;
  for (unsigned int j = 0; j < np; j++) {
    names.push_back(infos.at(s.getPieceName(j)).id);
    /* a piece listed twice is in the new group the second time */
    same = std::exchange(groupOf.at(s.getPieceName(j)), own.number) == there.number && same;
  }
  if (!same)
    throw FormatError("a separation of other pieces than the ones that are there");
  there = own;
  removed = {++lastGroup, 0};

  auto shapeOf = [&](unsigned int j) { return infos.at(s.getPieceName(j)).shape; };
  auto transOf = [&](const state_c * state, unsigned int j) {
    return state->hasTrans() ? state->getTrans(j) : (unsigned int)a.getTransformation(s.getPieceName(j));
  };
  /* the pose of a piece in a state, in the master frame */
  auto masterPose = [&](unsigned int i, unsigned int j) {
    const state_c * state = s.getState(i);
    return poses.ofNative(shapeOf(j), transOf(state, j), {state->getX(j), state->getY(j), state->getZ(j)});
  };

  const unsigned int moves = s.getMoves();
  std::vector<Pose> cur(np), now(np);   // v3 frame
  for (unsigned int j = 0; j < np; j++)
    cur[j] = poses.through(F, masterPose(0, j));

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
          t.pieces.push_back(names[j]);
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
        const Pose next = poses.through(Fnext, masterPose(i + 1, j));
        if (!(next == (movedV3[j] ? poses.through(v3turn, cur[j]) : cur[j])))
          throw FormatError("a turn in a disassembly does not match its states");
        cur[j] = next;
      }
    } else {
      std::vector<IVec3> delta(np);
      bool stays = false;
      for (unsigned int j = 0; j < np; j++) {
        now[j] = poses.through(F, masterPose(i + 1, j));
        if (now[j].orientation != cur[j].orientation)
          throw FormatError("a piece that changes shape between two states of a disassembly");
        for (int c = 0; c < 3; c++)
          delta[j][c] = now[j].shift[c] - cur[j].shift[c];
        stays = stays || delta[j] == IVec3{0, 0, 0};
      }
      /* when every piece moved (older files move both halves apart), the
       * first piece's motion is the frame's: the others move relative to it */
      if (!stays) {
        const IVec3 d0 = delta[0];
        Fnext = Frame::translation({-d0[0], -d0[1], -d0[2]}) * F;
        for (unsigned int j = 0; j < np; j++) {
          for (int c = 0; c < 3; c++)
            delta[j][c] -= d0[c];
          now[j] = poses.through(Fnext, masterPose(i + 1, j));
        }
      }
      std::map<IVec3, PieceList> byDelta;
      for (unsigned int j = 0; j < np; j++) {
        if (delta[j] != IVec3{0, 0, 0})
          byDelta[delta[j]].push_back(names[j]);
        cur[j] = now[j];
      }
      if (byDelta.size() > 1) {
        CoordinatedStep cs;
        for (const auto & [dn, pcs] : byDelta)
          cs.moves.emplace_back(Slide{pcs, dn});
        move = std::move(cs);
      } else if (!byDelta.empty()) {
        move = Slide{byDelta.begin()->second, byDelta.begin()->first};
      }
      /* A no-op state (byDelta empty: every piece stayed at the same position
       * or shifted rigidly together) produces no v3 move; legacy/hand-edited
       * files with redundant states drop them cleanly on v3 save. */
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
      byDir[*dn].push_back(names[j]);
      groupOf[s.getPieceName(j)] = removed.number;
      removed.count++;
      there.count--;
    }
    if (byDir.size() != 1)
      throw FormatError("a separation that removes nothing or in several directions");
    st.exit = Exit{byDir.begin()->second, byDir.begin()->first};
  }
  return st;
}

/* separationInfo_c holds the tree in preorder: a separation, its left part
 * (staying), its removed part, with 0 where there is none. The separations of a
 * list are each other's left parts, so they come first, one after the other,
 * and then what is inside them, from the last to the first. */
std::vector<SummaryExit> summaryExits(const std::vector<unsigned int> & v, const std::vector<unsigned int> & rot,
                                      size_t & i, unsigned int level)
{
  std::vector<SummaryExit> list;
  while (true) {
    if (i >= v.size() || i >= rot.size())
      throw FormatError("a corrupt disassembly summary");
    if (v[i] == 0)
      break;
    if (v[i] < 2 || rot[i] > v[i] - 2)
      throw FormatError("a corrupt disassembly summary");
    if (++level > maxSeparations)
      tooManySeparations();
    list.push_back({v[i] - 1, rot[i], {}});
    i++;
  }
  i++;
  for (auto x = list.rbegin(); x != list.rend(); ++x)
    x->inside = summaryExits(v, rot, i, level--);
  return list;
}

Problem ToV3::problem(const problem_c & pr, unsigned int idx, bool includeSolutions)
{
  Problem p;
  p.id = "prob" + std::to_string(idx + 1);
  if (!pr.getName().empty())
    p.name = xmlText(pr.getName());
  if (pr.maxHolesDefined())
    p.maxHoles = pr.getMaxHoles();
  if (pr.resultValid())
    p.assembled = shapeId(pr.getResultId());
  if (grid.bricks()) {
    p.rotations = pr.getRotations();
    /* the one in force also when none was chosen: the file has no default */
    const rotationGeometry::model_t rm = rotationModelOf(pr);
    p.physicalModel = PhysicalModel{rm.play, rm.chamfer};
  }

  unsigned long long pieces = 0;
  for (unsigned int i = 0; i < pr.getNumberOfParts(); i++) {
    const unsigned int mx = pr.getPartMaximum(i);
    bt_assert(mx > 0);
    if (mx == 0)
      throw FormatError("a problem part with maximum count 0");
    if (mx > 65535)
      unsupported("more than 65535 copies of a part");
    pieces += mx;
    if (pieces > 10000)
      unsupported("a problem of more than 10000 pieces");
    Part part;
    part.id = partId(i);
    part.shape = shapeId(pr.getShapeIdOfPart(i));
    part.min = pr.getPartMinimum(i);
    part.max = mx;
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
        s.rotations = *mode != "off";
    p.solveStatus = s;

    if (st == SS_SOLVING || st == SS_SOLVED) {
      SolverSettings set;
      if (const auto was = pr.getSearchSettings()) {
        SolverSettings::Search r;
        r.disassemble = was->disassemble;
        r.keepDisassemblies = was->keepDisassemblies;
        r.countOnly = was->countOnly;
        r.thoroughRotationCheck = was->thoroughRotationCheck;
        r.sort = searchSortNames[was->sort];
        r.limit = std::max(was->limit, 1u);
        r.keepEvery = std::max(was->keepEvery, 1u);
        set.search = std::move(r);
      }
      /* "off" alone would only repeat rotations="false" */
      if (const auto mode = BridgeAccess::rotationMode(pr); mode && (set.search || *mode != "off"))
        set.rotationMode = mode;
      if (set.search || set.rotationMode)
        p.solverSettings = std::move(set);
    }
  }

  const std::vector<PieceInfo> infos = pieceInfos(pr);

  if (st == SS_SOLVING) {
    Resume r;
    std::string engine, state;
    if (BridgeAccess::resumeState(pr, &engine, &state)) {
      r.engine = engine;
      r.state = state;
    }
    for (const auto & a : BridgeAccess::stash(pr))
      r.pending.push_back({assembly(*a, infos)});
    if (r.state || !r.pending.empty()) {
      if (r.engine.empty())
        r.engine = "assembler";
      p.resume = std::move(r);
    }
  }

  if (includeSolutions) {
    for (unsigned int i = 0; i < pr.getNumberOfSavedSolutions(); i++)
      p.solutions.push_back(convertSolution(*pr.getSavedSolution(i), infos));
  }
  return p;
}

Solution ToV3::convertSolution(const solution_c & sol, const std::vector<PieceInfo> & infos)
{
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
  s.assembly = assembly(*sol.getAssembly(), infos);
  if (const separation_c * d = sol.getDisassembly()) {
    Disassembly dis;
    groupOf.assign(infos.size(), 0);
    Group placed{lastGroup = 1, 0};
    for (unsigned int i = 0; i < sol.getAssembly()->placementCount() && i < infos.size(); i++)
      if (sol.getAssembly()->isPlaced(i)) {
        groupOf[i] = placed.number;
        placed.count++;
      }
    dis.separations = moveList(*sol.getAssembly(), *d, placed, Frame(), infos, 0);
    s.disassembly = std::move(dis);
  } else if (const auto * info = dynamic_cast<const separationInfo_c *>(sol.getDisassemblyInfo())) {
    DisassemblySummary sum;
    size_t at = 0;
    sum.exits = summaryExits(BridgeAccess::summaryValues(*info), BridgeAccess::summaryRotations(*info), at, 0);
    if (sum.exits.empty())
      throw FormatError("a corrupt disassembly summary");
    s.summary = std::move(sum);
  }
  if (const auto & d = sol.getDifficulty()) {
    Difficulty k{d->apart, d->turns, {}};
    for (const solutionDifficulty_t::stage_t & x : d->stages)
      k.stages.push_back({x.moves, x.expected, x.choices, x.positions, x.complete});
    s.difficulty = std::move(k);
  }
  return s;
}

/* ===================================================================== */
/* fromV3                                                                 */
/* ===================================================================== */

struct PieceState {
  Pose pose;                ///< v3 frame
  unsigned int trans = 0;   ///< master
  N3 pos = {0, 0, 0};       ///< master
};

/* calls f with each cell of an area */
template<typename F>
void eachCell(const ShapeCell & a, F && f)
{
  for (int x = 0; x < a.size[0]; x++)
    for (int y = 0; y < a.size[1]; y++)
      for (int z = 0; z < a.size[2]; z++)
        f(Cell{{a.n[0] + x, a.n[1] + y, a.n[2] + z}, a.k});
}

/* The cells of a document shape. Only placing a piece needs them one by one,
 * so they are made then: result shapes are large and never placed. */
class DocCells {
  public:
    explicit DocCells(const Shape & s)
    {
      areas.reserve(s.cells.size());
      for (const auto & c : s.cells)
        areas.push_back({c.n, c.k, c.size});
    }

    /* all cells, sorted */
    const std::vector<Cell> & all(void)
    {
      if (cells.empty()) {
        for (const auto & a : areas) {
          ShapeCell c;
          c.n = a.n;
          c.k = a.k;
          c.size = a.size;
          eachCell(c, [&](const Cell & x) { cells.push_back(x); });
        }
        std::sort(cells.begin(), cells.end());
      }
      return cells;
    }

  private:
    struct Area {
      IVec3 n;
      unsigned int k;
      IVec3 size;
    };
    std::vector<Area> areas;
    std::vector<Cell> cells;
};

bool hasTurn(const std::vector<Separation> & list)
{
  return std::any_of(list.begin(), list.end(), [](const Separation & s) {
    return std::any_of(s.moves.begin(), s.moves.end(), [](const Move & m) { return std::holds_alternative<Turn>(m); }) ||
           hasTurn(s.inside);
  });
}

/* the inverse of summaryExits() */
void summaryValues(const std::vector<SummaryExit> & list, unsigned int level, std::vector<unsigned int> & v,
                   std::vector<unsigned int> & rot)
{
  for (const auto & x : list) {
    if (++level > maxSeparations)
      tooManySeparations();
    v.push_back(x.moves + 1);
    rot.push_back(x.rotations);
  }
  v.push_back(0);
  rot.push_back(0);
  for (auto x = list.rbegin(); x != list.rend(); ++x)
    summaryValues(x->inside, level--, v, rot);
}

class FromV3 {
  public:
    FromV3() = default;
    void initBase(const Document & headerDoc);
    /* `problem` is the number of p in the document */
    std::unique_ptr<solution_c> convertSolution(const Problem & p, size_t problem, const Solution & sol);
    std::unique_ptr<puzzle_c> finish(const Document & fullDoc,
                                     std::map<size_t, std::vector<std::unique_ptr<solution_c>>> * streamedSolutions);

  private:
    std::unique_ptr<puzzle_c> puz;
    std::unique_ptr<NativeGrid> grid;
    std::unique_ptr<ShapeCache> shapes;
    std::unique_ptr<PoseCache> poses;
    std::map<std::string, unsigned int> colorIdx;   ///< 1-based
    std::map<std::string, unsigned int> shapeIdx;
    std::map<std::string, size_t> docShapeIdx;
    std::vector<DocCells> docCells;                  ///< the document's cells of each shape

    void problem(const Problem & p, size_t idx, std::vector<std::unique_ptr<solution_c>> * preloadedSolutions);

    /* The pieces of the assembly converted last, numbered as it lists them.
     * Nearly always the next solution of the problem places the same ones,
     * and then only `state` is new. */
    struct Pieces {
      size_t problem = ~size_t(0);           ///< whose pieces these are
      unsigned int total = 0;                ///< global piece numbers of the problem
      std::vector<unsigned int> firstOfPart; ///< the first global piece number of each part
      IdTable parts;
      IdTable places;
      std::vector<unsigned int> part;        ///< of each place
      std::vector<unsigned int> global;      ///< the global piece number of each place
      std::vector<unsigned int> order;       ///< the places by part
      bool known = false;                    ///< the places are numbered
      std::vector<PieceState> state;
      bool anyTurn = false;
    };
    Pieces pcs;
    void numberPieces(const Problem & p, size_t problem, const Assembly & a);
    std::unique_ptr<assembly_c> assembly(const Problem & p, size_t problem, const Assembly & a);
    std::unique_ptr<separation_c> moveList(const std::vector<Separation> & list, std::vector<unsigned int> there,
                                           Frame G, unsigned int level);
    std::vector<state_c> separation(const Separation & s, const std::vector<unsigned int> & mine,
                                    const std::vector<bool> & removed, Frame & G);
    void solveMaster(PieceState & ps, const Frame & G);
    void move(PieceState & ps, const Frame & X);
};

void FromV3::initBase(const Document & doc)
{
  gridType_c::gridType gt;
  switch (doc.grid) {
    case GridId::Bricks: gt = gridType_c::GT_BRICKS; break;
    case GridId::TriangularPrism: gt = gridType_c::GT_TRIANGULAR_PRISM; break;
    case GridId::Spheres: gt = gridType_c::GT_SPHERES; break;
    case GridId::RhombicTetrahedra: gt = gridType_c::GT_RHOMBIC; break;
    case GridId::OctahedralTetrahedra: gt = gridType_c::GT_TETRA_OCTA; break;
    default: unsupported(std::string("the ") + gridName(doc.grid) + " grid");
  }
  puz = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gt));
  grid = std::make_unique<NativeGrid>(puz->getGridType());

  if (doc.colors.size() > 63)
    unsupported("more than 63 colours");
  for (size_t i = 0; i < doc.colors.size(); i++) {
    const std::uint32_t c = doc.colors[i].rgb;
    puz->addColor((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
    colorIdx[doc.colors[i].id] = static_cast<unsigned int>(i + 1);
  }

  for (size_t si = 0; si < doc.shapes.size(); si++) {
    const Shape & s = doc.shapes[si];
    docShapeIdx[s.id] = si;
    /* the native cell of every v3 cell, and their extent; on bricks they are
     * the same, and the areas' corners give the extent */
    std::vector<N3> nat;
    N3 mn = {0, 0, 0}, mx = {0, 0, 0};
    bool first = true;
    auto extend = [&](const N3 & lo, const N3 & hi) {
      for (int a = 0; a < 3; a++) {
        mn[a] = first ? lo[a] : std::min(mn[a], lo[a]);
        mx[a] = first ? hi[a] : std::max(mx[a], hi[a]);
      }
      first = false;
    };
    for (const auto & b : s.cells) {
      if (grid->bricks())
        extend(b.n, {b.n[0] + b.size[0] - 1, b.n[1] + b.size[1] - 1, b.n[2] + b.size[2] - 1});
      else
        eachCell(b, [&](const Cell & c) {
          nat.push_back(grid->native(c));
          extend(nat.back(), nat.back());
        });
    }
    /* the editor's box: on bricks the workspace is it exactly (the other
     * grids' boxes are no boxes of cells, and are not written) */
    bool sized = !s.cells.empty();
    if (s.workspace && s.workspace->n && s.workspace->size && grid->bricks()) {
      for (int a = 0; a < 3; a++) {
        const int lo = (*s.workspace->n)[a], hi = (*s.workspace->n)[a] + (*s.workspace->size)[a] - 1;
        mn[a] = sized ? std::min(mn[a], lo) : lo;
        mx[a] = sized ? std::max(mx[a], hi) : hi;
      }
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
          if (in >> b[0] >> b[1] >> b[2] && (in >> std::ws).eof() && b[0] >= 1 && b[1] >= 1 && b[2] >= 1)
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
    size_t next = 0, filled = 0;
    for (const auto & b : s.cells) {
      const voxel_type vt = static_cast<voxel_type>(
          (b.state == CellState::Variable ? voxel_c::VX_VARIABLE : voxel_c::VX_FILLED) |
          ((b.color ? colorIdx.at(*b.color) : 0) << 2));
      eachCell(b, [&](const Cell & c) {
        const N3 & n = grid->bricks() ? c.n : nat[next++];
        const int x = n[0] + shift[0], y = n[1] + shift[1], z = n[2] + shift[2];
        if (!v->validCoordinate(x, y, z))
          throw FormatError("a cell the grid cannot hold");
        const voxel_type old = v->get(x, y, z);
        if (old == voxel_c::VX_EMPTY) {
          v->set(x, y, z, vt);
          filled++;
        } else if (old != vt)
          unsupported("the two halves of a rhombic cell in different states or colours");
      });
    }
    /* no v3 cell is given twice, so the native cells are whole when there
     * are as many v3 cells as they have together */
    if (grid->type == gridType_c::GT_RHOMBIC && nat.size() != 2 * filled)
      unsupported("a rhombic tetrahedron without the other half of its rhombic cell");
    v->skipRecalcBoundingBox(false);
    if (s.name)
      v->setName(*s.name);
    v->setWeight(s.weight);
    shapeIdx[s.id] = puz->addShape(std::move(v));
    docCells.emplace_back(s);
  }
  shapes = std::make_unique<ShapeCache>(*puz, *grid);
  poses = std::make_unique<PoseCache>(*grid, *shapes);
}

std::unique_ptr<puzzle_c> FromV3::finish(
    const Document & doc,
    std::map<size_t, std::vector<std::unique_ptr<solution_c>>> * streamedSolutions)
{
  if (doc.meta && doc.meta->comment) {
    puz->setComment(doc.meta->comment->text);
    puz->setCommentPopup(doc.meta->comment->popup);
  }

  for (size_t pi = 0; pi < doc.problems.size(); pi++) {
    const auto & p = doc.problems[pi];
    std::vector<std::unique_ptr<solution_c>> * pre = nullptr;
    if (streamedSolutions) {
      auto it = streamedSolutions->find(pi);
      if (it != streamedSolutions->end())
        pre = &it->second;
    }
    problem(p, pi, pre);
  }

  return std::move(puz);
}

void FromV3::solveMaster(PieceState & ps, const Frame & G)
{
  unsigned int t;
  N3 pos;
  if (!poses->toNative(poses->through(G, ps.pose), ps.trans, &t, &pos))
    throw FormatError("a disassembly step that changes a piece's shape");
  ps.trans = t;
  ps.pos = pos;
}

/* moves a piece by X. Each move adds at most a few 2^24 (the reader's limit
 * on vectors and pivots): checked after every one, the sums cannot overflow */
void FromV3::move(PieceState & ps, const Frame & X)
{
  ps.pose = poses->through(X, ps.pose);
  poses->checkNear(ps.pose);
}

/* finds the global piece number of every place */
void FromV3::numberPieces(const Problem & p, size_t problem, const Assembly & a)
{
  if (pcs.problem != problem) {
    pcs = Pieces();
    unsigned long long pieceSum = 0;
    for (const auto & part : p.parts)
      pieceSum += part.max;
    if (pieceSum > 10000)
      unsupported("a problem of more than 10000 pieces");
    for (const auto & part : p.parts) {
      pcs.firstOfPart.push_back(pcs.total);
      pcs.total += part.max;
      pcs.parts.insert(part.id);
    }
    pcs.problem = problem;
  }

  bool same = pcs.known && pcs.places.size() == a.places.size();
  for (size_t i = 0; same && i < a.places.size(); i++)
    same = pcs.places[i] == a.places[i].id && pcs.parts[pcs.part[i]] == a.places[i].part;
  if (same)
    return;

  pcs.known = false;
  pcs.places.clear();
  pcs.part.clear();
  pcs.order.clear();
  pcs.global.assign(a.places.size(), 0);
  for (const auto & pl : a.places) {
    pcs.places.insert(pl.id);
    pcs.part.push_back(pcs.parts.find(pl.part));
    pcs.order.push_back(static_cast<unsigned int>(pcs.order.size()));
  }
  std::stable_sort(pcs.order.begin(), pcs.order.end(),
                   [&](unsigned int x, unsigned int y) { return pcs.part[x] < pcs.part[y]; });

  for (size_t at = 0; at < pcs.order.size();) {
    const unsigned int pi = pcs.part[pcs.order[at]];
    const Part & part = p.parts.at(pi);
    size_t end = at;
    while (end < pcs.order.size() && pcs.part[pcs.order[end]] == pi)
      end++;
    /* copies by the id convention (p2.3 is the third), else in order */
    std::vector<unsigned int> copy(end - at);
    bool conv = true;
    std::set<unsigned int> used;
    for (size_t i = 0; i < copy.size() && conv; i++) {
      const std::string & id = a.places[pcs.order[at + i]].id;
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
    for (size_t i = 0; i < copy.size(); i++)
      pcs.global[pcs.order[at + i]] = pcs.firstOfPart[pi] + (conv ? copy[i] : static_cast<unsigned int>(i));
    at = end;
  }
  pcs.known = true;
}

std::unique_ptr<assembly_c> FromV3::assembly(const Problem & p, size_t problem, const Assembly & a)
{
  numberPieces(p, problem, a);
  pcs.state.assign(a.places.size(), PieceState());

  constexpr unsigned int nowhere = ~0u;
  std::vector<unsigned int> placed(pcs.total, nowhere);
  const TurnMap & tm = turnMap(*grid);
  for (unsigned int i : pcs.order) {
    const Place & pl = a.places[i];
    const std::string & shape = p.parts[pcs.part[i]].shape;
    unsigned int prefer;
    if (grid->spheres()) {
      auto it = tm.quatToTrans.find(*pl.q);
      if (it == tm.quatToTrans.end())
        unsupported("a sphere turn outside the 120 turns of the spheres grid");
      prefer = it->second;
    } else {
      prefer = tm.toTrans.at(*grids::turnIndex(grid->id, *pl.rot));
    }
    PieceState & ps = pcs.state[i];
    ps.pose = poses->turnedShape(shapeIdx.at(shape), prefer, [&] {
      Place atOrigin = pl;
      atOrigin.t = {0, 0, 0};
      return placedCells(*grid, docCells[docShapeIdx.at(shape)].all(), atOrigin);
    });
    ps.pose = poses->through(Frame::translation(pl.t), ps.pose);
    if (!poses->toNative(ps.pose, prefer, &ps.trans, &ps.pos))
      throw FormatError("a placement that is no turn of its shape");
    if (std::abs(ps.pos[0]) > 30000 || std::abs(ps.pos[1]) > 30000 || std::abs(ps.pos[2]) > 30000)
      unsupported("a piece placed more than 30000 cells away");
    placed[pcs.global[i]] = i;
  }

  auto r = std::make_unique<assembly_c>(puz->getGridType());
  for (unsigned int i : placed) {
    if (i == nowhere) {
      r->addNonPlacement();
      continue;
    }
    const PieceState & ps = pcs.state[i];
    r->addPlacement(static_cast<unsigned char>(ps.trans), ps.pos[0], ps.pos[1], ps.pos[2]);
  }
  return r;
}

/* `there` are the pieces to take apart (numbers of places), `level` how many
 * separations are above */
std::unique_ptr<separation_c> FromV3::moveList(const std::vector<Separation> & list, std::vector<unsigned int> there,
                                               Frame G, unsigned int level)
{
  struct Part {
    std::vector<unsigned int> pieces;   ///< global piece numbers
    std::vector<state_c> states;
    std::unique_ptr<separation_c> removed;
  };
  std::vector<Part> parts;
  parts.reserve(list.size());
  for (const auto & s : list) {
    if (++level > maxSeparations)
      tooManySeparations();
    std::vector<unsigned int> leaving;
    std::vector<bool> removed(pcs.state.size(), false);
    for (const auto & id : s.exit.pieces) {
      leaving.push_back(pcs.places.find(id));
      removed[leaving.back()] = true;
    }
    Part & p = parts.emplace_back();
    p.pieces.reserve(there.size());
    for (unsigned int i : there)
      p.pieces.push_back(pcs.global[i]);
    p.states = separation(s, there, removed, G);
    if (!s.inside.empty())
      p.removed = moveList(s.inside, std::move(leaving), G, level);
    std::erase_if(there, [&](unsigned int i) { return removed[i]; });
  }
  /* each is the left part of the one before */
  std::unique_ptr<separation_c> sep;
  for (auto p = parts.rbegin(); p != parts.rend(); ++p) {
    sep = std::make_unique<separation_c>(std::move(p->removed), std::move(sep), p->pieces);
    sep->addstates(std::move(p->states));
  }
  return sep;
}

/* the states of one separation. `mine` are the pieces that are there
 * (master's local numbers are their places in it), `removed` says of every
 * placed piece whether it leaves. */
std::vector<state_c> FromV3::separation(const Separation & s, const std::vector<unsigned int> & mine,
                                        const std::vector<bool> & removed, Frame & G)
{
  const unsigned int np = static_cast<unsigned int>(mine.size());
  /* the piece a turn keeps in place: when it turns, master turns the
   * others the other way (stateRotation_t::inverse) */
  const unsigned int zero = mine[0];

  std::vector<state_c> states;
  states.reserve(s.moves.size() + 2);
  auto snapshot = [&](const stateRotation_t * rot) {
    state_c & st = states.emplace_back(np);
    for (unsigned int j = 0; j < np; j++) {
      const PieceState & ps = pcs.state[mine[j]];
      st.set(j, ps.pos[0], ps.pos[1], ps.pos[2]);
      if (pcs.anyTurn)
        st.setTrans(j, ps.trans);
    }
    if (rot)
      st.setRotation(*rot);
  };
  snapshot(nullptr);
  std::vector<unsigned int> moving;

  for (const Move & mo : s.moves) {
    if (const auto * cs = std::get_if<CoordinatedStep>(&mo)) {
      for (const auto & sl : cs->moves) {
        const Frame X = Frame::translation(sl.dn);
        for (const auto & id : sl.pieces) {
          PieceState & ps = pcs.state[pcs.places.find(id)];
          move(ps, X);
          solveMaster(ps, G);
        }
      }
      snapshot(nullptr);
      continue;
    }
    moving.clear();
    Frame X;
    std::optional<TurnDesc> turn;
    if (const auto * sl = std::get_if<Slide>(&mo)) {
      for (const auto & id : sl->pieces)
        moving.push_back(pcs.places.find(id));
      X = Frame::translation(sl->dn);
    } else {
      const auto * t = &std::get<Turn>(mo);
      if (!grid->bricks())
        unsupported("turns off the cube grid");
      if (t->angle != 90 && t->angle != -90)
        unsupported("turns other than quarter turns");
      for (const auto & id : t->pieces)
        moving.push_back(pcs.places.find(id));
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
    for (unsigned int i : moving)
      move(pcs.state[i], X);

    const bool zeroMoves = turn && std::find(moving.begin(), moving.end(), zero) != moving.end();
    const Frame Gold = G;
    if (zeroMoves) {
      G = G * X.inverse();
      if (std::abs(G.T[0]) > (1 << 26) || std::abs(G.T[1]) > (1 << 26) || std::abs(G.T[2]) > (1 << 26))
        unsupported("a piece moved more than 2^26 cells away");
    }
    /* the others stay where they are, unless the frame moves */
    for (unsigned int i : zeroMoves ? mine : moving)
      solveMaster(pcs.state[i], G);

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
        const bool inMoving = std::find(moving.begin(), moving.end(), mine[j]) != moving.end();
        if (inMoving != zeroMoves)
          r.pieces.push_back(j);
      }
      r.inverse = zeroMoves;
      rot = r;
    }
    snapshot(rot ? &*rot : nullptr);
  }

  /* the separation into the exit and the rest */
  const Exit & ex = s.exit;
  if (ex.pieces.size() >= np)
    throw FormatError("an exit of every piece that is there");   // the reader refuses it
  const IVec3 dm = G.vec(ex.dn);
  IVec3 dnat = dm;
  if (!grid->bricks()) {
    /* from the first piece (by number) that has cells */
    std::optional<Cell> cell;
    unsigned int number = 0;
    for (const auto & id : ex.pieces) {
      const unsigned int i = pcs.places.find(id);
      if (cell && pcs.global[i] > number)
        continue;
      if (const auto c = poses->firstCell(poses->through(G, pcs.state[i].pose))) {
        cell = c;
        number = pcs.global[i];
      }
    }
    if (!cell)
      throw FormatError("a separation of empty pieces");
    Cell moved = *cell;
    for (int a = 0; a < 3; a++)
      moved.n[a] += dm[a];
    const N3 a0 = grid->native(*cell), a1 = grid->native(moved);
    dnat = {a1[0] - a0[0], a1[1] - a0[1], a1[2] - a0[2]};
  }
  // 20000 times the direction below: what the old format can hold
  if (std::abs(dnat[0]) > 10000 || std::abs(dnat[1]) > 10000 || std::abs(dnat[2]) > 10000)
    unsupported("an exit direction longer than 10000 cells");
  snapshot(nullptr);
  for (unsigned int j = 0; j < np; j++)
    if (removed[mine[j]]) {
      const PieceState & ps = pcs.state[mine[j]];
      states.back().set(j, ps.pos[0] + 20000 * dnat[0], ps.pos[1] + 20000 * dnat[1], ps.pos[2] + 20000 * dnat[2]);
    }

  return states;
}

std::unique_ptr<solution_c> FromV3::convertSolution(const Problem & p, size_t problem, const Solution & sol)
{
  auto seq = [](const std::optional<std::uint64_t> & v) -> unsigned int {
    if (!v) return 0;
    if (*v > 0xFFFFFFFFull) unsupported("sequence numbers of 2^32 or more");
    return static_cast<unsigned int>(*v);
  };

  auto assm = assembly(p, problem, sol.assembly);
  std::unique_ptr<solution_c> s;
  if (sol.disassembly && !sol.disassembly->separations.empty()) {
    pcs.anyTurn = hasTurn(sol.disassembly->separations);
    std::vector<unsigned int> placed(sol.assembly.places.size());
    std::iota(placed.begin(), placed.end(), 0);
    auto sep = moveList(sol.disassembly->separations, std::move(placed), Frame(), 0);
    s = std::make_unique<solution_c>(std::move(assm), seq(sol.assemblySeq), std::move(sep), seq(sol.solutionSeq));
  } else if (sol.summary && !sol.summary->exits.empty()) {
    std::vector<unsigned int> v, rot;
    summaryValues(sol.summary->exits, 0, v, rot);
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
  if (sol.difficulty) {
    solutionDifficulty_t d{sol.difficulty->apart, sol.difficulty->turns, {}};
    for (const DifficultyStage & k : sol.difficulty->stages)
      d.stages.push_back({k.moves, k.expected, k.choices, k.positions, k.complete});
    s->setDifficulty(std::move(d));
  }
  return s;
}

void FromV3::problem(const Problem & p, size_t idx, std::vector<std::unique_ptr<solution_c>> * preloadedSolutions)
{
  problem_c & pr = *puz->getProblem(puz->addProblem());
  if (p.name)
    pr.setName(*p.name);
  if (p.physicalModel) {
    if (!grid->bricks())
      unsupported("a physical model off the cube grid");
    const rotationGeometry::model_t m = {p.physicalModel->play, p.physicalModel->bevel};
    if (!problem_c::validRotationModel(m))
      unsupported("a physical model outside the range this version supports (0.001 <= play < 1, 0 <= bevel < 0.5)");
    pr.adoptRotationModel(m);
  }
  pr.setRotations(p.rotations);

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

  if (p.assembled)
    pr.setResultId(shapeIdx.at(*p.assembled));
  if (p.maxHoles) {
    if (*p.maxHoles >= 0xFFFFFFFFull)
      unsupported("a hole limit of 2^32 or more");
    pr.setMaxHoles(static_cast<unsigned int>(*p.maxHoles));
  }
  {
    std::set<uint32_t> cc;
    for (const auto & r : p.colorRules)
      cc.insert((colorIdx.at(r.pieceColor) - 1) << 16 | (colorIdx.at(r.assembledColor) - 1));
    pr.setColorConstraints(std::move(cc));
  }

  if (preloadedSolutions) {
    for (auto & s : *preloadedSolutions)
      BridgeAccess::addSolution(pr, std::move(s));
  }
  for (const auto & sol : p.solutions)
    BridgeAccess::addSolution(pr, convertSolution(p, idx, sol));

  if (p.resume) {
    for (const auto & it : p.resume->pending)
      BridgeAccess::addStash(pr, assembly(p, idx, it.assembly));
    if (p.resume->state)
      BridgeAccess::setResume(pr, p.resume->engine, *p.resume->state);
  }

  if (p.solveStatus) {
    const SolveStatus & st = *p.solveStatus;
    auto clampUl = [](std::uint64_t v) {
      return v > std::numeric_limits<unsigned long>::max() ? std::numeric_limits<unsigned long>::max()
                                                           : static_cast<unsigned long>(v);
    };
    // a quarter: half of 64-bit ULONG_MAX, as a double, is 2^63, beyond llround
    const double t = std::min(st.elapsedSeconds, (double)std::numeric_limits<unsigned long>::max() / 4);
    /* the search's mode; else a search without turns is "off" */
    std::optional<std::string> mode;
    if (p.solverSettings && p.solverSettings->rotationMode)
      mode = p.solverSettings->rotationMode;
    else if (st.rotations && !*st.rotations)
      mode = "off";
    BridgeAccess::setSolveRecord(pr,
                                 st.state == SolveState::Solving ? SS_SOLVING
                                 : st.state == SolveState::Solved ? SS_SOLVED
                                                                  : SS_UNKNOWN,
                                 clampUl(st.assemblies), clampUl(st.solutions),
                                 static_cast<unsigned long>(std::llround(t)), mode);
    if (p.solverSettings && p.solverSettings->search) {
      const SolverSettings::Search & r = *p.solverSettings->search;
      searchSettings_t s;
      s.disassemble = r.disassemble;
      s.keepDisassemblies = r.keepDisassemblies;
      s.countOnly = r.countOnly;
      s.thoroughRotationCheck = r.thoroughRotationCheck;
      for (size_t i = 0; i < std::size(searchSortNames); i++)
        if (r.sort == searchSortNames[i])
          s.sort = static_cast<searchSort_e>(i);
      s.limit = std::min<std::uint32_t>(r.limit, searchSettings_t::maxCount);
      s.keepEvery = std::min<std::uint32_t>(r.keepEvery, searchSettings_t::maxCount);
      pr.noteSearchSettings(s);
    }
  }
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
  return ToV3(puzzle).run(true);
}

void writeV3(const puzzle_c & puzzle, std::ostream & out, Envelope envelope)
{
  ToV3 conv(puzzle);
  const Document doc = conv.run(/*includeSolutions=*/false);
  auto solutionCount = [&](size_t pi) -> size_t {
    return puzzle.getProblem(static_cast<unsigned int>(pi))->getNumberOfSavedSolutions();
  };
  auto emitSolutions = [&](size_t pi, const std::function<void(const Solution &)> & emit) {
    const problem_c & pr = *puzzle.getProblem(static_cast<unsigned int>(pi));
    const std::vector<PieceInfo> infos = pieceInfos(pr);
    for (unsigned int i = 0; i < pr.getNumberOfSavedSolutions(); i++)
      emit(conv.convertSolution(*pr.getSavedSolution(i), infos));
  };
  writeStreaming(doc, out, solutionCount, emitSolutions, envelope);
}

std::unique_ptr<puzzle_c> fromV3(const Document & doc)
{
  FromV3 conv;
  conv.initBase(doc);
  return conv.finish(doc, nullptr);
}

std::unique_ptr<puzzle_c> loadStreaming(std::string_view initial, std::istream & in, size_t targetChunk)
{
  FromV3 conv;
  bool baseInit = false;
  std::map<size_t, std::vector<std::unique_ptr<solution_c>>> streamed;
  Document doc = readStreaming(
      initial, in, targetChunk,
      [&](const Document & hdr, size_t pidx, Solution && sol) {
        if (!baseInit) {
          conv.initBase(hdr);
          baseInit = true;
        }
        streamed[pidx].push_back(conv.convertSolution(hdr.problems[pidx], pidx, sol));
      });
  if (!baseInit)
    conv.initBase(doc);
  return conv.finish(doc, &streamed);
}

bool needsV3(const puzzle_c & puzzle)
{
  /* rotation settings mean something, and are written, on this grid only */
  const bool bricks = puzzle.getGridType()->getType() == gridType_c::GT_BRICKS;
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++) {
    const problem_c & pr = *puzzle.getProblem(i);
    /* v2 holds a paused search, but not the settings to go on with */
    if (pr.getSolveState() == SS_SOLVING)
      return true;
    if (bricks && (pr.getRotations() || pr.getRotationModel() || BridgeAccess::searchedWithTurns(pr)))
      return true;
    for (unsigned int s = 0; s < pr.getNumberOfSavedSolutions(); s++) {
      const solution_c * sol = pr.getSavedSolution(s);
      if (sol->getPlay() || sol->getDifficulty() || hasRotationData(sol->getDisassembly()))
        return true;
      if (const auto * info = dynamic_cast<const separationInfo_c *>(sol->getDisassemblyInfo()))
        if (info->hasTurns())
          return true;
    }
  }
  return false;
}

} // namespace v3
