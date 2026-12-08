#include "py_solution_iterator.h"
#include "py_edit.h"

#include "lib/assembly.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/problemsolve.h"
#include "lib/puzzle.h"
#include "lib/solver/solversession.h"
#include "lib/solver/solverspec.h"
#include "lib/voxel.h"

#include <pybind11/pybind11.h>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <string>

namespace py = pybind11;

SolutionIterator::SolutionIterator(std::shared_ptr<puzzle_c> puz,
                                   unsigned int problem_idx,
                                   bool disassemble,
                                   bool reduce,
                                   unsigned int threads,
                                   rotationMode_e rotation_mode,
                                   bool store,
                                   unsigned int store_limit)
  : puzzle_(std::move(puz))
{
  if (!puzzle_) {
    throw std::invalid_argument("Puzzle pointer is null");
  }
  if (problem_idx >= puzzle_->getNumberOfProblems()) {
    throw std::out_of_range("Problem index out of range");
  }

  problem_c * problem = puzzle_->getProblem(problem_idx);
  problem_ = problem;
  const gridType_c * gt = problem->getPuzzle().getGridType();

  // Every front end normalises shape hotspots before solving (burrTxt,
  // burrTxt2 and the GUI all call initHotspot() on every shape): hotspot
  // coordinates feed placement output, and a stored non-canonical hotspot
  // would make this path disagree with the rest.
  for (unsigned int i = 0; i < puzzle_->getNumberOfShapes(); i++) {
    puzzle_->getShape(i)->initHotspot();
  }

  // Resolved here, on the calling thread: invalid or renamed BURRTOOLS_*
  // variables and out-of-range threads raise ValueError from solve(), and
  // std::getenv runs under the GIL.
  // threads=0 (the default) leaves the count to BURRTOOLS_THREADS, else every core.
  solverConfig_t config;
  if (threads > 0) {
    config.threads = threads;
  }
  config.rotation.mode = rotation_mode;
  const solverSettings_t settings = config.resolve();

  const bool canDisassemble = (gt->getCapabilities() & gridType_c::CAP_DISASSEMBLE) != 0;
  disassemble_ = disassemble && canDisassemble;

  solverOptions_t opts;
  opts.reduce            = reduce;
  opts.disassemble       = disassemble_;
  opts.completeRotations = false;
  opts.rotationMoves     = disassemble_ && (rotation_mode != ROTATION_OFF);
  opts.countOnly         = false;
  opts.queueCapacity     = 4;
  opts.settings          = settings;

  if (!store) {
    own_ = std::make_unique<solverSession_c>(makeSolverSpec(*problem), std::move(opts));
    session_ = own_.get();
    if (!session_->start()) {
      finished_.store(true, std::memory_order_release);
      throw std::runtime_error("Failed to start solver session");
    }
    return;
  }

  beginStoring(*problem);
  try {
    if (!problem->canStartSolving())
      throw std::runtime_error(problem->getSolveState() == SS_SOLVED
        ? "The problem is solved already: clear_solutions() first to solve it again"
        : "The problem holds results of a search that can not be continued: clear_solutions() first to solve it again");

    // as the GUIs: the file says which pieces and which mode its disassemblies are for
    if (opts.rotationMoves && gt->getType() == gridType_c::GT_BRICKS && !puzzle_->getRotationModel()) {
      for (unsigned int i = 0; i < puzzle_->getNumberOfProblems(); i++)
        if (i != problem_idx)
          aboutToEditProblem(*puzzle_->getProblem(i));
      storeSolveRotationModel(*puzzle_, settings.rotation);
    }
    if (disassemble_)
      problem->noteSolveRotationMode(rotation_mode);

    // a search that is continued goes on counting
    if (problem->numAssembliesKnown()) {
      asm_count_ = problem->getNumAssemblies();
      sol_count_ = problem->getNumSolutions();
    }

    problemCollectorOptions_t copts;
    copts.disassemble   = disassemble_;
    copts.sortMethod    = problemCollectorOptions_t::SRT_UNSORT;
    copts.solutionLimit = store_limit;

    storing_ = std::make_unique<problemSolve_c>(*problem, std::move(opts), copts, /*keepAssembler=*/false);
    session_ = &storing_->session();
    if (!storing_->start()) {
      if (storing_->exception())
        throw std::runtime_error(storing_->exceptionMessage());
      throw std::runtime_error(std::string("Failed to start solver session: ") +
                               assembler_c::getErrorMessage(storing_->getErrorState()));
    }
  } catch (...) {
    endStoring(*problem);
    throw;
  }
}

SolutionIterator::~SolutionIterator() {
  try {
    stop();
  } catch (...) {
    // the results could not be stored; the problem stays editable
    if (storing_ && !finished_.load(std::memory_order_acquire))
      endStoring(*problem_);
  }
}

