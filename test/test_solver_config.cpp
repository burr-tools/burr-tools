#include <catch2/catch_test_macros.hpp>

#include "lib/solver_config.h"
#include "test_helpers.h"

#include <stdexcept>
#include <string>

using bttest::ScopedEnv;

namespace {

/* every variable resolve() reads and the names 0.8 shipped, unset for the
 * scope, so that none from the shell reaches these tests */
struct CleanEnv {
  ScopedEnv vars[36] = {
    { "BURRTOOLS_THREADS", nullptr }, { "BURRTOOLS_BITPARALLEL", nullptr },
    { "BURRTOOLS_RANGE_SYMBREAK", nullptr },
    { "BURRTOOLS_VECTOR", nullptr }, { "BURRTOOLS_DISASM_VECTOR", nullptr }, { "BURRTOOLS_CLOSURE16", nullptr }, { "BURRTOOLS_PAIR_REUSE", nullptr }, { "BURRTOOLS_GROUP_MASKS", nullptr }, { "BURRTOOLS_SKIP_KNOWN_STATES", nullptr }, { "BURRTOOLS_SHARED_MOVEMENT_CACHE", nullptr }, { "BURRTOOLS_COVER_PRECHECK", nullptr },
    { "BURRTOOLS_TRANSPOSED_COVER", nullptr }, { "BURRTOOLS_CONSTRUCTIVE_DISJUNCTION", nullptr }, { "BURRTOOLS_LAST_PIECE_SCAN", nullptr }, { "BURRTOOLS_ROW_ORDER", nullptr },
    { "BURRTOOLS_DISASM_POOL", nullptr }, { "BURRTOOLS_HUANG_MEM_MB", nullptr },
    { "BURRTOOLS_DONATE", nullptr },
    { "BURRTOOLS_THREAD_BUDGET", nullptr }, { "BURRTOOLS_ROT_MODE", nullptr },
    { "BURRTOOLS_ROT_STATS", nullptr }, { "BURRTOOLS_ROT_CLOSED_FORM", nullptr }, { "BURRTOOLS_ROT_PIVOT_ROWS", nullptr }, { "BURRTOOLS_ROT_BUCKETS", nullptr },
    { "BURRTOOLS_NO_SIMD", nullptr }, { "BURRTOOLS_NO_VECTOR", nullptr },
    { "BURRTOOLS_NO_AVX2", nullptr }, { "BURRTOOLS_NO_NEON", nullptr },
    { "BURRTOOLS_NO_AVX512", nullptr }, { "BURRTOOLS_NO_DISASM_SIMD", nullptr },
    { "BURRTOOLS_NO_DISASM_POOL", nullptr }, { "BURRTOOLS_NO_DONATE", nullptr },
    { "BURRTOOLS_SPLIT_BREADTH_FIRST", nullptr }, { "BURRTOOLS_NO_BUDGET", nullptr },
    { "BURRTOOLS_SPLIT_ORDER", nullptr },
    { "BURRTOOLS_MERGE_COLUMNS", nullptr },
  };
};

std::string errorOf(const solverConfig_t & config) {
  try {
    config.resolve();
  } catch (const std::invalid_argument & e) {
    return e.what();
  }
  return "";
}

}

TEST_CASE("solver settings: defaults without a choice or an environment", "[config]") {
  CleanEnv clean;
  const solverSettings_t s = solverConfig_t{}.resolve();
  const solverSettings_t d;
  CHECK(s.threads == 0);
  CHECK(s.bitParallel);
  CHECK(s.rangeSymmetryBreaker);
  CHECK(s.mergeColumns);
  CHECK(s.vector == VECTOR_AUTO);
  CHECK(s.disassemblerVector);
  CHECK(s.closure16);
  CHECK(s.pairReuse);
  CHECK(s.groupMasks);
  CHECK(s.skipKnownStates);
  CHECK(s.rotation.model.closedForm);
  CHECK(s.rotation.pivotRows);
  CHECK(s.rotation.decide.buckets);
  CHECK(s.sharedMovementCache);
  CHECK(s.coverPrecheck);
  CHECK(s.transposedCover);
  CHECK(s.constructiveDisjunction);
  CHECK(s.lastPieceScan);
  CHECK(s.rowOrder);
  CHECK(s.disassemblerPool);
  CHECK(s.huangMemoryBytes == d.huangMemoryBytes);
  CHECK(s.splitFanout == SplitFanout::kDefault);
  CHECK(s.donate);
  CHECK(s.donateEvery == 0);
  CHECK(s.threadBudget);
  CHECK(s.rotation.amounts.size() == 9);
  CHECK(s.rotation.mode == ROTATION_BALANCED);
}

