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
#include "disassembly.h"

#include "voxel.h"

#include "../tools/xml.h"

#include <pugixml.hpp>
#include <algorithm>
#include <string.h>
#include <stdlib.h>
#include <cmath>
#include <numbers>
#include <sstream>
#include <stdexcept>

/* template function to get space separated integer values
 * from a string and enter these into a destination range.
 * Exactly `count` numbers must be present; written at dst[i * stride].
 */
template<typename T>
void getNumbers(const pugi::xml_node & node, const std::string & str, T * dst, size_t count, bool neg_allowed, size_t stride = 1) {

  int val = 0;
  bool gotNum = false;
  bool negative = false;
  size_t idx = 0;

  for (const char * p = str.c_str(); *p; ++p)
  {
    char c = *p;

    if (c == '-' && neg_allowed) {

      // only one - and not number must have been there
      if (negative || gotNum)
        xmlError(node, "too many '-' signs in disassembly number");

      negative = true;

    } else if ((c >= '0') && (c <= '9')) {

      val = val * 10 + c - '0';
      gotNum = true;

    } else if (c == ' ') {

      if (gotNum) {

        if (idx == count)
          xmlError(node, "too many numbers in disassembly");

        if (negative) val = -val;
        dst[idx * stride] = val;
        idx++;
        val = 0;
        gotNum = negative = false;
      }

      if (negative)
        xmlError(node, "only '-' encountered in disassembly");

    } else {

      xmlError(node, "not allowed character in disassembly");

    }
  }

  /* if we have got a last number, enter it
   * this happens, when there is no space at the end of
   * the list of numbers
   */
  if (gotNum) {

    if (idx == count)
      xmlError(node, "too many numbers in disassembly");

    if (negative) val = -val;
    dst[idx * stride] = val;
    idx++;
  }

  // check, if we filled the range
  if (idx != count)
    xmlError(node, "too few number in disassembly");
}

/************************************************************************
 * State
 ************************************************************************/

void state_c::save(xmlWriter_c & xml, unsigned int piecenumber) const
{
  xml.newTag("state");

  xml.newTag("dx");
  {
    std::ostream & str = xml.addContent();
    for (unsigned int ii = 0; ii < piecenumber; ii++)
    {
      str << pos[3 * size_t(ii)];
      if (ii < piecenumber-1)
        str << " ";
    }
  }
  xml.endTag("dx");

  xml.newTag("dy");
  {
    std::ostream & str = xml.addContent();
    for (unsigned int ii = 0; ii < piecenumber; ii++)
    {
      str << pos[3 * size_t(ii) + 1];
      if (ii < piecenumber-1)
        str << " ";
    }
  }
  xml.endTag("dy");

  xml.newTag("dz");
  {
    std::ostream & str = xml.addContent();
    for (unsigned int ii = 0; ii < piecenumber; ii++)
    {
      str << pos[3 * size_t(ii) + 2];
      if (ii < piecenumber-1)
        str << " ";
    }
  }
  xml.endTag("dz");

  xml.endTag("state");
}

state_c::state_c(const pugi::xml_node & node, unsigned int pn)
  : pos(3 * size_t(pn), 0)
{
  xmlRequireNode(node, "state");

  bool has_dx = false, has_dy = false, has_dz = false;

  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
  {
    if (child.type() != pugi::node_element) continue;

    const char * nm = child.name();
    if (std::strcmp(nm, "dx") == 0)
    {
      getNumbers(child, xmlText(child), pos.data(), pn, true, 3);
      has_dx = true;
    }
    else if (std::strcmp(nm, "dy") == 0)
    {
      getNumbers(child, xmlText(child), pos.data() + 1, pn, true, 3);
      has_dy = true;
    }
    else if (std::strcmp(nm, "dz") == 0)
    {
      getNumbers(child, xmlText(child), pos.data() + 2, pn, true, 3);
      has_dz = true;
    }
  }

  if (!has_dx || !has_dy || !has_dz)
    xmlError(node, "disassembly state needs dx, dy and dz subnode");


}

