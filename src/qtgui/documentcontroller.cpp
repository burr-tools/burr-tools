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
#include "documentcontroller.h"
#include "guarded.h"
#include "localpath.h"

#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../uicore/problemlist.h"

#include <QDir>
#include <QFileInfo>

#include <cmath>
#include <utility>

namespace {

  std::filesystem::path toPath(const QString & s) {
    return std::filesystem::path(s.toStdU16String());
  }

  QString fromPath(const std::filesystem::path & p) {
    return QString::fromStdU16String(p.u16string());
  }

  // a writer that throws is a failed save, never an exception out of a slot
  bool saveCatching(btui::DocumentSession & session) {
    try {
      return session.save();
    } catch (const std::exception &) {
      return false;
    }
  }
}

DocumentController::DocumentController(QObject * parent) : QObject(parent) {
  // an edit waiting for the solutions warning was an edit of the document that went
  connect(this, &DocumentController::documentReplaced, this, [this] { m_heldEdit = nullptr; });
  m_session.setStageAbove(kStageAbove);
  m_session.setOpenAsyncAbove(kOpenAsyncAbove);
  m_loadPoll = new QTimer(this);
  m_loadPoll->setInterval(100);
  connect(m_loadPoll, &QTimer::timeout, this, [this] { guarded([&] { pollLoading(); }); });
}

QString DocumentController::loadProgressText(void) const {
  // whole percents, and never "100 %" before the end
  return tr("%1 %").arg(int(std::floor(loadProgress() * 100.0)));
}

void DocumentController::pollLoading(void) {
  if (!m_session.loadingSolutions()) {
    endLoading();              // stopped with its document
    return;
  }
  const btui::DocumentSession::LoadEnd e = m_session.finishLoading();
  if (!e.done) {
    emit loadChanged();        // how far
    return;
  }
  endLoading();
  if (!e.error.empty()) {
    // a file that does not load: the document is a new one, as when nothing loads
    emit documentReplaced();
    emit fileChanged();
    emit stateChanged();
    emit messageRequested(tr("Open"), QString::fromStdString(e.error));
    return;
  }
  emit resultsChanged();
  unsigned n = 0;
  const puzzle_c & p = m_session.puzzle();
  for (unsigned k = 0; k < p.getNumberOfProblems(); k++) {
    auto lock = p.getProblem(k)->lockSolutions();
    n += p.getProblem(k)->getNumberOfSavedSolutions();
  }
  emit flashRequested(n == 1 ? tr("1 solution read") : tr("%1 solutions read").arg(n));
  if (e.skipped > 0) {
    /* the others are in; a save writes the puzzle without these, as one
     * that removes them would */
    const QString left = e.skipped == 1 ? tr("1 solution in the file could not be read and was left out.")
                                        : tr("%1 solutions in the file could not be read and were left out.").arg(e.skipped);
    emit messageRequested(tr("Open"), tr("%1 Saving the puzzle writes it without them.\n\n%2")
                                        .arg(left, QString::fromStdString(e.skipError)));
  }
}

void DocumentController::endLoading(void) {
  m_loadPoll->stop();
  if (!m_loading)
    return;
  changingBusy([&] { m_loading = false; });
  emit loadChanged();
}

QString DocumentController::fileName(void) const {
  return QFileInfo(fromPath(m_session.fileName())).fileName();
}

QString DocumentController::filePath(void) const {
  return QDir::toNativeSeparators(fromPath(m_session.fileName()));
}

/* Each platform's convention for a document window: the document's name
 * without its extension, then the application. Windows: "*Name - BurrTools"
 * (the star while unsaved, as Notepad does); Linux desktops: "*Name –
 * BurrTools"; macOS: the name alone -- the menu bar names the application --
 * and "Name — Edited" while unsaved.
 */
