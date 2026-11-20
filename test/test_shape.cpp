#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solver/shape.h"
#include "lib/voxel.h"
#include "test_helpers.h"

#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using BurrTools::Maths::Vector;
using BurrTools::Maths::Matrix;

namespace {

std::vector<gridType_c::gridType> allGridTypes() {
  return {
    gridType_c::GT_BRICKS,
    gridType_c::GT_TRIANGULAR_PRISM,
    gridType_c::GT_SPHERES,
    gridType_c::GT_RHOMBIC,
    gridType_c::GT_TETRA_OCTA,
    gridType_c::GT_HEXAGONAL_PRISM,
    gridType_c::GT_CAIRO_PRISM,
    gridType_c::GT_RHOMBIC_TETRAHEDRA,
    gridType_c::GT_OCTAHEDRAL_TETRAHEDRA,
    gridType_c::GT_DESCRIBED_BRICKS,
    gridType_c::GT_DESCRIBED_TRIANGULAR_PRISM,
  };
}

} // namespace

TEST_CASE("NG's vectors order totally, for cell addresses in ordered containers", "[shape][math]") {
  const Vector<int> a{ 1, -2, 3 };
  CHECK(a < Vector<int>{ 2, -9, -9 });
  CHECK(a < Vector<int>{ 1, -1, -9 });
  CHECK(a < Vector<int>{ 1, -2, 4 });
  CHECK_FALSE(a < a);
  CHECK((a <=> Vector<int>{ 1, -2, 3 }) == 0);
  CHECK(cellAddr_t{ a, 1 } < cellAddr_t{ a, 2 });
  CHECK(cellAddr_t{ a, 2 } < cellAddr_t{ Vector<int>{ 1, -2, 4 }, 0 });
}

TEST_CASE("(n, k) cell addressing is a total bijection on every grid", "[shape][grid]") {
  for (gridType_c::gridType gtEnum : allGridTypes()) {
    DYNAMIC_SECTION("gridType " << static_cast<int>(gtEnum)) {
      gridType_c gt(gtEnum);
      std::unique_ptr<voxel_c> probe(gt.getVoxel(1, 1, 1, voxel_c::VX_EMPTY));
      const unsigned int K = gt.kindCount();
      REQUIRE(K >= 1);

      // 1. Every (n, k) with 0 <= k < K maps to a valid voxel coordinate and round-trips.
      // Note: legacy voxel_3_c::validCoordinate uses signed `% 5` and is only
      // defined for non-negative coordinates; (n, k) handles all signs cleanly.
      for (int nz = -2; nz <= 2; nz++)
        for (int ny = -2; ny <= 2; ny++)
          for (int nx = -2; nx <= 2; nx++)
            for (unsigned int k = 0; k < K; k++) {
              const cellAddr_t c{ { nx, ny, nz }, static_cast<uint16_t>(k) };
              const Vector<int> v = gt.cellToVoxel(c);
              if (gtEnum != gridType_c::GT_RHOMBIC || (v.x() >= 0 && v.y() >= 0 && v.z() >= 0))
                CHECK(probe->validCoordinate(v.x(), v.y(), v.z()));
              const auto back = gt.voxelToCell(v);
              REQUIRE(back.has_value());
              CHECK(*back == c);
            }

      // 2. Every voxel coordinate in [-6..6]^3 maps iff validCoordinate() is true.
      const int lo = (gtEnum == gridType_c::GT_RHOMBIC) ? 0 : -6;
      const int hi = (gtEnum == gridType_c::GT_RHOMBIC) ? 10 : 6;
      for (int z = lo; z <= hi; z++)
        for (int y = lo; y <= hi; y++)
          for (int x = lo; x <= hi; x++) {
            const bool valid = probe->validCoordinate(x, y, z);
            const auto cell = gt.voxelToCell({ x, y, z });
            CHECK(cell.has_value() == valid);
            if (cell) {
              CHECK(cell->k < K);
              CHECK(gt.cellToVoxel(*cell) == Vector<int>{ x, y, z });
            }
          }

      // 3. Lattice translations match onGrid() and commute with cellToVoxel().
      for (int dz = -2; dz <= 2; dz++)
        for (int dy = -2; dy <= 2; dy++)
          for (int dx = -2; dx <= 2; dx++) {
            const Vector<int> dn{ dx, dy, dz };
            const Vector<int> dv = gt.latticeToVoxelDelta(dn);
            CHECK(probe->onGrid(dv.x(), dv.y(), dv.z()));
            const auto back = gt.voxelDeltaToLattice(dv);
            REQUIRE(back.has_value());
            CHECK(*back == dn);

            const cellAddr_t c{ { 1, -1, 2 }, static_cast<uint16_t>(K - 1) };
            CHECK(gt.cellToVoxel(c.translated(dn)) == gt.cellToVoxel(c) + dv);
          }

      // 4. Non-onGrid voxel deltas are rejected by voxelDeltaToLattice().
      for (int z = -5; z <= 5; z++)
        for (int y = -5; y <= 5; y++)
          for (int x = -5; x <= 5; x++) {
            const bool on = probe->onGrid(x, y, z);
            const auto lat = gt.voxelDeltaToLattice({ x, y, z });
            CHECK(lat.has_value() == on);
            if (lat)
              CHECK(gt.latticeToVoxelDelta(*lat) == Vector<int>{ x, y, z });
          }

      // 5. Out-of-range k throws unconditionally.
      CHECK_THROWS_AS(gt.cellToVoxel({ { 0, 0, 0 }, static_cast<uint16_t>(K) }), assert_exception);
    }
  }
}

