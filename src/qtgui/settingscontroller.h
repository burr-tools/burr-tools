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
#ifndef BTQT_SETTINGSCONTROLLER_H
#define BTQT_SETTINGSCONTROLLER_H

#include "../uicore/settingsstore.h"
#include "../uicore/vocabulary.h"

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

/* The persisted settings (spec C12 catalogue) and the UI state the spec
 * says to persist (layout collapse, display options), all in the new GUI's
 * own file, .burrtools-qt.rc (see btui::SettingsStore for why it is not the
 * legacy file).
 *
 * On the very first start -- when that file does not exist -- the user's
 * choices are taken over from the legacy .burrtools.rc, which is only ever
 * read. Every change is written straight away; there is no Apply.
 */
class SettingsController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App")

  Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY changed FINAL)
  Q_PROPERTY(QString density READ density WRITE setDensity NOTIFY changed FINAL)
  Q_PROPERTY(bool tooltips READ tooltips WRITE setTooltips NOTIFY changed FINAL)
  /* the window-wide one-character shortcuts (O, P, F, E, 1-4): WCAG 2.1.4
   * lets a user who types by voice or one finger turn them off */
  Q_PROPERTY(bool singleKeyShortcuts READ singleKeyShortcuts WRITE setSingleKeyShortcuts NOTIFY changed FINAL)
  /* the voxel editor's Area mode (legacy "rubberband"; EditorController) */
  Q_PROPERTY(bool areaMode READ areaMode WRITE setAreaMode NOTIFY changed FINAL)
  // Help > Check for updates, at launch too (at most daily; legacy checkForUpdates)
  Q_PROPERTY(bool checkForUpdates READ checkForUpdates WRITE setCheckForUpdates NOTIFY changed FINAL)
  /* puzzle files open with this program and have its document icon
   * (filetype.h). Kept by the system, not in the settings file, and no reset
   * touches it; `...Offered` is false where the app bundle sees to it */
  Q_PROPERTY(bool openPuzzleFiles READ openPuzzleFiles WRITE setOpenPuzzleFiles NOTIFY changed FINAL)
  Q_PROPERTY(bool openPuzzleFilesOffered READ openPuzzleFilesOffered CONSTANT FINAL)
  Q_PROPERTY(bool showViewCube READ showViewCube WRITE setShowViewCube NOTIFY changed FINAL)
  Q_PROPERTY(bool reverseScroll READ reverseScroll WRITE setReverseScroll NOTIFY changed FINAL)
  Q_PROPERTY(QString rotationMethod READ rotationMethod WRITE setRotationMethod NOTIFY changed FINAL)
  /* "legacy" (the default: bevelled voxels in a light / dark checker),
   * "flat" (the redesign's outlined faces) or "stl" (the STL export's
   * chamfered look); legacy's renderstyle */
  Q_PROPERTY(QString voxelStyle READ voxelStyle WRITE setVoxelStyle NOTIFY changed FINAL)
  /* Display ▸ Real edges only, offered with the flat style: outlines where
   * the shape has an edge, none between voxels of one flat face */
  Q_PROPERTY(bool edgesOnly READ edgesOnly WRITE setEdgesOnly NOTIFY changed FINAL)
  Q_PROPERTY(QString shapeColours READ shapeColours WRITE setShapeColours NOTIFY changed FINAL)
  // the 3D view's multisampling: "off", "2x", "4x" (default) or "8x"
  Q_PROPERTY(QString antialiasing READ antialiasing WRITE setAntialiasing NOTIFY changed FINAL)
  /* View > Show menu bar; off puts the menus behind the rail's menu button.
   * Window state, not a C12 setting: no reset touches it */
  Q_PROPERTY(bool showMenuBar READ showMenuBar WRITE setShowMenuBar NOTIFY changed FINAL)
  Q_PROPERTY(int undoDepth READ undoDepth WRITE setUndoDepth NOTIFY changed FINAL)
  Q_PROPERTY(int workerThreads READ workerThreads WRITE setWorkerThreads NOTIFY changed FINAL)
  Q_PROPERTY(int maxWorkerThreads READ maxWorkerThreads CONSTANT FINAL)