QString DocumentController::windowTitle(void) const {
  const QString name = m_session.fileName().empty() ? tr("Untitled")
                                                    : QFileInfo(fileName()).completeBaseName();
  const bool dirty = m_session.isModified();
#if defined(Q_OS_MACOS)
  return dirty ? tr("%1 — Edited").arg(name) : name;
#elif defined(Q_OS_WIN)
  return (dirty ? QStringLiteral("*") : QString()) + name + QStringLiteral(" - BurrTools");
#else
  return (dirty ? QStringLiteral("*") : QString()) + name + QStringLiteral(" – BurrTools");
#endif
}

QUrl DocumentController::folder(void) const {
  if (m_session.fileName().empty())
    return QUrl::fromLocalFile(QDir::currentPath());
  return QUrl::fromLocalFile(QFileInfo(fromPath(m_session.fileName())).absolutePath());
}

int DocumentController::gridType(void) const {
  return int(m_session.puzzle().getGridType()->getType());
}

QString DocumentController::gridTypeName(void) const {
  return gridTypeDisplayName(gridType());
}

QString DocumentController::gridTypeDisplayName(int type) {
  switch (type) {
    case gridType_c::GT_BRICKS:           return QStringLiteral("Brick");
    case gridType_c::GT_TRIANGULAR_PRISM: return QStringLiteral("Triangular Prism");
    case gridType_c::GT_SPHERES:          return QStringLiteral("Spheres");
    case gridType_c::GT_RHOMBIC:          return QStringLiteral("Rhombic Tetrahedra");
    case gridType_c::GT_TETRA_OCTA:       return QStringLiteral("Tetrahedra-Octahedra");
    default:                              return QString();
  }
}

QString DocumentController::comment(void) const {
  return QString::fromStdString(m_session.puzzle().getComment());
}

void DocumentController::setPending(Pending p) {
  m_pending = p;
  if (p == Pending::None) {
    m_pendingPath.clear();
    m_continueAfterSaveAs = false;
    m_quitAfterStop = false;
  }
  emit stateChanged();
}

/* Begin a flow that would replace or close the document: ask about unsaved
 * changes first, the way legacy confirmDiscard() does. A flow already
 * waiting for an answer is not stacked on -- the first one wins, as legacy
 * openFromSystem() does for repeated open requests.
 */
void DocumentController::start(Pending p, const char * action) {
  guarded([&] {
    if (m_pending != Pending::None) {
      if (m_quitAfterStop)
        emit flashRequested(tr("Stopping the solver before quitting…"));
      return;
    }
    /* quitting stops the solver first; the other flows replace the puzzle
     * it reads. Not waited for here: a disassembly in progress runs to its
     * end, and the window must draw on meanwhile (continueQuit) */
    if (p == Pending::Quit && m_busy && m_requestStop) {
      setPending(p);
      m_quitAfterStop = true;
      emit flashRequested(tr("Stopping the solver before quitting…"));
      m_requestStop();
      return;
    }
    if (refuseWhileBusy(true))
      return;
    setPending(p);
    if (m_session.isModified())
      emit confirmDiscardRequested(QString::fromLatin1(action));
    else
      proceed();      // may open a file (requestOpenPath)
  });
}

void DocumentController::continueQuit(void) {
  guarded([&] {
    if (!m_quitAfterStop || m_pending != Pending::Quit || m_busy)
      return;
    m_quitAfterStop = false;
    if (refuseWhileBusy(true)) {
      setPending(Pending::None);
      return;
    }
    if (m_session.isModified())
      emit confirmDiscardRequested(QStringLiteral("quit"));
    else
      proceed();
  });
}

void DocumentController::proceed(void) {
  switch (m_pending) {
    case Pending::New:
      emit newFileTypeRequested();
      break;
    case Pending::Open:
      emit openFileRequested();
      break;
    case Pending::Import:
      emit importFileRequested();
      break;
    case Pending::Quit:
      setPending(Pending::None);
      emit quitApproved();
      break;
    case Pending::OpenPath: {
      // loadPath() reports a failure itself
      QString path = m_pendingPath;
      setPending(Pending::None);
      loadPath(path);
      break;
    }
    case Pending::None:
      break;
  }
}

