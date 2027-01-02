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
#include "puzzlereader.h"

#include "gridtype.h"
#include "problem.h"
#include "puzzle.h"
#include "solution.h"

#include "io/xmpuzzle_v3.h"

#include "../tools/gzstream.h"
#include "../tools/xml.h"

#include <pugixml.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <istream>
#include <mutex>
#include <streambuf>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

namespace puzzleReader {

  /* pugixml parses in place: the nodes point into the text */
  struct part_t {

    explicit part_t(std::string && xml) : text(std::move(xml)) {
      xmlLoadBufferInplace(text.data(), text.size(), doc, false);
    }

    part_t(const part_t &) = delete;
    part_t & operator=(const part_t &) = delete;

    pugi::xml_node root(void) const { return doc.document_element(); }

  private:

    std::string text;
    pugi::xml_document doc;
  };

  event_t::event_t(void) = default;
  event_t::event_t(kind_e k) : kind(k) {}
  event_t::~event_t(void) = default;
  event_t::event_t(event_t &&) noexcept = default;
  event_t & event_t::operator=(event_t &&) noexcept = default;
}

namespace {

  using puzzleReader::event_t;
  using puzzleReader::kind_e;
  using puzzleReader::part_t;

  /* unwinds a reading that was told to stop */
  struct stopped_t {};

  bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

  bool startsWith(std::string_view text, std::string_view start) { return text.substr(0, start.size()) == start; }

  /* The end of the markup that starts at text[lt] == '<', just past it: a
   * comment, a CDATA section, a processing instruction, or a tag, whose
   * quoted attribute values may hold a '>'. npos when the text ends first. */
  size_t markupEnd(std::string_view text, size_t lt, bool eof) {
    const std::string_view at = text.substr(lt);
    if (!eof && at.size() < 9)
      return std::string_view::npos;
    auto past = [&](std::string_view term, size_t from) {
      const size_t e = text.find(term, lt + from);
      return e == std::string_view::npos ? e : e + term.size();
    };
    if (startsWith(at, "<!--"))
      return past("-->", 4);
    if (startsWith(at, "<![CDATA["))
      return past("]]>", 9);
    // its end is not simply the next '>', and no puzzle file has one
    if (startsWith(at, "<!"))
      throw xmlParserException_c("a DOCTYPE is not supported");
    if (startsWith(at, "<?"))
      return past("?>", 2);
    char quote = 0;
    for (size_t p = lt + 1; p < text.size(); p++) {
      const char c = text[p];
      if (quote) {
        if (c == quote)
          quote = 0;
      } else if (c == '"' || c == '\'')
        quote = c;
      else if (c == '>')
        return p + 1;
    }
    return std::string_view::npos;
  }

  /* what a complete piece of markup is; the name is empty for anything but
   * a tag, and for an end tag with more than a name in it */
  struct tag_t {
    std::string_view name;
    bool close = false;
    bool selfClose = false;
  };

  tag_t parseTag(std::string_view tag) {
    tag_t t;
    if (tag.size() < 3 || tag[1] == '!' || tag[1] == '?')
      return t;
    t.close = tag[1] == '/';
    t.selfClose = !t.close && tag[tag.size() - 2] == '/';
    const size_t start = t.close ? 2 : 1;
    size_t p = start;
    while (p < tag.size() - 1 && tag[p] != '/' && !isSpace(tag[p]))
      p++;
    if (t.close)
      for (size_t q = p; q < tag.size() - 1; q++)
        if (!isSpace(tag[q]))
          return t;
    t.name = tag.substr(start, p - start);
    return t;
  }

  /* The value of an attribute of a complete start tag, its entities expanded
   * as in the whole file; empty when it has none */
  std::string attribute(std::string_view tag, bool selfClose, const char * name) {
    std::string text(tag);
    if (!selfClose)
      text.insert(text.size() - 1, "/");
    pugi::xml_document doc;
    return doc.load_buffer(text.data(), text.size(), pugi::parse_default, pugi::encoding_utf8)
      ? doc.document_element().attribute(name).value() : std::string();
  }

  /* some of a problem's solutions, as the file has them */
  struct batch_t {
    std::string xml;
    std::vector<size_t> ends;      // where each solution's end tag ends
    unsigned problem = 0;
    unsigned pieces = 0;
    const gridType_c * grid = nullptr;
  };

  /* ... and what became of them */
  struct parsed_t {
    std::vector<std::unique_ptr<solution_c>> solutions;
    unsigned elements = 0;         // the solutions in the batch
    unsigned skipped = 0;          // those left out
    unsigned firstSkipped = 0;     // the number in the batch of the first, from 1
    std::string why;               // and what is wrong with it
    bool turned = false;           // event_t::turned
  };

