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
#include "puzzledigest.h"

#include "drawcolours.h"
#include "problemlist.h"
#include "shapelist.h"

#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>

namespace btui {

  namespace {

    std::string num(long v) { return std::to_string(v); }

    /* "1 voxel", "3 voxels" */
    std::string counted(long n, const char * one, const char * many) {
      return num(n) + ' ' + (n == 1 ? one : many);
    }

    std::string quoted(const std::string & s) { return "“" + s + "”"; }

    std::string joined(const std::vector<std::string> & words, const char * by = ", ") {
      std::string out;
      for (const std::string & w : words)
        out += (out.empty() ? "" : by) + w;
      return out;
    }

    std::string gridText(const ShapeDigest & s) { return num(s.x) + "×" + num(s.y) + "×" + num(s.z); }

    std::string voxelsText(const ShapeDigest & s) {
      const unsigned int all = s.fixed + s.variable;
      std::string out = all == 0 ? "empty" : counted(all, "voxel", "voxels");
      if (s.variable > 0)
        out += " (" + num(s.fixed) + " fixed, " + num(s.variable) + " variable)";
      return out;
    }

    /* `was`: what it was before, when there is one: with the same cells they
     * are shared, and nothing is allocated (most shapes, at most edits) */
    ShapeDigest shapeDigest(const voxel_c & v, const ShapeDigest * was) {
      ShapeDigest s;
      s.name = v.getName();
      s.weight = v.getWeight();
      s.x = v.getX();
      s.y = v.getY();
      s.z = v.getZ();
      s.identity = &v;
      const unsigned int n = v.getXYZ();
      // an empty cell has no colour that shows
      const auto cell = [&v](unsigned int i) -> unsigned char {
        const voxel_type c = v.get(i);
        return (c & 3) == voxel_c::VX_EMPTY ? 0 : (unsigned char)(c);
      };
      if (was && was->cells && was->x == s.x && was->y == s.y && was->z == s.z) {
        const unsigned char * const before = was->cells->data();
        unsigned int i = 0;
        while (i < n && cell(i) == before[i])
          i++;
        if (i == n) {
          s.fixed = was->fixed;
          s.variable = was->variable;
          s.coloured = was->coloured;
          s.cells = was->cells;
          return s;
        }
      }
      auto cells = std::make_shared<std::vector<unsigned char>>(n);
      unsigned char * const to = cells->data();
      for (unsigned int i = 0; i < n; i++) {
        const unsigned char c = to[i] = cell(i);
        s.fixed += (c & 3) == voxel_c::VX_FILLED;
        s.variable += (c & 3) == voxel_c::VX_VARIABLE;
        s.coloured += c > 3;
      }
      s.cells = std::move(cells);
      return s;
    }

    ProblemDigest problemDigest(const problem_c & pr) {
      ProblemDigest d;
      d.name = pr.getName();
      if (pr.resultValid())
        d.result = pr.getResultId();
      for (unsigned int i = 0; i < pr.getNumberOfParts(); i++) {
        PartDigest part;
        part.shape = pr.getShapeIdOfPart(i);
        part.min = pr.getPartMinimum(i);
        part.max = pr.getPartMaximum(i);
        for (unsigned short g = 0; g < pr.getNumberOfPartGroups(i); g++)
          part.groups.emplace_back(pr.getPartGroupId(i, g), pr.getPartGroupCount(i, g));
        std::sort(part.groups.begin(), part.groups.end());
        d.parts.push_back(std::move(part));
      }
      std::sort(d.parts.begin(), d.parts.end(), [](const PartDigest & a, const PartDigest & b) { return a.shape < b.shape; });
      d.rules = pr.getColorConstraints();
      if (pr.maxHolesDefined())
        d.maxHoles = pr.getMaxHoles();
      d.rotations = pr.getRotations();
      if (const auto & m = pr.getRotationModel())
        d.model = { m->play, m->chamfer };
      d.solutions = pr.getNumberOfSavedSolutions();
      d.searched = pr.getSolveState() != SS_UNSOLVED;
      d.identity = &pr;
      return d;
    }

