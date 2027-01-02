/* Tests of the v3 puzzle file format: the codec (src/lib/io/xmpuzzle_v3.h),
 * the grid geometry (v3_grids.h) and the bridge to puzzle_c
 * (xmpuzzle_v3_bridge.h). See design/2026-11-22-xml-format-v3.md. */
#include <catch2/catch_test_macros.hpp>

#include "test_helpers.h"

#include "lib/io/v3_grids.h"
#include "lib/io/xmpuzzle_v3.h"
#include "lib/io/xmpuzzle_v3_bridge.h"

#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationtables.h"
#include "lib/solution.h"
#include "lib/voxel.h"
#include "tools/gzstream.h"
#include "tools/xml.h"

#include <algorithm>
#include <climits>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace v3;

namespace {

std::vector<std::filesystem::path> examplePuzzles(void)
{
  std::vector<std::filesystem::path> r;
  for (const char * dir : {"examples", "doc_src"})
    if (std::filesystem::is_directory(dir))
      for (const auto & e : std::filesystem::directory_iterator(dir))
        if (e.path().extension() == ".xmpuzzle")
          r.push_back(e.path());
  std::sort(r.begin(), r.end());
  return r;
}

std::string movesOf(const solution_c & s)
{
  if (const disassembly_c * d = s.getDisassemblyInfo())
    return d->movesText();
  return "-";
}

/* the first line where two texts differ, with its number, for messages */
std::string firstDifference(const std::string & a, const std::string & b)
{
  std::istringstream sa(a), sb(b);
  std::string la, lb;
  for (int n = 1;; n++) {
    const bool ga = static_cast<bool>(std::getline(sa, la));
    const bool gb = static_cast<bool>(std::getline(sb, lb));
    if (!ga && !gb)
      return "";
    if (!ga || !gb || la != lb)
      return "line " + std::to_string(n) + ":\n  " + (ga ? la : "<end>") + "\n  " + (gb ? lb : "<end>");
  }
}

/* a document that uses every element and attribute of the format */
Document featureDocument(void)
{
  Document d;
  Meta m;
  m.generator = Generator{"BurrTools", std::string("0.9.0")};
  m.comment = Comment{"Line one\nwith @ and % in it", true};
  d.meta = m;
  d.grid = GridId::Bricks;
  d.colors = {{"c1", 0xe63946}, {"c2", 0x457b9d}};

  Shape s1;
  s1.id = "s1";
  s1.name = "Stick";
  s1.weight = 2;
  s1.workspace = Workspace{IVec3{-1, 0, 0}, IVec3{5, 3, 2}, {}};
  for (int x = 0; x < 3; x++) {
    ShapeCell b;
    b.n = {x, 0, 0};
    s1.cells.push_back(b);
  }
  ShapeCell c;
  c.n = {-1, 1, 0};
  c.color = "c1";
  s1.cells.push_back(c);
  Shape s2;
  s2.id = "s2";
  for (int z = 0; z < 2; z++)
    for (int y = 0; y < 4; y++)
      for (int x = 0; x < 4; x++) {
        ShapeCell v;
        v.n = {x, y, z};
        v.state = CellState::Variable;
        v.color = "c2";
        s2.cells.push_back(v);
      }
  Shape s3;
  s3.id = "s3";
  s3.name = "Empty";
  d.shapes = {s1, s2, s3};

  Problem p;
  p.id = "prob1";
  p.name = "Main";
  p.maxHoles = 2;
  p.physicalModel = PhysicalModel{0.0126, 0.032};
  p.assembled = "s2";
  p.rotations = true;
  Part p1{"p1", "s1", 1, 1, {}};
  Part p2{"p2", "s1", 0, 3, {{"g1", 2}}};
  Part p3{"p3", "s3", 1, 1, {{"g1", 1}}};
  p.parts = {p1, p2, p3};
  p.colorRules = {{"c1", "c2"}, {"c1", "c1"}};
  p.solveStatus = SolveStatus{SolveState::Solving, 1420, 18, 4.73, true};
  Resume r;
  r.engine = "1.6";
  r.state = "1 3 16 7";
  r.pending.push_back({Assembly{{{"p1", "p1", "id", std::nullopt, {0, 0, 0}},
                                       {"p3", "p3", "z90", std::nullopt, {1, 0, 0}}}}});
  p.resume = r;
  p.solverSettings = SolverSettings{"fast", SolverSettings::Search{true, false, false, true, "pieces", 1000, 3}};

  /* slides and turns, a group that leaves and comes apart itself, and what
   * the others do after that */
  Solution a;
  a.assemblySeq = 14;
  a.solutionSeq = 3;
  a.clearance = Clearance{PlayBound{0.0112, 0.0118, 0.032}, BevelBound{0.0285, 0.0291, 0.0126}};
  a.assembly.places = {{"p1", "p1", "id", std::nullopt, {0, 0, 0}},
                       {"p2.1", "p2", "z90", std::nullopt, {2, 1, 0}},
                       {"p2.2", "p2", "x-yz240", std::nullopt, {0, 3, 1}},
                       {"p3", "p3", "id", std::nullopt, {5, 5, 5}}};
  Separation first;
  first.moves.emplace_back(Slide{{"p1", "p3"}, {1, 0, 0}});
  Turn t;
  t.pieces = {"p2.1"};
  t.axis = 2;
  t.pivotU = 1.5;
  t.pivotV = 2.5;
  t.angle = -90;
  t.waypoints = {{0, 0, 0}, {-45, 0.02, -0.01}, {-90, 0, 0}};
  first.moves.emplace_back(t);
  Turn pure;
  pure.pieces = {"p2.2"};
  pure.axis = 0;
  pure.pivotU = 0;
  pure.pivotV = 1;
  pure.angle = 90;
  first.moves.emplace_back(pure);
  first.exit = Exit{{"p1", "p2.2"}, {0, 0, 1}};
  first.inside.push_back({{}, Exit{{"p2.2"}, {-1, 0, 0}}, {}});
  Separation second;
  second.moves.emplace_back(Slide{{"p3"}, {0, 1, 0}});
  second.exit = Exit{{"p3"}, {0, 0, -1}};
  a.disassembly = Disassembly{{first, second}};
  a.difficulty = Difficulty{true, true, {{98, 3617.25, 13.08, 20000, false}, {10, 12.5, 4, 87, true}}};
  p.solutions.push_back(a);

  /* no disassembly known */
  Solution b0;
  b0.assembly.places = {{"p1", "p1", "id", std::nullopt, {0, 0, 0}}, {"p3", "p3", "id", std::nullopt, {9, 9, 9}}};
  p.solutions.push_back(b0);

  /* a summary: the exits of the same form */
  Solution c0;
  c0.assembly = a.assembly;
  c0.summary = DisassemblySummary{{SummaryExit{5, 2, {SummaryExit{2, 0, {}}}}, SummaryExit{1, 0, {}}}};
  p.solutions.push_back(c0);

  d.problems.push_back(p);

  /* a second problem: the one-group 0-move disassembly */
  Problem q;
  q.id = "prob2";
  q.physicalModel = PhysicalModel{0.002, 0.03};
  q.parts = {{"p1", "s1", 2, 2, {{"g", 2}}}};
  q.solveStatus = SolveStatus{SolveState::Unknown, 0, 0, 0, std::nullopt};
  Solution z;
  z.assembly.places = {{"p1.1", "p1", "id", std::nullopt, {0, 0, 0}}, {"p1.2", "p1", "y180", std::nullopt, {0, 2, 0}}};
  z.disassembly = Disassembly{};
  q.solutions.push_back(z);
  Solution z2 = z;
  z2.disassembly.reset();
  z2.summary = DisassemblySummary{};
  q.solutions.push_back(z2);
  d.problems.push_back(q);
  return d;
}

/* a small valid standalone document, the base of the negative tests */
const std::string base = R"(<puzzle version="3">
  <meta><generator name="BurrTools" version="0.9"/><comment popup="false">x</comment></meta>
  <grid type="bricks"/>
  <colors><color id="c1" rgb="#a0B0c0"/></colors>
  <shapes>
    <shape id="s1" weight="3"><workspace position="0 0 0" size="3 3 3"/><cell position="0 0 0"/><cell position="1 0 0"/><cell position="0 1 0" color="c1"/></shape>
    <shape id="s2"><cell position="0 0 0" state="variable"/><cell position="1 0 0" state="variable"/><cell position="2 0 0" state="variable"/><cell position="0 1 0" state="variable"/><cell position="1 1 0" state="variable"/><cell position="2 1 0" state="variable"/><cell position="0 2 0" state="variable"/><cell position="1 2 0" state="variable"/><cell position="2 2 0" state="variable"/></shape>
  </shapes>
  <problems>
    <problem id="prob1" type="take-apart">
      <physicalModel play="0.05" bevel="0.03"/>
      <assembled shape="s2" maxHoles="1"/>
      <parts><part id="p1" shape="s1" count="2"/></parts>
      <colorRules><allow pieceColor="c1" assembledColor="c1"/></colorRules>
      <results>
      <solveStatus state="solved" assemblies="1" solutions="1" elapsedSeconds="0.5" rotations="false"/>
      <solutions>
        <solution assemblySeq="1" solutionSeq="1">
          <clearance><play lower="0.01" upper="0.02" atBevel="0.03"/></clearance>
          <assembly>
            <piece id="p1.1" part="p1" rot="id" shift="0 0 0"/>
            <piece id="p1.2" part="p1" rot="z180" shift="2 2 0"/>
          </assembly>
          <disassembly>
            <slide pieces="p1.2" by="0 0 1"/>
            <rotation pieces="p1.1" axis="z" pivot="0.5 0.5" angle="90"><waypoints>0 0 0 45 0.01 0 90 0 0</waypoints></rotation>
            <exit pieces="p1.2" direction="1 0 0"/>
          </disassembly>
        </solution>
        <solution>
          <assembly>
            <piece id="p1.1" part="p1" rot="id" shift="0 0 0"/>
            <piece id="p1.2" part="p1" rot="z180" shift="2 2 0"/>
          </assembly>
          <disassemblySummary><exit moves="3" rotations="1"/></disassemblySummary>
        </solution>
      </solutions>
      </results>
    </problem>
  </problems>
</puzzle>
)";

std::string edit(std::string text, const std::string & from, const std::string & to)
{
  const size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  return text;
}

/* a problem of `n` single cubes and a solution whose pieces p.1 to p.n the
 * test takes apart */
Document cubesDocument(unsigned int n)
{
  Document d;
  Shape sh;
  sh.id = "s1";
  sh.cells.push_back({{0, 0, 0}, 0, CellState::Filled, std::nullopt});
  d.shapes.push_back(sh);
  Problem pr;
  pr.id = "pr1";
  pr.physicalModel = PhysicalModel{0.002, 0.03};
  pr.parts.push_back({"p", "s1", n, n, {}});
  Solution sol;
  for (unsigned int i = 0; i < n; i++)
    sol.assembly.places.push_back({"p." + std::to_string(i + 1), "p", "id", std::nullopt, {(int)i, 0, 0}});
  pr.solutions.push_back(sol);
  d.problems.push_back(pr);
  return d;
}

size_t countOf(const std::string & text, const std::string & what)
{
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1))
    n++;
  return n;
}

} // namespace

TEST_CASE("v3: a document with every feature is written and read back unchanged", "[v3][codec]")
{
  const Document d = featureDocument();
  for (Envelope e : {Envelope::V2, Envelope::Standalone}) {
    const std::string xml = write(d, e);
    CHECK(detect(xml) == (e == Envelope::V2 ? FileKind::V3Wrapped : FileKind::V3Standalone));
    const Document back = read(xml);
    CHECK(firstDifference(write(back, e), xml) == "");
    REQUIRE(back.meta);
    REQUIRE(back.shapes[0].workspace);
    CHECK(back.shapes[0].workspace->n == IVec3{-1, 0, 0});
    const auto & exits = back.problems[0].solutions[2].summary->exits;
    REQUIRE(exits.size() == 2);
    CHECK(exits[0].moves == 5);
    CHECK(exits[0].rotations == 2);
    REQUIRE(exits[0].inside.size() == 1);
    CHECK(exits[0].inside[0].moves == 2);
    CHECK(exits[1].inside.empty());
    CHECK(back.meta->comment->text == "Line one\nwith @ and % in it");
  }
  /* the envelope's notice carries the comment, without @ and % */
  const std::string notice = envelopeNotice(d);
  CHECK(notice.find(releasesUrl) != std::string::npos);
  CHECK(notice.find("--- Puzzle description ---\nLine one\nwith  and  in it") != std::string::npos);
  CHECK(notice.find('@') == std::string::npos);
  CHECK(notice.find('%') == std::string::npos);
  /* the writer refuses what the reader would: an empty generator field */
  for (int field = 0; field < 2; field++) {
    Document e = d;
    Generator & g = *e.meta->generator;
    (field == 0 ? g.name : *g.version) = " ";
    CHECK_THROWS_AS(write(e), FormatError);
  }
}

TEST_CASE("v3: the codec streams solutions on write and read", "[v3][codec][streaming]")
{
  const Document d = featureDocument();
  Document skeleton = d;
  for (auto & p : skeleton.problems)
    p.solutions.clear();
  for (Envelope e : {Envelope::V2, Envelope::Standalone}) {
    const std::string whole = write(d, e);

    /* written one solution at a time: the same bytes */
    std::ostringstream out;
    writeStreaming(
        skeleton, out, [&](size_t pi) { return d.problems[pi].solutions.size(); },
        [&](size_t pi, const std::function<void(const Solution &)> & emit) {
          for (const auto & s : d.problems[pi].solutions)
            emit(s);
        },
        e);
    CHECK(out.str() == whole);

    /* read in small and large chunks: the same document */
    for (size_t chunk : {size_t(256), size_t(1) << 20}) {
      std::istringstream in(whole);
      std::vector<std::vector<Solution>> streamed(d.problems.size());
      Document back = readStreaming("", in, chunk, [&](const Document &, size_t pi, Solution && s) {
        streamed[pi].push_back(std::move(s));
      });
      for (size_t pi = 0; pi < back.problems.size(); pi++)
        if (back.problems[pi].solutions.empty())
          back.problems[pi].solutions = std::move(streamed[pi]);
      CHECK(firstDifference(write(back, e), whole) == "");
    }
  }

  /* self-closing <problem id="p0"/> preceding a solved <problem id="p1"> */
  {
    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<puzzle version=\"3\">"
        "<grid type=\"spheres\"/>"
        "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
        "<problems>"
        "<problem id=\"p0\" type=\"take-apart\"/>"
        "<problem id=\"p1\" type=\"take-apart\">"
        "<parts><part id=\"a\" shape=\"s1\" count=\"1\"/></parts>"
        "<results>"
        "<solveStatus state=\"solved\" assemblies=\"1\" solutions=\"1\" elapsedSeconds=\"0\"/>"
        "<solutions><solution><assembly><piece id=\"a1\" part=\"a\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution></solutions>"
        "</results>"
        "</problem>"
        "</problems>"
        "</puzzle>";
    std::istringstream in(xml);
    std::vector<std::pair<size_t, std::string>> streamed;
    Document back = readStreaming("", in, 256, [&](const Document & hdr, size_t pi, Solution &&) {
      REQUIRE(pi < hdr.problems.size());
      streamed.emplace_back(pi, hdr.problems[pi].id);
    });
    REQUIRE(streamed.size() == 1);
    CHECK(streamed[0].first == 1);
    CHECK(streamed[0].second == "p1");
    REQUIRE(back.problems.size() == 2);
    CHECK(back.problems[0].id == "p0");
    CHECK(back.problems[0].solutions.empty());
    CHECK(back.problems[1].id == "p1");
    CHECK(back.problems[1].solutions.empty());
  }
}

