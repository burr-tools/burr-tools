#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationtables.h"
#include "lib/solution.h"
#include "lib/voxel.h"
#include "tools/xml.h"
#include "uicore/puzzlehistory.h"

#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace bttest;

/* problem_c's configuration surface: the colour-placement constraints, the
   part-group table, the piece-count ranges and the hole limit. #63 covered
   the parts/result/solution-list side of problem_c; this covers the
   settings an assembler reads before it runs, which #63 deliberately left
   alone.

   All of it is plain bookkeeping -- no solver runs anywhere in this file. */

namespace {

std::unique_ptr<puzzle_c> makePuzzle(gridType_c::gridType t = gridType_c::GT_BRICKS) {
  return std::make_unique<puzzle_c>(std::make_unique<gridType_c>(t));
}

/** a puzzle with `numShapes` cube shapes sized 1x1x1, 2x2x2, ... and one
    empty problem. Sizes differ so a shape can be identified by getX(). */
struct Fixture {
  std::unique_ptr<puzzle_c> puzzle;
  problem_c * problem;
};

Fixture makeFixture(unsigned int numShapes) {
  Fixture f;
  f.puzzle = makePuzzle();
  for (unsigned int i = 1; i <= numShapes; i++)
    f.puzzle->addShape(i, i, i);
  f.problem = f.puzzle->getProblem(f.puzzle->addProblem());
  return f;
}

} // namespace

/* ------------------------------------------------------------------ */
/* colour placement constraints                                        */
/* ------------------------------------------------------------------ */

TEST_CASE("problem: with no colours defined every placement is allowed", "[problem][colour]") {
  Fixture f = makeFixture(1);

  REQUIRE(f.puzzle->colorNumber() == 0);

  /* A puzzle that does not use colours must not have its assembler
     constrained by an empty constraint set.

     This case cannot, however, distinguish WHICH rule delivers that.
     placementAllowed's early return on colorNumber() == 0 is unobservable
     through the public API: its two bt_asserts require both arguments to be
     <= colorNumber(), so with no colours the only pair that may legally be
     passed is (0, 0) -- and (0, 0) is allowed anyway by the `pc == 0 ||
     res == 0` rule one line further down, which the colour-0 case below
     pins directly. Delete the early return and this assertion still holds.

     Recorded rather than papered over: an earlier comment here claimed the
     pair was "DISALLOWED under the allow-list rule", which is the opposite
     of what the next case asserts. The honest statement is that the early
     return is redundant with the colour-0 rule for every input reachable
     from outside the class. */
  REQUIRE(f.problem->placementAllowed(0, 0));
}

TEST_CASE("problem: once colours exist the constraint set is an allow-list -- a pair is refused "
          "until it is allowed", "[problem][colour]") {
  Fixture f = makeFixture(1);

  f.puzzle->addColor(255, 0, 0);   // colour id 1
  f.puzzle->addColor(0, 255, 0);   // colour id 2

  /* nothing has been allowed yet, so a piece of colour 1 may not go into a
     result cell of colour 2. This is the direction that matters: the set
     starts empty and membership GRANTS permission, so a reader who assumes
     it is a deny-list has it exactly backwards. */
  REQUIRE_FALSE(f.problem->placementAllowed(1, 2));

  f.problem->allowPlacement(1, 2);
  REQUIRE(f.problem->placementAllowed(1, 2));

  f.problem->disallowPlacement(1, 2);
  REQUIRE_FALSE(f.problem->placementAllowed(1, 2));
}

TEST_CASE("problem: a colour constraint is directional -- allowing one way does not allow the other",
          "[problem][colour]") {
  Fixture f = makeFixture(1);

  f.puzzle->addColor(255, 0, 0);
  f.puzzle->addColor(0, 255, 0);

  f.problem->allowPlacement(1, 2);

  REQUIRE(f.problem->placementAllowed(1, 2));

  /* the key is (pc-1) << 16 | (res-1), so the pair is ordered. Were the two
     arguments ever swapped at a call site -- or the key made symmetric --
     this is what would catch it. */
  REQUIRE_FALSE(f.problem->placementAllowed(2, 1));
}

TEST_CASE("problem: colour 0 is always placeable and cannot be constrained", "[problem][colour]") {
  Fixture f = makeFixture(1);

  f.puzzle->addColor(255, 0, 0);

  /* colour 0 means "no colour". allowPlacement and disallowPlacement return
     early when either argument is 0, and placementAllowed short-circuits to
     true, so the neutral colour can never be locked out. */
  REQUIRE(f.problem->placementAllowed(0, 1));
  REQUIRE(f.problem->placementAllowed(1, 0));

  f.problem->disallowPlacement(0, 1);
  f.problem->disallowPlacement(1, 0);

  REQUIRE(f.problem->placementAllowed(0, 1));
  REQUIRE(f.problem->placementAllowed(1, 0));
}

TEST_CASE("problem: allowPlacement involving colour 0 grants no real colour pair a permission",
          "[problem][colour]") {
  Fixture f = makeFixture(1);

  f.puzzle->addColor(255, 0, 0);
  f.puzzle->addColor(0, 255, 0);

  /* allowPlacement returns early when either argument is 0, before the
     insert. What that must not do is leak a permission onto a real colour
     pair, so the assertions below name real pairs and require them still
     refused.

     Be precise about what this can and cannot catch, because the obvious
     reading is wrong. Deleting the early return entirely does NOT fail this
     case, and no test using the public API could. The key is
     (pc-1) << 16 | (res-1) on unsigned ints, so a fall-through with pc == 0
     computes (0u-1) << 16 == 0xFFFF0000 -- and reaching that key from a
     query needs pc == 65537, which placementAllowed's own
     bt_assert(pc <= colorNumber()) forbids long before any realistic puzzle.
     The stray entry is unreachable rather than harmful, and asserting
     otherwise would be asserting something untrue.

     What this DOES catch is colour 0 being folded into a real colour
     instead of skipped -- rewriting the guard as `if (pc == 0) pc = 1;`,
     the plausible way someone "fixes" colour-0 handling, lands a live
     permission on pair (1,1) and turns the first assertion red. Verified by
     making exactly that edit. */
  f.problem->allowPlacement(0, 1);
  f.problem->allowPlacement(1, 0);

  REQUIRE_FALSE(f.problem->placementAllowed(1, 1));
  REQUIRE_FALSE(f.problem->placementAllowed(1, 2));
  REQUIRE_FALSE(f.problem->placementAllowed(2, 1));
}

TEST_CASE("problem: disallowPlacement of a pair that was never allowed is a no-op", "[problem][colour]") {
  Fixture f = makeFixture(1);

  f.puzzle->addColor(255, 0, 0);
  f.puzzle->addColor(0, 255, 0);

  f.problem->allowPlacement(1, 2);

  /* erase-if-present: the find() miss branch. Removing an absent pair must
     leave the pair that IS present alone -- the assertion that makes this
     more than a crash test. */
  f.problem->disallowPlacement(2, 1);

  REQUIRE(f.problem->placementAllowed(1, 2));
}

/* ------------------------------------------------------------------ */
/* part groups                                                         */
/* ------------------------------------------------------------------ */