    /* Which of the things before is which after an edit: after's place for
     * each of before's, -1 for one that went. The object itself says it for
     * a direct edit; an undo puts copies in place (puzzleHistory_c::restore),
     * and there what is the same is, first where it stands. What is left of
     * equal numbers was changed in place; otherwise it came or went. */
    template <class T>
    std::vector<int> pairUp(const std::vector<T> & before, const std::vector<T> & after,
                            const std::function<bool(const T &, const T &)> & same) {
      const int nb = int(before.size()), na = int(after.size());
      std::vector<int> to(before.size(), -1);
      std::vector<bool> taken(after.size(), false);
      const auto pair = [&](int b, int a) {
        to[size_t(b)] = a;
        taken[size_t(a)] = true;
      };
      const auto each = [&](const auto & alike) {
        for (int b = 0; b < nb; b++)
          for (int a = 0; a < na && to[size_t(b)] < 0; a++)
            if (!taken[size_t(a)] && alike(b, a))
              pair(b, a);
      };
      const auto equal = [&](int b, int a) { return same(before[size_t(b)], after[size_t(a)]); };
      each([&](int b, int a) { return before[size_t(b)].identity == after[size_t(a)].identity; });
      for (int i = 0; i < std::min(nb, na) && equal(i, i); i++)
        if (to[size_t(i)] < 0 && !taken[size_t(i)])
          pair(i, i);
      for (int i = 1; i <= std::min(nb, na) && equal(nb - i, na - i); i++)
        if (to[size_t(nb - i)] < 0 && !taken[size_t(na - i)])
          pair(nb - i, na - i);
      each(equal);
      if (std::count(to.begin(), to.end(), -1) == std::count(taken.begin(), taken.end(), false))
        each([](int, int) { return true; });
      return to;
    }

    /* The things that moved among those that stayed: as few as put the rest
     * in order -- not every one a moved one passed. */
    std::vector<int> movedOnes(const std::vector<int> & to, int selected) {
      std::vector<int> kept;                       // before's indices, in order
      for (int b = 0; b < int(to.size()); b++)
        if (to[size_t(b)] >= 0)
          kept.push_back(b);
      const auto ascending = [&](int without) {
        int last = -1;
        for (int b : kept) {
          if (b == without)
            continue;
          if (to[size_t(b)] < last)
            return false;
          last = to[size_t(b)];
        }
        return true;
      };
      if (ascending(-1))
        return {};
      for (int b : kept)
        if (to[size_t(b)] == selected && ascending(b))
          return { b };
      // the longest run already in order stays (quadratic; shapes are few, a reorder is rare)
      std::vector<int> length(kept.size(), 1), prev(kept.size(), -1);
      size_t best = 0;
      for (size_t i = 0; i < kept.size(); i++) {
        for (size_t j = 0; j < i; j++)
          if (to[size_t(kept[j])] < to[size_t(kept[i])] && length[j] + 1 > length[i]) {
            length[i] = length[j] + 1;
            prev[i] = int(j);
          }
        if (length[i] > length[best])
          best = i;
      }
      std::vector<bool> stays(kept.size(), false);
      for (int i = int(best); i >= 0; i = prev[size_t(i)])
        stays[size_t(i)] = true;
      std::vector<int> moved;
      for (size_t i = 0; i < kept.size(); i++)
        if (!stays[i])
          moved.push_back(kept[i]);
      return moved;
    }

    std::string cellText(const std::array<unsigned int, 3> & c) {
      return "(" + num(c[0]) + ", " + num(c[1]) + ", " + num(c[2]) + ")";
    }

    /* the cells one change was made in: how many, the first of them, and
     * the box around all */
    struct Cells {
      static constexpr size_t inLine = 3, inDetails = 100;
      long n = 0;
      std::vector<std::array<unsigned int, 3>> first;
      std::array<unsigned int, 3> lo{}, hi{};

