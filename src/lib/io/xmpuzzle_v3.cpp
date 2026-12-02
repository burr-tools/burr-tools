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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "xmpuzzle_v3.h"

#include <pugixml.hpp>

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <numeric>
#include <cstdio>
#include <limits>
#include <locale>
#include <map>
#include <numbers>
#include <set>
#include <sstream>

namespace v3 {

/* ===================================================================== */
/* grids and turns                                                        */
/* ===================================================================== */

namespace {

struct GridInfo {
  GridId id;
  const char * name;
  unsigned int kinds;
  TurnGroup group;
};

constexpr GridInfo grids[] = {
  {GridId::Bricks, "bricks", 1, TurnGroup::O},
  {GridId::TriangularPrism, "triangular-prism", 2, TurnGroup::D6},
  {GridId::RhombicTetrahedra, "rhombic-tetrahedra", 24, TurnGroup::O},
  {GridId::OctahedralTetrahedra, "octahedral-tetrahedra", 10, TurnGroup::O},
  {GridId::Spheres, "spheres", 1, TurnGroup::Quaternion},
};

const GridInfo & info(GridId g)
{
  for (const auto & i : grids)
    if (i.id == g)
      return i;
  throw FormatError("unknown grid");
}

constexpr const char * turnsO[] = {
  "id",
  "x90", "x180", "x270", "y90", "y180", "y270", "z90", "z180", "z270",
  "xy180", "x-y180", "xz180", "x-z180", "yz180", "y-z180",
  "xyz120", "xyz240", "xy-z120", "xy-z240", "x-yz120", "x-yz240", "-xyz120", "-xyz240",
};

constexpr const char * turnsD6[] = {
  "id", "z60", "z120", "z180", "z240", "z300",
  "f0", "f30", "f60", "f90", "f120", "f150",
};

} // namespace

const char * gridName(GridId g) { return info(g).name; }

std::optional<GridId> gridFromName(std::string_view name)
{
  for (const auto & i : grids)
    if (name == i.name)
      return i.id;
  return std::nullopt;
}

unsigned int kindCount(GridId g) { return info(g).kinds; }

TurnGroup turnGroup(GridId g) { return info(g).group; }

std::span<const char * const> turnNames(TurnGroup group)
{
  switch (group) {
    case TurnGroup::O: return turnsO;
    case TurnGroup::D6: return turnsD6;
    case TurnGroup::Quaternion: break;
  }
  return {};
}

bool validTurn(GridId g, std::string_view rot)
{
  for (const char * n : turnNames(turnGroup(g)))
    if (rot == n)
      return true;
  return false;
}

bool canonicalQuaternion(const IntQuat & q)
{
  long long g = 0;
  for (long long c : q) {
    if (c == LLONG_MIN)
      return false;
    long long a = c < 0 ? -c : c;
    while (a) { long long r = g % a; g = a; a = r; }
  }
  if (g != 1)
    return false;     // zero (g == 0) or not primitive
  for (long long c : q)
    if (c != 0)
      return c > 0;
  return false;
}

/* ===================================================================== */
/* lexical helpers                                                        */
/* ===================================================================== */

namespace {

bool isWs(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::vector<std::string_view> splitWs(std::string_view s)
{
  std::vector<std::string_view> r;
  size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && isWs(s[i])) i++;
    size_t b = i;
    while (i < s.size() && !isWs(s[i])) i++;
    if (i > b)
      r.push_back(s.substr(b, i - b));
  }
  return r;
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

/* 0|-?[1-9][0-9]* */
std::optional<long long> lexInt(std::string_view s)
{
  size_t i = 0;
  if (i < s.size() && s[i] == '-') i++;
  if (i >= s.size() || !isDigit(s[i]))
    return std::nullopt;
  if (s[i] == '0' && (s.size() != i + 1 || i != 0))
    return std::nullopt;   // leading zero or -0
  for (size_t j = i; j < s.size(); j++)
    if (!isDigit(s[j]))
      return std::nullopt;
  long long v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (r.ec != std::errc() || r.ptr != s.data() + s.size())
    return std::nullopt;
  return v;
}

/* 0|[1-9][0-9]* */
std::optional<std::uint64_t> lexUint(std::string_view s)
{
  if (s.empty() || !isDigit(s[0]) || (s[0] == '0' && s.size() != 1))
    return std::nullopt;
  for (char c : s)
    if (!isDigit(c))
      return std::nullopt;
  std::uint64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (r.ec != std::errc() || r.ptr != s.data() + s.size())
    return std::nullopt;
  return v;
}

/* -?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?, finite */
std::optional<double> lexDouble(std::string_view s)
{
  size_t i = 0;
  if (i < s.size() && s[i] == '-') i++;
  size_t before = 0, after = 0;
  while (i < s.size() && isDigit(s[i])) { i++; before++; }
  if (i < s.size() && s[i] == '.') {
    i++;
    while (i < s.size() && isDigit(s[i])) { i++; after++; }
  }
  if (before == 0 && after == 0)
    return std::nullopt;
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    i++;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
    size_t exp = 0;
    while (i < s.size() && isDigit(s[i])) { i++; exp++; }
    if (exp == 0)
      return std::nullopt;
  }
  if (i != s.size())
    return std::nullopt;
  /* not std::from_chars: its floating-point overload needs macOS 26 */
  std::istringstream in{std::string(s)};
  in.imbue(std::locale::classic());
  double v = 0;
  in >> v;
  if (in.fail() || in.peek() != std::char_traits<char>::eof() || !std::isfinite(v))
    return std::nullopt;
  return v;
}

/* [A-Za-z_][A-Za-z0-9_.-]* */
bool isIdentifier(std::string_view s)
{
  if (s.empty())
    return false;
  auto alpha = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; };
  if (!alpha(s[0]))
    return false;
  for (char c : s)
    if (!alpha(c) && !isDigit(c) && c != '.' && c != '-')
      return false;
  return true;
}

/* valid UTF-8 holding only characters XML 1.0 allows */
bool isXmlText(std::string_view s)
{
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (len == 0 || i + len > s.size())
      return false;
    std::uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
    for (size_t k = 1; k < len; k++) {
      const unsigned char d = static_cast<unsigned char>(s[i + k]);
      if ((d >> 6) != 2)
        return false;
      cp = cp << 6 | (d & 0x3F);
    }
    const std::uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < minimum[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || cp == 0xFFFE || cp == 0xFFFF)
      return false;
    if (cp < 0x20 && cp != '\t' && cp != '\n' && cp != '\r')
      return false;
    i += len;
  }
  return true;
}

std::string fmtDouble(double v)
{
  if (v == 0)
    v = 0;     // no "-0"
  char buf[64];
  auto r = std::to_chars(buf, buf + sizeof(buf), v);
  return std::string(buf, r.ptr);
}

template <class T>
std::string fmtList(const T & v)
{
  std::string s;
  for (const auto & x : v) {
    if (!s.empty()) s += ' ';
    if constexpr (std::is_floating_point_v<std::decay_t<decltype(x)>>)
      s += fmtDouble(x);
    else
      s += std::to_string(x);
  }
  return s;
}

std::string joinIds(const PieceList & p)
{
  std::string s;
  for (const auto & x : p) {
    if (!s.empty()) s += ' ';
    s += x;
  }
  return s;
}

const char * axisName(unsigned int a) { return a == 0 ? "x" : a == 1 ? "y" : "z"; }

const char * stateName(SolveState s)
{
  switch (s) {
    case SolveState::Solving: return "solving";
    case SolveState::Solved: return "solved";
    case SolveState::Unknown: return "unknown";
  }
  return "";
}

bool validRotationMode(std::string_view m)
{
  return m == "off" || m == "fast" || m == "balanced" || m == "slow" || m == "mixed";
}

/* the message for a file of another format version: who wrote it and
 * where to get that program, as far as the file says (without trusting
 * anything else in it) */
std::string otherVersionNotice(pugi::xml_node root, std::string_view ver)
{
  auto g = root.child("meta").child("generator");
  std::string name = g.attribute("name").value(), version = g.attribute("version").value(),
              url = g.attribute("url").value();
  auto printable = [](const std::string & t) {
    return t.size() < 100 && isXmlText(t) && std::none_of(t.begin(), t.end(), [](char c) { return c == '\n' || c == '\r'; });
  };
  if (!printable(name)) name.clear();
  if (!printable(version)) version.clear();
  const bool https = url.rfind("https://", 0) == 0 && url.size() < 300 &&
                     std::none_of(url.begin(), url.end(), [](char c) { return c <= ' ' || c == '\x7f'; });
  std::string by;
  if (!name.empty())
    by = " by " + name + (version.empty() ? "" : " " + version);
  return "This puzzle file was created" + by + " in file format version " +
         (printable(std::string(ver)) ? std::string(ver) : std::string("?")) +
         ", which this version of BurrTools cannot read. Please download a newer version from:\n" +
         (https ? url : std::string(releasesUrl));
}

