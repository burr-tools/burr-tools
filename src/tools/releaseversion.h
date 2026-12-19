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
#ifndef __RELEASEVERSION_H__
#define __RELEASEVERSION_H__

#include <optional>
#include <string>
#include <string_view>

/* BurrTools release versions: parsing git describe's version strings and
 * comparing releases. Used by the update check and by loading a puzzle
 * file that names the version that wrote it.
 */
namespace btversion {

  /* Field names avoid major/minor, which older glibc defines as macros. */
  struct Version {
    unsigned vMajor = 0;
    unsigned vMinor = 0;
    unsigned vPatch = 0;
    bool isDev = false;   ///< commits past the tag, or a dirty worktree
  };

  /* Components are capped so packVersion() fits a 32-bit int. */
  inline constexpr unsigned MAX_COMPONENT = 999;

  /* Accepts "X.Y.Z" with an optional leading "v", optionally followed by
   * git describe's "-N-gHASH" and/or "-dirty" (either makes it a dev
   * version). Anything else -- "temp-64-bit", "0.8.0-unknown", a bare
   * hash -- has no comparable version and yields nullopt.
   */
  std::optional<Version> parseVersion(std::string_view s);

  /* <0, 0, >0 by (major, minor, patch). isDev does not participate: a dev
   * build is compared as the release it was built from.
   */
  int compareVersions(const Version & a, const Version & b);

  /* "X.Y.Z" */
  std::string toString(const Version & v);

  inline constexpr const char * RELEASES_PAGE =
      "https://github.com/burr-tools/burr-tools/releases";

}

#endif
