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
#ifndef BTUI_MOVEMENTTREE_H
#define BTUI_MOVEMENTTREE_H

#include "../lib/disasmtomoves.h"
#include "../lib/disassemblernode.h"
#include "../lib/disassembly.h"
#include "../lib/rotationtables.h"

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <memory>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class assembly_c;
class movementAnalysator_c;
class problem_c;
class rotationContext_c;
class separation_c;
struct solverSettings_t;

/* The Movements explorer's tree (C19 §5, design/2026-12-10-qtgui-movements-explorer.md):
 * the states one assembly can be moved into, found a step at a time, as legacy
 * movementBrowser_c found them -- with what legacy lacked:
 *
 *  - a move back to a state already in the tree is a Loop row pointing at that
 *    state, never expanded again (states compare as disassemblerNode_c does:
 *    the pieces' positions relative to each other);
 *  - a removal splits the pieces in two; each part of more than one piece is
 *    explored on its own, as the disassembler does (disassembler_a_c);
 *  - the stored disassembly, if any, is matched as states appear: the rows on
 *    its path, and the node for any step of the player;
 *  - the rows for a view: columns that stay put through a prune, the lines of
 *    a directory tree and the lanes of the loops' arrows.
 *
 * With a rotation context (the problem's pieces may rotate) the moves
 * include turns, and a state holds the pieces' orientations, canonical as
 * the disassembler keeps them; without one, only slides, as legacy's.
 * Not thread-safe, but for a search's middle part (searchStep), which may
 * run on another thread under the rule given there.
 */
namespace btui {

  enum class MoveKind {
    Root,      ///< the assembly
    Move,      ///< pieces slid
    Removal,   ///< pieces taken out of their part
    Loop,      ///< a move back to a state already in the tree
    Part       ///< one part of a removal that leaves two parts of more than one piece
  };

  /* Where every piece is, by its number in the assembly: grid coordinates as
   * an assembly has them (SolutionScene::compose's), alpha 0 for a piece the
   * state does not show (not in the part explored); its orientation, -1 for
   * the assembly's (a tree without turns); and mid turn, the turn. */
  class MovePositions : public piecePositions_c {
  public:
    struct At {
      float x = 0, y = 0, z = 0, a = 0;
      int trans = -1;
      bool operator==(const At &) const = default;
    };
    std::vector<At> at;
    /* by piece: turning now (MovementTree::moveAt), and how; empty for none */
    std::vector<char> turning;
    std::vector<turn_t> turns;

    MovePositions(void) = default;
    MovePositions(const MovePositions & o) : piecePositions_c(), at(o.at), turning(o.turning), turns(o.turns) {}
    MovePositions & operator=(const MovePositions & o) {
      at = o.at;
      turning = o.turning;
      turns = o.turns;
      return *this;
    }

    float getX(unsigned int piece) override { return piece < at.size() ? at[piece].x : 0; }
    float getY(unsigned int piece) override { return piece < at.size() ? at[piece].y : 0; }
    float getZ(unsigned int piece) override { return piece < at.size() ? at[piece].z : 0; }
    float getA(unsigned int piece) override { return piece < at.size() ? at[piece].a : 0; }
    bool moving(unsigned int) override { return false; }
    bool fadingOut(unsigned int) override { return false; }
    int getTrans(unsigned int piece) override { return piece < at.size() ? at[piece].trans : -1; }
    bool getTurn(unsigned int piece, turn_t * turn) override {
      if (piece >= turning.size() || !turning[piece])
        return false;
      *turn = turns[piece];
      return true;
    }

    /* `out` a fraction t (0..1) of the way from `from` to `to` in a straight
     * line, turning nothing; a piece shown at one end only is shown for the
     * half nearer that end, and an orientation changes halfway */
    static void blend(const MovePositions & from, const MovePositions & to, float t, MovePositions & out);
  };

