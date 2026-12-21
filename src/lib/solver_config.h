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
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */
#ifndef __SOLVER_CONFIG_H__
#define __SOLVER_CONFIG_H__

#include "rotationtables.h"
#include "split_fanout.h"

#include <cstdint>
#include <optional>
#include <stdexcept>

/**
 * The most a run may use of the vector instructions; the hardware decides
 * what of that is there (solverSettings_t::avx2 and friends).
 */
enum vectorIsa_e {
  VECTOR_AUTO,     ///< whatever the hardware has
  VECTOR_SCALAR,   ///< portable 64-bit word loops only
  VECTOR_AVX2,     ///< x86-64: AVX2, not AVX-512
  VECTOR_AVX512,   ///< x86-64: AVX-512 and AVX2
  VECTOR_NEON      ///< ARM: NEON
};

/**
 * Solver hyperparameters and A/B toggles, resolved: what the assemblers,
 * the disassembly pool and the disassemblers run with. They never read the
 * environment themselves; solverConfig_t::resolve() does, in one place.
 */
struct solverSettings_t {
  /** worker threads of the assembler and of the disassembly pool, each;
   *  0 = hardware concurrency (both clamp to their own maximum) */
  unsigned int threads = 0;
  /** the bit-parallel exact cover engine (SimdHuangCover) wherever the
   *  matrix fits it, Dancing Cells for the rest; false: Dancing Cells for
   *  every matrix */
  bool bitParallel = true;
  /** assembler_1: with piece ranges, still restrict a shape that every
   *  assembly uses exactly once to break the result's symmetry; false: no
   *  such restriction as soon as any shape has a range (benchmarking). It
   *  changes the matrix, so a saved search only continues under the value
   *  it was started with; setPosition() refuses it under the other. */
  bool rangeSymmetryBreaker = true;
  /** assembler_1: the engines get one column for voxel columns that are
   *  covered by exactly the same rows (a rhombic dodecahedron is 192 voxel
   *  columns natively, 384 on NG's grid); false: one column per voxel
   *  (benchmarking). Neither the results nor the search tree change, and a
   *  saved search continues under either value; a bit-parallel one always
   *  continues merged. */
  bool mergeColumns = true;
  vectorIsa_e vector = VECTOR_AUTO;
  /** vector kernels in the disassembler's movement closure */
  bool disassemblerVector = true;
  /** the vector closure in 16-bit lanes, twice as many per instruction
   *  (exact: the values are at most 32000) */
  bool closure16 = true;
  /** the disassembler looks up only the pairs of pieces that stand
   *  differently to each other than in the state it analysed before */
  bool pairReuse = true;
  /** the disassembler finds what moves together with bit masks, straight
   *  from the pair distances (movegroups.h), instead of from their closure */
  bool groupMasks = true;
  /** with groupMasks: the disassembler makes no node for a slide to a state
   *  it has seen */
  bool skipKnownStates = true;
  /** the disassembly workers of a pool share one movement cache */
  bool sharedMovementCache = true;
  /** the bit-parallel assembler tests nodes for dead ends on the union of
   *  their rows before counting columns */
  bool coverPrecheck = true;
  /** use the column-major bit-parallel engine (TransposedBitCover) on
   *  matrices of 512 rows or more that limit the empty holes, or that have
   *  at least 8 rows per column */
  bool transposedCover = true;
  /** constructive disjunction in TransposedBitCover: eliminate active rows
   *  that conflict with every remaining choice of a small required column */
  bool constructiveDisjunction = true;
  /** TransposedBitCover's leaf search lists the rows that complete a solution
   *  in one pass when one piece is left, instead of searching for them */
  bool lastPieceScan = true;
  /** TransposedBitCover orders the rows by the first voxel they cover, so
   *  that its scans can skip more blocks of dead rows */
  bool rowOrder = true;
  /** disassemble in a pool of worker threads; false: inline, in order */
  bool disassemblerPool = true;
  /** Memory the Huang SIMD engine's matrix may take before assembler_1
   *  falls back to Dancing Cells (issue #92), 0 disables that engine. SIMD
   *  buys speed, never capability, so erring toward Dancing Cells past this
   *  is always safe. Desktop-class floor, deliberately conservative.
   *
   *  Scope note: the gate caps the matrix only (rows x tier bytes + nodes x
   *  per-node overhead). Per-task state is not counted: generateTasks()
   *  copies the whole SearchContext per SubtreeTask, including
   *  col_weights/col_counts (2 x (num_columns + 1) x 4 B) and the level-0
   *  active rows. That state is bounded by tasks x columns, not by this
   *  budget. */
  uint64_t huangMemoryBytes = uint64_t(256) << 20;
  /** fan-out cap when a search level is divided into tasks
   *  (src/lib/split_fanout.h) */
  unsigned int splitFanout = SplitFanout::kDefault;
  /** split on demand: running tasks hand work to waiting siblings */
  bool donate = true;
  /** tests only: also donate every N nodes, 0 = only on demand */
  unsigned long donateEvery = 0;
  /** the shared thread budget across assembly and disassembly
   *  (thread_budget.h); false: both pools run uncapped */
  bool threadBudget = true;
  rotationSettings_t rotation = {};