TEST_CASE("problem: setPartGroup records a group and its count against a part", "[problem][group]") {
  Fixture f = makeFixture(2);

  f.problem->setShapeMaximum(0, 1);
  REQUIRE(f.problem->getNumberOfParts() == 1);

  REQUIRE(f.problem->getNumberOfPartGroups(0) == 0);

  f.problem->setPartGroup(0, 3, 2);

  REQUIRE(f.problem->getNumberOfPartGroups(0) == 1);
  REQUIRE(f.problem->getPartGroupId(0, 0) == 3);
  REQUIRE(f.problem->getPartGroupCount(0, 0) == 2);
}

TEST_CASE("problem: setPartGroup on a group already present updates its count instead of adding "
          "a second entry", "[problem][group]") {
  Fixture f = makeFixture(2);

  f.problem->setShapeMaximum(0, 1);
  f.problem->setPartGroup(0, 3, 2);
  f.problem->setPartGroup(0, 3, 5);

  /* the count changed and the entry did NOT duplicate. Asserting both is
     the point: checking only the count would pass against an implementation
     that appended a second (3, 5) entry and happened to read the newer one
     first. */
  REQUIRE(f.problem->getNumberOfPartGroups(0) == 1);
  REQUIRE(f.problem->getPartGroupId(0, 0) == 3);
  REQUIRE(f.problem->getPartGroupCount(0, 0) == 5);
}

TEST_CASE("problem: setPartGroup with a count of zero removes the group", "[problem][group]") {
  Fixture f = makeFixture(2);

  f.problem->setShapeMaximum(0, 1);
  f.problem->setPartGroup(0, 3, 2);
  f.problem->setPartGroup(0, 7, 1);
  REQUIRE(f.problem->getNumberOfPartGroups(0) == 2);

  f.problem->setPartGroup(0, 3, 0);

  /* group 3 is gone and group 7 survived the erase -- which is what rules
     out an erase at the wrong index */
  REQUIRE(f.problem->getNumberOfPartGroups(0) == 1);
  REQUIRE(f.problem->getPartGroupId(0, 0) == 7);
  REQUIRE(f.problem->getPartGroupCount(0, 0) == 1);
}

TEST_CASE("problem: group id 0 and count 0 both register nothing", "[problem][group]") {
  Fixture f = makeFixture(2);

  f.problem->setShapeMaximum(0, 1);

  /* group 0 means "belongs to no group" and is not storable; a count of 0
     means no instances and is equally pointless. The add is guarded on
     `groupId && count`, so both are dropped. */
  f.problem->setPartGroup(0, 0, 5);
  f.problem->setPartGroup(0, 4, 0);

  REQUIRE(f.problem->getNumberOfPartGroups(0) == 0);
}

TEST_CASE("problem: group counts follow the number of copies", "[problem][group]") {
  Fixture f = makeFixture(2);

  f.problem->setShapeMaximum(0, 4);
  f.problem->setPartGroup(0, 1, 4);   // every copy
  f.problem->setPartGroup(0, 2, 3);   // not every copy

  SECTION("more copies: a group of all of them grows, a limit stays") {
    f.problem->setShapeMaximum(0, 6);
    CHECK(f.problem->getPartGroupCount(0, 0) == 6);
    CHECK(f.problem->getPartGroupCount(0, 1) == 3);
  }

  SECTION("a minimum above the maximum raises both") {
    f.problem->setShapeMinimum(0, 6);
    CHECK(f.problem->getShapeMaximum(0) == 6);
    CHECK(f.problem->getPartGroupCount(0, 0) == 6);
    CHECK(f.problem->getPartGroupCount(0, 1) == 3);
  }

  SECTION("fewer copies: no group has more places than copies") {
    f.problem->setShapeMaximum(0, 2);
    CHECK(f.problem->getPartGroupCount(0, 0) == 2);
    CHECK(f.problem->getPartGroupCount(0, 1) == 2);
  }

  SECTION("the same maximum changes nothing") {
    f.problem->setShapeMaximum(0, 4);
    CHECK(f.problem->getPartGroupCount(0, 0) == 4);
    CHECK(f.problem->getPartGroupCount(0, 1) == 3);
  }
}

/* ------------------------------------------------------------------ */
/* piece count ranges                                                  */
/* ------------------------------------------------------------------ */

TEST_CASE("problem: getPartMinimum/getPartMaximum index by part -- not by shape", "[problem][parts]") {
  Fixture f = makeFixture(4);

  /* use shapes 2 and 3, leaving 0 and 1 unused, so a part index and a shape
     id can never be confused for one another by coincidence */
  f.problem->setShapeMinimum(2, 1);
  f.problem->setShapeMaximum(2, 3);
  f.problem->setShapeMinimum(3, 2);
  f.problem->setShapeMaximum(3, 2);

  REQUIRE(f.problem->getNumberOfParts() == 2);

  /* parts are in the order they were first mentioned, so part 0 is shape 2 */
  REQUIRE(f.problem->getShapeIdOfPart(0) == 2);
  REQUIRE(f.problem->getPartMinimum(0) == 1);
  REQUIRE(f.problem->getPartMaximum(0) == 3);

  REQUIRE(f.problem->getShapeIdOfPart(1) == 3);
  REQUIRE(f.problem->getPartMinimum(1) == 2);
  REQUIRE(f.problem->getPartMaximum(1) == 2);

  /* and the shape-indexed readers agree, addressed the other way round */
  REQUIRE(f.problem->getShapeMinimum(2) == 1);
  REQUIRE(f.problem->getShapeMaximum(2) == 3);

  /* an unused shape reports 0 rather than asserting */
  REQUIRE(f.problem->getShapeMinimum(0) == 0);
  REQUIRE(f.problem->getShapeMaximum(0) == 0);
}

TEST_CASE("problem: raising the minimum above the maximum drags the maximum up with it",
          "[problem][parts]") {
  Fixture f = makeFixture(2);

  f.problem->setShapeMaximum(0, 2);
  REQUIRE(f.problem->getPartMaximum(0) == 2);

  /* setShapeMinimum re-enters setShapeMaximum when min would exceed max, so
     the range stays well-formed rather than inverting */
  f.problem->setShapeMinimum(0, 5);

  REQUIRE(f.problem->getPartMinimum(0) == 5);
  REQUIRE(f.problem->getPartMaximum(0) == 5);
}

TEST_CASE("problem: setShapeMaximum of zero drops the part entirely", "[problem][parts]") {
  Fixture f = makeFixture(3);

  f.problem->setShapeMaximum(0, 1);
  f.problem->setShapeMaximum(1, 1);
  REQUIRE(f.problem->getNumberOfParts() == 2);

  f.problem->setShapeMaximum(0, 0);

  /* the part is gone and the OTHER part survived -- and still names its own
     shape, which is what catches an erase that shifted the wrong element */
  REQUIRE(f.problem->getNumberOfParts() == 1);
  REQUIRE(f.problem->getShapeIdOfPart(0) == 1);
  REQUIRE_FALSE(f.problem->usesShape(0));
  REQUIRE(f.problem->usesShape(1));
}

/* ------------------------------------------------------------------ */
/* hole limit                                                          */
/* ------------------------------------------------------------------ */

