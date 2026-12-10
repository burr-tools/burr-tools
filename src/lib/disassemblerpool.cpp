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
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "disassemblerpool.h"
#include "thread_budget.h"
#include "disassembler_0.h"
#include "assembly.h"
#include "disassembly.h"
#include "solver/solverspec.h"
#include "gridtype.h"
#include "assembler.h"
#include "movementcache.h"

#include <chrono>
#include <algorithm>

disassemblerPool_c::disassemblerPool_c(
  std::shared_ptr<const solverSpec_t> puz,
  const solverSettings_t & s,
  ResultCallback cb,
  std::shared_ptr<rotationContext_c> rotations
) : puzzle(std::move(puz)),
    settings(s),
    num_threads(s.threads),
    on_result(std::move(cb)),
    rotationContext(std::move(rotations))
{
  // Pre-warm lazy caches on the constructor thread before any worker threads start.
  // gridType_c::getSymmetries() lazily initializes a mutable pointer without internal locks.
  if (puzzle->getGridType()) {
    puzzle->getGridType()->getSymmetries();
  }
  /* The same for the shapes' lazy caches, which every worker's disassembler
   * reads. The assembler warms the shapes of its own spec; this pool may
   * have another (a continued search keeps the assembler of its first run). */
  if (puzzle->resultValid())
    assembler_c::prewarmSharedShapeCaches(*puzzle);

  /* One movement cache for all workers: each worker's own held the same
   * entries again, the larger part of a disassembling run's memory. */
  if (settings.sharedMovementCache && puzzle->getGridType())
    movementCache = std::shared_ptr<movementCache_c>(puzzle->getGridType()->getMovementCache(puzzle));

  if (!settings.disassemblerPool) {
    is_inline = true;
    inline_dis = std::make_unique<disassembler_0_c>(puzzle, settings, rotationContext, movementCache);
    inline_dis->setStop(&stop_requested);
    return;
  }

  if (num_threads == 0) {
    num_threads = std::thread::hardware_concurrency();
    if (num_threads == 0) num_threads = 1;
  }

  // Sanity cap on worker threads to avoid resource exhaustion
  num_threads = std::min(num_threads, 256u);
  max_queue_size = std::max<size_t>(64, num_threads);

  // Throttling: submitters pace via the bounded queue, workers via shared
  // budget tokens (see the concurrency architecture note in thread_budget.h).

  if (num_threads == 1) {
    is_inline = true;
    inline_dis = std::make_unique<disassembler_0_c>(puzzle, settings, rotationContext, movementCache);
    inline_dis->setStop(&stop_requested);
    return;
  }

  // Start worker threads
  workers.reserve(num_threads);
  for (unsigned int i = 0; i < num_threads; ++i) {
    workers.emplace_back([this](std::stop_token st) { worker_loop(st); });
  }
}

disassemblerPool_c::~disassemblerPool_c() {
  abort();
}

void disassemblerPool_c::check_exception() {
  std::lock_guard<std::mutex> lock(exception_mutex);
  if (worker_exception) {
    std::exception_ptr ex = worker_exception;
    worker_exception = nullptr;
    std::rethrow_exception(ex);
  }
}

// Salvage helper: the assembly was not enqueued (terminal state), so keep
// it for re-submission on the next run instead of losing it. The caller
// must hold queue_mutex. No sequence number is assigned.
static void salvageAssembly(std::vector<std::unique_ptr<assembly_c>> &salvaged,
                            std::unique_ptr<assembly_c> a) {
  if (a)
    salvaged.push_back(std::move(a));
}

