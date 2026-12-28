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

#include "../lib/puzzle.h"
#include "../uicore/commenttext.h"
#include "../uicore/problemlist.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QThread>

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
  bool saveCatching(btui::DocumentSession & session, std::filesystem::path * keptCopy) {
    try {
      return session.save(keptCopy);
    } catch (const std::exception &) {
      return false;
    }
  }

  QString saveFailureText(const QString & base, const std::filesystem::path & keptCopy) {
    if (!keptCopy.empty())
      return base + DocumentController::tr("\nA complete copy was kept at:\n%1").arg(fromPath(keptCopy));
    return base;
  }
}

DocumentController::DocumentController(QObject * parent) : QObject(parent) {
  // an edit waiting for the solutions warning was an edit of the document that went
  connect(this, &DocumentController::documentReplaced, this, [this] { m_heldEdit = nullptr; });
  m_loadPoll = new QTimer(this);
  m_loadPoll->setInterval(100);
  connect(m_loadPoll, &QTimer::timeout, this, [this] {
    if (!m_loadHeld)
      continueLoading();
    if (!readOnly())
      return;
    emit loadChanged();
    if (++m_pollsSince >= 5 && std::exchange(m_solutionsNew, false)) {
      m_pollsSince = 0;
      guarded([&] { emit solutionsArrived(); });
    }
  });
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
                                                    : m_session.incomplete()
                                                      ? tr("%1 (incomplete)").arg(QFileInfo(fileName()).completeBaseName())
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
    if (hasUnsaved())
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
      endStartup();
      loadPath(path);
      break;
    }
    case Pending::Drop:        // waits for resolveDrop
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

void DocumentController::dropFiles(const QList<QUrl> & files) {
  guarded([&] {
    if (m_pending != Pending::None || files.isEmpty())
      return;
    if (files.size() > 1) {
      emit flashRequested(tr("Drop one puzzle at a time"));
      return;
    }
    const QString path = localPath(files.constFirst());
    const QString name = path.isEmpty() ? files.constFirst().toDisplayString() : QFileInfo(path).fileName();
    const std::string why = path.isEmpty() ? tr("It is not a file on this computer.").toStdString()
                                           : btui::DocumentSession::whyNotPuzzle(toPath(path));
    if (!why.empty()) {
      emit dropFailed(tr("Not a BurrTools puzzle"),
                      tr("“%1” cannot be opened. %2\n\nBurrTools opens its own puzzles (.xmpuzzle) and imports PuzzleSolver3D files (.puz).")
                        .arg(name, QString::fromStdString(why)));
      return;
    }
    if (m_session.isFile(toPath(path))) {
      emit flashRequested(tr("%1 is already open here").arg(name));
      return;
    }
    if (m_session.isBlank() && !m_busy && !reading()) {
      endStartup();
      loadPath(path);
      return;
    }
    m_pendingPath = path;
    setPending(Pending::Drop);
    emit dropQuestionRequested(name, m_session.fileName().empty() ? tr("Untitled") : fileName(),
                               hasUnsaved(), !m_busy);
  });
}

void DocumentController::resolveDrop(int choice) {
  guarded([&] {
    if (m_pending != Pending::Drop)
      return;
    const QString path = m_pendingPath;
    if (choice == OpenHere && !refuseWhileBusy(true)) {
      setPending(Pending::OpenPath);
      if (hasUnsaved())
        resolveDiscard(Save);        // goes on to the file once saved
      else
        proceed();
      return;
    }
    setPending(Pending::None);
    if (choice == OpenInNewWindow && !(m_openWindow && m_openWindow(path)))
      emit dropFailed(tr("Open in new window"), tr("A new BurrTools window could not be started."));
  });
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
        // an incomplete one goes to another file, or its own could not be repaired
        if (m_session.fileName().empty() || m_session.incomplete()) {
          m_continueAfterSaveAs = true;
          emit saveAsRequested();
        } else {
          std::filesystem::path kept;
          if (saveCatching(m_session, &kept)) {
            emit stateChanged();
            proceed();
          } else {
            // the work must not be thrown away after a failed save
            setPending(Pending::None);
            emit messageRequested(tr("Save"), saveFailureText(tr("The puzzle could not be saved."), kept));
          }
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
    m_session.newDocument(gridType_c::gridType(type));
    if (m_pending == Pending::New)
      setPending(Pending::None);
    replaced();
    followLoad();
    endStartup();
  });
}