  struct MoveNode {
    MoveKind kind = MoveKind::Root;
    int parent = -1;
    std::vector<int> children;                ///< the path's first, loops last
    /* what moves (Move, Loop), what is taken out (Removal), the part's pieces
     * (Part); by number in the assembly, ascending */
    std::vector<unsigned> pieces;
    /* each of `pieces`' displacement in grid units; a removal's: its direction */
    std::vector<std::array<int, 3>> shift;
    /* A turn (Move, Loop): `pieces` turn, about the axis through the pivot
     * along the path, as a disassembly's state records it (its `pieces`
     * here by number in the assembly), `shift` and `trans` where it leaves
     * each, in the parent's state's frame. Empty for a slide. */
    std::optional<stateRotation_t> turn;
    std::vector<int> trans;
    int part = -1;          ///< the part this node is a state of; -1 for none (Loop, a removal into two parts or into single pieces)
    int movePart = -1;      ///< the part the move happens in (the parent's state's)
    int loopTarget = -1;    ///< Loop: the state it returns to
    int step = -1;          ///< on the path: the stored disassembly's step this is (the player's count); -1 off it
    int depth = 0;          ///< moves from the assembly
    bool onPath = false;    ///< on the stored disassembly's path from the assembly
    bool analyzed = false;  ///< its moves were looked for (since a prune left it)
    bool done = false;      ///< a removal that leaves only single pieces: nothing below
    bool expanded = false;
    bool gone = false;      ///< pruned
    /* A move that was a loop until its state was pruned: that state's depth,
     * when it was nearer the assembly than this one is; -1 else. The way
     * here is the long way round, so deepest() does not go on from it until
     * it is analyzed, and a shorter way found to it takes the state over. */
    int nearer = -1;
    /* The analysator's node for the move (Move, Loop, Removal), which tells
     * siblings apart; and the node's state in its own part (Root, Move, Part,
     * a removal into one part of more than one piece), which is analyzed. A
     * Move's are one. */
    disassemblerNodePtr found;
    disassemblerNodePtr state;
  };

  /* A row's part of the tree's lines, at a column: the half above the row's
   * middle and the half below (0 none, 1 a line, 2 the solution's line), and
   * a horizontal run from the column to `elbowTo` (-1 none) at the middle. */
  struct MoveLine {
    int column = 0;
    int top = 0, bottom = 0;
    int elbowTo = -1;
    bool elbowOnPath = false;
    bool operator==(const MoveLine &) const = default;
  };
  /* A row's part of a loop's arrow, in lane `lane` at the right (0 the
   * innermost): the halves above and below the middle, and an arm at the
   * middle -- 1 from the loop's row, 2 into the state it returns to, with the
   * arrowhead. `loop` is the loop's node. */
  struct MoveLoopLine {
    int lane = 0;
    int loop = -1;
    bool up = false, down = false;
    int arm = 0;
    bool operator==(const MoveLoopLine &) const = default;
  };
  struct MoveRow {
    int id = -1;
    int level = 1;          ///< 1 for the assembly, a child one more (a tree's level, for assistive tech)
    int column = 0;         ///< its marker's column: its parent's and one
    bool hasChildren = false;
    bool expanded = false;
    bool onPath = false;
    int parent = -1;        ///< its parent's row
    int last = -1;          ///< its last child's row; -1 with none shown
  };

