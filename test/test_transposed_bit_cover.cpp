/* Tests of the column-major bit-parallel exact cover engine (TransposedBitCover)
 * and its Constructive Disjunction propagator.
 */
#include <catch2/catch_test_macros.hpp>

#include "lib/assembler.h"
#include "lib/assembler_1.h"
#include "lib/assembly.h"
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
#include <memory>
#include <set>
#include <sstream>
#include <stop_token>
#include <string>
#include <vector>

namespace {

using bttest::ScopedSettings;

class Recorder : public assembler_cb {
public:
  std::multiset<std::string> fingerprints;

  bool assembly(std::unique_ptr<assembly_c> a) override {
    std::string s;
    for (unsigned int i = 0; i < a->placementCount(); i++) {
      s += std::to_string(i);
      if (a->isPlaced(i))
        s += ":" + std::to_string(a->getX(i)) + "," + std::to_string(a->getY(i)) +
             "," + std::to_string(a->getZ(i)) + "," +
             std::to_string(static_cast<unsigned int>(a->getTransformation(i))) + ";";
      else
        s += ":-;";
    }
    fingerprints.insert(std::move(s));
    return true;
  }
};

std::string versionOf(const std::string & xml) {
  size_t tag = xml.find("<assembler");
  REQUIRE(tag != std::string::npos);
  size_t a = xml.find("version=\"", tag);
  REQUIRE(a != std::string::npos);
  a += 9;
  size_t b = xml.find('"', a);
  REQUIRE(b != std::string::npos);
  return xml.substr(a, b - a);
}

std::string contentOf(const std::string & xml) {
  size_t a = xml.find("<assembler");
  REQUIRE(a != std::string::npos);
  a = xml.find('>', a);
  REQUIRE(a != std::string::npos);
  a++;
  size_t b = xml.find("</assembler>", a);
  REQUIRE(b != std::string::npos);
  return xml.substr(a, b - a);
}

std::multiset<std::string> solveAll(const problem_c & problem, const solverSettings_t & settings,
                                    unsigned int threads, bool reduce = false) {
  assembler_1_c assm(makeSolverSpec(problem), settings);
  assm.setNumThreads(threads);
  REQUIRE(assm.createMatrix(false) == assembler_c::ERR_NONE);
  if (reduce)
    assm.reduce();
  Recorder rec;
  assm.assemble(&rec);
  return rec.fingerprints;
}

} // namespace

TEST_CASE("TransposedBitCover: hand-built exact cover with optional columns and range", "[transposed][huang]") {
  // 3 shapes (1 required, 2 optional with min=0 max=1), 4 required voxels, 1 range column (sum=2)
  // Columns: 1(s0 req), 2(s1 opt), 3(s2 opt), 4..7(voxels), 8(range: min=2, max=2)
  for (bool cd : { false, true }) {
    for (vectorIsa_e isa : { VECTOR_SCALAR, VECTOR_AUTO }) {
      solverSettings_t s = bttest::settings();
      s.vector = isa;
      s.constructiveDisjunction = cd;

      auto solver = createTransposedBitCover(8, 3, 16, s);
      solver->setColumnBounds(1, 1, 1, false, true, false, false);
      solver->setColumnBounds(2, 0, 1, false, true, false, false);
      solver->setColumnBounds(3, 0, 1, false, true, false, false);
      for (unsigned int c = 4; c <= 7; c++)
        solver->setColumnBounds(c, 1, 1, true, false, false, false);
      solver->setColumnBounds(8, 2, 2, false, false, true, false);

      // Row 10: s0 covers v4, v5
      solver->addRow(10, 0, 1, 0, 0, {1, 4, 5}, {1, 1, 1});
      // Row 11: s0 covers v4, v6
      solver->addRow(11, 0, 1, 1, 0, {1, 4, 6}, {1, 1, 1});
      // Row 20: s1 covers v6, v7 (range weight 2) -> pairs with Row 10!
      solver->addRow(20, 1, 2, 0, 2, {2, 6, 7, 8}, {1, 1, 1, 2});
      // Row 21: s1 covers v5, v7 (range weight 2) -> pairs with Row 11!
      solver->addRow(21, 1, 2, 1, 2, {2, 5, 7, 8}, {1, 1, 1, 2});
      // Row 30: s2 covers v6, v7 (range weight 2) -> pairs with Row 10!
      solver->addRow(30, 2, 3, 0, 2, {3, 6, 7, 8}, {1, 1, 1, 2});
      // Row 31: s2 covers v5, v7 (range weight 1 -> violates rangeMin=2!)
      solver->addRow(31, 2, 3, 1, 1, {3, 5, 7, 8}, {1, 1, 1, 1});

      std::set<std::vector<unsigned int>> found;
      std::atomic<uint64_t> iters{0};
      std::stop_source ss;
      solver->solve([&](const std::vector<unsigned int> & nodes) {
        std::vector<unsigned int> sorted = nodes;
        std::sort(sorted.begin(), sorted.end());
        found.insert(sorted);
        return true;
      }, ss.get_token(), iters);

      const std::set<std::vector<unsigned int>> expected = {
        {10, 20},
        {10, 30},
        {11, 21},
      };
      CHECK(found == expected);
      CHECK(iters.load() > 0);
      if (isa == VECTOR_SCALAR)
        CHECK(std::string(solver->activeKernel()) == "scalar");
    }
  }
}

