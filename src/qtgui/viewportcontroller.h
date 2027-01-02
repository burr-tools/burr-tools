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
#ifndef BTQT_VIEWPORTCONTROLLER_H
#define BTQT_VIEWPORTCONTROLLER_H

#include "documentcontroller.h"
#include "rowsmodel.h"
#include "scenecontroller.h"

#include "../uicore/puzzlescene.h"

#include "../uicore/scenemesh.h"
#include "../uicore/voxeledit.h"

#include <QColor>
#include <QRectF>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>
#include <vector>

class PuzzleController;
class SolverController;

class DocumentController;
class EditorController;
class LayoutController;
class SettingsController;
class ShapesModel;

/* The 3D view's state and behaviour (contract section 4, spec C06 / C13):
 * the camera, the navigation mode, the Display menu options, the scene of
 * the selected shape, and the active layer the slab shows.
 *
 * Pointer input arrives from the view item already in dp; the mouse mapping
 * is the spec's: left-drag does what the toolbar mode says, Shift+left-drag
 * the other thing, middle-drag always pans, the wheel always zooms, and a
 * press that moves less than 4 dp before release is a click, which never
 * navigates but edits: the quick tool the modifiers pick, or in Edit mode
 * the voxel editor's tool (C06 3D editing), at the target the pointer
 * picks (btui::target3d) -- a voxel's face, the active layer's slab, or in
 * an empty shape without the slab the origin.
 *
 * The plane and the active layer are the voxel editor's (EditorController);
 * the view draws them as its slab while the editor is on screen.
 */
class ViewportController : public SceneController {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App")

  Q_PROPERTY(QString navMode READ navMode WRITE setNavMode NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool displayAxes READ displayAxes WRITE setDisplayAxes NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool displayBounds READ displayBounds WRITE setDisplayBounds NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool displayLayerSlab READ displayLayerSlab WRITE setDisplayLayerSlab NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool displayDimOtherLayers READ displayDimOtherLayers WRITE setDisplayDimOtherLayers NOTIFY optionsChanged FINAL)
  Q_PROPERTY(QString projection READ projection WRITE setProjection NOTIFY optionsChanged FINAL)
  Q_PROPERTY(QString colourView READ colourView WRITE setColourView NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool editorVisible READ editorVisible NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool showViewCube READ showViewCube NOTIFY optionsChanged FINAL)
  Q_PROPERTY(bool hasShape READ hasShape NOTIFY sceneChanged FINAL)
  Q_PROPERTY(bool emptyShape READ emptyShape NOTIFY sceneChanged FINAL)
  Q_PROPERTY(QString shapeId READ shapeId NOTIFY sceneChanged FINAL)
  Q_PROPERTY(QString shapeLabel READ shapeLabel NOTIFY sceneChanged FINAL)
  Q_PROPERTY(QColor shapeColor READ shapeColor NOTIFY sceneChanged FINAL)
  // the text on that colour (the view tag): the shape list's choice, one rule
  Q_PROPERTY(QColor shapeTextColor READ shapeTextColor NOTIFY sceneChanged FINAL)
  // the Puzzle scene's objects, for their frames and captions (C18)
  Q_PROPERTY(RowsModel * sceneObjects READ sceneObjects CONSTANT FINAL)
  /* what the Puzzle scene names on screen, each a rectangle in dp: its two
   * zones with their headings, a bracket under each run of a shape's copies
   * with its name, an outline around each group's members */
  Q_PROPERTY(RowsModel * sceneLabels READ sceneLabels CONSTANT FINAL)
  // copies too many to draw (btui::maxSceneObjects)
  Q_PROPERTY(int sceneHidden READ sceneHidden NOTIFY sceneChanged FINAL)
  /* The hint's place on the view (dp, set by the card), and whether drawn
   * content reaches it: the shape's box in Entities; in Puzzle a frame, a
   * bracket and its name, a zone's or a group's outline or heading. The hint
   * steps aside while it does (user feedback 2026-11-28). */
  Q_PROPERTY(QRectF hintRect READ hintRect WRITE setHintRect NOTIFY hintCoveredChanged FINAL)
  /* dp of the view's top that its toolbar covers: the Puzzle scene
   * (btui::PuzzleLayout::topInsetDp) and the Solver's keep it free at the
   * fitted view; 0 where the toolbar hides itself */
  Q_PROPERTY(qreal topInset READ topInset WRITE setTopInset NOTIFY topInsetChanged FINAL)
  Q_PROPERTY(bool hintCovered READ hintCovered NOTIFY hintCoveredChanged FINAL)

public:

