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
#include "movementanalysator.h"

#include "bt_assert.h"
#include "movegroups.h"
#include "movementcache.h"
#include "solver/solverspec.h"
#include "disassemblernode.h"
#include "voxel.h"
#include "disassemblerhashes.h"
#include "gridtype.h"
#include "symmetries.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <memory>
#include <utility>

#include <string.h>
#include <bit>

/* Called for every pair of pieces of every node: the grids without an axis
 * stay a plain call into the cache, the wrapping is out of line (a call
 * more here cost 4% of a disassembly). */
inline void movementAnalysator_c::getMoValue(unsigned int i, unsigned int j, unsigned int * values) {
  if (cyclicX) [[unlikely]] {
    getMoValueCyclic(i, j, values);
    return;
  }
  cache->getMoValue(searchnode->getX(j) - searchnode->getX(i),
                    searchnode->getY(j) - searchnode->getY(i),
                    searchnode->getZ(j) - searchnode->getZ(i),
                    searchnode->getTrans(i), searchnode->getTrans(j),
                    (*pieces)[i], (*pieces)[j], values);
}

/* the entries of a pair in prevFill, from the cache */
inline void movementAnalysator_c::updatePair(unsigned int i, unsigned int j) {
  unsigned int * values = &prevFill[((size_t)i + (size_t)j * piecenumber) * cache->numDirections()];
  getMoValue(i, j, values);
  if (byGroups)
    groups->setGaps(i, j, values);
}

void movementAnalysator_c::getMoValueCyclic(unsigned int i, unsigned int j, unsigned int * values) {
  auto wrap = [this](int x) { return (x % cyclicX + cyclicX) % cyclicX; };
  cache->getMoValue(wrap(searchnode->getX(j) - searchnode->getX(i)), wrap(searchnode->getX(i)),
                    searchnode->getZ(j) - searchnode->getZ(i),
                    searchnode->getTrans(i), searchnode->getTrans(j),
                    (*pieces)[i], (*pieces)[j], values);
}

void movementAnalysator_c::prepare(void) {

  /* What a pair of pieces can do depends only on how they stand to each
   * other, so of the state analysed before, when it had the same pieces,
   * every pair is still right that moved as one. The states of a breadth
   * first search follow each other as siblings and cousins: a third of the
   * pairs or less differ. prevSearch is refcounted, hence still there. */
  const bool reuse = prevSearch && !pieces->empty() && *pieces == prevPieces &&
                     (pairReuse || searchnode->getComefrom() == prevSearch);
  byGroups = groups && pieces->size() <= moveGroups_c::MAX_PIECES && !pieces->empty();

  if (reuse)
    updateFill();
  else
    prepareFill();

  if (byGroups) {
    groups->newState(pieces->size());
    clearSlides();
  } else {
    matrix = prevFill;
    closureFull();
  }

  /* rotate the refcounted owner for the next call */
  if (prevSearch != searchnode) {
    if (prevSearch && prevSearch->decRefCount())
      delete prevSearch;
    prevSearch = searchnode;
    prevSearch->incRefCount();
  }
  prevPieces = *pieces;
}

void movementAnalysator_c::prepareFill(void) {

  // the diagonal is always zero, from the constructor on
  for (unsigned int j = 0; j < pieces->size(); j++)
    for (unsigned int i = 0; i < pieces->size(); i++)
      if (i != j)
        updatePair(i, j);
}

void movementAnalysator_c::updateFill(void) {

  const unsigned int n = pieces->size();

  /* how each piece moved since prevSearch, packed: a pair moved as one when
   * both did the same and neither turned */
  moveScratch.resize(n);
  for (unsigned int i = 0; i < n; i++) {
    const int dx = searchnode->getX(i) - prevSearch->getX(i);
    const int dy = searchnode->getY(i) - prevSearch->getY(i);
    const int dz = searchnode->getZ(i) - prevSearch->getZ(i);
    uint64_t move = ((uint64_t)(dx & 0xFFFFF) << 40) | ((uint64_t)(dy & 0xFFFFF) << 20) | (uint64_t)(dz & 0xFFFFF);
    /* about an axis the slides also depend on where the piece itself
     * stands (getMoValueCyclic) */
    if (searchnode->getTrans(i) != prevSearch->getTrans(i) || (cyclicX && dx != 0))
      move = (uint64_t(1) << 63) | i;
    moveScratch[i] = move;
  }

  for (unsigned int j = 0; j < n; j++)
    for (unsigned int i = 0; i < n; i++)
      if (i != j && moveScratch[i] != moveScratch[j])
        updatePair(i, j);
}

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#elif defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#endif


#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
__attribute__((target("avx512f")))
static void rfw_avx512(unsigned int * block, unsigned int n) {
  for (unsigned int k = 0; k < n; k++) {
    const unsigned int * row_k = block + (size_t)k * n;
    for (unsigned int y = 0; y < n; y++) {
      if (y == k) continue;
      unsigned int * row_y = block + (size_t)y * n;
      unsigned int yk = row_y[k];
      if (yk >= 30000) continue;

      __m512i vyk = _mm512_set1_epi32(yk);
      unsigned int x = 0;
      for (; x + 16 <= n; x += 16) {
        __m512i rk = _mm512_loadu_si512(reinterpret_cast<const void*>(row_k + x));
        __m512i ry = _mm512_loadu_si512(reinterpret_cast<const void*>(row_y + x));
        __m512i sum = _mm512_add_epi32(vyk, rk);
        __m512i min_val = _mm512_min_epu32(ry, sum);
        _mm512_storeu_si512(reinterpret_cast<void*>(row_y + x), min_val);
      }
      for (; x + 8 <= n; x += 8) {
        __m256i rk = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row_k + x));
        __m256i ry = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row_y + x));
        __m256i sum = _mm256_add_epi32(_mm256_set1_epi32(yk), rk);
        __m256i min_val = _mm256_min_epu32(ry, sum);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(row_y + x), min_val);
      }
      for (; x < n; x++) {
        unsigned int sum = yk + row_k[x];
        if (sum < row_y[x]) row_y[x] = sum;
      }
    }
  }
}

__attribute__((target("avx2")))
static void rfw_avx2(unsigned int * block, unsigned int n) {
  for (unsigned int k = 0; k < n; k++) {
    const unsigned int * row_k = block + (size_t)k * n;
    for (unsigned int y = 0; y < n; y++) {
      if (y == k) continue;
      unsigned int * row_y = block + (size_t)y * n;
      unsigned int yk = row_y[k];
      if (yk >= 30000) continue;

      __m256i vyk = _mm256_set1_epi32(yk);
      unsigned int x = 0;
      for (; x + 8 <= n; x += 8) {
        __m256i rk = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row_k + x));
        __m256i ry = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row_y + x));
        __m256i sum = _mm256_add_epi32(vyk, rk);
        __m256i min_val = _mm256_min_epu32(ry, sum);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(row_y + x), min_val);
      }
      for (; x < n; x++) {
        unsigned int sum = yk + row_k[x];
        if (sum < row_y[x]) row_y[x] = sum;
      }
    }
  }
}
#endif

#if defined(__aarch64__) || defined(__ARM_NEON)
static void rfw_neon(unsigned int * block, unsigned int n) {
  for (unsigned int k = 0; k < n; k++) {
    const unsigned int * row_k = block + (size_t)k * n;
    for (unsigned int y = 0; y < n; y++) {
      if (y == k) continue;
      unsigned int * row_y = block + (size_t)y * n;
      unsigned int yk = row_y[k];
      if (yk >= 30000) continue;

      uint32x4_t vyk = vdupq_n_u32(yk);
      unsigned int x = 0;
      for (; x + 4 <= n; x += 4) {
        uint32x4_t rk = vld1q_u32(row_k + x);
        uint32x4_t ry = vld1q_u32(row_y + x);
        uint32x4_t sum = vaddq_u32(vyk, rk);
        uint32x4_t min_val = vminq_u32(ry, sum);
        vst1q_u32(row_y + x, min_val);
      }
      for (; x < n; x++) {
        unsigned int sum = yk + row_k[x];
        if (sum < row_y[x]) row_y[x] = sum;
      }
    }
  }
}
#endif

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
/* The closure in 16-bit lanes. Exact: a row is relaxed only through an
 * entry below 30000 and every entry is at most 32767 (closure16 checks),
 * so a sum stays below 65536 and the minimum is the 32-bit one. Rows are
 * stride entries apart, stride a multiple of the vector width, so there is
 * no scalar tail; the padding columns take part and are never read. */
__attribute__((target("avx2")))
static void rfw16_avx2(uint16_t * block, unsigned int n, unsigned int stride) {
  for (unsigned int k = 0; k < n; k++) {
    const uint16_t * row_k = block + (size_t)k * stride;
    for (unsigned int y = 0; y < n; y++) {
      if (y == k) continue;
      uint16_t * row_y = block + (size_t)y * stride;
      const unsigned int yk = row_y[k];
      if (yk >= 30000) continue;
      const __m256i vyk = _mm256_set1_epi16((short)yk);
      for (unsigned int x = 0; x < stride; x += 16) {
        __m256i rk = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row_k + x));
        __m256i ry = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row_y + x));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(row_y + x), _mm256_min_epu16(ry, _mm256_add_epi16(vyk, rk)));
      }
    }
  }
}

