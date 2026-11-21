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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

/* Version 3 files: <burrtools version="3"> in the v2 envelope, its
 * <generator>, the play and bevel per problem, and refusing other versions
 * (design/xmpuzzle.rnc). */

#include <catch2/catch_test_macros.hpp>
#include "test_helpers.h"
#include "lib/assembler_1.h"
#include "lib/solver/solverspec.h"
#include "lib/assembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "tools/releaseversion.h"
#include "tools/xml.h"

#include <pugixml.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

using bttest::fromLayers;

namespace {

/* a solved 1x3 bar of a unit cube and a 1x2 piece, two problems, one
 * solution each; with measured play when `play`, which only version 3 keeps */
std::unique_ptr<puzzle_c> barPuzzle(bool play, const std::string & comment = "")
{
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const gridType_c & gt = *p->getGridType();
  const unsigned int a = p->addShape(fromLayers(gt, {{"#"}}));
  const unsigned int b = p->addShape(fromLayers(gt, {{"##"}}));
  const unsigned int r = p->addShape(fromLayers(gt, {{"###"}}));
  p->setComment(comment);

  for (int i = 0; i < 2; i++) {
    problem_c * pr = p->getProblem(p->addProblem());
    pr->setName("problem " + std::to_string(i));
    pr->setResultId(r);
    pr->setShapeMaximum(a, 1);
    pr->setShapeMaximum(b, 1);
    pr->setRotations(play);
    pr->setRotationModel({ 0.0126, 0.0317 });
    pr->setAssembler(std::make_unique<assembler_1_c>(makeSolverSpec(*pr), bttest::settings()));
    assembly_c * as = new assembly_c(&gt);
    as->addPlacement(0, 0, 0, 0);
    as->addPlacement(0, 1, 0, 0);
    pr->addSolution(as);
    pr->finishedSolving();
    if (play)
      pr->getSavedSolution(0)->setPlay({ 0.0616, 0.0348, 0.032 });
  }
  return p;
}

std::string saveText(const puzzle_c & p)
{
  std::ostringstream out;
  {
    xmlWriter_c xml(out);
    p.save(xml);
  }
  return out.str();
}

std::unique_ptr<puzzle_c> loadText(const std::string & text, size_t chunkThreshold = 0)
{
  std::istringstream in(text);
  return puzzle_c::load(in, chunkThreshold);
}

std::string loadError(const std::string & text)
{
  try {
    loadText(text);
  }
  catch (const xmlParserException_c & e) {
    return e.what();
  }
  return "";
}

/* the plain message a file of another format version is refused with */
std::string versionError(const std::string & text)
{
  try {
    loadText(text);
  }
  catch (const newerFormatException_c & e) {
    return e.what();
  }
  FAIL("not refused as a file of another version");
  return "";
}

void replaceOnce(std::string & text, const std::string & from, const std::string & to)
{
  const size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  REQUIRE(text.find(from, at + 1) == std::string::npos);
  text.replace(at, from.size(), to);
}

/* a version 3 file, in the envelope or standalone, without solutions */
std::string v3File(const std::string & version, const std::string & generator, bool envelope = true)
{
  std::string body =
      "<burrtools version=\"" + version + "\">"
      "<meta>" + generator + "</meta>"
      "<gridType type=\"0\"/><colors/>"
      "<shapes><voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes>"
      "<problems/><comment>inner</comment>"
      "</burrtools>";
  if (!envelope)
    return body;
  return "<?xml version=\"1.0\"?><puzzle version=\"2\"><gridType type=\"0\"/>"
         "<comment popup=\"\">outer</comment>" + body + "</puzzle>";
}

const char * const burrToolsGenerator =
    "<generator name=\"BurrTools\" version=\"0.8.0\" url=\"https://github.com/burr-tools/burr-tools/releases\"/>";

} // namespace

TEST_CASE("file version: a puzzle that v2 holds is saved as plain v2", "[fileversion]") {
  auto p = barPuzzle(false);
  const std::string text = saveText(*p);

  CHECK(text.find("<puzzle version=\"2\">") != std::string::npos);
  CHECK(text.find(" rotationPlay=\"0.0126\" rotationBevel=\"0.0317\"") != std::string::npos);
  CHECK(text.find("<burrtools") == std::string::npos);
  CHECK(text.find(" play=") == std::string::npos);
  CHECK(text.find("<meta>") == std::string::npos);

  auto back = loadText(text);
  CHECK(back->getWriterName().empty());
  CHECK(back->getWriterVersion().empty());
}

