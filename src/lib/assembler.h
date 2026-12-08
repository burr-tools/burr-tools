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
#ifndef __ASSEMBLER_H__
#define __ASSEMBLER_H__

/** \file assembler.h
 * contains the classes used for the assembler
 */

#include "solver_config.h"
#include "solver/shape.h"
#include "symmetries.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <mutex>
#include <atomic>
#include <memory>
#include <functional>
#include <stop_token>
#include <string>
#include <utility>

class voxel_c;
class assembly_c;
class gridType_c;
struct solverSpec_t;
class ThreadBudget;

/* Whether a stopped parallel run with a drained remainder must complete
 * instead of interrupting: a stop that lands after the pool fully drained
 * (every task counted, nothing left queued) means the search genuinely
 * finished. Saving that empty remainder as interrupted would make a
 * continue regenerate and re-search everything from scratch, or refuse the
 * restore.
 *
 * Shared by the drain sites of assembler_1's engines so the condition cannot silently diverge between
 * engines; its truth table is unit-tested directly.
 *
 * Note this is protocol-shape neutral (task requeue/drain/finish pairing
 * is unchanged), so spec/ needs no update for it.
 */
inline bool drainedPoolComplete(bool stopped, size_t drainedTasks,
                                size_t totalTasks, size_t completedTasks) {
  return stopped && drainedTasks == 0 && totalTasks > 0 &&
         completedTasks >= totalTasks;
}

/* The finished part of a search, done of total progress units, as getFinished()
 * reports it. 1 means finished, and a stopped search that says so is never
 * continued, so it is 1 only when really everything is done: a float would
 * round up to it as soon as less than 1/2^25 of the work is open. */
inline float finishedFraction(double done, size_t total) {
  if (total == 0) return 0.0f;
  if (done >= static_cast<double>(total)) return 1.0f;
  return std::min(static_cast<float>(done / static_cast<double>(total)), std::nextafter(1.0f, 0.0f));
}

/**
 * Helper for the assembler preparation step: enumerates all valid lattice
 * placements of a rotated shape_c inside a result shape_c over (n, k) cell
 * addresses (B6, sections 5.2 and 5.3 of design/2026-11-19-ng-merge-plan.md).
 *
 * Indexes the result in tight lattice coordinates (n - nMin, k) with zero
 * oblique-box padding and buckets non-empty result cells by cell kind k, so
 * anchor matching visits only cells of the anchor's exact kind and needs no
 * onGrid() check. Falls back to sorted lookup if the lattice bounding box
 * exceeds the dense budget.
 */
class placementFinder_c {

public:

  placementFinder_c(const solverSpec_t & problem,
                    const gridType_c & grid,
                    const shape_c & resultShape,
                    const std::vector<unsigned int> & resCellCols);

  /**
   * Find every valid lattice translation dn of rotShape inside the result,
   * invoking emit(dn, cols) once per placement with the exact matrix column
   * numbers covered by rotShape's filled cells.
   */
  void find(const shape_c & rotShape,
            const std::function<void(BurrTools::Maths::Vector<int> dn, const std::vector<unsigned int> & cols)> & emit) const;

private:

  struct cellSlot_s {
    unsigned int col = 0;
    uint16_t color = 0;
    cellState_e state = cellState_e::Empty;
  };

  struct resCell_s {
    BurrTools::Maths::Vector<int> n{};
    long gridIdx = 0;
    unsigned int col = 0;
    uint16_t color = 0;
  };

  unsigned int kindCount_ = 1;
  BurrTools::Maths::Vector<int> nMin_{};
  BurrTools::Maths::Vector<int> nMax_{};
  long nx_ = 0, ny_ = 0, nz_ = 0;
  bool useDense_ = false;

  std::vector<cellSlot_s> grid_;               ///< tight (n - nMin, k) table when useDense_
  const shape_c * resShape_ = nullptr;         ///< fallback sorted lookup when !useDense_
  std::vector<unsigned int> resCols_;          ///< parallel to resShape_->cells()
  std::vector<std::vector<resCell_s>> byKind_; ///< non-empty result cells bucketed by kind k

  unsigned int colorTableWidth_ = 1;           ///< number of colours + 1
  std::vector<unsigned char> colorAllowed_;    ///< placementAllowed lookup table
};

/**
 * The callback class used to return found assemblies to the caller
 *
 * here we have a callback class, meaning a class that you give
 * as parameter to a function and this function finally calls the
 * method inside this class. I decided to use this approach because
 * inheritance doesn't allow to change the actions to be taken quickly
 */
class assembler_cb {

public:

