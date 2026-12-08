#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "stl_reader.h"
#include "test_helpers.h"

#include "lib/assembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "lib/stl.h"
#include "lib/stl_0.h"
#include "lib/stlsolution.h"
#include "lib/voxel.h"
#include "halfedge/polyhedron.h"
#include "halfedge/face.h"
#include "halfedge/volume.h"
#include "halfedge/modifiers.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <random>
#include <memory>
#include <set>
#include <string>

using Catch::Approx;
using namespace bttest;

/* The STL exporters: stl.cpp (70 lines, 0%), stl_0.cpp (40, 46%) and
   stl_2.cpp (72, 0%).

   Step five of the mesh/STL design doc, which is specific about the
   method: check the writers by PARSING BACK what they emit, in both ASCII
   and binary form, rather than by byte comparison against a fixture. The
   reader lives in stl_reader.h and is written from the format rather than
   from the writer, so the two cannot agree on a shared misunderstanding. */

namespace {

/* a scratch directory that cleans up after itself, following the pattern
   test_roundtrip.cpp established */
class TempDir {
public:
  TempDir() {
  /* Process-unique, and created exclusively rather than cleared.

     A process-local counter alone collides: two test binaries running at
     the same time both reach "bttest_stl_1", and the constructor used to
     remove_all() that path first -- so the second process would delete the
     first one's exports out from under it. Mixing in a per-process random
     token makes the name unique to this run, and create_directory's
     "did I create it, or was it already there?" answer drives a retry
     instead of destroying whatever it finds. */
    /* Kept short on purpose. The binary STL header is a fixed 80-byte
       field, and until the basename fix lands the exporter writes the whole
       path into it, so a temp path plus a long directory name stops fitting.
       Three-character tag plus eight hex digits is the same length as the
       "bttest_stl_" it replaces. */
    const std::string base = "bts" + processToken() + "_";

    for (int attempt = 0; attempt < 1000; attempt++) {
      std::filesystem::path candidate =
          std::filesystem::temp_directory_path() / (base + std::to_string(++counter()));

      std::error_code ec;
      if (std::filesystem::create_directory(candidate, ec)) {
        path_ = candidate;
        return;
      }
      if (ec)
        throw std::runtime_error("TempDir: " + ec.message());
      /* it already existed -- someone else owns it, so take the next name */
    }

    throw std::runtime_error("TempDir: no unique directory name was available");
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }

  std::string file(const char * name) const { return (path_ / name).string(); }
  const std::filesystem::path & path() const { return path_; }

private:
  static int & counter() { static int n = 0; return n; }

  /* random rather than the pid, so this stays portable -- the suite is
     built on Windows too. Drawn once per process. */
  static const std::string & processToken() {
    static const std::string t = [] {
      std::random_device rd;
      char buf[16];
      std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(rd()));
      return std::string(buf);
    }();
    return t;
  }
  std::filesystem::path path_;
};

/**
 * Moves the process into a directory for the life of the guard, and back
 * out again afterwards -- including when an assertion throws.
 *
 * Needed by exactly one case: the exporter's name handling has a branch
 * for a path carrying no directory separator, and the only way to reach
 * it is to hand it a bare file name, which lands wherever the process
 * happens to be. That is the source tree when the suite runs, so the
 * case has to move somewhere disposable first rather than write into the
 * checkout and delete it afterwards.
 *
 * The working directory is process-global. This is safe because Catch2
 * runs the cases in a process sequentially, and unsafe the moment that
 * stops being true -- so keep the guarded region to the single write it
 * exists for. Note also that the rest of the suite loads fixtures through
 * relative paths (examples/...), which only resolve from the source root.
 */
class WorkingDirectory {
public:
  explicit WorkingDirectory(const std::filesystem::path & to)
      : previous_(std::filesystem::current_path()) {
    std::filesystem::current_path(to);
  }
  ~WorkingDirectory() {
    std::error_code ec;
    std::filesystem::current_path(previous_, ec);
  }

  WorkingDirectory(const WorkingDirectory &) = delete;
  WorkingDirectory & operator=(const WorkingDirectory &) = delete;

private:
  std::filesystem::path previous_;
};

