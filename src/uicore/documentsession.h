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
#ifndef BTUI_DOCUMENTSESSION_H
#define BTUI_DOCUMENTSESSION_H

#include "puzzlehistory.h"

#include "../lib/gridtype.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <iosfwd>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class puzzle_c;
class voxel_c;
class puzzleReader_c;
namespace puzzleReader { struct event_t; }

/* The open puzzle file: the puzzle itself, its file name, and its undo
 * history.
 *
 * This is the legacy mainWindow_c's document handling (cb_New, tryToLoad,
 * cb_Load_Ps3d, cb_Save, cb_SaveAs, cb_Undo/Redo) without the dialogs. Every
 * question the user has to answer -- which file, overwrite?, discard
 * changes? -- stays with the caller; this class only performs the operation
 * and reports what happened, so it can be driven and checked from tests with
 * no GUI at all.
 */
namespace btui {

  class DocumentSession {

    public:

      /* Starts with a new, empty brick puzzle, as legacy main() does. */
      DocumentSession(void);
      ~DocumentSession(void);

      DocumentSession(const DocumentSession &) = delete;
      DocumentSession & operator=(const DocumentSession &) = delete;

      /* Reading only: a change goes through edit() or editWithoutUndo(), so
       * that none can miss its undo step.
       */
      const puzzle_c & puzzle(void) const { return *puz; }

      /* Empty for a document that has never been saved or loaded. */
      const std::filesystem::path & fileName(void) const { return fname; }

      /* Replace the document with an empty puzzle of the given grid type. */
      void newDocument(gridType_c::gridType type);

      struct LoadResult {
        bool ok = false;
        std::string error;              ///< why it failed, for the user; empty on success
        bool containsStartedSearch = false;  ///< a problem has an unfinished solve (legacy warns)
        bool showComment = false;       ///< the file asks for its comment to pop up on open
        bool opening = false;           ///< beginLoad(): being read on a thread, continueLoad() goes on
      };

      /* Load a BurrTools file. On failure the current document is untouched. */
      LoadResult load(const std::filesystem::path & file);

      /* What open() does with a file: a PuzzleSolver3D file (.puz) is
       * imported, anything else is a BurrTools file and is loaded. */
      static bool isPuzzleSolver3D(const std::filesystem::path & file);
      LoadResult open(const std::filesystem::path & file);

      /* Whether open() would take the file, without opening it here: why not,
       * for the user, or empty. A BurrTools file is read as far as its root
       * element, so one damaged further in passes, and fails when opened. */
      static std::string whyNotPuzzle(const std::filesystem::path & file);

      /* the document is this file (by any path to it) */
      bool isFile(const std::filesystem::path & file) const;

      /* a new puzzle nobody has touched: nothing is lost by replacing it */
      bool isBlank(void) const { return fname.empty() && !isModified(); }

      /* Load a BurrTools puzzle from a stream; on failure the current document
       * is untouched. No file stands behind it, so it becomes the document
       * unsaved and without a file name, and the first Save asks where.
       */
      LoadResult loadUnnamed(std::istream & in);

      /* The same from standard input: the file name "-" on a command line. */
      LoadResult loadStdin(void);

      /* Load a large file while it is shown (puzzlereader.h,
       * design/2026-12-07-incremental-loading-contract.md). beginLoad()
       * returns at once, LoadResult::opening set, and continueLoad() puts in
       * what was read since the last call:
       *
       *   Opening   nothing yet: the document is still the one before
       *   Reading   the document is the file's, as far as it is read: its
       *             shapes first, then each problem, its solutions behind it
       *   None      all of it is in, or the reading failed
       *
       * While it is not None the document is read only: edits, undo, redo,
       * save() and convert() change nothing and return false. The undo
       * history starts at the end. Everything runs on the caller's thread;
       * `wake` is called on another one when continueLoad() has something
       * to do, and must do no more than say so to the caller's thread.
       *
       * A version 3 puzzle is shown only when all of it is in. A file smaller
       * than setStageFrom() says loads at once, as load(). */
      enum class LoadPhase { None, Opening, Reading };
      LoadResult beginLoad(const std::filesystem::path & file, std::function<void()> wake = {});
      /* ... of a file as open() takes it: a PuzzleSolver3D file is imported */
      LoadResult beginOpen(const std::filesystem::path & file, std::function<void()> wake = {});
      /* The same from standard input, of any size: it has no loadProgress(),
       * and stays unsaved and without a file name, as loadStdin()'s */
      LoadResult beginLoadStdin(std::function<void()> wake = {});

