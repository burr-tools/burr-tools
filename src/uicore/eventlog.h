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
#ifndef BTUI_EVENTLOG_H
#define BTUI_EVENTLOG_H

#include <array>
#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

/* What happened in this session, for the log panel: every change to the
 * puzzle, every solver run, every key and click with what it did, and every
 * message. The panel only shows it; the rules -- what folds into one line,
 * what a search finds, what the counters count, what goes first when the log
 * is full -- are here.
 *
 * Nothing here reads a clock: the caller passes the times. */
namespace btui {

  enum class LogCategory { Entities, Puzzle, Solver, File, Input, Messages };
  constexpr int logCategories = 6;

  enum class LogLevel { Info, Warning, Error };
  constexpr int logLevels = 3;

  /* what a key or click did; Unknown for an entry that is none, Pending
   * while its effects are still coming in */
  enum class LogEffect { Unknown, Pending, Some, Nothing };

  /* one line of an entry's details: "Limit", "100" */
  struct LogDetail {
    std::string name;
    std::string value;
    bool operator==(const LogDetail &) const = default;
  };

  struct LogEntry {
    unsigned long long id = 0;       ///< given by the log, ascending
    long long timeMs = 0;            ///< when it happened; of its last repeat
    long long firstMs = 0;           ///< ... and of its first
    LogCategory category = LogCategory::Messages;
    LogLevel level = LogLevel::Info;
    std::string text;
    std::string source;              ///< what caused it: the key or click, the part of the program
    bool byInput = false;            ///< `source` is a key or click: this line is that input's too
    LogEffect effect = LogEffect::Unknown;
    std::string effectText;
    std::vector<LogDetail> details;
    int repeat = 1;                  ///< the times it happened in a row
    bool undone = false;             ///< an edit that an undo took back (a redo clears it)

    /* the same thing again: everything but the times and the count */
    bool sameAs(const LogEntry & o) const;
  };

  struct LogFilter {
    static constexpr unsigned int everything = ~0u;
    unsigned int categories = everything;   ///< a bit per LogCategory (EventLog::matches)
    unsigned int levels = everything;       ///< a bit per LogLevel
    /* Words, each of which an entry has to contain somewhere: its text,
     * source, effect or details. "quotes" keep words together; -word leaves
     * out the entries that contain it. */
    std::string search;

    static constexpr unsigned int bit(LogCategory c) { return 1u << int(c); }
    static constexpr unsigned int bit(LogLevel l) { return 1u << int(l); }
    bool operator==(const LogFilter &) const = default;
  };

  class EventLog {
  public:

    /* how text is compared: made lower case. The default knows ASCII; a
     * front end passes its toolkit's. */
    using Fold = std::function<std::string(std::string_view)>;

    static constexpr size_t defaultCapacity = 20000;

    explicit EventLog(size_t capacity = defaultCapacity, Fold fold = {});

    struct Added {
      unsigned long long id = 0;     ///< the entry it is, or was folded into
      bool folded = false;           ///< it was the last entry again: that one's repeat went up
      bool dropped = false;          ///< the log was full and older entries went (dropOld)
    };
    /* Append an entry; its id is given here. One that says the same as the
     * last entry is folded into it, but not an input still pending. */
    Added add(LogEntry e);

    /* Change an entry in place; false when it is gone. */
    bool amend(unsigned long long id, const std::function<void(LogEntry &)> & f);

    /* The last entry, amended since it was added, folded into the one
     * before when that says the same: true, and the last entry is gone. */
    bool foldLast(void);

    /* Take an entry out again, as if it had never been: an input that turns
     * out to have done nothing worth a line. False when it is gone. */
    bool remove(unsigned long long id);

    const LogEntry * find(unsigned long long id) const;
    const std::deque<LogEntry> & entries(void) const { return m_entries; }

    /* how often something of a category or level happened: repeats count,
     * and what a full log dropped still does; a pending input does not yet.
     * What an input did counts as an input as well (Info), once as an entry. */
    long count(LogCategory c, LogLevel l) const { return m_counts[size_t(c)][size_t(l)]; }
    long count(LogCategory c) const;
    long count(LogLevel l) const { return m_levels[size_t(l)]; }

    /* A pending input matches nothing: it shows once it is known what it did.
     * What an input did is found under its own category and under the inputs. */
    bool matches(const LogEntry & e, const LogFilter & f) const;

  private:

    /* the filter's search taken apart, kept until it changes */
    struct Words {
      std::string search;
      std::vector<std::string> with, without;
    };
    const Words & words(const std::string & search) const;

    void tally(const LogEntry & e, int times);
    void dropOld(void);
    size_t indexOf(unsigned long long id) const;

    size_t m_capacity;
    Fold m_fold;
    std::deque<LogEntry> m_entries;     ///< by id
    unsigned long long m_nextId = 1;
    std::array<std::array<long, logLevels>, logCategories> m_counts{};
    std::array<long, logLevels> m_levels{};
    mutable Words m_words;
  };

  /* an entry as text, for the clipboard: its line, then its details, one a
   * line. `time` is the caller's words for its time. */
  std::string logEntryText(const LogEntry & e, const std::string & time);
}

#endif
