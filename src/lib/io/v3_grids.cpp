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
#include "v3_grids.h"

#include "xmpuzzle_v3.h"

#include <cmath>
#include <map>
#include <mutex>
#include <numbers>
#include <stdexcept>

namespace v3::grids {

namespace {

/* BurrTools NG's grid descriptions (data/scripts/grid_*.lua at fdae7951, as
 * frozen in the NG merge's griddescriptions.cpp): translationalSymmetry and
 * physicalTranslations row-major, their columns are the lattice vectors;
 * basePositions in the order of the cell kinds k. */
struct Description {
  GridId id;
  int L[9];
  double P[9];
  std::vector<IVec3> base;
  /** the vertices of each kind's physical shape at n = 0 (NG's
   *  physicalShapes; for prisms the bottom polygon, the prisms run from
   *  z = -0.5 to 0.5), and from them the vertex mean of each kind */
  std::vector<std::vector<DVec3>> vertices;
  /** physical shift applied after horizontal flips (`f*`), nonzero for p4g
   *  Cairo prisms whose 2-fold/mirror axes do not pass through the origin */
  DVec3 flipShift = {0, 0, 0};
};

const double EQT = std::sqrt(0.75);
const double CAIRO_OFS = 4.0 / 3.0 - std::sqrt(7.0) / 3.0;

const std::vector<Description> & descriptions(void)
{
  static const std::vector<Description> d = {
    {GridId::Bricks, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {{0, 0, 0}},
     {{{-0.5, -0.5, 0}, {-0.5, 0.5, 0}, {0.5, 0.5, 0}, {0.5, -0.5, 0}}}},
    {GridId::TriangularPrism, {2, 1, 1, -1, 1, 1, -1, -2, 1}, {1, 0.5, 0, 0, EQT, 0, 0, 0, 1},
     {{1, 0, -1}, {2, 0, -2}},
     {{{0, 0, 0}, {0.5, EQT, 0}, {1, 0, 0}}, {{1, 0, 0}, {0.5, EQT, 0}, {1.5, EQT, 0}}}},
    {GridId::HexagonalPrism, {1, 1, 1, -1, 0, 1, 0, -1, 1}, {2 * EQT, EQT, 0, 0, 1.5, 0, 0, 0, 1},
     {{0, 0, 0}},
     {{{EQT, 0.5, 0}, {EQT, -0.5, 0}, {0, -1, 0}, {-EQT, -0.5, 0}, {-EQT, 0.5, 0}, {0, 1, 0}}}},
    {GridId::CairoPrism, {2, -2, 0, 2, 2, 0, 0, 0, 1}, {2, -2, 0, 2, 2, 0, 0, 0, 1},
     {{0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}},
     {{{0, 0, 0}, {1, -CAIRO_OFS, 0}, {1, -2 + CAIRO_OFS, 0}, {0, -2, 0}, {-CAIRO_OFS, -1, 0}},
      {{0, 0, 0}, {CAIRO_OFS, 1, 0}, {2 - CAIRO_OFS, 1, 0}, {2, 0, 0}, {1, -CAIRO_OFS, 0}},
      {{0, 0, 0}, {-CAIRO_OFS, -1, 0}, {-2 + CAIRO_OFS, -1, 0}, {-2, 0, 0}, {-1, CAIRO_OFS, 0}},
      {{0, 0, 0}, {-1, CAIRO_OFS, 0}, {-1, 2 - CAIRO_OFS, 0}, {0, 2, 0}, {CAIRO_OFS, 1, 0}}},
     {2, 0, 0}},
    {GridId::RhombicTetrahedra, {6, 0, 3, 0, 6, 3, 0, 0, 3}, {2, 0, 1, 0, 2, 1, 0, 0, 1},
     {{1, 2, 0}, {1, 3, 0}, {2, 1, 0}, {2, 4, 0}, {3, 1, 0}, {3, 4, 0}, {4, 2, 0}, {4, 3, 0},
      {1, 0, 2}, {2, 0, 1}, {3, 0, 1}, {4, 0, 2}, {1, 5, 2}, {2, 5, 1}, {3, 5, 1}, {4, 5, 2},
      {0, 1, 2}, {0, 2, 1}, {0, 3, 1}, {0, 4, 2}, {5, 1, 2}, {5, 2, 1}, {5, 3, 1}, {5, 4, 2}},
     {{{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 1, 1}}, {{0, 1, 0}, {0, 2, 0}, {1, 1, 0}, {1, 1, 1}},
      {{1, 0, 0}, {0, 0, 0}, {1, 1, 0}, {1, 1, 1}}, {{0, 2, 0}, {1, 2, 0}, {1, 1, 0}, {1, 1, 1}},
      {{2, 0, 0}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}}, {{1, 2, 0}, {2, 2, 0}, {1, 1, 0}, {1, 1, 1}},
      {{2, 1, 0}, {2, 0, 0}, {1, 1, 0}, {1, 1, 1}}, {{2, 2, 0}, {2, 1, 0}, {1, 1, 0}, {1, 1, 1}},
      {{0, 0, 1}, {0, 0, 0}, {1, 0, 1}, {1, 1, 1}}, {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {1, 1, 1}},
      {{1, 0, 0}, {2, 0, 0}, {1, 0, 1}, {1, 1, 1}}, {{2, 0, 0}, {2, 0, 1}, {1, 0, 1}, {1, 1, 1}},
      {{0, 2, 0}, {0, 2, 1}, {1, 2, 1}, {1, 1, 1}}, {{1, 2, 0}, {0, 2, 0}, {1, 2, 1}, {1, 1, 1}},
      {{2, 2, 0}, {1, 2, 0}, {1, 2, 1}, {1, 1, 1}}, {{2, 2, 1}, {2, 2, 0}, {1, 2, 1}, {1, 1, 1}},
      {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {1, 1, 1}}, {{0, 1, 0}, {0, 0, 0}, {0, 1, 1}, {1, 1, 1}},
      {{0, 2, 0}, {0, 1, 0}, {0, 1, 1}, {1, 1, 1}}, {{0, 2, 1}, {0, 2, 0}, {0, 1, 1}, {1, 1, 1}},
      {{2, 0, 1}, {2, 0, 0}, {2, 1, 1}, {1, 1, 1}}, {{2, 0, 0}, {2, 1, 0}, {2, 1, 1}, {1, 1, 1}},
      {{2, 1, 0}, {2, 2, 0}, {2, 1, 1}, {1, 1, 1}}, {{2, 2, 0}, {2, 2, 1}, {2, 1, 1}, {1, 1, 1}}}},
    {GridId::OctahedralTetrahedra, {3, 3, 3, -3, 3, 0, 0, 0, 3}, {1, 1, 1, -1, 1, 0, 0, 0, 1},
     {{0, 2, 0}, {2, 0, 0}, {1, 1, 1}, {0, 0, 2}, {2, 2, 2}, {3, 2, 2}, {5, 0, 2}, {4, 1, 1}, {3, 0, 0}, {5, 2, 0}},
     {{{0, 1, 0}, {1, 1, 0}, {0, 0, 0}, {0, 1, 1}}, {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {1, 1, 0}},
      {{0, 0, 0}, {1, 1, 0}, {1, 0, 1}, {0, 1, 1}}, {{0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {0, 0, 0}},
      {{1, 1, 1}, {0, 1, 1}, {1, 0, 1}, {1, 1, 0}}, {{1, 1, 1}, {1, 0, 1}, {2, 1, 1}, {1, 1, 0}},
      {{2, 0, 1}, {1, 0, 1}, {2, 0, 0}, {2, 1, 1}}, {{2, 1, 1}, {1, 0, 1}, {2, 0, 0}, {1, 1, 0}},
      {{1, 0, 0}, {2, 0, 0}, {1, 0, 1}, {1, 1, 0}}, {{2, 1, 0}, {2, 1, 1}, {2, 0, 0}, {1, 1, 0}}}},
  };
  return d;
}

/* the vertex mean of kind k's shape at n = 0 */
DVec3 centroid(const Description & d, unsigned int k)
{
  DVec3 c = {0, 0, 0};
  for (const auto & v : d.vertices[k])
    for (int i = 0; i < 3; i++)
      c[i] += v[i];
  for (int i = 0; i < 3; i++)
    c[i] /= d.vertices[k].size();
  return c;
}

const Description & description(GridId g)
{
  for (const auto & d : descriptions())
    if (d.id == g)
      return d;
  throw FormatError(std::string("the ") + gridName(g) + " grid has no lattice description");
}

/* the inverse of L as adjugate / determinant */
struct Inverse {
  long long adj[9];
  long long det;
};

Inverse inverse(const int * m)
{
  Inverse r;
  r.adj[0] = (long long)m[4] * m[8] - (long long)m[5] * m[7];
  r.adj[1] = (long long)m[2] * m[7] - (long long)m[1] * m[8];
  r.adj[2] = (long long)m[1] * m[5] - (long long)m[2] * m[4];
  r.adj[3] = (long long)m[5] * m[6] - (long long)m[3] * m[8];
  r.adj[4] = (long long)m[0] * m[8] - (long long)m[2] * m[6];
  r.adj[5] = (long long)m[2] * m[3] - (long long)m[0] * m[5];
  r.adj[6] = (long long)m[3] * m[7] - (long long)m[4] * m[6];
  r.adj[7] = (long long)m[1] * m[6] - (long long)m[0] * m[7];
  r.adj[8] = (long long)m[0] * m[4] - (long long)m[1] * m[3];
  r.det = (long long)m[0] * r.adj[0] + (long long)m[1] * r.adj[3] + (long long)m[2] * r.adj[6];
  return r;
}

void mul3(const double * a, const double * b, double * r)
{
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) {
      r[3 * i + j] = 0;
      for (int k = 0; k < 3; k++)
        r[3 * i + j] += a[3 * i + k] * b[3 * k + j];
    }
}

bool inv3(const double * m, double * r)
{
  double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
  if (std::abs(det) < 1e-12)
    return false;
  r[0] = (m[4] * m[8] - m[5] * m[7]) / det;
  r[1] = (m[2] * m[7] - m[1] * m[8]) / det;
  r[2] = (m[1] * m[5] - m[2] * m[4]) / det;
  r[3] = (m[5] * m[6] - m[3] * m[8]) / det;
  r[4] = (m[0] * m[8] - m[2] * m[6]) / det;
  r[5] = (m[2] * m[3] - m[0] * m[5]) / det;
  r[6] = (m[3] * m[7] - m[4] * m[6]) / det;
  r[7] = (m[1] * m[6] - m[0] * m[7]) / det;
  r[8] = (m[0] * m[4] - m[1] * m[3]) / det;
  return true;
}

std::array<double, 9> axisAngle(double ax, double ay, double az, double degrees)
{
  const double l = std::sqrt(ax * ax + ay * ay + az * az);
  ax /= l; ay /= l; az /= l;
  const double t = degrees * std::numbers::pi / 180;
  /* exact values for the angles the tables use */
  auto snap = [](double v) {
    for (double e : {0.0, 0.5, -0.5, 1.0, -1.0})
      if (std::abs(v - e) < 1e-12)
        return e;
    return v;
  };
  const double c = snap(std::cos(t)), s = snap(std::sin(t)), C = 1 - c;
  return {
    c + ax * ax * C,      ax * ay * C - az * s, ax * az * C + ay * s,
    ay * ax * C + az * s, c + ay * ay * C,      ay * az * C - ax * s,
    az * ax * C - ay * s, az * ay * C + ax * s, c + az * az * C,
  };
}

/* the physical rotation of a turn name */
std::array<double, 9> rotationOfName(std::string_view n)
{
  if (n == "id")
    return {1, 0, 0, 0, 1, 0, 0, 0, 1};
  /* about a coordinate axis: x90 ... z300 */
  if (n.size() >= 2 && (n[0] == 'x' || n[0] == 'y' || n[0] == 'z') && n[1] >= '0' && n[1] <= '9') {
    const double deg = std::stod(std::string(n.substr(1)));
    return axisAngle(n[0] == 'x', n[0] == 'y', n[0] == 'z', deg);
  }
  /* horizontal flips of the prisms: f0 ... f150 */
  if (n[0] == 'f') {
    const double a = std::stod(std::string(n.substr(1))) * std::numbers::pi / 180;
    return axisAngle(std::cos(a), std::sin(a), 0, 180);
  }
  /* diagonal axes: xy180, x-y180, xyz120, -xyz240, ... */
  double v[3] = {0, 0, 0};
  int sign = 1;
  size_t i = 0;
  for (; i < n.size(); i++) {
    char c = n[i];
    if (c == '-') sign = -1;
    else if (c == 'x' || c == 'y' || c == 'z') { v[c - 'x'] = sign; sign = 1; }
    else break;
  }
  const double deg = std::stod(std::string(n.substr(i)));
  return axisAngle(v[0], v[1], v[2], deg);
}

/* the cell whose shape's vertex mean is the physical point p, none if no
 * cell's is */
std::optional<Cell> cellWithCentroid(const Description & d, const double * Pinv, const DVec3 & p)
{
  for (unsigned int k = 0; k < d.vertices.size(); k++) {
    const DVec3 m = centroid(d, k);
    double diff[3] = {p[0] - m[0], p[1] - m[1], p[2] - m[2]};
    Cell c;
    c.k = k;
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
      const double v = Pinv[3 * i] * diff[0] + Pinv[3 * i + 1] * diff[1] + Pinv[3 * i + 2] * diff[2];
      const double r = std::round(v);
      if (std::abs(v - r) > 1e-6 || std::abs(r) > 1e9)
        ok = false;
      else
        c.n[i] = static_cast<int>(r);
    }
    if (ok)
      return c;
  }
  return std::nullopt;
}

