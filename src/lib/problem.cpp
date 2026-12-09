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
#include "problem.h"

#include "bt_assert.h"
#include "voxel.h"
#include "assembly.h"
#include "disassembly.h"
#include "puzzle.h"
#include "solution.h"
#include "rotationtables.h"
#include "solver/solverspec.h"

#include "../tools/xml.h"

#include <pugixml.hpp>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>

#include <stdio.h>

/** internal class of problem storing the grouping information of a shape */
class group_c {

  public:

    group_c(unsigned short gr, unsigned short cnt) : group(gr), count(cnt) {}

    unsigned short group;
    unsigned short count;
};

/** internal class of problem storing the information attached to a piece in a problem */
class part_c {

  public:

    part_c(unsigned short id, unsigned short mn, unsigned short mx, unsigned short grp) : shapeId(id), min(mn), max(mx) {
      if (grp)
        groups.push_back(group_c(grp, max));
    }

    part_c(unsigned short id, unsigned short mn, unsigned short mx) : shapeId(id), min(mn), max(mx) { }

    part_c(part_c * orig) : shapeId(orig->shapeId), min(orig->min), max(orig->max), groups(orig->groups) { }

    void addGroup(unsigned short grp, unsigned short cnt) {
      groups.push_back(group_c(grp, cnt));
    }

    unsigned short shapeId;
    unsigned short min;
    unsigned short max;

    std::vector<group_c> groups;
};

problem_c::problem_c(puzzle_c & puz) :
  puzzle(puz), result(0xFFFFFFFF),
  solveState(SS_UNSOLVED), numAssemblies(0),
  numSolutions(0), usedTime(0), maxHoles(0xFFFFFFFF)
{}

problem_c::~problem_c(void) = default;

problem_c::problem_c(const problem_c * orig, puzzle_c & puz) :
  puzzle(puz), result(orig->result),
  solveState(SS_UNSOLVED), numAssemblies(0), numSolutions(0), usedTime(0)
{
  for (std::set<uint32_t>::iterator i = orig->colorConstraints.begin(); i != orig->colorConstraints.end(); ++i)
    colorConstraints.insert(*i);

  for (unsigned int i = 0; i < orig->parts.size(); i++)
    parts.push_back(std::make_unique<part_c>(orig->parts[i].get()));

  maxHoles = orig->maxHoles;

  // the pieces as made: a copy is made the same way
  rotations = orig->rotations;
  rotationModel = orig->rotationModel;

  // solutions are NOT copied including the fields assm, solve state is set to unsolved
  // number of solutions and time to find them are unknown...

  // the name is also left intentionally empty because the user will
  // likely give a new name any way
}

void problem_c::save(xmlWriter_c & xml) const
{
  xml.newTag("problem");

  if (name.length() > 0)
    xml.newAttrib("name", name);

  xml.newAttrib("state", (unsigned int)solveState.load());

  if (solveState != SS_UNSOLVED)
  {
    xml.newAttrib("assemblies", numAssemblies.load());
    xml.newAttrib("solutions", numSolutions.load());
    xml.newAttrib("time", usedTime.load());
  }

  /* which rotation mode the search state was found with, so that a change
   * of the pieces (piecesChanged) keeps a search the turns cannot affect.
   * Unknown, nothing is written and the search counts as affected */
  if (solveState == SS_SOLVING || solveState == SS_SOLVED)
  {
    std::lock_guard<std::recursive_mutex> guard(solutionMutex);
    if (solveRotationModeMixed)
      xml.newAttrib("rotationMode", "mixed");
    else if (solveRotationMode)
      xml.newAttrib("rotationMode", rotationModeName(*solveRotationMode));
  }

  if (maxHoles != 0xFFFFFFFF)
    xml.newAttrib("maxHoles", maxHoles);

  /* the pieces may turn, and how they are made; BurrTools 0.8 ignores
   * attributes it does not know, and without turns nothing depends on them,
   * so version 2 keeps them too, under names that say what they are for */
  if (rotations)
    xml.newAttrib("rotations", "1");
  // off although a solve turned them: said, or the load would infer them on
  else if (turnedBefore())
    xml.newAttrib("rotations", "0");
  if (rotationModel)
  {
    xml.newAttrib("rotationPlay", xmlDouble(rotationModel->play));
    xml.newAttrib("rotationBevel", xmlDouble(rotationModel->chamfer));
  }

  xml.newTag("shapes"); // for historical reasons, parts are saved in an XML-tag called shapes

  for (unsigned int i = 0; i < parts.size(); i++) {
    xml.newTag("shape");

    xml.newAttrib("id", parts[i]->shapeId);

    if (parts[i]->min == parts[i]->max)
    {
      xml.newAttrib("count", parts[i]->min);
    }
    else
    {
      xml.newAttrib("min", parts[i]->min);
      xml.newAttrib("max", parts[i]->max);
    }

    if (parts[i]->groups.size() == 0)
    {
      // do nothing, we don't need to save anything in this case
    }
    else if ((parts[i]->groups.size() == 1) &&
             (parts[i]->groups[0].count == parts[i]->max))
    {
      // this is the case when all pieces are in the same group
      // we only need to save the group, if it is not 0,
      // the loader takes 0 as default anyway
      if (parts[i]->groups[0].group != 0)
        xml.newAttrib("group", parts[i]->groups[0].group);
    }
    else
    {
      for (unsigned int j = 0; j < parts[i]->groups.size(); j++)
        if (parts[i]->groups[j].group != 0)
        {
          xml.newTag("group");
          xml.newAttrib("group", parts[i]->groups[j].group);
          xml.newAttrib("count", parts[i]->groups[j].count);
          xml.endTag("group");
        }
    }
    xml.endTag("shape");
  }

  xml.endTag("shapes");

  xml.newTag("result");
  xml.newAttrib("id", result);
  xml.endTag("result");

  xml.newTag("bitmap");
  for (std::set<uint32_t>::iterator i = colorConstraints.begin(); i != colorConstraints.end(); ++i)
  {
    xml.newTag("pair");
    xml.newAttrib("piece", *i >> 16);
    xml.newAttrib("result", *i & 0xFFFF);
    xml.endTag("pair");
  }
  xml.endTag("bitmap");

  if (solveState == SS_SOLVING)
  {
    if (assm)
    {
      auto [ver, st] = assm->saveState();
      xml.newTag("assembler");
      if (!ver.empty())
        xml.newAttrib("version", ver);
      // the next result seq number (resumeData_t::nextSeq), next to the state
      if (resumeData_.nextSeq)
        xml.newAttrib("nextSeq", std::to_string(resumeData_.nextSeq));   // 64 bits, also where long has 32
      if (!st.empty())
        xml.addContent(st);
      xml.endTag("assembler");
    }
    else if (!resumeData_.state.empty() && !resumeData_.engine.empty())
    {
      xml.newTag("assembler");
      xml.newAttrib("version", resumeData_.engine);
      if (resumeData_.nextSeq)
        xml.newAttrib("nextSeq", std::to_string(resumeData_.nextSeq));   // 64 bits, also where long has 32
      xml.addContent(resumeData_.state);
      xml.endTag("assembler");
    }
  }

  if (solutions.size()) {
    xml.newTag("solutions");
    for (unsigned int i = 0; i < solutions.size(); i++)
      solutions[i]->save(xml);
    xml.endTag("solutions");
  }

  // Assemblies salvaged by a stop (see resumeData_.pending): found but never
  // disassembled, so not reflected in the counters above. Without this they
  // would be lost by stop-save-load-continue. Optional: old files lack it.
  if (resumeData_.pending.size()) {
    xml.newTag("stashedAssemblies");
    for (unsigned int i = 0; i < resumeData_.pending.size(); i++)
      resumeData_.pending[i]->save(xml);
    xml.endTag("stashedAssemblies");
  }

  xml.endTag("problem");
}

