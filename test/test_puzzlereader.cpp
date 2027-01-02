#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "lib/io/xmpuzzle_v3_bridge.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/puzzlereader.h"
#include "lib/solution.h"
#include "tools/gzstream.h"
#include "tools/xml.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

/* The reading in events (puzzlereader.h): applied in order they give the
 * puzzle loading the file whole gives, whatever the threads and the size of
 * the batches; what is wrong with a file ends them with FAILED, and what
 * came before stays. */

using puzzleReader::event_t;
using puzzleReader::kind_e;
using puzzleReader::options_t;

namespace {

  std::string gunzip(const std::string & file) {
    auto in = openGzFile(file.c_str());
    REQUIRE(in);
    return std::string(std::istreambuf_iterator<char>(*in), {});
  }

  std::unique_ptr<std::istream> fromText(const std::string & text) {
    return std::make_unique<std::istringstream>(text);
  }

  std::string saved(const puzzle_c & p) {
    std::ostringstream out;
    p.save(out);
    return out.str();
  }

  std::string savedV3(const puzzle_c & p, v3::Envelope envelope = v3::Envelope::V2) {
    std::ostringstream out;
    v3::writeV3(p, out, envelope);
    return out.str();
  }

  /* all of the text parsed at once */
  std::unique_ptr<puzzle_c> whole(const std::string & text) {
    std::istringstream in(text);
    return puzzle_c::load(in, 0);
  }

  std::string whyNotWhole(const std::string & text) {
    try {
      whole(text);
    } catch (const xmlParserException_c & e) {
      return e.what();
    }
    return {};
  }

  /* a document that events are applied to, as a front end does */
  struct document {
    std::unique_ptr<puzzle_c> puzzle;
    std::vector<kind_e> kinds;
    unsigned skipped = 0;
    std::string skipWhy;
    std::string error;
    bool nothing = false;
    bool afterShell = false;
    bool plain = false;
    bool ended = false;

    void apply(event_t & e) {
      REQUIRE_FALSE(ended);
      if (e.kind == kind_e::SHELL) {
        REQUIRE_FALSE(puzzle);
        puzzle = std::move(e.shell);
      } else if (puzzle)
        puzzleReader::apply(*puzzle, e);
      kinds.push_back(e.kind);
      if (e.skipped && !skipped)
        skipWhy = e.skipWhy;
      skipped += e.skipped;
      if (e.kind == kind_e::FAILED) {
        error = e.error;
        nothing = e.nothing;
        afterShell = e.afterShell;
        plain = e.plain;
      }
      ended = e.kind == kind_e::DONE || e.kind == kind_e::FAILED;
    }

    unsigned solutions(void) const {
      unsigned n = 0;
      for (unsigned k = 0; puzzle && k < puzzle->getNumberOfProblems(); k++)
        n += puzzle->getProblem(k)->getNumberOfSavedSolutions();
      return n;
    }
  };

  const auto kPatience = std::chrono::seconds(60);

  /* up to `most` events, or to the last */
  void readInto(puzzleReader_c & r, document & d, size_t most = SIZE_MAX) {
    const auto until = std::chrono::steady_clock::now() + kPatience;
    std::vector<event_t> events;
    while (!d.ended && d.kinds.size() < most && std::chrono::steady_clock::now() < until) {
      if (!r.take(events, 1)) {
        std::this_thread::sleep_for(std::chrono::microseconds(100));
        continue;
      }
      d.apply(events.front());
      events.clear();
    }
    REQUIRE((d.ended || d.kinds.size() == most));
  }

  options_t with(unsigned threads, size_t batch) {
    options_t o;
    o.threads = threads;
    o.batchBytes = batch;
    return o;
  }

  document read(const std::string & text, unsigned threads = 0, size_t batch = 1) {
    document d;
    puzzleReader_c r(fromText(text), with(threads, batch));
    readInto(r, d);
    r.stop();
    return d;
  }

  const std::pair<unsigned, size_t> kWays[] = { { 0, 1 }, { 0, 512 * 1024 }, { 1, 4096 }, { 3, 1 },
                                                { 8, 512 * 1024 }, { 8, size_t(1) << 40 } };

