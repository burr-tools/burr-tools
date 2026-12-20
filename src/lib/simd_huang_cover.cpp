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
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "simd_huang_cover.h"
#include "assembler_pool.h"
#include "bt_assert.h"

#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <thread>
#include <mutex>
#include <stop_token>

template <typename BitsetType>
SimdHuangCover<BitsetType>::SimdHuangCover(unsigned int num_cols, unsigned int num_s, const solverSettings_t & settings)
  : num_columns(num_cols), num_shapes(num_s) {
  columns.resize(num_columns + 1);
  col_to_vbit.assign(num_columns + 1, UINT32_MAX);

  use_avx2 = settings.avx2();
  use_avx512 = settings.avx512();
  use_neon = settings.neon();
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  if (use_avx2 || use_avx512)
    use_popcnt = __builtin_cpu_supports("popcnt");
  if (use_avx512) {
    use_vpopcntdq = __builtin_cpu_supports("avx512vpopcntdq");
    use_avx512bw = __builtin_cpu_supports("avx512bw");
  }
#endif
  fanout = settings.splitFanout;
  donate = settings.donate;
  cover_precheck = settings.coverPrecheck;
  donateEvery = settings.donateEvery;
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::setColumnBounds(
  unsigned int col,
  unsigned int min_w,
  unsigned int max_w,
  bool is_voxel,
  bool is_shape,
  bool is_range,
  bool is_hole
) {
  bt_assert(col > 0 && col <= num_columns);

  /* search() checks voxel columns with placed_voxels.containsAll(required_voxels),
   * which is a presence test: it cannot distinguish weight 1 from weight n. A
   * voxel column demanding more than one unit would be reported satisfied at
   * one, so the contract for this class is min_weight <= 1 on voxel columns.
   * assembler_1_c always sets 1 for real voxels and 0 for hole columns.
   */
  bt_assert(!is_voxel || min_w <= 1);

  if (col >= columns.size()) {
    columns.resize(col + 1);
    col_to_vbit.resize(col + 1, UINT32_MAX);
  }

  uint32_t vbit = UINT32_MAX;
  if (is_voxel) {
    if (col_to_vbit[col] == UINT32_MAX) {
      bt_assert(num_voxel_bits < BitsetType::NUM_WORDS * 64);
      vbit = num_voxel_bits++;
      if (vbit == 0)
        voxel_col_base = col;
      else if (col != voxel_col_base + vbit)
        contiguous_voxel_bits = false;
      col_to_vbit[col] = vbit;
      vbit_to_col.push_back(col);
    } else {
      vbit = col_to_vbit[col];
    }
  }

  /* Contribution this column already made to total_min_pieces, so that calling
   * setColumnBounds() twice for the same shape column replaces it rather than
   * double-counting. A double count would push the goal-check gate in search()
   * out of reach and silently suppress every solution.
   */
  const unsigned int prev_min_pieces = columns[col].is_shape ? columns[col].min_weight : 0u;

  columns[col].min_weight = min_w;
  columns[col].max_weight = max_w;
  columns[col].is_voxel = is_voxel;
  columns[col].is_shape = is_shape;
  columns[col].is_range = is_range;
  columns[col].is_hole = is_hole;

  if (is_shape) {
    total_min_pieces += min_w;
  }
  total_min_pieces -= prev_min_pieces;

  if (is_range) {
    has_range = true;
    range_column = col;
  }
  if (is_hole && std::find(hole_columns.begin(), hole_columns.end(), col) == hole_columns.end()) {
    /* guarded for the same reason as total_min_pieces above: a repeated call
     * must not list the same hole column twice and inflate the empty-hole
     * count that search() prunes on
     */
    hole_columns.push_back(col);
    if (is_voxel && vbit < BitsetType::NUM_WORDS * 64)
      hole_mask.set(vbit);
    else
      holes_are_voxels = false;
  }
  if (is_voxel && min_w > 0 && vbit < BitsetType::NUM_WORDS * 64) {
    required_voxels.set(vbit);
  }
  if (!rows.empty())
    req_voxel_cells_valid = false;
  active_column_list.push_back(col);
}

template <typename BitsetType>
uint32_t SimdHuangCover<BitsetType>::addRow(
  unsigned int node_id,
  unsigned int shape_id,
  unsigned int shape_col,
  unsigned int shape_row_idx,
  unsigned int range_weight,
  const std::vector<unsigned int> &cols,
  const std::vector<unsigned int> &weights
) {
  uint32_t idx = static_cast<uint32_t>(rows.size());
  Row r;
  r.node_id = node_id;
  r.shape_id = shape_id;
  r.shape_col = shape_col;
  r.shape_row_idx = shape_row_idx;
  r.range_weight = range_weight;
  bt_assert(cols.size() == weights.size());
  r.cells_begin = static_cast<uint32_t>(cells.size());
  r.cells_count = static_cast<uint32_t>(cols.size());
  for (size_t i = 0; i < cols.size(); i++)
    cells.push_back({cols[i], weights[i]});

  if (shape_id >= num_shapes || shape_id >= 65535u ||
      shape_col != shape_id + 1 || shape_col > num_columns || !columns[shape_col].is_shape) {
    dense_shape_ids = false;
  }
  if (!rows.empty()) {
    if (shape_id < last_added_shape)
      shapes_contiguous = false;
    else if (shape_id == last_added_shape && shape_row_idx <= rows.back().shape_row_idx)
      shapes_contiguous = false;
  }
  last_added_shape = shape_id;
  row_shape_id.push_back(static_cast<uint16_t>(shape_id < 65535u ? shape_id : 65535u));

  const size_t mask_off = row_masks.size();
  row_masks.resize(mask_off + BitsetType::NUM_WORDS, 0);
  uint64_t * mask_ptr = row_masks.data() + mask_off;

  r.req_cells_begin = static_cast<uint32_t>(req_voxel_cells.size());
  unsigned int shape_col_seen = 0;
  for (size_t i = 0; i < cols.size(); i++) {
    unsigned int c = cols[i];
    bt_assert(c > 0 && c <= num_columns);
    if (c == shape_col) {
      shape_col_seen++;
      if (weights[i] != 1)
        unit_cell_weights = false;
    } else if (has_range && c == range_column) {
      if (weights[i] != range_weight)
        unit_cell_weights = false;
    } else if (weights[i] != 1) {
      unit_cell_weights = false;
    }
    if (columns[c].is_voxel) {
      const unsigned int bit = col_to_vbit[c];
      bt_assert(bit < BitsetType::NUM_WORDS * 64);
      mask_ptr[bit >> 6] |= (uint64_t(1) << (bit & 63));
      if (weights[i] == 0)
        cover_precheck = false;
      if (columns[c].min_weight > 0) {
        if (c <= 65535u) {
          req_voxel_cells.push_back(static_cast<uint16_t>(c));
          if (c < req_voxel_min_col) req_voxel_min_col = c;
          if (c > req_voxel_max_col) req_voxel_max_col = c;
        } else {
          req_voxel_cells_valid = false;
        }
      }
    }
  }
  if (shape_col_seen != 1)
    unit_cell_weights = false;
  r.req_cells_count = static_cast<uint32_t>(req_voxel_cells.size()) - r.req_cells_begin;

  setNodeRow(node_id, idx);
  rows.push_back(std::move(r));
  return idx;
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::registerNodeAlias(unsigned int node_id, uint32_t row_idx) {
  setNodeRow(node_id, row_idx);
}

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
template <typename BitsetType>
__attribute__((target("popcnt")))
unsigned int SimdHuangCover<BitsetType>::countMissingPopcnt(
  const BitsetType &bits,
  const BitsetType &mask
) const {
  unsigned int n = 0;
  for (size_t i = 0; i < BitsetType::NUM_WORDS; ++i)
    n += static_cast<unsigned int>(__builtin_popcountll(mask.words[i] & ~bits.words[i]));
  return n;
}

template <typename BitsetType>
__attribute__((target("avx512f,avx512vpopcntdq")))
unsigned int SimdHuangCover<BitsetType>::countMissingVpopcnt(
  const BitsetType &bits,
  const BitsetType &mask
) const {
  if constexpr (BitsetType::NUM_WORDS >= 8) {
    constexpr size_t N_VEC = BitsetType::NUM_WORDS / 8;
    __m512i acc = _mm512_setzero_si512();
    for (size_t i = 0; i < N_VEC; ++i) {
      __m512i vb = _mm512_load_si512(reinterpret_cast<const void *>(&bits.words[i * 8]));
      __m512i vm = _mm512_load_si512(reinterpret_cast<const void *>(&mask.words[i * 8]));
      acc = _mm512_add_epi64(acc, _mm512_popcnt_epi64(_mm512_andnot_si512(vb, vm)));
    }
    return static_cast<unsigned int>(_mm512_reduce_add_epi64(acc));
  } else {
    return countMissingPopcnt(bits, mask);
  }
}

template <typename BitsetType>
__attribute__((target("avx512f,avx512bw")))
bool SimdHuangCover<BitsetType>::countVoxelMrvAvx512Bw(
  const FastU32Vec &act,
  const BitsetType &placed,
  unsigned int &min_metric,
  unsigned int &best_col,
  unsigned int &best_count
) const {
  const size_t nAct = act.size();
  if (nAct > 65535u)
    return false;

  uint64_t unp[16];
  size_t wIdx[16];
  size_t nW = 0;
  for (size_t w = 0; w < BitsetType::NUM_WORDS; ++w) {
    const uint64_t u = required_voxels.words[w] & ~placed.words[w];
    if (u != 0) {
      if (nW >= 16)
        return false;
      unp[nW] = u;
      wIdx[nW] = w;
      nW++;
    }
  }
  if (nW == 0)
    return true;

  const uint32_t * actPtr = act.data();
  const uint64_t * masks = row_masks.data();
  const __m512i neg1 = _mm512_set1_epi8(-1);

  if (nAct <= 255u) {
    const __m512i v255 = _mm512_set1_epi8(static_cast<char>(255));
    for (size_t b = 0; b < nW; b += 8) {
      const size_t K = std::min<size_t>(8, nW - b);
      __m512i acc[8];
      for (size_t k = 0; k < K; ++k)
        acc[k] = _mm512_setzero_si512();

      if (K == 1) {
        const size_t w0 = wIdx[b];
        __m512i a0 = _mm512_setzero_si512();
        for (size_t p = 0; p < nAct; ++p) {
          const uint64_t * rw = masks + static_cast<size_t>(actPtr[p]) * BitsetType::NUM_WORDS;
          a0 = _mm512_mask_sub_epi8(a0, static_cast<__mmask64>(rw[w0]), a0, neg1);
        }
        acc[0] = a0;
      } else if (K == 2) {
        const size_t w0 = wIdx[b], w1 = wIdx[b + 1];
        __m512i a0 = _mm512_setzero_si512(), a1 = _mm512_setzero_si512();
        for (size_t p = 0; p < nAct; ++p) {
          const uint64_t * rw = masks + static_cast<size_t>(actPtr[p]) * BitsetType::NUM_WORDS;
          a0 = _mm512_mask_sub_epi8(a0, static_cast<__mmask64>(rw[w0]), a0, neg1);
          a1 = _mm512_mask_sub_epi8(a1, static_cast<__mmask64>(rw[w1]), a1, neg1);
        }
        acc[0] = a0; acc[1] = a1;
      } else if (K == 3) {
        const size_t w0 = wIdx[b], w1 = wIdx[b + 1], w2 = wIdx[b + 2];
        __m512i a0 = _mm512_setzero_si512(), a1 = _mm512_setzero_si512(), a2 = _mm512_setzero_si512();
        for (size_t p = 0; p < nAct; ++p) {
          const uint64_t * rw = masks + static_cast<size_t>(actPtr[p]) * BitsetType::NUM_WORDS;
          a0 = _mm512_mask_sub_epi8(a0, static_cast<__mmask64>(rw[w0]), a0, neg1);
          a1 = _mm512_mask_sub_epi8(a1, static_cast<__mmask64>(rw[w1]), a1, neg1);
          a2 = _mm512_mask_sub_epi8(a2, static_cast<__mmask64>(rw[w2]), a2, neg1);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2;
      } else if (K == 4) {
        const size_t w0 = wIdx[b], w1 = wIdx[b + 1], w2 = wIdx[b + 2], w3 = wIdx[b + 3];
        __m512i a0 = _mm512_setzero_si512(), a1 = _mm512_setzero_si512(),
                a2 = _mm512_setzero_si512(), a3 = _mm512_setzero_si512();
        for (size_t p = 0; p < nAct; ++p) {
          const uint64_t * rw = masks + static_cast<size_t>(actPtr[p]) * BitsetType::NUM_WORDS;
          a0 = _mm512_mask_sub_epi8(a0, static_cast<__mmask64>(rw[w0]), a0, neg1);
          a1 = _mm512_mask_sub_epi8(a1, static_cast<__mmask64>(rw[w1]), a1, neg1);
          a2 = _mm512_mask_sub_epi8(a2, static_cast<__mmask64>(rw[w2]), a2, neg1);
          a3 = _mm512_mask_sub_epi8(a3, static_cast<__mmask64>(rw[w3]), a3, neg1);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3;
      } else {
        for (size_t p = 0; p < nAct; ++p) {
          const uint64_t * rw = masks + static_cast<size_t>(actPtr[p]) * BitsetType::NUM_WORDS;
          for (size_t k = 0; k < K; ++k)
            acc[k] = _mm512_mask_sub_epi8(acc[k], static_cast<__mmask64>(rw[wIdx[b + k]]), acc[k], neg1);
        }
      }

      __m512i vmin = v255;
      for (size_t k = 0; k < K; ++k) {
        __m512i m = _mm512_mask_mov_epi8(v255, static_cast<__mmask64>(unp[b + k]), acc[k]);
        vmin = _mm512_min_epu8(vmin, m);
      }
      __m256i m256 = _mm256_min_epu8(_mm512_castsi512_si256(vmin), _mm512_extracti64x4_epi64(vmin, 1));
      __m128i m128 = _mm_min_epu8(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 8));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 4));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 2));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 1));
      const unsigned int local_min = static_cast<unsigned int>(_mm_cvtsi128_si32(m128) & 0xFFu);
      if (local_min == 0) {
        min_metric = 0;
        return true;
      }
      if (local_min < min_metric) {
        const __m512i vtarget = _mm512_set1_epi8(static_cast<char>(local_min));
        for (size_t k = 0; k < K; ++k) {
          const uint64_t eq = static_cast<uint64_t>(
            _mm512_mask_cmpeq_epu8_mask(static_cast<__mmask64>(unp[b + k]), acc[k], vtarget));
          if (eq != 0) {
            min_metric = local_min;
            best_count = local_min;
            best_col = vbitToCol(wIdx[b + k] * 64 + static_cast<size_t>(std::countr_zero(eq)));
            break;
          }
        }
        if (min_metric <= 1)
          return true;
      }
    }
    return true;
  }

  // 255 < nAct <= 65535: accumulate 255-row blocks in uint8_t[64], widen into uint16_t[32] x 2
  const __m512i v65535 = _mm512_set1_epi16(static_cast<short>(0xFFFF));
  for (size_t b = 0; b < nW; b += 4) {
    const size_t K = std::min<size_t>(4, nW - b);
    __m512i totLo[4], totHi[4];
    for (size_t k = 0; k < K; ++k) {
      totLo[k] = _mm512_setzero_si512();
      totHi[k] = _mm512_setzero_si512();
    }
    for (size_t blk = 0; blk < nAct; blk += 255u) {
      const size_t blkEnd = std::min(blk + 255u, nAct);
      __m512i acc[4];
      for (size_t k = 0; k < K; ++k)
        acc[k] = _mm512_setzero_si512();
      for (size_t p = blk; p < blkEnd; ++p) {
        const uint64_t * rw = masks + static_cast<size_t>(actPtr[p]) * BitsetType::NUM_WORDS;
        for (size_t k = 0; k < K; ++k)
          acc[k] = _mm512_mask_sub_epi8(acc[k], static_cast<__mmask64>(rw[wIdx[b + k]]), acc[k], neg1);
      }
      for (size_t k = 0; k < K; ++k) {
        totLo[k] = _mm512_add_epi16(totLo[k], _mm512_cvtepu8_epi16(_mm512_castsi512_si256(acc[k])));
        totHi[k] = _mm512_add_epi16(totHi[k], _mm512_cvtepu8_epi16(_mm512_extracti64x4_epi64(acc[k], 1)));
      }
    }
    __m512i vmin = v65535;
    for (size_t k = 0; k < K; ++k) {
      const __mmask32 mLo = static_cast<__mmask32>(unp[b + k] & 0xFFFFFFFFu);
      const __mmask32 mHi = static_cast<__mmask32>(unp[b + k] >> 32);
      vmin = _mm512_min_epu16(vmin, _mm512_mask_mov_epi16(v65535, mLo, totLo[k]));
      vmin = _mm512_min_epu16(vmin, _mm512_mask_mov_epi16(v65535, mHi, totHi[k]));
    }
    __m256i m256 = _mm256_min_epu16(_mm512_castsi512_si256(vmin), _mm512_extracti64x4_epi64(vmin, 1));
    __m128i m128 = _mm_min_epu16(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
    m128 = _mm_min_epu16(m128, _mm_srli_si128(m128, 8));
    m128 = _mm_min_epu16(m128, _mm_srli_si128(m128, 4));
    m128 = _mm_min_epu16(m128, _mm_srli_si128(m128, 2));
    const unsigned int local_min = static_cast<unsigned int>(_mm_cvtsi128_si32(m128) & 0xFFFFu);
    if (local_min == 0) {
      min_metric = 0;
      return true;
    }
    if (local_min < min_metric) {
      const __m512i vtarget = _mm512_set1_epi16(static_cast<short>(local_min));
      for (size_t k = 0; k < K; ++k) {
        const __mmask32 mLo = static_cast<__mmask32>(unp[b + k] & 0xFFFFFFFFu);
        const __mmask32 mHi = static_cast<__mmask32>(unp[b + k] >> 32);
        const uint32_t eqLo = static_cast<uint32_t>(_mm512_mask_cmpeq_epu16_mask(mLo, totLo[k], vtarget));
        if (eqLo != 0) {
          min_metric = local_min;
          best_count = local_min;
          best_col = vbitToCol(wIdx[b + k] * 64 + static_cast<size_t>(std::countr_zero(eqLo)));
          break;
        }
        const uint32_t eqHi = static_cast<uint32_t>(_mm512_mask_cmpeq_epu16_mask(mHi, totHi[k], vtarget));
        if (eqHi != 0) {
          min_metric = local_min;
          best_count = local_min;
          best_col = vbitToCol(wIdx[b + k] * 64 + 32 + static_cast<size_t>(std::countr_zero(eqHi)));
          break;
        }
      }
      if (min_metric <= 1)
        return true;
    }
  }
  return true;
}

