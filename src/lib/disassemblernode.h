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
#ifndef __DISASSEMBLER_NODE_H__
#define __DISASSEMBLER_NODE_H__

#include "bt_assert.h"

#include <cstddef>
#include <stdlib.h>
#include <stdint.h>
#include <utility>

#include <atomic>

class assembly_c;
class disassemblerNode_c;

/**
 * Small intrusive reference-counted smart pointer for disassemblerNode_c.
 *
 * Uses the 4-byte refcount embedded in disassemblerNode_c: pointer-sized
 * (sizeof == sizeof(void*)) and no separate control block.
 *
 * As with std::shared_ptr, the count is atomic: handles to one node may be
 * copied and dropped on different threads, a single handle may not be.
 */
class disassemblerNodePtr {
  disassemblerNode_c * ptr = nullptr;

public:
  constexpr disassemblerNodePtr() noexcept = default;
  constexpr disassemblerNodePtr(std::nullptr_t) noexcept {}
  explicit disassemblerNodePtr(disassemblerNode_c * p) noexcept;
  disassemblerNodePtr(const disassemblerNodePtr & other) noexcept;
  disassemblerNodePtr(disassemblerNodePtr && other) noexcept : ptr(other.ptr) {
    other.ptr = nullptr;
  }
  ~disassemblerNodePtr();

  disassemblerNodePtr & operator=(const disassemblerNodePtr & other) noexcept;
  disassemblerNodePtr & operator=(disassemblerNodePtr && other) noexcept;
  disassemblerNodePtr & operator=(std::nullptr_t) noexcept {
    reset();
    return *this;
  }

  void reset(disassemblerNode_c * p = nullptr) noexcept;

  disassemblerNode_c * get() const noexcept { return ptr; }
  disassemblerNode_c & operator*() const noexcept { return *ptr; }
  disassemblerNode_c * operator->() const noexcept { return ptr; }
  explicit operator bool() const noexcept { return ptr != nullptr; }

  bool operator==(const disassemblerNodePtr & other) const noexcept { return ptr == other.ptr; }
  bool operator!=(const disassemblerNodePtr & other) const noexcept { return ptr != other.ptr; }
  bool operator==(const disassemblerNode_c * other) const noexcept { return ptr == other; }
  bool operator!=(const disassemblerNode_c * other) const noexcept { return ptr != other; }
  bool operator==(std::nullptr_t) const noexcept { return ptr == nullptr; }
  bool operator!=(std::nullptr_t) const noexcept { return ptr != nullptr; }
};

static_assert(sizeof(disassemblerNodePtr) == sizeof(disassemblerNode_c *),
              "disassemblerNodePtr must remain pointer-sized");

/**
 * The node structure used by the disassembler.
 *
 * This node contains the current position of all involved pieces. It also
 * contains a pointer to the node that we came from to reach this node
 *
 * Finally we have some additional redundant information for easier
 * manipulation: the direction and the amount the pieces were moved to
 * get to this node.
 *
 * The node is used by the disassembler to construct its search tree. As
 * the tree can grow pretty large with a lot of nodes, it is important to
 * keep the node small. There is some possible optimisation available
 * in this node. For example you could save just the direction, amount and
 * pieces involved the transition from the come-from node to this node.
 *
 * The redundant information could be calculated from the come-from node.
 */
class disassemblerNode_c {

private:

  /**
   * Maximum possible distance from the original position.
   * we have a movement limitation that pieces must not overstep, otherwise
   * the used int datatype will overrun, this is the value
   */
  static const int16_t maxMove = 32767;

  /**
   * The node that we came from to reach this node.
   * The nodes are used to save the shortest way from the start to each
   * node. So each node saves where the way to the start is. The root
   * node obviously has a NULL pointer here.
   */
  disassemblerNodePtr comefrom;

  /**
   * Number of pieces this node is handling
   */
  unsigned int piecenumber;

