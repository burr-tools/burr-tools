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
#include "grideditor_cylinder.h"
#include "piececolor.h"

#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define GL_SILENCE_DEPRECATION 1
#include <FL/Fl.H>
#include <FL/fl_draw.H>
#pragma GCC diagnostic pop

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

using btui::Cell3;
using btui::GridCell;
using btui::Plane;
using btui::Pt;

namespace {

  constexpr int tabHeight = 18;

  void polygon(const std::vector<Pt> & p) {
    fl_begin_complex_polygon();
    for (const Pt & q : p) fl_vertex(q.x, q.y);
    fl_end_complex_polygon();
  }
}

int cylinderGridEditor_c::view_s::at(int sx, int sy) const {
  return s > 0 ? btui::cellAt(cells, { (sx - ox) / s, (oy - sy) / s }) : -1;
}

const voxel_c * cylinderGridEditor_c::space(void) const {
  return puzzle && piecenumber < puzzle->getNumberOfShapes() ? puzzle->getShape(piecenumber) : nullptr;
}

int cylinderGridEditor_c::currentRing(void) const {
  return std::clamp(ring, 0, (int)space()->getY() - 1);
}

cylinderGridEditor_c::box_s cylinderGridEditor_c::discBox(void) const {
  if (w() > h()) return { x(), y(), std::min(h(), w() / 2), h() };
  return { x(), y(), w(), std::min(w(), h() - h() / 3) };
}

cylinderGridEditor_c::box_s cylinderGridEditor_c::wallBox(void) const {
  const box_s d = discBox();
  if (w() > h()) return { d.x + d.w + 6, y(), w() - d.w - 6, h() };
  return { x(), d.y + d.h, w(), h() - d.h };
}

cylinderGridEditor_c::view_s cylinderGridEditor_c::disc(void) const {
  view_s v{ btui::gridLayout(*space(), Plane::XY, currentZ), Plane::XY, (int)currentZ };
  if (v.cells.cells.empty()) return v;
  const box_s b = discBox();
  v.s = std::max(0.0, (std::min(b.w, b.h) - 4) / v.cells.width);
  v.ox = b.x + (b.w - v.s * v.cells.width) / 2;
  v.oy = b.y + (b.h + v.s * v.cells.height) / 2;
  return v;
}

cylinderGridEditor_c::view_s cylinderGridEditor_c::wall(void) const {
  view_s v{ btui::gridLayout(*space(), Plane::XZ, currentRing()), Plane::XZ, currentRing() };
  if (v.cells.cells.empty()) return v;
  box_s b = wallBox();
  b.y += tabHeight;
  b.h -= tabHeight;
  v.s = std::clamp(std::min((b.w - 4) / v.cells.width, (b.h - 6) / v.cells.height), 0.0, 40.0);
  v.ox = b.x + (b.w - v.s * v.cells.width) / 2;
  v.oy = b.y + (b.h + v.s * v.cells.height) / 2;
  return v;
}

cylinderGridEditor_c::box_s cylinderGridEditor_c::tabBox(int r) const {
  // "Ring" and then the numbers, as wide as there is room for
  const box_s b = wallBox();
  const int label = 34, tw = std::clamp((b.w - label) / (int)space()->getY(), 1, 24);
  return { b.x + label + r * tw, b.y, tw, tabHeight };
}

int cylinderGridEditor_c::ringTab(int sx, int sy) const {
  for (int r = 0; r < (int)space()->getY(); r++) {
    const box_s b = tabBox(r);
    if (sx >= b.x && sx < b.x + b.w && sy >= b.y && sy < b.y + b.h) return r;
  }
  return -1;
}

