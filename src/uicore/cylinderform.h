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
#ifndef __UICORE_CYLINDERFORM_H__
#define __UICORE_CYLINDERFORM_H__

#include "../lib/cylindergrid.h"

#include <string>
#include <string_view>

/* The settings of a new puzzle's cylinder as the user enters them: the number
 * of sectors, and the radii as a text such as "1, 2, 3". Both GUIs use it. */

namespace btui {

  std::string radiiText(const std::vector<double> & radii);

  /* the numbers of the text, between spaces, commas or semicolons, with a
   * decimal point in every language; empty when something else is in it */
  std::vector<double> parseRadii(std::string_view text);

  /* the radii for another number of rings: rings go and come at the outside,
   * and a new one is as wide as the outermost, so equal rings stay equal */
  std::vector<double> withRings(std::vector<double> radii, unsigned int rings);

  /* why the entries describe no cylinder, empty when they do; then they are in
   * grid, which is unchanged otherwise */
  std::string readCylinder(int sectors, std::string_view radii, cylinderGrid_t & grid);
}

#endif