TEST_CASE("v3: streaming reads the same wherever the reads split the file", "[v3][codec][streaming]")
{
  /* the prefix ends at every position once, in the middle of tags, text and
   * solutions, and the solutions are flushed in small and in large chunks */
  const Document d = featureDocument();
  const std::string whole = write(d, Envelope::V2);
  for (size_t chunk : {size_t(256), size_t(1) << 20})
    for (size_t split = 0; split <= whole.size(); split++) {
      std::istringstream in(whole.substr(split));
      std::vector<std::vector<Solution>> streamed(d.problems.size());
      Document back = readStreaming(std::string_view(whole).substr(0, split), in, chunk,
                                    [&](const Document &, size_t pi, Solution && s) {
                                      streamed[pi].push_back(std::move(s));
                                    });
      for (size_t pi = 0; pi < back.problems.size(); pi++)
        back.problems[pi].solutions = std::move(streamed[pi]);
      if (write(back, Envelope::V2) != whole)
        FAIL("differs when split at " << split << ", chunk " << chunk);
    }

  /* and with many reads of the stream: tags before, in and between two
   * <solutions>, each of several times what is read at once */
  Document big = d;
  Shape s;
  s.id = "big";
  for (int x = 0; x < 20000; x++) {
    ShapeCell c;
    c.n = {x, 0, 0};
    s.cells.push_back(c);
  }
  big.shapes.push_back(s);
  for (auto & p : big.problems) {
    const std::vector<Solution> some = p.solutions;
    while (p.solutions.size() < 600)
      p.solutions.insert(p.solutions.end(), some.begin(), some.end());
  }
  const std::string bigText = write(big, Envelope::V2);
  for (size_t chunk : {size_t(256), size_t(100000), size_t(1) << 20})
    for (size_t split : {size_t(0), size_t(65536), bigText.size() / 2, bigText.size()}) {
      INFO("chunk " << chunk << ", split " << split);
      std::istringstream in(bigText.substr(split));
      std::vector<std::vector<Solution>> streamed(big.problems.size());
      Document back = readStreaming(std::string_view(bigText).substr(0, split), in, chunk,
                                    [&](const Document &, size_t pi, Solution && x) {
                                      streamed[pi].push_back(std::move(x));
                                    });
      for (size_t pi = 0; pi < back.problems.size(); pi++)
        back.problems[pi].solutions = std::move(streamed[pi]);
      CHECK(firstDifference(write(back, Envelope::V2), bigText) == "");
    }
}

TEST_CASE("v3: a copy may go into either of two groups", "[v3][codec]")
{
  const std::string xml = edit(base, "</colorRules>",
                               "</colorRules><goal><group id=\"g1\"><member part=\"p1\" count=\"2\"/></group>"
                               "<group id=\"g2\"><member part=\"p1\" count=\"3\"/></group></goal>");
  const Document d = read(xml);
  REQUIRE(d.problems[0].parts[0].groups.size() == 2);
  const Document back = read(write(d));
  REQUIRE(back.problems[0].parts[0].groups.size() == 2);
  CHECK(back.problems[0].parts[0].groups[0].count == 2);
  CHECK(back.problems[0].parts[0].groups[1].count == 3);
}

TEST_CASE("v3: pieces not taken apart further need not be one group", "[v3][codec]")
{
  /* what is left when the groups are edited after solving: neither the
   * exit's pieces nor the others are taken apart further */
  Document d = featureDocument();
  auto & list = d.problems[0].solutions[0].disassembly->separations;
  REQUIRE(list.size() == 2);
  list.pop_back();
  list[0].inside.clear();
  for (auto & p : d.problems[0].parts)
    p.groups.clear();
  const std::string xml = write(d);
  const Document back = read(xml);
  REQUIRE(back.problems[0].solutions[0].disassembly->separations.size() == 1);
  CHECK(back.problems[0].solutions[0].disassembly->separations[0].inside.empty());
  CHECK(firstDifference(write(back), xml) == "");
}

TEST_CASE("v3: a disassembly is a list, with one inside each exit whose pieces come apart", "[v3][codec]")
{
  /* p.1 leaves, then p.3 to p.6 leave p.2 and come apart in two pairs */
  Document d = cubesDocument(6);
  Separation a, b, c;
  a.moves.emplace_back(Slide{{"p.1"}, {0, 1, 0}});
  a.exit = Exit{{"p.1"}, {0, 0, 1}};
  b.exit = Exit{{"p.6", "p.3", "p.4", "p.5"}, {1, 0, 0}};
  c.moves.emplace_back(Slide{{"p.3", "p.4"}, {0, 0, 2}});
  c.exit = Exit{{"p.3", "p.4"}, {0, 0, 1}};
  c.inside.push_back({{}, Exit{{"p.4"}, {1, 0, 0}}, {}});
  b.inside = {c, {{}, Exit{{"p.5"}, {-1, 0, 0}}, {}}};
  d.problems[0].solutions[0].disassembly = Disassembly{{a, b}};

  const std::string xml = write(d, Envelope::Standalone);
  CHECK(countOf(xml, "<exit ") == 5);
  CHECK(countOf(xml, "</exit>") == 2);

  const Document back = read(xml);
  CHECK(firstDifference(write(back, Envelope::Standalone), xml) == "");
  const auto & list = back.problems[0].solutions[0].disassembly->separations;
  REQUIRE(list.size() == 2);
  CHECK(list[0].moves.size() == 1);
  CHECK(list[0].inside.empty());
  CHECK(list[1].moves.empty());
  CHECK(list[1].exit.pieces == b.exit.pieces);
  REQUIRE(list[1].inside.size() == 2);
  CHECK(list[1].inside[0].moves.size() == 1);
  REQUIRE(list[1].inside[0].inside.size() == 1);
  CHECK(list[1].inside[0].inside[0].exit.pieces == PieceList{"p.4"});
  CHECK(list[1].inside[1].exit.pieces == PieceList{"p.5"});

  auto message = [](const std::string & text) {
    try {
      read(text);
    } catch (const FormatError & err) {
      return std::string(err.what());
    }
    return std::string();
  };
  auto says = [&](const std::string & text, const std::string & what) {
    const std::string m = message(text);
    INFO(m);
    CHECK(m.find(what) != std::string::npos);
  };
  const std::string p1 = "<exit pieces=\"p.1\" direction=\"0 0 1\" />";
  const std::string p4 = "<exit pieces=\"p.4\" direction=\"1 0 0\" />";
  const std::string p5 = "<exit pieces=\"p.5\" direction=\"-1 0 0\" />";
  const std::string moveP1 = "<slide pieces=\"p.1\" by=\"1 0 0\"/>", moveP2 = "<slide pieces=\"p.2\" by=\"1 0 0\"/>",
                    moveP6 = "<slide pieces=\"p.6\" by=\"1 0 0\"/>";
  /* a piece that has left does not move again */
  says(edit(xml, p1, p1 + moveP1), "exit 2: <slide> moves 'p.1', which is not there");
  /* inside an exit there are only the pieces that left with it, and those
   * that have left it again are gone */
  says(edit(xml, p4, moveP2 + p4), "exit 2.1.1: <slide> moves 'p.2', which is not there");
  says(edit(xml, p5, moveP1 + p5), "exit 2.2: <slide> moves 'p.1', which is not there");
  CHECK(message(edit(xml, p5, moveP6 + p5)) == "");
  /* a single piece does not come apart */
  says(edit(xml, p1, "<exit pieces=\"p.1\" direction=\"0 0 1\"><exit pieces=\"p.1\" direction=\"0 0 1\"/></exit>"),
       "exit 1.1: <exit> moves every piece that is there");
  /* every list ends with an exit */
  says(edit(xml, p5, p5 + moveP6), "<exit> needs <exit> here");
  says(edit(xml, "</disassembly>", moveP2 + "</disassembly>"), "<disassembly> needs <exit> here");
  says(edit(base, "<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", ""), "<disassembly> needs <exit> here");
}

TEST_CASE("v3: exits nest at most 1000 deep, in a list as many as there are pieces", "[v3][codec]")
{
  auto withDisassembly = [](unsigned int n, const std::string & content) {
    return edit(write(cubesDocument(n), Envelope::Standalone), "</assembly>", "</assembly>" + content);
  };
  /* one after the other */
  std::string list = "<disassembly>";
  for (unsigned int i = 1; i < 1500; i++)
    list += "<exit pieces=\"p." + std::to_string(i) + "\" direction=\"1 0 0\"/>";
  const Document d = read(withDisassembly(1500, list + "</disassembly>"));
  CHECK(countOf(write(d, Envelope::Standalone), "<exit ") == 1499);

  /* each inside the one before: all but the first of its pieces leave */
  auto nested = [&](unsigned int depth) {
    std::string open, close;
    for (unsigned int i = 1; i <= depth; i++) {
      open += "<exit direction=\"1 0 0\" pieces=\"";
      for (unsigned int j = i + 1; j <= depth + 1; j++)
        open += "p." + std::to_string(j) + " ";
      open += "\">";
      close += "</exit>";
    }
    return withDisassembly(depth + 1, "<disassembly>" + open + close + "</disassembly>");
  };
  auto nestedSummary = [&](unsigned int depth) {
    std::string open, close;
    for (unsigned int i = 1; i <= depth; i++) {
      open += "<exit moves=\"1\">";
      close += "</exit>";
    }
    return withDisassembly(2, "<disassemblySummary>" + open + close + "</disassemblySummary>");
  };
  auto tooDeep = [](const std::string & text) {
    try {
      read(text);
    } catch (const FormatError & err) {
      return std::string(err.what()).find("1000 levels") != std::string::npos;
    }
    return false;
  };
  CHECK_NOTHROW(write(read(nested(1000))));
  CHECK(tooDeep(nested(1001)));
  CHECK_NOTHROW(write(read(nestedSummary(1000))));
  CHECK(tooDeep(nestedSummary(1001)));
}

TEST_CASE("v3: a cell element lists the kinds that look the same at one position", "[v3][codec]")
{
  Document d;
  d.grid = GridId::OctahedralTetrahedra;
  d.colors.push_back({"c1", 0x112233});
  Shape sh;
  sh.id = "s1";
  auto add = [&](const IVec3 & n, unsigned int k, CellState st, bool coloured) {
    sh.cells.push_back({n, k, st, coloured ? std::optional<std::string>("c1") : std::nullopt});
  };
  /* in any order: the writer sorts */
  add({1, 0, 0}, 0, CellState::Filled, false);
  add({0, 0, 0}, 9, CellState::Filled, false);
  add({0, 0, 0}, 4, CellState::Filled, true);
  add({0, 0, 0}, 0, CellState::Filled, false);
  add({0, 0, 0}, 2, CellState::Variable, false);
  add({0, 0, 0}, 1, CellState::Filled, false);
  add({0, 0, 0}, 3, CellState::Filled, true);
  d.shapes.push_back(sh);

  const std::string xml = write(d, Envelope::Standalone);
  const std::vector<std::string> expected = {
      "<cell position=\"0 0 0\" kind=\"0 1 9\" />",
      "<cell position=\"0 0 0\" kind=\"2\" state=\"variable\" />",
      "<cell position=\"0 0 0\" kind=\"3 4\" color=\"c1\" />",
      "<cell position=\"1 0 0\" />",
  };
  CHECK(countOf(xml, "<cell ") == expected.size());
  size_t at = 0;
  for (const auto & e : expected) {
    INFO(e);
    at = xml.find(e, at);
    REQUIRE(at != std::string::npos);
  }

  const Document back = read(xml);
  CHECK(back.shapes[0].cells.size() == 7);
  CHECK(firstDifference(write(back, Envelope::Standalone), xml) == "");

  /* any division and order reads the same */
  CHECK(firstDifference(write(read(edit(xml, expected[0], "<cell position=\"0 0 0\" kind=\"9\"/><cell position=\"0 0 0\" kind=\" 1\t0 \"/>")),
                              Envelope::Standalone),
                        xml) == "");

  auto message = [&](const std::string & k) {
    try {
      read(edit(xml, "kind=\"0 1 9\"", "kind=\"" + k + "\""));
    } catch (const FormatError & err) {
      return std::string(err.what());
    }
    return std::string();
  };
  CHECK(message("0 1 0").find("kind=\"0\" is given twice") != std::string::npos);
  CHECK(message("0 1 2").find("kind=\"2\" is given twice") != std::string::npos);
  CHECK(message("0 1 10").find("must lie in [0, 10)") != std::string::npos);
  CHECK(message("0 01").find("'kind'") != std::string::npos);
  CHECK(message("0,1").find("'kind'") != std::string::npos);
  CHECK(message("").find("at least one cell kind") != std::string::npos);
}

TEST_CASE("v3: markup longer than a read is streamed whole", "[v3][codec][streaming]")
{
  /* a name, and comments outside and inside <solutions>, each far longer
   * than the reader takes from the stream at once */
  const std::string longText(300000, 'a');
  const std::string xml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<puzzle version=\"3\">"
      "<grid type=\"bricks\"/>"
      "<!--" + longText + "-->"
      "<shapes><shape id=\"s1\" name=\"" + longText + "\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems>"
      "<problem id=\"p1\" type=\"take-apart\">"
      "<physicalModel play=\"0.002\" bevel=\"0.03\"/>"
      "<parts><part id=\"a\" shape=\"s1\" count=\"1\"/></parts>"
      "<results>"
      "<solveStatus state=\"solved\" assemblies=\"1\" solutions=\"1\" elapsedSeconds=\"0\"/>"
      "<solutions><!--" + longText + "-->"
      "<solution><assembly><piece id=\"a1\" part=\"a\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>"
      "</solutions>"
      "</results>"
      "</problem>"
      "</problems>"
      "</puzzle>";
  for (size_t chunk : {size_t(256), size_t(1) << 20}) {
    std::istringstream in(xml);
    size_t solutions = 0;
    Document back = readStreaming("", in, chunk, [&](const Document &, size_t, Solution &&) { solutions++; });
    CHECK(solutions == 1);
    REQUIRE(back.shapes.size() == 1);
    CHECK(back.shapes[0].name == longText);
  }
}

