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
  ColMask() noexcept {}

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
  RowBits() noexcept {}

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

__attribute__((target("avx512f")))
inline size_t rmFilterAvx512_8(
    const uint32_t * src, size_t nSrc, const uint64_t * masks,
    const uint64_t * rMask, uint32_t * dst, uint64_t * outReach) {
  const __m512i va0 = _mm512_load_si512(reinterpret_cast<const void *>(rMask));
  __m512i vr0 = _mm512_setzero_si512();
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; ++i) {
    const uint32_t idx = src[i];
    const __m512i vb0 = _mm512_load_si512(reinterpret_cast<const void *>(masks + static_cast<size_t>(idx) * 8));
    const bool keep = (_mm512_test_epi64_mask(va0, vb0) == 0);
    *wp = idx;
    wp += keep;
    vr0 = _mm512_mask_or_epi64(vr0, keep ? __mmask8(0xFF) : __mmask8(0), vr0, vb0);
  }
  _mm512_store_si512(reinterpret_cast<void *>(outReach), vr0);
  return static_cast<size_t>(wp - dst);
}

__attribute__((target("avx512f")))
inline size_t rmFilterAvx512_16(
    const uint32_t * src, size_t nSrc, const uint64_t * masks,
    const uint64_t * rMask, uint32_t * dst, uint64_t * outReach) {
  const __m512i va0 = _mm512_load_si512(reinterpret_cast<const void *>(rMask));
  const __m512i va1 = _mm512_load_si512(reinterpret_cast<const void *>(rMask + 8));
  __m512i vr0 = _mm512_setzero_si512();
  __m512i vr1 = _mm512_setzero_si512();
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; ++i) {
    const uint32_t idx = src[i];
    const uint64_t * rw = masks + static_cast<size_t>(idx) * 16;
    const __m512i vb0 = _mm512_load_si512(reinterpret_cast<const void *>(rw));
    const __m512i vb1 = _mm512_load_si512(reinterpret_cast<const void *>(rw + 8));
    const bool keep = ((_mm512_test_epi64_mask(va0, vb0) | _mm512_test_epi64_mask(va1, vb1)) == 0);
    const __mmask8 km = keep ? __mmask8(0xFF) : __mmask8(0);
    *wp = idx;
    wp += keep;
    vr0 = _mm512_mask_or_epi64(vr0, km, vr0, vb0);
    vr1 = _mm512_mask_or_epi64(vr1, km, vr1, vb1);
  }
  _mm512_store_si512(reinterpret_cast<void *>(outReach), vr0);
  _mm512_store_si512(reinterpret_cast<void *>(outReach + 8), vr1);
  return static_cast<size_t>(wp - dst);
}

__attribute__((target("avx2")))
inline size_t rmFilterAvx2_4(
    const uint32_t * src, size_t nSrc, const uint64_t * masks,
    const uint64_t * rMask, uint32_t * dst, uint64_t * outReach) {
  alignas(64) static constexpr uint64_t kKeep256[2][4] = {
    {0ull, 0ull, 0ull, 0ull},
    {~0ull, ~0ull, ~0ull, ~0ull}
  };
  const __m256i va0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask));
  __m256i vr0 = _mm256_setzero_si256();
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; ++i) {
    const uint32_t idx = src[i];
    const __m256i vb0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(masks + static_cast<size_t>(idx) * 4));
    const int keep = _mm256_testz_si256(va0, vb0);
    *wp = idx;
    wp += keep;
    const __m256i km = _mm256_load_si256(reinterpret_cast<const __m256i *>(kKeep256[keep]));
    vr0 = _mm256_or_si256(vr0, _mm256_and_si256(vb0, km));
  }
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach), vr0);
  return static_cast<size_t>(wp - dst);
}

__attribute__((target("avx2")))
inline size_t rmFilterAvx2_8(
    const uint32_t * src, size_t nSrc, const uint64_t * masks,
    const uint64_t * rMask, uint32_t * dst, uint64_t * outReach) {
  alignas(64) static constexpr uint64_t kKeep256[2][4] = {
    {0ull, 0ull, 0ull, 0ull},
    {~0ull, ~0ull, ~0ull, ~0ull}
  };
  const __m256i va0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask));
  const __m256i va1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask + 4));
  __m256i vr0 = _mm256_setzero_si256();
  __m256i vr1 = _mm256_setzero_si256();
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; ++i) {
    const uint32_t idx = src[i];
    const uint64_t * rw = masks + static_cast<size_t>(idx) * 8;
    const __m256i vb0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw));
    const __m256i vb1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 4));
    const __m256i ov = _mm256_or_si256(_mm256_and_si256(va0, vb0), _mm256_and_si256(va1, vb1));
    const int keep = _mm256_testz_si256(ov, ov);
    *wp = idx;
    wp += keep;
    const __m256i km = _mm256_load_si256(reinterpret_cast<const __m256i *>(kKeep256[keep]));
    vr0 = _mm256_or_si256(vr0, _mm256_and_si256(vb0, km));
    vr1 = _mm256_or_si256(vr1, _mm256_and_si256(vb1, km));
  }
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach), vr0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach + 4), vr1);
  return static_cast<size_t>(wp - dst);
}

__attribute__((target("avx2")))
inline size_t rmFilterAvx2_16(
    const uint32_t * src, size_t nSrc, const uint64_t * masks,
    const uint64_t * rMask, uint32_t * dst, uint64_t * outReach) {
  alignas(64) static constexpr uint64_t kKeep256[2][4] = {
    {0ull, 0ull, 0ull, 0ull},
    {~0ull, ~0ull, ~0ull, ~0ull}
  };
  const __m256i va0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask));
  const __m256i va1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask + 4));
  const __m256i va2 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask + 8));
  const __m256i va3 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rMask + 12));
  __m256i vr0 = _mm256_setzero_si256();
  __m256i vr1 = _mm256_setzero_si256();
  __m256i vr2 = _mm256_setzero_si256();
  __m256i vr3 = _mm256_setzero_si256();
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; ++i) {
    const uint32_t idx = src[i];
    const uint64_t * rw = masks + static_cast<size_t>(idx) * 16;
    const __m256i vb0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw));
    const __m256i vb1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 4));
    const __m256i vb2 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 8));
    const __m256i vb3 = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + 12));
    const __m256i ov01 = _mm256_or_si256(_mm256_and_si256(va0, vb0), _mm256_and_si256(va1, vb1));
    const __m256i ov23 = _mm256_or_si256(_mm256_and_si256(va2, vb2), _mm256_and_si256(va3, vb3));
    const __m256i ov = _mm256_or_si256(ov01, ov23);
    const int keep = _mm256_testz_si256(ov, ov);
    *wp = idx;
    wp += keep;
    const __m256i km = _mm256_load_si256(reinterpret_cast<const __m256i *>(kKeep256[keep]));
    vr0 = _mm256_or_si256(vr0, _mm256_and_si256(vb0, km));
    vr1 = _mm256_or_si256(vr1, _mm256_and_si256(vb1, km));
    vr2 = _mm256_or_si256(vr2, _mm256_and_si256(vb2, km));
    vr3 = _mm256_or_si256(vr3, _mm256_and_si256(vb3, km));
  }
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach), vr0);
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach + 4), vr1);
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach + 8), vr2);
  _mm256_store_si256(reinterpret_cast<__m256i *>(outReach + 12), vr3);
  return static_cast<size_t>(wp - dst);
}

/* Last piece: the rows of src that cover all of need and nothing of taken,
 * in order. N vectors per row. dst may be src. */
template <unsigned int N>
__attribute__((target("avx512f")))
inline size_t rmLastAvx512(const uint32_t * src, size_t nSrc, const uint64_t * masks,
                           const uint64_t * taken, const uint64_t * need, uint32_t * dst) {
  __m512i t[N], q[N];
  for (unsigned int v = 0; v < N; v++) {
    t[v] = _mm512_load_si512(taken + v * 8);
    q[v] = _mm512_load_si512(need + v * 8);
  }
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; i++) {
    const uint32_t idx = src[i];
    const uint64_t * rw = masks + static_cast<size_t>(idx) * (N * 8u);
    // (row & taken) | (need & ~row)
    unsigned int bad = 0;
    for (unsigned int v = 0; v < N; v++) {
      const __m512i m = _mm512_load_si512(rw + v * 8);
      const __m512i x = _mm512_ternarylogic_epi64(m, t[v], q[v], 0xCA);
      bad |= _mm512_test_epi64_mask(x, x);
    }
    *wp = idx;
    wp += (bad == 0);
  }
  return static_cast<size_t>(wp - dst);
}

template <unsigned int N>
__attribute__((target("avx2")))
inline size_t rmLastAvx2(const uint32_t * src, size_t nSrc, const uint64_t * masks,
                         const uint64_t * taken, const uint64_t * need, uint32_t * dst) {
  __m256i t[N], q[N];
  for (unsigned int v = 0; v < N; v++) {
    t[v] = _mm256_load_si256(reinterpret_cast<const __m256i *>(taken + v * 4));
    q[v] = _mm256_load_si256(reinterpret_cast<const __m256i *>(need + v * 4));
  }
  uint32_t * wp = dst;
  for (size_t i = 0; i < nSrc; i++) {
    const uint32_t idx = src[i];
    const uint64_t * rw = masks + static_cast<size_t>(idx) * (N * 4u);
    __m256i bad = _mm256_setzero_si256();
    for (unsigned int v = 0; v < N; v++) {
      const __m256i m = _mm256_load_si256(reinterpret_cast<const __m256i *>(rw + v * 4));
      bad = _mm256_or_si256(bad, _mm256_or_si256(_mm256_and_si256(m, t[v]), _mm256_andnot_si256(m, q[v])));
    }
    *wp = idx;
    wp += _mm256_testz_si256(bad, bad);
  }
  return static_cast<size_t>(wp - dst);
}

