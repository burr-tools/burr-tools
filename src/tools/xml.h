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
#ifndef __XML_H__
#define __XML_H__

#include <cstddef>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

namespace pugi {
class xml_document;
class xml_node;
}

/** \file
 * This file contains the XML save writer and pugixml-based load helpers.
 */

/** this exception is thrown by xmlWriter_c, when it is used in a wrong way */
class xmlWriterException_c : public std::exception
{
  private:

    std::string text;

  public:

    xmlWriterException_c(const std::string & txt) : text(txt) {}
    ~xmlWriterException_c() noexcept override = default;

    const char * what(void) const noexcept override { return text.c_str(); }

};

/** a simple class for xml file generation */
class xmlWriter_c
{
  private:

    /** all data is written to this stream
     */
    std::ostream & stream;

    /** the stack of currently open tags */
    std::vector<std::string> tagStack;

    /** the internal state of the writer */
    enum {
      StBase,        ///< right after start
      StInTag,       ///< inside an open tag
      StInContent,   ///< inside a text
    } state;

  public:

    /** open an XML writer, write header */
    xmlWriter_c(std::ostream & str);

    /** all tags must be closed by now, otherwise an exception is thrown */
    ~xmlWriter_c(void) noexcept(false);

    /** start a new tag */
    void newTag(const std::string & name);

    /** \name add an attribute to the current tag.
     *
     * You may only call this function right after newTag, otherwise an exception is thrown.
     */
    //@{
    void newAttrib(const std::string & attrib, const std::string & value);
    void newAttrib(const std::string & attrib, unsigned long value);
    void newAttrib(const std::string & attrib, signed long value);
    void newAttrib(const std::string & attrib, unsigned int value) { newAttrib(attrib, (unsigned long)value); }
    void newAttrib(const std::string & attrib, signed int value)  { newAttrib(attrib, (signed long)value); }
    //@}

    /**
     * ends the current tag and pops it off the tag stack
     * when no content has been written to this tag, the short form is used
     * otherwise a normal end tag is written
     */
    void endTag(const std::string & name);

    /** \name adds text to the content of the current tag */
    //@{
    void addContent(const std::string & text);
    void addContent(unsigned long val);
    void addContent(signed long val);
    void addContent(unsigned int val) { addContent((unsigned long)val); }
    void addContent(signed int val) { addContent((signed long)val); }
    /** get an outstream to output content
     * You may use this stream to write out content if all the other
     * functions are too unhandy.
     * Be careful to not use xml special characters (like <, >, &, and so on) or
     * convert them properly.
     * Also don't use this stream once you called any other function from this class
     * You need to get it again using this function.
     */
    std::ostream & addContent(void);
    //@}
};

/** this class is thrown when XML parsing or puzzle deserialization fails */
class xmlParserException_c : public std::exception
{
  public:

    xmlParserException_c(const std::string & desc);

    ~xmlParserException_c() noexcept override = default;

    const char * what(void) const noexcept override { return description.c_str(); }

  protected:

    /** a message for users as it is, without the technical prefix */
    struct plain_t {};
    xmlParserException_c(const std::string & desc, plain_t) : description(desc) {}

  private:

    std::string description;
};

/** Read all bytes from `is` into `buf` and parse as an XML document in-place
 *  into `doc`. `buf` must outlive `doc`. Throws xmlParserException_c on
 *  malformed or empty XML. */
void xmlLoadStream(std::istream & is, pugi::xml_document & doc, std::vector<char> & buf);

/** Parse a mutable XML buffer in-place into `doc`. `data` must outlive `doc`.
 *  Throws xmlParserException_c on malformed XML (or empty document when
 *  `fragment` is false). */
void xmlLoadBufferInplace(char * data, size_t size, pugi::xml_document & doc, bool fragment = false);

/** Verify `node` is an element node, and if `expected` is non-empty, that its
 *  name matches `expected`. Throws xmlParserException_c otherwise. */
void xmlRequireNode(const pugi::xml_node & node, const char * expected);

/** Throw xmlParserException_c with `desc`. */
[[noreturn]] void xmlError(const pugi::xml_node & node, const std::string & desc);

/** Return the text content of `node`: all its pcdata and cdata children
 *  joined, since an XML comment or a CDATA section splits the text into
 *  several nodes (pugixml's child_value() returns only the first). Empty if
 *  there is none. */
std::string xmlText(const pugi::xml_node & node);

/** Like xmlText(), but requires the first child of `node` to be a pcdata or
 *  cdata node. Throws xmlParserException_c otherwise. */
std::string xmlRequireText(const pugi::xml_node & node, const char * desc);

/** A double for an attribute: the shortest text of 10 to 17 significant
 *  digits that reads back exactly (0.081, not 0.081000000000000003), since
 *  turns are certified at the exact value; the classic locale keeps the
 *  decimal point. */
std::string xmlDouble(double value);

/** Read what xmlDouble wrote: false unless the whole text is one number. */
bool xmlParseDouble(const std::string & text, double * value);

#endif