  ViewportController(SettingsController * settings, DocumentController * doc, ShapesModel * shapes,
                     LayoutController * layout, EditorController * editor, PuzzleController * puzzle,
                     SolverController * solver, QObject * parent = nullptr);

  /* the modes and options as words (btui/vocabulary.h), for QML */
  QString navMode(void) const;
  void setNavMode(const QString & m);
  bool displayAxes(void) const { return m_display.axes; }
  void setDisplayAxes(bool v);
  bool displayBounds(void) const { return m_display.bounds; }
  void setDisplayBounds(bool v);
  bool displayLayerSlab(void) const { return m_display.slab; }
  void setDisplayLayerSlab(bool v);
  bool displayDimOtherLayers(void) const { return m_display.dim; }
  void setDisplayDimOtherLayers(bool v);
  QString projection(void) const;
  void setProjection(const QString & p);
  QString colourView(void) const;
  void setColourView(const QString & v);
  btui::ColorMode colourViewValue(void) const;
  /* how the 3D views draw a shape of `p`: the style, the colour view, the
   * shapes' colours (Theme) and the puzzle's palette; `piece` is the caller's */
  /* `problem`: whose play and bevel the STL and Legacy styles draw (btui::drawnRotationModel);
   * none for a shape alone, as in the Entities view (D5) */
  static btui::MeshOptions meshOptions(const puzzle_c & p, btui::VoxelStyle style, btui::ColorMode colours,
                                       int problem = -1);
  bool editorVisible(void) const;
  bool showViewCube(void) const;
  bool hasShape(void) const { return m_shape != nullptr; }
  bool emptyShape(void) const { return m_shape && m_mesh && m_mesh->empty(); }
  /* the selected shape's mesh is built (a change schedules the build) */
  bool meshReady(void) const { return !m_meshDirty && (!m_shape || m_mesh); }
  QString shapeId(void) const;
  QString shapeLabel(void) const;
  QColor shapeColor(void) const;
  QColor shapeTextColor(void) const;
  RowsModel * sceneObjects(void) const { return m_objects; }
  RowsModel * sceneLabels(void) const { return m_labels; }
  int sceneHidden(void) const { return m_scene.hidden; }
  QRectF hintRect(void) const { return m_hintRect; }
  qreal topInset(void) const { return m_topInset; }
  void setTopInset(qreal dp);
  void setHintRect(const QRectF & r);
  bool hintCovered(void) const { return m_hintCovered; }

  /* Export ▸ Vector Image: write the view as it is now to file in the
   * format btui::VectorFormat names (0 PS, 1 EPS, 2 TeX, 3 PDF, 4 SVG,
   * 5 PGF). False when the file could not be written. */
  Q_INVOKABLE bool exportVector(const QUrl & file, int format) const;
  /* the extension of a format, without the dot */
  Q_INVOKABLE static QString vectorExtension(int format);

  // --- rendering -----------------------------------------------------------

  /* the frame to draw now; colours come from the theme */
  SceneFrame frame(float devicePixelRatio) const override;

  // --- 3D editing (C06) ------------------------------------------------------

  void pointerHover(float x, float y, Qt::KeyboardModifiers mods) override;
  /* the Puzzle scene's stacks take the columns that suit the new size
   * (btui::stackColumns): rebuilt when that changes */
  void setViewportSize(float w, float h) override;
  void pointerLeave(void) override;
  int editCursorTool(void) const override;
  QColor editCursorColour(void) const override;
  /* where a click at (x, y) with these modifiers would act */
  btui::Target3d targetAt(float x, float y, Qt::KeyboardModifiers mods);

  // --- Transform preview (C04) -------------------------------------------------

  /* A Transform button under the pointer or focus (InspectorController):
   * the shape as the task leaves it, as a ghost in the shape's colour at
   * 50 %, and the hint -- an arc about a rotation's axis, a double arrow
   * along a mirror's normal, an arrow along a nudge -- in the colour of the
   * axis it mostly runs along, danger when the task is blocked (no ghost
   * then). Shown until cleared. */
  struct TransformPreview {
    std::shared_ptr<const voxel_c> result;   ///< null: blocked, or nothing to show
    bool hint = false;
    btui::TransformHint kind = btui::TransformHint::Rotate;
    btui::Vec3 axis{ 0, 0, 1 };
    float angleDeg = 0;
    bool blocked = false;
  };
  void setTransformPreview(TransformPreview p);
  void clearTransformPreview(void);
  bool transformPreviewShown(void) const { return m_transform.has_value(); }

signals:

