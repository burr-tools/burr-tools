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
#include "commenttext.h"

#include <algorithm>
#include <vector>

namespace btui {

  namespace {

    // shorter lines than this were not broken at a width
    constexpr std::size_t kWrapped = 40;

    // characters, not bytes, of UTF-8
    std::size_t lengthOf(std::string_view s) {
      return std::size_t(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
    }

    bool startsItem(std::string_view line) {
      return line.empty() || line[0] == ' ' || line[0] == '\t' || line[0] == '-' || line[0] == '*' ||
             (line[0] >= '0' && line[0] <= '9');
    }
  }

  std::string joinedLines(std::string_view comment) {
    std::vector<std::string_view> lines;
    for (std::size_t at = 0; at <= comment.size();) {
      const std::size_t end = std::min(comment.find('\n', at), comment.size());
      std::string_view line = comment.substr(at, end - at);
      while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
        line.remove_suffix(1);
      lines.push_back(line);
      at = end + 1;
    }

    std::string out;
    for (std::size_t first = 0; first < lines.size();) {
      // a paragraph, and the width its longest line gives it
      std::size_t last = first;
      std::size_t width = lengthOf(lines[first]);
      while (last + 1 < lines.size() && !lines[last].empty() && !lines[last + 1].empty())
        width = std::max(width, lengthOf(lines[++last]));
      for (std::size_t i = first; i <= last; i++) {
        out += lines[i];
        if (i + 1 == lines.size())
          break;
        const bool wrapped = i < last && width >= kWrapped && !startsItem(lines[i + 1]) &&
                             lengthOf(lines[i]) + 1 + lengthOf(lines[i + 1].substr(0, lines[i + 1].find(' '))) > width;
        out += wrapped ? ' ' : '\n';
      }
      first = last + 1;
    }
    return out;
  }
}
