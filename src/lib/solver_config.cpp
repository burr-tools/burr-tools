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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */
#include "solver_config.h"

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace {

/* the only place the solver's environment variables are read */
std::optional<std::string> readEnv(const char * name) {
  const char * v = std::getenv(name);
  if (!v || !*v)
    return std::nullopt;
  return std::string(v);
}

/* invalid_argument, not bt_te: the message is built here, and
 * assert_exception only keeps a pointer to it */
[[noreturn]] void bad(const char * name, const std::string & expected) {
  throw std::invalid_argument(std::string(name) + " must be " + expected);
}

/* each one: the explicit value, else the environment, else `fallback` */

bool flag(const char * name, const std::optional<bool> & chosen, bool fallback) {
  if (chosen)
    return *chosen;
  if (auto v = readEnv(name)) {
    if (*v == "0")
      return false;
    if (*v == "1")
      return true;
    bad(name, "0 or 1");
  }
  return fallback;
}

/* `what` names the setting when the front end chose it: the variable may
 * not be set at all */
unsigned long long number(const char * name, const char * what, const std::optional<unsigned long long> & chosen,
                          unsigned long long fallback, unsigned long long lo, unsigned long long hi) {
  if (chosen) {
    if (*chosen < lo || *chosen > hi)
      throw std::invalid_argument(std::string(what) + " must be a number from " +
                                  std::to_string(lo) + " to " + std::to_string(hi));
    return *chosen;
  }
  if (auto v = readEnv(name)) {
    char * end = nullptr;
    errno = 0;
    const unsigned long long n = std::strtoull(v->c_str(), &end, 10);
    /* digits only: strtoull would skip blanks and wrap "-1" */
    if (!std::isdigit((unsigned char)v->front()) || *end != '\0' || errno || n < lo || n > hi)
      bad(name, "a number from " + std::to_string(lo) + " to " + std::to_string(hi));
    return n;
  }
  return fallback;
}

template <class T>
std::optional<unsigned long long> widen(const std::optional<T> & v) {
  if (!v)
    return std::nullopt;
  return (unsigned long long)*v;
}

/* x86 feature detection, where it exists; everything else answers false */
bool cpuHas(const char * feature) {
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  if (std::string(feature) == "avx2")
    return __builtin_cpu_supports("avx2");
  if (std::string(feature) == "avx512f")
    return __builtin_cpu_supports("avx512f");
#endif
  (void)feature;
  return false;
}

/* whether this CPU has what an explicit cap names: a cap it lacks would
 * silently run the same kernels as a lower one */
bool capAvailable(vectorIsa_e v) {
  switch (v) {
    case VECTOR_AVX2: return cpuHas("avx2");
    case VECTOR_AVX512: return cpuHas("avx512f");
    case VECTOR_NEON:
#if defined(__aarch64__) || defined(__ARM_NEON)
      return true;
#else
      return false;
#endif
    default: return true;
  }
}

}

bool solverSettings_t::avx2(void) const {
  return (vector == VECTOR_AUTO || vector == VECTOR_AVX2 || vector == VECTOR_AVX512) && cpuHas("avx2");
}

bool solverSettings_t::avx512(void) const {
  return (vector == VECTOR_AUTO || vector == VECTOR_AVX512) && cpuHas("avx512f");
}

bool solverSettings_t::neon(void) const {
#if defined(__aarch64__) || defined(__ARM_NEON)
  return vector == VECTOR_AUTO || vector == VECTOR_NEON;
#else
  return false;
#endif
}

rotationSettings_t rotationConfig_t::resolve(void) const {

  /* the defaults are the initializers; choices and the environment on top */
  rotationSettings_t s;
  if (mode)
    s.mode = *mode;
  else if (auto v = readEnv("BURRTOOLS_ROT_MODE")) {
    const std::optional<rotationMode_e> m = rotationModeFromName(*v);
    if (!m)
      bad("BURRTOOLS_ROT_MODE", "off, fast, balanced or slow");
    s.mode = *m;
  }
  s.stats = flag("BURRTOOLS_ROT_STATS", stats, s.stats);
  s.model.closedForm = flag("BURRTOOLS_ROT_CLOSED_FORM", closedForm, s.model.closedForm);
  s.pivotRows = flag("BURRTOOLS_ROT_PIVOT_ROWS", pivotRows, s.pivotRows);
  s.decide.buckets = flag("BURRTOOLS_ROT_BUCKETS", buckets, s.decide.buckets);
  return s;
}

/* Names 0.8 shipped (and one that was only on master): setting one is an
 * error rather than silently measuring the default. 0.8 asked only whether
 * a name was there, so an empty value counts too. This is the transition:
 * the release after 0.8's successor drops the check, and with it the names. */