TEST_CASE("problem: the hole limit is undefined until set and can be invalidated again",
          "[problem][holes]") {
  Fixture f = makeFixture(1);

  REQUIRE_FALSE(f.problem->maxHolesDefined());

  f.problem->setMaxHoles(7);
  REQUIRE(f.problem->maxHolesDefined());
  REQUIRE(f.problem->getMaxHoles() == 7);

  /* zero is a meaningful limit -- "no holes at all" -- and must not be
     confused with "no limit". 0xFFFFFFFF is the sentinel, not 0. */
  f.problem->setMaxHoles(0);
  REQUIRE(f.problem->maxHolesDefined());
  REQUIRE(f.problem->getMaxHoles() == 0);

  f.problem->setMaxHolesInvalid();
  REQUIRE_FALSE(f.problem->maxHolesDefined());
}

#ifndef NDEBUG
TEST_CASE("problem: reading an undefined hole limit asserts rather than returning the sentinel",
          "[problem][holes]") {
  Fixture f = makeFixture(1);

  /* getMaxHoles() asserts maxHolesDefined(). Guarded for NDEBUG because
     bt_assert compiles to ((void)0) in a release build, where this would
     return 0xFFFFFFFF instead of throwing. */
  REQUIRE_THROWS_AS(f.problem->getMaxHoles(), assert_exception);
}
#endif

/* ------------------------------------------------------------------ */
/* the assembler slot                                                  */
/* ------------------------------------------------------------------ */

TEST_CASE("problem: a fresh problem holds no assembler", "[problem][assembler]") {
  Fixture f = makeFixture(1);

  REQUIRE(f.problem->getAssembler() == nullptr);

  /* and the const overload agrees -- it is a separate function body */
  const problem_c & cp = *f.problem;
  REQUIRE(cp.getAssembler() == nullptr);

  /* Then give it one and read it back through the const overload, because
     nullptr is exactly what a broken body would return: asserting only the
     empty answer, here and everywhere else in the suite, is satisfied by
     `return nullptr;`. The non-const overload is pinned against a real
     pointer elsewhere; this one was not pinned at all. */
  assembler_c * raw = nullptr;
  {
    auto assm = std::make_unique<assembler_1_c>(*f.problem, bttest::settings());
    raw = assm.get();
    f.problem->setAssembler(std::move(assm));
  }

  REQUIRE(raw != nullptr);
  REQUIRE(cp.getAssembler() == raw);
  REQUIRE(cp.getAssembler() == f.problem->getAssembler());
}

/* ------------------------------------------------------------------ */
/* parts and saved solutions move together                             */
/* ------------------------------------------------------------------ */

namespace {

/* A problem carrying real solutions, without running a solver.

   addSolution asserts solveState == SS_SOLVING, and the only way into that
   state is setAssembler() on a problem with no saved assembler blob
   (problem.cpp: the else branch). So the fixture attaches a genuine
   assembler_1_c -- it is never asked to assemble anything -- and then hands
   the problem assemblies built by hand.

   The result is a 1x3 bar and the pieces are unit cubes, so any placement
   triple is structurally plausible; nothing here depends on the assemblies
   being solutions the assembler would actually have found, only on
   problem_c storing and re-indexing them correctly. */
struct SolvingFixture {
  std::unique_ptr<puzzle_c> puzzle;
  problem_c * problem;
  unsigned int shapeA, shapeB, result;
};

SolvingFixture makeSolvingFixture(unsigned int maxA, unsigned int maxB) {
  SolvingFixture f;
  f.puzzle = makePuzzle();
  const gridType_c & gt = *f.puzzle->getGridType();

  f.shapeA = f.puzzle->addShape(fromLayers(gt, {{"#"}}));
  f.shapeB = f.puzzle->addShape(fromLayers(gt, {{"##"}}));
  f.result = f.puzzle->addShape(fromLayers(gt, {{"####"}}));

  f.problem = f.puzzle->getProblem(f.puzzle->addProblem());
  f.problem->setResultId(f.result);
  f.problem->setShapeMaximum(f.shapeA, maxA);
  f.problem->setShapeMaximum(f.shapeB, maxB);

  f.problem->setAssembler(std::make_unique<assembler_1_c>(*f.problem, bttest::settings()));

  return f;
}

/** an assembly whose piece i sits at x == xs[i]; a negative entry means the
    piece is not placed. Ownership passes to problem_c::addSolution. */
assembly_c * assemblyAtX(const gridType_c & gt, std::initializer_list<int> xs) {
  assembly_c * a = new assembly_c(&gt);
  for (int x : xs) {
    if (x < 0) a->addNonPlacement();
    else       a->addPlacement(0, x, 0, 0);
  }
  return a;
}

} // namespace

TEST_CASE("problem: exchangeParts swaps two adjacent parts and permutes every saved solution's "
          "placements to match", "[problem][parts][solutions]") {
  /* part 0 is one piece of shape A; part 1 is two pieces of shape B. Piece
     numbering is therefore 0 -> A, 1 and 2 -> B. */
  SolvingFixture f = makeSolvingFixture(1, 2);
  const gridType_c & gt = *f.puzzle->getGridType();

  REQUIRE(f.problem->getNumberOfParts() == 2);
  REQUIRE(f.problem->getNumberOfPieces() == 3);

  /* distinct x per piece, so the permutation is readable off the result
     rather than inferred */
  f.problem->addSolution(assemblyAtX(gt, {10, 11, 12}));

  f.problem->exchangeParts(0, 1);

  /* the parts swapped: part 0 is now shape B with maximum 2 */
  REQUIRE(f.problem->getShapeIdOfPart(0) == f.shapeB);
  REQUIRE(f.problem->getPartMaximum(0) == 2);
  REQUIRE(f.problem->getShapeIdOfPart(1) == f.shapeA);
  REQUIRE(f.problem->getPartMaximum(1) == 1);

  /* Piece numbering follows the parts list, so the pieces must be permuted
     to match or every saved solution silently starts describing different
     shapes. Piece slots are now 0 and 1 -> B, 2 -> A, so the placements
     that were at 1 and 2 must have moved to 0 and 1, and the one at 0 to 2.

     Asserting the exact permutation rather than "the multiset is
     unchanged": a no-op would preserve the multiset, and a no-op is
     precisely the bug worth catching here. */
  REQUIRE(f.problem->getNumberOfSavedSolutions() == 1);
  const assembly_c * a = f.problem->getSavedSolution(0)->getAssembly();

  REQUIRE(a->placementCount() == 3);
  REQUIRE(a->getX(0) == 11);
  REQUIRE(a->getX(1) == 12);
  REQUIRE(a->getX(2) == 10);
}

TEST_CASE("problem: exchangeParts with both indices the same changes nothing",
          "[problem][parts][solutions]") {
  SolvingFixture f = makeSolvingFixture(1, 2);
  const gridType_c & gt = *f.puzzle->getGridType();

  f.problem->addSolution(assemblyAtX(gt, {10, 11, 12}));

  f.problem->exchangeParts(1, 1);

  REQUIRE(f.problem->getShapeIdOfPart(0) == f.shapeA);
  REQUIRE(f.problem->getShapeIdOfPart(1) == f.shapeB);

  const assembly_c * a = f.problem->getSavedSolution(0)->getAssembly();
  REQUIRE(a->getX(0) == 10);
  REQUIRE(a->getX(1) == 11);
  REQUIRE(a->getX(2) == 12);
}

