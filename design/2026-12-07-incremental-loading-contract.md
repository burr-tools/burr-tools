# Incremental Loading of Large Puzzle Files: the API Contract

**Date:** 2026-12-07
**Revised:** 2026-12-27, for the parser as it landed on master; 2027-01-02,
for the version 3 format and version 2 without rotation data.
**Status:** Agreed 2026-12-07, decisions D1–D5 taken (end of this
document). Built 2026-12-28 ("As built" below): the library
(`src/lib/puzzlereader.{h,cpp}`), the document session
(`btui::DocumentSession::beginLoad` / `continueLoad`), and on
`feat/staged-loading-qt`, the Qt GUI (`DocumentController::continueLoading`).
**Branch:** `feat/staged-loading-qt`, rebased on master 9fab8220 on
2027-01-02: #252 (the Qt GUI as `burrtools`) and version 3 files are in.
**Scope:** `src/lib` (a reader, `puzzle_c` / `problem_c` loading split in
two), `src/tools/gzstream` (its compressed offset), `src/uicore`
(`DocumentSession`'s loading phases), `src/qtgui` (the read-only document,
the reading bar, the Puzzle list as problems arrive) once fourth cut is in.

## As built (2026-12-28)

Steps 2 to 5. `puzzleLoader`, `solutionReader_c` (the two passes) and #234's
loop in `puzzle_c::load` are gone; every front end reads a large file through
`src/lib/puzzlereader.cpp`. Same machine as below, again about two thirds
busy, release build, one run each:

| | `50k_sols` (101 MB) | `e-copy` (578 MB) | Target |
|---|---|---|---|
| the cutting alone | 1.08 GB/s | 1.27 GB/s | ≥ 1 GB/s |
| `DocumentSession`, 0 parsers: shown / all in | 4 ms / 1.04 s | 4 ms / 5.22 s | |
| 2 parsers | 5 ms / 0.44 s | 3 ms / 2.34 s | |
| 4 parsers | 4 ms / 0.27 s | 4 ms / 1.40 s, 640 MB | |
| 8 parsers | 4 ms / 0.24 s | 4 ms / 1.34 s, 662 MB | 50 ms / 2.0 s |
| longest `continueLoad` (budget 8 ms) | 1.6 ms | 7.5 ms | 16 ms |
| `puzzle_c::load`, whole, one thread | 1.05 s, 218 MB | 5.34 s, 612 MB | |

"Shown" is the session's: what the GUI adds is not in it. More than four
parsers gain little.

What differs from the text below, which is the contract as it was agreed:

* **The rest of a problem and of the puzzle** travel as parsed XML
  (`event_t::rest`), not as `stashed`, `comment` and `commentPopup`: `apply`
  reads them with the function the whole load reads them with
  (`problem_c::continueLoading`, `puzzle_c::continueLoading`), so anything a
  file has there is read, and refused, as there.
* **`apply` does not throw.** What is wrong with such a rest turns the event
  into `FAILED`, applied: a front end has one place to look.
* **Whether a problem's solutions turn pieces** is found by the parsers, a
  batch at a time (`event_t::turned`). `PROBLEM_END` looking through all of
  them held the owner's thread for 70 ms on `e-copy`.
* **The callback is an option** (`options_t::ready`), not a setter: set
  later, it could miss the first events.
* **No `stoppable` stream:** the reader looks for a stop after each 64 KiB
  it reads. A read that waits for bytes that do not come (a pipe on standard
  input whose other end sends none) is not waited for: after 50 ms its thread
  is left behind with the stream, and ends when the read does. Standard input
  is opened without waiting for its first bytes, too.
* **A solution is left out by the staged reading only.** `puzzle_c::load`
  refuses the file, as it did.
* **An encoding named in the XML declaration** (Latin-1) goes in front of
  every part parsed on its own; #234's skeleton had it by being one text.
* **`DocumentSession`**: `load()` always loads whole; `beginLoad()` stages
  from the sizes of D4 (`setStageFrom` for tests), `beginLoadStdin()` always.
  `LoadStep` also says `more` (the budget ran out), `containsStartedSearch`
  and `showComment`. Converting an incomplete document leaves it incomplete.
* **A file that changed while it was read** (its size or time differ at the
  end) leaves the document `incomplete()`, with that as the error: a save
  over it would put a mixture there.
* **Damaged gzip data is said to be that**, by the whole load as well, also
  when it is found only behind the puzzle's end.
* **A solution without its end tag** takes the next with it; `skipped` counts
  both.
* **The document replaced is freed on a thread** when it holds more than
  1,000 solutions: `e-copy`'s took 0.8 s of the owner's.
