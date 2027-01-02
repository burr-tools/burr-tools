# burrtools-qt: the Movements explorer

2026-12-10. Placements is removed; this is the plan for the one explorer
that stays. **Sections 2 to 5 are the plan as first written; section 6 says
what was built and wins where they differ, section 7 the status.** Mock: "BurrTools Movements explorer mock" (claude.ai
artifact, private to the owner), drawn in the look of the Sliding and Turns mock.

## 1. What legacy does, and what it lacks

`movementBrowser_c` (`src/gui/movementbrowser.cpp`) is an Fl_Tree beside a 3D
view, rooted at "root" = `disassemblerNode_c(assembly)`:

- **Analyze** runs `movementAnalysator_c::completeFind` on the selected node
  and adds one child per move found. **Analyze more** calls the same callback
  and ignores its level, so it is Analyze again.
- **Add movement** is a dialog of ± axis and piece checkboxes for
  `findMatching`; in the 3D view Shift+click pushes a piece, Ctrl+click pulls
  it, and Alt adds the move even when it collides.
- **Prune tree** drops every child not on the path to the selection, all the
  way up. **Step back** selects the parent.
- Labels read like `x: S1, S2.2`, from per-piece position differences.
- Duplicates are checked among siblings only. There is **no loop detection**:
  a move back to an earlier state is a new node and can be expanded forever.
- Removal moves (|offset| > 10000) are not added, so the tree never splits
  into parts, and nothing marks the stored disassembly.

## 2. What the new one does

From the product request (2026-12-10), with the mock's answers:

| Ask | Behaviour |
|---|---|
| Analyze | All moves from the selected state, one child each; loops become loop rows (below). Idempotent: a second Analyze adds nothing. |
| Analyze all | Breadth-first from the selected state until no state is new, on a worker, with progress (states, loops) and Stop. A node budget (default 20 000) stops it with a note, as a full burr space can be huge. |
| Prune | Keep the path from the selection up to the assembly: every sibling of a path node is dropped, the selection's own subtree is kept, the other part of a separation is never dropped. Undo puts it back (one level). |
| The tree | Rows read `badge · direction amount · piece chips · tail`: `3 · +y 1 · [A] [B]`. Multi-piece moves show one chip per piece; removals say `removes F`. The badge is the move count from the assembly. |
| Loops | A move whose result equals a state already in the tree is a loop row: violet, never expandable, with a `↺ back to move 2` button that selects that state. |
| Separations | A removal is followed by a `Splits into 2 parts` row and one `Part` row per part, each explored on its own; a single-piece part is `done`. |
| Animation | Selecting a node, or Step up / Step down, moves the pieces from the old state to the new one over ~450 ms; off with the Animate check and when the system asks for reduced motion. |
| Highlight | A segmented choice: Ghost others / Wire others / Outline / Off. Ghost and Wire draw the moving pieces solid and the rest translucent or as outlines (the "anti-wireframe"); Outline rings the movers. |
| Solution path | Nodes that match the stored disassembly are orange as soon as they appear, with a meter "Solution path · 4 of 8 moves found". Follow solution makes Step down and Play prefer them. |
| The root | Named after the solution: `Assembly #3`. |

Kept from legacy, decided in step M6: Add movement and Shift/Ctrl-click
push/pull. Dropped: Analyze more.

## 3. Design

### 3.1 uicore: `btui::MovementTree` (new, `src/uicore/movementtree.{h,cpp}`)

Toolkit-free, Catch2-tested `[ui][movements]`.

