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
#include "stlnames.h"

#include <map>
#include <set>

namespace btui {

  std::string safeFileName(const std::string & name) {
    std::string out = name;
    for (char & c : out) {
      const unsigned char u = static_cast<unsigned char>(c);
      const bool keep = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || c == '-' || c == '_';
      if (!keep)
        c = '_';
    }
    return out;
  }

  std::vector<std::string> pieceFileNames(const std::vector<std::string> & names,
                                          const std::vector<unsigned int> & numbers) {
    // a file system may ignore case: names are compared in lower case
    auto key = [](std::string s) {
      for (char & c : s)
        if (c >= 'A' && c <= 'Z')
          c = char(c - 'A' + 'a');
      return s;
    };
    auto num = [&numbers](size_t i) { return "S" + std::to_string(i < numbers.size() ? numbers[i] : i + 1); };

    std::vector<std::string> out;
    out.reserve(names.size());
    std::map<std::string, int> count;
    for (size_t i = 0; i < names.size(); i++) {
      out.push_back(names[i].empty() ? num(i) : safeFileName(names[i]));
      count[key(out[i])]++;
    }

    for (size_t i = 0; i < names.size(); i++)
      if (!names[i].empty() && count[key(out[i])] > 1)
        out[i] = num(i) + "_" + out[i];

    std::set<std::string> used;
    for (size_t i = 0; i < out.size(); i++) {
      while (used.count(key(out[i])))
        out[i] = num(i) + "_" + out[i];
      used.insert(key(out[i]));
    }

    return out;
  }
}