state_c::state_c(const state_c * cpy, unsigned int pn)
  : pos(cpy->pos)
{
  (void)pn;
  bt_assert(pos.size() == 3 * size_t(pn));
  if (cpy->rot)
  {
    rot = std::make_unique<rotData_t>();
    rot->dt = cpy->rot->dt;
    if (cpy->rot->rotation)
      rot->rotation = std::make_unique<stateRotation_t>(*cpy->rot->rotation);
  }
}

state_c::state_c(unsigned int pn)
  : pos(3 * size_t(pn), 0)
{
}

state_c::~state_c() = default;

void state_c::set(unsigned int piece, int x, int y, int z) {
  bt_assert(3 * size_t(piece) < pos.size());
  pos[3 * size_t(piece)] = x;
  pos[3 * size_t(piece) + 1] = y;
  pos[3 * size_t(piece) + 2] = z;
}

void state_c::setTrans(unsigned int piece, unsigned int trans) {
  bt_assert(3 * size_t(piece) < pos.size() && trans < 256);
  if (!rot)
    rot = std::make_unique<rotData_t>();
  if (rot->dt.empty())
    rot->dt.resize(pos.size() / 3, 0);
  rot->dt[piece] = (unsigned char)trans;
}

void state_c::setRotation(const stateRotation_t & r) {
  if (!rot)
    rot = std::make_unique<rotData_t>();
  rot->rotation = std::make_unique<stateRotation_t>(r);
}

bool state_c::pieceRemoved(unsigned int i) const {
  bt_assert(3 * size_t(i) < pos.size());
  return (abs(pos[3 * size_t(i)]) > 10000) ||
         (abs(pos[3 * size_t(i) + 1]) > 10000) ||
         (abs(pos[3 * size_t(i) + 2]) > 10000);
}

/************************************************************************
 * Disassembly
 ************************************************************************/

int disassembly_c::compare(const disassembly_c * s2) const
{
  unsigned int numSeq = std::max(getNumSequences(), s2->getNumSequences());

  for (unsigned int i = 0; i < numSeq; i++) {
    if (getSequenceLength(i) < s2->getSequenceLength(i)) return -1;
    if (getSequenceLength(i) > s2->getSequenceLength(i)) return 1;
  }

  return 0;
}


/************************************************************************
 * Separation
 ************************************************************************/

void separation_c::save(xmlWriter_c & xml, int type) const
{
  xml.newTag("separation");

  switch (type)
  {
    case 0: break;
    case 1: xml.newAttrib("type", "left"); break;
    case 2: xml.newAttrib("type", "removed"); break;
  }

  // first save the pieces array
  xml.newTag("pieces");
  xml.newAttrib("count", (int)pieces.size());

  for (unsigned int ii = 0; ii < pieces.size(); ii++) {
    xml.addContent(pieces[ii]);
    if (ii < pieces.size()-1)
      xml.addContent(" ");
  }

  xml.endTag("pieces");

  // now add all the states
  for (unsigned int jj = 0; jj < states.size(); jj++)
    states[jj].save(xml, pieces.size());

  // finally save the removed and left over part
  // we add an attribute to the node of the subseparations to later distinguish
  // between the removed and the left over separation
  if (removed) removed->save(xml, 2);
  if (left)    left->save(xml, 1);

  xml.endTag("separation");
}

