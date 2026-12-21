# Rotation moves: cheaper distance and pivot search

Branch `feat/rotation-geometry-next`, on top of
`design/2026-12-21-disassembly-move-search.md`. 65-73% of a solve with
`-R fast` went to `squareSignedDistance()`.

User-mode cycles of whole solves (`burrTxt -d -p -t 1`, one run each, tables
included):

| Puzzle | Mode | Before | After | Before / after |
| --- | --- | ---: | ---: | ---: |
| AAA_most_rotations | fast | 21.7 G | 4.1 G | 5.3x |
| PelikanBurr | fast | 126 G | 34 G | 3.7x |
| AlPackino | balanced | 64.7 G | 13.3 G | 4.9x |
| AAA_most_rotations | balanced | 70.1 G | 45.7 G | 1.5x |
| AlPackino | slow | 94.2 G | 55.1 G | 1.7x |
| AAA_most_rotations | slow | 66.7 G | 49.9 G | 1.3x |

## What changed

- **Distance** (`BURRTOOLS_ROT_CLOSED_FORM`): two cubes are as far apart as
  the centre of one is from the sum of both outlines around the other. The
  outlines are symmetric, so for an angle that is a polygon with four kinds of
  edges, and of each kind only the two facing the point matter. Before, all
  corners were built and tested against all edges, up to 128 pairs. PelikanBurr
  58 G with this alone.
- **Pivots** (`BURRTOOLS_ROT_PIVOT_ROWS`): which pieces block which is filled
  in for a row of pivots from the bits of each pair's set.
- Without a switch: a turned cube is looked up by a shift per pivot, the
  search for turns out of the tables' reach ends once it is known that there
  are some, and unions of closures are made one from the other.

## The same up to rounding

Old and new distance differ by less than 2e-15 over 20 million random and
special poses, and in sign only below 4e-16. The exception is deep overlap:
there the old one could understate the depth (1.0 instead of 1.207 for two
unit squares, one turned by 45 degrees about the common centre), as it took
the overlap of the two shadows even when one lay within the other. The solver
uses only the sign there.

The plans were the same for the solves above, and for samples of 31 puzzles
(fast) and 18 each (balanced, slow), of which few reach a turn within the time
limit.

## Andrew Crowell's TICs

His 319 files and 6 of `BTFiles/test_tics`, `-d -R <mode> -m 0.081,0 -t 1`
(solution files with `-x`), 60 s each, 4 at a time; before is before all
disassembly work of `feat/disassembly-next` too:

| Mode | Finished in both | Turns compared | Different | CPU time | Median per file |
| --- | ---: | ---: | ---: | ---: | ---: |
| fast | 311 | 265175 | 0 | 1558 -> 1006 s | 1.7x |
| balanced | 284 | 66424 | 0 | 3421 -> 2623 s | 1.5x |

Of files that ran out of time the part both had printed was compared. The
clock of this machine varies, so single files scatter widely. Three files
timed out with the new version only; run again to the end, two need 6-11%
fewer cycles than before, PackTIC_4 1% more, with the same output.

The four RIPs crashed at exit in balanced mode, before and after: the list of
unfinished table builds was destroyed while the second build, started by the
end of the first, pruned it. Fixed in `rotationtables.cpp`.

## What is left

In fast mode about half of PelikanBurr's rest is building the tables, once per
solve. In balanced and slow mode much less was gained, so what the planner
does there (`rotationposespace.cpp`) is the next candidate; it was not
profiled.
