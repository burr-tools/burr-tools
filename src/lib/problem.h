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
#ifndef __PROBLEM_H__
#define __PROBLEM_H__

/** @ file
 * Contains the definitions for the puzzle problem class
 */
#include "assembler.h"
#include "bt_assert.h"
#include "rotationgeometry.h"
#include "solver/resumedata.h"

#include <stdint.h>
#include <vector>
#include <map>
#include <set>
#include <utility>
#include <string>
#include <mutex>
#include <atomic>
#include <optional>

#include <stdint.h>

class voxel_c;
class separation_c;
class separationInfo_c;
class assembly_c;
class gridType_c;
class puzzle_c;
class part_c;
struct solverSpec_t;
class solution_c;
class xmlWriter_c;
namespace pugi { class xml_node; }
enum rotationMode_e : unsigned char;   // rotationtables.h
struct rotationSettings_t;             // rotationtables.h

/**
 * this state reflects how far we are with solving this problem
 */
typedef enum {
  SS_UNSOLVED,    ///< nothing done yet
  SS_SOLVING,     ///< started and not finished in this state assm must contain the assembler
  SS_SOLVED,      ///< finished, the assembler has been destroyed and all the information is available
  SS_UNKNOWN
} solveState_e;


/**
 * This class defines a problem,
 *
 * It always has to belong to a puzzle and can not be put somewhere else.
 * A puzzle is a collection of shapes and a set of problems associated
 * with these shapes.
 * Each problem defines a solution shape and a set of pieces (multiple
 * occurrences are possible) that need to be assembles into the given solution
 * shape the class also handles the solutions that belong to the problem
 */
namespace v3 { struct BridgeAccess; }

class problem_c {

  friend struct v3::BridgeAccess;   // the v3 file bridge (io/xmpuzzle_v3_bridge.cpp)


private:

  /**
   * the puzzle this problem belongs to, it must always be there
   * a problem can not exist without a puzzle
   */
  puzzle_c & puzzle;

  /**
   * the pieces for this problem and how many of the pieces
   * of each shape are there, the shape class contains indices into the
   * shape list of the puzzle and some counters, ...
   */
  std::vector<std::unique_ptr<part_c>> parts;

  /**
   * the result shape shape as index into the puzzle shapes
   */
  unsigned int result;

  /**
   * (some of) the found solutions. Not all or even none might be
   * in this vector if the user decides to only count, or not keep them
   * all. This vector contains the solutions that were kept
   */
  std::vector<std::unique_ptr<solution_c>> solutions;

  /**
   * guards the solutions vector. The solver thread adds and removes solutions
   * while the GUI thread reads them for display; both must hold this lock.
   * Recursive so that a GUI call already holding it (see lockSolutions) can
   * call the locking mutators below without deadlocking.
   */
  mutable std::recursive_mutex solutionMutex;

  /* solutionsRevision(): one more for every change to the list itself */
  uint64_t solutionsRev = 0;

  /**
   * Opaque saved search state (engine tag, serialised search position, and
   * pending/stashed assemblies salvaged by a pause). Guarded by solutionMutex
   * where accessed concurrently with solving; serialized in save()/load as
   * <assembler> and <stashedAssemblies>.
   *
   * Everything that discards the resume state (removeAllSolutions(),
   * makeUnknown()) clears this; exchangeParts() keeps pending assemblies'
   * piece order in step with solutions.
   */
  resumeData_t resumeData_;

  /**
   * this set contains the pairs of colours that are allowed when a piece
   * is placed. The piece colour is in the high 16 bits, the result colour
   * in the lower 16. As right now only 64 colours are possible this will
   * allow enough space for the future
   */
  std::set<uint32_t> colorConstraints;

  /**
   * if we have started to solve this problem this pointer shows us the corresponding assembler
   * if the pointer is 0 we have never started an assembly process within this session
   * statistics can be found in the assembler, too
   *
   * assmRaw_ mirrors assm.get() atomically for lock-free polling. The
   * assembler is kept here only by front ends that continue a paused search
   * in the same process (problemSolve_c with keepAssembler, the FLTK GUI);
   * a saved file holds resumeData_ instead.
   */
  std::unique_ptr<assembler_c> assm;
  std::atomic<assembler_c *> assmRaw_{nullptr};

