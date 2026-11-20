#include <catch2/catch_test_macros.hpp>

#include "lib/minkmesh.h"
#include "lib/gridtype.h"
#include "lib/voxel.h"
#include "lib/stl.h"
#include "lib/converter.h"
#include "lib/puzzle.h"
#include "halfedge/polyhedron.h"
#include "halfedge/face.h"
#include "halfedge/volume.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <utility>
#include <memory>
#include <random>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace {

/* a small shape on a grid: every valid cell of a block but the first
 * valid cell of the top layer, so that there are concave edges (the grid
 * type must outlive the voxel, which keeps a pointer to it) */
std::unique_ptr<voxel_c> shape(const gridType_c & gt, unsigned sx, unsigned sy, unsigned sz) {
  std::unique_ptr<voxel_c> v(gt.getVoxel(sx, sy, sz, voxel_c::VX_EMPTY));
  bool removed = false;
  for (unsigned z = 0; z < sz; z++)
    for (unsigned y = 0; y < sy; y++)
      for (unsigned x = 0; x < sx; x++) {
        if (!v->validCoordinate(x, y, z)) continue;
        if (z == sz - 1 && !removed) { removed = true; continue; }
        v->setState(x, y, z, voxel_c::VX_FILLED);
      }
  return v;
}

/* the distance of p, on the plane of the convex polygon pts with unit
 * normal nrm, from the polygon: 0 inside */
double polygonDistance(const Vector3Df & p, const std::vector<Vector3Df> & pts, const Vector3Df & nrm) {
  const Vector3Df turn = (pts[1] - pts[0]) ^ (pts[2] - pts[0]);
  bool inside = true;
  double best = 1e300;
  for (size_t i = 0; i < pts.size(); i++) {
    const Vector3Df a = pts[i], e = pts[(i + 1) % pts.size()] - a;
    if (((e ^ (p - a)) * nrm) * (turn * nrm) < 0) inside = false;
    double s = (e * (p - a)) / (e * e);
    s = s < 0 ? 0 : s > 1 ? 1 : s;
    best = std::min(best, (double)(p - a - e * (float)s).module());
  }
  return inside ? 0 : best;
}

struct grid_test_def_s {
  gridType_c::gridType g = gridType_c::GT_BRICKS;
  unsigned sx = 0;
  unsigned sy = 0;
  unsigned sz = 0;
  const char * name = nullptr;
};

} // namespace

TEST_CASE("Minkowski mesher: prism, rhombic and tetra-octa shapes, both variants", "[minkmesh]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 4, 3, 2, "prism" },
    { gridType_c::GT_RHOMBIC, 5, 5, 5, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 5, 5, 5, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v = shape(gt, gr.sx, gr.sy, gr.sz);
    for (bool fills : { true, false })
      for (bool split : { false, true }) {
        std::string err;
        std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.02, 0.05, fills, split, err));
        INFO(gr.name << " fills " << fills << " split " << split << ": " << err);
        REQUIRE(p);
        CHECK(p->numFaces() > 0);
        CHECK(p->check(false));
      }
  }
}

/* shape 2 of a user's clasp puzzle: its chamfer once splintered in the
 * view, because a Manifold Simplify between the Minkowski steps deleted
 * real material and left corners standing unchamfered. With interior
 * chamfers every edge is bevelled, so no edge may turn by more than about
 * 63 degrees; the splintered mesh had edges turning by 90. */
TEST_CASE("Minkowski mesher: a rhombic shape whose chamfer splintered", "[minkmesh]") {
  gridType_c gt(gridType_c::GT_RHOMBIC);
  std::unique_ptr<voxel_c> v(gt.getVoxel(10, 10, 10, voxel_c::VX_EMPTY));
  const int cells[][3] = {
    { 2, 1, 0 }, { 3, 2, 0 }, { 4, 2, 1 }, { 5, 2, 1 }, { 4, 3, 2 }, { 5, 3, 2 },
    { 3, 4, 2 }, { 6, 4, 2 }, { 6, 5, 2 }, { 4, 2, 3 }, { 7, 4, 3 }, { 3, 2, 4 },
    { 7, 3, 4 }, { 3, 2, 5 }, { 7, 3, 5 }, { 4, 2, 6 }, { 5, 2, 6 },
  };
  for (const auto & c : cells) {
    REQUIRE(v->validCoordinate(c[0], c[1], c[2]));
    v->setState(c[0], c[1], c[2], voxel_c::VX_FILLED);
  }
  std::string err;
  std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.02, 0.05, true, false, err));
  INFO(err);
  REQUIRE(p);
  REQUIRE(p->check(false));
  int sharp = 0;
  for (Polyhedron::const_edge_iterator it = p->eBegin(); it != p->eEnd(); ++it) {
    Vector3Df a = (*it)->face()->normal(), b = (*it)->twin()->face()->normal();
    a.normalize();
    b.normalize();
    if (a * b < 0.342f) sharp++;  /* cos 70 degrees */
  }
  CHECK(sharp == 0);
}

/* Rhombic cells for which a Minkowski step has a face with a hole whose
 * corner touches the tip of a notch in its outline: the face's two
 * wedges at that point are each bounded by an edge of the outline and
 * one of the hole. Its outline has to be traced through the point from
 * one loop into the other, or the triangulation of the face turns a
 * triangle over. */
TEST_CASE("Minkowski mesher: a face whose outline touches itself at a point", "[minkmesh]") {
  gridType_c gt(gridType_c::GT_RHOMBIC);
  std::unique_ptr<voxel_c> v(gt.getVoxel(13, 13, 13, voxel_c::VX_EMPTY));
  const int cells[][3] = {
    { 7, 6, 9 }, { 6, 7, 9 }, { 7, 3, 10 }, { 7, 6, 10 }, { 3, 7, 10 }, { 6, 7, 10 }, { 8, 7, 10 },
    { 2, 8, 10 }, { 7, 8, 10 }, { 7, 4, 11 }, { 4, 7, 11 }, { 5, 7, 11 }, { 9, 7, 11 }, { 7, 10, 11 },
    { 6, 4, 12 }, { 8, 4, 12 }, { 6, 5, 12 }, { 8, 5, 12 }, { 4, 6, 12 }, { 5, 6, 12 }, { 9, 6, 12 },
    { 4, 8, 12 }, { 5, 8, 12 }, { 9, 8, 12 }, { 6, 9, 12 }, { 8, 9, 12 }, { 6, 10, 12 }, { 8, 10, 12 },
  };
  for (const auto & c : cells) {
    REQUIRE(v->validCoordinate(c[0], c[1], c[2]));
    v->setState(c[0], c[1], c[2], voxel_c::VX_FILLED);
  }
  std::string err;
  std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.02, 0.05, true, false, err));
  INFO(err);
  REQUIRE(p);
  CHECK(p->check(false));
}

