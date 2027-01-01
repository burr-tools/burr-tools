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
#ifndef __UPDATECLI_H__
#define __UPDATECLI_H__

#include "httpget.h"

#include <string>

/* The update check without a window, the same in both GUIs. */
namespace updatecheck {

  inline constexpr int FETCH_TIMEOUT_SECONDS = 10;

  /* One-line, user-facing reason for a failed fetch. */
  std::string describeFailure(const HttpResult & r);

  /* `--check-for-updates`: fetch, evaluate as a manual check, print the
   * outcome, and return the process exit code (0 when the check completed, 1
   * when it could not). Exercises the per-platform HTTPS code from a
   * terminal. */
  int runCli(const std::string & installedVersion, const std::string & userAgent);
}

#endif