__attribute__((target("avx512f,avx512bw")))
static void rfw16_avx512bw(uint16_t * block, unsigned int n, unsigned int stride) {
  for (unsigned int k = 0; k < n; k++) {
    const uint16_t * row_k = block + (size_t)k * stride;
    for (unsigned int y = 0; y < n; y++) {
      if (y == k) continue;
      uint16_t * row_y = block + (size_t)y * stride;
      const unsigned int yk = row_y[k];
      if (yk >= 30000) continue;
      const __m512i vyk = _mm512_set1_epi16((short)yk);
      for (unsigned int x = 0; x < stride; x += 32) {
        __m512i rk = _mm512_loadu_si512(reinterpret_cast<const void*>(row_k + x));
        __m512i ry = _mm512_loadu_si512(reinterpret_cast<const void*>(row_y + x));
        _mm512_storeu_si512(reinterpret_cast<void*>(row_y + x), _mm512_min_epu16(ry, _mm512_add_epi16(vyk, rk)));
      }
    }
  }
}
#endif

static void rfw_scalar(unsigned int * block, unsigned int n) {
  for (unsigned int k = 0; k < n; k++) {
    const unsigned int * row_k = block + (size_t)k * n;
    for (unsigned int y = 0; y < n; y++) {
      if (y == k) continue;
      unsigned int * row_y = block + (size_t)y * n;
      unsigned int yk = row_y[k];
      if (yk >= 30000) continue;
      for (unsigned int x = 0; x < n; x++) {
        unsigned int sum = yk + row_k[x];
        if (sum < row_y[x]) {
          row_y[x] = sum;
        }
      }
    }
  }
}

bool movementAnalysator_c::closure16(unsigned int d, unsigned int n, unsigned int rowStep, unsigned int dirs) {
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  const unsigned int lanes = use_avx512bw_16 ? 32u : 16u;
  const unsigned int stride = (n + lanes - 1) & ~(lanes - 1);
  if (planar16.size() < (size_t)n * stride)
    planar16.assign((size_t)n * stride, 32000);

  unsigned int most = 0;
  for (unsigned int y = 0; y < n; y++) {
    const unsigned int * src = matrix.data() + (size_t)y * rowStep + d;
    uint16_t * dst = planar16.data() + (size_t)y * stride;
    for (unsigned int x = 0; x < n; x++) {
      const unsigned int v = src[x * dirs];
      most |= v;
      dst[x] = (uint16_t)v;
    }
  }
  if (most > 0x7FFF)
    return false;

  if (use_avx512bw_16)
    rfw16_avx512bw(planar16.data(), n, stride);
  else
    rfw16_avx2(planar16.data(), n, stride);

  for (unsigned int y = 0; y < n; y++) {
    const uint16_t * src = planar16.data() + (size_t)y * stride;
    unsigned int * dst = matrix.data() + (size_t)y * rowStep + d;
    for (unsigned int x = 0; x < n; x++)
      dst[x * dirs] = src[x];
  }
  return true;
#else
  (void)d; (void)n; (void)rowStep; (void)dirs;
  return false;
#endif
}

void movementAnalysator_c::closureFull(void) {

  const unsigned int n = pieces->size();
  const unsigned int dirs = cache->numDirections();
  const unsigned int rowStep = dirs * piecenumber;

  if (planar_block.size() < (size_t)n * n) {
    planar_block.resize((size_t)n * n);
  }

  /* Roy-Floyd-Warshall all-pairs shortest paths on movement constraints.
   * Planar memory layout enables contiguous vector loads/stores/mins.
   * Kernel choice was fixed by the constructor, from the settings. */
  for (unsigned int d = 0; d < dirs; d++) {
    if ((use_avx2_16 || use_avx512bw_16) && closure16(d, n, rowStep, dirs))
      continue;

    // 1. Pack direction d into contiguous planar block
    for (unsigned int y = 0; y < n; y++) {
      const unsigned int * src = matrix.data() + (size_t)y * rowStep + d;
      unsigned int * dst = planar_block.data() + (size_t)y * n;
      for (unsigned int x = 0; x < n; x++) {
        dst[x] = src[x * dirs];
      }
    }

    // 2. Transitive closure on contiguous planar block
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
    if (use_avx512_kernel && n >= 16) {
      rfw_avx512(planar_block.data(), n);
    } else if (use_avx2_kernel) {
      rfw_avx2(planar_block.data(), n);
    } else {
      rfw_scalar(planar_block.data(), n);
    }
#elif defined(__aarch64__) || defined(__ARM_NEON)
    if (use_neon_kernel) {
      rfw_neon(planar_block.data(), n);
    } else {
      rfw_scalar(planar_block.data(), n);
    }
#else
    rfw_scalar(planar_block.data(), n);
#endif

    // 3. Unpack planar block back into matrix
    for (unsigned int y = 0; y < n; y++) {
      const unsigned int * src = planar_block.data() + (size_t)y * n;
      unsigned int * dst = matrix.data() + (size_t)y * rowStep + d;
      for (unsigned int x = 0; x < n; x++) {
        dst[x * dirs] = src[x];
      }
    }
  }
}

/*
 * suppose you want to move piece x y units into one direction, if you hit another piece
 * on your way and this piece can be moved then it may be nice to also move this piece
 *
 * so this function adjusts the movement of other pieces so that one piece can be moved
 * the requested number of units.
 *
 * in the worst case when no movement in the selected direction is possible all values are
 * set to the same value meaning the whole puzzle is moved
 *
 * to distinguish "good" and "bad" moves the function returns true, if less maxPieces
 * have to be moved, this value should not be larger than halve of the pieces in the puzzle
 */
bool movementAnalysator_c::checkmovement(unsigned int maxPieces, unsigned int nextstep) {

  stats.checkCalls++;

  unsigned int nd = nextdir >> 1;
  unsigned int dirs = cache->numDirections();
  bt_assert(nd < dirs);

  /* Bitboard flood fill over the closure matrix. The 64-bit masks cover at
   * most 64 pieces; larger problems fall through to the classic loop below.
   */
  if (next_pn <= 64) {
    uint64_t moved_mask = 1ULL << nextpiece;
    uint64_t check_mask = moved_mask;
    unsigned int moved_count = 1;
    uint64_t all_pieces_mask = (next_pn == 64) ? ~0ULL : ((1ULL << next_pn) - 1);
    unsigned int rowIdx2 = piecenumber * dirs;

    if (nextdir & 1) {
      while (check_mask) {
        int i = std::countr_zero(check_mask);
        check_mask &= check_mask - 1;

        const unsigned int * row = matrix.data() + nd + (size_t)piecenumber * i * dirs;
        uint64_t candidates = all_pieces_mask & ~moved_mask;
        while (candidates) {
          int j = std::countr_zero(candidates);
          candidates &= candidates - 1;

          if (nextstep > row[j * dirs]) {
            moved_mask |= (1ULL << j);
            check_mask |= (1ULL << j);
            moved_count++;
            if (moved_count > maxPieces)
              return false;
          }
        }
      }
    } else {
      while (check_mask) {
        int i = std::countr_zero(check_mask);
        check_mask &= check_mask - 1;

        const unsigned int * col = matrix.data() + nd + i * dirs;
        uint64_t candidates = all_pieces_mask & ~moved_mask;
        while (candidates) {
          int j = std::countr_zero(candidates);
          candidates &= candidates - 1;

          if (nextstep > col[(size_t)j * rowIdx2]) {
            moved_mask |= (1ULL << j);
            check_mask |= (1ULL << j);
            moved_count++;
            if (moved_count > maxPieces)
              return false;
          }
        }
      }
    }

    for (int i = 0; i < next_pn; i++) {
      movement[i] = (moved_mask & (1ULL << i)) ? nextstep : 0;
    }

    stats.checkSuccess++;
    return true;
  }

  /* Fallback for problems with more than 64 pieces, which the 64-bit
   * bitboard path above cannot represent. We count the number of pieces
   * that need to be moved, if this number gets bigger than halve of the
   * pieces of the current problem we stop and return that this movement
   * is rubbish
   */
  unsigned int moved_pieces = 1;

  /* Initialise the movement matrix. We want to move 'nextpiece' 'nextstep' units
   * into the current direction, so we initialise the matrix with all
   * zero except for our piece
   */
  for (int i = 0; i < next_pn; i++) {
    movement[i] = 0;
    check[i] = false;
  }
  movement[nextpiece] = nextstep;
  check[nextpiece] = true;

  bool finished;
  unsigned int rowIdx = (piecenumber-next_pn)*dirs;
  unsigned int rowIdx2 = piecenumber*dirs;
  unsigned int rowIdx3 = (piecenumber*next_pn-1)*dirs;

  // the idea here is the following, if we want to move
  // a piece the matrix tells us if we can do that with respect to
  // another piece, if we can't that other piece must be moved as well
  // and with that new moved piece we need to check that piece, too
  //
  // the comments are only in the first part the second is the same
  // just for the other directions
  if (nextdir & 1) {

    do {

      finished = true;
      unsigned int * idx = matrix.data() + nd;

      // go over all pieces
      for (int i = 0; i < next_pn; i++)
      {
        // if the piece needs to be checked
        if (check[i])
        {
          // check it against all other pieces
          for (int j = 0; j < next_pn; j++)
          {
            // if it is another piece that is still stationary (if it is already
            // moving it moves by the same amount as the other piece, so there
            // will be no problems here
            if ((i != j) && (movement[j] == 0)) {
              // if the requested movement is more than the matrix allows
              // we must also move the new piece

              if (movement[i] > *idx) {  // idx points to matrix[(j+piecenumber*i)*dirs+nd]
                // count the number of moved pieces, if there are more
                // than halve, we bail out because it doesn't make sense
                // to move more than that amount
                moved_pieces++;
                if (moved_pieces > maxPieces)
                  return false;

                // to we move that new piece by the same amount
                // as the first piece and we also need to check
                // that new piece
                movement[j] = nextstep;
                check[j] = true;
                finished = false;
              }
            }
            idx += dirs;
          }
          // the current piece is now checked, so we don't need to do that again
          check[i] = false;
          idx += rowIdx;
        }
        else
        {
          idx += rowIdx2;
        }
      }
    } while (!finished);

  } else {

    do {

      finished = true;
      unsigned int * idx = matrix.data() + nd;

      for (int i = 0; i < next_pn; i++)
      {
        if (check[i])
        {
          for (int j = 0; j < next_pn; j++) {
            if ((i != j) && (movement[j] == 0)) {
              if (movement[i] > *idx) {  // idx should point to matrix[(i + piecenumber * j)*dirs+nr]
                moved_pieces++;
                if (moved_pieces > maxPieces)
                  return false;

                movement[j] = nextstep;
                check[j] = true;
                finished = false;
              }
            }
            idx += rowIdx2;
          }
          check[i] = false;
          idx -= rowIdx3;
        }
        else
        {
          idx += dirs;
        }
      }

    } while (!finished);
  }

  stats.checkSuccess++;
  return true;
}

