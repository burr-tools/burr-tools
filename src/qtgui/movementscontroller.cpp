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
#include "movementscontroller.h"

#include "guarded.h"
#include "settingscontroller.h"
#include "theme.h"

#include "../lib/assembly.h"
#include "../lib/disassembly.h"
#include "../lib/rotationtables.h"
#include "../lib/solver_config.h"

#include <QEasingCurve>
#include <QStringList>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <new>
#include <thread>

namespace {

  constexpr qint64 kSliceMs = 8;     // Analyze all: at most this long a call, so the window keeps its frames
  constexpr qint64 kAllMs = 20000;   // Analyze all: past this long it stops,
  constexpr int kAllLeast = 20000;   // but not before it has this many rows
  constexpr qint64 kRowsMs = 150;    // Analyze all: the rows at most this often while it runs
  constexpr int kRateMs = 200;       // Rate: how often it says how far it is
  constexpr int kFinds = 256;        // moves between looks at Stop: a burr's state has thousands, ~0.02 ms each

  bool contains(const std::vector<unsigned> & v, unsigned x) {
    return std::find(v.begin(), v.end(), x) != v.end();
  }

  MovementsController::Kind kindOf(btui::MoveKind k) {
    switch (k) {
      case btui::MoveKind::Root:    return MovementsController::Root;
      case btui::MoveKind::Move:    return MovementsController::Move;
      case btui::MoveKind::Removal: return MovementsController::Removal;
      case btui::MoveKind::Loop:    return MovementsController::Loop;
      case btui::MoveKind::Part:    return MovementsController::Part;
    }
    return MovementsController::Move;
  }

  /* "+z 1", "−x 2 +y 1"; a removal's direction alone: "+z" */
  QString vectorText(const std::array<int, 3> & v, bool amount) {
    static const char * const axes[3] = { "x", "y", "z" };
    QStringList parts;
    for (int a = 0; a < 3; a++) {
      if (v[size_t(a)] == 0)
        continue;
      QString s = (v[size_t(a)] > 0 ? QStringLiteral("+") : QStringLiteral("−")) + QLatin1String(axes[a]);
      if (amount)
        s += QLatin1Char(' ') + QString::number(std::abs(v[size_t(a)]));
      parts << s;
    }
    return parts.join(QLatin1Char(' '));
  }

  const char * const kAxes[3] = { "x", "y", "z" };
}

/* A build of rotation tables on its worker: the result is handed over by a
 * queued call, so only the GUI thread reads it */
struct MovementsController::TablesBuild {
  rotationTablesJob_c job;
  std::vector<std::shared_ptr<const rotationGeometry::rotationTables_c>> tables;
  bool failed = false;
  std::string error;   // what failed
  std::jthread worker;
};

/* The worker a state's search runs on (MovementTree::searchStep), one
 * thread for the controller's life: the step loop posts a job, the worker
 * runs the search to its end or a Stop and hands back by a queued call, or
 * to the loop itself while that waits (doneWithin).
 * Meanwhile the GUI thread uses the tree only as searchStep allows. */
struct MovementsController::Searcher {
  std::mutex mutex;
  std::condition_variable cv;
  btui::MovementTree * tree = nullptr;   // the job's tree; under mutex
  bool job = false;                      // under mutex
  bool quit = false;                     // under mutex
  bool done = false;                     // the search ended; under mutex
  bool call = false;                     // hands back by a call: nobody waits in doneWithin; under mutex
  std::exception_ptr error;              // what it threw; under mutex
  std::atomic<bool> cancel{ false };
  MovementsController * const owner;
  std::jthread worker;

  explicit Searcher(MovementsController * o) : owner(o) {
    worker = std::jthread([this] {
      for (;;) {
        btui::MovementTree * t = nullptr;
        {
          std::unique_lock<std::mutex> lock(mutex);
          cv.wait(lock, [this] { return job || quit; });
          if (!job)
            return;
          t = tree;
        }
        bool finished = false;
        std::exception_ptr e;
        try {
          while (!cancel.load(std::memory_order_relaxed) && !(finished = t->searchStep(kFinds))) {}
        } catch (...) {
          e = std::current_exception();
        }
        {
          std::lock_guard<std::mutex> lock(mutex);
          job = false;
          done = finished;
          error = e;
          // the owner joins this thread before it goes: it is alive here
          if (std::exchange(call, false))
            handBack();
        }
        cv.notify_all();
      }
    });
  }

  ~Searcher(void) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      quit = true;
    }
    cancel = true;
    cv.notify_all();
  }

  void handBack(void) {
    QMetaObject::invokeMethod(owner, [o = owner] { o->stepDone(); }, Qt::QueuedConnection);
  }

  /* `calls`: the job hands back by a queued call; else the poster asks
   * doneWithin for it */
  void post(btui::MovementTree * t, bool calls) {
    cancel = false;
    {
      std::lock_guard<std::mutex> lock(mutex);
      tree = t;
      job = true;
      call = calls;
      done = false;
      error = nullptr;
    }
    cv.notify_all();
  }

  void wait(void) {
    std::unique_lock<std::mutex> lock(mutex);
    cv.wait(lock, [this] { return !job; });
  }

  /* whether the job posted without a call is over within `ms`; if not, or
   * with no time left, it hands back by a queued call after all */
  bool doneWithin(qint64 ms) {
    std::unique_lock<std::mutex> lock(mutex);
    if (ms > 0 && cv.wait_for(lock, std::chrono::milliseconds(ms), [this] { return !job; }))
      return true;
    if (job)
      call = true;
    else
      handBack();
    return false;
  }
};

/* A rating on its worker; the result is handed over by a queued call
 * (rateDone), after which the worker touches nothing here */
struct MovementsController::Rater {
  btui::MoveDifficulty difficulty;
  std::optional<solutionDifficulty_t> result;
  std::exception_ptr error;
  std::jthread worker;

  explicit Rater(std::unique_ptr<btui::MovementTree> tree) : difficulty(std::move(tree)) {}
};

