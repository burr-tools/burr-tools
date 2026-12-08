#pragma once

#include "py_solution.h"
#include "lib/rotationtables.h"
#include "lib/solver_config.h"

#include <atomic>
#include <memory>
#include <mutex>

class problem_c;
class problemSolve_c;
class puzzle_c;
class solverSession_c;
struct solverResult_t;

/* Streaming, one-shot solver for the Python bindings, backed by
 * solverSession_c: disassembly runs in parallel across the pool and results
 * stream out of the bounded pull queue as soon as they finish, in no
 * particular order.
 */
class SolutionIterator {
public:
  SolutionIterator(std::shared_ptr<puzzle_c> puz,
                   unsigned int problem_idx,
                   bool disassemble = true,
                   bool reduce = false,
                   unsigned int threads = 0,
                   rotationMode_e rotation_mode = ROTATION_OFF,
                   bool store = false,
                   unsigned int store_limit = 0);
  ~SolutionIterator();

  SolutionIterator* iter() { return this; }
  PySolution next();

  void stop();
  unsigned long get_iterations() const;
  bool is_finished() const { return finished_.load(std::memory_order_acquire); }

private:
  std::shared_ptr<puzzle_c> puzzle_;
  problem_c * problem_{nullptr};

  /* with store the session is storing_'s, else it is own_ */
  std::unique_ptr<problemSolve_c> storing_;
  std::unique_ptr<solverSession_c> own_;
  solverSession_c * session_{nullptr};

  /* From popping a result to storing it, so that stop() on another thread
   * does not write the outcome in between. Never waited for with the GIL
   * held: the owner may need the GIL to go on. */
  std::mutex pop_mutex_;

  /* store: the outcome into the problem, which can be edited again */
  void finishStoring();
  void pauseStoring();

  bool disassemble_{false};
  unsigned int asm_count_{0};
  unsigned int sol_count_{0};
  std::atomic<bool> finished_{false};
  std::atomic<bool> stopped_{false};
  std::atomic<unsigned long> last_iterations_{0};
};
