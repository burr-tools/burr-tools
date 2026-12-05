# Hand-rolled Code vs. Libraries — Analysis

**Date:** 2026-12-05
**Status:** Analysis only (no code changed)
**Scope:** `src/` excluding `src/lua/` and `subprojects/`. Complements
`2026-09-17-std-container-replacements.md`, which covered std-container swaps.

## Summary

The codebase is already mostly modern C++20 and the solver's bespoke parts
(DLX/SIMD exact cover, task pools, thread budget, deterministic disassembly
ordering, exact-integer rotation geometry) are deliberately specialised —
no library offers resumable, splittable, spec-modelled equivalents. The real
opportunities fall into three buckets:

1. **Use what is already linked** — FLTK 1.4's `Fl_Table`/`Fl_Tile`,
   Manifold's `Triangulate` and `la` math, `btui::SettingsStore`,
   `std::format`/`std::from_chars`/`std::chrono::steady_clock`.
2. **One small new header-only dependency** — `ankerl::unordered_dense`
   (MIT) for the disassembler's hot hash sets and the movement cache.
3. **Bugs found along the way** — several are real, cheap, and independent of
   any library decision. Items marked ✔ were confirmed by reading the source
   during this analysis; none were reproduced at runtime.

No performance number below is measured; each perf item needs a `just bench`
A/B on a release build before landing.

## Tier 1 — High value, low effort

| # | Area | Replace with | Effort | Benefit |
|---|---|---|---|---|
| 1 | `src/gui/Fl_Table.{h,cpp}` — 2002 copy of Greg Ercolano's widget, compiled (`meson.build:191`), same include guard `_FL_TABLE_H` as upstream, second `class Fl_Table` alongside libfltk's (latent ODR violation) ✔ | `<FL/Fl_Table.H>` from FLTK 1.4.5 | S | −1,700 lines, ODR hazard gone. Only user: `groupseditor.cpp:36`. Test cell editing by hand. |
| 2 | Three polygon triangulators: `src/lib/triangulate.h` (305 lines, used by `cubemesh.cpp`), `earClip` + hole bridging in `src/halfedge/modifiers.cpp:607-990`; `minkmesh.cpp:642` already uses `manifold::Triangulate` ✔ | `manifold::Triangulate` (already linked) | S–M | ~600 fewer lines, one robust triangulator. **See M1.1**: the whole `mergeCoplanarFaces` pass can go, not just its triangulator. STL bytes/golden outputs change; it throws on bad input (wrap as minkmesh does). |
| 3 | Disassembler visited sets `nodeHash`/`countingNodeHash` = `std::unordered_set<node*>` (`disassemblerhashes.h:48,95`) ✔ — per-insert allocation, `clear()` every BFS front | `ankerl::unordered_dense::set` (or `boost::unordered_flat_set`) | S–M | Estimated 10–30 % of disassembly time on deep puzzles; `values()` is insertion-ordered so `countingNodeHash`'s separate `order` vector disappears. Determinism preserved (iteration order only used for freeing). |
| 4 | Movement cache hash `moHashValue` (`movementcache.cpp:29-43`) ✔ — linear combination whose multipliers have zero low bits (`0x10101010` contributes nothing below bit 4) feeding `h & mask` linear probing → structured clusters | Add a finaliser (rapidhash/murmur mix or Fibonacci top-bits), or move the table to `unordered_dense::map` | S | Hot path (`getMoValue` is O(n²) per node). Measure mean probe length before/after. |
| 5 | Legacy settings: `src/gui/configuration.cpp` runs `~/.burrtools.rc` through the full Lua interpreter (only non-`src/lua` user of `luaclass.h`); non-atomic `fopen("w")` save; path in `char n[200]` | `btui::SettingsStore` (already linked, already parses this file, atomic tmp+rename save) | S–M | Config stops being executable code; ~20 vendored Lua C files can leave the build (your call — CLAUDE.md forbids *editing* `src/lua/`, not unlinking it). |
| 6 | `src/lib/burrgrower.{h,cpp}` — compiled (`meson.build:96`), referenced by nothing ✔; only `rand()` user in the tree | Delete | S | Dead code. Also: `#if 0` x86 inline asm in `assembler_0.cpp`, unused `bt_assert_line`. |

## Tier 2 — Bug fixes best done with std facilities