problem_c::problem_c(puzzle_c & puz, const pugi::xml_node & node)
  : problem_c(puz, node, 0, nullptr)
{
}

problem_c::problem_c(puzzle_c & puz, const pugi::xml_node & node,
                     size_t problemIdx, preloadedSolutions_t * preloadedSolutions)
  : puzzle(puz), result(0xFFFFFFFF)
{
  xmlRequireNode(node, "problem");

  name = node.attribute("name").value();
  solveState = SS_UNSOLVED;
  numAssemblies = 0;
  numSolutions = 0;
  usedTime = 0;
  maxHoles = 0xFFFFFFFF;

  /* see save: whether the pieces may turn. How they are made is read by
   * puzzle_c::loadBody, which knows the file's version */
  {
    const char * r = node.attribute("rotations").value();
    rotations = std::strcmp(r, "1") == 0;
    rotationsStated = *r != 0;
  }

  const char * str = node.attribute("maxHoles").value();
  /* Legacy's holes field is free text read with atoi, so a typed -5 is
   * saved as the unsigned 4294967291, which atoi read back as negative on
   * some platforms and as INT_MAX on others: a limit of none, in effect. A
   * value out of [0, INT_MAX], or not a number, loads as no limit instead
   * of failing the whole file. */
  if (str[0]) {
    errno = 0;
    char * end = nullptr;
    const long long holes = strtoll(str, &end, 10);
    if (errno == 0 && end != str && *end == '\0' && holes >= 0 && holes <= INT_MAX)
      maxHoles = static_cast<unsigned int>(holes);
  }

  /* A hand-edited or corrupt file can claim any integer here, including
   * values outside the enum. The range check runs on the int, before the
   * cast: casting an out-of-range value to the unscoped enum is undefined,
   * and the compiler may then fold the check away. Fail closed to UNKNOWN
   * (never startable without a reset): mapping garbage to UNSOLVED would
   * leave UNSOLVED with the file's nonzero counters, which the fresh
   * setAssembler() path must reject, turning a bad file into an assert
   * instead of a clean "reset first" rejection from canStartSolving().
   */
  str = node.attribute("state").value();
  if (str[0]) {
    const int st = atoi(str);
    solveState = (st >= SS_UNSOLVED && st <= SS_UNKNOWN) ? (solveState_e)st : SS_UNKNOWN;
  }

  if (solveState != SS_UNSOLVED)
  {
    str = node.attribute("assemblies").value();
    if (str[0])
      numAssemblies = atoi(str);

    str = node.attribute("solutions").value();
    if (str[0])
      numSolutions = atoi(str);

    str = node.attribute("time").value();
    if (str[0])
      usedTime = atoi(str);

    /* see save; a name this version does not know leaves the mode unknown */
    const std::string rmStr = node.attribute("rotationMode").value();
    if (rmStr == "mixed")
      solveRotationModeMixed = true;
    else
      solveRotationMode = rotationModeFromName(rmStr);
  }

  unsigned int pieces = 0;
  bool partsRead = false;
  size_t solutionsBlockIdx = 0;

  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
  {
    if (child.type() != pugi::node_element) continue;

    const char * nm = child.name();
    if (std::strcmp(nm, "shapes") == 0)  // parts are saved in this tag for historical reasons
    {
      /* The stored solutions are read against the pieces listed so far, and
       * every later use of them trusts that count. */
      if (partsRead || solutions.size() > 0 || resumeData_.pending.size() > 0)
        xmlError(child, "a problem can have only one shapes node, in front of its solutions");
      partsRead = true;

      for (pugi::xml_node sh = child.first_child(); sh; sh = sh.next_sibling())
      {
        if (sh.type() != pugi::node_element) continue;

        if (std::strcmp(sh.name(), "shape") == 0)
        {
          unsigned short id, min, max, grp;

          str = sh.attribute("id").value();
          if (!str[0])
            xmlError(sh, "a shape node must have an 'idt' attribute");

          id = atoi(str);

          str = sh.attribute("count").value();

          if (str[0])
            min = max = atoi(str);
          else if (sh.attribute("min").value()[0] && sh.attribute("max").value()[0]) {
            min = atoi(sh.attribute("min").value());
            max = atoi(sh.attribute("max").value());
            if (min > max)
              xmlError(sh, "min of shape count must by <= max");
          } else
            min = max = 1;

          str = sh.attribute("group").value();
          grp = atoi(str);

          pieces += max;

          if (id >= puzzle.getNumberOfShapes())
            xmlError(sh, "the shape ids must be for valid shapes");

          // every part operation finds a shape's one part by its id
          for (const auto & part : parts)
            if (part->shapeId == id)
              xmlError(sh, "a shape can be listed only once in a problem");

          if (grp)
          {
            parts.push_back(std::make_unique<part_c>(id, min, max, grp));
          }
          else
          {
            /* OK we have 2 ways to specify groups for pieces, either
             * a group attribute in the tag. Then all pieces are
             * in the given group, or you specify a list of group
             * tags inside the tag. Each of the group tag gives a
             * group and a count
             */
            parts.push_back(std::make_unique<part_c>(id, min, max));

            for (pugi::xml_node gr = sh.first_child(); gr; gr = gr.next_sibling())
            {
              if (gr.type() != pugi::node_element) continue;

              if (std::strcmp(gr.name(), "group") == 0)
              {
                str = gr.attribute("group").value();
                if (!str[0])
                  xmlError(gr, "a group node must have a valid group attribute");
                grp = atoi(str);

                str = gr.attribute("count").value();
                if (!str[0])
                  xmlError(gr, "a group node must have a valid count attribute");
                unsigned int cnt = atoi(str);

                (*parts.rbegin())->addGroup(grp, cnt);
              }
            }
          }
        }
      }
    }
    else if (std::strcmp(nm, "result") == 0)
    {
      str = child.attribute("id").value();
      if (!str[0])
        xmlError(child, "the result node must have an 'id' attribute with content");
      result = atoi(str);
    }
    else if (std::strcmp(nm, "solutions") == 0)
    {
      const size_t curBlock = solutionsBlockIdx++;
      auto it = preloadedSolutions
                    ? preloadedSolutions->find(std::make_pair(problemIdx, curBlock))
                    : preloadedSolutions_t::iterator{};
      if (preloadedSolutions && it != preloadedSolutions->end())
      {
        auto & batch = it->second;
        solutions.reserve(solutions.size() + batch.size());
        for (auto & s : batch)
        {
          if (!s->getAssembly() || s->getAssembly()->placementCount() != pieces)
            xmlError(child, "not the right number of placements in assembly");
          solutions.push_back(std::move(s));
          solutionsRev++;
        }
        preloadedSolutions->erase(it);
      }
      else
      {
        for (pugi::xml_node sol = child.first_child(); sol; sol = sol.next_sibling())
        {
          if (sol.type() != pugi::node_element) continue;

          if (std::strcmp(sol.name(), "solution") == 0) {
            solutions.push_back(std::make_unique<solution_c>(sol, pieces, puzzle.getGridType()));
            solutionsRev++;
          }
        }
      }
    }
    else if (std::strcmp(nm, "stashedAssemblies") == 0)
    {
      for (pugi::xml_node as = child.first_child(); as; as = as.next_sibling())
      {
        if (as.type() != pugi::node_element) continue;

        if (std::strcmp(as.name(), "assembly") == 0)
          resumeData_.pending.push_back(std::make_unique<assembly_c>(as, pieces, puzzle.getGridType()));
      }
    }
    else if (std::strcmp(nm, "bitmap") == 0)
    {
      for (pugi::xml_node pr = child.first_child(); pr; pr = pr.next_sibling())
      {
        if (pr.type() != pugi::node_element) continue;

        if (std::strcmp(pr.name(), "pair") == 0)
        {
          str = pr.attribute("piece").value();
          if (!str[0])
            xmlError(pr, "a pair node must have a piece attribute");
          unsigned int piece = atoi(str);

          str = pr.attribute("result").value();
          if (!str[0])
            xmlError(pr, "a pair node must have a result attribute");
          unsigned int res = atoi(str);

          colorConstraints.insert(piece << 16 | res);
        }
      }
    }
    else if (std::strcmp(nm, "assembler") == 0)
    {
      const char * seqStr = child.attribute("nextSeq").value();
      resumeData_.nextSeq = seqStr[0] ? std::strtoull(seqStr, nullptr, 10) : 0;
      str = child.attribute("version").value();
      if (str[0])
      {
        resumeData_.engine = str;
        resumeData_.state = child.child_value();
      }
    }
  }

  // some post processing after the loading of values

  // if, for whatever reasons the shape is was not right, we reset it to an empty shape
  if (result >= puzzle.getNumberOfShapes())
    result = 0xFFFFFFFF;
}