separation_c::separation_c(const pugi::xml_node & node, unsigned int pieceCnt)
{
  xmlRequireNode(node, "separation");

  unsigned int piecenumber = 0;
  unsigned int removedPc = 0, leftPc = 0;

  size_t stateCount = 0;
  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
    if (child.type() == pugi::node_element && std::strcmp(child.name(), "state") == 0)
      stateCount++;
  states.reserve(stateCount);

  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
  {
    if (child.type() != pugi::node_element) continue;

    const char * nm = child.name();
    if (std::strcmp(nm, "pieces") == 0)
    {
      // load the pieces array
      const char * str = child.attribute("count").value();
      if (!str[0])
        xmlError(child, "pieces node needs a 'count' attribute");

      piecenumber = atoi(str);

      if (piecenumber != pieceCnt)
        xmlError(child, "the number of pieces in the count array is not as expected");

      pieces.resize(piecenumber);

      getNumbers(child, xmlRequireText(child, "pieces node requires text content"), pieces.data(), piecenumber, false);
    }
    else if (std::strcmp(nm, "state") == 0)
    {
      if (piecenumber == 0)
        xmlError(child, "there must be a pieces array before the states");

      if (removed || left)
        xmlError(child, "there are states behind the sub separations");

      // get the states
      states.emplace_back(child, piecenumber);
    }
    else if (std::strcmp(nm, "separation") == 0)
    {
      if (states.empty())
        xmlError(child, "there are no state nodes in the separation");

      if (removedPc == 0)
      {
        for (unsigned int i = 0; i < pieceCnt; i++)
          if (states[states.size()-1].pieceRemoved(i))
            removedPc++;
          else
            leftPc++;

        if ((removedPc == 0) || (leftPc == 0))
          xmlError(child, "there need to be pieces in both parts of the tree");
      }

      // get the left and removed subseparation
      const char * str = child.attribute("type").value();
      if (!str[0])
        xmlError(child, "sub-sepatations need to have a type field");

      if (std::strcmp(str, "left") == 0)
      {
        if (left)
          xmlError(child, "more than one left branch in disassembly");
        left = std::make_unique<separation_c>(child, leftPc);
      }
      else if (std::strcmp(str, "removed") == 0)
      {
        if (removed)
          xmlError(child, "more than one removed branch in disassembly");
        removed = std::make_unique<separation_c>(child, removedPc);
      }
      else
        xmlError(child, "subnodes must have either left or removed type");
    }
  }

  if (states.size() == 0)
    xmlError(node, "there are no state nodes in the separation");

  numSequences = (left?left->numSequences:0) + (removed?removed->numSequences:0) + 1;
}

separation_c::separation_c(separation_c * r, separation_c * l, const std::vector<unsigned int> & pcs)
  : pieces(pcs), removed(r), left(l) {
  numSequences = (l?l->numSequences:0) + (r?r->numSequences:0) + 1;
}

separation_c::separation_c(std::unique_ptr<separation_c> r, std::unique_ptr<separation_c> l, const std::vector<unsigned int> & pcs)
  : pieces(pcs), removed(std::move(r)), left(std::move(l)) {
  numSequences = (left?left->numSequences:0) + (removed?removed->numSequences:0) + 1;
}

separation_c::~separation_c() = default;

unsigned int separation_c::sumMoves(void) const {
  bt_assert(states.size());
  unsigned int erg = states.size() - 1;
  if (removed)
    erg += removed->sumMoves();
  if (left)
    erg += left->sumMoves();

  return erg;
}

void separation_c::clearTrans(void) {
  bt_assert(sumRotations() == 0);
  for (auto & st : states)
    st.clearTrans();
  if (removed)
    removed->clearTrans();
  if (left)
    left->clearTrans();
}

void separation_c::shiftPiece(unsigned int name, int dx, int dy, int dz) {
  for (unsigned int i = 0; i < pieces.size(); i++)
    if (pieces[i] == name)
      for (auto & st : states)
        st.set(i, st.getX(i) + dx, st.getY(i) + dy, st.getZ(i) + dz);
  if (removed)
    removed->shiftPiece(name, dx, dy, dz);
  if (left)
    left->shiftPiece(name, dx, dy, dz);
}

unsigned int separation_c::sumRotations(void) const {
  unsigned int erg = 0;
  for (const auto & s : states)
    if (s.getRotation())
      erg++;
  if (removed)
    erg += removed->sumRotations();
  if (left)
    erg += left->sumRotations();

  return erg;
}

void separation_c::addstates(std::vector<state_c> && sts) {
#ifndef NDEBUG
  for (const auto & st : sts)
    bt_assert(st.getPiecenumber() == pieces.size());
#endif
  if (states.empty()) {
    states = std::move(sts);
  } else {
    sts.insert(sts.end(), std::make_move_iterator(states.begin()), std::make_move_iterator(states.end()));
    states = std::move(sts);
  }
}

