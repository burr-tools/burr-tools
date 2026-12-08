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
#include "stl_cylinder.h"

#include "cylindermesh.h"
#include "voxel.h"

#include "../halfedge/modifiers.h"
#include "../halfedge/polyhedron.h"

#include <algorithm>
#include <cmath>
#include <string>

Polyhedron * stlExporter_cylinder_c::getMesh(const voxel_c & v) const {

  if (v.countState(voxel_c::VX_VARIABLE)) throw stlException_c("Shapes with variable voxels cannot be exported");
  // !(x >= y) also refuses NaN (a script's parameters=)
  if (!(unit >= 1e-5) || !std::isfinite(unit)) throw stlException_c("Unit size too small");
  if (!(offset >= 0) || !std::isfinite(offset)) throw stlException_c("Offset cannot be negative");
  if (!(segments >= 3)) throw stlException_c("A circle needs at least 3 segments");

  static thread_local std::string why;           // stlException_c keeps a pointer
  Polyhedron * poly = cylinderPolyhedron(v, offset / unit, (unsigned int)segments, why);
  if (!poly) throw stlException_c(why.c_str());
  scalePolyhedron(*poly, unit, unit, unit);
  return poly;
}

const char * stlExporter_cylinder_c::getParameterName(unsigned int idx) const {
  switch (idx) {
    case 0: return "Unit Size";
    case 1: return "Offset";
    case 2: return "Segments";
    default: return 0;
  }
}

double stlExporter_cylinder_c::getParameter(unsigned int idx) const {
  switch (idx) {
    case 0: return unit;
    case 1: return offset;
    case 2: return segments;
    default: return 0;
  }
}

void stlExporter_cylinder_c::setParameter(unsigned int idx, double value) {
  switch (idx) {
    case 0: unit = value; return;
    case 1: offset = value; return;
    case 2: segments = std::isnan(value) ? value : std::min(value, (double)MAX_SEGMENTS); return;
    default: return;
  }
}

const char * stlExporter_cylinder_c::getParameterTooltip(unsigned int idx) const {
  switch (idx) {
    case 0: return " Height of a layer, the unit of the radii ";
    case 1: return " By how much should faces be inset into the voxel ";
    case 2: return " Number of straight pieces a full circle is made of, at least ";
    default: return "";
  }
}

stlExporter_c::parameterTypes stlExporter_cylinder_c::getParameterType(unsigned int idx) const {
  return idx == 2 ? PAR_TYP_POS_INTEGER : PAR_TYP_POS_DOUBLE;
}
