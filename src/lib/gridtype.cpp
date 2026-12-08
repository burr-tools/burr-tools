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
#include "gridtype.h"

#include "assembler_1.h"
#include "movementcache_0.h"
#include "voxel_0.h"
#include "voxel_2.h"
#include "voxel_3.h"
#include "voxel_4.h"
#include "voxel_cylinder.h"
#include "voxel_lattice.h"
#include "latticegridinfo.h"
#include "symmetries_cylinder.h"
#include "symmetries_lattice.h"
#include "movementcache_cylinder.h"
#include "movementcache_lattice.h"
#include "symmetries_0.h"
#include "symmetries_2.h"
#include "stl_0.h"
#include "stl_2.h"
#include "stl_cylinder.h"
#include "solver/solverspec.h"
#include "solver/sphereturns.h"

#include "../tools/xml.h"

#include <pugixml.hpp>
#include <array>
#include <cmath>
#include <map>
#include <stdlib.h>

using BurrTools::Maths::Vector;
using BurrTools::Maths::Matrix;

namespace {

/** row-major 3x3 entries, as in the rotation tables, as NG's matrix */
Matrix<double> matrixFromArray(const double a[9]) {
  return Matrix<double>(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8]);
}

}

/* every grid gets its registry when it is made (it is small): the sphere
 * turn functions then read it under its lock, never a pointer that another
 * thread may be setting */
gridType_c::gridType_c(const pugi::xml_node & node) : sphereTurns(std::make_unique<sphereTurnRegistry_t>())
{
  xmlRequireNode(node, "gridType");

  const char * typeStr = node.attribute("type").value();

  if (!typeStr[0])
    xmlError(node, "grid type needs a valid 'type' attribute");

  /* checked as a number before it becomes a gridType: a value outside the
   * enumeration is undefined behaviour already when stored (UBSan:
   * "load of value 42, which is not a valid value for type 'gridType'") */
  const int number = atoi(typeStr);
  if (number < GT_BRICKS || number >= GT_NUM_GRIDS
      /* cubes as a described grid exist to cross-check the described grids
       * against the native ones (burrTxt -D); no file holds them */
      || number == GT_DESCRIBED_BRICKS
      /* this tag has no room for the parameters */
      || number == GT_CYLINDER)
    xmlError(node, "puzzle with unknown grid type");
  type = gridType(number);
}

struct gridType_c::sphereTurnRegistry_t {
  mutable std::mutex mtx;
  std::vector<sphereTurn_t> extra;
  std::map<sphereTurn_t, trans_t> extraMap;
};

namespace {

struct tabs2SphereTurns_t {
  std::array<sphereTurn_t, 240> turns;
  std::map<sphereTurn_t, trans_t> byTurn;
};

const tabs2SphereTurns_t & tabs2SphereTurns(void);

} // namespace

gridType_c::gridType_c(const gridType_c & orig)
  : type(orig.type), cyl(orig.cyl), sym(nullptr), sphereTurns(std::make_unique<sphereTurnRegistry_t>())
{
  {
    std::lock_guard<std::mutex> lock(orig.sphereTurns->mtx);
    sphereTurns->extra = orig.sphereTurns->extra;
    sphereTurns->extraMap = orig.sphereTurns->extraMap;
  }
}

void gridType_c::save(xmlWriter_c & xml) const
{
  // the cross-check grid: the reader refuses type 9
  if (type == GT_DESCRIBED_BRICKS)
    bt_te("gridType_c::save: the described cubes are for cross-checks only, no file holds them");
  if (type == GT_CYLINDER)
    bt_te("gridType_c::save: this file format can not hold a cylindrical grid");

  xml.newTag("gridType");

  xml.newAttrib("type", (unsigned long)type);

  xml.endTag("gridType");
}

gridType_c::gridType_c(void) : sphereTurns(std::make_unique<sphereTurnRegistry_t>()) {
  type = GT_BRICKS;
}

gridType_c::gridType_c(gridType gt) : sphereTurns(std::make_unique<sphereTurnRegistry_t>()) {

  type = gt;

  switch (type) {
    case GT_BRICKS:
      break;

    case GT_LEGACY_TRIANGULAR_PRISM:
      break;

    case GT_SPHERES:
      break;

    case GT_RHOMBIC:
      break;

    case GT_TETRA_OCTA:
      break;

    case GT_CYLINDER:
      break;

    default:
      bt_assert(isDescribed(type));
      break;
  }
}

gridType_c::gridType_c(const cylinderGrid_t & cylinder) : type(GT_CYLINDER), cyl(cylinder), sphereTurns(std::make_unique<sphereTurnRegistry_t>()) {
  if (const char * why = cyl.problem())
    bt_te(why);
}

gridType_c::~gridType_c(void) = default;

std::unique_ptr<movementCache_c> gridType_c::getMovementCache(std::shared_ptr<const solverSpec_t> puz) const
{
  switch (type) {
    case GT_BRICKS:           return std::make_unique<movementCache_0_c>(puz);
    case GT_CYLINDER:
      std::call_once(sweepsOnce, [this] { sweeps = std::make_unique<cylinderSweeps_c>(cyl); });
      return std::make_unique<movementCache_cylinder_c>(puz, cyl, *sweeps);
    default:
      if (isDescribed(type) && latticeGridInfo_c::get(type).canDisassemble())
        return std::make_unique<movementCache_lattice_c>(puz, latticeGridInfo_c::get(type));
      return nullptr;
  }
}

