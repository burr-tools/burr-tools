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
#include "puzzle.h"

#include "disassembly.h"
#include "problem.h"
#include "rotationtables.h"
#include "solution.h"
#include "voxel.h"
#include "converter.h"
#include "gridtype.h"

#include "../tools/xml.h"
#include "../tools/gzstream.h"
#include "../tools/releaseversion.h"

#include "version.h"

#include <pugixml.hpp>
#include <cctype>
#include <cstring>
#include <string_view>
#include <vector>
#include <stdio.h>
#include <algorithm>
#include <stdexcept>

/** \page xmpuzzleFormat The xmpuzzle format
 *
 * I will try to explain some of the features of the xmpuzzle file format. But please keep
 * in mind that this will only be a starting point and if you need more details please look
 * at the code.
 *
 * The xmpuzzle format is an xml file containing all information regarding a puzzle. It is recursively
 * structured just like the different components are structured in the library. I will try to explain the
 * components bottom up instead of top down.
 *
 * Let's start with one of the base structures of the library: the voxel space. Voxel spaces are
 * stored in voxel nodes. Those nodes need to contain x, y and z attributed with the size in the corresponding
 * direction, also always available must be the type attribute, which currently has no meaning and is always 0.
 * It is intended for future different ways to save a voxel space, and will probably never be used.
 *
 * Optional attributes are the weight and the name.
 *
 * The content of the voxel space node is the description of what the voxel space looks like. There must be
 * content for each voxel in the space, so no shortcuts are possible. There are mainly 3 characters: "_" for
 * empty voxels, "+" for variable voxels and "#" for fixed voxels. The filled voxels may additionally
 * have a colour appended. This colour information is simply put behind the voxel information, so #1 stands for a
 * voxel with colour 1. The colour is saved in decimal form.
 *
 * The gridtype is a basic class in the library and saved simply by adding a gridtype node with an attribute type.
 * The type is a number corresponding with the grid.
 *
 * Assemblies are saved by simply listing the positions of all involved pieces. These positions are made up of
 * the orientation and the place, where the hotspot of that piece is inside the solution. If a piece is not used
 * within an assembly a single x is used to show that fact.
 *
 * Orientations in this class are gridtype dependent and simply numbers, where 0 means original orientation and all
 * other numbers some transformation. The transformation matrixes for the orientations are defined in the tabs_x
 * subdirectories.
 *
 * The assembly itself is now a node with a text content and that text content contains the list of number.
 *
 * The disassembly is saved as a recursive structure of nodes. Each instance contains a list of states that describe how
 * to separate the current puzzle into 2 parts. Then the same structure follows to explain how those 2 parts can be
 * disassembled.
 *
 * The first thing is a list of pieces involved in the current disassembly instruction. That list is normally
 * the complete list of pieces for the root separation instruction but contains subsets of those for the
 * sub structures.
 *
 * The list first contains a number of pieces followed by the pieces as a text with numbers
 *
 * Now come the states. Each state contains the positions that all the pieces have at a certain
 * step. The states do contain 3 subnodes with the x, y and z coordinates of all pieces
 *
 * At last 2 nodes follow with the sub-separation instructions
 *
 * Ok, I think that that explains the main complicated structures of the file. The rest is simple xml stuff
 * with absolutely no magic. If you don't understand some of it have a look at the source. Normally is is quite
 * simple to find out where the information is loaded as all sub information is placed on the same level. So
 * for example bitmap node is within the problem node, so have a look in the problem loader, find the bitmap case
 * and then you find the subclass or code that loads that part.
 *
 */

puzzle_c::puzzle_c(const puzzle_c * orig)
  : gt(std::make_unique<gridType_c>(*orig->gt)),
    rotationModel(orig->rotationModel),
    comment(orig->comment),
    commentPopup(orig->commentPopup) {

  for (unsigned int i = 0; i < orig->shapes.size(); i++)
    shapes.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(orig->shapes[i].get())));

  for (unsigned int i = 0; i < orig->problems.size(); i++)
    problems.push_back(std::make_unique<problem_c>(orig->problems[i].get(), *this));

  for (unsigned int i = 0; i < orig->colors.size(); i++)
    colors.push_back(orig->colors[i]);
}

puzzle_c::~puzzle_c(void) = default;

puzzle_c::puzzle_c(gridType_c * g) : gt(g), commentPopup(false) { }
puzzle_c::puzzle_c(std::unique_ptr<gridType_c> g) : gt(std::move(g)), commentPopup(false) { }

unsigned int puzzle_c::addColor(unsigned char r, unsigned char g, unsigned char b) {
  bt_assert(colors.size() < 63);  // only 63 colours are allowed, colour 0 is special
  colors.push_back(r | (uint32_t)g << 8 | (uint32_t)b << 16);
  return colors.size()-1;
}