  // the solutions that start in a text that is no XML
  unsigned solutionTags(std::string_view text) {
    static constexpr std::string_view kStart = "<solution";
    unsigned n = 0;
    for (size_t at = 0; (at = text.find(kStart, at)) != std::string_view::npos;) {
      at += kStart.size();
      if (at < text.size() && (isSpace(text[at]) || text[at] == '>' || text[at] == '/'))
        n++;
    }
    return n;
  }

  /* strict: a solution that does not parse is an error, not left out */
  parsed_t parseBatch(batch_t & b, bool strict) {

    parsed_t out;
    out.solutions.reserve(b.ends.size());
    pugi::xml_document doc;

    // n of them, the first the one counted last
    auto skip = [&](const std::string & why, unsigned n = 1) {
      if (!out.skipped) {
        out.firstSkipped = out.elements;
        out.why = why;
      }
      out.skipped += n;
      out.elements += n - 1;
    };

    auto readAll = [&] {
      for (pugi::xml_node s = doc.first_child(); s; s = s.next_sibling()) {
        if (s.type() != pugi::node_element || std::strcmp(s.name(), "solution") != 0)
          continue;
        out.elements++;
        if (strict)
          out.solutions.push_back(std::make_unique<solution_c>(s, b.pieces, b.grid));
        else
          try {
            out.solutions.push_back(std::make_unique<solution_c>(s, b.pieces, b.grid));
          } catch (const std::exception & x) {
            skip(x.what());
          }
      }
    };

    // false when that part of the batch is no XML: what is wrong with it
    std::string text, wrong;
    auto readText = [&](size_t from, size_t to) {
      text.assign(b.xml, from, to - from);
      try {
        xmlLoadBufferInplace(text.data(), text.size(), doc, true);
      } catch (const xmlParserException_c & x) {
        wrong = x.what();
        return false;
      }
      readAll();
      return true;
    };

    if (strict) {
      xmlLoadBufferInplace(b.xml.data(), b.xml.size(), doc, true);
      readAll();
    } else if (!readText(0, b.xml.size())) {
      /* one of them is no XML: from the end of one to the end of the next */
      size_t from = 0;
      for (size_t i = 0; i <= b.ends.size(); i++) {
        const size_t to = i < b.ends.size() ? b.ends[i] : b.xml.size();
        if (b.xml.find('<', from) < to && !readText(from, to)) {
          out.elements++;
          // one without its end tag takes the next with it
          skip(wrong, std::max(1u, solutionTags(std::string_view(b.xml).substr(from, to - from))));
        }
        from = to;
      }
    }

    return out;
  }

  /* Cuts a saved puzzle into events.
   *
   * It follows the nesting of the elements by itself and hands what lies
   * between the cuts to pugixml, which checks it: the shell is everything in
   * front of the first <problems>, closed there; a problem's definition what
   * is in front of its first <solutions>, closed there; the rest of a
   * problem, and of the puzzle, what is left of the element without the
   * parts handed out. So an end tag that does not match, or an element left
   * open, is found as it is in the whole file. */
  class cutter_c {

  protected:

    explicit cutter_c(size_t batch) : batchBytes(std::max<size_t>(batch, 1)) {}
    virtual ~cutter_c() = default;

    /* the events in the file's order, the solutions as batches to parse.
     * bytes: the XML the event was made of */
    virtual void send(event_t && e, size_t bytes) = 0;
    virtual void emitBatch(batch_t && b) = 0;
    /* before each read of the stream, which may wait for its bytes, and
     * after it, with them; throw stopped_t. Between a read that comes back
     * late and didRead() nothing but the buffer is touched: the puzzle may
     * be gone (puzzleReader_c::stop) */
    virtual void willRead(void) {}
    virtual void didRead(size_t) {}

    /* to the end of the stream, DONE the last event. Throws
     * xmlParserException_c for what is wrong with the file */
    void run(std::istream & in, std::vector<char> && head);

    /* set before the first event, and not changed after */
    const std::optional<rotationGeometry::model_t> & puzzleModel(void) const { return model; }

    /* the FAILED event for a reading that ends now */
    event_t failure(const std::string & why) const {
      event_t e(kind_e::FAILED);
      e.error = why;
      e.nothing = eof && !damaged && !end && !rootSeen && puzzleText.empty();
      e.afterShell = shell != nullptr;
      e.cutShort = given;
      e.problem = problem;
      e.puzzleModel = model;
      return e;
    }

  private:

