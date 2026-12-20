#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "test_helpers.h"

#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "tools/gzstream.h"
#include "tools/xml.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

namespace {

/* a unique scratch directory, removed when the guard goes out of scope, so
   no test ever leaves a file behind in the source tree */
class TempDir {
public:
  TempDir() {
    path_ = std::filesystem::temp_directory_path() /
            ("burrtools-test-" + std::to_string(counter()++) + "-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(path_);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }

  std::string file(const char * name) const { return (path_ / name).string(); }

private:
  static int & counter() { static int n = 0; return n; }
  std::filesystem::path path_;
};

} // namespace

TEST_CASE("gzstream: a plain text file is read back unchanged", "[gzstream]") {
  TempDir dir;
  const std::string name = dir.file("plain.txt");

  {
    std::ofstream out(name);
    out << "<puzzle/>";
  }

  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in != nullptr);

  std::ostringstream got;
  got << in->rdbuf();
  REQUIRE(got.str() == "<puzzle/>");
}

TEST_CASE("gzstream: a gzipped file is transparently decompressed", "[gzstream]") {
  TempDir dir;
  const std::string name = dir.file("compressed.gz");

  {
    ogzstream out(name.c_str());
    REQUIRE(out.good());
    out << "<puzzle/>";
  }

  /* openGzFile must detect the gzip magic and decompress, so the caller sees
     the same bytes it would from a plain file */
  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in != nullptr);

  std::ostringstream got;
  got << in->rdbuf();
  REQUIRE(got.str() == "<puzzle/>");
}

TEST_CASE("gzstream: compressing then reading back preserves a longer payload", "[gzstream]") {
  TempDir dir;
  const std::string name = dir.file("longer.gz");

  /* long enough and repetitive enough that compression genuinely engages,
     which is asserted directly below rather than just implied by the
     comment */
  std::string payload;
  for (int i = 0; i < 500; i++)
    payload += "<voxel>0123456789</voxel>";

  {
    ogzstream out(name.c_str());
    REQUIRE(out.good());
    out << payload;
  }

  /* proof that compression actually ran, not just that the roundtrip
     produced the right bytes: on disk this 12500-byte payload measures
     92 bytes, so require the file be far smaller than the payload rather
     than merely smaller */
  REQUIRE(std::filesystem::file_size(name) < payload.size() / 10);

  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in != nullptr);

  std::ostringstream got;
  got << in->rdbuf();
  REQUIRE(got.str() == payload);
}

TEST_CASE("gzstream: a missing file is reported as such, not as an empty document", "[gzstream]") {
  /* openGzFile(name) constructs an igzstream, which inherits from
     both gzstreambase and std::istream, which share the virtual base
     std::ios. Base initialisers run in declaration order, so gzstreambase's
     constructor correctly sets badbit when gzopen() fails to find the file,
     but igzstream's own constructor runs std::istream(&buf) *after* that,
     and that base constructor calls ios::init(&buf), which resets
     rdstate() to goodbit because the streambuf pointer is non-null. The
     badbit set moments earlier is silently wiped out by that reset -- so
     the stream's own rdstate() can never be trusted to reveal an open
     failure.

     openGzFile() sidesteps that trap by asking the underlying gzstreambuf
     directly whether gzopen() actually succeeded (gzstreambuf::is_open())
     rather than trusting the istream's rdstate(). When neither that nor the
     plain-ifstream fallback can open the file it returns nullptr, instead of
     handing back a stream that reads zero bytes. Callers must check for
     nullptr before using the stream; src/burrTxt.cpp and src/burrTxt2.cpp
     do so. */
  TempDir dir;
  const std::string name = dir.file("does-not-exist.xmpuzzle");

  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in == nullptr);
}

TEST_CASE("gzstream: a present-but-empty file is distinguishable from a missing one", "[gzstream]") {
  /* This is the exact property openGzFile() must provide: "missing" and
     "present but empty" are different situations and callers must be able
     to tell them apart. A file that exists but has zero bytes opens fine
     (gzstreambuf::is_open() is true, so openGzFile() returns non-null),
     and reading from it yields zero bytes -- unlike a missing file, which
     returns nullptr (see the case above). */
  TempDir dir;
  const std::string name = dir.file("empty.xmpuzzle");

  {
    std::ofstream out(name);
  }
  REQUIRE(std::filesystem::file_size(name) == 0);

  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in != nullptr);

  std::ostringstream got;
  got << in->rdbuf();
  REQUIRE(got.str().empty());
}

