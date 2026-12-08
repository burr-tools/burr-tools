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
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02110-1307, USA.
 */
#ifndef __STL_SOLUTION_H__
#define __STL_SOLUTION_H__

/** @file
 * Exporting a solution to STL, for every front end: which shapes it places,
 * the file each of them goes to, and the pieces as they sit in the assembly.
 * The front end picks the exporter's parameters and the folder, asks about
 * files that exist, and reports errors.
 */

#include <memory>
#include <string>
#include <vector>

class assembly_c;
class problem_c;
class puzzle_c;
class voxel_c;

/** A shape the assembly places, and how often. */
struct placedShape_t {
  unsigned int shape = 0;
  unsigned int count = 0;

  bool operator==(const placedShape_t &) const = default;
};

/** The shapes placed in the assembly, each once, ascending; empty without an
 *  assembly. Not the shapes of the problem: with piece ranges a solution may
 *  leave some out. */
std::vector<placedShape_t> placedShapes(const problem_c & problem, const assembly_c * assembly);

/** The file names, without folder, of exporting each of the shapes to a file
 *  of its own, in the order of shapes.
 *
 *  A file is named after its shape as in 0.8.0: the shape's name with every
 *  character but ASCII letters, digits, '-' and '_' made '_', or S<n> for a
 *  shape without one, and ".stl". Two shapes can come out as the same file,
 *  though ("a b" and "a_b", or names that differ in case only, which a file
 *  system may ignore): named shapes that clash get their number in front
 *  (S<n>_<name>). */
std::vector<std::string> stlPieceFileNames(const puzzle_c & puzzle, const std::vector<unsigned int> & shapes);

/** One space per placed piece, each the size of the whole assembly, so the
 *  pieces stay in their place; empty without an assembly. Written into one
 *  file (stlExporter_c::write() of several shapes) each is a solid of its own. */
std::vector<std::unique_ptr<voxel_c>> assembledPieces(const problem_c & problem, const assembly_c * assembly);

#endif
