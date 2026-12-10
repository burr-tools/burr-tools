/* The cylindrical grid (src/lib/cylindergrid.h, design/2026-11-19-ng-merge-plan.md,
 * 5.9): its turns and symmetry groups, and the assembler on it, against brute
 * force and against a real puzzle. */
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/cylindergrid.h"
#include "lib/cylindermesh.h"
#include "lib/disasmtomoves.h"
#include "lib/disassembler_0.h"
#include "lib/disassemblernode.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/io/xmpuzzle_v3.h"
#include "lib/io/xmpuzzle_v3_bridge.h"
#include "lib/movementanalysator.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "lib/solver/shape.h"
#include "lib/symmetries_cylinder.h"
#include "lib/voxel.h"
#include "halfedge/halfedge.h"
#include "halfedge/polyhedron.h"
#include "halfedge/volume.h"
#include "test_helpers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

cylinderGrid_t cylinder(unsigned int sectors, unsigned int rings) {
  cylinderGrid_t g;
  g.sectors = sectors;
  g.radii.clear();
  for (unsigned int r = 0; r <= rings; r++) g.radii.push_back(1.0 + r);
  return g;
}

using cell_t = std::array<int, 3>;     // sector, ring, layer
using cells_t = std::set<cell_t>;

cells_t cellsOf(const voxel_c & v) {
  cells_t r;
  for (unsigned int i = 0; i < v.getXYZ(); i++)
    if (!v.isEmpty(i)) {
      unsigned int x, y, z;
      v.indexToXYZ(i, &x, &y, &z);
      r.insert({ (int)x, (int)y, (int)z });
    }
  return r;
}

/* the turn of a set of cells, written down once more without the grid's code */
cells_t turned(const cells_t & c, int N, int turn) {
  const int a = turn % N, quarter = turn / N;
  cells_t r;
  for (const auto & [s, ring, z] : c)
    r.insert({ ((quarter == 1 || quarter == 2 ? a - s : a + s) + 2 * N) % N, ring, quarter == 1 || quarter == 3 ? -z : z });
  return r;
}

/* moved along the axis so that it starts at the layer */
cells_t atLayer(const cells_t & c, int layer) {
  int low = 1000;
  for (const auto & e : c) low = std::min(low, e[2]);
  cells_t r;
  for (const auto & [s, ring, z] : c) r.insert({ s, ring, z - low + layer });
  return r;
}

unsigned int addShape(puzzle_c & p, const cells_t & cells, int layers, voxel_type state = voxel_c::VX_FILLED) {
  const unsigned int id = p.addShape(1, 1, layers);
  for (const auto & [s, ring, z] : cells) p.getShape(id)->set(s, ring, z, state);
  return id;
}

/* an assembly as the cells of its pieces, whichever piece each is */
using assemblyCells_t = std::set<cells_t>;

struct found_s {
  std::set<assemblyCells_t> assemblies;
  size_t count = 0;
};

found_s assemble(const problem_c & problem, bool complete = false) {
  const auto spec = makeSolverSpec(problem);
  assembler_1_c assm(spec, bttest::settings());
  REQUIRE(assm.createMatrix(complete) == assembler_c::ERR_NONE);
  found_s res;
  assm.assemble([&](std::unique_ptr<assembly_c> a) -> bool {
    assemblyCells_t cells;
    for (const auto & v : a->createPieceSpaces(*spec)) cells.insert(cellsOf(*v));
    res.assemblies.insert(std::move(cells));
    res.count++;
    return true;
  });
  return res;
}

} // namespace

TEST_CASE("cylinder: parameters that describe no grid are refused", "[cylinder]") {
  CHECK(cylinderGrid_t{}.problem() == nullptr);
  CHECK(cylinder(96, 16).problem() == nullptr);
  CHECK(cylinder(1, 1).problem() != nullptr);
  CHECK(cylinder(97, 1).problem() != nullptr);
  CHECK(cylinder(6, 0).problem() != nullptr);
  CHECK(cylinder(6, 17).problem() != nullptr);
  cylinderGrid_t g;
  g.radii = { 1, 3, 2 };
  CHECK(g.problem() != nullptr);
  g.radii = { -1, 1 };
  CHECK(g.problem() != nullptr);
  g.radii = { 0, std::nan("") };
  CHECK(g.problem() != nullptr);
  CHECK_THROWS(gridType_c(g));
  // the squares of the sweeps stay exact enough, and no ring is a sliver
  g.radii = { 0, 1e4 };
  CHECK(g.problem() == nullptr);
  g.radii = { 0, 1e4 + 1 };
  CHECK(g.problem() != nullptr);
  g.radii = { 0, 1, 1 + 1e-5 };
  CHECK(g.problem() == nullptr);
  g.radii = { 0, 1, 1 + 1e-7 };
  CHECK(g.problem() != nullptr);
  g.radii = { 0, 1e-3 };
  CHECK(g.problem() == nullptr);
  g.radii = { 0, 1e-200, 2e-200 };
  CHECK(g.problem() != nullptr);
  g.radii = { 0, 1e160, 2e160 };
  CHECK(g.problem() != nullptr);
}

TEST_CASE("cylinder: only v3 files hold one, with its parameters, layers and colours", "[cylinder][v3]") {
  cylinderGrid_t g;
  g.sectors = 7;
  g.radii = { 0, 1.1, 2.7 };
  puzzle_c puz(new gridType_c(g));
  puz.addColor(10, 20, 30);
  const unsigned int id = puz.addShape(1, 1, 5);
  puz.getShape(id)->set(6, 1, 2, voxel_c::VX_FILLED | (1 << 2));
  puz.getShape(id)->set(0, 0, 1, voxel_c::VX_VARIABLE);
  puz.addShape(1, 1, 3);

  std::ostringstream v2;
  CHECK_THROWS(puz.save(v2, puzzleSaveFormat_e::V2));
  std::stringstream file;
  puz.save(file);
  const auto back = puzzle_c::load(file);
  REQUIRE(back->getGridType()->getType() == gridType_c::GT_CYLINDER);
  CHECK(back->getGridType()->cylinder() == g);
  REQUIRE(back->getNumberOfShapes() == 2);
  for (unsigned int i = 0; i < 2; i++) {
    REQUIRE(back->getShape(i)->getZ() == puz.getShape(i)->getZ());
    for (unsigned int c = 0; c < puz.getShape(i)->getXYZ(); c++)
      CHECK(back->getShape(i)->get(c) == puz.getShape(i)->get(c));
  }
}

