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

/* Export BurrTools puzzles to puzzlecad OpenSCAD (.scad) format.
 * Targets puzzlecad (Copyright (c) 2019-2022 Aaron Siegel, MIT license),
 * https://github.com/aaron-siegel/puzzlecad
 */
#include "puzzlecad.h"

#include "gridtype.h"
#include "problem.h"
#include "puzzle.h"
#include "voxel.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

struct selectedPiece_t {
  unsigned int shapeId = 0;
  const voxel_c * shape = nullptr;
  unsigned int copies = 1;
  unsigned int minCount = 1;
  unsigned int maxCount = 1;
};

struct selectionResult_t {
  std::vector<selectedPiece_t> pieces;
  unsigned int skippedEmpty = 0;
};

std::string formatNumber(double value) {
  /* Use C locale so decimal separator is always '.' regardless of user locale. */
  std::ostringstream ss;
  ss.imbue(std::locale::classic());
  ss << std::setprecision(6) << value;
  return ss.str();
}

std::string sanitizeComment(const std::string & s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '\r' || c == '\n')
      out.push_back(' ');
    else
      out.push_back(c);
  }
  return out;
}

/* The shapes that are the result of a problem: what the pieces make, not pieces. */
std::set<unsigned int> resultShapes(const puzzle_c & puzzle) {
  std::set<unsigned int> ids;
  for (unsigned int p = 0; p < puzzle.getNumberOfProblems(); p++) {
    const problem_c * prob = puzzle.getProblem(p);
    if (prob->resultValid()) {
      ids.insert(prob->getResultId());
    }
  }
  return ids;
}

selectionResult_t collectPieces(const puzzle_c & puzzle, const puzzlecadOptions_t & options) {
  selectionResult_t res;

  auto addShape = [&](unsigned int shapeId, unsigned int copies, unsigned int minCount, unsigned int maxCount) {
    const voxel_c * v = puzzle.getShape(shapeId);
    if (v->countState(voxel_c::VX_VARIABLE) > 0) {
      throw std::runtime_error("Shapes with variable voxels cannot be exported");
    }
    if (v->countState(voxel_c::VX_FILLED) == 0) {
      res.skippedEmpty++;
      return;
    }
    res.pieces.push_back({ shapeId, v, copies, minCount, maxCount });
  };

  switch (options.selection) {
    case puzzlecadOptions_t::SelectionMode::Problem: {
      if (puzzle.getNumberOfProblems() == 0) {
        throw std::runtime_error("Puzzle has no problems");
      }
      if (options.problemIndex >= puzzle.getNumberOfProblems()) {
        throw std::runtime_error("Problem index out of range");
      }
      const problem_c * prob = puzzle.getProblem(options.problemIndex);
      for (unsigned int part = 0; part < prob->getNumberOfParts(); part++) {
        const unsigned int shapeId = prob->getShapeIdOfPart(part);
        const unsigned int minC = prob->getPartMinimum(part);
        const unsigned int maxC = prob->getPartMaximum(part);
        if (maxC == 0) continue;
        const unsigned int copies = options.includeDuplicates ? maxC : 1;
        addShape(shapeId, copies, minC, maxC);
      }
      break;
    }

    case puzzlecadOptions_t::SelectionMode::NonResultShapes: {
      const std::set<unsigned int> resultIds = resultShapes(puzzle);
      for (unsigned int s = 0; s < puzzle.getNumberOfShapes(); s++) {
        if (resultIds.count(s) == 0) {
          addShape(s, 1, 1, 1);
        }
      }
      break;
    }

    case puzzlecadOptions_t::SelectionMode::SingleShape: {
      if (options.shapeIndex >= puzzle.getNumberOfShapes()) {
        throw std::runtime_error("Shape index out of range");
      }
      addShape(options.shapeIndex, 1, 1, 1);
      break;
    }
  }

  return res;
}

