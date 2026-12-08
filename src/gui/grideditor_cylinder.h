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
#ifndef __GRID_EDITOR_CYLINDER_H__
#define __GRID_EDITOR_CYLINDER_H__

#include "grideditor.h"

#include "../uicore/gridcells.h"

/**
 * the editor of the cylindrical grids: the current layer as a disc, and below
 * or beside it the wall of one ring, unrolled, with the numbers of the rings
 * above it to choose the ring by. The cells and what an edit reaches come from btui
 * (gridLayout, areaCells), as in the Qt GUI.
 */
class cylinderGridEditor_c : public gridEditor_c {

  // where a drawing is on the screen: x = ox + s * u, y = oy - s * v
  struct view_s {
    btui::GridLayout cells;
    btui::Plane plane;
    int layer;
    double s = 0, ox = 0, oy = 0;
    btui::Pt toScreen(btui::Pt p) const { return { ox + s * p.x, oy - s * p.y }; }
    // the index of the cell there, -1 for none
    int at(int sx, int sy) const;
  };

  // the ring whose wall is shown
  int ring = 0;

  // which drawing the mouse is in, and the column and row under the mouse and
  // where the rubber band started; -1 for none
  btui::Plane plane = btui::Plane::XY;
  int col = -1, row = -1, col0 = -1, row0 = -1;

  const voxel_c * space(void) const;
  int currentRing(void) const;
  // the drawings' parts of the widget, the wall's with the rings' numbers at its top
  struct box_s { int x, y, w, h; };
  box_s discBox(void) const;
  box_s wallBox(void) const;
  view_s disc(void) const;
  view_s wall(void) const;

  // the number of the ring at the screen position, -1 for none
  int ringTab(int sx, int sy) const;
  box_s tabBox(int r) const;

  // the cells the cursor marks, tools included, sorted
  std::vector<btui::Cell3> marked(void) const;
  bool apply(void);
  void drawView(const view_s & v, const std::vector<btui::Cell3> & cursor) const;

protected:

  int handle(int event) override;
  void draw() override;

public:

  cylinderGridEditor_c(int x, int y, int w, int h, puzzle_c * p) : gridEditor_c(x, y, w, h, p) {}

  bool getMouse(void) override { return inside && col >= 0; }
  bool getMarkedCells(std::vector<std::array<int, 3>> & cells) override;
  bool canMirror(int tool) override { return tool != TOOL_MIRROR_Y; }
};

#endif