  /**
   * In-plane pivot of the rotation move that led to this node, in doubled
   * cell units and the frames of rotationGeometry::planarScene_c; only
   * meaningful when isRotation(). Fills what was alignment padding after
   * piecenumber, so the node does not grow.
   */
  int16_t rotPivotU = 0, rotPivotV = 0;

  /**
   * The position and orientation of all involved pieces.
   *
   * For more memory performance I will try to limit the
   * amount of memory required by allocating only one big
   * chunk of memory with interleaved data
   * at position x%4 == 0 is x, ==1 is y ==2 is z ==3 is trans
   *
   * a piece NOT inside the rest is signified by
   * trans == 0xFF, the direction the pieces were move out
   * should be obtained from dir below, when trans is 0xFF
   * then the data fields also contain the direction, not the
   * position of the piece
   */
  int16_t * dat;

  /**
   * A reference counter for automatic deletion of the node.
   * Contains the number of pointers that point to this node
   * most of there pointers are comefrom pointers from other nodes
   * but one increment results from the pointer inside the node lists.
   *
   * Atomic: the Qt explorer's search adds nodes under a state on a worker
   * thread while the player adds the stored disassembly's next one under
   * the same state on the GUI thread (MovementTree::nodeForStep).
   */
  std::atomic<unsigned int> refcount;

  /**
   * The direction pieces are moved.
   *
   * The direction the pieces were moved to get from the come-from
   * node to this node.
   *
   * When several pieces were moved in different directions (coordinated
   * motion) this field will contain an invalid value. The interpretation
   * is up to the user
   */
  unsigned int dir;

  /**
   * Amount of steps that pieces are moved.
   *
   * There was a movement involved to get from the come-from node to this
   * node. The amount is saved in this field
   */
  int amount;

  /**
   * The has value of this node.
   *
   * Because calculating the hash value is expensive and we need it pretty
   * ofen we cache the value in here. A value of 0 means we don't know
   * the hash value and need to calculate it.
   */
  mutable unsigned int hashValue;

  /**
   * Waylenth to get from the startnode to this node.
   *
   * The waylength is not identical to the number of nodes to get here.
   * It might be. But if you want to favour certain moves you can given them a shorter
   * step size.
   */
  unsigned int waylength;

  /**
   * The pieces (bits by index) that turn in the rotation move leading to
   * this node; only meaningful when isRotation(). Fills what was alignment
   * padding at the end, so the node does not grow; groups are limited to 32
   * pieces anyway.
   */
  uint32_t rotGroup = 0;

  friend class disassemblerNodePtr;

  template <typename... Args>
  friend disassemblerNodePtr makeDisassemblerNode(Args &&... args);

  /**
   * Create a new node.
   *
   * Create a new node with the given number of pieces the given come-from pointer
   * and the defined values for direction, amount.
   * Stepsize is added to the waylength of the come-from pointer and the result will be
   * saved in our waylength value
   */
  disassemblerNode_c(unsigned int pn, disassemblerNodePtr comf, int _dir, int _amount, int step = 1);

  /** creates a root node from an assembly */
  explicit disassemblerNode_c(const assembly_c * assm);

  /** create a new root node with pn pieces */
  explicit disassemblerNode_c(unsigned int pn);

  ~disassemblerNode_c();

  /* one atomic step, so that exactly one of several threads sees the count reach 0 */
  bool decRefCount(void) noexcept {
    const unsigned int was = refcount.fetch_sub(1, std::memory_order_acq_rel);
    bt_assert(was > 0);
    return was == 1;
  }

  void incRefCount(void) noexcept {
    refcount.fetch_add(1, std::memory_order_relaxed);
  }

public:

  /**
   * Replace this node with the information from another node
   *
   * This will only work, if the other node actually stands the the
   * same node but reached that position via an other way
   *
   * In that case the come-from pointer is replaced and the reference
   * counting is updated
   *
   * In other cases this will do strange things or throw an assert
   * when compiled with debug
   */
  void replaceNode(const disassemblerNode_c *n);

