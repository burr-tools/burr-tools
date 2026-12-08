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

#include "../uicore/cylinderform.h"
#include "../uicore/puzzletools.h"
#include "../lib/puzzle.h"
#include "../uicore/problemlist.h"

#include <QDir>
#include <QFileInfo>
#include <QVariantMap>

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
  if (type < 0 || type >= gridType_c::GT_NUM_GRIDS)
    return QString();
  const char * name = btui::gridTypeDisplayName(gridType_c::gridType(type));
  return name && *name ? QString::fromUtf8(name) : QString();
}

QVariantList DocumentController::newFileGridTypes(void) const {
  QVariantList out;
  for (const auto & entry : btui::newPuzzleGridTypes()) {
    QVariantMap item;
    item.insert(QStringLiteral("id"), int(entry.type));
    item.insert(QStringLiteral("key"), QString::fromLatin1(entry.key));
    item.insert(QStringLiteral("name"), QString::fromUtf8(entry.name));
    item.insert(QStringLiteral("desc"), tr(entry.description));
    out.append(item);
  }
  return out;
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
    if (refuseWhileBusy())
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
    if (refuseWhileBusy()) {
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
  if (m_pending != Pending::None || refuseWhileBusy())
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
    if (refuseWhileBusy()) {
      setPending(Pending::None);
      return;
    }
    if (type < 0 || type >= gridType_c::GT_NUM_GRIDS || !gridType_c::offeredForNewPuzzles(gridType_c::gridType(type)))
      type = gridType_c::GT_BRICKS;
    m_session.newDocument(gridType_c::gridType(type));
    finishNew();
  });
}

void DocumentController::newCylinder(int sectors, const QString & radii) {
  guarded([&] {
    if (refuseWhileBusy()) {
      setPending(Pending::None);
      return;
    }
    cylinderGrid_t grid;
    const std::string problem = btui::readCylinder(sectors, radii.toStdString(), grid);
    if (!problem.empty()) {
      setPending(Pending::None);
      emit messageRequested(tr("New"), QString::fromStdString(problem));
      return;
    }
    m_session.newDocument(grid);
    finishNew();
  });
}

void DocumentController::finishNew(void) {
  if (m_pending == Pending::New)
    setPending(Pending::None);
  emit documentReplaced();
  emit fileChanged();
  emit stateChanged();
}

QString DocumentController::cylinderProblem(int sectors, const QString & radii) const {
  cylinderGrid_t grid;
  return QString::fromStdString(btui::readCylinder(sectors, radii.toStdString(), grid));
}

QString DocumentController::radiiWithRings(const QString & radii, int rings) const {
  return QString::fromStdString(btui::radiiText(btui::withRings(btui::parseRadii(radii.toStdString()), rings < 1 ? 1 : (unsigned int)rings)));
}

int DocumentController::ringsOf(const QString & radii) const {
  const size_t n = btui::parseRadii(radii.toStdString()).size();
  return n ? int(n) - 1 : 0;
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

  if (!r.skippedResultsNotice.empty())
    emit messageRequested(tr("Open"), QString::fromStdString(r.skippedResultsNotice));
  if (!r.newerVersionNotice.empty())
    emit messageRequested(tr("Open"), QString::fromStdString(r.newerVersionNotice));
  if (r.containsStartedSearch)
    emit messageRequested(tr("Open"), tr("This puzzle file contains started but not finished search for solutions."));
  if (r.showComment)
    emit messageRequested(tr("Comment"), comment());
}

void DocumentController::setStartupFiles(const QStringList & files) {
  m_startupFiles = files;
}

void DocumentController::loadStartupFiles(void) {
  guarded([&] {
    const QStringList files = std::exchange(m_startupFiles, {});
    for (const QString & f : files)
      if ((m_startupLoaded = f == QLatin1String("-") ? loadStdin() : loadPath(f)))
        break;
  });
  emit startupFilesLoaded();
}

bool DocumentController::loadPath(const QString & path) {
  btui::DocumentSession::LoadResult r;
  try {
    r = m_session.load(toPath(path));
  } catch (const std::exception & e) {
    r.ok = false;
    r.error = e.what();
  }
  finishLoad(r, path);
  return r.ok;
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
    if (refuseWhileBusy())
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
    if (refuseWhileBusy())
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
    const unsigned dropped = m_session.droppedByUndo();
    if (!mayDropTurns(dropped, false, [this] { undo(); }))
      return;
    emit aboutToApplyHistory();
    const bool wasStroke = m_session.inStroke();
    auto r = m_session.undo();
    // what is dropped is not in the history: never back to saved
    if (dropped > 0)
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
    const unsigned dropped = m_session.droppedByRedo();
    if (!mayDropTurns(dropped, true, [this] { redo(); }))
      return;
    emit aboutToApplyHistory();
    const bool wasStroke = m_session.inStroke();
    auto r = m_session.redo();
    if (dropped > 0)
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
  emit busyChanged();
  /* the solver Quit waits for has stopped: on from the event loop, not
   * from inside the solver's poll that said so */
  if (!busy && m_quitAfterStop)
    QMetaObject::invokeMethod(this, [this] { continueQuit(); }, Qt::QueuedConnection);
}

bool DocumentController::refuseWhileBusy(void) {
  if (!m_busy)
    return false;
  emit busyRefused(m_busyText.isEmpty() ? tr("Stop the solver first") : m_busyText);
  return true;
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

bool DocumentController::mayDropTurns(unsigned int dropped, bool redo, std::function<void()> retry) {
  if (dropped == 0 || m_turnsDropAnswered)
    return true;
  // one question at a time: a second undo while it is up waits for nothing
  if (m_heldHistory)
    return false;
  m_heldHistory = std::move(retry);
  const QString title = dropped == 1 ? tr("Drop 1 disassembly?") : tr("Drop %1 disassemblies?").arg(dropped);
  const QString why = redo
    ? (dropped == 1 ? tr("Redo brings back less play or a smaller bevel, which can make a turn collide, so the disassembly that turns pieces is dropped.")
                    : tr("Redo brings back less play or a smaller bevel, which can make a turn collide, so the %1 disassemblies that turn pieces are dropped.").arg(dropped))
    : (dropped == 1 ? tr("Undo brings back less play or a smaller bevel, which can make a turn collide, so the disassembly that turns pieces is dropped.")
                    : tr("Undo brings back less play or a smaller bevel, which can make a turn collide, so the %1 disassemblies that turn pieces are dropped.").arg(dropped));
  emit turnsDropRequested(title, why + QLatin1Char(' ')
                          + (redo ? tr("Their solutions stay; Analyse finds the disassemblies again. Undo does not bring them back.")
                                  : tr("Their solutions stay; Analyse finds the disassemblies again. Redo does not bring them back.")));
  return false;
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
