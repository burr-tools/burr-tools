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
#ifndef BTQT_LOGEVENT_H
#define BTQT_LOGEVENT_H

#include "../uicore/eventlog.h"

#include <QList>
#include <QString>

/* The log for code that cannot include app.h (it includes the controllers),
 * as reportInternalError() is for errors: what a controller did that the
 * document's signals do not tell -- a solver run, a file written -- goes
 * here with its details. Without an App (a test of one controller) nothing
 * is kept. */
struct LogLine {
  QString name, value;
};

/* returns the entry, for logDetail(); 0 when there is no log */
int logEvent(btui::LogCategory category, const QString & text, const QList<LogLine> & details = {},
             btui::LogLevel level = btui::LogLevel::Info);
/* one more detail of an entry made earlier: a run's start learns how it ended */
void logDetail(int entry, const QString & name, const QString & value);
/* the entry just made changed the puzzle for good: it is no undo step. The
 * next undo, which takes back something else or nothing, says so. */
void logNoUndo(int entry);

class LogController;

/* While one lives, what is logged names no input as its cause: for what
 * goes on by itself and ends whenever it does -- a search, an export -- at a
 * timer or a worker's call, whatever is pressed then. */
class LogInBackground {
public:
  LogInBackground();
  ~LogInBackground();
  LogInBackground(const LogInBackground &) = delete;
  LogInBackground & operator=(const LogInBackground &) = delete;
private:
  LogController * m_log;
};

#endif