  /* a stream that hands out its bytes slowly, 4 KiB at a time */
  struct slowBuf : std::streambuf {
    std::string text;
    size_t at = 0;
    std::chrono::microseconds pause;
    slowBuf(std::string t, std::chrono::microseconds p) : text(std::move(t)), pause(p) {}
    int_type underflow() override {
      if (at >= text.size())
        return traits_type::eof();
      std::this_thread::sleep_for(pause);
      const size_t n = std::min<size_t>(4096, text.size() - at);
      setg(text.data() + at, text.data() + at, text.data() + at + n);
      at += n;
      return traits_type::to_int_type(*gptr());
    }
  };
  struct slowStream : std::istream {
    slowBuf buf;
    slowStream(std::string t, std::chrono::microseconds p) : std::istream(nullptr), buf(std::move(t), p) { rdbuf(&buf); }
  };

  /* a stream that waits for its bytes after the first, until it is let go */
  struct stalledBuf : std::streambuf {
    std::string text;
    std::shared_future<void> go;
    std::atomic<bool> waits{false};
    bool given = false;
    stalledBuf(std::string t, std::shared_future<void> g) : text(std::move(t)), go(std::move(g)) {}
    int_type underflow() override {
      if (!given && !text.empty()) {
        given = true;
        setg(text.data(), text.data(), text.data() + text.size());
        return traits_type::to_int_type(*gptr());
      }
      waits = true;
      go.wait();
      return traits_type::eof();
    }
  };
  struct stalledStream : std::istream {
    stalledBuf buf;
    std::promise<void> & gone;
    stalledStream(std::string t, std::shared_future<void> go, std::promise<void> & g) :
      std::istream(nullptr), buf(std::move(t), std::move(go)), gone(g) { rdbuf(&buf); }
    ~stalledStream() override { gone.set_value(); }
  };

  /* the example with the most solutions, as text */
  std::string sixPieceBurrs() { return gunzip("examples/SolidSixPieceBurrs.xmpuzzle"); }

  /* the same with its solutions sixteen times over */
  std::string manySolutions() {
    std::string t = sixPieceBurrs();
    const size_t b = t.find("<solutions>") + 11;
    const size_t e = t.find("</solutions>");
    const std::string body = t.substr(b, e - b);
    std::string more;
    for (int i = 0; i < 16; i++)
      more += body;
    t.replace(b, e - b, more);
    return t;
  }

  const std::string kGrid = "<gridType type=\"0\"/>";
  const std::string kShapes = "<colors/><shapes><voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes>";
  const std::string kParts = "<shapes><shape id=\"0\" count=\"1\"/></shapes><result id=\"0\"/>";
  const std::string kSolution = "<solution><assembly>0 0 0 0</assembly></solution>";
  const std::string kStash = "<stashedAssemblies><assembly>0 0 0 0</assembly></stashedAssemblies>";

  std::string puzzleOf(const std::string & content) { return "<puzzle version=\"2\">" + content + "</puzzle>"; }
  std::string problemOf(const std::string & content) { return "<problem state=\"0\">" + content + "</problem>"; }
  std::string oneProblem(const std::string & content) {
    return puzzleOf(kGrid + kShapes + "<problems>" + problemOf(content) + "</problems><comment>c</comment>");
  }

  /* every way of reading the text gives the puzzle the whole text gives */
  void checkSame(const std::string & text) {
    const std::string want = saved(*whole(text));
    for (auto [threads, batch] : kWays) {
      INFO(threads << " threads, batches of " << batch);
      const document d = read(text, threads, batch);
      CHECK(d.error == "");
      CHECK(d.skipped == 0);
      REQUIRE(d.kinds.back() == kind_e::DONE);
      CHECK(saved(*d.puzzle) == want);
    }
    for (size_t threshold : { size_t(1), size_t(1000) }) {
      std::istringstream in(text);
      CHECK(saved(*puzzle_c::load(in, threshold)) == want);
    }
  }
}

TEST_CASE("puzzle reader: the events give the puzzle the whole load gives", "[puzzlereader][parallel]") {
  int read = 0;
  for (const auto & e : std::filesystem::directory_iterator("examples")) {
    if (e.path().extension() != ".xmpuzzle")
      continue;
    INFO(e.path().string());
    checkSame(gunzip(e.path().string()));
    read++;
  }
  CHECK(read > 10);
}