TEST_CASE("Minkowski mesher: the exporter and the view use it on the rhombic grid", "[minkmesh][stl]") {
  gridType_c gt(gridType_c::GT_RHOMBIC);
  std::unique_ptr<voxel_c> v = shape(gt, 5, 5, 5);
  std::unique_ptr<stlExporter_c> ex(gt.getStlExporter());
  ex->setParameter(0, 10); ex->setParameter(3, 0.5); ex->setParameter(4, 0.2);
  std::unique_ptr<Polyhedron> withFills(ex->getMesh(*v));
  ex->setParameter(5, 0);
  std::unique_ptr<Polyhedron> noFills(ex->getMesh(*v));
  CHECK(withFills->numFaces() > 0);
  CHECK(noFills->numFaces() > 0);
  CHECK(withFills->numFaces() != noFills->numFaces());
  /* The view mesh has to be the CHAMFERED one, not the flat fallback.

     getSTLMesh() is defensive: when the Minkowski mesher fails it logs to
     stderr and returns getFlatMesh() so the draw path cannot crash. That
     makes "numFaces() > 0" useless as a check that the chamfer mesher ran
     -- the flat mesh is non-empty too, and its faces are the plain cell
     faces, so the face-tagging, normal and containment assertions
     elsewhere in this file are satisfied by it as well. With only those,
     the mesher could be removed from the 3D view entirely and nothing
     here would go red; the prism, rhombic and tetra-octa render styles
     would quietly become unchamfered cubes-of-cells.

     A chamfer adds geometry: cutting every edge and corner off a cell
     produces strictly more faces than the flat mesh's one polygon per
     exposed cell face. */
  std::unique_ptr<Polyhedron> view(v->getSTLMesh());
  std::unique_ptr<Polyhedron> flat(v->getFlatMesh());
  CHECK(view->numFaces() > 0);
  CHECK(flat->numFaces() > 0);
  CHECK(view->numFaces() > flat->numFaces());
}

/* STL files of the test shapes for a look, when MINK_DUMP names a directory.

   Catch2 counts a case that runs no assertion as passed unless --warn
   NoAssertions is given, which this suite does not pass, so with MINK_DUMP
   unset this used to report green having checked nothing at all. The
   SUCCEED() below makes the skip explicit rather than silent, and the
   write is checked when the variable IS set. */
TEST_CASE("Minkowski mesher: dump the test shapes as STL", "[minkmesh][dump]") {
  const char * dir = getenv("MINK_DUMP");
  if (!dir) {
    SUCCEED("MINK_DUMP is not set, so there is nothing to dump");
    return;
  }
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 4, 3, 2, "prism" },
    { gridType_c::GT_RHOMBIC, 5, 5, 5, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 5, 5, 5, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v = shape(gt, gr.sx, gr.sy, gr.sz);
    std::unique_ptr<stlExporter_c> ex(gt.getStlExporter());
    ex->setParameter(0, 10); ex->setParameter(3, 0.5); ex->setParameter(4, 0.2);
    for (int fills = 1; fills >= 0; fills--) {
      ex->setParameter(5, fills);
      std::string name = std::string(dir) + "/" + gr.name + (fills ? "-fill" : "-nofill") + ".stl";
      REQUIRE_NOTHROW(ex->write(name.c_str(), *v));
    }
  }
}

/* random shapes on the three grids, both variants, a few gap / bevel
 * settings including the b = 2g tie: every result a valid polyhedron.
 * The view's mesh, split along the cell faces: the export's is the same
 * construction without the split. MINK_STRESS scales the count. */
TEST_CASE("Minkowski mesher: random shapes", "[minkmesh][stress]") {
  int count = getenv("MINK_STRESS") ? atoi(getenv("MINK_STRESS")) : 3;
  std::mt19937 rng(12345);
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 6, 4, 3, "prism" },
    { gridType_c::GT_RHOMBIC, 7, 7, 7, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 7, 7, 7, "tetra-octa" },
  };
  /* gap + 2 x 1.707 x bevel must stay below the cells' inradius (about
   * 0.29 for the tetrahedra); 0.02 / 0.04 is the b = 2g tie */
  const double settings[][2] = { { 0.02, 0.05 }, { 0.02, 0.04 }, { 0.03, 0.06 }, { 0.03, 0.0 }, { 0.0, 0.04 }, { 0.0, 0.0 } };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    for (int n = 0; n < count; n++) {
      /* a random connected blob: grow from a seed cell through face neighbours */
      std::unique_ptr<voxel_c> v(gt.getVoxel(gr.sx, gr.sy, gr.sz, voxel_c::VX_EMPTY));
      std::vector<std::array<int, 3> > cells;
      for (int tries = 0; cells.empty() && tries < 1000; tries++) {
        int x = rng() % gr.sx, y = rng() % gr.sy, z = rng() % gr.sz;
        if (v->validCoordinate(x, y, z)) { v->setState(x, y, z, voxel_c::VX_FILLED); cells.push_back({x, y, z}); }
      }
      unsigned target = 6 + rng() % 20;
      for (int tries = 0; cells.size() < target && tries < 2000; tries++) {
        const std::array<int, 3> & c = cells[rng() % cells.size()];
        int nx, ny, nz;
        unsigned face = rng() % 12;
        if (!v->getNeighbor(face, 0, c[0], c[1], c[2], &nx, &ny, &nz)) continue;
        if (nx < 0 || ny < 0 || nz < 0 || nx >= (int)gr.sx || ny >= (int)gr.sy || nz >= (int)gr.sz) continue;
        if (!v->validCoordinate(nx, ny, nz) || v->getState(nx, ny, nz) == voxel_c::VX_FILLED) continue;
        v->setState(nx, ny, nz, voxel_c::VX_FILLED); cells.push_back({nx, ny, nz});
      }
      for (const auto & s : settings)
        for (bool fills : { true, false }) {
          std::string err;
          std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, s[0], s[1], fills, true, err));
          INFO(gr.name << " shape " << n << " (" << cells.size() << " cells) g " << s[0] << " r " << s[1] << " fills " << fills << ": " << err);
          REQUIRE(p);
          CHECK(p->numFaces() > 0);
          CHECK(p->check(false));
        }
    }
  }
}

