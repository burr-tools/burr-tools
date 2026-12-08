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
#ifndef BTUI_GRIDCELLS_H
#define BTUI_GRIDCELLS_H

#include "voxeledit.h"

#include <vector>

class voxel_c;

/* The 2D grid's cells (C08, "Cell shapes by voxel type"): one layer of a
 * shape as the shapes its voxel type has -- squares for bricks,
 * triangles for triangular prisms, touching circles on an offset lattice
 * for spheres, the triangles and squares of the 5- and 3-voxel super-cells
 * of rhombic and tetra-octa grids, the sectors of a cylinder's rings (or
 * squares, the wall of one ring unrolled). Legacy's gridEditor_0 ... _4 drew them
 * (getTriangle, getPolygon); here they are geometry, for the toolkit to
 * draw and hit-test.
 *
 * Units: a brick cell, or a super-cell of the rhombic and tetra-octa grids,
 * is 1 x 1; a prism's triangle is 1 wide; a cylinder's disc has the radii of
 * its rings; y grows upwards (row 0 at the
 * bottom), so the toolkit flips it. The layout's width and height enclose
 * every cell, from (0, 0).
 */
namespace btui {

  struct Pt { double x = 0, y = 0; };

  struct GridCell {
    Cell3 voxel;                  ///< the voxel the cell is
    int col = 0, row = 0;         ///< its column and row in the plane's numbering
    std::vector<Pt> outline;      ///< counter-clockwise; convex but on a disc; a circle's as a 24-gon
    bool round = false;           ///< a sphere: centre and radius are exact
    Pt centre;
    double radius = 0;
  };

  inline constexpr double kDiscUnits = 12;

  struct GridLayout {
    double width = 0, height = 0;
    std::vector<GridCell> cells;
    /* square cells, one per column and row: rulers can number them */
    bool squares = false;
    /* a cylinder's disc: the columns are sectors, counter-clockwise from the
     * right, the rows rings; the axis in the middle. It is kDiscUnits wide
     * whatever its radius (0.001 to 10000 layers), so it fits an editor at
     * the GUIs' cell sizes */
    bool disc = false;
    int cols = 0, rows = 0;
    /* the smaller extent of the layer's smallest cell, for cellSize(): on
     * described grids; 2 on a cylinder's disc, so that it can shrink to fit
     * a small editor; else 1 */
    double cellUnits = 1;
    /* cellAt's index: the cells whose bounds reach each unit square of the
     * layout, row by row, in rising cell order -- square (bx, by)'s are
     * bucketCells[bucketStart[i] .. bucketStart[i + 1]), i = by * bucketCols + bx.
     * So a hit tests the few cells there, not every cell of the layer. */
    int bucketCols = 0, bucketRows = 0;
    std::vector<int> bucketStart;
    std::vector<int> bucketCells;
  };

  /* The cells of a layer of a plane. Prisms have the XY plane only
   * (planeAvailable); for their others, or a layer out of range, the layout
   * is empty. */
  GridLayout gridLayout(const voxel_c & shape, Plane p, int layer);

  /* the index of the cell at a point, -1 for none */
  int cellAt(const GridLayout & layout, Pt p);

  /* a cell's centre: the circle's, else its outline's corners' mean */
  Pt cellCentre(const GridCell & c);

  /* The cell an arrow key steps to from cell `from` (the grid by keyboard):
   * the nearest whose centre lies within 60 degrees of the direction
   * (dx, dy), in layout units (y up), straighter ones first, of two alike
   * the clockwise one; -1 at the edge. Every voxel type's cells, squares or
   * not: the four arrows together reach each cell of a layer. */
  int stepCell(const GridLayout & layout, int from, double dx, double dy);

  /* the cell nearest a point, -1 for none: where the keyboard starts */
  int nearestCell(const GridLayout & layout, Pt p);
}

#endif