template <typename BitsetType>
__attribute__((target("avx2")))
bool SimdHuangCover<BitsetType>::countVoxelMrvAvx2(
  const FastU32Vec &act,
  const BitsetType &placed,
  unsigned int &min_metric,
  unsigned int &best_col,
  unsigned int &best_count
) const {
  const size_t nAct = act.size();
  if (nAct > 65535u)
    return false;

  uint32_t unp32[32];
  size_t hIdx[32];
  size_t nH = 0;
  for (size_t w = 0; w < BitsetType::NUM_WORDS; ++w) {
    const uint64_t u = required_voxels.words[w] & ~placed.words[w];
    if (u == 0)
      continue;
    const uint32_t lo = static_cast<uint32_t>(u);
    const uint32_t hi = static_cast<uint32_t>(u >> 32);
    if (lo != 0) {
      if (nH >= 32)
        return false;
      unp32[nH] = lo;
      hIdx[nH] = w * 2;
      nH++;
    }
    if (hi != 0) {
      if (nH >= 32)
        return false;
      unp32[nH] = hi;
      hIdx[nH] = w * 2 + 1;
      nH++;
    }
  }
  if (nH == 0)
    return true;

  const uint32_t * actPtr = act.data();
  const char * masksBytes = reinterpret_cast<const char *>(row_masks.data());
  constexpr size_t rowStrideBytes = BitsetType::NUM_WORDS * sizeof(uint64_t);

  // Shuffle-free bit expansion: vpbroadcastd puts [b0,b1,b2,b3] in every dword 0..7.
  // Dword d tests bit d of each of the 4 bytes -> lane l = (bit<<2) | byte,
  // orig_bit = ((l & 3) << 3) | (l >> 2). Zero vpshufb in the inner loop!
  const __m256i bitMask = _mm256_setr_epi32(
    0x01010101, 0x02020202, 0x04040404, 0x08080808,
    0x10101010, 0x20202020, 0x40404040, static_cast<int>(0x80808080u));

#define BT_AVX2_ACC_HALF(accVar, ptrExpr, byteOff) \
  do { \
    int w32_; \
    std::memcpy(&w32_, (ptrExpr) + (byteOff), 4); \
    __m256i v_ = _mm256_set1_epi32(w32_); \
    __m256i m_ = _mm256_cmpeq_epi8(_mm256_and_si256(v_, bitMask), bitMask); \
    (accVar) = _mm256_sub_epi8((accVar), m_); \
  } while (0)

  if (nAct <= 255u) {
    const __m256i v255 = _mm256_set1_epi8(static_cast<char>(255));
    for (size_t b = 0; b < nH; b += 8) {
      const size_t K = std::min<size_t>(8, nH - b);
      __m256i acc[8];

      if (K == 1) {
        const size_t o0 = hIdx[b] * 4;
        __m256i a0 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
        }
        acc[0] = a0;
      } else if (K == 2) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
        }
        acc[0] = a0; acc[1] = a1;
      } else if (K == 3) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(), a2 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2;
      } else if (K == 4) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4, o3 = hIdx[b + 3] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
                a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
          BT_AVX2_ACC_HALF(a3, rb, o3);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3;
      } else if (K == 5) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4,
                     o3 = hIdx[b + 3] * 4, o4 = hIdx[b + 4] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
                a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256(),
                a4 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
          BT_AVX2_ACC_HALF(a3, rb, o3);
          BT_AVX2_ACC_HALF(a4, rb, o4);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3; acc[4] = a4;
      } else if (K == 6) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4,
                     o3 = hIdx[b + 3] * 4, o4 = hIdx[b + 4] * 4, o5 = hIdx[b + 5] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
                a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256(),
                a4 = _mm256_setzero_si256(), a5 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
          BT_AVX2_ACC_HALF(a3, rb, o3);
          BT_AVX2_ACC_HALF(a4, rb, o4);
          BT_AVX2_ACC_HALF(a5, rb, o5);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3; acc[4] = a4; acc[5] = a5;
      } else if (K == 7) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4,
                     o3 = hIdx[b + 3] * 4, o4 = hIdx[b + 4] * 4, o5 = hIdx[b + 5] * 4,
                     o6 = hIdx[b + 6] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
                a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256(),
                a4 = _mm256_setzero_si256(), a5 = _mm256_setzero_si256(),
                a6 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
          BT_AVX2_ACC_HALF(a3, rb, o3);
          BT_AVX2_ACC_HALF(a4, rb, o4);
          BT_AVX2_ACC_HALF(a5, rb, o5);
          BT_AVX2_ACC_HALF(a6, rb, o6);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3; acc[4] = a4; acc[5] = a5; acc[6] = a6;
      } else {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4,
                     o3 = hIdx[b + 3] * 4, o4 = hIdx[b + 4] * 4, o5 = hIdx[b + 5] * 4,
                     o6 = hIdx[b + 6] * 4, o7 = hIdx[b + 7] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
                a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256(),
                a4 = _mm256_setzero_si256(), a5 = _mm256_setzero_si256(),
                a6 = _mm256_setzero_si256(), a7 = _mm256_setzero_si256();
        for (size_t p = 0; p < nAct; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
          BT_AVX2_ACC_HALF(a3, rb, o3);
          BT_AVX2_ACC_HALF(a4, rb, o4);
          BT_AVX2_ACC_HALF(a5, rb, o5);
          BT_AVX2_ACC_HALF(a6, rb, o6);
          BT_AVX2_ACC_HALF(a7, rb, o7);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3;
        acc[4] = a4; acc[5] = a5; acc[6] = a6; acc[7] = a7;
      }

      __m256i unpMask[8];
      __m256i vmin = v255;
      for (size_t k = 0; k < K; ++k) {
        __m256i u = _mm256_set1_epi32(static_cast<int>(unp32[b + k]));
        unpMask[k] = _mm256_cmpeq_epi8(_mm256_and_si256(u, bitMask), bitMask);
        __m256i m = _mm256_blendv_epi8(v255, acc[k], unpMask[k]);
        vmin = _mm256_min_epu8(vmin, m);
      }
      __m128i m128 = _mm_min_epu8(_mm256_castsi256_si128(vmin), _mm256_extracti128_si256(vmin, 1));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 8));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 4));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 2));
      m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 1));
      const unsigned int local_min = static_cast<unsigned int>(_mm_cvtsi128_si32(m128) & 0xFFu);
      if (local_min == 0) {
        min_metric = 0;
        return true;
      }
      if (local_min < min_metric) {
        const __m256i vtarget = _mm256_set1_epi8(static_cast<char>(local_min));
        for (size_t k = 0; k < K; ++k) {
          uint32_t eq = static_cast<uint32_t>(
            _mm256_movemask_epi8(_mm256_and_si256(unpMask[k], _mm256_cmpeq_epi8(acc[k], vtarget))));
          if (eq != 0) {
            unsigned int bestBit = 32;
            while (eq != 0) {
              const unsigned int l = static_cast<unsigned int>(std::countr_zero(eq));
              eq &= eq - 1;
              const unsigned int orig = ((l & 3u) << 3) | (l >> 2);
              if (orig < bestBit)
                bestBit = orig;
            }
            min_metric = local_min;
            best_count = local_min;
            best_col = vbitToCol(hIdx[b + k] * 32 + bestBit);
            break;
          }
        }
        if (min_metric <= 1)
          return true;
      }
    }
    return true;
  }

  // 255 < nAct <= 65535: accumulate 255-row blocks in uint8_t[32], widen into uint16_t[16] x 2
  const __m256i v65535 = _mm256_set1_epi16(static_cast<short>(0xFFFF));
  for (size_t b = 0; b < nH; b += 4) {
    const size_t K = std::min<size_t>(4, nH - b);
    __m256i totLo[4], totHi[4];
    for (size_t k = 0; k < K; ++k) {
      totLo[k] = _mm256_setzero_si256();
      totHi[k] = _mm256_setzero_si256();
    }
    for (size_t blk = 0; blk < nAct; blk += 255u) {
      const size_t blkEnd = std::min(blk + 255u, nAct);
      __m256i acc[4];
      if (K == 1) {
        const size_t o0 = hIdx[b] * 4;
        __m256i a0 = _mm256_setzero_si256();
        for (size_t p = blk; p < blkEnd; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
        }
        acc[0] = a0;
      } else if (K == 2) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256();
        for (size_t p = blk; p < blkEnd; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
        }
        acc[0] = a0; acc[1] = a1;
      } else if (K == 3) {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(), a2 = _mm256_setzero_si256();
        for (size_t p = blk; p < blkEnd; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2;
      } else {
        const size_t o0 = hIdx[b] * 4, o1 = hIdx[b + 1] * 4, o2 = hIdx[b + 2] * 4, o3 = hIdx[b + 3] * 4;
        __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
                a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256();
        for (size_t p = blk; p < blkEnd; ++p) {
          const char * rb = masksBytes + static_cast<size_t>(actPtr[p]) * rowStrideBytes;
          BT_AVX2_ACC_HALF(a0, rb, o0);
          BT_AVX2_ACC_HALF(a1, rb, o1);
          BT_AVX2_ACC_HALF(a2, rb, o2);
          BT_AVX2_ACC_HALF(a3, rb, o3);
        }
        acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3;
      }
      for (size_t k = 0; k < K; ++k) {
        totLo[k] = _mm256_add_epi16(totLo[k], _mm256_cvtepu8_epi16(_mm256_castsi256_si128(acc[k])));
        totHi[k] = _mm256_add_epi16(totHi[k], _mm256_cvtepu8_epi16(_mm256_extracti128_si256(acc[k], 1)));
      }
    }
    __m256i uLo[4], uHi[4];
    __m256i vmin = v65535;
    for (size_t k = 0; k < K; ++k) {
      __m256i u = _mm256_set1_epi32(static_cast<int>(unp32[b + k]));
      __m256i um = _mm256_cmpeq_epi8(_mm256_and_si256(u, bitMask), bitMask);
      uLo[k] = _mm256_cvtepi8_epi16(_mm256_castsi256_si128(um));
      uHi[k] = _mm256_cvtepi8_epi16(_mm256_extracti128_si256(um, 1));
      vmin = _mm256_min_epu16(vmin, _mm256_blendv_epi8(v65535, totLo[k], uLo[k]));
      vmin = _mm256_min_epu16(vmin, _mm256_blendv_epi8(v65535, totHi[k], uHi[k]));
    }
    __m128i m128 = _mm_min_epu16(_mm256_castsi256_si128(vmin), _mm256_extracti128_si256(vmin, 1));
    m128 = _mm_min_epu16(m128, _mm_srli_si128(m128, 8));
    m128 = _mm_min_epu16(m128, _mm_srli_si128(m128, 4));
    m128 = _mm_min_epu16(m128, _mm_srli_si128(m128, 2));
    const unsigned int local_min = static_cast<unsigned int>(_mm_cvtsi128_si32(m128) & 0xFFFFu);
    if (local_min == 0) {
      min_metric = 0;
      return true;
    }
    if (local_min < min_metric) {
      const __m256i vtarget = _mm256_set1_epi16(static_cast<short>(local_min));
      for (size_t k = 0; k < K; ++k) {
        uint32_t eqLo = static_cast<uint32_t>(
          _mm256_movemask_epi8(_mm256_and_si256(uLo[k], _mm256_cmpeq_epi16(totLo[k], vtarget))));
        uint32_t eqHi = static_cast<uint32_t>(
          _mm256_movemask_epi8(_mm256_and_si256(uHi[k], _mm256_cmpeq_epi16(totHi[k], vtarget))));
        if ((eqLo | eqHi) != 0) {
          unsigned int bestBit = 32;
          while (eqLo != 0) {
            const unsigned int l = static_cast<unsigned int>(std::countr_zero(eqLo)) >> 1;
            eqLo &= ~(3u << (l * 2));
            const unsigned int orig = ((l & 3u) << 3) | (l >> 2);
            if (orig < bestBit)
              bestBit = orig;
          }
          while (eqHi != 0) {
            const unsigned int l = 16u + (static_cast<unsigned int>(std::countr_zero(eqHi)) >> 1);
            eqHi &= ~(3u << ((l - 16u) * 2));
            const unsigned int orig = ((l & 3u) << 3) | (l >> 2);
            if (orig < bestBit)
              bestBit = orig;
          }
          min_metric = local_min;
          best_count = local_min;
          best_col = vbitToCol(hIdx[b + k] * 32 + bestBit);
          break;
        }
      }
      if (min_metric <= 1)
        return true;
    }
  }
  return true;