void DocumentController::replaced(void) {
  emit documentReplaced();
  emit fileChanged();
  emit stateChanged();
}

void DocumentController::finishLoad(const btui::DocumentSession::LoadResult & r, const QString & path) {
  if (!r.ok) {
    emit messageRequested(tr("Open"), r.error.empty() ? tr("Could not open %1").arg(path)
                                                      : QString::fromStdString(r.error));
    return;
  }

  replaced();

  saidOnOpening(r.containsStartedSearch, r.showComment);
}

void DocumentController::saidOnOpening(bool startedSearch, bool showComment) {
  if (startedSearch)
    emit messageRequested(tr("Open"), tr("This puzzle file contains started but not finished search for solutions."));
  if (showComment)
    emit messageRequested(tr("Comment"),
                          QString::fromStdString(btui::joinedLines(comment().toStdString())));
}

void DocumentController::setStartupFiles(const QStringList & files) {
  m_startupFiles = files;
}

void DocumentController::loadStartupFiles(void) {
  nextStartupFile();
  /* The window makes its workspace after this: with the puzzle, where it
   * shows within the moment a small one takes to load, not with an empty one
   * that is replaced at once. A slow pipe or disk is not waited for. */
  QElapsedTimer waited;
  waited.start();
  while (m_startupWaiting && !m_loadHeld && waited.elapsed() < (reading() ? 100 : 500)) {
    continueLoading();
    if (m_startupWaiting)
      QThread::msleep(1);
  }
}

void DocumentController::nextStartupFile(void) {
  m_startupWaiting = false;
  guarded([&] {
    while (!m_startupFiles.isEmpty()) {
      const QString f = m_startupFiles.takeFirst();
      if (!(f == QLatin1String("-") ? loadStdin() : loadPath(f)))
        continue;
      m_startupWaiting = readOnly();      // endLoading() goes on from here
      m_startupLoaded = !m_startupWaiting;
      if (m_startupLoaded)
        m_startupFiles.clear();
      break;
    }
  });
  if (!m_startupWaiting)
    emit startupFilesLoaded();
}

void DocumentController::endStartup(void) {
  if (!m_startupWaiting)
    return;
  m_startupFiles.clear();
  m_startupWaiting = false;
  emit startupFilesLoaded();
}

bool DocumentController::loadPath(const QString & path) {
  btui::DocumentSession::LoadResult r;
  try {
    r = m_session.beginOpen(toPath(path), [this] { wakeLoading(); });
  } catch (const std::exception & e) {
    r.ok = false;
    r.error = e.what();
  }
  if (r.opening)
    m_loadingSized = true;
  return begun(r, path, QFileInfo(path).fileName());
}

bool DocumentController::loadStdin(void) {
  btui::DocumentSession::LoadResult r;
  try {
    r = m_session.beginLoadStdin([this] { wakeLoading(); });
  } catch (const std::exception & e) {
    r.ok = false;
    r.error = e.what();
  }
  if (r.opening)
    m_loadingSized = false;
  return begun(r, tr("standard input"), tr("standard input"));
}

bool DocumentController::begun(const btui::DocumentSession::LoadResult & r, const QString & path, const QString & name) {
  if (r.opening) {
    m_loadingName = name;
    m_solutionsNew = false;
    m_pollsSince = 0;
    m_loadPoll->start();
    /* the file read before, if one was, stopped with its document: a new,
     * empty one stands in for it until this one shows */
    if (m_phaseTold == LoadPhase::Reading)
      replaced();
  } else
    finishLoad(r, path);
  followLoad();
  return r.ok;
}

// --- a large file, shown while it is read -----------------------------------------------

double DocumentController::loadProgress(void) const {
  if (!readOnly())
    return 1.0;
  return m_loadingSized ? m_session.loadProgress() : -1.0;
}

QString DocumentController::loadProgressText(void) const {
  const double p = loadProgress();
  // never "100 %" before the end
  return p < 0 ? QString() : tr("%1 %").arg(std::min(99, int(std::floor(p * 100.0))));
}

void DocumentController::holdLoadingForTesting(bool hold) {
  m_loadHeld = hold;
  if (!hold)
    wakeLoading();
}

// on the reader's thread: no more than a word to this object's
void DocumentController::wakeLoading(void) {
  QMetaObject::invokeMethod(this, [this] {
    if (!m_loadHeld)
      continueLoading();
  }, Qt::QueuedConnection);
}