/* per turn, per kind: where the turn takes the cell (0, k); T_g is affine
 * in n, so with the turn's integer matrix on n this gives every cell */
struct TurnTables {
  std::vector<std::array<int, 9>> nMatrix;    ///< P^-1 R P, integer
  std::vector<std::vector<Cell>> base;        ///< T_g(0, k)
};

const TurnTables & turnTables(GridId g)
{
  static std::mutex mtx;
  static std::map<GridId, TurnTables> cache;
  std::lock_guard<std::mutex> lock(mtx);
  auto it = cache.find(g);
  if (it != cache.end())
    return it->second;

  const Description & d = description(g);
  double Pinv[9];
  if (!inv3(d.P, Pinv))
    throw FormatError("singular grid description");

  TurnTables t;
  for (const char * name : turnNames(turnGroup(g))) {
    std::array<double, 9> R = rotationOfName(name);
    double tmp[9], M[9];
    mul3(Pinv, R.data(), tmp);
    mul3(tmp, d.P, M);
    std::array<int, 9> Mi;
    for (int i = 0; i < 9; i++) {
      Mi[i] = static_cast<int>(std::lround(M[i]));
      if (std::abs(M[i] - Mi[i]) > 1e-6)
        throw FormatError(std::string("the turn ") + name + " is not a symmetry of the " + gridName(g) + " lattice");
    }
    t.nMatrix.push_back(Mi);
    std::vector<Cell> b;
    const DVec3 shift = (name[0] == 'f') ? d.flipShift : DVec3{0, 0, 0};
    for (unsigned int k = 0; k < d.vertices.size(); k++) {
      const DVec3 m = centroid(d, k);
      DVec3 p;
      for (int i = 0; i < 3; i++)
        p[i] = R[3 * i] * m[0] + R[3 * i + 1] * m[1] + R[3 * i + 2] * m[2] + shift[i];
      auto c = cellWithCentroid(d, Pinv, p);
      if (!c)
        throw FormatError(std::string("the turn ") + name + " does not map the " + gridName(g) + " cells onto cells");
      b.push_back(*c);
    }
    t.base.push_back(std::move(b));
  }
  return cache.emplace(g, std::move(t)).first->second;
}

} // namespace

