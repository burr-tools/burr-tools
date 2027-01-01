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
#include "disassembler_0.h"

#include "bt_assert.h"

#include "disassemblernode.h"
#include "disassemblerhashes.h"
#include "disassembly.h"

#include <algorithm>
#include <limits>
#include <map>
#include <queue>
#include <vector>

/* this is a breadth first search function that analyses the movement of
 * an assembled problem. When the problem falls apart into 2 pieces the function
 * calls itself recursively. It returns null if the problem can not be taken apart
 * completely and otherwise the disassembly tree
 *
 * the parameters are:
 *  - pieces: defines which pieces of the assembly voxel space are actually really present
 *            in the current subproblem
 *  - start: the start position of each piece
 *
 * A lot of stuff happens automatically, e.g the disassemblerNode_c class is reference counted
 * and the nodeHashs will automatically decrease that count and free the nodes
 */
separation_c * disassembler_0_c::disassemble_rec(const std::vector<unsigned int> &pieces, disassemblerNode_c * start) {

  ties_t * const ties = keepTies;
  keepTies = nullptr;

  // openlist is a list of nodes that need to be analysed. They are found
  // as neighbours of nodes that were analysed and not yet known
  std::queue<disassemblerNode_c *> openlist[2];
  // closed nodes are nodes that were analysed. We don't want to keep all
  // those nodes around because we only need to keep them, when they could
  // be on a shortest path. That means we only keep the nodes, when they
  // lead to a node from the open list
  //
  // But we need to keep the nodes long enough to be sure we don't walk back
  // in our movement tree. So we organise the closed nodes in 3 fronts. All nodes
  // on each front have the same distance from the root node. old is one step less
  // than current which again is one step less than new front away from root
  //
  // when we start analysing a new front all nodes in the open list are also in the
  // current front. The new front is empty. now we take one node after the other from
  // the open list, analyse them. When the new found nodes are in oldfront, then they
  // are a step back towards root and can be dropped. When they are in the current
  // front, then they are a step sideways to another node with the same distance and
  // can be dropped, when the new node is in new front, it is a step away from the
  // root, but we already do know a way to that node and we can drop this node.
  // Only when the new node is unknown it is something interesting. We insert the
  // new node into the new front.
  //
  // That way we slowly empty the openList and build up a new open list with nodes
  // that we didn't know about before
  //
  // Once the current open list is empty, we have completely analysed the current front
  // that means we don't need the old front any more because we can no longer reach those
  // nodes directly by analysing a node from the open list because those nodes are now at
  // least 2 steps away, so we release them. The reference counting will make sure no longer
  // needed nodes will get freed.
  // The current front will become the old front, the new front the current front and we
  // open up a new empty new front. The new built up open list will be used to get
  // the new nodes to analyse and an other open list will be started.
  nodeHash closed[3];

  // setup the fronts and the open List indices
  int curListFront = 0;
  int newListFront = 1;
  int oldFront = 0;
  int curFront = 1;
  int newFront = 2;

  // insert the start node
  closed[curFront].insert(start);
  openlist[curListFront].push(start);

  /* while there are nodes left we should look at */
  while (!openlist[curListFront].empty()) {

    /* told to stop: every node is in a front, which frees it */
    if (stopRequested())
      return 0;

    /* remove the node from the open list and start examining */
    disassemblerNode_c * node = openlist[curListFront].front();
    openlist[curListFront].pop();

    // Initialise a movement analysis for the current node
    init_find(node, pieces);

    disassemblerNode_c * st;

    while ((st = find())) {

      /* check the different fronts and also try to insert into the new
       * front, if it is known in either front, ...
       */
      if (closed[oldFront].contains(st) || closed[curFront].contains(st) || closed[newFront].insert(st)) {

        /* the new node is already here. We have found a new longer or equal long way to that
         * node, so we can safely delete the new node and continue to the next
         *
         * we use the reference count mechanism of the node class, so if the node
         * isn't use anywhere else, we can delete it here
         */
        if (st->decRefCount())
          delete st;

        continue;
      }

      // when we get here the new found node was not known before

      if (!st->is_separation()) {

        /* the new node is no solution so insert the node into
         * the open list for later examination and go on to the next node
         */
        openlist[newListFront].push(st);

        // we need to dec-ref-count because we will overwrite st in the next step
        // and st hold one count of the node, once we get to use boost smart
        // pointers this here will become simpler
        if (st->decRefCount())
          delete st;

        continue;
      }

      /* when we get here the new found node is a solution */

      /* keep what disassembleAll needs to look at the other separations
       * of the same length */
      if (ties) {
        st->incRefCount();
        ties->separations.emplace_back(st);
        collectSeparations(ties->separations);
        for (auto & open = openlist[curListFront]; !open.empty(); open.pop()) {
          open.front()->incRefCount();
          ties->front.emplace_back(open.front());
        }
        if (ties->only) {
          if (st->decRefCount())
            delete st;
          return 0;
        }
      }

      /* the search of this level is over: free its fronts before the
       * subproblems search, otherwise every recursion level keeps its whole
       * search alive while the deeper ones run. The path to st survives,
       * st holds a reference to its comefrom chain. The open lists only
       * point into the fronts, empty them too, so nothing dangles */
      for (auto & c : closed) c.clear();
      for (auto & o : openlist) o = {};

      /* check the possible sub problems, this function call disassemble_rec recursively */
      separation_c * res = checkSubproblems(st, pieces);

      if (st->decRefCount())
        delete st;

      return res;

      /* nodes inside the closed hashtables are freed automagically */
    }

    // if the current front is completely checked, open up the new front
    if (openlist[curListFront].empty()) {

      // toggle the 2 lists of the fronts
      curListFront = 1 - curListFront;
      newListFront = 1 - newListFront;

      // free the oldFront nodes
      closed[oldFront].clear();

      // circle the fronts
      oldFront = curFront;
      curFront = newFront;
      newFront = (newFront + 1) % 3;
    }
  }

  // we have not found a node that separated the problem, so return 0
  return 0;

  // the nodes inside the hashtables are freed automatically
}