TEST_CASE("puzzle: an in-memory puzzle survives a save and reload", "[roundtrip]") {
  gridType_c gt(gridType_c::GT_BRICKS);

  /* build a puzzle with enough variety that a dropped field shows up: two
     shapes of different sizes, two colours (so the colour loop actually
     runs and can actually mismatch), a comment with its popup flag set
     (the popup attribute is only written when the comment is non-empty,
     puzzle.cpp:211-216), a non-zero per-voxel colour, and a problem */
  puzzle_c original(new gridType_c(gridType_c::GT_BRICKS));

  original.setComment("a test puzzle");
  original.setCommentPopup(true);
  original.addColor(10, 20, 30);
  original.addColor(40, 50, 60);

  std::unique_ptr<voxel_c> lShape = bttest::fromLayers(gt, {
    { "##",
      "#." },
  });
  lShape->setColor(0, 0, 0, 1);
  std::unique_ptr<voxel_c> bar = bttest::fromLayers(gt, {
    { "###" },
  });

  original.addShape(original.getGridType()->getVoxel(*lShape));
  original.addShape(original.getGridType()->getVoxel(*bar));

  const unsigned int prob = original.addProblem();
  original.getProblem(prob)->setName("a problem");

  /* save to a string, reload from that same string */
  std::ostringstream saved;
  {
    xmlWriter_c xml(saved);
    original.save(xml);
  }

  REQUIRE(saved.str().size() > 0);

  std::istringstream reloaded(saved.str());
  auto restored_ptr = puzzle_c::load(reloaded);
  puzzle_c & restored = *restored_ptr;

  REQUIRE(bttest::puzzlesRoundtripEqual(original, restored));
}

TEST_CASE("puzzle: a comment made up only of XML-special characters survives a save and reload", "[roundtrip]") {
  /* xmlWriter_c::addContent escapes '<', '>', '"', '&' and '\'', so a
     comment consisting solely of those characters is written as a body
     that is entirely one or more entity references, e.g. "<&" becomes
     <comment>&lt;&amp;</comment>. xmlParser_c::next() used to merge a
     lone entity reference with the immediately following END_TAG and
     report END_TAG instead of TEXT, so puzzle_c::load() (which only
     assigns the comment on a TEXT event) silently dropped it on reload.
     See test_xml.cpp's "an entity that is an element's sole content
     resolves as text" case for the parser-level mechanism. */
  puzzle_c original(new gridType_c(gridType_c::GT_BRICKS));

  original.setComment("<&>\"'");
  original.setCommentPopup(true);

  std::ostringstream saved;
  {
    xmlWriter_c xml(saved);
    original.save(xml);
  }

  REQUIRE(saved.str().size() > 0);

  std::istringstream reloaded(saved.str());
  auto restored_ptr = puzzle_c::load(reloaded);
  puzzle_c & restored = *restored_ptr;

  REQUIRE(restored.getComment() == "<&>\"'");
  REQUIRE(bttest::puzzlesRoundtripEqual(original, restored));
}

TEST_CASE("puzzle: XML comments and CDATA in a hand-edited file lose no text", "[roundtrip]") {
  std::istringstream in(
      "<puzzle version=\"2\"><gridType type=\"0\"/><shapes>"
      "<voxel x=\"2\" y=\"1\" z=\"1\" type=\"0\">#<!-- x -->_</voxel></shapes>"
      "<comment>first<!-- x -->second <![CDATA[<b>]]> third</comment></puzzle>");
  auto loaded = puzzle_c::load(in);
  puzzle_c & p = *loaded;

  REQUIRE(p.getComment() == "firstsecond <b> third");
  REQUIRE(p.getNumberOfShapes() == 1);
  REQUIRE(p.getShape(0)->countState(voxel_c::VX_FILLED) == 1);
}

