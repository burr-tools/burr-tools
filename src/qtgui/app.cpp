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
#include "app.h"
#include "guarded.h"
#include "commandcontroller.h"
#include "documentcontroller.h"
#include "inputlog.h"
#include "layoutcontroller.h"
#include "logcontroller.h"
#include "settingscontroller.h"
#include "shapesmodel.h"
#include "statuscontroller.h"
#include "theme.h"

#include "../uicore/windowplacement.h"

#include "../lib/puzzle.h"
#include "../lib/voxel.h"
#include "../tools/gzstream.h"
#include "../tools/xml.h"

#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QProcess>
#include <QQmlEngine>
#include <QScreen>
#include <QSysInfo>
#include <QThread>

#include <filesystem>

#ifndef BURRTOOLS_VERSION
#define BURRTOOLS_VERSION "unknown"
#endif

namespace {
  App * s_app = nullptr;
}

bool App::registerBundledFonts(void) {
  static const bool done = [] {
    bool any = false;
    for (const char * file : { ":/burrtools/fonts/selawk.ttf", ":/burrtools/fonts/selawksb.ttf", ":/burrtools/fonts/selawkb.ttf" })
      any = QFontDatabase::addApplicationFont(QString::fromLatin1(file)) >= 0 || any;
    return any && QFontDatabase::hasFamily(QStringLiteral("Selawik"));
  }();
  return done;
}

