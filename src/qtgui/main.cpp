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

/* burrtools: the redesigned BurrTools GUI (Qt 6 Quick). */

#include "app.h"
#include "earlydevice.h"
#include "filetype.h"
#include "pipelinecache.h"
#include "qmloutlines.h"
#include "settingscontroller.h"
#include "documentcontroller.h"
#include "iconprovider.h"
#include "selfcheck.h"
#include "theme.h"
#include "updatecontroller.h"
#include "windowframe.h"

#include "../lib/bt_assert.h"
#include "../tools/envvars.h"
#include "../tools/updatecli.h"

#ifdef QT_QML_DEBUG
#include <QtQml/qqmldebug.h>      // its enabler lets qmlprofiler attach (-Dqml_debug=true)
#endif
#include <QAbstractEventDispatcher>
#include <QAbstractNativeEventFilter>
#include <QElapsedTimer>
#include <QFileOpenEvent>
#include <QPointer>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QTranslator>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <functional>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

  /* BURRTOOLS_STARTUP_TRACE=1 prints, on stderr, how long start-up took to
   * each step: the process's own start (Windows), the application object,
   * Main.qml, the event loop, the first frame on screen and the first frame
   * with the workspace in it (Main.qml's contentReady), the app ready to
   * use; then the work left for later (App.builds): its steps, the longest,
   * and the longest the event loop was kept from input meanwhile -- what a
   * user would feel. =quit also quits once all that is done. For measuring
   * start-up (scripts/profile-qt.sh); off, it costs one environment lookup.
   */
  class StartupTrace {
  public:
    StartupTrace(void) : m_on(!qEnvironmentVariableIsEmpty("BURRTOOLS_STARTUP_TRACE")) {
      m_clock.start();
#ifdef Q_OS_WIN
      if (m_on) {
        FILETIME created, exited, kernel, user, now;
        GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
        GetSystemTimePreciseAsFileTime(&now);
        auto ticks = [](const FILETIME & f) {
          return (static_cast<long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
        };
        fprintf(stderr, "startup: %8.1f ms  process created (before main)\n", -(ticks(now) - ticks(created)) / 1e4);
      }
#endif
    }

    bool on(void) const { return m_on; }
    bool quitWhenDone(void) const { return qgetenv("BURRTOOLS_STARTUP_TRACE") == "quit"; }

    void mark(const char * what) const {
      if (m_on)
        fprintf(stderr, "startup: %8.1f ms  %s\n", m_clock.nsecsElapsed() / 1e6, what);
    }

    /* The first frame; the first synchronised once contentReady was true;
     * the first once `ready` also said the opened puzzle is drawn (both read
     * while the GUI thread waits for the sync, so safely); and then the
     * first moment the GUI thread has nothing left to do -- the app is
     * ready to be used. =quit quits there. */
    void watch(QQuickWindow * w, std::function<bool()> ready) {
      if (!m_on || !w)
        return;
      m_ready = std::move(ready);
      const bool hasContentFlag = w->metaObject()->indexOfProperty("contentReady") >= 0;
      QObject::connect(w, &QQuickWindow::afterSynchronizing, w, [this, w, hasContentFlag] {
        if (!hasContentFlag || w->property("contentReady").toBool()) {
          m_contentSynced = true;
          if (m_ready())
            m_readySynced = true;
        }
      }, Qt::DirectConnection);
      QObject::connect(w, &QQuickWindow::frameSwapped, w, [this] {
        if (!m_firstFrame.exchange(true))
          mark("first frame on screen");
        if (m_contentSynced && !m_contentFrame.exchange(true))
          mark("first frame with the workspace on screen");
        if (m_readySynced && !m_readyFrame.exchange(true)) {
          mark("first frame with the workspace and the puzzle on screen");
          QMetaObject::invokeMethod(qApp, [this] { whenIdle(); }, Qt::QueuedConnection);
        }
      }, Qt::DirectConnection);
    }

    void watchBuilds(BuildQueue * builds) {
      if (!m_on || !builds)
        return;
      m_builds = builds;
      QObject::connect(builds, &BuildQueue::stepped, qApp, [this] {
        m_steps++;
        m_longestStep = std::max(m_longestStep, m_builds->lastStepNs());
      });
      // the event loop's lateness: a 4 ms timer that fires late was kept waiting by something
      m_probe.setTimerType(Qt::PreciseTimer);
      m_probe.setInterval(4);
      QObject::connect(&m_probe, &QTimer::timeout, qApp, [this] {
        const qint64 now = m_clock.nsecsElapsed();
        if (m_lastProbe > 0)
          m_longestBlock = std::max(m_longestBlock, now - m_lastProbe - 4'000'000);
        m_lastProbe = now;
      });
      QObject::connect(builds, &BuildQueue::holdingChanged, qApp, [this] {
        if (m_builds->holding() || m_buildsStarted)
          return;
        m_buildsStarted = true;
        mark("work left for later begins");
        m_probe.start();
        buildsMaybeDone();
      });
      QObject::connect(builds, &BuildQueue::idleChanged, qApp, [this] { buildsMaybeDone(); });
    }

  private:
    void whenIdle(void) {
      QObject::connect(QAbstractEventDispatcher::instance(), &QAbstractEventDispatcher::aboutToBlock, qApp, [this] {
        mark("app ready: the GUI thread is idle");
        m_appReady = true;
        quitIfDone();
      }, Qt::SingleShotConnection);
    }
    void buildsMaybeDone(void) {
      if (!m_buildsStarted || m_buildsDone || !m_builds->idle())
        return;
      m_buildsDone = true;
      m_probe.stop();
      char line[200];
      snprintf(line, sizeof line, "work left for later done: %d steps, the longest %.1f ms; input waited at most %.1f ms",
               m_steps, m_longestStep / 1e6, std::max<qint64>(0, m_longestBlock) / 1e6);
      mark(line);
      quitIfDone();
    }
    // =quit: once the app is ready and what was left for later is done (none: the gallery)
    void quitIfDone(void) {
      if (!quitWhenDone() || !m_appReady || m_quitting)
        return;
      if (m_builds && !m_builds->idle() && !m_buildsDone)
        return;
      m_quitting = true;
      QTimer::singleShot(300, qApp, [] { QCoreApplication::exit(0); });   // not quit(): the window would refuse it (File ▸ Quit)
    }

    bool m_on;
    QElapsedTimer m_clock;
    std::function<bool()> m_ready;
    std::atomic<bool> m_contentSynced{false};
    std::atomic<bool> m_readySynced{false};
    std::atomic<bool> m_firstFrame{false};
    std::atomic<bool> m_contentFrame{false};
    std::atomic<bool> m_readyFrame{false};
    QPointer<BuildQueue> m_builds;
    QTimer m_probe;
    qint64 m_lastProbe = 0;
    qint64 m_longestBlock = 0;
    qint64 m_longestStep = 0;
    int m_steps = 0;
    bool m_buildsStarted = false;
    bool m_buildsDone = false;
    bool m_appReady = false;
    bool m_quitting = false;
  };

#ifdef Q_OS_WIN
  /* Between showing a window and its first frame (about 0.2-0.3 s while the
   * graphics device is made) Windows paints it itself, and Qt's window
   * classes have no background brush: it comes up white -- a flash in the
   * dark theme. The erase is answered here instead, in the Qt Quick
   * window's own colour (the main window's is Theme.bg), so the window
   * comes up in the theme the user chose.
   */
  class WindowBackground : public QAbstractNativeEventFilter {
  public:
    bool nativeEventFilter(const QByteArray & type, void * message, qintptr * result) override {
      const MSG * msg = static_cast<const MSG *>(message);
      if (type != "windows_generic_MSG" || msg->message != WM_ERASEBKGND)
        return false;
      for (QWindow * w : QGuiApplication::topLevelWindows()) {
        auto * quick = qobject_cast<QQuickWindow *>(w);
        if (!quick || !w->handle() || reinterpret_cast<HWND>(w->winId()) != msg->hwnd)
          continue;
        const QColor c = quick->color();
        RECT r;
        GetClientRect(msg->hwnd, &r);
        HBRUSH brush = CreateSolidBrush(RGB(c.red(), c.green(), c.blue()));
        FillRect(reinterpret_cast<HDC>(msg->wParam), &r, brush);
        DeleteObject(brush);
        *result = 1;      // erased
        return true;
      }
      return false;
    }
  };
#endif

  void useTheConsole(void) {
#ifdef Q_OS_WIN
    /* A GUI-subsystem program has no console of its own: write to the one
     * it was started from, unless the output already goes to a file or a
     * pipe (scripts, MSYS2's shells). */
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN && AttachConsole(ATTACH_PARENT_PROCESS)) {
      FILE * f = nullptr;
      freopen_s(&f, "CONOUT$", "w", stdout);
      std::cout.clear();
    }
#endif
  }

  /* What burrtools takes; and the environment variables that concern it
   * (tools/envvars.h, which a test keeps complete). */
  void printHelp(void) {
    useTheConsole();
    std::cout <<
      "burrtools [options] [puzzle file ...]\n"
      "\n"
      "  puzzle file          opened once the window is up; the first that loads wins;\n"
      "                       \"-\" is a puzzle piped into standard input\n"
      "  --gallery            the component gallery (every control in every state)\n"
      "                       instead of the main window\n"
      "  --screenshot=<png>   save the window 1.5 s after the puzzle opened, then quit\n"
      "  --command=<key>      run a command once the window is up -- a key of the\n"
      "                       command table, e.g. export.stl; given more than once,\n"
      "                       the commands run in that order\n"
      "  --check-for-updates  ask GitHub for the latest release, print the result, quit\n"
      "  --self-check         check the program's invariants, print the result, quit\n"
      "  -h, --help           this help\n";
    btenv::print(std::cout, { btenv::Scope::QtGui, btenv::Scope::Gui, btenv::Scope::Solver });
    std::cout << "\nQt's own variables (QT_QPA_PLATFORM, QT_SCALE_FACTOR, QSG_*, ...) work as Qt\n"
                 "documents them.\n";
    std::cout.flush();
  }

  /* Exceptions must not unwind through Qt's event dispatch. One raised in C++
   * code Qt calls (a timer, an event filter) -- an internal error or any other
   * std::exception -- is caught here and handed to the same rescue path the
   * QML entry points use.
   *
   * It also receives the macOS "open this document" events (a Finder
   * double-click, a drop on the Dock icon), which go to the application
   * object.
   */
  class BurrToolsApplication : public QGuiApplication {
  public:
    using QGuiApplication::QGuiApplication;

    bool notify(QObject * receiver, QEvent * event) override {
      try {
        return QGuiApplication::notify(receiver, event);
      } catch (const std::exception & e) {
        if (App * app = App::instance())
          app->handleInternalError(e);
        return true;
      }
    }

  protected:
    bool event(QEvent * e) override {
      if (e->type() == QEvent::FileOpen) {
        if (App * app = App::instance())
          app->document()->requestOpenPath(static_cast<QFileOpenEvent *>(e)->file());
        return true;
      }
      return QGuiApplication::event(e);
    }
  };

