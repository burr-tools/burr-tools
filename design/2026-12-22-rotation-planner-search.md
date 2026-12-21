# Rotation planner: a cheaper search among the boxes

Branch `feat/rotation-planner-next`, on top of
`design/2026-12-21-rotation-geometry.md`. On the harder TICs in balanced mode
60-70% of the time went to `poseBoxes_c::run()`: after every round of cuts it
searches the cheapest chain of boxes again, from the start, among some
thousand boxes.

User-mode cycles, `burrTxt -d -R balanced -m 0.081,0 -p -t 1`, one run each:

| Puzzle | Before | After | Before / after |
| --- | ---: | ---: | ---: |
| ErraTIC | 125.5 G | 80.5 G | 1.6x |
| 3KingsTIC, solution file (`-x`) | 89.4 G | 57.0 G | 1.6x |
| RIBeye | 93.7 G | 65.9 G | 1.4x |
| NeuroTIC | 18.4 G | 15.4 G | 1.2x |

## What changed (`BURRTOOLS_ROT_BUCKETS`)

- The distance of a box is that of its nearest neighbour plus its own cost.
  Whatever the order boxes are passed in, the distances settle at the same
  values, so a priority queue is not needed: boxes wait in 256 buckets by
  rough distance, and one passed too early is passed again.
- The chain is traced back from the end, always to the nearest neighbour, the
  first by number among equals. That is the one the exact order would have
  come from, so paths are the same to the last bit.
- Distance and cost are kept apart from the boxes, and neighbour lists are
  corrected when a box is cut, not in every search. Without a switch.

The search in exact order stays as the reference: a test compares answers,
rounds, boxes and paths on 90 random scenes, turns and removals.

## Did not help

- Going on from the point where the last search first met a box cut since:
  88-94% of the boxes come after that point.
- A better heap with the compact data alone: 6-9%. The time was in
  mispredicted comparisons, not in memory.
- Not tried: updating only the boxes whose distance changes. 35-66% keep
  theirs from one round to the next, so it could save at most that much of the
  search, now some 40% of the time.

## Checked

On Andrew Crowell's TICs the plans were the same as before in 108 files in
balanced (34851 turns compared, CPU time of the files finished in both 948 ->
741 s) and 27 in slow (697 turns, only 12 finished in 40 s, 155 -> 146 s). Of
files that ran out of time the part both had printed was compared.
