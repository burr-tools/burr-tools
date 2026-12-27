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
#include "nativedialogs.h"

#include <QGuiApplication>
#include <QPointer>
#include <QTimer>
#include <QWindow>
#include <qpa/qplatformdialoghelper.h>

#include <memory>
#include <string>
#include <vector>

#ifdef Q_OS_MACOS
#include <private/qguiapplication_p.h>
#include <qpa/qplatformtheme.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <commctrl.h>

namespace {

  using TaskDialogIndirectFn = HRESULT (WINAPI *)(const TASKDIALOGCONFIG *, int *, int *, BOOL *);

  /* comctl32's TaskDialogIndirect, looked up rather than linked: only
   * version 6 has it, and a program without the manifest naming 6 (the
   * test programs, say) gets version 5.82, where it would fail to start */
  TaskDialogIndirectFn taskDialog(void) {
    static const TaskDialogIndirectFn fn = [] {
      HMODULE comctl = LoadLibraryW(L"comctl32.dll");
      return comctl ? reinterpret_cast<TaskDialogIndirectFn>(
                        reinterpret_cast<void *>(GetProcAddress(comctl, "TaskDialogIndirect")))
                    : nullptr;
    }();
    return fn;
  }

  constexpr int kAccept = 100;
  constexpr int kOther = 101;
}

bool NativeDialogs::systemHasIt(void) {
  return taskDialog() != nullptr;
}

std::optional<NativeDialogs::Choice> NativeDialogs::systemAsk(QWindow * window, const QString & title,
                                                              const QString & text, const QString & informativeText,
                                                              const QString & accept, const QString & other,
                                                              bool /*otherLoses*/) {
  const TaskDialogIndirectFn fn = taskDialog();
  if (!fn)
    return std::nullopt;
  // the strings live until the dialog is gone
  const std::wstring wTitle = title.toStdWString();
  const std::wstring wText = text.toStdWString();
  const std::wstring wInfo = informativeText.toStdWString();
  const std::wstring wAccept = accept.toStdWString();
  const std::wstring wOther = other.toStdWString();
  std::vector<TASKDIALOG_BUTTON> buttons;
  if (!wAccept.empty())
    buttons.push_back({ kAccept, wAccept.c_str() });
  if (!wOther.empty())
    buttons.push_back({ kOther, wOther.c_str() });

  TASKDIALOGCONFIG c{};
  c.cbSize = sizeof c;
  c.hwndParent = window ? reinterpret_cast<HWND>(window->winId()) : nullptr;
  // Esc and the close box cancel; centred on the window
  c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
  c.dwCommonButtons = buttons.empty() ? TDCBF_OK_BUTTON : TDCBF_CANCEL_BUTTON;
  if (buttons.empty())
    c.pszMainIcon = TD_WARNING_ICON;
  c.pszWindowTitle = wTitle.c_str();
  c.pszMainInstruction = wText.c_str();
  c.pszContent = wInfo.empty() ? nullptr : wInfo.c_str();
  c.cButtons = UINT(buttons.size());
  c.pButtons = buttons.empty() ? nullptr : buttons.data();
  c.nDefaultButton = buttons.empty() ? IDOK : buttons.front().nButtonID;

  int pressed = 0;
  if (FAILED(fn(&c, &pressed, nullptr, nullptr)))
    return std::nullopt;
  switch (pressed) {
    case IDOK:
    case kAccept: return Accept;
    case kOther:  return Other;
    default:      return Cancel;
  }
}

#elif defined(Q_OS_MACOS)

bool NativeDialogs::systemHasIt(void) {
  const QPlatformTheme * theme = QGuiApplicationPrivate::platformTheme();
  return theme && theme->usePlatformNativeDialog(QPlatformTheme::MessageDialog);
}

std::optional<NativeDialogs::Choice> NativeDialogs::systemAsk(QWindow * window, const QString & title,
                                                              const QString & text, const QString & informativeText,
                                                              const QString & accept, const QString & other,
                                                              bool otherLoses) {
  if (!systemHasIt())
    return std::nullopt;
  const std::unique_ptr<QPlatformDialogHelper> helper(
    QGuiApplicationPrivate::platformTheme()->createPlatformDialogHelper(QPlatformTheme::MessageDialog));
  auto * alert = qobject_cast<QPlatformMessageDialogHelper *>(helper.get());
  return alert ? askWith(*alert, window, title, text, informativeText, accept, other, otherLoses) : std::nullopt;
}

#else

bool NativeDialogs::systemHasIt(void) {
  return false;
}

std::optional<NativeDialogs::Choice> NativeDialogs::systemAsk(QWindow *, const QString &, const QString &,
                                                              const QString &, const QString &, const QString &, bool) {
  return std::nullopt;
}

#endif

std::optional<NativeDialogs::Choice> NativeDialogs::askWith(QPlatformMessageDialogHelper & helper, QWindow * window,
                                                            const QString & title, const QString & text,
                                                            const QString & informativeText, const QString & accept,
                                                            const QString & other, bool otherLoses) {
  using Helper = QPlatformDialogHelper;
  const QSharedPointer<QMessageDialogOptions> options = QMessageDialogOptions::create();
  options->setWindowTitle(title);
  options->setText(text);
  options->setInformativeText(informativeText);
  int acceptId = Helper::Ok;
  int otherId = Helper::NoButton;
  if (accept.isEmpty() && other.isEmpty()) {
    options->setStandardIcon(QMessageDialogOptions::Warning);
    options->setStandardButtons(Helper::Ok);
  } else {
    options->setStandardButtons(Helper::Cancel);
    // the first to accept is the default
    acceptId = options->addButton(accept, Helper::AcceptRole);
    if (!other.isEmpty())
      otherId = options->addButton(other, otherLoses ? Helper::DestructiveRole : Helper::AcceptRole);
  }
  helper.setOptions(options);

  Choice choice = Cancel;
  const QMetaObject::Connection answer =
    connect(&helper, &QPlatformMessageDialogHelper::clicked, &helper, [&](Helper::StandardButton button) {
      const int id = int(button);
      choice = id == acceptId ? Accept : id == otherId ? Other : Cancel;
    });
  const bool shown = helper.show(Qt::Dialog, Qt::ApplicationModal, window);
  if (shown)
    helper.exec();
  disconnect(answer);
  return shown ? std::optional<Choice>(choice) : std::nullopt;
}

NativeDialogs::NativeDialogs(QObject * parent) : QObject(parent) {
  // not offscreen or minimal (the tests): a dialog there would wait for
  // a click nobody can give
  const QString screen = QGuiApplication::platformName();
  m_available = (screen == QLatin1String("windows") || screen == QLatin1String("cocoa")) && systemHasIt();
}

void NativeDialogs::ask(QWindow * window, const QString & text, const QString & informativeText,
                        const QString & accept, const QString & other, bool otherLoses) {
  if (!m_available || m_asking)
    return;
  m_asking = true;
  emit askingChanged();
  QTimer::singleShot(0, this, [this, w = QPointer<QWindow>(window), text, informativeText, accept, other,
                             otherLoses] {
    const std::optional<Choice> c =
      systemAsk(w, QGuiApplication::applicationDisplayName(), text, informativeText, accept, other, otherLoses);
    m_asking = false;
    emit askingChanged();
    if (c) {
      emit answered(*c);
    } else {
      qWarning("NativeDialogs: the system's dialog failed; the shell asks instead");
      emit failed();
    }
  });
}