  /* this function gets called once for every assembly
   * found by an assembler. It gets the found assembly
   * as parameter
   */
  virtual bool assembly(std::unique_ptr<assembly_c> a) = 0;

  /* Shared thread budget for the search (see the concurrency architecture
   * note in thread_budget.h). The parallel search paths ask the callback
   * for it to cap searching + disassembling threads; null (default) means
   * uncapped.
   */
  virtual ThreadBudget *threadBudget() { return nullptr; }

  virtual ~assembler_cb(void) {}
};

/**
 * The assembler.
 *
 * As the assembly could be done using different routines we provide an
 * general interface to the assemblers using this abstract base class.
 *
 * But all must provide the same interface: as describes here. All must
 * use the callback for each found assembly.
 */
class assembler_c {

public:

  /// the possible error conditions that can be found while preparing the puzzle
  typedef enum {
    ERR_NONE,                    ///< no error
    ERR_TOO_MANY_UNITS,          ///< pieces contain too many units
    ERR_TOO_FEW_UNITS,           ///< pieces contain too few units
    ERR_CAN_NOT_PLACE,           ///< one piece has not placement
    ERR_CAN_NOT_RESTORE_VERSION, ///< happens on restore, when the versions of the saved information mismatches
    ERR_CAN_NOT_RESTORE_SYNTAX,  ///< happens on restore, when the information seems wrong
    ERR_CAN_NOT_RESTORE_INTERRUPTED, ///< happens on restore, when the saved search was a parallel one that got interrupted and is therefore not resumable
    ERR_CAN_NOT_START,           ///< happens when solving is started on a problem that is not startable (already solved or invalidated); reset it first
    ERR_PUZZLE_UNHANDABLE        ///< the puzzle contains definitions that can not be (like ranges, multipieces, ...)
  } errState;

  static const char * getErrorMessage(errState err) {
    switch (err) {
      case ERR_NONE: return "No error";
      case ERR_TOO_MANY_UNITS: return "Pieces contain too many units";
      case ERR_TOO_FEW_UNITS: return "Pieces contain too few units";
      case ERR_CAN_NOT_PLACE: return "A piece cannot be placed in the target shape";
      case ERR_CAN_NOT_RESTORE_VERSION: return "Impossible to restore saved state: internal format changed";
      case ERR_CAN_NOT_RESTORE_SYNTAX: return "Impossible to restore saved state: corrupt data";
      case ERR_CAN_NOT_RESTORE_INTERRUPTED: return "The saved search was running on several cores when it was stopped, which can not be continued; it has been reset and must be started again";
      case ERR_CAN_NOT_START: return "The problem can not be started in its current state; reset it and start again";
      case ERR_PUZZLE_UNHANDABLE: return "Puzzle contains unhandable definitions";
      default: return "Unknown error";
    }
  }

  /**
   * initialisation, only the things that can be done quickly are done here;
   * settings: what the engines run with, fixed for the assembler's life
   * except for the thread count (setNumThreads)
   */
  explicit assembler_c(const solverSettings_t & s) : settings(s) {
    settings.threads = std::min(s.threads, MAX_THREADS);
  }

  virtual ~assembler_c(void) { }

  /**
   * the part of the initialisation that may take a while.
   * mirror and rotation duplicates are always removed.
   */
  virtual errState createMatrix(bool /*complete*/);

  /**
   * when createMatrix returns an error you can call this function to
   * find out which piece is involved, or other additional information
   */
  virtual int getErrorsParam(void) { return 0; }

  /**
   * Try to optimise piece placement.
   * the function tries to remove possible piece placements by checking if, after
   * the piece has been placed somewhere, that all the other pieces still can be
   * placed and all holes can still be filled.
   * if this is not the case then this placement can be removed
   *
   * it is not necessary for an assembler to implement this function
   */
  virtual void reduce(void) { }

  /**
   * Then running in an extra thread it is possible to find out which piece is worked on by reduce.
   * Because the reduce process can take a long time it is nice to
   * give some feedback to the user. With this function the user can
   * get a number to display with the information that the program is
   * currently reducing. The intended interpretation is that the program
   * is currently working on the piece with the returned number, but if
   * you want you can also return something else
   */
  virtual unsigned int getReducePiece(void) const { return 0; }

  /** start the assembly process.
   * it is intended that the assembly process runs in a different thread from
   * the controlling thread. When this is the case the controlling thread can
   * call stop to make the assembly thread stop working. It will then return
   * from this function but can be resumed any time
   */
  virtual void assemble(assembler_cb * /*callback*/) {}

  void assemble(std::function<bool(std::unique_ptr<assembly_c>)> callback_fn);

