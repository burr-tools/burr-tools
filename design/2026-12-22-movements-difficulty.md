# How hard is a puzzle? One number from the movement tree

**Date:** 2026-12-22
**Status:** a proposal with a prototype's numbers; nothing of it is in the
app. §7 lists what has to be decided first.

## 1. The proposal

**Difficulty = the number of moves someone would need who sees every possible
move, leans towards the right one, but does not know which it is.** It is
computed from the puzzle's states and the moves between them, and shown beside
the move count:

> 108 moves · difficulty 3,900 (36 × its moves)

- With only one way to go at each step it is exactly the move count (×1.0), at
  any length: high-level but trivial to follow.
- Every other move offered at a step adds to it, a blind branch or a loop more
  so the longer it is.

The factor (difficulty ÷ moves) answers "how much is there to get lost in"; the
number itself also has the length in it.

## 2. What others use

There is **no standard single number** for burrs.

| Measure | What it counts | What it misses |
| :--- | :--- | :--- |
| Level, "18.1.2" (every burr catalogue and BurrTools itself) | Moves to the first piece out, then to each next one | Choices. Collectors say themselves that level is not difficulty |
| Coffin's difficulty index [2] | Total moves ÷ number of solutions | Choices, and it is about assembling |
| Size of the state space | All states | Hardly related to how long people take (correlation −0.11 for Sokoban) |

Sliding-block and Sokoban research has measured people:

| Predicts how long people take (Pearson / Spearman) | Rush Hour | Sokoban | Replacement puzzle |
| :--- | ---: | ---: | ---: |
| Shortest solution | 0.77 / 0.90 | 0.19 / 0.41 | 0.28 / 0.21 |
| A model that wanders through the states, leaning to the goal [1] | 0.75 / 0.90 | 0.39 / 0.61 | 0.57 / 0.49 |

The model is the closest published thing to the measure asked for: it is
driven by the choices at each step, dead ends and loops, and gives one number.
Read the Rush Hour column too: there the plain move count did just as well. A
burr's moves can be taken back, as Rush Hour's can, so the gain over the move
count is likely but not shown.

A newer family measures the bits needed to tell someone the solution, one
choice at a time (MUSE/ReMUSE [3]). It sees the width of each step but not the
loops: a wrong branch of one move and one of fifty cost the same. I know those
papers from abstracts and excerpts only.

## 3. The measure

A **stage** runs from one state to the next piece or group coming out. A
puzzle's difficulty is the sum over the stages of its disassembly; after a
split, both parts count.

Within a stage:

1. Find the states and the moves between them, breadth first from the stage's
   start.
2. *d(s)* is the fewest moves from state *s* to a removal.
3. At each state the choices are the moves offered, slides of the same pieces
   the same way counted as one choice (a person sees one choice, not three
   distances).
4. A choice leading to state *t* has the weight *d(s)*, plus *B* = 25 if *t* is
   nearer the removal. So far from the goal the solver wanders, close to it the
   way out is seen. This is the published model, with its *B*.
5. **Changed from the model:** the move just made is not taken back unless it
   is the only one. Without this a puzzle with no choices scores ×1.4 at 10
   moves and ×2.7 at 40, which is the "trivial to follow" case that should
   score nothing.
6. The difficulty is the expected number of moves of that walk, from solving
   one linear equation per move by iteration. No random numbers: the same
   puzzle always gives the same value.

### On made-up puzzles

It answers to each of the three things asked for:

| Puzzle | Moves | Published model | Proposed | Factor |
| :--- | ---: | ---: | ---: | ---: |
| No choice at any step | 10 | 14 | 10 | ×1.0 |
| No choice at any step | 20 | 37 | 20 | ×1.0 |
| No choice at any step | 40 | 108 | 40 | ×1.0 |
| 1 dead end of one move at each step | 20 | 57 | 40 | ×2.0 |
| 4 dead ends of one move at each step | 20 | 114 | 96 | ×4.8 |
| 1 blind branch of 6 moves at each step | 20 | 70 | 112 | ×5.6 |
| A loop of 3 moves at each step | 20 | 83 | 74 | ×3.7 |
| A loop of 8 moves at each step | 20 | 100 | 151 | ×7.5 |
| A loop of 16 moves at each step | 20 | 102 | 273 | ×13.6 |
| A loop of 8 moves at every 4th step | 20 | 55 | 54 | ×2.7 |

The published model hardly tells a loop of 8 from one of 16. The change in step
5 is what makes loop length count.

### On puzzles from `examples/`

The prototype, along the stored disassembly:

| Puzzle | Moves | Published model | Proposed | Factor | States looked at |
| :--- | ---: | ---: | ---: | ---: | ---: |
| AlPackino | 17 | 19 | 18 | ×1.1 | 21,012 |
| Prisgon, problem 1 | 28 | 38 | 35 | ×1.3 | 15,077 |
| Prisgon, problem 2 | 23 | 32 | 29 | ×1.3 | 15,049 |
| CubeInCage | 16 | 25 | 23 | ×1.4 | 6,012 |
| BigMazeNCubes | 76 | 312 | 228 | ×3.0 | 3,053 |
| DraculasDentalDesaster | 37 | 143 | 153 | ×4.1 | 21,189 |
| Dereks_Dozen | 60 | 670 | 618 | ×10.3 | 21,175 |
| PelikanBurr | 108 | 4,337 | 3,867 | ×35.8 | 30,085 |

