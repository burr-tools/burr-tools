/* Tests of the v3 puzzle file format: the codec (src/lib/io/xmpuzzle_v3.h)
 * and the grid geometry (v3_grids.h). See design/2026-11-22-xml-format-v3.md. */
#include <catch2/catch_test_macros.hpp>

#include "lib/io/v3_grids.h"
#include "lib/io/xmpuzzle_v3.h"

#include <algorithm>
#include <climits>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace v3;

namespace {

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
  r.rotationMode = "fast";
  r.state = "1 3 16 7";
  r.pending.push_back({Assembly{{{"p1", "p1", "id", std::nullopt, {0, 0, 0}},
                                       {"p3", "p3", "z90", std::nullopt, {1, 0, 0}}}}});
  p.resume = r;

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
                  "rotations=\"" + turns + "\"/><resume engine=\"x\" rotationMode=\"" + mode + "\"><state>1</state></resume>");
    };
    CHECK_NOTHROW(read(paused("false", "off")));
    CHECK_NOTHROW(read(paused("true", "slow")));
    CHECK_NOTHROW(read(paused("true", "mixed")));
    CHECK(failsWith(paused("false", "fast"), "disagree"));
    CHECK(failsWith(paused("true", "off"), "disagree"));
    CHECK(failsWith(paused("true", "turbo"), "unknown rotation mode"));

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
    d.problems[0].resume = Resume{" \t\n", std::nullopt, std::string("1"), {}};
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
