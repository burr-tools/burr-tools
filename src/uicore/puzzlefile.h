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
#ifndef BTUI_PUZZLEFILE_H
#define BTUI_PUZZLEFILE_H

#include <filesystem>

class puzzle_c;

namespace btui {

  /* Save a puzzle to a file, for both GUIs: written to a copy first and then
   * copied over the file, so a save that fails leaves the previous file as
   * it was. False when the file could not be written; an error the puzzle's
   * writer throws goes on to the caller, after the copy is removed. */
  bool writePuzzleFile(const puzzle_c & p, const std::filesystem::path & file);
}

#endif
