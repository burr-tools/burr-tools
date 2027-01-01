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
#include "puzzlescene.h"

#include "palette.h"

#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include <algorithm>
#include <limits>
#include <cmath>
#include <map>

namespace btui {

  namespace {

    constexpr int kColumns = 5;           // C18: a row holds five of the largest pieces
    constexpr float kSlot = 1.2f;         // an object's slot: its width over the object's diameter
    constexpr float kRunMin = 0.65f;      // a run spans this much of a large slot at least: room for its name
    /* between rows and between the zones, of the largest radius: the
     * objects' own room; the text's is in dp (PuzzleLayout) */
    constexpr float kRowGap = 0.25f;
    constexpr float kStackGap = 0.1f;     // between stacks, of a diameter; their names' room is in dp (stackTextDp)
    constexpr float kZoneGap = 0.25f;

    /* a shape's mesh around its own centre */
    struct Prepared {
      ShapeMesh mesh;
      float radius = 0.5f;
    };

    Prepared prepare(const voxel_c & shape, int index, const MeshOptions & options) {
      MeshOptions o = options;
      o.piece = o.shapeColours.of(index);
      Prepared out;
      out.mesh = buildShapeMesh(shape, o);
      if (out.mesh.empty())
        return out;
      const Vec3 centre = (out.mesh.boundsMin + out.mesh.boundsMax) * 0.5f;
      out.radius = std::max(0.5f, length(out.mesh.boundsMax - out.mesh.boundsMin) * 0.5f);
      for (auto * list : { &out.mesh.opaque, &out.mesh.translucent })
        for (MeshVertex & v : *list) {
          v.pos[0] -= centre.x;
          v.pos[1] -= centre.y;
          v.pos[2] -= centre.z;
        }
      for (LineSeg & s : out.mesh.edges) {
        s.a = s.a - centre;
        s.b = s.b - centre;
      }
      return out;
    }

    std::uint8_t faded(std::uint8_t a, float alpha) {
      return std::uint8_t(float(a) * alpha + 0.5f);
    }

    /* `alpha` below 1 makes another piece step back, its faces then among
     * the translucent ones */
    void place(ShapeMesh & dst, const ShapeMesh & src, const SceneObject & o, float alpha) {
      for (const auto * list : { &src.opaque, &src.translucent })
        for (MeshVertex v : *list) {
          if (o.shade < 1) {
            v.color.r = std::uint8_t(float(v.color.r) * o.shade + 0.5f);
            v.color.g = std::uint8_t(float(v.color.g) * o.shade + 0.5f);
            v.color.b = std::uint8_t(float(v.color.b) * o.shade + 0.5f);
          }
          v.cell[0] = o.anchor.x;
          v.cell[1] = o.anchor.y;
          v.cell[2] = o.anchor.z;
          v.shift[0] = o.shift[0];
          v.shift[1] = o.shift[1];
          // an optional copy is drawn as the others (product decision
          // 2026-11-14, not C18's translucent dashed copy): its run's name says it
          if (alpha < 1) {
            v.color.a = faded(v.color.a, alpha);
            dst.translucent.push_back(v);
          } else
            (list == &src.translucent ? dst.translucent : dst.opaque).push_back(v);
        }
      for (LineSeg s : src.edges) {
        s.color.a = faded(s.color.a, alpha);
        s.offset = o.anchor;
        s.shift[0] = o.shift[0];
        s.shift[1] = o.shift[1];
        dst.edges.push_back(s);
      }
    }

    /* A stack grid of `columns` columns as buildPuzzleScene lays it out:
     * its size in the scene's units, and the dp its text adds around it
     * (the same sums as there) */
    struct GridFit {
      float width = 0, height = 0;
      float reserveWidth = 0, reserveHeight = 0;
    };