App::App(const QString & settingsFile, const QString & legacySettingsFile, QObject * parent) :
  QObject(parent)
{
  s_app = this;

  // the theme first: the settings push the saved theme and density into it
  m_theme = Theme::instance() ? Theme::instance() : new Theme(this);

  // the spec's font stack (Segoe UI on Windows), not whatever the platform
  // plugin defaults to -- the headless test platform has no sensible default
  if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
    QFont font = QGuiApplication::font();
#ifdef Q_OS_WIN
    /* One family, the stack's first (Segoe UI, on every Windows). A font
     * with fallback families makes Qt build its fallback list at the first
     * text -- every installed font, read one by one under one lock: 0.3-0.8 s
     * at each start (676 fonts, 2026-10). With one family it is built only
     * when a character is missing, which the UI's own text never is
     * (TestTheme::uiTextNeedsNoFallbackFont); a name in another script
     * still finds its font then. */
    font.setFamilies({ m_theme->fontFamilies().constFirst() });
#elif defined(Q_OS_MACOS)
    font.setFamilies(m_theme->fontFamilies());
#else
    /* Linux and the other Unix desktops have none of the stack's families as
     * a rule, and fontconfig's default sans (DejaVu Sans, mostly) is up to a
     * quarter wider than Segoe UI, which the cards are measured against: a
     * label that fits on Windows is cut there (PR #213, 2026-11-28). Selawik,
     * Microsoft's open font with Segoe UI's metrics, comes with the program
     * (resources/fonts) and goes first; a character it lacks (→, −) comes
     * from the families after it, or fontconfig's fallback. */
    QStringList families = m_theme->fontFamilies();
    if (registerBundledFonts())
      families.prepend(QStringLiteral("Selawik"));
    font.setFamilies(families);
#endif
    QGuiApplication::setFont(font);
  }
  m_settings = new SettingsController(settingsFile, legacySettingsFile, this);
  m_document = new DocumentController(this);
  // before the others: it hears of an edit first, and a refusal before it is flashed
  m_log = new LogController(m_document, this);
  m_layout = new LayoutController(m_settings, this);
  m_status = new StatusController(this);
  m_shapes = new ShapesModel(m_document, this);
  m_colours = new ColoursModel(m_document, m_shapes, this);
  m_editor = new EditorController(m_document, m_shapes, m_colours, m_status, this);
  // Area mode is remembered, as legacy's "rubberband" is
  m_editor->setAreaMode(m_settings->areaMode());
  connect(m_editor, &EditorController::areaModeChanged, this, [this] { m_settings->setAreaMode(m_editor->areaMode()); });
  m_puzzle = new PuzzleController(m_settings, m_document, m_shapes, m_layout, this);
  m_solver = new SolverController(m_settings, m_document, m_layout, m_puzzle, this);
  m_viewport = new ViewportController(m_settings, m_document, m_shapes, m_layout, m_editor, m_puzzle, m_solver, this);
  m_pieceView = new PieceViewController(m_settings, m_document, m_layout, m_puzzle, m_viewport, this);
  m_document->setBusyStopRequest([this] { m_solver->stopAll(); });
  m_inspector = new InspectorController(m_settings, m_document, m_shapes, m_editor, m_viewport, this);
  m_commands = new CommandController(m_settings, m_document, m_layout, m_viewport, m_editor, m_shapes, m_puzzle, this);
  connect(m_shapes, &ShapesModel::flashRequested, m_status, &StatusController::flash);
  connect(m_colours, &ColoursModel::flashRequested, m_status, &StatusController::flash);
  connect(m_editor, &EditorController::flashRequested, m_status, &StatusController::flash);
  connect(m_inspector, &InspectorController::flashRequested, m_status, &StatusController::flash);
  connect(m_puzzle, &PuzzleController::flashRequested, m_status, &StatusController::flash);
  connect(m_puzzle, &PuzzleController::announceRequested, m_status, &StatusController::announce);
  connect(m_solver, &SolverController::flashRequested, m_status, &StatusController::flash);
  connect(m_solver, &SolverController::announceRequested, m_status, &StatusController::announce);
  connect(m_document, &DocumentController::busyRefused, m_log, &LogController::refused);
  connect(m_document, &DocumentController::busyRefused, m_status, &StatusController::flash);
  connect(m_document, &DocumentController::flashRequested, m_status, &StatusController::flash);
  // the solutions a problem holds: the Puzzle lists count them
  connect(m_document, &DocumentController::resultsChanged, m_puzzle, &PuzzleController::refresh);
  // a piece the solver could place nowhere: shown in Entities, as legacy does
  connect(m_solver, &SolverController::shapeRequested, this, [this](int shape) {
    m_layout->setWorkspace(LayoutController::Entities);
    m_shapes->select(shape);
  });
  connect(m_document, &DocumentController::documentReplaced, m_status, &StatusController::endFlash);
  m_tools = new ToolsController(m_document, this);
  m_stl = new StlExportController(m_settings, m_document, m_shapes, this);
  m_puzzleCad = new PuzzleCadExportController(m_document, m_shapes, m_puzzle, this);
  m_images = new ImageExportController(m_settings, m_document, m_shapes, this);
  m_cues = new KeyboardCues(this);
  m_builds = new BuildQueue(this);
  /* the first of the work left for later: Puzzle's lists, which follow the
   * puzzle only while Puzzle shows, so that its cards made in the background
   * (Main.qml) hold the puzzle's rows */
  m_builds->post(m_puzzle, [p = m_puzzle] { p->prepare(); return BuildQueue::Step::Done; }, false);
  // the menus' access keys, for Alt (none on macOS, whose labels carry none)
  {
    QString keys;
    for (const QVariant & m : m_commands->menuBar()) {
      const QString label = m.toMap().value(QStringLiteral("label")).toString();
      const qsizetype amp = label.indexOf(u'&');
      keys += (amp >= 0 && amp + 1 < label.size()) ? label.at(amp + 1) : QChar(u' ');
    }
    m_cues->setMenuKeys(keys.trimmed().isEmpty() ? QString() : keys);
    m_cues->setBlockedBy([this] { return m_commands->blocked(); });
  }
  m_updates = new UpdateController(m_settings, this);
  connect(m_commands, &CommandController::checkForUpdatesRequested, m_updates, &UpdateController::checkNow);
  m_popupStyle = new PopupWindowStyle(this);
  m_nativeDialogs = new NativeDialogs(this);
  connectLog();
  m_document->setWindowOpener([](const QString & path) {
    // each puzzle has a process of its own. An AppImage's program goes with
    // the process that mounted it: the image itself is started again
    const QString image = qEnvironmentVariable("APPIMAGE");
    return QProcess::startDetached(image.isEmpty() ? QCoreApplication::applicationFilePath() : image, { path });
  });

  m_document->session().setUndoDepth(unsigned(m_settings->undoDepth()));
  connect(m_settings, &SettingsController::changed, this, [this] {
    m_document->session().setUndoDepth(unsigned(m_settings->undoDepth()));
  });

  connect(m_shapes, &ShapesModel::selectedChanged, this, &App::updateStatusText);
  connect(m_shapes, &ShapesModel::countChanged, this, &App::updateStatusText);
  connect(m_document, &DocumentController::documentReplaced, this, &App::updateStatusText);
  connect(m_document, &DocumentController::historyApplied, this, &App::updateStatusText);
  connect(m_document, &DocumentController::puzzleEdited, this, [this](int, DocumentController::Change c) {
    if (c != DocumentController::Change::Label && c != DocumentController::Change::Palette)
      updateStatusText();
  });
  connect(m_layout, &LayoutController::changed, this, &App::updateStatusText);
  connect(m_puzzle, &PuzzleController::problemChanged, this, &App::updateStatusText);
  connect(m_puzzle, &PuzzleController::stateChanged, this, &App::updateStatusText);
  connect(m_solver, &SolverController::runChanged, this, &App::updateStatusText);
  connect(m_solver, &SolverController::problemChanged, this, &App::updateStatusText);
  updateStatusText();
}

/* An export's failure: an entry is one line, and what more there is -- a
 * path, an error for each file -- a detail of it, as of a message box. */
