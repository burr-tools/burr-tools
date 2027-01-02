# How hard is a puzzle? One number from the movement tree

**Date:** 2026-12-22, decided and built 2026-12-23
**Status:** built as **Rate** in the Movements panel (#250). Left: the check
against burrs of known reputation (§6, D3).

## 1. What it says

> 108 moves, feels like 273

- **The effort** is the number of moves someone would need who sees every
  possible move, leans towards the right one, but does not know which it is.
  With only one way to go at each step it is exactly the move count, at any
  length; every other move offered adds to it, a blind branch or a loop more so
  the longer it is.
- **Feels like** = moves × (1 + log10(effort ÷ moves)). Without a choice it is
  the move count; ten times the effort feels like twice the moves, a hundred
  times like three times. The "1 +" is there because log10(1) is 0.
- Within 10 % of the move count it is not said: "17 moves".
- An assembly that does not come apart, everything searched: "Does not come
  apart. Deepest move 12, feels like 30", the effort to get to that deepest
  position. If the search ended first, or had to skip turns: "No way apart found.
  Deepest move so far 12, feels like 30": there may be one.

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

1. Find the states and the moves between them (§5).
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
   one linear equation per move. No random numbers: the same search always
   gives the same value.

### On made-up puzzles

It answers to each of the three things asked for:

| Puzzle | Moves | Published model | Effort | Feels like |
| :--- | ---: | ---: | ---: | ---: |
| No choice at any step | 10 | 13 | 10 | 10 |
| No choice at any step | 20 | 35 | 20 | 20 |
| No choice at any step | 40 | 100 | 40 | 40 |
| 1 dead end of one move at each step | 20 | 51 | 37 | 25 |
| 4 dead ends of one move at each step | 20 | 99 | 84 | 32 |
| 1 blind branch of 6 moves at each step | 20 | 60 | 98 | 34 |
| A loop of 3 moves at each step | 20 | 73 | 66 | 30 |
| A loop of 8 moves at each step | 20 | 85 | 131 | 36 |
| A loop of 16 moves at each step | 20 | 87 | 235 | 41 |
| A loop of 8 moves at every 4th step | 20 | 49 | 49 | 28 |

(Corrected 2026-12-23: the first version of this table weighed a choice by the
distance of the state it leads to, not by *d(s)* as step 4 says and the example
puzzles were computed.)

The published model hardly tells a loop of 8 from one of 16. The change in step
5 is what makes loop length count.

### On puzzles from `examples/`

What Rate says (test build, one run):

| Puzzle | Moves | Effort | Shown as | States looked at | Time |
| :--- | ---: | ---: | :--- | ---: | ---: |
| AlPackino | 17 | 18 | 17 moves | 70,012 | 8.3 s |
| Prisgon, problem 1 | 28 | 35 | 28 moves | 50,077 | 4.4 s |
| CubeInCage | 16 | 23 | 16 moves, feels like 19 | 20,012 | 0.7 s |
| DraculasDentalDesaster | 37 | 154 | 37 moves, feels like 60 | 70,189 | 4.7 s |
| BigMazeNCubes | 76 | 228 | 76 moves, feels like 112 | 10,053 | 0.4 s |
| Dereks_Dozen | 60 | 619 | 60 moves, feels like 121 | 70,175 | 12.6 s |
| PelikanBurr | 108 | 3,651 | 108 moves, feels like 273 | 60,085 | 6.4 s |

It does not just repeat the move count: Dereks_Dozen, with 60 moves, comes out
above BigMazeNCubes with 76, whose maze offers few choices at a time.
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
- **States beyond the limit.** What a search cut by its limits (§5) misses are
  mostly wrong ways, so the value is as a rule too low; the tooltip says that
  not every position was searched.

## 5. The search

The moves of a state are what Analyze finds, but one Analyze all is not enough.
It stops at 20,000 rows (500,000 since 2026-12-23) for the whole tree, breadth
first and through every removal, and none of the seven puzzles above was finished within that, nor
within 100,000. (Since 2026-12-24 it stops at each group's first removals
instead: §10 of the explorer's design.) DraculasDentalDesaster's later stages then have nothing but the
stored way and rate as 37 instead of 60.

Rate searches each stage by itself, on a worker and a tree of its own (the one
shown keeps its rows, and a pruned one gives the same number):

- **From the stored way outwards**, so that the wrong ways near it come first.
  Without a stored disassembly, breadth first to the nearest removal.
- **In passes over all the stages:** 1,000 states each, so that every stage has
  something, then 10,000, 20,000 and so on.
- **Until** every state is known, another pass changed the result by no more
  than 1 %, or **20 seconds** are over. The time cuts a planner run (turns)
  short too. Which states are looked at then depends on the computer.

The first prototype took 60–100 s for PelikanBurr. That was not the search, as
this document said, but the sweeps that solved the walk's equations; BiCGSTAB
does it in a hundredth of the sweeps.

## 6. Plan

| | Step | State |
| :--- | :--- | :--- |
| D1 | `btui::MoveDifficulty` (`src/uicore/movedifficulty`): the walk on a plain graph, the stages and the passes | Built; `test_ui_movedifficulty` |
| D2 | **Rate** at the right of the tree's buttons, the result below them; its tooltip says which stage is the hardest | Built; `test_solver`, `tst_solver` |
| D3 | Ranking check on ~20 burrs of known reputation, against level and move count. Decides *B* and whether the number earns its place | Open |
| D4 | *If D3 holds:* a column and a sort key in the solutions list for the rated ones | Open |
| D5 | *Later:* ask people how hard they found a puzzle and fit *B* | Open |

D3 before D4 on purpose: a sort key says more than the measure can back until
then.

## 7. Decided (2026-12-23)

| | Question | Decision |
| :--- | :--- | :--- |
| Q1 | The number shown | "X moves, feels like Y", on a log10 scale; not said within 10 % of the moves |
| Q2 | How far the search goes | 10,000 states a stage at a time, 20 seconds in all |
| Q3 | Where | The Movements panel only, for now |
| Q4 | Started by | A button |
| Q5 | Kept in the puzzle file | The result and each stage's numbers, not the tree (80–95 KB for files of 1–2 KB, and found again in a tenth of a second) |
| Q6 | An assembly that does not come apart | "Does not come apart. Deepest move X, feels like Y" |

**In the file**, inside `<solution>`:

```xml
<difficulty apart="true" turns="false">
  <stage moves="98" expected="3617.25" choices="13.08" positions="20000" complete="false"/>
  …
</difficulty>
```

`expected` is the effort; "feels like" is not stored, so its scale can change.
`turns` says whether the pieces could turn: a rating is shown only while that is
still so. A new disassembly drops the rating, and so does other play or bevel
when the pieces could turn -- also the default's, which changes with whether
they may. Undo does not bring it back, and the puzzle then stays unsaved. Only
the version 3 format has it
([2026-11-22-xml-format-v3.md](2026-11-22-xml-format-v3.md) §3.9), so a puzzle
with a rating is saved as version 3, which BurrTools 0.8 does not open.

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