    GridFit gridFit(const StackGrid & g, const PuzzleLayout & l, int columns) {
      GridFit f;
      const int n = int(g.halfHeight.size());
      const int c = std::clamp(columns, 1, std::max(1, n));
      const int rows = (n + c - 1) / c;
      const bool goal = g.goalWidth > 0;
      f.width = std::max(float(std::min(c, n)) * g.column, g.goalWidth);
      f.height = g.goalHeight - g.rowGap / 2;
      float across = 0;
      for (int r = 0; r < rows; r++) {
        float half = 0.5f, dp = 0;
        for (int i = r * c; i < std::min(n, (r + 1) * c); i++) {
          half = std::max(half, g.halfHeight[size_t(i)]);
          dp += std::max(0.0f, l.stackTextDp)
                + (i > r * c && g.group[size_t(i)] != g.group[size_t(i - 1)] ? l.groupGapDp : 0.0f);
        }
        f.height += 2 * half + g.rowGap;
        across = std::max(across, dp);
      }
      const float between = l.captionDp + l.padDp / 2 + l.zoneGapDp + l.headingDp;
      f.reserveWidth = 2 * l.padDp + across;
      f.reserveHeight = l.topInsetDp + l.headingDp + (goal && rows > 0 ? between : 0.0f) + float(std::max(0, rows - 1)) * (l.stackNameDp + l.rowGapDp)
                        + l.stackNameDp + l.padDp / 2;
      return f;
    }
  }

  int stackColumns(const PuzzleScene & scene, float viewWidthDp, float viewHeightDp) {
    const int n = int(scene.grid.halfHeight.size());
    if (n == 0)
      return 0;
    if (viewWidthDp <= 0 || viewHeightDp <= 0)
      return int(std::ceil(std::sqrt(double(n))));
    // the scale the camera frames the grid at (Camera::fitDistance: the
    // view less the text, never less than a quarter of it), in dp a unit
    int best = 1;
    float bestScale = -1;
    for (int c = 1; c <= n; c++) {
      const GridFit f = gridFit(scene.grid, scene.layout, c);
      const float across = std::max(0.25f * viewWidthDp, viewWidthDp - f.reserveWidth);
      const float down = std::max(0.25f * viewHeightDp, viewHeightDp - f.reserveHeight);
      const float scale = std::min(across / f.width, down / f.height);
      if (scale > bestScale * 1.0001f) {
        best = c;
        bestScale = scale;
      }
    }
    return best;
  }

  PuzzleScene buildPuzzleScene(const puzzle_c & p, int problem, int selected, const MeshOptions & options,
                               const PuzzleLayout & layout) {
    PuzzleScene scene;
    scene.layout = layout;
    const std::vector<GoalSlot> goal = goalSlots(p, problem);
    if (problem < 0 || unsigned(problem) >= p.getNumberOfProblems())
      return scene;

    std::map<int, Prepared> shapes;
    const auto prepared = [&](int s) -> const Prepared & {
      auto at = shapes.find(s);
      if (at == shapes.end())
        at = shapes.emplace(s, prepare(*p.getShape(unsigned(s)), s, options)).first;
      return at->second;
    };

    // zone 1: the goal
    std::vector<SceneObject> top;
    for (const GoalSlot & slot : goal)
      if (slot.shape >= 0) {
        SceneObject o;
        o.role = SceneRole::Goal;
        o.goal = slot.role;
        o.shape = slot.shape;
        o.radius = prepared(slot.shape).radius;
        top.push_back(o);
      }

    const auto vertices = [&](int s) {
      const ShapeMesh & m = prepared(s).mesh;
      return m.opaque.size() + m.translucent.size();
    };
    size_t drawn = 0;
    for (const SceneObject & o : top)
      drawn += vertices(o.shape);

    // zone 2: the pieces, a group's members together
    struct Entry { int shape; PieceCount count; int group; };
    std::map<int, int> lowest;
    for (const Group & g : problemGroups(p, problem))
      for (const GroupMember & m : g.members)
        if (m.count > 0) {
          auto [at, added] = lowest.emplace(m.shape, g.id);
          if (!added)
            at->second = std::min(at->second, g.id);
        }
    std::vector<Entry> entries;
    for (int s = 0; s < int(p.getNumberOfShapes()); s++) {
      const PieceCount c = pieceCount(p, problem, s);
      if (c.max <= 0)
        continue;
      const auto g = lowest.find(s);
      entries.push_back({ s, c, g == lowest.end() ? 0 : g->second });
      scene.shapes++;
      scene.copies += c.max;
      scene.optional += c.max - c.min;
      if (s == selected)
        scene.emphasis = true;
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry & a, const Entry & b) {
      const auto key = [](const Entry & e) { return e.group > 0 ? e.group : std::numeric_limits<int>::max(); };
      return key(a) < key(b);
    });