TEST_CASE("problem: raising a part's maximum inserts unplaced piece slots into saved solutions "
          "rather than discarding them", "[problem][parts][solutions]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  const gridType_c & gt = *f.puzzle->getGridType();

  REQUIRE(f.problem->getNumberOfPieces() == 2);
  f.problem->addSolution(assemblyAtX(gt, {10, 11}));

  /* part 0 (shape A) grows from one piece to three. The two new slots are
     inserted straight after the existing A piece, so the B piece that was
     at index 1 must move to index 3. */
  f.problem->setShapeMaximum(f.shapeA, 3);

  REQUIRE(f.problem->getNumberOfPieces() == 4);
  REQUIRE(f.problem->getNumberOfSavedSolutions() == 1);

  const assembly_c * a = f.problem->getSavedSolution(0)->getAssembly();
  REQUIRE(a->placementCount() == 4);

  REQUIRE(a->isPlaced(0));
  REQUIRE(a->getX(0) == 10);
  REQUIRE_FALSE(a->isPlaced(1));
  REQUIRE_FALSE(a->isPlaced(2));
  REQUIRE(a->isPlaced(3));
  REQUIRE(a->getX(3) == 11);
}

TEST_CASE("problem: lowering a part's maximum drops the solutions that used the pieces being "
          "removed and trims the ones that did not", "[problem][parts][solutions]") {
  SolvingFixture f = makeSolvingFixture(2, 1);
  const gridType_c & gt = *f.puzzle->getGridType();

  /* pieces 0 and 1 are shape A, piece 2 is shape B */
  REQUIRE(f.problem->getNumberOfPieces() == 3);

  /* a solution that uses BOTH A pieces -- it cannot survive A dropping to a
     maximum of one */
  f.problem->addSolution(assemblyAtX(gt, {10, 11, 12}));

  /* a solution that leaves the second A piece unplaced -- it can survive,
     with that slot trimmed away */
  f.problem->addSolution(assemblyAtX(gt, {20, -1, 22}));

  REQUIRE(f.problem->getNumberOfSavedSolutions() == 2);

  f.problem->setShapeMaximum(f.shapeA, 1);

  /* exactly one survivor, and it is the second one -- checking the count
     alone would pass against an implementation that deleted the wrong one */
  REQUIRE(f.problem->getNumberOfPieces() == 2);
  REQUIRE(f.problem->getNumberOfSavedSolutions() == 1);

  const assembly_c * a = f.problem->getSavedSolution(0)->getAssembly();
  REQUIRE(a->placementCount() == 2);
  REQUIRE(a->getX(0) == 20);
  REQUIRE(a->getX(1) == 22);
}

TEST_CASE("problem: raising a part's minimum drops the saved solutions that place too few of it",
          "[problem][parts][solutions]") {
  SolvingFixture f = makeSolvingFixture(2, 1);
  const gridType_c & gt = *f.puzzle->getGridType();

  /* places both A pieces: meets a minimum of 2 */
  f.problem->addSolution(assemblyAtX(gt, {10, 11, 12}));
  /* places only the first: does not */
  f.problem->addSolution(assemblyAtX(gt, {20, -1, 22}));

  f.problem->setShapeMinimum(f.shapeA, 2);

  REQUIRE(f.problem->getPartMinimum(0) == 2);
  REQUIRE(f.problem->getNumberOfSavedSolutions() == 1);

  /* and it is the one that placed both, identified by its own x values */
  const assembly_c * a = f.problem->getSavedSolution(0)->getAssembly();
  REQUIRE(a->getX(0) == 10);
  REQUIRE(a->getX(1) == 11);
}

TEST_CASE("problem: setShapeMaximum of zero deletes the solutions that used the part",
          "[problem][parts][solutions]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  const gridType_c & gt = *f.puzzle->getGridType();

  /* uses the A piece */
  f.problem->addSolution(assemblyAtX(gt, {10, 11}));
  /* leaves the A piece unplaced */
  f.problem->addSolution(assemblyAtX(gt, {-1, 21}));

  f.problem->setShapeMaximum(f.shapeA, 0);

  REQUIRE(f.problem->getNumberOfParts() == 1);
  REQUIRE(f.problem->getShapeIdOfPart(0) == f.shapeB);

  REQUIRE(f.problem->getNumberOfSavedSolutions() == 1);
  const assembly_c * a = f.problem->getSavedSolution(0)->getAssembly();
  REQUIRE(a->placementCount() == 1);
  REQUIRE(a->getX(0) == 21);
}

/* ------------------------------------------------------------------ */
/* loading saved solve state                                           */
/* ------------------------------------------------------------------ */

namespace {

/* Save the fixture's puzzle, apply `edit` to the XML text, reload it. */
std::unique_ptr<puzzle_c> reloadEdited(const puzzle_c & puzzle,
                                       const std::function<void(std::string &)> & edit) {
  std::ostringstream saved;
  puzzle.save(saved);
  std::string text = saved.str();
  edit(text);
  std::istringstream in(text);
  return puzzle_c::load(in);
}

void replaceOnce(std::string & text, const std::string & from, const std::string & to) {
  const size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  REQUIRE(text.find(from, at + 1) == std::string::npos);
  text.replace(at, from.size(), to);
}

} // namespace

TEST_CASE("problem: a saved solve state outside the enum loads as UNKNOWN",
          "[problem][lifecycle]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  f.problem->finishedSolving();   // a v2 file, which holds the state as a number

  for (const char * bad : {"7", "-3", "4"}) {
    INFO("state=" << bad);
    auto p = reloadEdited(*f.puzzle, [&](std::string & text) {
      replaceOnce(text, "state=\"2\"", std::string("state=\"") + bad + "\"");
    });
    problem_c * pr = p->getProblem(0);
    CHECK(pr->getSolveState() == SS_UNKNOWN);
    CHECK_FALSE(pr->canStartSolving());
  }
}

/* Lifecycle T2c: a saved assembler state the assembler refuses to decode
 * (here: another version) is dropped, the problem stays SS_SOLVING with its
 * results viewable, and canStartSolving() goes false, so nothing (the GUI's
 * Continue button included) offers to resume it again. */
TEST_CASE("problem: a refused restore keeps SOLVING but can no longer start",
          "[problem][lifecycle]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  auto p = reloadEdited(*f.puzzle, [&](std::string & text) {
    const std::string tag = "<resume engine=\"";
    const size_t start = text.find(tag);
    REQUIRE(start != std::string::npos);
    text.insert(start + tag.size(), "0.0 ");
  });
  problem_c * pr = p->getProblem(0);
  REQUIRE(pr->getSolveState() == SS_SOLVING);
  REQUIRE(pr->canStartSolving());

  CHECK(pr->setAssembler(std::make_unique<assembler_1_c>(*pr, bttest::settings()))
        == assembler_c::ERR_CAN_NOT_RESTORE_VERSION);
  CHECK(pr->getSolveState() == SS_SOLVING);
  CHECK_FALSE(pr->canStartSolving());
}

/* 0.8 wrote paused searches as v2: they still load, and are saved as v3 */
TEST_CASE("problem: a paused search in a v2 file loads and is saved as v3", "[problem][lifecycle]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  CHECK(f.puzzle->needsV3());
  f.problem->finishedSolving();
  CHECK_FALSE(f.puzzle->needsV3());
  auto p = reloadEdited(*f.puzzle, [](std::string & text) {
    REQUIRE(text.find("<puzzle version=\"3\"") == std::string::npos);
    replaceOnce(text, "state=\"2\"", "state=\"1\"");
    const size_t end = text.find("</problem>");
    REQUIRE(end != std::string::npos);
    text.insert(end, "<assembler version=\"0.0\">1 2 3</assembler>");
  });
  REQUIRE(p->getProblem(0)->getSolveState() == SS_SOLVING);
  CHECK(p->getProblem(0)->canStartSolving());
  CHECK(p->needsV3());

  auto again = reloadEdited(*p, [](std::string & text) {
    CHECK(text.find("<puzzle version=\"3\">") != std::string::npos);
    CHECK(text.find("<resume engine=\"0.0\">") != std::string::npos);
    CHECK(text.find("<state>1 2 3</state>") != std::string::npos);
  });
  CHECK(again->getProblem(0)->getSolveState() == SS_SOLVING);
  CHECK(again->getProblem(0)->canStartSolving());
}

