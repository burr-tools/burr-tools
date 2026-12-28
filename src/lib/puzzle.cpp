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
#include "puzzlereader.h"
#include "rotationtables.h"
#include "solution.h"
#include "voxel.h"

#include "io/xmpuzzle_v3.h"
#include "io/xmpuzzle_v3_bridge.h"

#include "../tools/xml.h"
#include "../tools/gzstream.h"

#include "version.h"

#include <pugixml.hpp>
#include <cstring>
#include <fstream>
#include <memory>
#include <random>
#include <iterator>
#include <sstream>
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

bool puzzle_c::needsV3(void) const
{
  return v3::needsV3(*this);
}

void puzzle_c::saveV2(xmlWriter_c & xml) const
{
  /* what only v3 keeps (needsV3) is saved by save(std::ostream &) */
  if (needsV3())
    bt_te("puzzle_c::save: this puzzle needs the v3 format (see puzzle_c::needsV3)");

  xml.newTag("puzzle");
  xml.newAttrib("version", "2");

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

  xml.newTag("problems");
  for (unsigned int i = 0; i < problems.size(); i++)
    problems[i]->save(xml);
  xml.endTag("problems");

  xml.newTag("comment");
  if (comment.length())
  {
    if (commentPopup)
      xml.newAttrib("popup", "");
    xml.addContent(comment);
  }
  xml.endTag("comment");

  xml.endTag("puzzle");
}

namespace {

/* a load error with the hint that a newer BurrTools wrote the file */
class newerWriterException_c : public xmlParserException_c
{
  public:
    newerWriterException_c(const xmlParserException_c & e, const std::string & hint)
      : xmlParserException_c(e.what() + hint, plain_t{}) {}
};

/* run a v3 loader and turn what it throws into this class's exceptions;
 * start: the beginning of the file */
template <class Loader>
std::unique_ptr<puzzle_c> loadV3(std::string_view start, Loader && load)
{
  auto failed = [&](const xmlParserException_c & e) {
    return newerWriterException_c(e, v3::newerWriterHint(start, burrToolsVersion()));
  };
  try {
    return load();
  } catch (const v3::NewerFormatError & e) {
    throw newerFormatException_c(e.what());
  } catch (const xmlParserException_c & e) {
    throw failed(e);
  } catch (const std::exception & e) {
    throw failed(xmlParserException_c(e.what()));
  }
}

} // namespace

std::unique_ptr<puzzle_c> puzzle_c::loadV3Rest(const std::string & start, std::istream & in, size_t batchBytes)
{
  return loadV3(start, [&] { return v3::loadStreaming(start, in, batchBytes); });
}

std::unique_ptr<puzzle_c> puzzle_c::load(std::istream & in)
{
  return load(in, kDefaultChunkThreshold);
}

std::unique_ptr<puzzle_c> puzzle_c::load(std::istream & in, size_t chunkThreshold)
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
    if (gzDataDamaged(in))
      throw xmlParserException_c("the compressed data is damaged");
    if (initial.empty())
      throw xmlParserException_c("there is no puzzle in it");

    const std::string_view sv(initial.data(), initial.size());
    if (v3::detect(sv) != v3::FileKind::Legacy)
    {
      return loadV3(sv, [&] { return v3::fromV3(v3::read(sv)); });
    }

    pugi::xml_document doc;
    xmlLoadBufferInplace(initial.data(), initial.size(), doc, false);
    return std::make_unique<puzzle_c>(doc.document_element());
  }

  // a large file: its solutions a batch of about 1 MiB of XML at a time
  const size_t batch = std::min(std::max(chunkThreshold, size_t(256)), size_t(1024 * 1024));
  return puzzleReader::load(in, std::move(initial), batch);
}

void puzzle_c::save(std::ostream & out, puzzleSaveFormat_e format) const
{
  if (format == puzzleSaveFormat_e::Auto)
    format = needsV3() ? puzzleSaveFormat_e::V3 : puzzleSaveFormat_e::V2;

  if (format == puzzleSaveFormat_e::V3) {
    v3::writeV3(*this, out, v3::Envelope::V2);
  } else {
    if (needsV3())
      throw std::runtime_error("this puzzle has a paused search or rotation data, which only the v3 format keeps");
    xmlWriter_c xml(out);
    saveV2(xml);
  }
}

std::unique_ptr<puzzle_c> puzzle_c::load(const std::filesystem::path & filename)
{
  auto str = openGzFile(filename);
  if (!str || !str->good()) {
    throw std::runtime_error("Could not open puzzle file: " + filename.string());
  }
  return load(*str);
}

/* Copied over the file, not renamed over it, so the file stays the same
 * file: a symbolic link to it still points to it, and its permissions,
 * owner, ACLs and other hard links are kept. The copy is removed, unless
 * copying it over failed part way: then it is the only complete one. Only
 * the user can read it, as the file itself may be private.
 */