static void rejectRenamed(void) {
  static const char * const renamed[][2] = {
    { "BURRTOOLS_NO_SIMD", "BURRTOOLS_BITPARALLEL=0" },
    { "BURRTOOLS_NO_VECTOR", "BURRTOOLS_VECTOR=scalar" },
    { "BURRTOOLS_NO_AVX2", "BURRTOOLS_VECTOR=scalar" },
    { "BURRTOOLS_NO_NEON", "BURRTOOLS_VECTOR=scalar" },
    { "BURRTOOLS_NO_AVX512", "BURRTOOLS_VECTOR=avx2" },
    { "BURRTOOLS_NO_DISASM_SIMD", "BURRTOOLS_DISASM_VECTOR=0" },
    { "BURRTOOLS_NO_DISASM_POOL", "BURRTOOLS_DISASM_POOL=0" },
    { "BURRTOOLS_NO_DONATE", "BURRTOOLS_DONATE=0" },
    { "BURRTOOLS_NO_BUDGET", "BURRTOOLS_THREAD_BUDGET=0" },
  };
  for (const auto & r : renamed)
    if (std::getenv(r[0]) != nullptr)
      throw std::invalid_argument(std::string(r[0]) + " was renamed: use " + r[1]);

  /* toggles of engines that are gone (2026-11-16, design/2026-11-19-ng-
   * merge-plan.md section 7.1): setting one is an error too, and like
   * above an empty value counts. Only those the master branch had; the
   * others never left the development branches */
  static const char * const removed[][2] = {
    { "BURRTOOLS_SPLIT_BREADTH_FIRST", "it applied to assembler 0, which is gone" },
    { "BURRTOOLS_SPLIT_ORDER", "it applied to assembler 0, which is gone" },
  };
  for (const auto & r : removed)
    if (std::getenv(r[0]) != nullptr)
      throw std::invalid_argument(std::string(r[0]) + " was removed: " + r[1]);
}

solverSettings_t solverConfig_t::resolve(void) const {

  /* TODO: warn about BURRTOOLS_* variables no program reads (a misspelled
   * name is ignored today), checked against src/tools/envvars.h */
  rejectRenamed();
  solverSettings_t s;

  s.threads = (unsigned int)number("BURRTOOLS_THREADS", "the thread count", widen(threads), s.threads, 0, maxThreads);
  s.bitParallel = flag("BURRTOOLS_BITPARALLEL", bitParallel, s.bitParallel);
  s.rangeSymmetryBreaker = flag("BURRTOOLS_RANGE_SYMBREAK", rangeSymmetryBreaker, s.rangeSymmetryBreaker);
  s.mergeColumns = flag("BURRTOOLS_MERGE_COLUMNS", mergeColumns, s.mergeColumns);

  if (vector)
    s.vector = *vector;
  else if (auto v = readEnv("BURRTOOLS_VECTOR")) {
    if (*v == "auto") s.vector = VECTOR_AUTO;
    else if (*v == "scalar") s.vector = VECTOR_SCALAR;
    else if (*v == "avx2") s.vector = VECTOR_AVX2;
    else if (*v == "avx512") s.vector = VECTOR_AVX512;
    else if (*v == "neon") s.vector = VECTOR_NEON;
    else bad("BURRTOOLS_VECTOR", "auto, scalar, avx2, avx512 or neon");
  }
  if (!capAvailable(s.vector))
    throw std::invalid_argument("BURRTOOLS_VECTOR names an instruction set this CPU doesn't have: "
                                "auto takes what it has, scalar none");

  s.disassemblerVector = flag("BURRTOOLS_DISASM_VECTOR", disassemblerVector, s.disassemblerVector);
  s.closure16 = flag("BURRTOOLS_CLOSURE16", closure16, s.closure16);
  s.pairReuse = flag("BURRTOOLS_PAIR_REUSE", pairReuse, s.pairReuse);
  s.groupMasks = flag("BURRTOOLS_GROUP_MASKS", groupMasks, s.groupMasks);
  s.skipKnownStates = flag("BURRTOOLS_SKIP_KNOWN_STATES", skipKnownStates, s.skipKnownStates);
  s.sharedMovementCache = flag("BURRTOOLS_SHARED_MOVEMENT_CACHE", sharedMovementCache, s.sharedMovementCache);
  s.coverPrecheck = flag("BURRTOOLS_COVER_PRECHECK", coverPrecheck, s.coverPrecheck);
  s.transposedCover = flag("BURRTOOLS_TRANSPOSED_COVER", transposedCover, s.transposedCover);
  s.constructiveDisjunction = flag("BURRTOOLS_CONSTRUCTIVE_DISJUNCTION", constructiveDisjunction, s.constructiveDisjunction);
  s.lastPieceScan = flag("BURRTOOLS_LAST_PIECE_SCAN", lastPieceScan, s.lastPieceScan);
  s.rowOrder = flag("BURRTOOLS_ROW_ORDER", rowOrder, s.rowOrder);
  s.disassemblerPool = flag("BURRTOOLS_DISASM_POOL", disassemblerPool, s.disassemblerPool);
  s.huangMemoryBytes = number("BURRTOOLS_HUANG_MEM_MB", "the Huang memory budget", widen(huangMemoryMB), s.huangMemoryBytes >> 20, 0, uint64_t(1) << 40) << 20;
  /* fan-out and donation interval are for tests: no variable */
  if (splitFanout) {
    if (*splitFanout < 1 || *splitFanout > 4096)
      throw std::invalid_argument("the split fan-out must be a number from 1 to 4096");
    s.splitFanout = *splitFanout;
  }

  s.donate = flag("BURRTOOLS_DONATE", donate, s.donate);
  if (donateEvery)
    s.donateEvery = *donateEvery;
  s.threadBudget = flag("BURRTOOLS_THREAD_BUDGET", threadBudget, s.threadBudget);
  s.rotation = rotation.resolve();
  return s;
}