static void logExportFailure(const QString & text, const QString & why) {
  const QString line = why.section(QLatin1Char('\n'), 0, 0, QString::SectionSkipEmpty);
  QList<LogLine> details;
  if (line != why)
    details << LogLine{ App::tr("Message"), why };
  logEvent(btui::LogCategory::File, text.arg(line), details, btui::LogLevel::Error);
}

/* What the log hears besides the document's edits, which it follows itself,
 * and what the controllers tell it (logEvent). */
void App::connectLog(void) {
  using btui::LogCategory;
  using btui::LogLevel;
  connect(m_status, &StatusController::flashed, m_log, &LogController::flash);
  connect(m_commands, &CommandController::logToggleRequested, m_log, [this] { m_log->setOpen(!m_log->isOpen()); });
  connect(m_log, &LogController::openChanged, m_commands, [this] { m_commands->setLogOpen(m_log->isOpen()); });
  // the message boxes
  connect(m_document, &DocumentController::messageRequested, m_log, [this](const QString & title, const QString & text) {
    // a puzzle's comment shown as it opens is no complaint
    m_log->message(title, text, title == tr("Comment") ? LogLevel::Info : LogLevel::Warning);
  });
  connect(m_document, &DocumentController::dropFailed, m_log, [this](const QString & title, const QString & text) {
    m_log->message(title, text, LogLevel::Warning);
  });
  connect(m_solver, &SolverController::messageRequested, m_log, [this](const QString & title, const QString & text) {
    m_log->message(title, text, LogLevel::Warning);
  });
  connect(m_updates, &UpdateController::message, m_log, [this](const QString & title, const QString & text) {
    m_log->message(title, text, LogLevel::Info);
  });
  connect(m_updates, &UpdateController::offer, m_log, [this](const QString & heading) {
    m_log->message(tr("Updates"), heading, LogLevel::Info);
  });
  // the exports
  connect(m_stl, &StlExportController::exported, m_log, [](const QString & file) {
    logEvent(LogCategory::File, tr("STL exported"), { { tr("File"), file } });
  });
  connect(m_stl, &StlExportController::failed, m_log, [](const QString & why) {
    logExportFailure(tr("STL export failed: %1"), why);
  });
  connect(m_puzzleCad, &PuzzleCadExportController::exported, m_log, [](const QString & file) {
    logEvent(LogCategory::File, tr("puzzlecad file exported"), { { tr("File"), file } });
  });
  connect(m_puzzleCad, &PuzzleCadExportController::failed, m_log, [](const QString & why) {
    logExportFailure(tr("puzzlecad export failed: %1"), why);
  });
  connect(m_images, &ImageExportController::finished, m_log, [](int pages, const QString & first) {
    logEvent(LogCategory::File, pages == 1 ? tr("Image exported") : tr("%1 images exported").arg(pages), { { tr("File"), first } });
  });
  connect(m_images, &ImageExportController::failed, m_log, [](const QString & why) {
    logExportFailure(tr("Image export failed: %1"), why);
  });
  // last of the event filters, so the first to hear: KeyboardCues keeps some keys to itself
  m_inputLog = new InputLog(this);
  logEvent(LogCategory::File, tr("BurrTools %1 started with a new %2 puzzle").arg(version(), m_document->gridTypeName()),
           { { tr("Qt"), QString::fromLatin1(qVersion()) },
             { tr("System"), QSysInfo::prettyProductName() + QStringLiteral(", ") + QSysInfo::currentCpuArchitecture() },
             { tr("Processor threads"), QString::number(QThread::idealThreadCount()) },
             { tr("Settings file"), QDir::toNativeSeparators(m_settings->file()) } });
}

App::~App() {
  // the solver and an analysis read the document, which goes with the
  // children below in the order they were made, before them: stop them first
  m_solver->stopAndWait();
  if (s_app == this)
    s_app = nullptr;
}

QVariantMap App::windowPlacement(int minWidth, int minHeight) const {
  std::optional<btui::WindowRect> saved;
  const QVariantMap g = m_settings->windowGeometry();
  if (!g.isEmpty())
    saved = btui::WindowRect{ g.value(QStringLiteral("x")).toInt(), g.value(QStringLiteral("y")).toInt(),
                              g.value(QStringLiteral("width")).toInt(), g.value(QStringLiteral("height")).toInt() };
  std::vector<btui::WindowRect> screens, freeAreas;
  for (const QScreen * s : QGuiApplication::screens()) {
    const QRect r = s->geometry(), f = s->availableGeometry();
    screens.push_back({ r.x(), r.y(), r.width(), r.height() });
    freeAreas.push_back({ f.x(), f.y(), f.width(), f.height() });
  }
  const btui::WindowSize least = btui::windowMinimum({ minWidth, minHeight }, freeAreas);
  const QRect a = availableGeometry();
  const btui::WindowPlacement p = btui::placeWindow(saved, g.value(QStringLiteral("maximized")).toBool(), screens,
                                                    { a.x(), a.y(), a.width(), a.height() }, least.width, least.height);
  return {
    { QStringLiteral("x"), p.rect.x }, { QStringLiteral("y"), p.rect.y },
    { QStringLiteral("width"), p.rect.width }, { QStringLiteral("height"), p.rect.height },
    { QStringLiteral("maximized"), p.maximized }, { QStringLiteral("restored"), p.restored },
    { QStringLiteral("minimumWidth"), least.width }, { QStringLiteral("minimumHeight"), least.height },
  };
}

