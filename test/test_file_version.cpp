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

/* Version 3 files: <puzzle version="3"> in the v2 envelope, its
 * <generator>, physical model and clearances, and refusing other versions
 * (design/2026-11-22-xml-format-v3.rnc). */

#include <catch2/catch_test_macros.hpp>
#include "test_helpers.h"
#include "lib/assembler_1.h"
#include "lib/assembly.h"
#include "lib/disassembler_0.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/solution.h"
#include "lib/io/xmpuzzle_v3.h"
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
 * solution each; when `play` with what only version 3 keeps: the problems' play
 * and bevel and the measured play */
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
    if (play)
      pr->setRotationModel({ 0.0126, 0.0317 });
    pr->setResultId(r);
    pr->setShapeMaximum(a, 1);
    pr->setShapeMaximum(b, 1);
    pr->setAssembler(std::make_unique<assembler_1_c>(*pr, bttest::settings()));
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

std::string saveText(const puzzle_c & p, puzzleSaveFormat_e format = puzzleSaveFormat_e::Auto)
{
  std::ostringstream out;
  p.save(out, format);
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

/* replace every occurrence, of which there must be at least one */
void replaceAll(std::string & text, const std::string & from, const std::string & to)
{
  size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  for (; at != std::string::npos; at = text.find(from, at + to.size()))
    text.replace(at, from.size(), to);
}

/* a version 3 file, in the envelope or standalone, without solutions */
std::string v3File(const std::string & version, const std::string & generator, bool envelope = true)
{
  std::string body =
      "<puzzle version=\"" + version + "\">"
      "<meta>" + generator + "<comment>inner</comment></meta>"
      "<grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "</puzzle>";
  if (!envelope)
    return body;
  return "<?xml version=\"1.0\"?><puzzle version=\"2\"><gridType type=\"0\"/>"
         "<comment popup=\"\">outer</comment>" + body + "</puzzle>";
}

const char * const burrToolsGenerator =
    "<generator name=\"BurrTools\" version=\"0.8.0\"/>";

} // namespace

TEST_CASE("file version: a puzzle that v2 holds is saved as plain v2", "[fileversion]") {
  auto p = barPuzzle(false);
  const std::string text = saveText(*p);

  CHECK(text.find("<puzzle version=\"2\">") != std::string::npos);
  CHECK(text.find("rotation") == std::string::npos);
  CHECK(text.find("<puzzle version=\"3\"") == std::string::npos);
  CHECK(text.find(" play=") == std::string::npos);
  CHECK(text.find("<meta>") == std::string::npos);

  /* V2 format throws if the puzzle needs v3 */
  auto v3p = barPuzzle(true);
  CHECK_THROWS(saveText(*v3p, puzzleSaveFormat_e::V2));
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
    CHECK(n.find("requires BurrTools 1.0 or newer") != std::string::npos);
    CHECK(n.find(v3::releasesUrl) != std::string::npos);
    /* the puzzle's comment after the notice, without what FLTK interprets */
    CHECK(n.find("Do not save") < n.find("--- Puzzle description ---\nA 50 puzzle home"));

    CHECK(std::string(notice.next_sibling().name()) == "puzzle");
    CHECK_FALSE(outer.child("shapes"));
    CHECK_FALSE(outer.child("problems"));
  }

  SECTION("<puzzle> holds the puzzle and names its writer") {
    const pugi::xml_node bt = outer.child("puzzle");
    CHECK(std::string(bt.attribute("version").value()) == "3");
    CHECK_FALSE(bt.attribute("rotationPlay"));

    const pugi::xml_node meta = bt.first_child();
    CHECK(std::string(meta.name()) == "meta");
    const pugi::xml_node g = meta.child("generator");
    CHECK(std::string(g.attribute("name").value()) == "BurrTools");
    CHECK(std::string(g.attribute("version").value()) == burrToolsVersion());
    CHECK_FALSE(g.attribute("url"));

    const pugi::xml_node c = meta.child("comment");
    CHECK(std::string(c.attribute("popup").value()) == "true");
    CHECK(std::string(c.child_value()) == "A 50% puzzle @home");

    CHECK(std::string(bt.child("grid").attribute("type").value()) == "bricks");
    CHECK_FALSE(bt.child("physicalModel"));

    /* the model and the measured clearance on every problem */
    int problems = 0;
    for (pugi::xml_node pr : bt.child("problems").children("problem")) {
      problems++;
      const pugi::xml_node pm = pr.first_child();
      CHECK(std::string(pm.name()) == "physicalModel");
      CHECK(std::string(pm.attribute("play").value()) == "0.0126");
      CHECK(std::string(pm.attribute("bevel").value()) == "0.0317");
      const pugi::xml_node pl =
          pr.child("results").child("solutions").child("solution").child("clearance").child("play");
      CHECK(std::string(pl.attribute("upper").value()) == "0.0616");
      CHECK(std::string(pl.attribute("lower").value()) == "0.0348");
      CHECK(std::string(pl.attribute("atBevel").value()) == "0.032");
    }
    CHECK(problems == 2);
  }

  SECTION("loading reads <puzzle> and drops the envelope") {
    for (size_t threshold : { size_t(0), size_t(64) }) {
      INFO("chunk threshold " << threshold);
      auto back = loadText(text, threshold);
      CHECK(back->getComment() == "A 50% puzzle @home");
      CHECK(back->getCommentPopup());
      REQUIRE(back->getNumberOfProblems() == 2);
      REQUIRE(back->getProblem(1)->getRotationModel());
      CHECK(back->getProblem(1)->getRotationModel()->play == 0.0126);
      CHECK(back->getProblem(1)->getRotationModel()->chamfer == 0.0317);
      REQUIRE(back->getProblem(1)->getNumberOfSavedSolutions() == 1);
      REQUIRE(back->getProblem(1)->getSavedSolution(0)->getPlay());
      CHECK(back->getProblem(1)->getSavedSolution(0)->getPlay()->upper == 0.0616);

      /* saving again writes the same file: the notice is not taken in */
      CHECK(saveText(*back) == text);
    }
  }
}