/* ===================================================================== */
/* the reader                                                             */
/* ===================================================================== */

class Reader {
  public:
    Reader(std::string_view buf) : buffer(buf) {}

    Document document(pugi::xml_node root);

  private:
    std::string_view buffer;

    [[noreturn]] void fail(pugi::xml_node n, const std::string & msg) const
    {
      std::string where;
      if (n) {
        auto off = n.offset_debug();
        if (off >= 0 && static_cast<size_t>(off) <= buffer.size()) {
          size_t line = 1 + std::count(buffer.begin(), buffer.begin() + off, '\n');
          where = "line " + std::to_string(line) + ": ";
        }
      }
      throw FormatError("v3 puzzle file, " + where + msg);
    }

    /* attributes: only the allowed ones */
    void attrs(pugi::xml_node n, std::initializer_list<const char *> allowed)
    {
      for (auto a : n.attributes()) {
        bool ok = false;
        for (const char * x : allowed)
          if (std::string_view(a.name()) == x)
            ok = true;
        if (!ok)
          fail(n, std::string("unknown attribute '") + a.name() + "' on <" + n.name() + ">");
      }
    }

    std::optional<std::string_view> opt(pugi::xml_node n, const char * name)
    {
      auto a = n.attribute(name);
      if (!a)
        return std::nullopt;
      return std::string_view(a.value());
    }

    std::string_view req(pugi::xml_node n, const char * name)
    {
      auto a = n.attribute(name);
      if (!a)
        fail(n, std::string("<") + n.name() + "> needs the attribute '" + name + "'");
      return a.value();
    }

    std::string id(pugi::xml_node n, const char * name, std::string_view v)
    {
      if (!isIdentifier(v))
        fail(n, std::string("'") + name + "' must be an identifier ([A-Za-z_][A-Za-z0-9_.-]*), not '" + std::string(v) + "'");
      return std::string(v);
    }
    std::string reqId(pugi::xml_node n, const char * name) { return id(n, name, req(n, name)); }

    long long integer(pugi::xml_node n, const char * name, std::string_view v, long long lo, long long hi)
    {
      auto x = lexInt(v);
      if (!x || *x < lo || *x > hi)
        fail(n, std::string("'") + name + "' must be an integer in [" + std::to_string(lo) + ", " + std::to_string(hi) +
                "], not '" + std::string(v) + "'");
      return *x;
    }

    std::uint64_t uint64(pugi::xml_node n, const char * name, std::string_view v, std::uint64_t lo = 0)
    {
      auto x = lexUint(v);
      if (!x || *x < lo)
        fail(n, std::string("'") + name + "' must be an unsigned integer >= " + std::to_string(lo) + ", not '" + std::string(v) + "'");
      return *x;
    }

    unsigned int uint32(pugi::xml_node n, const char * name, std::string_view v, unsigned int lo = 0)
    {
      std::uint64_t x = uint64(n, name, v, lo);
      if (x > UINT_MAX)
        fail(n, std::string("'") + name + "' is too large");
      return static_cast<unsigned int>(x);
    }

    double number(pugi::xml_node n, const char * name, std::string_view v)
    {
      auto x = lexDouble(v);
      if (!x)
        fail(n, std::string("'") + name + "' must be a finite decimal number, not '" + std::string(v) + "'");
      return *x;
    }

    bool boolean(pugi::xml_node n, const char * name, std::string_view v)
    {
      if (v == "true") return true;
      if (v == "false") return false;
      fail(n, std::string("'") + name + "' must be true or false");
    }

    IVec3 ivec3(pugi::xml_node n, const char * name, std::string_view v, int lo = INT_MIN)
    {
      auto t = splitWs(v);
      if (t.size() != 3)
        fail(n, std::string("'") + name + "' must be 3 integers");
      IVec3 r;
      for (int i = 0; i < 3; i++)
        r[i] = static_cast<int>(integer(n, name, t[i], lo, INT_MAX));
      return r;
    }

    DVec3 dvec3(pugi::xml_node n, const char * name, std::string_view v)
    {
      auto t = splitWs(v);
      if (t.size() != 3)
        fail(n, std::string("'") + name + "' must be 3 numbers");
      DVec3 r;
      for (int i = 0; i < 3; i++)
        r[i] = number(n, name, t[i]);
      return r;
    }

    IntQuat quat(pugi::xml_node n, const char * name, std::string_view v)
    {
      auto t = splitWs(v);
      if (t.size() != 4)
        fail(n, std::string("'") + name + "' must be 4 integers");
      IntQuat r;
      for (int i = 0; i < 4; i++)
        r[i] = integer(n, name, t[i], -(1LL << 40), 1LL << 40);
      return r;
    }

    PieceList pieces(pugi::xml_node n, const char * name, size_t min)
    {
      auto t = splitWs(req(n, name));
      if (t.size() < min)
        fail(n, std::string("'") + name + "' must list at least " + std::to_string(min) + " piece(s)");
      PieceList r;
      for (auto s : t)
        r.push_back(id(n, name, s));
      return r;
    }

    /* the text of a text-only element (comments allowed, elements not) */
    std::string text(pugi::xml_node n)
    {
      std::string s;
      for (auto c : n.children()) {
        if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata)
          s += c.value();
        else if (c.type() == pugi::node_element)
          fail(c, std::string("<") + n.name() + "> holds text, not <" + c.name() + ">");
      }
      return s;
    }

    /* element children of an element-only element, in order */
    class Children {
      public:
        Children(Reader & r, pugi::xml_node parent) : rd(r), p(parent)
        {
          for (auto c : parent.children()) {
            if (c.type() == pugi::node_element)
              kids.push_back(c);
            else if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata)
              rd.fail(c, std::string("text is not allowed inside <") + parent.name() + ">");
          }
        }
        pugi::xml_node opt(const char * name)
        {
          if (i < kids.size() && std::string_view(kids[i].name()) == name)
            return kids[i++];
          return {};
        }
        pugi::xml_node req(const char * name)
        {
          auto n = opt(name);
          if (!n)
            rd.fail(i < kids.size() ? kids[i] : p, std::string("<") + p.name() + "> needs <" + name + "> here");
          return n;
        }
        std::vector<pugi::xml_node> many(const char * name)
        {
          std::vector<pugi::xml_node> r;
          while (auto n = opt(name))
            r.push_back(n);
          return r;
        }
        bool more(void) const { return i < kids.size(); }
        pugi::xml_node peek(void) const { return i < kids.size() ? kids[i] : pugi::xml_node(); }
        void end(void)
        {
          if (i < kids.size())
            rd.fail(kids[i], std::string("unknown or misplaced element <") + kids[i].name() + "> in <" + p.name() + ">");
        }
        bool empty(void) const { return kids.empty(); }
      private:
        Reader & rd;
        pugi::xml_node p;
        std::vector<pugi::xml_node> kids;
        size_t i = 0;
    };

    Meta meta(pugi::xml_node n);
    Shape shape(pugi::xml_node n);
    ShapeCell cell(pugi::xml_node n);
    Problem problem(pugi::xml_node n);
    Part part(pugi::xml_node n);
    SolveStatus solveStatus(pugi::xml_node n);
    Resume resume(pugi::xml_node n);
    Assembly assembly(pugi::xml_node n);
    Solution solution(pugi::xml_node n);
    Stage stage(pugi::xml_node n);
    Turn turn(pugi::xml_node n);
    SummaryNode summaryNode(pugi::xml_node n, bool root);
    std::vector<double> numberList(pugi::xml_node n, std::string_view s);
};