void DocumentController::followLoad(void) {
  const LoadPhase now = m_session.loadPhase();
  const LoadPhase told = std::exchange(m_phaseTold, now);
  if (now == told)
    return;
  if (now == LoadPhase::None)
    m_loadPoll->stop();
  if (!m_busy && (now == LoadPhase::None) != (told == LoadPhase::None))
    emit busyChanged();
  emit loadChanged();
  emit stateChanged();       // what may be done now
}

void DocumentController::continueLoading(std::chrono::microseconds budget) {
  if (!readOnly())
    return;
  guarded([&] {
    const btui::DocumentSession::LoadStep s = m_session.continueLoad(budget);
    const int problems = int(m_session.puzzle().getNumberOfProblems());
    // the views let go of the document before first of all
    if (s.shown) {
      if (m_startupWaiting) {      // the first of the command line's that loads
        m_startupLoaded = true;
        m_startupFiles.clear();
      }
      replaced();
    }
    followLoad();
    if (!s.shown && problems > int(s.problemsBefore))
      emit problemsAppended(int(s.problemsBefore), problems - int(s.problemsBefore));
    if (!s.solutionsOf.empty())
      m_solutionsNew = true;
    if (s.done)
      endLoading(s);
    else if (s.more)
      wakeLoading();         // after what else waits: a click, a frame
  });
}

void DocumentController::endLoading(const btui::DocumentSession::LoadStep & s) {
  /* nothing of it was shown: the document is the one before, as it was. One
   * read in part has an error too, and is kept. */
  const bool failed = !s.error.empty() && !s.incomplete;
  if (!failed) {
    emit resultsChanged();
    emit loadFinished();
    emit stateChanged();
  }
  if (!s.error.empty()) {
    const QString why = QString::fromStdString(s.error);
    if (failed)
      emit messageRequested(tr("Open"), why);
    else
      emit messageRequested(tr("Open"),
                            tr("The file was read only in part. The puzzle shows what was read, and cannot be saved "
                               "over the file; Save as keeps it in another one.\n\n%1").arg(why));
  } else {
    unsigned long n = 0;
    const puzzle_c & p = m_session.puzzle();
    for (unsigned k = 0; k < p.getNumberOfProblems(); k++)
      n += p.getProblem(k)->getNumberOfSavedSolutions();
    if (n > 0)
      emit flashRequested(n == 1 ? tr("1 solution read") : tr("%1 solutions read").arg(qulonglong(n)));
  }
  if (s.skipped > 0) {
    /* the others are in; a save writes the puzzle without these, as one
     * that removes them would */
    const QString left = s.skipped == 1 ? tr("1 solution in the file could not be read and was left out.")
                                        : tr("%1 solutions in the file could not be read and were left out.").arg(s.skipped);
    emit messageRequested(tr("Open"), tr("%1 Saving the puzzle writes it without them.\n\n%2")
                                        .arg(left, QString::fromStdString(s.skipError)));
  }
  if (!failed)
    saidOnOpening(s.containsStartedSearch, s.showComment);
  if (m_startupWaiting)
    nextStartupFile();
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
    endStartup();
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
    try {
      r = m_session.importPuzzleSolver3D(toPath(path));
    } catch (const std::exception & e) {
      r.ok = false;
      r.error = e.what();
    }
    if (!r.ok) {
      emit messageRequested(tr("Import"), QString::fromStdString(r.error));
      return;
    }
    replaced();
    followLoad();
    endStartup();
  });
}