/* Shapes with pockets, where two cells touch only along an edge but are
 * joined around its ends through other cells: four faces meet along the
 * edge, and each pair of them wraps a wedge of its own. The mesh must
 * come out, a closed surface, with and without the gap and the fills. */
TEST_CASE("Minkowski mesher: shapes with pockets", "[minkmesh]") {
  struct case_s { gridType_c::gridType g; unsigned sx, sy, sz; const char * name; };
  const case_s cases[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 8, 4, 3, "prism, every seventh cell missing" },
    { gridType_c::GT_RHOMBIC, 6, 6, 6, "rhombic, the middle cell missing" },
  };
  for (const case_s & cs : cases) {
    gridType_c gt(cs.g);
    std::unique_ptr<voxel_c> v(gt.getVoxel(cs.sx, cs.sy, cs.sz, voxel_c::VX_EMPTY));
    int mx = -1, my = -1, mz = -1;
    double md = 1e9;
    for (unsigned z = 0; z < cs.sz; z++)
      for (unsigned y = 0; y < cs.sy; y++)
        for (unsigned x = 0; x < cs.sx; x++) {
          if (!v->validCoordinate(x, y, z)) continue;
          if (cs.g == gridType_c::GT_TRIANGULAR_PRISM && (x + 2 * y + 3 * z) % 7 == 0) continue;
          v->setState(x, y, z, voxel_c::VX_FILLED);
          const double d = (x - cs.sx / 2.0) * (x - cs.sx / 2.0) + (y - cs.sy / 2.0) * (y - cs.sy / 2.0) + (z - cs.sz / 2.0) * (z - cs.sz / 2.0);
          if (d < md) { md = d; mx = x; my = y; mz = z; }
        }
    if (cs.g == gridType_c::GT_RHOMBIC) v->setState(mx, my, mz, voxel_c::VX_EMPTY);
    for (double g : { 0.0, 0.02 })
      for (bool fills : { true, false }) {
        std::string err;
        std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, g, 0.05, fills, false, err));
        INFO(cs.name << " g " << g << " fills " << fills << ": " << err);
        REQUIRE(p);
        CHECK(p->check(false));
      }
  }
}

/* On the prism grid the bits' hexagon reaches 209 (sqrt3/2) / 181 of their
 * height sideways, so side faces land a hair less than the gap inside
 * their cells (3.7e-6 of it). At a gap near the cells' inradius that is
 * more than the face tagging's 1e-6: the view's side faces must still
 * carry the cell face it adds the neighbour across. */
TEST_CASE("Minkowski mesher: prism side faces keep their cell face at a large gap", "[minkmesh][view]") {
  gridType_c gt(gridType_c::GT_TRIANGULAR_PRISM);
  std::unique_ptr<voxel_c> v = shape(gt, 4, 3, 2);
  std::string err;
  std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.28, 0, false, true, err));
  INFO(err);
  REQUIRE(p);
  /* every facet face whose voxel's cell has a cell face pointing the same
   * way lies on it (a face that no cell face was inset from, the floor a
   * concave vertex or edge leaves, belongs to the cell holding it, which
   * may have none, and is left out) */
  int checked = 0, untagged = 0;
  for (Polyhedron::const_face_iterator it = p->fBegin(); it != p->fEnd(); ++it) {
    const Face * f = *it;
    if (f->_flags & FF_BEVEL_FACE) continue;
    Vector3Df nrm = f->normal();
    nrm.normalize();
    unsigned int x, y, z;
    REQUIRE(v->indexToXYZ(f->_fb_index, &x, &y, &z));
    std::vector<float> corners;
    int nx, ny, nz;
    bool sameWay = false;
    for (unsigned q = 0; v->getNeighbor(q, 0, x, y, z, &nx, &ny, &nz); q++) {
      corners.clear();
      v->getConnectionFace(x, y, z, (int)q, 0, 0, corners);
      if (corners.size() < 9) continue;
      const Vector3Df a(corners[0], corners[1], corners[2]), b(corners[3], corners[4], corners[5]), c(corners[6], corners[7], corners[8]);
      Vector3Df cn = (b - a) ^ (c - a);
      cn.normalize();
      if (std::fabs(cn * nrm) > 0.9999f) {
        /* outward: away from the cell's own centre */
        Vector3Df centre(0, 0, 0);
        int nc = 0;
        for (unsigned m = 0; v->getNeighbor(m, 0, x, y, z, &nx, &ny, &nz); m++) {
          std::vector<float> k2;
          v->getConnectionFace(x, y, z, (int)m, 0, 0, k2);
          for (unsigned i = 0; i + 2 < k2.size(); i += 3) { centre = centre + Vector3Df(k2[i], k2[i + 1], k2[i + 2]); nc++; }
        }
        centre = centre / (float)nc;
        if (cn * (a - centre) < 0) cn = -cn;
        if (cn * nrm > 0.9999f) sameWay = true;
      }
    }
    if (!sameWay) continue;
    checked++;
    if (f->_fb_face < 0) untagged++;
  }
  CHECK(checked > 0);
  CHECK(untagged == 0);
}

/* The rebuild merges coplanar faces across cells, so one triangle can
 * span several cell faces, and its centroid lie in a neighbouring cell
 * with no face on that plane (on the prism grid, the downward triangles
 * whose tips reach into the face g above a row's bottom). The view's mesh
 * is cut along the cell faces' edges, so every facet face lying over an
 * exposed cell face (its centroid moved back by g onto that face's plane
 * falls in its polygon) must be tagged with exactly that cell and face. */