/************** PROBLEM ****************/

void problem_c::removeShape(unsigned short idx) {

  if (result == idx)
  {
    editProblem();
    result = 0xFFFFFFFF;
  }

  // remove the shape from the part list
  setShapeMaximum(idx, 0);

  /* now check all parts, and the result, if their id is larger
   * than the deleted shape, if so decrement to update the number
   */
  for (unsigned int i = 0; i < parts.size(); i++)
    if (parts[i]->shapeId > idx) parts[i]->shapeId--;

  if (result > idx)
    result--;
}

void problem_c::exchangeShapes(unsigned int shapeId1, unsigned int shapeId2) {

  if (result == shapeId1) result = shapeId2;
  else if (result == shapeId2) result = shapeId1;

  for (unsigned int i = 0; i < parts.size(); i++)
    if (parts[i]->shapeId == shapeId1) parts[i]->shapeId = shapeId2;
    else if (parts[i]->shapeId == shapeId2) parts[i]->shapeId = shapeId1;
}

void problem_c::allowPlacement(unsigned int pc, unsigned int res) {
  bt_assert(pc <= puzzle.colorNumber());
  bt_assert(res <= puzzle.colorNumber());

  if ((pc == 0) || (res == 0))
    return;

  colorConstraints.insert((pc-1) << 16 | (res-1));
}

