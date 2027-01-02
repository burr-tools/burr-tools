/* Tests for btui's Movements explorer tree: the states an assembly moves
 * into, loops, removals into parts, the stored disassembly's path, Analyze
 * all, prune, the rows' lines and the pieces' positions (C19 §5).
 */
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "../src/uicore/movementtree.h"
#include "../src/uicore/solutionscene.h"

#include "../src/lib/assembly.h"
#include "../src/lib/disassembly.h"
#include "../src/lib/problem.h"
#include "../src/lib/puzzle.h"
#include "../src/lib/rotationtables.h"
#include "../src/lib/solution.h"
#include "../src/lib/solvethread.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <thread>

using namespace btui;

namespace {

  /* Pelikan Burr, solved with its disassembly; solved once for every test */
  const problem_c & pelikan(void) {
    static std::unique_ptr<puzzle_c> p;
    if (!p) {
      p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
      REQUIRE(p);
      problem_c & prob = *p->getProblem(0);
      prob.removeAllSolutions();
      solveThread_c t(prob, solveThread_c::PAR_REDUCE | solveThread_c::PAR_DISASSM, bttest::withThreads(1));
      REQUIRE(t.start());
      while (t.currentAction() != solveThread_c::ACT_FINISHED && t.currentAction() != solveThread_c::ACT_ERROR)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      REQUIRE(prob.getNumberOfSavedSolutions() == 1);
      REQUIRE(prob.getSavedSolution(0)->getDisassembly());
    }
    return *p->getProblem(0);
  }

  std::unique_ptr<MovementTree> treeOf(const problem_c & prob, bool withSolution = true) {
    const solution_c * s = prob.getSavedSolution(0);
    return std::make_unique<MovementTree>(prob, *s->getAssembly(), withSolution ? s->getDisassembly() : nullptr,
                                          bttest::settings(), 20);
  }

  /* AAA_most_rotations with its stored disassembly, which turns pieces four
   * times (balanced, at the legacy play 0.002 and bevel 0.03) */
  const problem_c & turning(void) {
    static std::unique_ptr<puzzle_c> p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
    REQUIRE(p);
    return *p->getProblem(0);
  }

  /* the turning file's tree; its turns searched `mode`, by `context` if given */
  std::unique_ptr<MovementTree> turningTree(bool turns = true, rotationMode_e mode = ROTATION_FAST,
                                            std::shared_ptr<rotationContext_c> context = nullptr) {
    const problem_c & prob = turning();
    solverSettings_t settings = bttest::settings();
    settings.rotation.mode = mode;
    if (turns && !context)
      context = rotationContextFor(prob, settings.rotation);
    const solution_c * s = prob.getSavedSolution(0);
    return std::make_unique<MovementTree>(prob, *s->getAssembly(), s->getDisassembly(), settings, 20,
                                          turns ? std::move(context) : nullptr);
  }

  /* what a state's children are, in order: kind, pieces, shift, turned */
  std::vector<std::string> childrenOf(const MovementTree & t, int id) {
    std::vector<std::string> out;
    for (int c : t.node(id).children) {
      const MoveNode & n = t.node(c);
      std::string s = std::to_string(int(n.kind)) + (n.turn ? " turn" : " slide");
      for (unsigned p : n.pieces)
        s += " " + std::to_string(p);
      for (const auto & v : n.shift)
        s += " (" + std::to_string(v[0]) + "," + std::to_string(v[1]) + "," + std::to_string(v[2]) + ")";
      out.push_back(s);
    }
    return out;
  }

  /* the player's step of the stored disassembly's first turn */
  int firstTurnStep(const MovementTree & t) {
    auto & tree = const_cast<MovementTree &>(t);
    for (int g = 1; g <= tree.solutionMoves(); g++) {
      const int id = tree.nodeForStep(g);
      if (id >= 0 && tree.node(id).turn)
        return g;
    }
    return -1;
  }

  /* where a piece is drawn at `positions`: its mesh's bounds and middle */
  struct Drawn {
    Vec3 lo, hi, mean;
    size_t count = 0;
  };
  Drawn drawnAt(const SolutionScene & scene, MovePositions & positions, unsigned piece) {
    std::vector<PieceState> states(size_t(scene.pieceCount()) + 8, PieceState::Hidden);
    states[piece] = PieceState::Solid;
    ShapeMesh m;
    std::vector<LineSeg> wire;
    scene.compose(m, wire, &positions, states, true);
    Drawn d;
    d.lo = { 1e9f, 1e9f, 1e9f };
    d.hi = d.lo * -1.0f;
    Vec3 sum{ 0, 0, 0 };
    for (const auto * list : { &m.opaque, &m.translucent })
      for (const MeshVertex & v : *list) {
        const Vec3 p{ v.pos[0], v.pos[1], v.pos[2] };
        d.lo = { std::min(d.lo.x, p.x), std::min(d.lo.y, p.y), std::min(d.lo.z, p.z) };
        d.hi = { std::max(d.hi.x, p.x), std::max(d.hi.y, p.y), std::max(d.hi.z, p.z) };
        sum = sum + p;
        d.count++;
      }
    if (d.count)
      d.mean = sum * (1.0f / float(d.count));
    return d;
  }
  bool near(Vec3 a, Vec3 b, float eps) {
    return std::abs(a.x - b.x) < eps && std::abs(a.y - b.y) < eps && std::abs(a.z - b.z) < eps;
  }

  int childOfKind(const MovementTree & t, int id, MoveKind k) {
    for (int c : t.node(id).children)
      if (t.valid(c) && t.node(c).kind == k)
        return c;
    return -1;
  }
}

TEST_CASE("the tree starts at the assembly, and Analyze adds each move from a state once", "[ui][movements]") {
  auto t = treeOf(pelikan());
  CHECK(t->size() == 1);
  CHECK(t->node(MovementTree::root).kind == MoveKind::Root);
  CHECK(t->node(MovementTree::root).onPath);
  CHECK(t->node(MovementTree::root).step == 0);
  CHECK(t->isState(MovementTree::root));

  const int added = t->analyze(MovementTree::root);
  CHECK(added > 0);
  CHECK(t->size() == 1 + added);
  CHECK(t->node(MovementTree::root).analyzed);
  // a second Analyze finds nothing new
  CHECK(t->analyze(MovementTree::root) == 0);
  // every child is a move from the assembly, naming the pieces that move and by how much
  for (int c : t->node(MovementTree::root).children) {
    const MoveNode & n = t->node(c);
    CHECK(n.parent == MovementTree::root);
    CHECK(n.depth == 1);
    CHECK_FALSE(n.pieces.empty());
    CHECK(n.pieces.size() == n.shift.size());
    // the smaller group is the one said to move
    CHECK(n.pieces.size() * 2 <= t->partPieces(c).size());
  }
}

TEST_CASE("a move back to a state in the tree is a loop to it, never analyzed", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->analyze(MovementTree::root);
  const int move = childOfKind(*t, MovementTree::root, MoveKind::Move);
  REQUIRE(move >= 0);
  t->analyze(move);
  // moving the same pieces back returns to the assembly
  int back = -1;
  for (int c : t->node(move).children)
    if (t->node(c).kind == MoveKind::Loop && t->node(c).loopTarget == MovementTree::root)
      back = c;
  REQUIRE(back >= 0);
  CHECK_FALSE(t->isState(back));
  CHECK(t->analyze(back) == 0);
  CHECK_FALSE(t->node(back).onPath);
  // loops come last among a node's children
  const auto & kids = t->node(move).children;
  const auto firstLoop = std::find_if(kids.begin(), kids.end(), [&](int c) { return t->node(c).kind == MoveKind::Loop; });
  CHECK(std::all_of(firstLoop, kids.end(), [&](int c) { return t->node(c).kind == MoveKind::Loop; }));
}