      void add(unsigned int x, unsigned int y, unsigned int z) {
        const std::array<unsigned int, 3> c{ x, y, z };
        if (n++ == 0)
          lo = hi = c;
        for (size_t i = 0; i < 3; i++) {
          lo[i] = std::min(lo[i], c[i]);
          hi[i] = std::max(hi[i], c[i]);
        }
        if (first.size() < inDetails)
          first.push_back(c);
      }
      std::string list(void) const {
        std::vector<std::string> words;
        for (const auto & c : first)
          words.push_back(cellText(c));
        return joined(words) + (size_t(n) > first.size() ? ", and " + num(n - long(first.size())) + " more" : "");
      }
      /* " at (2, 1, 0)"; of many the box they are in */
      std::string where(void) const {
        return size_t(n) <= inLine ? " at " + list() : " within " + cellText(lo) + " – " + cellText(hi);
      }
    };

    /* the cells of one change, all of them and by kind: state and colour, or
     * the colours before and after */
    struct CellKinds {
      static constexpr size_t inLine = 3;
      Cells all;
      std::map<std::pair<int, int>, Cells> kinds;
      void add(const std::pair<int, int> & kind, unsigned int x, unsigned int y, unsigned int z) {
        all.add(x, y, z);
        kinds[kind].add(x, y, z);
      }
    };

    /* what changed in a shape that stayed */
    struct ShapeChange {
      std::string text;              ///< "+3 fixed voxels (C1)"
      std::string where;             ///< " at (0, 1, 0), ..."; empty for what is no voxel's
      std::vector<LogDetail> parts;  ///< every cell, when `where` only says their box; by kind, when they are mixed
    };

    ShapeChange change(const std::string & text, const Cells & at) {
      ShapeChange c{ text, at.where(), {} };
      if (size_t(at.n) > Cells::inLine)
        c.parts.push_back({ text, at.list() });
      return c;
    }

    std::string changesText(const std::vector<ShapeChange> & changes, bool where) {
      std::vector<std::string> words;
      for (const ShapeChange & c : changes)
        words.push_back(where ? c.text + c.where : c.text);
      return joined(words);
    }

