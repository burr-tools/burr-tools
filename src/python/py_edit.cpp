#include "py_edit.h"

#include "lib/problem.h"
#include "lib/puzzle.h"

#include <set>
#include <stdexcept>

namespace {
  std::set<const problem_c *> storing;
}

void beginStoring(const problem_c & problem) {
  aboutToEditProblem(problem);
  storing.insert(&problem);
}

void endStoring(const problem_c & problem) {
  storing.erase(&problem);
}

void aboutToEditProblem(const problem_c & problem) {
  if (storing.count(&problem))
    throw std::runtime_error("The problem is being solved with store=True: finish or stop() that solve first");
}

void aboutToSave(const puzzle_c & puzzle) {
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++)
    if (storing.count(puzzle.getProblem(i)))
      throw std::runtime_error("A problem is being solved with store=True: finish or stop() that solve before saving");
}

void aboutToEditAllProblems(const puzzle_c & puzzle) {
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++)
    aboutToEditProblem(*puzzle.getProblem(i));
}

void aboutToEditShape(puzzle_c & puzzle, unsigned int shape) {
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++)
    if (puzzle.getProblem(i)->usesShape(shape))
      aboutToEditProblem(*puzzle.getProblem(i));
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++) {
    problem_c * p = puzzle.getProblem(i);
    if (p->usesShape(shape) && p->getSolveState() != SS_UNSOLVED)
      p->removeAllSolutions();
  }
}
