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
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#ifndef BURRTOOLS_IO_XMPUZZLE_V3_H
#define BURRTOOLS_IO_XMPUZZLE_V3_H

/* Reading and writing the v3 puzzle file format
 * (design/2026-11-22-xml-format-v3.md, design/2026-11-22-xml-format-v3.rnc).
 *
 * The reader is strict: every lexical, structural, referential and
 * geometric rule of the spec (section 5.1) is checked, anything unknown is an
 * error, and a file of another format version is refused as a whole. The writer checks the same rules before it
 * writes, so it never produces a file the reader refuses. */

#include "xmpuzzle_v3_model.h"

#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace v3 {

/** A file that is not a valid v3 document, with what is wrong and, when the
 *  XML gives it, the line. */
class FormatError : public std::runtime_error {
  public:
    explicit FormatError(const std::string & what) : std::runtime_error(what) {}
};

/** Thrown when `<burrtools version="...">` is not `formatVersion`: what() is
 *  a plain user-facing message naming the writer and download URL. */
class NewerFormatError : public FormatError {
  public:
    explicit NewerFormatError(const std::string & what) : FormatError(what) {}
};

/** Where the release that can read a newer file can be had. */
inline constexpr const char * releasesUrl = "https://github.com/burr-tools/burr-tools/releases";

/** The format version this reader reads and this writer writes. There are
 *  no compatible minor versions: a file whose definition (`<burrtools
 *  version>`) has another version is refused, naming the BurrTools that
 *  wrote it and where to get it; a problem's `<results version>` newer than
 *  this one is skipped unread (Problem::skippedResults). A writer that
 *  knows several versions writes the oldest that holds each section. */
inline constexpr const char * formatVersion = "3";
inline constexpr std::uint64_t formatVersionNumber = 3;

/** What kind of puzzle file a buffer holds. */
enum class FileKind {
  V3Standalone,   ///< `<burrtools>` as the root (of any version: read() refuses others)
  V3Wrapped,      ///< `<puzzle version="2">` with a `<burrtools>` child
  Legacy,         ///< anything else: for the v1 to v2 reader
};

/** Tell the kinds apart. Malformed XML counts as Legacy, so that the
 *  legacy reader reports it as before. */
FileKind detect(std::string_view xml);

/** Read a v3 document, standalone or in the v2 envelope. Throws FormatError. */
Document read(std::string_view xml);

/** Check every rule of section 5.1. Throws FormatError. read() calls it; it
 *  is public for producers that want the verdict before writing. */
void validate(const Document & doc);

enum class Envelope {
  V2,           ///< in the `<puzzle version="2">` shell, the default for files
  Standalone,   ///< `<burrtools>` as the root
};

/** Write a document (validating it first, throws FormatError). */
void write(const Document & doc, std::ostream & out, Envelope envelope = Envelope::V2);
std::string write(const Document & doc, Envelope envelope = Envelope::V2);

/** The `<comment>` of the v2 envelope: the upgrade notice and, when the
 *  document has a comment, a sanitized copy of it (section 2.2). */
std::string envelopeNotice(const Document & doc);

} // namespace v3

#endif