TEST_CASE("the stored disassembly's every step is found, along its path, removals splitting the pieces", "[ui][movements]") {
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  const separation_c * d = prob.getSavedSolution(0)->getDisassembly();
  REQUIRE(t->solutionMoves() == int(d->sumMoves()));
  CHECK(t->solutionMovesFound() == 0);

  int removals = 0;
  for (int g = 0; g <= t->solutionMoves(); g++) {
    const int id = t->nodeForStep(g);
    REQUIRE(id >= 0);
    CHECK(t->node(id).step == g);
    CHECK(t->node(id).onPath);
    if (t->node(id).kind == MoveKind::Removal)
      removals++;
  }
  CHECK(removals > 0);
  CHECK(t->solutionMovesFound() == t->solutionMoves());
  CHECK(t->nodeForStep(t->solutionMoves() + 1) == -1);
  CHECK(t->nodeForStep(-1) == -1);

  // every node on the path continues from one that is too: the rows' solution line is unbroken
  for (int g = 1; g <= t->solutionMoves(); g++) {
    int id = t->nodeForStep(g);
    for (int p = t->node(id).parent; p >= 0; p = t->node(p).parent)
      CHECK(t->node(p).onPath);
  }
}

TEST_CASE("following the player adds only the path's states; Analyze adds the rest beside them", "[ui][movements]") {
  auto whole = treeOf(pelikan());
  const int moves = whole->analyze(MovementTree::root);

  auto t = treeOf(pelikan());
  const int three = t->nodeForStep(3);
  REQUIRE(three >= 0);
  CHECK(t->size() == 4);                     // the assembly and three moves, nothing searched
  CHECK_FALSE(t->node(MovementTree::root).analyzed);
  CHECK(t->node(MovementTree::root).children.size() == 1);
  // shown, each step a column right of the one before, as Analyze would show it
  t->reveal(three);
  const btui::MoveRows rows = t->rows();
  REQUIRE(rows.size() == 4);
  for (int i = 0; i < 4; i++)
    CHECK(rows[size_t(i)].column == i);
  const int one = t->nodeForStep(1);
  // the path's move is the one the analysator finds, and Analyze does not add it twice
  CHECK(t->analyze(MovementTree::root) == moves - 1);
  CHECK(t->node(MovementTree::root).children.size() == size_t(moves));
  CHECK(t->node(MovementTree::root).children[0] == one);    // still first, still on the path
  CHECK(t->node(one).onPath);
  CHECK(t->nodeForStep(1) == one);
  const MoveNode & a = whole->node(whole->node(MovementTree::root).children[0]);
  CHECK(a.pieces == t->node(one).pieces);
  CHECK(a.shift == t->node(one).shift);
}

TEST_CASE("a solution state found off the path first is taken over by the path's move to it", "[ui][movements]") {
  /* review of #246, item 3: every other move from the assembly analyzed
   * before the path's first one; some reach the path's later states first */
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  t->analyze(MovementTree::root);
  const int first = t->node(MovementTree::root).children[0];
  REQUIRE(t->node(first).onPath);
  for (int c : std::vector<int>(t->node(MovementTree::root).children))
    if (c != first && t->isState(c))
      t->analyze(c);
  CHECK(t->solutionMovesFound() == 1);          // only what is on the path counts
  // Analyze of the path's move takes it over (the player's step, below, too)
  t->analyze(first);
  CHECK(t->solutionMovesFound() == 2);

  // the path's state at step 2 was held off the path: that node is a loop to it now
  const int two = t->nodeForStep(2);
  REQUIRE(two >= 0);
  CHECK(t->node(two).parent == first);
  CHECK(t->node(two).kind == MoveKind::Move);
  bool tookOver = false;
  for (int id = 0; id < two; id++)
    tookOver = tookOver || (t->valid(id) && t->node(id).kind == MoveKind::Loop && t->node(id).loopTarget == two);
  CHECK(tookOver);

  // and the whole path is unbroken, every step on it, none a loop
  for (int g = 1; g <= t->solutionMoves(); g++) {
    const int id = t->nodeForStep(g);
    REQUIRE(id >= 0);
    CHECK(t->node(id).kind != MoveKind::Loop);
    CHECK(t->node(id).step == g);
    for (int p = id; p >= 0; p = t->node(p).parent)
      CHECK(t->node(p).onPath);
  }
  CHECK(t->solutionMovesFound() == t->solutionMoves());
  // what was found below the state before is below the path's node now, one deeper
  for (int c : t->node(two).children)
    CHECK(t->node(c).depth == t->node(two).depth + 1);
}

TEST_CASE("the player's step onto a state found off the path takes it over too", "[ui][movements]") {
  // as above, but the path's move is only a loop when the player gets there
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  t->analyze(MovementTree::root);
  const int first = t->node(MovementTree::root).children[0];
  for (int c : std::vector<int>(t->node(MovementTree::root).children))
    if (c != first && t->isState(c))
      t->analyze(c);
  const int two = t->nodeForStep(2);
  REQUIRE(two >= 0);
  CHECK(t->node(two).onPath);
  CHECK(t->node(two).parent == first);
  t->analyze(first);                             // knows the move: nothing twice
  CHECK(t->nodeForStep(2) == two);
  CHECK(t->solutionMovesFound() == 2);
}

TEST_CASE("after Analyze all off the path, the path is whole and counted as drawn", "[ui][movements]") {
  // the reviewer's "58 of 108 moves" while one step was drawn as the path
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  t->analyze(MovementTree::root);
  const int first = t->node(MovementTree::root).children[0];
  for (int c : std::vector<int>(t->node(MovementTree::root).children))
    if (c != first && t->isState(c)) {
      t->startAll(c, t->size() + 1500);
      while (t->analyzeNext()) {}
    }
  CHECK(t->solutionMovesFound() == 1);
  t->startAll(first, t->size() + 1500);
  while (t->analyzeNext()) {}
  // every step counted is on the path, its parent too
  int counted = 0;
  for (int id = 0; id < t->idLimit(); id++)
    if (t->valid(id) && t->node(id).onPath) {
      CHECK(t->node(id).kind != MoveKind::Loop);
      if (id != MovementTree::root)
        CHECK(t->node(t->node(id).parent).onPath);
      if (t->node(id).kind != MoveKind::Part && id != MovementTree::root)
        counted++;
    }
  CHECK(t->solutionMovesFound() == counted);
  for (int g = 1; g <= t->solutionMoves(); g++) {
    const int id = t->nodeForStep(g);
    REQUIRE(id >= 0);
    CHECK(t->node(id).step == g);
    for (int p = id; p >= 0; p = t->node(p).parent)
      CHECK(t->node(p).onPath);
  }
  CHECK(t->solutionMovesFound() == t->solutionMoves());
}

TEST_CASE("on the triangular grid a removal along x is the stored one, never added twice", "[ui][movements]") {
  /* review of #246, item 2: its x direction is 2 cells (movementcache_1.cpp) */
  std::unique_ptr<puzzle_c> p = puzzle_c::load("examples/Prisgon.xmpuzzle");
  REQUIRE(p);
  int removals = 0;
  for (unsigned pi = 0; pi < p->getNumberOfProblems(); pi++) {
    const problem_c & prob = *p->getProblem(pi);
    if (prob.getNumberOfSavedSolutions() == 0 || !prob.getSavedSolution(0)->getDisassembly())
      continue;
    auto t = treeOf(prob);
    for (int g = 0; g < t->solutionMoves(); g++) {
      const int id = t->nodeForStep(g);
      REQUIRE(id >= 0);
      if (!t->isState(id))
        continue;
      t->analyze(id);
      const int size = t->size();
      const int next = t->nodeForStep(g + 1);
      REQUIRE(next >= 0);
      CHECK(t->size() == size);                  // Analyze found it already
      CHECK(t->node(next).onPath);
      if (t->node(next).kind == MoveKind::Removal)
        removals++;
    }
    CHECK(t->solutionMovesFound() == t->solutionMoves());
  }
  CHECK(removals > 0);
}