std::string rectilinearPieceToString(const voxel_c & v) {
  const unsigned int bx1 = v.boundX1();
  const unsigned int bx2 = v.boundX2();
  const unsigned int by1 = v.boundY1();
  const unsigned int by2 = v.boundY2();
  const unsigned int bz1 = v.boundZ1();
  const unsigned int bz2 = v.boundZ2();

  std::string out = "    [ ";
  for (unsigned int z = bz1; z <= bz2; z++) {
    out.push_back('"');
    for (unsigned int y = by1; y <= by2; y++) {
      for (unsigned int x = bx1; x <= bx2; x++) {
        out.push_back(v.getState(x, y, z) == voxel_c::VX_FILLED ? 'x' : '.');
      }
      if (y < by2) {
        out.push_back('|');
      }
    }
    out.push_back('"');
    if (z < bz2) {
      out += ",\n      ";
    }
  }
  out += " ]";
  return out;
}

/* Rhombic 5x5x5 sub-voxel mapping to puzzlecad's 6 faces x 4 edge-tetrahedra.
 * Directions order matches puzzlecad: z-, y-, x-, x+, y+, z+.
 */
constexpr std::array<const char *, 6> kDirections = { "z-", "y-", "x-", "x+", "y+", "z+" };

constexpr int directionAxis(const char * dir) {
  return dir[0] == 'x' ? 0 : (dir[0] == 'y' ? 1 : 2);
}

constexpr int directionsToCoord(const char * primary, const char * secondary, int axis) {
  if (directionAxis(primary) == axis) {
    return primary[1] == '-' ? 0 : 4;
  }
  if (directionAxis(secondary) == axis) {
    return secondary[1] == '-' ? 1 : 3;
  }
  return 2;
}

/* Map (localX, localY, localZ) in [0..4]^3 to:
 *   faceIndex in [0..5], edgeIndex in [0..3], or -1 if invalid sub-voxel.
 */
struct rhombicLookup_t {
  int face[5][5][5];
  int edge[5][5][5];
  const char * name[6][4];

  rhombicLookup_t() {
    for (int z = 0; z < 5; z++)
      for (int y = 0; y < 5; y++)
        for (int x = 0; x < 5; x++) {
          face[z][y][x] = -1;
          edge[z][y][x] = -1;
        }
    for (int f = 0; f < 6; f++) {
      int e = 0;
      for (int s = 0; s < 6; s++) {
        if (directionAxis(kDirections[f]) != directionAxis(kDirections[s])) {
          const int x = directionsToCoord(kDirections[f], kDirections[s], 0);
          const int y = directionsToCoord(kDirections[f], kDirections[s], 1);
          const int z = directionsToCoord(kDirections[f], kDirections[s], 2);
          face[z][y][x] = f;
          edge[z][y][x] = e;
          name[f][e] = kDirections[s];
          e++;
        }
      }
    }
  }
};

const rhombicLookup_t & rhombicLookup() {
  static const rhombicLookup_t table;
  return table;
}

/* A full cube is "x"; with spellOutFull it lists its six face pyramids instead. */
std::string rhombicCellToString(const voxel_c & v, unsigned int baseX, unsigned int baseY, unsigned int baseZ,
                                bool spellOutFull) {
  const auto & lut = rhombicLookup();
  unsigned int faceMask[6] = { 0, 0, 0, 0, 0, 0 };
  unsigned int totalFilled = 0;

  for (unsigned int dz = 0; dz < 5; dz++) {
    const unsigned int z = baseZ + dz;
    if (z >= v.getZ()) continue;
    for (unsigned int dy = 0; dy < 5; dy++) {
      const unsigned int y = baseY + dy;
      if (y >= v.getY()) continue;
      for (unsigned int dx = 0; dx < 5; dx++) {
        const unsigned int x = baseX + dx;
        if (x >= v.getX()) continue;
        if (v.getState(x, y, z) == voxel_c::VX_FILLED) {
          const int f = lut.face[dz][dy][dx];
          const int e = lut.edge[dz][dy][dx];
          if (f < 0 || e < 0) {
            throw std::runtime_error(
                "Invalid rhombic voxel coordinate (" + std::to_string(x) + "," +
                std::to_string(y) + "," + std::to_string(z) + ")");
          }
          faceMask[f] |= (1u << e);
          totalFilled++;
        }
      }
    }
  }

  if (totalFilled == 0) {
    return ".";
  }
  if (totalFilled == 24 && !spellOutFull) {
    return "x";
  }

  std::vector<std::string> components;
  for (int f = 0; f < 6; f++) {
    if (faceMask[f] == 0xFu) {
      components.emplace_back(kDirections[f]);
    } else if (faceMask[f] != 0) {
      for (int e = 0; e < 4; e++) {
        if (faceMask[f] & (1u << e)) {
          components.push_back(std::string(kDirections[f]) + lut.name[f][e]);
        }
      }
    }
  }

  if (components.size() == 1) {
    return "x{components=" + components[0] + "}";
  }

  std::string res = "x{components={";
  for (size_t i = 0; i < components.size(); i++) {
    if (i > 0) res.push_back(',');
    res += components[i];
  }
  res += "}}";
  return res;
}

