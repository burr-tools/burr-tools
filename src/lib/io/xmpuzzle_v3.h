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

#include <functional>
#include <istream>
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

/** Thrown when the v3 `<puzzle version="...">` is not `formatVersion`: what() is
 *  a plain user-facing message naming the writer and `releasesUrl`. */
class NewerFormatError : public FormatError {
  public:
    explicit NewerFormatError(const std::string & what) : FormatError(what) {}
};

/** Where the release that can read a newer file can be had. Always this
 *  link, never one from a file: files get passed around, and one must not
 *  be able to send users to a fake download. */
inline constexpr const char * releasesUrl = "https://github.com/burr-tools/burr-tools/releases/";

/** The format version this reader reads and this writer writes. There are
 *  no compatible minor versions or per-section versions: a file whose
 *  `<puzzle version>` has another version is refused as a whole, naming
 *  the BurrTools that wrote it and where to get it. */
inline constexpr const char * formatVersion = "3";

/** Whether a root `<puzzle>` of this version is for this reader: 1 and 2 are
 *  the older formats', any other is this one's or a later one's (which read()
 *  refuses). */
inline bool isV3Version(std::string_view v) { return !v.empty() && v != "1" && v != "2"; }

/** What kind of puzzle file a buffer holds. */
enum class FileKind {
  V3Standalone,   ///< `<puzzle>` as the root, of a version isV3Version() takes
  V3Wrapped,      ///< `<puzzle version="2">` with a `<puzzle>` child
  Legacy,         ///< anything else: for the v1 to v2 reader
};

/** Tell the kinds apart. Malformed XML counts as Legacy, so that the
 *  legacy reader reports it as before. */
FileKind detect(std::string_view xml);

/** For the message of a v3 file that did not load: when its `<generator>` says
 *  that a BurrTools of a later release than `installed` wrote it, a sentence
 *  naming that version and `releasesUrl`, else "". `start` is the file's text
 *  up to `</meta>` or further. Development builds count as the release they
 *  come after. */
std::string newerWriterHint(std::string_view start, std::string_view installed);

/** Read a v3 document, standalone or in the v2 envelope. Throws FormatError. */
Document read(std::string_view xml);

/** Callback invoked for each parsed and validated solution during readStreaming().
 *  `docHeader` holds the validated `<meta>`, `<grid>`, `<colors>`, `<shapes>`,
 *  and the problems parsed up through `problemIndex` (with `Problem::solutions`
 *  empty). */
using SolutionConsumer = std::function<void(const Document & docHeader, size_t problemIndex, Solution && sol)>;

/** Read a v3 document from a stream, streaming `<solutions>` inside `<results>`
 *  in chunks of roughly `targetChunk` bytes. `initial` holds any prefix bytes
 *  already read from `in`. Returns the validated Document with
 *  `Problem::solutions` empty for each problem whose solutions were streamed
 *  via `onSolution`. */
Document readStreaming(std::string_view initial,
                       std::istream & in,
                       size_t targetChunk,
                       const SolutionConsumer & onSolution);

/** Check every rule of section 5.1. Throws FormatError. read() calls it; it
 *  is public for producers that want the verdict before writing. */
void validate(const Document & doc);

enum class Envelope {
  V2,           ///< in the `<puzzle version="2">` shell, the default for files
  Standalone,   ///< `<puzzle version="3">` as the root
};

/** Write a document (validating it first, throws FormatError). */
void write(const Document & doc, std::ostream & out, Envelope envelope = Envelope::V2);
std::string write(const Document & doc, Envelope envelope = Envelope::V2);

/** Callback returning how many solutions problem `problemIndex` will emit. */
using SolutionCounter = std::function<size_t(size_t problemIndex)>;

/** Callback that emits each solution of problem `problemIndex` in order by
 *  calling `emit(sol)` once per solution. */
using SolutionEmitter = std::function<void(size_t problemIndex, const std::function<void(const Solution &)> & emit)>;

/** Write a document whose problems' solutions are supplied on demand by
 *  `emitSolutions` (with `Problem::solutions` empty in `doc`). Validates the
 *  skeleton before writing and each solution as it is written, producing XML
 *  byte-identical to write(). */
void writeStreaming(const Document & doc,
                    std::ostream & out,
                    const SolutionCounter & solutionCount,
                    const SolutionEmitter & emitSolutions,
                    Envelope envelope = Envelope::V2);

/** The `<comment>` of the v2 envelope: the upgrade notice and, when the
 *  document has a comment, a sanitized copy of it (section 2.2). */
std::string envelopeNotice(const Document & doc);

} // namespace v3

#endif
