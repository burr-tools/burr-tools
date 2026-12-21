# Disassembly: a cheaper move search

Branch `feat/disassembly-next`, on top of
`design/2026-12-21-exact-cover-follow-up.md`. Release builds, one thread, same
machine (i7-1185G7).

Over the puzzle collection, with a limit of 2 s each, assembling took 4.7 s and
assembling with disassembly 15.1 s, so most of the time is spent here.

User-mode cycles of `burrTxt -d -p`, one run each (assembling included):

| Puzzle | Before | After | Before / after |
| --- | ---: | ---: | ---: |
| booburr | 57.3 G | 30.7 G | 1.9x |
| elephant burr | 7.22 G | 4.22 G | 1.7x |
| Burrly Sane for Professionals | 4.62 G | 2.27 G | 2.0x |
| Tippy | 3.26 G | 3.03 G | 1.1x |
| detonator | 2.45 G | 1.66 G | 1.5x |
| Supernova | 2.11 G | 1.09 G | 1.9x |
| BottomLine | 1.45 G | 0.72 G | 2.0x |
| hippo burr | 1.21 G | 0.84 G | 1.4x |
| Hog Wild 2 | 1.19 G | 0.74 G | 1.6x |
| kangaroo | 1.07 G | 0.90 G | 1.2x |
| jail burrd | 0.89 G | 0.44 G | 2.0x |

The 411 puzzles that finish within 2 s took 26.4 s of CPU time before and
16.6 s after (old and new in turn, but the clock of this machine varies).

## What changed

- **Pair distances** (`BURRTOOLS_PAIR_REUSE`): only the pairs that stand
  differently than in the state analysed before are looked up, whichever state
  that was. 2-24% fewer cycles.
- **Groups by bit masks** (`BURRTOOLS_GROUP_MASKS`, `movegroups.h`): which
  pieces move together by a step follows from the raw distances: flooding over
  the gaps smaller than the step reaches the same pieces as the closure would
  give. The closure is gone, and a node is made only for a new candidate. The
  cylinder grid and more than 64 pieces still go the old way.
- **Known states** (`BURRTOOLS_SKIP_KNOWN_STATES`): the node hash is linear in
  the coordinates, so the hash after a slide follows from the one before it. A
  slide to a state in the closed lists gets no node. 4-15% fewer cycles.

## Checked

Old and new printed the same plans, in the same order:

- 433 puzzles without rotation moves, 2 s each. For puzzles that ran out of
  time, the part both had printed was compared.
- The 15 solvable puzzles on other grids (rhombic, tetra-octa, prisms) that
  finish in 15 s, also without vector code and without the known states.
- 58 puzzles with `-R fast`, 20 s each. Only 12 of them have turns in the part
  compared, so for turns `test_move_search.cpp` is the stronger check: it
  compares the moves of single states.

## Not faster

With `-R fast` 65-73% of the time goes to `squareSignedDistance()` in the
rotation geometry, which this does not touch. That is the next thing to look
at for rotation moves.