  /** vector kernels allowed by `vector` and present in this CPU */
  bool avx2(void) const;
  bool avx512(void) const;
  bool neon(void) const;
};

/**
 * What a front end chooses. Every field it leaves unset comes from the
 * environment, else from the default: solverSettings_t's and
 * rotationSettings_t's initializers, so solverSettings_t{} is the defaults
 * with no environment involved (what tests use). Only front ends resolve;
 * the solver's constructors require the settings, so none can be created
 * with an environment the caller did not choose to read.
 *
 * This is the one table of the variables; llm_docs/benchmarking.md says
 * what each is for, src/tools/envvars.h is what --help prints.
 *
 * | field              | environment                                       |
 * |--------------------|---------------------------------------------------|
 * | threads            | BURRTOOLS_THREADS=N                               |
 * | bitParallel        | BURRTOOLS_BITPARALLEL=0\|1                        |
 * | rangeSymmetryBreaker | BURRTOOLS_RANGE_SYMBREAK=0\|1                  |
 * | mergeColumns       | BURRTOOLS_MERGE_COLUMNS=0\|1                      |
 * | vector             | BURRTOOLS_VECTOR=auto\|scalar\|avx2\|avx512\|neon |
 * | disassemblerVector | BURRTOOLS_DISASM_VECTOR=0\|1                      |
 * | closure16          | BURRTOOLS_CLOSURE16=0\|1                          |
 * | pairReuse          | BURRTOOLS_PAIR_REUSE=0\|1                         |
 * | groupMasks         | BURRTOOLS_GROUP_MASKS=0\|1                        |
 * | skipKnownStates    | BURRTOOLS_SKIP_KNOWN_STATES=0\|1                  |
 * | sharedMovementCache | BURRTOOLS_SHARED_MOVEMENT_CACHE=0\|1             |
 * | coverPrecheck      | BURRTOOLS_COVER_PRECHECK=0\|1                     |
 * | transposedCover    | BURRTOOLS_TRANSPOSED_COVER=0\|1                   |
 * | constructiveDisjunction | BURRTOOLS_CONSTRUCTIVE_DISJUNCTION=0\|1      |
 * | lastPieceScan      | BURRTOOLS_LAST_PIECE_SCAN=0\|1                    |
 * | rowOrder           | BURRTOOLS_ROW_ORDER=0\|1                          |
 * | disassemblerPool   | BURRTOOLS_DISASM_POOL=0\|1                        |
 * | huangMemoryMB      | BURRTOOLS_HUANG_MEM_MB=N                          |
 * | donate             | BURRTOOLS_DONATE=0\|1                             |
 * | threadBudget       | BURRTOOLS_THREAD_BUDGET=0\|1                      |
 * | rotation.mode      | BURRTOOLS_ROT_MODE=off\|fast\|balanced\|slow     |
 * | rotation.closedForm | BURRTOOLS_ROT_CLOSED_FORM=0\|1                    |
 * | rotation.pivotRows | BURRTOOLS_ROT_PIVOT_ROWS=0\|1                     |
 * | rotation.buckets   | BURRTOOLS_ROT_BUCKETS=0\|1                        |
 *
 * rotation.mode only says how turns are decided when a front end turns
 * rotation moves on (burrTxt -R, the GUI, Python); off then means none.
 *
 */
struct solverConfig_t {
  std::optional<unsigned int> threads;
  std::optional<bool> bitParallel;
  std::optional<bool> rangeSymmetryBreaker;
  std::optional<bool> mergeColumns;
  std::optional<vectorIsa_e> vector;
  std::optional<bool> disassemblerVector;
  std::optional<bool> closure16;
  std::optional<bool> pairReuse;
  std::optional<bool> groupMasks;
  std::optional<bool> skipKnownStates;
  std::optional<bool> sharedMovementCache;
  std::optional<bool> coverPrecheck;
  std::optional<bool> transposedCover;
  std::optional<bool> constructiveDisjunction;
  std::optional<bool> lastPieceScan;
  std::optional<bool> rowOrder;
  std::optional<bool> disassemblerPool;
  std::optional<uint64_t> huangMemoryMB;
  std::optional<unsigned int> splitFanout;
  std::optional<bool> donate;
  std::optional<unsigned long> donateEvery;
  std::optional<bool> threadBudget;
  rotationConfig_t rotation = {};

  /** the most threads a front end or BURRTOOLS_THREADS may ask for */
  static constexpr unsigned int maxThreads = 4096;

  solverSettings_t resolve(void) const;
};

#endif