void problem_c::disallowPlacement(unsigned int pc, unsigned int res) {
  bt_assert(pc <= puzzle.colorNumber());
  bt_assert(res <= puzzle.colorNumber());

  if ((pc == 0) || (res == 0))
    return;

  std::set<uint32_t>::iterator i = colorConstraints.find((pc-1) << 16 | (res-1));
  if (i != colorConstraints.end())
    colorConstraints.erase(i);
}

bool problem_c::placementAllowed(unsigned int pc, unsigned int res) const {
  bt_assert(pc <= puzzle.colorNumber());
  bt_assert(res <= puzzle.colorNumber());

  if (puzzle.colorNumber() == 0)
    return true;

  return (pc == 0) || (res == 0) || (colorConstraints.find((pc-1) << 16 | (res-1)) != colorConstraints.end());
}


void problem_c::exchangeParts(unsigned int partId1, unsigned int partId2) {
  bt_assert(partId1 < parts.size());
  bt_assert(partId2 < parts.size());

  if (partId1 == partId2) return;

  /* a search that could be continued has the parts in their old order, in its
   * matrix and in its saved state: start over, as after any other change */
  if (solveState == SS_SOLVING && canStartSolving())
    removeAllSolutions();

  if (partId1 > partId2) {
    unsigned int s = partId1;
    partId1 = partId2;
    partId2 = s;
  }

  unsigned int p1Start;
  unsigned int p2Start;
  unsigned int p1Count;
  unsigned int p2Count;

  p1Start = p2Start = 0;

  for (unsigned int i = 0; i < partId1; i++)
    p1Start += parts[i]->max;

  for (unsigned int i = 0; i < partId2; i++)
    p2Start += parts[i]->max;

  p1Count = parts[partId1]->max;
  p2Count = parts[partId2]->max;

  bt_assert(p1Start+p1Count == p2Start);

  std::swap(parts[partId1], parts[partId2]);

  /* this vector holds the target position of all the involved piece
   * as long as its not in the order 0, 1, 2, ... some pieces must be exchanged
   */
  std::vector<unsigned int>pos;

  pos.resize(p1Count+p2Count);

  for (unsigned int i = 0; i < p1Count; i++)
    pos[i] = p2Count+i;
  for (unsigned int i = 0; i < p2Count; i++)
    pos[p1Count+i] = i;

  for (unsigned int i = 0; i < p1Count+p2Count-1; i++)
    if (pos[i] != i) {

      // search for i
      unsigned int j = i+1;
      while ((j < p1Count+p2Count) && (pos[j] != i)) j++;

      bt_assert(j < p1Count+p2Count);

      for (unsigned int s = 0; s < solutions.size(); s++)
        solutions[s]->exchangeShape(p1Start+i, p1Start+j);
      for (auto & a : resumeData_.pending)
        a->exchangeShape(p1Start+i, p1Start+j);

      pos[j] = pos[i];
      // normally we would also need pos[i] = i; but as we don't touch that field any more let's save that operation
    }
}

void problem_c::setResultId(unsigned int shape)
{
  bt_assert(shape < puzzle.getNumberOfShapes());

  if (shape != result)
  {
    removeAllSolutions();
    result = shape;
  }
}

void problem_c::clearResult(void)
{
  removeAllSolutions();
  result = 0xFFFFFFFF;
}

unsigned int problem_c::getResultId(void) const {
  bt_assert(result < puzzle.getNumberOfShapes());
  return result;
}
bool problem_c::resultValid(void) const {
  return result < puzzle.getNumberOfShapes();
}

/* get the result shape voxel space */
const voxel_c * getResultShape(const problem_c & problem)
{
  bt_assert(problem.resultValid());
  return problem.getPuzzle().getShape(problem.getResultId());
}

voxel_c * getResultShape(problem_c & problem)
{
  bt_assert(problem.resultValid());
  return problem.getPuzzle().getShape(problem.getResultId());
}

std::shared_ptr<const solverSpec_t> makeSolverSpec(const problem_c & problem)
{
  const puzzle_c & puzzle = problem.getPuzzle();
  auto spec = std::make_shared<solverSpec_t>();

  spec->grid = puzzle.getGridTypeShared();
  spec->shapes.resize(puzzle.getNumberOfShapes());
  auto copy = [&](unsigned int shapeId) {
    if (!spec->shapes[shapeId])
      spec->shapes[shapeId].reset(spec->grid->getVoxel(*puzzle.getShape(shapeId)));
  };

  for (unsigned int i = 0; i < problem.getNumberOfParts(); i++) {
    solverPart_t part;
    part.shapeId = problem.getShapeIdOfPart(i);
    part.min = problem.getPartMinimum(i);
    part.max = problem.getPartMaximum(i);
    for (unsigned int g = 0; g < problem.getNumberOfPartGroups(i); g++)
      part.groups.emplace_back(problem.getPartGroupId(i, g), problem.getPartGroupCount(i, g));
    copy(part.shapeId);
    spec->parts.push_back(std::move(part));
  }

  if (problem.resultValid()) {
    spec->result = problem.getResultId();
    copy(spec->result);
  }

  spec->colours = puzzle.colorNumber();
  spec->colourConstraints = problem.getColorConstraints();
  if (problem.maxHolesDefined())
    spec->maxHoles = problem.getMaxHoles();
  spec->rotationModel = problem.getRotationModel();

  return spec;
}

rotationGeometry::model_t rotationModelOf(const problem_c & problem) {
  return problem.getRotationModel().value_or(defaultRotationModel(problem.getRotations()));
}

std::optional<rotationGeometry::model_t> shapeRotationModel(const puzzle_c & puzzle, unsigned int shape) {
  std::optional<rotationGeometry::model_t> found;
  for (unsigned int i = 0; i < puzzle.getNumberOfProblems(); i++) {
    const problem_c & pr = *puzzle.getProblem(i);
    if (!pr.getRotations() || !pr.usesShape(shape))
      continue;
    const rotationGeometry::model_t m = rotationModelOf(pr);
    if (found && (found->play != m.play || found->chamfer != m.chamfer))
      return std::nullopt;
    found = m;
  }
  return found ? found : std::optional<rotationGeometry::model_t>(slideModel);
}

