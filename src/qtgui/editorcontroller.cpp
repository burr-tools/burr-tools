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
#include "editorcontroller.h"

#include "coloursmodel.h"
#include "guarded.h"
#include "shapesmodel.h"
#include "statuscontroller.h"

#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include "../uicore/layermodel.h"
#include "../uicore/problemlist.h"

#include <algorithm>
#include <cstdlib>

namespace {
  btui::ModifierKeys keysOf(Qt::KeyboardModifiers m) {
    return { m.testFlag(Qt::ShiftModifier), m.testFlag(Qt::AltModifier), m.testFlag(Qt::ControlModifier),
             m.testFlag(Qt::MetaModifier) };
  }

  bool sameKeys(const btui::ModifierKeys & a, const btui::ModifierKeys & b) {
    return a.shift == b.shift && a.alt == b.alt && a.control == b.control && a.meta == b.meta;
  }
}

EditorController::EditorController(DocumentController * doc, ShapesModel * shapes, ColoursModel * colours,
                                   StatusController * status, QObject * parent) :
  QObject(parent), m_doc(doc), m_shapes(shapes), m_colours(colours), m_status(status)
{
  connect(m_shapes, &ShapesModel::selectedChanged, this, &EditorController::refreshShape);
  connect(m_shapes, &ShapesModel::countChanged, this, &EditorController::refreshShape);
  connect(m_doc, &DocumentController::documentReplaced, this, [this] {
    // the session dropped any stroke with the old puzzle
    m_stroking = m_rightDown = m_area = false;
    refresh(true);               // the same index may be another shape
  });
  connect(m_doc, &DocumentController::strokeInterrupted, this, [this] {
    // an undo, redo or another edit mid-drag ended the stroke (DocumentSession):
    // the drag paints no more, rather than on as an edit per cell
    if (m_stroking && !m_area) {
      m_stroking = m_rightDown = false;
      emit toolChanged();
    }
  });
  connect(m_doc, &DocumentController::historyApplied, this, [this] {
    // an undo mid-drag: an Area drag ends too (a paint drag ended at strokeInterrupted)
    if (m_stroking) {
      m_stroking = m_rightDown = m_area = false;
      emit toolChanged();
      emit previewChanged();
    }
    contentEdited();
  });
  connect(m_doc, &DocumentController::puzzleEdited, this, [this](int, DocumentController::Change c) {
    switch (c) {
      case DocumentController::Change::Voxels:
      case DocumentController::Change::Structure:
        contentEdited();
        break;
      case DocumentController::Change::Palette:
        bump();                  // the cells' colours
        break;
      case DocumentController::Change::Label:
      case DocumentController::Change::Problem:
        break;
    }
  });
  connect(m_colours, &ColoursModel::drawColourChanged, this, &EditorController::drawColourChanged);
  // the hover preview follows the tool, Mirror and Span, the voxels and the colour
  for (auto s : { &EditorController::toolChanged, &EditorController::modifiersChanged,
                  &EditorController::revisionChanged, &EditorController::drawColourChanged })
    connect(this, s, this, &EditorController::previewChanged);
  refreshShape();
}

int EditorController::drawColour(void) const {
  return std::max(0, m_colours->drawColour());
}

QColor EditorController::cursorColour(void) const {
  const int c = drawColour();
  return c > 0 ? m_colours->colourOf(c) : QColor();
}

// --- tools -------------------------------------------------------------------

void EditorController::setTool(Tool t) {
  if (t == m_tool || int(t) < Fixed || int(t) > Paint)
    return;
  m_tool = t;
  emit toolChanged();
}

EditorController::Tool EditorController::toolInEffect(void) const {
  if (m_stroking)
    return Tool(int(m_strokeTool));
  // the keys held over the grid, or over the 3D view (its quick tools)
  const btui::ModifierKeys keys = m_hoverCol >= 0 ? m_keys : m_over3d ? keysOf(m_keys3d) : btui::ModifierKeys{};
  return Tool(int(btui::toolInEffect(btui::Tool(int(m_tool)), btui::currentPlatform(), keys, false)));
}