TEST_CASE("file version: groups edited after solving do not stop a save as v3", "[fileversion]") {
  auto p = std::make_unique<puzzle_c>(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const gridType_c & gt = *p->getGridType();
  const unsigned int a = p->addShape(fromLayers(gt, {{"#"}}));
  const unsigned int r = p->addShape(fromLayers(gt, {{"###"}}));
  problem_c * pr = p->getProblem(p->addProblem());
  pr->setResultId(r);
  pr->setShapeMaximum(a, 3);
  pr->setShapeMinimum(a, 3);
  pr->setPartGroup(0, 1, 3);   // a place for every copy, so the disassembler may stop
  pr->setAssembler(std::make_unique<assembler_1_c>(*pr, bttest::settings()));

  /* a real disassembly, which stops at the two cubes of group 1 */
  auto as = std::make_unique<assembly_c>(&gt);
  for (int x = 0; x < 3; x++)
    as->addPlacement(0, x, 0, 0);
  disassembler_0_c disasm(*pr, bttest::settings());
  std::unique_ptr<separation_c> sep = disasm.disassemble(as.get());
  REQUIRE(sep);
  REQUIRE_FALSE(sep->getLeft());
  REQUIRE_FALSE(sep->getRemoved());
  pr->addSolution(as.release(), sep.release());
  pr->finishedSolving();
  /* only version 3 keeps this, so Auto picks it */
  pr->getSavedSolution(0)->setPlay({ 0.0616, 0.0348, 0.032 });

  SECTION("as solved") {}
  SECTION("ungrouped") { pr->setPartGroup(0, 1, 0); }
  SECTION("in one of two groups") { pr->setPartGroup(0, 1, 3); pr->setPartGroup(0, 2, 3); }

  const std::string text = saveText(*p);
  REQUIRE(text.find("<puzzle version=\"3\">") != std::string::npos);
  for (size_t threshold : { size_t(0), size_t(64) }) {
    INFO("chunk threshold " << threshold);
    const auto q = loadText(text, threshold);
    const problem_c * qr = q->getProblem(0);
    CHECK(qr->getNumberOfPartGroups(0) == pr->getNumberOfPartGroups(0));
    REQUIRE(qr->getNumberOfSavedSolutions() == 1);
    const separation_c * d = qr->getSavedSolution(0)->getDisassembly();
    REQUIRE(d);
    CHECK_FALSE(d->getLeft());
    CHECK_FALSE(d->getRemoved());
    CHECK(saveText(*q) == text);
  }
}

TEST_CASE("file version: a standalone <puzzle> loads like one in the envelope", "[fileversion]") {
  auto p = barPuzzle(true, "standalone");
  const std::string text = saveText(*p);
  const size_t from = text.find("<puzzle version=\"3\"");
  const size_t to = text.find("</puzzle>") + std::string("</puzzle>").size();
  REQUIRE(from != std::string::npos);
  const std::string standalone = text.substr(from, to - from);

  for (size_t threshold : { size_t(0), size_t(64) }) {
    INFO("chunk threshold " << threshold);
    auto back = loadText(standalone, threshold);
    CHECK(back->getComment() == "standalone");
    CHECK(saveText(*back) == text);
  }
}

TEST_CASE("file version: the physical model in v3", "[fileversion]") {
  const std::string text = saveText(*barPuzzle(true));

  SECTION("absent is refused: there is no default") {
    std::string edited = text;
    replaceAll(edited, "<physicalModel play=\"0.0126\" bevel=\"0.0317\" />", "");
    CHECK(loadError(edited).find("<physicalModel> is missing") != std::string::npos);
  }

  SECTION("play and bevel must both be given and valid") {
    std::string missingBevel = text;
    replaceAll(missingBevel, " bevel=\"0.0317\"", "");
    CHECK_FALSE(loadError(missingBevel).empty());

    std::string zeroPlay = text;
    replaceAll(zeroPlay, "play=\"0.0126\"", "play=\"0\"");
    CHECK_FALSE(loadError(zeroPlay).empty());
  }

  SECTION("<puzzle rotationPlay> is rejected") {
    std::string edited = text;
    replaceOnce(edited, "<puzzle version=\"3\">",
                "<puzzle version=\"3\" rotationPlay=\"0.5\" rotationBevel=\"0.1\">");
    CHECK_FALSE(loadError(edited).empty());
  }
}

TEST_CASE("file version: another version of <puzzle> is refused naming its writer", "[fileversion]") {
  SECTION("version 3 loads, in the envelope and standalone") {
    CHECK(loadText(v3File("3", burrToolsGenerator))->getComment() == "inner");
    CHECK(loadText(v3File("3", burrToolsGenerator, false))->getComment() == "inner");
  }

  SECTION("a newer version names the program and links to the release page") {
    const std::string e = versionError(v3File("4",
        "<generator name=\"BurrTools\" version=\"1.2.0\"/>"));
    /* for users, as it is: no technical prefix */
    CHECK(e == "This puzzle file was created by BurrTools 1.2.0 in file format version 4, "
               "which this version of BurrTools cannot read. Please download a newer version from:\n"
               "https://github.com/burr-tools/burr-tools/releases/");
  }

  SECTION("a link in the file is never shown") {
    for (const std::string & url : { std::string("https://evil.example/setup.exe"), std::string("file:///etc/passwd"),
                                     std::string("https://github.com/burr-tools/burr-tools/evil") }) {
      INFO(url);
      const std::string e = versionError(v3File("4",
          "<generator name=\"X\" url=\"" + url + "\"/>"));
      CHECK(e == "This puzzle file was created by X in file format version 4, "
                 "which this version of BurrTools cannot read. Please download a newer version from:\n"
                 "https://github.com/burr-tools/burr-tools/releases/");
    }
  }

  SECTION("a name that cannot be shown is left out") {
    const std::string tooLong(100, 'x');
    for (const std::string & name : { tooLong, std::string("Burr&#10;Tools"), std::string("Burr&#13;Tools") }) {
      INFO("'" << name << "'");
      const std::string e = versionError(v3File("4", "<generator name=\"" + name + "\"/>"));
      CHECK(e.find("This puzzle file was created in file format version 4, "
                   "which this version of BurrTools cannot read.") == 0);
    }
  }

  SECTION("without a generator, and with versions that are not 3") {
    for (const char * v : { "4", "2", "03", "3.0", "" }) {
      INFO("'" << v << "'");
      const std::string e = versionError(v3File(v, ""));
      CHECK(e.find(std::string("This puzzle file was created in file format version ") + v +
                   ", which this version of BurrTools cannot read.") == 0);
      CHECK(e.find(v3::releasesUrl) != std::string::npos);
    }
  }

  SECTION("the bare <puzzle version=\"3\"> is refused with the release page") {
    const std::string e = loadError(
        "<puzzle version=\"3\"><gridType type=\"0\"/><shapes/><problems/></puzzle>");
    CHECK(e.find("format version 3") != std::string::npos);
    CHECK(e.find(v3::releasesUrl) != std::string::npos);
  }
}

TEST_CASE("file version: the streaming load ignores the envelope's grid", "[fileversion][chunked]") {
  /* a triangle grid inside, so taking the envelope's cube grid for the
   * solutions would not match */
  const std::string text =
      "<?xml version=\"1.0\"?>\n"
      "<puzzle version=\"2\"><gridType type=\"0\"/><comment popup=\"\">upgrade</comment>\n"
      "<puzzle version=\"3\"><meta><comment>inner</comment></meta>\n"
      " <grid type=\"triangular-prism\"/>\n"
      " <shapes>\n"
      "  <shape id=\"s0\"><cell position=\"0 0 0\"/><cell position=\"1 0 0\"/></shape>\n"
      "  <shape id=\"s1\"><cell position=\"0 0 0\"/></shape>\n"
      " </shapes>\n"
      " <problems>\n"
      "  <problem id=\"prob1\" type=\"take-apart\" name=\"p1\">\n"
      "   <assembled shape=\"s0\"/>\n"
      "   <parts><part id=\"p1\" shape=\"s1\" count=\"2\"/></parts>\n"
      "   <results>\n"
      "    <solveStatus state=\"solved\" assemblies=\"2\" solutions=\"2\" elapsedSeconds=\"0\"/>\n"
      "    <solutions>\n"
      "     <solution assemblySeq=\"1\" solutionSeq=\"1\">\n"
      "      <assembly><piece id=\"p1.1\" part=\"p1\" rot=\"id\" shift=\"0 0 0\"/><piece id=\"p1.2\" part=\"p1\" rot=\"id\" shift=\"1 0 0\"/></assembly>\n"
      "     </solution>\n"
      "     <solution assemblySeq=\"2\" solutionSeq=\"2\">\n"
      "      <assembly><piece id=\"p1.1\" part=\"p1\" rot=\"id\" shift=\"1 0 0\"/><piece id=\"p1.2\" part=\"p1\" rot=\"id\" shift=\"0 0 0\"/></assembly>\n"
      "     </solution>\n"
      "    </solutions>\n"
      "   </results>\n"
      "  </problem>\n"
      " </problems>\n"
      "</puzzle></puzzle>\n";

  auto full = loadText(text, 0);
  auto chunked = loadText(text, 64);
  CHECK(chunked->getGridType()->getType() == gridType_c::GT_TRIANGULAR_PRISM);
  CHECK(chunked->getComment() == "inner");
  REQUIRE(chunked->getProblem(0)->getNumberOfSavedSolutions() == 2);
  CHECK(saveText(*chunked) == saveText(*full));
}

TEST_CASE("file version: the streaming load refuses another version before reading solutions",
          "[fileversion][chunked]") {
  /* solutions this version cannot read: were they parsed, loading would
   * fail with a parse error instead of the refusal naming the writer */
  const std::string body =
      "<puzzle version=\"4\">"
      "<meta><generator name=\"BurrTools\" version=\"1.2.0\"/></meta>"
      "<grid type=\"bricks\"/>"
      "<shapes><shape id=\"s1\"><cell position=\"0 0 0\"/></shape></shapes>"
      "<problems><problem id=\"prob1\" type=\"take-apart\"><physicalModel play=\"0.002\" bevel=\"0.03\"/><assembled shape=\"s1\"/>"
      "<parts><part id=\"p1\" shape=\"s1\" count=\"1\"/></parts>"
      "<results version=\"4\"><solutions>"
      "<solution><assembly><future/></assembly></solution>"
      "<solution><assembly><future/></assembly></solution>"
      "</solutions></results></problem></problems></puzzle>";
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
        CHECK(std::string(e.what()).find("created by BurrTools 1.2.0 in file format version 4") != std::string::npos);
      }
    }
  }
}