TEST_CASE("v3: a streamed problem is checked before its solutions are handed on", "[v3][codec][streaming]")
{
  /* the part names a shape that does not exist */
  const std::string xml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<puzzle version=\"3\">"
      "<grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems>"
      "<problem id=\"p1\" type=\"take-apart\">"
      "<physicalModel play=\"0.002\" bevel=\"0.03\"/>"
      "<parts><part id=\"a\" shape=\"s9\" count=\"1\"/></parts>"
      "<results>"
      "<solveStatus state=\"solved\" assemblies=\"1\" solutions=\"1\" elapsedSeconds=\"0\"/>"
      "<solutions>"
      "<solution><assembly><piece id=\"a1\" part=\"a\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>"
      "</solutions>"
      "</results>"
      "</problem>"
      "</problems>"
      "</puzzle>";
  std::istringstream in(xml);
  size_t solutions = 0;
  try {
    readStreaming("", in, 256, [&](const Document &, size_t, Solution &&) { solutions++; });
    FAIL("the unknown shape was accepted");
  } catch (const FormatError & e) {
    CHECK(std::string(e.what()).find("unknown shape 's9'") != std::string::npos);
  }
  CHECK(solutions == 0);
}

TEST_CASE("v3: every grid's turns and kinds", "[v3][codec]")
{
  for (GridId g : {GridId::Bricks, GridId::TriangularPrism,
                   GridId::RhombicTetrahedra, GridId::OctahedralTetrahedra, GridId::Spheres}) {
    INFO(gridName(g));
    Document d;
    d.grid = g;
    Shape s;
    s.id = "s1";
    for (int x = -1; x <= 0; x++)
      for (unsigned int k = 0; k < kindCount(g); k++) {
        ShapeCell b;
        b.n = {x, 0, 2};
        b.k = k;
        s.cells.push_back(b);
      }
    d.shapes.push_back(s);
    Problem p;
    p.id = "pr";
    if (g == GridId::Bricks)
      p.physicalModel = PhysicalModel{0.002, 0.03};
    const unsigned int turns = std::max<size_t>(turnNames(turnGroup(g)).size(), 1);
    p.parts = {{"p", "s1", turns, turns, {}}};
    Solution sol;
    for (unsigned int i = 0; i < turns; i++) {
      Place pl;
      pl.id = "p." + std::to_string(i + 1);
      pl.part = "p";
      if (g == GridId::Spheres)
        pl.q = IntQuat{3, 1, 1, 1};
      else
        pl.rot = turnNames(turnGroup(g))[i];
      pl.t = {static_cast<int>(i), 0, 0};
      sol.assembly.places.push_back(pl);
    }
    p.solutions.push_back(sol);
    d.problems.push_back(p);
    const std::string xml = write(d, Envelope::Standalone);
    CHECK(write(read(xml), Envelope::Standalone) == xml);

    /* a kind too many, a turn of another grid */
    Document bad = d;
    bad.shapes[0].cells[0].k = kindCount(g);
    CHECK_THROWS_AS(write(bad), FormatError);
    bad = d;
    if (g == GridId::Spheres) {
      bad.problems[0].solutions[0].assembly.places[0].q = IntQuat{2, 2, 0, 0};   // not primitive
      CHECK_THROWS_AS(write(bad), FormatError);
      bad.problems[0].solutions[0].assembly.places[0].q = IntQuat{-1, 0, 0, 0};  // not canonical
      CHECK_THROWS_AS(write(bad), FormatError);
    } else {
      bad.problems[0].solutions[0].assembly.places[0].rot = turnGroup(g) == TurnGroup::O ? "z60" : "xyz120";
      CHECK_THROWS_AS(write(bad), FormatError);
    }
  }
}

TEST_CASE("v3: the reader is strict", "[v3][codec]")
{
  REQUIRE_NOTHROW(read(base));

  const std::vector<std::pair<std::string, std::string>> bad = {
    /* other versions: there are no compatible ones */
    {"version=\"3\"", "version=\"4\""},
    {"version=\"3\"", "version=\"3.0\""},
    {"version=\"3\"", "version=\"03\""},
    {"<results>", "<results version=\"3\">"},
    /* unknown or misplaced elements and attributes, <meta> included */
    {"<grid type=\"bricks\"/>", "<grid type=\"bricks\"/><foo/>"},
    {"<grid type=\"bricks\"/>", "<grid type=\"bricks\" size=\"1\"/>"},
    {"<grid type=\"bricks\"/>", "<grid type=\"cubes\"/>"},
    {"<grid type=\"bricks\"/>", "<grid id=\"bricks\"/>"},
    {"<grid type=\"bricks\"/>", "<grid type=\"hexagonal-prism\"/>"},
    {"<grid type=\"bricks\"/>", "<grid type=\"cairo-prism\"/>"},
    {"<physicalModel play=\"0.05\" bevel=\"0.03\"/>\n      <assembled shape=\"s2\" maxHoles=\"1\"/>",
     "<assembled shape=\"s2\" maxHoles=\"1\"/>\n      <physicalModel play=\"0.05\" bevel=\"0.03\"/>"},
    /* the model belongs to a problem, not to the puzzle */
    {"<grid type=\"bricks\"/>", "<grid type=\"bricks\"/><physicalModel play=\"0.05\" bevel=\"0.03\"/>"},
    {"<physicalModel play=\"0.05\" bevel=\"0.03\"/>", "<physicalModel play=\"1\" bevel=\"0.03\"/>"},
    {"<physicalModel play=\"0.05\" bevel=\"0.03\"/>", "<physicalModel play=\"0.05\" bevel=\"0.48\"/>"},
    {"<generator ", "<camera zoom=\"2\"/><generator "},
    {"<generator ", "<title>Base</title><generator "},
    {"<generator ", "<author>Me</author><generator "},
    {"<color id=\"c1\" rgb=\"#a0B0c0\"/>", "<color id=\"c1\" rgb=\"#a0B0c0\" name=\"One\"/>"},
    {"<comment popup=\"false\">", "<comment popup=\"false\" extra=\"1\">"},
    {"<meta>", "<meta future=\"yes\">"},
    {"<comment popup=\"false\">x</comment>", "<comment popup=\"false\">x</comment><comment popup=\"false\">y</comment>"},
    {"version=\"0.9\"/>", "version=\"\"/>"},
    /* no download links in files */
    {"version=\"0.9\"/>", "version=\"0.9\" url=\"https://example.org/\"/>"},
    {"<shapes>", "<shapes>text"},
    {"<comment popup=\"false\">", "<comment popup=\"yes\">"},
    {"<slide pieces=\"p1.2\"", "<wiggle pieces=\"p1.1\"/><slide pieces=\"p1.2\""},
    /* tabled for later versions: paths, physical exits, incomplete/turn steps, k-way splits */
    {"<slide pieces=\"p1.2\" by=\"0 0 1\"/>", "<step><slide pieces=\"p1.2\" by=\"0 0 1\"/></step>"},
    {"<slide pieces=\"p1.2\" by=\"0 0 1\"/>",
     "<step><slide pieces=\"p1.2\" by=\"0 0 1\"/><rotation pieces=\"p1.1\" axis=\"z\" pivot=\"0.5 0.5\" angle=\"90\"/></step>"},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<separate><exit pieces=\"p1.2\" direction=\"1 0 0\"/></separate>"},
    {"<slide pieces=\"p1.2\"", "<path pieces=\"p1.2\"><poses format=\"translation\">0 0 0 0 1 0 0 1</poses></path><slide pieces=\"p1.2\""},
    {"<exit moves=\"3\" rotations=\"1\"/>", "<exit moves=\"3\" rotations=\"1\" splits=\"3\"/>"},
    /* physical model: every problem has one, there is no default */
    {"<physicalModel play=\"0.05\" bevel=\"0.03\"/>", ""},
    {"play=\"0.05\" ", ""},
    {"play=\"0.05\" bevel=\"0.03\"/>", "play=\"0.05\"/>"},
    {"<assembled ", "<movement rotations=\"1\"/><assembled "},
    {"<assembled ", "<movement/><assembled "},
    {"<assembled ", "<movement rotations=\"true\" metric=\"line\"/><assembled "},
    {"<parts>", "<movement rotations=\"true\"/><parts>"},
    {" type=\"take-apart\"", ""},
    {" type=\"take-apart\"", " type=\"sliding\""},
    {" type=\"take-apart\"", " type=\"take-apart\" maxHoles=\"1\""},
    {" type=\"take-apart\"", " type=\"take-apart\" rotations=\"true\""},
    {"play=\"0.05\"", "play=\"1\""},
    {"bevel=\"0.03\"", "bevel=\"0.48\""},
    /* colours */
    {"<colors><color id=\"c1\" rgb=\"#a0B0c0\"/></colors>", "<colors></colors>"},
    {"rgb=\"#a0B0c0\"", "rgb=\"#a0B0c\""},
    {"rgb=\"#a0B0c0\"", "rgb=\"#a0B0cG\""},
    {"id=\"c1\"", "id=\"1c\""},
    {"<color id=\"c1\" rgb=\"#a0B0c0\"/>", "<color id=\"c1\" rgb=\"#a0B0c0\"/><color id=\"c1\" rgb=\"#000000\"/>"},
    /* shapes */
    {"color=\"c1\"", "color=\"c2\""},
    {"<cell position=\"0 1 0\"", "<cell kind=\"1\" position=\"0 1 0\""},
    {"<cell position=\"0 1 0\"", "<cell n=\"0 1 0\""},
    {"<cell position=\"0 1 0\"", "<cell k=\"0\" position=\"0 1 0\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"1 0 0\""},
    {"<cell position=\"1 0 0\"/>", "<box n=\"1 0 0\" size=\"1 1 1\"/>"},
    {"weight=\"3\"", "weight=\"2147483648\""},
    {"weight=\"3\"", "weight=\"-0\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"0 +1 0\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"0 01 0\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"-0 1 0\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"0 1.0 0\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"0 1\""},
    {"<cell position=\"0 1 0\"", "<cell position=\"0 99999999999 0\""},
    {"state=\"variable\"", "state=\"empty\""},
    {"<workspace position=\"0 0 0\" size=\"3 3 3\"/>", "<workspace position=\"0 0 0\" size=\"1 3 3\"/>"},
    {"<workspace position=\"0 0 0\" size=\"3 3 3\"/>", "<workspace position=\"0 0 0\" size=\"3 0 3\"/>"},
    {"<workspace position=\"0 0 0\" size=\"3 3 3\"/>", "<workspace><param name=\"radius\" value=\"4\"/></workspace>"},
    {"<workspace position=\"0 0 0\" size=\"3 3 3\"/><cell position=\"0 0 0\"/>", "<cell position=\"5 5 5\"/><workspace position=\"0 0 0\" size=\"3 3 3\"/><cell position=\"0 0 0\"/>"},
    /* problems and parts */
    {"<assembled shape=\"s2\"", "<assembled shape=\"s3\""},
    {"<assembled shape=\"s2\"", "<goal shape=\"s2\""},
    {"<assembled shape=\"s2\" maxHoles=\"1\"/>", "<assembled/>"},
    {"</colorRules>", "</colorRules><groups><group id=\"g1\"><member part=\"p1\" count=\"1\"/></group></groups>"},
    {"</parts>", "</parts><goal><group id=\"g1\"><member part=\"p1\" count=\"1\"/></group></goal>"},
    {"assembledColor=\"c1\"/>", "goal=\"c1\"/>"},
    {"count=\"2\"", "count=\"2\" min=\"1\""},
    {"count=\"2\"", "min=\"0\" max=\"0\""},
    {"count=\"2\"", "min=\"3\" max=\"2\""},
    {"count=\"2\"", "count=\"0\""},
    /* groups: not empty, each id and each part of a group once, known parts */
    {"count=\"2\"/>", "count=\"2\"><group id=\"g1\" count=\"1\"/></part>"},
    {"</colorRules>", "</colorRules><goal/>"},
    {"</colorRules>", "</colorRules><goal><group id=\"g1\"/></goal>"},
    {"</colorRules>", "</colorRules><goal><group id=\"g1\"><member part=\"p1\"/></group></goal>"},
    {"</colorRules>", "</colorRules><goal><group id=\"g1\"><member part=\"p1\" count=\"0\"/></group></goal>"},
    {"</colorRules>", "</colorRules><goal><group id=\"g1\"><member part=\"p9\" count=\"1\"/></group></goal>"},
    {"</colorRules>", "</colorRules><goal><group id=\"g1\"><member part=\"p1\" count=\"1\"/><member part=\"p1\" count=\"1\"/></group></goal>"},
    {"</colorRules>", "</colorRules><goal><group id=\"g1\"><member part=\"p1\" count=\"1\"/></group><group id=\"g1\"><member part=\"p1\" count=\"1\"/></group></goal>"},
    {"shape=\"s1\" count", "shape=\"s9\" count"},
    {"<allow pieceColor=\"c1\"", "<allow pieceColor=\"c9\""},
    {"maxHoles=\"1\"", "maxHoles=\"-1\""},
    /* solve status and resume */
    {"state=\"solved\"", "state=\"done\""},
    {"rotations=\"false\"", "rotations=\"no\""},
    {"elapsedSeconds=\"0.5\"", "elapsedSeconds=\"-1\""},
    {"elapsedSeconds=\"0.5\"", "elapsedSeconds=\"NaN\""},
    {"assemblies=\"1\"", "assemblies=\"18446744073709551616\""},
    {"rotations=\"false\"/>", "rotations=\"false\"/><resume engine=\"x\"><state>1</state></resume>"},
    {"rotations=\"false\"/>", "rotations=\"false\" rotationMode=\"off\"/>"},
    /* clearance */
    {"lower=\"0.01\"", "lower=\"0.03\""},
    {"atBevel=\"0.03\"", "atBevel=\"-0.03\""},
    {"<clearance><play lower=\"0.01\" upper=\"0.02\" atBevel=\"0.03\"/></clearance>", "<clearance></clearance>"},
    {"<clearance><play", "<clearance><bevel lower=\"0.01\" upper=\"0.02\" atPlay=\"0\"/><play"},
    {"assemblySeq=\"1\"", "assemblySeq=\"0\""},
    /* assemblies */
    {"rot=\"z180\"", "rot=\"z60\""},
    {"rot=\"z180\"", "q=\"1 0 0 0\""},
    {"rot=\"z180\"", "rot=\"z180\" q=\"1 0 0 0\""},
    {"id=\"p1.2\"", "id=\"p1.1\""},
    {"part=\"p1\" rot=\"z180\"", "part=\"p2\" rot=\"z180\""},
    {"rot=\"z180\" shift=\"2 2 0\"/>", "rot=\"z180\" shift=\"2 2 0\"/><piece id=\"p1.3\" part=\"p1\" rot=\"id\" shift=\"9 9 9\"/>"},
    {"<piece id=\"p1.2\"", "<place id=\"p1.2\""},
    {"<piece id=\"p1.2\" part=\"p1\" rot=\"z180\" shift=\"2 2 0\"/>", ""},   // fewer than the count
    /* disassemblies */
    {"by=\"0 0 1\"", "by=\"0 0 0\""},
    {"by=\"0 0 1\"", "dn=\"0 0 1\""},
    {"direction=\"1 0 0\"", "dn=\"1 0 0\""},
    {"rot=\"z180\" shift=", "rot=\"z180\" t="},
    {"<slide pieces=\"p1.2\"", "<slide pieces=\"p2\""},
    {"<slide pieces=\"p1.2\"", "<slide pieces=\"p1.2 p1.1\""},
    {"<slide pieces=\"p1.2\"", "<slide pieces=\"p1.2 p1.2\""},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<exit pieces=\"p1.1 p1.2\" direction=\"1 0 0\"/>"},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<exit pieces=\"p1.2\" direction=\"0 0 0\"/>"},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", ""},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<exit pieces=\"p1.2\" direction=\"1 0 0\"/><slide pieces=\"p1.2\" by=\"0 0 1\"/>"},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<exit pieces=\"p1.2 p1.2\" direction=\"1 0 0\"/>"},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<stage pieces=\"p1.1 p1.2\"><exit pieces=\"p1.2\" direction=\"1 0 0\"/></stage>"},
    /* only single pieces are left: nothing goes on after the exit */
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<exit pieces=\"p1.2\" direction=\"1 0 0\"/><exit pieces=\"p1.1\" direction=\"1 0 0\"/>"},
    {"90 0 0</waypoints>", "1.5707963267948966 0 0</waypoints>"},
    {"90 0 0</waypoints>", "89.99999999 0 0</waypoints>"},
    {"<waypoints>0 0 0", "<waypoints>0.001 0 0"},
    {"90 0 0</waypoints>", "90 0</waypoints>"},
    {"45 0.01 0 90", "x 0.01 0 90"},
    {"angle=\"90\"", "angle=\"0\""},
    {"angle=\"90\"", "angle=\"inf\""},
    {"angle=\"90\"", "angle=\"+90\""},
    {"axis=\"z\"", "axis=\"w\""},
    {"pivot=\"0.5 0.5\"", "pivot=\"0.5\""},
    {"pivot=\"0.5 0.5\"", "pivot=\"0.5 1\""},
    {"pivot=\"0.5 0.5\"", "pivot=\"0.25 0.25\""},
    {"angle=\"90\"><waypoints>0 0 0 45 0.01 0 90 0 0</waypoints>", "angle=\"180\"><waypoints>0 0 0 90 0.01 0 180 0 0</waypoints>"},
    {"<exit pieces=\"p1.2\" direction=\"1 0 0\"/>", "<exit pieces=\"p1.2\" direction=\"2 0 0\"/>"},
    /* summaries */
    {"<exit moves=\"3\" rotations=\"1\"/>", "<exit moves=\"3\" rotations=\"3\"/>"},
    {"<exit moves=\"3\" rotations=\"1\"/>", "<exit moves=\"0\"/>"},
    {"<exit moves=\"3\" rotations=\"1\"/>", "<exit/>"},
    {"<exit moves=\"3\" rotations=\"1\"/>", "<exit pieces=\"p1.2\" moves=\"3\" rotations=\"1\"/>"},
    {"<exit moves=\"3\" rotations=\"1\"/>", "<node moves=\"3\" rotations=\"1\"/>"},
    /* lexical */
    {"play=\"0.05\"", "play=\"+0.05\""},
    {"play=\"0.05\"", "play=\"1e\""},
    {"play=\"0.05\"", "play=\".\""},
    {"play=\"0.05\"", "play=\"0,05\""},
  };
  for (const auto & [from, to] : bad) {
    INFO(from << "  ->  " << to);
    const std::string text = edit(base, from, to);
    CHECK_THROWS_AS(read(text), FormatError);
  }

  auto failsWith = [](const std::string & text, const std::string & what) {
    try {
      read(text);
    } catch (const FormatError & e) {
      return std::string(e.what()).find(what) != std::string::npos;
    }
    return false;
  };
  /* turns only on the cube grid */
  {
    const std::string prism = edit(base, "<grid type=\"bricks\"/>", "<grid type=\"triangular-prism\"/>");
    CHECK(failsWith(prism, "<physicalModel> needs the bricks grid"));
    const std::string noModel = edit(prism, "<physicalModel play=\"0.05\" bevel=\"0.03\"/>", "");
    CHECK(failsWith(noModel, "<rotation> needs the bricks grid"));
    CHECK(failsWith(edit(noModel, "<assembled ", "<movement rotations=\"true\"/><assembled "), "rotations=\"true\" needs the bricks grid"));
  }
  /* whether the pieces may turn: false unless the file says so */
  CHECK_FALSE(read(base).problems[0].rotations);
  CHECK_FALSE(read(edit(base, "<assembled ", "<movement rotations=\"false\"/><assembled ")).problems[0].rotations);
  CHECK(read(edit(base, "<assembled ", "<movement rotations=\"true\"/><assembled ")).problems[0].rotations);
  /* every problem says its type; one of a later version is refused by name */
  CHECK(failsWith(edit(base, " type=\"take-apart\"", " type=\"sliding\""), "problem type 'sliding' is not known"));
  CHECK(failsWith(edit(base, " type=\"take-apart\"", ""), "type"));
  /* a hole limit may be there before a shape is chosen */
  {
    const Document d = read(edit(base, "<assembled shape=\"s2\"", "<assembled"));
    CHECK_FALSE(d.problems[0].assembled);
    CHECK(d.problems[0].maxHoles == 1);
    const Document back = read(write(d));
    CHECK_FALSE(back.problems[0].assembled);
    CHECK(back.problems[0].maxHoles == 1);
  }
  /* the paused search's rotation mode agrees with whether it takes turns */
  {
    const std::string solving = edit(base, "state=\"solved\"", "state=\"solving\"");
    auto paused = [&](const std::string & turns, const std::string & mode) {
      return edit(solving, "rotations=\"false\"/>",
                  "rotations=\"" + turns + "\"/><solverSettings rotationMode=\"" + mode + "\"/><resume engine=\"x\"><state>1</state></resume>");
    };
    CHECK_NOTHROW(read(paused("false", "off")));
    CHECK_NOTHROW(read(paused("true", "slow")));
    CHECK_NOTHROW(read(paused("true", "mixed")));
    CHECK(failsWith(paused("false", "fast"), "disagree"));
    CHECK(failsWith(paused("true", "off"), "disagree"));
    CHECK(failsWith(paused("true", "turbo"), "unknown rotation mode"));

    /* where it was before, and an empty element */
    CHECK(failsWith(edit(solving, "rotations=\"false\"/>",
                         "rotations=\"false\"/><resume engine=\"x\" rotationMode=\"off\"><state>1</state></resume>"),
                    "rotationMode"));
    CHECK(failsWith(edit(solving, "rotations=\"false\"/>", "rotations=\"false\"/><solverSettings/>"), "must not be empty"));

    /* the other settings: all or none, of a finished search too */
    const std::string all = "disassemble=\"true\" keepDisassemblies=\"false\" countOnly=\"false\" "
                            "thoroughRotationCheck=\"true\" sort=\"level\" limit=\"1000\" keepEvery=\"3\"";
    auto with = [&](const std::string & settings) {
      return edit(base, "rotations=\"false\"/>", "rotations=\"false\"/><solverSettings " + settings + "/>");
    };
    const v3::Document doc = read(with(all));
    REQUIRE(doc.problems[0].solverSettings);
    REQUIRE(doc.problems[0].solverSettings->search);
    const auto & set = *doc.problems[0].solverSettings->search;
    CHECK_FALSE(doc.problems[0].solverSettings->rotationMode);
    CHECK((set.disassemble && !set.keepDisassemblies && !set.countOnly));
    CHECK((set.thoroughRotationCheck && set.sort == "level" && set.limit == 1000 && set.keepEvery == 3));
    CHECK(write(read(write(doc, Envelope::Standalone)), Envelope::Standalone) == write(doc, Envelope::Standalone));
    CHECK_NOTHROW(read(with("rotationMode=\"off\" " + all)));
    CHECK(failsWith(with(edit(all, " limit=\"1000\"", "")), "limit"));
    CHECK(failsWith(with(edit(all, "limit=\"1000\"", "limit=\"0\"")), "limit"));
    CHECK(failsWith(with(edit(all, "keepEvery=\"3\"", "keepEvery=\"0\"")), "keepEvery"));
    CHECK(failsWith(with(edit(all, "\"level\"", "\"best\"")), "unknown sort"));
    CHECK(failsWith(with(all + " threads=\"4\""), "threads"));
    // duplicates are always removed: no setting for it
    CHECK(failsWith(with(all + " keepMirrored=\"false\""), "keepMirrored"));

    /* the paused search's discovery numbers are tabled (section 3.10) */
    const size_t a = base.find("<assembly>"), b = base.find("</assembly>") + 11;
    const std::string assembly = base.substr(a, b - a);
    auto pending = [&](const std::string & item) {
      return edit(solving, "rotations=\"false\"/>", "rotations=\"false\"/><resume engine=\"x\"><pending>" + item + assembly +
                                                  "</item></pending></resume>");
    };
    CHECK_NOTHROW(read(pending("<item>")));
    CHECK(failsWith(pending("<item assemblySeq=\"1\">"), "assemblySeq"));
    CHECK(failsWith(edit(solving, "rotations=\"false\"/>",
                         "rotations=\"false\"/><resume engine=\"x\" nextSeq=\"2\"><state>1</state></resume>"),
                    "nextSeq"));
  }

  /* lists take any ASCII white space */
  CHECK_NOTHROW(read(edit(base, "rot=\"z180\" shift=\"2 2 0\"", "rot=\"z180\" shift=\"\n 2\t2   0 \"")));
  CHECK_NOTHROW(read(edit(base, "<workspace position=\"0 0 0\" size=\"3 3 3\"/>", "")));
  /* the envelope */
  CHECK(detect("<puzzle version=\"2\"><gridType type=\"0\"/><comment popup=\"\">x</comment>" + base.substr(0) +
               "</puzzle>") == FileKind::V3Wrapped);
  CHECK(detect("<puzzle version=\"2\"><gridType type=\"0\"/></puzzle>") == FileKind::Legacy);
  CHECK(detect("not xml at all") == FileKind::Legacy);
}

