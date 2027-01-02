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
#include "solvercontroller.h"

#include "guarded.h"
#include "layoutcontroller.h"
#include "logevent.h"
#include "puzzlecontroller.h"
#include "settingscontroller.h"
#include "theme.h"

#include "../uicore/assemblyscene.h"
#include "../uicore/palette.h"
#include "../uicore/problemlist.h"
#include "../uicore/puzzledigest.h"

#include "../lib/assembler.h"
#include "../lib/assembly.h"
#include "../lib/disassembler_0.h"
#include "../lib/disassembly.h"
#include "../lib/disasmtomoves.h"
#include "../lib/gridtype.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/solution.h"
#include "../lib/solvethread.h"
#include "../lib/voxel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <set>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

namespace {

  constexpr int kPollMs = 100;       // the counters and the bar, ten times a second (legacy: once a second)
  constexpr qint64 kListMs = 200;    // the list during a solve: five times a second,
  constexpr qint64 kListSlowMs = 500;   // twice past this many solutions
  constexpr size_t kManySolutions = 2000;
  constexpr int kFrameMs = 16;       // the player: at most once a frame

  const QString kSolutionsView = QStringLiteral("solver.solutionsView");      // list, slider
  const QString kShowThrough   = QStringLiteral("view.display.showThrough");

  QColor toQColor(btui::Rgb c) {
    return QColor::fromRgbF(c.r, c.g, c.b);
  }

  // each chip's colour as the Settings' Shape colours draw its piece
  std::vector<QColor> chipColours(const std::vector<btui::PieceChip> & chips) {
    std::vector<QColor> colours;
    for (const btui::PieceChip & c : chips)
      colours.push_back(toQColor(Theme::shapeColours().of(c.shape, c.copy)));
    return colours;
  }

  QString timeWords(double seconds) {
    const btui::TimeText t = btui::timeText(seconds);
    using U = btui::TimeText::Unit;
    switch (t.unit) {
      case U::Seconds:   return int(t.value) == 1 ? SolverController::tr("1 second")
                                                  : SolverController::tr("%1 seconds").arg(int(t.value));
      case U::Minutes:   return SolverController::tr("%1 minutes").arg(t.value, 0, 'f', 1);
      case U::Hours:     return SolverController::tr("%1 hours").arg(t.value, 0, 'f', 1);
      case U::Days:      return SolverController::tr("%1 days").arg(t.value, 0, 'f', 1);
      case U::Months:    return SolverController::tr("%1 months").arg(t.value, 0, 'f', 1);
      case U::Years:     return SolverController::tr("%1 years").arg(t.value, 0, 'f', 1);
      case U::Millennia: return SolverController::tr("%1 millennia").arg(t.value, 0, 'f', 1);
      case U::Ages:      return SolverController::tr("ages");
    }
    return QString();
  }

  btui::SolverKey solverKeyOf(int key, bool & known) {
    known = true;
    switch (key) {
      case Qt::Key_Space:     return btui::SolverKey::Space;
      case Qt::Key_Return:
      case Qt::Key_Enter:     return btui::SolverKey::Enter;
      case Qt::Key_Left:      return btui::SolverKey::Left;
      case Qt::Key_Right:     return btui::SolverKey::Right;
      case Qt::Key_Up:        return btui::SolverKey::Up;
      case Qt::Key_Down:      return btui::SolverKey::Down;
      case Qt::Key_Home:      return btui::SolverKey::Home;
      case Qt::Key_End:       return btui::SolverKey::End;
      case Qt::Key_PageUp:    return btui::SolverKey::PageUp;
      case Qt::Key_PageDown:  return btui::SolverKey::PageDown;
      case Qt::Key_Delete:    return btui::SolverKey::Delete;
      case Qt::Key_Backspace: return btui::SolverKey::Backspace;
      case Qt::Key_Escape:    return btui::SolverKey::Escape;
      default:
        known = false;
        return btui::SolverKey::Escape;
    }
  }
}

/* Manage ▸ Analyse: the assemblies copied, disassembled one after another on
 * a thread of its own; the results are handed over under a mutex and stored
 * on the GUI thread, under the problem's solution lock. The document is busy
 * meanwhile, so the problem the disassembler reads does not change.
 *
 * Stop sets `stop`, which the disassembler checks as it searches: the
 * worker then returns soon, and the poll joins it once it has (`finished`),
 * so the GUI thread never waits for a search. */
struct SolverController::Analysis {
  int problem = -1;
  int total = 0;
  std::atomic<int> done{ 0 };
  std::mutex mutex;
  using Result = btui::AnalysisResult;      ///< a null tree: the search found none
  std::vector<Result> results;              ///< under mutex
  std::atomic<bool> failed{ false };
  std::atomic<bool> stop{ false };          ///< Stop pressed: the search gives up (disassembler_a_c::setStop)
  /* the worker's rotation context, built there (never on the GUI thread),
   * under mutex: Stop cuts its planner runs short too */
  std::shared_ptr<rotationContext_c> context;
  std::atomic<bool> finished{ false };      ///< the worker has returned, or is about to: joining is quick
  bool stopped = false;                     ///< Stop pressed (the GUI thread's)
  int kept = 0;                             ///< found none, a stored disassembly kept (storeAnalysis)
  std::jthread worker;
};

SolverController::SolverController(SettingsController * settings, DocumentController * doc, LayoutController * layout,
                                   PuzzleController * puzzle, QObject * parent) :
  QObject(parent), m_settings(settings), m_doc(doc), m_layout(layout), m_puzzle(puzzle),
  m_rows(new RowsModel({ "number", "level", "moves", "movesFraction", "pieces", "da", "willDelete" }, this)),
  m_pieces(new RowsModel({ "pid", "chipColor", "pieceState", "tip" }, this))
{
  setView(m_settings->stringValue(kSolutionsView, m_view));
  m_xray = m_settings->boolValue(kShowThrough, m_xray);
  m_movements = new MovementsController(settings, this);
  // the explorer's selection and hover move and light the pieces; a row picked stops the player
  connect(m_movements, &MovementsController::sceneChanged, this, [this] {
    if (movementsOpen())
      composeScene();
  });
  connect(m_movements, &MovementsController::userSelected, this, &SolverController::stopPlaying);
  // the rotation tables the tree with turns waited for are built
  connect(m_movements, &MovementsController::tablesReady, this, [this] {
    if (!movementsOpen() || m_movements->active())
      return;
    if (openMovements())
      composeScene();
    else
      closeExplorer();
  });
  connect(m_movements, &MovementsController::announceRequested, this, &SolverController::announceRequested);
  // while the explorer searches on its worker, the problem it reads stays as it is
  connect(m_movements, &MovementsController::busyChanged, this, &SolverController::updateBusy);
  m_optimize = new OptimizeController(this);
  // while it measures or shows a result, the document is busy and Manage waits
  connect(m_optimize, &OptimizeController::activeChanged, this, [this] {
    updateBusy();
    emit runChanged();
  });
  m_poll.setInterval(kPollMs);
  connect(&m_poll, &QTimer::timeout, this, &SolverController::poll);
  m_play.setInterval(kFrameMs);
  connect(&m_play, &QTimer::timeout, this, &SolverController::tick);
  m_sceneTimer.setSingleShot(true);
  m_sceneTimer.setInterval(kFrameMs);
  connect(&m_sceneTimer, &QTimer::timeout, this, [this] {
    buildScene();
    emit selectionChanged();
  });

  connect(m_doc, &DocumentController::documentReplaced, this, [this] {
    /* the rotation tables kept for the next solve were for the old pieces;
     * the release waits on a table build's lock, so only with no worker
     * left (a document is replaced only while none runs) */
    if (!m_thread && !m_analysis && !m_optimize->active())
      releaseRotationTables();
    forgetProblemState(Forget::Rebuilt);
    m_problem = -1;
    documentChanged();
  });
  // an edit may renumber or rebuild problems: what was kept per position goes
  connect(m_doc, &DocumentController::puzzleEdited, this, [this](int, DocumentController::Change c) {
    forgetProblemState(c == DocumentController::Change::Structure ? Forget::Structure : Forget::Edited);
    if (shown())
      documentChanged();
    else
      awayFromChange();
  });
  /* an undo or redo keeps the problems it does not change, and so their
   * options (puzzleHistory_c::restore); those of the problems it removes go */
  connect(m_doc, &DocumentController::historyApplied, this, [this] {
    forgetProblemState(Forget::Structure);
    if (shown())
      documentChanged();
    else
      awayFromChange();
  });
  // results changed elsewhere (or here: refreshing twice costs little); they
  // can change without the count changing (Analyse), so read them all
  connect(m_doc, &DocumentController::resultsChanged, this, [this] {
    if (!shown()) {
      m_stale = true;
      return;
    }
    refreshRun();
    // an analysis's results: the list follows at the poll's rate
    if (!m_quietResults)
      refreshSolutions(true);
  });
  connect(m_layout, &LayoutController::changed, this, [this] {
    if (!shown())
      return;
    if (std::exchange(m_stale, false))
      documentChanged();
    else if (m_listStale)
      refreshSolutions(false);     // what a solve added meanwhile
    adoptPuzzleProblem();
  });
  /* the voxel style, the voxel colour view, the shape colours and the
   * puzzle's palette make the scene anew; other settings do not */
  connect(m_settings, &SettingsController::changed, this, &SolverController::restyle);
  connect(m_settings, &SettingsController::colourViewChanged, this, &SolverController::restyle);
  if (const Theme * t = Theme::instance())
    connect(t, &Theme::shapeColoursChanged, this, &SolverController::restyle);

  documentChanged();
}

SolverController::~SolverController() {
  /* the tree refers to the problem: it goes before the document can. Its
   * signals go nowhere now: the scene they would compose is read by a
   * viewport whose LayoutController App has already deleted */
  disconnect(m_movements, nullptr, this, nullptr);
  m_movements->close();
  // so does Optimize turns' worker
  m_optimize->stopAndWait();
  // App stops them before the document goes (stopAndWait); this is the last guard
  if (m_analysis) {
    m_analysis->stop = true;
    {
      std::lock_guard<std::mutex> g(m_analysis->mutex);
      if (m_analysis->context)
        m_analysis->context->stop();
    }
    m_analysis->worker.request_stop();
    if (m_analysis->worker.joinable())
      m_analysis->worker.join();
  }
  m_analysis.reset();
  m_thread.reset();
}

void SolverController::stopAndWait(void) {
  guarded([&] {
    if (m_analysis) {
      stopAnalysis();
      // the search gives up at its next node: a short wait
      if (m_analysis->worker.joinable())
        m_analysis->worker.join();
      finishAnalysis();               // stores what was done; the rest stays unchecked
      m_analysis.reset();
    }
    if (m_thread) {
      m_thread->stop();
      m_thread->joinThread();
      retireThread(true);
    }
    // a planner run at the most; what it measured is not kept
    m_optimize->stopAndWait();
    m_poll.stop();
    updateBusy();
    refreshRun();
  });
}

void SolverController::forgetProblemState(Forget how) {
  // the problems may be others at the same addresses now
  m_list.clear();
  m_prepared.clear();
  m_cannot.clear();
  m_floor.clear();
  m_skipped.clear();
  closeExplorer();
  if (how == Forget::Edited)
    return;
  if (how == Forget::Rebuilt) {
    m_optionsOf.clear();
  } else {
    // the problems that went: their options with them (a new problem may reuse the address)
    const puzzle_c & p = m_doc->session().puzzle();
    std::set<const problem_c *> live;
    for (unsigned i = 0; i < p.getNumberOfProblems(); i++)
      live.insert(p.getProblem(i));
    std::erase_if(m_optionsOf, [&](const auto & e) { return !live.contains(e.first); });
  }
  m_hasSelection = false;
  if (m_problem >= 0) {
    m_options = optionsFor(m_problem);
    emit optionsChanged();
  }
}

