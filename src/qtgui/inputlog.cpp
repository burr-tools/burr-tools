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
#include "inputlog.h"
#include "app.h"
#include "logcontroller.h"

#include "../uicore/camera.h"
#include "../uicore/commands.h"
#include "../uicore/controlplace.h"
#include "../uicore/problemlist.h"
#include "../uicore/shapelist.h"

#include <QAccessible>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMetaProperty>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

using btui::LogCategory;
using btui::LogEffect;
using btui::LogEntry;

namespace {

  // how long after an input's end what follows is still its doing: a dialog
  // made at the next turn of the event loop, a popup's window
  constexpr int kCloseMs = 60;
  // the wheel turns in many small steps: one input until it rests
  constexpr int kWheelMs = 250;
  // a press that moves this far is a drag (the 3D view's click slop is less)
  constexpr qreal kDragDp = 4;

  QString quoted(const QString & s) { return QStringLiteral("“") + s + QStringLiteral("”"); }

  bool isModifierKey(int key) {
    switch (key) {
      case Qt::Key_Shift: case Qt::Key_Control: case Qt::Key_Meta: case Qt::Key_Alt: case Qt::Key_AltGr:
      case Qt::Key_Super_L: case Qt::Key_Super_R: case Qt::Key_CapsLock: case Qt::Key_NumLock: case Qt::Key_ScrollLock:
      case Qt::Key_unknown: case 0:
        return true;
      default:
        return false;
    }
  }

  // the label a menu shows, without its access key and dots
  QString commandLabel(const QString & key) {
    const btui::CommandInfo * c = btui::findCommand(key.toStdString());
    if (!c)
      return key;
    QString label = QString::fromStdString(btui::plainLabel(btui::labelOn(*c, btui::currentPlatform())));
    if (label.endsWith(QChar(0x2026)))
      label.chop(1);
    return label;
  }

  QString roleName(QAccessible::Role role) {
    switch (role) {
      case QAccessible::Button:       return InputLog::tr("button");
      case QAccessible::CheckBox:     return InputLog::tr("check box");
      case QAccessible::RadioButton:  return InputLog::tr("choice");
      case QAccessible::ListItem:     return InputLog::tr("list item");
      case QAccessible::TreeItem:     return InputLog::tr("tree item");
      case QAccessible::MenuItem:     return InputLog::tr("menu item");
      case QAccessible::Slider:       return InputLog::tr("slider");
      case QAccessible::SpinBox:      return InputLog::tr("number");
      case QAccessible::EditableText: return InputLog::tr("text field");
      case QAccessible::ComboBox:     return InputLog::tr("drop-down");
      case QAccessible::PageTab:      return InputLog::tr("tab");
      case QAccessible::Cell:         return InputLog::tr("cell");
      case QAccessible::ColumnHeader: return InputLog::tr("column header");
      case QAccessible::Graphic:
      case QAccessible::Canvas:       return InputLog::tr("view");
      case QAccessible::List:         return InputLog::tr("list");
      case QAccessible::Tree:         return InputLog::tr("tree");
      case QAccessible::Table:        return InputLog::tr("table");
      default:                        return {};
    }
  }

  /* Lies over the whole window and lets what is under it have the click: the
   * popups' layer, there while one shows, a tooltip too; the area a file is
   * dropped on. */
  bool letsClicksThrough(const QQuickItem * item) {
    return item->inherits("QQuickOverlay") || item->inherits("QQuickDropArea");
  }

  // the innermost visible item under a point, topmost first
  QQuickItem * innermost(QQuickItem * item, const QPointF & scene) {
    if (!item->isVisible() || item->opacity() <= 0)
      return nullptr;
    const bool inside = item->contains(item->mapFromScene(scene));
    if (item->clip() && !inside)
      return nullptr;
    QList<QQuickItem *> children = item->childItems();
    std::stable_sort(children.begin(), children.end(), [](const QQuickItem * a, const QQuickItem * b) { return a->z() < b->z(); });
    for (auto it = children.crbegin(); it != children.crend(); ++it)
      if (QQuickItem * found = innermost(*it, scene))
        return found;
    return inside && item->width() > 0 && item->height() > 0 && !letsClicksThrough(item) ? item : nullptr;
  }

  // a text field: its keys are typing
  bool isTextField(const QObject * o) {
    return o && o->metaObject()->indexOfProperty("cursorPosition") >= 0 && !o->property("readOnly").toBool();
  }

  /* a key that types or edits in a text field; Enter, Tab and Esc leave it,
   * and with Ctrl or Command (but for AltGr's characters) it is a shortcut.
   * On macOS Option types characters too. */
  bool isTyping(const QKeyEvent * e) {
    switch (e->key()) {
      case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Tab: case Qt::Key_Backtab: case Qt::Key_Escape:
        return false;
      case Qt::Key_Backspace: case Qt::Key_Delete: case Qt::Key_Left: case Qt::Key_Right:
      case Qt::Key_Home: case Qt::Key_End:
        return true;
      default:
        break;
    }
    const Qt::KeyboardModifiers m = e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    // a dead key has no text yet: the key's own character tells it from a named one
    if (m == Qt::AltModifier && btui::currentPlatform() == btui::Platform::Mac)
      return e->key() < Qt::Key_Escape;
    const bool character = !e->text().isEmpty() && e->text().at(0).isPrint();
    return character && (m == Qt::NoModifier || m == (Qt::ControlModifier | Qt::AltModifier));
  }