TEST_CASE("cylinder: files that break the rules are refused", "[cylinder][v3]") {
  const std::string good = R"(<burrtools version="3"><grid id="cylinder" sectors="7" radii="0 1 2"/>
    <shapes><shape id="s1"><workspace n="0 -2 0" size="7 2 1"/><cell n="0 -2 0" k="1"/><cell n="0 -1 0" k="1"/></shape></shapes>
    <problems><problem id="prob1"><parts><part id="p1" shape="s1" count="2"/></parts><results version="3">
      <solveStatus state="solved" assemblies="1" solutions="1" elapsedSeconds="0"/><solutions><solution><assembly>
        <place id="p1.1" part="p1" rot="id" t="6 4 0"/><place id="p1.2" part="p1" rot="flip" t="2 1 0"/></assembly>
      <disassembly><stage pieces="p1.1 p1.2"><slide pieces="p1.2" dn="-3 0 0"/><slide pieces="p1.2" dn="0 2 0"/>
        <exit pieces="p1.2" outward="1"/></stage></disassembly>
    </solution></solutions></results></problem></problems></burrtools>)";

  const v3::Document d = v3::read(good);
  CHECK(v3::write(v3::read(v3::write(d))) == v3::write(d));
  // the shape starts at a negative layer; its placements are where they were
  const auto puz = v3::fromV3(d);
  const solution_c & sol = *puz->getProblem(0)->getSavedSolution(0);
  const auto spaces = sol.getAssembly()->createPieceSpaces(*makeSolverSpec(*puz->getProblem(0)));
  REQUIRE(spaces.size() == 2);
  CHECK(cellsOf(*spaces[0]) == cells_t{ { 6, 1, 2 }, { 6, 1, 3 } });
  CHECK(cellsOf(*spaces[1]) == cells_t{ { 2, 1, 2 }, { 2, 1, 3 } });
  REQUIRE(sol.getDisassembly());
  const state_c & last = *sol.getDisassembly()->getState(3);
  CHECK(cylinderGrid_t::exitOfState(last.getY(1)) == 1);
  // and its disassembly goes back as it came, also a <step> of two groups,
  // which the disassembler does not make
  auto disassembly = [](const v3::Document & doc) {
    const std::string x = v3::write(doc);
    const size_t from = x.find("<disassembly>"), to = x.find("</disassembly>");
    return from == std::string::npos || to == std::string::npos ? std::string() : x.substr(from, to - from);
  };
  CHECK(disassembly(v3::toV3(*puz)) == disassembly(d));
  std::string step = good;
  const std::string first = "<slide pieces=\"p1.2\" dn=\"-3 0 0\"/>";
  step.replace(step.find(first), first.size(),
               "<step><slide pieces=\"p1.2\" dn=\"-3 0 0\"/><slide pieces=\"p1.1\" dn=\"1 0 0\"/></step>");
  const v3::Document sd = v3::read(step);
  REQUIRE(disassembly(sd).find("<step>") != std::string::npos);
  CHECK(disassembly(v3::toV3(*v3::fromV3(sd))) == disassembly(sd));

  const std::pair<std::string, std::string> edits[] = {
    { "id=\"cylinder\" sectors=\"7\" radii=\"0 1 2\"", "id=\"cylinder\"" },
    { "id=\"cylinder\" sectors=\"7\" radii=\"0 1 2\"", "id=\"bricks\" sectors=\"7\"" },
    { "sectors=\"7\"", "sectors=\"1\"" },
    { "radii=\"0 1 2\"", "radii=\"0 2 2\"" },
    { "radii=\"0 1 2\"", "radii=\"-1 1 2\"" },
    { "radii=\"0 1 2\"", "radii=\"1\"" },
    { "n=\"0 -2 0\"", "n=\"7 -2 0\"" },
    { "n=\"0 -2 0\"", "n=\"0 -2 1\"" },
    { "k=\"1\"", "k=\"2\"" },
    { "size=\"7 2 1\"", "size=\"6 2 1\"" },     // a workspace of whole rings only
    { "size=\"7 2 1\"", "size=\"7 2 2\"" },
    { "n=\"0 -2 0\" size", "n=\"1 -2 0\" size" },
    { "rot=\"flip\"", "rot=\"z90\"" },
    { "t=\"2 1 0\"", "t=\"-5 1 0\"" },
    { "dn=\"-3 0 0\"", "dn=\"-7 0 0\"" },
    { "dn=\"-3 0 0\"", "dn=\"-3 1 0\"" },
    { "dn=\"-3 0 0\"", "dn=\"0 0 1\"" },
    { "outward=\"1\"", "outward=\"14\"" },
    { "outward=\"1\"", "outward=\"-1\"" },
    { "outward=\"1\"", "outward=\"1.5\"" },
    { "outward=\"1\"", "angle=\"25.714285714285715\"" },
    { "outward=\"1\"", "dn=\"1 0 0\"" },
    { "outward=\"1\"", "outward=\"0\" dn=\"0 1 0\"" },
  };
  for (const auto & [from, to] : edits) {
    INFO(from << " -> " << to);
    std::string bad = good;
    REQUIRE(bad.find(from) != std::string::npos);
    bad.replace(bad.find(from), from.size(), to);
    CHECK_THROWS_AS(v3::read(bad), v3::FormatError);
  }
  // in the format, but more than this program has
  std::string large = good;
  large.replace(large.find("sectors=\"7\""), 11, "sectors=\"700\"");
  CHECK_THROWS_AS(v3::fromV3(v3::read(large)), v3::FormatError);
}

