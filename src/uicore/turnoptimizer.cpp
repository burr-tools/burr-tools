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
#include "turnoptimizer.h"

#include "../lib/assembly.h"
#include "../lib/disassembly.h"
#include "../lib/problem.h"
#include "../lib/solver/solverspec.h"

#include <exception>
#include <new>

namespace btui {

OptimizeReport optimizeReport(const turnPlay_t & measured, const rotationGeometry::model_t & model) {
  OptimizeReport r;
  r.model = model;
  r.measured = measured;
  if (measured.stopped)
    r.outcome = OptimizeOutcome::Stopped;
  else if (measured.failed || !measured.rotations)
    r.outcome = OptimizeOutcome::Unproven;
  else {
    r.outcome = OptimizeOutcome::Measured;
    // the play at the problem's bevel; the bevel at its play (burrTxt keepPlay)
    r.play = solutionPlay_t{ measured.upper, measured.lower, model.chamfer };
    if (!measured.bevelFailed) {
      r.play.hasBevel = true;
      r.play.bevelUpper = measured.bevelUpper;
      r.play.bevelLower = measured.bevelLower;
      r.play.bevelPlay = model.play;
    }
  }
  return r;
}

TurnOptimizer::TurnOptimizer(const problem_c & problem, const solution_c & solution, const rotationSettings_t & settings) :
  m_problem(makeSolverSpec(problem)), m_settings(settings)
{
  if (solution.getAssembly())
    m_assembly = std::make_unique<assembly_c>(solution.getAssembly());
  if (solution.getDisassembly())
    m_copy = std::make_unique<separation_c>(solution.getDisassembly());
  m_turns = m_copy ? m_copy->sumRotations() : 0;
  m_report.model = rotationModelOf(problem);

  /* the worker owns the copies until it finishes; the caller reads only
   * the atomics until then */
  m_worker = std::thread([this] {
    // on every way out, the last thing it does: the caller may join then
    struct Finished {
      std::atomic<bool> & f;
      ~Finished() { f.store(true, std::memory_order_release); }
    } finished{ m_finished };
    if (!m_copy || !m_assembly) {
      m_report = optimizeReport(turnPlay_t{}, m_report.model);
      return;
    }
    optimizeControl_t control;
    control.stop = &m_stop;
    control.done = &m_done;
    /* nothing may leave the thread: an exception there ends the program,
     * and the planner's boxes can run out of memory (up to about 1 GB) */
    try {
      const turnPlay_t measured = optimizeTurns(m_copy.get(), m_assembly.get(), *m_problem, m_settings, control);
      m_report = optimizeReport(measured, m_report.model);
    } catch (const std::bad_alloc &) {
      m_report.outcome = OptimizeOutcome::OutOfMemory;
    } catch (const std::exception & e) {
      m_report.outcome = OptimizeOutcome::Failed;
      m_report.error = e.what();
    } catch (...) {
      m_report.outcome = OptimizeOutcome::Failed;
    }
    // a stop that came after the last turn: still stopped, nothing to keep
    if (m_stop.load(std::memory_order_relaxed))
      m_report.outcome = OptimizeOutcome::Stopped;
  });
}

TurnOptimizer::~TurnOptimizer() {
  cancel();
  wait();
}

void TurnOptimizer::cancel(void) {
  m_stop.store(true, std::memory_order_relaxed);
}

void TurnOptimizer::wait(void) {
  if (m_worker.joinable())
    m_worker.join();
}

std::unique_ptr<separation_c> TurnOptimizer::takeDisassembly(void) {
  if (!finished() || m_report.outcome != OptimizeOutcome::Measured)
    return nullptr;
  wait();
  return std::move(m_copy);
}

}