| # | Problem | Fix | Effort |
|---|---|---|---|
| 7 | **Stack overflow** in `PieceSelector::getText` / `PiecesList::getText` (`BlockList.cpp:333-343`, `:390-425`) ✔: `start += snprintf(text+start, 200-start, …)` — `snprintf` returns the *would-be* length, so a ≥195-byte shape name (loadable from a `.xmpuzzle`) makes `200-start` wrap to a huge `size_t`. ~150 similar `snprintf`-into-`char[]` sites in `src/gui`. | `std::string` + `std::format` | S (these two) / M (sweep) |
| 8 | **gzstream badbit trap** (documented in `gzstream.cpp:186-193`): constructing `ogzstream` with a name loses the badbit from a failed open. Qt/uicore callers work around it with `rdbuf()->is_open()`, but FLTK `cb_Save` (`mainwindow.cpp:1979-1990`) and `puzzle_c::save` (`puzzle.cpp:283-291`) still test `if (ostr)`/`out.good()` ✔ → saving to an unwritable path reports success and calls `markSaved()`. | Set badbit in the `igzstream`/`ogzstream` constructor bodies; propagate `sync()` failure from `close()`; bump the 303-byte buffer to ~64 KiB. Keep gzstream itself. | S |
| 9 | **CLI crash**: `burrTxt -o`/`-a` (`burrTxt.cpp:375-399`) and `burrTxt2 -b` read `args[i+1]` unchecked ✔ → `strcmp(NULL)` when last; `-o abc` silently = 0; unknown options become the filename. | Minimal: bounds + `std::from_chars` checks (as `-t` already does). CLI11 only if reproducing every legacy quirk is acceptable (see `llm_docs/compatibility.md`). | S |
| 10 | **ASCII STL is locale-dependent and low-precision**: `fprintf("%9.4e")` (`stl.cpp:121-127`) ✔ — under a `de_DE` Qt session on Linux it writes `1,0000e+00`; only ~5 significant digits. Binary path writes an `unsigned long` count as raw bytes (little-endian only) and puts the file name in the header (`solid…` names misdetected as ASCII). | `std::format`/`std::to_chars` (`{:.7e}`), explicit LE `uint32_t`, fixed header text | S |
| 11 | **`Face::normal()`** (`src/halfedge/face.cpp:29-63`) ✔ uses only the first three vertices → NaN for collinear leading vertices (merged faces keep them), flipped for a reflex first corner; release builds pass NaN to the renderers. | Newell normal (one already exists in `cubemesh.cpp` `loopNormal`) | S |
| 12 | **XML parser**: `parseInt` hex branch tests `s[i] >= 0` instead of `'0'` and skips rather than stops on bad chars (`xml.cpp:272-301`) ✔; numeric char refs pushed as one truncated byte (`&#x20AC;` → garbage, not UTF-8); writer doesn't reject XML-1.0-illegal control chars. | `std::from_chars(…, 16)`, UTF-8 encode code points. Short-term fix only — **see G1**: replacing the parser with pugixml behind an adapter is the recommended path. | S |
| 13 | `atoi`/`stoi`/`strtol` on file attributes and saved search state (`problem.cpp`, `puzzle.cpp`, `voxel.cpp`, `disassembly.cpp`, `assembler_0.cpp:3265-3299` with dead `if (s2)` checks and locale-sensitive `strtod`) — garbage → 0, negatives wrap into `unsigned`. | One shared `std::from_chars` helper returning `std::optional`, range-checked. Confirm what released versions wrote before rejecting anything (`problem.cpp:241` notes legacy wrote −5 as 4294967291). | S–M |
| 14 | Solve time via `time(0)` (`solvethread.cpp:214,231,513`) ✔ and FLTK main loop gated on `time(0)-start` — wall-clock jumps give negative/huge times. | `std::chrono::steady_clock`; `Fl::add_timeout`/`repeat_timeout` | S |
| 15 | **Qt update check** (`qtgui/updatecontroller.cpp:131-145`) ✔ detaches a `std::thread` running `httpGet`; Qt `main` just returns from `exec()`, with none of the FLTK side's `_Exit` guard (`gui/main.cpp:60-71`) → teardown race with libcurl/OpenSSL if the user quits mid-check. | `QNetworkAccessManager` (no thread) or `QtConcurrent::run` + `QFutureWatcher`; at minimum share the FLTK exit guard. | S |
| 16 | Windows home dir (`src/tools/homedir.cpp:42-77`): deprecated `Shell Folders` key via ANSI API, leaks the key on failure, no NUL guarantee, falls back to `"\"`. Narrow `char*` paths through gzstream/STL/PNG garble non-ACP filenames. | `SHGetKnownFolderPath(FOLDERID_Documents)` → `std::filesystem::path`; `gzopen_w`/`_wfopen` | S–M |

## Tier 3 — Worth doing when already in the area

| # | Area | Replace with | Effort | Notes |
|---|---|---|---|---|
| 17 | Manual `incRefCount`/`decRefCount` + `delete` on `disassemblerNode_c` (~12 sites; recent fixes #229, #222 are this bug class; source comment anticipates smart pointers) | ~30-line non-atomic intrusive handle (`boost::intrusive_ptr` pattern, no Boost) | M | Correctness. Optionally co-allocate the `int16_t[4n]` payload with the node (halves allocations). |
| 18 | Vector/quaternion types ×4: `halfedge/vector3.*` (727 lines; `operator==` uses 1e-9 tolerance but `operator<` is exact, so `std::map` welding disagrees with equality), `cubeMesh::vec3`, `float[3]` helpers in `arcball.cpp`/`viewcube.cpp`, `uicore/vecmath` | `manifold::la` in `src/lib`+`src/halfedge` (no new dep); glm if uicore should not link Manifold | M | Fold the 3 quaternion/slerp copies; store arcball state as a quaternion (`arcBall_c::clack` compounds 3×3 float multiplies with no re-orthonormalisation → drift). |
| 19 | `src/gui/LFl_Tile.*` — FLTK 1.1 `Fl_Tile` copy plus min sizes; unchecked `dynamic_cast` deref | Stock FLTK 1.4 `Fl_Tile::size_range()` | M | Interacts with `layouter_c::resize`. |
| 20 | Rotation pair cache: 64 mutex shards chosen by `hash % 64` from a multiplicative hash (low bits = low bits of key) | Shard by high bits; or `boost::concurrent_flat_map` | S | Only with rotation moves enabled. |
| 21 | `bitfield_c` hex `operator=` writes one word past `field[]` when `bits` is a multiple of 64 (`bitfield.h:139-142`) ✔ — latent, today's N=240 never hits it | Fix the bound (prior design doc chose to keep the class over `std::bitset`) | S | |
| 22 | Small structural tidies: `node_to_row_idx` `unordered_map` → dense `vector` (`simd_*_cover.h`); disasm-pool reorder `std::map`+`std::set` → 64-slot ring (`disassemblerpool.h:187,192`); `hashPieces` `h*31+x` stand-in for vector equality (`movementanalysator.cpp:41-56`) → just compare a copy | std containers | S each | The pool's `cv_producer` is notified without `queue_mutex` while `hasSpace()` is checked under it — looks benign (later merges re-notify) but worth confirming `spec/DisasmPool.tla` models it. |
| 23 | `mimalloc` as global allocator | wrap / `DYLD_INSERT_LIBRARIES` trial first | S | Measure after #3/#17; exclude from ASan/TSan jobs. |

## Granular pass — utilities and self-contained mechanisms

A second, finer-grained sweep for small hand-rolled pieces that duplicate
something already linked, the C++20 std library, or a popular small library.
✔ again marks claims confirmed by reading the source during this analysis.

### G1. XML parser → pugixml behind an adapter (revises #12 above)

The earlier "keep it" verdict assumed ~345 call sites would need rewriting.
They don't: callers use only ~10 methods of `xmlParser_c` (`require`, `next`,
`nextTag`, `getName`, `getText`, `getAttributeValue`, `skipSubTree`,
`exception`, plus `getAttributeCount`/`getAttributeName` once at
`puzzle.cpp:412`), all forward-only pull style. A ~200–300-line cursor over a
pugixml tree with the same class name and signatures leaves call sites
untouched.

Further defects in the hand-rolled parser beyond those in #12:

- `skipSubTree` (`xml.cpp:1168-1183`) has no `END_DOCUMENT` exit ✔ — a
  truncated file (`<a><b><c>`) loops forever, hanging the app.