TEST_CASE("cylinder: turns of cells, spaces and points in space agree", "[cylinder]") {
  std::mt19937 rng(1);
  for (unsigned int N : { 2, 3, 6, 7 }) {
    const gridType_c gt(cylinder(N, 2));
    const auto * sym = gt.getSymmetries();
    const unsigned int turns = sym->getNumTransformationsMirror();
    REQUIRE(turns == 4 * N);
    REQUIRE(sym->getNumTransformations() == 2 * N);

    std::unique_ptr<voxel_c> v(gt.getVoxel(1, 1, 4, 0));
    REQUIRE(v->getX() == N);
    REQUIRE(v->getY() == 2);
    for (int i = 0; i < 5; i++) v->set(rng() % v->getXYZ(), voxel_c::VX_FILLED);
    const cells_t orig = cellsOf(*v);

    // the middle of a cell in space
    auto middle = [&](const cell_t & c) {
      const double w = 2 * std::numbers::pi / N * (c[0] + 0.5), r = 1.5 + c[1];
      return std::array<double, 3>{ r * std::cos(w), r * std::sin(w), c[2] + 0.5 };
    };

    for (unsigned int t = 0; t < turns; t++) {
      INFO("N " << N << " turn " << t);
      std::unique_ptr<voxel_c> w(gt.getVoxel(v.get()));
      REQUIRE(w->transform(t));
      CHECK(atLayer(cellsOf(*w), 0) == atLayer(turned(orig, N, t), 0));

      const auto s = shape_c::fromVoxel(*v).transformed(gt, t);
      REQUIRE(s);
      CHECK(s->equalUpToTranslation(shape_c::fromVoxel(*w)));

      const auto m = gt.physicalTransformMatrix(t);
      const cell_t c = *orig.begin();
      const cell_t d = *turned({ c }, N, t).begin();
      const auto p = middle(c), q = middle(d);
      const auto r = m * BurrTools::Maths::Vector<double>(p[0], p[1], p[2]);
      CHECK(r.x() == Catch::Approx(q[0]).margin(1e-9));
      CHECK(r.y() == Catch::Approx(q[1]).margin(1e-9));
      // a reversed layer z, from z to z+1, is -z-1 to -z in space and is called -z
      CHECK(r.z() == Catch::Approx(d[2] + 0.5 - (d[2] != c[2] || gt.cylinder().turnReversesLayers(t) ? 1 : 0)).margin(1e-9));

      for (unsigned int t2 = 0; t2 < turns; t2++)
        CHECK(turned(turned(orig, N, t), N, t2) == turned(orig, N, sym->transAdd(t, t2)));
    }
  }
}

TEST_CASE("cylinder: the symmetry groups are all subgroups of the turns", "[cylinder]") {
  for (unsigned int N : { 2, 3, 4, 6 }) {
    const cylinderGrid_t g = cylinder(N, 1);
    const symmetries_cylinder_c sym(g);
    const unsigned int n = g.transformations();

    std::set<std::set<unsigned int>> have;
    for (unsigned int s = 0; s < sym.numGroups(); s++) {
      std::set<unsigned int> turns;
      for (unsigned int t = 0; t < n; t++)
        if (sym.symmetrieContainsTransformation(s, t)) turns.insert(t);
      if (s == 0) CHECK(turns == std::set<unsigned int>{ 0 });
      CHECK(have.insert(turns).second);

      // as many orientations as the orbit has
      unsigned int unique = 0;
      for (unsigned int t = 0; t < n; t++) unique += sym.isTransformationUnique(s, t);
      CHECK(unique * turns.size() == n);
    }

    // three turns generate every subgroup
    std::set<std::set<unsigned int>> want;
    for (unsigned int a = 0; a < n; a++)
      for (unsigned int b = a; b < n; b++)
        for (unsigned int c = b; c < n; c++) {
          std::set<unsigned int> h{ 0 };
          std::vector<unsigned int> todo{ 0 };
          while (!todo.empty()) {
            const unsigned int t = todo.back();
            todo.pop_back();
            for (unsigned int x : { a, b, c })
              if (h.insert(sym.transAdd(t, x)).second) todo.push_back(sym.transAdd(t, x));
          }
          want.insert(h);
        }
    INFO("N " << N);
    CHECK(have == want);
  }
}

TEST_CASE("cylinder: a shape is the same only along the axis", "[cylinder]") {
  const gridType_c gt(cylinder(6, 2));
  auto one = [&](int s, int r, int z) {
    std::unique_ptr<voxel_c> v(gt.getVoxel(1, 1, 3, 0));
    v->set(s, r, z, voxel_c::VX_FILLED);
    return v;
  };
  CHECK(one(1, 0, 0)->identicalInBB(one(1, 0, 2).get()));
  CHECK_FALSE(one(1, 0, 0)->identicalInBB(one(2, 0, 0).get()));
  CHECK_FALSE(one(1, 0, 0)->identicalInBB(one(1, 1, 0).get()));
  CHECK(one(1, 0, 0)->identicalWithRots(one(2, 0, 0).get(), false, true));
  CHECK_FALSE(one(1, 0, 0)->identicalWithRots(one(1, 1, 0).get(), true, true));

  // the last sector touches the first
  auto v = one(0, 1, 1);
  v->set(5, 1, 1, voxel_c::VX_FILLED);
  CHECK(v->connected(0, true, voxel_c::VX_EMPTY));
  v->set(5, 1, 1, voxel_c::VX_EMPTY);
  v->set(4, 1, 1, voxel_c::VX_FILLED);
  CHECK_FALSE(v->connected(0, true, voxel_c::VX_EMPTY));

  v->minimizePiece();
  CHECK(v->getX() == 6);
  CHECK(v->getY() == 2);
  CHECK(v->getZ() == 1);
}

