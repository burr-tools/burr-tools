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
#ifndef BTUI_TURNOPTIMIZER_H
#define BTUI_TURNOPTIMIZER_H

#include "../lib/rotationtables.h"
#include "../lib/solution.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>

class assembly_c;
class problem_c;
class separation_c;

namespace btui {

/* What Optimize turns found for one disassembly, as the dialog says it
 * (FLTK optimizeTurnsWindow_c::showMeasured). */
enum class OptimizeOutcome {
  Measured,        ///< play (and maybe bevel) proven: Keep may store it
  Unproven,        ///< a turn needs more play than the planner tries, or nothing turns
  Stopped,         ///< cancelled before every turn was done
  OutOfMemory,     ///< the planner's boxes ran out of memory
  Failed,          ///< optimizeTurns threw; `error` says what
};

struct OptimizeReport {
  OptimizeOutcome outcome = OptimizeOutcome::Unproven;
  std::string error;                 ///< Failed: the exception's text
  rotationGeometry::model_t model;   ///< the problem's play and bevel (rotationModelOf)
  turnPlay_t measured;               ///< what optimizeTurns returned
  /** Measured: what Keep stores with the solution (solution_c::setPlay),
   *  the play at the problem's bevel and, unless bevelFailed, the bevel at
   *  its play */
  solutionPlay_t play;
  /** how much the problem's play and bevel exceed what the disassembly
   *  needs; below 0 a turn may not work as printed */
  double playMargin(void) const { return model.play - measured.upper; }
  double bevelMargin(void) const { return model.chamfer - measured.bevelUpper; }
  bool bevelMeasured(void) const { return outcome == OptimizeOutcome::Measured && !measured.bevelFailed; }
};

/* The report for what optimizeTurns returned, at the problem's model. */
OptimizeReport optimizeReport(const turnPlay_t & measured, const rotationGeometry::model_t & model);

/*
 * Optimize turns for one solution, on a thread of its own: measures the
 * play its disassembly needs at the problem's bevel and the bevel at its
 * play (optimizeTurns), and gives each turn the path with the most room.
 * It works on copies of the disassembly and the assembly and only reports:
 * the solution, and the problem's play and bevel, stay as they are until
 * the caller stores takeDisassembly() and report().play.
 *
 * The problem is read while it runs: the caller keeps it unchanged and
 * alive until finished() (a front end keeps its document busy). cancel()
 * never waits; the planner returns within a run, and the caller polls
 * finished() and then joins (wait()) without waiting long. The destructor
 * cancels and waits.
 */
class TurnOptimizer {
public:
  TurnOptimizer(const problem_c & problem, const solution_c & solution, const rotationSettings_t & settings);
  ~TurnOptimizer();
  TurnOptimizer(const TurnOptimizer &) = delete;
  TurnOptimizer & operator=(const TurnOptimizer &) = delete;

  /** the turns to measure (separation_c::sumRotations) and how many are done */
  unsigned int turns(void) const { return m_turns; }
  unsigned int done(void) const { return m_done.load(std::memory_order_relaxed); }

  /** the worker has returned, or is about to: report() is ready, joining is quick */
  bool finished(void) const { return m_finished.load(std::memory_order_acquire); }
  /** stop without waiting: the report says Stopped */
  void cancel(void);
  bool cancelled(void) const { return m_stop.load(std::memory_order_relaxed); }
  /** join the worker (after finished(), or in a test) */
  void wait(void);

  /** valid once finished() */
  const OptimizeReport & report(void) const { return m_report; }
  /** Measured: the disassembly with its turns on the paths with the most
   *  room, once; nullptr otherwise */
  std::unique_ptr<separation_c> takeDisassembly(void);

private:
  const problem_c & m_problem;
  std::unique_ptr<assembly_c> m_assembly;
  std::unique_ptr<separation_c> m_copy;
  rotationSettings_t m_settings;
  unsigned int m_turns = 0;
  std::atomic<bool> m_stop{ false };
  std::atomic<unsigned int> m_done{ 0 };
  std::atomic<bool> m_finished{ false };
  OptimizeReport m_report;           ///< the worker's until m_finished
  std::thread m_worker;
};

}

#endif
