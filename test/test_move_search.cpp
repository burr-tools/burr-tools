/* Tests of the column-major bit-parallel exact cover engine (TransposedBitCover)
 * and its Constructive Disjunction propagator.
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/assembler.h"
#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/cells_cover.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/transposed_bit_cover.h"
#include "lib/voxel.h"
#include "tools/xml.h"
#include "test_helpers.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "test_helpers.h"

#include "lib/assembler.h"
#include "lib/assembly.h"
#include "lib/disassemblerhashes.h"
#include "lib/disassemblernode.h"
#include "lib/gridtype.h"
#include "lib/movementanalysator.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationtables.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

/* The ways to search the moves of a state (solver_config.h) must return the
 * same moves in the same order: the first way to a state wins, so another
 * order would be another disassembly. */

namespace {

struct collect_c : public assembler_cb {
  std::vector<std::unique_ptr<assembly_c>> found;
  size_t most;
  explicit collect_c(size_t m) : most(m) {}
  bool assembly(std::unique_ptr<assembly_c> a) override {
    found.push_back(std::move(a));
    return found.size() < most;
  }
};

/* everything a move says */
std::vector<int> record(const disassemblerNode_c & n) {
  std::vector<int> r = { (int)n.getDirection(), n.getAmount(), (int)n.getWaylength(), (int)n.hash() };
  for (unsigned int i = 0; i < n.getPiecenumber(); i++)
    r.insert(r.end(), { n.getX(i), n.getY(i), n.getZ(i), (int)n.getTrans(i) });
  return r;
}

using moves_t = std::vector<std::vector<int>>;

void release(disassemblerNode_c * n) {
  if (n->decRefCount())
    delete n;
}

struct variant_t {
  std::string name;
  std::unique_ptr<movementAnalysator_c> analysator;
};

/* Breadth first from start, every variant on every state, each keeping what
 * it remembers of the states before; the reference starts anew each time. */
void walk(const problem_c & problem, const solverSettings_t & plain, std::vector<variant_t> & variants,
          std::shared_ptr<rotationContext_c> context, disassemblerNode_c * start,
          const std::vector<unsigned int> & pieces, size_t maxStates) {

  std::vector<disassemblerNode_c *> states = { start };
  for (size_t at = 0; at < states.size(); at++) {
    INFO("state " << at);
    moves_t expected;
    {
      movementAnalysator_c reference(makeSolverSpec(problem), plain, context);
      reference.init_find(states[at], pieces);
      while (disassemblerNode_c * n = reference.find()) {
        expected.push_back(record(*n));
        bool known = n->is_separation() || states.size() >= maxStates;
        for (size_t k = 0; k < states.size() && !known; k++)
          known = *states[k] == *n;
        if (known)
          release(n);
        else
          states.push_back(n);
        // a free piece slides unit by unit up to "infinity"
        if (expected.size() >= 3000)
          break;
      }
    }
    for (variant_t & v : variants) {
      INFO(v.name);
      v.analysator->init_find(states[at], pieces);
      moves_t got;
      while (got.size() < 3000) {
        disassemblerNode_c * n = v.analysator->find();
        if (!n)
          break;
        got.push_back(record(*n));
        release(n);
      }
      CHECK(got == expected);
    }

    /* told of the states known already, find() leaves out moves to them
     * alone, and all slides to them */
    std::array<nodeHash, 2> known;
    for (size_t k = 0; k < states.size(); k++)
      known[k % 2].insert(states[k]);
    auto isKnown = [&](const disassemblerNode_c & n) { return known[0].contains(&n) || known[1].contains(&n); };
    moves_t unknown;
    {
      movementAnalysator_c all(makeSolverSpec(problem), plain, context);
      all.init_find(states[at], pieces);
      for (size_t k = 0; k < expected.size(); k++) {
        disassemblerNode_c * n = all.find();
        REQUIRE(n != nullptr);
        if (!isKnown(*n))
          unknown.push_back(record(*n));
        release(n);
      }
    }
    movementAnalysator_c skipping(makeSolverSpec(problem), bttest::settings(), context);
    skipping.init_find(states[at], pieces, known);
    moves_t got;
    unsigned int knownSlides = 0;
    while (got.size() < unknown.size() || expected.size() < 3000) {
      disassemblerNode_c * n = skipping.find();
      if (!n)
        break;
      if (!isKnown(*n))
        got.push_back(record(*n));
      else if (!n->isRotation())
        knownSlides++;
      release(n);
    }
    CHECK(got == unknown);
    CHECK(knownSlides == 0);
  }
  for (auto it = states.rbegin(); it != states.rend(); ++it)
    release(*it);
}

solverSettings_t plainSettings() {
  solverSettings_t s = bttest::settings();
  s.pairReuse = false;
  s.groupMasks = false;
  s.skipKnownStates = false;
  s.vector = VECTOR_SCALAR;
  return s;
}

std::vector<variant_t> makeVariants(const problem_c & problem, std::shared_ptr<rotationContext_c> context) {
  std::vector<variant_t> variants;
  auto add = [&](const std::string & name, const solverSettings_t & s) {
    variants.push_back({ name, std::make_unique<movementAnalysator_c>(makeSolverSpec(problem), s, context) });
  };
  add("default", bttest::settings());
  solverSettings_t s = plainSettings();
  s.pairReuse = true;
  add("pair reuse", s);
  s.pairReuse = false;
  s.groupMasks = true;
  add("group masks, scalar", s);
  s.pairReuse = true;
  s.vector = VECTOR_AVX2;
  if (s.avx2())
    add("group masks, avx2", s);
  return variants;
}

} // namespace

