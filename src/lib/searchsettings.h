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
#ifndef __SEARCHSETTINGS_H__
#define __SEARCHSETTINGS_H__

/** the order a search keeps its solutions in, and so which it keeps at the
 *  limit */
enum searchSort_e {
  SEARCH_SORT_FOUND,    ///< as found
  SEARCH_SORT_MOVES,    ///< by the moves of the whole disassembly
  SEARCH_SORT_LEVEL,    ///< by the level
  SEARCH_SORT_PIECES    ///< by the pieces used
};

/**
 * What a search was run with, as far as it decides what the search finds and
 * keeps: the problem's record of it (problem_c::getSearchSettings), saved
 * with the results so that a paused search continues the same way. Threads
 * and engines do not belong here, they are the computer's. The rotation mode
 * has its own record (problem_c::getSolveRotationMode).
 */
struct searchSettings_t {

  /** the largest limit and keepEvery a front end offers */
  static constexpr unsigned int maxCount = 100000000;

  bool disassemble = false;         ///< keep only what comes apart
  bool keepDisassemblies = true;    ///< else only the summary of each
  bool countOnly = false;           ///< keep no solutions
  /* these three decide which placements are searched: fixed for a search
   * once it has started (solveThread_c::run) */
  bool keepMirrored = false;        ///< keep mirror images of solutions
  bool keepRotated = false;         ///< keep rotated copies of solutions
  bool thoroughRotationCheck = false;
  searchSort_e sort = SEARCH_SORT_FOUND;
  unsigned int limit = 100;         ///< keep at most this many solutions
  unsigned int keepEvery = 1;       ///< keep every n-th solution

  bool operator==(const searchSettings_t &) const = default;
};

#endif