std::vector<Cell3> cylinderGridEditor_c::marked(void) const {

  if (col < 0 || !space()) return {};

  btui::Modifiers m;
  m.mirror = { (activeTools & TOOL_MIRROR_X) != 0, (activeTools & TOOL_MIRROR_Y) != 0, (activeTools & TOOL_MIRROR_Z) != 0 };
  const int layer = plane == Plane::XY ? (int)currentZ : currentRing();
  const bool rubber = editType == EDT_RUBBER && col0 >= 0;

  std::vector<Cell3> cells;
  const auto add = [&] {
    const std::vector<Cell3> a = btui::areaCells(*space(), plane, layer, rubber ? col0 : col, rubber ? row0 : row, col, row, m);
    cells.insert(cells.end(), a.begin(), a.end());
  };

  // the column tools add up to a cross, as on the other grids (setRecursive)
  bool stacks = false;
  for (int a = 0; a < 3; a++)
    if (activeTools & (TOOL_STACK_X << a)) {
      m.span = { a == 0, a == 1, a == 2 };
      add();
      stacks = true;
    }
  if (!stacks) add();

  std::sort(cells.begin(), cells.end());
  cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
  return cells;
}

bool cylinderGridEditor_c::getMarkedCells(std::vector<std::array<int, 3>> & cells) {
  cells.clear();
  if (inside)
    for (const Cell3 & c : marked())
      cells.push_back({ c.x, c.y, c.z });
  return true;
}

bool cylinderGridEditor_c::apply(void) {

  bool changed = false;
  for (const Cell3 & c : marked())
    changed |= setVoxel(c.x, c.y, c.z);

  if (changed)
    puzzle->getShape(piecenumber)->initHotspot();

  return changed;
}

int cylinderGridEditor_c::handle(int event) {

  // mouse moves are delivered to an inactive widget, too
  if (!active() || !space())
    return 0;

  switch (event) {
  case FL_FOCUS:
    return 1;

  case FL_RELEASE:
    // the click on a ring's number began no stroke
    if (!state) return 1;

    if (editType == EDT_RUBBER && apply()) {
      callbackReason = RS_CHANGESQUARE;
      do_callback();
    }

    callbackReason = RS_STROKEEND;
    do_callback();

    state = 0;
    col0 = col;
    row0 = row;
    redraw();
    return 1;

  case FL_PUSH:
    // take the focus to make the input lines in the main window take over their value
    set_visible_focus();
    take_focus();
    clear_visible_focus();

    if (const int r = ringTab(Fl::event_x(), Fl::event_y()); r >= 0) {
      ring = r;
      state = 0;
      redraw();
      return 1;
    }

    state = Fl::event_button();
    callbackReason = RS_STROKEBEGIN;
    do_callback();
    // fall through

  case FL_ENTER:
  case FL_MOVE:
  case FL_DRAG:
    {
      if (event == FL_ENTER) Fl::belowmouse(this);
      if (event == FL_DRAG && !state) return 1;
      inside = true;

      const view_s views[2] = { disc(), wall() };
      const view_s * on = nullptr;
      int cell = -1;
      for (const view_s & v : views)
        // a drag stays in the drawing it began in
        if (cell < 0 && (event != FL_DRAG || v.plane == plane) && (cell = v.at(Fl::event_x(), Fl::event_y())) >= 0)
          on = &v;

      if (cell < 0) {
        // dragging off the cells keeps the last one
        if (event != FL_DRAG) col = row = col0 = row0 = -1;
      } else {
        const GridCell & c = on->cells.cells[cell];
        const bool moved = c.col != col || c.row != row || on->plane != plane;
        plane = on->plane;
        col = c.col;
        row = c.row;
        if (event != FL_DRAG || editType == EDT_SINGLE || col0 < 0) {
          col0 = col;
          row0 = row;
        }
        mX = startX = c.voxel.x;
        mY = startY = c.voxel.y;
        mZ = c.voxel.z;
        if (event == FL_DRAG && !moved) return 1;
      }
      redraw();
      callbackReason = RS_MOUSEMOVE;
      do_callback();

      // if we are not in rubber band mode, we need to update the voxel space
      if ((event == FL_DRAG || event == FL_PUSH) && editType == EDT_SINGLE && cell >= 0 && apply()) {
        callbackReason = RS_CHANGESQUARE;
        redraw();
        do_callback();
      }
    }
    return 1;

  case FL_LEAVE:
    inside = false;
    col = row = col0 = row0 = -1;
    redraw();
    callbackReason = RS_MOUSEMOVE;
    do_callback();
    return 1;
  }

  return 0;
}

