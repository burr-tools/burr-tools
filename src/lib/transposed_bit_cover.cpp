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
#include "transposed_bit_cover.h"

#include "assembler_pool.h"
#include "bt_assert.h"
#include "thread_budget.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <exception>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define BT_TRANSPOSED_X86_SIMD 1
#else
#define BT_TRANSPOSED_X86_SIMD 0
#endif

namespace {

using transposed_cover::kMaxColumns;
using transposed_cover::kMaxRows;
using transposed_cover::STEP_DISCARD;
using transposed_cover::STEP_SELECT;

static constexpr uint32_t NONE = UINT32_MAX;
static constexpr unsigned int kMaxColWords = kMaxColumns / 64; // 16

/* 64-byte aligned contiguous uint64_t buffer for compact column/row bitsets. */
class AlignedU64Buf {
public:
  AlignedU64Buf() = default;
  ~AlignedU64Buf() { reset(); }
  AlignedU64Buf(const AlignedU64Buf &) = delete;
  AlignedU64Buf & operator=(const AlignedU64Buf &) = delete;
  AlignedU64Buf(AlignedU64Buf && o) noexcept : ptr_(o.ptr_), count_(o.count_) {
    o.ptr_ = nullptr;
    o.count_ = 0;
  }
  AlignedU64Buf & operator=(AlignedU64Buf && o) noexcept {
    if (this != &o) {
      reset();
      ptr_ = o.ptr_;
      count_ = o.count_;
      o.ptr_ = nullptr;
      o.count_ = 0;
    }
    return *this;
  }

  void allocateZero(size_t numWords) {
    reset();
    if (numWords == 0)
      return;
    const size_t bytes = numWords * sizeof(uint64_t);
    ptr_ = static_cast<uint64_t *>(::operator new(bytes, std::align_val_t{64}));
    std::memset(ptr_, 0, bytes);
    count_ = numWords;
  }

  void reset() noexcept {
    if (ptr_ != nullptr) {
      ::operator delete(ptr_, std::align_val_t{64});
      ptr_ = nullptr;
      count_ = 0;
    }
  }

  bool empty() const noexcept { return ptr_ == nullptr; }
  uint64_t * data() noexcept { return ptr_; }
  const uint64_t * data() const noexcept { return ptr_; }

private:
  uint64_t * ptr_ = nullptr;
  size_t count_ = 0;
};

/* Compact fixed-capacity column bitset (up to 1024 columns, iterating only
 * over 0..colWords-1). Kept on the stack with zero heap allocations. */
struct ColMask {
  uint64_t w[kMaxColWords];

  inline void clear(unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] = 0;
  }
  inline void copyFrom(const ColMask & o, unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] = o.w[i];
  }
  inline void set(unsigned int b) {
    w[b >> 6] |= (uint64_t(1) << (b & 63));
  }
  inline void clr(unsigned int b) {
    w[b >> 6] &= ~(uint64_t(1) << (b & 63));
  }
  inline bool test(unsigned int b) const {
    return (w[b >> 6] >> (b & 63)) & 1u;
  }
  inline bool empty(unsigned int nWords) const {
    uint64_t acc = 0;
    for (unsigned int i = 0; i < nWords; i++)
      acc |= w[i];
    return acc == 0;
  }
  inline unsigned int popcount(unsigned int nWords) const {
    unsigned int cnt = 0;
    for (unsigned int i = 0; i < nWords; i++)
      cnt += static_cast<unsigned int>(std::popcount(w[i]));
    return cnt;
  }
  inline void andNotAssign(const ColMask & o, unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] &= ~o.w[i];
  }
  inline void andAssign(const ColMask & o, unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] &= o.w[i];
  }
  inline void orAssign(const ColMask & o, unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] |= o.w[i];
  }
  inline void setAnd(const ColMask & a, const ColMask & b, unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] = a.w[i] & b.w[i];
  }
  inline void setAndNot(const ColMask & a, const ColMask & b, unsigned int nWords) {
    for (unsigned int i = 0; i < nWords; i++)
      w[i] = a.w[i] & ~b.w[i];
  }
  inline ColMask bitAnd(const ColMask & o, unsigned int nWords) const {
    ColMask r;
    r.setAnd(*this, o, nWords);
    return r;
  }
  inline ColMask bitAndNot(const ColMask & o, unsigned int nWords) const {
    ColMask r;
    r.setAndNot(*this, o, nWords);
    return r;
  }
  template <typename Fn>
  inline void forEach(unsigned int nWords, Fn && fn) const {
    for (unsigned int i = 0; i < nWords; i++) {
      uint64_t x = w[i];
      const unsigned int base = i * 64;
      while (x != 0) {
        fn(base + static_cast<unsigned int>(std::countr_zero(x)));
        x &= x - 1;
      }
    }
  }
  template <typename Fn>
  inline int forEachBreak(unsigned int nWords, Fn && fn) const {
    for (unsigned int i = 0; i < nWords; i++) {
      uint64_t x = w[i];
      const unsigned int base = i * 64;
      while (x != 0) {
        const int rc = fn(base + static_cast<unsigned int>(std::countr_zero(x)));
        if (rc != 0)
          return rc;
        x &= x - 1;
      }
    }
    return 0;
  }
};

/* 64-byte aligned row bitset organized in 512-bit (8 x uint64_t) chunks so
 * AVX-512, AVX2 (two 256-bit halves), and scalar loops share one layout.
 * Uninitialized by default so Frame push avoids 1-2 KB zero-fills; every
 * active chunk is written before being read (guarded by actMask). */
template <unsigned int MaxVecs>
struct alignas(64) RowBits {
  static constexpr unsigned int kMaxWords = MaxVecs * 8;
  uint64_t w[kMaxWords];

  inline void clear(unsigned int nVec) {
    std::memset(w, 0, static_cast<size_t>(nVec) * 64);
  }
  inline void copyFrom(const RowBits & o, unsigned int nVec) {
    std::memcpy(w, o.w, static_cast<size_t>(nVec) * 64);
  }
  inline void setBit(uint32_t r) {
    w[r >> 6] |= (uint64_t(1) << (r & 63));
  }
  inline void clrBit(uint32_t r) {
    w[r >> 6] &= ~(uint64_t(1) << (r & 63));
  }
  inline bool testBit(uint32_t r) const {
    return (w[r >> 6] >> (r & 63)) & 1u;
  }
};

enum class KernelKind : uint8_t {
  Scalar,
  AVX2,
  AVX512,
};

/* --- Per-chunk (512-bit = 8 x uint64_t) ISA kernels --- */

inline bool chunkNonZeroScalar(const uint64_t * a) {
  return (a[0] | a[1] | a[2] | a[3] | a[4] | a[5] | a[6] | a[7]) != 0;
}

inline void chunkAndNotScalar(const uint64_t * src, const uint64_t * kill, uint64_t * dst) {
  for (int i = 0; i < 8; i++)
    dst[i] = src[i] & ~kill[i];
}

inline void chunkOrIntoScalar(uint64_t * dst, const uint64_t * src) {
  for (int i = 0; i < 8; i++)
    dst[i] |= src[i];
}

inline bool chunkAndIntoScalar(uint64_t * dst, const uint64_t * src) {
  uint64_t any = 0;
  for (int i = 0; i < 8; i++) {
    dst[i] &= src[i];
    any |= dst[i];
  }
  return any != 0;
}

inline bool chunkTestOverlapScalar(const uint64_t * a, const uint64_t * b) {
  uint64_t any = 0;
  for (int i = 0; i < 8; i++)
    any |= (a[i] & b[i]);
  return any != 0;
}

inline unsigned int chunkPopcntAndScalar(const uint64_t * a, const uint64_t * b) {
  unsigned int cnt = 0;
  for (int i = 0; i < 8; i++)
    cnt += static_cast<unsigned int>(std::popcount(a[i] & b[i]));
  return cnt;
}

#if BT_TRANSPOSED_X86_SIMD

__attribute__((target("avx2")))
inline uint32_t applyRowKillAvx2(const uint64_t * src, uint32_t srcMask,
                                 const uint64_t * rowKill, uint64_t * dst) {
  uint32_t vm = srcMask;
  uint32_t newMask = 0;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m256i r0 = _mm256_andnot_si256(
      _mm256_load_si256(reinterpret_cast<const __m256i *>(rowKill + off)),
      _mm256_load_si256(reinterpret_cast<const __m256i *>(src + off)));
    __m256i r1 = _mm256_andnot_si256(
      _mm256_load_si256(reinterpret_cast<const __m256i *>(rowKill + off + 4)),
      _mm256_load_si256(reinterpret_cast<const __m256i *>(src + off + 4)));
    _mm256_store_si256(reinterpret_cast<__m256i *>(dst + off), r0);
    _mm256_store_si256(reinterpret_cast<__m256i *>(dst + off + 4), r1);
    __m256i o = _mm256_or_si256(r0, r1);
    if (_mm256_testz_si256(o, o) == 0)
      newMask |= (uint32_t(1) << vi);
  }
  return newMask;
}

__attribute__((target("avx512f")))
inline uint32_t applyRowKillAvx512(const uint64_t * src, uint32_t srcMask,
                                   const uint64_t * rowKill, uint64_t * dst) {
  uint32_t vm = srcMask;
  uint32_t newMask = 0;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m512i r = _mm512_andnot_si512(
      _mm512_load_si512(reinterpret_cast<const void *>(rowKill + off)),
      _mm512_load_si512(reinterpret_cast<const void *>(src + off)));
    _mm512_store_si512(reinterpret_cast<void *>(dst + off), r);
    if (_mm512_test_epi64_mask(r, r) != 0)
      newMask |= (uint32_t(1) << vi);
  }
  return newMask;
}

__attribute__((target("avx2")))
inline bool cdColKillAvx2(uint64_t * activeW, uint32_t & actMask,
                          uint32_t cdMask, const uint64_t * colW,
                          const uint64_t * const * rkPtrs, size_t nr,
                          uint64_t * killedW, uint32_t & killedVecMask) {
  bool eliminatedAny = false;
  uint32_t vm = cdMask;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m256i a0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(activeW + off));
    __m256i a1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(activeW + off + 4));
    __m256i c0 = _mm256_andnot_si256(_mm256_load_si256(reinterpret_cast<const __m256i *>(colW + off)), a0);
    __m256i c1 = _mm256_andnot_si256(_mm256_load_si256(reinterpret_cast<const __m256i *>(colW + off + 4)), a1);
    __m256i co = _mm256_or_si256(c0, c1);
    if (_mm256_testz_si256(co, co))
      continue;
    bool hit = true;
    for (size_t k = 0; k < nr; k++) {
      const uint64_t * rk = rkPtrs[k] + off;
      c0 = _mm256_and_si256(c0, _mm256_load_si256(reinterpret_cast<const __m256i *>(rk)));
      c1 = _mm256_and_si256(c1, _mm256_load_si256(reinterpret_cast<const __m256i *>(rk + 4)));
      co = _mm256_or_si256(c0, c1);
      if (_mm256_testz_si256(co, co)) {
        hit = false;
        break;
      }
    }
    if (!hit)
      continue;
    __m256i n0 = _mm256_andnot_si256(c0, a0);
    __m256i n1 = _mm256_andnot_si256(c1, a1);
    _mm256_store_si256(reinterpret_cast<__m256i *>(activeW + off), n0);
    _mm256_store_si256(reinterpret_cast<__m256i *>(activeW + off + 4), n1);
    __m256i no = _mm256_or_si256(n0, n1);
    if (_mm256_testz_si256(no, no))
      actMask &= ~(uint32_t(1) << vi);
    if ((killedVecMask & (uint32_t(1) << vi)) == 0) {
      _mm256_store_si256(reinterpret_cast<__m256i *>(killedW + off), c0);
      _mm256_store_si256(reinterpret_cast<__m256i *>(killedW + off + 4), c1);
      killedVecMask |= (uint32_t(1) << vi);
    } else {
      __m256i kv0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(killedW + off));
      __m256i kv1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(killedW + off + 4));
      _mm256_store_si256(reinterpret_cast<__m256i *>(killedW + off), _mm256_or_si256(kv0, c0));
      _mm256_store_si256(reinterpret_cast<__m256i *>(killedW + off + 4), _mm256_or_si256(kv1, c1));
    }
    eliminatedAny = true;
  }
  return eliminatedAny;
}

