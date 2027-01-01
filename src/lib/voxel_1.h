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
#ifndef __VOXEL_1_H__
#define __VOXEL_1_H__

#include "voxel.h"

/**
 * Voxel class for the triangle grid.
 *
 * This grid is a bit more irregular then the others. It has in a way (depending
 * on how you look at it) either 2 different axes, or 4 axes, of which one is different.
 *
 * The grid is a stack of planes of tightly packed triangles. The grid in each plane is
 * identical. But on the plane you have 2 different triangles: one halve points up the
 * other halve points down.
 *
 * This means that you can move along the z-axis (the stacking direction) in one voxel
 * steps, but in the other directions only in 2 voxel steps.
 */
class voxel_1_c : public voxel_c {

  public:

    voxel_1_c(unsigned int x, unsigned int y, unsigned int z, const gridType_c * gt, voxel_type init = 0) : voxel_c(x, y, z, gt, init) {}
    voxel_1_c(const pugi::xml_node & node, const gridType_c * gt) : voxel_c(node, gt) {}
    voxel_1_c(const voxel_c & orig) : voxel_c(orig) { }
    voxel_1_c(const voxel_c * orig) : voxel_c(orig) { }

    void transformPoint(int * x, int * y, int * z, unsigned int trans) const override;
    void getTransformMatrix(unsigned int trans, double m[9]) const override;
    bool transform(unsigned int nr) override;

    void minimizePiece(void) override;
    bool identicalInBB(const voxel_c * op, bool includeColors = true) const override;

    bool getNeighbor(unsigned int idx, unsigned int typ, int x, int y, int z, int * xn, int *yn, int *zn) const override;

    void scale(unsigned int amount, bool grid) override;
    void resizeInclude(int & px, int & py, int & pz) override;

    bool validCoordinate(int x, int y, int z) const override;
    bool onGrid(int x, int y, int z) const override;

    void getConnectionFace(int x, int y, int z, int n, double bevel, double offset, std::vector<float> & faceCorners) const override;
    void calculateSize(float * x, float * y, float * z) const override;
    void recalcSpaceCoordinates(float * x, float * y, float * /*z*/) const override;

  private:

    // no copying and assigning
    voxel_1_c & operator=(const voxel_1_c &) = delete;
};

#endif