TEST_CASE("Minkowski mesher: the view's facet faces belong to the cell face they lie over", "[minkmesh][view]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 4, 3, 2, "prism" },
    { gridType_c::GT_RHOMBIC, 5, 5, 5, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 5, 5, 5, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v = shape(gt, gr.sx, gr.sy, gr.sz);
    /* the exposed cell faces as (voxel, face, outward normal, corners) */
    struct exposed_s { unsigned idx; int n; Vector3Df nrm; std::vector<Vector3Df> pts; };
    std::vector<exposed_s> exposed;
    for (unsigned z = 0; z < v->getZ(); z++)
      for (unsigned y = 0; y < v->getY(); y++)
        for (unsigned x = 0; x < v->getX(); x++) {
          if (!v->validCoordinate(x, y, z) || v->getState(x, y, z) != voxel_c::VX_FILLED) continue;
          std::vector<std::vector<Vector3Df> > polys;
          std::vector<bool> open;
          Vector3Df centre(0, 0, 0);
          int nc = 0, nx, ny, nz;
          for (unsigned n = 0; v->getNeighbor(n, 0, x, y, z, &nx, &ny, &nz); n++) {
            std::vector<float> corners;
            v->getConnectionFace(x, y, z, (int)n, 0, 0, corners);
            std::vector<Vector3Df> pts;
            for (unsigned k = 0; k + 2 < corners.size(); k += 3) { pts.push_back(Vector3Df(corners[k], corners[k + 1], corners[k + 2])); centre = centre + pts.back(); nc++; }
            polys.push_back(pts);
            open.push_back(nx < 0 || ny < 0 || nz < 0 || nx >= (int)v->getX() || ny >= (int)v->getY() || nz >= (int)v->getZ() ||
                           !v->validCoordinate(nx, ny, nz) || v->getState(nx, ny, nz) != voxel_c::VX_FILLED);
          }
          centre = centre / (float)nc;
          for (unsigned n = 0; n < polys.size(); n++) {
            if (polys[n].size() < 3 || !open[n]) continue;
            Vector3Df nrm = (polys[n][1] - polys[n][0]) ^ (polys[n][2] - polys[n][0]);
            if (nrm * (polys[n][0] - centre) < 0) nrm = -nrm;
            nrm.normalize();
            exposed.push_back({ (unsigned)v->getIndex(x, y, z), (int)n, nrm, polys[n] });
          }
        }
    for (double r : { 0.0, 0.05 })
      for (bool fills : { false, true }) {
        const double g = 0.1;
        std::string err;
        std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, g, r, fills, true, err));
        INFO(gr.name << " r " << r << " fills " << fills << ": " << err);
        REQUIRE(p);
        REQUIRE(p->check(false));
        int over = 0;
        for (Polyhedron::const_face_iterator it = p->fBegin(); it != p->fEnd(); ++it) {
          const Face * f = *it;
          if (f->_flags & FF_BEVEL_FACE) continue;
          Vector3Df cen(0, 0, 0);
          int nv = 0;
          for (Face::const_edge_circulator e = f->begin(), s0 = e; ; ) { cen = cen + (*e)->dst()->position(); ++nv; ++e; if (e == s0) break; }
          cen = cen / (float)nv;
          Vector3Df fn = f->normal();
          fn.normalize();
          for (const exposed_s & ex : exposed) {
            if (fn * ex.nrm < 0.9999f) continue;
            /* on the prism grid side faces land 3.7e-6 g short of the gap */
            if (std::fabs(ex.nrm * (cen - ex.pts[0]) + g) > 1e-5) continue;
            const Vector3Df back = cen - ex.nrm * (ex.nrm * (cen - ex.pts[0]));
            if (polygonDistance(back, ex.pts, ex.nrm) > 0) continue;
            over++;
            INFO("face at " << cen.x() << " " << cen.y() << " " << cen.z() << " normal " << fn.x() << " " << fn.y() << " " << fn.z());
            CHECK(f->_fb_index == ex.idx);
            CHECK(f->_fb_face == ex.n);
          }
        }
        CHECK(over > 0);
      }
  }
}

/* the 3D view removes the voxel a clicked face is tagged with and adds a
 * voxel across the tagged cell face: a face with no cell face lies in the
 * cell of its voxel, a face with one lies the gap inside that cell face
 * and over it (or beside it, by the strip a concave edge leaves), and
 * the cell face faces the neighbour it names */
