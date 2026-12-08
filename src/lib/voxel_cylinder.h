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
#ifndef __VOXEL_CYLINDER_H__
#define __VOXEL_CYLINDER_H__

#include "voxel.h"

struct cylinderGrid_t;

/**
 * Voxel space of a cylindrical grid (cylindergrid.h): x is the sector, y the
 * ring, z the layer.
 *
 * A space always holds the full circle and all rings, whatever size it is
 * asked for; only the number of layers varies. A shape can not be shifted
 * to other sectors (that is a turn) or rings, so everything that moves the
 * contents moves them along the axis only. The hotspot is on the axis: its
 * x and y are 0, and so are those of every placement.
 */
class voxel_cylinder_c : public voxel_c {

  public:

    voxel_cylinder_c(unsigned int x, unsigned int y, unsigned int z, const gridType_c * gt, voxel_type init = 0);
    voxel_cylinder_c(const voxel_c & orig) : voxel_c(orig) { }
    voxel_cylinder_c(const voxel_c * orig) : voxel_c(orig) { }

    bool transform(unsigned int nr) override;
    void transformPoint(int * x, int * y, int * z, unsigned int trans) const override;
    void getTransformMatrix(unsigned int trans, double m[9]) const override;

    bool getNeighbor(unsigned int idx, unsigned int typ, int x, int y, int z, int * xn, int *yn, int *zn) const override;

    void resizeInclude(int & px, int & py, int & pz) override;
    void minimizePiece(void) override;

    bool validCoordinate(int x, int y, int z) const override;
    bool identicalInBB(const voxel_c * op, bool includeColors = true) const override;
    bool onGrid(int x, int y, int z) const override;

    void calculateSize(float * x, float * y, float * z) const override;
    Polyhedron * getSTLMesh(void) const override;
    /** straight where the cell is round, for cursors and the like */
    void getConnectionFace(int x, int y, int z, int n, double bevel, double offset, std::vector<float> & faceCorners) const override;

  protected:

    /** cylinderPolyhedron (cylindermesh.h), without a bevel */
    Polyhedron * getMeshInternal(double bevel, double offset, bool fast) const override;

  private:

    const cylinderGrid_t & grid(void) const;

    voxel_cylinder_c & operator=(const voxel_cylinder_c &) = delete;
};

#endif
