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
#ifndef BTQT_OPTIMIZECONTROLLER_H
#define BTQT_OPTIMIZECONTROLLER_H

#include "../uicore/solver.h"
#include "../uicore/turnoptimizer.h"

#include <QObject>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

class problem_c;
class puzzle_c;

/* Optimize turns (R6 of design/2026-12-13-qtgui-rotations.md; FLTK
 * optimizeTurnsWindow_c): the dialog's side of btui::TurnOptimizer. It
 * measures the play and the bevel the selected solution's disassembly
 * needs, on a worker thread over copies, with progress; the result says
 * them against the problem's play and bevel, with the margin. It only
 * reports: Keep stores the measured play and the turns' roomiest paths
 * with the solution, never the problem's play or bevel.
 *
 * Owned by SolverController (App.solver.optimize), which starts it, keeps
 * the document busy while it holds a run or a result (`active`), and
 * stores the result (SolverController::keepOptimizedTurns), letting go of
 * the player first. Cancel never waits: a run told to stop is joined by
 * the poll once its worker has returned.
 */
class OptimizeController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App.solver")

  Q_PROPERTY(int state READ state NOTIFY changed FINAL)
  Q_PROPERTY(bool running READ running NOTIFY changed FINAL)
  Q_PROPERTY(bool canKeep READ canKeep NOTIFY changed FINAL)
  Q_PROPERTY(double progress READ progress NOTIFY changed FINAL)
  Q_PROPERTY(QString progressText READ progressText NOTIFY changed FINAL)
  Q_PROPERTY(QString text READ text NOTIFY changed FINAL)
  Q_PROPERTY(QString playText READ playText NOTIFY changed FINAL)
  Q_PROPERTY(QString bevelText READ bevelText NOTIFY changed FINAL)

public:

  enum State {
    Idle,        ///< nothing to show
    Running,     ///< measuring
    Measured,    ///< play proven: Keep stores it
    Unproven,    ///< a turn needs more play than the planner tries
    Failed,      ///< out of memory, or an internal error
  };
  Q_ENUM(State)

  explicit OptimizeController(QObject * parent = nullptr);
  ~OptimizeController() override;

  /* Start measuring solution `key` of problem `index` of `puzzle`; false
   * when one is running or shown already, or the solution is not there. */
  bool start(const puzzle_c & puzzle, int index, btui::SolutionKey key, const rotationSettings_t & settings);

  int state(void) const { return m_state; }
  bool running(void) const { return m_state == Running; }
  /* a run, or a result the dialog shows: the document stays as it is */
  bool active(void) const { return m_state != Idle || m_job != nullptr; }
  bool canKeep(void) const { return m_state == Measured; }
  double progress(void) const;
  QString progressText(void) const;
  /* what the dialog says: what it does while running, the outcome after */
  QString text(void) const;
  /* Measured: the play, and the bevel, against the problem's, with the margin */
  QString playText(void) const;
  QString bevelText(void) const;

  int problem(void) const { return m_problem; }
  btui::SolutionKey key(void) const { return m_key; }
  /* Measured: the disassembly and the play to store, once; the dialog's
   * state goes back to Idle */
  std::unique_ptr<separation_c> takeDisassembly(void);
  solutionPlay_t play(void) const { return m_play; }

  /* Cancel, Close or Esc: stops a run without waiting and forgets a result */
  Q_INVOKABLE void dismiss(void);
  /* the program closes, or the document goes: waits for the worker (a
   * planner run at the most) */
  void stopAndWait(void);
  /* tests: wait until the run has ended, polling as the timer does */
  bool waitForResult(int timeoutMs);

signals:

  void changed(void);
  /* active() changed: SolverController updates the document's busy state */
  void activeChanged(void);

private:

  void poll(void);
  void setState(State s);

  std::unique_ptr<btui::TurnOptimizer> m_job;
  QTimer m_poll;
  State m_state = Idle;
  int m_problem = -1;
  btui::SolutionKey m_key{};
  unsigned int m_turns = 0;
  btui::OptimizeReport m_report;
  std::unique_ptr<separation_c> m_result;
  solutionPlay_t m_play;
};

#endif