- **Nodes.** A flat vector of `{ id, parent, kind (root|move|removal|loop|separation|part), pieces, dx/dy/dz or turn, amount, loopTarget, onSolution, analyzed, pruned }`, each owning a ref-counted `disassemblerNode_c *` (`incRefCount` / `decRefCount`), plus `children(id)`.
- **Identity and loops.** `std::unordered_map<hash, std::vector<id>>` over the live non-loop nodes of one part, using `disassemblerNode_c::hash()` and `operator==`. Both are translation-invariant (positions relative to piece 0), which is exactly "the same state". A found move whose node equals an existing one becomes a loop row pointing at it; its own disassembler node is released.
- **Analyze(id).** `movementAnalysator_c(puz, settings).completeFind(node, part pieces, &result)`, as `disassembler_0_c` would call it. A result with `is_piece_removed()` becomes a removal, then a separation with two parts. The parts get new pieces lists and fresh nodes, the same way `disassembler_0_c` splits them.
- **Analyze all.** `analyzeStep(budget)` runs part of a BFS queue and returns progress, so the caller drives it on a worker and can stop between steps. The tree is guarded by one mutex; the UI reads a snapshot (rows) per tick, the same way `SolverController` polls `solveThread_c`.
- **Prune(id).** Marks nodes pruned; `undoPrune()` restores the last set. Pruned nodes leave the hash map, so a later Analyze can find them again.
- **The solution path.** It walks the stored `separation_c` from the assembly: `getState(i)` gives positions for each step; `getRemoved()` and `getLeft()` are the parts. A tree node is on the path when its positions equal the matching `state_c` for its part (compare relative to the part's first piece). Each node is checked once, when it is added, so the meter is cheap.
- **Labels.** `moveLabel(node)` returns the direction and amount from the parent→child position difference, as in legacy, and names pieces by `btui` piece chips (`pieceChips(prob, assembly)`). Rotations (`isRotation()`) read `turns A about +z`.
- **Positions for display.** `positions(id)` returns a `piecePositions_c` (`fixedPositions_c` already wraps a node), and `between(a, b, t)` interpolates for the animation.

### 3.2 Qt

- **`MovementsController`** (new; owned by `SolverController`, which stays the owner of the explorer kind). It exposes:
  - `rows`: a flat `QAbstractListModel` with depth, caret, expanded, kind, badge, label, chips, tail, loopTarget, onSolution and selected roles.
  - `selected`, `canAnalyze`, `busy`, `progress`, `solutionFound` / `solutionTotal`, `highlight`, `animate` and `follow`.
  - Slots `analyze()`, `analyzeAll()`, `stop()`, `prune()`, `undoPrune()`, `stepUp()`, `stepDown()`, `play()`, `select(id)` and `toggle(id)`.

  A flat list with depth roles is used rather than QML `TreeView`, so rows stay a `ListView` with the house delegates and keyboard model.
- **QML.** `MovementsDrawer.qml` in the C21 docked drawer. Contents, as in the mock: the header, the action row, Highlight + Animate + Follow, the meter, the tree and the selected state's sentence. It needs `Accessible.role: TreeItem` rows, `aria-live`-style status through the status line, and to work at compact density.
- **3D.** The solution view shows `MovementTree::positions(selected)` through `SolutionScene::compose`. Highlight maps onto `PieceState` (`Solid`, `Wireframe`, `Hidden` today), overriding the user's per-piece states only while a step is selected:
  - Wire draws the non-movers as `Wireframe`.
  - Ghost needs a partial alpha. `piecePositions_c` already carries one, used at 0 for "has left". Whether the renderer blends values between 0 and 1 is checked first in M5; if it does not, Ghost falls back to Wire.
  - Outline needs a new outline pass; it is dropped if that costs a renderer change. The animation uses a `QVariantAnimation` 0→1 that calls `between()`; it honours `SystemMotion` (reduced motion means jumping).
- **Keys.** A, Shift+A, P, ↑ / ↓ (step up/down), Space (play) go in the command table under a new Help group "Movements". This also closes the missing Solver group noted in the status doc.
- **Tests.**
  - Catch2 for `MovementTree`: loops on a two-piece puzzle, separation and parts, prune and undo, solution path matching on an example with a stored disassembly, and budget and stop.
  - `TestSolver` for the controller.
  - `tst_movements.qml` for the drawer: buttons, loop jump, highlight segments, and that the animation is off under reduced motion.

## 4. Steps

| Step | Scope | Done when |
|---|---|---|
| M1 | `MovementTree` core: nodes, Analyze, loops, labels, positions | Catch2 green on 2- and 6-piece examples |
| M2 | Separations and parts, solution-path matching, prune / undo | Path meter reaches 100 % on a stored disassembly after Analyze all |
| M3 | Analyze all on a worker: budget, stop, progress | Stop within one step; no UI stall above 16 ms in a 20 000-node run |
| M4 | `MovementsController` + drawer QML; the Movements button enables when a solution with a disassembly is selected | QML test drives Analyze → Prune → loop jump |
| M5 | 3D: positions, highlight modes, animation, Play the solution | Animation off under reduced motion; highlight cycles in the view |
| M6 | Decide and, if kept, port Add movement / push-pull clicks | Decision recorded in the README log |
| M7 | Spec C19/C21 and README: the explorer row leaves "deferred"; Help shortcuts | Docs match the code |

## 5. Open questions

1. **Turning disassemblies (#231).** `completeFind` finds rotations when the
   problem allows them. Should the tree show turns in the first cut, or only
   slides? (Proposed: show what the analysator returns; the labels already
   cover `turns`.)
2. **Persistence.** Legacy drops the tree when the window closes. Keep that
   (proposed), or keep the tree per assembly for the session?
3. **Mismatched solutions.** A solution without a stored disassembly: is the
   explorer disabled (today's rule) or open with no path meter?
4. **Budget.** The node budget for Analyze all: default 20 000, set in
   Settings ▸ Solver?
5. **Outline highlight.** Is it worth a renderer pass, or are Ghost and Wire
   enough?

## 6. As built (2026-12-10)

Built from the Sliding and Turns mock's explorer and the product feedback of
2026-12-10. Where it differs from §2–§4:

- **Look.** The solution path is the theme's accent (the primary buttons'
  colour), not orange. A row is the move first, then its pieces
  (`+y 1  ■ A  ■ B`). Tree lines join each row to its parent; a loop has no
  icon of its own (a ↺ read as a turn) and a solid line on the right to
  the state it reaches, faint until the row or its target is hovered or
  selected, with an arrowhead into the target.
- **Prune** keeps every row's column and lines: every child is a column
  right of its parent (2026-12-11; a single child keeping its parent's
  column made a followed path look like siblings, so pruning at its end
  seemed to do nothing). No Undo, and no up/down buttons: the keys walk
  the tree.
- **Deepest** (2026-12-22, Shift+P): see §8.
- **No Highlight segments, Animate or Follow checks.** Hovering a move
  below the selection draws its pieces solid and the rest of its part as
  wireframes. A picked row eases the scene over the move (2 × the collapse
  duration; a jump under reduced motion). The player always leads while
  it plays, and the tree follows its step, adding the path's states and
  expanding the way there; a picked row stops it. Closing Movements
  empties it: it opens again at the assembly alone, the scene still the
  player's, and follows from the player's next move (2026-12-11).
- **Where it is** (product decision 2026-12-12; it was a drawer of its own
  between the left card and the 3D view, which folded the left card): the
  lower part of the Solver's right card. Its button sits between Manage and
  Export STL above the solutions list; opening it folds the list to two rows
  (the Slider view to its title and slider), the selected one kept in view,
  and the tree takes the rest of the card, with a close button. To make the
  room, the player floats at the bottom centre of the 3D view (transparent,
  no frame; above the hint where they would meet), the piece display is the
  left card's last section, and the left card's Advanced section is gone
  with the assembler's Step (`assembler_c::debug_step`, its stepped scene
  and caption).
  While it is open (user feedback 2026-12-13) the left card shows as its
  rail, a session fold that leaves its collapse flag alone, and the right
  card's left edge drags it wider (a line on hover; from its own width to
  what leaves the 3D view 480 dp; kept for the next opening). The player
  stays centred in the 3D view, which takes what the cards leave. The
  player's row: the move at the left, the transport centred, a flat speed
  dropdown at the right whose list opens upward; it no longer moves when
  the hint fades.