void DocumentController::requestNew(void) { start(Pending::New, "create a new puzzle"); }
void DocumentController::requestOpen(void) { start(Pending::Open, "open another puzzle"); }
void DocumentController::requestImport(void) { start(Pending::Import, "import another puzzle"); }
void DocumentController::requestQuit(void) { start(Pending::Quit, "quit"); }

void DocumentController::requestOpenPath(const QString & path) {
  if (m_pending != Pending::None || refuseWhileBusy(true))
    return;
  m_pendingPath = path;
  start(Pending::OpenPath, "open that puzzle");
}

void DocumentController::resolveDiscard(int choice) {
  guarded([&] {
    if (m_pending == Pending::None)
      return;

    switch (choice) {
      case Discard:
        proceed();
        break;

      case Save:
        // never while the solver writes the puzzle (Quit stopped it already)
        if (refuseWhileBusy()) {
          setPending(Pending::None);
          break;
        }
        if (m_session.fileName().empty()) {
          m_continueAfterSaveAs = true;
          emit saveAsRequested();
        } else if (saveCatching(m_session)) {
          emit stateChanged();
          proceed();
        } else {
          // the work must not be thrown away after a failed save
          setPending(Pending::None);
          emit messageRequested(tr("Save"), tr("The puzzle could not be saved."));
        }
        break;

      default:
        setPending(Pending::None);
        break;
    }
  });
}

void DocumentController::newDocument(int type) {
  guarded([&] {
    if (refuseWhileBusy(true)) {
      setPending(Pending::None);
      return;
    }
    if (type < 0 || type >= gridType_c::GT_NUM_GRIDS)
      type = gridType_c::GT_BRICKS;
    endOpening();
    m_session.newDocument(gridType_c::gridType(type));
    endLoading();
    if (m_pending == Pending::New)
      setPending(Pending::None);
    emit documentReplaced();
    emit fileChanged();
    emit stateChanged();
  });
}

void DocumentController::finishLoad(const btui::DocumentSession::LoadResult & r, const QString & path) {
  if (!r.ok) {
    emit messageRequested(tr("Open"), r.error.empty() ? tr("Could not open %1").arg(path)
                                                      : QString::fromStdString(r.error));
    return;
  }

  emit documentReplaced();
  emit fileChanged();
  emit stateChanged();

  if (r.containsStartedSearch)
    emit messageRequested(tr("Open"), tr("This puzzle file contains started but not finished search for solutions."));
  if (r.showComment)
    emit messageRequested(tr("Comment"), comment());
}

void DocumentController::setStartupFiles(const QStringList & files) {
  m_startupFiles = files;
}

void DocumentController::loadStartupFiles(void) {
  m_startupQueue = std::exchange(m_startupFiles, {});
  nextStartupFile();
}

void DocumentController::nextStartupFile(void) {
  guarded([&] {
    while (!m_startupQueue.isEmpty()) {
      const QString f = m_startupQueue.takeFirst();
      // "-" is the puzzle on standard input, read at once
      if (f == QLatin1String("-") ? loadStdin() : loadPath(f)) {
        if (m_opening) {
          m_startupWaiting = true;   // finishOpen() goes on from here
          return;
        }
        m_startupLoaded = true;
        m_startupQueue.clear();
      }
    }
  });
  if (m_opening)
    return;
  m_startupWaiting = false;
  emit startupFilesLoaded();
}

bool DocumentController::loadPath(const QString & path) {
  btui::DocumentSession::LoadResult r;
  endOpening();                  // a file being opened before goes
  const int generation = m_openGeneration;
  try {
    // a large file is read on a thread: its end comes back here, queued
    r = m_session.beginLoad(toPath(path), [this, generation] {
      QMetaObject::invokeMethod(this, [this, generation] {
        if (generation == m_openGeneration && m_opening)
          guarded([&] { finishOpen(); });
      }, Qt::QueuedConnection);
    });
  } catch (const std::exception & e) {
    r.ok = false;
    r.error = e.what();
  }
  if (r.opening) {
    // the window goes on drawing the document it has until then
    m_openingPath = path;
    changingBusy([&] { m_opening = true; });
    emit openingChanged();
    emit flashRequested(tr("Opening %1…").arg(QFileInfo(path).fileName()));
    return true;
  }
  adoptLoad(r, path);
  return r.ok;
}