void cylinderGridEditor_c::drawView(const view_s & v, const std::vector<Cell3> & cursor) const {

  const voxel_c & s = *space();

  // the sides of the marked cells, those that two of them share are no border
  std::map<std::array<long, 4>, int> sides;

  for (const GridCell & c : v.cells.cells) {

    std::vector<Pt> poly;
    for (const Pt & p : c.outline) poly.push_back(v.toScreen(p));

    const int state = s.getState(c.voxel.x, c.voxel.y, c.voxel.z);

    if (state != voxel_c::VX_EMPTY) {
      // the chequerboard of the other editors
      float rgb[3] = { pieceColorR(piecenumber), pieceColorG(piecenumber), pieceColorB(piecenumber) };
      for (float & f : rgb)
        f = (c.voxel.x + c.voxel.y + c.voxel.z) & 1 ? editorDarkPieceColor(f) : editorLightPieceColor(f);
      if (state == voxel_c::VX_VARIABLE) variableCellColor(&rgb[0], &rgb[1], &rgb[2]);
      fl_color(int(255*rgb[0]), int(255*rgb[1]), int(255*rgb[2]));
      polygon(poly);

      // a voxel with a colour constraint gets a spot of the colour in its
      // middle, half way between the middles of its inner and outer side
      if (const unsigned int colour = s.getColor(c.voxel.x, c.voxel.y, c.voxel.z)) {
        unsigned char r, g, b;
        puzzle->getColor(colour - 1, &r, &g, &b);
        fl_color(r, g, b);
        // on the disc: the outer arc, then the inner one backwards; a wedge
        // of a solid core has the axis for its inner arc, its last point
        const size_t n = poly.size();
        const bool wedge = c.voxel.y == 0 && s.getGridType()->cylinder().radii[0] == 0;
        const Pt out = v.cells.disc ? poly[(wedge ? n - 2 : n / 2 - 1) / 2] : poly[0];
        const Pt in = v.cells.disc ? (wedge ? poly[n - 1] : poly[n / 2 + (n / 2 - 1) / 2]) : poly[2];
        fl_pie(int((in.x + out.x) / 2) - 3, int((in.y + out.y) / 2) - 3, 7, 7, 0, 360);
      }
    }

    fl_color(active() ? labelcolor() : color());
    fl_begin_loop();
    for (const Pt & p : poly) fl_vertex(p.x, p.y);
    fl_end_loop();

    if (std::binary_search(cursor.begin(), cursor.end(), c.voxel))
      for (size_t i = 0; i < poly.size(); i++) {
        const Pt & a = poly[i], & b = poly[(i + 1) % poly.size()];
        std::array<long, 4> k = { std::lround(a.x), std::lround(a.y), std::lround(b.x), std::lround(b.y) };
        if (std::pair(k[2], k[3]) < std::pair(k[0], k[1])) k = { k[2], k[3], k[0], k[1] };
        sides[k]++;
      }
  }

  fl_color(labelcolor());
  fl_line_style(FL_SOLID, 3);
  for (const auto & [k, n] : sides)
    if (n == 1) fl_line(k[0], k[1], k[2], k[3]);
  fl_line_style(0);
}

void cylinderGridEditor_c::draw() {

  // draw the background, as we don't cover the whole area
  fl_color(color());
  fl_rectf(x(), y(), w(), h());

  if (!space()) return;

  const std::vector<Cell3> cursor = inside && active() ? marked() : std::vector<Cell3>();
  drawView(disc(), cursor);
  drawView(wall(), cursor);

  // the rings' numbers
  fl_font(FL_HELVETICA, 12);
  for (int r = 0; r < (int)space()->getY(); r++) {
    const box_s b = tabBox(r);
    if (r == 0) {
      fl_color(labelcolor());
      fl_draw("Ring", wallBox().x, b.y, b.x - wallBox().x, b.h, FL_ALIGN_LEFT);
    }
    const bool current = r == currentRing();
    if (current) {
      fl_color(FL_SELECTION_COLOR);
      fl_rectf(b.x, b.y, b.w, b.h);
    }
    fl_color(current ? fl_contrast(labelcolor(), FL_SELECTION_COLOR) : labelcolor());
    fl_rect(b.x, b.y, b.w, b.h);
    fl_draw(std::to_string(r).c_str(), b.x, b.y, b.w, b.h, FL_ALIGN_CENTER);
  }
}