      /* what changed, for the views */
      struct LoadStep {
        bool shown = false;               ///< the document is the new one
        unsigned int problemsBefore = 0;  ///< the problems from here on are new
        std::vector<unsigned int> solutionsOf;  ///< the problems with more solutions
        bool commentArrived = false;
        bool more = false;                ///< there was more than the budget had time for: call again
        bool done = false;                ///< the reading is over: the rest says how
        std::string error;                ///< why the file could not be read, for the user
        /** ... after it was shown: the document keeps what was read, see
         *  DocumentSession::incomplete(). Otherwise it is the one before. */
        bool incomplete = false;
        unsigned int skipped = 0;         ///< solutions that did not read, left out; the rest are in
        std::string skipError;            ///< what is wrong with the first of them, for the user
        bool containsStartedSearch = false;   ///< as in LoadResult
        bool showComment = false;             ///< as in LoadResult
      };
      /* Puts in what is ready, for about `budget`: one step more once it is
       * over, a batch of solutions at most. */
      LoadStep continueLoad(std::chrono::microseconds budget = std::chrono::milliseconds(8));

      /* Stops the reading, without waiting for input that does not come.
       * While Reading, the part read goes, and the document is a new, empty
       * one. */
      void cancelLoad(void);

      LoadPhase loadPhase(void) const { return phase; }
      bool readOnly(void) const { return phase != LoadPhase::None; }
      /* how far into the file the reading is, 0 to 1 */
      double loadProgress(void) const;

      /* The file could not be read to its end and the document holds what
       * came before, or it changed while it was read: save() is refused, as
       * is saveAs() to that same file, where it would replace what may still
       * be repaired. saveAs() to another file makes it an ordinary document. */
      bool incomplete(void) const { return partOfFile; }

      /* From which size on disk beginLoad() reads a file while it shows it,
       * a gzip file and any other; 2 and 5 MiB by default. */
      void setStageFrom(std::uintmax_t gzipBytes, std::uintmax_t plainBytes) {
        stageGzip = gzipBytes;
        stagePlain = plainBytes;
      }
      /* the threads that parse the solutions, from the next beginLoad() */
      void setLoadThreads(unsigned int threads) { loadThreads = threads; }

      /* Import a PuzzleSolver3D file; it becomes the document, unsaved and
       * without a file name, so the first Save asks where. (Legacy kept the
       * .puz name, and its Save wrote xmpuzzle over the imported file.)
       */
      LoadResult importPuzzleSolver3D(const std::filesystem::path & file);

      /* Convert the puzzle to another grid type (legacy cb_Convert): the
       * converted puzzle replaces this one, the undo history starts afresh and
       * the document counts as unsaved. False when the conversion fails, and
       * while readOnly(). */
      bool convert(gridType_c::gridType to);

      /* Write to fileName(). False when there is no name yet, the write
       * failed, readOnly() or incomplete(); the document stays modified then. When
       * copying over the file fails part way, *keptCopy (if given) receives
       * the kept copy's path.
       */
      bool save(std::filesystem::path * keptCopy = nullptr);

      /* Write to file (with ".xmpuzzle" appended when missing) and adopt it as
       * the document's name. On failure, while readOnly(), and to the file an
       * incomplete() document came from, neither the name nor the modified
       * state change; *keptCopy (if given) receives any kept copy's path.
       */
      bool saveAs(const std::filesystem::path & file, std::filesystem::path * keptCopy = nullptr);

      /* The name saveAs() will really write to. */
      static std::filesystem::path withPuzzleExtension(const std::filesystem::path & file);

      /* Unsaved changes, a stroke's too while its button is still down. */
      bool isModified(void) const;

      /* Unsaved, but not an undo step -- the comment, solver results. */
      void markModified(void);

      void setComment(const std::string & comment);

      /* The Puzzle workspace's selection around the undo step of an edit()
       * (puzzleHistory_c::beginStep, endStep). */
      void beginStep(const puzzleHistory_c::selection_t & selection, unsigned int coalesceKey = 0);
      void endStep(const puzzleHistory_c::selection_t & selection);

      /* Undo/redo. The result says which workspace and shape the change
       * belonged to, so the GUI can show it. A stroke that changed something
       * can be undone before it ends: undo() ends it first, which makes it a
       * step.
       */
      bool canUndo(void) const;
      bool canRedo(void) const;
      /* whether the undo / redo would drop solutions or a search state a
       * problem holds (the history keeps neither), for the warning before it */
      bool undoCostsSolutions(void) const { return hist->undoCostsSolutions(puz.get()); }
      bool redoCostsSolutions(void) const { return hist->redoCostsSolutions(puz.get()); }
      /* the disassemblies that turn pieces and the searches the undo / redo
       * takes, bringing back another play or bevel
       * (puzzleHistory_c::lostByUndo): asked about first, as the direct edit
       * asks; neither brings them back */
      puzzleHistory_c::modelLoss_t lostByUndo(void) const { return hist->lostByUndo(*puz); }
      puzzleHistory_c::modelLoss_t lostByRedo(void) const { return hist->lostByRedo(*puz); }
      puzzleHistory_c::undoResult_t undo(void);
      puzzleHistory_c::undoResult_t redo(void);