/* ------------------------------------------------------------------ */
/* the rotation model                                                  */
/* ------------------------------------------------------------------ */

TEST_CASE("problem: whether the pieces turn, and their play and bevel, are saved with the problem",
          "[problem][rotations]") {
  Fixture f = makeFixture(1);
  f.puzzle->addProblem();
  CHECK_FALSE(f.problem->getRotationModel());
  CHECK_FALSE(f.problem->getRotations());

  /* unset, nothing is written */
  auto plain = reloadEdited(*f.puzzle, [](std::string & text) {
    CHECK(text.find("<puzzle version=\"2\">") != std::string::npos);
    CHECK(text.find("rotationPlay") == std::string::npos);
    CHECK(text.find("rotations=") == std::string::npos);
  });
  CHECK_FALSE(plain->getProblem(0)->getRotationModel());
  CHECK_FALSE(plain->getProblem(0)->getRotations());

  f.problem->setRotations(true);
  f.problem->setRotationModel({ 0.0126, 0.0317 });
  auto p = reloadEdited(*f.puzzle, [](std::string & text) {
    /* on the problem: problems that share shapes may be made differently.
     * Version 3: 0.8 would drop them without a word */
    CHECK(text.find("<puzzle version=\"3\">") != std::string::npos);
    CHECK(text.find("rotations=\"true\"") != std::string::npos);
    CHECK(text.find("<physicalModel play=\"0.0126\" bevel=\"0.0317\" />") != std::string::npos);
  });
  REQUIRE(p->getProblem(0)->getRotationModel());
  CHECK(p->getProblem(0)->getRotationModel()->play == 0.0126);
  CHECK(p->getProblem(0)->getRotationModel()->chamfer == 0.0317);
  CHECK(p->getProblem(0)->getRotations());
  /* the other problem keeps its own: the one in force */
  REQUIRE(p->getProblem(1)->getRotationModel());
  CHECK(p->getProblem(1)->getRotationModel()->play == defaultRotationModel(false).play);
  CHECK_FALSE(p->getProblem(1)->getRotations());

  /* a copied problem, and a copied puzzle, keep them */
  puzzle_c copy(f.puzzle.get());
  REQUIRE(copy.getProblem(0)->getRotationModel());
  CHECK(copy.getProblem(0)->getRotationModel()->play == 0.0126);
  CHECK(copy.getProblem(0)->getRotations());
  const unsigned dup = f.puzzle->addProblem(f.problem);
  REQUIRE(f.puzzle->getProblem(dup)->getRotationModel());
  CHECK(f.puzzle->getProblem(dup)->getRotations());

  f.problem->clearRotationModel();
  CHECK_FALSE(f.problem->getRotationModel());
  CHECK(rotationModelOf(*f.problem).play == rotationSettings_t{}.model.play);
}

TEST_CASE("problem: an invalid rotation model is refused, in a file and by the setter",
          "[problem][rotations]") {
  Fixture f = makeFixture(1);
  CHECK_THROWS(f.problem->setRotationModel({ 0, 0.03 }));
  CHECK_THROWS(f.problem->setRotationModel({ 0.0005, 0.03 }));
  CHECK_THROWS(f.problem->setRotationModel({ 1, 0 }));
  CHECK_THROWS(f.problem->setRotationModel({ 0.08, -0.01 }));
  CHECK_THROWS(f.problem->setRotationModel({ 0.08, 0.46 }));
  CHECK_FALSE(f.problem->getRotationModel());

  f.problem->setRotationModel({ 0.05, 0.03 });
  for (auto [from, to] : { std::pair{ " play=\"0.05\"", " play=\"0\"" },
                           { " play=\"0.05\"", " play=\"0.05x\"" },
                           { " play=\"0.05\"", "" },
                           { " bevel=\"0.03\"", " bevel=\"0.6\"" } }) {
    INFO(from << " -> " << to);
    CHECK_THROWS(reloadEdited(*f.puzzle, [&](std::string & text) { replaceOnce(text, from, to); }));
  }
}

TEST_CASE("problem: any rotation setting makes the file version 3", "[problem][rotations]") {
  auto isV3 = [](const puzzle_c & p) {
    std::ostringstream out;
    p.save(out);
    CHECK(p.needsV3() == (out.str().find("<puzzle version=\"3\">") != std::string::npos));
    if (p.needsV3())
      CHECK_THROWS(p.save(out, puzzleSaveFormat_e::V2));
    return p.needsV3();
  };
  Fixture f = makeFixture(1);
  CHECK_FALSE(isV3(*f.puzzle));
  f.problem->setRotations(true);
  CHECK(isV3(*f.puzzle));
  f.problem->setRotations(false);
  CHECK_FALSE(isV3(*f.puzzle));
  f.problem->setRotationModel({ 0.05, 0.03 });
  CHECK(isV3(*f.puzzle));

  /* a search with turns, whatever it found */
  for (rotationMode_e mode : { ROTATION_OFF, ROTATION_FAST }) {
    SolvingFixture s = makeSolvingFixture(1, 1);
    s.problem->removeAllSolutions();
    s.problem->noteSolveRotationMode(mode);
    CHECK_FALSE(isV3(*s.puzzle));   // no search state yet
    s.problem->setAssembler(std::make_unique<assembler_1_c>(*s.problem, bttest::settings()));
    s.problem->finishedSolving();
    CHECK(isV3(*s.puzzle) == (mode != ROTATION_OFF));
  }
}

TEST_CASE("problem: a v2 file has no rotation settings", "[problem][rotations]") {
  /* unreleased versions wrote these attributes; nothing reads them */
  SolvingFixture f = makeSolvingFixture(1, 1);
  f.problem->finishedSolving();
  auto p = reloadEdited(*f.puzzle, [](std::string & text) {
    REQUIRE(text.find("<puzzle version=\"3\"") == std::string::npos);
    CHECK(text.find("rotation") == std::string::npos);
    replaceOnce(text, "<problem ", "<problem rotations=\"1\" rotationPlay=\"0.05\" rotationBevel=\"9\" rotationMode=\"slow\" ");
  });
  const problem_c & pr = *p->getProblem(0);
  CHECK_FALSE(pr.getRotations());
  CHECK_FALSE(pr.getRotationModel());
  /* its search was one without turns */
  REQUIRE(pr.getSolveState() == SS_SOLVED);
  CHECK(pr.solvedWithRotationMode(ROTATION_OFF));
  CHECK_FALSE(pr.solvedWithRotationMode(ROTATION_SLOW));
  CHECK_FALSE(pr.searchDependsOnRotationModel());
  CHECK_FALSE(p->needsV3());
}

