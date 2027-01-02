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
#ifndef BTUI_SOLVER_H
#define BTUI_SOLVER_H

#include "../lib/rotationtables.h"
#include "../lib/searchsettings.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class assembly_c;
class problem_c;
class separation_c;
class solution_c;

/* The Solver workspace's rules (C19, C20, C21), without its cards or its
 * thread: what the search options ask of the solver, which run buttons a
 * state allows, which solutions the list shows and in what order, what each
 * Manage item removes, the pieces' names and display states, the player's
 * arithmetic and the one key map of the list, the solution slider and the
 * move seekbar. Legacy mainWindow_c does the same in cb_BtnCont,
 * updateInterface, cb_DeleteSolutions and their neighbours; where the spec
 * differs it is said where it is decided. The answers to the spec's open
 * questions OQ-25 to OQ-33 are in design/2026-11-13-qtgui-solver-workspace.md.
 *
 * Nothing here runs a search or reads a clock: the caller passes what the
 * solver thread and the problem say, and the time that passed.
 */
namespace btui {

  // --- the search options (C19 §2, §3) -------------------------------------

  /* "Sort found solutions by": the order the solver keeps its solutions in,
   * and so which it keeps at the limit (OQ-27) */
  enum class SearchSort { Id, Pieces, Level, Moves };

  /* "Rotation search": how hard the disassembly looks for turns, where the
   * problem's pieces may rotate (rotationMode_e's fast, balanced, slow;
   * design/2026-12-13-qtgui-rotations.md, R4) */
  enum class RotationSearch { Fast, Balanced, Slow };

  struct SolverOptions {
    bool disassemble = false;         ///< "Assemblies and disassembly"
    bool dropDisassemblies = false;   ///< "Don't keep the disassemblies" (a Search options row); implies disassemble
    bool thoroughRotation = false;
    SearchSort sort = SearchSort::Moves;
    RotationSearch rotation = RotationSearch::Balanced;   ///< used only where the pieces may rotate
    int keepEvery = 1;                ///< legacy "Drop": keep every n-th solution (OQ-26)
    int limit = 100;

    bool operator==(const SolverOptions &) const = default;
  };

  constexpr int maxSolverCount = int(searchSettings_t::maxCount);   ///< legacy's bounds of Drop and Limit

  /* the disassembly is checked: "Assemblies and disassembly", or its
   * "Don't keep" sub-switch (AC-C19-02) */
  bool checksDisassembly(const SolverOptions & o);
  /* Level and Moves need the disassembly; without it the choice falls back
   * to the search order (AC-C19-03) */
  bool searchSortAvailable(const SolverOptions & o, SearchSort s);
  /* A problem's options before any were chosen for it: those its search was
   * run with (problem_c::getSearchSettings), else the defaults, with
   * the disassembly checked when a saved solution carries what a check of
   * it found (the file was solved so) and the grid can take pieces apart
   * (`canDisassemble`). Takes the problem's solutions lock. */
  SolverOptions defaultOptions(const problem_c & prob, bool canDisassemble);
  SearchSort effectiveSort(const SolverOptions & o);
  /* the Search options rows that are not at their defaults ("· n changed");
   * Rotation search is a row only where the pieces may rotate */
  int changedOptions(const SolverOptions & o, bool rotates = false);
  /* the options with Keep every and Limit inside the solver's bounds and
   * "Don't keep" switching the check on */
  SolverOptions normalised(SolverOptions o);

  /* The rotation mode a disassembly runs with, the solver's or an
   * analysis's: off unless the problem's pieces may rotate
   * (problem_c::getRotations). */
  rotationMode_e rotationMode(const SolverOptions & o, bool rotates);

  /* what solveThread_c is given: its PAR_* flags, its sort method (SRT_*),
   * the live sort (problem_c::sortSolutions method, -1 none) and the
   * limits. PAR_REDUCE always, as legacy; PAR_ROTATION_MOVES where the
   * disassembly is checked and rotationMode() is not off. */
  struct SolverParameters {
    int flags = 0;
    int sortMethod = 0;
    int liveSort = -1;
    unsigned int limit = 100;
    unsigned int drop = 1;
  };
  SolverParameters solverParameters(const SolverOptions & o, bool rotates = false);