Document Reader::document(pugi::xml_node root)
{
  Document doc;

  attrs(root, {"version"});
  if (std::string_view ver = req(root, "version"); ver != formatVersion)
    throw FormatError(otherVersionNotice(root, ver));

  Children c(*this, root);

  if (auto m = c.opt("meta"))
    doc.meta = meta(m);

  {
    auto g = c.req("grid");
    attrs(g, {"id"});
    std::string_view gid = req(g, "id");
    auto gg = gridFromName(gid);
    if (!gg)
      fail(g, "unknown grid '" + std::string(gid) + "'");
    doc.grid = *gg;
    Children(*this, g).end();
  }

  if (auto p = c.opt("physicalModel")) {
    attrs(p, {"play", "bevel"});
    PhysicalModel m;
    m.play = number(p, "play", req(p, "play"));
    m.bevel = number(p, "bevel", req(p, "bevel"));
    Children(*this, p).end();
    doc.physicalModel = m;
  }

  if (auto cs = c.opt("colors")) {
    attrs(cs, {});
    Children cc(*this, cs);
    for (auto col : cc.many("color")) {
      attrs(col, {"id", "rgb", "name"});
      Color k;
      k.id = reqId(col, "id");
      std::string_view rgb = req(col, "rgb");
      bool ok = rgb.size() == 7 && rgb[0] == '#';
      std::uint32_t v = 0;
      for (size_t i = 1; ok && i < 7; i++) {
        char ch = rgb[i];
        int d = isDigit(ch) ? ch - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : (ch >= 'A' && ch <= 'F') ? ch - 'A' + 10 : -1;
        if (d < 0) ok = false;
        v = v << 4 | static_cast<std::uint32_t>(d < 0 ? 0 : d);
      }
      if (!ok)
        fail(col, "'rgb' must be #RRGGBB, not '" + std::string(rgb) + "'");
      k.rgb = v;
      if (auto nm = opt(col, "name"))
        k.name = std::string(*nm);
      Children(*this, col).end();
      doc.colors.push_back(std::move(k));
    }
    if (doc.colors.empty())
      fail(cs, "<colors> must not be empty (leave it out instead)");
    cc.end();
  }

  if (auto ss = c.opt("shapes")) {
    attrs(ss, {});
    Children cc(*this, ss);
    for (auto s : cc.many("shape"))
      doc.shapes.push_back(shape(s));
    if (doc.shapes.empty())
      fail(ss, "<shapes> must not be empty (leave it out instead)");
    cc.end();
  }

  if (auto ps = c.opt("problems")) {
    attrs(ps, {});
    Children cc(*this, ps);
    for (auto p : cc.many("problem"))
      doc.problems.push_back(problem(p));
    if (doc.problems.empty())
      fail(ps, "<problems> must not be empty (leave it out instead)");
    cc.end();
  }

  c.end();
  return doc;
}

Meta Reader::meta(pugi::xml_node n)
{
  /* any order, each at most once */
  attrs(n, {});
  Meta m;
  for (auto c : n.children()) {
    if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata)
      fail(c, "text is not allowed inside <meta>");
    if (c.type() != pugi::node_element)
      continue;
    std::string_view nm = c.name();
    auto once = [&](bool already) {
      if (already)
        fail(c, "<" + std::string(nm) + "> may appear only once in <meta>");
    };
    if (nm == "title") {
      once(m.title.has_value());
      attrs(c, {});
      m.title = text(c);
    } else if (nm == "author") {
      once(m.author.has_value());
      attrs(c, {});
      m.author = text(c);
    } else if (nm == "generator") {
      once(m.generator.has_value());
      attrs(c, {"name", "version", "url"});
      Generator g;
      std::string_view gn = req(c, "name");
      if (splitWs(gn).empty())
        fail(c, "<generator> needs a non-empty name");
      g.name = std::string(gn);
      if (auto v = opt(c, "version")) {
        if (splitWs(*v).empty())
          fail(c, "<generator> version must not be empty");
        g.version = std::string(*v);
      }
      if (auto u = opt(c, "url")) {
        if (splitWs(*u).empty())
          fail(c, "<generator> url must not be empty");
        g.url = std::string(*u);
      }
      Children(*this, c).end();
      m.generator = g;
    } else if (nm == "comment") {
      once(m.comment.has_value());
      attrs(c, {"popup"});
      Comment k;
      if (auto p = opt(c, "popup"))
        k.popup = boolean(c, "popup", *p);
      k.text = text(c);
      m.comment = k;
    } else {
      fail(c, "unknown element <" + std::string(nm) + "> in <meta>");
    }
  }
  return m;
}

ShapeCell Reader::cell(pugi::xml_node n)
{
  attrs(n, {"n", "k", "state", "color"});
  ShapeCell b;
  b.n = ivec3(n, "n", req(n, "n"));
  if (auto k = opt(n, "k"))
    b.k = uint32(n, "k", *k);
  if (auto s = opt(n, "state")) {
    if (*s == "filled") b.state = CellState::Filled;
    else if (*s == "variable") b.state = CellState::Variable;
    else fail(n, "unknown cell state '" + std::string(*s) + "'");
  }
  if (auto col = opt(n, "color"))
    b.color = id(n, "color", *col);
  Children(*this, n).end();
  return b;
}

Shape Reader::shape(pugi::xml_node n)
{
  attrs(n, {"id", "name", "weight"});
  Shape s;
  s.id = reqId(n, "id");
  if (auto nm = opt(n, "name"))
    s.name = std::string(*nm);
  if (auto w = opt(n, "weight"))
    s.weight = static_cast<unsigned int>(integer(n, "weight", *w, 1, INT_MAX));
  Children c(*this, n);
  if (auto w = c.opt("workspace")) {
    attrs(w, {"n", "size"});
    s.workspace = Workspace{ivec3(w, "n", req(w, "n")), ivec3(w, "size", req(w, "size"), 1)};
    Children(*this, w).end();
  }
  for (auto x : c.many("cell"))
    s.cells.push_back(cell(x));
  c.end();
  return s;
}

Part Reader::part(pugi::xml_node n)
{
  attrs(n, {"id", "shape", "count", "min", "max"});
  Part p;
  p.id = reqId(n, "id");
  p.shape = reqId(n, "shape");
  auto cnt = opt(n, "count");
  auto mn = opt(n, "min");
  auto mx = opt(n, "max");
  if (cnt) {
    if (mn || mx)
      fail(n, "<part> takes either count or min and max, not both");
    p.min = p.max = uint32(n, "count", *cnt, 1);
  } else {
    if (!mn || !mx)
      fail(n, "<part> needs count, or both min and max");
    p.min = uint32(n, "min", *mn);
    p.max = uint32(n, "max", *mx, 1);
    if (p.min >= p.max)
      fail(n, "<part> needs min < max (use count for a fixed number)");
  }
  Children c(*this, n);
  for (auto g : c.many("group")) {
    attrs(g, {"id", "count"});
    PartGroup pg;
    pg.id = reqId(g, "id");
    pg.count = uint32(g, "count", req(g, "count"), 1);
    Children(*this, g).end();
    p.groups.push_back(pg);
  }
  c.end();
  return p;
}

SolveStatus Reader::solveStatus(pugi::xml_node n)
{
  attrs(n, {"state", "assemblies", "solutions", "elapsedSeconds", "turns"});
  SolveStatus s;
  std::string_view st = req(n, "state");
  if (st == "solving") s.state = SolveState::Solving;
  else if (st == "solved") s.state = SolveState::Solved;
  else if (st == "unknown") s.state = SolveState::Unknown;
  else fail(n, "unknown solve state '" + std::string(st) + "'");
  if (auto a = opt(n, "assemblies")) s.assemblies = uint64(n, "assemblies", *a);
  if (auto a = opt(n, "solutions")) s.solutions = uint64(n, "solutions", *a);
  if (auto a = opt(n, "elapsedSeconds")) {
    s.elapsedSeconds = number(n, "elapsedSeconds", *a);
    if (s.elapsedSeconds < 0 || (*a)[0] == '-')
      fail(n, "'elapsedSeconds' must not be negative");
  }
  if (auto t = opt(n, "turns"))
    s.turns = boolean(n, "turns", *t);
  Children(*this, n).end();
  return s;
}

Assembly Reader::assembly(pugi::xml_node n)
{
  attrs(n, {});
  Assembly a;
  Children c(*this, n);
  for (auto p : c.many("place")) {
    attrs(p, {"id", "part", "rot", "q", "t"});
    Place pl;
    pl.id = reqId(p, "id");
    pl.part = reqId(p, "part");
    auto rot = opt(p, "rot");
    auto q = opt(p, "q");
    if (rot && q)
      fail(p, "<place> takes rot or q, not both");
    if (!rot && !q)
      fail(p, "<place> needs rot (or q on spheres)");
    if (rot) pl.rot = std::string(*rot);
    if (q) pl.q = quat(p, "q", *q);
    pl.t = ivec3(p, "t", req(p, "t"));
    Children(*this, p).end();
    a.places.push_back(std::move(pl));
  }
  if (a.places.empty())
    fail(n, "<assembly> needs at least one <place>");
  c.end();
  return a;
}