void puzzle_c::removeColor(unsigned int col) {

  /* col is a colour id, not an index into `colors`: id 0 is the neutral
     colour that every shape starts out with and that placement constraints
     ignore, so the ids of the entries in `colors` run from 1 upwards and
     the erase below converts with col-1. An id of 0 names no entry and must
     be rejected here -- `col <= colors.size()` alone let it through, and
     `colors.begin() + (col - 1)` then wrapped the unsigned subtraction into
     a wild offset. */
  bt_assert(col >= 1 && col <= colors.size());

  // go through all shapes and remove the deleted colour
  for (unsigned int i = 0; i < shapes.size(); i++)
    for (unsigned int p = 0; p < shapes[i]->getXYZ(); p++)
      if (shapes[i]->getState(p) != voxel_c::VX_EMPTY) {
        if (shapes[i]->getColor(p) == col)
          shapes[i]->setColor(p, 0);
        else if (shapes[i]->getColor(p) > col)
          shapes[i]->setColor(p, shapes[i]->getColor(p)-1);
      }

  // remove colour constraint rules that include this colour
  for (unsigned int i = 0; i < problems.size(); i++) {
    for (unsigned int c = 0; c <= colors.size(); c++) {
      problems[i]->disallowPlacement(col, c);
      problems[i]->disallowPlacement(c, col);
    }

    /* we need to decrease the colours with numbers > col */
    for (unsigned int c1 = col+1; c1 <= colors.size(); c1++)
      for (unsigned int c2 = 0;  c2 <= colors.size(); c2++)
        if (problems[i]->placementAllowed(c1, c2)) {
          problems[i]->disallowPlacement(c1, c2);
          problems[i]->allowPlacement(c1-1, c2);
        }

    for (unsigned int c1 = col+1; c1 <= colors.size(); c1++)
      for (unsigned int c2 = 0;  c2 <= colors.size(); c2++)
        if (problems[i]->placementAllowed(c2, c1)) {
          problems[i]->disallowPlacement(c2, c1);
          problems[i]->allowPlacement(c2, c1-1);
        }
  }

  colors.erase(colors.begin() + (col - 1));
}

void puzzle_c::adoptShapes(std::vector<std::unique_ptr<voxel_c>> newShapes) {
  shapes = std::move(newShapes);
}

void puzzle_c::adoptColors(std::vector<uint32_t> newColors) {
  colors = std::move(newColors);
}

void puzzle_c::changeColor(unsigned int idx, unsigned char r, unsigned char g, unsigned char b) {

  bt_assert(idx < colors.size());

  colors[idx] = r | (uint32_t)g << 8 | (uint32_t)b << 16;
}

void puzzle_c::getColor(unsigned int idx, unsigned char * r, unsigned char * g, unsigned char * b) const {

  bt_assert(idx < colors.size());

  *r = (colors[idx] >>  0) & 0xFF;
  *g = (colors[idx] >>  8) & 0xFF;
  *b = (colors[idx] >> 16) & 0xFF;
}

namespace {

bool hasRotationData(const separation_c * s)
{
  if (!s)
    return false;
  for (unsigned int i = 0; i <= s->getMoves(); i++)
    if (s->getState(i)->hasTrans() || s->getState(i)->getRotation())
      return true;
  return hasRotationData(s->getLeft()) || hasRotationData(s->getRemoved());
}

bool hasRotationData(const problem_c & pr)
{
  for (unsigned int i = 0; i < pr.getNumberOfSavedSolutions(); i++)
  {
    const solution_c * s = pr.getSavedSolution(i);
    if (s->getPlay() || hasRotationData(s->getDisassembly()))
      return true;
  }
  return false;
}

}

bool puzzle_c::needsV3(void) const
{
  for (const auto & pr : problems)
    if (hasRotationData(*pr))
      return true;
  return false;
}

namespace {

/* the comment of the v2 envelope, which BurrTools 0.8 and older show on
 * opening the file: it holds no puzzle for them. The start of the puzzle's
 * own comment follows, so that the puzzle can be told, without the
 * characters FLTK's message box would interpret; cut short, as that box
 * does not scroll */
std::string envelopeNotice(const std::string & comment)
{
  constexpr size_t maxChars = 500;
  constexpr int maxLines = 10;

  std::string s =
      "This puzzle requires BurrTools 0.9 or newer and cannot be opened in this version.\n"
      "Please download the latest version from:\n";
  s += btversion::RELEASES_PAGE;
  s += "\n\n"
       "Do not save this file in this older version of BurrTools, or the puzzle data will be lost.\n"
       "(You can copy the link via Edit Comment.)";
  if (!comment.empty())
  {
    s += "\n\n--- Puzzle description ---\n";
    std::string c;
    int lines = 1;
    bool cut = false;
    for (char ch : comment)
    {
      if (ch == '@' || ch == '%')
        continue;
      if (c.size() >= maxChars || (ch == '\n' && lines == maxLines))
      {
        cut = true;
        break;
      }
      if (ch == '\n')
        lines++;
      c += ch;
    }
    /* not in the middle of a UTF-8 sequence */
    while (cut && !c.empty() && (static_cast<unsigned char>(c.back()) & 0xC0) == 0x80)
      c.pop_back();
    if (cut && !c.empty() && (static_cast<unsigned char>(c.back()) & 0xC0) == 0xC0)
      c.pop_back();
    s += c;
    if (cut)
      s += " ...";
  }
  return s;
}

}

