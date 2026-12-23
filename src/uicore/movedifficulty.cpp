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
#include "movedifficulty.h"

#include "movementtree.h"

#include "../lib/bt_assert.h"
#include "../lib/disassemblernode.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace btui {

  namespace {

    /* how much more a move that gets nearer the way out is seen to be right
     * (B of the published model): far away the choice is all but blind */
    constexpr double kLean = 25;
    constexpr int kFar = std::numeric_limits<int>::max();
    constexpr int kFinds = 256;            // moves between looks at the time and Stop
    constexpr double kSettled = 0.01;      // a pass that changes the result by less is the last

    /* A reference to a node, given back with it */
    struct Release {
      void operator()(disassemblerNode_c * n) const {
        if (n && n->decRefCount())
          delete n;
      }
    };
    using NodeRef = std::unique_ptr<disassemblerNode_c, Release>;

    struct ByState {
      size_t operator()(const disassemblerNode_c * n) const { return n->hash(); }
      bool operator()(const disassemblerNode_c * a, const disassemblerNode_c * b) const { return *a == *b; }
    };

    /* the fewest moves from each state out, or to `goal`; kFar for none */
    std::vector<int> distances(const MoveGraph & g, int goal) {
      const int n = g.states();
      std::vector<int> d(size_t(n), kFar), queue;
      // the graph backwards, packed
      std::vector<int> begin(size_t(n) + 1, 0);
      for (int t : g.to)
        if (t >= 0 && t < n)
          begin[size_t(t) + 1]++;
      std::partial_sum(begin.begin(), begin.end(), begin.begin());
      std::vector<int> from(size_t(begin.back())), at = begin;
      for (int s = 0; s < n; s++)
        for (int i = g.choiceEnd[size_t(g.stateEnd[size_t(s)])]; i < g.choiceEnd[size_t(g.stateEnd[size_t(s) + 1])]; i++) {
          const int t = g.to[size_t(i)];
          if (t >= 0 && t < n)
            from[size_t(at[size_t(t)]++)] = s;
          else if (t == MoveGraph::kOut && goal == MoveGraph::kOut && d[size_t(s)] == kFar) {
            d[size_t(s)] = 1;
            queue.push_back(s);
          }
        }
      if (goal >= 0 && goal < n) {
        d[size_t(goal)] = 0;
        queue.push_back(goal);
      }
      for (size_t i = 0; i < queue.size(); i++) {
        const int t = queue[i];
        for (int k = begin[size_t(t)]; k < begin[size_t(t) + 1]; k++)
          if (const int s = from[size_t(k)]; d[size_t(s)] == kFar) {
            d[size_t(s)] = d[size_t(t)] + 1;
            queue.push_back(s);
          }
      }
      return d;
    }

    /* The walk's equations. After choice k someone is at state to[k], where
     * the choices are all but those that take k back (undo), each as likely
     * as its weight: x[k], the moves still to come, is
     * 1 + sum(weight * x) / sum(weight) there, and 0 when k is the way out. */
    struct Walk {
      std::vector<int> to;                     // by choice; kOut for out
      std::vector<double> weight, rest;        // rest: the sum of the weights at to[k], without undo[k]
      std::vector<int> begin;                  // state s has the choices begin[s] .. begin[s + 1] - 1
      std::vector<int> undoBegin, undo;
      mutable std::vector<double> sum;         // scratch, by state

      size_t size(void) const { return to.size(); }

      // the mean over the choices after k
      double after(size_t k, const std::vector<double> & x) const {
        double s = sum[size_t(to[k])];
        for (int i = undoBegin[k]; i < undoBegin[k + 1]; i++)
          s -= weight[size_t(undo[size_t(i)])] * x[size_t(undo[size_t(i)])];
        return s / rest[k];
      }
      void sums(const std::vector<double> & x) const {
        for (size_t s = 0; s + 1 < begin.size(); s++) {
          double t = 0;
          for (int k = begin[s]; k < begin[s + 1]; k++)
            t += weight[size_t(k)] * x[size_t(k)];
          sum[s] = t;
        }
      }
      // y = x - the mean of what comes after
      void apply(const std::vector<double> & x, std::vector<double> & y) const {
        sums(x);
        for (size_t k = 0; k < size(); k++)
          y[k] = to[k] < 0 ? x[k] : x[k] - after(k, x);
      }
      // what is left to explain of 1 a move; the largest of them
      double residual(const std::vector<double> & x, std::vector<double> & r) const {
        apply(x, r);
        double worst = 0;
        for (size_t k = 0; k < size(); k++) {
          r[k] = (to[k] < 0 ? 0 : 1) - r[k];
          worst = std::max(worst, std::abs(r[k]));
        }
        return std::isfinite(worst) ? worst : std::numeric_limits<double>::infinity();
      }
    };

    double dot(const std::vector<double> & a, const std::vector<double> & b) {
      double s = 0;
      for (size_t i = 0; i < a.size(); i++)
        s += a[i] * b[i];
      return s;
    }

    /* Solves the walk to a residual of kResidual a move. The equations'
     * inverse has no negative entries and its largest row sum is the largest
     * x, so that is the relative error too, against the largest x.
     *
     * BiCGSTAB: a burr's walk goes back and forth, and sweeping through the
     * equations took thousands of sweeps (29 s for Pelikan Burr's stage of
     * 3,000 states, 0.7 s so). It can break down; it is started again from
     * where it was best then, and sweeps take over when that does not help. */
    constexpr double kResidual = 1e-7;
    bool solve(const Walk & w, std::vector<double> & x, const std::function<bool()> & stop) {
      const size_t n = w.size();
      using Vector = std::vector<double>;
      x.assign(n, 0);
      Vector r(n), r0, p, q(n), s(n), t(n), y(n);
      double best = w.residual(x, r);
      for (int start = 0; start < 8 && best > kResidual; start++) {
        const double before = best;
        y = x;
        w.residual(y, r);
        r0 = r;
        p = r;
        double rho = dot(r0, r);
        for (int i = 0; i < 2000; i++) {
          if (stop && i % 16 == 0 && stop())
            return false;
          w.apply(p, q);
          const double down = dot(r0, q);
          if (down == 0 || !std::isfinite(down))
            break;
          const double alpha = rho / down;
          for (size_t k = 0; k < n; k++)
            s[k] = r[k] - alpha * q[k];
          w.apply(s, t);
          const double tt = dot(t, t);
          const double omega = tt > 0 ? dot(t, s) / tt : 0;
          double worst = 0;
          for (size_t k = 0; k < n; k++) {
            y[k] += alpha * p[k] + omega * s[k];
            r[k] = s[k] - omega * t[k];
            worst = std::max(worst, std::abs(r[k]));
          }
          if (!std::isfinite(worst))
            break;
          if (worst < best * 0.5 || worst <= kResidual * 0.5) {
            // r drifts from what y really leaves: looked at anew
            const double real = w.residual(y, t);
            if (real < best) {
              best = real;
              x = y;
            }
            if (best <= kResidual)
              return true;
            if (worst <= kResidual * 0.5)
              break;
          }
          const double next = dot(r0, r);
          if (omega == 0 || next == 0 || !std::isfinite(next))
            break;
          const double beta = next / rho * alpha / omega;
          rho = next;
          for (size_t k = 0; k < n; k++)
            p[k] = r[k] + beta * (p[k] - omega * q[k]);
        }
        if (best > before * 0.5)
          break;
      }
      // sweeps, each choice from the newest values: slow, but they get there
      for (int i = 0; best > kResidual && i < 1000000; i++) {
        if (stop && i % 16 == 0 && stop())
          return false;
        w.sums(x);
        for (size_t k = n; k-- > 0;)
          if (w.to[k] >= 0) {
            const size_t from = size_t(std::upper_bound(w.begin.begin(), w.begin.end(), int(k)) - w.begin.begin() - 1);
            const double v = 1 + w.after(k, x);
            w.sum[from] += w.weight[k] * (v - x[k]);
            x[k] = v;
          }
        if (i % 16 == 15)
          best = w.residual(x, r);
      }
      return true;
    }
  }

  void MoveGraph::addState(const std::vector<std::vector<int>> & choices) {
    for (const std::vector<int> & c : choices) {
      to.insert(to.end(), c.begin(), c.end());
      choiceEnd.push_back(int(to.size()));
    }
    stateEnd.push_back(int(choiceEnd.size()) - 1);
  }

  int farthestState(const MoveGraph & g) {
    if (g.states() == 0)
      return 0;
    std::vector<char> seen(size_t(g.states()), 0);
    std::vector<int> queue{ 0 };
    seen[0] = 1;
    for (size_t i = 0; i < queue.size(); i++) {
      const size_t s = size_t(queue[i]);
      for (int k = g.choiceEnd[size_t(g.stateEnd[s])]; k < g.choiceEnd[size_t(g.stateEnd[s + 1])]; k++)
        if (const int t = g.to[size_t(k)]; t >= 0 && t < g.states() && !std::exchange(seen[size_t(t)], 1))
          queue.push_back(t);
    }
    // the first of those as far away, so that the same graph has the same
    std::vector<int> far(size_t(g.states()), 0);
    int best = 0;
    std::fill(seen.begin(), seen.end(), 0);
    seen[0] = 1;
    for (int s : queue)
      for (int k = g.choiceEnd[size_t(g.stateEnd[size_t(s)])]; k < g.choiceEnd[size_t(g.stateEnd[size_t(s) + 1])]; k++)
        if (const int t = g.to[size_t(k)]; t >= 0 && t < g.states() && !std::exchange(seen[size_t(t)], 1)) {
          far[size_t(t)] = far[size_t(s)] + 1;
          if (far[size_t(t)] > far[size_t(best)])
            best = t;
        }
    return best;
  }

  std::optional<MoveWalk> walkGraph(const MoveGraph & g, int goal, const std::function<bool()> & stop) {
    if (g.states() == 0)
      return std::nullopt;
    const std::vector<int> d = distances(g, goal);
    if (d[0] == kFar || d[0] == 0)
      return std::nullopt;

    // the choices that count: those from which the way out is known
    Walk w;
    std::vector<int> of;                       // the graph's choice of each
    std::vector<int> next(size_t(g.states()), -1);   // the state the shortest way goes on to; kOut out
    w.begin.push_back(0);
    for (int s = 0; s < g.states(); s++) {
      if (s != goal && d[size_t(s)] != kFar) {
        int nearest = kFar;
        for (int c = g.stateEnd[size_t(s)]; c < g.stateEnd[size_t(s) + 1]; c++) {
          int best = kFar, to = MoveGraph::kOut;
          for (int i = g.choiceEnd[size_t(c)]; i < g.choiceEnd[size_t(c) + 1]; i++) {
            const int t = g.to[size_t(i)];
            const int far = t == MoveGraph::kOut ? (goal == MoveGraph::kOut ? 0 : kFar) : t < g.states() ? d[size_t(t)] : kFar;
            if (far < best) {
              best = far;
              to = t;
            }
          }
          if (best == kFar)
            continue;
          if (best < nearest) {
            nearest = best;
            next[size_t(s)] = to;
          }
          w.to.push_back(to == goal ? MoveGraph::kOut : to);
          w.weight.push_back(d[size_t(s)] + (best < d[size_t(s)] ? kLean : 0));
          of.push_back(c);
        }
      }
      w.begin.push_back(int(w.to.size()));
    }
    w.sum.assign(size_t(g.states()), 0);

    // what takes each choice back; at a dead end that is all there is
    std::vector<int> fromState(w.size());
    for (int s = 0; s < g.states(); s++)
      for (int k = w.begin[size_t(s)]; k < w.begin[size_t(s) + 1]; k++) {
        fromState[size_t(k)] = s;
        w.sum[size_t(s)] += w.weight[size_t(k)];
      }
    const std::vector<double> total = w.sum;
    w.undoBegin.push_back(0);
    w.rest.assign(w.size(), 1);
    for (size_t k = 0; k < w.size(); k++) {
      if (const int t = w.to[k]; t >= 0) {
        double back = 0;
        const size_t first = w.undo.size();
        for (int j = w.begin[size_t(t)]; j < w.begin[size_t(t) + 1]; j++) {
          const int c = of[size_t(j)];
          const auto b = g.to.begin() + g.choiceEnd[size_t(c)], e = g.to.begin() + g.choiceEnd[size_t(c) + 1];
          if (std::find(b, e, fromState[k]) != e) {
            w.undo.push_back(j);
            back += w.weight[size_t(j)];
          }
        }
        if (int(w.undo.size() - first) == w.begin[size_t(t) + 1] - w.begin[size_t(t)]) {
          w.undo.resize(first);
          back = 0;
        }
        w.rest[k] = total[size_t(t)] - back;
      }
      w.undoBegin.push_back(int(w.undo.size()));
    }

    std::vector<double> x;
    if (!solve(w, x, stop))
      return std::nullopt;

    MoveWalk r;
    r.moves = d[0];
    double sum = 0;
    for (int k = w.begin[0]; k < w.begin[1]; k++)
      sum += w.weight[size_t(k)] * x[size_t(k)];
    // never below the shortest way, whatever was rounded
    r.expected = std::max(double(r.moves), 1 + sum / total[0]);
    double choices = 0;
    for (int s = 0; s >= 0 && s != goal; s = next[size_t(s)]) {
      r.way.push_back(s);
      choices += w.begin[size_t(s) + 1] - w.begin[size_t(s)];
    }
    r.choices = choices / double(r.way.size());
    return r;
  }

  // --- a stage --------------------------------------------------------------------------------

  struct MoveDifficulty::Stage {
    int start = -1;                            // the tree's node it starts from
    std::vector<NodeRef> states;               // found so far, in the order they are searched; 0 the start
    std::unordered_map<const disassemblerNode_c *, int, ByState, ByState> index;
    size_t path = 0;                           // the first of them are the stored way's, one after the other
    int removal = -1;                          // the stored removal's node, -1 none
    MoveGraph graph;                           // of the states searched
    bool counts = true;                        // false: its pieces may stay together
    bool out = false;                          // a removal was found
    int rated = -1;                            // how many states were searched when `result` was found
    solutionDifficulty_t::stage_t result;
    bool nextKnown = false;                    // something comes out, and what is left is known
    std::vector<int> next;                     // the nodes the stages after it start from

    bool complete(void) const { return size_t(graph.states()) == states.size(); }
    /* where the stored way goes on from its state i; kFar for nowhere known */
    int after(size_t i) const {
      return i + 1 < path ? int(i) + 1 : i + 1 == path && removal >= 0 ? MoveGraph::kOut : kFar;
    }
    int indexOf(NodeRef n) {
      const auto it = index.find(n.get());
      if (it != index.end())
        return it->second;
      const int i = int(states.size());
      index.emplace(n.get(), i);
      states.push_back(std::move(n));
      return i;
    }
  };

  MoveDifficulty::MoveDifficulty(std::unique_ptr<MovementTree> tree) : m_tree(std::move(tree)) {}
  MoveDifficulty::~MoveDifficulty(void) = default;

  bool MoveDifficulty::halted(void) {
    if (m_halt == Halt::No && std::chrono::steady_clock::now() >= m_end) {
      Halt no = Halt::No;      // a Drop meanwhile stays
      m_halt.compare_exchange_strong(no, Halt::Finish);
    }
    return m_halt != Halt::No;
  }

  /* the tree's search under way to its end; false when halted meanwhile:
   * what it found is dropped, a planner cut short may be wrong */
  bool MoveDifficulty::search(void) {
    while (!halted())
      if (m_tree->searchStep(kFinds)) {
        if (halted())
          break;
        return true;
      }
    m_tree->dropSearch();
    return false;
  }

  void MoveDifficulty::open(Stage & s) {
    const auto ref = [&](int id) {
      disassemblerNode_c * n = m_tree->node(id).state;
      n->incRefCount();
      return NodeRef(n);
    };
    const int part = m_tree->node(s.start).part;
    s.indexOf(ref(s.start));
    // the stored way's states in this part, first: wrong ways near it matter most
    int last = -1;
    for (int id : m_path) {
      const MoveNode & n = m_tree->node(id);
      if (n.kind == MoveKind::Move && n.part == part) {
        s.indexOf(ref(id));
        last = id;
      } else if (n.kind == MoveKind::Removal && n.movePart == part)
        s.removal = id;
    }
    s.path = last >= 0 || s.removal >= 0 ? s.states.size() : 0;
    /* the stored disassembly takes the piece out but leaves this part whole:
     * its pieces may stay together (a problem's groups) */
    const MoveNode & n = m_tree->node(s.start);
    const int by = n.kind == MoveKind::Part ? n.parent : s.start;
    s.counts = !(m_wholePath && s.path == 0 && m_tree->node(by).kind == MoveKind::Removal && m_tree->node(by).onPath);
  }

  void MoveDifficulty::grow(Stage & s, int states) {
    const unsigned pieces = s.states[0]->getPiecenumber();
    while (!s.complete() && s.graph.states() < states) {
      const size_t at = size_t(s.graph.states());
      m_tree->beginProbe(s.start, s.states[at].get());
      if (!search())
        return;
      std::vector<NodeRef> found;
      for (disassemblerNode_c * n : m_tree->endProbe())
        found.emplace_back(n);
      /* Slides of the same pieces against the others the same way are one
       * choice, however far they go: a person sees one, not three. By each
       * piece's displacement against the first's, without the length. */
      std::map<std::vector<int>, std::vector<int>> choices;
      const disassemblerNode_c & before = *s.states[at];
      for (NodeRef & f : found) {
        std::vector<int> key;
        bool removal = false;
        for (unsigned i = 0; i < pieces; i++)
          removal = removal || f->is_piece_removed(i);
        if (removal) {
          key.push_back(1);
          for (unsigned i = 0; i < pieces; i++)
            if (f->is_piece_removed(i))
              key.insert(key.end(), { int(i), f->getX(i), f->getY(i), f->getZ(i) });
          s.out = true;
          choices[key].push_back(MoveGraph::kOut);
          continue;
        }
        const bool turn = f->isRotation();
        if (!turn) {
          key.push_back(0);
          const std::array<int, 3> d0 = { f->getX(0) - before.getX(0), f->getY(0) - before.getY(0), f->getZ(0) - before.getZ(0) };
          int length = 0;
          for (unsigned i = 1; i < pieces; i++)
            for (const int v : { f->getX(i) - before.getX(i) - d0[0], f->getY(i) - before.getY(i) - d0[1],
                                 f->getZ(i) - before.getZ(i) - d0[2] }) {
              key.push_back(v);
              length = std::gcd(length, std::abs(v));
            }
          if (length > 1)
            for (int & v : key)
              v /= length;
        }
        const int to = s.indexOf(std::move(f));
        if (turn)
          key = { 2, to };
        std::vector<int> & all = choices[key];
        if (std::find(all.begin(), all.end(), to) == all.end())
          all.push_back(to);
      }
      std::vector<std::vector<int>> list;
      for (auto & [k, c] : choices)
        list.push_back(std::move(c));
      /* the stored way's own move, when this search does not find it: a turn
       * of a disassembly found with a more thorough one */
      if (const int on = s.after(at); on != kFar) {
        bool known = false;
        for (const std::vector<int> & c : list)
          known = known || std::find(c.begin(), c.end(), on) != c.end();
        if (!known)
          list.push_back({ on });
      }
      s.graph.addState(list);
      m_positions++;
    }
  }

  void MoveDifficulty::rate(Stage & s) {
    if (s.rated == s.graph.states())
      return;
    /* the stored way's states the time left no search for have that way only */
    const bool chain = size_t(s.graph.states()) < s.path && s.removal >= 0;
    MoveGraph whole;
    if (chain) {
      whole = s.graph;
      for (size_t i = size_t(whole.states()); i < s.path; i++)
        whole.addState({ { s.after(i) } });
    }
    const MoveGraph & g = chain ? whole : s.graph;
    const bool out = s.out || s.removal >= 0;
    // the first rating is had whatever the time; a later one can wait for the next pass
    const auto stop = [&] { return dropped() || (s.rated >= 0 && halted()); };
    const int goal = out ? MoveGraph::kOut : farthestState(g);
    std::optional<MoveWalk> w;
    if (out || goal > 0) {
      w = walkGraph(g, goal, stop);
      if (stop())
        return;
    }
    s.rated = s.graph.states();
    s.out = out;
    s.result = {};
    s.result.positions = unsigned(s.graph.states());
    s.result.complete = s.complete();
    if (w) {
      s.result.moves = unsigned(w->moves);
      // as a file keeps it
      s.result.expected = std::max(double(w->moves), std::round(w->expected * 100) / 100);
      s.result.choices = std::round(w->choices * 100) / 100;
    }
    if (out && !s.nextKnown)
      findNext(s, w ? w->way : std::vector<int>{});
  }

  /* where the stages after this one start: below the stored removal, else
   * below the nearest one, which the tree is led to */
  void MoveDifficulty::findNext(Stage & s, const std::vector<int> & way) {
    int removal = s.removal;
    if (removal < 0) {
      int at = s.start;
      for (size_t i = 1; i <= way.size() && at >= 0; i++) {
        if (!m_tree->beginAnalyze(at) || !search())
          return;
        m_tree->endSearch();
        int to = -1;
        for (int c : m_tree->node(at).children) {
          const MoveNode & n = m_tree->node(c);
          if (i == way.size() ? n.kind == MoveKind::Removal
                              : n.kind != MoveKind::Removal && n.found && *n.found == *s.states[size_t(way[i])]) {
            to = n.kind == MoveKind::Loop ? n.loopTarget : c;
            break;
          }
        }
        at = to;
      }
      removal = at;
    }
    if (removal < 0)
      return;
    s.nextKnown = true;
    const MoveNode & r = m_tree->node(removal);
    if (r.done)
      return;
    if (r.part >= 0)
      s.next.push_back(removal);
    else
      for (int c : r.children)
        if (m_tree->node(c).kind == MoveKind::Part)
          s.next.push_back(c);
  }

  std::optional<solutionDifficulty_t> MoveDifficulty::run(std::chrono::milliseconds limit) {
    m_end = std::chrono::steady_clock::now() + limit;
    /* the stored way first, all of it: a search never finds one of its
     * states off it then (MovementTree::takeOver) */
    const int steps = m_tree->solutionMoves();
    for (int g = 1; g <= steps && !dropped(); g++) {
      const int id = m_tree->nodeForStep(g);
      if (id < 0)
        break;
      m_path.push_back(id);
    }
    m_wholePath = steps > 0 && int(m_path.size()) == steps;

    solutionDifficulty_t d;
    for (int pass = 0;; pass++) {
      const double before = pass > 0 ? d.feelsLike() : 0;
      d = {};
      d.apart = true;
      bool decided = true;                     // no stage might still find its way out
      d.turns = m_tree->turns();
      std::vector<int> todo{ MovementTree::root };
      while (!todo.empty()) {
        const int start = todo.back();
        todo.pop_back();
        std::unique_ptr<Stage> & s = m_stages[start];
        if (!s) {
          s = std::make_unique<Stage>();
          s->start = start;
          open(*s);
        }
        if (!s->counts)
          continue;
        grow(*s, pass == 0 ? kFirstPass : pass * kPass);
        rate(*s);
        if (dropped())
          return std::nullopt;
        d.stages.push_back(s->result);
        d.apart = d.apart && s->nextKnown;
        decided = decided && (s->nextKnown || s->complete());
        todo.insert(todo.end(), s->next.rbegin(), s->next.rend());
      }
      if (halted() || d.complete() || (pass > 0 && decided && std::abs(d.feelsLike() - before) <= kSettled * before))
        break;
    }
    if (dropped())
      return std::nullopt;
    return d;
  }

  namespace {
    bool harder(unsigned moves, double expected) {
      return solutionDifficulty_t::feelsLike(moves, expected) > 1.1 * moves;
    }
  }
  bool feelsHarder(const solutionDifficulty_t & d) { return harder(d.moves(), d.expected()); }
  bool feelsHarder(const solutionDifficulty_t::stage_t & s) { return harder(s.moves, s.expected); }
}
