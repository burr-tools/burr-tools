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

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#ifndef __PUZZLEREADER_H__
#define __PUZZLEREADER_H__

/* CONTRACT, NOT YET IMPLEMENTED. Nothing includes this header and nothing
 * defines these functions: it is the interface proposed in
 * design/2026-12-07-incremental-loading-contract.md (revised 2026-12-27 for the
 * parser as it is on master). When it is
 * built, it replaces puzzleloader.h (two passes) and the monolithic loop of
 * puzzle_c::load(std::istream &, size_t) (#234), which becomes a reader
 * drained on the calling thread.
 *
 * A saved puzzle read in one pass, in the file's order, as a sequence of
 * events a front end applies to the document while it shows it:
 *
 *   SHELL       the puzzle without problems: grid type, colours, shapes
 *   PROBLEM k   problem k's definition, everything in front of its
 *               <solutions> (its shapes, result, bitmap, assembler state)
 *   SOLUTIONS k a batch of problem k's solutions, in the file's order
 *   PROBLEM_END k  the rest of problem k (its stashed assemblies), the
 *               checks loading a whole problem makes at its end, and what
 *               it derives from the solutions: whether the pieces may turn,
 *               and for which model (problem_c::adoptPuzzleRotationModel)
 *   PUZZLE_END  the rest of the puzzle (its comment), and the checks
 *               loading a whole puzzle makes at its end
 *   DONE        the file is read through
 *   FAILED      the file does not load: what loading it whole says. After
 *               SHELL the document keeps what was read, marked incomplete
 *               (the front end refuses to save it over the file)
 *
 * A file with one problem -- the large ones nearly always are: a
 * 42,873-solution tiling is 550 MB of XML, a few hundred bytes of it in
 * front of the solutions -- shows at once, and its solutions follow. With
 * several problems, problem k+1 comes after problem k's last solution, as
 * the file holds it.
 *
 * Applying every event of a file, in order, gives the puzzle loading it
 * whole gives, and a file that does not load gives FAILED with the error
 * loading it whole gives (error positions aside: #233 dropped them). The
 * one exception is a solution that does not parse: it is left out and
 * counted (SOLUTIONS::skipped), the others are read, as fourth cut's staged
 * reading does.
 *
 * Threads: the reader cuts the file on one thread of its own and parses
 * solution batches on `threads` more; it never changes the puzzle a front
 * end shows. Events are taken (take()) and applied (apply()) on the thread
 * that owns the document. The reader reads that puzzle's shapes, grid type
 * and problem definitions, which nothing changes while it reads: the front
 * end keeps the document read only until DONE or FAILED, and destroys the
 * reader before the puzzle the SHELL event became. The grid type's
 * symmetries, built lazily, are built by the reader before SHELL is ready,
 * so no thread builds them while another reads them.
 */

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rotationgeometry.h"

class puzzle_c;
class problem_c;
class solution_c;
class assembly_c;

namespace puzzleReader {

  struct options_t {
    /* the parsers besides the reader's own thread; 0: the batches are
     * parsed on the reader's thread (puzzle_c::load on the calling thread) */
    unsigned threads = 0;
    /* a batch: about this much XML, cut where a solution ends */
    size_t batchBytes = 512 * 1024;
    /* events read and not taken yet, in bytes of their XML: the reader
     * waits beyond this, so a front end that takes them slowly holds no
     * more than this in parsed solutions it has not shown */
    size_t pendingBytes = 64 * 1024 * 1024;
    /* the file's size on disk, for progress(); 0 when unknown */
    size_t fileBytes = 0;
  };

  enum class kind_e { SHELL, PROBLEM, SOLUTIONS, PROBLEM_END, PUZZLE_END, DONE, FAILED };

  /* One step of the reading. Owns what it carries until apply() takes it. */
  struct event_t {
    kind_e kind = kind_e::DONE;
    /* PROBLEM, SOLUTIONS, PROBLEM_END: the problem's index, in file order */
    unsigned problem = 0;

    /* SHELL: the puzzle, no problems in it yet */
    std::unique_ptr<puzzle_c> shell;
    /* PROBLEM: made against the shell (puzzle_c & in its constructor) */
    std::unique_ptr<problem_c> definition;
    /* SOLUTIONS: parsed against the problem's pieces and the grid type */
    std::vector<std::unique_ptr<solution_c>> solutions;
    /* SOLUTIONS: those in the batch that did not parse, left out; why the
     * first of them did not, with which solution of which problem it is */
    unsigned skipped = 0;
    std::string skipWhy;
    /* PROBLEM_END: the problem's <stashedAssemblies> */
    std::vector<std::unique_ptr<assembly_c>> stashed;
    /* PROBLEM_END, and FAILED for a problem cut short: the play and bevel an
     * older file stores for the whole puzzle, on its root element */
    std::optional<rotationGeometry::model_t> puzzleModel;
    /* PUZZLE_END: the comment and whether it pops up on opening */
    std::string comment;
    bool commentPopup = false;
    /* FAILED: what loading the file whole says is wrong with it */
    std::string error;
    /* FAILED: SHELL was handed out before it, so a document holds what was
     * read; apply() finishes a problem cut short as far as it goes */
    bool afterShell = false;
  };

  /* Applies `e` to the puzzle the SHELL event became, on the thread that
   * owns it: SHELL is taken by the caller (it becomes the document), the
   * others change `p`. Solutions go behind the problem's list under its
   * solutions lock (problem_c::appendLoadedSolutions), as a solve's do, so
   * a view reading the list under that lock needs nothing else. Throws
   * xmlParserException_c for what loading the whole puzzle would throw at
   * that point (PROBLEM_END, PUZZLE_END: the checks at the end of a problem
   * and of the puzzle); the caller then treats it as FAILED. FAILED after
   * SHELL finishes the last problem as its end would, but for the checks
   * that throw (a result shape out of range becomes none), and leaves the
   * rest of the puzzle as read. */
  void apply(puzzle_c & p, event_t & e);
}

/* Reads one file, from the moment it is made, on a thread of its own. */
class puzzleReader_c {

public:

  /* `in`: the file, decompressed (openGzFile), or standard input: it is
   * read once, from its start to its end */
  explicit puzzleReader_c(std::unique_ptr<std::istream> in, puzzleReader::options_t options = {});
  /* stops the reading and waits for it; events not taken are dropped */
  ~puzzleReader_c(void);

  /* Up to `max` events, in the file's order, moved into `out` (appended).
   * Never waits: none ready, none moved. After DONE or FAILED nothing more
   * comes. */
  size_t take(std::vector<puzzleReader::event_t> & out, size_t max = SIZE_MAX);
  /* called on the reader's thread when events become ready after none
   * were: a front end posts a wake-up to its own thread from it, and does
   * no more (it must not call take() from there) */
  void setReadyCallback(std::function<void(void)> ready);

  /* stop and wait; what was taken stays taken */
  void stop(void);

  /* DONE or FAILED made (it may not be taken yet) */
  bool finished(void) const { return ended.load(std::memory_order_acquire); }
  /* how far into the file, 0 to 1: compressed bytes read over fileBytes
   * (gzstream reports its compressed offset); 0 when fileBytes is 0 */
  double progress(void) const;

  puzzleReader_c(const puzzleReader_c &) = delete;
  puzzleReader_c & operator=(const puzzleReader_c &) = delete;

private:

  std::atomic<bool> ended{false};
  struct state_t;
  std::unique_ptr<state_t> state;
};

#endif