__attribute__((target("avx512f,avx512bw")))
inline void rmMrvAvx512Bw(
    const uint32_t * act, size_t nAct, const uint64_t * masks, size_t strideW,
    const uint64_t * openReqW, unsigned int colWords,
    unsigned int & bestC, unsigned int & minS) {
  size_t wIdx[kMaxColWords];
  uint64_t unp[kMaxColWords];
  size_t nW = 0;
  for (unsigned int w = 0; w < colWords; ++w) {
    if (openReqW[w] != 0) {
      wIdx[nW] = w;
      unp[nW] = openReqW[w];
      nW++;
    }
  }
  minS = UINT32_MAX;
  bestC = UINT32_MAX;
  const __m512i one = _mm512_set1_epi8(1);
  const __m512i v255 = _mm512_set1_epi8(static_cast<char>(255));
  for (size_t b = 0; b < nW; b += 4) {
    const size_t K = std::min<size_t>(4, nW - b);
    __m512i acc[4];
    if (K == 1) {
      const size_t w0 = wIdx[b];
      __m512i a0 = _mm512_setzero_si512();
      for (size_t i = 0; i < nAct; ++i)
        a0 = _mm512_mask_adds_epu8(a0, static_cast<__mmask64>(masks[static_cast<size_t>(act[i]) * strideW + w0]), a0, one);
      acc[0] = a0;
    } else if (K == 2) {
      const size_t w0 = wIdx[b], w1 = wIdx[b + 1];
      __m512i a0 = _mm512_setzero_si512(), a1 = _mm512_setzero_si512();
      for (size_t i = 0; i < nAct; ++i) {
        const uint64_t * rw = masks + static_cast<size_t>(act[i]) * strideW;
        a0 = _mm512_mask_adds_epu8(a0, static_cast<__mmask64>(rw[w0]), a0, one);
        a1 = _mm512_mask_adds_epu8(a1, static_cast<__mmask64>(rw[w1]), a1, one);
      }
      acc[0] = a0; acc[1] = a1;
    } else if (K == 3) {
      const size_t w0 = wIdx[b], w1 = wIdx[b + 1], w2 = wIdx[b + 2];
      __m512i a0 = _mm512_setzero_si512(), a1 = _mm512_setzero_si512(), a2 = _mm512_setzero_si512();
      for (size_t i = 0; i < nAct; ++i) {
        const uint64_t * rw = masks + static_cast<size_t>(act[i]) * strideW;
        a0 = _mm512_mask_adds_epu8(a0, static_cast<__mmask64>(rw[w0]), a0, one);
        a1 = _mm512_mask_adds_epu8(a1, static_cast<__mmask64>(rw[w1]), a1, one);
        a2 = _mm512_mask_adds_epu8(a2, static_cast<__mmask64>(rw[w2]), a2, one);
      }
      acc[0] = a0; acc[1] = a1; acc[2] = a2;
    } else {
      const size_t w0 = wIdx[b], w1 = wIdx[b + 1], w2 = wIdx[b + 2], w3 = wIdx[b + 3];
      __m512i a0 = _mm512_setzero_si512(), a1 = _mm512_setzero_si512(),
              a2 = _mm512_setzero_si512(), a3 = _mm512_setzero_si512();
      for (size_t i = 0; i < nAct; ++i) {
        const uint64_t * rw = masks + static_cast<size_t>(act[i]) * strideW;
        a0 = _mm512_mask_adds_epu8(a0, static_cast<__mmask64>(rw[w0]), a0, one);
        a1 = _mm512_mask_adds_epu8(a1, static_cast<__mmask64>(rw[w1]), a1, one);
        a2 = _mm512_mask_adds_epu8(a2, static_cast<__mmask64>(rw[w2]), a2, one);
        a3 = _mm512_mask_adds_epu8(a3, static_cast<__mmask64>(rw[w3]), a3, one);
      }
      acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3;
    }

    __m512i vmin = v255;
    for (size_t k = 0; k < K; ++k)
      vmin = _mm512_min_epu8(vmin, _mm512_mask_mov_epi8(v255, static_cast<__mmask64>(unp[b + k]), acc[k]));
    __m256i m256 = _mm256_min_epu8(_mm512_castsi512_si256(vmin), _mm512_extracti64x4_epi64(vmin, 1));
    __m128i m128 = _mm_min_epu8(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 8));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 4));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 2));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 1));
    const unsigned int lmin = static_cast<unsigned int>(_mm_cvtsi128_si32(m128) & 0xFFu);
    if (lmin == 0) {
      minS = 0;
      return;
    }
    if (lmin < minS) {
      const __m512i vt = _mm512_set1_epi8(static_cast<char>(lmin));
      for (size_t k = 0; k < K; ++k) {
        const uint64_t eq = static_cast<uint64_t>(
          _mm512_mask_cmpeq_epu8_mask(static_cast<__mmask64>(unp[b + k]), acc[k], vt));
        if (eq != 0) {
          minS = lmin;
          bestC = static_cast<unsigned int>(wIdx[b + k] * 64 + static_cast<size_t>(std::countr_zero(eq)));
          break;
        }
      }
      if (minS <= 1)
        return;
    }
  }
}

__attribute__((always_inline, target("avx2")))
static inline __m256i expandMask32Avx2(uint32_t m, __m256i shuf, __m256i bitMask) {
  __m256i v = _mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int>(m)), shuf);
  return _mm256_cmpeq_epi8(_mm256_and_si256(v, bitMask), bitMask);
}