const Lattice & lattice(GridId g)
{
  static std::mutex mtx;
  static std::map<GridId, Lattice> cache;
  std::lock_guard<std::mutex> lock(mtx);
  auto it = cache.find(g);
  if (it != cache.end())
    return it->second;
  const Description & d = description(g);
  Lattice l;
  for (int c = 0; c < 3; c++)
    for (int r = 0; r < 3; r++) {
      l.L[c][r] = d.L[3 * r + c];
      l.P[c][r] = d.P[3 * r + c];
    }
  l.base = d.base;
  return cache.emplace(g, std::move(l)).first->second;
}

IVec3 embedded(GridId g, const Cell & c)
{
  const Description & d = description(g);
  if (c.k >= d.base.size())
    throw FormatError("cell kind out of range");
  IVec3 e;
  for (int r = 0; r < 3; r++) {
    long long v = d.base[c.k][r];
    for (int k = 0; k < 3; k++)
      v += (long long)d.L[3 * r + k] * c.n[k];
    e[r] = static_cast<int>(v);
  }
  return e;
}

std::optional<Cell> cellAt(GridId g, const IVec3 & e)
{
  const Description & d = description(g);
  static thread_local std::map<GridId, Inverse> invs;
  auto it = invs.find(g);
  if (it == invs.end())
    it = invs.emplace(g, inverse(d.L)).first;
  const Inverse & inv = it->second;

  for (unsigned int k = 0; k < d.base.size(); k++) {
    long long diff[3];
    for (int i = 0; i < 3; i++)
      diff[i] = (long long)e[i] - d.base[k][i];
    Cell c;
    c.k = k;
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
      long long num = inv.adj[3 * i] * diff[0] + inv.adj[3 * i + 1] * diff[1] + inv.adj[3 * i + 2] * diff[2];
      if (num % inv.det != 0)
        ok = false;
      else
        c.n[i] = static_cast<int>(num / inv.det);
    }
    if (ok)
      return c;
  }
  return std::nullopt;
}

