# BurrTools Build Instructions

BurrTools uses the Meson build system. This document describes how to build the project on Linux and macOS, and how to cross-compile for Windows.

Two graphical programs are built: `burrtools`, the GUI, made with Qt 6
("The GUI" below says how to get Qt), and
`burrtools-legacy`, the older one made with FLTK. Without Qt 6.8 and meson 1.7
the build leaves `burrtools` out, with a warning, and makes everything else.

## Prerequisites

### macOS

Install the required build dependencies using [Homebrew](https://brew.sh/):

```bash
brew install meson ninja cmake
```

- **Xcode Command Line Tools**: If not already installed, run `xcode-select --install` to obtain Apple Clang (with C++20 support) and Git.
- **CMake**: Required by Meson because FLTK is built from source as a CMake subproject.
- **Libraries**: Dependencies (FLTK 1.4, Manifold, Catch2, pybind11, libpng, zlib, zlib-ng) are automatically fetched and built as subprojects, and linked against native macOS frameworks (`Cocoa`, `OpenGL`, `ScreenCaptureKit`, `UniformTypeIdentifiers`).
- **Minimum macOS**: `burrtools-legacy` and `burrTxt` run on macOS 13.3 Ventura and later (`-Dmacos_deployment_target=13.3`, the default; the first macOS whose libc++ formats floating point with `std::to_chars`); `burrtools` on macOS 14 Sonoma and later (`-Dqt_macos_deployment_target=14.0`, the default).

#### Optional Static Analysis Tools (macOS)

To run the static analysis and code quality checks (`just check` and `just check-tidy`):

```bash
brew install cppcheck llvm just
```

Homebrew installs `llvm` keg-only, so `run-clang-tidy` and `clang-tidy` are not
on your `PATH`. You don't need to add them: `just check-tidy` finds them in the
keg (`$(brew --prefix llvm)/bin`) when they aren't on `PATH`.

Homebrew's cppcheck is usually newer than the one CI installs from Ubuntu, and
a newer cppcheck can report findings that CI's version doesn't. `just check`
prints the cppcheck version first, so check it before assuming a local-only
failure comes from your change.

### Linux

Install the required dependencies. FLTK 1.4, Manifold, Catch2,
pybind11 and zlib-ng are built automatically from the wraps in `subprojects/` (FLTK
is always built from source, never taken from the system, which is why
`cmake` is required; a system `libfltk1.3-dev` is ignored).

```bash
sudo apt-get update
sudo apt-get install -y meson ninja-build cmake build-essential pkg-config \
    libgl-dev libglu1-mesa-dev libpng-dev zlib1g-dev \
    python3 python3-dev
```

`python3-dev` provides the headers for the Python module (`-Dpython=auto`
builds it when they are found; `-Dpython=disabled` skips it).

#### Windowing backends (Linux)

FLTK picks its backend from the development packages it finds. The list
above is enough for a working X11 build (`libx11-dev` arrives through
`libgl-dev`); the extras only enable features.

- **X11, optional extras**: `libxext-dev libxft-dev libxinerama-dev
  libxcursor-dev libxfixes-dev libxrender-dev`. Each one found turns on
  its feature (Xft fonts, multi-monitor, cursors, ...); none is required
  for an X11-only build.
- **Wayland**: if FLTK finds the Wayland packages it builds the Wayland
  backend (together with X11 when X11 is present), and then it *requires*
  the X11 extras above. Install `libwayland-dev wayland-protocols
  libxkbcommon-dev libdecor-0-dev libpango1.0-dev libdbus-1-dev
  libegl-dev` plus the X11 extras to get it. If the core Wayland
  packages are missing FLTK silently builds without Wayland. If they are
  present but the X11 extras or `libegl-dev` are not, the configure step
  stops with an error.

```bash
# X11 extras
sudo apt-get install -y libxext-dev libxft-dev libxinerama-dev \
    libxcursor-dev libxfixes-dev libxrender-dev
# Wayland (also needs the X11 extras)
sudo apt-get install -y libwayland-dev wayland-protocols libxkbcommon-dev \
    libdecor-0-dev libpango1.0-dev libdbus-1-dev libegl-dev
```

#### Optional tools (Linux)

```bash
sudo apt-get install -y just cppcheck clang-tidy clang gcovr doxygen graphviz
```

`just` runs every recipe, `cppcheck` and `clang-tidy` are behind `just check`
and `just check-tidy`, `clang` is for the x86-64 Clang build CI also runs,
`gcovr` for `just coverage`, and `doxygen` with `graphviz` for `just docs`.

The update check needs no libcurl headers and links no libcurl: the few
ABI-stable constants it uses are declared in `src/tools/curl_abi.h`, and the
library itself is loaded at runtime (`libcurl.so.4`, or Debian's
`libcurl-gnutls.so.4`). Where none is installed BurrTools still runs, with
only the update check reporting itself unavailable. Installing
`libcurl4-openssl-dev` is optional but worthwhile: it lets the test suite
check those declared constants against the real header.

### Windows Cross-Compilation (from Linux)

Install the MinGW cross-compiler:

```bash
sudo apt-get install -y mingw-w64
```

## Building on Linux and macOS

1. Setup the build directory:

```bash
meson setup build
```

2. Compile the project:

```bash
ninja -C build
```

3. The executables and modules will be created in the `build/` directory:
   - `build/burrtools` - The GUI (when Qt was found)
   - `build/burrtools-legacy` - The older GUI
   - `build/burrTxt` - Command-line tool
   - `build/burrTxt2` - Command-line tool
   - `build/burrtools*.so` - Python wrapper extension module

In a build directory from before the names changed (2026-12), `build/burrtools`
is the old FLTK program: delete it if Qt is not found, as nothing replaces it
then.

## Cross-Compiling for Windows

A cross-compilation configuration file `cross-mingw64.txt` is provided for building Windows binaries from Linux.

1. Setup the build directory for Windows:

```bash
meson setup build-win --cross-file cross-mingw64.txt
```

2. Compile the project:

```bash
ninja -C build-win
```

3. The Windows executables will be created in the `build-win/` directory:
   - `build-win/burrtools-legacy.exe` - The older GUI (`burrtools.exe` is not
     cross-compiled; build it on Windows, see "The GUI" below)
   - `build-win/burrTxt.exe` - Command-line tool
   - `build-win/burrTxt2.exe` - Command-line tool

## Python Wrapper

BurrTools includes a Python C++ extension module that provides an iterator for streaming solutions as they are found.

### Running Python Tests
```bash
just test-py
```
Or directly:
```bash
PYTHONPATH=build python3 -m unittest discover -s test/python -v
```

### Usage Examples

#### 1. Loading and Solving an Existing Puzzle
```python
import burrtools

# Load puzzle from file
puzzle = burrtools.load("examples/PelikanBurr.xmpuzzle")
problem = puzzle.problems[0]

# Stream solutions via iterator
for sol in problem.solve(disassemble=True):
    print(f"Solution #{sol.solution_number}: level {sol.level}, moves: {sol.moves_text}")
    for p in sol.placements:
        if p.is_placed:
            print(f"  piece {p.piece_id} at ({p.x}, {p.y}, {p.z}) rot {p.transformation}")
```

#### 2. Creating and Solving a Puzzle Entirely in Python
```python
import burrtools

# Create an empty 3D cubic grid puzzle
puzzle = burrtools.Puzzle()
puzzle.comment = "2x2x2 cube from two 1x2x2 blocks"

# Define target result shape: 2x2x2 cube
target = puzzle.add_shape(2, 2, 2, name="cube")
target.fill([(x, y, z) for x in range(2) for y in range(2) for z in range(2)])

# Define piece shape: 1x2x2 slab
piece = puzzle.add_shape(1, 2, 2, name="slab")
piece.fill([(0, y, z) for y in range(2) for z in range(2)])

# Create problem and set piece constraints
problem = puzzle.add_problem(name="assemble cube")
problem.set_result(target)
problem.set_piece_count(piece, 2)

# Solve in-memory without saving to file!
for sol in problem.solve(disassemble=False):
    print(f"Assembly found with {len(sol.placements)} pieces")

# Optional: save to .xmpuzzle file
puzzle.save("my_puzzle.xmpuzzle")
```

## Cleaning Build Directories

To clean and rebuild from scratch:

```bash
rm -rf build
meson setup build
ninja -C build
```

For Windows builds:

```bash
rm -rf build-win
meson setup build-win --cross-file cross-mingw64.txt
ninja -C build-win
```

## Build Configuration

The project is configured to use:
- C standard: C11
- C++ standard: C++20
- Build type: Debug (by default)

To change the build type to release:

```bash
meson setup build --buildtype=release
```

Or for Windows:

```bash
meson setup build-win --cross-file cross-mingw64.txt --buildtype=release
```

## Task Automation & Static Code Checking

A [`justfile`](justfile) is provided for common build, testing, and static analysis workflows using [`just`](https://github.com/casey/just):

```bash
just               # Show available recipes (default)
just build         # Build binaries
just check         # Run fast static analysis (cppcheck) on src/
just check-tidy    # Run clang-tidy across src/
just check-scan    # Run Clang Static Analyzer (scan-build)
just check-analyzer# Build with GCC -fanalyzer
just check-all     # Run both cppcheck and clang-tidy
just test          # Run tests
just clean         # Clean build artifacts
```

### Runtime Sanitizers
To build with memory or thread sanitizers:
```bash
just build-asan    # AddressSanitizer & UndefinedBehaviorSanitizer
just build-tsan    # ThreadSanitizer (useful for diagnosing solver data races)
```

## The GUI (burrtools, Qt 6)

`burrtools` is what BurrTools releases as its GUI; how it is built inside is
described in [`src/qtgui/README.md`](src/qtgui/README.md). It is built when Qt
is found (the `qt_gui` meson option is `auto`; `-Dqt_gui=enabled` makes a
missing Qt an error).

**Needs:** Qt ≥ 6.8 with the Declarative (Qt Quick), ShaderTools, Svg and
Tools modules, and meson ≥ 1.7.

| Platform | Getting Qt |
| :--- | :--- |
| Windows | MSYS2 UCRT64: `pacman -S mingw-w64-ucrt-x86_64-qt6-{base,declarative,shadertools,svg,tools} zip` |
| macOS | the Qt online installer or `aqtinstall` (as CI does), whose Qt runs on macOS 13 and later; `brew install qt` works too (not covered by CI: its private headers are only in the frameworks, and `meson.build` adds them from there), but Homebrew builds it for your own macOS, so `burrtools` then targets that version (the build finds it in Qt's frameworks; the legacy binaries keep theirs) |
| Linux | Distributions shipping Qt ≥ 6.8 (e.g. Ubuntu 25.10+, Debian `forky`/`sid`; check with `apt-cache policy qt6-base-dev`) via apt, else the Qt online installer or `aqtinstall` (e.g. Ubuntu 22.04 ships 6.2, 24.04 ships 6.4), always with `qtshadertools`; the render tests also use `mesa-vulkan-drivers` |

```bash
# Distro Qt ≥ 6.8 only (Debian/Ubuntu):
sudo apt-get install -y qmake6 qt6-base-dev qt6-base-private-dev \
    qt6-declarative-dev qt6-declarative-private-dev qt6-declarative-dev-tools \
    qt6-svg-dev qt6-shadertools-dev \
    qt6-tools-dev qt6-tools-dev-tools \
    mesa-vulkan-drivers libvulkan-dev
# qt6-declarative-private-dev is needed by src/qtgui/qmloutlines.cpp (QtQml
# private headers); without it the build fails there.
# The render tests need a display: also install xvfb and run them under xvfb-run.
# Older distributions: Qt online installer or `pip install aqtinstall`,
# module `qtshadertools` (as CI does with jurplel/install-qt-action).
```

```bash
just build-qt        # configure with -Dqt_gui=enabled and build
just run-qt [file]   # run it, optionally on a puzzle file
just run-gallery     # the component gallery: every primitive in every state
just test-qt         # the self-check and the Qt tests (controllers, renders, QML)
just update-snapshots [rows] # rewrite the gallery reference images that changed (all rows, or e.g. button,switch)
just deploy-qt       # the program as released, in artifacts/qt (static .exe / .app / AppImage)
just qml-aot [--update] # QML bindings left to the JS engine, against test/qtgui/qml_aot_baseline.json
just bench-ui        # micro-benchmarks of src/uicore's hot paths (release build)
just startup-time    # cold and warm start-up times (artifacts/profile)
just profile-qml     # a qmlprofiler trace (a -Dqml_debug=true build of its own, build-prof)
just heap-qt         # a heaptrack profile (Linux)
```

**The release build.** Releases ship `burrtools` as one file to start, with its
Qt inside. `just deploy-qt` makes it in `artifacts/qt`, starts it once, and
fails if it needs a library other computers may not have.

| System | What is made | With which Qt |
| :--- | :--- | :--- |
| Windows | `burrtools.exe` with Qt and the C++ runtime linked in (`scripts/build-qt-static.sh`), for Windows 10 and later | MSYS2's static Qt |
| macOS | `BurrTools.app`, zipped (`scripts/package-qt.sh`, `macdeployqt`), for this Mac's processor type | the shared Qt it was built with |
| Linux | an AppImage (`scripts/package-qt.sh`, `linuxdeploy`) | the shared Qt it was built with |

- **Windows:** run it in an MSYS2 UCRT64 shell with
  `mingw-w64-ucrt-x86_64-qt6-static` (2.8 GB) and
  `mingw-w64-ucrt-x86_64-libatomic` installed beside the packages above. It
  configures a separate `build-static` directory with `-Dqt_static=true`, where
  `scripts/qt_static_link.py` works out the link line and the plugin imports.
  The program is about 63 MB, 24 MB zipped.
- **Linux:** the AppImage needs a glibc as new as that of the system it was
  built on, so releases build it in the Ubuntu 22.04 container of
  `scripts/linux-release.Dockerfile`, whose head shows the commands; it works
  on any computer with Docker. The graphics drivers' libraries, libX11,
  libxcb, libwayland-client, fontconfig, FreeType and the C++ runtime stay the
  system's.

**The version** comes from `scripts/version.sh`: the release tag on a tagged
commit, otherwise the release being worked on (`NEXT` in it) with `-pre` and the
commits since the last tag. The update check goes by the `-pre`: such a build is
offered that release once it is out. After a release, raise `NEXT` and start a
new section in `NEWS`.

`scripts/package-release.sh <dir with burrtools> <dir with the others>` then
makes the package. In CI the `package-*` jobs of `build-and-release.yml` do all
this, and a release publishes what they made.

`burrtools` also takes `--gallery`, `--screenshot=<file.png>` (draw the
window once, save it, quit), `--command=<key>` (run a command, e.g.
`export.stl`, once the window is up), `--check-for-updates`, `--self-check` and
`--help`.

Environment variables (`burrtools --help`, `burrTxt --help` and
`burrTxt2 --help` print the ones each program reads, with the solver's; the
full list is `src/tools/envvars.h`, which a test keeps complete):

| Variable | Effect |
| :--- | :--- |
| `BURRTOOLS_QT_SETTINGS` | use this settings file instead of `.burrtools-qt.rc`; the pipeline caches go beside it and Qt's own disk cache is switched off — for scripted runs that must not touch the user's files |
| `BURRTOOLS_RHI` | the 3D view's graphics API: `d3d11`, `d3d12`, `vulkan`, `opengl` or `metal` |
| `BURRTOOLS_OFFSCREEN_RHI` | the same for the image export and the render tests |
| `BURRTOOLS_TEST_QPA` | the platform plugin for `test_qtgui` (default `offscreen`; Linux CI uses `xcb` on Xvfb for Vulkan) |
| `BURRTOOLS_REQUIRE_GPU_TESTS` | render tests fail instead of skipping when no graphics backend can be made |
| `BURRTOOLS_REQUIRE_SNAPSHOTS` | a missing gallery reference image fails instead of skipping |
| `BURRTOOLS_UPDATE_SNAPSHOTS=1` | gallery checks write their grabs as the new references, only where missing or no longer matching |
| `BURRTOOLS_SNAPSHOTS_ONLY` | comma-separated gallery rows (`button,switch`) to check or update; unset: all |
| `BURRTOOLS_EARLY_DEVICE=0` | burrtools leaves the main window's Direct3D 11 device to Qt instead of making it at start-up on a thread of its own (`src/qtgui/earlydevice.h`); for A/B start-up comparisons |
| `BURRTOOLS_STARTUP_TRACE` | `1`: burrtools prints on stderr how long start-up took to each step -- the process start (Windows), Main.qml, the first frame on screen, the first with the workspace (and the opened puzzle) in it, and app ready -- the GUI thread idle after that; `quit` also quits there |
| `BURRTOOLS_QML_OUTLINES=1` | burrtools outlines every named item; the one under the mouse is highlighted and labelled with its `objectName` and QML file:line, and its parents are printed on stderr — for finding the code behind what is on screen (`src/qtgui/README.md`, "Reading the QML") |
| `BURRTOOLS_PROFILE_PUZZLE` | the puzzle `scripts/profile-qt.sh` opens (default `examples/PelikanBurr.xmpuzzle`) |

Performance checks and profiles (what each measures, which fail CI and which
only report): `design/2026-10-08-qtgui-performance-guide.md`, "Measuring".
`-Dqml_debug=true` lets qmlprofiler and the QML debugger attach; it is for
profiling builds, never a release. `-Ddxbc` (auto) ships the Direct3D
shaders compiled, sparing the HLSL compile (~50 ms) of a start without a
pipeline cache; it needs the Windows SDK's `fxc`, which an MSYS2 install
alone does not have -- without it the build ships HLSL source, as before
(`meson setup` says which).

The tests run headless. Render tests draw through Direct3D's WARP software
rasteriser on Windows and need no GPU; on Linux they need Vulkan, which
Mesa's lavapipe provides (`VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json`
and `BURRTOOLS_TEST_QPA=xcb` under `xvfb-run`, as CI does).

CI builds and tests the GUI on Linux, Windows and macOS. To try a pull request
that touches it without building it, take a workflow artifact (Actions ▸ a run ▸
Artifacts): `burrtools-windows` and `burrtools-linux` are the packages a release
would ship, `preview-macos` is the macOS app.
