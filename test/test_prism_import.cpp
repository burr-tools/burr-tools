/* Triangular prism puzzles on BurrTools NG's grid (step C3 of
 * design/2026-11-19-ng-merge-plan.md): files of the native type 1 are
 * converted when they are read, everywhere, with their saved assemblies and
 * disassemblies.
 *
 * The cells a converted piece covers are checked against NG's importer's map
 * (written out here again): native (x, y, z) becomes, with
 * x' = x + 1, y' = floor((3y + 1) / 2) - floor((x + y mod 2) / 2),
 * the NG cell (x' + z, y' + z, -x' - y' + z).
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/assembly.h"
#include "lib/converter.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "lib/voxel.h"
#include "lib/solver/solverspec.h"
#include "tools/gzstream.h"
#include "tools/xml.h"
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <set>
#include <sstream>
#include <vector>

namespace {

typedef std::array<int, 3> cell_t;

const char * const EXAMPLES[] = {
  "examples/Bermuda.xmpuzzle",
  "examples/Prisgon.xmpuzzle",
};

int fdiv2(int a) { return a >= 0 ? a / 2 : -((-a + 1) / 2); }

cell_t importerCell(const cell_t & c) {
  const int x = c[0], y = c[1], z = c[2];
  const int xn = x + 1;
  const int yn = fdiv2(3 * y + 1) - fdiv2(x + ((y % 2) + 2) % 2);
  return { xn + z, yn + z, -xn - yn + z };
}

/* How the removed native grid turned a cell (voxel_1_c::transform, with its
 * 24 matrices, tabs_1/rotmatrix.inc): the reference a file's placements
 * were made in. */
const double s34 = std::sqrt(0.75);
const double kPrismTurns[24][9] = {
  {  1.0,  0.0, 0.0,  0.0,  1.0, 0.0, 0.0, 0.0,  1.0 }, {  0.5, -s34, 0.0,  s34,  0.5, 0.0, 0.0, 0.0,  1.0 },
  { -0.5, -s34, 0.0,  s34, -0.5, 0.0, 0.0, 0.0,  1.0 }, { -1.0, -0.0, 0.0,  0.0, -1.0, 0.0, 0.0, 0.0,  1.0 },
  { -0.5,  s34, 0.0, -s34, -0.5, 0.0, 0.0, 0.0,  1.0 }, {  0.5,  s34, 0.0, -s34,  0.5, 0.0, 0.0, 0.0,  1.0 },
  { -1.0,  0.0, 0.0,  0.0,  1.0, 0.0, 0.0, 0.0, -1.0 }, { -0.5, -s34, 0.0, -s34,  0.5, 0.0, 0.0, 0.0, -1.0 },
  {  0.5, -s34, 0.0, -s34, -0.5, 0.0, 0.0, 0.0, -1.0 }, {  1.0, -0.0, 0.0,  0.0, -1.0, 0.0, 0.0, 0.0, -1.0 },
  {  0.5,  s34, 0.0,  s34, -0.5, 0.0, 0.0, 0.0, -1.0 }, { -0.5,  s34, 0.0,  s34,  0.5, 0.0, 0.0, 0.0, -1.0 },
  { -1.0,  0.0, 0.0,  0.0,  1.0, 0.0, 0.0, 0.0,  1.0 }, { -0.5, -s34, 0.0, -s34,  0.5, 0.0, 0.0, 0.0,  1.0 },
  {  0.5, -s34, 0.0, -s34, -0.5, 0.0, 0.0, 0.0,  1.0 }, {  1.0, -0.0, 0.0,  0.0, -1.0, 0.0, 0.0, 0.0,  1.0 },
  {  0.5,  s34, 0.0,  s34, -0.5, 0.0, 0.0, 0.0,  1.0 }, { -0.5,  s34, 0.0,  s34,  0.5, 0.0, 0.0, 0.0,  1.0 },
  {  1.0,  0.0, 0.0,  0.0,  1.0, 0.0, 0.0, 0.0, -1.0 }, {  0.5, -s34, 0.0,  s34,  0.5, 0.0, 0.0, 0.0, -1.0 },
  { -0.5, -s34, 0.0,  s34, -0.5, 0.0, 0.0, 0.0, -1.0 }, { -1.0, -0.0, 0.0,  0.0, -1.0, 0.0, 0.0, 0.0, -1.0 },
  { -0.5,  s34, 0.0, -s34, -0.5, 0.0, 0.0, 0.0, -1.0 }, {  0.5,  s34, 0.0, -s34,  0.5, 0.0, 0.0, 0.0, -1.0 },
};