TEST_CASE("a removal stored by an older version is the one Analyze finds, never added twice", "[ui][movements]") {
  // as the files have them, not solved again: 30000 a unit, not today's 20000
  for (const char * file : { "examples/PelikanBurr.xmpuzzle", "examples/CubeInCage.xmpuzzle" }) {
    INFO(file);
    std::unique_ptr<puzzle_c> p = puzzle_c::load(file);
    REQUIRE(p);
    const problem_c & prob = *p->getProblem(0);
    REQUIRE(prob.getNumberOfSavedSolutions() > 0);
    REQUIRE(prob.getSavedSolution(0)->getDisassembly());
    auto t = treeOf(prob);
    // the player's step first here, the analysis first in t
    auto u = treeOf(prob);
    int removals = 0;
    for (int g = 0; g < t->solutionMoves(); g++) {
      const int id = t->nodeForStep(g);
      REQUIRE(id >= 0);
      if (!t->isState(id))
        continue;
      t->analyze(id);
      const int size = t->size();
      const int next = t->nodeForStep(g + 1);
      REQUIRE(next >= 0);
      CHECK(t->size() == size);
      CHECK(t->node(next).onPath);
      if (t->node(next).kind != MoveKind::Removal)
        continue;
      removals++;
      for (const auto & v : t->node(next).shift)
        CHECK(std::abs(v[0]) + std::abs(v[1]) + std::abs(v[2]) == 1);
      REQUIRE(u->nodeForStep(g + 1) >= 0);
      u->analyze(u->nodeForStep(g));
      CHECK(u->node(u->nodeForStep(g)).children.size() == t->node(id).children.size());
    }
    CHECK(removals > 1);
    CHECK(t->solutionMovesFound() == t->solutionMoves());
  }
}

TEST_CASE("the tree knows the disassembly it marks, move for move", "[ui][movements]") {
  const problem_c & prob = pelikan();
  const separation_c * d = prob.getSavedSolution(0)->getDisassembly();
  auto t = treeOf(prob);
  CHECK(t->holdsSolution(d));
  const separation_c copy(d);
  CHECK(t->holdsSolution(&copy));
  CHECK_FALSE(t->holdsSolution(nullptr));
  std::unique_ptr<puzzle_c> other = puzzle_c::load("examples/Prisgon.xmpuzzle");
  REQUIRE(other);
  CHECK_FALSE(t->holdsSolution(other->getProblem(0)->getSavedSolution(0)->getDisassembly()));
  CHECK(treeOf(prob, false)->holdsSolution(nullptr));
  CHECK_FALSE(treeOf(prob, false)->holdsSolution(d));
}

TEST_CASE("the tree tells disassemblies apart that differ only in a turn", "[ui][movements][rotations]") {
  auto p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
  REQUIRE(p);
  auto t = treeOf(*p->getProblem(0));
  CHECK(t->holdsSolution(p->getProblem(0)->getSavedSolution(0)->getDisassembly()));

  // the same moves, one turn a little later on its path
  std::ostringstream out;
  p->save(out);
  std::string text = out.str();
  const std::string waypoint = "9.140625 ";
  const size_t at = text.find(waypoint);
  REQUIRE(at != std::string::npos);
  text.replace(at, waypoint.size(), "9.150625 ");
  std::istringstream in(text);
  auto other = puzzle_c::load(in);
  CHECK_FALSE(t->holdsSolution(other->getProblem(0)->getSavedSolution(0)->getDisassembly()));
}

TEST_CASE("without a stored disassembly nothing is on a path, and no step has a node", "[ui][movements]") {
  auto t = treeOf(pelikan(), false);
  CHECK(t->solutionMoves() == 0);
  CHECK_FALSE(t->node(MovementTree::root).onPath);
  CHECK(t->nodeForStep(0) == -1);
  t->analyze(MovementTree::root);
  for (int c : t->node(MovementTree::root).children)
    CHECK_FALSE(t->node(c).onPath);
}

TEST_CASE("a removal into single pieces is done, into one bigger part it is that part's state", "[ui][movements]") {
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  for (int g = 0; g <= t->solutionMoves(); g++)
    t->nodeForStep(g);
  bool sawPartState = false;
  for (int id = 0; id < 100000; id++) {
    if (!t->valid(id) || t->node(id).kind != MoveKind::Removal)
      continue;
    const MoveNode & n = t->node(id);
    const size_t inPart = t->partPieces(id).size();
    const size_t out = n.pieces.size(), left = inPart - out;
    if (out == 1 && left == 1)
      CHECK(n.done);
    if ((out > 1) != (left > 1)) {
      CHECK(t->isState(id));
      sawPartState = true;
    }
    if (out > 1 && left > 1) {
      CHECK(n.children.size() >= 2);
      CHECK(t->node(n.children[0]).kind == MoveKind::Part);
    }
  }
  CHECK(sawPartState);
}

namespace {

  /* the most moves below `id`, by plain recursion: what deepest() must find */
  int longest(const MovementTree & t, int id) {
    const MoveNode & n = t.node(id);
    int best = 0;
    const bool split = n.kind == MoveKind::Removal && !n.children.empty()
                       && t.node(n.children.front()).kind == MoveKind::Part;
    for (int c : n.children) {
      const MoveNode & k = t.node(c);
      if (k.kind == MoveKind::Loop || (k.nearer >= 0 && !k.analyzed))
        continue;
      const int below = longest(t, c) + (k.kind == MoveKind::Part ? 0 : 1);
      best = split ? best + below : std::max(best, below);
    }
    return best;
  }

  void analyzeAll(MovementTree & t, int budget) {
    t.startAll(MovementTree::root, budget);
    while (t.analyzeNext()) {}
  }
}

TEST_CASE("the deepest path keeps the moves beside it and nothing below them", "[ui][movements]") {
  // without its disassembly, as an assembly nobody took apart yet
  auto t = treeOf(pelikan(), false);
  CHECK_FALSE(t->explored());
  CHECK(t->deepest().moves == 0);
  analyzeAll(*t, 3000);
  CHECK(t->explored());
  const MovementTree::Deepest d = t->deepest();
  CHECK(d.moves > 3);
  CHECK(d.moves == longest(*t, MovementTree::root));
  REQUIRE(d.nodes.front() == MovementTree::root);
  CHECK(t->node(d.end).depth == d.moves);             // no split on the way: one line
  REQUIRE(d.nodes.size() == size_t(d.moves) + 1);
  std::map<int, size_t> beside;
  for (size_t i = 0; i < d.nodes.size(); i++) {
    CHECK(t->node(d.nodes[i]).kind != MoveKind::Loop);
    if (i > 0)
      CHECK(t->node(d.nodes[i]).parent == d.nodes[i - 1]);
    beside[d.nodes[i]] = t->node(d.nodes[i]).children.size();
  }

  const int before = t->size();
  int removed = 0;
  const MovementTree::Deepest kept = t->pruneToDeepest(&removed);
  CHECK(kept.nodes == d.nodes);
  CHECK(removed > 0);
  CHECK(t->size() == before - removed);
  const std::set<int> on(d.nodes.begin(), d.nodes.end());
  size_t shown = 1;
  for (int id : d.nodes) {
    REQUIRE(t->valid(id));
    CHECK(t->node(id).children.size() == beside[id]);   // every move from the path's states stays
    shown += beside[id];
    for (int c : t->node(id).children) {
      REQUIRE(t->valid(c));
      if (!on.count(c))
        for (int part : t->node(c).children) {          // a removal into two parts keeps them, bare
          CHECK(t->node(part).kind == MoveKind::Part);
          CHECK(t->node(part).children.empty());
        }
      if (t->node(c).kind == MoveKind::Loop)
        CHECK(t->valid(t->node(c).loopTarget));
    }
  }
  CHECK(t->rows().size() == shown);                     // the whole of it open

  // again: nothing more to prune, the same way -- a loop to a state that
  // went is a move again, but not a way deeper
  const MovementTree::Deepest again = t->pruneToDeepest(&removed);
  CHECK(removed == 0);
  CHECK(again.nodes == d.nodes);
}