TEST_CASE("cylinder: the assembler finds what brute force finds, each assembly once", "[cylinder]") {
  std::mt19937 rng(20261208);
  size_t total = 0, reduced = 0, withHoles = 0, twice = 0;

  for (int round = 0; round < 600; round++) {
    const int N = 2 + round % 5, rings = 1 + rng() % 2, layers = 1 + rng() % 3;
    cells_t all;
    for (int s = 0; s < N; s++)
      for (int r = 0; r < rings; r++)
        for (int z = 0; z < layers; z++) all.insert({ s, r, z });
    if (all.size() < 6 || all.size() > 24) continue;
    const bool holes = rng() % 2;

    // cut the cylinder into pieces at random, and leave out a cell
    const unsigned int count = 3 + rng() % 2;
    std::vector<cells_t> pieces(count);
    unsigned int i = 0;
    for (const cell_t & c : all) pieces[i++ < count ? i - 1 : rng() % count].insert(c);
    if (holes)
      for (cells_t & p : pieces)
        if (p.size() > 1) { p.erase(p.begin()); break; }

    // pieces of one shape are one part
    std::vector<std::pair<cells_t, unsigned int>> parts;
    for (const cells_t & p : pieces) {
      bool known = false;
      for (auto & [q, n] : parts)
        for (int t = 0; t < 2 * N && !known; t++)
          if (atLayer(turned(p, N, t), 0) == atLayer(q, 0)) { n++; known = true; }
      if (!known) parts.push_back({ atLayer(turned(p, N, rng() % (2 * N)), 0), 1 });
    }

    puzzle_c puz(new gridType_c(cylinder(N, rings)));
    problem_c & prob = *puz.getProblem(puz.addProblem());
    std::vector<std::vector<cells_t>> places;    // per piece
    for (const auto & [cells, n] : parts) {
      const unsigned int id = addShape(puz, cells, layers);
      prob.setShapeMaximum(id, n);
      prob.setShapeMinimum(id, n);
      std::set<cells_t> at;
      for (int t = 0; t < 2 * N; t++)
        for (int z = 0; z < layers; z++) {
          cells_t c = atLayer(turned(cells, N, t), z);
          if (std::includes(all.begin(), all.end(), c.begin(), c.end())) at.insert(c);
        }
      for (unsigned int k = 0; k < n; k++) places.emplace_back(at.begin(), at.end());
      twice += n > 1;
    }
    prob.setResultId(addShape(puz, all, layers, holes ? voxel_c::VX_VARIABLE : voxel_c::VX_FILLED));

    // every way to place the pieces, which piece is which does not count
    std::set<assemblyCells_t> every;
    auto place = [&](auto & self, size_t p, const cells_t & used, const assemblyCells_t & sofar) -> void {
      if (p == places.size()) { every.insert(sofar); return; }
      for (const cells_t & c : places[p]) {
        cells_t u = used;
        for (const cell_t & e : c) u.insert(e);
        if (u.size() != used.size() + c.size()) continue;
        assemblyCells_t s = sofar;
        s.insert(c);
        self(self, p + 1, u, s);
      }
    };
    place(place, 0, {}, {});

    // those that are turned or mirrored copies of each other are one
    auto first = [&](const assemblyCells_t & a) {
      assemblyCells_t best = a;
      for (int t = 1; t < 4 * N; t++) {
        assemblyCells_t b;
        for (const cells_t & c : a) {
          cells_t m;
          for (const auto & [s, r, z] : turned(c, N, t)) m.insert({ s, r, z < 0 || t / N == 1 || t / N == 3 ? z + layers - 1 : z });
          b.insert(m);
        }
        if (every.count(b)) best = std::min(best, b);
      }
      return best;
    };
    std::set<assemblyCells_t> classes;
    for (const auto & a : every) classes.insert(first(a));

    for (bool complete : { false, true }) {
      if (complete && holes) continue;   // that also takes assemblies for one that are shifted copies
      const found_s found = assemble(prob, complete);
      std::set<assemblyCells_t> foundClasses;
      for (const auto & a : found.assemblies) {
        CHECK(every.count(a));
        foundClasses.insert(first(a));
      }
      INFO("round " << round << " sectors " << N << " rings " << rings << " layers " << layers
           << " holes " << holes << " complete " << complete << " of " << every.size());
      CHECK(found.count == classes.size());
      CHECK(foundClasses == classes);
    }
    total += classes.size();
    reduced += every.size() - classes.size();
    withHoles += holes;
  }
  CHECK(total > 500);
  CHECK(reduced > 500);
  CHECK(withHoles > 20);
  CHECK(twice > 5);
}

namespace {

/* The cells a push passes, by walking along
 * the push from points of the cell, which are closer together at its edges:
 * a corner may cut off only a sliver of a cell */
std::set<std::pair<int, int>> sampledSweep(const cylinderGrid_t & g, int ring, unsigned int exit) {
  const double sector = 2 * std::numbers::pi / g.sectors, dir = std::numbers::pi / g.sectors * exit;
  std::set<std::pair<int, int>> hit;
  for (int i = 0; i < 40; i++)
    for (int j = 0; j < 12; j++) {
      auto spread = [](double f) { return 0.5 - 0.5 * std::cos(std::numbers::pi * f); };
      const double w = sector * spread((i + 0.5) / 40);
      const double r = g.radii[ring] + (g.radii[ring+1] - g.radii[ring]) * spread((j + 0.5) / 12);
      for (double t = 0; t < 2.5 * g.radii.back(); t += 0.04) {
        const double x = r * std::cos(w) + t * std::cos(dir), y = r * std::sin(w) + t * std::sin(dir);
        const double rr = std::hypot(x, y);
        for (unsigned int k = 0; k < g.rings(); k++)
          if (rr > g.radii[k] + 1e-6 && rr < g.radii[k+1] - 1e-6) {
            double a = std::atan2(y, x) / sector;
            if (a < 0) a += g.sectors;
            if (std::fabs(a - std::round(a)) > 1e-6)
              hit.insert({ (int)a % (int)g.sectors, (int)k });
          }
      }
    }
  return hit;
}

} // namespace

TEST_CASE("cylinder: the cells an exit passes are those that sampled points pass", "[cylinder][disasm]") {
  cylinderGrid_t uneven = cylinder(5, 3);
  uneven.radii = { 0, 0.7, 2.5, 2.8 };
  for (const cylinderGrid_t & g : { cylinder(6, 2), cylinder(3, 2), cylinder(8, 1), cylinder(2, 2), uneven }) {
    const cylinderSweeps_c sweeps(g);
    for (unsigned int ring = 0; ring < g.rings(); ring++)
      for (unsigned int e = 0; e < g.exits(); e++) {
        std::set<std::pair<int, int>> cells;
        for (const auto & c : sweeps.swept(ring, e)) cells.insert({ c.sector, c.ring });
        INFO("sectors " << g.sectors << " ring " << ring << " exit " << e);
        CHECK(cells == sampledSweep(g, ring, e));
      }
  }
}