#ifdef Q_OS_MACOS
  /* File > Settings… moves into the application menu (Qt matches its text),
   * where Qt names it "Preferences...". macOS since 13, and the legacy app,
   * say Settings…; the name is Qt's translatable string, renamed here.
   */
  class MacMenuNames : public QTranslator {
  public:
    QString translate(const char * context, const char * source, const char *, int) const override {
      if (qstrcmp(context, "MAC_APPLICATION_MENU") == 0 && qstrcmp(source, "Preferences...") == 0)
        return QStringLiteral("Settings…");
      return QString();
    }
    bool isEmpty(void) const override { return false; }
  };
#endif

  /* BURRTOOLS_RHI=d3d11|d3d12|vulkan|opengl|metal picks the 3D graphics API,
   * for A/B comparisons from one build (the repository's env-toggle
   * convention); unset, Qt picks the platform default (Direct3D 11 on
   * Windows, Metal on macOS, OpenGL or Vulkan on Linux).
   */
  void applyGraphicsApiOverride(void) {
    const QByteArray v = qgetenv("BURRTOOLS_RHI").toLower();
    if (v.isEmpty())
      return;
    struct { const char * name; QSGRendererInterface::GraphicsApi api; } table[] = {
      { "d3d11", QSGRendererInterface::Direct3D11 },
      { "d3d12", QSGRendererInterface::Direct3D12 },
      { "vulkan", QSGRendererInterface::Vulkan },
      { "opengl", QSGRendererInterface::OpenGL },
      { "metal", QSGRendererInterface::Metal },
    };
    for (const auto & t : table)
      if (v == t.name) {
        QQuickWindow::setGraphicsApi(t.api);
        return;
      }
    fprintf(stderr, "BURRTOOLS_RHI=%s is not one of d3d11, d3d12, vulkan, opengl, metal; ignored\n", v.constData());
  }
}

