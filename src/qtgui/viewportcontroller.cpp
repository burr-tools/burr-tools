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
#include "viewportcontroller.h"
#include "puzzlecontroller.h"
#include "solvercontroller.h"
#include "rowsmodel.h"

#include "../uicore/dragball.h"
#include "../uicore/shapelist.h"

#include "documentcontroller.h"
#include "editorcontroller.h"
#include "guarded.h"
#include "layoutcontroller.h"
#include "localpath.h"
#include "settingscontroller.h"
#include "shapesmodel.h"
#include "statuscontroller.h"
#include "theme.h"

#include "../uicore/assemblyscene.h"
#include "../uicore/palette.h"
#include "../uicore/vectorexport.h"
#include "../uicore/vocabulary.h"

#include "../lib/puzzle.h"
#include "../lib/rotationtables.h"
#include "../lib/voxel.h"

#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <map>

namespace {

  // persisted Display menu options (C06: "all persisted")
  const char * const kAxes = "view.display.axes";
  const char * const kBounds = "view.display.bounds";
  const char * const kSlab = "view.display.layerSlab";
  const char * const kDim = "view.display.dimOtherLayers";
  const char * const kProjection = "view.projection";

  btui::Rgba8 rgba(const QColor & c, float alpha = 1.0f) {
    return { std::uint8_t(c.red()), std::uint8_t(c.green()), std::uint8_t(c.blue()),
             std::uint8_t(std::clamp(c.alphaF() * alpha, 0.0f, 1.0f) * 255.0f + 0.5f) };
  }

  btui::Rgb rgb(const QColor & c) { return { float(c.redF()), float(c.greenF()), float(c.blueF()) }; }

  /* a ghost's outline over `fill`: the accent, or the text colour where
   * the accent would vanish into fill (btui::outlineColourOn) */
  btui::Rgba8 ghostOutline(const Theme & t, const QColor & fill) {
    const btui::Rgb c = btui::outlineColourOn(rgb(fill), rgb(t.accent()), rgb(t.text()));
    return rgba(QColor::fromRgbF(c.r, c.g, c.b));
  }

  QString word(std::string_view w) { return QString::fromLatin1(w.data(), qsizetype(w.size())); }
}

ViewportController::ViewportController(SettingsController * settings, DocumentController * doc, ShapesModel * shapes,
                                       LayoutController * layout, EditorController * editor, PuzzleController * puzzle,
                                       SolverController * solver, QObject * parent) :
  SceneController(settings, parent), m_doc(doc), m_shapes(shapes), m_layout(layout), m_editor(editor), m_puzzle(puzzle),
  m_solver(solver)
{
  m_objects = new RowsModel({ "role", "shape", "caption", "frameX", "frameY", "frameSize", "selected", "hovered",
                              "frameWidth", "frameHeight" }, this);
  m_labels = new RowsModel({ "kind", "text", "detail", "labelX", "labelY", "labelWidth", "labelHeight", "selected", "hovered" }, this);
  m_workspace = m_layout->workspace();
  /* the camera, lighting and voxel style follow the settings in
   * SceneController, connected first; Settings ▸ Voxel style changes the
   * geometry itself */
  readDisplay();
  connect(m_settings, &SettingsController::changed, this, [this] {
    readDisplay();
    if (m_voxelStyle != m_meshStyle)
      scheduleMesh();
    emit optionsChanged();
  });
  // the piece colour is baked into the mesh: Settings › Shape colours and the
  // theme's background (Theme::updateDark) both change it
  if (const Theme * t = Theme::instance())
    connect(t, &Theme::shapeColoursChanged, this, [this] {
      scheduleMesh();
      emit sceneChanged();
    });
  connect(m_layout, &LayoutController::changed, this, [this] {
    // the camera frames what each workspace shows
    if (m_layout->workspace() != m_workspace) {
      m_workspace = m_layout->workspace();
      scheduleMesh();
    }
    emit optionsChanged();
    emit frameChanged();
  });
  // the Puzzle scene follows the selected problem and piece
  const auto puzzleChanged = [this] {
    if (inPuzzle())
      scheduleMesh();
  };
  connect(m_puzzle, &PuzzleController::problemChanged, this, puzzleChanged);
  connect(m_puzzle, &PuzzleController::selectedPieceChanged, this, puzzleChanged);
  // a piece under the pointer in a list lights up its copies here
  connect(m_puzzle, &PuzzleController::hoveredPieceChanged, this, &ViewportController::updateObjects);
  // the Solver scene: each move position a new mesh; a new solution framed anew
  connect(m_solver, &SolverController::sceneChanged, this, [this] {
    if (!inSolver())
      return;
    if (m_solver->framingRevision() != m_solverFraming)
      frameSolver();
    emit frameChanged();
  });
  // pan, zoom and the card's size move the frames; a turn does not, but costs little
  connect(this, &SceneController::frameChanged, this, &ViewportController::updateObjects);

  /* One change to the puzzle reaches here several times over (an edit: the
   * document's signal, the shapes list's count and maybe its selection). The
   * shape itself is looked up at once, which is cheap and keeps the
   * properties QML reads current; its mesh is built once, after the burst. */
  connect(m_shapes, &ShapesModel::selectedChanged, this, &ViewportController::refreshShape);
  connect(m_shapes, &ShapesModel::countChanged, this, &ViewportController::refreshShape);
  connect(m_doc, &DocumentController::documentReplaced, this, &ViewportController::refreshShape);
  connect(m_doc, &DocumentController::historyApplied, this, &ViewportController::refreshShape);
  connect(m_doc, &DocumentController::puzzleEdited, this,
          [this](int, DocumentController::Change c) { edited(c); });
  // the slab follows the editor's plane and layer, the ghosts its hover preview
  connect(m_editor, &EditorController::layerChanged, this, [this] {
    updateSlab();
    emit frameChanged();
  });
  connect(m_editor, &EditorController::previewChanged, this, &ViewportController::frameChanged);
  connect(this, &SceneController::clicked, this, &ViewportController::click);
  // Edit mode, the tool or Mirror / Span changed under a still pointer: the target follows
  connect(m_editor, &EditorController::editModeChanged, this, [this] {
    if (m_editor->over3d())
      pointerHover(m_hoverX, m_hoverY, QGuiApplication::queryKeyboardModifiers());
  });

  refreshShape();
  buildMesh();
}