void DocumentController::finishOpen(void) {
  btui::DocumentSession::LoadResult r;
  try {
    r = m_session.finishOpening();
  } catch (const std::exception & e) {
    r.ok = false;
    r.error = e.what();
  }
  const QString path = m_openingPath;
  changingBusy([&] { m_opening = false; });
  emit openingChanged();
  adoptLoad(r, path);
  if (m_startupWaiting) {
    if (r.ok) {
      m_startupLoaded = true;
      m_startupQueue.clear();
    }
    nextStartupFile();
  }
}

void DocumentController::endOpening(void) {
  m_openGeneration++;            // an end already on its way is not this one's
  if (!m_opening)
    return;
  m_session.cancelOpening();
  changingBusy([&] { m_opening = false; });
  emit openingChanged();
}

void DocumentController::adoptLoad(const btui::DocumentSession::LoadResult & r, const QString & path) {
  // the views hear of the new document knowing whether its solutions are in
  if (m_session.loadingSolutions() && !m_loading) {
    changingBusy([&] { m_loading = true; });
    m_loadPoll->start();
    emit loadChanged();
  } else if (!m_session.loadingSolutions())
    endLoading();
  finishLoad(r, path);
}

bool DocumentController::loadStdin(void) {
  btui::DocumentSession::LoadResult r;
  try {
    r = m_session.loadStdin();
  } catch (const std::exception & e) {
    r.ok = false;
    r.error = e.what();
  }
  finishLoad(r, tr("standard input"));
  return r.ok;
}

void DocumentController::openFile(const QUrl & file) {
  guarded([&] {
    if (m_pending == Pending::Open)
      setPending(Pending::None);
    if (refuseWhileBusy(true))
      return;
    const QString path = localPath(file);
    if (path.isEmpty()) {
      emit messageRequested(tr("Open"), tr("Could not open %1").arg(file.toDisplayString()));
      return;
    }
    loadPath(path);
  });
}

void DocumentController::importFile(const QUrl & file) {
  guarded([&] {
    if (m_pending == Pending::Import)
      setPending(Pending::None);
    if (refuseWhileBusy(true))
      return;
    const QString path = localPath(file);
    if (path.isEmpty()) {
      emit messageRequested(tr("Import"), tr("Could not open %1").arg(file.toDisplayString()));
      return;
    }
    btui::DocumentSession::LoadResult r;
    endOpening();
    try {
      r = m_session.importPuzzleSolver3D(toPath(path));
    } catch (const std::exception & e) {
      r.ok = false;
      r.error = e.what();
    }
    if (!m_session.loadingSolutions())
      endLoading();              // the import replaced the document being read
    if (!r.ok) {
      emit messageRequested(tr("Import"), QString::fromStdString(r.error));
      return;
    }
    emit documentReplaced();
    emit fileChanged();
    emit stateChanged();
  });
}

void DocumentController::save(void) {
  guarded([&] {
    // the solver changes the problem as it writes (legacy cb_Save)
    if (refuseWhileBusy())
      return;
    if (m_session.fileName().empty()) {
      emit saveAsRequested();
      return;
    }
    if (!saveCatching(m_session))
      emit messageRequested(tr("Save"), tr("The puzzle was NOT saved."));
    emit stateChanged();
  });
}

void DocumentController::requestSaveAs(void) {
  if (refuseWhileBusy())
    return;
  emit saveAsRequested();
}