movementAnalysator_c::movementAnalysator_c(std::shared_ptr<const solverSpec_t> spec, const solverSettings_t & settings,
                                           std::shared_ptr<rotationContext_c> rotationContext,
                                           std::shared_ptr<movementCache_c> sharedCache) :
  cache(sharedCache ? std::move(sharedCache) : std::shared_ptr<movementCache_c>(spec->getGridType()->getMovementCache(spec))),
  cyclicX(cache ? (int)cache->cyclicX() : 0),
  matrix(cache ? cache->numDirections() * spec->getNumberOfPieces() * spec->getNumberOfPieces() : 0, 0),
  movement(spec->getNumberOfPieces()),
  weights(spec->getNumberOfPieces()),
  check(spec->getNumberOfPieces(), 0),
  piecenumber(spec->getNumberOfPieces()),
  planar_block(spec->getNumberOfPieces() * spec->getNumberOfPieces(), 0),
  prevFill(matrix.size(), 0),
  nodes(std::make_unique<countingNodeHash>()),
  nextstate(-1),
  maxstep((unsigned int) -1),
  rotation(std::move(rotationContext)) {

  const solverSpec_t & problem = *spec;

  pairReuse = settings.pairReuse;
  skipKnownStates = settings.skipKnownStates;

  /* a turn about an axis by a and one of the others back by the rest of the
   * circle are the same move, which groups do not know */
  if (settings.groupMasks && cache && !cyclicX)
    groups = std::make_unique<moveGroups_c>(piecenumber, cache->numDirections(), settings);

  /* the RFW closure kernel, fixed for the analyser's life */
  use_avx512_kernel = settings.disassemblerVector && settings.avx512();
  use_avx2_kernel = settings.disassemblerVector && settings.avx2();
  use_neon_kernel = settings.disassemblerVector && settings.neon();
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  use_avx512bw_16 = settings.closure16 && use_avx512_kernel && __builtin_cpu_supports("avx512bw");
  use_avx2_16 = settings.closure16 && use_avx2_kernel && !use_avx512bw_16;
#endif

  /* we assert that there must be a cache, otherwise no disassembly
   * analysis is possible anyway and this should not
   * have been called
   */
  bt_assert(cache);

  for (unsigned int d = 0; d < cache->numDirections(); d++) {
    const movementKind_e kind = cache->getKind(d);
    if (kind == movementKind_e::Turn && cyclicX < 2)
      bt_te("movementAnalysator_c: a turn on a grid without a cyclic coordinate");
    // a whole turn is no move
    maxSteps.push_back(kind == movementKind_e::Slide ? (unsigned int)-1 :
                       kind == movementKind_e::Turn  ? (unsigned int)cyclicX - 1 : 0);
    canRemove.push_back(kind != movementKind_e::Turn);
  }

  /* create the weights array */
  unsigned int pc = 0;
  for (unsigned int i = 0; i < problem.getNumberOfParts(); i++) {
    for (unsigned int j = 0; j < problem.getPartMaximum(i); j++)
      weights[pc++] = problem.getPartShape(i)->getWeight();
  }

  if (rotation) {
    rotationProblem = spec;
    for (unsigned int i = 0; i < problem.getNumberOfParts(); i++) {
      partVoxels.push_back(problem.getPartShape(i));
      for (unsigned int j = 0; j < problem.getPartMaximum(i); j++)
        piecePart.push_back(i);
    }
    /* sized for every orientation up front: callers hold references to
     * entries of several orientations at once, a later resize would move them */
    const unsigned int orientations = problem.getGridType()->getSymmetries()->getNumTransformationsMirror();
    hotspotCells.assign(partVoxels.size(), std::vector<std::vector<rotationGeometry::cell_t>>(orientations));
    planeCellCache.assign(partVoxels.size(), std::vector<planeCells_t>(3 * orientations));
  }
}

movementAnalysator_c::~movementAnalysator_c() {
  clearRotations();
  if (prevSearch && prevSearch->decRefCount())
    delete prevSearch;
}

void movementAnalysator_c::normaliseStart(disassemblerNode_c * start) const {
  if (!cyclicX) return;
  // the turns of a cylinder: so many sectors, after the flip or not
  for (unsigned int i = 0; i < start->getPiecenumber(); i++) {
    const unsigned int t = start->getTrans(i), sectors = t % cyclicX;
    start->set(i, start->getX(i) + (int)sectors, start->getY(i), start->getZ(i), t - sectors);
  }
  start->wrapX(cyclicX);
}

int movementAnalysator_c::unwrappedStepX(const disassemblerNode_c * n, unsigned int i) const {
  const disassemblerNode_c * from = n->getComefrom();
  bt_assert(from && !n->isRotation());
  if (n->is_piece_removed(i))
    return 0;

  const int step = n->getX(i) - from->getX(i);
  if (!cyclicX || step % cyclicX == 0)
    return cyclicX ? 0 : step;

  int mx, my, mz;
  cache->getDirection(n->getDirection() >> 1, &mx, &my, &mz);
  return (n->getDirection() & 1) ? -mx * n->getAmount() : mx * n->getAmount();
}

static int max(int a, int b) { if (a > b) return a; else return b; }

/* creates a new node with the information from the movement array
 * where the pieces move by amount in direction nextdir
 * staring point is the searchnode
 */
disassemblerNode_c * movementAnalysator_c::newNode(unsigned int amount) {

  // calculate the weight of the all the stationary and all the
  // moving pieces
  int moveWeight = 0;
  int stilWeight = 0;
  int nd = nextdir;

  for (unsigned int i = 0; i < pieces->size(); i++) {
    if (movement[i]) {
      bt_assert(amount == movement[i]);

      moveWeight = max(moveWeight, weights[(*pieces)[i]]);

    } else {
      stilWeight = max(stilWeight, weights[(*pieces)[i]]);
    }
  }

  /* we need to invert the movement direction, when the
   * weight of the currently moved pieces is bigger than
   * those of stationary pieces
   */
  if (stilWeight < moveWeight) {

    // stationary pieces become moved, moved piece become stationary
    for (unsigned int i = 0; i < pieces->size(); i++)
      if (movement[i])
        movement[i] = 0;
      else
        movement[i] = amount;

    // and the direction changes to the opposite direction
    nd ^= 1;
  }

  disassemblerNode_c * n = disassemblerNode_c::create(pieces->size(), searchnode, nd, amount);

  /* create a new state with the pieces moved */
  for (unsigned int i = 0; i < pieces->size(); i++)
    placeMoved(n, i, nd, movement[i]);

  if (cyclicX)
    n->wrapX(cyclicX);

  return n;
}

/* set piece i of a node made from the searchnode to where it is after amount
 * steps in direction dir, out of the puzzle from 10000 on */
void movementAnalysator_c::placeMoved(disassemblerNode_c * n, unsigned int i, unsigned int dir, unsigned int amount) const {

  if (!amount) {
    n->set(i, 0, 0, 0);
    return;
  }

  int mx, my, mz;
  cache->getDirection(dir >> 1, &mx, &my, &mz);
  const int by = (dir & 1) ? -1 : 1;

  if (amount >= 10000)
    n->setRemove(i, by * mx, by * my, by * mz);
  else
    n->set(i, by * mx * (int)amount, by * my * (int)amount, by * mz * (int)amount);
}