void ViewportController::readDisplay(void) {
  m_display.axes = m_settings->boolValue(QString::fromLatin1(kAxes), true);
  m_display.bounds = m_settings->boolValue(QString::fromLatin1(kBounds), true);
  m_display.slab = m_settings->boolValue(QString::fromLatin1(kSlab), true);
  m_display.dim = m_settings->boolValue(QString::fromLatin1(kDim), false);
}

void ViewportController::setDisplay(const char * key, bool & option, bool v) {
  if (option == v && m_settings->store().contains(key))
    return;
  option = v;
  m_settings->setBoolValue(QString::fromLatin1(key), v);
  emit optionsChanged();
  emit frameChanged();
}

QString ViewportController::navMode(void) const {
  return word(btui::kNavModes.word(m_pan ? btui::NavMode::Pan : btui::NavMode::Orbit));
}

void ViewportController::setNavMode(const QString & m) {
  const bool pan = btui::kNavModes.parse(m.toStdString()) == btui::NavMode::Pan;
  if (pan == m_pan)
    return;
  m_pan = pan;
  emit optionsChanged();
}

void ViewportController::setDisplayAxes(bool v) { setDisplay(kAxes, m_display.axes, v); }
void ViewportController::setDisplayBounds(bool v) { setDisplay(kBounds, m_display.bounds, v); }
void ViewportController::setDisplayLayerSlab(bool v) { setDisplay(kSlab, m_display.slab, v); }
void ViewportController::setDisplayDimOtherLayers(bool v) { setDisplay(kDim, m_display.dim, v); }

QString ViewportController::projection(void) const {
  return word(btui::kProjections.word(
      btui::kProjections.parse(m_settings->stringValue(QString::fromLatin1(kProjection), QString()).toStdString())));
}

void ViewportController::setProjection(const QString & p) {
  const btui::Camera::Projection v = btui::kProjections.parse(p.toStdString());
  const QString w = word(btui::kProjections.word(v));
  if (w == projection())
    return;
  m_settings->setStringValue(QString::fromLatin1(kProjection), w);
  m_camera.setProjection(v);
  emit optionsChanged();
  emit frameChanged();
}

btui::ColorMode ViewportController::colourViewValue(void) const {
  return m_settings->colourViewValue();
}

QString ViewportController::colourView(void) const {
  return word(btui::kColourViews.word(colourViewValue()));
}

void ViewportController::setColourView(const QString & v) {
  const btui::ColorMode c = btui::kColourViews.parse(v.toStdString());
  if (c == colourViewValue())
    return;
  m_settings->setColourViewValue(c);     // the Solver's scene follows it too
  // the STL style draws in the shape's colour alone: nothing to rebuild (a
  // later switch of style rebuilds, and reads the colours then)
  if (m_voxelStyle != btui::VoxelStyle::Stl)
    scheduleMesh();
  emit optionsChanged();
}

bool ViewportController::editorVisible(void) const { return m_layout->editorVisible(); }
bool ViewportController::showViewCube(void) const { return m_settings->showViewCube(); }

QString ViewportController::shapeId(void) const {
  return m_shapeIndex >= 0 ? QStringLiteral("S%1").arg(m_shapeIndex + 1) : QString();
}

QString ViewportController::shapeLabel(void) const {
  return m_shape ? QString::fromStdString(m_shape->getName()) : QString();
}

QColor ViewportController::shapeColor(void) const {
  return m_shapeIndex >= 0 ? ShapesModel::chipColor(m_shapeIndex) : QColor();
}

QColor ViewportController::shapeTextColor(void) const {
  return m_shapeIndex >= 0 ? ShapesModel::chipTextColor(m_shapeIndex) : QColor(Qt::white);
}

/* The selected shape, looked up again after any change to the puzzle or the
 * selection; its mesh follows once the current burst of changes is over. */
void ViewportController::refreshShape(void) {
  const puzzle_c & p = m_doc->session().puzzle();
  const int sel = m_shapes->selected();
  m_shape = (sel >= 0 && unsigned(sel) < p.getNumberOfShapes()) ? p.getShape(unsigned(sel)) : nullptr;
  m_shapeIndex = m_shape ? sel : -1;
  emit sceneChanged();
  scheduleMesh();
}

/* An edit rebuilds the mesh only when it changed what the mesh shows: a
 * rename or a weight does not, a colour only in the voxel colour view. */
void ViewportController::edited(DocumentController::Change change) {
  switch (change) {
    case DocumentController::Change::Structure:
    case DocumentController::Change::Voxels:
      refreshShape();
      break;
    case DocumentController::Change::Label:
      emit sceneChanged();       // the view tag's label
      break;
    case DocumentController::Change::Problem:
      if (inPuzzle())
        scheduleMesh();
      break;
    case DocumentController::Change::Palette:
      if (colourViewValue() == btui::ColorMode::Voxel && m_voxelStyle != btui::VoxelStyle::Stl)
        scheduleMesh();
      break;
  }
}

void ViewportController::scheduleMesh(void) {
  m_meshDirty = true;
  if (m_meshQueued)
    return;
  m_meshQueued = true;
  QMetaObject::invokeMethod(this, [this] {
    m_meshQueued = false;
    buildMesh();
  }, Qt::QueuedConnection);
}