void disassembler_0_c::release_t::operator()(disassemblerNode_c * n) const {
  if (n->decRefCount())
    delete n;
}

static std::vector<unsigned int> levelOf(const separation_c & s) {
  std::vector<unsigned int> l(s.getNumSequences());
  for (unsigned int i = 0; i < l.size(); i++)
    l[i] = s.getSequenceLength(i);
  return l;
}

/* the node the path to n starts at */
static const disassemblerNode_c * rootOf(const disassemblerNode_c & n) {
  const disassemblerNode_c * root = &n;
  while (root->getComefrom())
    root = root->getComefrom();
  return root;
}

/* A step has at least one move, so two states: nothing is shorter. */
static bool canImprove(const std::vector<unsigned int> & level, size_t from) {
  for (size_t i = from; i < level.size(); i++)
    if (level[i] > 2)
      return true;
  return false;
}

/* find() returns the separations of a node before all other moves */
void disassembler_0_c::collectSeparations(std::vector<nodeRef> & into) {
  while (disassemblerNode_c * n = find()) {
    nodeRef st(n);
    if (!st->is_separation())
      break;
    into.push_back(std::move(st));
  }
}

separation_c * disassembler_0_c::disassembleAll(const std::vector<unsigned int> & pieces, disassemblerNode_c * start) {

  if (!compareTies)
    return disassemble_rec(pieces, start);

  ties_t ties;
  ties.only = allOrNone;
  keepTies = &ties;
  std::unique_ptr<separation_c> first(disassemble_rec(pieces, start));
  keepTies = nullptr;

  if (ties.separations.empty() || (!first && !allOrNone))
    return nullptr;

  level_t level;
  if (first) {
    level = levelOf(*first);
    if (!canImprove(level, 1))
      return first.release();
  }

  std::vector<nodeRef> separations = std::move(ties.separations);
  for (nodeRef & node : ties.front) {
    if (stopRequested())
      break;
    init_find(node.get(), pieces);
    collectSeparations(separations);
    node.reset();
  }
  ties.front.clear();

  known.clear();
  improved_t better = bestOf(pieces, separations, first ? bound_t{ &level, 0, false } : bound_t{});
  known.clear();

  return better.tree ? better.tree.release() : first.release();
}

