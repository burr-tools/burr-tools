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
#ifndef BTQT_THEME_H
#define BTQT_THEME_H

#include "../uicore/shapecolours.h"

#include <QColor>
#include <QHash>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

/* Every design token the QML uses (foundations/design-tokens.json and
 * foundations/density.md), for the active theme and density.
 *
 * The tokens are read from the JSON file compiled into the resources, so the
 * file stays their single source. QML never writes a literal colour or size;
 * it binds to these properties, which all notify through one signal, so
 * switching theme or density re-styles every control at once.
 *
 * mode is "light", "dark" or "system"; with "system" the theme follows the
 * operating system's colour scheme live and falls back to light when the
 * platform does not report one (spec C12, AC-C12-08).
 */
class Theme : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_SINGLETON

  Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed FINAL)
  Q_PROPERTY(QString density READ density WRITE setDensity NOTIFY changed FINAL)
  Q_PROPERTY(bool dark READ dark NOTIFY changed FINAL)
  Q_PROPERTY(bool minimal READ minimal NOTIFY changed FINAL)
  Q_PROPERTY(QString glyphFolder READ glyphFolder NOTIFY changed FINAL)

  // colours (design-tokens.md section 1)
  Q_PROPERTY(QColor outer READ outer NOTIFY changed FINAL)
  Q_PROPERTY(QColor bg READ bg NOTIFY changed FINAL)
  Q_PROPERTY(QColor panel READ panel NOTIFY changed FINAL)
  Q_PROPERTY(QColor panel2 READ panel2 NOTIFY changed FINAL)
  Q_PROPERTY(QColor line READ line NOTIFY changed FINAL)
  Q_PROPERTY(QColor line2 READ line2 NOTIFY changed FINAL)
  Q_PROPERTY(QColor text READ text NOTIFY changed FINAL)
  Q_PROPERTY(QColor muted READ muted NOTIFY changed FINAL)
  Q_PROPERTY(QColor accent READ accent NOTIFY changed FINAL)
  Q_PROPERTY(QColor accentSoft READ accentSoft NOTIFY changed FINAL)
  // text and marks on the accent, 4.5:1 in both themes
  Q_PROPERTY(QColor onAccent READ onAccent NOTIFY changed FINAL)
  // the edge of a control that has no other shape: 3:1 on the panels (WCAG 1.4.11)
  Q_PROPERTY(QColor controlLine READ controlLine NOTIFY changed FINAL)
  Q_PROPERTY(QColor accentEdge READ accentEdge NOTIFY changed FINAL)
  Q_PROPERTY(QColor canvas READ canvas NOTIFY changed FINAL)
  Q_PROPERTY(QColor axisX READ axisX NOTIFY changed FINAL)
  Q_PROPERTY(QColor axisY READ axisY NOTIFY changed FINAL)
  Q_PROPERTY(QColor axisZ READ axisZ NOTIFY changed FINAL)
  Q_PROPERTY(QColor danger READ danger NOTIFY changed FINAL)
  // text on danger (a Delete button), 4.5:1 in both themes
  Q_PROPERTY(QColor onDanger READ onDanger NOTIFY changed FINAL)
  Q_PROPERTY(QColor dangerSoft READ dangerSoft NOTIFY changed FINAL)
  /* danger as text (a menu's Delete, an error): >= 4.5:1 on panel, panel2 and canvas */
  Q_PROPERTY(QColor dangerText READ dangerText NOTIFY changed FINAL)
  /* a good and a doubtful state, as text and icon on panel: >= 4.5:1 */
  Q_PROPERTY(QColor ok READ ok NOTIFY changed FINAL)
  Q_PROPERTY(QColor warn READ warn NOTIFY changed FINAL)
  Q_PROPERTY(QColor scrim READ scrim NOTIFY changed FINAL)

  // type scale (design-tokens.md section 2), in dp
  Q_PROPERTY(double fontDialogTitle READ fontDialogTitle CONSTANT FINAL)
  Q_PROPERTY(double fontBody READ fontBody CONSTANT FINAL)
  Q_PROPERTY(double fontActionTitle READ fontActionTitle CONSTANT FINAL)
  Q_PROPERTY(double fontSecondary READ fontSecondary CONSTANT FINAL)
  Q_PROPERTY(double fontMicro READ fontMicro CONSTANT FINAL)
  Q_PROPERTY(double fontCaption READ fontCaption CONSTANT FINAL)
  Q_PROPERTY(double fontKeyBadge READ fontKeyBadge CONSTANT FINAL)
  Q_PROPERTY(QString monoFamily READ monoFamily CONSTANT FINAL)

  // radii (section 3)
  Q_PROPERTY(double radiusChip READ radiusChip CONSTANT FINAL)
  Q_PROPERTY(double radiusControl READ radiusControl CONSTANT FINAL)
  Q_PROPERTY(double radiusPopup READ radiusPopup CONSTANT FINAL)
  Q_PROPERTY(double radiusDialog READ radiusDialog CONSTANT FINAL)

  // geometry of the active density (density.md section 1)
  Q_PROPERTY(double topBar READ topBar NOTIFY changed FINAL)
  Q_PROPERTY(double statusBar READ statusBar NOTIFY changed FINAL)
  Q_PROPERTY(double workspaceRail READ workspaceRail NOTIFY changed FINAL)
  Q_PROPERTY(double collapsedRail READ collapsedRail NOTIFY changed FINAL)
  Q_PROPERTY(double bodyPadding READ bodyPadding NOTIFY changed FINAL)
  Q_PROPERTY(double cardGap READ cardGap NOTIFY changed FINAL)
  Q_PROPERTY(double cardRadius READ cardRadius NOTIFY changed FINAL)
  Q_PROPERTY(double cardHeader READ cardHeader NOTIFY changed FINAL)
  Q_PROPERTY(double listRow READ listRow NOTIFY changed FINAL)
  Q_PROPERTY(double button READ button NOTIFY changed FINAL)
  Q_PROPERTY(double toolbarButtonWidth READ toolbarButtonWidth NOTIFY changed FINAL)
  Q_PROPERTY(double toolbarButtonHeight READ toolbarButtonHeight NOTIFY changed FINAL)
  Q_PROPERTY(double stepper READ stepper NOTIFY changed FINAL)
  Q_PROPERTY(double segmentedButton READ segmentedButton NOTIFY changed FINAL)
  Q_PROPERTY(double statusBarFont READ statusBarFont NOTIFY changed FINAL)
  // the Voxel editor (C07, C08, C09)
  Q_PROPERTY(double toolStrip READ toolStrip NOTIFY changed FINAL)
  Q_PROPERTY(double mirrorSpan READ mirrorSpan NOTIFY changed FINAL)
  Q_PROPERTY(double planeWidth READ planeWidth NOTIFY changed FINAL)
  Q_PROPERTY(double planeHeight READ planeHeight NOTIFY changed FINAL)
  Q_PROPERTY(double layerStrip READ layerStrip NOTIFY changed FINAL)
  Q_PROPERTY(double puzzleTileWidth READ puzzleTileWidth NOTIFY changed FINAL)
  Q_PROPERTY(double puzzleTileHeight READ puzzleTileHeight NOTIFY changed FINAL)
  Q_PROPERTY(double libraryChip READ libraryChip NOTIFY changed FINAL)
  Q_PROPERTY(double solverListRow READ solverListRow NOTIFY changed FINAL)
  // the disassembly player floating over the Solver's 3D view: its height, its widest
  Q_PROPERTY(double player READ player NOTIFY changed FINAL)
  Q_PROPERTY(double playerWidth READ playerWidth NOTIFY changed FINAL)
  // the right card's edge while it can be dragged wider: where the pointer takes it, the line drawn
  Q_PROPERTY(double cardEdgeHit READ cardEdgeHit NOTIFY changed FINAL)
  Q_PROPERTY(double cardEdgeLine READ cardEdgeLine NOTIFY changed FINAL)
  Q_PROPERTY(double pieceChip READ pieceChip NOTIFY changed FINAL)
  // a row of the Movements explorer's tree (C19 §5)
  Q_PROPERTY(double logRow READ logRow NOTIFY changed FINAL)
  Q_PROPERTY(double logHeight READ logHeight NOTIFY changed FINAL)
  Q_PROPERTY(double logMinHeight READ logMinHeight NOTIFY changed FINAL)
  Q_PROPERTY(double logDetails READ logDetails NOTIFY changed FINAL)
  Q_PROPERTY(double movementRow READ movementRow NOTIFY changed FINAL)
  Q_PROPERTY(double solverColNumber READ solverColNumber NOTIFY changed FINAL)
  Q_PROPERTY(double solverColMoves READ solverColMoves NOTIFY changed FINAL)
  Q_PROPERTY(double solverColPieces READ solverColPieces NOTIFY changed FINAL)
  Q_PROPERTY(double solverColDa READ solverColDa NOTIFY changed FINAL)
  Q_PROPERTY(double solverSectionV READ solverSectionV NOTIFY changed FINAL)
  Q_PROPERTY(double solverSectionH READ solverSectionH NOTIFY changed FINAL)
  Q_PROPERTY(double layerChipWidth READ layerChipWidth NOTIFY changed FINAL)
  Q_PROPERTY(double layerChipHeight READ layerChipHeight NOTIFY changed FINAL)
  Q_PROPERTY(double drawSwatch READ drawSwatch NOTIFY changed FINAL)
  // the inspector (C03, C04, C05)
  Q_PROPERTY(double accordionHeader READ accordionHeader NOTIFY changed FINAL)
  Q_PROPERTY(double transformButton READ transformButton NOTIFY changed FINAL)
  Q_PROPERTY(double actionButtonMin READ actionButtonMin NOTIFY changed FINAL)
  Q_PROPERTY(double actionButton READ actionButton NOTIFY changed FINAL)
  // Minimal's auto-hiding 3D toolbar (density.md section 3); 0 in Standard: always shown
  Q_PROPERTY(double toolbarRevealZone READ toolbarRevealZone NOTIFY changed FINAL)
  Q_PROPERTY(int toolbarHideDelay READ toolbarHideDelay NOTIFY changed FINAL)
  Q_PROPERTY(int toolbarFade READ toolbarFade NOTIFY changed FINAL)

  /* motion (section 6), in ms; all 0 while the system asks for reduced
   * motion (section 6: "Respect OS reduce motion by setting durations to 0") */
  Q_PROPERTY(bool reducedMotion READ reducedMotion NOTIFY changed FINAL)
  Q_PROPERTY(int durCollapse READ durCollapse NOTIFY changed FINAL)
  Q_PROPERTY(int durChevron READ durChevron NOTIFY changed FINAL)
  /* list rows making room for a dragged one (the Shapes list) */
  Q_PROPERTY(int durReorder READ durReorder NOTIFY changed FINAL)
  /* a switch's knob and track */
  Q_PROPERTY(int durSwitch READ durSwitch NOTIFY changed FINAL)
  Q_PROPERTY(int durFlash READ durFlash CONSTANT FINAL)
  Q_PROPERTY(int tooltipDelay READ tooltipDelay CONSTANT FINAL)