  /**
   * Return the hash value for this node.
   *
   * The has value uses relative positions just like the comparison
   * below. So if 2 nodes are equal according to the comparison
   * below they will return the same hash value
   */
  unsigned int hash(void) const;

  /**
   * The comparison operations using "normalised" positions.
   * This means all the pieces are shifted so, that the position
   * of piece 0 is (0; 0; 0). This prevents us from shifting
   * the whole set around without movement of the pieces
   * relative to each other because all nodes with all pieces
   * shifted by the same mount do are equal
   */
  bool operator == (const disassemblerNode_c &b) const;

  /** return x-position of piece i */
  int getX(unsigned int i) const {
    bt_assert(i < piecenumber);
    return dat[4*i+0];
  }

  /** return y-position of piece i */
  int getY(unsigned int i) const {
    bt_assert(i < piecenumber);
    return dat[4*i+1];
  }

  /** return z-position of piece i */
  int getZ(unsigned int i) const {
    bt_assert(i < piecenumber);
    return dat[4*i+2];
  }

  /** return orientation of piece i */
  unsigned int getTrans(unsigned int i) const {
    bt_assert(i < piecenumber);
    return (unsigned char)dat[4*i+3];
  }

  /** return the number of pieces that are handled in this node */
  unsigned int getPiecenumber(void) const {
    return piecenumber;
  }

  /**
   * Setup piece i to be removed in this node.
   *
   * The x, y and z value define the direction in which the
   * piece is removed
   */
  void setRemove(unsigned int i, int x, int y, int z) {
    bt_assert(i < piecenumber);
    bt_assert(abs(x) < maxMove && abs(y) < maxMove && abs(z) < maxMove);

    dat[4*i+0] = x;
    dat[4*i+1] = y;
    dat[4*i+2] = z;
    dat[4*i+3] = (int16_t)0xFFFF;
    hashValue = 0;
  }

  /**
   * set position of piece i in this node to the given values
   */
  void set(unsigned int i, int x, int y, int z, unsigned int tr) {
    bt_assert(i < piecenumber);
    bt_assert(abs(x) < maxMove && abs(y) < maxMove && abs(z) < maxMove);

    dat[4*i+0] = x;
    dat[4*i+1] = y;
    dat[4*i+2] = z;
    dat[4*i+3] = (int16_t)tr;
    hashValue = 0;
  }

  /**
   * set position of piece i in this node relative to the position in the come-from node
   */
  void set(unsigned int i, int tx, int ty, int tz)
  {
    bt_assert(i < piecenumber);
    bt_assert(comefrom);
    bt_assert(abs(comefrom->dat[4*i+0]+tx) < maxMove &&
              abs(comefrom->dat[4*i+1]+ty) < maxMove &&
              abs(comefrom->dat[4*i+2]+tz) < maxMove);

    dat[4*i+0] = comefrom->dat[4*i+0]+tx;
    dat[4*i+1] = comefrom->dat[4*i+1]+ty;
    dat[4*i+2] = comefrom->dat[4*i+2]+tz;
    dat[4*i+3] = comefrom->dat[4*i+3];
    hashValue = 0;
  }

  /**
   * check if piece number nr is removed in this node
   */
  bool is_piece_removed(unsigned int nr) const {
    bt_assert(nr < piecenumber);
    return (dat[4*nr+3] == (int16_t)0xFFFF);
  }

  /**
   * check, if there is any piece that is removed in this node
   */
  bool is_separation() const;

  /** get the come-from node */
  const disassemblerNode_c * getComefrom(void) const {
    return comefrom.get();
  }

  /** get the amount of movement for this node */
  int getAmount(void) const {
    return amount;
  }

  /** get the movement direction for this node */
  unsigned int getDirection(void) const {
    return dir;
  }

  /** get the waylength from root node to this node */
  unsigned int getWaylength(void) const {
    return waylength;
  }

