# burrtools-qt against the spec: status, deviations, plan (2026-12-10)

A temporary working plan. It compares the Qt GUI with
[`design-spec/BurrTools-SPEC-FULL-FINAL-v6.md`](../design-spec/BurrTools-SPEC-FULL-FINAL-v6.md)
and lists what is left. Read against `04ef0495`: master's `248bb93c` (#216)
plus the two commits of #241 (`fix/qt-solver-review-fixes`). Nothing was
built or run for it; the code was read and spot-checked against the spec.

Updated 2026-12-25 on master `5d8a2277` with the Movements explorer (#246):
what has been settled or corrected since says so.

## 1. What is done

| Phase | Spec content | State |
| :--- | :--- | :--- |
| P0, P1, P1b | Primitives, theme, the 3D view's host, shell, status bar, layout modes, File ▸ New's voxel types | Done |
| P2–P6 | Shapes list, drawing colour, voxel editor, 3D editing, inspector | Done; spec review 2026-10-29 |
| P7, P9, P12a/b/c | Settings, workspace rail, density, keyboard, help window | Done, but the help window has no Solver group (section 2.3) |
| P10 | Puzzle workspace | Done; review 2026-11-14 |
| P11 | Solver workspace | Done; review 2026-11-16. The Movements explorer is in the right card since 2026-12-12 (#246); no drawer, Placements or Step |
| **P8** | Polish and cut-over | A few items only: the OS pointer in the edit cursors, Dim other layers in the STL style, reduced motion, the 2026-10-13 accessibility fixes |

The README's three spec reviews map every acceptance criterion of C00–C22
to tests, AC-C21-05 (the drawer) aside. Spot-checked and matching: the
Settings rows against C12's catalogue; the density tokens (rail 60 / 44,
cards 320 / 340 and 264 / 320); scrim and Esc closing dialogs; the Settings
search listing shortcuts; mouse inputs as dashed tokens in the shortcuts
window; the Solver's run states, texts, empty states and status sentence;
the Puzzle scene's hint.

67 AC ids and 68 test-plan ids of the spec are cited nowhere in the code or
the tests. That is not a gap by itself: the reviews trace them by test name.

## 2. Deviations from the spec

### 2.1 Documented: README and the spec's deviation table (intentional)

- Shell and keys: no top bar, Settings in File, Light by default, F2 stays
  Save, Focus 3D is `Ctrl+Shift+F`, Single-key shortcuts setting.
- C01–C09: delete confirmation, weight floor, rows move aside while
  dragging; the slab as a 2D grid, ghosts behind voxels; no XZ / YZ for
  prisms; Add colour is quick.
- Puzzle: several groups per piece, no Default row in the colour matrix, a
  new problem has no result, neutral problem chips, optional copies solid.
- Solver: Keep every (not Drop below level), Continue after Prepare,
  options per session, deleting a disassembly keeps its level, the
  explorer off, the list and piece display heights, the wireframe look,
  Just count / Keep mirror / Keep rotated gone, Don't keep the
  disassemblies moved to Search options.

### 2.2 Documented in the README only until 2026-12-25 (intentional)

C16, C17, C18, C20 and C21 are in the spec's deviation table now, with an
"As built" note at the head of C16, C17, C18 and C20.

- **C18 scene** (2026-11-17, 2026-11-28): two zones (RESULT, IN THIS
  PUZZLE), the selected piece moved into its card, brackets "S2 Label ×3",
  stacks past 16 copies, a click on empty space deselects (AC-C18-03). The
  spec's C18 still has the SELECTED slot and the 5-a-row grid.
- **C20** Manage's entries lost legacy's abbreviations (D DA, A M DA, ...).
- **C21** the 3D view's tag shortens step by step ("Soln 1/12", two lines,
  under the toolbar).
- **C16 / C17**: the "Piece & rules" card, tiles 96 x 44, matrix cells
  30 x 24, Groups always shown, the fixed count's wording.