TEST_CASE("analyzed again after a prune to the deepest path, the tree is as deep as before", "[ui][movements]") {
  // the turning puzzle only slid: its whole tree is some fifty nodes
  auto t = turningTree(false);
  analyzeAll(*t, 5000);
  REQUIRE_FALSE(t->budgetReached());
  const int size = t->size(), moves = t->deepest().moves;
  CHECK(moves > 1);
  int removed = 0;
  t->pruneToDeepest(&removed);
  REQUIRE(removed > 0);
  analyzeAll(*t, 5000);
  CHECK(t->size() == size);
  CHECK(t->deepest().moves == moves);
  CHECK(longest(*t, MovementTree::root) == moves);

  // a burr's, as far as a budget goes: a state's depth is again the fewest
  // moves to it, though the prune left some held the long way round
  auto b = treeOf(pelikan(), false);
  analyzeAll(*b, 1500);
  const int deep = b->deepest().moves;
  b->pruneToDeepest();
  analyzeAll(*b, 1500);
  CHECK(b->deepest().moves <= deep + 1);
  for (int id = 0; id < b->idLimit(); id++)
    if (b->valid(id) && b->node(id).kind == MoveKind::Loop && b->valid(b->node(id).loopTarget)
        && b->node(b->node(id).loopTarget).nearer < 0)
      CHECK(b->node(b->node(id).loopTarget).depth <= b->node(id).depth);
}

TEST_CASE("the deepest path goes on in both parts of a split, their moves added", "[ui][movements]") {
  // along the stored disassembly, which comes apart: only its own states are in the tree
  auto t = treeOf(pelikan());
  for (int g = 1; g <= t->solutionMoves(); g++)
    REQUIRE(t->nodeForStep(g) >= 0);
  bool split = false;
  for (int id = 0; id < t->idLimit(); id++)
    split = split || (t->valid(id) && t->node(id).kind == MoveKind::Part);
  const MovementTree::Deepest d = t->deepest();
  CHECK(d.moves == longest(*t, MovementTree::root));
  CHECK(d.moves == t->solutionMoves());
  CHECK(d.apart);
  CHECK(split);
  CHECK(d.nodes.size() == size_t(t->size()));
}

TEST_CASE("the stored disassembly's way is analyzed to its end past Analyze all's limit, and is the deepest", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->startAll(MovementTree::root, 500);
  while (t->analyzeNext()) {}
  CHECK(t->budgetReached());
  CHECK(t->deepest().moves < t->solutionMoves());
  REQUIRE(t->startPath());
  while (t->analyzeNext()) {}
  CHECK_FALSE(t->allRunning());
  CHECK(t->budgetReached());                 // the rest is as far as it was
  CHECK_FALSE(t->startPath());               // nothing left on it
  CHECK(t->solutionMovesFound() == t->solutionMoves());
  const MovementTree::Deepest d = t->pruneToDeepest();
  CHECK(d.moves == t->solutionMoves());
  CHECK(d.apart);
  CHECK(d.end == t->nodeForStep(t->solutionMoves()));
  for (int id : d.nodes) {
    CHECK(t->node(id).onPath);
    // every move beside the way is there, too
    if (t->isState(id))
      CHECK(t->node(id).analyzed);
  }
  // without a stored one there is no such way
  CHECK_FALSE(treeOf(pelikan(), false)->startPath());
  CHECK_FALSE(treeOf(pelikan(), false)->followSolution());

  /* explored further there is a longer one: in the last split a piece slides
   * once before it comes out, though it could at once. That is no deeper */
  auto u = treeOf(pelikan());
  CHECK(u->followSolution());
  for (int run = 0; run < 2; run++) {          // up to the first removals, then past them
    u->startAll(MovementTree::root, 250000);
    while (u->analyzeNext()) {}
  }
  while (u->startPath() && u->analyzeNext()) {}
  CHECK(longest(*u, MovementTree::root) > u->solutionMoves());
  CHECK(u->deepest().moves == u->solutionMoves());
  CHECK(u->deepest().end == u->nodeForStep(u->solutionMoves()));
}

TEST_CASE("the stored disassembly's way ends where it leaves a group together", "[ui][movements]") {
  // the last four pieces of CubeInCage stay together, and can still move
  const std::unique_ptr<puzzle_c> p = puzzle_c::load("examples/CubeInCage.xmpuzzle");
  REQUIRE(p);
  for (int runs = 0; runs <= 2; runs++) {
    INFO("after Analyze all " << runs << " times");
    auto t = treeOf(*p->getProblem(0));
    for (int i = 0; i < runs; i++)
      analyzeAll(*t, 100000);
    REQUIRE(t->followSolution());
    while (t->startPath() && t->analyzeNext()) {}
    REQUIRE(t->solutionMoves() == 16);
    REQUIRE(longest(*t, MovementTree::root) > 16);
    const MovementTree::Deepest d = t->pruneToDeepest();
    CHECK(d.moves == 16);
    CHECK_FALSE(d.apart);
    CHECK(d.end == t->nodeForStep(16));
    for (int id : d.nodes)
      CHECK(t->node(id).onPath);
  }
}

namespace {
  /* `s` with one part of its first removal into two left together: the
   * removed one or the part left */
  std::unique_ptr<separation_c> keptTogether(const separation_c & s, bool removed, bool & done) {
    const bool here = !done && s.getRemoved() && s.getLeft();
    done = done || here;
    std::unique_ptr<separation_c> r, l;
    if (s.getRemoved() && !(here && removed))
      r = keptTogether(*s.getRemoved(), removed, done);
    if (s.getLeft() && !(here && !removed))
      l = keptTogether(*s.getLeft(), removed, done);
    auto out = std::make_unique<separation_c>(std::move(r), std::move(l), s.getPieces());
    std::vector<state_c> states;
    for (unsigned i = 0; i <= s.getMoves(); i++)
      states.emplace_back(s.getState(i), s.getPieceNumber());
    out->addstates(std::move(states));
    return out;
  }
}

TEST_CASE("the stored disassembly's way adds no moves in a split's part that stays together", "[ui][movements]") {
  const problem_c & prob = pelikan();
  const solution_c * s = prob.getSavedSolution(0);
  for (const bool removed : { true, false }) {
    INFO((removed ? "the part removed" : "the part left") << " stays together");
    bool done = false;
    const auto sep = keptTogether(*s->getDisassembly(), removed, done);
    REQUIRE(done);
    MovementTree t(prob, *s->getAssembly(), sep.get(), bttest::settings(), 20);
    REQUIRE(t.solutionMoves() < int(s->getDisassembly()->sumMoves()));
    REQUIRE(t.followSolution());
    while (t.startPath() && t.analyzeNext()) {}
    const MovementTree::Deepest d = t.pruneToDeepest();
    CHECK(d.moves == t.solutionMoves());
    CHECK_FALSE(d.apart);
    CHECK(d.end == t.nodeForStep(t.solutionMoves()));
    int together = 0, moves = 0;
    for (int id : d.nodes) {
      const MoveNode & n = t.node(id);
      moves += n.kind == MoveKind::Move || n.kind == MoveKind::Removal ? 1 : 0;
      if (n.onPath)
        continue;
      // only the part itself, its moves beside the way
      together++;
      CHECK(n.kind == MoveKind::Part);
      CHECK(n.analyzed);
      CHECK_FALSE(n.children.empty());
    }
    CHECK(together == 1);
    CHECK(moves == d.moves);
  }
}

TEST_CASE("a tree is complete once every state's moves were looked for", "[ui][movements]") {
  auto t = turningTree(false);                 // some fifty nodes
  CHECK_FALSE(t->complete());
  t->analyze(MovementTree::root);
  CHECK(t->explored());
  CHECK_FALSE(t->complete());                  // the moves' own are not known
  t->startAll(MovementTree::root);
  REQUIRE(t->analyzeNext());
  REQUIRE(t->analyzeNext());
  t->stopAll();
  CHECK_FALSE(t->budgetReached());
  CHECK_FALSE(t->stoppedAtRemovals());
  CHECK_FALSE(t->complete());                  // stopped part way
  for (int run = 0; run < 2; run++)
    analyzeAll(*t, 5000);
  REQUIRE_FALSE(t->budgetReached());
  CHECK(t->complete());
  int removed = 0;
  t->pruneToDeepest(&removed);
  REQUIRE(removed > 0);
  CHECK_FALSE(t->complete());                  // what went is to be found again
}