TEST_CASE("file version: the envelope repeats a sanitized copy of the comment", "[fileversion]") {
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
  CHECK(noticeOf("50% @home") == "50 home");

  /* multi-line and long comments are repeated in full, preserving UTF-8 */
  const std::string longComment = std::string(600, 'a') + "\xc3\xb6\xc3\xb6";
  CHECK(noticeOf(longComment) == longComment);

  std::string lines;
  for (int i = 0; i < 12; i++)
    lines += "line " + std::to_string(i) + "\n";
  CHECK(noticeOf(lines) == lines);

  /* the puzzle keeps its whole original comment */
  const std::string rich = std::string(600, 'a') + " 50% @home";
  auto back = loadText(saveText(*barPuzzle(true, rich)));
  CHECK(back->getComment() == rich);
}

TEST_CASE("file version: a file that does not load says when a newer BurrTools wrote it", "[fileversion][chunked]") {
  const std::string newer = "<generator name=\"BurrTools\" version=\"999.0.0-5-gabcdef0\"/>";
  auto loadError = [](const std::string & text, size_t threshold) -> std::string {
    std::istringstream in(text);
    try {
      puzzle_c::load(in, threshold);
    }
    catch (const newerFormatException_c &) {
      return "refused as another version";
    }
    catch (const xmlParserException_c & e) {
      return e.what();
    }
    return "";
  };

  for (bool envelope : { true, false })
    for (size_t threshold : { size_t(0), size_t(64) }) {
      INFO((envelope ? "envelope" : "standalone") << ", chunk threshold " << threshold);

      /* a file that loads: no notice */
      CHECK(loadError(v3File("3", newer, envelope), threshold) == "");

      /* invalid: an attribute this version does not know. And valid, but
       * more than this version handles */
      std::string invalid = v3File("3", newer, envelope), tooMuch = invalid;
      replaceOnce(invalid, "<shape id=\"s1\">", "<shape id=\"s1\" glow=\"1\">");
      std::string colours = "<colors>";
      for (int i = 1; i <= 64; i++)
        colours += "<color id=\"c" + std::to_string(i) + "\" rgb=\"#102030\"/>";
      replaceOnce(tooMuch, "<shapes>", colours + "</colors><shapes>");
      for (const auto & [text, says] : { std::pair{ invalid, "glow" }, { tooMuch, "63 colours" } }) {
        INFO(says);
        const std::string error = loadError(text, threshold);
        CHECK(error.find(says) != std::string::npos);
        CHECK(error.find("written by BurrTools 999.0.0-5-gabcdef0, which is newer than this version") != std::string::npos);
        CHECK(error.find(v3::releasesUrl) != std::string::npos);

        /* by no newer BurrTools, or not saying: just the error */
        for (const char * other : { "<generator name=\"BurrTools\" version=\"0.1.0\"/>",
                                    "<generator name=\"BurrTools\"/>",
                                    "<generator name=\"Other\" version=\"999.0.0\"/>",
                                    "<generator name=\"BurrTools\" version=\"999.0.0 http://x.example\"/>" }) {
          INFO(other);
          std::string plain = text;
          replaceOnce(plain, newer, other);
          const std::string e = loadError(plain, threshold);
          CHECK(e.find(says) != std::string::npos);
          CHECK(e.find("written by") == std::string::npos);
        }
      }
    }
}

TEST_CASE("file version: which writers are newer", "[fileversion]") {
  auto hint = [](const std::string & writer, const std::string & installed) {
    return !v3::newerWriterHint(v3File("3", "<generator name=\"BurrTools\" version=\"" + writer + "\"/>"), installed).empty();
  };
  CHECK(hint("0.10.0", "0.9.0"));
  CHECK(hint("0.9.1", "0.9.0-12-gabcdef0"));
  CHECK_FALSE(hint("0.9.0", "0.9.0"));
  CHECK_FALSE(hint("0.9.0", "0.10.0"));
  /* development builds: only the release they come after counts */
  CHECK_FALSE(hint("0.9.0-300-gabcdef0", "0.9.0-12-gabcdef0"));
  CHECK_FALSE(hint("1.0.0", "0.8.0-unknown"));
  CHECK(v3::newerWriterHint("<puzzle version=\"3\"><meta><generator name=\"BurrTools\"", "0.9.0").empty());
  CHECK(v3::newerWriterHint("", "0.9.0").empty());
}