void puzzle_c::save(xmlWriter_c & xml) const
{
  /* version 3 only for what BurrTools 0.8 cannot keep: it would skip <dt>
   * and <rotation> and keep disassemblies it cannot play, and drop the
   * measured clearance. Version 3 goes into the v2 envelope, which 0.8
   * reads as an empty puzzle whose comment tells to upgrade; it skips
   * <burrtools>. The model alone is safe to skip (0.8 ignores attributes
   * it does not know), so it goes into a version 2 file as well */
  const bool v3 = needsV3();

  xml.newTag("puzzle");
  xml.newAttrib("version", "2");
  if (v3)
  {
    xml.newTag("gridType");
    xml.newAttrib("type", 0);
    xml.endTag("gridType");

    xml.newTag("comment");
    xml.newAttrib("popup", "");
    xml.addContent(envelopeNotice(comment));
    xml.endTag("comment");

    xml.newTag("burrtools");
    xml.newAttrib("version", "3");

    xml.newTag("meta");
    xml.newTag("generator");
    xml.newAttrib("name", "BurrTools");
    xml.newAttrib("version", burrToolsVersion());
    xml.newAttrib("url", btversion::RELEASES_PAGE);
    xml.endTag("generator");
    xml.endTag("meta");
  }
  else if (rotationModel)
  {
    xml.newAttrib("rotationPlay", xmlDouble(rotationModel->play));
    xml.newAttrib("rotationBevel", xmlDouble(rotationModel->chamfer));
  }

  gt->save(xml);

  xml.newTag("colors");
  for (unsigned int i = 0; i < colors.size(); i++)
  {
    xml.newTag("color");

    xml.newAttrib("red",   (colors[i] >>  0) & 0xFF);
    xml.newAttrib("green", (colors[i] >>  8) & 0xFF);
    xml.newAttrib("blue",  (colors[i] >> 16) & 0xFF);

    xml.endTag("color");
  }
  xml.endTag("colors");

  xml.newTag("shapes");
  for (unsigned int i = 0; i < shapes.size(); i++)
    shapes[i]->save(xml);
  xml.endTag("shapes");

  /* in version 3 the play and bevel belong to each problem; the puzzle has
   * one model for now, so every problem gets it */
  const rotationGeometry::model_t * model = v3 && rotationModel ? &*rotationModel : nullptr;
  xml.newTag("problems");
  for (unsigned int i = 0; i < problems.size(); i++)
    problems[i]->save(xml, model);
  xml.endTag("problems");

  xml.newTag("comment");
  if (comment.length())
  {
    if (commentPopup)
      xml.newAttrib("popup", "");
    xml.addContent(comment);
  }
  xml.endTag("comment");

  if (v3)
    xml.endTag("burrtools");
  xml.endTag("puzzle");
}

namespace {

std::unique_ptr<puzzle_c> convertCutCubeIfRequested(std::unique_ptr<puzzle_c> p, cutCubeGrids_e cut)
{
  const gridType_c::gridType type = p->getGridType()->getType();
  /* triangular prisms always (the native prism grid is going, C3), rhombic
   * and tetra-octa unless the native grids are asked for */
  const bool convert =
      (type == gridType_c::GT_TRIANGULAR_PRISM && cut != cutCubeGrids_e::nativeAll) ||
      (cut == cutCubeGrids_e::ng && (type == gridType_c::GT_RHOMBIC || type == gridType_c::GT_TETRA_OCTA));
  if (convert)
  {
    try
    {
      p.reset(convertToDescribed(p.get()));
    }
    catch (const std::exception & e)
    {
      throw xmlParserException_c(std::string("converting the puzzle to its grid: ") + e.what());
    }
    bt_assert(p);
  }
  return p;
}

/* Find the index just past the XML markup construct starting at buf[lt] == '<'
 * (comment, CDATA, PI, declaration, or tag with quote-aware '>' scanning).
 * Returns std::string::npos if more bytes are needed from the stream. */
size_t findMarkupEnd(const std::string & buf, size_t lt, bool eof)
{
  if (!eof && buf.size() - lt < 9)
    return std::string::npos;
  if (buf.compare(lt, 4, "<!--") == 0)
  {
    const size_t end = buf.find("-->", lt + 4);
    return end == std::string::npos ? std::string::npos : end + 3;
  }
  if (buf.compare(lt, 9, "<![CDATA[") == 0)
  {
    const size_t end = buf.find("]]>", lt + 9);
    return end == std::string::npos ? std::string::npos : end + 3;
  }
  if (buf.compare(lt, 2, "<?") == 0)
  {
    const size_t end = buf.find("?>", lt + 2);
    return end == std::string::npos ? std::string::npos : end + 2;
  }
  char quote = 0;
  for (size_t p = lt + 1; p < buf.size(); ++p)
  {
    const char c = buf[p];
    if (quote)
    {
      if (c == quote)
        quote = 0;
    }
    else if (c == '"' || c == '\'')
    {
      quote = c;
    }
    else if (c == '>')
    {
      return p + 1;
    }
  }
  return std::string::npos;
}

/* Extract the element name from a complete markup slice `<...>`.
 * Returns empty for comments, CDATA, PIs, declarations, or malformed close tags. */
std::string_view parseTagName(std::string_view tag, bool & isClose, bool & isSelfClose)
{
  isClose = false;
  isSelfClose = false;
  if (tag.size() < 3 || tag[1] == '!' || tag[1] == '?')
    return {};
  isClose = (tag[1] == '/');
  isSelfClose = (!isClose && tag[tag.size() - 2] == '/');
  const size_t start = isClose ? 2 : 1;
  size_t p = start;
  while (p < tag.size() - 1 && tag[p] != '/' && !std::isspace(static_cast<unsigned char>(tag[p])))
    ++p;
  if (isClose)
  {
    for (size_t q = p; q < tag.size() - 1; ++q)
      if (!std::isspace(static_cast<unsigned char>(tag[q])))
        return {};
  }
  return tag.substr(start, p - start);
}

/* The value of attribute `attr` in a complete start tag `<name a="v" ...>`,
 * as written (entities are not expanded); none when it has no such
 * attribute. */
std::optional<std::string_view> tagAttribute(std::string_view tag, std::string_view attr)
{
  size_t p = 1;
  while (p < tag.size() && tag[p] != '/' && tag[p] != '>' && !std::isspace(static_cast<unsigned char>(tag[p])))
    ++p;
  for (;;)
  {
    while (p < tag.size() && std::isspace(static_cast<unsigned char>(tag[p])))
      ++p;
    const size_t nameStart = p;
    while (p < tag.size() && tag[p] != '=' && tag[p] != '/' && tag[p] != '>' &&
           !std::isspace(static_cast<unsigned char>(tag[p])))
      ++p;
    if (p == nameStart)
      return std::nullopt;
    const std::string_view name = tag.substr(nameStart, p - nameStart);
    while (p < tag.size() && std::isspace(static_cast<unsigned char>(tag[p])))
      ++p;
    if (p >= tag.size() || tag[p] != '=')
      return std::nullopt;
    ++p;
    while (p < tag.size() && std::isspace(static_cast<unsigned char>(tag[p])))
      ++p;
    if (p >= tag.size() || (tag[p] != '"' && tag[p] != '\''))
      return std::nullopt;
    const char quote = tag[p++];
    const size_t valueEnd = tag.find(quote, p);
    if (valueEnd == std::string_view::npos)
      return std::nullopt;
    if (name == attr)
      return tag.substr(p, valueEnd - p);
    p = valueEnd + 1;
  }
}

/* Extract the piece count (sum of unsigned short max counts, matching
 * problem_c) from the current <problem>'s <shapes>...</shapes> block.
 * Returns false if no complete <shapes> block precedes <solutions> or if
 * attributes are invalid (letting problem_c report the error normally). */
bool extractProblemPiecesFromShapes(const std::string & shapesXml, unsigned int * outPieces)
{
  if (shapesXml.empty())
    return false;
  std::string copy = shapesXml;
  pugi::xml_document doc;
  try
  {
    xmlLoadBufferInplace(copy.data(), copy.size(), doc, false);
  }
  catch (const xmlParserException_c &)
  {
    return false;
  }

  unsigned int pieces = 0;
  for (pugi::xml_node sh = doc.document_element().first_child(); sh; sh = sh.next_sibling())
  {
    if (sh.type() != pugi::node_element || std::strcmp(sh.name(), "shape") != 0)
      continue;
    unsigned short min = 1, max = 1;
    const char * cnt = sh.attribute("count").value();
    if (cnt[0])
    {
      min = max = static_cast<unsigned short>(atoi(cnt));
    }
    else if (sh.attribute("min").value()[0] && sh.attribute("max").value()[0])
    {
      min = static_cast<unsigned short>(atoi(sh.attribute("min").value()));
      max = static_cast<unsigned short>(atoi(sh.attribute("max").value()));
      if (min > max)
        return false;
    }
    (void)min;
    pieces += max;
  }
  *outPieces = pieces;
  return true;
}

void parseSolutionsChunk(std::string & chunk,
                         pugi::xml_document & chunkDoc,
                         unsigned int pieces,
                         const gridType_c * gt,
                         std::vector<std::unique_ptr<solution_c>> & out)
{
  if (chunk.empty())
    return;
  xmlLoadBufferInplace(chunk.data(), chunk.size(), chunkDoc, true);
  for (pugi::xml_node s = chunkDoc.first_child(); s; s = s.next_sibling())
  {
    if (s.type() == pugi::node_element && std::strcmp(s.name(), "solution") == 0)
      out.push_back(std::make_unique<solution_c>(s, pieces, gt));
  }
}

} // namespace

