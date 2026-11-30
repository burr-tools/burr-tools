#ifndef BTTEST_TEST_HELPERS_H
#define BTTEST_TEST_HELPERS_H

#include "lib/assembler.h"
#include "lib/assembly.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/rotationgeometry.h"
#include "lib/solution.h"
#include "lib/solver_config.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solver/solverspec.h"
#include "lib/symmetries.h"
#include "lib/voxel.h"
#include "lib/latticegridinfo.h"

#include <cstdlib>
#include <initializer_list>
#include <sstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <tuple>
#include <vector>

namespace bttest {

/** every grid type BurrTools supports, for parametrized cases (type 1, the
 *  native triangular prisms, is only read and converted: C3) */
inline const gridType_c::gridType ALL_GRIDS[] = {
  gridType_c::GT_BRICKS,
  gridType_c::GT_SPHERES,
  gridType_c::GT_RHOMBIC,
  gridType_c::GT_TETRA_OCTA,
  gridType_c::GT_HEXAGONAL_PRISM,
  gridType_c::GT_CAIRO_PRISM,
  gridType_c::GT_RHOMBIC_TETRAHEDRA,
  gridType_c::GT_OCTAHEDRAL_TETRAHEDRA,
  gridType_c::GT_DESCRIBED_BRICKS,
  gridType_c::GT_TRIANGULAR_PRISM,
};

/** the native grids only: for cases that address cells by coordinate,
 *  which on the described grids (NG's grids as data) are not voxels in
 *  general; their voxel spaces are tested in test_lattice_voxel.cpp */
inline const gridType_c::gridType NATIVE_GRIDS[] = {
  gridType_c::GT_BRICKS,
  gridType_c::GT_SPHERES,
  gridType_c::GT_RHOMBIC,
  gridType_c::GT_TETRA_OCTA,
};

/** a readable name, so a parametrized failure says which grid broke */
inline const char * gridName(gridType_c::gridType t) {
  switch (t) {
    case gridType_c::GT_BRICKS:           return "GT_BRICKS";
    case gridType_c::GT_LEGACY_TRIANGULAR_PRISM: return "GT_LEGACY_TRIANGULAR_PRISM";
    case gridType_c::GT_SPHERES:          return "GT_SPHERES";
    case gridType_c::GT_RHOMBIC:          return "GT_RHOMBIC";
    case gridType_c::GT_TETRA_OCTA:       return "GT_TETRA_OCTA";
    case gridType_c::GT_HEXAGONAL_PRISM:  return "GT_HEXAGONAL_PRISM";
    case gridType_c::GT_CAIRO_PRISM:      return "GT_CAIRO_PRISM";
    case gridType_c::GT_RHOMBIC_TETRAHEDRA:    return "GT_RHOMBIC_TETRAHEDRA";
    case gridType_c::GT_OCTAHEDRAL_TETRAHEDRA: return "GT_OCTAHEDRAL_TETRAHEDRA";
    case gridType_c::GT_DESCRIBED_BRICKS:      return "GT_DESCRIBED_BRICKS";
    case gridType_c::GT_TRIANGULAR_PRISM: return "GT_TRIANGULAR_PRISM";
    default:                              return "unknown";
  }
}

/** an empty voxel space of the given grid; the caller owns it */
inline std::unique_ptr<voxel_c> makeVoxel(const gridType_c & gt,
                                          unsigned int x, unsigned int y, unsigned int z) {
  return std::unique_ptr<voxel_c>(gt.getVoxel(x, y, z, voxel_c::VX_EMPTY));
}

/* voxel_c stores its grid as a raw `const gridType_c *` (voxel.h:58), not a
   shared/owned reference. A `const gridType_c &` parameter happily binds to
   a temporary (e.g. makeVoxel(gridType_c(gridType_c::GT_BRICKS), 2,2,2)),
   which is destroyed at the end of the full expression, leaving the
   returned voxel_c's transform()/selfSymmetries()/normalizeTransformation()
   reading freed memory. Deleting the rvalue overload turns that mistake
   into a compile error instead of a use-after-free. */
std::unique_ptr<voxel_c> makeVoxel(gridType_c &&, unsigned int, unsigned int, unsigned int) = delete;

/** a copy of an existing voxel space, built in the given grid; the caller owns it */
inline std::unique_ptr<voxel_c> copyVoxel(const gridType_c & gt, const voxel_c & orig) {
  return std::unique_ptr<voxel_c>(gt.getVoxel(orig));
}

/* same dangling-grid footgun as makeVoxel above. */
std::unique_ptr<voxel_c> copyVoxel(gridType_c &&, const voxel_c &) = delete;

/**
 * The coordinates the grid actually accepts, within a size x size x size box.
 *
 * GT_SPHERES, GT_RHOMBIC and GT_TETRA_OCTA accept only a sparse subset of
 * coordinates; a cell written outside it is not a differently-shaped piece,
 * it is not a piece at all. Anything that wants a fixture which is legal on
 * every grid has to ask the grid rather than address coordinates directly.
 */
inline std::vector<std::tuple<int, int, int>> validCoordinates(const voxel_c & v, int size) {
  std::vector<std::tuple<int, int, int>> out;

  for (int z = 0; z < size; z++)
    for (int y = 0; y < size; y++)
      for (int x = 0; x < size; x++)
        if (v.validCoordinate(x, y, z))
          out.emplace_back(x, y, z);

  return out;
}

/** how many of the shape's filled cells sit on coordinates the grid accepts */
inline unsigned int countValidFilled(const voxel_c & v) {
  unsigned int n = 0;

  for (unsigned int x = 0; x < v.getX(); x++)
    for (unsigned int y = 0; y < v.getY(); y++)
      for (unsigned int z = 0; z < v.getZ(); z++)
        if (v.validCoordinate(x, y, z) && v.getState(x, y, z) == voxel_c::VX_FILLED)
          n++;

  return n;
}

/**
 * A shape made of the first `cells` coordinates the grid accepts inside a
 * box of the given size, so it is a legal piece on every grid.
 *
 * Returns nullptr when the grid does not offer that many coordinates in a
 * box that size, so a caller can say so rather than silently testing a
 * smaller shape than it asked for.
 */
inline std::unique_ptr<voxel_c> legalShape(const gridType_c & gt, int size, unsigned int cells) {
  std::unique_ptr<voxel_c> v = makeVoxel(gt, size, size, size);

  std::vector<std::tuple<int, int, int>> coords = validCoordinates(*v, size);
  if (coords.size() < cells) return nullptr;

  for (unsigned int i = 0; i < cells; i++) {
    auto [x, y, z] = coords[i];
    v->setState(x, y, z, voxel_c::VX_FILLED);
  }

  return v;
}

/* a box big enough that every grid offers a workable number of valid
   coordinates inside it -- the tetra-octa grid is the sparsest, so it sets
   the floor */
constexpr int LEGAL_SHAPE_BOX = 6;


/**
 * Build a voxel space from ASCII layer art.
 *
 * One vector<string> per z-layer, one string per y-row, one character per x.
 * '#' is filled, '+' is variable, everything else is empty. Rows are padded
 * to the longest row found, so ragged art is legal.
 */
inline std::unique_ptr<voxel_c> fromLayers(const gridType_c & gt,
                                           std::initializer_list<std::vector<std::string>> layers) {
  unsigned int sz = static_cast<unsigned int>(layers.size());
  unsigned int sy = 0, sx = 0;

  for (const auto & layer : layers) {
    if (layer.size() > sy) sy = static_cast<unsigned int>(layer.size());
    for (const auto & row : layer)
      if (row.size() > sx) sx = static_cast<unsigned int>(row.size());
  }

  /* an empty layer list (or all-empty rows) yields sx == 0 || sy == 0 ||
     sz == 0. voxel_c's constructor computes bx1 = x-1 on that unsigned
     zero, which wraps to UINT_MAX and produces a wild bounding box instead
     of an obviously-broken shape. Guard here so a fixture typo like
     fromLayers(gt, {}) fails loudly at the call site instead of silently
     handing a corrupt voxel_c to the test body. */
  if (sx == 0 || sy == 0 || sz == 0)
    throw std::invalid_argument("fromLayers: layer art is empty, which would build a degenerate 0-sized voxel space");

  /* Described grids (NG's grids as data): the art's cells are not voxels
     there in general, so cell (x, y, z) goes to the lattice translate
     voxel + L (x, y, z) of one voxel, a linear image of the art. */
  if (gt.isDescribed()) {
    const latticeGridInfo_c & inf = latticeGridInfo_c::get(gt.getType());
    int c[3][3];
    for (int j = 0; j < 3; j++) inf.latticeColumn(j, c[j][0], c[j][1], c[j][2]);
    struct cell_s { int x, y, z; int state; };
    std::vector<cell_s> cells;
    int mx = 0, my = 0, mz = 0;
    unsigned int lz = 0;
    for (const auto & layer : layers) {
      for (unsigned int y = 0; y < layer.size(); y++)
        for (unsigned int x = 0; x < layer[y].size(); x++) {
          const char ch = layer[y][x];
          if (ch != '#' && ch != '+') continue;
          cell_s cl{ (int)x * c[0][0] + (int)y * c[1][0] + (int)lz * c[2][0],
                     (int)x * c[0][1] + (int)y * c[1][1] + (int)lz * c[2][1],
                     (int)x * c[0][2] + (int)y * c[1][2] + (int)lz * c[2][2],
                     ch == '#' ? voxel_c::VX_FILLED : voxel_c::VX_VARIABLE };
          mx = std::min(mx, cl.x); my = std::min(my, cl.y); mz = std::min(mz, cl.z);
          cells.push_back(cl);
        }
      lz++;
    }
    // a voxel position with room below it for the most negative cell
    int vx, vy, vz;
    inf.alignDown(mx, my, mz, vx, vy, vz);
    int bx = -1, by = 0, bz = 0;
    for (int z = 0; z < 12 && bx < 0; z++)
      for (int y = 0; y < 12 && bx < 0; y++)
        for (int x = 0; x < 12 && bx < 0; x++)
          if (inf.isVoxel(x - vx, y - vy, z - vz)) { bx = x - vx; by = y - vy; bz = z - vz; }
    if (bx < 0)
      throw std::logic_error("fromLayers: no voxel of the grid within 12x12x12 of the art's origin");
    int ex = 1, ey = 1, ez = 1;
    for (const auto & cl : cells) {
      ex = std::max(ex, bx + cl.x + 1);
      ey = std::max(ey, by + cl.y + 1);
      ez = std::max(ez, bz + cl.z + 1);
    }
    std::unique_ptr<voxel_c> v = makeVoxel(gt, ex, ey, ez);
    for (const auto & cl : cells)
      v->setState(bx + cl.x, by + cl.y, bz + cl.z, cl.state);
    v->initHotspot();
    return v;
  }

  std::unique_ptr<voxel_c> v = makeVoxel(gt, sx, sy, sz);

  unsigned int z = 0;
  for (const auto & layer : layers) {
    for (unsigned int y = 0; y < layer.size(); y++) {
      const std::string & row = layer[y];
      for (unsigned int x = 0; x < row.size(); x++) {
        if (row[x] == '#')      v->setState(x, y, z, voxel_c::VX_FILLED);
        else if (row[x] == '+') v->setState(x, y, z, voxel_c::VX_VARIABLE);
      }
    }
    z++;
  }

  return v;
}

/* same dangling-grid footgun as makeVoxel above. */
std::unique_ptr<voxel_c> fromLayers(gridType_c &&, std::initializer_list<std::vector<std::string>>) = delete;

/**
 * The chiral tetracube -- the "screw": cells (0,0,0) (1,0,0) (1,1,0) and
 * (1,1,1). Its mirror image is NOT reachable by any of the 24 proper
 * rotations of the cube.
 *
 * A *planar* shape will not do when chirality is the point, however
 * L-shaped: any flat shape can be flipped over by a 180-degree rotation
 * about an in-plane axis, which reproduces its mirror image, so every
 * planar polyomino is achiral once embedded in 3D. The screw is the
 * smallest polycube that genuinely is not.
 */
inline std::unique_ptr<voxel_c> screw(const gridType_c & gt) {
  return fromLayers(gt, {{"##",   // z = 0:  (0,0,0) (1,0,0)
                          ".#"},  //         (1,1,0)
                         {"..",   // z = 1:  (1,1,1)
                          ".#"}});
}

/**
 * True when some proper (non-mirror) rotation of `orig` reproduces `query`.
 *
 * Use it to assert a fixture really is chiral rather than assuming it, and
 * to check that a transformation something reported is one that genuinely
 * maps one shape onto the other.
 */
inline bool someRotationMatches(const gridType_c & gt, const voxel_c & orig, const voxel_c & query) {
  const symmetries_c * sym = gt.getSymmetries();

  for (unsigned char t = 0; t < sym->getNumTransformations(); t++) {
    std::unique_ptr<voxel_c> r = copyVoxel(gt, orig);
    if (r->transform(t) && query.identicalInBB(r.get(), false))
      return true;
  }

  return false;
}

/**
 * Deep-compare two puzzles for the properties a save/load roundtrip must
 * preserve: grid type, comment, comment-popup flag, colours, shapes
 * (including per-voxel state and colour), and problems with their names
 * and result shapes.
 *
 * This is NOT a complete comparison of everything the save format
 * persists. It deliberately does not look at: a shape's name, weight or
 * hotspot; a problem's part list (per-shape minimum/maximum), piece
 * groups, colour placement constraints, maxHoles, solveState, assembler
 * state, solutions, or a problem's numAssemblies/numSolutions/usedTime
 * (src/lib/problem.cpp:121-123 persists all three). A field missing from
 * this list can still be covered directly in a test body with its own
 * assertions (see the byte-fixpoint case in test_roundtrip.cpp, which
 * does cover the format in full because it compares the serialized
 * document rather than the in-memory object).
 *
 * Name it for what it checks, not for what it sounds like it checks: this
 * is a narrow "did the roundtrip preserve the fields we track" probe, not
 * a general-purpose "are these puzzles the same" comparison -- notably, a
 * shape's name is the single most conspicuous thing it ignores. Do not
 * reach for this as an "unchanged" check elsewhere without first checking
 * the omissions list above.
 *
 * A note for whoever extends this: three problem_c accessors assert
 * before use and are unsafe to call unconditionally --
 * `getResultId()` asserts `resultValid()`, `getMaxHoles()` asserts
 * `maxHolesDefined()`, and `getNumAssemblies()`/`getNumSolutions()`/
 * `getUsedTime()` assert `solveState != SS_UNSOLVED`. Guard each before
 * reading it, the way the result-id comparison below guards on
 * `resultValid()`.
 *
 * Returns true when they match. Deliberately returns a plain bool rather
 * than asserting, so a caller can use it inside REQUIRE and get the whole
 * comparison reported as one assertion.
 */
inline bool puzzlesRoundtripEqual(const puzzle_c & a, const puzzle_c & b) {
  if (a.getGridType()->getType() != b.getGridType()->getType()) return false;
  if (a.getComment() != b.getComment()) return false;
  if (a.getCommentPopup() != b.getCommentPopup()) return false;

  if (a.colorNumber() != b.colorNumber()) return false;
  for (unsigned int i = 0; i < a.colorNumber(); i++) {
    unsigned char ar, ag, ab, br, bg, bb;
    a.getColor(i, &ar, &ag, &ab);
    b.getColor(i, &br, &bg, &bb);
    if (ar != br || ag != bg || ab != bb) return false;
  }

  if (a.getNumberOfShapes() != b.getNumberOfShapes()) return false;
  for (unsigned int s = 0; s < a.getNumberOfShapes(); s++) {
    const voxel_c * va = a.getShape(s);
    const voxel_c * vb = b.getShape(s);
    if (va->getX() != vb->getX()) return false;
    if (va->getY() != vb->getY()) return false;
    if (va->getZ() != vb->getZ()) return false;
    for (unsigned int i = 0; i < va->getXYZ(); i++) {
      if (va->getState(i) != vb->getState(i)) return false;
      if (va->getColor(i) != vb->getColor(i)) return false;
    }
  }

  if (a.getNumberOfProblems() != b.getNumberOfProblems()) return false;
  for (unsigned int p = 0; p < a.getNumberOfProblems(); p++) {
    const problem_c * pa = a.getProblem(p);
    const problem_c * pb = b.getProblem(p);
    if (pa->getName() != pb->getName()) return false;

    if (pa->resultValid() != pb->resultValid()) return false;
    if (pa->resultValid() && pa->getResultId() != pb->getResultId()) return false;
  }

  return true;
}

/** The solver settings tests run with: solverSettings_t{}, the defaults
 *  without the environment (a BURRTOOLS_ variable in the shell must not
 *  change what a test checks), as changed by the ScopedSettings in scope.
 *  The engines take settings at construction, so set them first. */
inline solverSettings_t & currentSettings() {
  static solverSettings_t s;
  return s;
}
inline const solverSettings_t & settings() { return currentSettings(); }

/** settings() with this many threads, for the pools and solvers that take
 *  their worker count from the settings */
inline solverSettings_t withThreads(unsigned int threads) {
  solverSettings_t s = settings();
  s.threads = threads;
  return s;
}

/** Changes settings() for one scope and restores them after:
 *  `ScopedSettings dlx; dlx->bitParallel = false;` */
class ScopedSettings {
  public:
    ScopedSettings() : saved(currentSettings()) {}
    ~ScopedSettings() { currentSettings() = saved; }
    ScopedSettings(const ScopedSettings &) = delete;
    ScopedSettings & operator=(const ScopedSettings &) = delete;
    solverSettings_t * operator->() { return &currentSettings(); }

