/* The chamfered STL surface of the prism, rhombic and tetra-octa grids
 * by Minkowski operations (the Manifold library): the shape's cells are
 * convex hulls, the gap step is an erosion by the grid's offset bit, the
 * chamfer an expansion / erosion by its chamfer bit.
 *
 * Rhombic and tetra-octa, with interior (concave) chamfers:
 *   erode by the cube at 2b, expand by the octahedron at 2b, erode by it
 *   at b, expand by the cube at b, erode by the cuboctahedron at g
 * without:
 *   erode by the cube at b', then expand by the cuboctahedron at b' - g
 *   (erode by g - b' when the gap is the larger, nothing when equal)
 * Prism, with interior chamfers:
 *   erode by the hexagonal prism at 2b, expand by the bipyramid at 2b,
 *   erode by the bipyramid at b, expand by the prism at b - g (erode by
 *   g - b when the gap is the larger, nothing when equal)
 * without:
 *   erode by the prism at b + g, expand by the bipyramid at b
 * with b' = 1.707 b for the cuboctahedron. Faces land g inside their
 * cells, bodies 2g apart, convex edges bevelled with legs b, and with
 * fills the concave edges filled with legs b.
 *
 * Bits: the cube with vertices at (+-1, +-1, +-1); the octahedron with
 * vertices at 1 on the axes (its edges give legs exactly the size on a
 * cube's edges); the cuboctahedron with faces on the (100), (110) and
 * (111) directions, (100) and (110) at 1, (111) at 1.0557; the
 * hexagonal prism and the hexagonal bipyramid aligned to the grid, the
 * bipyramid's faces on the facet directions at 45.0001 degrees (height
 * over hexagon 181/209, the nearest small fraction on the steep side of
 * the irrational 45: no overhang beyond it).
 *
 * All of it is computed exactly, in whole units (the prism grid in its
 * triangular-lattice coordinates): see minkmesh.cpp. The described grids
 * (NG's grids as data) go the same way, the tetrahedron grids and cubes
 * with the cube bits, triangular and hexagonal prisms with the prism's;
 * only Cairo's corners are on no such lattice, see latticePolyhedron. */
#ifndef MINKMESH_H
#define MINKMESH_H

#include <string>

class voxel_c;
class Polyhedron;

namespace minkMesh {

  /* is the grid handled here (prism, rhombic, tetra-octa, and the described
   * grids) */
  bool handles(const voxel_c & v);

  /* the chamfered surface of the shape v as a halfedge Polyhedron in cell
   * units, finalized: gap g, bevel legs r, with or without the interior
   * chamfers. With split (the 3D view), faces carry the voxel and cell
   * face the view acts on when clicked, and the merged facet faces are
   * cut along the cell faces' edges, so that each triangle lies over one
   * cell face (more triangles and more work, so not for the export,
   * whose faces carry voxel 0 and no cell face). Returns 0 with a
   * message when the construction fails or nothing is left of the
   * shape. */
  Polyhedron * polyhedron(const voxel_c & v, double g, double r, bool fills, bool split, std::string & err);

  /* polyhedron() for the described prism grids whose corners lie on neither
   * the cubic nor the triangular lattice (Cairo), in floating point
   * (minkmesh_lattice.cpp): the prism's steps, with the prism and the
   * bipyramid over the polygon with an edge on every in-plane facet
   * direction of the grid (twelve sides for the Cairo pentagons). Its faces
   * are never cut along the cells' (split). Called by polyhedron(). */
  Polyhedron * latticePolyhedron(const voxel_c & v, double g, double r, bool fills, std::string & err);
}

#endif