public:

  /* not default-constructible, so QML uses create() and shares this
   * instance rather than making its own (see App) */
  explicit Theme(QObject * parent);
  ~Theme() override;

  /* The one instance the application uses; QML's singleton factory hands
   * this out so QML and C++ see the same object.
   */
  static Theme * instance(void);
  static Theme * create(QQmlEngine *, QJSEngine *);

  const QString & mode(void) const { return m_mode; }
  void setMode(const QString & m);
  QString density(void) const { return m_minimal ? QStringLiteral("minimal") : QStringLiteral("standard"); }
  void setDensity(const QString & d);
  bool dark(void) const { return m_dark; }
  /* Settings ▸ Shape colours */
  void setShapePalette(btui::ShapePalette p);
  /* what a shape is shown in: the table's colours without a Theme (a test) */
  static btui::ShapeColours shapeColours(void);

  /* What the theme asks the platform for, so its own drawing (title bar,
   * native dialogs) matches: Light or Dark when forced, Unknown -- the
   * operating system decides -- for System. */
  Qt::ColorScheme requestedColorScheme(void) const;

  /* The operating system's light/dark choice, as the platform reports it;
   * System mode follows it. Connected to QStyleHints; tests call it to stand
   * in for an operating system that changes its mind. */
  void setSystemColorScheme(Qt::ColorScheme s);
  Qt::ColorScheme systemColorScheme(void) const { return m_systemScheme; }
  bool minimal(void) const { return m_minimal; }
  QString glyphFolder(void) const { return m_dark ? QStringLiteral("dark") : QStringLiteral("light"); }

  QColor outer(void) const { return col("outer"); }
  QColor bg(void) const { return col("bg"); }
  QColor panel(void) const { return col("panel"); }
  QColor panel2(void) const { return col("panel2"); }
  QColor line(void) const { return col("line"); }
  QColor line2(void) const { return col("line2"); }
  QColor text(void) const { return col("text"); }
  QColor muted(void) const { return col("muted"); }
  QColor accent(void) const { return col("accent"); }
  QColor accentSoft(void) const { return col("accentSoft"); }
  QColor onAccent(void) const { return col("onAccent"); }
  QColor controlLine(void) const { return col("controlLine"); }
  /* the accent at 35 %: the faint edge round a selected row */
  QColor accentEdge(void) const { QColor c = accent(); c.setAlphaF(0.35f); return c; }
  QColor canvas(void) const { return col("canvas"); }
  QColor axisX(void) const { return col("axisX"); }
  QColor axisY(void) const { return col("axisY"); }
  QColor axisZ(void) const { return col("axisZ"); }
  QColor danger(void) const { return col("danger"); }
  QColor onDanger(void) const { return col("onDanger"); }
  QColor dangerSoft(void) const { return col("dangerSoft"); }
  QColor dangerText(void) const { return col("dangerText"); }
  QColor ok(void) const { return col("ok"); }
  QColor warn(void) const { return col("warn"); }
  QColor scrim(void) const { return col("scrim"); }

  qreal fontDialogTitle(void) const { return num("font.size.dialogTitle"); }
  qreal fontBody(void) const { return num("font.size.body"); }
  qreal fontActionTitle(void) const { return num("font.size.actionTitle"); }
  qreal fontSecondary(void) const { return num("font.size.secondary"); }
  qreal fontMicro(void) const { return num("font.size.micro"); }
  qreal fontCaption(void) const { return num("font.size.glyphCaption"); }
  qreal fontKeyBadge(void) const { return num("font.size.keyBadge"); }
  /* The monospace family of design-tokens' font.mono stack (key badges). */
  QString monoFamily(void) const;
  /* The body font stack of design-tokens §2 as Qt family names, in order:
   * the system UI font for CSS's -apple-system on macOS only, and no
   * generic "sans-serif" -- Qt falls back by itself. */
  QStringList fontFamilies(void) const;

  qreal radiusChip(void) const { return num("radius.chip"); }
  qreal radiusControl(void) const { return num("radius.control"); }
  qreal radiusPopup(void) const { return num("radius.popup"); }
  qreal radiusDialog(void) const { return num("radius.dialog"); }

  qreal topBar(void) const { return dens("topBar"); }
  qreal statusBar(void) const { return dens("statusBar"); }
  qreal workspaceRail(void) const { return dens("workspaceRail"); }
  qreal collapsedRail(void) const { return dens("collapsedRail"); }
  qreal bodyPadding(void) const { return dens("bodyPadding"); }
  qreal cardGap(void) const { return dens("cardGap"); }
  qreal cardRadius(void) const { return dens("cardRadius"); }
  qreal cardHeader(void) const { return dens("cardHeader"); }
  qreal listRow(void) const { return dens("listRow"); }
  qreal button(void) const { return dens("button"); }
  qreal toolbarButtonWidth(void) const { return dens("toolbarButton.0"); }
  qreal toolbarButtonHeight(void) const { return dens("toolbarButton.1"); }
  qreal stepper(void) const { return dens("stepper"); }
  qreal segmentedButton(void) const { return dens("segmentedButton"); }
  qreal statusBarFont(void) const { return dens("statusBarFont"); }
  qreal toolStrip(void) const { return dens("toolStrip"); }
  qreal mirrorSpan(void) const { return dens("mirrorSpan"); }
  qreal planeWidth(void) const { return dens("plane.0"); }
  qreal planeHeight(void) const { return dens("plane.1"); }
  qreal layerStrip(void) const { return dens("layerStrip"); }
  qreal puzzleTileWidth(void) const { return dens("puzzleTile.0"); }
  qreal puzzleTileHeight(void) const { return dens("puzzleTile.1"); }
  qreal libraryChip(void) const { return dens("libraryChip"); }
  qreal solverListRow(void) const { return dens("solverListRow"); }
  qreal player(void) const { return dens("player"); }
  qreal playerWidth(void) const { return dens("playerWidth"); }
  qreal cardEdgeHit(void) const { return dens("cardEdge.0"); }
  qreal cardEdgeLine(void) const { return dens("cardEdge.1"); }
  qreal pieceChip(void) const { return dens("pieceChip"); }
  qreal movementRow(void) const { return dens("movementRow"); }
  /* the log's panel: a line, its height until dragged and the least it can be
   * dragged to, and its details' width */
  qreal logRow(void) const { return dens("logRow"); }
  qreal logHeight(void) const { return dens("logPanel.0"); }
  qreal logMinHeight(void) const { return dens("logPanel.1"); }
  qreal logDetails(void) const { return dens("logPanel.2"); }
  qreal solverColNumber(void) const { return dens("solverColumns.0"); }
  qreal solverColMoves(void) const { return dens("solverColumns.1"); }
  qreal solverColPieces(void) const { return dens("solverColumns.2"); }
  qreal solverColDa(void) const { return dens("solverColumns.3"); }
  qreal solverSectionV(void) const { return dens("solverSection.0"); }
  qreal solverSectionH(void) const { return dens("solverSection.1"); }
  qreal layerChipWidth(void) const { return dens("layerChip.0"); }
  qreal layerChipHeight(void) const { return dens("layerChip.1"); }
  /* the Drawing colour footer's big swatch */
  qreal drawSwatch(void) const { return dens("drawSwatch"); }
  /* the inspector: an accordion section's header, a Transform button, and
   * an action button's height -- Standard's a minimum (actionButtonMin,
   * 0 in Minimal), Minimal's fixed (actionButton, 0 in Standard) */
  qreal accordionHeader(void) const { return dens("accordionHeader"); }
  qreal transformButton(void) const { return dens("transform"); }
  qreal actionButtonMin(void) const { return dens("actionButtonMin"); }
  qreal actionButton(void) const { return dens("actionButton"); }
  /* Minimal's auto-hiding 3D toolbar: it shows with the pointer this near
   * the view's top edge, hides this long after it leaves, fading this long */
  qreal toolbarRevealZone(void) const { return dens("toolbarAutoHide.revealZone"); }
  int toolbarHideDelay(void) const { return int(dens("toolbarAutoHide.hideDelayMs")); }
  int toolbarFade(void) const { return reducedMotion() ? 0 : int(dens("toolbarAutoHide.fadeMs")); }

  /* The system's "reduce motion" (QAccessibilityHints::motionPreference;
   * before Qt 6.12 `systemmotion`), or what a test set
   * (setReducedMotionForTesting) */
  bool reducedMotion(void) const;
  /* -1 follows the system again; 0 or 1 holds it off or on (tests) */
  Q_INVOKABLE void setReducedMotionForTesting(int on);
  int durCollapse(void) const { return motion("columnMs"); }
  int durChevron(void) const { return motion("chevronMs"); }
  int durReorder(void) const { return motion("reorderMs"); }
  int durSwitch(void) const { return motion("switchMs"); }
  int durFlash(void) const { return int(num("motion.flashMs")); }
  int tooltipDelay(void) const { return int(num("motion.tooltipDelayMs")); }

  /* A token by name for C++ consumers (the 3D renderer). */
  QColor color(const QString & name) const { return col(name); }

  /* Parse "#rrggbb", "#rgb" or "rgba(r, g, b, a)" (a in 0..1), the forms the
   * token file uses. Invalid input gives an invalid QColor.
   */
  static QColor parseColor(const QString & s);

signals:
  /* the shape colours on show changed: their palette, or the theme */
  void shapeColoursChanged(void);

  void changed(void);

private:

  void load(void);
  /* re-derive dark from the mode and the system; true when it changed (and
   * changed() was emitted) */
  bool updateDark(void);

  QColor col(const QString & name) const;
  qreal num(const QString & path) const { return m_numbers.value(path, 0.0); }
  qreal dens(const QString & key) const;
  int motion(const QString & key) const;

  QString m_mode = QStringLiteral("light");      // the settings' default
  bool m_dark = false;
  btui::ShapePalette m_shapePalette = btui::ShapePalette::Okhsl;
  Qt::ColorScheme m_systemScheme = Qt::ColorScheme::Unknown;
  int m_motionOverride = -1;                       ///< setReducedMotionForTesting
  bool m_minimal = false;

  QHash<QString, QColor> m_light, m_darkColors;
  QHash<QString, qreal> m_numbers;   ///< flattened numeric tokens, "density.standard.topBar" etc.
  QString m_fontStack;               ///< font.family, as the token file writes it (CSS)
  QString m_monoStack;               ///< font.mono, likewise
};

#endif