std::string rhombicPieceToString(const voxel_c & v) {
  const unsigned int cx1 = v.boundX1() / 5;
  const unsigned int cx2 = v.boundX2() / 5;
  const unsigned int cy1 = v.boundY1() / 5;
  const unsigned int cy2 = v.boundY2() / 5;
  const unsigned int cz1 = v.boundZ1() / 5;
  const unsigned int cz2 = v.boundZ2() / 5;

  /* puzzlecad renders a piece that lists no components at all as a rectilinear
   * one: with another bevel, and 0.01 mm too large on each side and without any
   * bevel at inset 0. One cube that lists its components makes it a diagonal
   * piece, like its neighbours; the other cubes can then stay "x". */
  bool spellOutFull = true;
  for (unsigned int cz = cz1; cz <= cz2; cz++)
    for (unsigned int cy = cy1; cy <= cy2; cy++)
      for (unsigned int cx = cx1; cx <= cx2; cx++)
        if (rhombicCellToString(v, cx * 5, cy * 5, cz * 5, false).size() > 1)
          spellOutFull = false;

  std::string out = "    [ ";
  for (unsigned int cz = cz1; cz <= cz2; cz++) {
    out.push_back('"');
    for (unsigned int cy = cy1; cy <= cy2; cy++) {
      for (unsigned int cx = cx1; cx <= cx2; cx++) {
        const std::string cell = rhombicCellToString(v, cx * 5, cy * 5, cz * 5, spellOutFull);
        if (cell != ".")
          spellOutFull = false;
        out += cell;
      }
      if (cy < cy2) {
        out.push_back('|');
      }
    }
    out.push_back('"');
    if (cz < cz2) {
      out += ",\n      ";
    }
  }
  out += " ]";
  return out;
}

/* Put `text` in `path`, whole or not at all: written beside it and renamed over
 * it, so a full disk part way leaves an existing file as it was. */
void writeWholeFile(const std::filesystem::path & path, const std::string & text) {
  namespace fs = std::filesystem;

  auto shown = [&] {
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
  };
  auto write = [&](const fs::path & to) {
    std::ofstream ofs(to, std::ios::binary | std::ios::trunc);
    if (!ofs) {
      throw std::runtime_error("Could not open file for writing: " + shown());
    }
    ofs << text;
    ofs.close();        // a full disk may show only here
    return !ofs.fail();
  };

  std::error_code ec;
  // through a link: the file it names is replaced, not the link
  const fs::path target = fs::is_symlink(path, ec) ? fs::weakly_canonical(path) : path;
  const fs::file_status old = fs::status(target, ec);

  if (fs::exists(old) && !fs::is_regular_file(old)) {
    // a device or a pipe (/dev/stdout) has nothing to keep and cannot be replaced
    if (!write(target)) {
      throw std::runtime_error("Could not write file: " + shown());
    }
    return;
  }
  // renaming would replace a write-protected file too
  if (fs::exists(old) && !std::ofstream(target, std::ios::app)) {
    throw std::runtime_error("Could not open file for writing: " + shown());
  }

  fs::path tmp;
  unsigned int n = 0;
  do {
    tmp = target;
    tmp += ".tmp" + std::to_string(n++);
  } while (fs::exists(fs::symlink_status(tmp, ec)));

  bool ok = write(tmp);
  if (ok && fs::exists(old)) {
    fs::permissions(tmp, old.permissions(), ec);      // best effort
  }
  if (ok) {
    fs::rename(tmp, target, ec);
    ok = !ec;
  }
  if (!ok) {
    fs::remove(tmp, ec);
    throw std::runtime_error("Could not write file: " + shown());
  }
}

} // namespace

