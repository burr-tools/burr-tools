#include "py_problem.h"
#include "py_edit.h"
#include "py_solution_iterator.h"
#include "py_shape.h"
#include "lib/gridtype.h"
#include "lib/puzzle.h"
#include "lib/problem.h"
#include "lib/rotationtables.h"
#include "lib/assembly.h"
#include "lib/disassembly.h"
#include "lib/solution.h"
#include "lib/stl.h"
#include "lib/stlsolution.h"
#include "lib/voxel.h"

#include <filesystem>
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
  aboutToEditProblem(*get_problem());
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
  aboutToEditProblem(*get_problem());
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
                                                    unsigned int threads,
                                                    const std::string & rotations,
                                                    bool store,
                                                    unsigned int store_limit) {
  const std::optional<rotationMode_e> mode = rotationModeFromName(rotations);
  if (!mode)
    throw std::invalid_argument("rotations must be \"off\", \"fast\", \"balanced\" or \"slow\"");
  return std::make_unique<SolutionIterator>(
    puzzle,
    problem_idx,
    disassemble,
    reduce,
    threads,
    *mode,
    store,
    store_limit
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
  aboutToEditProblem(*get_problem());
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

std::string PyProblem::get_solve_state() const {
  switch (get_problem()->getSolveState()) {
    case SS_UNSOLVED: return "unsolved";
    case SS_SOLVING:  return "solving";
    case SS_SOLVED:   return "solved";
    case SS_UNKNOWN:  break;
  }
  return "unknown";
}

std::optional<unsigned long> PyProblem::get_num_assemblies() const {
  const problem_c * p = get_problem();
  return p->numAssembliesKnown() ? std::optional(p->getNumAssemblies()) : std::nullopt;
}

std::optional<unsigned long> PyProblem::get_num_solutions() const {
  const problem_c * p = get_problem();
  return p->numSolutionsKnown() ? std::optional(p->getNumSolutions()) : std::nullopt;
}

std::vector<PySolution> PyProblem::get_solutions() const {
  const problem_c * p = get_problem();
  std::vector<PySolution> out;
  for (unsigned int i = 0; i < p->getNumberOfSavedSolutions(); i++) {
    const solution_c * s = p->getSavedSolution(i);
    const disassembly_c * d = s->getDisassemblyInfo();
    const unsigned int number = s->getAssemblyNumber() + 1;
    out.push_back(makePySolution(*s->getAssembly(), d, number, d ? s->getSolutionNumber() + 1 : number));
  }
  return out;
}

void PyProblem::clear_solutions() {
  aboutToEditProblem(*get_problem());
  get_problem()->removeAllSolutions();
}

const assembly_c & PyProblem::stored_assembly(unsigned int solution) const {
  const problem_c * p = get_problem();
  if (solution >= p->getNumberOfSavedSolutions())
    throw std::out_of_range("Solution index out of range");
  return *p->getSavedSolution(solution)->getAssembly();
}

StlParameters PyProblem::stl_parameters() const {
  return stlParameters(*puzzle, get_problem());
}

void PyProblem::export_solution_stl(unsigned int solution, const std::string & filename,
                                    const StlParameters & parameters, bool binary) const {
  const auto pieces = assembledPieces(*get_problem(), &stored_assembly(solution));
  std::vector<const voxel_c *> shapes;
  for (const auto & p : pieces)
    shapes.push_back(p.get());
  writeStl(*makeStlExporter(*puzzle, get_problem(), parameters, binary), filename, shapes);
}

std::vector<std::string> PyProblem::export_pieces_stl(unsigned int solution, const std::string & folder,
                                                      const StlParameters & parameters, bool binary) const {
  std::vector<unsigned int> shapes;
  for (const placedShape_t & s : placedShapes(*get_problem(), &stored_assembly(solution)))
    shapes.push_back(s.shape);

  const auto stl = makeStlExporter(*puzzle, get_problem(), parameters, binary);
  std::vector<std::string> files = stlPieceFileNames(*puzzle, shapes);
  for (size_t i = 0; i < files.size(); i++) {
    files[i] = (std::filesystem::path(folder) / files[i]).string();
    writeStl(*stl, files[i], { puzzle->getShape(shapes[i]) });
  }
  return files;
}