TEST_CASE("puzzle: saving a reloaded puzzle reproduces the same document", "[roundtrip]") {
  gridType_c gt(gridType_c::GT_BRICKS);

  /* this is deliberately the richest fixture in the file, not the
     thinnest: the byte-fixpoint check below compares the SERIALIZED
     document, so unlike puzzlesRoundtripEqual it covers every field the save
     format persists. Pairing it with a thin fixture would leave most of
     that extra strength unused, so this fixture exercises fields
     puzzlesRoundtripEqual does not look at (shape name, weight, hotspot,
     per-voxel colour, and a problem's result id, part min/max, maxHoles
     and a colour placement constraint) -- see the direct assertions after
     the fixpoint check, which confirm those fields specifically survive
     the roundtrip rather than merely happening not to break it. */
  puzzle_c original(new gridType_c(gridType_c::GT_BRICKS));
  original.setComment("fixpoint");
  original.setCommentPopup(true);
  original.addColor(10, 20, 30);
  original.addColor(40, 50, 60);

  std::unique_ptr<voxel_c> shape = bttest::fromLayers(gt, {
    { "#.",
      ".#" },
  });
  shape->setName("fixpoint shape");
  shape->setWeight(7);
  shape->setHotspot(1, 1, 0);
  shape->setColor(0, 0, 0, 1);
  const unsigned int shapeIdx = original.addShape(original.getGridType()->getVoxel(*shape));

  const unsigned int prob = original.addProblem();
  original.getProblem(prob)->setName("fixpoint problem");
  original.getProblem(prob)->setResultId(shapeIdx);
  original.getProblem(prob)->setShapeMinimum(shapeIdx, 1);
  original.getProblem(prob)->setShapeMaximum(shapeIdx, 2);
  original.getProblem(prob)->setMaxHoles(3);
  original.getProblem(prob)->allowPlacement(1, 2);

  std::ostringstream first;
  {
    xmlWriter_c xml(first);
    original.save(xml);
  }

  std::istringstream in(first.str());
  auto restored_ptr = puzzle_c::load(in);
  puzzle_c & restored = *restored_ptr;

  std::ostringstream second;
  {
    xmlWriter_c xml(second);
    restored.save(xml);
  }

  /* save->load->save is a fixpoint: the second document must be byte-identical
     to the first, which catches fields that survive loading but are written
     back differently */
  REQUIRE(second.str() == first.str());

  /* puzzlesRoundtripEqual does not check any of the following (see its doc comment
     in test_helpers.h), so assert them directly to demonstrate they really
     do survive the roundtrip rather than merely riding along unexamined
     inside the byte-identical documents above. */
  const voxel_c * restoredShape = restored.getShape(shapeIdx);
  REQUIRE(restoredShape->getName() == "fixpoint shape");
  REQUIRE(restoredShape->getWeight() == 7);
  int hx = 0, hy = 0, hz = 0;
  REQUIRE(restoredShape->getHotspot(0, &hx, &hy, &hz));
  CHECK(hx == 1);
  CHECK(hy == 1);
  CHECK(hz == 0);
  REQUIRE(restoredShape->getColor(0, 0, 0) == 1);

  const problem_c * restoredProblem = restored.getProblem(0);
  REQUIRE(restoredProblem->resultValid());
  REQUIRE(restoredProblem->getResultId() == shapeIdx);
  REQUIRE(restoredProblem->getShapeMinimum(shapeIdx) == 1);
  REQUIRE(restoredProblem->getShapeMaximum(shapeIdx) == 2);
  REQUIRE(restoredProblem->maxHolesDefined());
  REQUIRE(restoredProblem->getMaxHoles() == 3);
  REQUIRE(restoredProblem->placementAllowed(1, 2));
}

TEST_CASE("puzzle: a roundtrip through a gzipped file preserves the puzzle", "[roundtrip][gzstream]") {
  TempDir dir;
  const std::string name = dir.file("roundtrip.xmpuzzle");

  gridType_c gt(gridType_c::GT_BRICKS);

  puzzle_c original(new gridType_c(gridType_c::GT_BRICKS));
  original.setComment("through a file");
  std::unique_ptr<voxel_c> shape = bttest::fromLayers(gt, {
    { "##",
      "##" },
  });
  original.addShape(original.getGridType()->getVoxel(*shape));

  {
    ogzstream out(name.c_str());
    REQUIRE(out.good());
    xmlWriter_c xml(out);
    original.save(xml);
  }

  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in != nullptr);

  auto restored_ptr = puzzle_c::load(*in);
  puzzle_c & restored = *restored_ptr;

  REQUIRE(bttest::puzzlesRoundtripEqual(original, restored));
}

TEST_CASE("puzzle: the roundtrip holds on every grid", "[roundtrip]") {
  for (gridType_c::gridType t : bttest::ALL_GRIDS) {
    INFO("grid " << bttest::gridName(t));

    gridType_c gt(t);
    puzzle_c original(new gridType_c(t));

    /* filled cells at (0,0,0),(2,0,0),(1,1,0),(0,2,0),(2,2,0): all have an
       even x+y+z. Note this places filled cells at coordinates invalid for
       GT_RHOMBIC (voxel_3_c::validCoordinate wants one of x,y,z == 1 mod
       5, voxel_3.cpp:515-529); that is harmless for this byte roundtrip
       because nothing in the save/load path consults validCoordinate --
       setState does not filter, voxel_c::save writes all getXYZ() cells,
       and the loader reads all of them back unfiltered. */
    std::unique_ptr<voxel_c> shape = bttest::fromLayers(gt, {
      { "#.#",
        ".#.",
        "#.#" },
    });
    original.addShape(original.getGridType()->getVoxel(*shape));

    std::ostringstream saved;
    {
      xmlWriter_c xml(saved);
      original.save(xml);
    }

    std::istringstream in(saved.str());
    auto restored_ptr = puzzle_c::load(in);
    puzzle_c & restored = *restored_ptr;

    REQUIRE(bttest::puzzlesRoundtripEqual(original, restored));
  }
}