MovementsController::MovementsController(SettingsController * settings, QObject * parent) :
  QObject(parent), m_settings(settings),
  m_rows(new LazyRowsModel({ "key", "level", "column", "kind", "marker", "expanded", "onPath", "moveText",
                         "chipTexts", "chipColors", "tag", "name", "lines", "loops", "turn" },
                           [this](int row) { return rowAt(row); }, this))
{
  m_ease.setStartValue(0.0);
  m_ease.setEndValue(1.0);
  m_ease.setEasingCurve(QEasingCurve::InOutQuad);
  connect(&m_ease, &QVariantAnimation::valueChanged, this, [this](const QVariant & v) {
    const float t = v.toFloat();
    // a turn along its path, anything else in a straight line
    if (m_tree && m_tree->valid(m_easeTurn))
      m_tree->moveAt(m_easeTurn, m_easeBack ? 1 - t : t, m_shown);
    else
      btui::MovePositions::blend(m_from, m_to, t, m_shown);
    emit sceneChanged();
  });
  connect(&m_ease, &QVariantAnimation::finished, this, [this] {
    // backwards, the turn ends in its own frame: the parent's state is m_to
    m_shown = m_to;
    m_easeTurn = -1;
    emit sceneChanged();
  });
  m_searcher = std::make_unique<Searcher>(this);
  m_rateTimer.setInterval(kRateMs);
  connect(&m_rateTimer, &QTimer::timeout, this, &MovementsController::rateTick);
}

MovementsController::~MovementsController() {
  // a planner run under way is cut short: the worker's join does not wait for it
  if (m_stepping)
    m_searcher->cancel = true;
  if (m_rater)
    m_rater->difficulty.halt(btui::MoveDifficulty::Halt::Drop);
  if (busy() && m_context)
    m_context->stop();
  m_rater.reset();
}

void MovementsController::open(const problem_c & problem, const assembly_c & assembly, const separation_c * solution,
                               const solverSettings_t & settings, std::shared_ptr<rotationContext_c> rotation,
                               unsigned reach, int number, const std::vector<btui::PieceChip> & chips,
                               const std::vector<QColor> & colours, const solutionDifficulty_t * rating) {
  waitForSearch();
  m_ease.stop();
  m_easeTurn = -1;
  m_context = rotation;
  /* Rate's tree is made when asked for: from copies, as the solution may be
   * stored anew meanwhile; the problem outlives the tree shown */
  m_freshTree = [&problem, a = std::make_shared<const assembly_c>(&assembly),
                 s = solution ? std::make_shared<const separation_c>(solution) : nullptr, settings, reach, rotation] {
    return std::make_unique<btui::MovementTree>(problem, *a, s.get(), settings, reach, rotation);
  };
  m_rating.reset();
  m_tree = std::make_unique<btui::MovementTree>(problem, assembly, solution, settings, reach, std::move(rotation));
  // one made while the pieces turned, or did not, says nothing of this tree
  if (rating && rating->turns == m_tree->turns())
    m_rating = *rating;
  m_preparing = false;
  m_number = number;
  m_pieceCount = 0;
  for (unsigned i = 0; i < assembly.placementCount(); i++)
    if (assembly.isPlaced(i))
      m_pieceCount++;
  m_pieceNames.assign(assembly.placementCount(), QString());
  for (size_t i = 0; i < chips.size(); i++)
    if (chips[i].piece >= 0 && size_t(chips[i].piece) < m_pieceNames.size())
      m_pieceNames[size_t(chips[i].piece)] = QString::fromStdString(chips[i].id);
  takeColours(chips, colours);
  m_selected = btui::MovementTree::root;
  m_hovered = -1;
  m_note.clear();
  m_leads = true;
  m_tree->positions(m_selected, m_to);
  m_shown = m_to;
  m_from = m_to;
  refreshRows();
  emit changed();
  emit selectionChanged();
  emit hoverChanged();
  emit sceneChanged();
}

void MovementsController::takeColours(const std::vector<btui::PieceChip> & chips, const std::vector<QColor> & colours) {
  m_pieceColours.assign(m_pieceNames.size(), QColor());
  for (size_t i = 0; i < chips.size() && i < colours.size(); i++)
    if (chips[i].piece >= 0 && size_t(chips[i].piece) < m_pieceColours.size())
      m_pieceColours[size_t(chips[i].piece)] = colours[i];
}

void MovementsController::setPieceColours(const std::vector<btui::PieceChip> & chips, const std::vector<QColor> & colours) {
  if (!m_tree)
    return;
  takeColours(chips, colours);
  refreshRows();
}

void MovementsController::close(void) {
  // a build under way goes on: its tables are held for the next open
  const bool waited = std::exchange(m_preparing, false);
  if (!m_tree && !waited)
    return;
  waitForSearch();
  m_ease.stop();
  m_easeTurn = -1;
  m_tree.reset();
  m_freshTree = nullptr;
  m_rating.reset();
  m_context.reset();
  m_rowData = {};
  m_rows->setKeys({});
  m_lanes = 0;
  placeView();
  m_crowded = false;
  m_hovered = -1;
  m_note.clear();
  emit changed();
  emit selectionChanged();
  emit hoverChanged();
  emit sceneChanged();
}

QString MovementsController::title(void) const {
  return m_tree || m_preparing ? tr("Assembly #%1").arg(m_number) : QString();
}

// --- the rotation tables ---------------------------------------------------------------------

bool MovementsController::prepareTables(const rotationTablesJob_c & job, int number) {
  if (!job.needed() || (!m_tables.empty() && m_tablesJob == job))
    return true;
  // failed before: the same build would fail again
  if (!m_tablesError.isEmpty() && m_tablesJob == job && !m_build) {
    m_preparing = false;
    m_number = number;
    if (m_note != tablesErrorText()) {
      setNote(tablesErrorText(), true);
      emit changed();
    }
    return false;
  }
  if (!m_preparing || m_number != number) {
    m_preparing = true;
    m_number = number;
    //: the Movements explorer builds the rotation tables before its tree with turns
    setNote(tr("Preparing the turns…"), true);
    emit changed();
  }
  if (!m_build)
    startTables(job);
  else if (!(m_build->job == job))
    m_nextJob = job;    // after the one under way: a worker cannot be cut short
  return false;
}