TEST_CASE("file version: what only version 3 keeps goes into the v2 envelope", "[fileversion]") {
  auto p = barPuzzle(true, "A 50% puzzle @home");
  p->setCommentPopup(true);
  REQUIRE(p->needsV3());
  const std::string text = saveText(*p);

  pugi::xml_document doc;
  REQUIRE(doc.load_string(text.c_str()));
  const pugi::xml_node outer = doc.document_element();

  SECTION("BurrTools 0.8 sees an empty cube puzzle whose comment pops up") {
    CHECK(std::string(outer.name()) == "puzzle");
    CHECK(std::string(outer.attribute("version").value()) == "2");
    CHECK_FALSE(outer.attribute("rotationPlay"));

    pugi::xml_node first = outer.first_child();
    CHECK(std::string(first.name()) == "gridType");
    CHECK(std::string(first.attribute("type").value()) == "0");

    pugi::xml_node notice = first.next_sibling();
    CHECK(std::string(notice.name()) == "comment");
    CHECK(notice.attribute("popup"));
    const std::string n = notice.child_value();
    CHECK(n.find("requires BurrTools 0.9 or newer") != std::string::npos);
    CHECK(n.find(btversion::RELEASES_PAGE) != std::string::npos);
    /* the puzzle's comment after the notice, without what FLTK interprets */
    CHECK(n.find("Do not save") < n.find("--- Puzzle description ---\nA 50 puzzle home"));

    CHECK(std::string(notice.next_sibling().name()) == "burrtools");
    CHECK_FALSE(outer.child("shapes"));
    CHECK_FALSE(outer.child("problems"));
  }

  SECTION("<burrtools> holds the puzzle and names its writer") {
    const pugi::xml_node bt = outer.child("burrtools");
    CHECK(std::string(bt.attribute("version").value()) == "3");
    CHECK_FALSE(bt.attribute("rotationPlay"));

    const pugi::xml_node g = bt.first_child().child("generator");
    CHECK(std::string(bt.first_child().name()) == "meta");
    CHECK(std::string(g.attribute("name").value()) == "BurrTools");
    CHECK(std::string(g.attribute("version").value()) == burrToolsVersion());
    CHECK(std::string(g.attribute("url").value()) == btversion::RELEASES_PAGE);

    CHECK(std::string(bt.child("comment").child_value()) == "A 50% puzzle @home");

    /* the play and bevel on every problem */
    int problems = 0;
    for (pugi::xml_node pr : bt.child("problems").children("problem")) {
      problems++;
      CHECK(std::string(pr.attribute("play").value()) == "0.0126");
      CHECK(std::string(pr.attribute("bevel").value()) == "0.0317");
      CHECK(std::string(pr.attribute("rotations").value()) == "1");
      CHECK_FALSE(pr.attribute("rotationPlay"));
    }
    CHECK(problems == 2);
  }

  SECTION("loading reads <burrtools> and drops the envelope") {
    for (size_t threshold : { size_t(0), size_t(64) }) {
      INFO("chunk threshold " << threshold);
      auto back = loadText(text, threshold);
      CHECK(back->getComment() == "A 50% puzzle @home");
      CHECK(back->getCommentPopup());
      CHECK(back->getWriterName() == "BurrTools");
      CHECK(back->getWriterVersion() == burrToolsVersion());
      REQUIRE(back->getNumberOfProblems() == 2);
      for (unsigned int i = 0; i < 2; i++) {
        CHECK(back->getProblem(i)->getRotations());
        REQUIRE(back->getProblem(i)->getRotationModel());
        CHECK(back->getProblem(i)->getRotationModel()->play == 0.0126);
        CHECK(back->getProblem(i)->getRotationModel()->chamfer == 0.0317);
      }
      REQUIRE(back->getProblem(1)->getNumberOfSavedSolutions() == 1);
      REQUIRE(back->getProblem(1)->getSavedSolution(0)->getPlay());
      CHECK(back->getProblem(1)->getSavedSolution(0)->getPlay()->upper == 0.0616);

      /* saving again writes the same file: the notice is not taken in */
      CHECK(saveText(*back) == text);
    }
  }
}