voxel_c * gridType_c::getVoxel(unsigned int x, unsigned int y, unsigned int z, voxel_type init) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(x, y, z, this, init);
    // type 1, the native triangular prisms: only read, to be converted (C3)
    case GT_LEGACY_TRIANGULAR_PRISM: return new voxel_0_c(x, y, z, this, init);
    case GT_SPHERES:          return new voxel_2_c(x, y, z, this, init);
    case GT_RHOMBIC:          return new voxel_3_c(x, y, z, this, init);
    case GT_TETRA_OCTA:       return new voxel_4_c(x, y, z, this, init);
    case GT_CYLINDER:         return new voxel_cylinder_c(x, y, z, this, init);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(x, y, z, this, init);
      return 0;
  }
}

voxel_c * gridType_c::getVoxel(const pugi::xml_node & node) const
{
  switch (type) {
    case GT_BRICKS:                  return new voxel_0_c(node, this);
    case GT_LEGACY_TRIANGULAR_PRISM: return new voxel_0_c(node, this);
    case GT_SPHERES:                 return new voxel_2_c(node, this);
    case GT_RHOMBIC:                 return new voxel_3_c(node, this);
    case GT_TETRA_OCTA:              return new voxel_4_c(node, this);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(node, this);
      return 0;
  }
}

voxel_c * gridType_c::getVoxel(const voxel_c & orig) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(orig);
    case GT_LEGACY_TRIANGULAR_PRISM: return new voxel_0_c(orig);
    case GT_SPHERES:          return new voxel_2_c(orig);
    case GT_RHOMBIC:          return new voxel_3_c(orig);
    case GT_TETRA_OCTA:       return new voxel_4_c(orig);
    case GT_CYLINDER:         return new voxel_cylinder_c(orig);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(orig);
      return 0;
  }
}

voxel_c * gridType_c::getVoxel(const voxel_c * orig) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(orig);
    case GT_LEGACY_TRIANGULAR_PRISM: return new voxel_0_c(orig);
    case GT_SPHERES:          return new voxel_2_c(orig);
    case GT_RHOMBIC:          return new voxel_3_c(orig);
    case GT_TETRA_OCTA:       return new voxel_4_c(orig);
    case GT_CYLINDER:         return new voxel_cylinder_c(orig);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(orig);
      return 0;
  }
}

const symmetries_c * gridType_c::getSymmetries(void) const
{
  std::call_once(symOnce, [this] {
    switch(type) {
      case GT_BRICKS:
      case GT_RHOMBIC:
      case GT_TETRA_OCTA:
        sym = std::make_unique<symmetries_0_c>();
        break;
      case GT_LEGACY_TRIANGULAR_PRISM:
        /* type 1 is only read, to be converted (C3): reading checks a
         * transformation against the count, which NG's prism grid shares */
        sym = std::make_unique<symmetries_lattice_c>(latticeGridInfo_c::get(GT_TRIANGULAR_PRISM));
        break;
      case GT_SPHERES:
        sym = std::make_unique<symmetries_2_c>();
        break;
      case GT_CYLINDER:
        sym = std::make_unique<symmetries_cylinder_c>(cyl);
        break;
      default:
        if (isDescribed(type))
          sym = std::make_unique<symmetries_lattice_c>(latticeGridInfo_c::get(type));
        break;
    }
  });

  return sym.get();
}

const char * gridType_c::idName(gridType t)
{
  switch (t) {
    case GT_BRICKS:
    case GT_DESCRIBED_BRICKS:        return "bricks";
    case GT_LEGACY_TRIANGULAR_PRISM:
    case GT_TRIANGULAR_PRISM:        return "triangular-prism";
    case GT_SPHERES:                 return "spheres";
    case GT_RHOMBIC:
    case GT_RHOMBIC_TETRAHEDRA:      return "rhombic-tetrahedra";
    case GT_TETRA_OCTA:
    case GT_OCTAHEDRAL_TETRAHEDRA:   return "octahedral-tetrahedra";
    case GT_HEXAGONAL_PRISM:         return "hexagonal-prism";
    case GT_CAIRO_PRISM:             return "cairo-prism";
    case GT_CYLINDER:                return "cylinder";
    case GT_NUM_GRIDS:               break;
  }
  bt_te("gridType_c::idName: not a grid");
}

std::optional<gridType_c::gridType> gridType_c::fromIdName(std::string_view name)
{
  for (int i = 0; i < GT_NUM_GRIDS; i++) {
    const gridType t = static_cast<gridType>(i);
    if (offeredForNewPuzzles(t) && name == idName(t))
      return t;
  }
  return std::nullopt;
}

