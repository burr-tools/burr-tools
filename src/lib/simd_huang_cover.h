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
#ifndef __SIMD_HUANG_COVER_H__
#define __SIMD_HUANG_COVER_H__

#include "simd_bitset.h"
#include "solver_config.h"
#include "split_fanout.h"
#include "subtree_progress.h"

class ThreadBudget;

#include <span>
#include <vector>
#include <functional>
#include <atomic>
#include <stop_token>
#include <cstdint>
#include <algorithm>
#include <unordered_map>
#include <bit>
#include <new>

/**
 * One unit of saved Huang remainder: the subtree under a placed-node
 * prefix, rebuilt exactly by replay (see SimdHuangCover::replayPrefix).
 *
 * pivotShape[k] records whether step k was chosen while branching on a
 * shape column. That decides whether the monotonic shape-row filter
 * applied below it -- without the bit a replay reopens lower-indexed
 * copies of identical pieces and enumerates their permutations again in
 * a sibling's territory. Same length as prefix; empty only for seeds
 * built by hand (treated as all-zero).
 *
 * restSkip > 0 marks a rest: the remaining branches of the frame at
 * depth prefix.size(), starting at index restSkip of its active-row list
 * (the frame re-derives the same pivot and list from the replayed state).
 * 0 means the whole subtree under prefix.
 */
struct HuangSeed {
  std::vector<unsigned int> prefix;
  std::vector<uint8_t> pivotShape;
  uint32_t restSkip = 0;
  // progress units (see TaskUnits); a seed read from a file is a whole
  // task. Bookkeeping only, not part of the territory, so equality ignores
  // it.
  size_t units = TaskUnits::kWhole;

  bool operator==(const HuangSeed & o) const {
    return prefix == o.prefix && pivotShape == o.pivotShape && restSkip == o.restSkip;
  }
};

/**
 * Interface for hardware-vectorized exact cover solvers for Huang's algorithm
 * (assembler 1), handling duplicate piece shapes, variable voxels (holes),
 * and piece range constraints.
 */
class ISimdHuangCover {
public:
  virtual ~ISimdHuangCover() = default;

  using SolutionCallback = std::function<bool(const std::vector<unsigned int> &solution_nodes)>;
  using ConsumeCallback = std::function<bool(const std::vector<unsigned int> &solution_nodes, bool &consumed)>;

  virtual void setColumnBounds(
    unsigned int col,
    unsigned int min_w,
    unsigned int max_w,
    bool is_voxel,
    bool is_shape,
    bool is_range,
    bool is_hole
  ) = 0;

  virtual void setHoles(unsigned int h) = 0;

  virtual uint32_t addRow(
    unsigned int node_id,
    unsigned int shape_id,
    unsigned int shape_col,
    unsigned int shape_row_idx,
    unsigned int range_weight,
    const std::vector<unsigned int> &cols,
    const std::vector<unsigned int> &weights
  ) = 0;

  virtual void registerNodeAlias(unsigned int node_id, uint32_t row_idx) = 0;

  virtual void solve(
    SolutionCallback callback,
    std::stop_token stop,
    std::atomic<uint64_t> &iterations
  ) const = 0;

  virtual void solveSubtree(
    const std::vector<unsigned int> &prefix_node_ids,
    const std::vector<unsigned int> &hidden_node_ids,
    SolutionCallback callback,
    std::stop_token stop,
    std::atomic<uint64_t> &iterations
  ) const = 0;

  // NOTE: runStop is a non-const ref because libc++ (Apple Clang) declares
  // stop_source::request_stop() non-const, unlike libstdc++. A const ref
  // fails to compile on macOS when the body fires the source on exceptions.
  //
  // resume_seeds/salvaged_seeds implement bounded in-session resume,
  // as the remainder of a stop: when non-null and non-empty, the pool
  // is seeded from these seeds instead of generateTasks(); when
  // salvaged_seeds is non-null, the remainder of interrupted in-flight
  // tasks (divided at the stop, see StopTrace) and the pool remainder are
  // appended to it. Seeds stay valid across runs because the matrix is
  // rebuilt identically; they hold only unexplored territory, so a resume
  // re-walks nothing and needs no dedup.
  virtual void parallelSolve(
    unsigned int num_workers,
    ConsumeCallback callback,
    std::stop_source &runStop,
    std::atomic<unsigned long> &iterations,
    std::atomic<size_t> &total_tasks,
    std::atomic<size_t> &completed_tasks,
    ThreadBudget *budget = nullptr,
    const std::vector<HuangSeed> *resume_seeds = nullptr,
    std::vector<HuangSeed> *salvaged_seeds = nullptr,
    std::atomic<unsigned long> *donations = nullptr
  ) const = 0;

