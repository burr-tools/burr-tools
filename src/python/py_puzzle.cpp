#include "py_puzzle.h"
#include "py_edit.h"
#include "py_shape.h"
#include "lib/cylindergrid.h"
#include "lib/puzzle.h"
#include "lib/rotationtables.h"
#include "lib/problem.h"
#include "lib/gridtype.h"
#include "lib/voxel.h"

#include <pybind11/pybind11.h>

#include <stdexcept>

namespace {

  const std::string cylinderName = gridType_c::idName(gridType_c::GT_CYLINDER);

  gridType_c::gridType gridNamed(const std::string & name) {
    if (name == cylinderName)
      throw std::invalid_argument("A cylinder needs sectors= and radii=");
    if (const auto t = gridType_c::fromIdName(name))
      return *t;
    std::string names;
    for (const std::string & n : PyPuzzle::grids())
      names += (names.empty() ? "" : ", ") + n;
    throw std::invalid_argument("Unknown grid '" + name + "', the grids are: " + names);
  }

  cylinderGrid_t cylinderOf(const std::string & name, unsigned int sectors, const std::vector<double> & radii) {
    if (name != cylinderName)
      throw std::invalid_argument("Only the grid 'cylinder' has sectors and radii");
    cylinderGrid_t g;
    g.sectors = sectors;
    g.radii = radii;
    if (const char * why = g.problem())
      throw std::invalid_argument(why);
    return g;
  }

  const cylinderGrid_t & cylinderOf(const puzzle_c & puzzle) {
    if (puzzle.getGridType()->getType() != gridType_c::GT_CYLINDER)
      throw std::invalid_argument("Only the grid 'cylinder' has sectors and radii");
    return puzzle.getGridType()->cylinder();
  }

} // namespace

PyPuzzle::PyPuzzle(const std::string & grid)
  : puzzle(std::make_shared<puzzle_c>(new gridType_c(gridNamed(grid)))) {}

PyPuzzle::PyPuzzle(const std::string & grid, unsigned int sectors, const std::vector<double> & radii)
  : puzzle(std::make_shared<puzzle_c>(new gridType_c(cylinderOf(grid, sectors, radii)))) {}

unsigned int PyPuzzle::get_sectors() const { return cylinderOf(*puzzle).sectors; }

std::vector<double> PyPuzzle::get_radii() const { return cylinderOf(*puzzle).radii; }

std::string PyPuzzle::get_grid() const {
  return gridType_c::idName(puzzle->getGridType()->getType());
}

std::vector<std::string> PyPuzzle::grids() {
  std::vector<std::string> out;
  // cylinders are not in the GUIs yet
  for (int i = 0; i < gridType_c::GT_NUM_GRIDS; i++)
    if (i == gridType_c::GT_CYLINDER || gridType_c::offeredForNewPuzzles(static_cast<gridType_c::gridType>(i)))
      out.push_back(gridType_c::idName(static_cast<gridType_c::gridType>(i)));
  return out;
}

PyPuzzle::PyPuzzle(std::shared_ptr<puzzle_c> puz) : puzzle(std::move(puz)) {
  if (!puzzle) {
    throw std::invalid_argument("Puzzle pointer is null");
  }
}

std::shared_ptr<PyPuzzle> PyPuzzle::load(const std::string & filename, bool allowSkippedResults) {
  std::shared_ptr<puzzle_c> p = puzzle_c::load(filename, allowSkippedResults);
  const std::string skipped = skippedResultsNotice(*p);
  const std::string notice = skipped.empty() ? newerVersionNotice(*p) : skipped;
  if (!notice.empty())
    pybind11::module_::import("warnings").attr("warn")(notice);
  return std::make_shared<PyPuzzle>(std::move(p));
}

void PyPuzzle::save(const std::string & filename) const {
  aboutToSave(*puzzle);
  puzzle->save(filename);
}

std::string PyPuzzle::get_comment() const {
  return puzzle->getComment();
}

void PyPuzzle::set_comment(const std::string & com) {
  puzzle->setComment(com);
}

std::pair<double, double> PyPuzzle::get_rotation_model() const {
  const rotationGeometry::model_t m = rotationModelOf(*puzzle);
  return { m.play, m.chamfer };
}

void PyPuzzle::set_rotation_model(const std::optional<std::pair<double, double>> & model) {
  aboutToEditAllProblems(*puzzle);
  if (!model) {
    puzzle->clearRotationModel();
    return;
  }
  const rotationGeometry::model_t m = { model->first, model->second };
  if (!puzzle_c::validRotationModel(m))
    throw std::invalid_argument("rotation_model needs 0.001 <= play < 1 and 0 <= bevel < half a cube");
  puzzle->setRotationModel(m);
}

unsigned int PyPuzzle::get_num_shapes() const {
  return puzzle->getNumberOfShapes();
}

unsigned int PyPuzzle::get_num_problems() const {
  return puzzle->getNumberOfProblems();
}

PyShape PyPuzzle::add_shape(unsigned int sx, unsigned int sy, unsigned int sz, const std::string & name) {
  unsigned int idx = puzzle->addShape(sx, sy, sz);
  if (!name.empty()) {
    puzzle->getShape(idx)->setName(name);
  }
  return PyShape(puzzle, idx);
}

std::vector<PyShape> PyPuzzle::get_shapes() {
  std::vector<PyShape> result;
  result.reserve(puzzle->getNumberOfShapes());
  for (unsigned int i = 0; i < puzzle->getNumberOfShapes(); i++) {
    result.emplace_back(puzzle, i);
  }
  return result;
}

PyShape PyPuzzle::get_shape(unsigned int idx) const {
  return PyShape(puzzle, idx);
}

PyProblem PyPuzzle::add_problem(const std::string & name) {
  unsigned int idx = puzzle->addProblem();
  if (!name.empty()) {
    puzzle->getProblem(idx)->setName(name);
  }
  return PyProblem(puzzle, idx);
}

std::vector<PyProblem> PyPuzzle::get_problems() {
  std::vector<PyProblem> result;
  result.reserve(puzzle->getNumberOfProblems());
  for (unsigned int i = 0; i < puzzle->getNumberOfProblems(); i++) {
    result.emplace_back(puzzle, i);
  }
  return result;
}

PyProblem PyPuzzle::get_problem(unsigned int idx) const {
  return PyProblem(puzzle, idx);
}