__attribute__((target("avx512f")))
inline bool cdColKillAvx512(uint64_t * activeW, uint32_t & actMask,
                            uint32_t cdMask, const uint64_t * colW,
                            const uint64_t * const * rkPtrs, size_t nr,
                            uint64_t * killedW, uint32_t & killedVecMask) {
  bool eliminatedAny = false;
  uint32_t vm = cdMask;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m512i act = _mm512_load_si512(reinterpret_cast<const void *>(activeW + off));
    __m512i cand = _mm512_andnot_si512(
      _mm512_load_si512(reinterpret_cast<const void *>(colW + off)), act);
    if (_mm512_test_epi64_mask(cand, cand) == 0)
      continue;
    bool hit = true;
    for (size_t k = 0; k < nr; k++) {
      cand = _mm512_and_si512(
        cand, _mm512_load_si512(reinterpret_cast<const void *>(rkPtrs[k] + off)));
      if (_mm512_test_epi64_mask(cand, cand) == 0) {
        hit = false;
        break;
      }
    }
    if (!hit)
      continue;
    __m512i newAct = _mm512_andnot_si512(cand, act);
    _mm512_store_si512(reinterpret_cast<void *>(activeW + off), newAct);
    if (_mm512_test_epi64_mask(newAct, newAct) == 0)
      actMask &= ~(uint32_t(1) << vi);
    if ((killedVecMask & (uint32_t(1) << vi)) == 0) {
      _mm512_store_si512(reinterpret_cast<void *>(killedW + off), cand);
      killedVecMask |= (uint32_t(1) << vi);
    } else {
      __m512i prev = _mm512_load_si512(reinterpret_cast<const void *>(killedW + off));
      _mm512_store_si512(reinterpret_cast<void *>(killedW + off), _mm512_or_si512(prev, cand));
    }
    eliminatedAny = true;
  }
  return eliminatedAny;
}

__attribute__((target("avx2")))
inline unsigned int countColCap2Avx2(
    const uint64_t * activeW, const uint64_t * colW, uint32_t vm, uint32_t & uniqueRow) {
  const __m256i z = _mm256_setzero_si256();
  unsigned int found = 0;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m256i r0 = _mm256_and_si256(
      _mm256_load_si256(reinterpret_cast<const __m256i *>(activeW + off)),
      _mm256_load_si256(reinterpret_cast<const __m256i *>(colW + off)));
    __m256i r1 = _mm256_and_si256(
      _mm256_load_si256(reinterpret_cast<const __m256i *>(activeW + off + 4)),
      _mm256_load_si256(reinterpret_cast<const __m256i *>(colW + off + 4)));
    __m256i r01 = _mm256_or_si256(r0, r1);
    if (_mm256_testz_si256(r01, r01))
      continue;
    if (found != 0)
      return 2;
    const uint32_t m0 = (~static_cast<uint32_t>(
      _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(r0, z))))) & 0xFu;
    const uint32_t m1 = (~static_cast<uint32_t>(
      _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(r1, z))))) & 0xFu;
    const uint32_t m = m0 | (m1 << 4);
    if ((m & (m - 1u)) != 0)
      return 2;
    const unsigned int lane = static_cast<unsigned int>(std::countr_zero(m));
    const uint64_t word = activeW[off + lane] & colW[off + lane];
    if ((word & (word - 1u)) != 0)
      return 2;
    uniqueRow = vi * 512u + lane * 64u + static_cast<uint32_t>(std::countr_zero(word));
    found = 1;
  }
  return found;
}

__attribute__((target("avx512f")))
inline unsigned int countColCap2Avx512(
    const uint64_t * activeW, const uint64_t * colW, uint32_t vm, uint32_t & uniqueRow) {
  unsigned int found = 0;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m512i r = _mm512_and_si512(
      _mm512_load_si512(reinterpret_cast<const void *>(activeW + off)),
      _mm512_load_si512(reinterpret_cast<const void *>(colW + off)));
    const uint8_t m = static_cast<uint8_t>(_mm512_test_epi64_mask(r, r));
    if (m == 0)
      continue;
    if (found != 0 || (m & (m - 1u)) != 0)
      return 2;
    __m512i comp = _mm512_maskz_compress_epi64(m, r);
    const uint64_t word = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm512_castsi512_si128(comp)));
    if ((word & (word - 1u)) != 0)
      return 2;
    const unsigned int lane = static_cast<unsigned int>(std::countr_zero(m));
    uniqueRow = vi * 512u + lane * 64u + static_cast<uint32_t>(std::countr_zero(word));
    found = 1;
  }
  return found;
}

__attribute__((target("avx2")))
inline bool applyRowChunkAvx2(const uint64_t * src, const uint64_t * colBase,
                              size_t colStrideWords, const uint16_t * cellCols,
                              uint16_t len, unsigned int chunkWordOff, uint64_t * dst) {
  const uint64_t * c0 = colBase + static_cast<size_t>(cellCols[0]) * colStrideWords + chunkWordOff;
  __m256i k0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(c0));
  __m256i k1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(c0 + 4));
  for (uint16_t j = 1; j < len; j++) {
    const uint64_t * cj = colBase + static_cast<size_t>(cellCols[j]) * colStrideWords + chunkWordOff;
    k0 = _mm256_or_si256(k0, _mm256_load_si256(reinterpret_cast<const __m256i *>(cj)));
    k1 = _mm256_or_si256(k1, _mm256_load_si256(reinterpret_cast<const __m256i *>(cj + 4)));
  }
  __m256i r0 = _mm256_andnot_si256(k0, _mm256_load_si256(reinterpret_cast<const __m256i *>(src)));
  __m256i r1 = _mm256_andnot_si256(k1, _mm256_load_si256(reinterpret_cast<const __m256i *>(src + 4)));
  _mm256_store_si256(reinterpret_cast<__m256i *>(dst), r0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(dst + 4), r1);
  __m256i o = _mm256_or_si256(r0, r1);
  return _mm256_testz_si256(o, o) == 0;
}

__attribute__((target("avx2")))
inline bool cdChunkAvx2(uint64_t * actPtr, const uint64_t * colPtr,
                        const uint64_t * colBase, size_t colStrideWords,
                        const uint32_t * rids, size_t nr,
                        const uint32_t * rowOff, const uint16_t * rowLen,
                        const uint16_t * rowCols, unsigned int chunkWordOff,
                        uint64_t * killedOut, bool & stillActive) {
  __m256i a0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(actPtr));
  __m256i a1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(actPtr + 4));
  __m256i c0 = _mm256_andnot_si256(_mm256_load_si256(reinterpret_cast<const __m256i *>(colPtr)), a0);
  __m256i c1 = _mm256_andnot_si256(_mm256_load_si256(reinterpret_cast<const __m256i *>(colPtr + 4)), a1);
  __m256i co = _mm256_or_si256(c0, c1);
  if (_mm256_testz_si256(co, co))
    return false;
  for (size_t k = 0; k < nr; k++) {
    const uint32_t r = rids[k];
    const uint16_t * rc = rowCols + rowOff[r];
    const uint16_t len = rowLen[r];
    const uint64_t * p0 = colBase + static_cast<size_t>(rc[0]) * colStrideWords + chunkWordOff;
    __m256i k0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(p0));
    __m256i k1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(p0 + 4));
    for (uint16_t j = 1; j < len; j++) {
      const uint64_t * pj = colBase + static_cast<size_t>(rc[j]) * colStrideWords + chunkWordOff;
      k0 = _mm256_or_si256(k0, _mm256_load_si256(reinterpret_cast<const __m256i *>(pj)));
      k1 = _mm256_or_si256(k1, _mm256_load_si256(reinterpret_cast<const __m256i *>(pj + 4)));
    }
    c0 = _mm256_and_si256(c0, k0);
    c1 = _mm256_and_si256(c1, k1);
    co = _mm256_or_si256(c0, c1);
    if (_mm256_testz_si256(co, co))
      return false;
  }
  __m256i n0 = _mm256_andnot_si256(c0, a0);
  __m256i n1 = _mm256_andnot_si256(c1, a1);
  _mm256_store_si256(reinterpret_cast<__m256i *>(actPtr), n0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(actPtr + 4), n1);
  _mm256_store_si256(reinterpret_cast<__m256i *>(killedOut), c0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(killedOut + 4), c1);
  __m256i no = _mm256_or_si256(n0, n1);
  stillActive = (_mm256_testz_si256(no, no) == 0);
  return true;
}

__attribute__((target("avx512f")))
inline bool applyRowChunkAvx512(const uint64_t * src, const uint64_t * colBase,
                                size_t colStrideWords, const uint16_t * cellCols,
                                uint16_t len, unsigned int chunkWordOff, uint64_t * dst) {
  const uint64_t * c0 = colBase + static_cast<size_t>(cellCols[0]) * colStrideWords + chunkWordOff;
  __m512i k = _mm512_load_si512(reinterpret_cast<const void *>(c0));
  for (uint16_t j = 1; j < len; j++) {
    const uint64_t * cj = colBase + static_cast<size_t>(cellCols[j]) * colStrideWords + chunkWordOff;
    k = _mm512_or_si512(k, _mm512_load_si512(reinterpret_cast<const void *>(cj)));
  }
  __m512i r = _mm512_andnot_si512(k, _mm512_load_si512(reinterpret_cast<const void *>(src)));
  _mm512_store_si512(reinterpret_cast<void *>(dst), r);
  return _mm512_test_epi64_mask(r, r) != 0;
}

__attribute__((target("avx512f")))
inline bool cdChunkAvx512(uint64_t * actPtr, const uint64_t * colPtr,
                          const uint64_t * colBase, size_t colStrideWords,
                          const uint32_t * rids, size_t nr,
                          const uint32_t * rowOff, const uint16_t * rowLen,
                          const uint16_t * rowCols, unsigned int chunkWordOff,
                          uint64_t * killedOut, bool & stillActive) {
  __m512i act = _mm512_load_si512(reinterpret_cast<const void *>(actPtr));
  __m512i cand = _mm512_andnot_si512(_mm512_load_si512(reinterpret_cast<const void *>(colPtr)), act);
  if (_mm512_test_epi64_mask(cand, cand) == 0)
    return false;
  for (size_t k = 0; k < nr; k++) {
    const uint32_t r = rids[k];
    const uint16_t * rc = rowCols + rowOff[r];
    const uint16_t len = rowLen[r];
    const uint64_t * p0 = colBase + static_cast<size_t>(rc[0]) * colStrideWords + chunkWordOff;
    __m512i kill = _mm512_load_si512(reinterpret_cast<const void *>(p0));
    for (uint16_t j = 1; j < len; j++) {
      const uint64_t * pj = colBase + static_cast<size_t>(rc[j]) * colStrideWords + chunkWordOff;
      kill = _mm512_or_si512(kill, _mm512_load_si512(reinterpret_cast<const void *>(pj)));
    }
    cand = _mm512_and_si512(cand, kill);
    if (_mm512_test_epi64_mask(cand, cand) == 0)
      return false;
  }
  __m512i newAct = _mm512_andnot_si512(cand, act);
  _mm512_store_si512(reinterpret_cast<void *>(actPtr), newAct);
  _mm512_store_si512(reinterpret_cast<void *>(killedOut), cand);
  stillActive = (_mm512_test_epi64_mask(newAct, newAct) != 0);
  return true;
}

__attribute__((target("avx2")))
inline void chunkOrIntoAvx2(uint64_t * dst, const uint64_t * src) {
  __m256i d0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst));
  __m256i d1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst + 4));
  __m256i s0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(src));
  __m256i s1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(src + 4));
  _mm256_store_si256(reinterpret_cast<__m256i *>(dst), _mm256_or_si256(d0, s0));
  _mm256_store_si256(reinterpret_cast<__m256i *>(dst + 4), _mm256_or_si256(d1, s1));
}

__attribute__((target("avx2")))
inline bool chunkAndIntoAvx2(uint64_t * dst, const uint64_t * src) {
  __m256i d0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst));
  __m256i d1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst + 4));
  __m256i s0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(src));
  __m256i s1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(src + 4));
  __m256i r0 = _mm256_and_si256(d0, s0);
  __m256i r1 = _mm256_and_si256(d1, s1);
  _mm256_store_si256(reinterpret_cast<__m256i *>(dst), r0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(dst + 4), r1);
  __m256i o = _mm256_or_si256(r0, r1);
  return _mm256_testz_si256(o, o) == 0;
}

__attribute__((target("avx2")))
inline bool chunkTestOverlapAvx2(const uint64_t * a, const uint64_t * b) {
  __m256i a0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(a));
  __m256i a1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(a + 4));
  __m256i b0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(b));
  __m256i b1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(b + 4));
  __m256i o = _mm256_or_si256(_mm256_and_si256(a0, b0), _mm256_and_si256(a1, b1));
  return _mm256_testz_si256(o, o) == 0;
}