TEST_CASE("cylinder: a movement search reaches exactly the states a brute-force search reaches", "[cylinder][disasm]") {
  constexpr int rings = 2, layers = 3, inner = 3;
  std::mt19937 rng(20261208);
  size_t states = 0, turnedAround = 0;

  // sector relative to piece 0, and layer, of every piece
  using state_t = std::vector<std::pair<int, int>>;

  for (int round = 0; round < 15; round++) {
    const int N = 3 + round % 5;
    auto at = [N](int s, int r, int z) { return cell_t{ ((s % N) + N) % N, r, z }; };

    // piece 0 is a closed can, so nothing is ever removed; the others are
    // grown at random inside
    std::vector<cells_t> cells(1 + inner);
    for (int s = 0; s < N; s++)
      for (int z = 0; z < layers + 2; z++)
        for (int r = 0; r <= rings; r++)
          if (r == rings || z == 0 || z == layers + 1)
            cells[0].insert({ s, r, z });
    cells_t used = cells[0];
    for (int p = 1; p <= inner; p++) {
      cell_t c;
      do c = { (int)(rng() % N), (int)(rng() % rings), 1 + (int)(rng() % layers) }; while (used.count(c));
      for (unsigned int size = 1 + rng() % 4; size; size--) {
        cells[p].insert(c);
        used.insert(c);
        const int d = rng() % 6;
        const cell_t next = at(c[0] + (d == 0) - (d == 1), c[1] + (d == 2) - (d == 3), c[2] + (d == 4) - (d == 5));
        if (next[1] < 0 || used.count(next)) break;
        c = next;
      }
    }

    puzzle_c puz(new gridType_c(cylinder(N, rings + 1)));
    problem_c & prob = *puz.getProblem(puz.addProblem());
    for (const cells_t & piece : cells) {
      const unsigned int s = addShape(puz, piece, layers + 2);
      prob.setShapeMaximum(s, 1);
      prob.setShapeMinimum(s, 1);
    }
    prob.setResultId(0);

    auto free = [&](const state_t & st) {
      cells_t taken;
      for (size_t p = 0; p < st.size(); p++)
        for (const cell_t & c : cells[p])
          if (!taken.insert(at(c[0] + st[p].first, c[1], c[2] + st[p].second)).second) return false;
      return true;
    };

    // every subset of the pieces in the can, one step at a time
    const state_t start(1 + inner, { 0, 0 });
    std::set<state_t> expected{ start };
    std::vector<state_t> todo{ start };
    while (!todo.empty()) {
      const state_t st = todo.back();
      todo.pop_back();
      for (unsigned int group = 1; group < (1u << inner); group++)
        for (int d = 0; d < 4; d++) {
          state_t next = st;
          for (int p = 1; p <= inner; p++)
            if (group & (1u << (p - 1))) {
              if (d < 2) next[p].first = (next[p].first + (d ? 1 : N - 1)) % N;
              else next[p].second += d == 2 ? 1 : -1;
            }
          if (free(next) && expected.insert(next).second) todo.push_back(next);
        }
    }

    movementAnalysator_c mv(makeSolverSpec(prob), bttest::settings(), nullptr);
    std::vector<unsigned int> pieces;
    for (unsigned int p = 0; p <= inner; p++) pieces.push_back(p);

    auto stateOf = [&](const disassemblerNode_c & n) {
      state_t st;
      for (unsigned int p = 0; p <= inner; p++)
        st.push_back({ at(n.getX(p) - n.getX(0), 0, 0)[0], n.getZ(p) - n.getZ(0) });
      return st;
    };

    auto release = [](disassemblerNode_c * n) { if (n->decRefCount()) delete n; };
    disassemblerNode_c * root = disassemblerNode_c::create(1 + inner);
    for (unsigned int p = 0; p <= inner; p++) root->set(p, 0, 0, 0, 0);
    mv.normaliseStart(root);
    std::set<state_t> found{ stateOf(*root) };
    std::vector<disassemblerNode_c *> nodes{ root };
    bool removed = false, stepsRight = true;
    for (size_t i = 0; i < nodes.size(); i++) {
      mv.init_find(nodes[i], pieces);
      std::vector<disassemblerNode_c *> next;
      while (disassemblerNode_c * n = mv.find()) next.push_back(n);
      for (disassemblerNode_c * n : next) {
        removed = removed || n->is_separation();
        for (unsigned int p = 0; p <= inner; p++) {
          const int step = mv.unwrappedStepX(n, p);
          stepsRight = stepsRight && at(step, 0, 0) == at(n->getX(p) - nodes[i]->getX(p), 0, 0) && abs(step) < N;
        }
        if (n->getX(0) == 0 && n->getAmount() == N - 1) turnedAround++;
        if (!n->is_separation() && found.insert(stateOf(*n)).second) nodes.push_back(n);
        else release(n);
      }
    }
    for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) release(*it);

    INFO("round " << round << " with " << N << " sectors");
    CHECK_FALSE(removed);
    CHECK(stepsRight);
    CHECK(found == expected);
    states += expected.size();
  }
  // not all of them stuck, and some pieces free to turn all the way
  CHECK(states > 1000);
  CHECK(turnedAround > 0);
}

namespace {

/* Walks through a disassembly and checks every step of it on the cells: a
 * step moves the pieces that move together by one kind of movement, never
 * through others; a piece that leaves does so along the axis or by an exit
 * with nothing in its way. */
struct replay_c {

  const solverSpec_t & spec;
  const cylinderGrid_t & g;
  const assembly_c & assm;
  cylinderSweeps_c sweeps;
  unsigned int turns = 0, lifts = 0, exits = 0;

  replay_c(const solverSpec_t & s, const assembly_c & a) : spec(s), g(s.getGridType()->cylinder()), assm(a), sweeps(g) {}

  cells_t cellsAt(unsigned int piece, int x, int z) const {
    std::unique_ptr<voxel_c> v(spec.getGridType()->getVoxel(spec.getPartShape(spec.getPartIdToPieceId(piece))));
    const unsigned int t = assm.getTransformation(piece);
    REQUIRE(v->transform(t - t % g.sectors));
    cells_t r;
    for (const auto & [s, ring, l] : cellsOf(*v)) r.insert({ g.wrap(s + x), ring, l + z - v->getHz() });
    return r;
  }

