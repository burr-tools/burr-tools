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
#include <catch2/catch_test_macros.hpp>

#include "uicore/eventlog.h"

#include <algorithm>
#include <string>

using namespace btui;

namespace {
  LogEntry entry(LogCategory c, const std::string & text, long long at = 0) {
    LogEntry e;
    e.category = c;
    e.text = text;
    e.timeMs = at;
    return e;
  }

  int matching(const EventLog & log, const LogFilter & f) {
    return int(std::count_if(log.entries().begin(), log.entries().end(), [&](const LogEntry & e) { return log.matches(e, f); }));
  }
}

TEST_CASE("the same entry again raises the last one's count", "[ui][eventlog]") {
  EventLog log;
  const auto a = log.add(entry(LogCategory::Input, "Click", 10));
  const auto b = log.add(entry(LogCategory::Input, "Click", 20));
  CHECK_FALSE(a.folded);
  CHECK(b.folded);
  CHECK(a.id == b.id);
  REQUIRE(log.entries().size() == 1);
  CHECK(log.entries().back().repeat == 2);
  CHECK(log.entries().back().firstMs == 10);
  CHECK(log.entries().back().timeMs == 20);
  CHECK(log.count(LogCategory::Input) == 2);

  // something else in between, or other details: a line of its own
  log.add(entry(LogCategory::Solver, "Search started"));
  log.add(entry(LogCategory::Input, "Click"));
  LogEntry other = entry(LogCategory::Input, "Click");
  other.details.push_back({ "Position", "3, 4" });
  log.add(other);
  CHECK(log.entries().size() == 4);
  CHECK(log.count(LogCategory::Input) == 4);
  CHECK(log.count(LogCategory::Solver) == 1);
}

TEST_CASE("a pending input is neither shown nor counted, and can go again", "[ui][eventlog]") {
  EventLog log;
  log.add(entry(LogCategory::Solver, "Search 1"));
  LogEntry e = entry(LogCategory::Input, "Click");
  e.effect = LogEffect::Pending;
  const auto id = log.add(e).id;
  log.add(entry(LogCategory::Entities, "S1: +1 voxel"));
  CHECK_FALSE(log.matches(*log.find(id), {}));
  CHECK(log.count(LogCategory::Input) == 0);
  log.amend(id, [](LogEntry & l) { l.effect = LogEffect::Some; });
  CHECK(log.matches(*log.find(id), {}));
  CHECK(log.count(LogCategory::Input) == 1);

  CHECK(log.remove(id));
  CHECK(log.find(id) == nullptr);
  CHECK(log.count(LogCategory::Input) == 0);
  CHECK(log.entries().size() == 2);
  CHECK_FALSE(log.remove(id));
}

TEST_CASE("an input folds once it is known what it did", "[ui][eventlog]") {
  EventLog log;
  const auto press = [&log](LogEffect effect) {
    LogEntry e = entry(LogCategory::Input, "Ctrl+Z");
    e.effect = LogEffect::Pending;
    const auto added = log.add(e);
    CHECK_FALSE(added.folded);
    CHECK_FALSE(log.foldLast());          // not while it is pending
    CHECK(log.amend(added.id, [effect](LogEntry & l) { l.effect = effect; }));
    return log.foldLast();
  };
  CHECK_FALSE(press(LogEffect::Nothing));
  CHECK(press(LogEffect::Nothing));
  CHECK(press(LogEffect::Nothing));
  CHECK_FALSE(press(LogEffect::Some));
  REQUIRE(log.entries().size() == 2);
  CHECK(log.entries().front().repeat == 3);
  CHECK(log.count(LogCategory::Input) == 4);
}

TEST_CASE("amending an entry moves its counts with it", "[ui][eventlog]") {
  EventLog log;
  const auto a = log.add(entry(LogCategory::Entities, "x"));
  CHECK(log.amend(a.id, [](LogEntry & e) {
    e.category = LogCategory::Puzzle;
    e.level = LogLevel::Warning;
    e.id = 99;
  }));
  CHECK(log.count(LogCategory::Entities) == 0);
  CHECK(log.count(LogCategory::Puzzle) == 1);
  CHECK(log.count(LogLevel::Warning) == 1);
  CHECK(log.count(LogLevel::Info) == 0);
  CHECK(log.find(a.id) != nullptr);
  CHECK(log.find(99) == nullptr);
  CHECK_FALSE(log.amend(99, [](LogEntry &) {}));
}

