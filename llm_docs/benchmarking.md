# Benchmarking & Performance Verification

Always use the standardized benchmark infrastructure in [`bench/`](bench/) to validate optimizations across the full puzzle corpus. **Never benchmark on a single puzzle in isolation and extrapolate results.** All AI agents working on performance optimizations in this repository MUST follow this protocol.

### Standardized Tooling

- **[`bench/bench_solve.py`](bench/bench_solve.py)**: Interleaved, multi-run A/B testing measuring wall time, user/sys CPU time, multi-core utilization, and peak RSS across the 10-puzzle curated corpus.
- **[`bench/run_suite.sh`](bench/run_suite.sh)**: Shell wrapper for automated full-suite regression and speedup reporting.
- **[`bench/run_snapshot.sh`](bench/run_snapshot.sh)** (`just bench`): Single-commit snapshot over the fixed corpus (including the Jack Krijnen Supernova problems), always with disassembly. Stores point-in-time measurements as `bench/results/results_<timestamp>_<hash>[-dirty]_<subject-slug>.csv` for later comparison.

### Point-in-Time Snapshots and Regression Checks Without Old Code

`just bench` records the current commit's solver performance (3 runs per puzzle by default) into a self-identifying CSV under [`bench/results/`](bench/results/). Because each file carries its timestamp, git hash, and commit subject in its name, a later commit can be regression-checked by diffing its snapshot against a stored older one — no checkout, rebuild, or re-run of the old code needed. Each CSV additionally starts with `#`-prefixed provenance lines (UTC timestamp, mode/binaries, full git commit + subject, clean/dirty worktree state, hostname + CPU count, runs/timeout/threads/disassemble settings) written by `bench_solve.py`, so a stored file is interpretable on its own:

```bash
just bench                                   # snapshot current HEAD (builds first), then compare against previous snapshot
just bench --runs 5                          # more runs per puzzle
just bench --threads 1                       # single-thread throughput snapshot
just bench --runs 1 <puzzle>...              # one-off subset (replaces corpus)
just bench --no-compare                      # snapshot only, skip the comparison

# Compare two snapshots (CSVs share the same header/column layout):
diff bench/results/results_20260923_114837_4280734-*.csv \
     bench/results/results_20260924_090112_*.csv
```

Caveats: snapshots from different machines are not comparable (absolute times depend on hardware); correctness columns (assemblies/solutions/iterations) in the CSV double as the regression signal and are machine-independent. A `-dirty` suffix marks runs from a worktree with uncommitted changes.

**Benchmarks must use the release binary.** `just bench` builds and measures `build-rel/burrTxt` (`--buildtype=release -Db_ndebug=true` via `just build-release`). Never publish timings from the default `build/` dir: it carries `_GLIBCXX_ASSERTIONS` and live `bt_assert` checks, which cost ~15–30% solver time in the exact-cover hot loops (every `vector::operator[]` gains a bounds check). See `design/2026-09-24-benchmark-speedup-analysis.md` §7. The same applies to hand-rolled A/B comparisons: build both binaries with `-Db_ndebug=true`, or the numbers measure assertion overhead instead of your change.

### Solver Settings and Their Environment Variables

Solver hyperparameters and A/B toggles live in one configuration object, `solverConfig_t` (`src/lib/solver_config.h`, which also has the field-to-variable table). A front end sets the fields it chooses (burrTxt from its flags, the GUI from its preferences, Python from `solve()` arguments) and passes the result of `resolve()`, a `solverSettings_t`, when it creates the solver; every field it leaves unset comes from the environment variable below, else the default. The settings are a required constructor argument; the solver itself never reads the environment, all parsing is in `solver_config.cpp`. Tests create solvers with `bttest::settings()` (the defaults, changed per scope by `bttest::ScopedSettings`), never through the environment; only `test_solver_config.cpp` sets variables. Values are `0|1` for switches (no `NO_` prefixes), an unparsable value is an error, so is a `BURRTOOLS_VECTOR` cap the CPU doesn't have, and so is a name 0.8 shipped (`BURRTOOLS_NO_SIMD` and friends, even set empty), with the new name in the message. So a mistyped value never silently benchmarks the default. A mistyped *name* is still ignored: check the spelling against the table.

The engine-selection toggles (`BURRTOOLS_BITPARALLEL`, `BURRTOOLS_HUANG_MEM_MB`) apply to fresh runs only: a resumed search keeps the engine that saved its remainder (its seeds carry the engine type), because the seeds are only valid for that engine. There is one assembler, `assembler_1_c`, with three exact cover engines: `TransposedBitCover` (column-major bit-parallel, see `BURRTOOLS_TRANSPOSED_COVER`) where it is expected to be fastest, `SimdHuangCover` (row-major bit-parallel) wherever else the matrix fits it, Dancing Cells (`CellsCover`) for every other matrix. `BURRTOOLS_SPLIT_BREADTH_FIRST` and `BURRTOOLS_SPLIT_ORDER` no longer exist; setting either is an error.