void MovementsController::startTables(const rotationTablesJob_c & job) {
  m_nextJob.reset();
  m_build = std::make_unique<TablesBuild>();
  m_build->job = job;
  TablesBuild * b = m_build.get();
  m_build->worker = std::jthread([this, b] {
    try {
      b->tables = b->job.run();
    } catch (const std::bad_alloc &) {
      b->failed = true;
      b->error = "out of memory";
    } catch (const std::exception & e) {
      b->failed = true;
      b->error = e.what();
    } catch (...) {
      b->failed = true;
    }
    // the controller joins this thread before it goes: `this` is alive here
    QMetaObject::invokeMethod(this, [this] { tablesBuilt(); }, Qt::QueuedConnection);
  });
}

void MovementsController::tablesBuilt(void) {
  if (!m_build)
    return;
  m_build->worker.join();
  const std::unique_ptr<TablesBuild> b = std::move(m_build);
  if (m_nextJob && !(*m_nextJob == b->job)) {
    startTables(*m_nextJob);
    return;
  }
  m_nextJob.reset();
  m_tablesJob = b->job;
  m_tables = b->failed ? decltype(m_tables){} : std::move(b->tables);
  m_tablesError = !b->failed ? QString() : b->error.empty() ? tr("an internal error") : QString::fromLocal8Bit(b->error.c_str());
  if (!m_preparing)
    return;
  // failed: said, not tried again (prepareTables)
  if (b->failed) {
    m_preparing = false;
    setNote(tablesErrorText(), true);
    emit changed();
    return;
  }
  emit tablesReady();
}

QString MovementsController::tablesErrorText(void) const {
  //: the Movements explorer could not build the rotation tables its tree with turns needs
  return tr("The turns could not be prepared: %1").arg(m_tablesError);
}

int MovementsController::selectedRow(void) const {
  return m_rowData.rowOf(m_selected);
}

// --- words ----------------------------------------------------------------------------------

QString MovementsController::moveText(const btui::MoveNode & n) const {
  switch (n.kind) {
    case btui::MoveKind::Root:
      return tr("Assembly #%1").arg(m_number);
    case btui::MoveKind::Part:
      return tr("Part");
    case btui::MoveKind::Removal:
      return n.shift.empty() ? QString() : vectorText(n.shift[0], false);
    case btui::MoveKind::Move:
    case btui::MoveKind::Loop:
      if (n.turn)
        /*: a quarter turn about an axis, counterclockwise or clockwise seen
         *  from +x; a row draws the arrow as an icon (turnOf), the bundled
         *  fonts have no ↺ ↻ */
        return (n.turn->turnSense() == 0 ? tr("%1 ccw") : tr("%1 cw")).arg(QLatin1String(kAxes[n.turn->axis]));
      if (n.shift.empty())
        return QString();
      for (const auto & s : n.shift)
        if (s != n.shift[0])
          //: a move whose pieces go different ways (coordinated motion)
          return tr("several ways");
      return vectorText(n.shift[0], true);
  }
  return QString();
}

QString MovementsController::spokenMove(const btui::MoveNode & n) const {
  if (!n.turn || (n.kind != btui::MoveKind::Move && n.kind != btui::MoveKind::Loop))
    return moveText(n);
  const QString axis = QLatin1String(kAxes[n.turn->axis]);
  //: a quarter turn, as a screen reader says it: "a quarter turn about x, counterclockwise seen from +x"
  return n.turn->turnSense() == 0 ? tr("a quarter turn about %1, counterclockwise seen from +%1").arg(axis)
                                  : tr("a quarter turn about %1, clockwise seen from +%1").arg(axis);
}

QString MovementsController::piecesText(const std::vector<unsigned> & pieces) const {
  QStringList names;
  for (unsigned p : pieces)
    names << (p < m_pieceNames.size() ? m_pieceNames[p] : QString());
  return names.join(tr(", "));
}

/* A row's step: on the solution path the player's move number, which
 * counts through one part after the other; off it the moves from the
 * assembly (review of #246) */
int MovementsController::stepNumber(const btui::MoveNode & n) const {
  return n.onPath && n.step >= 0 ? n.step : n.depth;
}

/* where a loop goes: its number alone is ambiguous when many rows are at
 * that step, so the move that made the state too */
QString MovementsController::loopTargetText(const btui::MoveNode & n) const {
  if (!m_tree->valid(n.loopTarget) || n.loopTarget == btui::MovementTree::root)
    return tr("back to the assembly");
  const btui::MoveNode & to = m_tree->node(n.loopTarget);
  //: a loop's tag: back to step 3 (+y 1 S5, S6)
  return tr("back to step %1 (%2 %3)").arg(stepNumber(to)).arg(moveText(to), piecesText(to.pieces));
}

QString MovementsController::nameOf(int id) const {
  const btui::MoveNode & n = m_tree->node(id);
  const QString pieces = piecesText(n.pieces);
  const int step = stepNumber(n);
  QString s;
  switch (n.kind) {
    case btui::MoveKind::Root:
      return m_pieceCount == 1 ? tr("Assembly #%1, 1 piece in place").arg(m_number)
                               : tr("Assembly #%1, %2 pieces in place").arg(m_number).arg(m_pieceCount);
    case btui::MoveKind::Part:
      return tr("Part: %1").arg(pieces);
    case btui::MoveKind::Move:
      s = tr("Step %1: %2, %3").arg(step).arg(spokenMove(n), pieces);
      break;
    case btui::MoveKind::Removal:
      s = n.done ? tr("Step %1: %2, %3 removed, all apart").arg(step).arg(moveText(n), pieces)
                 : tr("Step %1: %2, %3 removed").arg(step).arg(moveText(n), pieces);
      break;
    case btui::MoveKind::Loop:
      //: Step 4: +x 1, S2, back to step 3 (+y 1 S5, S6)
      return tr("Step %1: %2, %3, %4").arg(step).arg(spokenMove(n), pieces, loopTargetText(n));
  }
  return n.onPath ? tr("%1, on the solution path").arg(s) : s;
}