Resume Reader::resume(pugi::xml_node n)
{
  attrs(n, {"engine", "rotationMode", "nextSeq"});
  Resume r;
  std::string_view e = req(n, "engine");
  if (splitWs(e).empty())
    fail(n, "<resume> needs a non-empty engine");
  r.engine = std::string(e);
  if (auto m = opt(n, "rotationMode")) {
    if (!validRotationMode(*m))
      fail(n, "unknown rotation mode '" + std::string(*m) + "'");
    r.rotationMode = std::string(*m);
  }
  if (auto s = opt(n, "nextSeq"))
    r.nextSeq = uint64(n, "nextSeq", *s, 1);
  Children c(*this, n);
  if (auto st = c.opt("state")) {
    attrs(st, {});
    r.state = text(st);
  }
  if (auto pe = c.opt("pending")) {
    attrs(pe, {});
    Children pc(*this, pe);
    for (auto it : pc.many("item")) {
      attrs(it, {"assemblySeq"});
      PendingItem item;
      if (auto s = opt(it, "assemblySeq"))
        item.assemblySeq = uint64(it, "assemblySeq", *s, 1);
      Children ic(*this, it);
      item.assembly = assembly(ic.req("assembly"));
      ic.end();
      r.pending.push_back(std::move(item));
    }
    if (r.pending.empty())
      fail(pe, "<pending> must not be empty (leave it out instead)");
    pc.end();
  }
  if (!r.state && r.pending.empty())
    fail(n, "<resume> needs <state> or <pending>");
  c.end();
  return r;
}

std::vector<double> Reader::numberList(pugi::xml_node n, std::string_view s)
{
  std::vector<double> r;
  for (auto t : splitWs(s))
    r.push_back(number(n, n.name(), t));
  return r;
}

Turn Reader::turn(pugi::xml_node n)
{
  attrs(n, {"pieces", "axis", "pivot", "angle"});
  Turn t;
  t.pieces = pieces(n, "pieces", 1);
  std::string_view ax = req(n, "axis");
  if (ax == "x") t.axis = 0;
  else if (ax == "y") t.axis = 1;
  else if (ax == "z") t.axis = 2;
  else fail(n, "'axis' must be x, y or z");
  auto pv = splitWs(req(n, "pivot"));
  if (pv.size() != 2)
    fail(n, "'pivot' must be 2 numbers");
  t.pivotU = number(n, "pivot", pv[0]);
  t.pivotV = number(n, "pivot", pv[1]);
  {
    /* a quarter turn, written one way */
    const std::string_view a = req(n, "angle");
    if (a == "90") t.angle = 90;
    else if (a == "-90") t.angle = -90;
    else fail(n, "'angle' must be 90 or -90, not '" + std::string(a) + "'");
  }
  Children c(*this, n);
  if (auto w = c.opt("waypoints")) {
    attrs(w, {});
    auto v = numberList(w, text(w));
    if (v.size() % 3 != 0 || v.size() < 6)
      fail(w, "<waypoints> must hold at least 2 triples theta du dv");
    for (size_t i = 0; i < v.size(); i += 3)
      t.waypoints.push_back({v[i], v[i + 1], v[i + 2]});
  }
  c.end();
  return t;
}

Stage Reader::stage(pugi::xml_node n)
{
  attrs(n, {"pieces"});
  Stage s;
  s.pieces = pieces(n, "pieces", 2);
  Children c(*this, n);
  while (c.more()) {
    if (auto x = c.opt("slide")) {
      attrs(x, {"pieces", "dn"});
      Slide sl;
      sl.pieces = pieces(x, "pieces", 1);
      sl.dn = ivec3(x, "dn", req(x, "dn"));
      Children(*this, x).end();
      s.moves.emplace_back(std::move(sl));
    } else if (auto y = c.opt("turn")) {
      s.moves.emplace_back(turn(y));
    } else {
      break;
    }
  }
  auto e = c.req("exit");
  attrs(e, {"pieces", "dn"});
  s.exit.pieces = pieces(e, "pieces", 1);
  s.exit.dn = ivec3(e, "dn", req(e, "dn"));
  Children(*this, e).end();
  for (auto ch : c.many("stage"))
    s.children.push_back(stage(ch));
  c.end();
  return s;
}

SummaryNode Reader::summaryNode(pugi::xml_node n, bool root)
{
  if (root)
    attrs(n, {"moves", "rotations"});
  else
    attrs(n, {"part", "moves", "rotations"});
  SummaryNode s;
  if (!root) {
    std::string_view pt = req(n, "part");
    if (pt == "exit") s.part = SummaryPart::Exit;
    else if (pt == "rest") s.part = SummaryPart::Rest;
    else fail(n, "'part' must be exit or rest");
  }
  s.moves = uint32(n, "moves", req(n, "moves"), 1);
  if (auto r = opt(n, "rotations")) s.rotations = uint32(n, "rotations", *r);
  Children c(*this, n);
  for (auto ch : c.many("node"))
    s.children.push_back(summaryNode(ch, false));
  c.end();
  return s;
}

Solution Reader::solution(pugi::xml_node n)
{
  attrs(n, {"assemblySeq", "solutionSeq"});
  Solution s;
  if (auto a = opt(n, "assemblySeq")) s.assemblySeq = uint64(n, "assemblySeq", *a, 1);
  if (auto a = opt(n, "solutionSeq")) s.solutionSeq = uint64(n, "solutionSeq", *a, 1);
  Children c(*this, n);
  if (auto cl = c.opt("clearance")) {
    attrs(cl, {});
    Clearance k;
    Children cc(*this, cl);
    if (auto p = cc.opt("play")) {
      attrs(p, {"lower", "upper", "atBevel"});
      k.play = PlayBound{number(p, "lower", req(p, "lower")), number(p, "upper", req(p, "upper")),
                         number(p, "atBevel", req(p, "atBevel"))};
      Children(*this, p).end();
    }
    if (auto b = cc.opt("bevel")) {
      attrs(b, {"lower", "upper", "atPlay"});
      k.bevel = BevelBound{number(b, "lower", req(b, "lower")), number(b, "upper", req(b, "upper")),
                           number(b, "atPlay", req(b, "atPlay"))};
      Children(*this, b).end();
    }
    if (!k.play && !k.bevel)
      fail(cl, "<clearance> needs <play> or <bevel>");
    cc.end();
    s.clearance = k;
  }
  s.assembly = assembly(c.req("assembly"));
  if (auto d = c.opt("disassembly")) {
    attrs(d, {});
    Disassembly dis;
    Children dc(*this, d);
    if (auto st = dc.opt("stage"))
      dis.root = stage(st);
    dc.end();
    s.disassembly = std::move(dis);
  } else if (auto d2 = c.opt("disassemblySummary")) {
    attrs(d2, {});
    DisassemblySummary sum;
    Children dc(*this, d2);
    if (auto nd = dc.opt("node"))
      sum.root = summaryNode(nd, true);
    dc.end();
    s.summary = std::move(sum);
  }
  c.end();
  return s;
}

