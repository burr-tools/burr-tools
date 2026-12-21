# Exact-Cover Solver Optimizations, Dead Ends, and ARM64 NEON Plan

**Date:** 2026-12-21
**Base:** `solver-merge/18-perf` (`3d760fe16`)
**Branches:**
- `feat/transposed-bit-cover` (`e6c96cf10`, `4cb29c333`) — new column-major `TransposedBitCover` engine + Constructive Disjunction (CD)
- `feat/simd-huang-perf` (`b4eb150b6`, `f7af61eb0`, `b8d19c0c8`, `9c9f7375b`) — `SimdHuangCover` + `TransposedBitCover` SIMD optimizations stacked on top of `feat/transposed-bit-cover`
- `feat/exact-cover-algo` (`daf7b7623`..`265c93202`) — Shared Adaptive Lock-Free UNSAT TT, non-Lomino `SimdHuangCover`/assembly optimizations, Hybrid Column-Major + L1 Row-Major Leaf `TransposedBitCover` (with holes & multi-copy shapes), O(1) `mirrorInfo_c` + `assembly_c::transform` / `smallerRotationExists`, and `CellsCover` giant-matrix optimizations

---

## 1. Summary of Results (x86-64, Intel i7-1185G7, 4 cores, AVX-512)

All timings are release builds (`--buildtype=release -Db_ndebug=true`), interleaved A/B medians via `bench/bench_solve.py --no-disassemble --runs 2`, with 100% identical assembly counts across all runs.

### Curated 19-puzzle corpus (`3d760fe16` -> `f7af61eb0`)

| Puzzle | Engine | `18-perf` | Wave 1 (`b4eb150b6`) | Wave 2 (`f7af61eb0`) | Speedup vs `18-perf` |
| --- | --- | ---: | ---: | ---: | ---: |
| Tipperary | `SimdHuangCover` | 15.21 s | 10.35 s | **5.17 s** | **2.94x** |
| JiminyJack | `SimdHuangCover` | 8.29 s | 5.96 s | **2.83 s** | **2.93x** |
| TheCube | `SimdHuangCover` | 2.69 s | 1.78 s | **0.93 s** | **2.89x** |
| Third_Times_the_Charm | `SimdHuangCover` | 0.56 s | 0.29 s | **0.21 s** | **2.66x** |
| CondorsPeeper:1 | `SimdHuangCover` | 0.19 s | 0.15 s | **0.09 s** | **2.12x** |
| Burrly Sane for Professionals | `SimdHuangCover` | 0.13 s | 0.10 s | **0.06 s** | **2.11x** |
| kangaroo | `SimdHuangCover` | 0.13 s | 0.11 s | **0.07 s** | **1.82x** |
| SolidSixPieceBurrs *(range col)* | `SimdHuangCover` | 0.15 s | 0.13 s | **0.14 s** | 1.05x |
| CD_Pack *(range col)* | `SimdHuangCover` | 0.12 s | 0.10 s | **0.12 s** | 0.97x |
| Lomino:5 | `TransposedBitCover` | 62.38 s | 6.01 s | **6.05 s** | **10.32x** |
| Lomino:4 | `TransposedBitCover` | 3.29 s | 0.41 s | **0.42 s** | **7.84x** |
| Lomino:3 | `TransposedBitCover` | 0.98 s | 0.24 s | **0.24 s** | **4.15x** |
| Lomino:0 / 1 / 2 | `TransposedBitCover` | 0.57 s | 0.14 s | **0.14 s** | **4.07x** |
| Remaining 4 tiny puzzles | `SimdHuangCover` | 0.07 s | 0.06 s | **0.08 s** | ~1x |
| **13 `SimdHuangCover` puzzles sum** | | **27.54 s** | **19.01 s** | **9.70 s** | **2.84x** |
| **All 19 corpus puzzles sum** | | **94.76 s** | **25.44 s** | **16.53 s** | **5.73x** |

### Hollow Pyramid (`arne-docs/hollowpyramid.xmpuzzle`, `TransposedBitCover`)
- 19-piece sub-pyramid (`t=4`): `7.11 s` (9.87M nodes) -> `1.47 s` CD=0 (7.92M) / `1.59 s` CD=1 (0.87M, **4.5x**, 11.3x fewer nodes)
- 20-piece sub-pyramid (`t=4`): `~110 s` -> `16.32 s` CD=0 (94.9M) / `15.99 s` CD=1 (17.5M, **~7x**)
- 25-piece full pyramid (`t=4`, 10 s throughput): `1.26 M/s` -> `5.93 M/s` CD=0 / `4.25 M/s` CD=1

### Full 19-puzzle curated corpus under `BURRTOOLS_VECTOR=avx2` (Zen 3 / Intel 12th–15th gen target)

Interleaved A/B via `BURRTOOLS_VECTOR=avx2 python3 bench/bench_solve.py --no-disassemble --runs 2` (same 4-core host, 100% identical assembly counts):

| Puzzle | Engine | `18-perf` (AVX2) | New HEAD (AVX2) | Speedup (AVX2) | New HEAD (AVX-512) | AVX2 / AVX-512 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Tipperary | `SimdHuangCover` | 15.33 s | **6.55 s** | **2.34x** | 5.17 s | 1.27x |
| JiminyJack | `SimdHuangCover` | 8.40 s | **3.51 s** | **2.39x** | 2.83 s | 1.24x |
| TheCube | `SimdHuangCover` | 2.77 s | **1.34 s** | **2.06x** | 0.93 s | 1.44x |
| Third_Times_the_Charm | `SimdHuangCover` | 0.46 s | **0.25 s** | **1.84x** | 0.21 s | 1.19x |
| CondorsPeeper:1 | `SimdHuangCover` | 0.19 s | **0.12 s** | **1.63x** | 0.09 s | 1.33x |
| Burrly Sane for Professionals | `SimdHuangCover` | 0.14 s | **0.07 s** | **1.99x** | 0.06 s | 1.17x |
| kangaroo | `SimdHuangCover` | 0.16 s | **0.08 s** | **2.06x** | 0.07 s | 1.14x |
| CD_Pack *(range col)* | `SimdHuangCover` | 0.13 s | **0.06 s** | **2.09x** | 0.12 s | 0.50x |
| Lomino:5 | `TransposedBitCover` | 62.91 s | **8.16 s** | **7.71x** | 6.05 s | 1.35x *(1.18x t=1)* |
| Lomino:4 | `TransposedBitCover` | 3.65 s | **0.28 s** | **13.28x** | 0.42 s | 0.67x *(1.31x t=1)* |
| Lomino:3 | `TransposedBitCover` | 1.08 s | **0.10 s** | **11.32x** | 0.24 s | 0.42x |
| **13 `SimdHuangCover` puzzles sum** | | **27.81 s** | **12.20 s** | **2.28x** | **9.70 s** | **1.26x** |
| **All 19 corpus puzzles sum** | | **96.02 s** | **21.03 s** | **4.57x** | **16.53 s** | **1.27x** |

