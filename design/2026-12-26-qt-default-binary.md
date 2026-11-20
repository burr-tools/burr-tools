# Ship the Qt GUI as `burrtools`; keep the FLTK one as `burrtools-legacy`

Status: built 2026-12-26 on `feat/qt-default-binary`, on top of #247, with the
decisions in §1. The plan said five pull requests; it became one branch with a
commit per part. What was built differently is marked *As built*. Not done:
the checks on real machines (§3, "Before the release"), and a page in front of
the user guide.

Base: `master` at `b6843516` (#246 merged) with #247 (`feat/qt-rotations`,
`5affcf49`) merged on top; the two merge without conflicts. All statements
about code were read on that tree. #250, #238 and #249 are not counted.

"Legacy" is the FLTK GUI (`src/gui`), "Qt" the Qt 6 Quick GUI (`src/qtgui`).

This replaces step 8 ("Cut-over") of
`design/2026-12-10-qtgui-spec-status-and-plan.md` §3: that step removed
`src/gui` at once. Here legacy is renamed and still shipped; removing it is a
later decision (§8).

## 1. Summary

- The Qt GUI covers the daily work of the legacy GUI. The switch is mostly
  packaging: today no release contains the Qt GUI at all.
- The largest piece of work was linking Qt statically on macOS and Linux, given
  up again on 2026-12-30 (D2). Only Windows has a static Qt ready to use; the other two need one built from
  source (§3, PR 1).
- Settings: legacy has 12 a user can choose. Qt had copied 11 of them on its
  first start; two of those did nothing there. Now it has 9 of the 12:
  *Lighting* and *Fade out removed pieces* are always on, *Use OpenGL display
  lists* is gone, and the render style is copied, with legacy's look as the
  default (D8, D9).
- Missing in Qt: 11 things dropped by a recorded decision, and 6 that nobody
  decided to drop (§6). The largest of the 6 is the **"edges" render style**,
  which 0.8's release notes advertised as new.
- One Qt problem mattered much more once it is the default: its window needed
  960 x 640 dp, so it does not fit a 1366 x 768 screen at 150 % or
  1920 x 1080 at 200 %.

### Decisions

| # | Question | Decision |
| :-- | :--- | :--- |
| D1 | Name of the legacy program | `burrtools-legacy`; on macOS `BurrTools Legacy.app` |
| D2 | How Qt is shipped | First: linked statically on every OS. Since 2026-12-30: statically on Windows; on macOS and Linux one file with the shared Qt inside (§3, PR 1) |
| D3 | Oldest macOS | 14.0 for Qt; legacy stays at 13.3 |
| D4 | Red/cyan (anaglyph) modes | Dropped |
| D5 | "Edges" render style | Ported: *Real edges only* in the 3D view's Display menu, shown when the voxel style is Flat |
| D6 | Which accessibility items block the switch | Only small screens (§6.4) |
| D7 | A release candidate | Not now; to be looked at with the auto-updater |
| D8 | Default voxel style | Legacy's look (*Classic*), and legacy's saved choice is copied. This replaces the decision of 2026-10-05 |
| D9 | Settings to prune, Qt only | Lighting and Fade out removed pieces: no setting, always on. Use OpenGL display lists: removed. Undo history depth: 50 by default |
| D10 | Legacy's interface | Frozen: no UI changes there any more. The agent runbooks say so |

## 2. What ships today, and what will