TEST_CASE("solution: the measured bevel is saved with the play", "[problem][rotations]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  const gridType_c & gt = *f.puzzle->getGridType();
  f.problem->addSolution(assemblyAtX(gt, { 0, 1 }));
  f.problem->finishedSolving();

  solution_c * s = f.problem->getSavedSolution(0);
  solutionPlay_t bad = { 0.0616, 0.0348, 0.032, true, 0.02, 0.03, 0.0126 };   // lower above upper
  CHECK_THROWS(s->setPlay(bad));
  bad = { 0.0616, 0.0348, 0.032, true, 0.04, 0.03, 0 };   // no play
  CHECK_THROWS(s->setPlay(bad));
  s->setPlay({ 0.0616, 0.0348, 0.032, true, 0.0453, 0.0441, 0.0126 });

  auto p = reloadEdited(*f.puzzle, [](std::string & text) {
    CHECK(text.find("<bevel lower=\"0.0441\" upper=\"0.0453\" atPlay=\"0.0126\" />") != std::string::npos);
  });
  REQUIRE(p->getProblem(0)->getSavedSolution(0)->getPlay());
  const solutionPlay_t back = *p->getProblem(0)->getSavedSolution(0)->getPlay();
  CHECK(back.hasBevel);
  CHECK(back.bevelUpper == 0.0453);
  CHECK(back.bevelLower == 0.0441);
  CHECK(back.bevelPlay == 0.0126);
  CHECK(back.upper == 0.0616);

  /* without it, none of the three is written */
  s->setPlay({ 0.0616, 0.0348, 0.032 });
  reloadEdited(*f.puzzle, [](std::string & text) { CHECK(text.find("<bevel ") == std::string::npos); });

  /* in a file, all three or none, and valid */
  s->setPlay({ 0.0616, 0.0348, 0.032, true, 0.0453, 0.0441, 0.0126 });
  for (auto [from, to] : { std::pair{ " atPlay=\"0.0126\"", "" },
                           { "lower=\"0.0441\"", "lower=\"0.05\"" },
                           { "upper=\"0.0453\"", "upper=\"x\"" } }) {
    INFO(from << " -> " << to);
    CHECK_THROWS(reloadEdited(*f.puzzle, [&](std::string & text) { replaceOnce(text, from, to); }));
  }
}

TEST_CASE("problem: which rotation mode the solve state comes from, saved with it", "[problem][rotations]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  problem_c & p = *f.problem;
  p.removeAllSolutions();   // a fresh problem, as before a GUI's Start

  /* nothing known: no reason to suggest solving again */
  for (rotationMode_e m : { ROTATION_OFF, ROTATION_FAST, ROTATION_BALANCED, ROTATION_SLOW })
    CHECK(p.solvedWithRotationMode(m));

  /* a fresh solve records its mode */
  p.noteSolveRotationMode(ROTATION_FAST);
  CHECK(p.solvedWithRotationMode(ROTATION_FAST));
  CHECK_FALSE(p.solvedWithRotationMode(ROTATION_BALANCED));
  CHECK_FALSE(p.solvedWithRotationMode(ROTATION_OFF));

  /* continuing with the same mode keeps it, with another one mixes them */
  p.setAssembler(std::make_unique<assembler_1_c>(p, bttest::settings()));
  REQUIRE(p.getSolveState() == SS_SOLVING);
  p.noteSolveRotationMode(ROTATION_FAST);
  CHECK(p.solvedWithRotationMode(ROTATION_FAST));
  p.noteSolveRotationMode(ROTATION_SLOW);
  CHECK_FALSE(p.solvedWithRotationMode(ROTATION_FAST));
  CHECK_FALSE(p.solvedWithRotationMode(ROTATION_SLOW));

  /* starting over (a resume that failed, inside the latest run) leaves what
   * that run finds, with its mode */
  p.removeAllSolutions();
  CHECK(p.solvedWithRotationMode(ROTATION_SLOW));
  CHECK_FALSE(p.solvedWithRotationMode(ROTATION_FAST));
  p.noteSolveRotationMode(ROTATION_SLOW);
  p.setAssembler(std::make_unique<assembler_1_c>(p, bttest::settings()));
  p.finishedSolving();
  CHECK_FALSE(p.solvedWithRotationMode(ROTATION_FAST));

  /* the file says that the search used turns, and which mode */
  auto back = reloadEdited(*f.puzzle, [](std::string & text) {
    CHECK(text.find(" rotations=\"true\"", text.find("<solveStatus ")) != std::string::npos);
  });
  CHECK(back->getProblem(0)->solvedWithRotationMode(ROTATION_SLOW));
  CHECK_FALSE(back->getProblem(0)->solvedWithRotationMode(ROTATION_FAST));
  CHECK(back->getProblem(0)->searchDependsOnRotationModel());

  /* a paused one keeps the mode, mixed runs stay mixed */
  for (const char * mode : { "slow", "mixed" }) {
    INFO(mode);
    auto paused = reloadEdited(*f.puzzle, [mode](std::string & text) {
      replaceOnce(text, "state=\"solved\"", "state=\"solving\"");
      replaceOnce(text, "rotationMode=\"slow\"", std::string("rotationMode=\"") + mode + "\"");
      replaceOnce(text, "</results>", "<resume engine=\"x\"><state>1</state></resume></results>");
    });
    const problem_c & pr = *paused->getProblem(0);
    CHECK(pr.solvedWithRotationMode(ROTATION_SLOW) == (std::string(mode) == "slow"));
    CHECK_FALSE(pr.solvedWithRotationMode(ROTATION_FAST));
    CHECK(pr.searchDependsOnRotationModel());
  }

  /* without a search state there is no mode to save */
  p.removeAllSolutions();
  reloadEdited(*f.puzzle, [](std::string & text) {
    CHECK(text.find("rotationMode") == std::string::npos);
  });
}

TEST_CASE("problem: other pieces make its solutions unknown, and only its", "[problem][rotations]") {
  auto solved = [] {
    SolvingFixture f = makeSolvingFixture(1, 1);
    f.problem->finishedSolving();
    REQUIRE(f.problem->getSolveState() == SS_SOLVED);
    return f;
  };

  /* more play and less: either way the user solves again (the
   * disassemblies that turn: test_rotation_disassembly) */
  for (rotationGeometry::model_t m : { rotationGeometry::model_t{ 0.07, 0.032 }, rotationGeometry::model_t{ 0.001, 0.01 } }) {
    SolvingFixture set = solved();
    const unsigned other = set.puzzle->addProblem(set.problem);
    set.puzzle->getProblem(other)->setAssembler(std::make_unique<assembler_1_c>(*set.puzzle->getProblem(other), bttest::settings()));
    set.puzzle->getProblem(other)->finishedSolving();
    set.problem->setRotationModel(m);
    CHECK(set.problem->getSolveState() == SS_UNKNOWN);
    CHECK(set.puzzle->getProblem(other)->getSolveState() == SS_SOLVED);
  }

  /* storing the model that applies already (the default) changes nothing */
  SolvingFixture same = solved();
  same.problem->setRotationModel(defaultRotationModel(same.problem->getRotations()));
  CHECK(same.problem->getRotationModel());
  CHECK(same.problem->getSolveState() == SS_SOLVED);

  /* clearing a model that is not there is no edit */
  SolvingFixture noEdit = solved();
  noEdit.problem->clearRotationModel();
  CHECK(noEdit.problem->getSolveState() == SS_SOLVED);
}