const btui::SolutionFacts * SolverController::selectedFacts(void) const {
  if (m_row < 0 || size_t(m_row) >= m_list.shown().size())
    return nullptr;
  const size_t i = size_t(m_list.shown()[size_t(m_row)]);
  return i < m_list.all().size() ? &m_list.all()[i] : nullptr;
}

bool SolverController::shown(void) const {
  return m_layout->workspace() == LayoutController::Solver;
}

/* A problem's options this session; one not seen yet checks the disassembly
 * when its stored results were found that way, so the list shows them as
 * they were kept */
btui::SolverOptions SolverController::optionsFor(int problem) const {
  const puzzle_c & p = m_doc->session().puzzle();
  if (problem >= 0 && unsigned(problem) < p.getNumberOfProblems())
    if (auto it = m_optionsOf.find(p.getProblem(unsigned(problem))); it != m_optionsOf.end())
      return it->second;
  if (problem >= 0 && unsigned(problem) < p.getNumberOfProblems())
    return btui::defaultOptions(*p.getProblem(unsigned(problem)), canDisassemble());
  return {};
}

const problem_c * SolverController::currentProblem(void) const {
  const puzzle_c & p = m_doc->session().puzzle();
  if (m_problem < 0 || unsigned(m_problem) >= p.getNumberOfProblems())
    return nullptr;
  return p.getProblem(unsigned(m_problem));
}

bool SolverController::rotates(void) const {
  const problem_c * pr = currentProblem();
  return pr && pr->getRotations();
}

std::optional<solverSettings_t> SolverController::solverSettings(void) {
  solverConfig_t solver;
  if (m_settings->workerThreads() > 0)
    solver.threads = unsigned(m_settings->workerThreads());
  /* the Rotation search, where the problem's pieces may rotate: a solve
   * turns pieces only with PAR_ROTATION_MOVES (btui::solverParameters), an
   * analysis and the explorer whenever the mode is not off */
  solver.rotation.mode = btui::rotationMode(m_options, rotates());
  try {
    return solver.resolve();
  } catch (const std::invalid_argument & e) {
    // a malformed BURRTOOLS_ variable: say which, rather than guess
    emit messageRequested(tr("Solver"), QString::fromUtf8(e.what()));
    return std::nullopt;
  }
}

/* A change made while the Solver is out of sight: the lists catch up when it
 * shows. The player lets go of its disassembly now, which the change may have
 * freed (a tighter rotation model drops the disassemblies that turn); the
 * scene's next build makes it again. */
void SolverController::awayFromChange(void) {
  m_stale = true;
  stopPlaying();
  m_moves.reset();
}

void SolverController::documentChanged(void) {
  const int n = int(m_doc->session().puzzle().getNumberOfProblems());
  if (m_problem >= n || (m_problem < 0 && n > 0)) {
    m_problem = n > 0 ? std::clamp(m_puzzle->problem(), 0, n - 1) : -1;
    m_options = optionsFor(m_problem);
    m_hasSelection = false;
    emit optionsChanged();
  }
  emit problemChanged();
  // whether its pieces may rotate is the Puzzle tab's: Rotation search follows
  emit optionsChanged();
  refreshRun();
  refreshSolutions(true);
  // the same solution in a new look: a palette edit or undo, a setting changed while away
  restyle();
}

void SolverController::adoptPuzzleProblem(void) {
  // the Solver opens on the problem the Puzzle workspace shows, unless a solve runs
  if (m_thread || m_analysis)
    return;
  const int p = m_puzzle->problem();
  if (p >= 0 && p != m_problem)
    selectProblem(p);
}

// --- the problem ------------------------------------------------------------------

void SolverController::selectProblem(int row) {
  guarded([&] {
    const int n = int(m_doc->session().puzzle().getNumberOfProblems());
    const int want = n == 0 ? -1 : std::clamp(row, 0, n - 1);
    if (want == m_problem)
      return;
    stopPlaying();
    if (const problem_c * pr = currentProblem())
      m_optionsOf[pr] = m_options;
    m_problem = want;
    m_options = optionsFor(want);
    m_hasSelection = false;
    m_preview = -1;
    emit problemChanged();
    emit optionsChanged();
    refreshRun();
    refreshSolutions(true);
    keepExplorer();
  });
}

QString SolverController::problemIdText(void) const {
  return m_problem < 0 ? QString() : QString::fromStdString(btui::problemId(m_problem));
}

QString SolverController::problemLabel(void) const {
  const problem_c * pr = currentProblem();
  return pr ? QString::fromStdString(pr->getName()) : QString();
}

QString SolverController::problemDetail(void) const {
  const problem_c * pr = currentProblem();
  if (!pr)
    return tr("No problem to solve");
  const int shapes = int(pr->getNumberOfParts());
  if (!pr->resultValid())
    return shapes == 1 ? tr("No result · 1 piece shape") : tr("No result · %1 piece shapes").arg(shapes);
  const int result = int(pr->getResultId()) + 1;
  return shapes == 1 ? tr("Result S%1 · 1 piece shape").arg(result)
                     : tr("Result S%1 · %2 piece shapes").arg(result).arg(shapes);
}

bool SolverController::canDisassemble(void) const {
  return m_doc->session().puzzle().getGridType()->getCapabilities() & gridType_c::CAP_DISASSEMBLE;
}

// --- the options ----------------------------------------------------------------------

void SolverController::setOptions(const btui::SolverOptions & o) {
  const btui::SolverOptions n = btui::normalised(o);
  if (n == m_options)
    return;
  const bool filter = btui::checksDisassembly(n) != btui::checksDisassembly(m_options);
  m_options = n;
  if (const problem_c * pr = currentProblem())
    m_optionsOf[pr] = m_options;
  emit optionsChanged();
  if (filter)
    refreshSolutions(true);     // the list shows only what comes apart, or all
  refreshRun();
  // the tree searches turns as a solve would: another Rotation search, another tree
  keepExplorer();
}

void SolverController::setDisassemble(bool v) {
  btui::SolverOptions o = m_options;
  o.disassemble = v;
  if (!v)
    o.dropDisassemblies = false;   // the sub-switch belongs to the disassembly card
  setOptions(o);
}

void SolverController::setDropDisassemblies(bool v) {
  btui::SolverOptions o = m_options;
  o.dropDisassemblies = v;
  setOptions(o);
}

void SolverController::setThoroughRotation(bool v) {
  btui::SolverOptions o = m_options;
  o.thoroughRotation = v;
  setOptions(o);
}

void SolverController::setRotationSearch(int v) {
  if (v < 0 || v > int(btui::RotationSearch::Slow))
    return;
  btui::SolverOptions o = m_options;
  o.rotation = btui::RotationSearch(v);
  setOptions(o);
}

void SolverController::setSearchSort(int v) {
  if (v < 0 || v > int(btui::SearchSort::Moves))
    return;
  btui::SolverOptions o = m_options;
  o.sort = btui::SearchSort(v);
  setOptions(o);
}

void SolverController::setKeepEvery(int v) { btui::SolverOptions o = m_options; o.keepEvery = v; setOptions(o); }
void SolverController::setLimit(int v) { btui::SolverOptions o = m_options; o.limit = v; setOptions(o); }

void SolverController::setOptionsOpen(bool v) {
  if (v == m_optionsOpen)
    return;
  m_optionsOpen = v;
  emit optionsChanged();
}

bool SolverController::searchSortAvailable(int sort) const {
  return sort >= 0 && sort <= int(btui::SearchSort::Moves) && btui::searchSortAvailable(m_options, btui::SearchSort(sort));
}

void SolverController::resetOptions(void) {
  btui::SolverOptions o;
  o.disassemble = m_options.disassemble;
  setOptions(o);
}

// --- the log ------------------------------------------------------------------------------

namespace {

  // a run's own time: a quick one's tenths say more than "0 seconds"
  QString runTime(qint64 ms) {
    return ms < 60000 ? SolverController::tr("%1 s").arg(double(ms) / 1000.0, 0, 'f', ms < 1000 ? 2 : 1) : timeWords(double(ms) / 1000.0);
  }

  QString onOff(bool on) { return on ? SolverController::tr("on") : SolverController::tr("off"); }

  QString rotationSearchName(btui::RotationSearch s) {
    switch (s) {
      case btui::RotationSearch::Fast:     return SolverController::tr("fast");
      case btui::RotationSearch::Balanced: return SolverController::tr("balanced");
      case btui::RotationSearch::Slow:     return SolverController::tr("slow");
    }
    return {};
  }

  QString sortName(btui::SearchSort s) {
    switch (s) {
      case btui::SearchSort::Id:     return SolverController::tr("search order");
      case btui::SearchSort::Pieces: return SolverController::tr("pieces");
      case btui::SearchSort::Level:  return SolverController::tr("level");
      case btui::SearchSort::Moves:  return SolverController::tr("moves");
    }
    return {};
  }
}

QList<LogLine> SolverController::problemLines(int problem) const {
  QList<LogLine> out;
  const puzzle_c & p = m_doc->session().puzzle();
  out << LogLine{ tr("File"), m_doc->fileName().isEmpty() ? tr("Untitled") : m_doc->filePath() };
  if (problem < 0 || unsigned(problem) >= p.getNumberOfProblems())
    return out;
  const problem_c & pr = *p.getProblem(unsigned(problem));
  const auto shape = [&p](unsigned s) { return QString::fromStdString(btui::shapeTitle(int(s), p.getShape(s)->getName())); };
  out << LogLine{ tr("Problem"), QString::fromStdString(btui::problemTitle(problem, pr.getName())) }
      << LogLine{ tr("Grid type"), m_doc->gridTypeName() };
  if (pr.resultValid()) {
    const voxel_c & v = *p.getShape(pr.getResultId());
    out << LogLine{ tr("Result"), tr("%1: %2 fixed, %3 variable voxels").arg(shape(pr.getResultId()))
                                    .arg(v.countState(voxel_c::VX_FILLED)).arg(v.countState(voxel_c::VX_VARIABLE)) };
  }
  unsigned least = 0, most = 0;
  QStringList pieces;
  for (unsigned i = 0; i < pr.getNumberOfParts(); i++) {
    const unsigned lo = pr.getPartMinimum(i), hi = pr.getPartMaximum(i);
    least += lo;
    most += hi;
    pieces << tr("%1 × %2").arg(shape(pr.getShapeIdOfPart(i)), lo == hi ? QString::number(hi) : tr("%1–%2").arg(lo).arg(hi));
  }
  out << LogLine{ tr("Pieces"), tr("%1 of %2 shapes: %3").arg(least == most ? QString::number(most) : tr("%1–%2").arg(least).arg(most))
                                  .arg(pr.getNumberOfParts()).arg(pieces.join(QStringLiteral(", "))) };
  if (pr.maxHolesDefined())
    out << LogLine{ tr("Most holes"), QString::number(pr.getMaxHoles()) };
  if (!pr.getColorConstraints().empty())
    out << LogLine{ tr("Colour rules"), QString::number(pr.getColorConstraints().size()) };
  return out;
}