    /* one phrase a change */
    std::vector<ShapeChange> shapeChanges(const ShapeDigest & a, const ShapeDigest & b) {
      std::vector<ShapeChange> out;
      const auto say = [&out](const std::string & text) { out.push_back({ text, {}, {} }); };
      if (a.name != b.name)
        say(b.name.empty() ? "name " + quoted(a.name) + " removed"
            : a.name.empty() ? "named " + quoted(b.name)
                             : "renamed " + quoted(a.name) + " → " + quoted(b.name));
      if (a.weight != b.weight)
        say("weight " + num(a.weight) + " → " + num(b.weight));
      const bool grid = a.x != b.x || a.y != b.y || a.z != b.z;
      if (grid)
        say("grid " + gridText(a) + " → " + gridText(b));
      if (a.sameCells(b))
        return out;

      /* cell by cell, a grid that grew or shrank with its corner kept (the
       * steppers): what lies outside one of the two is empty there */
      CellKinds added, removed, recoloured;
      Cells toVariable, toFixed;
      const auto cell = [](const ShapeDigest & s, unsigned int x, unsigned int y, unsigned int z) -> unsigned char {
        return x < s.x && y < s.y && z < s.z ? (*s.cells)[size_t(x) + size_t(s.x) * (y + size_t(s.y) * z)] : 0;
      };
      const unsigned int mx = std::max(a.x, b.x), my = std::max(a.y, b.y), mz = std::max(a.z, b.z);
      for (unsigned int z = 0; z < mz; z++)
        for (unsigned int y = 0; y < my; y++) {
          // most rows are as they were
          if (!grid) {
            const auto row = std::ptrdiff_t(size_t(mx) * (y + size_t(my) * z));
            if (std::equal(a.cells->begin() + row, a.cells->begin() + row + mx, b.cells->begin() + row))
              continue;
          }
          for (unsigned int x = 0; x < mx; x++) {
            const unsigned char p = cell(a, x, y, z), q = cell(b, x, y, z);
            if (p == q)
              continue;
            const int ps = p & 3, qs = q & 3;
            if (ps == voxel_c::VX_EMPTY)
              added.add({ qs, q >> 2 }, x, y, z);
            else if (qs == voxel_c::VX_EMPTY)
              removed.add({ ps, p >> 2 }, x, y, z);
            else {
              if (ps != qs)
                (qs == voxel_c::VX_VARIABLE ? toVariable : toFixed).add(x, y, z);
              if (p >> 2 != q >> 2)
                recoloured.add({ p >> 2, q >> 2 }, x, y, z);
            }
          }
        }
      if (added.all.n > 0 && removed.all.n > 0 && a.fixed == b.fixed && a.variable == b.variable && a.coloured == b.coloured) {
        // as many as before, elsewhere: a transform, not painting
        say("its " + counted(b.fixed + b.variable, "voxel", "voxels") + " moved or turned");
        return out;
      }
      // "+1 fixed voxel (C1)": what it is, by state and colour
      const auto voxels = [](const char * sign) {
        return [sign](long n, const std::pair<int, int> & kind) {
          return sign + num(n) + (kind.first == voxel_c::VX_VARIABLE ? " variable" : " fixed") + (n == 1 ? " voxel (" : " voxels (") +
                 colourName(kind.second) + ")";
        };
      };
      const auto sayKinds = [&](const CellKinds & k, const std::string & all, const auto & text) {
        if (k.all.n == 0)
          return;
        std::vector<ShapeChange> each;
        for (const auto & [kind, cells] : k.kinds)
          each.push_back(change(text(cells.n, kind), cells));
        if (each.size() <= CellKinds::inLine) {
          out.insert(out.end(), each.begin(), each.end());
          return;
        }
        // a mixture: in one, its kinds in the details
        ShapeChange c = change(all, k.all);
        c.parts.clear();
        for (const ShapeChange & e : each)
          c.parts.push_back({ e.text, e.parts.empty() ? e.where.substr(e.where.find('(')) : e.parts.front().value });
        out.push_back(std::move(c));
      };
      sayKinds(added, "+" + counted(added.all.n, "voxel", "voxels"), voxels("+"));
      sayKinds(removed, "−" + counted(removed.all.n, "voxel", "voxels"), voxels("−"));
      if (toVariable.n > 0)
        out.push_back(change(num(toVariable.n) + " made variable", toVariable));
      if (toFixed.n > 0)
        out.push_back(change(num(toFixed.n) + " made fixed", toFixed));
      sayKinds(recoloured, num(recoloured.all.n) + " recoloured", [](long n, const std::pair<int, int> & kind) {
        return num(n) + " recoloured " + colourName(kind.first) + " → " + colourName(kind.second);
      });
      return out;
    }

    std::string rangeText(const PartDigest & p) {
      return p.min == p.max ? num(p.max) : num(p.min) + "–" + num(p.max);
    }

    std::string groupsText(const PartDigest & p) {
      std::vector<std::string> out;
      for (const auto & [group, count] : p.groups)
        out.push_back("group " + num(group) + " × " + num(count));
      return out.empty() ? "none" : joined(out);
    }

    std::string modelText(const ProblemDigest & p) {
      return p.model ? shortNumber(p.model->first) + " / " + shortNumber(p.model->second) : "default";
    }

    // a rule as problem_c::allowPlacement stores it
    std::string ruleText(uint32_t rule) {
      return colourName(int(rule >> 16) + 1) + " in " + colourName(int(rule & 0xFFFF) + 1);
    }