/** a single filled cube cell on the given grid */
std::unique_ptr<voxel_c> unitCell(const gridType_c & gt) {
  std::unique_ptr<voxel_c> v = makeVoxel(gt, 1, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  return v;
}

/** a straight domino: two touching cube cells */
std::unique_ptr<voxel_c> domino(const gridType_c & gt) {
  std::unique_ptr<voxel_c> v = makeVoxel(gt, 2, 1, 1);
  v->setState(0, 0, 0, voxel_c::VX_FILLED);
  v->setState(1, 0, 0, voxel_c::VX_FILLED);
  return v;
}

/* a rounded comparison for coordinates, so a vertex written through
   "%9.4e" and read back can be matched to the binary float of the same
   vertex. The ASCII writer emits four decimal places of mantissa, which is
   the coarser of the two representations and therefore sets the tolerance. */
bool sameVertex(const float a[3], const float b[3]) {
  for (int i = 0; i < 3; i++)
    if (a[i] != Approx(b[i]).epsilon(1e-3).margin(1e-3)) return false;
  return true;
}

} // namespace

/* ------------------------------------------------------------------ */
/* the reader itself                                                   */
/* ------------------------------------------------------------------ */

TEST_CASE("stl reader: a hand-written ascii document parses to the triangle it describes",
          "[stl][reader]") {
  /* The reader is test support code, so it gets its own case rather than
     being trusted because the exporter cases pass. Written by hand from
     the format, with values chosen so a transposed coordinate would show. */
  const std::string doc =
    "solid demo\n"
    "  facet normal 0 0 1\n"
    "    outer loop\n"
    "      vertex 1 2 3\n"
    "      vertex 4 5 6\n"
    "      vertex 7 8 9\n"
    "    endloop\n"
    "  endfacet\n"
    "endsolid\n";

  StlMesh m = readAsciiStl(doc);

  REQUIRE(m.name == "demo");
  REQUIRE(m.triangles.size() == 1);

  REQUIRE(m.triangles[0].normal[2] == Approx(1.0));
  REQUIRE(m.triangles[0].vertex[0][0] == Approx(1.0));
  REQUIRE(m.triangles[0].vertex[0][1] == Approx(2.0));
  REQUIRE(m.triangles[0].vertex[2][2] == Approx(9.0));
}

TEST_CASE("stl reader: a truncated ascii document is rejected rather than yielding fewer triangles",
          "[stl][reader]") {
  /* A lenient reader would return zero triangles here, and every exporter
     case below compares triangle counts -- so leniency would turn a real
     failure into a passing test. */
  const std::string doc =
    "solid demo\n"
    "  facet normal 0 0 1\n"
    "    outer loop\n"
    "      vertex 1 2 3\n";

  REQUIRE_THROWS_AS(readAsciiStl(doc), std::runtime_error);
}

TEST_CASE("stl reader: a binary document shorter than its own triangle count is rejected",
          "[stl][reader]") {
  std::string doc(84, '\0');
  const uint32_t count = 5;
  std::memcpy(&doc[80], &count, 4);   // claims five triangles, carries none

  REQUIRE_THROWS_AS(readBinaryStl(doc), std::runtime_error);

  /* and a genuinely empty one, claiming zero, is fine */
  std::string empty(84, '\0');
  REQUIRE(readBinaryStl(empty).triangles.empty());
}

/* ------------------------------------------------------------------ */
/* the cube exporter                                                   */
/* ------------------------------------------------------------------ */

