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
#include "documentsession.h"

#include "../lib/converter.h"
#include "../lib/problem.h"
#include "../lib/ps3dloader.h"
#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include "../tools/cliargs.h"
#include "../tools/fileexists.h"
#include "../tools/xml.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <string_view>

namespace btui {

  DocumentSession::DocumentSession(void) :
    puz(std::make_unique<puzzle_c>(std::make_unique<gridType_c>())),
    hist(std::make_unique<puzzleHistory_c>())
  {
    hist->reset(puz.get());
  }

  DocumentSession::~DocumentSession(void) = default;

  void DocumentSession::adopt(std::unique_ptr<puzzle_c> p) {
    stroking = strokeDirty = false;   // the history starts afresh: the stroke goes with the old puzzle
    strokeLost.clear();
    puz = std::move(p);
    hist->reset(puz.get());
  }

  void DocumentSession::newDocument(gridType_c::gridType type) {
    adopt(std::make_unique<puzzle_c>(std::make_unique<gridType_c>(type)));
    fname.clear();
  }

  DocumentSession::LoadResult DocumentSession::load(const std::filesystem::path & file) {

    LoadResult r;

    if (file.empty() || !fileExists(file)) {
      r.error = "The file does not exist.";
      return r;
    }

    // openGzFile() can still fail after fileExists() passed: the file may
    // have gone in between, or may not be readable
    auto str = openGzFile(file);
    if (!str) {
      r.error = "The file could not be opened.";
      return r;
    }

    return read(*str, file);
  }

  DocumentSession::LoadResult DocumentSession::loadUnnamed(std::istream & in) {
    LoadResult r = read(in, {});
    if (r.ok)
      hist->markModified();
    return r;
  }

  DocumentSession::LoadResult DocumentSession::loadStdin(void) {

    LoadResult r;

    auto str = btcli::openStdin(r.error);
    if (!str)
      return r;

    return loadUnnamed(*str);
  }

  DocumentSession::LoadResult DocumentSession::read(std::istream & in, const std::filesystem::path & name) {

    LoadResult r;
    std::unique_ptr<puzzle_c> np;

    try {
      np = puzzle_c::load(in);
    }
    catch (newerFormatException_c & e) {
      r.error = e.what();   // a message for users already
      return r;
    }
    catch (xmlParserException_c & e) {
      r.error = std::string("load error: ") + e.what();
      return r;
    }

    for (unsigned int p = 0; p < np->getNumberOfProblems(); p++)
      if (np->getProblem(p)->getSolveState() == SS_SOLVING)
        r.containsStartedSearch = true;

    r.showComment = np->getCommentPopup();

    adopt(std::move(np));
    fname = name;
    r.ok = true;
    return r;
  }

  DocumentSession::LoadResult DocumentSession::importPuzzleSolver3D(const std::filesystem::path & file) {

    LoadResult r;

    std::ifstream in(file);
    if (!in) {
      r.error = "The file could not be opened.";
      return r;
    }

    auto np = loadPuzzlerSolver3D(&in);
    if (!np) {
      r.error = "Could not load puzzle, sorry!";
      return r;
    }

    // not under the .puz name: save() would write xmpuzzle over the source
    // file without asking; like convert(), the result counts as unsaved
    adopt(std::move(np));
    fname.clear();
    hist->markModified();
    r.ok = true;
    return r;
  }

  bool DocumentSession::isPuzzleSolver3D(const std::filesystem::path & file) {
    std::string ext = file.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext == ".puz";
  }

  DocumentSession::LoadResult DocumentSession::open(const std::filesystem::path & file) {
    return isPuzzleSolver3D(file) ? importPuzzleSolver3D(file) : load(file);
  }

  namespace {

    /* The text's root element is <puzzle>: past the byte order mark, white
     * space, the declaration, comments and a document type. */
    bool startsPuzzle(std::string_view s) {
      if (s.starts_with("\xEF\xBB\xBF"))
        s.remove_prefix(3);
      const std::string_view root = "<puzzle";
      while (true) {
        const size_t at = s.find_first_not_of(" \t\r\n");
        if (at == std::string_view::npos)
          return false;
        s.remove_prefix(at);
        const std::string_view end = s.starts_with("<!--") ? "-->" : s.starts_with("<?") ? "?>"
                                   : s.starts_with("<!") ? ">" : "";
        if (end.empty())
          return s.starts_with(root) && s.size() > root.size() &&
                 std::string_view(" \t\r\n/>").find(s[root.size()]) != std::string_view::npos;
        const size_t close = s.find(end);
        if (close == std::string_view::npos)
          return false;
        s.remove_prefix(close + end.size());
      }
    }
  }

