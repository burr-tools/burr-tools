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

#include "io/xmpuzzle_v3.h"
#include "io/xmpuzzle_v3_bridge.h"

#include "../tools/xml.h"
#include "../tools/gzstream.h"

#include "version.h"

#include <cctype>

#include <iterator>
#include <sstream>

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

bool puzzle_c::needsV3(void) const
{
  return v3::needsV3(*this);
}

void puzzle_c::save(xmlWriter_c & xml) const
{
  /* turns and measured clearances need v3 (save(std::ostream &)); the
   * model alone is safe in v2 (0.8 ignores attributes it does not know) */
  if (needsV3())
    bt_te("puzzle_c::save: turns and measured clearances need the v3 format");

  xml.newTag("puzzle");
  xml.newAttrib("version", "2");
  if (rotationModel) {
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

void puzzle_c::save(std::ostream & out, puzzleSaveFormat_e format) const
{
  if (format == puzzleSaveFormat_e::Auto)
    format = needsV3() ? puzzleSaveFormat_e::V3 : puzzleSaveFormat_e::V2;

  if (format == puzzleSaveFormat_e::V3) {
    v3::write(v3::toV3(*this), out, v3::Envelope::V2);
  } else {
    if (needsV3())
      throw std::runtime_error("this puzzle has turns or measured clearances, which only the v3 format keeps");
    xmlWriter_c xml(out);
    save(xml);
  }
}

std::unique_ptr<puzzle_c> puzzle_c::load(std::istream & in, bool allowSkippedResults)
{
  const std::string buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

  if (v3::detect(buf) != v3::FileKind::Legacy) {
    std::unique_ptr<puzzle_c> p;
    try {
      p = v3::fromV3(v3::read(buf));
    } catch (const xmlParserException_c &) {
      throw;
    } catch (const std::exception & e) {
      throw xmlParserException_c(e.what());
    }
    if (!p->getSkippedResults().empty() && !allowSkippedResults)
      throw xmlParserException_c(skippedResultsNotice(*p, false));
    return p;
  }

  std::istringstream str(buf);
  xmlParser_c pars(str);
  return std::make_unique<puzzle_c>(pars);
}

std::unique_ptr<puzzle_c> puzzle_c::load(const std::filesystem::path & filename, bool allowSkippedResults)
{
  auto str = openGzFile(filename);
  if (!str || !str->good()) {
    throw std::runtime_error("Could not open puzzle file: " + filename.string());
  }
  return load(*str, allowSkippedResults);
}

void puzzle_c::save(const std::filesystem::path & filename, puzzleSaveFormat_e format) const
{
  ogzstream out(filename.string().c_str());
  if (!out.good()) {
    throw std::runtime_error("Could not open puzzle file for writing: " + filename.string());
  }
  save(out, format);
}

puzzle_c::puzzle_c(xmlParser_c & pars)
{
  pars.nextTag();

  pars.require(xmlParser_c::START_TAG, "puzzle");

  std::string versionStr = pars.getAttributeValue("version");
  if (!versionStr.length())
    pars.exception("puzzle node must have a 'version' attribute");

  unsigned int version = atoi(versionStr.c_str());

  if (version > 2)
    pars.exception(std::string("This puzzle file has format version ") + versionStr +
                   ", which this BurrTools cannot read. Please download the latest version from " + v3::releasesUrl);
  if (version < 1)
    pars.exception("can only load files of version 1 and 2");

  {
    const std::string play = pars.getAttributeValue("rotationPlay");
    const std::string bevel = pars.getAttributeValue("rotationBevel");
    if (play.length() || bevel.length()) {
      rotationGeometry::model_t model;
      if (!xmlParseDouble(play, &model.play) || !xmlParseDouble(bevel, &model.chamfer) ||
          !validRotationModel(model))
        pars.exception("rotationPlay and rotationBevel must both be given, with 0.001 <= play < 1 "
                       "and 0 <= bevel < half a cube");
      rotationModel = model;
    }
  }

  gt.reset();
  commentPopup = false;

  do {
    int state = pars.nextTag();

    if (state == xmlParser_c::END_TAG) break;
    pars.require(xmlParser_c::START_TAG, "");

    if (pars.getName() == "gridType")
    {
      if (gt)
        pars.exception("only one gridtype can be defined, and it must be before the first shape");

      gt = std::make_unique<gridType_c>(pars);
    }
    else if (pars.getName() == "colors")
    {
      do
      {
        state = pars.nextTag();

        if (state == xmlParser_c::END_TAG) break;
        pars.require(xmlParser_c::START_TAG, "");

        if (pars.getName() == "color")
        {
          colors.push_back(
              (((uint32_t)atoi(pars.getAttributeValue("red").c_str()) & 0xFF) <<  0) |
              (((uint32_t)atoi(pars.getAttributeValue("green").c_str()) & 0xFF) <<  8) |
              (((uint32_t)atoi(pars.getAttributeValue("blue").c_str()) & 0xFF) << 16));
        }

        pars.skipSubTree();

      } while (true);

      pars.require(xmlParser_c::END_TAG, "colors");
    }
    else if (pars.getName() == "shapes")
    {
      // if no gridtype has been defined, we assume cubes
      if (!gt) gt = std::make_unique<gridType_c>(gridType_c::GT_BRICKS);

      do
      {
        state = pars.nextTag();

        if (state == xmlParser_c::END_TAG) break;
        pars.require(xmlParser_c::START_TAG, "");

        if (pars.getName() == "voxel")
        {
          shapes.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(pars)));
          pars.require(xmlParser_c::END_TAG, "voxel");
        }
        else
          pars.skipSubTree();

      } while (true);

      pars.require(xmlParser_c::END_TAG, "shapes");
    }
    else if (pars.getName() == "problems")
    {
      do
      {
        state = pars.nextTag();

        if (state == xmlParser_c::END_TAG) break;
        if (state != xmlParser_c::START_TAG)
          pars.exception("a new tag required, but something else found");

        if (pars.getName() == "problem")
        {
          problems.push_back(std::make_unique<problem_c>(*this, pars));
          pars.require(xmlParser_c::END_TAG, "problem");
        }
        else
          pars.skipSubTree();

      } while (true);

      pars.require(xmlParser_c::END_TAG, "problems");
    }
    else if (pars.getName() == "comment")
    {
      for (int a = 0; a < pars.getAttributeCount(); a++)
        if (pars.getAttributeName(a) == "popup")
          commentPopup = true;

      state = pars.next();
      if (state == xmlParser_c::TEXT)
      {
        comment = pars.getText();
        state = pars.next();
      }

      pars.require(xmlParser_c::END_TAG, "comment");
    }
    else
      pars.skipSubTree();

    pars.require(xmlParser_c::END_TAG, "");

  } while (true);

  /* the rotation model exists only on the cube grid: nothing else makes,
   * draws or exports turns */
  if (gt && gt->getType() != gridType_c::GT_BRICKS && rotationModel)
    pars.exception("the rotation play and bevel need the cube grid");

  pars.require(xmlParser_c::END_TAG, "puzzle");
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

namespace {

/* the numeric components of a version's release, "0.9.0" of "v0.9.0" and of
 * the development build "0.9.0-87-g5f2e8a9a"; anything after them is ignored */
std::optional<std::vector<unsigned long>> parseVersion(const std::string & v)
{
  size_t i = 0;
  if (i < v.size() && (v[i] == 'v' || v[i] == 'V'))
    i++;
  std::vector<unsigned long> parts;
  for (;;) {
    if (i >= v.size() || !std::isdigit(static_cast<unsigned char>(v[i])))
      return std::nullopt;
    unsigned long n = 0;
    while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i])) && n < 100000000)
      n = n * 10 + (v[i++] - '0');
    parts.push_back(n);
    if (i < v.size() && v[i] == '.' && parts.size() < 4) {
      i++;
      continue;
    }
    break;
  }
  while (parts.size() < 3)
    parts.push_back(0);
  return parts;
}

}

