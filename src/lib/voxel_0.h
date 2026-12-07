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
#ifndef __VOXEL_0_H__
#define __VOXEL_0_H__

#include "voxel.h"

/** \file voxel_0.h
 * Contains the declaration of \ref voxel_0_c
 */

/** voxel space class for cube based grids.
 * that are cubes themselves but also grid like the rhombic grid, which
 * use functionality of this class (mainly the transform methods)
 *
 * The additional function comments contain mainly implementation details
 *
 * Compared to the other 2 basic voxel grids (triangles and spheres) this grid
 * is special as it implements many functions in a more efficient way because
 * the cubic grid is so simple
 */
class voxel_0_c : public voxel_c {

  public:

    voxel_0_c(unsigned int x, unsigned int y, unsigned int z, const gridType_c * gt, voxel_type init = 0) : voxel_c(x, y, z, gt, init) {}
    voxel_0_c(const pugi::xml_node & node, const gridType_c * gt) : voxel_c(node, gt) {}
    voxel_0_c(const voxel_c & orig) : voxel_c(orig) { }
    voxel_0_c(const voxel_c * orig) : voxel_c(orig) { }

    void transformPoint(int * x, int * y, int * z, unsigned int trans) const override;
    void getTransformMatrix(unsigned int trans, double m[9]) const override;
    bool transform(unsigned int nr) override;

    bool getNeighbor(unsigned int idx, unsigned int typ, int x, int y, int z, int * xn, int *yn, int *zn) const override;

    void scale(unsigned int amount, bool grid) override;
    bool scaleDown(unsigned char by, bool action) override;
    void resizeInclude(int & px, int & py, int & pz) override;

    bool validCoordinate(int x, int y, int z) const override;
    bool onGrid(int x, int y, int z) const override;

    void getConnectionFace(int x, int y, int z, int n, double bevel, double offset, std::vector<float> & faceCorners) const override;
    void calculateSize(float * x, float * y, float * z) const override;

    /* the 3D view's STL render style: the same lookup mesher as the STL
     * export, with the view's default bevel and offset (cubepoly.h) */
    Polyhedron * getSTLMesh(void) const override;

  private:

    // no copying and assigning
    voxel_0_c & operator=(const voxel_0_c &) = delete;
};

#endif