  std::string DocumentSession::whyNotPuzzle(const std::filesystem::path & file) {

    std::error_code ec;
    if (std::filesystem::is_directory(file, ec))
      return "It is a folder.";
    if (!std::filesystem::exists(file, ec))
      return "The file does not exist.";

    if (isPuzzleSolver3D(file)) {
      // small: read whole
      try {
        DocumentSession probe;
        return probe.importPuzzleSolver3D(file).error;
      }
      catch (const std::exception &) {
        return "The file is damaged.";
      }
    }

    auto str = openGzFile(file);
    if (!str)
      return "The file could not be opened.";
    // comments may stand before the root element: room for long ones
    std::string head(64 * 1024, '\0');
    str->read(head.data(), std::streamsize(head.size()));
    head.resize(size_t(std::max<std::streamsize>(str->gcount(), 0)));
    if (head.empty())
      return "The file is empty or damaged.";
    return startsPuzzle(head) ? std::string() : "The file does not hold a puzzle.";
  }

  bool DocumentSession::isFile(const std::filesystem::path & file) const {
    std::error_code ec;
    return !fname.empty() && std::filesystem::equivalent(fname, file, ec) && !ec;
  }

  bool DocumentSession::convert(gridType_c::gridType to) {
    puzzle_c * p = doConvert(puz.get(), to);
    if (!p)
      return false;
    adopt(std::unique_ptr<puzzle_c>(p));
    hist->markModified();
    return true;
  }

  std::filesystem::path DocumentSession::withPuzzleExtension(const std::filesystem::path & file) {
    if (file.extension() == ".xmpuzzle")
      return file;
    std::filesystem::path out = file;
    out += ".xmpuzzle";
    return out;
  }

  /* puzzle_c::save writes to a copy first, so a failed save leaves the
   * file as it was; any error is a failed save here */
  static bool writePuzzle(const puzzle_c & p, const std::filesystem::path & file,
                          std::filesystem::path * keptCopy) {
    try {
      p.save(file, puzzleSaveFormat_e::Auto, keptCopy);
      return true;
    } catch (const std::exception &) {
      return false;
    }
  }

  bool DocumentSession::save(std::filesystem::path * keptCopy) {
    if (keptCopy)
      keptCopy->clear();
    if (fname.empty())
      return false;
    splitStroke();
    if (!writePuzzle(*puz, fname, keptCopy))
      return false;
    hist->markSaved();
    return true;
  }

  bool DocumentSession::saveAs(const std::filesystem::path & file, std::filesystem::path * keptCopy) {
    if (keptCopy)
      keptCopy->clear();
    std::filesystem::path target = withPuzzleExtension(file);
    splitStroke();
    if (!writePuzzle(*puz, target, keptCopy))
      return false;
    fname = target;
    hist->markSaved();
    return true;
  }

  bool DocumentSession::isModified(void) const { return hist->isModifiedFromSave() || strokeChanged(); }

  void DocumentSession::markModified(void) { hist->markModified(); }

  /* Legacy changed the comment without marking the puzzle modified, so an
   * edited comment could be lost without a prompt. The comment is part of
   * the file, so here it does mark it -- still without an undo step, as the
   * comment is not puzzle structure.
   */
  void DocumentSession::setComment(const std::string & comment) {
    if (comment == puz->getComment())
      return;
    puz->setComment(comment);
    hist->markModified();
  }

  bool DocumentSession::canUndo(void) const { return hist->canUndo() || strokeChanged(); }
  bool DocumentSession::canRedo(void) const { return hist->canRedo(); }

  puzzleHistory_c::undoResult_t DocumentSession::undo(void) {
    endStroke();
    const long held = solutionsHeld();
    const puzzleHistory_c::undoResult_t r = hist->undo(puz.get());
    noteSolutionsLost(held);
    return r;
  }

  puzzleHistory_c::undoResult_t DocumentSession::redo(void) {
    endStroke();
    const long held = solutionsHeld();
    const puzzleHistory_c::undoResult_t r = hist->redo(puz.get());
    noteSolutionsLost(held);
    return r;
  }

  void DocumentSession::beginStep(const puzzleHistory_c::selection_t & selection, unsigned int coalesceKey) {
    hist->beginStep(selection, coalesceKey);
  }

  void DocumentSession::endStep(const puzzleHistory_c::selection_t & selection) {
    hist->endStep(selection);
  }

  long DocumentSession::solutionsHeld(void) const {
    long held = 0;
    for (unsigned int i = 0; i < puz->getNumberOfProblems(); i++) {
      const problem_c * pr = puz->getProblem(i);
      held += long(pr->getNumberOfSavedSolutions()) + (pr->getSolveState() == SS_UNSOLVED ? 0 : 1) +
              pr->getNumberOfRatedSolutions();
    }
    return held + hist->solutionsKept() + puzzleHistory_c::solutionsIn(strokeLost);
  }

  void DocumentSession::noteSolutionsLost(long heldBefore) {
    if (solutionsHeld() < heldBefore)
      hist->markModified();
  }

  void DocumentSession::beginStroke(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape) {
    endStroke();
    stroking = true;
    strokeDirty = false;
    strokeKind = kind;
    strokeShape = selectedShape;
    hist->beginStroke(kind);
  }

  bool DocumentSession::endStroke(void) {
    if (!stroking)
      return false;
    stroking = false;
    strokeDirty = false;
    const bool took = hist->endStroke(puz.get(), strokeShape);
    keepDiscarded(std::move(strokeLost), took);
    strokeLost.clear();
    return took;
  }

