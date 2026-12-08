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
#include "stlsolution.h"

#include "assembly.h"
#include "problem.h"
#include "puzzle.h"
#include "solver/solverspec.h"
#include "voxel.h"

#include <map>
#include <set>

namespace {

  std::string safeName(const std::string & s)
  {
    std::string out = s;
    for (char & c : out) {
      const bool keep = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
      if (!keep) c = '_';
    }
    return out;
  }

  /* names that are one file where the file system ignores case */
  std::string fileKey(std::string s)
  {
    for (char & c : s)
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
  }

} // namespace

std::vector<placedShape_t> placedShapes(const problem_c & problem, const assembly_c * assembly)
{
  std::vector<placedShape_t> out;
  if (!assembly) return out;

  std::map<unsigned int, unsigned int> counts;
  for (unsigned int i = 0; i < assembly->placementCount(); i++)
    if (assembly->isPlaced(i))
      counts[problem.getShapeIdOfPart(problem.getPartIdToPieceId(i))]++;

  for (const auto & [shape, count] : counts)
    out.push_back({ shape, count });
  return out;
}

std::vector<std::string> stlPieceFileNames(const puzzle_c & puzzle, const std::vector<unsigned int> & shapes)
{
  auto num = [&shapes](size_t i) { return "S" + std::to_string(shapes[i] + 1); };
  auto named = [&](size_t i) { return !puzzle.getShape(shapes[i])->getName().empty(); };

  std::vector<std::string> out;
  std::map<std::string, int> count;
  for (size_t i = 0; i < shapes.size(); i++) {
    out.push_back(named(i) ? safeName(puzzle.getShape(shapes[i])->getName()) : num(i));
    count[fileKey(out[i])]++;
  }

  for (size_t i = 0; i < shapes.size(); i++)
    if (named(i) && count[fileKey(out[i])] > 1)
      out[i] = num(i) + "_" + out[i];

  /* a name can still be taken when a shape is called like another one's
   * numbered name ("S5_a"); the later one gets its number in front until
   * it is free */
  std::set<std::string> used;
  for (size_t i = 0; i < shapes.size(); i++) {
    while (used.count(fileKey(out[i])))
      out[i] = num(i) + "_" + out[i];
    used.insert(fileKey(out[i]));
  }

  for (std::string & name : out)
    name += ".stl";
  return out;
}

std::vector<std::unique_ptr<voxel_c>> assembledPieces(const problem_c & problem, const assembly_c * assembly)
{
  if (!assembly) return {};
  return assembly->createPieceSpaces(*makeSolverSpec(problem));
}