  size_t textHash(const QObject * field) { return qHash(field->property("text").toString()); }

  // whether a command's shortcut (Qt's portable text) is the key pressed
  bool isShortcut(std::string_view shortcut, int key, Qt::KeyboardModifiers modifiers) {
    const QKeySequence seq(QString::fromUtf8(shortcut.data(), qsizetype(shortcut.size())), QKeySequence::PortableText);
    return seq.count() == 1 && seq[0] == QKeyCombination(modifiers & ~Qt::KeypadModifier, Qt::Key(key));
  }

  QString modifierText(Qt::KeyboardModifiers m) {
    QString out;
    for (const auto & [bit, key] : { std::pair{ Qt::ControlModifier, Qt::CTRL }, std::pair{ Qt::MetaModifier, Qt::META },
                                     std::pair{ Qt::AltModifier, Qt::ALT }, std::pair{ Qt::ShiftModifier, Qt::SHIFT } })
      if (m & bit) {
        // a modifier alone is no key sequence: read from one with a key, and the key dropped
        QString s = QKeySequence(int(key) | int(Qt::Key_A)).toString(QKeySequence::NativeText);
        s.chop(1);
        out += s;
      }
    return out;
  }
}

QString InputLog::Target::title(void) const {
  if (!name.isEmpty())
    return quoted(name);
  return !control || id.isEmpty() ? QString() : quoted(place());
}

QString InputLog::Target::place(void) const { return QString::fromStdString(btui::controlPlace(id.toStdString())); }

InputLog::InputLog(App * app) : QObject(app), m_app(app) {
  makeWatches();
  m_close.setSingleShot(true);
  connect(&m_close, &QTimer::timeout, this, &InputLog::finish);
  connect(m_app->commands(), &CommandController::triggered, this, &InputLog::commandTriggered);
  if (QCoreApplication::instance())
    QCoreApplication::instance()->installEventFilter(this);
}

InputLog::~InputLog() = default;

// --- the states watched ------------------------------------------------------------

/* What an input can change that is no edit. Only what the user sets: what
 * moves by itself (a run's progress, the player's position) would be put down
 * to whatever was pressed meanwhile. A property that is not there is a mistake
 * here, and warned of (test_qtgui fails on it). */