TEST_CASE("the view's STL mesh tags every face with its voxel on every grid", "[minkmesh][view]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_BRICKS, 3, 3, 2, "bricks" },
    { gridType_c::GT_TRIANGULAR_PRISM, 4, 3, 2, "prism" },
    { gridType_c::GT_RHOMBIC, 5, 5, 5, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 5, 5, 5, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v = shape(gt, gr.sx, gr.sy, gr.sz);
    std::unique_ptr<Polyhedron> view(v->getSTLMesh());
    int tagged = 0, faces = 0;
    for (Polyhedron::const_face_iterator it = view->fBegin(); it != view->fEnd(); ++it) {
      const Face * f = *it;
      faces++;
      unsigned int x, y, z;
      INFO(gr.name << " face " << faces << " voxel " << f->_fb_index << " side " << f->_fb_face);
      REQUIRE(v->indexToXYZ(f->_fb_index, &x, &y, &z));
      REQUIRE(v->getState(x, y, z) == voxel_c::VX_FILLED);
      /* the cell's faces as outward planes; the centroid inside all of them */
      Vector3Df cen(0, 0, 0);
      int nv = 0;
      for (Face::const_edge_circulator e = f->begin(), s = e; ; ) { cen = cen + (*e)->dst()->position(); ++nv; ++e; if (e == s) break; }
      cen = cen / (float)nv;
      std::vector<float> corners;
      int nx, ny, nz;
      Vector3Df centre(0, 0, 0); int nc = 0;
      std::vector<std::vector<Vector3Df> > polys;
      for (unsigned n = 0; v->getNeighbor(n, 0, x, y, z, &nx, &ny, &nz); n++) {
        corners.clear();
        v->getConnectionFace(x, y, z, (int)n, 0, 0, corners);
        std::vector<Vector3Df> pts;
        for (unsigned k = 0; k + 2 < corners.size(); k += 3) { pts.push_back(Vector3Df(corners[k], corners[k + 1], corners[k + 2])); centre = centre + pts.back(); nc++; }
        polys.push_back(pts);
      }
      centre = centre / (float)nc;
      for (unsigned n = 0; n < polys.size(); n++) {
        const std::vector<Vector3Df> & pts = polys[n];
        if (pts.size() < 3) continue;
        Vector3Df nrm = (pts[1] - pts[0]) ^ (pts[2] - pts[0]);
        if (nrm * (pts[0] - centre) < 0) nrm = -nrm;
        nrm.normalize();
        /* an untagged face lies in its cell (a fill at a concave edge
         * bulges into the empty cell by the gap) */
        if (f->_fb_face < 0) CHECK(nrm * (cen - pts[0]) < 0.05);
        if (f->_fb_face == (int)n) {
          tagged++;
          CHECK(f->normal() * nrm > 0.99);
          /* a tagged face lies the gap inside its cell face and belongs to
           * it: moved back onto it, its centroid is in its polygon, even
           * where the face passes through a neighbouring cell. Or near
           * it: at a concave edge of angle a the face reaches g cot(a / 2)
           * past its cell face, sqrt3 g at the prism block's 60 degree
           * notches */
          CHECK(std::fabs(nrm * (cen - pts[0]) + 0.02) < 1e-4);
          const double away = polygonDistance(cen - nrm * (nrm * (cen - pts[0])), pts, nrm);
          INFO("moved back " << away << " from its cell face");
          CHECK(away < 0.02 * 1.7320508 + 1e-4);
          /* the neighbour the view would add lies across this face: its
           * centre (from its own cell geometry) is on the outside of the
           * face plane, and the face plane cuts the segment between the
           * two centres */
          REQUIRE(v->getNeighbor(n, 0, x, y, z, &nx, &ny, &nz));
          Vector3Df nbCentre(0, 0, 0); int nn = 0;
          int qx, qy, qz;
          for (unsigned m = 0; v->getNeighbor(m, 0, nx, ny, nz, &qx, &qy, &qz); m++) {
            corners.clear();
            v->getConnectionFace(nx, ny, nz, (int)m, 0, 0, corners);
            for (unsigned k = 0; k + 2 < corners.size(); k += 3) { nbCentre = nbCentre + Vector3Df(corners[k], corners[k + 1], corners[k + 2]); nn++; }
          }
          nbCentre = nbCentre / (float)nn;
          double outside = nrm * (nbCentre - pts[0]), inside = nrm * (centre - pts[0]);
          INFO("neighbour " << nx << "," << ny << "," << nz << " outside " << outside << " own centre inside " << inside);
          CHECK(outside > 0);
          CHECK(inside < 0);
          CHECK((nbCentre - centre).module() < 2.0);
        }
      }
    }
    CHECK(tagged > 0);
  }
}

namespace {

/* a cell's centre and its corners (rounded to 1e-4 cell, as keys) */
struct cell_s {
  int x = 0, y = 0, z = 0;
  Vector3Df centre;
  std::set<std::array<long, 3> > corners;
};

cell_s cellGeometry(const voxel_c & v, int x, int y, int z) {
  cell_s c;
  c.x = x; c.y = y; c.z = z;
  c.centre = Vector3Df(0, 0, 0);
  std::vector<float> pts;
  int nx, ny, nz, n = 0;
  for (unsigned q = 0; v.getNeighbor(q, 0, x, y, z, &nx, &ny, &nz); q++) {
    pts.clear();
    v.getConnectionFace(x, y, z, (int)q, 0, 0, pts);
    for (unsigned k = 0; k + 2 < pts.size(); k += 3) {
      c.centre = c.centre + Vector3Df(pts[k], pts[k + 1], pts[k + 2]);
      n++;
      c.corners.insert({ std::lround(pts[k] * 1e4), std::lround(pts[k + 1] * 1e4), std::lround(pts[k + 2] * 1e4) });
    }
  }
  c.centre = c.centre / (float)n;
  return c;
}

} // namespace

/* A hollow ball of cells with a cavity a few cells across. Filling the
 * cavity swallows a loose cell inside it, so the mesh of the ball with
 * that cell has the volume of the ball with its cavity full. A cell
 * outside that touches the ball only along an edge or at a corner is a
 * piece of its own, kept as it is next to the ball (no boolean joins
 * them), and again the mesh has the volume it has with the cavity full. */