    float pieceRadius = 0.5f;
    for (const Entry & e : entries)
      pieceRadius = std::max(pieceRadius, prepared(e.shape).radius);
    const float big = 2 * pieceRadius * kSlot;
    float maxWidth = kColumns * big;
    const float runMin = kRunMin * big;
    constexpr float slack = 1e-4f;

    /* each slot as wide as its own shape needs, so that small pieces pack
     * close; a run goes to the next row whole when it fits there but not in
     * what is left of this one */
    std::vector<SceneObject> pieces;
    std::vector<int> rowOf;
    std::vector<float> lift;      // a stacked copy's rise above its row's line
    float x = 0;
    int row = 0;
    const bool stack = scene.copies > layout.threshold;
    // a stack's steps, of its shape's diameter: as many as it has copies, up
    // to `steps` of them; more copies share that spread
    const auto spread = [&](int copies) { return float(std::min(copies - 1, layout.steps)); };
    const auto per = [&](int copies) { return copies > 1 ? spread(copies) / float(copies - 1) : 0.0f; };
    float widest = 0;             // a stack's column: the widest stack's
    if (stack && !entries.empty()) {
      // the stacks in a grid of equal columns, as many as give them the most room in the view
      StackGrid & g = scene.grid;
      for (const Entry & e : entries) {
        const float r = prepared(e.shape).radius, d = 2 * r;
        widest = std::max({ widest, d * (kSlot + kStackGap) + spread(e.count.max) * layout.step * d, runMin });
        g.halfHeight.push_back(r + spread(e.count.max) / 2 * layout.rise * d);
        g.group.push_back(e.group);
      }
      g.column = widest;
      g.rowGap = kRowGap * pieceRadius;
      if (!top.empty()) {
        float topRadius = 0.5f;
        for (const SceneObject & o : top)
          topRadius = std::max(topRadius, o.radius);
        g.goalWidth = float(top.size()) * 2 * topRadius * kSlot;
        g.goalHeight = 2 * topRadius + kZoneGap * std::max(topRadius, pieceRadius);
      }
      scene.columns = layout.columns > 0 ? std::min(layout.columns, int(entries.size()))
                                         : stackColumns(scene, layout.viewWidthDp, layout.viewHeightDp);
      maxWidth = float(scene.columns) * widest;
    }
    for (const Entry & e : entries) {
      const int n = e.count.max;
      const float w = 2 * prepared(e.shape).radius * kSlot;
      if (stack) {
        /* one stack per shape: copy k a step to the right, a diameter
         * further back (the stack centred in depth, so that it turns in
         * the camera's sphere), never closer than its own size to the copy
         * before: whatever way they turn, the copy in front stays in front */
        const float r = prepared(e.shape).radius, d = 2 * r;
        const float step = per(n) * layout.step * d, rise = per(n) * layout.rise * d, shade = per(n) * layout.shade;
        const float stackWidth = widest;
        if (x > 0 && x + stackWidth > maxWidth + slack) {
          row++;
          x = 0;
        }
        SceneRun run;
        run.shape = e.shape;
        run.first = int(pieces.size());
        run.row = row;
        run.group = e.group;
        run.stacked = true;
        run.slotLeft = x;
        run.slotRight = x + stackWidth;
        const float left = x + (stackWidth - w - spread(n) * layout.step * d) / 2;
        for (int k = 0; k < n; k++) {
          if (int(pieces.size()) >= maxSceneObjects || drawn + vertices(e.shape) > maxSceneVertices) {
            scene.hidden += n - k;
            break;
          }
          drawn += vertices(e.shape);
          SceneObject o;
          o.shape = e.shape;
          o.copy = k;
          o.copies = n;
          o.optional = k >= e.count.min;
          o.run = int(scene.runs.size());
          o.radius = r;
          o.shade = 1 - float(k) * shade;
          o.anchor = Vec3{ left + w / 2 + float(k) * step, 0, (float(n - 1) / 2 - float(k)) * d * 1.01f };
          run.count++;
          pieces.push_back(o);
          rowOf.push_back(row);
          lift.push_back((float(k) - float(n - 1) / 2) * rise);
        }
        if (run.count > 0)
          scene.runs.push_back(run);
        x += stackWidth;
        continue;
      }
      if (x > 0 && x + std::min(std::max(float(n) * w, runMin), maxWidth) > maxWidth + slack) {
        row++;
        x = 0;
      }
      int run = -1;
      for (int k = 0; k < n; k++) {
        if (int(pieces.size()) >= maxSceneObjects || drawn + vertices(e.shape) > maxSceneVertices) {
          scene.hidden += n - k;
          break;
        }
        if (x > 0 && x + w > maxWidth + slack) {
          row++;
          x = 0;
          run = -1;
        }
        if (run < 0) {
          SceneRun r;
          r.shape = e.shape;
          r.first = int(pieces.size());
          r.row = row;
          r.continued = k > 0;
          r.group = e.group;
          scene.runs.push_back(r);
          run = int(scene.runs.size()) - 1;
        }
        drawn += vertices(e.shape);
        SceneObject o;
        o.shape = e.shape;
        o.copy = k;
        o.copies = n;
        o.optional = k >= e.count.min;
        o.run = run;
        o.radius = prepared(e.shape).radius;
        o.anchor = Vec3{ x + w / 2, 0, 0 };
        x += w;
        scene.runs[size_t(run)].count++;
        pieces.push_back(o);
        rowOf.push_back(row);
        lift.push_back(0);
      }
      // a short run is widened, its copies centred in it, to make room for its name
      if (run >= 0) {
        const SceneRun & r = scene.runs[size_t(run)];
        const float width = float(r.count) * w;
        if (width < runMin) {
          for (int i = r.first; i < r.first + r.count; i++)
            pieces[size_t(i)].anchor.x += (runMin - width) / 2;
          x += runMin - width;
        }
      }
    }