    /* The rest of the stream for the version 3 reader: each read of it is
     * told as the cutter's own are, so a stop ends it, and the progress
     * counts it. What is thrown in here the reader sees as a stream that
     * went bad. */
    class rest_c : public std::streambuf {

    public:

      rest_c(cutter_c & c, std::istream & s) : cutter(c), in(s), bytes(kRead) {}

    protected:

      int_type underflow() override {
        if (cutter.eof)
          return traits_type::eof();
        cutter.willRead();
        in.read(bytes.data(), std::streamsize(bytes.size()));
        const size_t got = size_t(in.gcount());
        if (in.bad())
          throw xmlParserException_c("stream read error");
        cutter.eof = got == 0 || in.eof();
        cutter.damaged = cutter.eof && gzDataDamaged(in);
        cutter.didRead(got);
        if (got == 0)
          return traits_type::eof();
        setg(bytes.data(), bytes.data(), bytes.data() + got);
        return traits_type::to_int_type(bytes[0]);
      }

    private:

      cutter_c & cutter;
      std::istream & in;
      std::vector<char> bytes;
    };

    /* p is at a version 3 puzzle's tag: it has a reader of its own, which
     * takes the rest of the stream, and the puzzle comes whole, as SHELL */
    void handOver(std::istream & in);

    /* one step: past a piece of markup, or a solution. False when it needs
     * more of the file than the buffer has */
    bool stepOutside(void);
    bool stepInside(void);

    void opened(const tag_t & tag, size_t tagEnd);
    bool startsV3(const tag_t & tag, std::string_view text) const;
    void closed(size_t tagEnd);
    void finish(void);

    void giveShell(bool wholeFile);
    void giveProblem(void);
    void endProblem(void);
    void endSolution(size_t tagEnd);
    void endSolutions(size_t tag, size_t tagEnd);
    void submit(void);

    void refill(std::istream & in);
    /* the bytes passed over, up to p, to where they go */
    void flush(void) {
      into->append(buf.data() + mark, p - mark);
      mark = p;
    }

    std::string_view view(void) const { return std::string_view(buf.data(), end); }

    // the buffer to start with, and one read of the stream
    static constexpr size_t kBuffer = 256 * 1024;
    static constexpr size_t kRead = 64 * 1024;

    const size_t batchBytes;

    /* buf[0, end): [mark, p) is passed over and not flushed, p is between
     * two pieces of markup */
    std::vector<char> buf;
    size_t mark = 0, p = 0, end = 0;
    bool eof = false;
    bool damaged = false;          // the stream ended there for that

    /* inside a <solutions>: buf[p, clean) was looked through for markup that
     * can hide an end tag, and had some (dirty) or not; no end tag starts in
     * buf[p, searched) */
    bool inside = false;
    bool dirty = false;
    size_t clean = 0, searched = 0;

    // where the bytes go: puzzleText, problemText or batch.xml
    std::string * into = &puzzleText;
    std::string puzzleText;        // the shell, then the rest of the puzzle
    std::string problemText;       // the definition, then the rest of the problem
    batch_t batch;

    /* an XML declaration can name an encoding (Latin-1): every part of the
     * file needs it to be read in it */
    std::string declaration;
    std::string rootTag, rootName;

    /* open elements: 1 in <puzzle>, 2 in <problems>, 3 in a <problem> */
    size_t depth = 0;
    bool rootSeen = false, inRoot = false, inProblems = false, inProblem = false;
    bool rootIsV2 = false;         // <puzzle version="2">, which may hold a version 3 puzzle
    bool v3Found = false;          // p is at a version 3 puzzle's tag

    puzzle_c * shell = nullptr;    // the SHELL event's, for problems and solutions to be made for
    std::optional<rotationGeometry::model_t> model;
    bool solutionsSeen = false;

    // the current problem, or the next
    unsigned problem = 0;
    bool shapesSeen = false;
    bool given = false;            // its PROBLEM event is made, its PROBLEM_END is not
    unsigned pieces = 0;
  };

  void cutter_c::refill(std::istream & in) {
    flush();
    const size_t keep = end - p;
    if (keep)
      std::memmove(buf.data(), buf.data() + p, keep);
    clean = dirty || clean < p ? 0 : clean - p;
    searched = dirty || searched < p ? 0 : searched - p;
    dirty = false;
    mark = p = 0;
    end = keep;
    // a long piece of markup is looked at again from its start each time
    if (buf.size() < kBuffer || end > buf.size() / 2)
      buf.resize(std::max(kBuffer, 2 * buf.size()));
    while (!eof && end < buf.size()) {
      willRead();
      in.read(buf.data() + end, std::streamsize(std::min(kRead, buf.size() - end)));
      const size_t got = size_t(in.gcount());
      if (in.bad())
        throw xmlParserException_c("stream read error");
      end += got;
      eof = got == 0 || in.eof();
      damaged = eof && gzDataDamaged(in);
      didRead(got);
    }
  }