  // --- the run (C19 §4) ----------------------------------------------------

  enum class RunState {
    Idle,       ///< nothing run, or the problem was changed since
    Preparing,  ///< the thread builds the placements
    Ready,      ///< prepared, not searched (Prepare)
    Running,    ///< the thread searches
    Stopping,   ///< Stop pressed, the thread winds down
    Paused,     ///< stopped part way; Continue resumes
    Finished,   ///< searched to the end
  };

  /* What the solver thread and the problem say. `action` is the thread's
   * solveThread_c::ACT_* while one runs for this problem, -1 otherwise. */
  struct RunFacts {
    bool problem = false;          ///< a problem is selected
    bool solvable = false;         ///< it has pieces and a result, the grid an assembler
    bool threadHere = false;       ///< the thread works on this problem
    bool threadElsewhere = false;  ///< it works on another one
    int action = -1;
    int solveState = 0;            ///< problem_c's solveState_e (SS_UNSOLVED…)
    bool canContinue = false;      ///< problem_c::canStartSolving() while SS_SOLVING
    bool prepared = false;         ///< the last run of it was Prepare
    bool busy = false;             ///< an analysis runs
    bool analysing = false;        ///< an analysis runs, of this problem or another, not told to stop yet: Stop stops it
    bool otherRotationMoves = false;  ///< the results come from another rotation search than the one chosen (!problem_c::solvedWithRotationMode)
    /** the last search of this problem this session skipped turns past its
     *  tables' limits (solveThread_c::rotationsSkipped): while it runs, and
     *  kept once its thread has ended, as legacy keeps its thread */
    bool turnsSkipped = false;
  };

  RunState runState(const RunFacts & f);

  /* the Run row's buttons (C19 table; OQ-29) */
  struct RunButtons {
    bool prepare = false, start = false, cont = false, stop = false;
    bool operator==(const RunButtons &) const = default;
  };
  RunButtons runButtons(const RunFacts & f);

  /* the Activity cell (legacy's words, mainWindow_c::updateInterface) */
  enum class Activity {
    None, Preparing, Optimising, Assembling, Disassembling, Stopping,
    Paused, Ready, Finished, Partial, Error,
  };
  Activity activity(const RunFacts & f);

  /* What the Activity cell adds (legacy's ", with other rotation moves" and
   * ", turns may be missing"): results of another rotation search, finished
   * or stopped part way; or a search that finished here having skipped
   * turns. */
  enum class RunNote { None, OtherRotationMoves, TurnsMayBeMissing };
  RunNote runNote(const RunFacts & f);

  /* Why a search skipped turns, for the Activity's tooltip (burrTxt's
   * notes): the bits of rotationContext_c::skip_e, in this order */
  enum class SkippedTurns {
    Radius,      ///< a pivot farther than the tables reach from a turning cube
    Planner,     ///< the planner left a turn undecided
    Pieces,      ///< a (sub)problem of more pieces than groups can address
    Groups,      ///< too many loose closures: their unions not tried
  };
  std::vector<SkippedTurns> skippedTurns(unsigned int skipped);

  /* legacy timeToString: a number of seconds in the largest fitting unit */
  struct TimeText {
    enum class Unit { Seconds, Minutes, Hours, Days, Months, Years, Millennia, Ages };
    Unit unit = Unit::Seconds;
    double value = 0;              ///< whole for seconds, one decimal otherwise
    bool operator==(const TimeText &) const = default;
  };
  TimeText timeText(double seconds);
  /* time left from the time used and the progress: legacy's
   * used / progress - used, shown once the progress passes about 6 %
   * (C19 §4); nothing before. */
  std::optional<double> timeLeft(double usedSeconds, double progress);
  constexpr double timeLeftAfter = 0.06;

