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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02110-1307, USA.
 */
#ifndef __PROBLEM_SOLVE_H__
#define __PROBLEM_SOLVE_H__

/** @file
 * Solving a problem_c: what every front end that keeps its results in the
 * document does around a solverSession_c (the GUIs, burrTxt2, Python's
 * solve(store=True)). Where the search starts
 * from (a prepared assembler the problem holds, its stored resume data, or
 * fresh), how a resume that can not be used is cleaned up in the problem,
 * results into the problem through problemCollector_c, and the outcome
 * (finished, paused, failed) written back. Host-side, beside problem_c; the
 * front end keeps only its presentation (timers, progress, messages).
 *
 * Two ways to use it, one object for each solve:
 * - run(): all of it on a thread of its own, which the front end only polls
 *   (the GUIs, burrTxt2). The search never waits for a slow poll, and neither
 *   the preparation nor the sorting of many solutions stops an event loop.
 *   The problem is written by that thread: until isRunning() is false, edit
 *   nothing in it and read its solutions under problem_c::lockSolutions().
 * - start(), then the results with collect(), then finish(): on the caller's
 *   thread. The session's queue is bounded, so the caller has to keep up.
 */

#include "problemcollector.h"
#include "solver/solversession.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

class problem_c;

class problemSolve_c {
public:
  /** keepAssembler: on a pause, and on an internal assertion, put the
   *  session's prepared assembler into the problem (problem_c::installAssembler),
   *  as the FLTK GUI wants for its placement browser and to continue without
   *  preparing again; otherwise a pause stores the session's resume data in
   *  the problem (problem_c::setResumeData), as burrTxt2 does before saving. */
  problemSolve_c(problem_c & problem, solverOptions_t sopts, problemCollectorOptions_t copts,
                 bool keepAssembler);
  ~problemSolve_c(void);

  problemSolve_c(const problemSolve_c &) = delete;
  problemSolve_c & operator=(const problemSolve_c &) = delete;

  problem_c & getProblem(void) { return problem_; }
  const problem_c & getProblem(void) const { return problem_; }

  /** The whole solve on a thread of its own, to its end written back to the
   *  problem. false if there is no thread to be had; every other failure
   *  shows in the accessors once isRunning() is false. */
  bool run(bool prepOnly = false);

  /** run(): wait up to timeout for its end; true if it has ended */
  bool waitFor(std::chrono::milliseconds timeout);

  /** Start: from the assembler the problem holds, else from its resume data,
   *  else fresh. false when the session did not start: the problem can not
   *  start solving (currentAction() ACT_ERROR, getErrorState()
   *  ERR_CAN_NOT_START), or the session failed before any worker (the
   *  accessors below say why). The problem stays as it was then, but for a
   *  stored resume the solver refused, which is cleaned
   *  up in the problem: an interrupted one without seeds drops the solutions,
   *  one of another version or matrix only its engine state. */
  bool start(bool prepOnly = false);

  /** ask the session to pause; finish() then writes the paused state */
  void requestPause(void);

  /** after start(): results into the problem until the session leaves
   *  Running (count-only: the counters) */
  void collect(void);

  /** \name Results one by one, for a front end that also hands them on
   *  (Python): pop from session(), then store() */
  //@{
  solverSession_c & session(void) { return *session_; }
  void store(solverResult_t && r) { collector_.consume(std::move(r)); }
  //@}

  /** run(): until the outcome is in the problem; start(): until the session
   *  leaves Running */
  bool isRunning(void) const;

  /** After start(): wait for the session, the remaining results into the
   *  problem, then its outcome: finished, paused (see keepAssembler), or
   *  failed (an internal assertion or another exception: the solutions of
   *  the unfinished search are removed). After run(): wait for its end.
   *  Idempotent. */
  void finish(void);

  solverState_e sessionState(void) const;
  unsigned int currentAction(void) const;
  unsigned int currentActionParameter(void) const;
  float getProgress(void) const;
  /** seconds since start() */
  unsigned long getTime(void) const { return time(0) - startTime_; }
  unsigned int rotationsSkipped(void) const { return session_ ? session_->rotationsSkipped() : 0; }
  /** how far from a pivot the rotation tables reach, in cells: the radius
   *  SKIP_RADIUS names; 0 without rotation moves */
  unsigned int rotationRadius(void) const { return session_ ? session_->rotationRadius() : 0; }
  void setLiveSort(int by) { collector_.setLiveSort(by); }

  assembler_c::errState getErrorState(void) const;
  int getErrorParam(void) const;
  const assert_exception & getAssertException(void) const { return session_->getAssertException(); }
  std::exception_ptr exception(void) const;
  std::string exceptionMessage(void) const;

private:
  bool begin(void);
  void writeBack(void);
  void runThread(void);
  /** run() is at work: nothing may look finished yet */
  bool threadActive(void) const { return threaded_ && !ended_.load(std::memory_order_acquire); }

  problem_c & problem_;
  std::shared_ptr<const solverSpec_t> spec_;
  bool sessionCountOnly_ = false;
  bool keepAssembler_ = false;
  bool prepOnly_ = false;
  bool usedSavedResume_ = false;
  bool beginFailed_ = false;
  bool finished_ = false;
  std::atomic<bool> localError_{false};  // the two below are written before it
  assembler_c::errState localErrState_ = assembler_c::ERR_NONE;
  int localErrParam_ = 0;
  time_t startTime_ = 0;
  std::unique_ptr<solverSession_c> session_;
  problemCollector_c collector_;

  // run(). threaded_ is set before the thread starts
  bool threaded_ = false;
  std::atomic<bool> pausePressed_{false};
  std::atomic<bool> closing_{false};     // the destructor: write nothing back
  /* the destructor's abort and begin()'s hand-over of the problem's
   * assembler and resume data to the session: one or the other first, so an
   * abort never finds the problem's assembler half handed over */
  std::mutex beginMutex_;
  std::atomic<bool> ended_{false};
  std::exception_ptr threadException_;   // written before ended_
  std::mutex endMutex_;
  std::condition_variable cvEnd_;
  std::jthread thread_;                  // last: joined before the rest goes
};

#endif // __PROBLEM_SOLVE_H__
