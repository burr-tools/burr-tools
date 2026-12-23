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
#include "solution.h"

#include "bt_assert.h"
#include "disassembly.h"
#include "assembly.h"

#include "../tools/xml.h"

#include <stdlib.h>

#include <atomic>
#include <cmath>

namespace {

// solution_c::changeCount()
std::atomic<uint64_t> changes{0};

bool validPlay(const solutionPlay_t & p) {
  return p.lower >= 0 && p.lower <= p.upper && p.upper < 1 && p.bevel >= 0 &&
         (!p.hasBevel || (p.bevelLower >= 0 && p.bevelLower <= p.bevelUpper && p.bevelUpper < 0.5 &&
                          p.bevelPlay > 0 && p.bevelPlay < 1));
}

bool validDifficulty(const solutionDifficulty_t & d) {
  for (const solutionDifficulty_t::stage_t & s : d.stages)
    if (!std::isfinite(s.expected) || s.expected < s.moves || !std::isfinite(s.choices) || s.choices < 0)
      return false;
  return !d.stages.empty();
}

/* a whole number of up to nine digits */
bool parseCount(const std::string & text, unsigned int * value) {
  if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos)
    return false;
  *value = unsigned(atoi(text.c_str()));
  return true;
}

/* <difficulty apart="1" turns="0"><stage moves="98" expected="3712.5"
 * choices="13.1" positions="10000" complete="0"/></difficulty>; the parser
 * is on its start tag, and on its end tag after */
solutionDifficulty_t loadDifficulty(xmlParser_c & pars) {
  solutionDifficulty_t d;
  d.apart = pars.getAttributeValue("apart") == "1";
  d.turns = pars.getAttributeValue("turns") == "1";
  while (pars.nextTag() == xmlParser_c::START_TAG) {
    if (pars.getName() == "stage") {
      solutionDifficulty_t::stage_t s;
      if (!parseCount(pars.getAttributeValue("moves"), &s.moves) ||
          !parseCount(pars.getAttributeValue("positions"), &s.positions) ||
          !xmlParseDouble(pars.getAttributeValue("expected"), &s.expected) ||
          !xmlParseDouble(pars.getAttributeValue("choices"), &s.choices))
        pars.exception("a difficulty's stage needs its moves, expected, choices and positions");
      s.complete = pars.getAttributeValue("complete") == "1";
      d.stages.push_back(s);
    }
    pars.skipSubTree();
  }
  if (!validDifficulty(d))
    pars.exception("a difficulty needs a stage, and expected at least the moves in each");
  return d;
}

}

uint64_t solution_c::changeCount(void) {
  return changes.load(std::memory_order_relaxed);
}

solution_c::solution_c(std::unique_ptr<assembly_c> assm, unsigned int assmNum, std::unique_ptr<separation_c> t, unsigned int solNum) :
  assembly(std::move(assm)), tree(std::move(t)), treeInfo(nullptr), assemblyNum(assmNum), solutionNum(solNum) {}

solution_c::solution_c(assembly_c * assm, unsigned int assmNum, separation_c * t, unsigned int solNum) :
  assembly(assm), tree(t), treeInfo(nullptr), assemblyNum(assmNum), solutionNum(solNum) {}

solution_c::solution_c(std::unique_ptr<assembly_c> assm, unsigned int assmNum, std::unique_ptr<separationInfo_c> ti, unsigned int solNum) :
  assembly(std::move(assm)), tree(nullptr), treeInfo(std::move(ti)), assemblyNum(assmNum), solutionNum(solNum) {}

solution_c::solution_c(assembly_c * assm, unsigned int assmNum, separationInfo_c * ti, unsigned int solNum) :
  assembly(assm), tree(nullptr), treeInfo(ti), assemblyNum(assmNum), solutionNum(solNum) {}

solution_c::solution_c(std::unique_ptr<assembly_c> assm, unsigned int assmNum) :
  assembly(std::move(assm)), tree(nullptr), treeInfo(nullptr), assemblyNum(assmNum), solutionNum(0) {}

solution_c::solution_c(assembly_c * assm, unsigned int assmNum) :
  assembly(assm), tree(nullptr), treeInfo(nullptr), assemblyNum(assmNum), solutionNum(0) {}

solution_c::solution_c(solution_c &&) noexcept = default;
solution_c & solution_c::operator=(solution_c &&) noexcept = default;

/* whether every orientation the states of s and its parts record is one
 * of the grid's n */
