/* The cylindrical grid (src/lib/cylindergrid.h, design/2026-11-19-ng-merge-plan.md,
 * 5.9): its turns and symmetry groups, and the assembler on it, against brute
 * force and against a real puzzle. */
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/cylindergrid.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solver/shape.h"
#include "lib/symmetries_cylinder.h"
#include "lib/voxel.h"
#include "test_helpers.h"

#include <algorithm>
#include <array>
#include <cmath>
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

TEST_CASE("cylinder: no file format holds one yet, so saving is refused", "[cylinder]") {
  CHECK_FALSE(gridType_c::offeredForNewPuzzles(gridType_c::GT_CYLINDER));
  const puzzle_c puz(new gridType_c(cylinder(6, 2)));
  for (auto format : { puzzleSaveFormat_e::Auto, puzzleSaveFormat_e::V3 }) {
    std::ostringstream out;
    CHECK_THROWS(puz.save(out, format));
  }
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

/* Bent Packing by Arne Koehn, https://github.com/akoehn/bent_packing. Which
 * cells have to be filled is from https://github.com/akoehn/circular_assembler
 * (cells there are sector, layer, ring). That program prints 4 assemblies, as
 * it leaves out the last position of every piece; there are 8. */
TEST_CASE("cylinder: Bent Packing has 8 assemblies", "[cylinder]") {
  puzzle_c puz(new gridType_c(cylinder(6, 2)));
  problem_c & prob = *puz.getProblem(puz.addProblem());

  const std::pair<cells_t, unsigned int> parts[] = {
    { { {0,0,0}, {0,1,0}, {1,0,0}, {2,0,0}, {2,1,0} }, 1 },   // h1
    { { {0,0,0}, {1,0,0}, {1,1,0}, {2,1,0} }, 1 },            // h2
    { { {0,1,0}, {1,1,0}, {2,0,0}, {2,1,0} }, 1 },            // h3
    { { {0,0,2}, {0,0,1}, {0,1,1}, {0,1,0} }, 2 },            // v1
    { { {0,0,0}, {0,1,0}, {0,0,1}, {0,1,1}, {0,0,2} }, 1 },   // v2
  };
  for (const auto & [cells, n] : parts) {
    const unsigned int id = addShape(puz, cells, 3);
    prob.setShapeMaximum(id, n);
    prob.setShapeMinimum(id, n);
  }

  const unsigned int res = puz.addShape(1, 1, 3);
  voxel_c & r = *puz.getShape(res);
  r.setAll(voxel_c::VX_VARIABLE);
  r.set(0, 1, 0, voxel_c::VX_EMPTY);       // the blocker
  r.set(0, 1, 1, voxel_c::VX_EMPTY);
  for (const auto & [s, ring, z] : cells_t{ {1,0,0}, {3,1,1}, {0,1,2}, {1,1,2}, {2,1,2}, {5,1,0}, {5,1,1}, {5,1,2} })
    r.set(s, ring, z, voxel_c::VX_FILLED);
  prob.setResultId(res);

  const found_s found = assemble(prob);
  CHECK(found.count == 8);
  CHECK(found.assemblies.size() == 8);
}