disassembler_0_c::part_t disassembler_0_c::partOf(const std::vector<unsigned int> & pieces,
                                                  const std::vector<nodeRef> & separations,
                                                  const std::vector<size_t> & of, bool removed) {
  part_t r;
  std::map<std::vector<int>, size_t> seen;
  for (size_t i : of) {
    nodeRef n(subProblem(separations[i].get(), pieces, removed, r.pieces));
    std::vector<int> place;
    place.reserve(4 * r.pieces.size());
    for (unsigned int p = 0; p < r.pieces.size(); p++)
      place.insert(place.end(), { n->getX(p), n->getY(p), n->getZ(p), (int)n->getTrans(p) });
    auto [it, isNew] = seen.emplace(std::move(place), r.starts.size());
    if (isNew) {
      r.starts.push_back(std::move(n));
      r.from.emplace_back();
    }
    r.from[it->second].push_back(i);
  }
  return r;
}

disassembler_0_c::known_t & disassembler_0_c::lookup(const part_t & part) {

  /* The same arrangement somewhere else is the same problem, except that the
   * pivots of rotation moves are places in space. */
  const bool anywhere = !rotationMoves();

  std::map<std::vector<int>, size_t> places;
  for (size_t s = 0; s < part.starts.size(); s++) {
    const disassemblerNode_c & n = *part.starts[s];
    const int x = anywhere ? n.getX(0) : 0, y = anywhere ? n.getY(0) : 0, z = anywhere ? n.getZ(0) : 0;
    std::vector<int> place;
    place.reserve(4 * part.pieces.size());
    for (unsigned int p = 0; p < part.pieces.size(); p++)
      place.insert(place.end(), { n.getX(p) - x, n.getY(p) - y, n.getZ(p) - z, (int)n.getTrans(p) });
    places.emplace(std::move(place), s);
  }

  std::vector<int> key(part.pieces.begin(), part.pieces.end());
  key.push_back(-1);   // no piece has this number, so the two lists stay apart
  for (const auto & place : places)
    key.insert(key.end(), place.first.begin(), place.first.end());

  std::unique_ptr<known_t> & k = known[std::move(key)];
  if (!k) {
    k = std::make_unique<known_t>();
    k->pieces = part.pieces;
    for (const auto & place : places) {
      disassemblerNode_c * n = part.starts[place.second].get();
      n->incRefCount();
      k->starts.emplace_back(n);
    }
  }
  return *k;
}

std::pair<std::unique_ptr<separation_c>, size_t> disassembler_0_c::placed(const known_t & k, const part_t & part) {

  const disassemblerNode_c & from = *k.starts[k.bestStart];
  const bool anywhere = !rotationMoves();
  size_t s = 0;
  for (; s < part.starts.size(); s++) {
    const disassemblerNode_c & n = *part.starts[s];
    if (n == from && (anywhere || (n.getX(0) == from.getX(0) && n.getY(0) == from.getY(0) && n.getZ(0) == from.getZ(0))))
      break;
  }
  bt_assert(s < part.starts.size());

  const disassemblerNode_c & to = *part.starts[s];
  const int dx = to.getX(0) - from.getX(0), dy = to.getY(0) - from.getY(0), dz = to.getZ(0) - from.getZ(0);
  auto tree = std::make_unique<separation_c>(k.best.get());
  if (dx || dy || dz)
    for (unsigned int p : k.pieces)
      tree->shiftPiece(p, dx, dy, dz);
  return { std::move(tree), s };
}