Problem Reader::problem(pugi::xml_node n)
{
  attrs(n, {"id", "name", "maxHoles"});
  Problem p;
  p.id = reqId(n, "id");
  if (auto nm = opt(n, "name")) p.name = std::string(*nm);
  if (auto mh = opt(n, "maxHoles")) p.maxHoles = uint64(n, "maxHoles", *mh);
  Children c(*this, n);
  if (auto r = c.opt("result")) {
    attrs(r, {"shape"});
    p.result = reqId(r, "shape");
    Children(*this, r).end();
  }
  if (auto ps = c.opt("parts")) {
    attrs(ps, {});
    Children pc(*this, ps);
    for (auto x : pc.many("part"))
      p.parts.push_back(part(x));
    if (p.parts.empty())
      fail(ps, "<parts> must not be empty (leave it out instead)");
    pc.end();
  }
  if (auto cr = c.opt("colorRules")) {
    attrs(cr, {});
    Children cc(*this, cr);
    for (auto a : cc.many("allow")) {
      attrs(a, {"piece", "result"});
      p.colorRules.push_back({reqId(a, "piece"), reqId(a, "result")});
      Children(*this, a).end();
    }
    if (p.colorRules.empty())
      fail(cr, "<colorRules> must not be empty (leave it out instead)");
    cc.end();
  }
  if (auto rs = c.opt("results")) {
    /* the version decides before anything else is looked at: a newer
     * section is skipped unread, a known one is read strictly */
    const std::uint64_t v = uint64(rs, "version", req(rs, "version"), formatVersionNumber);
    if (v > formatVersionNumber) {
      p.skippedResults = v;
    } else {
      attrs(rs, {"version"});
      Children rc(*this, rs);
      if (auto ss = rc.opt("solveStatus"))
        p.solveStatus = solveStatus(ss);
      if (auto r = rc.opt("resume")) {
        if (!p.solveStatus || p.solveStatus->state != SolveState::Solving)
          fail(r, "<resume> needs <solveStatus state=\"solving\"> before it");
        p.resume = resume(r);
      }
      if (auto sols = rc.opt("solutions")) {
        attrs(sols, {});
        Children sc(*this, sols);
        for (auto s : sc.many("solution"))
          p.solutions.push_back(solution(s));
        if (p.solutions.empty())
          fail(sols, "<solutions> must not be empty (leave it out instead)");
        sc.end();
      }
      if (rc.empty())
        fail(rs, "<results> must not be empty (leave it out instead)");
      rc.end();
    }
  }
  c.end();
  return p;
}

/* ===================================================================== */
/* semantic validation (section 5.1)                                      */
/* ===================================================================== */

class Validator {
  public:
    explicit Validator(const Document & d) : doc(d) {}
    void run(void);

  private:
    const Document & doc;
    std::set<std::string> colorIds;
    std::set<std::string> shapeIds;

    [[noreturn]] static void fail(const std::string & ctx, const std::string & msg)
    {
      throw FormatError("v3 puzzle file, " + ctx + ": " + msg);
    }

    void shape(const Shape & s);
    void problem(const Problem & p);
    void assembly(const Problem & p, const Assembly & a, const std::string & ctx, bool checkMin,
                  std::map<std::string, std::string> & partOf);
    bool indivisible(const Problem & p, const std::set<std::string> & pcs,
                     const std::map<std::string, std::string> & partOf) const;
    void stage(const Problem & p, const Stage & s, const std::string & ctx,
               const std::map<std::string, std::string> & partOf);
    void summary(const SummaryNode & n, const std::string & ctx);
    void turnOrQuat(const std::optional<std::string> & rot, const std::optional<IntQuat> & q,
                    const std::string & ctx, bool required);
};

void Validator::run(void)
{
  auto text = [](const std::optional<std::string> & t, const std::string & what) {
    if (t && !isXmlText(*t))
      fail(what, "the text is no valid UTF-8 or holds characters XML does not allow");
  };
  if (doc.meta) {
    text(doc.meta->title, "<title>");
    text(doc.meta->author, "<author>");
    if (doc.meta->generator) {
      text(doc.meta->generator->name, "<generator>");
      text(doc.meta->generator->version, "<generator>");
      text(doc.meta->generator->url, "<generator>");
    }
    if (doc.meta->comment)
      text(doc.meta->comment->text, "<comment>");
  }
  for (const auto & c : doc.colors)
    text(c.name, "colour '" + c.id + "'");
  for (const auto & s : doc.shapes)
    text(s.name, "shape '" + s.id + "'");
  for (const auto & p : doc.problems) {
    text(p.name, "problem '" + p.id + "'");
    if (p.resume) {
      text(p.resume->engine, "problem '" + p.id + "', <resume>");
      text(p.resume->state, "problem '" + p.id + "', <resume>");
    }
  }

  if (doc.physicalModel) {
    const auto & m = *doc.physicalModel;
    if (!(m.play >= 0 && m.play < 1))
      fail("<physicalModel>", "play must be in [0, 1)");
    if (!(m.bevel >= 0 && m.bevel < (1 - m.play) / 2))
      fail("<physicalModel>", "bevel must be in [0, (1 - play) / 2)");
  }

  for (const auto & c : doc.colors) {
    if (!isIdentifier(c.id))
      fail("<colors>", "bad colour id '" + c.id + "'");
    if (c.rgb > 0xFFFFFF)
      fail("colour '" + c.id + "'", "rgb out of range");
    if (!colorIds.insert(c.id).second)
      fail("<colors>", "duplicate colour id '" + c.id + "'");
  }

  for (const auto & s : doc.shapes) {
    if (!isIdentifier(s.id))
      fail("<shapes>", "bad shape id '" + s.id + "'");
    if (!shapeIds.insert(s.id).second)
      fail("<shapes>", "duplicate shape id '" + s.id + "'");
    shape(s);
  }

  std::set<std::string> probIds;
  for (const auto & p : doc.problems) {
    if (!isIdentifier(p.id))
      fail("<problems>", "bad problem id '" + p.id + "'");
    if (!probIds.insert(p.id).second)
      fail("<problems>", "duplicate problem id '" + p.id + "'");
    problem(p);
  }
}

void Validator::shape(const Shape & s)
{
  const std::string ctx = "shape '" + s.id + "'";
  const unsigned int K = kindCount(doc.grid);
  if (s.weight < 1 || s.weight > INT_MAX)
    fail(ctx, "weight must be a positive integer");

  if (s.workspace)
    for (int i = 0; i < 3; i++)
      if (s.workspace->size[i] < 1 || static_cast<long long>(s.workspace->n[i]) + s.workspace->size[i] - 1 > INT_MAX)
        fail(ctx, "the workspace needs positive sizes within the coordinate range");

  constexpr long long maxCells = 1LL << 24;
  long long total = 0;
  std::vector<std::array<long long, 4>> all;

  for (const auto & b : s.cells) {
    if (b.color && !colorIds.count(*b.color))
      fail(ctx, "unknown colour '" + *b.color + "'");
    if (b.k >= K)
      fail(ctx, "cell kinds must lie in [0, " + std::to_string(K) + ")");
    if (++total > maxCells)
      fail(ctx, "too many cells");
    all.push_back({(long long)b.n[0], (long long)b.n[1], (long long)b.n[2], (long long)b.k});
  }
  if (s.workspace)
    for (const auto & c : all)
      for (int i = 0; i < 3; i++)
        if (c[i] < s.workspace->n[i] || c[i] >= (long long)s.workspace->n[i] + s.workspace->size[i])
          fail(ctx, "a cell outside the shape's workspace");
  std::sort(all.begin(), all.end());
  auto d = std::adjacent_find(all.begin(), all.end());
  if (d != all.end())
    fail(ctx, "the cell n=\"" + std::to_string((*d)[0]) + " " + std::to_string((*d)[1]) + " " +
              std::to_string((*d)[2]) + "\" k=\"" + std::to_string((*d)[3]) + "\" is given twice");
}

void Validator::turnOrQuat(const std::optional<std::string> & rot, const std::optional<IntQuat> & q,
                           const std::string & ctx, bool required)
{
  if (turnGroup(doc.grid) == TurnGroup::Quaternion) {
    if (rot)
      fail(ctx, "the spheres grid takes q, not rot");
    if (q && !canonicalQuaternion(*q))
      fail(ctx, "q must be a non-zero primitive integer quaternion with its first non-zero component positive");
    if (required && !q)
      fail(ctx, "the spheres grid needs q");
  } else {
    if (q)
      fail(ctx, std::string("the ") + gridName(doc.grid) + " grid takes rot, not q");
    if (rot && !validTurn(doc.grid, *rot))
      fail(ctx, "'" + *rot + "' is not a turn of the " + gridName(doc.grid) + " grid");
    if (required && !rot)
      fail(ctx, std::string("the ") + gridName(doc.grid) + " grid needs rot");
  }
}

