#include "py_solution_iterator.h"

#include "lib/puzzle.h"
#include "lib/problem.h"
#include "lib/assembler.h"
#include "lib/assembly.h"
#include "lib/disassembler.h"
#include "lib/disassembler_0.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/rotationtables.h"
#include "lib/voxel.h"

#include <pybind11/pybind11.h>
#include <chrono>
#include <stdexcept>

namespace py = pybind11;

SolutionIterator::SolutionIterator(std::shared_ptr<puzzle_c> puz,
                                   unsigned int problem_idx,
                                   bool disassemble,
                                   bool reduce,
                                   unsigned int threads,
                                   rotationMode_e rotation_mode)
  : puzzle(std::move(puz)),
    problem_idx(problem_idx),
    disassemble(disassemble),
    reduce(reduce)
{
  if (!puzzle) {
    throw std::invalid_argument("Puzzle pointer is null");
  }
  if (problem_idx >= puzzle->getNumberOfProblems()) {
    throw std::out_of_range("Problem index out of range");
  }

  // Resolve on the calling thread before spawning the worker so invalid or
  // renamed BURRTOOLS_* variables and out-of-range threads raise ValueError
  // immediately from solve() and std::getenv runs under the GIL.
  // threads=0 (the default) leaves the count to BURRTOOLS_THREADS, else every core.
  solverConfig_t config;
  if (threads > 0) {
    config.threads = threads;
  }
  config.rotation.mode = rotation_mode;
  settings = config.resolve();

  // A solve that turns pieces stores the play and bevel it checks them for,
  // as every front end does: before the worker, which reads them.
  problem_c & problem = *puzzle->getProblem(problem_idx);
  if (disassemble && settings.rotation.mode != ROTATION_OFF &&
      problem.getPuzzle().getGridType()->getType() == gridType_c::GT_BRICKS)
    storeSolveRotationModel(problem, settings.rotation);

  worker_thread = std::jthread([this](std::stop_token st) { worker_run(st); });
}

SolutionIterator::~SolutionIterator() {
  stop();
}

unsigned long SolutionIterator::get_iterations() const {
  assembler_c * a = active_assm.load(std::memory_order_acquire);
  if (a) {
    return a->getIterations();
  }
  return iterations.load(std::memory_order_relaxed);
}

void SolutionIterator::stop() {
  // Idempotent: wakes any token-aware wait (push_item) via the registered
  // stop callback, even if the worker is blocked with a full queue.
  worker_thread.request_stop();
  assembler_c * a = active_assm.load(std::memory_order_acquire);
  if (a) {
    a->stop();
  }
  std::call_once(stop_join_once_, [this]() {
    if (worker_thread.joinable()) {
      worker_thread.join();
    }
  });
}

void SolutionIterator::push_item(QueueItem && item, std::stop_token st) {
  std::unique_lock<std::mutex> lock(queue_mutex);
  // Token-aware wait: request_stop() unblocks this natively, so dropping
  // the iterator can never strand the worker on a full queue.
  if (!cv_can_push.wait(lock, st, [this]() {
        return queue.size() < MAX_QUEUE_SIZE;
      })) {
    return;
  }
  if (st.stop_requested()) {
    return;
  }
  queue.push_back(std::move(item));
  cv_can_pop.notify_one();
}

PySolution SolutionIterator::next() {
  while (true) {
    {
      std::unique_lock<std::mutex> lock(queue_mutex);
      if (!queue.empty()) {
        QueueItem item = std::move(queue.front());
        queue.pop_front();
        cv_can_push.notify_one();

        if (item.type == QueueItem::ITEM_SOLUTION) {
          return item.solution;
        } else if (item.type == QueueItem::ITEM_FINISHED) {
          finished.store(true);
          throw py::stop_iteration();
        } else {
          finished.store(true);
          throw std::runtime_error(item.error_message);
        }
      }

      if (finished.load()) {
        throw py::stop_iteration();
      }
      // The stop_source outlives the join, so this stays true after stop()
      // even once the thread is reaped (unlike the jthread's own token).
      if (worker_thread.get_stop_source().stop_requested()) {
        throw py::stop_iteration();
      }

      {
        py::gil_scoped_release release;
        cv_can_pop.wait_for(lock, std::chrono::milliseconds(50));
      }
    }

    if (PyErr_CheckSignals() != 0) {
      stop();
      throw py::error_already_set();
    }
  }
}