/* newNode() for a group of pieces that move in direction nextdir */
disassemblerNode_c * movementAnalysator_c::nodeOfGroup(uint64_t group, unsigned int amount) {

  const unsigned int n = pieces->size();
  int moveWeight = 0, stilWeight = 0;
  for (unsigned int i = 0; i < n; i++) {
    int & w = ((group >> i) & 1) ? moveWeight : stilWeight;
    w = std::max(w, weights[(*pieces)[i]]);
  }

  /* the lighter side moves, see newNode() */
  unsigned int nd = nextdir;
  if (stilWeight < moveWeight) {
    group = ~group;
    nd ^= 1;
  }

  disassemblerNode_c * node = disassemblerNode_c::create(n, searchnode, nd, amount);
  for (unsigned int i = 0; i < n; i++)
    placeMoved(node, i, nd, ((group >> i) & 1) ? amount : 0);
  return node;
}

inline uint64_t movementAnalysator_c::movingGroup(unsigned int piece, unsigned int step) {
  stats.checkCalls++;
  const uint64_t group = groups->group(piece, nextdir, step);
  stats.checkSuccess += group != 0;
  return group;
}

/* whether the slide of group in direction nextdir leads to a known state */
bool movementAnalysator_c::isKnown(uint64_t group, unsigned int amount) const {
  if (known.empty() || amount >= 10000)
    return false;

  int dx, dy, dz;
  cache->getDirection(nextdir >> 1, &dx, &dy, &dz);

  /* states are the same when the pieces stand the same to piece 0: when that
   * moves, the others move the other way */
  int by = (nextdir & 1) ? -(int)amount : (int)amount;
  if (group & 1) {
    group = ~group & (~uint64_t(0) >> (64 - next_pn));
    by = -by;
  }
  dx *= by;
  dy *= by;
  dz *= by;

  unsigned int fx = 0, fy = 0, fz = 0;
  for (uint64_t g = group; g; g &= g - 1) {
    const unsigned int * f = &factors[3 * std::countr_zero(g)];
    fx += f[0];
    fy += f[1];
    fz += f[2];
  }
  const unsigned int hash = disassemblerNode_c::hashOfSum(searchSum + (unsigned int)dx * fx + (unsigned int)dy * fy + (unsigned int)dz * fz);

  for (const nodeHash & k : known)
    if (k.contains(hash, [&](const disassemblerNode_c & n) { return n.isMoveOf(*searchnode, group, dx, dy, dz); }))
      return true;
  return false;
}

void movementAnalysator_c::clearSlides(void) {
  if (slides.empty())
    return;
  slides.clear();
  std::fill(slideTable.begin(), slideTable.end(), 0);
}

bool movementAnalysator_c::addSlide(uint64_t group, unsigned int amount) {

  auto home = [this](const slide_t & s) {
    return (size_t)(((s.group ^ ((uint64_t)s.amount << 48)) * 0x9E3779B97F4A7C15ull) >> 32) & (slideTable.size() - 1);
  };

  if ((slides.size() + 1) * 2 > slideTable.size()) {
    slideTable.assign(std::max<size_t>(64, slideTable.size() * 2), 0);
    for (size_t s = 0; s < slides.size(); s++) {
      size_t at = home(slides[s]);
      while (slideTable[at])
        at = (at + 1) & (slideTable.size() - 1);
      slideTable[at] = (uint32_t)s + 1;
    }
  }

  const slide_t slide = { group, amount };
  size_t at = home(slide);
  for (; slideTable[at]; at = (at + 1) & (slideTable.size() - 1)) {
    const slide_t & s = slides[slideTable[at] - 1];
    if (s.group == group && s.amount == amount)
      return false;
  }
  slides.push_back(slide);
  slideTable[at] = (uint32_t)slides.size();
  return true;
}

/* creates a new node that contains the merged movements of the given 2 nodes
 * merged movement means that a piece is moved the maximum amount specified in
 * both nodes. But only one direction is allowed, so if one piece moves this
 * way and another piece that way 0 is returned
 * the function also returns zero, if the new node would be identical to n1 or n0
 * also the amount must be identical in both nodes, so if piece a moves 1 unit
 * in node n0 and another piece move 2 units in node n1 0 is returned
 */
disassemblerNode_c * movementAnalysator_c::newNodeMerge(const disassemblerNode_c *n0, const disassemblerNode_c *n1) {

  // assert that direction are along the same axis
  bt_assert((nextdir | 1) == (n0->getDirection() | 1));
  bt_assert((nextdir | 1) == (n1->getDirection() | 1));

  bool invert0 = (nextdir != n0->getDirection());
  bool invert1 = (nextdir != n1->getDirection());

  // both nodes need to have the same movement amount, if not return 0
  int amount = n0->getAmount();
  if (amount != n1->getAmount()) return 0;

  /* we need to make sure the new node is different from n0 and n1
   */
  bool different0 = false;
  bool different1 = false;
  int moved = 0;
  bool move0, move1;

  // a wrapped x coordinate can change without a move, by a whole turn
  auto movedIn = [this](const disassemblerNode_c * n, int i) {
    const int dx = n->getX(i) - searchnode->getX(i);
    return (cyclicX ? dx % cyclicX != 0 : dx != 0) ||
           (n->getY(i) != searchnode->getY(i)) ||
           (n->getZ(i) != searchnode->getZ(i));
  };

  for (int i = 0; i < next_pn; i++) {

    // calculate the movement of the merged node by first finding out if the
    // piece has been moved within one node
    move0 = movedIn(n0, i) ^ invert0;
    move1 = movedIn(n1, i) ^ invert1;

    // and if it has been moved in one of them, it needs
    // to be moved in the new node
    if (move0 || move1) {
      movement[i] = amount;
      moved++;
    } else
      movement[i] = 0;

    // the new node differs from the old one if there was a movement cause by the other node which
    // was not available in the first one
    different0 |= (move1 && !move0);
    different1 |= (move0 && !move1);
  }

  // if no or all pieces are moved, exit, this created degenerated nodes
  if (moved == 0 || moved == next_pn) return 0;

  // if the new node is equal to n0 or n1, exit
  if (!different0 || !different1) return 0;

  return newNode(amount);
}


void movementAnalysator_c::init_find(disassemblerNode_c * nd, const std::vector<unsigned int> & pcs,
                                     std::span<const nodeHash> knownStates) {

  /* Initialise the state machine for the find routine
   */
  nextdir = 0;
  nextpiece = 0;
  nextstep = 1;
  nextstate = 0;
  next_pn = pcs.size();

  searchnode = nd;
  pieces = &pcs;

  clearRotations();

  /* when a new search has been started we need to first calculate
   * the movement matrices, this is a table that contains one 2 dimensional
   * matrix for each of the 6 directions where movement is possible
   *
   * the matrices contains possible movement of one piece if other pieces
   * are not moved. So a one in column 2 row 4 means that piece nr. 2 can
   * be moved one unit it we fix piece nr. 4
   *
   * the algorithm used here is describes in Bill Cutlers booklet
   * "Computer Analysis of All 6 Piece Burrs"
   */
  prepare();

  known = {};
  if (byGroups && skipKnownStates && !knownStates.empty()) {
    known = knownStates;
    searchSum = nd->hashSum();
    if (factors.size() != 3 * pcs.size())
      factors = disassemblerNode_c::hashFactors(pcs.size());
  }
}

void movementAnalysator_c::noteRemoval(const disassemblerNode_c * n) {
  if (next_pn > (int)MAX_ROTATION_PIECES)
    return;
  uint32_t group = 0;
  for (int i = 0; i < next_pn; i++)
    if (n->is_piece_removed(i))
      group |= 1u << i;
  removedGroups.push_back(group);
}

bool movementAnalysator_c::slideIsPartOfRemoval(void) {
  slidScratch.assign(movement.begin(), movement.end());
  bool same = checkmovement(next_pn/2, 30000);
  for (int i = 0; same && i < next_pn; i++)
    same = (slidScratch[i] != 0) == (movement[i] != 0);
  std::copy(slidScratch.begin(), slidScratch.end(), movement.begin());
  return same;
}