unsigned int gridType_c::getCapabilities(void) const
{
  switch (type)
  {
    case GT_BRICKS:           return CAP_ASSEMBLE
                                   | CAP_DISASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_LEGACY_TRIANGULAR_PRISM: return 0;  // only read, to be converted (C3)

    case GT_SPHERES:          return CAP_ASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_RHOMBIC:          return CAP_ASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_TETRA_OCTA:       return CAP_ASSEMBLE
                                   | CAP_STLEXPORT
                                   ;
    case GT_CYLINDER:         return CAP_ASSEMBLE | CAP_DISASSEMBLE | CAP_STLEXPORT;

    /* described grids: assembly; disassembly where the grid has movement
     * directions that are lattice vectors; STL export through the
     * Minkowski mesher with the cells' polyhedra (minkmesh.h) */
    default:
      if (!isDescribed(type)) return 0;
      return CAP_ASSEMBLE | CAP_STLEXPORT | (latticeGridInfo_c::get(type).canDisassemble() ? CAP_DISASSEMBLE : 0);
  }
}

std::unique_ptr<assembler_c> gridType_c::findAssembler(std::shared_ptr<const solverSpec_t> p, const solverSettings_t & settings)
{
  if (assembler_1_c::canHandle(*p)) {
    fprintf(stderr, "using assembler 1\n");
    return std::make_unique<assembler_1_c>(std::move(p), settings);
  }

  return nullptr;
}

stlExporter_c * gridType_c::getStlExporter(void) const
{
  switch (type) {
    case GT_BRICKS:           return new stlExporter_0_c(true);
    case GT_SPHERES:          return new stlExporter_2_c();
    case GT_CYLINDER:         return new stlExporter_cylinder_c();
    case GT_RHOMBIC:          return new stlExporter_0_c();
    case GT_TETRA_OCTA:       return new stlExporter_0_c();
    default: return isDescribed(type) ? new stlExporter_0_c() : 0;
  }
}

namespace {

inline int floorDivInt(int a, int b) {
  bt_assert(b > 0);
  int q = a / b;
  int r = a % b;
  if (r < 0) q--;
  return q;
}

inline int roundNear(double x) {
  return static_cast<int>(x + (x < 0.0 ? -0.5 : 0.5));
}

// Native cube rotation/mirror matrices (shared by GT_BRICKS, GT_RHOMBIC, GT_TETRA_OCTA)
static const int kCubeRotMatrices[][9] = {
#include "tabs_0/rotmatrix.inc"
};
constexpr unsigned int kNumCubeTurns = sizeof(kCubeRotMatrices) / sizeof(kCubeRotMatrices[0]);


// Native sphere rotation/mirror matrices (GT_SPHERES)
static const double kSphereRotMatrices[][9] = {
#include "tabs_2/rotmatrix.inc"
};
constexpr unsigned int kNumSphereTurns = sizeof(kSphereRotMatrices) / sizeof(kSphereRotMatrices[0]);

const tabs2SphereTurns_t & tabs2SphereTurns(void) {
  static const tabs2SphereTurns_t tbl = []() {
    tabs2SphereTurns_t r;
    for (unsigned int i = 0; i < kNumSphereTurns; i++) {
      int64_t m[9];
      for (int k = 0; k < 9; k++)
        m[k] = static_cast<int64_t>(std::llround(kSphereRotMatrices[i][k] * 3.0));
      r.turns[i] = sphereTurn_t::fromMatrix(m, 3);
      r.byTurn.emplace(r.turns[i], static_cast<trans_t>(i));
    }
    return r;
  }();
  return tbl;
}

// Native rhombic (GT_RHOMBIC, period 5): 24 base positions in [0..4]^3
struct rhombicBases_s {
  std::array<Vector<int>, 24> pos{};
  std::array<int8_t, 125> idx{};

  rhombicBases_s() {
    idx.fill(-1);
    int k = 0;
    for (int z = 0; z < 5; z++)
      for (int y = 0; y < 5; y++)
        for (int x = 0; x < 5; x++) {
          int ax = x > 2 ? 4 - x : x;
          int ay = y > 2 ? 4 - y : y;
          int az = z > 2 ? 4 - z : z;
          if (ax != ay && ay != az && ax != az) {
            pos[k] = { x, y, z };
            idx[x + 5 * (y + 5 * z)] = static_cast<int8_t>(k);
            k++;
          }
        }
    bt_assert(k == 24);
  }
};

const rhombicBases_s & rhombicBases() {
  static const rhombicBases_s table;
  return table;
}

// Native tetra-octa (GT_TETRA_OCTA): 10 base positions across even (x in 0..2) and odd (x in 3..5) cubes
constexpr std::array<Vector<int>, 10> kTetraOctaBases = {{
  {1, 1, 1}, {2, 0, 0}, {0, 2, 0}, {0, 0, 2}, {2, 2, 2},
  {4, 1, 1}, {3, 0, 0}, {5, 2, 0}, {3, 2, 2}, {5, 0, 2},
}};

int tetraOctaBaseIndex(int rx, int ry, int rz) {
  for (int k = 0; k < 10; k++)
    if (kTetraOctaBases[k].x() == rx && kTetraOctaBases[k].y() == ry && kTetraOctaBases[k].z() == rz)
      return k;
  return -1;
}

// Exact voxel-space point transform for periodic grids (not GT_SPHERES).
// For GT_RHOMBIC and GT_TETRA_OCTA, negating an axis reflects about the
// cell-period centre (x -> -x - 1), matching voxel_3_c / voxel_4_c's
// padded voxel_0_c::transform().
Vector<int> transformPeriodicVoxel(const gridType_c & gt, Vector<int> v, unsigned int turn) {
  switch (gt.getType()) {
    case gridType_c::GT_BRICKS: {
      const int * rm = kCubeRotMatrices[turn];
      return {
        rm[0] * v.x() + rm[1] * v.y() + rm[2] * v.z(),
        rm[3] * v.x() + rm[4] * v.y() + rm[5] * v.z(),
        rm[6] * v.x() + rm[7] * v.y() + rm[8] * v.z()
      };
    }
    case gridType_c::GT_RHOMBIC:
    case gridType_c::GT_TETRA_OCTA: {
      const int * rm = kCubeRotMatrices[turn];
      const int sx = (rm[0] < 0 || rm[1] < 0 || rm[2] < 0) ? -1 : 0;
      const int sy = (rm[3] < 0 || rm[4] < 0 || rm[5] < 0) ? -1 : 0;
      const int sz = (rm[6] < 0 || rm[7] < 0 || rm[8] < 0) ? -1 : 0;
      return {
        rm[0] * v.x() + rm[1] * v.y() + rm[2] * v.z() + sx,
        rm[3] * v.x() + rm[4] * v.y() + rm[5] * v.z() + sy,
        rm[6] * v.x() + rm[7] * v.y() + rm[8] * v.z() + sz
      };
    }
    default: {
      bt_assert(gt.isDescribed());
      int x = v.x(), y = v.y(), z = v.z();
      const bool ok = latticeGridInfo_c::get(gt.getType()).apply(turn, x, y, z);
      bt_assert(ok);
      (void)ok;
      return { x, y, z };
    }
  }
}

// Precomputed O(1) affine cell transform table for every periodic grid:
// transformCell((n, k), t) = (M[t] * n + shift[t][k], newKind[t][k]).
struct periodicCellTable_s {
  struct turnMap_s {
    int M[9] = {1,0,0, 0,1,0, 0,0,1};
    std::vector<Vector<int>> shift;
    std::vector<uint16_t> newKind;
  };
  std::vector<turnMap_s> turns;