void EditorController::setEditMode(bool on) {
  if (on == m_editMode)
    return;
  m_editMode = on;
  emit editModeChanged();
  emit toolChanged();          // viewportActive
}

std::optional<btui::Tool> EditorController::viewportAction(Qt::KeyboardModifiers m) const {
  if (auto q = btui::quickTool(btui::currentPlatform(), keysOf(m)))
    return q;
  if (m_editMode)
    return btui::Tool(int(m_tool));
  return std::nullopt;
}

bool EditorController::quickHeld3d(void) const {
  return m_over3d && btui::quickTool(btui::currentPlatform(), keysOf(m_keys3d)).has_value();
}

void EditorController::hover3d(const btui::Target3d & t, Qt::KeyboardModifiers m) {
  const Tool before = toolInEffect();
  const bool wasActive = viewportActive();
  const bool wasHeld = quickHeld3d();
  const bool changed = !m_over3d || m_keys3d != m || t.source != m_target3d.source || t.cell != m_target3d.cell ||
                       t.voxel != m_target3d.voxel || t.face != m_target3d.face;
  m_over3d = true;
  m_keys3d = m;
  m_target3d = t;
  if (toolInEffect() != before || viewportActive() != wasActive || quickHeld3d() != wasHeld)
    emit toolChanged();
  if (changed)
    emit previewChanged();
}

void EditorController::leave3d(void) {
  if (!m_over3d)
    return;
  m_over3d = false;
  m_keys3d = Qt::NoModifier;
  m_target3d = {};
  emit toolChanged();          // the tool in effect, viewportActive, quickHeld3d
  emit previewChanged();
}

bool EditorController::click3d(const btui::Target3d & t, Qt::KeyboardModifiers m) {
  const voxel_c * s = shape();
  const std::optional<btui::Tool> tool = viewportAction(m);
  if (!s || !tool || (t.source != btui::TargetSource::Face && t.source != btui::TargetSource::Slab &&
                      t.source != btui::TargetSource::Origin))
    return false;
  const int idx = m_shapeIndex;
  // on NG's grids these reach the library (the layer model): guarded
  const std::vector<btui::Cell3> cells = guarded([&] { return btui::expand(*s, t.cell, modifiers()); });
  const unsigned colour = unsigned(drawColour());
  // a click that changes nothing costs nothing: tried on a copy, as the warning comes first
  const bool costs = guarded([&] {
    if (!btui::shapeEditCostsSolutions(m_doc->session().puzzle(), idx))
      return false;
    const std::unique_ptr<voxel_c> copy(s->getGridType()->getVoxel(s));
    return btui::applyTool(*copy, cells, *tool, colour);
  });
  if (!m_doc->mayDropSolutions(costs, { unsigned(idx) }, [this, t, m] { click3d(t, m); }))
    return false;
  bool changed = false;
  guarded([&] {
    m_doc->editVoxels(puzzleHistory_c::AK_ENTITIES_CLICK_3D, idx, idx, { unsigned(idx) },
                      [&](puzzle_c & p) { return changed = btui::applyTool(*p.getShape(unsigned(idx)), cells, *tool, colour); });
  });
  return changed;
}

void EditorController::setMirror(int bits) {
  bits &= 7;
  if (bits == m_mirror)
    return;
  m_mirror = bits;
  emit modifiersChanged();
}

int EditorController::mirrorable(void) const {
  const voxel_c * s = shape();
  int bits = 0;
  for (int a = 0; a < 3; a++)
    if (!s || guarded([&] { return btui::mirrorAvailable(*s, a); }))
      bits |= 1 << a;
  return bits;
}

void EditorController::setSpan(int bits) {
  bits &= 7;
  if (bits == m_span)
    return;
  m_span = bits;
  emit modifiersChanged();
}

void EditorController::toggleMirror(int axis) {
  if (axis >= 0 && axis < 3)
    setMirror(m_mirror ^ (1 << axis));
}

void EditorController::toggleSpan(int axis) {
  if (axis >= 0 && axis < 3)
    setSpan(m_span ^ (1 << axis));
}

void EditorController::setAreaMode(bool on) {
  if (on == m_areaMode)
    return;
  m_areaMode = on;
  emit areaModeChanged();
}

