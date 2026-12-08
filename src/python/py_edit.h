#pragma once

class problem_c;
class puzzle_c;

/* Changing a puzzle that holds results. As in the GUIs, changing a shape
 * removes the results of every problem that uses it. While a
 * solve(store=True) fills a problem, nothing that its results depend on can
 * be changed: the functions below throw std::runtime_error then.
 *
 * All of it runs with the GIL held, which is what guards the list of
 * problems being filled. */

/* a solve starts or stops storing into the problem; beginStoring throws when
 * another one does already */
void beginStoring(const problem_c & problem);
void endStoring(const problem_c & problem);

/* call before the change */
void aboutToEditShape(puzzle_c & puzzle, unsigned int shape);
void aboutToEditProblem(const problem_c & problem);
void aboutToEditAllProblems(const puzzle_c & puzzle);

/* a file saved part way through such a solve would hold results without
 * the state to continue them (FLTK refuses to save then too) */
void aboutToSave(const puzzle_c & puzzle);