### Cross-ISA A/B on `TheCube` (`burrTxt -N -R`, 4 threads, 9,728 assemblies)
- `BURRTOOLS_VECTOR=scalar`: `3.30 s` -> `2.78 s` (**1.19x**)
- `BURRTOOLS_VECTOR=avx2`: `2.58 s` -> `1.31 s` (**1.97x**)
- `BURRTOOLS_VECTOR=avx512`: `2.58 s` -> `0.88 s` (**2.93x**)

### End-to-End 18-Puzzle Multi-Archetype Interleaved A/B (`4cb29c333` -> `265c93202`, `t=4`)

Release builds (`--buildtype=release -Db_ndebug=true --werror`), interleaved A/B on the same 4-core i7-1185G7 host, **100% identical assembly counts** on every puzzle and ISA:

| Puzzle | Archetype | Asms | `4cb29c333` (AVX-512) | `265c93202` (AVX-512) | Speedup (AVX-512) | `4cb29c333` (AVX2) | `265c93202` (AVX2) | Speedup (AVX2) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Tipperary | Holed + multi-copy burr | 519,827 | 13.639 s | **2.166 s** | **6.30x** | 14.125 s | **2.909 s** | **4.86x** |
| JiminyJack | Holed + multi-copy burr | 180,516 | 6.835 s | **0.521 s** | **13.12x** | 7.562 s | **0.654 s** | **11.56x** |
| Coburra | Holed + multi-copy burr | 10,063 | 2.810 s | **0.020 s** | **138.05x** | 2.974 s | **0.027 s** | **108.78x** |
| Hog Burr | Holed burr (`max=1`) | 646,056 | 10.389 s | **1.891 s** | **5.49x** | 10.924 s | **2.195 s** | **4.98x** |
| Burr-Glar | Holed burr (`max=1`) | 3,126,313 | 5.711 s | **2.145 s** | **2.66x** | 5.207 s | **2.309 s** | **2.26x** |
| Second_Time_Lucky | 8x8x8 holed + multi burr | 12,864 | 5.678 s | **0.581 s** | **9.78x** | 5.608 s | **0.957 s** | **5.86x** |
| Third_Times_the_Charm | 8x8x8 holed + multi burr | 71 | 0.586 s | **0.099 s** | **5.94x** | 0.480 s | **0.268 s** | **1.79x** |
| TheCube | Holed + multi-copy burr | 9,728 | 2.782 s | **0.841 s** | **3.31x** | 2.588 s | **1.267 s** | **2.04x** |
| Alpaca | Holed burr (`max=1`) | 675 | 1.214 s | **0.161 s** | **7.55x** | 1.230 s | **0.183 s** | **6.71x** |
| frog | Holed burr (`max=1`) | 1,307,732 | 0.958 s | **0.567 s** | **1.69x** | 1.011 s | **0.613 s** | **1.65x** |
| iceburrg | Holed burr (`max=1`) | 425,202 | 0.289 s | **0.200 s** | **1.44x** | 0.369 s | **0.243 s** | **1.52x** |
| SolidSixPieceBurrs | Holed + multi-copy burr | 588 | 0.141 s | **0.068 s** | **2.08x** | 0.150 s | **0.062 s** | **2.42x** |
| PackTIC_5:1 | Variable-box TIC | 9,782,411 | 4.149 s | **3.255 s** | **1.27x** | 3.166 s | **2.996 s** | **1.06x** |
| LogisTIC:1 | Variable-box TIC | 7,878,616 | 3.135 s | **2.962 s** | **1.06x** | 2.852 s | **2.647 s** | **1.08x** |
| GalacTIC:1 | Variable-box TIC | 1,118,854 | 0.501 s | **0.384 s** | **1.30x** | 0.517 s | **0.345 s** | **1.50x** |
| RhombicDodecahedraBox | Pure packing | 22,344 | 0.485 s | **0.252 s** | **1.92x** | 0.495 s | **0.275 s** | **1.80x** |
| **Non-Lomino (16 puzzles)** | | | **59.302 s** | **16.113 s** | **3.68x** | **59.259 s** | **17.949 s** | **3.30x** |
| Lomino:5 | Optional-piece packing | 7 | 5.819 s | **5.087 s** | **1.14x** | 18.097 s | **7.134 s** | **2.54x** |
| Lomino:6 | Optional-piece packing | 5 | 17.996 s | **14.849 s** | **1.21x** | 62.947 s | **22.298 s** | **2.82x** |
| **All 18 puzzles sum** | | | **83.118 s** | **36.049 s** | **2.31x** | **140.302 s** | **47.381 s** | **2.96x** |

*Incremental win of Hybrid `TransposedBitCover` (`a72af5140`) over tuned `SimdHuangCover` (`0209ba914`) across the 10 holed/multi-copy burrs: `16.32 s -> 8.31 s` (**1.96x** AVX-512) and `20.93 s -> 11.89 s` (**1.76x** AVX2) — with `Coburra` **40.5x**, `JiminyJack` **5.40x**, `Tipperary` **2.06x**, `Hog Burr` **1.98x**, `Alpaca` **1.97x**, `SolidSix` **1.49x**, `Second_Time_Lucky` **1.31x–1.46x**.*

### Streaming / Large-Matrix & Special-Archetype Probes (`t=4`, 3 s window)
- **`cube90`** (`CellsCover`, 1.32M rows, 27M cells): `432–621 -> 2,064–2,554` iterations (**4.5x–5.2x** faster).
- **`cylindrical 18 - small:0`** (`HMR`: holes + multi-copy + range, `CellsCover` + symmetry dedup): `21,708 -> 46,060` assemblies (**2.12x**), `1.38M -> 2.41M` iterations (**1.75x**).
- **`cylindrical 18 - small:1`** (`.MR`: multi-copy + range): `5.38M -> 8.36M` iterations (**1.55x**).
- **`Hollow Pyramid`** (`TransposedBitCover`, pure column-major): `HP-19` `1.25 s` (`t=4`), `HP-20` `13.2–14.7 s` (`t=4`, zero regression).

### Verification Summary (`265c93202`)
- **Release (`--werror`):** AVX-512 `[transposed],[huang],[simd],[cells],[assembler],[resume],[parallel],[config],[envvars]` — **154/154 test cases passed**; AVX2 `[transposed],[cells],[resume]` — **64/64 test cases (90,293 assertions) passed**; `*progress*` — **5/5 consecutive runs passed (1,281 assertions in 30 test cases)**.
- **TSan (`-Db_sanitize=thread -Dwerror=true`):** `[transposed],[cells]` (29 test cases, 2,869 assertions) + 4-thread `burrTxt` on `SolidSixPieceBurrs`, `Coburra`, `Alpaca`, `Tipperary`, `cyl18:0` — **zero data races**.
- **ASan + UBSan (`-Db_sanitize=address,undefined`):** `[transposed],[cells]` (29 test cases, 2,869 assertions) + 4-thread `burrTxt` on `SolidSixPieceBurrs`, `Coburra`, `Alpaca`, `cyl18:0` — **zero memory errors, leaks, or UB**.

