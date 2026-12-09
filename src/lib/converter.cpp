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
#include "converter.h"

#include "puzzle.h"
#include "problem.h"
#include "voxel.h"
#include "assembly.h"
#include "solution.h"
#include "symmetries.h"
#include "latticegridinfo.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace {

/* a problem's limit on holes counts cells: when each cell becomes `cells`
 * new ones, so does each hole */
void scaleMaxHoles(problem_c & p, unsigned int cells) {
  if (!p.maxHolesDefined()) return;
  const uint64_t holes = uint64_t(p.getMaxHoles()) * cells;
  if (holes < 0xFFFFFFFF)
    p.setMaxHoles(static_cast<unsigned int>(holes));
  else
    p.setMaxHolesInvalid();
}

/* the native grid one of NG's cut cube grids corresponds to, GT_NUM_GRIDS for none */
gridType_c::gridType nativeCutCube(gridType_c::gridType ng) {
  switch (ng) {
    case gridType_c::GT_RHOMBIC_TETRAHEDRA:    return gridType_c::GT_RHOMBIC;
    case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA: return gridType_c::GT_TETRA_OCTA;
    default:                                   return gridType_c::GT_NUM_GRIDS;
  }
}

bool canConvertNative(gridType_c::gridType src, gridType_c::gridType dst)
{
  return (
          (src == gridType_c::GT_BRICKS && dst == gridType_c::GT_RHOMBIC)
          ||
          (src == gridType_c::GT_BRICKS && dst == gridType_c::GT_TETRA_OCTA)
         );
}

/* do the conversion, if it can't be done (you should check first)
 * nothing will happen.
 * the shapes inside the puzzle will be converted and then the
 * gridtype within the puzzle will be changed
 */
puzzle_c * doConvertNative(const puzzle_c * p, gridType_c::gridType type) {

  if (!canConvertNative(p->getGridType()->getType(), type)) return 0;

  // create a gridType for the target grid
  gridType_c * gt = new gridType_c(type);

  puzzle_c * pNew = new puzzle_c(gt);

  // now convert all shapes
  for (unsigned int i = 0; i < p->getNumberOfShapes(); i++)
  {
    const voxel_c * v = p->getShape(i);

    voxel_c * vn = 0;
    // this is now conversion specific....

    if (p->getGridType()->getType() == gridType_c::GT_BRICKS && type == gridType_c::GT_RHOMBIC)
    {
      vn = gt->getVoxel(v->getX()*5, v->getY()*5, v->getZ()*5, voxel_c::VX_EMPTY);
      vn->skipRecalcBoundingBox(true);

      for (unsigned int x = 0; x < v->getX(); x++)
        for (unsigned int y = 0; y < v->getY(); y++)
          for (unsigned int z = 0; z < v->getZ(); z++) {
            voxel_type st = v->get(x, y, z);

            if (st != 0)
              for (int ax = 0; ax < 5; ax++)
                for (int ay = 0; ay < 5; ay++)
                  for (int az = 0; az < 5; az++)
                    if (vn->validCoordinate(5*x+ax, 5*y+ay, 5*z+az))
                      vn->set(5*x+ax, 5*y+ay, 5*z+az, st);
          }
    }
    else if (p->getGridType()->getType() == gridType_c::GT_BRICKS && type == gridType_c::GT_TETRA_OCTA)
    {
      vn = gt->getVoxel(v->getX()*3, v->getY()*3, v->getZ()*3, voxel_c::VX_EMPTY);
      vn->skipRecalcBoundingBox(true);

      for (unsigned int x = 0; x < v->getX(); x++)
        for (unsigned int y = 0; y < v->getY(); y++)
          for (unsigned int z = 0; z < v->getZ(); z++) {
            voxel_type st = v->get(x, y, z);

            if (st != 0)
              for (int ax = 0; ax < 3; ax++)
                for (int ay = 0; ay < 3; ay++)
                  for (int az = 0; az < 3; az++)
                    if (vn->validCoordinate(3*x+ax, 3*y+ay, 3*z+az))
                      vn->set(3*x+ax, 3*y+ay, 3*z+az, st);
          }
    }
    else
      bt_assert(0);

    vn->skipRecalcBoundingBox(false);
    vn->setName(v->getName());
    vn->setWeight(v->getWeight());
    pNew->addShape(vn);
  }

  // copy over colours
  for (unsigned int i = 0; i < p->colorNumber(); i++)
  {
    unsigned char r, g, b;
    p->getColor(i, &r, &g, &b);
    pNew->addColor(r, g, b);
  }

  // copy comment
  pNew->setComment(p->getComment());
  pNew->setCommentPopup(p->getCommentPopup());

  // create the problems as copies from the old puzzle
  for (unsigned int i = 0; i < p->getNumberOfProblems(); i++)
  {
    const problem_c * prob = p->getProblem(i);
    problem_c * probNew = pNew->getProblem(pNew->addProblem(prob));

    probNew->setName(prob->getName());
    // the cells one cube becomes
    scaleMaxHoles(*probNew, type == gridType_c::GT_RHOMBIC ? 24 : 5);
    // rotation moves exist only on the cube grid: a file holding them on
    // another one does not load (puzzle_c's loader)
    if (type != gridType_c::GT_BRICKS) {
      probNew->setRotations(false);
      probNew->adoptRotationModel(std::nullopt);
    }
  }

  return pNew;
}

} // namespace

