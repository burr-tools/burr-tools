# Exact cover follow-up: routing, last piece, column counts

Follows `design/2026-12-20-exact-cover-optimizations-and-neon-plan.md` (branch
`feat/exact-cover-algo`, `f8f558876`), which is "before" below. Same machine
(i7-1185G7, 4 cores), release builds, no disassembly.

User-mode cycles on one thread, better of two runs (steadier here than time):

| Puzzle | Before | After | Before / after |
| --- | ---: | ---: | ---: |
| frog | 3.15 G | 1.34 G | 2.4x |
| LogisTIC:1 | 6.31 G | 3.20 G | 2.0x |
| iceburrg | 1.04 G | 0.56 G | 1.9x |
| PackTIC_5:1 | 8.71 G | 5.34 G | 1.6x |
| TheCube | 7.16 G | 4.78 G | 1.5x |
| Second_Time_Lucky | 3.10 G | 2.71 G | 1.14x |
| Burr-Glar | 15.92 G | 14.95 G | 1.06x |
| Lomino:4 | 1.22 G | 1.16 G | 1.05x |
| Hog Burr | 15.73 G | 15.21 G | 1.03x |
| Tipperary | 21.01 G | 20.37 G | 1.03x |

Wall time on 4 threads, median of 3: booburr 0.191 -> 0.050 s, kangaroo
0.051 -> 0.014 s, CondorsPeeper:1 0.061 -> 0.026 s. LogisTIC and PackTIC_5
gain only 1.1-1.2x there, see below.

## What changed

- **Routing.** `rows >= 8 * cols` and `cols <= 640` no longer apply to
  matrices with a limit on empty holes. Over the BTFiles corpus no such puzzle
  with 512+ rows got more than 2 ms slower.
- **Last piece** (`BURRTOOLS_LAST_PIECE_SCAN`): with one piece left, one pass
  over the active rows lists all solutions.
- **Column counts** of `propagateFast()` are reused by `propagateCD()`: same
  tree, 11-13% fewer cycles on wide matrices.
- **Assemblies** of single pieces are built in one pass.

## Did not help, or left alone

- Matrices without a hole limit on the wide routing: RhombicDodecahedraBox
  0.21 -> 0.30 s.
- Not clearing the search frame's masks: within noise alone.
- With millions of assemblies on several threads, handing them over is the
  limit (`callbackMutex` and the thread budget, taken once per assembly).
  Batching would change when an assembly counts as delivered at a stop, which
  `spec/Pipeline.tla` covers, so it needs its own change.
