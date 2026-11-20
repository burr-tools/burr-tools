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
#include <thread>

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
   * nowhere, so the planner runs in progress are cut short too */
  if (session_) {
    session_->stopPlanner();
    session_->abort();
  }
}

bool problemSolve_c::start(bool prepOnly) {
  prepOnly_ = prepOnly;
  startTime_ = time(0);
  collector_.resetDropMultiplicator();

  if (!problem_.canStartSolving()) {
    localError_ = true;
    localErrState_ = assembler_c::ERR_CAN_NOT_START;
    localErrParam_ = static_cast<int>(problem_.getSolveState());
    return false;
  }

  if (problem_.getAssembler()) {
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

  if (!session_->start(prepOnly)) {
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
  if (!localError_ && session_)
    session_->requestPause();
}

void problemSolve_c::drain(void) {
  if (localError_ || !session_)
    return;
  if (sessionCountOnly_) {
    if (problem_.getSolveState() == SS_SOLVING)
      collector_.syncCountOnly(session_->assembliesFound(), session_->solutionsFound());
  } else {
    collector_.drainFrom(*session_);
  }
}

void problemSolve_c::drainFor(std::chrono::milliseconds timeout) {
  if (localError_ || !session_)
    return;
  if (sessionCountOnly_) {
    std::this_thread::sleep_for(timeout);
  } else if (auto item = session_->popFor(timeout)) {
    collector_.consume(std::move(*item));
  }
  drain();
}

bool problemSolve_c::isRunning(void) const {
  if (localError_ || !session_)
    return false;
  return session_->sessionState() == solverState_e::Running;
}

void problemSolve_c::finish(void) {
  if (finished_)
    return;
  finished_ = true;
  if (localError_ || !session_)
    return;

  if (sessionCountOnly_) {
    session_->join();
    if (problem_.getSolveState() == SS_SOLVING)
      collector_.syncCountOnly(session_->assembliesFound(), session_->solutionsFound());
  } else {
    collector_.consumeAll(*session_);
    session_->join();
  }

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
        resumeData_t snap = session_->state();
        problem_.stashAssemblies(std::move(snap.pending));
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
  if (localError_ || !session_)
    return solverState_e::Error;
  return session_->sessionState();
}

unsigned int problemSolve_c::currentAction(void) const {
  if (localError_)
    return solverSession_c::ACT_ERROR;
  return session_->currentAction();
}

unsigned int problemSolve_c::currentActionParameter(void) const {
  if (localError_)
    return 0;
  return session_->currentActionParameter();
}

float problemSolve_c::getProgress(void) const {
  if (localError_)
    return 0.0f;
  return session_->getProgress();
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
