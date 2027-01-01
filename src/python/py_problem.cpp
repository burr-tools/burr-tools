#include "py_problem.h"
#include "py_solution_iterator.h"
#include "py_shape.h"
#include "lib/gridtype.h"
#include "lib/puzzle.h"
#include "lib/problem.h"
#include "lib/rotationtables.h"

#include <stdexcept>

PyProblem::PyProblem(std::shared_ptr<puzzle_c> puz, unsigned int idx)
  : puzzle(std::move(puz)), problem_idx(idx) {
  if (!puzzle) {
    throw std::invalid_argument("Puzzle pointer is null");
  }
  if (problem_idx >= puzzle->getNumberOfProblems()) {
    throw std::out_of_range("Problem index out of range");
  }
}

problem_c * PyProblem::get_problem() const {
  return puzzle->getProblem(problem_idx);
}

std::string PyProblem::get_name() const {
  return get_problem()->getName();
}

void PyProblem::set_name(const std::string & name) {
  get_problem()->setName(name);
}

unsigned int PyProblem::get_num_pieces() const {
  return get_problem()->getNumberOfPieces();
}

void PyProblem::set_result(unsigned int shape_idx) {
  if (shape_idx >= puzzle->getNumberOfShapes()) {
    throw std::out_of_range("Shape index out of range");
  }
  get_problem()->setResultId(shape_idx);
}

void PyProblem::set_result_shape(const PyShape & shape) {
  set_result(shape.get_index());
}

int PyProblem::get_result() const {
  if (!get_problem()->resultValid()) {
    return -1;
  }
  return static_cast<int>(get_problem()->getResultId());
}

void PyProblem::set_piece_range(unsigned int shape_idx, unsigned int min_count, unsigned int max_count) {
  if (shape_idx >= puzzle->getNumberOfShapes()) {
    throw std::out_of_range("Shape index out of range");
  }
  get_problem()->setShapeMinimum(shape_idx, min_count);
  get_problem()->setShapeMaximum(shape_idx, max_count);
}

void PyProblem::set_piece_range_shape(const PyShape & shape, unsigned int min_count, unsigned int max_count) {
  set_piece_range(shape.get_index(), min_count, max_count);
}

void PyProblem::set_piece_count(unsigned int shape_idx, unsigned int count) {
  set_piece_range(shape_idx, count, count);
}

void PyProblem::set_piece_count_shape(const PyShape & shape, unsigned int count) {
  set_piece_range(shape.get_index(), count, count);
}

unsigned int PyProblem::get_piece_min(unsigned int shape_idx) const {
  if (shape_idx >= puzzle->getNumberOfShapes()) {
    throw std::out_of_range("Shape index out of range");
  }
  return get_problem()->getShapeMinimum(shape_idx);
}

unsigned int PyProblem::get_piece_max(unsigned int shape_idx) const {
  if (shape_idx >= puzzle->getNumberOfShapes()) {
    throw std::out_of_range("Shape index out of range");
  }
  return get_problem()->getShapeMaximum(shape_idx);
}

std::unique_ptr<SolutionIterator> PyProblem::solve(bool disassemble,
                                                    bool reduce,
                                                    bool keep_rotations,
                                                    bool keep_mirror,
                                                    unsigned int threads,
                                                    const std::string & rotations) {
  const std::optional<rotationMode_e> mode = rotationModeFromName(rotations);
  if (!mode)
    throw std::invalid_argument("rotations must be \"off\", \"fast\", \"balanced\" or \"slow\"");
  return std::make_unique<SolutionIterator>(
    puzzle,
    problem_idx,
    disassemble,
    reduce,
    keep_rotations,
    keep_mirror,
    threads,
    *mode
  );
}

bool PyProblem::get_rotations() const {
  return get_problem()->getRotations();
}

namespace {
  /* rotation moves exist only on the cube grid: a file holding them on
   * another one does not load */
  void requireCubeGrid(const problem_c & p, const char * what) {
    if (p.getPuzzle().getGridType()->getType() != gridType_c::GT_BRICKS)
      throw std::invalid_argument(std::string(what) + " needs the cube grid");
  }
}

void PyProblem::set_rotations(bool on) {
  if (on)
    requireCubeGrid(*get_problem(), "rotations");
  get_problem()->setRotations(on);
}

std::pair<double, double> PyProblem::get_rotation_model() const {
  const rotationGeometry::model_t m = rotationModelOf(*get_problem());
  return { m.play, m.chamfer };
}

void PyProblem::set_rotation_model(const std::optional<std::pair<double, double>> & model) {
  if (!model) {
    get_problem()->clearRotationModel();
    return;
  }
  requireCubeGrid(*get_problem(), "rotation_model");
  const rotationGeometry::model_t m = { model->first, model->second };
  if (!problem_c::validRotationModel(m))
    throw std::invalid_argument("rotation_model needs 0.001 <= play < 1 and 0 <= bevel < half a cube");
  get_problem()->setRotationModel(m);
}