int main(int argc, char ** argv) {

  StartupTrace trace;
  // the window's Direct3D 11 device, made meanwhile (earlydevice.h); it
  // outlives the window
  EarlyGraphicsDevice earlyDevice;
  bt_assert_init();

  // wherever they are among the arguments, as burrTxt looks for -h; the
  // help wins
  bool help = false, check = false, updates = false;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0)
      help = true;
    else if (strcmp(argv[i], "--self-check") == 0)
      check = true;
    else if (strcmp(argv[i], "--check-for-updates") == 0)
      updates = true;
  }
  if (help) {
    printHelp();
    return 0;
  }

  if (updates) {
    useTheConsole();
    const int code = updatecheck::runCli(UpdateController::installedVersion().toStdString(),
                                         UpdateController::userAgent());
    fflush(stdout);
    return code;
  }

  // a headless invariant check for CI, before any window or QML exists
  if (check) {
    QString problems = selfCheck();
    if (!problems.isEmpty()) {
      fprintf(stderr, "self-check FAILED:\n%s\n", qPrintable(problems));
      return 1;
    }
    printf("self-check OK\n");
    return 0;
  }

  // fractional scales (125 %, 150 %) render at their real size, matching the
  // spec's dp model (implementation guide section 4)
  QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
  applyGraphicsApiOverride();
  /* A scripted run on a scratch settings file keeps out of the user's
   * caches: ours follow the settings file (PipelineCache), and Qt Quick's
   * own automatic one -- in the user's cache folder, used by windows other
   * than the main one -- is switched off. */
  if (!qEnvironmentVariableIsEmpty("BURRTOOLS_QT_SETTINGS") && !qEnvironmentVariableIsSet("QSG_RHI_DISABLE_DISK_CACHE"))
    qputenv("QSG_RHI_DISABLE_DISK_CACHE", "1");

  BurrToolsApplication qapp(argc, argv);
  trace.mark("application object");
  QGuiApplication::setApplicationName(QStringLiteral("BurrTools"));
  QGuiApplication::setOrganizationName(QStringLiteral("BurrTools"));
  QGuiApplication::setApplicationDisplayName(QStringLiteral("BurrTools"));
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
  /* The windows' icon. Windows takes it from the program (burrtools.rc), macOS
   * from the app bundle. Wayland asks for the desktop file of that name instead,
   * where one is installed (filetype.cpp can). */
  QIcon icon;
  for (const int size : {16, 22, 24, 32, 48, 64, 128, 256})
    icon.addFile(QStringLiteral(":/burrtools/linux/icons/hicolor/%1x%1/apps/burrtools.png").arg(size), QSize(size, size));
  QGuiApplication::setWindowIcon(icon);
  QGuiApplication::setDesktopFileName(QStringLiteral("burrtools"));