/* Build the selected shape's mesh, if it is out of date. The camera keeps
 * its orientation and zoom, as legacy showSingleShape() keeps them, and
 * re-frames on the new shape's bounds -- zoom is relative to the fitted view.
 */
void ViewportController::buildMesh(void) {
  if (!m_meshDirty)
    return;
  m_meshDirty = false;
  if (inPuzzle()) {
    buildPuzzleMesh();
    return;
  }
  if (inSolver()) {
    frameSolver();
    m_meshStyle = m_voxelStyle;
    emit sceneChanged();
    emit frameChanged();
    return;
  }
  const puzzle_c & p = m_doc->session().puzzle();

  if (m_shape) {
    btui::MeshOptions opt = meshOptions(p, m_voxelStyle, colourViewValue());
    opt.piece = opt.shapeColours.of(m_shapeIndex);
    // once per burst of selection, history and edit changes (scheduleMesh)
    m_mesh.reset();
    guarded([&] {
      // a stroke builds it every frame: in memory used before
      std::shared_ptr<btui::ShapeMesh> mesh = m_meshPool.take();
      *mesh = btui::buildShapeMesh(*m_shape, opt, std::move(*mesh));
      // the pick mesh when a pick needs it: a stroke in the 2D grid never does
      m_pick.clear();
      m_pickDirty = true;
      const btui::Vec3 c = (mesh->boundsMin + mesh->boundsMax) * 0.5f;
      m_camera.setScene(c, std::max(0.5f, btui::length(mesh->boundsMax - mesh->boundsMin) * 0.5f));
      m_mesh = std::move(mesh);
    });
  } else {
    m_mesh.reset();
    m_pick.clear();
    m_pickDirty = false;
  }
  m_meshStyle = m_voxelStyle;
  updateSlab();
  m_meshRevision++;

  emit sceneChanged();      // emptyShape follows the mesh
  emit frameChanged();
}

btui::MeshOptions ViewportController::meshOptions(const puzzle_c & p, btui::VoxelStyle style, btui::ColorMode colours,
                                                  int problem) {
  btui::MeshOptions opt;
  opt.style = style;
  opt.shapeColours = Theme::shapeColours();
  opt.colors = colours;
  if (problem >= 0 && unsigned(problem) < p.getNumberOfProblems())
    opt.stlModel = btui::drawnRotationModel(p.getProblem(unsigned(problem)));
  for (unsigned i = 0; i < p.colorNumber(); i++) {
    unsigned char r, g, b;
    p.getColor(i, &r, &g, &b);
    opt.palette.push_back({ r / 255.0f, g / 255.0f, b / 255.0f });
  }
  return opt;
}

bool ViewportController::inSolver(void) const {
  return m_layout->workspace() == LayoutController::Solver;
}

/* The wireframe pieces' outlines with Show through solid pieces on: over
 * everything, faint where solids hide them, elsewhere as strong as the
 * same outlines depth-tested -- the scene mesh's own edges, as they are
 * with the option off (btui::SolutionScene::compose) */
void ViewportController::addWire(SceneFrame & f) const {
  f.wireLines = m_solver->wire();
}

bool ViewportController::inPuzzle(void) const {
  return m_layout->workspace() == LayoutController::Puzzle;
}

QString ViewportController::shapeName(int shape) const {
  const puzzle_c & p = m_doc->session().puzzle();
  QString n = QString::fromStdString(btui::shapeId(shape));
  if (shape >= 0 && unsigned(shape) < p.getNumberOfShapes() && !p.getShape(unsigned(shape))->getName().empty())
    n += QStringLiteral(" · ") + QString::fromStdString(p.getShape(unsigned(shape))->getName());
  return n;
}

QString ViewportController::countWords(int shape) const {
  const btui::PieceCount c = btui::pieceCount(m_doc->session().puzzle(), m_puzzle->problem(), shape);
  return c.min != c.max ? tr("Range from %1 to %2").arg(c.min).arg(c.max)
         : c.max == 1    ? tr("Fixed 1 copy")
                         : tr("Fixed %1 copies").arg(c.max);
}

void ViewportController::buildPuzzleMesh(void) {
  const puzzle_c & p = m_doc->session().puzzle();
  m_puzzle->refresh();
  const btui::MeshOptions opt = meshOptions(p, m_voxelStyle, colourViewValue(), m_puzzle->problem());
  guarded([&] {
    /* a stack's two lines as ViewportCard draws them, bold as when lit: its
     * column is that much wider on the view, so they fit at every zoom.
     * Qt Quick lays text out unhinted, and its widths differ from these by
     * a pixel or two from platform to platform (CI: Linux, macOS): measured
     * unhinted, with room to spare */
    btui::PuzzleLayout layout;
    QFont font = QGuiApplication::font();
    font.setPixelSize(int(Theme::instance() ? Theme::instance()->fontMicro() : 11.0));
    font.setWeight(QFont::Bold);
    font.setHintingPreference(QFont::PreferNoHinting);
    const QFontMetricsF metrics(font);
    constexpr float kSpare = 8;
    for (int s = 0; s < int(p.getNumberOfShapes()); s++)
      if (btui::pieceCount(p, m_puzzle->problem(), s).inPuzzle())
        for (const QString & line : { shapeName(s), countWords(s) })
          layout.stackTextDp = std::max(layout.stackTextDp, float(std::ceil(metrics.horizontalAdvance(line))) + kSpare);
    layout.viewWidthDp = m_camera.viewportWidth();
    layout.viewHeightDp = m_camera.viewportHeight();
    layout.topInsetDp = float(m_topInset);
    m_scene = btui::buildPuzzleScene(p, m_puzzle->problem(), m_puzzle->selectedPiece(), opt, layout);
    m_puzzleMesh = std::make_shared<btui::ShapeMesh>(std::move(m_scene.mesh));
    m_camera.setScene({ 0, 0, 0 }, m_scene.radius, m_scene.reach, m_scene.reserveWidth, m_scene.reserveHeight);
    m_camera.setSceneExtent(m_scene.halfWidth, m_scene.halfHeight);
    return true;
  });
  m_meshStyle = m_voxelStyle;
  m_meshRevision++;
  emit sceneChanged();
  emit frameChanged();
}