TEST_CASE("Minkowski mesher: a hollow shape, with a loose cell in its cavity or one touching it from outside", "[minkmesh][stress]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 16, 9, 8, "prism" },
    { gridType_c::GT_RHOMBIC, 27, 27, 27, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 27, 27, 27, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    INFO(gr.name);
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> space(gt.getVoxel(gr.sx, gr.sy, gr.sz, voxel_c::VX_EMPTY));
    std::vector<cell_s> cells;
    Vector3Df mid(0, 0, 0);
    for (unsigned z = 0; z < gr.sz; z++)
      for (unsigned y = 0; y < gr.sy; y++)
        for (unsigned x = 0; x < gr.sx; x++)
          if (space->validCoordinate(x, y, z)) { cells.push_back(cellGeometry(*space, x, y, z)); mid = mid + cells.back().centre; }
    mid = mid / (float)cells.size();
    /* a cell's reach: the farthest a corner lies from its centre */
    double reach = 0;
    for (const cell_s & c : cells)
      for (const auto & k : c.corners)
        reach = std::max(reach, (double)(Vector3Df(k[0] * 1e-4f, k[1] * 1e-4f, k[2] * 1e-4f) - c.centre).module());
    std::vector<int> role(cells.size(), 0);   /* 1 cavity, 2 wall */
    size_t loose = 0;
    for (size_t i = 0; i < cells.size(); i++) {
      const double d = (cells[i].centre - mid).module();
      role[i] = d < 3 * reach ? 1 : d < 4.4 * reach ? 2 : 0;
      if ((cells[i].centre - mid).module() < (cells[loose].centre - mid).module()) loose = i;
    }
    std::set<std::array<long, 3> > wallCorners;
    for (size_t i = 0; i < cells.size(); i++) if (role[i] == 2) wallCorners.insert(cells[i].corners.begin(), cells[i].corners.end());
    std::map<std::array<int, 3>, int> indexOf;
    for (size_t i = 0; i < cells.size(); i++) indexOf[{ cells[i].x, cells[i].y, cells[i].z }] = (int)i;
    auto index = [&](int x, int y, int z) {
      auto it = indexOf.find({ x, y, z });
      return it == indexOf.end() ? -1 : it->second;
    };
    /* the loose cell clear of the wall, the wall closed round the cavity,
     * and an outside cell touching the wall but sharing no face with it */
    for (const auto & k : cells[loose].corners) REQUIRE(wallCorners.count(k) == 0);
    int touching = -1;
    for (size_t i = 0; i < cells.size(); i++) {
      int nx, ny, nz;
      bool faceToWall = false, faceToOutside = false;
      for (unsigned q = 0; space->getNeighbor(q, 0, cells[i].x, cells[i].y, cells[i].z, &nx, &ny, &nz); q++) {
        const int j = index(nx, ny, nz);
        if (j >= 0 && role[j] == 2) faceToWall = true;
        if (j < 0 || role[j] == 0) faceToOutside = true;
      }
      if (role[i] == 1) REQUIRE(!faceToOutside);
      if (role[i] != 0 || faceToWall || touching >= 0) continue;
      for (const auto & k : cells[i].corners) if (wallCorners.count(k)) touching = (int)i;
    }
    REQUIRE(touching >= 0);

    auto mesh = [&](bool cavityFull, int extra) {
      std::unique_ptr<voxel_c> v(gt.getVoxel(gr.sx, gr.sy, gr.sz, voxel_c::VX_EMPTY));
      for (size_t i = 0; i < cells.size(); i++)
        if (role[i] == 2 || (role[i] == 1 && cavityFull) || (int)i == extra) v->setState(cells[i].x, cells[i].y, cells[i].z, voxel_c::VX_FILLED);
      std::string err;
      std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.02, 0.05, true, false, err));
      INFO(gr.name << " cavity full " << cavityFull << " extra " << extra << ": " << err);
      REQUIRE(p);
      CHECK(p->check(false));
      return (double)volume(*p);
    };
    const double ball = mesh(true, -1);
    INFO(gr.name << " ball " << ball);
    CHECK(std::fabs(mesh(false, (int)loose) - ball) < 1e-4 * ball);
    const double withTouching = mesh(true, touching);
    CHECK(withTouching > ball);
    CHECK(std::fabs(mesh(false, touching) - withTouching) < 1e-4 * ball);
  }
}

/* A block with one cell inside it left out: the void is filled, so the
 * mesh is the full block's. */
TEST_CASE("Minkowski mesher: an enclosed void is filled", "[minkmesh]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 6, 4, 3, "prism" },
    { gridType_c::GT_RHOMBIC, 9, 9, 9, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 6, 6, 6, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    INFO(gr.name);
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v(gt.getVoxel(gr.sx, gr.sy, gr.sz, voxel_c::VX_EMPTY));
    for (unsigned z = 0; z < gr.sz; z++)
      for (unsigned y = 0; y < gr.sy; y++)
        for (unsigned x = 0; x < gr.sx; x++)
          if (v->validCoordinate(x, y, z)) v->setState(x, y, z, voxel_c::VX_FILLED);
    std::string err;
    std::unique_ptr<Polyhedron> full(minkMesh::polyhedron(*v, 0.02, 0.05, true, false, err));
    INFO(err);
    REQUIRE(full);
    /* a cell whose face, edge and corner neighbours are all in the block,
     * so that the void touches nothing outside it */
    int hole[3] = { -1, -1, -1 };
    for (unsigned z = 0; z < gr.sz && hole[0] < 0; z++)
      for (unsigned y = 0; y < gr.sy && hole[0] < 0; y++)
        for (unsigned x = 0; x < gr.sx && hole[0] < 0; x++) {
          if (!v->validCoordinate(x, y, z)) continue;
          bool inside = true;
          int nx, ny, nz;
          for (unsigned typ = 0; typ < 3; typ++)
            for (unsigned q = 0; v->getNeighbor(q, typ, x, y, z, &nx, &ny, &nz); q++)
              if (nx < 0 || ny < 0 || nz < 0 || nx >= (int)gr.sx || ny >= (int)gr.sy || nz >= (int)gr.sz || !v->validCoordinate(nx, ny, nz)) inside = false;
          if (inside) { hole[0] = x; hole[1] = y; hole[2] = z; }
        }
    REQUIRE(hole[0] >= 0);
    v->setState(hole[0], hole[1], hole[2], voxel_c::VX_EMPTY);
    std::unique_ptr<Polyhedron> hollow(minkMesh::polyhedron(*v, 0.02, 0.05, true, false, err));
    INFO("void at " << hole[0] << " " << hole[1] << " " << hole[2] << ": " << err);
    REQUIRE(hollow);
    CHECK(hollow->check(false));
    const double a = volume(*full), b = volume(*hollow);
    INFO("full " << a << " with the void " << b);
    CHECK(std::fabs(a - b) < 1e-5 * a);
  }
}

/* only the 3D view acts on a clicked face: the export's faces carry no
 * voxel and no cell face */
TEST_CASE("Minkowski mesher: the export's faces carry no tags", "[minkmesh]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 4, 3, 2, "prism" },
    { gridType_c::GT_RHOMBIC, 5, 5, 5, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 5, 5, 5, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v = shape(gt, gr.sx, gr.sy, gr.sz);
    std::string err;
    std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.02, 0.05, true, false, err));
    INFO(gr.name << ": " << err);
    REQUIRE(p);
    int tagged = 0;
    for (Polyhedron::const_face_iterator it = p->fBegin(); it != p->fEnd(); ++it)
      if ((*it)->_fb_index != 0 || (*it)->_fb_face != -1) tagged++;
    CHECK(tagged == 0);
  }
}

/* The polyhedron holds single precision, and the view's split works at
 * its resolution at the mesh's largest coordinate: a shape far from the
 * origin comes out as near it, every face tagged with one of its voxels */