Today's release (v0.8.0) holds legacy, `burrTxt` and `burrTxt2`. The Qt GUI
exists only as a CI artifact kept for 30 days. Artifact sizes in #247's last CI
run, legacy and Qt: Windows 7.3 and 47.9 MB, macOS 12.1 and 49.7 MB, Linux 6.7
and 45.8 MB. The Qt ones carry shared libraries; the standalone Windows program
is 63 MB, 24 MB compressed. The static Linux one, built in the container
on 2026-12-27, is 66 MB, 24 MB compressed; it passes its self-check and draws
its window, the 3D view included, on Ubuntu 22.04 and on Debian 12 (a virtual
screen and Mesa's software OpenGL in both). What macOS's weighs is not known
yet: only its CI job can build it.

| | Today | After |
| :--- | :--- | :--- |
| Windows zip | `burrtools.exe` (FLTK), `burrTxt.exe`, `burrTxt2.exe`, examples, README, COPYING | `burrtools.exe` (Qt), `burrtools-legacy.exe`, both burrTxt, examples, README, COPYING, third-party licences. No DLLs |
| macOS DMG | `BurrTools.app` (FLTK), Examples, README | `BurrTools.app` (Qt, no frameworks inside), `BurrTools Legacy.app`, Examples, README |
| macOS extras | `-app.zip`, `burrTxt`, `burrTxt2` | the same, the zip with `BurrTools.app` alone |
| Linux | tar.gz: `burrtools` (FLTK), both burrTxt, examples | tar.gz: `burrtools` (Qt), `burrtools-legacy`, both burrTxt, examples, licences |

What keeps its name:

- **Settings files.** Qt keeps `.burrtools-qt.rc`, legacy keeps
  `.burrtools.rc`. Renaming either would lose preview users' settings or let
  two programs with different keys write one file.
- `BURRTOOLS_QT_SETTINGS`, the `qt_*` meson options, the `*-qt` just recipes,
  and the directories `src/qtgui` and `src/gui`. They name the toolkit, not
  the program.
- The puzzle file format. Both programs read and write the same files.

## 3. Work

Five pull requests. PR 1 and PR 2 are independent of each other; PR 2 can be
split. PR 3 and 4 should land close together, since between them `master`'s
packages would hold the wrong program. Start with PR 1: it is the part whose
size is least known.

### PR 1: a static Qt on every platform

**Changed on 2026-12-30: static on Windows only.** The owner's decision, after
both kinds had been measured; it replaces D2 and the *As built* notes below and
under PR 4. macOS and Linux ship one file with the shared Qt inside, and no
draft release holds a Qt any more.

| | Windows | macOS | Linux |
| :--- | :--- | :--- | :--- |
| Shipped | `burrtools.exe`, Qt linked in | `BurrTools.app` | an AppImage, named `burrtools` in the tarball |
| Qt | MSYS2's `qt6-static`, installed ready-made in every run; the Windows tests use MSYS2's shared Qt of the same version | 6.11, Qt's own binaries, cut to the Mac's processor type | 6.11.3, Qt's own binaries |
| Made by | `package-windows` (`scripts/build-qt-static.sh`) | `qt-macos`, the app its tests ran on; `package-macos` adds the rest | `package-linux`, in an Ubuntu 22.04 container (`scripts/linux-release.Dockerfile`) |

- *Why a container for Linux still:* an AppImage does not bring glibc. Built on
  the runner's Ubuntu 24.04 it would not start on Ubuntu 22.04 or Debian 12.
- *No Qt is compiled by us, so none is kept:* not in a draft release and not in
  the Actions cache. `ccache` speeds up our own code only.
- *Previews:* gone on Windows and Linux; a pull request that touches the Qt GUI
  gets the release packages themselves.

| Platform | Today | To do |
| :--- | :--- | :--- |
| Windows | Works: MSYS2's `qt6-static`, `scripts/build-qt-static.sh`, on demand in `qt-standalone.yml` | Make it part of the regular CI |
| macOS | Nothing | Build Qt statically from source; link the program with it |
| Linux | Nothing | The same |

*As built:* `scripts/build-static-qt.sh` builds Qt 6.11.3 from source, by
checksum; `scripts/build-qt-static.sh` links the program on all three systems.
CI keeps the static Qt under the hash of the script and builds it when it is
missing, instead of a workflow started by hand: there is no version to keep in
step. It is attached to a draft release (`static-qt-linux`, `static-qt-macos`;
`scripts/static-qt-store.sh`), not in the Actions cache, which drops what a week
did not use and is full already, so that every release would have built it
again. A draft has no tag and is not public. The cost is a long job after each
change of the script.
Linux builds in an Ubuntu 22.04 container (`scripts/static-qt.Dockerfile`), so
the program needs glibc 2.35. The Qt suites still run against the shared Qt
only (point 4): the package jobs run the static program's self-check and draw
its window.

1. **Build Qt once, not on every run.** A workflow started by hand builds one
   pinned Qt version for macOS and Linux with only the modules the program
   needs (base, shadertools, declarative, svg) and stores the result with its
   checksum. The normal jobs download it. If it is stored as a GitHub release,
   mark that one a pre-release: the update check asks for the *latest* release,
   and must not be handed a Qt.
2. **Make the static link work outside Windows.** `src/qtgui/meson.build` adds
   `-static`, and `scripts/qt_static_link.py` names the Windows platform
   plugin and uses GNU linker groups. macOS needs the Cocoa plugin and no
   groups; Linux needs the X11 and Wayland plugins with their OpenGL parts, and
   the desktop portal's for native file dialogs.
3. **What "static" means on Linux.** Qt, its plugins and the C++ runtime are
   linked in. glibc, the graphics driver's libraries, X11/Wayland and
   fontconfig stay the system's: the driver has to be, and Qt's own deployment
   guide advises it for X11. So the program needs a glibc as new as that of the
   machine it was built on; build Qt and the program on the oldest Ubuntu
   runner that can. A check like the Windows script's fails the build when any
   other library is needed.
4. **Test what ships.** `test/qtgui` is skipped for a static build. Build the
   Qt tests against the static Qt as well, where it has Qt Test and Qt Quick
   Test. At the least run the self-check, the smoke test and the gallery
   comparison with the static program; the shared build keeps running
   everything.

If Linux cannot be made to work, today's AppImage is the way back: also a
single file, with Qt inside it. That would be a decision to bring back, not
a silent change.

### PR 2: close the gaps that must not ship

*As built:* below 960 x 640 dp the window's content scrolls, by wheel, bars and
keyboard focus, and needs less width while a card is a rail. The fade and
display-list rows went the other way (D9). "Edges" is a switch in the Display
menu rather than a fourth voxel style (D5). It leaves out the line between two
faces of one kind that continue each other, which is what 0.8's NEWS describes;
legacy since #202 draws those lines faintly instead.

| Item | Where | Done when |
| :--- | :--- | :--- |
| Small screens: clamp the window to the screen; below 960 x 640 dp collapse the cards to rails or scroll | `src/qtgui/qml/Main.qml`, `App.windowPlacement`, `src/uicore/windowplacement.*` | The whole window is reachable at 1366 x 768, 150 % |
| *Fade out removed pieces* does nothing: make the Solver's scene read it | `src/uicore/solutionscene.*`, `solvercontroller.cpp` | Off: a removed piece vanishes at once; a uicore test |
| Remove the *Use OpenGL display lists* row and its key | `SettingsDialog.qml`, `settingscontroller.*` | Row gone; an old file with the key still loads |
| *Classic* is the default voxel style (D8), first in the Settings row | `vocabulary.h`, `settingscontroller.*`, `SettingsDialog.qml` | A first start without any settings file shows Classic; the four tests that expect Flat are changed (`test_ui_vocabulary`, `test_qtgui`, `test_viewport`, `tst_settings`); start-up time measured again |
| Copy legacy's render style (D8): voxel to Classic, STL to STL, edges to Edges, or to Classic if D5 is no | `SettingsController::seedFromLegacy` | A test per value |
| "Edges" style, if D5 is yes: a fourth value of *Voxel style* | `vocabulary.h`, `src/uicore/scenemesh.*`, `SettingsDialog.qml` | Drawn for every voxel type; gallery reference |
| `--check-for-updates`, as legacy's | `src/qtgui/main.cpp` | Same output and exit codes |
| Solver keys missing from Help > Keyboard shortcuts | `commandcontroller.cpp` | List, slider, seekbar and player keys listed |
| #240: 3D view hint clipped at 960 px, comment dialog wraps twice | QML | Issue closed |
| Shift+click on a piece in the Solver's 3D view hides it (§6) | `solvercontroller.*` | The chip follows; the hint and shortcuts name it |

### PR 3: rename

1. `meson.build`: the FLTK target becomes `burrtools-legacy`; the Qt target
   becomes `burrtools`.
2. **Without Qt.** `qt_gui` is `auto`, so a machine without Qt 6.8 would build
   no `burrtools` and hear nothing of it. Keep `auto`, so that `burrTxt` and
   legacy still build, but print a warning and a summary line: "burrtools (Qt
   GUI): not built, needs Qt >= 6.8 and meson >= 1.7". Legacy never takes the
   name as a fallback.