TEST_CASE("TransposedBitCover: seedReplays validates valid and invalid seeds", "[transposed][resume]") {
  solverSettings_t s = bttest::settings();
  auto solver = createTransposedBitCover(4, 2, 8, s);
  for (unsigned int c = 1; c <= 4; c++)
    solver->setColumnBounds(c, 1, 1, c > 2, c <= 2, false, false);
  solver->addRow(100, 0, 1, 0, 0, {1, 3}, {1, 1});
  solver->addRow(101, 0, 1, 1, 0, {1, 4}, {1, 1});
  solver->addRow(200, 1, 2, 0, 0, {2, 4}, {1, 1});
  solver->addRow(201, 1, 2, 1, 0, {2, 3}, {1, 1});

  HuangSeed good;
  good.prefix = {100, 200};
  good.pivotShape = {transposed_cover::STEP_SELECT, transposed_cover::STEP_SELECT};
  CHECK(solver->seedReplays(good));

  HuangSeed discardThenSelect;
  discardThenSelect.prefix = {100, 101};
  discardThenSelect.pivotShape = {transposed_cover::STEP_DISCARD, transposed_cover::STEP_SELECT};
  CHECK(solver->seedReplays(discardThenSelect));

  // Conflicting selections (both cover col 1)
  HuangSeed conflict;
  conflict.prefix = {100, 101};
  conflict.pivotShape = {transposed_cover::STEP_SELECT, transposed_cover::STEP_SELECT};
  CHECK_FALSE(solver->seedReplays(conflict));

  // Unknown node id
  HuangSeed unknown;
  unknown.prefix = {999};
  unknown.pivotShape = {transposed_cover::STEP_SELECT};
  CHECK_FALSE(solver->seedReplays(unknown));

  // Non-zero restSkip rejected
  HuangSeed badRest = good;
  badRest.restSkip = 1;
  CHECK_FALSE(solver->seedReplays(badRest));
}

TEST_CASE("TransposedBitCover: matches SimdHuangCover on exact 0/1 and optional-shape puzzles", "[transposed][huang]") {
  auto verifyProblem = [](const problem_c & prob, const std::string & label) {
    INFO(label);
    solverSettings_t huangSettings = bttest::settings();
    huangSettings.transposedCover = false;
    const auto baseline = solveAll(prob, huangSettings, 2, /*reduce=*/true);
    REQUIRE(!baseline.empty());

    // Transposed with CD=1 and CD=0
    for (bool cd : { true, false }) {
      solverSettings_t s = bttest::settings();
      s.transposedCover = true;
      s.constructiveDisjunction = cd;
      CHECK(solveAll(prob, s, 1, true) == baseline);
      CHECK(solveAll(prob, s, 4, true) == baseline);
    }

    // Scalar vs AVX2 vs AVX-512 equivalence
    solverSettings_t sScalar = bttest::settings();
    sScalar.transposedCover = true;
    sScalar.vector = VECTOR_SCALAR;
    CHECK(solveAll(prob, sScalar, 2, true) == baseline);

    if (bttest::settings().avx2()) {
      solverSettings_t sAvx2 = bttest::settings();
      sAvx2.transposedCover = true;
      sAvx2.vector = VECTOR_AVX2;
      CHECK(solveAll(prob, sAvx2, 2, true) == baseline);
    }
  };

  // Tracked example puzzle (always runs in CI): Bermuda qualifies for TransposedBitCover
  {
    auto p = puzzle_c::load("examples/Bermuda.xmpuzzle");
    REQUIRE(p != nullptr);
    const problem_c * prob = p->getProblem(0);
    REQUIRE(prob != nullptr);
    verifyProblem(*prob, "examples/Bermuda.xmpuzzle:0");
  }

  // Optional local corpus puzzle: Lomino Problem 0 (exact 0/1) and Problem 3 (optional shapes + range)
  const char * lominoPath = "puzzles/BTFiles/George Bell/LominoSquareProblems9-15.xmpuzzle";
  if (std::filesystem::exists(lominoPath)) {
    auto p = puzzle_c::load(lominoPath);
    REQUIRE(p != nullptr);
    for (unsigned int prIdx : { 0u, 3u }) {
      const problem_c * prob = p->getProblem(prIdx);
      REQUIRE(prob != nullptr);
      verifyProblem(*prob, "Lomino:" + std::to_string(prIdx));
    }
  }
}