QList<LogLine> SolverController::settingsLines(const btui::SolverParameters & par, const solverSettings_t & settings) const {
  const bool disassembles = btui::checksDisassembly(m_options);
  const bool turns = settings.rotation.mode != ROTATION_OFF;
  QList<LogLine> out;
  out << LogLine{ tr("Search for"), !disassembles ? tr("assemblies")
                                    : m_options.dropDisassemblies ? tr("assemblies that come apart, their disassemblies not kept")
                                                                  : tr("assemblies and disassembly") };
  if (par.flags & solveThread_c::PAR_JUST_COUNT)
    out << LogLine{ tr("Kept"), tr("only the counts, as the search began") };
  out << LogLine{ tr("Thorough rotation check"), onOff(m_options.thoroughRotation) }
      << LogLine{ tr("Sort found solutions by"), sortName(btui::effectiveSort(m_options)) }
      << LogLine{ tr("Keep every"), QString::number(par.drop) }
      << LogLine{ tr("Limit"), QString::number(par.limit) }
      << LogLine{ tr("Pieces may rotate"), rotates() ? tr("yes") : tr("no") };
  if (turns && disassembles) {
    out << LogLine{ tr("Rotation search"), rotationSearchName(m_options.rotation) };
    if (const problem_c * pr = currentProblem()) {
      const auto m = pr->getRotationModel().value_or(settings.rotation.model);
      out << LogLine{ tr("Play / bevel"), QString::fromStdString(btui::shortNumber(m.play) + " / " + btui::shortNumber(m.chamfer)) };
    }
  }
  const unsigned threads = settings.threads ? settings.threads : std::thread::hardware_concurrency();
  out << LogLine{ tr("Worker threads"), m_settings->workerThreads() > 0 ? QString::number(threads) : tr("%1 (automatic)").arg(threads) }
      << LogLine{ tr("Engine"), !settings.bitParallel ? tr("Dancing Cells")
                                : settings.avx512() ? tr("bit-parallel, AVX-512")
                                : settings.avx2() ? tr("bit-parallel, AVX2")
                                : settings.neon() ? tr("bit-parallel, NEON") : tr("bit-parallel") }
      << LogLine{ tr("Disassembler"), settings.disassemblerPool ? tr("in parallel") : tr("in order") };
  return out;
}

void SolverController::logRunEnd(int problem, const QString & outcome, btui::LogLevel level, const QList<LogLine> & more) {
  if (m_run.number == 0)
    return;
  const QString time = runTime(m_run.clock.elapsed());
  QList<LogLine> lines;
  QString found;
  const puzzle_c & p = m_doc->session().puzzle();
  if (problem >= 0 && unsigned(problem) < p.getNumberOfProblems()) {
    const problem_c & pr = *p.getProblem(unsigned(problem));
    lines << LogLine{ tr("Problem"), QString::fromStdString(btui::problemTitle(problem, pr.getName())) };
    if (pr.getSolveState() != SS_UNSOLVED && pr.numAssembliesKnown()) {
      const unsigned long assemblies = pr.getNumAssemblies(), solutions = pr.getNumSolutions();
      const bool counted = btui::checksDisassembly(optionsFor(problem));
      found = assemblies == 1 ? tr("1 assembly") : tr("%1 assemblies").arg(assemblies);
      if (counted)
        found += QStringLiteral(", ") + (solutions == 1 ? tr("1 solution") : tr("%1 solutions").arg(solutions));
      lines << LogLine{ tr("Found"), found } << LogLine{ tr("Kept"), QString::number(pr.getNumberOfSavedSolutions()) };
      // a search continued has more behind it than this run
      if (const double used = double(pr.getUsedTime()); used > double(m_run.clock.elapsed()) / 1000.0 + 1)
        lines << LogLine{ tr("Time in all"), timeWords(used) };
    }
  }
  lines << LogLine{ tr("This run"), time } << more;
  logDetail(m_run.entry, tr("Outcome"), found.isEmpty() ? outcome : tr("%1: %2").arg(outcome, found));
  logEvent(btui::LogCategory::Solver,
           found.isEmpty() ? tr("Search %1 %2").arg(m_run.number).arg(outcome) : tr("Search %1 %2: %3 in %4").arg(m_run.number).arg(outcome, found, time),
           lines, level);
  m_run.entry = 0;
}

// --- the run ------------------------------------------------------------------------------

void SolverController::run(bool fresh, bool prepareOnly) {
  guarded([&] {
    const problem_c * pr = currentProblem();
    if (!pr || m_thread || m_analysis)
      return;
    const gridType_c * gt = m_doc->session().puzzle().getGridType();
    // legacy cb_BtnCont's checks, in its words
    if (!(gt->getCapabilities() & gridType_c::CAP_ASSEMBLE)) {
      emit messageRequested(tr("Solver"), tr("Sorry, this space grid doesn't have an assembler (yet)!"));
      return;
    }
    if (btui::checksDisassembly(m_options) && !(gt->getCapabilities() & gridType_c::CAP_DISASSEMBLE)) {
      emit messageRequested(tr("Solver"), tr("Sorry, this space grid doesn't have a disassembler (yet)!\n"
                                             "Choose “Assemblies” to search without it."));
      return;
    }
    if (!pr->resultValid()) {
      emit messageRequested(tr("Solver"), tr("A result shape must be defined"));
      return;
    }

    const std::optional<solverSettings_t> settings = solverSettings();
    if (!settings)
      return;

    /* the explorer's search reads the shapes a fresh run resets: it closes,
     * its worker waited for, before that (a run closes it anyway) */
    closeExplorer();
    stopPlaying();
    btui::SolverParameters par = btui::solverParameters(m_options, rotates());
    /* a search that only counts, started where that can be chosen (FLTK,
     * burrTxt2), goes on doing so */
    if (!fresh)
      if (const auto was = pr->getSearchSettings(); was && was->countOnly)
        par.flags |= solveThread_c::PAR_JUST_COUNT;
    const bool disassembles = (par.flags & solveThread_c::PAR_DISASSM) != 0;
    /* The problem the thread changes. The solve thread is the one writer
     * outside the document's edits: the document is busy while it runs,
     * and what it did reads unsaved once it ends (retireThread) -- or, for
     * a run that ends in an error, stays saved (LIFECYCLE-4) unless the
     * error reset a saved search (poll), which is why a Continue does not
     * go through an edit here */
    problem_c * target = const_cast<problem_c *>(pr);
    if (fresh) {
      // legacy cb_BtnStart: the earlier results go, then the run starts afresh
      m_doc->editResults([&](puzzle_c & p) {
        target = p.getProblem(unsigned(m_problem));
        target->removeAllSolutions();
        for (unsigned i = 0; i < p.getNumberOfShapes(); i++)
          p.getShape(i)->initHotspot();
        /* a solve with turns stores the model it uses, so the file says
         * which pieces its disassemblies are for (legacy cb_BtnStart) */
        if (!prepareOnly && (par.flags & solveThread_c::PAR_ROTATION_MOVES))
          storeSolveRotationModel(*target, settings->rotation);
      });
      m_cannot.erase(m_problem);
      m_hasSelection = false;
    }
    /* which rotation search the results come from, so that the Activity
     * can say when the choice differs; Prepare disassembles nothing, the
     * Continue after it records its own */
    if (!prepareOnly && disassembles)
      m_doc->editResults([&](puzzle_c & p) {
        p.getProblem(unsigned(m_problem))->noteSolveRotationMode(btui::rotationMode(m_options, rotates()));
      });
    auto t = std::make_unique<solveThread_c>(*target, par.flags, *settings);
    t->setSortMethod(par.sortMethod);
    t->setSolutionLimits(par.limit, par.drop);
    t->setLiveSort(par.liveSort);
    if (!t->start(prepareOnly)) {
      emit messageRequested(tr("Solver"), tr("Could not start the solving process, the thread creation failed, sorry."));
      return;
    }
    m_thread = std::move(t);
    m_threadProblem = m_problem;
    m_skipped.erase(m_problem);
    // after the start: a failed one leaves Ready or Paused as they were
    m_prepared[m_problem] = prepareOnly;
    if (fresh)
      m_floor.erase(m_problem);
    updateBusy();
    m_poll.start();
    emit announceRequested(prepareOnly ? tr("Preparing the search") : tr("Search started"));
    m_run.number++;
    m_run.clock.start();
    const QString title = QString::fromStdString(btui::problemTitle(m_problem, target->getName()));
    m_run.entry = logEvent(btui::LogCategory::Solver,
                           (prepareOnly ? tr("Search %1 prepares %2") : fresh ? tr("Search %1 started on %2") : tr("Search %1 continues %2"))
                             .arg(m_run.number).arg(title),
                           problemLines(m_problem) + settingsLines(par, *settings));
    refreshRun();
    refreshSolutions(true);
  });
}

void SolverController::prepare(void) { run(true, true); }
void SolverController::start(void) { run(true, false); }
void SolverController::resume(void) { run(false, false); }

void SolverController::stop(void) {
  guarded([&] {
    if (m_thread) {
      m_thread->stop();
      logEvent(btui::LogCategory::Solver, tr("Search %1 told to stop").arg(m_run.number));
    }
    if (m_analysis && !m_analysis->stopped) {
      stopAnalysis();
      emit announceRequested(tr("Stopping the analysis"));
    }
    refreshRun();
  });
}

void SolverController::stopAll(void) {
  stop();
  guarded([&] {
    m_movements->stopSearch();
    if (m_optimize->active())
      m_optimize->dismiss();
  });
}

void SolverController::stopAnalysis(void) {
  // the poll finishes it once the worker has returned (finishAnalysis)
  m_analysis->stopped = true;
  m_analysis->stop = true;
  {
    // its results are dropped: a turn the planner leaves undecided does no harm
    std::lock_guard<std::mutex> g(m_analysis->mutex);
    if (m_analysis->context)
      m_analysis->context->stop();
  }
  m_analysis->worker.request_stop();
  updateBusy();
}

void SolverController::poll(void) {
  const LogInBackground background;
  guarded([&] {
    if (m_thread) {
      const unsigned a = m_thread->currentAction();
      if (a == solveThread_c::ACT_ASSERT) {
        const QString what = QString::fromLocal8Bit(m_thread->getAssertException().what());
        const int problem = m_threadProblem;
        retireThread(true);
        logRunEnd(problem, tr("failed"), btui::LogLevel::Error, { { tr("Internal error"), what } });
        emit messageRequested(tr("Solver"), tr("Because of an internal error the current puzzle\ncan not be solved\n\n%1").arg(what));
      } else if (a == solveThread_c::ACT_PAUSING || a == solveThread_c::ACT_FINISHED) {
        // read before the thread retires: retiring forgets its problem
        const auto it = m_prepared.find(m_threadProblem);
        const bool prepared = it != m_prepared.end() && it->second;
        const int problem = m_threadProblem;
        retireThread(true);
        QList<LogLine> more;
        if (m_skipped.contains(problem))
          more << LogLine{ tr("Turns"), tr("some were not checked; the Activity's tooltip says which") };
        logRunEnd(problem, a == solveThread_c::ACT_FINISHED ? tr("finished") : prepared ? tr("is prepared") : tr("stopped"),
                  btui::LogLevel::Info, more);
        emit announceRequested(a == solveThread_c::ACT_FINISHED ? tr("Search finished")
                               : prepared ? tr("Search prepared") : tr("Search stopped"));
      } else if (a == solveThread_c::ACT_ERROR) {
        const assembler_c::errState err = m_thread->getErrorState();
        const int param = m_thread->getErrorParam();
        /* LIFECYCLE-4: an error leaves the problem as it was, and the file
         * saved -- but for a saved search that does not restore: its state
         * is dropped (and an interrupted one's solutions with it,
         * problem_c::setAssembler), a change the file has to keep */
        const bool reset = err == assembler_c::ERR_CAN_NOT_RESTORE_VERSION ||
                           err == assembler_c::ERR_CAN_NOT_RESTORE_SYNTAX ||
                           err == assembler_c::ERR_CAN_NOT_RESTORE_INTERRUPTED;
        const int problem = m_threadProblem;
        retireThread(reset);
        QString text;
        int shape = -1;
        switch (err) {
          case assembler_c::ERR_TOO_MANY_UNITS:
            text = tr("Pieces contain %1 units too many").arg(param);
            break;
          case assembler_c::ERR_TOO_FEW_UNITS:
            text = tr("Pieces contain %1 units less than required").arg(param);
            break;
          case assembler_c::ERR_CAN_NOT_PLACE:
            text = tr("Piece %1 can be placed nowhere within the result").arg(param + 1);
            shape = param;
            break;
          case assembler_c::ERR_CAN_NOT_RESTORE_VERSION:
            text = tr("Impossible to restore the saved state because the internal format changed.\n"
                      "You either have to start from the beginning or finish with the old version of BurrTools, sorry");
            break;
          case assembler_c::ERR_CAN_NOT_RESTORE_SYNTAX:
            text = tr("Impossible to restore the saved state because something with the data is wrong.\n"
                      "You have to start from the beginning, sorry");
            break;
          case assembler_c::ERR_CAN_NOT_RESTORE_INTERRUPTED:
            text = tr("The saved search was stopped before it had any search state to save.\n"
                      "It can not be continued, so it has been reset -- please start it again.");
            break;
          case assembler_c::ERR_CAN_NOT_START:
            text = param == SS_SOLVED ? tr("The problem is already solved.\nUse Start, not Continue, to solve it again from the beginning.")
                                      : tr("The problem can not be continued in its current state.\nUse Start to solve it from the beginning.");
            break;
          case assembler_c::ERR_PUZZLE_UNHANDABLE:
            text = tr("Something went wrong the program can not solve your puzzle definitions.\n"
                      "You should send the puzzle file to the programmer!");
            break;
          case assembler_c::ERR_NONE:
            break;
        }
        logRunEnd(problem, tr("failed"), btui::LogLevel::Error,
                  { { tr("Reason"), text.isEmpty() ? tr("error %1").arg(int(err)) : text } });
        if (!text.isEmpty())
          emit messageRequested(tr("Solver"), text);
        if (shape >= 0)
          emit shapeRequested(shape);
      }
    }
    if (m_analysis)
      finishAnalysis();
    refreshRun();
    if (listDue())
      refreshSolutions(false);
    if (!m_thread && !m_analysis)
      m_poll.stop();
  });
}