TEST_CASE("every way to search the moves of a state finds the same in the same order", "[disasm][movement][variants]") {
  const std::string name = GENERATE("CubeInCage", "PelikanBurr", "SolidSixPieceBurrs", "Dereks_Dozen",
                                    "Prisgon", "HexSticks", "FourPieceTetrahedron", "DiagonalCube");
  INFO(name);
  std::unique_ptr<puzzle_c> puzzle = puzzle_c::load("examples/" + name + ".xmpuzzle");
  REQUIRE(puzzle != nullptr);
  const problem_c & problem = *puzzle->getProblem(0);

  std::unique_ptr<assembler_c> assm(puzzle->getGridType()->findAssembler(makeSolverSpec(problem), bttest::settings()));
  REQUIRE(assm != nullptr);
  REQUIRE(assm->createMatrix(false) == assembler_c::ERR_NONE);
  collect_c assemblies(3);
  assm->assemble(&assemblies);
  REQUIRE(!assemblies.found.empty());

  // kept through all assemblies and piece subsets, like in a solve
  std::vector<variant_t> variants = makeVariants(problem, nullptr);
  for (const auto & a : assemblies.found) {
    std::vector<unsigned int> pieces;
    for (unsigned int j = 0; j < a->placementCount(); j++)
      if (a->isPlaced(j))
        pieces.push_back(j);

    walk(problem, plainSettings(), variants, nullptr, disassemblerNode_c::create(a.get()), pieces, 25);

    // the same without one piece, as after a removal
    for (size_t gone = 0; gone < pieces.size() && gone < 3 && pieces.size() > 2; gone++) {
      std::vector<unsigned int> rest = pieces;
      rest.erase(rest.begin() + gone);
      disassemblerNode_c * start = disassemblerNode_c::create(rest.size());
      for (size_t i = 0; i < rest.size(); i++)
        start->set(i, a->getX(rest[i]), a->getY(rest[i]), a->getZ(rest[i]), a->getTransformation(rest[i]));
      walk(problem, plainSettings(), variants, nullptr, start, rest, 6);
    }
  }
}

TEST_CASE("every way to search the moves of a state finds the same turns", "[disasm][movement][variants][rotations]") {
  std::unique_ptr<puzzle_c> puzzle = puzzle_c::load("examples/AAA_most_rotations.xmpuzzle");
  REQUIRE(puzzle != nullptr);
  const problem_c & problem = *puzzle->getProblem(0);
  std::unique_ptr<assembler_c> assm(puzzle->getGridType()->findAssembler(makeSolverSpec(problem), bttest::settings()));
  REQUIRE(assm != nullptr);
  REQUIRE(assm->createMatrix(false) == assembler_c::ERR_NONE);
  collect_c assemblies(1);
  assm->assemble(&assemblies);
  REQUIRE(assemblies.found.size() == 1);
  const assembly_c & a = *assemblies.found[0];

  rotationSettings_t rotation;
  rotation.mode = ROTATION_FAST;
  std::shared_ptr<rotationContext_c> context = rotationContextFor(makeSolverSpec(problem), rotation);
  REQUIRE(context != nullptr);

  std::vector<unsigned int> pieces;
  for (unsigned int j = 0; j < a.placementCount(); j++)
    pieces.push_back(j);
  std::vector<variant_t> variants = makeVariants(problem, context);
  walk(problem, plainSettings(), variants, context, disassemblerNode_c::create(&a), pieces, 25);
}