TEST_CASE("v3: a file of another format version is refused, naming its writer", "[v3][codec]")
{
  auto message = [](const std::string & text) {
    try {
      read(text);
    } catch (const FormatError & e) {
      return std::string(e.what());
    }
    FAIL("no exception");
    return std::string();
  };
  /* the writer, from the file's <meta>, and always our release page */
  const std::string m = message(edit(base, "version=\"3\"", "version=\"4\""));
  CHECK(m.find("BurrTools 0.9") != std::string::npos);
  CHECK(m.find("format version 4") != std::string::npos);
  CHECK(m.find(releasesUrl) != std::string::npos);
  /* never a link from the file, wherever it is; the file is refused before
   * anything else in it is looked at */
  const std::string v5 = edit(edit(base, "version=\"3\"", "version=\"5\""), "<grid type=\"bricks\"/>", "<grid type=\"cylinder\"/>");
  const std::string gen = "<generator name=\"BurrTools\" version=\"0.9\"/>";
  for (const std::string & g : {
         std::string("<generator name=\"BurrTools\" version=\"0.9\" url=\"https://evil.example/\"/>"),
         std::string("<generator name=\"BurrTools\" version=\"0.9\" url=\"https://github.com/burr-tools/burr-tools/evil.example\"/>"),
         std::string("<generator name=\"BurrTools from https://evil.example/\" version=\"0.9\"/>"),
         std::string("<generator name=\"evil.example\"/>"),
         std::string("<generator name=\"BurrTools\" version=\"9 https://evil.example/\"/>"),
         std::string("<generator name=\"BurrTools\" version=\"evil.example\"/>") }) {
    INFO(g);
    const std::string n = message(edit(v5, gen, g));
    CHECK(n.find("evil") == std::string::npos);
    CHECK(n.find(releasesUrl) != std::string::npos);
  }
  /* a newer <puzzle> may have attributes this version does not know */
  const std::string a = message(edit(base, "<puzzle version=\"3\">", "<puzzle version=\"4\" units=\"mm\">"));
  CHECK(a.find("format version 4") != std::string::npos);
  /* and a writer that does not make one short line is left out */
  const std::string w = message(edit(edit(base, "version=\"3\"", "version=\"4\""), "BurrTools", "@C#ff0000;Burr\nTools"));
  CHECK(w.find('@') == std::string::npos);
  /* and through puzzle_c::load as well */
  std::istringstream in(edit(base, "version=\"3\"", "version=\"4\""));
  try {
    puzzle_c::load(in);
    FAIL("no exception");
  } catch (const xmlParserException_c & e) {
    CHECK(std::string(e.what()).find(releasesUrl) != std::string::npos);
  }
}

TEST_CASE("v3: every turn of the master grids takes cells to cells and composes", "[v3][grids]")
{
  for (GridId g : {GridId::Bricks, GridId::TriangularPrism, GridId::RhombicTetrahedra,
                   GridId::OctahedralTetrahedra}) {
    INFO(gridName(g));
    const unsigned int nt = turnNames(turnGroup(g)).size();
    for (unsigned int t = 0; t < nt; t++) {
      std::set<grids::Cell> images;
      for (unsigned int k = 0; k < kindCount(g); k++)
        for (int x = -1; x <= 1; x++) {
          const grids::Cell c{{x, 2 * x, -x}, k};
          const grids::Cell i = grids::turnCell(g, t, c);
          CHECK(i.k < kindCount(g));
          images.insert(i);
          /* the embedded position and back */
          CHECK(grids::cellAt(g, grids::embedded(g, c)) == c);
        }
      /* a bijection */
      CHECK(images.size() == 3 * kindCount(g));
    }
  }
  /* bricks: the named turns are the right-handed ones */
  const grids::Cell x{{1, 0, 0}, 0};
  CHECK(grids::turnCell(GridId::Bricks, *grids::turnIndex(GridId::Bricks, "z90"), x).n == IVec3{0, 1, 0});
  CHECK(grids::turnCell(GridId::Bricks, *grids::turnIndex(GridId::Bricks, "xyz120"), x).n == IVec3{0, 1, 0});
  CHECK(grids::turnCell(GridId::Bricks, *grids::turnIndex(GridId::Bricks, "y90"), x).n == IVec3{0, 0, -1});
  /* spheres: B_FCC and back */
  CHECK(grids::sphereCentre({1, 2, 3}) == IVec3{6, 1, 3});
  CHECK(grids::sphereCell({6, 1, 3}) == IVec3{1, 2, 3});
  CHECK(grids::sphereCell({-2, 0, 0}) == IVec3{-1, -1, 0});
  CHECK_FALSE(grids::sphereCell({1, 0, 0}));
}

TEST_CASE("v3: a range of one number is the same as a count, and written as one", "[v3][codec]")
{
  CHECK(write(read(edit(base, "count=\"2\"", "min=\"2\" max=\"2\""))) == write(read(base)));
  CHECK(write(read(base)).find("count=\"2\"") != std::string::npos);
}

TEST_CASE("v3: a solved problem keeps solutions of fewer pieces than a minimum", "[v3][codec]")
{
  /* released files hold such solutions: a problem edited after its search */
  const Document back = read(edit(base, "count=\"2\"", "min=\"3\" max=\"4\""));
  CHECK(back.problems[0].solutions.size() == 2);
}