__attribute__((target("avx512f")))
inline void chunkOrIntoAvx512(uint64_t * dst, const uint64_t * src) {
  __m512i d = _mm512_load_si512(reinterpret_cast<const void *>(dst));
  __m512i s = _mm512_load_si512(reinterpret_cast<const void *>(src));
  _mm512_store_si512(reinterpret_cast<void *>(dst), _mm512_or_si512(d, s));
}

__attribute__((target("avx512f")))
inline bool chunkTestOverlapAvx512(const uint64_t * a, const uint64_t * b) {
  __m512i va = _mm512_load_si512(reinterpret_cast<const void *>(a));
  __m512i vb = _mm512_load_si512(reinterpret_cast<const void *>(b));
  return _mm512_test_epi64_mask(va, vb) != 0;
}

__attribute__((target("avx2")))
inline uint8_t chunkAndMaskAvx2(const uint64_t * a, const uint64_t * b, uint64_t * out) {
  __m256i r0 = _mm256_and_si256(
    _mm256_load_si256(reinterpret_cast<const __m256i *>(a)),
    _mm256_load_si256(reinterpret_cast<const __m256i *>(b)));
  __m256i r1 = _mm256_and_si256(
    _mm256_load_si256(reinterpret_cast<const __m256i *>(a + 4)),
    _mm256_load_si256(reinterpret_cast<const __m256i *>(b + 4)));
  __m256i r01 = _mm256_or_si256(r0, r1);
  if (_mm256_testz_si256(r01, r01))
    return 0;
  _mm256_store_si256(reinterpret_cast<__m256i *>(out), r0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(out + 4), r1);
  const __m256i z = _mm256_setzero_si256();
  const uint32_t m0 = (~static_cast<uint32_t>(
    _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(r0, z))))) & 0xFu;
  const uint32_t m1 = (~static_cast<uint32_t>(
    _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(r1, z))))) & 0xFu;
  return static_cast<uint8_t>(m0 | (m1 << 4));
}

__attribute__((target("avx2")))
inline unsigned int countColAvx2(
    const uint64_t * activeW, const uint64_t * colW, uint32_t vm) {
  const __m256i lowMask = _mm256_set1_epi8(0x0F);
  const __m256i lut = _mm256_setr_epi8(
    0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4,
    0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4);
  const __m256i zero = _mm256_setzero_si256();
  __m256i total = zero;
  __m256i acc = zero;
  unsigned int pending = 0;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const unsigned int off = vi * 8;
    __m256i x0 = _mm256_and_si256(
      _mm256_load_si256(reinterpret_cast<const __m256i *>(activeW + off)),
      _mm256_load_si256(reinterpret_cast<const __m256i *>(colW + off)));
    __m256i x1 = _mm256_and_si256(
      _mm256_load_si256(reinterpret_cast<const __m256i *>(activeW + off + 4)),
      _mm256_load_si256(reinterpret_cast<const __m256i *>(colW + off + 4)));
    __m256i p0 = _mm256_add_epi8(
      _mm256_shuffle_epi8(lut, _mm256_and_si256(x0, lowMask)),
      _mm256_shuffle_epi8(lut, _mm256_and_si256(_mm256_srli_epi16(x0, 4), lowMask)));
    __m256i p1 = _mm256_add_epi8(
      _mm256_shuffle_epi8(lut, _mm256_and_si256(x1, lowMask)),
      _mm256_shuffle_epi8(lut, _mm256_and_si256(_mm256_srli_epi16(x1, 4), lowMask)));
    acc = _mm256_add_epi8(acc, _mm256_add_epi8(p0, p1));
    if (++pending == 15u) {
      total = _mm256_add_epi64(total, _mm256_sad_epu8(acc, zero));
      acc = zero;
      pending = 0;
    }
  }
  if (pending != 0)
    total = _mm256_add_epi64(total, _mm256_sad_epu8(acc, zero));
  const __m128i lo = _mm256_castsi256_si128(total);
  const __m128i hi = _mm256_extracti128_si256(total, 1);
  const __m128i sum2 = _mm_add_epi64(lo, hi);
  const __m128i sum1 = _mm_add_epi64(sum2, _mm_unpackhi_epi64(sum2, sum2));
  return static_cast<unsigned int>(_mm_cvtsi128_si64(sum1));
}

__attribute__((target("avx512f")))
inline uint8_t chunkAndMaskAvx512(const uint64_t * a, const uint64_t * b, uint64_t * out) {
  __m512i va = _mm512_load_si512(reinterpret_cast<const void *>(a));
  __m512i vb = _mm512_load_si512(reinterpret_cast<const void *>(b));
  __m512i r = _mm512_and_si512(va, vb);
  uint8_t m = static_cast<uint8_t>(_mm512_test_epi64_mask(r, r));
  if (m != 0)
    _mm512_store_si512(reinterpret_cast<void *>(out), r);
  return m;
}

__attribute__((target("popcnt")))
inline unsigned int popcntWordsPopcnt(const uint64_t * w, unsigned int nWords) {
  unsigned int cnt = 0;
  for (unsigned int i = 0; i < nWords; i++)
    cnt += static_cast<unsigned int>(__builtin_popcountll(w[i]));
  return cnt;
}

__attribute__((target("popcnt")))
inline unsigned int countColPopcnt(
    const uint64_t * activeW, const uint64_t * colW, uint32_t vm, unsigned int limit) {
  unsigned int cnt = 0;
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    const uint64_t * a = activeW + vi * 8;
    const uint64_t * b = colW + vi * 8;
    for (int i = 0; i < 8; i++)
      cnt += static_cast<unsigned int>(__builtin_popcountll(a[i] & b[i]));
    if (cnt >= limit)
      return cnt;
  }
  return cnt;
}

__attribute__((target("avx512f,avx512vpopcntdq")))
inline unsigned int countColAvx512Vpopcnt(
    const uint64_t * activeW, const uint64_t * colW, uint32_t vm) {
  __m512i acc = _mm512_setzero_si512();
  while (vm != 0) {
    const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
    vm &= vm - 1;
    __m512i va = _mm512_load_si512(reinterpret_cast<const void *>(activeW + vi * 8));
    __m512i vb = _mm512_load_si512(reinterpret_cast<const void *>(colW + vi * 8));
    acc = _mm512_add_epi64(acc, _mm512_popcnt_epi64(_mm512_and_si512(va, vb)));
  }
  return static_cast<unsigned int>(_mm512_reduce_add_epi64(acc));
}

#endif // BT_TRANSPOSED_X86_SIMD

template <unsigned int MaxVecs>
class TransposedBitCover final : public ISimdHuangCover {
public:
  static constexpr unsigned int kTierMaxRows = MaxVecs * 512;
  using Bits = RowBits<MaxVecs>;

  TransposedBitCover(unsigned int num_columns_, unsigned int num_shapes_,
                     const solverSettings_t & settings)
    : numColumns(num_columns_), numShapes(num_shapes_),
      colWords((num_columns_ + 63) / 64),
      useCD(settings.constructiveDisjunction),
      donate(settings.donate),
      donateEvery(settings.donateEvery),
      fanout(settings.splitFanout)
  {
    if (num_columns_ == 0 || num_columns_ > kMaxColumns)
      bt_te("TransposedBitCover: column count out of range");

    kernel = KernelKind::Scalar;
#if BT_TRANSPOSED_X86_SIMD
    if (settings.avx512()) {
      kernel = KernelKind::AVX512;
      hasVpopcntdq = __builtin_cpu_supports("avx512vpopcntdq");
      hasPopcnt = __builtin_cpu_supports("popcnt");
    } else if (settings.avx2()) {
      kernel = KernelKind::AVX2;
      hasPopcnt = __builtin_cpu_supports("popcnt");
    }
#endif
    colDeclared.assign(numColumns, false);
    colRequired.assign(numColumns, false);
  }

  void setColumnBounds(unsigned int col, unsigned int min_w, unsigned int max_w,
                       bool /*is_voxel*/, bool /*is_shape*/, bool is_range, bool is_hole) override {
    if (col == 0 || col > numColumns)
      bt_te("TransposedBitCover::setColumnBounds: column out of range");
    if (is_hole)
      bt_te("TransposedBitCover::setColumnBounds: hole columns not supported");
    if (is_range) {
      if (!rowNodeId.empty())
        bt_te("TransposedBitCover::setColumnBounds: range column declared after rows");
      if (hasRange && rangeCol != col)
        bt_te("TransposedBitCover::setColumnBounds: a second range column");
      hasRange = true;
      rangeCol = col;
      rangeMin = min_w;
      rangeMax = max_w;
      colDeclared[col - 1] = true;
      return;
    }
    if (max_w != 1 || min_w > 1)
      bt_te("TransposedBitCover::setColumnBounds: non-0/1 column bounds not supported");
    colDeclared[col - 1] = true;
    colRequired[col - 1] = (min_w == 1);
  }

  void setHoles(unsigned int /*h*/) override {
    /* Hole columns are rejected in setColumnBounds(); assembler_1_c passes
     * holes = UINT_MAX when there are no variable voxels at all. */
  }

  uint32_t addRow(unsigned int node_id, unsigned int /*shape_id*/, unsigned int /*shape_col*/,
                  unsigned int /*shape_row_idx*/, unsigned int range_weight,
                  const std::vector<unsigned int> & cols,
                  const std::vector<unsigned int> & weights) override {
    if (weights.size() != cols.size())
      bt_te("TransposedBitCover::addRow: weights and columns differ in number");
    if (rowNodeId.size() >= kTierMaxRows)
      bt_te("TransposedBitCover::addRow: row count exceeds tier capacity");

    const uint32_t r = static_cast<uint32_t>(rowNodeId.size());
    const uint32_t off = static_cast<uint32_t>(rowCellCols.size());
    uint32_t len = 0;

    for (size_t i = 0; i < cols.size(); i++) {
      const unsigned int c = cols[i];
      if (c == 0 || c > numColumns)
        bt_te("TransposedBitCover::addRow: column out of range");
      if (hasRange && c == rangeCol)
        continue;
      if (weights[i] != 1)
        bt_te("TransposedBitCover::addRow: weight other than 1 outside range column");
      rowCellCols.push_back(static_cast<uint16_t>(c - 1));
      len++;
    }
    if (len == 0)
      bt_te("TransposedBitCover::addRow: row without columns");

    rowCellOff.push_back(off);
    rowCellLen.push_back(static_cast<uint16_t>(len));
    rowNodeId.push_back(node_id);
    rowRangeWeight.push_back(hasRange ? range_weight : 0u);
    registerNodeAlias(node_id, r);
    return r;
  }

  void registerNodeAlias(unsigned int node_id, uint32_t row_idx) override {
    if (node_id >= nodeToRow.size())
      nodeToRow.resize(static_cast<size_t>(node_id) + 1, NONE);
    nodeToRow[node_id] = row_idx;
  }

  void solve(SolutionCallback callback, std::stop_token stop,
             std::atomic<uint64_t> & iterations) const override {
    solveSubtree({}, {}, std::move(callback), stop, iterations);
  }

  void solveSubtree(const std::vector<unsigned int> & prefix_node_ids,
                    const std::vector<unsigned int> & hidden_node_ids,
                    SolutionCallback callback, std::stop_token stop,
                    std::atomic<uint64_t> & iterations) const override {
    build();
    HuangSeed seed;
    for (unsigned int n : hidden_node_ids) {
      seed.prefix.push_back(n);
      seed.pivotShape.push_back(STEP_DISCARD);
    }
    for (unsigned int n : prefix_node_ids) {
      seed.prefix.push_back(n);
      seed.pivotShape.push_back(STEP_SELECT);
    }
    State st;
    const Replay rep = replay(seed, st);
    if (rep == REPLAY_INVALID)
      bt_te("TransposedBitCover::solveSubtree: rows do not fit together");
    if (rep == REPLAY_DEAD)
      return;
    ConsumeCallback cb = [&](const std::vector<unsigned int> & s, bool & consumed) {
      consumed = true;
      return callback(s);
    };
    SharedUnsatTT sharedTT;
    sharedTT.configure(colWords, true, 16u, 8u);
    WorkerTT wtt{&sharedTT, 0, 0, 0, sharedTT.allowed};
    run(st, cb, stop, iterations, nullptr, nullptr, &wtt);
  }