void SolutionIterator::finishStoring() {
  if (!storing_ || finished_.load(std::memory_order_acquire))
    return;
  storing_->finish();
  last_iterations_.store(session_->getIterations(), std::memory_order_relaxed);
  finished_.store(true, std::memory_order_release);
  endStoring(*problem_);
}

/* Ends in a problem whose search can be continued, as burrTxt2's: what the
 * threads still deliver is stored too, though nobody asked for it any more. */
void SolutionIterator::pauseStoring() {
  storing_->requestPause();
  while (!finished_.load(std::memory_order_acquire)) {
    std::unique_lock<std::mutex> lock(pop_mutex_, std::defer_lock);
    std::optional<solverResult_t> item;
    bool running;
    {
      py::gil_scoped_release release;
      lock.lock();
      running = session_->sessionState() == solverState_e::Running;
      item = session_->popFor(std::chrono::milliseconds(50));
    }
    if (finished_.load(std::memory_order_acquire))
      return;
    if (item)
      storing_->store(std::move(*item));
    else if (!running)
      finishStoring();
  }
}

unsigned long SolutionIterator::get_iterations() const {
  if (session_) {
    unsigned long cur = session_->getIterations();
    if (cur > 0)
      return cur;
  }
  return last_iterations_.load(std::memory_order_relaxed);
}

void SolutionIterator::stop() {
  stopped_.store(true, std::memory_order_release);
  if (storing_) {
    pauseStoring();
  } else if (session_) {
    // A stopped iterator yields nothing more, so the planner runs of the
    // disassemblies in progress are cut short.
    session_->stopPlanner();
    session_->abort();
    last_iterations_.store(session_->getIterations(), std::memory_order_relaxed);
  }
}

PySolution SolutionIterator::next() {
  while (true) {
    if (finished_.load(std::memory_order_acquire) ||
        stopped_.load(std::memory_order_acquire)) {
      throw py::stop_iteration();
    }

    std::unique_lock<std::mutex> lock(pop_mutex_, std::defer_lock);
    std::optional<solverResult_t> item;
    {
      py::gil_scoped_release release;
      lock.lock();
      item = session_->popFor(std::chrono::milliseconds(50));
    }

    if (!item) {
      // a signal handler may call stop(), which takes the mutex
      lock.unlock();
      if (PyErr_CheckSignals() != 0) {
        py::error_already_set interrupt;
        stop();
        throw interrupt;
      }

      const solverState_e st = session_->sessionState();
      if (st == solverState_e::Running) {
        continue;
      }

      // One final non-blocking pop in case an item arrived right before
      // the session transitioned out of Running.
      {
        py::gil_scoped_release release;
        lock.lock();
      }
      if (finished_.load(std::memory_order_acquire))
        throw py::stop_iteration();
      item = session_->popFor(std::chrono::milliseconds(0));
      if (!item) {
        session_->join();
        finishStoring();
        last_iterations_.store(session_->getIterations(), std::memory_order_relaxed);
        finished_.store(true, std::memory_order_release);

        if (st == solverState_e::Error) {
          if (session_->exception())
            throw std::runtime_error(session_->exceptionMessage());
          if (session_->currentAction() == solverSession_c::ACT_ASSERT) {
            const auto & ex = session_->getAssertException();
            throw std::runtime_error(ex.expr ? ex.expr : "Internal solver assertion");
          }
          auto info = session_->runInfo();
          const assembler_c::errState err = info ? info->error : assembler_c::ERR_NONE;
          if (err == assembler_c::ERR_PUZZLE_UNHANDABLE)
            throw std::runtime_error("Failed to create assembler for problem");
          std::string msg = std::string("Matrix creation error in assembler: ") +
                            assembler_c::getErrorMessage(err);
          throw std::runtime_error(msg);
        }

        throw py::stop_iteration();
      }
    }

    const bool stopped = stopped_.load(std::memory_order_acquire);
    if (stopped && !storing_)
      throw py::stop_iteration();

    asm_count_++;
    // a single piece is a solution without moves, as problemCollector_c counts it
    const bool solved = !disassemble_ || item->separation || item->assembly->placementCount() <= 1;
    PySolution sol;
    if (solved) {
      if (disassemble_)
        sol_count_++;
      sol = makePySolution(*item->assembly, item->separation.get(), asm_count_, disassemble_ ? sol_count_ : asm_count_);
    }

    if (storing_)
      storing_->store(std::move(*item));

    if (stopped)
      throw py::stop_iteration();
    if (solved)
      return sol;

    // An assembly that does not come apart: on to the next result. These can
    // keep coming for a long time, so a signal is looked for here too.
    lock.unlock();
    if (PyErr_CheckSignals() != 0) {
      py::error_already_set interrupt;
      stop();
      throw interrupt;
    }
  }
}