std::unique_ptr<puzzle_c> puzzle_c::load(std::istream & in, cutCubeGrids_e cut)
{
  constexpr size_t kDefaultChunkThreshold = 2 * 1024 * 1024; // 2 MiB
  return load(in, kDefaultChunkThreshold, cut);
}

std::unique_ptr<puzzle_c> puzzle_c::load(std::istream & in, size_t chunkThreshold, cutCubeGrids_e cut)
{
  // Fast path: read up to chunkThreshold; if the whole stream fits, parse
  // directly in-place with zero scanning overhead.
  std::vector<char> initial;
  char ioBuf[65536];
  while (in)
  {
    const size_t toRead = (chunkThreshold > 0 && initial.size() < chunkThreshold)
                              ? std::min(sizeof(ioBuf), chunkThreshold - initial.size())
                              : sizeof(ioBuf);
    in.read(ioBuf, static_cast<std::streamsize>(toRead));
    const std::streamsize n = in.gcount();
    if (n > 0)
      initial.insert(initial.end(), ioBuf, ioBuf + n);
    if (chunkThreshold > 0 && initial.size() >= chunkThreshold)
      break;
  }
  if (in.bad())
    throw xmlParserException_c("stream read error");

  if (chunkThreshold == 0 || in.eof())
  {
    pugi::xml_document doc;
    xmlLoadBufferInplace(initial.data(), initial.size(), doc, false);
    return convertCutCubeIfRequested(std::make_unique<puzzle_c>(doc.document_element()), cut);
  }

  // Streaming-chunked path for large files: keep non-<solutions> XML in
  // `skeleton` and parse <solution> elements in ~1 MiB chunks using a single
  // reused pugixml document. Preloaded batches are passed out-of-band keyed
  // by (problemOrdinal, solutionsBlockOrdinal) with no in-band XML markers.
  const size_t targetChunk = std::min(std::max(chunkThreshold, size_t(256)), size_t(1024 * 1024));

  std::string pending(initial.data(), initial.size());
  initial.clear();
  initial.shrink_to_fit();

  std::string skeleton;
  std::string solChunk;
  solChunk.reserve(targetChunk + 65536);

  std::unique_ptr<gridType_c> preloadedGt;
  bool seenGridType = false;
  bool capturingGridType = false;
  std::string gridTypeXml;
  auto parseGridType = [&]() {
    seenGridType = true;
    try
    {
      pugi::xml_document gtDoc;
      xmlLoadBufferInplace(gridTypeXml.data(), gridTypeXml.size(), gtDoc, false);
      preloadedGt = std::make_unique<gridType_c>(gtDoc.document_element());
    }
    catch (const xmlParserException_c &)
    {
      preloadedGt.reset();
    }
    gridTypeXml.clear();
  };

  preloadedSolutions_t preloadedSolutions;
  pugi::xml_document chunkDoc;

  // Element depth outside comments/CDATA/PI: 0 = outside the root, 1 = child
  // of the root. The puzzle's own elements (<gridType>, <problems>, ...) are
  // at bodyDepth: children of <puzzle> or of a standalone <burrtools>, or,
  // in the v2 envelope, of the <burrtools> in <puzzle>.
  size_t depth = 0;
  size_t bodyDepth = 1;
  bool rootIsPuzzle = false;
  // A <burrtools> of a version this BurrTools does not read: only its <meta>
  // is kept, for the refusal to name the writer; nothing of it is parsed.
  bool otherVersion = false;
  bool truncated = false;
  bool inProblems = false;
  bool inProblem = false;
  size_t nextProblemIdx = 0;
  size_t curProblemIdx = 0;
  size_t curSolutionsBlockIdx = 0;
  bool inProblemShapes = false;
  std::string curProblemShapesXml;

  bool inSolutions = false;
  std::pair<size_t, size_t> curSolKey{0, 0};
  unsigned int curPieces = 0;
  bool needMore = false;
  bool eof = false;

  while (true)
  {
    if (!eof && (needMore || pending.size() < 65536))
    {
      in.read(ioBuf, sizeof(ioBuf));
      const std::streamsize n = in.gcount();
      if (n > 0)
        pending.append(ioBuf, static_cast<size_t>(n));
      if (in.bad())
        throw xmlParserException_c("stream read error");
      if (n == 0 || in.eof())
        eof = true;
    }

    size_t i = 0;
    size_t lastSolEnd = std::string::npos;
    needMore = false;
    bool switchedMode = false;

    while (i < pending.size())
    {
      const size_t lt = pending.find('<', i);
      const size_t textEnd = (lt == std::string::npos) ? pending.size() : lt;
      if (!inSolutions && textEnd > i)
      {
        if (capturingGridType)
          gridTypeXml.append(pending, i, textEnd - i);
        if (inProblemShapes)
          curProblemShapesXml.append(pending, i, textEnd - i);
      }
      if (lt == std::string::npos)
      {
        i = pending.size();
        break;
      }

      const size_t end = findMarkupEnd(pending, lt, eof);
      if (end == std::string::npos)
      {
        if (eof)
        {
          if (inSolutions)
            throw xmlParserException_c("unterminated markup in <solutions>");
          if (capturingGridType)
            gridTypeXml.append(pending, lt, pending.size() - lt);
          if (inProblemShapes)
            curProblemShapesXml.append(pending, lt, pending.size() - lt);
          i = pending.size();
          break;
        }
        i = lt;
        needMore = true;
        break;
      }

      const std::string_view tag = std::string_view(pending).substr(lt, end - lt);
      bool isClose = false, isSelfClose = false;
      const std::string_view name = parseTagName(tag, isClose, isSelfClose);

      if (inSolutions)
      {
        if (isClose && name == "solutions")
        {
          solChunk.append(pending, 0, lt);
          parseSolutionsChunk(solChunk, chunkDoc, curPieces, preloadedGt.get(),
                              preloadedSolutions[curSolKey]);
          solChunk.clear();
          pending.erase(0, end);
          inSolutions = false;
          switchedMode = true;
          break;
        }
        if (isClose && name == "solution")
        {
          lastSolEnd = end;
          i = end;
          if (solChunk.size() + lastSolEnd >= targetChunk)
            break;
          continue;
        }
        i = end;
        continue;
      }

      if (capturingGridType)
        gridTypeXml.append(tag);
      if (inProblemShapes)
        curProblemShapesXml.append(tag);

      if (name.empty())
      {
        i = end;
        continue;
      }

      if (isClose)
      {
        if (capturingGridType && depth == bodyDepth + 1)
        {
          capturingGridType = false;
          parseGridType();
        }
        if (inProblemShapes && depth == bodyDepth + 3)
          inProblemShapes = false;
        if (depth > 0)
          depth--;
        if (inProblem && depth == bodyDepth + 1)
          inProblem = false;
        if (inProblems && depth == bodyDepth)
          inProblems = false;
        i = end;
        continue;
      }

      if (!capturingGridType && !inProblemShapes)
      {
        if (depth == 0)
          rootIsPuzzle = (name == "puzzle");

        if (name == "burrtools" && (depth == 0 || (depth == 1 && rootIsPuzzle && bodyDepth == 1)))
        {
          if (tagAttribute(tag, "version") != std::optional<std::string_view>("3"))
            otherVersion = true;
          if (depth == 1 && !isSelfClose)
          {
            // the v2 envelope: its <gridType> is for BurrTools 0.8 only
            bodyDepth = 2;
            seenGridType = false;
            preloadedGt.reset();
          }
        }
        else if (otherVersion && depth == bodyDepth && name != "meta")
        {
          // the end of what the refusal needs: close the elements still open
          skeleton.append(pending, 0, lt);
          skeleton += "</burrtools>";
          if (bodyDepth == 2)
            skeleton += "</puzzle>";
          truncated = true;
          break;
        }
        else if (depth == bodyDepth && !seenGridType && name == "gridType")
        {
          gridTypeXml.assign(tag);
          if (isSelfClose)
            parseGridType();
          else
            capturingGridType = true;
        }
        else if (depth == bodyDepth && name == "problems" && !isSelfClose)
        {
          inProblems = true;
        }
        else if (inProblems && depth == bodyDepth + 1 && name == "problem")
        {
          curProblemIdx = nextProblemIdx++;
          curSolutionsBlockIdx = 0;
          inProblemShapes = false;
          curProblemShapesXml.clear();
          if (!isSelfClose)
            inProblem = true;
        }
        else if (inProblem && depth == bodyDepth + 2 && curProblemShapesXml.empty() && name == "shapes")
        {
          curProblemShapesXml.assign(tag);
          if (!isSelfClose)
            inProblemShapes = true;
        }
        else if (inProblem && depth == bodyDepth + 2 && name == "solutions")
        {
          const size_t blockIdx = curSolutionsBlockIdx++;
          unsigned int pieces = 0;
          if (!isSelfClose && extractProblemPiecesFromShapes(curProblemShapesXml, &pieces))
          {
            if (!preloadedGt)
              preloadedGt = std::make_unique<gridType_c>(gridType_c::GT_BRICKS);
            skeleton.append(pending, 0, lt);
            skeleton += "<solutions/>";
            curSolKey = std::make_pair(curProblemIdx, blockIdx);
            preloadedSolutions[curSolKey];
            curPieces = pieces;
            pending.erase(0, end);
            inSolutions = true;
            switchedMode = true;
            break;
          }
        }
      }

      if (!isSelfClose)
        depth++;
      i = end;
    }

    if (truncated)
      break;

    if (switchedMode)
      continue;

    if (inSolutions)
    {
      if (lastSolEnd != std::string::npos && solChunk.size() + lastSolEnd >= targetChunk)
      {
        solChunk.append(pending, 0, lastSolEnd);
        pending.erase(0, lastSolEnd);
        parseSolutionsChunk(solChunk, chunkDoc, curPieces, preloadedGt.get(),
                            preloadedSolutions[curSolKey]);
        solChunk.clear();
        continue;
      }
      if (i > 0)
      {
        solChunk.append(pending, 0, i);
        pending.erase(0, i);
      }
      if (eof && !needMore)
        throw xmlParserException_c("unclosed <solutions> element");
    }
    else
    {
      if (i > 0)
      {
        skeleton.append(pending, 0, i);
        pending.erase(0, i);
      }
      if (eof && !needMore)
        break;
    }
  }

  pugi::xml_document doc;
  xmlLoadBufferInplace(skeleton.data(), skeleton.size(), doc, false);
  return convertCutCubeIfRequested(
      std::unique_ptr<puzzle_c>(
          new puzzle_c(doc.document_element(), std::move(preloadedGt), &preloadedSolutions)),
      cut);
}

