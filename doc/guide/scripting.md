---
title: "Scripting with Python"
nav_order: 7
---

# Scripting with Python {#ChScripting}


Beyond the GUI and the `burrTxt` command-line solvers, BURRTOOLS can be
driven from Python. Building from source produces a `burrtools` extension
module that builds shapes and problems, solves them, and streams solutions
with on-the-fly disassembly:

```bash
PYTHONPATH=build python3
```

```python
import burrtools
puzzle = burrtools.load("examples/PelikanBurr.xmpuzzle")
for sol in puzzle.problems[0].solve(disassemble=True):
    print(sol.solution_number, sol.level, sol.moves_text)
```

For cube puzzles that need turns, pass `rotation_moves=True`; the play and
bevel of the pieces (see [Rotation Moves](#ChRotationMoves)) are the
problem's `rotation_model`, saved with the puzzle:

```python
prob = puzzle.problems[0]
prob.rotation_model = (0.0126, 0.032)   # play, bevel; None for the defaults
for sol in prob.solve(disassemble=True, rotation_moves=True):
    print(sol.moves_text)
```

Puzzles can also be created entirely in memory and saved as `.xmpuzzle`
files. See "Python Wrapper" in `BUILD.md` in the source tree and the
runnable examples in `example_scripts/` for the full interface.