void InputLog::makeWatches(void) {
  using Words = QStringList;
  const auto raw = [this](QObject * o, const char * property, const QString & name, std::function<QString(const QVariant &)> words) {
    const int i = o->metaObject()->indexOfProperty(property);
    if (i < 0) {
      qWarning("InputLog watches %s, which %s does not have", property, o->metaObject()->className());
      return;
    }
    m_watches.push_back({ name, [o, p = o->metaObject()->property(i), words = std::move(words)] { return words(p.read(o)); } });
  };
  const auto text = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) { return v.toString(); });
  };
  const auto onOff = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) { return v.toBool() ? tr("on") : tr("off"); });
  };
  // of the window alone (Watch::window), and what is selected in it
  const auto ofTheWindow = [this] {
    if (!m_watches.empty())
      m_watches.back().window = true;
  };
  const auto shown = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) { return v.toBool() ? tr("open") : tr("closed"); });
    ofTheWindow();
  };
  const auto collapsed = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) { return v.toBool() ? tr("collapsed") : tr("open"); });
    ofTheWindow();
  };
  const auto word = [&](QObject * o, const char * p, const QString & name, const Words & words) {
    raw(o, p, name, [words](const QVariant & v) { return words.value(v.toInt(), QString::number(v.toInt())); });
  };
  const auto axes = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) {
      Words on;
      for (int i = 0; i < 3; i++)
        if (v.toInt() & 1 << i)
          on << QStringList{ QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z") }[i];
      return on.isEmpty() ? tr("off") : on.join(QStringLiteral(", "));
    });
  };
  const auto shape = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) { return v.toInt() < 0 ? tr("none") : QString::fromStdString(btui::shapeId(v.toInt())); });
  };
  const auto problem = [&](QObject * o, const char * p, const QString & name) {
    raw(o, p, name, [](const QVariant & v) { return v.toInt() < 0 ? tr("none") : QString::fromStdString(btui::problemId(v.toInt())); });
  };

  shown(m_app->log(), "open", tr("Log"));
  word(m_app->layout(), "workspace", tr("Workspace"), { tr("Entities"), tr("Puzzle"), tr("Solver") });
  ofTheWindow();
  word(m_app->layout(), "focus", tr("Focus"), { tr("off"), tr("2D grid"), tr("3D view") });
  ofTheWindow();
  collapsed(m_app->layout(), "leftCollapsed", tr("Left sidebar"));
  collapsed(m_app->layout(), "rightCollapsed", tr("Right sidebar"));

  shape(m_app->shapes(), "selected", tr("Selected shape"));
  ofTheWindow();
  text(m_app->colours(), "drawName", tr("Drawing colour"));
  ofTheWindow();
  word(m_app->editor(), "tool", tr("Tool"), { tr("Fixed"), tr("Variable"), tr("Erase"), tr("Paint") });
  ofTheWindow();
  onOff(m_app->editor(), "editMode", tr("3D edit mode"));
  ofTheWindow();
  axes(m_app->editor(), "mirror", tr("Mirror"));
  axes(m_app->editor(), "span", tr("Span"));
  onOff(m_app->editor(), "areaMode", tr("Area mode"));
  ofTheWindow();
  word(m_app->editor(), "plane", tr("Plane"), { QStringLiteral("XY"), QStringLiteral("XZ"), QStringLiteral("YZ") });
  ofTheWindow();
  raw(m_app->editor(), "layer", tr("Layer"), [](const QVariant & v) { return QString::number(v.toInt() + 1); });
  ofTheWindow();
  onOff(m_app->editor(), "applyToAll", tr("Apply to all shapes"));
  shown(m_app->inspector(), "transformOpen", tr("Transform section"));
  shown(m_app->inspector(), "fitOpen", tr("Fit & scale section"));
  shown(m_app->inspector(), "repairOpen", tr("Repair & surface section"));

  problem(m_app->puzzle(), "problem", tr("Selected problem"));
  ofTheWindow();
  shape(m_app->puzzle(), "selectedPiece", tr("Selected piece"));
  ofTheWindow();
  text(m_app->puzzle(), "piecesView", tr("Pieces view"));
  shown(m_app->puzzle(), "allPiecesOpen", tr("All pieces"));

  problem(m_app->solver(), "problem", tr("Problem to solve"));
  ofTheWindow();
  onOff(m_app->solver(), "disassemble", tr("Check the disassembly"));
  onOff(m_app->solver(), "dropDisassemblies", tr("Don't keep the disassemblies"));
  onOff(m_app->solver(), "thoroughRotation", tr("Thorough rotation check"));
  word(m_app->solver(), "searchSort", tr("Sort found solutions by"), { tr("search order"), tr("pieces"), tr("level"), tr("moves") });
  word(m_app->solver(), "rotationSearch", tr("Rotation search"), { tr("fast"), tr("balanced"), tr("slow") });
  text(m_app->solver(), "keepEvery", tr("Keep every"));
  text(m_app->solver(), "limit", tr("Limit"));
  shown(m_app->solver(), "optionsOpen", tr("Search options"));
  raw(m_app->solver(), "explorer", tr("Movements"), [](const QVariant & v) { return v.toString().isEmpty() ? tr("closed") : tr("open"); });
  ofTheWindow();
  text(m_app->solver(), "view", tr("Solutions shown as"));
  m_watches.push_back({ tr("Solutions sorted by"), [this] {
    return QStringList{ tr("number"), tr("level"), tr("moves"), tr("pieces") }.value(int(m_app->solver()->sortChosen().key));
  } });
  m_watches.push_back({ tr("Descending order"), [this] { return m_app->solver()->sortChosen().descending ? tr("on") : tr("off"); } });
  raw(m_app->solver(), "selectedRow", tr("Selected solution"), [](const QVariant & v) { return v.toInt() < 0 ? tr("none") : tr("row %1").arg(v.toInt() + 1); });
  ofTheWindow();
  onOff(m_app->solver(), "playing", tr("Player"));
  ofTheWindow();
  // while it plays, the move changes by itself
  raw(m_app->solver(), "position", tr("Move"), [this](const QVariant & v) { return m_app->solver()->playing() ? QString() : v.toString(); });
  ofTheWindow();
  text(m_app->solver(), "speed", tr("Player speed"));
  ofTheWindow();
  // the tree's row follows the move
  raw(m_app->solver()->movements(), "selected", tr("Selected movement"), [this](const QVariant & v) { return m_app->solver()->playing() ? QString() : v.toString(); });
  ofTheWindow();
  // solid, wireframe or hidden, each piece's: a look at the assembly
  m_watches.push_back({ tr("Pieces shown"), [this] {
    const RowsModel * p = m_app->solver()->pieces();
    QString states;
    for (int i = 0; i < p->count(); i++)
      states += p->value(i, QStringLiteral("pieceState")).toString();
    return states;
  } });
  ofTheWindow();
  onOff(m_app->solver(), "xray", tr("X-ray"));

  text(m_app->viewport(), "navMode", tr("Navigation mode"));
  ofTheWindow();
  onOff(m_app->viewport(), "displayAxes", tr("Axes"));
  onOff(m_app->viewport(), "displayBounds", tr("Bounds"));
  onOff(m_app->viewport(), "displayLayerSlab", tr("Layer slab"));
  onOff(m_app->viewport(), "displayDimOtherLayers", tr("Dim other layers"));
  text(m_app->viewport(), "projection", tr("Projection"));
  text(m_app->viewport(), "colourView", tr("Colour view"));

  text(m_app->settings(), "theme", tr("Theme"));
  text(m_app->settings(), "density", tr("Density"));
  onOff(m_app->settings(), "tooltips", tr("Tooltips"));
  onOff(m_app->settings(), "singleKeyShortcuts", tr("Single-key shortcuts"));
  onOff(m_app->settings(), "showViewCube", tr("View cube"));
  onOff(m_app->settings(), "reverseScroll", tr("Reverse scroll"));
  text(m_app->settings(), "rotationMethod", tr("Rotation method"));
  text(m_app->settings(), "voxelStyle", tr("Voxel style"));
  onOff(m_app->settings(), "edgesOnly", tr("Real edges only"));
  text(m_app->settings(), "shapeColours", tr("Shape colours"));
  text(m_app->settings(), "antialiasing", tr("Antialiasing"));
  onOff(m_app->settings(), "showMenuBar", tr("Menu bar"));
  text(m_app->settings(), "undoDepth", tr("Undo depth"));
  text(m_app->settings(), "workerThreads", tr("Worker threads"));
  onOff(m_app->settings(), "checkForUpdates", tr("Check for updates"));
  shown(m_app->commands(), "blocked", tr("Dialog"));
}