  // --- the solutions (C20) -------------------------------------------------

  /* the DA column and the Disassembly tile */
  enum class DaState { Stored, LevelOnly, Cannot, NotChecked };

  /* A saved solution told apart from the others: its assembly number, and
   * for solutions sharing one, which of them in the saved order (`twin`, 0
   * for the first). A search numbers its assemblies uniquely, so the twin is
   * 0 there; a file whose solutions carry no number (older files: asmNum
   * missing) gives them all 0, and they are told apart by the twin alone. */
  struct SolutionKey {
    unsigned int assembly = 0;
    unsigned int twin = 0;
    auto operator<=>(const SolutionKey &) const = default;
  };

  /* every saved solution's key, in the saved order; under its lockSolutions() */
  std::vector<SolutionKey> solutionKeys(const problem_c & prob);
  /* the saved index of the solution with key `k`, -1 when none has it */
  int savedIndexOf(const std::vector<SolutionKey> & keys, SolutionKey k);
  /* The keys `keep` names again after the saved solutions at `gone` (indices
   * into `before`, the keys before) are removed: a twin after a removed one
   * of its number moves up. Those removed are left out; the result ascends. */
  std::vector<SolutionKey> keysAfterRemoval(const std::vector<SolutionKey> & before, const std::vector<int> & gone,
                                            const std::vector<SolutionKey> & keep);

  /* a saved solution as the list reads it */
  /* The play a stored disassembly was measured to need (solution_c::getPlay:
   * burrTxt -P, Optimize turns): it works at `upper`, and no motion the
   * planner tries works below `lower`, both at `bevel`. With hasBevel, at
   * bevelPlay it works with bevel bevelUpper, and not below bevelLower. */
  struct MeasuredPlay {
    double upper = 0, lower = 0, bevel = 0;
    bool hasBevel = false;
    double bevelUpper = 0, bevelLower = 0, bevelPlay = 0;
    bool operator==(const MeasuredPlay &) const = default;
  };

  struct SolutionFacts {
    int index = 0;                 ///< in the problem's saved list
    unsigned int assembly = 0;     ///< its assembly number: the search order
    unsigned int twin = 0;         ///< which among those sharing the number (SolutionKey)
    int pieces = 0;                ///< the pieces it places
    DaState da = DaState::NotChecked;
    std::vector<unsigned int> level;   ///< moves to remove each piece in turn; empty when unknown
    std::string levelText;         ///< "3.1.1"; empty when unknown
    int moves = -1;                ///< the disassembly's sum of moves, -1 when unknown
    unsigned int turns = 0;        ///< the turns of the stored disassembly
    std::optional<MeasuredPlay> play;  ///< what its disassembly was measured to need
    SolutionKey key(void) const { return { assembly, twin }; }
    bool operator==(const SolutionFacts &) const = default;
  };

  /* Every saved solution of the problem; call it under its lockSolutions().
   * `cannot` are the solutions an analysis found cannot be taken apart,
   * ascending: the library keeps no mark for that. */
  std::vector<SolutionFacts> solutionFacts(const problem_c & prob, const std::vector<SolutionKey> & cannot = {});

  /* the list's sort (C20): the column headers and the Sort-by segment */
  enum class ListKey { Number, Level, Moves, Pieces };
  struct ListSort {
    ListKey key = ListKey::Number;
    bool descending = false;
    bool operator==(const ListSort &) const = default;
  };
  /* the sort a session starts with (product decision 2026-12-27): the
   * highest level first */
  inline constexpr ListSort startSort{ ListKey::Level, true };
  /* a click on a key: the active one reverses; another starts in its own
   * direction, ascending for Number and "best first" (descending) for the
   * others */
  ListSort clickSort(ListSort current, ListKey key);
  /* Level and Moves are offered once some solution has disassembly
   * information */
  bool listKeyAvailable(const std::vector<SolutionFacts> & all, ListKey key);
  /* the sort in effect: one by Level or Moves that is not available sorts by
   * Number, ascending */
  ListSort sortInEffect(const std::vector<SolutionFacts> & all, ListSort sort);