TEST_CASE("Analyze all goes breadth first until nothing is left or the budget is reached", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->startAll(MovementTree::root, 40);
  CHECK(t->allRunning());
  int steps = 0;
  while (t->analyzeNext())
    steps++;
  CHECK(steps > 0);
  CHECK_FALSE(t->allRunning());
  CHECK(t->budgetReached());
  // the budget is checked before each node: one node's moves may pass it
  CHECK(t->size() >= 40);
  // it opens what it analyzed: every node shows, below open states only
  size_t live = 0;
  for (int id = 0; id < t->idLimit(); id++)
    if (t->valid(id)) {
      live++;
      const MoveNode & n = t->node(id);
      if (n.analyzed && !n.children.empty())
        CHECK(n.expanded);
    }
  CHECK(t->rows().size() == live);
}

TEST_CASE("Analyze all takes each group to where something first comes off, and again goes on past it", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->startAll(MovementTree::root);
  while (t->analyzeNext()) {}
  // the whole burr, which has no end past there (design 2026-12-10 section 9)
  CHECK_FALSE(t->budgetReached());
  CHECK(t->stoppedAtRemovals());
  CHECK(t->size() < MovementTree::defaultBudget / 2);
  CHECK(t->solutionMovesFound() == t->solutionMoves());
  // where each part first has something come off: every state that near is
  // analyzed, and none further
  std::map<int, int> out;
  for (int id = 0; id < t->idLimit(); id++)
    if (childOfKind(*t, id, MoveKind::Removal) >= 0) {
      const MoveNode & n = t->node(id);
      const auto [it, added] = out.emplace(n.part, n.depth);
      it->second = std::min(it->second, n.depth);
    }
  CHECK(out.size() > 1);
  int held = -1, wrong = 0;
  for (int id = 0; id < t->idLimit(); id++)
    if (t->isState(id)) {
      const MoveNode & n = t->node(id);
      const auto it = out.find(n.part);
      const bool past = it != out.end() && n.depth > it->second;
      if (n.analyzed == past)
        wrong++;
      if (past && held < 0)
        held = id;
    }
  CHECK(wrong == 0);
  REQUIRE(held >= 0);

  // from a state past the removal the run searches on, up to its own
  const int size = t->size();
  t->startAll(held);
  while (t->analyzeNext()) {}
  CHECK(t->node(held).analyzed);
  CHECK(t->size() > size);

  // again from the assembly: past them, to the limit
  const int more = t->size() + 3000;
  t->startAll(MovementTree::root, more);
  while (t->analyzeNext()) {}
  CHECK(t->budgetReached());
  CHECK_FALSE(t->stoppedAtRemovals());
  CHECK(t->size() >= more);
}

TEST_CASE("Analyze all opens the states analyzed before it passes them", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->analyze(MovementTree::root);
  const int first = t->node(MovementTree::root).children.front();
  t->analyze(first);
  t->setExpanded(first, false);
  t->setExpanded(MovementTree::root, false);
  t->startAll(MovementTree::root, 1);   // the budget stops it at the first state to search
  while (t->analyzeNext()) {}
  CHECK(t->node(MovementTree::root).expanded);
  CHECK(t->node(first).expanded);
}

TEST_CASE("a group that can come out is one removal, not also slid unit by unit that way", "[ui][movements]") {
  // every state along the stored disassembly analyzed, its removals among them
  auto t = treeOf(pelikan());
  for (int step = 0; step <= t->solutionMoves(); step++) {
    const int id = t->nodeForStep(step);
    if (t->valid(id) && t->isState(id))
      t->analyze(id);
  }
  using V = std::array<int, 3>;
  const auto unit = [](V v) {
    int g = 0;
    for (int x : v)
      g = std::gcd(g, std::abs(x));
    if (g > 0)
      for (int & x : v)
        x /= g;
    return v;
  };
  int removals = 0, moves = 0;
  for (int id = 0; id < t->idLimit(); id++) {
    if (!t->valid(id))
      continue;
    const MoveNode & n = t->node(id);
    for (int r : n.children) {
      const MoveNode & rn = t->node(r);
      if (rn.kind != MoveKind::Removal)
        continue;
      removals++;
      std::set<unsigned> out(rn.pieces.begin(), rn.pieces.end());
      const V v = rn.shift.front();
      const V back = { -v[0], -v[1], -v[2] };
      for (int c : n.children) {
        const MoveNode & cn = t->node(c);
        if (cn.kind != MoveKind::Move && cn.kind != MoveKind::Loop)
          continue;
        moves++;
        const std::set<unsigned> moved(cn.pieces.begin(), cn.pieces.end());
        std::set<unsigned> rest;
        for (unsigned p : t->partPieces(c))
          if (!out.count(p))
            rest.insert(p);
        const V u = unit(cn.shift.front());
        INFO("state " << id << ", move " << c);
        CHECK_FALSE((moved == out && u == v));
        CHECK_FALSE((moved == rest && u == back));
      }
    }
  }
  CHECK(removals > 0);
  CHECK(moves > 0);
}

TEST_CASE("the loops' arrows take at most maxLanes lanes, however many loops show", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->startAll(MovementTree::root, 3000);
  while (t->analyzeNext()) {}
  for (int id = 0; id < t->idLimit(); id++)
    t->setExpanded(id, true);
  const btui::MoveRows rows = t->rows();
  REQUIRE(t->loops() > MovementTree::maxLanes);
  CHECK(rows.lanes() == MovementTree::maxLanes);
  CHECK(rows.crowded());
  std::map<int, int> arrows;                 // loop -> its lane
  for (size_t i = 0; i < rows.size(); i++) {
    const std::vector<MoveLoopLine> loops = rows.loops(i);
    CHECK(loops.size() <= size_t(MovementTree::maxLanes));
    std::set<int> used;
    for (const MoveLoopLine & l : loops) {
      CHECK(l.lane < MovementTree::maxLanes);
      CHECK(used.insert(l.lane).second);     // two arrows in a row never share a lane
      const auto [it, added] = arrows.emplace(l.loop, l.lane);
      CHECK(it->second == l.lane);           // an arrow keeps its lane
    }
  }
  // an arrow runs unbroken from its loop's row to its state's
  std::map<int, int> rowOf;
  for (size_t i = 0; i < rows.size(); i++)
    rowOf[rows[i].id] = int(i);
  for (const auto & [loop, lane] : arrows) {
    const int a = rowOf[loop], b = rowOf[t->node(loop).loopTarget];
    for (int r = std::min(a, b); r <= std::max(a, b); r++) {
      const auto ls = rows.loops(size_t(r));
      CHECK(std::any_of(ls.begin(), ls.end(), [&](const MoveLoopLine & l) { return l.loop == loop; }));
    }
  }
}

TEST_CASE("Analyze all can be stopped", "[ui][movements]") {
  auto u = treeOf(pelikan());
  u->startAll(MovementTree::root, 40);
  u->analyzeNext();
  u->stopAll();
  CHECK_FALSE(u->allRunning());
  CHECK_FALSE(u->analyzeNext());
  CHECK_FALSE(u->budgetReached());
}

TEST_CASE("Analyze all searches a state in pieces, to the same moves as Analyze", "[ui][movements]") {
  auto whole = treeOf(pelikan());
  const int moves = whole->analyze(MovementTree::root);
  REQUIRE(moves > 1);

  // a move a call: the assembly's moves come when its search ends, not before
  auto t = treeOf(pelikan());
  t->startAll(MovementTree::root, 100000);
  int calls = 0;
  while (!t->node(MovementTree::root).analyzed) {
    CHECK(t->node(MovementTree::root).children.empty());
    REQUIRE(t->analyzeNext(1));
    calls++;
  }
  CHECK(calls > moves);                      // one call a move, and one to find there is none left
  CHECK(t->node(MovementTree::root).children.size() == size_t(moves));
  for (size_t i = 0; i < size_t(moves); i++) {
    const MoveNode & a = whole->node(whole->node(MovementTree::root).children[i]);
    const MoveNode & b = t->node(t->node(MovementTree::root).children[i]);
    CHECK(a.kind == b.kind);
    CHECK(a.pieces == b.pieces);
    CHECK(a.shift == b.shift);
  }

  // Analyze in the middle of a state's search finishes that one first
  const int first = t->node(MovementTree::root).children[0];
  t->analyzeNext(1);                         // the next state's search begins
  const int other = t->node(MovementTree::root).children.back();
  t->analyze(other);
  CHECK(t->node(other).analyzed);
  CHECK(t->node(first).analyzed);
  CHECK(t->allRunning());                    // and the run goes on below them

  // stopped in the middle of a state's search, the state stays not analyzed
  auto u = treeOf(pelikan());
  u->startAll(MovementTree::root, 100000);
  u->analyzeNext(1);
  u->stopAll();
  CHECK_FALSE(u->node(MovementTree::root).analyzed);
  CHECK(u->node(MovementTree::root).children.empty());
  CHECK(u->analyze(MovementTree::root) == moves);
}