std::unique_ptr<puzzle_c> puzzle_c::load(const std::filesystem::path & filename, cutCubeGrids_e cut)
{
  auto str = openGzFile(filename);
  if (!str || !str->good()) {
    throw std::runtime_error("Could not open puzzle file: " + filename.string());
  }
  return load(*str, cut);
}

void puzzle_c::save(const std::filesystem::path & filename) const
{
  ogzstream out(filename.string().c_str());
  if (!out.good()) {
    throw std::runtime_error("Could not open puzzle file for writing: " + filename.string());
  }
  xmlWriter_c xml(out);
  save(xml);
}

puzzle_c::puzzle_c(const pugi::xml_node & node)
  : puzzle_c(node, nullptr, nullptr)
{
}

namespace {

/* text from <generator> that may go into a message: short, one line, not
 * blank, and without "@", which FLTK's message box would interpret */
std::string printable(const char * t)
{
  std::string s(t);
  if (s.size() > 100 || std::all_of(s.begin(), s.end(), [](char c) { return c == ' '; }) ||
      std::any_of(s.begin(), s.end(), [](char c) {
        return static_cast<unsigned char>(c) < ' ' || c == '\x7f' || c == '@';
      }))
    return "";
  return s;
}

/* where to get the program that wrote a file: its link when that is a web
 * link, else BurrTools' release page */
std::string downloadUrl(const std::string & url)
{
  const bool https = url.rfind("https://", 0) == 0 && url.size() > 8 && url.size() < 300 &&
                     std::none_of(url.begin(), url.end(), [](char c) {
                       return static_cast<unsigned char>(c) <= ' ' || c == '\x7f' || c == '@';
                     });
  return https ? url : std::string(btversion::RELEASES_PAGE);
}

/* the play and bevel of a v2 <puzzle> or a v3 <problem> */
std::optional<rotationGeometry::model_t> readModel(const pugi::xml_node & node,
                                                   const char * playName, const char * bevelName)
{
  const std::string play = node.attribute(playName).value();
  const std::string bevel = node.attribute(bevelName).value();
  if (!play.length() && !bevel.length())
    return std::nullopt;
  rotationGeometry::model_t model;
  if (!xmlParseDouble(play, &model.play) || !xmlParseDouble(bevel, &model.chamfer) ||
      !puzzle_c::validRotationModel(model))
    xmlError(node, std::string(playName) + " and " + bevelName +
                   " must both be given, with 0.001 <= play < 1 and 0 <= bevel < half a cube");
  return model;
}

}

