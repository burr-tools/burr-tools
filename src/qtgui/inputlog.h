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
#ifndef BTQT_INPUTLOG_H
#define BTQT_INPUTLOG_H

#include "../uicore/vecmath.h"

#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <vector>

class App;
class QKeyEvent;
class QQuickItem;
class QQuickWindow;

/* The log's inputs: each key and click as one line that says what it was on
 * and what it did -- "Click on “X” -> Mirror: off → X", or "no effect:
 * nothing to undo". What it did that is logged itself -- an edit, a solver
 * run, a refusal -- is that one line, with the input as its source.
 *
 * It listens to the application's events and changes none. An input opens at
 * its key press or button press and closes a moment after its release; what
 * was logged in between, and what differs in the states watched (the tool,
 * the workspace, the selected shape, a setting, ... watches()), is what it
 * did. So no control has to say that it was used.
 *
 * An input that only changed the window itself leaves no line: a panel,
 * section, menu or dialog opened or closed, another workspace, another tool
 * or mouse mode, the grid's cursor or the keyboard focus moved, the 3D view
 * turned, zoomed or moved, something else selected (a shape, layer, colour,
 * problem, solution), the solver's player. What is then done to a selection
 * is logged.
 *
 * Typed text is never logged: "Typing in “Search”" is all a text field's keys
 * leave. The wheel, and what is done in the log itself, are logged only when
 * they did something outside it. */
class InputLog : public QObject {
  Q_OBJECT

public:

  explicit InputLog(App * app);
  ~InputLog() override;

  bool eventFilter(QObject * watched, QEvent * event) override;

  /* close the open input now, not in a moment (tests) */
  void flush(void);

  /* A state an input can change: its name, and its value in words -- empty
   * when it says nothing now. */
  struct Watch {
    QString name;
    std::function<QString(void)> value;
    bool window = false;         ///< of the window alone: a change of it is not worth a line
  };
  const std::vector<Watch> & watches(void) const { return m_watches; }

private:

  /* what a control is called, for the log */
  struct Target {
    QPointer<QQuickItem> item;
    QString name;                ///< its accessible name, or its objectName
    QString role;                ///< "button", "switch"
    QString id;                  ///< the objectName
    bool control = false;        ///< something to press or type in, to assistive tech; else a place in the window
    bool enabled = true;
    bool inLog = false;          ///< part of the log's own panel or counters
    QString place(void) const;   ///< where it is, in words (btui::controlPlace)
    /* “name” in quotes, or where a control without one is; empty for what
     * is no control */
    QString title(void) const;
  };

  struct Camera {
    btui::Quat orientation;
    float zoom = 1, panX = 0, panY = 0;
  };

  struct Input {
    enum Kind { None, Key, Typing, Pointer, Wheel, Menu } kind = None;
    QPointer<QQuickWindow> window;
    unsigned long long entry = 0;        ///< 0 while it is not logged (quiet)
    QString label;
    Target target;
    QString targetState;
    QString targetOpen;
    QString focus;
    int workspace = 0;
    QStringList states;                  ///< watches()' values before
    Camera camera;
    QStringList commands;                ///< the commands it ran, by label
    QStringList refused;                 ///< ... and those not available, by key
    QStringList keys;                    ///< both, by key
    int popups = 0;                      ///< menus open before
    // a key's: which press it is; a pointer's: where, and what it became
    int key = 0;
    Qt::KeyboardModifiers modifiers;
    quint64 timestamp = 0;
    bool overridden = false, pressed = false;
    QPointer<QQuickItem> focusItem;
    bool taken = false;                  ///< the item with the focus, or one it is in, kept it: what it did is theirs to know
    bool inField = false;                ///< ... which is a text field
    size_t fieldHash = 0;                ///< of its text before, to see that it changed
    QPointF at;
    Qt::MouseButton button = Qt::NoButton;
    bool moved = false, held = false, twice = false;
    QString place;                       ///< the status bar's cursor readout
  };

  void begin(Input in, bool quiet);
  void finish(void);
  void closeSoon(int ms);
  void publish(void);
  void keyEvent(QObject * watched, QKeyEvent * e, bool isOverride);
  void commandTriggered(const QString & key, bool ran);

  void makeWatches(void);
  QStringList readStates(void) const;
  Camera camera(void) const;
  bool cameraMoved(void) const;  ///< since the input began
  static Target describe(QQuickItem * item);
  static Target targetAt(QQuickWindow * window, const QPointF & at);
  static QString stateOf(const Target & t);
  static QString openOf(const Target & t);
  static QString focusOf(const QQuickWindow * window);
  /* the label of a pointer input: what it became, on what */
  QString pointerLabel(void) const;
  QList<QPair<QString, QString>> detailLines(void) const;
  /* what it did besides the entries logged meanwhile, a phrase each.
   * `window`: it changed something of the window alone, which is no phrase. */
  QStringList effects(bool * window) const;
  /* the entries logged during it say what it did: they take its details, and
   * it has no line of its own */
  void carryOn(const std::vector<unsigned long long> & logged, const QStringList & also);
  /* what it was on or ran is only for the window: with no effect either
   * (the workspace already shown) it is not worth a line */
  bool forTheWindow(void) const;
  /* its key edited the text field it was pressed in */
  bool fieldEdited(void) const;
  /* the command its key is the shortcut of; empty when there is none */
  QString shortcutCommand(void) const;
  QString whyNothing(void) const;

  App * m_app;
  std::vector<Watch> m_watches;
  Input m_in;
  QTimer m_close;
};

#endif