QStringList InputLog::readStates(void) const {
  QStringList out;
  out.reserve(qsizetype(m_watches.size()));
  for (const Watch & w : m_watches)
    out << w.value();
  return out;
}

InputLog::Camera InputLog::camera(void) const {
  const btui::Camera & c = m_app->viewport()->camera();
  return { c.orientation(), c.zoomTarget(), c.panX(), c.panY() };
}

// --- what an input is on ---------------------------------------------------------------

/* The control an item belongs to: the first of it and its parents that says
 * what it is to assistive tech; failing that a view or list by its name, a
 * text, or whatever has an objectName. */
InputLog::Target InputLog::describe(QQuickItem * item) {
  Target control, loose;
  for (QQuickItem * i = item; i; i = i->parentItem()) {
    const QString id = i->objectName();
    if (id == QLatin1String("log") || id == QLatin1String("status.log"))
      control.inLog = true;
    if (!control.item) {
      Target t;
      t.item = i;
      t.id = id;
      t.enabled = i->isEnabled();
      QAccessible::Role role = QAccessible::NoRole;
      if (QAccessibleInterface * a = QAccessible::queryAccessibleInterface(i)) {
        t.name = a->text(QAccessible::Name);
        role = a->role();
        t.role = roleName(role);
      }
      // what the log takes for a text field is one, whether Qt says so or not
      if (t.role.isEmpty() && isTextField(i))
        t.role = roleName(QAccessible::EditableText);
      if (t.name.isEmpty() && isTextField(i))
        t.name = i->property("placeholderText").toString();
      if (!t.role.isEmpty() && (!t.name.isEmpty() || !id.isEmpty())) {
        const bool inLog = control.inLog;
        control = t;
        control.control = true;
        control.inLog = inLog;
      } else if (loose.name.isEmpty() && loose.id.isEmpty() && role != QAccessible::StaticText)
        loose = t;
    }
  }
  if (control.item)
    return control;
  loose.inLog = control.inLog;
  return loose;
}

InputLog::Target InputLog::targetAt(QQuickWindow * window, const QPointF & at) {
  QQuickItem * found = window ? innermost(window->contentItem(), at) : nullptr;
  return found ? describe(found) : Target();
}

/* what a control shows of itself: a click on one no watch knows (an export
 * dialog's option) still has its effect */
QString InputLog::stateOf(const Target & t) {
  if (!t.item)
    return {};
  QAccessibleInterface * a = QAccessible::queryAccessibleInterface(t.item);
  if (!a)
    return {};
  const QAccessible::State s = a->state();
  QStringList out;
  if (s.checkable)
    out << (s.checked ? tr("on") : tr("off"));
  if (s.selectable && s.selected)
    out << tr("selected");
  // a text field's words are the user's: that they changed is enough
  if (a->role() == QAccessible::Slider || a->role() == QAccessible::SpinBox || a->role() == QAccessible::ComboBox)
    if (QAccessibleValueInterface * v = a->valueInterface())
      out << v->currentValue().toString();
  return out.join(QStringLiteral(", "));
}

// what has the keyboard, to see that it moved
QString InputLog::focusOf(const QQuickWindow * window) {
  const Target t = describe(window->activeFocusItem());
  return t.name + QLatin1Char('\n') + t.id;
}

// whether it shows what it opens: a section's header, a drop-down
QString InputLog::openOf(const Target & t) {
  QAccessibleInterface * a = t.item ? QAccessible::queryAccessibleInterface(t.item) : nullptr;
  if (!a || !(a->state().expandable || a->state().expanded))
    return {};
  return a->state().expanded ? tr("open") : tr("closed");
}

// --- opening and closing ---------------------------------------------------------------------

void InputLog::begin(Input in, bool quiet) {
  finish();
  m_in = std::move(in);
  m_in.states = readStates();
  m_in.camera = camera();
  m_in.targetState = stateOf(m_in.target);
  m_in.targetOpen = openOf(m_in.target);
  m_in.workspace = m_app->layout()->workspace();
  m_in.place = m_app->status()->cursorText();
  if (m_in.window) {
    m_in.popups = m_in.window->property("openPopups").toInt();
    if (m_in.window->activeFocusItem())
      m_in.focus = focusOf(m_in.window);
  }
  m_app->log()->takeEffects();
  m_app->log()->setCause(m_in.label);
  if (!quiet)
    publish();
}