void puzzle_c::save(const std::filesystem::path & filename, puzzleSaveFormat_e format,
                     std::filesystem::path * keptCopy) const
{
  if (keptCopy)
    keptCopy->clear();
  // the copy goes on every way out but a copy over the file that failed
  class Discard {
  public:
    explicit Discard(const std::filesystem::path & f) : file(f) {}
    Discard(const Discard &) = delete;
    Discard & operator=(const Discard &) = delete;
    ~Discard() {
      std::error_code ec;
      if (!keep)
        std::filesystem::remove(file, ec);
    }
    bool keep = false;
  private:
    const std::filesystem::path & file;
  };
  auto fail = [&](const std::string & why) {
    throw std::runtime_error(why + ": " + filename.string());
  };
  // named once it is open, so that a file in the way is not removed; and
  // the stream, declared after, is closed before the copy is removed
  std::filesystem::path tmp;
  Discard discard(tmp);
  auto ostr = std::make_unique<ogzstream>();
  std::error_code ec;
  auto create = [&](const std::filesystem::path & name) {
    if (!ostr->rdbuf()->create(name, ec))
      return false;
    tmp = name;
    return true;
  };
  std::filesystem::path beside = filename;
  beside += ".tmp";
  /* a name that is taken is left alone: it may be the complete copy that an
   * earlier save kept when it failed part way */
  for (unsigned int i = 1; !create(beside) && ec == std::errc::file_exists; i++) {
    beside = filename;
    beside += "." + std::to_string(i) + ".tmp";
  }
  if (tmp.empty()) {
    // without the file's name, which may leave no room for a longer one
    const std::string other = "burrtools-" + std::to_string(std::random_device()()) + ".tmp";
    if (!create(filename.parent_path() / other)) {
      /* a folder that takes no new file: only a file that is there already
       * can be written */
      std::error_code noFile, noFolder;
      const std::filesystem::path folder = std::filesystem::temp_directory_path(noFolder);
      if (!std::filesystem::exists(filename, noFile) || noFolder || !create(folder / other))
        fail("Could not open puzzle file for writing");
    }
  }
  save(*ostr, format);
  ostr->close();
  if (!*ostr)
    fail("Could not write puzzle file");
  ostr.reset();

  std::ifstream in(tmp, std::ios::binary);
  if (!in)
    fail("Could not write puzzle file");
  std::ofstream out(filename, std::ios::binary | std::ios::trunc);
  if (!out)
    fail("Could not open puzzle file for writing");     // the file is untouched
  out << in.rdbuf();
  out.close();
  if (!out || in.bad()) {
    discard.keep = true;
    if (keptCopy)
      *keptCopy = tmp;
    throw std::runtime_error("Could not write puzzle file: " + filename.string() +
                             "\nA complete copy was kept at: " + tmp.string());
  }
}

puzzle_c::puzzle_c(const pugi::xml_node & node) : commentPopup(false)
{
  xmlRequireNode(node, "puzzle");

  {
    const char * versionStr = node.attribute("version").value();
    if (!versionStr[0])
      xmlError(node, "puzzle node must have a 'version' attribute");

    unsigned int version = atoi(versionStr);

    if (version > 2)
      xmlError(node, std::string("This puzzle file has format version ") + versionStr +
                     ", which this BurrTools cannot read. Please download the latest version from " + v3::releasesUrl);
    if (version < 1)
      xmlError(node, "can only load files of version 1 and 2");

    /* development versions called the version 3 section <burrtools>; without
     * this the file would load as an empty puzzle */
    if (node.child("burrtools"))
      xmlError(node, std::string("This puzzle file was written by a development version of BurrTools, which this BurrTools "
                                 "cannot read. Please download the latest version from ") + v3::releasesUrl);
    /* a <puzzle> section belongs to version 3, which load() reads with
     * its own reader from a <puzzle version="2"> exactly */
    if (node.child("puzzle"))
      xmlError(node, std::string("a <puzzle> section in a puzzle file of version ") + versionStr +
                     ": only the version 3 envelope, <puzzle version=\"2\">, holds one");
  }

  continueLoading(node);
  assumeCubes();
}

void puzzle_c::assumeCubes(void)
{
  if (!gt)
    gt = std::make_unique<gridType_c>(gridType_c::GT_BRICKS);
}

void puzzle_c::adoptLoadedProblem(std::unique_ptr<problem_c> problem)
{
  bt_assert(&problem->getPuzzle() == this);
  problems.push_back(std::move(problem));
}

void puzzle_c::continueLoading(const pugi::xml_node & node)
{
  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
  {
    if (child.type() != pugi::node_element) continue;

    const char * nm = child.name();
    if (std::strcmp(nm, "gridType") == 0)
    {
      if (gt)
        xmlError(child, "only one gridtype can be defined, and it must be before the first shape");

      gt = std::make_unique<gridType_c>(child);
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
      assumeCubes();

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
      assumeCubes();    // solutions point into the grid they are read with

      for (pugi::xml_node pr = child.first_child(); pr; pr = pr.next_sibling())
      {
        if (pr.type() != pugi::node_element) continue;

        if (std::strcmp(pr.name(), "problem") == 0)
        {
          problems.push_back(std::make_unique<problem_c>(*this, pr));
        }
      }
    }
    else if (std::strcmp(nm, "comment") == 0)
    {
      if (child.attribute("popup"))
        commentPopup = true;

      comment = xmlText(child);
    }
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

std::string burrToolsVersion(void)
{
  std::string v = BURRTOOLS_VERSION;
  if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
    v.erase(0, 1);
  return v;
}