std::array<double, 9> physicalRotation(GridId g, unsigned int turn)
{
  auto names = turnNames(turnGroup(g));
  if (turn >= names.size())
    throw FormatError("turn out of range");
  return rotationOfName(names[turn]);
}

const std::array<int, 9> & latticeRotation(GridId g, unsigned int turn)
{
  const TurnTables & t = turnTables(g);
  if (turn >= t.nMatrix.size())
    throw FormatError("turn out of range");
  return t.nMatrix[turn];
}

Cell turnCell(GridId g, unsigned int turn, const Cell & c)
{
  const TurnTables & t = turnTables(g);
  if (turn >= t.nMatrix.size() || c.k >= t.base[turn].size())
    throw FormatError("turn or cell kind out of range");
  const auto & M = t.nMatrix[turn];
  Cell r = t.base[turn][c.k];
  for (int i = 0; i < 3; i++)
    r.n[i] += M[3 * i] * c.n[0] + M[3 * i + 1] * c.n[1] + M[3 * i + 2] * c.n[2];
  return r;
}

std::optional<unsigned int> turnIndex(GridId g, std::string_view rot)
{
  auto names = turnNames(turnGroup(g));
  for (unsigned int i = 0; i < names.size(); i++)
    if (rot == names[i])
      return i;
  return std::nullopt;
}

