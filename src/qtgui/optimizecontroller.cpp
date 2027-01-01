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
#include "optimizecontroller.h"

#include "../lib/disassembly.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

namespace {
  constexpr int kPollMs = 100;

  QString amount(double v) { return QString::number(v, 'f', 4); }
  QString margin(double v) { return (v >= 0 ? QStringLiteral("+") : QString()) + QString::number(v, 'f', 4); }
}

OptimizeController::OptimizeController(QObject * parent) : QObject(parent) {
  m_poll.setInterval(kPollMs);
  connect(&m_poll, &QTimer::timeout, this, &OptimizeController::poll);
}

OptimizeController::~OptimizeController() {
  // the worker reads the problem: it ends before the document can go
  m_job.reset();
}

bool OptimizeController::start(const puzzle_c & puzzle, int index, btui::SolutionKey key, const rotationSettings_t & settings) {
  if (active() || index < 0 || unsigned(index) >= puzzle.getNumberOfProblems())
    return false;
  const problem_c & pr = *puzzle.getProblem(unsigned(index));
  {
    auto lock = pr.lockSolutions();
    const int at = btui::savedIndexOf(btui::solutionKeys(pr), key);
    if (at < 0)
      return false;
    const solution_c & s = *pr.getSavedSolution(unsigned(at));
    if (!s.getDisassembly() || s.getDisassembly()->sumRotations() == 0)
      return false;
    // copies of the solution's assembly and disassembly, made here
    m_job = std::make_unique<btui::TurnOptimizer>(pr, s, settings);
  }
  m_problem = index;
  m_key = key;
  m_turns = m_job->turns();
  m_result.reset();
  m_report = btui::OptimizeReport{};
  setState(Running);
  m_poll.start();
  emit activeChanged();
  return true;
}

void OptimizeController::poll(void) {
  if (!m_job) {
    m_poll.stop();
    return;
  }
  if (!m_job->finished()) {
    emit changed();               // the progress
    return;
  }
  m_poll.stop();
  m_job->wait();
  const bool dismissed = m_job->cancelled() && m_state != Running;
  m_report = m_job->report();
  m_result = m_job->takeDisassembly();
  m_job.reset();
  if (dismissed) {
    // closed while it ran: nothing to show
    m_result.reset();
    setState(Idle);
  } else {
    switch (m_report.outcome) {
      case btui::OptimizeOutcome::Measured: setState(Measured); break;
      case btui::OptimizeOutcome::Unproven: setState(Unproven); break;
      case btui::OptimizeOutcome::Stopped:  m_result.reset(); setState(Idle); break;
      case btui::OptimizeOutcome::OutOfMemory:
      case btui::OptimizeOutcome::Failed:   setState(Failed); break;
    }
  }
  emit activeChanged();
}

void OptimizeController::setState(State s) {
  m_state = s;
  emit changed();
}

double OptimizeController::progress(void) const {
  if (m_state == Measured)
    return 1;
  if (!m_job || m_turns == 0)
    return 0;
  return std::min(1.0, double(m_job->done()) / double(m_turns));
}

QString OptimizeController::progressText(void) const {
  if (m_state != Running || !m_job)
    return QString();
  return tr("%1 of %2 turns").arg(m_job->done()).arg(m_turns);
}

QString OptimizeController::text(void) const {
  switch (m_state) {
    case Idle:
      return QString();
    case Running:
      // the plural spelled out: no translation file supplies the numerus forms
      return (m_turns == 1 ? tr("Measuring the play and the bevel the turn needs.")
                           : tr("Measuring the play and the bevel each of the %1 turns needs.").arg(m_turns))
             + QLatin1Char(' ') + tr("The planner runs many times per turn, so this can take a while.");
    case Measured:
      return tr("Keep stores what was measured with the solution and gives its turns the paths with the most room. The problem's play and bevel stay as they are.");
    case Unproven:
      return tr("A turn needs more play than the planner tries, so no play could be proven. The disassembly stays as it is.");
    case Failed:
      if (m_report.outcome == btui::OptimizeOutcome::OutOfMemory)
        return tr("Optimize turns ran out of memory. The disassembly stays as it is.");
      return m_report.error.empty() ? tr("Optimize turns failed. The disassembly stays as it is.")
                                    : tr("Optimize turns failed: %1. The disassembly stays as it is.").arg(QString::fromStdString(m_report.error));
  }
  return QString();
}

QString OptimizeController::playText(void) const {
  if (m_state != Measured)
    return QString();
  const btui::OptimizeReport & r = m_report;
  return tr("Play: at bevel %1 this disassembly needs %2; no motion the planner tries works below %3. The problem's play is %4, margin %5.")
    .arg(amount(r.model.chamfer), amount(r.measured.upper), amount(r.measured.lower), amount(r.model.play), margin(r.playMargin()));
}

QString OptimizeController::bevelText(void) const {
  if (m_state != Measured)
    return QString();
  const btui::OptimizeReport & r = m_report;
  if (!r.bevelMeasured())
    return tr("Bevel: at play %1 no bevel makes every turn; the problem's bevel is %2.").arg(amount(r.model.play), amount(r.model.chamfer));
  return tr("Bevel: at play %1 it needs %2, not below %3. The problem's bevel is %4, margin %5.")
    .arg(amount(r.model.play), amount(r.measured.bevelUpper), amount(r.measured.bevelLower), amount(r.model.chamfer), margin(r.bevelMargin()));
}

std::unique_ptr<separation_c> OptimizeController::takeDisassembly(void) {
  if (m_state != Measured || !m_result)
    return nullptr;
  m_play = m_report.play;
  std::unique_ptr<separation_c> r = std::move(m_result);
  setState(Idle);
  emit activeChanged();
  return r;
}

void OptimizeController::dismiss(void) {
  if (m_job) {
    // the poll joins it once its worker has returned; nothing is shown then
    m_job->cancel();
    setState(Idle);
    return;
  }
  m_result.reset();
  if (m_state != Idle) {
    setState(Idle);
    emit activeChanged();
  }
}

void OptimizeController::stopAndWait(void) {
  m_poll.stop();
  const bool was = active();
  m_job.reset();                  // cancels and joins: a planner run at the most
  m_result.reset();
  m_state = Idle;
  emit changed();
  if (was)
    emit activeChanged();
}

bool OptimizeController::waitForResult(int timeoutMs) {
  QElapsedTimer t;
  t.start();
  while (m_job && t.elapsed() < timeoutMs) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    if (m_job && m_job->finished())
      poll();
    else
      QThread::msleep(5);
  }
  return !m_job;
}