  explicit periodicCellTable_s(gridType_c::gridType t) {
    gridType_c gt(t);
    const unsigned int K = gt.kindCount();
    const unsigned int nt = gt.getSymmetries()->getNumTransformationsMirror();
    turns.resize(nt);

    for (unsigned int tr = 0; tr < nt; tr++) {
      auto & tm = turns[tr];
      tm.shift.resize(K);
      tm.newKind.resize(K);

      for (unsigned int k = 0; k < K; k++) {
        const Vector<int> v0 = gt.cellToVoxel({ {0, 0, 0}, static_cast<uint16_t>(k) });
        const Vector<int> w0 = transformPeriodicVoxel(gt, v0, tr);
        const auto mapped = gt.voxelToCell(w0);
        bt_assert(mapped.has_value());
        tm.shift[k] = mapped->n;
        tm.newKind[k] = mapped->k;
      }

      // Columns of M[tr]: image of lattice basis vectors e0, e1, e2 from base k = 0
      const Vector<int> base0 = gt.cellToVoxel({ {0, 0, 0}, 0 });
      const Vector<int> wBase = transformPeriodicVoxel(gt, base0, tr);
      const auto cBase = gt.voxelToCell(wBase);
      bt_assert(cBase.has_value());

      const Vector<int> basis[3] = { {1, 0, 0}, {0, 1, 0}, {0, 0, 1} };
      for (int j = 0; j < 3; j++) {
        const Vector<int> vj = gt.cellToVoxel({ basis[j], 0 });
        const Vector<int> wj = transformPeriodicVoxel(gt, vj, tr);
        const auto cj = gt.voxelToCell(wj);
        bt_assert(cj.has_value() && cj->k == cBase->k);
        const Vector<int> col = cj->n - cBase->n;
        tm.M[0 * 3 + j] = col.x();
        tm.M[1 * 3 + j] = col.y();
        tm.M[2 * 3 + j] = col.z();
      }
    }
  }
};

const periodicCellTable_s & periodicCellTable(gridType_c::gridType t) {
  static std::once_flag once[gridType_c::GT_NUM_GRIDS];
  static std::unique_ptr<periodicCellTable_s> tables[gridType_c::GT_NUM_GRIDS];
  bt_assert(t != gridType_c::GT_SPHERES && t != gridType_c::GT_CYLINDER && t < gridType_c::GT_NUM_GRIDS);
  std::call_once(once[t], [t] { tables[t] = std::make_unique<periodicCellTable_s>(t); });
  return *tables[t];
}

cellAddr_t cylinderCell(const cylinderGrid_t & cyl, cellAddr_t c, unsigned int turn) {
  const int sector = cyl.turnSector(turn, c.k % cyl.sectors);
  return { { 0, 0, cyl.turnReversesLayers(turn) ? -c.n.z() : c.n.z() },
           static_cast<uint16_t>(c.k - c.k % cyl.sectors + sector) };
}

} // namespace

unsigned int gridType_c::kindCount(void) const {
  switch (type) {
    case GT_BRICKS:           return 1;
    case GT_SPHERES:          return 1;
    case GT_RHOMBIC:          return 24;
    case GT_TETRA_OCTA:       return 10;
    /* Only the axis has translations: every sector of every ring is a kind
     * of its own, so shapes that are equal up to a translation are so along
     * the axis, and a turn about it is a turn */
    case GT_CYLINDER:         return cyl.sectors * cyl.rings();
    default:
      if (isDescribed(type))
        return latticeGridInfo_c::get(type).baseCount();
      bt_te("gridType_c::kindCount: unknown grid type");
  }
}