  void optionsChanged(void);
  void sceneChanged(void);
  void hintCoveredChanged(void);
  void topInsetChanged(void);

private:

  /* the face of the selected shape under (x, y), its pick mesh made when an edit left it stale */
  btui::PickHit faceUnder(float x, float y);
  btui::Target3d targetAt(float x, float y, Qt::KeyboardModifiers mods, const btui::PickHit & face);

  void refreshShape(void);
  void edited(DocumentController::Change change);
  void scheduleMesh(void);
  void buildMesh(void);
  /* the Puzzle scene (C18): its mesh, and the objects' frames on screen */
  void buildPuzzleMesh(void);
  void frameSolver(void);
  /* a shape's name ("S2 · Label") and its count in words ("Fixed 3 copies"):
   * a stack's two lines */
  QString shapeName(int shape) const;
  QString countWords(int shape) const;
  void updateObjects(void);
  void setContent(std::vector<QRectF> rects);
  void updateHintCovered(void);
  bool inPuzzle(void) const;
  /* the Solver scene (C21): the solver's mesh and its wireframe lines */
  bool inSolver(void) const;
  void addWire(SceneFrame & f) const;
  /* the object whose frame holds the point, -1 for none */
  int objectAt(float x, float y) const;
  void readDisplay(void);
  void setDisplay(const char * key, bool & option, bool v);
  void addGhosts(SceneFrame & f) const;
  void addTransformPreview(SceneFrame & f) const;
  void updateSlab(void);
  void click(float x, float y, Qt::KeyboardModifiers mods);
  void navigationStarted(void) override;
  float ballAt(float x, float y) const override;
  /* the slab is drawn: its option on and the voxel editor on screen */
  bool slabShown(void) const;

  DocumentController * m_doc;
  ShapesModel * m_shapes;
  LayoutController * m_layout;
  EditorController * m_editor;
  PuzzleController * m_puzzle;
  SolverController * m_solver;
  quint64 m_solverFraming = 0;     ///< the solver scene the camera last framed

  btui::PuzzleScene m_scene;       ///< without its mesh, which is m_puzzleMesh
  std::shared_ptr<const btui::ShapeMesh> m_puzzleMesh;
  RowsModel * m_objects;
  RowsModel * m_labels;
  struct ObjectFrame { float x, y, size; };
  std::vector<ObjectFrame> m_frames;   ///< on screen, an object's each
  bool m_hovering = false;         ///< the pointer over the scene set PuzzleController::hoveredPiece
  int m_workspace = -1;            ///< the workspace the mesh is for

  const voxel_c * m_shape = nullptr;
  int m_shapeIndex = -1;
  std::shared_ptr<const btui::ShapeMesh> m_mesh;
  btui::MeshPool m_meshPool;
  std::vector<QRectF> m_content;   ///< what is drawn on the view, in dp (hintCovered)
  QRectF m_hintRect;
  qreal m_topInset = 0;
  bool m_hintCovered = false;
  quint64 m_meshRevision = 0;
  btui::VoxelStyle m_meshStyle = btui::VoxelStyle::Flat;   ///< the voxel style m_mesh was built in
  bool m_meshDirty = false;        ///< m_mesh is not the selected shape's as it is now
  bool m_meshQueued = false;       ///< a buildMesh() is posted
  /* the layer slab of the shape as m_mesh shows it, the editor's plane and
   * layer: measured from the layer's cells (btui::layerSlab), so kept, not
   * measured every frame */
  btui::Box m_slab{};
  bool m_hasSlab = false;
  /* what the pointer is picked against: the shape's voxels (with the mesh)
   * and the active layer's cells (with the slab) */
  std::vector<btui::PickTriangle> m_pick;
  bool m_pickDirty = false;        ///< m_pick is not the mesh's shape's: made on the next pick
  std::vector<btui::PickTriangle> m_layerPick;
  bool m_layerPickDirty = true;    ///< made on the first pick that needs it, not per layer step
  float m_hoverX = -1, m_hoverY = -1;
  std::optional<TransformPreview> m_transform;

  /* the persisted Display options, kept here for frame() (readDisplay) */
  struct Display {
    bool axes = true, bounds = true, slab = true, dim = false;
  } m_display;
};

#endif