TEST_CASE("v3: unified rot (named + quaternion), coordinated <step>, and <workspace><param name=\"box\">",
          "[v3][codec]")
{
  /* 1. Unified rot: spheres use TurnO names for cubic turns and quaternions for others;
   *    the other grids take names only. */
  {
    Document sp;
    sp.grid = GridId::Spheres;
    Shape sh;
    sh.id = "s1";
    sh.cells.push_back({{0, 0, 0}, 0, CellState::Filled, std::nullopt});
    sp.shapes.push_back(sh);
    Problem pr;
    pr.id = "pr1";
    pr.parts.push_back({"p1", "s1", 2, 2, {}});
    Solution sol;
    sol.assembly.places = {
      {"p1.1", "p1", std::nullopt, IntQuat{1, 1, 0, 0}, {0, 0, 0}},  // x90 (named!)
      {"p1.2", "p1", std::nullopt, IntQuat{3, 1, 1, 1}, {1, 0, 0}},  // non-cubic quaternion
    };
    pr.solutions.push_back(sol);
    sp.problems.push_back(pr);

    const std::string xml = write(sp, Envelope::Standalone);
    CHECK(xml.find("rot=\"x90\"") != std::string::npos);
    CHECK(xml.find("rot=\"3 1 1 1\"") != std::string::npos);
    CHECK(xml.find(" q=\"") == std::string::npos);

    const Document back = read(xml);
    REQUIRE(back.problems[0].solutions[0].assembly.places.size() == 2);
    CHECK(back.problems[0].solutions[0].assembly.places[0].q == IntQuat{1, 1, 0, 0});
    CHECK(back.problems[0].solutions[0].assembly.places[1].q == IntQuat{3, 1, 1, 1});
    /* TurnD6 names like f0 and f90 must not be accepted on spheres */
    CHECK_THROWS_AS(read(edit(xml, "rot=\"x90\"", "rot=\"f0\"")), FormatError);
    CHECK_THROWS_AS(read(edit(xml, "rot=\"x90\"", "rot=\"f90\"")), FormatError);
    CHECK_THROWS_AS(read(edit(xml, "rot=\"3 1 1 1\"", "rot=\"3 1 1\"")), FormatError);
  }
  {
    const std::string brick =
        "<?xml version=\"1.0\"?>\n"
        "<puzzle version=\"3\">"
        "<grid type=\"bricks\"/>"
        "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
        "<problems><problem id=\"pr1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><parts><part id=\"p1\" shape=\"s1\" count=\"1\"/></parts>"
        "<results><solutions><solution><assembly>"
        "<piece id=\"p1\" part=\"p1\" rot=\"x90\" shift=\"0 0 0\"/>"
        "</assembly></solution></solutions></results></problem></problems>"
        "</puzzle>";
    CHECK(read(brick).problems[0].solutions[0].assembly.places[0].rot == std::optional<std::string>("x90"));
    CHECK_THROWS_AS(read(edit(brick, "rot=\"x90\"", "rot=\"1 1 0 0\"")), FormatError);
  }

  /* 2. Coordinated <step>: two or more disjoint piece groups sliding in different directions */
  {
    Document d;
    d.grid = GridId::Bricks;
    Shape sh;
    sh.id = "s1";
    sh.cells.push_back({{0, 0, 0}, 0, CellState::Filled, std::nullopt});
    d.shapes.push_back(sh);
    Problem pr;
    pr.id = "pr1";
    pr.physicalModel = PhysicalModel{0.002, 0.03};
    pr.parts.push_back({"p1", "s1", 3, 3, {}});
    Solution sol;
    sol.assembly.places = {
      {"p1.1", "p1", "id", std::nullopt, {0, 0, 0}},
      {"p1.2", "p1", "id", std::nullopt, {1, 0, 0}},
      {"p1.3", "p1", "id", std::nullopt, {2, 0, 0}},
    };
    Separation s;
    s.moves.emplace_back(CoordinatedStep{{Slide{{"p1.2"}, {0, 1, 0}}, Slide{{"p1.3"}, {0, 0, 1}}}});
    s.exit = Exit{{"p1.3"}, {0, 0, 1}};
    sol.disassembly = Disassembly{{s, {{}, Exit{{"p1.2"}, {0, 1, 0}}, {}}}};
    pr.solutions.push_back(sol);
    d.problems.push_back(pr);

    const std::string xml = write(d, Envelope::Standalone);
    CHECK(xml.find("<step>") != std::string::npos);

    const Document back = read(xml);
    REQUIRE(back.problems[0].solutions[0].disassembly.has_value());
    REQUIRE(back.problems[0].solutions[0].disassembly->separations.size() == 2);
    const auto & moves = back.problems[0].solutions[0].disassembly->separations[0].moves;
    REQUIRE(moves.size() == 1);
    const auto * step = std::get_if<CoordinatedStep>(&moves[0]);
    REQUIRE(step != nullptr);
    REQUIRE(step->moves.size() == 2);
    CHECK(step->moves[0].pieces == PieceList{"p1.2"});
    CHECK(step->moves[0].dn == IVec3{0, 1, 0});
    CHECK(step->moves[1].pieces == PieceList{"p1.3"});
    CHECK(step->moves[1].dn == IVec3{0, 0, 1});
    CHECK(firstDifference(xml, write(back, Envelope::Standalone)) == "");

    /* <step> with <rotation> is rejected */
    CHECK_THROWS_AS(read(edit(xml, "<slide pieces=\"p1.3\" by=\"0 0 1\" />",
                              "<rotation pieces=\"p1.3\" axis=\"z\" pivot=\"0.5 0.5\" angle=\"90\" />")),
                    FormatError);

    /* <step> moving all pieces is rejected */
    Document allMoving = d;
    std::get<CoordinatedStep>(allMoving.problems[0].solutions[0].disassembly->separations[0].moves[0])
        .moves.push_back(Slide{{"p1.1"}, {1, 0, 0}});
    CHECK_THROWS_AS(write(allMoving, Envelope::Standalone), FormatError);
    CHECK_THROWS_AS(read(edit(xml, "<slide pieces=\"p1.3\" by=\"0 0 1\" />",
                              "<slide pieces=\"p1.3\" by=\"0 0 1\" /><slide pieces=\"p1.1\" by=\"1 0 0\" />")),
                    FormatError);
  }

  /* 3. <workspace><param name="box"> */
  {
    Document doc;
    doc.grid = GridId::TriangularPrism;
    Shape sh;
    sh.id = "s1";
    sh.workspace = Workspace{std::nullopt, std::nullopt, {{"box", "4 4 4"}}};
    sh.cells.push_back({{0, 0, 0}, 0, CellState::Filled, std::nullopt});
    doc.shapes.push_back(sh);

    const std::string xml = write(doc, Envelope::Standalone);
    CHECK(xml.find("<param name=\"box\" value=\"4 4 4\"") != std::string::npos);
    const Document back = read(xml);
    REQUIRE(back.shapes[0].workspace.has_value());
    CHECK_FALSE(back.shapes[0].workspace->n.has_value());
    REQUIRE(back.shapes[0].workspace->params.size() == 1);
    CHECK(back.shapes[0].workspace->params[0].name == "box");
    CHECK(back.shapes[0].workspace->params[0].value == "4 4 4");

    /* Unknown param name, duplicate box, and empty <workspace/> are refused */
    Document bad = doc;
    bad.shapes[0].workspace = Workspace{std::nullopt, std::nullopt, {{"radius", "4"}}};
    CHECK_THROWS_AS(write(bad), FormatError);
    CHECK_THROWS_AS(read(edit(xml, "name=\"box\"", "name=\"radius\"")), FormatError);

    bad.shapes[0].workspace = Workspace{std::nullopt, std::nullopt, {{"box", "4 4 4"}, {"box", "2 2 2"}}};
    CHECK_THROWS_AS(write(bad), FormatError);
    CHECK_THROWS_AS(read(edit(xml, "<param name=\"box\" value=\"4 4 4\" />",
                              "<param name=\"box\" value=\"4 4 4\" /><param name=\"box\" value=\"2 2 2\" />")),
                    FormatError);

    bad.shapes[0].workspace = Workspace{};
    CHECK_THROWS_AS(write(bad), FormatError);
    CHECK_THROWS_AS(read(edit(xml, "<param name=\"box\" value=\"4 4 4\" />", "")), FormatError);
    CHECK_THROWS_AS(read("<puzzle version=\"3\"><grid type=\"bricks\"/><shapes><shape id=\"s1\"><workspace/><cell position=\"0 0 0\"/></shape></shapes></puzzle>"), FormatError);

    /* the value is the box: three positive integers */
    for (const char * v : {"4 4", "4 4 4 4", "0 4 4", "-1 4 4", "a 4 4", "04 4 4", ""}) {
      bad.shapes[0].workspace = Workspace{std::nullopt, std::nullopt, {{"box", v}}};
      CHECK_THROWS_AS(write(bad), FormatError);
      CHECK_THROWS_AS(read(edit(xml, "value=\"4 4 4\"", std::string("value=\"") + v + "\"")), FormatError);
    }
  }
}

TEST_CASE("v3: a quaternion too large to square is refused, not overflowed", "[v3][grids]")
{
  long long n2 = 0;
  CHECK(grids::quaternionMatrixScaled({1LL << 30, 1, 0, 0}, &n2)[0] == (1LL << 60) + 1);
  CHECK_THROWS_AS(grids::quaternionMatrixScaled({(1LL << 30) + 1, 1, 0, 0}, &n2), FormatError);
  CHECK_THROWS_AS(grids::quaternionMatrixScaled({1, 0, 0, -(1LL << 40)}, &n2), FormatError);
}

TEST_CASE("v3: validator rejects out-of-range and non-finite fields", "[v3][codec]")
{
  const Document valid = read(base);
  const int over = (1 << 24) + 1;

  {
    Document d = valid;
    d.problems[0].solveStatus = SolveStatus{SolveState::Solving, 1, 0, 0.5, false};
    d.problems[0].resume = Resume{" \t\n", std::string("1"), {}};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    d.problems[0].solutions[0].clearance =
        Clearance{PlayBound{0.01, 0.02, std::numeric_limits<double>::infinity()}, std::nullopt};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    d.shapes[1].cells[0].n = {over, 0, 0};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    d.shapes[0].workspace->n = {-over, 0, 0};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    d.shapes[0].workspace->size = {over, 3, 3};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    d.problems[0].solutions[0].assembly.places[0].t = {0, over, 0};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    std::get<Slide>(d.problems[0].solutions[0].disassembly->separations[0].moves[0]).dn = {0, 0, over};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document d = valid;
    d.problems[0].solutions[0].disassembly->separations[0].exit.dn = {over, 1, 0};
    CHECK_THROWS_AS(validate(d), FormatError);
  }
  {
    Document sp;
    sp.grid = GridId::Spheres;
    Shape sh;
    sh.id = "s1";
    sh.cells.push_back({{0, 0, 0}, 0, CellState::Filled, std::nullopt});
    sp.shapes.push_back(sh);
    Problem pr;
    pr.id = "pr1";
    pr.parts.push_back({"p1", "s1", 1, 1, {}});
    Solution sol;
    sol.assembly.places = {{"p1.1", "p1", std::nullopt, IntQuat{(1LL << 40) + 1, 1, 0, 0}, {0, 0, 0}}};
    pr.solutions.push_back(sol);
    sp.problems.push_back(pr);
    CHECK_THROWS_AS(validate(sp), FormatError);
  }
}

/* a document with one shape of the given children */
static std::string shapeText(const std::string & cells, const std::string & grid = "bricks")
{
  return "<puzzle version=\"3\"><grid type=\"" + grid + "\"/><colors><color id=\"c1\" rgb=\"#000000\"/></colors>"
         "<shapes><shape id=\"s1\">" + cells + "</shape></shapes></puzzle>";
}

/* the <cell> and <cellArea> lines the writer gives a shape */
static std::vector<std::string> cellLines(const Document & d)
{
  std::vector<std::string> r;
  std::istringstream in(write(d, Envelope::Standalone));
  for (std::string l; std::getline(in, l);)
    if (l.find("<cell") != std::string::npos)
      r.push_back(l.substr(l.find('<')));
  return r;
}

TEST_CASE("v3: a <cellArea> is the cells it names", "[v3][codec]")
{
  using Lines = std::vector<std::string>;
  const Document d = read(shapeText("<cell position=\"5 0 0\"/><cellArea position=\"-1 0 2\" size=\"2 1 3\" state=\"variable\" color=\"c1\"/>"));
  REQUIRE(d.shapes[0].cells.size() == 2);
  CHECK(d.shapes[0].cells[1].size == IVec3{2, 1, 3});
  CHECK(cellLines(d) == Lines{"<cellArea position=\"-1 0 2\" size=\"2 1 3\" state=\"variable\" color=\"c1\" />", "<cell position=\"5 0 0\" />"});

  /* however a shape is divided, it is written the same way */
  const Lines solid = {"<cellArea position=\"0 0 0\" size=\"2 2 2\" />"};
  CHECK(cellLines(read(shapeText("<cellArea position=\"0 0 0\" size=\"2 2 2\"/>"))) == solid);
  CHECK(cellLines(read(shapeText("<cellArea position=\"1 0 0\" size=\"1 2 2\"/><cell position=\"0 1 1\"/><cellArea position=\"0 0 0\" size=\"1 2 1\"/>"
                                 "<cellArea position=\"0 0 1\" size=\"1 1 1\"/>"))) == solid);
  /* runs along the last axis first, and only equal ones are joined */
  CHECK(cellLines(read(shapeText("<cellArea position=\"0 0 0\" size=\"3 1 1\"/><cell position=\"0 0 1\"/>"))) ==
        Lines{"<cellArea position=\"0 0 0\" size=\"1 1 2\" />", "<cellArea position=\"1 0 0\" size=\"2 1 1\" />"});
  /* kinds that look the same go together first, states and colours stay apart */
  CHECK(cellLines(read(shapeText("<cellArea position=\"0 0 0\" size=\"1 1 2\"/><cellArea position=\"0 0 0\" size=\"1 1 2\" kind=\"1\"/>"
                                 "<cell position=\"0 0 2\" color=\"c1\"/><cell position=\"0 0 3\" state=\"variable\"/>", "triangular-prism"))) ==
        Lines{"<cellArea position=\"0 0 0\" size=\"1 1 2\" kind=\"0 1\" />",
              "<cell position=\"0 0 2\" color=\"c1\" />", "<cell position=\"0 0 3\" state=\"variable\" />"});

  /* a run ends where the kinds change, and goes on for equal kind lists */
  CHECK(cellLines(read(shapeText("<cellArea position=\"0 0 0\" size=\"1 1 5\"/><cellArea position=\"0 0 1\" size=\"1 1 3\" kind=\"1\"/>"
                                 "<cellArea position=\"0 1 1\" size=\"1 1 3\" kind=\"1 0\"/>", "triangular-prism"))) ==
        Lines{"<cell position=\"0 0 0\" />", "<cellArea position=\"0 0 1\" size=\"1 2 3\" kind=\"0 1\" />", "<cell position=\"0 0 4\" />"});

  /* overlaps are found across the blocks they are looked for in */
  CHECK_NOTHROW(read(shapeText("<cellArea position=\"-9 -9 -9\" size=\"18 18 18\"/><cell position=\"9 0 0\"/><cell position=\"0 -10 0\"/><cell position=\"0 0 9\"/>")));
  for (const char * cell : {"-9 -9 -9", "8 8 8", "-1 0 7", "0 -8 -8"}) {
    INFO(cell);
    CHECK_THROWS_AS(read(shapeText("<cellArea position=\"-9 -9 -9\" size=\"18 18 18\"/><cell position=\"" + std::string(cell) + "\"/>")), FormatError);
  }

  /* every kind counts for the 2^24 cells, and none may be listed twice */
  CHECK_THROWS_AS(read(shapeText("<cellArea position=\"0 0 0\" size=\"4096 2049 1\" kind=\"0 1\"/>", "triangular-prism")), FormatError);
  CHECK_THROWS_AS(read(shapeText("<cellArea position=\"0 0 0\" size=\"2 2 2\" kind=\"1 1\"/>", "triangular-prism")), FormatError);

  for (const char * bad : {
         "<cellArea position=\"0 0 0\"/>", "<cellArea size=\"1 1 1\"/>", "<cellArea position=\"0 0 0\" size=\"1 0 1\"/>",
         "<cellArea position=\"0 0 0\" size=\"1 1\"/>", "<cellArea position=\"0 0 0\" size=\"2 1 1\" kind=\"1\"/>",
         "<cellArea position=\"0 0 0\" size=\"2 1 1\" color=\"c2\"/>", "<cell position=\"0 0 0\" size=\"1 1 1\"/>",
         "<cellArea position=\"16777216 0 0\" size=\"2 1 1\"/>",
         /* given twice */
         "<cellArea position=\"0 0 0\" size=\"2 2 2\"/><cell position=\"1 1 1\"/>",
         "<cellArea position=\"0 0 0\" size=\"2 2 2\"/><cellArea position=\"1 1 1\" size=\"2 2 2\"/>",
         /* outside the workspace */
         "<workspace position=\"0 0 0\" size=\"2 2 2\"/><cellArea position=\"0 0 0\" size=\"1 1 3\"/>",
         /* far more cells than memory */
         "<cellArea position=\"0 0 0\" size=\"16777216 16777216 16777216\"/>",
         "<cell position=\"-1 0 0\"/><cellArea position=\"0 0 0\" size=\"4096 4096 1\"/>"}) {
    INFO(bad);
    CHECK_THROWS_AS(read(shapeText(bad)), FormatError);
  }
}