      /* Change the puzzle as one undo step of the given kind. f(puzzle_c &)
       * returns whether it changed anything; only then is the step recorded.
       * If f throws, the step is recorded all the same -- the change may be
       * half done, and undo must still reach the state before it -- and the
       * exception goes on. Returns what f returned. While readOnly() f is
       * not called, here and in the edits below.
       */
      template <class F> bool edit(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape, F && f) {
        if (readOnly())
          return false;
        endStroke();
        const long held = solutionsHeld();
        bool changed;
        try {
          changed = f(*puz);
        } catch (...) {
          record(kind, selectedShape);
          noteSolutionsLost(held);
          throw;
        }
        if (changed) {
          record(kind, selectedShape);
          noteSolutionsLost(held);
        }
        return changed;
      }

      /* An edit of shapes' voxels -- painting, a 3D click, the grid size, an
       * inspector task -- as edit(), naming the shapes f may change. A
       * problem that uses one of them whose voxels really changed loses its
       * solutions and search state, as legacy's changeShape() did; they are
       * kept in the undo step, so undo brings them back and redo drops them
       * again (PR 181 review: a saved file kept solutions that no longer fit
       * its pieces). Kept only while the history's memory budget has room
       * (keepsSolutionsOf); otherwise they are lost for good.
       */
      template <class F> bool editVoxels(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape,
                                         const std::vector<unsigned int> & shapes, F && f) {
        if (readOnly())
          return false;
        const ShapeCopies before = copyShapes(shapes);
        bool changed;
        /* the solutions go after the step is recorded (it holds none), so
         * edit() does not count what the step keeps as lost */
        try {
          changed = edit(kind, selectedShape, std::forward<F>(f));
        } catch (...) {
          keepDiscarded(discardChanged(before), true);   // the step was recorded all the same
          throw;
        }
        keepDiscarded(discardChanged(before), changed);
        return changed;
      }

      /* An edit of these shapes' voxels would keep the solutions it drops
       * in its undo step: they fit in the history's memory budget
       * (puzzleHistory_c::roomForSolutions), with what an open stroke holds.
       * True when there is nothing to drop. */
      bool keepsSolutionsOf(const std::vector<unsigned int> & shapes) const;

      /* A change to what problems ask for -- piece counts, the result,
       * groups, colour rules -- as edit(), naming the problems f changes;
       * f must not add, remove or move problems. Those problems lose their
       * solutions and search state, kept in the undo step as editVoxels()
       * keeps them; the same budget (keepsSolutionsOfProblems). */
      template <class F> bool editProblems(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape,
                                           const std::vector<unsigned int> & problems, F && f) {
        if (readOnly())
          return false;
        puzzleHistory_c::discarded_t taken = takeSolutions(problems);
        bool changed;
        try {
          changed = edit(kind, selectedShape, std::forward<F>(f));
        } catch (...) {
          keepDiscarded(std::move(taken), true);   // the step was recorded all the same
          throw;
        }
        keepDiscarded(std::move(taken), changed);
        return changed;
      }

      /* editProblems() would keep these problems' solutions in its step */
      bool keepsSolutionsOfProblems(const std::vector<unsigned int> & problems) const;

      /* Change the puzzle without an undo step, but as unsaved (solver
       * results; the comment goes through setComment()). */
      template <class F> void editWithoutUndo(F && f) {
        if (readOnly())
          return;
        f(*puz);
        markModified();
      }

      /* A stroke: a drag that paints (C08), one undo step however many
       * changes it makes. Between beginStroke() and endStroke(), strokeEdit(f)
       * changes the puzzle as edit() does, without a step of its own; the
       * stroke is recorded at its end if any of them changed anything. An
       * edit(), undo, redo or another document ends an open stroke first, so
       * what it painted so far is a step of its own and is never lost. A
       * save during a stroke splits it there: the part saved is one step, the
       * rest of the drag the next, so an undo back to the save reads clean.
       * Outside a stroke, strokeEdit() is an edit() of the stroke kind.
       * A stroke paints the shape it began on: what it changes discards the
       * solutions of the problems using that shape, kept in its step as
       * editVoxels() keeps them.
       */
      void beginStroke(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape);
      template <class F> bool strokeEdit(F && f) {
        if (!stroking) {
          if (strokeShape == puzzleHistory_c::NO_SHAPE)
            return edit(strokeKind, strokeShape, std::forward<F>(f));
          return editVoxels(strokeKind, strokeShape, { strokeShape }, std::forward<F>(f));
        }
        const long held = solutionsHeld();
        bool changed;
        try {
          changed = f(*puz);
        } catch (...) {
          markStrokeChanged();
          noteSolutionsLost(held);
          throw;
        }
        if (changed) {
          markStrokeChanged();
          noteSolutionsLost(held);
        }
        return changed;
      }
      /* true when the stroke changed the puzzle (an undo step was recorded) */
      bool endStroke(void);
      bool inStroke(void) const { return stroking; }
      /* an open stroke has changed the puzzle (it becomes a step at its end) */
      bool strokeChanged(void) const { return stroking && strokeDirty; }

