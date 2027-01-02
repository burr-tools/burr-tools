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
#include "updatecheck.h"

#include <nlohmann/json.hpp>

namespace updatecheck {

  std::string toString(const Version & v) {
    return std::to_string(v.vMajor) + "." + std::to_string(v.vMinor) + "." +
           std::to_string(v.vPatch) + (v.isPre ? "-pre" : "");
  }

  int packVersion(const Version & v) {
    return int(v.vMajor * 1000000u + v.vMinor * 1000u + v.vPatch);
  }

  std::optional<Version> unpackVersion(int packed) {
    if (packed <= 0 || packed > 999999999) return std::nullopt;
    Version v;
    v.vMajor = unsigned(packed / 1000000);
    v.vMinor = unsigned(packed / 1000 % 1000);
    v.vPatch = unsigned(packed % 1000);
    return v;
  }

  namespace {

    bool flagSet(const nlohmann::json & j, const char * key) {
      auto it = j.find(key);
      return it != j.end() && it->is_boolean() && it->get<bool>();
    }

    const std::string * stringField(const nlohmann::json & j, const char * key) {
      auto it = j.find(key);
      if (it == j.end() || !it->is_string()) return nullptr;
      return it->get_ptr<const std::string *>();
    }

    bool safeUrl(const std::string & url) {
      if (url.rfind(RELEASES_URL_PREFIX, 0) != 0) return false;
      for (unsigned char c : url)
        if (c <= ' ' || c == 0x7f || c == '"' || c == '\'' || c == '<' ||
            c == '>' || c == '\\' || c == '`')
          return false;
      return true;
    }

    std::string foldCrlf(const std::string & s) {
      std::string out;
      out.reserve(s.size());
      for (size_t i = 0; i < s.size(); i++)
        if (!(s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n'))
          out += s[i];
      return out;
    }
  }

  std::variant<Release, std::string> parseLatestRelease(std::string_view json) {
    nlohmann::json j = nlohmann::json::parse(json.begin(), json.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
      return std::string("the response is not a JSON object");

    if (flagSet(j, "draft") || flagSet(j, "prerelease"))
      return std::string("the latest release is a draft or pre-release");

    const std::string * tag = stringField(j, "tag_name");
    if (!tag) return std::string("the response has no tag_name");

    std::optional<Version> v = parseVersion(*tag);
    if (!v || v->isDev)
      return std::string("the release tag \"" + *tag + "\" is not a version number");

    const std::string * url = stringField(j, "html_url");
    if (!url || !safeUrl(*url))
      return std::string("the release page address is missing or not on GitHub");

    Release r;
    r.tag = *tag;
    r.version = *v;
    r.htmlUrl = *url;
    if (const std::string * name = stringField(j, "name")) r.name = *name;

    auto body = j.find("body");
    if (body != j.end() && !body->is_null()) {
      if (!body->is_string()) return std::string("the release notes are not text");
      r.body = foldCrlf(body->get<std::string>());
    }
    return r;
  }

  Gate gate(Mode mode, const std::optional<Version> & installed,
            const Settings & settings, std::int64_t now) {
    if (mode == Mode::Manual)
      return installed ? Gate::Fetch : Gate::UnknownVersion;

    if (!settings.autoCheckEnabled || !installed || installed->isDev)
      return Gate::Skip;

    std::int64_t elapsed = now - settings.lastCheck;
    if (settings.lastCheck > 0 && elapsed >= 0 && elapsed < CHECK_INTERVAL_SECONDS)
      return Gate::Skip;

    return Gate::Fetch;
  }

  Outcome evaluate(Mode mode, const Version & installed, const Release & release,
                   const Settings & settings) {
    if (compareVersions(release.version, installed) <= 0)
      return Outcome::UpToDate;

    if (mode == Mode::Auto && settings.skipped &&
        compareVersions(*settings.skipped, release.version) == 0)
      return Outcome::SkippedByUser;

    return Outcome::UpdateAvailable;
  }
}