TEST_CASE("puzzle reader: the events come in the file's order", "[puzzlereader][parallel]") {
  using enum kind_e;
  const std::string text = puzzleOf(kGrid + kShapes + "<problems>" +
      problemOf(kParts + "<solutions>" + kSolution + kSolution + "</solutions>" + kStash) +
      problemOf(kParts) + "<problem/>" +
      problemOf(kParts + "<solutions>" + kSolution + "</solutions>") + "</problems><comment>c</comment>");
  for (unsigned threads : { 0, 1, 4 })
    CHECK(read(text, threads).kinds == std::vector<kind_e>{ SHELL, PROBLEM, SOLUTIONS, SOLUTIONS, PROBLEM_END,
                                                            PROBLEM, PROBLEM_END, PROBLEM, PROBLEM_END,
                                                            PROBLEM, SOLUTIONS, PROBLEM_END, PUZZLE_END, DONE });
  checkSame(text);
}

TEST_CASE("puzzle reader: unusual files read as loading them whole reads them", "[puzzlereader][parallel]") {
  const std::string solved = "<solutions>" + kSolution + "</solutions>";
  SECTION("no problems, or nothing but a root") {
    checkSame(puzzleOf(kGrid + kShapes + "<comment popup=\"\">c</comment>"));
    checkSame(puzzleOf(kGrid + kShapes + "<problems/><comment/>"));
    checkSame("<puzzle version=\"2\"/>");
    checkSame(puzzleOf("<problems/>"));
  }
  SECTION("markup in comments, CDATA sections, processing instructions and attributes") {
    const std::string decoy = "<!-- </solution></solutions> --><?x </solutions>?><x a=\"</solutions>\" b='>'/>";
    checkSame(oneProblem(kParts + "<solutions>" + decoy + kSolution + decoy + kSolution + decoy + "</solutions>"));
    checkSame("<?xml version=\"1.0\"?><!-- <problems> -->" +
              oneProblem("<!-- <solutions> -->" + kParts + solved + "<!-- </problem> -->"));
    checkSame(oneProblem(kParts + "<solutions><solution><assembly>0 <![CDATA[0 0]]> 0</assembly></solution></solutions>"));
  }
  SECTION("spaces in the end tags, and longer names") {
    checkSame(oneProblem(kParts + "<solutions ><solution ><assembly>0 0 0 0</assembly></solution\n ><solutionx>"
                         "</solutionx><solutionsx></solutionsx></solutions\t></problem  ><problem>"));
  }
  SECTION("several solutions nodes, empty ones, and ones in front of the shapes") {
    checkSame(oneProblem(kParts + solved + "<bitmap/>" + solved + "<solutions/>" + kStash));
    checkSame(oneProblem("<solutions/><solutions></solutions><solutions><!-- c --><x/></solutions>" + kParts + solved));
    checkSame(oneProblem("<solutions>\n</solutions>" + kParts));
  }
  SECTION("what a problem has behind its solutions") {
    checkSame(oneProblem("<shapes><shape id=\"0\"/></shapes>" + solved +
                         "<result id=\"0\"/><bitmap><pair piece=\"1\" result=\"1\"/></bitmap>"));
    checkSame(oneProblem("<shapes><shape id=\"0\"/></shapes>" + solved + "<result id=\"7\"/>"));
  }
  SECTION("what a puzzle has behind its problems") {
    checkSame(puzzleOf("<comment>a</comment>" + kShapes + "<problems>" + problemOf(kParts + solved) +
                       "<other/></problems><problems>" + problemOf(kParts) + "</problems>" + kShapes +
                       "<colors><color red=\"1\" green=\"2\" blue=\"3\"/></colors><comment>b</comment>"));
  }
  SECTION("elements of the same names elsewhere, and a second root") {
    checkSame(puzzleOf("<x><problems><problem/></problems><gridType type=\"3\"/></x>" + kGrid + kShapes + "<problems><x>" +
                       problemOf(kParts) + "</x>" + problemOf("<x>" + solved + "</x>" + kParts) + "</problems>") +
              puzzleOf("<problems><problem/></problems>"));
  }
  SECTION("an encoding named in the XML declaration") {
    const std::string name = "<problem name=\"M\xfcller\">" + kParts + solved + "</problem>";
    const std::string text = "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>" +
        puzzleOf(kGrid + kShapes + "<problems>" + name + "</problems><comment>f\xfcr</comment>");
    CHECK(whole(text)->getProblem(0)->getName() == "M\xc3\xbcller");
    checkSame(text);
  }
}