void DocumentController::save(void) {
  guarded([&] {
    // the solver changes the problem as it writes (legacy cb_Save)
    if (refuseWhileBusy())
      return;
    if (m_session.incomplete() && !m_session.fileName().empty()) {
      emit busyRefused(tr("The file was read only in part: use Save as, to another file"));
      return;
    }
    if (m_session.fileName().empty()) {
      emit saveAsRequested();
      return;
    }
    std::filesystem::path kept;
    if (!saveCatching(m_session, &kept))
      emit messageRequested(tr("Save"), saveFailureText(tr("The puzzle was NOT saved."), kept));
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
    if (m_session.incomplete() && !path.isEmpty() &&
        m_session.isFile(btui::DocumentSession::withPuzzleExtension(toPath(path)))) {
      if (m_continueAfterSaveAs)
        setPending(Pending::None);
      emit messageRequested(tr("Save"), tr("%1 was read only in part. Choose another file, so that this one can "
                                           "still be repaired.").arg(fileName()));
      return;
    }
    bool ok = false;
    std::filesystem::path kept;
    try {
      ok = !path.isEmpty() && m_session.saveAs(toPath(path), &kept);
    } catch (const std::exception &) {
      ok = false;
    }

    if (!ok) {
      if (m_continueAfterSaveAs)
        setPending(Pending::None);
      emit messageRequested(tr("Save"), saveFailureText(tr("The puzzle was NOT saved."), kept));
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
    const puzzleHistory_c::modelLoss_t loss = m_session.lostByUndo();
    if (!mayDropTurns(loss, false, [this] { undo(); }))
      return;
    emit aboutToApplyHistory();
    const bool wasStroke = m_session.inStroke();
    auto r = m_session.undo();
    // what goes is not in the history: never back to saved
    if (loss.any())
      m_session.markModified();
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
    const puzzleHistory_c::modelLoss_t loss = m_session.lostByRedo();
    if (!mayDropTurns(loss, true, [this] { redo(); }))
      return;
    emit aboutToApplyHistory();
    const bool wasStroke = m_session.inStroke();
    auto r = m_session.redo();
    if (loss.any())
      m_session.markModified();
    m_restored = r.selection;
    if (wasStroke)
      emit strokeInterrupted();
    emit historyApplied(int(r.tab), r.selectedShape == puzzleHistory_c::NO_SHAPE ? -1 : int(r.selectedShape));
    emit stateChanged();
  });
}

void DocumentController::setComment(const QString & text) {
  guarded([&] {
    // a solve does not read it: only a file being read refuses
    if (readOnly() && refuseWhileBusy())
      return;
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
  m_busy = busy;
  if (!readOnly())
    emit busyChanged();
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
  if (readOnly() && !replacing) {
    emit busyRefused(tr("Wait until the file is read"));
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

bool DocumentController::mayDropTurns(const puzzleHistory_c::modelLoss_t & loss, bool redo, std::function<void()> retry) {
  if (!loss.any() || m_turnsDropAnswered)
    return true;
  // one question at a time: a second undo while it is up waits for nothing
  if (m_heldHistory)
    return false;
  m_heldHistory = std::move(retry);
  // what goes, as PuzzleController::setRotationModel asks it
  QStringList lost;
  if (loss.searches > 0)
    lost << (redo ? tr("Redo brings back another play or bevel, so the problem's search starts over: it may have used turns, and other pieces turn differently.")
                  : tr("Undo brings back another play or bevel, so the problem's search starts over: it may have used turns, and other pieces turn differently."));
  if (loss.dropped > 0)
    lost << (redo
      ? (loss.dropped == 1 ? tr("Redo brings back less play or a smaller bevel, which can make a turn collide, so the disassembly that turns pieces is dropped.")
                           : tr("Redo brings back less play or a smaller bevel, which can make a turn collide, so the %1 disassemblies that turn pieces are dropped.").arg(loss.dropped))
      : (loss.dropped == 1 ? tr("Undo brings back less play or a smaller bevel, which can make a turn collide, so the disassembly that turns pieces is dropped.")
                           : tr("Undo brings back less play or a smaller bevel, which can make a turn collide, so the %1 disassemblies that turn pieces are dropped.").arg(loss.dropped)))
         << tr("Their solutions stay; Analyse finds the disassemblies again.");
  lost << (redo ? tr("Undo does not bring back what goes.") : tr("Redo does not bring back what goes."));
  emit turnsDropRequested(modelLossTitle(loss.dropped, loss.searches > 0), lost.join(QLatin1Char(' ')),
                          modelLossConfirm(loss.dropped));
  return false;
}

QString DocumentController::modelLossTitle(unsigned int dropped, bool resetsSearch) {
  if (!resetsSearch)
    return dropped == 1 ? tr("Drop 1 disassembly?") : tr("Drop %1 disassemblies?").arg(dropped);
  if (dropped == 0)
    return tr("Start the search over?");
  return dropped == 1 ? tr("Start the search over and drop 1 disassembly?")
                      : tr("Start the search over and drop %1 disassemblies?").arg(dropped);
}

QString DocumentController::modelLossConfirm(unsigned int dropped) {
  return dropped > 0 ? tr("Drop") : tr("Change the pieces");
}

void DocumentController::resolveTurnsDrop(bool goOn) {
  std::function<void()> held = std::move(m_heldHistory);
  m_heldHistory = nullptr;
  if (!goOn || !held)
    return;
  // the undo or redo the answer was for goes ahead, not asked again
  m_turnsDropAnswered = true;
  guarded([&] { held(); });
  m_turnsDropAnswered = false;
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
