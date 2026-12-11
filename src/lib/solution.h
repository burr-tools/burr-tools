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
#ifndef __SOLUTION_H__
#define __SOLUTION_H__

#include <cstdint>
#include <memory>
#include <optional>

class assembly_c;
class separation_c;
class separationInfo_c;
namespace pugi { class xml_node; }
class xmlWriter_c;
class gridType_c;
class disassembly_c;

/**
 * What was proven about the play a disassembly with rotation moves needs
 * (optimizeTurns, burrTxt -P): it works at play `upper`, and some turn is
 * impossible below `lower` for the motions the planner searches. Both hold
 * at the bevel `bevel`, the problem's at the time.
 *
 * With hasBevel, the same for the bevel at the play `bevelPlay` (the
 * problem's at the time): it works with bevel `bevelUpper`, some turn is
 * impossible with less than `bevelLower`.
 */
struct solutionPlay_t {
  double upper = 0;
  double lower = 0;
  double bevel = 0;
  bool hasBevel = false;
  double bevelUpper = 0;
  double bevelLower = 0;
  double bevelPlay = 0;
};

/**
 * This class stores the information for one solution for a
 * problem.
 */
class solution_c
{
  /* the assembly contains the pieces so that they
   * do assemble into the result shape */
  std::unique_ptr<assembly_c> assembly;

  /* the disassembly tree, only not NULL, if we
   * have disassembled the puzzle
   */
  std::unique_ptr<separation_c> tree;

  /* if no separation is given, maybe we have a separationInfo
   * that contains only some of the information of a full separation
   * but requires a lot less memory
   */
  std::unique_ptr<separationInfo_c> treeInfo;

  /* as it is now possible to not save all solutions
   * it might be useful to know the exact number and sequence
   * how solutions were found
   *
   * solutionNum is 0, when no disassembly is known
   */
  unsigned int assemblyNum;
  unsigned int solutionNum;

  /* the play the disassembly was measured to need, if it was */
  std::optional<solutionPlay_t> play;

public:

  /** create a solution with a proper separation */
  solution_c(std::unique_ptr<assembly_c> assm, unsigned int assmNum, std::unique_ptr<separation_c> t, unsigned int solNum);
  solution_c(assembly_c * assm, unsigned int assmNum, separation_c * t, unsigned int solNum);

  /** create a solution with only separation information */
  solution_c(std::unique_ptr<assembly_c> assm, unsigned int assmNum, std::unique_ptr<separationInfo_c> ti, unsigned int solNum);
  solution_c(assembly_c * assm, unsigned int assmNum, separationInfo_c * ti, unsigned int solNum);

  /** create a solution with assembly only, no disassembly */
  solution_c(std::unique_ptr<assembly_c> assm, unsigned int assmNum);
  solution_c(assembly_c * assm, unsigned int assmNum);

  solution_c(solution_c &&) noexcept;
  solution_c & operator=(solution_c &&) noexcept;

  /** load a solution from file */
  solution_c(const pugi::xml_node & node, unsigned int pieces, const gridType_c * gt);

  ~solution_c(void);

  /** save the solution to the XML file */
  void save(xmlWriter_c & xml) const;

  /** get the assembly from this solution, it will always be not NULL */
  assembly_c * getAssembly(void) { return assembly.get(); }
  const assembly_c * getAssembly(void) const { return assembly.get(); }

  /** get the full disassembly or 0 if there is none */
  separation_c * getDisassembly(void) { return tree.get(); }
  const separation_c * getDisassembly(void) const { return tree.get(); }

  /** get either the disassembly or the disassembly information or nothing */
  disassembly_c * getDisassemblyInfo(void);
  const disassembly_c * getDisassemblyInfo(void) const;

  /** get the assembly number */
  unsigned int getAssemblyNumber(void) const { return assemblyNum; }
  /** get the solution number (0 if this solution has no disassembly */
  unsigned int getSolutionNumber(void) const { return solutionNum; }

  /** the play the disassembly needs, if it was measured */
  const std::optional<solutionPlay_t> & getPlay(void) const { return play; }
  /** record it; throws unless 0 <= lower <= upper < 1 and bevel >= 0,
   *  and with hasBevel 0 <= bevelLower <= bevelUpper < 0.5, 0 < bevelPlay < 1 */
  void setPlay(const solutionPlay_t & p);

  /** about how many bytes this solution, its assembly and its disassembly take in memory */
  size_t memoryBytes(void) const;

  /** remove an existing disassembly, and replace it by disassembly information */
  void removeDisassembly(void);
  /** add a new disassembly to this solution, deleting an old one, in
   * case such an old exists; a measured play goes with the old one
   */
  void setDisassembly(separation_c * sep);
  void setDisassembly(std::unique_ptr<separation_c> sep);

  /** change the solution so that shape s1 and s2 are swapped */
  void exchangeShape(unsigned int s1, unsigned int s2);

  /** remove count pieces starting with start from all information within this solution */
  void removePieces(unsigned int start, unsigned int count);

  /** add count not placed pieces starting at position start */
  void addNonPlacedPieces(unsigned int start, unsigned int count);

  /** A count, over every solution of the process, of the changes to a
   *  stored solution that can move it in a sorted list: its disassembly set,
   *  replaced or removed, its pieces exchanged, removed or added. The
   *  Solver's list (btui::SolutionList) checks it to know whether a solution
   *  it shows changed since it read them. */
  static uint64_t changeCount(void);
};

#endif