TEST_CASE("puzzle reader: a solution that does not read is left out, and counted", "[puzzlereader][parallel]") {
  const std::string good = sixPieceBurrs();
  std::string broken = good, without = good;
  auto drop = [&](size_t at) {
    const size_t b = without.rfind("<solution", at);
    without.erase(b, without.find("</solution>", at) + 11 - b);
  };
  drop(without.rfind("<assembly>"));
  drop(without.find("<assembly>"));

  SECTION("its numbers are none") {
    broken.insert(broken.rfind("<assembly>") + 10, "q");
    broken.insert(broken.find("<assembly>") + 10, "q");
  }
  SECTION("it is no XML") {
    broken.replace(broken.rfind("<assembly>"), 10, "<assembl!>");
    broken.replace(broken.find("<assembly>"), 10, "<assembl!>");
  }
  const std::string want = saved(*whole(without));
  for (auto [threads, batch] : kWays) {
    INFO(threads << " threads, batches of " << batch);
    const document d = read(broken, threads, batch);
    CHECK(d.error == "");
    CHECK(d.skipped == 2);
    CHECK_THAT(d.skipWhy, Catch::Matchers::StartsWith("solution 1 of problem 1: Xml Parser Exception"));
    CHECK(saved(*d.puzzle) == want);
  }
  // one without its end tag takes the next with it: both are counted
  for (auto [threads, batch] : kWays) {
    INFO(threads << " threads, batches of " << batch);
    const document lost = read(oneProblem(kParts + "<solutions>" + kSolution + "<solution><assembly>0 0 0 0</assembly>" +
                                          kSolution + "<solution><assembly>q</assembly></solution>" + kSolution +
                                          "</solutions>"), threads, batch);
    CHECK(lost.error == "");
    CHECK(lost.skipped == 3);
    CHECK_THAT(lost.skipWhy, Catch::Matchers::StartsWith("solution 2 of problem 1: "));
    CHECK(lost.solutions() == 2);
  }
  // loading it on the calling thread takes all or nothing
  std::istringstream in(broken);
  CHECK_THROWS_AS(puzzle_c::load(in, 64), xmlParserException_c);

  // the number is the problem's, over its batches and its solutions nodes
  const std::string bad = "<solution><assembly>q</assembly></solution>";
  const document d = read(puzzleOf(kGrid + kShapes + "<problems>" + problemOf(kParts + "<solutions>" + kSolution + "</solutions>") +
      problemOf(kParts + "<solutions>" + kSolution + kSolution + "</solutions><solutions>" + kSolution + bad + bad +
                "</solutions>") + "</problems>"), 2);
  CHECK(d.skipped == 2);
  CHECK_THAT(d.skipWhy, Catch::Matchers::StartsWith("solution 4 of problem 2: "));
  CHECK(d.solutions() == 4);
}

TEST_CASE("puzzle reader: what is wrong in front of the problems shows nothing", "[puzzlereader][parallel]") {
  const std::string problems = "<problems>" + problemOf(kParts) + "</problems>";
  for (const std::string & text : {
         std::string(), std::string("no puzzle"), std::string("<other version=\"2\"><problems/></other>"),
         "<puzzle>" + kGrid + kShapes + problems + "</puzzle>", "<puzzle version=\"9\">" + kGrid + problems + "</puzzle>",
         puzzleOf("<gridType type=\"99\"/>" + problems), puzzleOf(kShapes + kGrid + problems),
         puzzleOf(kGrid + "<shapes><voxel></x></shapes>" + problems), puzzleOf(kGrid + "</puzzle>" + problems),
         puzzleOf(kGrid + kShapes + "<colors x=>" + problems) }) {
    INFO(text);
    const std::string why = whyNotWhole(text);
    REQUIRE_FALSE(why.empty());
    for (unsigned threads : { 0, 2 }) {
      const document d = read(text, threads);
      CHECK(d.kinds == std::vector<kind_e>{ kind_e::FAILED });
      CHECK(d.error == why);
      CHECK_FALSE(d.afterShell);
    }
    std::istringstream in(text);
    CHECK_THROWS_AS(puzzle_c::load(in, 1), xmlParserException_c);
  }
}