  void cutter_c::run(std::istream & in, std::vector<char> && head) {
    buf = std::move(head);
    end = buf.size();
    while (true) {
      if (inside ? stepInside() : stepOutside()) {
        if (!v3Found)
          continue;
        handOver(in);
        return;
      }
      if (eof)
        break;
      refill(in);
    }
    finish();
  }

  void cutter_c::handOver(std::istream & in) {
    if (!eof)
      refill(in);                  // so `start` has the writer's name, for an error to say
    flush();
    std::string start = std::move(puzzleText);
    start.append(buf.data() + p, end - p);
    buf = std::vector<char>();

    rest_c buffer(*this, in);
    std::istream rest(&buffer);
    std::unique_ptr<puzzle_c> whole;
    try {
      whole = puzzle_c::loadV3Rest(start, rest, batchBytes);
    } catch (const std::exception &) {
      if (!damaged)
        throw;
    }
    if (damaged)                   // even with all the text there: it may be wrong
      throw xmlParserException_c("the compressed data is damaged");

    event_t e(kind_e::SHELL);
    e.shell = std::move(whole);
    send(std::move(e), 0);
    send(event_t(kind_e::PUZZLE_END), 0);
    send(event_t(kind_e::DONE), 0);
  }

  bool cutter_c::stepOutside(void) {
    const char * lt = end > p ? static_cast<const char *>(std::memchr(buf.data() + p, '<', end - p)) : nullptr;
    if (!lt) {
      p = end;
      return false;
    }
    p = size_t(lt - buf.data());
    const size_t e = markupEnd(view(), p, eof);
    if (e == std::string_view::npos)
      return false;
    const std::string_view text = view().substr(p, e - p);
    if (p == mark && puzzleText.empty() && !rootSeen && startsWith(text, "<?xml"))
      declaration = text;
    const tag_t tag = parseTag(text);
    if (tag.name.empty())
      p = e;
    else if (tag.close)
      closed(e);
    else
      opened(tag, e);
    return true;
  }

  /* a version 3 puzzle: the root, or in the version 2 envelope */
  bool cutter_c::startsV3(const tag_t & tag, std::string_view text) const {
    if (tag.name != "puzzle")
      return false;
    return depth == 0 ? !rootSeen && v3::isV3Version(attribute(text, tag.selfClose, "version"))
                      : depth == 1 && rootIsV2 && inRoot;
  }

  void cutter_c::opened(const tag_t & tag, size_t tagEnd) {

    const std::string_view text = view().substr(p, tagEnd - p);

    if (startsV3(tag, text)) {
      if (shell)
        throw xmlParserException_c("a version 3 puzzle must come before the problems of its envelope");
      v3Found = true;
      return;
    }

    if (depth == 0) {
      // only the first element of a file is read
      if (!rootSeen) {
        rootSeen = true;
        inRoot = !tag.selfClose;
        rootName = tag.name;
        rootTag = text;
        rootIsV2 = tag.name == "puzzle" && attribute(text, tag.selfClose, "version") == "2";
      }

    } else if (inRoot && depth == 1) {
      if (tag.name == "problems") {
        if (!shell) {
          flush();
          giveShell(false);
        }
        inProblems = !tag.selfClose;
      } else if (tag.name == "gridType" && solutionsSeen)
        // the solutions read so far point into the grid they were read with
        throw xmlParserException_c("the gridType must come before the solutions");

    } else if (inProblems && depth == 2 && tag.name == "problem") {
      flush();
      into = &problemText;
      problemText = declaration;
      shapesSeen = given = false;
      if (tag.selfClose) {
        p = tagEnd;
        flush();
        endProblem();
        return;
      }
      inProblem = true;

    } else if (inProblem && depth == 3) {
      if (tag.name == "shapes")
        shapesSeen = true;
      else if (tag.name == "solutions") {
        flush();
        mark = p = tagEnd;         // neither tag is in the problem's rest
        if (!tag.selfClose) {
          /* with the shapes read nothing more changes the piece count. Else
           * they may follow an empty <solutions>: see what is in it first */
          if (shapesSeen && !given)
            giveProblem();
          inside = true;
          into = &batch.xml;
          clean = searched = p;
          dirty = false;
        }
        return;
      }
    }

    if (!tag.selfClose)
      depth++;
    p = tagEnd;
  }

