#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "tools/xml.h"

#include <pugixml.hpp>

#include <sstream>
#include <string>
#include <vector>

namespace {

/* run a writer over a scratch stream and hand back what it produced */
std::string written(void (*build)(xmlWriter_c &)) {
  std::ostringstream out;
  {
    xmlWriter_c xml(out);
    build(xml);
  }
  return out.str();
}

bool contains(const std::string & haystack, const std::string & needle) {
  return haystack.find(needle) != std::string::npos;
}

} // namespace

TEST_CASE("xml writer: an empty tag uses the short form", "[xml][writer]") {
  std::string doc = written([](xmlWriter_c & xml) {
    xml.newTag("puzzle");
    xml.endTag("puzzle");
  });

  /* no content was written, so the writer should emit the self-closing form
     rather than an open/close pair */
  REQUIRE(contains(doc, "<puzzle"));
  REQUIRE_FALSE(contains(doc, "</puzzle>"));
}

TEST_CASE("xml writer: a tag with content uses the long form", "[xml][writer]") {
  std::string doc = written([](xmlWriter_c & xml) {
    xml.newTag("comment");
    xml.addContent(std::string("hello"));
    xml.endTag("comment");
  });

  REQUIRE(contains(doc, "<comment>"));
  REQUIRE(contains(doc, "hello"));
  REQUIRE(contains(doc, "</comment>"));
}

TEST_CASE("xml writer: tags nest in the order they were opened", "[xml][writer]") {
  std::string doc = written([](xmlWriter_c & xml) {
    xml.newTag("outer");
    xml.newTag("inner");
    xml.addContent(std::string("x"));
    xml.endTag("inner");
    xml.endTag("outer");
  });

  const size_t outerOpen = doc.find("<outer");
  const size_t innerOpen = doc.find("<inner");
  const size_t innerClose = doc.find("</inner>");
  const size_t outerClose = doc.find("</outer>");

  REQUIRE(outerOpen != std::string::npos);
  REQUIRE(innerOpen != std::string::npos);
  REQUIRE(innerClose != std::string::npos);
  REQUIRE(outerClose != std::string::npos);

  /* strictly nested, not interleaved */
  REQUIRE(outerOpen < innerOpen);
  REQUIRE(innerOpen < innerClose);
  REQUIRE(innerClose < outerClose);
}

TEST_CASE("xml writer: attributes carry their values", "[xml][writer]") {
  std::string doc = written([](xmlWriter_c & xml) {
    xml.newTag("shape");
    xml.newAttrib("name", std::string("piece one"));
    xml.newAttrib("count", (unsigned int)7);
    xml.newAttrib("offset", (signed int)-3);
    xml.endTag("shape");
  });

  REQUIRE(contains(doc, "name=\"piece one\""));
  REQUIRE(contains(doc, "count=\"7\""));
  REQUIRE(contains(doc, "offset=\"-3\""));
}

TEST_CASE("xml writer: all five special characters are escaped in content", "[xml][writer][escape]") {
  std::string doc = written([](xmlWriter_c & xml) {
    xml.newTag("t");
    xml.addContent(std::string("<&>\"'"));
    xml.endTag("t");
  });

  REQUIRE(contains(doc, "&lt;"));
  REQUIRE(contains(doc, "&amp;"));
  REQUIRE(contains(doc, "&gt;"));
  REQUIRE(contains(doc, "&quot;"));
  REQUIRE(contains(doc, "&apos;"));

  const size_t body = doc.find("<t>");
  REQUIRE(body != std::string::npos);
  const size_t close = doc.find("</t>", body);
  REQUIRE(close != std::string::npos);
  const std::string tail = doc.substr(body + 3, close - (body + 3));
  REQUIRE(tail == "&lt;&amp;&gt;&quot;&apos;");
}

TEST_CASE("xml writer: special characters are escaped in attribute values too", "[xml][writer][escape]") {
  std::string doc = written([](xmlWriter_c & xml) {
    xml.newTag("t");
    xml.newAttrib("v", std::string("a<b&c\"d"));
    xml.endTag("t");
  });

  REQUIRE(contains(doc, "&lt;"));
  REQUIRE(contains(doc, "&amp;"));
  REQUIRE(contains(doc, "&quot;"));
  REQUIRE_FALSE(contains(doc, "v=\"a<b&c\"d\""));
}

TEST_CASE("xml writer: leaving a tag open throws on destruction", "[xml][writer]") {
  REQUIRE_THROWS_AS(([]{
    std::ostringstream out;
    xmlWriter_c xml(out);
    xml.newTag("never closed");
  }()), xmlWriterException_c);
}

TEST_CASE("xml writer: closing a tag with the wrong name throws", "[xml][writer]") {
  REQUIRE_THROWS_AS(([]{
    std::ostringstream out;
    xmlWriter_c xml(out);
    xml.newTag("outer");
    try {
      xml.endTag("wrong");
    }
    catch (...) {
      xml.endTag("outer");
      throw;
    }
  }()), xmlWriterException_c);
}

TEST_CASE("xml writer: closing a tag when none is open throws", "[xml][writer]") {
  REQUIRE_THROWS_AS(([]{
    std::ostringstream out;
    xmlWriter_c xml(out);
    xml.endTag("puzzle");
  }()), xmlWriterException_c);
}