  /**
   * the name of the problem, so that the user can easily select one
   * out of a list with names
   */
  std::string name;

  /**
   * this state reflects how far we are with solving this problem
   */
  std::atomic<solveState_e> solveState{SS_UNSOLVED};

  /**
   * Number of found assemblies for the problem.
   *
   * this is independent of the solutions vector, these are the pure numbers.
   * 0xFFFFFFFF stands for too many to count
   */
  std::atomic<unsigned long> numAssemblies{0};

  /**
   * Number of found solutions for the problem.
   *
   * this is independent of the solutions vector, these are the pure numbers.
   * 0xFFFFFFFF stands for too many to count
   */
  std::atomic<unsigned long> numSolutions{0};

  /**
   * the time used up to get to the current state in the solving progress (in seconds)
   */
  std::atomic<unsigned long> usedTime{0};

  /**
   * the rotation mode the solve state was found with (noteSolveRotationMode),
   * unset when unknown; mixed: runs with different modes. In memory only,
   * like the GUI's choice it comes from; saved with the search state
   * (the problem's rotationMode attribute). runRotationMode: the
   * mode of the latest run, which is what a solve state that run starts
   * over (removeAllSolutions) is found with. Guarded by solutionMutex: the
   * solver thread starts over too
   */
  std::optional<rotationMode_e> solveRotationMode;
  std::optional<rotationMode_e> runRotationMode;
  bool solveRotationModeMixed = false;

  /**
   * Whether the pieces of this problem may turn (getRotations), and the
   * play and bevel the turns are checked for (getRotationModel). Both the
   * problem's and saved with it: problems that share shapes may be made
   * differently.
   */
  bool rotations = false;
  std::optional<rotationGeometry::model_t> rotationModel;
  /* the file said whether they may turn (load): nothing is inferred then
   * (adoptPuzzleRotationModel) */
  bool rotationsStated = false;
  /* a solve turned the pieces: a disassembly or a measured play, or a
   * search state found with turns */
  bool turnedBefore(void) const;

  /**
   * number of holes maximally allowed
   * this value *may* be used to limit the number of holes, if you have piece ranges
   * in your puzzle. As soon as there are no piece ranges, this value can be calculated
   * exactly and there is no need to limit the number
   * the value 0xFFFFFFFF is used for undefined maximum number
   */
  unsigned int maxHoles;

  /** called, when the problem gets changed */
  void editProblem(void);

  friend class puzzle_c;

  using preloadedSolutions_t = std::map<std::pair<size_t, size_t>, std::vector<std::unique_ptr<solution_c>>>;

  /** internal constructor used by streaming-chunked puzzle_c::load() */
  problem_c(puzzle_c & puz, const pugi::xml_node & node,
            size_t problemIdx, preloadedSolutions_t * preloadedSolutions);

public:

  /**
   * constructor: create new empty problem for the given puzzle
   */
  problem_c(puzzle_c & puz);
  /**
   * constructor: load a problem from the given XML node for the given puzzle
   */
  problem_c(puzzle_c & puz, const pugi::xml_node & node);
  /**
   * constructor: copy the given problem, except for label and solutions
   */
  problem_c(const problem_c * prob, puzzle_c & puz);

  /**
   * destructor: free all resources
   */
  ~problem_c(void);

  /**
   * save the problem into the returned XML node (version 2 files)
   */
  void save(xmlWriter_c & xml) const;

  /**
   * return the puzzle that this problem belongs to
   */
  const puzzle_c & getPuzzle(void) const { return puzzle; }

  /**
   * return the puzzle that this problem belongs to
   */
  puzzle_c & getPuzzle(void) { return puzzle; }