  void run(const separation_c & sep) {
    const unsigned int n = sep.getPieceNumber();
    for (unsigned int i = 0; i < sep.getMoves(); i++) {
      const state_c & a = *sep.getState(i), & b = *sep.getState(i + 1);
      int dx = 0, dz = 0, exit = -1;
      std::vector<bool> moves(n);
      for (unsigned int p = 0; p < n; p++) {
        const int e = b.pieceRemoved(p) ? cylinderGrid_t::exitOfState(b.getY(p)) : -1;
        const int x = b.getX(p) - a.getX(p), z = b.getZ(p) - a.getZ(p);
        if (!x && !z && e < 0) continue;
        if (dx || dz || exit >= 0) REQUIRE((x == dx && z == dz && e == exit));
        dx = x; dz = z; exit = e;
        moves[p] = true;
      }
      REQUIRE((dx != 0) + (dz != 0) + (exit >= 0) == 1);
      (dx ? turns : dz ? lifts : exits)++;

      cells_t moving, still;
      for (unsigned int p = 0; p < n; p++)
        for (const cell_t & c : cellsAt(sep.getPieceName(p), a.getX(p), a.getZ(p)))
          REQUIRE((moves[p] ? moving : still).insert(c).second);

      for (const auto & [s, ring, z] : moving) {
        if (exit >= 0)
          for (const auto & c : sweeps.swept(ring, (exit + 2 * (g.exits() - s)) % g.exits()))
            CHECK_FALSE(still.count({ g.wrap(s + c.sector), c.ring, z }));
        for (int k = 1; k <= std::min(abs(dx) + abs(dz), 50); k++)
          CHECK_FALSE(still.count({ g.wrap(s + (dx > 0 ? k : dx < 0 ? -k : 0)), ring, z + (dz > 0 ? k : dz < 0 ? -k : 0) }));
      }
    }
    if (sep.getLeft()) run(*sep.getLeft());
    if (sep.getRemoved()) run(*sep.getRemoved());
  }
};

} // namespace

/* the same states, so also which way round each piece went */
void checkSame(const separation_c & a, const separation_c & b) {
  REQUIRE(a.getPieceNumber() == b.getPieceNumber());
  REQUIRE(a.getMoves() == b.getMoves());
  for (unsigned int p = 0; p < a.getPieceNumber(); p++) {
    CHECK(a.getPieceName(p) == b.getPieceName(p));
    for (unsigned int i = 0; i <= a.getMoves(); i++) {
      const state_c & x = *a.getState(i), & y = *b.getState(i);
      CHECK((x.getX(p) == y.getX(p) && x.getY(p) == y.getY(p) && x.getZ(p) == y.getZ(p)));
    }
  }
  REQUIRE((a.getLeft() != nullptr) == (b.getLeft() != nullptr));
  REQUIRE((a.getRemoved() != nullptr) == (b.getRemoved() != nullptr));
  if (a.getLeft()) checkSame(*a.getLeft(), *b.getLeft());
  if (a.getRemoved()) checkSame(*a.getRemoved(), *b.getRemoved());
}

/* What the GUIs draw: step 0 is the assembly, nothing jumps between two steps
 * (a turn is at most one full turn in a move), no two pieces are in the same
 * cell at a step, and a piece on its way out of the wall is clear of the axis. */
void checkAnimation(const problem_c & prob, const assembly_c & a, const separation_c & sep) {
  const cylinderGrid_t & g = prob.getPuzzle().getGridType()->cylinder();
  const unsigned int pieces = prob.getNumberOfPieces();
  disasmToMoves_c anim(&sep, disasmToMoves_c::reach(prob), prob);
  std::vector<std::unique_ptr<voxel_c>> shapes;
  for (unsigned int p = 0; p < prob.getNumberOfParts(); p++)
    for (unsigned int q = 0; q < prob.getPartMaximum(p); q++) {
      shapes.emplace_back(prob.getPuzzle().getGridType()->getVoxel(prob.getPartShape(p)));
      REQUIRE(shapes.back()->transform(a.getTransformation((unsigned int)shapes.size() - 1)));
    }
  REQUIRE(shapes.size() == pieces);

  unsigned int out = 0;
  bool turned = false;
  for (unsigned int step = 0; step <= sep.sumMoves(); step++) {
    anim.setStep((float)step, false, true);
    cells_t used;
    for (unsigned int p = 0; p < pieces; p++) {
      piecePositions_c::turn_t t;
      REQUIRE(anim.getTurn(p, &t));
      CHECK(t.axis == 2);
      CHECK(t.pivot[0] == (float)g.radii.back());
      CHECK(t.pivot[1] == (float)g.radii.back());
      CHECK(anim.getX(p) == 0);
      CHECK(anim.getY(p) == 0);
      const float sectors = t.angle * g.sectors / 360;
      CHECK(std::fabs(sectors - std::round(sectors)) < 1e-3);
      turned |= std::round(sectors) != 0;
      if (step == 0) {
        CHECK(t.angle == 0);
        CHECK(anim.getZ(p) == a.getZ(p));
        CHECK(anim.getA(p) == 1);
      }
      if (t.shift[0] != 0 || t.shift[1] != 0) {
        out++;
        CHECK(std::hypot(t.shift[0], t.shift[1]) > 2 * g.radii.back());
        continue;
      }
      if (anim.getA(p) == 0) continue;
      const voxel_c & v = *shapes[p];
      for (int z = 0; z < (int)v.getZ(); z++)
        for (int r = 0; r < (int)v.getY(); r++)
          for (int s = 0; s < (int)v.getX(); s++)
            if (v.isFilled(s, r, z))
              CHECK(used.insert({ g.wrap(s + (int)std::lround(sectors)), r, z + (int)anim.getZ(p) - v.getHz() }).second);
    }
    // the same place whether a move ends or the next begins, in the middle in between
    if (step < sep.sumMoves())
      for (unsigned int p = 0; p < pieces; p++) {
        piecePositions_c::turn_t t0, t1, t2;
        anim.setStep((float)step, false, true);
        anim.getTurn(p, &t0);
        const bool moving = anim.moving(p);
        anim.setStep(step + 0.5f, false, true);
        anim.getTurn(p, &t1);
        anim.setStep(step + 1.0f, false, true);
        anim.getTurn(p, &t2);
        CHECK(std::fabs(t0.angle + t2.angle - 2 * t1.angle) < 1e-2);
        CHECK(std::fabs(t2.angle - t0.angle) < 360);
        if (!moving) CHECK(t0.angle == t2.angle);
      }
  }
  CHECK(out > 0);
  CHECK(turned);
}

/* Bent Packing by Arne Koehn, https://github.com/akoehn/bent_packing. Which
 * cells have to be filled is from https://github.com/akoehn/circular_assembler
 * (cells there are sector, layer, ring). That program prints 4 assemblies, as
 * it leaves out the last position of every piece; there are 8. Two come
 * apart, one of them is among the 4. Both start with a piece that drops into
 * the hole in the bottom, and every piece leaves through the openings in the
 * wall. */