bool disassemblerPool_c::submit(std::unique_ptr<assembly_c> a) {
  if (is_inline) {
    if (aborted.load(std::memory_order_relaxed) || finished.load(std::memory_order_relaxed) ||
        stop_requested.load(std::memory_order_relaxed)) {
      std::lock_guard<std::mutex> qlock(queue_mutex);
      salvageAssembly(salvaged_, std::move(a));
      return false;
    }
    std::lock_guard<std::mutex> lock(inline_mutex);
    uint64_t seq = next_submit_seq++;
    std::unique_ptr<separation_c> s;
    if (a && a->placementCount() > 1) {
      auto t0 = std::chrono::steady_clock::now();
      s = inline_dis->disassemble(a.get());
      double secs = std::chrono::duration<double>(
          std::chrono::steady_clock::now() - t0).count();
      cost_seconds.fetch_add(secs, std::memory_order_relaxed);
    }
    // the stop reached it: given up, or perhaps wrong (requestStop())
    if (stop_requested.load(std::memory_order_acquire) || (rotationContext && rotationContext->stopping())) {
      std::lock_guard<std::mutex> qlock(queue_mutex);
      salvageAssembly(salvaged_, std::move(a));
      return false;
    }
    completed_count.fetch_add(1, std::memory_order_relaxed);
    if (on_result) {
      on_result(seq, std::move(a), std::move(s));
    }
    return true;
  }

  std::unique_lock<std::mutex> lock(queue_mutex);
  auto terminal = [this]() {
    return aborted.load(std::memory_order_relaxed) ||
           finished.load(std::memory_order_relaxed) ||
           stop_requested.load(std::memory_order_relaxed);
  };
  // Re-check under the lock: requestStop() sets the flag and then salvages
  // the queue under this same mutex, so anything submitted after that point
  // must not land in the queue behind the salvage.
  if (terminal()) {
    salvageAssembly(salvaged_, std::move(a));
    return false;
  }
  auto hasSpace = [this]() { return work_queue.size() < max_queue_size; };

  // Wait for queue space WITHOUT holding our search token: the drain we wait
  // for runs on tokens, so waiting while holding one could deadlock (all
  // tokens held by queue-blocked submitters, none left to drain with).
  // Only threads that actually hold a token yield it here (hadToken): a
  // token-free submitter must not acquire one it never had, or the token
  // would leak (available_ permanently decreases).
  const bool hadToken = (budget_ != nullptr) && ThreadBudget::holdsHere(budget_);
  while (!hasSpace() && !terminal()) {
    if (hadToken)
      budget_->release();
    cv_producer.wait(lock, [&]() { return hasSpace() || terminal(); });
    if (terminal()) {
      salvageAssembly(salvaged_, std::move(a));
      return false;
    }
    // Drop queue_mutex across the budget wait (the pop_task pattern):
    // holding it would serialize every other submitter and every
    // disassembler pickup behind this wait. terminal() reads atomics only,
    // so it is safe unlocked; the loop re-checks everything after re-lock.
    if (hadToken) {
      lock.unlock();
      bool got = budget_->acquire([&]() { return terminal(); });
      lock.lock();
      if (!got) {
        salvageAssembly(salvaged_, std::move(a));
        return false;
      }
    }
  }

  if (terminal()) {
    salvageAssembly(salvaged_, std::move(a));
    return false;
  }

  uint64_t seq = next_submit_seq++;
  work_queue.push(Task{seq, std::move(a)});
  cv_worker.notify_one();
  return true;
}

void disassemblerPool_c::worker_loop(std::stop_token st) {
  try {
    disassembler_0_c dis(puzzle, settings, rotationContext, movementCache);
    // a pause gives up the job in hand too (requestStop())
    dis.setStop(&stop_requested);

    while (!st.stop_requested()) {
      Task task;
      {
        std::unique_lock<std::mutex> lock(queue_mutex);
        bool ok = cv_worker.wait(lock, st, [this]() {
          return !work_queue.empty() || finished.load(std::memory_order_relaxed) || aborted.load(std::memory_order_relaxed);
        });

        if (!ok || st.stop_requested() || aborted.load(std::memory_order_relaxed))
          return;

        if (work_queue.empty()) {
          if (finished.load(std::memory_order_relaxed))
            return;
          continue;
        }

        task = std::move(work_queue.front());
        work_queue.pop();
        cv_producer.notify_one();
      }

      // Budget gate (see the concurrency architecture note in
      // thread_budget.h): hold one shared token across this
      // job so searching + disassembling threads never exceed the budget.
      // The checked-out job stays in hand across a park (no requeue churn:
      // requeueing would ping-pong the job through the queue while firing
      // spurious producer wakes that let submitters steal the freed token
      // back before any disassembler gets it). Terminal wakes requeue the
      // job and exit. Park WITHOUT finished/stop_requested in the
      // predicate: finish() and requestStop() both require workers to keep
      // draining (finish joins them first), so a parked pickup must persist
      // until it can proceed; only abort and jthread teardown exit here.
      if (budget_ != nullptr && !budget_->tryAcquire()) {
        bool got = budget_->acquire([this, st]() {
          return aborted.load(std::memory_order_relaxed) || st.stop_requested();
        }, st);
        if (!got) {
          std::lock_guard<std::mutex> qlock(queue_mutex);
          work_queue.push(std::move(task));
          return;
        }
      }

      std::unique_ptr<separation_c> sep;
      if (task.assembly && task.assembly->placementCount() > 1 && !st.stop_requested() && !aborted.load(std::memory_order_relaxed)) {
        auto t0 = std::chrono::steady_clock::now();
        sep = dis.disassemble(task.assembly.get());
        double secs = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - t0).count();
        cost_seconds.fetch_add(secs, std::memory_order_relaxed);
      }

      /* the stop reached this job: given up, or perhaps wrong, its planner
       * runs cut short. Salvaged for the next run (requestStop()) */
      if ((stop_requested.load(std::memory_order_acquire) || (rotationContext && rotationContext->stopping()))
          && !aborted.load(std::memory_order_relaxed)) {
        if (budget_ != nullptr)
          budget_->release();
        {
          std::lock_guard<std::mutex> qlock(queue_mutex);
          if (task.assembly)
            salvagedInFlight_.emplace(task.seqNo, std::move(task.assembly));
        }
        continue;
      }
      completed_count.fetch_add(1, std::memory_order_relaxed);

      // Job done: return the budget token (potentially waking a parked
      // assembler or disassembler) before delivering the result, so the
      // callback may block (a host's bounded result queue) without holding
      // one.
      if (budget_ != nullptr)
        budget_->release();

      if (!st.stop_requested() && !aborted.load(std::memory_order_relaxed) && on_result) {
        on_result(task.seqNo, std::move(task.assembly), std::move(sep));
      }
    }
  } catch (...) {
    {
      std::lock_guard<std::mutex> lock(exception_mutex);
      if (!worker_exception) {
        worker_exception = std::current_exception();
      }
    }
    aborted.store(true, std::memory_order_release);
    if (budget_ != nullptr) {
      budget_->release(); // drop any token held across the throwing job
      budget_->shutdown();
    }
    {
      std::lock_guard<std::mutex> qlock(queue_mutex);
      cv_worker.notify_all();
      cv_producer.notify_all();
    }
    return;
  }
}