bool canConvert(gridType_c::gridType src, gridType_c::gridType dst, cutCubeGrids_e cut)
{
  if (cut == cutCubeGrids_e::native)
    return canConvertNative(src, dst);
  const gridType_c::gridType nat = nativeCutCube(dst);
  return nat != gridType_c::GT_NUM_GRIDS && canConvertNative(src, nat);
}

puzzle_c * doConvert(puzzle_c * p, gridType_c::gridType type, cutCubeGrids_e cut) {

  if (!canConvert(p->getGridType()->getType(), type, cut)) return 0;
  if (cut == cutCubeGrids_e::native)
    return doConvertNative(p, type);

  /* NG's grid: through the native grid, the native conversion, then convertToDescribed() */
  std::unique_ptr<puzzle_c> nat(doConvertNative(p, nativeCutCube(type)));
  bt_assert(nat);
  puzzle_c * res = convertToDescribed(nat.get());
  bt_assert(res && res->getGridType()->getType() == type);
  return res;
}

gridType_c::gridType describedCounterpart(gridType_c::gridType native) {
  switch (native) {
    case gridType_c::GT_BRICKS:           return gridType_c::GT_DESCRIBED_BRICKS;
    case gridType_c::GT_TRIANGULAR_PRISM: return gridType_c::GT_DESCRIBED_TRIANGULAR_PRISM;
    case gridType_c::GT_RHOMBIC:          return gridType_c::GT_RHOMBIC_TETRAHEDRA;
    case gridType_c::GT_TETRA_OCTA:       return gridType_c::GT_OCTAHEDRAL_TETRAHEDRA;
    case gridType_c::GT_SPHERES:
    case gridType_c::GT_HEXAGONAL_PRISM:
    case gridType_c::GT_CAIRO_PRISM:
    case gridType_c::GT_RHOMBIC_TETRAHEDRA:
    case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA:
    case gridType_c::GT_DESCRIBED_BRICKS:
    case gridType_c::GT_DESCRIBED_TRIANGULAR_PRISM:
    case gridType_c::GT_NUM_GRIDS:
      break;
  }
  return gridType_c::GT_NUM_GRIDS;
}

