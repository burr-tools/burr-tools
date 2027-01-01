/* Tests for btui::joinedLines: a comment's hard line breaks (#240). */
#include <catch2/catch_test_macros.hpp>

#include "../src/uicore/commenttext.h"

using btui::joinedLines;

TEST_CASE("a paragraph broken at a width is one line again", "[ui][commenttext]") {
  CHECK(joinedLines("This file contains an example for the piece range feature.\n"
                    "With this feature it is possible to let BurrTools choose the\n"
                    "number of pieces.") ==
        "This file contains an example for the piece range feature. "
        "With this feature it is possible to let BurrTools choose the "
        "number of pieces.");
  // Windows' line ends, and a blank at the end of a line
  CHECK(joinedLines("This file contains an example for the piece range \r\nfeatures of the program.") ==
        "This file contains an example for the piece range features of the program.");
}

TEST_CASE("the author's own breaks stay", "[ui][commenttext]") {
  // the next word would have fitted: not a wrapped line
  const char * verse = "Designed by A. Person\nMade in 1990\nA long line about how the thing comes apart in the end";
  CHECK(joinedLines(verse) == verse);
  // short lines are no paragraph
  const char * list = "red\ngreen\nblue";
  CHECK(joinedLines(list) == list);
  // empty lines, indented lines and items
  const char * mixed = "This is a paragraph that is quite long, long enough to wrap\n"
                       "\n"
                       "Another paragraph that is just about as long as the first is\n"
                       "- an item that starts with a dash, about as long as the rest\n"
                       "  indented under it, and about as long as the others here is\n"
                       "1990: a year\n";
  CHECK(joinedLines(mixed) == mixed);
  CHECK(joinedLines("") == "");
  CHECK(joinedLines("one line") == "one line");
  CHECK(joinedLines("ends with a break\n") == "ends with a break\n");
}

TEST_CASE("a line's length counts characters, not bytes", "[ui][commenttext]") {
  // 46 characters with umlauts, 41 without: "an" (2) would still have fitted
  const char * s = "\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc a line of umlauts\n"
                   "an ordinary line of text that is longer than it";
  CHECK(joinedLines(s) == s);
}