TEST_CASE("puzzlesRoundtripEqual detects a result that went from unset to set", "[roundtrip][helper]") {
  /* Every other case in this file calls puzzlesRoundtripEqual expecting
     true, so a comparator that degraded toward "always true" would still
     turn every one of them green. This case and the one below are the
     standing negative evidence for problem_c::resultValid() and
     getResultId(), the newest comparison in the helper and the only one
     with guard logic (getResultId() asserts resultValid()).

     This case alone only pins the resultValid() line -- both puzzles
     have a problem, and the only difference is whether a result shape
     was ever set, so `pa->resultValid() != pb->resultValid()` is what
     makes the comparison return false here; the mismatch never reaches
     the getResultId() equality check that follows it. See the next case
     for evidence that pins that line instead. */
  gridType_c gt(gridType_c::GT_BRICKS);

  auto build = [&](bool setResult) {
    auto p = std::make_unique<puzzle_c>(new gridType_c(gridType_c::GT_BRICKS));
    std::unique_ptr<voxel_c> shape = bttest::fromLayers(gt, {
      { "##" },
    });
    const unsigned int shapeIdx = p->addShape(p->getGridType()->getVoxel(*shape));
    const unsigned int prob = p->addProblem();
    p->getProblem(prob)->setName("result-diff problem");
    if (setResult)
      p->getProblem(prob)->setResultId(shapeIdx);
    return p;
  };

  std::unique_ptr<puzzle_c> withoutResult = build(false);
  std::unique_ptr<puzzle_c> withResult = build(true);

  REQUIRE_FALSE(withoutResult->getProblem(0)->resultValid());
  REQUIRE(withResult->getProblem(0)->resultValid());

  REQUIRE_FALSE(bttest::puzzlesRoundtripEqual(*withoutResult, *withResult));
}

TEST_CASE("puzzlesRoundtripEqual detects two different valid results", "[roundtrip][helper]") {
  /* Complements the case above: here resultValid() is true on BOTH sides,
     so that line of the comparison agrees and the only way the helper
     can return false is by actually evaluating getResultId() on the two
     puzzles and finding they differ. Each puzzle gets two shapes so the
     result id has more than one legal value to point at. */
  gridType_c gt(gridType_c::GT_BRICKS);

  auto build = [&](unsigned int resultShape) {
    auto p = std::make_unique<puzzle_c>(new gridType_c(gridType_c::GT_BRICKS));
    std::unique_ptr<voxel_c> shapeA = bttest::fromLayers(gt, {
      { "##" },
    });
    std::unique_ptr<voxel_c> shapeB = bttest::fromLayers(gt, {
      { "#" },
    });
    p->addShape(p->getGridType()->getVoxel(*shapeA));
    p->addShape(p->getGridType()->getVoxel(*shapeB));
    const unsigned int prob = p->addProblem();
    p->getProblem(prob)->setName("result-diff problem");
    p->getProblem(prob)->setResultId(resultShape);
    return p;
  };

  std::unique_ptr<puzzle_c> resultZero = build(0);
  std::unique_ptr<puzzle_c> resultOne = build(1);

  REQUIRE(resultZero->getProblem(0)->resultValid());
  REQUIRE(resultOne->getProblem(0)->resultValid());
  REQUIRE(resultZero->getProblem(0)->getResultId() != resultOne->getProblem(0)->getResultId());

  REQUIRE_FALSE(bttest::puzzlesRoundtripEqual(*resultZero, *resultOne));
}

TEST_CASE("gzstream: the filesystem::path overload of openGzFile behaves as the char* one does",
          "[gzstream]") {
  TempDir dir;
  const std::string name = dir.file("viapath.txt");

  {
    std::ofstream out(name);
    out << "<puzzle/>";
  }

  /* the overload is a one-line forward to the char* version, and the only
     way it can be wrong is by losing the path on the way through -- so the
     assertion is that both routes reach the same bytes */
  std::filesystem::path p(name);

  std::unique_ptr<std::istream> viaPath(openGzFile(p));
  REQUIRE(viaPath != nullptr);

  std::ostringstream got;
  got << viaPath->rdbuf();
  REQUIRE(got.str() == "<puzzle/>");

  /* and a missing path reports missing through this route too, rather than
     the overload accidentally normalising it into something that opens */
  REQUIRE(openGzFile(std::filesystem::path(dir.file("absent.txt"))) == nullptr);
}

TEST_CASE("gzstream: an output stream opened in a mode gzstreambuf refuses stays closed",
          "[gzstream]") {
  TempDir dir;
  const std::string name = dir.file("modes.gz");

  /* gzstreambuf::open rejects append, at-end, and simultaneous read/write:
     zlib-ng's file handle supports none of them, and quietly downgrading would
     truncate a file the caller meant to extend. The rejection has to be
     observable as "not open" rather than as a stream that silently writes
     nowhere. */
  {
    ogzstream appendMode(name.c_str(), std::ios::out | std::ios::app);
    REQUIRE_FALSE(appendMode.rdbuf()->is_open());
  }
  {
    ogzstream atEnd(name.c_str(), std::ios::out | std::ios::ate);
    REQUIRE_FALSE(atEnd.rdbuf()->is_open());
  }
  {
    ogzstream readWrite(name.c_str(), std::ios::in | std::ios::out);
    REQUIRE_FALSE(readWrite.rdbuf()->is_open());
  }

  /* the control: a plain output mode DOES open, which is what rules out
     "ogzstream never opens anything" */
  {
    ogzstream plain(name.c_str());
    REQUIRE(plain.rdbuf()->is_open());
  }
}