void storeSolveRotationModel(problem_c & problem, const rotationSettings_t & settings) {
  /* records what the solve checks with (rotationSettingsFor): no other
   * pieces, so nothing found is reset */
  if (!problem.getRotationModel())
    problem.adoptRotationModel(settings.model);
  problem.setRotations(true);
}

void problem_c::setShapeMinimum(unsigned int shape, unsigned int count)
{
  bt_assert(shape < puzzle.getNumberOfShapes());

  editProblem();

  unsigned int pieceIdx = 0;

  for (unsigned int id = 0; id < parts.size(); id++) {
    if (parts[id]->shapeId == shape)
    {
      parts[id]->min = count;
      if (parts[id]->min > parts[id]->max)
        setShapeMaximum(shape, count);

      if (count > 0)
      {
        // delete all solutions that have not the required minimum of the pieces
        unsigned int s = 0;
        while (s < solutions.size())
        {
          if (!solutions[s]->getAssembly()->isPlaced(pieceIdx+count-1))
          {
            solutions.erase(solutions.begin()+s);
            solutionsRev++;
          }
          else
          {
            s++;
          }
        }
      }

      return;
    }
    pieceIdx += parts[id]->max;
  }

  // when we get here there is no piece with the required puzzle shape, so add it
  if (count)
  {
    parts.push_back(std::make_unique<part_c>(shape, count, count, 0));

    /* no saved solution places a piece of the new part, which needs count
     * of them: all go, as for a raised minimum above */
    if (!solutions.empty()) {
      solutions.clear();
      solutionsRev++;
    }
  }
}

void problem_c::setShapeMaximum(unsigned int shape, unsigned int count)
{
  bt_assert(shape < puzzle.getNumberOfShapes());

  unsigned int pieceIdx = 0;

  for (unsigned int id = 0; id < parts.size(); id++)
  {
    if (parts[id]->shapeId == shape)
    {
      // remove the shape
      if (count == 0)
      {
        editProblem();

        unsigned int s = 0;

        while (s < solutions.size())
        {
          if (solutions[s]->getAssembly()->isPlaced(pieceIdx))
          {
            solutions.erase(solutions.begin()+s);
            solutionsRev++;
          }
          else
          {
            solutions[s]->removePieces(pieceIdx, parts[id]->max);
            s++;
          }
        }

        parts.erase(parts.begin()+id);

        return;
      }

      // increase the maximum
      if (count > parts[id]->max)
      {
        editProblem();

        for (unsigned int s = 0; s < solutions.size(); s++)
          solutions[s]->addNonPlacedPieces(pieceIdx+parts[id]->max, count-parts[id]->max);
      }
      else if (count < parts[id]->max)  // decrease the maximum
      {
        editProblem();
        // go through all solutions, those solutions that use more
        // than the new max pieces of this shape must be deleted
        //
        // the other solutions may stay, but require some
        // placements removed
        unsigned int s = 0;
        while (s < solutions.size())
        {
          if (solutions[s]->getAssembly()->isPlaced(pieceIdx+parts[id]->max-1))
          {
            // too many pieces placed -> delete solution
            solutions.erase(solutions.begin()+s);
            solutionsRev++;
          }
          else
          {
            solutions[s]->removePieces(pieceIdx+count, parts[id]->max-count);
            s++;
          }
        }
      }

      parts[id]->max = count;
      if (parts[id]->max < parts[id]->min)
        setShapeMinimum(shape, count);

      return;
    }
    pieceIdx += parts[id]->max;
  }

  if (count)
  {
    parts.push_back(std::make_unique<part_c>(shape, 0, count, 0));

    // add new placements, pieces are not placed
    for (unsigned int s = 0; s < solutions.size(); s++)
      solutions[s]->addNonPlacedPieces(pieceIdx, count);
  }
}

unsigned int problem_c::getShapeMinimum(unsigned int shape) const {
  bt_assert(shape < puzzle.getNumberOfShapes());

  for (unsigned int id = 0; id < parts.size(); id++)
    if (parts[id]->shapeId == shape)
      return parts[id]->min;

  return 0;
}

unsigned int problem_c::getShapeMaximum(unsigned int shape) const {
  bt_assert(shape < puzzle.getNumberOfShapes());

  for (unsigned int id = 0; id < parts.size(); id++)
    if (parts[id]->shapeId == shape)
      return parts[id]->max;

  return 0;
}

/* return the number of pieces in the problem (sum of all counts of all shapes */
unsigned int problem_c::getNumberOfPieces(void) const {
  unsigned int result = 0;

  for (unsigned int i = 0; i < parts.size(); i++)
    result += parts[i]->max;

  return result;
}

/* return the shape id of the given shape (index into the shape array of the puzzle */
unsigned int problem_c::getShapeIdOfPart(unsigned int shapeID) const {
  bt_assert(shapeID < parts.size());

  return parts[shapeID]->shapeId;
}

unsigned int problem_c::getPartIdForShape(unsigned int shapeId) const {
  bt_assert(shapeId < puzzle.getNumberOfShapes());

  for (unsigned int i = 0; i < parts.size(); i++)
    if (parts[i]->shapeId == shapeId)
      return i;

  bt_assert(0);
  return 0;
}

bool problem_c::usesShape(unsigned int shape) const {
  if (result == shape)
    return true;

  for (unsigned int i = 0; i < parts.size(); i++)
    if (parts[i]->shapeId == shape)
      return true;

  return false;
}

const voxel_c * problem_c::getPartShape(unsigned int partID) const {
  bt_assert(partID < parts.size());
  return puzzle.getShape(parts[partID]->shapeId);
}

voxel_c * problem_c::getPartShape(unsigned int partID) {
  bt_assert(partID < parts.size());
  return puzzle.getShape(parts[partID]->shapeId);
}

/* return the instance count for one shape of the problem */
unsigned int problem_c::getPartMinimum(unsigned int partID) const {
  bt_assert(partID < parts.size());

  return parts[partID]->min;
}
unsigned int problem_c::getPartMaximum(unsigned int partID) const {
  bt_assert(partID < parts.size());

  return parts[partID]->max;
}