  /**
   * Rotation moves reuse dir and amount: dir = ROTATION_DIR_BASE + 4·axis +
   * 2·inverse + path sense (no translation direction gets anywhere near
   * it) and amount is the index of the path in the
   * rotationGeometry::rotationTables_c family of that sense.
   *
   * The turning group (getRotationGroup) turns by a quarter in
   * getRotationSense. Normally it follows the path. When inverse, the other
   * pieces follow the path relative to it: the move turned a group with
   * piece 0, and the node keeps piece 0 in place by turning the rest the
   * other way instead.
   */
  static const unsigned int ROTATION_DIR_BASE = 0x100;

  bool isRotation(void) const { return dir >= ROTATION_DIR_BASE; }
  unsigned int getRotationAxis(void) const { return (dir - ROTATION_DIR_BASE) >> 2; }
  unsigned int getRotationPathSense(void) const { return (dir - ROTATION_DIR_BASE) & 1; }
  bool isRotationInverse(void) const { return ((dir - ROTATION_DIR_BASE) >> 1) & 1; }
  unsigned int getRotationSense(void) const { return getRotationPathSense() ^ (isRotationInverse() ? 1 : 0); }
  unsigned int getRotationPath(void) const { return (unsigned int)amount; }
  int getRotationPivotU(void) const { return rotPivotU; }
  int getRotationPivotV(void) const { return rotPivotV; }

  uint32_t getRotationGroup(void) const { return rotGroup; }

  /** the in-plane pivot and the turning pieces of the rotation move */
  void setRotation(int u, int v, uint32_t group) {
    bt_assert(abs(u) <= maxMove && abs(v) <= maxMove);
    rotPivotU = (int16_t)u;
    rotPivotV = (int16_t)v;
    rotGroup = group;
  }

 private:

  // no copying and assigning
  disassemblerNode_c(const disassemblerNode_c&) = delete;
  void operator=(const disassemblerNode_c&) = delete;
};

/* the search tree can hold millions of nodes, so a node must not grow
 * unnoticed (48 bytes with 64 bit pointers, less with 32 bit ones) */
static_assert(sizeof(disassemblerNode_c) <= 48, "disassemblerNode_c must not grow");

inline disassemblerNodePtr::disassemblerNodePtr(disassemblerNode_c * p) noexcept : ptr(p) {
  if (ptr)
    ptr->incRefCount();
}

inline disassemblerNodePtr::disassemblerNodePtr(const disassemblerNodePtr & other) noexcept : ptr(other.ptr) {
  if (ptr)
    ptr->incRefCount();
}

inline disassemblerNodePtr::~disassemblerNodePtr() {
  if (ptr && ptr->decRefCount())
    delete ptr;
}

inline disassemblerNodePtr & disassemblerNodePtr::operator=(const disassemblerNodePtr & other) noexcept {
  if (ptr != other.ptr) {
    if (other.ptr)
      other.ptr->incRefCount();
    disassemblerNode_c * old = ptr;
    ptr = other.ptr;
    if (old && old->decRefCount())
      delete old;
  }
  return *this;
}

inline disassemblerNodePtr & disassemblerNodePtr::operator=(disassemblerNodePtr && other) noexcept {
  if (this != &other) {
    disassemblerNode_c * old = ptr;
    ptr = other.ptr;
    other.ptr = nullptr;
    if (old && old->decRefCount())
      delete old;
  }
  return *this;
}

inline void disassemblerNodePtr::reset(disassemblerNode_c * p) noexcept {
  if (ptr != p) {
    if (p)
      p->incRefCount();
    disassemblerNode_c * old = ptr;
    ptr = p;
    if (old && old->decRefCount())
      delete old;
  }
}

template <typename... Args>
inline disassemblerNodePtr makeDisassemblerNode(Args &&... args) {
  return disassemblerNodePtr(new disassemblerNode_c(std::forward<Args>(args)...));
}

#endif