  /* The solutions the list shows, as positions into `all`: with the
   * disassembly checked only those that can be taken apart (stored or level
   * only), else all; in the sort's order (sortInEffect), ties by assembly
   * number. */
  std::vector<int> shownSolutions(const std::vector<SolutionFacts> & all, bool onlyDisassemblable, ListSort sort);

  /* The row of the best solution shown by the sort in effect's Level or
   * Moves, whichever way it runs: `row` itself where it is as good as any,
   * so a tie never moves the view. -1 for none: no rows, or a sort by Number
   * or Pieces, which says nothing of better or worse. The view follows it
   * while a search runs, as legacy's followingTail does. */
  int bestRow(const std::vector<SolutionFacts> & all, const std::vector<int> & shown, ListSort sort, int row);

  /* One saved solution's facts, `index` its place in the saved list and
   * `twin` its place among those sharing its number; what solutionFacts
   * reads for each */
  SolutionFacts solutionFactsOf(const solution_c & s, int index, unsigned int twin = 0,
                                const std::vector<SolutionKey> & cannot = {});

  /* The list's solutions kept from one read to the next (C20), for a solve
   * that adds thousands while the list shows them. A read takes the facts of
   * only the solutions it has not seen, known by their assembly numbers,
   * drops the ones gone, sorts the new ones among themselves and merges them
   * into the rows in one pass from the end: the old rows move back while the
   * new ones fill in. The rows are shownSolutions' every time. Everything is
   * read anew when the facts of a solution already read may have changed (a
   * disassembly analysed or deleted: solution_c::changeCount, or `cannot`),
   * for another problem, and while two solutions share an assembly number;
   * the rows are sorted anew when the filter or the sort in effect changes.
   */
  class SolutionList {
  public:

    /* what a read changed in the rows */
    struct Change {
      bool reset = false;            ///< read or sorted anew: compare the rows by position
      std::vector<int> removed;      ///< rows gone, ascending, numbered as the rows were
      std::vector<int> inserted;     ///< rows new, ascending, numbered as the rows are now
      bool none(void) const { return !reset && removed.empty() && inserted.empty(); }
    };

    /* what the facts of the solutions read depend on besides the list: the
     * problem, the changes inside its solutions, the analysis's verdicts */
    struct Basis {
      const void * owner = nullptr;
      unsigned long long changes = 0;
      std::vector<SolutionKey> cannot;
      bool operator==(const Basis &) const = default;
    };

    /* a list of `count` solutions: the i-th's assembly number, and its facts
     * given its twin (asked only for the ones not seen) */
    struct Source {
      unsigned int count = 0;
      std::function<unsigned int(unsigned int)> assembly;
      std::function<SolutionFacts(unsigned int index, unsigned int twin)> facts;
    };

    /* the problem's saved solutions; under its lockSolutions() */
    Change read(const problem_c & prob, const std::vector<SolutionKey> & cannot, bool onlyDisassemblable, ListSort sort);
    Change read(const Source & src, const Basis & basis, bool onlyDisassemblable, ListSort sort);
    /* After the solutions with these assembly numbers changed inside -- an
     * analysis stored or dropped their disassembly, or found they cannot
     * come apart -- and nothing else did: their facts read again, their rows
     * taken out and put back where they belong now, the other rows left
     * alone. A list not read before, of another problem or another length,
     * or a number it does not know, is read whole instead. */
    Change readChanged(const problem_c & prob, const std::vector<SolutionKey> & cannot,
                       const std::vector<unsigned int> & assemblies, bool onlyDisassemblable, ListSort sort);
    Change readChanged(const Source & src, const Basis & basis, const std::vector<unsigned int> & assemblies,
                       bool onlyDisassemblable, ListSort sort);
    /* nothing kept: the next read reads everything */
    Change clear(void);