cell_t nativeTurn(unsigned int t, int x, int y, int z) {
  const double * m = kPrismTurns[t];
  const double xp = 0.5 + 0.5 * x;
  const double yp = y * s34 + (((x + y) & 1) ? std::sqrt(1.0 / 3) : std::sqrt(1.0 / 12));
  double xpn = m[0] * xp + m[1] * yp + m[2] * z;
  double ypn = m[3] * xp + m[4] * yp + m[5] * z;
  const double zpn = m[6] * xp + m[7] * yp + m[8] * z;
  xpn = (xpn - 0.5) * 2;
  ypn /= s34;
  return { (int)(xpn + (xpn < 0 ? -0.5 : 0.5)), (int)std::floor(ypn), (int)(zpn + (zpn < 0 ? -0.5 : 0.5)) };
}

/* the file as it is: type 1 is kept as plain voxel storage when parsed
 * without puzzle_c::load() */
std::unique_ptr<puzzle_c> raw(const char * file) {
  std::unique_ptr<std::istream> str(openGzFile(file));
  REQUIRE(str);
  pugi::xml_document doc;
  std::vector<char> buf;
  xmlLoadStream(*str, doc, buf);
  return std::make_unique<puzzle_c>(doc.document_element());
}

std::set<cell_t> filledCells(const voxel_c & v) {
  std::set<cell_t> res;
  for (unsigned int z = 0; z < v.getZ(); z++)
    for (unsigned int y = 0; y < v.getY(); y++)
      for (unsigned int x = 0; x < v.getX(); x++)
        if (v.getState(x, y, z) != voxel_c::VX_EMPTY)
          res.insert({(int)x, (int)y, (int)z});
  return res;
}

std::set<cell_t> moved(const std::set<cell_t> & cells, int dx, int dy, int dz) {
  std::set<cell_t> res;
  for (const cell_t & c : cells)
    res.insert({c[0] + dx, c[1] + dy, c[2] + dz});
  return res;
}

std::set<cell_t> mapped(const std::set<cell_t> & cells, const cell_t & shift) {
  std::set<cell_t> res;
  for (const cell_t & c : cells) {
    const cell_t n = importerCell(c);
    res.insert({n[0] - shift[0], n[1] - shift[1], n[2] - shift[2]});
  }
  return res;
}

cell_t lowest(const std::set<cell_t> & cells) {
  cell_t lo = *cells.begin();
  for (const cell_t & c : cells)
    for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], c[k]);
  return lo;
}

std::string saved(const puzzle_c & p) {
  std::ostringstream out;
  {
    xmlWriter_c xml(out);
    p.save(xml);
  }
  return out.str();
}

/* every state of both separations, piece by piece: the converted piece's
 * cells moved from its assembled position to its position in the state are
 * the native piece's cells moved the same way, through the importer's map
 * (a state holds positions, as the assembly does) */
struct piece_s {
  std::set<cell_t> cells;
  cell_t pos;
};

void checkSeparation(const separation_c & sn, const separation_c & sg,
                     const std::vector<piece_s> & nativeCells,
                     const std::vector<piece_s> & describedCells, const cell_t & shift) {
  REQUIRE(sg.getMoves() == sn.getMoves());
  REQUIRE(sg.getPieces() == sn.getPieces());
  for (unsigned int s = 0; s <= sn.getMoves(); s++) {
    const state_c & a = *sn.getState(s);
    const state_c & b = *sg.getState(s);
    std::set<cell_t> occupied;
    for (unsigned int i = 0; i < sn.getPieceNumber(); i++) {
      INFO("state " << s << ", piece " << sn.getPieceName(i));
      CHECK(b.pieceRemoved(i) == a.pieceRemoved(i));
      if (a.pieceRemoved(i)) continue;
      const unsigned int p = sn.getPieceName(i);
      const piece_s & n = nativeCells[p];
      const piece_s & d = describedCells[p];
      const std::set<cell_t> g = moved(d.cells, b.getX(i) - d.pos[0], b.getY(i) - d.pos[1], b.getZ(i) - d.pos[2]);
      CHECK(mapped(moved(n.cells, a.getX(i) - n.pos[0], a.getY(i) - n.pos[1], a.getZ(i) - n.pos[2]), shift) == g);
      for (const cell_t & c : g)
        CHECK(occupied.insert(c).second);  // no two pieces in one cell
    }
  }
  REQUIRE(bool(sg.getRemoved()) == bool(sn.getRemoved()));
  REQUIRE(bool(sg.getLeft()) == bool(sn.getLeft()));
  if (sn.getRemoved()) checkSeparation(*sn.getRemoved(), *sg.getRemoved(), nativeCells, describedCells, shift);
  if (sn.getLeft()) checkSeparation(*sn.getLeft(), *sg.getLeft(), nativeCells, describedCells, shift);
}

} // namespace