  void cutter_c::closed(size_t tagEnd) {
    p = tagEnd;
    if (depth > 0)
      depth--;
    if (inProblem && depth == 2) {
      flush();
      endProblem();
    } else if (depth == 1)
      inProblems = false;
    else if (depth == 0)
      inRoot = false;
  }

  /* Only where a solution, or the solutions, end. Text with no '!' and no
   * '?' in it holds no comment, CDATA section or processing instruction, and
   * no '<' stands in an attribute value of well-formed XML: every
   * "</solution" is an end tag then, and one search finds them. Other text is
   * taken a piece of markup at a time. */
  bool cutter_c::stepInside(void) {

    const char * const b = buf.data();

    if (clean < end) {
      const size_t from = std::max(clean, p);
      dirty = dirty || std::memchr(b + from, '!', end - from) || std::memchr(b + from, '?', end - from);
      clean = end;
    }

    if (dirty) {
      const char * lt = end > p ? static_cast<const char *>(std::memchr(b + p, '<', end - p)) : nullptr;
      if (!lt) {
        p = end;
        return false;
      }
      p = size_t(lt - b);
      const size_t e = markupEnd(view(), p, eof);
      if (e == std::string_view::npos)
        return false;
      const tag_t tag = parseTag(view().substr(p, e - p));
      if (tag.close && tag.name == "solution")
        endSolution(e);
      else if (tag.close && tag.name == "solutions")
        endSolutions(p, e);
      else
        p = e;
      return true;
    }

    static constexpr std::string_view kEnd = "</solution";
    static const std::boyer_moore_horspool_searcher<const char *> search(kEnd.data(), kEnd.data() + kEnd.size());

    searched = std::max(searched, p);
    const char * f = std::search(b + searched, b + end, search);
    if (f == b + end) {
      // it may end in the start of one
      searched = std::max(searched, end - std::min(end, kEnd.size() - 1));
      return false;
    }
    searched = size_t(f - b);
    size_t e = searched + kEnd.size();
    const bool all = e < end && b[e] == 's';
    if (all)
      e++;
    while (e < end && isSpace(b[e]))
      e++;
    if (e >= end)
      return false;
    if (b[e] != '>')
      searched += kEnd.size();     // a longer name
    else if (all)
      endSolutions(searched, e + 1);
    else
      endSolution(e + 1);
    return true;
  }

  void cutter_c::endSolution(size_t tagEnd) {
    p = tagEnd;
    flush();
    batch.ends.push_back(batch.xml.size());
    if (batch.xml.size() >= batchBytes)
      submit();
  }

  void cutter_c::endSolutions(size_t tag, size_t tagEnd) {
    p = tag;
    flush();
    mark = p = tagEnd;
    inside = false;
    into = &problemText;
    if (!batch.ends.empty() || batch.xml.find("<solution") != std::string::npos)
      submit();
    else {
      // no solution in it: only its XML counts
      pugi::xml_document doc;
      xmlLoadBufferInplace(batch.xml.data(), batch.xml.size(), doc, true);
      batch.xml.clear();
    }
  }

  void cutter_c::submit(void) {
    if (!given)
      giveProblem();
    solutionsSeen = true;
    batch.problem = problem;
    batch.pieces = pieces;
    batch.grid = shell->getGridType();
    const size_t size = batch.xml.size();
    batch_t b = std::exchange(batch, batch_t());
    // the next is about as large
    batch.xml.reserve(std::min(size + size / 8, 2 * batchBytes));
    emitBatch(std::move(b));
  }

  void cutter_c::giveShell(bool wholeFile) {
    const size_t bytes = puzzleText.size();
    if (!wholeFile)
      puzzleText += "</" + rootName + ">";
    const part_t part(std::move(puzzleText));
    auto made = std::make_unique<puzzle_c>(part.root());
    // made on first use and not guarded: made here, every thread only reads them
    made->getGridType()->getSymmetries();
    puzzleText = declaration + rootTag;

    event_t e(kind_e::SHELL);
    shell = made.get();
    e.shell = std::move(made);
    send(std::move(e), bytes);
  }

  void cutter_c::giveProblem(void) {
    const size_t bytes = problemText.size();
    if (inProblem)                 // else its end tag, or its only tag, is there
      problemText += "</problem>";
    const part_t part(std::move(problemText));
    auto made = std::make_unique<problem_c>(*shell, part.root());
    pieces = made->getNumberOfPieces();
    problemText = declaration + "<problem>";

    event_t e(kind_e::PROBLEM);
    e.problem = problem;
    e.definition = std::move(made);
    send(std::move(e), bytes);
    given = true;
  }