void SolutionIterator::worker_run(std::stop_token st) {
  try {
    if (st.stop_requested()) {
      return;
    }

    problem_c * problem = puzzle->getProblem(problem_idx);
    const gridType_c * gt = problem->getPuzzle().getGridType();

    // Every front end normalises shape hotspots before solving (burrTxt,
    // burrTxt2 and the GUI all call initHotspot() on every
    // shape): hotspot coordinates feed placement output, and a stored
    // non-canonical hotspot would make this path disagree with the rest.
    // This must stay a normalisation, not a cache prewarm -- the assemblers
    // already prewarm shared caches themselves before spawning workers.
    for (unsigned int i = 0; i < puzzle->getNumberOfShapes(); i++) {
      puzzle->getShape(i)->initHotspot();
    }

    assm = gt->findAssembler(*problem, settings);
    if (!assm) {
      push_item(QueueItem{QueueItem::ITEM_ERROR, {}, "Failed to create assembler for problem"}, st);
      return;
    }

    active_assm.store(assm.get(), std::memory_order_release);
    if (st.stop_requested()) {
      assm->stop();
      active_assm.store(nullptr, std::memory_order_release);
      return;
    }

    assembler_c::errState err = assm->createMatrix(false);
    if (err != assembler_c::ERR_NONE) {
      active_assm.store(nullptr, std::memory_order_release);
      std::string msg = std::string("Matrix creation error in assembler: ") + assembler_c::getErrorMessage(err);
      push_item(QueueItem{QueueItem::ITEM_ERROR, {}, msg}, st);
      return;
    }

    if (st.stop_requested()) {
      active_assm.store(nullptr, std::memory_order_release);
      return;
    }

    if (reduce) {
      assm->reduce();
    }

    if (st.stop_requested()) {
      active_assm.store(nullptr, std::memory_order_release);
      return;
    }

    std::shared_ptr<rotationContext_c> rotation;
    if (disassemble && (gt->getCapabilities() & gridType_c::CAP_DISASSEMBLE)) {
      // Rotation tables are shared and kept between solves (see
      // sharedRotationTables), so solving designs of one size in sequence
      // builds them once.
      // ROTATION_OFF gives no context
      rotation = rotationContextFor(*problem, settings.rotation);
      disasm = std::make_unique<disassembler_0_c>(*problem, settings, rotation);
    }
    // A stopped iterator yields nothing more (push_item drops it), so the
    // planner runs of the disassembly in progress are cut short.
    std::stop_callback stopPlanner(st, [rotation]() {
      if (rotation)
        rotation->stop();
    });

    unsigned int asm_count{0};
    unsigned int sol_count{0};

    assm->assemble([&](std::unique_ptr<assembly_c> a) -> bool {
      if (st.stop_requested()) {
        return false;
      }

      asm_count++;

      PySolution sol;
      sol.assembly_number = asm_count;
      sol.has_disassembly = false;
      sol.total_moves = 0;
      sol.level = 0;

      for (unsigned int i = 0; i < a->placementCount(); i++) {
        PyPlacement p;
        p.piece_id = i;
        p.is_placed = a->isPlaced(i);
        if (p.is_placed) {
          p.x = a->getX(i);
          p.y = a->getY(i);
          p.z = a->getZ(i);
          p.transformation = a->getTransformation(i);
        } else {
          p.x = p.y = p.z = 0;
          p.transformation = 0xff;
        }
        sol.placements.push_back(p);
      }

      if (disassemble && disasm) {
        auto da = disasm->disassemble(a.get());
        if (da) {
          sol_count++;
          sol.solution_number = sol_count;
          sol.has_disassembly = true;
          sol.total_moves = da->sumMoves();
          sol.level = da->getMoves();
          sol.moves_text = da->movesText();
        } else {
          return !st.stop_requested();
        }
      } else {
        sol.solution_number = asm_count;
      }

      push_item(QueueItem{QueueItem::ITEM_SOLUTION, std::move(sol), ""}, st);
      return !st.stop_requested();
    });

    iterations.store(assm->getIterations(), std::memory_order_relaxed);
    active_assm.store(nullptr, std::memory_order_release);

    push_item(QueueItem{QueueItem::ITEM_FINISHED, {}, ""}, st);
  } catch (const std::exception & e) {
    active_assm.store(nullptr, std::memory_order_release);
    push_item(QueueItem{QueueItem::ITEM_ERROR, {}, e.what()}, st);
  } catch (...) {
    active_assm.store(nullptr, std::memory_order_release);
    push_item(QueueItem{QueueItem::ITEM_ERROR, {}, "Unknown C++ exception occurred during solving"}, st);
  }
}