  void parallelSolve(
    unsigned int num_workers,
    SolutionCallback callback,
    std::stop_source &runStop,
    std::atomic<unsigned long> &iterations,
    std::atomic<size_t> &total_tasks,
    std::atomic<size_t> &completed_tasks,
    ThreadBudget *budget = nullptr,
    const std::vector<HuangSeed> *resume_seeds = nullptr,
    std::vector<HuangSeed> *salvaged_seeds = nullptr,
    std::atomic<unsigned long> *donations = nullptr
  ) const {
    parallelSolve(
      num_workers,
      [cb = std::move(callback)](const std::vector<unsigned int> & s, bool & consumed) {
        consumed = true;
        return cb(s);
      },
      runStop, iterations, total_tasks, completed_tasks, budget, resume_seeds, salvaged_seeds,
      donations);
  }

  // true when parallelSolve() can resume from this seed: its prefix still
  // places on this matrix (see taskFromSeed). Lets a restore refuse seeds
  // that would otherwise be lost territory.
  virtual bool seedReplays(const HuangSeed &seed) const = 0;

  virtual unsigned int getNumRows() const = 0;
  virtual unsigned int getNumColumns() const = 0;
  virtual unsigned int getNumShapes() const = 0;

  /** Which filterRows() kernel this instance will dispatch to: "avx512",
   *  "avx2", "neon" or "scalar". Exposed so the vector setting
   *  (solverSettings_t::vector) is testable -- every kernel computes the same answer, so a result
   *  comparison cannot tell which one actually ran.
   */
  virtual const char * activeKernel() const = 0;

  /** Where parallelSolve()'s workers publish their progress within the task
   *  they hold (see subtree_progress.h); null: they publish nothing. Set
   *  before the run, by the one who reads the slots. */
  void setProgressSlots(workerProgressSlots_c * slots) { progressSlots = slots; }

protected:
  workerProgressSlots_c * progressSlots = nullptr;
};

/** Lightweight contiguous uint32_t buffer with zero-init-free reserve(+1 slack)
 *  so branchless SIMD filterRows() writes directly through a raw pointer. */
struct FastU32Vec {
  uint32_t * ptr_ = nullptr;
  size_t size_ = 0;
  size_t cap_ = 0;

  FastU32Vec() = default;
  ~FastU32Vec() { delete[] ptr_; }
  FastU32Vec(const FastU32Vec & o) {
    if (o.size_ > 0) {
      reserve(o.size_);
      std::copy(o.ptr_, o.ptr_ + o.size_, ptr_);
      size_ = o.size_;
    }
  }
  FastU32Vec & operator=(const FastU32Vec & o) {
    if (this != &o) {
      if (o.size_ > cap_)
        reserve(o.size_);
      if (o.size_ > 0)
        std::copy(o.ptr_, o.ptr_ + o.size_, ptr_);
      size_ = o.size_;
    }
    return *this;
  }
  FastU32Vec(FastU32Vec && o) noexcept : ptr_(o.ptr_), size_(o.size_), cap_(o.cap_) {
    o.ptr_ = nullptr;
    o.size_ = 0;
    o.cap_ = 0;
  }
  FastU32Vec & operator=(FastU32Vec && o) noexcept {
    if (this != &o) {
      delete[] ptr_;
      ptr_ = o.ptr_;
      size_ = o.size_;
      cap_ = o.cap_;
      o.ptr_ = nullptr;
      o.size_ = 0;
      o.cap_ = 0;
    }
    return *this;
  }

  void reserve(size_t n) {
    // Always keep at least +1 element slack so branchless *out_p = idx; out_p += keep
    // never writes past the allocation even on the final rejected element.
    const size_t need = n + 1;
    if (need <= cap_)
      return;
    size_t newCap = cap_ ? cap_ * 2 : 64;
    while (newCap < need)
      newCap *= 2;
    uint32_t * np = new uint32_t[newCap];
    if (size_ > 0)
      std::copy(ptr_, ptr_ + size_, np);
    delete[] ptr_;
    ptr_ = np;
    cap_ = newCap;
  }
  void resize(size_t n) {
    reserve(n);
    if (n > size_)
      std::fill(ptr_ + size_, ptr_ + n, 0u);
    size_ = n;
  }
  void clear() noexcept { size_ = 0; }
  void setSize(size_t n) noexcept { size_ = n; }
  void push_back(uint32_t v) {
    if (size_ + 1 >= cap_)
      reserve(size_ + 1);
    ptr_[size_++] = v;
  }
  size_t size() const noexcept { return size_; }
  size_t capacity() const noexcept { return cap_; }
  bool empty() const noexcept { return size_ == 0; }
  uint32_t * data() noexcept { return ptr_; }
  const uint32_t * data() const noexcept { return ptr_; }
  uint32_t & operator[](size_t i) noexcept { return ptr_[i]; }
  const uint32_t & operator[](size_t i) const noexcept { return ptr_[i]; }
  uint32_t * begin() noexcept { return ptr_; }
  uint32_t * end() noexcept { return ptr_ + size_; }
  const uint32_t * begin() const noexcept { return ptr_; }
  const uint32_t * end() const noexcept { return ptr_ + size_; }
};