    /* what changed in a problem that stayed; a's shapes in b's numbers */
    std::vector<std::string> problemChanges(const ProblemDigest & a, const ProblemDigest & b,
                                            const std::vector<ShapeDigest> & shapes) {
      std::vector<std::string> out;
      const auto shape = [&](unsigned int s) { return shapeTitle(int(s), s < shapes.size() ? shapes[s].name : std::string()); };
      if (a.name != b.name)
        out.push_back(b.name.empty() ? "name " + quoted(a.name) + " removed"
                      : a.name.empty() ? "named " + quoted(b.name)
                                       : "renamed " + quoted(a.name) + " → " + quoted(b.name));
      if (a.result != b.result)
        out.push_back("result " + (a.result ? shapeId(int(*a.result)) : "none") + " → " +
                      (b.result ? shape(*b.result) : "none"));
      // both ascend by shape
      size_t i = 0, j = 0;
      while (i < a.parts.size() || j < b.parts.size()) {
        const PartDigest * p = i < a.parts.size() ? &a.parts[i] : nullptr;
        const PartDigest * q = j < b.parts.size() ? &b.parts[j] : nullptr;
        if (p && q && p->shape == q->shape) {
          if (p->min != q->min || p->max != q->max)
            out.push_back(shape(q->shape) + " × " + rangeText(*p) + " → " + rangeText(*q));
          if (p->groups != q->groups)
            out.push_back(shape(q->shape) + " groups " + groupsText(*p) + " → " + groupsText(*q));
          i++;
          j++;
        } else if (!q || (p && p->shape < q->shape)) {
          out.push_back(shape(p->shape) + " no longer a piece (was × " + rangeText(*p) + ")");
          i++;
        } else {
          out.push_back(shape(q->shape) + " added as a piece, × " + rangeText(*q) +
                        (q->groups.empty() ? std::string() : ", groups " + groupsText(*q)));
          j++;
        }
      }
      for (uint32_t r : b.rules)
        if (!a.rules.count(r))
          out.push_back("allowed " + ruleText(r));
      for (uint32_t r : a.rules)
        if (!b.rules.count(r))
          out.push_back("no longer allowed " + ruleText(r));
      if (a.maxHoles != b.maxHoles)
        out.push_back("most holes " + (a.maxHoles ? num(*a.maxHoles) : "no limit") + " → " +
                      (b.maxHoles ? num(*b.maxHoles) : "no limit"));
      if (a.rotations != b.rotations)
        out.push_back(b.rotations ? "pieces may rotate" : "pieces no longer rotate");
      if (a.model != b.model)
        out.push_back("play / bevel " + modelText(a) + " → " + modelText(b));
      return out;
    }

    /* "S4", or "S4–S9" for a run, else "S1, S4, S7", cut short when long */
    std::string idList(const std::vector<int> & at, std::string (*id)(int)) {
      if (at.size() > 2 && at.back() - at.front() == int(at.size()) - 1)
        return id(at.front()) + "–" + id(at.back());
      std::vector<std::string> ids;
      for (size_t i = 0; i < at.size() && i < 6; i++)
        ids.push_back(id(at[i]));
      return joined(ids) + (at.size() > 6 ? ", …" : "");
    }

    /* the colours a removal or an addition put between others: the ids after
     * them move (puzzle_c::removeColor), which recolours nothing */
    struct ColourShift {
      size_t at = 0;                 ///< the first colour that came or went
      long by = 0;                   ///< how many came (went: negative)
      unsigned int operator()(unsigned int id) const {
        if (by == 0 || id <= at)     // ids count from 1, 0 is no colour
          return id;
        if (by < 0 && id <= at + size_t(-by))
          return 0;
        return unsigned(long(id) + by);
      }
    };

    ColourShift shiftOf(const std::vector<uint32_t> & a, const std::vector<uint32_t> & b) {
      ColourShift s;
      s.by = long(b.size()) - long(a.size());
      while (s.at < std::min(a.size(), b.size()) && a[s.at] == b[s.at])
        s.at++;
      return s;
    }

    void renumber(ShapeDigest & s, const ColourShift & shift) {
      if (s.coloured == 0)
        return;
      auto cells = std::make_shared<std::vector<unsigned char>>(*s.cells);
      s.coloured = 0;
      for (unsigned char & c : *cells) {
        const unsigned int colour = shift(c >> 2);
        c = (unsigned char)((c & 3) | colour << 2);
        s.coloured += colour != 0;
      }
      s.cells = std::move(cells);
    }

    void renumber(std::set<uint32_t> & rules, const ColourShift & shift) {
      std::set<uint32_t> out;
      for (uint32_t r : rules) {
        const unsigned int piece = shift((r >> 16) + 1), result = shift((r & 0xFFFF) + 1);
        if (piece != 0 && result != 0)
          out.insert((piece - 1) << 16 | (result - 1));
      }
      rules = std::move(out);
    }