  /* The rows shown, in order. A row's part of the lines and of the loops'
   * arrows is worked out when asked for: a deep tree has a hundred lines a
   * row, and only the rows in view are drawn. */
  class MoveRows {
  public:
    size_t size(void) const { return m_rows.size(); }
    bool empty(void) const { return m_rows.empty(); }
    const MoveRow & operator[](size_t row) const { return m_rows[row]; }
    std::vector<MoveRow>::const_iterator begin(void) const { return m_rows.begin(); }
    std::vector<MoveRow>::const_iterator end(void) const { return m_rows.end(); }
    const std::vector<MoveRow> & list(void) const { return m_rows; }
    /* node `id`'s row, -1 for none */
    int rowOf(int id) const { return id >= 0 && size_t(id) < m_rowOf.size() ? m_rowOf[size_t(id)] : -1; }
    int maxColumn(void) const { return m_maxColumn; }
    /* the row's part of the lines, from the left */
    std::vector<MoveLine> lines(size_t row) const;
    /* the row's part of the arrows, by lane */
    std::vector<MoveLoopLine> loops(size_t row) const;
    /* the lanes the arrows take (at most MovementTree::maxLanes), and whether
     * a loop shown found no lane and so has no arrow */
    int lanes(void) const { return int(m_lanes.size()); }
    bool crowded(void) const { return m_crowded; }

  private:
    friend class MovementTree;
    struct Arrow { int to, loop, from; };        ///< its last row, the loop's node and row
    std::vector<MoveRow> m_rows;
    std::vector<int> m_rowOf;
    std::vector<std::map<int, Arrow>> m_lanes;   ///< a lane's arrows, which share no row, by their first
    bool m_crowded = false;
    int m_maxColumn = 0;
  };

  /* The column a view of the rows shows in its middle, `count` rows from
   * `top` on (both may be fractions of a row): where its middle rows are. A
   * deep tree is wider than any view, so the view goes sideways as it goes
   * down. The mean of the rows' columns, the middle ones counting most, so it
   * moves evenly while rows scroll by; where a deep branch ends beside a
   * shallow one, of the side with most of the rows only: between the two there
   * is nothing to show. Towards the first and the last row, which never reach
   * the middle, the rows at that end count most. */
  double viewColumn(const std::vector<MoveRow> & rows, double top, double count);

  /* a disassembly as its file has it: two are the same move for move when
   * their texts are (Analyse can replace one with another) */
  std::string separationText(const separation_c & s);

  class MovementTree {
  public:

    /* The tree of `assembly`, one of `problem`'s, at its root; `solution` its
     * stored disassembly (copied; null for none); a removal shown `reach`
     * grid units out; with `rotation` (rotationContextFor the problem), turns
     * too. `problem` must outlive the tree. */
    MovementTree(const problem_c & problem, const assembly_c & assembly, const separation_c * solution,
                 const solverSettings_t & settings, unsigned reach,
                 std::shared_ptr<rotationContext_c> rotation = nullptr);
    ~MovementTree(void);
    MovementTree(const MovementTree &) = delete;
    MovementTree & operator=(const MovementTree &) = delete;

    static constexpr int root = 0;
    /* Analyze all stops at this many nodes: a whole burr's space can be huge */
    static constexpr int defaultBudget = 500000;
    /* the loops' arrows take at most this many lanes at the right */
    static constexpr int maxLanes = 4;

    bool valid(int id) const { return id >= 0 && id < int(m_nodes.size()) && !m_nodes[size_t(id)].gone; }
    const MoveNode & node(int id) const { return m_nodes[size_t(id)]; }
    /* the nodes in the tree, pruned ones not counted; of them, the loops */
    int size(void) const { return m_live; }
    /* every id is below this, the pruned ones' too */
    int idLimit(void) const { return int(m_nodes.size()); }
    int loops(void) const { return m_loops; }
    /* the pieces of the part a node moves in (a Part's, its own) */
    const std::vector<unsigned> & partPieces(int id) const;
    /* a state whose moves can be looked for: not a loop, not a removal into
     * two parts, not one that left single pieces */
    bool isState(int id) const;