/** 64-byte aligned stateless allocator for packed SIMD row bitset arrays. */
template <typename T>
struct Aligned64Alloc {
  using value_type = T;
  Aligned64Alloc() noexcept = default;
  template <typename U>
  constexpr Aligned64Alloc(const Aligned64Alloc<U> &) noexcept {}
  [[nodiscard]] T * allocate(size_t n) {
    return static_cast<T *>(::operator new(n * sizeof(T), std::align_val_t{64}));
  }
  void deallocate(T * p, size_t) noexcept {
    ::operator delete(p, std::align_val_t{64});
  }
  template <typename U>
  bool operator==(const Aligned64Alloc<U> &) const noexcept { return true; }
  template <typename U>
  bool operator!=(const Aligned64Alloc<U> &) const noexcept { return false; }
};

/**
 * Templated hardware-vectorized exact cover solver for Huang's algorithm.
 */
template <typename BitsetType>
class SimdHuangCover : public ISimdHuangCover {
public:
  /* Cold per-row metadata; hot filterRows() reads only packed row_masks[]
   * and row_shape_id[] (SoA layout avoids 64-byte alignas padding waste). */
  struct Row {
    unsigned int node_id = 0;         // the matrix node (assembler_1_c's node id)
    unsigned int shape_id = 0;        // piece shape index (0 .. num_shapes-1)
    unsigned int shape_col = 0;       // column index for piece shape
    unsigned int shape_row_idx = 0;   // row index within this shape's placements
    unsigned int range_weight = 0;    // weight in range column (if hasRange)
    uint32_t cells_begin = 0;         // the columns touched: cells[cells_begin ..
    uint32_t cells_count = 0;         //   + cells_count)
    uint32_t req_cells_begin = 0;     // required-voxel weight-1 columns: req_voxel_cells[...]
    uint32_t req_cells_count = 0;
  };

  /** Total per-row byte footprint across the SoA arrays (for huang_memory). */
  static constexpr size_t kRowBytes =
    BitsetType::NUM_WORDS * sizeof(uint64_t) + sizeof(Row) + sizeof(uint16_t);

  /** a column a row touches, and its weight there */
  struct Cell {
    unsigned int col;
    unsigned int weight;
  };

  struct Column {
    unsigned int min_weight = 1;
    unsigned int max_weight = 1;
    bool is_voxel = false;
    bool is_shape = false;
    bool is_range = false;
    bool is_hole = false;
  };

  /** settings: the vector kernels it may use, and the fan-out and
   *  donation of parallelSolve */
  SimdHuangCover(unsigned int num_columns, unsigned int num_shapes, const solverSettings_t & settings);

  void setColumnBounds(
    unsigned int col,
    unsigned int min_w,
    unsigned int max_w,
    bool is_voxel,
    bool is_shape,
    bool is_range,
    bool is_hole
  ) override;

  void setHoles(unsigned int h) override { holes = h; }

  uint32_t addRow(
    unsigned int node_id,
    unsigned int shape_id,
    unsigned int shape_col,
    unsigned int shape_row_idx,
    unsigned int range_weight,
    const std::vector<unsigned int> &cols,
    const std::vector<unsigned int> &weights
  ) override;

  void registerNodeAlias(unsigned int node_id, uint32_t row_idx) override;

  void solve(
    SolutionCallback callback,
    std::stop_token stop,
    std::atomic<uint64_t> &iterations
  ) const override;

  void solveSubtree(
    const std::vector<unsigned int> &prefix_node_ids,
    const std::vector<unsigned int> &hidden_node_ids,
    SolutionCallback callback,
    std::stop_token stop,
    std::atomic<uint64_t> &iterations
  ) const override;

  using ISimdHuangCover::parallelSolve;

  void parallelSolve(
    unsigned int num_workers,
    ConsumeCallback callback,
    std::stop_source &runStop,
    std::atomic<unsigned long> &iterations,
    std::atomic<size_t> &total_tasks,
    std::atomic<size_t> &completed_tasks,
    ThreadBudget *budget = nullptr,
    const std::vector<HuangSeed> *resume_seeds = nullptr,
    std::vector<HuangSeed> *salvaged_seeds = nullptr,
    std::atomic<unsigned long> *donations = nullptr
  ) const override;