    /* every solution read, in no particular order; `index` is its place in
     * the saved list at the last read */
    const std::vector<SolutionFacts> & all(void) const { return m_all; }
    /* the rows: positions into all() */
    const std::vector<int> & shown(void) const { return m_shown; }

  private:

    Change readAll(const Source & src, const Basis & basis, bool onlyDisassemblable, ListSort sort);
    /* the solutions not seen by the last walk gone, from all() and the rows */
    void dropUnseen(Change & ch);

    bool m_valid = false;
    bool m_keyed = false;            ///< the assembly numbers are unique
    Basis m_basis;
    bool m_only = false;
    ListKey m_key = ListKey::Number;   ///< the sort in effect
    bool m_descending = false;
    std::vector<SolutionFacts> m_all;
    std::vector<int> m_shown;
    std::unordered_map<unsigned int, int> m_ids;   ///< assembly number -> position in m_all
    std::vector<unsigned int> m_seen;              ///< per m_all: the walk that saw it
    unsigned int m_walk = 0;
  };

  /* Manage ▸ Remove assemblies (OQ-25): the saved indices each removes,
   * ascending. Before and After are the rows above and below the selected
   * row as the list shows them (`shown`, `selectedRow` in it); All and
   * Without a disassembly reach the hidden ones too, as legacy does. The
   * hover preview tints exactly the shown ones among them. */
  enum class RemoveKind { At, Before, After, WithoutDisassembly, All };
  std::vector<int> toRemove(const std::vector<SolutionFacts> & all, const std::vector<int> & shown,
                            int selectedRow, RemoveKind kind);

  /* After removing, the row to select: the selected one where it is now,
   * or the one that took its place, else the new last; -1 for an empty
   * list. `removedAbove` counts the removed rows shown above it. */
  int rowAfterRemoval(int selectedRow, int removedAbove, int newCount);

  /* One Remove item worked out: the saved indices it takes (toRemove), how
   * many of the rows shown above the selected row go, and whether the
   * selected solution (`selectedIndex` in the saved list, -1 for none)
   * goes; rowAfterRemoval then gives the row to select. */
  struct Removal {
    std::vector<int> gone;
    int above = 0;
    bool selectedGone = false;
  };
  Removal removal(const std::vector<SolutionFacts> & all, const std::vector<int> & shown,
                  int selectedRow, RemoveKind kind, int selectedIndex);

  // --- the list without rows (C20 alternate states) -------------------------

  /* What the list area says when it shows no row. */
  enum class EmptyList { NotEmpty, Searching, NoAssemblies, NoneDisassemblable, NeverRun,
                         NoProblem,
                         NotFinished,   ///< prepared, or stopped before the first assembly
                         NoneKept };    ///< assemblies found, none kept (removed, or Keep every)
  struct ListFacts {
    bool problem = false;          ///< a problem is selected
    bool rowsShown = false;        ///< the list shows a row
    bool anySaved = false;         ///< the problem has saved solutions, shown or not
    bool threadHere = false;       ///< a search of this problem runs
    int solveState = 0;            ///< problem_c's solveState_e
    unsigned long assemblies = 0;  ///< found, 0 when unknown
    unsigned long solutions = 0;   ///< found to come apart, 0 when unknown
    bool checksDisassembly = false;
  };
  EmptyList emptyList(const ListFacts & f);

  /* NoneDisassemblable said in full: why the saved ones are not shown, and
   * how many assemblies were found (the saved ones, or the problem's count
   * when none is saved; `assembliesKnown`: that count, if it is known). */
  enum class NoneShown { NotKept, NotChecked, NoneApart };
  struct NoneShownWhy {
    NoneShown why = NoneShown::NotKept;
    unsigned long found = 0;
    bool operator==(const NoneShownWhy &) const = default;
  };
  NoneShownWhy noneShown(const std::vector<SolutionFacts> & all, bool checksDisassembly,
                         std::optional<unsigned long> assembliesKnown);

