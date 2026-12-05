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
#include "xml.h"

#include <pugixml.hpp>

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>

static void outIndent(std::ostream & s, size_t cnt)
{
  while (cnt > 0)
  {
    s << " ";
    cnt--;
  }
}

static void outString(std::ostream & stream, const std::string & text)
{
  for (unsigned int i = 0; i < text.length(); i++)
    switch (text[i])
    {
      case '>' : stream << "&gt;";   break;
      case '<' : stream << "&lt;";   break;
      case '"' : stream << "&quot;"; break;
      case '&' : stream << "&amp;";  break;
      case '\'': stream << "&apos;"; break;
      default  : stream << text[i];  break;
    }
}

xmlWriter_c::xmlWriter_c(std::ostream & str) : stream(str), state(StBase)
{
  stream << "<?xml version=\"1.0\"?>\n";
}

// cppcheck-suppress exceptThrowInDestructor
xmlWriter_c::~xmlWriter_c(void) noexcept(false)
{
  if (tagStack.size() > 0)
    // cppcheck-suppress exceptThrowInDestructor
    throw xmlWriterException_c("Not all tags were closed");
}

void xmlWriter_c::newTag(const std::string & name)
{
  switch (state)
  {
    case StInTag:
      // when we are inside a tag, we need to finish that one first and go to next line
      stream << ">\n";
      break;
    case StBase:
      // in Base State we don't need to do anything
      break;
    case StInContent:
      throw xmlWriterException_c("Try to add a new node into a node with content...");
      break;
  }

  outIndent(stream, tagStack.size());
  tagStack.push_back(name);
  stream << "<" << name;
  state = StInTag;
}

void xmlWriter_c::newAttrib(const std::string & attrib, const std::string & value)
{
  switch (state)
  {
    case StInTag:
      stream << " " << attrib << "=\"";
      outString(stream, value);
      stream << "\"";
      break;
    case StBase:
    case StInContent:
      throw xmlWriterException_c("Try to add attribute but not in node");
      break;
  }
}

void xmlWriter_c::newAttrib(const std::string & attrib, unsigned long value)
{
  switch (state)
  {
    case StInTag:
      stream << " " << attrib << "=\"" << value << "\"";
      break;
    case StBase:
    case StInContent:
      throw xmlWriterException_c("Try to add attribute but not in node");
      break;
  }
}

void xmlWriter_c::newAttrib(const std::string & attrib, signed long value)
{
  switch (state)
  {
    case StInTag:
      stream << " " << attrib << "=\"" << value << "\"";
      break;
    case StBase:
    case StInContent:
      throw xmlWriterException_c("Try to add attribute but not in node");
      break;
  }
}

void xmlWriter_c::endTag(const std::string & name)
{
  if (tagStack.empty())
    throw xmlWriterException_c("Try to close tag, but no tag is open");

  if (name != *(tagStack.rbegin()))
    throw xmlWriterException_c("Try to close tag with wrong name");

  switch (state)
  {
    case StInTag:
      stream << "/>\n";
      break;
    case StBase:
      outIndent(stream, tagStack.size()-1);
      stream << "</" << name << ">\n";
      break;
    case StInContent:
      stream << "</" << name << ">\n";
      break;
  }

  tagStack.pop_back();
  state = StBase;
}

void xmlWriter_c::addContent(const std::string & text)
{
  switch (state)
  {
    case StInTag:
      stream << ">";
      break;
    case StBase:
      throw xmlWriterException_c("Try to add content to a node, where it is not allowed");
      break;
    case StInContent:
      break;
  }

  state = StInContent;

  outString(stream, text);
}

void xmlWriter_c::addContent(unsigned long val)
{
  switch (state)
  {
    case StInTag:
      stream << ">";
      break;
    case StBase:
      throw xmlWriterException_c("Try to add content to a node, where it is not allowed");
      break;
    case StInContent:
      break;
  }

  state = StInContent;
  stream << val;
}

void xmlWriter_c::addContent(signed long val)
{
  switch (state)
  {
    case StInTag:
      stream << ">";
      break;
    case StBase:
      throw xmlWriterException_c("Try to add content to a node, where it is not allowed");
      break;
    case StInContent:
      break;
  }

  state = StInContent;
  stream << val;
}

std::ostream & xmlWriter_c::addContent(void)
{
  switch (state)
  {
    case StInTag:
      stream << ">";
      break;
    case StBase:
      throw xmlWriterException_c("Try to add content to a node, where it is not allowed");
      break;
    case StInContent:
      break;
  }

  state = StInContent;
  return stream;
}

xmlParserException_c::xmlParserException_c(const std::string & desc)
  : description("Xml Parser Exception : " + desc)
{
}

void xmlLoadBufferInplace(char * data, size_t size, pugi::xml_document & doc, bool fragment)
{
  const unsigned int flags = pugi::parse_default | pugi::parse_ws_pcdata_single |
                             (fragment ? pugi::parse_fragment : 0u);
  const pugi::xml_parse_result res = doc.load_buffer_inplace(data, size, flags);
  if (!res)
    throw xmlParserException_c(res.description());
  if (!fragment && !doc.document_element())
    throw xmlParserException_c("empty XML document");
}

void xmlLoadStream(std::istream & is, pugi::xml_document & doc, std::vector<char> & buf)
{
  buf.clear();
  char chunk[65536];
  while (is)
  {
    is.read(chunk, sizeof(chunk));
    const std::streamsize n = is.gcount();
    if (n > 0)
      buf.insert(buf.end(), chunk, chunk + n);
  }
  if (is.bad())
    throw xmlParserException_c("stream read error");

  xmlLoadBufferInplace(buf.data(), buf.size(), doc, false);
}

void xmlRequireNode(const pugi::xml_node & node, const char * expected)
{
  if (!node || node.type() != pugi::node_element)
    xmlError(node, std::string("expected element <") + (expected ? expected : "") + ">");
  if (expected && expected[0] != '\0' && std::strcmp(node.name(), expected) != 0)
    xmlError(node, std::string("expected <") + expected + ">, got <" + node.name() + ">");
}

[[noreturn]] void xmlError(const pugi::xml_node &, const std::string & desc)
{
  throw xmlParserException_c(desc);
}

std::string xmlText(const pugi::xml_node & node)
{
  std::string text;
  for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
    if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata)
      text += child.value();
  return text;
}

std::string xmlRequireText(const pugi::xml_node & node, const char * desc)
{
  const pugi::xml_node textNode = node.first_child();
  if (!textNode || (textNode.type() != pugi::node_pcdata && textNode.type() != pugi::node_cdata))
    xmlError(node, desc);
  return xmlText(node);
}

std::string xmlDouble(double value) {
  /* the shortest text that reads back as exactly this value, independent
   * of the C locale */
  char buf[32];   // the longest shortest double, "-2.2250738585072014e-308", is 24
  return std::string(buf, std::to_chars(buf, buf + sizeof(buf), value).ptr);
}

bool xmlParseDouble(const std::string & text, double * value) {
  /* the whole text one finite number, as xmlDouble writes them: no leading
   * space, no "inf" or "nan". std::from_chars for double needs macOS 26, so
   * read with a stream pinned to the classic locale */
  if (text.empty() || std::isspace(static_cast<unsigned char>(text[0]))) return false;
  std::istringstream in(text);
  in.imbue(std::locale::classic());
  double v;
  in >> v;
  if (in.fail() || in.peek() != std::char_traits<char>::eof() || !std::isfinite(v)) return false;
  *value = v;
  return true;
}
