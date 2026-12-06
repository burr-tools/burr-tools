# Incremental Loading of Large Puzzle Files: the API Contract

**Date:** 2026-12-07
**Status:** Agreed 2026-12-07, decisions D1–D5 taken (end of this
document). The contract (`src/lib/puzzlereader.h`, declarations only) is
not implemented yet. The working baseline on this
branch is fourth cut's two-pass staged reading, split off from #216 and
ported to pugixml (`src/lib/puzzleloader.{h,cpp}`, `btui::DocumentSession`).
**Branch:** `feat/staged-loading`, on `perf/chunked-solutions-xml` (#234),
which is on #233 (pugixml) and #232 (compact solution storage).
**Scope:** `src/lib` (a reader, `puzzle_c` / `problem_c` loading split in
two), `src/tools/gzstream` (its compressed offset), `src/uicore`
(`DocumentSession`'s loading phases), `src/qtgui` (the read-only document,
the reading bar, the Puzzle list as problems arrive) once fourth cut is in.

## Problem

A solved puzzle with tens of thousands of solutions is hundreds of MB of
XML, nearly all of it solutions: the 42,873-solution tiling `e-copy` is 550
MB, a few hundred bytes of it in front of its `<solutions>`. Loading it whole
holds the window until the last solution is read (4.0–4.6 s on #234, 8–10 s
on master's parser), so the GUI must show the puzzle first and read the
solutions after, without blocking input, and must not let the user change or
save a document that is only half there.

Fourth cut (#216) did this in two passes (`puzzleLoader`, now on this
branch): a quick pass over the whole file builds the puzzle without its
solutions, then a second pass re-reads the file on threads and puts the
solutions behind each problem's list. #234 does the opposite trade: one
pass, `<solutions>` parsed in chunks, but on the calling thread and with
nothing to show until the end, the puzzle built last from a skeleton and the
solutions kept aside meanwhile.

This contract takes #234's single pass and fourth cut's threading and
read-only document, and lets the file's own order decide what appears when.

## What the measurements say

Release builds, the library called directly (no Qt), this machine (20
threads); `e-copy` = 550 MB XML / 42,873 solutions, `50k_sols` = 96 MB /
50,120 solutions (2026-12-07):

| Loader | `e-copy` shown | `e-copy` all in | `e-copy` memory | `50k_sols` shown / all |
|---|---|---|---|---|
| fourth cut, 2 passes, zlib, 8 threads | 0.71–0.86 s | 2.6–3.1 s | 1.26 GB | 0.16 s / 0.54 s |
| fourth cut + zlib-ng, 8 threads | 0.44–0.50 s | 2.3–2.4 s | 1.27 GB | 0.08 s / 0.37–0.43 s |
| #234, 1 pass, calling thread | at the end | 4.0–4.6 s | 584 MB | 0.77–0.90 s |
| #232 + #235, master's parser, whole | at the end | 8.2–9.8 s | 579 MB | 1.4–1.75 s |

* Fourth cut's first pass is mostly decompression and scanning the whole
  file; a single pass shows a one-problem file as soon as its `<solutions>`
  begins, in milliseconds, and saves that pass (about 0.4 s here) on the
  total.
* Fourth cut's second pass stops scaling at 4 threads (about 1.85 s on
  `e-copy` from 4 to 16 threads, with either zlib), so its limit is not
  parsing. 1.26 GB against #232's 584 MB points at the allocations of
  `std::deque<std::unique_ptr<state_c>>`, which #232 removes; on this branch
  that is already in.

## The file's order

What a saved puzzle holds, in the order `puzzle_c::save` and
`problem_c::save` write it:

```
<puzzle version=...>
  <gridType/> <colors/> <shapes/>                    -- the shell
  <problems>
    <problem name=... state=... assemblies=... ...>
      <shapes/> <result/> <bitmap/> [<assembler/>]   -- problem k's definition
      <solutions> <solution/>... </solutions>        -- its solutions
      [<stashedAssemblies/>]                         -- the rest of problem k
    </problem>
    ...                                              -- problem k+1, after k's solutions
  </problems>
  [<comment/>]                                       -- the rest of the puzzle
</puzzle>
```

So in one pass: the shell and problem 0's definition come at once; problem
k+1's definition after problem k's last solution; the comment, and whether it
pops up, only at the end. That is the reading order this contract exposes,
and the order the GUI shows things in.

## The contract

### The reader (`src/lib/puzzlereader.h`)

`puzzleReader_c` reads one decompressed stream, from the moment it is made,
on a thread of its own, and hands out events in the file's order:

| Event | Carries | When |
|---|---|---|
| `SHELL` | the puzzle: grid type, colours, shapes, no problems | at `<problems>` (or the end, for a puzzle without) |
| `PROBLEM k` | `problem_c`, everything in front of its `<solutions>` | at problem k's `<solutions>`, or its `</problem>` |
| `SOLUTIONS k` | a batch of parsed solutions (about 512 KiB of XML), the ones that did not parse counted | as each batch is parsed, in order |
| `PROBLEM_END k` | its stashed assemblies; the end-of-problem checks run in `apply` | at `</problem>` |
| `PUZZLE_END` | the comment, `commentPopup`; the end-of-puzzle checks run in `apply` | at `</puzzle>` |
| `DONE` / `FAILED` | nothing / the whole load's error | last |

* `take(out, max)` moves ready events out without waiting;
  `setReadyCallback(f)` is called on the reader's thread when events become
  ready after none were (a front end posts a wake-up from it, nothing more).
* `puzzleReader::apply(puzzle, event)` applies one event on the thread that
  owns the document. Solutions go behind the problem's list under its
  solutions lock (`problem_c::appendLoadedSolutions`, on this branch), as a
  solve's do. `apply` may throw for the checks loading a whole problem or a
  whole puzzle makes at its end (a result shape out of range, rotation moves
  off the cube grid); the caller treats that as `FAILED`.
* `progress()`: compressed bytes read over the file's size on disk
  (`gzstream` reports its compressed offset; new), so no first pass is needed
  to know the length.
* `stop()` / the destructor stop the reading through a stream that ends when
  told to (`puzzleLoader::stoppable`, kept), so a parse in progress fails
  within 64 KiB instead of reading on; events not taken are dropped.

**Threads.** The reader cuts the stream on its own thread and parses
solution batches on `options.threads` more (Settings' worker threads), each
batch with its own `pugi::xml_document`. It never changes the document a
front end shows: `PROBLEM` is built on the reader's thread against the shell
(it reads the shell's shapes and grid type, which nothing changes while the
document is read only), and inserted by `apply` on the owner's thread. The
grid type's lazily built symmetries are built before `SHELL` is handed out.
The reader is destroyed before the puzzle `SHELL` became.

**Memory.** Events not taken are bounded (`pendingBytes`, 64 MiB of their
XML): beyond it the reader waits, so a busy GUI thread never makes it hold
the file's solutions twice.

**One loader.** `puzzle_c::load(std::istream &)` becomes the reader with
`threads = 0`, drained on the calling thread: burrTxt, burrTxt2, the FLTK
GUI and the Python module read through the same code as the Qt GUI, and #234's
monolithic loop, its `(problem, block)` map of preloaded solutions, the
private constructors that adopt them and the piece count it reparses from the
problem's `<shapes>` go: the reader builds problem k before its solutions,
so it asks `problem_c::getNumberOfPieces()`.

### What the library needs

* `problem_c` and `puzzle_c` read their XML in two parts, through one
  per-child function each, so the staged reading and the whole load share the
  code: the children in front of `<solutions>` (the constructor), and those
  after it (`continueLoading(node)`, then the end checks, now at the
  constructor's end). `puzzle_c::adoptLoadedProblem(std::unique_ptr<problem_c>)`
  puts a problem behind the others.
* `#234`'s quote-, comment- and CDATA-aware scanner (`findMarkupEnd`,
  `parseTagName`) cuts the stream. Unlike fourth cut's, it cannot cut a
  batch in the wrong place, so the "unsure" re-read of the whole file
  fourth cut needed goes; but it reads every tag inside the solutions, on the
  one thread that also decompresses, which is what limits the total. It must
  keep up with the parsers: a skip to the next `<` with `memchr`, and to the
  next `</solution` with a searcher, falling back to the full scan only at a
  `<!` or `<?`. Gate: at least 1 GB/s of XML on its own (`e-copy`).

### `btui::DocumentSession` (uicore)

```cpp
enum class LoadPhase { None, Opening, Reading };

// Opens `file`: a gzip file (it starts 1f 8b) of 2 MiB or more on disk, or
// an uncompressed one of 5 MiB or more, starts a puzzleReader_c and returns
// with phase() == Opening (D4); smaller ones load whole, at once, as now.
// `wake` is called on the reader's thread when there is something to apply.
LoadResult beginLoad(const std::filesystem::path & file, std::function<void()> wake);

struct LoadStep {
  bool shown = false;                ///< SHELL applied: the document is the new one
  unsigned problemsBefore = 0;       ///< problems [problemsBefore, problems now) arrived
  std::vector<unsigned> solutionsOf; ///< problems whose lists grew
  bool commentArrived = false;
  bool done = false;                 ///< DONE or FAILED applied: no longer read only
  std::string error;                 ///< FAILED: the whole load's error
  bool incomplete = false;           ///< FAILED after SHELL: what was read is kept (D1)
  unsigned skipped = 0;              ///< solutions left out, over the whole reading
  std::string skipError;             ///< ... why the first was
};
// On the owner's thread: applies what is ready, for at most `budget`, and
// says what changed (for the views' signals).
LoadStep continueLoad(std::chrono::microseconds budget);
void cancelLoad();                   // stops and drops the reading and the half-read document
LoadPhase loadPhase() const;
bool readOnly() const;               // phase() != None
double loadProgress() const;
// FAILED after the document was shown: it holds what was read, and Save
// to the file it came from is refused for the rest of its life; Save As to
// another file clears it (D1)
bool incomplete() const;
```

* **Opening**: the reader started, `SHELL` not applied yet; the previous
  document stays on screen, busy. **Reading**: the new document is shown,
  read only. Both end with `done`.
* **Read only is enforced in the session**, not only by the controllers:
  `editStructure`, `editVoxels`, `editProblems`, `editResults`, `save`,
  `undo`, `redo` and the solver's start refuse (return false / throw a
  `logic_error` in debug) while `readOnly()`. Views, selection, the camera,
  the player and exports (images, STL of a solution) read and are allowed.
* The undo history starts at `done`: the arrival of problems and solutions
  is not a step.
* **A file that fails after it was shown (D1)** keeps what was read: the
  problems in, each with the solutions read so far, a problem cut short
  finished as far as it goes (its result shape checked as at its end, the
  stashed assemblies it never reached left out). The document leaves read
  only and is `incomplete()`: `save()` refuses, `saveAs()` to another file
  writes what is there and makes it an ordinary document (Save As to the
  file it was read from is refused: it is that Save). *Assumed, to
  confirm:* the incomplete document can be edited like any other.
* New, Open and Quit during Opening or Reading call `cancelLoad()`: the half
  read document goes (nothing in it is the user's), and Quit has no unsaved
  changes to ask about.
* Standard input is read whole, on the reader's thread with no events but
  `SHELL ... DONE` in one `take()` (it cannot be reopened; it was never
  staged in fourth cut either).

### The Qt GUI (once fourth cut is in)

* `DocumentController`: `loadPhase`, `loadProgress`, `readOnly` properties;
  `busy()` includes `readOnly`, and its refusal says "Wait until the file is
  read"; the reader's `wake` posts a queued `continueLoad(8 ms)`, which emits
  `documentReplaced` (shown), `problemsAppended(first, count)`,
  `resultsChanged` (solutions), and `loadFinished` / `messageRequested`
  (done: an error, or how many solutions were left out). A poll at 100 ms
  stays as the fallback and for the progress.
* The Solver's Solutions card keeps fourth cut's reading bar (row ②,
  `solver.loading*`); its list follows the reading as it follows a solve.
* The Puzzle and Solver problem lists grow as problems arrive; while
  reading, a last, inert row says that more may follow (the file has no
  count of its problems).
* The status bar says "Opening …", then "N solutions read" at `done`, as
  fourth cut does.
* An incomplete file (D1): the message says what is wrong, that the file
  was read only as far as that, that the puzzle shows what was read and
  cannot be saved over the file, and that Save As can keep it. Save and
  Ctrl+S are disabled with that reason (the busy gate's refusal text), the
  title says "(incomplete)", Save As stays.
* Fourth cut's open on a thread (`kOpenAsyncAbove`, `beginLoad` /
  `finishOpening`) becomes the Opening phase; its two-pass `puzzleLoader`
  and `solutionReader_c` go.

## Equivalence and errors

Applying every event of a file gives the puzzle the whole load gives:
`save()` writes the same bytes. Tests check it on every file in `examples/`,
#234's chunked-XML cases (comments, CDATA, quoted `>`, whitespace in end
tags, several `<solutions>` in one problem) and the round-trip suite, at
`batchBytes` 1 (a batch per solution), 512 KiB and larger than the file, at
0, 1 and 8 threads.

| What is wrong | Whole load | Staged reading |
|---|---|---|
| malformed XML in front of the first `<solutions>` | error | `FAILED` before `SHELL`: the previous document stays, the message says why |
| malformed XML later (a cut-off file, a broken later problem) | error | `FAILED` after the document was shown: what was read stays, `incomplete()`, Save disabled, Save As allowed (D1) |
| a solution that does not parse | error | left out, counted (`skipped`), the rest read; a save writes the puzzle without it, as the message says |
| a document type declaration | read | read whole (reopen), events only at the end |
| an end-of-problem or end-of-puzzle check fails | error | `apply` throws: `FAILED`, as the row above |

## How it is built

1. **This contract** and the split-off baseline (this branch).
2. `problem_c` / `puzzle_c` loading in two parts; `adoptLoadedProblem`;
   `gzstream`'s compressed offset. Equivalence tests against the whole load.
3. `puzzleReader_c` with `threads = 0`; `puzzle_c::load(std::istream &)`
   drains it; #234's loop, its preloaded map and private constructors go.
   The round-trip and chunked tests pass unchanged.
4. The parse pool and the bounded queue; stop; `[parallel]` tests under TSan
   (`~/bt-tsan2`); the scanner's 1 GB/s gate.
5. `DocumentSession`'s phases on the reader; `puzzleLoader` and
   `solutionReader_c` go, their tests rewritten against events (stop at
   every event boundary, an error at each stage, skipped solutions).
6. The Qt GUI, after fourth cut merges, from what #216 had
   (`backup/fourth-cut-pre-loading-split-1207`: commits 41072c10, ced41ff1,
   12d19a46's `loadEnded` and `m_optionsChosen`, 0ec5c57d's QML clean-up).
7. Measured against the table above: `e-copy` shown within 50 ms of the
   reader starting, all in within 2.0 s at 8 threads, memory at #232's plus
   `pendingBytes`, input never waiting more than 16 ms.

## Split off from fourth cut

On 2026-12-07 fourth cut (#216, commit a533709a) dropped the staged
reading: the two-pass `puzzleLoader` (70bfc12a, d56732b4, 16a209d8,
69331f8d), the session's staged and threaded open (5c38a6b8, ced41ff1), the
controller's reading state and the Solutions card's bar (41072c10,
ced41ff1), and what later commits built on them; then its faster XML parser
(5548ab99) and a disassembly state in one block (e9e09882). Those two are not
carried here: #233 deletes `xmlParser_c`, and #232 already stores a state's
positions in one interleaved block, as e9e09882 did. Only 5548ab99's
`gzstreambuf::xsgetn` (a large read straight into the caller's buffer, one
copy fewer per 64 KiB) has no counterpart; step 4 measures whether the
scanner wants it.

This branch has the library and session halves, ported to pugixml: the
batches and the definitions parse with `xmlLoadBufferInplace`, the whole
reads are `puzzle_c::load`, and a skipped solution's message no longer gives
a position (#233 dropped them). The Qt half needs fourth cut's Solver
workspace and stays on the backup branch until step 6.

## Decisions (taken 2026-12-07)

* **D1. A file that fails after it was shown** keeps what was read and says
  it is incomplete; Save is disabled for it, Save As is not (the session and
  Qt sections above). Before `SHELL` nothing was shown, so the previous
  document stays and the message says why, as now.
* **D2. Only the owner's thread changes the document**, in `continueLoad`;
  the reader never touches it. Only the Qt GUI stages: burrTxt, burrTxt2,
  the FLTK GUI and the Python module load whole through `puzzle_c::load`
  (the reader drained on the calling thread), and get nothing else.
* **D3. The problem lists show a last "more may follow" row** while reading.
* **D4. Staging starts at 2 MiB on disk for a gzip file, 5 MiB for an
  uncompressed one** (told apart by the gzip magic, 1f 8b); smaller files
  load whole on the GUI thread, as now. There is no second threshold for the
  solutions' size: one pass has no first pass to measure them.
* **D5. #234's scanner**, made fast inside the solutions, behind the 1 GB/s
  gate. zlib-ng (#235) is independent and taken up separately; the targets
  in step 7 are measured with stock zlib, and its gain comes on top.
