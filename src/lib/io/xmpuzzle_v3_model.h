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
  RhombicTetrahedra,
  OctahedralTetrahedra,
  Spheres,
};

/** How placements on a grid name their orientation. */
enum class TurnGroup {
  O,          ///< the 24 cube turns, `rot`
  D6,         ///< the 12 turns of the triangular prism, `rot`
  Quaternion, ///< primitive integer quaternions, `q`
};

const char * gridName(GridId g);
std::optional<GridId> gridFromName(std::string_view name);
/** The number of cell kinds K: every cell's k is in [0, K). */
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

/** On spheres the 24 cube turns go by their TurnO names as well: the
 *  quaternion of a name, none if unknown. */
std::optional<IntQuat> namedQuaternion(std::string_view name);

/** The TurnO name of a sphere turn, none if it is no cube turn. */
std::optional<std::string_view> quaternionName(const IntQuat & q);

/* ---- metadata (section 3.2) ---- */

struct Generator {
  std::string name;
  std::optional<std::string> version;
};

struct Comment {
  std::string text;
  bool popup = false;
};

struct Meta {
  std::optional<Generator> generator;
  std::optional<Comment> comment;
};

/* ---- physical model (per problem), colours, shapes (sections 3.4 to 3.6) ---- */

struct PhysicalModel {
  double play = 0;
  double bevel = 0;
};

struct Color {
  std::string id;
  std::uint32_t rgb = 0;   ///< 0xRRGGBB
};

enum class CellState { Filled, Variable };

/** Cells of one kind: the cell (n, k), in the file its `position` and
 *  `kind`, or an area, every cell (m, k) with
 *  n <= m < n + size in each coordinate. A `<cell>` or `<cellArea>` element
 *  lists several kinds when that is all they differ in: the reader makes one
 *  ShapeCell of each, the writer puts them together. An area can stand for
 *  millions of cells, so what reads them goes by areas where it can. */
struct ShapeCell {
  IVec3 n = {0, 0, 0};
  unsigned int k = 0;
  CellState state = CellState::Filled;
  std::optional<std::string> color;
  IVec3 size = {1, 1, 1};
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

/** A part's membership of a group: a `<member>` of a
 *  `<group>` in the problem's `<goal>`. */
struct PartGroup {
  std::string id;
  unsigned int count = 1;
};

struct Part {
  std::string id;
  std::string shape;
  /** a fixed number, written as count="N", is min == max */
  unsigned int min = 1;
  unsigned int max = 1;
  std::vector<PartGroup> groups;

  bool fixedCount(void) const { return min == max; }
};

struct ColorRule {
  std::string pieceColor;
  std::string assembledColor;
};

enum class SolveState { Solving, Solved, Unknown };

struct SolveStatus {
  SolveState state = SolveState::Solved;
  std::uint64_t assemblies = 0;
  std::uint64_t solutions = 0;
  double elapsedSeconds = 0;
  /** whether the search took turns into account (and so its results
   *  depend on the physical model); none when unknown */
  std::optional<bool> rotations;
};

/** `<solverSettings>`: what the search was run with. */
struct SolverSettings {
  /** all of them in the file, or none */
  struct Search {
    bool disassemble = false;
    bool keepDisassemblies = true;
    bool countOnly = false;
    bool thoroughRotationCheck = false;
    std::string sort = "found";     ///< found, moves, level or pieces
    std::uint32_t limit = 1;
    std::uint32_t keepEvery = 1;
  };
  /** off, fast, balanced, slow or mixed; none when unknown */
  std::optional<std::string> rotationMode;
  std::optional<Search> search;
};

/* ---- assemblies (section 3.8) ---- */

/** A `<piece>` of an `<assembly>`: one placed copy of a part. */
struct Place {
  std::string id;
  std::string part;
  std::optional<std::string> rot;   ///< finite-turn grids
  std::optional<IntQuat> q;         ///< spheres
  IVec3 t = {0, 0, 0};              ///< `shift`: added after the turn
};

struct Assembly {
  std::vector<Place> places;
};

struct PendingItem {
  Assembly assembly;
};

struct Resume {
  std::string engine;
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

/** Simultaneous coordinated step: two or more disjoint piece groups sliding
 *  along different directions in the same step (`<step>`). */
struct CoordinatedStep {
  std::vector<Slide> moves;
};

/** One move of a disassembly: a single slide, a single turn, or a coordinated step. */
using Move = std::variant<Slide, Turn, CoordinatedStep>;

/** These pieces leave along dn (`direction`), the others stay. */
struct Exit {
  PieceList pieces;
  IVec3 dn = {0, 0, 0};
};

/** The moves up to an `<exit>`, the `<exit>` itself and, when the pieces that
 *  leave come apart further, their own list, which the file has inside the
 *  `<exit>`. What the others do next is the next Separation of the list. */
struct Separation {
  std::vector<Move> moves;
  Exit exit;
  std::vector<Separation> inside;
};

struct Disassembly {
  std::vector<Separation> separations;   ///< empty: a 0-move disassembly
};

/** An `<exit>` of a summary: a Separation with its moves only counted. */
struct SummaryExit {
  unsigned int moves = 1;              ///< the moves and the exit
  unsigned int rotations = 0;          ///< moves that are turns
  std::vector<SummaryExit> inside;     ///< of the pieces that left
};

struct DisassemblySummary {
  std::vector<SummaryExit> exits;   ///< empty: a 0-move disassembly
};

/** One stage of a Difficulty: up to the next piece or group out. */
struct DifficultyStage {
  unsigned int moves = 0;              ///< the shortest way
  double expected = 0;                 ///< the moves of someone who has to find it; at least `moves`
  double choices = 0;                  ///< to choose from at a step of it, on average
  unsigned int positions = 0;          ///< searched
  bool complete = false;               ///< everything was searched
};

/** How hard the assembly is to take apart. */
struct Difficulty {
  bool apart = false;                  ///< every stage ends with something out
  bool turns = false;                  ///< the pieces could turn
  std::vector<DifficultyStage> stages; ///< at least one
};

struct Solution {
  std::optional<std::uint64_t> assemblySeq;
  std::optional<std::uint64_t> solutionSeq;
  std::optional<Clearance> clearance;
  Assembly assembly;
  /** at most one of the two */
  std::optional<Disassembly> disassembly;
  std::optional<DisassemblySummary> summary;
  std::optional<Difficulty> difficulty;
};

/** The one problem type of version 3: the pieces make a shape and are then
 *  taken apart. Later types come with a later version. */
inline constexpr char problemType[] = "take-apart";

struct Problem {
  std::string id;
  std::optional<std::string> name;
  std::optional<std::uint64_t> maxHoles;
  /** whether the pieces may turn as well as slide (bricks only) */
  bool rotations = false;
  /** the play and bevel the problem's pieces are made with (section 3.4):
   *  always there on bricks, never on the other grids */
  std::optional<PhysicalModel> physicalModel;
  /** the shape the pieces are to make */
  std::optional<std::string> assembled;
  std::vector<Part> parts;
  std::vector<ColorRule> colorRules;
  /* the results (in the file in <results>) */
  std::optional<SolveStatus> solveStatus;
  std::optional<SolverSettings> solverSettings;
  std::optional<Resume> resume;     ///< only with SolveState::Solving
  std::vector<Solution> solutions;
};

/* ---- the document (section 3.1) ---- */

struct Document {
  std::optional<Meta> meta;
  GridId grid = GridId::Bricks;
  std::vector<Color> colors;
  std::vector<Shape> shapes;
  std::vector<Problem> problems;
};

} // namespace v3

#endif