  /**
   * get the name of the problem.
   */
  const std::string & getName(void) const { return name; }
  /**
   * set the name of the problem.
   */
  void setName(const std::string & nm) { name = nm; }

  /** \name Result shape handling */
  //@{
  /**
   * set the puzzle shape id for the result shape.
   * Make sure that it is valid in the puzzle
   * before this function is called the result shape might be invalid
   */
  void setResultId(unsigned int shape);
  /**
   * clear result to invalid shape
   */
  void clearResult(void);
  /**
   * Check if there is a valid shape set.
   */
  bool resultValid(void) const;
  /**
   * Get the puzzle shape id for the result shape of the problem.
   * Make sure to only call getResultId[Shape] when you know that the shape is valid
   */
  unsigned int getResultId(void) const;

  //@}

  /** \name problem piece handling
   * a problem uses the shapes within the puzzle to define its pieces
   * (you see the distinction, a shape is within the puzzle, a piece within the
   * problem, there can be several pieces of the same shape)
   * each shape has a min and max count attached to define how many times
   * this shape is (may) be used.
   * You also need to separate the shape ID a shape has as index in the puzzle
   * or the shape ID a shape as when it is the x-th shape in the problem.
   * For example shape number 3 defined in the problem may be the first shape in the problem.
   * TODO: try to find a proper name and interface to make sure this is done right.
   */
  //@{
  /**
   * Remove the usage of a shape from a problem.
   *
   * when a shape is removed from the puzzle this function is called, it
   * removes all ocurences of this shape in the problem and also updates
   * the indices because the larger ones have shifted.
   *
   * idx is the shape id form the puzzle, not the index of the shape in the problem.
   */
  void removeShape(unsigned short shapeId);
  /** set the minimum number of times the shape may be used */
  void setShapeMinimum(unsigned int shapeId, unsigned int count);
  /** set the maximum number of times the shape may be used */
  void setShapeMaximum(unsigned int shapeId, unsigned int count);
  /** get the minimum number of times the shape may be used.
   * if the shape is not used in the problem, the function returns 0
   */
  unsigned int getShapeMinimum(unsigned int shapeId) const;
  /** get the maximum number of times the piece may be used.
   * if the shape is not used in the problem, the function returns 0
   */
  unsigned int getShapeMaximum(unsigned int shapeId) const;
  /** find out, if a shape is used in the problem (as piece or as result) */
  bool usesShape(unsigned int shapeId) const;
  /** how many different parts have been used in this problem.
   *
   * This is NOT the number of pieces in the problem
   */
  unsigned int getNumberOfParts(void) const { return parts.size(); }
  /** get the minimum number of times a shape is used.
   * This similar as the getShapeMinimum function but this time
   * the part index is used instead of the shape index
   */
  unsigned int getPartMinimum(unsigned int partId) const;
  /** get the maximum number of times a shape is used.
   * This similar as the getShapeMinimum function but this time
   * the part index instead of the shape index
   */
  unsigned int getPartMaximum(unsigned int partId) const;
  /** get the shape of a piece */
  unsigned int getShapeIdOfPart(unsigned int partId) const;
  /** part number that shape has in this problem
   * The function assumes that the shape is actually used, if
   * not an assert will happen
   */
  unsigned int getPartIdForShape(unsigned int shapeId) const;
  /** get the voxel space for a given part */
  const voxel_c * getPartShape(unsigned int partId) const;
  /** get the voxel space for a given piece */
  voxel_c * getPartShape(unsigned int partId);
  /** swap the 2 parts in the parts list of the problem */
  void exchangeParts(unsigned int partId1, unsigned int partId2);
  /** the 2 shapes have been swapped in the puzzle, swap them here as well */
  void exchangeShapes(unsigned int shapeId1, unsigned int shapeId2);
  //@}

  /** \name find out what puzzle shape is behind a piece number in a given problem */
  //@{
  /** find out how many pieces there are in this problem.
   * This is the maximum valid value for the other 2 functions in this group
   */
  unsigned int getNumberOfPieces(void) const;
  /** find out which part (index in the problem parts) is behind a given piece number */
  unsigned int getPartIdToPieceId(unsigned int pieceId) const;
  /** find out the how manie-th of a part one piece is */
  unsigned int getPartIndexToPieceId(unsigned int pieceId) const;
  //@}