__attribute__((target("avx2")))
inline void rmMrvAvx2(
    const uint32_t * act, size_t nAct, const uint64_t * masks, size_t strideW,
    const uint64_t * openReqW, unsigned int colWords,
    unsigned int & bestC, unsigned int & minS) {
  size_t hOff[kMaxColWords * 2];
  uint32_t hOpen[kMaxColWords * 2];
  unsigned int hBase[kMaxColWords * 2];
  size_t nH = 0;
  for (unsigned int w = 0; w < colWords; ++w) {
    const uint64_t ow = openReqW[w];
    if (ow == 0)
      continue;
    const uint32_t lo = static_cast<uint32_t>(ow);
    const uint32_t hi = static_cast<uint32_t>(ow >> 32);
    if (lo != 0) {
      hOff[nH] = static_cast<size_t>(w) * 2u;
      hOpen[nH] = lo;
      hBase[nH] = w * 64u;
      nH++;
    }
    if (hi != 0) {
      hOff[nH] = static_cast<size_t>(w) * 2u + 1u;
      hOpen[nH] = hi;
      hBase[nH] = w * 64u + 32u;
      nH++;
    }
  }
  minS = UINT32_MAX;
  bestC = UINT32_MAX;
  const uint32_t * masks32 = reinterpret_cast<const uint32_t *>(masks);
  const size_t stride32 = strideW * 2u;
  const __m256i shuf = _mm256_setr_epi8(
    0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1,
    2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3);
  const __m256i bitMask = _mm256_setr_epi8(
    1,2,4,8,16,32,64,-128, 1,2,4,8,16,32,64,-128,
    1,2,4,8,16,32,64,-128, 1,2,4,8,16,32,64,-128);
  const __m256i one = _mm256_set1_epi8(1);
  const __m256i v255 = _mm256_set1_epi8(static_cast<char>(255));

  for (size_t b = 0; b < nH; b += 4) {
    const size_t K = std::min<size_t>(4, nH - b);
    __m256i acc[4];
    for (size_t k = 0; k < K; ++k)
      acc[k] = _mm256_setzero_si256();
    if (K == 1) {
      const size_t o0 = hOff[b];
      __m256i a0 = _mm256_setzero_si256();
      for (size_t i = 0; i < nAct; ++i)
        a0 = _mm256_adds_epu8(a0, _mm256_and_si256(expandMask32Avx2(masks32[static_cast<size_t>(act[i]) * stride32 + o0], shuf, bitMask), one));
      acc[0] = a0;
    } else if (K == 2) {
      const size_t o0 = hOff[b], o1 = hOff[b + 1];
      __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256();
      for (size_t i = 0; i < nAct; ++i) {
        const uint32_t * rw = masks32 + static_cast<size_t>(act[i]) * stride32;
        a0 = _mm256_adds_epu8(a0, _mm256_and_si256(expandMask32Avx2(rw[o0], shuf, bitMask), one));
        a1 = _mm256_adds_epu8(a1, _mm256_and_si256(expandMask32Avx2(rw[o1], shuf, bitMask), one));
      }
      acc[0] = a0; acc[1] = a1;
    } else if (K == 3) {
      const size_t o0 = hOff[b], o1 = hOff[b + 1], o2 = hOff[b + 2];
      __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(), a2 = _mm256_setzero_si256();
      for (size_t i = 0; i < nAct; ++i) {
        const uint32_t * rw = masks32 + static_cast<size_t>(act[i]) * stride32;
        a0 = _mm256_adds_epu8(a0, _mm256_and_si256(expandMask32Avx2(rw[o0], shuf, bitMask), one));
        a1 = _mm256_adds_epu8(a1, _mm256_and_si256(expandMask32Avx2(rw[o1], shuf, bitMask), one));
        a2 = _mm256_adds_epu8(a2, _mm256_and_si256(expandMask32Avx2(rw[o2], shuf, bitMask), one));
      }
      acc[0] = a0; acc[1] = a1; acc[2] = a2;
    } else {
      const size_t o0 = hOff[b], o1 = hOff[b + 1], o2 = hOff[b + 2], o3 = hOff[b + 3];
      __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256(),
              a2 = _mm256_setzero_si256(), a3 = _mm256_setzero_si256();
      for (size_t i = 0; i < nAct; ++i) {
        const uint32_t * rw = masks32 + static_cast<size_t>(act[i]) * stride32;
        a0 = _mm256_adds_epu8(a0, _mm256_and_si256(expandMask32Avx2(rw[o0], shuf, bitMask), one));
        a1 = _mm256_adds_epu8(a1, _mm256_and_si256(expandMask32Avx2(rw[o1], shuf, bitMask), one));
        a2 = _mm256_adds_epu8(a2, _mm256_and_si256(expandMask32Avx2(rw[o2], shuf, bitMask), one));
        a3 = _mm256_adds_epu8(a3, _mm256_and_si256(expandMask32Avx2(rw[o3], shuf, bitMask), one));
      }
      acc[0] = a0; acc[1] = a1; acc[2] = a2; acc[3] = a3;
    }

    __m256i om[4];
    __m256i vmin = v255;
    for (size_t k = 0; k < K; ++k) {
      om[k] = expandMask32Avx2(hOpen[b + k], shuf, bitMask);
      vmin = _mm256_min_epu8(vmin, _mm256_blendv_epi8(v255, acc[k], om[k]));
    }
    __m128i m128 = _mm_min_epu8(_mm256_castsi256_si128(vmin), _mm256_extracti128_si256(vmin, 1));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 8));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 4));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 2));
    m128 = _mm_min_epu8(m128, _mm_srli_si128(m128, 1));
    const unsigned int lmin = static_cast<unsigned int>(_mm_cvtsi128_si32(m128) & 0xFFu);
    if (lmin == 0) {
      minS = 0;
      return;
    }
    if (lmin < minS) {
      const __m256i vt = _mm256_set1_epi8(static_cast<char>(lmin));
      for (size_t k = 0; k < K; ++k) {
        const uint32_t eq = static_cast<uint32_t>(
          _mm256_movemask_epi8(_mm256_and_si256(_mm256_cmpeq_epi8(acc[k], vt), om[k])));
        if (eq != 0) {
          minS = lmin;
          bestC = hBase[b + k] + static_cast<unsigned int>(std::countr_zero(eq));
          break;
        }
      }
      if (minS <= 1)
        return;
    }
  }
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
      lastPieceScan(settings.lastPieceScan),
      rowOrder(settings.rowOrder),
      donate(settings.donate),
      donateEvery(settings.donateEvery),
      fanout(settings.splitFanout),
      maxRowKillBytes(std::min<uint64_t>(uint64_t(36) << 20, settings.huangMemoryBytes / 4u))
  {
    if (num_columns_ == 0 || num_columns_ > kMaxColumns)
      bt_te("TransposedBitCover: column count out of range");

    kernel = KernelKind::Scalar;
#if BT_TRANSPOSED_X86_SIMD
    if (settings.avx512()) {
      kernel = KernelKind::AVX512;
      hasVpopcntdq = __builtin_cpu_supports("avx512vpopcntdq");
      hasAvx512Bw = __builtin_cpu_supports("avx512bw");
      hasPopcnt = __builtin_cpu_supports("popcnt");
    } else if (settings.avx2()) {
      kernel = KernelKind::AVX2;
      hasPopcnt = __builtin_cpu_supports("popcnt");
    }
#endif
    colDeclared.assign(numColumns, false);
    colRequired.assign(numColumns, false);
    colHole.assign(numColumns, false);
    colIsShape.assign(numColumns, false);
    colMin.assign(numColumns, 0);
    colMax.assign(numColumns, 0);
  }

  void setColumnBounds(unsigned int col, unsigned int min_w, unsigned int max_w,
                       bool /*is_voxel*/, bool is_shape, bool is_range, bool is_hole) override {
    if (col == 0 || col > numColumns)
      bt_te("TransposedBitCover::setColumnBounds: column out of range");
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
    if (is_shape) {
      if (max_w == 0 || min_w > max_w || max_w > 255u)
        bt_te("TransposedBitCover::setColumnBounds: unsupported shape column bounds");
    } else {
      if (max_w != 1 || min_w > 1)
        bt_te("TransposedBitCover::setColumnBounds: non-0/1 voxel column bounds not supported");
    }
    colDeclared[col - 1] = true;
    colRequired[col - 1] = (min_w >= 1);
    colHole[col - 1] = is_hole;
    colIsShape[col - 1] = is_shape;
    colMin[col - 1] = static_cast<uint16_t>(min_w);
    colMax[col - 1] = static_cast<uint16_t>(max_w);
  }

  void setHoles(unsigned int h) override {
    maxHoles = h;
  }

  uint32_t addRow(unsigned int node_id, unsigned int /*shape_id*/, unsigned int shape_col,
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
    rowShapeCol.push_back(shape_col > 0 ? static_cast<uint16_t>(shape_col - 1) : uint16_t(0xFFFFu));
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
    sharedTT.configure(colWords, !hasHoleLimit && !hasMultiShape, 16u, 8u);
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
    sharedTT.configure(colWords, !hasHoleLimit && !hasMultiShape, 16u, 8u);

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
            const bool done = (rep == REPLAY_DEAD) ||
                              run(state, callback, stop, iterations, donate ? &donor : nullptr,
                                  slot != nullptr ? &published : nullptr, &wtt);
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
  bool hasAvx512Bw = false;
  bool hasPopcnt = false;
#endif
  bool useCD = true;
  bool lastPieceScan = true;
  bool rowOrder = true;
  bool donate = true;
  unsigned long donateEvery = 0;
  unsigned int fanout = SplitFanout::kDefault;

  bool hasRange = false;
  unsigned int rangeCol = 0;
  unsigned int rangeMin = 0;
  unsigned int rangeMax = 0;

  static constexpr unsigned int kMaxMultiShapes = 64;
  std::vector<bool> colDeclared;
  std::vector<bool> colRequired;
  std::vector<bool> colHole;
  std::vector<bool> colIsShape;
  std::vector<uint16_t> colMin;
  std::vector<uint16_t> colMax;
  unsigned int maxHoles = UINT32_MAX;
  // the rows, in the order of addRow() until build() sorts them
  mutable std::vector<uint16_t> rowCellCols;
  mutable std::vector<uint32_t> rowCellOff;
  mutable std::vector<uint16_t> rowCellLen;
  mutable std::vector<unsigned int> rowNodeId;
  mutable std::vector<uint16_t> rowShapeCol;
  mutable std::vector<unsigned int> rowRangeWeight;
  mutable std::vector<uint32_t> nodeToRow;

  /* Read-only data populated once in build(). */
  uint64_t maxRowKillBytes = uint64_t(36) << 20;
  mutable std::once_flag builtOnce;
  mutable uint32_t nRows = 0;
  mutable unsigned int nVec = 0;
  mutable size_t vecStrideWords = 0;        // nVec * 8 (64-byte aligned per column/row)
  mutable size_t rmStrideWords = 0;         // 4, 8, or 16 words per row for L1 row-major crossover
  mutable unsigned int totalReqCols = 0;
  mutable unsigned int totalHoleCols = 0;
  mutable bool hasHoleLimit = false;
  mutable bool hasMultiShape = false;
  mutable unsigned int nMultiShapes = 0;
  mutable std::vector<uint16_t> multiShapeCols;
  mutable std::vector<int8_t> colToMultiIdx; // [c0]: -1 if not multi-copy shape, else 0..nMultiShapes-1
  mutable ColMask singleCopyMask;
  mutable ColMask multiShapeMask;
  /* How many rows every solution has, 0 when it can vary (optional pieces):
   * lets the leaf search see that only one piece is left. */
  mutable unsigned int solutionRows = 0;
  mutable unsigned int avgRowLen = 0;
  mutable unsigned int minOpenForTT = 0;
  mutable bool allColsRequired = true;
  mutable ColMask initReqCols;
  mutable ColMask initHoleCols;
  mutable std::array<uint64_t, 4> initAllCols4 = {};
  mutable Bits initActive;
  mutable uint32_t initActMask = 0;
  mutable AlignedU64Buf colBitsBuf;         // [c0 * vecStrideWords]: rows covering col c0
  mutable AlignedU64Buf rowKillBuf;         // [r  * vecStrideWords]: union of colBits for row r (optional)
  mutable AlignedU64Buf rmMaskBuf;          // [r  * rmStrideWords]: compact 64B-aligned rowAllMask for L1 leaf solver
  mutable AlignedU64Buf rmConfBuf;          // [r  * rmStrideWords]: rowConfMask (without multi-copy shape bits)
  mutable std::vector<uint16_t> rowKillCols;
  mutable std::vector<uint32_t> rowKillOff;
  mutable std::vector<uint16_t> rowKillLen;
  mutable std::vector<uint32_t> rowKillVecMask; // [r]: non-zero 512-bit chunk bitmask of rowKill[r]
  mutable std::vector<uint32_t> colVecMask; // [c0]: non-zero 512-bit chunk bitmask of col c0
  mutable std::vector<ColMask> rowReqMask;  // [r]: required columns covered by row r
  mutable std::vector<ColMask> rowAllMask;  // [r]: all non-range columns covered by row r
  mutable std::vector<ColMask> rowConfMask; // [r]: single-copy columns covered by row r (voxels + max==1 shapes)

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

  /* Order the rows by the first voxel column they cover. The search fills one
   * region after the other, so rows of a region that is done die together and
   * leave whole 512-row chunks empty, which every scan skips.
   */
  void sortRows() const {
    const uint32_t n = static_cast<uint32_t>(rowNodeId.size());
    std::vector<uint16_t> firstVoxel(n, UINT16_MAX);
    std::vector<uint32_t> order(n);  // [new row]: old row
    for (uint32_t r = 0; r < n; r++) {
      order[r] = r;
      for (uint16_t j = 0; j < rowCellLen[r]; j++) {
        const uint16_t c0 = rowCellCols[rowCellOff[r] + j];
        if (!colIsShape[c0])
          firstVoxel[r] = std::min(firstVoxel[r], c0);
      }
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](uint32_t a, uint32_t b) { return firstVoxel[a] < firstVoxel[b]; });

    auto permute = [&](auto & v) {
      const auto old = v;
      for (uint32_t r = 0; r < n; r++)
        v[r] = old[order[r]];
    };
    permute(rowCellOff);
    permute(rowCellLen);
    permute(rowNodeId);
    permute(rowShapeCol);
    permute(rowRangeWeight);

    std::vector<uint32_t> newRow(n);
    for (uint32_t r = 0; r < n; r++)
      newRow[order[r]] = r;
    for (uint32_t & r : nodeToRow)
      if (r != NONE)
        r = newRow[r];
  }

  void build() const {
    std::call_once(builtOnce, [this] {
      if (rowOrder)
        sortRows();
      nRows = static_cast<uint32_t>(rowNodeId.size());
      nVec = (nRows + 511u) / 512u;
      vecStrideWords = static_cast<size_t>(nVec) * 8u;
      avgRowLen = nRows > 0 ? static_cast<unsigned int>(rowCellCols.size() / nRows) : 0u;
      minOpenForTT = std::max(12u, avgRowLen * 2u);
      initReqCols.clear(colWords);
      initHoleCols.clear(colWords);
      singleCopyMask.clear(colWords);
      multiShapeMask.clear(colWords);
      multiShapeCols.clear();
      colToMultiIdx.assign(numColumns, -1);
      initAllCols4.fill(0);
      allColsRequired = true;
      totalReqCols = 0;
      totalHoleCols = 0;
      for (unsigned int c0 = 0; c0 < numColumns; c0++) {
        if (hasRange && c0 + 1 == rangeCol)
          continue;
        if (colDeclared[c0]) {
          if (c0 < 256u)
            initAllCols4[c0 >> 6] |= (uint64_t(1) << (c0 & 63));
          if (colIsShape[c0] && colMax[c0] > 1) {
            if (multiShapeCols.size() >= kMaxMultiShapes)
              bt_te("TransposedBitCover: too many multi-copy shapes");
            colToMultiIdx[c0] = static_cast<int8_t>(multiShapeCols.size());
            multiShapeCols.push_back(static_cast<uint16_t>(c0));
            multiShapeMask.set(c0);
          } else {
            singleCopyMask.set(c0);
          }
          if (colHole[c0]) {
            initHoleCols.set(c0);
            totalHoleCols++;
          }
          if (colRequired[c0]) {
            initReqCols.set(c0);
            totalReqCols++;
          } else {
            allColsRequired = false;
          }
        }
      }
      solutionRows = 0;
      {
        bool fixed = lastPieceScan;
        for (unsigned int c0 = 0; c0 < numColumns; c0++) {
          if (!colDeclared[c0] || !colIsShape[c0])
            continue;
          fixed = fixed && colMin[c0] == colMax[c0];
          solutionRows += colMin[c0];
        }
        // every row must take one of those copies
        for (uint32_t r = 0; fixed && r < nRows; r++)
          fixed = rowShapeCol[r] < numColumns && colDeclared[rowShapeCol[r]] && colIsShape[rowShapeCol[r]];
        if (!fixed)
          solutionRows = 0;
      }
      nMultiShapes = static_cast<unsigned int>(multiShapeCols.size());
      hasMultiShape = (nMultiShapes > 0);
      hasHoleLimit = (maxHoles < totalHoleCols);
      rmStrideWords = (colWords <= 4u) ? 4u : ((colWords <= 8u) ? 8u : 16u);

      if (nVec > 0)
        colBitsBuf.allocateZero(static_cast<size_t>(numColumns) * vecStrideWords);
      if (nRows > 0) {
        rmMaskBuf.allocateZero(static_cast<size_t>(nRows) * rmStrideWords);
        if (hasMultiShape)
          rmConfBuf.allocateZero(static_cast<size_t>(nRows) * rmStrideWords);
      }

      rowReqMask.resize(nRows);
      rowAllMask.resize(nRows);
      rowConfMask.resize(nRows);
      rowKillCols.clear();
      rowKillCols.reserve(rowCellCols.size());
      rowKillOff.resize(nRows);
      rowKillLen.resize(nRows);
      for (uint32_t r = 0; r < nRows; r++) {
        rowReqMask[r].clear(colWords);
        rowAllMask[r].clear(colWords);
        rowConfMask[r].clear(colWords);
        uint64_t * rm = rmMaskBuf.data() + static_cast<size_t>(r) * rmStrideWords;
        uint64_t * rmc = hasMultiShape ? (rmConfBuf.data() + static_cast<size_t>(r) * rmStrideWords) : nullptr;
        const uint32_t off = rowCellOff[r];
        const uint16_t len = rowCellLen[r];
        rowKillOff[r] = static_cast<uint32_t>(rowKillCols.size());
        uint16_t klen = 0;
        for (uint16_t j = 0; j < len; j++) {
          const unsigned int c0 = rowCellCols[off + j];
          if (!colDeclared[c0])
            bt_te("TransposedBitCover: row in undeclared column");
          colWordsMut(c0)[r >> 6] |= (uint64_t(1) << (r & 63));
          rowAllMask[r].set(c0);
          rm[c0 >> 6] |= (uint64_t(1) << (c0 & 63));
          if (colToMultiIdx[c0] < 0) {
            rowConfMask[r].set(c0);
            if (rmc != nullptr)
              rmc[c0 >> 6] |= (uint64_t(1) << (c0 & 63));
            rowKillCols.push_back(static_cast<uint16_t>(c0));
            klen++;
          }
          if (colRequired[c0])
            rowReqMask[r].set(c0);
        }
        rowKillLen[r] = klen;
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
        uint32_t m = uint32_t(1) << (r >> 9);
        const uint32_t off = rowKillOff[r];
        const uint16_t len = rowKillLen[r];
        for (uint16_t j = 0; j < len; j++)
          m |= colVecMask[rowKillCols[off + j]];
        rowKillVecMask[r] = m;
      }

      const uint64_t rowKillLimit = std::min<uint64_t>(
          avgRowLen >= 16u ? (uint64_t(24) << 20) : (uint64_t(16) << 20),
          maxRowKillBytes);
      const uint64_t killBytes = static_cast<uint64_t>(nRows) * vecStrideWords * sizeof(uint64_t);
      if (nRows > 0 && nVec > 0 && killBytes <= rowKillLimit) {
        rowKillBuf.allocateZero(static_cast<size_t>(nRows) * vecStrideWords);
        for (uint32_t r = 0; r < nRows; r++) {
          uint64_t * rk = rowKillMut(r);
          const uint32_t off = rowKillOff[r];
          const uint16_t len = rowKillLen[r];
          if (len > 0) {
            std::memcpy(rk, colWordsPtr(rowKillCols[off]), vecStrideWords * sizeof(uint64_t));
            for (uint16_t j = 1; j < len; j++) {
              const uint64_t * cw = colWordsPtr(rowKillCols[off + j]);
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
          rk[r >> 6] |= (uint64_t(1) << (r & 63));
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

    const uint32_t off = rowKillOff[r];
    const uint16_t len = rowKillLen[r];
    const uint16_t * cellCols = rowKillCols.data() + off;
    const uint64_t * colBase = colBitsBuf.data();
    const size_t colStride = vecStrideWords;
    uint32_t vm = srcMask;
    uint32_t newMask = 0;

    if (len == 0) {
      if (&dst != &src)
        dst.copyFrom(src, nVec);
      dst.clrBit(r);
      const unsigned int vi = r >> 9;
      if ((srcMask & (uint32_t(1) << vi)) != 0 && !chunkNonZeroScalar(&dst.w[vi * 8]))
        return srcMask & ~(uint32_t(1) << vi);
      return srcMask;
    }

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

  inline uint32_t andNotCol(Bits & active, uint32_t actMask, unsigned int c0) const {
    const uint64_t * cb = colWordsPtr(c0);
    const uint32_t vm = actMask & colVecMask[c0];
    if (vm == 0)
      return actMask;
    const uint32_t untouched = actMask & ~vm;
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512)
      return untouched | applyRowKillAvx512(active.w, vm, cb, active.w);
    if (kernel == KernelKind::AVX2)
      return untouched | applyRowKillAvx2(active.w, vm, cb, active.w);
#endif
    uint32_t m = vm;
    uint32_t kept = 0;
    while (m != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(m));
      m &= m - 1;
      chunkAndNotScalar(&active.w[vi * 8], cb + vi * 8, &active.w[vi * 8]);
      if (chunkNonZeroScalar(&active.w[vi * 8]))
        kept |= (uint32_t(1) << vi);
    }
    return untouched | kept;
  }

  inline unsigned int colNeed(unsigned int c0, const uint8_t * multiUsed) const {
    if (!hasMultiShape)
      return 1u;
    const int mi = colToMultiIdx[c0];
    if (mi < 0)
      return 1u;
    const unsigned int u = multiUsed[mi];
    return (u < colMin[c0]) ? (colMin[c0] - u) : 0u;
  }

  inline uint32_t selectRowCm(const Bits & src, uint32_t srcMask, Bits & dst,
                              ColMask & openReq, ColMask & openHoles,
                              uint8_t * multiUsed, uint64_t * trackAll,
                              uint32_t & rangeUsed, std::vector<uint32_t> & sol,
                              uint32_t r) const {
    uint32_t newMask = applyRow(src, srcMask, r, dst);
    if (!hasMultiShape) {
      openReq.andNotAssign(rowAllMask[r], colWords);
      if (hasHoleLimit)
        openHoles.andNotAssign(rowAllMask[r], colWords);
      if (trackAll != nullptr) {
        for (unsigned int k = 0; k < colWords; k++)
          trackAll[k] &= ~rowAllMask[r].w[k];
      }
    } else {
      openReq.andNotAssign(rowConfMask[r], colWords);
      if (hasHoleLimit)
        openHoles.andNotAssign(rowConfMask[r], colWords);
      const uint16_t s0 = rowShapeCol[r];
      if (s0 < numColumns) {
        const int mi = colToMultiIdx[s0];
        if (mi >= 0) {
          const uint8_t u = ++multiUsed[mi];
          if (u >= colMin[s0])
            openReq.clr(s0);
          if (u >= colMax[s0])
            newMask = andNotCol(dst, newMask, s0);
        }
      }
    }
    rangeUsed += rowRangeWeight[r];
    sol.push_back(r);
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

  /* whether countCol() counts to the end even past a limit above 2: the
   * vector kernels do, the others stop there */
  inline bool countsAll(void) const {
#if BT_TRANSPOSED_X86_SIMD
    return kernel == KernelKind::AVX2 || kernel == KernelKind::AVX512;
#else
    return false;
#endif
  }

  /* Count active rows in c0; when limit <= 2 dispatches to branchless countColCap2.
   * A result of limit or more may be too small, see countsAll(). */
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
    const uint32_t off = rowKillOff[r];
    const uint16_t len = rowKillLen[r];
    if (len == 0) {
      std::memset(out, 0, 64);
      if ((r >> 9) == vi)
        out[(r >> 6) & 7u] |= (uint64_t(1) << (r & 63));
      return;
    }
    std::memcpy(out, colWordsPtr(rowKillCols[off]) + vi * 8, 64);
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512) {
      for (uint16_t j = 1; j < len; j++)
        chunkOrIntoAvx512(out, colWordsPtr(rowKillCols[off + j]) + vi * 8);
      return;
    }
    if (kernel == KernelKind::AVX2) {
      for (uint16_t j = 1; j < len; j++)
        chunkOrIntoAvx2(out, colWordsPtr(rowKillCols[off + j]) + vi * 8);
      return;
    }
#endif
    for (uint16_t j = 1; j < len; j++)
      chunkOrIntoScalar(out, colWordsPtr(rowKillCols[off + j]) + vi * 8);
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

  inline uint32_t findFirstColRow(const Bits & active, uint32_t actMask, unsigned int c0) const {
    uint32_t vm = actMask & colVecMask[c0];
    if (vm == 0)
      return NONE;
    const uint64_t * cb = colWordsPtr(c0);
    while (vm != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
      vm &= vm - 1;
      const uint64_t * aw = &active.w[vi * 8];
      const uint64_t * cw = cb + vi * 8;
      for (unsigned int k = 0; k < 8; k++) {
        const uint64_t x = aw[k] & cw[k];
        if (x != 0)
          return vi * 512u + k * 64u + static_cast<uint32_t>(std::countr_zero(x));
      }
    }
    return NONE;
  }

  inline unsigned int countActiveRowsCap(const Bits & active, uint32_t actMask, unsigned int cap) const {
    unsigned int cnt = 0;
    uint32_t vm = actMask;
    while (vm != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
      vm &= vm - 1;
#if BT_TRANSPOSED_X86_SIMD
      if (hasPopcnt)
        cnt += popcntWordsPopcnt(&active.w[vi * 8], 8);
      else
#endif
      {
        const uint64_t * aw = &active.w[vi * 8];
        for (unsigned int k = 0; k < 8; k++)
          cnt += static_cast<unsigned int>(std::popcount(aw[k]));
      }
      if (cnt > cap)
        return cnt;
    }
    return cnt;
  }

  inline size_t extractAllActiveRowsRaw(const Bits & active, uint32_t actMask, uint32_t * out) const {
    size_t n = 0;
    uint32_t vm = actMask;
    while (vm != 0) {
      const unsigned int vi = static_cast<unsigned int>(std::countr_zero(vm));
      vm &= vm - 1;
      const uint64_t * aw = &active.w[vi * 8];
      const uint32_t base = vi * 512u;
      for (unsigned int k = 0; k < 8; k++) {
        uint64_t x = aw[k];
        const uint32_t wb = base + k * 64u;
        while (x != 0) {
          out[n++] = wb + static_cast<uint32_t>(std::countr_zero(x));
          x &= x - 1;
        }
      }
    }
    return n;
  }

  inline size_t rmFilter(const uint32_t * src, size_t nSrc, uint32_t chosenR,
                         bool killShape, uint32_t * dst, uint64_t * outReach) const {
    const uint64_t * masks = rmMaskBuf.data();
    const uint64_t * rMask = ((hasMultiShape && !killShape) ? rmConfBuf.data() : masks)
                             + static_cast<size_t>(chosenR) * rmStrideWords;
#if BT_TRANSPOSED_X86_SIMD
    if (rmStrideWords == 4u && (kernel == KernelKind::AVX512 || kernel == KernelKind::AVX2))
      return rmFilterAvx2_4(src, nSrc, masks, rMask, dst, outReach);
    if (rmStrideWords == 8u) {
      if (kernel == KernelKind::AVX512)
        return rmFilterAvx512_8(src, nSrc, masks, rMask, dst, outReach);
      if (kernel == KernelKind::AVX2)
        return rmFilterAvx2_8(src, nSrc, masks, rMask, dst, outReach);
    }
    if (rmStrideWords == 16u) {
      if (kernel == KernelKind::AVX512)
        return rmFilterAvx512_16(src, nSrc, masks, rMask, dst, outReach);
      if (kernel == KernelKind::AVX2)
        return rmFilterAvx2_16(src, nSrc, masks, rMask, dst, outReach);
    }
#endif
    for (unsigned int k = 0; k < colWords; k++)
      outReach[k] = 0;
    size_t nDst = 0;
    for (size_t i = 0; i < nSrc; ++i) {
      const uint32_t idx = src[i];
      const uint64_t * rw = masks + static_cast<size_t>(idx) * rmStrideWords;
      uint64_t ov = 0;
      for (unsigned int k = 0; k < colWords; k++)
        ov |= (rw[k] & rMask[k]);
      if (ov == 0) {
        dst[nDst++] = idx;
        for (unsigned int k = 0; k < colWords; k++)
          outReach[k] |= rw[k];
      }
    }
    return nDst;
  }

  /* The rows of src that complete a solution as its last piece, in order:
   * they cover all of openReq, nothing of taken, leave no more holes than
   * allowed and end in the range. rangeUsed counts every piece but the last.
   * dst may be src.
   */
  inline size_t rmLastPiece(const uint32_t * src, size_t nSrc, const uint64_t * taken,
                            const ColMask & openReq, const ColMask & openHoles,
                            unsigned int deadHoles, uint32_t rangeUsed, uint32_t * dst) const {
    const uint64_t * masks = rmMaskBuf.data();
    alignas(64) uint64_t need[kMaxColWords] = {};
    for (unsigned int k = 0; k < colWords; k++)
      need[k] = openReq.w[k];
    size_t n = 0;
    bool done = false;
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512 && rmStrideWords >= 8u) {
      n = rmStrideWords == 8u ? rmLastAvx512<1>(src, nSrc, masks, taken, need, dst)
                              : rmLastAvx512<2>(src, nSrc, masks, taken, need, dst);
      done = true;
    } else if (kernel == KernelKind::AVX512 || kernel == KernelKind::AVX2) {
      n = rmStrideWords == 4u ? rmLastAvx2<1>(src, nSrc, masks, taken, need, dst)
        : rmStrideWords == 8u ? rmLastAvx2<2>(src, nSrc, masks, taken, need, dst)
                              : rmLastAvx2<4>(src, nSrc, masks, taken, need, dst);
      done = true;
    }
#endif
    if (!done) {
      for (size_t i = 0; i < nSrc; i++) {
        const uint32_t idx = src[i];
        const uint64_t * rw = masks + static_cast<size_t>(idx) * rmStrideWords;
        uint64_t bad = 0;
        for (unsigned int k = 0; k < colWords; k++)
          bad |= (rw[k] & taken[k]) | (need[k] & ~rw[k]);
        if (bad == 0)
          dst[n++] = idx;
      }
    }

    const bool checkHoles = hasHoleLimit && deadHoles + openColCount(openHoles) > maxHoles;
    if (!checkHoles && !hasRange)
      return n;
    size_t kept = 0;
    for (size_t i = 0; i < n; i++) {
      const uint32_t idx = dst[i];
      if (checkHoles) {
        ColMask left;
        left.setAndNot(openHoles, rowAllMask[idx], colWords);
        if (deadHoles + openColCount(left) > maxHoles)
          continue;
      }
      if (hasRange) {
        const uint32_t used = rangeUsed + rowRangeWeight[idx];
        if (used < rangeMin || used > rangeMax)
          continue;
      }
      dst[kept++] = idx;
    }
    return kept;
  }

  inline void rmMrv(const uint32_t * act, size_t nAct, const ColMask & openReq,
                    unsigned int & bestC, unsigned int & minS) const {
#if BT_TRANSPOSED_X86_SIMD
    if (kernel == KernelKind::AVX512 && hasAvx512Bw) {
      rmMrvAvx512Bw(act, nAct, rmMaskBuf.data(), rmStrideWords, openReq.w, colWords, bestC, minS);
      return;
    }
    if (kernel == KernelKind::AVX2) {
      rmMrvAvx2(act, nAct, rmMaskBuf.data(), rmStrideWords, openReq.w, colWords, bestC, minS);
      return;
    }
#endif
    uint16_t cnt[kMaxColumns] = {};
    const uint64_t * masks = rmMaskBuf.data();
    for (size_t i = 0; i < nAct; ++i) {
      const uint64_t * rw = masks + static_cast<size_t>(act[i]) * rmStrideWords;
      for (unsigned int w = 0; w < colWords; ++w) {
        uint64_t m = rw[w] & openReq.w[w];
        const unsigned int base = w * 64u;
        while (m != 0) {
          cnt[base + static_cast<unsigned int>(std::countr_zero(m))]++;
          m &= m - 1;
        }
      }
    }
    minS = UINT32_MAX;
    bestC = NONE;
    for (unsigned int w = 0; w < colWords; ++w) {
      uint64_t m = openReq.w[w];
      const unsigned int base = w * 64u;
      while (m != 0) {
        const unsigned int c0 = base + static_cast<unsigned int>(std::countr_zero(m));
        m &= m - 1;
        if (cnt[c0] < minS) {
          minS = cnt[c0];
          bestC = c0;
          if (minS == 0)
            return;
        }
      }
    }
  }

  inline bool propagateRowMajor(uint32_t * rmBuf, size_t & nAct, ColMask & openReq,
                                ColMask & openHoles, uint16_t & deadHoles,
                                uint8_t * multiUsed,
                                uint64_t * openAll4, uint32_t & rangeUsed,
                                std::vector<uint32_t> & sol,
                                unsigned int & bestC, unsigned int & minS,
                                bool & lastPiece, WorkerTT * wtt) const {
    const uint64_t * masks = rmMaskBuf.data();
    uint64_t * trackAll = (!allColsRequired && !hasMultiShape && colWords <= 4u && wtt != nullptr && wtt->active)
                              ? openAll4
                              : nullptr;
    while (true) {
      if (openReq.empty(colWords)) {
        bestC = NONE;
        minS = 0;
        if (hasHoleLimit && static_cast<unsigned int>(deadHoles) + openColCount(openHoles) > maxHoles)
          return false;
        return !hasRange || (rangeUsed >= rangeMin && rangeUsed <= rangeMax);
      }
      if (nAct == 0)
        return false;
      if (sol.size() + 1 == solutionRows) {
        // the active rows overlap nothing placed: only what they cover counts
        alignas(64) const uint64_t nothing[kMaxColWords] = {};
        nAct = rmLastPiece(rmBuf, nAct, nothing, openReq, openHoles, deadHoles, rangeUsed, rmBuf);
        lastPiece = true;
        return nAct != 0;
      }

      uint32_t forcedUr = NONE;
      if (!hasMultiShape) {
        rmMrv(rmBuf, nAct, openReq, bestC, minS);
        if (minS == 0)
          return false;
      } else {
        ColMask openSingle;
        openSingle.setAnd(openReq, singleCopyMask, colWords);
        if (!openSingle.empty(colWords)) {
          rmMrv(rmBuf, nAct, openSingle, bestC, minS);
          if (minS == 0)
            return false;
        } else {
          bestC = NONE;
          minS = UINT32_MAX;
        }
        ColMask openMulti;
        openMulti.setAnd(openReq, multiShapeMask, colWords);
        if (!openMulti.empty(colWords)) {
          uint16_t mCnt[kMaxMultiShapes] = {};
          uint32_t mFirst[kMaxMultiShapes];
          for (unsigned int mi = 0; mi < nMultiShapes; mi++)
            mFirst[mi] = NONE;
          for (size_t i = 0; i < nAct; ++i) {
            const uint32_t idx = rmBuf[i];
            const uint16_t s0 = rowShapeCol[idx];
            if (s0 < numColumns) {
              const int mi = colToMultiIdx[s0];
              if (mi >= 0) {
                if (mCnt[mi] == 0)
                  mFirst[mi] = idx;
                mCnt[mi]++;
              }
            }
          }
          for (unsigned int mi = 0; mi < nMultiShapes; mi++) {
            const unsigned int s0 = multiShapeCols[mi];
            if (!openMulti.test(s0))
              continue;
            const unsigned int need = colMin[s0] - multiUsed[mi];
            const unsigned int cnt = mCnt[mi];
            if (cnt < need)
              return false;
            if (cnt == need) {
              bestC = s0;
              minS = 1;
              forcedUr = mFirst[mi];
              break;
            }
            const unsigned int eff = cnt - need + 1u;
            if (eff < minS) {
              minS = eff;
              bestC = s0;
            }
          }
        }
      }

      if (minS == 1) {
        uint32_t ur = forcedUr;
        if (ur == NONE) {
          const size_t bw = bestC >> 6;
          const uint64_t bb = uint64_t(1) << (bestC & 63);
          for (size_t i = 0; i < nAct; ++i) {
            const uint32_t idx = rmBuf[i];
            if ((masks[static_cast<size_t>(idx) * rmStrideWords + bw] & bb) != 0) {
              ur = idx;
              break;
            }
          }
        }
        if (ur == NONE || (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax))
          return false;
        bool killShape = true;
        if (hasMultiShape) {
          const uint16_t s0 = rowShapeCol[ur];
          if (s0 < numColumns) {
            const int mi = colToMultiIdx[s0];
            if (mi >= 0) {
              const uint8_t u = ++multiUsed[mi];
              if (u >= colMin[s0])
                openReq.clr(s0);
              killShape = (u >= colMax[s0]);
            }
          }
        }
        alignas(64) uint64_t reach[16] = {};
        nAct = rmFilter(rmBuf, nAct, ur, killShape, rmBuf, reach);
        if (!hasMultiShape) {
          openReq.andNotAssign(rowAllMask[ur], colWords);
          if (hasHoleLimit)
            openHoles.andNotAssign(rowAllMask[ur], colWords);
          if (trackAll != nullptr) {
            for (unsigned int k = 0; k < colWords; k++)
              trackAll[k] &= ~rowAllMask[ur].w[k];
          }
        } else {
          openReq.andNotAssign(rowConfMask[ur], colWords);
          if (hasHoleLimit)
            openHoles.andNotAssign(rowConfMask[ur], colWords);
        }
        rangeUsed += rowRangeWeight[ur];
        sol.push_back(ur);
        if (!openReq.empty(colWords)) {
          for (unsigned int k = 0; k < colWords; k++) {
            if ((openReq.w[k] & ~reach[k]) != 0)
              return false;
          }
          if (hasHoleLimit && static_cast<unsigned int>(deadHoles) + openColCount(openHoles) > maxHoles) {
            ColMask newlyDead;
            for (unsigned int k = 0; k < colWords; k++)
              newlyDead.w[k] = openHoles.w[k] & ~reach[k];
            const unsigned int nd = openColCount(newlyDead);
            if (static_cast<unsigned int>(deadHoles) + nd > maxHoles)
              return false;
            if (nd > 0) {
              deadHoles = static_cast<uint16_t>(deadHoles + nd);
              openHoles.andNotAssign(newlyDead, colWords);
              if (deadHoles == maxHoles) {
                for (unsigned int k = 0; k < colWords; k++)
                  openReq.w[k] |= openHoles.w[k];
                openHoles.clear(colWords);
              }
            }
          }
        }
        continue;
      }

      if (wtt != nullptr && wtt->active && wtt->shared != nullptr &&
          wtt->shared->ready.load(std::memory_order_acquire)) {
        if (openColCount(openReq) >= minOpenForTT) {
          const uint64_t * keyPtr = allColsRequired ? openReq.w : openAll4;
          if (wtt->lookup(hashState(keyPtr, rangeUsed), keyPtr, colWords, rangeUsed))
            return false;
        }
      }
      return true;
    }
  }

  /* Fast pure MRV + Unit Propagation with tight-first column ordering.
   * colCnt and counted, when given, receive the row counts it made of the
   * columns still open on return (not in counted: columns only tested for
   * "two or more", and those whose count stopped at a limit), so that
   * propagateCD() need not count them again. */
  inline bool propagateFast(Bits & active, uint32_t & actMask, ColMask & openReq,
                            ColMask & openHoles, uint16_t & deadHoles, uint16_t * holeWitness,
                            uint8_t * multiUsed,
                            uint64_t * openAll4,
                            ColMask & tightHint, uint32_t & rangeUsed,
                            std::vector<uint32_t> & sol,
                            unsigned int & bestC, unsigned int & minS,
                            uint16_t * colCnt = nullptr, ColMask * counted = nullptr) const {
    while (true) {
      if (counted != nullptr)
        counted->clear(colWords);
      if (openReq.empty(colWords)) {
        bestC = NONE;
        minS = 0;
        if (hasHoleLimit && static_cast<unsigned int>(deadHoles) + openColCount(openHoles) > maxHoles)
          return false;
        return !hasRange || (rangeUsed >= rangeMin && rangeUsed <= rangeMax);
      }
      bestC = NONE;
      minS = UINT32_MAX;
      ColMask newTight;
      newTight.clear(colWords);

      auto scanMask = [&](const ColMask & m) -> int {
        if (!hasMultiShape) {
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
              openReq.andNotAssign(rowAllMask[ur], colWords);
              if (hasHoleLimit)
                openHoles.andNotAssign(rowAllMask[ur], colWords);
              if (openAll4 != nullptr) {
                for (unsigned int k = 0; k < colWords; k++)
                  openAll4[k] &= ~rowAllMask[ur].w[k];
              }
              tightHint.andAssign(openReq, colWords);
              rangeUsed += rowRangeWeight[ur];
              sol.push_back(ur);
              return 1;
            }
            if (counted != nullptr && curLim > 2u && (sz < curLim || countsAll())) {
              colCnt[c0] = static_cast<uint16_t>(sz);
              counted->set(c0);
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
        }
        return m.forEachBreak(colWords, [&](unsigned int c0) -> int {
          const unsigned int need = colNeed(c0, multiUsed);
          uint32_t ur = NONE;
          const unsigned int curLim = (minS == UINT32_MAX) ? UINT32_MAX : (minS + need - 1u);
          const unsigned int sz = countCol(active, actMask, c0, curLim, ur);
          if (sz < need)
            return -1;
          if (sz == need) {
            if (need > 1u)
              ur = findFirstColRow(active, actMask, c0);
            if (ur == NONE || (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax))
              return -1;
            actMask = selectRowCm(active, actMask, active, openReq, openHoles,
                                  multiUsed, openAll4, rangeUsed, sol, ur);
            tightHint.andAssign(openReq, colWords);
            return 1;
          }
          if (counted != nullptr && curLim > 2u && (sz < curLim || countsAll())) {
            colCnt[c0] = static_cast<uint16_t>(sz);
            counted->set(c0);
          }
          const unsigned int eff = sz - need + 1u;
          if (eff < minS) {
            minS = eff;
            bestC = c0;
            if (eff <= 4u)
              newTight.set(c0);
          } else if (minS > 2u && eff <= 4u) {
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

      if (hasHoleLimit && static_cast<unsigned int>(deadHoles) + openColCount(openHoles) > maxHoles) {
        ColMask newlyDead;
        newlyDead.clear(colWords);
        int hst = openHoles.forEachBreak(colWords, [&](unsigned int h0) -> int {
          const uint16_t w = holeWitness[h0];
          if (w < nRows && ((active.w[w >> 6] >> (w & 63)) & 1ull) != 0)
            return 0;
          const uint32_t nw = findFirstColRow(active, actMask, h0);
          if (nw != NONE) {
            holeWitness[h0] = static_cast<uint16_t>(nw);
            return 0;
          }
          newlyDead.set(h0);
          if (++deadHoles > maxHoles)
            return -1;
          return 0;
        });
        if (hst < 0) return false;
        openHoles.andNotAssign(newlyDead, colWords);
        if (deadHoles == maxHoles) {
          bool added = false;
          for (unsigned int k = 0; k < colWords; k++) {
            if ((openHoles.w[k] & ~openReq.w[k]) != 0) {
              openReq.w[k] |= openHoles.w[k];
              added = true;
            }
          }
          openHoles.clear(colWords);
          if (added) {
            tightHint.copyFrom(newTight, colWords);
            continue;
          }
        }
      }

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
                   ColMask & openHoles, uint16_t & deadHoles, uint16_t * holeWitness,
                   uint8_t * multiUsed,
                   uint64_t * openAll4,
                   ColMask & tightHint, uint32_t & rangeUsed,
                   std::vector<uint32_t> & sol,
                   unsigned int & bestC, unsigned int & minS,
                   std::vector<uint32_t> & scratchRows,
                   WorkerTT * wtt = nullptr,
                   bool * storeSafe = nullptr,
                   bool * tainted = nullptr,
                   const std::vector<uint32_t> * rootDiscards = nullptr) const {
    uint64_t * trackAll = (!allColsRequired && !hasMultiShape && colWords <= 4u && wtt != nullptr && wtt->active)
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
    uint16_t colCnt[kMaxColumns];
    ColMask counted;
    if (!propagateFast(active, actMask, openReq, openHoles, deadHoles, holeWitness,
                       multiUsed, trackAll, tightHint, rangeUsed, sol, bestC, minS,
                       useCD ? colCnt : nullptr, useCD ? &counted : nullptr))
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

    ColMask dirtyCount;
    dirtyCount.setAndNot(openReq, counted, colWords);
    ColMask cdChecked;
    cdChecked.clear(colWords);

    uint16_t candC[kMaxColumns];
    uint16_t candSz[kMaxColumns];
    uint16_t order[kMaxColumns];

    while (true) {
      if (openReq.empty(colWords)) {
        bestC = NONE;
        minS = 0;
        if (hasHoleLimit && static_cast<unsigned int>(deadHoles) + openColCount(openHoles) > maxHoles)
          return false;
        return !hasRange || (rangeUsed >= rangeMin && rangeUsed <= rangeMax);
      }

      unsigned int curMin = UINT32_MAX;
      ColMask clean;
      clean.setAndNot(openReq, dirtyCount, colWords);
      clean.forEach(colWords, [&](unsigned int c0) {
        const unsigned int need = colNeed(c0, multiUsed);
        const unsigned int eff = (colCnt[c0] >= need) ? (colCnt[c0] - need + 1u) : 0u;
        if (eff < curMin)
          curMin = eff;
      });

      auto scanDirty = [&](const ColMask & m) -> int {
        if (!hasMultiShape) {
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
              openReq.andNotAssign(rowAllMask[ur], colWords);
              if (hasHoleLimit)
                openHoles.andNotAssign(rowAllMask[ur], colWords);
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
        }
        return m.forEachBreak(colWords, [&](unsigned int c0) -> int {
          const unsigned int need = colNeed(c0, multiUsed);
          uint32_t ur = NONE;
          const unsigned int minLim = (curMin == UINT32_MAX) ? UINT32_MAX : (curMin + need - 1u);
          const unsigned int lim = std::max(minLim, maxCD + 1u);
          const unsigned int sz = countCol(active, actMask, c0, lim, ur);
          if (sz < need)
            return -1;
          if (sz == need) {
            if (need > 1u)
              ur = findFirstColRow(active, actMask, c0);
            if (ur == NONE || (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax))
              return -1;
            actMask = selectRowCm(active, actMask, active, openReq, openHoles,
                                  multiUsed, trackAll, rangeUsed, sol, ur);
            tightHint.andAssign(openReq, colWords);
            return 1;
          }
          colCnt[c0] = static_cast<uint16_t>(sz);
          const unsigned int eff = sz - need + 1u;
          if (eff < curMin)
            curMin = eff;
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
        if (!propagateFast(active, actMask, openReq, openHoles, deadHoles, holeWitness,
                           multiUsed, trackAll, tightHint, rangeUsed, sol, bestC, minS,
                           colCnt, &counted))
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
        dirtyCount.setAndNot(openReq, counted, colWords);
        cdChecked.clear(colWords);
        continue;
      }
      ColMask rest;
      rest.setAndNot(dOpen, first, colWords);
      st = scanDirty(rest);
      if (st < 0) return false;
      if (st > 0) {
        if (!propagateFast(active, actMask, openReq, openHoles, deadHoles, holeWitness,
                           multiUsed, trackAll, tightHint, rangeUsed, sol, bestC, minS,
                           colCnt, &counted))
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
        dirtyCount.setAndNot(openReq, counted, colWords);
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
        const unsigned int need = colNeed(c0, multiUsed);
        const unsigned int eff = sz - need + 1u;
        if (eff < minS) {
          minS = eff;
          bestC = c0;
        }
        if (eff <= 4u)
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
        const unsigned int need = colNeed(c0, multiUsed);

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
            const unsigned int nsz = countCol(active, actMask, c0, std::max(minS + need - 1u, maxCD + 1u), ur);
            if (nsz < need)
              return false;
            if (nsz == need) {
              if (need > 1u)
                ur = findFirstColRow(active, actMask, c0);
              if (ur == NONE || (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax))
                return false;
              actMask = selectRowCm(active, actMask, active, openReq, openHoles,
                                    multiUsed, trackAll, rangeUsed, sol, ur);
              tightHint.andAssign(openReq, colWords);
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
        if (nr < need)
          return false;
        if (nr == need) {
          const uint32_t ur = scratchRows[0];
          if (hasRange && rangeUsed + rowRangeWeight[ur] > rangeMax)
            return false;
          actMask = selectRowCm(active, actMask, active, openReq, openHoles,
                                multiUsed, trackAll, rangeUsed, sol, ur);
          tightHint.andAssign(openReq, colWords);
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
                                  rowKillOff.data(), rowKillLen.data(), rowKillCols.data(),
                                  vi * 8, cand, stillActive);
            } else if (kernel == KernelKind::AVX2) {
              hit = cdChunkAvx2(actPtr, colPtr, colBase, colStride,
                                scratchRows.data(), nr,
                                rowKillOff.data(), rowKillLen.data(), rowKillCols.data(),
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
        if (!propagateFast(active, actMask, openReq, openHoles, deadHoles, holeWitness,
                           multiUsed, trackAll, tightHint, rangeUsed, sol, bestC, minS,
                           colCnt, &counted))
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
        dirtyCount.setAndNot(openReq, counted, colWords);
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

  struct CmData {
    Bits active;
    ColMask tightHint;
    CmData() noexcept {}
  };

  struct Frame {
    ColMask openReq;
    ColMask openHoles;
    // only written where the matrix has a use for them, like the masks above
    uint64_t openAll4[4];
    uint8_t multiUsed[kMaxMultiShapes];
    uint32_t actMask = 0;
    uint32_t cmIdx = 0;
    uint32_t rangeUsed = 0;
    uint32_t rowStart = 0;
    uint32_t rowNext = 0;
    uint32_t rowEnd = 0;
    uint32_t rowOrigEnd = 0;
    uint32_t rmStart = 0;
    uint32_t rmEnd = 0;
    uint32_t solMark = 0;     // sol.size() before frame's UP
    uint32_t upSolMark = 0;   // sol.size() after frame's UP (before branch choice)
    uint32_t discardMark = 0; // discards.size() upon entering this frame
    uint64_t startIter = 0;
    uint16_t deadHoles = 0;
    bool hasCm = false;
    bool isRowMajor = false;
    bool isMultiBranch = false;
    bool lastPiece = false;  // the branch rows each complete a solution
    bool started = false;
    bool unconsumedLeaf = false;
    bool skipStore = false;  // true if a solution was found or a branch was donated in this subtree
    bool storeSafe = true;   // true once all rootDiscards are dead without prior tainted CD
    bool tainted = false;    // true if CD eliminated rows while rootDiscards were still alive
    double w = 0.0;
    Frame() noexcept {}
  };

  struct State {
    std::vector<Frame> frames;
    std::vector<CmData> cmPool;
    std::vector<uint32_t> frameRows;
    std::vector<uint32_t> sol;          // selected rows (root seed + UP + choices)
    std::vector<uint32_t> rootDiscards; // discarded rows from the task's starting seed
    std::vector<uint32_t> discards;     // rootDiscards + active ancestor multi-copy sibling discards
    std::vector<uint32_t> scratchRows;
    std::unique_ptr<uint32_t[]> rmPool;
    uint32_t rmCap = 0;
    uint32_t rmTop = 0;
    std::vector<uint16_t> holeWitness;
    double done = 0.0;
    double given = 0.0;

    inline void ensureRmCap(size_t need) {
      if (need <= rmCap)
        return;
      size_t nc = rmCap == 0 ? 4096u : static_cast<size_t>(rmCap) * 2u;
      while (nc < need)
        nc *= 2u;
      auto nb = std::make_unique<uint32_t[]>(nc);
      if (rmTop > 0 && rmPool)
        std::memcpy(nb.get(), rmPool.get(), static_cast<size_t>(rmTop) * sizeof(uint32_t));
      rmPool = std::move(nb);
      rmCap = static_cast<uint32_t>(nc);
    }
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
    st.cmPool.clear();
    if (st.cmPool.capacity() < numColumns + 8)
      st.cmPool.reserve(numColumns + 8);
    st.frameRows.clear();
    st.rmTop = 0;
    st.sol.clear();
    st.rootDiscards.clear();
    st.discards.clear();
    st.done = 0.0;
    st.given = 0.0;

    st.frames.emplace_back();
    st.cmPool.emplace_back();
    Frame & root = st.frames.back();
    CmData & rootCm = st.cmPool.back();
    root.cmIdx = 0;
    root.hasCm = true;
    rootCm.active.copyFrom(initActive, nVec);
    root.actMask = initActMask;
    root.openReq.copyFrom(initReqCols, colWords);
    root.openHoles.copyFrom(initHoleCols, colWords);
    root.deadHoles = 0;
    root.isRowMajor = false;
    root.isMultiBranch = false;
    root.rmStart = root.rmEnd = 0;
    if (hasHoleLimit)
      st.holeWitness.assign(numColumns, 0xFFFFu);
    if (hasMultiShape)
      std::memset(root.multiUsed, 0, nMultiShapes);
    for (unsigned int k = 0; k < 4; k++)
      root.openAll4[k] = initAllCols4[k];
    rootCm.tightHint.clear(colWords);
    root.rangeUsed = 0;
    root.started = false;
    root.unconsumedLeaf = false;
    root.w = 1.0;

    // Track single-copy columns already covered by STEP_SELECT so conflicting selects are REPLAY_INVALID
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
        if (rootCm.active.testBit(r)) {
          rootCm.active.clrBit(r);
          const unsigned int vi = r >> 9;
          if (!chunkNonZeroScalar(&rootCm.active.w[vi * 8]))
            root.actMask &= ~(uint32_t(1) << vi);
        }
        st.rootDiscards.push_back(r);
        st.discards.push_back(r);
      } else if (kind == STEP_SELECT) {
        if (!rootCm.active.testBit(r))
          return REPLAY_INVALID;
        if (!coveredCols.bitAnd(rowConfMask[r], colWords).empty(colWords))
          return REPLAY_INVALID;
        if (hasMultiShape) {
          const uint16_t s0 = rowShapeCol[r];
          if (s0 < numColumns) {
            const int mi = colToMultiIdx[s0];
            if (mi >= 0 && root.multiUsed[mi] >= colMax[s0])
              return REPLAY_INVALID;
          }
        }
        if (hasRange && root.rangeUsed + rowRangeWeight[r] > rangeMax)
          return REPLAY_DEAD;
        coveredCols.orAssign(rowConfMask[r], colWords);
        uint64_t * trackAll = (!hasMultiShape && colWords <= 4u) ? root.openAll4 : nullptr;
        root.actMask = selectRowCm(rootCm.active, root.actMask, rootCm.active,
                                   root.openReq, root.openHoles, root.multiUsed,
                                   trackAll, root.rangeUsed, st.sol, r);
      } else {
        return REPLAY_INVALID;
      }
    }

    root.solMark = static_cast<uint32_t>(st.sol.size());
    root.upSolMark = root.solMark;
    root.discardMark = static_cast<uint32_t>(st.discards.size());
    return REPLAY_OK;
  }

  HuangSeed makeSelectSeed(const State & st, uint32_t discardMark, uint32_t upSolMark,
                           uint32_t extraRow,
                           const uint32_t * extraDiscards = nullptr, size_t nExtraDiscards = 0) const {
    HuangSeed seed;
    seed.prefix.reserve(discardMark + nExtraDiscards + upSolMark + (extraRow != NONE ? 1u : 0u));
    seed.pivotShape.reserve(seed.prefix.capacity());
    for (uint32_t i = 0; i < discardMark; i++) {
      seed.prefix.push_back(rowNodeId[st.discards[i]]);
      seed.pivotShape.push_back(STEP_DISCARD);
    }
    for (size_t i = 0; i < nExtraDiscards; i++) {
      seed.prefix.push_back(rowNodeId[extraDiscards[i]]);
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
      const uint32_t rem = f.rowEnd - f.rowNext;
      const double share = f.w / static_cast<double>(rem);
      const size_t units = TaskUnits::give(*donor.units, donor.rootUnits, share);
      if (units == 0)
        return;
      if (!donor.forced && !donor.pool->claim_work())
        return;

      f.w -= share;
      st.given += share;
      *donor.units -= units;

      const uint32_t donatedIdx = --f.rowEnd;
      const uint32_t donatedRow = st.frameRows[donatedIdx];
      for (size_t j = 0; j <= k; j++)
        st.frames[j].skipStore = true;
      HuangSeed seed = f.isMultiBranch
          ? makeSelectSeed(st, f.discardMark, f.upSolMark, donatedRow,
                           st.frameRows.data() + f.rowStart, donatedIdx - f.rowStart)
          : makeSelectSeed(st, f.discardMark, f.upSolMark, donatedRow);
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
        out.push_back(makeSelectSeed(st, f.discardMark, static_cast<uint32_t>(st.sol.size()), NONE));
        continue;
      }
      if (!f.started) {
        out.push_back(makeSelectSeed(st, f.discardMark, f.solMark, NONE));
        continue;
      }
      if (f.rowNext >= f.rowEnd)
        continue;

      if (f.isMultiBranch) {
        for (uint32_t idx = f.rowNext; idx < f.rowEnd; idx++) {
          out.push_back(makeSelectSeed(st, f.discardMark, f.upSolMark, st.frameRows[idx],
                                       st.frameRows.data() + f.rowStart, idx - f.rowStart));
        }
        continue;
      }

      const uint32_t rem = f.rowEnd - f.rowNext;
      const uint32_t excl = (f.rowNext - f.rowStart) + (f.rowOrigEnd - f.rowEnd);
      if (rem <= 8u || rem <= excl) {
        for (uint32_t idx = f.rowNext; idx < f.rowEnd; idx++)
          out.push_back(makeSelectSeed(st, f.discardMark, f.upSolMark, st.frameRows[idx]));
      } else {
        HuangSeed seed = makeSelectSeed(st, f.discardMark, f.upSolMark, NONE);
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
      ColMask openHoles;
      ColMask tightHint;
      uint8_t multiUsed[kMaxMultiShapes] = {};
      uint16_t deadHoles = 0;
      uint32_t rangeUsed;
      std::vector<uint32_t> discards;
      std::vector<uint32_t> sol;
    };

    std::vector<Pending> frontier;
    {
      Frame & rf = rootSt.frames[0];
      CmData & rcm = rootSt.cmPool[rf.cmIdx];
      Pending p;
      p.active = rcm.active;
      p.actMask = rf.actMask;
      p.openReq = rf.openReq;
      p.openHoles = rf.openHoles;
      p.tightHint = rcm.tightHint;
      if (hasMultiShape)
        std::memcpy(p.multiUsed, rf.multiUsed, nMultiShapes);
      p.deadHoles = rf.deadHoles;
      p.rangeUsed = rf.rangeUsed;
      frontier.push_back(std::move(p));
    }

    auto makeSeed = [&](const std::vector<uint32_t> & discs, const std::vector<uint32_t> & sols) {
      HuangSeed s;
      s.prefix.reserve(discs.size() + sols.size());
      s.pivotShape.reserve(discs.size() + sols.size());
      for (uint32_t d : discs) {
        s.prefix.push_back(rowNodeId[d]);
        s.pivotShape.push_back(STEP_DISCARD);
      }
      for (uint32_t r : sols) {
        s.prefix.push_back(rowNodeId[r]);
        s.pivotShape.push_back(STEP_SELECT);
      }
      return s;
    };

    std::vector<uint32_t> scratch;
    std::vector<uint16_t> genWitness(hasHoleLimit ? numColumns : 0, 0xFFFFu);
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
        const bool ok = propagateCD(cur.active, cur.actMask, cur.openReq,
                                    cur.openHoles, cur.deadHoles, genWitness.data(),
                                    cur.multiUsed, nullptr, cur.tightHint,
                                    cur.rangeUsed, cur.sol, bestC, minS, scratch);
        if (!ok)
          continue;
        if (cur.openReq.empty(colWords)) {
          seeds.push_back(makeSeed(cur.discards, cur.sol));
          continue;
        }
        candRows.clear();
        extractColRows(cur.active, cur.actMask, bestC, candRows);
        if (candRows.empty())
          continue;

        const bool isMulti = (hasMultiShape && colToMultiIdx[bestC] >= 0);
        const unsigned int need = isMulti ? colNeed(bestC, cur.multiUsed) : 1u;
        if (candRows.size() < need)
          continue;
        const size_t validCount = candRows.size() - (need - 1u);
        const size_t limit = std::min<size_t>(validCount, fanout);
        for (size_t k = 0; k < limit; k++) {
          const uint32_t r = candRows[k];
          if (hasRange && cur.rangeUsed + rowRangeWeight[r] > rangeMax)
            continue;
          Pending child;
          child.openReq.copyFrom(cur.openReq, colWords);
          if (hasHoleLimit)
            child.openHoles.copyFrom(cur.openHoles, colWords);
          if (hasMultiShape)
            std::memcpy(child.multiUsed, cur.multiUsed, nMultiShapes);
          child.deadHoles = cur.deadHoles;
          child.rangeUsed = cur.rangeUsed;
          child.discards = cur.discards;
          child.sol = cur.sol;
          child.actMask = selectRowCm(cur.active, cur.actMask, child.active,
                                      child.openReq, child.openHoles, child.multiUsed,
                                      nullptr, child.rangeUsed, child.sol, r);
          if (isMulti && k > 0) {
            for (size_t j = 0; j < k; j++) {
              const uint32_t d = candRows[j];
              child.discards.push_back(d);
              if (child.active.testBit(d)) {
                child.active.clrBit(d);
                const unsigned int vi = d >> 9;
                if (!chunkNonZeroScalar(&child.active.w[vi * 8]))
                  child.actMask &= ~(uint32_t(1) << vi);
              }
            }
          }
          child.tightHint.setAnd(cur.tightHint, child.openReq, colWords);
          next.push_back(std::move(child));
        }
        if (limit < validCount) {
          // Remainder beyond fanout as one DISCARD seed
          HuangSeed s = makeSeed(cur.discards, cur.sol);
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

    for (const auto & p : frontier)
      seeds.push_back(makeSeed(p.discards, p.sol));
    return seeds;
  }

  /* Run the explicit stack until completion (returns true) or stop (returns false).
   * Counter: the two atomic counter types of the interface differ on macOS. */
  template <typename Counter>
  bool run(State & st, const ConsumeCallback & callback, std::stop_token stop,
           Counter & iterations, Donor * donor,
           const Published * published, WorkerTT * wtt = nullptr) const {
    uint64_t localIter = 0;
    uint64_t flushedIter = 0;
    auto flush = [&]() {
      if (localIter > flushedIter) {
        iterations.fetch_add(localIter - flushedIter, std::memory_order_relaxed);
        flushedIter = localIter;
      }
    };

    uint64_t nextPublish = 4096;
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
        if (localIter - flushedIter >= 256)
          flush();
        // a last-piece scan counts without passing here, so no exact multiple
        if (published != nullptr && localIter >= nextPublish) {
          nextPublish = localIter + 4096;
          published->slot->store(taskProgressUnits(st.done, published->rootUnits, *published->units),
                                 std::memory_order_relaxed);
        }
        if (donor != nullptr && localIter >= donor->nextPoll) {
          donor->nextPoll = localIter + donor->interval;
          if (donor->forced || donor->pool->wants_work())
            donateFrame(st, *donor);
        }

        f.solMark = static_cast<uint32_t>(st.sol.size());
        f.discardMark = static_cast<uint32_t>(st.discards.size());
        unsigned int bestC = NONE, minS = 0;
        bool ok = false;
        bool lastPiece = false;
        if (f.isRowMajor) {
          size_t nRm = f.rmEnd - f.rmStart;
          ok = propagateRowMajor(st.rmPool.get() + f.rmStart, nRm, f.openReq,
                                 f.openHoles, f.deadHoles, f.multiUsed,
                                 f.openAll4, f.rangeUsed,
                                 st.sol, bestC, minS, lastPiece, wtt);
          f.rmEnd = f.rmStart + static_cast<uint32_t>(nRm);
          st.rmTop = f.rmEnd;
        } else {
          CmData & cm = st.cmPool[f.cmIdx];
          ok = propagateCD(cm.active, f.actMask, f.openReq,
                           f.openHoles, f.deadHoles, st.holeWitness.data(),
                           f.multiUsed, f.openAll4, cm.tightHint,
                           f.rangeUsed, st.sol, bestC, minS, st.scratchRows, wtt,
                           &f.storeSafe, &f.tainted, &st.rootDiscards);
        }
        if (!ok) {
          if (f.isRowMajor)
            st.rmTop = f.rmStart;
          if (f.hasCm)
            st.cmPool.pop_back();
          st.discards.resize(f.discardMark);
          st.sol.resize(f.solMark);
          st.done += f.w;
          st.frames.pop_back();
          continue;
        }
        if (!lastPiece && f.openReq.empty(colWords)) {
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
          if (f.isRowMajor)
            st.rmTop = f.rmStart;
          if (f.hasCm)
            st.cmPool.pop_back();
          st.discards.resize(f.discardMark);
          st.sol.resize(f.solMark);
          st.done += f.w;
          st.frames.pop_back();
          continue;
        }

        // Hybrid crossover: on hole-limited puzzles, once CD is off (or active
        // rows drop very low), switch this frame and its entire subtree to the
        // L1-resident row-major leaf engine, which gets free reach-based hole
        // dead-end detection and avoids wide column scans over sparse chunks.
        if (!f.isRowMajor && hasHoleLimit) {
          const unsigned int openCnt = openColCount(f.openReq);
          const unsigned int cap = (cdMaxForOpen(openCnt) == 0) ? 512u : 96u;
          CmData & cm = st.cmPool[f.cmIdx];
          const unsigned int nAct = countActiveRowsCap(cm.active, f.actMask, cap);
          if (nAct <= cap) {
            f.rmStart = st.rmTop;
            st.ensureRmCap(static_cast<size_t>(f.rmStart) + nAct);
            const size_t got = extractAllActiveRowsRaw(cm.active, f.actMask, st.rmPool.get() + f.rmStart);
            f.rmEnd = f.rmStart + static_cast<uint32_t>(got);
            st.rmTop = f.rmEnd;
            f.isRowMajor = true;
            if (f.hasCm) {
              st.cmPool.pop_back();
              f.hasCm = false;
            }
          }
        }

        f.lastPiece = lastPiece;
        f.isMultiBranch = !lastPiece && hasMultiShape && colToMultiIdx[bestC] >= 0;
        const unsigned int branchNeed = f.isMultiBranch ? colNeed(bestC, f.multiUsed) : 1u;
        f.upSolMark = static_cast<uint32_t>(st.sol.size());
        f.rowStart = static_cast<uint32_t>(st.frameRows.size());
        if (lastPiece) {
          st.frameRows.insert(st.frameRows.end(), st.rmPool.get() + f.rmStart, st.rmPool.get() + f.rmEnd);
        } else if (f.isRowMajor) {
          const uint64_t * masks = rmMaskBuf.data();
          const size_t bw = bestC >> 6;
          const uint64_t bb = uint64_t(1) << (bestC & 63);
          const uint32_t * rmP = st.rmPool.get();
          const unsigned int target = (!f.isMultiBranch && minS < 255u) ? minS : UINT32_MAX;
          if (target != UINT32_MAX) {
            const size_t baseSz = st.frameRows.size();
            st.frameRows.resize(baseSz + target);
            uint32_t * wp = st.frameRows.data() + baseSz;
            unsigned int found = 0;
            for (uint32_t i = f.rmStart; i < f.rmEnd; ++i) {
              const uint32_t idx = rmP[i];
              if ((masks[static_cast<size_t>(idx) * rmStrideWords + bw] & bb) != 0) {
                wp[found++] = idx;
                if (found == target)
                  break;
              }
            }
            st.frameRows.resize(baseSz + found);
          } else {
            for (uint32_t i = f.rmStart; i < f.rmEnd; ++i) {
              const uint32_t idx = rmP[i];
              if ((masks[static_cast<size_t>(idx) * rmStrideWords + bw] & bb) != 0)
                st.frameRows.push_back(idx);
            }
          }
        } else {
          extractColRows(st.cmPool[f.cmIdx].active, f.actMask, bestC, st.frameRows);
        }
        f.rowNext = f.rowStart;
        const uint32_t rawEnd = static_cast<uint32_t>(st.frameRows.size());
        const uint32_t rawCnt = rawEnd - f.rowStart;
        f.rowEnd = (rawCnt >= branchNeed) ? (rawEnd - (branchNeed - 1u)) : f.rowStart;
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
        if (f.isRowMajor)
          st.rmTop = f.rmStart;
        if (f.hasCm)
          st.cmPool.pop_back();
        st.frameRows.resize(f.rowStart);
        st.discards.resize(f.discardMark);
        st.sol.resize(f.solMark);
        st.done += f.w;
        st.frames.pop_back();
        continue;
      }

      if (f.isMultiBranch && f.rowNext > f.rowStart) {
        const uint32_t rPrev = st.frameRows[f.rowNext - 1];
        st.discards.push_back(rPrev);
        if (f.isRowMajor) {
          uint32_t * rmP = st.rmPool.get();
          for (uint32_t i = f.rmStart; i < f.rmEnd; ++i) {
            if (rmP[i] == rPrev) {
              rmP[i] = rmP[--f.rmEnd];
              st.rmTop = f.rmEnd;
              break;
            }
          }
        } else {
          CmData & cm = st.cmPool[f.cmIdx];
          if (cm.active.testBit(rPrev)) {
            cm.active.clrBit(rPrev);
            const unsigned int vi = rPrev >> 9;
            if (!chunkNonZeroScalar(&cm.active.w[vi * 8]))
              f.actMask &= ~(uint32_t(1) << vi);
          }
        }
      }

      const uint32_t r = st.frameRows[f.rowNext++];
      const uint32_t rem = f.rowEnd - (f.rowNext - 1);
      const double childW = f.w / static_cast<double>(rem);
      f.w -= childW;

      if (hasRange && f.rangeUsed + rowRangeWeight[r] > rangeMax) {
        st.done += childW;
        continue;
      }

      if (f.lastPiece) {
        for (Frame & anc : st.frames)
          anc.skipStore = true;
        solNodes.clear();
        for (uint32_t s : st.sol)
          solNodes.push_back(rowNodeId[s]);
        solNodes.push_back(rowNodeId[r]);
        flush();
        bool consumed = false;
        const bool cont = callback(solNodes, consumed);
        if (!consumed) {
          // still this frame's: salvageState() saves it with the rows after it
          f.rowNext--;
          f.w += childW;
          return false;
        }
        if (!cont)
          halt = true;
        st.done += childW;
        continue;
      }

      if (f.isRowMajor) {
        ColMask cOpenReq;
        ColMask cOpenHoles;
        uint8_t cMultiUsed[kMaxMultiShapes];
        uint16_t cDeadHoles = f.deadHoles;
        bool killShape = true;
        if (!hasMultiShape) {
          cOpenReq.setAndNot(f.openReq, rowAllMask[r], colWords);
          if (hasHoleLimit)
            cOpenHoles.setAndNot(f.openHoles, rowAllMask[r], colWords);
        } else {
          std::memcpy(cMultiUsed, f.multiUsed, nMultiShapes);
          cOpenReq.setAndNot(f.openReq, rowConfMask[r], colWords);
          if (hasHoleLimit)
            cOpenHoles.setAndNot(f.openHoles, rowConfMask[r], colWords);
          const uint16_t s0 = rowShapeCol[r];
          if (s0 < numColumns) {
            const int mi = colToMultiIdx[s0];
            if (mi >= 0) {
              const uint8_t u = ++cMultiUsed[mi];
              if (u >= colMin[s0])
                cOpenReq.clr(s0);
              killShape = (u >= colMax[s0]);
            }
          }
        }
        const uint32_t pStart = f.rmStart;
        const size_t nParent = f.rmEnd - pStart;
        const uint32_t cStart = st.rmTop;
        st.ensureRmCap(static_cast<size_t>(cStart) + nParent);

        if (st.sol.size() + 2 == solutionRows) {
          // One piece is left after r: find all of them in one pass over this
          // frame's rows, and push a frame only when there are any.
          localIter++;
          const uint64_t * taken = ((hasMultiShape && !killShape) ? rmConfBuf.data() : rmMaskBuf.data())
                                   + static_cast<size_t>(r) * rmStrideWords;
          const uint32_t used = f.rangeUsed + rowRangeWeight[r];
          const size_t n = rmLastPiece(st.rmPool.get() + pStart, nParent, taken, cOpenReq, cOpenHoles,
                                       cDeadHoles, used, st.rmPool.get() + cStart);
          if (n == 0) {
            st.done += childW;
            continue;
          }
          st.sol.push_back(r);
          st.frames.emplace_back();
          Frame & child = st.frames[top + 1];
          child.isRowMajor = true;
          child.lastPiece = true;
          child.started = true;
          child.rmStart = child.rmEnd = cStart;
          child.solMark = child.upSolMark = static_cast<uint32_t>(st.sol.size());
          child.discardMark = static_cast<uint32_t>(st.discards.size());
          child.startIter = localIter;
          child.rangeUsed = used;
          child.w = childW;
          child.rowStart = child.rowNext = static_cast<uint32_t>(st.frameRows.size());
          st.frameRows.insert(st.frameRows.end(), st.rmPool.get() + cStart, st.rmPool.get() + cStart + n);
          child.rowEnd = child.rowOrigEnd = static_cast<uint32_t>(st.frameRows.size());
          child.openReq.copyFrom(cOpenReq, colWords);
          continue;
        }
        alignas(64) uint64_t reach[16] = {};
        const size_t nChild = rmFilter(st.rmPool.get() + pStart, nParent, r, killShape,
                                       st.rmPool.get() + cStart, reach);
        bool dead = false;
        if (!cOpenReq.empty(colWords)) {
          for (unsigned int k = 0; k < colWords; k++) {
            if ((cOpenReq.w[k] & ~reach[k]) != 0) {
              dead = true;
              break;
            }
          }
          if (!dead && hasHoleLimit && static_cast<unsigned int>(cDeadHoles) + openColCount(cOpenHoles) > maxHoles) {
            ColMask newlyDead;
            for (unsigned int k = 0; k < colWords; k++)
              newlyDead.w[k] = cOpenHoles.w[k] & ~reach[k];
            const unsigned int nd = openColCount(newlyDead);
            if (static_cast<unsigned int>(cDeadHoles) + nd > maxHoles) {
              dead = true;
            } else if (nd > 0) {
              cDeadHoles = static_cast<uint16_t>(cDeadHoles + nd);
              cOpenHoles.andNotAssign(newlyDead, colWords);
              if (cDeadHoles == maxHoles) {
                for (unsigned int k = 0; k < colWords; k++)
                  cOpenReq.w[k] |= cOpenHoles.w[k];
                cOpenHoles.clear(colWords);
              }
            }
          }
        }
        if (dead) {
          st.done += childW;
          continue;
        }
        st.rmTop = cStart + static_cast<uint32_t>(nChild);
        st.sol.push_back(r);
        st.frames.emplace_back();
        Frame & parent = st.frames[top];
        Frame & child = st.frames[top + 1];
        child.hasCm = false;
        child.isRowMajor = true;
        child.isMultiBranch = false;
        child.rmStart = cStart;
        child.rmEnd = st.rmTop;
        child.openReq.copyFrom(cOpenReq, colWords);
        if (hasHoleLimit)
          child.openHoles.copyFrom(cOpenHoles, colWords);
        if (hasMultiShape)
          std::memcpy(child.multiUsed, cMultiUsed, nMultiShapes);
        child.deadHoles = cDeadHoles;
        if (!allColsRequired && ttAllowed && wtt->active) {
          for (unsigned int k = 0; k < colWords; k++)
            child.openAll4[k] = parent.openAll4[k] & ~rowAllMask[r].w[k];
        }
        child.rangeUsed = parent.rangeUsed + rowRangeWeight[r];
        child.solMark = static_cast<uint32_t>(st.sol.size());
        child.discardMark = static_cast<uint32_t>(st.discards.size());
        child.w = childW;
        child.started = false;
        child.unconsumedLeaf = false;
        child.storeSafe = parent.storeSafe;
        child.tainted = parent.tainted;
        continue;
      }

      // Push child frame (note: emplace_back may reallocate st.frames/cmPool, so copy refs carefully)
      st.frames.emplace_back();
      st.cmPool.emplace_back();
      Frame & parent = st.frames[top];
      Frame & child = st.frames[top + 1];
      child.hasCm = true;
      child.cmIdx = static_cast<uint32_t>(st.cmPool.size() - 1);
      child.isRowMajor = false;
      child.isMultiBranch = false;
      child.rmStart = child.rmEnd = 0;
      child.openReq.copyFrom(parent.openReq, colWords);
      if (hasHoleLimit)
        child.openHoles.copyFrom(parent.openHoles, colWords);
      if (hasMultiShape)
        std::memcpy(child.multiUsed, parent.multiUsed, nMultiShapes);
      child.deadHoles = parent.deadHoles;
      child.rangeUsed = parent.rangeUsed;
      uint64_t * cTrackAll = nullptr;
      if (!allColsRequired && ttAllowed && wtt->active) {
        for (unsigned int k = 0; k < colWords; k++)
          child.openAll4[k] = parent.openAll4[k];
        cTrackAll = child.openAll4;
      }
      CmData & pCm = st.cmPool[parent.cmIdx];
      CmData & cCm = st.cmPool[child.cmIdx];
      child.actMask = selectRowCm(pCm.active, parent.actMask, cCm.active,
                                  child.openReq, child.openHoles, child.multiUsed,
                                  cTrackAll, child.rangeUsed, st.sol, r);
      cCm.tightHint.setAnd(pCm.tightHint, child.openReq, colWords);
      child.solMark = static_cast<uint32_t>(st.sol.size());
      child.discardMark = static_cast<uint32_t>(st.discards.size());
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