double defaultPuzzleCadScale(const puzzle_c & puzzle) {
  if (puzzle.getGridType()->getType() == gridType_c::GT_RHOMBIC) {
    return 27.0;
  }

  const std::set<unsigned int> resultIds = resultShapes(puzzle);
  unsigned int maxDim = 0;
  for (unsigned int s = 0; s < puzzle.getNumberOfShapes(); s++) {
    const voxel_c & v = *puzzle.getShape(s);
    if (resultIds.count(s) != 0 || v.countState(voxel_c::VX_FILLED) == 0) continue;
    maxDim = std::max(maxDim, v.boundX2() - v.boundX1() + 1);
    maxDim = std::max(maxDim, v.boundY2() - v.boundY1() + 1);
    maxDim = std::max(maxDim, v.boundZ2() - v.boundZ1() + 1);
  }

  if (maxDim <= 3) return 17.0;
  if (maxDim == 4) return 16.0;
  if (maxDim == 5) return 14.0;
  return 11.0;
}

bool parsePuzzleCadNumber(const std::string & text, double & value) {
  if (text.empty() || std::isspace(static_cast<unsigned char>(text[0])))
    return false;
  /* not std::from_chars: its floating-point overload needs macOS 26 */
  std::istringstream in(text);
  in.imbue(std::locale::classic());
  double v = 0;
  in >> v;
  if (in.fail() || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(v))
    return false;
  value = v;
  return true;
}

/* the model stored for the selected pieces (see rotationModelPuzzleCadInset) */
static std::optional<rotationGeometry::model_t> selectedRotationModel(const puzzle_c & puzzle, const puzzlecadOptions_t & options) {
  if (puzzle.getGridType()->getType() != gridType_c::GT_BRICKS)
    return std::nullopt;

  std::optional<rotationGeometry::model_t> found;
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++) {
    const problem_c & pr = *puzzle.getProblem(i);
    if (options.selection == puzzlecadOptions_t::SelectionMode::Problem && i != options.problemIndex)
      continue;
    if (options.selection == puzzlecadOptions_t::SelectionMode::SingleShape && !pr.usesShape(options.shapeIndex))
      continue;
    const auto & model = pr.getRotationModel();
    if (!model)
      continue;
    if (found && (found->play != model->play || found->chamfer != model->chamfer))
      return std::nullopt;
    found = model;
  }
  return found;
}

std::optional<double> rotationModelPuzzleCadInset(const puzzle_c & puzzle, const puzzlecadOptions_t & options, double scale) {
  const auto model = selectedRotationModel(puzzle, options);
  if (!model)
    return std::nullopt;
  return 0.5 * model->play * scale;
}

std::optional<double> rotationModelPuzzleCadBevel(const puzzle_c & puzzle, const puzzlecadOptions_t & options, double scale) {
  const auto model = selectedRotationModel(puzzle, options);
  if (!model)
    return std::nullopt;
  return model->chamfer * scale * std::sqrt(2.0);
}