  /**
   * Set the number of worker threads for multi-threaded solving, 0 means
   * auto-detect. The one setting that may change between runs: a paused
   * search can be continued with another thread count; its engines stay.
   */
  /* clamped: the count reaches std::thread creation directly, and the value
   * from -t / BURRTOOLS_THREADS / Problem.solve(threads=...) is otherwise
   * unvalidated
   */
  void setNumThreads(unsigned int threads) { settings.threads = std::min(threads, MAX_THREADS); }

  /** The settings the engines run with (solver_config.h). */
  const solverSettings_t & getSettings(void) const { return settings; }

  /**
   * Get the configured number of threads (0 = auto-detect).
   */
  unsigned int getNumThreads(void) const { return settings.threads; }

  /**
   * How many worker threads the *next* assemble() call will actually run with.
   *
   * This is not the same question as the configured thread count. An assembler
   * that carries a partially searched state -- a resumed solve -- cannot start
   * its task generator from it and runs serially however many threads are
   * configured, and each engine has its own condition for that. Progress
   * reporting weighs the assembly phase in worker-seconds, so charging a serial
   * resume for N threads over-weights that phase by exactly N; callers
   * converting elapsed wall time into worker-seconds must ask here.
   *
   * The default is 1: a back end with no parallel path of its own runs on one
   * thread. Both engines that have one override this.
   */
  virtual unsigned int getRunThreads(void) const { return 1; }

  /**
   * this function returns a number reflecting the complexity of the
   * puzzle. This could be the number of placements tried, or
   * some other value
   */
  virtual unsigned long getIterations(void) { return 0; }

  /**
   * a function that returns the finished percentage in the range
   * between 0 and 1. It must be possible to call this function
   * while assemble is running
   */
  virtual float getFinished(void) const { return 0; }

  /** stops the assembly process sometimes in the near future. */
  virtual void stop(void);

  /** stop() that also holds for a run that has not begun yet: the next
   * beginRun() starts already stopped, until clearStickyStop(). For a
   * driver that decides "run or not" before assemble() refreshes the stop
   * source (solverSession_c): a stop landing between its check and
   * beginRun() would otherwise be lost with the replaced source. */
  void stopSticky(void) {
    std::lock_guard<std::mutex> lock(runStopMutex);
    stickyStop = true;
    runStop.request_stop();
  }
  void clearStickyStop(void) {
    std::lock_guard<std::mutex> lock(runStopMutex);
    stickyStop = false;
  }

  /** returns true, as soon as the process really has stopped */
  virtual bool stopped(void) const { return false; }

  /** Test hook: called on the assembling thread once a parallel run's
   * workers have joined, right before the run decides between "complete"
   * and "interrupted" (see drainedPoolComplete). Lets a test land a stop
   * exactly after the pool drained -- the one landing no timing-based stop
   * hits reliably. Null (the default) does nothing.
   */
  void setPoolDrainedHook(std::function<void()> hook) { poolDrainedHook = std::move(hook); }

  /** Test hook: called on the assembling thread once a parallel run has its
   * task list (generated or restored), right before its last stop check
   * ahead of seeding the pool. Lets a test land a stop in the window a
   * Stop pressed right after Continue hits only by timing. Null (the
   * default) does nothing.
   */
  void setPoolSeedHook(std::function<void()> hook) { poolSeedHook = std::move(hook); }

  /**
   * sets the position of the assembly process, so that it continues exactly
   * where it stood, when getPosition was called
   *
   * the function should only be called when assembly is not running it should be
   * called before calling assemble
   */
  virtual errState setPosition(const char * string, const char * version);

  /**
   * Serialise the current state of the assembler as (engine/version tag,
   * opaque state string) so a later assembler built for the same problem
   * can continue from here via setPosition(state.c_str(), engine.c_str()).
   * Must be called only while not assembling.
   */
  virtual std::pair<std::string, std::string> saveState(void) const;

  /* some more special information to find out possible piece placements */

  /* it is optional to support this interface. The user alsway has to first check
   * if the Supported function returns true, if not the functionality is not
   * supported
   */
  virtual bool getPiecePlacementSupported(void) const { return false; }

  /* return the number of placements for a given _PIECE_ not the shape */
  virtual unsigned int getPiecePlacementCount(unsigned int /*piece*/) const { return 0; }

  /* returns the placement of a piece (orientation, and position). Node gives a current position
   * inside some internal data structure, the new position is returned as return value, for initialisation
   * give 0 as node. Delta is the number of placements you want to go back of forward. So
   * node = getPiecePlacement(0, 10, ...) returns the 11-th placement of the given piece (1st plus 10 forward)
   */
  virtual unsigned int getPiecePlacement(unsigned int /*node*/, int /*delta*/,
      unsigned int /*piece*/, trans_t * /*ran*/, int * /*x*/, int * /*y*/, int * /*z*/) const { return 0; }