  void cutter_c::endProblem(void) {
    inProblem = false;
    into = &puzzleText;
    event_t e(kind_e::PROBLEM_END);
    size_t bytes = 0;
    if (given) {
      bytes = problemText.size();
      e.rest = std::make_unique<part_t>(std::move(problemText));
    } else
      giveProblem();
    e.problem = problem;
    e.puzzleModel = model;
    send(std::move(e), bytes);
    given = false;
    problem++;
  }

  void cutter_c::finish(void) {
    if (inside) {
      // the solutions that are whole are kept
      batch.xml.resize(batch.ends.empty() ? 0 : batch.ends.back());
      if (!batch.ends.empty())
        submit();
    }
    if (damaged)                   // even with all the text there: it may be wrong
      throw xmlParserException_c("the compressed data is damaged");
    if (inside)
      throw xmlParserException_c("unclosed <solutions> element");
    p = end;
    flush();
    if (!rootSeen && puzzleText.empty())
      throw xmlParserException_c("there is no puzzle in it");
    if (inProblem) {
      const part_t part(std::move(problemText));   // throws: it is not closed
      throw xmlParserException_c("unclosed <problem> element");
    }
    event_t e(kind_e::PUZZLE_END);
    size_t bytes = 0;
    if (!shell)
      giveShell(true);
    else {
      bytes = puzzleText.size();
      e.rest = std::make_unique<part_t>(std::move(puzzleText));
    }
    send(std::move(e), bytes);
    send(event_t(kind_e::DONE), 0);
  }

  /* apply(), but for a FAILED event; throws what is wrong */
  void applyOrThrow(puzzle_c & p, event_t & e) {
    switch (e.kind) {
      case kind_e::PROBLEM:
        bt_assert(e.problem == p.getNumberOfProblems());
        p.adoptLoadedProblem(std::move(e.definition));
        break;
      case kind_e::SOLUTIONS:
        p.getProblem(e.problem)->appendLoadedSolutions(e.solutions);
        break;
      case kind_e::PROBLEM_END:
        if (e.rest)
          p.getProblem(e.problem)->continueLoading(e.rest->root());
        break;
      case kind_e::PUZZLE_END:
        if (e.rest)
          p.continueLoading(e.rest->root());
        break;
      case kind_e::SHELL:
      case kind_e::DONE:
      case kind_e::FAILED:
        break;
    }
  }

  /* the events applied where they are made */
  class directLoad_c : public cutter_c {

  public:

    explicit directLoad_c(size_t batch) : cutter_c(batch) {}

    std::unique_ptr<puzzle_c> load(std::istream & in, std::vector<char> && head) {
      run(in, std::move(head));
      return std::move(puzzle);
    }

  protected:

    void send(event_t && e, size_t) override {
      if (e.kind == kind_e::SHELL)
        puzzle = std::move(e.shell);
      else {
        if (e.kind == kind_e::PROBLEM)
          turned = false;
        e.turned = turned;
        applyOrThrow(*puzzle, e);
      }
    }

    void emitBatch(batch_t && b) override {
      event_t e(kind_e::SOLUTIONS);
      e.problem = b.problem;
      parsed_t parsed = parseBatch(b, true);
      e.solutions = std::move(parsed.solutions);
      turned = turned || parsed.turned;
      applyOrThrow(*puzzle, e);
    }

  private:

    std::unique_ptr<puzzle_c> puzzle;
    bool turned = false;           // the current problem's solutions so far
  };
}

namespace puzzleReader {

  void apply(puzzle_c & p, event_t & e) {
    try {
      applyOrThrow(p, e);
    } catch (const std::exception & x) {
      event_t f(kind_e::FAILED);
      f.error = x.what();
      f.afterShell = true;
      f.cutShort = e.kind == kind_e::PROBLEM_END;
      f.problem = e.problem;
      f.puzzleModel = e.puzzleModel;
      f.turned = e.turned;
      e = std::move(f);
    }
  }

  std::unique_ptr<puzzle_c> load(std::istream & in, std::vector<char> && head, size_t batchBytes) {
    return directLoad_c(batchBytes).load(in, std::move(head));
  }
}

/* Shared with the reader's thread, which may still wait for its stream when
 * the reader goes (stop()). */
struct puzzleReader_c::state_t : private cutter_c {

  state_t(std::unique_ptr<std::istream> s, puzzleReader::options_t o) :
    cutter_c(o.batchBytes), options(std::move(o)), in(std::move(s)),
    gzip(dynamic_cast<igzstream *>(in.get())) {}

  void start(const std::shared_ptr<state_t> & self) {
    try {
      for (unsigned i = 0; i < options.threads; i++)
        parsers.emplace_back([this] { parse(); });
    } catch (const std::system_error &) {
      // fewer threads than asked for: the reader parses when there is none
    }
    worker = std::thread([self] { self->cut(); });
  }