/* find() by groups of pieces: the same states as there, commented there */
disassemblerNode_c * movementAnalysator_c::findByGroups(void) {

  const uint64_t all = ~uint64_t(0) >> (64 - next_pn);
  const unsigned int dirs = 2 * cache->numDirections();

  // the next piece, after the last one the next direction; true after those
  auto advance = [&]() {
    if (++nextpiece < next_pn)
      return false;
    nextpiece = 0;
    clearSlides();
    return ++nextdir >= dirs;
  };

  while (true) {

    switch (nextstate) {
      case 0:
      case 1: {
        // what can be removed: single pieces first, then groups
        uint64_t group = canRemove[nextdir >> 1] ? movingGroup(nextpiece, 30000) : 0;
        if (nextstate == 0 && group != uint64_t(1) << nextpiece)
          group = 0;
        disassemblerNode_c * n = group ? nodeOfGroup(group, 30000) : nullptr;
        if (n && skipPartialRemovals)
          noteRemoval(n);
        if (advance()) {
          nextstate++;
          nextdir = 0;
        }
        if (n)
          return n;
        break;
      }

      case 2: {
        // what can slide
        const uint64_t group = (nextstep <= maxstep && nextstep <= maxSteps[nextdir >> 1])
          ? movingGroup(nextpiece, nextstep) : 0;
        if (group && !(skipPartialRemovals && canRemove[nextdir >> 1] && movingGroup(nextpiece, 30000) == group)) {
          const unsigned int amount = nextstep++;
          // from 10000 on the pieces are out, so farther is the same move
          if (addSlide(group, std::min(amount, 10000u))) {
            mergeWith = slides.size() - 1;
            mergeNext = slides.size();
            nextstate = 99;
            if (!isKnown(group, amount))
              return nodeOfGroup(group, amount);
          }
        } else {
          nextstep = 1;
          if (advance())
            nextstate++;
        }
        break;
      }

      case 99: {
        // the slide found last, together with each found before it
        const slide_t with = slides[mergeWith];
        nextstate = 2;
        while (mergeNext > 0) {
          const slide_t other = slides[--mergeNext];
          const uint64_t both = with.group | other.group;
          if (other.amount == with.amount && both != with.group && both != other.group && both != all &&
              addSlide(both, with.amount) && !isKnown(both, with.amount)) {
            nextstate = 99;
            return nodeOfGroup(both, with.amount);
          }
        }
        break;
      }

      case 3:
        return findRotation();

      default:
        return nullptr;
    }
  }
}

/* the next of the rotation moves, nullptr when there are no more or without
 * rotation tables */
disassemblerNode_c * movementAnalysator_c::findRotation(void) {
  if (!rotation)
    return nullptr;

  if (!rotationsListed) {
    listRotations();
    rotationsListed = true;
  }

  if (nextRotation == rotationNodes.size())
    return nullptr;
  return std::exchange(rotationNodes[nextRotation++], nullptr);
}

/* at first we check if movement is possible at all in the current direction, if so
 * the next thing to do is to check if something can be removed, and finally we look for longer
 * movements in the actual direction
 */
disassemblerNode_c * movementAnalysator_c::find(void) {

  if (byGroups) {
    disassemblerNode_c * n = findByGroups();
    stats.nodesReturned += n != nullptr;
    return n;
  }

  disassemblerNode_c * n = 0;

  // repeat until we either find a movement or have checked everything
  while (!n) {

    switch (nextstate) {
      case 0:
        // check, if a single piece can be removed
        if (canRemove[nextdir >> 1] && checkmovement(1, 30000))
          n = newNode(30000);
        if (n && skipPartialRemovals)
          noteRemoval(n);

        nextpiece++;
        if (nextpiece >= next_pn) {
          nextpiece = 0;
          nextdir++;
          if (nextdir >= 2*cache->numDirections()) {
            nextstate++;
            nextdir = 0;
          }
        }
        break;
      case 1:
        // check, if a group of pieces can be removed
        if (canRemove[nextdir >> 1] && checkmovement(next_pn/2, 30000))
          n = newNode(30000);
        if (n && skipPartialRemovals)
          noteRemoval(n);

        nextpiece++;
        if (nextpiece >= next_pn) {
          nextpiece = 0;
          nextdir++;
          if (nextdir >= 2*cache->numDirections()) {
            nextstate++;
            nextdir = 0;
            nodes->clear();
          }
        }
        break;
      case 2:
        // check, if pieces can be moved
        if ((nextstep <= maxstep) && (nextstep <= maxSteps[nextdir >> 1]) && checkmovement(next_pn/2, nextstep)
            && !(skipPartialRemovals && canRemove[nextdir >> 1] && slideIsPartOfRemoval())) {
          n = newNode(nextstep);
          bt_assert(n);

          // we need to merge the gained node with all already found
          // nodes with the same step and if that leads to valid new nodes
          // we also need to return those

          // but first we check, if we have this node already found (maybe via a merger)
          // and if so we delete it
          if (nodes->insert(n)) {
            delete n;
            n = 0;

          } else {

            nextstate = 99;
            state99node = n;
            nodes->initScan();
            state99nextState = 2;
          }

          // if we can move something, we try larger steps
          nextstep++;

        } else {

          // if not, lets try the next piece
          nextstep = 1;
          nextpiece++;
          if (nextpiece >= next_pn) {
            nextpiece = 0;
            nextdir++;
            nodes->clear();
            if (nextdir >= 2*cache->numDirections()) {
              nextstate++;
            }
          }
        }
        break;

      case 99:

        // this is a special state that takes the last found node and creates mergers with all
        // the already found nodes.
        // a merger is a new node that contains the movement of one node AND the movement of
        // the 2nd node at the same time. Of course both nodes need to point into the same
        // direction and in both nodes the pieces need to be moved by
        // the same amount
        //
        // This is needed because when moving groups of pieces and both pieces are independent of
        // one another the code above alone wont find movements where both pieces are moved at
        // the same time but rather one after the other

        {
          const disassemblerNode_c * nd2 = nodes->nextScan();

          if (nd2) {
            n = newNodeMerge(state99node, nd2);

            // if the node is valid check if we already know that node, if so
            // delete it
            if (n && nodes->insert(n)) {
              delete n;
              n = 0;
            }

          } else
            nextstate = state99nextState;
        }

        break;

      case 3:
        // rotation moves, only when rotation tables were given; without
        // them this is the end of the search as it always was
        n = findRotation();
        if (!n)
          return 0;
        break;

      default:
        // endstate, do nothing
        return 0;
    }
  }

  stats.nodesReturned++;
  return n;
}

/*
  This is a cut-down version of find that is only intended to find the first possible move, and it must
  involve the indicated piece and be in the indicated direction
  and we'll do the preparation call from within this routine too, so we only have to call one routine from outside
*/
disassemblerNode_c * movementAnalysator_c::findMatching(disassemblerNode_c * nd, const std::vector<unsigned int> & pcs, unsigned int piece, int dx, int dy, int dz) {

  /* note that a language with lightweight threads and pipes could have done the find method as a generator instead of a state machine,
  and then we wouldn't be passing arguments around in these instance variables */


  // the direction is already determined, but we need to calculate it from the coordinates I guess
  {
    // calculate the direction from (dx,dy,dz)
    // we need to use getDirection in reverse
    int numDirs = cache->numDirections();
    int dx0, dy0, dz0;
    int dirIdx;
    for (dirIdx = 0; dirIdx < numDirs; dirIdx++) {
      cache->getDirection(dirIdx, &dx0, &dy0, &dz0);
      if ((dx0 == dx) && (dy0 == dy) && (dz0 == dz)) {
        nextdir = dirIdx << 1;
        break;
      }
      if ((dx0 == -dx) && (dy0 == -dy) && (dz0 == -dz)) {
        nextdir = (dirIdx << 1) | 1;
        break;
      }
    }

    // if there's no matching direction, we can't find any moves
    // note that presently, this may actually happen with odd grid types
    if (!(dirIdx < numDirs)) return 0;  // failed to find a matching direction
  }

  // use the piece id mapping array to determine the correct piece id to use in the disassembler
  // but note that it's the inverse of the mapping we need, so we apply it backwards with a loop
  // this routine is presently only called once in response to a user action, so this is fine
  {
    unsigned int i = 0;
    while (i < pcs.size())
    {
      if (pcs[i] == piece) break;
      i++;
    }
    bt_assert(i < pcs.size());  // failed to find a matching piece id
    nextpiece = i;
  }

  nextstep = 1;           // always 1 for this operation
  nextstate = 2;          // doesn't matter since we're not a state machine
  next_pn = pcs.size();

  searchnode = nd;
  pieces = &pcs;

  // calculate the movement matrices
  prepare();

  if (byGroups) {
    const uint64_t group = nextstep <= maxSteps[nextdir >> 1] ? movingGroup(nextpiece, nextstep) : 0;
    return group ? nodeOfGroup(group, nextstep) : nullptr;
  }

  if (nextstep <= maxSteps[nextdir >> 1] && checkmovement(next_pn/2, nextstep)) {
    // we found a move
    disassemblerNode_c * n = newNode(nextstep);
    bt_assert(n);
    return n;
  }

  // indicate no valid move
  return 0;
}

void movementAnalysator_c::completeFind(disassemblerNode_c * searchnode, const std::vector<unsigned int> & pieces, std::vector<disassemblerNode_c*> * result) {

  init_find(searchnode, pieces);

  for (unsigned int i = 0; i < result->size(); i++)
    delete (*result)[i];
  result->clear();

  disassemblerNode_c * nd;

  maxstep = 1;

  /* duplicates are freed only once the search is over, as find() may still
   * merge with the node it returned last; owned here, so that they are
   * freed too when find() throws (a bt_assert on a bad hotspot, say) */
  std::vector<std::unique_ptr<disassemblerNode_c>> toremove;

  while ((nd = find()) != 0) {
    for (unsigned int i = 0; i < result->size(); i++) {
      if (*(*result)[i] == *nd) {
        toremove.emplace_back(nd);
        nd = 0;
        break;
      }
    }

    if (nd)
      result->push_back(nd);
  }

  maxstep = (unsigned int)-1;
}


/* ---------------------------------------------------------------------------
 * Rotation moves (design/2026-10-19-rotation-moves.md)
 * ------------------------------------------------------------------------ */