TEST_CASE("Minkowski mesher: the view's split far from the origin", "[minkmesh][view]") {
  const grid_test_def_s grids[] = {
    { gridType_c::GT_TRIANGULAR_PRISM, 160, 90, 80, "prism" },
    { gridType_c::GT_RHOMBIC, 150, 150, 150, "rhombic" },
    { gridType_c::GT_TETRA_OCTA, 150, 150, 150, "tetra-octa" },
  };
  for (const auto & gr : grids) {
    gridType_c gt(gr.g);
    std::unique_ptr<voxel_c> v(gt.getVoxel(gr.sx, gr.sy, gr.sz, voxel_c::VX_EMPTY));
    /* the block shape() makes, in the far corner */
    bool removed = false;
    for (unsigned z = gr.sz - 3; z < gr.sz; z++)
      for (unsigned y = gr.sy - 4; y < gr.sy; y++)
        for (unsigned x = gr.sx - 5; x < gr.sx; x++) {
          if (!v->validCoordinate(x, y, z)) continue;
          if (z == gr.sz - 1 && !removed) { removed = true; continue; }
          v->setState(x, y, z, voxel_c::VX_FILLED);
        }
    std::string err;
    std::unique_ptr<Polyhedron> p(minkMesh::polyhedron(*v, 0.02, 0.05, true, true, err));
    INFO(gr.name << ": " << err);
    REQUIRE(p);
    CHECK(p->check(false));
    int wrong = 0;
    for (Polyhedron::const_face_iterator it = p->fBegin(); it != p->fEnd(); ++it)
      if (v->getState((*it)->_fb_index) != voxel_c::VX_FILLED) wrong++;
    CHECK(wrong == 0);
  }
}

/* ---- the described grids (NG's grids as data) ---- */

namespace {

const gridType_c::gridType DESCRIBED_GRIDS[] = {
  gridType_c::GT_HEXAGONAL_PRISM,
  gridType_c::GT_CAIRO_PRISM,
  gridType_c::GT_RHOMBIC_TETRAHEDRA,
  gridType_c::GT_OCTAHEDRAL_TETRAHEDRA,
  gridType_c::GT_DESCRIBED_BRICKS,
  gridType_c::GT_DESCRIBED_TRIANGULAR_PRISM,
};

/* a closed, consistently oriented manifold: every directed edge (by vertex
 * index) is used by exactly one face and its reverse by exactly one other,
 * no face is degenerate, and the enclosed volume is positive (outward
 * winding); the holes finalize() would have closed show up as edges
 * without their reverse */
void checkClosedManifold(const Polyhedron & p) {
  std::map<std::pair<int, int>, int> uses;
  for (Polyhedron::const_face_iterator it = p.fBegin(); it != p.fEnd(); ++it) {
    std::vector<int> ring;
    for (Face::const_edge_circulator e = (*it)->begin(), s = e; ; ) { ring.push_back((*e)->dst()->index()); ++e; if (e == s) break; }
    REQUIRE(ring.size() >= 3);
    CHECK((*it)->normal().squaredModule() > 0);
    for (size_t k = 0; k < ring.size(); k++) uses[std::make_pair(ring[k], ring[(k + 1) % ring.size()])]++;
  }
  size_t bad = 0;
  for (const auto & u : uses) {
    auto rev = uses.find(std::make_pair(u.first.second, u.first.first));
    if (u.second != 1 || rev == uses.end() || rev->second != 1) bad++;
  }
  CHECK(bad == 0);
  CHECK(volume(p) > 0);
}

struct box_s { double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 }; };

/* the exporter's mesh, its exception turned into a failure with its message */
std::unique_ptr<Polyhedron> exported(const stlExporter_c & ex, const voxel_c & v, const char * what = "") {
  try {
    return std::unique_ptr<Polyhedron>(ex.getMesh(v));
  } catch (const stlException_c & e) {
    FAIL(what << " exporter threw: " << e.comment);
  }
  return nullptr;
}

box_s boundingBox(const Polyhedron & p) {
  box_s b;
  for (const Vertex * v : p.vertices()) {
    const Vector3Df & q = v->position();
    for (int k = 0; k < 3; k++) { b.lo[k] = std::min(b.lo[k], (double)q[k]); b.hi[k] = std::max(b.hi[k], (double)q[k]); }
  }
  return b;
}

} // namespace

TEST_CASE("Minkowski mesher: every described grid exports a closed, outward manifold", "[minkmesh][stl][lattice]") {
  for (gridType_c::gridType t : DESCRIBED_GRIDS) {
    gridType_c gt(t);
    INFO("grid " << t);
    CHECK((gt.getCapabilities() & gridType_c::CAP_STLEXPORT) != 0);
    /* boxes in NG's voxel coordinates holding a few lattice cells' worth */
    const unsigned size = (t == gridType_c::GT_RHOMBIC_TETRAHEDRA || t == gridType_c::GT_OCTAHEDRAL_TETRAHEDRA) ? 6 : 3;
    std::unique_ptr<voxel_c> v = shape(gt, size, size, 2);
    REQUIRE(v->countState(voxel_c::VX_FILLED) > 2);
    std::unique_ptr<stlExporter_c> ex(gt.getStlExporter());
    REQUIRE(ex);
    ex->setParameter(0, 10);
    const double settings[][2] = { { 0, 0 }, { 0.2, 0.5 }, { 0.3, 0 }, { 0, 0.4 } };   /* offset, bevel in output units */
    for (const auto & s : settings)
      for (int fills = 1; fills >= 0; fills--) {
        INFO("offset " << s[0] << " bevel " << s[1] << " fills " << fills);
        ex->setParameter(4, s[0]); ex->setParameter(3, s[1]); ex->setParameter(5, fills);
        std::unique_ptr<Polyhedron> p = exported(*ex, *v);
        REQUIRE(p);
        checkClosedManifold(*p);
      }
    /* the 3D view's STL style is chamfered, not the flat fallback */
    std::unique_ptr<Polyhedron> view(v->getSTLMesh());
    std::unique_ptr<Polyhedron> flat(v->getFlatMesh());
    CHECK(view->numFaces() > flat->numFaces());
  }
}

/* the same pieces exported on the native rhombic and tetra-octa grids and
 * on NG's grids (convertToDescribed) are the same solids: equal volume and
 * equal bounding box size, flat and chamfered */