bool disassembler_0_c::findSeparations(known_t & k, unsigned int longest) {

  if (k.length)
    return k.length <= longest;
  if (k.impossible || longest < k.atLeast)
    return false;

  /* the breadth first search of disassemble_rec, from all starts at once and
   * no deeper than asked for; see there for the three fronts */
  nodeHash closed[3];
  int oldFront = 0, curFront = 1, newFront = 2;
  std::vector<disassemblerNode_c *> open, next;

  for (const nodeRef & s : k.starts)
    if (!closed[curFront].insert(s.get()))
      open.push_back(s.get());

  /* a separation found in this round makes a step of so many states */
  unsigned int length = 2;

  for (; !open.empty(); length++) {

    if (length > longest) {
      k.atLeast = length;
      return false;
    }

    for (disassemblerNode_c * node : open) {
      if (stopRequested()) {
        k.separations.clear();
        return false;
      }

      init_find(node, k.pieces);

      if (!k.separations.empty()) {
        collectSeparations(k.separations);
        continue;
      }

      while (disassemblerNode_c * n = find()) {
        nodeRef st(n);
        if (st->is_separation()) {
          k.separations.push_back(std::move(st));
          collectSeparations(k.separations);
          break;
        }
        if (closed[oldFront].contains(n) || closed[curFront].contains(n) || closed[newFront].insert(n))
          continue;
        next.push_back(n);
      }
    }

    if (!k.separations.empty()) {
      k.length = length;
      return true;
    }

    closed[oldFront].clear();
    oldFront = curFront;
    curFront = newFront;
    newFront = (newFront + 1) % 3;
    open.swap(next);
    next.clear();
  }

  k.impossible = true;
  return false;
}

bool disassembler_0_c::improve(known_t & k, const bound_t & bound) {

  level_t limit;
  if (bound.level) {
    if (bound.from >= bound.level->size() || (!bound.orEqual && !canImprove(*bound.level, bound.from)))
      return false;
    limit.assign(bound.level->begin() + bound.from, bound.level->end());
  }

  if (k.best)
    return limit.empty() || k.level < limit || (bound.orEqual && k.level == limit);

  if (k.impossible)
    return false;
  if (!limit.empty() && !k.notBelow.empty() &&
      (limit < k.notBelow || (limit == k.notBelow && (k.notEqual || !bound.orEqual))))
    return false;

  if (!findSeparations(k, limit.empty() ? std::numeric_limits<unsigned int>::max() : limit[0]))
    return false;

  improved_t best = bestOf(k.pieces, k.separations, bound);

  if (stopRequested())
    return false;

  if (!best.tree) {
    if (limit.empty())
      k.impossible = true;
    else {
      k.notBelow = std::move(limit);
      k.notEqual = bound.orEqual;
    }
    return false;
  }

  /* which start the path to the chosen separation comes from */
  const disassemblerNode_c * root = rootOf(*k.separations[best.separation]);
  const auto start = std::find_if(k.starts.begin(), k.starts.end(),
                                  [root](const nodeRef & s) { return s.get() == root; });
  bt_assert(start != k.starts.end());
  k.bestStart = start - k.starts.begin();
  k.level = levelOf(*best.tree);
  k.best = std::move(best.tree);
  k.separations.clear();
  return true;
}