  /* A read of a file is over in no time. One that waits for bytes that do
   * not come (a pipe whose other end sends none, a drive that is gone)
   * cannot be broken off: its thread is let go. It ends once the read comes
   * back, or with the program, and looks at nothing but this state then. */
  void stop(void) {
    bool abandon = false;
    {
      std::unique_lock<std::mutex> l(m);
      stopping = true;
      room.notify_all();
      work.notify_all();
      while (worker.joinable() && !cutAll && !abandon) {
        idle.wait(l, [&] { return cutAll || reading; });
        abandon = !idle.wait_for(l, kReadGrace, [&] { return cutAll || !reading; });
      }
    }
    if (abandon)
      worker.detach();
    if (worker.joinable())
      worker.join();
    for (std::thread & t : parsers)
      if (t.joinable())
        t.join();
    std::lock_guard<std::mutex> g(m);
    queued.clear();
    toParse.clear();
    held = 0;
    ended.store(true, std::memory_order_release);
  }

  size_t take(std::vector<event_t> & out, size_t max) {
    size_t n = 0;
    {
      std::lock_guard<std::mutex> g(m);
      for (; n < max && isReady(); n++) {
        slot_t & s = *queued.front();
        if (s.event.kind == kind_e::PROBLEM) {
          before = 0;
          turned = false;
        } else if (s.event.kind == kind_e::SOLUTIONS) {
          s.event.skipped = s.parsed.skipped;
          if (s.parsed.skipped)
            s.event.skipWhy = "solution " + std::to_string(before + s.parsed.firstSkipped) + " of problem " +
                              std::to_string(s.event.problem + 1) + ": " + s.parsed.why;
          s.event.solutions = std::move(s.parsed.solutions);
          before += s.parsed.elements;
          s.event.turned = s.parsed.turned;
          turned = turned || s.parsed.turned;
        } else
          s.event.turned = turned;
        held -= s.bytes;
        out.push_back(std::move(s.event));
        queued.pop_front();
      }
      announced = isReady();
    }
    if (n)
      room.notify_all();
    return n;
  }

  bool ready(void) {
    std::lock_guard<std::mutex> g(m);
    return isReady();
  }

  double progress(void) const {
    if (!options.fileBytes)
      return 0;
    return std::min(1.0, double(readBytes.load(std::memory_order_relaxed)) / double(options.fileBytes));
  }

private:

  /* an event in the file's order; one of solutions is there before they are
   * parsed. Everything in it is guarded by the mutex but the batch, which is
   * the parser's that took it from toParse */
  struct slot_t {
    event_t event;
    size_t bytes = 0;
    bool ready = false;
    bool dropped = false;          // behind a failure
    batch_t batch;
    parsed_t parsed;
  };

  bool isReady(void) const { return !queued.empty() && queued.front()->ready; }

  /* true when the front end is to be told, once the lock is released */
  bool announce(void) {
    if (announced || !isReady())
      return false;
    announced = true;
    return true;
  }

  void tell(bool call) const {
    if (call && options.ready)
      options.ready();
  }

  void push(std::shared_ptr<slot_t> s) {
    bool call = false;
    {
      std::unique_lock<std::mutex> l(m);
      room.wait(l, [&] { return stopping || failed || held == 0 || held + s->bytes <= options.pendingBytes; });
      if (stopping || failed)
        throw stopped_t();
      held += s->bytes;
      if (s->event.kind == kind_e::DONE || s->event.kind == kind_e::FAILED)
        ended.store(true, std::memory_order_release);
      if (!s->ready)
        toParse.push_back(s);
      queued.push_back(std::move(s));
      call = announce();
    }
    work.notify_one();
    tell(call);
  }

  void send(event_t && e, size_t bytes) override {
    auto s = std::make_shared<slot_t>();
    s->event = std::move(e);
    s->bytes = bytes;
    s->ready = true;
    push(std::move(s));
  }

  void emitBatch(batch_t && b) override {
    auto s = std::make_shared<slot_t>();
    s->event.kind = kind_e::SOLUTIONS;
    s->event.problem = b.problem;
    s->bytes = b.xml.size();
    s->batch = std::move(b);
    if (parsers.empty()) {
      s->parsed = parseBatch(s->batch, false);
      s->batch = batch_t();
      s->ready = true;
    }
    push(std::move(s));
  }

  void willRead(void) override {
    std::lock_guard<std::mutex> g(m);
    if (stopping || failed)
      throw stopped_t();
    reading = true;
    idle.notify_all();
  }