TEST_CASE("puzzle reader: what is wrong later keeps what was read", "[puzzlereader][parallel]") {
  const std::string solutions = "<solutions>" + kSolution + kSolution;
  const std::string start = "<puzzle version=\"2\">" + kGrid + kShapes + "<problems>" + problemOf(kParts);
  struct wrong_t {
    std::string text;
    unsigned problems, solutions;    // what is kept
  };
  for (const wrong_t & w : {
         wrong_t{ start + "<problem><result/></problem></problems></puzzle>", 1, 0 },
         wrong_t{ start + "<problem></problems></puzzle>", 1, 0 },
         wrong_t{ start + "<problem>" + kParts, 1, 0 },
         wrong_t{ start + "<problem>" + kParts + solutions, 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "<solution><assembly>0 0", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions>", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions></x></problems></puzzle>", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions>" + kParts + "</problem></problems></puzzle>", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions><stashedAssemblies><assembly>q</assembly>"
                  "</stashedAssemblies></problem></problems></puzzle>", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions></problem></problems>", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions></problem></problems>" + kGrid + "</puzzle>", 2, 2 },
         wrong_t{ start + "<problem>" + kParts + solutions + "</solutions></problem></problems></x>", 2, 2 },
       }) {
    INFO(w.text.substr(start.size()));
    REQUIRE_FALSE(whyNotWhole(w.text).empty());
    for (auto [threads, batch] : kWays) {
      INFO(threads << " threads, batches of " << batch);
      const document d = read(w.text, threads, batch);
      CHECK(d.kinds.back() == kind_e::FAILED);
      CHECK_FALSE(d.error.empty());
      CHECK(d.afterShell);
      REQUIRE(d.puzzle);
      CHECK(d.puzzle->getNumberOfProblems() == w.problems);
      CHECK(d.solutions() == w.solutions);
      CHECK_NOTHROW(whole(saved(*d.puzzle)));       // it can be saved and read again
    }
    std::istringstream in(w.text);
    CHECK_THROWS_AS(puzzle_c::load(in, 1), xmlParserException_c);
  }
}

TEST_CASE("puzzle reader: a file cut off anywhere fails, and never crashes", "[puzzlereader][parallel]") {
  const std::string text = "<?xml version=\"1.0\"?>" +
      oneProblem(kParts + "<solutions><!-- c -->" + kSolution + kSolution + "</solutions>" + kStash);
  for (size_t n = 0; n < text.size(); n++) {
    INFO(text.substr(0, n));
    const document d = read(text.substr(0, n), n % 3);
    CHECK(d.kinds.back() == kind_e::FAILED);
    CHECK(d.afterShell == (d.puzzle != nullptr));
    CHECK(d.nothing == (n == 0));
  }
  CHECK_FALSE(read(" ").nothing);
  CHECK_THAT(read("").error, Catch::Matchers::ContainsSubstring("there is no puzzle in it"));
}

TEST_CASE("puzzle reader: it can be stopped at every event", "[puzzlereader][stop][parallel]") {
  const std::string text = sixPieceBurrs();
  const auto all = whole(text);
  const size_t batch = 16 * 1024;
  const size_t events = read(text, 0, batch).kinds.size();
  REQUIRE(events > 10);
  for (unsigned threads : { 0, 3 })
    for (size_t n = 0; n <= events; n++) {
      document d;
      {
        puzzleReader_c r(fromText(text), with(threads, batch));
        readInto(r, d, n);
        if (n % 2)
          r.stop();
        std::vector<event_t> after;
        if (n % 2) {
          CHECK(r.finished());
          CHECK_FALSE(r.ready());
          CHECK(r.take(after) == 0);
        }
      }
      // what was taken is the file's, from its start
      CHECK(d.kinds.size() == n);
      for (unsigned k = 0; d.puzzle && k < d.puzzle->getNumberOfProblems(); k++) {
        const problem_c * got = d.puzzle->getProblem(k);
        REQUIRE(got->getNumberOfSavedSolutions() <= all->getProblem(k)->getNumberOfSavedSolutions());
        for (unsigned i = 0; i < got->getNumberOfSavedSolutions(); i++)
          REQUIRE(got->getSavedSolution(i)->getAssemblyNumber() ==
                  all->getProblem(k)->getSavedSolution(i)->getAssemblyNumber());
      }
    }
}