  bool seedReplays(const HuangSeed &seed) const override;
  unsigned int getNumRows() const override { return rows.size(); }
  unsigned int getNumColumns() const override { return num_columns; }
  unsigned int getNumShapes() const override { return num_shapes; }

  /* Keep in sync with the filterRows() dispatch ladder. */
  const char * activeKernel() const override {
    if (use_avx512 && BitsetType::NUM_WORDS >= 8) return "avx512";
    if (use_avx2) return "avx2";
    if (use_neon) return "neon";
    return "scalar";
  }

private:
  unsigned int num_columns;
  unsigned int num_shapes;
  unsigned int total_min_pieces = 0;
  unsigned int holes = 0;
  unsigned int range_column = 0;
  bool has_range = false;

  BitsetType required_voxels;
  std::vector<Column> columns;
  std::vector<Row> rows;
  /* Packed 64-byte-aligned voxel bitmasks (stride = BitsetType::NUM_WORDS)
   * and 16-bit shape ids for cache-dense filterRows() scans. */
  std::vector<uint64_t, Aligned64Alloc<uint64_t>> row_masks;
  std::vector<uint16_t> row_shape_id;
  const uint64_t * rowMaskPtr(uint32_t r_idx) const {
    return row_masks.data() + static_cast<size_t>(r_idx) * BitsetType::NUM_WORDS;
  }
  bool rowMaskTest(uint32_t r_idx, unsigned int bit) const {
    return (rowMaskPtr(r_idx)[bit >> 6] & (uint64_t(1) << (bit & 63))) != 0;
  }
  /* all rows' cells, each row's together (Row::cells_begin): one array
   * rather than two vectors per row, which made a row 64 bytes larger and
   * cost two allocations */
  std::vector<Cell> cells;
  std::span<const Cell> cellsOf(const Row & r) const { return { cells.data() + r.cells_begin, r.cells_count }; }
  /* Compact 16-bit list of required-voxel columns per row (weight == 1),
   * skipping hole/shape/range columns during col_counts when cover_precheck
   * and dense_shape_ids handle them in filterRows(). */
  std::vector<uint16_t> req_voxel_cells;
  std::span<const uint16_t> reqVoxelCellsOf(const Row & r) const {
    return { req_voxel_cells.data() + r.req_cells_begin, r.req_cells_count };
  }
  bool unit_cell_weights = true;
  bool dense_shape_ids = true;
  bool shapes_contiguous = true;
  unsigned int last_added_shape = 0;
  bool req_voxel_cells_valid = true;
  unsigned int req_voxel_min_col = UINT32_MAX;
  unsigned int req_voxel_max_col = 0;
  std::vector<unsigned int> active_column_list;
  // Compact voxel-only bit indexing: BitsetType bits 0..num_voxel_bits-1 hold
  // only voxel columns (never shape or range columns), so e.g. 512-voxel 8x8x8
  // burrs fit in SimdHuangCover512 instead of spilling into SimdHuangCover1024
  // and required-voxel MRV scans fewer 64-bit words.
  unsigned int num_voxel_bits = 0;
  unsigned int voxel_col_base = 0;     // when contiguous_voxel_bits, vbit = col - voxel_col_base
  bool contiguous_voxel_bits = true;
  std::vector<uint32_t> col_to_vbit;  // [col] -> bit index (UINT32_MAX if non-voxel)
  std::vector<uint32_t> vbit_to_col;  // [bit] -> 1-based column index
  std::vector<unsigned int> hole_columns;
  /* The hole columns as voxel bits. assembler_1_c's hole columns are voxel
   * columns (min 0, max 1), so a hole is empty exactly when its bit is not in
   * placed_voxels and an empty-hole count is a popcount. holes_are_voxels is
   * false if some hole column is not a voxel column; search() then counts
   * column by column. */
  BitsetType hole_mask;
  bool holes_are_voxels = true;
  /* the row of each matrix node id, kNoRow for none: node ids are the
   * matrix's dense node numbers, so a vector, at 4 bytes a node where an
   * unordered_map took about 40 (huang_memory::kPerNodeOverheadBytes) */
  static constexpr uint32_t kNoRow = UINT32_MAX;
  std::vector<uint32_t> node_to_row_idx;
  void setNodeRow(unsigned int node_id, uint32_t row) {
    if (node_id >= node_to_row_idx.size())
      node_to_row_idx.resize(size_t(node_id) + 1, kNoRow);
    node_to_row_idx[node_id] = row;
  }
  uint32_t nodeRow(unsigned int node_id) const {
    return node_id < node_to_row_idx.size() ? node_to_row_idx[node_id] : kNoRow;
  }
  [[maybe_unused]] bool use_avx2 = false;
  [[maybe_unused]] bool use_avx512 = false;
  [[maybe_unused]] bool use_avx512bw = false;
  [[maybe_unused]] bool use_popcnt = false;
  [[maybe_unused]] bool use_vpopcntdq = false;

