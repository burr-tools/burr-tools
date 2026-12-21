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
#ifndef __MOVEMENT_ANALYSATOR_H__
#define __MOVEMENT_ANALYSATOR_H__

#include <vector>
#include <memory>
#include <span>
#include <cstdint>
#include <unordered_map>

struct solverSpec_t;
class disassemblerNode_c;
class movementCache_c;
class assembly_c;
class countingNodeHash;
class nodeHash;
class voxel_c;
class moveGroups_c;

#include "rotationgeometry.h"
#include "rotationtables.h"
#include "solver_config.h"

/**
 * this class is can do analysis of movements within a puzzle.
 *
 * It takes a position of pieces and then tries to find all other
 * positions that can be reached directly from that starting point.
 *
 * It is implemented using Bill Cutlers algorithm, so please read there
 * in case you are interested how it works. The comments are written with
 * the thought that you know his algorithm
 */
class movementAnalysator_c {

  private:

    /* this analysator's, or the one the workers of a pool share */
    std::shared_ptr<movementCache_c> cache;

    /* the cache's cyclicX(), and per direction the most steps a move has (0:
     * removals only) and whether a piece nothing stops has left */
    int cyclicX;
    std::vector<unsigned int> maxSteps;
    std::vector<char> canRemove;

    /* matrix should normally have one subarray for each direction
     * (positive x negative x, positive y, ...), but because
     * the matrix for the negative direction in the same direction is the
     * transposition (m[i][j] == m[j][i]) we save the calculation or copying
     * and rather do the transposition inside the checkmovement function
     */
    std::vector<unsigned int> matrix;
    std::vector<unsigned int> movement;
    std::vector<int> weights;
    /* scratch buffer for checkmovement; a reused member rather than a local
     * because checkmovement is on the hot path of the disassembler
     */
    std::vector<char> check;
    unsigned int piecenumber;
    std::vector<unsigned int> planar_block;

    /* RFW kernel selection, from the settings at construction: CPU
     * detection and the vector toggles never run in closureFull(), which
     * runs once per search node.
     */
    bool use_avx512_kernel = false;
    bool use_avx2_kernel = false;
    bool use_neon_kernel = false;
    /* the 16-bit closure kernels (settings.closure16) */
    bool use_avx2_16 = false;
    bool use_avx512bw_16 = false;
    /* the closure's 16-bit block, rows padded to a multiple of the
     * kernel's lanes (16 or 32) */
    std::vector<uint16_t> planar16;
    /* closure of direction d in 16 bits; false (nothing changed) when a
     * value does not fit */
    bool closure16(unsigned int d, unsigned int n, unsigned int rowStep, unsigned int dirs);

    /* The pair distances of the state analysed last (before the closure,
     * which can not be undone), that state and its pieces, for prepare() to
     * start from. prevSearch is refcounted, so it is still there to compare
     * with. */
    std::vector<unsigned int> prevFill;
    disassemblerNode_c * prevSearch = nullptr;
    std::vector<unsigned int> prevPieces;
    std::vector<uint64_t> moveScratch;
    bool pairReuse = true;

    std::unique_ptr<countingNodeHash> nodes;

    /* The search with bit masks (settings.groupMasks), used when byGroups:
     * the pieces that move together come from groups, and the moves in a
     * direction are listed as groups, a node made only for those that are
     * new. Which moves find() returns, and their order, is the same. */
    std::unique_ptr<moveGroups_c> groups;
    bool byGroups = false;
    struct slide_t {
      uint64_t group;       ///< the pieces that move in direction nextdir
      unsigned int amount;
    };
    /* the slides in direction nextdir found so far, for what nodes is
     * without the masks, and a hash table of their indices + 1 */
    std::vector<slide_t> slides;
    std::vector<uint32_t> slideTable;
    size_t mergeWith = 0, mergeNext = 0;
    /** add the slide; false when it is there already */
    bool addSlide(uint64_t group, unsigned int amount);
    void clearSlides(void);
    disassemblerNode_c * findByGroups(void);

    /* the states find() need not return again (init_find), and to look a
     * slide up in there: the hash sum of the searchnode and the factors for
     * its number of pieces (disassemblerNode_c::hashSum) */
    bool skipKnownStates = true;
    std::span<const nodeHash> known;
    unsigned int searchSum = 0;
    std::vector<unsigned int> factors;
    bool isKnown(uint64_t group, unsigned int amount) const;
    disassemblerNode_c * nodeOfGroup(uint64_t group, unsigned int amount);
    uint64_t movingGroup(unsigned int piece, unsigned int step);