TEST_CASE("problem: other pieces keep a search made without turns", "[problem][rotations]") {
  auto solvedWith = [](std::optional<rotationMode_e> mode) {
    SolvingFixture f = makeSolvingFixture(1, 1);
    f.problem->removeAllSolutions();
    if (mode)
      f.problem->noteSolveRotationMode(*mode);
    f.problem->setAssembler(std::make_unique<assembler_1_c>(*f.problem, bttest::settings()));
    f.problem->finishedSolving();
    REQUIRE(f.problem->getSolveState() == SS_SOLVED);
    return f;
  };
  const rotationGeometry::model_t looser{ 0.07, 0.032 }, tighter{ 0.001, 0.01 };

  for (rotationGeometry::model_t m : { looser, tighter }) {
    /* without turns the pieces do not matter, also after a reload */
    SolvingFixture off = solvedWith(ROTATION_OFF);
    CHECK_FALSE(off.problem->searchDependsOnRotationModel());
    CHECK_FALSE(off.problem->resetByRotationModel(m));
    off.problem->setRotationModel(m);
    CHECK(off.problem->getSolveState() == SS_SOLVED);
    auto back = reloadEdited(*off.puzzle, [](std::string &) {});
    CHECK_FALSE(back->getProblem(0)->resetByRotationModel(rotationGeometry::model_t{ 0.2, 0.05 }));

    /* with turns, or not knowing, the search starts over */
    for (std::optional<rotationMode_e> mode : { std::optional<rotationMode_e>(ROTATION_FAST), std::optional<rotationMode_e>() }) {
      SolvingFixture on = solvedWith(mode);
      CHECK(on.problem->searchDependsOnRotationModel());
      CHECK(on.problem->resetByRotationModel(m));
      CHECK_FALSE(on.problem->resetByRotationModel(rotationModelOf(*on.problem)));
      on.problem->setRotationModel(m);
      CHECK(on.problem->getSolveState() == SS_UNKNOWN);
    }
  }
}

TEST_CASE("undo: only a restore that changes a problem's pieces takes its search", "[problem][rotations][history]") {
  const auto solve = [](problem_c & pr) {
    pr.removeAllSolutions();
    pr.setAssembler(std::make_unique<assembler_1_c>(pr, bttest::settings()));
    pr.finishedSolving();
    REQUIRE(pr.getSolveState() == SS_SOLVED);
    REQUIRE(pr.searchDependsOnRotationModel());
  };

  SECTION("the undo of a delete does not compare a problem with the one that stood in its place") {
    SolvingFixture f = makeSolvingFixture(1, 1);
    f.problem->setName("first");
    f.problem->setRotationModel({ 0.05, 0.05 });
    problem_c & second = *f.puzzle->getProblem(f.puzzle->addProblem(f.puzzle->getProblem(0)));
    second.setName("second");
    second.setRotationModel({ 0.01, 0.05 });
    puzzleHistory_c history;
    history.reset(f.puzzle.get());
    f.puzzle->removeProblem(0);
    history.record(f.puzzle.get(), puzzleHistory_c::AK_PROBLEM_STRUCTURAL);
    solve(second);

    CHECK_FALSE(history.lostByUndo(*f.puzzle).any());
    history.undo(f.puzzle.get());
    REQUIRE(f.puzzle->getNumberOfProblems() == 2);
    CHECK(f.puzzle->getProblem(1) == &second);
    CHECK(second.getSolveState() == SS_SOLVED);
  }

  SECTION("nor does the undo of Pieces may rotate, with no model stored") {
    SolvingFixture f = makeSolvingFixture(1, 1);
    puzzleHistory_c history;
    history.reset(f.puzzle.get());
    f.problem->setRotations(true);
    history.record(f.puzzle.get(), puzzleHistory_c::AK_PROBLEM_STRUCTURAL);
    solve(*f.problem);
    REQUIRE_FALSE(f.problem->getRotationModel());

    CHECK_FALSE(history.lostByUndo(*f.puzzle).any());
    history.undo(f.puzzle.get());
    CHECK(f.problem->getSolveState() == SS_SOLVED);
  }

  SECTION("with the model a solve stored it does") {
    SolvingFixture f = makeSolvingFixture(1, 1);
    puzzleHistory_c history;
    history.reset(f.puzzle.get());
    f.problem->setRotations(true);
    history.record(f.puzzle.get(), puzzleHistory_c::AK_PROBLEM_STRUCTURAL);
    f.problem->setRotationModel(rotationModelOf(*f.problem));
    solve(*f.problem);

    CHECK(history.lostByUndo(*f.puzzle).searches == 1);
    history.undo(f.puzzle.get());
    CHECK(f.problem->getSolveState() == SS_UNKNOWN);
  }
}

TEST_CASE("solution: how hard it is to take apart is saved with it, and goes with its disassembly", "[problem][difficulty]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  const gridType_c & gt = *f.puzzle->getGridType();
  f.problem->addSolution(assemblyAtX(gt, { 0, 1 }));
  f.problem->addSolution(assemblyAtX(gt, { 3, 0 }));
  f.problem->finishedSolving();

  solution_c * s = f.problem->getSavedSolution(0);
  CHECK_FALSE(s->getDifficulty());
  CHECK_THROWS(s->setDifficulty({}));                                              // no stage
  CHECK_THROWS(s->setDifficulty({ true, false, { { 10, 9.5, 2, 5, true } } }));    // fewer moves than the shortest way
  CHECK_FALSE(s->getDifficulty());
  const solutionDifficulty_t d = { true, false, { { 98, 3617.25, 13.08, 20000, false }, { 10, 12.5, 4, 87, true } } };
  CHECK(d.moves() == 108);
  CHECK(d.expected() == 3629.75);
  CHECK_FALSE(d.complete());
  const uint64_t changes = solution_c::changeCount();
  s->setDifficulty(d);
  CHECK(solution_c::changeCount() == changes);      // no list is sorted by it

  /* only v3 keeps it */
  CHECK(f.puzzle->needsV3());
  auto p = reloadEdited(*f.puzzle, [](std::string & text) {
    CHECK(text.find("<puzzle version=\"3\">") != std::string::npos);
  });
  const problem_c * pr = p->getProblem(0);
  REQUIRE(pr->getNumberOfSavedSolutions() == 2);
  REQUIRE(pr->getSavedSolution(0)->getDifficulty());
  CHECK(*pr->getSavedSolution(0)->getDifficulty() == d);
  CHECK_FALSE(pr->getSavedSolution(1)->getDifficulty());

  /* one made with turns, no stage complete, numbers no decimal says exactly */
  const solutionDifficulty_t turned = { false, true, { { 0, 0, 0, 1, false }, { 3, 10.0 / 3, 0.1, 4294967295u, false } } };
  p->getProblem(0)->setRotations(true);
  p->getProblem(0)->setRotationModel({ 0.05, 0.04 });
  p->getProblem(0)->getSavedSolution(1)->setDifficulty(turned);
  auto q = reloadEdited(*p, [](std::string &) {});
  REQUIRE(q->getProblem(0)->getSavedSolution(1)->getDifficulty());
  CHECK(*q->getProblem(0)->getSavedSolution(1)->getDifficulty() == turned);

  /* in a file, all its numbers, valid, and nothing else */
  for (auto [from, to] : { std::pair{ " choices=\"13.08\"", "" },
                           { "expected=\"3617.25\"", "expected=\"97\"" },
                           { "expected=\"3617.25\"", "expected=\"nan\"" },
                           { "choices=\"13.08\"", "choices=\"-1\"" },
                           { "moves=\"98\"", "moves=\"-98\"" },
                           { "apart=\"true\"", "apart=\"1\"" },
                           { " turns=\"false\"", "" },
                           { "<difficulty ", "<difficulty more=\"1\" " } }) {
    INFO(from << " -> " << to);
    CHECK_THROWS(reloadEdited(*f.puzzle, [&](std::string & text) { replaceOnce(text, from, to); }));
  }
  CHECK_THROWS(reloadEdited(*f.puzzle, [](std::string & text) {      // no stage
    const size_t at = text.find("<stage "), end = text.find("</difficulty>");
    REQUIRE(end != std::string::npos);
    text.erase(at, end - at);
  }));

  /* a new disassembly drops it: it was another way */
  s->setDisassembly(std::unique_ptr<separation_c>());
  CHECK_FALSE(s->getDifficulty());
}