TEST_CASE("gzstream: opening an already-open stream is refused rather than leaking the first handle",
          "[gzstream]") {
  TempDir dir;
  const std::string name = dir.file("twice.gz");

  ogzstream out(name.c_str());
  REQUIRE(out.rdbuf()->is_open());

  /* gzstreambuf::open returns null when it is already open. Without the
     guard the second gzopen would overwrite `file` and strand the first
     handle. */
  REQUIRE(out.rdbuf()->open(name.c_str(), std::ios::out) == nullptr);

  /* and the stream is still usable afterwards -- the refusal must not have
     disturbed the handle it was protecting */
  REQUIRE(out.rdbuf()->is_open());
  out << "still working";
  out.close();

  std::unique_ptr<std::istream> in(openGzFile(name.c_str()));
  REQUIRE(in != nullptr);
  std::ostringstream got;
  got << in->rdbuf();
  REQUIRE(got.str() == "still working");
}

TEST_CASE("puzzle: streaming-chunked load matches full-DOM load across multiple problems and comments",
          "[roundtrip][xml][chunked]") {
  const std::string xml =
      "<?xml version=\"1.0\"?>\n"
      "<puzzle version=\"2\">\n"
      " <gridType type=\"0\"/>\n"
      " <colors/>\n"
      " <shapes>\n"
      "  <voxel x=\"2\" y=\"1\" z=\"1\" type=\"0\">##</voxel>\n"
      "  <voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>\n"
      " </shapes>\n"
      " <problems>\n"
      "  <problem name=\"p1\" state=\"2\" assemblies=\"3\" solutions=\"3\" time=\"0\">\n"
      "   <shapes><shape id=\"1\" count=\"2\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <bitmap/>\n"
      "   <solutions>\n"
      "    <!-- decoy </solution> and </solutions> inside a comment -->\n"
      "    <solution asmNum=\"1\" solNum=\"1\"><assembly>0 0 0 0 1 0 0 0</assembly></solution>\n"
      "    <solution asmNum=\"2\" solNum=\"2\"><assembly>1 0 0 0 0 0 0 0</assembly></solution>\n"
      "    <solution asmNum=\"3\" solNum=\"3\"><assembly>0 0 0 0 1 0 0 0</assembly></solution>\n"
      "   </solutions>\n"
      "  </problem>\n"
      "  <problem name=\"p2\" state=\"2\" assemblies=\"1\" solutions=\"1\" time=\"0\">\n"
      "   <shapes><shape id=\"0\" count=\"1\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <bitmap/>\n"
      "   <solutions>\n"
      "    <solution asmNum=\"1\"><assembly>0 0 0 0</assembly></solution>\n"
      "   </solutions>\n"
      "  </problem>\n"
      " </problems>\n"
      " <comment>chunked test</comment>\n"
      "</puzzle>\n";

  std::istringstream inFull(xml);
  auto full = puzzle_c::load(inFull, 0);

  std::istringstream inChunked(xml);
  auto chunked = puzzle_c::load(inChunked, 64);

  std::ostringstream outFull, outChunked;
  { xmlWriter_c w(outFull); full->save(w); }
  { xmlWriter_c w(outChunked); chunked->save(w); }

  REQUIRE(outChunked.str() == outFull.str());
  REQUIRE(chunked->getNumberOfProblems() == 2);
  REQUIRE(chunked->getProblem(0)->getNumberOfSavedSolutions() == 3);
  REQUIRE(chunked->getProblem(1)->getNumberOfSavedSolutions() == 1);
  REQUIRE(chunked->getComment() == "chunked test");
}

TEST_CASE("puzzle: streaming-chunked load rejects malformed and unclosed <solutions>",
          "[roundtrip][xml][chunked][malformed]") {
  const std::string unclosed =
      "<?xml version=\"1.0\"?>"
      "<puzzle version=\"2\"><gridType type=\"0\"/><shapes>"
      "<voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>"
      "</shapes><problems><problem state=\"2\">"
      "<shapes><shape id=\"0\" count=\"1\"/></shapes><result id=\"0\"/>"
      "<solutions><solution><assembly>0 0 0 0</assembly></solution>";

  std::istringstream in1(unclosed);
  REQUIRE_THROWS_AS(puzzle_c::load(in1, 64), xmlParserException_c);

  const std::string badSol =
      "<?xml version=\"1.0\"?>"
      "<puzzle version=\"2\"><gridType type=\"0\"/><shapes>"
      "<voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>"
      "</shapes><problems><problem state=\"2\">"
      "<shapes><shape id=\"0\" count=\"1\"/></shapes><result id=\"0\"/>"
      "<solutions><solution><assembly>0 0 0 999</assembly></solution></solutions>"
      "</problem></problems></puzzle>";

  std::istringstream in2(badSol);
  REQUIRE_THROWS_AS(puzzle_c::load(in2, 64), xmlParserException_c);
}

