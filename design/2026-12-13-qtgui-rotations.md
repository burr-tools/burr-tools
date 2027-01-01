# Rotation moves in the Qt GUI: implementation plan

Branch `feat/qt-rotations` (from `feat/qt-movements-explorer`, PR #246).
Tracks issue #231; settles #220 (where play and bevel live). The library
side is done and on master (#187–#210, `design/2026-10-19-rotation-moves.md`,
"Front ends" is the checklist a front end has to meet); the FLTK GUI
(`src/gui/mainwindow.cpp`, `optimizeturns.*`) is the reference for behaviour.

## 1. Where things stand

| Area | Qt GUI today |
|---|---|
| Solver | `SolverController::solverSettings` never asks for rotation moves; `PAR_ROTATION_MOVES` is never passed. |
| Results | `SolutionFacts::turns` marks a disassembly that turns; the player refuses it (`PlayerState::HasTurns`, "the player can't show turns yet"), the Movements explorer gets no stored path for it. |
| 3D | `btui::SolutionScene::compose` moves each piece's prebuilt mesh by x, y, z only. |
| Play and bevel | Read, never written: the view's STL style (`assemblyscene.cpp`, `viewportcontroller.cpp`) and the STL export (`stlexportcontroller.cpp`, `followModel`) use the puzzle's model. Undo restores it (`puzzlehistory.cpp`). |
| Controls | None. "The inert rotation controls" (c4ec571f, on the unmerged sliding branch) has a Puzzle tab Movement section (Pieces may rotate, Play, Bevel), a Solver Rotation search choice and an Optimize rotations button, all inactive. |
| Analysis | `movementAnalysator_c` takes a rotation context (turns as moves, state 3 of `find()`); `MovementTree` and Analyse pass none. |
| Test data | `test/data/turning-disassembly.xmpuzzle` (a stored disassembly with turns), already loaded by `test_ui_solver.cpp` and `test/qtgui/test_solver.cpp`. |

## 2. Decisions

The user's statement of 2026-11-16, which this plan follows: play and bevel
belong to the problem, "pieces may rotate" is the problem's, rotation is a
kind of move (independent of burr versus sliding, which the result
definition decides). #220 is still open on GitHub; this plan closes it so.

| # | Decision | Proposed | Why |
|---|---|---|---|
| D1 | Where play and bevel live | **The problem** (`problem_c`), not the puzzle | the user's call; problems that share shapes may be printed differently, and only problems that rotate need a model at all (#220's body says the same) |
| D2 | "Pieces may rotate" | **A problem flag** (`problem_c::rotations`), saved; the model fields beside it, kept when the flag goes off | one switch the user understands; switching off and on again keeps the values typed |
| D3 | Search effort Fast / Balanced / Slow | **Per solve, for the session** (Settings-free, default Balanced), shown only for a problem whose pieces may rotate; "Off" is the flag | the design doc: the effort is the solve's, the pieces' facts the problem's. The mode a solve ran with stays saved (`rotationMode`) |
| D4 | Old files with `<puzzle rotationPlay rotationBevel>` | each problem gets the model; `rotations` on where the problem has a turning disassembly or a saved `rotationMode` other than off | nothing turns that did not before; nothing released has the attributes, so no long tail |
| D5 | The Entities view's STL style and the shapes' STL export | ~~the current problem's model~~ **none**: the Entities view keeps its own look (user, 2026-12-13); the Puzzle and Solver tabs show the problem's | shapes are shared between problems |
| D6 | Movements explorer and turns | **in scope**, last phase: the tree passes the problem's rotation context; a turn is a row with its axis and sense | the analysator already supports turns; slides-only would hide the move that matters |