std::optional<int> compareBurrToolsVersions(const std::string & a, const std::string & b)
{
  const auto pa = parseVersion(a), pb = parseVersion(b);
  if (!pa || !pb)
    return std::nullopt;
  if (*pa != *pb)
    return *pa < *pb ? -1 : 1;
  return 0;
}

std::string burrToolsVersion(void)
{
  std::string v = BURRTOOLS_VERSION;
  if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
    v.erase(0, 1);
  return v;
}

namespace {

/* where to get the writer: only a web link from the file, else the release page */
std::string downloadUrl(const puzzle_c & puzzle)
{
  const std::string & url = puzzle.getWriterUrl();
  const bool https = url.rfind("https://", 0) == 0 && url.size() < 300 &&
                     std::none_of(url.begin(), url.end(), [](char ch) { return ch <= ' ' || ch == '\x7f'; });
  return https ? url : std::string(v3::releasesUrl);
}

}

std::string newerVersionNotice(const puzzle_c & puzzle)
{
  if (puzzle.getWriterName() != "BurrTools" || puzzle.getWriterVersion().empty())
    return "";
  const auto c = compareBurrToolsVersions(puzzle.getWriterVersion(), burrToolsVersion());
  if (!c || *c <= 0)
    return "";
  return "This puzzle file was saved by BurrTools " + puzzle.getWriterVersion() +
         ", which is newer than this version (" + burrToolsVersion() + ").\n\n"
         "The latest version is available from:\n" + downloadUrl(puzzle);
}

std::string skippedResultsNotice(const puzzle_c & puzzle, bool opened)
{
  const auto & sk = puzzle.getSkippedResults();
  if (sk.empty())
    return "";
  std::string problems;
  unsigned long long version = 0;
  for (size_t i = 0; i < sk.size(); i++) {
    if (i)
      problems += i + 1 == sk.size() ? " and " : ", ";
    problems += "'" + sk[i].first + "'";
    version = std::max(version, sk[i].second);
  }
  std::string writer = puzzle.getWriterName().empty() ? std::string("a newer program") : puzzle.getWriterName();
  if (!puzzle.getWriterVersion().empty())
    writer += " " + puzzle.getWriterVersion();
  return std::string("The solutions and search state of ") + (sk.size() == 1 ? "problem " : "problems ") + problems +
         " were saved by " + writer + " in a newer format (version " + std::to_string(version) +
         ") than this version of BurrTools reads. " +
         (opened ? std::string("The puzzle is opened without them: ") +
                       (sk.size() == 1 ? "that problem is" : "those problems are") +
                       " unsolved here, and saving the puzzle removes them from the file.\n\n"
                 : std::string("Load it allowing skipped results to open the puzzle without them.\n\n")) +
         "The latest version is available from:\n" + downloadUrl(puzzle);
}