TEST_CASE("shape_c operations match voxel_c on every grid type", "[shape][grid]") {
  for (gridType_c::gridType gtEnum : allGridTypes()) {
    DYNAMIC_SECTION("gridType " << static_cast<int>(gtEnum)) {
      gridType_c gt(gtEnum);
      const unsigned int K = gt.kindCount();

      // Build a small asymmetric shape over (n, k) with mixed states and colours.
      shape_c s;
      s.set({ { 0, 0, 0 }, 0 }, cellState_e::Filled, 1);
      s.set({ { 1, 0, 0 }, 0 }, cellState_e::Filled, 0);
      s.set({ { 0, 1, 0 }, static_cast<uint16_t>(K > 1 ? 1 : 0) }, cellState_e::Filled, 2);
      s.set({ { 0, 0, 1 }, 0 }, cellState_e::Variable, 0);

      CHECK(s.size() == 4);
      CHECK(s.filledCount() == 3);
      CHECK(s.variableCount() == 1);

      // Normalisation and translation invariance
      const shape_c shifted = s.translated({ 3, -2, 5 });
      CHECK(s.equalUpToTranslation(shifted, true));
      CHECK(s.normalised() == shifted.normalised());

      Vector<int> shift{};
      const shape_c norm = shifted.normalised(&shift);
      CHECK(norm.translated(shift) == shifted);

      // Round-trip through dense voxel_c storage
      auto v = s.toVoxel(gt);
      REQUIRE(v != nullptr);
      const shape_c roundtripped = shape_c::fromVoxel(*v);
      CHECK(roundtripped.equalUpToTranslation(s, true));

      // Every grid transformation matches voxel_c::transform() up to lattice translation
      const unsigned int nt = gt.getSymmetries()->getNumTransformationsMirror();
      for (unsigned int tr = 0; tr < nt; tr++) {
        std::unique_ptr<voxel_c> vt(gt.getVoxel(v.get()));
        const bool vOk = vt->transform(tr);
        const auto sTr = roundtripped.transformed(gt, tr);
        CHECK(sTr.has_value() == vOk);
        if (vOk && sTr) {
          const shape_c vtShape = shape_c::fromVoxel(*vt);
          CHECK(sTr->equalUpToTranslation(vtShape, true));

          // Check physical transform matrix matches voxel_c::getTransformMatrix
          double vm[9];
          vt->getTransformMatrix(tr, vm);
          const Matrix<double> pm = gt.physicalTransformMatrix(tr);
          for (int i = 0; i < 9; i++)
            CHECK(pm[i] == Catch::Approx(vm[i]).margin(1e-9));
        }
      }

      // symmetries() and selfSymmetries() match voxel_c::selfSymmetries() (which respects colours)
      const symmetries_t vsym = v->selfSymmetries();
      CHECK(roundtripped.selfSymmetries(gt) == vsym);
      std::vector<unsigned int> expectedTurns;
      for (unsigned int tr = 0; tr < nt; tr++)
        if (gt.getSymmetries()->symmetrieContainsTransformation(vsym, tr))
          expectedTurns.push_back(tr);
      CHECK(roundtripped.symmetries(gt, true) == expectedTurns);
    }
  }
}