void InputLog::publish(void) {
  LogEntry e;
  e.category = LogCategory::Input;
  e.effect = LogEffect::Pending;
  e.text = m_in.label.toStdString();
  m_in.entry = m_app->log()->add(std::move(e));
}

void InputLog::closeSoon(int ms) { m_close.start(ms); }

void InputLog::flush(void) { finish(); }

QStringList InputLog::effects(bool * window) const {
  QStringList out;
  *window = false;

  const bool otherWorkspace = m_app->layout()->workspace() != m_in.workspace;
  const QStringList now = readStates();
  for (qsizetype i = 0; i < now.size(); i++)
    if (now[i] != m_in.states.value(i)) {
      if (m_watches[size_t(i)].window)
        *window = true;
      else if (!otherWorkspace)          // what comes with the workspace shown is not the user's doing
        out << tr("%1: %2 → %3").arg(m_watches[size_t(i)].name, m_in.states.value(i), now[i]);
    }
  // the 3D view turned, zoomed or moved: the window's too
  *window = *window || cameraMoved();
  // text is no window's state, whatever glides or opens meanwhile
  if (out.isEmpty() && !m_in.target.inLog && fieldEdited())
    out << tr("text edited");
  // the log's own controls show what the log shows: no effect to log
  if (*window || !out.isEmpty() || m_in.target.inLog)
    return out;

  // nothing the program knows of: what the control itself shows
  if (m_in.target.item)
    if (const QString s = stateOf(m_in.target); s != m_in.targetState && !(s.isEmpty() && m_in.targetState.isEmpty()))
      out << tr("%1: %2 → %3").arg(m_in.target.title(), m_in.targetState.isEmpty() ? tr("none") : m_in.targetState,
                                   s.isEmpty() ? tr("none") : s);
  if (out.isEmpty() && m_in.kind == Input::Typing)
    out << tr("text edited");
  if (out.isEmpty() && m_in.window) {
    const QQuickItem * f = m_in.window->activeFocusItem();
    *window = m_in.window->property("openPopups").toInt() != m_in.popups || openOf(m_in.target) != m_in.targetOpen ||
              (f && focusOf(m_in.window) != m_in.focus) ||
              // a text field's cursor or selection, or its text copied
              (m_in.inField && m_in.taken) ||
              // the arrows in the 2D grid
              (m_in.kind == Input::Key && m_app->status()->cursorText() != m_in.place);
  }
  // it ran and shows nowhere here: a file dialog, a page in the browser
  if (out.isEmpty() && !forTheWindow() && !m_in.commands.isEmpty() && !m_in.commands.contains(commandLabel(QStringLiteral("edit.undo")))
      && !m_in.commands.contains(commandLabel(QStringLiteral("edit.redo"))))
    out << tr("ran %1").arg(quoted(m_in.commands.constLast()));
  return out;
}

bool InputLog::cameraMoved(void) const {
  const Camera c = camera();
  const auto & a = c.orientation;
  const auto & b = m_in.camera.orientation;
  return m_app->viewport()->animating() || std::abs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z) < 0.999999f ||
         c.zoom != m_in.camera.zoom || std::abs(c.panX - m_in.camera.panX) + std::abs(c.panY - m_in.camera.panY) > 1e-5f;
}

bool InputLog::forTheWindow(void) const {
  if (!m_in.keys.isEmpty())
    return std::all_of(m_in.keys.begin(), m_in.keys.end(), [](const QString & key) {
      for (const char * start : { "view.", "workspace.", "layout.", "editor.tool.", "editor.layer" })
        if (key.startsWith(QLatin1String(start)))
          return true;
      return false;
    });
  // a key is on its control only when it is one that presses it or moves in it
  if (m_in.kind == Input::Key)
    switch (m_in.key) {
      case Qt::Key_Space: case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Left: case Qt::Key_Right:
      case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_Home: case Qt::Key_End:
      case Qt::Key_PageUp: case Qt::Key_PageDown:
        break;
      default:
        return false;
    }
  else if (m_in.kind != Input::Pointer)
    return false;
  // a text field's cursor at its end, a page scrolled
  if (m_in.kind == Input::Key && (m_in.inField || m_in.taken) &&
      m_in.key != Qt::Key_Space && m_in.key != Qt::Key_Return && m_in.key != Qt::Key_Enter)
    return true;
  const QString & id = m_in.target.id;
  // the 3D view while a click edits nothing there
  if (id == QLatin1String("entities.viewport.surface") &&
      (m_app->layout()->workspace() != LayoutController::Entities || !m_app->editor()->viewportAction(m_in.modifiers)))
    return true;
  // what is selected already, a list at its end, a cell or row moved to
  static const QRegularExpression selects(QStringLiteral(
      "^(entities\\.shapes|puzzle\\.problems)(\\.rail)?\\.(list|row\\.\\d+(\\.(tap|chip|label))?)$"
      "|^puzzle\\.used\\.(tiles|(tile|row)\\.\\d+)$|^solver\\.(problem\\.)?list(\\.(row\\.)?\\d+)?$"
      "|^puzzle\\.rules\\.grid$|^solver\\.movements\\.(tree|row\\.\\d+)$"));
  if (selects.match(id).hasMatch())
    return true;
  if (id.startsWith(QLatin1String("solver.player")) && id != QLatin1String("solver.player.analyse"))
    return true;
  for (const char * start : { "rail-", "entities.editor.tool", "entities.editor.layer", "entities.editor.plane.",
                              "entities.editor.colour.swatch.", "entities.viewport.toolbar", "entities.viewport.cube", "solver.slider" })
    if (id.startsWith(QLatin1String(start)))
      return true;
  for (const char * end : { ".collapse", ".expand", ".focus2d", ".header", ".resize" })
    if (id.endsWith(QLatin1String(end)))
      return true;
  return false;
}