namespace {

/* the NG voxels one of our cells becomes, as NG's importer maps them
 * (import.cpp at fdae7951; checked in step G0 of the grid plan) */
void describedCells(gridType_c::gridType src, int x, int y, int z, std::vector<std::array<int, 3>> & out) {
  out.clear();
  switch (src) {
    case gridType_c::GT_BRICKS:
    case gridType_c::GT_TETRA_OCTA:
      out.push_back({x, y, z});
      break;
    case gridType_c::GT_TRIANGULAR_PRISM: {
      int xn = x + 1;
      int yn = (3 * y + 1) / 2 - (x + y % 2) / 2;
      int zn = -xn - yn;
      out.push_back({xn + z, yn + z, zn + z});
      break;
    }
    case gridType_c::GT_RHOMBIC: {
      /* floored, so that cells below 0 (an old file's assembly may place
       * pieces there) map with the same period */
      auto fdiv = [](int a) { return a >= 0 ? a / 5 : -((-a + 4) / 5); };
      int xr = x - 5 * fdiv(x), yr = y - 5 * fdiv(y), zr = z - 5 * fdiv(z);
      if (xr > 2) xr++;
      if (yr > 2) yr++;
      if (zr > 2) zr++;
      const int bx = 6 * fdiv(x) + xr, by = 6 * fdiv(y) + yr, bz = 6 * fdiv(z) + zr;
      if (xr == 2) { out.push_back({bx, by, bz}); out.push_back({bx + 1, by, bz}); }
      if (yr == 2) { out.push_back({bx, by, bz}); out.push_back({bx, by + 1, bz}); }
      if (zr == 2) { out.push_back({bx, by, bz}); out.push_back({bx, by, bz + 1}); }
      break;
    }
    default:
      bt_assert(0);
  }
}

/* our cube rotation matrices (tabs_0), which bricks, rhombic and tetra-octa
 * share: voxel_3_c and voxel_4_c transform with voxel_0_c's table */
const int cubeMatrices[][9] = {
#include "tabs_0/rotmatrix.inc"
};
constexpr unsigned int numCubeMatrices = sizeof(cubeMatrices) / sizeof(cubeMatrices[0]);
static_assert(numCubeMatrices == 48);

/* the described grid's transformation numbers of a native grid's, empty when
 * the native grid has no table (triangular prisms: their saved assemblies are
 * not converted; only burrTxt -D converts them, for cross-checks) */
std::vector<unsigned char> transformationTable(gridType_c::gridType native) {
  std::vector<unsigned char> res;
  if (native != gridType_c::GT_BRICKS && native != gridType_c::GT_RHOMBIC && native != gridType_c::GT_TETRA_OCTA)
    return res;
  const latticeGridInfo_c & inf = latticeGridInfo_c::get(describedCounterpart(native));
  for (unsigned int t = 0; t < numCubeMatrices; t++)
    res.push_back(inf.transformationWithMatrix(cubeMatrices[t]));
  return res;
}

typedef std::array<int, 3> cell_t;

/* the filled cells of a shape placed as (trans, x, y, z) in an assembly */
std::vector<cell_t> placedCells(const voxel_c & shape, unsigned char trans, int x, int y, int z) {
  std::unique_ptr<voxel_c> pc(shape.getGridType()->getVoxel(&shape));
  if (!pc->transform(trans))
    bt_te("convertToDescribed: a saved assembly has a transformation its grid does not have");
  const int dx = x - pc->getHx(), dy = y - pc->getHy(), dz = z - pc->getHz();
  std::vector<cell_t> res;
  for (unsigned int cz = 0; cz < pc->getZ(); cz++)
    for (unsigned int cy = 0; cy < pc->getY(); cy++)
      for (unsigned int cx = 0; cx < pc->getX(); cx++)
        if (pc->getState(cx, cy, cz) != voxel_c::VX_EMPTY)
          res.push_back({(int)cx + dx, (int)cy + dy, (int)cz + dz});
  return res;
}

/* The placement on the described grid of a piece placed natively as
 * (trans, x, y, z): the native piece's cells go through the importer's map
 * (describedCells) and the shift that moved the problem's result onto the
 * described grid's space; the transformation through the table; the position
 * is where the transformed described piece covers exactly those cells. */
placement_c convertPlacement(gridType_c::gridType src, const voxel_c & nativeShape, const voxel_c & shape,
                             unsigned char trans, int x, int y, int z, const std::vector<unsigned char> & table,
                             const cell_t & shift) {

  if (trans >= table.size() || table[trans] == TND)
    bt_te("convertToDescribed: a saved assembly has a transformation the described grid does not have");

  std::vector<cell_t> target, cells;
  for (const cell_t & c : placedCells(nativeShape, trans, x, y, z)) {
    describedCells(src, c[0], c[1], c[2], cells);
    for (const cell_t & d : cells)
      target.push_back({d[0] - shift[0], d[1] - shift[1], d[2] - shift[2]});
  }

  const unsigned char t = table[trans];
  std::unique_ptr<voxel_c> pc(shape.getGridType()->getVoxel(&shape));
  if (!pc->transform(t))
    bt_te("convertToDescribed: the transformation table names a transformation the grid does not have");
  std::vector<cell_t> got = placedCells(shape, t, pc->getHx(), pc->getHy(), pc->getHz());

  if (target.size() != got.size() || target.empty())
    bt_te("convertToDescribed: a saved assembly's piece does not map onto the described grid");

  // the shift that moves the transformed piece onto the target cells
  cell_t lo1 = target[0], lo2 = got[0];
  for (const cell_t & c : target) for (int k = 0; k < 3; k++) lo1[k] = std::min(lo1[k], c[k]);
  for (const cell_t & c : got)    for (int k = 0; k < 3; k++) lo2[k] = std::min(lo2[k], c[k]);
  const cell_t d = {lo1[0] - lo2[0], lo1[1] - lo2[1], lo1[2] - lo2[2]};
  for (cell_t & c : got) for (int k = 0; k < 3; k++) c[k] += d[k];

  std::sort(target.begin(), target.end());
  std::sort(got.begin(), got.end());
  if (target != got)
    bt_te("convertToDescribed: a saved assembly's piece does not map onto the described grid");

  return placement_c(t, pc->getHx() + d[0], pc->getHy() + d[1], pc->getHz() + d[2]);
}

/* describedCells() repeats: a cell `native` further along an axis maps
 * `described` further along it */
struct period_s { int native, described; };

period_s mapPeriod(gridType_c::gridType src) {
  switch (src) {
    case gridType_c::GT_RHOMBIC:    return {5, 6};
    case gridType_c::GT_TETRA_OCTA: return {6, 6};   // two of its cubes: they alternate
    default:                        return {1, 1};   // bricks, the only other grid with saved assemblies
  }
}

/* convertPlacement() for the many placements of a problem's assemblies. It
 * turns the piece and compares cells, so each (part, transformation,
 * position within a period) is done only once and the others are moved by
 * whole periods from there. */
class placementConverter_c {