void SolverController::retireThread(bool results) {
  // why it skipped turns outlives it: the Activity says so until the next search
  if (m_thread && m_threadProblem >= 0) {
    if (const unsigned skipped = m_thread->rotationsSkipped())
      m_skipped[m_threadProblem] = { skipped, m_thread->rotationRadius() };
  }
  m_thread.reset();
  m_threadProblem = -1;
  if (results)
    m_doc->editResults([](puzzle_c &) {});
  updateBusy();
  // the same solutions can read otherwise now: "Searching" ends, even with none kept
  refreshRun();
  refreshSolutions(true);
}

void SolverController::updateBusy(void) {
  // what a refused action says: the analysis has a Stop of its own
  const QString why = m_thread ? QString()
                    : m_analysis && m_analysis->stopped ? tr("Wait until the analysis has stopped")
                    : m_analysis ? tr("Stop the analysis first")
                    : m_optimize->active() ? tr("Close Optimize turns first")
                    : m_movements->busy() ? tr("Stop the Movements search first") : QString();
  m_doc->setBusy(m_thread != nullptr || m_analysis != nullptr || m_optimize->active() || m_movements->busy(), why);
}

QString SolverController::progressText(void) const {
  // one decimal (C19 §4), and never "100.0" before the end
  const double pc = std::floor(m_progress * 1000.0) / 10.0;
  return tr("%1 %").arg(pc, 0, 'f', 1);
}

void SolverController::refreshRun(void) {
  const problem_c * pr = currentProblem();
  const gridType_c * gt = m_doc->session().puzzle().getGridType();
  btui::RunFacts f;
  f.problem = pr != nullptr;
  f.threadHere = m_thread && m_threadProblem == m_problem;
  f.threadElsewhere = m_thread && m_threadProblem != m_problem;
  f.busy = m_analysis != nullptr;
  // whichever problem it analyses: the document is busy until it ends, and Stop is the way out
  f.analysing = m_analysis && !m_analysis->stopped;
  // the state once: the thread may change it between two reads
  const solveState_e st = pr ? pr->getSolveState() : SS_UNSOLVED;
  if (pr) {
    f.solvable = pr->getNumberOfPieces() > 0 && pr->resultValid() && (gt->getCapabilities() & gridType_c::CAP_ASSEMBLE);
    f.action = f.threadHere ? int(m_thread->currentAction()) : -1;
    f.solveState = int(st);
    // the assembler's fields are the thread's while it runs here
    f.canContinue = !f.threadHere && st == SS_SOLVING && pr->canStartSolving();
    auto it = m_prepared.find(m_problem);
    f.prepared = it != m_prepared.end() && it->second;
    f.otherRotationMoves = !pr->solvedWithRotationMode(btui::rotationMode(m_options, rotates()));
    f.turnsSkipped = f.threadHere ? m_thread->rotationsSkipped() != 0 : m_skipped.contains(m_problem);
  }
  m_facts = f;
  m_buttons = btui::runButtons(f);

  double progress = 0;
  QString assemblies, solutions, used, left;
  if (pr) {
    if (f.threadHere && f.action != solveThread_c::ACT_FINISHED) {
      // never back while this problem's run goes on; another problem's bar is not its floor
      double & floor = m_floor[m_problem];
      floor = std::max(floor, double(m_thread->getProgress()));
      progress = floor;
    } else if (st == SS_SOLVED)
      progress = 1;
    else if (st == SS_SOLVING && pr->getAssembler() && !f.threadHere)
      progress = std::max(double(pr->getAssembler()->getFinished()), m_floor.count(m_problem) ? m_floor[m_problem] : 0.0);
    progress = std::clamp(progress, 0.0, 1.0);

    // the counters: known unless unsolved -- read as the state above said, and
    // a reset by the thread in between (a refused restore) reads as unknown
    try {
      if (st != SS_UNSOLVED) {
        assemblies = QString::number(pr->getNumAssemblies());
        // Solutions reads "—" when the disassembly is not checked (C19 §4)
        if (btui::checksDisassembly(m_options))
          solutions = QString::number(pr->getNumSolutions());
      }
    } catch (const assert_exception &) {
      assemblies.clear();
    }
    if (solutions.isEmpty())
      solutions = QStringLiteral("\u2014");
    double usedSeconds = st != SS_UNSOLVED ? double(pr->getUsedTime()) : 0;
    if (f.threadHere)
      usedSeconds += double(m_thread->getTime());
    if (st != SS_UNSOLVED || f.threadHere)
      used = timeWords(usedSeconds);
    if (f.threadHere) {
      const auto l = btui::timeLeft(usedSeconds, progress);
      left = l ? timeWords(*l) : tr("unknown");
    }
  }

  QString act;
  switch (btui::activity(f)) {
    case btui::Activity::None:          act = QString(); break;
    case btui::Activity::Preparing:     act = tr("preparing"); break;
    case btui::Activity::Optimising:    act = tr("optimising"); break;
    case btui::Activity::Assembling:    act = tr("assembling"); break;
    case btui::Activity::Disassembling: act = tr("disassembling"); break;
    case btui::Activity::Stopping:      act = tr("please wait"); break;
    case btui::Activity::Paused:        act = tr("stopped"); break;
    case btui::Activity::Ready:         act = tr("ready (placements prepared)"); break;
    case btui::Activity::Finished:      act = tr("finished"); break;
    case btui::Activity::Partial:       act = tr("partial"); break;
    case btui::Activity::Error:         act = tr("error"); break;
  }

  QString tip;
  switch (btui::runNote(f)) {
    case btui::RunNote::None:
      break;
    case btui::RunNote::OtherRotationMoves:
      act = tr("%1, with other rotation moves").arg(act);
      tip = tr("These results come from another Rotation search than the one chosen in Search options. Start finds them with the one chosen.");
      break;
    case btui::RunNote::TurnsMayBeMissing: {
      act = tr("%1, turns may be missing").arg(act);
      // the thread's own while it is here, else what it left
      SkippedTurns why;
      if (f.threadHere)
        why = { m_thread->rotationsSkipped(), m_thread->rotationRadius() };
      else if (auto it = m_skipped.find(m_problem); it != m_skipped.end())
        why = it->second;
      QStringList lines;
      for (btui::SkippedTurns s : btui::skippedTurns(why.skipped))
        switch (s) {
          case btui::SkippedTurns::Radius:
            lines << (why.radius == 1 ? tr("Turns about pivots more than 1 cell from a turning cube were not checked")
                                      : tr("Turns about pivots more than %1 cells from a turning cube were not checked").arg(why.radius))
                         + tr(" (the reach of the rotation tables), so turns of pieces that have slid far out may have been missed.");
            break;
          case btui::SkippedTurns::Planner:
            lines << tr("The planner left some turns undecided; they may have been missed.");
            break;
          case btui::SkippedTurns::Pieces:
            lines << tr("Rotation moves were not considered in (sub)problems of more than 32 pieces.");
            break;
          case btui::SkippedTurns::Groups:
            lines << tr("With very many loosely blocked pieces, turns of several groups together were not tried.");
            break;
        }
      tip = lines.join(QLatin1Char('\n'));
      break;
    }
  }
  m_activityTip = tip;

  m_progress = progress;
  m_activityText = act;
  m_assembliesText = assemblies;
  m_solutionsText = solutions;
  m_timeUsedText = used;
  m_timeLeftText = left;
  // always: the buttons depend on more than the texts
  emit runChanged();
  keepExplorer();
}

// --- the solutions ------------------------------------------------------------------------

// the list's empty states are uicore's, in its order
static_assert(int(SolverController::NotEmpty) == int(btui::EmptyList::NotEmpty) &&
              int(SolverController::Searching) == int(btui::EmptyList::Searching) &&
              int(SolverController::NoAssemblies) == int(btui::EmptyList::NoAssemblies) &&
              int(SolverController::NoneDisassemblable) == int(btui::EmptyList::NoneDisassemblable) &&
              int(SolverController::NeverRun) == int(btui::EmptyList::NeverRun) &&
              int(SolverController::NoProblem) == int(btui::EmptyList::NoProblem) &&
              int(SolverController::NotFinished) == int(btui::EmptyList::NotFinished) &&
              int(SolverController::NoneKept) == int(btui::EmptyList::NoneKept));

void SolverController::refreshSolutions(bool force) {
  const problem_c * pr = currentProblem();
  const bool here = m_thread && m_threadProblem == m_problem;
  m_listClock.start();
  m_listStale = false;
  // a poll that would read the same: the counts and the list's revisions say
  // so without walking the list
  Signature sig;
  if (pr) {
    {
      auto lock = pr->lockSolutions();
      sig.saved = pr->getNumberOfSavedSolutions();
      sig.revision = pr->solutionsRevision();
    }
    sig.changes = solution_c::changeCount();
    sig.state = int(pr->getSolveState());
    sig.assemblies = pr->numAssembliesKnown() ? pr->getNumAssemblies() : 0;
    sig.solutions = pr->numSolutionsKnown() ? pr->getNumSolutions() : 0;
    auto c = m_cannot.find(m_problem);
    sig.cannot = c == m_cannot.end() ? 0 : c->second.size();
  }
  sig.threadHere = here;
  // the search runs, or ran at the last read: what it found last counts too
  const bool searched = here || m_signature.threadHere;
  if (!force && sig == m_signature)
    return;
  m_signature = sig;

  // the new solutions' facts only, and where their rows go
  btui::SolutionList::Change change;
  if (pr) {
    auto lock = pr->lockSolutions();
    auto it = m_cannot.find(m_problem);
    const std::vector<btui::SolutionKey> none;
    const std::vector<btui::SolutionKey> & cannot = it == m_cannot.end() ? none : it->second;
    // after an analysis only its solutions changed: their rows alone are read again
    if (!m_analysed.empty() && m_analysedProblem == m_problem)
      change = m_list.readChanged(*pr, cannot, m_analysed, btui::checksDisassembly(m_options), m_sort);
    else
      change = m_list.read(*pr, cannot, btui::checksDisassembly(m_options), m_sort);
    m_analysed.clear();
  } else
    change = m_list.clear();
  m_sortShown = btui::sortInEffect(m_list.all(), m_sort);
  if (change.none() && !force)
    return;
  // until refreshSelection() finds it again, the row stays inside the list
  if (m_row >= int(m_list.shown().size()))
    m_row = int(m_list.shown().size()) - 1;
  int maxMoves = 0;
  for (int r : m_list.shown())
    maxMoves = std::max(maxMoves, m_list.all()[size_t(r)].moves);
  // the rows stand as the list did before this read, unless it was cleared
  const bool inStep = m_rows->count() == int(m_list.shown().size() + change.removed.size() - change.inserted.size());
  if (change.reset || !inStep || maxMoves != m_maxMoves || m_preview >= 0)
    rebuildRows();      // every row's bar follows the longest, and a preview tints rows
  else {
    m_rows->removeRowsAt(change.removed);
    std::vector<RowsModel::Row> fresh;
    fresh.reserve(change.inserted.size());
    for (int r : change.inserted)
      fresh.push_back(rowOf(m_list.all()[size_t(m_list.shown()[size_t(r)])], false));
    m_rows->insertRowsAt(change.inserted, std::move(fresh));
  }

  // what the area says without rows
  btui::ListFacts lf;
  lf.problem = pr != nullptr;
  lf.rowsShown = !m_list.shown().empty();
  lf.anySaved = !m_list.all().empty();
  lf.threadHere = here;
  lf.solveState = sig.state;
  lf.assemblies = sig.assemblies;
  lf.solutions = sig.solutions;
  lf.checksDisassembly = btui::checksDisassembly(m_options);
  const EmptyState e = EmptyState(btui::emptyList(lf));
  const bool messageChanged = e != m_empty;
  m_empty = e;
  emit solutionsChanged();
  // Manage and Analyse depend on the list too
  emit runChanged();
  refreshSelection(searched);
  keepExplorer();
  // the 3D view's message follows the empty state
  if (messageChanged)
    emit sceneChanged();
}

