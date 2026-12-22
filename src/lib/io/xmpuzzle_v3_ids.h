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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */

#ifndef BT_XMPUZZLE_V3_IDS_H
#define BT_XMPUZZLE_V3_IDS_H

/** Numbers for the string ids of a v3 file. The solutions of a problem name
 *  the same few pieces over and over, so the reader's checks and the
 *  conversion look an id up once and go on with its number. */

#include <string>
#include <unordered_map>
#include <vector>

namespace v3 {

class IdTable {
  public:
    static constexpr unsigned int none = ~0u;

    void clear(void)
    {
      ids.clear();
      numbers.clear();
      next = 0;
    }
    /** gives `id` the next number; false (and no change) if it has one */
    bool insert(const std::string & id)
    {
      if (!numbers.emplace(id, static_cast<unsigned int>(ids.size())).second)
        return false;
      ids.push_back(id);
      return true;
    }
    size_t size(void) const { return ids.size(); }
    const std::string & operator[](size_t i) const { return ids[i]; }

    /** the number of `id`, `none` if it has none. Lists mostly follow the
     *  order of the table, so the id after the last one found is tried first */
    unsigned int find(const std::string & id)
    {
      if (next >= ids.size() || ids[next] != id) {
        const auto it = numbers.find(id);
        if (it == numbers.end())
          return none;
        next = it->second;
      }
      return next++;
    }

  private:
    std::vector<std::string> ids;
    std::unordered_map<std::string, unsigned int> numbers;
    unsigned int next = 0;
};

} // namespace v3

#endif