/* the octahedral-tetrahedral grid's lattice vectors (1,-1,0) (1,1,0) (1,0,1) */
IVec3 sphereCentre(const IVec3 & n)
{
  return {n[0] + n[1] + n[2], n[1] - n[0], n[2]};
}

std::optional<IVec3> sphereCell(const IVec3 & c)
{
  const long long a = (long long)c[0] - c[2];
  if ((a + c[1]) % 2 != 0)
    return std::nullopt;
  return IVec3{static_cast<int>((a - c[1]) / 2), static_cast<int>((a + c[1]) / 2), c[2]};
}

std::array<long long, 9> quaternionMatrixScaled(const IntQuat & q, long long * norm2)
{
  for (long long c : q)
    if (c > (1LL << 30) || c < -(1LL << 30))
      throw FormatError("a quaternion with a component above 2^30");
  const long long w = q[0], x = q[1], y = q[2], z = q[3];
  *norm2 = w * w + x * x + y * y + z * z;
  return {
    w * w + x * x - y * y - z * z, 2 * (x * y - w * z),           2 * (x * z + w * y),
    2 * (x * y + w * z),           w * w - x * x + y * y - z * z, 2 * (y * z - w * x),
    2 * (x * z - w * y),           2 * (y * z + w * x),           w * w - x * x - y * y + z * z,
  };
}

} // namespace v3::grids