  /* Gate use_neon on the settings like the other kernels, so the vector
   * setting selects the scalar loop instead of silently benchmarking one
   * kernel against itself.
   */
  [[maybe_unused]] bool use_neon = false;
  /* splitting of parallelSolve, from the settings */
  unsigned int fanout = 16;
  bool donate = true;
  /* search() tests a node for dead ends on the union of its rows' voxel
   * masks before it counts columns (settings.coverPrecheck); that is the
   * same test as a zero count only while no row has a voxel cell of
   * weight 0, which addRow watches */
  bool cover_precheck = true;
  unsigned long donateEvery = 0;

  struct StopTrace;
  struct Donor;

  struct PrecheckSummary {
    BitsetType reach;
    const uint32_t * shape_cnt = nullptr;
    uint64_t range_sum = 0;
  };

  struct SearchContext {
    BitsetType placed_voxels;
    std::vector<uint32_t> col_weights;
    std::vector<FastU32Vec> scratch_active_rows;
    std::vector<std::vector<uint32_t>> scratch_shape_cnt;
    std::vector<std::vector<uint32_t>> scratch_shape_off;
    std::vector<unsigned int> current_solution;
    std::vector<uint32_t> col_counts;
    uint64_t local_iterations = 0;
    // Nodes already published (see flushIterations below for the
    // batching contract).
    uint64_t flushed_iterations = 0;
    // Set by parallelSolve's workers to collect the remainder of an
    // interrupted task (see StopTrace); null elsewhere. Only touched on
    // the stop path, never per node.
    StopTrace *trace = nullptr;
    // Split on demand (see donateFrame); null unless the worker attached a
    // donor. Per frame at depth d (live while its branch loop runs): the
    // pivot column, its candidate count (at the root, only those from
    // `start` on), the first untried index and the loop end -- a donation
    // lowers frame_end to cut the frame. A frame's untried range only
    // shrinks, so once found closed it stays closed until the frame is
    // re-registered: live frames shallower than donate_scan_from are known
    // closed and are not rescanned.
    Donor *donor = nullptr;
    uint64_t next_donate_poll = 0;
    unsigned int root_depth = 0;
    unsigned int donate_scan_from = 0;
    std::vector<unsigned int> frame_col;
    std::vector<uint32_t> frame_count;
    std::vector<size_t> frame_next;
    std::vector<size_t> frame_end;
    // Progress within the task (see subtree_progress.h): the walk's
    // tracker, the worker's slot (null: nothing published), the task's
    // units now and as it started.
    subtreeProgress_c progress;
    std::atomic<double> *progressSlot = nullptr;
    const size_t *progressUnits = nullptr;
    size_t progressRootUnits = 0;
  };

  /* Hand the shallowest live frame's untried branches to the pool as a
   * rest seed and end that frame after its current branch. depth is the node being entered, so
   * frames root..depth-1 are live. */
  void donateFrame(unsigned int depth, SearchContext &ctx) const;

  /* Remainder of an interrupted task, collected while search() unwinds
   * after a stop. Every frame on the stack returns through a stop check
   * (the entry check at the deepest node, the post-backtrack check in each
   * ancestor), so the trace sees the whole live path:
   *
   * - entry check: the node was never explored -- one piece over the full
   *   path (a "continue"; for the task root, the task itself);
   * - post-backtrack check in the frame at depth d: its current branch is
   *   fully searched (the child returned) and the branches after it are
   *   untouched -- each becomes a piece over the path plus that row, up to
   *   `fanout`, then one rest piece for the remainder of the list;
   * - a solution found but declined by the stop (missed): one piece over
   *   its full path.
   *
   * These are disjoint and cover exactly the unexplored leaves; the
   * searched region is dropped. pivots[d] records each frame's pivot kind
   * as it unwinds, completing the pieces' pivotShape bits (see finalize).
   * An empty trace after a stop means the task was fully searched.
   */
  struct StopTrace {
    unsigned int rootDepth = 0;
    uint32_t rootRestSkip = 0;
    unsigned int fanout = kRestFanout;
    std::vector<uint8_t> pivots;
    std::vector<uint8_t> pivotKnown;
    std::vector<HuangSeed> pieces;

