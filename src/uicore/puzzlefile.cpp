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
#include "puzzlefile.h"

#include "../lib/puzzle.h"

#include "../tools/gzstream.h"

#include <fstream>
#include <memory>
#include <random>
#include <string>

namespace btui {

  /* ogzstream takes a narrow name, so on Windows this has the legacy limitation for paths outside the
   * active code page.
   *
   * Whether the file opened is asked of the stream buffer, not the stream:
   * ogzstream's std::ostream base runs init() after gzstreambase has set
   * badbit for a failed open and resets it to good (the trap openGzFile()
   * documents for reading). `if (!ostr)` therefore never catches an
   * unwritable path -- which is why legacy cb_Save reports such a save as a
   * success.
   *
   * Written to a copy first, beside the file or, in a folder that cannot be
   * written to, in the system's temporary folder, and then copied over the
   * file: a save that fails while writing (a full disk, an error thrown)
   * leaves the previous file as it was, where writing in place had already
   * truncated it. Copied, not renamed over it, so the file stays the same
   * file: a symbolic link to it still points to it, and its permissions,
   * owner, ACLs and other hard links are kept. The copy is removed, unless
   * copying it over failed part way: then it is the only complete one.
   */
  bool writePuzzleFile(const puzzle_c & p, const std::filesystem::path & file) {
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
    // named once it is open, so that a file in the way is not removed; and
    // the stream, declared after, is closed before the copy is removed
    std::filesystem::path tmp;
    Discard discard(tmp);
    std::filesystem::path beside = file;
    beside += ".tmp";
    auto ostr = std::make_unique<ogzstream>(beside.string().c_str());
    if (ostr->rdbuf()->is_open()) {
      tmp = beside;
    } else {
      std::error_code ec;
      std::random_device rd;
      const std::filesystem::path other = std::filesystem::temp_directory_path(ec) /
          (file.filename().string() + "." + std::to_string(rd()) + ".tmp");
      if (ec)
        return false;
      ostr = std::make_unique<ogzstream>(other.string().c_str());
      if (!ostr->rdbuf()->is_open())
        return false;
      tmp = other;
    }
    {
      xmlWriter_c xml(*ostr);
      p.save(xml);
      ostr->close();
      if (!*ostr)
        return false;
      ostr.reset();
    }
    std::ifstream in(tmp, std::ios::binary);
    if (!in)
      return false;
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out)
      return false;                                // the file is untouched
    out << in.rdbuf();
    out.close();
    if (!out || in.bad()) {
      discard.keep = true;
      return false;
    }
    return true;
  }
}