TEST_CASE("prune keeps the path to the selection, its subtree and the columns; loops to pruned states become moves", "[ui][movements]") {
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  t->analyze(MovementTree::root);
  REQUIRE(t->node(MovementTree::root).children.size() > 1);
  const int keep = t->node(MovementTree::root).children[0];
  const int other = t->node(MovementTree::root).children[1];
  t->analyze(keep);
  t->setExpanded(keep, true);
  t->analyze(other);
  t->setExpanded(other, true);
  const int grandchild = childOfKind(*t, keep, MoveKind::Move);
  REQUIRE(grandchild >= 0);
  t->analyze(grandchild);

  std::map<int, int> before;
  for (const MoveRow & r : t->rows())
    before[r.id] = r.column;

  const int removed = t->prune(keep);
  CHECK(removed > 0);
  CHECK(t->node(MovementTree::root).children == std::vector<int>{ keep });
  CHECK_FALSE(t->valid(other));
  CHECK(t->valid(grandchild));               // the selection's own subtree stays
  for (const MoveRow & r : t->rows())
    CHECK(r.column == before[r.id]);         // nothing moves left or right

  // nothing points at a pruned state
  for (const MoveRow & r : t->rows()) {
    const MoveNode & n = t->node(r.id);
    if (n.kind == MoveKind::Loop)
      CHECK(t->valid(n.loopTarget));
  }
  // Analyze finds the pruned moves again
  CHECK(t->analyze(MovementTree::root) == removed);
}

TEST_CASE("the rows draw a directory tree, the solution's line marked, a loop's arrow into its state", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->analyze(MovementTree::root);
  const int one = t->nodeForStep(1);
  REQUIRE(one >= 0);
  t->analyze(one);
  t->reveal(one);
  t->setExpanded(one, true);
  const btui::MoveRows rows = t->rows();
  REQUIRE(rows.size() > 2);
  CHECK(rows[0].id == MovementTree::root);
  CHECK(rows[0].level == 1);
  // the first child is the path's, its line marked from the assembly down
  CHECK(rows[1].id == one);
  CHECK(rows[1].level == 2);
  const auto at = [&](size_t row, int column) {
    for (const MoveLine & l : rows.lines(row))
      if (l.column == column)
        return l;
    return MoveLine{ -1 };
  };
  CHECK(at(0, 0).bottom == 2);
  CHECK(at(1, 0).top == 2);
  CHECK(at(1, 0).elbowTo == rows[1].column);
  CHECK(at(1, 0).elbowOnPath);
  CHECK(rows[1].column == 1);                // the assembly had several moves: its children indent

  // the loop back to the assembly: an arm from its row, an arrow into the assembly's
  CHECK(rows.lanes() >= 1);
  int loopRow = -1;
  for (size_t i = 0; i < rows.size(); i++)
    if (t->node(rows[i].id).kind == MoveKind::Loop && t->node(rows[i].id).loopTarget == MovementTree::root)
      loopRow = int(i);
  REQUIRE(loopRow > 0);
  const int loop = rows[size_t(loopRow)].id;
  auto armOf = [&](size_t row) {
    for (const MoveLoopLine & l : rows.loops(row))
      if (l.loop == loop)
        return l;
    return MoveLoopLine{};
  };
  CHECK(armOf(size_t(loopRow)).arm == 1);
  CHECK(armOf(size_t(loopRow)).up);
  CHECK_FALSE(armOf(size_t(loopRow)).down);
  CHECK(armOf(0).arm == 2);
  CHECK(armOf(0).down);
  for (int i = 1; i < loopRow; i++) {
    CHECK(armOf(size_t(i)).up);
    CHECK(armOf(size_t(i)).down);
    CHECK(armOf(size_t(i)).arm == 0);
  }

  // collapsed, a node's children are not rows
  t->setExpanded(one, false);
  CHECK(t->rows().size() < rows.size());
}

TEST_CASE("a row's lines are the trunks drawn from each open node to its last child", "[ui][movements]") {
  auto t = treeOf(pelikan());
  t->startAll(MovementTree::root, 3000);
  while (t->analyzeNext()) {}
  t->reveal(t->nodeForStep(t->solutionMoves()));      // past what was explored, a deep path and its split
  t->setExpanded(t->nodeForStep(2), false);
  const btui::MoveRows rows = t->rows();
  // node by node, each into every row it touches
  std::vector<std::map<int, MoveLine>> drawn(rows.size());
  const auto line = [&](int row, int column) -> MoveLine & {
    MoveLine & l = drawn[size_t(row)][column];
    l.column = column;
    return l;
  };
  for (size_t i = 0; i < rows.size(); i++) {
    const MoveNode & p = t->node(rows[i].id);
    CHECK(rows.rowOf(rows[i].id) == int(i));
    CHECK(rows[i].hasChildren == !p.children.empty());
    if (!p.expanded || p.children.empty())
      continue;
    const int column = rows[i].column;
    line(int(i), column).bottom = p.onPath && t->node(p.children.front()).onPath ? 2 : 1;
    for (int c : p.children) {
      const int row = rows.rowOf(c);
      REQUIRE(row > int(i));
      const bool path = p.onPath && t->node(c).onPath;
      MoveLine & l = line(row, column);
      l.top = path && c == p.children.front() ? 2 : 1;
      l.elbowTo = rows[size_t(row)].column;
      l.elbowOnPath = path;
    }
    const int last = rows.rowOf(p.children.back());
    for (int r = int(i) + 1; r < last; r++) {
      MoveLine & l = line(r, column);
      l.top = std::max(l.top, 1);
      l.bottom = 1;
    }
  }
  int deepest = 0;
  for (size_t i = 0; i < rows.size(); i++) {
    std::vector<MoveLine> want;
    for (const auto & [column, l] : drawn[i])
      want.push_back(l);
    INFO("row " << i);
    REQUIRE(rows.lines(i) == want);
    deepest = std::max(deepest, rows[i].column);
  }
  CHECK(rows.maxColumn() == deepest);
  int loops = 0;
  for (int id = 0; id < t->idLimit(); id++)
    loops += t->valid(id) && t->node(id).kind == MoveKind::Loop ? 1 : 0;
  CHECK(t->loops() == loops);
  // counted through a prune, which makes some of them moves again
  t->pruneToDeepest();
  loops = 0;
  for (int id = 0; id < t->idLimit(); id++)
    loops += t->valid(id) && t->node(id).kind == MoveKind::Loop ? 1 : 0;
  CHECK(t->loops() == loops);
}

