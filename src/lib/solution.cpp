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

#include <pugixml.hpp>
#include <cstring>
#include <stdlib.h>

#include <atomic>

namespace {

// solution_c::changeCount()
std::atomic<uint64_t> changes{0};

bool validPlay(const solutionPlay_t & p) {
  return p.lower >= 0 && p.lower <= p.upper && p.upper < 1 && p.bevel >= 0 &&
         (!p.hasBevel || (p.bevelLower >= 0 && p.bevelLower <= p.bevelUpper && p.bevelUpper < 0.5 &&
                          p.bevelPlay > 0 && p.bevelPlay < 1));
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

solution_c::solution_c(const pugi::xml_node & node, unsigned int pieces, const gridType_c * gt) :
  assembly(nullptr), tree(nullptr), treeInfo(nullptr), assemblyNum(0), solutionNum(0)
{
  xmlRequireNode(node, "solution");

  const char * str = node.attribute("asmNum").value();
  if (str[0])
    assemblyNum = atoi(str);

  str = node.attribute("solNum").value();
  if (str[0])
    solutionNum = atoi(str);

  {
    const std::string upper = node.attribute("playUpper").value();
    const std::string lower = node.attribute("playLower").value();
    const std::string bevel = node.attribute("playBevel").value();
    if (upper.length() || lower.length() || bevel.length()) {
      solutionPlay_t p;
      const std::string bUpper = node.attribute("bevelUpper").value();
      const std::string bLower = node.attribute("bevelLower").value();
      const std::string bPlay = node.attribute("bevelPlay").value();
      p.hasBevel = bUpper.length() || bLower.length() || bPlay.length();
      if (!xmlParseDouble(upper, &p.upper) || !xmlParseDouble(lower, &p.lower) ||
          !xmlParseDouble(bevel, &p.bevel) ||
          (p.hasBevel && (!xmlParseDouble(bUpper, &p.bevelUpper) || !xmlParseDouble(bLower, &p.bevelLower) ||
                          !xmlParseDouble(bPlay, &p.bevelPlay))) ||
          !validPlay(p))
        xmlError(node, "playUpper, playLower and playBevel must all be given, "
                       "with 0 <= playLower <= playUpper < 1 and playBevel >= 0; bevelUpper, bevelLower and "
                       "bevelPlay all or none, with 0 <= bevelLower <= bevelUpper < 0.5 and 0 < bevelPlay < 1");
      play = p;
    }
  }

  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
  {
    if (child.type() != pugi::node_element) continue;

    const char * nm = child.name();
    if (std::strcmp(nm, "assembly") == 0)
    {
      assembly = std::make_unique<assembly_c>(child, pieces, gt);
    }
    else if (std::strcmp(nm, "separation") == 0)
    {
      if (!assembly)
        xmlError(child, "an assembly must always be before a separation in a solution");

      // find the number of really placed pieces
      unsigned int pl = 0;
      for (unsigned int i = 0; i < assembly->placementCount(); i++)
        if (assembly->isPlaced(i))
          pl++;
      tree = std::make_unique<separation_c>(child, pl);
      if (!orientationsValid(tree.get(), gt->getSymmetries()->getNumTransformationsMirror()))
        xmlError(child, "piece orientation out of range for the grid");
    }
    else if (std::strcmp(nm, "separationInfo") == 0)
    {
      treeInfo = std::make_unique<separationInfo_c>(child);
    }
  }

  if (!assembly)
    xmlError(node, "no assembly in solution");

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
}

void solution_c::setDisassembly(std::unique_ptr<separation_c> sep)
{
  changes.fetch_add(1, std::memory_order_relaxed);
  tree = std::move(sep);
  treeInfo.reset();
  play.reset();
}

void solution_c::setPlay(const solutionPlay_t & p)
{
  if (!validPlay(p))
    bt_te("solution_c::setPlay: needs 0 <= lower <= upper < 1 and bevel >= 0, and valid bevel bounds");
  changes.fetch_add(1, std::memory_order_relaxed);
  play = p;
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
  return bytes;
}