void ViewportController::setViewportSize(float w, float h) {
  SceneController::setViewportSize(w, h);
  if (inPuzzle() && m_scene.columns > 0 && !m_meshDirty
      && btui::stackColumns(m_scene, m_camera.viewportWidth(), m_camera.viewportHeight()) != m_scene.columns)
    buildPuzzleMesh();
}

/* Each object's frame on screen: a square about its anchor, as wide as the
 * object can reach, so that it stays still while the object turns inside it
 * (AC-C18-02). Around the frames, in dp: the zones, the groups' outlines and
 * the runs' brackets. */
void ViewportController::setContent(std::vector<QRectF> rects) {
  m_content = std::move(rects);
  updateHintCovered();
}

void ViewportController::setTopInset(qreal dp) {
  dp = std::max<qreal>(0, dp);
  if (qFuzzyCompare(dp + 1, m_topInset + 1))
    return;
  m_topInset = dp;
  emit topInsetChanged();
  if (inPuzzle() && !m_meshDirty)
    buildPuzzleMesh();
  else if (inSolver() && !m_meshDirty) {
    frameSolver();
    emit frameChanged();
  }
}

/* The Solver's scene framed: pieces leave the assembly as far as its reach,
 * which the clip planes take in (C21); the toolbar's band across the top is
 * left free at the fitted view, the sphere framed and centred in the rest,
 * as the Puzzle scene does. Zoom and pan may take the scene under it. */
void ViewportController::frameSolver(void) {
  m_solverFraming = m_solver->framingRevision();
  const float r = m_solver->sceneRadius(), top = float(m_topInset);
  m_camera.setScene(m_solver->sceneCentre(), r, r + m_solver->sceneReach(), 0, top);
  m_camera.setSceneShift(top / 2);
}

void ViewportController::setHintRect(const QRectF & r) {
  if (r == m_hintRect)
    return;
  m_hintRect = r;
  updateHintCovered();
}

void ViewportController::updateHintCovered(void) {
  // a margin: the hint steps aside a little before content touches it
  const QRectF around = m_hintRect.adjusted(-8, -8, 8, 8);
  const bool covered = !m_hintRect.isEmpty()
                       && std::any_of(m_content.begin(), m_content.end(), [&](const QRectF & r) { return r.intersects(around); });
  if (covered != m_hintCovered) {
    m_hintCovered = covered;
    emit hintCoveredChanged();
  }
}