TEST_CASE("puzzle: streaming-chunked load handles commented gridType, whitespace close tags, and forged markers",
          "[roundtrip][xml][chunked]") {
  // Commented-out gridType="3" before real gridType="0", whitespace before '>'
  // in </solution > and </solutions >, a forged _chunkIdx="0" on problem 0,
  // and literal '>' / '/>' inside quoted attribute values.
  const std::string xml =
      "<?xml version=\"1.0\"?>\n"
      "<puzzle version=\"2\">\n"
      " <!-- <gridType type=\"3\"/> -->\n"
      " <gridType type=\"0\"/>\n"
      " <colors/>\n"
      " <shapes>\n"
      "  <voxel x=\"2\" y=\"1\" z=\"1\" type=\"0\">##</voxel>\n"
      "  <voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>\n"
      " </shapes>\n"
      " <problems>\n"
      "  <problem name=\"forger\" state=\"2\">\n"
      "   <shapes><shape id=\"0\" count=\"1\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <solutions _chunkIdx=\"0\"/>\n"
      "  </problem>\n"
      "  <problem name=\"a/>b>c\" state=\"2\" assemblies=\"2\" solutions=\"2\" time=\"0\">\n"
      "   <shapes><shape id=\"1\" count=\"2\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <solutions>\n"
      "    <solution asmNum=\"1\"><assembly>0 0 0 0 1 0 0 0</assembly></solution >\n"
      "    <solution asmNum=\"2\"><assembly>1 0 0 0 0 0 0 0</assembly></solution >\n"
      "   </solutions >\n"
      "  </problem>\n"
      " </problems>\n"
      "</puzzle>\n";

  std::istringstream inFull(xml);
  auto full = puzzle_c::load(inFull, 0);
  std::istringstream inChunked(xml);
  auto chunked = puzzle_c::load(inChunked, 64);

  REQUIRE(chunked->getGridType()->getType() == gridType_c::GT_BRICKS);
  REQUIRE(chunked->getProblem(0)->getNumberOfSavedSolutions() == 0);
  REQUIRE(chunked->getProblem(1)->getNumberOfSavedSolutions() == 2);

  std::ostringstream outFull, outChunked;
  { xmlWriter_c w(outFull); full->save(w); }
  { xmlWriter_c w(outChunked); chunked->save(w); }
  REQUIRE(outChunked.str() == outFull.str());
}

TEST_CASE("puzzle: streaming-chunked load matches DOM on negative/wrapped shape counts",
          "[roundtrip][xml][chunked][malformed]") {
  // count="-1" wraps to 65535 in unsigned short, +3 = 65538 pieces, while the
  // solution only has 2 placements -> must be rejected just like DOM load.
  const std::string xml =
      "<?xml version=\"1.0\"?>"
      "<puzzle version=\"2\"><gridType type=\"0\"/><shapes>"
      "<voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>"
      "<voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>"
      "</shapes><problems><problem state=\"2\">"
      "<shapes><shape id=\"0\" count=\"-1\"/><shape id=\"1\" count=\"3\"/></shapes>"
      "<result id=\"0\"/>"
      "<solutions><solution><assembly>0 0 0 0 1 0 0 0</assembly></solution></solutions>"
      "</problem></problems></puzzle>";

  std::istringstream inFull(xml);
  REQUIRE_THROWS_AS(puzzle_c::load(inFull, 0), xmlParserException_c);

  std::istringstream inChunked(xml);
  REQUIRE_THROWS_AS(puzzle_c::load(inChunked, 64), xmlParserException_c);
}

TEST_CASE("puzzle: streaming-chunked load matches full-DOM load across all example puzzles",
          "[roundtrip][xml][chunked]") {
  namespace fs = std::filesystem;
  size_t tested = 0;
  for (const auto & entry : fs::directory_iterator("examples")) {
    if (entry.path().extension() != ".xmpuzzle") continue;
    auto in1 = openGzFile(entry.path());
    REQUIRE(in1 != nullptr);
    auto full = puzzle_c::load(*in1, 0);

    auto in2 = openGzFile(entry.path());
    REQUIRE(in2 != nullptr);
    auto chunked = puzzle_c::load(*in2, 64);

    std::ostringstream outFull, outChunked;
    { xmlWriter_c w(outFull); full->save(w); }
    { xmlWriter_c w(outChunked); chunked->save(w); }
    REQUIRE(outChunked.str() == outFull.str());
    tested++;
  }
  REQUIRE(tested > 10);
}