const std::vector<rotationGeometry::cell_t> &
movementAnalysator_c::cellsAroundHotspot(unsigned int part, unsigned int trans) {

  bt_assert(part < hotspotCells.size());

  std::vector<std::vector<rotationGeometry::cell_t>> & byTrans = hotspotCells[part];
  bt_assert(trans < byTrans.size());

  /* a piece has at least one cube, so empty means not computed yet */
  std::vector<rotationGeometry::cell_t> & cells = byTrans[trans];
  if (cells.empty()) {
    std::unique_ptr<voxel_c> v(rotationProblem->getGridType()->getVoxel(*partVoxels[part]));
    bt_assert2(v->transform(trans));
    for (unsigned int z = 0; z < v->getZ(); z++)
      for (unsigned int y = 0; y < v->getY(); y++)
        for (unsigned int x = 0; x < v->getX(); x++)
          if (v->isFilled(x, y, z))
            cells.push_back({ (int)x - v->getHx(), (int)y - v->getHy(), (int)z - v->getHz() });
  }

  return cells;
}

void movementAnalysator_c::clearRotations(void) {
  for (disassemblerNode_c * n : rotationNodes)
    if (n && n->decRefCount())
      delete n;
  rotationNodes.clear();
  nextRotation = 0;
  rotationsListed = false;
  removedGroups.clear();
}

namespace {

/* The cells of all pieces of a search node and which piece owns which cell,
 * as a dense map over their bounding box. */
class ownerMap_c {

  public:

    ownerMap_c(const std::vector<std::vector<rotationGeometry::cell_t>> & world) {
      bool first = true;
      for (const auto & cells : world)
        for (const rotationGeometry::cell_t & c : cells) {
          if (first) {
            x0 = x1 = c.x; y0 = y1 = c.y; z0 = z1 = c.z;
            first = false;
          }
          x0 = std::min(x0, c.x); x1 = std::max(x1, c.x);
          y0 = std::min(y0, c.y); y1 = std::max(y1, c.y);
          z0 = std::min(z0, c.z); z1 = std::max(z1, c.z);
        }
      sx = x1 - x0 + 1;
      sy = y1 - y0 + 1;
      owner.assign((size_t)sx * sy * (z1 - z0 + 1), -1);
      for (size_t i = 0; i < world.size(); i++)
        for (const rotationGeometry::cell_t & c : world[i])
          owner[((size_t)(c.z - z0) * sy + (c.y - y0)) * sx + (c.x - x0)] = (int8_t)i;
    }

    /** the piece at the cell, -1 for none */
    int operator()(int x, int y, int z) const {
      if (x < x0 || y < y0 || z < z0 || x > x1 || y > y1 || z > z1)
        return -1;
      return owner[((size_t)(z - z0) * sy + (y - y0)) * sx + (x - x0)];
    }

  private:

    int x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0, sx = 0, sy = 0;
    std::vector<int8_t> owner;
};

}

/* The pivots at which piece j blocks piece i on every path, relative to i's
 * hotspot. Blocking is pairwise between cubes: a static cube s blocks a
 * moving cube m at pivot P iff s - P is in blockedOnAllPaths(m - P), i.e.
 * iff m - P is in pivotsBlockedAt(s - m). So the set is the union, over the
 * cube pairs in a common layer, of m - pivotsBlockedAt(s - m). */
const rotationPivotSet_t *
movementAnalysator_c::blockingPivots(unsigned int i, unsigned int j, unsigned int axis, unsigned int sense) {

  const unsigned int partI = piecePart[(*pieces)[i]], partJ = piecePart[(*pieces)[j]];
  const unsigned int transI = searchnode->getTrans(i), transJ = searchnode->getTrans(j);
  const int dx = searchnode->getX(j) - searchnode->getX(i);
  const int dy = searchnode->getY(j) - searchnode->getY(i);
  const int dz = searchnode->getZ(j) - searchnode->getZ(i);

  /* parts get 24 bits each, orientations 8, offsets 16 */
  const rotationPairKey_t key = {
    ((uint64_t)partI << 40) | ((uint64_t)partJ << 16) | (transI << 8) | transJ,
    ((uint64_t)(uint16_t)dx << 32) | ((uint64_t)(uint16_t)dy << 16) | (uint16_t)dz |
      ((uint64_t)axis << 48) | ((uint64_t)sense << 50)
  };

  auto found = localPairs.find(key);
  if (found != localPairs.end())
    return found->second;

  const rotationPivotSet_t * shared;
  if (rotation->lookup(key, &shared)) {
    localPairBytes += LOCAL_NODE_BYTES;
    return localPairs[key] = shared;
  }

  std::unique_ptr<rotationPivotSet_t> set = computeBlockingPivots(i, j, axis, sense);
  const rotationPivotSet_t * stored = rotation->store(key, set);
  /* store() hands the set back when the shared cache is full (and returns
   * it), or when another worker stored this key first (and returns that
   * one's); only the first case needs keeping, the duplicate goes */
  if (set && stored == set.get()) {
    localPairBytes += set->bytes();
    ownPairs.push_back(std::move(set));
  }
  localPairBytes += LOCAL_NODE_BYTES;
  return localPairs[key] = stored;
}

/* The computation behind blockingPivots, for a pair not in any cache. */
std::unique_ptr<rotationPivotSet_t>
movementAnalysator_c::computeBlockingPivots(unsigned int i, unsigned int j, unsigned int axis, unsigned int sense) {

  const unsigned int partI = piecePart[(*pieces)[i]], partJ = piecePart[(*pieces)[j]];
  const unsigned int transI = searchnode->getTrans(i), transJ = searchnode->getTrans(j);
  const int dx = searchnode->getX(j) - searchnode->getX(i);
  const int dy = searchnode->getY(j) - searchnode->getY(i);
  const int dz = searchnode->getZ(j) - searchnode->getZ(i);
  const rotationGeometry::rotationTables_c & tables = rotation->closureTables();
  const bool endPose = rotation->endPoseClosure();

  const planeCells_t & pi = planeCells(partI, transI, axis);
  const planeCells_t & pj = planeCells(partJ, transJ, axis);
  const int reach = 2 * tables.getRadius();

  /* j's cubes are offset by the hotspots' difference */
  int du, dv;
  rotationGeometry::inPlaneDoubled(dx, dy, dz, axis, &du, &dv);
  const int da = rotationGeometry::axialCoordinate(dx, dy, dz, axis);

  /* Only pivots within the tables' reach of every cube of i matter: at any
   * other pivot i cannot turn at all. A piece wider than that never turns. */
  const int qu0 = pi.umax - reach, qu1 = pi.umin + reach;
  const int qv0 = pi.vmax - reach, qv1 = pi.vmin + reach;
  if (qu0 > qu1 || qv0 > qv1)
    return nullptr;

  pivotScratch.clear();
  int minU = INT_MAX, maxU = INT_MIN, minV = INT_MAX, maxV = INT_MIN;

  /* pair up the cubes layer by layer; both lists are sorted by layer */
  auto mi = pi.cubes.begin(), mj = pj.cubes.begin();
  while (mi != pi.cubes.end() && mj != pj.cubes.end()) {
    if (mi->layer < mj->layer + da) { ++mi; continue; }
    if (mj->layer + da < mi->layer) { ++mj; continue; }

    const int layer = mi->layer;
    auto ei = mi, ej = mj;
    while (ei != pi.cubes.end() && ei->layer == layer) ++ei;
    while (ej != pj.cubes.end() && ej->layer + da == layer) ++ej;

    auto block = [&](int qu, int qv) {
      if (qu < qu0 || qu > qu1 || qv < qv0 || qv > qv1)
        return;
      minU = std::min(minU, qu); maxU = std::max(maxU, qu);
      minV = std::min(minV, qv); maxV = std::max(maxV, qv);
      pivotScratch.push_back({ qu, qv });
    };

    for (auto m = mi; m != ei; ++m)
      for (auto c = mj; c != ej; ++c) {
        const int su = c->u + du - m->u, sv = c->v + dv - m->v;
        if (endPose) {
          /* slow: only where i's cube turns onto j's */
          int ou, ov;
          if (rotationGeometry::endPosePivot(sense, su, sv, &ou, &ov))
            block(m->u - ou, m->v - ov);
        } else
          for (const auto & [ou, ov] : tables.pivotsBlockedAt(sense, su, sv))
            block(m->u - ou, m->v - ov);
      }

    mi = ei;
    mj = ej;
  }

  if (pivotScratch.empty())
    return nullptr;

  /* the set stores its box in 16 bits; a hotspot far from the shape (an
   * unchecked one from a file) could put it outside */
  if (minU < INT16_MIN || minV < INT16_MIN || maxU - minU >= INT16_MAX || maxV - minV >= INT16_MAX ||
      maxU > INT16_MAX || maxV > INT16_MAX)
    bt_te("blockingPivots: pivot offsets beyond the 16-bit range");

  auto set = std::make_unique<rotationPivotSet_t>();
  set->u0 = (int16_t)minU;
  set->v0 = (int16_t)minV;
  set->width = (int16_t)(maxU - minU + 1);
  set->height = (int16_t)(maxV - minV + 1);
  set->bits.assign(((size_t)set->width * set->height + 63) / 64, 0);
  for (const auto & [qu, qv] : pivotScratch) {
    const size_t b = (size_t)(qu - minU) * set->height + (qv - minV);
    set->bits[b >> 6] |= uint64_t(1) << (b & 63);
  }
  return set;
}

