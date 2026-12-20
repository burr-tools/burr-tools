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
#ifndef __TRANSPOSED_BIT_COVER_H__
#define __TRANSPOSED_BIT_COVER_H__

#include "simd_huang_cover.h"

#include <memory>

/**
 * Column-major (transposed) bit-parallel exact-cover engine for assembler 1.
 *
 * Designed for tall, sparse exact-cover matrices (rows >> cols) where every
 * non-range column has max == 1 (min in {0, 1}, no holes/variable voxels):
 * each column stores a bitset over all placement rows, and the active row set
 * lives in a compact stack-allocated bitset (256 B - 2 KB).
 *
 * Compared to row-major SimdHuangCover (which scans O(active_rows) per node),
 * this engine touches only O(open_cols) small L2-resident column bitsets,
 * short-circuits MRV counting via a branchless 0/1/>=2 check whenever minS == 2,
 * and supports tiered Constructive Disjunction (eliminating active rows that
 * conflict with every remaining choice of a small required column).
 *
 * Seeds use explicit row decisions (STEP_DISCARD = 0, STEP_SELECT = 1), so
 * donations and saved search remainders are independent of Constructive
 * Disjunction and vector ISA settings.
 */
namespace transposed_cover {

  /** Hard matrix limits for TransposedBitCover. */
  inline constexpr unsigned int kMaxColumns = 1024;
  inline constexpr unsigned int kMaxRows    = 16384;

  /** Crossover heuristic: tall sparse matrices where column-major beats
   *  row-major SimdHuangCover (rows >= kMinRows && rows >= kMinRatio * cols). */
  inline constexpr unsigned int kMinRows  = 512;
  inline constexpr unsigned int kMinRatio = 8;

  /** Step kinds stored in HuangSeed::pivotShape for TransposedBitCover. */
  inline constexpr uint8_t STEP_DISCARD = 0;
  inline constexpr uint8_t STEP_SELECT  = 1;

}

/** Factory selecting the smallest row-count tier (2048, 4096, 8192, or 16384 rows). */
std::unique_ptr<ISimdHuangCover> createTransposedBitCover(
  unsigned int num_columns,
  unsigned int num_shapes,
  uint64_t estimated_rows,
  const solverSettings_t & settings
);

#endif
