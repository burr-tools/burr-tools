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

/* A saved puzzle read in one pass, in the file's order, as a sequence of
 * events a front end applies to the document while it shows it
 * (design/2026-12-07-incremental-loading-contract.md):
 *
 *   SHELL       the puzzle without problems: grid type, colours, shapes
 *   PROBLEM k   problem k's definition, everything in front of its
 *               <solutions> (its shapes, result, bitmap, assembler state)
 *   SOLUTIONS k a batch of problem k's solutions, in the file's order
 *   PROBLEM_END k  the rest of problem k (its stashed assemblies), and what
 *               loading derives from the solutions: whether the pieces may
 *               turn, and for which model (problem_c::adoptPuzzleRotationModel)
 *   PUZZLE_END  the rest of the puzzle (its comment)
 *   DONE        the file is read through
 *   FAILED      the file does not load, and why. After SHELL the document
 *               keeps what was read, and is incomplete (the front end
 *               refuses to save it over the file)
 *
 * A file with one problem -- the large ones nearly always are: a
 * 42,873-solution tiling is 550 MB of XML, a few hundred bytes of it in
 * front of the solutions -- shows at once, and its solutions follow. With
 * several problems, problem k+1 comes after problem k's last solution, as
 * the file holds it.
 *
 * A version 3 puzzle (io/xmpuzzle_v3.h) has a reader of its own, which takes
 * over where its tag is found. It is not cut: the puzzle comes whole, its
 * problems and solutions in the SHELL event, with PUZZLE_END and DONE behind
 * it, and nothing shows before.
 *
 * Applying every event of a file, in order, gives the puzzle loading it
 * whole gives, and a file that does not load whole gives FAILED. The one
 * exception is a solution that does not parse: it is left out and counted
 * (event_t::skipped), the others are read.
 *
 * Threads: the reader cuts the file on one thread of its own and parses
 * solution batches on `threads` more; it never changes the puzzle a front
 * end shows. Events are taken (take()) and applied (apply()) on the thread
 * that owns the document. The reader reads that puzzle's shapes and grid
 * type, which nothing changes while it reads: the front end keeps the
 * document read only until DONE or FAILED, and destroys the reader before
 * the puzzle the SHELL event became. The grid type's symmetries, built
 * lazily, are built by the reader before SHELL is ready, so no thread builds
 * them while another reads them.
 */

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

namespace puzzleReader {

  struct options_t {
    /* the parsers besides the reader's own thread; 0: the batches are
     * parsed on the reader's thread */
    unsigned threads = 0;
    /* a batch: about this much XML, cut where a solution ends */
    size_t batchBytes = 512 * 1024;
    /* events made and not taken yet, in bytes of their XML: the reader
     * waits beyond this, so a front end that takes them slowly holds no
     * more than this in solutions it has not shown */
    size_t pendingBytes = 64 * 1024 * 1024;
    /* the file's size on disk, for progress(); 0 when unknown */
    size_t fileBytes = 0;
    /* called when events become ready after none were, on one of the
     * reader's threads: a front end posts a wake-up to its own thread from
     * it, and does no more (it must not call the reader from there). Not
     * called again before take() has taken all that were ready */
    std::function<void(void)> ready;
  };

  enum class kind_e { SHELL, PROBLEM, SOLUTIONS, PROBLEM_END, PUZZLE_END, DONE, FAILED };

  /* a piece of the file's XML, parsed, not turned into objects yet */
  struct part_t;

  /* One step of the reading. Owns what it carries until apply() takes it. */
  struct event_t {
    kind_e kind = kind_e::DONE;
    /* PROBLEM, SOLUTIONS, PROBLEM_END, a FAILED that is cutShort: the
     * problem's index, in file order */
    unsigned problem = 0;