TEST_CASE("prisms: examples load onto NG's grid, saved assemblies and disassemblies on the same cells",
          "[lattice][prismimport]") {
  for (const char * file : EXAMPLES) {
    INFO(file);
    auto nat = raw(file);
    REQUIRE(nat->getGridType()->getType() == gridType_c::GT_LEGACY_TRIANGULAR_PRISM);
    for (cutCubeGrids_e cut : { cutCubeGrids_e::ng, cutCubeGrids_e::native }) {
      // every reader converts prisms, the FLTK GUI's too
      auto ng = puzzle_c::load(file, cut);
      REQUIRE(ng->getGridType()->getType() == gridType_c::GT_TRIANGULAR_PRISM);
      REQUIRE(ng->getNumberOfShapes() == nat->getNumberOfShapes());
      REQUIRE(ng->getNumberOfProblems() == nat->getNumberOfProblems());

      for (unsigned int pr = 0; pr < nat->getNumberOfProblems(); pr++) {
        INFO("problem " << pr);
        const problem_c & pn = *nat->getProblem(pr);
        const problem_c & pg = *ng->getProblem(pr);
        CHECK(pg.getSolveState() == pn.getSolveState());
        REQUIRE(pg.getNumberOfSavedSolutions() == pn.getNumberOfSavedSolutions());
        if (!pn.resultValid() || pn.getNumberOfSavedSolutions() == 0) continue;

        const std::set<cell_t> rn = filledCells(*getResultShape(pn));
        const std::set<cell_t> rg = filledCells(*getResultShape(pg));
        const cell_t lm = lowest(mapped(rn, {0, 0, 0})), lg = lowest(rg);
        const cell_t shift = {lm[0] - lg[0], lm[1] - lg[1], lm[2] - lg[2]};
        REQUIRE(mapped(rn, shift) == rg);

        for (unsigned int s = 0; s < pn.getNumberOfSavedSolutions(); s++) {
          INFO("solution " << s);
          const solution_c & soln = *pn.getSavedSolution(s);
          const solution_c & solg = *pg.getSavedSolution(s);
          CHECK(solg.getAssemblyNumber() == soln.getAssemblyNumber());
          CHECK(solg.getSolutionNumber() == soln.getSolutionNumber());
          const auto sg = solg.getAssembly()->createPieceSpaces(*makeSolverSpec(pg));
          std::vector<piece_s> cn, cg;
          const assembly_c & an = *soln.getAssembly();
          const assembly_c & ag = *solg.getAssembly();
          size_t k = 0;
          for (unsigned int i = 0; i < an.placementCount(); i++) {
            if (!an.isPlaced(i)) continue;
            REQUIRE(k < sg.size());
            // the native piece placed: each cell turned, the hotspot on the position
            const voxel_c & shape = *pn.getPartShape(pn.getPartIdToPieceId(i));
            const cell_t h = nativeTurn(an.getTransformation(i), shape.getHx(), shape.getHy(), shape.getHz());
            std::set<cell_t> placed;
            for (const cell_t & c : filledCells(shape)) {
              const cell_t t = nativeTurn(an.getTransformation(i), c[0], c[1], c[2]);
              placed.insert({t[0] - h[0] + an.getX(i), t[1] - h[1] + an.getY(i), t[2] - h[2] + an.getZ(i)});
            }
            cn.push_back({placed, {an.getX(i), an.getY(i), an.getZ(i)}});
            cg.push_back({filledCells(*sg[k]), {ag.getX(i), ag.getY(i), ag.getZ(i)}});
            CHECK(mapped(cn.back().cells, shift) == cg.back().cells);
            k++;
          }
          REQUIRE(bool(solg.getDisassembly()) == bool(soln.getDisassembly()));
          if (soln.getDisassembly())
            checkSeparation(*soln.getDisassembly(), *solg.getDisassembly(), cn, cg, shift);
        }
      }
    }
  }
}

TEST_CASE("prisms: a converted file saves and loads back unchanged", "[lattice][prismimport][xml]") {
  for (const char * file : EXAMPLES) {
    INFO(file);
    auto ng = puzzle_c::load(file);
    const std::string once = saved(*ng);
    CHECK(once.find("<gridType type=\"1\"") == std::string::npos);
    std::istringstream in(once);
    auto back = puzzle_c::load(in);
    CHECK(back->getGridType()->getType() == gridType_c::GT_TRIANGULAR_PRISM);
    CHECK(saved(*back) == once);
  }
}

