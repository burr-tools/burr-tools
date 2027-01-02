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
#include "eventlog.h"

#include <algorithm>
#include <numeric>

namespace btui {

  namespace {

    std::string asciiLower(std::string_view s) {
      std::string out(s);
      for (char & c : out)
        if (c >= 'A' && c <= 'Z')
          c = char(c - 'A' + 'a');
      return out;
    }

    constexpr size_t gone = size_t(-1);
  }

  bool LogEntry::sameAs(const LogEntry & o) const {
    return category == o.category && level == o.level && text == o.text && source == o.source &&
           byInput == o.byInput && effect == o.effect && effectText == o.effectText && details == o.details && undone == o.undone;
  }

  EventLog::EventLog(size_t capacity, Fold fold) :
    m_capacity(std::max<size_t>(capacity, 1)), m_fold(fold ? std::move(fold) : Fold(asciiLower)) {}

  void EventLog::tally(const LogEntry & e, int times) {
    if (e.effect == LogEffect::Pending)
      return;
    m_counts[size_t(e.category)][size_t(e.level)] += times;
    m_levels[size_t(e.level)] += times;
    if (e.byInput && e.category != LogCategory::Input)
      m_counts[size_t(LogCategory::Input)][size_t(LogLevel::Info)] += times;
  }

  long EventLog::count(LogCategory c) const {
    const auto & of = m_counts[size_t(c)];
    return std::accumulate(of.begin(), of.end(), 0L);
  }

  EventLog::Added EventLog::add(LogEntry e) {
    e.repeat = 1;
    e.firstMs = e.timeMs;
    tally(e, 1);
    if (!m_entries.empty() && e.effect != LogEffect::Pending && m_entries.back().sameAs(e)) {
      LogEntry & last = m_entries.back();
      last.repeat++;
      last.timeMs = e.timeMs;
      return { last.id, true, false };
    }
    const bool full = m_entries.size() >= m_capacity;
    if (full)
      dropOld();
    e.id = m_nextId++;
    m_entries.push_back(std::move(e));
    return { m_entries.back().id, false, full };
  }

  /* A tenth goes at once, so that a full log is not worked over at every
   * entry: the oldest inputs, which are the many and say the least, and with
   * too few of those the oldest of all. */
  void EventLog::dropOld(void) {
    const size_t want = std::max<size_t>(1, m_capacity / 10);
    const size_t inputs = size_t(std::count_if(m_entries.begin(), m_entries.end(),
                                               [](const LogEntry & e) { return e.category == LogCategory::Input; }));
    if (inputs < want) {
      m_entries.erase(m_entries.begin(), m_entries.begin() + std::ptrdiff_t(want));
      return;
    }
    size_t left = want;
    std::erase_if(m_entries, [&left](const LogEntry & e) {
      if (left == 0 || e.category != LogCategory::Input)
        return false;
      left--;
      return true;
    });
  }

  size_t EventLog::indexOf(unsigned long long id) const {
    const auto it = std::lower_bound(m_entries.begin(), m_entries.end(), id,
                                     [](const LogEntry & e, unsigned long long i) { return e.id < i; });
    return it != m_entries.end() && it->id == id ? size_t(it - m_entries.begin()) : gone;
  }

  const LogEntry * EventLog::find(unsigned long long id) const {
    const size_t i = indexOf(id);
    return i == gone ? nullptr : &m_entries[i];
  }

  bool EventLog::amend(unsigned long long id, const std::function<void(LogEntry &)> & f) {
    const size_t i = indexOf(id);
    if (i == gone)
      return false;
    LogEntry & e = m_entries[i];
    const int repeat = e.repeat;
    tally(e, -repeat);
    f(e);
    e.id = id;             // not the caller's to change
    e.repeat = repeat;
    tally(e, repeat);
    return true;
  }

  bool EventLog::foldLast(void) {
    if (m_entries.size() < 2)
      return false;
    const LogEntry & last = m_entries.back();
    LogEntry & before = m_entries[m_entries.size() - 2];
    if (last.effect == LogEffect::Pending || !before.sameAs(last))
      return false;
    before.repeat += last.repeat;
    before.timeMs = last.timeMs;
    m_entries.pop_back();
    return true;
  }

  bool EventLog::remove(unsigned long long id) {
    const size_t i = indexOf(id);
    if (i == gone)
      return false;
    tally(m_entries[i], -m_entries[i].repeat);
    m_entries.erase(m_entries.begin() + std::ptrdiff_t(i));
    return true;
  }

  const EventLog::Words & EventLog::words(const std::string & search) const {
    if (m_words.search == search)
      return m_words;
    m_words = {};
    m_words.search = search;
    const std::string s = m_fold(search);
    for (size_t i = 0; i < s.size();) {
      if (s[i] == ' ' || s[i] == '\t') {
        i++;
        continue;
      }
      const bool without = s[i] == '-' && i + 1 < s.size() && s[i + 1] != ' ';
      if (without)
        i++;
      std::string word;
      if (s[i] == '"') {
        const size_t end = std::min(s.find('"', i + 1), s.size());     // a quote still open: to the end
        word = s.substr(i + 1, end - i - 1);
        i = end + 1;
      } else {
        const size_t end = std::min(s.find_first_of(" \t", i), s.size());
        word = s.substr(i, end - i);
        i = end;
      }
      if (!word.empty())
        (without ? m_words.without : m_words.with).push_back(std::move(word));
    }
    return m_words;
  }

  bool EventLog::matches(const LogEntry & e, const LogFilter & f) const {
    if (e.effect == LogEffect::Pending)
      return false;
    const unsigned int in = LogFilter::bit(e.category) | (e.byInput ? LogFilter::bit(LogCategory::Input) : 0);
    if (!(f.categories & in) || !(f.levels & LogFilter::bit(e.level)))
      return false;
    const Words & w = words(f.search);
    if (w.with.empty() && w.without.empty())
      return true;
    // the parts apart by a line end, which no word holds: none is found across two
    std::string all = e.text + '\n' + e.source + '\n' + e.effectText;
    for (const LogDetail & d : e.details)
      all += '\n' + d.name + ' ' + d.value;
    all = m_fold(all);
    const auto has = [&all](const std::string & word) { return all.find(word) != std::string::npos; };
    return std::all_of(w.with.begin(), w.with.end(), has) && std::none_of(w.without.begin(), w.without.end(), has);
  }

  std::string logEntryText(const LogEntry & e, const std::string & time) {
    std::string out = time + "  " + e.text;
    if (!e.effectText.empty())
      out += " -> " + e.effectText;
    if (e.repeat > 1)
      out += " (" + std::to_string(e.repeat) + " times)";
    if (!e.source.empty())
      out += "  [" + e.source + "]";
    for (const LogDetail & d : e.details) {
      out += "\n    " + d.name + ": ";
      for (char c : d.value) {
        out += c;
        if (c == '\n')
          out += "      ";
      }
    }
    return out;
  }
}