TEST_CASE("the column in the middle of the view follows the rows there", "[ui][movements]") {
  const auto rowsAt = [](const std::vector<int> & columns) {
    std::vector<MoveRow> rows;
    for (int c : columns) {
      rows.emplace_back();
      rows.back().column = c;
    }
    return rows;
  };
  CHECK(btui::viewColumn({}, 0, 10) == 0);
  // a path, a column deeper a row: the middle row's, towards the ends the end rows'
  std::vector<int> path(100);
  std::iota(path.begin(), path.end(), 0);
  const std::vector<MoveRow> deep = rowsAt(path);
  CHECK(btui::viewColumn(deep, 0, 0) == 0);
  CHECK(btui::viewColumn(deep, 0, 10) < 2);
  CHECK(btui::viewColumn(deep, 90, 10) > 97);
  CHECK(std::abs(btui::viewColumn(deep, 40, 10) - 44.5) < 1e-9);
  CHECK(btui::viewColumn(deep, 90, 10) == btui::viewColumn(deep, 500, 10));
  CHECK(btui::viewColumn(deep, -3, 10) == btui::viewColumn(deep, 0, 10));
  CHECK(std::abs(btui::viewColumn(deep, 0, 1000) - 49.5) < 1e-9);
  // scrolled by a little it moves by a little, down or up
  double before = btui::viewColumn(deep, 0, 13.5);
  for (double top = 0.05; top < 86.5; top += 0.05) {
    const double now = btui::viewColumn(deep, top, 13.5);
    REQUIRE(now >= before - 1e-9);
    REQUIRE(now - before < 0.2);
    before = now;
  }
  // where a deep branch ends beside shallow ones: with most of the rows, never between
  std::vector<int> broken = path;
  broken.insert(broken.end(), 100, 1);
  const std::vector<MoveRow> jump = rowsAt(broken);
  for (double top = 88; top <= 102; top += 0.25) {
    const double c = btui::viewColumn(jump, top, 12);
    INFO("top " << top << ": " << c);
    CHECK((c >= 85 || c == 1));
  }
  CHECK(btui::viewColumn(jump, 88, 12) > 85);
  CHECK(btui::viewColumn(jump, 100, 12) == 1);
}

TEST_CASE("positions: the assembly at the root, a move shifts its pieces, a part shows only its own", "[ui][movements]") {
  const problem_c & prob = pelikan();
  auto t = treeOf(prob);
  const assembly_c * a = prob.getSavedSolution(0)->getAssembly();
  MovePositions root;
  t->positions(MovementTree::root, root);
  REQUIRE(root.at.size() == a->placementCount());
  for (unsigned i = 0; i < a->placementCount(); i++)
    if (a->isPlaced(i)) {
      CHECK(root.getX(i) == float(a->getX(i)));
      CHECK(root.getY(i) == float(a->getY(i)));
      CHECK(root.getZ(i) == float(a->getZ(i)));
      CHECK(root.getA(i) == 1);
    }

  const int one = t->nodeForStep(1);
  MovePositions moved;
  t->positions(one, moved);
  const MoveNode & n = t->node(one);
  for (unsigned i = 0; i < a->placementCount(); i++) {
    const auto it = std::find(n.pieces.begin(), n.pieces.end(), i);
    const float dx = it == n.pieces.end() ? 0.0f : float(n.shift[size_t(it - n.pieces.begin())][0]);
    CHECK(moved.getX(i) == root.getX(i) + dx);
  }

  // past a removal, the pieces outside the part explored are not shown
  for (int g = 1; g <= t->solutionMoves(); g++) {
    const int id = t->nodeForStep(g);
    if (t->node(id).kind != MoveKind::Removal || g == t->solutionMoves())
      continue;
    const int next = t->nodeForStep(g + 1);
    MovePositions p;
    t->positions(next, p);
    const auto & part = t->partPieces(next);
    for (unsigned i = 0; i < a->placementCount(); i++)
      CHECK((p.getA(i) > 0) == (std::find(part.begin(), part.end(), i) != part.end()));
    break;
  }

  // between two states: halfway, a piece shown at one end only is shown from its nearer one
  MovePositions mid;
  MovePositions::blend(root, moved, 0.5f, mid);
  for (unsigned i = 0; i < a->placementCount(); i++)
    CHECK(mid.getX(i) == (root.getX(i) + moved.getX(i)) / 2);
  MovePositions::blend(root, moved, 2.0f, mid);
  CHECK(mid.at == moved.at);
}

// --- turns (rotations plan R7) ----------------------------------------------------------------

TEST_CASE("a stored disassembly that turns pieces is followed through its turns, each a turn of the tree", "[ui][movements][rotations]") {
  const problem_c & prob = turning();
  const separation_c * d = prob.getSavedSolution(0)->getDisassembly();
  REQUIRE(d->sumRotations() > 0);
  auto t = turningTree();
  CHECK(t->turns());
  REQUIRE(t->solutionMoves() == int(d->sumMoves()));

  // the player turns the same pieces about the same axis in the same step
  disasmToMoves_c player(d, 20, prob.getNumberOfPieces());
  unsigned turns = 0;
  for (int g = 0; g <= t->solutionMoves(); g++) {
    INFO("step " << g);
    const int id = t->nodeForStep(g);
    REQUIRE(id >= 0);
    CHECK(t->node(id).step == g);
    CHECK(t->node(id).onPath);
    const MoveNode & n = t->node(id);
    if (!n.turn)
      continue;
    turns++;
    CHECK(n.kind == MoveKind::Move);
    REQUIRE_FALSE(n.pieces.empty());
    CHECK(n.trans.size() == n.pieces.size());
    CHECK(n.turn->pieces == n.pieces);
    // the path as the file saved it, the motion the player shows: a
    // polyline, or none for the pure turn
    CHECK((n.turn->path.kind == rotationGeometry::PATH_PLANNED || n.turn->path.kind == rotationGeometry::PATH_PURE));
    player.setStep(float(g) - 0.5f);
    std::vector<unsigned> turningNow;
    for (unsigned p = 0; p < prob.getNumberOfPieces(); p++) {
      piecePositions_c::turn_t tt;
      if (player.getTurn(p, &tt)) {
        turningNow.push_back(p);
        CHECK(tt.axis == n.turn->axis);
      }
    }
    CHECK(turningNow == n.pieces);
  }
  CHECK(turns == d->sumRotations());
  CHECK(t->solutionMovesFound() == t->solutionMoves());
}

TEST_CASE("the tree's states with turns have the pieces where and as the player has them", "[ui][movements][rotations]") {
  const problem_c & prob = turning();
  const separation_c * d = prob.getSavedSolution(0)->getDisassembly();
  auto t = turningTree();
  disasmToMoves_c player(d, 20, prob.getNumberOfPieces());
  // up to the first removal, both draw the states in one frame, up to a shift
  int compared = 0;
  for (int g = 0; g <= t->solutionMoves(); g++) {
    const int id = t->nodeForStep(g);
    REQUIRE(id >= 0);
    if (t->node(id).kind == MoveKind::Removal)
      break;
    INFO("step " << g);
    player.setStep(float(g), false);
    MovePositions at;
    t->positions(id, at);
    for (unsigned p = 0; p < prob.getNumberOfPieces(); p++) {
      CHECK(at.at[p].x - at.at[0].x == player.getX(p) - player.getX(0));
      CHECK(at.at[p].y - at.at[0].y == player.getY(p) - player.getY(0));
      CHECK(at.at[p].z - at.at[0].z == player.getZ(p) - player.getZ(0));
      CHECK(at.at[p].trans == player.getTrans(p));
    }
    compared++;
  }
  CHECK(compared > firstTurnStep(*t));
}