TEST_CASE("file version: a standalone <burrtools> loads like one in the envelope", "[fileversion]") {
  auto p = barPuzzle(true, "standalone");
  const std::string text = saveText(*p);
  const size_t from = text.find("<burrtools");
  const size_t to = text.find("</burrtools>") + std::string("</burrtools>").size();
  REQUIRE(from != std::string::npos);
  const std::string standalone = text.substr(from, to - from);

  for (size_t threshold : { size_t(0), size_t(64) }) {
    INFO("chunk threshold " << threshold);
    auto back = loadText(standalone, threshold);
    CHECK(back->getComment() == "standalone");
    CHECK(saveText(*back) == text);
  }
}

TEST_CASE("file version: every problem keeps its own model", "[fileversion]") {
  std::string text = saveText(*barPuzzle(true));

  SECTION("problems with different models") {
    std::string edited = text;
    const size_t second = edited.find("play=\"0.0126\"", edited.find("play=\"0.0126\"") + 1);
    REQUIRE(second != std::string::npos);
    edited.replace(second, 13, "play=\"0.5\"");
    auto back = loadText(edited);
    CHECK(back->getProblem(0)->getRotationModel()->play == 0.0126);
    CHECK(back->getProblem(1)->getRotationModel()->play == 0.5);
    CHECK(saveText(*back) == edited);
  }

  SECTION("a problem without one has none") {
    std::string edited = text;
    const size_t first = edited.find(" play=\"0.0126\" bevel=\"0.0317\"");
    edited.erase(first, std::string(" play=\"0.0126\" bevel=\"0.0317\"").size());
    replaceOnce(edited, " play=\"0.0126\"", " play=\"0.02\"");
    auto back = loadText(edited);
    CHECK_FALSE(back->getProblem(0)->getRotationModel());
    CHECK(back->getProblem(1)->getRotationModel()->play == 0.02);
  }

  SECTION("none at all: no model") {
    std::string edited = text;
    for (int i = 0; i < 2; i++)
      edited.erase(edited.find(" play=\"0.0126\" bevel=\"0.0317\""),
                   std::string(" play=\"0.0126\" bevel=\"0.0317\"").size());
    auto back = loadText(edited);
    CHECK_FALSE(back->getProblem(0)->getRotationModel());
    CHECK_FALSE(back->getProblem(1)->getRotationModel());
  }

  SECTION("each must be valid") {
    std::string edited = text;
    edited.replace(edited.find("bevel=\"0.0317\""), 14, "");
    CHECK(loadError(edited).find("play and bevel must both be given") != std::string::npos);
  }

  SECTION("<burrtools rotationPlay> is not the model") {
    std::string edited = text;
    replaceOnce(edited, "<burrtools version=\"3\">",
                "<burrtools version=\"3\" rotationPlay=\"0.5\" rotationBevel=\"0.1\">");
    CHECK(loadText(edited)->getProblem(0)->getRotationModel()->play == 0.0126);
  }
}

TEST_CASE("file version: another version of <burrtools> is refused naming its writer", "[fileversion]") {
  SECTION("version 3 loads, in the envelope and standalone") {
    CHECK(loadText(v3File("3", burrToolsGenerator))->getComment() == "inner");
    CHECK(loadText(v3File("3", burrToolsGenerator, false))->getComment() == "inner");
  }

  SECTION("a newer version names the program and where to get it") {
    const std::string e = versionError(v3File("4",
        "<generator name=\"BurrTools\" version=\"1.2.0\" url=\"https://example.org/bt\"/>"));
    /* for users, as it is: no technical prefix */
    CHECK(e == "This puzzle was saved with BurrTools 1.2.0 and needs a newer version of BurrTools "
               "to open it.\n\nPlease download the latest version from:\nhttps://example.org/bt");
  }

  SECTION("only a web link is shown, else BurrTools' release page") {
    for (const char * url : { "http://example.org", "file:///etc/passwd", "https://a b", "", "https://",
                              "https://example.org/@->" }) {
      INFO(url);
      const std::string e = versionError(v3File("4",
          std::string("<generator name=\"X\" url=\"") + url + "\"/>"));
      CHECK(e.find("This puzzle was saved with X and needs") == 0);
      CHECK(e.find(btversion::RELEASES_PAGE) != std::string::npos);
    }
  }

  SECTION("a name that cannot be shown is left out") {
    for (const char * name : { "   ", "Burr@->Tools", "Burr&#9;Tools" }) {
      INFO("'" << name << "'");
      const std::string e = versionError(v3File("4", std::string("<generator name=\"") + name + "\"/>"));
      CHECK(e.find("This puzzle was saved and needs a newer version of BurrTools") == 0);
    }
  }

  SECTION("without a generator, and with versions that are not 3") {
    for (const char * v : { "4", "2", "03", "3.0", "" }) {
      INFO("'" << v << "'");
      const std::string e = versionError(v3File(v, ""));
      CHECK(e.find("This puzzle was saved and needs a newer version of BurrTools") == 0);
      CHECK(e.find(btversion::RELEASES_PAGE) != std::string::npos);
    }
  }

  SECTION("the bare <puzzle version=\"3\"> is malformed like any other version") {
    const std::string e = loadError(
        "<puzzle version=\"3\"><gridType type=\"0\"/><shapes/><problems/></puzzle>");
    CHECK(e.find("can only load files of version 1 and 2") != std::string::npos);
  }
}