btui::Modifiers EditorController::modifiers(void) const {
  btui::Modifiers m;
  // a mirror the shape has none along stays toggled, for the next shape,
  // but takes no effect (its button is greyed and shown off)
  const int mirrors = m_mirror ? m_mirror & mirrorable() : 0;
  for (int a = 0; a < 3; a++) {
    m.mirror[size_t(a)] = mirrors & (1 << a);
    m.span[size_t(a)] = m_span & (1 << a);
  }
  return m;
}

// --- plane and layer (C08) -----------------------------------------------------

const voxel_c * EditorController::shape(void) const {
  const puzzle_c & p = m_doc->session().puzzle();
  return m_shapeIndex >= 0 && unsigned(m_shapeIndex) < p.getNumberOfShapes() ? p.getShape(unsigned(m_shapeIndex))
                                                                             : nullptr;
}

bool EditorController::planeAvailable(int plane) const {
  if (plane < XY || plane > YZ)
    return false;
  return btui::planeAvailable(gridType(), btui::Plane(plane));
}

gridType_c::gridType EditorController::gridType(void) const {
  return m_doc->session().puzzle().getGridType()->getType();
}

int EditorController::planes(void) const {
  return (planeAvailable(XY) ? 1 : 0) | (planeAvailable(XZ) ? 2 : 0) | (planeAvailable(YZ) ? 4 : 0);
}

void EditorController::setPlane(Plane p) {
  if (p == m_plane || !planeAvailable(p))
    return;
  m_plane = p;
  clampLayer();     // C08: keep the layer, clamped to the new plane's count
  m_hoverCol = m_hoverRow = -1;
  emit layerChanged();
  emit layerDotsChanged();
  bump();
}

int EditorController::layerCount(void) const {
  const voxel_c * s = shape();
  return s ? btui::layerCount(*s, planeValue()) : 0;
}

int EditorController::layerAxis(void) const {
  return btui::planeAxes(planeValue()).layer;
}

QString EditorController::layerAxisName(void) const {
  return QString(QChar::fromLatin1(btui::axisLetter(layerAxis())));
}

QString EditorController::layerName(void) const {
  if (cylinder())
    return m_plane == XZ ? tr("Ring") : tr("Layer");
  return tr("%1 layer").arg(layerAxisName());
}

void EditorController::clampLayer(void) {
  const int n = layerCount();
  m_layer = n > 0 ? std::clamp(m_layer, 0, n - 1) : 0;
}

btui::CellPlace EditorController::placeOf(int col, int row) const {
  const voxel_c * s = shape();
  return s ? guarded([&] { return btui::cellPlace(*s, planeValue(), m_layer, col, row); }) : btui::CellPlace{};
}

void EditorController::findCells(void) {
  const voxel_c * s = shape();
  if (!s)
    return;
  auto find = [&](btui::CellPlace at, int & col, int & row) {
    const btui::CellNumber c = guarded([&] { return btui::cellNear(*s, planeValue(), m_layer, at); });
    col = c.col;
    row = c.row;
  };
  if (m_hoverCol >= 0)
    find(m_hoverAt, m_hoverCol, m_hoverRow);
  if (areaDragging()) {
    find(m_areaAt0, m_areaCol0, m_areaRow0);
    find(m_areaAt1, m_areaCol1, m_areaRow1);
  }
}

void EditorController::setLayer(int l) {
  const int n = layerCount();
  l = n > 0 ? std::clamp(l, 0, n - 1) : 0;
  if (l == m_layer)
    return;
  m_layer = l;
  findCells();
  if (m_hoverCol >= 0 && !areaDragging())
    m_status->setCursorText(cursorText(m_hoverCol, m_hoverRow));
  emit layerChanged();
  bump();
}

void EditorController::layerStep(int delta) {
  setLayer(m_layer + delta);
}

QList<bool> EditorController::layerDots(void) const {
  QList<bool> dots;
  const voxel_c * s = shape();
  if (!s)
    return dots;
  const int n = layerCount();
  dots.reserve(n);
  for (int l = 0; l < n; l++)
    dots.append(btui::layerHasVoxels(*s, planeValue(), l));
  return dots;
}

