# BurrTools XML File Format v3 (Embedded in v2)

**Date:** 2026-11-22 (updated 2026-11-30: one format version per file, tabled features, labelled summaries, workspaces; 2026-12-01: turns as grid symmetries in degrees, primitive exits, per-kind cell tables, `<solveStatus rotations>` and the paused search's rotation mode, colour rule semantics, one lattice basis for spheres and octahedral-tetrahedra, release-only version comparison; 2026-12-08: unified `rot`, coordinated `<step>` of `<slide>`s; 2026-12-12: single-version rule, 5 normative grids, strict `<workspace><param name="box">`; 2026-12-23: `<cellArea>`; 2026-12-24: flat disassemblies, lists of cell kinds, `<goal>`, what a slide is, one clock per `<step>`, rules for later grids)  
**Status:** Specification for file format version 3.  
**Schema:** [`design/2026-11-22-xml-format-v3.rnc`](2026-11-22-xml-format-v3.rnc) (RELAX NG Compact; verified with `trang`, `jing -c`, and `xmllint --relaxng`)  
**Scope:** A clean-slate XML puzzle file format (`<puzzle version="3">`) embedded inside a legacy `<puzzle version="2">` compatibility shell (issue #218), covering rotation moves ([`design/2026-10-19-rotation-moves.md`](2026-10-19-rotation-moves.md)), `(n, k)` grid cell addressing, integer quaternion sphere turns, coordinated simultaneous slides (`<step>`), and clean separation between the v3 XML codec and core solver classes.

---

## 0. Motivation and Design Goals

Three independent developments now require replacing the released `.xmpuzzle` v2 format on disk:

1. **Issue #218 (friendly upgrade notice for BurrTools ≤ 0.8):** New grids and rotation moves cannot be loaded by released BurrTools ≤ 0.8. Wrapping new-format files in a valid `<puzzle version="2">` shell lets older versions open the file cleanly and pop up an actionable upgrade notice instead of throwing a raw parser exception.
2. **Grid-neutral `(n, k)` cell representation & rational sphere turns:** Grids use a uniform `(n, k)` lattice cell-address representation instead of dense 3D voxel arrays, arbitrary rational sphere turns use primitive integer quaternions instead of 8-bit turn table indices, and XML v3 serialization is decoupled from the core solver classes.
3. **Rotation moves & coordinated slides:** `master` finds certified cube rotation moves, which the released format cannot hold. Version 3 also supports coordinated simultaneous slides (`<step>`). Richer motion (simultaneous turns, continuous paths, separations into more than two parts, non-lattice exits, further grids) is expected later; version 3 does not hold it yet (section 3.10), but its explicit moves and exits leave room for a later version to add it.

Only **v1 and v2** have ever shipped in a release tag (`v0.8.0` and earlier). The intermediate `<puzzle version="3">` layout on the local rotation-moves branch was never released, so per [`llm_docs/compatibility.md`](../llm_docs/compatibility.md) it requires no legacy reader and we can claim **v3** (`version="3"`) cleanly for this redesign — eliminating every historical mistake in v1–v2 (as well as the provisional local rotation-branch XML) in one shot.

### Design Principles

1. **Grid-neutral & representation-independent:** Store mathematical objects — cell sets over `(n, k)`, lattice translations, self-describing turns, explicit motions — never C++ storage internals (bounding boxes, hotspots, unused embedded coordinates, enum integers).
2. **Explicit, stable identity:** Colours, shapes, parts, placed pieces, and problems carry explicit IDs. Reordering or editing one section never silently shifts indices elsewhere. (The format allows IDs to stay the same across edits; `master` does not keep them yet, see section 6.3.)
3. **Self-describing & strict XML 1.0:** No opaque micro-syntaxes, no single-space-only parsers, no magic sentinel integers (`0xFFFFFFFF`, `20000`), and 100% valid XML 1.0 compatible with standard parsers (`xmllint`, `QXmlStreamReader`, Python `ElementTree`).
4. **Only what is used:** Version 3 holds what BurrTools writes today: slides, simultaneous slides (`<step>`), planar rotation moves, and lattice exits that each take one group of pieces off the rest. Simultaneous turns, continuous paths, physical exits, separations into more than two parts, and further grids are tabled for later versions (section 3.10), which a version 3 reader refuses as a whole (section 2.3).
5. **Compatibility for released formats only:** Released v1–v2 files remain readable via a read-only importer. New saves write v3 inside the v2 compatibility envelope.

---

## 1. Critique of the Legacy Format (Released v1–v2 & Provisional Local Additions)

Everything below is grounded in the current serialization code (`src/lib/puzzle.cpp`, `problem.cpp`, `voxel.cpp`, `voxel_lattice.cpp`, `gridtype.cpp`, `assembly.cpp`, `disassembly.cpp`, `disasmtomoves.cpp`, `solution.cpp`, `assembler_1.cpp`, `src/tools/xml.cpp`).

### 1.1 Grid Identity & Leaked Voxel Storage

| Legacy construct | Location | What is wrong with it |
|---|---|---|
| `<gridType type="0"/>` … `type="4"` | `gridtype.cpp:45-93` | Exposes C++ enum ordinals directly (`GT_BRICKS` through `GT_TETRA_OCTA`). Omitting `<gridType>` defaults to bricks only when `<shapes>` is seen (`puzzle.cpp:381`), and crashes BurrTools ≤ 0.8 on empty files. |
| `<voxel x="…" y="…" z="…" type="0">___#1_+_</voxel>` | `voxel.cpp:660-836` | Leaks the dense 3D array storage (`sx × sy × sz`). Complex grids waste most of the box on invalid coordinates: native rhombic leaves 101/125 triples unused (81%), and spheres leave 50% unused. |
| `type="0"` on `<voxel>` | `voxel.cpp:679` | Vestigial attribute documented as *"will probably never be used"*, yet required on every shape. |
| Flat character micro-syntax `___#1_+2_` | `voxel.cpp:683-706, 784-824` | Rejects all whitespace/newlines, has no run-length compression, glues colour digits onto the preceding cell, and hard-caps colours at `<= 63` (`voxel.cpp:819`) solely because `voxel_type` packs `(color << 2) | state` into a `uint8_t`. |
| Silent data loss on invalid coordinates | `voxel_lattice.cpp:48-64` | Because the format allows marking non-cell coordinates as filled, `voxel_lattice_c` silently zeroes them on load instead of the format making invalid cells unrepresentable. |
| `hx`, `hy`, `hz` hotspot & box padding | `voxel.h:101-134`, `voxel.cpp:668-670` | The hotspot exists only because dense arrays must stay in the first octant (`x, y, z >= 0`) after rotation. Every saved assembly and disassembly depends on the shape's hotspot and box origin; changing box padding or hotspot silently invalidates saved solutions. |
| Empty shapes cannot be `0×0×0` | `voxel.cpp:771` | Parser requires a `TEXT` node (`"voxel space requires content"`), forcing empty shapes to be stored as fake `1×1×1` `_` boxes. |

### 1.2 Positional References & The Colour Off-by-One Bug

| Legacy construct | Location | What is wrong with it |
|---|---|---|
| Implicit 0-based shape indices | `puzzle.cpp:250`, `problem.cpp:126, 168` | Shapes have no `id`. Reordering or deleting a shape mutates every `<problem>`'s part list and `<result>`. |
| **Colour ID off-by-one split** | `puzzle.cpp:127-134`, `voxel.cpp:700`, `problem.cpp:175-176, 524` | `<color>` entries are 0-indexed in `<colors>`, **1-indexed** in `<voxel>` (`#1` is the 0th `<color>`, `0` is neutral), and **0-indexed again** in `<bitmap><pair piece="0" result="0"/>` (`(pc-1) << 16 | (res-1)`). The exact same colour has two different numbers in the same file. |
| `red`, `green`, `blue` attributes | `puzzle.cpp:241-243, 366-369` | Three verbose decimal attributes parsed via `atoi(...) & 0xFF` (silently wrapping out-of-range or non-numeric values), with no optional colour name. |
| Positional piece slots in `<assembly>` and `<separation>` | `assembly.cpp:156-172`, `problem.cpp:316, 390` | Assemblies list `sum(part.max)` positional entries with bare `x` placeholders for unplaced range copies. Disassemblies then index into those flat piece slots (`0 .. sum(max)-1`). Increasing `max` on an earlier part renumbers every later piece across every assembly and disassembly tree. |

### 1.3 Assemblies & Transformations

| Legacy construct | Location | What is wrong with it |
|---|---|---|
| Opaque 8-bit turn index (`0..254`, `255 = UNPLACED`) | `assembly.h:31, 52`, `assembly.cpp:72, 163` | Coupled to `tabs_N/rotmatrix.inc` ordering. Cannot represent arbitrary rational sphere turns (spread sphere shapes have >255 turns and no fixed global turn table). |
| Embedded voxel coordinates in `<assembly>` | `assembly.cpp:160-162` | Positions are raw embedded coordinates of the rotated hotspot, not lattice translations `t ∈ T`. Native rhombic could not even express half-diagonal piece placements (`2.5` units). |
| Single-space-only micro-parser | `assembly.cpp:69-87` | Splits strictly on single `' '` characters; any double space, tab, or newline breaks the state machine (`state++`) and throws a parse error. |

### 1.4 Problem Definitions & Resume State

| Legacy construct | Location | What is wrong with it |
|---|---|---|
| Misleading tag names | `problem.cpp:121, 171` | Parts are stored in `<shapes><shape …>` (*"for historical reasons"*), colliding with `<puzzle><shapes>`. Colour constraints are stored in `<bitmap><pair …/>` even though it is a sparse pair list, not a bitmap. |
| Dual group & count encodings | `problem.cpp:128-161, 300-361` | Counts use `count` OR `min`/`max` OR omission. Piece groups use EITHER a `group="G"` attribute on `<shape>` OR child `<group group="G" count="C"/>` tags (and `group="0"` means ungrouped). |
| `0xFFFFFFFF` sentinels & 32-bit truncation | `problem.cpp:168, 251-270` | Unset result is written verbatim as `<result id="4294967295"/>`. `state` is an integer enum (`0..3`). `assemblies`, `solutions`, and `time` are parsed with 32-bit `atoi()` despite `solverRunInfo_t` using 64-bit counters and `double` seconds, and `0xFFFFFFFF` is overloaded as "too many to count". |
| Split resume state | `problem.cpp:181-222` | `resumeData_t` is split into `<assembler version="…" nextSeq="…">` before `<solutions>` and `<stashedAssemblies>` after `<solutions>`. |
| Typo in error path | `problem.cpp:296` | `"a shape node must have an 'idt' attribute"`. |

### 1.5 Disassemblies, Rotations & Motion Limits

This is where the legacy format is most severely broken for modern and future BurrTools:

| Legacy construct | Location | What is wrong with it |
|---|---|---|
| **`±20000` / `> 10000` removal sentinel** | `disassembler_a.cpp:169-171`, `disassembly.cpp:379-382`, `disasmtomoves.cpp:225-230` | Removed pieces are encoded by adding `20000 * dir` to their coordinates in the last `<state>`, detected by `abs(c) > 10000`. Worse, `disasmtomoves.cpp` recovers the animation direction purely by sign (`> 10000 → +size`, `< -10000 → -size`), **destroying** every non-axis/non-diagonal direction vector (such as triangular prism `(2, -1, -1)` or arbitrary exit vectors) and losing relative escape speeds! |
| **Unlabelled binary separation (`left` / `removed`)** | `disassembly.cpp:409-414, 507-520` | The two parts are known only by position. (Splits into 3 or more parts at once, e.g. 3-piece pinwheels, cannot be represented either; version 3 takes one group off at a time until a program finds such splits, section 3.10.) |
| **Full SoA state snapshots (`<dx>`, `<dy>`, `<dz>`, `<dt>`)** | `disassembly.cpp:110-161` | Repeats every piece's absolute coordinates across 3–4 separate parallel arrays on every single step, even when only 1 piece of 30 moved by 1 unit. Implicitly assumes linear interpolation between consecutive states. |
| **Bolted-on cube-only `<rotation>` (provisional local branch)** | `disassembly.cpp:163-260, 335-346` | One `<rotation>` per `<state>` (cannot express two pieces rotating simultaneously or a rotation coordinated with a translation); `pu`/`pv` in obscure doubled cell units; 50+ 17-digit floats stuffed into one XML attribute; **secret `piece 0` inversion hack** (`piece 0` in `pieces` silently flips the meaning of `pieces` to the complement!). Redundant with `<dx><dy><dz><dt>` so the two can drift out of sync. |
| **No non-Euclidean / non-lattice moves** | — | Cannot represent cylindrical axial turns (`θ mod N`), helical screws, non-lattice physical `<exit>` pushes, or synchronized continuous multi-piece trajectories. |
| **Cryptic `<separationInfo>`** | `disassembly.cpp:733-820` | Flat pre-order binary tree (`3 2 1 0 0 0 0`) with an off-by-one move count (`moves + 1` so `0` can mark null children), unlabelled children, and no count of turns. |
| **6 flat play/bevel attributes on `<solution>` & 2 on `<puzzle>`** | `solution.cpp:92-112, 175-184`, `puzzle.cpp:229-232` | `playUpper`, `playLower`, `playBevel`, `bevelUpper`, `bevelLower`, `bevelPlay` dumped flat on `<solution>`, and `rotationPlay`/`rotationBevel` dumped on `<puzzle>` with rotation-specific names even though the physical model also governs STL export and 3D rendering. |

### 1.6 XML Mechanics & Codebase Architecture

- **No encoding declaration:** `xmlWriter_c` writes `<?xml version="1.0"?>` without `encoding="UTF-8"`.
- **Unsafe `atoi()` everywhere:** Silently maps malformed strings to `0` and wraps negative numbers to huge `unsigned int`s (requiring ad-hoc guards like `voxel.cpp:740` and `problem.cpp:242`).
- **Empty-attribute boolean hack:** `<comment popup=""/>` tests attribute presence instead of `popup="true"`.
- **Ad-hoc order-dependent parsing:** `<gridType>` is implicitly defaulted to bricks only once `<shapes>` is seen, `<pieces>` must precede `<state>` before `<separation>`, and `<assembler>` and `<stashedAssemblies>` are split on opposite sides of `<solutions>`.
- **Core coupled to XML:** `puzzle_c`, `problem_c`, `voxel_c`, `gridType_c`, `assembly_c`, and `separation_c` all depend on `tools/xml.h`.

---

## 2. The v2 Compatibility Envelope (Issue #218)

### 2.1 Recommended Wrapper: Option A (Nested, Valid XML 1.0)

Every `.xmpuzzle` file saved in the new format is gzip-compressed UTF-8 XML 1.0 (as today; readers transparently accept uncompressed XML via `openGzFile`). Its outer element is a minimal `<puzzle version="2">` shell containing the v3 document as a single child element `<puzzle version="3">`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<puzzle version="2">
  <gridType type="0"/>
  <comment popup="">This puzzle requires BurrTools 0.9 or newer and cannot be opened in this version.
Please download the latest version from:
https://github.com/burr-tools/burr-tools/releases/

Do not save this file in this older version of BurrTools, or the puzzle data will be lost.
(You can copy the link via Edit Comment.)</comment>
  <puzzle version="3">
    <!-- Full v3 document (Section 3) -->
  </puzzle>
</puzzle>
```

### 2.2 Why This Exact Envelope

1. **Verified against BurrTools ≤ 0.8 (`src/lib/puzzle.cpp`, `src/tools/xml.cpp`):**
   - `xmlParser_c::parseLegacy` (`xml.cpp:481-489`) explicitly parses `encoding="UTF-8"` on `<?xml ...?>`.
   - `<puzzle version="2">` passes the `1 <= version <= 2` check.
   - `<gridType type="0"/>` initializes `gt` to `GT_BRICKS`, preventing the null-pointer crash in `ReplacePuzzle` when `<shapes>` is absent.
   - `<comment popup="">` sets `commentPopup = true`, triggering `fl_message(...)` immediately on load in FLTK ≤ 0.8 while keeping the URL copyable via **Edit Comment**.
   - `<puzzle version="3">…</puzzle>` matches no known child tag in `puzzle_c::puzzle_c(xmlParser_c &)`, hits `else pars.skipSubTree()` (`puzzle.cpp:439-440`), and is cleanly skipped regardless of depth.
2. **Option A (nested) over Option B (two sibling `<puzzle>` roots):**
   - Option B violates XML 1.0's single-root rule, so standard tools (`xmllint`, Python `xml.etree.ElementTree`, `lxml`, `QXmlStreamReader` in strict mode, XSD/RelaxNG validators) reject every saved file.
   - Option A is 100% valid XML 1.0 at the cost of one wrapper tag.
3. **The same tag, `<puzzle>`, inside the envelope:**
   - The element is named for what it holds, not for the program, and `version` alone tells the formats apart.
   - It is not recursive: a v3 `<puzzle>` holds no `<puzzle>`, and the envelope exactly one. The schema has a pattern for each.
   - The same `<puzzle version="3">` element stands alone as a top-level document (for APIs, tests, databases, or future unwrapped files once BurrTools ≤ 0.8 is retired).
   - Development versions called it `<burrtools>`, and `master` wrote another `<puzzle version="3">` with v2's layout. Neither was released; both are refused with the release URL.
4. **Notice text & original puzzle comment (Issue #218):**
   - Keep the canned notice free of `%` and `@` (FLTK interprets `@` prefixes as symbol codes in `fl_message`, and unescaped `%` risks format-string issues in older builds).
   - **Sanitized `<meta><comment>` preview:** When `<meta><comment>` is non-empty, the writer appends a `--- Puzzle description ---` divider followed by a sanitized copy of `<meta><comment>` with all `@` and `%` characters stripped, so users on BurrTools ≤ 0.8 can still read the puzzle description safely.
   - The v2 stub's `<comment>` is **generated purely on save** and **always discarded on load** by v3+ readers, so re-saving never duplicates the notice.

### 2.3 Reader Dispatch & Versioning Rules

A BurrTools ≥ 0.9 reader handles all inputs through one entry point:

| Root element | Child / attribute | Action |
|---|---|---|
| `<puzzle version="V">`, `V` neither 1 nor 2 | Standalone | Parse with the v3 reader when `V` is `3`; refuse every other `V` (naming the writer, below). |
| `<puzzle version="2">` | Contains direct child `<puzzle version="V">` | Discard outer v2 stub (`gridType`, `comment`); handle the inner `<puzzle>` as above (refusing 1 and 2 as well). |
| `<puzzle version="1\|2">` | No `<puzzle>` child | Parse with read-only legacy v1–v2 importer. |

*(Because the local rotation-moves `<puzzle version="3">` was never released, no compatibility reader is required for it: the v3 reader recognizes its `<gridType>` and refuses it.)*

**Format versioning: one version per file, no compatible minor versions.**

The v3 `<puzzle version="3">` versions the **entire** file — both the puzzle definition and every problem's `<results>`. There is **one** sequence of format versions (3, 4, …): every change to the format takes the next number, and a file declares the lowest version whose features it uses. `<results>` carries no `version` attribute and is read strictly, just like every other section.

- **A reader decides by the v3 `<puzzle version>` before it reads the body, and never because of an error.** Everything in a known version is read strictly, so a corrupt file or a writer's bug always fails and is never silently ignored or taken for a newer feature:
  1. When `<puzzle version>` is `3`, a v3 reader parses the entire file strictly (including every `<results>`).
  2. When `<puzzle version>` is any other version, the reader refuses the file **as a whole**, reporting the program name and version from `<meta><generator name version>` (read without trusting the rest of the file; a name or version that looks like a link is left out). The download link it shows is always the official release page, `https://github.com/burr-tools/burr-tools/releases/`, never one from the file: files get passed around, and one must not be able to send users to a fake download.
- **Writers are smart:** a writer that knows several versions should write the **oldest** version that holds the puzzle (as `master` writes v2 unless only v3 keeps the puzzle).
- **What takes a new number:** only a released version is fixed. A feature that lands before the first release that writes version 3 becomes part of version 3 (such as a grid of section 3.10); after that, every change takes the next number, and changes released together share one. No part of a file, such as one problem's `<results>`, has a version of its own.
- **Later versions are supersets:** a version after 3 adds elements and attributes and changes the meaning of none, so one writer chooses the version from the features a puzzle uses instead of keeping a serializer per version. A change that cannot be made this way needs a new decision when it comes.
- **No rotation data in v2:** a v2 file holds what BurrTools 0.8 knows and nothing else. Whether pieces may turn, a chosen play and bevel, and a search made with turns make the file v3, as turns and measured clearances do: 0.8 would drop them on saving without a word. The attributes unreleased versions wrote for them on a v2 `<problem>` (`rotations`, `rotationPlay`, `rotationBevel`, `rotationMode`) are not read.
- **Strict everywhere:** unknown elements or attributes are errors everywhere, `<meta>` and `<results>` included.
- **No XML namespace:** version 3 uses no `xmlns` declaration so files stay concise and unambiguous.
- **Within a version, a newer writer:** a file of version 3 written by a newer BurrTools release loads like any other, without a notice: since reading is strict, a writer that adds anything must also raise the version, so a file of a version the reader knows holds nothing it would lose or misread. `<generator version>` never decides whether a file loads. Only when a version 3 file does not load (it is invalid, or valid but holds something the program cannot handle yet) and a later BurrTools release wrote it, the error message says so and links to the release page; development builds count as the release they come after.

### 2.4 Write Policy

- **Phased rollout on `master` (current):**
  - **Default Save (`puzzleSaveFormat_e::Auto`, `puzzle_c::save(path)`):** Writes v3 inside the v2 compatibility envelope **when the puzzle holds what v2 cannot keep** (`needsV3`): a paused search, on any grid (v2 has no place for its `<solverSettings>`, and it could not go on as it was started); on `bricks`, a problem whose pieces may turn (`rotations`), that has its own play and bevel, or whose search used turns; rotation moves (in a disassembly, or counted in a summary); a measured clearance; or a difficulty. As every loaded v3 problem on `bricks` has its own play and bevel, such a puzzle stays v3. All other puzzles (across all five grids of section 3.3) continue saving as plain v2 for now.
  - **Explicit Save as v3 (`puzzleSaveFormat_e::V3` and `burrTxt -w <file> --v3`):** Forces writing v3 inside the v2 compatibility envelope for **any** puzzle, on every grid of section 3.3, allowing full end-to-end testing before v3 becomes the default.
- **Future default:** Once v3 has been exercised across all puzzle types, flip default Save to always write v3-in-v2 with an optional explicit *Legacy v2* export where compatible.

---

## 3. Format Specification (`<puzzle version="3">`)

Section 3 is self-contained and strictly mathematical: it specifies the on-disk puzzle representation without exposing internal solver algorithms or C++ storage details (except for the explicitly isolated, engine-opaque `<resume>` block for pausing/resuming a search).

### 3.1 Document Skeleton

Child elements of `<puzzle>` MUST appear in the fixed **definition-before-use** order shown below so single-pass streaming parsers (`QXmlStreamReader` / SAX) know the grid, colour palette, and shapes before reading any problem or solution (with zero DOM buffering even on huge solution files):

```xml
<puzzle version="3">              <!-- one format version for the whole file (section 2.3) -->
  <meta> ... </meta>                 <!-- optional -->
  <grid type="bricks"/>                <!-- required, exactly one -->
  <colors> ... </colors>             <!-- optional; non-empty if present -->
  <shapes> ... </shapes>             <!-- optional; non-empty if present -->
  <problems> ... </problems>         <!-- optional; non-empty if present -->
</puzzle>
```

**Single-representation rule for optional containers:** Every optional container (`<colors>`, `<shapes>`, `<problems>`, `<parts>`, `<colorRules>`, `<goal>`, `<results>`, `<solutions>`, `<pending>`) MUST contain at least one child element when present. When empty, omit the container completely — there is only one valid way to represent "none".

**Global lexical conventions:**
- **IDs (`id` attributes):** Non-empty ASCII tokens matching `[A-Za-z_][A-Za-z0-9_.-]*` (valid XML `NCName`, never starting with a digit, no whitespace; locally scoped rather than document-wide `xs:ID`):
  - Colour IDs (`c1`, `c2`, …): unique within `<colors>`.
  - Shape IDs (`s1`, `s2`, …): unique within `<shapes>`.
  - Problem IDs (`prob1`, …): unique within `<problems>`.
  - Part IDs (`p1`, `p2`, …): unique within their `<problem>`.
  - Group IDs (`g1`, `g2`, …): unique within their `<problem>`.
  - Placed-piece IDs (`p1`, `p2.1`, …): unique within their `<assembly>`.
  - An ID says which element is meant inside one file, and nothing else: a reader compares IDs and never looks into them. They are not kept from one save to the next. BurrTools numbers colours, shapes, parts and problems by their place in the list when it saves, so dragging shape `s6` in front of `s3` makes it `s3` and the old `s3` to `s5` become `s4` to `s6`; everything that refers to them is changed too. Version 2 numbered by position in the same way.
- **Integers:** Strict canonical base-10 signed (`0|-?[1-9][0-9]*`) or unsigned (`0|[1-9][0-9]*`) integers with no leading `+`, no `-0`, no redundant leading zeros, no trailing characters, and full range checking. The components of a lattice vector (`position`, `shift`, `by`, `direction`, `size`) lie in $[-2^{24}, 2^{24}]$, so that a reader can add many of them without overflow.
- **Floating-point numbers:** Shortest exact round-trip base-10 decimal or scientific notation using `.` as the decimal point, with no leading `+` on the mantissa (`-?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?`), finite only (`NaN` and `Inf` rejected).
- **Booleans:** Strictly `"true"` or `"false"`.
- **Lists in attributes/text (vectors, piece IDs, waypoints, poses):** Separated by any non-empty run of ASCII whitespace (` `, `\t`, `\r`, `\n`), with optional leading/trailing whitespace. Standard XML pretty-printing NEVER breaks parsing.

---

### 3.2 Metadata (`<meta>`)

```xml
<meta>
  <generator name="BurrTools" version="0.9.0"/>
  <comment popup="true">Six-piece high-level burr puzzle.</comment>
</meta>
```

All children (`<generator>`, `<comment>`) are optional and may appear in any order. `<generator>` requires a non-empty `name` and takes an optional non-empty `version`. There is deliberately no download link: a reader always shows the official release page (section 2.3). BurrTools writes `<generator name="BurrTools" version="…"/>` with its own version (`git describe` form, e.g. `0.9.0` or `0.8.0-87-g5f2e8a9a`); a reader shows `name` and `version` only when it refuses a file of another format version (section 2.3) and does not interpret them otherwise. `<comment>` has optional `popup="true|false"` (default `"false"`). Like everything else, `<meta>` is strict: unknown children or attributes are errors. `<meta><title>` and `<meta><author>` are tabled until `puzzle_c` stores them (section 3.10).

---

### 3.3 Grid (`<grid>`)

```xml
<grid type="bricks"/>
```

Attributes:
- `type` (required): Stable string name of the grid.

#### Built-in Grid Registry

Every grid of version 3 is a 3D lattice with translation group $T \cong \mathbb{Z}^3$ and a fixed cell-kind count $K \ge 1$. A cell is a pair $(n, k)$: `position` gives $n$, three integers `nx ny nz` that say which copy of the grid's repeating unit it is in, and `kind` gives $k \in [0, K)$, which of the cells of that unit it is. The formulas of this document write `n` and `k`:

| `type` | Lattice $T$ | `kindCount` $K$ | Orientation encoding | Turn group |
|---|---|---|---|---|
| `bricks` | Cubic $\mathbb{Z}^3$ | 1 | `rot` | Octahedral $O$ (24 turns) |
| `triangular-prism` | Hexagonal prism $\mathbb{Z}^3$ | 2 | `rot` | Dihedral $D_6$ (12 turns) |
| `rhombic-tetrahedra` | Cubic $\mathbb{Z}^3$ | 24 | `rot` | Octahedral $O$ (24 turns) |
| `octahedral-tetrahedra` | Cubic $\mathbb{Z}^3$ | 10 | `rot` | Octahedral $O$ (24 turns) |
| `spheres` | FCC $\cong \mathbb{Z}^3$ | 1 | `rot` | Proper rational 3D rotations (cubic `O` names or primitive integer quaternions) |

*Further grids (`hexagonal-prism`, `cairo-prism`, cylindrical and helical grids) are tabled for later format versions (section 3.10).*

---

### 3.4 Physical Pieces Model (`<physicalModel>`)

```xml
<problem id="prob1" type="take-apart">
  <physicalModel play="0.0126" bevel="0.032"/>
  …
</problem>
```

Describes the physical geometry of a problem's pieces (used by rotation moves, STL export, and 3D preview). It belongs to the problem, as the first child of `<problem>`: the same shapes may be made with different play for different problems. On `bricks` **every** `<problem>` has one; on the other grids, where nothing uses it yet, it is not allowed. It is measured in physical grid units (the cube edge length):
- `play` (required): Gap between adjacent cells (`0 <= play < 1`). `play="0"` is valid in the format, for exact sliding puzzles and zero-clearance exports; rotation-move feasibility typically requires `play > 0` or `bevel > 0`. BurrTools needs `play >= 0.001` (its rotation geometry divides by the play) and refuses a smaller one by name.
- `bevel` (required): 45° edge chamfer (`0 <= bevel < (1 - play) / 2`).
- **No default:** a file without the element is refused, and no program's own default ever stands in for it. A program whose user has not chosen a model writes the one in force (BurrTools: `play = 0.02`, `bevel = 0.05` for a problem whose pieces may turn, `0.002` and `0.03` otherwise); on load it is the problem's model like any other. So a file keeps its meaning when a program's defaults change.

---

### 3.5 Colour Palette (`<colors>`)

```xml
<colors>
  <color id="c1" rgb="#e63946"/>
  <color id="c2" rgb="#457b9d"/>
</colors>
```

- `<colors>` is optional; when present, it MUST contain at least one `<color>`.
- `id` (required): Unique colour ID within `<colors>`.
- `rgb` (required): 6-digit hex sRGB (`#RRGGBB`, case-insensitive on read, lowercase canonical on write).
- **No colour limit:** the format limits neither the number of colours nor their IDs. (`master`'s `puzzle_c` holds at most 63 and refuses files with more.)
- **Neutral colour:** Represented by **omitting** the `color` attribute on cells. Neutral cells match any colour in colour constraints. Because palette entries, cell `color` attributes, and `<colorRules>` all use the same `id`, the legacy off-by-one bug cannot occur.

---

### 3.6 Shapes (`<shapes>`, `<shape>`)

A shape is a finite set of non-empty cells over `(n, k)`, with **no bounding box and no hotspot**. Its children are `<cell>` elements, the cells at one position, and `<cellArea>` elements, those at many positions, in any order (an empty shape simply has no child elements):

```xml
<shapes>
  <!-- Brick shape: k defaults to 0, state defaults to "filled" -->
  <shape id="s1" name="Corner" weight="1">
    <cell position="0 0 0"/>
    <cell position="1 0 0"/>
    <cell position="2 0 0"/>
    <cell position="0 1 0" color="c1"/>
    <cell position="0 2 0" state="variable" color="c2"/>
  </shape>

  <!-- Solid 6 x 6 x 6 cube -->
  <shape id="s4" name="Cube">
    <cellArea position="0 0 0" size="6 6 6"/>
  </shape>

  <!-- Octahedra and tetrahedra: one octahedron, four cells of different kinds at one position -->
  <shape id="s2" name="Octahedron">
    <cell position="0 0 0" kind="0 1 2 4"/>
  </shape>

  <!-- Empty shape: no children -->
  <shape id="s3" name="Scratch"/>
</shapes>
```

#### `<shape>` Attributes
- `id` (required): Unique shape ID within `<shapes>`.
- `name` (optional): Display name.
- `weight` (optional, default `"1"`): Signed 32-bit integer weight; when a disassembly separates two groups, the group of smaller total weight moves (heavier subassemblies remain stationary in disassembly animations). 0 and negative weights are valid: released BurrTools let a weight go there.

#### `<workspace>` (optional, first child of `<shape>`)
`<workspace>` holds editor viewport/canvas metadata for a shape (ignored by solvers):
- `position="nx ny nz"` and `size="sx sy sz"` (optional, must appear together): a lattice bounding box covering every cell `(n', k)` with $n_j \le n'_j < n_j + s_j$, all kinds. When present, every cell of the shape must lie in it.
- `<param name="box" value="X Y Z"/>` (optional): editor box in BurrTools' own voxels, three positive integers, for non-box workspaces on grids other than `bricks`. In version 3, only `name="box"` is valid; any unknown `<param>` name is a format error (and `name`s must be unique within `<workspace>`, so at most one `<param>` may appear). At least one of (`n` + `size`) or `<param name="box" .../>` is required when `<workspace>` is present.
- Without `<workspace>`, an editor shows the cells' extent. (BurrTools writes `position` and `size` for brick shapes, where it is exactly the editor's box. On the other four grids its box is no box of cells, so it writes `<param name="box" value="X Y Z"/>`.)

#### `<cell>`
`<cell position="nx ny nz"/>` is the cell `(n, k)`, or with several kinds in `kind` one cell for each of them. Attributes:
- `position` (required): Lattice coordinate $n$; negative values are valid. BurrTools moves a shape with negative coordinates when it reads the file, each shape by itself, and saves the moved coordinates with the placements changed to match (§6.1).
- `kind` (optional, default `"0"`): One or more different cell kinds in `[0, K)`, as a list: `kind="0 1 2 4"` (on single-kind grids where $K = 1$, `kind` MUST be `0` or omitted).
- `state` (optional, default `"filled"`): `"filled"` or `"variable"`. (Empty cells are never stored.)
- `color` (optional, default neutral): Must reference a `<color id="…">`.

#### `<cellArea>`
`<cellArea position="nx ny nz" size="sx sy sz"/>` stands for every cell `(n', k)` with $n_j \le n'_j < n_j + s_j$ and `k` one of the listed kinds: the same as one `<cell>` for each `n'`, with the same `kind`, `state` and `color`. Attributes:
- `position` (required), `kind`, `state`, `color`: as for `<cell>`.
- `size` (required): three positive integers.

The bounds are on lattice coordinates, so the area looks like a box only on `bricks`, where the lattice axes are at right angles; on the other grids it is slanted.

**Validation & Canonicalisation:**
- A cell `(n, k)` given twice within the same `<shape>`, by a kind listed twice, by `<cell>`s or by overlapping `<cellArea>`s, MUST be rejected as a parse error.
- The shapes of a file have at most $2^{24}$ cells together, every kind counted. A reader MUST check this before it expands a `<cellArea>`: a short tag can name any number of cells.
- A reader accepts any division of a shape into cells and areas. A canonical writer SHOULD always choose this one, so that the same shape gives the same text and diffs stay small: (1) at every position, put the kinds with equal `state` and `color` into one list, ascending; then, of the positions with equal kind list, `state` and `color`, (2) join neighbours along the third coordinate into the longest runs, (3) join runs of equal extent that are neighbours along the second coordinate, (4) join the results of equal extent that are neighbours along the first. What is left at a single position is written as `<cell>`, everything else as `<cellArea>`, sorted by `position` (lexicographically), then by the first kind.

> **Design trade-off — kind lists and areas:**  
> Each helps where the other does not. Elements for the cells of the example puzzles:
>
> | Grid | one per cell | areas only | kind lists only | both |
> |---|---|---|---|---|
> | `bricks` | 7,008 | 711 | 7,008 | 711 |
> | `triangular-prism` | 905 | 252 | 599 | 219 |
> | `rhombic-tetrahedra` | 14,088 | 7,153 | 1,916 | 1,831 |
> | `octahedral-tetrahedra` | 156 | 103 | 56 | 47 |
>
> Step (1) comes first because the other order, areas for each kind and then joining equal areas, needs more elements (2,212 on `rhombic-tetrahedra`).

> **Design trade-off — XML elements vs. custom text micro-syntax:**  
> A text micro-syntax (e.g. `0,0,0 1,0,0 4,1,0:c1`) would save ~15 bytes per cell uncompressed, but would reintroduce a custom parser, escape/delimiter rules, and opaque syntax that XML schemas cannot validate. Because `.xmpuzzle` files are gzipped, repeated `<cell>` tags compress to a few bytes each while remaining 100% standard XML.

---

### 3.7 Problems (`<problems>`, `<problem>`)

```xml
<problems>
  <problem id="prob1" type="take-apart" name="6-Piece Burr">
    <physicalModel play="0.0126" bevel="0.032"/>   <!-- section 3.4 -->
    <movement rotations="true"/>
    <assembled shape="s2" maxHoles="2"/>

    <parts>
      <part id="p1" shape="s1" count="1"/>
      <part id="p2" shape="s3" count="2"/>
      <part id="p3" shape="s4" min="0" max="3"/>
    </parts>

    <colorRules>
      <allow pieceColor="c1" assembledColor="c1"/>
      <allow pieceColor="c1" assembledColor="c2"/>
    </colorRules>

    <goal>
      <group id="g1">
        <member part="p2" count="1"/>
        <member part="p3" count="2"/>
      </group>
      <group id="g2">
        <member part="p3" count="1"/>
      </group>
    </goal>

    <results>
      <solveStatus state="solving" assemblies="1420" solutions="18" elapsedSeconds="4.73" rotations="true"/>

      <solverSettings rotationMode="balanced" disassemble="true" keepDisassemblies="true" countOnly="false"
                      thoroughRotationCheck="false" sort="moves" limit="1000" keepEvery="3"/>

      <resume engine="assembler1:2.2:a1b2c3d4e5f60718">
        <state>1 3 16 ...</state>
        <pending>
          <item>
            <assembly> ... </assembly>
          </item>
        </pending>
      </resume>

      <solutions>
        <solution assemblySeq="14" solutionSeq="1"> ... </solution>
      </solutions>
    </results>
  </problem>
</problems>
```

#### `<problem>` Elements and Rules
Child elements MUST appear in the streaming order shown above (`<physicalModel>` on `bricks`, `<movement>?`, `<assembled>?`, `<parts>?`, `<colorRules>?`, `<goal>?` (only with `<parts>`), `<results>?`; inside `<results>`: `<solveStatus>?`, `<solverSettings>?`, `<resume>?`, `<solutions>?`) so `<parts>` are always defined before `<goal>`, `<resume>` and `<solutions>` reference them.
- **Attributes:** `id` (required, unique in `<problems>`), `type` (required), `name` (optional). They say which problem it is; its settings are in its children.
- **`type`:** What kind of problem it is, and so which children it has and what they may hold. There is no default. Version 3 has one type, and a reader refuses any other by name; a new type comes with the version that first writes it.
  - `"take-apart"`: the pieces make a shape and are then taken apart. The `<goal>` is that they are apart; what they start from is the `<assembled>` shape, in every assembly that a search finds.
  - The type is not a setting of the search. BurrTools is also used only to find assemblies, for example of packing puzzles. Those problems are `"take-apart"` too, and `<solverSettings disassemble="false">` says that the search did not try to take its assemblies apart.
- **`<movement rotations="…"/>`:** Optional: how the pieces may move. `rotations` (required boolean; `"true"` only on `bricks`): whether they may turn as well as slide; without the element they only slide. It is a setting of the problem, what a search is to try; whether a search did is `<solveStatus rotations>`, and solutions with turns are valid either way.
- **`<assembled shape="…" maxHoles="…"/>`:** Optional: what the pieces are to make (what a search looks for; what it found is in `<results>`). It has at least one of
  - `shape`: references `<shape id="…">`; omitted when none is assigned.
  - `maxHoles`: non-negative integer, how many variable cells of the shape may stay empty; omitted means unlimited.
- **`<parts>` / `<part>`:** Optional (non-empty when present).
  - `id` (required, unique in `<problem>`), `shape` (required, references `<shape id="…">`).
  - **Counts (strict, explicit — no hidden defaults):** Exactly one of:
    - `count="N"` (`N >= 1`) → fixed count `N`.
    - Both `min="M"` and `max="N"` (`0 <= M <= N`, `N >= 1`) → piece range. `min == max` is the same as `count`, which a canonical writer SHOULD use for it.
    - Omitting both, mixing `count` with `min`/`max`, or `min > max` is a parse error.
- **`<colorRules>`:** Optional (non-empty when present). Contains `<allow pieceColor="cA" assembledColor="cB"/>` pairs referencing `<color id="…">`: a piece cell of colour `cA` may fill a cell of colour `cB` of the assembled shape. A neutral cell, on the piece or on the assembled shape, fits any cell. A coloured piece cell fits a coloured cell of the assembled shape **only when the pair is listed**, even when both have the same colour; without `<colorRules>`, no coloured piece cell fits a coloured cell of it. (This is BurrTools' rule since v1, `problem_c::placementAllowed`.)
- **`<goal>` / `<group>`:** Optional (non-empty when present): when the problem is solved. In a `take-apart` problem every piece ends up apart from all others, except that the pieces of one `<group>` **may** stay together; without `<goal>` every piece comes out on its own. When the pieces that are left all share a group, the disassembler need not take them apart. So pieces of a group that stay together may still come apart: nobody need have tried.
  - `<group id="…">` (`id` required, unique in `<problem>`) holds one or more `<member part="…" count="C"/>`, each part at most once.
  - `count` (required, `C >= 1`) is how many copies of the part may be in that group, each group on its own: a copy that may go into either of two groups counts in both, so the counts of a part may add up to more than its `max`.
- **`<results>`:** Optional — the problem's results, **omitted when it has none** (unsolved); non-empty when present. Carries no `version` attribute and is read strictly (the whole file shares `<puzzle version="3">`, section 2.3).
- **`<solveStatus>`** (in `<results>`): Optional — **omit completely when the problem is unsolved**. When present:
  - `state` (required):
    - `"solving"` — search paused in progress (may be followed by `<resume>`).
    - `"solved"` — exhaustive search completed.
    - `"unknown"` — solutions exist, but completeness is unknown (e.g. edited problem or externally imported solutions).
  - `assemblies`, `solutions` (optional, default `"0"`): 64-bit unsigned integers (`0 .. 2^64 - 1`).
  - `elapsedSeconds` (optional, default `"0"`): non-negative finite floating-point seconds.
  - `rotations` (optional boolean): whether the search took rotation moves into account. `"false"`: it did not, so its assemblies and solutions do not depend on `<physicalModel>`, and a program keeps them when the model changes. `"true"`: they depend on it. Omitted when unknown, which readers treat as `"true"`. (The rotation mode itself is in `<solverSettings>`.)
- **`<solverSettings>`** (in `<results>`): Optional, valid only after `<solveStatus>`: what the search was run with (its latest run, where they differ), as far as it decides what is found and kept. A program SHOULD continue a paused search with these settings, or the counts and the kept solutions of the whole do not fit together. Threads and engine choices are the computer's and not in it. It holds `rotationMode`, or all the other attributes, or both; what is missing is unknown. It is an error for it to be empty.
  - `rotationMode`: `"off" | "fast" | "balanced" | "slow" | "mixed"`, how hard the disassembly looked for turns (`"mixed"`: runs with different modes). `<solveStatus rotations>` must be present and agree: `"false"` exactly when the mode is `"off"`. Without it, `rotations="false"` means `"off"`, and a writer that knows no other setting leaves the element out then.
  - `disassemble` (boolean): whether assemblies were disassembled and only those that come apart kept.
  - `keepDisassemblies` (boolean): `"false"` keeps a `<disassemblySummary>` of each instead.
  - `countOnly` (boolean): `"true"` counts solutions without keeping them.
  - `thoroughRotationCheck` (boolean): whether the slower, complete check for rotated copies was made.
  - `sort`: `"found" | "moves" | "level" | "pieces"`, the order solutions are kept in, and so which are dropped at the limit: as found, by the moves of the whole disassembly, by the level, by the pieces used.
  - `limit`, `keepEvery` (integers `>= 1`): at most `limit` solutions are kept, of every `keepEvery`-th found.
- **`<resume>`** (in `<results>`; sole engine-opaque section — search progress storage only): Optional, valid ONLY when `<solveStatus state="solving"/>` is present. External tools MAY ignore or discard `<resume>` safely without affecting the puzzle definition or already-discovered `<solutions>`:
  - `engine` (required): non-empty opaque solver/engine/version/fingerprint identifier.
  - `<state>` (optional): opaque engine search state text (may be omitted if assembly enumeration finished and only `<pending>` disassembly items remain).
  - `<pending>` (optional, non-empty when present): one or more `<item><assembly>…</assembly></item>` elements found before pause and awaiting disassembly.
  - At least one of `<state>` or `<pending>` MUST be present.
  - **Elapsed time:** BurrTools counts whole seconds; it reads a fractional `elapsedSeconds` rounded to the nearest second.
  - **Compatibility contract:** `<resume>` carries no cross-solver, cross-version, or cross-machine guarantee; an unusable `<resume>` is rejected cleanly when continuing the search without preventing the file from loading.

---

### 3.8 Assemblies, Placements & Turns (`<assembly>`, `<piece>`)

```xml
<!-- Finite-turn grid (bricks, triangular-prism, rhombic-tetrahedra, octahedral-tetrahedra) -->
<assembly>
  <piece id="p1"   part="p1" rot="id"   shift="0 0 0"/>
  <piece id="p2.1" part="p2" rot="z90"  shift="2 1 0"/>
  <piece id="p2.2" part="p2" rot="x180" shift="0 3 1"/>
</assembly>

<!-- Spheres grid (symbolic cubic turn name or primitive integer quaternion) -->
<assembly>
  <piece id="p1" part="p1" rot="id"      shift="0 0 0"/>
  <piece id="p2" part="p2" rot="2 1 1 0" shift="1 1 0"/>
</assembly>
```

#### `<piece>` Rules
- `<assembly>` MUST contain at least one `<piece>`.
- **Part and piece:** a `<part>` of the problem says which shape is used and how often; a `<piece>` is one copy of it in this assembly. `pieces` in the moves and exits always names `<piece>`s.
- `id` (required): Unique placed-piece ID within this `<assembly>`. Every `<disassembly>` for this solution references pieces by these exact IDs. (Convention: `p1` when `max == 1`; `p2.1`, `p2.2`, … for multi-copy parts.)
- `part` (required): References `<part id="…">` in the enclosing `<problem>`.
- Unplaced copies of range parts are simply omitted (no `x` placeholders).
- `shift` (required): how far the piece goes: the lattice translation $t$ = `tx ty tz` in $\mathbb{Z}^3$ that is added after the turn. On `bricks` the shape's cell `0 0 0` lands there, on `spheres` its first ball. The formulas below write `t`.
- **`rot` (required — unified orientation attribute):**
  - On finite-turn grids: a symbolic turn name from the grid's normative turn table below.
  - On `spheres`: accepts either an octahedral $O$ symbolic turn name (for the 24 cubic rotations, written symbolically on save) or a **primitive integer quaternion** `w x y z` ($\gcd(|w|, |x|, |y|, |z|) = 1$, canonical sign: first non-zero component positive) representing the exact proper rational 3D rotation $R_q(v) = q v \bar{q} / |q|^2$.

#### Exact Placement Semantics (No Hotspot!)

- **Finite-turn periodic grids (`bricks`, `triangular-prism`, `rhombic-tetrahedra`, `octahedral-tetrahedra`):** Every grid turn $g$ acts as a fixed exact affine map $T_g$ on `(n, k)`: the physical rotation $R_g$ about the physical position of the lattice origin `n = (0, 0, 0)` (normative definition in Appendix A). Placement `(g, t)` maps every cell `(n, k)` of the part's shape to:
  $$(n', k') = T_g(n, k) + (t, 0)$$
  Shifting a shape's saved `(n, k)` coordinates changes $T_g(n, k)$ by $R_g(\Delta n)$, so editing a shape's coordinates updates or invalidates saved assemblies (just as editing its cells does).
- **Spheres (`spheres`):** Lattice coordinates $n = (n_x, n_y, n_z) \in \mathbb{Z}^3$ map linearly to integer FCC sphere-centre coordinates via:
  $$B_{\text{FCC}}(n) = (n_x + n_y + n_z,\; n_y - n_x,\; n_z)$$
  (the lattice vectors `(1,-1,0) (1,1,0) (1,0,1)`, the same as `octahedral-tetrahedra`'s, Appendix A.1).
  Because a general rational rotation $R_q$ preserves inter-ball difference vectors on the FCC lattice but need not map an arbitrary non-zero origin $v_0$ to an integer point, let $c_0 = (n_0, 0)$ be the lexicographically smallest cell of the non-empty part shape $S$, with $v_0 = B_{\text{FCC}}(n_0)$. Placement `(q, t)` maps every cell $(n, 0) \in S$ (with $v = B_{\text{FCC}}(n)$) to:
  $$v' = R_q(v - v_0) + B_{\text{FCC}}(t)$$
  (which is exact on the FCC packing for every valid turn $q$ of $S$, independent of global shifts of $S$). **A valid turn keeps the piece on the packing:** $R_q(v - v_0)$ is an FCC point (integer, even coordinate sum) for every cell of $S$. A one-ball piece takes any turn; a file with any other turn is invalid. Adding or removing a cell can change $c_0$ and so the meaning of saved placements. That is intended: any edit of a shape invalidates the solutions of every problem using it, and BurrTools never keeps them across such an edit (v2's sphere hotspot, the filled sphere nearest the box corner, likewise moved with every edit). No separate anchor is stored.

> **Design trade-off — why only spheres turn about their first cell:**  
> The other grids turn about the lattice origin, which needs no look at the shape. Using the first cell everywhere would be one rule instead of two, but: on a cylinder (section 3.10) the sectors are cyclic, so which cell comes first depends on where the piece is drawn; on grids with several cell kinds a turn changes the kind of the first cell, so `shift` would only say which `n` it lands on; a piece drawn where it sits in the assembly would no longer have `shift="0 0 0"`; every reader would have to find the first cell, inside `<cellArea>`s too; and an empty shape has none. Spheres need it: a turn that keeps the balls of one piece on the packing need not map the rest of the lattice onto itself, so about the origin it could take the piece off the packing.

#### Normative Symbolic Turn Tables (`rot`)

Using symbolic names instead of integer table indices eliminates all dependence on internal table ordering. Every turn is right-handed about the named axis in physical 3D space:

- **Octahedral group $O$ (24 rotations — `bricks`, `rhombic-tetrahedra`, `octahedral-tetrahedra`):**
  - Identity (1): `id`
  - 90°/180°/270° about coordinate axes (9): `x90`, `x180`, `x270`, `y90`, `y180`, `y270`, `z90`, `z180`, `z270`
  - 180° about face diagonals (6): `xy180` (axis `(1,1,0)`), `x-y180` (`(1,-1,0)`), `xz180` (`(1,0,1)`), `x-z180` (`(1,0,-1)`), `yz180` (`(0,1,1)`), `y-z180` (`(0,1,-1)`)
  - 120°/240° about body diagonals (8): `xyz120`, `xyz240`, `xy-z120`, `xy-z240`, `x-yz120`, `x-yz240`, `-xyz120`, `-xyz240`
- **Dihedral group $D_6$ (12 rotations — `triangular-prism`):**
  - About prism axis $+Z$ (6): `id`, `z60`, `z120`, `z180`, `z240`, `z300`
  - 180° flips about horizontal axes in the $XY$ plane at angle $\alpha$ from $+X$ (6): `f0` ($\alpha = 0^\circ$, i.e. $+X$), `f30`, `f60`, `f90` ($+Y$), `f120`, `f150`

> **Design trade-off — Symbolic `rot` tokens vs. frozen numeric indices:**  
> Symbolic tokens add ~2–4 bytes per `<piece>` before gzip (negligible after compression) and make every file self-documenting, hand-editable, and completely decoupled from internal C++ tables.

---

### 3.9 Solutions, Disassemblies & Coordinated Motion

#### `<solution>` and `<clearance>`

```xml
<solution assemblySeq="14" solutionSeq="3">
  <clearance>
    <play lower="0.0112" upper="0.0118" atBevel="0.032"/>
    <bevel lower="0.0285" upper="0.0291" atPlay="0.0126"/>
  </clearance>
  <assembly> ... </assembly>
  <disassembly> ... </disassembly>          <!-- mutually exclusive with <disassemblySummary> -->
  <difficulty apart="true" turns="false">
    <stage moves="98" expected="3617.25" choices="13.08" positions="20000" complete="false"/>
    <stage moves="10" expected="12.5" choices="4" positions="87" complete="true"/>
  </difficulty>
</solution>
```

- `assemblySeq`, `solutionSeq`: optional **1-based** 64-bit unsigned discovery numbers (`>= 1`; omitted if unset).
- Child order: `<clearance>?`, `<assembly>`, `(<disassembly> | <disassemblySummary>)?`, `<difficulty>?` (so `<assembly>` placed-piece IDs are always defined before `<disassembly>` references them).
- `<clearance>` (optional): physical feasibility interval bounds for this solution. Contains `<play>?` and `<bevel>?` (at least one required when `<clearance>` is present):
  - `<play lower="…" upper="…" atBevel="…"/>`: disassemblable at play `upper`, infeasible below `lower`, evaluated at bevel `atBevel`. Validates `0 <= lower <= upper < 1` and `atBevel >= 0`.
  - `<bevel lower="…" upper="…" atPlay="…"/>`: disassemblable at bevel `upper`, infeasible below `lower`, evaluated at play `atPlay`. Validates `0 <= lower <= upper < 0.5` and `0 < atPlay < 1`.
- `<difficulty>` (optional): how hard the assembly is to take apart, as a program rated it ([2026-12-22-movements-difficulty.md](2026-12-22-movements-difficulty.md)). It needs no disassembly, and belongs to the one in the file when there is one. `apart`: every stage ends with something out. `turns`: the pieces could turn, so the rating is also of the problem's play and bevel. It has one `<stage>` or more, each up to the next piece or group out, in the order of the disassembly:
  - `moves`: the shortest way; `expected`: the moves of someone who has to find it. Validates `expected >= moves`.
  - `choices`: how many moves there are to choose from at a step of the shortest way, on average. Validates `choices >= 0`.
  - `positions`: how many positions were searched; `complete`: that was everything.
- At most one of `<disassembly>` or `<disassemblySummary>` may appear:
  - Omitting both means disassembly was not computed or not stored.
  - An empty `<disassembly/>` or `<disassemblySummary/>` denotes a verified **0-move** disassembly (valid only when the assembly contains a single placed piece or all placed pieces belong to one indivisible `<group>` of the `<goal>`).

#### `<disassembly>`: a List of Moves and Exits

A `<disassembly>` is the list of what happens, one after the other: moves (`<slide>`, `<rotation>`, `<step>`) and `<exit>`s, in which some pieces leave the others for good.

```xml
<disassembly>
  <slide pieces="p5" by="0 0 1"/>
  <exit pieces="p2 p3" direction="1 0 0">          <!-- p2 and p3 leave together ... -->
    <slide pieces="p2" by="0 1 0"/>         <!-- ... and then come apart -->
    <exit pieces="p3" direction="0 1 0"/>
  </exit>
  <rotation pieces="p4" axis="z" pivot="1.5 2.5" angle="90"/>   <!-- p1 p4 p5 p6 are left -->
  <exit pieces="p6" direction="0 0 1"/>
  <exit pieces="p4 p5" direction="0 0 1"/>         <!-- not taken apart further -->
</disassembly>
```

1. **The pieces that are there:** at the start of the `<disassembly>`, all pieces placed in the `<assembly>`. An `<exit>` takes its `pieces` away, and the list goes on with the rest. Nothing repeats who is left: a reader keeps the set while it reads.
2. **Moves:** each `<slide>` or `<rotation>` moves the pieces it names: distinct pieces that are there, not all of them; the others stay. No piece is pinned: a move names the pieces that move. (An animation player chooses the camera frame, e.g. keeping the heaviest part still.)
3. **`<exit pieces="…" direction="…">`:** its pieces leave along the lattice vector `direction`; at least one piece stays. How far does not count, so it is **primitive**: the greatest common divisor of its three components is 1 (`0 0 1`, never `0 0 2`). Every grid of version 3 has the lattice $\mathbb{Z}^3$, so this is the same rule on all of them.
4. **A group that comes apart further:** when the pieces of an `<exit>` are themselves taken apart, the `<exit>` contains their list of moves and exits. It follows the same rules, with the exit's `pieces` as the pieces that are there. They start where they were just before the `<exit>`: the way out does not count, as it has no length. An `<exit>` with one piece is always empty.
5. **End:** the last element of every list is an `<exit>`; moves after it would lead nowhere. Several pieces that remain at the end of a list, or that leave in an empty `<exit>`, are not taken apart further. A solver stops there when they form one indivisible group (all their parts are members of one `<group>`), but a reader does not check that: the groups may have been edited after the search.
6. **Independent parts:** what is inside an `<exit>` and what follows it concern different pieces, so a program may show them in either order.
7. **Depth:** `<exit>`s nest at most 1000 deep. Readers go down recursively; a real disassembly stays far below. The length of a list has no such limit, but every `<exit>` takes at least one piece away, so there are fewer `<exit>`s than pieces.

> **Design trade-off — list vs. tree of stages:**  
> A tree of `<stage pieces>`, each with one `<exit>` and up to two child stages, for the pieces that left and for the rest, would say the same: a stage is the part of a list up to an `<exit>`, its two children are what the `<exit>` contains and what follows it. The list does not go one level deeper for every piece that leaves, does not repeat the ids of all that remain, and has room for several `<exit>`s at once (section 3.10).

##### `<slide pieces="…" by="dx dy dz"/>`
Moves `pieces` by the non-zero lattice vector `by`, in whole steps of the grid: the pieces are on cells of the grid after every step, and **the grid alone gives the path between**. The vector `by` with its common divisor $m$ taken out is one step, and the slide makes $m$ of them. On every grid of version 3 the path is the straight line, at constant speed. (On grids with an axis it need not be, section 3.10.) Here the length counts: one `<slide>` is one move however far it goes.

This is the difference to a `<rotation>`: there the disassembler has chosen a centre and may have planned a path, and the pieces are off the grid until the end. Whether a move looks like a rotation does not matter.

##### `<step>`: Simultaneous Slides
```xml
<step>
  <slide pieces="p1" by="1 0 0"/>
  <slide pieces="p2 p3" by="0 2 0"/>
</step>
```
Two or more `<slide>`s that happen at the same time and count as one move. Their `pieces` are pairwise disjoint, and at least one piece that is there stays.

**One clock:** all sub-moves start together and end together. At the time $u \in [0, 1]$ every slide has gone the fraction $u$ of its way, so above, `p1` has moved by $(u, 0, 0)$ and `p2` and `p3` by $(0, 2u, 0)$. Sub-moves of different length therefore have different speeds, and the pieces need not be on the grid before the end of the `<step>`.

##### `<rotation>` — Planar Axial Rotation Move
```xml
<!-- Pure 90-degree turn (<waypoints> omitted) -->
<rotation pieces="p2" axis="z" pivot="1.5 2.5" angle="90"/>

<!-- Planned turn with explicit polyline -->
<rotation pieces="p2 p3" axis="z" pivot="2 1" angle="-90">
  <waypoints>
    0 0 0
    -5.625 0.014644660940672622 0
    -90 0 0
  </waypoints>
</rotation>
```
Version 3 turns are quarter turns on the `bricks` grid that are symmetries of the grid, so the turned pieces end on the lattice and every later move and exit stays a lattice motion. (Other angles, other pivots and turns on the other grids are tabled, section 3.10.)
- `pieces` (required): the pieces that turn.
- `axis` (required): `"x" | "y" | "z"`.
- `pivot` (required): two numbers `u v` in physical grid units in the right-handed in-plane frame: `x` → `(y, z)`, `y` → `(z, x)`, `z` → `(x, y)`. Cell `n`'s centre is at `n`, so the pivot is a cube centre (two integers, `1 2`) or a cube corner (two halves, `1.5 2.5`); anything else (`1.5 2`, an edge's midpoint) is an error, since a quarter turn about it leaves the pieces half a cell off the grid.
- `angle` (required): `90` or `-90`: the right-handed rotation of `pieces` about `axis`, in degrees.
- `<waypoints>` (optional): whitespace-separated sequence of $\ge 2$ triples `theta du dv` (`theta` in degrees like `angle`, shifts in physical grid units) applied to `pieces`: rotate by `theta` about the pivot, then shift by `(du, dv)`. Every segment takes an equal part of the move's time and is gone through linearly in `theta`, `du` and `dv`. The first triple is exactly `0 0 0` and the last exactly `angle 0 0` (degrees keep both ends exact numbers). When omitted, the pure turn `(0, 0, 0) → (angle, 0, 0)`.

#### `<disassemblySummary>` (Replacing `<separationInfo>`)

When the moves are dropped, the `<exit>`s and the move counts are kept, in the same form as in the `<disassembly>` (or empty `<disassemblySummary/>` for a 0-move solution). This is the example above:

```xml
<disassemblySummary>
  <exit moves="2">                  <!-- p5's slide and the exit of p2 and p3 -->
    <exit moves="2"/>               <!-- p2 and p3 come apart -->
  </exit>
  <exit moves="2" rotations="1"/>   <!-- p4's turn and the exit of p6 -->
  <exit moves="1"/>                 <!-- the exit of p4 and p5 -->
</disassemblySummary>
```

- `moves` (required): the moves since the previous `<exit>` of the same list (or its start), and this `<exit>` itself ($\ge 1$).
- `rotations` (optional, default `"0"`): those of them that are turns ($\le$ `moves - 1`). A writer always knows it: it is counted when the moves are dropped.
- `<exit>`s nest at most 1000 deep here too.

### 3.10 Tabled for Later Versions

Not in version 3, because nothing writes them yet; each comes with the version that first writes it, and is specified when a program produces and tests it:

- `<rotation>` in `<step>`, several `<exit>`s in one `<step>` (a puzzle that falls into three or more parts at once), continuous 6-DOF motion (`<path>` with keyframed poses), and exits in non-lattice directions.
- Turns other than quarter turns about cube centres and corners on `bricks`, and turns on the other grids.
- Further grids (`hexagonal-prism`, `cairo-prism`, cylindrical and helical grids) and extensible `<workspace><param>` keys beyond `box`.
- Puzzle metadata `<meta><title>`, `<meta><author>`, and colour labels (`<color name="…">`) — deferred until `puzzle_c` stores them.
- Discovery numbers of the paused search (`<resume nextSeq>`, `<pending><item assemblySeq>`) — deferred until BurrTools keeps them with the search state.

#### What these must keep to

So that the parts that are developed side by side fit together, and nothing in version 3 has to change its meaning for them:

- **Version:** as section 2.3 says, one for the whole file. Results that need a newer feature make the whole file need it.
- **`position` on prism-like grids:** the third coordinate is the one along the axis, as on `triangular-prism`. This holds for cylinders too:
  - Cells: `position` = `sector 0 layer`, `kind` = ring, with the sector in $[0, N)$ for $N$ sectors. Whole rings are `<cellArea position="0 0 l" size="N 1 layers" kind="0 1 2"/>`. An area does not run on past sector $N - 1$; what crosses sector 0 is two areas.
  - Placements: `shift` = `sectors 0 layers`, the sectors in $[0, N)$. A turn takes `(sector, layer)` to `(−sector, −layer)` for the flip, about the origin like on every lattice grid.
  - Exits along the axis: `direction="0 0 1"` or `"0 0 -1"`.
- **`<slide>` on grids with an axis** (section 3.9 defines a slide by the path the grid gives it, not as a straight line):
  - On a cylinder, `by="s 0 0"` goes $|s|$ sectors about the axis, $0 < |s| < N$, and `by="0 0 l"` goes along it; one slide does one of the two. The sign says which way round: 5 sectors one way and 1 the other way end at the same place on 6 sectors, but are different moves, which other pieces can block differently.
  - On a helix, a step along the thread is a screw. It is a `<slide>` too, and the grid says what one step is.
  - No such slide counts as a rotation in `<solveStatus rotations>` and `<exit rotations>`: the disassembler chooses no centre and plans no path, and checks it cell by cell like any other slide.
  - `<exit direction>` names a direction in which the pieces get away. About a cylinder's axis there is none, so that is never an `<exit>`; along a helix's thread there can be.
- **Turns in `<step>`:** the clock of section 3.9 holds for them: all sub-moves share the same time $u \in [0, 1]$, and a `<rotation>` with waypoints has each of *its own* segments take an equal part of it, however many another sub-move has. Without this rule the file would not say how far one piece has turned when another is halfway, and so not whether they collide.

## 4. Complete Examples

### 4.1 Cube Puzzle with Rotation Move and Clearance Bounds (v2-Wrapped)

```xml
<?xml version="1.0" encoding="UTF-8"?>
<puzzle version="2">
  <gridType type="0"/>
  <comment popup="">This puzzle requires BurrTools 0.9 or newer and cannot be opened in this version.
Please download the latest version from:
https://github.com/burr-tools/burr-tools/releases/

Do not save this file in this older version of BurrTools, or the puzzle data will be lost.
(You can copy the link via Edit Comment.)</comment>
  <puzzle version="3">
    <meta>
      <generator name="BurrTools" version="0.9.0"/>
      <comment popup="false">Requires one 90-degree turn to disassemble.</comment>
    </meta>

    <grid type="bricks"/>

    <colors>
      <color id="c1" rgb="#d9534f"/>
    </colors>

    <shapes>
      <shape id="s1" name="Frame" weight="2">
        <workspace position="0 0 0" size="3 3 2"/>
        <cell position="0 0 0"/>
        <cell position="1 0 0"/>
        <cell position="2 0 0"/>
        <cell position="0 1 0"/>
        <cell position="1 1 0"/>
        <cell position="2 1 0"/>
        <cell position="0 2 0"/>
        <cell position="1 2 0"/>
        <cell position="2 2 0"/>
        <cell position="0 0 1"/>
        <cell position="2 0 1"/>
        <cell position="0 2 1"/>
        <cell position="2 2 1"/>
      </shape>
      <shape id="s2" name="Spinner">
        <cell position="0 0 0" color="c1"/>
        <cell position="1 0 0" color="c1"/>
        <cell position="1 1 0" color="c1"/>
      </shape>
      <shape id="s3" name="Goal">
        <cell position="0 0 0" state="variable"/>
        <cell position="1 0 0" state="variable"/>
        <cell position="2 0 0" state="variable"/>
        <cell position="0 1 0" state="variable"/>
        <cell position="1 1 0" state="variable"/>
        <cell position="2 1 0" state="variable"/>
        <cell position="0 2 0" state="variable"/>
        <cell position="1 2 0" state="variable"/>
        <cell position="2 2 0" state="variable"/>
        <cell position="0 0 1" state="variable"/>
        <cell position="1 0 1" state="variable"/>
        <cell position="2 0 1" state="variable"/>
        <cell position="0 1 1" state="variable"/>
        <cell position="1 1 1" state="variable"/>
        <cell position="2 1 1" state="variable"/>
        <cell position="0 2 1" state="variable"/>
        <cell position="1 2 1" state="variable"/>
        <cell position="2 2 1" state="variable"/>
      </shape>
    </shapes>

    <problems>
      <problem id="prob1" type="take-apart" name="Main">
        <physicalModel play="0.0126" bevel="0.032"/>
        <movement rotations="true"/>
        <assembled shape="s3"/>
        <parts>
          <part id="p1" shape="s1" count="1"/>
          <part id="p2" shape="s2" count="1"/>
        </parts>
        <results>
          <solveStatus state="solved" assemblies="1" solutions="1" elapsedSeconds="0.042" rotations="true"/>
          <solutions>
            <solution assemblySeq="1" solutionSeq="1">
              <clearance>
                <play lower="0.0085" upper="0.0091" atBevel="0.032"/>
                <bevel lower="0.024" upper="0.0245" atPlay="0.0126"/>
              </clearance>
              <assembly>
                <piece id="p1" part="p1" rot="id"  shift="0 0 0"/>
                <piece id="p2" part="p2" rot="z90" shift="1 0 1"/>
              </assembly>
              <disassembly>
                <rotation pieces="p2" axis="z" pivot="1.5 1.5" angle="90">
                  <waypoints>
                    0 0 0
                    45 0.02 0.02
                    90 0 0
                  </waypoints>
                </rotation>
                <exit pieces="p2" direction="0 0 1"/>
              </disassembly>
            </solution>
          </solutions>
        </results>
      </problem>
    </problems>
  </puzzle>
</puzzle>
```

### 4.2 Spheres (Symbolic Cubic Turns & Primitive Integer Quaternions)

```xml
<grid type="spheres"/>
<!-- ... -->
<assembly>
  <piece id="p1" part="p1" rot="id"      shift="0 0 0"/>
  <piece id="p2" part="p2" rot="3 1 1 1" shift="2 0 1"/> <!-- 60° turn in (111) layer -->
  <piece id="p3" part="p3" rot="3 0 0 1" shift="0 2 0"/> <!-- non-120 spread-piece turn (cos θ = 4/5) -->
</assembly>
```

---

## 5. Validation, Migration & Architecture

### 5.1 Strict Validation Invariants

Every v3 reader MUST enforce:
1. **Strict numeric parsing (`std::from_chars`):** No `atoi`, no leading `+` on numbers, no trailing garbage, no overflow, no `NaN` or `Inf`.
2. **Referential integrity:** Every `color`, `shape`, `part`, and `piece` ID must resolve to a defined ID in its enclosing scope; duplicate IDs in the same scope are rejected.
3. **Geometry invariants:** Every `position`, `shift`, `by`, `direction`, and `size` is a 3-tuple; every kind in `kind` is in `[0, K)`; no cell appears twice in a `<shape>` (`kind` lists and `<cellArea>`s expanded), and all shapes together have at most $2^{24}$; `rot` belongs to the enclosing grid's turn group; sphere `q` is non-zero, primitive, and canonical-sign.
4. **Problem invariants:** On `bricks` every `<problem>` has a `<physicalModel>`; on the other grids none has one, nor `<movement rotations="true"/>`. Every `<problem>` has a `type` this version knows. `<results>` carries no `version` attribute and, when present, is non-empty. `<solverSettings>` and `<resume>` require `<solveStatus>`; `<solverSettings rotationMode>` requires `<solveStatus rotations>`, `"false"` exactly for `"off"`. Fixed `<part count="N">` has `N >= 1`; ranged `<part min="M" max="N">` has `0 <= M <= N` and `N >= 1`; `<assembly>` placed-copy counts satisfy `count <= max`. They may be below `min`: released files hold such solutions (a problem edited after its search), and a reader keeps them.
5. **Disassembly invariants:**
   - Empty `<disassembly/>` or `<disassemblySummary/>` is valid only when the assembly contains a single placed piece or all placed pieces belong to one indivisible `<group>`.
   - The last element of every list of moves (in `<disassembly>`, and in an `<exit>` that has one) is an `<exit>`.
   - The pieces of every move and exit are distinct pieces that are there at that point (section 3.9), not all of them; every `<step>` contains at least 2 `<slide>` sub-moves with pairwise disjoint `pieces` sets whose union does not hold all pieces that are there; a slide's `by` is non-zero, an exit's `direction` is primitive (gcd 1).
   - `<rotation>` is on `bricks`, its `angle` is `90` or `-90` and its `pivot` two integers or two halves; when `<waypoints>` is present, it starts at exactly `0 0 0`, ends at exactly `angle 0 0`, and has finite bounded shifts/angles.
   - An `<exit>` with moves of its own has at least 2 `pieces`. Several pieces left without further moves are not taken apart further, whatever the problem's groups are now. `<exit>`s nest at most 1000 deep.
   - In `<disassemblySummary>`, every `<exit>` satisfies `rotations <= moves - 1`.
6. **Shapes:** a `<workspace>` contains all of its shape's cells; only `<param name="box" .../>` is valid in v3, and its `value` is three positive integers.

### 5.2 Codebase & Storage Architecture

- **v1–v2 compatibility:** Released v1–v2 files continue to be read (and v2 files written when `puzzleSaveFormat_e::V2` or `Auto` without `needsV3`) by the existing v1/v2 reader and writer in `src/lib/puzzle.cpp`.
- **v3 codec and bridge (`src/lib/io/`):**
  - `xmpuzzle_v3_model.h` — value-type C++20 structs representing the complete v3 document (`Document`, `Meta`, `GridId`, `PhysicalModel`, `Color`, `Shape`, `Workspace`, `ShapeCell`, `Problem`, `Part`, `PartGroup`, `ColorRule`, `SolveStatus`, `SolverSettings`, `Resume`, `PendingItem`, `Solution`, `Clearance`, `PlayBound`, `BevelBound`, `Assembly`, `Place`, `Disassembly`, `Separation`, `CoordinatedStep`, `Slide`, `Turn`, `Exit`, `DisassemblySummary`, `SummaryExit`) and the symbolic turn tables ($O$ and $D_6$).
  - `xmpuzzle_v3.{h,cpp}` — strict `pugixml`-based v3 reader/writer supporting standalone `<puzzle version="3">` and v2-wrapped `<puzzle version="2">` files, format detection (`v3::detect`), full validation against §5.1, and chunked streaming of `<solutions>` on both read (`readStreaming`) and write (`writeStreaming`).
  - `v3_grids.{h,cpp}` — normative grid geometry (Appendix A) for `bricks`, `triangular-prism`, `rhombic-tetrahedra`, `octahedral-tetrahedra`, and `spheres`.
  - `xmpuzzle_v3_bridge.{h,cpp}` — converts between `puzzle_c` and `v3::Document` (`toV3`, `fromV3`, `writeV3`, `loadStreaming`), mapping all five grids, preserving shapes' editor coordinates (absorbing `voxel_c` hotspots into `shift`), mapping `stateRotation_t` and `<disassemblySummary>`, and keeping `<resume>` search state and `<pending>` stash items across v3 saves and loads.
- **Performance & size:**
  - A shape's payload grows with its number of cells at most (solid parts are one `<cellArea>`, the kinds at one position one list), not with its bounding box: sparse shapes on non-cubic grids no longer pay for the unused positions of dense embedded boxes.
  - A disassembly names only the pieces that move or leave, never those that stay. Compared with nested `<stage>`s that repeat them, a file with 50,000 solutions is 33% smaller as XML and 44% smaller gzipped.
  - Delta `<slide>` steps shrink disassembly payloads compared to repeating `<dx><dy><dz>` for every piece in every state, and pure turns omit `<waypoints>` completely.
  - Gzip compression reduces repetitive XML tag overhead (`<cell>`, `<piece>`, `<slide>`) to a few bytes per element.
  - Streaming `<solutions>` on read and write avoids buffering an entire XML DOM for large solution sets.

### 5.3 Summary: Legacy Flaws Addressed

| Legacy Mistake | v3 Solution |
|---|---|
| Opaque integer grid types (`0..10`) | Stable string `<grid type="…">` |
| Dense embedded boxes wasting 80–89% space | Sparse `(n, k)` `<cell>`s directly inside `<shape>` |
| Hotspot `hx,hy,hz` coupling shapes to assemblies | Eliminated; exact `(g, t)` placement semantics |
| 63-colour cap & colour ID off-by-one bug | Explicit IDs (`c1..`), `#RRGGBB`, no colour limit |
| Positional shape/piece IDs & `x` placeholders | Explicit `id`s on shapes, parts, placed pieces; unplaced copies omitted |
| 8-bit turn indices (`TND = 255`) | Explicit symbolic `rot` names + primitive integer quaternions in `rot` for spheres |
| `0xFFFFFFFF` sentinels & 32-bit `atoi` truncation | Omitted optional elements/attributes, 64-bit counters, `from_chars` |
| `<shapes>` inside `<problem>`, `<bitmap>` for pairs | `<parts><part>`, `<colorRules><allow>` |
| Dual group encoding, split resume state | One `<goal>` section with the `<group>`s; isolated `<resume>` block |
| `±20000` sentinel destroying oblique removal directions | Explicit `<exit direction="…"/>` |
| Unlabelled `left`/`removed` summary children | What is inside an `<exit>` belongs to the pieces that left, what follows it to the rest |
| `piece 0` inversion hack | Unpinned `<slide>`/`<rotation>` naming the pieces that move |
| Cryptic off-by-one `<separationInfo>` | `<disassemblySummary><exit moves="…" rotations="…">`, in the order of the disassembly |
| Single-space parsers & raw crash in BurrTools ≤ 0.8 | Whitespace-insensitive XML 1.0 embedded in issue #218 v2 shell |

---

## 6. Implementation Decisions & Notes

### 6.1 Implementation Decisions

| Topic | Decision |
|---|---|
| **Architecture** | Dedicated standalone v3 C++20 data model structs + strict `pugixml` v3 XML codec in `src/lib/io/`, bridged to `puzzle_c::load` / `puzzle_c::save` via `xmpuzzle_v3_bridge`. |
| **Legacy v1–v2 files** | Continue to be read by the existing v1/v2 reader in `src/lib/puzzle.cpp`; provisional unreleased `<puzzle version="3">` is dropped per [`llm_docs/compatibility.md`](../llm_docs/compatibility.md). |
| **Default write trigger (`Auto`)** | `puzzleSaveFormat_e::Auto` (default `puzzle_c::save(path)`) writes v3-in-v2 **only** when a puzzle has a paused search, any rotation data or a measured clearance (`needsV3`, section 2.4). |
| **Explicit Save as v3** | `puzzle_c::save(path, puzzleSaveFormat_e)` (`Auto`, `V2`, `V3`), `puzzle_c::saveV3(path)`, and `--v3` alongside `-w` in `burrTxt`, supporting every grid of section 3.3. |
| **Non-brick grids** | `v3_grids.{h,cpp}` and `xmpuzzle_v3_bridge.{h,cpp}` implement the normative `(n, k)` lattice basis and cell-kind numbering tables in Appendix A and the exact grid mapping in A.4. |
| **Shape coordinates on save** | Preserve shapes' editor `(x, y, z)` coordinates on save (absorbing `voxel_c` hotspot `(hx, hy, hz)` into the piece's `shift`). On load into `voxel_c`, shift only if a shape contains negative coordinates (absorbing it into the piece's `shift`). |
| **Turn encoding** | Symbolic `rot` tokens (`id`, `z90`, `xy180`, `f0`, …) for finite-turn grids, and primitive integer quaternions `rot="w x y z"` (or cubic `O` tokens) for `spheres`. |
| **v2 envelope `<comment popup="">`** | Canned upgrade notice (free of `@` and `%`), plus — when `<meta><comment>` is non-empty — a `--- Puzzle description ---` divider and sanitized copy of `<meta><comment>` with `@` and `%` stripped. |
| **`<meta>` fields on `puzzle_c`** | `puzzle_c` stores `comment`, `commentPopup`, and the generator's name and version (`writerName`, `writerVersion`); on save the bridge writes `<generator name="BurrTools" version="…"/>` and `<comment>`. |
| **Solver settings** | `solveThread_c` records them in the problem when it runs (`problem_c::noteSearchSettings`); both GUIs show those of a paused search and `burrTxt2` continues with them. `thoroughRotationCheck` stays as the search was started, whatever is chosen later. `limit` and `keepEvery` above 100000000 read as that. `burrTxt` and v2 files record none, and settings alone do not make a file v3. |
| **Paused search** | `<resume>` state and `<pending>` stash items are preserved across v3 saves and loads; `elapsedSeconds` is kept in whole seconds. |

### 6.2 Implemented Files & Wiring

- **v3 codec & bridge (`src/lib/io/`):** `xmpuzzle_v3_model.h`, `v3_grids.{h,cpp}`, `xmpuzzle_v3.{h,cpp}` (with `readStreaming` / `writeStreaming` for chunked `<solutions>`), and `xmpuzzle_v3_bridge.{h,cpp}` (`toV3`, `fromV3`, `writeV3`, `loadStreaming`).
- **Wiring (`src/lib/puzzle.{h,cpp}`, `src/burrTxt.cpp`):** `puzzleSaveFormat_e::{Auto, V2, V3}`, `puzzle_c::save(path, format)`, `puzzle_c::saveV3(path)`, `puzzle_c::load` dispatching v3 / v3-in-v2 to `src/lib/io/` (streaming `<solutions>` above `kDefaultChunkThreshold`) and v1/v2 to `src/lib/puzzle.cpp`, plus `--v3` with `-w` in `src/burrTxt.cpp`.
- **Tests (`test/test_xmpuzzle_v3.cpp`):** `v3::Document` XML round-trips, negative validation tests matching [`2026-11-22-xml-format-v3.rnc`](2026-11-22-xml-format-v3.rnc) and §5.1, and `puzzle_c` ↔ v3 round-trips across all five grids.

---

### 6.3 Future Work

- **Stable IDs (code, not format):** `puzzle_c` keeps no IDs, so `toV3` numbers colours, shapes, parts and problems by position (`c1`, `s1`, `p1`, `prob1`; `xmpuzzle_v3_bridge.cpp`) and places by part and copy (`p2.1`). Deleting or reordering a shape renames every later one on the next save, so diffs and merges of edited files churn as they did with v2's indices. Fix: `puzzle_c` keeps the IDs it loads and gives new objects fresh ones that are never reused, so an object keeps its ID across edits and saves. The format needs no change: IDs are already arbitrary identifiers, only unique within their scope.

## Appendix A. Normative Grid Geometry (v3)

*(Code: `src/lib/io/v3_grids.cpp`; checked by `test/test_xmpuzzle_v3.cpp`.)*

### A.1 Cells

For each of the five normative periodic grids, `v3_grids.cpp` defines:

- the lattice matrix $L$ (integer, columns are the lattice translations in embedded coordinates),
- the physical matrix $P$ (columns are the same translations in physical space),
- per cell kind $k$, its embedded label `basePositions[k]` and its physical shape at `n = 0` (`physicalShapes[k]`).

Cell `(n, k)` is the physical shape $k$ translated by $P\,n$; its embedded label is $L\,n + \text{base}_k$. The `k` numbering of every grid is listed in A.1.1; the labels matter only for converting from `master` (A.4).

| `id` | $L$ columns | $P$ columns | $K$ |
|---|---|---|---|
| `bricks` | `(1,0,0) (0,1,0) (0,0,1)` | same | 1 |
| `triangular-prism` | `(2,-1,-1) (1,1,-2) (1,1,1)` | `(1,0,0) (½,√¾,0) (0,0,1)` | 2 |
| `rhombic-tetrahedra` | `(6,0,0) (0,6,0) (3,3,3)` | `(2,0,0) (0,2,0) (1,1,1)` | 24 |
| `octahedral-tetrahedra` | `(3,-3,0) (3,3,0) (3,0,3)` | `(1,-1,0) (1,1,0) (1,0,1)` | 10 |
| `spheres` | — | `(1,-1,0) (1,1,0) (1,0,1)` | 1 |

#### A.1.1 The cell kinds

`bricks`: cell `(0, 0)` is the unit cube centred at the origin, vertices $(\pm\tfrac12, \pm\tfrac12, \pm\tfrac12)$.

`triangular-prism`: prisms from $z = -\tfrac12$ to $z = \tfrac12$ over a triangle:

| `k` | NG label | triangle of cell `(0, k)` |
|---|---|---|
| 0 | `1 0 -1` | (0, 0) (½, √¾) (1, 0) |
| 1 | `2 0 -2` | (1, 0) (½, √¾) (3/2, √¾) |

`rhombic-tetrahedra` (tetrahedra, given by their four vertices):

| `k` | NG label | vertices of cell `(0, k)` |
|---|---|---|
| 0 | `1 2 0` | (0, 0, 0) (0, 1, 0) (1, 1, 0) (1, 1, 1) |
| 1 | `1 3 0` | (0, 1, 0) (0, 2, 0) (1, 1, 0) (1, 1, 1) |
| 2 | `2 1 0` | (1, 0, 0) (0, 0, 0) (1, 1, 0) (1, 1, 1) |
| 3 | `2 4 0` | (0, 2, 0) (1, 2, 0) (1, 1, 0) (1, 1, 1) |
| 4 | `3 1 0` | (2, 0, 0) (1, 0, 0) (1, 1, 0) (1, 1, 1) |
| 5 | `3 4 0` | (1, 2, 0) (2, 2, 0) (1, 1, 0) (1, 1, 1) |
| 6 | `4 2 0` | (2, 1, 0) (2, 0, 0) (1, 1, 0) (1, 1, 1) |
| 7 | `4 3 0` | (2, 2, 0) (2, 1, 0) (1, 1, 0) (1, 1, 1) |
| 8 | `1 0 2` | (0, 0, 1) (0, 0, 0) (1, 0, 1) (1, 1, 1) |
| 9 | `2 0 1` | (0, 0, 0) (1, 0, 0) (1, 0, 1) (1, 1, 1) |
| 10 | `3 0 1` | (1, 0, 0) (2, 0, 0) (1, 0, 1) (1, 1, 1) |
| 11 | `4 0 2` | (2, 0, 0) (2, 0, 1) (1, 0, 1) (1, 1, 1) |
| 12 | `1 5 2` | (0, 2, 0) (0, 2, 1) (1, 2, 1) (1, 1, 1) |
| 13 | `2 5 1` | (1, 2, 0) (0, 2, 0) (1, 2, 1) (1, 1, 1) |
| 14 | `3 5 1` | (2, 2, 0) (1, 2, 0) (1, 2, 1) (1, 1, 1) |
| 15 | `4 5 2` | (2, 2, 1) (2, 2, 0) (1, 2, 1) (1, 1, 1) |
| 16 | `0 1 2` | (0, 0, 0) (0, 0, 1) (0, 1, 1) (1, 1, 1) |
| 17 | `0 2 1` | (0, 1, 0) (0, 0, 0) (0, 1, 1) (1, 1, 1) |
| 18 | `0 3 1` | (0, 2, 0) (0, 1, 0) (0, 1, 1) (1, 1, 1) |
| 19 | `0 4 2` | (0, 2, 1) (0, 2, 0) (0, 1, 1) (1, 1, 1) |
| 20 | `5 1 2` | (2, 0, 1) (2, 0, 0) (2, 1, 1) (1, 1, 1) |
| 21 | `5 2 1` | (2, 0, 0) (2, 1, 0) (2, 1, 1) (1, 1, 1) |
| 22 | `5 3 1` | (2, 1, 0) (2, 2, 0) (2, 1, 1) (1, 1, 1) |
| 23 | `5 4 2` | (2, 2, 0) (2, 2, 1) (2, 1, 1) (1, 1, 1) |

`octahedral-tetrahedra` (tetrahedra, given by their four vertices):

| `k` | NG label | vertices of cell `(0, k)` |
|---|---|---|
| 0 | `0 2 0` | (0, 1, 0) (1, 1, 0) (0, 0, 0) (0, 1, 1) |
| 1 | `2 0 0` | (0, 0, 0) (1, 0, 0) (1, 0, 1) (1, 1, 0) |
| 2 | `1 1 1` | (0, 0, 0) (1, 1, 0) (1, 0, 1) (0, 1, 1) |
| 3 | `0 0 2` | (0, 0, 1) (1, 0, 1) (0, 1, 1) (0, 0, 0) |
| 4 | `2 2 2` | (1, 1, 1) (0, 1, 1) (1, 0, 1) (1, 1, 0) |
| 5 | `3 2 2` | (1, 1, 1) (1, 0, 1) (2, 1, 1) (1, 1, 0) |
| 6 | `5 0 2` | (2, 0, 1) (1, 0, 1) (2, 0, 0) (2, 1, 1) |
| 7 | `4 1 1` | (2, 1, 1) (1, 0, 1) (2, 0, 0) (1, 1, 0) |
| 8 | `3 0 0` | (1, 0, 0) (2, 0, 0) (1, 0, 1) (1, 1, 0) |
| 9 | `5 2 0` | (2, 1, 0) (2, 1, 1) (2, 0, 0) (1, 1, 0) |

`spheres`: cell `(n, 0)` is the sphere centred at $B_{\text{FCC}}(n) = P\,n$, diameter $\sqrt2$ (A.3).

*(Non-normative / tabled for later format versions: `hexagonal-prism` and `cairo-prism` are not part of v3.)*

### A.2 Turns

$T_g(n, k)$ is the cell whose physical shape is $R_g$ applied to the shape of `(n, k)`, where $R_g$ is the right-handed rotation the symbolic name denotes (section 3.8), about the physical origin (the position $P\,0$ of the lattice origin). Shapes are matched by their vertex means. $T_g$ is affine: $T_g(n, k) = T_g(0, k) + (P^{-1} R_g P\, n, 0)$ with $P^{-1} R_g P$ integer.

**Finding (2026-11-30):** The embedded labels are *not* geometric: on `rhombic-tetrahedra` and `octahedral-tetrahedra`, applying the cube matrices to the labels about the embedded origin does not map cells onto cells (21 of 24 turns fail). The turn action must therefore be defined on the physical shapes as above, not on the embedded coordinates.

### A.3 Spheres

Sphere centres are $B_{\text{FCC}}(n) = (n_x + n_y + n_z,\; n_y - n_x,\; n_z)$: the lattice `octahedral-tetrahedra` uses, with the same basis, so both grids number the FCC lattice alike. The centres are exactly the native coordinates of `master`'s sphere grid (integer points with even coordinate sum); the inverse is $n = (\tfrac{x - y - z}{2}, \tfrac{x + y - z}{2}, z)$. Its 120 orientations are rational rotations; each maps to one canonical primitive integer quaternion.

### A.4 BurrTools' grids in v3

| BurrTools grid | v3 cells of native cell `(x, y, z)` |
|---|---|
| `GT_BRICKS` | `n = (x, y, z)` |
| `GT_SPHERES` | $n = B_{\text{FCC}}^{-1}(x, y, z)$ |
| `GT_TRIANGULAR_PRISM` | `(x, y, z)` maps by physical triangle position to `(n, k)` in A.1.1 |
| `GT_TETRA_OCTA` | native coordinates map to `(n, k)` in `octahedral-tetrahedra` (A.1.1) |
| `GT_RHOMBIC` | **two** `rhombic-tetrahedra` `(n, k)` cells per native cell |

A native orientation's turn name is found by matching (a shape without symmetries, turned natively, is $T_g$ of itself up to a translation for exactly one $g$). Because a rhombic native cell is two `rhombic-tetrahedra` cells, the mapping is a bijection everywhere except that `fromV3` must refuse `rhombic-tetrahedra` shapes containing only one half of a native cell, and placements at half-lattice shifts (`(1, 1, 1)` in physical units).

## Appendix B. Implementation Notes (`master`, 2026-11-30)

- **Shape boxes:** brick shapes keep their editor box as `<workspace position size>`; the other grids keep it as `<workspace><param name="box">` (BurrTools' voxels), and a loaded shape's box is that box, grown where the cells reach beyond it, else the cells' extent from the origin (shifted by whole grid periods when a coordinate is negative). Hotspots are not stored; loaded shapes keep the default hotspot.
- **Legacy removals:** released files from before 0.8 moved removed pieces by ±10000/±30000 rather than 20000 × direction. The bridge recovers the direction from the sign (as the animation does) and scales it to the smallest lattice translation; every exit is written primitive.
- **Legacy text:** comments and names that are not UTF-8 are taken as Latin-1 (older versions wrote the platform encoding) and converted; control characters XML forbids are dropped. The reader rejects text that is not valid XML 1.0 UTF-8.
- **Rotation mode:** `problem_c`'s rotation mode is written as `<solveStatus rotations>` (`"false"` for `off`) and as `<solverSettings rotationMode>`. Loading sets the mode from that, else to `off` for `rotations="false"`, else leaves it unknown. A search in a v2 file counts as `off`.
- **Turns in memory:** `master` keeps a separation's first piece in place during a turn (`stateRotation_t::inverse`). `toV3` names the pieces that follow the certified polyline (the others when inverted) and tracks the resulting frame change for later steps; `fromV3` turns a `<rotation>` that moves the separation's first piece back into the inverted form. Slides and exits are stored as they are (older files move any piece).
- **Path families:** v3 stores polylines. A pure turn is written without `<waypoints>` and loads as `PATH_PURE`; every other path loads as `PATH_PLANNED` with the same polyline: the shifts bit for bit, the angles converted between `master`'s radians and the file's degrees (within about $10^{-16}$, far below any play; the ends are exact).
- **Disassemblies in memory:** `master` keeps a binary tree with one `separation_c` per `<exit>`: its removed part is what the `<exit>` contains, its left part what follows it. `v3::Disassembly` is the file's list (`Separation`: the moves up to an `<exit>`, the `<exit>` and the list inside it), and the bridge converts between the two.
- **Physical model:** a problem that stores none is written with the one in force (`rotationModelOf`) and holds it as its own after loading.
- **Summaries:** converted like the disassemblies. `separationInfo_c` counts each node's turns when a disassembly is reduced to its summary, so `rotations` is always the real count; a summary with turns makes the file v3. (Summaries from released v1–v2 files have no turns.)
- **Limits of BurrTools, not of the format.** It refuses a valid file that needs more, by name ("this program can not handle …"); another program may read it. A shape at most 4096 cells along an axis and $2^{30}$ voxels; a piece placed at most 30000 cells from the origin, and moved at most $2^{26}$ cells in a disassembly; an exit direction at most 10000 cells long; at most 1000 separations one below the other, whether they follow each other in a list or are inside an `<exit>` (a summary's too); at most 10000 pieces in a problem, 65535 copies of a part, 65535 piece groups, 63 colours; a hole limit and sequence numbers below $2^{32}$; play at least 0.001, and a physical model only on `bricks`; turns only quarter turns about a cube centre or corner on `bricks`, one piece group at a time.
- **Older files moving every piece at once** (both halves apart): the move is written relative to the separation's first piece; a step moving pieces in several directions is refused rather than written wrongly.
- **Groups:** the "indivisible group" rule for 0-move disassemblies is: all pieces' parts share one group id. A part not taken apart further needs no such group, since a problem's groups can be edited after its search and the solutions are kept. Counts are not checked (`master`'s disassembler does not check them either when it stops at a group).
- **Parts with a maximum of 0** (which `master`'s editor removes) are not written.
- **Validation:** the writer validates before writing, so it never produces a file the reader refuses.
- **Example check:** `test_burrtools "[.v3dump]"` writes every example puzzle and a feature document as v3 into `<temp>/burrtools-v3-examples`; all validate with `jing -c` against the `.rnc`.