Vector<int> gridType_c::cellToVoxel(cellAddr_t c) const {
  if (c.k >= kindCount())
    bt_te("gridType_c::cellToVoxel: cell kind out of range");

  switch (type) {
    case GT_BRICKS:
      return c.n;

    case GT_SPHERES:
      return { 2 * c.n.x() + c.n.y() + c.n.z(), c.n.y(), c.n.z() };

    case GT_CYLINDER:
      bt_assert(c.n.x() == 0 && c.n.y() == 0);
      return { (int)(c.k % cyl.sectors), (int)(c.k / cyl.sectors), c.n.z() };

    case GT_RHOMBIC: {
      const Vector<int> & b = rhombicBases().pos[c.k];
      return { 5 * c.n.x() + b.x(), 5 * c.n.y() + b.y(), 5 * c.n.z() + b.z() };
    }

    case GT_TETRA_OCTA: {
      const Vector<int> & b = kTetraOctaBases[c.k];
      return {
        6 * c.n.x() + 3 * c.n.y() + 3 * c.n.z() + b.x(),
        3 * c.n.y() + b.y(),
        3 * c.n.z() + b.z()
      };
    }

    default: {
      bt_assert(isDescribed(type));
      const latticeGridInfo_c & inf = latticeGridInfo_c::get(type);
      const auto b = inf.basePosition(c.k);
      int lx0, ly0, lz0, lx1, ly1, lz1, lx2, ly2, lz2;
      inf.latticeColumn(0, lx0, ly0, lz0);
      inf.latticeColumn(1, lx1, ly1, lz1);
      inf.latticeColumn(2, lx2, ly2, lz2);
      return {
        b[0] + lx0 * c.n.x() + lx1 * c.n.y() + lx2 * c.n.z(),
        b[1] + ly0 * c.n.x() + ly1 * c.n.y() + ly2 * c.n.z(),
        b[2] + lz0 * c.n.x() + lz1 * c.n.y() + lz2 * c.n.z()
      };
    }
  }
}

std::optional<cellAddr_t> gridType_c::voxelToCell(Vector<int> v) const {
  switch (type) {
    case GT_BRICKS:
      return cellAddr_t{ v, 0 };

    case GT_CYLINDER:
      if (v.x() < 0 || v.x() >= (int)cyl.sectors || v.y() < 0 || v.y() >= (int)cyl.rings())
        return std::nullopt;
      return cellAddr_t{ { 0, 0, v.z() }, static_cast<uint16_t>(v.x() + cyl.sectors * v.y()) };

    case GT_SPHERES: {
      if (((v.x() + v.y() + v.z()) & 1) != 0)
        return std::nullopt;
      const int n0 = (v.x() - v.y() - v.z()) / 2;
      return cellAddr_t{ { n0, v.y(), v.z() }, 0 };
    }

    case GT_RHOMBIC: {
      const int nx = floorDivInt(v.x(), 5);
      const int ny = floorDivInt(v.y(), 5);
      const int nz = floorDivInt(v.z(), 5);
      const int rx = v.x() - 5 * nx;
      const int ry = v.y() - 5 * ny;
      const int rz = v.z() - 5 * nz;
      const int8_t k = rhombicBases().idx[rx + 5 * (ry + 5 * rz)];
      if (k < 0)
        return std::nullopt;
      return cellAddr_t{ { nx, ny, nz }, static_cast<uint16_t>(k) };
    }

    case GT_TETRA_OCTA: {
      const int xc = floorDivInt(v.x(), 3);
      const int yc = floorDivInt(v.y(), 3);
      const int zc = floorDivInt(v.z(), 3);
      const int xs = v.x() - 3 * xc;
      const int ys = v.y() - 3 * yc;
      const int zs = v.z() - 3 * zc;
      const int odd = (xc + yc + zc) & 1;
      const int k = tetraOctaBaseIndex(xs + 3 * odd, ys, zs);
      if (k < 0)
        return std::nullopt;
      const int n0 = (xc - yc - zc - odd) / 2;
      return cellAddr_t{ { n0, yc, zc }, static_cast<uint16_t>(k) };
    }

    default: {
      if (!isDescribed(type))
        return std::nullopt;
      const auto [b, e] = latticeGridInfo_c::get(type).decomposeVoxel(v.x(), v.y(), v.z());
      if (b < 0)
        return std::nullopt;
      return cellAddr_t{ { e[0], e[1], e[2] }, static_cast<uint16_t>(b) };
    }
  }
}