// --- the shape and its changes -------------------------------------------------

void EditorController::bump(void) {
  m_revision++;
  emit revisionChanged();
}

void EditorController::enterShape(void) {
  const voxel_c * s = shape();
  if (!s || m_plane != XY)
    return;
  const int l = int(guarded([&] { return btui::startLayer(*s, unsigned(std::max(m_layer, 0))); }));
  if (l != m_layer) {
    m_layer = l;
    emit layerChanged();
  }
}

void EditorController::refreshShape(void) {
  refresh(false);
}

void EditorController::refresh(bool replaced) {
  const int sel = m_shapes->selected();
  const puzzle_c & p = m_doc->session().puzzle();
  const int idx = sel >= 0 && unsigned(sel) < p.getNumberOfShapes() ? sel : -1;
  // a voxel type without the plane (another document) falls back to XY,
  // before enterShape, which picks a layer in XY only
  if (!planeAvailable(m_plane))
    m_plane = XY;
  if (idx != m_shapeIndex || replaced) {
    if (m_stroking && m_area)
      cancelArea();              // an area belongs to its shape, as a stroke does
    else if (m_stroking)
      release();                 // a stroke belongs to its shape
    m_shapeIndex = idx;
    enterShape();
    emit shapeChanged();         // another document: another voxel type, the planes
  }
  if (gridType() != m_gridType) {
    m_gridType = gridType();
    emit gridTypeChanged();
  }
  contentEdited();               // the layer's cells and the 2D grid, after enterShape
}

void EditorController::contentEdited(void) {
  clampLayer();
  findCells();
  emit layerChanged();
  emit layerDotsChanged();
  emit sizeChanged();
  bump();
}

// --- grid size (C02) -------------------------------------------------------------

int EditorController::size(int axis) const {
  const voxel_c * s = shape();
  return s && axis >= 0 && axis < 3 ? btui::gridSteps(*s, axis) : 0;
}

void EditorController::setApplyToAll(bool v) {
  if (v == m_applyToAll)
    return;
  m_applyToAll = v;
  emit applyToAllChanged();
}

void EditorController::setSize(int axis, int steps) {
  const voxel_c * s = shape();
  if (!s || axis < 0 || axis > 2)
    return;
  steps = std::clamp(steps, 1, btui::maxGridSteps);
  const int delta = steps - btui::gridSteps(*s, axis);
  if (delta == 0) {
    emit sizeChanged();          // a typed value that clamped back: show the real one
    return;
  }
  const int idx = m_shapeIndex;
  std::vector<unsigned int> shapes;
  if (m_applyToAll)
    for (unsigned int i = 0; i < m_doc->session().puzzle().getNumberOfShapes(); i++)
      shapes.push_back(i);
  else
    shapes.push_back(unsigned(idx));
  if (!m_doc->mayDropSolutions(guarded([&] { return btui::shapeEditCostsSolutions(m_doc->session().puzzle(), m_applyToAll ? -1 : idx); }),
                               shapes, [this, axis, steps] { setSize(axis, steps); })) {
    emit sizeChanged();          // the field shows the real size until the answer
    return;
  }
  int blocked = 0;
  guarded([&] {
    m_doc->editVoxels(puzzleHistory_c::AK_ENTITIES_STRUCTURAL, m_applyToAll ? -1 : idx, idx, shapes,
                      [&](puzzle_c & p) {
      if (m_applyToAll) {
        const btui::ResizeAllResult r = btui::resizeAllShapes(p, axis, delta);
        blocked = r.blocked;
        return r.changed > 0;
      }
      switch (btui::resizeShape(*p.getShape(unsigned(idx)), axis, steps)) {
        case btui::ResizeResult::Changed: return true;
        case btui::ResizeResult::Blocked: blocked = 1; return false;
        case btui::ResizeResult::Unchanged: return false;
      }
      return false;
    });
  });
  if (blocked > 0) {
    emit sizeChanged();          // the field shows the size kept
    emit flashRequested(tr("Blocked: voxels exist beyond this size — prune or move the piece first"));
  }
}