---

## 2. What Worked (Summary of Commits)

1. **`e6c96cf10` + `4cb29c333` (`TransposedBitCover`)**:
   - Column-major bit-parallel engine for tall, sparse 0/1 packing matrices (`VX_VARIABLE == 0`, `max == 1`, `min in {0, 1}`, `cols <= 1024`, `512 <= rows <= 16384`, `rows >= 8 * cols`).
   - Stack-allocated active-row bitsets across 4 row tiers (2048/4096/8192/16384), chunk activity mask skipping empty 512-bit blocks, branchless `countColCap2` (0 / 1 / >=2 without popcount when `minS == 2`), precomputed `rowKill` cache, and tiered Constructive Disjunction (CD) gated by piece conflict density (`avgRowLen`).
   - Explicit `STEP_DISCARD` (0) / `STEP_SELECT` (1) seeds (`ptype == 4`) so donations and pause/resume are independent of CD and ISA.
2. **`b4eb150b6` (`SimdHuangCover` Wave 1)**:
   - SoA row layout (`row_masks[]` 64B-aligned + `uint16_t row_shape_id[]`), eliminating `alignas(64)` metadata padding.
   - Fused `cover_precheck` (`reach` OR) + per-shape counts + range sum directly inside `filterRows()` in registers.
   - Compact `uint16_t req_voxel_cells[]`, O(1) `col_weights` updates, in-place `SimdBitset` ops, and hardware `popcnt` / `avx512vpopcntdq` (in both `SimdHuangCover` and `TransposedBitCover`).
3. **`f7af61eb0` (`SimdHuangCover` Wave 2)**:
   - `FastU32Vec` with zero-init-free `reserve()` + 1 trailing slack element for branchless raw-pointer output (`*out_p = idx; out_p += keep;`).
   - Per-shape contiguous slicing (`scratch_shape_off`) verified in `addRow()`: skips full `chosen_shape` in O(1), binary-searches monotonic slices via `upper_bound`, runs a 100% branchless AVX-512 / AVX2 filter + masked reach-OR loop on all other slices, and narrows shape-pivot loops in `search()`.
   - AVX-512BW bit-sliced voxel MRV (`countVoxelMrvAvx512Bw`) accumulating 64 column counts per `vpaddb` (`_mm512_mask_sub_epi8`) directly in ZMM registers (`uint8_t[64]` for `<= 255` active rows, widened in 255-row blocks to `uint16_t[32] x 2` for `<= 65535` rows), with horizontal vector min + masked compare preserving exact tie-breaking order.

4. **AVX2 gap-closing wave (`SimdHuangCover` + `TransposedBitCover`)**:
   - `SimdHuangCover::countVoxelMrvAvx2`: shuffle-free dword-broadcast bit expansion (`vpbroadcastd` + `vpand` + `vpcmpeqb` + `vpsubb` with permuted bit mask `0x01010101..0x80808080`, zero `vpshufb` in the inner loop, exact tie-breaking mapped back once per node via `orig = ((l & 3) << 3) | (l >> 2)`).
   - `SimdHuangCover::filterRowsAvx2`: 100% branchless `N_VEC == 1, 2, 4` inner loops using an L1-resident `kKeepMask256[2]` table (avoiding `neg + vmovq + vpbroadcastq` domain crossings and Port-5 pressure).
   - `TransposedBitCover`: AVX2 `vpshufb` nibble-LUT `countColAvx2`, `chunkAndMaskAvx2` for `extractColRows`, and fast-skip `vpor + vptest` in `countColCap2Avx2`.

5. **Shared Adaptive Exact-Key UNSAT Transposition Table (`TransposedBitCover`)**:
   - Lazily allocated (after 16,384 nodes per worker, so small puzzles allocate 0 bytes; `Lomino:4` stays at 12.2 MB RSS), 5.2 MB L3-resident (`64K` sets x 2 ways, 1024 cache-line-aligned `std::atomic_flag` try-lock shards, zero blocking, 100% TSan + ASan/UBSan-clean, exact open-column + `rangeUsed` key verification).
   - Stores proven 0-solution post-UP states (`cost >= 8`, `openCount >= max(12, avgRowLen * 2)`), tracks per-frame `storeSafe` / `tainted` / `skipStore` so donated/rest tasks also populate the shared TT once their root discards are covered without any tainted CD eliminations or incomplete donated subtrees, and self-disables per worker when cost-weighted savings fall below `savedNodes * 3 < probes` (so low-duplicate puzzles like Hollow Pyramid pay ~0% overhead).
   - Results (`t=4` AVX-512): `Lomino:5` `6.28 s -> 4.11–4.30 s` (`5.19M -> 3.13M` iterations, **~1.46x** over tuned `TransposedBitCover`, **~14.5x** over `18-perf`); `Lomino:6` `18.5–19.4 s -> 14.32 s` (`15.59M -> 9.53M` iterations, **~1.33x** at `t=4`, **1.63x** at `t=1`: `60.44 s -> 37.08 s`); `HP-20` neutral (`13.37 s`, `1` assembly, `17.62M` iterations).

6. **Non-Lomino / Multi-Archetype Optimizations (`SimdHuangCover` + `assembler_1_c` + `assembly_c`)**:
   - **Voxel-only bit packing (`ebf4971b5`)**: `SimdHuangCover` now packs only voxel columns into `BitsetType` (`0..num_voxel_bits-1`, using a branchless `contiguous_voxel_bits` offset on the hot path) and selects the `SimdBitset` tier from `voxel_cols` instead of `num_columns`. Every 512-voxel 8x8x8 burr (`Second_Time_Lucky`, `Third_Times_the_Charm`) drops from `Simd1024 -> Simd512` (2x narrower), 256-voxel puzzles drop from `Simd512 -> Simd256`, and all burrs scan fewer 64-bit words in `countVoxelMrv`.
   - **Voxel-pivot early-break (`a3202bee0`)**: stops scanning `curr_active` once all `owned` rows covering a voxel pivot have been visited.
   - **Zero-allocation assembly construction & fast engine row precheck (`e6154c211`)**: `assembly_c::reserve()`, O(N) direct placement for unique-piece puzzles (skipping `stable_sort` and `assembly_c::sort`), zero-alloc stable insertion sort for multi-copy puzzles, and an O(num_shapes) row-count precheck before `engineColumns()` in `transposedEngineSupports()` / `canUseTransposed()` (cutting redundant 1.3M-row column-merge scans on `cube90`).
   - **Interleaved A/B across 14 diverse non-Lomino puzzles** (`t=4`, exact assembly parity):
     - AVX-512: `26.69 s -> 24.36 s` (**1.10x** overall; `Second_Time_Lucky` `1.58 s -> 0.84 s` **1.88x**, `Third_Times_the_Charm` `0.126 s -> 0.091 s` **1.39x**, `PackTIC_5:1` `3.95 s -> 3.28 s` **1.20x**, `Burr-Glar` `2.67 s -> 2.35 s` **1.13x**, `LogisTIC:1` `2.88 s -> 2.62 s` **1.10x**, `RhombicBox` **1.08x**, `Tipperary` **1.04x**).
     - AVX2: `30.79 s -> 28.54 s` (**1.08x** overall, **zero regressions** across all 14 puzzles; `Second_Time_Lucky` **1.67x**, `Third_Times_the_Charm` **1.41x**, `GalacTIC:1` **1.13x**, `frog` **1.12x**, `RhombicBox` **1.10x**, `Burr-Glar` / `Alpaca` **1.09x**).