TEST_CASE("file version: the streaming load ignores the envelope's grid", "[fileversion][chunked]") {
  /* a triangle grid inside, so taking the envelope's cube grid for the
   * solutions would not match */
  const std::string text =
      "<?xml version=\"1.0\"?>\n"
      "<puzzle version=\"2\"><gridType type=\"0\"/><comment popup=\"\">upgrade</comment>\n"
      "<burrtools version=\"3\"><meta/>\n"
      " <gridType type=\"1\"/>\n"
      " <colors/>\n"
      " <shapes>\n"
      "  <voxel x=\"2\" y=\"1\" z=\"1\" type=\"0\">##</voxel>\n"
      "  <voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>\n"
      " </shapes>\n"
      " <problems>\n"
      "  <problem name=\"p1\" state=\"2\" assemblies=\"2\" solutions=\"2\" time=\"0\">\n"
      "   <shapes><shape id=\"1\" count=\"2\"/></shapes>\n"
      "   <result id=\"0\"/>\n"
      "   <bitmap/>\n"
      "   <solutions>\n"
      "    <solution asmNum=\"1\" solNum=\"1\"><assembly>0 0 0 0 1 0 0 0</assembly></solution>\n"
      "    <solution asmNum=\"2\" solNum=\"2\"><assembly>1 0 0 0 0 0 0 0</assembly></solution>\n"
      "   </solutions>\n"
      "  </problem>\n"
      " </problems>\n"
      " <comment>inner</comment>\n"
      "</burrtools></puzzle>\n";

  auto full = loadText(text, 0);
  auto chunked = loadText(text, 64);
  CHECK(chunked->getGridType()->getType() == gridType_c::GT_DESCRIBED_TRIANGULAR_PRISM);
  CHECK(chunked->getComment() == "inner");
  REQUIRE(chunked->getProblem(0)->getNumberOfSavedSolutions() == 2);
  CHECK(saveText(*chunked) == saveText(*full));
}

TEST_CASE("file version: a file from a newer release says so", "[fileversion]") {
  auto noticeFor = [](const std::string & generator) {
    return newerVersionNotice(*loadText(v3File("3", generator)));
  };
  auto self = btversion::parseVersion(burrToolsVersion());

  CHECK(noticeFor("").empty());
  CHECK(noticeFor(burrToolsGenerator).find("newer") == std::string::npos);
  /* not BurrTools, or no release to compare */
  CHECK(noticeFor("<generator name=\"Other\" version=\"999.0.0\"/>").empty());
  CHECK(noticeFor("<generator name=\"BurrTools\" version=\"temp-64-bit\"/>").empty());

  if (self) {
    const std::string n = noticeFor(
        "<generator name=\"BurrTools\" version=\"999.0.0-3-gabcdef\" url=\"https://example.org/bt\"/>");
    CHECK(n.find("saved by BurrTools 999.0.0-3-gabcdef, which is newer than this version") != std::string::npos);
    CHECK(n.find("https://example.org/bt") != std::string::npos);

    /* a development build counts as its release */
    const std::string same = btversion::toString(*self);
    CHECK(noticeFor("<generator name=\"BurrTools\" version=\"" + same + "-99-g0\"/>").empty());
  }
}