QString MovementsController::selectedLabel(void) const {
  if (!m_tree || !m_tree->valid(m_selected))
    return QString();
  const btui::MoveNode & n = m_tree->node(m_selected);
  switch (n.kind) {
    case btui::MoveKind::Root: return tr("Assembly #%1").arg(m_number);
    case btui::MoveKind::Part: return tr("Part");
    case btui::MoveKind::Move:
    case btui::MoveKind::Removal:
    case btui::MoveKind::Loop: return tr("Step %1").arg(stepNumber(n));
  }
  return QString();
}

QString MovementsController::selectedSentence(void) const {
  if (!m_tree || !m_tree->valid(m_selected))
    return QString();
  const btui::MoveNode & n = m_tree->node(m_selected);
  const QString pieces = piecesText(n.pieces);
  // one piece moves and comes out; several move and come out
  const bool one = n.pieces.size() == 1;
  switch (n.kind) {
    case btui::MoveKind::Root:
      return m_pieceCount == 1 ? tr("The assembly as the solver found it, 1 piece in place.")
                               : tr("The assembly as the solver found it, %1 pieces in place.").arg(m_pieceCount);
    case btui::MoveKind::Part:
      return tr("%1 still hold together; this part comes apart on its own.").arg(pieces);
    case btui::MoveKind::Move:
      if (n.turn)
        //: S3, S5 make a quarter turn about x, ... -- "%2" is spokenMove's
        return (one ? tr("%1 makes %2.") : tr("%1 make %2.")).arg(pieces, spokenMove(n));
      return (one ? tr("%1 moves %2.") : tr("%1 move %2.")).arg(pieces, moveText(n));
    case btui::MoveKind::Removal:
      if (n.done)
        return (one ? tr("%1 comes out %2; every piece is apart.") : tr("%1 come out %2; every piece is apart."))
            .arg(pieces, moveText(n));
      if (n.part < 0)
        return (one ? tr("%1 comes out %2; each part comes apart on its own.")
                    : tr("%1 come out %2; each part comes apart on its own.")).arg(pieces, moveText(n));
      return (one ? tr("%1 comes out %2.") : tr("%1 come out %2.")).arg(pieces, moveText(n));
    case btui::MoveKind::Loop:
      if (n.turn)
        return (one ? tr("%1 makes %2, back to a state already in the tree, where its arrow points. Enter goes there.")
                    : tr("%1 make %2, back to a state already in the tree, where its arrow points. Enter goes there."))
            .arg(pieces, spokenMove(n));
      return (one ? tr("%1 moves %2, back to a state already in the tree, where its arrow points. Enter goes there.")
                  : tr("%1 move %2, back to a state already in the tree, where its arrow points. Enter goes there."))
          .arg(pieces, moveText(n));
  }
  return QString();
}

QString MovementsController::foundText(int moves, int loops) const {
  if (moves == 0 && loops == 0)
    return tr("No new moves from here");
  /* the plural spelled out: no translation is loaded, and %n's English
   * forms come from one (review of #246) */
  const QString m = moves == 1 ? tr("1 move") : tr("%1 moves").arg(moves);
  if (loops == 0)
    //: Found 3 moves
    return tr("Found %1").arg(m);
  //: Found 3 moves and 1 loop
  return tr("Found %1 and %2").arg(m, loopsText(loops));
}

QString MovementsController::loopsText(int loops) const {
  return loops == 1 ? tr("1 loop") : tr("%1 loops").arg(loops);
}

QString MovementsController::countsText(void) const {
  if (!m_tree)
    return QString();
  const int loops = m_tree->loops();
  const int states = m_tree->size() - loops;
  //: the tree's size: 24 states · 6 loops
  return tr("%1 · %2").arg(states == 1 ? tr("1 state") : tr("%1 states").arg(states), loopsText(loops));
}

// --- rows -----------------------------------------------------------------------------------

void MovementsController::refreshRows(void) {
  const int lit = highlighted();
  m_rowData = m_tree->rows();
  m_shownChanges = m_tree->shownChanges();
  /* a row that went (folded up, pruned) is hovered no more: the pointer
   * left it without saying so, and the scene would stay in wireframe */
  if (m_hovered >= 0 && m_rowData.rowOf(m_hovered) < 0)
    m_hovered = -1;
  if (highlighted() != lit)
    emit sceneChanged();
  std::vector<int> keys;
  keys.reserve(m_rowData.size());
  for (const btui::MoveRow & r : m_rowData)
    keys.push_back(r.id);
  m_rows->setKeys(std::move(keys), m_selected);
  placeView();
  m_crowded = m_rowData.crowded();
  m_lanes = m_rowData.lanes() + (m_crowded ? 1 : 0);
  // the lit arrow's rows moved
  emit hoverChanged();
}

QVariantList MovementsController::rowAt(int row) const {
  if (!m_tree || row < 0 || size_t(row) >= m_rowData.size())
    return {};
  const btui::MoveRow & r = m_rowData[size_t(row)];
  const btui::MoveNode & n = m_tree->node(r.id);
  const Marker marker = r.hasChildren ? Toggle : m_tree->isState(r.id) && !n.analyzed ? Analyze : Leaf;
  QStringList texts;
  QList<QColor> colours;
  if (n.kind != btui::MoveKind::Root)
    for (unsigned p : n.pieces) {
      texts << (p < m_pieceNames.size() ? m_pieceNames[p] : QString());
      colours << (p < m_pieceColours.size() ? m_pieceColours[p] : QColor());
    }
  QString tag;
  switch (n.kind) {
    case btui::MoveKind::Root:    tag = m_pieceCount == 1 ? tr("1 piece") : tr("%1 pieces").arg(m_pieceCount); break;
    case btui::MoveKind::Removal: tag = n.pieces.size() > 1 ? tr("removed together") : tr("removed"); break;
    // where it goes, also when there are more loops than lanes for arrows
    case btui::MoveKind::Loop:    tag = loopTargetText(n); break;
    case btui::MoveKind::Move:    if (n.turn) tag = tr("turn"); break;
    case btui::MoveKind::Part:    break;
  }
  QList<int> lines, loops;
  for (const btui::MoveLine & l : m_rowData.lines(size_t(row)))
    lines << l.column << l.top << l.bottom << l.elbowTo << int(l.elbowOnPath);
  for (const btui::MoveLoopLine & l : m_rowData.loops(size_t(row)))
    loops << l.lane << l.loop << int(l.up) << int(l.down) << l.arm;
  // a turn: its arrow an icon, then its axis
  const bool turns = n.turn && (n.kind == btui::MoveKind::Move || n.kind == btui::MoveKind::Loop);
  const int turn = !turns ? NoTurn : n.turn->turnSense() == 0 ? Counterclockwise : Clockwise;
  return { r.id, r.level, r.column, int(kindOf(n.kind)), int(marker), r.expanded, r.onPath,
           turns ? QString(QLatin1String(kAxes[n.turn->axis])) : moveText(n),
           texts, QVariant::fromValue(colours), tag, nameOf(r.id), QVariant::fromValue(lines),
           QVariant::fromValue(loops), turn };
}