TEST_CASE("cylinder: Bent Packing has 8 assemblies, and 2 of them come apart", "[cylinder][disasm]") {

  // the post, the two rings of the puzzle, the wall, as in bent_packing.scad in units of a layer
  cylinderGrid_t g;
  g.sectors = 6;
  g.radii = { 0, 1, 2, 3, 3.25 };
  puzzle_c puz(new gridType_c(g));
  problem_c & prob = *puz.getProblem(puz.addProblem());

  // the pieces, in the rings 1 and 2
  const std::pair<cells_t, unsigned int> parts[] = {
    { { {0,1,0}, {0,2,0}, {1,1,0}, {2,1,0}, {2,2,0} }, 1 },   // h1
    { { {0,1,0}, {1,1,0}, {1,2,0}, {2,2,0} }, 1 },            // h2
    { { {0,2,0}, {1,2,0}, {2,1,0}, {2,2,0} }, 1 },            // h3
    { { {0,1,2}, {0,1,1}, {0,2,1}, {0,2,0} }, 2 },            // v1
    { { {0,1,0}, {0,2,0}, {0,1,1}, {0,2,1}, {0,1,2} }, 1 },   // v2
  };

  // the closed box, its bottom is layer 0 and its lid layer 4
  cells_t box;
  for (int s = 0; s < 6; s++)
    for (int z = 0; z < 5; z++)
      for (int r = 0; r < 4; r++)
        if (z == 0 || z == 4 || r == 0 || r == 3) box.insert({ s, r, z });
  box.insert({ 0, 2, 1 });                                      // the blocker
  box.insert({ 0, 2, 2 });
  box.erase({ 1, 1, 0 });                                       // the hole in the bottom
  for (int z = 1; z <= 3; z++) box.erase({ 5, 3, z });          // the openings in the wall
  for (int s = 0; s < 3; s++) box.erase({ s, 3, 3 });

  auto add = [&](const cells_t & cells, int layers, unsigned int n) {
    const unsigned int id = addShape(puz, cells, layers);
    prob.setShapeMaximum(id, n);
    prob.setShapeMinimum(id, n);
  };
  add(box, 5, 1);
  for (const auto & [cells, n] : parts) add(cells, 3, n);

  const unsigned int res = addShape(puz, box, 5);
  voxel_c & r = *puz.getShape(res);
  for (int s = 0; s < 6; s++)
    for (int ring = 1; ring <= 2; ring++)
      for (int z = 1; z <= 3; z++)
        if (r.isEmpty(s, ring, z)) r.set(s, ring, z, voxel_c::VX_VARIABLE);
  for (const auto & [s, ring, z] : cells_t{ {1,1,1}, {3,2,2}, {0,2,3}, {1,2,3}, {2,2,3}, {5,2,1}, {5,2,2}, {5,2,3} })
    r.set(s, ring, z, voxel_c::VX_FILLED);
  prob.setResultId(res);

  const auto spec = makeSolverSpec(prob);
  assembler_1_c assm(spec, bttest::settings());
  REQUIRE(assm.createMatrix(false) == assembler_c::ERR_NONE);
  std::vector<std::unique_ptr<assembly_c>> found;
  assm.assemble([&](std::unique_ptr<assembly_c> a) -> bool {
    found.push_back(std::move(a));
    return true;
  });
  REQUIRE(found.size() == 8);

  /* a piece turned by a sector from where an assembly has it, as the
   * movement browser's first node does: drawn in the pose of the assembly
   * turned on by that sector (the assemblies' turns have flips too) */
  const gridType_c & gt = *puz.getGridType();
  for (auto & a : found) {
    std::unique_ptr<disassemblerNode_c> rootNode(disassemblerNode_c::create(a.get()));
    disassemblerNode_c & root = *rootNode;
    std::vector<unsigned int> pcs;
    for (unsigned int j = 0; j < a->placementCount(); j++)
      if (a->isPlaced(j)) pcs.push_back(j);
    for (int dx : { 1, -1 })
      for (unsigned int p = 0; p < pcs.size(); p++) {
        std::unique_ptr<disassemblerNode_c> movedNode(disassemblerNode_c::create((unsigned int)pcs.size(), &root, 0, 0));
        disassemblerNode_c & moved = *movedNode;
        for (unsigned int i = 0; i < pcs.size(); i++) moved.set(i, i == p ? dx : 0, 0, 0);
        fixedPositions_c fp(&moved, pcs, prob.getNumberOfPieces(), gt);
        const voxel_c * shape = prob.getPartShape(prob.getPartIdToPieceId(pcs[p]));
        std::unique_ptr<voxel_c> want(gt.getVoxel(shape)), got(gt.getVoxel(shape));
        REQUIRE(want->transform(a->getTransformation(pcs[p])));
        REQUIRE(want->transform(g.wrap(dx)));
        REQUIRE(fp.getTrans(pcs[p]) < (int)g.transformations());
        REQUIRE(got->transform(fp.getTrans(pcs[p])));
        CHECK(cellsOf(*got) == cellsOf(*want));
      }
  }

  // who is in the lid's layer, (sector, ring), in the two that come apart
  std::set<std::string> apart;
  prob.setAssembler(std::unique_ptr<assembler_c>());
  for (auto & a : found) {
    disassembler_0_c dis(spec, bttest::settings());
    std::unique_ptr<separation_c> sep = dis.disassemble(a.get());
    if (!sep) continue;

    const auto spaces = a->createPieceSpaces(*spec);
    REQUIRE(spaces.size() == 7);
    std::string lid;
    for (int ring = 1; ring <= 2; ring++)
      for (int s = 0; s < 6; s++)
        for (unsigned int p = 1; p < spaces.size(); p++)
          if (spaces[p]->getState2(s, ring, 3) == voxel_c::VX_FILLED) lid += "?123vvV"[p];
    apart.insert(lid);

    replay_c replay(*spec, *a);
    replay.run(*sep);
    CHECK(replay.exits == 6);     // each piece by itself
    CHECK(replay.turns > 0);
    CHECK(replay.lifts > 0);
    checkAnimation(prob, *a, *sep);
    prob.addSolution(a.release(), sep.release());
  }
  CHECK(apart == std::set<std::string>{ "11122V1v1v22", "22111V2v1v12" });

  std::stringstream file;
  puz.save(file);
  const auto loaded = puzzle_c::load(file);
  const problem_c & back = *loaded->getProblem(0);
  REQUIRE(back.getNumberOfSavedSolutions() == 2);
  for (unsigned int i = 0; i < 2; i++) {
    const solution_c & x = *prob.getSavedSolution(i), & y = *back.getSavedSolution(i);
    REQUIRE(y.getAssembly()->placementCount() == x.getAssembly()->placementCount());
    for (unsigned int p = 0; p < x.getAssembly()->placementCount(); p++) {
      CHECK(x.getAssembly()->getTransformation(p) == y.getAssembly()->getTransformation(p));
      CHECK(x.getAssembly()->getZ(p) == y.getAssembly()->getZ(p));
    }
    REQUIRE(y.getDisassembly());
    checkSame(*x.getDisassembly(), *y.getDisassembly());
  }
}