// --- strokes (C08 Drawing interactions) ---------------------------------------------

QString EditorController::cursorText(int col, int row) const {
  if (const voxel_c * s = shape(); s && s->getGridType()->isDescribed()) {
    const btui::Cell3 v = guarded([&] { return btui::voxelAt(*s, planeValue(), m_layer, col, row); });
    if (v.x >= 0) {
      const QString at = tr("Cursor X%1 Y%2 · Z%3").arg(v.x).arg(v.y).arg(v.z);
      const int missing = guarded([&] { return btui::missingMirrors(*s, planeValue(), m_layer, col, row, modifiers()); });
      return missing == 0 ? at
             : missing == 1 ? tr("%1 · 1 mirror image is outside the grid").arg(at)
                            : tr("%1 · %2 mirror images are outside the grid").arg(at).arg(missing);
    }
  }
  if (cylinder()) {
    const btui::Cell3 v = btui::voxelAt(planeValue(), col, row, m_layer);
    return tr("Cursor sector %1 · ring %2 · layer %3").arg(v.x).arg(v.y).arg(v.z);
  }
  const btui::PlaneAxes a = btui::planeAxes(planeValue());
  return tr("Cursor %1%2 %3%4 · %5%6")
      .arg(QChar::fromLatin1(btui::axisLetter(a.col))).arg(col)
      .arg(QChar::fromLatin1(btui::axisLetter(a.row))).arg(row)
      .arg(QChar::fromLatin1(btui::axisLetter(a.layer))).arg(m_layer);
}

void EditorController::hover(int col, int row) {
  if (col < 0 || row < 0)
    col = row = -1;
  if (col == m_hoverCol && row == m_hoverRow)
    return;
  const Tool before = toolInEffect();
  m_hoverCol = col;
  m_hoverRow = row;
  m_hoverAt = placeOf(col, row);
  if (!areaDragging())                 // dragTo() tells the area's size
    m_status->setCursorText(col >= 0 ? cursorText(col, row) : QString());
  if (toolInEffect() != before)
    emit toolChanged();
  emit previewChanged();
}

/* One hover preview, whichever pointer is active (C06 hover_preview): the
 * 2D grid's cell, or the 3D view's target with the viewport action. */
std::vector<btui::GhostCell> EditorController::preview(void) const {
  const voxel_c * s = shape();
  if (s && areaDragging())
    return guarded([&] { return btui::previewTool(*s, area(), m_strokeTool, unsigned(drawColour())); });
  if (!s || m_stroking)
    return {};
  std::vector<btui::Cell3> cells;
  btui::Tool tool;
  if (m_hoverCol >= 0 && m_hoverRow >= 0) {
    cells = guarded([&] { return btui::expandCell(*s, planeValue(), m_layer, m_hoverCol, m_hoverRow, modifiers()); });
    tool = btui::Tool(int(toolInEffect()));
  } else if (m_over3d) {
    const std::optional<btui::Tool> a = viewportAction(m_keys3d);
    const btui::TargetSource src = m_target3d.source;
    if (!a || (src != btui::TargetSource::Face && src != btui::TargetSource::Slab && src != btui::TargetSource::Origin))
      return {};
    cells = guarded([&] { return btui::expand(*s, m_target3d.cell, modifiers()); });
    tool = *a;
  } else {
    return {};
  }
  return guarded([&] { return btui::previewTool(*s, cells, tool, unsigned(drawColour())); });
}

void EditorController::setModifiers(Qt::KeyboardModifiers m) {
  const btui::ModifierKeys k = keysOf(m);
  if (sameKeys(k, m_keys))
    return;
  const Tool before = toolInEffect();
  m_keys = k;
  if (toolInEffect() != before)
    emit toolChanged();
}