7. **Hybrid Column-Major + L1 Row-Major Leaf Solver with Holes & Multi-Copy Shapes (`a72af5140`, `6c1802e72` in `TransposedBitCover`)**:
   - **Solves Dead End 3.16:** Uses column-major Constructive Disjunction (CD) at the top of the tree (cutting burr nodes **5x–499x**: `Coburra` 499x, `JiminyJack` 14.5x, `Alpaca` 12.8x, `Tipperary` 6.25x, `Hog Burr` 5.51x) and dynamically switches to an **L1-resident row-major leaf solver** once `nAct <= 512` (CD off) or `nAct <= 96` (CD on), eliminating the 68% column-scan bottleneck on sparse active sets.
   - **Row-major SIMD leaf kernels:** AVX-512BW (`vpaddusb` saturating byte) and AVX2 (`rmMrvAvx2`) MRV kernels + 256/512/1024-bit branchless `rmFilter*` kernels that compute `reach` simultaneously in registers for 2-cycle `openHoles & ~reach` hole dead-end detection.
   - **Holes & multi-copy shapes (`max > 1`, up to 64 multi-copy shapes, `max <= 255`):** 1-watched-row hole tracking + sticky `deadHoles` + forced-hole promotion in column-major `propagateFast`; excludes multi-copy shape columns from `rowKillBuf`/`rmConfBuf` until `shapeUsed == colMax`; tracks ancestor sibling discards in `State::discards` for sound parallel work-stealing donation & chained-stop save/resume (`ptype == 4`).
   - **Memory & cache engineering:** Separated `State::cmPool` with uninitialized `RowBits()`/`ColMask()` default ctors (eliminating 1–2.5 KB `rep stos` zero-fills on `emplace_back()`), preallocated uninitialized `rmPool`, and L3-aware `rowKillLimit = min(avgRowLen >= 16 ? 24MB : 16MB, huangMemoryBytes / 4)` (enables `rowKillBuf` on 18.2 MB `Second_Time_Lucky` while keeping 32 MB `HP-20` on L2-resident `colBits`).
   - **Routing invariant:** Routes `<= 640`-column holed & multi-copy burrs through the hybrid engine, while keeping no-hole exact cover (`HP-20`, `Lomino`) pure column-major (where `applyRow` is 4–8 instructions and `propagateFast` early-exits).
   - **Progress monotonicity fix (`6c1802e72`):** Passes raw `st.done` to `taskProgressUnits()` and skips zero-unit donations instead of mutating `total_tasks` mid-search.

8. **O(1) `mirrorInfo_c` Lookup & `assembly_c::transform` / `smallerRotationExists` (`b59b0c105`)**:
   - Profiling `cylindrical 18 - small:0` (`HMR`) showed **98.4%** of CPU was spent in symmetry deduplication (`mirrorInfo_c::getPieceInfo` 41.2%, `assembly_c::transform` + `smallerRotationExists` 57.2%) and only **1.6%** in `CellsCover::select`.
   - Replaced `mirrorInfo_c::getPieceInfo()` linear scan with an O(1) direct-indexed `byPiece` table (preserving first-entry semantics); hoisted `assembly_c tmp` and `selfSymmetries()` outside the rotation loop in `smallerRotationExists()`, skipped `t == 0` when `!complete`; cached result shape / part counts in `assembly_c::transform()`, added O(1) stack-allocated `slotToPart` for mirrored swaps, and skipped mirror-swap / `sort()` passes when unnecessary.
   - Speeds up `cylindrical 18 - small:0` by **2.12x** (assemblies/sec) and `cylindrical 18 - small:1` by **1.55x** (iterations/sec).

9. **`CellsCover` Giant Sparse Matrix Optimizations (`265c93202`)**:
   - Replaced `std::unordered_map<unsigned int, uint32_t> nodeToOpt` (1.32M heap hash nodes on `cube90`) with a dense flat `std::vector<uint32_t>` + overflow map fallback (`>= 64M`).
   - In `CellsCover::select()`: removes full columns from `st.act` in original order (preserving MRV tie-breaking), sorts full columns by ascending `st.size[j]` (hiding smallest columns first), skips redundant self-swaps via `hideExcept()`, and pipelines 3-stage `__builtin_prefetch` (`k-8 -> cellOpt`, `k-4 -> optStart`, `k-2 -> cellItem/st.pos`) gated on `cellItem.size() >= 262,144`.
   - Speeds up giant `cube90` (1.32M rows, 27M cells) by **4.5x–5.2x** with zero regression on small matrices.

---

## 3. What Was Tried and Did NOT Help (Avoid Re-Trying)

### 3.1 Forced-hole MRV promotion in `SimdHuangCover`
- **Idea:** When `countMissingFast(pre->reach, hole_mask) == holes`, every remaining coverable variable voxel (hole) is *forced* to be filled (none can stay empty), so promoting those hole columns into MRV pivot selection could shrink the search tree.
- **Result:** **Reverted — 8–12% slower wall time on burrs** (`Tipperary`, `JiminyJack`, `TheCube`).
- **Why:** On real burrs, `miss_holes == holes` only reduced search nodes by **0.001%–1.1%**, while forcing the solver off the tight required-voxel-only counting path (which only touches `req_voxel_cells` / `required_voxels` words) onto counting all variable-voxel holes as well.

### 3.2 Common-column-only Constructive Disjunction in `TransposedBitCover`
- **Idea:** Instead of intersecting full `rowKill[r]` across the candidate rows of a small column `c`, only intersect columns shared by all candidates of `c`.
- **Result:** **Reverted — slower than batched `nobreak` full `rowKill` CD.**
- **Why:** Much weaker propagation (misses indirect row-pair kills across distinct columns) while still paying per-candidate column scanning overhead.