TEST_CASE("a turn in the tree moves its pieces along its path, from where they are to where it leaves them", "[ui][movements][rotations]") {
  const problem_c & prob = turning();
  auto t = turningTree();
  const SolutionScene scene = SolutionScene::build(prob, prob.getSavedSolution(0)->getAssembly(), MeshOptions{});
  REQUIRE_FALSE(scene.empty());

  int turns = 0;
  for (int g = 1; g <= t->solutionMoves(); g++) {
    const int id = t->nodeForStep(g);
    REQUIRE(id >= 0);
    const MoveNode & n = t->node(id);
    if (!n.turn)
      continue;
    turns++;
    INFO("step " << g);

    // at its start, the parent's state (no removal before it moves the frame)
    MovePositions start, parent, end, now;
    t->moveAt(id, 0, start);
    if (t->node(n.parent).kind != MoveKind::Removal) {
      t->positions(n.parent, parent);
      CHECK(start.at == parent.at);
    }
    t->positions(id, end);
    t->moveAt(id, 1, now);
    CHECK(now.at == end.at);
    CHECK(now.turning.empty());

    // on the way, exactly its pieces turn
    t->moveAt(id, 0.5f, now);
    for (unsigned p = 0; p < prob.getNumberOfPieces(); p++) {
      piecePositions_c::turn_t tt;
      CHECK(now.getTurn(p, &tt) == (std::find(n.pieces.begin(), n.pieces.end(), p) != n.pieces.end()));
    }

    for (unsigned q : n.pieces) {
      INFO("piece " << q);
      const Drawn from = drawnAt(scene, start, q);
      const Drawn to = drawnAt(scene, end, q);
      REQUIRE(from.count > 0);
      REQUIRE(to.count > 0);
      t->moveAt(id, 1e-4f, now);
      const Drawn justAfter = drawnAt(scene, now, q);
      CHECK(near(justAfter.lo, from.lo, 1e-2f));
      CHECK(near(justAfter.hi, from.hi, 1e-2f));
      t->moveAt(id, 1 - 1e-4f, now);
      const Drawn justBefore = drawnAt(scene, now, q);
      CHECK(near(justBefore.lo, to.lo, 1e-2f));
      CHECK(near(justBefore.hi, to.hi, 1e-2f));
      CHECK(near(justBefore.mean, to.mean, 1e-2f));
      // no jump on the way
      Drawn prev = from;
      for (int k = 1; k <= 20; k++) {
        t->moveAt(id, k / 20.0f, now);
        const Drawn here = drawnAt(scene, now, q);
        CHECK(length(here.mean - prev.mean) < 1.0f);
        prev = here;
      }
    }
  }
  CHECK(turns == int(prob.getSavedSolution(0)->getDisassembly()->sumRotations()));

  // a slide goes in a straight line
  const int slide = t->nodeForStep(1);
  REQUIRE_FALSE(t->node(slide).turn);
  MovePositions a, b, mid, half;
  t->positions(MovementTree::root, a);
  t->positions(slide, b);
  t->moveAt(slide, 0.5f, mid);
  MovePositions::blend(a, b, 0.5f, half);
  CHECK(mid.at == half.at);
}

TEST_CASE("Analyze finds the turns from a state; the stored one is among them once", "[ui][movements][rotations]") {
  auto t = turningTree();
  const int g = firstTurnStep(*t);
  REQUIRE(g > 0);
  const int before = t->nodeForStep(g - 1);
  const int stored = t->nodeForStep(g);
  REQUIRE(t->node(before).children.size() == 1);

  t->analyze(before);
  const std::vector<int> & kids = t->node(before).children;
  CHECK(std::count(kids.begin(), kids.end(), stored) == 1);
  CHECK(kids.front() == stored);   // on the path, first
  int turns = 0;
  const std::vector<unsigned> & part = t->partPieces(before);
  for (int c : kids) {
    const MoveNode & n = t->node(c);
    if (!n.turn)
      continue;
    turns++;
    CHECK_FALSE(n.pieces.empty());
    CHECK(n.trans.size() == n.pieces.size());
    CHECK(n.turn->axis < 3);
    // the part's first piece stays put: the rest turns the other way
    CHECK(std::find(n.pieces.begin(), n.pieces.end(), part.front()) == n.pieces.end());
  }
  CHECK(turns >= 1);
}

TEST_CASE("without a rotation context the tree only slides, and a stored path stops at its first turn", "[ui][movements][rotations]") {
  auto t = turningTree(false);
  CHECK_FALSE(t->turns());
  auto with = turningTree();
  const int g = firstTurnStep(*with);
  REQUIRE(g > 0);
  CHECK(t->nodeForStep(g - 1) >= 0);
  CHECK(t->nodeForStep(g) == -1);
  t->analyze(MovementTree::root);
  for (int c : t->node(MovementTree::root).children) {
    CHECK_FALSE(t->node(c).turn);
    CHECK(t->node(c).trans.empty());
  }
  // and nothing it shows has an orientation of its own
  MovePositions at;
  t->positions(MovementTree::root, at);
  for (const MovePositions::At & a : at.at)
    CHECK(a.trans == -1);
}

TEST_CASE("Analyze all ends on a puzzle whose pieces turn", "[ui][movements][rotations]") {
  auto t = turningTree();
  t->startAll(MovementTree::root, 3000);
  int calls = 0;
  while (t->analyzeNext(256) && calls < 1000000)
    calls++;
  CHECK_FALSE(t->allRunning());
  CHECK(t->size() > 1);
  // a turn is among what it found
  bool turned = false;
  for (int id = 0; id < t->idLimit() && !turned; id++)
    turned = t->valid(id) && t->node(id).turn.has_value();
  CHECK(turned);
}

TEST_CASE("a state's search runs on another thread while the player's path grows, to the moves Analyze finds",
          "[ui][movements][rotations]") {
  // balanced, as a solve searches: the planner decides what the fixed paths cannot
  auto ref = turningTree(true, ROTATION_BALANCED);
  const int g = firstTurnStep(*ref);
  REQUIRE(g > 0);
  const int refBefore = ref->nodeForStep(g - 1);
  ref->analyze(refBefore);
  const std::vector<std::string> want = childrenOf(*ref, refBefore);
  REQUIRE(want.size() > 1);

  auto t = turningTree(true, ROTATION_BALANCED);
  const int before = t->nodeForStep(g - 1);
  REQUIRE(t->beginAnalyze(before));
  CHECK(t->searching());
  std::thread worker([&] { while (!t->searchStep(4)) {} });
  // meanwhile the player walks the stored disassembly to its end, the rows drawn
  MovePositions at;
  for (int s = g; s <= t->solutionMoves(); s++) {
    const int id = t->nodeForStep(s);
    REQUIRE(id >= 0);
    t->reveal(id);
    t->positions(id, at);
    CHECK_FALSE(t->rows().empty());
  }
  worker.join();
  t->endSearch();
  CHECK_FALSE(t->searching());
  CHECK(t->node(before).analyzed);
  // the stored move, added by the path meanwhile, is among them once
  CHECK(childrenOf(*t, before) == want);
}

TEST_CASE("a search cut short by stopping its context is dropped; resumed, the context decides as before",
          "[ui][movements][rotations]") {
  auto ref = turningTree(true, ROTATION_BALANCED);
  const int g = firstTurnStep(*ref);
  REQUIRE(g > 0);
  const int refBefore = ref->nodeForStep(g - 1);
  ref->analyze(refBefore);

  solverSettings_t settings = bttest::settings();
  settings.rotation.mode = ROTATION_BALANCED;
  std::shared_ptr<rotationContext_c> context = rotationContextFor(turning(), settings.rotation);
  REQUIRE(context);
  auto t = turningTree(true, ROTATION_BALANCED, context);
  const int before = t->nodeForStep(g - 1);
  context->stop();
  REQUIRE(t->beginAnalyze(before));
  while (!t->searchStep()) {}
  t->dropSearch();
  CHECK_FALSE(t->searching());
  CHECK_FALSE(t->node(before).analyzed);
  CHECK(t->node(before).children.empty());
  CHECK((context->getSkipped() & rotationContext_c::SKIP_PLANNER) == 0);

  context->resume();
  CHECK_FALSE(context->stopping());
  t->analyze(before);
  CHECK(childrenOf(*t, before) == childrenOf(*ref, refBefore));
}

TEST_CASE("a group that can come out is one removal, not also a turn at every pivot", "[ui][movements][rotations]") {
  auto t = turningTree();
  t->startAll(MovementTree::root, 3000);
  while (t->analyzeNext(256)) {}
  int removals = 0;
  for (int id = 0; id < t->idLimit(); id++) {
    if (!t->valid(id) || !t->node(id).analyzed)
      continue;
    const std::vector<unsigned> & part = t->partPieces(id);
    std::vector<std::vector<unsigned>> out;
    for (int c : t->node(id).children)
      if (t->node(c).kind == MoveKind::Removal)
        out.push_back(t->node(c).pieces);
    removals += int(out.size());
    for (int c : t->node(id).children) {
      const MoveNode & n = t->node(c);
      if (!n.turn)
        continue;
      std::vector<unsigned> rest;
      for (unsigned p : part)
        if (std::find(n.pieces.begin(), n.pieces.end(), p) == n.pieces.end())
          rest.push_back(p);
      for (const auto & o : out) {
        CHECK(o != n.pieces);
        CHECK(o != rest);
      }
    }
  }
  CHECK(removals > 0);
}