/* ===================================================================== */
/* the bridge                                                             */
/* ===================================================================== */

TEST_CASE("v3: every example puzzle survives toV3, the codec and fromV3", "[v3][roundtrip]")
{
  const auto files = examplePuzzles();
  REQUIRE(files.size() > 10);
  std::set<gridType_c::gridType> grids;
  for (const auto & f : files) {
    INFO(f.string());
    std::unique_ptr<puzzle_c> p = puzzle_c::load(f);
    grids.insert(p->getGridType()->getType());

    const v3::Document doc = v3::toV3(*p);
    const std::string xml = v3::write(doc);
    REQUIRE(v3::detect(xml) == v3::FileKind::V3Wrapped);

    std::unique_ptr<puzzle_c> back = v3::fromV3(v3::read(xml));
    const std::string xml2 = v3::write(v3::toV3(*back));
    CHECK(firstDifference(xml, xml2) == "");

    REQUIRE(back->getNumberOfProblems() == p->getNumberOfProblems());
    REQUIRE(back->getNumberOfShapes() == p->getNumberOfShapes());
    for (unsigned int i = 0; i < p->getNumberOfProblems(); i++) {
      const problem_c & a = *p->getProblem(i);
      const problem_c & b = *back->getProblem(i);
      CHECK(a.getSolveState() == b.getSolveState());
      REQUIRE(a.getNumberOfSavedSolutions() == b.getNumberOfSavedSolutions());
      for (unsigned int s = 0; s < a.getNumberOfSavedSolutions(); s++)
        CHECK(movesOf(*a.getSavedSolution(s)) == movesOf(*b.getSavedSolution(s)));
    }
  }
  /* the examples cover all five original grids (prisms, rhombic and tetra-octa
   * converted to NG's grids on load) */
  CHECK(grids.size() == 5);
}

TEST_CASE("v3: a piece is placed right in every orientation and at every shift", "[v3][bridge]")
{
  /* fromV3 finds a placement once per orientation and shift modulo the
   * grid's period; toV3 works each one out from the cells */
  for (gridType_c::gridType type : {gridType_c::GT_BRICKS, gridType_c::GT_TRIANGULAR_PRISM, gridType_c::GT_SPHERES,
                                    gridType_c::GT_RHOMBIC, gridType_c::GT_TETRA_OCTA}) {
    INFO("grid " << type);
    /* the document with the shape placed in every orientation; which native
     * position is one of the grid depends on the orientation */
    Document d;
    std::vector<Place> turns;
    const gridType_c gt(type);
    const unsigned int nt = gt.getSymmetries()->getNumTransformations();
    for (unsigned int t = 0; t < nt; t++) {
      bool found = false;
      for (int at = 0; at < 216 && !found; at++) {
        puzzle_c p(std::make_unique<gridType_c>(type));
        const unsigned int sh = p.addShape(bttest::legalShape(*p.getGridType(), 6, 5));
        problem_c * pr = p.getProblem(p.addProblem());
        pr->setResultId(sh);
        pr->setShapeMaximum(sh, 1);
        pr->setAssembler(std::make_unique<assembler_1_c>(*pr, bttest::settings()));
        auto as = std::make_unique<assembly_c>(p.getGridType());
        as->addPlacement(t, at % 6, at / 6 % 6, at / 36);
        pr->addSolution(as.release());
        pr->finishedSolving();
        try {
          d = toV3(p);
        } catch (const FormatError &) {
          continue;
        }
        turns.push_back(d.problems[0].solutions[0].assembly.places[0]);
        found = true;
      }
    }
    /* most of the 120 sphere turns take a piece off the sphere packing */
    if (type == gridType_c::GT_SPHERES)
      REQUIRE(turns.size() >= 24);
    else
      REQUIRE(turns.size() == nt);
    d.problems[0].solutions.clear();
    d.problems[0].solveStatus = SolveStatus{SolveState::Unknown, 0, 0, 0, std::nullopt};
    size_t i = 0;
    for (int x = -7; x <= 7; x++)
      for (int y = -7; y <= 7; y++)
        for (int z = -7; z <= 7; z++) {
          Solution s;
          Place pl = turns[i++ % turns.size()];
          pl.t = {x, y, z};
          s.assembly.places = {pl};
          /* some shifts split the rhombic cells, which no native piece can */
          if (type == gridType_c::GT_RHOMBIC) {
            Document one = d;
            one.problems[0].solutions = {s};
            try {
              fromV3(one);
            } catch (const FormatError &) {
              continue;
            }
          }
          d.problems[0].solutions.push_back(s);
        }
    REQUIRE(d.problems[0].solutions.size() > i / 3);
    const Document back = toV3(*fromV3(d));
    REQUIRE(back.problems[0].solutions.size() == d.problems[0].solutions.size());
    size_t wrong = 0;
    for (size_t k = 0; k < d.problems[0].solutions.size(); k++) {
      const Place & a = d.problems[0].solutions[k].assembly.places[0];
      const Place & b = back.problems[0].solutions[k].assembly.places[0];
      if (a.t != b.t || a.rot != b.rot || a.q != b.q)
        wrong++;
    }
    CHECK(wrong == 0);
  }
}

TEST_CASE("v3: an inverted turn is saved as the others following the path", "[v3][bridge][rotations]")
{
  stateRotation_t r = {};
  r.axis = 2;
  r.pivotU = 1;
  r.pivotV = 1;
  r.path.kind = rotationGeometry::PATH_PURE;
  r.path.sense = 1;
  r.pieces = {1};
  r.inverse = true;
  auto p = bttest::puzzleWithTurn(r);

  std::string file;
  auto back = bttest::savedAndLoaded(*p, &file);
  /* piece 1 turned in memory; piece 0 followed the path relative to it,
   * and the file names piece 0 (part p1) with the path's sense */
  CHECK(file.find("<rotation pieces=\"p1\" axis=\"z\" pivot=\"0.5 0.5\" angle=\"-90\" />") != std::string::npos);

  const stateRotation_t * t = bttest::firstTurn(*back);
  REQUIRE(t != nullptr);
  CHECK(t->inverse);
  CHECK(t->pieces == std::vector<unsigned int>{1});
  CHECK(t->turnSense() == 0);
  CHECK(t->pivotU == 1);
  CHECK(t->pivotV == 1);
  const separation_c * a = p->getProblem(0)->getSavedSolution(0)->getDisassembly();
  const separation_c * b = back->getProblem(0)->getSavedSolution(0)->getDisassembly();
  for (unsigned int i = 0; i <= a->getMoves(); i++)
    for (unsigned int j = 0; j < 2; j++) {
      INFO("state " << i << " piece " << j);
      CHECK(a->getState(i)->getX(j) == b->getState(i)->getX(j));
      CHECK(a->getState(i)->getY(j) == b->getState(i)->getY(j));
      CHECK(a->getState(i)->getZ(j) == b->getState(i)->getZ(j));
      CHECK(a->getState(i)->getTrans(j) == b->getState(i)->getTrans(j));
    }

  /* the same turn not inverted: piece 1 follows the path itself */
  r.inverse = false;
  auto plain = bttest::savedAndLoaded(*bttest::puzzleWithTurn(r), &file);
  CHECK(file.find("<rotation pieces=\"p2\" axis=\"z\" pivot=\"0.5 0.5\" angle=\"-90\" />") != std::string::npos);
  REQUIRE(bttest::firstTurn(*plain));
  CHECK_FALSE(bttest::firstTurn(*plain)->inverse);
}

TEST_CASE("v3: the format a save picks", "[v3][bridge]")
{
  stateRotation_t r = {};
  r.axis = 0;
  r.pivotU = 3;
  r.pivotV = 1;
  r.path.kind = rotationGeometry::PATH_PURE;
  r.pieces = {1};
  auto turned = bttest::puzzleWithTurn(r);

  auto text = [](const puzzle_c & p, puzzleSaveFormat_e f) {
    std::ostringstream out;
    p.save(out, f);
    return out.str();
  };
  auto isV3 = [](const std::string & t) { return t.find("<puzzle version=\"3\">") != std::string::npos; };

  /* a puzzle with a turn needs v3, and Auto writes it */
  CHECK(turned->needsV3());
  CHECK(isV3(text(*turned, puzzleSaveFormat_e::Auto)));
  CHECK_THROWS(text(*turned, puzzleSaveFormat_e::V2));

  /* the summary left when the moves are dropped still counts the turn */
  puzzle_c & plain = *turned;
  plain.getProblem(0)->getSavedSolution(0)->removeDisassembly();
  CHECK(plain.needsV3());
  {
    std::string file;
    auto back = bttest::savedAndLoaded(plain, &file);
    CHECK(file.find("rotations=\"1\"") != std::string::npos);
    CHECK(back->needsV3());
  }

  /* without: v2, unless asked for v3 or with a model of the pieces */
  plain.getProblem(0)->removeAllSolutions();
  CHECK_FALSE(plain.needsV3());
  CHECK_FALSE(isV3(text(plain, puzzleSaveFormat_e::Auto)));
  CHECK(isV3(text(plain, puzzleSaveFormat_e::V3)));
  plain.getProblem(0)->setRotationModel({0.05, 0.03});
  CHECK(isV3(text(plain, puzzleSaveFormat_e::Auto)));
  const std::string forced = text(plain, puzzleSaveFormat_e::V3);
  CHECK(isV3(forced));
  CHECK(forced.find("<physicalModel play=\"0.05\" bevel=\"0.03\" />") != std::string::npos);

  /* the envelope's comment is only for old versions: not read back, so
   * saving again does not repeat the notice */
  plain.setComment("A @-sign and 100% puzzle");
  plain.setCommentPopup(true);
  std::istringstream in(text(plain, puzzleSaveFormat_e::V3));
  auto back = puzzle_c::load(in);
  CHECK(back->getComment() == "A @-sign and 100% puzzle");
  CHECK(back->getCommentPopup());
  CHECK(text(*back, puzzleSaveFormat_e::V3) == text(plain, puzzleSaveFormat_e::V3));
}

TEST_CASE("v3: text of older versions is saved, whatever its bytes", "[v3][bridge]")
{
  /* comments and names of older versions may be in an 8-bit encoding: what
   * is no UTF-8 by the XML rules is Latin-1, what XML does not allow goes */
  const std::pair<std::string, std::string> texts[] = {
    {"caf\xe9", "caf\xc3\xa9"},                          // Latin-1
    {"\xc3\xa9t\xc3\xa9", "\xc3\xa9t\xc3\xa9"},           // UTF-8 stays
    {"a\xe0\x80\x80", "a\xc3\xa0\xc2\x80\xc2\x80"},       // overlong: Latin-1
    {"\xed\xa0\x80", "\xc3\xad\xc2\xa0\xc2\x80"},         // a surrogate: Latin-1
    {"\xf4\x90\x80\x80", "\xc3\xb4\xc2\x90\xc2\x80\xc2\x80"}, // above U+10FFFF: Latin-1
    {"x\xef\xbf\xbfy\x01", "xy"},                       // U+FFFF and a control character go
  };
  for (const auto & [in, want] : texts) {
    INFO(in);
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    p.addShape(1, 1, 1);
    p.setComment(in);
    std::ostringstream out;
    REQUIRE_NOTHROW(p.save(out, puzzleSaveFormat_e::V3));
    std::istringstream back(out.str());
    CHECK(puzzle_c::load(back)->getComment() == want);
  }
}

TEST_CASE("v3: a shape keeps its box on every grid", "[v3][bridge]")
{
  for (gridType_c::gridType gt : {gridType_c::GT_BRICKS, gridType_c::GT_TRIANGULAR_PRISM, gridType_c::GT_SPHERES}) {
    INFO("grid " << gt);
    puzzle_c p(std::make_unique<gridType_c>(gt));
    voxel_c * v = p.getShape(p.addShape(8, 6, 4));
    for (unsigned int z = 0; z < 4; z++)
      for (unsigned int y = 0; y < 6; y++)
        for (unsigned int x = 0; x < 8; x++)
          if (v->countState(voxel_c::VX_FILLED) == 0 && v->validCoordinate(x, y, z))
            v->setState(x, y, z, voxel_c::VX_FILLED);
    REQUIRE(v->countState(voxel_c::VX_FILLED) == 1);
    std::ostringstream out;
    p.save(out, puzzleSaveFormat_e::V3);
    std::istringstream in(out.str());
    auto back = puzzle_c::load(in);
    const voxel_c * b = back->getShape(0);
    CHECK(b->getX() == 8);
    CHECK(b->getY() == 6);
    CHECK(b->getZ() == 4);
  }
}