#endif
#ifdef Q_OS_MACOS
  MacMenuNames macMenuNames;
  QCoreApplication::installTranslator(&macMenuNames);
#endif

#ifdef Q_OS_WIN
  WindowBackground windowBackground;
  qapp.installNativeEventFilter(&windowBackground);
#endif

  // the Basic style is the one the spec re-skins completely
  QQuickStyle::setStyle(QStringLiteral("Basic"));

  /* BURRTOOLS_QT_SETTINGS names another settings file, so scripted runs
   * (screenshots, CI) never touch the user's own. */
  App app(QString::fromLocal8Bit(qgetenv("BURRTOOLS_QT_SETTINGS")), QString());
  trace.mark("controllers");

  QQmlApplicationEngine engine;
  engine.addImageProvider(QStringLiteral("icon"), new IconProvider);
  engine.addImageProvider(QStringLiteral("editglyph"), new EditGlyphProvider);
  QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &qapp,
                   [] { QCoreApplication::exit(2); }, Qt::QueuedConnection);
  // --gallery: the component gallery (every primitive in every state)
  // instead of the main window, for checking the look by eye
  const bool gallery = QCoreApplication::arguments().contains(QStringLiteral("--gallery"));
  engine.loadFromModule("BurrTools.Ui", gallery ? "Gallery" : "Main");
  if (engine.rootObjects().isEmpty())
    return 2;
  trace.mark("window created and shown");

  /* --screenshot=<file.png>: render the window once, save it and quit --
   * for documentation and for checking the GUI in CI without a person at
   * the screen. --command=<key> runs a command once the window is up (a
   * command table key such as "export.stl"), so a screenshot can show a
   * dialog. Every other argument (but --gallery) is a puzzle file; like
   * legacy, the first one that loads wins. Main.qml opens it after the
   * window's first frame, before it makes the workspace
   * (DocumentController::loadStartupFiles); the commands and the screenshot
   * wait for that. Qt has taken its own options (-platform, ...) out by
   * now; another one that starts with "-" is named on stderr and ignored,
   * not opened, but for "-" itself, the puzzle on standard input.
   */
  QString screenshot;
  QStringList commands;
  QStringList files;
  const QStringList args = QCoreApplication::arguments();
  for (qsizetype i = 1; i < args.size(); i++) {
    if (args.at(i).startsWith(QLatin1String("--screenshot=")))
      screenshot = args.at(i).mid(13);
    else if (args.at(i).startsWith(QLatin1String("--command=")))
      commands << args.at(i).mid(10);
    else if (args.at(i).startsWith(QLatin1String("-qmljsdebugger")))
      continue;           // qmlprofiler's, for Qt (a -Dqml_debug=true build), not a puzzle
    else if (args.at(i).startsWith(QLatin1String("-psn_")))
      continue;           // the process serial number older macOS adds for the Finder
    else if (args.at(i) == QLatin1String("--gallery"))
      continue;
    else if (args.at(i).startsWith(QLatin1Char('-')) && args.at(i) != QLatin1String("-"))
      fprintf(stderr, "burrtools: unknown option %s ignored (--help lists the options)\n", qPrintable(args.at(i)));
    else
      files << args.at(i);
  }
  DocumentController * doc = app.document();
  doc->setStartupFiles(files);

  auto * mainWindow = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
  earlyDevice.adopt(mainWindow);
  // Linux: the window manager's title bar dark with a dark theme (windowframe.h)
  windowframe::follow(mainWindow);
  QmlOutlines::installIfAsked(mainWindow);
  trace.mark("graphics device handed to the window");
  // ready: the puzzle opened, if any, has its mesh in the 3D view
  trace.watch(mainWindow, [&app, doc] {
    return !doc->startupFilesPending() && (!doc->startupFileLoaded() || app.viewport()->meshReady());
  });
  trace.watchBuilds(app.builds());
  /* the compiled pipelines kept between runs, in the user's cache folder
   * or beside a scratch settings file (BURRTOOLS_QT_SETTINGS); before the
   * first frame, which comes from the event loop */
  PipelineCache::configureWindow(mainWindow, PipelineCache::windowFile(app.settings()->file()));

  // the file the window shows: macOS gives the title its document icon
  auto showFile = [mainWindow, &app] { if (mainWindow) mainWindow->setFilePath(app.document()->filePath()); };
  QObject::connect(app.document(), &DocumentController::fileChanged, mainWindow, showFile);
  showFile();

  // once the files are opened (at once for the gallery, which opens none)
  QObject::connect(doc, &DocumentController::startupFilesLoaded, &qapp, [&app, mainWindow, commands, screenshot, gallery] {
    /* the update check at launch (UpdateController: at most daily, if on),
     * once the window is up and quiet; never in a scripted run (a
     * screenshot, a command, the gallery, a scratch settings file), which
     * must not reach the network */
    if (commands.isEmpty() && screenshot.isEmpty() && !gallery && qEnvironmentVariableIsEmpty("BURRTOOLS_QT_SETTINGS")) {
      QTimer::singleShot(2000, &app, [&app] { app.updates()->checkAtLaunch(); });
      // nor touch the user's file types
      filetype::describeChosen(filetype::standard());
    }
    // in the order given, each after the one before has had its animation (360 ms)
    for (qsizetype i = 0; i < commands.size(); i++)
      QTimer::singleShot(300 + int(i) * 450, &app, [&app, command = commands.at(i)] { app.commands()->trigger(command); });
    if (!screenshot.isEmpty())
      QTimer::singleShot(1500 + int(commands.size()) * 450, &app, [mainWindow, screenshot] {
        if (!mainWindow->grabWindow().save(screenshot))
          fprintf(stderr, "could not write %s\n", qPrintable(screenshot));
        QCoreApplication::exit(0);
      });
  }, Qt::SingleShotConnection);
  if (gallery)
    doc->loadStartupFiles();

  trace.mark("event loop");
  return qapp.exec();
}
