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
#include "../lib/puzzlereader.h"
#include "../lib/voxel.h"

#include "../tools/cliargs.h"
#include "../tools/fileexists.h"
#include "../tools/gzstream.h"
#include "../tools/xml.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace btui {

  DocumentSession::DocumentSession(void) :
    puz(std::make_unique<puzzle_c>(std::make_unique<gridType_c>())),
    hist(std::make_unique<puzzleHistory_c>())
  {
    hist->reset(puz.get());
  }

  DocumentSession::~DocumentSession(void) = default;

  void DocumentSession::adopt(std::unique_ptr<puzzle_c> p) {
    reader.reset();                   // it reads the puzzle that goes, or would replace this one
    phase = LoadPhase::None;
    partOfFile = false;
    stroking = strokeDirty = false;   // the history starts afresh: the stroke goes with the old puzzle
    strokeLost.clear();
    replacePuzzle(std::move(p));
    hist->reset(puz.get());
  }

  void DocumentSession::replacePuzzle(std::unique_ptr<puzzle_c> p) {
    std::swap(puz, p);
    std::erase_if(freeing, [](const std::future<void> & f) {
      return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
    unsigned int solutions = 0;
    for (unsigned int k = 0; p && k < p->getNumberOfProblems(); k++)
      solutions += p->getProblem(k)->getNumberOfSavedSolutions();
    if (solutions > 1000)
      try {
        freeing.push_back(std::async(std::launch::async, [old = std::move(p)]() mutable { old.reset(); }));
      } catch (const std::system_error &) {
        // no thread to be had: it went with the function
      }
  }

  void DocumentSession::newDocument(gridType_c::gridType type) {
    adopt(std::make_unique<puzzle_c>(std::make_unique<gridType_c>(type)));
    fname.clear();
  }

  bool DocumentSession::startedSearch(void) const {
    for (unsigned int p = 0; p < puz->getNumberOfProblems(); p++)
      if (puz->getProblem(p)->getSolveState() == SS_SOLVING)
        return true;
    return false;
  }

  DocumentSession::LoadResult DocumentSession::loadWhole(std::istream & in, const std::filesystem::path & file) {
    LoadResult r;
    std::unique_ptr<puzzle_c> p;
    try {
      p = puzzle_c::load(in);
    }
    catch (newerFormatException_c & e) {
      r.error = e.what();   // a message for users already
      return r;
    }
    catch (xmlParserException_c & e) {
      r.error = std::string("load error: ") + e.what();
      return r;
    }
    adopt(std::move(p));
    fname = file;
    r.containsStartedSearch = startedSearch();
    r.showComment = puz->getCommentPopup();
    r.ok = true;
    return r;
  }

  /* the file open to read, or null and why not */
  static std::unique_ptr<std::istream> openToRead(const std::filesystem::path & file, std::string & error) {
    if (file.empty() || !fileExists(file)) {
      error = "The file does not exist.";
      return nullptr;
    }
    // openGzFile() can still fail after fileExists() passed: the file may
    // have gone in between, or may not be readable
    auto in = openGzFile(file);
    if (!in)
      error = "The file could not be opened.";
    return in;
  }

  DocumentSession::LoadResult DocumentSession::load(const std::filesystem::path & file) {
    LoadResult r;
    auto in = openToRead(file, r.error);
    if (!in)
      return r;
    return loadWhole(*in, file);
  }

  DocumentSession::LoadResult DocumentSession::loadUnnamed(std::istream & in) {
    LoadResult r = loadWhole(in, {});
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

  static bool isGzip(const std::filesystem::path & file) {
    std::ifstream in(file, std::ios::binary);
    return in.get() == 0x1f && in.get() == 0x8b;
  }

  DocumentSession::LoadResult DocumentSession::beginLoad(const std::filesystem::path & file, std::function<void()> wake) {
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec || size < (isGzip(file) ? stageGzip : stagePlain))
      return load(file);        // a missing file says so at once, too
    LoadResult r;
    auto in = openToRead(file, r.error);
    if (!in)
      return r;
    return beginReading(std::move(in), file, size, std::move(wake));
  }

  DocumentSession::LoadResult DocumentSession::beginLoadStdin(std::function<void()> wake) {
    LoadResult r;
    auto in = btcli::openStdinUnread(r.error);
    if (!in)
      return r;
    return beginReading(std::move(in), {}, 0, std::move(wake));
  }

  DocumentSession::LoadResult DocumentSession::beginReading(std::unique_ptr<std::istream> in,
                                                            const std::filesystem::path & file,
                                                            std::uintmax_t bytes, std::function<void()> wake) {
    const std::optional<FileStamp> stamp = stampOf(file);
    cancelLoad();
    endStroke();                // read only from here on
    puzzleReader::options_t o;
    o.threads = loadThreads;
    o.fileBytes = size_t(bytes);
    o.ready = std::move(wake);
    readerFile = file;
    readerStamp = stamp;
    readerSkipped = 0;
    readerSkipError.clear();
    reader = std::make_unique<puzzleReader_c>(std::move(in), std::move(o));
    phase = LoadPhase::Opening;
    LoadResult r;
    r.ok = r.opening = true;
    return r;
  }

  bool DocumentSession::applyRead(puzzleReader::event_t & e, LoadStep & s) {

    using puzzleReader::kind_e;

    if (e.kind == kind_e::SHELL) {
      // as adopt(), but for the reader, which goes on with this puzzle
      partOfFile = false;
      strokeLost.clear();
      replacePuzzle(std::move(e.shell));
      hist->reset(puz.get());
      fname = readerFile;
      phase = LoadPhase::Reading;
      s.shown = true;
      s.problemsBefore = 0;
      return true;
    }

    // before the document is shown there is nothing to put a FAILED into
    if (phase == LoadPhase::Reading)
      puzzleReader::apply(*puz, e);

    switch (e.kind) {
      case kind_e::SOLUTIONS:
        if (std::find(s.solutionsOf.begin(), s.solutionsOf.end(), e.problem) == s.solutionsOf.end())
          s.solutionsOf.push_back(e.problem);
        if (e.skipped && !readerSkipped)
          readerSkipError = "load error: " + e.skipWhy;
        readerSkipped += e.skipped;
        return true;
      case kind_e::PUZZLE_END:
        s.commentArrived = true;
        return true;
      case kind_e::SHELL:
      case kind_e::PROBLEM:
      case kind_e::PROBLEM_END:
        return true;
      case kind_e::DONE:
      case kind_e::FAILED:
        break;
    }

    s.done = true;
    s.skipped = readerSkipped;
    s.skipError = readerSkipError;
    if (const auto now = stampOf(readerFile); now && readerStamp && now != readerStamp)
      s.error = "The file was changed while it was read, so this may be part of the old one and part of the new. "
                "Open it again.";
    else if (e.kind == kind_e::FAILED)
      s.error = e.nothing && readerFile.empty() ? "no puzzle on standard input"
              : e.plain ? e.error : "load error: " + e.error;
    if (phase == LoadPhase::Reading) {   // else the document is the one before, as it was
      s.incomplete = partOfFile = !s.error.empty();
      hist->reset(puz.get());     // the arrival of its parts is no step
      if (fname.empty())
        hist->markModified();
      s.containsStartedSearch = startedSearch();
      s.showComment = puz->getCommentPopup();
    }
    phase = LoadPhase::None;
    return false;
  }

  std::optional<DocumentSession::FileStamp> DocumentSession::stampOf(const std::filesystem::path & file) {
    std::error_code ec;
    FileStamp s;
    if (file.empty())
      return std::nullopt;
    s.size = std::filesystem::file_size(file, ec);
    if (!ec)
      s.time = std::filesystem::last_write_time(file, ec);
    return ec ? std::nullopt : std::optional(s);
  }

  DocumentSession::LoadStep DocumentSession::continueLoad(std::chrono::microseconds budget) {
    LoadStep s;
    s.problemsBefore = puz->getNumberOfProblems();
    if (!reader)
      return s;
    const auto until = std::chrono::steady_clock::now() + budget;
    std::vector<puzzleReader::event_t> one;
    while (reader->take(one, 1)) {
      const bool goesOn = applyRead(one.front(), s);
      one.clear();
      if (!goesOn) {
        reader.reset();
        return s;
      }
      if (std::chrono::steady_clock::now() >= until) {
        s.more = reader->ready();
        break;
      }
    }
    return s;
  }

  void DocumentSession::cancelLoad(void) {
    if (phase == LoadPhase::Reading)
      newDocument(puz->getGridType()->getType());
    reader.reset();             // stops it, waits for its threads and drops what it read
    phase = LoadPhase::None;
  }

  double DocumentSession::loadProgress(void) const {
    return reader ? reader->progress() : 1.0;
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

  DocumentSession::LoadResult DocumentSession::beginOpen(const std::filesystem::path & file, std::function<void()> wake) {
    return isPuzzleSolver3D(file) ? importPuzzleSolver3D(file) : beginLoad(file, std::move(wake));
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
    if (readOnly())
      return false;
    puzzle_c * p = doConvert(puz.get(), to);
    if (!p)
      return false;
    const bool part = partOfFile;     // and so is what it is converted to
    adopt(std::unique_ptr<puzzle_c>(p));
    partOfFile = part;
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

  static bool sameFile(const std::filesystem::path & a, const std::filesystem::path & b) {
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) || a.lexically_normal() == b.lexically_normal();
  }

  bool DocumentSession::save(std::filesystem::path * keptCopy) {
    if (keptCopy)
      keptCopy->clear();
    // the file would lose what is not read yet, or could not be read
    if (fname.empty() || readOnly() || partOfFile)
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
    if (readOnly())
      return false;
    std::filesystem::path target = withPuzzleExtension(file);
    if (partOfFile && sameFile(target, fname))
      return false;
    splitStroke();
    if (!writePuzzle(*puz, target, keptCopy))
      return false;
    fname = target;
    partOfFile = false;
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
    if (readOnly() || comment == puz->getComment())
      return;
    puz->setComment(comment);
    hist->markModified();
  }

  bool DocumentSession::canUndo(void) const { return !readOnly() && (hist->canUndo() || strokeChanged()); }
  bool DocumentSession::canRedo(void) const { return !readOnly() && hist->canRedo(); }

  puzzleHistory_c::undoResult_t DocumentSession::undo(void) {
    if (readOnly())
      return { puzzleHistory_c::NO_SHAPE, puzzleHistory_c::TAB_ENTITIES };
    endStroke();
    const long held = solutionsHeld();
    const puzzleHistory_c::undoResult_t r = hist->undo(puz.get());
    noteSolutionsLost(held);
    return r;
  }

  puzzleHistory_c::undoResult_t DocumentSession::redo(void) {
    if (readOnly())
      return { puzzleHistory_c::NO_SHAPE, puzzleHistory_c::TAB_ENTITIES };
    endStroke();
    const long held = solutionsHeld();
    const puzzleHistory_c::undoResult_t r = hist->redo(puz.get());
    noteSolutionsLost(held);
    return r;
  }

  void DocumentSession::beginStep(const puzzleHistory_c::selection_t & selection, unsigned int coalesceKey) {
    if (!readOnly())
      hist->beginStep(selection, coalesceKey);
  }

  void DocumentSession::endStep(const puzzleHistory_c::selection_t & selection) {
    if (!readOnly())
      hist->endStep(selection);
  }

  long DocumentSession::solutionsHeld(void) const {
    long held = 0;
    for (unsigned int i = 0; i < puz->getNumberOfProblems(); i++) {
      const problem_c * pr = puz->getProblem(i);
      held += long(pr->getNumberOfSavedSolutions()) + (pr->getSolveState() == SS_UNSOLVED ? 0 : 1);
    }
    return held + hist->solutionsKept() + puzzleHistory_c::solutionsIn(strokeLost);
  }

  void DocumentSession::noteSolutionsLost(long heldBefore) {
    if (solutionsHeld() < heldBefore)
      hist->markModified();
  }

  void DocumentSession::beginStroke(puzzleHistory_c::actionKind_e kind, unsigned int selectedShape) {
    if (readOnly())
      return;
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