    /* SHELL: the puzzle, no problems in it yet, but for a version 3 one,
     * which is complete */
    std::unique_ptr<puzzle_c> shell;
    /* PROBLEM: made for the shell */
    std::unique_ptr<problem_c> definition;
    /* SOLUTIONS: parsed against the problem's pieces and the grid type */
    std::vector<std::unique_ptr<solution_c>> solutions;
    /* SOLUTIONS: those in the batch that did not parse, left out; why the
     * first of them did not, with which solution of which problem it is */
    unsigned skipped = 0;
    std::string skipWhy;
    /* SOLUTIONS: a solution in the batch turns pieces; PROBLEM_END, and
     * FAILED for a problem cut short: one of the problem's does. Found by
     * the parsers: looking through all of them takes long */
    bool turned = false;
    /* PROBLEM_END, PUZZLE_END: the <problem> or <puzzle> with only the
     * children the events before do not have; null when there is none */
    std::unique_ptr<part_t> rest;
    /* PROBLEM_END, and FAILED for a problem cut short: the play and bevel an
     * older file stores for the whole puzzle, on its root element */
    std::optional<rotationGeometry::model_t> puzzleModel;
    /* FAILED: what is wrong with the file */
    std::string error;
    /* FAILED: `error` is a message for users as it is
     * (newerFormatException_c), not what is wrong in the XML */
    bool plain = false;
    /* FAILED: there was nothing at all to read, not one byte */
    bool nothing = false;
    /* FAILED: SHELL was made before it, so a document holds what was read */
    bool afterShell = false;
    /* FAILED: a PROBLEM without its PROBLEM_END is the last one; apply()
     * finishes it as far as it goes */
    bool cutShort = false;

    event_t(void);
    explicit event_t(kind_e k);
    ~event_t(void);
    event_t(event_t &&) noexcept;
    event_t & operator=(event_t &&) noexcept;
  };

  /* Applies `e` to the puzzle the SHELL event became, on the thread that
   * owns it; SHELL itself is the caller's to take (it becomes the document),
   * DONE changes nothing. Solutions go behind the problem's list under its
   * solutions lock (problem_c::appendLoadedSolutions), as a solve's do, so a
   * view reading the list under that lock needs nothing else.
   *
   * What the rest of a problem or of the puzzle has wrong with it shows only
   * here: `e` is then a FAILED event, applied, and the reading is over as
   * after any other. So look at e.kind after the call. */
  void apply(puzzle_c & p, event_t & e);

  /* The puzzle in `in`, whose first bytes were read already (`head`): the
   * events applied as they are made, all on the calling thread. Throws
   * xmlParserException_c as loading the text whole does, for a solution that
   * does not parse as well. */
  std::unique_ptr<puzzle_c> load(std::istream & in, std::vector<char> && head, size_t batchBytes);
}

/* Reads one file, from the moment it is made, on a thread of its own. */
class puzzleReader_c {

public:

  /* `in`: the file, decompressed (openGzFile), or standard input: it is
   * read once, from its start to its end */
  explicit puzzleReader_c(std::unique_ptr<std::istream> in, puzzleReader::options_t options = {});
  /* stop(); events not taken are dropped */
  ~puzzleReader_c(void);

  /* Up to `max` events, in the file's order, moved into `out` (appended).
   * Never waits: none ready, none moved. After DONE or FAILED nothing more
   * comes. */
  size_t take(std::vector<puzzleReader::event_t> & out, size_t max = SIZE_MAX);
  /* take() would move something */
  bool ready(void) const;

  /* stop and wait for the threads; what was taken stays taken, the rest is
   * dropped. Not for a read of the stream that waits for its bytes: after a
   * moment its thread is left behind with the stream, and ends when the
   * read does. Nothing of the puzzle is looked at once this returns, and
   * options_t::ready is not called. */
  void stop(void);

  /* DONE or FAILED made (it may not be taken yet), or stopped */
  bool finished(void) const;
  /* how far into the file, 0 to 1: the bytes of it read (compressed ones,
   * for a gzip file) over fileBytes; 0 when fileBytes is 0 */
  double progress(void) const;

  puzzleReader_c(const puzzleReader_c &) = delete;
  puzzleReader_c & operator=(const puzzleReader_c &) = delete;

private:

  struct state_t;
  std::shared_ptr<state_t> state;
};

#endif
