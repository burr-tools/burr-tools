/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include <catch2/catch_test_macros.hpp>

#include "uicore/documentsession.h"
#include "uicore/problemlist.h"
#include "uicore/puzzledigest.h"
#include "uicore/shapelist.h"

#include "lib/puzzle.h"
#include "lib/voxel.h"

#include <functional>
#include <string>

using namespace btui;

namespace {

  /* A puzzle with four shapes, S1 a 3x3x3 result, S2 to S4 bars of 1 to 3
   * voxels, and one problem that asks for them. */
  struct Doc {
    DocumentSession s;
    PuzzleDigest now;

    Doc(void) {
      s.edit(puzzleHistory_c::AK_ENTITIES_STRUCTURAL, 0, [](puzzle_c & p) {
        while (p.getNumberOfShapes() > 0)
          p.removeShape(0);
        while (p.getNumberOfProblems() > 0)
          p.removeProblem(0);
        p.addShape(3, 3, 3);
        p.getShape(0)->setAll(voxel_c::VX_FILLED);
        for (unsigned int i = 1; i < 4; i++) {
          p.addShape(4, 4, 4);
          for (unsigned int x = 0; x < i; x++)
            p.getShape(i)->setState(x, 0, 0, voxel_c::VX_FILLED);
        }
        newProblem(p);
        setResult(p, 0, 0);
        for (int i = 1; i < 4; i++)
          setPieceCount(p, 0, i, 1, 1);
        return true;
      });
      now = digestOf(s.puzzle());
    }

    PuzzleDiff take(int selected = -1) {
      PuzzleDigest next = digestOf(s.puzzle(), &now);
      PuzzleDiff d = diffOf(now, next, selected);
      now = std::move(next);
      return d;
    }

    PuzzleDiff edit(const std::function<void(puzzle_c &)> & f, int selected = -1) {
      s.edit(puzzleHistory_c::AK_ENTITIES_STRUCTURAL, 0, [&](puzzle_c & p) { f(p); return true; });
      return take(selected);
    }
    PuzzleDiff undo(void) { s.undo(); return take(); }
    PuzzleDiff redo(void) { s.redo(); return take(); }
  };

  bool says(const PuzzleDiff & d, const std::string & name, const std::string & value) {
    for (const LogDetail & l : d.details)
      if (l.name == name && l.value == value)
        return true;
    return false;
  }
}

TEST_CASE("nothing changed: nothing said", "[ui][puzzledigest]") {
  Doc doc;
  const PuzzleDiff d = doc.take();
  CHECK_FALSE(d.any());
  CHECK(d.details.empty());
}

TEST_CASE("a painted shape says how many voxels", "[ui][puzzledigest]") {
  Doc doc;
  auto d = doc.edit([](puzzle_c & p) {
    for (unsigned int x = 0; x < 3; x++)
      p.getShape(1)->setState(x, 1, 0, voxel_c::VX_FILLED);
  });
  CHECK(d.headline == "S2: +3 fixed voxels (Default) at (0, 1, 0), (1, 1, 0), (2, 1, 0)");
  CHECK(d.entities);
  CHECK_FALSE(d.problems);

  d = doc.edit([](puzzle_c & p) {
    p.getShape(1)->setState(0, 1, 0, voxel_c::VX_EMPTY);
    p.getShape(1)->setState(1, 1, 0, voxel_c::VX_VARIABLE);
    p.addColor(255, 0, 0);
    p.getShape(1)->setColor(2, 1, 0, 1);
  });
  CHECK(says(d, "S2", "−1 fixed voxel (Default) at (0, 1, 0), 1 made variable at (1, 1, 0), 1 recoloured Default → C1 at (2, 1, 0)"));
  CHECK(says(d, "Colours", "Colour C1 #ff0000 added"));
}

TEST_CASE("only the named shape's voxels are read again", "[ui][puzzledigest]") {
  Doc doc;
  doc.s.edit(puzzleHistory_c::AK_ENTITIES_GRID_PAINT, 1, [](puzzle_c & p) {
    p.getShape(1)->setState(3, 3, 3, voxel_c::VX_FILLED);
    return true;
  });
  const PuzzleDigest next = digestOf(doc.s.puzzle(), &doc.now, 1);
  CHECK(next.shapes[0].cells == doc.now.shapes[0].cells);   // shared
  CHECK(next.shapes[1].cells != doc.now.shapes[1].cells);
  CHECK(diffOf(doc.now, next).headline == "S2: +1 fixed voxel (Default) at (3, 3, 3)");
}