namespace {

/* every edge has a face on both sides, and none is a hole */
bool closed(const Polyhedron & p) {
  for (Polyhedron::const_edge_iterator it = p.eBegin(); it != p.eEnd(); ++it)
    if (!(*it)->twin() || !(*it)->twin()->face() || (*it)->twin()->face()->hole()) return false;
  return p.numFaces() > 0;
}

double sectorArea(double angle, double in, double out) { return angle / 2 * (out * out - in * in); }

} // namespace

TEST_CASE("cylinder: the mesh is closed, and as large as the cells", "[cylinder][mesh]") {
  std::mt19937 rng(5);
  for (int round = 0; round < 40; round++) {
    cylinderGrid_t g = cylinder(2 + rng() % 8, 1 + rng() % 3);
    if (rng() % 2) g.radii[0] = 0;
    const gridType_c gt(g);
    std::unique_ptr<voxel_c> v(gt.getVoxel(1, 1, 1 + rng() % 3, voxel_c::VX_EMPTY));
    double cells = 0;
    for (unsigned int i = 0; i < v->getXYZ(); i++)
      if (rng() % 3) {
        unsigned int x, y, z;
        v->indexToXYZ(i, &x, &y, &z);
        v->setState(i, voxel_c::VX_FILLED);
        cells += sectorArea(2 * std::numbers::pi / g.sectors, g.radii[y], g.radii[y+1]);
      }
    if (cells == 0) continue;
    INFO("round " << round << ", " << g.sectors << " sectors, " << g.rings() << " rings");

    std::string why;
    std::unique_ptr<Polyhedron> flat(cylinderPolyhedron(*v, 0, 720, why));
    REQUIRE(flat);
    CHECK(closed(*flat));
    CHECK(volume(*flat) == Catch::Approx(cells).epsilon(0.002));

    std::unique_ptr<Polyhedron> inset(cylinderPolyhedron(*v, 0.02, 720, why));
    REQUIRE(inset);
    CHECK(closed(*inset));
    CHECK(volume(*inset) < volume(*flat));
    CHECK(volume(*inset) > 0.6 * volume(*flat));

    // where the other grids have theirs
    float size[3];
    v->calculateSize(&size[0], &size[1], &size[2]);
    for (Polyhedron::const_vertex_iterator it = inset->vBegin(); it != inset->vEnd(); ++it)
      for (int a = 0; a < 3; a++) {
        const float c = a == 0 ? (*it)->position().x() : a == 1 ? (*it)->position().y() : (*it)->position().z();
        REQUIRE((c > 0 && c < size[a]));
      }
  }
}

TEST_CASE("cylinder: an offset moves every face in by as much", "[cylinder][mesh]") {
  const double o = 0.05, h = 1 - 2 * o;
  cylinderGrid_t g;
  g.sectors = 6;
  g.radii = { 0, 1, 2, 3 };
  const gridType_c gt(g);
  std::string why;
  auto volumeOf = [&](const cells_t & cells, int layers) {
    std::unique_ptr<voxel_c> v(gt.getVoxel(1, 1, layers, voxel_c::VX_EMPTY));
    for (const auto & [s, r, z] : cells) v->set(s, r, z, voxel_c::VX_FILLED);
    std::unique_ptr<Polyhedron> p(cylinderPolyhedron(*v, o, 1440, why));
    REQUIRE(p);
    return volume(*p);
  };
  // between two planes at distance o from the sides: an integral over the radius
  auto wedge = [&](double sectors, double in, double out) {
    double area = 0;
    const int n = 20000;
    for (int i = 0; i < n; i++) {
      const double r = in + (out - in) * (i + 0.5) / n;
      area += r * (sectors * std::numbers::pi / 3 - 2 * std::asin(o / r)) * (out - in) / n;
    }
    return area;
  };
  CHECK(volumeOf({ {2,1,0} }, 1) == Catch::Approx(h * wedge(1, 1 + o, 2 - o)).epsilon(0.001));
  CHECK(volumeOf({ {5,1,0}, {0,1,0} }, 1) == Catch::Approx(h * wedge(2, 1 + o, 2 - o)).epsilon(0.001));
  CHECK(volumeOf({ {2,1,0}, {2,2,0} }, 1) == Catch::Approx(h * wedge(1, 1 + o, 3 - o)).epsilon(0.001));
  CHECK(volumeOf({ {2,1,0}, {2,1,1} }, 2) == Catch::Approx((1 + h) * wedge(1, 1 + o, 2 - o)).epsilon(0.001));
  cells_t post;
  for (int s = 0; s < 6; s++) post.insert({ s, 0, 0 });
  CHECK(volumeOf(post, 1) == Catch::Approx(h * std::numbers::pi * (1 - o) * (1 - o)).epsilon(0.001));

  std::unique_ptr<voxel_c> v(gt.getVoxel(1, 1, 1, voxel_c::VX_FILLED));
  CHECK(cylinderPolyhedron(*v, 0.5, 72, why) == nullptr);
  CHECK_FALSE(why.empty());

  /* a ring twice as wide as the offset: its two borders meet up to
   * rounding (2 + 0.05 against 2.1 - 0.05), which is no mesh */
  cylinderGrid_t thin;
  thin.sectors = 6;
  thin.radii = { 0, 2, 2.1, 3 };
  const gridType_c tgt(thin);
  std::unique_ptr<voxel_c> t(tgt.getVoxel(1, 1, 1, voxel_c::VX_FILLED));
  why.clear();
  CHECK(cylinderPolyhedron(*t, 0.05, 72, why) == nullptr);
  CHECK(why == "The offset is too large for the rings");
}