bool SolverController::listDue(void) {
  if (!shown()) {
    m_listStale = true;            // read when the Solver shows
    return false;
  }
  const qint64 every = m_list.all().size() > kManySolutions ? kListSlowMs : kListMs;
  return !m_listClock.isValid() || m_listClock.elapsed() >= every;
}

RowsModel::Row SolverController::rowOf(const btui::SolutionFacts & f, bool doomed) const {
  return { int(f.assembly) + 1, QString::fromStdString(f.levelText), f.moves,
           m_maxMoves > 0 && f.moves > 0 ? double(f.moves) / m_maxMoves : 0.0, f.pieces, int(f.da), doomed };
}

void SolverController::rebuildRows(void) {
  // the preview of a Remove item: the rows it would take
  std::vector<int> doomed;
  if (m_preview >= 0)
    doomed = btui::toRemove(m_list.all(), m_list.shown(), m_row, btui::RemoveKind(m_preview));
  m_maxMoves = 0;
  for (int r : m_list.shown())
    m_maxMoves = std::max(m_maxMoves, m_list.all()[size_t(r)].moves);
  std::vector<RowsModel::Row> rows;
  rows.reserve(m_list.shown().size());
  for (int r : m_list.shown()) {
    const btui::SolutionFacts & f = m_list.all()[size_t(r)];
    rows.push_back(rowOf(f, std::binary_search(doomed.begin(), doomed.end(), f.index)));
  }
  m_rows->setRows(std::move(rows));
}

QString SolverController::emptyTitle(void) const {
  switch (m_empty) {
    case NotEmpty:           return QString();
    case Searching:          return tr("Searching…");
    case NoAssemblies:       return tr("No assemblies found");
    case NoneDisassemblable: return tr("No solutions to show");
    case NeverRun:           return tr("No results yet");
    case NoProblem:          return tr("No problem to solve");
    case NotFinished:        return tr("Search not finished");
    case NoneKept:           return tr("No solutions kept");
  }
  return QString();
}

QString SolverController::emptyText(void) const {
  const problem_c * pr = currentProblem();
  switch (m_empty) {
    case NotEmpty:     return QString();
    case Searching:    return tr("Solutions appear here as they are found.");
    case NoAssemblies: return tr("The pieces cannot fill the result with the current ranges and colour rules. Review the Puzzle tab.");
    case NoneDisassemblable: {
      const btui::NoneShownWhy w = btui::noneShown(
        m_list.all(), btui::checksDisassembly(m_options),
        pr && pr->numAssembliesKnown() ? std::optional<unsigned long>(pr->getNumAssemblies()) : std::nullopt);
      const QString found = w.found == 1 ? tr("1 assembly was found") : tr("%1 assemblies were found").arg(qulonglong(w.found));
      switch (w.why) {
        case btui::NoneShown::NotKept:
          return tr("%1, but none is kept.").arg(found);
        case btui::NoneShown::NotChecked:
          return tr("%1, but none has been checked for disassembly. Switch to “Assemblies” to list them, or analyse them.").arg(found);
        case btui::NoneShown::NoneApart:
          return tr("%1, but none can be disassembled. Switch to “Assemblies” to list them anyway.").arg(found);
      }
      return QString();
    }
    case NeverRun:     return tr("Press Start to search for assemblies.");
    case NoProblem:    return tr("Make a problem in the Puzzle workspace first.");
    case NotFinished:  return tr("No assembly found so far. Continue the search, or Start it again.");
    case NoneKept: {
      const unsigned long n = pr && pr->numAssembliesKnown() ? pr->getNumAssemblies() : 0;
      return n == 1 ? tr("1 assembly was found; it was removed or not kept.")
                    : tr("%1 assemblies were found; they were removed or not kept.").arg(qulonglong(n));
    }
  }
  return QString();
}

void SolverController::refreshSelection(bool searched) {
  int row = -1;
  if (!m_hasSelection)
    m_followBest = true;
  if (!m_list.shown().empty()) {
    if (m_hasSelection)
      for (size_t r = 0; r < m_list.shown().size(); r++)
        if (m_list.all()[size_t(m_list.shown()[r])].key() == m_selected) {
          row = int(r);
          break;
        }
    if (row < 0)
      row = m_hasSelection ? std::clamp(m_row, 0, int(m_list.shown().size()) - 1) : 0;
    /* on to a better one the search found, but not from under someone who
     * takes this one apart */
    if (searched && m_followBest && !m_playing && m_position == 0 && !movementsOpen())
      if (const int best = btui::bestRow(m_list.all(), m_list.shown(), m_sort, row); best >= 0)
        row = best;
  }
  const bool rowChanged = row != m_row;
  m_row = row;
  if (row < 0) {
    const bool had = m_hasSelection || !m_scene.empty();
    m_hasSelection = false;
    if (had || rowChanged) {
      stopPlaying();
      buildScene();
      emit selectionChanged();
    }
    keepExplorer();
    return;
  }
  const btui::SolutionFacts & f = m_list.all()[size_t(m_list.shown()[size_t(row)])];
  const bool solutionChanged = !m_hasSelection || f.key() != m_selected;
  m_selected = f.key();
  m_hasSelection = true;
  if (solutionChanged) {
    // a new solution starts assembled and still (C20)
    stopPlaying();
    m_position = 0;
    buildScene();
  } else {
    // its disassembly may have come or gone (Analyse, Delete): the player follows
    const bool stored = f.da == btui::DaState::Stored;
    if (stored != bool(m_moves) || !samePlayerDisassembly())
      buildScene();
  }
  emit selectionChanged();
  keepExplorer();
}

void SolverController::selectRow(int row) {
  selectRowNow(row, false);
}

void SolverController::scrubTo(int row) {
  guarded([&] { selectRowNow(row, true); });
}

void SolverController::selectRowNow(int row, bool deferScene) {
  if (m_list.shown().empty())
    return;
  row = std::clamp(row, 0, int(m_list.shown().size()) - 1);
  const btui::SolutionFacts & f = m_list.all()[size_t(m_list.shown()[size_t(row)])];
  if (m_hasSelection && f.key() == m_selected)
    return;
  m_selected = f.key();
  m_hasSelection = true;
  m_row = row;
  // the best one chosen: the next better one follows; by Number or Pieces none is best
  const int best = btui::bestRow(m_list.all(), m_list.shown(), m_sort, row);
  m_followBest = best == row;
  stopPlaying();
  m_position = 0;
  if (m_preview >= 0)
    rebuildRows();
  if (deferScene) {
    // the title and tiles now, the scene once a frame
    if (!m_sceneTimer.isActive())
      m_sceneTimer.start();
  } else {
    m_sceneTimer.stop();
    buildScene();
  }
  emit positionChanged();
  emit selectionChanged();
  keepExplorer();
}

void SolverController::clickSort(int key) {
  if (key < 0 || key > int(btui::ListKey::Pieces))
    return;
  if (!btui::listKeyAvailable(m_list.all(), btui::ListKey(key)))
    return;
  m_sort = btui::clickSort(m_sortShown, btui::ListKey(key));
  refreshSolutions(true);
}

void SolverController::showAssemblies(void) {
  setDisassemble(false);
}

void SolverController::setView(const QString & v) {
  const QString n = v == QLatin1String("slider") ? v : QStringLiteral("list");
  if (n == m_view)
    return;
  m_view = n;
  m_settings->setStringValue(kSolutionsView, n);
  emit viewChanged();
}

int SolverController::selectedNumber(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  return f ? int(f->assembly) + 1 : 0;
}

QString SolverController::selectedLevel(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  if (!f)
    return QString();
  return f->levelText.empty() ? QStringLiteral("—") : QString::fromStdString(f->levelText);
}

QString SolverController::selectedMoves(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  if (!f)
    return QString();
  QString text = f->moves < 0 ? QStringLiteral("—") : QString::number(f->moves);
  if (f->turns > 0)
    text = tr("%1 · %2").arg(text, f->turns == 1 ? tr("1 turn") : tr("%1 turns").arg(f->turns));
  if (f->play)
    text = tr("%1 · play %2–%3").arg(text, QString::number(f->play->lower, 'f', 3), QString::number(f->play->upper, 'f', 3));
  return text;
}

QString SolverController::selectedMovesTip(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  if (!f || !f->play)
    return QString();
  const btui::MeasuredPlay & p = *f->play;
  auto n = [](double v) { return QString::number(v, 'f', 4); };
  QString tip = tr("It works at play %1; no motion the planner tries works below %2. Both at bevel %3.")
                    .arg(n(p.upper), n(p.lower), n(p.bevel));
  if (p.hasBevel)
    tip += QLatin1Char(' ') + tr("At play %1 it works with bevel %2, not below %3.")
                                  .arg(n(p.bevelPlay), n(p.bevelUpper), n(p.bevelLower));
  return tip;
}

int SolverController::selectedPieces(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  return f ? f->pieces : 0;
}

int SolverController::selectedDa(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  return f ? int(f->da) : int(btui::DaState::NotChecked);
}

bool SolverController::movementsPathStored(void) const {
  return selectedFacts() && selectedDa() == int(btui::DaState::Stored);
}

bool SolverController::canMovements(void) const {
  /* any selected solution, its disassembly stored or not: the tree searches
   * the moves from its assembly; the stored one, if any, marks its path */
  return selectedFacts() && !m_thread && canDisassemble();
}

QString SolverController::tagText(void) const {
  if (!selectedFacts())
    return QString();
  return tr("Solution %1 of %2").arg(m_row + 1).arg(m_list.shown().size());
}

QString SolverController::tagShortText(void) const {
  if (!selectedFacts())
    return tagText();
  //: the view tag where "Solution 1 of 100" does not fit: Solution 1 / 100
  return tr("Soln %1/%2").arg(m_row + 1).arg(m_list.shown().size());
}

QString SolverController::tagStackedText(void) const {
  if (!selectedFacts())
    return tagText();
  //: the view tag on two lines, where even the short form does not fit
  return tr("Solution\n%1 of %2").arg(m_row + 1).arg(m_list.shown().size());
}

