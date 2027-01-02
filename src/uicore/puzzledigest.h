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
#ifndef BTUI_PUZZLEDIGEST_H
#define BTUI_PUZZLEDIGEST_H

#include "eventlog.h"

#include "../lib/rotationgeometry.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class puzzle_c;

/* What an edit changed, in words, for the log.
 *
 * The edits are many -- the lists, the voxel editor, the 3D view, the
 * inspector, the Puzzle cards, dialogs, undo and redo -- and each knows only
 * what it was asked to do. Here the puzzle before and after are compared
 * instead: one place says what really changed, every edit is told, a new one
 * too, and an undo as fully as the edit it takes back. */
namespace btui {

  struct ShapeDigest {
    std::string name;
    int weight = 0;
    unsigned int x = 0, y = 0, z = 0;                    ///< the grid
    unsigned int fixed = 0, variable = 0, coloured = 0;  ///< voxels; coloured: not Default
    /* every cell, state and colour, x fastest. Shared, never changed: a
     * digest is copied at each edit, its cells are not. */
    std::shared_ptr<const std::vector<unsigned char>> cells;
    /* the shape object, compared and never followed: which shape is which
     * after one in the middle went */
    const void * identity = nullptr;

    bool sameCells(const ShapeDigest & o) const;
    bool operator==(const ShapeDigest & o) const;        ///< the identity aside
  };

  struct PartDigest {
    unsigned int shape = 0;
    unsigned int min = 0, max = 0;
    std::vector<std::pair<unsigned int, unsigned int>> groups;   ///< group, count
    bool operator==(const PartDigest &) const = default;
  };

  struct ProblemDigest {
    std::string name;
    std::optional<unsigned int> result;
    std::vector<PartDigest> parts;
    std::set<uint32_t> rules;                            ///< colour rules (problem_c::getColorConstraints)
    std::optional<unsigned int> maxHoles;
    bool rotations = false;
    std::optional<std::pair<double, double>> model;      ///< play and bevel, when it stores them
    unsigned int solutions = 0;
    bool searched = false;                               ///< it holds a search, running or over
    const void * identity = nullptr;
    bool operator==(const ProblemDigest & o) const;      ///< identity and solutions aside
  };

  struct PuzzleDigest {
    std::vector<ShapeDigest> shapes;
    std::vector<uint32_t> colours;                       ///< R | G<<8 | B<<16
    std::vector<ProblemDigest> problems;
  };

  /* The digest of a puzzle. `was` and `shape`: only this shape's voxels can
   * have changed since `was` was taken, so the others' cells are taken from
   * it (a paint stroke in a puzzle of many big shapes); -1: any can. */
  PuzzleDigest digestOf(const puzzle_c & p, const PuzzleDigest * was = nullptr, int shape = -1);
  /* only the problems again: the solver changed what they hold */
  void refreshProblems(PuzzleDigest & d, const puzzle_c & p);

  struct PuzzleDiff {
    std::string headline;               ///< empty when nothing changed
    std::vector<LogDetail> details;     ///< a line for each change, and where the puzzle stands now
    bool entities = false;              ///< shapes or colours changed
    bool problems = false;              ///< what a problem holds changed
    long solutionsLost = 0, solutionsBack = 0;
    bool any(void) const { return !headline.empty(); }
  };
  /* `selected`: the shape or problem the edit left selected, which of two
   * that changed places is said to have moved; -1 unknown */
  PuzzleDiff diffOf(const PuzzleDigest & before, const PuzzleDigest & after, int selected = -1);

  /* "S3 “Key”", "P1" */
  std::string shapeTitle(int position, const std::string & name);
  std::string problemTitle(int position, const std::string & name);
  /* "#ff8000" */
  std::string colourHex(uint32_t c);
  /* a play or bevel: as few digits as say it, "0.02" */
  std::string shortNumber(double v);
}

#endif
