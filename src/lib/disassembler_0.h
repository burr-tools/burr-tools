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
  separation_c * disassemble_rec(const std::vector<unsigned int> & pieces, disassemblerNode_c * start);

public:

  disassembler_0_c(std::shared_ptr<const solverSpec_t> puz, const solverSettings_t & settings,
                   std::shared_ptr<rotationContext_c> rotationContext = nullptr,
                   std::shared_ptr<movementCache_c> sharedCache = nullptr) :
    disassembler_a_c(std::move(puz), settings, std::move(rotationContext), std::move(sharedCache)) { }
  ~disassembler_0_c() { }

private:

  // no copying and assigning
  disassembler_0_c(const disassembler_0_c&);
  void operator=(const disassembler_0_c&);
};

#endif