TEST_CASE("v3: a hostile file is refused, not believed", "[v3][codec][bridge]")
{
  /* vectors are limited, so that adding them cannot overflow */
  CHECK_THROWS_AS(read(edit(base, "direction=\"1 0 0\"", "direction=\"1 0 2147483647\"")), FormatError);
  CHECK_THROWS_AS(read(edit(base, "shift=\"2 2 0\"/>\n          </assembly>\n          <disassembly>",
                            "shift=\"2 2 16777217\"/>\n          </assembly>\n          <disassembly>")), FormatError);
  REQUIRE_NOTHROW(read(edit(base, "by=\"0 0 1\"/>", "by=\"0 0 16777216\"/>")));
  /* many long slides: the bridge stops them before the sums overflow */
  {
    std::string slides;
    for (int i = 0; i < 200; i++)
      slides += "<slide pieces=\"p1.2\" by=\"0 0 16777216\"/>";
    CHECK_THROWS(fromV3(read(edit(base, "<slide pieces=\"p1.2\" by=\"0 0 1\"/>", slides))));
  }

  /* more pieces than any real puzzle: a short file would make gigabytes */
  CHECK_THROWS(fromV3(read(edit(base, "count=\"2\"", "min=\"2\" max=\"10001\""))));
  REQUIRE_NOTHROW(fromV3(read(edit(base, "count=\"2\"", "min=\"2\" max=\"10000\""))));
}

TEST_CASE("v3: a shape loads the same from areas and from single cells", "[v3][bridge]")
{
  for (const auto & f : examplePuzzles()) {
    INFO(f.string());
    const Document areas = read(write(toV3(*puzzle_c::load(f)), Envelope::Standalone));
    Document cells = areas;
    for (auto & s : cells.shapes) {
      std::vector<ShapeCell> r;
      for (ShapeCell c : s.cells) {
        const IVec3 n = c.n, size = std::exchange(c.size, {1, 1, 1});
        for (int x = 0; x < size[0]; x++)
          for (int y = 0; y < size[1]; y++)
            for (int z = 0; z < size[2]; z++) {
              c.n = {n[0] + x, n[1] + y, n[2] + z};
              r.push_back(c);
            }
      }
      std::reverse(r.begin(), r.end());
      s.cells = std::move(r);
    }
    CHECK(firstDifference(write(cells), write(areas)) == "");
    const auto a = fromV3(areas), b = fromV3(cells);
    REQUIRE(a->getNumberOfShapes() == b->getNumberOfShapes());
    for (unsigned int i = 0; i < a->getNumberOfShapes(); i++)
      CHECK(*a->getShape(i) == *b->getShape(i));
  }
}

TEST_CASE("v3: a list of exits is a tree of separations in BurrTools", "[v3][bridge]")
{
  /* p.1 leaves; p.3 to p.6 leave p.2 and p.7 and come apart in p.3 p.4 and
   * p.5 p.6, of which only the first pair comes apart; then p.7 leaves p.2 */
  const std::string xml = edit(write(cubesDocument(7), Envelope::Standalone), "</assembly>",
                               "</assembly><disassembly>"
                               "<slide pieces=\"p.1\" by=\"0 1 0\"/>"
                               "<exit pieces=\"p.1\" direction=\"0 0 1\"/>"
                               "<exit pieces=\"p.3 p.4 p.5 p.6\" direction=\"0 1 0\">"
                               "<slide pieces=\"p.3 p.4\" by=\"0 0 2\"/>"
                               "<slide pieces=\"p.4\" by=\"0 0 1\"/>"
                               "<exit pieces=\"p.3 p.4\" direction=\"0 0 1\"><exit pieces=\"p.4\" direction=\"1 0 0\"/></exit>"
                               "</exit>"
                               "<exit pieces=\"p.7\" direction=\"-1 0 0\"/>"
                               "</disassembly>");
  auto p = fromV3(read(xml));
  auto names = [](const separation_c * s) {
    std::vector<unsigned int> r;
    for (unsigned int i = 0; i < s->getPieceNumber(); i++)
      r.push_back(s->getPieceName(i));
    return r;
  };
  using Names = std::vector<unsigned int>;
  const separation_c * a = p->getProblem(0)->getSavedSolution(0)->getDisassembly();
  REQUIRE(a);
  CHECK(names(a) == Names{0, 1, 2, 3, 4, 5, 6});
  CHECK(a->getMoves() == 2);
  CHECK(a->getRemoved() == nullptr);
  const separation_c * b = a->getLeft();
  REQUIRE(b);
  CHECK(names(b) == Names{1, 2, 3, 4, 5, 6});
  const separation_c * c = b->getRemoved();
  REQUIRE(c);
  CHECK(names(c) == Names{2, 3, 4, 5});
  CHECK(c->getMoves() == 3);
  CHECK(c->getLeft() == nullptr);
  REQUIRE(c->getRemoved());
  CHECK(names(c->getRemoved()) == Names{2, 3});
  /* it starts where the pieces were before they left */
  CHECK(c->getRemoved()->getState(0)->getZ(1) == 3);
  REQUIRE(b->getLeft());
  CHECK(names(b->getLeft()) == Names{1, 6});

  /* and back, with the moves and with only their numbers */
  auto rewritten = [](const puzzle_c & q) { return write(toV3(q), Envelope::Standalone); };
  const std::string full = rewritten(*p);
  CHECK(firstDifference(rewritten(*fromV3(read(full))), full) == "");
  const Document again = read(full);
  const auto & list = again.problems[0].solutions[0].disassembly->separations;
  REQUIRE(list.size() == 3);
  CHECK(list[1].exit.pieces.size() == 4);
  REQUIRE(list[1].inside.size() == 1);
  CHECK(list[1].inside[0].moves.size() == 2);
  CHECK(list[1].inside[0].inside.size() == 1);

  p->getProblem(0)->getSavedSolution(0)->removeDisassembly();
  const std::string summary = rewritten(*p);
  const std::string expected = "<exit moves=\"2\"/><exit moves=\"1\"><exit moves=\"3\"><exit moves=\"1\"/></exit></exit><exit moves=\"1\"/>";
  std::string got = summary.substr(summary.find("<disassemblySummary>") + 20);
  got = got.substr(0, got.find("</disassemblySummary>"));
  std::erase(got, '\n');
  for (size_t at; (at = got.find("  ")) != std::string::npos;)
    got.erase(at, 2);
  for (size_t at; (at = got.find(" />")) != std::string::npos;)
    got.erase(at, 1);
  CHECK(got == expected);
  CHECK(firstDifference(rewritten(*fromV3(read(summary))), summary) == "");
}

TEST_CASE("v3: BurrTools holds at most 1000 separations one below the other", "[v3][bridge]")
{
  auto chain = [](unsigned int n, const std::string & element, const std::string & exit) {
    std::string s = "</assembly><" + element + ">";
    for (unsigned int i = 1; i < n; i++)
      s += "<exit " + (exit.empty() ? "pieces=\"p." + std::to_string(i) + "\" direction=\"0 0 1\"" : exit) + "/>";
    return read(edit(write(cubesDocument(n), Envelope::Standalone), "</assembly>", s + "</" + element + ">"));
  };
  CHECK_NOTHROW(fromV3(chain(1001, "disassembly", "")));
  CHECK_THROWS_AS(fromV3(chain(1002, "disassembly", "")), FormatError);
  CHECK_NOTHROW(fromV3(chain(1001, "disassemblySummary", "moves=\"1\"")));
  CHECK_THROWS_AS(fromV3(chain(1002, "disassemblySummary", "moves=\"1\"")), FormatError);
}

TEST_CASE("v3: toV3 refuses limits fromV3 refuses", "[v3][bridge]")
{
  /* > 10,000 pieces in a problem is refused on save(V3) */
  {
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    const unsigned int sh = p.addShape(1, 1, 1);
    p.getShape(sh)->setState(0, 0, 0, voxel_c::VX_FILLED);
    problem_c & pr = *p.getProblem(p.addProblem());
    pr.setShapeMaximum(sh, 10001);
    std::ostringstream out;
    CHECK_THROWS_AS(p.save(out, puzzleSaveFormat_e::V3), FormatError);
  }
  /* > 4096 cells along an axis is refused */
  {
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    p.addShape(4097, 1, 1);
    CHECK_THROWS_AS(toV3(p), FormatError);
  }
}

TEST_CASE("v3: save to an unwritable path throws", "[v3][bridge]")
{
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p.addShape(1, 1, 1);
  CHECK_THROWS_AS(p.save(std::filesystem::path("/nonexistent_dir_burrtools_test/out.xmpuzzle")), std::runtime_error);
}

TEST_CASE("v3: a weight of 0 or below is kept", "[v3][bridge]")
{
  /* released BurrTools let a weight go there, and it decides which group moves */
  for (int w : {0, -3, INT_MIN}) {
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    p.getShape(p.addShape(1, 1, 1))->setWeight(w);
    std::ostringstream out;
    p.save(out, puzzleSaveFormat_e::V3);
    std::istringstream in(out.str());
    CHECK(puzzle_c::load(in)->getShape(0)->getWeight() == w);
  }
}

TEST_CASE("v3: the model of the pieces is kept per problem", "[v3][bridge]")
{
  auto text = [](const puzzle_c & p) {
    std::ostringstream out;
    p.save(out, puzzleSaveFormat_e::V3);
    return out.str();
  };
  auto count = [](const std::string & t, const std::string & what) {
    size_t n = 0;
    for (size_t i = t.find(what); i != std::string::npos; i = t.find(what, i + 1))
      n++;
    return n;
  };

  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p.addShape(2, 1, 1);
  p.addProblem();
  p.addProblem();
  p.getProblem(0)->setRotationModel({0.05, 0.03});
  p.getProblem(1)->setRotationModel({0.07, 0.04});
  p.getProblem(1)->setRotations(true);

  /* each problem's own, as its first child */
  const std::string t = text(p);
  CHECK(count(t, "<physicalModel play=\"0.05\" bevel=\"0.03\" />") == 1);
  CHECK(count(t, "<physicalModel play=\"0.07\" bevel=\"0.04\" />") == 1);
  Document d = read(t);
  REQUIRE(d.problems.size() == 2);

  /* read back, different models stay apart */
  auto back = fromV3(d);
  REQUIRE(back->getProblem(0)->getRotationModel());
  CHECK(back->getProblem(0)->getRotationModel()->play == 0.05);
  CHECK(back->getProblem(0)->getRotationModel()->chamfer == 0.03);
  REQUIRE(back->getProblem(1)->getRotationModel());
  CHECK(back->getProblem(1)->getRotationModel()->play == 0.07);
  CHECK(back->getProblem(1)->getRotationModel()->chamfer == 0.04);

  /* and so does whether the pieces may turn */
  CHECK(count(t, "rotations=\"true\"") == 1);
  CHECK_FALSE(back->getProblem(0)->getRotations());
  CHECK(back->getProblem(1)->getRotations());

  /* a problem that has chosen none is written with the one in force, which
   * is its own from then on; no reader has to know our defaults */
  p.getProblem(0)->clearRotationModel();
  p.getProblem(1)->clearRotationModel();
  back = fromV3(read(text(p)));
  REQUIRE(back->getProblem(0)->getRotationModel());
  CHECK(back->getProblem(0)->getRotationModel()->play == slideModel.play);
  CHECK(back->getProblem(0)->getRotationModel()->chamfer == slideModel.chamfer);
  REQUIRE(back->getProblem(1)->getRotationModel());
  CHECK(back->getProblem(1)->getRotationModel()->play == turnModel.play);
  CHECK(back->getProblem(1)->getRotationModel()->chamfer == turnModel.chamfer);

  /* the other grids have no turns, and no model in the file */
  puzzle_c balls(std::make_unique<gridType_c>(gridType_c::GT_SPHERES));
  balls.addProblem();
  CHECK(count(text(balls), "<physicalModel") == 0);
  CHECK_FALSE(fromV3(read(text(balls)))->getProblem(0)->getRotationModel());
}

TEST_CASE("v3: what this version cannot hold yet is refused by name", "[v3][bridge]")
{
  auto load = [](const std::string & text) { return fromV3(read(text)); };
  REQUIRE_NOTHROW(load(base));

  const std::vector<std::pair<std::string, std::string>> unsupported = {
    {"play=\"0.05\"", "play=\"0\""},
    {"<clearance><play lower=\"0.01\" upper=\"0.02\" atBevel=\"0.03\"/></clearance>",
     "<clearance><bevel lower=\"0.01\" upper=\"0.02\" atPlay=\"0.03\"/></clearance>"},
    {"count=\"2\"/></parts>", "count=\"2\"/><part id=\"p2\" shape=\"s1\" min=\"0\" max=\"1\"/></parts>"},
  };
  for (const auto & [from, to] : unsupported) {
    INFO(from << "  ->  " << to);
    const std::string text = edit(base, from, to);
    Document d;
    REQUIRE_NOTHROW(d = read(text));   // valid v3
    try {
      fromV3(d);
      FAIL("accepted");
    } catch (const FormatError & e) {
      CHECK(std::string(e.what()).find("cannot hold yet") != std::string::npos);
    }
  }

  /* more than 63 colours */
  Document many = read(base);
  for (int i = 2; i <= 64; i++)
    many.colors.push_back({"c" + std::to_string(i), 0x102030});
  CHECK_THROWS_AS(fromV3(many), FormatError);
}

TEST_CASE("v3: the writer is saved", "[v3][version]")
{
  std::unique_ptr<puzzle_c> p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  const Document d = toV3(*p);
  REQUIRE(d.meta->generator);
  CHECK(d.meta->generator->name == "BurrTools");
  CHECK(*d.meta->generator->version == burrToolsVersion());
}

TEST_CASE("v3: a development version's <burrtools> is refused, not loaded as an empty puzzle", "[v3][bridge]")
{
  for (size_t threshold : { size_t(0), size_t(16) }) {
    std::istringstream in("<puzzle version=\"2\"><gridType type=\"0\"/><burrtools version=\"3\">"
                          "<grid type=\"bricks\"/></burrtools></puzzle>");
    try {
      puzzle_c::load(in, threshold);
      FAIL("no exception");
    } catch (const xmlParserException_c & e) {
      CHECK(std::string(e.what()).find(releasesUrl) != std::string::npos);
    }
  }
}

TEST_CASE("v3: the unreleased <puzzle version=\"3\"> is refused with the release page", "[v3][bridge]")
{
  std::istringstream in("<?xml version=\"1.0\"?>\n<puzzle version=\"3\"><gridType type=\"0\"/></puzzle>");
  try {
    puzzle_c::load(in);
    FAIL("no exception");
  } catch (const xmlParserException_c & e) {
    CHECK(std::string(e.what()).find(releasesUrl) != std::string::npos);
  }
}

TEST_CASE("v3: only <puzzle version=\"2\"> holds the v3 envelope, small and large files alike", "[v3][bridge]")
{
  /* a <puzzle> in a v1 <puzzle> is refused by the v1/v2 reader, both when
   * the file is read whole and when it is scanned in chunks */
  const std::string v1Envelope =
      "<puzzle version=\"1\"><gridType type=\"0\"/>"
      "<puzzle version=\"3\"><grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes></puzzle></puzzle>";
  auto loadError = [](const std::string & xml, size_t threshold) -> std::string {
    std::istringstream in(xml);
    try {
      puzzle_c::load(in, threshold);
    } catch (const xmlParserException_c & e) {
      return e.what();
    }
    return {};
  };
  const std::string whole = loadError(v1Envelope, 0);
  CHECK(whole.find("<puzzle>") != std::string::npos);
  CHECK(loadError(v1Envelope, 16) == whole);
}

