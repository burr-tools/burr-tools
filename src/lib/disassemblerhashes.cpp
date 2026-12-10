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
#include "disassemblerhashes.h"

#include "disassemblernode.h"

#include <bit>
#include <utility>

void nodeStateSet::grow(void) {
  std::vector<slot_t> old = std::exchange(slots, std::vector<slot_t>(slots.empty() ? 16 : slots.size() * 2));
  shift = slots.empty() ? 32 : 32 - std::countr_zero(slots.size());
  const size_t mask = slots.size() - 1;
  for (const slot_t & s : old)
    if (s.node) {
      size_t i = home(s.hash);
      while (slots[i].node)
        i = (i + 1) & mask;
      slots[i] = s;
    }
}

disassemblerNode_c * nodeStateSet::findOrInsert(disassemblerNode_c * n) {
  if ((count + 1) * 4 > slots.size() * 3)
    grow();
  const unsigned int h = n->hash();
  const size_t mask = slots.size() - 1;
  for (size_t i = home(h); ; i = (i + 1) & mask) {
    slot_t & s = slots[i];
    if (!s.node) {
      s.node = n;
      s.hash = h;
      count++;
      return nullptr;
    }
    if (s.hash == h && *s.node == *n)
      return s.node;
  }
}

disassemblerNode_c * nodeStateSet::find(const disassemblerNode_c * n) const {
  if (slots.empty())
    return nullptr;
  const unsigned int h = n->hash();
  const size_t mask = slots.size() - 1;
  for (size_t i = home(h); ; i = (i + 1) & mask) {
    const slot_t & s = slots[i];
    if (!s.node)
      return nullptr;
    if (s.hash == h && *s.node == *n)
      return s.node;
  }
}

nodeHash::nodeHash(void) {
}

nodeHash::~nodeHash(void) {
  clear();
}

void nodeHash::clear(void)
{
  tab.forEach([](disassemblerNode_c * n) {
    if (n->decRefCount())
      delete n;
  });

  tab.clear();
}

const disassemblerNode_c * nodeHash::insert(disassemblerNode_c * n) {

  // single lookup: on a miss the node is in the table already
  if (disassemblerNode_c * hn = tab.findOrInsert(n)) {

    // let's see, a node for this state already exists, if the found way to this
    // node is longer than the current way, we replace it with the data of the current
    // node
    if (hn->getWaylength() > n->getWaylength())
      hn->replaceNode(n);

    return hn;
  }

  /* node not in table, insert */
  n->incRefCount();

  return 0;
}

bool nodeHash::contains(const disassemblerNode_c * n) const {
  return tab.find(n) != nullptr;
}



countingNodeHash::countingNodeHash(void) {
}

countingNodeHash::~countingNodeHash(void)
{
  clear();
}

/* delete all nodes and empty table for new usage */
void countingNodeHash::clear(void)
{
  for (disassemblerNode_c * n : order) {
    if (n->decRefCount())
      delete n;
  }

  tab.clear();
  order.clear();
  scanPos = 0;
  scanActive = false;
}

bool countingNodeHash::insert(disassemblerNode_c * n) {

  // single lookup, see nodeHash::insert
  if (tab.findOrInsert(n))
    return true;

  /* node not in table, insert */
  n->incRefCount();

  order.push_back(n);

  return false;
}

void countingNodeHash::initScan(void) {

  bt_assert(!scanActive);

  scanPos = order.size();
  scanActive = true;
}

const disassemblerNode_c * countingNodeHash::nextScan(void) {

  bt_assert(scanActive);

  if (scanPos == 0) {
    scanActive = false;
    return 0;

  } else {

    return order[--scanPos];
  }
}
