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
#include "movementtree.h"

#include "../lib/assembly.h"
#include "../lib/disassemblernode.h"
#include "../lib/disassembly.h"
#include "../lib/movementanalysator.h"
#include "../lib/problem.h"
#include "../lib/rotationtables.h"
#include "../lib/solver_config.h"

#include "../tools/xml.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace btui {

  namespace {

    /* What separation_c::save leaves out, the v2 format having no turns:
     * the pieces' orientations and the turns, each path as its polyline,
     * whichever family or planner found it. */
    void saveTurns(std::ostream & out, const separation_c & s) {
      out.precision(17);
      for (unsigned k = 0; k <= s.getMoves(); k++) {
        const state_c & st = *s.getState(k);
        out << "|";
        if (st.hasTrans())
          for (unsigned p = 0; p < s.getPieceNumber(); p++)
            out << st.getTrans(p) << " ";
        if (const stateRotation_t * r = st.getRotation()) {
          out << "turn " << r->axis << " " << r->pivotU << " " << r->pivotV << " " << r->inverse << " " << r->path.sense;
          for (unsigned p : r->pieces)
            out << " " << p;
          for (const auto & q : rotationGeometry::makePath(r->path))
            out << " " << q.theta << "," << q.du << "," << q.dv;
        }
      }
      for (const separation_c * part : { s.getRemoved(), s.getLeft() }) {
        out << (part ? "(" : "-");
        if (part)
          saveTurns(out, *part);
      }
    }

    bool contains(const std::vector<unsigned> & v, unsigned x) {
      return std::find(v.begin(), v.end(), x) != v.end();
    }

    /* The direction piece j leaves in, as the analysator gives it, from a
     * stored removal's state and the one before. The state holds how far the
     * piece went: 20000 a unit of direction (disassembler_a_c), in older
     * files 30000 (the examples' PelikanBurr). The direction need not be a
     * unit: the triangular grid's x is 2 (movementcache_1.cpp), so 20000,
     * 40000, 30000 and 60000 all occur, each of one scale only. */
    std::array<int, 3> removalDirection(const state_c & removed, const state_c & before, unsigned j) {
      const std::array<int, 3> d = { removed.getX(j) - before.getX(j), removed.getY(j) - before.getY(j),
                                     removed.getZ(j) - before.getZ(j) };
      const int far = std::max({ std::abs(d[0]), std::abs(d[1]), std::abs(d[2]) });
      const bool old = std::abs(far - 30000) < 5000 || std::abs(far - 60000) < 5000;
      const double scale = old ? 30000.0 : 20000.0;
      return { int(std::lround(d[0] / scale)), int(std::lround(d[1] / scale)), int(std::lround(d[2] / scale)) };
    }
  }

  // --- MovePositions -------------------------------------------------------------------------

  void MovePositions::blend(const MovePositions & from, const MovePositions & to, float t, MovePositions & out) {
    t = std::clamp(t, 0.0f, 1.0f);
    const size_t n = std::max(from.at.size(), to.at.size());
    out.at.resize(n);
    for (size_t i = 0; i < n; i++) {
      const At a = i < from.at.size() ? from.at[i] : At{};
      const At b = i < to.at.size() ? to.at[i] : At{};
      At & o = out.at[i];
      // a piece shown at one end only stands where it is shown
      const At & pa = a.a > 0 || b.a <= 0 ? a : b;
      const At & pb = b.a > 0 || a.a <= 0 ? b : a;
      o.x = pa.x + (pb.x - pa.x) * t;
      o.y = pa.y + (pb.y - pa.y) * t;
      o.z = pa.z + (pb.z - pa.z) * t;
      o.a = t < 0.5f ? a.a : b.a;
      o.trans = t < 0.5f ? a.trans : b.trans;
    }
    out.turning.clear();
    out.turns.clear();
  }

  // --- building ------------------------------------------------------------------------------

  MovementTree::MovementTree(const problem_c & problem, const assembly_c & assembly, const separation_c * solution,
                             const solverSettings_t & settings, unsigned reach,
                             std::shared_ptr<rotationContext_c> rotation) :
      m_analysator(std::make_unique<movementAnalysator_c>(problem, settings, std::move(rotation))),
      m_reach(reach),
      m_pieceCount(assembly.placementCount()) {

    /* a piece that can come out is one removal, not also a slide for every
     * unit it could travel first (thousands of rows; user feedback 2026-12-13) */
    m_analysator->setSkipPartialRemovals(true);

    if (solution) {
      m_solution = std::make_unique<separation_c>(solution);
      // the player's order (disasmToMoves_c::doRecursive): a part's own moves,
      // then the removed part's, then the part left's
      m_steps.push_back({ m_solution.get(), 0 });
      auto walk = [&](auto & self, const separation_c * s, int base) -> void {
        m_base[s] = base;
        for (unsigned k = 1; k <= s->getMoves(); k++)
          m_steps.push_back({ s, k });
        if (const separation_c * r = s->getRemoved()) {
          m_parentOf[r] = s;
          self(self, r, int(m_steps.size()) - 1);
        }
        if (const separation_c * l = s->getLeft()) {
          m_parentOf[l] = s;
          self(self, l, int(m_steps.size()) - 1);
        }
      };
      walk(walk, m_solution.get(), 0);
    }

    std::vector<unsigned> pieces;
    for (unsigned j = 0; j < assembly.placementCount(); j++)
      if (assembly.isPlaced(j))
        pieces.push_back(j);

    MoveNode r;
    r.kind = MoveKind::Root;
    r.expanded = true;
    r.state = makeDisassemblerNode(&assembly);
    /* with turns, as the disassembler searches: each piece in its canonical
     * orientation, so that a symmetric piece does not double the states */
    if (rotationContext_c * rc = m_analysator->getRotationContext()) {
      rc->canonicalize(r.state.get(), pieces);
      /* a stored disassembly that turns nothing records no orientations and
       * has the pieces where the assembly has them: moved as the root was */
      if (m_solution && !m_solution->getState(0)->hasTrans())
        for (unsigned j : pieces) {
          const rotationContext_c::canonical_t k = rc->canonical(j, assembly.getTransformation(j));
          if (k.dx || k.dy || k.dz)
            m_solution->shiftPiece(j, k.dx, k.dy, k.dz);
        }
    }
    m_startTrans.assign(m_pieceCount, -1);
    for (size_t i = 0; i < pieces.size(); i++)
      m_startTrans[pieces[i]] = int(r.state->getTrans(unsigned(i)));
    const int id = addNode(std::move(r));

    Part p;
    p.pieces = std::move(pieces);
    m_parts.push_back(std::move(p));
    m_nodes[size_t(id)].part = 0;
    if (m_solution) {
      Part & q = m_parts.back();
      // the solution's pieces are the assembly's placed ones
      bool same = m_solution->getPieceNumber() == q.pieces.size();
      for (size_t i = 0; same && i < q.pieces.size(); i++) {
        unsigned j = 0;
        while (j < m_solution->getPieceNumber() && m_solution->getPieceName(j) != q.pieces[i])
          j++;
        same = j < m_solution->getPieceNumber();
        q.solutionIndex.push_back(j);
      }
      if (same) {
        q.solution = m_solution.get();
        q.stepNode.assign(m_solution->getMoves() + 1, -1);
        m_partOf[m_solution.get()] = 0;
      } else
        q.solutionIndex.clear();
    }
    registerState(id);
    if (stepOf(0, *m_nodes[size_t(id)].state) == 0) {
      m_nodes[size_t(id)].step = 0;
      m_nodes[size_t(id)].onPath = true;
      m_parts[0].stepNode[0] = id;
    }
  }

  MovementTree::~MovementTree(void) = default;

  int MovementTree::addNode(MoveNode n) {
    m_nodes.push_back(std::move(n));
    m_live++;
    if (m_nodes.back().kind == MoveKind::Loop)
      m_loops++;
    return int(m_nodes.size()) - 1;
  }

  const std::vector<unsigned> & MovementTree::partPieces(int id) const {
    const MoveNode & n = m_nodes[size_t(id)];
    const int p = n.kind == MoveKind::Root || n.kind == MoveKind::Part ? n.part : n.movePart;
    return m_parts[size_t(std::max(p, 0))].pieces;
  }

  bool MovementTree::isState(int id) const {
    if (!valid(id))
      return false;
    const MoveNode & n = m_nodes[size_t(id)];
    return n.state && n.part >= 0 && n.kind != MoveKind::Loop;
  }

  void MovementTree::registerState(int id) {
    const MoveNode & n = m_nodes[size_t(id)];
    if (n.state && n.part >= 0)
      m_parts[size_t(n.part)].states.emplace(n.state->hash(), id);
  }

  void MovementTree::forgetState(int id) {
    const MoveNode & n = m_nodes[size_t(id)];
    if (!n.state || n.part < 0)
      return;
    auto & states = m_parts[size_t(n.part)].states;
    auto [b, e] = states.equal_range(n.state->hash());
    for (auto it = b; it != e; ++it)
      if (it->second == id) {
        states.erase(it);
        return;
      }
  }

  int MovementTree::findState(int part, const disassemblerNode_c & state) const {
    auto [b, e] = m_parts[size_t(part)].states.equal_range(state.hash());
    for (auto it = b; it != e; ++it)
      if (valid(it->second) && *m_nodes[size_t(it->second)].state == state)
        return it->second;
    return -1;
  }

  /* the part's pieces where the solution's state k has them, relative to the
   * first piece, and in its orientations -- disassemblerNode_c's own
   * comparison. A state that records none has the assembly's. */
  bool MovementTree::sameState(const Part & p, const disassemblerNode_c & n, unsigned k) const {
    const state_c * s = p.solution->getState(k);
    const unsigned j0 = p.solutionIndex[0];
    for (size_t i = 0; i < p.pieces.size(); i++) {
      const unsigned j = p.solutionIndex[i];
      const unsigned u = unsigned(i);
      if (n.getX(u) - n.getX(0) != s->getX(j) - s->getX(j0) || n.getY(u) - n.getY(0) != s->getY(j) - s->getY(j0)
          || n.getZ(u) - n.getZ(0) != s->getZ(j) - s->getZ(j0))
        return false;
      const int trans = s->hasTrans() ? int(s->getTrans(j)) : m_startTrans[p.pieces[i]];
      if (int(n.getTrans(u)) != trans)
        return false;
    }
    return true;
  }

  int MovementTree::stepOf(int part, const disassemblerNode_c & state) const {
    const Part & p = m_parts[size_t(part)];
    if (!p.solution)
      return -1;
    // the last state is the removal's, matched with it (removalStep)
    for (unsigned k = 0; k < p.solution->getMoves(); k++)
      if (sameState(p, state, k))
        return m_base.at(p.solution) + int(k);
    return -1;
  }

  int MovementTree::removalStep(int parentId, const disassemblerNode_c & f) const {
    // the stored disassembly's removal: the same pieces out the same way, from its last state
    const MoveNode & pn = m_nodes[size_t(parentId)];
    const Part & pp = m_parts[size_t(pn.part)];
    if (!pn.onPath || !pp.solution)
      return -1;
    const separation_c * s = pp.solution;
    const unsigned m = s->getMoves();
    if (m == 0 || pn.step != m_base.at(s) + int(m) - 1)
      return -1;
    const state_c * last = s->getState(m);
    const state_c * prev = s->getState(m - 1);
    for (unsigned i = 0; i < pp.pieces.size(); i++) {
      const unsigned j = pp.solutionIndex[i];
      const bool gone = last->pieceRemoved(j);
      if (gone != f.is_piece_removed(i))
        return -1;
      if (gone && removalDirection(*last, *prev, j) != std::array<int, 3>{ f.getX(i), f.getY(i), f.getZ(i) })
        return -1;
    }
    return m_base.at(s) + int(m);
  }

  const separation_c * MovementTree::sepOf(const separation_c * up, const std::vector<unsigned> & set) {
    if (!up)
      return nullptr;
    for (const separation_c * s : { up->getRemoved(), up->getLeft() }) {
      if (!s || s->getPieceNumber() != set.size())
        continue;
      bool same = true;
      for (unsigned j = 0; same && j < s->getPieceNumber(); j++)
        same = contains(set, s->getPieceName(j));
      if (same)
        return s;
    }
    return nullptr;
  }

  void MovementTree::linkPart(int part, const separation_c * sep) {
    Part & p = m_parts[size_t(part)];
    if (!sep || p.solution == sep || sep->getPieceNumber() != p.pieces.size())
      return;
    std::vector<unsigned> index;
    for (size_t i = 0; i < p.pieces.size(); i++) {
      unsigned j = 0;
      while (j < sep->getPieceNumber() && sep->getPieceName(j) != p.pieces[i])
        j++;
      if (j == sep->getPieceNumber())
        return;
      index.push_back(j);
    }
    p.solution = sep;
    p.solutionIndex = std::move(index);
    p.stepNode.assign(sep->getMoves() + 1, -1);
    // a part made again (a prune took the last) is the one the path goes on in
    m_partOf[sep] = part;
  }

  void MovementTree::setPathOf(int id) {
    MoveNode & n = m_nodes[size_t(id)];
    n.onPath = false;
    n.step = -1;
    if (n.parent < 0 || !m_nodes[size_t(n.parent)].onPath)
      return;
    const MoveNode & p = m_nodes[size_t(n.parent)];
    switch (n.kind) {
      case MoveKind::Root:
        return;
      case MoveKind::Loop: {
        // the path's move to a state held off the path holds it
        const int x = n.loopTarget;
        if (!valid(x) || m_nodes[size_t(x)].onPath || m_nodes[size_t(x)].kind != MoveKind::Move
            || m_nodes[size_t(x)].part != n.movePart || stepOf(n.movePart, *n.found) != p.step + 1)
          return;
        n.kind = MoveKind::Move;
        m_loops--;
        n.loopTarget = -1;
        n.part = n.movePart;
        n.state = n.found;
        takeOver(id, x, false);
        setPathOf(id);
        return;
      }
      case MoveKind::Move: {
        const int s = stepOf(n.part, *n.state);
        if (s < 0 || s != p.step + 1)
          return;
        n.step = s;
        n.onPath = true;
        Part & q = m_parts[size_t(n.part)];
        q.stepNode[size_t(s - m_base.at(q.solution))] = id;
        return;
      }
      case MoveKind::Removal: {
        const int s = removalStep(n.parent, *n.found);
        if (s < 0)
          return;
        n.step = s;
        n.onPath = true;
        Part & q = m_parts[size_t(n.movePart)];
        q.stepNode[q.solution->getMoves()] = id;
        // a removal into one part is that part's first state too
        if (n.part >= 0) {
          const separation_c * sub = sepOf(q.solution, m_parts[size_t(n.part)].pieces);
          linkPart(n.part, sub);
          if (sub && m_parts[size_t(n.part)].solution == sub && stepOf(n.part, *n.state) == m_base.at(sub))
            m_parts[size_t(n.part)].stepNode[0] = id;
        }
        return;
      }
      case MoveKind::Part: {
        /* p is the removal, on the path. The player plays the removed part
         * first: the part left counts on from its last move, not from the
         * removal (m_base) */
        const separation_c * sub = sepOf(m_parts[size_t(p.movePart)].solution, n.pieces);
        linkPart(n.part, sub);
        if (!sub || m_parts[size_t(n.part)].solution != sub)
          return;
        const int s = stepOf(n.part, *n.state);
        if (s != m_base.at(sub))
          return;
        n.step = s;
        n.onPath = true;
        m_parts[size_t(n.part)].stepNode[0] = id;
        return;
      }
    }
  }

  void MovementTree::relink(int top) {
    std::vector<int> todo{ top }, opened;
    while (!todo.empty()) {
      const int id = todo.back();
      todo.pop_back();
      setPathOf(id);
      // below a node off the path nothing is on it
      if (!m_nodes[size_t(id)].onPath)
        continue;
      for (int c : m_nodes[size_t(id)].children)
        if (valid(c))
          todo.push_back(c);
      opened.push_back(id);
    }
    // the path's child first, once the children know
    for (int id : opened)
      sortChildren(id);
  }

  int MovementTree::newPart(std::vector<unsigned> pieces, const disassemblerNode_c & from, const std::vector<unsigned> & fromPieces,
                            int rootNode) {
    // as disassembler_a_c's create_new_params: the positions before the removal
    disassemblerNodePtr st = makeDisassemblerNode(unsigned(pieces.size()));
    unsigned num = 0;
    for (size_t i = 0; i < fromPieces.size(); i++)
      if (contains(pieces, fromPieces[i])) {
        const unsigned u = unsigned(i);
        st->set(num++, from.getX(u), from.getY(u), from.getZ(u), from.getTrans(u));
      }
    Part p;
    p.pieces = std::move(pieces);
    m_parts.push_back(std::move(p));
    const int part = int(m_parts.size()) - 1;
    MoveNode & r = m_nodes[size_t(rootNode)];
    r.part = part;
    r.state = std::move(st);
    registerState(rootNode);
    return part;
  }

  void MovementTree::sortChildren(int id) {
    auto rank = [&](int c) {
      const MoveNode & n = m_nodes[size_t(c)];
      return n.onPath ? 0 : n.kind == MoveKind::Loop ? 2 : 1;
    };
    auto & kids = m_nodes[size_t(id)].children;
    std::stable_sort(kids.begin(), kids.end(), [&](int a, int b) { return rank(a) < rank(b); });
  }

  int MovementTree::addChild(int parentId, const disassemblerNodePtr & f, const rotationGeometry::pathSpec_t * storedPath) {
    const int partIndex = m_nodes[size_t(parentId)].part;
    const std::vector<unsigned> & pieces = m_parts[size_t(partIndex)].pieces;
    const disassemblerNode_c & before = *m_nodes[size_t(parentId)].state;

    MoveNode c;
    c.parent = parentId;
    c.movePart = partIndex;
    c.depth = m_nodes[size_t(parentId)].depth + 1;
    c.found = f;

    bool removal = false;
    for (unsigned i = 0; i < pieces.size(); i++)
      removal = removal || f->is_piece_removed(i);

    if (removal) {
      c.kind = MoveKind::Removal;
      std::vector<unsigned> left, out;
      for (unsigned i = 0; i < pieces.size(); i++)
        if (f->is_piece_removed(i)) {
          c.pieces.push_back(pieces[i]);
          c.shift.push_back({ f->getX(i), f->getY(i), f->getZ(i) });
          out.push_back(pieces[i]);
        } else
          left.push_back(pieces[i]);

      const int id = addNode(std::move(c));

      // the parts, the removed one first as the player has them; a part of
      // one piece is apart already
      std::vector<std::vector<unsigned>> parts;
      for (auto * set : { &out, &left })
        if (set->size() > 1)
          parts.push_back(*set);
      const std::vector<unsigned> fromPieces = m_parts[size_t(partIndex)].pieces;
      const disassemblerNode_c & from = *m_nodes[size_t(parentId)].state;
      if (parts.empty())
        m_nodes[size_t(id)].done = true;
      else if (parts.size() == 1)
        newPart(parts[0], from, fromPieces, id);
      else {
        for (auto & set : parts) {
          MoveNode pt;
          pt.kind = MoveKind::Part;
          pt.parent = id;
          pt.movePart = partIndex;
          pt.depth = m_nodes[size_t(id)].depth;
          pt.pieces = set;
          const int pid = addNode(std::move(pt));
          m_nodes[size_t(id)].children.push_back(pid);
          newPart(set, from, fromPieces, pid);
        }
        m_nodes[size_t(id)].analyzed = true;
      }
      // on the path, the stored removal: its parts go on with the stored ones
      relink(id);
      return id;
    }

    if (f->isRotation()) {
      /* a turn: the group the library turned, which never holds the part's
       * first piece (the rest turning the other way is recorded as this
       * group, inverse), each where it ends up and in what orientation */
      const uint32_t group = f->getRotationGroup();
      for (unsigned i = 0; i < pieces.size(); i++)
        if (group & (1u << i)) {
          c.pieces.push_back(pieces[i]);
          c.shift.push_back({ f->getX(i) - before.getX(i), f->getY(i) - before.getY(i), f->getZ(i) - before.getZ(i) });
          c.trans.push_back(int(f->getTrans(i)));
        }
      const unsigned sense = f->getRotationPathSense();
      stateRotation_t r;
      r.axis = f->getRotationAxis();
      r.pivotU = f->getRotationPivotU();
      r.pivotV = f->getRotationPivotV();
      r.path = storedPath ? *storedPath : m_analysator->getRotationContext()->pathSpec(sense, f->getRotationPath());
      r.pieces = c.pieces;
      r.inverse = f->isRotationInverse();
      c.turn = std::move(r);
    } else {
      // a slide: the pieces that moved against the others. The library may
      // move the larger group; the smaller one is said and shown moving the
      // other way, which is the same state
      std::vector<std::array<int, 3>> d(pieces.size());
      for (unsigned i = 0; i < pieces.size(); i++)
        d[i] = { f->getX(i) - before.getX(i), f->getY(i) - before.getY(i), f->getZ(i) - before.getZ(i) };
      std::vector<std::array<int, 3>> kinds;
      for (const auto & v : d)
        if (std::find(kinds.begin(), kinds.end(), v) == kinds.end())
          kinds.push_back(v);
      if (kinds.size() == 2) {
        const auto countOf = [&](const std::array<int, 3> & v) { return std::count(d.begin(), d.end(), v); };
        const long a = countOf(kinds[0]), b = countOf(kinds[1]);
        // the smaller group moves; a tie: the group without the first piece
        const std::array<int, 3> moving = a < b ? kinds[0] : b < a ? kinds[1] : (d[0] == kinds[0] ? kinds[1] : kinds[0]);
        const std::array<int, 3> still = moving == kinds[0] ? kinds[1] : kinds[0];
        for (unsigned i = 0; i < pieces.size(); i++)
          if (d[i] == moving) {
            c.pieces.push_back(pieces[i]);
            c.shift.push_back({ moving[0] - still[0], moving[1] - still[1], moving[2] - still[2] });
          }
      } else {
        // pieces moving different ways (coordinated motion): each against the first
        for (unsigned i = 0; i < pieces.size(); i++)
          if (d[i] != d[0]) {
            c.pieces.push_back(pieces[i]);
            c.shift.push_back({ d[i][0] - d[0][0], d[i][1] - d[0][1], d[i][2] - d[0][2] });
          }
      }
    }

    /* a state in the tree already is a loop to it, unless this is the
     * path's move to a state found off the path first: then the move holds
     * it, and the other becomes the loop (takeOver) */
    const int existing = findState(partIndex, *f);
    const MoveNode & p = m_nodes[size_t(parentId)];
    const bool onto = existing >= 0 && p.onPath && !m_nodes[size_t(existing)].onPath
                      && m_nodes[size_t(existing)].kind == MoveKind::Move && stepOf(partIndex, *f) == p.step + 1;
    /* or the state is held the long way round since a prune (nearer), and
     * this is a shorter way to it */
    const bool shorter = existing >= 0 && !m_nodes[size_t(existing)].onPath && m_nodes[size_t(existing)].kind == MoveKind::Move
                         && m_nodes[size_t(existing)].nearer >= 0 && c.depth < m_nodes[size_t(existing)].depth;
    const bool takes = onto || shorter;
    if (existing >= 0 && !takes) {
      c.kind = MoveKind::Loop;
      c.loopTarget = existing;
      return addNode(std::move(c));
    }
    c.kind = MoveKind::Move;
    c.part = partIndex;
    c.state = f;
    const int id = addNode(std::move(c));
    if (takes)
      takeOver(id, existing);
    else {
      registerState(id);
      setPathOf(id);
    }
    return id;
  }

  // --- analysis -------------------------------------------------------------------------------

  /* states told apart by hash and ==: a burr's state can have ten thousand
   * moves, too many to compare each with every other */
  namespace {
    struct ByState {
      size_t operator()(const disassemblerNode_c * n) const { return n->hash(); }
      bool operator()(const disassemblerNode_c * a, const disassemblerNode_c * b) const { return *a == *b; }
    };
  }

  /* A state's search under way: every move found so far, each state once.
   * The duplicates live until the search is over, as find() may still merge
   * with the node it returned last (movementAnalysator_c::completeFind). */
  struct MovementTree::Search {
    int id = -1;
    /* the state searched, a reference of its own, and its part's size: the
     * search reads no node, as it may run on another thread (searchStep) */
    disassemblerNodePtr before;
    unsigned pieces = 0;
    std::vector<disassemblerNodePtr> found, duplicates;
    std::unordered_set<const disassemblerNode_c *, ByState, ByState> seen;
    /* the removals found so far, each its pieces out (by index in the part)
     * and its direction: a slide of the same group that way is the removal
     * partway, and is left out (find() returns the removals first) */
    std::vector<std::pair<std::vector<bool>, std::array<int, 3>>> removals;
  };

  void MovementTree::takeOver(int y, int x, bool relinkAfter) {
    forgetState(x);
    MoveNode & from = m_nodes[size_t(x)];
    MoveNode & to = m_nodes[size_t(y)];
    to.children = std::exchange(from.children, {});
    to.analyzed = std::exchange(from.analyzed, false);
    to.expanded = std::exchange(from.expanded, false);
    const int deeper = to.depth - from.depth;
    // x: a move back to the state, as if it had come second; its node is its
    // `found`, which it keeps
    from.kind = MoveKind::Loop;
    m_loops++;
    from.loopTarget = y;
    from.part = -1;
    from.state = nullptr;
    from.step = -1;
    from.onPath = false;
    from.nearer = -1;
    registerState(y);
    std::vector<int> todo = m_nodes[size_t(y)].children;
    for (int c : todo)
      m_nodes[size_t(c)].parent = y;
    while (!todo.empty()) {
      const int c = todo.back();
      todo.pop_back();
      m_nodes[size_t(c)].depth += deeper;
      for (int k : m_nodes[size_t(c)].children)
        todo.push_back(k);
    }
    for (MoveNode & n : m_nodes)
      if (!n.gone && n.kind == MoveKind::Loop && n.loopTarget == x)
        n.loopTarget = y;
    m_nodes[size_t(x)].loopTarget = y;
    // a search of the state, or one queued, is y's now
    if (m_search && m_search->id == x)
      m_search->id = y;
    std::replace(m_queue.begin(), m_queue.end(), x, y);
    std::replace(m_held.begin(), m_held.end(), x, y);
    if (m_from == x)
      m_from = y;
    if (m_nodes[size_t(x)].parent >= 0)
      sortChildren(m_nodes[size_t(x)].parent);
    if (relinkAfter)
      relink(y);
  }

  void MovementTree::beginSearch(int id) {
    finishSearch();
    beginSearch(id, m_nodes[size_t(id)].part, m_nodes[size_t(id)].state);
  }

  void MovementTree::beginSearch(int id, int part, const disassemblerNodePtr & state) {
    auto s = std::make_unique<Search>();
    s->id = id;
    s->before = state;
    s->pieces = unsigned(m_parts[size_t(part)].pieces.size());
    m_analysator->init_find(state, m_parts[size_t(part)].pieces);
    m_search = std::move(s);
  }

  void MovementTree::beginProbe(int id, const disassemblerNodePtr & state) {
    finishSearch();
    beginSearch(id, m_nodes[size_t(id)].part, state);
  }

  std::vector<disassemblerNodePtr> MovementTree::endProbe(void) {
    const std::unique_ptr<Search> s = std::move(m_search);
    return std::exchange(s->found, {});
  }

  namespace {
    std::array<int, 3> direction(std::array<int, 3> v) {
      int g = 0;
      for (int x : v)
        g = std::gcd(g, std::abs(x));
      if (g > 0)
        for (int & x : v)
          x /= g;
      return v;
    }
  }

  bool MovementTree::partOfRemoval(const Search & s, const disassemblerNode_c & f) const {
    // a turn is never a removal's slide
    if (s.removals.empty() || f.isRotation())
      return false;
    const disassemblerNode_c & before = *s.before;
    const unsigned n = s.pieces;
    // a slide of two groups against each other; a coordinated move is no removal's
    std::array<int, 3> a{}, b{};
    std::vector<bool> inA(n, false);
    int kinds = 0;
    for (unsigned i = 0; i < n; i++) {
      const std::array<int, 3> d = { f.getX(i) - before.getX(i), f.getY(i) - before.getY(i), f.getZ(i) - before.getZ(i) };
      if (kinds == 0 || d == a) {
        a = d;
        inA[i] = true;
        kinds = std::max(kinds, 1);
      } else if (kinds == 1 || d == b) {
        b = d;
        kinds = 2;
      } else
        return false;
    }
    if (kinds != 2)
      return false;
    std::vector<bool> inB(n);
    for (unsigned i = 0; i < n; i++)
      inB[i] = !inA[i];
    const std::array<int, 3> ab = direction({ a[0] - b[0], a[1] - b[1], a[2] - b[2] });
    const std::array<int, 3> ba = { -ab[0], -ab[1], -ab[2] };
    for (const auto & [out, v] : s.removals)
      if ((out == inA && v == ab) || (out == inB && v == ba))
        return true;
    return false;
  }

  bool MovementTree::stepSearch(int finds) {
    Search & s = *m_search;
    const unsigned n = s.pieces;
    for (int i = 0; i < finds; i++) {
      disassemblerNodePtr f = m_analysator->find();
      if (!f)
        return true;
      bool removal = false;
      std::vector<bool> out(n, false);
      std::array<int, 3> v{};
      for (unsigned p = 0; p < n; p++)
        if (f->is_piece_removed(p)) {
          removal = true;
          out[p] = true;
          v = { f->getX(p), f->getY(p), f->getZ(p) };
        }
      if (removal)
        s.removals.push_back({ std::move(out), direction(v) });
      // kept to the end as a duplicate is: find() may merge with the node it returned last
      else if (partOfRemoval(s, *f)) {
        s.duplicates.push_back(std::move(f));
        continue;
      }
      std::vector<disassemblerNodePtr> & to = s.seen.insert(f.get()).second ? s.found : s.duplicates;
      to.push_back(std::move(f));
    }
    return false;
  }

  int MovementTree::endSearch(void) {
    const std::unique_ptr<Search> s = std::move(m_search);
    const int id = s->id;
    // after a prune the moves still in the tree are not added again
    std::unordered_set<const disassemblerNode_c *, ByState, ByState> known;
    for (int c : m_nodes[size_t(id)].children)
      if (const disassemblerNode_c * g = m_nodes[size_t(c)].found.get())
        known.insert(g);
    int added = 0;
    for (const disassemblerNodePtr & f : s->found) {
      if (known.count(f.get()))
        continue;
      const int c = addChild(id, f);
      m_nodes[size_t(id)].children.push_back(c);
      added++;
    }
    MoveNode & n = m_nodes[size_t(id)];
    n.analyzed = true;
    m_explored = true;
    noteRemoval(id);
    sortChildren(id);
    bool shown = true;
    for (int p = n.parent; shown && p >= 0; p = m_nodes[size_t(p)].parent)
      shown = m_nodes[size_t(p)].expanded;
    if (shown)
      m_shownChanges++;
    // Analyze all opens it and goes on below it: the whole tree shows
    if (m_allRunning) {
      if (!n.children.empty())
        n.expanded = true;
      if (!m_alongPath)
        for (int c : n.children)
          if (valid(c) && m_nodes[size_t(c)].kind != MoveKind::Loop)
            m_queue.push_back(c);
    }
    return added;
  }

  void MovementTree::finishSearch(void) {
    if (!m_search)
      return;
    while (!stepSearch(std::numeric_limits<int>::max())) {}
    endSearch();
  }

  int MovementTree::analyze(int id) {
    if (!isState(id))
      return 0;
    // Analyze all's state under way first: the analysator searches one at a time
    finishSearch();
    beginSearch(id);
    while (!stepSearch(std::numeric_limits<int>::max())) {}
    return endSearch();
  }

  void MovementTree::startAll(int id, int budget) {
    m_search.reset();
    m_queue.clear();
    m_budgetReached = m_stoppedAtRemovals = false;
    m_alongPath = m_past = false;
    m_held.clear();
    m_from = id;
    m_runOut = -1;
    m_searched = 0;
    m_budget = budget;
    m_allRunning = valid(id);
    if (m_allRunning)
      m_queue.push_back(id);
  }

  bool MovementTree::startPath(void) {
    stopAll();
    // the way first: what the searches find on it is known then
    for (int g = 0; g <= solutionMoves(); g++) {
      const int id = nodeForStep(g);
      if (id < 0)
        break;
      if (isState(id) && !m_nodes[size_t(id)].analyzed)
        m_queue.push_back(id);
      // both parts of a split start at the removal
      for (int c : m_nodes[size_t(id)].children)
        if (m_nodes[size_t(c)].kind == MoveKind::Part && isState(c) && !m_nodes[size_t(c)].analyzed)
          m_queue.push_back(c);
    }
    m_allRunning = m_alongPath = !m_queue.empty();
    return m_allRunning;
  }

  void MovementTree::stopAll(void) {
    // a state half searched stays not analyzed
    m_search.reset();
    m_queue.clear();
    m_held.clear();
    m_allRunning = m_alongPath = false;
  }

  void MovementTree::noteRemoval(int id) {
    const MoveNode & n = m_nodes[size_t(id)];
    if (n.part < 0 || std::none_of(n.children.begin(), n.children.end(),
                                   [&](int c) { return valid(c) && m_nodes[size_t(c)].kind == MoveKind::Removal; }))
      return;
    int & out = m_parts[size_t(n.part)].outAt;
    out = out < 0 ? n.depth : std::min(out, n.depth);
    if (m_allRunning && valid(m_from) && n.part == m_nodes[size_t(m_from)].part && n.depth >= m_nodes[size_t(m_from)].depth)
      m_runOut = m_runOut < 0 ? n.depth : std::min(m_runOut, n.depth);
  }

  bool MovementTree::pastRemoval(int id) const {
    const MoveNode & n = m_nodes[size_t(id)];
    int out = m_parts[size_t(n.part)].outAt;
    if (valid(m_from) && n.part == m_nodes[size_t(m_from)].part && m_nodes[size_t(m_from)].depth > out)
      out = m_runOut;
    return out >= 0 && n.depth > out;
  }

  bool MovementTree::analyzeNext(int finds) {
    if (!m_search && !beginNext())
      return false;
    if (stepSearch(finds))
      endSearch();
    return true;
  }

  bool MovementTree::beginAnalyze(int id) {
    if (!isState(id))
      return false;
    beginSearch(id);
    return true;
  }

  bool MovementTree::beginNext(void) {
    if (!m_allRunning)
      return false;
    while (!m_queue.empty() || !m_held.empty()) {
      if (m_queue.empty()) {
        // up to the first removals all is known: done, unless it was before
        if (m_searched > 0) {
          m_stoppedAtRemovals = true;
          break;
        }
        m_past = true;
        m_queue.assign(m_held.begin(), m_held.end());
        m_held.clear();
      }
      const int id = m_queue.front();
      m_queue.pop_front();
      if (!valid(id))
        continue;
      if (isState(id) && !m_nodes[size_t(id)].analyzed) {
        if (!m_alongPath && !m_past && pastRemoval(id)) {
          m_held.push_back(id);
          continue;
        }
        if (!m_alongPath && m_live >= m_budget) {
          m_budgetReached = true;
          stopAll();
          return false;
        }
        beginSearch(id);
        m_searched++;
        return true;
      }
      if (m_alongPath)
        continue;
      // analyzed already: opened, and on below it
      noteRemoval(id);
      MoveNode & n = m_nodes[size_t(id)];
      if (!n.children.empty() && !n.expanded) {
        n.expanded = true;
        m_shownChanges++;
      }
      for (int c : n.children)
        if (valid(c) && m_nodes[size_t(c)].kind != MoveKind::Loop)
          m_queue.push_back(c);
    }
    m_held.clear();
    m_allRunning = m_alongPath = false;
    return false;
  }

  void MovementTree::dropSearch(void) {
    m_search.reset();
  }

  // --- prune ------------------------------------------------------------------------------------

  void MovementTree::removeSubtree(int top) {
    std::vector<int> todo{ top };
    while (!todo.empty()) {
      const int id = todo.back();
      todo.pop_back();
      MoveNode & n = m_nodes[size_t(id)];
      if (n.gone)
        continue;
      for (int c : n.children)
        todo.push_back(c);
      forgetState(id);
      n.state = nullptr;
      n.found = nullptr;
      n.children.clear();
      n.gone = true;
      m_live--;
      if (n.kind == MoveKind::Loop)
        m_loops--;
    }
  }

  void MovementTree::retargetLoops(void) {
    // of several loops to one state that went, the nearest the assembly holds it
    std::vector<int> orphans;
    for (size_t i = 0; i < m_nodes.size(); i++)
      if (const MoveNode & n = m_nodes[i]; !n.gone && n.kind == MoveKind::Loop && !valid(n.loopTarget))
        orphans.push_back(int(i));
    std::stable_sort(orphans.begin(), orphans.end(),
                     [&](int a, int b) { return m_nodes[size_t(a)].depth < m_nodes[size_t(b)].depth; });
    for (const int i : orphans) {
      MoveNode & n = m_nodes[size_t(i)];
      const int other = findState(n.movePart, *n.found);
      if (other >= 0) {
        n.loopTarget = other;
        continue;
      }
      // its state left the tree: it is a move to a new state again
      const int was = m_nodes[size_t(n.loopTarget)].depth;
      n.nearer = was < n.depth ? was : -1;
      n.kind = MoveKind::Move;
      m_loops--;
      n.loopTarget = -1;
      n.part = n.movePart;
      n.state = n.found;
      n.analyzed = false;
      registerState(i);
      setPathOf(i);
    }
  }

  int MovementTree::prune(int id) {
    if (!valid(id))
      return 0;
    finishSearch();
    int removed = 0;
    for (int c = id; m_nodes[size_t(c)].parent >= 0; c = m_nodes[size_t(c)].parent) {
      const int p = m_nodes[size_t(c)].parent;
      // a removal's other part is still to be taken apart: it stays
      if (m_nodes[size_t(p)].kind == MoveKind::Removal && m_nodes[size_t(c)].kind == MoveKind::Part)
        continue;
      const std::vector<int> kids = m_nodes[size_t(p)].children;
      for (int k : kids)
        if (k != c) {
          removeSubtree(k);
          removed++;
        }
      if (kids.size() > 1) {
        m_nodes[size_t(p)].children = { c };
        // Analyze finds the pruned moves again
        m_nodes[size_t(p)].analyzed = false;
      }
    }
    if (removed)
      retargetLoops();
    return removed;
  }

  // --- the deepest path ---------------------------------------------------------------------------

  namespace {
    /* the best way on from a node, its own move counted */
    struct Way {
      int moves = 0;
      bool apart = false;
      bool onPath = false;
      int next = -1;            // the child it goes on with; -1 the end, or a split (every child)
      bool betterThan(const Way & o) const {
        return moves != o.moves ? moves > o.moves : apart != o.apart ? apart : onPath && !o.onPath;
      }
    };
  }

  MovementTree::Deepest MovementTree::deepest(void) const {
    const bool solved = solutionMoves() > 0 && solutionMovesFound() == solutionMoves();
    // the nodes parents first, then judged from the leaves up (a tree can be
    // thousands of moves deep: no recursion)
    std::vector<int> order{ root };
    for (size_t i = 0; i < order.size(); i++)
      for (int c : m_nodes[size_t(order[i])].children) {
        const MoveNode & k = m_nodes[size_t(c)];
        if (k.kind != MoveKind::Loop && (k.nearer < 0 || k.analyzed))
          order.push_back(c);
      }
    std::vector<Way> way(m_nodes.size());
    std::vector<char> in(m_nodes.size(), 0);
    for (size_t i = order.size(); i-- > 0;) {
      const int id = order[i];
      const MoveNode & n = m_nodes[size_t(id)];
      Way w;
      if (n.kind == MoveKind::Removal && !n.children.empty() && m_nodes[size_t(n.children.front())].kind == MoveKind::Part) {
        // both parts, one after the other
        w.apart = w.onPath = true;
        for (int c : n.children) {
          w.moves += way[size_t(c)].moves;
          w.apart = w.apart && way[size_t(c)].apart;
          w.onPath = w.onPath && way[size_t(c)].onPath;
        }
      } else {
        w.apart = n.done;
        w.onPath = n.onPath;
        /* the stored disassembly's way goes on along itself only, and ends
         * with it: the moves of pieces it leaves together, all of them or a
         * split's part, are none of its */
        const bool stored = solved && (n.onPath || (n.kind == MoveKind::Part && m_nodes[size_t(n.parent)].onPath));
        bool first = true;
        for (int c : n.children)
          if (in[size_t(c)] && !(stored && !m_nodes[size_t(c)].onPath) && (first || way[size_t(c)].betterThan(w))) {
            w = way[size_t(c)];
            w.next = c;
            first = false;
          }
      }
      if (n.kind == MoveKind::Move || n.kind == MoveKind::Removal)
        w.moves++;
      way[size_t(id)] = w;
      in[size_t(id)] = 1;
    }

    Deepest d;
    d.moves = way[size_t(root)].moves;
    d.apart = way[size_t(root)].apart;
    std::vector<int> todo{ root };
    while (!todo.empty()) {
      const int id = todo.back();
      todo.pop_back();
      d.nodes.push_back(id);
      const MoveNode & n = m_nodes[size_t(id)];
      // a split's parts come one after the other: the last move is the end
      if (n.kind != MoveKind::Part)
        d.end = id;
      if (way[size_t(id)].next >= 0)
        todo.push_back(way[size_t(id)].next);
      else if (n.kind == MoveKind::Removal && !n.children.empty() && m_nodes[size_t(n.children.front())].kind == MoveKind::Part)
        todo.insert(todo.end(), n.children.rbegin(), n.children.rend());
    }
    return d;
  }

  MovementTree::Deepest MovementTree::pruneToDeepest(int * removed) {
    finishSearch();
    stopAll();
    const Deepest d = deepest();
    std::vector<char> on(m_nodes.size(), 0);
    for (int id : d.nodes)
      on[size_t(id)] = 1;
    const int before = m_live;
    for (int id : d.nodes) {
      const std::vector<int> kids = m_nodes[size_t(id)].children;
      for (int k : kids) {
        MoveNode & n = m_nodes[size_t(k)];
        if (on[size_t(k)] || n.children.empty())
          continue;
        // a removal into two parts keeps them: they are what it leaves
        const bool split = m_nodes[size_t(n.children.front())].kind == MoveKind::Part;
        const std::vector<int> tops = split ? n.children : std::vector<int>{ k };
        for (int t : tops) {
          for (int c : std::exchange(m_nodes[size_t(t)].children, {}))
            removeSubtree(c);
          // Analyze finds the pruned moves again
          m_nodes[size_t(t)].analyzed = false;
          m_nodes[size_t(t)].expanded = false;
        }
        n.expanded = false;
      }
      m_nodes[size_t(id)].expanded = !kids.empty();
    }
    if (removed)
      *removed = before - m_live;
    if (m_live != before)
      retargetLoops();
    return d;
  }

  bool MovementTree::complete(void) const {
    for (int id = 0; id < idLimit(); id++)
      if (isState(id) && !m_nodes[size_t(id)].analyzed)
        return false;
    return true;
  }

  // --- the stored disassembly ---------------------------------------------------------------------

  std::string separationText(const separation_c & s) {
    std::ostringstream out;
    {
      xmlWriter_c xml(out);
      s.save(xml);
    }
    saveTurns(out, s);
    return out.str();
  }

  bool MovementTree::holdsSolution(const separation_c * solution) const {
    if (!solution || !m_solution)
      return !solution && !m_solution;
    return separationText(*solution) == separationText(*m_solution);
  }

  int MovementTree::solutionMovesFound(void) const {
    int n = 0;
    for (size_t g = 1; g < m_steps.size(); g++) {
      const auto it = m_partOf.find(m_steps[g].first);
      if (it == m_partOf.end())
        continue;
      const Part & p = m_parts[size_t(it->second)];
      if (valid(p.stepNode[m_steps[g].second]))
        n++;
    }
    return n;
  }

  int MovementTree::ensure(const separation_c * sep, unsigned k) {
    auto it = m_partOf.find(sep);
    if (it == m_partOf.end()) {
      // made by its parent part's removal on the path
      const auto up = m_parentOf.find(sep);
      if (up == m_parentOf.end() || ensure(up->second, up->second->getMoves()) < 0)
        return -1;
      it = m_partOf.find(sep);
      if (it == m_partOf.end())
        return -1;
    }
    const int part = it->second;
    if (k < m_parts[size_t(part)].stepNode.size() && valid(m_parts[size_t(part)].stepNode[k]))
      return m_parts[size_t(part)].stepNode[k];
    if (k == 0)
      return -1;
    const int prev = ensure(sep, k - 1);
    if (prev < 0)
      return -1;
    addPathStep(prev, part, k);
    const int found = m_parts[size_t(part)].stepNode[k];
    return valid(found) ? found : -1;
  }

  void MovementTree::addPathStep(int prevId, int part, unsigned k) {
    /* The stored disassembly's move from state k-1 (node `prevId`) as the
     * analysator would have found it, without searching every move from
     * there: a burr's state can have ten thousand, and the player crosses
     * dozens of states. The parent stays not analyzed; Analyze adds the rest
     * and knows this one (endSearch). */
    const Part & p = m_parts[size_t(part)];
    const state_c * from = p.solution->getState(k - 1);
    const state_c * to = p.solution->getState(k);
    const disassemblerNodePtr before = m_nodes[size_t(prevId)].state;
    /* a turn as the analysator makes its node: its axis, inverse and the
     * path's sense in the direction, its pivot and group beside. A tree
     * that only slides does not follow one: the path stops there */
    const stateRotation_t * r = to->getRotation();
    if (r && !turns())
      return;
    const int dir = r ? int(disassemblerNode_c::ROTATION_DIR_BASE + 4 * r->axis + 2 * (r->inverse ? 1 : 0) + r->path.sense) : 0;
    const disassemblerNodePtr f = makeDisassemblerNode(unsigned(p.pieces.size()), before, dir, 0);
    uint32_t group = 0;
    for (unsigned i = 0; i < p.pieces.size(); i++) {
      const unsigned j = p.solutionIndex[i];
      if (to->pieceRemoved(j)) {
        const std::array<int, 3> v = removalDirection(*to, *from, j);
        f->setRemove(i, v[0], v[1], v[2]);
      } else
        f->set(i, before->getX(i) + to->getX(j) - from->getX(j), before->getY(i) + to->getY(j) - from->getY(j),
               before->getZ(i) + to->getZ(j) - from->getZ(j), to->hasTrans() ? to->getTrans(j) : before->getTrans(i));
      if (r && r->turns(j))
        group |= 1u << i;
    }
    if (r)
      f->setRotation(r->pivotU, r->pivotV, group);
    // a move already there, found by an Analyze; a loop to a state found off
    // the path first holds that state now
    for (int c : m_nodes[size_t(prevId)].children)
      if (const disassemblerNode_c * g = m_nodes[size_t(c)].found.get(); g && *g == *f) {
        if (m_nodes[size_t(c)].kind == MoveKind::Loop) {
          relink(c);
          sortChildren(prevId);
        }
        return;
      }
    const int c = addChild(prevId, f, r ? &r->path : nullptr);
    MoveNode & n = m_nodes[size_t(prevId)];
    n.children.push_back(c);
    noteRemoval(prevId);
    sortChildren(prevId);
  }

  int MovementTree::nodeForStep(int step) {
    if (step < 0 || step >= int(m_steps.size()))
      return -1;
    return ensure(m_steps[size_t(step)].first, m_steps[size_t(step)].second);
  }

  // --- showing it -------------------------------------------------------------------------------------

  void MovementTree::setExpanded(int id, bool open) {
    if (valid(id))
      m_nodes[size_t(id)].expanded = open;
  }

  void MovementTree::reveal(int id) {
    if (!valid(id))
      return;
    for (int p = m_nodes[size_t(id)].parent; p >= 0; p = m_nodes[size_t(p)].parent)
      m_nodes[size_t(p)].expanded = true;
  }

  MoveRows MovementTree::rows(void) const {
    MoveRows out;
    std::vector<MoveRow> & rows = out.m_rows;
    std::vector<int> & rowOf = out.m_rowOf;
    rowOf.assign(m_nodes.size(), -1);

    // the rows, depth first; a child a column right of its parent (a prune
    // leaves every row where it was)
    struct Item { int id, parent; };
    std::vector<Item> stack{ { root, -1 } };
    while (!stack.empty()) {
      const Item it = stack.back();
      stack.pop_back();
      const MoveNode & n = m_nodes[size_t(it.id)];
      const int row = int(rows.size());
      MoveRow r;
      r.id = it.id;
      r.parent = it.parent;
      if (it.parent >= 0) {
        MoveRow & p = rows[size_t(it.parent)];
        r.level = p.level + 1;
        r.column = p.column + 1;
        p.last = row;                            // the children come in order
      }
      r.hasChildren = !n.children.empty();
      r.expanded = n.expanded;
      r.onPath = n.onPath;
      rowOf[size_t(it.id)] = row;
      out.m_maxColumn = std::max(out.m_maxColumn, r.column);
      rows.push_back(r);
      if (!n.expanded)
        continue;
      for (auto c = n.children.rbegin(); c != n.children.rend(); ++c)
        if (valid(*c))
          stack.push_back({ *c, row });
    }

    // the loops' arrows: the shortest in the innermost lane, two arrows that
    // share a row never in one lane, at most maxLanes lanes. A loop that
    // finds no lane has no arrow here (crowded): the view draws the lit
    // one alone. A lane keeps its arrows' disjoint row spans by their first
    // row, so a span is placed in O(maxLanes log n).
    struct Span { int loop, from, lo, hi; };
    std::vector<Span> spans;
    for (size_t a = 0; a < rows.size(); a++) {
      const MoveNode & n = m_nodes[size_t(rows[a].id)];
      if (n.kind != MoveKind::Loop || !valid(n.loopTarget) || rowOf[size_t(n.loopTarget)] < 0)
        continue;
      const int b = rowOf[size_t(n.loopTarget)];
      spans.push_back({ rows[a].id, int(a), std::min(int(a), b), std::max(int(a), b) });
    }
    std::stable_sort(spans.begin(), spans.end(), [](const Span & x, const Span & y) { return x.hi - x.lo < y.hi - y.lo; });
    for (const Span & s : spans) {
      size_t k = 0;
      for (; k < out.m_lanes.size(); k++) {
        // the one span that could overlap: the last that starts at or before s.hi
        const auto next = out.m_lanes[k].upper_bound(s.hi);
        if (next == out.m_lanes[k].begin() || std::prev(next)->second.to < s.lo)
          break;
      }
      if (k == out.m_lanes.size()) {
        if (k >= size_t(maxLanes)) {
          out.m_crowded = true;
          continue;
        }
        out.m_lanes.emplace_back();
      }
      out.m_lanes[k].emplace(s.lo, MoveRows::Arrow{ s.hi, s.loop, s.from });
    }
    return out;
  }

  std::vector<MoveLine> MoveRows::lines(size_t row) const {
    /* the tree's lines: a trunk from each open node down to its last child,
     * an elbow into each child. So a row has its own trunk's start, its
     * parent's trunk with its elbow, and a piece of each trunk further out
     * that goes on below it */
    std::vector<MoveLine> out;
    const MoveRow & r = m_rows[row];
    if (r.last >= 0) {
      MoveLine own;
      own.column = r.column;
      // the path's child comes first
      own.bottom = r.onPath && m_rows[row + 1].onPath ? 2 : 1;
      out.push_back(own);
    }
    if (r.parent >= 0) {
      const MoveRow & p = m_rows[size_t(r.parent)];
      const bool path = p.onPath && r.onPath;
      MoveLine up;
      up.column = p.column;
      up.top = path && size_t(r.parent) + 1 == row ? 2 : 1;
      up.bottom = size_t(p.last) > row ? 1 : 0;
      up.elbowTo = r.column;
      up.elbowOnPath = path;
      out.push_back(up);
      for (int a = p.parent; a >= 0; a = m_rows[size_t(a)].parent)
        if (size_t(m_rows[size_t(a)].last) > row) {
          MoveLine trunk;
          trunk.column = m_rows[size_t(a)].column;
          trunk.top = trunk.bottom = 1;
          out.push_back(trunk);
        }
    }
    std::reverse(out.begin(), out.end());
    return out;
  }

  std::vector<MoveLoopLine> MoveRows::loops(size_t row) const {
    std::vector<MoveLoopLine> out;
    const int r = int(row);
    for (size_t k = 0; k < m_lanes.size(); k++) {
      const auto next = m_lanes[k].upper_bound(r);
      if (next == m_lanes[k].begin())
        continue;
      const auto & [first, a] = *std::prev(next);
      if (a.to < r)
        continue;
      MoveLoopLine l;
      l.lane = int(k);
      l.loop = a.loop;
      l.up = r > first;
      l.down = r < a.to;
      // the loop's row is one end, the state's the other
      l.arm = r == a.from ? 1 : r == first || r == a.to ? 2 : 0;
      out.push_back(l);
    }
    return out;
  }

  bool MovementTree::turns(void) const {
    return m_analysator->getRotationContext() != nullptr;
  }

  bool MovementTree::turnsSkipped(void) const {
    const rotationContext_c * rc = m_analysator->getRotationContext();
    return rc && rc->getSkipped() != 0;
  }

  void MovementTree::positions(int id, MovePositions & out) const {
    out.at.assign(m_pieceCount, {});
    out.turning.clear();
    out.turns.clear();
    if (!valid(id))
      return;
    const MoveNode & r = m_nodes[root];
    const std::vector<unsigned> & all = m_parts[0].pieces;
    // without turns every piece keeps the assembly's orientation
    const bool oriented = turns();
    for (unsigned i = 0; i < all.size(); i++)
      out.at[all[i]] = { float(r.state->getX(i)), float(r.state->getY(i)), float(r.state->getZ(i)), 1,
                         oriented ? int(r.state->getTrans(i)) : -1 };

    std::vector<int> path;
    for (int c = id; c >= 0; c = m_nodes[size_t(c)].parent)
      path.push_back(c);
    std::reverse(path.begin(), path.end());

    const float reach = float(m_reach);
    for (size_t k = 1; k < path.size(); k++) {
      const MoveNode & n = m_nodes[size_t(path[k])];
      switch (n.kind) {
        case MoveKind::Root:
        case MoveKind::Part:
          break;
        case MoveKind::Move:
        case MoveKind::Loop:
          for (size_t j = 0; j < n.pieces.size(); j++) {
            MovePositions::At & a = out.at[n.pieces[j]];
            a.x += float(n.shift[j][0]);
            a.y += float(n.shift[j][1]);
            a.z += float(n.shift[j][2]);
            if (j < n.trans.size())
              a.trans = n.trans[j];
          }
          break;
        case MoveKind::Removal: {
          for (size_t j = 0; j < n.pieces.size(); j++) {
            MovePositions::At & a = out.at[n.pieces[j]];
            a.x += reach * float(n.shift[j][0]);
            a.y += reach * float(n.shift[j][1]);
            a.z += reach * float(n.shift[j][2]);
          }
          if (k + 1 == path.size())
            break;
          // on into one part: the others go, the removed pieces come back to
          // where that part's states have them
          const int sub = n.part >= 0 ? n.part : m_nodes[size_t(path[k + 1])].part;
          if (sub < 0)
            break;
          const std::vector<unsigned> & keep = m_parts[size_t(sub)].pieces;
          for (unsigned p : m_parts[size_t(n.movePart)].pieces)
            if (!contains(keep, p))
              out.at[p].a = 0;
          for (size_t j = 0; j < n.pieces.size(); j++)
            if (contains(keep, n.pieces[j])) {
              MovePositions::At & a = out.at[n.pieces[j]];
              a.x -= reach * float(n.shift[j][0]);
              a.y -= reach * float(n.shift[j][1]);
              a.z -= reach * float(n.shift[j][2]);
            }
          break;
        }
      }
    }
  }

  void MovementTree::moveAt(int id, float t, MovePositions & out) const {
    positions(id, out);
    if (!valid(id) || t >= 1)
      return;
    const MoveNode & n = m_nodes[size_t(id)];
    if (n.parent < 0)
      return;
    if (!n.turn) {
      MovePositions from, to = out;
      positions(n.parent, from);
      MovePositions::blend(from, to, t, out);
      return;
    }

    /* In `id`'s frame (a removal before it may have brought its part back
     * in): the turning pieces back where they start, in the orientations
     * they start in, and turning along the path on top of that, as
     * disasmToMoves_c turns the player's pieces */
    const std::vector<unsigned> & pieces = m_parts[size_t(n.movePart)].pieces;
    const disassemblerNode_c & before = *m_nodes[size_t(n.parent)].state;
    for (size_t j = 0; j < n.pieces.size(); j++) {
      MovePositions::At & a = out.at[n.pieces[j]];
      a.x -= float(n.shift[j][0]);
      a.y -= float(n.shift[j][1]);
      a.z -= float(n.shift[j][2]);
      const auto i = std::find(pieces.begin(), pieces.end(), n.pieces[j]) - pieces.begin();
      a.trans = int(before.getTrans(unsigned(i)));
    }
    if (t <= 0)
      return;

    // where the parent's state is drawn: the same offset for all its pieces
    const MovePositions::At & first = out.at[pieces[0]];
    const float offset[3] = { first.x - float(before.getX(0)), first.y - float(before.getY(0)), first.z - float(before.getZ(0)) };
    const piecePositions_c::turn_t turn = rotationTurnAt(*n.turn, t, offset);
    out.turning.assign(m_pieceCount, 0);
    out.turns.assign(m_pieceCount, turn);
    for (unsigned p : n.pieces)
      out.turning[p] = 1;
  }

  double viewColumn(const std::vector<MoveRow> & rows, double top, double count) {
    if (rows.empty() || !(count > 0))
      return 0;
    // the view kept on the rows
    count = std::min(count, double(rows.size()));
    top = std::clamp(top, 0.0, double(rows.size()) - count);
    const double half = count / 2, under = double(rows.size()) - top - count;
    const double middle = top + half - std::max(0.0, half - top) + std::max(0.0, half - under);
    const size_t first = size_t(top);
    const size_t last = std::min(rows.size(), size_t(std::ceil(top + count)));
    /* how much a row counts: from the middle down to nothing just past the
     * edge, and by how much of it shows, or the view would jump as a row near
     * the list's end, where the middle is close to the edge, goes out of it */
    const auto weight = [&](size_t i) {
      const double shown = std::min(double(i) + 1, top + count) - std::max(double(i), top);
      return std::max(0.0, half + 0.5 - std::abs(double(i) + 0.5 - middle)) * std::max(0.0, shown);
    };

    std::vector<std::pair<int, double>> at;       // column, weight
    double all = 0;
    for (size_t i = first; i < last; i++) {
      at.emplace_back(rows[i].column, weight(i));
      all += at.back().second;
    }
    std::sort(at.begin(), at.end());
    int median = at.back().first;
    double below = 0;
    for (const auto & [column, w] : at)
      if ((below += w) >= all / 2) {
        median = column;
        break;
      }

    double sum = 0, weights = 0;
    for (const auto & [column, w] : at)
      if (std::abs(column - median) <= half + 1) {
        sum += column * w;
        weights += w;
      }
    return weights > 0 ? sum / weights : median;
  }
}