/* Not run by default: writes every example puzzle, saved again, and a
 * version 3 file, as plain XML, to check against the schema by hand:
 *   test_burrtools "[.xmpuzzle-dump]"
 *   jing -c design/xmpuzzle.rnc $TMPDIR/burrtools-xmpuzzle-dump/NAME.xml */
TEST_CASE("file version: write files to check against the schema", "[.xmpuzzle-dump]") {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "burrtools-xmpuzzle-dump";
  fs::create_directories(dir);
  auto write = [&](const puzzle_c & p, const std::string & name) {
    std::ofstream out(dir / (name + ".xml"));
    out << saveText(p);
    REQUIRE(out.good());
  };
  size_t written = 0;
  for (const auto & entry : fs::directory_iterator("examples")) {
    if (entry.path().extension() != ".xmpuzzle") continue;
    write(*puzzle_c::load(entry.path()), entry.path().stem().string());
    written++;
  }
  write(*barPuzzle(true, "measured clearance"), "v3-clearance");
  write(*barPuzzle(false, "plain v2 with a model"), "v2-model");
  WARN("wrote " << written + 2 << " files to " << dir.string());
}

TEST_CASE("file version: the streaming load refuses another version before reading solutions",
          "[fileversion][chunked]") {
  /* solutions this version cannot read: were they parsed, loading would
   * fail with a parse error instead of the refusal naming the writer */
  const std::string body =
      "<burrtools version=\"4\">"
      "<meta><generator name=\"BurrTools\" version=\"1.2.0\" url=\"https://example.org/bt\"/></meta>"
      "<gridType type=\"0\"/><colors/>"
      "<shapes><voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes>"
      "<problems><problem state=\"2\"><shapes><shape id=\"0\" count=\"1\"/></shapes>"
      "<result id=\"0\"/><bitmap/><solutions>"
      "<solution><assembly><place part=\"p1\" q=\"1 0 0 0\"/></assembly></solution>"
      "<solution><assembly><place part=\"p1\" q=\"1 0 0 0\"/></assembly></solution>"
      "</solutions></problem></problems><comment/></burrtools>";
  const std::string envelope =
      "<?xml version=\"1.0\"?><puzzle version=\"2\"><gridType type=\"0\"/>"
      "<comment popup=\"\">upgrade</comment>" + body + "</puzzle>";

  for (const std::string * text : { &envelope, &body }) {
    for (size_t threshold : { size_t(0), size_t(64) }) {
      INFO((text == &body ? "standalone" : "envelope") << ", chunk threshold " << threshold);
      std::istringstream in(*text);
      try {
        puzzle_c::load(in, threshold);
        FAIL("loaded");
      }
      catch (const newerFormatException_c & e) {
        CHECK(std::string(e.what()).find("saved with BurrTools 1.2.0") != std::string::npos);
      }
    }
  }
}

TEST_CASE("file version: the envelope repeats only the start of a long comment", "[fileversion]") {
  auto noticeOf = [](const std::string & comment) {
    const std::string text = saveText(*barPuzzle(true, comment));
    pugi::xml_document doc;
    REQUIRE(doc.load_string(text.c_str()));
    const std::string n = doc.document_element().child("comment").child_value();
    const size_t at = n.find("--- Puzzle description ---\n");
    REQUIRE(at != std::string::npos);
    return n.substr(at + std::string("--- Puzzle description ---\n").size());
  };

  CHECK(noticeOf("short") == "short");

  /* at most 500 characters */
  CHECK(noticeOf(std::string(600, 'a')) == std::string(500, 'a') + " ...");
  CHECK(noticeOf(std::string(500, 'a')) == std::string(500, 'a'));

  /* at most 10 lines */
  std::string lines;
  for (int i = 0; i < 12; i++)
    lines += "line " + std::to_string(i) + "\n";
  const std::string cut = noticeOf(lines);
  CHECK(cut.find("line 9") != std::string::npos);
  CHECK(cut.find("line 10") == std::string::npos);
  CHECK(cut.substr(cut.size() - 4) == " ...");

  /* never half a UTF-8 character */
  const std::string umlauts = noticeOf(std::string(499, 'a') + "\xc3\xb6\xc3\xb6");
  CHECK(umlauts == std::string(499, 'a') + " ...");

  /* the puzzle keeps its whole comment */
  auto back = loadText(saveText(*barPuzzle(true, std::string(600, 'a'))));
  CHECK(back->getComment() == std::string(600, 'a'));
}