#undef BT_AVX2_ACC_HALF
}

template <typename BitsetType>
__attribute__((target("avx512f")))
void SimdHuangCover<BitsetType>::filterRowsAvx512(
  const FastU32Vec &src,
  uint32_t chosen_idx,
  const uint64_t *chosen_voxel_mask,
  unsigned int chosen_shape,
  bool shape_is_full,
  bool filter_monotonic,
  unsigned int chosen_shape_row_idx,
  bool check_range,
  unsigned int max_allowed_range_weight,
  FastU32Vec &dst,
  BitsetType *out_reach,
  uint32_t *out_shape_cnt,
  uint64_t *out_range_sum,
  const uint32_t *src_shape_off,
  uint32_t *dst_shape_off
) const {
  if constexpr (BitsetType::NUM_WORDS >= 8) {
    constexpr size_t N_VEC = BitsetType::NUM_WORDS / 8;
    const uint64_t * masks = row_masks.data();
    const uint16_t * sids = row_shape_id.data();
    const Row * rmeta = rows.data();
    const uint32_t * srcPtr = src.data();
    const size_t nSrc = src.size();
    uint32_t * const out_base = dst.data();
    uint32_t * out_p = out_base;
    const bool check_same_shape = shape_is_full || filter_monotonic;
    const uint16_t chosen_sid16 = chosen_shape < 65535u ? static_cast<uint16_t>(chosen_shape) : 65535u;
    uint64_t rsum = 0;

    auto shape_filtered = [&](uint32_t idx, uint16_t sid) -> bool {
      if (check_same_shape && sid == chosen_sid16) {
        if (sid < 65535u || rmeta[idx].shape_id == chosen_shape) {
          if (shape_is_full || rmeta[idx].shape_row_idx <= chosen_shape_row_idx)
            return true;
        }
      }
      if (check_range && rmeta[idx].range_weight > max_allowed_range_weight)
        return true;
      return false;
    };

    const bool sliced_fast = (src_shape_off != nullptr && dst_shape_off != nullptr &&
                              !check_range && out_range_sum == nullptr && out_shape_cnt != nullptr);

    if constexpr (N_VEC == 1) {
      __m512i va0 = _mm512_load_si512(reinterpret_cast<const void *>(chosen_voxel_mask));
      __m512i vr0 = out_reach != nullptr
                      ? _mm512_load_si512(reinterpret_cast<const void *>(out_reach->words))
                      : _mm512_setzero_si512();
      if (sliced_fast) {
        for (unsigned int s = 0; s < num_shapes; ++s) {
          const uint32_t out_start = static_cast<uint32_t>(out_p - out_base);
          dst_shape_off[s] = out_start;
          const uint32_t sBeg = src_shape_off[s];
          const uint32_t sEnd = src_shape_off[s + 1];
          uint32_t segBeg[2], segEnd[2];
          unsigned int nSeg = 1;
          if (s == chosen_shape) {
            if (shape_is_full) {
              out_shape_cnt[s] = 0;
              continue;
            }
            if (filter_monotonic) {
              const uint32_t * it = std::upper_bound(srcPtr + sBeg, srcPtr + sEnd, chosen_idx);
              segBeg[0] = static_cast<uint32_t>(it - srcPtr);
              segEnd[0] = sEnd;
            } else {
              const uint32_t * it = std::lower_bound(srcPtr + sBeg, srcPtr + sEnd, chosen_idx);
              const uint32_t mid = static_cast<uint32_t>(it - srcPtr);
              segBeg[0] = sBeg;
              segEnd[0] = mid;
              segBeg[1] = (mid < sEnd && srcPtr[mid] == chosen_idx) ? mid + 1 : mid;
              segEnd[1] = sEnd;
              nSeg = 2;
            }
          } else {
            segBeg[0] = sBeg;
            segEnd[0] = sEnd;
          }
          for (unsigned int sg = 0; sg < nSeg; ++sg) {
            for (uint32_t p = segBeg[sg]; p < segEnd[sg]; ++p) {
              const uint32_t idx = srcPtr[p];
              __m512i vb0 = _mm512_load_si512(reinterpret_cast<const void *>(masks + static_cast<size_t>(idx) * 8));
              const __mmask8 hit = _mm512_test_epi64_mask(va0, vb0);
              const bool keep = (hit == 0);
              *out_p = idx;
              out_p += keep;
              vr0 = _mm512_mask_or_epi64(vr0, keep ? __mmask8(0xFF) : __mmask8(0), vr0, vb0);
            }
          }
          out_shape_cnt[s] = static_cast<uint32_t>(out_p - out_base) - out_start;
        }
        dst_shape_off[num_shapes] = static_cast<uint32_t>(out_p - out_base);
      } else {
        for (size_t p = 0; p < nSrc; ++p) {
          const uint32_t idx = srcPtr[p];
          if (idx == chosen_idx)
            continue;
          const uint16_t sid = sids[idx];
          if (shape_filtered(idx, sid))
            continue;
          __m512i vb0 = _mm512_load_si512(reinterpret_cast<const void *>(masks + static_cast<size_t>(idx) * 8));
          if (_mm512_test_epi64_mask(va0, vb0) == 0) {
            *out_p++ = idx;
            vr0 = _mm512_or_si512(vr0, vb0);
            if (out_shape_cnt != nullptr)
              out_shape_cnt[sid]++;
            if (out_range_sum != nullptr)
              rsum += rmeta[idx].range_weight;
          }
        }
      }
      if (out_reach != nullptr)
        _mm512_store_si512(reinterpret_cast<void *>(out_reach->words), vr0);
    } else if constexpr (N_VEC == 2) {
      __m512i va0 = _mm512_load_si512(reinterpret_cast<const void *>(chosen_voxel_mask));
      __m512i va1 = _mm512_load_si512(reinterpret_cast<const void *>(chosen_voxel_mask + 8));
      __m512i vr0 = out_reach != nullptr
                      ? _mm512_load_si512(reinterpret_cast<const void *>(out_reach->words))
                      : _mm512_setzero_si512();
      __m512i vr1 = out_reach != nullptr
                      ? _mm512_load_si512(reinterpret_cast<const void *>(out_reach->words + 8))
                      : _mm512_setzero_si512();
      if (sliced_fast) {
        for (unsigned int s = 0; s < num_shapes; ++s) {
          const uint32_t out_start = static_cast<uint32_t>(out_p - out_base);
          dst_shape_off[s] = out_start;
          const uint32_t sBeg = src_shape_off[s];
          const uint32_t sEnd = src_shape_off[s + 1];
          uint32_t segBeg[2], segEnd[2];
          unsigned int nSeg = 1;
          if (s == chosen_shape) {
            if (shape_is_full) {
              out_shape_cnt[s] = 0;
              continue;
            }
            if (filter_monotonic) {
              const uint32_t * it = std::upper_bound(srcPtr + sBeg, srcPtr + sEnd, chosen_idx);
              segBeg[0] = static_cast<uint32_t>(it - srcPtr);
              segEnd[0] = sEnd;
            } else {
              const uint32_t * it = std::lower_bound(srcPtr + sBeg, srcPtr + sEnd, chosen_idx);
              const uint32_t mid = static_cast<uint32_t>(it - srcPtr);
              segBeg[0] = sBeg;
              segEnd[0] = mid;
              segBeg[1] = (mid < sEnd && srcPtr[mid] == chosen_idx) ? mid + 1 : mid;
              segEnd[1] = sEnd;
              nSeg = 2;
            }
          } else {
            segBeg[0] = sBeg;
            segEnd[0] = sEnd;
          }
          for (unsigned int sg = 0; sg < nSeg; ++sg) {
            for (uint32_t p = segBeg[sg]; p < segEnd[sg]; ++p) {
              const uint32_t idx = srcPtr[p];
              const uint64_t * rw = masks + static_cast<size_t>(idx) * 16;
              __m512i vb0 = _mm512_load_si512(reinterpret_cast<const void *>(rw));
              __m512i vb1 = _mm512_load_si512(reinterpret_cast<const void *>(rw + 8));
              const __mmask8 hit = _mm512_test_epi64_mask(va0, vb0) | _mm512_test_epi64_mask(va1, vb1);
              const bool keep = (hit == 0);
              const __mmask8 km = keep ? __mmask8(0xFF) : __mmask8(0);
              *out_p = idx;
              out_p += keep;
              vr0 = _mm512_mask_or_epi64(vr0, km, vr0, vb0);
              vr1 = _mm512_mask_or_epi64(vr1, km, vr1, vb1);
            }
          }
          out_shape_cnt[s] = static_cast<uint32_t>(out_p - out_base) - out_start;
        }
        dst_shape_off[num_shapes] = static_cast<uint32_t>(out_p - out_base);
      } else {
        for (size_t p = 0; p < nSrc; ++p) {
          const uint32_t idx = srcPtr[p];
          if (idx == chosen_idx)
            continue;
          const uint16_t sid = sids[idx];
          if (shape_filtered(idx, sid))
            continue;
          const uint64_t * rw = masks + static_cast<size_t>(idx) * 16;
          __m512i vb0 = _mm512_load_si512(reinterpret_cast<const void *>(rw));
          if (_mm512_test_epi64_mask(va0, vb0) != 0)
            continue;
          __m512i vb1 = _mm512_load_si512(reinterpret_cast<const void *>(rw + 8));
          if (_mm512_test_epi64_mask(va1, vb1) != 0)
            continue;
          *out_p++ = idx;
          vr0 = _mm512_or_si512(vr0, vb0);
          vr1 = _mm512_or_si512(vr1, vb1);
          if (out_shape_cnt != nullptr)
            out_shape_cnt[sid]++;
          if (out_range_sum != nullptr)
            rsum += rmeta[idx].range_weight;
        }
      }
      if (out_reach != nullptr) {
        _mm512_store_si512(reinterpret_cast<void *>(out_reach->words), vr0);
        _mm512_store_si512(reinterpret_cast<void *>(out_reach->words + 8), vr1);
      }
    } else if constexpr (N_VEC <= 8) {
      __m512i va[N_VEC];
      __m512i vr[N_VEC];
      for (size_t i = 0; i < N_VEC; ++i) {
        va[i] = _mm512_load_si512(reinterpret_cast<const void *>(chosen_voxel_mask + i * 8));
        vr[i] = out_reach != nullptr
                  ? _mm512_load_si512(reinterpret_cast<const void *>(out_reach->words + i * 8))
                  : _mm512_setzero_si512();
      }
      for (size_t p = 0; p < nSrc; ++p) {
        const uint32_t idx = srcPtr[p];
        if (idx == chosen_idx)
          continue;
        const uint16_t sid = sids[idx];
        if (shape_filtered(idx, sid))
          continue;
        const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
        __m512i vb[N_VEC];
        bool disjoint = true;
        for (size_t i = 0; i < N_VEC; ++i) {
          vb[i] = _mm512_load_si512(reinterpret_cast<const void *>(rw + i * 8));
          if (_mm512_test_epi64_mask(va[i], vb[i]) != 0) {
            disjoint = false;
            break;
          }
        }
        if (disjoint) {
          *out_p++ = idx;
          for (size_t i = 0; i < N_VEC; ++i)
            vr[i] = _mm512_or_si512(vr[i], vb[i]);
          if (out_shape_cnt != nullptr)
            out_shape_cnt[sid]++;
          if (out_range_sum != nullptr)
            rsum += rmeta[idx].range_weight;
        }
      }
      if (out_reach != nullptr) {
        for (size_t i = 0; i < N_VEC; ++i)
          _mm512_store_si512(reinterpret_cast<void *>(out_reach->words + i * 8), vr[i]);
      }
    } else {
      for (size_t p = 0; p < nSrc; ++p) {
        const uint32_t idx = srcPtr[p];
        if (idx == chosen_idx)
          continue;
        const uint16_t sid = sids[idx];
        if (shape_filtered(idx, sid))
          continue;
        const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
        bool disjoint = true;
        for (size_t i = 0; i < N_VEC; ++i) {
          __m512i va = _mm512_load_si512(reinterpret_cast<const void *>(chosen_voxel_mask + i * 8));
          __m512i vb = _mm512_load_si512(reinterpret_cast<const void *>(rw + i * 8));
          if (_mm512_test_epi64_mask(va, vb) != 0) {
            disjoint = false;
            break;
          }
        }
        if (disjoint) {
          *out_p++ = idx;
          if (out_reach != nullptr) {
            for (size_t i = 0; i < N_VEC; ++i) {
              __m512i vr = _mm512_load_si512(reinterpret_cast<const void *>(out_reach->words + i * 8));
              __m512i vb = _mm512_load_si512(reinterpret_cast<const void *>(rw + i * 8));
              _mm512_store_si512(reinterpret_cast<void *>(out_reach->words + i * 8), _mm512_or_si512(vr, vb));
            }
          }
          if (out_shape_cnt != nullptr)
            out_shape_cnt[sid]++;
          if (out_range_sum != nullptr)
            rsum += rmeta[idx].range_weight;
        }
      }
    }
    dst.setSize(static_cast<size_t>(out_p - out_base));
    if (out_range_sum != nullptr)
      *out_range_sum = rsum;
  } else {
    filterRowsAvx2(src, chosen_idx, chosen_voxel_mask, chosen_shape, shape_is_full,
                   filter_monotonic, chosen_shape_row_idx, check_range, max_allowed_range_weight,
                   dst, out_reach, out_shape_cnt, out_range_sum, src_shape_off, dst_shape_off);
  }
}