void problem_c::addSolution(assembly_c * assm) {
  bt_assert(assm);
  bt_assert(solveState == SS_SOLVING);

  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  solutions.push_back(std::make_unique<solution_c>(assm, numAssemblies));
  solutionsRev++;
}

void problem_c::addSolution(assembly_c * assm, separation_c * disasm, unsigned int pos) {
  bt_assert(assm);
  bt_assert(solveState == SS_SOLVING);

  std::lock_guard<std::recursive_mutex> guard(solutionMutex);

  // if the given index is behind the number of solutions add at the end
  if (pos < solutions.size())
    solutions.insert(solutions.begin()+pos, std::make_unique<solution_c>(assm, numAssemblies, disasm, numSolutions));
  else
    solutions.push_back(std::make_unique<solution_c>(assm, numAssemblies, disasm, numSolutions));
  solutionsRev++;
}

void problem_c::addSolution(assembly_c * assm, separationInfo_c * disasm, unsigned int pos) {
  bt_assert(assm);
  bt_assert(solveState == SS_SOLVING);

  std::lock_guard<std::recursive_mutex> guard(solutionMutex);

  // if the given index is behind the number of solutions add at the end
  if (pos < solutions.size())
    solutions.insert(solutions.begin()+pos, std::make_unique<solution_c>(assm, numAssemblies, disasm, numSolutions));
  else
    solutions.push_back(std::make_unique<solution_c>(assm, numAssemblies, disasm, numSolutions));
  solutionsRev++;
}

void problem_c::removeAllSolutions(void) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  solutions.clear();
  solutionsRev++;
  // the resume state and pending assemblies belong to the search reset below
  resumeData_.clear();
  assmRaw_.store(nullptr, std::memory_order_release);
  assm.reset();
  solveState = SS_UNSOLVED;
  numAssemblies = 0;
  numSolutions = 0;
  usedTime = 0;
  /* a running solve that starts over (a resume that failed) finds
   * everything from here on with its own mode */
  solveRotationMode = runRotationMode;
  solveRotationModeMixed = false;
}

void problem_c::adoptResults(const problem_c & orig, std::vector<std::unique_ptr<solution_c>> sols) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  bt_assert(solveState == SS_UNSOLVED && solutions.empty() && !assm);
  solutions = std::move(sols);
  solveState = orig.solveState.load();
  numAssemblies = orig.numAssemblies.load();
  numSolutions = orig.numSolutions.load();
  usedTime = orig.usedTime.load();
  solveRotationMode = orig.solveRotationMode;
  runRotationMode = orig.runRotationMode;
  solveRotationModeMixed = orig.solveRotationModeMixed;
}

void problem_c::noteSolveRotationMode(rotationMode_e mode) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  runRotationMode = mode;
  if (solveState == SS_UNSOLVED) {
    solveRotationMode = mode;
    solveRotationModeMixed = false;
  } else if (solveRotationMode && *solveRotationMode != mode)
    solveRotationModeMixed = true;
}

bool problem_c::solvedWithRotationMode(rotationMode_e mode) const {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  return !solveRotationModeMixed && (!solveRotationMode || *solveRotationMode == mode);
}

problem_c::solveRecord_t::solveRecord_t(void) = default;
problem_c::solveRecord_t::~solveRecord_t(void) = default;
problem_c::solveRecord_t::solveRecord_t(solveRecord_t &&) noexcept = default;
problem_c::solveRecord_t & problem_c::solveRecord_t::operator=(solveRecord_t &&) noexcept = default;

bool problem_c::solveRecord_t::empty(void) const {
  return solutions.empty() && !assm && resume.empty() &&
         solveState == SS_UNSOLVED && numAssemblies == 0 && numSolutions == 0 && usedTime == 0;
}

namespace {
  size_t solveBytes(const std::vector<std::unique_ptr<solution_c>> & solutions,
                    const resumeData_t & resume, const assembler_c * assm) {
    size_t bytes = resume.state.capacity() + resume.engine.capacity() +
                   (solutions.capacity() + resume.pending.capacity()) * sizeof(void *);
    for (const auto & s : solutions)
      bytes += s->memoryBytes();
    for (const auto & a : resume.pending)
      bytes += a->memoryBytes();
    if (assm)
      bytes += assm->memoryBytes();
    return bytes;
  }
}

size_t problem_c::solveRecord_t::memoryBytes(void) const {
  return sizeof(*this) + solveBytes(solutions, resume, assm.get());
}

size_t problem_c::solveRecordBytes(void) const {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  return sizeof(solveRecord_t) + solveBytes(solutions, resumeData_, assm.get());
}

void problem_c::swapSolveRecord(solveRecord_t & r) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  solutions.swap(r.solutions);
  solutionsRev++;
  assm.swap(r.assm);
  assmRaw_.store(assm.get(), std::memory_order_release);
  std::swap(resumeData_, r.resume);
  r.solveState = solveState.exchange(r.solveState);
  r.numAssemblies = numAssemblies.exchange(r.numAssemblies);
  r.numSolutions = numSolutions.exchange(r.numSolutions);
  r.usedTime = usedTime.exchange(r.usedTime);
}

void problem_c::removeSolution(unsigned int sol) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  bt_assert(sol < solutions.size());
  solutions.erase(solutions.begin()+sol);
  solutionsRev++;
}

unsigned int problem_c::removeSolutions(const std::vector<unsigned int> & indices) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  std::vector<bool> gone(solutions.size(), false);
  unsigned int n = 0;
  for (unsigned int i : indices)
    if (i < gone.size() && !gone[i]) {
      gone[i] = true;
      n++;
    }
  if (n == 0)
    return 0;
  size_t kept = 0;
  for (size_t i = 0; i < solutions.size(); i++)
    if (!gone[i]) {
      if (kept != i)
        solutions[kept] = std::move(solutions[i]);
      kept++;
    }
  solutions.resize(kept);
  solutionsRev++;
  return n;
}

