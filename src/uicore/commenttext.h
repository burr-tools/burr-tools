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
#ifndef BTUI_COMMENTTEXT_H
#define BTUI_COMMENTTEXT_H

#include <string>
#include <string_view>

namespace btui {

  /* A puzzle's comment for a window that wraps by itself: paragraphs that
   * were broken into lines at a fixed width are joined again, so a narrower
   * window does not leave a short line after every stored one (#240). Only
   * breaks that such wrapping made go: where the next line's first word would
   * still have fitted, the break was the author's, and it stays, as do empty
   * lines, indented lines and list items. */
  std::string joinedLines(std::string_view comment);
}

#endif