TEST_CASE("solution: other play or bevel drops a difficulty rated with turns", "[problem][difficulty][rotations]") {
  const rotationGeometry::model_t model = { 0.05, 0.04 };
  for (const auto & [other, changes] : { std::pair{ rotationGeometry::model_t{ 0.06, 0.04 }, true },    // more play
                                         { { 0.05, 0.05 }, true },                                      // more bevel
                                         { { 0.04, 0.04 }, true },
                                         { { 0.05, 0.03 }, true },
                                         { model, false } }) {
    INFO("play " << other.play << ", bevel " << other.chamfer);
    SolvingFixture f = makeSolvingFixture(1, 1);
    const gridType_c & gt = *f.puzzle->getGridType();
    f.problem->addSolution(assemblyAtX(gt, { 0, 1 }));
    f.problem->addSolution(assemblyAtX(gt, { 3, 0 }));
    f.problem->setRotations(true);
    f.problem->setRotationModel(model);
    const solutionDifficulty_t turned = { false, true, { { 3, 4.5, 2, 5, true } } };
    const solutionDifficulty_t slid = { false, false, { { 3, 4.5, 2, 5, true } } };
    f.problem->getSavedSolution(0)->setDifficulty(turned);
    f.problem->getSavedSolution(1)->setDifficulty(slid);
    f.problem->setRotationModel(other);
    CHECK(f.problem->getSavedSolution(0)->getDifficulty().has_value() != changes);
    // slides are the same with any play
    CHECK(f.problem->getSavedSolution(1)->getDifficulty() == slid);

    // back to the default, other pieces again
    f.problem->getSavedSolution(0)->setDifficulty(turned);
    f.problem->clearRotationModel();
    CHECK_FALSE(f.problem->getSavedSolution(0)->getDifficulty());
    CHECK(f.problem->getSavedSolution(1)->getDifficulty() == slid);
  }
}

TEST_CASE("solution: a difficulty rated with turns goes whichever call changes the play or bevel in effect",
          "[problem][difficulty][rotations]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  const gridType_c & gt = *f.puzzle->getGridType();
  f.problem->addSolution(assemblyAtX(gt, { 0, 1 }));
  f.problem->addSolution(assemblyAtX(gt, { 3, 0 }));
  problem_c & pr = *f.problem;
  const solutionDifficulty_t turned = { false, true, { { 3, 4.5, 2, 5, true } } };
  const solutionDifficulty_t slid = { false, false, { { 3, 4.5, 2, 5, true } } };
  pr.getSavedSolution(1)->setDifficulty(slid);
  const auto rated = [&] { return pr.getSavedSolution(0)->getDifficulty().has_value(); };
  REQUIRE(defaultRotationModel(true).play != defaultRotationModel(false).play);

  SECTION("no model stored: turns off, the default of then stored, turns on") {
    pr.setRotations(true);
    pr.getSavedSolution(0)->setDifficulty(turned);
    pr.setRotations(false);
    pr.setRotationModel(defaultRotationModel(false));
    pr.setRotations(true);
    CHECK_FALSE(rated());
  }
  SECTION("a model stored: turns off and on change no pieces") {
    pr.setRotations(true);
    pr.setRotationModel({ 0.05, 0.04 });
    pr.getSavedSolution(0)->setDifficulty(turned);
    pr.setRotations(false);
    pr.setRotations(true);
    CHECK(rated());
  }
  SECTION("a model adopted") {
    pr.setRotations(true);
    pr.getSavedSolution(0)->setDifficulty(turned);
    pr.adoptRotationModel(defaultRotationModel(true));       // stored, but the same
    CHECK(rated());
    pr.adoptRotationModel(rotationGeometry::model_t{ 0.05, 0.04 });
    CHECK_FALSE(rated());
  }
  // slides are the same with any play
  CHECK(pr.getSavedSolution(1)->getDifficulty() == slid);
}

TEST_CASE("solution: the measured play is saved with the solution", "[problem][rotations]") {
  SolvingFixture f = makeSolvingFixture(1, 1);
  const gridType_c & gt = *f.puzzle->getGridType();
  f.problem->addSolution(assemblyAtX(gt, { 0, 1 }));
  f.problem->addSolution(assemblyAtX(gt, { 3, 0 }));
  f.problem->finishedSolving();

  solution_c * s = f.problem->getSavedSolution(0);
  CHECK_FALSE(s->getPlay());
  CHECK_THROWS(s->setPlay({ 0.05, 0.06, 0.03 }));  // lower above upper
  CHECK_THROWS(s->setPlay({ 1.0, 0.5, 0.03 }));
  CHECK_THROWS(s->setPlay({ 0.05, 0.02, -0.01 }));
  CHECK_FALSE(s->getPlay());
  s->setPlay({ 0.0616, 0.0348, 0.032 });

  auto p = reloadEdited(*f.puzzle, [](std::string & text) {
    /* only v3 keeps it: the file is v3 in the v2 envelope */
    CHECK(text.find("<puzzle version=\"2\">") != std::string::npos);
    CHECK(text.find("<puzzle version=\"3\">") != std::string::npos);
    CHECK(text.find("<play lower=\"0.0348\" upper=\"0.0616\" atBevel=\"0.032\" />") != std::string::npos);
  });
  const problem_c * pr = p->getProblem(0);
  REQUIRE(pr->getNumberOfSavedSolutions() == 2);
  REQUIRE(pr->getSavedSolution(0)->getPlay());
  CHECK(pr->getSavedSolution(0)->getPlay()->upper == 0.0616);
  CHECK(pr->getSavedSolution(0)->getPlay()->lower == 0.0348);
  CHECK(pr->getSavedSolution(0)->getPlay()->bevel == 0.032);
  CHECK_FALSE(pr->getSavedSolution(1)->getPlay());

  /* a new disassembly drops the play measured for the old one */
  s->setDisassembly(std::unique_ptr<separation_c>());
  CHECK_FALSE(s->getPlay());

  /* in a file, all three or none, and valid */
  s->setPlay({ 0.0616, 0.0348, 0.032 });
  for (auto [from, to] : { std::pair{ " atBevel=\"0.032\"", "" },
                           { "lower=\"0.0348\"", "lower=\"0.07\"" },
                           { "upper=\"0.0616\"", "upper=\"high\"" } }) {
    INFO(from << " -> " << to);
    CHECK_THROWS(reloadEdited(*f.puzzle, [&](std::string & text) { replaceOnce(text, from, to); }));
  }
}