TEST_CASE("solver settings: the environment fills what the caller leaves unset", "[config]") {
  CleanEnv clean;
  ScopedEnv threads("BURRTOOLS_THREADS", "3"), bits("BURRTOOLS_BITPARALLEL", "0"),
            vec("BURRTOOLS_VECTOR", "scalar"), dvec("BURRTOOLS_DISASM_VECTOR", "0"),
            pool("BURRTOOLS_DISASM_POOL", "0"), mem("BURRTOOLS_HUANG_MEM_MB", "7"),
            fan("BURRTOOLS_SPLIT_FANOUT", "2"),
            donate("BURRTOOLS_DONATE", "0"), every("BURRTOOLS_DONATE_EVERY", "5"),
            budget("BURRTOOLS_THREAD_BUDGET", "0"), mode("BURRTOOLS_ROT_MODE", "slow"),
            symbreak("BURRTOOLS_RANGE_SYMBREAK", "0"),
            merge("BURRTOOLS_MERGE_COLUMNS", "0"), c16("BURRTOOLS_CLOSURE16", "0"),
            shared("BURRTOOLS_SHARED_MOVEMENT_CACHE", "0"),
            precheck("BURRTOOLS_COVER_PRECHECK", "0"),
            transposed("BURRTOOLS_TRANSPOSED_COVER", "0"),
            cd("BURRTOOLS_CONSTRUCTIVE_DISJUNCTION", "0"),
            lastPiece("BURRTOOLS_LAST_PIECE_SCAN", "0"), pairReuse("BURRTOOLS_PAIR_REUSE", "0"),
            groupMasks("BURRTOOLS_GROUP_MASKS", "0"),
            skipKnownStates("BURRTOOLS_SKIP_KNOWN_STATES", "0"),
            closedForm("BURRTOOLS_ROT_CLOSED_FORM", "0"), pivotRows("BURRTOOLS_ROT_PIVOT_ROWS", "0"),
            buckets("BURRTOOLS_ROT_BUCKETS", "0"),
            rowOrder("BURRTOOLS_ROW_ORDER", "0");

  const solverSettings_t s = solverConfig_t{}.resolve();
  CHECK(s.threads == 3);
  CHECK_FALSE(s.bitParallel);
  CHECK_FALSE(s.rangeSymmetryBreaker);
  CHECK(s.vector == VECTOR_SCALAR);
  CHECK_FALSE(s.avx2());
  CHECK_FALSE(s.avx512());
  CHECK_FALSE(s.neon());
  CHECK_FALSE(s.disassemblerVector);
  CHECK_FALSE(s.closure16);
  CHECK_FALSE(s.pairReuse);
  CHECK_FALSE(s.groupMasks);
  CHECK_FALSE(s.skipKnownStates);
  CHECK_FALSE(s.rotation.model.closedForm);
  CHECK_FALSE(s.rotation.pivotRows);
  CHECK_FALSE(s.rotation.decide.buckets);
  CHECK_FALSE(s.sharedMovementCache);
  CHECK_FALSE(s.coverPrecheck);
  CHECK_FALSE(s.transposedCover);
  CHECK_FALSE(s.constructiveDisjunction);
  CHECK_FALSE(s.lastPieceScan);
  CHECK_FALSE(s.rowOrder);
  CHECK_FALSE(s.disassemblerPool);
  CHECK(s.huangMemoryBytes == (uint64_t(7) << 20));
  /* the fan-out and the donation interval have no variable */
  CHECK(s.splitFanout == SplitFanout::kDefault);
  CHECK_FALSE(s.donate);
  CHECK(s.donateEvery == 0);
  CHECK_FALSE(s.threadBudget);
  CHECK_FALSE(s.mergeColumns);
  CHECK(s.rotation.mode == ROTATION_SLOW);

  /* and the caller's choice wins over it */
  solverConfig_t chosen;
  chosen.threads = 1;
  chosen.bitParallel = true;
  chosen.vector = VECTOR_AUTO;
  chosen.disassemblerPool = true;
  chosen.huangMemoryMB = 0;
  chosen.splitFanout = 2;
  chosen.donate = true;
  chosen.donateEvery = 5;
  chosen.rotation.mode = ROTATION_FAST;
  chosen.rangeSymmetryBreaker = true;
  chosen.mergeColumns = true;
  const solverSettings_t c = chosen.resolve();
  CHECK(c.threads == 1);
  CHECK(c.bitParallel);
  CHECK(c.vector == VECTOR_AUTO);
  CHECK(c.disassemblerPool);
  CHECK(c.huangMemoryBytes == 0);
  CHECK(c.splitFanout == 2);
  CHECK(c.donate);
  CHECK(c.rotation.mode == ROTATION_FAST);
  CHECK(c.rangeSymmetryBreaker);
  CHECK(c.mergeColumns);
  /* unchosen fields still come from the environment */
  CHECK_FALSE(c.disassemblerVector);
  CHECK(c.donateEvery == 5);
}