QStringList App::assetNames(const QString & folder) const {
  QStringList out;
  for (const QString & f : QDir(QStringLiteral(":/burrtools/") + folder).entryList({ QStringLiteral("*.svg") }, QDir::Files, QDir::Name))
    out.append(f.chopped(4));
  return out;
}

QRect App::availableGeometry(void) const {
  const QScreen * s = QGuiApplication::primaryScreen();
  return s ? s->availableGeometry() : QRect(0, 0, 1280, 800);
}

App * App::instance(void) {
  return s_app;
}

/* QML's singleton factory. main() makes the App before it loads any QML;
 * without one, QML gets null and reports the singleton, not a crash here. */
App * App::create(QQmlEngine *, QJSEngine *) {
  if (s_app)
    QJSEngine::setObjectOwnership(s_app, QJSEngine::CppOwnership);
  return s_app;
}

QString App::version(void) const {
  return QStringLiteral(BURRTOOLS_VERSION);
}

/* The live status sentence. Entities shows the selected shape's counts
 * (legacy StatPieceInfo), Puzzle the problem's totals (legacy
 * StatProblemInfo), the Solver the run's (C21).
 */
void App::updateStatusText(void) {
  const puzzle_c & p = m_document->session().puzzle();
  const int s = m_shapes->selected();
  if (m_layout->workspace() == LayoutController::Entities && s >= 0 && unsigned(s) < p.getNumberOfShapes()) {
    const voxel_c * v = p.getShape(unsigned(s));
    m_status->setLiveText(StatusController::shapeText(unsigned(s), v->countState(voxel_c::VX_FILLED),
                                                      v->countState(voxel_c::VX_VARIABLE)));
  } else if (m_layout->workspace() == LayoutController::Puzzle) {
    m_status->setLiveText(m_puzzle->statusText());
  } else if (m_layout->workspace() == LayoutController::Solver) {
    m_status->setLiveText(m_solver->statusText());
  } else {
    m_status->setLiveText(QString());
  }
}

/* Legacy writes __rescue.xmpuzzle to the working directory, which is "/" for
 * an app started from the Finder and often read-only on Windows. Here it goes
 * beside the open puzzle, where its owner looks for it, else -- an unsaved
 * puzzle, or a folder that cannot be written -- beside the settings file.
 *
 * The puzzle has just failed an internal check, so writing it may throw too:
 * that is a failed save, never a second exception out of the catch handler
 * this runs in.
 */
QString App::rescueSave(void) {
  // nothing else may write the puzzle while it is saved; stopping reports
  // its own errors here again, so once only
  static bool rescuing = false;
  if (!rescuing) {
    rescuing = true;
    try {
      m_solver->stopAndWait();
    } catch (...) {
    }
    rescuing = false;
  }
  QStringList folders;
  const std::filesystem::path & open = m_document->session().fileName();
  if (!open.empty())
    folders << QString::fromStdU16String(open.parent_path().u16string());
  folders << QFileInfo(m_settings->file()).absolutePath();

  for (const QString & folder : folders) {
    const QString name = QDir(folder).absoluteFilePath(QStringLiteral("__rescue.xmpuzzle"));
    try {
      ogzstream ostr(std::filesystem::path(name.toStdU16String()));
      if (!ostr.rdbuf()->is_open())
        continue;
      m_document->session().puzzle().save(ostr);
      ostr.close();
      if (ostr)
        return QDir::toNativeSeparators(name);
    } catch (...) {
      // the next folder, or no rescue file
    }
  }
  return QString();
}

void App::handleInternalError(const std::exception & e) {
  QString saved = rescueSave();
  if (m_log)
    m_log->internalError(e, saved);
  QString msg = QStringLiteral("I'm sorry there is a bug in this program. It needs to be closed.\n\n%1\n\n")
                  .arg(QString::fromLocal8Bit(e.what()));
  msg += saved.isEmpty() ? QStringLiteral("The puzzle could not be saved.")
                         : QStringLiteral("The current puzzle was saved to '%1'.").arg(saved);
  emit internalError(msg);
}

void reportInternalError(const std::exception & e) {
  if (App * app = App::instance())
    app->handleInternalError(e);
}
