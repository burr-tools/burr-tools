# burrtools — the GUI (Qt 6 Quick)

`burrtools` is the GUI BurrTools releases, built with Qt 6 Quick and drawn
through Qt's GPU layer. The FLTK program it replaced (`src/gui`) is released
beside it as `burrtools-legacy` for now; that one is frozen, and every change
to the user interface is made here
([the rules](../../design-spec/gui-migration.md#the-legacy-gui-while-both-exist);
how the switch was made: `design/2026-12-26-qt-default-binary.md`).
Up to 2026-12-26 it was called `burrtools-qt`. "Legacy" is the FLTK GUI.

- **What it should become:** [`design-spec/BurrTools-SPEC-FULL-FINAL-v6.md`](../../design-spec/BurrTools-SPEC-FULL-FINAL-v6.md),
  the whole spec in one file: components C00–C22, primitives PR-01…PR-32,
  design tokens, density, phases P0…P12, the test plan. It is the spec
  bundle's documents one after another, each marked `<!-- FILE: path -->`,
  so a reference such as `foundations/density.md` or "design-tokens §7" in
  the code is found by searching for it there. (The bundle's assets and its
  HTML mock are not in the repository; the GUI's own copies of the glyphs,
  icons and tokens are in `resources/`.)
- **Why Qt Quick, and how:** [`design-spec/gui-migration.md`](../../design-spec/gui-migration.md)
  and the spec's `foundations/qtquick-implementation-guide.md` part.
- **How to build, run, test and package it:** [`BUILD.md`](../../BUILD.md#the-gui-burrtools-qt-6).

## Status

| Phase | Content | State |
| :--- | :--- | :--- |
| P0 Foundations | QML module, theme from the design tokens, QRhi 3D host, Qt Quick Test harness, primitives, component gallery with reference images | Done. The Chip came with P2; the GlyphButton, the Stepper and the composed edit cursors with P4; the ActionButton and AccordionSection with P6 |
| P1 Shell and layout (C00, C10, C11) | Native window and title, menus, cards with rails and Focus modes, status bar | Done; the cursor readout since P4 |
| P1b New puzzle voxel type (C14) | File ▸ New's five types, the read-only type chip | Done |
| P7 Settings (C12), P9 Workspace rail (C15), P12c Help window (C22) | The Settings dialog with search, the rail, Help ▸ Keyboard shortcuts | Done |
| P12a/b Density and keyboard | Standard and Minimal geometry, global keys, Alt to reach the menus (also with the menu bar hidden), Minimal's auto-hiding 3D toolbar | Done; the auto-hiding toolbar since 2026-10-28. An audit on 2026-10-27 found the Voxel editor ignoring the density and five smaller gaps (rail captions, "+", button and status bar sizes, the toolbar's height); fixed, and `qtgui_density_tokens` now fails on a density token no component reads |
| — Legacy dialogs | Comment, About, Convert, Import assemblies, Status, STL / vector / image export | Ported |
| — 3D view | Camera, gestures with eased wheel zoom, view cube with animated snaps, Home / F, Display menu, three voxel styles, the layer slab and Dim other layers | Done; editing in it since P5 |
| P2 Shapes sidebar (C01) | New, duplicate, delete (it asks only when solutions would be lost), inline rename, weight, reorder by drag, menu or `Alt+↑/↓`, the row context menu, the list's keys, the rail's `+` and keyboard, the Chip (PR-08) | Done (second cut) |
| P3 Drawing colour (C09) | The voxel editor's footer: current colour and name, palette (one Tab stop, ← →), the colour menu (Edit, Remove), Add at once with the next preset colour (Edit changes it), the collapsed rail's swatch | Done; the 2D grid paints with it since P4, 3D editing with P5 |
| P4 Voxel editor (C07, C08, C02) | The tools 1–4 (keys, a one-stop strip), the quick tools (Shift, Alt, Ctrl; right-click erases), Mirror and Span, the planes (XZ and YZ for all but prisms), the layer strip with its dots, the 2D grid of every voxel type with rulers, hover outline, readout and composed cursors, strokes as one undo step, Grid size with Apply to all and the blocked shrink, the GlyphButton and Stepper | Done (second cut) |
| P5 3D editing (rest of C06) | Edit mode (the Edit button, `E`) with its on and override states, the quick tools in 3D, picking: a voxel's face, the active layer's slab as a 2D grid, the origin of an empty shape; ghosts and the edit cursors under the 3D pointer, the rejected face outlined; the status line naming the target; the two-line hint; the canvas by keyboard (Tab, ring, orbit, pan, zoom, the cube's turns, rolls and faces); Settings ▸ Single-key shortcuts | Done |
| P6 Inspector (C03, C04, C05) | Under the Shapes list: the selected shape's head, then three sections that remember whether they are open -- Transform (each voxel type's buttons: the brick matrix, the prism's and the spheres' nudge pads), Fit & scale (Prune, Center, To origin, Minimize, ×2, ×3), Repair & surface (Fill holes, the inner / outer table); each press one undo step, a blocked one saying why; a Transform button under the pointer or focus previews its result in 3D; the ActionButton and AccordionSection | Done |
| — Entities review (2026-10-29) | The Shapes tab against the spec: every AC of C00–C14 and C22, the element ids both ways, the docs; saving after every kind of edit tested (`TestSaving`) | Done; findings in *Spec review of the Entities workspace* below |
| — Puzzle review (2026-11-14) | The Puzzle tab against the spec: every AC of C16–C18 and those of C11, C15 and the density that name it, the element ids, the test plan's T-C16 … T-C18 | Done; findings in *Spec review of the Puzzle workspace* below |
| P10 Puzzle (C16, C17, C18) | The problems (new, duplicate, delete, rename inline, reorder by the grip, the list's keys), the Result card, In this puzzle as tiles or a table, All pieces with add by +, double-click or drag, the summary strip and status sentence; the Piece & rules card: the selected piece's count, range and groups, Groups, the labelled colour matrix; both collapsed rails; the 3D scene: one object per copy, each turning in place; the PieceTile, LibraryChip, SummaryStrip, MatrixToggle, DashedFrame primitives | Done (third cut); decisions in *P10 decisions* |
| P11 Solver (C19, C20, C21) | Solver card: the problem, What to check, Search options (n changed), Prepare / Start / Continue / Stop with the progress bar, activity, counters and times, the piece chips (Placements removed 2026-12-10, Step 2026-12-12); Solutions card: Manage (remove with hover preview and confirmation, delete and analyse disassemblies in the background), Movements and Export Solution to STL above List (sortable headers, DA marks, moves bars) and Slider views, the empty states; the disassembly player (0.5×–8×, fixed height) floating at the 3D view's bottom centre; the 3D scene of the selected solution at the player's move, wireframe pieces (the outlines Entities draws round variable voxels, Show through solid pieces), the docked explorer drawer (built, then taken out for #216; back on 2026-12-10 as the Movements explorer, in the Solutions card under the list since 2026-12-12: legacy's movement tree with Analyze, Analyze all, Prune, loops and the solution's path, following the player); edits refused while a solve or an analysis runs; the PieceChipButton and DaMark primitives. Beyond the spec (2026-11-15/16): lists of tens of thousands of solutions (incremental reads, 5 / 2 Hz), Analyse by assembly number (opening a large file in stages moved to `feat/staged-loading`; the faster XML parser came with #232-#234) | Done (fourth cut, #216, merged 2026-12-10): every AC of C19–C21 built; decisions in *P11 decisions*, plan and resolved open questions in `design/2026-11-13-qtgui-solver-workspace.md`; *Spec review of the Solver workspace* below lists the criteria still without a test |

### Deferred to the next phase

Work that belongs to the phases above but waits, each for the reason given,
and the phase that takes it on (the plan's *Deferred work by phase*,
below, lists them per phase).

| Item | Spec | Why it waits | Phase |
| :--- | :--- | :--- | :--- |
| Quick tool 2 (Alt+click) on KDE | AC-C06-06 | In the 2D grid and the 3D view since P5, and safe with the Alt menu keys (a tap opens menus; Alt held through a click does not). KDE moves windows on Alt+drag by default, so there the window manager may take the click; untested on that desktop | P8 |
| STL export writes in place | legacy `stlExporter_c::write` (`src/lib`) | It opens the target before building the mesh and ignores write errors: a failing export can leave a truncated file. The library's writer, shared with legacy; the document save no longer has this flaw | P8 |
| Image export memory | `ImageExportController::drawPicture` | Large pages with supersampling need gigabytes and fail late with "could not be drawn"; meshes are built twice per picture (performance guide, P3) | P8 |
| Hardening from the final review | `earlydevice.cpp`, `scenerenderer.cpp`, `main.cpp` | A device loss's reset of the early D3D device is queued to the GUI thread (could race the render thread re-creating its QRhi); the composite pipeline is matched to the render pass by pointer (an address reused after a resize would pass); the early device and pipeline-cache settings are handed to the window after it is shown (safe while its first expose arrives later, as on Windows). None reproduced; each wants a device-loss or resize test under the debug layer | P8 |
| Linux start-up | performance guide | Measured on Windows and macOS only (macOS 15, Apple Silicon, 2026-10-29: `just startup-time` ~0.4 s cold and warm beyond its fixed 1.5 s wait); the plan is in the guide | P8 |
| **Accessibility** (review of 2026-10-13) | WCAG 2.1 AA, spec P8 | Fixed then: shape list and rail chips as named, selectable list items; status bar role, plain-text name, announcements and kept last message; Display menu focus, arrow keys, Esc and radio rows; Settings named; one contrast-based chip-text rule (the 3D tag too); Status problem cells say "no"; tooltips on keyboard focus and as descriptions; dialogs' initial focus and Enter; toggle and tab states; export / import fields named; Alt kept from the menus while a dialog is up. The rest: | |
| — Text size and high contrast | WCAG 1.4.4, 1.4.11 | Fonts are constant dp sizes: Windows' "Make text bigger" changes nothing, and chips/buttons have fixed heights that would clip. High-contrast themes are not detected; the tokens override them. Wants a text-scale factor on the font tokens and a high-contrast token set | P8 |
| — Small screens | WCAG 1.4.10 | Done 2026-12-26: the window is never larger than the screen it opens on; below 960 × 640 dp its content keeps the least size it is readable at (`LayoutModel::leastWidth`: less with a card shown as its rail) and scrolls, by wheel, bars and keyboard focus. Text does not reflow | — |
| — Dark-theme button text | WCAG 1.4.3 | Done: the danger button 2026-12-27 (`onDanger`, dark text in the dark theme, 6.92:1; white was 2.71:1), the accent button 2026-11-07 (`onAccent`, 6.76:1) | — |
| — Remaining contrast | WCAG 1.4.3, 1.4.11 | Done 2026-12-27: the light theme's `muted` is darker (≥ 4.5:1 on every ground and on accentSoft over the panels; was 3.79–4.32:1), the STL preview's error takes `dangerText`, and a toolbar or icon button that is on has a 1 dp accent edge besides its tint. Left: the light theme's accent as small text on accentSoft, 3.6–3.9:1 (the option on in a segmented control, the lit toolbar and rail captions). The control borders and the unchecked switch and matrix cell were fixed 2026-11-07 (`controlLine`, 3:1 on the panels) | P8 |
| — Progress and errors announced | WCAG 4.1.3 | The Status dialog's progress is drawn rectangles (no ProgressBar), image export's progress text and the STL preview's error are not announced. The solver's is done (P11): a named ProgressBar, the run's start, end and stop announced | P8 |
| — Lists by keyboard | WCAG 2.1.1 | Done 2026-12-27: ↑ ↓ PgUp PgDn scroll the Shortcuts window and the Settings page from their search fields (`ScrollKeys`), the shortcut list is a Tab stop (Home and End too), and a Settings row that takes the focus scrolls into view whole (`ScrollToFocus.rowPrefix`). The collapsed rail's chips are a Tab stop since P2 | — |
| — Shape row actions by keyboard | WCAG 2.1.1 | The row's buttons are no Tab stops (C01: the list is one); their actions are the list's keys and its context menu (Menu key, Shift+F10). Check with a screen reader that this is found | P8 |
| QML left to the JavaScript engine | `qtgui_qml_aot` | P2–P6's QML was measured only with Qt 6.12 locally, where the report does not compare; on CI's 6.11 it left 731 bindings to the engine against the first cut's 441 (the baseline, raised 2026-10-29 to what is), 757 with the roving Tab stops (2026-10-29): a QML type's members "can be shadowed" and Qt 6.8 has no `final` properties, so each `roving.` lookup in ActionButton and GlyphButton and RovingFocus's own arrays stay with the engine -- a C++ RovingFocus (FINAL properties) would compile them. The rest is typing work: `QVariantMap` / `var` data read by property (the inspector's buttons, the tools' and planes' models -- typed C++ value types or `required` properties), colour bindings 6.11 cannot populate, fonts read as `double` into `int` pixel sizes, untyped functions. Biggest: Inspector 107, VoxelEditorCard 83, Main 71, ShapesCard 33. The Puzzle workspace took it to 917 (baseline raised 2026-11-15, from CI's 6.11 report): PuzzleLeftCard 73, PuzzleRightCard 37, GroupPicker 16, the collapsed rails 13, DashedFrame's Canvas 9, ScrollToFocus 9, NumberEntry 8; the new files have not had the typing pass yet | P8 |
| Command enabled-state bumps | performance guide | Selection and count changes now bump `CommandController::revision` too (~80 bindings re-read, < 0.1 ms); coalesce to one per event loop if it shows | P8 |
| A press that may change nothing still warns | C08 | Only when the solutions are too big for the undo history to keep (a voxel edit asks nothing otherwise, since 2026-11-14): a stroke's first press asks before anyone knows the stroke will change a voxel, and a resize that is then blocked has asked too. A 3D click and every Puzzle change are tried on a copy first | P8 |
| Deletes keep their solutions for undo | PR 181 review | Voxel edits and changes to what a problem asks for keep theirs in the undo step (2026-11-14). A problem's delete, a shape's delete and a colour's remove still clear them for good behind the once-a-session warning: the history's kept records go by problem index, which a delete moves | P8 |
| The solver QML's AOT count | `qtgui_qml_aot` | The Solver's QML took CI's Qt 6.11 count from 917 to 1052 (baseline raised 2026-11-16 from #216's report), 1026 after the same day's Solutions card changes (the drawer removed; the transport's RovingFocus lookups, which stay with the engine as ActionButton's do): SolverRightCard 61, SolverLeftCard 17, PieceChipButton 19, Main 70 -> 80, StlExportDialog 22 -> 25, RadioCard 1 (LibraryChip 4 -> 2). Most are the known causes above (QColor, fonts, shadowable methods); the new files have not had the typing pass yet | P8 |
| Searching with turns | #231 | Since 2026-12-13 the player plays a stored disassembly that turns pieces (`btui::SolutionScene` draws each piece in the orientation the move gives it and turns it about the move's pivot; `design/2026-12-13-qtgui-rotations.md` R1). The Puzzle tab's Movement section (cube grid only) sets whether the selected problem's pieces may rotate, and its play and bevel, each an undoable edit; a tighter model asks before it drops the disassemblies that turn (R3). Where they may, the solver and Analyse search with turns, at the Search options' Rotation search (Fast, Balanced, Slow; R4), and the Moves tile counts the turns and shows the play measured (R5). An analysis without turns keeps a turning disassembly rather than calling the assembly *cannot be disassembled* (2026-12-10). The Movements explorer turns pieces too, searching as the solve does (R7). The Activity's "turns may be missing" says why in its tooltip, and Stop gives up the disassemblies in flight instead of waiting for them (2026-12-14). Manage ▸ Optimize turns measures a solution's play and bevel on a worker; Keep stores the measured paths and play (R6). Undo and redo ask before bringing back a model that drops turning disassemblies or starts the search over, and the Legacy style draws the problem's play and bevel (R8). Left: the Flat style's play and bevel (deferred by the user, 2026-12-14); per-piece renderer matrices, if a measurement asks for them | — |
| The movements explorer's leftovers | C21, #231 | Built 2026-12-10 (`design/2026-12-10-qtgui-movements-explorer.md`). Since 2026-12-13 it turns pieces where the problem's may rotate (rotations plan R7): its tables are built on a worker first ("Preparing the turns…"), a turn is a row with its axis and sense (an arrow icon and "x", tagged *turn*; "x ccw" in text), a stored path is followed through its turns, and a picked turn eases along its path. A group that can come out is one removal, not also turned at every pivot it reaches (user feedback 2026-12-14; `movementAnalysator_c::setSkipPartialRemovals`, as for slides). It searches turns as a solve would, with the Rotation search chosen, a state's search on a worker thread (since 2026-12-14): balanced's planner took 293 s on one state of AAA_most_rotations (fast: 4 ms), so Stop cuts the planner short and drops that state's search, and the document is busy while it searches. **Placements is removed for good** (product decision 2026-12-10): legacy's placement browser is not ported. **Step is removed** (2026-12-12): the assembler's `debug_step`, its stepped scene and caption, with the left card's Advanced section | After P8 |
| Small piece buttons | WCAG 2.5.8 (2.2) | The library chip's − and + are 16 x 20, the tile's 22 wide (18 in Minimal): fine for 2.1 AA, short of 2.2's 24 x 24. Wider ones change the fixed sizes of C16 | P8 |
| The matrix at the top colour counts | performance guide | A shut section builds nothing, but an open matrix at 63 colours is 3969 items, about 3 s to first draw (20 colours 155 ms). A view that reuses its cells would need a table model | After P8 |
| One draw per shape | performance guide | A selection rebuilds the Puzzle scene's one mesh; `maxSceneVertices` keeps that under about a third of a second by leaving copies out. Instancing each shape would remove both the cost and the limit | After P8 |
| See-through voxels sort by object side | C18 | `faceCentres` tells faces apart by `cell` and normal; in this scene `cell` is the object's place, so all faces of one direction in a copy sort as one. Only a shape's variable voxels are see-through here since optional copies are drawn solid (2026-11-14). Read in the code, not yet seen on screen | P8 |
| Screen reader pass for P2 / P3 | WCAG 4.1.2 | The lists' arrow-key selection (List / ListItem, RadioButton swatches), the menus and the confirmation's text read out -- check with a real screen reader | P8 |
| — Small items | | Duplicate names (both "Collapse sidebar"), fragmented texts in the tree, 9.5–10.5 px captions and badges, view-cube labels below contrast. (A drag cut short by Alt+Tab ends the 3D gesture: `VoxelViewport::mouseUngrabEvent`, tested in `test_viewport`) | P8 |
| — To verify on a real system | | The accessibility tree itself (UI Automation: Accessibility Insights or a `QAccessible` test — the QML tests see the attached properties only), custom controls' checked state while assistive tech is active, focus return after dialogs, tooltips dismissable / hoverable, dialog body text read out, Popup.Window menus in UIA, targets under 24 × 24 dp | P8 |

## Architecture

```
  src/lib, src/halfedge     the solver library: puzzles, voxels, meshes (unchanged)
          ^
  src/uicore                toolkit-free UI logic, unit-tested with Catch2:
          ^                 command table, camera, view cube, scene meshes,
          |                 layout model, settings store, undo session,
          |                 window placement, image pages, vector export ...
  src/qtgui                 Qt: controllers (C++) + the QML module BurrTools.Ui,
                            the 3D renderer on QRhi, the program's main();
                            reads the library's classes directly as well
```

Everything that decides *what* happens — which menu holds which command,
how the camera turns, which faces a voxel shows, how wide a card is — sits in
`src/uicore`, free of Qt and FLTK, so it is tested without a window and
could serve another front end. `src/qtgui` turns it into Qt objects and
pixels. The legacy GUI (`src/gui`) shares the library and three files with
it: `src/uicore/puzzlehistory`, the undo history, which gained a depth limit
both use, `src/uicore/palette`, the piece colours, which legacy's
`piececolor` wraps, and `src/uicore/stlnames`, the file names of Export
Solution to STL.

So the interface `src/qtgui` builds on has two parts: uicore, and the
library's own classes (`puzzle_c`, `voxel_c`, `problem_c`, `disassembly_c`,
the STL exporters, `Polyhedron`), which the controllers include to read and
show the puzzle and hand to uicore or to the library's operations. Only the
build enforces uicore's side (`libburr_uicore` links no toolkit); the rule
for the other is the same: a decision that needs no window — a limit, a
check, what an import records — goes into uicore, or into `src/lib` when it
is a property of a library object (an exporter's parameter range), where the
legacy GUI can use it too. uicore's API is in-tree only and will change a
lot through the later phases (the Puzzle and Solver workspaces, the voxel
editor); it is not a stable interface yet.

### Controllers and the QML module

`main()` creates one `App`, the QML singleton every QML file reaches as
`App`. It owns one controller per concern:

| Controller | Job |
| :--- | :--- |
| `SettingsController` | the program's own settings file `.burrtools-qt.rc`, seeded once from legacy's `.burrtools.rc` and never writing it |
| `DocumentController` | open, save, new, the window title, the undo / redo session |
| `CommandController` | the command table (`uicore/commands`) as menus and shortcuts, per platform |
| `LayoutController` | workspaces, card collapse, Focus 2D / 3D, the column widths |
| `ColoursModel` | the drawing colour and the puzzle's colours: add and edit through the colour chooser, remove (asks first when solutions would go), each one `AK_COLOR_PALETTE` undo step through `btui::drawcolours` |
| `ShapesModel`, `StatusController` | the shape list and its actions (new, duplicate, delete, rename, weight, reorder, each one undo step through `btui::shapelist`), and the status bar |
| `EditorController` | the voxel editor: tool and quick tool, Mirror and Span, plane and layer, the 2D grid's strokes (one undo step each, `DocumentSession::beginStroke`), grid size; the cursor readout |
| `ViewportController` (a `SceneController`) | the 3D view: camera, gestures, display options, the frame to draw (the slab from the editor's plane and layer, the ghosts, a Transform button's preview) |
| `PuzzleController` | the Puzzle workspace (C16, C17): the selected problem and piece, the lists as `RowsModel`s, every change to a problem through `btui::problemlist` as one undo step, the status sentence |
| `SolverController` | the Solver workspace (C19–C21): the problem and its search options, the one `solveThread_c` (polled ten times a second for the counters and the bar; legacy's `update()` runs once a second), the background analysis, the solutions as the list shows them (`btui::SolutionList`: a read during a solve takes only the new solutions and inserts their rows where they belong, five times a second, twice past 2,000 solutions, and not while another workspace shows), the player, the piece chips, Manage, the scene of the selected solution (`btui::SolutionScene`); the rules are `btui::solver`'s. Results change the puzzle through `DocumentController::editResults` (unsaved, no undo step); while it runs the document is busy |
| `MovementsController` | the Movements explorer (C21, `App.solver.movements`): the selected solution's moves as a tree (`btui::MovementTree`, legacy's movement analysis without its window): Analyze a state, Analyze all (each state's search on a worker, as many states a call as fit in 8 ms), Prune; loops point back to the state they reach; the solution's path in the accent. A picked row leads the 3D scene (eased over the move); the player playing leads it back and the tree follows its step |
| `RowsModel` | a list of rows handed over whole, keeping delegates through a change; what a controller works out from the puzzle |
| `InspectorController` | the inspector: its sections' open state, the voxel type's Transform buttons, whether each operation may run and why not, running it (one undo step) through `btui::shapeops`, the 3D preview of a Transform button |
| `StlExportController`, `PuzzleCadExportController`, `ImageExportController`, `ToolsController` | the export dialogs and the puzzle tools |
| `KeyboardCues`, `PopupWindowStyle` | Windows' access-key underlines; Windows 11 menu corners and borders |
| `UpdateController` | Help ▸ Check for updates and the launch check (GitHub Releases, as legacy) |

`Theme` (a singleton too) reads `resources/design-tokens.json` and gives QML
every colour, size and duration of the spec in the light or dark set.

The QML files in `qml/` are compiled into the program as the module
`BurrTools.Ui` (`qml/meson.build`). `Main.qml` is the window; the primitives
(`IconButton`, `BtButton`, `Segmented`, `Dropdown`, `BtToolTip`, …) re-skin
Qt Quick Controls' Basic style to the design tokens. `Gallery.qml` shows
each primitive in each state (`burrtools --gallery`). Items carry the
spec's element ids as `objectName`s, which is how the tests find them.

qmlcachegen compiles the QML to C++ ahead of time where it knows the types.
It sees the module's own C++ types through an import tree the build lays
out (`scripts/qml_import_tree.py`), so: give new C++ properties `FINAL` and
declare reals `double` (not `qreal`), type QML properties and function
parameters, and use `pragma ComponentBehavior: Bound` where delegates refer
to the file's ids. `just qml-aot` counts what is left to the JavaScript
engine; `qtgui_qml_aot` fails when the count grows. A C++ enum whose
values do not count up from 0 reads as undefined in compiled QML (the
generated type information lists its names only): hand QML the numbers
another way (`InspectorController::tasks`).

### Reading the QML

Two aids tie what is on screen to the code that draws it.

**Wireframes.** Every panel (`Main`, `WorkspaceRail`, `CollapsedRail`, the
cards, `StatusBar`, `AppMenuBar`, `DisplayMenu`) and every dialog
(`*Dialog.qml` but the shared frame `BtDialog`) opens with a drawing of
itself, under its description comment:

```qml
// C10 status bar: status text (or a flash message) and the cursor readout.
//
// Wireframe (each number marks its code below):
//
//   ┌──────────────────────────────────────────────────┐
//   │ ① Shape S1 has 512 voxels (296 fixed, ...) ② x y z │
//   └──────────────────────────────────────────────────┘
Rectangle {
    ...
    Text { // ①
        objectName: "status.text"
```

Each circled number in the drawing (① to ⑳) marks, once, the line that opens
the code for that part, as a trailing `// ①`. Search the file for the number
to jump from the drawing to the code. The drawing shows the layout and the
parts, not exact sizes; plain characters (`[x]`, `(•)`, `[ ]`, `▸`) suit it
better than emoji.

A **new panel or dialog file** gets such a header from the start: add the
file to the list in `everyPanelAndDialogHasAWireframeNumberedToItsCode`
(`test/qtgui/test_qtgui.cpp`) if it is a panel; a `*Dialog.qml` is found by
its name. When a change adds, moves or removes a part, update the drawing
and its numbers with it. The test fails when a listed file has no header,
or when a number in the drawing does not mark exactly one place in the code
(or a marker in the code is not in the drawing). Primitives (`BtButton`,
`Segmented`, ...) need none; the gallery (`--gallery`) shows them.

**Outlines at run time.** `BURRTOOLS_QML_OUTLINES=1 burrtools` outlines
every item the QML gave an `objectName`. The item under the mouse pointer is
highlighted and labelled with that name and the file and line that declare
it (`ShapesCard.qml:103`), and its chain of named parents is printed on
stderr as the pointer moves onto it:

```
> entities.shapes.row.2.label  ShapesCard.qml:103
  entities.shapes.row.2  ShapesCard.qml:63
  entities.shapes.list  ShapesCard.qml:47
  entities.shapes  Main.qml:284
  workspace.left  Main.qml:277
```

The overlay takes no input, so the window works as usual underneath
(`qmloutlines.cpp`). `burrtools --help` lists this and every other
environment variable.

### The command table

`uicore/commands.cpp` holds every command once: its key, label, menu,
shortcuts and the legacy callback it replaces. The menus, the shortcuts,
the Help ▸ Keyboard shortcuts window and the Settings search all come from
it, and a test checks it against legacy's menu tables, so no legacy command
gets lost. Platforms differ where their conventions do — macOS gets Close
(⌘W), Status under File (⌘I) and "BurrTools Help" (⌘?), and its system menu
bar; Windows says Exit and Linux Quit.

### Platform integration

- A native window: the system's title bar ("File name - BurrTools" on
  Windows, the document name on macOS), placement remembered and kept on a
  screen. A dark theme darkens it on a light desktop too: Windows and macOS
  through Qt's colour scheme; Linux X11 through `_GTK_THEME_VARIANT`, KDE
  through its colour scheme (`windowframe`). A light theme leaves a dark
  desktop's frame dark. GNOME on Wayland is out of reach: Qt's Adwaita
  decoration follows the desktop's scheme alone.
- macOS uses its system menu bar and native menus. Elsewhere the menu bar
  is drawn in the theme, its popups are windows of their own (rounded and
  bordered by the system on Windows 11), and View ▸ Show menu bar can move
  the menus into a button on the workspace rail.
- Dialogs for files, colours and messages are the system's.

### The 3D view

`VoxelViewport` (a `QQuickRhiItem`) draws a `SceneFrame` — everything one
frame shows, gathered by a `SceneController` — with `SceneRenderer`, which
only knows a `QRhi` and a render target. The same renderer draws the image
export and the render tests through `OffscreenRenderer`.

- **Graphics API.** Qt's QRhi: Direct3D 11 on Windows, Metal on macOS,
  Vulkan or OpenGL elsewhere. The shaders (`shaders/`) are compiled for all
  of them at build time by `qsb` and embedded -- for Direct3D as DXBC when
  the build finds the Windows SDK's `fxc` (`-Ddxbc`), else as HLSL source.
- **Gamma-correct.** The scene is drawn into a linear-light RGBA16F target,
  multisampled and resolved there, so edges and translucent voxels blend
  evenly; a last pass encodes it to sRGB. Faces are still shaded in sRGB, so
  their colours are exactly the mock's and legacy's.
- **Anti-aliasing** (Settings ▸ 3D view ▸ Anti-aliasing): 4× by default, as
  far as the GPU goes; 8× smooths little more for about twice the graphics
  memory (several hundred MB for a large view on a high-DPI screen). The
  targets grow in 64 px steps and are kept while the view fits, so resizing
  the window does not make them anew for every pixel.
- **One mesh per change.** An edit reaches the view through several signals
  (the document's, the shapes list's count and selection); the shape is
  looked up at once, its mesh built once after the burst. The shapes list
  keeps its rows through edits (insert, remove, update in place) and counts
  each shape's voxels once per change.
- **Voxel styles** (Settings ▸ 3D view ▸ Voxel style).
  *Classic*, the default since 2026-12-26, is legacy's look: bevelled voxels in
  a light and dark checker, variable voxels opaque with a black marker. *Flat*
  is the redesign's: plain faces, each voxel face
  outlined in the fragment shader (no extra geometry, no depth fighting),
  variable voxels see-through with dashed outlines and every translucent
  layer blended back to front, so inner variable voxels show through the
  outer ones. In Flat the 3D view's Display menu has *Real edges only*
  (`edgesOnly`, off by default): no line between two faces of one kind that
  continue each other, as 0.8's "edges" style announced
  (`btui::VoxelStyle::Edges`). *STL* is the shape as
  Export ▸ STL makes it -- the library's chamfer meshers
  (`voxel_c::getSTLMesh`), no outlines, the shape's colour -- and leaves the
  variable voxels out, as an exported piece does. One rule decides how each
  style is drawn (back faces, translucent layers) for the view, the export
  previews and the exported pictures alike (`SceneController::applyStyle`).
- **Meshes** come from `uicore/scenemesh` — the library's own voxel geometry
  for every grid type (cubes, prisms, spheres, both tetrahedral grids).
- **Pipeline cache.** Compiled pipelines are kept between runs in the
  user's cache folder (`QStandardPaths::CacheLocation`: `window.pipelines`;
  the image export's `offscreen.pipelines`), or beside a scratch settings
  file (`BURRTOOLS_QT_SETTINGS`), so a second start skips compiling
  them. A missing, broken or foreign cache is ignored without a word.
- **View cube** (`ViewCubeItem`, `uicore/viewcube`): faces, edges and
  corners to snap to, 90° steps, roll, Home, in the main view's projection.

### Settings

The program never writes legacy's settings. On its first start it copies
what legacy has (tooltips, rotation method, render style, …) into
`.burrtools-qt.rc`; from then on that file is its own. The undo depth is
copied only when the user had chosen one: legacy writes its default, 25, as 0,
and the default here is 50. Lighting and the fading of removed pieces are
always on and have no setting (2026-12-26); neither has legacy's OpenGL
display lists, which mean nothing here. `BURRTOOLS_QT_SETTINGS`
names another file — the tests and scripted runs use a scratch one, and the
pipeline caches follow it, so they never touch the user's.

Changes apply at once and reach the file half a second after the last of a
burst, or when the program quits. The file is written beside itself and
renamed over the old one, so a crash part way leaves the old settings.

## Testing

| Suite | What | How it runs |
| :--- | :--- | :--- |
| Catch2 `[ui]` (`test/test_ui_*.cpp`, ~200 cases) | `src/uicore`: command table vs legacy menus, camera, view cube, meshes and picking for every grid type, layout model, settings store, undo session, vector export, … | `just test`, no window |
| Qt Test `test_qtgui` (23 classes, ~255 functions) | the controllers, theme, settings, icons; every voxel type edited end to end and saved (`TestVoxelTypes`, `TestSaving`); real renders through an offscreen QRhi (shading, outlines, linear blending, layered translucency, tiling, the 3D view item resized, the pipeline caches) | headless; renders need a graphics backend (below) |
| Qt Quick Test `test_qtgui_qml` (`test/qtgui/qml/tst_*.qml`, ~160 functions) | the shell, menus, settings, dialogs, the Shapes list, the Voxel editor, the inspector, the 3D view's toolbar and hint, layout at 960 dp, tooltips, accessibility and contrast, the component gallery | headless (`offscreen`), Qt Quick's software renderer |
| Gallery snapshots | each gallery row and the glyph / icon sheets against reference images, light and dark, at device-pixel ratios 1, 1.5 and 2 | `test/qtgui/snapshots/<os>/`; tolerant diff |
| Density tokens (`qtgui_density_tokens`) | every density token of `design-tokens.json` read by a component (through `Theme`, or the layout's metrics, which must match), or listed with the phase that builds it; Standard and Minimal with the same tokens | `scripts/check_density_tokens.py`, no build needed |
| Performance | work counts per edit, the scene targets' graphics memory, allocations per frame (none per triangle), QML bindings left to the JS engine (`qtgui_qml_aot`, against a baseline); benchmarks and profiles as reports | Qt suites and `just qml-aot`; `just bench-ui`, `startup-time`, `profile-qml`, `heap-qt`; see `design/2026-10-08-qtgui-performance-guide.md` |

Render tests use Direct3D's WARP rasteriser on Windows and Mesa's lavapipe
(software Vulkan) on Linux CI, so they need no GPU. Where no backend can be
made they skip, unless `BURRTOOLS_REQUIRE_GPU_TESTS` is set, as in CI.
Reference images exist for Windows and macOS (CI fails on a missing one
there); on Linux the snapshot checks skip and CI uploads the grabs, to be
committed as its references (`just update-snapshots` writes them locally).
The macOS ones match a local Apple Silicon Mac and the CI runner alike, so
`just update-snapshots` on a Mac writes them. After an intended visual
change, `just update-snapshots button` rewrites that row's references --
both themes, all three ratios -- and only where they no longer match, so the
commit holds just the images that changed.

Every voxel type is edited end to end in `TestVoxelTypes` (the 2D grid in
each plane the type has, by pointer and keyboard; the 3D view's slab, face
and Erase clicks), on top of uicore's per-type rules. **Saving** is
tested the same way (`TestSaving`): edits through the controllers -- the
2D grid in every plane (Fixed, Variable, a stroke, Paint, Erase, Mirror,
an area), the 3D view (the slab, a face, quick tools, Edit mode, another
layer), the inspector, grid size, several shapes renamed, weighted,
duplicated, reordered and deleted, a problem's result and pieces --
are saved, the file opened in a new App, and the whole puzzle compared
line by line with what was there before the save; undone edits are not
saved and a save leaves the document clean. A new kind of edit gets a
case there. Time budgets
(AC-C08-08's 16 ms and the like) use `VERIFY_BUDGET`: checked in every
build but the coverage and sanitizer builds, whose counters and checks
slow the hot loops several-fold, where they are only reported. The update check takes its GitHub reply
through `UpdateController::setFetch`, so its outcomes are tested without
the network.

## Deviations from the spec, by decision

- **Settings** live in File ▸ Settings (macOS: the application menu's
  Settings / Preferences item, with ⌘,), not
  behind a gear in the top bar; the keyboard-shortcuts page moved to
  Help ▸ Keyboard shortcuts. There is no top bar: the window has the
  system's title bar and a menu bar, which can be hidden (View ▸ Show menu bar).
- **Settings left out** (2026-12-26, product decision): Lighting and Fade out
  removed pieces are always on, and Use OpenGL display lists is gone (C12 lists
  all three). **Undo history depth** is 50 by default (C12: 25), and Voxel
  style, which C12 does not have, is Classic.
- **Theme** defaults to Light, as legacy looks (spec: System).
- **Element ids**: the collapsed side cards' expand buttons are the
  shell's, `workspace.left.rail.expand` / `workspace.right.rail.expand`, one
  per side for all three workspaces (C01: `entities.shapes.rail.expand`).
  Every card's header is `<card>.header` (`entities.shapes.header`).
- **3D view hint** (C06): each pair reads key + gesture, then its effect, set
  apart by its weight -- "Shift +click fixed voxel", "Drag orbit", "Shift
  +drag or middle-drag pan" -- without the tool numbers (spec: "Shift click 1
  fixed"; user feedback 2026-10-28). All of it muted and at the small size,
  and it fades out while drawn content reaches its corner -- zoomed in,
  panned over it, a scene that fills the view -- and back when it leaves
  (`ViewportController::hintCovered`; user feedback 2026-11-28).
- **Wireframe pieces** in the Solver (C21, AC-C21-02) look like the
  Entities view's variable-voxel outlines, the flat style's, in every voxel
  style: each voxel face's dashed sides and no faces, in the piece's
  colour (its chip's, so several wireframes tell apart), not the hull's
  edges (back ones fainter) over a ≈ 6 % tint (user feedback 2026-12-02:
  one border style for "not solid" in both workspaces).
- **Minimal Solver help** (density.md §2, AC-DEN-03): the help Minimal
  hides is a tooltip on hover and keyboard focus — a radio card's, an
  option row's (over all of the row, the words that flip the switch too),
  a stepper's. A greyed-out control gets no hover, so a **disabled radio
  card keeps its reason on the card** ("no disassembler": a state, not
  help); Movements says what it does, or why it is greyed out, in its
  tooltip. The list's key hint shows over the list's foot, not over its
  sort headers; the Manage menu, wider than the card, opens leftwards from
  the button's right edge.
- **Variable voxels** (Flat) are 60 % opaque and the inner ones show
  through (spec: 50 %, outer surface only). The **Classic** and **STL**
  voxel styles are additions.
- **Workspace rail**: the selected workspace's fill runs to the rail's right
  edge, square there, with the indicator bar on that edge -- a tab joined to
  the workspace (spec AC-C15-02: the bar at the left). In Minimal a rail
  button is as tall as its turned caption; the menu button (menu bar
  hidden) shows its icon alone, "All menus" in its tooltip.
- **Density** (density.md §1 over the component sections, as §1 says):
  buttons 28 (PR-04: 30); the status bar's 11.5 dp text is drawn at 12, a
  font's pixel size being whole.
- **Menus by keyboard**: an Alt tap underlines the access keys and arms the
  menus (Windows' convention); with the menu bar hidden it opens the rail's
  menu button instead. Alt held through a click or another key arms
  nothing, so the planned Alt+click quick tool keeps working.
- **Collapsed Shapes card**: its rail's selected chip has the card's row
  highlight, not C01's 2 dp panel and 4 dp accent ring.
- **Shapes list** (P2, product decisions 2026-10-27): **F2 stays Save**
  (legacy's key); rename is Enter in the focused list, a double-click, the
  pencil or the context menu (AC-C01-03 names F2). **Delete asks first**
  when a problem using the shape has solutions or a search in progress,
  which undo cannot restore. Legacy never asks (OQ-14), and the spec asks
  only if legacy does. **Weight** stops at 0. Chip text is black or white by
  contrast (`prefersWhiteText`), not white with a shadow (PR-08).
  **Dragging a row** moves the other rows aside (150 ms, `motion.reorderMs`)
  to open the gap it drops into, in place of AC-C01-07's 2 dp drop line
  (product decision, 2026-10-27). A row's buttons are built with the row
  and shown on hover or selection; they take a press only from the event
  after they showed, so a tap or pen press on a row selects it rather than
  hitting a button it never saw (PR 181 review).
- **Voxel edits and solutions** (PR 181 review): a voxel edit -- a stroke,
  a 3D click, the grid size, an inspector task -- drops the solutions and
  search state of the problems using that shape, as legacy's
  `changeShape()` does, without asking. Unlike legacy, the undo step keeps
  them: undo brings them back, redo drops them again. An undo also leaves
  alone every problem the step did not change (it used to drop all
  problems' solutions, in both GUIs). What the steps keep is held to a
  memory budget, 512 MiB for every open history together
  (`puzzleHistory_c::setSolutionBudget`, counted by the library's
  `memoryBytes()` estimates: solutions, disassemblies, a paused search).
  An edit whose solutions do not fit asks first, every time
  (`DocumentController::mayDropSolutions`), since they are then lost for
  good; the steps keep nothing until steps that hold some go (pushed out
  by the undo depth, a redo tail dropped, another file opened).
- **Drawing colour** (P3): **Remove colour asks first** when a problem
  whose shapes use the colour has solutions or a search in progress
  (legacy clears all of those problems' solutions without asking; the same
  rule as the shape Delete). After a remove the drawing colour is Default,
  as C09 says (legacy kept the next colour). **Add** is refused at the
  library's 63 colours, where legacy's Add reached an assert. **Add is
  quick**: a preset colour at once, as the mock does (C09 asked for the
  chooser); Edit colour… opens `ColourDialog`. The
  palette has a row of its own under the current colour, as wide as the
  card (C09 put it beside the name, where it had room for one swatch); in
  a card with room for it (Focus 2D) it sits on the colour's line, between
  the name and the buttons.
- **Voxel editor** (P4): **XZ and YZ for every voxel type but the
  triangular prism** (product decisions 2026-10-27 and -28): spheres,
  rhombic and tetra-octa grids look the same along X, Y and Z -- a test
  maps every cell's corners onto each other under the six axis orders --
  so their XZ and YZ layers are drawn as XY ones. Prisms are edited one XY
  layer at a time, as legacy does; their XZ / YZ buttons are disabled with
  a tooltip saying why (C08 offers all three planes for every type). The
  tool strip and the plane row are **one Tab stop each** (the selected
  button, ← → move), as C07 asks of the strip. The layer chips are no Tab
  stops: PgUp / PgDn step the layer anywhere in Entities. The grid has no
  elevation shadow. Rulers number square cells only; the other voxel
  types' cells are not in rows and columns of one cell each.
- **Ghosts behind voxels** show at 35 % of their strength, drawn last
  with the depth test reversed, so a cell inside the shape still shows
  where it is (C06 does not say).
- **Rendering** is gamma-correct; the layer slab's tint is scaled so it
  still reads like the mock's sRGB mix. **Dim other layers** draws the
  whole shape back to front while it is on, so the dimmed voxels show
  what is behind them, the active layer among them.
- **3D editing in empty space** (P5, product decision 2026-10-27): the
  active layer's slab acts as a 2D grid in the 3D view, and an empty shape
  with the slab hidden takes its first voxel at the origin; C06 targets
  voxel faces only, which leaves an empty shape unreachable from 3D.
- **The Edit button's override** (P5, product decision 2026-10-27): a
  quick tool held over the view lights the button as Edit mode does (the
  glyph and badge the quick tool's), not with C06's dashed outline.
- **The Edit button's number badge and icon weight** (product decision
  2026-11-04): no 1–4 badge (C06, AC-C06-09); it overlapped the icon in
  Minimal, and the drawing already names the tool, the tooltip its number.
  Erase and Paint are their cursor drawings redrawn on the UI icons' grid
  (24 units, 1.8 strokes) in the button's tint, the drop in the drawing
  colour: the cursor's drawing cropped to fill the button drew its lines
  twice as heavy as the toolbar's other icons.
- **One kind of dialog, and the system's on Windows and macOS for unsaved
  changes and drops** (product decisions 2026-11-04, 2026-12-27 and
  2026-12-28): messages, questions and choosers are a `BtDialog`. `NoticeDialog` says something (OK) or asks
  with up to three answers, the first the default; `ConfirmDialog` asks
  before a loss, Cancel the default; `ColourDialog` edits a colour (Qt's own,
  which Windows gets, drew its buttons in the panel's colour). Enter presses
  the focused button, else the default; Esc cancels; a dialog opened from a
  menu keeps the keys when the menu has faded. On Windows a Task Dialog
  (`NativeDialogs`, comctl32 v6 via the app's manifest) and on macOS an alert
  (Qt's cocoa plugin shows it; no sheet, Qt 6.11 has none from macOS 26 on) ask
  about unsaved changes and a dropped file, and say why a dropped file is
  refused; a
  `NoticeDialog` holds the question and takes the answer, and is shown itself
  on Linux or when the system's cannot be. The file and folder pickers are
  the system's everywhere.
- **A puzzle dropped anywhere on the window opens** (2026-12-27, the spec's
  C00): at once over an untouched new document, else after a question (here,
  saving first if need be, in a new window, or not). The new window is a
  second BurrTools process. What the root element says is not a puzzle is
  refused with the reason before anything is asked.
- **View choices kept across restarts** (2026-12-27, the spec's Rev 6.1): the
  Puzzle's table or chips, All pieces, Groups, Colour rules and Movement, the
  Solver's list or slider, Show through solid pieces. The solutions' order is
  not: each start is by level, highest first.
- **While a search runs the best solution is the selected one**
  (`btui::bestRow`), as legacy's view did with the last one selected; not
  while the player plays or has moved, Movements is open, or another row was
  chosen.
- **The view's keys** (P5): Alt+1 … 6 for the cube's faces, Ctrl+arrows
  for its turns (Option on macOS); the spec asks for them without naming keys.
- **Inspector** (P6, product decisions 2026-10-28): **Fit & scale follows
  Apply to all shapes** (Grid size): Prune, Center, To origin, Minimize,
  ×2 and ×3 act on every shape while it is on, as legacy's Size tab does
  (C03: the selected shape only); "All shapes" shows beside the section's
  first heading then. Transform and Repair stay per shape. **Center and
  Minimize are legacy's**: Center on bricks grows the grid by a cell
  where the free space is odd, so the piece sits exactly in the middle
  (C03: floor the offset); Minimize divides by every prime that divides
  the whole shape, as often as it does, on bricks only (legacy has no
  scale-down for the other types; C03: the largest k ≤ 8). **A nudge out
  of the grid is blocked** with its reason (C04, OQ-7; legacy loses the
  voxels). **×2 and ×3 stop at 60 grid steps** along any axis ("Blocked:
  grid would exceed 60"; product decision 2026-11-04): the steppers' own
  1000-step limit (OQ-6; the mock: 64) is a few presses away and leaves a
  grid too big to edit or draw. Scale is hidden for spheres (C14);
  rhombic and tetra-octa shapes scale too (the library can). **The surface sets** are the spec's (AC-C05-04:
  the walls of an enclosed cavity are inner; legacy counts them as outer).
  **A Transform button previews its result** in the 3D view while hovered
  or focused -- the result as a ghost in the shape's colour, legacy's arc,
  double arrow or arrow in the colour of the axis, danger when blocked --
  as legacy's tool tabs do (the spec has no preview). **A greyed button
  still takes a press** and the status bar says why; its hint (Standard)
  or tooltip (Minimal) says so beforehand, which a disabled button could
  not show. An open section's buttons are one Tab stop (see the feedback
  of 2026-10-29). The nudge pad's row labels are 72 dp (the mock's 62 cut "Down layer"). No
  nudge auto-repeat (C04: optional).
- **Feedback of 2026-10-28** (user decisions): the **Segmented** option on
  is accent-tinted with an accent edge and text (PR-05: panel fill and a
  shadow, which hardly showed on the light track). The **Shapes list**
  takes what the inspector's open sections leave, at least four rows (the
  mock: 60 to 250 dp). The Voxel editor's **tools and Mirror / Span** have
  fixed widths and flow, the placement group beside the tools in a wide
  card; Mirror and Span sit under a **Voxel placement** heading with a hint
  each, and beside them in a wide card the tools take an "Editing tool" heading so
  the two button rows line up; the **planes** sit below the grid under an
  "Editing plane" heading. In a card wide enough for both (Focus 2D) each
  pair -- the tools and the placement group, the planes and the grid size
  -- shares a row, the second block at the right edge, and the Drawing
  colour's palette moves onto the colour's own line, between its name and
  the buttons. Focus 2D gives the
  editor 80 % of what the 3D view's 360 dp leave and the 3D view the rest
  (C11: the editor took all of it; `kFocus2dEditorShare`). The inspector's sections **slide** open and
  shut when toggled (Theme.durCollapse; PR-09 shows and hides them). **Area mode** (legacy's rubber
  band, not in the spec): a toggle after the tools -- a drag spans an area
  of the type's own cells, placed on release as one undo step, Esc drops
  it; remembered, seeded from legacy's `rubberband`, off by default.
- **Edit-tool glyphs**: our copies declare the size of their drawing (the
  design files declare 48 × 48 round a 28 × 24 drawing, which Qt stretches).

## What changed in this first cut

- New: `src/uicore` (toolkit-free UI logic), `src/qtgui` (controllers, QML
  module, renderer, resources), `test/qtgui` and `test/test_ui_*.cpp`.
- Build: the `qt_gui` meson option (auto; needs Qt ≥ 6.8), `just build-qt`,
  `run-qt`, `run-gallery`, `test-qt`, `update-snapshots`, `deploy-qt`.
- CI: Qt jobs on Linux, Windows and macOS that build and test (renders
  included). Releases ship `burrtools` as one file: on Windows with a static
  Qt linked in (`-Dqt_static=true`, `scripts/build-qt-static.sh`,
  `scripts/qt_static_link.py`), on macOS as an app and on Linux as an AppImage with the shared Qt inside
  (`scripts/package-qt.sh`), stripped, with only the Qt parts it loads; the
  `package-*` jobs.
- Shared: the undo history moved from `src/gui` to
  `src/uicore/puzzlehistory` and gained an undo-depth limit, with tests.
  Lowering the limit now drops the oldest steps at once, in legacy too.
- `burrtools` builds into the build folder itself (`build/burrtools`),
  beside `burrtools-legacy` and `burrTxt`.
- Every environment variable is in one table, `src/tools/envvars.h`;
  `burrtools --help`, `burrTxt --help` and `burrTxt2 --help` print the
  ones each reads, and `test_envvars.cpp` fails on one the code reads but
  the table does not list.
- Reading the QML: wireframe headers in every panel and dialog, checked by
  a test, and the `BURRTOOLS_QML_OUTLINES` overlay (above).
- Start-up: the window first, its content after the first frame, dialogs
  loaded when first opened, the Direct3D device made early on a thread;
  first paint ~0.3 s and app ready ~0.5 s warm on Windows (the performance
  guide has the measurements and what was tried).
- Saving a puzzle writes to a copy first and then copies it over the file,
  so a save that fails leaves the old file intact (it used to truncate it).
  Since 2026-12-25 this is the library's `puzzle_c::save(path)`, which
  legacy and burrTxt use too.
- Help ▸ Check for updates, and the same check at launch (at most daily;
  Settings ▸ General ▸ Check for updates at launch), as legacy has since
  #137: the shared rules in `src/tools/updatecheck`, the platform's HTTPS
  (`src/tools/httpget`), `UpdateController` and `UpdateDialog.qml` here.
  Scripted runs (a screenshot, a command, the gallery, a scratch settings
  file) never check.
- Focus follows use: a clicked button is where Tab goes on from (no ring
  until the keyboard moves), and collapsing or expanding a sidebar keeps the
  keyboard on the button that undoes it.

## Next phases

The spec's phase plan (`migration/00-phase-plan.md`), in the order its
dependencies allow, less what the first cut already built. Each phase is
one pull request, stacked on the one before until that merges. The right
column is what the review of #140 asks of the phase.

| Phase | Content | From the #140 review |
| :--- | :--- | :--- |
| **P2** Shapes sidebar (C01) — done | New, duplicate, delete, rename inline, weight, reorder (drag, menu, `Alt+↑/↓`), the row context menu, the rail's `+`, the Chip primitive. Each action is one undo step. The status bar flashes when shapes are renumbered | The rules go in a new `uicore/shapelist`, legacy's `cb_NewShape` and the rest stay as they are, and the drift table gets a row for them. The list's keys come from the command table, with a scope |
| **P3** Drawing colour (C09) — done | The footer, palette and menu, adding, editing and removing colours, and the `drawColour` state that P4 and P5 use | Palette edits are `AK_COLOR_PALETTE` steps. `DocumentController::editStructure` takes the kind instead of assuming `AK_ENTITIES_STRUCTURAL` |
| **P4** Voxel editor (C07, C08, C02) — done | The 2D grid, tools, mirror and span, plane and layer, grid size, and the deferred work below | Every mutation path goes through `DocumentSession::edit`. First, a stroke API on the session, so that a paint drag is one coalesced step and no caller touches `puzzleHistory_c` directly. Rules (`expand()`, plane mapping, cell size, blocked shrink) go in uicore with tests |
| **P5** 3D editing (rest of C06) — done | Edit mode and `E`, quick tools, ghosts under the 3D pointer (the hover preview's second source), picking in use, the keyboard 3D view | The same edit and stroke paths as P4 |
| **P6** Inspector (C03–C05) — done | Transform per grid type, fit and scale, repair and surface | A blocked operation's reason is decided in uicore (`btui::shapeops`), so that legacy can share it |
| **P10** Puzzle (C16–C18) — done | The left and right cards, their rails, the scene | The rules in `uicore/problemlist` and `puzzlescene`; legacy's `cb_NewProblem` and the rest stay as they are, with a row in the drift table |
| **P11** Solver (C19–C21) — done | The left and right cards and the scene; the Movements explorer (2026-12-10, in place of the explorer drawer); long lists | Solver results go through `editWithoutUndo` (`DocumentController::editResults`) |
| **P12a** — done, **P8** | Minimal's auto-hiding toolbar; then polish and cut-over, with the deferred work below | Legacy is removed only at cut-over. Until then the rules in `gui-migration.md` apply |

### Deferred work by phase

What each phase takes on besides its own components: the rows of
*Deferred to the next phase* (above, where each row says why it waits),
by the phase named there. A phase is done when these are, too; a row that
moves to a later phase says why in that table.

- **P4 Voxel editor** — done: the composed edit cursors; the Stepper and
  GlyphButton primitives; the status bar's cursor readout; the layer slab
  and Dim other layers on screen (which found Dim other layers drawn into
  an opaque pass, so the window never showed it in the Classic style);
  quick tool 2 (Alt+click) in the 2D grid; settings and modes as typed
  tables (`uicore/vocabulary`); edits that change no geometry no longer
  rebuilding the 3D mesh (`puzzleEdited` says what changed).
- **P5 3D editing** — done: Edit mode and its `E` key; picking in use;
  quick tool 2 in 3D; the 3D view and view cube by keyboard (a focusable
  canvas, arrows, the cube's turns, rolls and faces); the single-key
  shortcuts as a setting (product decision 2026-10-27: window-wide, with
  Settings ▸ General ▸ Single-key shortcuts to turn them off).
- **P6 Inspector** — done: the ActionButton and AccordionSection
  primitives (in the gallery, with reference images).
- **P10 Puzzle** — done: the Puzzle keys of P12b (`+ − Del` on the pieces, the
  problem list's as the Shapes list's, with a scope each and a group in Help);
  the status sentence; the `puzzleTile` density token; OQ-20 to OQ-24; AC-C08-07's
  recolour, which needs no control (*Spec review* below); PR 181's review read
  against this workspace (2026-11-14: the problem row's hidden buttons, the
  colour matrix's keys and hover, a held stepper across an undo). Still before
  its pull request: the macOS gallery references.
- **P11 Solver** — done (first cut): shape, colour and problem edits refused
  while a solve or an analysis runs (legacy `threadStopped()`), strokes, undo,
  redo, replacing the document and saving included (`DocumentController::busy`);
  the solver's progress announced; the `solverListRow`, `player` and
  `pieceDisplay` density tokens read; after it, lists of tens of thousands
  of solutions, large files opened on a thread and read in stages, Analyse
  by assembly number (*P11 decisions*). The macOS gallery references and
  the Qt 6.11 AOT baseline came from CI on #216 (2026-11-16).
- **P12a Density** — done: Minimal's auto-hiding 3D toolbar (density.md
  section 3): hidden faded and 10 dp up with a 40 x 4 handle; shown for the
  pointer within 72 dp of the view's top (a strip over the canvas, whose
  own hover events would hide it from the card), keyboard focus, its open
  Display menu, and O P E F (1.4 s, `CommandController::toolbarModeUsed`);
  hidden 700 ms after the pointer leaves the strip, 500 ms when it leaves
  the view; Esc or a press in the view lets go of its focus.
- **P8 Polish** (the cut-over is done, 2026-12-26): the OS pointer in the edit cursors (done
  2026-10-29: the system's arrow and pointer size, `systempointer`); Dim
  other layers in the STL style (done 2026-10-29 for every voxel type);
  STL export writing in place; image export
  memory; the
  hardening from the final review (device loss, resize); Linux
  start-up measured; the accessibility rows -- reduced motion (done
  2026-10-28: the system's QAccessibilityHints::motionPreference from Qt
  6.12, before it macOS's and Windows' own switch (`systemmotion`), sets every
  Theme duration, the toolbar's fade and the 3D view's snaps to none), text
  size and high contrast, small screens (done 2026-12-26), button text, contrast and lists
  by keyboard (done 2026-12-27), progress and errors announced, small items
  -- and the screen reader and real-system checks (the shape row's
  actions, the P2 / P3 lists and menus, the accessibility tree); the
  double-click rename test (done 2026-11-14: `Snapshots.doubleClick`);
  command enabled-state bumps.

- **After the spec is done:** improvements beyond it, once P8 is through:
  *Ideas for after the redesign*, below.

Every phase's pull request follows what #140 settled:

- a short series of area commits, each of which builds and passes the tests;
- a change that reaches legacy in a commit of its own, listed in the
  description;
- no merges from master inside the series.

### Ideas for after the redesign

Product ideas beyond the spec, for once P8 is through and the FLTK program
is gone: none is planned for a phase. Each says what it is and the work it
would take; open questions are the product's to settle before it starts.

1. **Scrub the layers by dragging** (C08 layer strip; product request
   2026-11-07). A click and drag along the layer strip in the Entities
   right sidebar moves through the layers as the pointer passes them, as a
   slider would; today each chip is a click of its own. The work: a
   DragHandler on the strip that maps the pointer to a layer and calls
   `EditorController::setLayer`, so a drag never paints; the keys stay as
   they are; a test that a drag from the first chip to the last visits each
   layer once.

2. **A New menu for shapes: standard pieces and results** (C01 Shapes
   sidebar). The Shapes card's + New gets a drop-down beside it, a searchable
   grid of ready-made shapes in tabs: the common families (six-piece burr
   pieces, 12- and 18-piece burrs, framed burrs, board burrs, ...) and one
   tab of standard result shapes. A shape picked there is added as a copy,
   as + New adds an empty one, in one undo step.
   - Picking a result shape while the Shapes list is empty also adds the
     pieces that result takes (six for a six-piece burr), so the puzzle is
     ready to set up.
   - The work: a library of shapes shipped as resources, each with its voxel
     type, family, name and search words (a few `.xmpuzzle` files read at
     start-up, or one index file); its rules in uicore (which shapes fit the
     document's voxel type, what a result brings with it) with Catch2 tests;
     a popup primitive with tabs, a search field and a grid of thumbnails
     drawn as the Shapes list's are; the add through `editStructure`.
   - Open: which pieces a result brings (blank sticks to carve, or a known
     solvable set); how the families are named and numbered; whether the
     library also covers the other voxel types or the cubes only at first.

3. **A New menu for problems: a problem from the pieces** (C16 Problems).
   The Problems list's + New gets a drop-down too. Its first entry sets up a
   problem from the shapes there are: it decides which shape is the result
   and puts one copy of each other shape in as a piece.
   - The rule, in `uicore/problemlist` with tests: the result is the shape
     the others fill. Their voxels together lie between its fixed voxels and
     its fixed plus variable ones; failing that, the largest shape. With more
     than one candidate it takes the largest and says which it took; Undo
     takes it all back. When the pieces cannot fill it, the problem is made
     all the same and the status says by how many voxels they differ.
   - Later entries could be a copy of the selected problem with its rules
     (Duplicate is there already) or a problem per result shape.

4. **More voxel styles and materials** (C06 Display menu, `btui::VoxelStyle`).
   Today a voxel is Classic, Flat or STL, in the shape colours (Okhsl, Muted
   or Legacy). Materials would make a shape look like what it is made of:
   metallic in a choice of metals (brass, copper, steel, aluminium, gold),
   wooden in a choice of woods, 3D printed with the printer's layer lines.
   - The work: a material per shape, or one for the puzzle, as a setting and
     in the file only if the product wants it kept with the puzzle. The mesh
     shaders (`shaders/mesh.frag`) get the materials:
     - metal: a specular term and a small environment map;
     - wood: a grain computed in the object's own space, so it runs on
       across voxels instead of restarting on each;
     - print: lines along the print direction at the layer height.
   - The shaders are compiled ahead for every backend (`qsb`, the Direct3D
     form with `-Ddxbc`), so every material costs start-up and build time,
     measured as the performance guide does. Image export draws through the
     same renderer, so it shows the materials too. STL export and the
     legacy palette are unaffected.
   - Open: per shape or per puzzle; whether a material keeps the shape's
     colour (tinted metal or wood) or replaces it, and how a piece is then
     told apart (the S number, as on Muted chips).

5. **A background for the 3D view** (C06). The view clears to the theme's
   flat `canvas` colour (`SceneController` hands it to the renderer as
   `clear`). A choice in Settings or the Display menu: the theme's colour, a
   colour of one's own, a soft gradient, or a picture. The work: a
   background pass in `scenerenderer` before the scene (a full-view quad,
   a gradient or a texture), behind see-through voxels as the clear colour
   is now; the view cube, the edit cursors and the axis lines checked
   against each background for contrast; image export offering the same
   choice or a transparent background.

6. **More colour themes, and themes that can be added** (C12). The spec
   allows exactly Light, Dark and System (AC-C12-08), so this changes the
   spec. Today a theme is two colour tables chosen by one flag, so making
   themes extensible takes this work:
   - **Tokens per theme.** `design-tokens.json` has `color.light` and
     `color.dark`, and `Theme` reads them into two tables (`m_light`,
     `m_darkColors`) chosen by `m_dark`. Instead: a list of named themes,
     each naming a base (light or dark) and overriding only the tokens it
     changes, the rest coming from its base; `Theme` keeps the active
     theme's table, and `dark` becomes "the base is dark".
   - **What is light-or-dark today stays tied to the base:**
     - the native dialogs and title bar (`QStyleHints::setColorScheme`);
     - the pre-tinted glyph folders (`resources/glyphs/light`, `dark`), and
       `glyphFolder`;
     - the edit cursors' `dark` flag (`editcursor::glyph`);
     - the shape colours' sets per theme (`ShapeColours`: Okhsl's two, Muted
       made per theme).

     A theme whose surfaces differ much from its base needs the glyphs
     tinted at load (as `Icon` tints the icons) instead of two fixed folders,
     and the shape colours derived from its own panel colour.
   - **Colours still in code** move into tokens: the view cube's axis
     colours and label inks (`viewcubeitem.cpp`), the fallbacks in
     `scenecontroller.cpp` and `viewcubeitem.cpp`, and any other `QColor`
     literal outside `theme.cpp` (a test can grep for them, as
     `check_density_tokens.py` does for density).
   - **Contrast as a rule, not a review.** `tst_quality.qml` checks its
     pairs in light and dark; it would loop over every theme, so a theme that
     fails 4.5:1 for text or 3:1 for borders and focus does not ship. A
     user's own theme gets the same check when it loads, and a warning
     rather than a refusal.
   - **Settings.** Theme becomes a list (System, Light, Dark, then the
     others); System picks a light and a dark theme to follow the
     operating system with. The setting stores the theme's name, and an
     unknown name falls back to System.
   - **A user's own themes** (optional): JSON files in the settings folder
     with the same keys, read at start-up and listed with the others,
     validated (known tokens, colours that parse) and contrast-checked.
   - **Tests and references.** The gallery's reference images are per theme
     today (`*-light`, `*-dark`); new built-in themes would add a set each,
     so either a few gallery rows per extra theme or the contrast check
     alone stands for them. High contrast (a P8 accessibility row) would be
     the first theme to take this route.

### P2 decisions

- **Ids and colours by position** (OQ-16). The library keeps the problems'
  references when shapes are exchanged or removed
  (`puzzle_c::exchangeShapes`, `removeShape`), so a reorder from *i* to *j*
  is done as adjacent exchanges, and every reference follows its shape, as
  legacy's ←/→ did.
- **New** takes the selected shape's dimensions, and the grid's default size
  when nothing is selected, as legacy `cb_NewShape` does (OQ-14). **New and
  Duplicate append** to the end of the list. A copy keeps the voxels, the
  label and the weight.
- **Delete** is disabled at one shape (AC-C01-05). Legacy could delete the
  last one. A file with no shapes still shows the empty row. Delete asks
  first only when it would lose data that undo cannot restore: the
  solutions, or a search in progress, of a problem that uses the shape.
  Otherwise it deletes at once, as legacy does, and undo brings the shape
  back.
- **Weight** stops at 0 (legacy had no lower bound).
- **F2 stays Save.** It is legacy's save key, kept in the first cut. Rename
  is Enter in the focused list, a double-click, the pencil button or the
  context menu (a deviation from AC-C01-03, product decision 2026-10-27).
- **The list's keys** (`↑ ↓`, `Alt+↑ ↓`, `Enter`, `Del`, `Ctrl+D`) work
  only while the list has focus (spec Rev 6.0, C01 *Keyboard*). They are in
  the command table with a scope, so they appear in Help ▸ Keyboard
  shortcuts and never fire from elsewhere.

### P3 decisions

- **Colours by id**, as voxels store them: 0 is Default (the piece's own
  colour, named "Default", C0), 1 … n the puzzle's colours, named C1, C2, …
  by their id (product decision 2026-10-27; legacy's chips made Default C1,
  its colours C2, C3, …; OQ-8). The rules are `uicore/drawcolours`.
- **Add is quick** (the mock's, product decision 2026-10-27): + appends the
  first of a set of distinct preset colours the puzzle lacks (the mock's
  five, then five more), with no chooser, and draws with it; Edit colour…
  then changes it in the platform's chooser. As legacy's `cb_AddColor`, the
  new colour is allowed in every problem's colour matrix. Edit keeps the
  drawing colour.
- **Remove** does what legacy's does (solutions of the problems using a
  shape with that colour, then `removeColor`), asks first only when that
  loses solutions, and leaves Default to draw with.
- Colour edits are `AK_COLOR_PALETTE` undo steps, through
  `DocumentController::edit(kind, …)`, which `editStructure` now calls.
- The drawing colour is not used yet: the 2D grid and 3D editing paint with
  it from P4 and P5 (AC-C09-02 is checked there).

### P4 decisions

- **The rules** are in uicore: `voxeledit` (the tools and quick tools,
  Mirror and Span as C07's expansion -- Span, then Mirror, sorted, no
  duplicates --, what a tool does to a cell, the planes, the cell size, the
  grid size in steps) and `gridcells` (each voxel type's 2D cells, ported
  from legacy's `gridEditor_0` … `_4`, and their hit test). Each is tested
  for every voxel type.
- **A tool's effect** is legacy's: Fixed and Variable set the state and
  the colour, Erase empties and clears the colour, Paint recolours a voxel
  that is there and leaves empty cells alone (AC-C07-02). Coordinates that
  name no cell of the voxel type are skipped.
- **Strokes**: `DocumentSession::beginStroke` / `strokeEdit` /
  `endStroke` make a drag one undo step (AC-C08-05) without the caller
  touching `puzzleHistory_c`; an undo, an edit or another document during
  a stroke ends it first, so nothing painted is lost. The tool is captured
  at the press (AC-C08-10); a fast drag paints every cell it crosses.
- **The quick tools** follow C06 (Ctrl > Alt / ⌘ > Shift). On macOS,
  Command picks Variable and Option erases (product decision 2026-10-28:
  Control-click is macOS's secondary click, overview/04 §6).
- **Grid size** counts in steps: 5 voxels for rhombic shapes, 3 for
  tetra-octa ones (legacy's fields), 1 … 1000. A shrink that would cut
  voxels is refused (OQ-5); with Apply to all, every shape that allows it
  changes by the same steps and the others are left as they are, one undo
  step, with the message if any was refused.
- **What an edit changed** is on `puzzleEdited` (`DocumentController::Change`:
  Structure, Voxels, Label, Palette): a rename re-reads one row and no
  mesh, a colour rebuilds the mesh only in the voxel colour view.
- **Plane and layer** moved from `ViewportController` to the new
  `EditorController`; the 3D view reads them for its slab.
- **Settings and modes** are read and written through one table each
  (`uicore/vocabulary`); the QML still sees words.
- **The hover preview** (AC-C08-10, AC-C06-11; added after P4's review,
  which had missed it): `EditorController::preview()` is what a click on
  the hovered cell would do -- `btui::previewTool` over the same Mirror /
  Span expansion, with the tool in effect, so modifiers change it at once
  -- and the 3D view draws it as C06's ghosts: placed cubes in the drawing
  colour at 55 % with an accent outline (dashed for Variable), a faint
  dashed overlay on a voxel that would change, Erase in danger, Paint at
  50 %. A ghost is its voxel type's shape (`btui::addGhost`, the flat
  builder). It clears off the grid and while a stroke paints. Only cells
  that would change get a ghost (Paint over a voxel of that colour: none).
- **Sizes** are density.md §1's, through `Theme` (tool strip 48, Mirror /
  Span 44, planes 54 × 46, layer chips 32 × 24, stepper 28, the drawing
  colour 32; Minimal 36, 32, 38 × 34, 30 × 22, 26, 26), not C07 / C08 /
  C09's own older numbers (58, 54, 62 × 56, 36 × 28, 30, 40): §1 says it
  wins. Minimal shows the tools, Mirror / Span and the planes as icons
  alone and hides the group labels, "Z layer" and "Drawing colour"; the
  tooltips name them (Mirror and Span's say which, the layer chips their
  axis, the drawing colour's swatch the colour). `tst_editor` checks every
  size in both densities.

### P5 decisions

- **One rule for a press in the 3D view** (C06): the quick tool the
  modifiers pick, else in Edit mode the tool, else nothing
  (`EditorController::viewportAction`). Edit mode lives with the tool in
  `EditorController`, so the Edit button, the cursor and the ghost read
  one place.
- **Where it acts** (`btui::target3d`; product decision 2026-10-27): on a
  voxel's face, Fixed and Variable the cell beyond it and Erase and Paint
  the voxel -- a voxel under the pointer always decides, even behind or
  below the slab (2026-10-28); on the active layer's slab where the
  pointer is on no voxel, the layer is a 2D grid and the cell under the
  pointer is the target; in an empty shape with the slab hidden, the
  first voxel goes to the origin (the voxel type's nearest cell) wherever
  the pointer is. A Fixed or Variable press whose cell is outside the grid
  outlines the face in dashed danger and does nothing. Picking runs on
  two meshes kept with the mesh and the slab: the shape's voxels and the
  active layer's cells.
- **Telling the user**: the ghost at the target; the status line naming
  it ("in the active layer (Z1)", "the first voxel goes to the origin",
  "Outside the grid"); the empty-shape message saying what a Shift-click
  does in either case.
- **One hover preview**: the 2D grid's cell or the 3D view's target,
  whichever pointer is over its view; a drag in 3D, a stroke in 2D, or
  leaving clears it. Modifiers held over the 3D view are watched while
  the pointer is there, so a quick tool's cursor, ghost and the Edit
  button's override appear the moment its key goes down.
- **A click is one undo step** (`AK_ENTITIES_CLICK_3D`, which never
  coalesces: quick clicks were merged as a 2D stroke's cells until P6),
  Mirror and Span included; 3D edits leave the plane and layer alone.
- **The canvas by keyboard** (WCAG 2.1.1): a Tab stop after the toolbar,
  ringed on the card's edge; a click takes no focus (C20). Its keys are
  the command table's viewport scope, listed in Help: arrows orbit 15°,
  Shift+arrows pan 40 dp, + / − zoom a wheel notch, Ctrl+arrows the
  cube's 90° turns (Option+arrows on macOS, whose Control+arrows switch
  spaces), Ctrl+Shift+Left / Right its rolls, Alt+1 … 6 its faces (front
  +Z, back −Z, left −X, right +X, top +Y, bottom −Y, as the cube labels
  them).
- **The review of 2026-10-28** (spec and guide against P1–P5; product
  decisions): the **3D toolbar is one roving Tab stop** (← → move the
  ring, Enter or Space press; its buttons take no focus on a click, C20),
  as overview/04 §5 asks. The **2D grid is a Tab stop** with a cell cursor
  -- the hover, so the outline, readout and 3D ghost follow -- moved by the
  arrows (`btui::stepCell`, every voxel type), Space or Enter applying the
  tool in effect (Shift+Space Fixed), Delete or Backspace erasing; a click
  focuses it too. Alt+Space and Ctrl+Space are the system's (window menu,
  input source), so no quick tool rides on them. **macOS**: Command picks
  Variable and Option erases (Control-click is the secondary click there).
  **Performance**: a stroke segment to the 3D view's next frame is tested
  under AC-C08-08's 16 ms (16³ half full: ~7 ms); the pick mesh is made only
  when a pick needs it, from the cells' faces (~2 ms there, against ~170 ms
  through the library's flat mesh, which spheres keep), and the 3D hover
  is picked at most once a frame (`VoxelViewport::updatePolish`).
- **Single-key shortcuts** (WCAG 2.1.4): O, P, F, E and 1–4 are marked in
  the command table (`btui::isSingleCharacter`) and Settings ▸ General ▸
  Single-key shortcuts turns them all off; the shortcuts window says so.

### P8 decisions (the first)

- **The system's arrow in the edit cursors** (PR-20, OQ-17;
  `systempointer`): Fixed and Variable draw their badge on the arrow the
  system shows, snug against its upper right, with its hotspot. Windows:
  the arrow of the user's pointer scheme or pointer colour (the `Arrow`
  file under `HKCU\Control Panel\Cursors`, else the system's), at
  Settings ▸ Accessibility ▸ Mouse pointer's size (`CursorBaseSize`; a
  custom cursor is shown at its own size there), drawn on black and on
  white to get its colour and transparency (`QImage::fromHICON` gives
  nothing for a cursor). macOS: `NSCursor.arrowCursor`; the system
  enlarges every cursor, ours too, by its Pointer size, so ours is drawn
  at the default size. Linux and the BSDs: the Xcursor theme's arrow and
  size (`XCURSOR_THEME` / `XCURSOR_SIZE`, then KDE's `kcminputrc`, then
  GTK's `settings.ini`), read by `uicore/xcursor`. Erase and Paint follow
  the pointer size. Anything unreadable falls back to the bundled arrow.
  The arrow is read again when its settings change (the scheme, the size,
  the screen's scale).
- **Dim other layers in the STL style, every voxel type** (AC-C06-05):
  the prism, rhombic and tetra-octa meshers merge faces across cells
  as the brick exporter does; each face is cut by the walls of the
  filled cells it crosses (`splitAtCellWalls`: a cell is the convex
  polyhedron of its connection faces), each piece taking its cell.
  Spheres' faces are each ball's own already. The cuts cost nothing
  measurable beside the mesher, which takes ~28 s for a 10³ prism shape
  on its own (the library's Minkowski mesher; not changed here).

### P6 decisions

- **The rules are uicore's** (`btui::shapeops`): every operation is
  legacy's tool-tab command for the voxel type (`ToolTab_0` … `_4`,
  `applyTask`), keyed by legacy's button number, so a button runs exactly
  what its legacy twin runs -- the lattice-parity rules of Center and To
  origin included. The inspector adds the checks: a transform that would
  lose voxels is refused, Minimize and the scales say why they cannot,
  Fill and the surface tools count what they changed. `opsDescriptor`
  gives each type's Transform buttons with their captions, tooltips and
  ids (C14), from which the QML builds the matrix or the pads.
- **One undo step a press** (`AK_ENTITIES_STRUCTURAL`, as legacy records
  its tool tabs), checked again when pressed; the states the buttons show
  are worked out again 120 ms after edits pause (a Minimize over every
  shape tries each prime on a copy), at once for a new selection or file.
- **The preview** (`InspectorController::preview`): one button at a time
  owns it -- moving straight from one to the next does not clear the new
  one -- and it follows the shape while shown (a press shows the next
  step). Its hint is drawn over everything at full strength
  (`SceneFrame::hintLines`), as legacy draws it with the depth test off.
- **The Shapes list's height** follows the inspector, not its rows: it
  takes what the open sections leave, at least four rows (feedback of
  2026-10-28). A list that resized with its own rows laid out, inside a
  model change, rows the change had just taken away (Qt's
  "DelegateModel::cancel" warnings); no rows are made ahead off screen.
- **QML gets the task numbers as `tasks`**, not the `Task` enum: the
  compiled QML read the enum's values (15, 16, … 40) as undefined.

### P10 decisions

Product decisions of 2026-11-06, unless a line says otherwise.

- **Groups, not "exclusive groups".** The section keeps the library's meaning:
  a group is a number, and a piece has a count in each group it is in, how
  many of its copies may be members; the disassembler works out which, and
  does not take apart what is left of one group. So a piece can be in several
  groups, which C17's "at most one" (AC-C17-03) did not allow. One copy toggles
  in a group, several step a count. The table's column is a list of ticks
  (`GroupPicker`), reading "G1, G2" closed and eliding to its box; a tick takes
  all the copies. Unticking a group's last member ends the group, but its row
  stays until the list closes, to be ticked again.
- **The Groups section always shows**, saying "No groups in this problem"
  (AC-C17-03 hid it), so that the rail's entry leads somewhere.
- **The right card is "Piece & rules"**: it holds more than the selected piece.
  Its sections are accordions, open or shut for the session, from
  `btui::puzzleSections`, which the rail reads too.
- **The collapsed rails** (C11 left Puzzle's undefined). Left: the problems'
  chips, as the Shapes rail's, with + at the bottom. Right: the sections' names
  turned, the selected piece's chip over its section and a section's count
  under it; a press opens the card at that section.
- **The colour matrix names its axes** ("Result colour" over the columns,
  "Piece colour" up the rows), every swatch carries its colour's name, the
  header of the cell under the pointer or keys is ringed and a line under the
  matrix says the cell's rule, and an (i) gives the whole explanation, which
  Minimal keeps in a tooltip. **No row or column for Default** (OQ-22): the
  library lets colour 0 go anywhere, in either role, whatever a rule says; the
  mock's Default ticks did nothing. A line says so.
- **Any edit removes the solutions it makes wrong, after one warning a
  session** (2026-11-07). A voxel edit in the 2D grid or the 3D view, the
  inspector, grid size, deleting a shape, removing a colour, and any change to
  what a problem asks for clear the solutions of the problems concerned, in the
  same step, so the next save leaves them out of the file: nothing stale is
  kept. A voxel edit's go into its undo step (`DocumentSession::editVoxels`,
  "Voxel edits and solutions" above), so its undo brings them back, and it
  goes on without a warning (unless they are too big to keep, above). So do a
  change to what a problem asks for -- a piece added or removed, a count, the
  result, groups, colour rules (`DocumentSession::editProblems`, 2026-11-14):
  the restore holds a rebuilt problem's solutions aside while it rebuilds,
  and `settleSolutions` swaps back what the step kept or drops them. For the
  rest -- deleting a problem or a shape, removing a colour -- one warning, `DocumentController::mayCostSolutions`, says so and that
  it comes once a session; it replaces the delete and remove questions of P2
  and P3. Continue runs the held edit (a stroke's first cell; the drag that
  followed is not replayed), Cancel leaves everything and it asks again next
  time. Renames, reorders, a shape's weight and a colour's RGB touch no
  solution, as in legacy; undoing an edit does not warn.
- **Undo keeps solutions** (a fix to `puzzlehistory`, so legacy's too). A
  restore rewrote every problem, and clearing a result cleared its solutions:
  undoing anything, even a voxel paint, lost all of them. A restore now leaves
  a problem alone when its structure does not change, and moves problems by
  what they hold, so that a reorder or a delete undone keeps each problem's
  solutions. A problem using a shape the restore changes gets back the
  solutions its step kept, or loses its own. The hole limit is in the
  snapshot too. An undo back to the save reads as unsaved when solutions were
  lost on the way for good; those a step keeps do not count.
- **The file's hole limit is shown** (an exception to AC-C17-05). The search
  still honours `maxHoles`, so a file that has one would otherwise be limited
  by something no one can see: the summary says so, with a Clear.
- **No problem, no result.** A new file has no problems, and deleting a shape
  can leave a problem without a result; the cards and the scene have an empty
  state for each. C16's confirm "if it would leave no problem" is not needed:
  Delete is disabled at one problem.
- **Room for other kinds of problem.** Inputs are placed by what they apply
  to, the piece, the problem or the whole puzzle: `SectionScope`, and the
  section table is the one place a section is added. `ProblemKind` has one value
  and switches without `default:`, so a second one is led to everything it must
  answer; `goalSlots` lists the shapes a problem names, one today, and the
  Result card, the scene's top row and the shapes left out of All pieces read
  it, so a source piece beside the target is a row there. Nothing of this is
  on screen or in the file yet. **Play and bevel are the problem's** (user
  decision 2026-12-13; #193 made them the puzzle's): built in #247, nothing here has them.
- **A drag rolls a ball as large as the piece under it** (2026-12-07), so the
  piece's surface follows the pointer; from the empty canvas, one of average
  size. Every 3D view turns this way, with the whole scene's ball, and so does
  the FLTK program (`uicore/dragball.h`). It replaces legacy's trackball, a
  sphere over the whole view: that turned a small or zoomed-out piece too
  slowly, and rolled it away from the view's centre. Arc-ball, where chosen in
  Settings, is unchanged.
- **The scene** (`btui::buildPuzzleScene`): one mesh, each object's vertices
  around its own centre and its place carried in `cell`, added after the
  rotation (`SceneFrame::anchored`, one uniform and a few lines of shader), so
  a turn rebuilds nothing. Frames, captions and clicks use each object's
  reach, not its shape, so they stay still while it turns; a click hit-tests
  the frames (`objectAt`), no ray picking. At most 300 copies (`maxSceneObjects`) are drawn and
  the rest counted: a count can be 65535.
- **A new problem has no result** (2026-11-14; C16 took the first shape). The
  Result row says "Result: Please choose a shape" and its button "Choose…";
  with one, it names the shape by code and label ("Result: S3 Cage"), not
  C16's "Result piece" for a shape without a label.
- **The Result's list shows each shape** (2026-11-14): a 28 dp picture from
  the 3D view's Home angle in the shape's colour (`ShapePicture` over
  `btui::shapePicture`, QPainter), the code, the label and the voxels. The
  current result has a selected row's look (`accentSoft`, an accent edge;
  announced as checked). The shape with the most voxels, the likely result,
  has its count in the accent, semi-bold: a hint, no tag, and not a row tint,
  which read as a selection (2026-11-15).
- **Problem chips are neutral** (2026-11-14): panel2 on a line2 border in the
  text colour (`Chip.neutral`), in the list, the collapsed rail and the 3D
  view's tag. C16's accent chips made every row look selected: problems have
  no colour of their own, and the accent is selection's and the primary
  button's.
- **Optional copies look like the others** (2026-11-14). C18 drew a range's
  copies beyond its minimum translucent with dashed edges; at screen size the
  dashes read as a broken grid and the copies as faded. They are drawn as the
  fixed copies, and the caption's "(optional)" tells them apart (AC-C18-01 and
  T-C18-1 changed on purpose).
- **Two zones; the selected piece in its card** (2026-11-17, the mock's
  update of that day). C18 put a SELECTED slot in the scene's top row beside
  the result, where it read as part of the puzzle. Now the scene has two
  labelled zones, RESULT ("what the pieces must fill") and IN THIS PUZZLE
  ("2 shapes · 5 copies (2 optional)"); a shape's copies stand side by side,
  each slot as wide as its shape needs, under one bracket named "S2 Label ×3"
  (or "×0–3", "S2 (continued)" where a run breaks a row, which it does only
  when no row holds it); a group's members stand first, in a dashed outline
  ("Group 1", by a piece's lowest group). Past 16 copies in the problem each
  shape's copies stand in one **stack** instead (`btui::PuzzleLayout`,
  product decision 2026-11-28): each next copy a little to the right, up and
  darker, and a diameter further back in the view's depth, which only orders
  them (the shaders move an object on the view as at the target's depth), so
  the first copy stays in front however they turn and the layout lands as
  laid out. Every copy is drawn; more copies share the spread three would
  have. The stacks stand in equal columns, each named in two lines, "S2"
  over "Range from 0 to 6" or "Fixed 1 copy", each column as much wider in
  dp as its widest line. How many columns follows the view's shape
  (`btui::stackColumns`): of one to all of them, the count that frames the
  stacks largest once the text has its room -- 4 of SolidSixPieceBurrs' 25 in
  a 1080p window with both side cards, where 5 left the pieces a quarter of
  the width, more in a wide one; a resize rebuilds the scene only when the
  count changes. The camera frames what the scene shows across the view,
  not a stack's depth, which goes to the clip planes only (PR 213 review: 25
  copies made the scene a dot); since the scene stays facing the view, it
  frames it as a rectangle, its width and its height each in its own
  direction's room (`Camera::setSceneExtent`), and keeps the floating
  toolbar's band free at the top (`ViewportController::topInset`; none in
  Minimal, whose toolbar hides itself). The
  room for the text -- the zones' headings, the goal's name, the names under
  each row, the gap between two groups side by side -- is kept in dp, not in
  the scene's units: each object carries a shift the shaders add after the
  projection (`SceneObject::shift`, `MeshVertex::shift`), and the camera
  frames the scene in what that leaves of the view. Text does not scale with
  the zoom, so neither does its room: zoomed out as far as it goes, the zones
  and rows still stand apart (PR 213 review). The selected piece's copies keep
  their size and get a solid frame, the other pieces drop to 55 % (their faces
  go to the translucent ones; `btui::othersAlpha`), so a selection moves no
  frame, bracket or label (2026-11-28: the 7 % lift moved them); the piece itself
  is a small 3D view at the top of the Selected piece section
  (`PieceViewController`, `puzzle.piece.view`), which shares the 3D view's
  orientation both ways. A click off the pieces, the result too, deselects
  (AC-C18-03 changed on purpose). Hover is per shape and linked both ways
  (`PuzzleController::hoveredPiece`): a tile, a table row or a library chip
  lights its copies and their bracket, a copy lights its tile and chip.
  Captions are in the text colour, the accent on frames and brackets only
  (WCAG 1.4.3). Not done from the mock: its eased moves when copies come and
  go (the scene is rebuilt, not tweened), and its empty pieces zone.
- **Dashed frames on a Canvas** (2026-11-14). C16's drop zones and C18's hover
  frame are dashed, as specified: `DashedFrame`, a Canvas, since Qt Quick Shapes
  is not in the build. It repaints only when its size or colour changes. The
  selection frame stays solid.
- **Sizes, as the Entities cards** (2026-11-07): the first cut followed the
  mock and read looser than the Entities tab. The sections inside the left
  card are `accordionHeader` high, not density.md's 36 / 30; the Result is one
  row, as "Edit shape" is; tiles are 96 x 44 and 78 x 40, not 96 x 50 and 78 x
  46; matrix cells 30 x 24, not 34 x 28; a library chip's action 30 dp, not 34;
  a group is one line. Library chips are density.md's 26 / 24, not C16's 28. In
  Minimal In this puzzle's count chip goes: the header must not cut its title
  (AC-DEN-02).
- **All pieces reads as the tiles do** (2026-11-07): − count +, in a fixed width,
  the count in the tile's words, `0–1` for a range. The action is no longer C16's
  34 dp "×N +".
- **A count shows at once, in both directions** (2026-11-07). A typed count goes
  through after a 350 ms pause, without Enter (`Stepper.commitWhileTyping`,
  the table's fields), and a field shows a change from elsewhere at once, focused
  or not, unless it holds what is being typed.
- **The problems list keeps three rows** at the least (2026-11-07), so that a
  new problem moves nothing below it and a short window cannot squeeze it away.
- **The table's chip is as wide as its text** (2026-11-07), up to the column.
- **A column animates, not its card** (2026-11-07, `CardSlot`, every workspace):
  the card takes its final width at once, or keeps its width until the column
  has arrived, and the moving edge uncovers or covers it. Nothing inside reflows
  frame by frame.
- **A click shows no focus ring** (2026-11-07, the whole GUI).
  `KeyboardCues::navigating` is true from Tab or an arrow key until the next mouse
  press; custom items ring on it, as Controls do on `visualFocus`. Text fields
  keep their border while they hold the caret.
- **New colour tokens** `ok` and `warn`, for the summary: the spec names the
  states, not their values.
- **Minimal Puzzle help** (density.md §2, AC-DEN-03; review 2026-12-03). What
  Minimal hides is a tooltip on hover and keyboard focus: the group note is the
  Groups header's (`AccordionSection.hint`, after its summary), the Default-voxel
  note part of the colour rules' info, a result slot's detail the whole slot's
  (Change… is disabled without shapes). Groups' "+ New" reads "+" as the others,
  and the empty lists name the button as it reads. A control that cannot act but
  must say why is **greyed out, not disabled** (`IconButton.refused`: Delete of
  the only problem), since a disabled one gets no hover. A piece tile has a
  tooltip (what it is, what a drag does); a name or group list cut short in the
  table is the chip's or the box's tooltip. Minimal's table narrows Count and
  Group (78, 54) so Shape keeps some 60 dp; the group list opens leftwards over
  the table; the colour matrix stops short of its info button.
- **Range switch.** On, a fixed N becomes 0 ... N (legacy's min=0, the mock's);
  Min and Max stay on show while the piece stays selected, though they meet.
- **A pause commits, and the field stays in use** (product decision 2026-11-07,
  `NumberEntry`, the Stepper's and the table's one rule). Typing 15 slowly commits
  1, then 15: the field keeps the keyboard, the range stays on show, the other end
  comes back to where the typing found it (`holdCounts`), and the whole number is
  one undo step. A pause commits only a number the field can stay on: a 0 that
  removes a piece waits for Enter or leaving. Esc goes back to where the typing
  began, also after a pause committed.
- **What is typed goes in before anything moves under it**
  (`PuzzleController::typingEnding`): a selection, an edit, an undo or a drag first
  commits the field or the rename in progress, to the piece and problem it was
  typed for. A new document drops it. Leaving the workspace commits it too, and
  the right card's fields let go of the keyboard there; Play and Bevel leave undo
  and redo to the document while nothing is typed in them.
- **Undo moves the selection back** (product decision 2026-11-07): each step of
  this workspace records the problem and piece it found and left
  (`puzzleHistory_c::beginStep`, `endStep`); undo goes back to the first, redo to
  the second. A step from elsewhere leaves the selection alone. A shape delete or
  move takes the selected piece along, and the undo of one brings it back.
  Legacy records none and ignores the field.
- **A held stepper is one undo step** (`AK_PROBLEM_COUNT`): counts of one piece
  within 800 ms coalesce, as paint strokes do, so a held + cannot push the
  history's older steps out.
- **An undo to the save after solutions went reads as unsaved**
  (`DocumentSession::noteSolutionsLost`): the history holds no solutions, so the
  file has what the puzzle no longer has.
- **Undoing a shape move keeps the problems' solutions**
  (`puzzleHistory_c::matchShapes`): the shapes go back by the library's own
  exchange, the problems following.
- **A change that changes nothing never warns**: a count's edit asks
  `btui::stepPieceChanges` and its kin, which change nothing; another edit is
  tried on a copy of the puzzle (which holds no solutions), only when the
  warning could come at all (PR 213 review: a held stepper copied the puzzle
  on every repeat). Two edits of one gesture share one warning.
- **Files are checked as they load** (`problem_c`, `puzzle_c`, so legacy too): one
  `<shapes>` per problem, before its solutions; a shape once per problem; at most
  63 colours. Each could corrupt memory or the lists further on. A hole limit
  out of `[0, INT_MAX]` or not a number loads as no limit: legacy's free-text
  field saved a typed -5 as 4294967291, which loaded as no limit before
  (PR 213 review). A result that a hand-edited file also lists as a piece shows as a
  piece, so that it can be taken out.
- **Names are plain text** everywhere: `textFormat: Text.PlainText` on every Text
  showing a label, a tooltip or a file's words. `Text`'s default would render
  markup in them and load images they name.
- **The scene has a vertex budget** (`maxSceneVertices`, 3 million) beside the 300
  copies: copies past it are counted in the same "not drawn" note.
- **The left card scrolls in a short window, its summary stays**: what is above
  the strip scrolls by the bar and the wheel, never by dragging, which the lists
  in it use.
- **Linux draws the UI in Selawik** (product decision 2026-11-28, PR #213 review).
  The cards are measured against Segoe UI, and a Linux desktop has none of the
  token's families as a rule: fontconfig's default sans, DejaVu Sans mostly, is
  12-23 % wider, and "Result: Please choose a shape" came out "...a sha…".
  Selawik, Microsoft's open font (OFL 1.1) with Segoe UI's metrics, comes with
  the program (`resources/fonts`, 3 weights, 44 KB each) and goes first on
  every platform but Windows and macOS (`App::registerBundledFonts`). Regular
  is Segoe UI's to the pixel, bold a little narrower, semibold 1-2 % wider;
  "→" and "−" come from the next family. `tst_quality`'s
  `test_noLabelIsCutOff` fails on any label elided or wider than its box, in
  Entities and Puzzle, both densities, on every CI platform.
- **Shape colours: Okhsl by default, Muted and Legacy in a dropdown** (product
  decisions 2026-11-08 and 2026-11-28, Settings ▸ General, `btui::ShapeColours`).
  The legacy table's pure primaries glare on the dark panel, and dark blue nearly
  vanishes there (1.2:1). Okhsl is `palette.cpp`'s since #202: every hue at about
  one apparent lightness, a set per background, one text colour per set (white on
  the light set, as low as 3.1:1; black on the dark one). Muted keeps the legacy
  hues at half the chroma, the lightness spread over a band per theme: every
  shape reaches 3:1 on its panel and text 4.5:1 in both themes, at the price of
  colours that sit closer together (S1 and S7, the table's two blues, ΔE 0.08),
  so the S number stays on every chip and object. Legacy is the table itself (4
  fail 3:1 on dark, 7 on light). It is a mapping for the screen: the legacy GUI,
  the file and image exports (`buildAssemblyScene`) keep `palette.cpp`'s Okhsl
  colours; a vector export is the view as it is on screen, so it follows the
  setting.
- **Text on the accent is a token of its own** (product decision 2026-11-07):
  `onAccent`, white on the light accent and `#0b1220` on the dark one (6.76:1).
  Darkening the dark accent for white text would have dropped the accent used as
  text (Orbit, Chips) to 3.3:1. `controlLine` (3:1 on the panels) edges the
  controls that have no other shape: an unticked matrix cell, a switch that is
  off. The scene's captions take the text colour.
- **All pieces is one Tab stop**, like the tiles: arrows select, `+ − Del` and the
  Menu key act, Enter adds one. A list the keyboard arrives in selects its first
  piece if none of its pieces is selected, so the ring has somewhere to show.
- **A problem row's buttons take no press before they have shown** (2026-11-14,
  PR 181 review point 2, as the shape row): rename, duplicate and delete are built
  with the row, hidden by opacity and armed from the event after they show; a
  spacer takes their room only while they show.
- **The colour matrix shows the keys' cell or the pointer's, one at a time**
  (2026-11-14, as the 2D grid): the arrows take the highlight from a resting
  pointer, starting from its cell, until the pointer moves; Tab in holds it, a
  click focuses the matrix (`llm_docs/qt_gui_accessibility.md`).
- **An undo stops a held stepper button** (2026-11-14, PR 181 review point 5): a
  held + or − repeating across Ctrl+Z would record a new step and drop the redo.
  The button halts until it goes up; a new press steps again (`Stepper`, so every
  stepper).

### P11 decisions

The plan, the spec's open questions OQ-25 to OQ-33 answered from legacy's
source, and the order of the work are in
`design/2026-11-13-qtgui-solver-workspace.md`.
Decisions of 2026-11-13, to be confirmed by the product owner:

- **Keep every, not Drop below level** (OQ-26). Legacy's *Drop* is the
  solver's `solutionDrop`: keep only every n-th solution. There is no level
  limit in the solver; the row says what it does.
- **Sort found solutions by** maps onto the solver's own sorts (OQ-27):
  Search order and Number of pieces are `SRT_UNSORT` (pieces through the
  live sort), Level and Moves `SRT_LEVEL` / `SRT_COMPLETE_MOVES`, which at the
  limit keep the most complex. Without the disassembly they fall back to
  Search order, as AC-C19-03 says.
- **Continue is enabled after Prepare** (OQ-29; the spec's table disables
  it): legacy's Continue runs a prepared search, and Start would throw the
  preparation away.
- **Delete the disassembly keeps the level** (OQ-25): legacy's
  `removeDisassembly()` turns a stored disassembly into its level, so
  Delete the disassembly of this solution and Delete all disassemblies make
  solutions *level only*, not *not checked*.
- **Cannot be disassembled is remembered for the session only**: the file
  has no mark for an assembly an analysis could not take apart; after a
  reload such assemblies read *not checked* again.
- **Options per problem, for the session** (the spec says "with file"): the
  file format has no place for them; a problem seen the first time checks the
  disassembly when its stored solutions carry one, so a file's results show
  as they were kept.
- **The Solver's own problem**, adopted from the Puzzle workspace when the
  Solver opens and nothing runs (legacy keeps a separate selector).
- **The busy gate** is `DocumentController::busy`: every path that changes
  or replaces the puzzle asks first and says "Stop the solver first" in the
  status bar ("Stop the analysis first" while Manage ▸ Analyse runs; "Wait
  until the file is read" while a large file comes in, which only what
  replaces it may interrupt);
  quitting stops the solve as legacy's window does. The solver's results go
  in through `editResults`.
- **The scene** builds each piece's mesh once per solution and voxel style
  and only moves them for a move position (`btui::SolutionScene`), so the
  player redraws every frame, in the voxel style and Display ▸ Voxel colour
  of the Entities view (the scene is built anew when either, the shape
  colours or the puzzle's palette change). A wireframe piece is only the
  outlines the Entities view draws round variable voxels in the flat
  style, whatever the voxel style: every voxel face's dashed sides in the
  piece's colour, its chip's, in either colour view; no faces (spheres, which have no such outline, keep the variable voxels'
  tint) (user feedback 2026-12-02; see *Deviations*). Show through solid
  pieces draws them over the solids, faint where solids hide them
  (`SceneFrame::wireLines`); off, they are the mesh's own edges,
  depth-tested. Both take the edges' linear-light strength, so unhidden
  they look the same either way.
  Heavier shapes stay still because the disassembler already moves the
  lighter side (`movementAnalysator_c::newNode`), AC-C21-06.
- **The explorer drawer** (OQ-28; taken out for #216 on 2026-11-16, back
  as the Movements explorer on 2026-12-10, `design/2026-12-10-qtgui-movements-explorer.md`):
  since 2026-12-12 the lower part of the Solutions card: its button sits
  between Manage and Export STL above the list, which folds to two rows
  while it is open (the selected one in view), the tree below with a close
  button. For the room, the player floats at the bottom centre of the 3D
  view and the piece display ends the left card. While it is open the
  left card shows as its rail (a fold for the session: its collapse flag
  stays, and expanding the rail shows it until Movements opens again), and
  the right card's left edge drags it wider, a line on hover, from the
  card's own width to what leaves the 3D view 480 dp; the width is kept
  (`layout.solver.movementsWidth`) for the next opening (2026-12-13,
  `btui::LayoutModel::setExploring`). The edge is the mouse's only. (On
  2026-12-10 it was a drawer of its own between the left card and the 3D
  view, which folded the left card.)
  It is legacy's movement analysis (`movementAnalysator_c`) as a tree:
  - Analyze finds a state's moves, Analyze all every state's to 20,000
    (a state's search on a worker thread, its rows added on the GUI
    thread; Stop ends it, cutting a planner run short) and opens each, so the
    whole tree shows (2026-12-13; from 2026-12-11 it left them shut).
    Twenty thousand rows take ~100 ms to lay out, so while it runs the rows
    come at most every 150 ms or four times what the last layout took.
    A group that can come out is one removal row: the analysator's slides
    of that group partway out the same way (one per unit, to ~10,000 for a
    free piece) are left out (`movementAnalysator_c::setSkipPartialRemovals`,
    on only for the tree; a merge of two slides that makes one is dropped
    by the tree, 2026-12-13). Sher-Lock 42's first 20,000 nodes took 1.6 s
    with them, 47 ms without.
    Prune keeps only the
    path from the assembly to the selected step. Every child is a column
    right of its parent, so a pruned tree keeps its columns and lines;
    Analyze finds the pruned moves again. No Undo and
    no up/down buttons (product feedback 2026-12-10): the keys move.
    A tree deeper than the card is wide goes sideways by itself as it is
    scrolled or grows: the rows in the middle of the view stay in the middle
    of the card. Rows that go by under the pointer meanwhile are not
    hovered (2026-12-23).
  - A row is the move first, then the pieces that make it. A move back to
    a state already in the tree is a loop: solid lines on the right to the
    state it reaches, faint until the row or its target is hovered or
    selected; Enter or a double-click goes there. No icon of its own (it
    looked like a turn).
  - The stored solution's moves are the path, drawn in the theme's accent
    and counted in the meter. While Movements is open the player leads the
    scene and the tree follows its step, adding the path's states (built
    from the stored moves, not analysed) and expanding the way there; a
    picked row leads the scene instead and stops the player. Closing
    Movements empties it; it opens again at the assembly and follows from
    the player's next move.
  - Hovering a move below the selection shows its pieces solid and the
    rest of its part as wireframes in the 3D view.
  - Any selected solution opens: without a stored disassembly, or with
    one that turns pieces (the tree searches slides), it has no path.
  Placements, which listed each piece with the assembler's placements for
  it, was removed on 2026-12-10 (product decision: legacy's placement
  browser is not ported).
- **Export Solution to STL** is the Export ▸ STL dialog in a solution mode:
  the solution's shapes, the exporter's parameters and preview, a folder,
  one file per shape, one overwrite question. The file names are legacy's,
  from one function both GUIs call (`btui::pieceFileNames`,
  `src/uicore/stlnames`): `S<n>` for a nameless shape and `S<n>_` before a
  name another shape also has once made safe for a file, ignoring case, so
  no two shapes write the same file (2026-12-10).
- **The solver's keys** are claimed before window shortcuts
  (`ShortcutOverride`) while the list, the solution slider, the seekbar or a
  chip has the focus: otherwise PageDown or Space went to a window command.
  Esc is the player's only while it plays (it pauses).
- **The player** (2026-12-13): Tab enters the transport at Play until
  another button is used (`RovingFocus.preferred`); the move at the left, the transport in the
  middle, the speed at the right, a flat dropdown 54 dp wide whose list
  opens upward. Over the hint line it rises above it where the two would
  meet; whether they meet is the view's width, not whether the hint shows,
  so the player stays put while the hint fades. The hint fades by its
  opacity only and stays laid out: hidden, a positioner is not laid out
  again, so a hint faded out in Entities kept its two lines in the Solver
  and the player dropped once the hint first showed. Faded out, its text
  is not read by assistive tech (`KeyBadge.silent`).

Changed after the review of 2026-11-13 (the review's items, all fixed):

- **Options follow their problem** through an edit that adds, removes or
  moves problems (kept by the problem itself, not its row), and through an
  undo or redo, which keeps a problem it does not change as the same object
  (2026-12-10; they used to be forgotten); another document forgets them.
- **An edit forgets the search state it no longer matches**: a prepared
  search, the Movements tree showing a solution of it,
  "cannot be disassembled" marks and the progress floor.
- **Quitting stops the solver first** (the window's close and the Quit
  command alike), then asks about unsaved changes; the program's end and an
  internal-error rescue stop it too. Since the review of 2026-11-25 Quit
  does not wait for it on the GUI thread: it asks the solve or the analysis
  to stop, the status bar says so and the window draws on, and the
  question comes once they have (`DocumentController::continueQuit`).
- **An analysis can be stopped** (2026-11-29): the Run row's Stop, or the
  Manage button, which reads "Analysing … assemblies" then, stops it. The
  disassembler is given a stop flag it checks as it searches
  (`disassembler_a_c::setStop`), and the poll joins the worker only once it
  has returned, so neither Stop nor Quit waits for a search.
- **The list's empty states** say why: *Search not finished* after Prepare
  or a stop before the first assembly, *No solutions kept* when all were
  removed or Keep every dropped them; the 3D view's message follows.
- **1000+ results:** the list rebuilds only when its rows change (one
  `dataChanged` for the changed span), the scene of a slider drag is built
  once a frame (`scrubTo`), delegates are reused, and a settings change
  rebuilds the scene only when the voxel style or shape colours changed.
- **Keyboard:** the sort headers are one Tab stop (Left/Right move, Space or
  Enter sorts), the two mode cards a roving pair (Up/Down), a Run button that
  greys out under the keys hands them on (Start to Stop, then Continue or
  Start), the drawer closing gives them back to its button, the remove dialog
  gives them back to the list. Chips show a 2 dp outer ring.
- **Hidden chips** follow PR-30: the whole chip at 42 % opacity, grey, a
  hollow dashed swatch. The faded label is below 4.5:1 by design (kept after
  review, 2026-11-13); the keyboard ring stays at full strength, and the
  name is in the tooltip and the accessible name.
- **The delete preview** tints the rows with `dangerSoft` (a new colour
  token, both themes) and strikes their text through.
- **Undo and redo ask before they drop solutions** (decided 2026-11-14): the
  history keeps only the solutions an edit dropped, within its budget (*Voxel
  edits and solutions* above), so an undo or redo that would empty a problem
  holding other saved solutions or a running or finished search asks first, under the session's one solutions warning
  (`mayCostSolutions`), whose text now names undo and redo. The history
  answers by a dry run of the same restore on a copy of the puzzle without
  its solutions (`puzzleHistory_c::undoCostsSolutions`), made only when a
  problem holds any. Keeping solutions on the redo stack was considered and
  dropped for its memory.
- **A colour rule no voxel falls under costs no solutions** (2026-11-14): an
  undo or redo whose only change to a problem is in colour rules that none
  of its pieces and result can be placed under (a rule matters only when a
  piece has its piece colour and the result its result colour) restores the
  rules and keeps the solutions. Undoing Add colour, which gives every
  problem the new colour's own rule, used to empty every solved problem;
  it now keeps them, and asks nothing. The legacy GUI shares the history and
  gets the same.
- **The Solutions card, product feedback of 2026-11-16.**
  - The player's five transport buttons are one Tab stop (`RovingFocus`):
    Tab goes past them, the arrows move among them, a click still leaves
    the keyboard on the list.
  - In the Slider view Sort by sits under the slider it orders, not under
    the player, named "Sort by" before its options, or above them where a
    system's fonts leave the card too narrow for both.
  - The selection area takes the height left under Manage, Movements and
    Export STL (2026-12-12; from 2026-11-16 the list kept ten rows and the
    piece display took the rest). The player floats at the bottom centre
    of the 3D view and the piece display ends the left card.
  - Movements was disabled and the explorer drawer gone until the
    Movements explorer (2026-12-10, above). Placements was removed on
    2026-12-10, Step on 2026-12-12.
- **A large file shows while it is read** (2026-12-28; from 2 MiB of gzip,
  5 MiB of plain XML, and standard input;
  `design/2026-12-07-incremental-loading-contract.md`). `loadPath` starts
  `DocumentSession::beginOpen`; a word from the reader's thread, or a 100 ms
  poll, makes `DocumentController::continueLoading` put in what is there, 8 ms
  at a time. The shapes come first, then each problem with its solutions
  behind it. A version 3 puzzle shows only when all of it is in, the
  document before it until then, but the window does not wait for it either.
  - **Until all of it is in, the document is read only**
    (`DocumentController::readOnly`, part of `busy`): no edit of a piece or a
    problem, no undo, comment, convert or save, no Prepare, Start or Continue,
    no Analyse, Optimize, Remove or Movements. The commands are greyed out;
    whatever is tried all the same says "Wait until the file is read", as an
    edit does while the solver runs. That holds from the moment the file is
    asked for, while the document before it still shows (#216's review: a
    solve could start in a document about to be replaced). Looking, selecting,
    the camera, the player and the exports go on, and Search options can be
    chosen.
  - The session refuses the same (`btui::DocumentSession::readOnly`), so an
    edit path that forgets to ask changes nothing.
  - **New, Open, Import, a dropped file and Quit** go ahead and stop the
    reading; nothing half read is the user's, so nothing is asked.
  - It is said in the status bar in every workspace ("Reading *name*, 37 % —
    read only until all of it is in"), by a bar over the Solutions list, and by
    a last line under the problem lists, as a file does not say how many
    problems it holds.
  - A problem's first options come from its stored solutions, which are not
    there yet when it shows: they are derived again at the end, but for a
    problem whose options were chosen meanwhile (`loadEnded`).
  - **A file that ends early, or changed while it was read**, keeps what was
    read: "(incomplete)" in the title, Save refused, Save as to another file
    allowed. A solution that does not read is left out, and the count said.
  - At start-up the window waits for the file to show, half a second at the
    most, so that its workspace is made once.
- **The solve thread places a sorted solution by halving**
  (`problem_c::placeSorted`) on a branch of its own, `perf/sorted-insert`.
- **From the review of 2026-12-04** (2026-12-07). A Continue whose saved
  search does not restore (another version's, damaged, or a parallel one
  interrupted) drops it, and an interrupted one's solutions: the document
  now reads unsaved and the views that count solutions are told. Stop
  stays while an analysis runs, whichever problem is shown (the document
  is busy until it ends). The list's empty states, a problem's first
  options, where an analysis's results go and what a Remove does to the
  selection moved to `src/uicore/solver` with Catch2 tests (rule 1).
- **From the review of 2026-12-07** (2026-12-10).
  - *Keep mirror solutions*, *Keep rotated solutions* and *Just count* are
    gone from Search options (product decision): the solver's defaults
    apply, and *n changed* counts Thorough rotation check, Sort, Keep every
    and Limit.
  - *Don't keep the disassemblies* moved from under the disassembly card to
    the first row of Search options (user decision), and counts in *n
    changed*. In Assemblies mode it is greyed out and off, its help saying
    why, in Minimal too (a disabled row shows no tooltip); the keyboard
    skips it there. Reset options resets it, keeping What to check.
  - An analysis that finds no disassembly for an assembly whose stored one
    it cannot reproduce (one that turns pieces, found by a rotating search)
    keeps the stored disassembly and says so in the status bar ("Kept the
    stored disassembly: this search found none (it may need turns)");
    *cannot be disassembled* is only for an assembly with none stored.
  - Solutions that share an assembly number (a file written without
    `asmNum` reads them all as 0) are told apart by their place among
    those of that number (`btui::SolutionKey`): selection, analysis results
    and *cannot be disassembled* marks no longer go to the first of them.
  - The selection area gave way in a short window, the list down to three
    rows, so the piece display stayed whole (since 2026-12-12 the piece
    display is in the left card, which scrolls); the player is centred in
    its height. Search options lines up with the rows above it. Manage's
    entries lost their legacy hints (*D DA*, *A M DA*, ...).
  - The 3D view's tag stops short of the toolbar: the problem's name elides
    at a quarter of the view, then "Solution 1 of 12" shortens to "Soln
    1/12", then goes to a line of its own under the chip ("Solution" over
    "1 of 12"), and where not even that fits beside the toolbar the tag sits
    under it. Without a name there is no "·".
- **Performance and accessibility review after the merge** (2026-12-10).
  - Manage ▸ Remove takes the solutions out in one pass
    (`problem_c::removeSolutions`): one at a time it was quadratic, and
    "All before this one" near the end of 40,000 solutions held the
    solutions lock on the GUI thread for long.
  - The Remove items count their rows only while the menu shows: each
    count walks every solution, and the list changes five times a second
    in a solve.
  - An analysis result carries its solution's key from when it was copied,
    so storing a batch no longer builds every saved solution's key (ten
    times a second while an analysis runs).
  - The Slider view's Sort keeps its four buttons: the direction is the
    option's suffix (`Segmented.onSuffix`), not a new options array, which
    rebuilt them at every refresh and could lose a click. Level and Moves
    are greyed out there, and the arrows skip them, while they cannot sort,
    as in the list's headers.
  - *Analyse disassembly* hands the keyboard to Manage (the analysis's
    Stop) when the analysis it starts greys it out. A piece chip cycles
    once per key press, not on the key's repeats. The problem picker's
    rows and the list's Texts are plain text; a problem's name is never
    markup. The picker's hover keeps its grey line at 4.5:1 and its edge.
  - The problem picker lists the problems of a file opened outside the
    Puzzle workspace: `PuzzleController` refreshes its lists in the Solver
    workspace too (a solve's results refresh nothing there). Before, the
    picker was greyed out, or listed the previous file's problems.
- **Manage > Analyse stores its results by assembly number** (2026-11-16).
  Each result used to be looked for along the saved list (a quadratic
  walk), and each poll's results made the list read every solution again;
  now the places are found once, the "cannot be taken apart" verdicts are
  kept sorted (looked up by halving), and the list reads again only the
  analysed solutions, moving their rows (`btui::SolutionList::readChanged`),
  at the Solver's 5 / 2 Hz. Analyse all on the 42,873 solutions: 19.9 s
  before, input waiting up to 402 ms; 8.2 s now, up to 32 ms -- the rest is
  the disassembler's own work, on its thread.

## Spec review of the Entities workspace (2026-10-29)

The Shapes tab -- C00 to C14 and C22, the density and keyboard parts --
read against what is built: each acceptance criterion against the code
and the tests, the spec's element ids against the QML's `objectName`s
both ways, and this file against the code.

**Changed on purpose.** Everything under *Deviations from the spec, by
decision* above, each with its date. In short: no top bar (the system's
title bar, Settings in File, Light by default); C01's F2, delete
confirmation, weight floor, chip text and drag gap; the Voxel editor's
planes (XZ / YZ but prisms; below the grid), headings, fixed-width blocks
and two-block rows in a wide card, Area mode, the grid's keyboard cursor;
C09's quick Add, Remove confirmation and palette placement; the 3D view's
slab as a 2D grid, ghosts behind voxels, the Edit button's override look
and cursor glyph, the hint's wording, the view's keys, the Classic and STL
styles; the inspector following Apply to all, legacy's Center and
Minimize, blocked nudges, the 3D preview, greyed buttons that still say
why; Focus 2D's 80 / 20 split; the rail's indicator side; density.md
§1's sizes over the component sections'.

**Spec conflicts, settled.** AC-C03-01 says the inspector's sections are
closed by default; layout §2 opens Transform. All three start closed, as
AC-C03-01 has it (user decision 2026-10-29; Transform first opened, as §2
and the mock have it).

**Left out unintentionally, found by this review.**

| Item | Spec | Now |
| :--- | :--- | :--- |
| No `entities.shapes.header` (no card header had an id) | C01 ids | Fixed: every card's header is `<card>.header`; `tst_shapes` checks the header's parts |
| No test that edits survive a save -- per voxel type, 2D and 3D, several shapes, the problems that use them | AC-C01-07 "order persists after save/load", AC-C14-02, test plan | Added `TestSaving` (3 cases × 5 voxel types, 3 more); it found no fault |
| This README: reduced motion still deferred, the list's 238 dp height, the palette's place, the "Tool" heading, a shape name's tooltip, the test counts | -- | Brought up to date; the agents' guide too |

**Still open, knowingly.** The rows of *Deferred to the next phase*
(KDE's Alt+click, text size and high contrast, small screens, the
screen-reader pass; the OS pointer in the edit cursors and the STL
style's dimming for every voxel type were done right after, see *P8
decisions*). AC-C08-07's "recolouring the shape in the app" needs no
control: a shape's colour is its position (`btui::pieceColor`), C17 has
none either, and a reorder is the recolour, which the grid follows.

**Added unintentionally.** None found. The ids the QML has beyond the
spec's are parts of a specified component (headings, the colour menu's
items, the Display menu's rows, focus rings) or of a decision listed
above (`entities.editor.tool.area`, `entities.viewport.toolbar.handle`,
`entities.fit.allShapes`).

## Spec review of the Puzzle workspace (2026-11-14)

The Puzzle tab -- C16, C17, C18, and AC-C11-02, AC-C11-04, AC-C15-03 and
AC-DEN-02, which name it -- read against what is built on the third cut:
each acceptance criterion against the code and the tests, the test plan's
T-C16-1 … T-C18-4, and the contract's element ids (overview/06 §10)
against the QML's `objectName`s.

**Every criterion is met**, or changed by a recorded decision (*P10
decisions*, the deferred table). The review found parts of ten left
unchecked by the tests; each has a test since (the Note column).
`Snapshots.doubleClick` (the QML tests' C++ helper) makes a double-click a
TapHandler takes as one: TestCase's own leaves each press a first tap.

| AC | Built | Tested by | Note |
| :--- | :--- | :--- | :--- |
| C16-01 | P-ids by position; labels by double-click, the pencil and Enter (F2 stays Save, as C01); reorder by the grip renumbers; New, Duplicate, Delete as undo steps | `tst_puzzle` (reorder, Enter, the list's keys), `TestPuzzle::problemsAreAddedCopiedAndDeletedAsUndoSteps`, `test_ui_problemlist` | Double-click and pencil: `test_aProblemRenamesByDoubleClickAndByThePencil` (since the review) |
| C16-02 | The Result card's "N voxels · can hold A–B", Change… with every shape, the piece menu's Set as result | `theResultIsNoPiece`, `test_theMenusAct` (opens it), uicore | |
| C16-03 | Fixed tiles (96 x 44, a decision), the stepper always shown, 0 leaves | `test_tilesStepAndLeave`, `countsStepAndLeaveAtZero` | Neighbours: `test_aCountChangeMovesNoOtherTile`, held presses too (since the review) |
| C16-04 | +, double-click and drag add; − at 1, the menu and a drag onto All pieces remove; the drop zone shown while dragging | `test_aChipDraggedInAddsAndATileDraggedOutRemoves`, `test_aLibraryChipAdds`, `test_aChipsMinusTakesOneAway` | The zone is dashed (`DashedFrame`, since the review). Double-click add and the menu's Remove: `test_aDoubleClickAddsAndTheMenuRemoves` (since the review) |
| C16-05 | Chips and Table on the same model; a typed count after a pause | `test_theTableEditsTheSameData`, the field and GroupPicker tests | The chips, scene and summary, and switching back: `test_aTableEditReachesTheChipsTheSceneAndTheSummary` (since the review) |
| C16-06 | The summary's titles, totals and derived holes; the legacy status sentence | `theSummaryAndStatusSayTheTotals`, uicore | The file's hole limit is shown with a Clear (a decision) |
| C16-07 | One selection, from a tile, a library chip, a table row, a 3D copy | `aClickSelectsAPieceAnythingElseNone`, `test_aRowsFieldSelectsItsPiece`, `test_aLibraryChipAdds` | Every view agrees: `test_aSelectionShowsInEveryView` (since the review) |
| C16-08 | Set range for all: Min ≥ 0, Max ≥ 1 and not below Min | `test_setRangeForAllAppliesFromItsDialog`, `test_setRangeTakesWhatIsTypedAtEnter`, uicore | The dialog itself: `test_setRangeRaisesMaxWithMin` (since the review) |
| C17-01, 02 | One stepper; the switch shows Min and Max inside their boxes; min ≤ max; off keeps Max | `aRangeStaysOnShowWhileItsNumbersMeet`, `test_minAndMaxStayInTheirBoxes`, `aCancelledRangeLeavesTheSwitchOff` | |
| C17-03 | Groups as the library has them: several per piece, a count each; the section always shown | `aPieceCanBeInSeveralGroups`, the GroupPicker tests, uicore | Changed on purpose (*P10 decisions*) |
| C17-04 | The matrix, the three presets, rules per problem; no Default row | `theColourMatrixHasNoDefault`, uicore's presets, the keyboard tests | Cells 30 x 24 (a decision) |
| C17-05 | No hole input; the file's limit shown, with a Clear | `theHoleLimitShowsAndClears` | The exception is a decision |
| C18-01 | One object per copy, "k/N", optional copies see-through with dashed outlines and "(optional)" | `theSceneHasAnObjectPerCopy`, `test_ui_puzzlescene` | Optional copies are drawn as the others, captioned "(optional)" (*P10 decisions*, since the review) |
| C18-02 | Each object turns about its own centre; frames stay; pan and zoom move the layout | `framesStayPutWhileTheObjectsTurn`, `panAndZoomMoveTheWholeLayout` | |
| C18-03 | Hover frame, click selects every copy, the result not selectable (a click on it deselects since 2026-11-17) | `aClickSelectsAPieceAnythingElseNone` | The hover frame is dashed: `test_aHoveredCopyIsFramedDashedASelectedOneSolid` (since the review) |
| C18-04 | No Edit button, tool keys, slab, dim or overlays; the Display menu's Show items hidden | `test_theViewportHasNoEditing`, `tst_viewport` (the hint), the command table's `inEntities` | The Display menu: `test_theDisplayMenuHoldsOnlyProjectionAndColour` (since the review) |
| C18-05 | Every voxel type's own geometry, from the Entities meshers | `test_ui_puzzlescene` ("every voxel type and style makes its scene") | Drawn per type: `TestPuzzle::everyVoxelTypeDrawsItsScene`; spheres touch: `test_ui_scenemesh` (since the review) |
| C11-02, 04 | Both Puzzle cards collapse to rails, per workspace | `tst_shell` (the Puzzle cards' columns) | The 960 dp test with both cards collapsed runs in Puzzle too (since the review) |
| C15-03 | The problem and piece kept across a switch: `PuzzleController` holds them | `tst_puzzle` | `test_aWorkspaceSwitchKeepsTheProblemAndThePiece` (since the review) |
| DEN-02 | Three tiles a row, both densities | `test_theCardFollowsTheDensity` | |

**Changed on purpose, not recorded until now.**

| Item | Spec | Now |
| :--- | :--- | :--- |
| Element ids | overview/06 §10 names the mock's ids (`#pz-problems`, `.ut[data-u]`, `.mxc[data-i][data-j]` …), and the implementation guide wants them as `objectName`s | The dotted ids of the Entities tab's form, one for each: `puzzle.problems.list` / `.new`, `puzzle.result` / `puzzle.goal.result.change`, `puzzle.used` with `.tile.<i>` and `.row.<i>`, `puzzle.used.addAll` / `.more`, `puzzle.library.header` / `.chip.<i>`, `puzzle.summary`, `puzzle.piece.rangeSwitch` / `.min` / `.max` / `.group.<g>`, `puzzle.section.groups`, `puzzle.rules.cell.<piece>.<result>` (by colour name, not index) and `.identity` / `.all` / `.clear` |
| The selected piece's fixed count | C17: the label "Copies in the puzzle", a 150 dp stepper, "Fixed count" under it | One line, "Copies, fixed count" ("Not in this puzzle" at 0), beside a 112 dp stepper, as the card's other rows |

**Still open, knowingly.** The deferred rows: see-through voxels' sorting,
the library chip's small buttons, deletes keeping
their solutions for undo, the matrix at many colours and the
scene's one mesh.

**Added unintentionally.** None found. The ids beyond the contract's are
parts of a specified component (the rails, the sections, the menus, the
Set range dialog, the axis names and the cell readout of the matrix) or of
a decision listed above (`puzzle.summary.holeLimit`, `puzzle.dragGhost`).

## QML, keyboard and performance review of the Puzzle workspace (2026-11-15)

A Tab walk through the whole workspace, in both views of the pieces, listed
every control a pointer can use that Tab never reached; the lists' keys
were held through long lists; start-up and each Puzzle action were timed
against the second cut (method and numbers: the performance guide,
"The Puzzle workspace (third cut)").

| Found | Fixed | Test |
| :--- | :--- | :--- |
| The table made only the rows in sight, so Tab left it after the last of them: the rest could not be reached from the keyboard | Tab and Shift+Tab walk every row in order, scrolling each into view | `test_tabReachesEveryRowOfTheTable`, `test_tabGoesThroughARangeRow` |
| ↓ through a long problem list moved the selection out of sight (the view glided after it at 400 px/s, or not at all, and moved under reduced motion) | The list and the rail bring the selected problem into view at once | `test_theSelectedProblemStaysInView` |
| The Puzzle cards were made with the workspace, though the app opens in Entities: start-up +20-46 ms | Left for later (`App.builds`): made a second after start-up, a card at a time over several frames, or at once when Puzzle shows first | `test_thePuzzleCardsAreMadeWhenPuzzleFirstShows`, `test_thePuzzleCardsAreMadeInTheBackground` |
| The hidden view of the pieces (tiles or table), the shut All pieces and the Result list's rows were made, and kept up to date, unseen; a long list was made in one go | The Result list's rows when it first opens; the rest a batch at a time through `App.builds` (`BatchedRows`), the view on screen first; then a piece added or taken away is one tile and one row (`RowsModel::setKeyed`) | `test_aPieceAddedMakesOneTileAndOneRow`, `test_manyPiecesComeInBatches`, `test_aShutLibraryIsMadeInTheBackground`, `test_anOpenedLibraryIsMadeWhileTheQueueHolds`, `test_theResultListIsMadeWhenItFirstOpens`, `TestBuilds` |
| A library chip cut a count of two figures to "…" (S2 ×10) | The count widens the chip | `test_aLongCountWidensTheChip` |
| Every icon button and library chip made its tooltip popup up front | Made on the first hover or keyboard focus, still after the delay | `test_aButtonsTooltipIsMadeWhenFirstWanted` |
| The scene's hidden hover frames (a Canvas each) repainted at every frame of a zoom, a pan or a sliding card | `DashedFrame` paints only while shown | `test_aHiddenDashedFrameDoesNotRepaint` |
| A group list's row read its picker after the picker had gone (a TypeError as table rows were taken down) | Guarded | the warning-free Puzzle tests |

Reached by keys though not Tab stops, as designed: the rows' rename,
duplicate and delete (Enter, Ctrl+D, Del; Alt+↑/↓ move a problem), a tile's and a chip's − and +
(−, +), a stepper's buttons (↑, ↓), the matrix's cells (arrows, Space).

## Spec review of the Solver workspace (2026-11-16)

C19–C21's acceptance criteria and the test plan's T-C19 … T-C21 cases,
read against what is built and the tests that check it. Everything is
built and tested; the explorer drawer, off for #216 (product decision
2026-11-16), came back as the Movements explorer on 2026-12-10.

| Criterion | Built | Tested by |
| :--- | :--- | :--- |
| AC-C19-01 sections, widths, problem switch | yes | `tst_solver` `test_theCardsReplaceThePlaceholders`, the density tests |
| AC-C19-02 radio cards, "Don't keep" | yes | `test_ui_solver` |
| AC-C19-03 options collapsed, "n changed", Level / Moves need disassembly | yes | `tst_solver`, `test_solver`, `test_ui_solver` |
| AC-C19-04 run states, progress, incremental results | yes | `test_solver`, `test_ui_solver` |
| AC-C19-05 explorer enabling, Movements closes | Movements opens on any selected solution, with or without a stored disassembly (2026-12-12); closes while a search runs; no Step | `test_solver` |
| AC-C20-01 list, sort and reverse, keys, scrolling | yes | `test_solver` (sorting), `tst_solver` (keys, `test_aDoubleClickOnARowPlaysIt`) |
| AC-C20-02 slider without a new slider | yes | `tst_solver` `test_theSliderViewScrubsWithoutANewSlider` |
| AC-C20-03 filter and empty state | yes | `test_solver`, `test_ui_solver` |
| AC-C20-04 player fixed height, speeds | yes, floating at the 3D view's bottom centre (2026-12-12) | `test_solver`, the density tests, `tst_solver` `test_theCardsReplaceThePlaceholders` |
| AC-C20-05 Manage, preview, confirmation, Analyse | yes | `tst_solver`, `test_solver` |
| AC-C20-06 piece chips | yes | `tst_solver`, `test_solver` |
| AC-C20-07 one key map, focus kept over the view and through refills | yes | `tst_solver` (the list over the view, `test_theListKeepsTheKeysWhileASolveRefillsIt`; T-C20-8: `test_theSliderAndTheSeekbarTakeTheSameKeys`, `test_theSliderChangesSolutionByTheKeysAndKeepsThem`, `test_aChipTakesEnterAndTheArrows`), `test_solver`, `test_ui_solver` |
| AC-C20-08 heights per density | the player fixed (72 / 60 since it floats); the piece display a section of the left card (2026-12-12) | `tst_solver` `test_theFixedHeightsFollowTheDensity`, `test_theSolverFitsASmallWindow` |
| AC-C21-01 scene at the move, piece states | yes | `test_solver` |
| AC-C21-02 wireframe edges, X-ray | yes, as variable voxels look (*Deviations*) | `test_solver`, `test_ui_solutionscene` |
| AC-C21-03 assembler-state mode | removed with Step (product decision 2026-12-12) | — |
| AC-C21-04 read-only view, toolbar, Display menu | yes | `tst_solver` `test_theViewIsReadOnly` |
| AC-C21-05 docked drawer (250 dp), cards unchanged | the Movements explorer (2026-12-10) in the Solutions card under the list, which folds to two rows while it is open (2026-12-12; a drawer folding the left card before); the left card a rail and the right card's width dragged meanwhile (2026-12-13); Placements removed (2026-12-10) | `tst_solver` `test_movementsOpensUnderTheSolutionsFoldedToTwoRows`, `test_theMovementsTreeWalksAndCloses`, `test_theRightCardsEdgeWidensItWhileMovementsIsOpen`; `test_solver` (the explorer, the tree, the player, the hover); `test_ui_movementtree` |
| AC-C21-06 heavier shapes stay (T-C21-4) | yes, by the disassembler (`movementAnalysator_c::newNode` moves the lighter side) | `test_ui_solver` (a piece that moves stays put once its shape weighs 3, at every step the player shows) |

Journeys J14–J16 and J19 run through these; they are not scripted as a
whole. The macOS gallery references and the Qt 6.11 AOT baseline came
from CI on #216 (2026-11-16).