- **Analyze all runs on the GUI thread** in 8 ms slices (a zero timer),
  the rows refreshed at most every 150 ms, or four times what the last
  layout of them took; Stop ends it between slices. It opens every state
  it analyzes, so the whole tree shows (2026-12-13: Sher-Lock 42's 20 713
  rows lay out in ~70 ms, -O2). A group that can come out is one removal:
  the analysator's slides of it partway out, one per unit up to ~10 000
  for a free piece, are left out (`setSkipPartialRemovals`, the tree's
  only; merges that make one are dropped by the tree), 2026-12-13.
  The analysator is not thread-safe against the tree's reads, and a slice
  keeps frames under 16 ms, so no worker or mutex.
- **Slides only** (open question 1): the tree searches slides; a stored
  disassembly that turns pieces is not its path (#231). Add movement and
  push/pull clicks (M6) are not ported. The tree is dropped when Movements
  closes or the selection changes (question 2). Movements opens on any
  selected solution (question 3, 2026-12-12): without a stored
  disassembly, or with one that turns, the tree has no path and the meter
  says so; a disassembly analysed or deleted while it is open reopens it
  with or without its path. Off while a search runs, and for a voxel type
  without a disassembler. The budget is fixed (question 4): 20 000, and
  500 000 since 2026-12-23 (§9).
- **Code.** `btui::MovementTree` (`src/uicore/movementtree`, tests
  `test_ui_movementtree.cpp`, `[ui][movements]`), `MovementsController`
  (`App.solver.movements`), `MovementsPanel.qml` in `SolverRightCard.qml`,
  the player `SolverPlayer.qml` in `ViewportCard.qml`. Keys (tree focused):
  ↑/↓, →/← (expand or analyse / collapse or parent), Home/End, Enter (a
  loop: go to its state), A, Shift+A, P; Esc closes. They are claimed
  before the window's shortcuts and listed in Help ▸ Shortcuts under
  "Movements".
- **Big trees** (Sher-Lock 42, a level-42 burr, 2026-12-11: states with
  ten thousand moves, 10,507 loops in a 20,000-node tree):
  - Only the rows shown are built. (Analyze all expanded nothing from
    2026-12-11 to 2026-12-13; it opens the whole tree again, the rows paced
    by what their layout costs.)
  - A state's search runs in pieces of 256 moves (`analyzeNext(finds)`), so
    no slice blocks for a whole state (worst 18 ms, was 1.9 s). Found moves
    are deduplicated by hash (was quadratic). The rows are rebuilt during
    the run only when a shown row changed.
  - Loops' arrows take at most 4 lanes (`MovementTree::maxLanes`). A loop
    without a lane says "back to step N", and its arrow is drawn alone, in
    one extra lane, while it is lit. Building the rows went from 3.3 s
    (10,117 lanes) to 0.01 ms collapsed, 50 ms with all 20,713 rows open.
  - Following the player adds only the path's states, each built from the
    stored move (`addPathStep`), not by analyzing every state on the way
    (step 48 went from 15 s and 180,000 nodes to 0.1 ms and 51).
  - The indent narrows until the deepest column fits, but no more than a
    path of as many rows as show needs (6 px at least). A deeper tree is
    drawn as wide as it is and goes sideways by itself (2026-12-23, review
    of #246: from about 80 moves on the rows were off the card): the rows
    in the middle of the view stay in the middle of the card, wherever it
    is scrolled to or grows (`btui::viewColumn`,
    `MovementsController::viewColumn`). No scroll bar and nothing to drag.
    The selected row stays in sight until the tree is scrolled by hand.
    Where a deep branch ends beside a shallow one the view goes with most
    of its rows.
  - Rows going by under the pointer while the tree scrolls are not hovered:
    each would light its pieces and draw the 3D view again.
  - A row's lines are one item (`MoveLines`, `movelinesitem.cpp`), not a
    Rectangle each, and a row's lines, marker and words sit on one strip, so
    going sideways moves one item per row. Scrolling 20,007 open rows on
    Direct3D (RTX 3080 Ti, 5 rows a frame): 30 ms a frame before, 67 ms at
    worst; 7 ms now, 13 ms at worst.

## 7. Status (2026-12-13)

| Step | State |
|---|---|
| M1 core | Done: `btui::MovementTree`, Analyze, loops, labels, positions |
| M2 parts, path, prune | Done; prune keeps columns, no undo (product feedback) |
| M3 Analyze all | Done on the GUI thread in 8 ms slices, not a worker (see §6); opens the whole tree; partial removals skipped |
| M4 controller and QML | Done: `MovementsController`, `MovementsPanel.qml` in the right card |
| M5 3D | Done without the Highlight segments, Animate and Follow checks (§6): hover shows a move's pieces, a picked row eases the scene, the tree follows the player |
| M6 Add movement, push/pull | Not ported (§6) |
| M7 docs, Help | Done: README, the spec review rows, Help ▸ Shortcuts "Movements" |

In #246 (`feat/qt-movements-explorer`): Placements removed; this plan;
`movementAnalysator_c::setSkipPartialRemovals`, off by default; the explorer
with the right-card layout, the floating player and Step removed; the QML
review's fixes ( the marker through its row's toggle action, plain text and
names, the disabled button's tooltip, Export STL's name, the card edge on
pointer handlers and tokens).

Review of #246 (akoehn, 2026-12-19), fixed 2026-12-21:
- Quitting with Movements open no longer signals a deleted LayoutController.
- The triangular grid's removals along x (2 cells) are the stored ones.
- Only nodes on the stored path hold its steps; the path's move to a state
  found off the path first takes it over, the other becoming the loop
  (decided with the user: the reviewer's proposal). The meter counts what
  is drawn as the path.
- Plurals spelled out; the counts move below when the row is full; a
  button click leaves the keys in the tree; a hovered row that folds away
  is hovered no more; the rows take the Settings' shape colours anew; a
  replaced disassembly opens a tree of its own.
- The path's rows say the player's move number, the others their depth; a
  loop names the move it goes back to (decided with the user).
- 2026-12-23: a removal stored by an older version is known as one (it lies
  30000 a unit away, today's 20000), so the path goes on past it.
  PelikanBurr, AlPackino, CubeInCage and DraculasDentalDesaster are such
  files.

Open, not blocking:
- ~~A click on a row's marker probably selects the row too.~~ It did
  (review of #246, item 8). Decided 2026-12-21: a marker click only opens,
  closes or analyzes; the selection, the scene and the player stay.
- ~~A deep row draws its lines and loop lanes with a Rectangle each.~~ It
  showed (2026-12-23): a row's lines are one item now, section 6.
- The right card's width is the mouse's only (no keys); the README says so.
- Focus inside the tree when the controller closes Movements (a search
  starts, the document changes) goes nowhere.
- Turning disassemblies (#231): the tree searches slides, and the player
  refuses turns; the rotation work comes next, on its own branch.

## 8. Deepest (2026-12-22)

For an assembly with no stored disassembly, or before Analyse: one button
finds the longest way through the tree and prunes to it.

- **The way** has the most moves from the assembly, each to a state new on it:
  a loop leads nowhere new and is not followed. When a removal splits the
  puzzle, both parts' moves add up, as the player takes them. Of ways of the
  same length: one that takes every piece apart, then the stored disassembly's,
  then the first.
- **What stays:** the way's states and every move from them. What was below
  the moves beside the way goes. A loop to a state that went is a move again,
  as with Prune. The end of the way is selected and shown in the scene.
- **A stored disassembly's way is the deepest** (user feedback 2026-12-23):
  Deepest adds it to its end, analyzes its states for the moves beside it, and
  keeps it, whatever else was explored. Before, the deepest way of what
  Analyze all found was taken: 59 of PelikanBurr's 108 moves with 20,000 rows,
  and 109 moves with 250,000 -- in the last split a piece slid once before it
  came out, though it could at once. A longer way than the solution's is such a
  detour, or a dead end. The way ends where the disassembly does: pieces it
  leaves together (a problem's groups) add no moves, though they can move.
- **Without one, and not analyzed yet:** Analyze all runs from the assembly
  first, as far as it goes at first (§10); Stop ends it and leaves the tree as it is,
  unpruned. A tree with moves in it already is taken as it is.
- **How deep is "deep".** Analyze all goes breadth first, so every state sits
  at its least number of moves from the assembly: the deepest way is the one to
  the state farthest from it, not the longest walk one could make. If a state
  was not analyzed (a limit, Stop, Analyze alone, a prune) the note says "of what
  was explored", but for the stored disassembly's way.
- **After a prune** a loop's state may be left only by the long way round. Such
  a move remembers how near the state was (`MoveNode::nearer`): Deepest does
  not go on from it until it is analyzed, and a shorter way found to it takes
  the state over. So Deepest twice, or Analyze all and Deepest again, gives the
  same way.

Code: `btui::MovementTree::deepest()` and `pruneToDeepest()`,
`MovementsController::deepest()`.

**Rate** (2026-12-23) says how hard the assembly is to take apart, "108 moves,
feels like 273", from the moves offered on the way:
[2026-12-22-movements-difficulty.md](2026-12-22-movements-difficulty.md).

## 9. More rows (2026-12-23)

Analyze all stopped at 20,000 rows, which it now reaches in a second or less.
What kept the limit there was the list, not the search: every row was made for
QML up front, with a line for each open state above it. Measured on
PelikanBurr in the core:

| Rows | Search | Lines of all rows | Memory |
| ---: | ---: | ---: | ---: |
| 20,010 | 0.04 s | 0.7 million | 17 MB |
| 160,009 | 0.3 s | 14 million | 104 MB |
| 640,039 | 1.4 s | 61 million | 413 MB |
| 14,000,013 | 29 s | | 7.6 GB |

- **The limit is 500,000 rows**: ~1 s and ~330 MB there. A puzzle whose states
  take longer, one that turns pieces, say, stops after 20 seconds, but not
  before 20,000 rows.
- **"All" is out of reach** for a burr like this: with 14 million rows 85 % of
  the states found were not analyzed yet, more than at one million (81 %).
- **Rows are made as they come into view** (`LazyRowsModel`), and so are their
  lines and arrows (`btui::MoveRows::lines`, `loops`). `MovementTree::rows()`
  only puts them in order: 0.2 s for 500,000.
- **Fewer lines drawn:** a trunk that passes a row is one bar, not two, and the
  columns beside the card are left out.

## 10. Up to the first removals (2026-12-24)

**Analyze all takes each group of pieces to where something first comes off**,
every state that near included, and then the parts the same way. Pressed again
it goes on past that, everywhere, to the limit of §9. The note says which:
"Complete up to the first removal of each group".

Why there, measured on PelikanBurr:

- The 97 moves before the first removal hold 6,314 states. From there each move
  has 3 to 6 times as many as the last: a piece that could come off can be
  almost anywhere. One group of three pieces alone passed 10 million states and
  was still growing.
- What is left out is moving pieces about that could have been taken off, and
  removals that take more moves than the group's nearest one.

Forgetting the states far behind the search was looked at first (user idea). It
is sound: a move leads from a state N moves deep to one N-1, N or N+1 deep, so
two layers are enough to know a loop. But there is little to forget. At move
102, 651,000 of 663,000 states are in the last layers.

The nine example problems with a stored disassembly, without turns:

| Problem | Rows | All of it, with the solution's moves |
| --- | ---: | --- |
| PelikanBurr | 112,552 | yes |
| AlPackino | 206,260 | yes |
| BigMazeNCubes | 5,744 | yes |
| CubeInCage | 225 | yes |
| Dereks_Dozen | 272,656 | yes |
| DraculasDentalDesaster | 268,292 | yes |
| Prisgon, two problems | 13,510 and 7,001 | yes |
| Burr-Glar | 500,000 | no, not with 5 million either |

Before, all nine stopped at 500,000 rows.

- **From a selected state** the same holds. One that lies past its group's
  first removal is searched up to the first removal met below it.
- **Deepest** without a stored disassembly works on what this finds.

Code: `btui::MovementTree::pastRemoval()`, `stoppedAtRemovals()`.
