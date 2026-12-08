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
#ifndef BURRTOOLS_IO_XMPUZZLE_V3_MODEL_H
#define BURRTOOLS_IO_XMPUZZLE_V3_MODEL_H

/* The v3 puzzle file format as plain values (design/2026-11-22-xml-format-v3.md,
 * section 3): one struct per element, nothing of the solver's classes. The
 * codec (xmpuzzle_v3.h) reads and writes it, the bridge
 * (xmpuzzle_v3_bridge.h) converts it from and to puzzle_c.
 *
 * Optional attributes the format gives a default for are stored with that
 * default (a missing `k` is 0); optional ones without a default are
 * std::optional. Containers the format writes only when non-empty are
 * plain vectors. */

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace v3 {

/* ---- grids (section 3.3) ---- */

enum class GridId {
  Bricks,
  TriangularPrism,
  HexagonalPrism,
  CairoPrism,
  RhombicTetrahedra,
  OctahedralTetrahedra,
  Spheres,
  Cylinder,
};

/** How placements on a grid name their orientation. */
enum class TurnGroup {
  O,          ///< the 24 cube turns, `rot`
  D6,         ///< the 12 turns of a triangular or hexagonal prism, `rot`
  D4,         ///< the 8 turns of a Cairo prism, `rot`
  Flip,       ///< the identity and the flip of a cylinder, `rot`; turns about the axis are in `t`
  Quaternion, ///< primitive integer quaternions, `q`
};

const char * gridName(GridId g);
std::optional<GridId> gridFromName(std::string_view name);
/** The number of cell kinds K: every cell's k is in [0, K). 0 for a cylinder,
 *  where it is the number of rings (Cylinder::rings). */
unsigned int kindCount(GridId g);
TurnGroup turnGroup(GridId g);

/** The symbolic turn names of a group, the identity first, in the order of
 *  the spec's tables (section 3.8). Empty for TurnGroup::Quaternion. */
std::span<const char * const> turnNames(TurnGroup group);
/** Whether `rot` is a turn of the grid's group (false on spheres). */
bool validTurn(GridId g, std::string_view rot);

using IVec3 = std::array<int, 3>;
using DVec3 = std::array<double, 3>;
/** w x y z */
using IntQuat = std::array<long long, 4>;

/** Primitive (gcd 1), non-zero and with its first non-zero component positive. */
bool canonicalQuaternion(const IntQuat & q);

/** Exact canonical primitive integer quaternion for a named rotation (TurnO
 *  and TurnD4, plus the rational turns of TurnD6); nullopt if unknown or
 *  irrational (such as z60). */
std::optional<IntQuat> namedQuaternion(std::string_view name);

/** Canonical symbolic name of an integer quaternion on grid `g` (TurnO on
 *  bricks/rhombic/tetra-octa/spheres, TurnD4 on Cairo, rational TurnD6 on
 *  triangular/hexagonal prisms); nullopt when the turn has no symbolic name
 *  on `g`. */
std::optional<std::string_view> quaternionName(GridId g, const IntQuat & q);

/** The parameters of a cylinder. Its cells are n = (sector, layer, 0) with
 *  the sector in [0, sectors), k = ring. */
struct Cylinder {
  unsigned int sectors = 6;
  /** the borders of the rings from the inside out, in layer heights */
  std::vector<double> radii;

  unsigned int rings(void) const { return radii.empty() ? 0 : static_cast<unsigned int>(radii.size() - 1); }
};

/* ---- metadata (section 3.2) ---- */

struct Generator {
  std::string name;
  std::optional<std::string> version;
  std::optional<std::string> url;   ///< where the program can be downloaded
};

struct Comment {
  std::string text;
  bool popup = false;
};

struct Meta {
  std::optional<std::string> title;
  std::optional<std::string> author;
  std::optional<Generator> generator;
  std::optional<Comment> comment;
};

/* ---- physical model (per problem), colours, shapes (sections 3.4 to 3.6) ---- */

struct PhysicalModel {
  double play = 0.002;
  double bevel = 0.03;
};

struct Color {
  std::string id;
  std::uint32_t rgb = 0;   ///< 0xRRGGBB
  std::optional<std::string> name;
};

enum class CellState { Filled, Variable };

/** A `<cell>`: one cell (n, k) of a shape. */
struct ShapeCell {
  IVec3 n = {0, 0, 0};
  unsigned int k = 0;
  CellState state = CellState::Filled;
  std::optional<std::string> color;
};

/** An arbitrary GUI-specific parameter stored inside `<workspace>`. */
struct WorkspaceParam {
  std::string name;
  std::string value;
};

/** Optional editor workspace metadata for a shape: an optional lattice box
 *  `[n, n + size)` (used on bricks) and/or arbitrary GUI `<param>` entries
 *  (e.g. for hexagonal or Cairo grids where a box does not fit). */
struct Workspace {
  std::optional<IVec3> n;
  std::optional<IVec3> size;
  std::vector<WorkspaceParam> params;
};

struct Shape {
  std::string id;
  std::optional<Workspace> workspace;
  std::optional<std::string> name;
  int weight = 1;   ///< any int: released BurrTools let it go to 0 and below
  std::vector<ShapeCell> cells;
};

/* ---- problems (section 3.7) ---- */

struct PartGroup {
  std::string id;
  unsigned int count = 1;
};

struct Part {
  std::string id;
  std::string shape;
  /** count="N" is min == max == N; a range has min < max */
  unsigned int min = 1;
  unsigned int max = 1;
  std::vector<PartGroup> groups;

  bool fixedCount(void) const { return min == max; }
};

struct ColorRule {
  std::string piece;
  std::string result;
};

enum class SolveState { Solving, Solved, Unknown };

struct SolveStatus {
  SolveState state = SolveState::Solved;
  std::uint64_t assemblies = 0;
  std::uint64_t solutions = 0;
  double elapsedSeconds = 0;
  /** whether the search took turns into account (and so its results
   *  depend on the physical model); none when unknown */
  std::optional<bool> turns;
};

/* ---- assemblies (section 3.8) ---- */

struct Place {
  std::string id;
  std::string part;
  std::optional<std::string> rot;   ///< finite-turn grids
  std::optional<IntQuat> q;         ///< spheres
  IVec3 t = {0, 0, 0};
};

struct Assembly {
  std::vector<Place> places;
};

struct PendingItem {
  std::optional<std::uint64_t> assemblySeq;
  Assembly assembly;
};

struct Resume {
  std::string engine;
  /** off, fast, balanced, slow or mixed: the rotation mode the paused
   *  search ran with; none when unknown */
  std::optional<std::string> rotationMode;
  std::uint64_t nextSeq = 1;
  std::optional<std::string> state;
  std::vector<PendingItem> pending;
};

/* ---- solutions and disassemblies (section 3.9) ---- */

struct PlayBound {
  double lower = 0, upper = 0, atBevel = 0;
};

struct BevelBound {
  double lower = 0, upper = 0, atPlay = 0;
};

struct Clearance {
  std::optional<PlayBound> play;
  std::optional<BevelBound> bevel;
};

using PieceList = std::vector<std::string>;

struct Slide {
  PieceList pieces;
  IVec3 dn = {0, 0, 0};
};

struct Turn {
  PieceList pieces;
  unsigned int axis = 0;          ///< 0 = x, 1 = y, 2 = z
  double pivotU = 0, pivotV = 0;
  double angle = 90;              ///< degrees
  /** theta du dv (theta in degrees), from (0, 0, 0) to (angle, 0, 0);
   *  empty when the file omits `<waypoints>` (the pure turn) */
  std::vector<DVec3> waypoints;
};

/** One atomic sub-move (slide or turn) of a single piece group. */
using SubMove = std::variant<Slide, Turn>;

/** Simultaneous coordinated step: two or more disjoint piece groups moving
 *  along different slides or turns in the same step (`<step>`). */
struct CoordinatedStep {
  std::vector<SubMove> moves;
};

/** One move of a stage: a single slide, a single turn, or a coordinated step. */
using Move = std::variant<Slide, Turn, CoordinatedStep>;

/** The stage's last move: these pieces leave along dn, the rest stays. On a
 *  cylinder they can also leave across the axis, outward: in the direction
 *  of that many half sectors from where sector 0 starts; dn is then zero. */
struct Exit {
  PieceList pieces;
  IVec3 dn = {0, 0, 0};
  std::optional<unsigned int> outward = std::nullopt;
};

struct Stage {
  PieceList pieces;
  std::vector<Move> moves;
  Exit exit;
  /** at most two: one for the exit's pieces, one for the rest */
  std::vector<Stage> children;
};

struct Disassembly {
  std::optional<Stage> root;    ///< none: a 0-move disassembly
};

/** Which part of its parent's separation a summary node describes. */
enum class SummaryPart { Exit, Rest };

struct SummaryNode {
  SummaryPart part = SummaryPart::Rest;   ///< not for the root
  unsigned int moves = 1;                 ///< the moves and the exit
  unsigned int rotations = 0;             ///< moves that are turns
  std::vector<SummaryNode> children;      ///< at most one per part
};

struct DisassemblySummary {
  std::optional<SummaryNode> root;   ///< none: a 0-move disassembly
};

struct Solution {
  std::optional<std::uint64_t> assemblySeq;
  std::optional<std::uint64_t> solutionSeq;
  std::optional<Clearance> clearance;
  Assembly assembly;
  /** at most one of the two */
  std::optional<Disassembly> disassembly;
  std::optional<DisassemblySummary> summary;
};

struct Problem {
  std::string id;
  std::optional<std::string> name;
  std::optional<std::uint64_t> maxHoles;
  /** the pieces may turn as well as slide (section 3.7); unset: the file
   *  does not say, and results that turned pieces say yes */
  std::optional<bool> rotations;
  /** the play and bevel the problem's pieces are made with (section 3.4) */
  std::optional<PhysicalModel> physicalModel;
  std::optional<std::string> result;
  std::vector<Part> parts;
  std::vector<ColorRule> colorRules;
  /* the results (in the file in <results version="...">) */
  std::optional<SolveStatus> solveStatus;
  std::optional<Resume> resume;     ///< only with SolveState::Solving
  std::vector<Solution> solutions;
  /** the version of a `<results>` section newer than this reader's: none
   *  of it is read, and the problem has no results (section 2.3); never
   *  written */
  std::optional<std::uint64_t> skippedResults;
};

/* ---- the document (section 3.1) ---- */

struct Document {
  std::optional<Meta> meta;
  GridId grid = GridId::Bricks;
  std::optional<Cylinder> cylinder;   ///< exactly with GridId::Cylinder
  std::vector<Color> colors;
  std::vector<Shape> shapes;
  std::vector<Problem> problems;
};

} // namespace v3

#endif