- `srcBuf` is `vector<char>` read into `int` (`xml.cpp:908`) ✔: byte `0xFF`
  becomes −1 = EOF and silently truncates the load; name-char tests behave
  differently on signed-char (x86, macOS) vs unsigned-char (aarch64 Linux).
- `push()` does `isWspace &= c <= ' '` (`xml.cpp:677`) ✔ — with signed
  chars, all-non-ASCII text is classified as whitespace and `nextTag` drops it.
- A UTF-8 BOM is rejected; `encoding=` is ignored; DOCTYPE internal-subset
  entities ignored; attribute normalisation only handles `\n`; `&#0;`
  truncates strings; unterminated and multiple roots are accepted.
- The shipped `examples/Prisgon.xmpuzzle` is **not valid UTF-8** ✔ (Latin-1
  `0xF6` at byte 13633, no encoding declaration). Any strict parser
  (expat, libxml2) would reject a file we ship.

Sizes: the largest shipped example is 160 KB of XML; all 30 repo files total
570 KB. A synthetic 47 MB file (94k solutions) parses at ~157 MB/s today, so
speed is not the motivation — correctness is. pugixml's DOM would cost ~2.2×
the XML size transiently, fine except for pathological 500 MB+ saves.

| Option | Verdict |
|---|---|
| **pugixml** (MIT, WrapDB, 1 .cpp) behind an `xmlParser_c` adapter | **Recommended.** ≥1 GB/s, lenient on bad bytes, `encoding_latin1` reparse fallback for files like Prisgon, correct CDATA/entities/BOM. Load = decompress gzip into a buffer → `load_buffer_inplace`. Error line/column from `offset_debug()`. |
| expat (MIT, WrapDB) via an event-queue adapter fed from `gzread` | Fallback if huge-file memory matters. Strict UTF-8 → needs forced ISO-8859-1 retry. |
| libxml2 `xmlTextReader` | Reject: heavy for the mingw cross-build, strict UTF-8, shaky maintenance. |
| tinyxml2 / RapidXML | Reject: no advantage over pugixml / unmaintained. |
| Writer side | **Keep the ~200-line hand writer** (pugixml can only write via a DOM, doubling save memory and changing formatting). Fix it to reject/replace C0 controls and invalid UTF-8. |

Migration (M, ~2–4 days): (1) golden corpus — every `examples/*.xmpuzzle`,
test fixtures, files saved by v0.7.0/0.7.1/0.8.0 via `git show <tag>:`, an
older Latin-1 file; load → save → hash; plus a malformed corpus (truncated,
BOM, `0xFF`, junk) that must throw, not hang. (2) pugixml wrap + adapter.
(3) Oracle: writer unchanged, so load→save must stay byte-identical across the
corpus; also diff old vs new event streams. (4) Port/retire the 49 parser
tests in `test/test_xml.cpp`; delete ~1,000 lines of wsdlpull-derived code.
Deliberate behaviour changes: truncated/multi-root files are rejected; error
message wording and positions change.

### G2. Already linked or shipped — use it