  /** \name edit color placement constraints.
   * the color 0 in this functions is always ignored as the placement
   * of color 0 is always possible
   */
  //@{
  /** allow placing pieces of one color into a result color */
  void allowPlacement(unsigned int pc, unsigned int res);
  /** disallow the placing */
  void disallowPlacement(unsigned int pc, unsigned int res);
  /** check if placing is allowed */
  bool placementAllowed(unsigned int pc, unsigned int res) const;
  /** direct read/write access to the constraint set (used by puzzleHistory_c snapshot/restore) */
  const std::set<uint32_t> & getColorConstraints(void) const { return colorConstraints; }
  void setColorConstraints(std::set<uint32_t> cc) { colorConstraints = std::move(cc); }
  //@}

  /** \name grouping information.
   * these functions can be used to define groups that pieces belong to
   * this information is used when disassembling the puzzle, if all pieces
   * left in one clump belong to the same group the disassembler doesn't try
   * to continue disassembling
   * group 0 is different, it means that the piece doesn't belong to any
   * group and must be single
   * The problem with this are pieces with the same shape. Each of this piece
   * can belong into another group. But the assembler doesn't know about this
   * and will only return one assembly. So the disassembler has to decide
   * which piece belongs to what group
   * all the
   */
  //@{
  /** set the group and a count for the part */
  void setPartGroup(unsigned int part, unsigned short group, unsigned short count);
  /** get the number of groups that a ppart is a member of */
  unsigned short getNumberOfPartGroups(unsigned int part) const;
  /** get the x-th group that a piece is a member of */
  unsigned short getPartGroupId(unsigned int piece, unsigned int groupID) const;
  /** find out how many instances of the piece may be a member of the x-th group */
  unsigned short getPartGroupCount(unsigned int piece, unsigned int groupID) const;
  //@}

  /** \name functions to limit the number of holes a solution is allowed to have. */
  //@{
  /** find out the the number is defined, if not there is no limit */
  bool maxHolesDefined(void) const { return maxHoles != 0xFFFFFFFF; }
  /** get the number (only when it is defined) */
  unsigned int getMaxHoles(void) const { bt_assert(maxHoles != 0xFFFFFFFF); return maxHoles; }
  /** set the number to a valid value */
  void setMaxHoles(unsigned int value) { bt_assert(value < 0xFFFFFFFF); maxHoles = value; }
  /** invalidate the value */
  void setMaxHolesInvalid(void) { maxHoles = 0xFFFFFFFF; }

  /** The problem's pieces changed (setRotationModel): the
   *  solutions become unknown (searchDependsOnRotationModel: unless the
   *  search was made without turns), and when the pieces got tighter (less play
   *  or a smaller bevel, which adds material) the disassemblies that turn
   *  are dropped (their assemblies stay): their turns were only proven for
   *  the old pieces. A disassembly kept only as information cannot tell
   *  whether it turns and stays. */
  void piecesChanged(bool tighter);
  /** whether piecesChanged drops this problem's search state: it has one
   *  (solving or solved) and it was not found with rotation moves off, or
   *  which mode found it is unknown (a file without the problem's
   *  rotationMode, mixed runs) */
  bool searchDependsOnRotationModel(void) const;

  /** Whether the pieces may turn as well as slide: what a front end offers
   *  the turn search for (the Qt GUI); the library solves with turns
   *  whenever it is asked to (rotationContextFor), as burrTxt -R and
   *  Python's solve(rotations=...) do. Cube grids only. */
  bool getRotations(void) const { return rotations; }
  void setRotations(bool on) { rotations = on; }