- Additions: Selawik on Linux, the shape colour sets (Okhsl, Muted,
  Legacy), Area mode, the player refusing disassemblies that turn pieces
  (#231; it plays them since 2026-12-13, `design/2026-12-13-qtgui-rotations.md`).

### 2.3 Not documented, or documented wrongly

| Item | Intentional? | Where |
| :--- | :--- | :--- |
| **Help ▸ Keyboard shortcuts has no Solver group** (C22, AC-C22-01); it has one for the Movements tree (2026-12-10). The Solver's keys are hard-coded in QML and `SolverController::key`, outside the command table (the qtgui rule 3) | No: `KeyboardShortcutsDialog.qml` says the Solver group "joins when the feature does" | `src/qtgui/commandcontroller.cpp` (`shortcutHelp`), `SolverRightCard.qml` (`solverKey`, `claimsKey`) |
| **"Fade out removed pieces" does nothing**: stored, read by no one; the Solver scene always fades. (The README's deferred table said the row does not exist; corrected 2026-12-25) | No; a dead switch users see | `settingscontroller.cpp` (`fadePieces`), `uicore/solutionscene.cpp` (alpha) |
| P11 decisions and spec line 3382 say "the history keeps no solutions"; it keeps them within a 512 MiB budget, as the README's deviations and P10 decisions say | Yes; text corrected 2026-12-25 | `uicore/puzzlehistory.cpp` (`setSolutionBudget`) |
| `gui-migration.md`: "a new problem's result is the first shape"; it has none | Yes; text corrected 2026-12-25 | `uicore/problemlist.h` (`newProblem`) |
| `gui-migration.md` had no row for the shared `uicore/stlnames` | Row added 2026-12-25 | `src/gui/stlexportsolution.cpp` includes it |
| The README's P10 decisions: "at most 100 copies are drawn"; the code allows 300 | Text corrected 2026-12-25 | `uicore/puzzlescene.h` (`maxSceneObjects`) |
| The README's status: "draft #216"; it is merged | Text corrected 2026-12-25 | `src/qtgui/README.md` status table |
| Minimum window: the spec says 1280 x 800 (§02, P8) and 960 (C11); the code has 960 x 640 | The spec now says 960 x 640 throughout (2026-12-25): the width is its own later revision's (Rev 5.2), the height the code's | `qml/Main.qml` |
| The List / Slider choice: C20 says it persists, §03 says session; the code keeps it for the session | C20 now says session too (2026-12-25), as §03 and the code | `SolverController::view` |
| Performance budgets (§6): the hover pick is tested at 16 ms, the spec says 4; opening Settings (< 100 ms), a shape switch (< 50 ms) and layout transitions are not measured | Gap (P8) | `test/qtgui/test_editor.cpp` |

## 3. Plan for what is pending

1. **Docs**: done 2026-12-25, in #246: the stale texts of 2.3; rows in the
   spec's deviation table for C16 to C18, C20's abbreviations, C21's tag; the
   two spec conflicts; the `stlnames` row in `gui-migration.md`.
2. **The two unrecorded gaps**: the Solver's keys into the command table
   with a Solver scope, so Help gets its group (and a test); Fade out
   removed pieces wired into `SolutionScene` (alpha 0 or 1 when off), or
   the row removed.
3. **P8 accessibility**: a text-scale factor and a high-contrast token set;
   small screens (clamp to the screen, scroll below the minimum); the dark
   danger button's text and the remaining light-theme pairs; progress and
   errors announced (Status dialog, image export, STL preview); the
   Shortcuts window and the Settings rows by keyboard; 24 x 24 piece
   buttons; a screen reader and the accessibility tree on a real system.
4. **P8 performance**: tests for the §6 budgets; the AOT typing pass (1026
   bindings left to the engine on CI's 6.11); coalesced command-state
   bumps; Linux start-up measured.
5. **P8 robustness**: STL export written atomically (`src/lib`, shared);
   image export's memory; the device-loss and resize hardening; Alt+click
   on KDE; a delete of a problem or shape and a colour's removal keeping
   their solutions for undo.
6. **P8 visual**: dark-theme audit, tooltip texts against the spec, the
   manual scripts of §7 (journeys at 1.0 / 1.6 and 960 dp), the screenshot
   comparison of §5 (its `reference/screenshots` is not in the repository:
   bring it in, or let the gallery references stand for it).
7. **Legacy follow-up** (`gui-migration.md`'s "to do" row): legacy calls
   `btui::puzzletools`. (Legacy saves through a copy since 2026-12-25, #243.)
8. **Cut-over**: `burrtools-qt` as the released program, `src/gui` and
   FLTK removed, dead code, user docs and screenshots, a ChangeLog entry.

## 4. Future items, and what blocks the cut-over

The spec ends with P8, and P8 removes legacy. Three things set for after
P8 would then have been lost to users:

- **The movement and placement browsers** (legacy `movementbrowser.cpp`,
  `placementbrowser.cpp`). Decided 2026-12-10: Placements goes for good,
  Movements is rebuilt (the movements explorer plan).
- **Disassemblies that turn pieces** (#231): ported 2026-12-13/14 on
  `feat/qt-rotations` (`design/2026-12-13-qtgui-rotations.md`, R1–R8): the
  player turns pieces, play and bevel are the problem's (the user's call),
  the solver, Analyse and the Movements explorer search with turns, and
  Optimize turns measures a solution. Left: the Flat style's play and
  bevel (deferred).
- **Step** goes when #226 replaces the assembler.

Port them before the cut-over, or accept the loss: a product decision.

### Ideas for after the redesign (README, not in the spec)

None started: scrubbing the layer strip by dragging; a New menu of
standard shapes; a problem made from the pieces; materials and more voxel
styles; a background for the 3D view; more and user-made themes (changes
AC-C12-08). Also open: staged loading, to be redone on the XML stack
(#232–#234, merged 2026-12-24 and -25).

### Instanced drawing for the Puzzle scene

**Now.** `btui::buildPuzzleScene` makes one mesh of every vertex of every
copy, each object's vertices round its own centre, its place added by the
shader after the rotation (so turning the view rebuilds nothing). It is
built again for a piece selected (the others go to 55 % through their
vertex colours, `othersAlpha`), on entering Puzzle, for a count change, and
for a resize that changes the number of stack columns. 1–2 ms on the
examples, 43 ms on the synthetic worst case (100 copies of a 16³
checkerboard; performance guide, the Puzzle workspace). Copies past
`maxSceneObjects` (300) or `maxSceneVertices` (3 M) are left out and
counted as not drawn; a count can be 65535.

**The change.**
- uicore: `PuzzleScene` as one mesh per shape (cached by shape, voxel
  style and colour view, dropped when the shape is edited) and a list of
  instances: place, dp shift (`SceneObject::shift`), shade and alpha, copy
  colour, selected. Frames, brackets, captions and `objectAt` already work
  from per-object data. Tests in `test_ui_puzzlescene`.
- The renderer: a pipeline with per-instance vertex input, each shape drawn
  once with an instance count; `mesh.vert` and the line shaders read the
  instance attributes; the shaders compiled again for every backend
  (`qsb`; start-up cost measured as the performance guide does). The
  variable-voxel outlines and edge lines get the same.
- A selection then uploads only the instance buffer: no mesh is rebuilt.
- See-through faces: instances sorted back to front and each shape's faces
  once in its own space, which also settles the deferred row "See-through
  voxels sort by object side".
- The vertex budget becomes per shape; `maxSceneObjects` can rise a lot.
- `btui::SolutionScene` already builds one mesh per piece and only moves
  them: one "mesh per shape, transform per object" path for both scenes.

**Risk.** Instancing is an optional feature of Qt's GPU layer (expected on
Direct3D 11, Metal, Vulkan; not on old OpenGL): check it at start-up and
keep today's one-mesh path as the fallback. Measure a selection's cost and
the frame time with `bench_ui` and a stress puzzle, before and after.

### A table model for the colour matrix

**Now** (`PuzzleRightCard.qml`): a `Grid` with one `Repeater` over
`App.puzzle.rules`, a row per (piece colour, result colour), in a
horizontal Flickable. A cell is a `MatrixToggle` of four objects
(Rectangle, HoverHandler, TapHandler, Icon). At 63 colours, the library's
limit, that is 3,969 cells and some 16,000 objects: about 3 s to the first
frame (20 colours: 155 ms). A shut section makes nothing. `PuzzleController`
builds all n² rows (`QVariantList`, two `QString`s each) at every refresh
of the Puzzle lists; `setRows` at the same count keeps the delegates, so a
toggle is cheap and the cost is making the cells.

**The change.**
- A `QAbstractTableModel`: rows the piece colours, columns the result
  colours, roles `allowed` and the names; `data()` asks
  `btui::colourRule` when asked, so no n² rows are built.
- A QML `TableView` with reused cells: only the cells on screen exist
  (about 100, not 3,969). The swatch headers follow its scroll (header
  views, or today's headers tied to `contentX` / `contentY`).
- Kept: the keyboard cursor (`rules.cursorPiece` / `cursorResult`, scrolled
  in with `positionViewAtCell`) and its rule of one highlight at a time
  between keys and pointer; the ringed header of the cell under the
  pointer or keys; the line saying the cell's rule; the three presets.
- A layout decision: the card scrolls past the matrix today; a `TableView`
  wants a height of its own, so the matrix would scroll inside a fixed
  area.
- Tests that find cells by `puzzle.rules.cell.<piece>.<result>` scroll to
  them first, or test the model. Cells off screen are also gone from the
  accessibility tree; the keyboard cursor, which announces each cell, is
  the way through.
- If `TableView` is not quick enough: the whole matrix as one painted C++
  item, as `VoxelGridItem` draws the 2D grid, with hit-testing in C++ and
  an accessibility interface of its own for the cells' names.

Only puzzles with many colours meet this: low priority, after P8.

## 5. Legacy's placement browser, for the record

`src/gui/placementbrowser.cpp`: a modal window over the assembler's state.

| Control | Where | Does |
| :--- | :--- | :--- |
| Piece slider | top, horizontal, full width | the piece, 0 … pieces − 1 (copies, not shapes); resets the placement to 0 |
| Placement slider | left of the 3D view, vertical, with its value | the piece's placements, 0 … count − 1: each an orientation and a position inside the result (`assembler_0_c::getPiecePlacement` walks the piece's column of the exact-cover matrix); greyed out at 0 placements |
| Zoom slider | right edge of the 3D view | the 3D view group's own zoom (0–6) |
| Keys | | ↑ ↓ the placement, ← → the piece |

The count is the column's current length, so it shrinks once the assembler
has covered rows (hence the window's warning when the assembler is
neither at its start nor at its end). Only `assembler_0_c` supports it.
Decided 2026-12-10: not ported; the Qt GUI's Placements is removed.