disassembler_0_c::improved_t disassembler_0_c::bestOf(const std::vector<unsigned int> & pieces,
                                                      const std::vector<nodeRef> & separations, const bound_t & bound) {
  improved_t best;

  if (separations.empty())
    return best;

  unsigned int length = 1;
  for (const disassemblerNode_c * n = separations[0].get(); n->getComefrom(); n = n->getComefrom())
    length++;

  /* The level to beat, for this step and all after it. Empty: none yet. */
  level_t limit;
  bool orEqual = false;
  if (bound.level) {
    bt_assert(bound.from < bound.level->size() && length <= (*bound.level)[bound.from]);
    if (length == (*bound.level)[bound.from]) {
      limit.assign(bound.level->begin() + bound.from, bound.level->end());
      orEqual = bound.orEqual;
    }
  }

  auto after = [&](size_t from, bool equal) {
    return limit.empty() ? bound_t{} : bound_t{ &limit, from, equal };
  };
  auto hopeless = [&]() {
    return !limit.empty() && !orEqual && !canImprove(limit, 1);
  };
  /* true, and the new limit, if this level is better than all so far */
  auto better = [&](const level_t & stays, const level_t & leaves) {
    level_t level{ length };
    level.insert(level.end(), stays.begin(), stays.end());
    level.insert(level.end(), leaves.begin(), leaves.end());
    if (!limit.empty() && !(level < limit) && !(orEqual && level == limit))
      return false;
    limit = std::move(level);
    orEqual = false;
    return true;
  };

  /* Separations that take out the same pieces differ only in where the
   * pieces are, and all are equally far: their parts are searched from all
   * these positions at once. */
  std::map<std::vector<bool>, std::vector<size_t>> byPieces;
  for (size_t i = 0; i < separations.size(); i++) {
    std::vector<bool> removed(pieces.size());
    for (unsigned int p = 0; p < pieces.size(); p++)
      removed[p] = separations[i]->is_piece_removed(p);
    byPieces[std::move(removed)].push_back(i);
  }

  if (hopeless())
    return best;

  /* some part turned out to never come apart */
  bool impossible = false;

  struct candidate_t {
    bool staysSolved, leavesSolved;
    part_t part;      ///< the part that stays, or if that is solved the one that leaves
    known_t * k;
  };

  /* look for a better level than limit in one of them */
  auto tryCandidate = [&](candidate_t & c) {

    if (c.staysSolved || c.leavesSolved) {
      if (improve(*c.k, after(1, orEqual)) && better(c.k->level, {})) {
        auto [tree, start] = placed(*c.k, c.part);
        best.separation = c.part.from[start][0];
        const disassemblerNode_c * st = separations[best.separation].get();
        best.tree = c.staysSolved ? joinParts(st, pieces, nullptr, std::move(tree))
                                  : joinParts(st, pieces, std::move(tree), nullptr);
      }
      return;
    }

    /* Both parts still have to come apart. The part that stays counts first:
     * take its best positions one by one, and for each the best of the
     * positions the other part can have with it. */
    part_t & stays = c.part;
    while (!stays.starts.empty() && !hopeless()) {
      known_t & s = lookup(stays);
      if (!improve(s, after(1, true))) {
        impossible |= s.impossible;
        break;
      }

      auto [staysTree, start] = placed(s, stays);
      const bool tied = limit.size() > 1 + s.level.size() &&
                        std::equal(s.level.begin(), s.level.end(), limit.begin() + 1);

      const part_t leaves = partOf(pieces, separations, stays.from[start], true);
      known_t & l = lookup(leaves);
      if (improve(l, tied ? after(1 + s.level.size(), orEqual) : bound_t{}) && better(s.level, l.level)) {
        auto [leavesTree, leavesStart] = placed(l, leaves);
        best.separation = leaves.from[leavesStart][0];
        best.tree = joinParts(separations[best.separation].get(), pieces, std::move(staysTree), std::move(leavesTree));
      }
      impossible |= l.impossible;
      if (allOrNone && impossible)
        break;

      stays.starts.erase(stays.starts.begin() + start);
      stays.from.erase(stays.from.begin() + start);
    }
  };

  /* The next step decides first: look for it in all of them, and go on only
   * with those where it is shortest. It is the first step of the part that
   * stays, or of the one that leaves if the other has none. No step is
   * shorter than two states, so with those go on at once: most puzzles that
   * just fall apart are done with the first. */
  std::vector<candidate_t> candidates;
  unsigned int shortest = limit.size() > 1 ? limit[1] : std::numeric_limits<unsigned int>::max();

  for (const auto & entry : byPieces) {
    const std::vector<size_t> & members = entry.second;
    const disassemblerNode_c * any = separations[members[0]].get();
    const bool staysSolved = isSolvedPart(any, pieces, false);
    const bool leavesSolved = isSolvedPart(any, pieces, true);

    if (staysSolved && leavesSolved) {
      /* nothing left to do: no level is better */
      if (better({}, {})) {
        best.tree = joinParts(any, pieces, nullptr, nullptr);
        best.separation = members[0];
      }
      return best;
    }

    candidate_t c{ staysSolved, leavesSolved, partOf(pieces, separations, members, staysSolved), nullptr };
    c.k = &lookup(c.part);
    const bool found = findSeparations(*c.k, shortest);

    if (found && c.k->length < shortest) {
      shortest = c.k->length;
      candidates.clear();
    }
    if (found && shortest == 2)
      tryCandidate(c);
    else if (found)
      candidates.push_back(std::move(c));

    /* a part that never comes apart: then nothing here does */
    if (hopeless() || (allOrNone && (impossible || c.k->impossible)))
      return best;
  }

  for (candidate_t & c : candidates) {
    tryCandidate(c);
    if (hopeless() || (allOrNone && (impossible || c.k->impossible)))
      return best;
  }

  return best;
}