Vector<int> gridType_c::latticeToVoxelDelta(Vector<int> dn) const {
  switch (type) {
    case GT_BRICKS:
      return dn;
    case GT_SPHERES:
      return { 2 * dn.x() + dn.y() + dn.z(), dn.y(), dn.z() };
    case GT_CYLINDER:
      bt_assert(dn.x() == 0 && dn.y() == 0);
      return dn;
    case GT_RHOMBIC:
      return { 5 * dn.x(), 5 * dn.y(), 5 * dn.z() };
    case GT_TETRA_OCTA:
      return { 6 * dn.x() + 3 * dn.y() + 3 * dn.z(), 3 * dn.y(), 3 * dn.z() };
    default: {
      bt_assert(isDescribed(type));
      const latticeGridInfo_c & inf = latticeGridInfo_c::get(type);
      int lx0, ly0, lz0, lx1, ly1, lz1, lx2, ly2, lz2;
      inf.latticeColumn(0, lx0, ly0, lz0);
      inf.latticeColumn(1, lx1, ly1, lz1);
      inf.latticeColumn(2, lx2, ly2, lz2);
      return {
        lx0 * dn.x() + lx1 * dn.y() + lx2 * dn.z(),
        ly0 * dn.x() + ly1 * dn.y() + ly2 * dn.z(),
        lz0 * dn.x() + lz1 * dn.y() + lz2 * dn.z()
      };
    }
  }
}

std::optional<Vector<int>> gridType_c::voxelDeltaToLattice(Vector<int> dv) const {
  switch (type) {
    case GT_BRICKS:
      return dv;
    case GT_SPHERES:
      if ((dv.x() + dv.y() + dv.z()) & 1) return std::nullopt;
      return Vector<int>{ (dv.x() - dv.y() - dv.z()) / 2, dv.y(), dv.z() };
    case GT_CYLINDER:
      if (dv.x() != 0 || dv.y() != 0) return std::nullopt;
      return dv;
    case GT_RHOMBIC:
      if (dv.x() % 5 != 0 || dv.y() % 5 != 0 || dv.z() % 5 != 0) return std::nullopt;
      return Vector<int>{ dv.x() / 5, dv.y() / 5, dv.z() / 5 };
    case GT_TETRA_OCTA: {
      if (dv.x() % 3 != 0 || dv.y() % 3 != 0 || dv.z() % 3 != 0) return std::nullopt;
      const int cx = dv.x() / 3, cy = dv.y() / 3, cz = dv.z() / 3;
      if ((cx + cy + cz) & 1) return std::nullopt;
      return Vector<int>{ (cx - cy - cz) / 2, cy, cz };
    }
    default: {
      if (!isDescribed(type)) return std::nullopt;
      int n0 = 0, n1 = 0, n2 = 0;
      if (!latticeGridInfo_c::get(type).decomposeLatticeVector(dv.x(), dv.y(), dv.z(), n0, n1, n2))
        return std::nullopt;
      return Vector<int>{ n0, n1, n2 };
    }
  }
}

std::optional<cellAddr_t> gridType_c::transformCell(cellAddr_t c, unsigned int turn) const {
  const unsigned int nt = (type == GT_SPHERES) ? sphereTurnCount() : getSymmetries()->getNumTransformationsMirror();
  if (turn >= nt)
    bt_te("gridType_c::transformCell: turn out of range");
  if (c.k >= kindCount())
    bt_te("gridType_c::transformCell: cell kind out of range");

  if (type == GT_SPHERES) {
    const Vector<int> v = cellToVoxel(c);
    if (turn >= kNumSphereTurns) {
      const sphereTurn_t st = sphereTurnOf(static_cast<trans_t>(turn));
      const auto mapped = st.apply({ v.x(), v.y(), v.z() });
      if (!mapped)
        return std::nullopt;
      return voxelToCell({ static_cast<int>(mapped->x()), static_cast<int>(mapped->y()), static_cast<int>(mapped->z()) });
    }
    const double * rm = kSphereRotMatrices[turn];
    const double xpn = rm[0] * v.x() + rm[1] * v.y() + rm[2] * v.z();
    const double ypn = rm[3] * v.x() + rm[4] * v.y() + rm[5] * v.z();
    const double zpn = rm[6] * v.x() + rm[7] * v.y() + rm[8] * v.z();
    const int xn = roundNear(xpn);
    const int yn = roundNear(ypn);
    const int zn = roundNear(zpn);
    if (std::fabs(xpn - xn) > 0.01 || std::fabs(ypn - yn) > 0.01 || std::fabs(zpn - zn) > 0.01)
      return std::nullopt;
    return voxelToCell({ xn, yn, zn });
  }

  if (type == GT_CYLINDER)
    return cylinderCell(cyl, c, turn);

  const auto & tm = periodicCellTable(type).turns[turn];
  const Vector<int> n = {
    tm.M[0] * c.n.x() + tm.M[1] * c.n.y() + tm.M[2] * c.n.z() + tm.shift[c.k].x(),
    tm.M[3] * c.n.x() + tm.M[4] * c.n.y() + tm.M[5] * c.n.z() + tm.shift[c.k].y(),
    tm.M[6] * c.n.x() + tm.M[7] * c.n.y() + tm.M[8] * c.n.z() + tm.shift[c.k].z()
  };
  return cellAddr_t{ n, tm.newKind[c.k] };
}