void Validator::problem(const Problem & p)
{
  const std::string ctx = "problem '" + p.id + "'";
  if (p.result && !shapeIds.count(*p.result))
    fail(ctx, "unknown result shape '" + *p.result + "'");

  std::set<std::string> partIds;
  for (const auto & part : p.parts) {
    const std::string pctx = ctx + ", part '" + part.id + "'";
    if (!isIdentifier(part.id))
      fail(ctx, "bad part id '" + part.id + "'");
    if (!partIds.insert(part.id).second)
      fail(ctx, "duplicate part id '" + part.id + "'");
    if (!shapeIds.count(part.shape))
      fail(pctx, "unknown shape '" + part.shape + "'");
    if (part.max < 1 || part.min > part.max)
      fail(pctx, "the count must be at least 1, a range needs min < max");
    std::set<std::string> gids;
    unsigned long long sum = 0;
    for (const auto & g : part.groups) {
      if (!isIdentifier(g.id))
        fail(pctx, "bad group id '" + g.id + "'");
      if (!gids.insert(g.id).second)
        fail(pctx, "group '" + g.id + "' given twice");
      if (g.count < 1)
        fail(pctx, "group counts must be at least 1");
      sum += g.count;
    }
    if (sum > part.max)
      fail(pctx, "the group counts add up to more than the part's maximum");
  }

  for (const auto & r : p.colorRules)
    if (!colorIds.count(r.piece) || !colorIds.count(r.result))
      fail(ctx, "colour rule names an unknown colour");

  if (p.resume) {
    if (!p.solveStatus || p.solveStatus->state != SolveState::Solving)
      fail(ctx, "<resume> needs state=\"solving\"");
    if (p.resume->engine.empty())
      fail(ctx, "<resume> needs an engine");
    if (p.resume->nextSeq < 1)
      fail(ctx, "nextSeq must be at least 1");
    if (!p.resume->state && p.resume->pending.empty())
      fail(ctx, "<resume> needs <state> or <pending>");
    if (p.resume->rotationMode) {
      if (!validRotationMode(*p.resume->rotationMode))
        fail(ctx, "unknown rotation mode");
      /* the mode says whether the search takes turns */
      if (!p.solveStatus->turns || *p.solveStatus->turns != (*p.resume->rotationMode != "off"))
        fail(ctx, "<resume rotationMode> and <solveStatus turns> disagree");
    }
  }
  if (p.solveStatus) {
    if (!(std::isfinite(p.solveStatus->elapsedSeconds) && p.solveStatus->elapsedSeconds >= 0))
      fail(ctx, "elapsedSeconds must be a non-negative number");
  }

  const bool checkMin = !(p.solveStatus && p.solveStatus->state == SolveState::Unknown);

  if (p.resume)
    for (size_t i = 0; i < p.resume->pending.size(); i++) {
      std::map<std::string, std::string> partOf;
      const auto & it = p.resume->pending[i];
      if (it.assemblySeq && *it.assemblySeq < 1)
        fail(ctx, "assemblySeq must be at least 1");
      assembly(p, it.assembly, ctx + ", pending item " + std::to_string(i + 1), checkMin, partOf);
    }

  for (size_t i = 0; i < p.solutions.size(); i++) {
    const auto & s = p.solutions[i];
    const std::string sctx = ctx + ", solution " + std::to_string(i + 1);
    if ((s.assemblySeq && *s.assemblySeq < 1) || (s.solutionSeq && *s.solutionSeq < 1))
      fail(sctx, "sequence numbers start at 1");
    if (s.clearance) {
      if (!s.clearance->play && !s.clearance->bevel)
        fail(sctx, "<clearance> needs <play> or <bevel>");
      if (const auto & pl = s.clearance->play;
          pl && !(0 <= pl->lower && pl->lower <= pl->upper && pl->upper < 1 && pl->atBevel >= 0))
        fail(sctx, "<play> needs 0 <= lower <= upper < 1 and atBevel >= 0");
      if (const auto & bv = s.clearance->bevel;
          bv && !(0 <= bv->lower && bv->lower <= bv->upper && bv->upper < 0.5 && bv->atPlay > 0 && bv->atPlay < 1))
        fail(sctx, "<bevel> needs 0 <= lower <= upper < 0.5 and 0 < atPlay < 1");
    }
    std::map<std::string, std::string> partOf;
    assembly(p, s.assembly, sctx, checkMin, partOf);
    if (s.disassembly && s.summary)
      fail(sctx, "a solution has a <disassembly> or a <disassemblySummary>, not both");

    std::set<std::string> all;
    for (const auto & pl : s.assembly.places)
      all.insert(pl.id);
    const bool trivialOk = all.size() == 1 || indivisible(p, all, partOf);

    if (s.disassembly) {
      if (!s.disassembly->root) {
        if (!trivialOk)
          fail(sctx, "an empty <disassembly/> needs a single piece or a single group");
      } else {
        std::set<std::string> rp(s.disassembly->root->pieces.begin(), s.disassembly->root->pieces.end());
        if (rp != all || rp.size() != s.disassembly->root->pieces.size())
          fail(sctx, "the root <stage> must list every placed piece once");
        stage(p, *s.disassembly->root, sctx, partOf);
      }
    }
    if (s.summary) {
      if (!s.summary->root) {
        if (!trivialOk)
          fail(sctx, "an empty <disassemblySummary/> needs a single piece or a single group");
      } else {
        summary(*s.summary->root, sctx);
      }
    }
  }
}

void Validator::assembly(const Problem & p, const Assembly & a, const std::string & ctx, bool checkMin,
                         std::map<std::string, std::string> & partOf)
{
  if (a.places.empty())
    fail(ctx, "an <assembly> needs at least one <place>");
  std::map<std::string, unsigned int> count;
  for (const auto & pl : a.places) {
    if (!isIdentifier(pl.id))
      fail(ctx, "bad piece id '" + pl.id + "'");
    if (!partOf.emplace(pl.id, pl.part).second)
      fail(ctx, "duplicate piece id '" + pl.id + "'");
    auto it = std::find_if(p.parts.begin(), p.parts.end(), [&](const Part & x) { return x.id == pl.part; });
    if (it == p.parts.end())
      fail(ctx, "piece '" + pl.id + "' names the unknown part '" + pl.part + "'");
    count[pl.part]++;
    turnOrQuat(pl.rot, pl.q, ctx + ", piece '" + pl.id + "'", true);
  }
  for (const auto & part : p.parts) {
    unsigned int c = count[part.id];
    if (c > part.max)
      fail(ctx, "more pieces of part '" + part.id + "' than its maximum");
    if (checkMin && c < part.min)
      fail(ctx, "fewer pieces of part '" + part.id + "' than its minimum");
  }
}

bool Validator::indivisible(const Problem & p, const std::set<std::string> & pcs,
                            const std::map<std::string, std::string> & partOf) const
{
  /* one group g that every piece's part belongs to (how many copies of a
   * part go into which of its groups is the disassembler's choice, so the
   * counts are not checked here) */
  std::map<std::string, unsigned int> perPart;
  for (const auto & id : pcs) {
    auto it = partOf.find(id);
    if (it == partOf.end())
      return false;
    perPart[it->second]++;
  }
  std::set<std::string> candidates;
  bool first = true;
  for (const auto & entry : perPart) {
    const std::string & partId = entry.first;
    auto pt = std::find_if(p.parts.begin(), p.parts.end(), [&](const Part & x) { return x.id == partId; });
    if (pt == p.parts.end())
      return false;
    std::set<std::string> gs;
    for (const auto & g : pt->groups)
      gs.insert(g.id);
    if (first) {
      candidates = gs;
      first = false;
    } else {
      std::set<std::string> both;
      std::set_intersection(candidates.begin(), candidates.end(), gs.begin(), gs.end(),
                            std::inserter(both, both.begin()));
      candidates = both;
    }
  }
  return !candidates.empty();
}

