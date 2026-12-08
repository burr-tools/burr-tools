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
#ifndef __DISASSEMBLY_H__
#define __DISASSEMBLY_H__

/* this module contains the data-structures to store the instruction how to assemble
 * and disassemble a puzzle
 */

#include "bt_assert.h"
#include "rotationgeometry.h"
#include "symmetries.h"

#include <algorithm>
#include <memory>
#include <vector>
#include <string>

class xmlWriter_c;
namespace pugi { class xml_node; }


/** the disassembly is a common base class for the
 * separation and separationInfo classes.
 */
class disassembly_c
{

  public:

    disassembly_c(void) {}
    virtual ~disassembly_c(void) {}

    /**
     * the number of moves to completely disassemble the puzzle, including
     * all sub separations
     */
    virtual unsigned int sumMoves(void) const = 0;
    /** the level: the number of moves until the first piece or group is out */
    unsigned int level(void) const { const unsigned int n = getSequenceLength(0); return n ? n - 1 : 0; }
    /**
     * return a string with dot separated numbers containing the moves
     * required to disassemble the puzzle
     */
    virtual std::string movesText(void) const = 0;

    /**
     * compares this and the given separation, for a higher level.
     * one separation is bigger than the other if all levels
     * up to branch n are equal and on n+1 the level is larger then
     * the level of the other
     * if this assembly is bigger >0 is returned
     * if this assembler is smaller <0 is returned
     * if they are both equal =0 is returned
     */
    int compare(const disassembly_c * s2) const;

  protected:

    /**
     * helper function used for "compare" to get the number of moves for
     * the x-th place in the string
     */
    virtual unsigned int getSequenceLength(unsigned int x) const = 0;

    /** helper function used for "compare" to get the number of move sequences */
    virtual unsigned int getNumSequences(void) const = 0;

    // no copying and assigning
    disassembly_c(const disassembly_c&) = delete;
    disassembly_c& operator=(const disassembly_c&) = delete;
};


/**
 * The rotation move that leads into a state (see
 * design/2026-10-19-rotation-moves.md): the pieces whose orientation
 * differs from the previous state turn about the axis through the pivot
 * along the path. Everything needed to replay the exact checked motion.
 */
struct stateRotation_t {
  unsigned int axis = 0;            ///< 0 = X, 1 = Y, 2 = Z
  int pivotU = 0, pivotV = 0;       ///< in-plane pivot, doubled cell units, rotationGeometry frames
  rotationGeometry::pathSpec_t path = {};
  /** the turning pieces, as indices into the separation's pieces; a
   *  turn need not change a piece's orientation id (symmetric pieces) */
  std::vector<unsigned int> pieces;
  /** the other pieces of the separation follow the path, relative to the
   *  turning ones (a move that turned a group with the separation's first
   *  piece, which stays in place) */
  bool inverse = false;

  bool turns(unsigned int piece) const {
    return std::find(pieces.begin(), pieces.end(), piece) != pieces.end();
  }

  /** the quarter turn the turning pieces make, sense as in quarterTurn */
  unsigned int turnSense(void) const { return path.sense ^ (inverse ? 1 : 0); }

  /** the pose of the turning pieces at time t of the move */
  rotationGeometry::pose_t poseAt(double t) const {
    rotationGeometry::pose_t p = rotationGeometry::poseAt(rotationGeometry::makePath(path), t);
    return inverse ? rotationGeometry::inversePose(p) : p;
  }
};

/**
 * defines one step in the separation process.
 * one state of relative piece positions on your way
 */
class state_c {

  struct rotData_t {
    /** orientations of all pieces, only in disassemblies made with rotation
     *  moves; empty means every piece keeps its orientation from the assembly */
    std::vector<trans_t> dt;
    /** the rotation move leading into this state, if it is one */
    std::unique_ptr<stateRotation_t> rotation;
  };

  /** the x, y, and z positions of all handled pieces interleaved in one
   *  contiguous block (x0, y0, z0, x1, y1, z1, ...) */
  std::vector<int> pos;
  /** orientations and rotation move; null for translation-only states */
  std::unique_ptr<rotData_t> rot;

public:

  /**
   * create a new spate for pn pieces. you can not add more
   * pieces later on, so plan ahead
   */
  state_c(unsigned int pn);

  /** copy constructor */
  state_c(const state_c * cpy, unsigned int pn);

  /** load from an xml node */
  state_c(const pugi::xml_node & node, unsigned int pn);

  ~state_c();

  state_c(state_c &&) noexcept = default;
  state_c & operator=(state_c &&) noexcept = default;

  /** save into an xml node */
  void save(xmlWriter_c & xml, unsigned int piecenumber) const;