void SolverController::toggleExplorer(const QString & kind) {
  if (kind != QLatin1String("movements"))
    return;
  if (!canMovements()) {
    // a refusal is no close: an open tree stays as it is, and says why
    emit flashRequested(canDisassemble() ? tr("Movements needs a selected solution, while no search runs")
                                         : tr("Movements needs a voxel type with a disassembler"));
    return;
  }
  if (m_explorer == kind) {
    closeExplorer();
    return;
  }
  if (!openMovements()) {
    emit flashRequested(tr("Movements could not open this solution"));
    return;
  }
  m_explorer = kind;
  // the left card folds to its rail, the right card as wide as dragged last
  m_layout->setExploring(true);
  emit explorerChanged();
  composeScene();
}

void SolverController::closeExplorer(void) {
  if (m_explorer.isEmpty())
    return;
  m_explorer.clear();
  m_movements->close();
  m_followedStep = -1;
  m_layout->setExploring(false);
  emit explorerChanged();
  composeScene();
}

/* the tree shuts itself when what it browses goes (AC-C19-05), and shows
 * the tree of another solution selected meanwhile, or of this one with its
 * disassembly come or gone (Analyse, Delete): the path it marks */
void SolverController::keepExplorer(void) {
  if (!movementsOpen())
    return;
  if (!canMovements()) {
    closeExplorer();
    return;
  }
  if (m_movements->active() && m_movementsKey == m_selected && m_movementsProblem == currentProblem()
      && m_movementsHasPath == movementsPathStored() && sameMovementsPath()
      && m_movementsRotation == btui::rotationMode(m_options, rotates()))
    return;
  if (openMovements())
    composeScene();
  else
    closeExplorer();
}

/* The tree marks the disassembly stored still, not just one: Analyse can
 * replace it with another (review of #246). Compared only when a solution
 * changed since (solution_c::changeCount), move for move then. */
bool SolverController::sameMovementsPath(void) {
  return guarded([&]() -> bool {
    const problem_c * pr = currentProblem();
    if (!pr)
      return false;
    auto lock = pr->lockSolutions();
    const uint64_t changes = solution_c::changeCount();
    if (changes == m_movementsChanges)
      return true;
    const solution_c * s = selectedSolution(*pr);
    if (!s || !m_movements->holdsPath(s->getDisassembly()))
      return false;
    m_movementsChanges = changes;
    return true;
  });
}

const solution_c * SolverController::selectedSolution(const problem_c & pr) const {
  unsigned twin = 0;
  for (unsigned i = 0; i < pr.getNumberOfSavedSolutions(); i++) {
    const solution_c * s = pr.getSavedSolution(i);
    if (s->getAssemblyNumber() == m_selected.assembly && twin++ == m_selected.twin)
      return s;
  }
  return nullptr;
}

bool SolverController::samePlayerDisassembly(void) {
  return guarded([&]() -> bool {
    const problem_c * pr = currentProblem();
    if (!pr || !m_moves)
      return true;
    auto lock = pr->lockSolutions();
    const uint64_t changes = solution_c::changeCount();
    if (changes == m_movesChanges)
      return true;
    const solution_c * s = selectedSolution(*pr);
    if (!s || !s->getDisassembly() || btui::separationText(*s->getDisassembly()) != m_movesText)
      return false;
    m_movesChanges = changes;
    return true;
  });
}

bool SolverController::openMovements(void) {
  return guarded([&]() -> bool {
    const problem_c * pr = currentProblem();
    if (!pr || !m_hasSelection)
      return false;
    const std::optional<solverSettings_t> settings = solverSettings();
    if (!settings)
      return false;
    auto lock = pr->lockSolutions();
    unsigned twin = 0;
    for (unsigned i = 0; i < pr->getNumberOfSavedSolutions(); i++) {
      const solution_c * s = pr->getSavedSolution(i);
      if (s->getAssemblyNumber() != m_selected.assembly || twin++ != m_selected.twin)
        continue;
      /* where the problem's pieces may rotate, the tree turns them, searched
       * as the solve searches (its search runs on a worker); its tables are
       * built on a worker first, and the tree opens when they are
       * (tablesReady) */
      const int number = int(s->getAssemblyNumber()) + 1;
      const rotationSettings_t & turns = settings->rotation;
      m_movementsRotation = turns.mode;
      // the tree it replaces goes now, not once the tables are built
      m_movements->close();
      if (!m_movements->prepareTables(rotationTablesJob(*pr, turns), number)) {
        m_movementsKey = m_selected;
        m_movementsProblem = pr;
        m_movementsHasPath = movementsPathStored();
        return true;
      }
      std::shared_ptr<rotationContext_c> rotation = rotationContextFor(*pr, turns);
      /* the stored disassembly is the tree's path; a tree that only slides
       * follows one that turns pieces up to its first turn */
      const separation_c * path = s->getDisassembly();
      const std::vector<btui::PieceChip> chips = btui::pieceChips(*pr, s->getAssembly());
      const std::vector<QColor> colours = chipColours(chips);
      const unsigned reach = 2 * getResultShape(*pr)->getBiggestDimension();
      m_movements->open(*pr, *s->getAssembly(), path, *settings, std::move(rotation), reach, number, chips, colours);
      m_movementsKey = m_selected;
      m_movementsProblem = pr;
      m_movementsHasPath = path != nullptr;
      m_movementsChanges = solution_c::changeCount();
      /* the tree starts empty, at the assembly (product feedback 2026-12-11:
       * closing empties it); past the start the scene stays the player's,
       * and the tree follows from its next move */
      m_followedStep = int(std::floor(m_position + 1e-6));
      if (m_position > 0)
        m_movements->givePlayerTheScene();
      return true;
    }
    return false;
  });
}

// --- the player ----------------------------------------------------------------------------

int SolverController::playerState(void) const {
  const btui::SolutionFacts * f = selectedFacts();
  if (!f)
    return NothingToPlay;
  switch (btui::DaState(selectedDa())) {
    // turns too: the scene turns a piece about the move's pivot (#231)
    case btui::DaState::Stored:     return m_moves && m_total > 0 ? Playable : NoneStored;
    case btui::DaState::LevelOnly:  return LevelOnly;
    case btui::DaState::Cannot:     return CannotDisassemble;
    case btui::DaState::NotChecked: return canDisassemble() ? NotChecked : NoDisassembler;
  }
  return NothingToPlay;
}

QString SolverController::moveText(void) const {
  if (playerState() != Playable)
    return QString();
  return tr("Move %1 / %2").arg(m_position, 0, 'f', 1).arg(int(std::lround(m_total)));
}

void SolverController::setSpeed(double v) {
  double best = btui::playSpeeds[1];
  for (double s : btui::playSpeeds)
    if (std::abs(s - v) < std::abs(best - v))
      best = s;
  if (best == m_speed)
    return;
  m_speed = best;
  emit viewChanged();
}

void SolverController::stopPlaying(void) {
  if (!m_playing)
    return;
  m_playing = false;
  m_play.stop();
  emit positionChanged();
}

void SolverController::togglePlay(void) {
  if (m_playing) {
    stopPlaying();
    return;
  }
  if (playerState() != Playable) {
    emit flashRequested(m_row < 0 ? tr("Nothing to play yet") : tr("No disassembly is stored for this solution"));
    return;
  }
  if (m_position >= m_total)
    setPosition(0);
  m_playing = true;
  m_playClock.start();
  m_play.start();
  emit positionChanged();
}

void SolverController::tick(void) {
  const double dt = double(m_playClock.nsecsElapsed()) / 1e9;
  m_playClock.restart();
  const double to = btui::playedTo(m_position, m_total, dt, m_speed);
  setPosition(to);
  if (to >= m_total)
    stopPlaying();
}

void SolverController::setPosition(double pos) {
  pos = std::clamp(pos, 0.0, m_total);
  if (pos == m_position)
    return;
  m_position = pos;
  // the explorer follows the player a whole move at a time, and gives it the scene
  if (movementsOpen() && m_movements->active()) {
    const int step = int(std::floor(pos + 1e-6));
    if (step != m_followedStep || m_movements->leadsScene()) {
      m_followedStep = step;
      m_movements->playerAt(step);
    }
  }
  composeScene();
  emit positionChanged();
}

void SolverController::seek(double pos) {
  // dragging the slider pauses (C20)
  stopPlaying();
  setPosition(pos);
}

void SolverController::transport(const QString & which) {
  if (which == QLatin1String("play")) {
    togglePlay();
    return;
  }
  stopPlaying();
  if (which == QLatin1String("start"))
    setPosition(0);
  else if (which == QLatin1String("back"))
    setPosition(btui::stepMove(m_position, m_total, -1));
  else if (which == QLatin1String("fwd"))
    setPosition(btui::stepMove(m_position, m_total, 1));
  else if (which == QLatin1String("end"))
    setPosition(m_total);
}

bool SolverController::key(const QString & context, int key, bool shift) {
  bool known = false;
  const btui::SolverKey k = solverKeyOf(key, known);
  if (!known)
    return false;
  const btui::KeyContext c = context == QLatin1String("seekbar") ? btui::KeyContext::Seekbar
                           : context == QLatin1String("slider") ? btui::KeyContext::Slider : btui::KeyContext::List;
  const btui::SolverAction a = btui::solverKey(c, k, shift);
  const int before = m_row;
  switch (a) {
    case btui::SolverAction::None:           return false;
    case btui::SolverAction::TogglePlay:     togglePlay(); break;
    case btui::SolverAction::MoveBack:       transport(QStringLiteral("back")); break;
    case btui::SolverAction::MoveForward:    transport(QStringLiteral("fwd")); break;
    case btui::SolverAction::ToAssembled:    transport(QStringLiteral("start")); break;
    case btui::SolverAction::ToDisassembled: transport(QStringLiteral("end")); break;
    case btui::SolverAction::Pause:
      // Esc while nothing plays is the window's (its Esc ladder)
      if (!m_playing)
        return false;
      stopPlaying();
      break;
    case btui::SolverAction::Remove:
      // the list's Delete: Manage ▸ At, which the card confirms (it handles the key)
      return false;
    case btui::SolverAction::Previous:
    case btui::SolverAction::Next:
    case btui::SolverAction::First:
    case btui::SolverAction::Last:
    case btui::SolverAction::PageBack:
    case btui::SolverAction::PageForward:
      selectRow(btui::rowAfter(a, m_row, int(m_list.shown().size())));
      // the list keeps the focus: a screen reader hears the new row through this
      if (m_row != before && m_row >= 0)
        emit announceRequested(rowName(m_row));
      break;
  }
  return true;
}

QString SolverController::rowName(int row) const {
  if (row < 0 || row >= int(m_list.shown().size()))
    return QString();
  const btui::SolutionFacts & f = m_list.all()[size_t(m_list.shown()[size_t(row)])];
  const QString level = f.levelText.empty() ? tr("level unknown") : tr("level %1").arg(QString::fromStdString(f.levelText));
  return tr("Solution %1 of %2, assembly %3, %4").arg(row + 1).arg(m_list.shown().size()).arg(f.assembly + 1).arg(level);
}

// --- the pieces and the scene ----------------------------------------------------------------

SolverController::SceneLook SolverController::sceneLook(void) const {
  SceneLook l;
  l.style = m_settings->voxelStyleValue();
  l.shapeColours = Theme::shapeColours();
  l.colours = m_settings->colourViewValue();
  // the palette only shows in the voxel colour view
  if (l.colours == btui::ColorMode::Voxel) {
    const puzzle_c & p = m_doc->session().puzzle();
    for (unsigned i = 0; i < p.colorNumber(); i++) {
      unsigned char r, g, b;
      p.getColor(i, &r, &g, &b);
      l.palette.push_back({ r / 255.0f, g / 255.0f, b / 255.0f });
    }
  }
  if (const auto m = btui::drawnRotationModel(currentProblem()))
    l.stlModel = std::make_pair(m->play, m->chamfer);
  return l;
}