template <typename BitsetType>
__attribute__((target("avx2")))
void SimdHuangCover<BitsetType>::filterRowsAvx2(
  const FastU32Vec &src,
  uint32_t chosen_idx,
  const uint64_t *chosen_voxel_mask,
  unsigned int chosen_shape,
  bool shape_is_full,
  bool filter_monotonic,
  unsigned int chosen_shape_row_idx,
  bool check_range,
  unsigned int max_allowed_range_weight,
  FastU32Vec &dst,
  BitsetType *out_reach,
  uint32_t *out_shape_cnt,
  uint64_t *out_range_sum,
  const uint32_t *src_shape_off,
  uint32_t *dst_shape_off
) const {
  constexpr size_t N_VEC = BitsetType::NUM_WORDS / 4;
  const uint64_t * masks = row_masks.data();
  const uint16_t * sids = row_shape_id.data();
  const Row * rmeta = rows.data();
  const uint32_t * srcPtr = src.data();
  const size_t nSrc = src.size();
  uint32_t * const out_base = dst.data();
  uint32_t * out_p = out_base;
  const bool check_same_shape = shape_is_full || filter_monotonic;
  const uint16_t chosen_sid16 = chosen_shape < 65535u ? static_cast<uint16_t>(chosen_shape) : 65535u;
  uint64_t rsum = 0;

  auto shape_filtered = [&](uint32_t idx, uint16_t sid) -> bool {
    if (check_same_shape && sid == chosen_sid16) {
      if (sid < 65535u || rmeta[idx].shape_id == chosen_shape) {
        if (shape_is_full || rmeta[idx].shape_row_idx <= chosen_shape_row_idx)
          return true;
      }
    }
    if (check_range && rmeta[idx].range_weight > max_allowed_range_weight)
      return true;
    return false;
  };

  const bool sliced_fast = (src_shape_off != nullptr && dst_shape_off != nullptr &&
                            !check_range && out_range_sum == nullptr && out_shape_cnt != nullptr);

  if constexpr (N_VEC <= 4) {
    __m256i va[N_VEC];
    __m256i vr[N_VEC];
    for (size_t i = 0; i < N_VEC; ++i) {
      va[i] = _mm256_load_si256(reinterpret_cast<const __m256i *>(chosen_voxel_mask + i * 4));
      vr[i] = out_reach != nullptr
                ? _mm256_load_si256(reinterpret_cast<const __m256i *>(out_reach->words + i * 4))
                : _mm256_setzero_si256();
    }
    if (sliced_fast) {
      for (unsigned int s = 0; s < num_shapes; ++s) {
        const uint32_t out_start = static_cast<uint32_t>(out_p - out_base);
        dst_shape_off[s] = out_start;
        const uint32_t sBeg = src_shape_off[s];
        const uint32_t sEnd = src_shape_off[s + 1];
        uint32_t segBeg[2], segEnd[2];
        unsigned int nSeg = 1;
        if (s == chosen_shape) {
          if (shape_is_full) {
            out_shape_cnt[s] = 0;
            continue;
          }
          if (filter_monotonic) {
            const uint32_t * it = std::upper_bound(srcPtr + sBeg, srcPtr + sEnd, chosen_idx);
            segBeg[0] = static_cast<uint32_t>(it - srcPtr);
            segEnd[0] = sEnd;
          } else {
            const uint32_t * it = std::lower_bound(srcPtr + sBeg, srcPtr + sEnd, chosen_idx);
            const uint32_t mid = static_cast<uint32_t>(it - srcPtr);
            segBeg[0] = sBeg;
            segEnd[0] = mid;
            segBeg[1] = (mid < sEnd && srcPtr[mid] == chosen_idx) ? mid + 1 : mid;
            segEnd[1] = sEnd;
            nSeg = 2;
          }
        } else {
          segBeg[0] = sBeg;
          segEnd[0] = sEnd;
        }
        alignas(64) static constexpr uint64_t kKeepMask256[2][4] = {
          {0ull, 0ull, 0ull, 0ull},
          {~0ull, ~0ull, ~0ull, ~0ull}
        };
        if constexpr (N_VEC == 1) {
          const __m256i va0 = va[0];
          __m256i vr0 = vr[0];
          for (unsigned int sg = 0; sg < nSeg; ++sg) {
            for (uint32_t p = segBeg[sg]; p < segEnd[sg]; ++p) {
              const uint32_t idx = srcPtr[p];
              const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
              const __m256i b0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw));
              const int keep = _mm256_testz_si256(va0, b0);
              *out_p = idx;
              out_p += keep;
              const __m256i km = _mm256_load_si256(reinterpret_cast<const __m256i *>(kKeepMask256[keep]));
              vr0 = _mm256_or_si256(vr0, _mm256_and_si256(b0, km));
            }
          }
          vr[0] = vr0;
        } else if constexpr (N_VEC == 2) {
          const __m256i va0 = va[0], va1 = va[1];
          __m256i vr0 = vr[0], vr1 = vr[1];
          for (unsigned int sg = 0; sg < nSeg; ++sg) {
            for (uint32_t p = segBeg[sg]; p < segEnd[sg]; ++p) {
              const uint32_t idx = srcPtr[p];
              const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
              const __m256i b0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw));
              const __m256i b1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 4));
              const __m256i ov = _mm256_or_si256(_mm256_and_si256(va0, b0),
                                                 _mm256_and_si256(va1, b1));
              const int keep = _mm256_testz_si256(ov, ov);
              *out_p = idx;
              out_p += keep;
              const __m256i km = _mm256_load_si256(reinterpret_cast<const __m256i *>(kKeepMask256[keep]));
              vr0 = _mm256_or_si256(vr0, _mm256_and_si256(b0, km));
              vr1 = _mm256_or_si256(vr1, _mm256_and_si256(b1, km));
            }
          }
          vr[0] = vr0; vr[1] = vr1;
        } else if constexpr (N_VEC == 4) {
          const __m256i va0 = va[0], va1 = va[1], va2 = va[2], va3 = va[3];
          __m256i vr0 = vr[0], vr1 = vr[1], vr2 = vr[2], vr3 = vr[3];
          for (unsigned int sg = 0; sg < nSeg; ++sg) {
            for (uint32_t p = segBeg[sg]; p < segEnd[sg]; ++p) {
              const uint32_t idx = srcPtr[p];
              const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
              const __m256i b0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw));
              const __m256i b1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 4));
              const __m256i b2 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 8));
              const __m256i b3 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 12));
              const __m256i ov = _mm256_or_si256(
                _mm256_or_si256(_mm256_and_si256(va0, b0), _mm256_and_si256(va1, b1)),
                _mm256_or_si256(_mm256_and_si256(va2, b2), _mm256_and_si256(va3, b3)));
              const int keep = _mm256_testz_si256(ov, ov);
              *out_p = idx;
              out_p += keep;
              const __m256i km = _mm256_load_si256(reinterpret_cast<const __m256i *>(kKeepMask256[keep]));
              vr0 = _mm256_or_si256(vr0, _mm256_and_si256(b0, km));
              vr1 = _mm256_or_si256(vr1, _mm256_and_si256(b1, km));
              vr2 = _mm256_or_si256(vr2, _mm256_and_si256(b2, km));
              vr3 = _mm256_or_si256(vr3, _mm256_and_si256(b3, km));
            }
          }
          vr[0] = vr0; vr[1] = vr1; vr[2] = vr2; vr[3] = vr3;
        } else {
          for (unsigned int sg = 0; sg < nSeg; ++sg) {
            for (uint32_t p = segBeg[sg]; p < segEnd[sg]; ++p) {
              const uint32_t idx = srcPtr[p];
              const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
              __m256i vb[N_VEC];
              bool disjoint = true;
              for (size_t i = 0; i < N_VEC; ++i) {
                vb[i] = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + i * 4));
                if (!_mm256_testz_si256(va[i], vb[i])) {
                  disjoint = false;
                  break;
                }
              }
              if (disjoint) {
                *out_p++ = idx;
                for (size_t i = 0; i < N_VEC; ++i)
                  vr[i] = _mm256_or_si256(vr[i], vb[i]);
              }
            }
          }
        }
        out_shape_cnt[s] = static_cast<uint32_t>(out_p - out_base) - out_start;
      }
      dst_shape_off[num_shapes] = static_cast<uint32_t>(out_p - out_base);
    } else {
      for (size_t p = 0; p < nSrc; ++p) {
        const uint32_t idx = srcPtr[p];
        if (idx == chosen_idx)
          continue;
        const uint16_t sid = sids[idx];
        if (shape_filtered(idx, sid))
          continue;
        const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
        __m256i vb[N_VEC];
        bool disjoint = true;
        for (size_t i = 0; i < N_VEC; ++i) {
          vb[i] = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + i * 4));
          if (!_mm256_testz_si256(va[i], vb[i])) {
            disjoint = false;
            break;
          }
        }
        if (disjoint) {
          *out_p++ = idx;
          for (size_t i = 0; i < N_VEC; ++i)
            vr[i] = _mm256_or_si256(vr[i], vb[i]);
          if (out_shape_cnt != nullptr)
            out_shape_cnt[sid]++;
          if (out_range_sum != nullptr)
            rsum += rmeta[idx].range_weight;
        }
      }
    }
    if (out_reach != nullptr) {
      for (size_t i = 0; i < N_VEC; ++i)
        _mm256_store_si256(reinterpret_cast<__m256i *>(out_reach->words + i * 4), vr[i]);
    }
  } else {
    for (size_t p = 0; p < nSrc; ++p) {
      const uint32_t idx = srcPtr[p];
      if (idx == chosen_idx)
        continue;
      const uint16_t sid = sids[idx];
      if (shape_filtered(idx, sid))
        continue;
      const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
      bool disjoint = true;
      for (size_t i = 0; i < N_VEC; ++i) {
        __m256i va = _mm256_load_si256(reinterpret_cast<const __m256i *>(chosen_voxel_mask + i * 4));
        __m256i vb = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + i * 4));
        if (!_mm256_testz_si256(va, vb)) {
          disjoint = false;
          break;
        }
      }
      if (disjoint) {
        *out_p++ = idx;
        if (out_reach != nullptr) {
          for (size_t i = 0; i < N_VEC; ++i) {
            __m256i vr = _mm256_load_si256(reinterpret_cast<const __m256i *>(out_reach->words + i * 4));
            __m256i vb = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + i * 4));
            _mm256_store_si256(reinterpret_cast<__m256i *>(out_reach->words + i * 4), _mm256_or_si256(vr, vb));
          }
        }
        if (out_shape_cnt != nullptr)
          out_shape_cnt[sid]++;
        if (out_range_sum != nullptr)
          rsum += rmeta[idx].range_weight;
      }
    }
  }
  dst.setSize(static_cast<size_t>(out_p - out_base));
  if (out_range_sum != nullptr)
    *out_range_sum = rsum;
}
#elif defined(__aarch64__) || defined(__ARM_NEON)
template <typename BitsetType>
void SimdHuangCover<BitsetType>::filterRowsNeon(
  const FastU32Vec &src,
  uint32_t chosen_idx,
  const uint64_t *chosen_voxel_mask,
  unsigned int chosen_shape,
  bool shape_is_full,
  bool filter_monotonic,
  unsigned int chosen_shape_row_idx,
  bool check_range,
  unsigned int max_allowed_range_weight,
  FastU32Vec &dst,
  BitsetType *out_reach,
  uint32_t *out_shape_cnt,
  uint64_t *out_range_sum
) const {
  constexpr size_t N_VEC = BitsetType::NUM_WORDS / 2;
  const uint64_t * masks = row_masks.data();
  const uint16_t * sids = row_shape_id.data();
  const Row * rmeta = rows.data();
  uint32_t * const out_base = dst.data();
  uint32_t * out_p = out_base;
  uint64_t rsum = 0;

  for (uint32_t idx : src) {
    if (idx == chosen_idx)
      continue;
    const uint16_t sid = sids[idx];
    if ((shape_is_full || filter_monotonic) && sid == chosen_shape &&
        (sid < 65535u || rmeta[idx].shape_id == chosen_shape)) {
      if (shape_is_full || rmeta[idx].shape_row_idx <= chosen_shape_row_idx)
        continue;
    }
    if (check_range && rmeta[idx].range_weight > max_allowed_range_weight)
      continue;

    const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
    bool disjoint = true;
    for (size_t i = 0; i < N_VEC; ++i) {
      uint64x2_t va = vld1q_u64(chosen_voxel_mask + i * 2);
      uint64x2_t vb = vld1q_u64(rw + i * 2);
      uint64x2_t c = vandq_u64(va, vb);
      if ((vgetq_lane_u64(c, 0) | vgetq_lane_u64(c, 1)) != 0) {
        disjoint = false;
        break;
      }
    }
    if (disjoint) {
      *out_p++ = idx;
      if (out_reach != nullptr) {
        for (size_t i = 0; i < N_VEC; ++i) {
          uint64x2_t vr = vld1q_u64(out_reach->words + i * 2);
          uint64x2_t vb = vld1q_u64(rw + i * 2);
          vst1q_u64(out_reach->words + i * 2, vorrq_u64(vr, vb));
        }
      }
      if (out_shape_cnt != nullptr)
        out_shape_cnt[sid]++;
      if (out_range_sum != nullptr)
        rsum += rmeta[idx].range_weight;
    }
  }
  dst.setSize(static_cast<size_t>(out_p - out_base));
  if (out_range_sum != nullptr)
    *out_range_sum = rsum;
}
#endif