puzzlecadResult_t exportPuzzleCad(
    const puzzle_c & puzzle,
    const puzzlecadOptions_t & options,
    std::ostream & out,
    const std::string & sourceName)
{
  const gridType_c * grid = puzzle.getGridType();
  if ((grid->getCapabilities() & gridType_c::CAP_PUZZLECADEXPORT) == 0) {
    throw std::runtime_error("This grid type does not support puzzlecad export (only Bricks and Rhombic are supported)");
  }

  if (options.burrScale && !(std::isfinite(*options.burrScale) && *options.burrScale > 0.0)) {
    throw std::runtime_error("Scale must be positive");
  }
  if (options.burrInset && !std::isfinite(*options.burrInset)) {
    throw std::runtime_error("Inset must be a number");
  }
  if (options.burrBevel && !(std::isfinite(*options.burrBevel) && *options.burrBevel >= 0.0)) {
    throw std::runtime_error("Bevel cannot be negative");
  }

  const gridType_c::gridType gt = grid->getType();
  const selectionResult_t sel = collectPieces(puzzle, options);
  if (sel.pieces.empty()) {
    throw std::runtime_error("There are no pieces to export: the selected shapes are empty");
  }

  puzzlecadResult_t result;
  result.skippedEmpty = sel.skippedEmpty;
  result.usedScale = options.burrScale ? *options.burrScale : defaultPuzzleCadScale(puzzle);

  if (options.burrInset) {
    result.usedInset = *options.burrInset;
  } else if (auto rmInset = rotationModelPuzzleCadInset(puzzle, options, result.usedScale)) {
    result.usedInset = *rmInset;
    result.insetFromRotationModel = true;
  }

  if (options.burrBevel) {
    result.usedBevel = *options.burrBevel;
  } else if (auto rmBevel = rotationModelPuzzleCadBevel(puzzle, options, result.usedScale)) {
    result.usedBevel = *rmBevel;
    result.bevelFromRotationModel = true;
  }

  out << "include <puzzlecad.scad>\n\n";
  if (!sourceName.empty()) {
    out << "// Generated by BurrTools from: " << sanitizeComment(sourceName) << "\n\n";
  } else {
    out << "// Generated by BurrTools\n\n";
  }

  if (!options.customHeader.empty()) {
    out << options.customHeader;
    if (options.customHeader.back() != '\n')
      out << '\n';
  } else {
    out << "require_puzzlecad_version(\"2.0\");\n\n";
    out << "$burr_scale = " << formatNumber(result.usedScale) << ";\n";
    if (result.usedInset) {
      out << "$burr_inset = " << formatNumber(*result.usedInset) << ";\n";
    }
    if (result.usedBevel) {
      out << "$burr_bevel = " << formatNumber(*result.usedBevel) << ";\n";
    }
    if (gt == gridType_c::GT_BRICKS) {
      out << "$auto_layout = " << (options.autoLayout ? "true" : "false") << ";\n";
    }
    if (options.unitBeveled) {
      out << "$unit_beveled = true;\n";
    }
    if (options.detachedJoints) {
      out << "$detached_joints = true;\n";
    }
  }

  out << "\nburr_plate([\n";

  for (const auto & piece : sel.pieces) {
    const std::string pieceStr = (gt == gridType_c::GT_BRICKS)
        ? rectilinearPieceToString(*piece.shape)
        : rhombicPieceToString(*piece.shape);

    if (options.includeShapeComments) {
      out << "    // S" << (piece.shapeId + 1);
      if (!piece.shape->getName().empty()) {
        out << ": " << sanitizeComment(piece.shape->getName());
      }
      if (piece.minCount != piece.maxCount) {
        out << " (count " << piece.minCount << ".." << piece.maxCount << ")";
      } else if (piece.copies > 1) {
        out << " (x" << piece.copies << ")";
      }
      out << "\n";
    }

    for (unsigned int c = 0; c < piece.copies; c++) {
      out << pieceStr << ",\n";
      result.exportedPieces++;
    }
  }

  out << "]);\n";

  if (!out.good()) {
    throw std::runtime_error("Failed to write puzzlecad output");
  }

  return result;
}

puzzlecadResult_t exportPuzzleCad(
    const puzzle_c & puzzle,
    const puzzlecadOptions_t & options,
    const std::filesystem::path & outputPath,
    const std::string & sourceName)
{
  /* the whole text first: a puzzle that cannot be exported must leave an
   * existing file as it was */
  std::ostringstream text;
  const puzzlecadResult_t result = exportPuzzleCad(puzzle, options, text, sourceName);

  writeWholeFile(outputPath, text.str());
  return result;
}
