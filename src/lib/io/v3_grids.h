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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#ifndef BURRTOOLS_IO_V3_GRIDS_H
#define BURRTOOLS_IO_V3_GRIDS_H

/* The normative geometry of the v3 grids (design/2026-11-22-xml-format-v3.md,
 * appendix A): BurrTools NG's lattice descriptions, how a cell (n, k) sits
 * in NG's embedded integer coordinates, and how the symbolic turns act on
 * cells. Nothing here depends on the solver's classes. */

#include "xmpuzzle_v3_model.h"

#include <array>
#include <optional>
#include <vector>

namespace v3::grids {

/** A cell of a periodic grid. */
struct Cell {
  IVec3 n = {0, 0, 0};
  unsigned int k = 0;

  bool operator==(const Cell & o) const { return n == o.n && k == o.k; }
  bool operator<(const Cell & o) const { return n != o.n ? n < o.n : k < o.k; }
};

/** NG's description of a periodic grid (not spheres and cylinders). The embedded
 *  position of cell (n, k) is L n + base[k]; L's columns are
 *  translationalSymmetry, P's columns physicalTranslations. */
struct Lattice {
  std::array<std::array<int, 3>, 3> L;      ///< L[column][row]
  std::array<std::array<double, 3>, 3> P;   ///< P[column][row]
  std::vector<IVec3> base;
};

/** The description of a grid; throws on spheres and cylinders. */
const Lattice & lattice(GridId g);

/** The embedded position of a cell. */
IVec3 embedded(GridId g, const Cell & c);
/** The cell at an embedded position, none if no cell sits there. */
std::optional<Cell> cellAt(GridId g, const IVec3 & e);

/** The 3x3 rotation matrix (row-major, physical frame, right-handed) of a
 *  symbolic turn; turn is an index into turnNames(turnGroup(g)). */
std::array<double, 9> physicalRotation(GridId g, unsigned int turn);

/** The linear part of T_g on n: P^-1 R P (row-major, integer). */
const std::array<int, 9> & latticeRotation(GridId g, unsigned int turn);

/** T_g: the cell whose shape the turn (about the physical origin, which is
 *  P n for n = 0) makes of c's shape. Shapes are matched by their vertex
 *  means; T_g(n, k) = T_g(0, k) + (latticeRotation n, 0). */
Cell turnCell(GridId g, unsigned int turn, const Cell & c);

/** The index of a turn name in turnNames(turnGroup(g)), none if unknown. */
std::optional<unsigned int> turnIndex(GridId g, std::string_view rot);

/* ---- spheres ---- */

/** B_FCC(n) = (nx + ny + nz, ny - nx, nz): the sphere centre of a cell
 *  (the lattice vectors of octahedral-tetrahedra). */
IVec3 sphereCentre(const IVec3 & n);
/** The cell whose centre is c, none when x + y + z is odd. */
std::optional<IVec3> sphereCell(const IVec3 & c);
/** R_q as a matrix (row-major) scaled by |q|^2, so that it is integer.
 *  Throws FormatError for a component above 2^30 (the squares would not
 *  fit; the format allows 2^40, this program 2^20, FromV3::sphereTurnFor). */
std::array<long long, 9> quaternionMatrixScaled(const IntQuat & q, long long * norm2);

} // namespace v3::grids

#endif
