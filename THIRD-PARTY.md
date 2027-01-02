# Software in BurrTools by others

BurrTools itself is free software under the GNU General Public License
(`COPYING`). The programs contain, linked in or packed with them, the software
below. The full texts of the Apache and LGPL licences (`Apache-2.0.txt`,
`LGPL-2.1.txt`) come with the packages and the macOS apps, and are in
[`licenses`](licenses). `burrTxt` and `burrTxt2` as macOS downloads of their own
are the programs alone, without the texts.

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
| [JSON for Modern C++](https://github.com/nlohmann/json) (nlohmann/json) | both GUIs | MIT |
| gzstream, by Deepak Bandyopadhyay and Lutz Kettner (`src/tools/gzstream.*`) | all | LGPL 2.1 or later |
| Half-edge library, by Pablo Diaz-Gutierrez (`src/halfedge`) | all | LGPL 2 or later |
| [Okhsl](https://bottosson.github.io/posts/colorpicker/) colour conversion, by Björn Ottosson (`src/uicore/okhsl.cpp`) | both GUIs | MIT |

The source of BurrTools, with the versions of all of these and the scripts
that build the programs from them, is at
<https://github.com/burr-tools/burr-tools>. On macOS and Linux Qt is Qt's own
binaries, with the source at <https://download.qt.io/official_releases/qt/>; on
Windows it is MSYS2's `qt6-static`, with the source and MSYS2's changes at
<https://packages.msys2.org/base/mingw-w64-qt6-static>.

## The MIT licence

For the software under it above:

- pugixml: Copyright (c) 2006-2025 Arseny Kapoulkine
- JSON for Modern C++: Copyright (c) 2013-2025 Niels Lohmann
- Okhsl: Copyright (c) 2021 Björn Ottosson
- Lua: Copyright (C) 1994-2008 Lua.org, PUC-Rio

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
