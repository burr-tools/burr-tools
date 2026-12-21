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
#ifndef __MOVE_GROUPS_H__
#define __MOVE_GROUPS_H__

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct solverSettings_t;

/**
 * Which pieces have to move together.
 *
 * Holds for every pair of pieces and every direction how far the one gets
 * before it hits the other. When a piece moves by some steps, every piece it
 * would hit on the way comes along, and what that one hits, and so on: the
 * pieces reachable over all gaps smaller than the move. Those are bit masks
 * here, one vector compare per piece, so a group costs a few cycles.
 *
 * Bill Cutler's algorithm first turns the gaps into shortest distances over
 * all pieces (movementAnalysator_c::closureFull). That does not change which
 * pieces are reached: a distance is smaller than the move only when each gap
 * it is the sum of is, too. So it is left out here.
 */
class moveGroups_c {

  public:

    /** more pieces than this do not fit into the masks */
    static constexpr unsigned int MAX_PIECES = 64;

    /** the kernels compare signed 16 bit values. Longer moves than this do
     *  not fit into a disassemblerNode_c, so gaps are cut off here. */
    static constexpr unsigned int MAX_STEP = 0x7FFF;

    /** for up to pieces pieces (at most MAX_PIECES are used) and dirs
     *  directions, the opposite ones not counted */
    moveGroups_c(unsigned int pieces, unsigned int dirs, const solverSettings_t & settings);

    /** how far piece i gets before it hits piece j, one value per direction */
    void setGaps(unsigned int i, unsigned int j, const unsigned int * values);

    /** the gaps are those of a new state with n pieces */
    void newState(unsigned int n);

    /**
     * The pieces that move, as bits, when piece moves by step in direction
     * dir (2 * d, + 1 for the opposite of d), or 0 when they are more than
     * half of all.
     */
    uint64_t group(unsigned int piece, unsigned int dir, unsigned int step);

    /** The vector instructions in use, for tests and benchmarks. */
    const char * kernelName(void) const;

  private:

    /* the groups of all pieces for one direction and step: from the rows of
     * gaps, stride entries apart, for n pieces */
    using kernel_t = void (*)(const uint16_t * gaps, unsigned int stride, unsigned int n,
                              unsigned int step, unsigned int most, uint64_t * groups);
    kernel_t kernel;

    unsigned int pieceNumber, directions, stride;
    unsigned int n = 0;

    /* [dir][piece][other]: how far piece gets in that direction before it
     * hits other. The gaps of a direction and its opposite are each other's
     * transposition. Rows are padded for the vectors. */
    struct alignas(64) line_t { uint16_t v[32]; };
    std::vector<line_t> gaps;
    uint16_t * row(unsigned int dir, unsigned int piece) {
      return gaps.data()->v + ((size_t)dir * pieceNumber + piece) * stride;
    }

    /* the groups of the state, made when first asked for: per direction for
     * removals, one slot each for the first steps and one for all others */
    static constexpr unsigned int SLOTS = 5;
    struct slot_t {
      unsigned int step = 0;  ///< 0: empty
      uint64_t groups[MAX_PIECES];
    };
    std::vector<slot_t> slots;
};

#endif