void ViewportController::updateObjects(void) {
  if (!inPuzzle()) {
    if (m_objects->count() > 0)
      m_objects->setRows({});
    if (m_labels->count() > 0)
      m_labels->setRows({});
    // what is drawn, its box's eight corners on the view: the shape, or the
    // Solver's solution where it stands
    QRectF box;
    const btui::ShapeMesh * mesh = inSolver() ? m_solver->sceneMesh() : m_mesh.get();
    if (mesh && (!mesh->empty() || !mesh->edges.empty())) {
      const btui::Vec3 lo = mesh->boundsMin, hi = mesh->boundsMax;
      float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
      for (int c = 0; c < 8; c++) {
        const btui::Vec3 p = m_camera.project({ c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z });
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
      }
      box = QRectF(x0, y0, x1 - x0, y1 - y0);
    }
    setContent(box.isEmpty() ? std::vector<QRectF>{} : std::vector<QRectF>{ box });
    return;
  }
  const btui::Mat4 view = m_camera.viewMatrix();
  const btui::Mat4 projection = m_camera.projectionMatrix();
  const btui::Vec3 target = btui::transformPoint(view, { 0, 0, 0 });
  const float w = m_camera.viewportWidth(), h = m_camera.viewportHeight();
  const auto toScreen = [&](btui::Vec3 v) {
    const btui::Vec3 ndc = btui::transformPoint(projection, v);
    return QPointF((ndc.x + 1) / 2 * w, (1 - ndc.y) / 2 * h);
  };

  const puzzle_c & p = m_doc->session().puzzle();
  const auto name = [this](int shape) { return shapeName(shape); };

  std::vector<RowsModel::Row> rows;
  m_frames.clear();
  const int selected = m_puzzle->selectedPiece();
  const int hovered = m_puzzle->hoveredPiece();
  for (size_t i = 0; i < m_scene.objects.size(); i++) {
    const btui::SceneObject & o = m_scene.objects[i];
    /* at the target's depth, as the shader places it: a stacked copy's
     * depth only orders it; then the room for the text, in dp */
    const btui::Vec3 at = target + btui::Vec3{ o.anchor.x, o.anchor.y, 0 };
    const QPointF centre = toScreen(at) + QPointF(o.shift[0], o.shift[1]);
    const float half = float(toScreen(at + btui::Vec3{ o.radius, 0, 0 }).x() - toScreen(at).x());
    m_frames.push_back({ float(centre.x()) - half, float(centre.y()) - half, 2 * half });
    const bool piece = o.role == btui::SceneRole::Piece;
    // a goal is named under it; a piece's copies once, under their run
    rows.push_back({ piece ? QStringLiteral("piece") : QStringLiteral("goal"), o.shape, piece ? QString() : name(o.shape),
                     m_frames.back().x, m_frames.back().y, m_frames.back().size,
                     piece && o.shape == selected, piece && o.shape == hovered,
                     m_frames.back().size, m_frames.back().size });
  }
  // a stack: one frame around all its copies, on its front copy
  for (const btui::SceneRun & r : m_scene.runs) {
    if (!r.stacked || r.count <= 0)
      continue;
    const size_t front = size_t(r.first);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = r.first; i < r.first + r.count; i++) {
      const ObjectFrame & f = m_frames[size_t(i)];
      x0 = std::min(x0, f.x); y0 = std::min(y0, f.y);
      x1 = std::max(x1, f.x + f.size); y1 = std::max(y1, f.y + f.size);
    }
    for (int i = r.first; i < r.first + r.count; i++) {
      RowsModel::Row & row = rows[size_t(i)];
      if (size_t(i) == front) {
        row[3] = x0; row[4] = y0; row[8] = x1 - x0; row[9] = y1 - y0;
      } else {
        row[6] = false; row[7] = false; row[8] = 0.0; row[9] = 0.0;
      }
    }
  }
  m_objects->setRows(std::move(rows));

  // --- the labels ---
  // in the room the scene keeps for them in dp (btui::PuzzleLayout); bracketDp: below the frames, a run's bracket and its name
  const btui::PuzzleLayout & room = m_scene.layout;
  const bool stacked = std::any_of(m_scene.runs.begin(), m_scene.runs.end(), [](const btui::SceneRun & r) { return r.stacked; });
  const float padDp = room.padDp, headingDp = room.headingDp, captionDp = room.captionDp;
  const float bracketDp = stacked ? room.stackNameDp : room.nameDp;
  // a stack's column edge on the view (side -1 left, +1 right), with its run's room for the text
  const auto columnX = [&](const btui::SceneRun & r, float x, float side) {
    return float(toScreen({ target.x + x, target.y, target.z }).x()) + r.shift[0] + side * r.columnDp / 2;
  };
  struct Box {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    void add(const ObjectFrame & f) {
      x0 = std::min(x0, f.x);
      y0 = std::min(y0, f.y);
      x1 = std::max(x1, f.x + f.size);
      y1 = std::max(y1, f.y + f.size);
    }
    bool empty(void) const { return x0 > x1; }
  };
  std::vector<RowsModel::Row> labels;
  const auto label = [&](const QString & kind, const QString & text, const QString & detail,
                         float x0, float y0, float x1, float y1, bool sel, bool hov) {
    labels.push_back({ kind, text, detail, x0, y0, x1 - x0, y1 - y0, sel, hov });
  };

  Box goal, pieces;
  for (size_t i = 0; i < m_scene.objects.size(); i++)
    (m_scene.objects[i].role == btui::SceneRole::Goal ? goal : pieces).add(m_frames[i]);
  // a stack's column, whose bracket spans it, is in the zone too
  for (const btui::SceneRun & r : m_scene.runs)
    if (r.stacked && !pieces.empty()) {
      pieces.x0 = std::min(pieces.x0, columnX(r, r.slotLeft, -1));
      pieces.x1 = std::max(pieces.x1, columnX(r, r.slotRight, +1));
    }
  if (!goal.empty())
    label(QStringLiteral("zone"), tr("RESULT"), tr("what the pieces must fill"),
          goal.x0 - padDp, goal.y0 - headingDp, goal.x1 + padDp, goal.y1 + captionDp + padDp / 2, false, false);
  if (!pieces.empty()) {
    const int n = m_scene.shapes, c = m_scene.copies, opt = m_scene.optional;
    QString detail = (n == 1 ? tr("1 shape") : tr("%1 shapes").arg(n)) + QStringLiteral(" · ")
                     + (c == 1 ? tr("1 copy") : tr("%1 copies").arg(c));
    if (opt > 0)
      detail += QLatin1Char(' ') + tr("(%1 optional)").arg(opt);
    label(QStringLiteral("zone"), tr("IN THIS PUZZLE"), detail,
          pieces.x0 - padDp, pieces.y0 - headingDp, pieces.x1 + padDp, pieces.y1 + bracketDp + padDp / 2, false, false);
  }

  // a group's members, row by row: one outline each
  std::map<std::pair<int, int>, Box> groups;
  for (const btui::SceneRun & r : m_scene.runs)
    if (r.group > 0)
      for (int i = r.first; i < r.first + r.count; i++)
        groups[{ r.group, r.row }].add(m_frames[size_t(i)]);
  for (const auto & [key, b] : groups)
    label(QStringLiteral("group"), tr("Group %1").arg(key.first), QString(),
          b.x0 - 3, b.y0 - 3, b.x1 + 3, b.y1 + bracketDp + 4, false, false);

  // the runs: a bracket under a shape's copies, and its name
  for (const btui::SceneRun & r : m_scene.runs) {
    if (r.count <= 0)
      continue;
    Box b;
    for (int i = r.first; i < r.first + r.count; i++)
      b.add(m_frames[size_t(i)]);
    if (r.stacked) {
      // a stack's bracket spans its column, every stack's as wide
      b.x0 = columnX(r, r.slotLeft, -1);
      b.x1 = columnX(r, r.slotRight, +1);
    }
    QString text, detail;
    if (r.stacked) {
      /* a stack shows its copies one behind the other: its count in words,
       * on a line of its own under its name (the room is stackNameDp) */
      text = shapeName(r.shape);
      detail = countWords(r.shape);
    } else if (r.continued)
      text = tr("%1 (continued)").arg(QString::fromStdString(btui::shapeId(r.shape)));
    else {
      const btui::PieceCount c = btui::pieceCount(p, m_puzzle->problem(), r.shape);
      text = name(r.shape) + QStringLiteral("  ")
             + (c.min == c.max ? tr("×%1").arg(c.max) : tr("×%1–%2").arg(c.min).arg(c.max));
    }
    label(r.stacked ? QStringLiteral("stack") : QStringLiteral("run"), text, detail, b.x0 + 8, b.y1 + 2, b.x1 - 8, b.y1 + 8,
          r.shape == selected, r.shape == hovered);
  }
  // what is drawn: the frames; a bracket with its name under it; a zone's or a
  // group's outline (its edges, not the inside) and heading
  std::vector<QRectF> content;
  for (size_t i = 0; i < m_frames.size(); i++) {
    const ObjectFrame & fr = m_frames[i];
    // a goal's name is under its frame
    const qreal caption = m_scene.objects[i].role == btui::SceneRole::Goal ? captionDp + 4 : 0;
    content.emplace_back(fr.x, fr.y, fr.size, fr.size + caption);
  }
  for (const RowsModel::Row & l : labels) {
    const QString kind = l[0].toString();
    const QRectF r(l[3].toReal(), l[4].toReal(), l[5].toReal(), l[6].toReal());
    if (kind == QLatin1String("run") || kind == QLatin1String("stack"))
      content.push_back(r.adjusted(-12, 0, 12, bracketDp - 6));
    else {
      constexpr qreal edge = 2;
      content.emplace_back(r.left(), r.top(), r.width(), headingDp);
      content.emplace_back(r.left(), r.bottom() - edge, r.width(), edge);
      content.emplace_back(r.left(), r.top(), edge, r.height());
      content.emplace_back(r.right() - edge, r.top(), edge, r.height());
    }
  }
  setContent(std::move(content));
  m_labels->setRows(std::move(labels));
}