  /** about how many bytes this state takes in memory */
  size_t memoryBytes(void) const {
    size_t bytes = sizeof(*this) + pos.capacity() * sizeof(int);
    if (rot) {
      bytes += sizeof(rotData_t) + rot->dt.capacity() * sizeof(trans_t);
      if (rot->rotation)
        bytes += sizeof(stateRotation_t) +
                 rot->rotation->path.waypoints.capacity() * sizeof(rotationGeometry::pose_t);
    }
    return bytes;
  }

  /** set the position of a piece */
  void set(unsigned int piece, int x, int y, int z);

  /** get the x position of a piece */
  int getX(unsigned int i) const {
    bt_assert(3 * size_t(i) < pos.size());
    return pos[3 * size_t(i)];
  }
  /** get the y position of a piece */
  int getY(unsigned int i) const {
    bt_assert(3 * size_t(i) < pos.size());
    return pos[3 * size_t(i) + 1];
  }
  /** get the z position of a piece */
  int getZ(unsigned int i) const {
    bt_assert(3 * size_t(i) < pos.size());
    return pos[3 * size_t(i) + 2];
  }

  /** true if the state records piece orientations (rotation moves) */
  bool hasTrans(void) const { return rot && !rot->dt.empty(); }
  /** the orientation of piece i, only valid when hasTrans() */
  unsigned int getTrans(unsigned int i) const {
    bt_assert(rot && i < rot->dt.size());
    return rot->dt[i];
  }
  /** record the orientation of piece i; the first call sizes the table */
  void setTrans(unsigned int piece, unsigned int trans);
  /** forget the orientations: every piece keeps the one from the assembly */
  void clearTrans(void) {
    if (rot) {
      rot->dt.clear();
      if (!rot->rotation)
        rot.reset();
    }
  }

  /** the rotation move leading into this state, nullptr for translations */
  const stateRotation_t * getRotation(void) const { return (rot && rot->rotation) ? rot->rotation.get() : nullptr; }
  void setRotation(const stateRotation_t & r);

  /** check, if the piece is removed in this state */
  bool pieceRemoved(unsigned int i) const;

  /** return the piece count */
  unsigned int getPiecenumber(void) const { return static_cast<unsigned int>(pos.size() / 3); }

  // no copying and assigning
  state_c(const state_c&) = delete;
  state_c& operator=(const state_c&) = delete;
};


/**
 * A list of states that lead to a separation of the
 * puzzle into 2 parts.
 * The separation of a puzzle into lots of single pieces consists
 * of a tree of such separations. The root class starts with the assembled
 * puzzle and the lower parts divide the puzzle more and more until only
 * single pieces are left
 */
class separation_c : public disassembly_c
{

  /**
   * this array is here to identify the piecenumber for the given pieces
   * that are in this part of the tree
   */
  std::vector<unsigned int> pieces;

  /**
   * vector with all the states that finally lead to 2 separate
   * subpuzzles. one state represents the  position of
   * all the pieces inside this subpuzzle relative to their
   * position in the completely assembled puzzle
   *
   * the last state will move all the pieces, that can be removed
   * a long way out of the puzzle (more than 10000 units)
   *
   * the first state is the beginning state, for this partition, e.g
   * for the root node the first state represents the assembles puzzle
   * with all values 0
   */
  std::vector<state_c> states;

  /* the 2 parts the puzzle gets divided with the
   * last move. If one of this parts consists of only
   * one piece there will be a null pointer
   */
  std::unique_ptr<separation_c> removed, left;

  /** used in movesText to find out if a branch has a move sequence longer than 1 */
  bool containsMultiMoves(void);

  /** the number of sequences this separation and all its sub
   * separations contain
   */
  unsigned int numSequences;

  /** helper function for movesTxt */
  int movesText2(char * txt, int len) const;

public:

  /**
   * create a separation with sub separations r and l
   * and the pieces in the array pcs
   */
  separation_c(separation_c * r, separation_c * l, const std::vector<unsigned int> & pcs);
  separation_c(std::unique_ptr<separation_c> r, std::unique_ptr<separation_c> l, const std::vector<unsigned int> & pcs);

  /** load a separation from an xml node */
  separation_c(const pugi::xml_node & node, unsigned int pieces);

  /** copy constructor */
  separation_c(const separation_c * cpy);

  /* save into an xml node, please always call with just xml, the type is for internal use */
  void save(xmlWriter_c & xml, int type = 0) const;

  ~separation_c();

  /**
   * return the number of moves that are required to separate the puzzle.
   * this number is one smaller than the number of states
   */
  unsigned int getMoves(void) const { return states.size() - 1; }

  /** get one state from the separation process.
   *  The returned pointer points into the internal vector and is invalidated
   *  by addstates(). */
  const state_c * getState(unsigned int num) const {
    bt_assert(num < states.size());
    return &states[num];
  }

  /** get the separation for the pieces that were removed */
  const separation_c * getLeft(void) const { return left.get(); }

  /** get the separation for the pieces that were left over */
  const separation_c * getRemoved(void) const { return removed.get(); }

