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
#include "voxel_cylinder.h"

#include "bt_assert.h"
#include "cylindergrid.h"
#include "cylindermesh.h"
#include "gridtype.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

voxel_cylinder_c::voxel_cylinder_c(unsigned int /*x*/, unsigned int /*y*/, unsigned int z, const gridType_c * g, voxel_type init)
  : voxel_c(g->cylinder().sectors, g->cylinder().rings(), std::max(z, 1u), g, init) { }

const cylinderGrid_t & voxel_cylinder_c::grid(void) const { return gt->cylinder(); }

bool voxel_cylinder_c::transform(unsigned int nr) {

  // input validation, as in voxel_0_c::transform
  if (nr >= grid().transformations())
    bt_te("voxel_cylinder_c::transform: nr < getNumTransformationsMirror()");
  if (sx != grid().sectors || sy != grid().rings())
    bt_te("voxel_cylinder_c::transform: the space is not a full circle");

  if (nr == 0) return true;

  const bool reverse = grid().turnReversesLayers(nr);
  std::vector<voxel_type> s(voxels);

  for (unsigned int x = 0; x < sx; x++) {
    const unsigned int nx = grid().turnSector(nr, x);
    for (unsigned int z = 0; z < sz; z++) {
      const unsigned int nz = reverse ? sz - 1 - z : z;
      for (unsigned int y = 0; y < sy; y++)
        s[nx + sx * (y + sy * nz)] = space[x + sx * (y + sy * z)];
    }
  }

  space = std::move(s);
  if (reverse) hz = (int)sz - 1 - hz;

  recalcBoundingBox();
  symmetries = symmetryInvalid();
  return true;
}

void voxel_cylinder_c::transformPoint(int * /*x*/, int * /*y*/, int * z, unsigned int trans) const {
  if (trans >= grid().transformations())
    bt_te("voxel_cylinder_c::transformPoint: trans < getNumTransformationsMirror()");
  // the points are on the axis
  if (grid().turnReversesLayers(trans)) *z = -*z;
}

void voxel_cylinder_c::getTransformMatrix(unsigned int trans, double m[9]) const {
  if (trans >= grid().transformations())
    bt_te("voxel_cylinder_c::getTransformMatrix: trans < getNumTransformationsMirror()");
  grid().physicalMatrix(trans, m);
}

bool voxel_cylinder_c::getNeighbor(unsigned int idx, unsigned int typ, int x, int y, int z, int * xn, int *yn, int *zn) const {

  // faces, edges, corners: the neighbours that differ in typ+1 coordinates
  if (typ > 2) return false;

  for (int dz = -1; dz <= 1; dz++)
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++)
        if ((unsigned int)((dx != 0) + (dy != 0) + (dz != 0)) == typ + 1 && idx-- == 0) {
          *xn = grid().wrap(x + dx);
          // at the axis a cell has no inside to border on: it is its own neighbour there
          *yn = y == 0 && dy < 0 && grid().radii[0] == 0 ? 0 : y + dy;
          *zn = z + dz;
          return true;
        }

  return false;
}

void voxel_cylinder_c::resizeInclude(int & px, int & py, int & pz) {

  if (py < 0 || py >= (int)sy)
    bt_te("voxel_cylinder_c::resizeInclude: no such ring");
  px = grid().wrap(px);

  const int shift = std::max(0, -pz);
  resize(sx, sy, std::max((int)sz + shift, pz + shift + 1), 0);
  if (shift)
    translate(0, 0, shift, 0);
  pz += shift;
}

void voxel_cylinder_c::minimizePiece(void) {

  // an empty space has its bounding box inside out
  if (bz1 > bz2 || countState(VX_EMPTY) == voxels) return;

  const unsigned int layers = bz2 - bz1 + 1;
  if (bz1) translate(0, 0, -(int)bz1, 0);
  resize(sx, sy, layers, 0);
}

bool voxel_cylinder_c::validCoordinate(int x, int y, int /*z*/) const {
  return x >= 0 && x < (int)grid().sectors && y >= 0 && y < (int)grid().rings();
}

bool voxel_cylinder_c::identicalInBB(const voxel_c * op, bool includeColors) const {
  // the same sectors and rings: only along the axis can a shape be shifted
  return bx1 == op->boundX1() && by1 == op->boundY1() && voxel_c::identicalInBB(op, includeColors);
}

bool voxel_cylinder_c::onGrid(int x, int y, int /*z*/) const {
  return x == 0 && y == 0;
}

void voxel_cylinder_c::calculateSize(float * x, float * y, float * z) const {
  *x = *y = 2 * (float)grid().radii.back();
  *z = (float)sz;
}

Polyhedron * voxel_cylinder_c::getMeshInternal(double /*bevel*/, double offset, bool /*fast*/) const {
  constexpr unsigned int segments = 72;
  std::string why;
  if (Polyhedron * p = cylinderPolyhedron(*this, offset, segments, why)) return p;
  return cylinderPolyhedron(*this, 0, segments, why);    // rings or sectors too thin for the offset
}

Polyhedron * voxel_cylinder_c::getSTLMesh(void) const {
  return getMeshInternal(0, 0.02, false);
}

void voxel_cylinder_c::getConnectionFace(int x, int y, int z, int n, double /*bevel*/, double /*offset*/, std::vector<float> & faceCorners) const {

  const double centre = grid().radii.back();
  // the corners as (sector, radius, height) steps from the cell, the faces as getNeighbor counts them
  static constexpr int corners[6][4][3] = {
    { {0,0,0}, {1,0,0}, {1,1,0}, {0,1,0} },
    { {0,0,0}, {0,0,1}, {1,0,1}, {1,0,0} },
    { {0,0,0}, {0,1,0}, {0,1,1}, {0,0,1} },
    { {1,0,0}, {1,0,1}, {1,1,1}, {1,1,0} },
    { {0,1,0}, {1,1,0}, {1,1,1}, {0,1,1} },
    { {0,0,1}, {0,1,1}, {1,1,1}, {1,0,1} },
  };
  if (n < 0 || n > 5 || y < 0 || y >= (int)grid().rings()) return;
  const bool axis = grid().radii[y] == 0;
  if (axis && n == 1) return;
  for (int i = 0; i < 4; i++) {
    const int * c = corners[n][i];
    if (axis && (n == 0 || n == 5) && c[0] == 1 && c[1] == 0) continue;     // a triangle
    const double w = 2 * std::numbers::pi / grid().sectors * (x + c[0]), r = grid().radii[y + c[1]];
    faceCorners.push_back((float)(centre + r * std::cos(w)));
    faceCorners.push_back((float)(centre + r * std::sin(w)));
    faceCorners.push_back((float)(z + c[2]));
  }
}
