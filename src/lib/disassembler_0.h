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
#ifndef __DISASSEMBLER_0_H__
#define __DISASSEMBLER_0_H__

#include "disassembler_a.h"
#include "solver_config.h"

#include <map>
#include <memory>
#include <utility>
#include <vector>

class separation_c;

class disassemblerNode_c;

/**
 * This class is a disassembler especially tuned for simple analysis
 *
 * All involved steps are of size one. This enables us to use a simple
 * tree search instead of A* which would normally be required for
 * a graph search
 */
class disassembler_0_c : public disassembler_a_c {

private:

  /**
   * The real disassembly routine.
   *
   * It separates the puzzle into 2 parts
   * and gets called recursively with each subpart to disassemble
   *
   * the return is the disassembly tree for that part
   *
   * pieces contains the names of all the pieces that are still inside the
   * subpuzzle puzzle, start defines the starting position of these pieces
   */
  separation_c * disassemble_rec(const std::vector<unsigned int> & pieces, disassemblerNode_c * start) override;

  /**
   * The best disassembly. disassemble_rec takes the first separation it
   * finds; which one that is depends on the order and the orientation of the
   * pieces, and another one as short can make the later steps shorter.
   *
   * If the puzzle comes apart never depends on that choice: all moves can be
   * undone, so either all separations leave parts that come apart or none
   * does (allOrNone). Piece groups, which are used up on the way, and
   * rotation moves, which are searched within limits, are not that simple:
   * there disassemble_rec decides and its disassembly is only improved on.
   */
  separation_c * disassembleAll(const std::vector<unsigned int> & pieces, disassemblerNode_c * start) override;

  /** one counted reference to a node */
  struct release_t { void operator()(disassemblerNode_c * n) const; };
  using nodeRef = std::unique_ptr<disassemblerNode_c, release_t>;

  /** the lengths of the steps in the order disassembly_c::compare looks at them */
  using level_t = std::vector<unsigned int>;

  /** what a disassembly must not be worse than: level[from...]; null level: no limit */
  struct bound_t {
    const level_t * level = nullptr;
    size_t from = 0;
    bool orEqual = false;
  };

  /** one part of separations that take out the same pieces */
  struct part_t {
    std::vector<unsigned int> pieces;
    std::vector<nodeRef> starts;             ///< where the pieces can be, each place once
    std::vector<std::vector<size_t>> from;   ///< per start, the separations it is from
  };

  /**
   * What is known about taking some pieces apart from any of several start
   * positions, which count as equally far. Different orders of taking pieces
   * out lead to the same remainders again and again.
   */
  struct known_t {
    std::vector<unsigned int> pieces;
    std::vector<nodeRef> starts;

    std::vector<nodeRef> separations;   ///< all the shortest ones, until best is there
    unsigned int length = 0;            ///< states up to these, 0: not found yet
    unsigned int atLeast = 0;           ///< what length must be at least
    bool impossible = false;

    std::unique_ptr<separation_c> best; ///< the best disassembly, if found
    size_t bestStart = 0;               ///< the start it begins at
    level_t level;                      ///< its level
    level_t notBelow;                   ///< without best: the best level is not below this,
    bool notEqual = false;              ///< nor equal
  };

  /** a disassembly and the index of the separation its first step ends in */
  struct improved_t {
    std::unique_ptr<separation_c> tree;
    size_t separation = 0;
  };

  /** the part of the given separations that is removed or stays */
  part_t partOf(const std::vector<unsigned int> & pieces, const std::vector<nodeRef> & separations,
                const std::vector<size_t> & of, bool removed);

  known_t & lookup(const part_t & part);

  /** a copy of k.best that begins at one of the starts of the part, and which */
  std::pair<std::unique_ptr<separation_c>, size_t> placed(const known_t & k, const part_t & part);

  /** find k.separations; false if their length is above longest */
  bool findSeparations(known_t & k, unsigned int longest);

  /** find k.best; false if there is none within the bound */
  bool improve(known_t & k, const bound_t & bound);

  /** the best disassembly whose first step ends in one of these separations, all of the same length */
  improved_t bestOf(const std::vector<unsigned int> & pieces, const std::vector<nodeRef> & separations, const bound_t & bound);

  /** the separations possible from node, which init_find was called for (and find() any number of times) */
  void collectSeparations(std::vector<nodeRef> & into);

  /** what the first level of disassemble_rec leaves for disassembleAll */
  struct ties_t {
    std::vector<nodeRef> separations;   ///< found at the node of the first one
    std::vector<nodeRef> front;         ///< nodes as far as that one, not looked at
    bool only = false;                  ///< stop there, the rest is not needed
  };

  const bool compareTies;
  const bool allOrNone;          ///< see disassembleAll
  ties_t * keepTies = nullptr;   ///< set for the first level only
  /** by pieces and start positions, for one assembly */
  std::map<std::vector<int>, std::unique_ptr<known_t>> known;

public:

  disassembler_0_c(const problem_c & puz, const solverSettings_t & settings,
                   std::shared_ptr<rotationContext_c> rotationContext = nullptr) :
    disassembler_a_c(puz, settings, std::move(rotationContext)),
    compareTies(settings.disassemblerTies), allOrNone(!hasPieceGroups() && !rotationMoves()) { }
  ~disassembler_0_c() { }

private:

  // no copying and assigning
  disassembler_0_c(const disassembler_0_c&);
  void operator=(const disassembler_0_c&);
};

#endif