TEST_CASE("what stayed the same is shared with the digest before", "[ui][puzzledigest]") {
  gridType_c * gt = new gridType_c(gridType_c::GT_BRICKS);
  puzzle_c p(gt);
  for (int i = 0; i < 3; i++)
    p.getShape(p.addShape(3, 3, 3))->setState(1, 1, 1, voxel_c::VX_FILLED);
  p.getShape(0)->setState(0, 0, 0, voxel_c::VX_VARIABLE);
  const PuzzleDigest a = digestOf(p);
  p.getShape(1)->setState(2, 2, 2, voxel_c::VX_FILLED);
  const PuzzleDigest b = digestOf(p, &a);
  CHECK(b.shapes[0].cells == a.shapes[0].cells);
  CHECK(b.shapes[0].fixed == 1);
  CHECK(b.shapes[0].variable == 1);
  CHECK(b.shapes[1].cells != a.shapes[1].cells);
  CHECK(b.shapes[1].fixed == 2);
  CHECK(b.shapes[2].cells == a.shapes[2].cells);
  // of as many cells in another grid nothing is shared
  p.getShape(2)->resize(9, 3, 1, 0);
  const PuzzleDigest c = digestOf(p, &b);
  CHECK(c.shapes[2].cells != b.shapes[2].cells);
  CHECK(c.shapes[2].x == 9);
  // a colour alone is a change too, but not an empty cell's
  p.addColor(1, 2, 3);
  const PuzzleDigest d = digestOf(p, &c);
  p.getShape(0)->setColor(2, 2, 2, 1);
  CHECK(digestOf(p, &d).shapes[0].cells == d.shapes[0].cells);
  p.getShape(0)->setColor(1, 1, 1, 1);
  const PuzzleDigest e = digestOf(p, &d);
  CHECK(e.shapes[0].cells != d.shapes[0].cells);
  CHECK(e.shapes[0].coloured == 1);
}

TEST_CASE("a grid that grows adds no voxels; a transform moves them", "[ui][puzzledigest]") {
  Doc doc;
  CHECK(doc.edit([](puzzle_c & p) { p.getShape(3)->resize(5, 4, 4, voxel_c::VX_EMPTY); }).headline == "S4: grid 4×4×4 → 5×4×4");
  CHECK(doc.edit([](puzzle_c & p) {
    for (unsigned int x = 0; x < 3; x++) {
      p.getShape(3)->setState(x, 0, 0, voxel_c::VX_EMPTY);
      p.getShape(3)->setState(x, 2, 0, voxel_c::VX_FILLED);
    }
  }).headline == "S4: its 3 voxels moved or turned");
}

TEST_CASE("names, weights and several shapes at once", "[ui][puzzledigest]") {
  Doc doc;
  CHECK(doc.edit([](puzzle_c & p) { renameShape(p, 1, "Key"); }).headline == "S2 “Key”: named “Key”");
  CHECK(doc.edit([](puzzle_c & p) { changeWeight(p, 1, 1); }).headline == "S2 “Key”: weight 1 → 2");
  const auto d = doc.edit([](puzzle_c & p) {
    for (unsigned int i = 1; i < 4; i++)
      p.getShape(i)->setState(3, 3, 3, voxel_c::VX_FILLED);
  });
  CHECK(d.headline == "3 shapes changed (S2–S4): +1 fixed voxel (Default) at (3, 3, 3)");
  CHECK(d.details.size() == 3);
  // the same, but not in the same place
  CHECK(doc.edit([](puzzle_c & p) {
    for (unsigned int i = 1; i < 4; i++)
      p.getShape(i)->setState(i, 2, 2, voxel_c::VX_FILLED);
  }).headline == "3 shapes changed (S2–S4): +1 fixed voxel (Default)");
}