void SolverController::restyle(void) {
  if (!m_sceneBuilt || sceneLook() == m_built)
    return;
  if (shown()) {
    buildScene();
    emit selectionChanged();
  } else
    m_stale = true;
}

void SolverController::buildScene(void) {
  guarded([&] {
    const problem_c * pr = currentProblem();
    m_scene = btui::SolutionScene();
    m_moves.reset();
    m_movesText.clear();
    m_movesChanges = solution_c::changeCount();
    m_total = 0;
    m_reach = 0;
    m_chips.clear();
    m_built = sceneLook();
    m_sceneBuilt = true;
    if (pr) {
      btui::MeshOptions opt;
      opt.style = m_built.style;
      opt.shapeColours = m_built.shapeColours;
      opt.colors = m_built.colours;
      opt.palette = m_built.palette;
      if (m_built.stlModel)
        opt.stlModel = rotationGeometry::model_t{ m_built.stlModel->first, m_built.stlModel->second };
      if (m_hasSelection) {
        // copies of what the thread may change, read under its lock; found by
        // its key, as a live-sorted search moves it between polls
        auto lock = pr->lockSolutions();
        unsigned twin = 0;
        for (unsigned i = 0; i < pr->getNumberOfSavedSolutions(); i++) {
          const solution_c * s = pr->getSavedSolution(i);
          if (s->getAssemblyNumber() != m_selected.assembly || twin++ != m_selected.twin)
            continue;
          m_scene = btui::SolutionScene::build(*pr, s->getAssembly(), opt);
          m_chips = btui::pieceChips(*pr, s->getAssembly());
          // as far as a removed piece goes, played or picked in Movements
          const unsigned reach = 2 * getResultShape(*pr)->getBiggestDimension();
          m_reach = float(reach);
          if (const separation_c * d = s->getDisassembly()) {
            m_moves = std::make_unique<disasmToMoves_c>(d, reach, pr->getNumberOfPieces());
            m_movesText = btui::separationText(*d);
            m_total = d->sumMoves();
          }
          break;
        }
      }
    }
    m_position = std::clamp(m_position, 0.0, m_total);
    refreshChips();
    // the tree's chips in the scene's colours (Settings, Shape colours)
    if (movementsOpen() && m_movements->active() && m_movementsKey == m_selected)
      m_movements->setPieceColours(m_chips, chipColours(m_chips));
    m_framing++;
    composeScene();
    // the player's counter and seekbar read the moves just built
    emit positionChanged();
  });
}

void SolverController::refreshChips(void) {
  std::vector<RowsModel::Row> rows;
  for (const btui::PieceChip & c : m_chips) {
    const auto it = m_states.find(c.id);
    const btui::PieceState st = it == m_states.end() ? btui::PieceState::Solid : it->second;
    const QString id = QString::fromStdString(c.id);
    const QString word = st == btui::PieceState::Solid ? tr("solid") : st == btui::PieceState::Wireframe ? tr("wireframe") : tr("hidden");
    rows.push_back({ id, toQColor(Theme::shapeColours().of(c.shape, c.copy)), int(st),
                     tr("%1 — %2. Click to cycle: solid → wireframe → hidden").arg(id, word) });
  }
  m_pieces->setRows(std::move(rows));
}

std::vector<btui::PieceState> SolverController::sceneStates(void) const {
  std::vector<btui::PieceState> states;
  for (const btui::PieceChip & c : m_chips) {
    if (size_t(c.piece) >= states.size())
      states.resize(size_t(c.piece) + 1, btui::PieceState::Solid);
    const auto it = m_states.find(c.id);
    states[size_t(c.piece)] = it == m_states.end() ? btui::PieceState::Solid : it->second;
  }
  // the pieces of a move hovered in the explorer
  if (movementsOpen() && m_movements->active())
    m_movements->highlight(states);
  return states;
}

piecePositions_c * SolverController::scenePositions(void) const {
  if (m_moves)
    m_moves->setStep(float(m_position), true, true);
  // a state picked in the explorer
  if (movementsOpen() && m_movements->active() && m_movements->leadsScene())
    return m_movements->scenePositions();
  return m_moves.get();
}

void SolverController::composeScene(void) {
  // every frame of an eased move and of the player: in memory used before
  std::shared_ptr<btui::ShapeMesh> mesh = m_meshPool.take();
  m_scene.compose(*mesh, m_wire, scenePositions(), sceneStates(), m_xray);
  m_sceneMesh = std::move(mesh);
  m_sceneRevision++;
  emit sceneChanged();
}

void SolverController::cyclePiece(int row) {
  if (row < 0 || row >= int(m_chips.size()))
    return;
  const std::string & id = m_chips[size_t(row)].id;
  const auto it = m_states.find(id);
  setPieceState(id, btui::nextPieceState(it == m_states.end() ? btui::PieceState::Solid : it->second));
}

bool SolverController::hidePieceAt(btui::Vec3 origin, btui::Vec3 dir) {
  int piece = -1;
  guarded([&] { piece = m_scene.pieceAt(origin, dir, scenePositions(), sceneStates()); });
  for (const btui::PieceChip & c : m_chips)
    if (piece >= 0 && c.piece == piece) {
      setPieceState(c.id, btui::PieceState::Hidden);
      return true;
    }
  return false;
}

void SolverController::setPieceState(const std::string & id, btui::PieceState next) {
  if (next == btui::PieceState::Solid)
    m_states.erase(id);
  else
    m_states[id] = next;
  // what is drawn changes, not the meshes, the camera or the player
  refreshChips();
  composeScene();
  const QString word = next == btui::PieceState::Solid ? tr("solid") : next == btui::PieceState::Wireframe ? tr("wireframe") : tr("hidden");
  emit announceRequested(tr("%1 %2").arg(QString::fromStdString(id), word));
}

void SolverController::showAllPieces(void) {
  if (m_states.empty())
    return;
  m_states.clear();
  refreshChips();
  composeScene();
}

void SolverController::setXray(bool v) {
  if (v == m_xray)
    return;
  m_xray = v;
  m_settings->setBoolValue(kShowThrough, v);
  // the wireframes' outlines move between the mesh and the lines over it
  composeScene();
}

QString SolverController::sceneMessage(void) const {
  if (!m_scene.empty())
    return QString();
  if (m_thread && m_threadProblem == m_problem)
    return tr("Searching…");
  switch (m_empty) {
    case NoneDisassemblable: return btui::checksDisassembly(m_options) ? tr("No assembly can be taken apart — nothing to show")
                                                                       : tr("No solution kept — nothing to show");
    case NoneKept:           return tr("No solution kept — nothing to show");
    case NoAssemblies:       return tr("No assemblies found — nothing to show");
    case NotFinished:        return tr("The search is not finished — Continue it to find assemblies");
    case NoProblem:          return tr("No problem to solve");
    case NotEmpty:
    case Searching:
    case NeverRun:           break;
  }
  return tr("Run the solver to see solutions here");
}

QString SolverController::statusText(void) const {
  const problem_c * pr = currentProblem();
  if (!pr)
    return QString();
  QString found;
  if (pr->numAssembliesKnown()) {
    const unsigned long n = pr->getNumAssemblies();
    found = n == 1 ? tr("1 assembly found") : tr("%1 assemblies found").arg(qulonglong(n));
    if (btui::checksDisassembly(m_options) && pr->numSolutionsKnown())
      found = tr("%1, %2 can be disassembled").arg(found).arg(pr->getNumSolutions());
  } else
    found = tr("not solved yet");
  const QString act = m_activityText.isEmpty() ? QString() : tr(" · Activity: %1").arg(m_activityText);
  return tr("Problem <b>P%1</b> — %2%3").arg(m_problem + 1).arg(found, act);
}

// --- Manage ----------------------------------------------------------------------------------

bool SolverController::canManage(void) const {
  return currentProblem() && !m_thread && !m_analysis && !m_optimize->active() && !m_list.all().empty();
}

bool SolverController::canOptimize(void) const {
  const btui::SolutionFacts * sel = selectedFacts();
  return canManage() && sel && sel->turns > 0;
}

void SolverController::optimizeTurns(void) {
  guarded([&] {
    if (!canOptimize() || !m_hasSelection)
      return;
    const std::optional<solverSettings_t> settings = solverSettings();
    if (!settings)
      return;
    /* the planner measures every turn whatever the search would be; the
     * problem's play and bevel come with it (optimizeTurns) */
    rotationSettings_t rotation = settings->rotation;
    if (rotation.mode == ROTATION_OFF)
      rotation.mode = ROTATION_BALANCED;
    stopPlaying();
    if (m_optimize->start(m_doc->session().puzzle(), m_problem, m_selected, rotation)) {
      logEvent(btui::LogCategory::Solver, tr("Optimize turns started on %1").arg(QString::fromStdString(btui::problemId(m_problem))),
               QList<LogLine>{ { tr("Assembly"), QString::number(m_selected.assembly) },
                               { tr("Turns"), QString::number(selectedFacts()->turns) } } + problemLines(m_problem));
      emit optimizeRequested();
    }
  });
}

void SolverController::keepOptimizedTurns(void) {
  guarded([&] {
    if (!m_optimize->canKeep())
      return;
    const int problem = m_optimize->problem();
    const btui::SolutionKey key = m_optimize->key();
    /* the player and the explorer read the disassembly that goes: they let
     * go first, and come back on the new one */
    const bool explorerWasOpen = movementsOpen();
    stopPlaying();
    closeExplorer();
    m_moves.reset();
    std::unique_ptr<separation_c> optimized = m_optimize->takeDisassembly();
    const solutionPlay_t play = m_optimize->play();
    bool stored = false;
    m_doc->editResults([&](puzzle_c & p) {
      if (problem < 0 || unsigned(problem) >= p.getNumberOfProblems())
        return;
      problem_c * pr = p.getProblem(unsigned(problem));
      auto lock = pr->lockSolutions();
      const int at = btui::savedIndexOf(btui::solutionKeys(*pr), key);
      if (at < 0)
        return;
      solution_c * s = pr->getSavedSolution(unsigned(at));
      s->setDisassembly(std::move(optimized));
      s->setPlay(play);
      stored = true;
    });
    refreshSolutions(true);
    buildScene();
    emit selectionChanged();
    if (explorerWasOpen && problem == m_problem)
      toggleExplorer(QStringLiteral("movements"));
    if (stored) {
      logNoUndo(logEvent(btui::LogCategory::Solver, tr("Optimized turns kept with a solution of %1").arg(QString::fromStdString(btui::problemId(problem))),
                         { { tr("Assembly"), QString::number(key.assembly) },
                           { tr("Play measured"), QString::fromStdString(btui::shortNumber(play.upper)) },
                           { tr("At bevel"), QString::fromStdString(btui::shortNumber(play.bevel)) } }));
      emit flashRequested(tr("The measured play is kept with the solution"));
    }
  });
}

bool SolverController::canAnalyse(void) const {
  return canManage() && canDisassemble();
}

QString SolverController::analysingText(void) const {
  if (!m_analysis)
    return QString();
  if (m_analysis->stopped)
    return tr("Stopping the analysis…");
  return m_analysis->total == 1 ? tr("Analysing 1 assembly…") : tr("Analysing %1 assemblies…").arg(m_analysis->total);
}

void SolverController::setPreviewRemove(int kind) {
  if (kind < -1 || kind > int(btui::RemoveKind::All))
    kind = -1;
  if (kind == m_preview)
    return;
  m_preview = kind;
  // only the rows' preview column changes: nothing to read again
  rebuildRows();
  emit solutionsChanged();
}

int SolverController::removeCount(int kind) const {
  if (kind < 0 || kind > int(btui::RemoveKind::All))
    return 0;
  return int(btui::toRemove(m_list.all(), m_list.shown(), m_row, btui::RemoveKind(kind)).size());
}