    // rows top down, each as tall as its largest piece (a stack with its rise); the goal above them
    const float rowGap = kRowGap;
    const int rows = pieces.empty() ? 0 : rowOf.back() + 1;
    std::vector<float> rowRadius(size_t(rows), 0.5f);
    float width = 0;
    for (size_t i = 0; i < pieces.size(); i++) {
      const size_t r = size_t(rowOf[i]);
      rowRadius[r] = std::max(rowRadius[r], pieces[i].radius + std::abs(lift[i]));
      width = std::max(width, pieces[i].anchor.x + pieces[i].radius * kSlot);
    }
    for (const SceneRun & r : scene.runs)
      if (r.stacked)
        width = std::max(width, r.slotRight);
    float topRadius = 0.5f;
    for (const SceneObject & o : top)
      topRadius = std::max(topRadius, o.radius);
    const float unit = std::max(topRadius, pieceRadius);

    float y = 0;
    if (!top.empty()) {
      const float pitch = 2 * topRadius * kSlot;
      for (size_t i = 0; i < top.size(); i++)
        top[i].anchor = Vec3{ (float(i) - float(top.size() - 1) / 2) * pitch, -topRadius, 0 };
      y = -2 * topRadius - (rows > 0 ? kZoneGap * unit : 0.0f);
    }
    std::vector<float> rowY(static_cast<size_t>(rows));
    for (int r = 0; r < rows; r++) {
      rowY[size_t(r)] = y - rowRadius[size_t(r)];
      y -= 2 * rowRadius[size_t(r)] + rowGap * pieceRadius;
    }
    // the last row's names below it
    const float height = -(rows > 0 ? y + rowGap * pieceRadius / 2 : y);

    // rows start at the left, the block of them centred; the whole centred on the origin
    for (size_t i = 0; i < pieces.size(); i++) {
      pieces[i].anchor.x -= width / 2;
      pieces[i].anchor.y = rowY[size_t(rowOf[i])] + lift[i];
    }
    for (SceneRun & r : scene.runs) {
      r.slotLeft -= width / 2;
      r.slotRight -= width / 2;
    }
    if (!top.empty())
      width = std::max(width, float(top.size()) * 2 * topRadius * kSlot);
    for (SceneObject & o : top)
      o.anchor.y += height / 2;
    for (SceneObject & o : pieces)
      o.anchor.y += height / 2;
    /* The camera frames what the view shows, across it: a stack's depth
     * only orders its copies, the shaders draw a copy further back as at
     * the target's depth, so it costs no room on the view (PR 213 review: 25
     * copies made the framing sphere a dozen diameters deep). The depth goes
     * to the clip planes only. */
    scene.radius = std::max({ 0.5f, width / 2, height / 2 });
    scene.halfWidth = std::max(0.5f, width / 2);
    scene.halfHeight = std::max(0.5f, height / 2);
    scene.reach = scene.radius;
    for (const SceneObject & o : pieces)
      scene.reach = std::max(scene.reach, std::abs(o.anchor.z) + o.radius);