void problem_c::stashAssemblies(std::vector<std::unique_ptr<assembly_c>> v) {
  if (v.empty())
    return;
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  for (auto &a : v)
    resumeData_.pending.push_back(std::move(a));
}

std::vector<std::unique_ptr<assembly_c>> problem_c::takeStashedAssemblies(void) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  std::vector<std::unique_ptr<assembly_c>> out;
  out.swap(resumeData_.pending);

  /* An assembly needs exactly one placement per piece: everything that reads
   * it indexes its placements by piece number without a bounds check. One
   * that does not fit can only describe some other piece list, so it is
   * dropped here rather than handed to the disassembler and then saved as a
   * solution.
   */
  const unsigned int pieces = getNumberOfPieces();
  std::erase_if(out, [pieces](const std::unique_ptr<assembly_c> & a) {
    return a->placementCount() != pieces;
  });

  return out;
}

std::unique_ptr<assembler_c> problem_c::takeAssembler(void) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  assmRaw_.store(nullptr, std::memory_order_release);
  return std::move(assm);
}

void problem_c::installAssembler(std::unique_ptr<assembler_c> a) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  assm = std::move(a);
  assmRaw_.store(assm.get(), std::memory_order_release);
}

void problem_c::beginSolving(void) {
  if (solveState == SS_SOLVING)
    return;
  if (solveState != SS_UNSOLVED)
    bt_te("problem_c::beginSolving: requires SS_UNSOLVED or SS_SOLVING");
  if (numAssemblies.load() != 0 || numSolutions.load() != 0)
    bt_te("problem_c::beginSolving: fresh solve requires zero counters");
  solveState = SS_SOLVING;
}

resumeData_t problem_c::cloneResumeData(void) const {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  return resumeData_.clone();
}

void problem_c::setResumeData(resumeData_t data) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  resumeData_ = std::move(data);
}

resumeData_t problem_c::takeResumeData(void) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  resumeData_t out = std::move(resumeData_);
  resumeData_.clear();
  return out;
}

void problem_c::clearResumeData(void) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  resumeData_.clear();
}

void problem_c::discardResumeEngineState(void) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  resumeData_.engine.clear();
  resumeData_.state.clear();
}

assembler_c::errState problem_c::setAssembler(std::unique_ptr<assembler_c> a) {
  if (resumeData_.hasEngineState()) {
    /* Resume path (LIFECYCLE-4): the problem must already be solving.
     * Undecodable state below stays a recoverable error return instead.
     */
    if (solveState != SS_SOLVING)
      bt_te("problem_c::setAssembler: saved assembler state requires SS_SOLVING");

    // if we have some assembler position data, try to load that
    assembler_c::errState err = a->setPosition(resumeData_.state.c_str(), resumeData_.engine.c_str());

    // when we could not load, return with error; see the branches below
    // for what happens to the saved state in each case
    if (err != assembler_c::ERR_NONE) {

      /* A parallel search that was interrupted saves no usable resume point.
       * The partial results that are here came from a search that can only be
       * redone from the start, and keeping them would mean the next run
       * reports all of them a second time. So drop them, and clear the saved
       * state as well so the next solve starts from a clean slate rather than
       * failing on the same unusable data for ever.
       */
      if (err == assembler_c::ERR_CAN_NOT_RESTORE_INTERRUPTED) {
        removeAllSolutions();
        return err;
      }

      /* Any other decode failure (version/syntax) also leaves no resumable
       * search behind, so the saved resume bytes are dropped. Unlike the
       * INTERRUPTED branch above the partial results stay viewable: the
       * state is deliberately left at SS_SOLVING, not UNSOLVED.
       * canStartSolving() then goes false (no assembler, no saved state),
       * so a retry is rejected up front with ERR_CAN_NOT_START instead of
       * failing here again -- and the problem is never left UNSOLVED with
       * nonzero counters and stale resume data, a combination the fresh
       * setAssembler() path below must reject. The next Start resets via
       * removeAllSolutions() and solves from scratch.
       */
      discardResumeEngineState();
      return err;
    }

    // and remove that data
    discardResumeEngineState();

  } else {

    /* Fresh path (LIFECYCLE-4): the problem must be unsolved with zero
     * counters before a new assembler is installed.
     */
    if (solveState != SS_UNSOLVED)
      bt_te("problem_c::setAssembler: fresh assembler requires SS_UNSOLVED");

    // if no data is available for assembler restoration reset counters
    if (numAssemblies.load() != 0 || numSolutions.load() != 0)
      bt_te("problem_c::setAssembler: fresh solve requires zero counters");

    solveState = SS_SOLVING;
  }

  installAssembler(std::move(a));
  return assembler_c::ERR_NONE;
}

void problem_c::setPartGroup(unsigned int partId, unsigned short groupId, unsigned short count) {
  bt_assert(partId < parts.size());

  // not first look, if we already have this group number in our list
  for (unsigned int i = 0; i < parts[partId]->groups.size(); i++)
    if (parts[partId]->groups[i].group == groupId) {

      /* if we change count, change it, if we set count to 0 remove that entry */
      if (count)
        parts[partId]->groups[i].count = count;
      else
        parts[partId]->groups.erase(parts[partId]->groups.begin()+i);
      return;
    }

  // not found add, but only groups not equal to 0
  if (groupId && count)
    parts[partId]->addGroup(groupId, count);
}

unsigned short problem_c::getNumberOfPartGroups(unsigned int partId) const {
  bt_assert(partId < parts.size());

  return parts[partId]->groups.size();
}

unsigned short problem_c::getPartGroupId(unsigned int partId, unsigned int groupId) const {
  bt_assert(partId < parts.size());
  bt_assert(groupId < parts[partId]->groups.size());

  return parts[partId]->groups[groupId].group;
}

unsigned short problem_c::getPartGroupCount(unsigned int partId, unsigned int groupId) const {
  bt_assert(partId < parts.size());
  bt_assert(groupId < parts[partId]->groups.size());

  return parts[partId]->groups[groupId].count;
}