const movementAnalysator_c::planeCells_t &
movementAnalysator_c::planeCells(unsigned int part, unsigned int trans, unsigned int axis) {

  std::vector<planeCells_t> & byTrans = planeCellCache[part];
  bt_assert(3 * trans + axis < byTrans.size());

  planeCells_t & pc = byTrans[3 * trans + axis];
  if (pc.cubes.empty()) {
    pc.umin = pc.vmin = INT_MAX;
    pc.umax = pc.vmax = INT_MIN;
    for (const rotationGeometry::cell_t & c : cellsAroundHotspot(part, trans)) {
      planeCells_t::cube_t q;
      q.layer = rotationGeometry::axialCoordinate(c.x, c.y, c.z, axis);
      rotationGeometry::inPlaneDoubled(c.x, c.y, c.z, axis, &q.u, &q.v);
      pc.umin = std::min(pc.umin, q.u); pc.umax = std::max(pc.umax, q.u);
      pc.vmin = std::min(pc.vmin, q.v); pc.vmax = std::max(pc.vmax, q.v);
      pc.cubes.push_back(q);
    }
    std::stable_sort(pc.cubes.begin(), pc.cubes.end());
  }

  return pc;
}

namespace {

/* The groups that may turn, given for every piece the pieces that block it
 * on every path: unions of the closures of single pieces under "blocked
 * by", leaving out every closure that needs a piece outside covered (see
 * outOfReachMayTurn), and the group of all pieces (nothing moves relative
 * to anything). With very many distinct closures the pieces are loose and
 * only the single closures are returned; tooManyClosures says so, as
 * unions may have turned. */
std::vector<uint32_t> closedGroups(const std::vector<uint32_t> & blockers, uint32_t covered, unsigned int pn,
                                   bool * tooManyClosures) {

  const uint32_t forbidden = ~covered;
  const uint32_t all = (pn == 32) ? ~0u : (1u << pn) - 1;
  std::vector<uint32_t> seeds;
  for (unsigned int i = 0; i < pn; i++) {
    if (!(covered & (1u << i)))
      continue;
    uint32_t c = 1u << i, todo = c;
    while (todo && !(c & forbidden)) {
      unsigned int j = std::countr_zero(todo);
      todo &= todo - 1;
      uint32_t add = blockers[j] & ~c;
      c |= add;
      todo |= add;
    }
    if (!(c & forbidden) && c != all)
      seeds.push_back(c);
  }
  std::sort(seeds.begin(), seeds.end());
  seeds.erase(std::unique(seeds.begin(), seeds.end()), seeds.end());

  if (seeds.size() > 16) {
    *tooManyClosures = true;
    return seeds;
  }

  /* every union once: each closure joined to all unions so far */
  std::vector<uint32_t> groups;
  for (uint32_t s : seeds) {
    const size_t before = groups.size();
    groups.push_back(s);
    for (size_t g = 0; g < before; g++) {
      const uint32_t u = groups[g] | s;
      if (u != all && u != groups[g] && u != s)
        groups.push_back(u);
    }
    std::sort(groups.begin(), groups.end());
    groups.erase(std::unique(groups.begin(), groups.end()), groups.end());
  }
  return groups;
}

/* Whether a proper group holding a piece out of the tables' reach may turn
 * at this pivot, which the search then skipped. relation: for every piece
 * the pieces it cannot turn without, a necessary condition for a turn (the
 * tables' "blocks on every path" where they reach, and for every piece "a
 * cube of it turns onto a cube of the other", which no motion avoids).
 * Every proper group closed under it leaves out some piece e and every
 * piece that needs e, so it lies within all but those; it is enough to ask
 * these largest ones whether they hold a piece out of reach and have the
 * pivot in their footprint (inFootprint). The relation knows less than
 * the full tables would, so this can over-report, never miss. */
template <class footprint_t>
bool outOfReachMayTurn(const std::vector<uint32_t> & relation, uint32_t uncovered, uint32_t all, unsigned int pn,
                       const footprint_t & inFootprint) {
  for (unsigned int e = 0; e < pn; e++) {
    uint32_t needE = 1u << e;
    for (bool grown = true; grown; ) {
      grown = false;
      for (unsigned int k = 0; k < pn; k++)
        if (!(needE & (1u << k)) && (relation[k] & needE)) {
          needE |= 1u << k;
          grown = true;
        }
    }
    const uint32_t group = all & ~needE;
    if ((group & uncovered) && inFootprint(group))
      return true;
  }
  return false;
}

}

/* The node reached by turning the pieces of group about the doubled
 * in-plane pivot (pu, pv) by a quarter in sense ^ inverse: along path
 * number path of the family of sense, or, when inverse, while the other
 * pieces follow that path relative to them. */
void movementAnalysator_c::addRotationNode(uint32_t group, unsigned int axis, unsigned int sense,
                                           int pu, int pv, int path, bool inverse) {

  const symmetries_c * sym = rotationProblem->getGridType()->getSymmetries();
  const unsigned int pn = pieces->size();
  int hx, hy, hz;
  rotationGeometry::pivotOf(axis, pu, pv, &hx, &hy, &hz);

  disassemblerNode_c * n = disassemblerNode_c::create(pn, searchnode,
      disassemblerNode_c::ROTATION_DIR_BASE + 4 * axis + 2 * (inverse ? 1 : 0) + sense, path);
  const unsigned int turn = sense ^ (inverse ? 1 : 0);
  for (unsigned int i = 0; i < pn; i++) {
    int x = searchnode->getX(i), y = searchnode->getY(i), z = searchnode->getZ(i);
    trans_t t = searchnode->getTrans(i);
    if (group & (1u << i)) {
      rotationGeometry::turnAbout(&x, &y, &z, hx, hy, hz, axis, turn);
      t = sym->transAdd(t, rotationGeometry::quarterTurnTrans(axis, turn));
      /* the brick grid has all 24 orientations, so a turn always has one */
      bt_assert(t != TND);
      /* states hold canonical orientations (see rotationContext_c) */
      const rotationContext_c::canonical_t c = rotation->canonical((*pieces)[i], t);
      x += c.dx;
      y += c.dy;
      z += c.dz;
      t = c.trans;
    }
    n->set(i, x, y, z, t);
  }
  n->setRotation(pu, pv, group);
  rotationNodes.push_back(n);
}

/* Generate every rotation move of the search node.
 *
 * Groups: any group but all pieces. Piece 0 stays in place in every state
 * (which keeps the states canonical), so a group with piece 0 is recorded
 * as the rest turning the other way, following the path inverted: the same
 * relative motion. It still has to be searched as a group of its own,
 * because the rest is generally not in the path family (a shift turns
 * along with an inverted wiggle or slide) and pivots and reach are judged
 * on the turning group's footprint. Blocking is pairwise -- along a fixed path every cube pair
 * collides or not on its own -- so, like Bill Cutler's movement matrices
 * for translations, for each axis, pivot and sense we know which pieces
 * block which on every path of the family (this includes landing on
 * another piece; see blockingPivots). A group can only turn if it contains
 * every piece that blocks one of its members, i.e. if it is closed under
 * that relation, and every closed group is a union of closures of single
 * pieces. So only unions of closures are checked path by path against the
 * tables. That yields exactly the moves of an exhaustive enumeration: a
 * group that can turn on some path is closed under "blocks on every path".
 * Except with more than 16 distinct closures, where only the closures
 * themselves are tried, not their unions (SKIP_GROUPS reports it).
 *
 * Modes (rotationMode_e): fast takes the relation from the model's tables.
 * Balanced from its gate tables, the model's with more play
 * (rotationContext_c::closureTables), which block less, so more groups are
 * checked; a turn no family path clears at the model's play but one clears
 * at the gate's is handed to the planner, which looks for any motion at
 * the model's play (rotationContext_c::plannedPath). Slow needs no second
 * tables: its relation is only "a cube of i turns onto a cube of j"
 * (rotationGeometry::endPosePivot), which no motion can avoid, so the
 * groups are exactly those with a free end pose, and every turn of them no
 * family path clears goes to the planner.
 *
 * Pivots: cube centres and cube corners within the turning group's
 * footprint; edge midpoints cannot map the lattice onto itself. */