  /* About how many bytes the assembler holds: its matrix and search state.
   * A paused search kept for later (the redesigned GUI's undo history) is
   * counted by it. */
  virtual size_t memoryBytes(void) const { return sizeof(*this); }

  /* Populate the lazily-filled mutable caches on the shapes shared by every
   * worker, so that a parallel search only ever reads them.
   *
   * assembly_c::smallerRotationExists() -> assembly_c::transform() touches
   * voxel_c::getHotspot()/getBoundingBox() (the mutable BbHsCache) and
   * voxel_c::selfSymmetries() (the mutable symmetries member) on BOTH the
   * result shape and every part shape -- the part shapes via
   * normalizeTransformation(), which is selfSymmetries() underneath, and via
   * the hotspot/bounding-box fixup when a placement's orientation normalises
   * to a different transformation. All of those are unsynchronised
   * check-then-write, so first touch must happen on one thread.
   *
   * Call this from the master before spawning workers.
   */
  static void prewarmSharedShapeCaches(const solverSpec_t & problem);

  /* upper bound on worker threads. The count arrives from -t, from
   * BURRTOOLS_THREADS and from Problem.solve(threads=...), which
   * solverConfig_t::resolve() lets through up to 4096, and it is used
   * directly to size a thread vector.
   * constexpr (not const) so odr-use through std::min needs no out-of-line
   * definition -- without it, low-optimization builds (e.g. sanitizers)
   * fail to link.
   */
  static constexpr unsigned int MAX_THREADS = 256;

protected:
  /* from the constructor: the engines read their toggles from here, never
   * from the environment; threads (setNumThreads) is the only field that
   * changes, getSettings() reads them */
  solverSettings_t settings;

public:

  /* Coarse progress, shared by both engines: one cancellation and progress
   * contract is easier to keep correct than two.
   */

  /* number of top level tasks the parallel search split itself into, and how
   * many have finished. totalTasks == 0 means "not running in parallel", which
   * is what makes getFinished() fall back to the per engine estimate.
   */
  std::atomic<size_t> totalTasks{0};
  std::atomic<size_t> completedTasks{0};

  // see setPoolDrainedHook()
  std::function<void()> poolDrainedHook;
  void runPoolDrainedHook() {
    if (poolDrainedHook)
      poolDrainedHook();
  }

  // see setPoolSeedHook()
  std::function<void()> poolSeedHook;
  void runPoolSeedHook() {
    if (poolSeedHook)
      poolSeedHook();
  }

  /* One cancellation contract for all engines.
   *
   * A stop_source refreshed at every run entry (assemble()).
   * Workers and search loops observe its token; stop() fires it.
   *
   * Not safe for concurrent runs on one instance: refreshing races with a
   * running search.
   */
  std::stop_source runStop;
  mutable std::mutex runStopMutex;
  // see stopSticky(); guarded by runStopMutex
  bool stickyStop = false;

  /* Start a new run: refresh the stop source and hand out its token.
   * Call once at assemble() entry, before any worker exists.
   */
  std::stop_token beginRun() {
    std::lock_guard<std::mutex> lock(runStopMutex);
    runStop = std::stop_source{};
    if (stickyStop)
      runStop.request_stop();
    return runStop.get_token();
  }

  /* Snapshot of the current run's token for rare paths (getFinished(),
   * task generation, per-solution callbacks). Hot loops must capture the
   * token once at their own entry instead of calling this per node.
   */
  std::stop_token currentRunToken() const {
    std::lock_guard<std::mutex> lock(runStopMutex);
    return runStop.get_token();
  }

  /* serialises the hand off of a finished assembly to the callback */
  mutable std::mutex callbackMutex;

  /* worker count actually used: the settings' threads, else
   * the hardware concurrency -- clamped to MAX_THREADS, and at least 1 (a
   * zero setting means "auto", never "no workers")
   */
  unsigned int getEffectiveThreads(void) const;

  /* clears the parallel progress counters, so a later serial run does not
   * report the previous parallel run's fraction
   */
  void resetTaskProgress(void) {
    totalTasks.store(0, std::memory_order_relaxed);
    completedTasks.store(0, std::memory_order_relaxed);
  }

public:

  // no copying and assigning
  assembler_c(const assembler_c&) = delete;
  assembler_c& operator=(const assembler_c&) = delete;

};

#endif