3. **Stale builds.** An existing build directory keeps the old FLTK
   `burrtools` when Qt is not found. `just check-gui` must run
   `burrtools-legacy`, and BUILD.md must say to delete the old file.
4. Program texts: Qt's `--help` and its "unknown option" message; its
   `Info.plist`, `.rc` and `.manifest`; `src/tools/envvars.h`. Legacy's window
   title and About say "BurrTools Legacy", so screenshots in bug reports can be
   told apart.
5. Scripts and tests that name the program: `justfile`, `package-qt.sh`,
   `build-qt-static.sh`, `profile-qt.sh`, `create-macos-bundle.sh`,
   `qtgui_smoke.py` (checks the help text), `qt_static_link.py`,
   `qml_aot_report.py`, `check_density_tokens.py`, `test/qtgui/meson.build`,
   `test/qtgui/test_viewport.cpp`; the workflows `build-and-release.yml`,
   `qt-profile.yml` and `qt-standalone.yml`.

Done when `just build` and `just test` pass with Qt and without it, both
programs pass `--self-check`, and `grep -r burrtools-qt` finds only the
settings file name and history (NEWS, `design/`).

### PR 4: packages and release

Today's `release` job waits for `build-linux`, `build-windows` and
`build-macos` and publishes only their artifacts.