  const problem_c & from, & to;
  const gridType_c::gridType src;
  const std::vector<unsigned char> & table;
  const cell_t shift;
  const period_s period;
  std::map<std::array<int, 5>, placement_c> done;

public:

  placementConverter_c(const problem_c & f, const problem_c & t, const std::vector<unsigned char> & tab, const cell_t & sh) :
    from(f), to(t), src(f.getPuzzle().getGridType()->getType()), table(tab), shift(sh), period(mapPeriod(src)) {}

  placement_c operator()(unsigned int part, unsigned char trans, const cell_t & pos) {
    cell_t rest, move;
    for (int k = 0; k < 3; k++) {
      rest[k] = ((pos[k] % period.native) + period.native) % period.native;
      move[k] = (pos[k] - rest[k]) / period.native * period.described;
    }
    const std::array<int, 5> key = {(int)part, trans, rest[0], rest[1], rest[2]};
    auto it = done.find(key);
    if (it == done.end())
      it = done.emplace(key, convertPlacement(src, *from.getPartShape(part), *to.getPartShape(part), trans,
                                              rest[0], rest[1], rest[2], table, shift)).first;
    const placement_c & p = it->second;
    return placement_c(p.getTransformation(), p.getX() + move[0], p.getY() + move[1], p.getZ() + move[2]);
  }
};

} // namespace

unsigned char describedTransformation(gridType_c::gridType native, unsigned int t) {
  const std::vector<unsigned char> table = transformationTable(native);
  return t < table.size() ? table[t] : TND;
}