### 3.3 Size-tier early-break CD in `TransposedBitCover`
- **Idea:** Sort CD candidate columns by size and break out of the chunk loop early as soon as the running intersection `kill` becomes zero on a chunk, or tier CD rounds with early exits.
- **Result:** **Reverted — slower than the batched `nobreak` full `rowKill` loop.**
- **Why:** The early-exit branch inside the tight chunk loop mispredicts frequently and defeats vectorization / pipelining. Checking `active[ch]` once per chunk and computing the intersection across `k = 0..n-1` with minimal branches (`cdColKill` batched `nobreak`) was consistently faster.

### 3.4 Eager 2-row `k01` preload in `TransposedBitCover::cdColKill`
- **Idea:** Preload `rowKill[r0][ch] & rowKill[r1][ch]` together before checking whether `active[ch] & rowKill[r0][ch]` is already zero.
- **Result:** **Reverted — slower on L3-bound matrices (e.g. Hollow Pyramid, Lomino:5).**
- **Why:** When `rowKill[r0][ch]` already has zero overlap with `active[ch]` (the common case on sparse active bitsets), eagerly loading `rowKill[r1][ch]` triggers unnecessary L2/L3 cache line fetches.

### 3.5 Relying on `std::popcount` without `target("popcnt")` on x86-64
- **Finding:** Because release builds target baseline x86-64 without global `-mpopcnt` (per `llm_docs/ci_gates.md`), plain `std::popcount(uint64_t)` compiles to a **PLT call to libgcc `__popcountdi2`** in both `SimdHuangCover` and `TransposedBitCover`.
- **Fix (already landed):** Runtime-dispatched `__attribute__((target("popcnt")))` and `__attribute__((target("avx512f,avx512vpopcntdq")))` helpers. Do not remove these in favor of bare `std::popcount` on x86-64. (On ARM64, `cnt` is part of the mandatory base ISA, so `std::popcount` is already a hardware instruction there.)

### 3.6 Nested lambdas inside `__attribute__((target(...)))` SIMD functions
- **Finding (GCC 15):** Lambdas defined inside an `__attribute__((target("avx512f")))` or `__attribute__((target("avx2")))` function do **not** inherit the enclosing target attribute, causing `-Werror=psabi` and `inlining failed in call to always_inline '_mm256_or_si256': target specific option mismatch`.
- **Rule:** Keep SIMD inner loops inline (e.g. `segBeg[2]` / `segEnd[2]` segment loops) rather than helper lambdas.

### 3.7 Pure column-major routing for holed or multi-copy puzzles in `TransposedBitCover` *(Resolved by Hybrid Leaf Engine `a72af5140`)*
- **Original finding:** Pure column-major `TransposedBitCover` could not handle `VX_VARIABLE > 0` or `max > 1` cleanly, and even after adding 1-watched-row hole tracking (see 3.16), pure column-major spent 68% of CPU scanning sparse required columns when only 15–50 active rows remained.
- **Resolution:** Combining column-major CD at the top of the tree with an L1-resident row-major leaf solver (`nAct <= 512` / `96`) and multi-copy shape support (`a72af5140`) turned this into a **1.96x (AVX-512) / 1.76x (AVX2)** win over tuned `SimdHuangCover` across 10 burrs (up to **40.5x** on `Coburra`, **5.40x** on `JiminyJack`, **2.06x** on `Tipperary`). Pure no-hole exact cover (`Lomino`, `Hollow Pyramid`) must still stay pure column-major — enabling row-major crossover on no-hole puzzles regressed `Lomino:5` (`0.86x`) and `HP-20` (`0.90x`).

### 3.8 Conflict-directed `dom/wdeg` pivoting in `TransposedBitCover`
- **Idea:** Track per-column dead-end counts `colFail[c]` and choose the pivot minimizing `size / colFail[c]` (full `dom/wdeg`) or breaking `minS` ties by `colFail[c]`.
- **Result:** **Reverted.** Full `dom/wdeg` increased nodes **~5x** (`Lomino:5`: `5.19M -> 24.85M`, `5.22 s -> 14.55 s`; `Lomino:6`: `15.59M -> 80.17M`, `18.45 s -> 57.22 s`); tie-breaking only was neutral (`5.22 s` vs `5.26 s`).
- **Why:** Unlike CDCL SAT (where clauses are learned from conflicts), relaxing strict MRV on exact cover exponentially increases branching factor without learning clauses.

### 3.9 Connected-component cavity subset-sum pruning in `TransposedBitCover`
- **Idea:** Build the exact voxel neighbor graph from `voxel_c::getNeighbor(idx, 0, ...)`, self-verify every row is connected, and prune whenever an isolated component of unfilled voxels has size unreachable by a 128-bit subset-sum of unused piece sizes (or `C % uniformSize != 0` on Hollow Pyramid).
- **Result:** **Reverted.** Cut only **0.1%** of nodes on `Lomino:5/6` (`+0.4 s`) and **3.8%–4.7%** on `HP-19` / `HP-20` (`HP-20`: `13.45 s -> 14.16 s`).
- **Why:** Exact cover's `sz == 0` check + CD already catches almost every dead pocket via an uncoverable tip/corner voxel inside the pocket, so paying a bitset BFS on every surviving node costs more than the 0.1%–4.7% extra pruning.

### 3.10 Strong Constructive Disjunction / Failed-Literal Probing (1-step SAC) in `TransposedBitCover`
- **Idea:** At upper tree levels (`pct >= 50%..80%`), tentatively run `propagateFast()` on each candidate row `r_k` of small columns (`size <= 4..24`) and intersect `active &= union_k(bAct_k U bSol_k)`.
- **Result:** **Reverted.** Only cut **1.7%–5%** of nodes at upper levels (`HP-20`: `13.66 s -> 17.23 s`, `17.66M -> 17.35M`) and **14%** at `pct >= 50%` (`HP-19`: `1.30 s -> 1.61 s`).
- **Why:** At shallow depths, placing a single row rarely drops other columns to size 1, so `propagateFast` triggers almost zero unit propagation and `Strong CD` degenerates to the 0-step CD we already run.

### 3.11 Conflict-Directed Backjumping (CBJ) in `TransposedBitCover`
- **Idea:** Track exact ancestor-depth conflict bitmasks when columns hit `size == 0` in `propagateFast` and jump past irrelevant intermediate frames.
- **Result:** **Reverted.** Cut **< 0.05%** of nodes (`HP-19`: `880,378 -> 880,328`, `HP-20`: `17.656M -> 17.647M`, `Lomino:5`: `5.194M -> 5.194M`).
- **Why:** MRV + `tightHint` already keeps successive pivots tightly localized around the most recently placed piece, so dead ends almost always involve `frame[top - 1]`.