puzzle_c::puzzle_c(const pugi::xml_node & node,
                   std::unique_ptr<gridType_c> preloadedGt,
                   preloadedSolutions_t * preloadedSolutions)
  : commentPopup(false)
{
  pugi::xml_node body = node;

  if (std::strcmp(node.name(), "puzzle") == 0)
  {
    const char * versionStr = node.attribute("version").value();
    if (!versionStr[0])
      xmlError(node, "puzzle node must have a 'version' attribute");

    unsigned int version = atoi(versionStr);

    if ((version < 1) || (version > 2))
      xmlError(node, "can only load files of version 1 and 2");

    /* the v2 envelope: what is in it besides <burrtools> is for BurrTools
     * 0.8 and older only */
    body = node.child("burrtools");
    if (!body)
    {
      if (auto model = readModel(node, "rotationPlay", "rotationBevel"))
        rotationModel = model;
      loadBody(node, false, preloadedGt, preloadedSolutions);
      return;
    }
  }

  xmlRequireNode(body, "burrtools");

  {
    const pugi::xml_node g = body.child("meta").child("generator");
    writerName = printable(g.attribute("name").value());
    writerVersion = printable(g.attribute("version").value());
    writerUrl = downloadUrl(g.attribute("url").value());
  }

  /* one version for the whole file, decided before anything else is read:
   * a file of another version may mean anything */
  if (std::strcmp(body.attribute("version").value(), "3") != 0)
  {
    std::string by;
    if (!writerName.empty())
      by = " with " + writerName + (writerVersion.empty() ? "" : " " + writerVersion);
    throw newerFormatException_c("This puzzle was saved" + by +
                                 " and needs a newer version of BurrTools to open it.\n\n"
                                 "Please download the latest version from:\n" + writerUrl);
  }

  loadBody(body, true, preloadedGt, preloadedSolutions);
}