puzzle_c * convertToDescribed(const puzzle_c * p) {

  const gridType_c::gridType src = p->getGridType()->getType();
  const gridType_c::gridType dst = describedCounterpart(src);
  if (dst == gridType_c::GT_NUM_GRIDS) return nullptr;

  const latticeGridInfo_c & inf = latticeGridInfo_c::get(dst);
  gridType_c * gt = new gridType_c(dst);
  std::unique_ptr<puzzle_c> pNew(new puzzle_c(gt));

  std::vector<cell_t> cells;
  // per shape, the vector its mapped cells were moved by
  std::vector<cell_t> shift;

  for (unsigned int i = 0; i < p->getNumberOfShapes(); i++) {

    const voxel_c * v = p->getShape(i);

    // the cells and their values, in NG's coordinates
    struct cell_s { int x, y, z; voxel_type val; };
    std::vector<cell_s> mapped;
    int mx = INT_MAX, my = INT_MAX, mz = INT_MAX;

    for (unsigned int z = 0; z < v->getZ(); z++)
      for (unsigned int y = 0; y < v->getY(); y++)
        for (unsigned int x = 0; x < v->getX(); x++) {
          const voxel_type st = v->get(x, y, z);
          if (!st) continue;
          describedCells(src, x, y, z, cells);
          for (const auto & c : cells) {
            bt_assert(inf.isVoxel(c[0], c[1], c[2]));
            mapped.push_back({c[0], c[1], c[2], st});
            mx = std::min(mx, c[0]);
            my = std::min(my, c[1]);
            mz = std::min(mz, c[2]);
          }
        }

    voxel_c * vn;
    if (mapped.empty()) {
      // about as large as it was, so there are cells to draw in
      cell_t lo{INT_MAX, INT_MAX, INT_MAX}, hi{INT_MIN, INT_MIN, INT_MIN};
      for (unsigned int z = 0; z < v->getZ(); z++)
        for (unsigned int y = 0; y < v->getY(); y++)
          for (unsigned int x = 0; x < v->getX(); x++) {
            if (!v->validCoordinate(x, y, z)) continue;
            describedCells(src, x, y, z, cells);
            for (const auto & c : cells)
              for (int k = 0; k < 3; k++) {
                lo[k] = std::min(lo[k], c[k]);
                hi[k] = std::max(hi[k], c[k]);
              }
          }
      int vx = 0, vy = 0, vz = 0;
      if (lo[0] <= hi[0])
        inf.alignDown(lo[0], lo[1], lo[2], vx, vy, vz);
      else                                     // no cell in it before either
        hi = {0, 0, 0};
      vn = gt->getVoxel(hi[0] - vx + 1, hi[1] - vy + 1, hi[2] - vz + 1, voxel_c::VX_EMPTY);
      shift.push_back({0, 0, 0});
    } else {
      // move by a lattice vector to non negative coordinates
      int vx, vy, vz;
      inf.alignDown(mx, my, mz, vx, vy, vz);
      shift.push_back({vx, vy, vz});
      int sx = 0, sy = 0, sz = 0;
      for (const auto & c : mapped) {
        sx = std::max(sx, c.x - vx + 1);
        sy = std::max(sy, c.y - vy + 1);
        sz = std::max(sz, c.z - vz + 1);
      }
      vn = gt->getVoxel(sx, sy, sz, voxel_c::VX_EMPTY);
      vn->skipRecalcBoundingBox(true);
      for (const auto & c : mapped)
        vn->set(c.x - vx, c.y - vy, c.z - vz, c.val);
      vn->skipRecalcBoundingBox(false);
    }

    vn->setName(v->getName());
    vn->setWeight(v->getWeight());
    vn->initHotspot();
    pNew->addShape(vn);
  }

  for (unsigned int i = 0; i < p->colorNumber(); i++) {
    unsigned char r, g, b;
    p->getColor(i, &r, &g, &b);
    pNew->addColor(r, g, b);
  }

  pNew->setComment(p->getComment());
  pNew->setCommentPopup(p->getCommentPopup());

  const std::vector<unsigned char> table = transformationTable(src);

  for (unsigned int i = 0; i < p->getNumberOfProblems(); i++) {
    const problem_c * prob = p->getProblem(i);
    problem_c * probNew = pNew->getProblem(pNew->addProblem(prob));
    probNew->setName(prob->getName());
    if (src == gridType_c::GT_RHOMBIC)
      scaleMaxHoles(*probNew, 2);   // one native voxel is two of NG's

    /* The saved assemblies, without disassemblies: the native rhombic and
     * tetra-octa grids have no disassembler, so their files hold none, and a
     * brick disassembly (burrTxt -D, cross-checks only) is found again by
     * solving. Without a transformation table (prisms) or a result, nothing
     * is kept. */
    if (table.empty() || !prob->resultValid()) continue;

    placementConverter_c convert(*prob, *probNew, table, shift[prob->getResultId()]);
    std::vector<std::unique_ptr<solution_c>> sols;
    auto lock = prob->lockSolutions();
    for (unsigned int s = 0; s < prob->getNumberOfSavedSolutions(); s++) {
      const solution_c * sol = prob->getSavedSolution(s);
      const assembly_c * a = sol->getAssembly();
      if (!a) continue;
      auto an = std::make_unique<assembly_c>(gt);
      for (unsigned int pc = 0; pc < a->placementCount(); pc++) {
        if (!a->isPlaced(pc)) {
          an->addNonPlacement();
          continue;
        }
        const unsigned int part = prob->getPartIdToPieceId(pc);
        const placement_c pl = convert(part, a->getTransformation(pc), {a->getX(pc), a->getY(pc), a->getZ(pc)});
        an->addPlacement(pl.getTransformation(), pl.getX(), pl.getY(), pl.getZ());
      }
      sols.push_back(std::make_unique<solution_c>(std::move(an), sol->getAssemblyNumber()));
    }
    probNew->adoptResults(*prob, std::move(sols));
  }

  return pNew.release();
}