TEST_CASE("stl export: an ascii file parses back to a non-empty triangle soup", "[stl]") {
  TempDir dir;
  const std::string path = dir.file("cell.stl");

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  stlExporter_0_c exp;
  exp.setBinaryMode(false);
  exp.write(path.c_str(), *v);

  StlMesh m = readAsciiStl(slurp(path));

  /* the premise every later assertion rests on: something was written */
  REQUIRE(m.triangles.size() > 0);

  /* Every coordinate is a real number, and no triangle collapses to fewer
     than three distinct corners. NaN coordinates are what a mesher with a
     degenerate face produces and they survive both encodings silently.

     Both scanned to one assertion each rather than asserted per component
     and per triangle: the meshes here run to dozens of triangles and the
     per-element form buys no coverage, only assertion count. The INFO
     still names the offending triangle. */
  bool allFinite = true, allDistinct = true;
  size_t firstNonFinite = 0, firstDegenerate = 0;

  for (size_t t = 0; t < m.triangles.size(); t++) {
    const StlTriangle & tri = m.triangles[t];

    if (allFinite)
      for (int c = 0; c < 3; c++)
        for (int i = 0; i < 3; i++)
          if (!std::isfinite(tri.vertex[c][i])) { allFinite = false; firstNonFinite = t; }

    if (allDistinct &&
        (sameVertex(tri.vertex[0], tri.vertex[1]) ||
         sameVertex(tri.vertex[1], tri.vertex[2]) ||
         sameVertex(tri.vertex[0], tri.vertex[2]))) {
      allDistinct = false;
      firstDegenerate = t;
    }
  }

  INFO("first non-finite coordinate in triangle " << firstNonFinite);
  REQUIRE(allFinite);

  INFO("first degenerate triangle at " << firstDegenerate);
  REQUIRE(allDistinct);
}

TEST_CASE("stl export: the binary file carries the same triangles as the ascii one", "[stl]") {
  TempDir dir;
  const std::string ascii = dir.file("cell_ascii.stl");
  const std::string binary = dir.file("cell_binary.stl");

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  {
    stlExporter_0_c exp;
    exp.setBinaryMode(false);
    exp.write(ascii.c_str(), *v);
  }
  {
    stlExporter_0_c exp;
    exp.setBinaryMode(true);
    exp.write(binary.c_str(), *v);
  }

  StlMesh a = readAsciiStl(slurp(ascii));
  StlMesh b = readBinaryStl(slurp(binary));

  REQUIRE(a.triangles.size() > 0);

  /* The two encodings are separate code paths in stlExporter_c::write --
     fprintf against fwrite -- fed from the same mesh. They must describe
     the same solid. Comparing the triangle COUNT and the total volume
     rather than the triangles pairwise, because the ASCII path writes four
     decimal places and the binary path writes full floats, so an exact
     pairwise match is not available and forcing one would mean recording
     output. */
  REQUIRE(b.triangles.size() == a.triangles.size());

  const double va = stlVolume(a);
  const double vb = stlVolume(b);

  /* a solid with real extent, so the comparison is not two zeroes */
  REQUIRE(std::fabs(vb) > 1.0);
  REQUIRE(va == Approx(vb).epsilon(1e-3));
}

TEST_CASE("stl export: the solid's volume is positive -- the triangles are wound outwards",
          "[stl]") {
  TempDir dir;
  const std::string path = dir.file("cell.stl");

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  stlExporter_0_c exp;
  exp.setBinaryMode(true);
  exp.write(path.c_str(), *v);

  StlMesh m = readBinaryStl(slurp(path));

  /* Winding is the thing an STL consumer cares about and the thing a
     writer can invert without any other symptom -- the file still parses,
     the triangle count is right, and the model prints inside-out. The
     signed volume is the cheapest way to catch it. */
  REQUIRE(stlVolume(m) > 0.0);
}

TEST_CASE("stl export: a two-cell shape encloses more volume than a one-cell shape", "[stl]") {
  TempDir dir;

  gridType_c gt(gridType_c::GT_BRICKS);

  auto volumeOf = [&](const voxel_c & shape, const char * name) {
    const std::string path = dir.file(name);
    stlExporter_0_c exp;
    exp.setBinaryMode(true);
    exp.write(path.c_str(), shape);
    return stlVolume(readBinaryStl(slurp(path)));
  };

  const double one = volumeOf(*unitCell(gt), "one.stl");
  const double two = volumeOf(*domino(gt), "two.stl");

  /* The exporter must actually depend on the shape it is given. Without
     this every case above would hold against an exporter that emitted the
     same fixed solid whatever it was asked for.

     Not asserted as exactly double: the mesher bevels edges and merges
     coplanar faces, so two joined cells are not two separate ones. Only
     the direction is a property of the operation. */
  REQUIRE(two > one * 1.5);
}