    std::string first(const PuzzleDiff & d, const std::string & text) { return d.headline.empty() ? text : d.headline; }
  }

  // --- the digest --------------------------------------------------------------

  bool ShapeDigest::sameCells(const ShapeDigest & o) const {
    return x == o.x && y == o.y && z == o.z && (cells == o.cells || (cells && o.cells && *cells == *o.cells));
  }

  bool ShapeDigest::operator==(const ShapeDigest & o) const {
    return name == o.name && weight == o.weight && sameCells(o);
  }

  bool ProblemDigest::operator==(const ProblemDigest & o) const {
    return name == o.name && result == o.result && parts == o.parts && rules == o.rules && maxHoles == o.maxHoles &&
           rotations == o.rotations && model == o.model;
  }

  PuzzleDigest digestOf(const puzzle_c & p, const PuzzleDigest * was, int shape) {
    PuzzleDigest d;
    const unsigned int n = p.getNumberOfShapes();
    const bool reuse = was && shape >= 0 && was->shapes.size() == n;
    d.shapes.reserve(n);
    for (unsigned int i = 0; i < n; i++) {
      if (reuse && int(i) != shape && was->shapes[i].identity == p.getShape(i)) {
        d.shapes.push_back(was->shapes[i]);
        d.shapes.back().name = p.getShape(i)->getName();
        d.shapes.back().weight = p.getShape(i)->getWeight();
      } else {
        // an undo's copies, the other shapes of a structure edit: the same cells once
        d.shapes.push_back(shapeDigest(*p.getShape(i), was && i < was->shapes.size() ? &was->shapes[i] : nullptr));
      }
    }
    for (unsigned int i = 0; i < p.colorNumber(); i++) {
      unsigned char r, g, b;
      p.getColor(i, &r, &g, &b);
      d.colours.push_back(uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16);
    }
    refreshProblems(d, p);
    return d;
  }

  void refreshProblems(PuzzleDigest & d, const puzzle_c & p) {
    d.problems.clear();
    for (unsigned int i = 0; i < p.getNumberOfProblems(); i++)
      d.problems.push_back(problemDigest(*p.getProblem(i)));
  }

  // --- the words ----------------------------------------------------------------

  std::string shapeTitle(int position, const std::string & name) {
    return name.empty() ? shapeId(position) : shapeId(position) + " " + quoted(name);
  }

  std::string problemTitle(int position, const std::string & name) {
    return name.empty() ? problemId(position) : problemId(position) + " " + quoted(name);
  }