bool gridType_c::transformCells(std::vector<cellEntry_t> & cells, unsigned int turn) const {
  const unsigned int nt = (type == GT_SPHERES) ? sphereTurnCount() : getSymmetries()->getNumTransformationsMirror();
  if (turn >= nt)
    bt_te("gridType_c::transformCells: turn out of range");
  if (cells.empty())
    return true;

  if (type == GT_SPHERES) {
    // Rotate relative to the first cell, matching voxel_2_c::transform:
    // sphere turns are valid per shape depending on inter-ball difference vectors.
    const Vector<int> v0 = cellToVoxel(cells[0].cell);
    if (turn >= kNumSphereTurns) {
      const sphereTurn_t st = sphereTurnOf(static_cast<trans_t>(turn));
      for (auto & e : cells) {
        if (e.cell.k != 0)
          bt_te("gridType_c::transformCells: invalid sphere cell kind");
        const Vector<int> dv = cellToVoxel(e.cell) - v0;
        const auto mapped = st.apply({ dv.x(), dv.y(), dv.z() });
        if (!mapped)
          return false;
        auto addr = voxelToCell({ static_cast<int>(mapped->x()), static_cast<int>(mapped->y()), static_cast<int>(mapped->z()) });
        if (!addr)
          return false;
        e.cell = *addr;
      }
      return true;
    }
    const double * rm = kSphereRotMatrices[turn];
    for (auto & e : cells) {
      if (e.cell.k != 0)
        bt_te("gridType_c::transformCells: invalid sphere cell kind");
      const Vector<int> dv = cellToVoxel(e.cell) - v0;
      const double xpn = rm[0] * dv.x() + rm[1] * dv.y() + rm[2] * dv.z();
      const double ypn = rm[3] * dv.x() + rm[4] * dv.y() + rm[5] * dv.z();
      const double zpn = rm[6] * dv.x() + rm[7] * dv.y() + rm[8] * dv.z();
      const int xn = roundNear(xpn);
      const int yn = roundNear(ypn);
      const int zn = roundNear(zpn);
      if (std::fabs(xpn - xn) > 0.01 || std::fabs(ypn - yn) > 0.01 || std::fabs(zpn - zn) > 0.01)
        return false;
      auto addr = voxelToCell({ xn, yn, zn });
      if (!addr)
        return false;
      e.cell = *addr;
    }
    return true;
  }

  const unsigned int K = kindCount();

  if (type == GT_CYLINDER) {
    for (auto & e : cells) {
      if (e.cell.k >= K)
        bt_te("gridType_c::transformCells: cell kind out of range");
      e.cell = cylinderCell(cyl, e.cell, turn);
    }
    return true;
  }

  const auto & tm = periodicCellTable(type).turns[turn];
  for (auto & e : cells) {
    if (e.cell.k >= K)
      bt_te("gridType_c::transformCells: cell kind out of range");
    const uint16_t k = e.cell.k;
    const Vector<int> & n = e.cell.n;
    e.cell = {
      {
        tm.M[0] * n.x() + tm.M[1] * n.y() + tm.M[2] * n.z() + tm.shift[k].x(),
        tm.M[3] * n.x() + tm.M[4] * n.y() + tm.M[5] * n.z() + tm.shift[k].y(),
        tm.M[6] * n.x() + tm.M[7] * n.y() + tm.M[8] * n.z() + tm.shift[k].z()
      },
      tm.newKind[k]
    };
  }
  return true;
}

std::optional<Vector<int>> gridType_c::transformVoxelOffset(Vector<int> p, Vector<int> ref, unsigned int turn) const {
  const unsigned int nt = (type == GT_SPHERES) ? sphereTurnCount() : getSymmetries()->getNumTransformationsMirror();
  if (turn >= nt)
    bt_te("gridType_c::transformVoxelOffset: turn out of range");

  switch (type) {
    case GT_BRICKS:
    case GT_RHOMBIC:
    case GT_TETRA_OCTA: {
      const Vector<int> d = p - ref;
      const int * rm = kCubeRotMatrices[turn];
      return Vector<int>{
        rm[0] * d.x() + rm[1] * d.y() + rm[2] * d.z(),
        rm[3] * d.x() + rm[4] * d.y() + rm[5] * d.z(),
        rm[6] * d.x() + rm[7] * d.y() + rm[8] * d.z()
      };
    }
    case GT_SPHERES: {
      return sphereTransformOffset(p - ref, static_cast<trans_t>(turn));
    }
    case GT_CYLINDER: {
      // p is a hotspot, which is on the axis and stays there, ref a cell
      const int dir = cyl.turnReversesLayers(turn) ? -1 : 1;
      return Vector<int>{ p.x() - cyl.turnSector(turn, ref.x()), p.y() - ref.y(), dir * (p.z() - ref.z()) };
    }
    default: {
      bt_assert(isDescribed(type));
      const latticeGridInfo_c & inf = latticeGridInfo_c::get(type);
      int px = p.x(), py = p.y(), pz = p.z();
      int rx = ref.x(), ry = ref.y(), rz = ref.z();
      if (!inf.apply(turn, px, py, pz) || !inf.apply(turn, rx, ry, rz))
        return std::nullopt;
      return Vector<int>{ px - rx, py - ry, pz - rz };
    }
  }
}

Matrix<double> gridType_c::physicalTransformMatrix(unsigned int turn) const {
  const unsigned int nt = (type == GT_SPHERES) ? sphereTurnCount() : getSymmetries()->getNumTransformationsMirror();
  if (turn >= nt)
    bt_te("gridType_c::physicalTransformMatrix: turn out of range");

  double m[9];
  switch (type) {
    case GT_BRICKS:
    case GT_RHOMBIC:
    case GT_TETRA_OCTA:
      for (int i = 0; i < 9; i++) m[i] = static_cast<double>(kCubeRotMatrices[turn][i]);
      return matrixFromArray(m);
    case GT_SPHERES:
      sphereTransformMatrix(static_cast<trans_t>(turn), m);
      return matrixFromArray(m);
    case GT_CYLINDER:
      cyl.physicalMatrix(turn, m);
      return matrixFromArray(m);
    default:
      bt_assert(isDescribed(type));
      latticeGridInfo_c::get(type).physicalMatrix(turn, m);
      return matrixFromArray(m);
  }
}

