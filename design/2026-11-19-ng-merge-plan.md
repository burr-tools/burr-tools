# Taking in BurrTools NG's mathematics

BurrTools NG is Andreas Röver's rewrite of BurrTools (<https://gitlab.com/roever/burrtools>; "NG" below, studied at commit `fdae7951`). NG is discontinued, and what its solver and its grids do better comes into this repository. This note is for reviewers of the pull requests that do it: what is built, why it is built that way, and in which PR to find it. It describes the code as it is after the last PR, so at the first PRs most of it is still to come; "PR n" says where each part arrives.

Read section 1 and the table in section 3 first, then the section your PR names. Two companions:

- [`2026-11-20-core-api.md`](2026-11-20-core-api.md): the interface of the solver and how to call it (from PR 7).
- `2026-11-22-xml-format-v3.md`: the file format (with PR 13).

## 1. What was agreed

On 2026-11-19, between the maintainers here and Andreas Röver:

1. NG's mathematical foundations go into BurrTools, and NG is discontinued.
2. The solver does no input or output of its own.
3. Dancing Cells is part of the solver.
4. NG's grid system comes in where it makes sense.
5. The boundary between the solver and the programs around it is redesigned.
6. A program that wants to survive a crash pauses the solver, saves its state and resumes. The solver writes nothing itself.

NG's code may be used under the GPL v3 or later. A file with NG code names its origin in its header and is GPL v3 or later; `COPYRIGHT` says what that means for the whole program.

What each part is made of:

| Part | What it is now | From | PR |
| --- | --- | --- | --- |
| Problem model | Pieces with a minimum and a maximum count, required and optional result cells; one assembler for all of it | NG | 1 |
| Exact cover | The bit-parallel engine where the matrix fits it, Dancing Cells for the rest; dancing links is gone | BurrTools; Knuth's algorithm, as in NG | 1 |
| Symmetry breaking | Also with piece ranges | NG's rule | 1 |
| Duplicates | Rotated and mirrored copies of an assembly always count once | NG | 1 |
| Grids | Cubes, spheres and cylinders have code of their own, every other grid is data | NG's model beside BurrTools' cubes | 2, 3, 9, 12 |
| Movement rules | Derived from the shapes of the cells, so the rhombic, tetra-octa, hexagonal and Cairo grids come apart too | NG | 3 |
| Disassembler, task pool, rotation moves | As before; PR 16 adds turns about an axis | BurrTools | |
| Solver interface | A problem goes in as a value, results come out of a bounded queue | new | 6 to 8 |
| Spheres | Turns computed for each shape | new | 14 |
| Cylinders | A new grid | new | 16, 17 |

Not taken from NG: its SQLite documents, its ImGui front end, Lua, grid descriptions in files, its disassembler (5 to 20 times slower on the puzzles measured) and its way to split the search between threads.

## 2. Rules the work follows

1. **Results do not change.** The numbers of assemblies and solutions stay what they were. Where they do change, it is on purpose and said so: pieces that sit half a cube diagonal away on the rhombic grid (6.4), and sphere pieces with gaps (5.8).
2. **A new engine or rule starts as an option** (`solverConfig_t`, a `BURRTOOLS_` variable) and becomes the default after a comparison over the puzzle collection.
3. **Ported code stays comparable.** The two porting commits of PR 2 can be diffed against NG. Every change to NG's behaviour is in a later commit and marked `BurrTools:` in the code.
4. **Formats that were in a release stay readable.** Formats that never were in one change freely (`llm_docs/compatibility.md`).
5. **Python can do what the GUIs do.** What is not presentation is in the library or in `src/uicore`, not in widget code.

**How results are checked**

- `bench/merge-checks/corpus_check.py` runs burrTxt over a collection of 520 problems (`examples/` and a collection that is not in the repository) with two or three settings each and compares the counts: the engines against each other, the symmetry breaker on and off, a native grid against its description. A `MISMATCH` or `ERROR` is a bug, a `TIMEOUT` a problem over the limit of 15 s.
- The collection's counts are also compared with those from before a change, which finds errors that all settings share.
- `bench/ng-crosscheck/` runs NG's solver on our files.
- `bench/merge-checks/sphere_bruteforce.py` counts sphere assemblies without any of the solver's code. `test_cylinder.cpp` has counters of the same kind for cylinders.
- `just test-regression` compares burrTxt and burrTxt2 with BurrTools 0.7.1.
- The thread sanitizer runs on the tests of the engines, the pool and the session. `spec/` has TLA+ models of the pool and the session.