**Decided 2026-12-13 by the user:** D1 the problem; D2 a saved flag per
problem; D4 as proposed; D5 changed: the Entities view (its scene and the
shapes' STL export) shows no problem's play and bevel at all, only its own
look; the problem's model shows in the Puzzle and Solver tabs. D3 and D6 as
proposed. **2026-12-14:** the Legacy style draws the problem's play and
bevel too (`voxel_c::getDrawingMeshFor`); the Flat style keeps the voxels
for now.

**2026-12-21, the default play and bevel** (the user, with the review of
#247): a problem whose pieces may rotate and that stores no model is made
with play 0.02 and bevel 0.05 (`turnModel`; the solver, the Play and Bevel
fields, burrTxt `-R`, Python); one that never turns keeps the STL export's
0.002 and 0.03 (`slideModel`), so it exports and draws as before.
`rotationModelOf` picks between them by the flag, the views' STL style draws
a turning problem at its model even when none is stored, and a file whose
turns were found before any model was stored (no `rotationPlay` at all)
gets `slideModel`, the default they were checked for then.

One consequence for the library (R2): `rotationContextFor` does **not** gate
on the flag. burrTxt `-R`, Python `solve(rotations=...)` and the FLTK
Rotation moves choice ask for turns explicitly; the Qt GUI asks only for a
problem whose pieces may rotate. A solve that turns pieces switches the
flag on (`storeSolveRotationModel`), so the file says so whichever front
end solved it.

## 3. Phases

Each phase builds, passes `[ui]`, the library tags it touches and the five
Qt suites (serially, from PowerShell), and is one commit or a few.

### R1. Turns in the 3D view (no decision needed)

The player plays a turning disassembly instead of refusing it.

* **uicore `SolutionScene`.**
  * Keep each piece's base shape (before the assembly's transformation)
    and build its mesh per orientation on demand, cached by orientation
    (`getTrans`, 24 on the cube grid). FLTK swaps the mesh the same way
    (`voxelFrame_c::updatePositions`).
  * `compose` applies, per piece, `T(P + d) · R(θ) · T(−P)` on top of the
    move (`getTurn`: axis, angle, pivot, shift), to positions and
    normals; `edge` and `cell` are untouched (`shift` is zero in this
    scene). A turn is a rotation about a principal axis, so it is a
    coordinate swap plus a sign and a 2×2 rotation, cheap enough per
    vertex.
  * The bounds take the turned vertices in.
  * A per-piece model matrix in the renderer instead of the copy (#231
    suggests it) is left for later: the copy is what every frame does
    today, and the renderer's change is larger. Measure first (a quarter
    turn of the largest test file at 60 fps).