### 3.12 Exact-Key UNSAT Transposition Table in `SimdHuangCover` (on interlocking burrs)
- **Idea:** Cache 0-solution `(placed_voxels, shape_weights, range_weight)` states in `SimdHuangCover` for interlocking 3D burrs with holes (`Tipperary`, `JiminyJack`, `Hog Burr`, `Coburra`, `Alpaca`, `Burr-Glar`, `Second_Time_Lucky`, `TheCube`).
- **Result:** **Reverted.** Cut only **0%–15%** of nodes across all 9 interlocking burrs (net **0.76x–0.89x** slower due to probing/hashing cost); only pure-packing `RhombicBox` saw high reconvergence (**1.97x** fewer nodes, 1.15x faster).
- **Why:** Unlike optional-piece polyomino packing (`Lomino`), fixed-count interlocking burrs rarely reconverge on the exact same `(placed_voxels, shape_weights)` state.

### 3.13 Forced multi-copy shape propagation (`count == remaining_need -> metric = 1`) + monotonic tail cutoff in `SimdHuangCover`
- **Idea:** Prioritize multi-copy shapes whose surviving placement count equals their remaining need (`metric = 1`) and trim the last `remaining_need - 1` rows from monotonic shape-pivot slices.
- **Result:** **Reverted — 0.00% node reduction** across all 7 multi-copy burrs (`Tipperary`, `JiminyJack`, `Coburra`, `Second_Time_Lucky`, `Third_Times_the_Charm`, `TheCube`, `SolidSixPieceBurrs`).
- **Why:** Real multi-copy burrs almost always pivot on tight required voxels long before a multi-copy shape drops to `count == remaining_need`.

### 3.14 Row-major Constructive Disjunction (scalar and AVX-512) in `SimdHuangCover`
- **Idea:** Extract small columns (`2 <= cnt <= 4`) directly inside `countVoxelMrvAvx512Bw` and run a 100% branchless AVX-512 `cdFilterAvx512` pass eliminating active rows that conflict with all candidates of a small column.
- **Result:** **Reverted.** Cut **20%–40%** of nodes at `K=4` (up to **5.3x** on `Coburra` with multi-round `K=8`), but wall time was still **0.55x–0.82x** slower (`17.52 s -> 21.47 s` at `K=2`, `31.92 s` at `K=4`).
- **Why:** `SimdHuangCover`'s regular search node already costs only ~500 ns (`filterRowsAvx512` + `countVoxelMrvAvx512Bw`), so scanning `curr_active` 2–8 extra times per node inside row-major CD costs 2–3x a full search node — unlike column-major `TransposedBitCover`, where `cdColKill` processes 512 rows per single AVX-512 instruction.

### 3.15 Batched simultaneous multi-unit propagation & early shape-extinction abort in `SimdHuangCover`
- **Idea:** (a) Collect all `count == 1` shapes/voxels at a node simultaneously, check pairwise conflicts, and run one `filterRowsMultiAvx512` pass; (b) abort `filterRows` early when any required shape slice drops below `min_weight - col_weights`.
- **Result:** **Reverted.** (a) Multi-unit batching cut only **1%–4%** of nodes on burrs (net 0.98x overall); (b) shape-extinction abort added per-slice branches while most burr dead ends fail on required voxels or hole counts, not shape extinction (net 0.84x).

### 3.16 Pure column-major holed burrs (`holes > 0`) in `TransposedBitCover` *(Superseded by Hybrid Leaf Engine `a72af5140`)*
- **Idea:** Extend `TransposedBitCover` with 1-watched-row hole tracking (`holeWitness[h0]` checked in 1 cycle) + forced-hole promotion when `deadHoles == maxHoles` and route `max == 1` burrs with holes to pure column-major search.
- **Result:** **Reverted in pure column-major form.** Beat `SimdHuangCover` on `Alpaca` (**1.38x**, 17x fewer nodes), `Hog Burr` (**1.09x**, 3.13x fewer nodes), and `iceburrg` (**1.04x**), but regressed `Burr-Glar` (**0.62x**) and `RhombicBox` (**0.77x**).
- **Why:** `perf` on `Hog Burr` showed `cdColKill` was only 3.9% of CPU, while `propagateFast` was 68% of CPU scanning 205 required columns across 9 sparse chunks even when only 15–50 active rows remained (where row-major `SimdHuangCover` is ~10x faster per node). Adding the L1 row-major leaf crossover (`a72af5140`) fixed this completely.

### 3.17 `SimdHuangCover` saturating `vpaddusb` MRV (`nAct > 255`) + 2x unrolled `vpternlogq(0xF8)` `filterRowsAvx512`
- **Idea:** Replace 255-row `uint16_t` widening in `countVoxelMrvAvx512Bw` with saturating `vpaddusb`, and use 2x unrolled `vpternlogq(0xF8)` (`r | (b & keep)`) in `filterRowsAvx512`.
- **Result:** **Reverted.** Combined change regressed **0.94x** overall (`TheCube` 0.91x, `frog` 0.88x, `iceburrg` 0.86x, `RhombicBox` 0.46x due to `vpaddusb` saturation fallback / port pressure). Isolated `vpternlogq(0xF8)` on `N_VEC == 2` moved cycles by only `-0.45%` on `TheCube` (`7.283B -> 7.250B`) and `-0.49%` on `Second_Time_Lucky` (`7.717B -> 7.679B`) — within noise because `filterRowsAvx512` is already at IPC 2.8–3.3 and memory/port saturated.

### 3.18 Chunked early-exit in `countColAvx512Vpopcnt` (`TransposedBitCover`)
- **Idea:** Check `cur >= limit` via `_mm512_reduce_add_epi64(acc)` every 4 chunks when `limit < 64`.
- **Result:** **Reverted.** Increased `countColAvx512Vpopcnt` CPU share on `HP-19` from `12.23%` to `16.09%` (`+7%` total cycles) due to horizontal reduce overhead inside the tight chunk loop.

### 3.19 32-bit exact 2-SAT / size-2 implication chain propagation in `TransposedBitCover`
- **Idea:** Build the exact `2m <= 32` literal conflict/implication graph across all `size == 2` required columns (`a -> !b` on conflict, `a <-> b` on shared row), compute Warshall transitive closure in 32-bit masks, and detect contradictions (`u_i -> v_i`), forced literals, and constructive implied literals (`reach[2i] & reach[2i+1]`).
- **Result:** **Reverted.** Cut only **0.09%** of nodes on `HP-19` (`872,794 -> 872,034`), **0.00%** on `Tipperary` (`4,842,330 -> 4,842,306`), and `+0.17%` on `Lomino:5` (`3,158,357 -> 3,163,729`; `4.06 s -> 4.40 s`).
- **Why:** Constructive Disjunction (up to `maxCD = 24..32`) already subsumes >99.9% of multi-hop size-2 implication chains.

### 3.20 Static/dynamic MRV tie-breaking in `TransposedBitCover`
- **Idea:** Break `minS` ties by (1) max static column degree, (2) min static column degree, (3) max average row length, or (4) max 2-SAT implication fanout.
- **Result:** **Reverted.** All four moved node counts by `< 0.8%` (`HP-19`: `+3.5%`, `-0.8%`, `-0.17%`, `-0.02%`) while regressing wall time (`Lomino:5`: `4.06 s -> 4.70–5.22 s`, `Tipperary`: `1.99 s -> 2.40–2.65 s`) because natural z-y-x column order already preserves spatial locality and maximizes `SharedUnsatTT` subproblem reuse.