    // --- growing it ---------------------------------------------------------------------
    /* Every move from the state, one child each; a move to a state already in
     * the tree is a Loop. Again after a prune, the moves pruned come back;
     * otherwise nothing is added twice. The number of children added. */
    int analyze(int id);
    /* Analyze all: from `id` down, breadth first, until no state is left to
     * analyze or the tree holds `budget` nodes.
     * Each group of pieces is searched as deep as the first state something
     * comes off, every state that deep included, and then its parts are.
     * Past there a loose piece can be almost anywhere: PelikanBurr has 6,314
     * states before it, then 3 to 6 times as many with each move. A run that
     * finds nothing left to search this side of it goes on past it,
     * everywhere: Analyze all again.
     * It opens each state it analyzes, and each analyzed one it passes: the
     * whole tree shows (user feedback 2026-12-13; the rows of a burr's
     * nodes are drawn only where they show). */
    void startAll(int id, int budget = defaultBudget);
    bool allRunning(void) const { return m_allRunning; }
    /* The stored disassembly's way into the tree, to its end, and a run as
     * startAll()'s over its states not analyzed yet, whatever the tree holds
     * already: Analyze all, breadth first, seldom gets there in a burr.
     * False when there is nothing left to analyze on it, or none is stored;
     * budgetReached() stays as it is. */
    bool startPath(void);
    /* counts the analyses that changed a row shown (its children came while
     * every node above it is open): Analyze all redraws only then */
    int shownChanges(void) const { return m_shownChanges; }
    /* A piece of the run: at most `finds` moves of one state's search (a
     * burr's state can have ten thousand), its children added when its
     * search ends. False when the run is over (nothing left, or the budget
     * reached: budgetReached()). Analyze and prune finish a state under way
     * first; stopAll() drops it, not analyzed. */
    bool analyzeNext(int finds = std::numeric_limits<int>::max());
    void stopAll(void);
    bool budgetReached(void) const { return m_budgetReached; }
    /* the last run ended with states not analyzed as they lie past a first
     * removal; startAll() from the same node goes on with them */
    bool stoppedAtRemovals(void) const { return m_stoppedAtRemovals; }
    /* the run under way ends at `budget` nodes, if it does not sooner: at the
     * next state when the tree holds that many */
    void lowerBudget(int budget) { m_budget = std::min(m_budget, budget); }

    /* A state's search in three parts, for a caller that runs the middle
     * one on another thread: with turns searched balanced or slow, the
     * planner took 293 s on one state of AAA_most_rotations (measured
     * 2026-12-14; fast 4 ms). In order:
     * beginAnalyze(id), or beginNext() for Analyze all's next state; then
     * searchStep() until it returns true; then endSearch(), which adds the
     * children as analyze() and analyzeNext() do. dropSearch() leaves the
     * state not analyzed instead.
     *
     * searchStep() alone may run on another thread, one call at a time;
     * until it returns, the caller's thread uses only the const members,
     * setExpanded, reveal and nodeForStep (which add no move the search
     * finds). A search under way must have ended before a begin. */
    bool beginAnalyze(int id);
    /* false when Analyze all is over: nothing left, or the budget reached */
    bool beginNext(void);
    bool searching(void) const { return bool(m_search); }
    /* at most `finds` moves of the search; true when it has found them all */
    bool searchStep(int finds = std::numeric_limits<int>::max()) { return stepSearch(finds); }
    /* the children of the state searched; the number added */
    int endSearch(void);
    void dropSearch(void);

    /* A state's moves without adding them to the tree, for a caller that
     * keeps its own books (MoveDifficulty: a stage's tens of thousands of
     * states would fill a tree with millions of rows). beginProbe(id, state)
     * searches `state`, a state of the part node `id` is one of; then
     * searchStep(), and endProbe() for the moves found, each state once.
     * dropSearch() drops it. */
    void beginProbe(int id, const disassemblerNodePtr & state);
    std::vector<disassemblerNodePtr> endProbe(void);

    /* Keep only the path from the assembly to `id`: every sibling of a node
     * on it goes, with what is below; `id`'s own children stay, and so does
     * the other part of a removal into two parts. A loop whose state went
     * becomes a move again (or points at an equal state that stays). Columns
     * do not change. The number of branches removed. */
    int prune(int id);