    void setPivot(unsigned int depth, bool isShape) {
      if (pivots.size() <= depth) {
        pivots.resize(depth + 1, 0);
        pivotKnown.resize(depth + 1, 0);
      }
      pivots[depth] = isShape ? 1 : 0;
      pivotKnown[depth] = 1;
    }
    void addPiece(std::vector<unsigned int> prefix, uint32_t restSkip = 0) {
      HuangSeed s;
      s.prefix = std::move(prefix);
      s.restSkip = restSkip;
      pieces.push_back(std::move(s));
    }
    /* Fill pivotShape: steps inside the task prefix from the task's own
     * bits, deeper steps from the unwinding frames. */
    void finalize(const std::vector<uint8_t> & taskPivots);
  };

  /* Default branches per frame emitted as singletons on a stop before the
   * rest goes into one rest piece (the shared fan-out cap, see
   * split_fanout.h): keeps the remainder at O(depth x K) pieces per
   * interrupted task. parallelSolve reads the effective value once per run
   * into StopTrace::fanout. */
  static constexpr unsigned int kRestFanout = SplitFanout::kDefault;

  // Publish visited-but-unpublished nodes. Exact: every node is published
  // exactly once (256-batches plus remainders). Called at each reported
  // solution so live readers observe iterations > 0 as soon as the first
  // assembly exists, even for searches shorter than one batch.
  static void flushIterations(SearchContext &ctx, std::atomic<uint64_t> &iterations) {
    uint64_t unflushed = ctx.local_iterations - ctx.flushed_iterations;
    if (unflushed > 0) {
      iterations.fetch_add(unflushed, std::memory_order_relaxed);
      ctx.flushed_iterations = ctx.local_iterations;
    }
  }

  /**
   * True search-depth bound (issue #92): every placed row consumes at least
   * one shape-column unit (rows always carry their shape column at weight
   * 1), so depth never exceeds the sum of shape max_weights. Scratch
   * vectors are indexed by depth, not by column -- sizing them from
   * num_columns wastes ~790 KB per context at the top tier. The +16 keeps
   * the historical slack (and covers depth+1 indexing); resizing mid-search
   * stays forbidden (curr_active references would dangle).
   *
   * The sizing below additionally caps at num_columns: piece maxima come
   * from the file and can exceed what physically fits, and every placed
   * row also sets at least one voxel bit that placed_voxels keeps unique,
   * so depth <= num_columns holds independently. Without the cap a loose
   * shape bound would size the scratch larger than before.
   */
  unsigned int searchDepthBound() const {
    unsigned int bound = 0;
    for (unsigned int c = 1; c <= num_shapes; c++)
      bound += columns[c].max_weight;
    return bound;
  }

  /** Fresh search context with scratch sized from the depth bound. */
  void initContext(SearchContext &ctx) const {
    const size_t maxDepth = std::min(searchDepthBound(), num_columns) + 16;
    ctx.scratch_active_rows.resize(maxDepth);
    ctx.scratch_shape_cnt.resize(maxDepth);
    ctx.scratch_shape_off.resize(maxDepth);
    for (auto & sc : ctx.scratch_shape_cnt)
      sc.assign(num_shapes, 0);
    for (auto & so : ctx.scratch_shape_off)
      so.assign(num_shapes + 1, 0);
    ctx.current_solution.reserve(num_columns);
    ctx.col_weights.assign(num_columns + 1, 0);
    ctx.col_counts.assign(num_columns + 1, 0);
    ctx.flushed_iterations = 0;
  }

  /** Compute per-shape slice offsets [0..num_shapes] for a sorted active list. */
  void computeShapeOffsets(const FastU32Vec &act, std::vector<uint32_t> &off) const {
    if (!shapes_contiguous || !dense_shape_ids)
      return;
    off.assign(num_shapes + 1, 0);
    const uint16_t * sids = row_shape_id.data();
    const uint32_t * ptr = act.data();
    const size_t n = act.size();
    unsigned int cur = 0;
    for (size_t i = 0; i < n; ++i) {
      const unsigned int s = sids[ptr[i]];
      while (cur < s)
        off[++cur] = static_cast<uint32_t>(i);
    }
    while (cur < num_shapes)
      off[++cur] = static_cast<uint32_t>(n);
  }

  struct SubtreeTask {
    unsigned int depth = 0;
    SearchContext ctx;
    // pivot kind per prefix step and rest start, as in HuangSeed
    std::vector<uint8_t> pivot_shape;
    uint32_t rest_skip = 0;
    // progress units this task carries (see TaskUnits)
    size_t units = TaskUnits::kWhole;