unsigned int problem_c::getPartIdToPieceId(unsigned int pieceId) const {

  unsigned int shape = 0;

  while (shape < parts.size() && pieceId >= parts[shape]->max) {
    pieceId -= parts[shape]->max;
    shape++;
  }

  bt_assert(shape < parts.size());

  return shape;
}

unsigned int problem_c::getPartIndexToPieceId(unsigned int pieceId) const {

  unsigned int shape = 0;

  while (shape < parts.size() && pieceId >= parts[shape]->max) {
    pieceId -= parts[shape]->max;
    shape++;
  }

  bt_assert(shape < parts.size());

  return pieceId;
}

static bool comp_0_assembly(const std::unique_ptr<solution_c> & s1, const std::unique_ptr<solution_c> & s2)
{
  return s1->getAssemblyNumber() < s2->getAssemblyNumber();
}

static bool comp_1_level(const std::unique_ptr<solution_c> & s1, const std::unique_ptr<solution_c> & s2)
{
  return s1->getDisassemblyInfo() && s2->getDisassemblyInfo() &&
      (s1->getDisassemblyInfo()->compare(s2->getDisassemblyInfo()) < 0);
}

static bool comp_2_moves(const std::unique_ptr<solution_c> & s1, const std::unique_ptr<solution_c> & s2)
{
  return s1->getDisassemblyInfo() && s2->getDisassemblyInfo() &&
      (s1->getDisassemblyInfo()->sumMoves() < s2->getDisassemblyInfo()->sumMoves());
}

static bool comp_3_pieces(const std::unique_ptr<solution_c> & s1, const std::unique_ptr<solution_c> & s2)
{
  return s1->getAssembly()->comparePieces(s2->getAssembly()) > 0;
}


void problem_c::sortSolutions(int by) {
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  solutionsRev++;
  switch (by) {
    case 0: stable_sort(solutions.begin(), solutions.end(), comp_0_assembly); break;
    case 1: stable_sort(solutions.begin(), solutions.end(), comp_1_level   ); break;
    case 2: stable_sort(solutions.begin(), solutions.end(), comp_2_moves   ); break;
    case 3: stable_sort(solutions.begin(), solutions.end(), comp_3_pieces  ); break;
  }
}

void problem_c::piecesChanged(bool tighter)
{
  if (tighter) {
    auto guard = lockSolutions();
    for (auto & s : solutions)
      if (s->getDisassembly() && s->getDisassembly()->sumRotations() > 0)
        s->setDisassembly(nullptr);
  }
  if (searchDependsOnRotationModel())
    makeUnknown();
}

bool problem_c::validRotationModel(const rotationGeometry::model_t & model)
{
  return rotationGeometry::validModel(model);
}

void problem_c::setRotationModel(const rotationGeometry::model_t & model)
{
  if (!validRotationModel(model))
    bt_te("problem_c::setRotationModel: needs 0.001 <= play < 1 and 0 <= bevel < half a cube");
  const rotationGeometry::model_t now = rotationModelOf(*this);
  rotationModel = model;
  if (model.play == now.play && model.chamfer == now.chamfer)
    return;
  /* more play and more bevel only remove material, so turns stay clear */
  piecesChanged(model.play < now.play || model.chamfer < now.chamfer);
}

void problem_c::clearRotationModel(void)
{
  const rotationGeometry::model_t now = rotationModelOf(*this);
  const rotationGeometry::model_t def = defaultRotationModel(rotations);
  rotationModel.reset();
  if (def.play != now.play || def.chamfer != now.chamfer)
    piecesChanged(def.play < now.play || def.chamfer < now.chamfer);
}

unsigned int problem_c::droppedByRotationModel(const rotationGeometry::model_t & model) const
{
  const rotationGeometry::model_t now = rotationModelOf(*this);
  if (!(model.play < now.play || model.chamfer < now.chamfer))
    return 0;
  unsigned int n = 0;
  auto guard = lockSolutions();
  for (const auto & s : solutions) {
    const separation_c * d = s->getDisassembly();
    if (d && d->sumRotations() > 0)
      n++;
  }
  return n;
}

bool problem_c::resetByRotationModel(const rotationGeometry::model_t & model) const
{
  const rotationGeometry::model_t now = rotationModelOf(*this);
  return (model.play != now.play || model.chamfer != now.chamfer) && searchDependsOnRotationModel();
}

void problem_c::adoptPuzzleRotationModel(const std::optional<rotationGeometry::model_t> & model)
{
  if (model && !rotationModel)
    rotationModel = model;
  if (!rotations && !rotationsStated)
    rotations = turnedBefore();
  /* turns found before a model was stored at all were checked for the
   * default of then, the pieces of slides (turnModel came 2026-12-21) */
  if (!rotationModel && turnedBefore())
    rotationModel = slideModel;
}

bool problem_c::turnedBefore(void) const
{
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  bool turned = solveRotationModeMixed || (solveRotationMode && *solveRotationMode != ROTATION_OFF);
  for (const auto & s : solutions)
    turned = turned || s->getPlay() || (s->getDisassembly() && s->getDisassembly()->sumRotations() > 0);
  return turned;
}

bool problem_c::searchDependsOnRotationModel(void) const
{
  std::lock_guard<std::recursive_mutex> guard(solutionMutex);
  if (solveState != SS_SOLVING && solveState != SS_SOLVED)
    return false;
  /* a search without turns finds the same with any pieces */
  return solveRotationModeMixed || !solveRotationMode || *solveRotationMode != ROTATION_OFF;
}

void problem_c::editProblem(void)
{
  if (solveState == SS_SOLVING || solveState == SS_SOLVED)
    makeUnknown();
}

void problem_c::makeUnknown(void)
{
  solveState = SS_UNKNOWN;

  {
    std::lock_guard<std::recursive_mutex> guard(solutionMutex);
    assmRaw_.store(nullptr, std::memory_order_release);
    assm.reset();
    resumeData_.clear();
  }

  numAssemblies = 0;
  numSolutions = 0;
  usedTime = 0;
}