void SolverController::removeSolutions(int kind) {
  guarded([&] {
    if (!canManage() || kind < 0 || kind > int(btui::RemoveKind::All))
      return;
    const btui::SolutionFacts * sel = selectedFacts();
    const btui::Removal plan = btui::removal(m_list.all(), m_list.shown(), m_row, btui::RemoveKind(kind),
                                             sel ? sel->index : -1);
    const std::vector<int> & gone = plan.gone;
    if (gone.empty())
      return;
    const int above = plan.above;
    const bool selectedGone = plan.selectedGone;
    const int row = m_row;
    m_doc->editResults([&](puzzle_c & p) {
      problem_c * pr = p.getProblem(unsigned(m_problem));
      auto lock = pr->lockSolutions();
      // a twin after a removed one of its number moves up: the keys kept
      // here follow it (btui::SolutionKey)
      const std::vector<btui::SolutionKey> before = btui::solutionKeys(*pr);
      if (auto c = m_cannot.find(m_problem); c != m_cannot.end())
        c->second = btui::keysAfterRemoval(before, gone, c->second);
      if (m_hasSelection && !selectedGone) {
        const std::vector<btui::SolutionKey> sel = btui::keysAfterRemoval(before, gone, { m_selected });
        if (!sel.empty())
          m_selected = sel.front();
      }
      // one pass: a removal one index at a time is quadratic, and "All before
      // this one" near the end of 40,000 solutions would hold the lock for long
      pr->removeSolutions(std::vector<unsigned>(gone.begin(), gone.end()));
    });
    m_preview = -1;
    // keep the selected solution, or select the one that took its place
    if (selectedGone)
      m_hasSelection = false;
    m_row = row - above;
    refreshSolutions(true);
    if (selectedGone && !m_list.shown().empty())
      selectRow(btui::rowAfterRemoval(row, above, int(m_list.shown().size())));
    static const char * const kinds[] = { QT_TR_NOOP("the selected one"), QT_TR_NOOP("all before the selected one"),
                                          QT_TR_NOOP("all after the selected one"), QT_TR_NOOP("those without a disassembly"),
                                          QT_TR_NOOP("all") };
    logNoUndo(logEvent(btui::LogCategory::Solver,
                       (gone.size() == 1 ? tr("1 solution removed from %1") : tr("%1 solutions removed from %2").arg(gone.size()))
                         .arg(QString::fromStdString(btui::problemId(m_problem))),
                       { { tr("Removed"), tr(kinds[kind]) },
                         { tr("Left"), QString::number(m_list.all().size()) },
                         { tr("Undo"), tr("does not bring them back") } }));
    emit flashRequested(gone.size() == 1 ? tr("1 solution removed") : tr("%1 solutions removed").arg(gone.size()));
  });
}

void SolverController::deleteDisassembly(bool all) {
  guarded([&] {
    if (!canManage())
      return;
    const btui::SolutionFacts * sel = selectedFacts();
    const int index = sel ? sel->index : -1;
    if (!all && index < 0)
      return;
    m_doc->editResults([&](puzzle_c & p) {
      problem_c * pr = p.getProblem(unsigned(m_problem));
      auto lock = pr->lockSolutions();
      for (unsigned i = 0; i < pr->getNumberOfSavedSolutions(); i++)
        if (all || int(i) == index)
          pr->getSavedSolution(i)->removeDisassembly();
    });
    refreshSolutions(true);
    logNoUndo(logEvent(btui::LogCategory::Solver,
                       (all ? tr("Every disassembly of %1 deleted") : tr("A disassembly of %1 deleted"))
                         .arg(QString::fromStdString(btui::problemId(m_problem))),
                       { { tr("Undo"), tr("does not bring it back; Analyse finds it again") } }));
    emit flashRequested(all ? tr("Every disassembly deleted") : tr("Disassembly deleted"));
  });
}

void SolverController::analyse(const QString & which) {
  guarded([&] {
    const problem_c * pr = currentProblem();
    if (!pr || !canAnalyse())
      return;
    const btui::SolutionFacts * sel = selectedFacts();
    const int selected = sel ? sel->index : -1;
    // the ones an analysis already found cannot come apart: their search is
    // the slowest, and it would say the same
    const auto c = m_cannot.find(m_problem);
    auto knownCannot = [&](btui::SolutionKey k) {
      return c != m_cannot.end() && std::binary_search(c->second.begin(), c->second.end(), k);
    };
    // each with the saved solution it comes from: the list stays as it is
    // while the analysis runs (the document is busy)
    struct Work {
      unsigned index, assembly, twin;
      std::unique_ptr<assembly_c> copy;
    };
    std::vector<Work> work;
    {
      auto lock = pr->lockSolutions();
      const std::vector<btui::SolutionKey> keys = btui::solutionKeys(*pr);
      for (unsigned i = 0; i < pr->getNumberOfSavedSolutions(); i++) {
        const solution_c * s = pr->getSavedSolution(i);
        const bool want = which == QLatin1String("all") ? true
                        : which == QLatin1String("missing") ? s->getDisassembly() == nullptr && !knownCannot(keys[i])
                        : int(i) == selected;
        if (want && s->getAssembly())
          work.push_back({ i, s->getAssemblyNumber(), keys[i].twin, std::make_unique<assembly_c>(s->getAssembly()) });
      }
    }
    if (work.empty()) {
      emit flashRequested(tr("Nothing to analyse"));
      return;
    }
    const std::optional<solverSettings_t> settings = solverSettings();
    if (!settings)
      return;
    auto a = std::make_unique<Analysis>();
    a->problem = m_problem;
    a->total = int(work.size());
    Analysis * raw = a.get();
    const problem_c * prob = pr;
    a->worker = std::jthread([raw, prob, settings = *settings, work = std::move(work)](std::stop_token stop) mutable {
      // on every way out, the last thing it does: the poll may join it then
      struct Finished {
        std::atomic<bool> & f;
        ~Finished() { f.store(true, std::memory_order_release); }
      } finished{ raw->finished };
      try {
        // the tables take a while the first time: here, not on the GUI thread
        std::shared_ptr<rotationContext_c> context;
        if (settings.rotation.mode != ROTATION_OFF) {
          context = rotationContextFor(*prob, settings.rotation);
          std::lock_guard<std::mutex> g(raw->mutex);
          raw->context = context;
          if (raw->stop)
            return;
        }
        disassembler_0_c dis(*prob, settings, context);
        dis.setStop(&raw->stop);
        for (Work & w : work) {
          if (stop.stop_requested())
            return;
          auto tree = dis.disassemble(w.copy.get());
          /* given up on: that says nothing of the assembly. The stop also
           * cuts a turn planner short, which dis.stopped() only notices at
           * the next node: a null result then is no verdict either */
          if (dis.stopped() || (context && context->stopping()))
            return;
          std::lock_guard<std::mutex> g(raw->mutex);
          raw->results.push_back({ w.index, w.assembly, std::move(tree), w.twin });
          raw->done++;
        }
      } catch (...) {
        raw->failed = true;
      }
    });
    m_analysis = std::move(a);
    updateBusy();
    m_poll.start();
    emit announceRequested(analysingText());
    m_analysisRun.number++;
    m_analysisRun.clock.start();
    m_analysisRun.entry = logEvent(btui::LogCategory::Solver,
        tr("Analysis %1 started: %2 of %3").arg(m_analysisRun.number)
          .arg(m_analysis->total == 1 ? tr("1 assembly") : tr("%1 assemblies").arg(m_analysis->total),
               QString::fromStdString(btui::problemTitle(m_problem, pr->getName()))),
        QList<LogLine>{ { tr("Which"), which == QLatin1String("all") ? tr("every solution")
                                       : which == QLatin1String("missing") ? tr("those without a disassembly") : tr("the selected solution") } }
          + problemLines(m_problem) + settingsLines(btui::solverParameters(m_options, rotates()), *settings));
    refreshRun();
  });
}

QList<int> SolverController::selectedShapes(void) const {
  QList<int> out;
  const problem_c * pr = currentProblem();
  const btui::SolutionFacts * sel = selectedFacts();
  if (!pr || !sel)
    return out;
  auto lock = pr->lockSolutions();
  if (unsigned(sel->index) < pr->getNumberOfSavedSolutions())
    for (int s : btui::placedShapes(*pr, pr->getSavedSolution(unsigned(sel->index))->getAssembly()))
      out << s;
  return out;
}

void SolverController::finishAnalysis(void) {
  Analysis & a = *m_analysis;
  std::vector<Analysis::Result> results;
  bool over = false;
  {
    // the results and whether that was all, together: a result handed over
    // between the two reads would otherwise be dropped with the analysis.
    // Over once the worker has returned, never only because a stop was
    // asked for: joining a worker still searching would hold the GUI thread
    std::lock_guard<std::mutex> g(a.mutex);
    results.swap(a.results);
    over = a.finished.load(std::memory_order_acquire);
  }
  if (!results.empty()) {
    // the list follows at the poll's rate, the analysed rows only (refreshSolutions)
    m_quietResults = true;
    m_doc->editResults([&](puzzle_c & p) {
      if (unsigned(a.problem) >= p.getNumberOfProblems())
        return;
      problem_c * pr = p.getProblem(unsigned(a.problem));
      auto lock = pr->lockSolutions();
      const btui::StoredAnalysis stored = btui::storeAnalysis(*pr, results, m_cannot[a.problem]);
      m_analysed.insert(m_analysed.end(), stored.assemblies.begin(), stored.assemblies.end());
      a.kept += stored.kept;
      m_analysedProblem = a.problem;
    });
    m_quietResults = false;
  }
  if (over && m_analysis) {
    const bool failed = a.failed;
    const int total = a.total, done = a.done.load();
    const bool stopped = a.stopped && done < total;
    const int kept = a.kept;
    const int problem = a.problem;
    if (a.worker.joinable())
      a.worker.join();
    m_analysis.reset();
    updateBusy();
    // the rows the polls have not shown yet; the poll stops with the analysis
    refreshRun();
    if (shown())
      refreshSolutions(true);
    else
      m_listStale = true;
    // a search that found none leaves a stored disassembly as it is: said, as
    // the analysis may lack what found it
    const QString keptText = kept == 0 ? QString()
      : kept == 1 ? tr("Kept the stored disassembly: this search found none (it may need turns)")
                  : tr("Kept %1 stored disassemblies: this search found none for them (they may need turns)").arg(kept);
    {
      const QString outcome = failed ? tr("failed") : stopped ? tr("stopped") : tr("finished");
      const QString time = runTime(m_analysisRun.clock.elapsed());
      logDetail(m_analysisRun.entry, tr("Outcome"), tr("%1: %2 of %3 analysed").arg(outcome).arg(done).arg(total));
      QList<LogLine> lines{ { tr("Problem"), QString::fromStdString(btui::problemId(problem)) }, { tr("Time"), time } };
      if (!keptText.isEmpty())
        lines << LogLine{ tr("Kept"), keptText };
      logEvent(btui::LogCategory::Solver, tr("Analysis %1 %2: %3 of %4 analysed in %5").arg(m_analysisRun.number).arg(outcome).arg(done).arg(total).arg(time),
               lines, failed ? btui::LogLevel::Error : btui::LogLevel::Info);
    }
    if (failed)
      emit messageRequested(tr("Solver"), tr("The disassembly could not be analysed."));
    else if (kept > 0 && total == 1)
      emit flashRequested(keptText);
    else if (stopped)
      emit flashRequested(kept > 0 ? tr("%1 of %2 assemblies analysed. %3").arg(done).arg(total).arg(keptText)
                                   : tr("%1 of %2 assemblies analysed").arg(done).arg(total));
    else if (kept > 0)
      emit flashRequested(tr("%1 assemblies analysed. %2").arg(total).arg(keptText));
    else
      emit flashRequested(total == 1 ? tr("1 assembly analysed") : tr("%1 assemblies analysed").arg(total));
  }
}