  void didRead(size_t got) override {
    const long long at = gzip ? gzip->rdbuf()->compressedOffset() : -1;
    if (at >= 0)
      readBytes.store(size_t(at), std::memory_order_relaxed);
    else if (!gzip)
      readBytes.fetch_add(got, std::memory_order_relaxed);
    std::lock_guard<std::mutex> g(m);
    reading = false;
    idle.notify_all();
    if (stopping || failed)
      throw stopped_t();
  }

  /* the reader's thread */
  void cut(void) {
    std::string why;
    bool plain = false;
    try {
      run(*in, {});
    } catch (const stopped_t &) {
      // stopped, or a parser failed, which has its own event
    } catch (const newerFormatException_c & x) {
      why = x.what();
      plain = true;
    } catch (const std::exception & x) {
      why = x.what();
    } catch (...) {
      why = "an unknown exception";
    }
    if (!why.empty())
      try {
        event_t e = failure(why);
        e.plain = plain;
        send(std::move(e), 0);
      } catch (...) {
      }
    {
      std::lock_guard<std::mutex> g(m);
      cutAll = true;
      idle.notify_all();
    }
    work.notify_all();
  }

  /* a parser's thread */
  void parse(void) {
    std::unique_lock<std::mutex> l(m);
    while (true) {
      work.wait(l, [&] { return stopping || cutAll || !toParse.empty(); });
      if (stopping || toParse.empty())
        return;
      std::shared_ptr<slot_t> s = std::move(toParse.front());
      toParse.pop_front();
      if (s->dropped)
        continue;
      l.unlock();

      parsed_t parsed;
      std::string why;
      try {
        parsed = parseBatch(s->batch, false);
      } catch (const std::exception & x) {
        why = x.what();
      } catch (...) {
        why = "an unknown exception";
      }
      s->batch = batch_t();        // its XML is not needed any more

      l.lock();
      s->parsed = std::move(parsed);
      s->ready = true;
      if (!why.empty() && !s->dropped)
        failAt(*s, why);
      const bool call = announce();
      l.unlock();
      tell(call);
      l.lock();
    }
  }

  /* the batch cannot be read at all: the reading ends there */
  void failAt(slot_t & s, const std::string & why) {
    s.event.kind = kind_e::FAILED;
    s.event.error = why;
    s.event.afterShell = s.event.cutShort = true;
    s.event.puzzleModel = puzzleModel();
    s.parsed = parsed_t();
    while (queued.back().get() != &s) {
      queued.back()->dropped = true;
      held -= queued.back()->bytes;
      queued.pop_back();
    }
    failed = true;
    ended.store(true, std::memory_order_release);
    room.notify_all();
  }

  // how long stop() waits for a read of the stream
  static constexpr std::chrono::milliseconds kReadGrace{50};

  const puzzleReader::options_t options;
  std::unique_ptr<std::istream> in;
  igzstream * const gzip;
  std::atomic<size_t> readBytes{0};

  std::mutex m;
  std::condition_variable room;    // for the reader: events taken
  std::condition_variable work;    // for the parsers: a batch, or none to come
  std::condition_variable idle;    // for stop(): `reading` or `cutAll` changed
  std::deque<std::shared_ptr<slot_t>> queued;
  std::deque<std::shared_ptr<slot_t>> toParse;
  size_t held = 0;                 // the queued events' bytes
  unsigned before = 0;             // the current problem's solutions in the events taken,
  bool turned = false;             // and whether one of them turns pieces
  bool announced = false;          // options.ready was called, and not all is taken
  bool stopping = false;
  bool failed = false;             // a parser failed: nothing comes behind it
  bool cutAll = false;             // the reader's thread makes no more batches
  bool reading = false;            // it is in a read of the stream

  std::vector<std::thread> parsers;
  std::thread worker;

public:

  std::atomic<bool> ended{false};
};

puzzleReader_c::puzzleReader_c(std::unique_ptr<std::istream> in, puzzleReader::options_t options) :
  state(std::make_shared<state_t>(std::move(in), std::move(options)))
{
  try {
    state->start(state);
  } catch (...) {
    state->stop();
    throw;
  }
}

puzzleReader_c::~puzzleReader_c(void) {
  stop();
}

void puzzleReader_c::stop(void) { state->stop(); }

size_t puzzleReader_c::take(std::vector<event_t> & out, size_t max) { return state->take(out, max); }

bool puzzleReader_c::ready(void) const { return state->ready(); }

bool puzzleReader_c::finished(void) const { return state->ended.load(std::memory_order_acquire); }

double puzzleReader_c::progress(void) const { return state->progress(); }
