/* Converting a puzzle to another grid (doConvert(), File > Convert): the
 * problems keep their meaning, not only the shapes theirs.
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/assembler.h"
#include "lib/assembly.h"
#include "lib/converter.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/voxel.h"
#include "lib/solver/solverspec.h"
#include "test_helpers.h"

#include <memory>
#include <utility>

namespace {

struct counter_c : public assembler_cb {
  unsigned int found = 0;
  bool assembly(std::unique_ptr<assembly_c>) override { found++; return true; }
};

unsigned int assemblies(const puzzle_c & p) {
  auto assm = gridType_c::findAssembler(makeSolverSpec(*p.getProblem(0)), bttest::settings());
  REQUIRE(assm);
  REQUIRE(assm->createMatrix(false) == assembler_c::ERR_NONE);
  counter_c cb;
  assm->assemble(&cb);
  return cb.found;
}

/* one cube that must be filled and one that may be, one or two single cubes
 * to fill them with */
std::unique_ptr<puzzle_c> oneOrTwoCubes(void) {
  auto p = std::make_unique<puzzle_c>(new gridType_c(gridType_c::GT_BRICKS));
  const unsigned int result = p->addShape(2, 1, 1), piece = p->addShape(1, 1, 1);
  p->getShape(result)->setState(0, 0, 0, voxel_c::VX_FILLED);
  p->getShape(result)->setState(1, 0, 0, voxel_c::VX_VARIABLE);
  p->getShape(piece)->setState(0, 0, 0, voxel_c::VX_FILLED);
  problem_c * pr = p->getProblem(p->addProblem());
  pr->setResultId(result);
  pr->setShapeMaximum(piece, 2);
  pr->setShapeMinimum(piece, 1);
  return p;
}

} // namespace

TEST_CASE("converting bricks converts the limit on holes with the cells", "[converter]") {
  for (auto [type, cells] : {std::pair{gridType_c::GT_RHOMBIC, 24u}, std::pair{gridType_c::GT_TETRA_OCTA, 5u}}) {
    INFO("to grid " << type);
    auto bricks = oneOrTwoCubes();
    problem_c * pr = bricks->getProblem(0);

    std::unique_ptr<puzzle_c> c(doConvert(bricks.get(), type, cutCubeGrids_e::native));
    REQUIRE(c);
    CHECK(c->getShape(1)->countState(voxel_c::VX_FILLED) == cells);
    CHECK_FALSE(c->getProblem(0)->maxHolesDefined());

    for (unsigned int holes : {0u, 1u}) {
      INFO("holes " << holes);
      pr->setMaxHoles(holes);
      c.reset(doConvert(bricks.get(), type, cutCubeGrids_e::native));
      REQUIRE(c->getProblem(0)->maxHolesDefined());
      CHECK(c->getProblem(0)->getMaxHoles() == holes * cells);
      CHECK(assemblies(*bricks) == holes + 1);
      CHECK(assemblies(*c) == holes + 1);
    }

    // a limit too large for the number is none
    pr->setMaxHoles(0xFFFFFFFE);
    c.reset(doConvert(bricks.get(), type, cutCubeGrids_e::native));
    CHECK_FALSE(c->getProblem(0)->maxHolesDefined());
  }
}
