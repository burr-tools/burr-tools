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
#ifndef __DISASSEMBLER_HASHES_H__
#define __DISASSEMBLER_HASHES_H__

#include <cstddef>
#include <vector>

class disassemblerNode_c;

/**
 * A set of nodes by their state: open addressing with linear probing,
 * each slot the node and its hash, so that a probe touches the node only
 * when the hashes agree. Insert only, then cleared; nodes are not owned.
 * It replaced std::unordered_set, which allocated a list node per entry
 * (about 40 bytes and a malloc per state; here 16 bytes per slot at a load
 * of at most 3/4) and read every node it passed.
 */
class nodeStateSet {

  private:

    struct slot_t {
      disassemblerNode_c * node = nullptr;
      unsigned int hash = 0;
    };

    std::vector<slot_t> slots;
    size_t count = 0;
    /** 32 - log2 of the slot count: the node hash mixes upwards only (its
     *  low bits see only low bits of the coordinates), so the slot is the
     *  top bits of hash * 2^32/phi */
    unsigned int shift = 32;

    size_t home(unsigned int h) const { return size_t((h * 2654435769u) >> shift); }

    void grow(void);

  public:

    /** the node of the same state, or nullptr when there is none, after
     *  which n is in the set */
    disassemblerNode_c * findOrInsert(disassemblerNode_c * n);

    /** the node with that hash for which same(node) is true, or nullptr */
    template <class S> disassemblerNode_c * findIf(unsigned int hash, S same) const {
      if (slots.empty())
        return nullptr;
      const size_t mask = slots.size() - 1;
      for (size_t i = home(hash); ; i = (i + 1) & mask) {
        const slot_t & s = slots[i];
        if (!s.node)
          return nullptr;
        if (s.hash == hash && same(*s.node))
          return s.node;
      }
    }

    /** the node of the same state, or nullptr */
    disassemblerNode_c * find(const disassemblerNode_c * n) const;

    /** call f on every node, in no particular order */
    template <class F> void forEach(F f) const {
      for (const slot_t & s : slots)
        if (s.node)
          f(s.node);
    }

    /** empty, keeping no memory */
    void clear(void) {
      std::vector<slot_t>().swap(slots);
      count = 0;
      shift = 32;
    }
};


/**
 * This is a hashtable that stores disassemblerNode_c pointer
 *
 * The nodes will not become owned by the hashtable, but the table
 * will use the reference counting system of the node
 */
class nodeHash {

  private:

    /** the hashtable: node pointers hashed/compared by node value */
    nodeStateSet tab;

  public:

    nodeHash(void);

    ~nodeHash(void);

    /** delete all nodes and empty table for new usage */
    void clear(void);

    /**
     * add a new node.
     *
     * Returns
     * the node pointer of the identical node found or 0
     */
    const disassemblerNode_c * insert(disassemblerNode_c * n);

    /** check, if a node is in the hashtable */
    bool contains(const disassemblerNode_c * n) const;

    /** the same for a state without a node, see nodeStateSet::findIf */
    template <class S> bool contains(unsigned int hash, S same) const {
      return tab.findIf(hash, same) != nullptr;
    }

  private:

    // no copying and assigning
    nodeHash(const nodeHash&) = delete;
    nodeHash& operator=(const nodeHash&) = delete;
};



/**
 * Hashtable like nodeHash with the additional feature
 * of scanning through all elements
 *
 * this is a hashtable that stores nodes but is also
 * allows traversal of all nodes hat are within the
 * table at a given point in time, only one such traversal
 * can be active at one time and the nodes are scanned in
 * the reverse order they were added
 */
class countingNodeHash {

  private:

    /** the hashtable: node pointers hashed/compared by node value */
    nodeStateSet tab;
    /** insertion order (oldest first); backing for the reverse-order scan */
    std::vector<disassemblerNode_c*> order;

    /** current scan position: index of the next element of order to return */
    size_t scanPos = 0;
    /** is there a scan active? */
    bool scanActive = false;

  public:

    countingNodeHash(void);
    ~countingNodeHash(void);

    /** delete all nodes and empty table for new usage */
    void clear(void);

    /**
     * add a new node.
     *
     * Returns
     * true, if the given node has already been in the table and nothing has changed
     * false if the node is inserted
     */
    bool insert(disassemblerNode_c * n);

    /** Initialise a new scan.
     *
     * You can only do that one the currently active scan is
     * over
     * */
    void initScan(void);

    /**
     * return next disassembler node of the current scan.
     *
     * The nodes are returned one after the other in reverse order.
     * Once the last node has been returned you will get NULL. Then
     * you must not call this function any mode. You may then start
     * a new scan with initScan
     */
    const disassemblerNode_c * nextScan(void);

  private:

    // no copying and assigning
    countingNodeHash(const countingNodeHash&) = delete;
    countingNodeHash& operator=(const countingNodeHash&) = delete;
};

#endif