  private:
    solverSettings_t saved;
};

/** Sets (or with nullptr unsets) an environment variable for one scope and
 *  restores what was there before. */
class ScopedEnv {
  public:
    ScopedEnv(const char * var, const char * value) : name(var) {
      if (const char * old = std::getenv(var)) {
        had = true;
        previous = old;
      }
      set(value);
    }
    ~ScopedEnv() { set(had ? previous.c_str() : nullptr); }
    ScopedEnv(const ScopedEnv &) = delete;
    ScopedEnv & operator=(const ScopedEnv &) = delete;

  private:
    void set(const char * value) {
#ifdef _WIN32
      _putenv_s(name.c_str(), value ? value : "");
#else
      if (value)
        setenv(name.c_str(), value, 1);
      else
        unsetenv(name.c_str());
#endif
    }
    std::string name, previous;
    bool had = false;
};

/* A brick puzzle of two pieces, a cube (piece 0, at the origin) and a bar
 * of two cubes along x (piece 1, at (5, 5, 0)), with one solution: the
 * turn r (its pieces are the local piece numbers 0 and 1, as in a
 * disassembly; with inverse, the others turn the other way), then piece 1
 * leaves along +z. Nothing checks that the turn is collision free: it is
 * for saving and loading turns. */
inline std::unique_ptr<puzzle_c> puzzleWithTurn(const stateRotation_t & r) {
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const gridType_c * gt = p->getGridType();
  std::unique_ptr<voxel_c> cube(gt->getVoxel(1, 1, 1, voxel_c::VX_FILLED));
  std::unique_ptr<voxel_c> bar(gt->getVoxel(2, 1, 1, voxel_c::VX_FILLED));
  p->addShape(std::move(cube));
  p->addShape(std::move(bar));
  problem_c & pr = *p->getProblem(p->addProblem());
  pr.setShapeMaximum(0, 1);
  pr.setShapeMinimum(0, 1);
  pr.setShapeMaximum(1, 1);
  pr.setShapeMinimum(1, 1);

  auto * a = new assembly_c(gt);
  a->addPlacement(0, 0, 0, 0);
  a->addPlacement(0, 5, 5, 0);

  int pos[2][3] = { { 0, 0, 0 }, { 5, 5, 0 } };
  unsigned int trans[2] = { 0, 0 };
  auto state = [&](void) {
    auto st = std::make_unique<state_c>(2);
    for (unsigned int i = 0; i < 2; i++) {
      st->set(i, pos[i][0], pos[i][1], pos[i][2]);
      st->setTrans(i, trans[i]);
    }
    return st;
  };
  std::vector<std::unique_ptr<state_c>> states;
  states.push_back(state());
  int hx, hy, hz;
  rotationGeometry::pivotOf(r.axis, r.pivotU, r.pivotV, &hx, &hy, &hz);
  for (unsigned int i : r.pieces) {
    rotationGeometry::turnAbout(&pos[i][0], &pos[i][1], &pos[i][2], hx, hy, hz, r.axis, r.turnSense());
    trans[i] = gt->getSymmetries()->transAdd(trans[i], rotationGeometry::quarterTurnTrans(r.axis, r.turnSense()));
  }
  states.push_back(state());
  states.back()->setRotation(r);
  pos[1][2] += 20000;
  states.push_back(state());

  auto * sep = new separation_c(nullptr, nullptr, std::vector<unsigned int>{ 0, 1 });
  std::vector<state_c> stateVec;
  stateVec.reserve(states.size());
  for (auto & s : states)
    stateVec.push_back(std::move(*s));
  sep->addstates(std::move(stateVec));

  pr.setAssembler(std::unique_ptr<assembler_c>());
  pr.addSolution(a, sep);
  pr.finishedSolving();
  return p;
}

/* the puzzle saved (as it saves by default) and loaded again */
inline std::unique_ptr<puzzle_c> savedAndLoaded(const puzzle_c & p, std::string * file = nullptr) {
  std::ostringstream out;
  p.save(out);
  if (file)
    *file = out.str();
  std::istringstream in(out.str());
  return puzzle_c::load(in);
}

/* the turn of the first state with one in the first solution's disassembly */
inline const stateRotation_t * firstTurn(const puzzle_c & p) {
  const separation_c * s = p.getProblem(0)->getSavedSolution(0)->getDisassembly();
  for (unsigned int i = 0; s && i <= s->getMoves(); i++)
    if (s->getState(i)->getRotation())
      return s->getState(i)->getRotation();
  return nullptr;
}

} // namespace bttest

#endif