void Validator::stage(const Problem & p, const Stage & s, const std::string & ctx,
                      const std::map<std::string, std::string> & partOf)
{
  const std::string sctx = ctx + ", stage \"" + joinIds(s.pieces) + "\"";
  std::set<std::string> mine(s.pieces.begin(), s.pieces.end());
  if (mine.size() != s.pieces.size())
    fail(sctx, "a piece is listed twice");
  if (mine.size() < 2)
    fail(sctx, "a stage needs at least 2 pieces");

  /* the pieces a move or the exit names: distinct, of the stage */
  auto movers = [&](const PieceList & pl, const std::string & what) {
    std::set<std::string> m;
    if (pl.empty())
      fail(sctx, what + " moves no piece");
    for (const auto & x : pl) {
      if (!mine.count(x))
        fail(sctx, what + " moves '" + x + "', which is not in the stage");
      if (!m.insert(x).second)
        fail(sctx, what + " lists '" + x + "' twice");
    }
    if (m.size() == mine.size())
      fail(sctx, what + " moves every piece of the stage");
    return m;
  };

  for (const auto & mo : s.moves) {
    if (const auto * sl = std::get_if<Slide>(&mo)) {
      movers(sl->pieces, "<slide>");
      if (sl->dn == IVec3{0, 0, 0})
        fail(sctx, "<slide> dn must not be zero");
    } else {
      const auto & t = std::get<Turn>(mo);
      movers(t.pieces, "<turn>");
      if (t.axis > 2)
        fail(sctx, "<turn> axis must be x, y or z");
      /* version 3 turns: quarter turns on the cube grid that are grid
       * symmetries, about a cube centre or a cube corner */
      if (doc.grid != GridId::Bricks)
        fail(sctx, std::string("<turn> needs the bricks grid, not ") + gridName(doc.grid));
      if (t.angle != 90 && t.angle != -90)
        fail(sctx, "<turn> angle must be 90 or -90");
      {
        const double du = 2 * t.pivotU, dv = 2 * t.pivotV;
        if (!(std::abs(du) <= 1e9 && std::abs(dv) <= 1e9) || du != std::floor(du) || dv != std::floor(dv) ||
            (static_cast<long long>(du) - static_cast<long long>(dv)) % 2 != 0)
          fail(sctx, "<turn> pivot must be a cube centre (two integers) or a cube corner (two halves)");
      }
      if (!t.waypoints.empty()) {
        if (t.waypoints.size() < 2)
          fail(sctx, "<waypoints> needs at least 2 triples");
        const auto & f = t.waypoints.front();
        const auto & l = t.waypoints.back();
        if (f != DVec3{0, 0, 0})
          fail(sctx, "<waypoints> must start at 0 0 0");
        if (l != DVec3{t.angle, 0, 0})
          fail(sctx, "<waypoints> must end at the angle, 0 0");
        for (const auto & w : t.waypoints)
          if (!(std::abs(w[0]) <= 1440 && std::abs(w[1]) <= 1e6 && std::abs(w[2]) <= 1e6))
            fail(sctx, "<waypoints> out of range");
      }
    }
  }

  /* the exit and the rest: the two parts of the stage */
  const std::set<std::string> leaving = movers(s.exit.pieces, "<exit>");
  if (s.exit.dn == IVec3{0, 0, 0})
    fail(sctx, "<exit> dn must not be zero");
  if (std::gcd(std::gcd(std::abs((long long)s.exit.dn[0]), std::abs((long long)s.exit.dn[1])),
               std::abs((long long)s.exit.dn[2])) != 1)
    fail(sctx, "<exit> dn must be primitive (its components' greatest common divisor 1)");
  std::set<std::string> rest;
  for (const auto & x : mine)
    if (!leaving.count(x))
      rest.insert(x);

  bool exitStage = false, restStage = false;
  for (const auto & ch : s.children) {
    const std::set<std::string> cp(ch.pieces.begin(), ch.pieces.end());
    bool & seen = cp == leaving ? exitStage : restStage;
    if (cp != leaving && cp != rest)
      fail(sctx, "child stage \"" + joinIds(ch.pieces) + "\" is neither the exit's pieces nor the rest");
    if (seen)
      fail(sctx, "two child stages for the same part");
    seen = true;
    stage(p, ch, ctx, partOf);
  }
  if (!exitStage && leaving.size() > 1 && !indivisible(p, leaving, partOf))
    fail(sctx, "the exit's pieces need a child stage unless they are one group");
  if (!restStage && rest.size() > 1 && !indivisible(p, rest, partOf))
    fail(sctx, "the rest needs a child stage unless it is one group");
}

void Validator::summary(const SummaryNode & n, const std::string & ctx)
{
  if (n.moves < 1 || n.rotations > n.moves - 1 || n.children.size() > 2 ||
      (n.children.size() == 2 && n.children[0].part == n.children[1].part))
    fail(ctx, "<disassemblySummary> node needs moves >= 1, rotations <= moves - 1 and at most one child "
              "per part");
  for (const auto & c : n.children)
    summary(c, ctx);
}

/* ===================================================================== */
/* the writer                                                             */
/* ===================================================================== */

class Writer {
  public:
    explicit Writer(const Document & d) : doc(d) {}
    void document(pugi::xml_node parent);

  private:
    const Document & doc;

    static void attr(pugi::xml_node n, const char * name, const std::string & v)
    {
      n.append_attribute(name).set_value(v.c_str());
    }
    static void textNode(pugi::xml_node n, const std::string & v)
    {
      if (!v.empty())
        n.append_child(pugi::node_pcdata).set_value(v.c_str());
    }
    static std::string ivec(const IVec3 & v) { return fmtList(v); }

    void assembly(pugi::xml_node parent, const Assembly & a);
    void stage(pugi::xml_node parent, const Stage & s);
    void summary(pugi::xml_node parent, const SummaryNode & n, bool root);
};

void Writer::document(pugi::xml_node parent)
{
  auto root = parent.append_child("burrtools");
  attr(root, "version", formatVersion);

  if (doc.meta) {
    const Meta & m = *doc.meta;
    auto me = root.append_child("meta");
    if (m.title) textNode(me.append_child("title"), *m.title);
    if (m.author) textNode(me.append_child("author"), *m.author);
    if (m.generator) {
      auto g = me.append_child("generator");
      attr(g, "name", m.generator->name);
      if (m.generator->version) attr(g, "version", *m.generator->version);
      if (m.generator->url) attr(g, "url", *m.generator->url);
    }
    if (m.comment) {
      auto c = me.append_child("comment");
      attr(c, "popup", m.comment->popup ? "true" : "false");
      textNode(c, m.comment->text);
    }
  }

  attr(root.append_child("grid"), "id", gridName(doc.grid));

  if (doc.physicalModel) {
    auto p = root.append_child("physicalModel");
    attr(p, "play", fmtDouble(doc.physicalModel->play));
    attr(p, "bevel", fmtDouble(doc.physicalModel->bevel));
  }

  if (!doc.colors.empty()) {
    auto cs = root.append_child("colors");
    for (const auto & c : doc.colors) {
      auto e = cs.append_child("color");
      attr(e, "id", c.id);
      char buf[16];
      std::snprintf(buf, sizeof(buf), "#%06x", static_cast<unsigned int>(c.rgb & 0xFFFFFF));
      attr(e, "rgb", buf);
      if (c.name) attr(e, "name", *c.name);
    }
  }

  if (!doc.shapes.empty()) {
    auto ss = root.append_child("shapes");
    for (const auto & s : doc.shapes) {
      auto e = ss.append_child("shape");
      attr(e, "id", s.id);
      if (s.name) attr(e, "name", *s.name);
      if (s.weight != 1) attr(e, "weight", std::to_string(s.weight));
      if (s.workspace) {
        auto w = e.append_child("workspace");
        attr(w, "n", ivec(s.workspace->n));
        attr(w, "size", ivec(s.workspace->size));
      }
      for (const auto & b : s.cells) {
        auto c = e.append_child("cell");
        attr(c, "n", ivec(b.n));
        if (b.k != 0) attr(c, "k", std::to_string(b.k));
        if (b.state == CellState::Variable) attr(c, "state", "variable");
        if (b.color) attr(c, "color", *b.color);
      }
    }
  }

  if (!doc.problems.empty()) {
    auto ps = root.append_child("problems");
    for (const auto & p : doc.problems) {
      auto e = ps.append_child("problem");
      attr(e, "id", p.id);
      if (p.name) attr(e, "name", *p.name);
      if (p.maxHoles) attr(e, "maxHoles", std::to_string(*p.maxHoles));
      if (p.result) attr(e.append_child("result"), "shape", *p.result);
      if (!p.parts.empty()) {
        auto pe = e.append_child("parts");
        for (const auto & pt : p.parts) {
          auto x = pe.append_child("part");
          attr(x, "id", pt.id);
          attr(x, "shape", pt.shape);
          if (pt.fixedCount()) {
            attr(x, "count", std::to_string(pt.min));
          } else {
            attr(x, "min", std::to_string(pt.min));
            attr(x, "max", std::to_string(pt.max));
          }
          for (const auto & g : pt.groups) {
            auto ge = x.append_child("group");
            attr(ge, "id", g.id);
            attr(ge, "count", std::to_string(g.count));
          }
        }
      }
      if (!p.colorRules.empty()) {
        auto ce = e.append_child("colorRules");
        for (const auto & r : p.colorRules) {
          auto a = ce.append_child("allow");
          attr(a, "piece", r.piece);
          attr(a, "result", r.result);
        }
      }
      /* the results, in their own section: the oldest version holding them */
      pugi::xml_node res;
      if (p.solveStatus || p.resume || !p.solutions.empty()) {
        res = e.append_child("results");
        attr(res, "version", formatVersion);
      }
      if (p.solveStatus) {
        auto s = res.append_child("solveStatus");
        attr(s, "state", stateName(p.solveStatus->state));
        attr(s, "assemblies", std::to_string(p.solveStatus->assemblies));
        attr(s, "solutions", std::to_string(p.solveStatus->solutions));
        attr(s, "elapsedSeconds", fmtDouble(p.solveStatus->elapsedSeconds));
        if (p.solveStatus->turns) attr(s, "turns", *p.solveStatus->turns ? "true" : "false");
      }
      if (p.resume) {
        auto r = res.append_child("resume");
        attr(r, "engine", p.resume->engine);
        if (p.resume->rotationMode) attr(r, "rotationMode", *p.resume->rotationMode);
        if (p.resume->nextSeq != 1) attr(r, "nextSeq", std::to_string(p.resume->nextSeq));
        if (p.resume->state) textNode(r.append_child("state"), *p.resume->state);
        if (!p.resume->pending.empty()) {
          auto pe = r.append_child("pending");
          for (const auto & it : p.resume->pending) {
            auto ie = pe.append_child("item");
            if (it.assemblySeq) attr(ie, "assemblySeq", std::to_string(*it.assemblySeq));
            assembly(ie, it.assembly);
          }
        }
      }
      if (!p.solutions.empty()) {
        auto se = res.append_child("solutions");
        for (const auto & s : p.solutions) {
          auto x = se.append_child("solution");
          if (s.assemblySeq) attr(x, "assemblySeq", std::to_string(*s.assemblySeq));
          if (s.solutionSeq) attr(x, "solutionSeq", std::to_string(*s.solutionSeq));
          if (s.clearance) {
            auto c = x.append_child("clearance");
            if (const auto & pl = s.clearance->play) {
              auto pe = c.append_child("play");
              attr(pe, "lower", fmtDouble(pl->lower));
              attr(pe, "upper", fmtDouble(pl->upper));
              attr(pe, "atBevel", fmtDouble(pl->atBevel));
            }
            if (const auto & bv = s.clearance->bevel) {
              auto be = c.append_child("bevel");
              attr(be, "lower", fmtDouble(bv->lower));
              attr(be, "upper", fmtDouble(bv->upper));
              attr(be, "atPlay", fmtDouble(bv->atPlay));
            }
          }
          assembly(x, s.assembly);
          if (s.disassembly) {
            auto d = x.append_child("disassembly");
            if (s.disassembly->root) stage(d, *s.disassembly->root);
          } else if (s.summary) {
            auto d = x.append_child("disassemblySummary");
            if (s.summary->root) summary(d, *s.summary->root, true);
          }
        }
      }
    }
  }
}