TEST_CASE("puzzle reader: a stop waits for one read of the stream at most", "[puzzlereader][stop]") {
  const std::string text = manySolutions();
  const std::chrono::milliseconds pause(20);
  REQUIRE(text.size() / 4096 * 20 > 8000);           // many seconds to its end
  puzzleReader_c r(std::make_unique<slowStream>(text, pause), with(2, 4096));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const auto t0 = std::chrono::steady_clock::now();
  r.stop();
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(4));
}

TEST_CASE("puzzle reader: a stop does not wait for bytes that do not come", "[puzzlereader][stop][parallel]") {
  const std::string text = sixPieceBurrs();
  for (unsigned threads : { 0, 2 })
    for (const std::string & sent : { std::string(), text.substr(0, 100), text.substr(0, text.size() / 2) }) {
      std::promise<void> letGo, gone;
      std::atomic<int> told{0};
      auto in = std::make_unique<stalledStream>(sent, letGo.get_future().share(), gone);
      const std::atomic<bool> & waits = in->buf.waits;
      options_t o = with(threads, 4096);
      o.ready = [&] { told++; };
      {
        puzzleReader_c r(std::move(in), o);
        const auto until = std::chrono::steady_clock::now() + kPatience;
        while (!waits && std::chrono::steady_clock::now() < until)
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        REQUIRE(waits);
        const auto t0 = std::chrono::steady_clock::now();
        r.stop();
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(4));
        CHECK(r.finished());
        CHECK_FALSE(r.ready());
      }
      // the read comes back when the reader is gone: its thread ends, and says nothing
      const int before = told;
      letGo.set_value();
      REQUIRE(gone.get_future().wait_for(kPatience) == std::future_status::ready);
      CHECK(told == before);
    }
}

TEST_CASE("puzzle reader: damaged compressed data is said to be that", "[puzzlereader][parallel]") {
  const auto dir = std::filesystem::temp_directory_path() / ("bt_reader_damaged_" + std::to_string(std::random_device()()));
  std::filesystem::create_directory(dir);
  const auto file = dir / "damaged.xmpuzzle";
  // white space behind the puzzle: the check sum is met long after its end
  const std::string burrs = manySolutions(), burrsV3 = savedV3(*whole(burrs));
  for (const auto & [text, tail] : { std::pair(burrs, size_t(0)), std::pair(burrs, size_t(700 * 1000)),
                                     std::pair(burrsV3, size_t(0)), std::pair(burrsV3, size_t(700 * 1000)) }) {
    const bool isV3 = text == burrsV3;               // shows nothing before its end
    {
      ogzstream out(file);
      out << text << std::string(tail, ' ');
    }
    std::string bytes;
    {
      std::ifstream in(file, std::ios::binary);
      bytes.assign(std::istreambuf_iterator<char>(in), {});
    }
    bytes[bytes.size() - 6] ^= 1;
    {
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out << bytes;
    }
    const auto says = Catch::Matchers::ContainsSubstring("the compressed data is damaged");
    CHECK_THROWS_WITH(puzzle_c::load(file), says);
    auto in = openGzFile(file);
    CHECK_THROWS_WITH(puzzle_c::load(*in, 0), says);
    for (unsigned threads : { 0, 3 }) {
      puzzleReader_c r(openGzFile(file), with(threads, 4096));
      document d;
      readInto(r, d);
      CHECK_THAT(d.error, says);
      CHECK(d.afterShell == !isV3);
      CHECK((d.solutions() > 0) == !isV3);
    }
  }
  std::filesystem::remove_all(dir);
}

TEST_CASE("puzzle reader: events not taken are bounded, and the reader waits", "[puzzlereader][parallel]") {
  const std::string text = manySolutions();
  const std::string want = saved(*whole(text));
  for (unsigned threads : { 0, 4 }) {
    options_t o = with(threads, 4096);
    o.pendingBytes = 64 * 1024;
    o.fileBytes = text.size();
    puzzleReader_c r(fromText(text), o);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK_FALSE(r.finished());                       // held up by what is not taken
    CHECK(r.progress() < 0.9);
    double before = 0;
    bool rose = true;
    document d;
    while (!d.ended) {
      readInto(r, d, d.kinds.size() + 1);
      const double now = r.progress();
      rose = rose && now >= before && now <= 1;
      before = now;
    }
    CHECK(rose);
    CHECK(before == 1);
    CHECK(r.finished());
    CHECK(saved(*d.puzzle) == want);
  }
}