    /* The way that goes the deepest in the tree as it is: the most moves
     * from the assembly, each to a state new on the way (a loop leads
     * nowhere new). A removal into two parts goes on in both, one after the
     * other as the player takes them, so their moves add up. Of ways of as
     * many moves, one that takes every piece apart, then the first. The
     * stored disassembly's, with all its moves in the tree, comes before any
     * other: a longer one only makes a detour or ends in a dead end. It ends
     * where the disassembly does, though pieces that stay together may move
     * on. */
    struct Deepest {
      std::vector<int> nodes;   ///< the way's, from the assembly down; both parts' of a split
      int end = root;           ///< its last move, as the player takes them
      int moves = 0;
      bool apart = false;       ///< every piece out at its end
    };
    Deepest deepest(void) const;
    /* Keep only what shows that way: its nodes and every move from them,
     * with nothing below the moves that are not on it. A loop to a state that
     * went becomes a move again, as in prune(). The way, opened; `removed`
     * the number of nodes that went. */
    Deepest pruneToDeepest(int * removed = nullptr);
    /* whether a state's moves were ever looked for in this tree */
    bool explored(void) const { return m_explored; }
    /* whether every state's moves were: no way is missing */
    bool complete(void) const;

    // --- the stored disassembly -----------------------------------------------------------
    /* whether `solution` is the one the tree marks (null: none), move for
     * move: Analyse can replace a disassembly with another */
    bool holdsSolution(const separation_c * solution) const;
    /* its moves, as the player counts them (0 without one) */
    int solutionMoves(void) const { return int(m_steps.size()) - 1 < 0 ? 0 : int(m_steps.size()) - 1; }
    /* how many of them the tree holds */
    int solutionMovesFound(void) const;
    /* whether there is one the tree can hold to its end, its moves added as
     * nodeForStep does */
    bool followSolution(void) { return solutionMoves() > 0 && nodeForStep(solutionMoves()) >= 0; }
    /* The node of the player's step `step` (0 the assembly): the path's
     * states are added as far as needed, each the stored move from the one
     * before, without analyzing (a burr's state can have ten thousand
     * moves). -1 when it cannot be found (no stored disassembly, a step
     * past its end, or one past a turn in a tree that only slides). */
    int nodeForStep(int step);

    // --- showing it -------------------------------------------------------------------------
    bool expanded(int id) const { return valid(id) && m_nodes[size_t(id)].expanded; }
    void setExpanded(int id, bool open);
    /* every node above `id` expanded, so its row shows */
    void reveal(int id);
    MoveRows rows(void) const;
    /* where `id` has every piece */
    void positions(int id, MovePositions & out) const;
    /* a fraction t (0..1) of the way along the move into `id` from its
     * parent's state, in `id`'s frame: a turn along its path, a slide in a
     * straight line; t 1 is positions(id) */
    void moveAt(int id, float t, MovePositions & out) const;
    /* whether the moves include turns */
    bool turns(void) const;
    /* whether its rotation context skipped turns (rotationContext_c::getSkipped),
     * in this tree or another that shares it: a move may be missing */
    bool turnsSkipped(void) const;

  private:

    struct Part {
      std::vector<unsigned> pieces;              ///< by number in the assembly, as the library orders them
      const separation_c * solution = nullptr;   ///< the stored disassembly's part with these pieces
      std::vector<unsigned> solutionIndex;       ///< a piece's index in `solution`, by its index here
      std::vector<int> stepNode;                 ///< the node of each of `solution`'s states, -1 not found yet
      std::unordered_multimap<unsigned, int> states;   ///< the part's live states, by hash
      int outAt = -1;                            ///< least depth of a state something comes off, -1 none known
    };