static bool orientationsValid(const separation_c * s, unsigned int n) {
  if (!s)
    return true;
  for (unsigned int i = 0; i <= s->getMoves(); i++) {
    const state_c * st = s->getState(i);
    if (st->hasTrans())
      for (unsigned int p = 0; p < s->getPieceNumber(); p++)
        if (st->getTrans(p) >= n)
          return false;
  }
  return orientationsValid(s->getLeft(), n) && orientationsValid(s->getRemoved(), n);
}

solution_c::solution_c(xmlParser_c & pars, unsigned int pieces, const gridType_c * gt) :
  assembly(nullptr), tree(nullptr), treeInfo(nullptr), assemblyNum(0), solutionNum(0)
{
  pars.require(xmlParser_c::START_TAG, "solution");

  std::string str;

  str = pars.getAttributeValue("asmNum");
  if (str.length())
    assemblyNum = atoi(str.c_str());

  str = pars.getAttributeValue("solNum");
  if (str.length())
    solutionNum = atoi(str.c_str());

  {
    const std::string upper = pars.getAttributeValue("playUpper");
    const std::string lower = pars.getAttributeValue("playLower");
    const std::string bevel = pars.getAttributeValue("playBevel");
    if (upper.length() || lower.length() || bevel.length()) {
      solutionPlay_t p;
      const std::string bUpper = pars.getAttributeValue("bevelUpper");
      const std::string bLower = pars.getAttributeValue("bevelLower");
      const std::string bPlay = pars.getAttributeValue("bevelPlay");
      p.hasBevel = bUpper.length() || bLower.length() || bPlay.length();
      if (!xmlParseDouble(upper, &p.upper) || !xmlParseDouble(lower, &p.lower) ||
          !xmlParseDouble(bevel, &p.bevel) ||
          (p.hasBevel && (!xmlParseDouble(bUpper, &p.bevelUpper) || !xmlParseDouble(bLower, &p.bevelLower) ||
                          !xmlParseDouble(bPlay, &p.bevelPlay))) ||
          !validPlay(p))
        pars.exception("playUpper, playLower and playBevel must all be given, "
                       "with 0 <= playLower <= playUpper < 1 and playBevel >= 0; bevelUpper, bevelLower and "
                       "bevelPlay all or none, with 0 <= bevelLower <= bevelUpper < 0.5 and 0 < bevelPlay < 1");
      play = p;
    }
  }

  do {
    int state = pars.nextTag();

    if (state == xmlParser_c::END_TAG) break;
    pars.require(xmlParser_c::START_TAG, "");

    if (pars.getName() == "assembly")
    {
      assembly = std::make_unique<assembly_c>(pars, pieces, gt);
      pars.require(xmlParser_c::END_TAG, "assembly");
    }
    else if (pars.getName() == "separation")
    {
      if (!assembly)
        pars.exception("an assembly must always be before a separation in a solution");

      // find the number of really placed pieces
      unsigned int pl = 0;
      for (unsigned int i = 0; i < assembly->placementCount(); i++)
        if (assembly->isPlaced(i))
          pl++;
      tree = std::make_unique<separation_c>(pars, pl);
      if (!orientationsValid(tree.get(), gt->getSymmetries()->getNumTransformationsMirror()))
        pars.exception("piece orientation out of range for the grid");

      pars.require(xmlParser_c::END_TAG, "separation");
    }
    else if (pars.getName() == "separationInfo")
    {
      treeInfo = std::make_unique<separationInfo_c>(pars);
      pars.require(xmlParser_c::END_TAG, "separationInfo");
    }
    else if (pars.getName() == "difficulty")
    {
      difficulty = loadDifficulty(pars);
      pars.require(xmlParser_c::END_TAG, "difficulty");
    }
    else
      pars.skipSubTree();

    pars.require(xmlParser_c::END_TAG, "");

  } while (true);

  pars.require(xmlParser_c::END_TAG, "solution");

  if (!assembly)
    pars.exception("no assembly in solution");

  if (tree && treeInfo)
  {
    treeInfo.reset();
  }
}