separation_c::separation_c(const separation_c * cpy)
  : pieces(cpy->pieces), numSequences(cpy->numSequences) {

  states.reserve(cpy->states.size());
  for (unsigned int i = 0; i < cpy->states.size(); i++)
    states.emplace_back(&cpy->states[i], pieces.size());

  if (cpy->left)
    left = std::make_unique<separation_c>(cpy->left.get());

  if (cpy->removed)
    removed = std::make_unique<separation_c>(cpy->removed.get());
}


bool separation_c::containsMultiMoves(void) {
  return (states.size() > 2) ||
    (left && left->containsMultiMoves()) ||
    (removed && removed->containsMultiMoves());
}

int separation_c::movesText2(char * txt, int len) const {

  bt_assert(states.size() > 0);

  int len2 = snprintf(txt, len, "%zu", states.size()-1);

  if (len2+5 > len)
    return len2;

  if (left && left->containsMultiMoves()) {
    snprintf(txt+len2, len-len2, ".");
    len2++;
    len2 += left->movesText2(txt+len2, len-len2);
  }

  if (len2+5 > len)
    return len2;

  if (removed && removed->containsMultiMoves()) {
    snprintf(txt+len2, len-len2, ".");
    len2++;
    len2 += removed->movesText2(txt+len2, len-len2);
  }

  return len2;
}

std::string separation_c::movesText(void) const {
  char buf[256];
  movesText2(buf, sizeof(buf));
  return std::string(buf);
}

void separation_c::exchangeShape(unsigned int s1, unsigned int s2) {

  for (unsigned int i = 0; i < pieces.size(); i++)
    if (pieces[i] == s1) pieces[i] = s2;
    else if (pieces[i] == s2) pieces[i] = s1;

  if (removed)
    removed->exchangeShape(s1, s2);

  if (left)
    left->exchangeShape(s1, s2);
}

unsigned int separation_c::getSequenceLength(unsigned int x) const
{
  if (x == 0)
    return states.size();

  x--;

  if (left)
  {
    if (x < left->numSequences)
      return left->getSequenceLength(x);

    x -= left->numSequences;
  }

  if (removed)
  {
    if (x < removed->numSequences)
      return removed->getSequenceLength(x);
  }

  return 0;
}

unsigned int separation_c::getNumSequences(void) const
{
  return numSequences;
}

void separation_c::removePieces(unsigned int from, unsigned int cnt)
{
  /* for the moment we assume, that none of the removed pieces is actually used
   * in this disassembly, because otherwise the whole solution should have been
   * deleted, so all that is left is to decrease the piece counters
   */

  for (unsigned int i = 0; i < pieces.size(); i++)
  {
    bt_assert(pieces[i] < from || pieces[i] >= from+cnt);

    if (pieces[i] >= from+cnt)
      pieces[i] -= cnt;
  }

  if (left) left->removePieces(from, cnt);
  if (removed) removed->removePieces(from, cnt);

}

void separation_c::addNonPlacedPieces(unsigned int from, unsigned int cnt)
{
  /* increase piece numbers accordingly */
  for (unsigned int i = 0; i < pieces.size(); i++)
    if (pieces[i] >= from)
      pieces[i] += cnt;

  if (left) left->addNonPlacedPieces(from, cnt);
  if (removed) removed->addNonPlacedPieces(from, cnt);
}



/************************************************************************
 * SeparationInfo
 ************************************************************************/

separationInfo_c::separationInfo_c(const pugi::xml_node & node)
{
  xmlRequireNode(node, "separationInfo");

  const std::string str = xmlRequireText(node, "separationInfo requires text content");

  unsigned int num = 0;

  for (const char * p = str.c_str(); *p; ++p) {

    if (*p == ' ') {
      values.push_back(num);
      num = 0;
    }

    if (*p >= '0' && (*p <= '9'))
      num = 10*num + *p - '0';
  }

  values.push_back(num);
  rotations.assign(values.size(), 0);

  // check consistency of the tree (does it end?)

  /* the idea here with the branches counter is used again and again blow but I will
   * explain only here.
   * branches counts the number of _open_ ends that still need to be looked at, so
   * when we encounter a node with a number in it, it _must_ have 2 children and
   * so the number of open branches increases by one. If we come to an and the
   * number of open ends decreases because this branch just ended
   */
  unsigned int branches = 1;
  unsigned int pos = 0;

  while (branches) {
    if (pos >= values.size())
      xmlError(node, "the tree in the disassemblyInformation tag is incomplete");

    if (values[pos])
      branches++;
    else
      branches--;

    pos++;
  }
}

