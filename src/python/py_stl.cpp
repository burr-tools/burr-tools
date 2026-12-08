#include "py_stl.h"

#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/stl.h"

#include <cmath>
#include <stdexcept>

namespace {
constexpr double kMaxStlParameter = 1e6;
}

std::unique_ptr<stlExporter_c> makeStlExporter(const puzzle_c & puzzle, const problem_c * problem,
                                               const StlParameters & parameters, bool binary) {
  std::unique_ptr<stlExporter_c> stl(puzzle.getGridType()->getStlExporter());
  if (!stl)
    throw std::runtime_error("This grid has no STL export");
  if (problem && problem->getRotationModel())
    stl->followModel(*problem->getRotationModel());
  stl->setBinaryMode(binary);

  // in the exporter's order, as the dialogs set them: the unit size comes
  // before the bevel and offset that follow it
  size_t known = 0;
  std::string names;
  for (unsigned int i = 0; i < stl->numParameters(); i++) {
    const std::string name = stl->getParameterName(i);
    names += (i ? ", " : "") + name;
    const auto it = parameters.find(name);
    if (it == parameters.end())
      continue;
    known++;
    const auto type = stl->getParameterType(i);
    /* sizes are millimetres: beyond a kilometre the mesh's arithmetic
     * gives no normals (NaN) */
    if (!std::isfinite(it->second) || std::fabs(it->second) > kMaxStlParameter ||
        (it->second < 0 && type != stlExporter_c::PAR_TYP_DOUBLE) ||
        (type == stlExporter_c::PAR_TYP_POS_INTEGER && it->second != std::floor(it->second)) ||
        (type == stlExporter_c::PAR_TYP_SWITCH && it->second != 0 && it->second != 1))
      throw std::invalid_argument("STL parameter " + name + " can not have this value");
    stl->setParameter(i, it->second);
  }
  if (known != parameters.size())
    throw std::invalid_argument("Unknown STL parameter; this grid has: " + names);
  return stl;
}

StlParameters stlParameters(const puzzle_c & puzzle, const problem_c * problem) {
  const std::unique_ptr<stlExporter_c> stl = makeStlExporter(puzzle, problem, {}, true);
  StlParameters out;
  for (unsigned int i = 0; i < stl->numParameters(); i++)
    out[stl->getParameterName(i)] = stl->getParameter(i);
  return out;
}

void writeStl(stlExporter_c & stl, const std::string & filename, const std::vector<const voxel_c *> & shapes) {
  try {
    stl.write(filename.c_str(), shapes);
  } catch (const stlException_c & e) {
    throw std::runtime_error("Error exporting " + filename + ": " + e.comment);
  }
}