Timings below are from a laptop and single runs unless they say otherwise: good for factors of two, not for percentages.

## 3. The pull requests

Branches `solver-merge/<number>-<name>`, each on the one before. They are merged by rebasing, so every commit builds. No release is made in between, so a PR may leave a gap that a later one closes.

| PR | Branch | Content | Sections | Steps |
| --- | --- | --- | --- | --- |
| 1 (#226) | `1-one-assembler` | Dancing Cells, one assembler with two engines, the symmetry breaker for ranges, duplicates always removed; this note and the check tools | 7.1 | 1.1 to 1.10, B1 |
| 2 (#227) | `2-ng-port` | NG's transformations, symmetry groups and grid registration, as ported, then the fixes. Nothing calls it yet | 6.2 | G1, G2 |
| | `base` | Not for review: #236 and #216 merged in, because later PRs build on them | | |
| 3 | `3-described-grids` | NG's grids as grid types: assembly, disassembly, STL | 6.1, 6.3 | G3, G4, C6 |
| 4 | `4-sphere-check` | Guard tests for straight sphere pieces, the brute force counter | 5.8 | |
| 5 | `5-solver-perf` | Cached cells in the movement cache, identical columns merged | 6.3 | |
| 6 | `6-solver-input` | `solverSpec_t`, `shape_c`, progress within a task | 4.3, 5.2, 5.3 | B3, B6 |
| 7 | `7-solver-session` | Results in no particular order; `solverSession_c` and its TLA+ model | 4.4 to 4.7 | B4 |
| 8 | `8-session-front-ends` | Every program on the session, `solveThread_c` removed | 4.4 | B5 |
| 9 | `9-rhombic-tetraocta` | Rhombic and tetra-octa puzzles on NG's grids | 6.4 | C1 |
| 10 | `10-fltk-ng-editor` | The layers of a 2D editor, the FLTK editor on them | 5.6 | C2 |
| 11 | `11-one-format` | FLTK on NG's grids: the tool tab, rhombic and tetra-octa read onto NG's grids, FLTK's native editors for them removed | 5.6, 6.4 | C2 |
| 12 | `12-qt-ng-grids` | The Qt editor for NG's grids; triangular prisms on NG's grid, the native prism grid removed | 5.6, 6.3 | C2, C3 |
| 13 | `13-file-format` | The v3 file format | 5.7 | E |
| 14 | `14-sphere-turns` | The turns of each sphere shape, wider transformation numbers | 5.8 | C4 |
| 15 | `15-python-parity` | Python with any grid, stored results and STL export | 4.8 | B7 |
| 16 | `16-cylinders` | Cylindrical puzzles in the library | 5.9 | D1, C5 |
| 17 | `17-cylinders-gui` | Cylindrical puzzles in both GUIs | 5.9 | C5 |

Merge order: 1 and 2, then #236 with the PRs it builds on (#232 to #234) and #216, then 3 to 17.

**Step names.** Code comments, commits and the check tools call the steps by short names. Those that are not in the table: G0 is the check of NG's grid model before the port (7.2), 3.1 the movement cache for any number of directions (PR 3), 3.3 a patch that speeds up NG's own disassembler, kept as a record in `bench/ng-crosscheck/`.

## 4. The solver and the programs around it

The engines used to read `problem_c`, the document, and `solveThread_c` wrote the results into it from the solver's threads. Every program had its own way of driving them. Now:

```
document (puzzle_c, problem_c)
   │ makeSolverSpec()             ▲ problemCollector_c: limits, sorting, storing
   ▼                              │
solverSpec_t ──► solverSession_c ──► queue of solverResult_t
                    │ assembler, disassembler pool
```

### 4.1 What the engines depend on

No engine includes `problem.h`, `puzzle.h` or the XML code. Still to do: `assembly_c`, `separation_c` and `gridType_c` write themselves as XML for the files of versions 1 and 2.

### 4.2 Aims

- The solver gets a description of the problem that can not change and hands out results it no longer owns.
- It can be used without a document, for example in a test.
- It can be paused, its state saved, and continued, without losing or repeating a result.

### 4.3 The problem as a value (PR 6)

`solverSpec_t` (`src/lib/solver/solverspec.h`) has copies of the shapes, the pieces with their ranges and groups, the result, the colour rules and the limit on holes. The engines share it as `std::shared_ptr<const solverSpec_t>`. An edit of the document during a search can not reach the solver.

Its functions are named as those of `problem_c` were and answer the same. So the commit that moves the engines over changes types and not logic. How many solutions to keep and in which order is not in it: that is the program's matter.

### 4.4 The session (PR 7, programs in PR 8)

`solverSession_c` (`src/lib/solver/solversession.h`) starts, pauses, resumes and aborts a search. `pause()` keeps the matrix and the caches, `resume()` goes on with them. `state()` is allowed only while paused. The calls, the states and what each call promises are in [`2026-11-20-core-api.md`](2026-11-20-core-api.md).

Around it, on the side of the document: `problemSolve_c` (where a search starts from, what is written back) and `problemCollector_c` (limits, sorting, what is kept). The GUIs, burrTxt2 and Python's `solve(store=True)` use them; burrTxt and Python's plain `solve()` take results straight from the queue.

### 4.5 Results

The program takes results from a bounded queue, on its own thread, with `pop()`, `popFor()` or `drain()`. The alternative was callbacks from the solver's threads; then every program would have to get the locking right. With a queue it is in one place, and a slow reader slows the solver down instead of filling the memory.

### 4.6 A saved search

`resumeData_t` has the engine's state as text that only the engine understands, and the assemblies that were found but not taken apart yet. It is only promised to work with the same version, problem and options. `assembler_1` writes a fingerprint of the matrix with the state and refuses any other. A state that can not be used makes `start()` return false before any thread starts.

### 4.7 Order and threads

Results come in no particular order. With several threads that was so before; the part of the pool that sorted them again is removed (PR 7). What is promised is the set of results, for any number of threads, either engine, and over any pauses. `seq` numbers them without gaps.

While the search runs, a full queue makes the solver wait. During a pause the limit is lifted, so that the threads can finish what they have in hand even if nobody reads.

### 4.8 Python (PR 15)

`Puzzle(grid)` makes a puzzle on any grid the GUIs offer. `solve(store=True)` puts the results into the problem, with burrTxt2's rules for pausing and continuing. Shapes and stored solutions can be exported to STL; the rules for that moved from the FLTK dialog to `src/lib/stlsolution.h`, which FLTK, Qt and Python use.

One change for existing scripts: changing a shape now removes the stored results of the problems that use it, as in the GUIs.

## 5. Grids, shapes and placements

A shape used to be a box of voxels in coordinates of the grid's own, and everything outside the library read them. Most positions of such a box can be unused (rhombic: 24 of 216 are cells), and each grid needed its own editor. The aim is that nothing outside the library depends on how a grid stores its shapes.

`voxel_c`, the box, is still there and still what the documents, the meshes and the movement analysis work on. `shape_c` is beside it, for the solver. Replacing `voxel_c` altogether was considered and put aside: it saves no memory and little code, and some 140 files use it.

### 5.1 A grid

A grid has:

- **cells** of one or more kinds;
- **translations** that take every cell to a cell of the same kind;
- **turns**, and mirrored ones, which take cells to cells together with the translations;
- **movements**, with the cells that have to be free for one step.

A **placement** is a turn and a translation. The rest (neighbours, symmetries) follows from these.

### 5.2 A cell (PR 6)

A cell is `(n, k)`: `n` says which copy of the lattice's unit cell, `k` which of the cells in it. NG calls the unit cell the *epiped*. The cell's position is `base[k] + L·n`, with `L` the lattice. Every `(n, k)` is a cell, and a translation only changes `n`.

### 5.3 A shape (PR 6)

`shape_c` (`src/lib/solver/shape.h`) is a sorted list of cells with their state (filled or variable) and colour. It can be turned, moved to a normal position and compared. The assembler looks for placements with it, which made preparing the matrix on prisms about 1.3 times as fast.

### 5.4 An assembly

An assembly is a placement for each piece. Two are the same if a turn or a mirror image of the result takes one to the other; a mirrored piece may be replaced by the piece that is its mirror image. NG has only this rule. The options to keep the copies are gone (PR 1): `keep_mirror=` and `keep_rotations=` in Python, `-m` and `-r` in burrTxt2, the switches in FLTK. Passing them is an error.

### 5.5 Drawing and STL

For the grids that are data, the mesh, the bevels and the STL file come from the cells' polyhedra through the Minkowski mesher (PR 3).

### 5.6 Editing (PRs 10 to 12, 17)

`btui::LayerModel` (`src/uicore/layermodel.h`) answers what a 2D editor has to know about a grid: which cells a layer has, their outlines, which cell is at a point, what a mirror takes a cell to. FLTK and Qt draw from it.

On the triangular and hexagonal prisms the layers of a box are slanted, because NG's third coordinate does not point straight up. Some mirror images are then outside the box; the status line says so.

### 5.7 Files (PR 13)

The v3 format has the grid's name, cells as `(n, k)`, and placements as a named turn (or a quaternion) and a translation. It is written where the v2 format can not hold the puzzle: hexagonal and Cairo prisms and the other grids of NG, cylinders, turns in a disassembly, sphere turns outside the old list. Everything else is still written as v2. A v3 file is wrapped in a v2 file that tells an older BurrTools to update.

PR 13 replaces the version 3 body that #236 writes.

### 5.8 The grids, and why spheres are special

| Grid | Cells per unit cell | Turns, without mirrored ones | Movements | Code |
| --- | --- | --- | --- | --- |
| Cubes | 1 | 24 | 6 slides, and turns (rotation moves) | own, the fast one |
| Triangular prisms | 2 | 12 | 4 axes | data |
| Hexagonal prisms | 1 | 12 | 4 axes | data |
| Cairo prisms | 4 | 8 | 3 axes | data |
| Rhombic tetrahedra | 24 | 24 | 13 axes | data |
| Octahedral tetrahedra | 10 | 24 | 9 axes | data |
| Spheres | 1 | per shape | none | own |
| Cylinders | sectors × rings | 2 for each sector | along the axis, about it, out sideways | own |

**Spheres (PR 14).** The spheres are on the points with x + y + z even. BurrTools had a fixed list of 120 turns. Only 24 of them are symmetries of the packing; the others work for some shapes, for example a 60° turn of a piece that lies in a hexagonal layer.

The list is complete for pieces whose spheres touch. For pieces with gaps it is not: two spheres at a distance of (5,5,0) also fit at (7,1,0), and no list is long enough for every distance. This is also why spheres do not fit NG's model, which needs all turns of a grid in advance. But each single shape has finitely many:

1. Take the two shortest differences between spheres, `a` and `b`, that are not parallel.
2. List the packing vectors `a′` and `b′` that have the same lengths and the same angle.
3. Each such pair gives one rotation. Keep it if every sphere ends on the packing.

A straight piece can be turned about its own line without changing, so it gets one turn for each direction it can point in.

In the code:

- `sphereShapeTurns()` does this in exact arithmetic. A turn is an integer quaternion, with a flag for mirrored.
- The grid has a list of turns: the 120 old ones, the same mirrored, and then whatever the pieces of a problem add (`gridType_c::registerSphereTurn`). Transformation numbers grow from 8 to 16 bits for that.
- `sphereProblem_c` computes the symmetries of the result, finds the pieces that are each other's mirror image, and compares assemblies sphere by sphere.
- A shape is turned about one of its spheres. About the origin of the coordinates a turn can miss the packing, depending on where the shape is in its box.

Pieces whose spheres touch get exactly the turns they had. Puzzles with gaps in their pieces can have more assemblies than before.

### 5.9 Cylinders (PRs 16 and 17)

For puzzles like a cup with a post in the middle, filled with segments of rings. A piece can be lifted, turned about the axis, turned upside down, and pushed out sideways where the wall has an opening.

The number of sectors and the radii of the rings belong to the puzzle. A cell is (sector, ring, layer); the ring of a cell never changes.

- **Assembling: a turn about the axis is a turn.** A cup without an opening looks the same after any such turn, and only one of those assemblies should be found. The symmetry breaker and the duplicate check work with turns, so the turns about the axis have to be among them. Only the axis has translations.
- **Taking apart: the angle is a coordinate** that comes back after a full circle. A node of the search stores it as a number from 0 to N−1, so nodes are compared as before.
- **Movements have a kind** (`movementKind_e`): *slide*, as on every other grid; *turn*, which never takes a piece out; *exit*, a straight push sideways after which the piece is gone. There are exits in 2N directions, through the middles of the sectors and along their borders. What is in the way follows exactly from the radii (`cylinderSweeps_c`).
- **In a stored disassembly** the angle goes on counting past a full circle, so that the animation turns the right way. A piece that left sideways has 20000 + the number of its exit as y.
- **In the editors** a shape is shown as the disc of one layer and as the unrolled wall of one ring.

The other grids are not affected: the printed disassemblies of the 492 problems of the collection that finish in 15 s are the same, and eight puzzles with much disassembly take 0.99 to 1.05 times as long.

Not done: screw movements (helical puzzles), bevels in the STL files of cylinders.

## 6. Grids as data

### 6.1 The approach (PR 3)

NG describes a grid by a lattice, the positions of the cells in one unit cell, a convex polyhedron for each, and the directions of movement. Neighbours, valid turns, symmetries and what blocks a movement are computed from that. The code is in `src/lib/latticegrid/`, with NG's names.

It is used through the classes that every grid has: `voxel_lattice_c`, `symmetries_lattice_c` and `movementCache_lattice_c` derive from `voxel_c`, `symmetries_c` and `movementCache_c`. Assembler, disassembler and 3D views did not have to change.

Rejected: a class, tables and a movement cache written by hand for each new grid, and replacing our cubes by NG's model, which would lose the fast code that almost all puzzles use.

It works because of one property, checked on all six grids before the port: for each turn, the translations that complete it to a symmetry of the grid differ only by lattice vectors. So each turn has one fixed shift, and shapes are compared up to a lattice translation.

### 6.2 NG's code (PR 2)

- **Registering a grid** checks the polyhedra, builds the table from a coordinate to its cell, and finds the neighbours.
- **Symmetries of a grid:** of 60 fixed transformations (the groups of the cube and of the hexagonal prism, with mirrors) it keeps those that take the grid to itself.
- **Symmetry groups:** 136 sets of these transformations that are closed, listed when the program starts.
- **Movement checks:** the cell's polyhedron, shrunk to 0.99, is swept one step and tested for collisions with every cell near it.

The six grids are in `griddescriptions.cpp`. NG has no movements for hexagonal and Cairo prisms; those are ours.

### 6.3 How it is connected

- Each grid is a value of `gridType_c::gridType`. `GT_LEGACY_TRIANGULAR_PRISM`, `GT_RHOMBIC` and `GT_TETRA_OCTA` are the old grids, which are read from files and converted. `GT_DESCRIBED_BRICKS` exists for comparisons with the native cubes only.
- `latticeGridInfo_c` is built once for each grid: our numbers for its turns, their products, NG's groups as our bit sets, neighbours and drawing data.
- `movementCache_lattice_c` steps the cells along a direction and looks at NG's check cells. It keeps the filled cells of each shape (PR 5).
- The matrix is wide because one rhombic dodecahedron is 192 cells (384 on NG's grid), which are always covered together. Columns that are covered by exactly the same placements are merged before the search (`BURRTOOLS_MERGE_COLUMNS`, PR 5): a large rhombic puzzle takes 0.87 s instead of 4.83 s.

**Known weak points.** The movement checks come from a test in floating point. On cubes and triangular prisms they are exactly the old rules. Finding the neighbours over edges and corners has a "can go wrong" remark by NG's author; the solver uses only neighbours over faces.

### 6.4 Rhombic and tetra-octa (PR 9)

- Tetra-octa cells are the same as NG's octahedral tetrahedra, with the same translations. Nothing changes but the code behind them.
- One of our rhombic voxels is two of NG's tetrahedra. NG's lattice has one more translation, half a cube diagonal. The old grid could not put a piece there, though a real one fits. So **a rhombic puzzle can have more assemblies than before**.
- Old files are converted when they are read, with their saved assemblies. They are written with NG's grid. `burrTxt --native-grids` solves on the old grid, for comparisons.

Both grids could not be taken apart before, now they can.

Both GUIs keep the native rhombic and tetra-octa grids at first: FLTK moves to NG's in PR 11, the Qt GUI in PR 12. A limit on holes is converted with the cells.

Triangular prisms went the same way (PR 12), with saved assemblies and disassemblies. NG's grid was within 5% of the old one in every phase, so the old code is removed.

## 7. Measurements

### 7.1 The assembler (PR 1)

The first comparison with NG gave the credit for NG's lead on puzzles with piece ranges to Dancing Cells. Counting nodes showed that it was the symmetry breaker: NG visited 1.09 million nodes on Lomino 11x11, BurrTools 4.3 million, because it switched the breaker off as soon as any piece had a range. With NG's rule both search the same tree, and the bit-parallel engine is the fastest:

| One thread | Bit-parallel | Dancing Cells | NG's Dancing Cells | Dancing links (removed) |
| --- | --- | --- | --- | --- |
| Lomino 11x11 | 3.3 s | 6.5 s | 6.2 s | 12.7 s |
| Lomino 12x12 | 11.5 s | 22.3 s | 22.9 s | 47.8 s |
| SolidSix | 0.45 s | 2.0 s | 3.5 s | 5.7 s |

So Dancing Cells takes the problems that the bit-parallel engine can not: more than 32,768 columns, more memory than its budget, variable cells together with ranges. No other rule for choosing the engine was worth having: with threads, Dancing Cells is the faster one on 1 of the 22 problems over 0.3 s.

`assembler_0`, for puzzles without equal pieces, could go once `assembler_1` was as fast: LogisTIC, with 7.9 million assemblies, takes 2.14 s, where `assembler_0` took 2.53 s.

**Settings.** `BURRTOOLS_RANGE_SYMBREAK=0` and `BURRTOOLS_MERGE_COLUMNS=0` switch those two steps off. `BURRTOOLS_BITPARALLEL=0` takes Dancing Cells for everything. `BURRTOOLS_SPLIT_BREADTH_FIRST` and `BURRTOOLS_SPLIT_ORDER` belonged to `assembler_0`; setting one is an error that says so.

### 7.2 The grids (PRs 2, 3 and 9)

- Before the port (G0): on all six grids each transformation has no valid shift or exactly one, up to lattice vectors. On a box of 18³ positions our tetra-octa cells are NG's, and each of our rhombic voxels is exactly two of NG's cells.
- Cubes and prisms solved as data give the native counts of assemblies and solutions over the collection.
- Rhombic and tetra-octa solutions agree with NG: HexSticks 33 assemblies and 2 solutions, AugmentedSecondStellation 2 and 1, FourPieceTetrahedron 1 and 1. Of 14 such problems in the collection 9 agree, one has no result in either program, and the rest are section 8's first question.
- Hexagonal and Cairo counts can not be compared with NG. They are checked with regions that are tiled by two-cell pieces, whose number of tilings is known from graph theory.

## 8. Open questions

For Andreas Röver:

1. On PiecesOfEight NG finds twice as many assemblies as BurrTools (86, 24, 40, 24, 11, 7 against 43, 12, 20, 12, 6, 4). The native grid gives our counts too, and mirrored copies do not explain it.
2. On CubeInCage NG finds no solution where BurrTools finds one, with native cubes and with cubes as data.

Left for later:

- the XML code for versions 1 and 2 out of `assembly_c`, `separation_c` and `gridType_c`;
- v3 files without the v2 wrapper;
- the chapters of the user guide about keeping mirrored and rotated solutions;
- upright layers for triangular and hexagonal prisms in the editors.