TEST_CASE("a voxel is said with its state and colour", "[ui][puzzledigest]") {
  Doc doc;
  doc.edit([](puzzle_c & p) {
    p.addColor(255, 0, 0);
    p.addColor(0, 255, 0);
  });
  const auto put = [](puzzle_c & p, unsigned int x, voxel_c::VoxelState state, unsigned int colour) {
    p.getShape(1)->setState(x, 3, 3, state);
    p.getShape(1)->setColor(x, 3, 3, colour);
  };
  CHECK(doc.edit([&](puzzle_c & p) { put(p, 0, voxel_c::VX_VARIABLE, 2); }).headline == "S2: +1 variable voxel (C2) at (0, 3, 3)");
  CHECK(doc.edit([&](puzzle_c & p) { put(p, 1, voxel_c::VX_FILLED, 1); }).headline == "S2: +1 fixed voxel (C1) at (1, 3, 3)");
  CHECK(doc.edit([&](puzzle_c & p) { put(p, 1, voxel_c::VX_FILLED, 2); }).headline == "S2: 1 recoloured C1 → C2 at (1, 3, 3)");
  CHECK(doc.undo().headline == "S2: 1 recoloured C2 → C1 at (1, 3, 3)");
  CHECK(doc.edit([](puzzle_c & p) { p.getShape(1)->setState(0, 3, 3, voxel_c::VX_EMPTY); }).headline ==
        "S2: −1 variable voxel (C2) at (0, 3, 3)");
  // more than three kinds at once: one number, the kinds in the details
  const auto d = doc.edit([&](puzzle_c & p) {
    p.getShape(1)->setState(0, 2, 3, voxel_c::VX_FILLED);
    p.getShape(1)->setState(1, 2, 3, voxel_c::VX_VARIABLE);
    put(p, 2, voxel_c::VX_FILLED, 1);
    put(p, 3, voxel_c::VX_VARIABLE, 1);
  });
  CHECK(d.headline == "S2: +4 voxels within (0, 2, 3) – (3, 3, 3)");
  CHECK(says(d, "S2: +1 variable voxel (C1)", "(3, 3, 3)"));
}

TEST_CASE("many voxels are said by the box they are in, and listed", "[ui][puzzledigest]") {
  Doc doc;
  auto d = doc.edit([](puzzle_c & p) {
    for (unsigned int x = 0; x < 4; x++)
      p.getShape(1)->setState(x, 1 + x % 2, 3, voxel_c::VX_FILLED);
  });
  CHECK(d.headline == "S2: +4 fixed voxels (Default) within (0, 1, 3) – (3, 2, 3)");
  CHECK(says(d, "S2: +4 fixed voxels (Default)", "(0, 1, 3), (2, 1, 3), (1, 2, 3), (3, 2, 3)"));
  // a list of thousands helps nobody
  d = doc.edit([](puzzle_c & p) {
    p.addShape(6, 6, 6);
  });
  d = doc.edit([](puzzle_c & p) { p.getShape(4)->setAll(voxel_c::VX_FILLED); });
  CHECK(d.headline == "S5: +216 fixed voxels (Default) within (0, 0, 0) – (5, 5, 5)");
  REQUIRE(d.details.size() == 2);
  CHECK(d.details[1].value.ends_with(", and 116 more"));
}

TEST_CASE("shapes added, deleted and moved are the right ones", "[ui][puzzledigest]") {
  Doc doc;
  CHECK(doc.edit([](puzzle_c & p) { duplicateShape(p, 2); }).headline == "Shape S5 added, a copy of S3");

  // S3 and S5 are alike: the one deleted is named
  auto d = doc.edit([](puzzle_c & p) { deleteShape(p, 2); });
  CHECK(d.headline == "Shape S3 deleted");
  CHECK(says(d, "P1", "lost its piece S3 × 1"));
  CHECK(d.details.size() == 2);              // the other pieces' new numbers are no change

  d = doc.edit([](puzzle_c & p) { moveShape(p, 3, 1); }, 1);
  CHECK(d.headline == "Shape S4 moved to S2");
  CHECK(d.details.size() == 1);
  // neighbours changed places: the selected one is said to have moved
  CHECK(doc.edit([](puzzle_c & p) { moveShape(p, 2, 1); }, 1).headline == "Shape S3 moved to S2");
  CHECK(doc.edit([](puzzle_c & p) { moveShape(p, 1, 2); }, 2).headline == "Shape S2 moved to S3");
}

TEST_CASE("an undo and a redo say as much as the edit", "[ui][puzzledigest]") {
  Doc doc;
  doc.edit([](puzzle_c & p) { renameShape(p, 2, "Key"); });
  const auto step = doc.s.currentStep();
  doc.edit([](puzzle_c & p) { deleteShape(p, 2); });
  const auto deleted = doc.s.currentStep();
  CHECK(step != deleted);
  auto d = doc.undo();
  CHECK(doc.s.currentStep() == step);
  CHECK(d.headline == "Shape S3 “Key” added");
  CHECK(says(d, "P1", "S3 “Key” added as a piece, × 1"));
  d = doc.redo();
  CHECK(doc.s.currentStep() == deleted);
  CHECK(d.headline == "Shape S3 “Key” deleted");
}