  /** the same, for changing the recorded rotation paths (see optimizeTurns).
   *  Invalidated by addstates(). */
  state_c * editState(unsigned int num) {
    bt_assert(num < states.size());
    return &states[num];
  }
  separation_c * editLeft(void) { return left.get(); }
  separation_c * editRemoved(void) { return removed.get(); }

  /**
   * prepend a complete sequence of states in forward order in O(n).
   * every state must have the same number of pieces as this separation
   */
  void addstates(std::vector<state_c> && sts);

  /** return the number of pieces that are in this separation */
  unsigned int getPieceNumber(void) const { return pieces.size(); }

  /** get the number for the num-th piece that is in this separation */
  unsigned int getPieceName(unsigned int num) const {
    bt_assert(num < pieces.size());
    return pieces[num];
  }

  /** get the array with all the piece numbers that are in this separation */
  const std::vector<unsigned int> & getPieces(void) const { return pieces; }

  /** 2 pieces have exchanged their place in the problem list */
  void exchangeShape(unsigned int s1, unsigned int s2);

  /* implementation of the base class functions */
  virtual unsigned int getSequenceLength(unsigned int x) const override;
  virtual unsigned int getNumSequences(void) const override;
  virtual unsigned int sumMoves(void) const override;
  virtual std::string movesText(void) const override;

  /** number of rotation moves in the whole tree, part of sumMoves */
  unsigned int sumRotations(void) const;

  /** drop the orientations of all states of the tree; only valid when it
   *  contains no rotation, so every piece keeps its assembly orientation */
  void clearTrans(void);

  /** move the piece with this name by (dx, dy, dz) in every state of the tree */
  void shiftPiece(unsigned int name, int dx, int dy, int dz);

  /** about how many bytes this tree, its states and its subtrees take in memory */
  size_t memoryBytes(void) const;

  void removePieces(unsigned int from, unsigned int cnt);
  void addNonPlacedPieces(unsigned int from, unsigned int cnt);

  // no copying and assigning
  separation_c(const separation_c&) = delete;
  separation_c& operator=(const separation_c&) = delete;
};

/**
 * this class is used to store the complexity of a disassembly. it
 * is used as a memory efficient replacement for the basic information
 * in separation_c without the detailed disassembly instructions
 */
namespace v3 { struct BridgeAccess; }

class separationInfo_c : public disassembly_c {

  friend struct v3::BridgeAccess;   // the v3 file bridge (io/xmpuzzle_v3_bridge.cpp)


  private:

    /**
     * this array contains the whole disassembly tree in prefix order, root, left, removed.
     * When a certain subtree is empty a zero is included, otherwise the number is the number
     * of states within this tree node
     *
     * example:
     * \verbatim
     *   3 2 1 0 0 0 0     tree root 3 --> 2 --> 1 \endverbatim
     *
     * another example
     *
     * \verbatim
     *   3 1 1 0 0 0 1 1 0 0 0   tree root  3 --> 1 --> 1
     *                                       \--> 1 --> 1 \endverbatim
     */
    std::vector<unsigned int> values;

    /**
     * the turns among the moves of each node, aligned with values (0 for
     * the zeros of empty subtrees); all 0 in files of version 1 and 2,
     * which have no turns
     */
    std::vector<unsigned int> rotations;

    /** used in movesText to find out if a branch has a move sequence longer than 1 */
    bool containsMultiMoves(unsigned int root) const;

    /** used in constructor for create separationInfo from normal separation */
    void recursiveConstruction(const separation_c * sep);

    int movesText2(char * txt, int len, unsigned int idx) const;

  public:

    /** load separationInfo from parser */
    separationInfo_c(const pugi::xml_node & node);

    /** create a separation info from a normal separation */
    separationInfo_c(const separation_c * sep);

    /** create a separation info from its values (see values) */
    explicit separationInfo_c(std::vector<unsigned int> vals) : values(std::move(vals)), rotations(values.size(), 0) {}

    /** create a separation info from its values and turns (see rotations) */
    separationInfo_c(std::vector<unsigned int> vals, std::vector<unsigned int> rots);

    /** whether any move of the tree is a turn */
    bool hasTurns(void) const;

    /** save into an xml node */
    void save(xmlWriter_c & xml) const;

    /* implement abstract functions */
    virtual unsigned int sumMoves(void) const override;
    virtual std::string movesText(void) const override;
    virtual unsigned int getSequenceLength(unsigned int x) const override;
    virtual unsigned int getNumSequences(void) const override;

    /** about how many bytes this takes in memory */
    size_t memoryBytes(void) const { return sizeof(*this) + values.capacity() * sizeof(unsigned int); }

    // no copying and assigning
    separationInfo_c(const separationInfo_c&) = delete;
    separationInfo_c& operator=(const separationInfo_c&) = delete;
};


#endif