    HuangSeed seed() const {
      HuangSeed s;
      s.prefix = ctx.current_solution;
      s.pivotShape = pivot_shape;
      s.restSkip = rest_skip;
      s.units = units;
      return s;
    }
  };

    void generateTasks(unsigned int target_tasks, std::vector<SubtreeTask> &tasks) const;

  /**
   * Rebuild a pool task from a seed by replaying its placed node ids from a
   * fresh context: the same conflict checks and row filtering the search
   * applied, including the shape-pivot monotonic filter per the seed's
   * pivotShape bits, so the task covers exactly the seed's subtree. No
   * hidden-row support (resume prefixes are always replayed against the
   * full matrix). Returns false when the prefix no longer resolves
   * (defensive; cannot happen for seeds salvaged from an identical matrix,
   * which are skipped then).
   */
  bool taskFromSeed(const HuangSeed &seed, SubtreeTask &task) const;

  /**
   * Apply placed node ids to a prepared context (initial active set already
   * installed by the caller, optionally minus hidden rows): conflict checks,
   * placement and next-level filtering per node. pivot_shape[d] (missing
   * entries read as 0) selects the monotonic filter for step d exactly as
   * search() applied it. Shared by solveSubtree() and taskFromSeed().
   * Returns false on conflict.
   */
  bool replayPrefix(
    const std::vector<unsigned int> &prefix_node_ids,
    const std::vector<uint8_t> &pivot_shape,
    SearchContext &ctx
  ) const;

  /* Whether a candidate row branches on the pivot column at all, and
   * whether the current weights still admit it; shared by search()'s
   * branch loop and the stop-path remainder enumeration. */
  inline unsigned int colToVbit(unsigned int col) const {
    return contiguous_voxel_bits ? (col - voxel_col_base) : col_to_vbit[col];
  }
  inline unsigned int vbitToCol(size_t vbit) const {
    return contiguous_voxel_bits ? static_cast<unsigned int>(vbit + voxel_col_base) : vbit_to_col[vbit];
  }
  bool coversPivot(uint32_t r_idx, const Row &cand, unsigned int best_col) const {
    return columns[best_col].is_shape ? (cand.shape_col == best_col)
         : columns[best_col].is_voxel ? rowMaskTest(r_idx, colToVbit(best_col))
         : (cand.range_weight > 0);
  }
  bool fitsBounds(const Row &cand, const SearchContext &ctx) const {
    if (ctx.col_weights[cand.shape_col] + 1 > columns[cand.shape_col].max_weight)
      return false;
    if (has_range && ctx.col_weights[range_column] + cand.range_weight > columns[range_column].max_weight)
      return false;
    return true;
  }

  /* Stop path of the frame at depth: record its pivot kind and its
   * untouched branches (from index next) into ctx.trace. */
  void recordFrame(unsigned int depth, unsigned int best_col, size_t next,
                   size_t end, SearchContext &ctx) const;

  // Recursive hot path: the token is borrowed, not copied, so billions of
  // nodes pay no atomic refcount traffic; every caller passes a token owned
  // by a frame that outlives the recursion.
  // start > 0 resumes a rest: the branch loop of this (root) frame begins
  // at that index of its active-row list. Recursive calls pass 0.
  void search(
    unsigned int depth,
    SearchContext &ctx,
    SolutionCallback &callback,
    const std::stop_token &stop,
    std::atomic<uint64_t> &iterations,
    size_t start = 0,
    const PrecheckSummary *pre = nullptr
  ) const;

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  unsigned int countMissingPopcnt(const BitsetType &bits, const BitsetType &mask) const;
  unsigned int countMissingVpopcnt(const BitsetType &bits, const BitsetType &mask) const;
  bool countVoxelMrvAvx512Bw(
    const FastU32Vec &act,
    const BitsetType &placed,
    unsigned int &min_metric,
    unsigned int &best_col,
    unsigned int &best_count
  ) const;
  bool countVoxelMrvAvx2(
    const FastU32Vec &act,
    const BitsetType &placed,
    unsigned int &min_metric,
    unsigned int &best_col,
    unsigned int &best_count
  ) const;
#endif
  inline unsigned int countMissingFast(const BitsetType &bits, const BitsetType &mask) const {
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
    if (use_vpopcntdq && BitsetType::NUM_WORDS >= 8)
      return countMissingVpopcnt(bits, mask);
    if (use_popcnt)
      return countMissingPopcnt(bits, mask);
#endif
    return bits.countMissing(mask);
  }