* **A version 3 file** (`<puzzle version="3">`, as the root or in the version
  2 envelope; `src/lib/io/xmpuzzle_v3.h`) stages like any other, but is shown
  only when all of it is in. The cutter finds the puzzle's tag and hands what
  it has read, and the stream, to `v3::loadStreaming`; the finished puzzle is
  the `SHELL` event, then come `PUZZLE_END` and `DONE`. So files and standard
  input take one path, and nothing is read twice. `v3::detect` cannot tell
  from a file's start: it takes text that breaks off for version 2. Each read
  of the stream still goes through the reader, so a stop ends the loading at
  the next one (a stop while the puzzle is put together, after the last read,
  waits for that) and the progress counts. A file of a later version is
  refused with that reader's message, which a front end shows as it is
  (`event_t::plain`).
* A file without a `<gridType>` now has cubes from `<problems>` on too, not
  only from `<shapes>`; one that comes after either is refused.

The Qt GUI (step 6) differs from its section below in this:

* **No `loadPhase` property**: `readOnly` (a file is being read) and `reading`
  (it is shown) say what QML asks. `loadProgress` is -1 for standard input.
* **The solver's list polls** while a file is read, as during a solve;
  `solutionsArrived`, about twice a second, is for the counts elsewhere.
  A signal for every batch would read the list a hundred times a second.
* **Commands that change the puzzle are greyed out**, and say why when a key
  asks for them all the same. The fields and tools stay as they are during a
  solve: they refuse, with the same words.
* **Movements closes** when a file is asked for: its tree reads the document
  that is about to go.
* **At most four parsers**, of Settings' worker threads.
* **At start-up** the window waits for the puzzle to show, half a second at the
  most.

Measured in the GUI (offscreen, no window drawn; 4 parsers; the machine busy
with other work), `e-copy` in the Solver workspace: shown in 3 to 13 ms and all
in after 1.5 to 2.5 s, where the open held the window for 6.8 s before. The
steps themselves stay under 10 ms. The Solver's list is above the 16 ms aimed
for: each of its refreshes, four during this load, walks the whole list and
takes 45 to 55 ms at 42,873 solutions (up to 140 ms with every core taken), as
during a solve that has found as many. In the other workspaces nothing the load
does takes longer than about 20 ms.

Not measured: a slow disk, macOS.

## The parser as it landed (2026-12-27)

The plan holds: one pass over the file in its own order, #234's scanner
cutting it, the solutions parsed on threads. What master has that this
contract did not know of, and what follows:

| On master now | What it means here |
|---|---|
| **Loading ends with a step that reads the solutions** (#247). A file that does not say whether a problem's pieces may turn gets it, and the play and bevel, from its solutions (`problem_c::adoptPuzzleRotationModel`, at the end of the puzzle's constructor). An older file's `rotationPlay` / `rotationBevel` stand on `<puzzle>` | A puzzle built before its solutions gets the wrong answer, silently, and a save writes it. `PROBLEM_END` derives it, when all of problem k's solutions are in; it carries the root's model, read with `SHELL`. The two-pass baseline had this wrong after the rebase: `puzzle_c::solutionsLoaded()` mends it |
| **Turns are refused off the cube grid**, at the same place | Seen only at the end, the document would already hold solutions nothing can draw. The reader checks each batch as it parses it, and the problem's attributes at `PROBLEM`: `FAILED`, and that batch never becomes an event |
| **The scanner refuses a document type**, and a `<gridType>` after solutions (#234's review) | No case is left that needs the file read again: the reader has no `reopen`, and standard input stages like a file |
| **The undo history keeps each problem's rotation settings** | Its first snapshot is taken at `DONE`, as the contract says already, not at `SHELL` |
| **Files up to 2 MiB of XML are parsed whole**, without the scanner | Stays: `puzzle_c::load` keeps that path, and drains a reader above it |
| **zlib-ng** (#235) | Decompressing is no bottleneck (below). `zng_gzoffset` gives the progress |
| **An element's text can be several nodes** (`xmlText`) | Nothing: a batch is parsed with the same constructors |

Measured on master + this branch, release build, on a machine two thirds
busy with other work (so the CPU times count, and the wall times are upper
bounds):

| | `50k_sols` (101 MB) | `e-copy` (578 MB) |
|---|---|---|
| decompress | 0.09 s | 0.34 s (1.7 GB/s) |
| #234's scanner alone | 0.38 GB/s | 0.54 GB/s: about 1.1 s |
| a search from `<` to `<` | 0.81 GB/s | 0.96 GB/s: about 0.6 s |
| whole load, one thread | 1.36 s, 218 MB | 6.84 s, 598 MB |
| two passes, 1 thread: shown / all in | 0.15 / 1.24 s | 0.76 / 6.27 s, 633 MB |
| two passes, 4 threads: shown / all in | 0.14 / 0.53 s | 0.79 / 2.95 s, 646 MB |

* Parsing is about 5 of the 6.8 s, and it is what threads divide. One pass
  saves the first pass (0.75 s) and shows the puzzle after its first few KB.
* The scanner misses the 1 GB/s gate by half, so step 4's work on it is
  needed, not optional. A block of solutions with no `!` and no `?` in it
  (two `memchr`) holds no comment, CDATA or processing instruction; and no
  `<` stands inside an attribute value of well-formed XML. So every
  `</solution` in it is an end tag, and one substring search finds them,
  which is what the two-pass scanner does at about 1.5 GB/s (its first pass,
  0.72 s of CPU, less the decompression). Any other block
  goes through #234's scanner as it is.
* The baseline's memory is settled: 1.26 GB on fourth cut, 633–646 MB here,
  against 598 MB for the whole load.

**The file format.** Version 3 (#236, then 7ba5c726a) has an element layout
of its own, inside a version 2 envelope or as the root, so cutting it into
problems and batches needs more than a deeper start. The reader recognises it
and leaves it to version 3's streaming reader, which gives the puzzle whole
("As built" above). Cutting it can come later: a problem's settings stand in
front of its solutions there, so `PROBLEM` and `SOLUTIONS` would fit it.

**The Qt GUI** (step 6) is no longer waiting for fourth cut, which is in. It
goes on top of #252, which changes the same open path (files dropped on the
window, `DocumentSession::open`).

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
<puzzle version=... [rotationPlay= rotationBevel=]>  -- the model: older files
  <gridType/> <colors/> <shapes/>                    -- the shell
  <problems>
    <problem name=... state=... assemblies=... [rotations= rotationPlay= rotationBevel=] ...>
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
| `SHELL` | the puzzle: grid type, colours, shapes, no problems; a version 3 puzzle complete | at `<problems>` (or the end, for a puzzle without, or of version 3) |
| `PROBLEM k` | `problem_c`, everything in front of its `<solutions>` | at problem k's `<solutions>`, or its `</problem>` |
| `SOLUTIONS k` | a batch of parsed solutions (about 512 KiB of XML), the ones that did not parse counted | as each batch is parsed, in order |
| `PROBLEM_END k` | its stashed assemblies; `apply` runs the end-of-problem checks and derives the rotation settings from the solutions (`adoptPuzzleRotationModel`) | at `</problem>` |
| `PUZZLE_END` | the comment, `commentPopup`; the end-of-puzzle checks run in `apply` | at `</puzzle>` |
| `DONE` / `FAILED` | nothing / the whole load's error | last |

* `take(out, max)` moves ready events out without waiting;
  `setReadyCallback(f)` is called on the reader's thread when events become
  ready after none were (a front end posts a wake-up from it, nothing more).
* `puzzleReader::apply(puzzle, event)` applies one event on the thread that
  owns the document. Solutions go behind the problem's list under its
  solutions lock (`problem_c::appendLoadedSolutions`, on this branch), as a
  solve's do. `apply` may throw for the checks loading a whole problem or a
  whole puzzle makes at its end; the caller treats that as `FAILED`.
  Rotation moves off the cube grid are the reader's to find, before the
  solutions that hold them become an event.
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
* Standard input stages like a file: nothing is read twice. Its size is
  unknown, so it has no progress, and it stays an unsaved document.

### The Qt GUI (on top of #252)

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
| anything in a version 3 file | error | `FAILED` before `SHELL` |
| a document type declaration | error above 2 MiB of XML, ignored below | `FAILED` before `SHELL` |
| turns off the cube grid | error | `FAILED`; the solutions before them stay (D1) |
| a file cut short, or a check that fails, after `SHELL` | error | the problem cut short gets its rotation settings from the solutions read |
| an end-of-problem or end-of-puzzle check fails | error | `apply` throws: `FAILED`, as the row above |

## How it is built

1. **This contract** and the split-off baseline (this branch): done, rebased
   on master 2026-12-27.
2. `problem_c` / `puzzle_c` loading in two parts; `adoptLoadedProblem`;
   `gzstream`'s compressed offset. Equivalence tests against the whole load.
3. `puzzleReader_c` with `threads = 0`; `puzzle_c::load(std::istream &)`
   drains it; #234's loop, its preloaded map and private constructors go.
   The round-trip and chunked tests pass unchanged.
4. The parse pool and the bounded queue; stop; `[parallel]` tests under TSan
   (`~/bt-tsan2`); the scanner's 1 GB/s gate, by the substring search above.
   Steps 2 to 4 done 2026-12-28.
5. Done 2026-12-28. `DocumentSession`'s phases on the reader; `puzzleLoader` and
   `solutionReader_c` go, their tests rewritten against events (stop at
   every event boundary, an error at each stage, skipped solutions).
6. The Qt GUI, after #252 merges, from what #216 had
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

This branch carried the library and session halves, ported to pugixml, until
the reader replaced them (2026-12-28). The Qt half needs fourth cut's Solver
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
  gate. (2026-12-28: met, 1.08 and 1.27 GB/s.)