| Environment Variable | Effect | Purpose |
| :--- | :--- | :--- |
| `BURRTOOLS_BITPARALLEL=0\|1` | `0` disables the SIMD bit-parallel engine (`SimdHuangCover`), so every problem runs on Dancing Cells (`CellsCover`). With `1` (default) the bit-parallel engine runs wherever the matrix fits it (up to 32,768 columns after merging, within the `BURRTOOLS_HUANG_MEM_MB` budget, and not variable voxels together with piece ranges) and Dancing Cells runs elsewhere. | Measure the speedup of the SIMD bit-parallel exact cover against the Dancing Cells baseline. |
| `BURRTOOLS_RANGE_SYMBREAK=0\|1` | `0` restores the old matrix of `assembler_1_c` for puzzles with piece ranges: no piece restricted to break the result's symmetry. It changes the matrix, so only for fresh searches; a saved search continues only under the value it started with, and is refused under the other. | A/B the symmetry breaker for range puzzles (Lomino 11x11: about 4x fewer search nodes), and check that assembly counts do not change. |
| `BURRTOOLS_MERGE_COLUMNS=0\|1` | `0` gives the exact cover engines one column per voxel. With `1` (default) `assembler_1_c::engineColumns` merges voxel columns covered by exactly the same rows into one (not hole, shape or range columns), which shrinks every row and the bit-parallel engine's tier; the matrix itself, `reduce()` and saved searches are unchanged. Same results and the same search tree either way. A saved bit-parallel search always continues merged, so compare fresh searches. | A/B the merge (RhombicDodecahedraBox: 192 voxel columns per dodecahedron natively, 384 on NG's grid). |
| `BURRTOOLS_VECTOR=auto\|scalar\|avx2\|avx512\|neon` | The most of the vector instructions a run may use, in every exact cover engine and the disassembler closure. `auto` takes what the CPU has; naming an instruction set the CPU lacks is an error. `scalar` is the portable 64-bit word loop on every architecture; `avx2` keeps AVX2 but not AVX-512. | `scalar` isolates algorithmic gains (0-cost backtracking, cache locality) from intrinsics on x86 and ARM alike; `avx2` isolates AVX-512's gain. |
| `BURRTOOLS_DISASM_VECTOR=0\|1` | `0` disables vector instructions in the disassembler's Roy-Floyd-Warshall closure only. | Measure pure disassembler vector speedup. |
| `BURRTOOLS_COVER_PRECHECK=0\|1` | `0` finds the bit-parallel assembler's dead ends (a required voxel or too many holes no active row can fill) from the column counts; with `1` (default) they are found first on the OR of the active rows' voxel masks, and the counts are made only for nodes that survive. Same results and iterations. | A/B the bit-parallel search's per-node cost. |
| `BURRTOOLS_TRANSPOSED_COVER=0\|1` | `0` disables the column-major bit-parallel engine (`TransposedBitCover`), keeping `SimdHuangCover`. With `1` (default), matrices with 512 to 16,384 rows and at most 1024 columns run on it when they limit the empty holes, or else when `rows >= 8 * cols`; repeated pieces are fine, variable voxels together with optional pieces are not. With a hole limit it changes to a row-major leaf search when few rows are left. | A/B column-major vs row-major bit-parallel exact cover (Lomino 9–15, Hollow Pyramid). |
| `BURRTOOLS_CONSTRUCTIVE_DISJUNCTION=0\|1` | `0` disables tiered constructive disjunction pruning inside `TransposedBitCover`. With `1` (default), upper/mid search levels eliminate active rows conflicting with every remaining option of small required columns. | A/B constructive disjunction tree pruning vs pure MRV + unit propagation. |
| `BURRTOOLS_LAST_PIECE_SCAN=0\|1` | `0` makes the leaf search of `TransposedBitCover` look for the last piece like for any other. With `1` (default), where every solution has the same number of pieces, the rows that complete one are listed in a single pass. Same results, fewer iterations. | A/B the last step on puzzles with many assemblies (LogisTIC, Burr-Glar). |
| `BURRTOOLS_ROW_ORDER=0\|1` | `0` keeps the rows of `TransposedBitCover` in the order the assembler adds them (piece by piece). With `1` (default) they are ordered by the first voxel they cover, so blocks of rows die together and are skipped. Same assemblies, found in another order. | A/B the row order on tall matrices (TheCube, Tipperary, Lomino). |
| `BURRTOOLS_SHARED_MOVEMENT_CACHE=0\|1` | `0` gives every disassembly worker its own movement cache as before; with `1` (default) the workers of a pool share one (lock-free lookups, sharded inserts). Same results. | A/B memory (the caches were most of a disassembling run's heap, once per worker) and the cost of sharing. |
| `BURRTOOLS_CLOSURE16=0\|1` | `0` runs the disassembler's vector closure in 32-bit lanes as before; with `1` (default) it runs in 16-bit lanes (AVX2: 16, AVX-512BW: 32), rows padded so there is no scalar tail. Exact either way: the values are at most 32000, and a block holding more takes the 32-bit kernels. | A/B the narrow closure. |
| `BURRTOOLS_PAIR_REUSE=0\|1` | `0` lets the disassembler reuse the pair distances of the state analysed before only when that is the parent, which breadth first it rarely is. With `1` (default) it compares with whatever state came before and looks up the pairs that differ (a third or less). Same results. | A/B the movement cache lookups. |
| `BURRTOOLS_GROUP_MASKS=0\|1` | `0` finds the pieces that move together as before: from the closure of the pair distances (see `BURRTOOLS_CLOSURE16`), building a node for every candidate. With `1` (default) from bit masks over the distances themselves, without the closure, a node only for candidates not listed yet. Puzzles on the cylinder grid and with more than 64 pieces always go the old way. Same moves in the same order. | A/B the move search. |
| `BURRTOOLS_SKIP_KNOWN_STATES=0\|1` | `0` makes a node for every move the disassembler finds and looks that up among the states it has seen, as before. With `1` (default) slides are looked up first, by a hash updated from the state they start at. Only with `BURRTOOLS_GROUP_MASKS=1`. Same disassemblies. | A/B the search among seen states. |
| `BURRTOOLS_DISASM_POOL=0\|1` | `0` disables the multi-threaded disassembly pool, running disassemblies synchronously. | Measure speedup and scaling of the parallel disassembly pool against the synchronous baseline. |
| `BURRTOOLS_THREADS=N` | Worker threads (default: `hardware_concurrency`, clamped to `assembler_c::MAX_THREADS`). **Note:** the assembler and the disassembly pool each get N, so `N` may yield `2N` workers overall. burrTxt `-t`, the GUI's setting and Python's `threads=` override it. | Measure thread scaling curves (e.g. 1, 2, 4, 8 cores). |
| `BURRTOOLS_HUANG_MEM_MB=N` | The bit-parallel engine's memory budget in MB (default 256; `0` disables it via the budget, so every matrix runs on Dancing Cells). | A/B bit-parallel against Dancing Cells near the refusal threshold without rebuilding. |
| `BURRTOOLS_DONATE=0\|1` | `0` disables split on demand in both engines: running tasks no longer hand their shallowest open level to waiting siblings, so tasks run as seeded. See `design/2026-10-17-split-on-demand.md`. | A/B donation against seeded tasks: tail idle time and wall time on skewed puzzles. |
| `BURRTOOLS_THREAD_BUDGET=0\|1` | `0` runs the assembly and disassembly pools without the shared thread budget (`src/lib/thread_budget.h`). | A/B capped vs uncapped scheduling. |
| `BURRTOOLS_ROT_MODE=off\|fast\|balanced\|slow` | How rotation moves decide turns where the front end turns them on without choosing a mode (`burrTxt -R` alone; `-R fast` etc., the GUI's choice and Python's `rotations` choose). Default `balanced`. See `design/2026-10-19-rotation-moves.md`, "Rotation modes". | A/B the modes' turns and cost. |
| `BURRTOOLS_ROT_STATS=1` | burrTxt prints per problem how turns were decided (candidates, family, gate, planner answers and seconds). | Count what the planner does. |
| `BURRTOOLS_ROT_CLOSED_FORM=0\|1` | `0` measures the distance of two cubes, one turned, from all their corners and edges, as before. With `1` (default) as that of a point from the sum of the two outlines. Same up to rounding. | A/B the tables and the planner of rotation moves. |
| `BURRTOOLS_ROT_PIVOT_ROWS=0\|1` | `0` asks every pair of pieces at every pivot whether one blocks the other, as before. With `1` (default) a row of pivots is filled from the pairs' bits. Same moves in the same order. | A/B the search for turns. |
| `BURRTOOLS_ROT_BUCKETS=0\|1` | `0` lets the planner of balanced and slow search its boxes in exact order of distance, with a priority queue. With `1` (default) in rough order, by buckets, and only the chain found is traced back exactly. Same answers and paths. | A/B the planner. |

### Running an Interleaved A/B Benchmark

New solver optimizations MUST ship a runtime toggle (a `solverConfig_t` field with its `BURRTOOLS_` variable, e.g. `BURRTOOLS_BITPARALLEL=0`) enabling clean, interleaved A/B benchmarking from the exact same build without recompilation.

To compare an optimization against the baseline using `bench/bench_solve.py`:

```bash
# 1. Create a wrapper for the baseline (e.g. Dancing Cells only)
cat << 'EOF' > build/burrTxt-base
#!/bin/sh
exec env BURRTOOLS_BITPARALLEL=0 $(dirname "$0")/burrTxt "$@"
EOF
chmod +x build/burrTxt-base

# 2. Run interleaved comparison across the entire curated corpus
#    --no-disassemble: isolate assembler performance
#    --threads 1: test single-thread throughput (omit for all-core parallel test)
python3 bench/bench_solve.py --ab build/burrTxt-base build/burrTxt --no-disassemble --runs 3

# 3. Clean up the wrapper
rm build/burrTxt-base
```