TEST_CASE("puzzle reader: ready is told once for what is there to take", "[puzzlereader][parallel]") {
  /* a front end that only looks when it is told misses nothing */
  const std::string text = manySolutions();
  const std::string want = saved(*whole(text));
  for (unsigned threads : { 0, 4 }) {
    std::atomic<int> told{0};
    options_t o = with(threads, 4096);
    o.pendingBytes = 256 * 1024;
    o.ready = [&] {
      told.fetch_add(1);
      told.notify_one();
    };
    puzzleReader_c r(fromText(text), o);
    document d;
    int seen = 0, looked = 0;
    while (!d.ended) {
      told.wait(seen);                               // hangs if a call is missing
      seen = told.load();
      std::vector<event_t> events;
      r.take(events);
      for (event_t & e : events)
        d.apply(e);
      looked++;
    }
    CHECK(saved(*d.puzzle) == want);
    CHECK(told.load() <= int(d.kinds.size()));
    CHECK(looked > 1);
  }
  // nothing taken: told once
  std::atomic<int> told{0};
  options_t o = with(2, 4096);
  o.ready = [&] { told++; };
  puzzleReader_c r(fromText(sixPieceBurrs()), o);
  const auto until = std::chrono::steady_clock::now() + kPatience;
  while (!r.finished() && std::chrono::steady_clock::now() < until)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  r.stop();
  CHECK(told == 1);
}

TEST_CASE("puzzle reader: the progress of a gzip file is in its own bytes", "[puzzlereader][parallel]") {
  const std::filesystem::path file = "examples/SolidSixPieceBurrs.xmpuzzle";
  options_t o = with(2, 4096);
  o.fileBytes = std::filesystem::file_size(file);
  puzzleReader_c r(openGzFile(file), o);
  document d;
  readInto(r, d);
  CHECK(d.kinds.back() == kind_e::DONE);
  CHECK(r.progress() == 1.0);
}

TEST_CASE("puzzle reader: markup lies anywhere across the ends of its buffer", "[puzzlereader]") {
  /* the buffer is 256 KiB: padding moves the solutions over its end a byte
   * at a time, with nothing in them to look out for, and with comments */
  const size_t buffer = 256 * 1024;
  for (const std::string & between : { std::string(), std::string("<!-- </solutions> -->") }) {
    const std::string solutions = "<solutions>" + kSolution + between + kSolution + between + "</solutions >";
    const std::string front = "<puzzle version=\"2\">" + kGrid + kShapes + "<problems><problem state=\"0\">" + kParts;
    const std::string back = kStash + "</problem></problems><comment>c</comment></puzzle>";
    const std::string want = saved(*whole(front + solutions + back));
    // in front of the solutions, and among them
    for (const std::string & start : { front, front + "<solutions>" + kSolution }) {
      const bool among = start.size() != front.size();
      for (size_t at = 0; at < solutions.size() + 40; at++) {
        const std::string pad(buffer - start.size() - at, ' ');
        const std::string text = start + pad + (among ? "</solutions>" : "") + solutions + back;
        const document d = read(text, 0, at % 2 ? 1 : 1 << 20);
        REQUIRE(d.kinds.back() == kind_e::DONE);
        REQUIRE(d.solutions() == (among ? 3u : 2u));
        if (!among)
          REQUIRE(saved(*d.puzzle) == want);
      }
    }
  }
}

TEST_CASE("puzzle reader: a comment, or a solution, larger than its buffer", "[puzzlereader][parallel]") {
  const std::string large(900 * 1000, ' ');
  checkSame(oneProblem(kParts + "<solutions>" + kSolution + "<!--" + large + "</solution> -->" + kSolution + "</solutions>"));
  checkSame(oneProblem(kParts + "<solutions>" + kSolution + "<solution><assembly>0 0 0 0</assembly><x>" + large + "</x></solution>" +
                       kSolution + "</solutions><!--" + large + "-->"));
  // comments spread over many solutions, over many of its reads
  std::string text = manySolutions();
  size_t n = 0;
  for (size_t at = 0; (at = text.find("<solution ", at)) != std::string::npos; at += 40)
    if (n++ % 7 == 0)
      text.insert(at, "<!-- </solution> -->");
  checkSame(text);
}