void disassemblerPool_c::finish() {
  if (is_inline)
    return;

  std::lock_guard<std::mutex> lock(lifecycle_mutex);
  if (finished.load(std::memory_order_relaxed)) {
    check_exception();
    return;
  }

  if (aborted.load(std::memory_order_relaxed)) {
    for (auto &w : workers) {
      if (w.joinable() && w.get_id() != std::this_thread::get_id())
        w.join();
    }
    workers.clear();
    check_exception();
    return;
  }

  {
    std::lock_guard<std::mutex> qlock(queue_mutex);
    finished.store(true, std::memory_order_release);
    cv_worker.notify_all();
  }

  for (auto &w : workers) {
    if (w.joinable())
      w.join();
  }
  workers.clear();

  check_exception();
}

void disassemblerPool_c::requestStop() {
  stop_requested.store(true, std::memory_order_release);
  if (is_inline)
    return;

  // Stop means stop: queued (never-started) assemblies are moved to the
  // salvage store instead of being disassembled, so stop returns promptly
  // instead of draining the backlog. In-flight jobs see stop_requested,
  // give up and are salvaged by their workers (worker_loop); the drain
  // below holds queue_mutex throughout, so every job in flight comes before
  // every queued one (takeSalvaged(), SPEC-DIS-6). The caller
  // moves the salvage to the problem after finish(), which re-submits it on
  // the next run -- without that the dropped assemblies would be lost on
  // pause/continue: the assembler's resume never re-walks the territory
  // they were found in.
  {
    std::lock_guard<std::mutex> qlock(queue_mutex);
    while (!work_queue.empty()) {
      salvaged_.push_back(std::move(work_queue.front().assembly));
      work_queue.pop();
    }
    // Wake idle-parked workers too: their predicate does not observe
    // stop_requested, so without this they would sleep until finish()/abort().
    // Harmless: with an empty queue and no terminal flag they re-wait.
    cv_worker.notify_all();
    cv_producer.notify_all();
  }
  if (budget_ != nullptr)
    budget_->notify();
}

std::vector<std::unique_ptr<assembly_c>> disassemblerPool_c::takeSalvaged() {
  std::lock_guard<std::mutex> qlock(queue_mutex);
  // in submit order: the jobs in flight came before every queued one
  std::vector<std::unique_ptr<assembly_c>> out;
  out.reserve(salvagedInFlight_.size() + salvaged_.size());
  for (auto & [seq, a] : salvagedInFlight_)
    out.push_back(std::move(a));
  salvagedInFlight_.clear();
  for (auto & a : salvaged_)
    out.push_back(std::move(a));
  salvaged_.clear();
  return out;
}

void disassemblerPool_c::abort() {
  if (is_inline)
    return;

  std::lock_guard<std::mutex> lock(lifecycle_mutex);
  aborted.store(true, std::memory_order_release);

  for (auto &w : workers) {
    w.request_stop();
  }

  {
    std::lock_guard<std::mutex> qlock(queue_mutex);
    while (!work_queue.empty()) work_queue.pop();
    salvaged_.clear();
    salvagedInFlight_.clear();
    cv_worker.notify_all();
    cv_producer.notify_all();
  }
  if (budget_ != nullptr)
    budget_->shutdown();

  for (auto &w : workers) {
    if (w.joinable() && w.get_id() != std::this_thread::get_id())
      w.join();
  }
  workers.clear();
}