  /** The pieces' play and bevel (rotationGeometry::model_t) the turns are
   *  checked for, unset for the default (defaultRotationModel, see
   *  rotationModelOf); the STL export makes them and the views' STL style
   *  draws them. */
  const std::optional<rotationGeometry::model_t> & getRotationModel(void) const { return rotationModel; }
  /** Store the model; throws when it is not a valid one (validRotationModel).
   *  Other pieces are an edit of the problem: piecesChanged, when the model
   *  differs from the one in force (tighter when the play or the bevel
   *  shrinks). A front end drops what points into a disassembly first. */
  void setRotationModel(const rotationGeometry::model_t & model);
  /** back to the default model, an edit like setRotationModel */
  void clearRotationModel(void);
  /** the model as loaded or restored, without piecesChanged: for the file
   *  loader and the undo history's snapshots */
  void adoptRotationModel(const std::optional<rotationGeometry::model_t> & model) { rotationModel = model; }
  /** how many disassemblies setRotationModel(model) drops: those that turn,
   *  when the model is tighter */
  unsigned int droppedByRotationModel(const rotationGeometry::model_t & model) const;
  /** whether setRotationModel(model) resets the search
   *  (searchDependsOnRotationModel), when the model differs */
  bool resetByRotationModel(const rotationGeometry::model_t & model) const;
  /** rotationGeometry::minPlay (0.001) <= play < 1 and 0 <= bevel < half the cube */
  static bool validRotationModel(const rotationGeometry::model_t & model);
  /** A file from before the model was the problem's (2026-12) stored one
   *  for the whole puzzle: it becomes this problem's, and the pieces may
   *  rotate when a solve already turned them (a disassembly or a measured
   *  play) or a search state was found with turns, unless the file says
   *  whether they may (rotations="0", which save writes for that case). */
  void adoptPuzzleRotationModel(const std::optional<rotationGeometry::model_t> & model);
  //@}

  /**
   * THE PROBLEM STATE
   *
   * a problem has 4 states:
   * SS_UNSOLVED: fresh puzzle, no solving done
   * SS_SOLVING: solving is in progress, an assembler is present
   * SS_SOLVED: solving has been done, assembly and solution numbers are correct
   * SS_FREESTYLE: no assembler, no assembly and solution number, but some solutions are present
   *
   * you normally start out in SS_UNSOLVED, then start solving and end in solved and then
   * you can reset to unsolved. when you do some editing in solving or in solved state
   * you will end up un FREESTYLE because the already gathered information is likely to
   * be incomplete, but as it is not completely wrong we simply keep it
   *
   * the function resetToUnsolved will reset the problem into the unsolved state, drop all solutions
   * and remove all information
   * Then you call startSolving and progress to solving state
   * Finally finished Solving will end you in solved state
   * There are a lot of other functions that can make you end up in freestyle mode...
   */


  /**
   * remove all known solutions, reset time, counter, assembler.
   * prepare for solving the problem
   * it also removes maybe saved assembler state so that solving starts
   * from the start
   */
  void removeAllSolutions(void);                                             // resetToUnsolved

  /**
   * Everything removeAllSolutions() discards, held whole outside the
   * problem: the kept solutions, the search's resume state (the assembler
   * or its saved position, the stashed assemblies), the counters and the
   * time. An edit that invalidates a problem's solutions can keep this
   * record instead of losing it, so that an undo puts it back (the redesigned
   * GUI's undo history). An empty record is a problem as removeAllSolutions()
   * leaves it.
   */
  struct solveRecord_t {
    std::vector<std::unique_ptr<solution_c>> solutions;
    std::unique_ptr<assembler_c> assm;
    resumeData_t resume;   ///< the saved search state and stashed assemblies
    solveState_e solveState = SS_UNSOLVED;
    unsigned long numAssemblies = 0;
    unsigned long numSolutions = 0;
    unsigned long usedTime = 0;

    solveRecord_t(void);
    ~solveRecord_t(void);
    solveRecord_t(solveRecord_t &&) noexcept;
    solveRecord_t & operator=(solveRecord_t &&) noexcept;

    /** nothing to put back: no solution, no search state, no counts */
    bool empty(void) const;

