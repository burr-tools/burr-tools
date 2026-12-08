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
#ifndef __CYLINDER_MESH_H__
#define __CYLINDER_MESH_H__

#include <string>

class Polyhedron;
class voxel_c;

/**
 * The mesh of a shape on a cylindrical grid.
 *
 * The axis stands at (R, R), R being the outer radius, so that the shape lies
 * in [0, calculateSize()] like those of the other grids. Arcs are drawn with
 * at least `segments` straight pieces to the full circle. Every face of the
 * shape is moved inwards by `offset` (radii, side faces and heights), so
 * that pieces next to each other are 2 * offset apart. Each face has its cell
 * in _fb_index and the number of the neighbour it faces in _fb_face.
 *
 * Null and the reason in err if the offset is too large for the grid.
 */
Polyhedron * cylinderPolyhedron(const voxel_c & v, double offset, unsigned int segments, std::string & err);

#endif
