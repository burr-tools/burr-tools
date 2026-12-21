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
#include "symmetries.h"

#include <stdlib.h>
#include <stdint.h>
#include <vector>

#include <atomic>

class assembly_c;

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
  disassemblerNode_c * comefrom;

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
   * trans == 0xFFFF (UNPLACED_TRANS), the direction the pieces were move out
   * should be obtained from dir below, when trans is 0xFFFF
   * then the data fields also contain the direction, not the
   * position of the piece
   *
   * The data lives right behind the node, in the same allocation
   * (create() and operator new below): one allocation per state instead of
   * two, and the node and its data read together.
   */
  int16_t * dat(void) { return reinterpret_cast<int16_t *>(this + 1); }
  const int16_t * dat(void) const { return reinterpret_cast<const int16_t *>(this + 1); }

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

public:

  /**
   * Create a new node.
   *
   * Create a new node with the given number of pieces the given come-from pointer
   * and the defined values for direction, amount.
   * Stepsize is added to the waylength of the come-from pointer and the result will be
   * saved in our waylength value
   */
  static disassemblerNode_c * create(unsigned int pn, disassemblerNode_c * comf, int _dir, int _amount, int step = 1) {
    return new (pn) disassemblerNode_c(pn, comf, _dir, _amount, step);
  }

  /** creates a root node from an assembly */
  static disassemblerNode_c * create(const assembly_c * assm) {
    const unsigned int pn = placedPieces(assm);
    return new (pn) disassemblerNode_c(pn, assm);
  }

  /** create a new root node with pn pieces */
  static disassemblerNode_c * create(unsigned int pn) {
    return new (pn) disassemblerNode_c(pn);
  }

  /* Nodes are made by create() only: the piece data follows the node in
   * its allocation, so a node can't be on the stack or made by plain new.
   * delete frees a node as before. */
  static void * operator new(size_t size, unsigned int pn) {
    return ::operator new(size + 4 * pn * sizeof(int16_t));
  }
  static void operator delete(void * p, unsigned int) { ::operator delete(p); }
  static void operator delete(void * p) { ::operator delete(p); }
  static void * operator new(size_t) = delete;

  ~disassemblerNode_c();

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
   * this function is used by outsiders to free
   * their own pointers to this node.
   *
   * if the function returns true, delete the node
   */
  bool decRefCount(void) {
    const unsigned int was = refcount.fetch_sub(1, std::memory_order_acq_rel);
    bt_assert(was > 0);
    return was == 1;
  }

  /**
   * Tell this node that you now have a pointer to it
   */
  void incRefCount(void) {
    refcount.fetch_add(1, std::memory_order_relaxed);
  }

  /**
   * Return the hash value for this node.
   *
   * The has value uses relative positions just like the comparison
   * below. So if 2 nodes are equal according to the comparison
   * below they will return the same hash value
   */
  unsigned int hash(void) const;

  /**
   * What hash() is made of, to get the hash of a state from that of the state
   * a move away without its node. hash() adds up the coordinates relative to
   * piece 0, each times a factor of its own (modulo 2^32): hashSum() is that
   * sum, hashFactors() the factors, x, y, z for every piece, 0 for piece 0.
   */
  unsigned int hashSum(void) const;
  static std::vector<unsigned int> hashFactors(unsigned int pn);
  /** hash() of the state with that sum */
  static unsigned int hashOfSum(unsigned int sum) { return sum ? sum : 1; }

  /** whether this is the state that from becomes when the pieces of group
   *  (bits, without piece 0) move by (dx; dy; dz) */
  bool isMoveOf(const disassemblerNode_c & from, uint64_t group, int dx, int dy, int dz) const;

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
    return dat()[4*i+0];
  }

  /** return y-position of piece i */
  int getY(unsigned int i) const {
    bt_assert(i < piecenumber);
    return dat()[4*i+1];
  }

  /** return z-position of piece i */
  int getZ(unsigned int i) const {
    bt_assert(i < piecenumber);
    return dat()[4*i+2];
  }

  /** return orientation of piece i */
  trans_t getTrans(unsigned int i) const {
    bt_assert(i < piecenumber);
    return static_cast<trans_t>(dat()[4*i+3]);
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

    dat()[4*i+0] = x;
    dat()[4*i+1] = y;
    dat()[4*i+2] = z;
    dat()[4*i+3] = (int16_t)0xFFFF;
    hashValue = 0;
  }

  /**
   * set position of piece i in this node to the given values
   */
  void set(unsigned int i, int x, int y, int z, unsigned int tr) {
    bt_assert(i < piecenumber);
    bt_assert(abs(x) < maxMove && abs(y) < maxMove && abs(z) < maxMove);

    dat()[4*i+0] = x;
    dat()[4*i+1] = y;
    dat()[4*i+2] = z;
    dat()[4*i+3] = (int16_t)tr;
    hashValue = 0;
  }

  /**
   * set position of piece i in this node relative to the position in the come-from node
   */
  void set(unsigned int i, int tx, int ty, int tz)
  {
    bt_assert(i < piecenumber);
    bt_assert(comefrom);
    bt_assert(abs(comefrom->dat()[4*i+0]+tx) < maxMove &&
              abs(comefrom->dat()[4*i+1]+ty) < maxMove &&
              abs(comefrom->dat()[4*i+2]+tz) < maxMove);

    dat()[4*i+0] = comefrom->dat()[4*i+0]+tx;
    dat()[4*i+1] = comefrom->dat()[4*i+1]+ty;
    dat()[4*i+2] = comefrom->dat()[4*i+2]+tz;
    dat()[4*i+3] = comefrom->dat()[4*i+3];
    hashValue = 0;
  }

  /**
   * For a grid whose x coordinate comes back after period steps: the same
   * state with x of piece 0 in [0, period), and x of the others in the
   * period above it. Nodes that stand for the same state are then equal in
   * the sense of the comparison above. A separation is left as it is.
   */
  void wrapX(int period);

  /**
   * check if piece number nr is removed in this node
   */
  bool is_piece_removed(unsigned int nr) const {
    bt_assert(nr < piecenumber);
    return (dat()[4*nr+3] == (int16_t)0xFFFF);
  }

  /**
   * check, if there is any piece that is removed in this node
   */
  bool is_separation() const;

  /** get the come-from node */
  const disassemblerNode_c * getComefrom(void) const {
    return comefrom;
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

  disassemblerNode_c(unsigned int pn, disassemblerNode_c * comf, int _dir, int _amount, int step);
  disassemblerNode_c(unsigned int pn, const assembly_c * assm);
  explicit disassemblerNode_c(unsigned int pn);

  /** the pieces of an assembly a root node has */
  static unsigned int placedPieces(const assembly_c * assm);

  // no copying and assigning
  disassemblerNode_c(const disassemblerNode_c&);
  void operator=(const disassemblerNode_c&);
};

#endif