int ViewportController::objectAt(float x, float y) const {
  for (size_t i = 0; i < m_frames.size(); i++) {
    const ObjectFrame & f = m_frames[i];
    if (x >= f.x && y >= f.y && x <= f.x + f.size && y <= f.y + f.size)
      return int(i);
  }
  return -1;
}

/* The Puzzle scene's objects turn in place: the one under the pointer follows
 * it, and from the empty canvas one of average size. */
float ViewportController::ballAt(float x, float y) const {
  if (!inPuzzle() || m_frames.empty())
    return SceneController::ballAt(x, y);
  float size = 0;
  if (const int hit = objectAt(x, y); hit >= 0) {
    size = m_frames[size_t(hit)].size;
  } else {
    for (const ObjectFrame & f : m_frames)
      size += f.size;
    size /= float(m_frames.size());
  }
  return btui::ballRadius(size / 2, m_camera.viewportWidth(), m_camera.viewportHeight());
}

/* From the editor's shape, which it reads from the puzzle as it is: on the
 * editor's layerChanged after an edit, m_shape may not be refreshed yet */
void ViewportController::updateSlab(void) {
  const btui::Plane plane = m_editor->planeValue();
  const voxel_c * s = m_editor->shape();
  m_hasSlab = s && btui::layerCount(*s, plane) > 0;
  m_layerPick.clear();
  m_layerPickDirty = true;
  if (m_hasSlab)
    m_hasSlab = guarded([&] {
      m_slab = btui::layerSlab(*s, plane, m_editor->layer());
      return true;
    });
}

bool ViewportController::slabShown(void) const {
  return m_display.slab && m_hasSlab && editorVisible();
}

// --- 3D editing (C06) ------------------------------------------------------------

btui::PickHit ViewportController::faceUnder(float x, float y) {
  if (m_meshDirty)
    buildMesh();           // pick against the shape as it is
  const voxel_c * s = m_editor->shape();
  if (!s || m_layout->workspace() != LayoutController::Entities)
    return {};
  if (m_pickDirty) {
    m_pickDirty = false;
    guarded([&] {
      m_pick = btui::buildPickMesh(*s);
      return true;
    });
  }
  const btui::Camera::Ray r = m_camera.rayAt(x, y);
  return btui::pick(m_pick, r.origin, r.dir);
}

btui::Target3d ViewportController::targetAt(float x, float y, Qt::KeyboardModifiers mods) {
  return targetAt(x, y, mods, faceUnder(x, y));
}

btui::Target3d ViewportController::targetAt(float x, float y, Qt::KeyboardModifiers mods, const btui::PickHit & face) {
  const voxel_c * s = m_editor->shape();
  const std::optional<btui::Tool> tool = m_editor->viewportAction(mods);
  if (!s || !tool || m_layout->workspace() != LayoutController::Entities)
    return {};
  const btui::Camera::Ray r = m_camera.rayAt(x, y);
  const bool shown = slabShown();
  if (shown && m_layerPickDirty) {
    m_layerPickDirty = false;
    guarded([&] {
      m_layerPick = btui::buildPickMesh(*btui::layerCells(*s, m_editor->planeValue(), m_editor->layer()));
      return true;
    });
  }
  const btui::PickHit slab = shown ? btui::pick(m_layerPick, r.origin, r.dir) : btui::PickHit{};
  return guarded([&] { return btui::target3d(*s, *tool, face, slab, shown); });
}