bool InputLog::fieldEdited(void) const {
  return m_in.inField && m_in.focusItem && textHash(m_in.focusItem) != m_in.fieldHash;
}

QString InputLog::shortcutCommand(void) const {
  if (m_in.kind == Input::Key)
    for (const btui::CommandInfo & c : btui::commandTable()) {
      if (c.scope != btui::Scope::Window)
        continue;
      for (std::string_view s : CommandController::platformShortcuts(c))
        if (isShortcut(s, m_in.key, m_in.modifiers))
          return QString::fromUtf8(c.key.data(), qsizetype(c.key.size()));
    }
  return {};
}

QString InputLog::whyNothing(void) const {
  const auto unavailable = [this](const QString & key) {
    const bool undo = key == QLatin1String("edit.undo");
    if (undo || key == QLatin1String("edit.redo")) {
      const QString stays = m_app->log()->permanentChange();
      if (undo && !stays.isEmpty())
        return tr("nothing to undo; %1 is no undo step").arg(quoted(stays));
      return undo ? tr("nothing to undo") : tr("nothing to redo");
    }
    return tr("%1 is not available now").arg(quoted(commandLabel(key)));
  };
  if (!m_in.refused.isEmpty())
    return unavailable(m_in.refused.constLast());

  if (m_in.kind == Input::Key) {
    // the control's own key, whatever else it is the shortcut of
    if (m_in.taken)
      return {};
    // a shortcut that did not come through
    if (const QString key = shortcutCommand(); !key.isEmpty()) {
      if (m_app->commands()->blocked())
        return tr("%1 waits until the dialog is closed").arg(quoted(commandLabel(key)));
      const btui::CommandInfo * c = btui::findCommand(key.toStdString());
      const auto shortcuts = CommandController::platformShortcuts(*c);
      if (!m_app->settings()->singleKeyShortcuts() && std::any_of(shortcuts.begin(), shortcuts.end(), [this](std::string_view s) {
            return btui::isSingleCharacter(s) && isShortcut(s, m_in.key, m_in.modifiers);
          }))
        return tr("single-key shortcuts are turned off");
      if (!m_app->commands()->isEnabled(key))
        return unavailable(key);
      return {};
    }
    return m_in.pressed ? tr("not a shortcut here") : QString();
  }
  if (m_in.kind == Input::Pointer && m_in.target.item && !m_in.target.enabled)
    return tr("%1 is not available now").arg(m_in.target.title());
  return {};
}

QString InputLog::pointerLabel(void) const {
  QString what;
  if (m_in.button == Qt::RightButton)
    what = m_in.moved ? tr("Right-drag") : tr("Right-click");
  else if (m_in.button == Qt::MiddleButton)
    what = m_in.moved ? tr("Middle-drag") : tr("Middle-click");
  else if (m_in.button == Qt::NoButton || m_in.button == Qt::LeftButton)
    what = m_in.twice ? tr("Double-click") : m_in.moved ? tr("Drag") : tr("Click");
  else
    what = tr("Mouse button %1").arg(int(m_in.button));
  what = modifierText(m_in.modifiers) + what;
  const QString on = m_in.target.title();
  return on.isEmpty() ? what : tr("%1 on %2").arg(what, on);
}

QList<QPair<QString, QString>> InputLog::detailLines(void) const {
  QList<QPair<QString, QString>> out;
  const Target & t = m_in.target;
  if (!t.title().isEmpty())
    out << qMakePair(m_in.kind == Input::Key || m_in.kind == Input::Typing ? tr("Keyboard focus") : tr("Control"),
                     t.role.isEmpty() ? t.title() : tr("%1 %2").arg(t.title(), t.role));
  if (const QString place = t.place(); !place.isEmpty())
    out << qMakePair(tr("Location"), place);
  if (!m_in.commands.isEmpty())
    out << qMakePair(tr("Command"), m_in.commands.join(QStringLiteral(", ")));
  if (!m_in.place.isEmpty() && (m_in.kind == Input::Pointer || m_in.kind == Input::Wheel))
    out << qMakePair(tr("Pointer at"), m_in.place);
  return out;
}

void InputLog::carryOn(const std::vector<unsigned long long> & logged, const QStringList & also) {
  LogController * log = m_app->log();
  if (m_in.entry != 0)
    log->discard(m_in.entry);
  std::vector<btui::LogDetail> details;
  if (!also.isEmpty())
    details.push_back({ tr("Also").toStdString(), also.join(QLatin1Char('\n')).toStdString() });
  for (const auto & [name, value] : detailLines())
    details.push_back({ name.toStdString(), value.toStdString() });
  for (unsigned long long id : logged)
    log->amend(id, [&](LogEntry & e) {
      e.source = m_in.label.toStdString();         // a click that became a drag, a shortcut's command
      for (const btui::LogDetail & d : details) {
        // of an entry this input only added to: the input before it left its own
        const auto it = std::find_if(e.details.begin(), e.details.end(), [&d](const btui::LogDetail & o) { return o.name == d.name; });
        if (it != e.details.end())
          it->value = d.value;
        else
          e.details.push_back(d);
      }
    });
  // the same refusal again is counted; an edit keeps its entry (its undo step names it)
  if (const LogEntry * last = log->log().find(logged.back()); last && last->category == LogCategory::Messages)
    log->settle(logged.back());
}