/* A version 3 puzzle has a reader of its own, which the cutter hands the
 * stream to: the puzzle comes whole, in one event. */
TEST_CASE("puzzle reader: a version 3 puzzle comes whole", "[puzzlereader][v3][parallel]") {
  const auto burrs = whole(sixPieceBurrs());
  auto commented = whole(sixPieceBurrs());
  // the envelope repeats it in front of the puzzle: longer than a buffer
  commented->setComment(std::string(700 * 1000, 'c'));
  for (const std::string & text : { savedV3(*burrs), savedV3(*burrs, v3::Envelope::Standalone), savedV3(*commented),
                                    gunzip("test/data/turning-disassembly.xmpuzzle") }) {
    const std::string want = savedV3(*whole(text));
    for (auto [threads, batch] : kWays) {
      INFO(threads << " threads, batches of " << batch);
      const document d = read(text, threads, batch);
      CHECK(d.error == "");
      CHECK(d.kinds == std::vector<kind_e>{ kind_e::SHELL, kind_e::PUZZLE_END, kind_e::DONE });
      REQUIRE(d.puzzle);
      CHECK(savedV3(*d.puzzle) == want);
    }
    for (size_t threshold : { size_t(1), size_t(1000) }) {
      std::istringstream in(text);
      CHECK(savedV3(*puzzle_c::load(in, threshold)) == want);
    }
  }
}

TEST_CASE("puzzle reader: a version 3 puzzle that does not load shows nothing", "[puzzlereader][v3][parallel]") {
  const std::string text = gunzip("test/data/turning-disassembly.xmpuzzle");
  for (size_t part = 1; part < 20; part++) {
    INFO(part << " twentieths of the file");
    const document d = read(text.substr(0, text.size() * part / 20), part % 3);
    CHECK(d.kinds.back() == kind_e::FAILED);
    CHECK_FALSE(d.error.empty());
    CHECK_FALSE(d.plain);
  }

  // a later version's message is for users as it is
  std::string later = text;
  const size_t at = later.find("<puzzle version=\"3\"");
  REQUIRE(at != std::string::npos);
  later[at + 17] = '4';
  const document refused = read(later, 2);
  CHECK(refused.kinds == std::vector<kind_e>{ kind_e::FAILED });
  CHECK(refused.plain);
  CHECK_FALSE(refused.afterShell);
  CHECK(refused.error == whyNotWhole(later));

  // behind the envelope's own problems it is too late to show it
  const document behind = read(puzzleOf(kGrid + kShapes + "<problems/><puzzle version=\"3\"/>"));
  CHECK(behind.kinds.back() == kind_e::FAILED);
  CHECK_THAT(behind.error, Catch::Matchers::ContainsSubstring("must come before the problems"));
}

TEST_CASE("puzzle reader: reading a version 3 puzzle stops, and says how far it is", "[puzzlereader][v3][stop][parallel]") {
  const std::string text = savedV3(*whole(manySolutions()));
  {
    const std::chrono::milliseconds pause(20);
    REQUIRE(text.size() / 4096 * 20 > 8000);         // many seconds to its end
    puzzleReader_c r(std::make_unique<slowStream>(text, pause), with(2, 4096));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    REQUIRE_FALSE(r.finished());
    const auto t0 = std::chrono::steady_clock::now();
    r.stop();
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(4));
    CHECK(r.finished());
    CHECK_FALSE(r.ready());
  }

  // bytes that do not come
  std::promise<void> letGo, gone;
  std::atomic<int> told{0};
  auto in = std::make_unique<stalledStream>(text.substr(0, text.size() / 2), letGo.get_future().share(), gone);
  const std::atomic<bool> & waits = in->buf.waits;
  options_t o = with(1, 4096);
  o.fileBytes = text.size();
  o.ready = [&] { told++; };
  {
    puzzleReader_c r(std::move(in), o);
    const auto until = std::chrono::steady_clock::now() + kPatience;
    while (!waits && !r.finished() && std::chrono::steady_clock::now() < until)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    REQUIRE(waits);
    CHECK(r.progress() > 0.3);
    CHECK(r.progress() < 0.6);
    const auto t0 = std::chrono::steady_clock::now();
    r.stop();
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(4));
  }
  letGo.set_value();
  REQUIRE(gone.get_future().wait_for(kPatience) == std::future_status::ready);
  CHECK(told == 0);
}
