# burrtools-qt — Performance Guide

**Date:** 2026-10-08, start-up work 2026-10-09/10
**Status:** a guide and a record. Start-up ("first paint" and "app ready")
is reworked and measured on Windows; macOS and Linux have a plan (below).
Rendering and interaction: P1, P2.2, P2.4, P2.5, P2.7 and the cheap half of
P2.1 are done; the rest of P2 (P2.1's cheaper sort, P2.3, P2.6) and P3 is
open. "The frame budget" says what may still miss a frame. The checks under
"Measuring" exist.
**Scope:** `src/qtgui`, `src/uicore`, the QML module `BurrTools.Ui`.

How to use this guide: measure first ("Measuring"); the start-up section
says what costs what and the rules that keep start-up fast; the backlog
says what is known to be left.

## Measuring

All headless (offscreen, or Xvfb with lavapipe on Linux) unless said
otherwise, no external service. Gates fail CI; reports never do.

| Check | Where | Runs | Gate or report |
| :--- | :--- | :--- | :--- |
| Start-up, first paint and app ready | `BURRTOOLS_STARTUP_TRACE=1 burrtools-qt <puzzle>` prints each step from process creation (BUILD.md); `=quit` quits once the app is ready | by hand, on the real display | report |
| Start-up, wall time | `scripts/profile-qt.sh … startup`, cold and warm; `just startup-time` (includes `--screenshot`'s fixed 1.5 s) | Qt profile workflow | report |
| UI text needs no fallback font | `TestTheme::uiTextNeedsNoFallbackFont`: every character in the QML's and the command table's strings is in Segoe UI | every Qt job (Windows; skipped elsewhere) | **gate** |
| Work counts | `anEditKeepsTheRowsAndBuildsTheSceneOnce`, `theTargetsOutgrowTheViewInSteps`, `theVoxelStyleSettingRebuildsTheMesh` (Qt Test) | every Qt job | **gate** |
| Graphics memory of the scene targets | `TestRender::theTargetsMemoryStaysInBudget`: bytes from size × format × samples (`SceneRenderer::targetBytes`); a 2048×1920 view at 4× under 256 MB, 8× near double | every Qt job | **gate** |
| Allocations per frame | `TestRender::framesDoNotAllocatePerTriangle` (orbiting a 12³ variable cube, ~20k translucent triangles: 0 B a frame from our code; the old sort took 414 720 B), `TestViewportController::aFrameReadsNoSettings` and `[depthsort][alloc]` (Catch2), through a counting `operator new` ([test/alloccount.h](../test/alloccount.h)) | every Qt job; `just test` | **gate** |
| Bindings left to the JS engine | `qtgui_qml_aot` meson test: `qmlcachegen --verbose -I <the import tree>` per QML file as the build runs it, against [test/qtgui/qml_aot_baseline.json](../test/qtgui/qml_aot_baseline.json) (Qt 6.11: 408; 1936 before P2.5); `just qml-aot [--update]` | every Qt job (compared where the Qt matches the baseline's, reported elsewhere) | **gate** (may only go down) |
| Sanitizers | `sanitizers` job: ASan + UBSan build; `test_burrtools` with leak checks, the Qt suites without (Qt and Mesa are not instrumented) | every push | **gate** |
| Micro-benchmarks | [test/bench_ui.cpp](../test/bench_ui.cpp), hidden `[bench]`: mesh building (8³, 20³, 20³ shell with a variable core, 50³), the depth sort (80k), vector export; `just bench-ui` | `build-linux` (run summary), Qt profile workflow | report |
| QML profile | `scripts/profile-qt.sh … qml` (qmlprofiler; a `-Dqml_debug=true` build); `just profile-qml` | Qt profile workflow (artifact `qt-profile`) | report |
| Heap profile | `scripts/profile-qt.sh … heap` (heaptrack, Linux); `just heap-qt` | Qt profile workflow | report |
| GPU timing | RenderDoc, PIX, Xcode | **no** — needs a real GPU and a person | local only |

Not done: `QRhi::statistics()` (the allocator's view of graphics memory) is
only filled on Vulkan and D3D12; the computed bytes cover what the renderer
owns on every backend.

**Timing start-up by hand.** Release build (`just build-release`), on the
real display -- offscreen hides the platform's and the GPU's costs. Discard
the first run of a newly built or downloaded executable: Microsoft Defender
scans it (1.2-1.5 s before `main()`). *Cold* here is a first start (no
settings file, so no pipeline cache), *warm* a start with both. Compare
builds run by run, interleaved, with medians of 8 or more; a laptop varies
±20 % between sessions. Let each run quit by itself (`=quit`): killing it
and starting the next at once slows that next start while the driver tears
the last one down. Qt's own timings help:
`QT_LOGGING_RULES="qt.scenegraph.time.renderloop=true;qt.rhi.general=true;qt.qpa.fonts=true"`
with `QT_FORCE_STDERR_LOGGING=1` (burrtools-qt is a GUI program, so Qt
logs to the debugger otherwise).

## Start-up: first paint and app ready

**First paint** is the first frame on screen. **App ready** is the first
moment the GUI thread is idle with the workspace on screen and the puzzle
named on the command line opened and drawn in the 3D view -- when the UI
answers input at once.

### Results (Windows)

Release build, Direct3D 11, PelikanBurr, Windows 11, RTX 3080 Ti laptop,
676 installed fonts; medians of 8 cold and 8 warm runs of each build,
interleaved (2026-10-10):

| Build | First paint, warm / cold | App ready, warm / cold |
| :--- | :--- | :--- |
| before (2026-10-09) | 1130 / 1236 ms | 1131 / 1236 ms |
| round 1: the window first, dialogs on demand, fonts warmed on a thread | 555 / 700 ms | 892 / 966 ms |
| round 2: the device made early, one font family (no fallback scan), the puzzle opened after the first frame, dialog files loaded on demand | **349 / 486 ms** | **624 / 917 ms** |
| check after the first cut's final pass (2026-10-13; 5 warm runs, not interleaved, so a sanity check rather than a comparison) | 309 ms (275–433) / — | 515 ms (447–684) / — |
| standalone (static) build, PR 140's head (2026-10-27; 15 interleaved runs, times from process creation) | 285 / 302 ms | 471 / 562 ms |
| the same after P2 and P3 (Shapes card actions, the Drawing colour footer) | 287 / 304 ms | 481 / 572 ms (+10 ms, ~2 %; first paint unchanged. Not traced; most likely the colour footer and the two context menus the workspace now makes) |
| P4 (the voxel editor), against P3's build, same method, the same afternoon; another program kept the machine ~30 % busy, so both are slower than the rows above | 302 / 333 ms (P3: 314 / 331) | 533 / 646 ms (P3: 510 / 612; +23 / +34 ms, ~5 %. First paint unchanged: the editor card -- tool strip, Mirror and Span, planes, layer strip, the 2D grid, Grid size -- is made with the workspace, after the first frame) |

Memory at that point, release build with PelikanBurr open and idle: 116–118 MB
working set, ~310 MB committed (much of it the Direct3D driver's), the same
in the Flat and STL voxel styles.

Where the time goes now (warm, ms from `main()`; process start ~25 ms before):

| Step | ms | Thread |
| :--- | ---: | :--- |
| `QGuiApplication` | ~70 | GUI |
| `App` (controllers, settings) | ~2 | GUI |
| `Main.qml` and its types (the shell only) | ~35 | GUI |
| Qt's first native window (`QWindow::create`) | ~150 | GUI |
| `show()`, the device handed over | ~20 | GUI |
| first frame (the outline) | ~20 | render |
| **first paint** | **~330** | |
| the puzzle opened, the workspace made | ~100-150 | GUI |
| the 3D view's mesh built (queued after the workspace) | ~50 | GUI |
| **app ready** | **~530-630** | |

Cold starts are slower mostly in their first frames: Direct3D compiles the
shaders the pipeline cache holds on later starts (P2.7 covers ours in CI
builds; Qt Quick's own come as the Qt build packaged them).

### What was done, and why

1. **The window first, the workspace after the first frame** (`Main.qml`,
   round 1). The window comes up with the workspace's outline -- menu
   strip, rail, cards and status bar in the theme's colours, no text -- and
   `startContent()` makes the workspace and the menu bar once that frame is
   on screen (`frameSwapped`; a 1 s timer for a window never drawn).
   Messages (a puzzle's comment, an unfinished search) wait for the
   workspace too. QML tests wait for `win.contentReady`.
2. **Dialogs made when first opened** (round 1), and **their files loaded
   only then** (round 2): each is a `Loader { source: "X.qml" }` opened
   through `showDialog()`; `modalOpen` reads through the loaders. Loading
   `Main.qml` went from ~50 to ~35 ms; each dialog's first open costs
   ~5-10 ms. `BtDialog` parents itself to the window's overlay, so its size
   follows the window wherever it was made.
3. **The window in the theme before its first frame** (`WindowBackground`
   in `main.cpp`, Windows). Qt's window classes have no background brush:
   until the first frame (~0.2-0.3 s) the window was white, a flash in the
   dark theme. The erase is answered in the Qt Quick window's own colour.
4. **No font fallback scan** (`App`, Windows; round 2). Qt's fallback list
   for a font on Windows is every installed family, each read under one
   lock: 0.3-0.8 s, at every start (Qt keeps no cache of it between runs).
   It is built at the first text when the font names fallback families (the
   design tokens' stack did) or when a character is missing from the font
   (the voxel editor's 🔒, a tooltip's ▸). The app font is now one family,
   Segoe UI; the UI's own text uses only characters it has (the padlock is
   drawn; the gate above keeps it so). The list is built only if a name in
   another script needs it -- once, then. Another font would not shorten
   the list, nor would bundling one. (Round 1 had built the list on a
   thread instead: it overlapped the window's creation but still held the
   GUI thread's first text.)
5. **The graphics device made at once** (`EarlyGraphicsDevice`,
   [earlydevice.h](../src/qtgui/earlydevice.h), Windows; round 2). Qt
   Quick made the Direct3D 11 device on its render thread once the window
   was shown, the GUI thread waiting (0.2-0.3 s; `blockedForSync` in the
   render-loop log). It is now made at the start of `main()` on a thread of
   its own, as Qt would make it (`QT_D3D_ADAPTER_INDEX`, else the first
   adapter), and handed over with `QQuickGraphicsDevice::fromDeviceAndContext`;
   Qt logs "Using imported device". It applies only where Qt would use
   Direct3D 11 itself; a lost device sends the window back to one of Qt's
   own. `BURRTOOLS_EARLY_DEVICE=0` turns it off.
6. **The puzzle opened after the first frame** (round 2):
   `DocumentController::loadStartupFiles`, called by `startContent()` just
   before the workspace is made, so the workspace is made with it.
   `--command` and `--screenshot` wait for it (`startupFilesLoaded`).
7. **A start-up trace** (`StartupTrace` in `main.cpp`): the steps above,
   with app ready detected as the event loop's first idle moment after the
   puzzle's frame.

### Rules that keep start-up fast

- Nothing before the first frame that the first frame does not need. New
  work goes after it (`startContent()`), into a dialog's own file, or is
  made when first used.
- A new dialog: its own QML file, a `Loader { source: … }` in `Main.qml`,
  opened with `showDialog()`; add it to `modalOpen` if it is modal.
- The outline (`Main.qml`, `id: outline`) has no text and no images.
- UI text: only characters the app font has. Icons, not emoji or symbol
  characters (`TestTheme::uiTextNeedsNoFallbackFont` fails otherwise).
- The app font stays one family on Windows.
- Measure before and after (above), interleaved, on the real display.

### Tried and dropped (measured)

| Idea | Result |
| :--- | :--- |
| Warming the font fallback list on a thread (round 1) | −80 ms on its own; the scan still holds Qt's font lock, which the first text waits for. Replaced by not scanning (4). |
| `QFont::NoFontMerging` for the app font | Not faster: Qt Quick Controls take their font from the style, not from `setFont`, and still scan; and every character Segoe UI lacks (CJK names, emoji) would be a box. |
| Opening every font face in parallel through DirectWrite | Slower (first paint +70 ms); Qt's pass gained nothing. |
| Preloading the first window's DLLs on a thread | No change to `QWindow::create`. |
| A throwaway Win32 window on another thread | Windows' own first-window cost (~60 ms) is already paid in `QGuiApplication`; no change. |
| An early DXGI factory | 13 ms; not the first window's cost. |
| Windows platform options (`darkmode=0`, `nowmpointer`, `dpiawareness=1`) | No change. |
| Creating the device early and throwing it away (driver warm-up only) | −20 ms; keeping it (5) is what pays. |
| Another graphics API | D3D11 first frame 1510-1722 ms; OpenGL 1860-2011, D3D12 1839-2115, Vulkan 2013-2115 (before round 1) -- D3D11 stays. |

### Open

- **Qt's first native window: ~150 ms** on the GUI thread (a plain Win32
  window: ~60 ms; the Quick window after a plain one: ~10 ms). It loads a
  signature check's crypto DLLs and the shell's `twinapi.appcore` and
  `dataexchange`; finding the call needs a sampling profiler (Windows
  Performance Recorder, an administrator's).
- **The mesh after the workspace (~50 ms of app ready):** building meshes
  off the GUI thread (P3) would overlap the two.
- `QGuiApplication` (~70 ms) and the time before `main()` (~25 ms; DLL
  loading) are Qt's; the standalone (static) build loads fewer DLLs --
  not measured.

## Windows-only, and the plan for macOS and Linux

Items 1, 2, 6 and 7 above are shared QML and C++ and apply on every
platform; nobody has measured macOS or Linux start-up yet. The rest is
Windows-only:

| Windows-only | Why Windows-only | macOS | Linux |
| :--- | :--- | :--- | :--- |
| 5. The device made early | Direct3D 11 code | Metal: `MTLCreateSystemDefaultDevice` and a command queue on a thread, handed over with `QQuickGraphicsDevice::fromDeviceAndCommandQueue`. Metal devices are usually quick to make; measure first. | Qt Quick's default there is OpenGL: a context made on another thread must be moved to the render thread (`QOpenGLContext::moveToThread`, `fromOpenGLContext`) -- fragile. Vulkan (`BURRTOOLS_RHI=vulkan`): the instance (loading the drivers) and the device on a thread, `fromDeviceObjects`, the instance set on the window. |
| 4. One font family, no fallback scan | The all-families scan is the Windows (DirectWrite) font database's | Core Text's fallback list is the system's cascade list, not every font: probably cheap. The stack (system font, then Segoe UI, Inter, … that are not installed) may still cost lookups -- count them. | Fontconfig sorts the fonts for each family and script (`FcFontSort`), from its disk cache: likely tens of ms, more with many fonts; the stack's missing families each ask. |
| 3. Window colour before the first frame | `WM_ERASEBKGND` | The window shows its system background (follows the light/dark appearance Qt is told) until the first Metal frame: a near match. Setting `NSWindow.backgroundColor` to the theme's (Objective-C++) would make it exact. | X11: no background pixel is set, so the window may show black or stale pixels until the first frame (compositor-dependent); `XCB_CW_BACK_PIXEL` would set the theme's. Wayland: a window appears only with its first frame -- nothing to do. |
| The trace's "process created" | `GetProcessTimes` | `sysctl(KERN_PROC_PID)` start time | `/proc/self/stat` start time against `/proc/uptime` |
| The no-fallback gate | Checks Segoe UI | Check against the app font as Qt resolves it on each platform (`QRawFont::fromFont(QGuiApplication::font())`), not a named font. | Same; CI's fonts differ from users', so the gate would check the CI image's font. |
| P2.7 precompiled shaders | DXBC is Direct3D's | Metal compiles MSL when pipelines are made; the pipeline cache covers later starts. Whether this Qt's `qsb` can store a compiled Metal library is to be checked. | SPIR-V is compiled already; OpenGL drivers keep their own shader caches. Nothing to do. |
| Qt's first-window cost | Found on Windows | Unmeasured | Unmeasured |

**Plan**

1. **Measure (both platforms).** Add the trace's "process created" marker
   for macOS and Linux; make `scripts/profile-qt.sh … startup` report
   first paint and app ready from the trace (medians, interleaved) instead
   of wall time; run it in the Qt profile workflow on the macOS and Linux
   runners, with Qt's render-loop, RHI and font logs. CI runners are
   virtual machines without real GPUs, so also take one run on a real Mac
   and a real Linux desktop (X11 and Wayland). Read: `blockedForSync` at the
   first frame (the device), the number and cost of `fallbacksForFamily`
   calls (fonts), and what the window shows before its first frame.
2. **Cheap, where measured worth it** (more than ~20 ms, or a visible
   flash): the no-fallback gate against each platform's resolved app font;
   one font family where the fallback lookups cost; the X11 background
   pixel; `NSWindow.backgroundColor`.
3. **The early device, where measured worth it** (the first frame's
   `blockedForSync` over ~50 ms): Metal first (the simplest: no threading
   rule stands in the way), then Vulkan; OpenGL only if its numbers demand
   it.

Each step behind its own switch, measured before and after as above.

## Rendering and interaction backlog

From a structural, performance and memory review of the first cut of the Qt
GUI (PR #140, issue #139). It read the render path (`scenerenderer.cpp`,
`voxelviewport.cpp`), frame construction (`scenecontroller.cpp`,
`viewportcontroller.cpp`), mesh building (`uicore/scenemesh.cpp`), the
controllers' signal wiring and the QML. **It was a code reading, not a
profiled run**: sizes and timings in the open items are worked out from the
code, estimates until measured. The layering is sound -- toolkit-free logic
in `src/uicore`, Qt adapters in `src/qtgui`, an immutable mesh shared with
the render thread, RAII-owned QRhi resources -- so every item is local;
none needs a redesign.

### Done in P1 (commit `956841cc`)

| Item | What changed |
| :--- | :--- |
| One mesh per change | `ViewportController` looks the shape up at once and builds its mesh once per burst of signals (`scheduleMesh`); an edit used to build it two or three times. |
| Shapes list keeps its rows | `ShapesModel::refresh` inserts or removes rows at the end and updates the rest in place; voxel counts are cached per row; `countChanged` only when the count changes. |
| 4× MSAA default, a setting | Settings ▸ 3D view ▸ Anti-aliasing (Off/2×/4×/8×). 8× on the RGBA16F scene target was ~410 MB at 2025×1875 device px. |
| Targets grow in steps | Scene targets in 64 px steps, kept while the view fits and uses half of them; the composite pass reads the view's corner. The offscreen renderer keeps one render pass layout across sizes. |
| Settings saves | Debounced 500 ms, flushed on quit; written to `<file>.tmp` and renamed over the file. |

Tests guard each: one rebuild and no model reset per edit and undo
(`TestShapesAndStatus::anEditKeepsTheRowsAndBuildsTheSceneOnce`), target
sizes and corner rendering on D3D11/OpenGL/Vulkan
(`TestRender::theTargetsOutgrowTheViewInSteps`), the setting
(`antialiasingIsFourTimesByDefault`, `test_antialiasingIsASegmentedChoice`),
atomic and debounced saves.

### P2.1 Re-sort translucent triangles only when the view turns — partly done

*Done:* `btui::DepthSorter` ([depthsort.h](../src/uicore/depthsort.h))
keeps its storage and the renderer sorts only when the view's rotation
changes (`btui::sameRotation`); a frame allocates nothing per triangle
(`TestRender::framesDoNotAllocatePerTriangle`).

*Open:* a cheaper sort for small turns -- sort the previous order again
(insertion sort is near-linear when the view turned a little), or per voxel
cell (six times fewer keys) where the cell is the unit that cannot
interpenetrate. A 20³ variable core is ~80k triangles, an estimated 4-6 ms
per sort. Verify with the depth-sort benchmark (80k) and the translucency
render tests (`innerVariableVoxelsShowThroughTheOuterOnes`).

### P2.2 Build only the visible faces — done 2026-12-27

`addFlatVoxels` ([scenemesh.cpp](../src/uicore/scenemesh.cpp)) finds the
exposed faces from the cells' states first (a bit mask per voxel), so a
buried voxel costs no geometry, and takes the vertices' room once. The
edges already drawn are kept in a flat hash instead of a `std::set`.

`btui::MeshPool` ([scenemesh.h](../src/uicore/scenemesh.h)) hands out the
memory of a mesh nobody holds any more, for the two meshes made again every
frame: an eased move or the player (`SolverController::composeScene`) and a
stroke (`ViewportController::buildMesh`), in the Flat, Edges and Classic
styles. Fresh memory cost more than writing the vertices. The renderer keeps
its vertex buffer while the new mesh fits.

Measured on Windows (debug build with -O2, one machine; `test_burrtools
"[bench]"`, `test/bench_ui.cpp`):

| | before | after |
| :--- | ---: | ---: |
| Flat mesh, 20³ solid | 3.2–3.6 ms | 1.3–2.0 ms |
| Flat mesh, 50³ solid | 47–49 ms | 17–18 ms |
| Flat mesh, 16³ chequerboard | 6.8–7.3 ms | 4.7–5.0 ms |
| Classic mesh, 16³ chequerboard | 10–11 ms | 5.9–6.1 ms |
| Solver scene, one frame of a move, Flat | 0.34 ms | 0.04 ms |
| the same, Classic | 2.1 ms | 0.28 ms |
| stroke to frame, 16³ half full, Classic (`theViewIsReadyInTimeAfterAStrokeSegment`) | 9.6–9.9 ms | 2.3–2.9 ms |

The builder's output is the same: 5 grids × 7 fillings × 4 styles gave the
same vertices, in the same order, before and after.

### P2.3 Animation in step with the display

- **Where:** `SceneController`, [scenecontroller.cpp](../src/qtgui/scenecontroller.cpp) (`m_timer`, 16 ms).
- **Problem:** a coarse 16 ms `QTimer` drives camera animation. Windows'
  coarse timers fire on its ~15.6 ms tick, so animation judders at 60 Hz and
  cannot exceed ~60 fps on 120/144 Hz displays.
- **Approach:** advance the animation from the window's frame
  (`QQuickWindow::afterAnimating`, or `QQuickItem::update()` from the item
  while animating, reading the elapsed time); at the least `Qt::PreciseTimer`.
- **Verify:** the camera's existing animation tests (they call `tick(dt)`).

### P2.4 No string-keyed settings reads per frame — done

`SceneController::readSettings` keeps lighting, the voxel style (an enum)
and the anti-aliasing samples in members, refreshed on
`SettingsController::changed`; `ViewportController` keeps the four Display
options (`m_display`), refreshed with them and set by its own setters.
`frame()` and `wantedSamples()` read only members (they ran while the render
thread waited in `synchronize()`). Gate:
`TestViewportController::aFrameReadsNoSettings` (no allocation while
building a frame with nothing but the mesh to draw; each string-keyed read
allocated a `std::string` -- counted on Linux and macOS, where the test's
`operator new` also serves the standard library's strings; MinGW's shared
libstdc++ allocates them inside its DLL, past the count).

### P2.5 Type the QML — done

Bindings left to the JavaScript engine (Qt 6.11) **1936 → 398** (408 after
the start-up work's `Loader` reads, which qmlcachegen cannot type):

| Step | Total |
| :--- | ---: |
| before | 1936 |
| qmlcachegen sees the module's C++ types (the import tree, below) | 1527 |
| every `Q_PROPERTY` in `src/qtgui` `FINAL` (168; "can be shadowed") | 745 |
| `qreal` properties declared `double` (the qmltypes' "qreal" is no type to qmlcachegen), and `pragma ComponentBehavior: Bound` in the 13 files whose delegates use the file's ids | 466 |
| typed function parameters and returns; `ImageExportController`, `StlExportController`, `ShapeStatusModel` and the validators typed; constant arrays `list<var>` | 398 |

The import tree: `qml_module(cachegen: false)`, then
`scripts/qml_import_tree.py` lays out `import/BurrTools/Ui/` (the module's
qmldir with its components pointed at the sources, and the registrar's
.qmltypes), and our own `qmlcachegen -I import` targets compile each file
and the cache loader ([src/qtgui/qml/meson.build](../src/qtgui/qml/meson.build)).
The tree changes with the C++ types only, so a QML edit recompiles that
file alone (~8 s). `qtgui_qml_aot` and `just qml-aot` pass the same
`--import`. (Before, meson's `qt.qml_module` wrote the qmldir and
.qmltypes flat in the build directory and qmlcachegen warned "Failed to
import BurrTools.Ui".)

One behaviour change compiling exposed: a binding that read a property
only for its dependency (`{ root.stl.revision; return … }`) lost the
dependency once compiled -- the bare read is dropped. It now uses the value
(`revision >= 0 ? … : …`), as `CommandMenu.qml` already did.

What is left is mostly by design: field reads on JavaScript objects and
maps (`modelData` of the menus, Settings rows and shortcut tables, built in
C++ as `QVariantMap`s), `App.settings[row.prop]` in the Settings rows,
calls into JavaScript built-ins, and Qt's own non-`FINAL` members
(`Loader`). Measured effect: the density switch −33 % (median, 2.5 →
1.67 ms); the theme switch and dialog creation within noise; the stripped
executable +1.3 MB (5.8 → 7.0 MB).

### P2.6 Image export off the GUI thread

- **Where:** `ImageExportController::writePages`, [imageexportcontroller.cpp](../src/qtgui/imageexportcontroller.cpp).
- **Problem:** all pages are composed and PNG-encoded in one go on the GUI
  thread, every picture held until then; a large multi-page export freezes
  the window.
- **Approach:** compose and encode each page with `QtConcurrent::run` as soon
  as its pictures are drawn; release pictures once placed.
- **Verify:** `TestImageExport` (pages, cancel, unwritable place).

### P2.7 Precompiled Direct3D shaders — done

*Measured first* (`QRhi::statistics().totalPipelineCreationTime` of our
pipelines, no pipeline cache, PelikanBurr drawn flat then Classic, three
runs):

| Backend | Pipeline creation |
| :--- | :--- |
| D3D11, WARP | 47–51 ms |
| D3D11, RTX 3080 Ti | 39–55 ms |
| Vulkan, RTX 3080 Ti | 11 ms first run, ~1 ms once the driver cached them |
| OpenGL, RTX 3080 Ti | 24 ms first run, ~0 ms once the driver cached them |

On Direct3D the GPU makes no difference: it is the HLSL compiler on the CPU,
about 50 ms of every start without a pipeline cache (the first, or after an
update). `-Ddxbc` (a feature, auto): on Windows the build looks for the
Windows SDK's `fxc` (on the PATH, else the newest SDK under
`Windows Kits/10/bin`) and runs `qsb -c`, storing DXBC instead of HLSL;
without it, HLSL source as before (`meson setup` prints which). The Windows
Qt CI job builds with `-Ddxbc=enabled`, so its build has DXBC and its D3D11
(WARP) render tests draw with it. Gate:
`TestRender::theShadersCarryEveryGraphicsApi` (DXBC exactly when the build
says so). Qt Quick's own shaders stay as the Qt build packaged them.

### The frame budget: what can still miss a frame

At 60 Hz a frame has 16.7 ms, at 144 Hz 6.9 ms. After P2.2 the usual sizes
fit with room; these do not, or not on a slow machine. In the order they are
worth doing:

| | What misses | Today | Way out |
| :--- | :--- | ---: | :--- |
| 1 | A shape's mesh, built on the GUI thread | 10–13 ms at 50³, growing with the shape | Build it on a worker and keep showing the last one (P3, "Meshes built off the GUI thread"). The only way that bounds the frame for any size; the picture is then a frame or two behind the stroke for large shapes. |
| 2 | The same, for a stroke | all of the shape for one cell | Rebuild only the layers (or 8³ blocks) the stroke touched. Makes a stroke's cost independent of the shape, on any thread. |
| 3 | Sorting translucent triangles while the view turns | 5.35 ms at 80k triangles | P2.1's cheaper sort. |
| 4 | Laying out the Movements tree's rows | 70–100 ms at 20,000 rows, paced to every 150 ms or more | Insert the new rows instead of making the list again. |
| 5 | Animation steps off the display's beat | a 16 ms timer | P2.3. Not slow, but uneven. |
| 6 | Uploading the vertices | 64 B each | Indexed, smaller vertices (P3), and for the Solver a transform per piece on the GPU: a moved piece then uploads a matrix, not its vertices. |

No 1 is what a promise of "never" needs: every other item lowers the cost,
only that one takes it off the frame.

### P3 — later

| Item | Where | Problem | Approach |
| :--- | :--- | :--- | :--- |
| Indexed, smaller vertices | `uicore/scenemesh`, `scenerenderer` | Plain triangles at 64 B per vertex: ~384 B per square face. | An index buffer (−26 %); `Half`/`UNormByte` formats for normal, cell and edge (64 → ~40 B). |
| Meshes built off the GUI thread | `ViewportController::buildMesh` | Large shapes block the window while building; at start-up the mesh follows the workspace (~50 ms of app ready). | `QtConcurrent` with the revision as the result's key; the view keeps the last mesh meanwhile. |
| Finer change signals | `SettingsController`, `Theme` | One `changed` for 15+ settings and the whole theme: every binding re-evaluates on any change. | A signal per property (or per group: view, theme, general). |
| A command model | `CommandMenu.qml`, `CommandController` | Every menu item's enabled/checked binds to one global revision: any change re-evaluates ~80 bindings. | A `QAbstractListModel` of commands (or one QObject per command) with its own change signals. |
| Camera by composition | `SceneController`, `ViewportController`, `ImageExportController` | Inheritance to share a camera; vector export lives in the viewport controller. | A camera/gesture object both hold; export in its own controller. |
| No hidden singletons | 17 `App::instance()` / `Theme::instance()` | Hidden dependencies; tests share state. | Pass them in at construction. |
| Settings keys in one place | `viewportcontroller.cpp` and others | `"view.display.axes"` etc. scattered as strings. | One header of keys (or typed accessors on `SettingsController`). |
| Undo memory | `puzzleHistory_c` | Each edit stores a copy of the edited shape: 500 steps on a 100³ shape ≈ 500 MB worst case. | Say so in the Undo depth setting; store run-length diffs for large shapes. |
| Small cleanups | `SceneRenderer::release` (raw `delete`), per-frame `std::vector<LineVertex>` | Style; an allocation per frame. | `d = std::make_unique<Impl>()`; keep the line buffer as a member. |
| The view cube's own signal | `ViewCubeItem`, `SceneController::frameChanged` | One signal for both: the CPU-painted cube repaints on every pan and zoom step (0.3–1 ms plus a texture upload), and a cube hover re-renders the whole multisampled scene. | A `cubeChanged` beside `frameChanged`, or the cube skipping `update()` while its orientation, projection, hover and theme are unchanged. |
| Theme colours without strings | `Theme::col()` / `dens()` | Each read builds a `QString` key: ~8 allocations per frame (inside `synchronize()`) and ~11 per cube paint, which the frame-allocation test cannot see (it counts `operator new`, Qt allocates with `malloc`). | Colours in an enum-indexed array refreshed on `changed`; count `malloc` in the test too. |
| Image export: smaller pictures, meshes once | `ImageExportController::drawPicture` | Each picture is drawn 3× as wide as high, supersampled, and kept whole: A4 at 300 dpi with 3× supersampling is a 31572 × 10524 canvas (~1.3 GB, more with its copies), and the largest page sizes cannot be allocated at all. Every piece's mesh is built again for every picture, in both the measuring and the drawing pass. | Size the canvas from the measured content; downsample each tile as it is read back; refuse sizes past a budget up front; cache a mesh per piece for the export. |
| ~~Pick mesh per edit~~ (done 2026-10-28) | `ViewportController::buildMesh`, `btui::buildPickMesh` | P5 rebuilt the pick mesh with every mesh, through the library's flat mesh: ~170 ms per stroke segment on a 16³ half-full shape, against AC-C08-08's 16 ms. | Made when a pick needs it, from the cells' faces (~2 ms; spheres keep the flat mesh); the 3D hover picked once a frame. `TestEditor::theViewIsReadyInTimeAfterAStrokeSegment` holds both under 16 ms. |
| ~~The Classic look per edit~~ (done 2026-12-26) | `btui::buildShapeMesh`, `Builder::addClassicVoxels` | Classic became the default look, and its mesh came from the library's half-edge drawing mesh: ~170 ms per stroke segment on a 16³ half-full shape, 25-40 times the flat look. | The same faces straight from the voxels, a cube's worked out once (~7 ms; spheres keep the library's mesh). A Catch2 test compares them with the library's, face for face. |
| STL style: cache the mesh | `ViewportController::buildMesh` | The STL look (the library's chamfer mesher) is rebuilt on every selection change; switching between two shapes rebuilds both every time, and each editing stroke (P4) would rebuild it. | A small cache keyed by shape and revision, or the off-thread build above. |

## The Puzzle workspace (third cut), reviewed 2026-11-15

**Method.** The screen was locked, and a locked Windows session does not
compose the window: Qt stops getting update requests, and "workspace on
screen" came 2.6-40 s after the first frame in both builds, at ~0.8 s of
CPU. So nothing here is an on-screen time; take those by hand as "Timing
start-up by hand" says. Measured instead: release builds with Qt's
DLLs (the static build has no offscreen platform), `QT_QPA_PLATFORM=offscreen`,
the second cut (`d09cc299`) against the third, interleaved, medians of 12.
"Stress" is SolidSixPieceBurrs with its shapes four times over (104
shapes, 6 problems, 8 colours, no comment). Frame work is Qt's
`qt.scenegraph.time.renderloop` polish + sync + render (the software
renderer, so CPU only; the 3D view does not draw offscreen).

**Start-up.** The third cut made every Puzzle card with the workspace,
though the app always opens in Entities: first paint +20 ms (PelikanBurr)
and +43 ms (Stress) offscreen, where the workspace is made inside the
first frame's swap; on screen that cost lands between first paint and app
ready instead. Fixed; now within 1-5 ms of the second cut:

| Median, ms | 2nd cut | 3rd cut before | 3rd cut after |
| :--- | ---: | ---: | ---: |
| PelikanBurr: first paint / app ready | 270 / 331 | 295 / 362 | 275 / 335 |
| Stress: first paint / app ready | 262 / 332 | 309 / 379 | 266 / 333 |

**What was done.**

- Puzzle's cards are made on its first showing, then kept. (Since
  superseded: they are made in the background, below.)
- Only the view of the pieces that shows is made (tiles or table): the
  hidden table had built its rows -- two fields, a switch and a group
  picker with its popup each -- and every edit updated both views. "All
  pieces" makes its chips only while open. (Since superseded: both views
  and the shut library are made in the background, and kept up a row at a
  time.)
- The Result list makes its rows (a picture each) when it first opens.
- `IconButton` and `LibraryChip` make their tooltip popup on the first
  hover or keyboard focus. Per 200 icon buttons: 18 → 7 ms; per 100 piece
  tiles 43 → 28 ms, library chips 33 → 24 ms. (`GlyphButton`,
  `RailButton` and `ToolbarButton` still make theirs at once: few of them.)
- `DashedFrame` repaints only while shown. A `Canvas` asked to repaint
  paints hidden too, and the Puzzle scene has a hidden frame on every
  object, all resized at each frame of a zoom, a pan or a sliding card.
  Stress, a zoom's animation: frame work 70 → 35 ms, worst frame 13 → 5
  ms; a card collapsing 51 → 36 ms.

**Interactions after the fixes** (Stress; the call, then the frame work
that shows it): select a problem or a piece, ± a piece, a rule, undo: 0-5
ms each. Puzzle ↔ Entities: 3-8 ms + 8-14 ms. Chips ↔ Table: ~9 ms (the view
is made now). The first switch to Puzzle: 55 ms + 20 ms, most of it the 104
library chips (0.24 ms each); PelikanBurr 22 ms + 5 ms.

**The 3D scene.** `buildPuzzleScene` runs again on each piece selected
and each entry into Puzzle: 1-2 ms on the examples (`bench_ui`, "the
Puzzle scene of an example"), 43 ms on the synthetic worst case (100
copies of a 16³ checkerboard, near `maxSceneVertices`). Left as it is; a
mesh cache per shape, or per-object transforms, would be the next step if
large puzzles show it.

**Open.** On-screen first paint, app ready and GPU frame times of the
third cut, by hand on an unlocked display, against the table above.

### Work left for later (`App.builds`), 2026-11-15

What the user has not asked to see is not made at start-up, nor all at
once later: `BuildQueue` (`src/qtgui/buildqueue.h`) runs it a step at a
time on the GUI thread, 30 ms apart, starting a second after the first
frame with the workspace (`Main.qml`, `startAfter(1000)`).

- **The Puzzle cards** are `BuildJob`s: first `PuzzleController::prepare()`, App's own first job (the
  lists follow the puzzle only while Puzzle shows, so the cards would
  otherwise be made empty), then the left card, then the right, each an
  asynchronous `Loader` that Qt Quick's incubator makes a few ms per frame;
  the queue waits for one to finish before the next. Shown first, a card
  is made at once (`needed`: the Loader turns synchronous and finishes).
- **Long lists** go through `BatchedRows`, a proxy that hands its view the
  rows a batch at a time, each step sized to about 6 ms. A list on screen
  gets its first 32 rows at once and the rest as urgent steps (not held by
  the start delay); a hidden one -- the shut library, the view of the
  pieces not chosen (from Puzzle's first showing on) -- waits its turn.
  Once whole, it keeps up with its source: a piece added or taken away
  reaches the view as that row's insert or remove, as `RowsModel` now
  matches the pieces' and the library's rows by shape (`setKeyed`), so a
  piece added in the middle makes one tile and one table row instead of
  changing every row after it. Many rows at once (a new puzzle) come in
  batches again. The problem list is a `ListView` capped at 140 dp: it
  makes only the rows in sight, so it needs none of this.

Measured as above (release, offscreen, medians of 10, against the second
cut interleaved). The trace (`BURRTOOLS_STARTUP_TRACE`) now also reports
the work left for later, and the longest the event loop was kept from
input meanwhile (a 4 ms precise timer's lateness):

| Median, ms | PelikanBurr | Stress |
| :--- | ---: | ---: |
| first paint, 2nd cut / now | 310 / 324 | 291 / 300 |
| app ready, 2nd cut / now | 373 / 388 | 367 / 370 |
| work left for later done (from process start) | 1431 | 1751 |
| its steps | 5 | 15 |
| the longest step (max of 10 runs) | 3.6 (4.0) | 7.3 (7.9) |
| the longest input waited meanwhile (max) | 5.2 (7.2) | 7.5 (9.0) |

(Start-up moved by run-to-run noise only: the runs before these had head
ahead of the second cut by 5-15 ms.) The first showings, call + frame
work (one run each; Stress twice, the same within 2 ms):

| | nothing made before | made in the background |
| :--- | ---: | ---: |
| PelikanBurr, first switch to Puzzle | 24 + 15 | 4 + 11 |
| Stress, first switch to Puzzle | 38 + 17 | 10 + 21 |
| Stress, first tiles → table | 0 + 12 | 0 + 2 |
| Stress, switched while the queue is at work | 33 + 16 | |

Made in the background, Stress's first frame of Puzzle draws all 104
library chips (21 ms of frame work, against 17 for the 32 the cold switch
shows first); no frame of the background work itself is visible.

**Ahead-of-time compilation.** The new QML adds 35 bindings left to the
engine on the local Qt 6.12 (1859 → 1894), all of them writes of a `bool`
to a module type's property (`active`, `shown`, `needed`): 6.12's
qmltyperegistrar lists `bool`, `int` and the rest as opaque types in this
module's qmltypes already at HEAD, so no such write compiles there. CI's
6.11 count decides; see `test/qtgui/qml_aot_baseline.json`.

## The Solver workspace and large files (fourth cut), 2026-11-16

**Method.** A 6×8 domino tiling solved with every solution kept: 42,873
solutions with their disassemblies, 24 MB on disk, 578 MB of XML. Release
build (`build-reldyn`), Qt Quick Test probes on the offscreen platform
(on screen nothing is measured here: see the third cut's note on a locked
session), a 4 ms timer's worst lateness as "input waited"; the library
alone with small benchmarks. The machine's timings drift by up to a second
between runs, so each figure is a range or a median of three.

| What | Before | After | How |
| :--- | :--- | :--- | :--- |
| Sorted solve, the list sorted by moves | 573 s legacy, 662 s Qt | 8.7 s, 9.4 s | a new solution's place found by halving (`solvethread`); moved to `feat/staged-loading` on 2026-12-07 |
| The Solver list during that solve | 104 full reads, 2.2 s, input up to 110 ms | about 34 reads of the new ones, 0.2 s, about 50 ms | `btui::SolutionList`; 5 Hz, 2 Hz above 2,000; none while hidden |
| Loading the file (library) | 10.5–11.3 s, 1,361 MB | 4.8–5.5 s, 1,208 MB | the XML parser a buffer at a time; `state_c` one block; dropped on 2026-12-07 for #233 (pugixml) and #232, both merged since |
| Opening it in the Qt GUI | 13.4–14.6 s, all on the GUI thread | the puzzle at 0.8 s, every solution by about 3.5 s, input up to about 60 ms | opened on a thread (≥ 1 MiB), staged (> 5 MiB of solutions), parsed on the worker threads; moved to `feat/staged-loading` on 2026-12-07 |
| Start-up with it | workspace and puzzle at 1.0 s | workspace at 0.34 s, puzzle at 0.8 s, input up to 10 ms | the definitions read off the GUI thread; moved to `feat/staged-loading` on 2026-12-07 |
| Manage ▸ Analyse all | 19.9 s, input up to 402 ms | 8.2 s, up to 32 ms | results by assembly number; only the analysed rows re-read |

**What bounds them now.** Opening: decompressing the file once to find
every problem's definition (about 0.7 s of the 0.8 s; zlib, one thread),
then the parse of the solutions, which stops gaining past two threads
because one thread decompresses and cuts them. Analysing: the
disassembler, on its one thread.

**Tried and dropped.** Moving sort clicks and the first fill of the list
off the GUI thread (D): 25–45 ms after the list became incremental, not
worth a worker. Making the piece chips lazily (F): 24 chips cost nothing.

**Open.** Showing the shapes before the problems are read (the shapes are
the file's first bytes; the problems come after each other's solutions)
would put the Entities workspace on screen with its pieces at once, at the
cost of replacing the document twice in the first second.

## History: start-up, measured 2026-10-08

Before any start-up work, the dev build, `burrtools-qt PelikanBurr.xmpuzzle
--screenshot` (which waits a fixed 1.5 s before quitting), wall time:

| Build | Cold (fresh settings, no pipeline cache) | Warm |
| :--- | :--- | :--- |
| before P1 (`3494281b`) | 7848\*, 5461\*, 2510, 3877, 2513 ms | 2544, 3791, 2535, 3864, 2503 ms |
| after P1 (`956841cc`) | 3873, 2516, 3858, 2549, 3885 ms | 3814, 2493, 3850, 2517, 3762 ms |

\* the first runs of a binary Windows had not seen: Microsoft Defender
scanning new content and Qt's DLLs coming from a cold disk cache. Every
rebuild of the dev build pays it once; so does a downloaded build, once.
The ~1.3 s that alternated between runs was later traced (2026-10-09) to
the font fallback scan, `Main.qml`'s creation and the device -- the
start-up section above.
