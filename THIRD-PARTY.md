# Software in BurrTools by others

BurrTools itself is free software under the GNU General Public License
(`COPYING`). The programs contain, linked in or packed with them:

| Software | Used by | Licence |
| :--- | :--- | :--- |
| [Qt 6](https://www.qt.io) (Base, Declarative, SVG, ShaderTools) | `burrtools` | LGPL 3 or GPL 2/3; the libraries Qt carries itself are listed in [Qt's licence page](https://doc.qt.io/qt-6/licenses-used-in-qt.html) |
| [ICU](https://icu.unicode.org), and the X11 and Wayland helper libraries Qt needs | `burrtools` on Linux | Unicode License; MIT |
| Selawik, a typeface by Microsoft | `burrtools` | SIL Open Font License 1.1 (`OFL-Selawik.txt`) |
| [FLTK](https://www.fltk.org) and Fl_Table | `burrtools-legacy` | LGPL 2 with FLTK's exceptions |
| [gl2ps](https://geuz.org/gl2ps/), TR by Brian Paul | `burrtools-legacy` | LGPL 2 |
| [Lua](https://www.lua.org) | `burrtools-legacy` | MIT |
| [libpng](http://www.libpng.org) | `burrtools-legacy` | libpng licence |
| [Manifold](https://github.com/elalish/manifold) | all | Apache 2.0 |
| [zlib-ng](https://github.com/zlib-ng/zlib-ng), zlib | all | zlib licence |
| [pugixml](https://pugixml.org) | all | MIT |
| [nlohmann/json](https://github.com/nlohmann/json) | both GUIs | MIT |

The source of BurrTools, with the versions of all of these and the scripts
that build the programs from them, is at
<https://github.com/burr-tools/burr-tools>. On macOS and Linux Qt is Qt's own
binaries, with the source at <https://download.qt.io/official_releases/qt/>; on
Windows it is MSYS2's `qt6-static`, with the source and MSYS2's changes at
<https://packages.msys2.org/base/mingw-w64-qt6-static>.
