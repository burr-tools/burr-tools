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
#ifndef __DISASSEMBLER_POOL_H__
#define __DISASSEMBLER_POOL_H__

class assembly_c;
class separation_c;
struct solverSpec_t;
class disassembler_0_c;
class ThreadBudget;

class rotationContext_c;

#include "solver_config.h"

#include <vector>
#include <thread>
#include <stop_token>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <map>
#include <set>
#include <memory>
#include <functional>
#include <atomic>
#include <exception>

/**
 * Thread pool for concurrent disassembly of independent puzzle assemblies
 * with ordered merging.
 *
 * Assemblies found by the assembler are independent. This pool distributes
 * disassembly jobs across N worker threads, each owning a private disassembler_0_c
 * instance. A dedicated merger thread orders completed results by sequence number
 * before invoking the user callback, preserving strict deterministic solution ordering.
 * [SPEC-DIS-1, model-checked in spec/DisasmPool.tla]
 */
class disassemblerPool_c {
public:
  using ResultCallback = std::function<void(uint64_t seqNo, std::unique_ptr<assembly_c> a, std::unique_ptr<separation_c> s)>;

  /** settings: the workers (threads, 0 = the hardware concurrency),
   *  inline disassembly (disassemblerPool) and the workers' kernels.
   *  rotationContext: rotation moves are considered iff given; every
   *  worker's disassembler shares it. */
  disassemblerPool_c(
    std::shared_ptr<const solverSpec_t> puzzle,
    const solverSettings_t & settings,
    ResultCallback on_result,
    std::shared_ptr<rotationContext_c> rotationContext = nullptr
  );

  /** The rotation context the workers use, nullptr when rotation moves are off. */
  rotationContext_c * getRotationContext() const { return rotationContext.get(); }

  ~disassemblerPool_c();

  /** Submit an assembly to be disassembled. May block if queue reaches capacity (backpressure).
   * Returns false (and salvages the assembly, see below) instead of
   * enqueueing when the pool no longer accepts work (stop/abort/finish).
   * Every assembly is therefore either enqueued or salvaged, never lost.
   * [SPEC-DIS-5, model-checked in spec/DisasmPool.tla]
   */
  bool submit(std::unique_ptr<assembly_c> a);

  /** Attach the shared thread budget (nullable). Set before workers need it;
   * with none set, pickup runs uncapped exactly as without any budget. */
  void setBudget(ThreadBudget *budget) { budget_ = budget; }

  bool isInline() const { return is_inline; }
  unsigned int threadCount() const { return num_threads; }

  /** Wait for all pending assemblies to be disassembled and merged. */
  void finish();

  /** Immediately cancel and discard any pending work. */
  void abort();

  /** Signal pool to stop accepting work and wake any blocked submitters
   * and idle-parked workers. Unlike abort(), already-filed results are
   * still delivered. Queued (never-started) assemblies are moved to the
   * salvage store instead of being disassembled, so stop returns promptly
   * instead of draining the backlog; so are the in-flight jobs, whose
   * disassemblers give up at their next node (disassembler_a_c::setStop):
   * with turns, one job can run the planner for minutes. A job the stop
   * reached is salvaged even when it ended on its own, as a planner run cut
   * short (rotationContext_c::stop) can make it end wrongly. The caller
   * moves the salvage to the problem after finish(), which re-submits it on
   * the next run -- required for pause/continue correctness, because the
   * assembler never finds them again: its resume holds only territory it
   * had not searched yet. Teardown still completes via finish()/abort().
   */
  void requestStop();

  /** Move salvaged (never-disassembled) assemblies out of the pool, in
   * submit order. Called after finish(); normally empty.
   * [SPEC-DIS-6, model-checked in spec/DisasmPool.tla] */
  std::vector<std::unique_ptr<assembly_c>> takeSalvaged();

  bool isAborted() const { return aborted.load(std::memory_order_relaxed); }
  bool isStopRequested() const { return stop_requested.load(std::memory_order_relaxed); }

  /* Progress instrumentation. Counts are monotone; the cost is the summed
   * wall time of completed disassembly tasks across all pool workers, used
   * to weight disassembly against assembly in progressModel_c.
   */
  uint64_t submittedCount(void) const {
    return next_submit_seq.load(std::memory_order_relaxed);
  }
  uint64_t completedCount(void) const {
    return completed_count.load(std::memory_order_relaxed);
  }
  double accumulatedCostSeconds(void) const {
    return cost_seconds.load(std::memory_order_relaxed);
  }

private:
  struct Task {
    uint64_t seqNo = 0;
    std::unique_ptr<assembly_c> assembly;
  };

  struct Result {
    std::unique_ptr<assembly_c> assembly;
    std::unique_ptr<separation_c> separation;
  };

  std::shared_ptr<const solverSpec_t> puzzle;
  const solverSettings_t settings;
  unsigned int num_threads;
  ResultCallback on_result;
  /* shared by all workers; thread-safe */
  std::shared_ptr<rotationContext_c> rotationContext;

  std::atomic<bool> aborted{false};
  std::atomic<bool> finished{false};
  std::atomic<bool> stop_requested{false};
  bool is_inline = false;
  std::mutex inline_mutex;
  std::unique_ptr<disassembler_0_c> inline_dis;

  std::atomic<uint64_t> next_submit_seq{0};
  std::atomic<uint64_t> next_merge_seq{0};

  std::atomic<uint64_t> completed_count{0};
  std::atomic<double> cost_seconds{0.0};

  std::mutex lifecycle_mutex;

  std::mutex queue_mutex;
  std::condition_variable_any cv_worker;
  std::condition_variable_any cv_producer;
  std::queue<Task> work_queue;
  // Assemblies discarded by requestStop() before any worker started them,
  // in submit order. Guarded by queue_mutex. Moved to the problem after
  // finish() and re-submitted on the next run (see requestStop()).
  std::vector<std::unique_ptr<assembly_c>> salvaged_;
  // In-flight jobs the stop reached (see requestStop()), by sequence
  // number: their sequence numbers come before every queued one, so
  // takeSalvaged() hands them out first. Guarded by queue_mutex.
  std::map<uint64_t, std::unique_ptr<assembly_c>> salvagedInFlight_;
  // Bounded buffers (SPEC-DIS-2/3/4, model-checked in spec/DisasmPool.tla):
  // the submit window (queue + reorder) is what guarantees a filing
  // worker always finds a reorder slot.
  size_t max_queue_size{64};
  size_t max_reorder_size{64};
  // Shared cap on working threads (see the concurrency architecture note
  // in thread_budget.h); null = uncapped.
  // Set once before workers need it; workers only ever read it.
  ThreadBudget *budget_{nullptr};

  std::mutex result_mutex;
  std::condition_variable_any cv_merger;
  std::condition_variable_any cv_reorder;
  std::map<uint64_t, Result> reorder_buffer;
  // Submit sequence numbers discarded by requestStop(): assigned, queued,
  // then salvaged before any worker filed them. The merger skips these
  // instead of waiting for results that will never arrive. Guarded by
  // result_mutex.
  std::set<uint64_t> dropped_;

  std::mutex exception_mutex;
  std::exception_ptr worker_exception;

  std::vector<std::jthread> workers;
  std::jthread merger;

  void worker_loop(std::stop_token st);
  void merger_loop(std::stop_token st);
  void check_exception();
};

#endif // __DISASSEMBLER_POOL_H__