TEST_CASE("TransposedBitCover: parallel donations and save/resume (ptype 4) preserve exact multiset", "[transposed][parallel][resume][save]") {
  const char * lominoPath = "puzzles/BTFiles/George Bell/LominoSquareProblems9-15.xmpuzzle";
  const char * puzzlePath = std::filesystem::exists(lominoPath)
                              ? lominoPath
                              : "examples/Bermuda.xmpuzzle";
  auto p = puzzle_c::load(puzzlePath);
  REQUIRE(p != nullptr);

  const problem_c * prob = p->getProblem(0);
  REQUIRE(prob != nullptr);

  solverSettings_t huangSettings = bttest::settings();
  huangSettings.transposedCover = false;
  const auto baseline = solveAll(*prob, huangSettings, 2, false);
  REQUIRE(!baseline.empty());

  // Forced donations on 4 threads
  {
    solverSettings_t s = bttest::settings();
    s.transposedCover = true;
    s.donate = true;
    s.donateEvery = 1;
    assembler_1_c assm(makeSolverSpec(*prob), s);
    assm.setNumThreads(4);
    REQUIRE(assm.createMatrix(false) == assembler_c::ERR_NONE);
    Recorder rec;
    assm.assemble(&rec);
    CHECK(rec.fingerprints == baseline);
    CHECK(assm.getDonations() > 0);
  }

  // Stop after 1 assembly, serialize (must be ptype 4), restore with CD flipped, and finish
  {
    solverSettings_t s1 = bttest::settings();
    s1.transposedCover = true;
    s1.constructiveDisjunction = true;
    assembler_1_c assm(makeSolverSpec(*prob), s1);
    assm.setNumThreads(1);
    REQUIRE(assm.createMatrix(false) == assembler_c::ERR_NONE);

    Recorder cb1;
    int seen = 0;
    assm.assemble([&](std::unique_ptr<assembly_c> a) -> bool {
      cb1.assembly(std::move(a));
      seen++;
      return false;
    });
    REQUIRE(seen == 1);
    REQUIRE(assm.getFinished() < 1.0f);

    std::string state;
    {
      std::ostringstream str;
      xmlWriter_c xml(str);
      auto [ver, payload] = assm.saveState();
      xml.newTag("assembler");
      xml.newAttrib("version", ver);
      xml.addContent(payload);
      xml.endTag("assembler");
      state = str.str();
    }

    const std::string payload = contentOf(state);
    {
      std::istringstream in(payload);
      unsigned int interrupted = 0, ptype = 0;
      REQUIRE(in >> interrupted);
      REQUIRE(in >> ptype);
      CHECK(interrupted == 1);
      CHECK(ptype == 4);
    }

    // Resume with CD disabled and 4 threads (verifies CD-independent seed semantics!)
    solverSettings_t s2 = bttest::settings();
    s2.transposedCover = false; // resumed run keeps engine 4 from seeds!
    s2.constructiveDisjunction = false;
    assembler_1_c restored(makeSolverSpec(*prob), s2);
    restored.setNumThreads(4);
    REQUIRE(restored.createMatrix(false) == assembler_c::ERR_NONE);
    REQUIRE(restored.setPosition(payload.c_str(), versionOf(state).c_str()) == assembler_c::ERR_NONE);

    Recorder cb2;
    restored.assemble(&cb2);

    auto combined = cb1.fingerprints;
    combined.insert(cb2.fingerprints.begin(), cb2.fingerprints.end());
    CHECK(combined == baseline);
  }
}