/* this is a simple recursive function to get the separation tree into pre-order */
void separationInfo_c::recursiveConstruction(const separation_c * sep) {
  values.push_back(sep->getMoves()+1);

  unsigned int turns = 0;
  for (unsigned int i = 1; i <= sep->getMoves(); i++)
    if (sep->getState(i)->getRotation())
      turns++;
  rotations.push_back(turns);

  if (sep->getLeft())
    recursiveConstruction(sep->getLeft());
  else {
    values.push_back(0);
    rotations.push_back(0);
  }

  if (sep->getRemoved())
    recursiveConstruction(sep->getRemoved());
  else {
    values.push_back(0);
    rotations.push_back(0);
  }
}

separationInfo_c::separationInfo_c(std::vector<unsigned int> vals, std::vector<unsigned int> rots)
  : values(std::move(vals)), rotations(std::move(rots))
{
  bt_assert(rotations.size() == values.size());
}

bool separationInfo_c::hasTurns(void) const
{
  return std::any_of(rotations.begin(), rotations.end(), [](unsigned int r) { return r > 0; });
}

separationInfo_c::separationInfo_c(const separation_c * sep) {

  recursiveConstruction(sep);
}

void separationInfo_c::save(xmlWriter_c & xml) const
{
  xml.newTag("separationInfo");

  for (unsigned int i = 0; i < values.size(); i++)
  {
    xml.addContent(values[i]);
    if (i < values.size()-1)
      xml.addContent(" ");
  }

  xml.endTag("separationInfo");
}

unsigned int separationInfo_c::sumMoves(void) const {

  unsigned int erg = 0;

  for (unsigned int i = 0; i < values.size(); i++)
    if (values[i])
      erg += (values[i] - 1);

  return erg;
}

int separationInfo_c::movesText2(char * txt, int len, unsigned int idx) const {

  int len2 = snprintf(txt, len, "%u", values[idx]-1);

  if (len2+5 > len)
    return len2;

  idx++;

  if (values[idx] && containsMultiMoves(idx)) {
    snprintf(txt+len2, len-len2, ".");
    len2++;
    len2 += movesText2(txt+len2, len-len2, idx);
  }

  if (len2+5 > len)
    return len2;

  /* skip the left tree the idea is described in the xml node constructor above */
  unsigned int branches = 1;

  while (branches) {
    if (values[idx])
      branches++;
    else
      branches--;
    idx++;
  }

  if (values[idx] && containsMultiMoves(idx)) {
    snprintf(txt+len2, len-len2, ".");
    len2++;
    len2 += movesText2(txt+len2, len-len2, idx);
  }

  return len2;
}

std::string separationInfo_c::movesText(void) const {
  char buf[256];
  movesText2(buf, sizeof(buf), 0);
  return std::string(buf);
}

bool separationInfo_c::containsMultiMoves(unsigned int idx) const {

  unsigned int branches = 1;

  while (branches) {
    if (values[idx] > 2) return true;

    /* see xml::node constructor above for the idea behind this */
    if (values[idx])
      branches++;
    else
      branches--;

    idx++;
  }

  return false;
}

unsigned int separationInfo_c::getSequenceLength(unsigned int x) const
{
  if (x < values.size())
    return values[x];
  else
    return 0;
}

unsigned int separationInfo_c::getNumSequences(void) const
{
  return values.size();
}


size_t separation_c::memoryBytes(void) const {
  size_t bytes = sizeof(*this) + pieces.capacity() * sizeof(unsigned int) +
                 states.capacity() * sizeof(state_c);
  for (const auto & s : states)
    bytes += s.memoryBytes() - sizeof(state_c);
  if (removed) bytes += removed->memoryBytes();
  if (left) bytes += left->memoryBytes();
  return bytes;
}