* **Player.** `PlayerState::HasTurns` and its message go;
  `SolutionFacts::turns` stays (the list's facts, R5). The stored path for
  the Movements explorer stays withheld for turning disassemblies until R7.
* **Tests (`test_ui_solutionscene.cpp`).**
  * `turning-disassembly.xmpuzzle`: at the start and end of every turn the
    drawn cube centres equal the recorded states' (the library test
    "the animation of every rotation starts and ends on the recorded
    states" for the Qt scene).
  * At the middle of a quarter turn a cube centre lies on the arc
    about the pivot (no jump: the distance to the pivot is kept).
  * Normals stay unit length.
* **Qt test.** The turning file is playable: the player shows, steps through
  a turn, and the move line counts it.

### R2. The library: the model per problem (D1, D2, D4)

* `problem_c`:
  * `bool rotations`, `std::optional<rotationGeometry::model_t> model`;
  * `setRotations`, `getRotationModel`, `setRotationModel`,
    `clearRotationModel`, `droppedByRotationModel(model)`;
  * the reset rules of `puzzle_c::setRotationModel` move here, applied to
    the one problem: a change makes the problem's results unknown, a
    tighter model drops the disassemblies that turn.
* `puzzle_c`: the model members and methods go; the loader copies
  `<puzzle rotationPlay rotationBevel>` into each problem (D4);
  `validRotationModel` becomes a free function in `rotationgeometry.h`.
* `rotationModelOf(problem)` reads the problem (the search already asks
  for the problem's model, so the solver does not change);
  `rotationModelOf(puzzle)` goes.
* `rotationContextFor` does not look at the flag (see the decisions);
  `storeSolveRotationModel(problem, settings)` stores the model when the
  problem has none and switches the flag on.
* File format: `<problem rotations="1" rotationPlay= rotationBevel=>`; the
  `version="3"` rule (turns or measured play force 3) is unchanged.
* Callers:
  * `burrTxt -m` sets the model of the problems it solves;
  * Python: `Problem.rotation_model`, `Problem.rotations`, and
    `Puzzle.rotation_model` goes. Rotations are in no release, so there is
    no deprecation period;
  * FLTK: Play and Bevel move to the Problems tab and edit the current
    problem; the Rotation moves choice is greyed out for a problem whose
    pieces may not rotate;
  * `puzzleHistory_c`: the snapshot's model moves into `snapProblem`;
    `droppedByRestore` (`lostByRestore` since 2026-12-25) sums over the problems;
  * the STL exporters and views follow D5.
* Tests:
  * the existing `[rotation]` tests, moved to the problem's model;
  * an old file with a puzzle model loads with each problem's (D4);
  * a save round-trip;
  * a tighter model drops only that problem's turning disassemblies;
  * undo across a model change.

### R3. Puzzle tab: the Movement section

Port the inert controls by hand: the sliding branch's Movement section
does not exist here, so no cherry-pick. Then make them live.

* In the Problems section, under the result's settings: "Pieces may rotate"
  (cube grid only; elsewhere hidden with a one-line reason), and Play and
  Bevel shown while it is on.
* Each change is one undoable edit through the document
  (`DocumentController::editStructure`).
  * Values out of range are refused in place (`validRotationModel`), with
    the range in the error text.
  * A change that drops turning disassemblies asks first, saying how
    many (`droppedByRotationModel`), as `cb_RotationModel` does.
  * Before the edit, the player and the Movements explorer are dropped:
    they point into the disassembly.
* uicore: a `rotationModelEdit` helper (validate, count, apply), tested.
* Python `Problem.rotation` from the inert commit becomes R2's real
  `Problem.rotations`.
* Tests:
  * the switch and fields show only on the cube grid;
  * an invalid value is refused;
  * a tighter model asks, and "keep" changes nothing;
  * undo restores.

### R4. Solver: the rotation search (D3)

* Rotation search: Fast, Balanced (default) or Slow, beside the other
  search options. It is a session value in `SolverController`, shown only
  while the problem's pieces may rotate.
* `solverSettings()`:
  * sets `solver.rotation.mode`;
  * `run()` adds `PAR_ROTATION_MOVES` when the problem rotates;
  * a fresh solve that disassembles calls `storeSolveRotationModel` (FLTK
    1232–1250);
  * `noteSolveRotationMode` is called on every start.
* Status texts:
  * "finished, with other rotation moves" / "paused, with other rotation
    moves" when `solvedWithRotationMode` differs from the choice;
  * "finished, turns may be missing" when `rotationsSkipped()` is
    non-zero, with what was skipped (`getSkipped`: the radius, the
    planner) in its tooltip.
  * The decision of which text applies goes in uicore
    (`btui::solverStatus`), with a test.
* Analyse: the worker builds `rotationContextFor(problem, settings.rotation)`
  itself, next to `disassembler_0_c`, so the tables are never built on
  the GUI thread.
* Stop, Quit and the Analyse cancel never wait on a planner:
  * check that Stop reaches the planner in Balanced and Slow (4200190b);
  * a test stops a Slow solve of a TIC within a bound.
* `releaseRotationTables()` when the document is replaced. The call waits
  on a table build's lock, so it runs only once the solve thread and the
  analysis worker are joined, never while an abandoned build runs.
* Tests:
  * a TIC from `test/data` comes apart with Balanced and not with
    rotation off;
  * the mode is recorded;
  * changing the effort after a solve shows the "other rotation moves"
    text;
  * Analyse of a turning assembly finds its disassembly.

### R5. The list and the moves line

* `SolutionFacts`:
  * gains `turns` as a count (`separation_c::sumRotations`);
  * gains the measured play (`solution_c::getPlay`: lower and upper, the
    bevel's when measured).
* uicore text helpers ported from FLTK `playText` / `movesTooltip`
  (mainwindow.cpp 2701–2791), tested.
* The list's facts row:
  * says "2 turns" beside the moves;
  * the moves line and its tooltip show the play range.
* Tests: the facts of the turning file; the texts for measured and
  unmeasured play.

### R6. Optimize turns

* An "Optimize turns" action on the selected solution, enabled when its
  disassembly turns.
* A dialog in the Dialogs layer:
  * `optimizeTurns` runs on a `std::jthread` on a copy of the disassembly
    and the assembly;
  * the progress bar polls `optimizeControl_t::done`;
  * Cancel sets `stop` and never joins on the GUI thread (the poll
    retires the worker, as the solve thread is);
  * the result says the play and bevel needed against the problem's
    values, with the margin (FLTK `showMeasured`);
  * Keep stores the copy and the play (`setDisassembly`, `setPlay`) as a
    results edit, with the player dropped first. It never changes the
    model ("Optimize Turns only reports", 2026-11-13).
* uicore: `btui::optimizeReport` for the texts, tested.
* Tests:
  * the turning file: optimize, keep, and the list shows the measured
    range;
  * Cancel leaves the solution as it was;
  * closing the document while it runs neither crashes nor hangs.

### R7. The Movements explorer with turns (D6)

* `MovementTree`:
  * builds the problem's rotation context and passes it to the
    analysator;
  * the node key takes in the orientations (`state_c` rot);
  * a turn's row shows axis, sense and the pieces, e.g. "↻ x S3 S5";
  * a stored turning path is followed (the `turns` refusal in
    `openMovements` goes).
* The player in the explorer plays turns (from R1).
* Tests:
  * the turning file's stored path is found in the tree, turn included;
  * Analyze all on it ends.

### R8. Undo, STL, wrap-up

* Undo and redo ask before bringing back a tighter model, counting
  `droppedByUndo` / `droppedByRedo` (now `lostByUndo` / `lostByRedo`) along with `undoCostsSolutions`
  (FLTK 1750, 1761), in `DocumentController::undo/redo`.
* STL export of a solution follows the solution's problem's model
  (`followModel`) and shows `stlModelNote`; the shapes' export follows
  D5.
* Optional, if the R1 measurement asks for it: per-piece model matrices in
  the renderer.
* Optional (library): `state_c` rot and pos in one allocation.
* Docs:
  * `src/qtgui/README.md` status;
  * `llm_docs/uicore_map.md` for new files;
  * the rotation design doc's "Front ends" table, Qt column;
  * the spec status plan §4;
  * this plan's status section.

## 4. Order and size

R1 first (independent, and it removes the most visible gap); then R2 →
R3 → R4 → R5 → R6 → R7 → R8. R2 is the only phase that touches the file
format and the FLTK GUI; it waits for the user's word on D1, D2, D4 and D5.
One PR for the whole branch, as #231 asks for the set; if it grows past
review size, R1 and R2 can go first as their own PR.

## 5. Risks

* **The mesh cache's memory:** up to 24 meshes per piece. They are built
  lazily, only for the orientations a disassembly reaches (a few).
* **Balanced on big puzzles that need no turn** (PelikanBurr: >300 s at
  the default model, design doc "Rotation modes"). The Qt GUI offers
  rotation only where the problem asks for it (D2), so plain puzzles are
  not affected.
* **Table builds on the GUI thread:** none, provided every
  `rotationContextFor` runs in a worker (solve thread, Analyse worker,
  Movements tree's worker, Optimize worker). The Movements tree's tables
  are built on a worker before it opens (R7), and its search runs on a
  worker too (2026-12-14).
* **Changing a model under an open player or explorer:** drop them first
  (design doc "The model"), in R3 and R8 alike.

## 6. Status

| Phase | State |
|---|---|
| R1 | built 2026-12-13: `SolutionScene` keeps a mesh per orientation, built when first shown, and turns a piece in `compose`; `PlayerState::HasTurns` is gone. Tests: "a piece turns through a rotation move without a jump" (`[ui][solutionscene]`), and the Qt test plays the turning file through. The renderer's per-piece matrices are not measured yet (R8). |
| R2 | built 2026-12-13: `problem_c` holds `rotations` and its own model, saved as `<problem rotations="1" rotationPlay rotationBevel>`; a legacy `<puzzle rotationPlay rotationBevel>` goes to every problem and switches `rotations` on where the problem was solved with turns (D4). burrTxt `-m`, FLTK's Rotation model dialog, Python `Problem.rotations` / `Problem.rotation_model`, undo, the STL style and the STL export follow the problem; the Entities view and the shapes' export draw no model (D5). |
| R3 | built 2026-12-13: a Movement section in the right card, on the cube grid only (elsewhere it is left out rather than holding a line that says so): "Pieces may rotate", then Play and Bevel while it is on. Each is one undo step (`btui::setRotations`, `btui::setRotationModel`, checked by `btui::checkRotationModel`); a value out of range is refused under the fields with the range. A tighter model asks first, naming how many disassemblies it drops; the undo step brings the play and bevel back, not them (a solution cannot be copied into the step), so the file stays unsaved past an undo. The Solver lets go of its player on any change made while it is out of sight. Undo to a tighter model drops turning disassemblies that were sound at it (the library's rule: tighter than now drops); R8's prompt covers it. |
| R4 | built 2026-12-13: Rotation search (Fast, Balanced, Slow) in Search options, while the problem's pieces may rotate; it is one of the per-problem session options (`btui::SolverOptions::rotation`) and counts as changed only there. `btui::rotationMode` gives the mode, `btui::solverParameters` adds `PAR_ROTATION_MOVES` with the disassembly check. A fresh solve with turns stores the model (`storeSolveRotationModel`); every solve that disassembles records its mode (`noteSolveRotationMode`, `off` too, as FLTK). The Activity adds "with other rotation moves" and "turns may be missing" (`btui::runNote`). Analyse builds its rotation context in its worker and Stop cuts the planner short (`rotationContext_c::stop`); the tables go when the document is replaced. 2026-12-14: the Activity's tooltip gives the reasons turns were skipped, in burrTxt's words (`btui::skippedTurns`), kept per problem after the run until the next; Stop no longer waits for the disassemblies in flight: they give up, are salvaged and done again on Continue (`disassemblerPool_c::requestStop`; `spec/DisasmPool.tla`, `Pipeline.tla` model it), 12 s → 16 ms on the turning file, and a test bounds it. |
| R5 | built 2026-12-13: `SolutionFacts::turns` counts the turns, `SolutionFacts::play` holds the measured play; the Moves tile says "12 · 3 turns · play 0.002–0.004" and its tooltip what the play means (legacy `movesTooltip`). |
| R7 | built 2026-12-13, ahead of R6 (the user's call): `btui::MovementTree` takes the problem's rotation context, canonicalises its root as the disassembler does and compares orientations; a turn is a move with its `stateRotation_t`, `shift` and `trans`, and `moveAt` runs it along its path (`rotationTurnAt`, shared with `disasmToMoves_c`). A stored path is followed through its turns; a tree that only slides stops at the first. The Qt explorer builds the tables on a worker (`rotationTablesJob`, lib), says "Preparing the turns…" meanwhile, words a turn "↺ x" (an arrow icon and "x" since the review of #247: the bundled fonts have no ↺ ↻; spoken "a quarter turn about x, counterclockwise seen from +x") and eases a picked turn along its path. Tests: every turn kind on every axis, either way, traced by the player and the scene (`test/turn_helpers.h`); the turning file's path, positions, Analyze and Analyze all in the tree; the Qt explorer end to end. Since 2026-12-14 the tree searches turns as a solve would, with the Rotation search chosen (another one opens another tree), a state's search on a worker thread (`MovementTree::beginAnalyze` / `beginNext`, `searchStep`, `endSearch`): balanced's planner took 293 s on one state of AAA_most_rotations (fast 4 ms), so Stop cuts the planner short (`rotationContext_c::stop`, then `resume`) and drops that state's search; the document is busy while it searches. A group that can come out is one removal, not also a turn at every pivot (user feedback 2026-12-14: 48 such turns in one state of the turning file): `setSkipPartialRemovals` leaves those turns out as it does the slides. |
| R6 | built 2026-12-14: Manage ▸ Optimize turns… measures the selected solution's turns on a worker over copies (`btui::TurnOptimizer`, `optimizeTurns`), with progress and Cancel; the dialog gives the play and bevel bounds against the problem's, with the margins (`btui::optimizeReport`). Keep stores the disassembly with its measured paths and its play (`solution_c::setDisassembly`, `setPlay`), never the model; closing drops it. The document is busy meanwhile. Tests: `[ui][optimize]` (a fresh disassembly at a loose model: the stored one takes minutes), the Qt dialog end to end. |
| R8 | built 2026-12-14: undo and redo ask, every time, before bringing back a model that drops turning disassemblies or (since 2026-12-25) starts a problem's search over (`DocumentSession::lostByUndo` / `lostByRedo`); the STL export follows the model (R2); the Legacy style draws the problem's play and bevel (D5, above); "Assemblies and disassembly" says it turns pieces where they may rotate. Not done, optional: per-piece model matrices in the renderer (no slowness seen to measure), `state_c` in one allocation. |

## 7. Review of #247 (2026-12-21)

Fixed on the branch, each with a test unless said:

- **Rotation data off the cube grid**: Convert drops `rotations` and the
  model (the loader refuses them elsewhere); Python's `problem.rotations =
  True` and `problem.rotation_model = ...` raise on other grids.
- **"Pieces may rotate" off survives a save**: written `rotations="0"` when a
  solve turned the pieces, and the load infers the flag only when the
  attribute is missing (`problem_c::turnedBefore`).
- **Quit stops everything that keeps the document busy**:
  `SolverController::stopAll` also stops the Movements search and dismisses
  Optimize turns.
- **The node refcount is atomic** (`disassemblerNode_c`): the player's path
  step and the explorer's worker add nodes under one state. Measured with
  burrTxt (debug -O2 build, before / after): Burr-Glar `-d` 115.3, 117.1 s /
  119.9, 108.5 s; AAA_most_rotations `-R balanced` 2.6–3.1 s both: no
  difference above the noise.
- **The player follows a replaced disassembly** (Analyse's), compared move
  for move when a solution changed (`samePlayerDisassembly`,
  `btui::separationText`), as the explorer does.
- **Play or Bevel that starts the search over asks first**, in FLTK's words
  ("Start the search over?", "Change the pieces"), and with the drop
  together when both happen.
- A stopped analysis whose planner was cut short stores no "cannot be taken
  apart"; Start closes the explorer (its worker waited for) before the run
  resets the hotspots; a failed tables build says why and is not retried for
  the same job (no test: nothing makes the build fail on demand); the STL
  note of a shape alone compares with the problems that turn it
  (`shapeRotationModel`); the meter and the state line wait for the tree;
  "turn(s)" and "cell(s)" are spelled out.
- Nits: the turn arrows are icons (`turn-ccw.svg`, `turn-cw.svg`), two stale
  comments, two doc comments back above their functions.
- The rotation switch's label switches it too (the user's request).

Not done, offered as a follow-up: moving the explorer's worker (`Searcher`,
`TablesBuild`) and the run / stop / busy decision out of
`solvercontroller.cpp` into uicore, as `TurnOptimizer` is.

### Issues of 2026-12-25

- **Undo and Redo ask before a search starts over**, not only before turning
  disassemblies go: `puzzleHistory_c::lostByUndo` / `lostByRedo` count both,
  the question has the direct edit's titles and buttons
  (`DocumentController::modelLossTitle`), and FLTK asks the same
  (`confirmHistoryDrop`). Which problem gets which model is found by running
  the restore on a copy, as `costsSolutions` does. Pairing by place would
  ask, on the undo of a delete, about a problem the undo leaves alone.
- **Play and Bevel let go of the keyboard when the workspace changes**, as
  does every field of the Puzzle right card; what is half typed goes in.
  Enter keeps the keyboard in the field, so that Tab goes on from there, and
  undo and redo are the document's again until something is typed. An undo
  that hides the fields moves the keyboard to the rotation switch.