  using ISimdHuangCover::parallelSolve;
  void parallelSolve(unsigned int num_workers, ConsumeCallback callback,
                     std::stop_source & runStop,
                     std::atomic<unsigned long> & iterations,
                     std::atomic<size_t> & total_tasks,
                     std::atomic<size_t> & completed_tasks,
                     ThreadBudget * budget = nullptr,
                     const std::vector<HuangSeed> * resume_seeds = nullptr,
                     std::vector<HuangSeed> * salvaged_seeds = nullptr,
                     std::atomic<unsigned long> * donations = nullptr) const override {
    build();
    std::stop_token stop = runStop.get_token();

    std::vector<HuangSeed> tasks;
    const bool resumed = resume_seeds != nullptr && !resume_seeds->empty();
    if (resumed) {
      tasks = *resume_seeds;
    } else {
      tasks = generateTasks(num_workers > 1 ? std::max<size_t>(32, num_workers * 8) : 1);
      completed_tasks.store(0, std::memory_order_relaxed);
      total_tasks.store(tasks.size() * TaskUnits::kWhole, std::memory_order_release);
    }

    if (tasks.empty())
      return;

    if (stop.stop_requested()) {
      if (salvaged_seeds != nullptr)
        for (auto & t : tasks)
          salvaged_seeds->push_back(std::move(t));
      return;
    }

    AssemblyTaskPool<HuangSeed> pool;
    pool.seed(std::move(tasks));
    pool.setBudget(budget);

    std::stop_callback wakeParkedOnStop(stop, [&] {
      pool.notify();
      if (budget != nullptr)
        budget->notify();
    });

    std::exception_ptr worker_exception = nullptr;
    std::mutex exception_mutex;
    std::mutex salvage_mutex;

    SharedUnsatTT sharedTT;
    sharedTT.configure(colWords, true, 16u, 8u);

    auto worker_fn = [&](std::stop_token st, unsigned int workerIdx) {
      std::atomic<double> * slot = progressSlots != nullptr ? progressSlots->slot(workerIdx) : nullptr;
      WorkerTT wtt{&sharedTT, 0, 0, 0, sharedTT.allowed};
      try {
        State state;
        HuangSeed t;
        while (pool.pop_task(t, stop, st)) {
          try {
            const Replay rep = replay(t, state);
            if (rep == REPLAY_INVALID)
              bt_te("TransposedBitCover::parallelSolve: seed does not replay");
            size_t units = t.units;
            Donor donor{&pool, &units, donateEvery > 0 ? donateEvery : 256, donateEvery > 0,
                        donations, 0, &total_tasks, t.units};
            donor.nextPoll = donor.interval;
            const Published published{slot, &units, t.units};
            std::atomic<uint64_t> taskIter{0};
            const bool done = (rep == REPLAY_DEAD) ||
                              run(state, callback, stop, taskIter, donate ? &donor : nullptr,
                                  slot != nullptr ? &published : nullptr, &wtt);
            iterations.fetch_add(taskIter.load(std::memory_order_relaxed), std::memory_order_relaxed);
            const double reached = slot != nullptr ? slot->exchange(0.0, std::memory_order_relaxed) : 0.0;
            if (done) {
              completed_tasks.fetch_add(units, std::memory_order_release);
            } else if (salvaged_seeds != nullptr) {
              std::vector<HuangSeed> remSeeds;
              salvageState(state, remSeeds);
              if (!remSeeds.empty()) {
                const size_t counted = unitsDoneAtStop(reached, units, remSeeds.size());
                completed_tasks.fetch_add(counted, std::memory_order_release);
                const size_t remUnits = units - counted;
                const size_t baseU = remUnits / remSeeds.size();
                size_t extraU = remUnits % remSeeds.size();
                for (auto & rs : remSeeds) {
                  rs.units = baseU + (extraU > 0 ? 1 : 0);
                  if (extraU > 0) extraU--;
                }
                std::lock_guard<std::mutex> lock(salvage_mutex);
                for (auto & rs : remSeeds)
                  salvaged_seeds->push_back(std::move(rs));
              } else {
                completed_tasks.fetch_add(units, std::memory_order_release);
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
    threads.reserve(num_workers > 0 ? num_workers - 1 : 0);
    for (unsigned int i = 1; i < num_workers; i++)
      threads.emplace_back([&worker_fn, i](std::stop_token st) { worker_fn(st, i); });

    worker_fn({}, 0);

    for (auto & th : threads)
      if (th.joinable())
        th.join();

    if (worker_exception)
      std::rethrow_exception(worker_exception);

    if (salvaged_seeds != nullptr)
      for (auto & t : pool.drain())
        salvaged_seeds->push_back(std::move(t));
  }

  bool seedReplays(const HuangSeed & seed) const override {
    build();
    State st;
    return replay(seed, st) != REPLAY_INVALID;
  }

  unsigned int getNumRows() const override { return static_cast<unsigned int>(rowNodeId.size()); }
  unsigned int getNumColumns() const override { return numColumns; }
  unsigned int getNumShapes() const override { return numShapes; }

  const char * activeKernel() const override {
    switch (kernel) {
      case KernelKind::AVX512: return "avx512";
      case KernelKind::AVX2:   return "avx2";
      case KernelKind::Scalar: return "scalar";
    }
    return "scalar";
  }

private:
  unsigned int numColumns = 0;
  unsigned int numShapes = 0;
  unsigned int colWords = 0;
  KernelKind kernel = KernelKind::Scalar;
#if BT_TRANSPOSED_X86_SIMD
  bool hasVpopcntdq = false;
  bool hasPopcnt = false;
#endif
  bool useCD = true;
  bool donate = true;
  unsigned long donateEvery = 0;
  unsigned int fanout = SplitFanout::kDefault;

  bool hasRange = false;
  unsigned int rangeCol = 0;
  unsigned int rangeMin = 0;
  unsigned int rangeMax = 0;

  std::vector<bool> colDeclared;
  std::vector<bool> colRequired;
  std::vector<uint16_t> rowCellCols;
  std::vector<uint32_t> rowCellOff;
  std::vector<uint16_t> rowCellLen;
  std::vector<unsigned int> rowNodeId;
  std::vector<unsigned int> rowRangeWeight;
  std::vector<uint32_t> nodeToRow;

  /* Read-only data populated once in build(). */
  static constexpr uint64_t kMaxRowKillBytes = uint64_t(16) << 20;
  mutable std::once_flag builtOnce;
  mutable uint32_t nRows = 0;
  mutable unsigned int nVec = 0;
  mutable size_t vecStrideWords = 0;        // nVec * 8 (64-byte aligned per column/row)
  mutable unsigned int totalReqCols = 0;
  mutable unsigned int avgRowLen = 0;
  mutable unsigned int minOpenForTT = 0;
  mutable bool allColsRequired = true;
  mutable ColMask initReqCols;
  mutable std::array<uint64_t, 4> initAllCols4 = {};
  mutable Bits initActive;
  mutable uint32_t initActMask = 0;
  mutable AlignedU64Buf colBitsBuf;         // [c0 * vecStrideWords]: rows covering col c0
  mutable AlignedU64Buf rowKillBuf;         // [r  * vecStrideWords]: union of colBits for row r (optional)
  mutable std::vector<uint32_t> rowKillVecMask; // [r]: non-zero 512-bit chunk bitmask of rowKill[r]
  mutable std::vector<uint32_t> colVecMask; // [c0]: non-zero 512-bit chunk bitmask of col c0
  mutable std::vector<ColMask> rowReqMask;  // [r]: required columns covered by row r
  mutable std::vector<ColMask> rowAllMask;  // [r]: all non-range columns covered by row r

  inline const uint64_t * colWordsPtr(unsigned int c0) const {
    return colBitsBuf.data() + static_cast<size_t>(c0) * vecStrideWords;
  }
  inline uint64_t * colWordsMut(unsigned int c0) const {
    return colBitsBuf.data() + static_cast<size_t>(c0) * vecStrideWords;
  }
  inline const uint64_t * rowKillPtr(uint32_t r) const {
    return rowKillBuf.data() + static_cast<size_t>(r) * vecStrideWords;
  }
  inline uint64_t * rowKillMut(uint32_t r) const {
    return rowKillBuf.data() + static_cast<size_t>(r) * vecStrideWords;
  }

  void build() const {
    std::call_once(builtOnce, [this] {
      nRows = static_cast<uint32_t>(rowNodeId.size());
      nVec = (nRows + 511u) / 512u;
      vecStrideWords = static_cast<size_t>(nVec) * 8u;
      avgRowLen = nRows > 0 ? static_cast<unsigned int>(rowCellCols.size() / nRows) : 0u;
      minOpenForTT = std::max(12u, avgRowLen * 2u);
      initReqCols.clear(colWords);
      initAllCols4.fill(0);
      allColsRequired = true;
      totalReqCols = 0;
      for (unsigned int c0 = 0; c0 < numColumns; c0++) {
        if (hasRange && c0 + 1 == rangeCol)
          continue;
        if (colDeclared[c0]) {
          if (c0 < 256u)
            initAllCols4[c0 >> 6] |= (uint64_t(1) << (c0 & 63));
          if (colRequired[c0]) {
            initReqCols.set(c0);
            totalReqCols++;
          } else {
            allColsRequired = false;
          }
        }
      }

      if (nVec > 0)
        colBitsBuf.allocateZero(static_cast<size_t>(numColumns) * vecStrideWords);

      rowReqMask.resize(nRows);
      rowAllMask.resize(nRows);
      for (uint32_t r = 0; r < nRows; r++) {
        rowReqMask[r].clear(colWords);
        rowAllMask[r].clear(colWords);
        const uint32_t off = rowCellOff[r];
        const uint16_t len = rowCellLen[r];
        for (uint16_t j = 0; j < len; j++) {
          const unsigned int c0 = rowCellCols[off + j];
          if (!colDeclared[c0])
            bt_te("TransposedBitCover: row in undeclared column");
          colWordsMut(c0)[r >> 6] |= (uint64_t(1) << (r & 63));
          rowAllMask[r].set(c0);
          if (colRequired[c0])
            rowReqMask[r].set(c0);
        }
      }

      colVecMask.assign(numColumns, 0);
      if (nVec > 0) {
        for (unsigned int c0 = 0; c0 < numColumns; c0++) {
          const uint64_t * cw = colWordsPtr(c0);
          for (unsigned int vi = 0; vi < nVec; vi++) {
            if (chunkNonZeroScalar(cw + vi * 8))
              colVecMask[c0] |= (uint32_t(1) << vi);
          }
        }
      }

      rowKillVecMask.assign(nRows, 0);
      for (uint32_t r = 0; r < nRows; r++) {
        uint32_t m = 0;
        const uint32_t off = rowCellOff[r];
        const uint16_t len = rowCellLen[r];
        for (uint16_t j = 0; j < len; j++)
          m |= colVecMask[rowCellCols[off + j]];
        rowKillVecMask[r] = m;
      }

      const uint64_t killBytes = static_cast<uint64_t>(nRows) * vecStrideWords * sizeof(uint64_t);
      if (nRows > 0 && nVec > 0 && killBytes <= kMaxRowKillBytes) {
        rowKillBuf.allocateZero(static_cast<size_t>(nRows) * vecStrideWords);
        for (uint32_t r = 0; r < nRows; r++) {
          uint64_t * rk = rowKillMut(r);
          const uint32_t off = rowCellOff[r];
          const uint16_t len = rowCellLen[r];
          std::memcpy(rk, colWordsPtr(rowCellCols[off]), vecStrideWords * sizeof(uint64_t));
          for (uint16_t j = 1; j < len; j++) {
            const uint64_t * cw = colWordsPtr(rowCellCols[off + j]);
            for (unsigned int vi = 0; vi < nVec; vi++) {
#if BT_TRANSPOSED_X86_SIMD
              if (kernel == KernelKind::AVX512)
                chunkOrIntoAvx512(rk + vi * 8, cw + vi * 8);
              else if (kernel == KernelKind::AVX2)
                chunkOrIntoAvx2(rk + vi * 8, cw + vi * 8);
              else
#endif
                chunkOrIntoScalar(rk + vi * 8, cw + vi * 8);
            }
          }
        }
      }

      initActive.clear(nVec);
      for (uint32_t r = 0; r < nRows; r++)
        initActive.setBit(r);
      initActMask = (nVec == 32) ? UINT32_MAX : ((uint32_t(1) << nVec) - 1u);
    });
  }

  /* --- Low-level bitset primitives dispatching to the selected ISA --- */

  inline uint32_t applyRow(const Bits & src, uint32_t srcMask, uint32_t r, Bits & dst) const {
    if (!rowKillBuf.empty()) {
      const uint64_t * rk = rowKillPtr(r);
#if BT_TRANSPOSED_X86_SIMD
      if (kernel == KernelKind::AVX512)
        return applyRowKillAvx512(src.w, srcMask, rk, dst.w);
      if (kernel == KernelKind::AVX2)
        return applyRowKillAvx2(src.w, srcMask, rk, dst.w);
#endif
      uint32_t vm = srcMask;
      uint32_t newMask = 0;
      while (vm != 0) {
        const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
        vm &= vm - 1;
        chunkAndNotScalar(&src.w[vi * 8], rk + vi * 8, &dst.w[vi * 8]);
        if (chunkNonZeroScalar(&dst.w[vi * 8]))
          newMask |= (uint32_t(1) << vi);
      }
      return newMask;
    }

    const uint32_t off = rowCellOff[r];
    const uint16_t len = rowCellLen[r];
    const uint16_t * cellCols = rowCellCols.data() + off;
    const uint64_t * colBase = colBitsBuf.data();
    const size_t colStride = vecStrideWords;
    uint32_t vm = srcMask;
    uint32_t newMask = 0;

#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512) {
      while (vm != 0) {
        const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
        vm &= vm - 1;
        if (applyRowChunkAvx512(&src.w[vi * 8], colBase, colStride, cellCols, len, vi * 8, &dst.w[vi * 8]))
          newMask |= (uint32_t(1) << vi);
      }
      return newMask;
    }
    if (kernel == KernelKind::AVX2) {
      while (vm != 0) {
        const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
        vm &= vm - 1;
        if (applyRowChunkAvx2(&src.w[vi * 8], colBase, colStride, cellCols, len, vi * 8, &dst.w[vi * 8]))
          newMask |= (uint32_t(1) << vi);
      }
      return newMask;
    }
#endif
    while (vm != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
      vm &= vm - 1;
      uint64_t kill[8];
      const uint64_t * firstCol = colWordsPtr(cellCols[0]) + vi * 8;
      std::memcpy(kill, firstCol, 64);
      for (uint16_t j = 1; j < len; j++)
        chunkOrIntoScalar(kill, colWordsPtr(cellCols[j]) + vi * 8);
      chunkAndNotScalar(&src.w[vi * 8], kill, &dst.w[vi * 8]);
      if (chunkNonZeroScalar(&dst.w[vi * 8]))
        newMask |= (uint32_t(1) << vi);
    }
    return newMask;
  }

  /* Fast check returning 0, 1 (with uniqueRow), or 2 (>= 2) without popcnt. */
  inline unsigned int countColCap2(const Bits & active, uint32_t actMask,
                                   unsigned int c0, uint32_t & uniqueRow) const {
    uint32_t vm = actMask & colVecMask[c0];
    if (vm == 0)
      return 0;
    const uint64_t * cb = colWordsPtr(c0);

#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512)
      return countColCap2Avx512(active.w, cb, vm, uniqueRow);
    if (kernel == KernelKind::AVX2)
      return countColCap2Avx2(active.w, cb, vm, uniqueRow);
#endif
    unsigned int found = 0;
    while (vm != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
      vm &= vm - 1;
      const uint64_t * aw = &active.w[vi * 8];
      const uint64_t * cw = cb + vi * 8;
      for (unsigned int k = 0; k < 8; k++) {
        const uint64_t x = aw[k] & cw[k];
        if (x == 0)
          continue;
        if (found != 0 || (x & (x - 1u)) != 0)
          return 2;
        uniqueRow = vi * 512u + k * 64u + static_cast<uint32_t>(std::countr_zero(x));
        found = 1;
      }
    }
    return found;
  }

  /* Count active rows in c0; when limit <= 2 dispatches to branchless countColCap2. */
  inline unsigned int countCol(const Bits & active, uint32_t actMask,
                               unsigned int c0, unsigned int limit, uint32_t & uniqueRow) const {
    if (limit <= 2)
      return countColCap2(active, actMask, c0, uniqueRow);
    uint32_t vm = actMask & colVecMask[c0];
    if (vm == 0)
      return 0;
    const uint64_t * cb = colWordsPtr(c0);
    unsigned int cnt = 0;

#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512 && hasVpopcntdq) {
      cnt = countColAvx512Vpopcnt(active.w, cb, vm);
    } else if (kernel == KernelKind::AVX2 || kernel == KernelKind::AVX512) {
      cnt = countColAvx2(active.w, cb, vm);
    } else if (hasPopcnt) {
      cnt = countColPopcnt(active.w, cb, vm, limit);
    } else
#endif
    {
      while (vm != 0) {
        const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
        vm &= vm - 1;
        cnt += chunkPopcntAndScalar(&active.w[vi * 8], cb + vi * 8);
        if (cnt >= limit)
          return cnt;
      }
    }
    if (cnt == 1) {
      uint32_t vm2 = actMask & colVecMask[c0];
      while (vm2 != 0) {
        const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm2));
        vm2 &= vm2 - 1;
        const uint64_t * aw = &active.w[vi * 8];
        const uint64_t * cw = cb + vi * 8;
        for (unsigned int k = 0; k < 8; k++) {
          const uint64_t x = aw[k] & cw[k];
          if (x != 0) {
            uniqueRow = vi * 512u + k * 64u + static_cast<uint32_t>(std::countr_zero(x));
            return 1;
          }
        }
      }
    }
    return cnt;
  }

  inline void extractColRows(const Bits & active, uint32_t actMask,
                             unsigned int c0, std::vector<uint32_t> & out) const {
    uint32_t vm = actMask & colVecMask[c0];
    const uint64_t * cb = colWordsPtr(c0);
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512 || kernel == KernelKind::AVX2) {
      alignas(64) uint64_t tmp[8];
      while (vm != 0) {
        const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
        vm &= vm - 1;
        uint8_t m = (kernel == KernelKind::AVX512)
                      ? chunkAndMaskAvx512(&active.w[vi * 8], cb + vi * 8, tmp)
                      : chunkAndMaskAvx2(&active.w[vi * 8], cb + vi * 8, tmp);
        if (m == 0)
          continue;
        const uint32_t base = vi * 512u;
        while (m != 0) {
          const unsigned int k = static_cast<unsigned int>(std::countr_zero(m));
          m = static_cast<uint8_t>(m & (m - 1u));
          uint64_t x = tmp[k];
          while (x != 0) {
            out.push_back(base + k * 64u + static_cast<uint32_t>(std::countr_zero(x)));
            x &= x - 1;
          }
        }
      }
      return;
    }
#endif
    while (vm != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
      vm &= vm - 1;
      const uint64_t * aw = &active.w[vi * 8];
      const uint64_t * cw = cb + vi * 8;
      const uint32_t base = vi * 512u;
      for (unsigned int k = 0; k < 8; k++) {
        uint64_t x = aw[k] & cw[k];
        while (x != 0) {
          out.push_back(base + k * 64u + static_cast<uint32_t>(std::countr_zero(x)));
          x &= x - 1;
        }
      }
    }
  }

  inline void computeRowKillChunk(uint32_t r, unsigned int vi, uint64_t * out) const {
    const uint32_t off = rowCellOff[r];
    const uint16_t len = rowCellLen[r];
    std::memcpy(out, colWordsPtr(rowCellCols[off]) + vi * 8, 64);
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512) {
      for (uint16_t j = 1; j < len; j++)
        chunkOrIntoAvx512(out, colWordsPtr(rowCellCols[off + j]) + vi * 8);
      return;
    }
    if (kernel == KernelKind::AVX2) {
      for (uint16_t j = 1; j < len; j++)
        chunkOrIntoAvx2(out, colWordsPtr(rowCellCols[off + j]) + vi * 8);
      return;
    }
#endif
    for (uint16_t j = 1; j < len; j++)
      chunkOrIntoScalar(out, colWordsPtr(rowCellCols[off + j]) + vi * 8);
  }