| # | Hand-rolled | Use instead | Effort | Notes |
|---|---|---|---|---|
| G2.1 | 51 XPM icons (39 `*_Monochrome_*`, 12 `TB_Disabled_*`, ~204 KB source) referenced only by `Images.cpp/.h` ✔ | Delete | S | Optionally generate the 27 used `Transform_Disabled_*` with `Fl_Image::inactive()` (changes their look). |
| G2.2 | libpng writer with `setjmp` + `fopen` in `image_c::saveToPNG` (`src/gui/image.cpp:122-186`) | `fl_write_png()` (`fltk_images`/`fltk_png` already linked) | S | ~60 lines; opens via `fl_fopen`, so non-ASCII Windows names work. `scaleDown` (`:239-286`) divides un-premultiplied colour by summed alpha — overflows for partial alpha (latent; glReadPixels gives 0/255 today). |
| G2.3 | `liveMenuIndex` menu-by-callback search (`mainwindow.cpp:1825`, ~2845) ✔ | `Fl_Menu_::find_index(Fl_Callback*)` | S | Same −1-on-miss contract. |
| G2.4 | `gluPerspective`/`gluPickMatrix` re-implemented (`voxelframe.cpp:2132-2147`) though GLU is linked | GLU, or better uicore's CPU `btui::pick` | S–M | Check macOS GLU deprecation under `build-werror`. |
| G2.5 | FLTK view cube (`src/gui/viewcube.cpp`, 1,352 lines) duplicates `btui::ViewCube` hit-test/snap/face-aligned logic | Keep only GL drawing; adapt 3×3 ↔ `Quat` | M–L | Only if the FLTK GUI lives on. |
| G2.6 | sRGB transfer + Oklab matrices duplicated: `uicore/shapecolours.cpp:151-180` vs `okhsl.cpp:61-94`; sRGB→linear again in `palette.cpp:187`, `qtgui/scenerenderer.cpp:151` | Hoist `okhsl.cpp`'s helpers into a uicore header | S | May move muted colours by 1/255; keep the chroma loop to protect gallery snapshots. |
| G2.7 | `ButtonGroup_c`, `LToggleButton_c` re-implement radio/toggle semantics | `FL_RADIO_BUTTON` / `FL_TOGGLE_BUTTON` types | S | Legacy GUI. |
| G2.8 | Roller + `Fl_Int_Input` pairs synced by `snprintf`/`atoi` (`tooltabs.cpp:75-510`) | `Fl_Spinner` / `Fl_Value_Input` | S–M | Changes the roller feel. |
| G2.9 | Status window: one `LFl_Box` per cell in an `LFl_Scroll` with `Fl::wait(0)` per cell (`statuswindow.cpp` ~170-360) | FLTK 1.4 `Fl_Table` with `draw_cell` (after #1) | M | Thousands of widgets on large puzzles. |
| G2.10 | PDF content streams written uncompressed (`uicore/vectorexport.cpp:277-352`) | zlib `compress()` + `/Filter /FlateDecode` | S | ~10 lines, typically 3–5× smaller. Keep the writers (Qt would leak into uicore; no PS/EPS/PGF). |
| G2.11 | Python `Shape` bulk access voxel-by-voxel | pybind11 buffer protocol / `py::array_t` | S–M | Optional; see G4.1 for the bounds bug. |
| G2.12 | Qt command line parsed by hand (`qtgui/main.cpp:355-362, 441-457`); no `--`, so files starting with `-` can't be opened | `QCommandLineParser` for the second pass | S | `--help`/`--self-check` must stay before `QGuiApplication` (Windows console). |
| G2.13 | `platform.cpp:49-52` `baseName` | `fl_filename_name` | S | |

### G3. C++ std library — small mechanical swaps

| # | Hand-rolled | Use instead | Effort |
|---|---|---|---|
| G3.1 | Three integer tokenizers for XML text content: `assembly.cpp:50-145` (~95-line char state machine), `disassembly.cpp:40-105` (`getNumbers`), `disassembly.cpp:773-792` (silently skips non-digits, doubled space → phantom `0`, `int` overflow UB) | One `std::from_chars` loop helper keeping the `x` token and existing exception texts; golden load tests first | M, ~120 lines |
| G3.2 | `placement_c` hand-written copy ctors, `=`, `==`, lexicographic `<` (`assembly.h:58-103`); bubble sort in `assembly.cpp:176-214` | `= default` + `auto operator<=>(…) const = default`; `std::sort` | S, ~55 lines |
| G3.3 | `reinterpret_cast<triple_s*>` over `vector<int>` to sort triples (`assembler.cpp:183-190`) ✔ — strict-aliasing UB | `std::vector<std::array<int,3>>` + `std::ranges::sort` | S |
| G3.4 | `polyhedron_iterators.h` (173 lines): six iterator classes over `vector<T*>`; postfix `++` returns `void`, 4/6 lack traits so `std::ranges` rejects them | `std::span<Face* const> faces() const` etc. | M (57 call sites, mechanical) |
| G3.5 | Function-like macros `up(x)`/`down(x)` in `assembler_0.h:70-73` ✔ (leak into every includer; 63 uses); `symmetries.h:68-79` macros; local `MIN`/`MAX` in `voxel_0.cpp` | inline accessor functions, `constexpr`, `std::minmax` | S |
| G3.6 | `movesText2` builds "14.2.1" into `char[256]` trusting `snprintf`'s would-be length (`disassembly.cpp:654-684, 866-907`); same pattern in `cubemesh.cpp`, `rotationtables.cpp`, `bitfield.h`. Dead, harmful `#define snprintf _snprintf` in `assembler_0/1.cpp` | `std::string` accumulator + `std::format`; delete the macro | S |
| G3.7 | Own `basename()` on Windows/Apple/Emscripten (`stl.cpp:46-71`); partial STL file left behind on exception | `std::filesystem::path::filename()`; tmp-file + rename as `SettingsStore` does | S |
| G3.8 | Save As: overwrite check on `f`, then `.xmpuzzle` appended (`mainwindow.cpp:2125-2160`) ✔ — `foo` silently overwrites an existing `foo.xmpuzzle` where the dialog doesn't add the extension; case-sensitive suffix test; local `fileExists` via `fopen("r")` (`:123-132`) shadows `src/tools/fileexists.cpp`. `imageexport.cpp:263-268` builds paths in `char[1000]` | `std::filesystem::path` `extension()`/`replace_extension`, test existence on the final name (as `stlexportdialog.cpp:247-258` does) | S |
| G3.9 | Private-undeclared copy/assign idiom in 8 classes (`solvethread.h:470`, `assembly.h:145,347`, `stl.h:131`, `disassembler_a.h:134`, `disassemblernode.h:371`, `grouping.h:120`, `symmetries.h:181`) | `= delete` | S |
| G3.10 | `clumpify` duplicated with its own FNV-1a + `memcmp` dedup (`assembler_0.cpp:265-350`, `assembler_1.cpp:820-910`) | One shared helper | M, ~60 lines |
| G3.11 | Floor division twice: `tools/intdiv.h` (with a 35-line `#if 0` CPython copy) and `uicore/gridcells.cpp:38` | One `constexpr` helper; delete the `#if 0` | S |
| G3.12 | `bitfield_c` `memcpy` copy ctor and `==` loops; 723 hex strings parsed at startup | `= default`; `constexpr` hex ctor → constant-initialised tables | S |
| G3.13 | `voxel_2_mesh.cpp` sphere math on loose `float x,y,z` triples; `normalize(float*,float*,float*)` (`:348-355`) has no zero-length guard | Fold into #18's single vector type | M |
| G3.14 | `updatecheck.cpp:30-98` `component()` / `compareVersions` | `std::from_chars`; `std::tie(...) <=> ...` | S (low value) |
| G3.15 | `minkmesh.cpp:493-512` partial-pivot Gaussian elimination for r ≤ 3 | `manifold::la::inverse` | S (cosmetic) |

### G4. Ownership — raw owning pointers where `unique_ptr` fits

| # | Where | Fix | Effort |
|---|---|---|---|
| G4.1 | **Bug:** Python `Shape.get/set/get_state/set_state/get_color/set_color` pass coordinates straight to `voxel_c::get/set` (`src/python/py_shape.cpp:49-79`) ✔, whose only bounds check is `bt_assert` in `getIndex` (`voxel.h:286`) — compiled out under NDEBUG, so `shape.set(999,0,0,1)` writes out of bounds in release builds. `fill()` leaves `skipRecalcBoundingBox(true)` set on exception | Check against `getX/Y/Z()` and throw `std::out_of_range` (→ `IndexError`, as `py_problem.cpp` already does); scope guard in `fill` | S |
| G4.2 | `Polyhedron` owns `vector<Face*>/<HalfEdge*>/<Vertex*>`, deletes in dtor, no copy ops declared → implicit copy = double free. Factories return owning raw pointers: `gridType_c::getVoxel` ×4 (~159 call sites, 18 hand-wrapped), `getMesh`, `getDrawingMesh`, `cubePolyhedron`, `minkMesh::polyhedron`, `mergeCoplanarFaces` (leak on throw) | `vector<unique_ptr<T>>` with copy `= delete`; return `unique_ptr` | M (mechanical) |
| G4.3 | `disassembler_a` returns raw `separation_c*` with manual `if (left) delete left;` (`disassembler_a.cpp:80-205, 250-275`), although `separation_c` already owns children via `unique_ptr` | Return `unique_ptr<separation_c>`; delete the raw-pointer ctor | S–M |

### G5. Other bugs found during the granular pass

| # | Bug | Fix | Effort |
|---|---|---|---|
| G5.1 | `burrTxt2` `checkInput` returns `select(...)` as `bool` (`burrTxt2.cpp:85-104`) ✔ — −1 (error) reads as "user asked to stop". On Windows, Winsock `select` on stdin without `WSAStartup` always fails, so the solver likely aborts after the first poll (not run on Windows). EINTR does the same on POSIX | `return select(...) > 0`; Windows: `WaitForSingleObject(GetStdHandle(STD_INPUT_HANDLE), 1000)` | S |
| G5.2 | `bench/bench_solve.py:108-109` ✔ divides `ru_maxrss` by 1024 assuming KB; macOS reports bytes → "MB" figures are KB on the dev platform, and `compare_snapshots` medians inherit it. The ~60-line fork/dup2/execvp/selectors loop could be `subprocess.Popen` + `communicate(timeout=)` + `os.wait4` | Branch on `sys.platform` | S |
| G5.3 | Selection-buffer pick: `GLuint sbuffer[500]` (`voxelframe.cpp:2580`) ✔ — overflow on large assemblies makes `glRenderMode` return −1 and the pick fails silently | Larger buffer + treat `hits < 0` as overflow; or `btui::pick` (G2.4) | S |
| G5.4 | Crash-rescue save to `"__rescue.xmpuzzle"` in the working directory (`src/gui/main.cpp:153`) ✔ — a Finder-launched macOS app runs in `/`, so it fails, and the gzstream badbit issue (#8) hides that | Write under the `homedir` / `Fl_Preferences::get_userdata_path` folder and report the path | S |
| G5.5 | `KeyboardCues::accessKeyText` returns rich text without escaping (`qtgui/keyboardcues.cpp:60-74`) — a label with `&&` or `<` renders wrong (latent; none today) | `QString::toHtmlEscaped()` before inserting `<u>` | S |
| G5.6 | User-visible English built in uicore with `std::to_string` and hand plurals (`uicore/shapeops.cpp:371-440`) — untranslatable | Return kind + count; format in qtgui with `tr("%n voxel(s)", nullptr, n)` | S–M (only if translation is planned) |
| G5.7 | `tabs_*/generator*.cpp`: 7 `main()` programs, 3,073 lines, built by nothing — nobody knows if they still compile | `run_target`/just recipe, or move out of `src/lib` | S |

### Checked and fine as is (granular pass)

Enum↔string tables (`rotationModeName`, `Vocabulary` — custom words rule out
magic_enum); `envvars.h`, `cliargs.h`; `SolutionIterator`'s bounded blocking
queue (std has none; already `jthread`/`stop_token`); `<bit>` use;
union-find, ray-parity and Möller–Trumbore in the mesh code; `RowsModel`/
`BatchedRows` (diffing and time-budgeted batching `QStandardItemModel`
lacks); `NativeDialogs` (Windows `TaskDialog`); `Theme::parseColor`
(`QColor::fromString` lacks CSS `rgba()`); `PipelineCache` (`QSaveFile`);
Qt image export (`QImage`); `Stepper.qml` (live commit, Esc revert and
undo-aware repeat `SpinBox` lacks); `xcursor` (libXcursor would add a Linux
runtime dep); `BlockList` flow layout; `xmlDouble` (`to_chars`).

## Manifold pass — adopting Manifold to delete bespoke mesh code

A third sweep, focused on Manifold 3.5.2 (already linked into lib, both GUIs
and the tests; `meson.build:355-373`, `CROSS_SECTION=OFF`, `PAR=OFF`).
Timings come from subagent scratch benchmarks linked against existing
release builds of `master` (where these files are identical to this branch,
or differ only by `M_PI` → `std::numbers::pi`), single-threaded on Apple
Silicon, one run each — indicative, not `just bench` results. ✔ marks claims
I confirmed in the source.

### What the API actually offers with this build

- Available with `CROSS_SECTION=OFF` (all in `manifold.h`) ✔: booleans,
  `BatchBoolean`, `Compose`/`Decompose`, `Hull`, `MinkowskiSum`/
  `MinkowskiDifference`, `SplitByPlane`/`TrimByPlane`, `Extrude`/`Revolve`
  (take plain `Polygons`), `Slice`/`Project`, `LevelSet`, `Simplify`,
  `SetTolerance`, `Volume`, `SurfaceArea`, `Genus`, `MinGap`, `RayCast`,
  `Status`, `CalculateNormals`, `MeshGL(64)::Merge`, and `faceID` (filled
  with coplanar IDs when not supplied). Only the 2D `CrossSection` class is
  missing — and it can be enabled *without* Clipper2 via
  `MANIFOLD_CROSS_SECTION_BACKEND=boolean2`.
- `Manifold(MeshGL)` accepts bodies touching along an edge or at a corner
  (it pairs and splits 4-half-edge edges; `impl.cpp:373-470`,
  `edge_op.cpp:108-118,325`). Measured: two cubes touching along an edge or a
  corner give `Status()==NoError`, 2 components. This removes the main
  objection to using Manifold on the STL path.
- `manifold::la` is header-only and templated, so `la::vec<float,3>`,
  `qmul`/`qrot`/`qslerp`, `rotation_quat`, `perspective_matrix`,
  `lookat_matrix`, `inverse` all work in float. No orthographic matrix.
  Quaternions are `(x,y,z,w)`. `manifold::Box` is double-only and its
  `Transform` is valid for axis-aligned transforms only.
- No public BVH/closest-point query (`collider.h` is internal).
- `libburr_uicore` does **not** list `manifold_dep` (`meson.build:438-456`);
  using `la` there means adding it. Every binary that links uicore already
  links Manifold, so the cost is compile time (`linalg.h` is 2,454 lines),
  not link weight, and it stays toolkit-free.

### M1. STL export path (highest value)

| # | Bespoke | Manifold replacement | Deletes | Effort | Notes |
|---|---|---|---|---|---|
| M1.1 | `mergeCoplanarFaces` and all its helpers (`modifiers.cpp:603-1090`: `point2D_s`, `triArea2`, `samePoint`, `pointInTriangle`, `segmentsCross`, `earClip`, `copyFace`, `mergeGroup`), called at `stl.cpp:179` ✔ | `Manifold(MeshGL).Simplify()` before writing | ~490 lines + tests `test_modifiers.cpp:174-366` | S–M | **Supersedes #2's modifiers half** — the whole pass goes, not just its triangulator. Measured at bevel 0/offset 0: 2×2×8 notched stick 144 → 100 triangles (merge) vs **28** (`Simplify`); 5×5×5 shape 516 → 468 vs 420. `Simplify` also drops collinear edge vertices the merge keeps. Speed ≈ equal or better (5×5×5: merge 1.8 ms vs 1.2 + 0.4 ms). STL bytes change (Morton order; deterministic with `PAR=OFF`). `test_stl.cpp:554`'s claim that the merge "changes nothing" holds only at non-zero bevel/offset. |
| M1.2 | **Bug:** sphere STL with offset > 0 and connected spheres can have open seams: `finalize()` reports ~48 unmatched half-edges, `closeSurface` adds hole faces, and `writeTriangles` skips hole faces (`stl.cpp:82`) ✔ → a non-watertight STL ships with no warning. Seen at offsets 0.1 and 1 (0.5 and 2 fine). Likely cause: `outTriangle` (`voxel_2_mesh.cpp:306-346`) rounds absolute coordinates to 1/256, so two spheres compute the same neck vertex differently. Not reproduced by me; measured by a subagent on a `master` build | Validate with `Manifold(MeshGL).Status()` and throw `stlException_c` on failure (or `numHoles() > 0` today) | — | S | `MeshGL::Merge` does not repair it. No test covers offset > 0 with >1 sphere. Root fix: compute rim points from the touch-plane midpoint, or M3.3. |
| M1.3 | `closeSurface` patching (`polyhedron.cpp:371-465`) prints to `cerr` on every call; `finalize`'s odd-count branch is `bt_assert(0)`, leaving unpaired edges in release | Keep both for the view (it needs geometric twins); on the STL path, `Status()` is the validity check | — | S | |
| M1.4 | `src/halfedge/volume.cpp` (114 lines): float summation using `Face::normal()` (NaN per #11) | `Manifold::Volume()` via one shared ~25-line `Polyhedron → MeshGL` helper (also needed by M1.1) | ~114 lines | S | Callers: `gui/stlexportsolution.cpp:242,255`, `qtgui/stlexportcontroller.cpp:261`. An open mesh then has no volume — correct, but the preview needs a message for it. |
| M1.5 | STL facet normals from `Face::normal` + NaN guard (`stl.cpp:~84-86`) | Per-triangle normal from `MeshGL` positions in double | ~10 lines | S | Removes the export path's dependence on #11. |
| M1.6 | Assembled-solution export | **Keep concatenation** — a union would fuse the pieces | — | — | Cheap test: `(a ^ b).Volume() == 0` / `MinGap > 0` between placed pieces when offset > 0. FLTK preview can skip `finalize()` (`stlexportsolution.cpp:238-245`). |
| M1.7 | `scalePolyhedron` (`modifiers.cpp:586-601`) | `Manifold::Scale` | ~15 lines | S | Only if `getMesh` returns a Manifold. Low value. |
| M1.8 | `stl_0.cpp:45,56`: `static std::string why` that `stlException_c` points into ✔ — a second export overwrites the first message; not thread-safe | Store the message in the exception (not a Manifold item) | — | S | |

### M2. minkmesh (non-cube grids' chamfered meshes)

`minkmesh` builds the exact body by cancelling shared faces (`exactBody`),
then runs 2–5 erode/dilate steps, each a hand-written Minkowski sweep (one
hull per convex face piece → `BatchBoolean` → rebuild onto the planes).

| # | Bespoke | Manifold replacement | Deletes | Effort | Notes |
|---|---|---|---|---|---|
| M2.1 | `contract()` (`minkmesh.cpp:350-405`) | Nothing — already redundant: every step result goes through `.Simplify(1e-5)` (`:828`) ✔, which collapses above the 2e-6 weld threshold | ~55 lines | S | Exact input body at `:846` has nothing to contract. |
| M2.2 | Plane finding/assignment + union-find grouping (`fit()` `:425-475`, `:520-543`) | `m.SetTolerance(1e-6).GetMeshGL64().faceID` (coplanar flood-fill, `impl.cpp:214-270`, exported at `impl.h:587`) | ~75 lines | S–M | No "nearest own normal" rule for slivers. **Keep** vertex snapping (`:476-518`, contains G3.15), loop walk/re-triangulation (`:544-673`), `flipFlat` — Manifold never projects vertices onto planes. |
| M2.3 | The hand-written Minkowski sweep: `bitPoints` (`:231-245`), `convexPieces` (`:277-331`), `boundaryTube` (`:744-767`), `folded` (`:774-815`), step/retry (`:818-841`), probably also `extractFaces`/`flipFlat`/`rebuilt` (`:333-742`) | `m.MinkowskiDifference(Manifold::Hull(bitPts))` / `MinkowskiSum(...)` + `.Simplify(1e-6)` per step (`minkowski.cpp:27-200`) | ~200 certain, up to ~600 | M | Contradicts the source comment that the built-in is slow: without interior chamfers it measured 0.6–1.9× minkmesh's speed with volume ≤2e-5 relative and triangle count ±4 %; with the view's 5-step chamfer sequence, from 2.5× faster (tetra-octa 30 cells: 1,813 → 719 ms) to 1.4× slower at 6 cells. **Two mismatches must be resolved first:** tetra-octa 12 cells volume 1.44026 vs 1.43391 (0.44 %); rhombic 30 cells built-in genus −2 (extra shells). One of the two is wrong in each case. Gate on `test_minkmesh`'s sweep plus an old-vs-new volume corpus. |
| M2.4 | `exactBody` (`:38-105`) | `MeshGL64::Merge()` on an exterior-face soup (0.02–0.44 ms, valid on all test pieces) | ~45 lines | S | Low value: Merge promises nothing where cells touch only along an edge, which `exactBody` handles. Keep unless an edge-touching test passes. |

### M3. Sphere grid (`voxel_2_mesh.cpp`, 1,218 lines)

| # | Bespoke | Manifold replacement | Deletes | Effort | Notes |
|---|---|---|---|---|---|
| M3.1 | Export-side sphere tessellation, necks, fillets, hollow and connection holes (`shiftToConnectingHole`, `drawConnectingTriangle`, `drawConnectingHole` ~`:690-826`; hollow/hole branches of `makeSphere` ~`:960-1015`) | `Sphere(R-off, segs)` + `Cylinder` necks + `Revolve` of a fillet profile, `BatchBoolean(Add)`, minus `Sphere(inner)` and `Cylinder`/`Cube` holes | up to ~1,000 lines if the view also moves (M3.2) | L | Fixes M1.2's seams by construction and G3.13's zero-length `normalize`. Measured (no fillet): 6 spheres 18 ms / 14.6k faces today vs 10 ms / 4.1k triangles; 80 spheres 404 ms / 256k vs 432 ms / 72k. `test_spheremesh` checks volume and closedness, so it survives; its "recursion refines" case needs recursion → segment-count mapping. |
| M3.2 | The drawing mesh | Cache one ball per 12-bit neighbour mask (≤4,096) and translate per cell, no union; recover `_fb_index`/`_fb_face` via `AsOriginal()` + `MeshGL.runOriginalID` | (part of M3.1's total) | L | Manifold per edit is too slow for the view (80 spheres: 179 ms vs 51 ms today), hence the cache. |

### M4. Dead code and tests that Manifold makes checkable

| # | Bespoke | Manifold replacement | Deletes | Effort | Notes |
|---|---|---|---|---|---|
| M4.1 | `fillPolyhedronHoles` (`modifiers.cpp:30-584`, ~555 lines) — sole caller `voxel_c::getWireframeMesh` (`voxel.cpp:1120`) ✔, used only by FLTK `gridline` mode; two O(T) ray tests per probe (O(T²) on large containers). Exclusively-used helpers `eraseFaces`/`Polyhedron::erase`; already-dead `insertAdjacentFaces`, `linkVerticesToEdges`, `loadVertices` | `getFlatMesh()` + feature edges (`drawEdgeLines`, or `faceID` boundaries after `Simplify`) | ~600+ lines | M | FLTK gridline view changes look (lines instead of bevel bands). `seams.find(v)->second` (~`:568`) lacks an `end()` check. |
| M4.2 | `tabs_*/generator_mesh_*.cpp` (2,133 lines, unbuilt — cf. G5.7) | Delete; replace with a Catch2 test: a 2×2×2 block of cells via `BatchBoolean(Add)` has the block's volume (cells tile, no overlap), and each bevelled cell matches `Hull(cell)` trimmed by `TrimByPlane` | ~2,100 lines | S | Keep the generated `meshverts.inc` tables: unions of per-cell hulls are 10–40× slower than the table-driven flat/drawing meshes. |
| M4.3 | `cubetable*.h` (43 KB) whose generator is **not in the repository** ✔ (`cubetable.h:1-10`) | Keep the tables (cubemesh is 40–600× faster than any Manifold route); add an oracle test comparing `cubePolyhedron` volume with `MinkowskiSum` construction over random shapes | — | S | Makes unverifiable generated tables verifiable. |
| M4.4 | Test helpers `test/mesh_helpers.h:129-214` (`independentVolume`, `eulerCharacteristic`, `faceLoopsClose`) | `Manifold(MeshGL)` → `Status()==NoError`, `Volume()`, `Genus()` | ~60 lines | S | Stronger check (true manifoldness); test target already links Manifold. |
| M4.5 | `squareSignedDistance` (`rotationgeometry.cpp:124-191`) has no direct test | Test oracle: `Extrude(octagon)` + `Rotate`/`Translate`, compare `MinGap` with the positive branch | — | S | Production code stays (certified SAT, double precision). `MinGap` returns 0 on overlap, so it can't check penetration depth. |

### M5. Rendering-side math (`la`)

| # | Bespoke | Manifold replacement | Deletes | Effort | Notes |
|---|---|---|---|---|---|
| M5.1 | `uicore/vecmath` internals: `quatFromRows`, `Mat4::rotation`, `Mat4::perspective`, `operator*`, and ~50 lines of dot/cross/normalize/rotate/conjugate/slerp in `vecmath.h` | `la::rotation_quat(mat3)`, `la::qmat`, `la::perspective_matrix<float>`, `la::mul`, `qmul`/`qrot`/`qconj`/`qslerp` (deepens #18) | ~70–90 of 250 lines | S–M | Needs `manifold_dep` on `libburr_uicore`. Component order flips `(w,x,y,z)` → `(x,y,z,w)` across ~39 `Quat{…}`/`.w` sites — a missed one fails silently. `la::slerp` lacks the near-parallel lerp fallback. Add a `static_assert` on `mat<float,4,4>` layout for the uniform-buffer `memcpy` (`scenerenderer.cpp:141-149`). Keep `Mat4::orthographic`. |
| M5.2 | Method-2 shortest-arc drag (`uicore/camera.cpp:~170-178`) ✔ | `la::rotation_quat(v1, v2)` | ~12 lines | S | Same formula; for antiparallel vectors the current code returns a fixed 180° turn about z that doesn't map v1 to v2, `la` picks a correct perpendicular axis. Keep the arcball branch (deliberately reproduces legacy double-angle feel). |

### Where Manifold is a poor fit — keep

- **`cubemesh` + `cubetable*.h`**: 0.5–5.7 ms vs 21–3,629 ms for any Manifold route.
- **Table-driven drawing/flat meshes (`voxel_c::getMeshInternal`)**: 0.03–1 ms; Manifold unions are 10–40× slower.
- **Picking (`scenemesh.cpp:737-768`)**: `RayCast` is public, but it needs a closed valid Manifold; the pick mesh is open and non-manifold, each call builds a double-precision Impl, and `faceID` would need mapping back through MeshGL reordering. Brute force over a few thousand triangles is faster.
- **Normals for flat shading**: `CalculateNormals` gives smooth per-vertex normals; fix #11 instead.
- **`Polyhedron::finalize`'s angle-sorted 4+ half-edge pairing**: the view needs geometrically correct twins; Manifold pairs by triangle order.
- **`splitAtCells`/`splitAtCellWalls` (`scenemesh.cpp:343-529`)**: replaceable by intersecting with per-cell hulls, but N booleans per rebuild — poor value.
- **Bounding boxes / fit-to-view**: `manifold::Box` is double and axis-aligned only. Instead consolidate the six hand-rolled bounds → centre/radius copies (`assemblyscene.cpp:49-67,114-117`, `puzzlescene.cpp:59-60`, `vectorexport.cpp:409-410`, `qtgui/viewportcontroller.cpp:312-313`, `qtgui/pieceviewcontroller.cpp:97-98`) into `btui::Box` helpers.
- **Explode/overlap display, `millable`, `converter`, `gridtype`, `recalcBoundingBox`**: integer voxel logic.
- **`Smooth`, `LevelSet`, `Warp`**: bevels must stay planar; an SDF sphere union is slower than M3.1.

### Non-Manifold issues found during this pass

| # | Issue | Fix | Effort |
|---|---|---|---|
| M6.1 | **Perf:** the STL view style (prism, rhombic, tetra-octa, sphere) rebuilds synchronously on the GUI thread — `viewportcontroller.cpp:308`, `pieceviewcontroller.cpp:95`, `assemblyscene.cpp:113,172`. Measured 84 ms–3.5 s per piece (e.g. rhombic 80 cells: 3,511 ms) on every edit/selection | Cache by (voxel bytes, parameters), build off-thread, or use the no-interior-chamfer variant in the view | S–M |
| M6.2 | `voxel.cpp:1015-1037` ✔: a face with other than 3 or 4 corners hits `bt_assert(0)` and leaves `f` null; release builds then dereference it (`f->_flags`). Latent — all current tables have 3 or 4 | Throw instead of asserting | S |
| M6.3 | FLTK `drawShrinkTriangle`/`drawShrinkQuadrilateral` (`gui/voxelframe.cpp:161-322`, ~160 lines) duplicate uicore `shrinkCorner` (`scenemesh.cpp:53-68`) without its `r < SHRINK` clamp or degenerate-triangle guard → marker flips through the incentre on faces with inradius < 0.13; NaN on collinear faces | Share `shrinkCorner` via a small uicore header | S |
| M6.4 | Vector export sorts every primitive by centroid depth (`vectorexport.cpp:391-392`); legacy FLTK used `GL2PS_BSP_SORT`. Long thin STL-style triangles on concave pieces can draw in the wrong order (likely, not verified at runtime). `depthsort.h:33-34` calls centroid sort "exact", which overstates it | BSP split (port gl2ps's), or exact hidden-surface removal with `CrossSection` (`boolean2` backend). Adds code; deletes nothing | L |
| M6.5 | FLTK `updatePositionsOverlap` (`voxelframe.cpp:1967-2080`) loop bound `shapes.size()-2` is unsigned and wraps for < 2 entries (latent) | Signed / guarded bound | S |
| M6.6 | Dead code: `vertexList_c::verts` (`polyhedron.h:243,265-267`) filled but never read; `#ifdef OLD_NORMAL` block in `face.cpp` | Delete | S |

### Manifold pass — suggested order

1. **M1.2** (block non-watertight STL export) and **M6.1** (GUI-thread rebuilds) — user-visible.
2. **M1.1 + M1.4 + M1.5** together: one `Polyhedron → MeshGL` helper, then delete `mergeCoplanarFaces` and `volume.cpp`.
3. **M4.2, M4.3, M4.4** — tests replace ~2,100 lines of dead generators and make the generated tables checkable.
4. **M2.1, M2.2** — shrink minkmesh's plane recovery.
5. **M4.1** — delete `fillPolyhedronHoles` if the FLTK gridline look can change.
6. **M2.3** after resolving the two volume/genus mismatches; **M3.1** for sphere export.
7. **M5.1/M5.2** together with #18.

## Keep bespoke (replacement would be a loss)

- **DLX in `assembler_0/1`, SIMD and Huang exact-cover engines** — tied to
  saved-search-state remainder/donation formats and iteration accounting.
- **`AssemblyTaskPool`, `ThreadBudget`, `disassemblerPool_c`** — quiescence
  detection, depth-first front-push, `drain()` for resume, budget-token pairing,
  deterministic solution order; all TLA+-modelled (SPEC-POOL-1, SPEC-DIS-*).
  oneTBB / BS::thread_pool / moodycamel would lose these.
- **Rotation geometry, `rotationposespace`, `millable`** — exact integer math on
  doubled coordinates with a certified separating-axis test; floats/GJK would
  risk changing verdicts and solver reproducibility.
- **`Polyhedron` half-edge mesh** — deliberately supports non-manifold edges
  (bodies touching along an edge); OpenMesh/CGAL Surface_mesh reject those.
- **`cubemesh` + generated `cubetable*.h`** — exact, deterministic, fast.
- **`Layouter`** — content-derived min sizes that `Fl_Flex`/`Fl_Grid` lack; L
  effort for a GUI being superseded by Qt.
- **`uicore/puzzlehistory`, `SettingsStore`** — intentionally toolkit-free and
  shared by both GUIs; `QUndoStack`/`QSettings` would split them.
- **`httpget_*` with `dlopen`'d libcurl** — deliberate; cpr would add a link-time dep.
- **`gl2ps.c`, `tr.c`, `ps3dloader`, `gzstream`** — vendored/small/fine
  (fix gzstream per #8; `ps3dloader` should strip `\r` on CRLF lines).
- **`bt_assert`** — throw-based validation is relied upon.

## Comment-rule violations noticed

Per the user-level CLAUDE.md "comments describe the present" rule, these narrate
history and should be rewritten when touched: `stl.cpp` `basename()` comment
(~lines 41-63), `movementcache.cpp:31-34` ("these products overflowed"),
`mainwindow.cpp` ~2863 ("The findMenuEntry() this replaced…"),
`platform.cpp:87,90`, `piececolor.cpp:26`, and the `clumpify` comments in
`assembler_0.cpp`/`assembler_1.cpp` ("was quadratic", "like before"),
`modifiers.cpp:352-354` ("which used to happen…"), `polyhedron.cpp:158-164`,
and `face.cpp`'s comments around the `OLD_NORMAL` block.

## Suggested order

1. Quick bug fixes, each its own PR: #7, #8, #9, #11, #10, #15, #6.
2. Library-already-linked swaps: #1 (Fl_Table), #2 (Manifold triangulate), #5 (SettingsStore, unlink Lua).
3. Perf, benchmark-gated: #4 (hash finaliser), then #3 (`unordered_dense`), then #17.
4. Granular bugs, each S: G4.1 (Python OOB write), G5.1, G3.8 (Save As
   overwrite), G3.3, G5.3, G5.4, G5.2.
5. Granular cleanups, S each: G2.1 (dead icons), G2.2 (`fl_write_png`),
   G2.3, G2.10, G3.5, G3.6, G3.9.
6. XML replacement (G1): golden corpus first, then pugixml adapter.
7. Opportunistic: Tier 3, G3.1/#13 `from_chars` sweep, G4.2/G4.3 ownership.