void DocumentController::saveAsFile(const QUrl & file) {
  guarded([&] {
    if (refuseWhileBusy()) {
      if (m_continueAfterSaveAs)
        setPending(Pending::None);
      return;
    }
    const QString path = localPath(file);
    bool ok = false;
    try {
      ok = !path.isEmpty() && m_session.saveAs(toPath(path));
    } catch (const std::exception &) {
      ok = false;
    }

    if (!ok) {
      if (m_continueAfterSaveAs)
        setPending(Pending::None);
      emit messageRequested(tr("Save"), tr("The puzzle was NOT saved."));
      emit stateChanged();
      return;
    }

    emit fileChanged();
    emit stateChanged();

    if (m_continueAfterSaveAs) {
      m_continueAfterSaveAs = false;
      proceed();      // may open the pending file
    }
  });
}

void DocumentController::cancelFlow(void) {
  if (m_pending != Pending::None)
    setPending(Pending::None);
}

void DocumentController::undo(void) {
  guarded([&] {
    if (!m_session.canUndo() || refuseWhileBusy())
      return;
    // the history keeps no solutions: the session's one warning first
    if (!mayCostSolutions(m_session.undoCostsSolutions(), [this] { undo(); }))
      return;
    emit aboutToApplyHistory();
    const bool wasStroke = m_session.inStroke();
    auto r = m_session.undo();
    m_restored = r.selection;
    if (wasStroke)
      emit strokeInterrupted();
    emit historyApplied(int(r.tab), r.selectedShape == puzzleHistory_c::NO_SHAPE ? -1 : int(r.selectedShape));
    emit stateChanged();
  });
}

void DocumentController::redo(void) {
  guarded([&] {
    if (!m_session.canRedo() || refuseWhileBusy())
      return;
    if (!mayCostSolutions(m_session.redoCostsSolutions(), [this] { redo(); }))
      return;
    emit aboutToApplyHistory();
    const bool wasStroke = m_session.inStroke();
    auto r = m_session.redo();
    m_restored = r.selection;
    if (wasStroke)
      emit strokeInterrupted();
    emit historyApplied(int(r.tab), r.selectedShape == puzzleHistory_c::NO_SHAPE ? -1 : int(r.selectedShape));
    emit stateChanged();
  });
}

void DocumentController::setComment(const QString & text) {
  guarded([&] {
    m_session.setComment(text.toStdString());
    emit stateChanged();
  });
}

bool DocumentController::convertTo(int type) {
  return guarded([&] {
    if (refuseWhileBusy())
      return false;
    if (type < 0 || type >= gridType_c::GT_NUM_GRIDS || !m_session.convert(gridType_c::gridType(type))) {
      emit messageRequested(tr("Convert"), tr("The puzzle could not be converted."));
      return false;
    }
    emit documentReplaced();
    emit stateChanged();
    return true;
  });
}

void DocumentController::setSolutionsWarned(bool warned) {
  if (warned == m_solutionsWarned)
    return;
  m_solutionsWarned = warned;
  emit solutionsWarnedChanged();
}

void DocumentController::setBusy(bool busy, const QString & why) {
  m_busyText = busy ? why : QString();
  if (busy == m_busy)
    return;
  changingBusy([&] { m_busy = busy; });
  /* the solver Quit waits for has stopped: on from the event loop, not
   * from inside the solver's poll that said so */
  if (!busy && m_quitAfterStop)
    QMetaObject::invokeMethod(this, [this] { continueQuit(); }, Qt::QueuedConnection);
}

bool DocumentController::refuseWhileBusy(bool replacing) {
  if (m_busy) {
    emit busyRefused(m_busyText.isEmpty() ? tr("Stop the solver first") : m_busyText);
    return true;
  }
  if (m_opening && !replacing) {
    emit busyRefused(tr("Wait until the file is open"));
    return true;
  }
  if (m_loading && !replacing) {
    emit busyRefused(tr("Wait until the solutions are read"));
    return true;
  }
  return false;
}

bool DocumentController::mayCostSolutions(bool costs, std::function<void()> retry) {
  // no warning for an edit that is then refused
  if (costs && refuseWhileBusy())
    return false;
  if (!costs || m_solutionsWarned)
    return true;
  return holdForWarning(std::move(retry), false);
}

