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
#include "xmpuzzle_v3_ids.h"
#include "v3_grids.h"

#include "../../tools/versionnumber.h"

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <climits>
#include <cmath>
#include <numeric>
#include <cstdio>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <utility>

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

constexpr GridInfo gridInfos[] = {
  {GridId::Bricks, "bricks", 1, TurnGroup::O},
  {GridId::TriangularPrism, "triangular-prism", 2, TurnGroup::D6},
  {GridId::RhombicTetrahedra, "rhombic-tetrahedra", 24, TurnGroup::O},
  {GridId::OctahedralTetrahedra, "octahedral-tetrahedra", 10, TurnGroup::O},
  {GridId::Spheres, "spheres", 1, TurnGroup::Quaternion},
};

const GridInfo & info(GridId g)
{
  for (const auto & i : gridInfos)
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
  for (const auto & i : gridInfos)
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
  return grids::turnIndex(g, rot).has_value();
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

namespace {

/* the cube turns a sphere piece can make */
struct NamedQuat {
  const char * name;
  IntQuat q;
};

constexpr NamedQuat kNamedQuats[] = {
  {"id", {1, 0, 0, 0}},
  {"x90", {1, 1, 0, 0}}, {"x180", {0, 1, 0, 0}}, {"x270", {1, -1, 0, 0}},
  {"y90", {1, 0, 1, 0}}, {"y180", {0, 0, 1, 0}}, {"y270", {1, 0, -1, 0}},
  {"z90", {1, 0, 0, 1}}, {"z180", {0, 0, 0, 1}}, {"z270", {1, 0, 0, -1}},
  {"xy180", {0, 1, 1, 0}}, {"x-y180", {0, 1, -1, 0}},
  {"xz180", {0, 1, 0, 1}}, {"x-z180", {0, 1, 0, -1}},
  {"yz180", {0, 0, 1, 1}}, {"y-z180", {0, 0, 1, -1}},
  {"xyz120", {1, 1, 1, 1}}, {"xyz240", {1, -1, -1, -1}},
  {"xy-z120", {1, 1, 1, -1}}, {"xy-z240", {1, -1, -1, 1}},
  {"x-yz120", {1, 1, -1, 1}}, {"x-yz240", {1, -1, 1, -1}},
  {"-xyz120", {1, -1, 1, 1}}, {"-xyz240", {1, 1, -1, -1}},
};

} // namespace

std::optional<IntQuat> namedQuaternion(std::string_view name)
{
  for (const auto & e : kNamedQuats)
    if (name == e.name)
      return e.q;
  return std::nullopt;
}

std::optional<std::string_view> quaternionName(const IntQuat & q)
{
  for (const auto & e : kNamedQuats)
    if (q == e.q)
      return e.name;
  return std::nullopt;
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

/* takes the next word off the front of s, an empty one at its end */
std::string_view nextWord(std::string_view & s)
{
  size_t b = 0;
  while (b < s.size() && isWs(s[b])) b++;
  size_t e = b;
  while (e < s.size() && !isWs(s[e])) e++;
  const std::string_view w = s.substr(b, e - b);
  s.remove_prefix(e);
  return w;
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

bool validSearchSort(std::string_view s)
{
  return s == "found" || s == "moves" || s == "level" || s == "pieces";
}

/* the message for a file of another format version: who wrote it, as far
 * as the file says (without trusting anything else in it), and our release
 * page. No link from the file is shown, not even one posing as the
 * program's name or version. */
std::string otherVersionNotice(pugi::xml_node root, std::string_view ver)
{
  auto g = root.child("meta").child("generator");
  std::string name = g.attribute("name").value(), version = g.attribute("version").value();
  // no line breaks, and no '@', which FLTK's messages take for a symbol
  auto printable = [](const std::string & t) {
    return t.size() < 100 && isXmlText(t) &&
           std::none_of(t.begin(), t.end(), [](char c) { return static_cast<unsigned char>(c) < ' ' || c == '@'; });
  };
  if (!printable(name) || name.find_first_of(".:/") != std::string::npos) name.clear();
  if (!printable(version) || version.find_first_of(":/") != std::string::npos ||
      version.find_first_of("0123456789") != 0)
    version.clear();
  std::string by;
  if (!name.empty())
    by = " by " + name + (version.empty() ? "" : " " + version);
  return "This puzzle file was created" + by + " in file format version " +
         (printable(std::string(ver)) ? std::string(ver) : std::string("?")) +
         ", which this version of BurrTools cannot read. Please download a newer version from:\n" +
         releasesUrl;
}

/* a lattice vector (position, shift, by, direction, size): components up to 2^24 in size,
 * so that a program can add many of them without overflow */
constexpr long long kMaxComponent = 1 << 24;
constexpr long long kMaxCells = 1 << 24;   ///< of all shapes together
constexpr long long kMaxQuatComponent = 1LL << 40;
/* how deep <exit>s nest: the reader, the validator and the
 * bridge go down them recursively, so a hostile file must not nest them
 * deeper than a stack holds (each level splits off at least one piece,
 * so a real disassembly is far from it) */
constexpr unsigned int kMaxDepth = 1000;

/* ===================================================================== */
/* the reader                                                             */
/* ===================================================================== */

class Reader {
  public:
    Reader(std::string_view buf, const std::set<size_t> * streamed = nullptr)
      : buffer(buf), streamedProblems(streamed) {}

    Document document(pugi::xml_node root);
    void setCurrentGrid(GridId g) { currentGrid = g; }
    Problem problem(pugi::xml_node n, bool streamedSolutions = false);
    Solution solution(pugi::xml_node n);

  private:
    std::string_view buffer;
    const std::set<size_t> * streamedProblems = nullptr;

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

    IVec3 ivec3(pugi::xml_node n, const char * name, std::string_view v, int lo = -kMaxComponent)
    {
      std::array<std::string_view, 3> t;
      std::string_view left = v;
      for (auto & w : t)
        w = nextWord(left);
      if (t[2].empty() || !nextWord(left).empty())
        fail(n, std::string("'") + name + "' must be 3 integers");
      IVec3 r;
      for (int i = 0; i < 3; i++)
        r[i] = static_cast<int>(integer(n, name, t[i], std::max<long long>(lo, -kMaxComponent), kMaxComponent));
      return r;
    }

    IntQuat quat(pugi::xml_node n, const char * name, std::string_view v)
    {
      auto t = splitWs(v);
      if (t.size() != 4)
        fail(n, std::string("'") + name + "' must be 4 integers");
      IntQuat r;
      for (int i = 0; i < 4; i++)
        r[i] = integer(n, name, t[i], -kMaxQuatComponent, kMaxQuatComponent);
      return r;
    }

    PieceList pieces(pugi::xml_node n, const char * name, size_t min)
    {
      const std::string_view all = req(n, name);
      size_t count = 0;
      for (std::string_view left = all; !nextWord(left).empty();)
        count++;
      if (count < min)
        fail(n, std::string("'") + name + "' must list at least " + std::to_string(min) + " piece(s)");
      PieceList r;
      r.reserve(count);
      std::string_view left = all;
      for (size_t i = 0; i < count; i++)
        r.push_back(id(n, name, nextWord(left)));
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
    void cells(pugi::xml_node n, std::vector<ShapeCell> & to);
    Part part(pugi::xml_node n);
    SolveStatus solveStatus(pugi::xml_node n);
    SolverSettings solverSettings(pugi::xml_node n);
    Resume resume(pugi::xml_node n);
    Assembly assembly(pugi::xml_node n);
    Turn turn(pugi::xml_node n);
    Slide slide(pugi::xml_node n);
    void moveList(Children & c, std::vector<Separation> & to);
    SummaryExit summaryExit(pugi::xml_node n);
    std::vector<double> numberList(pugi::xml_node n, std::string_view s);
    GridId currentGrid = GridId::Bricks;

    unsigned int depth = 0;
    struct Deeper {
      Reader & rd;
      Deeper(Reader & r, pugi::xml_node n) : rd(r)
      {
        if (++rd.depth > kMaxDepth) {
          rd.depth--;
          rd.fail(n, "nested more than 1000 levels deep");
        }
      }
      ~Deeper() { rd.depth--; }
      Deeper(const Deeper &) = delete;
      Deeper & operator=(const Deeper &) = delete;
    };
};

Document Reader::document(pugi::xml_node root)
{
  Document doc;

  // the version first: a newer format may give <puzzle> more attributes
  if (std::string_view ver = req(root, "version"); ver != formatVersion)
    throw NewerFormatError(otherVersionNotice(root, ver));
  /* development versions wrote another <puzzle version="3">, with v2's layout */
  if (root.child("gridType"))
    throw FormatError(std::string("This puzzle file has format version 3 of a development version, which this "
                                  "BurrTools cannot read. Please download the latest version from ") + releasesUrl);
  attrs(root, {"version"});

  Children c(*this, root);

  if (auto m = c.opt("meta"))
    doc.meta = meta(m);

  {
    auto g = c.req("grid");
    attrs(g, {"type"});
    std::string_view gid = req(g, "type");
    auto gg = gridFromName(gid);
    if (!gg)
      fail(g, "unknown grid '" + std::string(gid) + "'");
    doc.grid = *gg;
    currentGrid = *gg;
    Children(*this, g).end();
  }

  if (auto cs = c.opt("colors")) {
    attrs(cs, {});
    Children cc(*this, cs);
    for (auto col : cc.many("color")) {
      attrs(col, {"id", "rgb"});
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
    size_t pidx = 0;
    for (auto p : cc.many("problem")) {
      const bool streamed = streamedProblems && streamedProblems->count(pidx) > 0;
      doc.problems.push_back(problem(p, streamed));
      pidx++;
    }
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
    if (nm == "generator") {
      once(m.generator.has_value());
      attrs(c, {"name", "version"});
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

/* a <cell> or a <cellArea>, once for each kind it lists */
void Reader::cells(pugi::xml_node n, std::vector<ShapeCell> & to)
{
  const bool area = std::string_view(n.name()) == "cellArea";
  if (area)
    attrs(n, {"position", "size", "kind", "state", "color"});
  else
    attrs(n, {"position", "kind", "state", "color"});
  ShapeCell b;
  b.n = ivec3(n, "position", req(n, "position"));
  if (auto s = opt(n, "state")) {
    if (*s == "filled") b.state = CellState::Filled;
    else if (*s == "variable") b.state = CellState::Variable;
    else fail(n, "unknown cell state '" + std::string(*s) + "'");
  }
  if (auto col = opt(n, "color"))
    b.color = id(n, "color", *col);
  if (area)
    b.size = ivec3(n, "size", req(n, "size"), 1);
  Children(*this, n).end();
  if (auto k = opt(n, "kind")) {
    const auto kinds = splitWs(*k);
    if (kinds.empty())
      fail(n, "'kind' must list at least one cell kind");
    for (auto x : kinds) {
      b.k = uint32(n, "kind", x);
      to.push_back(b);
    }
  } else {
    to.push_back(std::move(b));
  }
}

Shape Reader::shape(pugi::xml_node n)
{
  attrs(n, {"id", "name", "weight"});
  Shape s;
  s.id = reqId(n, "id");
  if (auto nm = opt(n, "name"))
    s.name = std::string(*nm);
  if (auto w = opt(n, "weight"))
    s.weight = static_cast<int>(integer(n, "weight", *w, INT_MIN, INT_MAX));
  Children c(*this, n);
  if (auto w = c.opt("workspace")) {
    attrs(w, {"position", "size"});
    Workspace ws;
    auto wn = opt(w, "position");
    auto wsize = opt(w, "size");
    if (wn.has_value() != wsize.has_value())
      fail(w, "<workspace> needs both position and size, or neither");
    if (wn && wsize) {
      ws.n = ivec3(w, "position", *wn);
      ws.size = ivec3(w, "size", *wsize, 1);
    }
    Children wc(*this, w);
    for (auto pm : wc.many("param")) {
      attrs(pm, {"name", "value"});
      WorkspaceParam p;
      p.name = std::string(req(pm, "name"));
      if (p.name != "box")
        fail(pm, "unknown workspace <param> name '" + p.name + "' (only 'box' is valid in v3)");
      p.value = std::string(req(pm, "value"));
      Children(*this, pm).end();
      ws.params.push_back(std::move(p));
    }
    wc.end();
    if (!ws.n && ws.params.empty())
      fail(w, "<workspace> must have position and size or at least one <param>");
    s.workspace = std::move(ws);
  }
  for (;;) {
    auto x = c.opt("cell");
    if (!x)
      x = c.opt("cellArea");
    if (!x)
      break;
    cells(x, s.cells);
  }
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
    if (p.min > p.max)
      fail(n, "<part> needs min <= max");
  }
  Children(*this, n).end();
  return p;
}

SolveStatus Reader::solveStatus(pugi::xml_node n)
{
  attrs(n, {"state", "assemblies", "solutions", "elapsedSeconds", "rotations"});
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
  if (auto t = opt(n, "rotations"))
    s.rotations = boolean(n, "rotations", *t);
  Children(*this, n).end();
  return s;
}

Assembly Reader::assembly(pugi::xml_node n)
{
  attrs(n, {});
  Assembly a;
  Children c(*this, n);
  for (auto p : c.many("piece")) {
    attrs(p, {"id", "part", "rot", "shift"});
    Place pl;
    pl.id = reqId(p, "id");
    pl.part = reqId(p, "part");
    std::string_view rot = req(p, "rot");
    if (turnGroup(currentGrid) != TurnGroup::Quaternion)
      pl.rot = std::string(rot);
    else if (auto q = namedQuaternion(rot))
      pl.q = *q;
    else if (splitWs(rot).size() == 4)
      pl.q = quat(p, "rot", rot);
    else
      fail(p, "'" + std::string(rot) + "' is neither a named rotation nor a primitive integer quaternion");
    pl.t = ivec3(p, "shift", req(p, "shift"));
    Children(*this, p).end();
    a.places.push_back(std::move(pl));
  }
  if (a.places.empty())
    fail(n, "<assembly> needs at least one <piece>");
  c.end();
  return a;
}

SolverSettings Reader::solverSettings(pugi::xml_node n)
{
  attrs(n, {"rotationMode", "disassemble", "keepDisassemblies", "countOnly", "thoroughRotationCheck",
            "sort", "limit", "keepEvery"});
  SolverSettings s;
  if (auto m = opt(n, "rotationMode")) {
    if (!validRotationMode(*m))
      fail(n, "unknown rotation mode '" + std::string(*m) + "'");
    s.rotationMode = std::string(*m);
  }
  /* more than the mode: then all the rest */
  bool more = false;
  for (auto a : n.attributes())
    more = more || std::string_view(a.name()) != "rotationMode";
  if (more) {
    SolverSettings::Search r;
    auto flag = [&](const char * name) { return boolean(n, name, req(n, name)); };
    r.disassemble = flag("disassemble");
    r.keepDisassemblies = flag("keepDisassemblies");
    r.countOnly = flag("countOnly");
    r.thoroughRotationCheck = flag("thoroughRotationCheck");
    r.sort = std::string(req(n, "sort"));
    if (!validSearchSort(r.sort))
      fail(n, "unknown sort '" + r.sort + "'");
    r.limit = uint32(n, "limit", req(n, "limit"), 1);
    r.keepEvery = uint32(n, "keepEvery", req(n, "keepEvery"), 1);
    s.search = std::move(r);
  }
  if (!s.rotationMode && !s.search)
    fail(n, "<solverSettings> must not be empty (leave it out instead)");
  Children(*this, n).end();
  return s;
}

Resume Reader::resume(pugi::xml_node n)
{
  attrs(n, {"engine"});
  Resume r;
  std::string_view e = req(n, "engine");
  if (splitWs(e).empty())
    fail(n, "<resume> needs a non-empty engine");
  r.engine = std::string(e);
  Children c(*this, n);
  if (auto st = c.opt("state")) {
    attrs(st, {});
    r.state = text(st);
  }
  if (auto pe = c.opt("pending")) {
    attrs(pe, {});
    Children pc(*this, pe);
    for (auto it : pc.many("item")) {
      attrs(it, {});
      PendingItem item;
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

Slide Reader::slide(pugi::xml_node x)
{
  attrs(x, {"pieces", "by"});
  Slide sl;
  sl.pieces = pieces(x, "pieces", 1);
  sl.dn = ivec3(x, "by", req(x, "by"));
  Children(*this, x).end();
  return sl;
}

/* the moves and exits left in c: the last one is an <exit> */
void Reader::moveList(Children & c, std::vector<Separation> & to)
{
  while (c.more()) {
    Separation & s = to.emplace_back();
    while (true) {
      if (auto x = c.opt("slide")) {
        s.moves.emplace_back(slide(x));
      } else if (auto y = c.opt("rotation")) {
        s.moves.emplace_back(turn(y));
      } else if (auto z = c.opt("step")) {
        attrs(z, {});
        CoordinatedStep st;
        Children sc(*this, z);
        for (auto xs : sc.many("slide"))
          st.moves.emplace_back(slide(xs));
        sc.end();
        if (st.moves.size() < 2)
          fail(z, "<step> needs at least 2 simultaneous <slide> moves");
        s.moves.emplace_back(std::move(st));
      } else {
        break;
      }
    }
    auto e = c.req("exit");
    Deeper deeper(*this, e);
    attrs(e, {"pieces", "direction"});
    s.exit.pieces = pieces(e, "pieces", 1);
    s.exit.dn = ivec3(e, "direction", req(e, "direction"));
    Children ec(*this, e);
    moveList(ec, s.inside);
  }
}

SummaryExit Reader::summaryExit(pugi::xml_node n)
{
  Deeper deeper(*this, n);
  attrs(n, {"moves", "rotations"});
  SummaryExit s;
  s.moves = uint32(n, "moves", req(n, "moves"), 1);
  if (auto r = opt(n, "rotations")) s.rotations = uint32(n, "rotations", *r);
  Children c(*this, n);
  for (auto ch : c.many("exit"))
    s.inside.push_back(summaryExit(ch));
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
    moveList(dc, dis.separations);
    s.disassembly = std::move(dis);
  } else if (auto d2 = c.opt("disassemblySummary")) {
    attrs(d2, {});
    DisassemblySummary sum;
    Children dc(*this, d2);
    for (auto x : dc.many("exit"))
      sum.exits.push_back(summaryExit(x));
    dc.end();
    s.summary = std::move(sum);
  }
  if (auto d = c.opt("difficulty")) {
    attrs(d, {"apart", "turns"});
    Difficulty k;
    k.apart = boolean(d, "apart", req(d, "apart"));
    k.turns = boolean(d, "turns", req(d, "turns"));
    Children dc(*this, d);
    for (auto x : dc.many("stage")) {
      attrs(x, {"moves", "expected", "choices", "positions", "complete"});
      k.stages.push_back({uint32(x, "moves", req(x, "moves")), number(x, "expected", req(x, "expected")),
                          number(x, "choices", req(x, "choices")), uint32(x, "positions", req(x, "positions")),
                          boolean(x, "complete", req(x, "complete"))});
      Children(*this, x).end();
    }
    dc.end();
    s.difficulty = std::move(k);
  }
  c.end();
  return s;
}

Problem Reader::problem(pugi::xml_node n, bool streamedSolutions)
{
  attrs(n, {"id", "type", "name"});
  Problem p;
  p.id = reqId(n, "id");
  if (auto nm = opt(n, "name")) p.name = std::string(*nm);
  if (const auto type = req(n, "type"); type != problemType)
    fail(n, "problem type '" + std::string(type) + "' is not known, only '" + problemType + "'");
  Children c(*this, n);
  if (auto pm = c.opt("physicalModel")) {
    attrs(pm, {"play", "bevel"});
    PhysicalModel m;
    m.play = number(pm, "play", req(pm, "play"));
    m.bevel = number(pm, "bevel", req(pm, "bevel"));
    Children(*this, pm).end();
    p.physicalModel = m;
  }
  if (auto mv = c.opt("movement")) {
    attrs(mv, {"rotations"});
    p.rotations = boolean(mv, "rotations", req(mv, "rotations"));
    Children(*this, mv).end();
  }
  if (auto as = c.opt("assembled")) {
    attrs(as, {"shape", "maxHoles"});
    if (opt(as, "shape")) p.assembled = reqId(as, "shape");
    if (auto mh = opt(as, "maxHoles")) p.maxHoles = uint64(as, "maxHoles", *mh);
    if (!p.assembled && !p.maxHoles)
      fail(as, "<assembled> needs a shape or maxHoles (leave it out instead)");
    Children(*this, as).end();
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
      attrs(a, {"pieceColor", "assembledColor"});
      p.colorRules.push_back({reqId(a, "pieceColor"), reqId(a, "assembledColor")});
      Children(*this, a).end();
    }
    if (p.colorRules.empty())
      fail(cr, "<colorRules> must not be empty (leave it out instead)");
    cc.end();
  }
  if (auto gs = c.opt("goal")) {
    attrs(gs, {});
    Children gc(*this, gs);
    std::set<std::string> ids;
    for (auto g : gc.many("group")) {
      attrs(g, {"id"});
      const std::string id = reqId(g, "id");
      if (!ids.insert(id).second)
        fail(g, "duplicate group id '" + id + "'");
      Children mc(*this, g);
      bool any = false;
      for (auto m : mc.many("member")) {
        attrs(m, {"part", "count"});
        const std::string ref = reqId(m, "part");
        auto pt = std::find_if(p.parts.begin(), p.parts.end(), [&](const Part & x) { return x.id == ref; });
        if (pt == p.parts.end())
          fail(m, "unknown part '" + ref + "'");
        pt->groups.push_back({id, uint32(m, "count", req(m, "count"), 1)});
        Children(*this, m).end();
        any = true;
      }
      if (!any)
        fail(g, "<group> needs a <member>");
      mc.end();
    }
    if (ids.empty())
      fail(gs, "<goal> must not be empty (leave it out instead)");
    gc.end();
  }
  if (auto rs = c.opt("results")) {
    attrs(rs, {});
    Children rc(*this, rs);
    if (auto ss = rc.opt("solveStatus"))
      p.solveStatus = solveStatus(ss);
    if (auto se = rc.opt("solverSettings")) {
      if (!p.solveStatus)
        fail(se, "<solverSettings> needs <solveStatus> before it");
      p.solverSettings = solverSettings(se);
    }
    if (auto r = rc.opt("resume")) {
      if (!p.solveStatus || p.solveStatus->state != SolveState::Solving)
        fail(r, "<resume> needs <solveStatus state=\"solving\"> before it");
      p.resume = resume(r);
    }
    if (auto sols = rc.opt("solutions")) {
      attrs(sols, {});
      if (streamedSolutions) {
        Children(*this, sols).end();
      } else {
        Children sc(*this, sols);
        for (auto s : sc.many("solution"))
          p.solutions.push_back(solution(s));
        if (p.solutions.empty())
          fail(sols, "<solutions> must not be empty (leave it out instead)");
        sc.end();
      }
    }
    if (rc.empty())
      fail(rs, "<results> must not be empty (leave it out instead)");
    rc.end();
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
    void validateSolution(const Problem & p, const Solution & s, size_t solIndex);
    /** a problem's own rules (and its solutions'), for readStreaming */
    void validateProblem(const Problem & p) { problem(p); }

  private:
    const Document & doc;
    std::set<std::string> colorIds;
    std::set<std::string> shapeIds;
    long long cellCount = 0;   ///< cells of all shapes so far
    unsigned int depth = 0;

    /* The pieces and parts of the assembly checked last, as numbers. Nearly
     * always the next solution of the problem places the same pieces, and
     * then its ids need no checking again. */
    const Problem * current = nullptr;   ///< whose parts these are
    IdTable parts;
    IdTable places;
    std::vector<unsigned int> partOfPlace;
    bool placesChecked = false;
    /* marks for sets of pieces: a piece is in the newest one if it has its number */
    std::vector<unsigned int> marks;
    unsigned int lastMark = 0;
    unsigned int newMark(void)
    {
      if (marks.size() < places.size())
        marks.resize(places.size(), 0);
      if (++lastMark == 0) {
        std::fill(marks.begin(), marks.end(), 0);
        lastMark = 1;
      }
      return lastMark;
    }

    /* which list of moves and exits each piece is in */
    std::vector<unsigned int> listOf;
    unsigned int lastList = 0;

    /* The number of an exit in its list, and of the exit that list is in:
     * "2.1" is the first one inside the second. */
    struct ExitNumber {
      const ExitNumber * outer;
      size_t number;

      std::string text(void) const { return (outer ? outer->text() + "." : "") + std::to_string(number); }
    };

    /* A place in the file for messages. They are made for every exit and
     * piece and hardly ever read, so the text is put together only then. */
    struct Where {
      const Problem & problem;
      const char * what;                   ///< ", solution " or ", pending item "
      size_t number;
      const ExitNumber * exit = nullptr;
      const std::string * piece = nullptr;

      std::string text(void) const
      {
        std::string t = "problem '" + problem.id + "'" + what + std::to_string(number);
        if (exit)
          t += ", exit " + exit->text();
        if (piece)
          t += ", piece '" + *piece + "'";
        return t;
      }
    };
    [[noreturn]] static void fail(const Where & w, const std::string & msg) { fail(w.text(), msg); }

    struct Deeper {
      Validator & v;
      Deeper(Validator & val, const Where & ctx) : v(val)
      {
        if (++v.depth > kMaxDepth) {
          v.depth--;
          fail(ctx, "nested more than 1000 levels deep");
        }
      }
      ~Deeper() { v.depth--; }
      Deeper(const Deeper &) = delete;
      Deeper & operator=(const Deeper &) = delete;
    };

    static bool validIvec3(const IVec3 & v, long long lo = -kMaxComponent)
    {
      for (int i = 0; i < 3; i++)
        if (v[i] < lo || v[i] > kMaxComponent)
          return false;
      return true;
    }

    [[noreturn]] static void fail(const std::string & ctx, const std::string & msg)
    {
      throw FormatError("v3 puzzle file, " + ctx + ": " + msg);
    }

    void shape(const Shape & s);
    void problem(const Problem & p);
    void assembly(const Problem & p, const Assembly & a, const Where & ctx);
    bool indivisible(const Problem & p, const Assembly & a) const;
    void moveList(const std::vector<Separation> & list, unsigned int self, size_t count, const Where & ctx);
    void separation(const Separation & s, unsigned int self, size_t & count, const Where & sctx);
    void summary(const std::vector<SummaryExit> & list, const Where & ctx);
    void turnOrQuat(const std::optional<std::string> & rot, const std::optional<IntQuat> & q,
                    const Where & ctx, bool required);
};

void Validator::run(void)
{
  auto text = [](const std::optional<std::string> & t, const std::string & what) {
    if (t && !isXmlText(*t))
      fail(what, "the text is no valid UTF-8 or holds characters XML does not allow");
  };
  if (doc.meta) {
    if (doc.meta->generator) {
      const Generator & g = *doc.meta->generator;
      text(g.name, "<generator>");
      text(g.version, "<generator>");
      // as the reader wants them
      if (splitWs(g.name).empty() || (g.version && splitWs(*g.version).empty()))
        fail("<generator>", "its name and version must not be empty");
    }
    if (doc.meta->comment)
      text(doc.meta->comment->text, "<comment>");
  }
  for (const auto & s : doc.shapes)
    text(s.name, "shape '" + s.id + "'");
  for (const auto & p : doc.problems) {
    text(p.name, "problem '" + p.id + "'");
    if (p.resume) {
      text(p.resume->engine, "problem '" + p.id + "', <resume>");
      text(p.resume->state, "problem '" + p.id + "', <resume>");
    }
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

/* The cells of a shape so far, a bit each, in blocks of 8 x 8 x 8. Areas are
 * added by the block, so that a large one costs little time and memory. */
class CellSet {
  public:
    /* adds the cells of an area; returns one that was there already, if any */
    std::optional<IVec3> add(const ShapeCell & a)
    {
      IVec3 lo, hi;       // the first and the last block
      for (int i = 0; i < 3; i++) {
        lo[i] = a.n[i] >> 3;
        hi[i] = (a.n[i] + a.size[i] - 1) >> 3;
      }
      for (int bx = lo[0]; bx <= hi[0]; bx++)
        for (int by = lo[1]; by <= hi[1]; by++)
          for (int bz = lo[2]; bz <= hi[2]; bz++) {
            Block & b = block({bx, by, bz, static_cast<int>(a.k)});
            int from[3], to[3];       // in the block, both included
            const int at[3] = {bx, by, bz};
            for (int i = 0; i < 3; i++) {
              from[i] = std::max(a.n[i] - at[i] * 8, 0);
              to[i] = std::min(a.n[i] + a.size[i] - 1 - at[i] * 8, 7);
            }
            const unsigned int run = (0xFFu << from[2]) & (0xFFu >> (7 - to[2]));
            for (int x = from[0]; x <= to[0]; x++)
              for (int y = from[1]; y <= to[1]; y++) {
                std::uint8_t & bits = b[static_cast<size_t>(x * 8 + y)];
                if (const unsigned int twice = bits & run)
                  return IVec3{bx * 8 + x, by * 8 + y, bz * 8 + std::countr_zero(twice)};
                bits = static_cast<std::uint8_t>(bits | run);
              }
          }
      return std::nullopt;
    }

  private:
    using Key = std::array<int, 4>;
    using Block = std::array<std::uint8_t, 64>;
    struct Hash {
      size_t operator()(const Key & k) const
      {
        std::uint64_t h = 0;
        for (int x : k) {
          h = (h ^ static_cast<std::uint32_t>(x)) * 0x9E3779B97F4A7C15ull;
          h ^= h >> 32;
        }
        return static_cast<size_t>(h);
      }
    };

    /* neighbours mostly come one after the other */
    Block & block(const Key & k)
    {
      if (!last || k != lastKey) {
        last = &blocks.try_emplace(k, Block{}).first->second;
        lastKey = k;
      }
      return *last;
    }

    std::unordered_map<Key, Block, Hash> blocks;
    Key lastKey{};
    Block * last = nullptr;
};

void Validator::shape(const Shape & s)
{
  const std::string ctx = "shape '" + s.id + "'";
  const unsigned int K = kindCount(doc.grid);

  if (s.workspace) {
    const auto & ws = *s.workspace;
    if (ws.n.has_value() != ws.size.has_value())
      fail(ctx, "the workspace needs both position and size, or neither");
    if (!ws.n && ws.params.empty())
      fail(ctx, "the workspace needs position and size or at least one <param>");
    if (ws.n && ws.size) {
      if (!validIvec3(*ws.n) || !validIvec3(*ws.size, 1))
        fail(ctx, "the workspace needs positive sizes within the coordinate range");
    }
    std::set<std::string> paramNames;
    for (const auto & pm : ws.params) {
      if (pm.name != "box")
        fail(ctx, "unknown workspace <param> name '" + pm.name + "' (only 'box' is valid in v3)");
      {
        /* the box: three positive integers */
        const auto t = splitWs(pm.value);
        bool ok = t.size() == 3;
        for (size_t i = 0; ok && i < 3; i++) {
          const auto v = lexUint(t[i]);
          ok = v && *v >= 1 && *v <= static_cast<std::uint64_t>(kMaxComponent);
        }
        if (!ok)
          fail(ctx, "the workspace <param name=\"box\"> value must be three positive integers, not '" + pm.value + "'");
      }
      if (!paramNames.insert(pm.name).second)
        fail(ctx, "duplicate workspace <param> name '" + pm.name + "'");
    }
  }

  CellSet seen;
  for (const auto & b : s.cells) {
    if (!validIvec3(b.n) || !validIvec3(b.size, 1))
      fail(ctx, "cell coordinates out of range");
    if (b.color && !colorIds.count(*b.color))
      fail(ctx, "unknown colour '" + *b.color + "'");
    if (b.k >= K)
      fail(ctx, "cell kinds must lie in [0, " + std::to_string(K) + ")");
    long long count = 1;
    for (int i = 0; i < 3; i++) {
      count *= b.size[i];       // at most kMaxCells * 2^24
      if (count > kMaxCells - cellCount)
        fail(ctx, "more than 2^24 cells in all shapes together");
      const long long end = (long long)b.n[i] + b.size[i];
      if (end - 1 > kMaxComponent)
        fail(ctx, "cell coordinates out of range");
      if (s.workspace && s.workspace->n && s.workspace->size &&
          (b.n[i] < (*s.workspace->n)[i] || end > (long long)(*s.workspace->n)[i] + (*s.workspace->size)[i]))
        fail(ctx, "a cell outside the shape's workspace");
    }
    cellCount += count;
    if (const auto twice = seen.add(b))
      fail(ctx, "the cell position=\"" + fmtList(*twice) + "\" kind=\"" + std::to_string(b.k) + "\" is given twice");
  }
}

void Validator::turnOrQuat(const std::optional<std::string> & rot, const std::optional<IntQuat> & q,
                           const Where & ctx, bool required)
{
  if (turnGroup(doc.grid) == TurnGroup::Quaternion) {
    if (rot)
      fail(ctx, "the spheres grid takes a quaternion rot, not a named turn");
    if (q) {
      for (long long c : *q)
        if (c < -kMaxQuatComponent || c > kMaxQuatComponent)
          fail(ctx, "rot quaternion components must lie in [-(2^40), 2^40]");
      if (!canonicalQuaternion(*q))
        fail(ctx, "rot must be a non-zero primitive integer quaternion with its first non-zero component positive");
    }
    if (required && !q)
      fail(ctx, "the spheres grid needs rot");
  } else {
    if (q)
      fail(ctx, std::string("the ") + gridName(doc.grid) + " grid takes a named rot, not a quaternion");
    if (rot && !validTurn(doc.grid, *rot))
      fail(ctx, "'" + *rot + "' is not a turn of the " + gridName(doc.grid) + " grid");
    if (required && !rot)
      fail(ctx, std::string("the ") + gridName(doc.grid) + " grid needs rot");
  }
}

void Validator::problem(const Problem & p)
{
  current = nullptr;   // another problem may have been at the same address
  const std::string ctx = "problem '" + p.id + "'";
  /* no program's default stands in for a missing model, and nothing off the
   * cube grid has a use for one yet */
  if (doc.grid == GridId::Bricks) {
    if (!p.physicalModel)
      fail(ctx, "<physicalModel> is missing: the bricks grid needs one in every problem");
  } else {
    if (p.physicalModel)
      fail(ctx, std::string("<physicalModel> needs the bricks grid, not ") + gridName(doc.grid));
    if (p.rotations)
      fail(ctx, std::string("rotations=\"true\" needs the bricks grid, not ") + gridName(doc.grid));
  }
  if (p.physicalModel) {
    const auto & m = *p.physicalModel;
    if (!(m.play >= 0 && m.play < 1))
      fail(ctx + ", <physicalModel>", "play must be in [0, 1)");
    if (!(m.bevel >= 0 && m.bevel < (1 - m.play) / 2))
      fail(ctx + ", <physicalModel>", "bevel must be in [0, (1 - play) / 2)");
  }
  if (p.assembled && !shapeIds.count(*p.assembled))
    fail(ctx, "unknown assembled shape '" + *p.assembled + "'");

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
      fail(pctx, "the count must be at least 1, a range needs min <= max");
    std::set<std::string> gids;
    for (const auto & g : part.groups) {
      if (!isIdentifier(g.id))
        fail(pctx, "bad group id '" + g.id + "'");
      if (!gids.insert(g.id).second)
        fail(pctx, "group '" + g.id + "' given twice");
      if (g.count < 1)
        fail(pctx, "group counts must be at least 1");
      /* each count is a limit of its own: a copy that may go into either of
       * two groups counts in both, so their sum may be above the maximum */
    }
  }

  for (const auto & r : p.colorRules)
    if (!colorIds.count(r.pieceColor) || !colorIds.count(r.assembledColor))
      fail(ctx, "colour rule names an unknown colour");

  if (p.resume) {
    if (!p.solveStatus || p.solveStatus->state != SolveState::Solving)
      fail(ctx, "<resume> needs state=\"solving\"");
    if (splitWs(p.resume->engine).empty())
      fail(ctx, "<resume> needs an engine");
    if (!p.resume->state && p.resume->pending.empty())
      fail(ctx, "<resume> needs <state> or <pending>");
  }
  if (p.solverSettings) {
    const SolverSettings & s = *p.solverSettings;
    if (!p.solveStatus)
      fail(ctx, "<solverSettings> needs <solveStatus>");
    if (!s.rotationMode && !s.search)
      fail(ctx, "<solverSettings> must not be empty");
    if (s.rotationMode) {
      if (!validRotationMode(*s.rotationMode))
        fail(ctx, "unknown rotation mode");
      /* the mode says whether the search takes turns */
      if (!p.solveStatus->rotations || *p.solveStatus->rotations != (*s.rotationMode != "off"))
        fail(ctx, "<solverSettings rotationMode> and <solveStatus rotations> disagree");
    }
    if (s.search) {
      if (!validSearchSort(s.search->sort))
        fail(ctx, "unknown sort");
      if (s.search->limit < 1 || s.search->keepEvery < 1)
        fail(ctx, "limit and keepEvery must be at least 1");
    }
  }
  if (p.solveStatus) {
    if (!(std::isfinite(p.solveStatus->elapsedSeconds) && p.solveStatus->elapsedSeconds >= 0))
      fail(ctx, "elapsedSeconds must be a non-negative number");
  }

  if (p.resume)
    for (size_t i = 0; i < p.resume->pending.size(); i++) {
      const auto & it = p.resume->pending[i];
      assembly(p, it.assembly, Where{p, ", pending item ", i + 1});
    }

  for (size_t i = 0; i < p.solutions.size(); i++)
    validateSolution(p, p.solutions[i], i);
}

void Validator::validateSolution(const Problem & p, const Solution & s, size_t solIndex)
{
  const Where sctx{p, ", solution ", solIndex + 1};
  if ((s.assemblySeq && *s.assemblySeq < 1) || (s.solutionSeq && *s.solutionSeq < 1))
    fail(sctx, "sequence numbers start at 1");
  if (s.clearance) {
    if (!s.clearance->play && !s.clearance->bevel)
      fail(sctx, "<clearance> needs <play> or <bevel>");
    if (const auto & pl = s.clearance->play;
        pl && !(std::isfinite(pl->lower) && std::isfinite(pl->upper) && std::isfinite(pl->atBevel) &&
                0 <= pl->lower && pl->lower <= pl->upper && pl->upper < 1 && pl->atBevel >= 0))
      fail(sctx, "<play> needs 0 <= lower <= upper < 1 and atBevel >= 0");
    if (const auto & bv = s.clearance->bevel;
        bv && !(std::isfinite(bv->lower) && std::isfinite(bv->upper) && std::isfinite(bv->atPlay) &&
                0 <= bv->lower && bv->lower <= bv->upper && bv->upper < 0.5 && bv->atPlay > 0 && bv->atPlay < 1))
      fail(sctx, "<bevel> needs 0 <= lower <= upper < 0.5 and 0 < atPlay < 1");
  }
  if (s.difficulty) {
    if (s.difficulty->stages.empty())
      fail(sctx, "<difficulty> needs a <stage>");
    for (const DifficultyStage & k : s.difficulty->stages)
      if (!(std::isfinite(k.expected) && k.expected >= k.moves && std::isfinite(k.choices) && k.choices >= 0))
        fail(sctx, "a <stage> needs expected >= moves and choices >= 0");
  }
  assembly(p, s.assembly, sctx);
  if (s.disassembly && s.summary)
    fail(sctx, "a solution has a <disassembly> or a <disassemblySummary>, not both");

  auto trivialOk = [&] { return s.assembly.places.size() == 1 || indivisible(p, s.assembly); };

  if (s.disassembly) {
    if (s.disassembly->separations.empty()) {
      if (!trivialOk())
        fail(sctx, "an empty <disassembly/> needs a single piece or a single group");
    } else {
      listOf.assign(places.size(), 0);
      lastList = 0;
      moveList(s.disassembly->separations, 0, places.size(), sctx);
    }
  }
  if (s.summary) {
    if (s.summary->exits.empty()) {
      if (!trivialOk())
        fail(sctx, "an empty <disassemblySummary/> needs a single piece or a single group");
    } else {
      summary(s.summary->exits, sctx);
    }
  }
}

void Validator::assembly(const Problem & p, const Assembly & a, const Where & ctx)
{
  if (a.places.empty())
    fail(ctx, "an <assembly> needs at least one <piece>");
  if (current != &p) {
    current = &p;
    parts.clear();
    for (const auto & part : p.parts)
      parts.insert(part.id);
    placesChecked = false;
  }
  bool same = placesChecked && places.size() == a.places.size();
  for (size_t i = 0; same && i < a.places.size(); i++)
    same = places[i] == a.places[i].id && parts[partOfPlace[i]] == a.places[i].part;
  if (!same) {
    placesChecked = false;
    places.clear();
    partOfPlace.clear();
  }

  for (const auto & pl : a.places) {
    if (!same) {
      if (!isIdentifier(pl.id))
        fail(ctx, "bad piece id '" + pl.id + "'");
      if (!places.insert(pl.id))
        fail(ctx, "duplicate piece id '" + pl.id + "'");
      const unsigned int part = parts.find(pl.part);
      if (part == IdTable::none)
        fail(ctx, "piece '" + pl.id + "' names the unknown part '" + pl.part + "'");
      partOfPlace.push_back(part);
    }
    Where piece = ctx;
    piece.piece = &pl.id;
    turnOrQuat(pl.rot, pl.q, piece, true);
    if (!validIvec3(pl.t))
      fail(ctx, "piece '" + pl.id + "' translation out of range");
  }
  if (!same) {
    std::vector<unsigned int> count(p.parts.size(), 0);
    for (unsigned int part : partOfPlace)
      count[part]++;
    for (size_t i = 0; i < p.parts.size(); i++)
      if (count[i] > p.parts[i].max)
        fail(ctx, "more pieces of part '" + p.parts[i].id + "' than its maximum");
    placesChecked = true;
  }
}

bool Validator::indivisible(const Problem & p, const Assembly & a) const
{
  /* one group g that every piece's part belongs to (how many copies of a
   * part go into which of its groups is the disassembler's choice, so the
   * counts are not checked here) */
  std::set<std::string> perPart;
  for (const auto & pl : a.places)
    perPart.insert(pl.part);
  std::set<std::string> candidates;
  bool first = true;
  for (const std::string & partId : perPart) {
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

/* a list of moves and exits. The pieces that are there are those whose
 * listOf is `self`, `count` of them at the start. */
void Validator::moveList(const std::vector<Separation> & list, unsigned int self, size_t count, const Where & ctx)
{
  ExitNumber number{ctx.exit, 0};
  Where sctx = ctx;
  sctx.exit = &number;
  for (const auto & s : list) {
    number.number++;
    separation(s, self, count, sctx);
  }
  /* several pieces left at the end are not taken apart further: they were one
   * group when the puzzle was solved, but the groups may have been edited
   * since, and the solutions are kept then */
}

/* the moves up to an exit and the exit, whose pieces are not there after it */
void Validator::separation(const Separation & s, unsigned int self, size_t & count, const Where & sctx)
{
  Deeper deeper(*this, sctx);

  /* the pieces a move or the exit names: distinct, there, not all */
  std::vector<unsigned int> m;
  auto movers = [&](const PieceList & pl, const std::string & what) {
    m.clear();
    if (pl.empty())
      fail(sctx, what + " moves no piece");
    const unsigned int mark = newMark();
    for (const auto & x : pl) {
      const unsigned int i = places.find(x);
      if (i == IdTable::none || listOf[i] != self)
        fail(sctx, what + " moves '" + x + "', which is not there");
      if (std::exchange(marks[i], mark) == mark)
        fail(sctx, what + " lists '" + x + "' twice");
      m.push_back(i);
    }
    if (m.size() == count)
      fail(sctx, what + " moves every piece that is there");
  };

  auto validateSlide = [&](const Slide & sl) {
    movers(sl.pieces, "<slide>");
    if (!validIvec3(sl.dn))
      fail(sctx, "<slide> by out of range");
    if (sl.dn == IVec3{0, 0, 0})
      fail(sctx, "<slide> by must not be zero");
  };
  auto validateTurn = [&](const Turn & t) {
    movers(t.pieces, "<rotation>");
    if (t.axis > 2)
      fail(sctx, "<rotation> axis must be x, y or z");
    /* version 3 turns: quarter turns on the cube grid that are grid
     * symmetries, about a cube centre or a cube corner */
    if (doc.grid != GridId::Bricks)
      fail(sctx, std::string("<rotation> needs the bricks grid, not ") + gridName(doc.grid));
    if (t.angle != 90 && t.angle != -90)
      fail(sctx, "<rotation> angle must be 90 or -90");
    {
      const double du = 2 * t.pivotU, dv = 2 * t.pivotV;
      if (!(std::abs(du) <= 1e9 && std::abs(dv) <= 1e9) || du != std::floor(du) || dv != std::floor(dv) ||
          (static_cast<long long>(du) - static_cast<long long>(dv)) % 2 != 0)
        fail(sctx, "<rotation> pivot must be a cube centre (two integers) or a cube corner (two halves)");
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
  };

  for (const auto & mo : s.moves) {
    if (const auto * sl = std::get_if<Slide>(&mo)) {
      validateSlide(*sl);
    } else if (const auto * t = std::get_if<Turn>(&mo)) {
      validateTurn(*t);
    } else {
      const auto & st = std::get<CoordinatedStep>(mo);
      if (st.moves.size() < 2)
        fail(sctx, "<step> needs at least 2 simultaneous <slide> moves");
      std::vector<bool> moved(places.size(), false);
      size_t movedCount = 0;
      for (const auto & sub : st.moves) {
        validateSlide(sub);
        const std::string * twice = nullptr;
        for (unsigned int i : m) {
          if (moved[i] && (!twice || places[i] < *twice))
            twice = &places[i];
          moved[i] = true;
          movedCount++;
        }
        if (twice)
          fail(sctx, "<step> moves piece '" + *twice + "' more than once");
      }
      if (movedCount >= count)
        fail(sctx, "<step> must leave at least one piece where it is");
    }
  }

  movers(s.exit.pieces, "<exit>");
  if (!validIvec3(s.exit.dn))
    fail(sctx, "<exit> direction out of range");
  if (s.exit.dn == IVec3{0, 0, 0})
    fail(sctx, "<exit> direction must not be zero");
  if (std::gcd(std::gcd(std::abs((long long)s.exit.dn[0]), std::abs((long long)s.exit.dn[1])),
               std::abs((long long)s.exit.dn[2])) != 1)
    fail(sctx, "<exit> direction must be primitive (its components' greatest common divisor 1)");
  const unsigned int inside = ++lastList;
  for (unsigned int i : m)
    listOf[i] = inside;
  count -= m.size();
  if (!s.inside.empty())
    moveList(s.inside, inside, m.size(), sctx);
}

void Validator::summary(const std::vector<SummaryExit> & list, const Where & ctx)
{
  for (const auto & x : list) {
    Deeper deeper(*this, ctx);
    if (x.moves < 1 || x.rotations > x.moves - 1)
      fail(ctx, "a <disassemblySummary> <exit> needs moves >= 1 and rotations <= moves - 1");
    summary(x.inside, ctx);
  }
}

/* ===================================================================== */
/* the writer                                                             */
/* ===================================================================== */

/* A set of cell kinds, a bit each: no grid has more than 32. */
using Kinds = std::uint32_t;

std::string kindList(Kinds kinds)
{
  std::string s;
  for (; kinds; kinds &= kinds - 1)
    s += (s.empty() ? "" : " ") + std::to_string(std::countr_zero(kinds));
  return s;
}

/* The same kinds in one state and colour at every position in [n, n + size). */
struct CellArea {
  IVec3 n;
  IVec3 size;
  Kinds kinds;
  unsigned int group;       ///< equal for equal states and colours
  const ShapeCell * look;   ///< a cell with this state and colour
};

/* The areas a shape's cells are written as. The same cells, however divided,
 * always give the same areas: at each n the kinds that look the same are put
 * together; then come the longest runs of equal kinds along the last axis,
 * then equal runs next to each other joined along the middle axis, then equal
 * areas along the first; sorted by their first cell. */
std::vector<CellArea> cellAreas(const std::vector<ShapeCell> & cells)
{
  std::vector<const ShapeCell *> looks;   // of each group
  {
    std::map<std::pair<CellState, std::optional<std::string>>, unsigned int> groups;
    const ShapeCell * last = nullptr;
    for (const auto & c : cells) {
      if (last && last->state == c.state && last->color == c.color)
        continue;
      last = &c;
      if (groups.try_emplace({c.state, c.color}, static_cast<unsigned int>(looks.size())).second)
        looks.push_back(&c);
    }
  }

  /* Where a kind starts or ends in a line along the last axis. No cell is
   * given twice, so toggling a kind's bit at each gives the kinds between. */
  struct Edge {
    unsigned int group;
    IVec3 n;
    Kinds kind;
  };
  std::vector<Edge> edges;
  edges.reserve(2 * cells.size());
  unsigned int g = 0;
  for (const auto & c : cells) {
    auto isLook = [&](const ShapeCell * l) { return l->state == c.state && l->color == c.color; };
    if (!isLook(looks[g]))
      g = static_cast<unsigned int>(std::find_if(looks.begin(), looks.end(), isLook) - looks.begin());
    const Kinds kind = Kinds(1) << c.k;
    for (int x = 0; x < c.size[0]; x++)
      for (int y = 0; y < c.size[1]; y++) {
        edges.push_back({g, {c.n[0] + x, c.n[1] + y, c.n[2]}, kind});
        edges.push_back({g, {c.n[0] + x, c.n[1] + y, c.n[2] + c.size[2]}, kind});
      }
  }
  auto before = [](const Edge & a, const Edge & b) { return a.group != b.group ? a.group < b.group : a.n < b.n; };
  if (!std::is_sorted(edges.begin(), edges.end(), before))
    std::sort(edges.begin(), edges.end(), before);
  std::vector<CellArea> r;
  r.reserve(edges.size() / 2);
  Kinds kinds = 0;
  for (size_t i = 0; i + 1 < edges.size(); i++) {
    const Edge & e = edges[i];
    kinds ^= e.kind;
    const int length = edges[i + 1].n[2] - e.n[2];
    if (kinds && length > 0)       // no kinds are left at the end of a line
      r.push_back({e.n, {1, 1, length}, kinds, e.group, looks[e.group]});
  }

  for (int axis = 2; axis >= 0; axis--) {
    /* areas that can be joined along the axis get next to each other */
    const int p = axis == 0 ? 1 : 0, q = axis == 2 ? 1 : 2;
    auto key = [&](const CellArea & a) {
      return std::tuple(a.group, a.kinds, a.n[p], a.n[q], a.size[p], a.size[q], a.n[axis]);
    };
    auto less = [&](const CellArea & a, const CellArea & b) { return key(a) < key(b); };
    if (!std::is_sorted(r.begin(), r.end(), less))
      std::sort(r.begin(), r.end(), less);
    size_t n = 0;
    for (size_t i = 0; i < r.size(); i++) {
      if (n > 0) {
        CellArea & a = r[n - 1];
        const CellArea & b = r[i];
        if (a.group == b.group && a.kinds == b.kinds && a.n[p] == b.n[p] && a.n[q] == b.n[q] &&
            a.size[p] == b.size[p] && a.size[q] == b.size[q] && a.n[axis] + a.size[axis] == b.n[axis]) {
          a.size[axis] += b.size[axis];
          continue;
        }
      }
      r[n++] = r[i];
    }
    r.erase(r.begin() + static_cast<std::ptrdiff_t>(n), r.end());
  }
  std::sort(r.begin(), r.end(), [](const CellArea & a, const CellArea & b) {
    return a.n != b.n ? a.n < b.n : std::countr_zero(a.kinds) < std::countr_zero(b.kinds);
  });
  return r;
}

class Writer {
  public:
    explicit Writer(const Document & d) : doc(d) {}
    void document(pugi::xml_node parent);
    void header(pugi::xml_node root);
    void problemAttrs(pugi::xml_node e, const Problem & p);
    void problemMetadata(pugi::xml_node e, const Problem & p);
    void problemResultsPreSolutions(pugi::xml_node res, const Problem & p);
    void solution(pugi::xml_node parent, const Solution & s);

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
    void moveList(pugi::xml_node parent, const std::vector<Separation> & list);
    void summary(pugi::xml_node parent, const std::vector<SummaryExit> & list);
};

void Writer::header(pugi::xml_node root)
{
  if (doc.meta) {
    const Meta & m = *doc.meta;
    auto me = root.append_child("meta");
    if (m.generator) {
      auto g = me.append_child("generator");
      attr(g, "name", m.generator->name);
      if (m.generator->version) attr(g, "version", *m.generator->version);
    }
    if (m.comment) {
      auto c = me.append_child("comment");
      attr(c, "popup", m.comment->popup ? "true" : "false");
      textNode(c, m.comment->text);
    }
  }

  attr(root.append_child("grid"), "type", gridName(doc.grid));

  if (!doc.colors.empty()) {
    auto cs = root.append_child("colors");
    for (const auto & c : doc.colors) {
      auto e = cs.append_child("color");
      attr(e, "id", c.id);
      char buf[16];
      std::snprintf(buf, sizeof(buf), "#%06x", static_cast<unsigned int>(c.rgb & 0xFFFFFF));
      attr(e, "rgb", buf);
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
        if (s.workspace->n && s.workspace->size) {
          attr(w, "position", ivec(*s.workspace->n));
          attr(w, "size", ivec(*s.workspace->size));
        }
        for (const auto & pm : s.workspace->params) {
          auto pe = w.append_child("param");
          attr(pe, "name", pm.name);
          attr(pe, "value", pm.value);
        }
      }
      for (const auto & a : cellAreas(s.cells)) {
        const bool single = a.size == IVec3{1, 1, 1};
        auto c = e.append_child(single ? "cell" : "cellArea");
        attr(c, "position", ivec(a.n));
        if (!single) attr(c, "size", ivec(a.size));
        if (a.kinds != 1) attr(c, "kind", kindList(a.kinds));
        if (a.look->state == CellState::Variable) attr(c, "state", "variable");
        if (a.look->color) attr(c, "color", *a.look->color);
      }
    }
  }
}

void Writer::problemAttrs(pugi::xml_node e, const Problem & p)
{
  attr(e, "id", p.id);
  attr(e, "type", problemType);
  if (p.name) attr(e, "name", *p.name);
}

void Writer::problemMetadata(pugi::xml_node e, const Problem & p)
{
  if (p.physicalModel) {
    auto pm = e.append_child("physicalModel");
    attr(pm, "play", fmtDouble(p.physicalModel->play));
    attr(pm, "bevel", fmtDouble(p.physicalModel->bevel));
  }
  if (p.rotations) attr(e.append_child("movement"), "rotations", "true");
  if (p.assembled || p.maxHoles) {
    auto as = e.append_child("assembled");
    if (p.assembled) attr(as, "shape", *p.assembled);
    if (p.maxHoles) attr(as, "maxHoles", std::to_string(*p.maxHoles));
  }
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
    }
  }
  if (!p.colorRules.empty()) {
    auto ce = e.append_child("colorRules");
    for (const auto & r : p.colorRules) {
      auto a = ce.append_child("allow");
      attr(a, "pieceColor", r.pieceColor);
      attr(a, "assembledColor", r.assembledColor);
    }
  }
  /* the goal: everything apart but these groups, in the order the parts
   * first name them */
  std::vector<std::string> groupIds;
  for (const auto & pt : p.parts)
    for (const auto & g : pt.groups)
      if (std::find(groupIds.begin(), groupIds.end(), g.id) == groupIds.end())
        groupIds.push_back(g.id);
  if (!groupIds.empty()) {
    auto gs = e.append_child("goal");
    for (const auto & id : groupIds) {
      auto ge = gs.append_child("group");
      attr(ge, "id", id);
      for (const auto & pt : p.parts)
        for (const auto & g : pt.groups)
          if (g.id == id) {
            auto m = ge.append_child("member");
            attr(m, "part", pt.id);
            attr(m, "count", std::to_string(g.count));
          }
    }
  }
}

void Writer::problemResultsPreSolutions(pugi::xml_node res, const Problem & p)
{
  if (p.solveStatus) {
    auto s = res.append_child("solveStatus");
    attr(s, "state", stateName(p.solveStatus->state));
    attr(s, "assemblies", std::to_string(p.solveStatus->assemblies));
    attr(s, "solutions", std::to_string(p.solveStatus->solutions));
    attr(s, "elapsedSeconds", fmtDouble(p.solveStatus->elapsedSeconds));
    if (p.solveStatus->rotations) attr(s, "rotations", *p.solveStatus->rotations ? "true" : "false");
  }
  if (p.solverSettings) {
    auto s = res.append_child("solverSettings");
    if (p.solverSettings->rotationMode) attr(s, "rotationMode", *p.solverSettings->rotationMode);
    if (const auto & r = p.solverSettings->search) {
      auto flag = [&](const char * name, bool v) { attr(s, name, v ? "true" : "false"); };
      flag("disassemble", r->disassemble);
      flag("keepDisassemblies", r->keepDisassemblies);
      flag("countOnly", r->countOnly);
      flag("thoroughRotationCheck", r->thoroughRotationCheck);
      attr(s, "sort", r->sort);
      attr(s, "limit", std::to_string(r->limit));
      attr(s, "keepEvery", std::to_string(r->keepEvery));
    }
  }
  if (p.resume) {
    auto r = res.append_child("resume");
    attr(r, "engine", p.resume->engine);
    if (p.resume->state) textNode(r.append_child("state"), *p.resume->state);
    if (!p.resume->pending.empty()) {
      auto pe = r.append_child("pending");
      for (const auto & it : p.resume->pending) {
        auto ie = pe.append_child("item");
        assembly(ie, it.assembly);
      }
    }
  }
}

void Writer::solution(pugi::xml_node parent, const Solution & s)
{
  auto x = parent.append_child("solution");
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
    moveList(d, s.disassembly->separations);
  } else if (s.summary) {
    auto d = x.append_child("disassemblySummary");
    summary(d, s.summary->exits);
  }
  if (s.difficulty) {
    auto d = x.append_child("difficulty");
    attr(d, "apart", s.difficulty->apart ? "true" : "false");
    attr(d, "turns", s.difficulty->turns ? "true" : "false");
    for (const DifficultyStage & k : s.difficulty->stages) {
      auto e = d.append_child("stage");
      attr(e, "moves", std::to_string(k.moves));
      attr(e, "expected", fmtDouble(k.expected));
      attr(e, "choices", fmtDouble(k.choices));
      attr(e, "positions", std::to_string(k.positions));
      attr(e, "complete", k.complete ? "true" : "false");
    }
  }
}

void Writer::document(pugi::xml_node parent)
{
  auto root = parent.append_child("puzzle");
  attr(root, "version", formatVersion);
  header(root);

  if (!doc.problems.empty()) {
    auto ps = root.append_child("problems");
    for (const auto & p : doc.problems) {
      auto e = ps.append_child("problem");
      problemAttrs(e, p);
      problemMetadata(e, p);
      pugi::xml_node res;
      if (p.solveStatus || p.resume || !p.solutions.empty())
        res = e.append_child("results");
      problemResultsPreSolutions(res, p);
      if (!p.solutions.empty()) {
        auto se = res.append_child("solutions");
        for (const auto & s : p.solutions)
          solution(se, s);
      }
    }
  }
}

void Writer::assembly(pugi::xml_node parent, const Assembly & a)
{
  auto e = parent.append_child("assembly");
  for (const auto & p : a.places) {
    auto x = e.append_child("piece");
    attr(x, "id", p.id);
    attr(x, "part", p.part);
    if (p.rot) {
      attr(x, "rot", *p.rot);
    } else if (p.q) {
      if (auto nm = quaternionName(*p.q))
        attr(x, "rot", std::string(*nm));
      else
        attr(x, "rot", fmtList(*p.q));
    }
    attr(x, "shift", ivec(p.t));
  }
}

void Writer::moveList(pugi::xml_node parent, const std::vector<Separation> & list)
{
  auto writeSlide = [&](pugi::xml_node dst, const Slide & sl) {
    auto x = dst.append_child("slide");
    attr(x, "pieces", joinIds(sl.pieces));
    attr(x, "by", ivec(sl.dn));
  };
  auto writeTurn = [&](pugi::xml_node dst, const Turn & t) {
    auto x = dst.append_child("rotation");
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
  };
  for (const auto & s : list) {
    for (const auto & mo : s.moves) {
      if (const auto * sl = std::get_if<Slide>(&mo)) {
        writeSlide(parent, *sl);
      } else if (const auto * t = std::get_if<Turn>(&mo)) {
        writeTurn(parent, *t);
      } else {
        auto x = parent.append_child("step");
        for (const auto & sub : std::get<CoordinatedStep>(mo).moves)
          writeSlide(x, sub);
      }
    }
    auto e = parent.append_child("exit");
    attr(e, "pieces", joinIds(s.exit.pieces));
    attr(e, "direction", ivec(s.exit.dn));
    moveList(e, s.inside);
  }
}

void Writer::summary(pugi::xml_node parent, const std::vector<SummaryExit> & list)
{
  for (const auto & x : list) {
    auto e = parent.append_child("exit");
    attr(e, "moves", std::to_string(x.moves));
    if (x.rotations) attr(e, "rotations", std::to_string(x.rotations));
    summary(e, x.inside);
  }
}

/* the v3 <puzzle>: the root or, for the envelope, the one inside it */
pugi::xml_node v3Root(const pugi::xml_document & d, bool * wrapped)
{
  auto root = d.document_element();
  if (!root)
    return {};
  if (std::string_view(root.name()) == "puzzle" && isV3Version(root.attribute("version").value())) {
    *wrapped = false;
    return root;
  }
  if (std::string_view(root.name()) == "puzzle" && std::string_view(root.attribute("version").value()) == "2") {
    for (auto c : root.children())
      if (c.type() == pugi::node_element && std::string_view(c.name()) == "puzzle") {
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
    throw FormatError("not a v3 puzzle file: neither <puzzle version=\"3\"> nor <puzzle version=\"2\"> holding one");
  Document doc = Reader(xml).document(root);
  validate(doc);
  return doc;
}

void validate(const Document & doc)
{
  Validator(doc).run();
}

std::string newerWriterHint(std::string_view start, std::string_view installed)
{
  /* the rest of the file is what did not load, so only <meta> is parsed */
  start.remove_prefix(std::min(start.find("<meta"), start.size()));
  constexpr std::string_view close = "</meta>";
  const size_t end = start.find(close);
  if (end == std::string_view::npos)
    return "";
  pugi::xml_document d;
  if (!d.load_buffer(start.data(), end + close.size()))
    return "";
  const pugi::xml_node g = d.child("meta").child("generator");
  const std::string version = g.attribute("version").value();
  const auto theirs = versionnumber::parseVersion(version), ours = versionnumber::parseVersion(installed);
  if (std::string_view(g.attribute("name").value()) != "BurrTools" || !theirs || !ours ||
      versionnumber::compareVersions(*theirs, *ours) <= 0)
    return "";
  // nothing but digits, dots and git describe's suffix: parseVersion took it
  return "\n\nThis file was written by BurrTools " + version + ", which is newer than this version (" +
         std::string(installed) + "). Updating may help:\n" + releasesUrl;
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

void writeStreaming(const Document & doc,
                    std::ostream & out,
                    const SolutionCounter & solutionCount,
                    const SolutionEmitter & emitSolutions,
                    Envelope envelope)
{
  Validator validator(doc);
  validator.run();

  auto indent = [&](unsigned int depth) {
    for (unsigned int i = 0; i < depth; i++)
      out << "  ";
  };

  auto printOpenTag = [&](pugi::xml_node n, unsigned int depth) {
    std::ostringstream tmp;
    n.print(tmp, "  ", pugi::format_indent, pugi::encoding_utf8, depth);
    std::string s = tmp.str();
    if (s.size() >= 4 && s.compare(s.size() - 4, 4, " />\n") == 0) {
      s.replace(s.size() - 4, 4, ">\n");
    } else if (s.size() >= 3 && s.compare(s.size() - 3, 3, "/>\n") == 0) {
      s.replace(s.size() - 3, 3, ">\n");
    }
    out << s;
  };

  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";

  const unsigned int baseDepth = (envelope == Envelope::V2) ? 1 : 0;
  if (envelope == Envelope::V2) {
    out << "<puzzle version=\"2\">\n";
    out << "  <gridType type=\"0\" />\n";
    pugi::xml_document cdoc;
    auto c = cdoc.append_child("comment");
    c.append_attribute("popup").set_value("");
    c.append_child(pugi::node_pcdata).set_value(envelopeNotice(doc).c_str());
    c.print(out, "  ", pugi::format_indent, pugi::encoding_utf8, 1);
  }

  indent(baseDepth);
  out << "<puzzle version=\"" << formatVersion << "\">\n";

  Writer w(doc);
  {
    pugi::xml_document hdoc;
    auto hroot = hdoc.append_child("root");
    w.header(hroot);
    for (auto ch : hroot.children())
      ch.print(out, "  ", pugi::format_indent, pugi::encoding_utf8, baseDepth + 1);
  }

  if (!doc.problems.empty()) {
    indent(baseDepth + 1);
    out << "<problems>\n";
    pugi::xml_document solDoc;
    for (size_t pi = 0; pi < doc.problems.size(); pi++) {
      const Problem & p = doc.problems[pi];
      const size_t streamedCount = solutionCount ? solutionCount(pi) : 0;
      const bool hasSolutions = !p.solutions.empty() || streamedCount > 0;
      const bool hasResults = p.solveStatus || p.resume || hasSolutions;
      const bool hasChildren = p.physicalModel || p.rotations || p.assembled || p.maxHoles || !p.parts.empty() || !p.colorRules.empty() || hasResults;

      pugi::xml_document pdoc;
      auto pe = pdoc.append_child("problem");
      w.problemAttrs(pe, p);
      if (!hasChildren) {
        pe.print(out, "  ", pugi::format_indent, pugi::encoding_utf8, baseDepth + 2);
        continue;
      }

      printOpenTag(pe, baseDepth + 2);

      {
        pugi::xml_document mdoc;
        auto mroot = mdoc.append_child("root");
        w.problemMetadata(mroot, p);
        for (auto ch : mroot.children())
          ch.print(out, "  ", pugi::format_indent, pugi::encoding_utf8, baseDepth + 3);
      }

      if (hasResults) {
        indent(baseDepth + 3);
        out << "<results>\n";
        if (p.solveStatus || p.resume) {
          pugi::xml_document rdoc;
          auto rroot = rdoc.append_child("root");
          w.problemResultsPreSolutions(rroot, p);
          for (auto ch : rroot.children())
            ch.print(out, "  ", pugi::format_indent, pugi::encoding_utf8, baseDepth + 4);
        }
        if (hasSolutions) {
          indent(baseDepth + 4);
          out << "<solutions>\n";
          size_t solIdx = 0;
          auto writeOne = [&](const Solution & sol) {
            validator.validateSolution(p, sol, solIdx++);
            w.solution(solDoc, sol);
            solDoc.first_child().print(out, "  ", pugi::format_indent, pugi::encoding_utf8, baseDepth + 5);
            solDoc.reset();
          };
          for (const auto & sol : p.solutions)
            writeOne(sol);
          if (emitSolutions && streamedCount > 0)
            emitSolutions(pi, writeOne);
          indent(baseDepth + 4);
          out << "</solutions>\n";
        }
        indent(baseDepth + 3);
        out << "</results>\n";
      }

      indent(baseDepth + 2);
      out << "</problem>\n";
    }
    indent(baseDepth + 1);
    out << "</problems>\n";
  }

  indent(baseDepth);
  out << "</puzzle>\n";
  if (envelope == Envelope::V2)
    out << "</puzzle>\n";
}

namespace {

// Find the exclusive end offset of an XML markup construct starting at buf[lt] == '<'.
// Returns std::string::npos if incomplete and !eof.
size_t streamFindMarkupEnd(const std::string & buf, size_t lt, bool eof)
{
  const size_t n = buf.size();
  if (lt + 1 >= n)
    return eof ? n : std::string::npos;

  if (buf[lt + 1] == '!') {
    if (lt + 4 <= n && buf.compare(lt, 4, "<!--") == 0) {
      const size_t pos = buf.find("-->", lt + 4);
      return pos == std::string::npos ? (eof ? n : std::string::npos) : pos + 3;
    }
    if (lt + 9 <= n && buf.compare(lt, 9, "<![CDATA[") == 0) {
      const size_t pos = buf.find("]]>", lt + 9);
      return pos == std::string::npos ? (eof ? n : std::string::npos) : pos + 3;
    }
    if (!eof && lt + 9 > n &&
        (std::string_view("<!--").rfind(buf.data() + lt, 0, n - lt) == 0 ||
         std::string_view("<![CDATA[").rfind(buf.data() + lt, 0, n - lt) == 0))
      return std::string::npos;
  } else if (buf[lt + 1] == '?') {
    const size_t pos = buf.find("?>", lt + 2);
    return pos == std::string::npos ? (eof ? n : std::string::npos) : pos + 2;
  }

  char quote = 0;
  for (size_t i = lt + 1; i < n; i++) {
    const char c = buf[i];
    if (quote) {
      if (c == quote)
        quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '>') {
      return i + 1;
    }
  }
  return eof ? n : std::string::npos;
}

std::string_view streamParseTagName(std::string_view tag, bool & isClose, bool & isSelfClose)
{
  isClose = false;
  isSelfClose = false;
  if (tag.size() < 3 || tag.front() != '<' || tag.back() != '>')
    return {};
  if (tag[1] == '!' || tag[1] == '?')
    return {};
  size_t i = 1;
  if (tag[i] == '/') {
    isClose = true;
    i++;
  }
  const size_t start = i;
  while (i < tag.size() - 1 && tag[i] != ' ' && tag[i] != '\t' && tag[i] != '\r' &&
         tag[i] != '\n' && tag[i] != '/' && tag[i] != '>')
    i++;
  if (!isClose) {
    size_t j = tag.size() - 2;
    while (j > start && (tag[j] == ' ' || tag[j] == '\t' || tag[j] == '\r' || tag[j] == '\n'))
      j--;
    if (j >= start && tag[j] == '/')
      isSelfClose = true;
  }
  return tag.substr(start, i - start);
}

// Parse an open tag `<...>` as `<.../>` with pugixml so XML entities in attribute
// values (such as `version="&#51;"`) expand identically to whole-file loading.
std::string streamTagAttribute(std::string_view tag, std::string_view attrName)
{
  if (tag.size() < 3 || tag.front() != '<' || tag.back() != '>' ||
      tag[1] == '/' || tag[1] == '!' || tag[1] == '?')
    return {};
  std::string buf(tag);
  size_t j = buf.size() - 2;
  while (j > 0 && (buf[j] == ' ' || buf[j] == '\t' || buf[j] == '\r' || buf[j] == '\n'))
    j--;
  if (buf[j] != '/') {
    buf.back() = '/';
    buf.push_back('>');
  }
  pugi::xml_document d;
  if (!d.load_buffer(buf.data(), buf.size(), pugi::parse_default, pugi::encoding_utf8))
    return {};
  auto el = d.document_element();
  if (!el)
    return {};
  auto a = el.attribute(std::string(attrName).c_str());
  return a ? std::string(a.value()) : std::string();
}

} // namespace

Document readStreaming(std::string_view initial,
                       std::istream & in,
                       size_t targetChunk,
                       const SolutionConsumer & onSolution)
{
  targetChunk = std::min(std::max(targetChunk, size_t(256)), size_t(1024 * 1024));

  /* what is read but not handled yet starts at `consumed`; the part before
   * it is dropped once per read, not once per tag, which would move the
   * rest of the buffer every time. scanPos, lastSolEnd and the positions of
   * markup all count from the start of `pending` */
  std::string pending(initial.data(), initial.size());
  size_t consumed = 0;
  std::string skeleton;
  std::string solChunk;
  solChunk.reserve(targetChunk + 65536);

  pugi::xml_document chunkDoc;
  char ioBuf[65536];

  int depth = 0;
  int bodyDepth = 1;
  bool rootIsV2Puzzle = false;
  bool wrapped = false;
  bool sawV3Root = false;
  bool otherVersion = false;
  bool inProblems = false;
  bool inProblem = false;
  bool inResults = false;
  bool inSolutions = false;

  size_t problemsOpenPos = std::string::npos;
  size_t curProblemStartPos = std::string::npos;
  size_t nextProblemIdx = 0;
  size_t curProblemIdx = 0;
  size_t curSolIdx = 0;
  std::set<size_t> streamedProblems;
  std::string curSolutionsOpenTag;

  // Header Document + Validator initialized lazily on the first <solutions> block.
  bool headerReady = false;
  Document headerDoc;
  std::unique_ptr<Validator> headerValidator;

  auto ensureHeader = [&]() {
    if (headerReady)
      return;
    if (problemsOpenPos == std::string::npos)
      throw FormatError("v3 puzzle file: <solutions> outside <problems>");
    std::string hdr = skeleton.substr(0, problemsOpenPos);
    hdr += "</puzzle>";
    if (wrapped)
      hdr += "</puzzle>";
    pugi::xml_document d;
    auto res = d.load_buffer(hdr.data(), hdr.size(), parseFlags, pugi::encoding_utf8);
    if (!res) {
      size_t line = 1 + std::count(hdr.begin(), hdr.begin() + std::min<size_t>(res.offset, hdr.size()), '\n');
      throw FormatError("v3 puzzle file, line " + std::to_string(line) + ": malformed XML: " + res.description());
    }
    bool w = false;
    auto root = v3Root(d, &w);
    if (!root)
      throw FormatError("not a v3 puzzle file: neither <puzzle version=\"3\"> nor <puzzle version=\"2\"> holding one");
    headerDoc = Reader(hdr).document(root);
    headerValidator = std::make_unique<Validator>(headerDoc);
    headerValidator->run();
    headerReady = true;
  };

  auto prepareCurrentProblem = [&]() {
    ensureHeader();
    if (curProblemStartPos == std::string::npos)
      throw FormatError("v3 puzzle file: <solutions> outside <problem>");
    std::string pxml = skeleton.substr(curProblemStartPos);
    pxml += "<solutions/></results></problem>";
    pugi::xml_document pd;
    auto res = pd.load_buffer(pxml.data(), pxml.size(), parseFlags, pugi::encoding_utf8);
    if (!res)
      throw FormatError(std::string("v3 puzzle file: malformed XML in <problem>: ") + res.description());
    auto proot = pd.document_element();
    Reader prd(pxml);
    prd.setCurrentGrid(headerDoc.grid);
    Problem prob = prd.problem(proot, /*streamedSolutions=*/true);
    /* the problem's own rules before its solutions are handed on, so that
     * a consumer only sees solutions of a valid problem */
    headerValidator->validateProblem(prob);
    if (headerDoc.problems.size() <= curProblemIdx)
      headerDoc.problems.resize(curProblemIdx + 1);
    headerDoc.problems[curProblemIdx] = std::move(prob);
  };

  auto flushSolutionsChunk = [&]() {
    if (solChunk.empty())
      return;
    auto res = chunkDoc.load_buffer_inplace(solChunk.data(), solChunk.size(),
                                            pugi::parse_fragment | pugi::parse_default,
                                            pugi::encoding_utf8);
    if (!res)
      throw FormatError(std::string("v3 puzzle file: malformed XML in <solutions>: ") + res.description());
    Reader srd(std::string_view(solChunk.data(), solChunk.size()));
    srd.setCurrentGrid(headerDoc.grid);
    const Problem & curProb = headerDoc.problems[curProblemIdx];
    for (auto c : chunkDoc.children()) {
      if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata) {
        if (!splitWs(c.value()).empty())
          throw FormatError("v3 puzzle file: text is not allowed inside <solutions>");
        continue;
      }
      if (c.type() != pugi::node_element)
        continue;
      if (std::string_view(c.name()) != "solution")
        throw FormatError(std::string("v3 puzzle file: unknown or misplaced element <") + c.name() + "> in <solutions>");
      Solution sol = srd.solution(c);
      headerValidator->validateSolution(curProb, sol, curSolIdx++);
      if (onSolution)
        onSolution(headerDoc, curProblemIdx, std::move(sol));
    }
    solChunk.clear();
  };

  size_t scanPos = 0;
  size_t lastSolEnd = 0;
  bool eof = false;
  bool done = false;
  /* markup that does not end in what has been read: more is read however
   * much is buffered already, since a tag or comment may be longer */
  bool needMore = false;

  while (!done) {
    if (!eof && (needMore || pending.size() - scanPos < 65536)) {
      pending.erase(0, consumed);
      scanPos -= consumed;
      if (lastSolEnd > 0)
        lastSolEnd -= consumed;
      consumed = 0;
      in.read(ioBuf, sizeof(ioBuf));
      const std::streamsize n = in.gcount();
      if (n > 0)
        pending.append(ioBuf, static_cast<size_t>(n));
      if (in.bad())
        throw FormatError("stream read error");
      if (in.eof() || n == 0)
        eof = true;
    }

    needMore = false;
    while (true) {
      const size_t lt = pending.find('<', scanPos);
      if (lt == std::string::npos) {
        if (inSolutions) {
          if (eof)
            throw FormatError("v3 puzzle file: malformed XML: unterminated <solutions>");
        } else {
          skeleton.append(pending, consumed);
          consumed = pending.size();
        }
        scanPos = pending.size();
        break;
      }

      const size_t end = streamFindMarkupEnd(pending, lt, eof);
      if (end == std::string::npos) {
        if (!inSolutions) {
          skeleton.append(pending, consumed, lt - consumed);
          consumed = lt;
        }
        scanPos = lt;
        needMore = true;
        break;
      }

      const std::string_view tag = std::string_view(pending).substr(lt, end - lt);
      bool isClose = false;
      bool isSelfClose = false;
      const std::string_view name = streamParseTagName(tag, isClose, isSelfClose);

      if (inSolutions) {
        if (!name.empty()) {
          if (isClose) {
            depth--;
            if (depth == bodyDepth + 3 && name == "solutions") {
              solChunk.append(pending, consumed, lt - consumed);
              flushSolutionsChunk();
              if (curSolIdx > 0) {
                streamedProblems.insert(curProblemIdx);
                // Preserve opening tag attributes on placeholder so Reader checks them.
                std::string placeholder = curSolutionsOpenTag;
                if (!placeholder.empty() && placeholder.back() == '>') {
                  placeholder.pop_back();
                  placeholder += "/>";
                } else {
                  placeholder = "<solutions/>";
                }
                skeleton.append(placeholder);
              } else {
                skeleton.append(curSolutionsOpenTag);
                skeleton.append("</solutions>");
              }
              consumed = end;
              scanPos = end;
              lastSolEnd = 0;
              inSolutions = false;
              continue;
            }
            if (depth == bodyDepth + 4 && name == "solution")
              lastSolEnd = end;
          } else if (isSelfClose) {
            if (depth == bodyDepth + 4 && name == "solution")
              lastSolEnd = end;
          } else {
            depth++;
          }
        }
        scanPos = end;
        if (lastSolEnd > 0 && solChunk.size() + (lastSolEnd - consumed) >= targetChunk) {
          solChunk.append(pending, consumed, lastSolEnd - consumed);
          consumed = lastSolEnd;
          lastSolEnd = 0;
          flushSolutionsChunk();
        }
        continue;
      }

      // Not inSolutions.
      if (!name.empty()) {
        if (isClose) {
          depth--;
          if (depth == bodyDepth && name == "problems")
            inProblems = false;
          if (depth == bodyDepth + 1 && name == "problem") {
            inProblem = false;
            inResults = false;
          }
          if (depth == bodyDepth + 2 && name == "results")
            inResults = false;
        } else {
          if (depth == 0)
            rootIsV2Puzzle = (name == "puzzle" && streamTagAttribute(tag, "version") == "2");

          if (otherVersion && depth == bodyDepth && name != "meta") {
            skeleton.append(pending, consumed, lt - consumed);
            skeleton.append("</puzzle>");
            if (wrapped)
              skeleton.append("</puzzle>");
            done = true;
            break;
          }

          if (!sawV3Root && name == "puzzle" &&
              ((depth == 0 && isV3Version(streamTagAttribute(tag, "version"))) || (depth == 1 && rootIsV2Puzzle))) {
            sawV3Root = true;
            wrapped = (depth == 1);
            bodyDepth = depth + 1;
            if (streamTagAttribute(tag, "version") != formatVersion)
              otherVersion = true;
          }

          if (sawV3Root && !otherVersion) {
            if (depth == bodyDepth && name == "problems" && !isSelfClose) {
              skeleton.append(pending, consumed, lt - consumed);
              problemsOpenPos = skeleton.size();
              skeleton.append(pending, lt, end - lt);
              consumed = end;
              scanPos = end;
              inProblems = true;
              depth++;
              continue;
            }
            if (inProblems && depth == bodyDepth + 1 && name == "problem") {
              if (isSelfClose) {
                nextProblemIdx++;
              } else {
                skeleton.append(pending, consumed, lt - consumed);
                curProblemStartPos = skeleton.size();
                curProblemIdx = nextProblemIdx++;
                skeleton.append(pending, lt, end - lt);
                consumed = end;
                scanPos = end;
                inProblem = true;
                inResults = false;
                depth++;
                continue;
              }
            }
            if (inProblem && depth == bodyDepth + 2 && name == "results" && !isSelfClose)
              inResults = true;
            if (inResults && depth == bodyDepth + 3 && name == "solutions" && !isSelfClose) {
              skeleton.append(pending, consumed, lt - consumed);
              curSolutionsOpenTag.assign(tag.data(), tag.size());
              curSolIdx = 0;
              prepareCurrentProblem();
              consumed = end;
              scanPos = end;
              lastSolEnd = 0;
              solChunk.clear();
              inSolutions = true;
              depth++;
              continue;
            }
          }

          if (!isSelfClose)
            depth++;
        }
      }

      skeleton.append(pending, consumed, end - consumed);
      consumed = end;
      scanPos = end;
    }

    if (done)
      break;
    if (eof && !needMore)
      break;
  }

  if (inSolutions)
    throw FormatError("v3 puzzle file: malformed XML: unterminated <solutions>");

  pugi::xml_document d;
  auto res = d.load_buffer(skeleton.data(), skeleton.size(), parseFlags, pugi::encoding_utf8);
  if (!res) {
    size_t line = 1 + std::count(skeleton.begin(), skeleton.begin() + std::min<size_t>(res.offset, skeleton.size()), '\n');
    throw FormatError("v3 puzzle file, line " + std::to_string(line) + ": malformed XML: " + res.description());
  }
  bool isWrapped = false;
  auto root = v3Root(d, &isWrapped);
  if (!root)
    throw FormatError("not a v3 puzzle file: neither <puzzle version=\"3\"> nor <puzzle version=\"2\"> holding one");
  Document doc = Reader(skeleton, &streamedProblems).document(root);
  validate(doc);
  return doc;
}

} // namespace v3
