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
#ifndef __DISASSEMBLER_A_H__
#define __DISASSEMBLER_A_H__

#include "disassembler.h"
#include "movementanalysator.h"

#include <atomic>
#include <vector>
#include <memory>

class grouping_c;
class problem_c;
class disassemblerNode_c;
class assembly_c;

/**
 * this class is a base-class for disassemblers.
 *
 * It provides common functionality for all disassemblers.
 * This is mainly bookkeeping of disassemblerNode_c objects
 *
 * the space grid dependent information is collected from movementCache classes.
 * those are like the assemblerFrontends for the assembler (a bit more complicated
 * though)
 *
 * All that the real disassemblers need to to is implement the disassemble_rec function
 * which analyses one piece of the puzzle until it falls apart
 */
class disassembler_a_c : public disassembler_c {

  private:

    /**
     * the problem we solve
     */
    const problem_c & puzzle;

    /**
     * For grouping pieces
     */
    std::unique_ptr<grouping_c> groups;

    /**
     * Converts piece number to the corresponding shape number.
     *
     * These are needed for the grouping functions
     */
    std::vector<unsigned short> piece2shape;

    /**
     * the movement analysator we use.
     *
     * The movement analysator will return the possible moves from a given position
     */
    std::unique_ptr<movementAnalysator_c> analyse;

    unsigned short subProbGroup(const disassemblerNode_c * st, const std::vector<unsigned int> & pn, bool cond);
    bool subProbGrouping(const std::vector<unsigned int> & pn);

    /** the disassembly along the path to the separation st, with the disassemblies of its halves */
    separation_c * buildSeparation(const disassemblerNode_c * st, const std::vector<unsigned int> & pieces,
                                   separation_c * left, separation_c * remove);

    separation_c * checkSubproblem(int pieceCount, const std::vector<unsigned int> & pieces, const disassemblerNode_c * st, bool left, bool * ok);

  protected:

    /** start analysing the position given in the disassemblerNode */
    void init_find(disassemblerNode_c * nd, const std::vector<unsigned int> & pieces) {
      analyse->init_find(nd, pieces);
    }

    /** get one possible next position for the currently running analysis */
    disassemblerNode_c * find(void) { return analyse->find(); }

    /**
     * Analyse a sub-problem.
     *
     * once a separating node has been found by the disassemble_rec function,
     * it should call this function to analyse the sub-problems
     */
    separation_c * checkSubproblems(const disassemblerNode_c * st, const std::vector<unsigned int> &pieces);

    /**
     * One part of a separation as a problem of its own: the pieces that
     * stay (removed false) or leave (true), where they were just before.
     * The caller owns the reference to the start node returned.
     */
    disassemblerNode_c * subProblem(const disassemblerNode_c * st, const std::vector<unsigned int> & pieces,
                                    bool removed, std::vector<unsigned int> & subPieces);

    /** True if the part is solved as it is: one piece, or pieces of one group. */
    bool isSolvedPart(const disassemblerNode_c * st, const std::vector<unsigned int> & pieces, bool removed);

    /** The separation st with the given disassemblies of its parts (null for solved ones). */
    std::unique_ptr<separation_c> joinParts(const disassemblerNode_c * st, const std::vector<unsigned int> & pieces,
                                            std::unique_ptr<separation_c> stays, std::unique_ptr<separation_c> leaves);

    /** Disassemble a whole assembly: disassemble_rec, and whatever a disassembler does to improve on it. */
    virtual separation_c * disassembleAll(const std::vector<unsigned int> & pieces, disassemblerNode_c * start) {
      return disassemble_rec(pieces, start);
    }

    /** True if pieces that do not come apart can be fine, as they belong to one group. */
    bool hasPieceGroups(void) const;

    /** this function must be implemented by the real disassemblers */
    virtual separation_c * disassemble_rec(const std::vector<unsigned int> & pieces, disassemblerNode_c * start) = 0;

    /** Told to stop (setStop): disassemble_rec then gives up at once and
     *  returns null. Checked once per node the search expands. */
    bool stopRequested(void) {
      if (stopFlag && stopFlag->load(std::memory_order_relaxed))
        wasStopped = true;
      return wasStopped;
    }

  public:

    /**
     * construct the disassembler for this concrete problem.
     * The problem can not be changed, once you done that but
     * you can analyse many assemblies for disassembability.
     * Rotation moves are considered iff rotationContext is given (see
     * rotationContextFor); it is shared by all disassemblers of a solve.
     * The settings choose the movement analysis kernels.
     */
    disassembler_a_c(const problem_c & puz, const solverSettings_t & settings,
                     std::shared_ptr<rotationContext_c> rotationContext = nullptr);
    ~disassembler_a_c(void);

    /** True if this disassembler considers rotation moves. */
    bool rotationMoves(void) const { return analyse->getRotationContext() != nullptr; }

    /**
     * Disassemble an assembly of the puzzle.
     *
     * Because we can only have or don't have a disassembly sequence
     * we don't need the same complicated call-back interface. The function
     * returns either the disassembly sequence or a null pointer.
     * you need to take care of deleting the disassembly sequence after
     * doing with it whatever you want.
     */
    std::unique_ptr<separation_c> disassemble(const assembly_c * assembly) override;

    /**
     * A flag another thread sets to cut disassemble() short; null (the
     * default) for never. A call cut short returns null, as one that finds
     * no way apart does, and stopped() then says which it was: the caller
     * drops such a result, it says nothing about the assembly. The flag
     * must outlive the calls.
     */
    void setStop(const std::atomic<bool> * flag) { stopFlag = flag; }

    /** the last disassemble() was cut short by the stop flag */
    bool stopped(void) const { return wasStopped; }

  private:

    const std::atomic<bool> * stopFlag = nullptr;
    bool wasStopped = false;

    // no copying and assigning
    disassembler_a_c(const disassembler_a_c&);
    void operator=(const disassembler_a_c&);
};

#endif