void MovementsController::setView(double top, double rows, bool scrolled) {
  m_viewTop = top;
  if (scrolled)
    m_viewHolds = false;
  if (rows != m_viewRows) {
    m_viewRows = rows;
    emit viewRowsChanged();
  }
  placeView();
}

void MovementsController::placeView(void) {
  double column = btui::viewColumn(m_rowData.list(), m_viewTop, m_viewRows);
  // the row just picked, a shallow one beside deep ones, say: it is what to show
  if (m_viewHolds)
    if (const int row = selectedRow(); row >= 0 && row >= m_viewTop - 1 && row <= m_viewTop + m_viewRows
        && std::abs(m_rowData[size_t(row)].column - column) > m_viewRows / 2)
      column = m_rowData[size_t(row)].column;
  if (column == m_viewColumn)
    return;
  m_viewColumn = column;
  emit viewColumnChanged();
}

void MovementsController::setNote(const QString & text, bool announce) {
  m_note = text;
  if (announce && !text.isEmpty())
    emit announceRequested(text);
}

// --- selection, hover and the scene -------------------------------------------------------------

void MovementsController::selectNow(int id, bool animate) {
  if (!m_tree || !m_tree->valid(id))
    return;
  const int lit = highlighted();
  /* from a state at rest to the next one by a turn, or back: along the
   * turn's path (mid-ease, or further, a straight line) */
  const int prev = m_selected;
  const bool atRest = m_ease.state() != QAbstractAnimation::Running;
  m_easeTurn = -1;
  if (animate && atRest && m_tree->valid(prev)) {
    if (m_tree->node(id).parent == prev && m_tree->node(id).turn) {
      m_easeTurn = id;
      m_easeBack = false;
    } else if (m_tree->node(prev).parent == id && m_tree->node(prev).turn) {
      m_easeTurn = prev;
      m_easeBack = true;
    }
  }
  m_selected = id;
  m_viewHolds = true;
  // its row shows
  bool hidden = false;
  for (int p = m_tree->node(id).parent; p >= 0; p = m_tree->node(p).parent)
    hidden = hidden || !m_tree->node(p).expanded;
  if (hidden) {
    m_tree->reveal(id);
    refreshRows();
  }
  m_tree->positions(id, m_to);
  const int ms = animate && Theme::instance() ? 2 * Theme::instance()->durCollapse() : 0;
  const int turn = std::exchange(m_easeTurn, -1);
  m_ease.stop();
  m_easeTurn = turn;
  if (ms > 0) {
    m_from = m_shown;
    m_ease.setDuration(ms);
    m_ease.start();
  } else {
    m_easeTurn = -1;
    m_shown = m_to;
    emit sceneChanged();
  }
  if (highlighted() != lit)
    emit sceneChanged();
  emit selectionChanged();
  placeView();
  emit hoverChanged();
}

void MovementsController::select(int id) {
  guarded([&] {
    if (!m_tree || !m_tree->valid(id))
      return;
    // the scene comes back from the player: no easing from where the tree last was
    const bool lead = std::exchange(m_leads, true);
    m_note.clear();
    selectNow(id, lead);
    emit userSelected();
    emit changed();
  });
}

void MovementsController::playerAt(int step) {
  guarded([&] {
    if (!m_tree)
      return;
    const int before = m_tree->size();
    const int id = m_tree->nodeForStep(step);
    if (id < 0)
      return;
    m_leads = false;
    if (m_tree->size() != before) {
      m_tree->reveal(id);
      refreshRows();
    }
    if (id != m_selected) {
      m_note.clear();
      selectNow(id, false);
    }
    emit changed();
  });
}

int MovementsController::highlighted(void) const {
  if (!m_tree || m_hovered == m_selected || !m_tree->valid(m_hovered) || !m_tree->valid(m_selected))
    return -1;
  const btui::MoveNode & n = m_tree->node(m_hovered);
  if (n.kind == btui::MoveKind::Root || n.kind == btui::MoveKind::Part)
    return -1;
  // only a move below the selected state
  for (int p = n.parent; p >= 0; p = m_tree->node(p).parent)
    if (p == m_selected)
      return m_hovered;
  return -1;
}

void MovementsController::setHovered(int id) {
  if (id == m_hovered)
    return;
  const int lit = highlighted();
  m_hovered = id;
  emit hoverChanged();
  if (highlighted() != lit)
    emit sceneChanged();
}

QList<int> MovementsController::litArrow(void) const {
  const int loop = litLoop();
  if (!m_crowded || loop < 0)
    return {};
  const int target = m_tree->node(loop).loopTarget;
  const int from = m_rowData.rowOf(loop);
  const int to = m_tree->valid(target) ? m_rowData.rowOf(target) : -1;
  if (from < 0 || to < 0)
    return {};
  // drawn in its lane already
  for (const btui::MoveLoopLine & l : m_rowData.loops(size_t(from)))
    if (l.loop == loop)
      return {};
  return { from, to };
}

int MovementsController::litLoop(void) const {
  if (!m_tree)
    return -1;
  for (int id : { m_hovered, m_selected })
    if (m_tree->valid(id) && m_tree->node(id).kind == btui::MoveKind::Loop)
      return id;
  return -1;
}