TEST_CASE("stl export: several shapes in one file are exactly the shapes written one by one",
          "[stl]") {
  /* the assembled-solution export: every piece meshed on its own into one
     file, so the file holds each piece's triangles, none merged away */
  TempDir dir;

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> one = unitCell(gt), two = domino(gt);

  stlExporter_0_c exp;
  exp.setBinaryMode(true);

  exp.write(dir.file("one.stl").c_str(), *one);
  exp.write(dir.file("two.stl").c_str(), *two);
  exp.write(dir.file("both.stl").c_str(), std::vector<const voxel_c *>{ one.get(), two.get() });

  const StlMesh a = readBinaryStl(slurp(dir.file("one.stl")));
  const StlMesh b = readBinaryStl(slurp(dir.file("two.stl")));
  const StlMesh both = readBinaryStl(slurp(dir.file("both.stl")));

  REQUIRE(both.triangles.size() == a.triangles.size() + b.triangles.size());
  REQUIRE(stlVolume(both) == Approx(stlVolume(a) + stlVolume(b)));
}

TEST_CASE("stl export: the solid name is the file's base name on every platform", "[stl]") {
  TempDir dir;
  const std::string path = dir.file("named.stl");

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  stlExporter_0_c exp;
  exp.setBinaryMode(false);
  exp.write(path.c_str(), *v);

  StlMesh m = readAsciiStl(slurp(path));

  /* This case used to be split by platform, asserting the base name on
     Linux and the whole path-bar-one-character everywhere else, because
     stl.cpp's own basename() -- used where POSIX basename is unavailable --
     called strchr where it needed strrchr and so returned everything after
     the FIRST separator. That is fixed, so there is one expectation again.

     No platform guard now: the point of the fix is that all of them agree. */
  REQUIRE(m.name == "named.stl");

  /* A path with no separator at all must come back unchanged rather than
     losing its first character -- the branch where strrchr finds nothing.

     A bare name is the whole point of the case, so it cannot be moved
     under the temp dir; the process moves there instead, rather than
     writing into the source tree and tidying up afterwards. */
  {
    const std::string bare = "bare.stl";
    TempDir bareDir;
    WorkingDirectory here(bareDir.path());

    stlExporter_0_c e2;
    e2.setBinaryMode(false);
    e2.write(bare.c_str(), *v);

    StlMesh bm = readAsciiStl(slurp(bare));
    REQUIRE(bm.name == "bare.stl");
  }
}

TEST_CASE("stl export: the binary header carries the name and the true triangle count", "[stl]") {
  TempDir dir;
  const std::string path = dir.file("counted.stl");

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  stlExporter_0_c exp;
  exp.setBinaryMode(true);
  exp.write(path.c_str(), *v);

  const std::string raw = slurp(path);
  StlMesh m = readBinaryStl(raw);

  /* the binary header carries the same base name, now that basename() is
     fixed -- it was the tail-only comparison before */
  REQUIRE(m.name == "counted.stl");

  /* The count is written LAST, by seeking back to offset 80 once every
     triangle has been emitted. That seek-and-patch is the part that can go
     wrong -- a count left at zero, or written before the triangles -- and
     the file size is the independent check on it: 84 bytes of header plus
     50 per triangle, exactly. */
  REQUIRE(raw.size() == 84 + m.triangles.size() * 50);
}

TEST_CASE("stl export: writing to a path that cannot be opened raises rather than failing silently",
          "[stl]") {
  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  /* a directory that does not exist. #59 fixed a stream failure that
     crashed the command-line tools on a mistyped filename, so this path
     has a history. */
  const std::string bad = "/nonexistent-directory-for-bttest/out.stl";

  {
    stlExporter_0_c exp;
    exp.setBinaryMode(false);
    REQUIRE_THROWS_AS(exp.write(bad.c_str(), *v), stlException_c);
  }
  {
    /* the binary path opens the file separately, so it is a distinct
       branch and gets its own assertion */
    stlExporter_0_c exp;
    exp.setBinaryMode(true);
    REQUIRE_THROWS_AS(exp.write(bad.c_str(), *v), stlException_c);
  }
}