bool EditorController::press(int col, int row, bool rightButton, Qt::KeyboardModifiers m) {
  if (!shape())
    return false;
  if (m_stroking)
    release();
  /* The warning takes this press; the cell it was on is the edit that goes
   * ahead. The stroke does not start, so the drag and release that follow
   * do nothing. */
  if (!m_doc->mayDropSolutions(guarded([&] { return btui::shapeEditCostsSolutions(m_doc->session().puzzle(), m_shapeIndex); }),
                               { unsigned(m_shapeIndex) },
                               [this, col, row, rightButton, m] {
                                 press(col, row, rightButton, m);
                                 release();
                               }))
    return true;
  m_keys = keysOf(m);
  m_strokeTool = btui::toolInEffect(btui::Tool(int(m_tool)), btui::currentPlatform(), m_keys, rightButton);
  m_rightDown = rightButton;
  m_stroking = true;
  m_lastCol = m_lastRow = -1;
  if (m_areaMode) {
    // an area: nothing changes until the release
    m_area = true;
    m_areaCol0 = m_areaCol1 = col;
    m_areaRow0 = m_areaRow1 = row;
    m_areaAt0 = m_areaAt1 = placeOf(col, row);
    emit toolChanged();
    emit previewChanged();
    return true;
  }
  m_doc->beginStroke(puzzleHistory_c::AK_ENTITIES_GRID_PAINT, m_shapeIndex);
  emit toolChanged();
  apply(col, row);
  return true;
}

void EditorController::dragTo(int col, int row) {
  if (!m_stroking)
    return;
  if (m_area) {
    if (col < 0 || row < 0 || (col == m_areaCol1 && row == m_areaRow1))
      return;
    m_areaCol1 = col;
    m_areaRow1 = row;
    m_areaAt1 = placeOf(col, row);
    if (const voxel_c * s = shape(); s && (s->getGridType()->isDescribed() || (cylinder() && m_plane == XY)))
      m_status->setCursorText(tr("Area %1 cells").arg(int(area().size())));
    else
      m_status->setCursorText(tr("Area %1 × %2").arg(std::abs(m_areaCol1 - m_areaCol0) + 1)
                                                 .arg(std::abs(m_areaRow1 - m_areaRow0) + 1));
    emit previewChanged();
    return;
  }
  apply(col, row);
}

std::vector<btui::Cell3> EditorController::area(void) const {
  const voxel_c * s = shape();
  if (!s || !areaDragging())
    return {};
  return btui::areaCells(*s, planeValue(), m_layer, m_areaCol0, m_areaRow0, m_areaCol1, m_areaRow1, modifiers());
}

void EditorController::cancelArea(void) {
  if (!areaDragging())
    return;
  m_stroking = m_rightDown = m_area = false;
  emit toolChanged();
  emit previewChanged();
}

void EditorController::apply(int col, int row) {
  if (col == m_lastCol && row == m_lastRow)
    return;
  m_lastCol = col;
  m_lastRow = row;
  const voxel_c * s = shape();
  if (!s || col < 0 || row < 0)
    return;
  const std::vector<btui::Cell3> cells = guarded([&] { return btui::expandCell(*s, planeValue(), m_layer, col, row, modifiers()); });
  const btui::Tool tool = m_strokeTool;
  const unsigned colour = unsigned(drawColour());
  const int idx = m_shapeIndex;
  guarded([&] {
    m_doc->strokeEdit(idx, [&](puzzle_c & p) { return btui::applyTool(*p.getShape(unsigned(idx)), cells, tool, colour); });
  });
}

void EditorController::release(void) {
  if (!m_stroking)
    return;
  if (m_area) {
    // the area at once: one stroke, so one undo step that never merges with the next
    const std::vector<btui::Cell3> cells = area();
    const btui::Tool tool = m_strokeTool;
    const unsigned colour = unsigned(drawColour());
    const int idx = m_shapeIndex;
    m_stroking = m_rightDown = m_area = false;
    guarded([&] {
      m_doc->beginStroke(puzzleHistory_c::AK_ENTITIES_GRID_PAINT, idx);
      m_doc->strokeEdit(idx, [&](puzzle_c & p) { return btui::applyTool(*p.getShape(unsigned(idx)), cells, tool, colour); });
      m_doc->endStroke();
    });
    emit toolChanged();
    emit previewChanged();
    return;
  }
  m_stroking = false;
  m_rightDown = false;
  guarded([&] { m_doc->endStroke(); });
  emit toolChanged();
}