template <typename BitsetType>
void SimdHuangCover<BitsetType>::filterRows(
  const FastU32Vec &src,
  uint32_t chosen_idx,
  const uint64_t *chosen_voxel_mask,
  unsigned int chosen_shape,
  bool shape_is_full,
  bool filter_monotonic,
  unsigned int chosen_shape_row_idx,
  bool check_range,
  unsigned int max_allowed_range_weight,
  FastU32Vec &dst,
  BitsetType *out_reach,
  uint32_t *out_shape_cnt,
  uint64_t *out_range_sum,
  const uint32_t *src_shape_off,
  uint32_t *dst_shape_off
) const {
  dst.reserve(src.size());

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  if (use_avx512 && BitsetType::NUM_WORDS >= 8) {
    filterRowsAvx512(src, chosen_idx, chosen_voxel_mask, chosen_shape, shape_is_full,
                     filter_monotonic, chosen_shape_row_idx, check_range, max_allowed_range_weight,
                     dst, out_reach, out_shape_cnt, out_range_sum, src_shape_off, dst_shape_off);
    return;
  }
  if (use_avx2) {
    filterRowsAvx2(src, chosen_idx, chosen_voxel_mask, chosen_shape, shape_is_full,
                   filter_monotonic, chosen_shape_row_idx, check_range, max_allowed_range_weight,
                   dst, out_reach, out_shape_cnt, out_range_sum, src_shape_off, dst_shape_off);
    return;
  }
#elif defined(__aarch64__) || defined(__ARM_NEON)
  if (use_neon) {
    filterRowsNeon(src, chosen_idx, chosen_voxel_mask, chosen_shape, shape_is_full,
                   filter_monotonic, chosen_shape_row_idx, check_range, max_allowed_range_weight,
                   dst, out_reach, out_shape_cnt, out_range_sum);
    return;
  }
#endif

  const uint64_t * masks = row_masks.data();
  const uint16_t * sids = row_shape_id.data();
  const Row * rmeta = rows.data();
  uint32_t * const out_base = dst.data();
  uint32_t * out_p = out_base;
  uint64_t rsum = 0;

  for (uint32_t idx : src) {
    if (idx == chosen_idx)
      continue;
    const uint16_t sid = sids[idx];
    if ((shape_is_full || filter_monotonic) && sid == chosen_shape &&
        (sid < 65535u || rmeta[idx].shape_id == chosen_shape)) {
      if (shape_is_full || rmeta[idx].shape_row_idx <= chosen_shape_row_idx)
        continue;
    }
    if (check_range && rmeta[idx].range_weight > max_allowed_range_weight)
      continue;

    const uint64_t * rw = masks + static_cast<size_t>(idx) * BitsetType::NUM_WORDS;
    bool disjoint = true;
    for (size_t i = 0; i < BitsetType::NUM_WORDS; ++i) {
      if ((chosen_voxel_mask[i] & rw[i]) != 0) {
        disjoint = false;
        break;
      }
    }
    if (disjoint) {
      *out_p++ = idx;
      if (out_reach != nullptr)
        out_reach->orAssignPtr(rw);
      if (out_shape_cnt != nullptr)
        out_shape_cnt[sid]++;
      if (out_range_sum != nullptr)
        rsum += rmeta[idx].range_weight;
    }
  }
  dst.setSize(static_cast<size_t>(out_p - out_base));
  if (out_range_sum != nullptr)
    *out_range_sum = rsum;
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::solve(
  SolutionCallback callback,
  std::stop_token stop,
  std::atomic<uint64_t> &iterations
) const {
  if (rows.empty() || active_column_list.empty())
    return;

  SearchContext ctx;
  initContext(ctx);

  ctx.scratch_active_rows[0].resize(rows.size());
  for (size_t i = 0; i < rows.size(); i++) {
    ctx.scratch_active_rows[0][i] = static_cast<uint32_t>(i);
  }
  computeShapeOffsets(ctx.scratch_active_rows[0], ctx.scratch_shape_off[0]);

  search(0, ctx, callback, stop, iterations);

  flushIterations(ctx, iterations);
}

template <typename BitsetType>
bool SimdHuangCover<BitsetType>::seedReplays(const HuangSeed &seed) const {
  SubtreeTask task;
  return taskFromSeed(seed, task);
}

template <typename BitsetType>
bool SimdHuangCover<BitsetType>::taskFromSeed(
  const HuangSeed &seed,
  SubtreeTask &task
) const {
  if (rows.empty() || active_column_list.empty())
    return false;

  SearchContext ctx;
  initContext(ctx);

  ctx.scratch_active_rows[0].reserve(rows.size());
  for (size_t i = 0; i < rows.size(); i++) {
    ctx.scratch_active_rows[0].push_back(static_cast<uint32_t>(i));
  }

  if (!replayPrefix(seed.prefix, seed.pivotShape, ctx))
    return false;

  task.depth = static_cast<unsigned int>(seed.prefix.size());
  computeShapeOffsets(ctx.scratch_active_rows[task.depth], ctx.scratch_shape_off[task.depth]);
  task.ctx = std::move(ctx);
  task.pivot_shape = seed.pivotShape;
  task.pivot_shape.resize(seed.prefix.size(), 0);
  task.rest_skip = seed.restSkip;
  task.units = seed.units;
  return true;
}

/**
 * Shared prefix-application used by solveSubtree() (with caller-provided
 * hidden filtering already applied to scratch_active_rows[0]) and by
 * resume-seed construction (full initial set): maps each placed node id to
 * its row, checks voxel/shape/range conflicts, places it and filters the
 * next level. Returns false when the prefix no longer resolves.
 */
template <typename BitsetType>
bool SimdHuangCover<BitsetType>::replayPrefix(
  const std::vector<unsigned int> &prefix_node_ids,
  const std::vector<uint8_t> &pivot_shape,
  SearchContext &ctx
) const {
  for (unsigned int d = 0; d < prefix_node_ids.size(); d++) {
    const uint32_t r_idx = nodeRow(prefix_node_ids[d]);
    if (r_idx == kNoRow) {
      return false;
    }
    const auto &cand = rows[r_idx];

    const uint64_t * cand_mask = rowMaskPtr(r_idx);

    // Check voxel conflict
    if (!is_disjoint_ptr_scalar(ctx.placed_voxels, cand_mask)) {
      return false;
    }
    // Check shape bound
    if (ctx.col_weights[cand.shape_col] + 1 > columns[cand.shape_col].max_weight) {
      return false;
    }
    // Check range bound
    if (has_range && ctx.col_weights[range_column] + cand.range_weight > columns[range_column].max_weight) {
      return false;
    }

    // Place candidate
    ctx.placed_voxels.orAssignPtr(cand_mask);
    for (const Cell & cell : cellsOf(cand)) {
      ctx.col_weights[cell.col] += cell.weight;
    }
    ctx.current_solution.push_back(cand.node_id);

    bool shape_full = (ctx.col_weights[cand.shape_col] >= columns[cand.shape_col].max_weight);
    // Same rule as search(): the monotonic filter applies below a step
    // chosen on a shape pivot while the shape still needs copies.
    bool pivot_was_shape = d < pivot_shape.size() && pivot_shape[d] != 0;
    bool filter_monotonic = (!shape_full && pivot_was_shape);
    unsigned int max_allowed_range = has_range ? (columns[range_column].max_weight - ctx.col_weights[range_column]) : 0;

    auto &next_active = ctx.scratch_active_rows[d + 1];
    next_active.clear();
    filterRows(ctx.scratch_active_rows[d], r_idx, cand_mask, cand.shape_id, shape_full,
               filter_monotonic, cand.shape_row_idx, has_range, max_allowed_range, next_active);
  }
  return true;
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::solveSubtree(
  const std::vector<unsigned int> &prefix_node_ids,
  const std::vector<unsigned int> &hidden_node_ids,
  SolutionCallback callback,
  std::stop_token stop,
  std::atomic<uint64_t> &iterations
) const {
  if (rows.empty() || active_column_list.empty())
    return;

  SearchContext ctx;
  initContext(ctx);

  std::vector<bool> is_hidden(rows.size(), false);
  for (unsigned int h : hidden_node_ids) {
    if (h == 0) continue;
    const uint32_t r = nodeRow(h);
    if (r != kNoRow) {
      is_hidden[r] = true;
    }
  }

  ctx.scratch_active_rows[0].reserve(rows.size());
  for (size_t i = 0; i < rows.size(); i++) {
    if (!is_hidden[i]) {
      ctx.scratch_active_rows[0].push_back(static_cast<uint32_t>(i));
    }
  }

  bool conflict = !replayPrefix(prefix_node_ids, {}, ctx);

  if (!conflict) {
    computeShapeOffsets(ctx.scratch_active_rows[prefix_node_ids.size()],
                        ctx.scratch_shape_off[prefix_node_ids.size()]);
    search(prefix_node_ids.size(), ctx, callback, stop, iterations);
  }

  flushIterations(ctx, iterations);
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::generateTasks(
  unsigned int target_tasks,
  std::vector<SubtreeTask> &tasks
) const {
  tasks.clear();
  if (rows.empty() || active_column_list.empty())
    return;

  SearchContext root_ctx;
  initContext(root_ctx);

  root_ctx.scratch_active_rows[0].resize(rows.size());
  for (size_t i = 0; i < rows.size(); i++) {
    root_ctx.scratch_active_rows[0][i] = static_cast<uint32_t>(i);
  }

  /* A node that expand() cannot refine any further still has to be handed to a
   * worker: it may itself be a complete cover. Dropping it here loses that
   * solution, because in this round the node is replaced by its set of
   * children rather than being a task in its own right.
   */
  // Pivot kind per placed step along the current expansion path; tasks
  // carry it so their seeds replay the same monotonic filtering.
  std::vector<uint8_t> pivot_path;
  auto emitAsTask = [&](unsigned int depth, SearchContext &ctx) {
    SubtreeTask t;
    t.depth = depth;
    t.ctx = ctx;
    computeShapeOffsets(t.ctx.scratch_active_rows[depth], t.ctx.scratch_shape_off[depth]);
    t.pivot_shape = pivot_path;
    tasks.push_back(std::move(t));
  };

  std::function<void(unsigned int, SearchContext&, unsigned int)> expand;
  expand = [&](unsigned int depth, SearchContext &ctx, unsigned int max_depth) {
    if (depth == max_depth) {
      emitAsTask(depth, ctx);
      return;
    }

    const auto &curr_active = ctx.scratch_active_rows[depth];
    if (curr_active.empty()) {
      emitAsTask(depth, ctx);
      return;
    }

    std::fill(ctx.col_counts.begin(), ctx.col_counts.end(), 0);
    for (uint32_t r_idx : curr_active) {
      const auto &r = rows[r_idx];
      for (const Cell & cell : cellsOf(r)) {
        ctx.col_counts[cell.col] += cell.weight;
      }
    }

    for (unsigned int c : active_column_list) {
      if (columns[c].min_weight > ctx.col_weights[c]) {
        if (ctx.col_weights[c] + ctx.col_counts[c] < columns[c].min_weight)
          return;
      }
      if (columns[c].is_voxel && columns[c].min_weight > 0 && !ctx.placed_voxels.test(col_to_vbit[c])) {
        if (ctx.col_counts[c] == 0)
          return;
      }
    }

    unsigned int min_metric = UINT32_MAX;
    unsigned int best_col = UINT32_MAX;

    for (unsigned int c : active_column_list) {
      if (columns[c].is_hole)
        continue;
      if (ctx.col_weights[c] >= columns[c].min_weight)
        continue;
      if (columns[c].is_voxel && ctx.placed_voxels.test(col_to_vbit[c]))
        continue;
      // Never pivot on the range column without variable voxels (same
      // argument as in search(): exact voxel cover forces its weight, so it
      // only validates; pivoting would emit duplicate task partitions).
      // Its dead-end contribution above is unaffected.
      if (columns[c].is_range && hole_columns.empty())
        continue;

      unsigned int remaining_need = columns[c].min_weight - ctx.col_weights[c];
      unsigned int count = ctx.col_counts[c];

      if (count == 0)
        return;

      unsigned int metric = count * remaining_need;
      if (metric < min_metric) {
        min_metric = metric;
        best_col = c;
        if (metric <= 1)
          break;
      }
    }

    if (best_col == UINT32_MAX) {
      /* no pivot left to branch on: this node is already as deep as it goes,
       * and may be a complete cover
       */
      emitAsTask(depth, ctx);
      return;
    }

    /* DELIBERATELY no resize of ctx.scratch_active_rows here.
     *
     * curr_active is a reference into that vector, and a resize would
     * reallocate the outer buffer and leave it dangling before the loop below
     * walks it. Depth stays in bounds regardless: every placed row consumes
     * at least one shape-column unit, so depth never exceeds searchDepthBound
     * (sum of shape max_weights), and every placed row also sets a unique
     * voxel bit, so depth never exceeds num_columns either; the vector is
     * created with min(bound, num_columns) + 16 entries (see initContext).
     */
    bt_assert(depth + 1 < ctx.scratch_active_rows.size());

    for (uint32_t r_idx : curr_active) {
      const auto &cand = rows[r_idx];

      bool covers_best = coversPivot(r_idx, cand, best_col);
      if (!covers_best)
        continue;

      if (ctx.col_weights[cand.shape_col] + 1 > columns[cand.shape_col].max_weight)
        continue;
      if (has_range && ctx.col_weights[range_column] + cand.range_weight > columns[range_column].max_weight)
        continue;

      const uint64_t * cand_mask = rowMaskPtr(r_idx);
      ctx.placed_voxels.orAssignPtr(cand_mask);
      for (const Cell & cell : cellsOf(cand)) {
        ctx.col_weights[cell.col] += cell.weight;
      }
      ctx.current_solution.push_back(cand.node_id);

      bool shape_full = (ctx.col_weights[cand.shape_col] >= columns[cand.shape_col].max_weight);
      bool filter_monotonic = (!shape_full && columns[best_col].is_shape);
      unsigned int max_allowed_range = has_range ? (columns[range_column].max_weight - ctx.col_weights[range_column]) : 0;

      auto &next_active = ctx.scratch_active_rows[depth + 1];
      next_active.clear();

      filterRows(curr_active, r_idx, cand_mask, cand.shape_id, shape_full,
                 filter_monotonic, cand.shape_row_idx, has_range, max_allowed_range, next_active);

      pivot_path.push_back(columns[best_col].is_shape ? 1 : 0);
      expand(depth + 1, ctx, max_depth);
      pivot_path.pop_back();

      ctx.current_solution.pop_back();
      for (const Cell & cell : cellsOf(cand)) {
        ctx.col_weights[cell.col] -= cell.weight;
      }
      ctx.placed_voxels.xorAssignPtr(cand_mask);
    }
  };

  expand(0, root_ctx, 1);
  if (tasks.size() < target_tasks && !tasks.empty()) {
    std::vector<SubtreeTask> d1_tasks = std::move(tasks);
    tasks.clear();
    for (auto &t : d1_tasks) {
      pivot_path = t.pivot_shape;
      expand(t.depth, t.ctx, 2);
    }
  }
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::parallelSolve(
  unsigned int num_workers,
  ConsumeCallback callback,
  std::stop_source &runStop,
  std::atomic<unsigned long> &iterations,
  std::atomic<size_t> &total_tasks,
  std::atomic<size_t> &completed_tasks,
  ThreadBudget *budget,
  const std::vector<HuangSeed> *resume_seeds,
  std::vector<HuangSeed> *salvaged_seeds,
  std::atomic<unsigned long> *donations
) const {
  // One token for the whole run: workers share it for cancellation checks,
  // and a worker that throws fires the source so siblings stop promptly.
  std::stop_token stop = runStop.get_token();
  // Stop-time fan-out (see StopTrace) and donation toggles: members, from
  // the settings, fixed for the whole run.
  std::vector<SubtreeTask> tasks;
  if (resume_seeds != nullptr && !resume_seeds->empty()) {
    // Incremental continue: rebuild pool tasks by replaying the salvaged
    // seeds instead of regenerating (and re-searching) everything. Salvage
    // from an identical matrix always replays, and restored seeds were
    // checked by seedReplays() at load; a seed that fails here would be
    // territory silently lost, so it is an error, not a skip.
    for (const auto &seed : *resume_seeds) {
      SubtreeTask t;
      if (!taskFromSeed(seed, t))
        bt_te("SimdHuangCover::parallelSolve: resume seed does not replay");
      tasks.push_back(std::move(t));
    }
  } else {
    unsigned int target_tasks = std::max(16u, num_workers * 4);
    generateTasks(target_tasks, tasks);
  }

  // Counters are in progress units (see TaskUnits). A resume keeps the
  // paused run's counters: the seeds carry exactly
  // the units the paused run had not completed, so resetting here would
  // drop the bar back to 0.
  if (resume_seeds == nullptr || resume_seeds->empty()) {
    // completed first, then the total with release: getFinished() reads them acquire, in reverse
    completed_tasks.store(0, std::memory_order_relaxed);
    total_tasks.store(tasks.size() * TaskUnits::kWhole, std::memory_order_release);
  }

  if (tasks.empty() || stop.stop_requested()) {
    // Stopped before (or without) any work: salvage the built tasks as
    // seeds so a continue resumes them instead of regenerating.
    if (stop.stop_requested() && salvaged_seeds != nullptr) {
      // An empty prefix is a valid seed too (the whole search).
      for (auto &t : tasks)
        salvaged_seeds->push_back(t.seed());
    }
    return;
  }

  // Non-terminating pool (see assembler_pool.h): a worker that finds the
  // queue empty waits for quiescence, so siblings blocked in
  // disassemblerPool_c::submit() still have a live crew searching when they
  // wake. Running tasks split on demand: a worker whose siblings wait hands
  // part of its task to the pool (see donateFrame).
  AssemblyTaskPool<SubtreeTask> pool;
  pool.seed(std::move(tasks));
  pool.setBudget(budget);

  // Deliver stop promptly to parked workers: waking only,
  // no state change, so in-flight tasks are unaffected.
  std::stop_callback wakeParkedOnStop(stop, [&] {
    pool.notify();
    if (budget != nullptr)
      budget->notify();
  });

  std::exception_ptr worker_exception = nullptr;
  std::mutex exception_mutex;
  // Salvaged seeds from interrupted in-flight tasks. Shared across workers.
  std::mutex salvage_mutex;

  auto worker_fn = [&](std::stop_token st, unsigned int workerIdx) {
    // where this worker publishes its progress within a task, if anywhere
    std::atomic<double> *slot = progressSlots != nullptr ? progressSlots->slot(workerIdx) : nullptr;
    try {
      SubtreeTask t;
      while (pool.pop_task(t, stop, st)) {
        try {
          std::atomic<uint64_t> task_iter{0};
          t.ctx.progress.reset();
          t.ctx.progressSlot = slot;
          t.ctx.progressUnits = &t.units;
          t.ctx.progressRootUnits = t.units;
          // Remainder of this task if the stop interrupts it (see
          // StopTrace): filled only on the stop path while search()
          // unwinds, empty when the task runs to completion.
          StopTrace trace;
          trace.rootDepth = t.depth;
          trace.fanout = fanout;
          trace.rootRestSkip = t.rest_skip;
          t.ctx.trace = &trace;
          Donor donor{&pool, &t, t.units,
                      donateEvery > 0 ? donateEvery : 256, donateEvery > 0, donations};
          if (donate) {
            const size_t frames = t.ctx.scratch_active_rows.size();
            t.ctx.donor = &donor;
            t.ctx.root_depth = t.depth;
            t.ctx.donate_scan_from = t.depth;
            t.ctx.next_donate_poll = t.ctx.local_iterations + donor.interval;
            t.ctx.frame_col.assign(frames, 0);
            t.ctx.frame_count.assign(frames, 0);
            t.ctx.frame_next.assign(frames, 0);
            t.ctx.frame_end.assign(frames, 0);
          }

          // Drain per-solution remainders to the shared counter as they
          // arise, so live readers observe advancing iterations (see the
          // serial flush above); exact totals preserved (exchange drains).
          ISimdHuangCover::SolutionCallback flushingCb = [&](const std::vector<unsigned int> &s) -> bool {
            iterations.fetch_add(task_iter.exchange(0, std::memory_order_relaxed),
                                 std::memory_order_relaxed);
            bool didConsume = false;
            bool cont = callback(s, didConsume);
            // Found but declined by the stop (never delivered): the frames
            // above drop this path as searched, so keep it as a piece.
            if (!didConsume && stop.stop_requested())
              trace.addPiece(s);
            return cont && !stop.stop_requested() && !st.stop_requested();
          };
          search(t.depth, t.ctx, flushingCb, stop, task_iter, t.rest_skip);
          t.ctx.trace = nullptr;
          t.ctx.donor = nullptr;
          t.ctx.progressSlot = nullptr;
          // the slot is cleared before the task's units are counted, so a
          // reader never sees both (see assembler_1_c::getFinished())
          const double reached = slot != nullptr ? slot->exchange(0.0, std::memory_order_relaxed) : 0.0;

          flushIterations(t.ctx, task_iter);
          iterations.fetch_add(task_iter.load(std::memory_order_relaxed), std::memory_order_relaxed);
          if (trace.pieces.empty()) {
            // Fully searched, every solution delivered -- even if a stop
            // landed after the last branch (the trace is exact, unlike
            // re-reading the token).
            // release: a reader that sees these units also sees the cleared slot
            completed_tasks.fetch_add(t.units, std::memory_order_release);
          } else if (salvaged_seeds != nullptr) {
            // Interrupted: the pieces partition the task's unexplored
            // territory. What the task got through counts as done, and
            // its other units divide among the pieces, at least one each
            // (see TaskUnits; the total grows only if the task holds
            // fewer units than pieces).
            trace.finalize(t.pivot_shape);
            const size_t n = trace.pieces.size();
            const size_t counted = unitsDoneAtStop(reached, t.units, n);
            completed_tasks.fetch_add(counted, std::memory_order_release);
            t.units -= counted;
            if (t.units < n) {
              total_tasks.fetch_add(n - t.units, std::memory_order_relaxed);
              t.units = n;
            }
            for (size_t k = 0; k < n; k++)
              trace.pieces[k].units = t.units / n + (k < t.units % n ? 1 : 0);
            {
              std::lock_guard<std::mutex> lock(salvage_mutex);
              for (auto &piece : trace.pieces)
                salvaged_seeds->push_back(std::move(piece));
            }
          }
        } catch (...) {
          pool.finishTask();
          throw;
        }
        pool.finishTask();
      }
    } catch (...) {
      std::lock_guard<std::mutex> lock(exception_mutex);
      if (!worker_exception)
        worker_exception = std::current_exception();
      runStop.request_stop();
    }
  };

  std::vector<std::jthread> threads;
  threads.reserve(num_workers - 1);
  for (unsigned int i = 1; i < num_workers; i++) {
    threads.emplace_back([&worker_fn, i](std::stop_token st) { worker_fn(st, i); });
  }

  worker_fn({}, 0);

  for (auto &th : threads) {
    if (th.joinable())
      th.join();
  }

  if (worker_exception) {
    std::rethrow_exception(worker_exception);
  }

  // Salvage the pool remainder for incremental in-session resume:
  // queued tasks never ran, so their placed prefixes are pristine by construction.
  if (salvaged_seeds != nullptr) {
    for (auto &t : pool.drain())
      salvaged_seeds->push_back(t.seed());
  }
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::search(
  unsigned int depth,
  SearchContext &ctx,
  SolutionCallback &callback,
  const std::stop_token &stop,
  std::atomic<uint64_t> &iterations,
  size_t start,
  const PrecheckSummary *pre
) const {
  if (stop.stop_requested()) {
    // Never explored: the whole node is remainder (see StopTrace). At the
    // task root this is the task itself, rest position included.
    if (ctx.trace != nullptr)
      ctx.trace->addPiece(ctx.current_solution,
                          depth == ctx.trace->rootDepth ? ctx.trace->rootRestSkip : 0);
    return;
  }

  ctx.local_iterations++;
  // Batched publish: at most one relaxed add per 256
  // nodes; remainder flushes at solutions keep live readers advancing.
  if (ctx.local_iterations - ctx.flushed_iterations >= 256) {
    iterations.fetch_add(256, std::memory_order_relaxed);
    ctx.flushed_iterations += 256;
  }
  if (ctx.progressSlot != nullptr && (ctx.local_iterations & 0xFFF) == 0)
    ctx.progressSlot->store(taskProgressUnits(ctx.progress.doneShare(), ctx.progressRootUnits,
                                              *ctx.progressUnits),
                            std::memory_order_relaxed);
  if (ctx.donor != nullptr && ctx.local_iterations >= ctx.next_donate_poll) {
    ctx.next_donate_poll = ctx.local_iterations + ctx.donor->interval;
    if (ctx.donor->forced || ctx.donor->pool->wants_work())
      donateFrame(depth, ctx);
  }

  // Goal check: are all conditions fulfilled?
  if (ctx.current_solution.size() >= total_min_pieces) {
    if (ctx.placed_voxels.containsAll(required_voxels)) {
      bool all_fulfilled = true;
      for (unsigned int c = 1; c <= num_shapes; c++) {
        if (ctx.col_weights[c] < columns[c].min_weight || ctx.col_weights[c] > columns[c].max_weight) {
          all_fulfilled = false;
          break;
        }
      }
      if (all_fulfilled && has_range) {
        if (ctx.col_weights[range_column] < columns[range_column].min_weight ||
            ctx.col_weights[range_column] > columns[range_column].max_weight) {
          all_fulfilled = false;
        }
      }
      /* the hole budget applies to the assembly we are about to report, not
       * just to the search below us: every hole column still unfilled here is
       * a hole in this assembly. assembler_1_c::rec() gets this from its check
       * running before it reaches a solution; our goal test runs first, so it
       * has to count them itself or it hands back assemblies with more holes
       * than the puzzle allows.
       */
      if (all_fulfilled && holes < hole_columns.size() && holes_are_voxels) {
        if (countMissingFast(ctx.placed_voxels, hole_mask) > holes)
          all_fulfilled = false;
      } else if (all_fulfilled && holes < hole_columns.size()) {
        unsigned int empty_holes = 0;
        for (unsigned int hc : hole_columns) {
          if (ctx.col_weights[hc] == 0) {
            empty_holes++;
            if (empty_holes > holes) {
              all_fulfilled = false;
              break;
            }
          }
        }
      }

      if (all_fulfilled) {
        flushIterations(ctx, iterations);
        if (!callback(ctx.current_solution))
          return;
        return;
      }
    }
  }

  const auto &curr_active = ctx.scratch_active_rows[depth];
  if (curr_active.empty())
    return;

  /* Dead ends first, on what the active rows can still fill: a required
   * voxel none of them covers, or more holes than allowed (an empty hole
   * no active row can fill stays empty below). For recursive child nodes,
   * filterRows() already accumulated reach, shape_cnt, and range_sum in
   * SIMD registers with zero extra memory loads. */
  const bool fast_pre = (pre != nullptr && cover_precheck && holes_are_voxels &&
                         dense_shape_ids && unit_cell_weights && req_voxel_cells_valid);

  unsigned int min_metric = UINT32_MAX;
  unsigned int best_col = UINT32_MAX;
  unsigned int owned = 0;

  if (fast_pre) {
    if (!pre->reach.containsAll(required_voxels))
      return;
    if (holes < hole_columns.size() && countMissingFast(pre->reach, hole_mask) > holes)
      return;

    // 1. Shape columns (1..num_shapes) from fused filterRows() counts
    for (unsigned int c = 1; c <= num_shapes; c++) {
      if (ctx.col_weights[c] >= columns[c].min_weight)
        continue;
      const unsigned int count = pre->shape_cnt[c - 1];
      if (ctx.col_weights[c] + count < columns[c].min_weight)
        return;
      const unsigned int remaining_need = columns[c].min_weight - ctx.col_weights[c];
      const unsigned int metric = count * remaining_need;
      if (metric < min_metric) {
        min_metric = metric;
        best_col = c;
      }
    }

    // 2. Range column from fused filterRows() sum
    if (has_range && ctx.col_weights[range_column] < columns[range_column].min_weight) {
      const uint64_t count = pre->range_sum;
      if (ctx.col_weights[range_column] + count < columns[range_column].min_weight)
        return;
      if (!hole_columns.empty()) {
        const unsigned int remaining_need = columns[range_column].min_weight - ctx.col_weights[range_column];
        const uint64_t metric = count * remaining_need;
        if (metric < min_metric) {
          min_metric = static_cast<unsigned int>(metric);
          best_col = range_column;
        }
      }
    }

    // 3. Required voxels: skip counting completely when a shape/range pivot
    // already achieved metric == 1 (pre->reach already proved every required
    // voxel has count >= 1 and no hole budget violation exists).
    unsigned int voxel_best_count = 0;
    bool used_bw_mrv = false;
    if (min_metric > 1 && req_voxel_min_col <= req_voxel_max_col) {
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
      if (use_avx512bw) {
        used_bw_mrv = countVoxelMrvAvx512Bw(curr_active, ctx.placed_voxels,
                                            min_metric, best_col, voxel_best_count);
        if (used_bw_mrv && min_metric == 0)
          return;
      } else if (use_avx2) {
        used_bw_mrv = countVoxelMrvAvx2(curr_active, ctx.placed_voxels,
                                        min_metric, best_col, voxel_best_count);
        if (used_bw_mrv && min_metric == 0)
          return;
      }
#endif
      if (!used_bw_mrv) {
        std::fill(ctx.col_counts.begin() + req_voxel_min_col,
                  ctx.col_counts.begin() + req_voxel_max_col + 1, 0);
        const Row * rmeta = rows.data();
        const uint16_t * rcells = req_voxel_cells.data();
        uint32_t * ccnt = ctx.col_counts.data();
        for (uint32_t r_idx : curr_active) {
          const Row & r = rmeta[r_idx];
          const uint16_t * p = rcells + r.req_cells_begin;
          const uint16_t * endp = p + r.req_cells_count;
          for (; p != endp; ++p)
            ccnt[*p]++;
        }

        for (size_t w = 0; w < BitsetType::NUM_WORDS; ++w) {
          uint64_t unplaced = required_voxels.words[w] & ~ctx.placed_voxels.words[w];
          while (unplaced != 0) {
            const int bit = std::countr_zero(unplaced);
            const unsigned int c = vbit_to_col[w * 64 + static_cast<size_t>(bit)];
            unplaced &= (unplaced - 1);

            const unsigned int count = ccnt[c];
            if (count == 0)
              return;
            if (count < min_metric) {
              min_metric = count;
              best_col = c;
            }
          }
        }
      }
    }

    if (best_col == UINT32_MAX)
      return;

    owned = columns[best_col].is_shape
              ? pre->shape_cnt[best_col - 1]
              : (columns[best_col].is_range ? static_cast<unsigned int>(pre->range_sum)
                                            : (used_bw_mrv ? voxel_best_count : ctx.col_counts[best_col]));
  } else {
    if (cover_precheck) {
      if (pre != nullptr) {
        if (!pre->reach.containsAll(required_voxels))
          return;
        if (holes < hole_columns.size() && holes_are_voxels && countMissingFast(pre->reach, hole_mask) > holes)
          return;
      } else {
        BitsetType reach = ctx.placed_voxels;
        for (uint32_t r_idx : curr_active)
          reach.orAssignPtr(rowMaskPtr(r_idx));
        if (!reach.containsAll(required_voxels))
          return;
        if (holes < hole_columns.size() && holes_are_voxels && countMissingFast(reach, hole_mask) > holes)
          return;
      }
    }

    // Calculate col_counts for active rows
    std::fill(ctx.col_counts.begin(), ctx.col_counts.end(), 0);
    for (uint32_t r_idx : curr_active) {
      const auto &r = rows[r_idx];
      for (const Cell & cell : cellsOf(r))
        ctx.col_counts[cell.col] += cell.weight;
    }

    // Hole pruning: an empty hole no active row can fill stays empty below
    // (with cover_precheck done above)
    if (cover_precheck && holes_are_voxels) {
    } else if (holes < hole_columns.size() && holes_are_voxels) {
      if (countMissingFast(ctx.placed_voxels, hole_mask) > holes) {
        unsigned int empty_holes = 0;
        for (size_t w = 0; w < BitsetType::NUM_WORDS; ++w) {
          uint64_t open = hole_mask.words[w] & ~ctx.placed_voxels.words[w];
          while (open != 0) {
            unsigned int c = vbit_to_col[w * 64 + static_cast<size_t>(std::countr_zero(open))];
            open &= open - 1;
            if (ctx.col_counts[c] == 0 && ++empty_holes > holes)
              return;
          }
        }
      }
    } else if (holes < hole_columns.size()) {
      unsigned int empty_holes = 0;
      for (unsigned int hc : hole_columns) {
        if (ctx.col_counts[hc] == 0 && ctx.col_weights[hc] == 0) {
          empty_holes++;
          if (empty_holes > holes)
            return;
        }
      }
    }

    // 1. Check shape columns (1..num_shapes)
    for (unsigned int c = 1; c <= num_shapes; c++) {
      if (ctx.col_weights[c] >= columns[c].min_weight)
        continue;
      unsigned int count = ctx.col_counts[c];
      if (ctx.col_weights[c] + count < columns[c].min_weight)
        return; // Dead end: cannot satisfy shape piece requirement
      unsigned int remaining_need = columns[c].min_weight - ctx.col_weights[c];
      unsigned int metric = count * remaining_need;
      if (metric < min_metric) {
        min_metric = metric;
        best_col = c;
      }
    }

    // 2. Check range column if present
    if (has_range && ctx.col_weights[range_column] < columns[range_column].min_weight) {
      unsigned int count = ctx.col_counts[range_column];
      if (ctx.col_weights[range_column] + count < columns[range_column].min_weight)
        return; // Dead end: cannot satisfy range minimum
      if (!hole_columns.empty()) {
        unsigned int remaining_need = columns[range_column].min_weight - ctx.col_weights[range_column];
        unsigned int metric = count * remaining_need;
        if (metric < min_metric) {
          min_metric = metric;
          best_col = range_column;
        }
      }
    }

    // 3. Check unplaced voxels using bitset scanning (skips placed voxels entirely)
    for (size_t w = 0; w < BitsetType::NUM_WORDS; ++w) {
      uint64_t unplaced = required_voxels.words[w] & ~ctx.placed_voxels.words[w];
      while (unplaced != 0) {
        int bit = std::countr_zero(unplaced);
        unsigned int c = vbit_to_col[w * 64 + static_cast<size_t>(bit)];
        unplaced &= (unplaced - 1);

        unsigned int count = ctx.col_counts[c];
        if (count == 0)
          return; // Dead end: required voxel has 0 remaining placements!

        if (count < min_metric) {
          min_metric = count;
          best_col = c;
        }
      }
    }

    if (best_col == UINT32_MAX)
      return;

    owned = ctx.col_counts[best_col];
  }

  /* Branch on candidate rows covering best_col.
   *
   * DELIBERATELY no resize of ctx.scratch_active_rows here: curr_active is a
   * reference into that vector, and a resize would reallocate the outer buffer
   * and leave it dangling before the loop below walks it (depth stays in
   * bounds by the searchDepthBound() argument -- every placement consumes a
   * shape-column unit -- and independently by num_columns via unique voxel
   * bits; see initContext).
   */
  bt_assert(depth + 1 < ctx.scratch_active_rows.size());

  // With a donor the frame registers itself, and the loop end lives in ctx
  // so a donation from a deeper node can cut it (see donateFrame).
  size_t end = curr_active.size();
  for (size_t j = 0; j < start && owned > 0; j++)
    if (coversPivot(curr_active[j], rows[curr_active[j]], best_col))
      owned--;
  ctx.progress.setChildren(owned);
  if (ctx.donor != nullptr) {
    ctx.frame_col[depth] = best_col;
    ctx.frame_count[depth] = owned;
    ctx.frame_next[depth] = start;
    ctx.frame_end[depth] = end;
    if (depth < ctx.donate_scan_from)
      ctx.donate_scan_from = depth;
  }

  const bool fast_weights = unit_cell_weights && holes_are_voxels;
  PrecheckSummary next_pre;
  uint32_t * next_shape_cnt = dense_shape_ids ? ctx.scratch_shape_cnt[depth + 1].data() : nullptr;

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  const bool use_shape_slices = shapes_contiguous && dense_shape_ids && !has_range &&
    ((use_avx512 && BitsetType::NUM_WORDS >= 8 && BitsetType::NUM_WORDS <= 16) ||
     (use_avx2 && BitsetType::NUM_WORDS <= 16));
#else
  const bool use_shape_slices = false;
#endif
  const uint32_t * src_shape_off = use_shape_slices ? ctx.scratch_shape_off[depth].data() : nullptr;
  uint32_t * dst_shape_off = use_shape_slices ? ctx.scratch_shape_off[depth + 1].data() : nullptr;

  const bool piv_is_shape = columns[best_col].is_shape;
  const bool piv_is_voxel = columns[best_col].is_voxel;
  const uint16_t piv_sid16 = (piv_is_shape && dense_shape_ids) ? static_cast<uint16_t>(best_col - 1) : 65535u;
  const unsigned int piv_vbit = piv_is_voxel ? colToVbit(best_col) : 0u;
  const size_t piv_word = piv_is_voxel ? static_cast<size_t>(piv_vbit >> 6) : 0;
  const uint64_t piv_bit_mask = piv_is_voxel ? (uint64_t(1) << (piv_vbit & 63)) : 0;
  const uint64_t * masks_base = row_masks.data();
  const uint16_t * sids_base = row_shape_id.data();

  size_t loop_start = start;
  if (use_shape_slices && piv_is_shape) {
    loop_start = std::max(loop_start, static_cast<size_t>(src_shape_off[best_col - 1]));
    end = std::min(end, static_cast<size_t>(src_shape_off[best_col]));
    if (ctx.donor != nullptr) {
      ctx.frame_next[depth] = loop_start;
      ctx.frame_end[depth] = end;
    }
  }

  unsigned int visited_piv = 0;
  const unsigned int stop_after = (piv_is_voxel && owned > 0) ? owned : UINT32_MAX;
  for (size_t i = loop_start; i < end; i++) {
    const uint32_t r_idx = curr_active[i];
    if (piv_is_voxel) {
      if ((masks_base[static_cast<size_t>(r_idx) * BitsetType::NUM_WORDS + piv_word] & piv_bit_mask) == 0)
        continue;
      visited_piv++;
    } else if (piv_is_shape && piv_sid16 < 65535u) {
      if (!use_shape_slices && sids_base[r_idx] != piv_sid16)
        continue;
    } else if (!coversPivot(r_idx, rows[r_idx], best_col)) {
      continue;
    }
    const auto &cand = rows[r_idx];
    ctx.progress.beginSlot();
    if (!fitsBounds(cand, ctx)) {
      ctx.progress.endSlot();
      continue;
    }

    // Place candidate row
    const uint64_t * cand_mask = rowMaskPtr(r_idx);
    ctx.placed_voxels.orAssignPtr(cand_mask);
    if (fast_weights) {
      ctx.col_weights[cand.shape_col] += 1;
      if (has_range)
        ctx.col_weights[range_column] += cand.range_weight;
    } else {
      for (const Cell & cell : cellsOf(cand)) {
        ctx.col_weights[cell.col] += cell.weight;
      }
    }
    ctx.current_solution.push_back(cand.node_id);

    bool shape_full = (ctx.col_weights[cand.shape_col] >= columns[cand.shape_col].max_weight);
    bool filter_monotonic = (!shape_full && columns[best_col].is_shape);
    unsigned int max_allowed_range = has_range ? (columns[range_column].max_weight - ctx.col_weights[range_column]) : 0;

    auto &next_active = ctx.scratch_active_rows[depth + 1];
    next_active.clear();
    next_pre.reach = ctx.placed_voxels;
    next_pre.shape_cnt = next_shape_cnt;
    next_pre.range_sum = 0;
    if (next_shape_cnt != nullptr && !use_shape_slices)
      std::fill(next_shape_cnt, next_shape_cnt + num_shapes, 0);

    filterRows(curr_active, r_idx, cand_mask, cand.shape_id, shape_full,
               filter_monotonic, cand.shape_row_idx, has_range, max_allowed_range, next_active,
               cover_precheck ? &next_pre.reach : nullptr,
               next_shape_cnt,
               has_range ? &next_pre.range_sum : nullptr,
               src_shape_off, dst_shape_off);

    if (ctx.donor != nullptr)
      ctx.frame_next[depth] = i + 1;
    ctx.progress.push();
    search(depth + 1, ctx, callback, stop, iterations, 0, &next_pre);
    ctx.progress.pop();
    if (ctx.donor != nullptr)
      end = ctx.frame_end[depth];

    // Backtrack (zero heap allocation, zero pointer re-linking)
    ctx.current_solution.pop_back();
    if (fast_weights) {
      ctx.col_weights[cand.shape_col] -= 1;
      if (has_range)
        ctx.col_weights[range_column] -= cand.range_weight;
    } else {
      for (const Cell & cell : cellsOf(cand)) {
        ctx.col_weights[cell.col] -= cell.weight;
      }
    }
    ctx.placed_voxels.xorAssignPtr(cand_mask);

    if (stop.stop_requested()) {
      // This branch is done (the child returned); the ones after it are
      // untouched up to the loop end (a donation may have lowered it).
      // Stop path only: nothing here runs per node.
      if (ctx.trace != nullptr)
        recordFrame(depth, best_col, i + 1, end, ctx);
      return;
    }
    if (visited_piv == stop_after)
      break;
  }
}

/* What a worker needs to donate from inside search(): the pool, the
 * running task (its units shrink by what it gives away), the units it
 * started with (donation estimates are fractions of that), and the poll
 * interval. */
template <typename BitsetType>
struct SimdHuangCover<BitsetType>::Donor {
  AssemblyTaskPool<SubtreeTask> *pool;
  SubtreeTask *task;
  size_t rootUnits;
  uint64_t interval;
  bool forced;
  std::atomic<unsigned long> *count;  // donations made (diagnostics), nullable
};

template <typename BitsetType>
void SimdHuangCover<BitsetType>::donateFrame(unsigned int depth,
                                             SearchContext &ctx) const {
  // Shallowest first: the biggest untried chunk, so donations stay rare.
  // Frames within two placements of the bottom are not worth the handoff;
  // the bottom is the minimum piece count, or the depth bound when the
  // minimums say nothing (every shape optional).
  Donor &donor = *ctx.donor;
  const unsigned int bottom = total_min_pieces > 0 ? total_min_pieces : searchDepthBound();
  double weight = 1.0;
  for (unsigned int d = ctx.root_depth; d < depth; d++) {
    if (d + 2 >= bottom)
      break;
    const double count = ctx.frame_count[d] ? ctx.frame_count[d] : 1.0;
    if (d < ctx.donate_scan_from) {
      // known closed (see SearchContext): only its weight matters
      weight /= count;
      continue;
    }
    const auto &active = ctx.scratch_active_rows[d];
    const unsigned int col = ctx.frame_col[d];
    const size_t next = ctx.frame_next[d];
    const size_t end = ctx.frame_end[d];
    // Pivot candidates only: fitsBounds() would see the deeper placements'
    // weights here, not the frame's, and with identical pieces those fill
    // the very shape the frame branches on. A candidate that does not fit
    // at the frame is skipped when the rest replays the frame's own state,
    // so overcounting costs at most an empty rest.
    unsigned int remaining = 0;
    for (size_t j = next; j < end; j++)
      if (coversPivot(active[j], rows[active[j]], col))
        remaining++;
    if (remaining > 0) {
      // the frame stays open unless the donation below goes through
      ctx.donate_scan_from = d;
      // scratch_active_rows[d] re-derives identically from the replayed
      // path, so index `next` names the same branch on resume (as for
      // stop-time rests); frame k chose step k, so its pivot kind is the
      // seed's pivot bit there.
      HuangSeed seed;
      seed.prefix.assign(ctx.current_solution.begin(), ctx.current_solution.begin() + d);
      seed.pivotShape.assign(d, 0);
      for (unsigned int k = 0; k < d; k++)
        seed.pivotShape[k] = k < ctx.root_depth
            ? (k < donor.task->pivot_shape.size() ? donor.task->pivot_shape[k] : 0)
            : (columns[ctx.frame_col[k]].is_shape ? 1 : 0);
      seed.restSkip = static_cast<uint32_t>(next);
      const size_t units = TaskUnits::give(donor.task->units, donor.rootUnits,
                                           weight * remaining / count);
      if (units == 0)
        return;
      seed.units = units;
      SubtreeTask piece;
      if (!taskFromSeed(seed, piece))
        return;
      // one donor per waiter: the pool's hunger flag goes to whoever claims
      // it first, and only once there is something to give
      if (!donor.forced && !donor.pool->claim_work())
        return;
      ctx.frame_end[d] = next;
      ctx.donate_scan_from = d + 1;
      ctx.progress.takeRemaining(d - ctx.root_depth);
      donor.task->units -= units;
      if (donor.count != nullptr)
        donor.count->fetch_add(1, std::memory_order_relaxed);
      std::vector<SubtreeTask> one;
      one.push_back(std::move(piece));
      donor.pool->push_tasks(std::move(one));
      return;
    }
    weight /= count;
  }
  // every live frame above the donation floor is closed
  ctx.donate_scan_from = std::max(ctx.donate_scan_from,
                                  std::min(depth, bottom > 2 ? bottom - 2 : 0u));
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::recordFrame(
  unsigned int depth,
  unsigned int best_col,
  size_t next,
  size_t end,
  SearchContext &ctx
) const {
  StopTrace &trace = *ctx.trace;
  trace.setPivot(depth, columns[best_col].is_shape);

  // The frame state is back at its entry (the branch was just undone), so
  // the same filters as the branch loop select exactly the branches it
  // would still have taken. scratch_active_rows[depth] is intact: deeper
  // frames only write deeper levels.
  const auto &curr_active = ctx.scratch_active_rows[depth];
  SplitFanout::emitFrame(curr_active, next, end, trace.fanout,
    [&](uint32_t r) { return coversPivot(r, rows[r], best_col) && fitsBounds(rows[r], ctx); },
    [&](size_t j, bool rest) {
      if (rest) {
        trace.addPiece(ctx.current_solution, static_cast<uint32_t>(j));
        return;
      }
      std::vector<unsigned int> prefix = ctx.current_solution;
      prefix.push_back(rows[curr_active[j]].node_id);
      trace.addPiece(std::move(prefix));
    });
}

template <typename BitsetType>
void SimdHuangCover<BitsetType>::StopTrace::finalize(
  const std::vector<uint8_t> & taskPivots
) {
  for (auto &piece : pieces) {
    piece.pivotShape.assign(piece.prefix.size(), 0);
    for (size_t k = 0; k < piece.prefix.size(); k++) {
      if (k < rootDepth) {
        piece.pivotShape[k] = k < taskPivots.size() ? taskPivots[k] : 0;
      } else {
        // Every step below the root was chosen by a frame that unwound
        // through its stop check and recorded its pivot. Checked in release
        // too: a guessed pivot replays without the monotonic shape filter
        // and re-reports permutations of identical pieces.
        if (k >= pivotKnown.size() || !pivotKnown[k])
          bt_te("SimdHuangCover::StopTrace::finalize: pivot of a remainder step not recorded");
        piece.pivotShape[k] = k < pivots.size() ? pivots[k] : 0;
      }
    }
  }
}

template class SimdHuangCover<SimdBitset256>;
template class SimdHuangCover<SimdBitset512>;
template class SimdHuangCover<SimdBitset1024>;
template class SimdHuangCover<SimdBitset2048>;
template class SimdHuangCover<SimdBitset4096>;
template class SimdHuangCover<SimdBitset8192>;
template class SimdHuangCover<SimdBitset16384>;
template class SimdHuangCover<SimdBitset32768>;
