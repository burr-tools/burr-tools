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
#ifndef __UPDATECHECK_H__
#define __UPDATECHECK_H__

#include "versionnumber.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

/* The decision logic of the update check: version strings, the GitHub
 * release response, and whether to check and what to tell the user. Pure
 * functions only -- no network, no GUI, no clock -- so all of it is unit
 * tested; src/gui/updatechecker.cpp supplies the I/O.
 */
namespace updatecheck {

  using versionnumber::MAX_COMPONENT;
  using versionnumber::Version;
  using versionnumber::compareVersions;
  using versionnumber::parseVersion;

  /* "X.Y.Z", with "-pre" for a build made before that release */
  std::string toString(const Version & v);

  /* A version as one int, for the configuration file, which can only store
   * bools and numbers. 0 is reserved for "none"; 0.0.0 is not a release.
   */
  int packVersion(const Version & v);
  std::optional<Version> unpackVersion(int packed);

  inline constexpr const char * LATEST_RELEASE_API =
      "https://api.github.com/repos/burr-tools/burr-tools/releases/latest";

  /* Every URL the update check opens in a browser starts with this. */
  inline constexpr const char * RELEASES_URL_PREFIX =
      "https://github.com/burr-tools/burr-tools/";

  inline constexpr const char * RELEASES_PAGE =
      "https://github.com/burr-tools/burr-tools/releases";

  struct Release {
    std::string tag;       ///< "v0.7.2"
    Version version;       ///< parsed from tag; never isDev
    std::string name;      ///< "BurrTools 0.7.2"; may be empty
    std::string htmlUrl;   ///< validated against RELEASES_URL_PREFIX
    std::string body;      ///< release notes, LF line endings; may be empty
  };

  /* Parses a GitHub "get the latest release" response. On failure the
   * string alternative holds a short, user-presentable reason. html_url
   * is checked here because it is handed to the OS to open: it must start
   * with RELEASES_URL_PREFIX and contain no whitespace, quotes or control
   * characters.
   */
  std::variant<Release, std::string> parseLatestRelease(std::string_view json);

  enum class Mode { Auto, Manual };

  inline constexpr std::int64_t CHECK_INTERVAL_SECONDS = 86400;

  struct Settings {
    bool autoCheckEnabled = true;
    std::int64_t lastCheck = 0;        ///< epoch seconds of the last successful fetch; 0 = never
    std::optional<Version> skipped;    ///< version the user chose to skip
  };

  enum class Gate {
    Fetch,           ///< ask GitHub
    Skip,            ///< do nothing, silently
    UnknownVersion,  ///< manual check of a build whose version cannot be compared
  };

  /* Decided before any request is made. Auto checks run only for release
   * builds with the setting on, at most once per CHECK_INTERVAL_SECONDS;
   * a stored time in the future (the clock moved back) counts as due.
   * Manual checks always fetch if there is a version to compare.
   */
  Gate gate(Mode mode, const std::optional<Version> & installed,
            const Settings & settings, std::int64_t now);

  enum class Outcome { UpdateAvailable, UpToDate, SkippedByUser };

  /* Decided after a successful fetch. A skipped version silences auto
   * checks for exactly that version; a manual check still offers it.
   */
  Outcome evaluate(Mode mode, const Version & installed, const Release & release,
                   const Settings & settings);
}

#endif