    /* these variables are used for the routine that looks
     * for the pieces to move find, checkmovement
     */
    int nextpiece = 0, next_pn = 0, nextstate = -1, state99nextState = 0;
    unsigned int nextdir = 0;
    unsigned int maxstep = static_cast<unsigned int>(-1), nextstep = 0;
    disassemblerNode_c * state99node = nullptr;
    disassemblerNode_c * searchnode = nullptr;
    const std::vector<unsigned int> * pieces = nullptr;

    void prepare(void);
    /** how far piece i of the search node gets before it hits piece j, per direction */
    void getMoValue(unsigned int i, unsigned int j, unsigned int * values);
    void getMoValueCyclic(unsigned int i, unsigned int j, unsigned int * values);
    void updatePair(unsigned int i, unsigned int j);
    /* Query the movement cache for all pairwise piece movements */
    void prepareFill(void);
    /* the same for the pairs that stand differently than in prevSearch */
    void updateFill(void);
    /* Compute transitive closure of the movement matrix to fixpoint */
    void closureFull(void);
    bool checkmovement(unsigned int maxPieces, unsigned int nextstep);
    /* the slide checkmovement just admitted moves the very group that can
     * leave that way (skipPartialRemovals); movement[] is kept as it was */
    bool slideIsPartOfRemoval(void);
    /* a removal find() returns: its group, for skipPartialRemovals' turns */
    void noteRemoval(const disassemblerNode_c * n);
    bool skipPartialRemovals = false;
    std::vector<unsigned int> slidScratch;
    disassemblerNode_c * newNode(unsigned int amount);
    void placeMoved(disassemblerNode_c * n, unsigned int i, unsigned int dir, unsigned int amount) const;
    disassemblerNode_c * newNodeMerge(const disassemblerNode_c *n0, const disassemblerNode_c *n1);

  public:

    /**
     * Instrumentation counters for the move search.
     *
     * Cumulative since construction or the last resetStats() call, across
     * all uses (find/findMatching/completeFind). Behavior-neutral:
     * nothing in the search reads these.
     */
    struct stats_s {
      unsigned long checkCalls = 0;    ///< checkmovement() invocations
      unsigned long checkSuccess = 0;  ///< ... that admitted a move
      unsigned long nodesReturned = 0; ///< nodes handed out via find()
    };

  private:

    stats_s stats;

    /**
     * Rotation moves: tables and caches shared with all other disassemblers
     * of the solve. Empty when rotation moves are off, in which case no
     * rotation code runs at all.
     */
    std::shared_ptr<rotationContext_c> rotation;

    /* Rotation phase of find() (state 3), only entered with tables: all
     * rotation moves of the search node are generated at once on entry and
     * then handed out one per call. */
    std::shared_ptr<const solverSpec_t> rotationProblem;
    std::vector<const voxel_c *> partVoxels;      ///< shape of every part
    std::vector<unsigned int> piecePart;          ///< part of every piece
    /* cells of part p in orientation t relative to its hotspot, built lazily */
    std::vector<std::vector<std::vector<rotationGeometry::cell_t>>> hotspotCells;
    std::vector<disassemblerNode_c *> rotationNodes;
    size_t nextRotation = 0;
    bool rotationsListed = false;
    /* the groups (bits by piece index) the removals found so far in this
     * search take out, for skipPartialRemovals' turns */
    std::vector<uint32_t> removedGroups;

    /* Pieces of a (sub)problem are bitmask bits; beyond this many no
     * rotation moves are generated. */
    static constexpr unsigned int MAX_ROTATION_PIECES = 32;

    /* The pivots at which piece j blocks piece i on every path (see
     * blockingPivots) live in the context's cache, shared by all workers;
     * this is the worker's own lock-free first level in front of it, with
     * the sets the full shared cache refused. Cleared by byte budget so a
     * worker cannot accumulate unbounded local copies. */
    static constexpr size_t MAX_LOCAL_BYTES = size_t(8) << 20;
    static constexpr size_t LOCAL_NODE_BYTES = 48;
    std::unordered_map<rotationPairKey_t, const rotationPivotSet_t *, rotationPairKeyHash_t> localPairs;
    std::vector<std::unique_ptr<rotationPivotSet_t>> ownPairs;
    size_t localPairBytes = 0;
    std::vector<std::pair<int, int>> pivotScratch;

    /* the cubes of a part in an orientation in the in-plane frame of an
     * axis, relative to the hotspot and sorted by layer, with their
     * footprint: what blockingPivots pairs up on a cache miss */
    struct planeCells_t {
      struct cube_t {
        int layer, u, v;
        bool operator<(const cube_t & o) const { return layer < o.layer; }
      };
      std::vector<cube_t> cubes;
      int umin = 0, umax = 0, vmin = 0, vmax = 0;
    };
    /* [part][trans * 3 + axis], built lazily */
    std::vector<std::vector<planeCells_t>> planeCellCache;