    /** about how many bytes the record holds: the solutions with their
     *  disassemblies, the stash, the search state */
    size_t memoryBytes(void) const;
  };

  /**
   * Swap this problem's solve record with r: r takes what the problem held,
   * the problem what r held. With an empty r this is removeAllSolutions()
   * that keeps what it removed; swapping the same record back restores it.
   * As removeAllSolutions(), not while a solver works on the problem.
   */
  void swapSolveRecord(solveRecord_t & r);

  /** What the record swapSolveRecord() would take out holds, in bytes
   *  (solveRecord_t::memoryBytes), measured where it is. */
  size_t solveRecordBytes(void) const;

  /**
   * For a puzzle converted to another grid (convertToDescribed()): take
   * orig's solve state, counters, time and rotation-mode record, with the
   * given solutions (orig's, converted to this problem's grid). The search
   * state (assembler state, stashed assemblies) is not taken: a paused
   * search stays SS_SOLVING but cannot be continued, as with a state saved
   * by another version. Only on a problem without results.
   */
  void adoptResults(const problem_c & orig, std::vector<std::unique_ptr<solution_c>> sols);

  /** \name  functions used while solving the puzzle.
   * the assembler engine can be put into the problem to save it together
   * with the problem and later on resume, or even to just pause solving
   * when saved into XML only a string containing assembler dependent information
   * is saved, this information is resurrected when setting the assembler
   */
  //@{
  /** set the assembler.
   *
   * The set assembler will be reset to a saved state, when that information is
   * available. If not simply set the assembler
   *
   * Lifecycle misuse (saved state without SS_SOLVING, or a fresh assembler
   * without SS_UNSOLVED / with nonzero counters) throws assert_exception.
   * Undecodable saved state stays a recoverable error return.
   */
  assembler_c::errState setAssembler(std::unique_ptr<assembler_c> assm);
  /** get the assembler */
  assembler_c * getAssembler(void) { return assmRaw_.load(std::memory_order_acquire); }
  /** get the assembler */
  const assembler_c * getAssembler(void) const { return assmRaw_.load(std::memory_order_acquire); }
  /** Move ownership of the attached assembler out (used by solverSession_c bridge). */
  std::unique_ptr<assembler_c> takeAssembler(void);
  /** Attach an assembler without altering solveState or resumeData_. */
  void installAssembler(std::unique_ptr<assembler_c> a);
  /** Transition SS_UNSOLVED -> SS_SOLVING (idempotent if already SS_SOLVING).
   *  Throws via bt_te if called on SS_SOLVED/SS_UNKNOWN or with nonzero counters. */
  void beginSolving(void);
  /** \name Saved opaque resume data (from solverSession_c::state() or XML load) */
  //@{
  bool hasResumeData(void) const { return resumeData_.hasEngineState(); }
  resumeData_t cloneResumeData(void) const;
  void setResumeData(resumeData_t data);
  resumeData_t takeResumeData(void);
  void clearResumeData(void);
  /** Drop the engine/version bytes while keeping partial results viewable in SS_SOLVING. */
  void discardResumeEngineState(void);
  //@}
  /** call this for each found assembly */
  void incNumAssemblies(void) { bt_assert(solveState == SS_SOLVING); numAssemblies++; }
  /** call this for each found solution */
  void incNumSolutions(void) { bt_assert(solveState == SS_SOLVING); numSolutions++; }
  /** add time used to solve the puzzle (in seconds) the value is added to the already accumulated time. */
  void addTime(unsigned long time) { bt_assert(solveState == SS_SOLVING); usedTime += time; }
  /** add an assembly as a solution */
  void addSolution(assembly_c * assm);
  /** add an assembly with disassembly information as a solution.
   * You can give the index, where to add it. This defaults to the end of the list
   */
  void addSolution(assembly_c * assm, separationInfo_c * disasm, unsigned int pos = 0xFFFFFFFF);
  /** add an assembly with disassembly proper as a solution.
   * You can give the index, where to add it. This defaults to the end of the list
   */
  void addSolution(assembly_c * assm, separation_c * disasm, unsigned int pos = 0xFFFFFFFF);
  /** once finished analysing call finishedSolving for finish off all actions.
   * After that call no more modifications are possible, no more addSOlution, incNumAssemblies and so on.
   *
   * Idempotent on SS_SOLVED (the GUI debug stepper re-marks a stepped
   * search); any other non-SOLVING state throws assert_exception in all
   * build modes, so a SOLVING -> SOLVED flip can never be skipped or
   * duplicated by mistake.
   * */
  void finishedSolving(void) {
    if (solveState == SS_SOLVED)
      return;
    if (solveState != SS_SOLVING)
      bt_te("problem_c::finishedSolving: requires SS_SOLVING");
    solveState = SS_SOLVED;
  }