TEST_CASE("solver settings: a malformed or renamed variable is an error", "[config]") {
  CleanEnv clean;
  for (auto [name, value] : { std::pair{ "BURRTOOLS_THREADS", "four" }, { "BURRTOOLS_THREADS", "-1" },
                              { "BURRTOOLS_BITPARALLEL", "yes" }, { "BURRTOOLS_VECTOR", "sse" },
                              { "BURRTOOLS_DONATE", "2" }, { "BURRTOOLS_HUANG_MEM_MB", "1e3" },
                              { "BURRTOOLS_RANGE_SYMBREAK", "maybe" }, { "BURRTOOLS_SPLIT_BREADTH_FIRST", "1" },
                              { "BURRTOOLS_THREADS", " 5" }, { "BURRTOOLS_THREADS", "+5" },
                              { "BURRTOOLS_HUANG_MEM_MB", " -1" } }) {
    ScopedEnv bad(name, value);
    INFO(name << "=" << value);
    CHECK(errorOf(solverConfig_t{}).find(name) != std::string::npos);
  }

  /* a chosen value gets the same range check, named as the setting: the
   * variable need not be set */
  {
    solverConfig_t c;
    c.splitFanout = 0;
    CHECK(errorOf(c).find("split fan-out") != std::string::npos);
    solverConfig_t t;
    t.threads = solverConfig_t::maxThreads + 1;
    CHECK(errorOf(t).find("thread count") != std::string::npos);
    CHECK(errorOf(t).find("BURRTOOLS_THREADS") == std::string::npos);
  }

  /* a toggle of something gone says so, whatever its value */
  for (auto [name, value] : { std::pair{ "BURRTOOLS_SPLIT_BREADTH_FIRST", "1" },
                              { "BURRTOOLS_SPLIT_ORDER", "breadth" } }) {
    ScopedEnv gone(name, value);
    INFO(name << "=" << value);
    CHECK(errorOf(solverConfig_t{}).find("was removed") != std::string::npos);
  }
#ifndef _WIN32
  {
    ScopedEnv gone("BURRTOOLS_SPLIT_BREADTH_FIRST", "");
    CHECK(errorOf(solverConfig_t{}).find("was removed") != std::string::npos);
  }
#endif

  /* an old name says what replaced it, instead of measuring the default */
  {
    ScopedEnv old("BURRTOOLS_NO_SIMD", "1");
    CHECK(errorOf(solverConfig_t{}).find("BURRTOOLS_BITPARALLEL=0") != std::string::npos);
  }
  /* even empty: 0.8 only asked whether it was there (Windows has no empty
   * variables: setting one to "" removes it) */
#ifndef _WIN32
  {
    ScopedEnv old("BURRTOOLS_NO_DISASM_POOL", "");
    CHECK(errorOf(solverConfig_t{}).find("BURRTOOLS_DISASM_POOL=0") != std::string::npos);
  }
#endif
}