void solution_c::save(xmlWriter_c & xml) const
{
  xml.newTag("solution");

  if (assemblyNum) {
    xml.newAttrib("asmNum", assemblyNum);
  }

  if ((tree || treeInfo) && solutionNum)
    xml.newAttrib("solNum", solutionNum);

  if (play) {
    xml.newAttrib("playUpper", xmlDouble(play->upper));
    xml.newAttrib("playLower", xmlDouble(play->lower));
    xml.newAttrib("playBevel", xmlDouble(play->bevel));
    if (play->hasBevel) {
      xml.newAttrib("bevelUpper", xmlDouble(play->bevelUpper));
      xml.newAttrib("bevelLower", xmlDouble(play->bevelLower));
      xml.newAttrib("bevelPlay", xmlDouble(play->bevelPlay));
    }
  }

  assembly->save(xml);

  if (tree) {            tree->save(xml);
  } else if (treeInfo) { treeInfo->save(xml);
  }

  if (difficulty) {
    xml.newTag("difficulty");
    xml.newAttrib("apart", difficulty->apart ? 1 : 0);
    xml.newAttrib("turns", difficulty->turns ? 1 : 0);
    for (const solutionDifficulty_t::stage_t & s : difficulty->stages) {
      xml.newTag("stage");
      xml.newAttrib("moves", s.moves);
      xml.newAttrib("expected", xmlDouble(s.expected));
      xml.newAttrib("choices", xmlDouble(s.choices));
      xml.newAttrib("positions", s.positions);
      xml.newAttrib("complete", s.complete ? 1 : 0);
      xml.endTag("stage");
    }
    xml.endTag("difficulty");
  }

  xml.endTag("solution");
}

solution_c::~solution_c(void) = default;

void solution_c::exchangeShape(unsigned int s1, unsigned int s2)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  if (assembly)
    assembly->exchangeShape(s1, s2);
  if (tree)
    tree->exchangeShape(s1, s2);
}

const disassembly_c * solution_c::getDisassemblyInfo(void) const
{
  if (tree) return tree.get();
  if (treeInfo) return treeInfo.get();
  return 0;
}

disassembly_c * solution_c::getDisassemblyInfo(void)
{
  if (tree) return tree.get();
  if (treeInfo) return treeInfo.get();
  return 0;
}

void solution_c::removeDisassembly(void)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  if (tree)
  {
    if (!treeInfo)
      treeInfo = std::make_unique<separationInfo_c>(tree.get());

    tree.reset();
  }
}

void solution_c::setDisassembly(separation_c * sep)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  tree.reset(sep);
  treeInfo.reset();
  play.reset();
  difficulty.reset();
}

void solution_c::setDisassembly(std::unique_ptr<separation_c> sep)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  tree = std::move(sep);
  treeInfo.reset();
  play.reset();
  difficulty.reset();
}

void solution_c::setPlay(const solutionPlay_t & p)
{
  if (!validPlay(p))
    bt_te("solution_c::setPlay: needs 0 <= lower <= upper < 1 and bevel >= 0, and valid bevel bounds");
  changes.fetch_add(1, std::memory_order_relaxed);
  play = p;
}

unsigned int solutionDifficulty_t::moves(void) const {
  unsigned int n = 0;
  for (const stage_t & s : stages)
    n += s.moves;
  return n;
}

double solutionDifficulty_t::expected(void) const {
  double n = 0;
  for (const stage_t & s : stages)
    n += s.expected;
  return n;
}

bool solutionDifficulty_t::complete(void) const {
  for (const stage_t & s : stages)
    if (!s.complete)
      return false;
  return !stages.empty();
}

double solutionDifficulty_t::feelsLike(unsigned int moves, double expected) {
  return moves == 0 ? 0 : moves * (1 + std::log10(expected / moves));
}

void solution_c::setDifficulty(solutionDifficulty_t d)
{
  if (!validDifficulty(d))
    bt_te("solution_c::setDifficulty: needs a stage, and expected at least the moves in each");
  difficulty = std::move(d);
}

void solution_c::removePieces(unsigned int start, unsigned int count)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  if (assembly)
    assembly->removePieces(start, count);
  if (tree)
    tree->removePieces(start, count);
}

void solution_c::addNonPlacedPieces(unsigned int start, unsigned int count)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  if (assembly)
    assembly->addNonPlacedPieces(start, count);
  if (tree)
    tree->addNonPlacedPieces(start, count);
}


size_t solution_c::memoryBytes(void) const {
  size_t bytes = sizeof(*this);
  if (assembly) bytes += assembly->memoryBytes();
  if (tree) bytes += tree->memoryBytes();
  if (treeInfo) bytes += treeInfo->memoryBytes();
  if (difficulty) bytes += difficulty->stages.capacity() * sizeof(solutionDifficulty_t::stage_t);
  return bytes;
}