void InputLog::finish(void) {
  m_close.stop();
  if (m_in.kind == Input::None)
    return;
  LogController * log = m_app->log();
  const std::vector<unsigned long long> logged = log->takeEffects();
  bool window = false;
  const QStringList did = effects(&window);
  if (!logged.empty()) {
    carryOn(logged, did);
    log->setCause(QString());
    m_in = {};
    return;
  }
  // macOS's menu bar has the shortcuts, and a menu item that is off does not say it was wanted
  if (did.isEmpty() && !window && !m_in.taken && m_in.keys.isEmpty())
    if (const QString key = shortcutCommand(); !key.isEmpty() && !m_app->commands()->blocked() && !m_app->commands()->isEnabled(key))
      commandTriggered(key, false);
  // of the window alone, or on nothing that can be pressed, and nothing refused: no line
  const bool nowhere = m_in.kind == Input::Pointer && !m_in.target.control;
  if (did.isEmpty() && (forTheWindow() || ((window || nowhere) && m_in.refused.isEmpty())) && m_in.entry != 0) {
    log->discard(m_in.entry);
    m_in.entry = 0;
  }
  if (m_in.entry == 0 && !did.isEmpty())
    publish();
  if (m_in.entry != 0) {
    LogEntry done;
    done.effect = did.isEmpty() ? LogEffect::Nothing : LogEffect::Some;
    if (did.isEmpty()) {
      const QString why = whyNothing();
      done.effectText = (why.isEmpty() ? tr("no effect") : tr("no effect: %1").arg(why)).toStdString();
    } else
      done.effectText = (did.size() == 1 ? did.constFirst() : tr("%1 (+%2 more)").arg(did.constFirst()).arg(did.size() - 1)).toStdString();
    for (const auto & [name, value] : detailLines())
      done.details.push_back({ name.toStdString(), value.toStdString() });
    if (did.size() > 1)
      for (const QString & d : did)
        done.details.push_back({ tr("Did").toStdString(), d.toStdString() });
    done.text = m_in.label.toStdString();
    log->amend(m_in.entry, [&done](LogEntry & e) {
      e.text = done.text;
      e.effect = done.effect;
      e.effectText = done.effectText;
      e.details = done.details;
    });
    log->settle(m_in.entry);
  }
  log->setCause(QString());
  m_in = {};
}

// --- the events ------------------------------------------------------------------------------------

void InputLog::commandTriggered(const QString & key, bool ran) {
  if (m_in.kind == Input::None) {
    // no key or click of ours before it: the system's menu bar (macOS)
    Input in;
    in.kind = Input::Menu;
    in.label = tr("Menu");
    begin(std::move(in), false);
    closeSoon(kCloseMs);
  }
  const QString label = commandLabel(key);
  m_in.keys << key;
  if (ran) {
    if (!m_in.commands.contains(label))
      m_in.commands << label;
  } else
    m_in.refused << key;
  // "Ctrl+Z · Undo"; a click on a control named so says it already
  if (!m_in.label.contains(label)) {
    m_in.label = tr("%1 · %2").arg(m_in.label, label);
    m_app->log()->setCause(m_in.label);
  }
}