void ViewportController::pointerHover(float x, float y, Qt::KeyboardModifiers mods) {
  if (inPuzzle()) {
    // AC-C18-03: the result is no piece to pick; a copy lights up its shape's every copy
    const int hit = objectAt(x, y);
    const bool piece = hit >= 0 && m_scene.objects[size_t(hit)].role == btui::SceneRole::Piece;
    if (piece || m_hovering)
      m_puzzle->setHoveredPiece(piece ? m_scene.objects[size_t(hit)].shape : -1);
    m_hovering = piece;
    return;
  }
  m_hoverX = x;
  m_hoverY = y;
  if (navigating() || x < 0)
    return;
  /* the voxel under the pointer, whatever a click does there. Where a click
   * edits nothing no face is needed, and for cubes no pick mesh, which each
   * edit would have made anew */
  const voxel_c * s = m_editor->shape();
  std::optional<std::uint32_t> under;
  btui::Target3d t;
  if (s && !m_editor->viewportAction(mods) && s->getGridType()->getType() == gridType_c::GT_BRICKS) {
    const btui::Camera::Ray r = m_camera.rayAt(x, y);
    if (m_layout->workspace() == LayoutController::Entities)
      under = btui::cubeOnRay(*s, r.origin, r.dir);
  } else {
    const btui::PickHit face = faceUnder(x, y);
    t = targetAt(x, y, mods, face);
    if (face.hit)
      under = face.voxel;
  }
  std::optional<btui::Cell3> on;
  if (unsigned int vx = 0, vy = 0, vz = 0; s && under && s->indexToXYZ(*under, &vx, &vy, &vz))
    on = btui::Cell3{ int(vx), int(vy), int(vz) };
  m_editor->hover3d(t, mods, on);

  // the status bar names the target (C06; product decision 2026-10-27)
  const btui::PlaneAxes a = btui::planeAxes(m_editor->planeValue());
  QString text;
  switch (t.source) {
    case btui::TargetSource::Face:
      text = m_editor->cursorText(t.cell);
      break;
    case btui::TargetSource::Slab:
      text = tr("%1 · in the active layer (%2%3)").arg(m_editor->cursorText(t.cell))
                 .arg(QChar::fromLatin1(btui::axisLetter(a.layer))).arg(m_editor->layer());
      break;
    case btui::TargetSource::Origin:
      text = tr("%1 · the first voxel goes to the origin").arg(m_editor->cursorText(t.cell));
      break;
    case btui::TargetSource::Rejected:
      text = tr("Outside the grid: nothing to place here");
      break;
    case btui::TargetSource::None:
      // a click would edit nothing: where the voxel under the pointer is
      if (on)
        text = m_editor->cursorText(*on);
      break;
  }
  if (StatusController * st = m_editor->status())
    st->setCursorText(text);
}

void ViewportController::pointerLeave(void) {
  if (m_hovering) {
    m_hovering = false;
    m_puzzle->setHoveredPiece(-1);
  }
  m_hoverX = m_hoverY = -1;
  if (m_editor->over3d()) {
    m_editor->leave3d();
    if (StatusController * st = m_editor->status())
      st->setCursorText(QString());
  }
}

void ViewportController::navigationStarted(void) {
  // a drag navigates: no ghost while it lasts (C06 hover_preview)
  m_editor->leave3d();
}

void ViewportController::click(float x, float y, Qt::KeyboardModifiers mods) {
  if (inPuzzle()) {
    /* a piece selects; the result and the empty canvas select none
     * (AC-C18-03, and the deselect of product decision 2026-11-17) */
    const int hit = objectAt(x, y);
    const bool piece = hit >= 0 && m_scene.objects[size_t(hit)].role == btui::SceneRole::Piece;
    m_puzzle->selectPiece(piece ? m_scene.objects[size_t(hit)].shape : -1);
    return;
  }
  if (inSolver()) {
    // a look inside the assembly; its chip, or Show all, brings the piece back
    if (mods == Qt::ShiftModifier) {
      const btui::Camera::Ray r = m_camera.rayAt(x, y);
      m_solver->hidePieceAt(r.origin, r.dir);
    }
    return;
  }
  const btui::Target3d t = targetAt(x, y, mods);
  m_editor->click3d(t, mods);
  // the voxels changed under the pointer: what it now points at
  pointerHover(x, y, mods);
}

int ViewportController::editCursorTool(void) const {
  return m_editor->viewportActive() ? int(m_editor->toolInEffect()) : -1;
}

QColor ViewportController::editCursorColour(void) const {
  return m_editor->cursorColour();
}

SceneFrame ViewportController::frame(float devicePixelRatio) const {
  /* a mesh still queued is built now when asked for on this object's own
   * thread (an export, a test); the render thread draws the last one, and
   * the queued build's frameChanged brings the next frame */
  if (m_meshDirty && QThread::currentThread() == thread())
    const_cast<ViewportController *>(this)->buildMesh();
  SceneFrame f = baseFrame(devicePixelRatio);
  const Theme * t = Theme::instance();
  applyStyle(f, m_meshStyle);

  if (inPuzzle()) {
    f.mesh = m_puzzleMesh;
    f.meshRevision = m_meshRevision;
    f.anchored = true;
    return f;
  }

  if (inSolver()) {
    // nothing to draw is no mesh, as in the other workspaces; a scene of
    // wireframes alone is its outlines
    if (const btui::ShapeMesh * m = m_solver->sceneMesh(); m && (!m->empty() || !m->edges.empty()))
      f.mesh = m_solver->sceneMeshShared();
    // its own count, apart from the Entities and Puzzle meshes'
    f.meshRevision = (quint64(1) << 62) + m_solver->sceneRevision();
    addWire(f);
    return f;
  }

  // the Entities scene
  if (m_layout->workspace() != LayoutController::Entities || !m_shape || !t)
    return f;

  f.mesh = m_mesh;
  f.meshRevision = m_meshRevision;

  if (m_display.axes)
    btui::addAxes(f.lines, *m_shape, rgba(t->axisX()), rgba(t->axisY()), rgba(t->axisZ()), 2.5f);
  if (m_display.bounds)
    btui::addBoxEdges(f.lines, btui::gridBounds(*m_shape), rgba(t->line2()), 1.0f, 4.0f, 4.0f);

  // the slab and dimming only while the voxel editor shows the layer (C06)
  const btui::Plane plane = m_editor->planeValue();
  const int layer = m_editor->layer();
  if (editorVisible() && btui::layerCount(*m_shape, plane) > 0) {
    if (m_display.slab && m_hasSlab) {
      btui::addBoxFaces(f.overlayFaces, m_slab, rgba(t->accent(), 0.11f));
      btui::addBoxEdges(f.lines, m_slab, rgba(t->accent()), 1.8f);
    }
    if (m_display.dim) {
      f.dimAxis = btui::layerAxis(plane);
      f.dimLayer = float(layer);
    }
  }
  addGhosts(f);
  addTransformPreview(f);
  return f;
}