### 3.21 Moving `res_vari > 0 && hasRange` (`HMR`) puzzles from `CellsCover` to `SimdHuangCover`
- **Finding:** Not pursued after profiling all 4 `HMR` puzzles in the 544-problem corpus (`Bitten_Burr` 11 ms, `Trapped_Duo` 15 ms, `DemoPieceGenerator` 4 ms, and `cylindrical 18 - small:0` where `CellsCover::select` was only **1.63%** of CPU while `mirrorInfo_c` + `assembly_c` symmetry deduplication was **98.4%**). Fixing `mirrorInfo_c` + `assembly_c` (`b59b0c105`) delivered **2.12x** on `cyl18:0` without changing the `ptype == 2` save format.

### 3.22 Unconditional software prefetching in `CellsCover::select()` & oversized `rowKillBuf` on L3-bound puzzles
- **Findings:**
  1. Unconditional `__builtin_prefetch` in `CellsCover::select()` slightly slowed small L2-resident matrices (`Alpaca` 0.97x, `Coburra` 0.94x); gating prefetch on `cellItem.size() >= 262,144` kept small matrices neutral (`1.00x`) while retaining the **4.5x–5.2x** win on giant `cube90`.
  2. Raising `TransposedBitCover::rowKillBuf` unconditionally to 36 MB regressed `HP-20` by 30% (`13.2 s -> 17.2 s`) because 32 MB thrashed the 12 MB L3 cache when `avgRowLen == 9` (where 328 KB L2-resident `colBits` was much faster), whereas `Second_Time_Lucky` (`avgRowLen ~= 45`, 18.2 MB) gained 1.46x. Gating the 24 MB cap on `avgRowLen >= 16` (`16 MB` otherwise) captures both wins.

---

## 4. ARM64 / Apple Silicon NEON Optimization TODO

Currently, ARM64 builds get almost none of the x86 SIMD gains:
- `SimdHuangCover::filterRowsNeon()` (`src/lib/simd_huang_cover.cpp`) still runs the old branchy Wave 1 loop without `scratch_shape_off`, without register-pinned `chosen_voxel_mask`/`out_reach`, and without branchless writes.
- `SimdHuangCover::countVoxelMrv` falls back to scalar `req_voxel_cells` (`ccnt[*p]++`).
- `TransposedBitCover` (`src/lib/transposed_bit_cover.cpp`) has `#if BT_TRANSPOSED_X86_SIMD` only and runs scalar 64-bit loops on ARM64.

**Develop and tune these on actual Apple Silicon hardware (Mac)** — Apple Silicon has 32 128-bit NEON registers, 4 wide NEON pipes, fast `vcntq_u8` / `vqtbl1q_u8` / `vminvq_u8` / `vbslq_u64`, and relatively costly SIMD-to-GPR crossings (`vgetq_lane_u64` / `umov`), so unroll factors and branchless cutoffs need real M-series profiling.

### Priority 1: `SimdHuangCover::filterRowsNeon()` — branchless + per-shape slicing
**Target file:** `src/lib/simd_huang_cover.{h,cpp}`
**Expected impact:** High (~1.7x–2.2x on burrs by itself)