TEST_CASE("v3: coordinated <step> round-trips through the bridge", "[v3][bridge]")
{
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  unsigned int s1 = p.addShape(1, 1, 1);
  p.getShape(s1)->setState(0, 0, 0, voxel_c::VX_FILLED);
  unsigned int sRes = p.addShape(3, 1, 1);
  for (unsigned int x = 0; x < 3; x++)
    p.getShape(sRes)->setState(x, 0, 0, voxel_c::VX_FILLED);
  unsigned int prIdx = p.addProblem();
  problem_c * pr = p.getProblem(prIdx);
  pr->setResultId(sRes);
  pr->setShapeMinimum(s1, 3);
  pr->setShapeMaximum(s1, 3);

  auto * assm = new assembly_c(p.getGridType());
  assm->addPlacement(0, 0, 0, 0);
  assm->addPlacement(0, 1, 0, 0);
  assm->addPlacement(0, 2, 0, 0);

  // State 0: at rest; State 1: piece 1 slides +y, piece 2 slides +z simultaneously; State 2: piece 2 exits +z
  std::vector<state_c> sts;
  sts.emplace_back(3);
  sts.emplace_back(3);
  sts[1].set(1, 0, 1, 0);
  sts[1].set(2, 0, 0, 1);
  sts.emplace_back(3);
  sts[2].set(1, 0, 1, 0);
  sts[2].set(2, 0, 0, 20001);

  auto subLeft = std::make_unique<separation_c>(nullptr, nullptr, std::vector<unsigned int>{0, 1});
  std::vector<state_c> lsts;
  lsts.emplace_back(2);
  lsts[0].set(1, 0, 1, 0);
  lsts.emplace_back(2);
  lsts[1].set(1, 0, 20001, 0);
  subLeft->addstates(std::move(lsts));

  auto * sep = new separation_c(nullptr, subLeft.release(), std::vector<unsigned int>{0, 1, 2});
  sep->addstates(std::move(sts));

  pr->setAssembler(std::unique_ptr<assembler_c>());
  pr->addSolution(assm, sep);
  pr->finishedSolving();

  const std::string xml = write(toV3(p), Envelope::Standalone);
  CHECK(xml.find("<step>") != std::string::npos);

  auto back = fromV3(read(xml));
  REQUIRE(back->getProblem(0)->getNumberOfSavedSolutions() == 1);
  const separation_c * dback = back->getProblem(0)->getSavedSolution(0)->getDisassembly();
  REQUIRE(dback != nullptr);
  REQUIRE(dback->getMoves() == 2);
  CHECK(dback->getState(1)->getY(1) == 1);
  CHECK(dback->getState(1)->getZ(2) == 1);
  CHECK(firstDifference(xml, write(toV3(*back), Envelope::Standalone)) == "");
}

/* Not run by default: writes every example as a v3 file into
 * <temp>/burrtools-v3-examples, to check them against the schema with
 *   jing -c design/2026-11-22-xml-format-v3.rnc the .xml files there */
TEST_CASE("v3: write the examples as v3 files", "[.v3dump]")
{
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "burrtools-v3-examples";
  std::filesystem::create_directories(dir);
  for (const auto & f : examplePuzzles()) {
    std::unique_ptr<puzzle_c> p = puzzle_c::load(f);
    std::ofstream out(dir / (f.stem().string() + ".xml"));
    p->save(out, puzzleSaveFormat_e::V3);
  }
  for (Envelope e : {Envelope::V2, Envelope::Standalone}) {
    std::ofstream out(dir / (e == Envelope::V2 ? "features-wrapped.xml" : "features-standalone.xml"));
    write(featureDocument(), out, e);
  }
  WARN("written to " << dir.string());
}

TEST_CASE("v3: streaming write is byte-identical to in-memory write", "[v3][streaming]")
{
  for (const auto & path : examplePuzzles()) {
    INFO("example " << path.filename().string());
    std::unique_ptr<puzzle_c> p = puzzle_c::load(path);
    REQUIRE(p != nullptr);

    for (const Envelope env : {Envelope::V2, Envelope::Standalone}) {
      const std::string inMem = write(toV3(*p), env);
      std::ostringstream streamed;
      writeV3(*p, streamed, env);
      CHECK(streamed.str() == inMem);
    }
  }
}

TEST_CASE("v3: chunked streaming load matches full-DOM across examples and decoys", "[v3][chunked]")
{
  // Every example saved as v3 reloads identically via full-DOM (threshold=0) and chunked (threshold=64).
  for (const auto & path : examplePuzzles()) {
    INFO("example " << path.filename().string());
    std::unique_ptr<puzzle_c> orig = puzzle_c::load(path);
    REQUIRE(orig != nullptr);

    std::ostringstream saved;
    orig->save(saved, puzzleSaveFormat_e::V3);
    const std::string xml = saved.str();

    std::istringstream inFull(xml), inChunked(xml);
    auto full = puzzle_c::load(inFull, 0);
    auto chunked = puzzle_c::load(inChunked, 64);
    REQUIRE(full != nullptr);
    REQUIRE(chunked != nullptr);

    std::ostringstream outFull, outChunked;
    full->save(outFull, puzzleSaveFormat_e::V3);
    chunked->save(outChunked, puzzleSaveFormat_e::V3);
    CHECK(outChunked.str() == outFull.str());
  }

  // Standalone + wrapped multi-problem with comment decoys and different models and flags.
  const std::string body = R"(
<puzzle version="3">
  <meta><generator name="BurrTools" version="0.9.0"/></meta>
  <grid type="bricks"/>
  <shapes>
    <shape id="s1" name="a&gt;b">
      <workspace position="0 0 0" size="1 1 1"/>
      <cell position="0 0 0"/>
    </shape>
  </shapes>
  <problems>
    <problem id="p1" type="take-apart" name="first">
      <physicalModel play="0.07" bevel="0.04"/>
      <movement rotations="true"/>
      <assembled shape="s1"/>
      <parts><part id="pt1" shape="s1" count="1"/></parts>
      <results>
        <solveStatus state="solved" assemblies="3" solutions="3" elapsedSeconds="0.5"/>
        <solutions>
          <!-- decoy </solution> </solutions> inside comment -->
          <solution assemblySeq="1" solutionSeq="1">
            <assembly><piece id="pt1" part="pt1" rot="id" shift="0 0 0"/></assembly>
            <disassembly/>
          </solution>
          <solution assemblySeq="2" solutionSeq="2">
            <assembly><piece id="pt1" part="pt1" rot="id" shift="0 0 0"/></assembly>
            <disassembly/>
          </solution>
          <solution assemblySeq="3" solutionSeq="3">
            <assembly><piece id="pt1" part="pt1" rot="id" shift="0 0 0"/></assembly>
            <disassembly/>
          </solution>
        </solutions>
      </results>
    </problem>
    <problem id="p2" type="take-apart" name="second">
      <physicalModel play="0.02" bevel="0.01"/>
      <assembled shape="s1"/>
      <parts><part id="pt1" shape="s1" count="1"/></parts>
      <results>
        <solutions>
          <solution assemblySeq="1">
            <assembly><piece id="pt1" part="pt1" rot="id" shift="0 0 0"/></assembly>
          </solution>
        </solutions>
      </results>
    </problem>
  </problems>
</puzzle>
)";
  const std::string wrapped = "<puzzle version=\"2\"><gridType type=\"0\"/><comment popup=\"\">upgrade</comment>" + body + "</puzzle>";

  for (const std::string & docXml : {body, wrapped}) {
    std::istringstream inFull(docXml), inChunked(docXml);
    auto full = puzzle_c::load(inFull, 0);
    auto chunked = puzzle_c::load(inChunked, 64);
    REQUIRE(full->getNumberOfProblems() == 2);
    REQUIRE(chunked->getNumberOfProblems() == 2);
    CHECK(chunked->getProblem(0)->getNumberOfSavedSolutions() == 3);
    CHECK(chunked->getProblem(1)->getNumberOfSavedSolutions() == 1);
    /* each problem has its own */
    for (const puzzle_c * p : { full.get(), chunked.get() }) {
      CHECK(p->getProblem(0)->getRotations());
      CHECK_FALSE(p->getProblem(1)->getRotations());
      REQUIRE(p->getProblem(0)->getRotationModel());
      CHECK(p->getProblem(0)->getRotationModel()->play == 0.07);
      REQUIRE(p->getProblem(1)->getRotationModel());
      CHECK(p->getProblem(1)->getRotationModel()->play == 0.02);
      CHECK(p->getProblem(1)->getRotationModel()->chamfer == 0.01);
    }
  }
}

TEST_CASE("v3: chunked streaming fast-refuses newer versions and rejects malformed solutions", "[v3][chunked]")
{
  // Newer <puzzle version="4"> fast-refused after <meta> even if body is malformed/truncated later.
  const std::string newerVer =
      "<puzzle version=\"2\"><gridType type=\"0\"/><comment popup=\"\">upgrade</comment>"
      "<puzzle version=\"4\">"
      "<meta><generator name=\"BurrTools\" version=\"2.0.0\"/></meta>"
      "<grid type=\"future-grid\"/>" + std::string(4096, ' ') + "<unclosed_future_tag";
  {
    std::istringstream in(newerVer);
    CHECK_THROWS_AS(puzzle_c::load(in, 64), newerFormatException_c);
  }

  // Malformed or invalid content inside streamed <solutions> is rejected.
  const std::string baseHead =
      "<puzzle version=\"3\"><grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"p1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"pt1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results>";
  const std::string oneSol =
      "<solution><assembly><piece id=\"pt1\" part=\"pt1\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>";

  // Unterminated <solutions>
  {
    std::istringstream in(baseHead + "<solutions>" + oneSol + oneSol);
    CHECK_THROWS_AS(puzzle_c::load(in, 64), xmlParserException_c);
  }
  // Stray text inside <solutions>
  {
    std::istringstream in(baseHead + "<solutions>" + oneSol + "stray</solutions></results></problem></problems></puzzle>");
    CHECK_THROWS_AS(puzzle_c::load(in, 64), xmlParserException_c);
  }
  // Unknown element inside <solutions>
  {
    std::istringstream in(baseHead + "<solutions>" + oneSol + "<bogus/></solutions></results></problem></problems></puzzle>");
    CHECK_THROWS_AS(puzzle_c::load(in, 64), xmlParserException_c);
  }
  // Empty <solutions></solutions>
  {
    std::istringstream in(baseHead + "<solutions></solutions></results></problem></problems></puzzle>");
    CHECK_THROWS_AS(puzzle_c::load(in, 64), xmlParserException_c);
  }
  // Misplaced element after </solutions> inside <results>
  {
    std::istringstream in(baseHead + "<solutions>" + oneSol + "</solutions>"
                          "<solveStatus state=\"solved\" assemblies=\"1\" solutions=\"1\" elapsedSeconds=\"0\"/>"
                          "</results></problem></problems></puzzle>");
    CHECK_THROWS_AS(puzzle_c::load(in, 64), xmlParserException_c);
  }
}

TEST_CASE("v3: chunked and whole-file agree on entity-encoded versions, v1 envelopes, and unknown <results> attributes", "[v3][chunked]")
{
  // Entity-encoded version="&#51;" loads identically via chunkThreshold=0 and chunkThreshold=64.
  const std::string entityStandalone =
      "<puzzle version=\"&#51;\">"
      "<meta><generator name=\"BurrTools\" version=\"0.9.0\"/></meta>"
      "<grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"p1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"pt1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results><solutions>"
      "<solution assemblySeq=\"1\"><assembly><piece id=\"pt1\" part=\"pt1\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>"
      "</solutions></results></problem></problems></puzzle>";
  const std::string entityWrapped =
      "<puzzle version=\"&#50;\"><gridType type=\"0\"/><comment popup=\"\">upgrade</comment>"
      "<puzzle version=\"&#x33;\">"
      "<meta><generator name=\"BurrTools\" version=\"0.9.0\"/></meta>"
      "<grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"p1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"pt1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results><solutions>"
      "<solution assemblySeq=\"1\"><assembly><piece id=\"pt1\" part=\"pt1\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>"
      "</solutions></results></problem></problems></puzzle></puzzle>";

  for (const std::string & docXml : {entityStandalone, entityWrapped}) {
    std::istringstream inFull(docXml), inChunked(docXml);
    auto full = puzzle_c::load(inFull, 0);
    auto chunked = puzzle_c::load(inChunked, 64);
    REQUIRE(full != nullptr);
    REQUIRE(chunked != nullptr);
    std::ostringstream outFull, outChunked;
    full->save(outFull, puzzleSaveFormat_e::V3);
    chunked->save(outChunked, puzzleSaveFormat_e::V3);
    CHECK(outChunked.str() == outFull.str());
  }

  // <puzzle version="1"><puzzle version="3">... is NOT handed off to v3 streaming and fails
  // with the exact same legacy error message on both chunkThreshold=0 and chunkThreshold=64.
  const std::string v1Envelope =
      "<puzzle version=\"1\"><gridType type=\"0\"/>"
      "<puzzle version=\"3\"><grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"p1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"pt1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results><solutions>"
      "<solution><assembly><piece id=\"pt1\" part=\"pt1\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>"
      "</solutions></results></problem></problems></puzzle></puzzle>";
  auto loadError = [](const std::string & xml, size_t threshold) -> std::string {
    std::istringstream in(xml);
    try {
      puzzle_c::load(in, threshold);
    } catch (const xmlParserException_c & e) {
      return e.what();
    }
    return {};
  };
  const std::string v1ErrFull = loadError(v1Envelope, 0);
  const std::string v1ErrChunked = loadError(v1Envelope, 64);
  REQUIRE(!v1ErrFull.empty());
  CHECK(v1ErrChunked == v1ErrFull);

  // <results version="4"> (unknown attribute on <results>) is rejected on both chunkThreshold=0 and chunkThreshold=64.
  const std::string unknownResultsWithSols =
      "<puzzle version=\"3\"><grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"p1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"pt1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results version=\"4\"><solutions>"
      "<solution><assembly><piece id=\"pt1\" part=\"pt1\" rot=\"id\" shift=\"0 0 0\"/></assembly></solution>"
      "</solutions></results></problem></problems></puzzle>";
  const std::string unknownResultsNoSols =
      "<puzzle version=\"3\"><grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"p1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"pt1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results version=\"4\"><solveStatus state=\"solved\" assemblies=\"1\" solutions=\"0\" elapsedSeconds=\"0\"/>"
      "</results></problem></problems></puzzle>";
  for (const std::string & badXml : {unknownResultsWithSols, unknownResultsNoSols}) {
    std::istringstream inFull(badXml), inChunked(badXml);
    CHECK_THROWS_AS(puzzle_c::load(inFull, 0), xmlParserException_c);
    CHECK_THROWS_AS(puzzle_c::load(inChunked, 64), xmlParserException_c);
  }
}