TEST_CASE("prisms: a saved disassembly that leaves out an optional piece converts", "[lattice][prismimport]") {
  // the piece used 0 to 1 times is not placed; the disassembly counts it
  std::istringstream in(R"(<?xml version="1.0"?>
<puzzle version="2"><gridType type="1"/><colors/>
 <shapes>
  <voxel x="1" y="1" z="1" type="0">#</voxel>
  <voxel x="2" y="1" z="1" type="0">##</voxel>
  <voxel x="4" y="1" z="1" type="0">####</voxel>
 </shapes>
 <problems><problem state="2" assemblies="1" solutions="1" time="0">
  <shapes><shape id="0" min="0" max="1"/><shape id="1" count="2"/></shapes>
  <result id="2"/><bitmap/>
  <solutions><solution>
   <assembly>x 0 0 0 0 2 0 0 0</assembly>
   <separation><pieces count="2">1 2</pieces>
    <state><dx>0 2</dx><dy>0 0</dy><dz>0 0</dz></state>
    <state><dx>0 2</dx><dy>0 0</dy><dz>20000 0</dz></state>
   </separation>
  </solution></solutions>
 </problem></problems><comment/></puzzle>)");
  auto p = puzzle_c::load(in);
  REQUIRE(p->getGridType()->getType() == gridType_c::GT_TRIANGULAR_PRISM);
  REQUIRE(p->getProblem(0)->getNumberOfSavedSolutions() == 1);
  const solution_c & sol = *p->getProblem(0)->getSavedSolution(0);
  const assembly_c & a = *sol.getAssembly();
  CHECK_FALSE(a.isPlaced(0));
  const separation_c * sep = sol.getDisassembly();
  REQUIRE(sep);
  REQUIRE(sep->getPieceNumber() == 2);
  REQUIRE(sep->getMoves() == 1);
  for (unsigned int i = 0; i < 2; i++) {
    const unsigned int piece = sep->getPieceName(i);
    CHECK(piece == i + 1);
    // the first state is the assembly
    CHECK(sep->getState(0)->getX(i) == a.getX(piece));
    CHECK(sep->getState(0)->getY(i) == a.getY(piece));
    CHECK(sep->getState(0)->getZ(i) == a.getZ(piece));
    CHECK(sep->getState(1)->pieceRemoved(i) == (i == 0));
  }
}

TEST_CASE("prisms: the colours of saved assemblies stay on their cells", "[lattice][prismimport]") {
  // a piece that is symmetric without its colours: the red cells are native
  // cells 0 and 3 in the first solution, 1 and 2 in the second
  std::istringstream in(R"(<?xml version="1.0"?>
<puzzle version="2"><gridType type="1"/><colors><color red="255" green="0" blue="0"/></colors>
 <shapes>
  <voxel x="2" y="1" z="1" type="0">#1#</voxel>
  <voxel x="4" y="1" z="1" type="0">#1###1</voxel>
 </shapes>
 <problems><problem state="1" assemblies="3">
  <shapes><shape id="0" count="2"/></shapes>
  <result id="1"/><bitmap><pair piece="0" result="0"/></bitmap>
  <solutions>
   <solution><assembly>0 0 0 0 3 0 0 3</assembly></solution>
   <solution asmNum="1"><assembly>2 0 0 0 1 0 0 3</assembly></solution>
  </solutions>
 </problem></problems><comment/></puzzle>)");
  auto p = puzzle_c::load(in);
  const problem_c & pr = *p->getProblem(0);
  const voxel_c & result = *getResultShape(pr);
  REQUIRE(pr.getNumberOfSavedSolutions() == 2);
  const std::set<cell_t> all = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}};
  const std::set<cell_t> red[2] = {{{0, 0, 0}, {3, 0, 0}}, {{1, 0, 0}, {2, 0, 0}}};
  const cell_t lm = lowest(mapped(all, {0, 0, 0})), lg = lowest(filledCells(result));
  const cell_t shift = {lm[0] - lg[0], lm[1] - lg[1], lm[2] - lg[2]};
  for (unsigned int s = 0; s < 2; s++) {
    INFO("solution " << s);
    std::set<cell_t> covered, coloured;
    const assembly_c & a = *pr.getSavedSolution(s)->getAssembly();
    for (unsigned int i = 0; i < a.placementCount(); i++) {
      std::unique_ptr<voxel_c> v(p->getGridType()->getVoxel(pr.getPartShape(pr.getPartIdToPieceId(i))));
      REQUIRE(v->transform(a.getTransformation(i)));
      for (const cell_t & c : filledCells(*v)) {
        const cell_t at = {c[0] + a.getX(i) - v->getHx(), c[1] + a.getY(i) - v->getHy(), c[2] + a.getZ(i) - v->getHz()};
        covered.insert(at);
        if (v->getColor(c[0], c[1], c[2])) coloured.insert(at);
      }
    }
    CHECK(covered == mapped(all, shift));
    CHECK(coloured == mapped(red[s], shift));
  }
}
