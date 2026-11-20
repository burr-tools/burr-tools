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
#include "problemsolve.h"

#include "problem.h"

#include <algorithm>
#include <system_error>

problemSolve_c::problemSolve_c(problem_c & p, solverOptions_t sopts, problemCollectorOptions_t copts,
                               bool keepAssembler)
  : problem_(p),
    spec_(makeSolverSpec(p)),
    sessionCountOnly_(sopts.countOnly),
    keepAssembler_(keepAssembler),
    session_(std::make_unique<solverSession_c>(spec_, std::move(sopts))),
    collector_(p, copts)
{}

problemSolve_c::~problemSolve_c(void) {
  /* torn down while it runs (a front end closing), the solve's results go
   * nowhere */
  {
    std::lock_guard<std::mutex> lock(beginMutex_);
    closing_.store(true, std::memory_order_release);
    session_->abort();
  }
  if (thread_.joinable())
    thread_.join();
}

bool problemSolve_c::start(bool prepOnly) {
  prepOnly_ = prepOnly;
  startTime_ = time(0);
  beginFailed_ = !begin();
  return !beginFailed_;
}

bool problemSolve_c::run(bool prepOnly) {
  prepOnly_ = prepOnly;
  startTime_ = time(0);
  threaded_ = true;
  try {
    thread_ = std::jthread([this]() { runThread(); });
  } catch (const std::system_error &) {
    threaded_ = false;
    beginFailed_ = true;
    return false;
  }
  return true;
}

void problemSolve_c::runThread(void) {
  try {
    beginFailed_ = !begin();
    if (!beginFailed_) {
      // the session takes a pause only while it runs
      if (pausePressed_.load(std::memory_order_acquire))
        session_->requestPause();
      collect();
      writeBack();
    }
  } catch (...) {
    /* out of memory while a result is stored, or the like: the session would
     * go on without anybody who takes its results */
    threadException_ = std::current_exception();
    session_->abort();
    if (!closing_.load(std::memory_order_acquire) && problem_.getSolveState() == SS_SOLVING)
      problem_.removeAllSolutions();
  }
  {
    std::lock_guard<std::mutex> lock(endMutex_);
    ended_.store(true, std::memory_order_release);
  }
  cvEnd_.notify_all();
}

bool problemSolve_c::waitFor(std::chrono::milliseconds timeout) {
  std::unique_lock<std::mutex> lock(endMutex_);
  return cvEnd_.wait_for(lock, timeout, [this]() { return ended_.load(std::memory_order_acquire); });
}

bool problemSolve_c::begin(void) {
  /* a run() thread whose problemSolve_c is torn down before or while it
   * starts the session: nothing is started, the problem keeps what it has
   * (session_->start() is under the lock too: after an abort it throws) */
  std::lock_guard<std::mutex> lock(beginMutex_);
  if (closing_.load(std::memory_order_acquire)) {
    localErrState_ = assembler_c::ERR_CAN_NOT_START;
    localError_ = true;
    return false;
  }
  collector_.resetDropMultiplicator();

  if (!problem_.canStartSolving()) {
    localErrState_ = assembler_c::ERR_CAN_NOT_START;
    localErrParam_ = static_cast<int>(problem_.getSolveState());
    localError_ = true;
    return false;
  }

  const bool adopted = problem_.getAssembler() != nullptr;
  if (adopted) {
    std::unique_ptr<assembler_c> existing = problem_.takeAssembler();
    std::vector<std::unique_ptr<assembly_c>> stashed = problem_.takeStashedAssemblies();
    session_->adoptPreparedAssembler(std::move(existing), std::move(stashed));
  } else if (problem_.hasResumeData()) {
    usedSavedResume_ = true;
    resumeData_t res = problem_.cloneResumeData();
    const unsigned int pieces = problem_.getNumberOfPieces();
    std::erase_if(res.pending, [pieces](const std::unique_ptr<assembly_c> & a) {
      return !a || a->placementCount() != pieces;
    });
    session_->setResume(std::move(res));
  } else {
    session_->setPreparedHook([this]() { problem_.beginSolving(); });
  }

  if (!session_->start(prepOnly_)) {
    if (adopted) {
      // nothing was searched: the problem can still be continued
      problem_.stashAssemblies(session_->releasePending());
      if (auto a = session_->releaseAssembler())
        problem_.installAssembler(std::move(a));
    }
    if (usedSavedResume_ && session_->currentAction() != solverSession_c::ACT_ASSERT && !session_->exception()) {
      const assembler_c::errState err = getErrorState();
      if (err == assembler_c::ERR_CAN_NOT_RESTORE_INTERRUPTED) {
        problem_.removeAllSolutions();
      } else if (err == assembler_c::ERR_CAN_NOT_RESTORE_VERSION ||
                 err == assembler_c::ERR_CAN_NOT_RESTORE_SYNTAX) {
        problem_.discardResumeEngineState();
      }
    }
    return false;
  }

  if (usedSavedResume_)
    problem_.clearResumeData();
  return true;
}