public:

  /* file: the settings file to use; legacyFile: the legacy settings to seed
   * it from when it does not exist yet. Both default to the locations the
   * two GUIs really use; tests pass their own.
   */
  explicit SettingsController(const QString & file = QString(), const QString & legacyFile = QString(), QObject * parent = nullptr);
  ~SettingsController() override;

  /* Write a pending change now. Changes reach the file half a second after
   * the last of a burst (a slider dragged, a row of switches), and at the
   * latest when the program quits or this object goes. */
  void flush(void);

  static QString defaultFile(void);
  /* the settings file in use (BURRTOOLS_QT_SETTINGS or the default);
   * caches that belong to it are kept beside it */
  QString file(void) const;
  static QString defaultLegacyFile(void);

  /* the typed values of the word settings (btui/vocabulary.h); the
   * QString properties are their words, for QML */
  btui::ThemeChoice themeValue(void) const;
  btui::Density densityValue(void) const;
  btui::Camera::RotationMethod rotationMethodValue(void) const;
  /* the style to draw in: voxelStyle, Edges for flat with edgesOnly */
  btui::VoxelStyle voxelStyleValue(void) const;
  btui::ShapePalette shapeColoursValue(void) const;
  btui::Antialiasing antialiasingValue(void) const;
  /* Display ▸ Voxel colour (C06), the Entities and Solver views': set by the
   * Display menu (ViewportController::colourView), told by colourViewChanged */
  btui::ColorMode colourViewValue(void) const;
  void setColourViewValue(btui::ColorMode v);

  QString theme(void) const;
  void setTheme(const QString & v);
  QString density(void) const;
  void setDensity(const QString & v);
  bool tooltips(void) const;
  bool singleKeyShortcuts(void) const;
  void setSingleKeyShortcuts(bool v);
  bool areaMode(void) const;
  void setAreaMode(bool v);
  void setTooltips(bool v);
  bool checkForUpdates(void) const;
  void setCheckForUpdates(bool v);
  bool openPuzzleFiles(void) const;
  void setOpenPuzzleFiles(bool v);
  bool openPuzzleFilesOffered(void) const;
  long long updateLastCheck(void) const;
  void setUpdateLastCheck(long long epochSeconds);
  int updateSkippedVersion(void) const;
  void setUpdateSkippedVersion(int packed);
  bool showViewCube(void) const;
  void setShowViewCube(bool v);
  bool reverseScroll(void) const;
  void setReverseScroll(bool v);
  QString rotationMethod(void) const;
  void setRotationMethod(const QString & v);
  QString voxelStyle(void) const;
  void setVoxelStyle(const QString & v);
  QString shapeColours(void) const;
  void setShapeColours(const QString & v);
  QString antialiasing(void) const;
  void setAntialiasing(const QString & v);
  /* the samples per pixel antialiasing asks for: 1, 2, 4 or 8 */
  int antialiasingSamples(void) const;
  bool edgesOnly(void) const;
  void setEdgesOnly(bool v);
  bool showMenuBar(void) const;
  void setShowMenuBar(bool v);
  int undoDepth(void) const;
  void setUndoDepth(int v);
  int workerThreads(void) const;
  void setWorkerThreads(int v);
  int maxWorkerThreads(void) const;

  /* The undo depths the dropdown offers (C12): 25 50 100 200 500. Any other
   * value snaps to the nearest of these.
   */
  static int snapUndoDepth(long long v);

  /* Generic access for the UI state other controllers persist (layout,
   * display options). Keys are dotted names.
   */
  bool boolValue(const QString & key, bool def) const;
  void setBoolValue(const QString & key, bool v);
  QString stringValue(const QString & key, const QString & def) const;
  void setStringValue(const QString & key, const QString & v);

  /* Settings ▸ Reset section / Restore all defaults. page is "general",
   * "view3d" or "performance".
   */
  Q_INVOKABLE void resetSection(const QString & page);

  /* The main window's place, as legacy's windowpos* keys kept it: { x, y,
   * width, height, maximized }, or an empty map before the first save. */
  Q_INVOKABLE QVariantMap windowGeometry(void) const;
  Q_INVOKABLE void saveWindowGeometry(int x, int y, int width, int height, bool maximized);
  Q_INVOKABLE void restoreAllDefaults(void);

  const btui::SettingsStore & store(void) const { return m_store; }

signals:

  void changed(void);
  void colourViewChanged(void);
  /* what a setting could not do by itself, for the message dialog */
  void messageRequested(const QString & title, const QString & text);

private:

  void seedFromLegacy(const QString & legacyFile);
  void write(void);
  void save(void);
  void applyToTheme(void);
  btui::VoxelStyle voxelStyleChoice(void) const;
  template <class E, std::size_t N>
  E wordSetting(const char * key, const btui::Vocabulary<E, N> & v, E def) const;
  /* false when the value is already set */
  template <class E, std::size_t N>
  bool setWordSetting(const char * key, const btui::Vocabulary<E, N> & v, E def, E value);

  btui::SettingsStore m_store;
  QTimer m_saveTimer;              ///< runs while a change waits to be written
  bool m_unreadable = false;       ///< the file exists but could not be read: never written
};

#endif