void puzzle_c::loadBody(const pugi::xml_node & node, bool v3,
                        std::unique_ptr<gridType_c> & preloadedGt,
                        preloadedSolutions_t * preloadedSolutions)
{
  gt.reset();
  size_t problemIdx = 0;

  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
  {
    if (child.type() != pugi::node_element) continue;

    const char * nm = child.name();
    if (std::strcmp(nm, "gridType") == 0)
    {
      if (gt)
        xmlError(child, "only one gridtype can be defined, and it must be before the first shape");

      auto parsed = std::make_unique<gridType_c>(child);
      if (preloadedGt)
      {
        if (parsed->getType() != preloadedGt->getType())
          xmlError(child, "gridType mismatch with preloaded solutions");
        gt = std::move(preloadedGt);
      }
      else
      {
        gt = std::move(parsed);
      }
    }
    else if (std::strcmp(nm, "colors") == 0)
    {
      for (pugi::xml_node col = child.first_child(); col; col = col.next_sibling())
      {
        if (col.type() != pugi::node_element) continue;

        if (std::strcmp(col.name(), "color") == 0)
        {
          // a voxel holds its colour in 6 bits, 0 being the neutral colour
          if (colors.size() >= 63)
            xmlError(col, "a puzzle can have at most 63 colours");

          colors.push_back(
              (((uint32_t)atoi(col.attribute("red").value()) & 0xFF) <<  0) |
              (((uint32_t)atoi(col.attribute("green").value()) & 0xFF) <<  8) |
              (((uint32_t)atoi(col.attribute("blue").value()) & 0xFF) << 16));
        }
      }
    }
    else if (std::strcmp(nm, "shapes") == 0)
    {
      // if no gridtype has been defined, we assume cubes
      if (!gt)
      {
        if (preloadedGt)
        {
          if (preloadedGt->getType() != gridType_c::GT_BRICKS)
            xmlError(child, "gridType mismatch with preloaded solutions");
          gt = std::move(preloadedGt);
        }
        else
          gt = std::make_unique<gridType_c>(gridType_c::GT_BRICKS);
      }

      for (pugi::xml_node sh = child.first_child(); sh; sh = sh.next_sibling())
      {
        if (sh.type() != pugi::node_element) continue;

        if (std::strcmp(sh.name(), "voxel") == 0)
        {
          shapes.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(sh)));
        }
      }
    }
    else if (std::strcmp(nm, "problems") == 0)
    {
      for (pugi::xml_node pr = child.first_child(); pr; pr = pr.next_sibling())
      {
        if (pr.type() != pugi::node_element) continue;

        if (std::strcmp(pr.name(), "problem") == 0)
        {
          /* version 3 keeps the play and bevel per problem; the puzzle
           * has one model for now: the first problem's */
          if (v3 && !rotationModel)
            if (auto model = readModel(pr, "play", "bevel"))
              rotationModel = model;
          problems.push_back(std::unique_ptr<problem_c>(
              new problem_c(*this, pr, problemIdx++, preloadedSolutions)));
        }
      }
    }
    else if (std::strcmp(nm, "comment") == 0)
    {
      if (child.attribute("popup"))
        commentPopup = true;

      comment = child.child_value();
    }
  }

  if (preloadedSolutions && !preloadedSolutions->empty())
    xmlError(node, "unmatched preloaded solutions");

  /* rotation moves exist only on the cube grid: nothing else makes, draws
   * or exports them */
  if (gt && gt->getType() != gridType_c::GT_BRICKS)
  {
    bool rotations = rotationModel.has_value();
    for (const auto & pr : problems)
      rotations = rotations || hasRotationData(*pr);
    if (rotations)
      xmlError(node, "rotation moves and the rotation play and bevel need the cube grid");
  }
}

