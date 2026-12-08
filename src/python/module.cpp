#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "py_solution.h"
#include "py_solution_iterator.h"
#include "py_shape.h"
#include "py_problem.h"
#include "py_puzzle.h"
#include "lib/rotationtables.h"
#include "lib/voxel.h"

namespace py = pybind11;

PYBIND11_MODULE(burrtools, m) {
  m.doc() = "Python bindings for the BurrTools 3D interlocking puzzle library";

  // Voxel state enum
  py::enum_<voxel_c::VoxelState>(m, "Voxel", "Voxel state values")
    .value("EMPTY", voxel_c::VX_EMPTY)
    .value("FILLED", voxel_c::VX_FILLED)
    .value("VARIABLE", voxel_c::VX_VARIABLE)
    .export_values();

  // Placement
  py::class_<PyPlacement>(m, "Placement", "A piece placement within an assembly")
    .def_readonly("piece_id", &PyPlacement::piece_id, "Index of the piece")
    .def_readonly("x", &PyPlacement::x, "X coordinate")
    .def_readonly("y", &PyPlacement::y, "Y coordinate")
    .def_readonly("z", &PyPlacement::z, "Z coordinate")
    .def_readonly("transformation", &PyPlacement::transformation, "Orientation/transformation index; 65535 for an unplaced piece (255 up to 0.8)")
    .def_readonly("is_placed", &PyPlacement::is_placed, "Whether this piece is placed in the assembly")
    .def("__repr__", [](const PyPlacement & p) {
      return "<Placement piece=" + std::to_string(p.piece_id) +
             " pos=(" + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ")" +
             " trans=" + std::to_string(p.transformation) +
             (p.is_placed ? " placed>" : " unplaced>");
    });

  // Solution
  py::class_<PySolution>(m, "Solution", "A puzzle solution found by the solver")
    .def_readonly("assembly_number", &PySolution::assembly_number,
                  "Sequence number of the assembly, counted in delivery order. With disassembly the "
                  "solver streams unordered (results arrive as worker threads finish), so the numbers "
                  "can differ between runs with more than one thread; the set of solutions does not")
    .def_readonly("solution_number", &PySolution::solution_number,
                  "Sequence number among valid solutions, in delivery order (see assembly_number)")
    .def_readonly("has_disassembly", &PySolution::has_disassembly, "Whether disassembly analysis was performed")
    .def_readonly("moves_text", &PySolution::moves_text, "Disassembly sequence string (e.g. '14.2.1')")
    .def_readonly("total_moves", &PySolution::total_moves, "Total number of moves to fully disassemble")
    .def_readonly("level", &PySolution::level, "Number of moves to remove the first piece")
    .def_readonly("placements", &PySolution::placements, "List of piece placements in the assembly")
    .def("__repr__", [](const PySolution & s) {
      std::string res = "<Solution #" + std::to_string(s.solution_number);
      if (s.has_disassembly) {
        res += " level=" + std::to_string(s.level) +
               " moves='" + s.moves_text + "'";
      }
      res += " pieces=" + std::to_string(s.placements.size()) + ">";
      return res;
    });

  // SolutionIterator
  py::class_<SolutionIterator>(m, "SolutionIterator",
                               "Streaming iterator yielding solutions as they are found. With disassembly "
                               "the solutions arrive in the order worker threads finish them (unordered "
                               "streaming), not in the order the assemblies were found")
    .def("__iter__", &SolutionIterator::iter)
    .def("__next__", &SolutionIterator::next)
    .def("stop", &SolutionIterator::stop,
         "Stop the search; the iterator yields nothing more. With store=True the search is paused, so it can be "
         "continued: this waits for the disassemblies in progress, and stores what they find without yielding it")
    .def_property_readonly("is_finished", &SolutionIterator::is_finished, "Whether the solver has finished searching")
    .def_property_readonly("iterations", &SolutionIterator::get_iterations, "Number of internal solver iterations")
    .def("__repr__", [](const SolutionIterator & it) {
      return "<SolutionIterator finished=" + std::string(it.is_finished() ? "True" : "False") +
             " iterations=" + std::to_string(it.get_iterations()) + ">";
    });

  // Shape
  py::class_<PyShape>(m, "Shape", "A 3D voxel grid representing a puzzle shape or piece")
    .def_property("name", &PyShape::get_name, &PyShape::set_name, "Name or label of the shape")
    .def_property_readonly("index", &PyShape::get_index, "Index of the shape in the puzzle")
    .def_property_readonly("size_x", &PyShape::get_size_x, "Width along X axis")
    .def_property_readonly("size_y", &PyShape::get_size_y, "Height along Y axis")
    .def_property_readonly("size_z", &PyShape::get_size_z, "Depth along Z axis")
    .def_property_readonly("dimensions", &PyShape::get_dimensions, "Dimensions as (x, y, z) tuple")
    .def("get", &PyShape::get, py::arg("x"), py::arg("y"), py::arg("z"), "Get raw voxel value at (x, y, z)")
    .def("set", [](PyShape & s, unsigned int x, unsigned int y, unsigned int z, int val) {
      s.set(x, y, z, val);
    }, py::arg("x"), py::arg("y"), py::arg("z"), py::arg("val"), "Set raw voxel value at (x, y, z)")
    .def("get_state", &PyShape::get_state, py::arg("x"), py::arg("y"), py::arg("z"), "Get voxel state (EMPTY, FILLED, VARIABLE)")
    .def("set_state", &PyShape::set_state, py::arg("x"), py::arg("y"), py::arg("z"), py::arg("state"), "Set voxel state (EMPTY, FILLED, VARIABLE)")
    .def("get_color", &PyShape::get_color, py::arg("x"), py::arg("y"), py::arg("z"), "Get voxel constraint color index")
    .def("set_color", &PyShape::set_color, py::arg("x"), py::arg("y"), py::arg("z"), py::arg("color"), "Set voxel constraint color index")
    .def("is_filled", &PyShape::is_filled, py::arg("x"), py::arg("y"), py::arg("z"), "Check if voxel is filled")
    .def("is_empty", &PyShape::is_empty, py::arg("x"), py::arg("y"), py::arg("z"), "Check if voxel is empty")
    .def("is_variable", &PyShape::is_variable, py::arg("x"), py::arg("y"), py::arg("z"), "Check if voxel is variable")
    .def("fill", &PyShape::fill, py::arg("coords"), "Fill voxels at all given (x, y, z) coordinate tuples")
    .def("count_filled", &PyShape::count_filled, "Number of filled voxels in this shape")
    .def("count_empty", &PyShape::count_empty, "Number of empty voxels in this shape")
    .def("is_cell", &PyShape::is_cell, py::arg("x"), py::arg("y"), py::arg("z"),
         "Whether the grid has a cell at (x, y, z); always on bricks, on other grids only some coordinates are cells")
    .def("export_stl", &PyShape::export_stl,
         py::arg("filename"), py::arg("parameters") = StlParameters(), py::arg("binary") = true,
         "Write the shape to an STL file (parameters: see Puzzle.stl_parameters)")
    .def("__repr__", [](const PyShape & s) {
      return "<Shape #" + std::to_string(s.get_index()) +
             " '" + s.get_name() +
             "' size=(" + std::to_string(s.get_size_x()) + "," +
             std::to_string(s.get_size_y()) + "," +
             std::to_string(s.get_size_z()) + ")" +
             " filled=" + std::to_string(s.count_filled()) + ">";
    });

  // Problem
  py::class_<PyProblem>(m, "Problem", "A puzzle problem defining target shape and piece constraints")
    .def_property("name", &PyProblem::get_name, &PyProblem::set_name, "Name of the problem")
    .def_property_readonly("num_pieces", &PyProblem::get_num_pieces, "Number of pieces in this problem")
    .def_property_readonly("index", &PyProblem::get_index, "Zero-based problem index in the puzzle")
    .def_property_readonly("result_shape_index", &PyProblem::get_result, "Shape index of the target result shape, or -1 if unset")
    .def("set_result", py::overload_cast<unsigned int>(&PyProblem::set_result), py::arg("shape_index"), "Set the target result shape by index")
    .def("set_result", py::overload_cast<const PyShape &>(&PyProblem::set_result_shape), py::arg("shape"), "Set the target result shape")
    .def("set_piece_count", py::overload_cast<unsigned int, unsigned int>(&PyProblem::set_piece_count), py::arg("shape_index"), py::arg("count"), "Set fixed piece count for a shape index")
    .def("set_piece_count", py::overload_cast<const PyShape &, unsigned int>(&PyProblem::set_piece_count_shape), py::arg("shape"), py::arg("count"), "Set fixed piece count for a shape")
    .def("set_piece_range", py::overload_cast<unsigned int, unsigned int, unsigned int>(&PyProblem::set_piece_range), py::arg("shape_index"), py::arg("min_count"), py::arg("max_count"), "Set min and max piece count for a shape index")
    .def("set_piece_range", py::overload_cast<const PyShape &, unsigned int, unsigned int>(&PyProblem::set_piece_range_shape), py::arg("shape"), py::arg("min_count"), py::arg("max_count"), "Set min and max piece count for a shape")
    .def("get_piece_min", &PyProblem::get_piece_min, py::arg("shape_index"), "Get minimum piece count for a shape index")
    .def("get_piece_max", &PyProblem::get_piece_max, py::arg("shape_index"), "Get maximum piece count for a shape index")
    .def_property("rotations", &PyProblem::get_rotations, &PyProblem::set_rotations,
                  "Whether the pieces may turn as well as slide, saved with the problem: what a GUI offers "
                  "the turn search for. solve(rotations=...) turns them whatever this says. Cube grids only")
    .def_property("rotation_model", &PyProblem::get_rotation_model, &PyProblem::set_rotation_model,
                  "(play, bevel) of the pieces as printed, in cube sizes, saved with the problem: the gap "
                  "between cubes and the length a 45 degree bevel cuts off each face. Rotation moves are "
                  "checked against it. Reads the default while none is set, (0.02, 0.05) while the pieces may "
                  "turn and (0.002, 0.03) when they never do; set None to go back to it. Cube grids only")
    .def("solve", &PyProblem::solve,
         py::arg("disassemble") = true,
         py::arg("reduce") = false,
         py::arg("threads") = 0,
         py::arg("rotations") = "off",
         py::arg("store") = false,
         py::arg("store_limit") = 0,
         "Start solving the problem and return an iterator yielding Solution objects (threads: 0 = all cores; "
         "rotations: also allow quarter turns of piece groups when disassembling, cube grids only: "
         "\"fast\" (the fixed turn paths only), \"balanced\" (also plans turns those paths make with more "
         "play), \"slow\" (also plans every other turn that ends in a free place) or \"off\" (the "
         "default). Every mode takes only turns proven at the problem's rotation_model). "
         "store: also put the results into the problem, so that save() writes them and the solution exports "
         "can use them; store_limit: keep at most about that many, spread over all found (0 = all). A search "
         "stopped early (stop(), or dropping the iterator) is continued by the next solve(store=True); a "
         "solved problem raises until clear_solutions(). While it runs, the problem and its shapes can not "
         "be changed")
    .def_property_readonly("solve_state", &PyProblem::get_solve_state,
         "\"unsolved\", \"solving\" (begun, not finished), \"solved\" or \"unknown\" (changed after solving)")
    .def_property_readonly("num_assemblies", &PyProblem::get_num_assemblies, "Number of assemblies found by the stored search, None when unsolved")
    .def_property_readonly("num_solutions", &PyProblem::get_num_solutions, "Number of assemblies found that come apart, None when unsolved")
    .def_property_readonly("solutions", &PyProblem::get_solutions, "The solutions stored in the problem, as a list of Solution")
    .def("clear_solutions", &PyProblem::clear_solutions, "Remove all stored results: the problem is unsolved again")
    .def("stl_parameters", &PyProblem::stl_parameters,
         "The parameters of the exports below with their starting values, by name: as Puzzle.stl_parameters, but "
         "on cubes the bevel and offset are the rotation_model's, when one was set")
    .def("export_solution_stl", &PyProblem::export_solution_stl,
         py::arg("solution"), py::arg("filename"), py::arg("parameters") = StlParameters(), py::arg("binary") = true,
         "Write a stored solution (index into solutions) to one STL file, assembled, every piece a solid of its own")
    .def("export_pieces_stl", &PyProblem::export_pieces_stl,
         py::arg("solution"), py::arg("folder"), py::arg("parameters") = StlParameters(), py::arg("binary") = true,
         "Write each shape a stored solution places to an STL file of its own in folder, named after the shape; "
         "replaces existing files and returns the paths")
    .def("__repr__", [](const PyProblem & p) {
      return "<Problem index=" + std::to_string(p.get_index()) +
             " name='" + p.get_name() +
             "' pieces=" + std::to_string(p.get_num_pieces()) + ">";
    });

  // Puzzle
  py::class_<PyPuzzle, std::shared_ptr<PyPuzzle>>(m, "Puzzle", "A BurrTools puzzle definition containing shapes and problems")
    .def(py::init<const std::string &>(), py::arg("grid") = "bricks", "Create a new empty puzzle on the grid of that name (see grids())")
    .def(py::init<const std::string &, unsigned int, const std::vector<double> &>(), py::arg("grid"), py::kw_only(),
         py::arg("sectors"), py::arg("radii"),
         "Create a new empty puzzle on the grid 'cylinder': the sectors of a full circle, and the radii of the borders "
         "between its rings from the inside out (one more than there are rings), in units of the height of a layer. "
         "A shape's cells are (sector, ring, layer); every shape has all sectors and rings, whatever add_shape is told")
    .def_static("grids", &PyPuzzle::grids, "The names of the grids a puzzle can be created on; \"cylinder\" also needs sectors= and radii=")
    .def_property_readonly("sectors", &PyPuzzle::get_sectors, "The number of sectors of a cylinder")
    .def_property_readonly("radii", &PyPuzzle::get_radii, "The radii of a cylinder")
    .def_property_readonly("grid", &PyPuzzle::get_grid, "Name of the puzzle's grid")
    .def("stl_parameters", &PyPuzzle::stl_parameters,
         "The parameters of this grid's STL export, by name, with the values used unless parameters= says otherwise")
    .def_static("load", &PyPuzzle::load, py::arg("filename"), py::arg("allow_skipped_results") = false,
          "Load a puzzle from an .xmpuzzle file; warns (UserWarning) when a newer BurrTools release saved it. "
          "A file whose solutions are in a newer format raises, unless allow_skipped_results: then those "
          "problems load unsolved and warn")
    .def("save", &PyPuzzle::save, py::arg("filename"), "Save the puzzle to an .xmpuzzle file; RuntimeError while a solve(store=True) fills one of its problems")
    .def_property("comment", &PyPuzzle::get_comment, &PyPuzzle::set_comment, "Puzzle description or comments")
    .def_property_readonly("num_shapes", &PyPuzzle::get_num_shapes, "Number of shapes in the puzzle")
    .def_property_readonly("num_problems", &PyPuzzle::get_num_problems, "Number of problems in the puzzle")
    .def("add_shape", &PyPuzzle::add_shape,
         py::arg("sx"), py::arg("sy"), py::arg("sz"),
         py::arg("name") = "",
         "Add a new empty shape of size (sx, sy, sz) to the puzzle and return it")
    .def_property_readonly("shapes", &PyPuzzle::get_shapes, "List of all shapes in the puzzle")
    .def("shape", &PyPuzzle::get_shape, py::arg("index"), "Get a specific shape by index")
    .def("add_problem", &PyPuzzle::add_problem,
         py::arg("name") = "",
         "Add a new problem to the puzzle and return it")
    .def_property_readonly("problems", &PyPuzzle::get_problems, "List of all problems in the puzzle")
    .def("problem", &PyPuzzle::get_problem, py::arg("index"), "Get a specific problem by index")
    .def("__repr__", [](const PyPuzzle & p) {
      return "<Puzzle problems=" + std::to_string(p.get_num_problems()) +
             " shapes=" + std::to_string(p.get_num_shapes()) + ">";
    });

  m.def("load", &PyPuzzle::load, py::arg("filename"), py::arg("allow_skipped_results") = false,
          "Load a puzzle from an .xmpuzzle file; warns (UserWarning) when a newer BurrTools release saved it. "
          "A file whose solutions are in a newer format raises, unless allow_skipped_results: then those "
          "problems load unsolved and warn");
  m.def("release_rotation_tables", &releaseRotationTables,
        "Free the rotation tables kept from earlier solves (the two most recently used sets stay alive "
        "between solves, so designs of one size solved in sequence build them once)");
}
