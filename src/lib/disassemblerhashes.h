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

#include "disassemblernode.h"

#include <cstddef>
#include <unordered_set>
#include <vector>

/**
 * transparent hash/equality for node pointers: hash and compare by node value
 *
 * The hash is deliberately not noexcept: only then does libstdc++ keep the hash
 * values in the table, instead of reading them from every node of a bucket
 */
struct disassemblerNodePtrHash {
  using is_transparent = void;
  size_t operator()(const disassemblerNode_c * n) const;
  size_t operator()(const disassemblerNodePtr & n) const { return (*this)(n.get()); }
};

struct disassemblerNodePtrEqual {
  using is_transparent = void;
  bool operator()(const disassemblerNode_c * a, const disassemblerNode_c * b) const noexcept;
  bool operator()(const disassemblerNodePtr & a, const disassemblerNodePtr & b) const noexcept { return (*this)(a.get(), b.get()); }
  bool operator()(const disassemblerNodePtr & a, const disassemblerNode_c * b) const noexcept { return (*this)(a.get(), b); }
  bool operator()(const disassemblerNode_c * a, const disassemblerNodePtr & b) const noexcept { return (*this)(a, b.get()); }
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
    std::unordered_set<disassemblerNodePtr, disassemblerNodePtrHash, disassemblerNodePtrEqual> tab;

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
    const disassemblerNode_c * insert(const disassemblerNodePtr & n);

    /** check, if a node is in the hashtable */
    bool contains(const disassemblerNode_c * n) const;
    bool contains(const disassemblerNodePtr & n) const { return contains(n.get()); }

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

    /** the hashtable: non-owning pointers into order, hashed/compared by node value */
    std::unordered_set<disassemblerNode_c*, disassemblerNodePtrHash, disassemblerNodePtrEqual> tab;
    /** insertion order (oldest first); owns the references and backs the reverse-order scan */
    std::vector<disassemblerNodePtr> order;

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
    bool insert(const disassemblerNodePtr & n);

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