      void setUndoDepth(unsigned int depth);

    private:

      /* an open stroke so far as one undo step, the stroke going on (a save) */
      void splitStroke(void);

      /* the stroke changed its shape: the solutions it invalidates go */
      void markStrokeChanged(void);

      /* copies of shapes before an edit (editVoxels), by index; made and
       * dropped out of line, so callers need not see voxel_c */
      struct ShapeCopies {
        std::vector<std::pair<unsigned int, std::unique_ptr<voxel_c>>> shapes;
        ShapeCopies(void);
        ~ShapeCopies(void);
        ShapeCopies(ShapeCopies &&) noexcept;
      };
      ShapeCopies copyShapes(const std::vector<unsigned int> & shapes) const;
      /* the solve records of the problems using a shape that no longer
       * matches its copy, or one of shapes, swapped out of them */
      puzzleHistory_c::discarded_t discardChanged(const ShapeCopies & before);
      puzzleHistory_c::discarded_t discardUsing(const std::vector<unsigned int> & shapes);
      /* the problems' solve records, taken out (editProblems) */
      puzzleHistory_c::discarded_t takeSolutions(const std::vector<unsigned int> & problems);
      /* into the step just recorded; with no step, back into the problems;
       * with no room in the history's budget, lost for good */
      void keepDiscarded(puzzleHistory_c::discarded_t && lost, bool recorded);

      /* the current state as one undo step */
      void record(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape);

      /* The history holds no solutions but the solve records a step keeps
       * (keepDiscarded), so undo cannot bring other lost ones back: the file
       * still has them, and an undo to the save must not read clean. The
       * records the history or an open stroke keeps count as held. */
      long solutionsHeld(void) const;
      void noteSolutionsLost(long heldBefore);

      /* what parsing a whole stream gives */
      LoadResult loadWhole(std::istream & in, const std::filesystem::path & file);
      LoadResult beginReading(std::unique_ptr<std::istream> in, const std::filesystem::path & file,
                              std::uintmax_t bytes, std::function<void()> wake);
      /* the event put into the document and what it changed into s; false
       * for the last one */
      bool applyRead(puzzleReader::event_t & e, LoadStep & s);
      bool startedSearch(void) const;

      /* the document p, in place of this one; a reading in progress stops */
      void adopt(std::unique_ptr<puzzle_c> p);

      /* the document p from here on; the one before is freed, a large one
       * on a thread: a hundred thousand solutions take most of a second */
      void replacePuzzle(std::unique_ptr<puzzle_c> p);

      std::unique_ptr<puzzle_c> puz;
      std::vector<std::future<void>> freeing;   // waited for at the end
      std::unique_ptr<puzzleHistory_c> hist;
      std::filesystem::path fname;
      LoadPhase phase = LoadPhase::None;
      std::unique_ptr<puzzleReader_c> reader;   // reads *puz: declared after it, so it goes first
      std::filesystem::path readerFile;         // its file, empty for standard input
      /* that file's size and time when the reading began: another program,
       * or window, may write it meanwhile */
      struct FileStamp {
        std::uintmax_t size = 0;
        std::filesystem::file_time_type time;
        bool operator==(const FileStamp &) const = default;
      };
      static std::optional<FileStamp> stampOf(const std::filesystem::path & file);
      std::optional<FileStamp> readerStamp;
      unsigned int readerSkipped = 0;
      std::string readerSkipError;
      bool partOfFile = false;
      std::uintmax_t stageGzip = 2 * 1024 * 1024;
      std::uintmax_t stagePlain = 5 * 1024 * 1024;
      unsigned int loadThreads = 1;
      bool stroking = false;
      bool strokeDirty = false;      // the open stroke changed something (hist has it too)
      puzzleHistory_c::discarded_t strokeLost;   // what the open stroke discarded, for its step
      puzzleHistory_c::actionKind_e strokeKind = puzzleHistory_c::AK_ENTITIES_GRID_PAINT;
      unsigned int strokeShape = puzzleHistory_c::NO_SHAPE;
  };
}

#endif
