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
#include "cylinderform.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>

namespace btui {

  std::string radiiText(const std::vector<double> & radii) {
    std::string out;
    for (const double r : radii) {
      char buf[64];
      const auto end = std::to_chars(buf, buf + sizeof(buf), r).ptr;
      if (!out.empty()) out += ", ";
      out.append(buf, end);
    }
    return out;
  }

  std::vector<double> parseRadii(std::string_view text) {
    std::string t(text);
    std::replace_if(t.begin(), t.end(), [](char c) { return c == ',' || c == ';'; }, ' ');

    /* not std::from_chars: its floating-point overload needs macOS 26 */
    std::istringstream in(t);
    in.imbue(std::locale::classic());

    std::vector<double> out;
    for (double r; in >> std::ws && !in.eof(); out.push_back(r))
      if (!(in >> r)) return {};
    return out;
  }

  std::vector<double> withRings(std::vector<double> radii, unsigned int rings) {
    rings = std::clamp(rings, 1u, cylinderGrid_t::maxRings);
    if (radii.size() < 2) radii = cylinderGrid_t().radii;

    double width = radii[radii.size() - 1] - radii[radii.size() - 2];
    if (!(width > 0) || !std::isfinite(width)) width = 1;   // typed radii that do not rise
    while (radii.size() < rings + 1) radii.push_back(radii.back() + width);
    radii.resize(rings + 1);
    return radii;
  }

  std::string readCylinder(int sectors, std::string_view radii, cylinderGrid_t & grid) {
    cylinderGrid_t g;
    g.sectors = sectors < 0 ? 0 : (unsigned int)sectors;
    g.radii = parseRadii(radii);
    if (g.radii.empty())
      return "Enter the radii as numbers, such as 1, 2, 3";
    if (const char * why = g.problem()) {
      std::string s = why;
      s[0] = (char)std::toupper((unsigned char)s[0]);
      return s;
    }
    grid = std::move(g);
    return {};
  }
}
