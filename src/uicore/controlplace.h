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
#ifndef BTUI_CONTROLPLACE_H
#define BTUI_CONTROLPLACE_H

#include <string>
#include <string_view>

namespace btui {

  /* Where a control is, in words, from the name the code gives it: the log
   * shows this, never the name itself.
   *
   *   shell.log.resize.line          Log › Top edge
   *   entities.shapes.row.2.rename   Shapes › S3 › Rename
   *   solver.options.keepEvery.inc   Search options › Keep every › Increase
   *
   * The cards and sections are called as their titles are; a part without an
   * entry in the tables is its own words, so a new control needs none. */
  std::string controlPlace(std::string_view name);
}

#endif