  void DocumentSession::markStrokeChanged(void) {
    strokeDirty = true;
    hist->markStrokeDirty();
    if (strokeShape != puzzleHistory_c::NO_SHAPE)
      for (auto & l : discardUsing({ strokeShape }))
        strokeLost.push_back(std::move(l));
  }

  DocumentSession::ShapeCopies::ShapeCopies(void) = default;
  DocumentSession::ShapeCopies::~ShapeCopies(void) = default;
  DocumentSession::ShapeCopies::ShapeCopies(ShapeCopies &&) noexcept = default;

  DocumentSession::ShapeCopies DocumentSession::copyShapes(const std::vector<unsigned int> & shapes) const {
    ShapeCopies copies;
    copies.shapes.reserve(shapes.size());
    for (unsigned int s : shapes)
      if (s < puz->getNumberOfShapes())
        copies.shapes.emplace_back(s, std::unique_ptr<voxel_c>(puz->getGridType()->getVoxel(*puz->getShape(s))));
    return copies;
  }

  puzzleHistory_c::discarded_t DocumentSession::discardChanged(const ShapeCopies & before) {
    std::vector<unsigned int> changed;
    for (const auto & [s, copy] : before.shapes)
      if (s >= puz->getNumberOfShapes() || !(*puz->getShape(s) == *copy))
        changed.push_back(s);
    return discardUsing(changed);
  }

  puzzleHistory_c::discarded_t DocumentSession::discardUsing(const std::vector<unsigned int> & shapes) {
    puzzleHistory_c::discarded_t lost;
    if (shapes.empty())
      return lost;
    for (unsigned int k = 0; k < puz->getNumberOfProblems(); k++) {
      problem_c * pr = puz->getProblem(k);
      bool uses = false;
      for (unsigned int s : shapes)
        uses = uses || pr->usesShape(s);
      if (!uses)
        continue;
      /* an empty record too: it holds the place of what the problem had,
       * so that undo swaps out the solutions found after this edit and redo
       * brings them back (PR 213 review) */
      problem_c::solveRecord_t r;
      pr->swapSolveRecord(r);
      lost.emplace_back(k, std::move(r));
    }
    return lost;
  }

  puzzleHistory_c::discarded_t DocumentSession::takeSolutions(const std::vector<unsigned int> & problems) {
    puzzleHistory_c::discarded_t taken;
    for (unsigned int k : problems) {
      if (k >= puz->getNumberOfProblems())
        continue;
      problem_c::solveRecord_t r;   // an empty one too, as discardUsing()
      puz->getProblem(k)->swapSolveRecord(r);
      taken.emplace_back(k, std::move(r));
    }
    return taken;
  }

  void DocumentSession::keepDiscarded(puzzleHistory_c::discarded_t && lost, bool recorded) {
    if (lost.empty())
      return;
    if (recorded)
      switch (hist->keepDiscarded(std::move(lost))) {
        case puzzleHistory_c::KEPT:
          return;
        case puzzleHistory_c::NO_ROOM:
          // too big for the history: gone, and the file still has them
          if (std::any_of(lost.begin(), lost.end(), [](const auto & l) { return !l.second.empty(); }))
            hist->markModified();
          lost.clear();
          return;
        case puzzleHistory_c::NO_STEP:
          break;
      }
    // no step to keep them in: the edit changed nothing after all
    for (auto & [k, r] : lost)
      if (k < puz->getNumberOfProblems())
        puz->getProblem(k)->swapSolveRecord(r);
  }

  bool DocumentSession::keepsSolutionsOf(const std::vector<unsigned int> & shapes) const {
    size_t bytes = puzzleHistory_c::bytesIn(strokeLost);
    for (unsigned int k = 0; k < puz->getNumberOfProblems(); k++) {
      const problem_c * pr = puz->getProblem(k);
      if (std::any_of(shapes.begin(), shapes.end(), [pr](unsigned int s) { return pr->usesShape(s); }))
        bytes += sizeof(puzzleHistory_c::discarded_t::value_type) + pr->solveRecordBytes();
    }
    return puzzleHistory_c::roomForSolutions(bytes);
  }

  bool DocumentSession::keepsSolutionsOfProblems(const std::vector<unsigned int> & problems) const {
    size_t bytes = 0;
    for (unsigned int k : problems)
      if (k < puz->getNumberOfProblems())
        bytes += sizeof(puzzleHistory_c::discarded_t::value_type) + puz->getProblem(k)->solveRecordBytes();
    return puzzleHistory_c::roomForSolutions(bytes);
  }

  void DocumentSession::splitStroke(void) {
    if (!stroking)
      return;
    const puzzleHistory_c::actionKind_e kind = strokeKind;
    const unsigned int shape = strokeShape;
    endStroke();
    beginStroke(kind, shape);
  }

  void DocumentSession::record(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape) {
    hist->record(puz.get(), kind, selectedShape);
  }

  void DocumentSession::setUndoDepth(unsigned int depth) { hist->setMaxUndo(depth); }
}