  inline bool testChunkOverlap(const uint64_t * a, const uint64_t * b) const {
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512)
      return chunkTestOverlapAvx512(a, b);
    if (kernel == KernelKind::AVX2)
      return chunkTestOverlapAvx2(a, b);
#endif
    return chunkTestOverlapScalar(a, b);
  }

  inline unsigned int openColCount(const ColMask & m) const {
#if BT_TRANSPOSED_X86_SIMD
    if (hasPopcnt)
      return popcntWordsPopcnt(m.w, colWords);
#endif
    return m.popcount(colWords);
  }

  /* Tiered Constructive Disjunction threshold based on fraction of required
   * columns still uncovered: strong at upper levels, off near leaves. Larger
   * pieces (avgRowLen >= 8) have higher per-row conflict overlap, so wider
   * candidate columns still yield productive cascades. */
  inline unsigned int cdMaxForOpen(unsigned int openCount) const {
    if (!useCD || totalReqCols == 0)
      return 0;
    const unsigned int pct = (openCount * 100u) / totalReqCols;
    if (avgRowLen >= 8u) {
      if (pct >= 68u) return 32u;
      if (pct >= 52u) return 16u;
      if (pct >= 42u) return 8u;
      return 0u;
    }
    if (pct >= 68u) return 24u;
    if (pct >= 52u) return 12u;
    if (pct >= 42u) return 6u;
    return 0u;
  }

  inline uint64_t hashState(const uint64_t * openKey, uint32_t rangeUsed) const {
    uint64_t h = uint64_t(rangeUsed) * 0x9e3779b97f4a7c15ull;
    for (unsigned int k = 0; k < colWords; k++) {
      uint64_t x = openKey[k] ^ (uint64_t(k + 1) * 0x517cc1b727220a95ull);
      x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
      x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
      h ^= x ^ (x >> 31);
      h *= 0x9e3779b97f4a7c15ull;
    }
    return h;
  }

  /* Shared lock-free (try-lock sharded) exact-key UNSAT Transposition Table.
   * Zero hash collision risk (verifies exact open column bitset + rangeUsed),
   * zero blocking (contended shards are skipped), 100% TSan-clean via
   * acquire/release flags, and lazily allocated only once a solve exceeds the
   * warmup node threshold. */
  struct SharedUnsatTT {
    static constexpr size_t kShards = 1024;
    static constexpr size_t kShardMask = kShards - 1u;
    struct alignas(64) ShardLock {
      std::atomic_flag flag = ATOMIC_FLAG_INIT;
    };
    struct Entry {
      uint64_t key[4] = {};
      uint32_t rangeUsed = 0;
      uint32_t cost = 0;
      bool valid = false;
    };

    size_t numSets = 0;
    size_t setMask = 0;
    unsigned int minCost = 8;
    bool allowed = false;
    std::atomic<bool> ready{false};
    std::once_flag allocOnce;
    std::unique_ptr<ShardLock[]> locks;
    std::vector<Entry> slots;

    void configure(unsigned int colWords_, bool en, size_t log2Sets, unsigned int mc) {
      allowed = en && (colWords_ <= 4u) && (log2Sets >= 10u && log2Sets <= 21u);
      numSets = allowed ? (size_t(1) << log2Sets) : 0u;
      setMask = numSets ? (numSets - 1u) : 0u;
      minCost = mc;
    }

    void ensureAllocated() {
      if (!allowed || ready.load(std::memory_order_acquire))
        return;
      std::call_once(allocOnce, [this] {
        locks = std::make_unique<ShardLock[]>(kShards);
        slots.assign(numSets * 2u, Entry{});
        ready.store(true, std::memory_order_release);
      });
    }

    inline uint32_t lookup(uint64_t h, const uint64_t * openKey, unsigned int nw, uint32_t rangeUsed) {
      if (!ready.load(std::memory_order_acquire))
        return 0u;
      const size_t setIdx = static_cast<size_t>(h) & setMask;
      ShardLock & lk = locks[setIdx & kShardMask];
      if (lk.flag.test_and_set(std::memory_order_acquire))
        return 0u;
      const size_t base = setIdx * 2u;
      uint32_t saved = 0u;
      for (size_t w = 0; w < 2u; w++) {
        const Entry & e = slots[base + w];
        if (!e.valid || e.rangeUsed != rangeUsed)
          continue;
        bool eq = true;
        for (unsigned int k = 0; k < nw; k++) {
          if (e.key[k] != openKey[k]) {
            eq = false;
            break;
          }
        }
        if (eq) {
          saved = e.cost;
          break;
        }
      }
      lk.flag.clear(std::memory_order_release);
      return saved;
    }

    inline void store(uint64_t h, const uint64_t * openKey, unsigned int nw,
                      uint32_t rangeUsed, uint32_t cost) {
      if (!ready.load(std::memory_order_acquire) || cost < minCost)
        return;
      const size_t setIdx = static_cast<size_t>(h) & setMask;
      ShardLock & lk = locks[setIdx & kShardMask];
      if (lk.flag.test_and_set(std::memory_order_acquire))
        return;
      const size_t base = setIdx * 2u;
      size_t victim = 0;
      if (!slots[base].valid) {
        victim = 0;
      } else if (!slots[base + 1].valid) {
        victim = 1;
      } else {
        victim = (slots[base].cost <= slots[base + 1].cost) ? 0u : 1u;
      }
      Entry & e = slots[base + victim];
      for (unsigned int k = 0; k < nw; k++)
        e.key[k] = openKey[k];
      e.rangeUsed = rangeUsed;
      e.cost = cost;
      e.valid = true;
      lk.flag.clear(std::memory_order_release);
    }
  };

  struct WorkerTT {
    SharedUnsatTT * shared = nullptr;
    uint64_t workerIter = 0;
    uint64_t probes = 0;
    uint64_t savedNodes = 0;
    bool active = true;

    inline void tickAlloc() {
      if (!active || shared == nullptr)
        return;
      if (++workerIter == 16384u)
        shared->ensureAllocated();
    }

    inline bool lookup(uint64_t h, const uint64_t * openKey, unsigned int nw, uint32_t rangeUsed) {
      if (!active || shared == nullptr || !shared->ready.load(std::memory_order_acquire))
        return false;
      probes++;
      const uint32_t saved = shared->lookup(h, openKey, nw, rangeUsed);
      if (saved != 0u)
        savedNodes += saved;
      // Adaptive self-disable: require >= 33% nominal cost-weighted savings
      // after warmup so low-duplicate puzzles (e.g. Hollow Pyramid) turn off TT
      // with near-zero overhead while high-duplicate packing puzzles (e.g. Lomino)
      // keep full pruning.
      if ((probes == 65536u || probes == 262144u) && savedNodes * 3u < probes)
        active = false;
      return saved != 0u;
    }
  };

  /* Fast pure MRV + Unit Propagation with tight-first column ordering. */
  inline bool propagateFast(Bits & active, uint32_t & actMask, ColMask & openReq,
                            uint64_t * openAll4,
                            ColMask & tightHint, uint32_t & rangeUsed,
                            std::vector<uint32_t> & sol,
                            unsigned int & bestC, unsigned int & minS) const {
    while (true) {
      if (openReq.empty(colWords)) {
        bestC = NONE;
        minS = 0;
        return !hasRange || (rangeUsed >= rangeMin && rangeUsed <= rangeMax);
      }
      bestC = NONE;
      minS = UINT32_MAX;
      ColMask newTight;
      newTight.clear(colWords);

      auto scanMask = [&](const ColMask & m) -> int {
        return m.forEachBreak(colWords, [&](unsigned int c0) -> int {
          uint32_t ur = NONE;
          const unsigned int curLim = minS;
          const unsigned int sz = countCol(active, actMask, c0, curLim, ur);
          if (sz == 0)
            return -1;
          if (sz == 1) {
            if (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax)
              return -1;
            actMask = applyRow(active, actMask, ur, active);
            openReq.andNotAssign(rowReqMask[ur], colWords);
            if (openAll4 != nullptr) {
              for (unsigned int k = 0; k < colWords; k++)
                openAll4[k] &= ~rowAllMask[ur].w[k];
            }
            tightHint.andAssign(openReq, colWords);
            rangeUsed += rowRangeWeight[ur];
            sol.push_back(ur);
            return 1;
          }
          if (sz < minS) {
            minS = sz;
            bestC = c0;
            if (sz <= 4u)
              newTight.set(c0);
          } else if (curLim > 2u && sz <= 4u) {
            newTight.set(c0);
          }
          return 0;
        });
      };

      ColMask first;
      first.setAnd(openReq, tightHint, colWords);
      int st = scanMask(first);
      if (st < 0) return false;
      if (st > 0) continue;
      ColMask rest;
      rest.setAndNot(openReq, first, colWords);
      st = scanMask(rest);
      if (st < 0) return false;
      if (st > 0) continue;

      tightHint.copyFrom(newTight, colWords);
      return true;
    }
  }

  inline bool areDiscardsDead(const std::vector<uint32_t> & rootDiscards,
                              const uint64_t * openKey) const {
    for (uint32_t r : rootDiscards) {
      bool fits = true;
      for (unsigned int k = 0; k < colWords; k++) {
        if ((rowAllMask[r].w[k] & ~openKey[k]) != 0) {
          fits = false;
          break;
        }
      }
      if (fits)
        return false;
    }
    return true;
  }

  /* Fast UP/dead-end flush followed by dirty-tracked Constructive Disjunction. */
  bool propagateCD(Bits & active, uint32_t & actMask, ColMask & openReq,
                   uint64_t * openAll4,
                   ColMask & tightHint, uint32_t & rangeUsed,
                   std::vector<uint32_t> & sol,
                   unsigned int & bestC, unsigned int & minS,
                   std::vector<uint32_t> & scratchRows,
                   WorkerTT * wtt = nullptr,
                   bool * storeSafe = nullptr,
                   bool * tainted = nullptr,
                   const std::vector<uint32_t> * rootDiscards = nullptr) const {
    uint64_t * trackAll = (!allColsRequired && colWords <= 4u && wtt != nullptr && wtt->active)
                              ? openAll4
                              : nullptr;
    auto refreshStoreSafe = [&]() {
      if (storeSafe != nullptr && !(*storeSafe) && tainted != nullptr && !(*tainted) &&
          rootDiscards != nullptr && colWords <= 4u && wtt != nullptr && wtt->active) {
        const uint64_t * keyPtr = allColsRequired ? openReq.w : openAll4;
        if (areDiscardsDead(*rootDiscards, keyPtr))
          *storeSafe = true;
      }
    };
    if (!propagateFast(active, actMask, openReq, trackAll, tightHint, rangeUsed, sol, bestC, minS))
      return false;
    if (openReq.empty(colWords))
      return true;
    refreshStoreSafe();
    const bool checkTT = (wtt != nullptr && wtt->active && wtt->shared != nullptr &&
                          wtt->shared->ready.load(std::memory_order_acquire));
    const unsigned int openCnt = (checkTT || useCD) ? openColCount(openReq) : 0u;
    if (checkTT && openCnt >= minOpenForTT) {
      const uint64_t * keyPtr = allColsRequired ? openReq.w : openAll4;
      if (wtt->lookup(hashState(keyPtr, rangeUsed), keyPtr, colWords, rangeUsed))
        return false;
    }
    if (!useCD)
      return true;
    unsigned int maxCD = cdMaxForOpen(openCnt);
    if (maxCD == 0 || minS > maxCD)
      return true;

    uint16_t colCnt[kMaxColumns];
    ColMask dirtyCount;
    dirtyCount.copyFrom(openReq, colWords);
    ColMask cdChecked;
    cdChecked.clear(colWords);

    uint16_t candC[kMaxColumns];
    uint16_t candSz[kMaxColumns];
    uint16_t order[kMaxColumns];

    while (true) {
      if (openReq.empty(colWords)) {
        bestC = NONE;
        minS = 0;
        return !hasRange || (rangeUsed >= rangeMin && rangeUsed <= rangeMax);
      }

      unsigned int curMin = UINT32_MAX;
      ColMask clean;
      clean.setAndNot(openReq, dirtyCount, colWords);
      clean.forEach(colWords, [&](unsigned int c0) {
        if (colCnt[c0] < curMin)
          curMin = colCnt[c0];
      });

      auto scanDirty = [&](const ColMask & m) -> int {
        return m.forEachBreak(colWords, [&](unsigned int c0) -> int {
          uint32_t ur = NONE;
          const unsigned int lim = std::max(curMin, maxCD + 1u);
          const unsigned int sz = countCol(active, actMask, c0, lim, ur);
          if (sz == 0)
            return -1;
          if (sz == 1) {
            if (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax)
              return -1;
            actMask = applyRow(active, actMask, ur, active);
            openReq.andNotAssign(rowReqMask[ur], colWords);
            if (trackAll != nullptr) {
              for (unsigned int k = 0; k < colWords; k++)
                trackAll[k] &= ~rowAllMask[ur].w[k];
            }
            tightHint.andAssign(openReq, colWords);
            rangeUsed += rowRangeWeight[ur];
            sol.push_back(ur);
            return 1;
          }
          colCnt[c0] = static_cast<uint16_t>(sz);
          if (sz < curMin)
            curMin = sz;
          return 0;
        });
      };

      ColMask dOpen;
      dOpen.setAnd(dirtyCount, openReq, colWords);
      dirtyCount.clear(colWords);
      ColMask first;
      first.setAnd(dOpen, tightHint, colWords);
      int st = scanDirty(first);
      if (st < 0) return false;
      if (st > 0) {
        if (!propagateFast(active, actMask, openReq, trackAll, tightHint, rangeUsed, sol, bestC, minS))
          return false;
        if (openReq.empty(colWords))
          return true;
        refreshStoreSafe();
        const unsigned int oc = openColCount(openReq);
        if (checkTT && wtt->active && oc >= minOpenForTT) {
          const uint64_t * keyPtr = allColsRequired ? openReq.w : openAll4;
          if (wtt->lookup(hashState(keyPtr, rangeUsed), keyPtr, colWords, rangeUsed))
            return false;
        }
        maxCD = cdMaxForOpen(oc);
        if (maxCD == 0 || minS > maxCD)
          return true;
        dirtyCount.copyFrom(openReq, colWords);
        cdChecked.clear(colWords);
        continue;
      }
      ColMask rest;
      rest.setAndNot(dOpen, first, colWords);
      st = scanDirty(rest);
      if (st < 0) return false;
      if (st > 0) {
        if (!propagateFast(active, actMask, openReq, trackAll, tightHint, rangeUsed, sol, bestC, minS))
          return false;
        if (openReq.empty(colWords))
          return true;
        refreshStoreSafe();
        const unsigned int oc = openColCount(openReq);
        if (checkTT && wtt->active && oc >= minOpenForTT) {
          const uint64_t * keyPtr = allColsRequired ? openReq.w : openAll4;
          if (wtt->lookup(hashState(keyPtr, rangeUsed), keyPtr, colWords, rangeUsed))
            return false;
        }
        maxCD = cdMaxForOpen(oc);
        if (maxCD == 0 || minS > maxCD)
          return true;
        dirtyCount.copyFrom(openReq, colWords);
        cdChecked.clear(colWords);
        continue;
      }

      bestC = NONE;
      minS = UINT32_MAX;
      ColMask newTight;
      newTight.clear(colWords);
      unsigned int nCand = 0;
      openReq.forEach(colWords, [&](unsigned int c0) {
        const unsigned int sz = colCnt[c0];
        if (sz < minS) {
          minS = sz;
          bestC = c0;
        }
        if (sz <= 4u)
          newTight.set(c0);
        if (sz <= maxCD && !cdChecked.test(c0)) {
          candC[nCand] = static_cast<uint16_t>(c0);
          candSz[nCand] = static_cast<uint16_t>(sz);
          nCand++;
        }
      });
      tightHint.copyFrom(newTight, colWords);

      if (nCand == 0)
        return true;

      for (unsigned int i = 0; i < nCand; i++)
        order[i] = static_cast<uint16_t>(i);
      std::sort(order, order + nCand,
                [&](uint16_t a, uint16_t b) { return candSz[a] < candSz[b]; });

      bool eliminatedAny = false;
      bool unitFired = false;
      Bits killedMask;
      uint32_t killedVecMask = 0;
      const uint64_t * rkPtrs[32];

      for (unsigned int oi = 0; oi < nCand; oi++) {
        const unsigned int c0 = candC[order[oi]];
        if (!openReq.test(c0))
          continue;

        uint32_t ovMask = killedVecMask & colVecMask[c0];
        if (ovMask != 0) {
          bool touched = false;
          const uint64_t * cb = colWordsPtr(c0);
          while (ovMask != 0) {
            const unsigned int vi = static_cast<unsigned int>(std::countr_zero(ovMask));
            ovMask &= ovMask - 1;
            if (testChunkOverlap(&killedMask.w[vi * 8], cb + vi * 8)) {
              touched = true;
              break;
            }
          }
          if (touched) {
            uint32_t ur = NONE;
            const unsigned int nsz = countCol(active, actMask, c0, std::max(minS, maxCD + 1u), ur);
            if (nsz == 0)
              return false;
            if (nsz == 1) {
              if (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax)
                return false;
              actMask = applyRow(active, actMask, ur, active);
              openReq.andNotAssign(rowReqMask[ur], colWords);
              if (trackAll != nullptr) {
                for (unsigned int k = 0; k < colWords; k++)
                  trackAll[k] &= ~rowAllMask[ur].w[k];
              }
              tightHint.andAssign(openReq, colWords);
              rangeUsed += rowRangeWeight[ur];
              sol.push_back(ur);
              unitFired = true;
              break;
            }
            colCnt[c0] = static_cast<uint16_t>(nsz);
            if (nsz > maxCD)
              continue;
          }
        }

        cdChecked.set(c0);
        scratchRows.clear();
        extractColRows(active, actMask, c0, scratchRows);
        const size_t nr = scratchRows.size();
        if (nr == 0)
          return false;
        if (nr == 1) {
          const uint32_t ur = scratchRows[0];
          if (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax)
            return false;
          actMask = applyRow(active, actMask, ur, active);
          openReq.andNotAssign(rowReqMask[ur], colWords);
          if (trackAll != nullptr) {
            for (unsigned int k = 0; k < colWords; k++)
              trackAll[k] &= ~rowAllMask[ur].w[k];
          }
          tightHint.andAssign(openReq, colWords);
          rangeUsed += rowRangeWeight[ur];
          sol.push_back(ur);
          unitFired = true;
          break;
        }
        if (nr > maxCD)
          continue;

        uint32_t cdMask = actMask;
        for (size_t k = 0; k < nr; k++)
          cdMask &= rowKillVecMask[scratchRows[k]];
        if (cdMask == 0)
          continue;

        const uint64_t * colC = colWordsPtr(c0);

        if (!rowKillBuf.empty() && nr <= 32) {
          for (size_t k = 0; k < nr; k++)
            rkPtrs[k] = rowKillPtr(scratchRows[k]);
          bool colHit = false;
#if BT_TRANSPOSED_X86_SIMD
          if (kernel == KernelKind::AVX512) {
            colHit = cdColKillAvx512(active.w, actMask, cdMask, colC, rkPtrs, nr,
                                     killedMask.w, killedVecMask);
          } else if (kernel == KernelKind::AVX2) {
            colHit = cdColKillAvx2(active.w, actMask, cdMask, colC, rkPtrs, nr,
                                   killedMask.w, killedVecMask);
          } else
#endif
          {
            uint32_t vm = cdMask;
            alignas(64) uint64_t cand[8];
            while (vm != 0) {
              const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
              vm &= vm - 1;
              uint64_t * actPtr = &active.w[vi * 8];
              chunkAndNotScalar(actPtr, colC + vi * 8, cand);
              if (!chunkNonZeroScalar(cand))
                continue;
              bool nonZero = true;
              for (size_t k = 0; k < nr; k++) {
                nonZero = chunkAndIntoScalar(cand, rkPtrs[k] + vi * 8);
                if (!nonZero)
                  break;
              }
              if (!nonZero)
                continue;
              chunkAndNotScalar(actPtr, cand, actPtr);
              if (!chunkNonZeroScalar(actPtr))
                actMask &= ~(uint32_t(1) << vi);
              if ((killedVecMask & (uint32_t(1) << vi)) == 0) {
                std::memcpy(&killedMask.w[vi * 8], cand, 64);
                killedVecMask |= (uint32_t(1) << vi);
              } else {
                chunkOrIntoScalar(&killedMask.w[vi * 8], cand);
              }
              colHit = true;
            }
          }
          if (colHit)
            eliminatedAny = true;
        } else {
          const uint64_t * colBase = colBitsBuf.data();
          const size_t colStride = vecStrideWords;
          uint32_t vm = cdMask;
          alignas(64) uint64_t cand[8];
          alignas(64) uint64_t kill[8];

          while (vm != 0) {
            const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
            vm &= vm - 1;
            uint64_t * actPtr = &active.w[vi * 8];
            const uint64_t * colPtr = colC + vi * 8;
            bool hit = false;
            bool stillActive = true;

#if BT_TRANSPOSED_X86_SIMD
            if (kernel == KernelKind::AVX512) {
              hit = cdChunkAvx512(actPtr, colPtr, colBase, colStride,
                                  scratchRows.data(), nr,
                                  rowCellOff.data(), rowCellLen.data(), rowCellCols.data(),
                                  vi * 8, cand, stillActive);
            } else if (kernel == KernelKind::AVX2) {
              hit = cdChunkAvx2(actPtr, colPtr, colBase, colStride,
                                scratchRows.data(), nr,
                                rowCellOff.data(), rowCellLen.data(), rowCellCols.data(),
                                vi * 8, cand, stillActive);
            } else
#endif
            {
              chunkAndNotScalar(actPtr, colPtr, cand);
              if (chunkNonZeroScalar(cand)) {
                bool nonZero = true;
                for (size_t k = 0; k < nr; k++) {
                  computeRowKillChunk(scratchRows[k], vi, kill);
                  nonZero = chunkAndIntoScalar(cand, kill);
                  if (!nonZero)
                    break;
                }
                if (nonZero) {
                  chunkAndNotScalar(actPtr, cand, actPtr);
                  stillActive = chunkNonZeroScalar(actPtr);
                  hit = true;
                }
              }
            }
            if (!hit)
              continue;
            if (!stillActive)
              actMask &= ~(uint32_t(1) << vi);

            if ((killedVecMask & (uint32_t(1) << vi)) == 0) {
              std::memcpy(&killedMask.w[vi * 8], cand, 64);
              killedVecMask |= (uint32_t(1) << vi);
            } else {
#if BT_TRANSPOSED_X86_SIMD
              if (kernel == KernelKind::AVX512)
                chunkOrIntoAvx512(&killedMask.w[vi * 8], cand);
              else if (kernel == KernelKind::AVX2)
                chunkOrIntoAvx2(&killedMask.w[vi * 8], cand);
              else
#endif
                chunkOrIntoScalar(&killedMask.w[vi * 8], cand);
            }
            eliminatedAny = true;
          }
        }
      }

      if (eliminatedAny && storeSafe != nullptr && !(*storeSafe) && tainted != nullptr)
        *tainted = true;

      if (unitFired) {
        if (!propagateFast(active, actMask, openReq, trackAll, tightHint, rangeUsed, sol, bestC, minS))
          return false;
        if (openReq.empty(colWords))
          return true;
        refreshStoreSafe();
        const unsigned int oc = openColCount(openReq);
        if (checkTT && wtt->active && oc >= minOpenForTT) {
          const uint64_t * keyPtr = allColsRequired ? openReq.w : openAll4;
          if (wtt->lookup(hashState(keyPtr, rangeUsed), keyPtr, colWords, rangeUsed))
            return false;
        }
        maxCD = cdMaxForOpen(oc);
        if (maxCD == 0 || minS > maxCD)
          return true;
        dirtyCount.copyFrom(openReq, colWords);
        cdChecked.clear(colWords);
        continue;
      }
      if (!eliminatedAny)
        return true;

      // Mark only columns whose rows overlap killedMask as dirty
      openReq.forEach(colWords, [&](unsigned int c0) {
        uint32_t vm = killedVecMask & colVecMask[c0];
        const uint64_t * cb = colWordsPtr(c0);
        while (vm != 0) {
          const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
          vm &= vm - 1;
          if (testChunkOverlap(&killedMask.w[vi * 8], cb + vi * 8)) {
            dirtyCount.set(c0);
            cdChecked.clr(c0);
            break;
          }
        }
      });
    }
  }

  /* --- Explicit-stack search state, seeds, donation and salvage --- */

  struct Frame {
    Bits active;
    uint32_t actMask = 0;
    ColMask openReq;
    ColMask tightHint;
    uint64_t openAll4[4] = {};
    uint32_t rangeUsed = 0;
    uint32_t rowStart = 0;
    uint32_t rowNext = 0;
    uint32_t rowEnd = 0;
    uint32_t rowOrigEnd = 0;
    uint32_t solMark = 0;     // sol.size() before frame's UP
    uint32_t upSolMark = 0;   // sol.size() after frame's UP (before branch choice)
    uint64_t startIter = 0;
    bool started = false;
    bool unconsumedLeaf = false;
    bool skipStore = false;  // true if a solution was found or a branch was donated in this subtree
    bool storeSafe = true;   // true once all rootDiscards are dead without prior tainted CD
    bool tainted = false;    // true if CD eliminated rows while rootDiscards were still alive
    double w = 0.0;
  };

  struct State {
    std::vector<Frame> frames;
    std::vector<uint32_t> frameRows;
    std::vector<uint32_t> sol;          // selected rows (root seed + UP + choices)
    std::vector<uint32_t> rootDiscards; // discarded rows from the task's starting seed
    std::vector<uint32_t> scratchRows;
    double done = 0.0;
    double given = 0.0;
  };

  struct Donor {
    AssemblyTaskPool<HuangSeed> * pool;
    size_t * units;
    unsigned long interval;
    bool forced;
    std::atomic<unsigned long> * count;
    uint64_t nextPoll;
    std::atomic<size_t> * total;
    size_t rootUnits;
  };

  struct Published {
    std::atomic<double> * slot;
    const size_t * units;
    size_t rootUnits;
  };

  enum Replay { REPLAY_OK, REPLAY_DEAD, REPLAY_INVALID };

  Replay replay(const HuangSeed & seed, State & st) const {
    if (!seed.pivotShape.empty() && seed.pivotShape.size() != seed.prefix.size())
      return REPLAY_INVALID;
    if (seed.restSkip != 0)
      return REPLAY_INVALID;

    st.frames.clear();
    if (st.frames.capacity() < numColumns + 8)
      st.frames.reserve(numColumns + 8);
    st.frameRows.clear();
    st.sol.clear();
    st.rootDiscards.clear();
    st.done = 0.0;
    st.given = 0.0;

    st.frames.emplace_back();
    Frame & root = st.frames.back();
    root.active.copyFrom(initActive, nVec);
    root.actMask = initActMask;
    root.openReq.copyFrom(initReqCols, colWords);
    for (unsigned int k = 0; k < 4; k++)
      root.openAll4[k] = initAllCols4[k];
    root.tightHint.clear(colWords);
    root.rangeUsed = 0;
    root.started = false;
    root.unconsumedLeaf = false;
    root.w = 1.0;

    // Track columns already covered by STEP_SELECT so conflicting selects are REPLAY_INVALID
    ColMask coveredCols;
    coveredCols.clear(colWords);

    for (size_t i = 0; i < seed.prefix.size(); i++) {
      const unsigned int nid = seed.prefix[i];
      if (nid >= nodeToRow.size())
        return REPLAY_INVALID;
      const uint32_t r = nodeToRow[nid];
      if (r == NONE || r >= nRows)
        return REPLAY_INVALID;
      const uint8_t kind = seed.pivotShape.empty() ? STEP_SELECT : seed.pivotShape[i];
      if (kind == STEP_DISCARD) {
        if (root.active.testBit(r)) {
          root.active.clrBit(r);
          const unsigned int vi = r >> 9;
          if (!chunkNonZeroScalar(&root.active.w[vi * 8]))
            root.actMask &= ~(uint32_t(1) << vi);
        }
        st.rootDiscards.push_back(r);
      } else if (kind == STEP_SELECT) {
        if (!root.active.testBit(r))
          return REPLAY_INVALID;
        if (!coveredCols.bitAnd(rowAllMask[r], colWords).empty(colWords))
          return REPLAY_INVALID;
        if (hasRange && root.rangeUsed + rowRangeWeight[r] > rangeMax)
          return REPLAY_DEAD;
        coveredCols.orAssign(rowAllMask[r], colWords);
        root.actMask = applyRow(root.active, root.actMask, r, root.active);
        root.openReq.andNotAssign(rowReqMask[r], colWords);
        if (colWords <= 4u) {
          for (unsigned int k = 0; k < colWords; k++)
            root.openAll4[k] &= ~rowAllMask[r].w[k];
        }
        root.rangeUsed += rowRangeWeight[r];
        st.sol.push_back(r);
      } else {
        return REPLAY_INVALID;
      }
    }

    root.solMark = static_cast<uint32_t>(st.sol.size());
    root.upSolMark = root.solMark;
    return REPLAY_OK;
  }

  HuangSeed makeSelectSeed(const State & st, uint32_t upSolMark, uint32_t extraRow) const {
    HuangSeed seed;
    seed.prefix.reserve(st.rootDiscards.size() + upSolMark + (extraRow != NONE ? 1u : 0u));
    seed.pivotShape.reserve(seed.prefix.capacity());
    for (uint32_t d : st.rootDiscards) {
      seed.prefix.push_back(rowNodeId[d]);
      seed.pivotShape.push_back(STEP_DISCARD);
    }
    for (uint32_t i = 0; i < upSolMark; i++) {
      seed.prefix.push_back(rowNodeId[st.sol[i]]);
      seed.pivotShape.push_back(STEP_SELECT);
    }
    if (extraRow != NONE) {
      seed.prefix.push_back(rowNodeId[extraRow]);
      seed.pivotShape.push_back(STEP_SELECT);
    }
    return seed;
  }

  void donateFrame(State & st, Donor & donor) const {
    for (size_t k = 0; k < st.frames.size(); k++) {
      Frame & f = st.frames[k];
      if (!f.started || f.rowNext >= f.rowEnd)
        continue;
      if (!donor.forced && !donor.pool->claim_work())
        return;

      const uint32_t rem = f.rowEnd - f.rowNext;
      const double share = f.w / static_cast<double>(rem);
      f.w -= share;
      st.given += share;

      if (*donor.units < 2) {
        donor.total->fetch_add(1, std::memory_order_relaxed);
        ++(*donor.units);
      }
      const size_t units = TaskUnits::give(*donor.units, donor.rootUnits, share);
      *donor.units -= units;

      const uint32_t donatedRow = st.frameRows[--f.rowEnd];
      for (size_t j = 0; j <= k; j++)
        st.frames[j].skipStore = true;
      HuangSeed seed = makeSelectSeed(st, f.upSolMark, donatedRow);
      seed.units = units;

      if (donor.count != nullptr)
        donor.count->fetch_add(1, std::memory_order_relaxed);
      std::vector<HuangSeed> one;
      one.push_back(std::move(seed));
      donor.pool->push_tasks(std::move(one));
      return;
    }
  }

  void salvageState(const State & st, std::vector<HuangSeed> & out) const {
    for (size_t k = 0; k < st.frames.size(); k++) {
      const Frame & f = st.frames[k];
      if (f.unconsumedLeaf) {
        out.push_back(makeSelectSeed(st, static_cast<uint32_t>(st.sol.size()), NONE));
        continue;
      }
      if (!f.started) {
        out.push_back(makeSelectSeed(st, f.solMark, NONE));
        continue;
      }
      if (f.rowNext >= f.rowEnd)
        continue;

      const uint32_t rem = f.rowEnd - f.rowNext;
      const uint32_t excl = (f.rowNext - f.rowStart) + (f.rowOrigEnd - f.rowEnd);
      if (rem <= 8u || rem <= excl) {
        for (uint32_t idx = f.rowNext; idx < f.rowEnd; idx++)
          out.push_back(makeSelectSeed(st, f.upSolMark, st.frameRows[idx]));
      } else {
        HuangSeed seed = makeSelectSeed(st, f.upSolMark, NONE);
        for (uint32_t idx = f.rowStart; idx < f.rowNext; idx++) {
          seed.prefix.push_back(rowNodeId[st.frameRows[idx]]);
          seed.pivotShape.push_back(STEP_DISCARD);
        }
        for (uint32_t idx = f.rowEnd; idx < f.rowOrigEnd; idx++) {
          seed.prefix.push_back(rowNodeId[st.frameRows[idx]]);
          seed.pivotShape.push_back(STEP_DISCARD);
        }
        out.push_back(std::move(seed));
      }
    }
  }

  std::vector<HuangSeed> generateTasks(size_t target) const {
    std::vector<HuangSeed> seeds;
    State rootSt;
    HuangSeed emptySeed;
    if (replay(emptySeed, rootSt) != REPLAY_OK)
      return seeds;

    if (target <= 1) {
      seeds.push_back(std::move(emptySeed));
      return seeds;
    }

    // BFS-style expansion up to target tasks (bounded by fanout per frame)
    struct Pending {
      Bits active;
      uint32_t actMask;
      ColMask openReq;
      ColMask tightHint;
      uint32_t rangeUsed;
      std::vector<uint32_t> sol;
    };

    std::vector<Pending> frontier;
    {
      Frame & rf = rootSt.frames[0];
      frontier.push_back({rf.active, rf.actMask, rf.openReq, rf.tightHint, rf.rangeUsed, {}});
    }

    std::vector<uint32_t> scratch;
    std::vector<uint32_t> candRows;
    while (!frontier.empty() && frontier.size() + seeds.size() < target) {
      std::vector<Pending> next;
      bool expandedAny = false;
      for (size_t i = 0; i < frontier.size(); i++) {
        Pending & cur = frontier[i];
        if (frontier.size() - i + next.size() + seeds.size() >= target) {
          next.push_back(std::move(cur));
          continue;
        }
        unsigned int bestC = NONE, minS = 0;
        const bool ok = propagateCD(cur.active, cur.actMask, cur.openReq, nullptr, cur.tightHint,
                                    cur.rangeUsed, cur.sol, bestC, minS, scratch);
        if (!ok)
          continue;
        if (cur.openReq.empty(colWords)) {
          HuangSeed s;
          for (uint32_t r : cur.sol) {
            s.prefix.push_back(rowNodeId[r]);
            s.pivotShape.push_back(STEP_SELECT);
          }
          seeds.push_back(std::move(s));
          continue;
        }
        candRows.clear();
        extractColRows(cur.active, cur.actMask, bestC, candRows);
        if (candRows.empty())
          continue;

        const size_t limit = std::min<size_t>(candRows.size(), fanout);
        for (size_t k = 0; k < limit; k++) {
          const uint32_t r = candRows[k];
          if (hasRange && cur.rangeUsed + rowRangeWeight[r] > rangeMax)
            continue;
          Pending child;
          child.actMask = applyRow(cur.active, cur.actMask, r, child.active);
          child.openReq.setAndNot(cur.openReq, rowReqMask[r], colWords);
          child.tightHint.setAnd(cur.tightHint, child.openReq, colWords);
          child.rangeUsed = cur.rangeUsed + rowRangeWeight[r];
          child.sol = cur.sol;
          child.sol.push_back(r);
          next.push_back(std::move(child));
        }
        if (limit < candRows.size()) {
          // Remainder beyond fanout as one DISCARD seed
          HuangSeed s;
          for (uint32_t r : cur.sol) {
            s.prefix.push_back(rowNodeId[r]);
            s.pivotShape.push_back(STEP_SELECT);
          }
          for (size_t k = 0; k < limit; k++) {
            s.prefix.push_back(rowNodeId[candRows[k]]);
            s.pivotShape.push_back(STEP_DISCARD);
          }
          seeds.push_back(std::move(s));
        }
        expandedAny = true;
      }
      frontier = std::move(next);
      if (!expandedAny)
        break;
    }

    for (const auto & p : frontier) {
      HuangSeed s;
      for (uint32_t r : p.sol) {
        s.prefix.push_back(rowNodeId[r]);
        s.pivotShape.push_back(STEP_SELECT);
      }
      seeds.push_back(std::move(s));
    }
    return seeds;
  }

  /* Run the explicit stack until completion (returns true) or stop (returns false). */
  bool run(State & st, const ConsumeCallback & callback, std::stop_token stop,
           std::atomic<uint64_t> & iterations, Donor * donor,
           const Published * published, WorkerTT * wtt = nullptr) const {
    uint64_t localIter = 0;
    uint64_t flushedIter = 0;
    auto flush = [&]() {
      if (localIter > flushedIter) {
        iterations.fetch_add(localIter - flushedIter, std::memory_order_relaxed);
        flushedIter = localIter;
      }
    };

    std::vector<unsigned int> solNodes;
    bool halt = false;
    const bool ttAllowed = (wtt != nullptr && wtt->shared != nullptr && wtt->shared->allowed);
    if (!st.frames.empty()) {
      st.frames[0].storeSafe = st.rootDiscards.empty();
      st.frames[0].tainted = false;
    }

    while (!st.frames.empty()) {
      if (halt || stop.stop_requested()) {
        flush();
        return false;
      }

      const size_t top = st.frames.size() - 1;
      Frame & f = st.frames[top];

      if (!f.started) {
        localIter++;
        f.startIter = localIter;
        f.skipStore = false;
        if (wtt != nullptr)
          wtt->tickAlloc();
        if (localIter - flushedIter >= 256) {
          iterations.fetch_add(256, std::memory_order_relaxed);
          flushedIter += 256;
        }
        if (published != nullptr && (localIter & 0xFFFu) == 0) {
          const double denom = 1.0 - st.given;
          const double share = denom > 0.0 ? std::clamp(st.done / denom, 0.0, 1.0) : 1.0;
          published->slot->store(taskProgressUnits(share, published->rootUnits, *published->units),
                                 std::memory_order_relaxed);
        }
        if (donor != nullptr && localIter >= donor->nextPoll) {
          donor->nextPoll = localIter + donor->interval;
          if (donor->forced || donor->pool->wants_work())
            donateFrame(st, *donor);
        }

        f.solMark = static_cast<uint32_t>(st.sol.size());
        unsigned int bestC = NONE, minS = 0;
        const bool ok = propagateCD(f.active, f.actMask, f.openReq, f.openAll4, f.tightHint,
                                    f.rangeUsed, st.sol, bestC, minS, st.scratchRows, wtt,
                                    &f.storeSafe, &f.tainted, &st.rootDiscards);
        if (!ok) {
          st.sol.resize(f.solMark);
          st.done += f.w;
          st.frames.pop_back();
          continue;
        }
        if (f.openReq.empty(colWords)) {
          for (Frame & anc : st.frames)
            anc.skipStore = true;
          solNodes.clear();
          solNodes.reserve(st.sol.size());
          for (uint32_t r : st.sol)
            solNodes.push_back(rowNodeId[r]);
          flush();
          bool consumed = false;
          const bool cont = callback(solNodes, consumed);
          if (!consumed) {
            f.unconsumedLeaf = true;
            return false;
          }
          if (!cont)
            halt = true;
          st.sol.resize(f.solMark);
          st.done += f.w;
          st.frames.pop_back();
          continue;
        }

        f.upSolMark = static_cast<uint32_t>(st.sol.size());
        f.rowStart = static_cast<uint32_t>(st.frameRows.size());
        extractColRows(f.active, f.actMask, bestC, st.frameRows);
        f.rowNext = f.rowStart;
        f.rowEnd = static_cast<uint32_t>(st.frameRows.size());
        f.rowOrigEnd = f.rowEnd;
        f.started = true;
      }

      // Restore sol to after this frame's UP (undoing previous branch)
      st.sol.resize(f.upSolMark);

      if (f.rowNext >= f.rowEnd) {
        if (ttAllowed && wtt->active && wtt->shared->ready.load(std::memory_order_acquire) &&
            !f.skipStore && f.storeSafe && !f.openReq.empty(colWords)) {
          const uint64_t cost = localIter - f.startIter;
          if (cost >= wtt->shared->minCost && openColCount(f.openReq) >= minOpenForTT) {
            const uint64_t * keyPtr = allColsRequired ? f.openReq.w : f.openAll4;
            const uint32_t c32 = cost > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(cost);
            wtt->shared->store(hashState(keyPtr, f.rangeUsed), keyPtr, colWords, f.rangeUsed, c32);
          }
        }
        st.frameRows.resize(f.rowStart);
        st.sol.resize(f.solMark);
        st.done += f.w;
        st.frames.pop_back();
        continue;
      }

      const uint32_t r = st.frameRows[f.rowNext++];
      const uint32_t rem = f.rowEnd - (f.rowNext - 1);
      const double childW = f.w / static_cast<double>(rem);
      f.w -= childW;

      if (hasRange && f.rangeUsed + rowRangeWeight[r] > rangeMax) {
        st.done += childW;
        continue;
      }

      // Push child frame (note: emplace_back may reallocate st.frames, so copy parent refs carefully)
      st.sol.push_back(r);
      st.frames.emplace_back();
      Frame & parent = st.frames[top];
      Frame & child = st.frames[top + 1];
      child.actMask = applyRow(parent.active, parent.actMask, r, child.active);
      child.openReq.setAndNot(parent.openReq, rowReqMask[r], colWords);
      if (!allColsRequired && ttAllowed && wtt->active) {
        for (unsigned int k = 0; k < colWords; k++)
          child.openAll4[k] = parent.openAll4[k] & ~rowAllMask[r].w[k];
      }
      child.tightHint.setAnd(parent.tightHint, child.openReq, colWords);
      child.rangeUsed = parent.rangeUsed + rowRangeWeight[r];
      child.w = childW;
      child.started = false;
      child.unconsumedLeaf = false;
      child.storeSafe = parent.storeSafe;
      child.tainted = parent.tainted;
    }

    flush();
    return true;
  }
};

} // namespace

std::unique_ptr<ISimdHuangCover> createTransposedBitCover(
    unsigned int num_columns,
    unsigned int num_shapes,
    uint64_t estimated_rows,
    const solverSettings_t & settings) {
  if (estimated_rows <= 2048)
    return std::make_unique<TransposedBitCover<4>>(num_columns, num_shapes, settings);
  if (estimated_rows <= 4096)
    return std::make_unique<TransposedBitCover<8>>(num_columns, num_shapes, settings);
  if (estimated_rows <= 8192)
    return std::make_unique<TransposedBitCover<16>>(num_columns, num_shapes, settings);
  if (estimated_rows <= kMaxRows)
    return std::make_unique<TransposedBitCover<32>>(num_columns, num_shapes, settings);
  bt_te("createTransposedBitCover: row count exceeds maximum tier");
}