    int addNode(MoveNode n);
    /* `storedPath`: a turn of the stored disassembly, its path as saved */
    int addChild(int parent, const disassemblerNodePtr & found, const rotationGeometry::pathSpec_t * storedPath = nullptr);
    int newPart(std::vector<unsigned> pieces, const disassemblerNode_c & from, const std::vector<unsigned> & fromPieces,
                int rootNode);
    void registerState(int id);
    void forgetState(int id);
    int findState(int part, const disassemblerNode_c & state) const;
    bool sameState(const Part & p, const disassemblerNode_c & n, unsigned k) const;
    /* The stored disassembly's path. Only nodes on it hold its steps: a
     * node's step, a part's stepNode, the separation a part is linked to
     * (m_partOf). A state reached off the path first is taken over by the
     * path's move to it (takeOver), so the path never runs into a loop. */
    // the step a state of `part` is (its part linked), -1 none
    int stepOf(int part, const disassemblerNode_c & state) const;
    // the step of the removal `f` from `parentId`, if it is the stored one; -1 not
    int removalStep(int parentId, const disassemblerNode_c & f) const;
    // `up`'s removed or left part with the pieces `set`, null none
    static const separation_c * sepOf(const separation_c * up, const std::vector<unsigned> & set);
    void linkPart(int part, const separation_c * sep);
    // whether `id` is on the path, its step and what it holds, from its parent's
    void setPathOf(int id);
    // setPathOf for `top` and every node below it the path can reach
    void relink(int top);
    // `y`, a Move on the path to the state `x` holds off it, holds it instead:
    // `x`'s subtree moves below `y` and `x` becomes a loop to it
    void takeOver(int y, int x, bool relinkAfter = true);
    void removeSubtree(int id);
    void retargetLoops(void);
    void sortChildren(int id);
    // a state's search, in pieces (analyzeNext) or whole (analyze)
    struct Search;
    void beginSearch(int id);
    void beginSearch(int id, int part, const disassemblerNodePtr & state);
    bool stepSearch(int finds);
    /* `f`, found by the search under way, slides the very group one of its
     * removals takes out, the same way: the removal partway (the analysator
     * leaves out most of them; a merge of two slides can still make one) */
    bool partOfRemoval(const Search & s, const disassemblerNode_c & f) const;
    void finishSearch(void);
    int ensure(const separation_c * sep, unsigned k);
    void addPathStep(int prevId, int part, unsigned k);

    std::unique_ptr<movementAnalysator_c> m_analysator;
    std::unique_ptr<separation_c> m_solution;
    /* each piece's orientation in the assembly's state, by number in the
     * assembly: a stored state without orientations has these */
    std::vector<int> m_startTrans;
    unsigned m_reach;
    unsigned m_pieceCount;
    std::vector<MoveNode> m_nodes;
    /* a deque: the analysator keeps the address of the pieces it was given */
    std::deque<Part> m_parts;
    int m_live = 0;
    int m_loops = 0;                ///< of these, the loops

    // the stored disassembly in the player's order: step -> (its part, the state)
    std::vector<std::pair<const separation_c *, unsigned>> m_steps;
    std::map<const separation_c *, int> m_base;                      ///< the step of a part's first state
    std::map<const separation_c *, const separation_c *> m_parentOf;
    std::map<const separation_c *, int> m_partOf;

    // Analyze all
    std::deque<int> m_queue;
    int m_budget = defaultBudget;
    bool m_allRunning = false;
    bool m_alongPath = false;       ///< startPath's run: only the states queued, whatever the budget
    bool m_budgetReached = false;
    /* where the run stops: past the first removal of a state's part, as deep
     * as Part::outAt -- in the part it began in, when it began past that, the
     * first removal the run meets (m_runOut) */
    void noteRemoval(int id);
    bool pastRemoval(int id) const;
    bool m_past = false;            ///< the run goes on past the removals
    int m_from = -1, m_runOut = -1;
    int m_searched = 0;             ///< states the run searched
    std::vector<int> m_held;        ///< the states it left, past a removal
    bool m_stoppedAtRemovals = false;
    std::unique_ptr<Search> m_search;
    int m_shownChanges = 0;
    bool m_explored = false;
  };
}

#endif
