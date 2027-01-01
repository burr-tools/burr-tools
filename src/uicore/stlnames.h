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
#ifndef BTUI_STLNAMES_H
#define BTUI_STLNAMES_H

#include <string>
#include <vector>

/* The file names of Export Solution to STL's one file per piece shape,
 * shared by both GUIs (src/gui/stlexportsolution.cpp, src/qtgui's
 * StlExportController): plain standard C++, no library type, so the legacy
 * GUI compiles this file on its own. */
namespace btui {

  /* A shape's name made safe for a file system: every character but ASCII
   * letters, digits, '-' and '_' becomes '_' (a UTF-8 letter's every byte). */
  std::string safeFileName(const std::string & name);

  /* The file names, without folder and extension: one per entry of `names`,
   * the shapes' names, `numbers` being their shape numbers (1-based).
   *
   * A file is named after its shape as in 0.8.0: the shape's name made
   * safe, or S<n> for a shape without one. Two shapes can come out as the
   * same file, though: safeFileName() maps "a b" and "a_b" to one name, and
   * a file system may ignore case. Named shapes that clash get their shape
   * number in front (S<n>_<name>), which keeps them apart; a name that is
   * still taken (a shape called like another's numbered name, "S5_a") gets
   * its number in front until it is free. */
  std::vector<std::string> pieceFileNames(const std::vector<std::string> & names,
                                          const std::vector<unsigned int> & numbers);
}

#endif