TEST_CASE("xml parser: loads a document tree and reads attributes and text", "[xml][parser]") {
  std::istringstream in("<?xml version=\"1.0\"?><shape name=\"piece one\" count=\"7\"><b>text</b></shape>");
  pugi::xml_document doc;
  std::vector<char> buf;
  xmlLoadStream(in, doc, buf);

  pugi::xml_node root = doc.document_element();
  REQUIRE(std::string(root.name()) == "shape");
  REQUIRE(std::string(root.attribute("name").value()) == "piece one");
  REQUIRE(std::string(root.attribute("count").value()) == "7");
  REQUIRE(std::string(root.attribute("missing").value()) == "");
  REQUIRE(std::string(root.child("b").child_value()) == "text");
}

TEST_CASE("xml parser: entities in content and attributes are resolved", "[xml][parser][entity]") {
  std::istringstream in("<t attr=\"x&lt;y&#60;z\">a&lt;b&amp;c&gt;d&quot;e&apos;f</t>");
  pugi::xml_document doc;
  std::vector<char> buf;
  xmlLoadStream(in, doc, buf);

  pugi::xml_node root = doc.document_element();
  REQUIRE(std::string(root.attribute("attr").value()) == "x<y<z");
  REQUIRE(std::string(root.child_value()) == "a<b&c>d\"e'f");
}

TEST_CASE("xml parser: entity-only and whitespace-only leaf content are preserved", "[xml][parser][entity]") {
  {
    std::istringstream in("<comment>&lt;&amp;</comment>");
    pugi::xml_document doc;
    std::vector<char> buf;
    xmlLoadStream(in, doc, buf);
    REQUIRE(std::string(doc.document_element().child_value()) == "<&");
  }
  {
    std::istringstream in("<comment>   </comment>");
    pugi::xml_document doc;
    std::vector<char> buf;
    xmlLoadStream(in, doc, buf);
    REQUIRE(std::string(doc.document_element().child_value()) == "   ");
  }
}

TEST_CASE("xml parser: comments, CDATA, DOCTYPE, and PIs are handled", "[xml][parser][prologue]") {
  std::istringstream in(
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
      "<!DOCTYPE puzzle>"
      "<p><!-- a remark --><?target data?><c><![CDATA[a < b & c]]></c></p>");
  pugi::xml_document doc;
  std::vector<char> buf;
  xmlLoadStream(in, doc, buf);

  pugi::xml_node root = doc.document_element();
  REQUIRE(std::string(root.name()) == "p");
  REQUIRE(std::string(root.child("c").child_value()) == "a < b & c");
}

TEST_CASE("xml parser: text split by comments or CDATA is joined", "[xml][parser]") {
  std::istringstream in(
      "<p><a>first<!-- x -->second</a><b>a <![CDATA[<b>]]> c</b><c/><d><e/>text</d></p>");
  pugi::xml_document doc;
  std::vector<char> buf;
  xmlLoadStream(in, doc, buf);

  pugi::xml_node root = doc.document_element();
  REQUIRE(xmlText(root.child("a")) == "firstsecond");
  REQUIRE(xmlText(root.child("b")) == "a <b> c");
  REQUIRE(xmlText(root.child("c")) == "");
  REQUIRE(xmlRequireText(root.child("a"), "need text") == "firstsecond");
  REQUIRE_THROWS_AS(xmlRequireText(root.child("c"), "need text"), xmlParserException_c);
  REQUIRE_THROWS_AS(xmlRequireText(root.child("d"), "need text"), xmlParserException_c);
}

TEST_CASE("xml parser: xmlRequireNode accepts expected tag and rejects others", "[xml][parser]") {
  std::istringstream in("<puzzle/>");
  pugi::xml_document doc;
  std::vector<char> buf;
  xmlLoadStream(in, doc, buf);

  REQUIRE_NOTHROW(xmlRequireNode(doc.document_element(), "puzzle"));
  REQUIRE_THROWS_AS(xmlRequireNode(doc.document_element(), "problem"), xmlParserException_c);
  REQUIRE_THROWS_AS(xmlRequireNode(pugi::xml_node(), "puzzle"), xmlParserException_c);

  try {
    xmlError(doc.document_element(), "bad value");
    FAIL("expected xmlError to throw");
  } catch (const xmlParserException_c & e) {
    REQUIRE_THAT(std::string(e.what()), Catch::Matchers::ContainsSubstring("bad value"));
  }
}

TEST_CASE("xml parser: fragment parsing loads multiple sibling elements", "[xml][parser]") {
  std::string xml = "<a v=\"1\"/><b v=\"2\"/>";
  pugi::xml_document doc;
  xmlLoadBufferInplace(xml.data(), xml.size(), doc, true);

  pugi::xml_node a = doc.first_child();
  REQUIRE(std::string(a.name()) == "a");
  REQUIRE(std::string(a.attribute("v").value()) == "1");
  pugi::xml_node b = a.next_sibling();
  REQUIRE(std::string(b.name()) == "b");
  REQUIRE(std::string(b.attribute("v").value()) == "2");
}

TEST_CASE("xml parser: malformed and empty documents throw xmlParserException_c", "[xml][parser][malformed]") {
  const char * cases[] = {
    "",
    "   \n  ",
    "<a></b>",
    "<a><b></a>",
    "<a><b",
    "<a name=\"unterminated",
    "<a name=\"unterminated></a>",
    "<p><=bad/></p>",
  };

  for (const char * src : cases) {
    std::istringstream in(src);
    pugi::xml_document doc;
    std::vector<char> buf;
    try {
      xmlLoadStream(in, doc, buf);
      FAIL(std::string("expected parse failure for: ") + src);
    }
    catch (const xmlParserException_c & e) {
      REQUIRE(std::string(e.what()).size() > 0);
    }
  }
}