void Writer::assembly(pugi::xml_node parent, const Assembly & a)
{
  auto e = parent.append_child("assembly");
  for (const auto & p : a.places) {
    auto x = e.append_child("place");
    attr(x, "id", p.id);
    attr(x, "part", p.part);
    if (p.rot) attr(x, "rot", *p.rot);
    if (p.q) attr(x, "q", fmtList(*p.q));
    attr(x, "t", ivec(p.t));
  }
}

void Writer::stage(pugi::xml_node parent, const Stage & s)
{
  auto e = parent.append_child("stage");
  attr(e, "pieces", joinIds(s.pieces));
  for (const auto & mo : s.moves) {
    if (const auto * sl = std::get_if<Slide>(&mo)) {
      auto x = e.append_child("slide");
      attr(x, "pieces", joinIds(sl->pieces));
      attr(x, "dn", ivec(sl->dn));
    } else {
      const auto & t = std::get<Turn>(mo);
      auto x = e.append_child("turn");
      attr(x, "pieces", joinIds(t.pieces));
      attr(x, "axis", axisName(t.axis));
      attr(x, "pivot", fmtDouble(t.pivotU) + " " + fmtDouble(t.pivotV));
      attr(x, "angle", fmtDouble(t.angle));
      if (!t.waypoints.empty()) {
        std::string w = "\n";
        for (const auto & p : t.waypoints)
          w += fmtList(p) + "\n";
        textNode(x.append_child("waypoints"), w);
      }
    }
  }
  auto xe = e.append_child("exit");
  attr(xe, "pieces", joinIds(s.exit.pieces));
  attr(xe, "dn", ivec(s.exit.dn));
  for (const auto & c : s.children)
    stage(e, c);
}

void Writer::summary(pugi::xml_node parent, const SummaryNode & n, bool root)
{
  auto e = parent.append_child("node");
  if (!root)
    attr(e, "part", n.part == SummaryPart::Exit ? "exit" : "rest");
  attr(e, "moves", std::to_string(n.moves));
  if (n.rotations) attr(e, "rotations", std::to_string(n.rotations));
  for (const auto & c : n.children)
    summary(e, c, false);
}

/* the root and, for the envelope, the <burrtools> inside it */
pugi::xml_node v3Root(const pugi::xml_document & d, bool * wrapped)
{
  auto root = d.document_element();
  if (!root)
    return {};
  if (std::string_view(root.name()) == "burrtools") {
    *wrapped = false;
    return root;
  }
  if (std::string_view(root.name()) == "puzzle" && std::string_view(root.attribute("version").value()) == "2") {
    for (auto c : root.children())
      if (c.type() == pugi::node_element && std::string_view(c.name()) == "burrtools") {
        *wrapped = true;
        return c;
      }
  }
  return {};
}

constexpr unsigned int parseFlags = pugi::parse_default | pugi::parse_declaration;

} // namespace

/* ===================================================================== */
/* public functions                                                       */
/* ===================================================================== */

FileKind detect(std::string_view xml)
{
  pugi::xml_document d;
  if (!d.load_buffer(xml.data(), xml.size(), parseFlags, pugi::encoding_utf8))
    return FileKind::Legacy;
  bool wrapped = false;
  if (!v3Root(d, &wrapped))
    return FileKind::Legacy;
  return wrapped ? FileKind::V3Wrapped : FileKind::V3Standalone;
}

Document read(std::string_view xml)
{
  pugi::xml_document d;
  auto res = d.load_buffer(xml.data(), xml.size(), parseFlags, pugi::encoding_utf8);
  if (!res) {
    size_t line = 1 + std::count(xml.begin(), xml.begin() + std::min<size_t>(res.offset, xml.size()), '\n');
    throw FormatError(std::string("v3 puzzle file, line ") + std::to_string(line) + ": malformed XML: " + res.description());
  }
  bool wrapped = false;
  auto root = v3Root(d, &wrapped);
  if (!root)
    throw FormatError("not a v3 puzzle file: neither <burrtools> nor <puzzle version=\"2\"> holding one");
  Document doc = Reader(xml).document(root);
  validate(doc);
  return doc;
}

void validate(const Document & doc)
{
  Validator(doc).run();
}

std::string envelopeNotice(const Document & doc)
{
  std::string s =
      "This puzzle requires BurrTools 0.9 or newer and cannot be opened in this version.\n"
      "Please download the latest version from:\n";
  s += releasesUrl;
  s += "\n\n"
       "Do not save this file in this older version of BurrTools, or the puzzle data will be lost.\n"
       "(You can copy the link via Edit Comment.)";
  if (doc.meta && doc.meta->comment && !doc.meta->comment->text.empty()) {
    std::string c;
    for (char ch : doc.meta->comment->text)
      if (ch != '@' && ch != '%')
        c += ch;
    s += "\n\n--- Puzzle description ---\n" + c;
  }
  return s;
}

void write(const Document & doc, std::ostream & out, Envelope envelope)
{
  validate(doc);

  pugi::xml_document d;
  auto decl = d.append_child(pugi::node_declaration);
  decl.append_attribute("version").set_value("1.0");
  decl.append_attribute("encoding").set_value("UTF-8");

  pugi::xml_node parent = d;
  if (envelope == Envelope::V2) {
    auto pz = d.append_child("puzzle");
    pz.append_attribute("version").set_value("2");
    pz.append_child("gridType").append_attribute("type").set_value("0");
    auto c = pz.append_child("comment");
    c.append_attribute("popup").set_value("");
    c.append_child(pugi::node_pcdata).set_value(envelopeNotice(doc).c_str());
    parent = pz;
  }
  Writer(doc).document(parent);

  d.save(out, "  ", pugi::format_indent, pugi::encoding_utf8);
}

std::string write(const Document & doc, Envelope envelope)
{
  std::ostringstream s;
  write(doc, s, envelope);
  return s.str();
}

} // namespace v3