TEST_CASE("a problem's changes are named one by one", "[ui][puzzledigest]") {
  Doc doc;
  auto d = doc.edit([](puzzle_c & p) { setPieceCount(p, 0, 1, 0, 2); });
  CHECK(d.headline == "P1: S2 × 1 → 0–2");
  CHECK(d.problems);
  CHECK_FALSE(d.entities);
  CHECK(doc.edit([](puzzle_c & p) { setResult(p, 0, 3); }).any());
  CHECK(doc.edit([](puzzle_c & p) { renameProblem(p, 0, "Box"); }).headline == "P1 “Box”: named “Box”");
  CHECK(doc.edit([](puzzle_c & p) { setRotations(p, 0, true); }).headline == "P1 “Box”: pieces may rotate");
  CHECK(doc.edit([](puzzle_c & p) { p.getProblem(0)->setMaxHoles(3); }).headline == "P1 “Box”: most holes no limit → 3");
  CHECK(doc.edit([](puzzle_c & p) { setPieceGroupCount(p, 0, 1, 2, 1); }).headline == "P1 “Box”: S2 groups none → group 2 × 1");
  CHECK(doc.edit([](puzzle_c & p) { newProblem(p); }).headline == "Problem P2 added");
  CHECK(doc.edit([](puzzle_c & p) { moveProblem(p, 1, 0); }, 0).headline == "Problem P2 moved to P1");
  CHECK(doc.edit([](puzzle_c & p) { deleteProblem(p, 0); }).headline == "Problem P1 deleted");
}

TEST_CASE("a deleted colour renumbers the others, which is no recolouring", "[ui][puzzledigest]") {
  Doc doc;
  doc.edit([](puzzle_c & p) {
    p.addColor(255, 0, 0);
    p.addColor(0, 255, 0);
    p.getShape(1)->setColor(0, 0, 0, 1);
    p.getShape(2)->setColor(0, 0, 0, 2);
    setColourRule(p, 0, 2, 2, true);
  });
  const auto d = doc.edit([](puzzle_c & p) { p.removeColor(1); });
  CHECK(d.headline == "Colour C1 #ff0000 deleted");
  CHECK(d.details.size() == 1);
  const auto back = doc.undo();
  CHECK(back.headline == "Colour C1 #ff0000 added");
  CHECK(says(back, "S2", "1 recoloured Default → C1 at (0, 0, 0)"));   // its voxel had the colour
  CHECK_FALSE(says(back, "S3", "1 recoloured"));
}

TEST_CASE("solutions an edit drops and an undo brings back are counted", "[ui][puzzledigest]") {
  DocumentSession s;
  REQUIRE(s.load("examples/PelikanBurr.xmpuzzle").ok);
  const unsigned int saved = s.puzzle().getProblem(0)->getNumberOfSavedSolutions();
  REQUIRE(saved > 0);
  PuzzleDigest was = digestOf(s.puzzle());
  const unsigned int part = s.puzzle().getProblem(0)->getShapeIdOfPart(0);
  s.editVoxels(puzzleHistory_c::AK_ENTITIES_TRANSFORM, part, { part }, [part](puzzle_c & p) {
    voxel_c * v = p.getShape(part);
    for (unsigned int i = 0; i < v->getXYZ(); i++)
      if (v->getState(i) == voxel_c::VX_FILLED) {
        v->setState(i, voxel_c::VX_EMPTY);
        return true;
      }
    return false;
  });
  PuzzleDigest now = digestOf(s.puzzle(), &was, int(part));
  PuzzleDiff d = diffOf(was, now);
  CHECK(d.solutionsLost == long(saved));
  CHECK(d.entities);
  s.undo();
  d = diffOf(now, digestOf(s.puzzle(), &now));
  CHECK(d.solutionsBack == long(saved));
  CHECK(d.solutionsLost == 0);
}

TEST_CASE("numbers and colours as the log writes them", "[ui][puzzledigest]") {
  CHECK(shortNumber(0.02) == "0.02");
  CHECK(shortNumber(0) == "0");
  CHECK(shortNumber(0.0084) == "0.0084");
  CHECK(shortNumber(1) == "1");
  CHECK(colourHex(0x0080FF) == "#ff8000");
}