  void filterRows(
    const FastU32Vec &src,
    uint32_t chosen_idx,
    const uint64_t *chosen_voxel_mask,
    unsigned int chosen_shape,
    bool shape_is_full,
    bool filter_monotonic,
    unsigned int chosen_shape_row_idx,
    bool check_range,
    unsigned int max_allowed_range_weight,
    FastU32Vec &dst,
    BitsetType *out_reach = nullptr,
    uint32_t *out_shape_cnt = nullptr,
    uint64_t *out_range_sum = nullptr,
    const uint32_t *src_shape_off = nullptr,
    uint32_t *dst_shape_off = nullptr
  ) const;

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  void filterRowsAvx512(
    const FastU32Vec &src,
    uint32_t chosen_idx,
    const uint64_t *chosen_voxel_mask,
    unsigned int chosen_shape,
    bool shape_is_full,
    bool filter_monotonic,
    unsigned int chosen_shape_row_idx,
    bool check_range,
    unsigned int max_allowed_range_weight,
    FastU32Vec &dst,
    BitsetType *out_reach,
    uint32_t *out_shape_cnt,
    uint64_t *out_range_sum,
    const uint32_t *src_shape_off,
    uint32_t *dst_shape_off
  ) const;

  void filterRowsAvx2(
    const FastU32Vec &src,
    uint32_t chosen_idx,
    const uint64_t *chosen_voxel_mask,
    unsigned int chosen_shape,
    bool shape_is_full,
    bool filter_monotonic,
    unsigned int chosen_shape_row_idx,
    bool check_range,
    unsigned int max_allowed_range_weight,
    FastU32Vec &dst,
    BitsetType *out_reach,
    uint32_t *out_shape_cnt,
    uint64_t *out_range_sum,
    const uint32_t *src_shape_off,
    uint32_t *dst_shape_off
  ) const;
#elif defined(__aarch64__) || defined(__ARM_NEON)
  void filterRowsNeon(
    const FastU32Vec &src,
    uint32_t chosen_idx,
    const uint64_t *chosen_voxel_mask,
    unsigned int chosen_shape,
    bool shape_is_full,
    bool filter_monotonic,
    unsigned int chosen_shape_row_idx,
    bool check_range,
    unsigned int max_allowed_range_weight,
    FastU32Vec &dst,
    BitsetType *out_reach,
    uint32_t *out_shape_cnt,
    uint64_t *out_range_sum
  ) const;
#endif
};

using SimdHuangCover256 = SimdHuangCover<SimdBitset256>;
using SimdHuangCover512 = SimdHuangCover<SimdBitset512>;
using SimdHuangCover1024 = SimdHuangCover<SimdBitset1024>;
using SimdHuangCover2048 = SimdHuangCover<SimdBitset2048>;
using SimdHuangCover4096 = SimdHuangCover<SimdBitset4096>;
using SimdHuangCover8192 = SimdHuangCover<SimdBitset8192>;
using SimdHuangCover16384 = SimdHuangCover<SimdBitset16384>;
using SimdHuangCover32768 = SimdHuangCover<SimdBitset32768>;

/**
 * Memory-budget helpers for the SIMD path (issue #92). Only
 * tier-independent constants live here. tierRowBytes()/fitsMemoryBudget()
 * are merely DECLARED here and defined in assembler_1.cpp: their bodies
 * name every tier's Row type, and referencing other tiers from this header
 * breaks GCC's target-attribute handling for the AVX kernels below
 * (always_inline inlining failures) -- keep such references out of this TU.
 */
namespace huang_memory {

/* The refuse-the-SIMD-path budget is solverSettings_t::huangMemoryBytes. */

/** voxel_mask bytes per row at the tier covering num_cols. Thresholds
 * mirror the createSimdSolver() ladder exactly. */
inline size_t tierMaskBytes(unsigned int num_cols) {
  if (num_cols <= 256) return 32;
  if (num_cols <= 512) return 64;
  if (num_cols <= 1024) return 128;
  if (num_cols <= 2048) return 256;
  if (num_cols <= 4096) return 512;
  if (num_cols <= 8192) return 1024;
  if (num_cols <= 16384) return 2048;
  return 4096;
}

/** Bytes per matrix node beyond the row itself: its cell, column and
 * weight (SimdHuangCover::Cell), plus its entry in the alias table (a
 * vector by node id; an unordered_map node of about 40 bytes until
 * 2026-12). */
inline constexpr size_t kPerNodeOverheadBytes = 2 * sizeof(unsigned int) + sizeof(uint32_t);

size_t tierRowBytes(unsigned int num_cols);
/** budget: solverSettings_t::huangMemoryBytes */
bool fitsMemoryBudget(unsigned int num_cols, uint64_t num_rows, uint64_t num_nodes, uint64_t budget);

} // namespace huang_memory

#endif // __SIMD_HUANG_COVER_H__