TEST_CASE("solver settings: a vector cap this CPU doesn't have is an error", "[config]") {
  CleanEnv clean;
  const solverSettings_t a;
  /* NEON exists only on ARM, AVX2 and AVX-512 only on x86 */
  const vectorIsa_e missing = a.neon() ? VECTOR_AVX2 : VECTOR_NEON;
  solverConfig_t c;
  c.vector = missing;
  CHECK(errorOf(c).find("BURRTOOLS_VECTOR") != std::string::npos);
  ScopedEnv v("BURRTOOLS_VECTOR", missing == VECTOR_NEON ? "neon" : "avx2");
  CHECK(errorOf(solverConfig_t{}).find("BURRTOOLS_VECTOR") != std::string::npos);
  /* scalar and auto exist everywhere */
  ScopedEnv s("BURRTOOLS_VECTOR", "scalar");
  CHECK(errorOf(solverConfig_t{}).empty());
}

TEST_CASE("solver settings: the vector setting caps the kernels", "[config]") {
  solverSettings_t s;
  s.vector = VECTOR_SCALAR;
  CHECK_FALSE(s.avx2());
  CHECK_FALSE(s.avx512());
  CHECK_FALSE(s.neon());

  s.vector = VECTOR_AVX2;
  CHECK_FALSE(s.avx512());

  /* auto is what the hardware has: at least what any cap allows */
  solverSettings_t a;
  for (vectorIsa_e cap : { VECTOR_SCALAR, VECTOR_AVX2, VECTOR_AVX512, VECTOR_NEON }) {
    s.vector = cap;
    CHECK((!s.avx2() || a.avx2()));
    CHECK((!s.avx512() || a.avx512()));
    CHECK((!s.neon() || a.neon()));
  }
}

TEST_CASE("rotation settings: caller, then environment, then defaults", "[config]") {
  CleanEnv clean;

  /* the defaults are rotationSettings_t's initializers: the wide family,
   * balanced */
  rotationSettings_t s = rotationConfig_t{}.resolve();
  const rotationSettings_t d;
  CHECK(s.model.play == d.model.play);
  CHECK(s.amounts == d.amounts);
  CHECK(s.wideAmounts == WIDE_AMOUNTS);
  CHECK(s.mode == ROTATION_BALANCED);
  CHECK(rotationFamily(s).size() == 881);

  /* the environment where the caller leaves the mode unset */
  for (rotationMode_e m : { ROTATION_OFF, ROTATION_FAST, ROTATION_BALANCED, ROTATION_SLOW }) {
    ScopedEnv mode("BURRTOOLS_ROT_MODE", rotationModeName(m));
    INFO(rotationModeName(m));
    CHECK(rotationConfig_t{}.resolve().mode == m);

    /* the caller wins */
    rotationConfig_t chosen;
    chosen.mode = (m == ROTATION_FAST) ? ROTATION_SLOW : ROTATION_FAST;
    CHECK(chosen.resolve().mode == *chosen.mode);
  }
}

TEST_CASE("rotation settings: the names of the modes", "[config]") {
  for (rotationMode_e m : { ROTATION_OFF, ROTATION_FAST, ROTATION_BALANCED, ROTATION_SLOW })
    CHECK(rotationModeFromName(rotationModeName(m)) == m);
  for (const char * name : { "", "Fast", "on", "1", "balanced " })
    CHECK_FALSE(rotationModeFromName(name));
}

TEST_CASE("rotation settings: balanced gates at play + max(play, 0.04)", "[config]") {
  using rotationGeometry::model_t;
  CHECK(rotationGatePlay(model_t{ 0.002, 0.03 }) == 0.002 + 0.04);
  CHECK(rotationGatePlay(model_t{ 0.04, 0 }) == 0.08);
  CHECK(rotationGatePlay(model_t{ 0.081, 0.032 }) == 0.081 + 0.081);
  /* never so much play that no cube is left inside the bevel */
  CHECK(rotationGatePlay(model_t{ 0.3, 0.3 }) < 1 - 2 * 0.3);
  CHECK(rotationGatePlay(model_t{ 0.3, 0.3 }) >= 0.3);
}

TEST_CASE("rotation settings: a malformed mode is an error", "[config]") {
  CleanEnv clean;
  for (const char * value : { "Balanced", "on", "1", "" }) {
    if (!*value)
      continue;   // empty is unset
    ScopedEnv bad("BURRTOOLS_ROT_MODE", value);
    INFO(value);
    CHECK(errorOf(solverConfig_t{}).find("BURRTOOLS_ROT_MODE") != std::string::npos);
  }
}