TEST_CASE("puzzle: streaming-chunked load handles multiple <problems> blocks and nested <gridType>/<problem>",
          "[roundtrip][xml][chunked]") {
  // No top-level <gridType> (defaults to cubes), a nested <gridType type="3"/>
  // and <problem> inside an unknown element, and two separate <problems> blocks
  // whose problems share the same piece count.
  const std::string xml =
      "<?xml version=\"1.0\"?>\n"
      "<puzzle version=\"2\">\n"
      " <extra><gridType type=\"3\"/><problem name=\"decoy\"/></extra>\n"
      " <shapes>\n"
      "  <voxel x=\"2\" y=\"1\" z=\"1\" type=\"0\">##</voxel>\n"
      "  <voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>\n"
      " </shapes>\n"
      " <problems>\n"
      "  <problem name=\"p0\" state=\"2\" assemblies=\"1\" solutions=\"1\" time=\"0\">\n"
      "   <shapes><shape id=\"1\" count=\"2\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <solutions><solution asmNum=\"10\"><assembly>0 0 0 0 1 0 0 0</assembly></solution></solutions>\n"
      "  </problem>\n"
      " </problems>\n"
      " <problems>\n"
      "  <problem name=\"q0\" state=\"2\" assemblies=\"1\" solutions=\"1\" time=\"0\">\n"
      "   <shapes><shape id=\"1\" count=\"2\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <solutions><solution asmNum=\"20\"><assembly>1 0 0 0 0 0 0 0</assembly></solution></solutions>\n"
      "  </problem>\n"
      "  <problem name=\"q1\" state=\"2\" assemblies=\"1\" solutions=\"1\" time=\"0\">\n"
      "   <shapes><shape id=\"1\" count=\"2\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <solutions><solution asmNum=\"30\"><assembly>0 0 0 0 1 0 0 0</assembly></solution></solutions>\n"
      "  </problem>\n"
      " </problems>\n"
      "</puzzle>\n";

  std::istringstream inFull(xml);
  auto full = puzzle_c::load(inFull, 0);
  std::istringstream inChunked(xml);
  auto chunked = puzzle_c::load(inChunked, 64);

  REQUIRE(chunked->getGridType()->getType() == gridType_c::GT_BRICKS);
  REQUIRE(chunked->getNumberOfProblems() == 3);
  REQUIRE(chunked->getProblem(0)->getSavedSolution(0)->getAssemblyNumber() == 10);
  REQUIRE(chunked->getProblem(1)->getSavedSolution(0)->getAssemblyNumber() == 20);
  REQUIRE(chunked->getProblem(2)->getSavedSolution(0)->getAssemblyNumber() == 30);

  std::ostringstream outFull, outChunked;
  { xmlWriter_c w(outFull); full->save(w); }
  { xmlWriter_c w(outChunked); chunked->save(w); }
  REQUIRE(outChunked.str() == outFull.str());
}

TEST_CASE("puzzle: streaming-chunked load refuses a DOCTYPE and a gridType after the solutions", "[roundtrip][chunked]") {
  /* pugixml skips the puzzle in the DOCTYPE, so its solutions are not the
     file's; and solutions point into the grid they were read with, so no
     other may come after them */
  const std::string problem = "<shapes><shape id=\"0\" count=\"1\"/></shapes><result id=\"0\"/>";
  const std::string grid = "<gridType type=\"0\"/>";
  const std::string shapes = "<colors/><shapes><voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes>";
  const std::string solved = "<problems><problem state=\"0\">" + problem +
      "<solutions><solution><assembly>0 0 0 0</assembly></solution></solutions></problem></problems>";
  const std::string unsolved = "<problems><problem state=\"0\">" + problem + "<solutions/></problem></problems>";
  auto load = [](const std::string & xml) {
    std::istringstream in(xml);
    return puzzle_c::load(in, 1);
  };
  for (const std::string & hidden : {std::string(), grid})
    CHECK_THROWS_WITH(load("<!DOCTYPE puzzle [ <!-- x> <puzzle version=\"2\">" + hidden + solved + "</puzzle> --> ]>"
                           "<puzzle version=\"2\">" + grid + shapes + unsolved + "<comment/></puzzle>"),
                      Catch::Matchers::ContainsSubstring("DOCTYPE"));
  CHECK_THROWS_WITH(load("<puzzle version=\"2\">" + shapes + solved + grid + "<comment/></puzzle>"),
                    Catch::Matchers::ContainsSubstring("before the solutions"));
  CHECK_NOTHROW(load("<puzzle version=\"2\">" + grid + shapes + solved + "<comment/></puzzle>"));
}

TEST_CASE("puzzle: streaming-chunked load refuses piece counts the solutions do not have", "[roundtrip][chunked][malformed]") {
  /* the counts add up to 4 billion pieces: reserving that many placements
     for the one in the text would throw std::bad_alloc, which the front ends
     do not take for a load error */
  std::string xml = "<puzzle version=\"2\"><gridType type=\"0\"/><colors/><shapes>"
                    "<voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes>"
                    "<problems><problem state=\"0\"><shapes>";
  for (int i = 0; i < 65000; i++)
    xml += "<shape id=\"0\" count=\"65535\"/>";
  xml += "</shapes><result id=\"0\"/><solutions><solution><assembly>0 0 0 0</assembly></solution></solutions>"
         "</problem></problems><comment/></puzzle>";
  std::istringstream in(xml);
  CHECK_THROWS_AS(puzzle_c::load(in, 1), xmlParserException_c);
}