void MovementsController::highlight(std::vector<btui::PieceState> & states) const {
  const int h = highlighted();
  if (h < 0)
    return;
  const btui::MoveNode & n = m_tree->node(h);
  for (unsigned p : m_tree->partPieces(h)) {
    if (p >= states.size())
      states.resize(p + 1, btui::PieceState::Solid);
    // a piece the user hid stays hidden
    if (states[p] == btui::PieceState::Hidden)
      continue;
    states[p] = contains(n.pieces, p) ? btui::PieceState::Solid : btui::PieceState::Wireframe;
  }
}

// --- actions ------------------------------------------------------------------------------------

bool MovementsController::canAnalyze(void) const {
  return m_tree && !busy() && m_tree->isState(m_selected);
}

bool MovementsController::canAnalyzeAll(void) const {
  if (!m_tree)
    return false;
  if (busy())
    return true;   // it is Stop then
  if (!m_tree->valid(m_selected))
    return false;
  const btui::MoveNode & n = m_tree->node(m_selected);
  return n.kind != btui::MoveKind::Loop && !n.done;
}

bool MovementsController::canPrune(void) const {
  return m_tree && !busy() && m_tree->valid(m_selected) && m_selected != btui::MovementTree::root;
}

void MovementsController::toggle(int id) {
  guarded([&] {
    if (!m_tree || !m_tree->valid(id))
      return;
    const bool open = !m_tree->expanded(id);
    if (open && m_tree->node(id).children.empty()) {
      analyzeNode(id);
      return;
    }
    m_tree->setExpanded(id, open);
    // the selection inside what folds up moves to the row folding it
    bool inside = false;
    if (!open)
      for (int p = m_tree->node(m_selected).parent; p >= 0 && !inside; p = m_tree->node(p).parent)
        inside = p == id;
    refreshRows();
    if (inside)
      select(id);
    emit changed();
  });
}

void MovementsController::analyzeNode(int id) {
  guarded([&] {
    if (!m_tree || busy() || !m_tree->isState(id))
      return;
    // its moves are searched on the worker; stepDone adds them
    m_had = m_tree->node(id).children;
    m_one = id;
    m_tree->beginAnalyze(id);
    runStep();
    setNote(tr("Analyzing…"), false);
    emit changed();
  });
}

void MovementsController::analyze(void) {
  if (canAnalyze())
    analyzeNode(m_selected);
}

void MovementsController::analyzeAll(void) {
  guarded([&] {
    if (!m_tree)
      return;
    if (busy()) {
      stopSearch();
      return;
    }
    if (canAnalyzeAll())
      startSearchAll(m_selected);
  });
}

void MovementsController::startSearchAll(int from) {
  m_tree->startAll(from);
  m_allClock.start();
  m_tree->setExpanded(from, true);
  m_rowsClock.start();
  m_rowsCost = 0;
  m_one = -1;
  if (m_tree->beginNext()) {
    runStep();
    setNote(tr("Analyzing…"), true);
  } else
    searchEnded();
  emit changed();
}

void MovementsController::runStep(void) {
  const bool was = std::exchange(m_stepping, true);
  m_searcher->post(m_tree.get(), !m_inSlice);
  if (!was)
    emit busyChanged();
}

void MovementsController::stopSearch(void) {
  if (!busy() || m_stopping)
    return;
  // the worker gives up at its next look, a planner run at once
  m_stopping = true;
  if (m_rater)
    m_rater->difficulty.halt(btui::MoveDifficulty::Halt::Drop);
  else
    m_searcher->cancel = true;
  if (m_context)
    m_context->stop();
  setNote(tr("Stopping…"), true);
  emit changed();
}

void MovementsController::waitForSearch(void) {
  dropRating();
  if (!m_stepping)
    return;
  m_searcher->cancel = true;
  if (m_context)
    m_context->stop();
  m_searcher->wait();
  // the queued stepDone finds nothing to do
  m_stepping = m_stopping = m_thenDeepest = false;
  if (m_tree)
    m_tree->dropSearch();
  if (m_context)
    m_context->resume();
  emit busyChanged();
}

void MovementsController::stepDone(void) {
  /* most states take microseconds, a trip through the event queue up to a
   * frame: Analyze all takes as many as fit in a slice, and a long one
   * hands back by its call */
  QElapsedTimer slice;
  slice.start();
  do {
    m_inSlice = true;
    const bool more = takeStep();
    m_inSlice = false;
    if (!more)
      return;
  } while (m_searcher->doneWithin(kSliceMs - slice.elapsed()));
}

bool MovementsController::takeStep(void) {
  if (!m_stepping)
    return false;
  bool done = false;
  std::exception_ptr error;
  {
    std::lock_guard<std::mutex> lock(m_searcher->mutex);
    if (m_searcher->job)
      return false;     // a later job's: it hands back on its own
    done = m_searcher->done;
    error = m_searcher->error;
  }
  const bool ok = guarded([&]() -> bool {
    if (error)
      std::rethrow_exception(error);
    if (m_stopping || !done) {
      // stopped: the state's search is dropped, and the context's planner runs again
      m_tree->dropSearch();
      m_tree->stopAll();
      if (m_context)
        m_context->resume();
      const bool all = m_one < 0;
      m_one = -1;
      m_thenDeepest = false;
      m_stepping = m_stopping = false;
      emit busyChanged();
      refreshRows();
      setNote(all ? tr("Analyze all stopped: %1").arg(countsText()) : tr("Analyze stopped"), true);
      emit changed();
      return true;
    }
    m_tree->endSearch();
    if (m_one >= 0) {
      // Analyze: the state opens on its moves
      const int id = std::exchange(m_one, -1);
      m_tree->setExpanded(id, true);
      // what is new: the children are sorted, not appended
      int moves = 0, loops = 0;
      for (int c : m_tree->node(id).children)
        if (std::find(m_had.begin(), m_had.end(), c) == m_had.end())
          (m_tree->node(c).kind == btui::MoveKind::Loop ? loops : moves)++;
      m_had.clear();
      m_stepping = false;
      emit busyChanged();
      refreshRows();
      setNote(foundText(moves, loops), true);
      emit changed();
      return true;
    }
    // Analyze all: on to the next state; a slow puzzle's ends by the clock
    if (m_allClock.elapsed() >= kAllMs)
      m_tree->lowerBudget(kAllLeast);
    if (m_tree->beginNext()) {
      runStep();
      if (m_rowsClock.elapsed() >= std::max<qint64>(kRowsMs, 4 * m_rowsCost)) {
        /* the rows only when one shown changed; the counts every time. The
         * whole tree opens as it grows: half a million rows take ~0.2 s to
         * put in order, so they come less often the more there are, the
         * window keeping most of its frames */
        if (m_tree->shownChanges() != m_shownChanges) {
          QElapsedTimer cost;
          cost.start();
          refreshRows();
          m_rowsCost = cost.elapsed();
        }
        m_rowsClock.restart();
        emit changed();
      }
      return true;
    }
    searchEnded();
    emit changed();
    return true;
  });
  if (!ok && m_stepping) {
    // an internal error was reported: the search ends there
    if (m_tree) {
      m_tree->dropSearch();
      m_tree->stopAll();
    }
    if (m_context)
      m_context->resume();
    m_one = -1;
    m_thenDeepest = false;
    m_stepping = m_stopping = false;
    emit busyChanged();
    emit changed();
  }
  return m_stepping;
}