  /** transfer the problem into the unknown state */
  void makeUnknown(void);
  //@}

  /** \name functions used after solving to get information.
   * For each analysis some information is saved: the number of assemblies and solutions and
   * the time required for the analysis.
   * Additionally some or all of the found solutions may be saved. Information about
   * those solutions can be acquired. Each of those saved solutions also has some information
   * attached: the assembly and solution number
   */
  //@{
  /** find out how far we are with solving (no, started, finished) */
  solveState_e getSolveState(void) const { return solveState.load(); }
  /** find out whether a solver run may be started for this problem as it stands.
   * That is the case for a fresh problem, and for one that was interrupted and
   * carries the assembler state to resume from. A finished problem, or one whose
   * information was invalidated by editing, must be reset with resetToUnsolved
   * first - handing an assembler to those violates setAssembler's precondition.
   */
  bool canStartSolving(void) const {
    solveState_e st = solveState.load();
    return st == SS_UNSOLVED ||
           (st == SS_SOLVING && (assmRaw_.load(std::memory_order_acquire) != nullptr || resumeData_.hasEngineState()));
  }
  /** find out if we have an idea about the number of assemblies */
  bool numAssembliesKnown(void) const { return solveState.load() != SS_UNSOLVED; }
  /** get number of assemblies found so far. Throws an exception, when not known */
  unsigned long getNumAssemblies(void) const { bt_assert(solveState.load() != SS_UNSOLVED); return numAssemblies.load(); }
  /** find out if we have an idea about the number of solutions */
  bool numSolutionsKnown(void) const { return solveState.load() != SS_UNSOLVED; }
  /** get number of solutions found so far. Throws an exception, when not known */
  unsigned long getNumSolutions(void) const { bt_assert(solveState.load() != SS_UNSOLVED); return numSolutions.load(); }
  /** find out, if we know something about the time for solving the puzzle */
  bool usedTimeKnown(void) const { return solveState.load() != SS_UNSOLVED; }
  /** find out the time used to solve the puzzle up to the current state. Throws an exception when unknown */
  unsigned long getUsedTime(void) const { bt_assert(solveState.load() != SS_UNSOLVED); return usedTime.load(); }
  /** get number of solutions that were stored */
  unsigned int getNumberOfSavedSolutions(void) const { return solutions.size(); }

  /** A front end starts a solver run that disassembles, with this rotation
   *  mode (ROTATION_OFF without rotation moves). The first run of a fresh
   *  solve (SS_UNSOLVED) records it, a later run with another mode makes
   *  the record mixed. In memory only. */
  void noteSolveRotationMode(rotationMode_e mode);
  /** False if the solve state was found, in whole or in part, with another
   *  rotation mode than this one (the front end can then suggest solving
   *  again); true if it was found with this one or nothing is known (a
   *  solve loaded from a file, or one that did not disassemble). Every mode
   *  accepts only certified turns, so the results stay valid either way. */
  bool solvedWithRotationMode(rotationMode_e mode) const;

