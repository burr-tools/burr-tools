# The log console of the Qt GUI

A panel that opens from below, over the status bar, with the history of the
session: what the user did, what it changed, what the solver ran, and what
went wrong. Read only for now. The model is a browser's console: one line an
entry, categories, a search, details beside the list.

## Layout

- The status bar is as wide as the window; the workspace rail ends above it.
  Its text and cursor readout are as before. Beside the readout it shows the
  colour of the voxel under the pointer, in the 2D grid and the 3D view: the
  id, a swatch and the RGB, whatever colours the views draw it in. Default is
  the shape's own colour.
- At its right end are six counters, one for each category, and a button. A
  counter opens the log on its category (and closes it when it already shows
  that one); its number turns amber or red when the category has a warning or
  an error, and stays so.
- The panel is as wide as the window, between the workspace and the bar (the
  rail ends above both), and takes its height from the workspace, which keeps at least 300 dp less its padding.
  Its top edge is dragged. Ctrl+J and View ▸ Show log open and close it.
- Whether it is open, its height and its filters are not settings: each start
  has it closed.

## What is in it

| Category | Entries |
| :--- | :--- |
| Entities | every change of shapes, colours and grids, and its undo and redo |
| Puzzle | every change of the problems, and its undo and redo |
| Solver | each search: started (the file, the problem, its pieces and every setting), stopped, ended (outcome, counts, time); analyses, removed solutions and disassemblies, Optimize turns, what Movements says |
| File | new, open, import, convert, save, the exports, the comment; what failed |
| Input | keys, shortcuts, clicks, drags, the wheel, each with its effect |
| Messages | status bar flashes, message boxes, refusals, internal errors, Qt's and QML's warnings |

## How

**Edits are told from the puzzle, not by the edits.** `LogController` keeps a
digest of the puzzle and compares it at `DocumentController`'s signals
(`btui::digestOf`, `btui::diffOf`). So no edit has to describe itself, and an
edit added later is logged without a line of code. A stroke is one entry at
its end; edits that join one undo step are one entry that is brought up to
date. `puzzleHistory_c::currentStep()` numbers the steps, so an undo or redo
names the edit it takes back, and the edit's own entry is struck through while
it is undone.

**Inputs are told from their effects.** `InputLog` filters the application's
events and changes none. An input opens at its press and closes 60 ms after
its release. Its effect is what was logged meanwhile, plus every state in
`makeWatches()` that reads differently, and failing those what the
control itself shows. With no effect it says why where that is known: nothing
to undo (naming a later change that is no undo step, such as removed
solutions), a command not available, single-key shortcuts off, a dialog open.

**Everything else calls `logEvent()`** (`logevent.h`), which any controller
can reach without knowing `App`.

## Rules

- What is typed into a text field is never logged, only that it was typed.
  The change it makes to the puzzle is an edit, and shows there.
- What is done in the log itself is logged only when it has an effect outside
  it.
- An input that only changed the window leaves no line (the user's decision,
  2026-12-28): a panel, sidebar, section, menu or dialog opened or closed,
  another workspace, another tool or mouse mode, the grid's cursor or the
  keyboard focus moved; the 3D view turned, zoomed or moved; a shape, layer,
  plane, colour, problem, piece or solution selected. What is then done to the
  selection is logged, and so is a changed setting. The solver's player, and
  which pieces it hides, are the window's too. The states of `makeWatches()` say which they are
  (`Watch::window`). Nor does a click on such a control that does nothing. An
  input is shown and counted only once its effect is known, so none of these
  appears and goes again.
- One line for one action (the user, 2026-12-28): when what an input did is
  itself logged -- an edit, an undo, a solver run, a refusal -- the input has no
  line of its own. That entry names it at its right and takes its details, is
  found under the Input filter too and counted there (`LogEntry::byInput`).
- Voxels are said with their state, colour and place:
  `S1: +1 fixed voxel (C1) at (2, 1, 0)`; more than three by the box they are
  in, with the first hundred in the details.
- A place is said as `(X, Y, Z)` in every grid. The status bar adds which cube
  it is in where a cube is many voxels (rhombic, tetra-octa):
  `Cursor at (12, 7, 3) · cube (2, 1, 0)`.
- The grid type is in the first line, and in that of every new, opened or
  converted puzzle.
- An input is named by the control it was on, and its details say where that is
  as the window calls it ("Shapes › S3 › Rename", `btui::controlPlace`): the
  names in the code are never shown. A click on no control, with no
  effect, leaves no line.
- What ends by itself -- a search, an analysis, Movements, an image export, a
  check for updates -- names no input, whatever is pressed meanwhile
  (`LogInBackground`).
- The same entry again, right after, is counted (×3), not repeated.
- 20 000 entries are kept, in memory only; then the oldest inputs go first.
- A warning raised by the panel's own QML is not logged, and Qt's messages are
  limited to 50 a second: a warning must not make rows that warn.
- The library reports its errors by exceptions and the solver's error states,
  not by a logger, so they arrive as Messages or in a search's outcome. What
  it prints to the console for debugging is not captured.

## What it costs

Measured 2026-12-28 with the log connected and disconnected, medians, on a
busy machine:

| | without | with |
|---|---|---|
| a voxel painted, Pelikan Burr | 1.7 ms | 1.8 ms |
| a voxel painted, one shape of 60×60×60 | 5.3 ms | 6.9 ms |
| undo, 100 shapes of 20×20×20 | 7.5 ms | 9.8 ms |

- A click or key adds less than 0.1 ms, a pointer move nothing measurable, the
  start 0.1 ms.
- With 20 000 entries a new one takes 0.05 ms (0.2 ms with the panel open) and
  a search 40 ms.
- The digest keeps one byte a cell of every shape. A shape whose cells are as
  before shares them, so an edit copies only what it changed.
- The voxel under the pointer is named in Orbit mode too. In a cubic grid the
  ray is followed from cell to cell (`btui::cubeOnRay`), which takes
  microseconds: the pick mesh would be made anew after each edit (28 ms for
  60×60×60) for a line of text. The other grids use the pick mesh.
- `TestLog::theLogKeepsUp` holds an edit and a click to a budget.

## Not done

A command line in the panel; keeping the log across starts or saving it to a
file (Copy puts what is shown on the clipboard); an effect that comes later
than 60 ms and is no edit, run or message is not tied to its input.
