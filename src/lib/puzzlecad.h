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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#ifndef __PUZZLECAD_H__
#define __PUZZLECAD_H__

#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>

class puzzle_c;

struct puzzlecadOptions_t {
  enum class SelectionMode {
    Problem,          ///< parts of `problemIndex`
    NonResultShapes,  ///< all shapes not used as a problem result
    SingleShape,      ///< only `shapeIndex`
  };

  SelectionMode selection = SelectionMode::Problem;
  unsigned int problemIndex = 0;       ///< 0-based index into puzzle problems
  unsigned int shapeIndex = 0;         ///< 0-based index into puzzle shapes
  bool includeDuplicates = true;       ///< repeat parts according to problem count

  std::optional<double> burrScale;     ///< nullopt = auto (defaultPuzzleCadScale)
  std::optional<double> burrInset;     ///< nullopt = rotation model if set, else omit
  std::optional<double> burrBevel;     ///< nullopt = rotation model if set, else omit
  bool autoLayout = true;              ///< ignored (omitted) for GT_RHOMBIC
  bool unitBeveled = false;
  bool detachedJoints = false;
  bool includeShapeComments = true;    ///< emit `// S1: name` comments
  std::string customHeader;            ///< optional raw header replacing generated vars
};

struct puzzlecadResult_t {
  unsigned int exportedPieces = 0;
  unsigned int skippedEmpty = 0;
  double usedScale = 0.0;
  std::optional<double> usedInset;
  std::optional<double> usedBevel;
  bool insetFromRotationModel = false;
  bool bevelFromRotationModel = false;
};

/**
 * The automatic $burr_scale of `puzzle`: 27 for GT_RHOMBIC, or the bt2scad
 * dimension tier (17/16/14/11) for GT_BRICKS. As in bt2scad, the largest of all
 * non-result shapes decides, whatever is exported, so that pieces exported one
 * at a time fit together. 17 when there are no such shapes.
 */
double defaultPuzzleCadScale(const puzzle_c & puzzle);

/**
 * The $burr_inset and $burr_bevel at the given scale that follow from the
 * rotation model stored for the pieces `options` selects (GT_BRICKS only): the
 * selected problem's; for a single shape that of the problems using it, for all
 * non-result shapes that of all problems. Problems without a stored model don't
 * count. Returns std::nullopt when none is stored, when the problems store
 * different ones, or when the grid is not GT_BRICKS.
 */
std::optional<double> rotationModelPuzzleCadInset(const puzzle_c & puzzle, const puzzlecadOptions_t & options, double scale);
std::optional<double> rotationModelPuzzleCadBevel(const puzzle_c & puzzle, const puzzlecadOptions_t & options, double scale);

/**
 * Read a scale, inset or bevel the user typed. False, with `value` as it was,
 * unless the whole text is one finite number with '.' as its decimal point,
 * whatever the locale.
 */
bool parsePuzzleCadNumber(const std::string & text, double & value);

/**
 * Export the selected pieces of `puzzle` in puzzlecad OpenSCAD format to `out`.
 * Throws std::runtime_error on unsupported grid, invalid indices, variable voxels,
 * nothing but empty shapes selected, or invalid rhombic sub-voxel coordinates.
 */
puzzlecadResult_t exportPuzzleCad(
    const puzzle_c & puzzle,
    const puzzlecadOptions_t & options,
    std::ostream & out,
    const std::string & sourceName = "");

/**
 * Convenience overload that writes to `outputPath`. Throws std::runtime_error when
 * the export is refused or the file cannot be written; either way an existing
 * file stays as it was.
 */
puzzlecadResult_t exportPuzzleCad(
    const puzzle_c & puzzle,
    const puzzlecadOptions_t & options,
    const std::filesystem::path & outputPath,
    const std::string & sourceName = "");

#endif