void movementAnalysator_c::listRotations(void) {

  using rotationGeometry::cell_t;

  const unsigned int pn = pieces->size();

  if (pn < 2)
    return;
  if (pn > MAX_ROTATION_PIECES) {
    rotation->noteSkipped(rotationContext_c::SKIP_PIECES);
    return;
  }

  const rotationGeometry::rotationTables_c & tables = rotation->tables();
  /* balanced takes the groups from its gate tables, see above */
  const rotationGeometry::rotationTables_c & closure = rotation->closureTables();
  /* both are asked for with the problem's radius, but either may come from
   * the cache with a larger one: only cubes both cover can be looked up, and
   * only within the problem's radius, so that the turns found do not depend
   * on which tables earlier solves left in the cache */
  const int reach = 2 * std::min({ rotation->radius(), tables.getRadius(), closure.getRadius() });
  const uint32_t all = (pn == 32) ? ~0u : (1u << pn) - 1;

  std::vector<std::vector<cell_t>> world(pn);
  for (unsigned int i = 0; i < pn; i++)
    for (const cell_t & c : cellsAroundHotspot(piecePart[(*pieces)[i]], searchnode->getTrans(i)))
      world[i].push_back({ searchnode->getX(i) + c.x, searchnode->getY(i) + c.y, searchnode->getZ(i) + c.z });
  const ownerMap_c ownerAt(world);

  std::vector<cell_t> moving, stat;
  std::vector<uint32_t> blockers(pn), relation(pn);
  std::vector<const rotationPivotSet_t *> pairs(pn * pn);
  const bool pivotRows = rotation->getSettings().pivotRows;
  std::vector<uint32_t> rowBlockers;
  std::vector<std::vector<cell_t>> turned(pn);

  for (unsigned int axis = 0; axis < 3; axis++) {

    /* in-plane doubled footprint and hotspot of every piece */
    std::vector<int> umin(pn, INT_MAX), umax(pn, INT_MIN), vmin(pn, INT_MAX), vmax(pn, INT_MIN), hu(pn), hv(pn);
    for (unsigned int i = 0; i < pn; i++) {
      rotationGeometry::inPlaneDoubled(searchnode->getX(i), searchnode->getY(i), searchnode->getZ(i), axis, &hu[i], &hv[i]);
      for (const cell_t & c : world[i]) {
        int u, v;
        rotationGeometry::inPlaneDoubled(c.x, c.y, c.z, axis, &u, &v);
        umin[i] = std::min(umin[i], u); umax[i] = std::max(umax[i], u);
        vmin[i] = std::min(vmin[i], v); vmax[i] = std::max(vmax[i], v);
      }
    }
    /* pivots: within the footprint of the pieces */
    const int pumin = *std::min_element(umin.begin(), umin.end()) - 1;
    const int pumax = *std::max_element(umax.begin(), umax.end()) + 1;
    const int pvmin = *std::min_element(vmin.begin(), vmin.end()) - 1;
    const int pvmax = *std::max_element(vmax.begin(), vmax.end()) + 1;
    /* the pivot (pu, pv) lies in the group's footprint, or next to it */
    auto inFootprintOf = [&](uint32_t group, int pu, int pv) {
      int gumin = INT_MAX, gumax = INT_MIN, gvmin = INT_MAX, gvmax = INT_MIN;
      for (uint32_t m = group; m; m &= m - 1) {
        const unsigned int i = std::countr_zero(m);
        gumin = std::min(gumin, umin[i]); gumax = std::max(gumax, umax[i]);
        gvmin = std::min(gvmin, vmin[i]); gvmax = std::max(gvmax, vmax[i]);
      }
      return pu >= gumin - 1 && pu <= gumax + 1 && pv >= gvmin - 1 && pv <= gvmax + 1;
    };

    for (unsigned int sense = 0; sense < 2; sense++) {

      /* make room before filling pairs, never while: clearing frees the
       * sets of ownPairs that pairs may already point to */
      if (localPairBytes > MAX_LOCAL_BYTES) {
        localPairs.clear();
        ownPairs.clear();
        localPairBytes = 0;
      }
      for (unsigned int i = 0; i < pn; i++)
        for (unsigned int j = 0; j < pn; j++)
          pairs[i * pn + j] = (i == j) ? nullptr : blockingPivots(i, j, axis, sense);

      /* a turn about a pivot is the turn about the origin and a shift */
      for (unsigned int i = 0; i < pn; i++) {
        turned[i] = world[i];
        for (cell_t & c : turned[i])
          rotationGeometry::quarterTurn(&c.x, &c.y, &c.z, axis, sense);
      }

      for (int pu = pumin; pu <= pumax; pu++) {

        if (pivotRows) {
          /* blockers of every pivot of the row, from the pairs' bits */
          rowBlockers.assign((size_t)(pvmax - pvmin + 1) * pn, 0);
          for (unsigned int i = 0; i < pn; i++)
            for (unsigned int j = 0; j < pn; j++)
              if (const rotationPivotSet_t * set = pairs[i * pn + j])
                set->eachInRow(pu - hu[i], [&](int v) {
                  v += hv[i];
                  if (v >= pvmin && v <= pvmax)
                    rowBlockers[(size_t)(v - pvmin) * pn + i] |= 1u << j;
                });
        }

        for (int pv = pvmin; pv <= pvmax; pv++) {

          /* edge-midpoint pivots cannot map the lattice onto itself */
          if ((pu ^ pv) & 1)
            continue;

          /* pieces with cubes beyond the tables' radius cannot turn here:
           * skip, never guess */
          uint32_t covered = 0;
          for (unsigned int i = 0; i < pn; i++)
            if (umax[i] - pu <= reach && pu - umin[i] <= reach && vmax[i] - pv <= reach && pv - vmin[i] <= reach)
              covered |= 1u << i;
          if (pivotRows)
            std::copy_n(rowBlockers.begin() + (size_t)(pv - pvmin) * pn, pn, blockers.begin());
          else
            for (unsigned int i = 0; i < pn; i++) {
              blockers[i] = 0;
              for (unsigned int j = 0; j < pn; j++)
                if (pairs[i * pn + j] && pairs[i * pn + j]->test(pu - hu[i], pv - hv[i]))
                  blockers[i] |= 1u << j;
            }

          int hx, hy, hz;
          rotationGeometry::pivotOf(axis, pu, pv, &hx, &hy, &hz);
          cell_t shift = { 0, 0, 0 };
          rotationGeometry::turnAbout(&shift.x, &shift.y, &shift.z, hx, hy, hz, axis, sense);

          /* The groups with a piece out of reach are skipped (closedGroups
           * starts only from covered pieces). Reported only if one may
           * turn: what the tables cannot say about those pieces, the end
           * pose does. Once a piece has slid out, it is out of reach from
           * the far side's pivots, where its turned cubes mostly land on
           * other pieces. */
          const uint32_t uncovered = all & ~covered;
          if (uncovered && !(rotation->getSkipped() & rotationContext_c::SKIP_RADIUS)) {
            for (unsigned int i = 0; i < pn; i++) {
              relation[i] = blockers[i];
              for (const cell_t & c : turned[i]) {
                const int o = ownerAt(c.x + shift.x, c.y + shift.y, c.z + shift.z);
                if (o >= 0 && o != (int)i)
                  relation[i] |= 1u << o;
              }
            }
            if (outOfReachMayTurn(relation, uncovered, all, pn,
                                  [&](uint32_t group) { return inFootprintOf(group, pu, pv); }))
              rotation->noteSkipped(rotationContext_c::SKIP_RADIUS);
          }
          if (!covered)
            continue;

          bool tooManyClosures = false;
          const std::vector<uint32_t> groups = closedGroups(blockers, covered, pn, &tooManyClosures);
          if (tooManyClosures)
            rotation->noteSkipped(rotationContext_c::SKIP_GROUPS);

          for (uint32_t group : groups) {

            if (!inFootprintOf(group, pu, pv))
              continue;

            /* a group that can come out is that one removal (or the rest
             * against it, the same motion): not also a turn at every pivot
             * it reaches (skipPartialRemovals) */
            if (skipPartialRemovals && std::any_of(removedGroups.begin(), removedGroups.end(), [&](uint32_t r) {
                  return r == group || r == (all & ~group);
                }))
              continue;

            /* the end pose is free by closure; it must change something */
            bool unchanged = true;
            for (uint32_t m = group; m && unchanged; m &= m - 1) {
              const unsigned int i = std::countr_zero(m);
              for (const cell_t & c : turned[i]) {
                if (ownerAt(c.x + shift.x, c.y + shift.y, c.z + shift.z) != (int)i) {
                  unchanged = false;
                  break;
                }
              }
            }
            if (unchanged)
              continue;

            moving.clear();
            for (uint32_t m = group; m; m &= m - 1) {
              const auto & cells = world[std::countr_zero(m)];
              moving.insert(moving.end(), cells.begin(), cells.end());
            }

            auto isStatic = [&](int x, int y, int z) {
              const int o = ownerAt(x, y, z);
              return o >= 0 && !((group >> o) & 1u);
            };
            auto buildStat = [&]() -> const std::vector<cell_t> & {
              stat.clear();
              for (uint32_t m = all & ~group; m; m &= m - 1) {
                const auto & cells = world[std::countr_zero(m)];
                stat.insert(stat.end(), cells.begin(), cells.end());
              }
              return stat;
            };
            const int path = rotation->turnPath(moving, isStatic, buildStat, axis, hx, hy, hz, sense);
            if (path < 0)
              continue;

            if (!(group & 1u))
              addRotationNode(group, axis, sense, pu, pv, path, false);
            else if ((unsigned int)path < tables.size() && tables.table(sense, path).getSpec().kind == rotationGeometry::PATH_PURE) {
              /* the inverse of a pure turn is the pure turn the other way */
              bt_assert(tables.table(sense ^ 1, 0).getSpec().kind == rotationGeometry::PATH_PURE);
              addRotationNode(all & ~group, axis, sense ^ 1, pu, pv, 0, false);
            } else
              addRotationNode(all & ~group, axis, sense, pu, pv, path, true);
          }
        }
      }
    }
  }
}