*As built:* the packages are made by `package-linux`, `package-windows` and
`package-macos` from the static program and the `build-*` jobs' tested binaries
(`scripts/package-release.sh`, `scripts/create-macos-bundle.sh`).
`package-qt.sh` stays, for trying a pull request: it needs no static Qt.
`qt-standalone.yml` is gone. The packages run no `burrTxt` solve of their own
(point 3).

1. **One package job per platform**, after the legacy and the Qt job of that
   platform. It takes legacy and burrTxt from the first and Qt from the second,
   so every shipped file is the one its tests ran on. `release` then waits for
   the three package jobs.
2. **Make Qt packaging required.** On macOS and Linux the packaging step is
   `continue-on-error`; a failure would publish a release without the main
   program. The packages take the static program of PR 1, which makes
   `package-qt.sh` with its `windeployqt`, `macdeployqt` and `linuxdeploy`
   steps unnecessary.
3. **Check each package** as a user gets it: unpack, run `--self-check` on
   both GUIs, take one `--screenshot` with Qt, solve one example with `burrTxt`.
4. **Windows.** Four programs, README, COPYING, licence texts and the examples.
   Qt 6 needs Windows 10 or later; state it.
5. **macOS.** The Qt app takes over the identity `org.burrtools.burrtools`,
   the `.xmpuzzle` document type (rank Owner), the document icon and
   `CFBundleVersion`. The preview has none of these: without them,
   double-clicking a puzzle would open legacy or nothing. Legacy gets
   `org.burrtools.burrtools-legacy` and rank Alternate. The DMG's README names
   both apps in its `xattr` step.