  /**
   * Acquire the lock guarding the solution list. A caller that reads a saved
   * solution while the solver thread might be running must hold this across
   * the whole read (and any copy it makes of the solution), so the solver can
   * not delete or reallocate the list underneath it. Returns a movable RAII
   * lock; keep it alive for the duration of the access.
   */
  std::unique_lock<std::recursive_mutex> lockSolutions(void) const {
    return std::unique_lock<std::recursive_mutex>(solutionMutex);
  }

  /** Grows with every change to the list of saved solutions: one added,
   *  removed, the list sorted, cleared, loaded or swapped. Changes inside a
   *  solution are solution_c::changeCount(). Read it under lockSolutions(). */
  uint64_t solutionsRevision(void) const { return solutionsRev; }

  const solution_c * getSavedSolution(unsigned int sol) const { bt_assert(sol < solutions.size()); return solutions[sol].get(); }
  solution_c * getSavedSolution(unsigned int sol) { bt_assert(sol < solutions.size()); return solutions[sol].get(); }
  //@}


  /** \name organize solutions */
  //@{
  /** remove the i-th solution from the solution list */
  void removeSolution(unsigned int sol);

  /** remove the saved solutions at these indices, in one pass: linear in
   *  the list where one removeSolution() per index is quadratic. Indices
   *  past the end, and repeated ones, are ignored; the order does not matter.
   *  Returns how many were removed. */
  unsigned int removeSolutions(const std::vector<unsigned int> & indices);

  /** sort solutions by 0=assembly, 1=level, 2=sumMoves, 3=pieces */
  void sortSolutions(int by);

  //@}

  /** \name stashed assemblies (stop/continue support) */
  //@{
  /**
   * Assemblies found but never disassembled because a run stopped with a
   * full disassembly queue (see disassemblerPool_c::requestStop). They must
   * be re-submitted on the next run: the assembler's resume holds only
   * territory it had not searched yet, so without this they would be lost
   * on pause/continue. Guarded by solutionMutex, like solutions.
   */
  void stashAssemblies(std::vector<std::unique_ptr<assembly_c>> v);
  /** Move all stashed assemblies out (submit order preserved). */
  std::vector<std::unique_ptr<assembly_c>> takeStashedAssemblies(void);
  //@}

public:

  // no copying and assigning
  problem_c(const problem_c&) = delete;
  problem_c& operator=(const problem_c&) = delete;

};

// following functions are just some helpers that are implemented using
// the puzzle class


/**
 * get the voxel space of the result shape.
 * Make sure to only call getResultId[Shape] when you know that the shape is valid
 */
const voxel_c * getResultShape(const problem_c & problem);
/**
 * get the voxel space of the result shape.
 * Make sure to only call getResultId[Shape] when you know that the shape is valid
 */
voxel_c * getResultShape(problem_c & problem);

/**
 * The problem as an immutable value for the solver (src/lib/solver/solverspec.h):
 * copies of the shapes it uses, its parts, result, colours, colour
 * constraints, hole limit and rotation model, sharing the
 * puzzle's grid. The engines read nothing else of the problem.
 */
std::shared_ptr<const solverSpec_t> makeSolverSpec(const problem_c & problem);

/** The model a problem's pieces are made with, which its rotation moves
 *  are checked for: its own, else defaultRotationModel. The 3D views' STL
 *  style draws it only while the pieces may turn (btui::drawnRotationModel),
 *  so a problem that never turns keeps their own look. */
rotationGeometry::model_t rotationModelOf(const problem_c & problem);

/** What an STL export of shape `shape` alone is compared with: the model
 *  of the problems that use it (problem_c::usesShape) and whose pieces may
 *  turn, slideModel when none of them turns, none when they differ. */
std::optional<rotationGeometry::model_t> shapeRotationModel(const puzzle_c & puzzle, unsigned int shape);

/** A solve that turns pieces stores the model it checks them for when the
 *  problem has none, so that a saved file says which pieces its
 *  disassemblies are for, and marks the problem's pieces as turning
 *  (problem_c::setRotations). The front ends call it before such a solve;
 *  the solver only reads the model, and without one takes these settings. */
void storeSolveRotationModel(problem_c & problem, const rotationSettings_t & settings);

#endif