TEST_CASE("shape_c matches voxel_c across bundled example puzzles", "[shape]") {
  const std::vector<std::string> files = {
    "examples/PelikanBurr.xmpuzzle",
    "examples/Bermuda.xmpuzzle",
    "examples/Prisgon.xmpuzzle",
    "examples/BallRoom.xmpuzzle",
    "examples/HexSticks.xmpuzzle",
    "examples/AugmentedSecondStellation.xmpuzzle",
    "examples/FourPieceTetrahedron.xmpuzzle",
    "examples/CubeInCage.xmpuzzle",
  };

  for (const auto & path : files) {
    DYNAMIC_SECTION(path) {
      auto p = puzzle_c::load(path);
      REQUIRE(p != nullptr);
      const gridType_c & gt = *p->getGridType();
      const unsigned int nt = gt.getSymmetries()->getNumTransformations();

      for (unsigned int si = 0; si < p->getNumberOfShapes(); si++) {
        const voxel_c * v = p->getShape(si);
        REQUIRE(v != nullptr);
        const shape_c s = shape_c::fromVoxel(*v);

        CHECK(s.filledCount() == v->countState(voxel_c::VX_FILLED));
        CHECK(s.variableCount() == v->countState(voxel_c::VX_VARIABLE));
        CHECK(s.selfSymmetries(gt) == v->selfSymmetries());

        // Check round-trip toVoxel -> identicalInBB
        auto vBack = s.toVoxel(gt);
        CHECK(v->identicalInBB(vBack.get(), true));

        // Sample rotations and check hotspot offset formula matches voxel_c::transform
        const unsigned int step = (nt > 24) ? 10 : 3;
        for (unsigned int tr = 0; tr < nt; tr += step) {
          std::unique_ptr<voxel_c> vt(gt.getVoxel(v));
          const bool ok = vt->transform(tr);
          const auto st = s.transformed(gt, tr);
          CHECK(st.has_value() == ok);
          if (ok && st && !s.empty()) {
            const shape_c vtShape = shape_c::fromVoxel(*vt);
            CHECK(st->equalUpToTranslation(vtShape, true));

            // Verify transformVoxelOffset reproduces voxel_c's transformed hotspot relative to anchor
            const Vector<int> origH{ v->getHx(), v->getHy(), v->getHz() };
            const Vector<int> origA = gt.cellToVoxel(s.cells().front().cell);
            const auto off = gt.transformVoxelOffset(origH, origA, tr);
            REQUIRE(off.has_value());

            // Find where origA landed inside vt:
            // Compare via shape cells: vt's hotspot minus the image of origA
            const Vector<int> vtH{ vt->getHx(), vt->getHy(), vt->getHz() };
            // For every cell in s, its transformed coordinate in vt is vtAnchor + (st_cell_vox - st_anchor_vox);
            // here check specifically when tr == 0 or via matching cell position in vt.
            if (gt.getType() != gridType_c::GT_SPHERES) {
              const auto mappedA = gt.transformCell(s.cells().front().cell, tr);
              REQUIRE(mappedA.has_value());
              const Vector<int> dn = vtShape.cells().front().cell.n - st->cells().front().cell.n;
              const Vector<int> vtA = gt.cellToVoxel(mappedA->translated(dn));
              CHECK(vtH - vtA == *off);
            }
          }
        }
      }
    }
  }
}

TEST_CASE("shape: positions that are no cells are emptied when a file is read", "[shape][xml]") {
  /* a row of filled positions, which on these grids are not all cells: the
   * solver's shapes have no place for the others */
  for (const char * type : {"2", "3", "4"}) {
    INFO("grid type " << type);
    std::istringstream in(std::string("<?xml version=\"1.0\"?><puzzle version=\"2\"><gridType type=\"") + type +
      "\"/><colors/><shapes><voxel x=\"7\" y=\"1\" z=\"1\" type=\"0\">#######</voxel></shapes><problems/></puzzle>");
    auto p = puzzle_c::load(in);
    REQUIRE(p);
    REQUIRE(p->getNumberOfShapes() == 1);
    const voxel_c & v = *p->getShape(0);
    for (unsigned int z = 0; z < v.getZ(); z++)
      for (unsigned int y = 0; y < v.getY(); y++)
        for (unsigned int x = 0; x < v.getX(); x++)
          if (!v.isEmpty(x, y, z)) CHECK(v.validCoordinate(x, y, z));
    CHECK_NOTHROW(shape_c::fromVoxel(v));
    if (p->getGridType()->getType() == gridType_c::GT_SPHERES)
      CHECK(v.countState(voxel_c::VX_FILLED) == 4);
  }
}