unsigned int puzzle_c::addShape(voxel_c * p) {
  return addShape(std::unique_ptr<voxel_c>(p));
}

unsigned int puzzle_c::addShape(std::unique_ptr<voxel_c> p) {
  bt_assert(gt->getType() == p->getGridType()->getType());
  shapes.push_back(std::move(p));
  return shapes.size()-1;
}

/* add empty shape of given size */
unsigned int puzzle_c::addShape(unsigned int sx, unsigned int sy, unsigned int sz) {
  shapes.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(sx, sy, sz, voxel_c::VX_EMPTY)));
  return shapes.size()-1;
}

/* remove the num-th shape
 * be careful this changes all ids and so all problems must be updated
 */
void puzzle_c::removeShape(unsigned int idx) {
  bt_assert(idx < shapes.size());

  /* First remove the shape from the problems */
  for (unsigned int i = 0; i < problems.size(); i++)
    problems[i]->removeShape(idx);

  /* now get rid of the voxel space */
  shapes.erase(shapes.begin()+idx);
}

void puzzle_c::exchangeShapes(unsigned int s1, unsigned int s2) {
  bt_assert(s1 < shapes.size());
  bt_assert(s2 < shapes.size());

  std::swap(shapes[s1], shapes[s2]);

  for (unsigned int i = 0; i < problems.size(); i++)
    problems[i]->exchangeShapes(s1, s2);
}

/**
 * similar functions for problems
 */
unsigned int puzzle_c::addProblem(void) {
  problems.push_back(std::make_unique<problem_c>(*this));
  return problems.size()-1;
}

unsigned int puzzle_c::addProblem(const problem_c * prob) {
  problems.push_back(std::make_unique<problem_c>(prob, *this));
  return problems.size()-1;
}

/* remove one problem */
void puzzle_c::removeProblem(unsigned int idx) {
  bt_assert(idx < problems.size());
  problems.erase(problems.begin()+idx);
}

void puzzle_c::exchangeProblems(unsigned int p1, unsigned int p2) {
  bt_assert(p1 < problems.size());
  bt_assert(p2 < problems.size());

  std::swap(problems[p1], problems[p2]);
}


bool puzzle_c::validRotationModel(const rotationGeometry::model_t & model)
{
  return rotationGeometry::validModel(model);
}

void puzzle_c::setRotationModel(const rotationGeometry::model_t & model)
{
  if (!validRotationModel(model))
    bt_te("puzzle_c::setRotationModel: needs 0.001 <= play < 1 and 0 <= bevel < half a cube");
  const rotationGeometry::model_t now = rotationModelOf(*this);
  rotationModel = model;
  if (model.play == now.play && model.chamfer == now.chamfer)
    return;
  /* more play and more bevel only remove material, so turns stay clear */
  const bool tighter = model.play < now.play || model.chamfer < now.chamfer;
  for (auto & p : problems)
    p->piecesChanged(tighter);
}

unsigned int puzzle_c::droppedByRotationModel(const rotationGeometry::model_t & model) const
{
  const rotationGeometry::model_t now = rotationModelOf(*this);
  if (!(model.play < now.play || model.chamfer < now.chamfer))
    return 0;
  unsigned int n = 0;
  for (const auto & p : problems) {
    auto guard = p->lockSolutions();
    for (unsigned int s = 0; s < p->getNumberOfSavedSolutions(); s++) {
      const separation_c * d = p->getSavedSolution(s)->getDisassembly();
      if (d && d->sumRotations() > 0)
        n++;
    }
  }
  return n;
}

unsigned int puzzle_c::resetByRotationModel(const rotationGeometry::model_t & model) const
{
  const rotationGeometry::model_t now = rotationModelOf(*this);
  if (model.play == now.play && model.chamfer == now.chamfer)
    return 0;
  unsigned int n = 0;
  for (const auto & p : problems)
    if (p->searchDependsOnRotationModel())
      n++;
  return n;
}

void puzzle_c::clearRotationModel(void)
{
  if (!rotationModel)
    return;
  setRotationModel(rotationSettings_t{}.model);
  rotationModel.reset();
}

std::string burrToolsVersion(void)
{
  std::string v = BURRTOOLS_VERSION;
  if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
    v.erase(0, 1);
  return v;
}

std::string newerVersionNotice(const puzzle_c & puzzle)
{
  if (puzzle.getWriterName() != "BurrTools")
    return "";
  const auto file = btversion::parseVersion(puzzle.getWriterVersion());
  const auto self = btversion::parseVersion(burrToolsVersion());
  if (!file || !self || btversion::compareVersions(*file, *self) <= 0)
    return "";
  return "This puzzle file was saved by BurrTools " + puzzle.getWriterVersion() +
         ", which is newer than this version (" + burrToolsVersion() + ").\n\n"
         "The latest version is available from:\n" + puzzle.getWriterUrl();
}

rotationGeometry::model_t rotationModelOf(const problem_c & problem) {
  return rotationModelOf(problem.getPuzzle());
}

rotationGeometry::model_t rotationModelOf(const puzzle_c & puzzle) {
  return puzzle.getRotationModel().value_or(rotationSettings_t{}.model);
}

void storeSolveRotationModel(puzzle_c & puzzle, const rotationSettings_t & settings) {
  if (!puzzle.getRotationModel())
    puzzle.setRotationModel(settings.model);
}