std::optional<trans_t> gridType_c::tableSphereTurn(const sphereTurn_t & turn) const {
  bt_assert(type == GT_SPHERES);
  const auto & base = tabs2SphereTurns();
  if (auto it = base.byTurn.find(turn); it != base.byTurn.end())
    return it->second;
  return std::nullopt;
}

trans_t gridType_c::registerSphereTurn(const sphereTurn_t & turn) const {
  bt_assert(type == GT_SPHERES);
  const auto & base = tabs2SphereTurns();
  if (auto it = base.byTurn.find(turn); it != base.byTurn.end())
    return it->second;
  std::lock_guard<std::mutex> lock(sphereTurns->mtx);
  if (auto it = sphereTurns->extraMap.find(turn); it != sphereTurns->extraMap.end())
    return it->second;
  const size_t idx = kNumSphereTurns + sphereTurns->extra.size();
  if (idx >= TND)
    bt_te("gridType_c::registerSphereTurn: sphere turn table full");
  const trans_t t = static_cast<trans_t>(idx);
  sphereTurns->extra.push_back(turn);
  sphereTurns->extraMap.emplace(turn, t);
  return t;
}

sphereTurn_t gridType_c::sphereTurnOf(trans_t t) const {
  bt_assert(type == GT_SPHERES);
  if (t < kNumSphereTurns)
    return tabs2SphereTurns().turns[t];
  std::lock_guard<std::mutex> lock(sphereTurns->mtx);
  const size_t idx = t - kNumSphereTurns;
  if (idx >= sphereTurns->extra.size())
    bt_te("gridType_c::sphereTurnOf: turn out of range");
  return sphereTurns->extra[idx];
}

unsigned int gridType_c::sphereTurnCount(void) const {
  bt_assert(type == GT_SPHERES);
  std::lock_guard<std::mutex> lock(sphereTurns->mtx);
  return static_cast<unsigned int>(kNumSphereTurns + sphereTurns->extra.size());
}

void gridType_c::sphereTransformMatrix(trans_t t, double m[9]) const {
  bt_assert(type == GT_SPHERES);
  if (t < kNumSphereTurns) {
    for (int i = 0; i < 9; i++)
      m[i] = kSphereRotMatrices[t][i];
    return;
  }
  const sphereTurn_t st = sphereTurnOf(t);
  int64_t im[9];
  int64_t den = 1;
  st.matrix(im, den);
  const double inv = 1.0 / static_cast<double>(den);
  for (int i = 0; i < 9; i++)
    m[i] = static_cast<double>(im[i]) * inv;
}

Vector<int> gridType_c::sphereTransformOffset(Vector<int> d, trans_t t) const {
  bt_assert(type == GT_SPHERES);
  if (t < kNumSphereTurns) {
    double rm[9];
    sphereTransformMatrix(t, rm);
    return Vector<int>{ roundNear(rm[0] * d.x() + rm[1] * d.y() + rm[2] * d.z()),
                        roundNear(rm[3] * d.x() + rm[4] * d.y() + rm[5] * d.z()),
                        roundNear(rm[6] * d.x() + rm[7] * d.y() + rm[8] * d.z()) };
  }

  /* Another turn: in integers, m / den. The callers measure d from different
   * balls of a piece (the assembler from its first cell, voxel_2_c::transform
   * from its first ball), d differing by an even vector; the result must
   * differ by that vector turned, so no rounding error may decide a tie. */
  int64_t m[9], den;
  sphereTurnOf(t).matrix(m, den);
  __int128 num[3];
  int r[3];
  for (int a = 0; a < 3; a++) {
    num[a] = (__int128)m[3 * a] * d.x() + (__int128)m[3 * a + 1] * d.y() + (__int128)m[3 * a + 2] * d.z();
    // the nearest integer: floor((2 num + den) / (2 den)), den > 0
    const __int128 n2 = 2 * num[a] + den, d2 = 2 * (__int128)den;
    __int128 q = n2 / d2;
    if (n2 % d2 != 0 && n2 < 0) q--;
    r[a] = (int)q;
  }
  if (((r[0] + r[1] + r[2]) & 1) != 0) {
    /* Snap to the nearest even-parity FCC point so voxel_2_c::transform's
     * hotspot stays on the packing even when the hotspot is not a filled
     * ball; of equally near ones the first axis, the lower direction */
    int best = 0, bestDir = 1;
    __int128 bestCost = -1;
    for (int a = 0; a < 3; a++)
      for (int dir : {-1, 1}) {
        __int128 cost = (__int128)(r[a] + dir) * den - num[a];
        if (cost < 0) cost = -cost;
        if (bestCost < 0 || cost < bestCost) {
          bestCost = cost;
          best = a;
          bestDir = dir;
        }
      }
    r[best] += bestDir;
  }
  return Vector<int>{ r[0], r[1], r[2] };
}