// --- Transform preview (C04) ---------------------------------------------------

void ViewportController::setTransformPreview(TransformPreview p) {
  m_transform = std::move(p);
  emit frameChanged();
}

void ViewportController::clearTransformPreview(void) {
  if (!m_transform)
    return;
  m_transform.reset();
  emit frameChanged();
}

void ViewportController::addTransformPreview(SceneFrame & f) const {
  const Theme * t = Theme::instance();
  if (!m_transform || !m_shape || !t)
    return;
  const TransformPreview & p = *m_transform;
  const QColor piece = ShapesModel::chipColor(m_shapeIndex);
  guarded([&] {
    btui::addResultGhost(f.ghostFaces, f.ghostLines, *m_shape, p.result.get(),
                         { rgba(piece, 0.5f), ghostOutline(*t, piece), 1.5f });
  });
  if (!p.hint)
    return;
  // legacy's colour: the axis the change mostly runs along
  const float ax = std::fabs(p.axis.x), ay = std::fabs(p.axis.y), az = std::fabs(p.axis.z);
  const QColor c = p.blocked ? t->danger() : ax >= ay && ax >= az ? t->axisX() : ay >= az ? t->axisY() : t->axisZ();
  const btui::Box g = btui::gridBounds(*m_shape);
  btui::addTransformHint(f.hintLines, (g.min + g.max) * 0.5f, btui::transformHintRadius(*m_shape), p.kind, p.axis,
                         p.angleDeg, rgba(c), 3.0f);
}

/* The editor's hover preview as ghosts (C06 "Ghost preview"): Fixed and
 * Variable place cubes in the drawing colour at 55 % outlined in accent,
 * dashed for Variable; a voxel they would change gets a faint dashed
 * "replace" overlay; Erase shows danger over the voxels, Paint the drawing
 * colour at 50 %. */
void ViewportController::addGhosts(SceneFrame & f) const {
  const Theme * t = Theme::instance();
  if (!m_shape || !t)
    return;
  // a Fixed or Variable press on a face whose far side is outside the grid:
  // the face outlined, dashed danger, and no ghost (C06)
  const btui::Target3d & target = m_editor->target3d();
  if (m_editor->over3d() && m_editor->viewportActive() && target.source == btui::TargetSource::Rejected)
    btui::addFaceOutline(f.ghostLines, m_pick, target.voxel, target.face,
                         { rgba(t->danger()), rgba(t->danger()), 2.5f, 5.0f, 4.0f });
  const std::vector<btui::GhostCell> ghosts = m_editor->preview();
  if (ghosts.empty())
    return;

  // the drawing colour: the edit cursor's (so the two never disagree about
  // a colour id), or Default's -- the shape's own
  QColor draw = m_editor->cursorColour();
  if (!draw.isValid())
    draw = ShapesModel::chipColor(m_shapeIndex);
  const bool variable = m_editor->toolInEffect() == EditorController::Variable;
  const btui::Rgba8 outline = ghostOutline(*t, draw);

  for (const btui::GhostKind kind : { btui::GhostKind::Place, btui::GhostKind::Replace, btui::GhostKind::Erase,
                                      btui::GhostKind::Paint }) {
    std::vector<std::array<int, 3>> cells;
    for (const btui::GhostCell & g : ghosts)
      if (g.kind == kind)
        cells.push_back({ g.cell.x, g.cell.y, g.cell.z });
    if (cells.empty())
      continue;
    btui::GhostStyle s;
    switch (kind) {
      case btui::GhostKind::Place:
        s = { rgba(draw, 0.55f), outline, 2.0f, variable ? 5.0f : 0.0f, variable ? 4.0f : 0.0f };
        break;
      case btui::GhostKind::Replace:
        s = { rgba(draw, 0.22f), outline, 1.5f, 5.0f, 4.0f };
        break;
      case btui::GhostKind::Erase:
        s = { rgba(t->danger(), 0.5f), rgba(t->danger()), 2.0f };
        break;
      case btui::GhostKind::Paint:
        s = { rgba(draw, 0.5f), outline, 2.0f };
        break;
    }
    guarded([&] { btui::addGhost(f.ghostFaces, f.ghostLines, *m_shape, cells, s); });
  }
}

// --- vector export -----------------------------------------------------------

QString ViewportController::vectorExtension(int format) {
  const auto f = btui::VectorFormat(std::clamp(format, 0, int(btui::VectorFormat::PGF)));
  const std::string_view e = btui::vectorExtension(f);
  return QString::fromLatin1(e.data(), qsizetype(e.size()));
}

bool ViewportController::exportVector(const QUrl & file, int format) const {
  if (format < 0 || format > int(btui::VectorFormat::PGF))
    return false;
  const QString path = localPath(file);
  if (path.isEmpty())
    return false;

  const SceneFrame f = frame(1);
  btui::VectorInput in;
  in.mesh = f.mesh.get();
  in.overlayFaces = &f.overlayFaces;
  in.lines = &f.lines;
  in.view = f.view;
  in.projection = f.projection;
  in.width = m_camera.viewportWidth();
  in.height = m_camera.viewportHeight();
  in.lighting = f.lighting;
  in.dimAxis = f.dimAxis;
  in.dimLayer = f.dimLayer;
  in.dimAlpha = f.dimAlpha;
  in.cullBackFaces = f.cullBackFaces;
  in.anchored = f.anchored;

  const std::string out = guarded([&] {
    return btui::writeVector(btui::projectScene(in), btui::VectorFormat(format),
                             QFileInfo(path).completeBaseName().toStdString());
  });
  if (out.empty())
    return false;
  QFile o(path);
  if (!o.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  return o.write(out.data(), qint64(out.size())) == qint64(out.size()) && o.flush();
}