    /* the text's room, in dp: down the view, the goal's names and the
     * pieces' heading between the zones, each row's names under it; across
     * it, a gap between two groups' outlines side by side. Centred, so the
     * camera frames the scene in what is left around it. */
    {
      const PuzzleLayout & l = layout;
      const float nameRoom = stack ? l.stackNameDp : l.nameDp;
      const float between = l.captionDp + l.padDp / 2 + l.zoneGapDp + l.headingDp;
      const float perRow = nameRoom + l.rowGapDp;
      const float inner = (!top.empty() && rows > 0 ? between : 0.0f) + float(std::max(0, rows - 1)) * perRow;
      const float above = std::max(0.0f, l.topInsetDp) + l.headingDp;
      const float below = (rows > 0 ? nameRoom : l.captionDp) + l.padDp / 2;
      const float first = (above - below - inner) / 2;
      for (SceneObject & o : top)
        o.shift[1] = first;
      const float firstRow = first + (top.empty() ? 0.0f : between);
      /* across: runs in the order laid out, row by row; a stack's column
       * its text's width wider, its copies in the middle of that */
      const float column = stack ? std::max(0.0f, l.stackTextDp) : 0.0f;
      std::vector<float> across(scene.runs.size(), 0.0f);
      float widest = 0;
      for (size_t i = 0; i < scene.runs.size(); i++) {
        float at = column / 2;
        if (i > 0 && scene.runs[i].row == scene.runs[i - 1].row)
          at = across[i - 1] + column + (scene.runs[i].group != scene.runs[i - 1].group ? l.groupGapDp : 0.0f);
        across[i] = at;
        widest = std::max(widest, at + column / 2);
      }
      for (size_t i = 0; i < scene.runs.size(); i++) {
        SceneRun & r = scene.runs[i];
        r.columnDp = column;
        r.shift[0] = across[i] - widest / 2;
        r.shift[1] = firstRow + float(r.row) * perRow;
        for (int k = r.first; k < r.first + r.count; k++) {
          pieces[size_t(k)].shift[0] = r.shift[0];
          pieces[size_t(k)].shift[1] = r.shift[1];
        }
      }
      scene.reserveWidth = 2 * l.padDp + widest;
      scene.reserveHeight = above + inner + below;
    }

    for (SceneRun & r : scene.runs)
      r.first += int(top.size());
    scene.objects = std::move(top);
    scene.objects.insert(scene.objects.end(), pieces.begin(), pieces.end());
    size_t opaque = 0, translucent = 0, edges = 0;
    for (const SceneObject & o : scene.objects) {
      const ShapeMesh & m = prepared(o.shape).mesh;
      opaque += m.opaque.size();
      translucent += m.translucent.size();
      edges += m.edges.size();
    }
    scene.mesh.opaque.reserve(opaque);
    scene.mesh.translucent.reserve(translucent);
    scene.mesh.edges.reserve(edges);
    for (const SceneObject & o : scene.objects) {
      const bool piece = o.role == SceneRole::Piece;
      const bool mine = piece && scene.emphasis && o.shape == selected;
      // the selected piece keeps its size, so a selection moves nothing: its
      // frame (drawn by the view) marks it, the others step back
      place(scene.mesh, prepared(o.shape).mesh, o, piece && scene.emphasis && !mine ? othersAlpha : 1.0f);
    }
    scene.mesh.boundsMin = Vec3{ -scene.radius, -scene.radius, -scene.reach };
    scene.mesh.boundsMax = Vec3{ scene.radius, scene.radius, scene.reach };
    return scene;
  }
}