TEST_CASE("what an input did is found under the inputs too", "[ui][eventlog]") {
  EventLog log;
  LogEntry e = entry(LogCategory::Entities, "Shape S1 added");
  e.source = "Click on “New shape”";
  e.byInput = true;
  e.level = LogLevel::Warning;
  const auto id = log.add(e).id;
  log.add(entry(LogCategory::Entities, "Shape S2 added"));
  CHECK(log.count(LogCategory::Entities) == 2);
  CHECK(log.count(LogCategory::Input) == 1);
  CHECK(log.count(LogCategory::Input, LogLevel::Info) == 1);
  CHECK(log.count(LogLevel::Warning) == 1);
  CHECK(log.count(LogLevel::Info) == 1);              // each entry once
  LogFilter f;
  f.categories = LogFilter::bit(LogCategory::Input);
  CHECK(log.matches(*log.find(id), f));
  CHECK_FALSE(log.matches(log.entries().back(), f));
  f.categories = LogFilter::bit(LogCategory::Entities);
  CHECK(log.matches(*log.find(id), f));
  f.categories = LogFilter::bit(LogCategory::Solver);
  CHECK_FALSE(log.matches(*log.find(id), f));
  CHECK(log.remove(id));
  CHECK(log.count(LogCategory::Input) == 0);
}

TEST_CASE("the log's search looks in every part of an entry", "[ui][eventlog]") {
  EventLog log;
  LogEntry e = entry(LogCategory::Input, "Ctrl+Z (Undo)");
  e.effectText = "Shape S3 deleted";
  e.source = "3D view";
  e.details.push_back({ "Command", "edit.undo" });
  log.add(e);
  log.add(entry(LogCategory::Entities, "S3 “Key”: weight 1 → 2"));

  const auto found = [&](const char * search) {
    LogFilter f;
    f.search = search;
    return matching(log, f);
  };
  CHECK(found("") == 2);
  CHECK(found("s3") == 2);
  CHECK(found("S3 DELETED") == 1);           // each word, anywhere
  CHECK(found("edit.undo view") == 1);
  CHECK(found("\"shape s3\"") == 1);
  CHECK(found("\"s3 shape\"") == 0);
  CHECK(found("s3 -deleted") == 1);
  CHECK(found("-s3") == 0);
  CHECK(found("- s3") == 0);                 // a dash alone is a word: "-" is in neither
  CHECK(found("\"weight 1") == 1);           // a quote still being typed
  CHECK(found("undo)Shape") == 0);           // not across two parts
}

TEST_CASE("the log's filter takes categories and levels", "[ui][eventlog]") {
  EventLog log;
  log.add(entry(LogCategory::Entities, "a"));
  log.add(entry(LogCategory::Solver, "b"));
  LogEntry e = entry(LogCategory::Solver, "c");
  e.level = LogLevel::Error;
  log.add(e);
  LogFilter f;
  f.categories = LogFilter::bit(LogCategory::Solver);
  CHECK(matching(log, f) == 2);
  f.levels = LogFilter::bit(LogLevel::Error) | LogFilter::bit(LogLevel::Warning);
  CHECK(matching(log, f) == 1);
  f.categories = LogFilter::bit(LogCategory::Entities);
  CHECK(matching(log, f) == 0);
}

TEST_CASE("a full log lets its oldest inputs go first", "[ui][eventlog]") {
  EventLog log(20);
  log.add(entry(LogCategory::Entities, "first edit"));
  for (int i = 0; i < 19; i++)
    CHECK_FALSE(log.add(entry(LogCategory::Input, "key " + std::to_string(i))).dropped);
  const auto added = log.add(entry(LogCategory::Input, "one more"));
  CHECK(added.dropped);
  CHECK(log.entries().size() == 19);
  CHECK(log.entries().front().text == "first edit");
  CHECK(log.entries()[1].text == "key 2");
  CHECK(log.find(added.id)->text == "one more");
  CHECK(log.count(LogCategory::Input) == 20);    // what happened, kept or not

  // no inputs to give up: the oldest of all
  EventLog edits(10);
  for (int i = 0; i < 11; i++)
    edits.add(entry(LogCategory::Entities, "edit " + std::to_string(i)));
  CHECK(edits.entries().size() == 10);
  CHECK(edits.entries().front().text == "edit 1");
}

TEST_CASE("an entry copies as its line and its details", "[ui][eventlog]") {
  LogEntry e = entry(LogCategory::Input, "Ctrl+Z");
  e.effectText = "no effect";
  e.repeat = 3;
  e.details = { { "Command", "Undo" }, { "Why", "one\ntwo" } };
  CHECK(logEntryText(e, "12:00:01") ==
        "12:00:01  Ctrl+Z -> no effect (3 times)\n    Command: Undo\n    Why: one\n      two");
}