  std::string colourHex(uint32_t c) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c & 0xFF, c >> 8 & 0xFF, c >> 16 & 0xFF);
    return buf;
  }

  std::string shortNumber(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s = buf;
    // the decimal point is the locale's (a comma)
    std::replace(s.begin(), s.end(), ',', '.');
    s.erase(s.find_last_not_of('0') + 1);
    if (!s.empty() && s.back() == '.')
      s.pop_back();
    return s;
  }

  PuzzleDiff diffOf(const PuzzleDigest & old, const PuzzleDigest & after, int selected) {
    PuzzleDiff d;
    PuzzleDigest before = old;                // the cells are shared, not copied
    const ColourShift shift = shiftOf(before.colours, after.colours);
    if (shift.by != 0) {
      for (ShapeDigest & s : before.shapes)
        renumber(s, shift);
      for (ProblemDigest & p : before.problems)
        renumber(p.rules, shift);
    }
    const auto say = [&d](const std::string & name, const std::string & value) { d.details.push_back({ name, value }); };

    // --- shapes ---
    const std::vector<int> to = pairUp<ShapeDigest>(before.shapes, after.shapes,
                                                    [](const ShapeDigest & a, const ShapeDigest & b) { return a == b; });
    std::vector<int> gone, came, changed;
    std::vector<bool> known(after.shapes.size(), false);
    for (int b = 0; b < int(to.size()); b++) {
      if (to[size_t(b)] < 0)
        gone.push_back(b);
      else
        known[size_t(to[size_t(b)])] = true;
    }
    for (int a = 0; a < int(known.size()); a++)
      if (!known[size_t(a)])
        came.push_back(a);

    for (int a : came) {
      const ShapeDigest & s = after.shapes[size_t(a)];
      std::string from;
      // a shape already there with the same voxels: what it was copied from
      for (size_t b = 0; b < to.size() && from.empty(); b++)
        if (to[b] >= 0 && s.fixed + s.variable > 0 && after.shapes[size_t(to[b])].sameCells(s))
          from = ", a copy of " + shapeId(to[b]);
      say("Added", shapeTitle(a, s.name) + ": " + gridText(s) + ", " + voxelsText(s) + from);
      if (came.size() == 1)
        d.headline = "Shape " + shapeTitle(a, s.name) + " added" + from;
    }
    if (came.size() > 1)
      d.headline = num(long(came.size())) + " shapes added: " + idList(came, shapeId);
    for (int b : gone) {
      const ShapeDigest & s = before.shapes[size_t(b)];
      say("Deleted", shapeTitle(b, s.name) + ": " + gridText(s) + ", " + voxelsText(s));
      if (gone.size() == 1)
        d.headline = first(d, "Shape " + shapeTitle(b, s.name) + " deleted");
    }
    if (gone.size() > 1)
      d.headline = first(d, num(long(gone.size())) + " shapes deleted: " + idList(gone, shapeId));
    for (int b : movedOnes(to, selected)) {
      const std::string text = shapeTitle(b, before.shapes[size_t(b)].name) + " moved to " + shapeId(to[size_t(b)]);
      say("Moved", text);
      d.headline = first(d, "Shape " + text);
    }
    std::string words, plain;
    // the same words for every shape: Apply to all shapes; or the same but for where
    bool alike = true, alikeButWhere = true;
    for (int b = 0; b < int(to.size()); b++) {
      if (to[size_t(b)] < 0)
        continue;
      const int a = to[size_t(b)];
      const std::vector<ShapeChange> what = shapeChanges(before.shapes[size_t(b)], after.shapes[size_t(a)]);
      if (what.empty())
        continue;
      const std::string w = changesText(what, true), p = changesText(what, false);
      alike = alike && (changed.empty() || w == words);
      alikeButWhere = alikeButWhere && (changed.empty() || p == plain);
      words = w;
      plain = p;
      changed.push_back(a);
      say(shapeTitle(a, after.shapes[size_t(a)].name), w);
      for (const ShapeChange & c : what)
        for (const LogDetail & part : c.parts)
          say(shapeId(a) + ": " + part.name, part.value);
    }
    if (changed.size() == 1)
      d.headline = first(d, shapeTitle(changed.front(), after.shapes[size_t(changed.front())].name) + ": " + words);
    else if (changed.size() > 1)
      d.headline = first(d, num(long(changed.size())) + " shapes changed (" + idList(changed, shapeId) + ")" +
                              (alike ? ": " + words : alikeButWhere ? ": " + plain : std::string()));

    // --- colours: removed or added one at a time, else changed in place ---
    if (before.colours != after.colours) {
      const auto & a = before.colours;
      const auto & b = after.colours;
      std::string text;
      if (a.size() == b.size()) {
        for (size_t i = 0; i < a.size(); i++)
          if (a[i] != b[i])
            text += (text.empty() ? "" : ", ") + ("Colour " + colourName(int(i) + 1) + " " + colourHex(a[i]) + " → " + colourHex(b[i]));
      } else {
        const bool more = shift.by > 0;
        const auto & many = more ? b : a;
        for (size_t k = shift.at; k < shift.at + size_t(std::abs(shift.by)); k++)
          text += (text.empty() ? "" : ", ") + ("Colour " + colourName(int(k) + 1) + " " + colourHex(many[k]) + (more ? " added" : " deleted"));
      }
      say("Colours", text);
      // a colour's removal recolours shapes, an Add colour writes rules: the colour is what was done
      d.headline = a.size() != b.size() ? text : first(d, text);
    }
    d.entities = !d.headline.empty();

    // --- problems ---
    std::vector<ProblemDigest> was = before.problems;
    std::vector<std::vector<std::string>> without(was.size());     // what a deleted shape was in each
    for (size_t i = 0; i < was.size(); i++) {
      ProblemDigest & p = was[i];
      // the shapes by their numbers now: a deleted shape renumbers the others, which is no change of theirs
      const auto now = [&](unsigned int s) { return s < to.size() ? to[s] : -1; };
      if (p.result) {
        const int s = now(*p.result);
        if (s < 0)
          without[i].push_back("lost its result " + shapeId(int(*p.result)));
        p.result = s < 0 ? std::nullopt : std::optional<unsigned int>(unsigned(s));
      }
      std::vector<PartDigest> parts;
      for (PartDigest & part : p.parts)
        if (const int s = now(part.shape); s >= 0) {
          part.shape = unsigned(s);
          parts.push_back(std::move(part));
        } else
          without[i].push_back("lost its piece " + shapeId(int(part.shape)) + " × " + rangeText(part));
      std::sort(parts.begin(), parts.end(), [](const PartDigest & x, const PartDigest & y) { return x.shape < y.shape; });
      p.parts = std::move(parts);
    }
    const std::vector<int> pto = pairUp<ProblemDigest>(was, after.problems,
                                                       [](const ProblemDigest & a, const ProblemDigest & b) { return a == b; });
    std::vector<bool> pknown(after.problems.size(), false);
    std::string pline;
    const auto pfirst = [&pline](const std::string & text) {
      if (pline.empty())
        pline = text;
    };
    const auto solutionsText = [](unsigned int n) { return n == 0 ? std::string() : ", " + counted(n, "solution", "solutions"); };
    for (int a : pto)
      if (a >= 0)
        pknown[size_t(a)] = true;
    for (int a = 0; a < int(pknown.size()); a++)
      if (!pknown[size_t(a)]) {
        const ProblemDigest & p = after.problems[size_t(a)];
        say("Added", problemTitle(a, p.name) + ": " + counted(long(p.parts.size()), "piece shape", "piece shapes") +
                       (p.result ? ", result " + shapeId(int(*p.result)) : ", no result") + solutionsText(p.solutions));
        pfirst("Problem " + problemTitle(a, p.name) + " added");
        d.solutionsBack += p.solutions;
      }
    for (int b = 0; b < int(pto.size()); b++)
      if (pto[size_t(b)] < 0) {
        const ProblemDigest & p = before.problems[size_t(b)];
        say("Deleted", problemTitle(b, p.name) + ": " + counted(long(p.parts.size()), "piece shape", "piece shapes") + solutionsText(p.solutions));
        pfirst("Problem " + problemTitle(b, p.name) + " deleted");
        d.solutionsLost += p.solutions;
      }
    for (int b : movedOnes(pto, selected)) {
      const std::string text = problemTitle(b, was[size_t(b)].name) + " moved to " + problemId(pto[size_t(b)]);
      say("Moved", text);
      pfirst("Problem " + text);
    }
    for (int b = 0; b < int(pto.size()); b++) {
      if (pto[size_t(b)] < 0)
        continue;
      const int a = pto[size_t(b)];
      const ProblemDigest & p = was[size_t(b)];
      const ProblemDigest & q = after.problems[size_t(a)];
      const std::string title = problemTitle(a, q.name);
      const std::vector<std::string> what = problemChanges(p, q, after.shapes);
      for (const std::string & w : without[size_t(b)])
        say(title, w);
      for (const std::string & w : what)
        say(title, w);
      if (!what.empty())
        pfirst(title + ": " + (what.size() > 3 ? joined({ what[0], what[1], num(long(what.size()) - 2) + " more changes" }) : joined(what)));
      if (p.solutions > q.solutions) {
        d.solutionsLost += p.solutions - q.solutions;
        say(title, counted(p.solutions - q.solutions, "solution", "solutions") + " removed, no longer valid");
      } else if (p.solutions < q.solutions) {
        d.solutionsBack += q.solutions - p.solutions;
        say(title, counted(q.solutions - p.solutions, "solution", "solutions") + " brought back");
      } else if (p.searched && !q.searched)
        say(title, "search state dropped");
    }
    d.problems = !pline.empty();
    d.headline = first(d, pline);
    return d;
  }
}