bool DocumentController::mayDropSolutions(bool drops, const std::vector<unsigned int> & shapes,
                                          std::function<void()> retry) {
  // no warning for an edit that is then refused
  if (drops && refuseWhileBusy())
    return false;
  if (!drops || m_dropAnswered || m_session.keepsSolutionsOf(shapes))
    return true;
  return holdForWarning(std::move(retry), true);
}

bool DocumentController::mayDropProblemSolutions(bool drops, const std::vector<unsigned int> & problems,
                                                 std::function<void()> retry) {
  // no warning for an edit that is then refused
  if (drops && refuseWhileBusy())
    return false;
  if (!drops || m_dropAnswered || m_session.keepsSolutionsOfProblems(problems))
    return true;
  return holdForWarning(std::move(retry), true);
}

bool DocumentController::holdForWarning(std::function<void()> retry, bool tooBigToKeep) {
  // a second edit of the same gesture waits with the first, under its one warning
  if (m_heldEdit) {
    m_heldEdit = [first = std::move(m_heldEdit), second = std::move(retry)] { first(); second(); };
    return false;
  }
  m_heldEdit = std::move(retry);
  m_heldTooBig = tooBigToKeep;
  emit solutionsWarningRequested(tooBigToKeep);
  return false;
}

namespace {
  puzzleHistory_c::selection_t selection(int problem, int piece) {
    return { problem < 0 ? puzzleHistory_c::NO_PROBLEM : unsigned(problem),
             piece < 0 ? puzzleHistory_c::NO_SHAPE : unsigned(piece) };
  }
}

void DocumentController::beginStep(int problem, int piece, unsigned int coalesceKey) {
  m_session.beginStep(selection(problem, piece), coalesceKey);
}

void DocumentController::endStep(int problem, int piece) {
  m_session.endStep(selection(problem, piece));
}

void DocumentController::resolveSolutionsWarning(bool goOn) {
  std::function<void()> held = std::move(m_heldEdit);
  m_heldEdit = nullptr;
  const bool tooBig = std::exchange(m_heldTooBig, false);
  if (!goOn)
    return;
  if (!tooBig)                 // that one asks each time: each is a loss undo cannot mend
    setSolutionsWarned(true);
  if (!held)
    return;
  // the edit the answer was for goes ahead: its own question is not asked again
  const bool wasAnswered = std::exchange(m_dropAnswered, tooBig);
  guarded([&] { held(); });
  m_dropAnswered = wasAnswered;
}

DocumentController::Change DocumentController::changeOf(puzzleHistory_c::actionKind_e kind) {
  switch (kind) {
    case puzzleHistory_c::AK_ENTITIES_GRID_PAINT:
    case puzzleHistory_c::AK_ENTITIES_TRANSFORM:
    case puzzleHistory_c::AK_ENTITIES_CLICK_3D:
      return Change::Voxels;
    case puzzleHistory_c::AK_COLOR_PALETTE:
      return Change::Palette;
    case puzzleHistory_c::AK_PROBLEM_STRUCTURAL:
    case puzzleHistory_c::AK_PROBLEM_COUNT:
      return Change::Problem;
    case puzzleHistory_c::AK_NONE:
    case puzzleHistory_c::AK_ENTITIES_STRUCTURAL:
      return Change::Structure;
  }
  return Change::Structure;
}

void DocumentController::edited(int selectedShape, Change change, int shape) {
  emit puzzleEdited(selectedShape, change, shape);
  emit stateChanged();
}

void DocumentController::beginStroke(puzzleHistory_c::actionKind_e kind, int shape) {
  // its strokeEdit()s refuse each; the stroke itself changes nothing
  const bool ended = m_session.inStroke();
  m_session.beginStroke(kind, shape < 0 ? puzzleHistory_c::NO_SHAPE : unsigned(shape));
  if (ended)
    emit stateChanged();
}

void DocumentController::endStroke(void) {
  if (m_session.endStroke())
    emit stateChanged();       // a new undo step, and unsaved
}
