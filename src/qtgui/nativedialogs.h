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
#ifndef BTQT_NATIVEDIALOGS_H
#define BTQT_NATIVEDIALOGS_H

#include <QObject>
#include <QString>
#include <QWindow>                   // a Q_INVOKABLE parameter: moc needs it complete
#include <QtQml/qqmlregistration.h>

#include <optional>

class QPlatformMessageDialogHelper;

/* The system's own dialog for what is asked at the window's edge: unsaved
 * changes, and a file dropped on it.
 *
 * On Windows a task dialog, as Notepad and Office ask; it needs version 6 of
 * the common controls, which burrtools's manifest names (burrtools.manifest).
 * On macOS an alert, which Qt's cocoa plugin shows. It is a box of its own, not
 * a sheet on the window: Qt 6.11 shows no sheet from macOS 26 on (their
 * buttons may not take the mouse).
 * On Linux `available` is false and the shell asks with its own NoticeDialog:
 * there is no system message box (GTK's is GTK's, the desktop portal has none).
 */
class NativeDialogs : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App")

  Q_PROPERTY(bool available READ available CONSTANT FINAL)
  Q_PROPERTY(bool asking READ asking NOTIFY askingChanged FINAL)

public:

  /* the button pressed; Esc and the close box are Cancel */
  enum Choice { Cancel = 0, Accept = 1, Other = 2 };
  Q_ENUM(Choice)

  explicit NativeDialogs(QObject * parent = nullptr);

  /* ask() shows the system's dialog: Windows with the common controls' task
   * dialog, macOS; on a real screen (not offscreen, as the tests are) */
  bool available(void) const { return m_available; }
  /* one is up, or about to be */
  bool asking(void) const { return m_asking; }

  /* Ask, modal to `window`: the default button `accept`, `other` beside it,
   * and the system's Cancel. An `&` in a button's text marks its access key.
   * With both texts empty it only says something: a warning with OK.
   * `otherLoses`: `other` gives something up (Don't Save); macOS marks it so.
   * answered() then, or failed() if the dialog could not be shown. Returns at
   * once -- the dialog comes up from the event loop and waits for the answer
   * in a loop of its own, so not inside the signal that asked. Nothing where
   * it is not `available`, or while one is up. */
  Q_INVOKABLE void ask(QWindow * window, const QString & text, const QString & informativeText,
                       const QString & accept, const QString & other, bool otherLoses);

  /* the system's dialog itself, no check of the platform plugin; none where
   * the system has none (or it failed). Tests call this directly. */
  static std::optional<Choice> systemAsk(QWindow * window, const QString & title, const QString & text,
                                         const QString & informativeText, const QString & accept,
                                         const QString & other, bool otherLoses);

  /* the system has the dialog (Windows with common controls 6, macOS) */
  static bool systemHasIt(void);

  /* ask with `helper`, a Qt platform plugin's own message dialog, and wait for
   * the answer: what systemAsk() does on macOS. None if it would not show. */
  static std::optional<Choice> askWith(QPlatformMessageDialogHelper & helper, QWindow * window,
                                       const QString & title, const QString & text, const QString & informativeText,
                                       const QString & accept, const QString & other, bool otherLoses);

signals:

  void askingChanged(void);
  void answered(int choice);
  /* the shell asks with its own dialog instead */
  void failed(void);

private:

  bool m_available = false;
  bool m_asking = false;
};

#endif