6. **Linux.** The tarball holds the programs as today. A `.desktop` file, a MIME
   type and icons (#101) fit here but need not block.
7. **Licences.** Ship the texts for Qt, for the libraries linked into it and
   for the Selawik font (OFL). A maintainer should review the list.

### PR 5: documents

- `README.md`: download table, screenshots, system requirements, "Where is the
  old program". The preview section goes.
- `BUILD.md`: Qt is the main build, legacy the extra.
- `NEWS`: the switch, what moved (§5.3), what only legacy has (§6), that the
  red/cyan modes are gone from the new program, and that macOS 13 users start
  `BurrTools Legacy.app`.
- `doc_src/userGuide.t2t` still describes the FLTK window and starts
  `burrGui.exe`. The program's Help opens that guide on the web. As a minimum,
  put a page in front of it that maps old places to new ones; a rewrite is a
  project of its own.
- `src/qtgui/README.md`, `src/uicore/AGENTS.md`, `llm_docs/*`,
  `design-spec/gui-migration.md`: names, and the rule that legacy gets fixes
  only.

### Before the release

There is no release candidate (D7), so these checks are the only trial on real
machines. Do them with the packages CI makes from `master`, before the tag:

- Windows 10 and 11, one with an old integrated GPU, and a remote desktop
  session.
- macOS 14 and the current one: a downloaded DMG, double-clicking a puzzle
  with both apps installed, and upgrading over 0.8's `BurrTools.app`.
- Linux: X11, Wayland, and a machine without Vulkan. #112 (rotation speed) and
  start-up time have only Linux to be tested on.
- Everywhere: a first start with a 0.8 settings file, and a save in each
  program opened in the other.

**Going back.** If a check fails and cannot be fixed in time, ship with the names
swapped back; after the release, do that in a fix release.
Settings and puzzle files are untouched by the rename, so nothing has to be
migrated in either direction.

## 4. Settings

This section compares the two programs as they were when the plan was written;
the *In Qt* column and §4.5 are brought up to date with D8 and D9.

### 4.1 How they carry over

On its first start, when `.burrtools-qt.rc` does not exist, Qt copies the
values below from legacy's `.burrtools.rc`. It never writes that file and never
reads it again. So:

- A user coming from 0.8 keeps their choices.
- Someone who has run a preview build is not asked again: later changes in
  legacy do not reach Qt.
- After the first start the two programs' settings are independent.

Both files are in the Documents folder on Windows and the home folder elsewhere.

### 4.2 Legacy settings and their Qt equivalent

"Copied" is what happens on the first start.

| Legacy setting (key) | What it does | Default | In Qt | Default | Copied |
| :--- | :--- | :--- | :--- | :--- | :--- |
| Use Tooltips (`tooltips`) | Help text when the mouse rests on a control | on | General > Show tooltips | on | yes |
| Use Lights in 3D View (`lightning`) | Shaded pieces; off draws them flat and unlit | on | none: always shaded (D9) | | no |
| Fade Out Pieces (`fadeout`) | In the disassembly animation a removed piece fades instead of vanishing | on | none: always fades (D9) | | no |
| Use openGL display lists (`displaylists`) | Caches geometry in the driver; an old speed-up that upsets some drivers | off | none (D9) | | no |
| Use new rotation method (`rotator`) | On: drag turns the view. Off: arc-ball | on | 3D view > Rotation method: Drag / Arc-ball | Drag | yes |
| Reverse scroll zoom direction (`reversescrollzoom`) | Turns the wheel's zoom direction round | off | 3D view > the same | off | yes |
| Show View Cube (`showviewcube`) | The cube in the corner that turns the view when clicked | on | 3D view > the same | on | yes |
| Check for updates at startup (`checkForUpdates`) | Asks GitHub at most once a day | on | General > Check for updates at launch | on | yes |
| Undo History Depth (`undodepth`) | Number of undo steps: 25, 50, 100, 200 | 25 | General > the same, and also 500 | 50 (D9) | only when changed: legacy writes its default as 0 |
| Worker Threads (`numthreads`) | Threads the assembler and disassembler share, 1 to the number of cores | 60 % of cores | Performance > the same | same rule | yes |
| Rectangle or paint mode, two buttons by the grid (`rubberband`) | A drag in the 2D grid fills a rectangle, or paints cell by cell | paint | Voxel editor > Area | off | yes |
| Render style, three status-line buttons (`renderstyle`) | How voxels look: voxel, edges, STL | voxel | 3D view > Voxel style: Flat / Classic / STL. "Voxel" is Classic; "edges" is Flat with Display menu > Real edges only (D5) | Classic (D8) | yes |
| Window position and size (`windowpos*`) | Where the window opens | 800 x 600 | `ui.window.*`, and whether it was maximised | centred, at most 1600 x 1000 | no: FLTK measures differently |
| Last update check, skipped version | The update check's memory | none | `update.*` | none | no; costs one extra check |

The first 12 rows are the user's choices; the last two are the program's memory.

### 4.3 Settings only Qt has

| Setting | What it does | Default |
| :--- | :--- | :--- |
| General > Interface density | Standard, or Minimal: no captions, narrower cards, help in tooltips | Standard |
| General > Theme | Light, Dark, or the system's | Light |
| General > Shape colours | Okhsl (equal brightness), Muted, or Legacy (the old colours). Exported images always use Okhsl | Okhsl |
| General > Single-key shortcuts | O, P, F, E and 1 to 4 without Ctrl | on |
| 3D view > Anti-aliasing | Off, 2x, 4x, 8x | 4x |
| View > Show menu bar (Windows, Linux) | Hides the menu bar | on |

Settings apply at once (legacy: when its window closes), are searchable, and
can be reset by page or all together. A reset leaves alone what is not in the
Settings window: Area mode, menu bar, Display menu, window and card layout.

Also remembered, without a row in Settings: §4.4.

### 4.4 Panels, sections and view switches

None of these is in the Settings window, and its resets leave them alone.

**Kept across restarts** (in `.burrtools-qt.rc`):

| Switch | Default | In legacy |
| :--- | :--- | :--- |
| Left and right card shown or collapsed, separately in Entities, Puzzle and Solver | shown | None: panes can only be dragged smaller |
| Entities: *Transform*, *Fit & scale*, *Repair & surface* open or closed | all closed | The tabs *Transform*, *Size* and *Tools*: one is always shown; not saved |
| Solver: width of *Movements* | the card's normal width | A window of its own, resizable; not saved |
| Display: *Axes*, *Grid boundary* | on | Always drawn |
| Display: *Active layer slab* | on | None |
| Display: *Dim other layers* | off | None |
| Display: *Projection* | Perspective | Perspective only |
| Display: *Voxel colour* (Piece, Voxel) | Piece | Status-line buttons; not saved |
| Display: *Real edges only* (shown with Flat) | off; on if legacy had "edges" | Status-line button; saved |
| Show menu bar (Windows, Linux) | on | Always shown |
| 2D grid: *Area mode* | off, or as in legacy | Two buttons; saved |
| Puzzle: *In this puzzle* as table or chips | table | A list; the table is the *Detail* window |
| Puzzle: *All pieces* open or closed | open | Always shown |
| Puzzle, right card: *Groups*, *Colour rules* open or closed | closed | Always shown; groups are in the *Detail* window |
| Puzzle, right card: *Movement* open or closed | open | None |
| Solver: solutions as list or slider | list | Slider only |
| Solver, Display: *Show through solid pieces* | on | None |
| Window size, place, maximised | centred | Saved |

**For the session only** (back to the default at the next start):

| Switch | Default | In legacy |
| :--- | :--- | :--- |
| Focus 2D / Focus 3D | neither | *Toggle 3D* swaps the large 3D view and the grid; starts with 3D large; not saved |
| Puzzle, right card: *Selected piece* open or closed | open | Always shown |
| Solver: *Search options* open or closed | closed, with the number of changed options | All options always shown |
| Solver: solutions' order | by level, highest first | *Sort by* buttons; as found |
| Solver: *Movements* open or closed | closed | A button opens the window |
| Solver: a piece solid, wireframe or hidden | solid | The same |
| Solver: playing speed | 1x | None: the slider is dragged by hand |
| 3D view: *Edit* | off | None: only with Ctrl, Shift or Alt held |
| 3D view: *Orbit* or *Pan* | Orbit | Orbit only |
| Editor: *Mirror* and *Span* X, Y, Z | off | The same |
| Editor: tool, plane, layer | Fixed, XY, the first | The same; no other planes |
| Grid size: *Apply to all shapes* | off | The same |

### 4.5 What an upgrading user will notice

1. The voxels look as before (D8). The colours do not: *Shape colours* is Okhsl,
   and *Legacy* there brings the old ones back.
2. Variable voxels look as in legacy too: opaque with a black marker. *Flat*
   shows them see-through.
3. The window opens at its own size and place.
4. Pieces are always shaded and removed ones always fade, also for someone who
   had switched that off (D9).
5. Everything else in §4.2 is as they left it.

Someone who has run a preview build and never touched *Voxel style* changes from
Flat to Classic as well: a default is not written to the settings file.

## 5. Choices outside Settings

### 5.1 Solver options

Neither program saves these. Legacy keeps one set for the session; Qt keeps one
per problem for the session.

| Legacy | What it does | Default | In Qt | Default |
| :--- | :--- | :--- | :--- | :--- |
| Disassemble | Also checks that each assembly comes apart; only those that do are kept | off | What to check: Assemblies / Assemblies and disassembly | Assemblies; the second when the file has saved disassembly results |
| Drop Disassemblies | Checks, but stores only the level, not the moves | off | Search options > Don't keep the disassemblies | off |
| Expnsv Rot Check | A slower, more thorough search for duplicate solutions | off | Search options > Thorough rotation check | off |
| Rotation moves: Off / Fast / Balanced / Slow | Lets pieces turn by 90 degrees while coming apart (cube grids); how hard to search for turns | Off | Split in two: **Puzzle > Pieces may rotate** (saved in the file) and Search options > Rotation search, shown only when that is on | off; Balanced |
| Play, Bevel (Problems tab) | The gap between cubes and the cut at their edges, which decide whether a turn passes. Saved in the file | 0.02 / 0.05 | Puzzle > Movement | same |
| Sort by: Unsorted / Moves / Level | The order solutions are kept in, and so which survive the limit | Moves | Sort found solutions by; also "Number of pieces" | Moves |
| Drop | Keeps only every n-th solution | 1 | Keep every | 1 |
| Limit | Most solutions kept | 100 | Limit | 100 |
| Just Count | Counts solutions without storing them | off | **not offered** (§6.1) | |
| Keep Mirror / Keep Rotated Solutions | Does not merge solutions that are mirror images or rotations of another | off | **not offered** (§6.1) | |

### 5.2 Options in the dialogs

Carried over in full: Image export (background, 1 to 5 times supersampling,
piece or constraint colours, dim static pieces, page sizes, DPI, pixels, file
count, what to draw), Vector export (PS, EPS, TeX, PDF, SVG, PGF), STL export
(all parameters, binary or text, normals and insides preview), Export Solution
to STL, Import assemblies (destination and all filters), Convert, Shape
information with its select and remove buttons, Set range for all pieces,
Comment, New.

### 5.3 The same thing in another place

| Legacy | Qt |
| :--- | :--- |
| Toggle 3D, F4 | Focus 2D / Focus 3D |
| F5 to F8 for the four tools | 1 to 4 |
| + and - for the layer | Page Up / Page Down, or the layer strip |
| Zoom slider beside the 3D view | Wheel; zoom keys with the view focused |
| Ctrl / Shift / Alt + click in the 3D view: erase, fixed, variable | The same quick tools, and a 3D edit mode (E) for the chosen tool |
| W+ / W- | Weight in the shapes list |
| min=0 | Allow a range, or Set range for all pieces |
| Problem "Detail" window: ranges and groups | The Table view, and the piece's own card |
| Colour constraints, sorted by piece or by result | One matrix with three presets |
| Delete: All, Before, At, After, w/o DA; D DA, D A DA, A DA, A A DA, A M DA | The Manage menu, in words, with a preview of what goes |
| Colour button in the status line: piece / constraint colours | Display menu > Voxel colour |

## 6. Missing in Qt

### 6.1 Dropped by a recorded decision

| Element | What it did in legacy | Where it still is |
| :--- | :--- | :--- |
| **Placements** browser | Steps through each piece's possible placements | legacy |
| **Step** | Advances the assembler one step, for debugging | gone from legacy too (PR #226): the one assembler has no single step |
| **Just Count** | §5.1 | legacy, `burrTxt2 -c` |
| **Keep Mirror / Keep Rotated Solutions** | §5.1 | gone everywhere (PR #226): duplicates are always removed |
| **Add Movement**, and Shift/Ctrl+click to push or pull a piece, in Movements | Tries a move the program did not list, even an impossible one | legacy |
| **Setting** the maximum number of holes | Limits a search. Qt honours, shows and can clear a file's limit, but not set one | legacy |
| **Grid Scale** | Scales a shape up (5 times on cubes) and keeps only a frame of its edges and corners, hollow inside | legacy |
| Linked grid-size axes | Changing one size changes the ticked others | legacy |
| Moving a piece within a problem (arrows) | Changes the order pieces are listed in | legacy |
| **Red/cyan 3D (anaglyph)**, two modes | Draws the view for red/cyan glasses. The spec had mistaken it for a perspective switch (row L92); dropped 2026-12-26 (D4) | legacy |
| Growing the grid by Shift/Alt+clicking a face at its edge | Qt outlines the face in red and does nothing (spec C06) | legacy; or set the size first |

If one of these is to come back, Just Count is the likeliest to be asked for:
on a large puzzle it is the way to learn the number of solutions without
storing any.

### 6.2 Missing without a recorded decision

| Element | What it did in legacy | How it was lost | Proposal |
| :--- | :--- | :--- | :--- |
| **"Edges" render style** | Flat faces, lines only at real edges. Qt's Flat outlines every voxel, which is busier on large shapes | Not in the spec's table; new in 0.8 | Done (D5) |
| **Shift+click hides a piece** in the Solver's 3D view | Looks inside an assembly by clicking what is in the way. Qt has only the piece chips | Not mentioned | Done |
| **Fade switch** | §4.2 | Known, listed for P8 | Dropped (D9) |
| **Drag editing in the 3D view** | With Ctrl, Shift or Alt held, a drag edits every voxel it crosses. Qt edits one per click; a drag moves the view | Follows from the spec's mouse map; the loss is not stated | Accepted: one voxel per click (2026-12-27) |
| `--check-for-updates` | Checks from the command line | Not mentioned; ignored as unknown | Done |
| Render style and colour mode one click away | Status-line buttons. Qt has the style in Settings only | Not mentioned | Not needed: it is not changed that often (2026-12-27) |
| **The layer below in the 2D grid** | Filled cells of the layer under the current one show through very faintly, in every grid type, so that a shape can be built layer by layer. The user guide describes it | Not in the spec; found 2026-12-27 | Accepted: the 3D view shows where the layer sits (2026-12-27; in the spec) |
| **The newest best solution while solving** | With the last solution selected, as at Start, the view moves on to each better one. Qt shows the first one found and stays there | Noted in the Solver plan (`2026-11-13-qtgui-solver-workspace.md`), never as a loss | Done (2026-12-27) |
| **Resizable panes** | Every divider can be dragged, also the one beside the 3D view. Qt's cards have fixed widths, only *Movements* can be widened; long names are cut and the Problems list has a fixed greatest height | Not mentioned; found 2026-12-27 | Accepted: a sidebar is designed not to need it, *Movements* is the exception (2026-12-27; in the spec). Can come later |

### 6.3 Missing in both

File association and drag-and-drop of files on Windows and Linux (#100, #101),
translations (#29, #158).

### 6.4 Where Qt is weaker, not incomplete

From `src/qtgui/README.md`, *Deferred to the next phase*:

- **Accessibility and small screens** (D6):

  | Item | Who meets it | Today | Blocks? |
  | :--- | :--- | :--- | :--- |
  | Small screens | Anyone with a small laptop or high scaling | The window is never smaller than 960 x 640 dp. A 1366 x 768 screen at 150 % has 910 x 512, a 1920 x 1080 one at 200 % has 960 x 540: the bottom 100 dp or more, and at 150 % the right edge, are off the screen | yes (D6); done |
  | Text size | Users who raised Windows' text size | Ignored: all text keeps its size | no |
  | High contrast | Users of a high-contrast theme | Ignored: the program's own colours stay | no |
  | Contrast | Low vision | Some muted text, and white on the dark theme's red button, were below the WCAG AA ratio | no; done 2026-12-27 |
  | Keyboard | Users without a mouse | The Shortcuts window and Settings rows out of sight could not be scrolled to | no; done 2026-12-27 |
  | Screen readers | Blind users | Progress in Shape information and image export, and an STL preview error, are not read out; no pass with a real screen reader yet | no |

- Flat style does not show a problem's play and bevel; Classic does.
- Image export of large pages can need gigabytes of memory.
- Deleting a shape or problem clears its solutions for good, undo or not.
- It needs a GPU interface (Direct3D 11, Metal, or Vulkan/OpenGL). Where that
  fails, legacy is the way out: a good reason to bundle it.

## 7. Risks

| Risk | Answer |
| :--- | :--- |
| The Qt GUI does not start on a machine legacy ran on | Legacy in the package; the README says which to start |
| macOS keeps opening puzzles with legacy | Identity and document type move to Qt; tested with both installed (§3) |
| MSYS2's static Qt is the newest, not a pinned version | The Windows tests run with the same one; the package job starts the program and draws its window |
| A security or driver fix in Qt needs a new release of ours | True of the bundled shared Qt as well; the Qt version is pinned in one place |
| Packagers without Qt 6.8 get no `burrtools` | Warning at configure time, a note in NEWS and BUILD.md |
| Two programs each offer the same update | Harmless; both read the same release |
| #226 / #227 change the solver under both GUIs | Independent of the names. Do not merge them between the checks on real machines and the tag |
| #250 adds *Deepest* and *Rate* | Independent; whichever lands second rebases. If it misses the release, nothing here changes |

## 8. When legacy can go

Not part of this work. Suggested conditions, all of them:

1. Two releases with Qt as `burrtools`.
2. §6.2 is closed: each row ported, or dropped by a recorded decision.
3. The small-screen, text-size and high-contrast items are done.
4. No open issue whose answer is "use legacy".

Then `src/gui` and FLTK go, as the older plan's step 8 has it.
