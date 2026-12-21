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
#include "movegroups.h"

#include "bt_assert.h"
#include "solver_config.h"

#include <algorithm>
#include <bit>

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define BT_MOVEGROUPS_X86 1
#elif defined(__aarch64__)
#include <arm_neon.h>
#define BT_MOVEGROUPS_NEON 1
#endif

#if defined(__GNUC__) || defined(__clang__)
#define BT_ALWAYS_INLINE inline __attribute__((always_inline))
#else
#define BT_ALWAYS_INLINE inline
#endif

namespace {

/* From what every piece hits itself to what moves with it. A piece that
 * takes along one whose group is too big has too big a group, which decides
 * nearly all of them at once. */
BT_ALWAYS_INLINE void spread(const uint64_t * hits, unsigned int n, unsigned int most, uint64_t * groups) {
  uint64_t tooBig = 0;
  for (unsigned int p = 0; p < n; p++)
    if ((unsigned int)std::popcount(hits[p]) > most)
      tooBig |= uint64_t(1) << p;

  for (unsigned int p = 0; p < n; p++) {
    uint64_t group = hits[p], todo = group & ~(uint64_t(1) << p);
    while (!(group & tooBig)) {
      if (!todo)
        break;
      const uint64_t more = hits[std::countr_zero(todo)] & ~group;
      todo = (todo & (todo - 1)) | more;
      group |= more;
      if ((unsigned int)std::popcount(group) > most)
        tooBig |= uint64_t(1) << p;
    }
    groups[p] = (group & tooBig) ? 0 : group;
  }
}

/* the bits of the pieces that exist, without the padding */
BT_ALWAYS_INLINE uint64_t allPieces(unsigned int n) { return ~uint64_t(0) >> (64 - n); }

void groupsScalar(const uint16_t * gaps, unsigned int stride, unsigned int n,
                  unsigned int step, unsigned int most, uint64_t * groups) {
  uint64_t hits[moveGroups_c::MAX_PIECES];
  for (unsigned int p = 0; p < n; p++) {
    const uint16_t * g = gaps + (size_t)p * stride;
    uint64_t h = 0;
    for (unsigned int j = 0; j < n; j++)
      h |= uint64_t(g[j] < step) << j;
    hits[p] = h;
  }
  spread(hits, n, most, groups);
}

#ifdef BT_MOVEGROUPS_X86

__attribute__((target("avx2,popcnt")))
void groupsAvx2(const uint16_t * gaps, unsigned int stride, unsigned int n,
                unsigned int step, unsigned int most, uint64_t * groups) {
  uint64_t hits[moveGroups_c::MAX_PIECES];
  const __m256i s = _mm256_set1_epi16((short)step);
  for (unsigned int p = 0; p < n; p++) {
    const uint16_t * g = gaps + (size_t)p * stride;
    uint64_t h = 0;
    for (unsigned int j = 0; j < n; j += 32) {
      const __m256i a = _mm256_cmpgt_epi16(s, _mm256_load_si256(reinterpret_cast<const __m256i *>(g + j)));
      const __m256i b = _mm256_cmpgt_epi16(s, _mm256_load_si256(reinterpret_cast<const __m256i *>(g + j + 16)));
      const __m256i both = _mm256_permute4x64_epi64(_mm256_packs_epi16(a, b), 0xD8);
      h |= (uint64_t)(uint32_t)_mm256_movemask_epi8(both) << j;
    }
    hits[p] = h & allPieces(n);
  }
  spread(hits, n, most, groups);
}

__attribute__((target("avx512f,avx512bw,popcnt")))
void groupsAvx512(const uint16_t * gaps, unsigned int stride, unsigned int n,
                  unsigned int step, unsigned int most, uint64_t * groups) {
  uint64_t hits[moveGroups_c::MAX_PIECES];
  const __m512i s = _mm512_set1_epi16((short)step);
  for (unsigned int p = 0; p < n; p++) {
    const uint16_t * g = gaps + (size_t)p * stride;
    uint64_t h = 0;
    for (unsigned int j = 0; j < n; j += 32)
      h |= (uint64_t)_mm512_cmplt_epi16_mask(_mm512_load_si512(g + j), s) << j;
    hits[p] = h & allPieces(n);
  }
  spread(hits, n, most, groups);
}

#endif

#ifdef BT_MOVEGROUPS_NEON

void groupsNeon(const uint16_t * gaps, unsigned int stride, unsigned int n,
                unsigned int step, unsigned int most, uint64_t * groups) {
  uint64_t hits[moveGroups_c::MAX_PIECES];
  const uint16x8_t s = vdupq_n_u16((uint16_t)step);
  static const uint16_t weights[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };
  const uint16x8_t bit = vld1q_u16(weights);
  for (unsigned int p = 0; p < n; p++) {
    const uint16_t * g = gaps + (size_t)p * stride;
    uint64_t h = 0;
    for (unsigned int j = 0; j < n; j += 8)
      h |= (uint64_t)vaddvq_u16(vandq_u16(vcltq_u16(vld1q_u16(g + j), s), bit)) << j;
    hits[p] = h & allPieces(n);
  }
  spread(hits, n, most, groups);
}

#endif

}

moveGroups_c::moveGroups_c(unsigned int pieces, unsigned int dirs, const solverSettings_t & settings) :
  kernel(groupsScalar),
  pieceNumber(std::min(pieces, MAX_PIECES)),
  directions(dirs),
  stride((pieceNumber + 31u) & ~31u),
  gaps((size_t)2 * dirs * pieceNumber * (stride / 32u), line_t{}),
  slots((size_t)2 * dirs * SLOTS)
{
  if (settings.disassemblerVector) {
#ifdef BT_MOVEGROUPS_X86
    if (settings.avx512() && __builtin_cpu_supports("avx512bw"))
      kernel = groupsAvx512;
    else if (settings.avx2())
      kernel = groupsAvx2;
#endif
#ifdef BT_MOVEGROUPS_NEON
    if (settings.neon())
      kernel = groupsNeon;
#endif
  }
}

const char * moveGroups_c::kernelName(void) const {
#ifdef BT_MOVEGROUPS_X86
  if (kernel == groupsAvx512) return "avx512";
  if (kernel == groupsAvx2) return "avx2";
#endif
#ifdef BT_MOVEGROUPS_NEON
  if (kernel == groupsNeon) return "neon";
#endif
  return "scalar";
}

void moveGroups_c::setGaps(unsigned int i, unsigned int j, const unsigned int * values) {
  bt_assert(i < pieceNumber && j < pieceNumber && i != j);
  for (unsigned int d = 0; d < directions; d++) {
    const uint16_t v = (uint16_t)std::min(values[d], MAX_STEP);
    row(2 * d, i)[j] = v;
    row(2 * d + 1, j)[i] = v;
  }
}

void moveGroups_c::newState(unsigned int pieces) {
  bt_assert(pieces > 0 && pieces <= pieceNumber);
  n = pieces;
  for (slot_t & s : slots)
    s.step = 0;
}

uint64_t moveGroups_c::group(unsigned int piece, unsigned int dir, unsigned int step) {
  bt_assert(piece < n && dir < 2 * directions && step > 0);
  if (step > MAX_STEP)
    return 0;

  slot_t & s = slots[(size_t)dir * SLOTS + (step < SLOTS ? step : 0)];
  if (s.step != step) {
    s.step = step;
    kernel(row(dir, 0), stride, n, step, std::max(1u, n / 2), s.groups);
  }
  return s.groups[piece];
}