  // --- Manage ▸ Analyse (C20) ------------------------------------------------

  /* an assembly analysed off the GUI thread: the saved solution it was
   * copied from, and its disassembly, null when the search found none */
  struct AnalysisResult {
    unsigned int index = 0;        ///< in the saved list when copied
    unsigned int assembly = 0;     ///< that solution's assembly number, to check it is still there
    std::unique_ptr<separation_c> tree;
    unsigned int twin = 0;         ///< its SolutionKey's twin when copied: storing needs no key list
    bool turnsSkipped = false;     ///< turns it might need were not looked for: a null tree is no verdict
  };
  /* what storeAnalysis did */
  struct StoredAnalysis {
    std::vector<unsigned int> assemblies;   ///< the numbers stored, for the list to read again
    int kept = 0;                  ///< found none, but a disassembly (or its level) was stored: kept
    int open = 0;                  ///< found none and has none, but turns were skipped: not checked still
  };
  /* Stores `results` into the problem's saved solutions, the caller holding
   * its solutions lock: each into the solution it was copied from (the
   * saved list does not change while an analysis runs: the document is
   * busy), dropped when that is no longer there. A disassembly found is set.
   * None found leaves a stored disassembly, or a level without one, as it is
   * -- the search may lack what found it (turns: FLTK keeps it too) -- and
   * counts it in `kept`; a solution with none is added to `cannot`
   * (ascending, the verdicts for the solutions analysed replaced), or only
   * counted in `open` when the search skipped turns. */
  StoredAnalysis storeAnalysis(problem_c & prob, std::vector<AnalysisResult> & results,
                               std::vector<SolutionKey> & cannot);

  // --- the pieces (C20 piece display, C21) ---------------------------------

  /* a piece the assembly places: "S3", or "S5.1", "S5.2" for a shape with
   * more than one copy in the problem (legacy PieceVisibility) */
  struct PieceChip {
    std::string id;
    int shape = 0;                 ///< the shape's position
    int copy = 0;                  ///< which copy of it
    int piece = 0;                 ///< the piece's number in the assembly
    bool operator==(const PieceChip &) const = default;
  };
  std::vector<PieceChip> pieceChips(const problem_c & prob, const assembly_c * assembly);

  /* Export Solution to STL (legacy stlExportSolution_c): the shapes the
   * assembly places, each once, ascending. Their files are named by
   * stlnames.h's pieceFileNames, as legacy's are. */
  std::vector<int> placedShapes(const problem_c & prob, const assembly_c * assembly);

  enum class PieceState { Solid, Wireframe, Hidden };
  /* a click: solid -> wireframe -> hidden -> solid */
  PieceState nextPieceState(PieceState s);

  // --- the player (C20) ----------------------------------------------------

  constexpr double playMovesPerSecond = 1.2;
  constexpr double playSpeeds[] = { 0.5, 1, 2, 4, 8 };
  constexpr double seekStep = 0.05;

  /* playing for `seconds` at `speed` from `pos`; never past the end */
  double playedTo(double pos, double total, double seconds, double speed);
  /* one move back or forward, to whole moves: 14.2 back is 14, forward 15 */
  double stepMove(double pos, double total, int direction);

  // --- the keys (overview/04 §8, C20) ---------------------------------------

  enum class KeyContext { List, Slider, Seekbar };
  enum class SolverKey { Space, Enter, Left, Right, Up, Down, Home, End, PageUp, PageDown, Delete, Backspace, Escape };
  enum class SolverAction {
    None, TogglePlay, MoveBack, MoveForward, ToAssembled, ToDisassembled,
    Previous, Next, First, Last, PageBack, PageForward, Remove, Pause,
  };
  SolverAction solverKey(KeyContext context, SolverKey key, bool shift);
  constexpr int solverPage = 8;
  /* the row a solution move lands on in a list of `count`; the row itself
   * for any other action, -1 for an empty list */
  int rowAfter(SolverAction a, int row, int count);
}

#endif
