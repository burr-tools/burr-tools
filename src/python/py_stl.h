#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

class problem_c;
class puzzle_c;
class stlExporter_c;
class voxel_c;

/* the exporter's parameters by the names the GUIs show */
using StlParameters = std::map<std::string, double>;

/* The exporter of the puzzle's grid, as the GUIs set it up: on cubes the
 * bevel and offset follow the rotation model of the problem whose pieces
 * are written, when it stores one, until a parameter sets them; without a
 * problem (shapes are shared between them) they are the exporter's. Throws std::invalid_argument for an unknown
 * parameter or a value it can not have. */
std::unique_ptr<stlExporter_c> makeStlExporter(const puzzle_c & puzzle, const problem_c * problem,
                                               const StlParameters & parameters, bool binary);

/* the parameters an export of the puzzle's shapes, or of the problem's
 * pieces, starts from */
StlParameters stlParameters(const puzzle_c & puzzle, const problem_c * problem = nullptr);

/* stlExporter_c::write(), its errors as std::runtime_error */
void writeStl(stlExporter_c & stl, const std::string & filename, const std::vector<const voxel_c *> & shapes);