(At most 3,000 states a stage, PelikanBurr 10,000; most puzzles had stages cut
there, so the values are first readings. A part whose pieces may stay together
is no stage.)

It does not just repeat the move count: Dereks_Dozen, with 60 moves, comes out
well above BigMazeNCubes with 76, whose maze offers few choices at a time.
Whether people agree is not known; that is step D3.

## 4. What it does not say

- **Taking apart only.** Putting a burr together, for many people the harder
  half, needs the assemblies tried, not the movement tree.
- **Not calibrated.** *B* and the walk come from Sokoban and similar puzzles,
  nobody has timed people on burrs with it. It should rank puzzles of one kind
  sensibly; "600 is twice as hard as 300" is not claimed.
- **Nothing about hands or eyes:** hidden pieces, tight fits, tricks, turns,
  coordinated moves the tree does not search.
- **One way of many.** It follows one disassembly. Another first piece out may
  be easier; step 2 takes the nearest removal, whichever it is, but the next
  stage starts from the stored one.
- **States beyond the limit.** A stage is cut at a number of states (§5). What
  is missing are mostly wrong ways, so its value is as a rule too low, and it
  is marked.

## 5. Cost

A state's moves are what `Analyze` finds, so the time goes into finding states:

- At 3,000 states a stage: from under a second to about 40 s for a puzzle in
  the prototype, but high-level burrs reach no removal within that.
- At 10,000: PelikanBurr 60–100 s.
- At 30,000: over 100 s, and its whole tree was not finished at 300,000.

So: in the background, with progress and Stop, never by itself for a whole list
of solutions. A stage that is cut before a removal is found can still be scored
along the stored disassembly, whose states are always known; it is then shown
as "at least". The explorer's own tree is not reused as it is: it stops at
20,000 states in all, breadth first, which seldom gets past a burr's first
stage.

## 6. Plan

| | Step | Done when |
| :--- | :--- | :--- |
| D1 | `btui::MoveDifficulty` in `src/uicore`: takes an assembly and its disassembly, returns per stage *moves, states, choices per step, difficulty, cut or not*. Runs in slices with stop and progress, like `MovementTree`'s Analyze all | Catch2: the made-up puzzles of §3 to the digit (the walk on a plain graph is a function of its own); an example's value is the same in every run; Stop ends within one state |
| D2 | On a worker in `MovementsController`: **Rate** beside Deepest, result beside the panel's move count; its tooltip gives each stage's moves, choices per step and difficulty | Qt test: rate, stop, close while rating |
| D3 | Ranking check on ~20 burrs of known reputation, against level and move count. Decides *B* and whether the number earns its place | A table in this document |
| D4 | *If D3 holds:* kept with the solution while the app runs, a column and a sort key in the solutions list for the rated ones | List test; the file format is untouched |
| D5 | *Later:* ask people how hard they found a puzzle and fit *B* | |

D1 and D2 are one PR. D3 before D4 on purpose: a sort key says more than the
measure can back until then.

## 7. To decide

| | Question | Proposed |
| :--- | :--- | :--- |
| Q1 | The number shown: expected moves, or a 1–10 scale? | Expected moves with the factor. A scale needs D3's calibration |
| Q2 | How many states a stage may take | 10,000 states, "at least" when cut |
| Q3 | Where: the Movements panel only, or the solutions list too? | The panel first (D2), the list after D3 |
| Q4 | Started by a button, or after every Analyse? | A button; it takes seconds to minutes |
| Q5 | Kept in the puzzle file? | No: it can be computed again, and the format is shared |
| Q6 | An assembly that never comes apart | "Does not come apart" and no number |

## Sources

1. P. Jarušek, R. Pelánek: *What Determines Difficulty of Transport Puzzles?*,
   FLAIRS 2011, and [*Difficulty Rating of Sokoban
   Puzzle*](https://www.fi.muni.cz/~xpelanek/publications/stairs2010-final.pdf),
   STAIRS 2010. Read; the correlations in §2 are theirs, the table's from the
   first, the state space's from the second.
2. S. Coffin: [*The Puzzling World of Polyhedral
   Dissections*](https://www.johnrausch.com/PuzzlingWorld/contents.htm). The
   index is quoted from secondary sources.
3. [*Entropy as a Measure of Puzzle
   Difficulty*](https://ojs.aaai.org/index.php/AIIDE/article/view/27499), AIIDE
   2023, and its successor [*Generalized Entropy and Solution Information for
   Measuring Puzzle
   Difficulty*](https://ojs.aaai.org/index.php/AIIDE/article/view/31872).
   Abstracts and excerpts only.