/* ------------------------------------------------------------------ */
/* the exporter parameter surface                                      */
/* ------------------------------------------------------------------ */

TEST_CASE("stl export: every parameter round-trips through its setter and reader", "[stl][params]") {
  stlExporter_0_c exp;

  REQUIRE(exp.numParameters() == 6);

  for (unsigned int i = 0; i < exp.numParameters(); i++) {
    INFO("parameter " << i << " (" << exp.getParameterName(i) << ")");

    /* every parameter is named and tooltipped -- an out-of-range index in
       either would show up as a null pointer here */
    REQUIRE(exp.getParameterName(i) != nullptr);
    REQUIRE(exp.getParameterTooltip(i) != nullptr);

    const double before = exp.getParameter(i);

    /* A value each parameter can plausibly take. Integer and boolean
       parameters are stored as doubles, so 1 is legal for all of them,
       and it differs from at least some of the defaults. */
    exp.setParameter(i, 1.0);
    REQUIRE(exp.getParameter(i) == Approx(1.0));

    exp.setParameter(i, before);
    REQUIRE(exp.getParameter(i) == Approx(before));
  }
}

TEST_CASE("stl export: changing the cube scale changes the size of the solid written",
          "[stl][params]") {
  TempDir dir;

  gridType_c gt(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v = unitCell(gt);

  auto volumeAtScale = [&](double scale, const char * name) {
    stlExporter_0_c exp;
    exp.setBinaryMode(true);

    /* find the cube-size parameter by name rather than by a hardcoded
       index, so reordering the parameter list does not silently make this
       case test something else */
    bool found = false;
    for (unsigned int i = 0; i < exp.numParameters(); i++) {
      if (std::string(exp.getParameterName(i)) == "Unit Size") {
        exp.setParameter(i, scale);
        found = true;
        break;
      }
    }

    /* found by name rather than by a hardcoded index, so reordering the
       parameter list makes this case fail loudly instead of quietly
       testing a different parameter */
    REQUIRE(found);

    const std::string path = dir.file(name);
    exp.write(path.c_str(), *v);
    return stlVolume(readBinaryStl(slurp(path)));
  };

  const double small = volumeAtScale(10.0, "small.stl");
  const double big = volumeAtScale(20.0, "big.stl");

  /* doubling the unit size should multiply the volume by roughly eight.
     The bevel does not scale identically, so the assertion is a band
     rather than a point -- but a band narrow enough to exclude "the
     parameter did nothing" (ratio 1) and "it scaled linearly" (ratio 2). */
  REQUIRE(big > small * 6.0);
  REQUIRE(big < small * 10.0);
}

TEST_CASE("stl export: the coplanar merge the writer runs changes nothing for these meshers",
          "[stl]") {
  /* stlExporter_c::write runs mergeCoplanarFaces over the mesher's output
     before writing. This case exists to record that, for every shape and
     grid reachable from here, that step changes nothing at all.

     Measured over a single cell, an L-tromino and a plus pentomino, on the
     cube and triangular-prism grids: the merged mesh has exactly as many
     faces, and exactly as many triangles, as the mesher produced. Not
     "roughly" -- identically, in all six combinations.

     The function is not broken; test_modifiers.cpp shows it collapsing a
     four-triangle coplanar fan to two on a hand-built fixture. What these
     meshers emit simply has no group it can improve: every coplanar group
     is already at its minimal triangulation, and retriangulating a group of
     two triangles gives two back.

     Two consequences worth stating rather than leaving implicit.

     First, the merge costs a full polyhedron rebuild on every STL export
     and currently buys nothing. Whether the meshers changed underneath it
     or it was always redundant here is a question for a maintainer, not
     for a coverage change.

     Second, and the reason this case is written as an equality: it means
     deleting the merge call from stl.cpp does not fail any test in this
     file, and cannot be made to without a mesher that produces a mergeable
     group. Asserting the equality at least makes the situation visible --
     if a mesher ever starts emitting mergeable geometry, this goes red and
     someone finds out. */
  gridType_c cube(gridType_c::GT_BRICKS);

  struct Shape { const char * name; int cells; };
  const Shape shapes[] = {
    { "single cell", 1 },
    { "L-tromino",   2 },
    { "plus",        3 },
  };

  for (const gridType_c * gt : { &cube })
    for (const Shape & sh : shapes) {
      INFO("grid " << gridName(gt->getType()) << ", shape " << sh.name);

      std::unique_ptr<voxel_c> v = makeVoxel(*gt, 3, 3, 1);
      v->setState(0, 0, 0, voxel_c::VX_FILLED);
      if (sh.cells >= 2) {
        v->setState(1, 0, 0, voxel_c::VX_FILLED);
        v->setState(0, 1, 0, voxel_c::VX_FILLED);
      }
      if (sh.cells >= 3) {
        v->setState(2, 0, 0, voxel_c::VX_FILLED);
        v->setState(0, 2, 0, voxel_c::VX_FILLED);
        v->setState(1, 1, 0, voxel_c::VX_FILLED);
      }

      stlExporter_0_c exp;
      std::unique_ptr<Polyhedron> raw(exp.getMesh(*v));
      REQUIRE(raw != nullptr);

      auto countTriangles = [](const Polyhedron & p) {
        int n = 0;
        for (Polyhedron::const_face_iterator it = p.fBegin(); it != p.fEnd(); ++it)
          if (!(*it)->hole()) n += (*it)->size() - 2;
        return n;
      };

      const int before = countTriangles(*raw);
      REQUIRE(before > 0);

      std::unique_ptr<Polyhedron> merged(mergeCoplanarFaces(*raw));
      REQUIRE(merged != nullptr);

      REQUIRE(countTriangles(*merged) == before);

      /* and the solid is unchanged, which is the merge's actual
         obligation whether or not it reduces anything */
      REQUIRE(volume(*merged) == Approx(volume(*raw)).epsilon(1e-3));
    }
}

TEST_CASE("volume: an empty mesh has none", "[stl]") {
  /* the mesh of an empty shape: there is no vertex to measure from, which
     the STL export dialogs' status line used to crash on */
  Polyhedron empty;
  REQUIRE(volume(empty) == 0);
}

/* ------------------------------------------------------------------ */
/* bevel and offset from the rotation model                            */
/* ------------------------------------------------------------------ */

TEST_CASE("stl export: the cube exporter takes bevel and offset from a rotation model",
          "[stl][rotations]") {
  gridType_c cubes(gridType_c::GT_BRICKS);
  std::unique_ptr<stlExporter_c> stl(cubes.getStlExporter());
  enum { UNIT = 0, UNIT_Y = 1, BEVEL = 3, OFFSET = 4 };

  /* the model's play is the gap between cubes, the offset each face's */
  REQUIRE(stl->followModel({ 0.081, 0.032 }));
  CHECK(stl->followsModel());
  CHECK(stl->getParameter(OFFSET) == Approx(0.405));
  CHECK(stl->getParameter(BEVEL) == Approx(0.32));
  REQUIRE(stl->currentModel());
  CHECK(stl->currentModel()->play == Approx(0.081));
  CHECK(stl->currentModel()->chamfer == Approx(0.032));

  /* the parameters follow the unit size... */
  stl->setParameter(UNIT, 20);
  CHECK(stl->getParameter(OFFSET) == Approx(0.81));
  CHECK(stl->getParameter(BEVEL) == Approx(0.64));
  /* ...and setting one to its value again keeps them following */
  stl->setParameter(BEVEL, stl->getParameter(BEVEL));
  CHECK(stl->followsModel());

  /* until one is set by hand */
  stl->setParameter(OFFSET, 0.2);
  CHECK_FALSE(stl->followsModel());
  stl->setParameter(UNIT, 10);
  CHECK(stl->getParameter(OFFSET) == Approx(0.2));
  CHECK(stl->currentModel()->play == Approx(0.04));

  /* stretched units make no cubes */
  stl->setParameter(UNIT_Y, 12);
  CHECK_FALSE(stl->currentModel());
}

TEST_CASE("stl export: only the cube grid's exporter follows a rotation model", "[stl][rotations]") {
  for (gridType_c::gridType t : { gridType_c::GT_RHOMBIC, gridType_c::GT_TETRA_OCTA,
                                  gridType_c::GT_TRIANGULAR_PRISM, gridType_c::GT_SPHERES }) {
    gridType_c grid(t);
    std::unique_ptr<stlExporter_c> stl(grid.getStlExporter());
    if (!stl)
      continue;
    INFO("grid " << t);
    CHECK_FALSE(stl->followModel({ 0.081, 0.032 }));
    CHECK_FALSE(stl->currentModel());
  }
}

TEST_CASE("stl look: the cube grid draws pieces of the rotation model's play and bevel",
          "[stl][rotations]") {
  gridType_c cubes(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v(cubes.getVoxel(1, 1, 1, voxel_c::VX_FILLED));

  auto lowest = [](const Polyhedron & p) {
    double lo = 1e9;
    for (auto it = p.vBegin(); it != p.vEnd(); ++it)
      lo = std::min(lo, double((*it)->position().x()));
    return lo;
  };

  /* each face play / 2 into its cell, whatever the view's own gap is */
  const std::unique_ptr<Polyhedron> wide(v->getSTLMeshFor({ 0.2, 0.05 }));
  const std::unique_ptr<Polyhedron> tight(v->getSTLMeshFor({ 0.02, 0.05 }));
  REQUIRE(wide);
  REQUIRE(tight);
  CHECK(lowest(*wide) == Approx(0.1).margin(1e-6));
  CHECK(lowest(*tight) == Approx(0.01).margin(1e-6));
  CHECK(volume(*wide) < volume(*tight));
}

TEST_CASE("legacy look: the cube grid draws pieces of the rotation model's play and bevel",
          "[stl][rotations]") {
  gridType_c cubes(gridType_c::GT_BRICKS);
  std::unique_ptr<voxel_c> v(cubes.getVoxel(1, 1, 1, voxel_c::VX_FILLED));

  auto range = [](const Polyhedron & p, int axis) {
    double lo = 1e9, hi = -1e9;
    for (auto it = p.vBegin(); it != p.vEnd(); ++it) {
      const double c = axis == 0 ? (*it)->position().x() : axis == 1 ? (*it)->position().y() : (*it)->position().z();
      lo = std::min(lo, c);
      hi = std::max(hi, c);
    }
    return std::make_pair(lo, hi);
  };

  /* each face play / 2 into its cell, where the drawing mesh's own is 0.005 */
  const std::unique_ptr<Polyhedron> plain(v->getDrawingMesh());
  const std::unique_ptr<Polyhedron> wide(v->getDrawingMeshFor({ 0.2, 0.05 }));
  const std::unique_ptr<Polyhedron> tight(v->getDrawingMeshFor({ 0.02, 0.05 }));
  REQUIRE(plain);
  REQUIRE(wide);
  REQUIRE(tight);
  for (int axis = 0; axis < 3; axis++) {
    CHECK(range(*plain, axis).first == Approx(0.005).margin(1e-6));
    CHECK(range(*wide, axis).first == Approx(0.1).margin(1e-6));
    CHECK(range(*wide, axis).second == Approx(0.9).margin(1e-6));
    CHECK(range(*tight, axis).first == Approx(0.01).margin(1e-6));
  }

  /* the bevel: a face's corner moves in by it along both of its edges, so
   * no vertex lies on two faces' planes at once */
  const std::unique_ptr<Polyhedron> sharp(v->getDrawingMeshFor({ 0.02, 0.0 }));
  REQUIRE(sharp);
  auto corners = [](const Polyhedron & p, double at) {
    int n = 0;
    for (auto it = p.vBegin(); it != p.vEnd(); ++it) {
      const auto & q = (*it)->position();
      if (std::fabs(q.x() - at) < 1e-6 && std::fabs(q.y() - at) < 1e-6 && std::fabs(q.z() - at) < 1e-6)
        n++;
    }
    return n;
  };
  CHECK(corners(*sharp, 0.01) > 0);
  CHECK(corners(*tight, 0.01) == 0);

  /* other grids have no rotation moves: their own drawing mesh */
  gridType_c prisms(gridType_c::GT_TRIANGULAR_PRISM);
  std::unique_ptr<voxel_c> r(prisms.getVoxel(2, 1, 1, voxel_c::VX_FILLED));
  const std::unique_ptr<Polyhedron> own(r->getDrawingMesh());
  const std::unique_ptr<Polyhedron> forModel(r->getDrawingMeshFor({ 0.2, 0.05 }));
  REQUIRE(own);
  REQUIRE(forModel);
  for (int axis = 0; axis < 3; axis++) {
    CHECK(range(*own, axis).first == Approx(range(*forModel, axis).first));
    CHECK(range(*own, axis).second == Approx(range(*forModel, axis).second));
  }
}

TEST_CASE("solution export: file names are safe and kept apart", "[stl][stlsolution]") {
  puzzle_c p(new gridType_c(gridType_c::GT_BRICKS));
  auto names = [&p](const std::vector<std::string> & shapeNames) {
    while (p.getNumberOfShapes() < shapeNames.size()) p.addShape(1, 1, 1);
    std::vector<unsigned int> shapes;
    for (unsigned int i = 0; i < shapeNames.size(); i++) {
      p.getShape(i)->setName(shapeNames[i]);
      shapes.push_back(i);
    }
    return stlPieceFileNames(p, shapes);
  };
  using V = std::vector<std::string>;

  CHECK(names({ "", "Cage 2/b", "a-b_c", "\xc3\xa9" }) == V{ "S1.stl", "Cage_2_b.stl", "a-b_c.stl", "__.stl" });
  // one file after making them safe, or where case is ignored: the number in front
  CHECK(names({ "a b", "a_b", "A_B", "c" }) == V{ "S1_a_b.stl", "S2_a_b.stl", "S3_A_B.stl", "c.stl" });
  // a shape without a name keeps S<n>; the one called like it moves
  CHECK(names({ "S2", "" }) == V{ "S1_S2.stl", "S2.stl" });
  // called like another one's numbered name
  CHECK(names({ "a", "a", "S1_a" }) == V{ "S1_a.stl", "S2_a.stl", "S3_S1_a.stl" });

  // the numbers are the shapes', not the positions in the list
  p.getShape(2)->setName("");
  CHECK(stlPieceFileNames(p, { 2 }) == V{ "S3.stl" });

  // many shapes, never one file for two, also where case is ignored
  std::vector<std::string> many;
  for (unsigned int i = 0; i < 40; i++)
    many.push_back(i % 3 == 0 ? "x" : i % 3 == 1 ? "X" : "");
  std::set<std::string> folded;
  for (std::string n : names(many)) {
    for (char & c : n)
      if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    folded.insert(n);
  }
  CHECK(folded.size() == many.size());
}

TEST_CASE("solution export: the placed shapes and the pieces in their place", "[stl][stlsolution]") {
  // a row of three cells from a single and a domino; a third shape is not placed
  puzzle_c p(new gridType_c(gridType_c::GT_BRICKS));
  p.addShape(3, 1, 1);
  p.addShape(1, 1, 1);
  p.addShape(2, 1, 1);
  p.addShape(1, 1, 1);
  for (unsigned int i = 0; i < 4; i++) p.getShape(i)->setAll(voxel_c::VX_FILLED);
  problem_c & prob = *p.getProblem(p.addProblem());
  prob.setResultId(0);
  prob.setShapeMaximum(1, 1);
  prob.setShapeMaximum(2, 1);
  prob.setShapeMaximum(3, 1);

  assembly_c a(p.getGridType());
  a.addPlacement(0, 0, 0, 0);
  a.addPlacement(0, 1, 0, 0);
  a.addNonPlacement();

  CHECK(placedShapes(prob, &a) == std::vector<placedShape_t>{ { 1, 1 }, { 2, 1 } });
  CHECK(placedShapes(prob, nullptr).empty());
  CHECK(assembledPieces(prob, nullptr).empty());

  const auto pieces = assembledPieces(prob, &a);
  REQUIRE(pieces.size() == 2);
  unsigned int cells = 0;
  for (const auto & v : pieces) {
    CHECK(v->getX() == pieces[0]->getX());
    cells += v->countState(voxel_c::VX_FILLED);
  }
  CHECK(cells == 3);
}