void MovementsController::searchEnded(void) {
  /* Deepest: the stored disassembly's way to its end, with the moves beside
   * it -- Analyze all stops long before a burr's */
  if (m_thenDeepest && m_tree->startPath() && m_tree->beginNext()) {
    runStep();
    setNote(tr("Analyzing…"), false);
    return;
  }
  // Analyze all is over: nothing left, or as far as it goes
  const bool was = std::exchange(m_stepping, false);
  if (std::exchange(m_thenDeepest, false)) {
    if (was)
      emit busyChanged();
    showDeepest();
    return;
  }
  refreshRows();
  setNote(m_tree->budgetReached()
            ? (m_tree->size() < btui::MovementTree::defaultBudget
                 //: %1: "24 states · 6 loops"; %2: a number of seconds
                 ? tr("Analyze all stopped at %1 after %2 seconds").arg(countsText()).arg(m_allClock.elapsed() / 1000)
                 : tr("Analyze all stopped at %1, the most it explores").arg(countsText()))
            : m_tree->stoppedAtRemovals()
                 //: %1: "24 states · 6 loops"; a removal: a piece or a group comes off
                 ? tr("Complete up to the first removal of each group: %1. Analyze all again goes on past it.").arg(countsText())
                 : tr("Analyze all finished: %1. Loops point back instead of expanding.").arg(countsText()), true);
  if (was)
    emit busyChanged();
}

void MovementsController::prune(void) {
  guarded([&] {
    if (!canPrune())
      return;
    const int removed = m_tree->prune(m_selected);
    refreshRows();
    setNote(removed == 1   ? tr("Pruned 1 branch; above this step only the path from the assembly is left")
            : removed > 1 ? tr("Pruned %1 branches; above this step only the path from the assembly is left").arg(removed)
                          : tr("Nothing to prune on the way up"), true);
    emit changed();
    emit selectionChanged();
  });
}

void MovementsController::deepest(void) {
  guarded([&] {
    if (!canDeepest())
      return;
    m_thenDeepest = true;
    if (!m_tree->followSolution() && !m_tree->explored()) {
      // no way known and no move looked for yet: everything first, as Analyze all does
      startSearchAll(btui::MovementTree::root);
      return;
    }
    m_rowsClock.start();
    m_rowsCost = 0;
    m_one = -1;
    searchEnded();
    emit changed();
  });
}

void MovementsController::showDeepest(void) {
  // before pruneToDeepest: what it cuts is to be analyzed again
  const bool complete = m_tree->complete();
  int removed = 0;
  const btui::MovementTree::Deepest d = m_tree->pruneToDeepest(&removed);
  // the stored disassembly's is the deepest, whatever else was explored
  const btui::MoveNode & end = m_tree->node(d.end);
  const bool partly = !complete && !(end.onPath && end.step == m_tree->solutionMoves());
  refreshRows();
  const QString moves = d.moves == 1 ? tr("1 move") : tr("%1 moves").arg(d.moves);
  const QString found = d.moves == 0 ? tr("No move from the assembly was found")
                        //: %1: "12 moves"
                        : d.apart ? tr("Deepest path: %1, to every piece apart").arg(moves)
                        : partly  ? tr("Deepest path of what was explored: %1").arg(moves)
                                  : tr("Deepest path: %1").arg(moves);
  setNote(removed == 0   ? found
          //: %1: "Deepest path: 12 moves"
          : removed == 1 ? tr("%1. Pruned 1 state below the other moves").arg(found)
                         : tr("%1. Pruned %2 states below the other moves").arg(found).arg(removed), true);
  // its end, the scene there: picked, as a click on its row
  const bool lead = std::exchange(m_leads, true);
  selectNow(d.end, lead);
  emit userSelected();
}

// --- Rate ---------------------------------------------------------------------------------------

void MovementsController::rate(void) {
  guarded([&] {
    if (!canRate())
      return;
    auto r = std::make_unique<Rater>(m_freshTree());
    r->worker = std::jthread([this, w = r.get(), serial = ++m_rateSerial] {
      try {
        w->result = w->difficulty.run();
      } catch (...) {
        w->error = std::current_exception();
      }
      // the controller joins this thread before it goes: `this` is alive here
      QMetaObject::invokeMethod(this, [this, serial] { rateDone(serial); }, Qt::QueuedConnection);
    });
    m_rater = std::move(r);
    m_rateClock.start();
    m_rateTimer.start();
    setNote(tr("Rating…"), true);
    emit busyChanged();
    emit changed();
  });
}

void MovementsController::rateTick(void) {
  if (!m_rater || m_stopping)
    return;
  /* the time is over: a planner run, which can take minutes, does not look
   * at the clock itself */
  if (m_rateClock.elapsed() >= btui::MoveDifficulty::kLimit.count()) {
    m_rater->difficulty.halt(btui::MoveDifficulty::Halt::Finish);
    if (m_context)
      m_context->stop();
  }
  //: Rate, under way: how many positions it looked at so far
  setNote(tr("Rating… %1 positions").arg(m_rater->difficulty.positions()), false);
  emit changed();
}