void InputLog::keyEvent(QObject * watched, QKeyEvent * e, bool isOverride) {
  if (isModifierKey(e->key()))
    return;
  /* One press comes several times: a ShortcutOverride, then -- unless a
   * shortcut takes it -- a KeyPress to the window, which passes it on to its
   * items. */
  const bool sameKey = m_in.kind == Input::Key || m_in.kind == Input::Typing ? m_in.key == e->key() && !m_in.held : false;
  if (isOverride) {
    if (sameKey && !m_in.pressed && m_in.timestamp == e->timestamp())
      return;
  } else if (sameKey && (m_in.timestamp == e->timestamp() || (m_in.overridden && !m_in.pressed))) {
    m_in.pressed = true;
    m_in.timestamp = e->timestamp();
    return;
  }

  auto * window = qobject_cast<QQuickWindow *>(watched);
  if (!window)
    if (auto * item = qobject_cast<QQuickItem *>(watched))
      window = item->window();
  if (!window)
    return;
  QQuickItem * focus = window->activeFocusItem();
  Input in;
  in.window = window;
  in.key = e->key();
  in.modifiers = e->modifiers();
  in.timestamp = e->timestamp();
  in.overridden = isOverride;
  in.pressed = !isOverride;
  if (focus)
    in.target = describe(focus);
  in.focusItem = focus;
  in.inField = isTextField(focus);
  if (in.inField)
    in.fieldHash = textHash(focus);
  if (in.inField && isTyping(e)) {
    in.kind = Input::Typing;
    in.label = in.target.title().isEmpty() ? tr("Typing") : tr("Typing in %1").arg(in.target.title());
  } else {
    in.kind = Input::Key;
    in.label = QKeySequence(QKeyCombination(e->modifiers() & ~Qt::KeypadModifier, Qt::Key(e->key()))).toString(QKeySequence::NativeText);
    // the keys that press a button mean nothing without it
    if ((e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !in.target.title().isEmpty())
      in.label = tr("%1 on %2").arg(in.label, in.target.title());
  }
  const bool quiet = in.target.inLog;
  begin(std::move(in), quiet);
  closeSoon(kCloseMs);
}

bool InputLog::eventFilter(QObject * watched, QEvent * event) {
  switch (event->type()) {
    case QEvent::ShortcutOverride:
      keyEvent(watched, static_cast<QKeyEvent *>(event), true);
      break;
    case QEvent::KeyPress:
      keyEvent(watched, static_cast<QKeyEvent *>(event), false);
      // the item with the focus has it first, then its parents, up to the window's root, as long as none keeps it;
      // a popup keeps every key, wanted or not
      if (auto * item = qobject_cast<QQuickItem *>(watched); item && (m_in.kind == Input::Key || m_in.kind == Input::Typing))
        m_in.taken = item->parentItem() && !item->inherits("QQuickPopupItem");
      break;
    case QEvent::KeyRelease:
      // the next press of the key is another one
      if (m_in.kind == Input::Key || m_in.kind == Input::Typing)
        m_in.held = m_in.key == static_cast<QKeyEvent *>(event)->key();
      break;

    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
      auto * window = qobject_cast<QQuickWindow *>(watched);
      if (!window)
        break;                     // passed on to an item
      auto * m = static_cast<QMouseEvent *>(event);
      if (event->type() == QEvent::MouseButtonDblClick && m_in.kind == Input::Pointer && m_in.window == window) {
        // comes with the second press, which began this input
        m_in.twice = true;
        m_in.label = pointerLabel();
        m_app->log()->setCause(m_in.label);
        break;
      }
      if (m_in.kind == Input::Pointer && m_in.button != Qt::NoButton && m_close.isActive() == false)
        break;                     // another button during a drag
      Input in;
      in.kind = Input::Pointer;
      in.window = window;
      in.at = m->position();
      in.button = m->button();
      in.modifiers = m->modifiers();
      in.target = targetAt(window, in.at);
      const bool quiet = in.target.inLog;
      std::swap(m_in, in);         // pointerLabel() reads m_in
      const QString label = pointerLabel();
      std::swap(m_in, in);
      in.label = label;
      begin(std::move(in), quiet);
      break;
    }
    case QEvent::MouseMove:
      if (m_in.kind == Input::Pointer && !m_in.moved && !m_close.isActive() && watched == m_in.window) {
        const QPointF d = static_cast<QMouseEvent *>(event)->position() - m_in.at;
        if (std::hypot(d.x(), d.y()) > kDragDp) {
          m_in.moved = true;
          m_in.label = pointerLabel();
          m_app->log()->setCause(m_in.label);
        }
      }
      break;
    case QEvent::MouseButtonRelease:
      // whatever window it is over: a drag may end outside
      if (m_in.kind == Input::Pointer && qobject_cast<QQuickWindow *>(watched) &&
          static_cast<QMouseEvent *>(event)->button() == m_in.button)
        closeSoon(kCloseMs);
      break;

    case QEvent::TouchBegin: {
      auto * window = qobject_cast<QQuickWindow *>(watched);
      auto * t = static_cast<QTouchEvent *>(event);
      if (!window || t->points().isEmpty() || t->pointingDevice()->type() != QInputDevice::DeviceType::TouchScreen)
        break;
      Input in;
      in.kind = Input::Pointer;
      in.window = window;
      in.at = t->points().constFirst().position();
      in.target = targetAt(window, in.at);
      const bool quiet = in.target.inLog;
      in.label = in.target.title().isEmpty() ? tr("Touch") : tr("Touch on %1").arg(in.target.title());
      begin(std::move(in), quiet);
      break;
    }
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
      if (m_in.kind == Input::Pointer && m_in.button == Qt::NoButton && qobject_cast<QQuickWindow *>(watched))
        closeSoon(kCloseMs);
      break;

    case QEvent::Wheel: {
      auto * window = qobject_cast<QQuickWindow *>(watched);
      if (!window)
        break;
      if (m_in.kind == Input::Pointer && !m_close.isActive())
        break;                     // turned during a drag: part of it
      const QPointF at = static_cast<QWheelEvent *>(event)->position();
      if (m_in.kind != Input::Wheel || m_in.window != window) {
        Input in;
        in.kind = Input::Wheel;
        in.window = window;
        in.at = at;
        in.modifiers = static_cast<QWheelEvent *>(event)->modifiers();
        in.target = targetAt(window, at);
        in.label = modifierText(in.modifiers) + (in.target.title().isEmpty() ? tr("Wheel") : tr("Wheel on %1").arg(in.target.title()));
        begin(std::move(in), true);
      }
      closeSoon(kWheelMs);
      break;
    }
    default:
      break;
  }
  return false;
}