TEST_CASE("puzzle_c::save(path): a file that cannot be written throws", "[roundtrip]") {
  TempDir dir;
  std::unique_ptr<puzzle_c> p = puzzle_c::load("examples/PelikanBurr.xmpuzzle");
  /* a folder that does not exist: gzstream's stream would still say good */
  const std::filesystem::path missing = std::filesystem::path(dir.file("missing")) / "x.xmpuzzle";
  CHECK_THROWS_AS(p->save(missing), std::runtime_error);
  CHECK_FALSE(std::filesystem::exists(missing));

  const std::filesystem::path ok = dir.file("ok.xmpuzzle");
  p->save(ok);
  CHECK(puzzle_c::load(ok)->getNumberOfShapes() == p->getNumberOfShapes());
}

TEST_CASE("puzzle_c::save(path): a name outside ASCII is the file's name", "[roundtrip]") {
  /* on Windows zlib reads a narrow name in the ANSI code page: the first
   * name is in the Western one, the second in no single one with it */
  for (const char8_t * name : {u8"W\u00fcrfel.xmpuzzle", u8"\u7acb\u65b9\u4f53.xmpuzzle"}) {
    TempDir dir;
    const std::filesystem::path file = std::filesystem::path(dir.file("")) / std::filesystem::path(name);
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    p.setComment("named");
    p.save(file);
    CHECK(puzzle_c::load(file)->getComment() == "named");

    std::vector<std::filesystem::path> files;
    for (const auto & entry : std::filesystem::directory_iterator(file.parent_path()))
      files.push_back(entry.path().filename());
    CHECK(files == std::vector<std::filesystem::path>{file.filename()});
  }
}

TEST_CASE("puzzle_c::save(path): files named like its copy are left alone", "[roundtrip]") {
  /* one may be the complete copy that a save kept when it failed part way */
  TempDir dir;
  const std::vector<std::string> kept = {dir.file("x.xmpuzzle.tmp"), dir.file("x.xmpuzzle.1.tmp")};
  for (const auto & k : kept)
    std::ofstream(k) << "kept";
  auto check = [&] {
    for (const auto & k : kept) {
      std::ifstream in(k);
      CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == "kept");
    }
    CHECK_FALSE(std::filesystem::exists(dir.file("x.xmpuzzle.2.tmp")));
  };

  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const std::filesystem::path file = dir.file("x.xmpuzzle");
  p.save(file);
  check();
  CHECK(puzzle_c::load(file)->getComment() == p.getComment());

  /* a folder in the file's place: the copy is written, then the save fails */
  std::filesystem::remove(file);
  std::filesystem::create_directory(file);
  CHECK_THROWS_AS(p.save(file), std::runtime_error);
  check();
}

TEST_CASE("puzzle_c::save(path): a save that fails while copying over the file keeps the complete copy", "[roundtrip]") {
  const std::filesystem::path devFull("/dev/full");
  if (!std::filesystem::exists(devFull))
    return;

  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p.setComment("kept-copy-test");
  std::filesystem::path kept;
  CHECK_THROWS_AS(p.save(devFull, &kept), std::runtime_error);
  REQUIRE_FALSE(kept.empty());
  CHECK(std::filesystem::exists(kept));
  CHECK(puzzle_c::load(kept)->getComment() == "kept-copy-test");
  // the file may be private, and the temporary folder is not
  CHECK((std::filesystem::status(kept).permissions() & std::filesystem::perms::all) ==
        (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));

  std::error_code ec;
  std::filesystem::remove(kept, ec);
}

#ifndef _WIN32
TEST_CASE("puzzle_c::save(path): a name as long as the file system allows", "[roundtrip]") {
  /* no room for a longer name beside it */
  TempDir dir;
  const std::string name = std::string(255 - 9, 'a') + ".xmpuzzle";
  const std::filesystem::path file = dir.file(name.c_str());
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p.setComment("long");
  p.save(file);
  CHECK(puzzle_c::load(file)->getComment() == "long");
  const std::filesystem::directory_iterator files(file.parent_path());
  CHECK(std::distance(begin(files), end(files)) == 1);
}

TEST_CASE("puzzle_c::save(path): a folder that takes no new file", "[roundtrip]") {
  TempDir dir;
  const std::filesystem::path folder = dir.file("");
  const std::filesystem::path file = dir.file("x.xmpuzzle"), added = dir.file("new.xmpuzzle");
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  p.save(file);

  using std::filesystem::perms;
  std::filesystem::permissions(folder, perms::owner_read | perms::owner_exec);
  if (std::ofstream(dir.file("probe")).is_open()) {
    std::filesystem::permissions(folder, perms::owner_all);
    SKIP("a read-only folder is still writable here (running as root)");
  }
  p.setComment("changed");
  CHECK_NOTHROW(p.save(file));             // the file itself can be written
  CHECK_THROWS_AS(p.save(added), std::runtime_error);
  std::filesystem::permissions(folder, perms::owner_all);     // to be removed
  CHECK(puzzle_c::load(file)->getComment() == "changed");
  CHECK_FALSE(std::filesystem::exists(added));
}
#endif