void MovementsController::rateDone(int serial) {
  // a later rating's hands back on its own; one dropped finds nothing to do
  if (!m_rater || serial != m_rateSerial)
    return;
  guarded([&] {
    m_rater->worker.join();
    const std::unique_ptr<Rater> r = std::move(m_rater);
    m_rateTimer.stop();
    m_stopping = false;
    if (m_context)
      m_context->resume();
    emit busyChanged();
    if (r->error) {
      setNote(QString(), false);
      emit changed();
      std::rethrow_exception(r->error);
    }
    if (!r->result) {
      setNote(tr("Rating stopped"), true);
      emit changed();
      return;
    }
    m_rating = std::move(r->result);
    setNote(QString(), false);
    emit announceRequested(ratingText());
    emit changed();
    emit rated();
  });
}

void MovementsController::dropRating(void) {
  if (!m_rater)
    return;
  m_rater->difficulty.halt(btui::MoveDifficulty::Halt::Drop);
  if (m_context)
    m_context->stop();
  m_rater.reset();       // joins
  m_rateTimer.stop();
  m_stopping = false;
  if (m_context)
    m_context->resume();
  emit busyChanged();
}

QString MovementsController::ratingText(void) const {
  if (!m_rating)
    return QString();
  const solutionDifficulty_t & d = *m_rating;
  const int n = int(d.moves()), feels = int(std::lround(d.feelsLike()));
  const bool harder = btui::feelsHarder(d);
  if (d.apart) {
    const QString moves = n == 1 ? tr("1 move") : tr("%1 moves").arg(n);
    //: %1: "108 moves"; %2 as many moves as finding the way feels like
    return harder ? tr("%1, feels like %2").arg(moves).arg(feels) : moves;
  }
  if (n == 0)
    return d.complete() ? tr("Does not come apart. No piece moves") : tr("No way apart found");
  if (d.complete())
    return harder ? tr("Does not come apart. Deepest move %1, feels like %2").arg(n).arg(feels)
                  : tr("Does not come apart. Deepest move %1").arg(n);
  // not everything was searched: there may be a way
  return harder ? tr("No way apart found. Deepest move so far %1, feels like %2").arg(n).arg(feels)
                : tr("No way apart found. Deepest move so far %1").arg(n);
}

QString MovementsController::ratingDetail(void) const {
  if (!m_rating)
    return QString();
  const solutionDifficulty_t & d = *m_rating;
  QStringList lines;
  if (btui::feelsHarder(d))
    lines << tr("Feels like: the effort of someone who sees every move, but not which one is right");
  // where most of the effort goes
  size_t worst = 0;
  for (size_t i = 1; i < d.stages.size(); i++)
    if (d.stages[i].expected - d.stages[i].moves > d.stages[worst].expected - d.stages[worst].moves)
      worst = i;
  if (d.stages.size() > 1 && btui::feelsHarder(d.stages[worst])) {
    const solutionDifficulty_t::stage_t & s = d.stages[worst];
    const int n = int(s.moves);
    //: a stage: from one piece or group coming out to the next; %3: "98 moves"
    lines << tr("Hardest: stage %1 of %2, %3, feels like %4, about %5 choices at each")
               .arg(worst + 1).arg(d.stages.size()).arg(n == 1 ? tr("1 move") : tr("%1 moves").arg(n))
               .arg(int(std::lround(solutionDifficulty_t::feelsLike(s.moves, s.expected))))
               .arg(int(std::lround(s.choices)));
  }
  if (!d.complete())
    lines << (d.turns ? tr("Not every position or turn was searched: it may be harder")
                      : tr("Not every position was searched: it may be harder"));
  return lines.join(QLatin1Char('\n'));
}

void MovementsController::jump(int id) {
  if (!m_tree || !m_tree->valid(id) || m_tree->node(id).kind != btui::MoveKind::Loop)
    return;
  const int to = m_tree->node(id).loopTarget;
  select(to);
  if (m_tree && m_tree->valid(to))
    emit announceRequested(nameOf(to));
}

bool MovementsController::key(int key, bool shift) {
  if (!m_tree)
    return false;
  const int i = selectedRow();
  const int count = int(m_rowData.size());
  if (i < 0 || count == 0)
    return false;
  const btui::MoveRow & r = m_rowData[size_t(i)];
  const btui::MoveNode & n = m_tree->node(r.id);
  const int before = m_selected;
  const bool letters = !m_settings || m_settings->singleKeyShortcuts();
  switch (key) {
    case Qt::Key_Up:
      if (i > 0)
        select(m_rowData[size_t(i - 1)].id);
      break;
    case Qt::Key_Down:
      if (i + 1 < count)
        select(m_rowData[size_t(i + 1)].id);
      break;
    case Qt::Key_Home:
      select(m_rowData[0].id);
      break;
    case Qt::Key_End:
      select(m_rowData[size_t(count - 1)].id);
      break;
    case Qt::Key_Right:
      if (r.hasChildren && !n.expanded)
        toggle(r.id);
      else if (r.hasChildren && i + 1 < count)
        select(m_rowData[size_t(i + 1)].id);
      else if (m_tree->isState(r.id) && !n.analyzed)
        analyzeNode(r.id);
      break;
    case Qt::Key_Left:
      if (r.hasChildren && n.expanded)
        toggle(r.id);
      else if (n.parent >= 0)
        select(n.parent);
      break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      if (n.kind == btui::MoveKind::Loop)
        jump(r.id);
      else if (r.hasChildren)
        toggle(r.id);
      else
        analyzeNode(r.id);
      return true;
    case Qt::Key_A:
      if (!letters)
        return false;
      if (shift)
        analyzeAll();
      else
        analyze();
      return true;
    case Qt::Key_P:
      if (!letters)
        return false;
      if (shift)
        deepest();
      else
        prune();
      return true;
    default:
      return false;
  }
  // the tree keeps the focus: a screen reader hears the new row through this
  if (m_selected != before)
    emit announceRequested(nameOf(m_selected));
  return true;
}
