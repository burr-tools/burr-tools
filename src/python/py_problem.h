#pragma once

#include "py_solution.h"
#include "py_stl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

class puzzle_c;
class problem_c;
class SolutionIterator;
class PyShape;

class PyProblem {
public:
  PyProblem(std::shared_ptr<puzzle_c> puz, unsigned int idx);

  std::string get_name() const;
  void set_name(const std::string & name);

  unsigned int get_num_pieces() const;
  unsigned int get_index() const { return problem_idx; }

  void set_result(unsigned int shape_idx);
  void set_result_shape(const PyShape & shape);
  int get_result() const;

  void set_piece_count(unsigned int shape_idx, unsigned int count);
  void set_piece_count_shape(const PyShape & shape, unsigned int count);
  void set_piece_range(unsigned int shape_idx, unsigned int min_count, unsigned int max_count);
  void set_piece_range_shape(const PyShape & shape, unsigned int min_count, unsigned int max_count);
  unsigned int get_piece_min(unsigned int shape_idx) const;
  unsigned int get_piece_max(unsigned int shape_idx) const;

  bool get_rotations() const;
  void set_rotations(bool on);
  std::pair<double, double> get_rotation_model() const;
  void set_rotation_model(const std::optional<std::pair<double, double>> & model);

  std::unique_ptr<SolutionIterator> solve(bool disassemble = true,
                                          bool reduce = false,
                                          unsigned int threads = 0,
                                          const std::string & rotations = "off",
                                          bool store = false,
                                          unsigned int store_limit = 0);

  /* the results the problem holds: stored by solve(store=True) or loaded */
  std::string get_solve_state() const;
  std::optional<unsigned long> get_num_assemblies() const;
  std::optional<unsigned long> get_num_solutions() const;
  std::vector<PySolution> get_solutions() const;
  void clear_solutions();

  StlParameters stl_parameters() const;
  void export_solution_stl(unsigned int solution, const std::string & filename,
                           const StlParameters & parameters, bool binary) const;
  std::vector<std::string> export_pieces_stl(unsigned int solution, const std::string & folder,
                                             const StlParameters & parameters, bool binary) const;

private:
  std::shared_ptr<puzzle_c> puzzle;
  unsigned int problem_idx;
  problem_c * get_problem() const;
  const assembly_c & stored_assembly(unsigned int solution) const;
};
