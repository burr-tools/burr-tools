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
#include "cylindermesh.h"

#include "cylindergrid.h"
#include "gridtype.h"
#include "voxel.h"

#include "../halfedge/polyhedron.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <vector>

namespace {

/* A division of one direction of the grid: every cell has a middle part, in
 * one or more pieces, and with an offset a strip along each of its borders */
struct part_s {
  int cell;
  int side;      // -1, 1: the strip at the lower or upper border, 0: the middle
};

std::vector<part_s> divide(unsigned int cells, unsigned int middle, bool strips) {
  std::vector<part_s> r;
  for (unsigned int c = 0; c < cells; c++) {
    if (strips) r.push_back({ (int)c, -1 });
    for (unsigned int i = 0; i < middle; i++) r.push_back({ (int)c, 0 });
    if (strips) r.push_back({ (int)c, 1 });
  }
  return r;
}

} // namespace

/* With an offset a strip is filled only if all the cells that meet there are:
 * the two cells of a border, the four of an edge, the eight of a corner. What
 * is left is the shape with its faces moved in, and no two bodies touch. */
Polyhedron * cylinderPolyhedron(const voxel_c & v, double offset, unsigned int segments, std::string & err) {

  const cylinderGrid_t & g = v.getGridType()->cylinder();
  const int N = (int)g.sectors, rings = (int)g.rings(), layers = (int)v.getZ();
  const bool strips = offset > 1e-5;
  const bool axis = g.radii[0] == 0;
  const double half = std::numbers::pi / N;
  if (!strips) offset = 0;

  const unsigned int perSector = std::max(1u, (segments + g.sectors - 1) / g.sectors);
  const std::vector<part_s> pr = divide(rings, 1, strips), pa = divide(N, perSector, strips), pz = divide(layers, 1, strips);
  const unsigned int middle0 = strips ? 1 : 0;     // a sector's first part of the middle
  const unsigned int partsPerSector = (unsigned int)pa.size() / g.sectors;

  // the radii and heights between the parts
  std::vector<double> radius, height;
  for (int r = 0; r < rings; r++) {
    radius.push_back(g.radii[r]);
    if (strips) {
      /* the sectors meet at the axis, where the sides moved in would cross:
       * the tips are cut off, unless the circle is full */
      radius.push_back(r == 0 && axis ? 2 * offset / std::sin(half) : g.radii[r] + offset);
      radius.push_back(g.radii[r+1] - offset);
    }
  }
  radius.push_back(g.radii.back());
  for (int z = 0; z < layers; z++) {
    height.push_back(z);
    if (strips) {
      height.push_back(z + offset);
      height.push_back(z + 1 - offset);
    }
  }
  height.push_back(layers);

  /* with a margin: an offset of half a ring's width leaves a strip of
   * rounding error, whose faces have no normal */
  const double margin = 1e-6 * g.radii.back();
  for (size_t i = 0; i + 1 < radius.size(); i++)
    if (!(radius[i] + margin < radius[i+1])) {
      err = "The offset is too large for the rings";
      return nullptr;
    }
  if (strips && offset > 0.49) {
    err = "The offset is too large for the layers";
    return nullptr;
  }
  for (double r : radius)
    if (r > 0 && offset > 0.95 * r * std::sin(half)) {
      err = "The offset is too large for the sectors";
      return nullptr;
    }

  // the angle between two parts at a radius; a side face moved in stays parallel to itself
  auto angle = [&](unsigned int i, double r) {
    const unsigned int sector = i / partsPerSector, part = i % partsPerSector;
    const double from = 2 * half * sector;
    if (strips && part == 0) return from;
    const double in = strips && r > 0 ? std::asin(offset / r) : 0;
    return from + in + (2 * half - 2 * in) * (part - middle0) / perSector;
  };

  auto cellFilled = [&](int s, int r, int z) {
    return r >= 0 && r < rings && z >= 0 && z < layers && !v.isEmpty(g.wrap(s), r, z);
  };
  const int nr = (int)pr.size(), na = (int)pa.size(), nz = (int)pz.size();
  std::vector<char> full((size_t)nr * na * nz);
  auto at = [&](int i, int j, int k) { return (size_t)i + (size_t)nr * ((size_t)j + (size_t)na * k); };
  for (int k = 0; k < nz; k++)
    for (int j = 0; j < na; j++)
      for (int i = 0; i < nr; i++) {
        const part_s & r = pr[i], & a = pa[j], & z = pz[k];
        bool f = true;
        for (int dz = 0; dz <= abs(z.side) && f; dz++) {
          const int cz = z.cell + dz * z.side;
          if (axis && r.cell == 0 && r.side == -1)
            for (int s = 0; s < N && f; s++) f = cellFilled(s, 0, cz);
          else
            for (int dr = 0; dr <= abs(r.side) && f; dr++)
              for (int da = 0; da <= abs(a.side) && f; da++)
                f = cellFilled(a.cell + da * a.side, r.cell + dr * r.side, cz);
        }
        full[at(i, j, k)] = f;
      }
  auto isFull = [&](int i, int j, int k) {
    return i >= 0 && i < nr && k >= 0 && k < nz && full[at(i, (j + na) % na, k)];
  };

  auto res = std::make_unique<Polyhedron>();
  const double centre = g.radii.back();
  std::map<size_t, int> vertices;
  auto vertex = [&](int i, int j, int k) {
    j = radius[i] == 0 ? 0 : j % na;       // the axis is one point
    const size_t key = (size_t)i + (size_t)(nr + 1) * ((size_t)j + (size_t)na * k);
    const auto [it, isNew] = vertices.emplace(key, (int)vertices.size());
    if (isNew) {
      const double w = angle(j, radius[i]);
      res->addVertex(Vector3Df((float)(centre + radius[i] * std::cos(w)), (float)(centre + radius[i] * std::sin(w)), (float)height[k]));
    }
    return it->second;
  };

  // the faces' numbers are those of voxel_cylinder_c::getNeighbor
  enum { BELOW, INSIDE, BEFORE, AFTER, OUTSIDE, ABOVE };
  for (int k = 0; k < nz; k++)
    for (int j = 0; j < na; j++)
      for (int i = 0; i < nr; i++) {
        if (!full[at(i, j, k)]) continue;
        const unsigned int x = pa[j].cell, y = pr[i].cell, z = pz[k].cell;

        auto face = [&](int n, int a, int b, int c, int d) {
          std::vector<int> corners;
          for (int p : { a, b, c, d })
            if (std::find(corners.begin(), corners.end(), p) == corners.end()) corners.push_back(p);
          if (corners.size() < 3) return;    // on the axis
          Face * f = res->addFace(corners);
          f->_flags = ((x + y + z) & 1) == 0 ? FF_COLOR_LIGHT : 0;
          if (v.isVariable(x, y, z)) f->_flags |= FF_VARIABLE_MARK;
          f->_fb_index = v.getIndex(x, y, z);
          f->_fb_face = n;
          f->_color = v.getColor(x, y, z);
        };

        if (!isFull(i, j, k-1)) face(BELOW, vertex(i,j,k), vertex(i,j+1,k), vertex(i+1,j+1,k), vertex(i+1,j,k));
        if (!isFull(i, j, k+1)) face(ABOVE, vertex(i,j,k+1), vertex(i+1,j,k+1), vertex(i+1,j+1,k+1), vertex(i,j+1,k+1));
        if (!isFull(i-1, j, k)) face(INSIDE, vertex(i,j,k), vertex(i,j,k+1), vertex(i,j+1,k+1), vertex(i,j+1,k));
        if (!isFull(i+1, j, k)) face(OUTSIDE, vertex(i+1,j,k), vertex(i+1,j+1,k), vertex(i+1,j+1,k+1), vertex(i+1,j,k+1));
        if (!isFull(i, j-1, k)) face(BEFORE, vertex(i,j,k), vertex(i+1,j,k), vertex(i+1,j,k+1), vertex(i,j,k+1));
        if (!isFull(i, j+1, k)) face(AFTER, vertex(i,j+1,k), vertex(i,j+1,k+1), vertex(i+1,j+1,k+1), vertex(i+1,j+1,k));
      }

  res->finalize();
  return res.release();
}