    const std::vector<rotationGeometry::cell_t> & cellsAroundHotspot(unsigned int part, unsigned int trans);
    const planeCells_t & planeCells(unsigned int part, unsigned int trans, unsigned int axis);
    std::unique_ptr<rotationPivotSet_t> computeBlockingPivots(unsigned int i, unsigned int j, unsigned int axis, unsigned int sense);
    const rotationPivotSet_t * blockingPivots(unsigned int i, unsigned int j, unsigned int axis, unsigned int sense);
    void listRotations(void);
    disassemblerNode_c * findRotation(void);
    void addRotationNode(uint32_t group, unsigned int axis, unsigned int sense, int pu, int pv, int path, bool inverse);
    void clearRotations(void);

  public:

    /**
     * construct the analyser for this concrete problem.
     * This can not be changed, once you done that but you can analyse
     * many positions. Rotation moves are considered iff rotationTables is
     * given (see rotationContextFor). The settings choose the closure
     * kernels (disassemblerVector and the vector instructions).
     */
    movementAnalysator_c(std::shared_ptr<const solverSpec_t> puz, const solverSettings_t & settings,
                         std::shared_ptr<rotationContext_c> rotationContext = nullptr,
                         std::shared_ptr<movementCache_c> sharedCache = nullptr);

    /** The rotation tables in use, nullptr when rotation moves are off. */
    rotationContext_c * getRotationContext(void) const { return rotation.get(); }
    ~movementAnalysator_c(void);

    /** Bring a start node, made from an assembly or from another node, into
     *  the form the nodes of find() have: on a grid with an axis the turn
     *  about it is in the x coordinate, not in the orientation, and wrapped
     *  (disassemblerNode_c::wrapX). Nothing to do on other grids. */
    void normaliseStart(disassemblerNode_c * start) const;

    /** whether the grid has an axis, so that nodes hold x coordinates wrapped */
    bool isCyclic(void) const { return cyclicX != 0; }

    /** How far the x coordinate of piece i really went in the move that led to
     *  node n, which holds it wrapped: 0 for a piece that stayed. */
    int unwrappedStepX(const disassemblerNode_c * n, unsigned int i) const;

    /* you use either the 2 functions below, or completeFind
     * the below functions return one possible movement after another and you can stop as soon
     * as you want, while completeFind will always find all possible movements
     *
     * to use the functions below first call init_find and then repeatedly find until
     * either you don't want no more, or find returns 0
     */
    /** known: tables of states the caller has already. find() may leave out
     *  moves to them, but need not. They may change, and must stay until the
     *  next init_find or the last find. */
    void init_find(disassemblerNode_c * nd, const std::vector<unsigned int> & pieces,
                   std::span<const nodeHash> known = {});
    disassemblerNode_c * find(void);

    /**
     * Leave out the slides that are only a removal partway: a group of
     * pieces that find() removes in a direction is not also returned slid
     * 1, 2, ... units that way (for a free piece that was thousands of
     * moves, one per unit, up to the "infinite" distance). A slide of a
     * smaller group, before the group grows into the one that comes out,
     * is still returned. Nor are the turns of a group that can come out,
     * or of the rest against it (the same motion): a removable piece turns
     * about every pivot it reaches. Off by default: the disassembler stops
     * at the first removal and never meets those slides or turns; the
     * movement tree of the redesigned GUI turns it on.
     */
    void setSkipPartialRemovals(bool skip) { skipPartialRemovals = skip; }

    void completeFind(disassemblerNode_c * searchnode, const std::vector<unsigned int> & pieces, std::vector<disassemblerNode_c*> * result);

    /**
     * or use findMatching to find a very specific move
     * this involves the pieces in the given vector and the piece must be moved in the given direction
     * as few pieces as possible will be moved to achieve this
     * just as completeFind this is complete with init_find, so nothing else needs to be called
     */
    disassemblerNode_c * findMatching(disassemblerNode_c * nd, const std::vector<unsigned int> & pcs, unsigned int piece, int dx, int dy, int dz);

    /** current instrumentation counters (see stats_s) */
    const stats_s & getStats(void) const { return stats; }

    /** zero all instrumentation counters */
    void resetStats(void) { stats = stats_s(); }

  private:

    // no copying and assigning
    movementAnalysator_c(const movementAnalysator_c&) = delete;
    movementAnalysator_c& operator=(const movementAnalysator_c&) = delete;

};

#endif