void problemSolve_c::requestPause(void) {
  // remembered for a run() that has not started the session yet
  pausePressed_.store(true, std::memory_order_release);
  session_->requestPause();
}

void problemSolve_c::collect(void) {
  if (localError_)
    return;
  if (!sessionCountOnly_) {
    collector_.consumeAll(*session_);
    return;
  }
  // nothing is queued: popFor() only waits, until the session has ended
  while (session_->sessionState() == solverState_e::Running) {
    session_->popFor(std::chrono::milliseconds(10));
    if (problem_.getSolveState() == SS_SOLVING)
      collector_.syncCountOnly(session_->assembliesFound(), session_->solutionsFound());
  }
}

bool problemSolve_c::isRunning(void) const {
  if (threaded_)
    return threadActive();
  return !localError_ && session_->sessionState() == solverState_e::Running;
}

void problemSolve_c::finish(void) {
  if (threaded_) {
    if (thread_.joinable())
      thread_.join();
    return;
  }
  if (finished_)
    return;
  finished_ = true;
  // a start that failed has searched nothing: the problem keeps what it has
  if (beginFailed_)
    return;
  collect();
  writeBack();
}

void problemSolve_c::writeBack(void) {
  session_->join();
  if (sessionCountOnly_ && problem_.getSolveState() == SS_SOLVING)
    collector_.syncCountOnly(session_->assembliesFound(), session_->solutionsFound());

  switch (session_->sessionState()) {
    case solverState_e::Finished:
      if (problem_.getSolveState() == SS_UNSOLVED)
        problem_.beginSolving();
      if (keepAssembler_)
        problem_.installAssembler(session_->releaseAssembler());
      problem_.addTime(time(0) - startTime_);
      problem_.finishedSolving();
      break;
    case solverState_e::Paused:
      if (problem_.getSolveState() == SS_UNSOLVED)
        problem_.beginSolving();
      if (keepAssembler_) {
        // the assembler goes back whole: no need to save its state
        std::vector<std::unique_ptr<assembly_c>> pending = session_->releasePending();
        std::erase(pending, nullptr);
        problem_.stashAssemblies(std::move(pending));
        problem_.installAssembler(session_->releaseAssembler());
      } else {
        problem_.setResumeData(session_->state());
      }
      if (!prepOnly_)
        problem_.addTime(time(0) - startTime_);
      break;
    case solverState_e::Error:
      if (session_->currentAction() == solverSession_c::ACT_ASSERT || session_->exception()) {
        if (keepAssembler_ && session_->currentAction() == solverSession_c::ACT_ASSERT)
          if (auto a = session_->releaseAssembler())
            problem_.installAssembler(std::move(a));
        if (problem_.getSolveState() == SS_SOLVING)
          problem_.removeAllSolutions();
      }
      break;
    default:
      break;
  }
}

solverState_e problemSolve_c::sessionState(void) const {
  if (threadActive())
    return solverState_e::Running;
  if (localError_ || threadException_)
    return solverState_e::Error;
  return session_->sessionState();
}

unsigned int problemSolve_c::currentAction(void) const {
  if (threadActive()) {
    // no end before the outcome is in the problem (LIFECYCLE-1, 2)
    const unsigned int act = session_->currentAction();
    const bool over = act == solverSession_c::ACT_PAUSING || act == solverSession_c::ACT_FINISHED ||
                      act == solverSession_c::ACT_ERROR || act == solverSession_c::ACT_ASSERT;
    if (pausePressed_.load(std::memory_order_acquire))
      return solverSession_c::ACT_WAIT_TO_STOP;
    return over ? (unsigned int)solverSession_c::ACT_DISASSEMBLING : act;
  }
  if (localError_ || threadException_)
    return solverSession_c::ACT_ERROR;
  return session_->currentAction();
}

unsigned int problemSolve_c::currentActionParameter(void) const {
  return session_->currentActionParameter();
}

float problemSolve_c::getProgress(void) const {
  const float p = session_->getProgress();
  // the session is done, its last results may not be
  return threadActive() ? std::min(p, 0.999f) : p;
}

assembler_c::errState problemSolve_c::getErrorState(void) const {
  if (localError_)
    return localErrState_;
  auto info = session_->runInfo();
  return info ? info->error : assembler_c::ERR_NONE;
}

int problemSolve_c::getErrorParam(void) const {
  if (localError_)
    return localErrParam_;
  auto info = session_->runInfo();
  return info ? info->errorParam : 0;
}

std::exception_ptr problemSolve_c::exception(void) const {
  if (threadActive())
    return nullptr;
  return threadException_ ? threadException_ : session_->exception();
}

std::string problemSolve_c::exceptionMessage(void) const {
  const std::exception_ptr ex = exception();
  if (!ex)
    return {};
  try {
    std::rethrow_exception(ex);
  } catch (const assert_exception & a) {
    return a.what();
  } catch (const std::exception & e) {
    return e.what();
  } catch (...) {
    return "Unknown C++ exception occurred during solving";
  }
}