TEST_CASE("Minkowski mesher: rhombic and tetra-octa pieces export alike natively and on NG's grids", "[minkmesh][stl][lattice][cutcube]") {
  const char * const files[] = {
    "examples/HexSticks.xmpuzzle",                    /* rhombic */
    "examples/AugmentedSecondStellation.xmpuzzle",
    "examples/FourPieceTetrahedron.xmpuzzle",         /* tetra-octa */
    "examples/DiagonalCube.xmpuzzle",
  };
  bool seen[2] = { false, false };
  for (const char * file : files) {
    auto nat = puzzle_c::load(file, cutCubeGrids_e::native);
    REQUIRE(nat);
    const gridType_c::gridType native = nat->getGridType()->getType();
    REQUIRE((native == gridType_c::GT_RHOMBIC || native == gridType_c::GT_TETRA_OCTA));
    seen[native == gridType_c::GT_RHOMBIC ? 0 : 1] = true;
    std::unique_ptr<puzzle_c> ng(convertToDescribed(nat.get()));
    REQUIRE(ng);
    REQUIRE(ng->getNumberOfShapes() == nat->getNumberOfShapes());
    std::unique_ptr<stlExporter_c> exN(nat->getGridType()->getStlExporter()), exD(ng->getGridType()->getStlExporter());
    REQUIRE(exN); REQUIRE(exD);
    unsigned compared = 0;
    for (unsigned s = 0; s < nat->getNumberOfShapes() && compared < 2; s++) {
      const voxel_c * vn = nat->getShape(s), * vd = ng->getShape(s);
      if (vn->countState(voxel_c::VX_VARIABLE) || vn->countState(voxel_c::VX_FILLED) == 0) continue;
      compared++;
      const double settings[][3] = { { 0, 0, 1 }, { 0.2, 0.5, 1 }, { 0.2, 0.5, 0 } };   /* offset, bevel, fills */
      for (const auto & st : settings) {
        INFO(file << " shape " << s << " offset " << st[0] << " bevel " << st[1] << " fills " << st[2]);
        for (stlExporter_c * ex : { exN.get(), exD.get() }) {
          ex->setParameter(0, 10); ex->setParameter(4, st[0]); ex->setParameter(3, st[1]); ex->setParameter(5, st[2]);
        }
        std::unique_ptr<Polyhedron> pn = exported(*exN, *vn, "native"), pd = exported(*exD, *vd, "NG grid");
        REQUIRE(pn); REQUIRE(pd);
        checkClosedManifold(*pd);
        const double voln = volume(*pn), vold = volume(*pd);
        INFO("volume native " << voln << " NG " << vold);
        CHECK(std::fabs(voln - vold) < 1e-4 * voln);
        const box_s bn = boundingBox(*pn), bd = boundingBox(*pd);
        for (int k = 0; k < 3; k++) {
          INFO("axis " << k << " native " << bn.lo[k] << ".." << bn.hi[k] << " NG " << bd.lo[k] << ".." << bd.hi[k]);
          CHECK(std::fabs((bn.hi[k] - bn.lo[k]) - (bd.hi[k] - bd.lo[k])) < 1e-3);
        }
      }
    }
    CHECK(compared > 0);
  }
  CHECK(seen[0]);
  CHECK(seen[1]);
}

/* every facet of a described cube lies on a coordinate axis: the bevel must
 * be the same on all three axes (prism bits would make x the prism axis and
 * leave the edges along x sharp), so a bar has the same volume whichever
 * axis it lies along */
TEST_CASE("Minkowski mesher: described cubes bevel every axis alike", "[minkmesh][stl][lattice]") {
  gridType_c gt(gridType_c::GT_DESCRIBED_BRICKS);
  std::unique_ptr<stlExporter_c> ex(gt.getStlExporter());
  REQUIRE(ex);
  ex->setParameter(0, 10); ex->setParameter(4, 0); ex->setParameter(3, 0.5); ex->setParameter(5, 1);
  const unsigned dims[3][3] = { { 3, 1, 1 }, { 1, 3, 1 }, { 1, 1, 3 } };
  double vol[3];
  for (int a = 0; a < 3; a++) {
    std::unique_ptr<voxel_c> v(gt.getVoxel(dims[a][0], dims[a][1], dims[a][2], voxel_c::VX_FILLED));
    std::unique_ptr<Polyhedron> p = exported(*ex, *v);
    REQUIRE(p);
    checkClosedManifold(*p);
    vol[a] = volume(*p);
  }
  INFO("volumes along x, y, z: " << vol[0] << " " << vol[1] << " " << vol[2]);
  CHECK(std::fabs(vol[0] - vol[1]) < 1e-4 * vol[0]);
  CHECK(std::fabs(vol[0] - vol[2]) < 1e-4 * vol[0]);
}

/* The prism grids without a native mesher to compare against (PR 16's
 * review): flat and unbevelled, a shape's volume is its cells' volume, the
 * prism height (1) times the cell's area -- a hexagon of circumradius 1,
 * a Cairo pentagon (a lattice cell of area 8 holds four) -- in output
 * units cubed; a bevel only takes away */
TEST_CASE("Minkowski mesher: hexagonal and Cairo prisms have their cells' volume", "[minkmesh][stl][lattice]") {
  const struct { gridType_c::gridType t; double area; } grids[] = {
    { gridType_c::GT_HEXAGONAL_PRISM, 3 * std::sqrt(3.0) / 2 },
    { gridType_c::GT_CAIRO_PRISM, 2.0 },
  };
  for (const auto & g : grids) {
    gridType_c gt(g.t);
    INFO("grid " << g.t);
    std::unique_ptr<voxel_c> v = shape(gt, 3, 3, 2);
    const unsigned cells = v->countState(voxel_c::VX_FILLED);
    REQUIRE(cells > 2);
    std::unique_ptr<stlExporter_c> ex(gt.getStlExporter());
    REQUIRE(ex);
    const double unit = 10;
    ex->setParameter(0, unit); ex->setParameter(4, 0); ex->setParameter(3, 0); ex->setParameter(5, 1);
    std::unique_ptr<Polyhedron> flat = exported(*ex, *v);
    REQUIRE(flat);
    const double expected = cells * g.area * unit * unit * unit;
    INFO("cells " << cells << " volume " << volume(*flat) << " expected " << expected);
    CHECK(std::fabs(volume(*flat) - expected) < 1e-4 * expected);
    ex->setParameter(3, 0.5);
    std::unique_ptr<Polyhedron> bevelled = exported(*ex, *v);
    REQUIRE(bevelled);
    CHECK(volume(*bevelled) < volume(*flat));
  }
}
