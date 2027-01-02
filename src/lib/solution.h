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
#include <vector>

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
 * How hard the assembly is to take apart, as the Movements explorer's Rate
 * finds it (btui::MoveDifficulty; design/2026-12-22-movements-difficulty.md):
 * per stage -- from one state to the next piece or group out -- the moves the
 * shortest way takes and the moves someone needs on average who sees every
 * choice but does not know which is right.
 */
struct solutionDifficulty_t {
  struct stage_t {
    unsigned int moves = 0;      ///< the shortest way to a removal; without one, to the state farthest away
    double expected = 0;         ///< the moves of someone who has to find the way; at least `moves`
    double choices = 0;          ///< how many moves to choose from at a step of the shortest way, on average
    unsigned int positions = 0;  ///< the states whose moves were looked for
    bool complete = false;       ///< every state was, and no turn was skipped; else ways may be missing
    bool operator==(const stage_t &) const = default;
  };
  bool apart = false;            ///< every stage ends with something out
  bool turns = false;            ///< the pieces could turn, not only slide
  std::vector<stage_t> stages;   ///< in the order the player takes them

  unsigned int moves(void) const;
  double expected(void) const;
  bool complete(void) const;
  /** What `moves` moves feel like: they, times 1 + log10(expected / moves).
   *  Without a choice exactly the moves; ten times the moves to find the way
   *  feel like twice as many. */
  static double feelsLike(unsigned int moves, double expected);
  double feelsLike(void) const { return feelsLike(moves(), expected()); }
  bool operator==(const solutionDifficulty_t &) const = default;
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

  /* how hard it is to take apart, if it was rated */
  std::optional<solutionDifficulty_t> difficulty;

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

  /** how hard the assembly is to take apart, if it was rated */
  const std::optional<solutionDifficulty_t> & getDifficulty(void) const { return difficulty; }
  /** record it; throws without a stage, or with one whose numbers cannot be
   *  (expected below the moves, not finite). No change of changeCount(): it
   *  moves nothing in a list */
  void setDifficulty(solutionDifficulty_t d);
  void clearDifficulty(void) { difficulty.reset(); }

  /** about how many bytes this solution, its assembly and its disassembly take in memory */
  size_t memoryBytes(void) const;

  /** remove an existing disassembly, and replace it by disassembly information */
  void removeDisassembly(void);
  /** add a new disassembly to this solution, deleting an old one, in
   * case such an old exists; a measured play and the difficulty go with the
   * old one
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