1. Update `filterRowsNeon()` signature and call site in `filterRows()` to accept `const uint32_t *src_shape_off` and `uint32_t *dst_shape_off`.
2. In `search()`, enable `use_shape_slices` when `use_neon && BitsetType::NUM_WORDS <= 16` (1024-bit bitsets = 8 `uint64x2_t` registers, easily fitting in ARM64's 32 Q-registers alongside 8 `out_reach` accumulators).
3. Inside `filterRowsNeon()`:
   - Specialize `N_VEC = BitsetType::NUM_WORDS / 2` for `N_VEC == 2` (256-bit), `N_VEC == 4` (512-bit), `N_VEC == 8` (1024-bit).
   - Load `chosen_voxel_mask` into `c0..c{N-1}` (`uint64x2_t`) and `out_reach` into `r0..r{N-1}` **once before the loop**; store `r0..r{N-1}` back once after the loop.
   - Mirror the `src_shape_off` / `dst_shape_off` shape-slice loop from `filterRowsAvx2` / `filterRowsAvx512`:
     - Skip `chosen_shape` in O(1) if `shape_is_full`.
     - Binary search past `chosen_shape_row_idx` with `std::upper_bound` if `filter_monotonic`, or split around `chosen_idx` into 2 segments.
     - Run a **100% branchless inner loop** on all other slices:
       - Compute `acc = vandq_u64(c0, b0) | vandq_u64(c1, b1) | ...`
       - Collapse to a single 128-bit all-ones / all-zeros keep mask in NEON:
         `uint64x2_t eqz = vceqzq_u64(acc);` -> `uint64_t keep = (vgetq_lane_u64(eqz, 0) & vgetq_lane_u64(eqz, 1)) & 1ull;` (or `uint32_t keep = vmaxvq_u32(vreinterpretq_u32_u64(acc)) == 0;` — **benchmark both on Apple Silicon**!).
       - Update `out_reach` branchlessly with `vbslq_u64` / `vandq_u64` (`r_k = vorrq_u64(r_k, vandq_u64(b_k, keepMask))`).
       - Write output via `FastU32Vec` raw pointer: `*out_p = idx; out_p += keep;`.
       - Record `dst_shape_off[s + 1]` and `out_shape_cnt[s] = dst_shape_off[s + 1] - dst_shape_off[s]`.

### Priority 2: `SimdHuangCover::countVoxelMrvNeon()` — NEON bit-sliced voxel MRV
**Target file:** `src/lib/simd_huang_cover.{h,cpp}`
**Expected impact:** High (another ~1.4x–1.7x on `Tipperary`, `JiminyJack`, `TheCube`, `Third_Times_the_Charm`)

1. Collect only the non-zero unplaced `required_voxels` words (`unp[nW]`, `wIdx[nW]`), identical to `countVoxelMrvAvx512Bw()`.
2. Expand each 64-bit word `rw[w]` into four `uint8x16_t` vectors (64 lanes of `0x00` or `0xFF`, then `vsubq_u8(acc, mask)` adds `+1` per set bit):
   - Fast expansion options to A/B on Apple Silicon:
     - **Option A (`vtstq_u8`):** broadcast each of the 8 bytes into 8 lanes using `vqtbl1q_u8` (`{0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1}` etc.) and `vtstq_u8(bytes, bitMask)` where `bitMask = {1,2,4,8,16,32,64,128, 1,2,4,8,16,32,64,128}` -> produces `0xFF` where bit is set, `0x00` where clear! (Only 2 instructions per 16 bits, 8 instructions per 64-bit word, zero scalar branches.)
     - **Option B (nibble LUT via `vqtbl1q_u8`):** expand 4 bits -> 4 bytes; test whether Option A or B is faster on M-series.
3. For `nAct <= 255`:
   - Accumulate 1–2 words (4–8 `uint8x16_t` accumulators) per pass over `actPtr[0..nAct)` using `vsubq_u8(acc, m)`.
   - Mask out non-unplaced lanes to `255` with `vbslq_u8(unpMask, acc, v255)`.
   - Find minimum across all active vectors using `vminq_u8` followed by **single-instruction `vminvq_u8(vmin)`**.
   - If `local_min < min_metric`, scan in ascending word/bit order with `vceqq_u8` + `vbslq_u8` (or extract 16-bit lane mask via `vshrn_n_u16` trick) to find the exact lowest column index and preserve identical MRV tie-breaking.
4. For `255 < nAct <= 65535`:
   - Accumulate in 255-row `uint8x16_t` blocks, widen via `vaddw_u8` / `vaddw_high_u8` into `uint16x8_t` totals, and reduce with `vminq_u16` + `vminvq_u16`.

### Priority 3: `TransposedBitCover` NEON kernels
**Target file:** `src/lib/transposed_bit_cover.cpp`
**Expected impact:** Moderate-to-high (~1.5x–2.0x on `Lomino:4/5` and Hollow Pyramid)

Add `#elif defined(__aarch64__) || defined(__ARM_NEON)` kernels (gated on `use_neon`, matching `solverSettings_t::neon()` so `BURRTOOLS_VECTOR=scalar` vs `neon` A/B works cleanly):
1. **`andPopcountNeon` (`countActiveInCol`, `countActiveAfterKill`) — highest payoff:**
   - Process 2 x 64-bit words per `uint64x2_t` (unrolled 4x = 8 words = 512 bits per chunk).
   - Compute `vcntq_u8(vreinterpretq_u8_u64(vandq_u64(a, b)))`, accumulate into `uint8x16_t` for up to 31 vectors (`<= 248` per byte), widen periodically with `vpadalq_u8` -> `uint16x8_t`, and do a single `vaddlvq_u16` at the end. Avoids per-word SIMD-to-GPR `umov` stalls.
2. **`andNotNeon` (`andNotActive`, `applyRowKill`):**
   - 4x unrolled `vbicq_u64` per 512-bit chunk, simultaneously maintaining the non-zero chunk mask via `vorrq_u64` + `vmaxvq_u32` (only updating `chunkMask` when a chunk becomes empty).
3. **`cdColKillNeon` (`batched nobreak`):**
   - Process each active 512-bit chunk as four `uint64x2_t` vectors with `vandq_u64` across `k = 0..n-1`, then `vbicq_u64` / `vorrq_u64` to accumulate eliminated rows.
4. **`countColCap2Neon`:**
   - For each active chunk, `vandq_u64` across 4 vectors, test `vmaxvq_u32(vorrq_u64(...)) != 0` to skip zero chunks in bulk before extracting the first/second set bit.
5. **Hybrid row-major leaf kernels (`rmFilterNeon`, `rmMrvNeon`):**
   - Because `TransposedBitCover` (`a72af5140`) now runs holed and multi-copy burrs (`Tipperary`, `JiminyJack`, `Coburra`, `Hog Burr`, `Second_Time_Lucky`, `TheCube`, `SolidSixPieceBurrs`) via its L1 row-major leaf solver, porting `rmFilter*` (256/512/1024-bit branchless filter + `reach` OR) and `rmMrv*` (saturating `vqaddq_u8` / `vminvq_u8` bit-sliced MRV) to NEON reuses the exact same NEON primitives as Priorities 1 & 2 and accelerates all routed burrs on Apple Silicon.

### Mac Benchmarking & Verification Checklist

```bash
# Release build on macOS
meson setup build-rel --buildtype=release -Db_ndebug=true --werror -Dqt_gui=disabled -Dpython=disabled
ninja -C build-rel burrTxt test_burrtools

# Correctness (scalar vs neon must match assembly counts identically)
./build-rel/test_burrtools "[transposed],[huang],[simd],[config],[envvars],[parallel]"

# Direct scalar vs NEON A/B on the Mac
python3 bench/bench_solve.py --no-disassemble --runs 2 \
  --ab "BURRTOOLS_VECTOR=scalar ./build-rel/burrTxt" ... # or two wrapper scripts

# Quick single-puzzle checks
for isa in scalar neon; do
  echo "=== $isa ==="
  BURRTOOLS_VECTOR=$isa /usr/bin/time ./build-rel/burrTxt -N -R "puzzles/BTFiles/Jack Krijnen/Tipperary.xmpuzzle"
  BURRTOOLS_VECTOR=$isa /usr/bin/time ./build-rel/burrTxt -N -R "puzzles/BTFiles/Jack Krijnen/TheCube.xmpuzzle"
  BURRTOOLS_VECTOR=$isa /usr/bin/time ./build-rel/burrTxt -N -R "puzzles/BTFiles/George Bell/LominoSquareProblems9-15.xmpuzzle" 5
done

# Sanitizer checks before committing
meson setup build-asan --buildtype=debugoptimized -Db_sanitize=address,undefined -Db_lundef=false -Dqt_gui=disabled -Dpython=disabled
ninja -C build-asan test_burrtools
ASAN_OPTIONS="halt_on_error=1:detect_leaks=1" UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
  ./build-asan/test_burrtools "[huang],[simd],[transposed],[assembler]"
```

*(Note: on ARM64, NEON is part of the mandatory base ISA, so no `__attribute__((target(...)))` is required — just gate dispatch on `use_neon` from `settings.neon()` so `BURRTOOLS_VECTOR=scalar` exercises the portable scalar path cleanly.)*

---

## 5. Other Deferred Opportunities (Lower Priority)

- **Range-column shape slicing in `SimdHuangCover`**: Storing `uint16_t row_range_weight[]` in SoA so range-constrained puzzles (`has_range == true`, e.g. `CD_Pack`, `PackTIC`, `LogisTIC`) can also use `use_shape_slices`.
- **`CellsCover` incremental `emptyHoles` & early-abort `select()`**: `CellsCover` already gained flat `nodeToOpt`, ascending-size column hiding, `hideExcept()`, and gated prefetching (`265c93202`, **4.5x–5.2x** on `cube90`); incremental `emptyHoles` / early-abort remains a smaller follow-up if needed for medium-sized Dancing Cells fallback puzzles.
- **`TransposedBitCover` `max > 1` with `> 640` columns or `> 64` multi-copy shapes**: Hybrid `TransposedBitCover` (`a72af5140`) already supports `max > 1` (up to 64 multi-copy shapes, `<= 640` columns) and holes; extending past `640` columns (1024-bit `RmBits` is already implemented for `<= 1024`) only needs tuning for giant matrices if any slow `> 640`-column burrs appear.
