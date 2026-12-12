# BurrTools XML File Format v3 (Embedded in v2)

**Date:** 2026-11-22 (updated 2026-11-30: one format version per file, tabled features, labelled summaries, workspaces; 2026-12-01: turns as grid symmetries in degrees, primitive exits, per-kind cell tables, `turns` and the paused search's rotation mode, colour rule semantics, one lattice basis for spheres and octahedral-tetrahedra, release-only version comparison; 2026-12-08: unified `rot`, coordinated `<step>` of `<slide>`s; 2026-12-12: single-version rule, 5 normative grids, strict `<workspace><param name="box">`)  
**Status:** Specification for file format version 3  
**Schema:** [`design/2026-11-22-xml-format-v3.rnc`](2026-11-22-xml-format-v3.rnc) (RELAX NG Compact; verified with `trang`, `jing -c`, and `xmllint --relaxng`)  
**Scope:** A clean-slate XML puzzle file format (`<burrtools version="3">`) embedded inside a legacy `<puzzle version="2">` compatibility shell (issue #218), covering rotation moves ([`design/2026-10-19-rotation-moves.md`](2026-10-19-rotation-moves.md)), `(n, k)` grid cell addressing, integer quaternion sphere turns, coordinated simultaneous slides (`<step>`), and clean separation between the v3 XML codec and core solver classes.

---

## 0. Motivation and Design Goals

Three independent developments now require replacing the released `.xmpuzzle` v2 format on disk:

1. **Issue #218 (friendly upgrade notice for BurrTools ≤ 0.8):** New grids and rotation moves cannot be loaded by released BurrTools ≤ 0.8. Wrapping new-format files in a valid `<puzzle version="2">` shell lets older versions open the file cleanly and pop up an actionable upgrade notice instead of throwing a raw parser exception.
2. **Grid-neutral `(n, k)` cell representation & rational sphere turns:** Grids use a uniform `(n, k)` lattice cell-address representation instead of dense 3D voxel arrays, arbitrary rational sphere turns use primitive integer quaternions instead of 8-bit turn table indices, and XML v3 serialization is decoupled from the core solver classes.
3. **Rotation moves & coordinated slides:** `master` finds certified cube rotation moves, which the released format cannot hold. Version 3 also supports coordinated simultaneous slides (`<step>`). Richer motion (simultaneous turns, continuous paths, separations into more than two parts, non-lattice exits, further grids) is expected later; version 3 does not hold it yet (section 3.10), but its explicit moves and stages leave room for a later version to add it.

Only **v1 and v2** have ever shipped in a release tag (`v0.8.0` and earlier). The intermediate `<puzzle version="3">` layout on the local rotation-moves branch was never released, so per [`llm_docs/compatibility.md`](../llm_docs/compatibility.md) it requires no legacy reader and we can claim **v3** (`version="3"`) cleanly for this redesign — eliminating every historical mistake in v1–v2 (as well as the provisional local rotation-branch XML) in one shot.

### Design Principles

1. **Grid-neutral & representation-independent:** Store mathematical objects — cell sets over `(n, k)`, lattice translations, self-describing turns, explicit motions — never C++ storage internals (bounding boxes, hotspots, unused embedded coordinates, enum integers).
2. **Explicit, stable identity:** Colours, shapes, parts, placed pieces, and problems carry explicit IDs. Reordering or editing one section never silently shifts indices elsewhere. (The format allows IDs to stay the same across edits; `master` does not keep them yet, see section 6.3.)
3. **Self-describing & strict XML 1.0:** No opaque micro-syntaxes, no single-space-only parsers, no magic sentinel integers (`0xFFFFFFFF`, `20000`), and 100% valid XML 1.0 compatible with standard parsers (`xmllint`, `QXmlStreamReader`, Python `ElementTree`).
4. **Only what is used:** Version 3 holds what BurrTools writes today: slides, simultaneous slides (`<step>`), planar rotation moves, and lattice exits in a binary `<stage>` tree. Simultaneous turns, continuous paths, physical exits, separations into more than two parts, and further grids are tabled for later versions (section 3.10), which a version 3 reader refuses as a whole (section 2.3).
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
| **Unlabelled binary separation (`left` / `removed`)** | `disassembly.cpp:409-414, 507-520` | The two parts are known only by position. (Splits into 3 or more parts at once, e.g. 3-piece pinwheels, cannot be represented either; version 3 keeps the binary tree until a program finds such splits, section 3.10.) |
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

Every `.xmpuzzle` file saved in the new format is gzip-compressed UTF-8 XML 1.0 (as today; readers transparently accept uncompressed XML via `openGzFile`). Its outer element is a minimal `<puzzle version="2">` shell containing the v3 document as a single child element `<burrtools version="3">`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<puzzle version="2">
  <gridType type="0"/>
  <comment popup="">This puzzle requires BurrTools 0.9 or newer and cannot be opened in this version.
Please download the latest version from:
https://github.com/burr-tools/burr-tools/releases/

Do not save this file in this older version of BurrTools, or the puzzle data will be lost.
(You can copy the link via Edit Comment.)</comment>
  <burrtools version="3">
    <!-- Full v3 document (Section 3) -->
  </burrtools>
</puzzle>
```

### 2.2 Why This Exact Envelope

1. **Verified against BurrTools ≤ 0.8 (`src/lib/puzzle.cpp`, `src/tools/xml.cpp`):**
   - `xmlParser_c::parseLegacy` (`xml.cpp:481-489`) explicitly parses `encoding="UTF-8"` on `<?xml ...?>`.
   - `<puzzle version="2">` passes the `1 <= version <= 2` check.
   - `<gridType type="0"/>` initializes `gt` to `GT_BRICKS`, preventing the null-pointer crash in `ReplacePuzzle` when `<shapes>` is absent.
   - `<comment popup="">` sets `commentPopup = true`, triggering `fl_message(...)` immediately on load in FLTK ≤ 0.8 while keeping the URL copyable via **Edit Comment**.
   - `<burrtools version="3">…</burrtools>` matches no known child tag in `puzzle_c::puzzle_c(xmlParser_c &)`, hits `else pars.skipSubTree()` (`puzzle.cpp:439-440`), and is cleanly skipped regardless of depth.
2. **Option A (nested) over Option B (two sibling `<puzzle>` roots):**
   - Option B violates XML 1.0's single-root rule, so standard tools (`xmllint`, Python `xml.etree.ElementTree`, `lxml`, `QXmlStreamReader` in strict mode, XSD/RelaxNG validators) reject every saved file.
   - Option A is 100% valid XML 1.0 at the cost of one wrapper tag.
3. **Distinct embedded tag `<burrtools>` instead of nested `<puzzle>`:**
   - Avoids recursive `<puzzle>`-inside-`<puzzle>` ambiguity in XPath, XSD/RelaxNG schemas, and human reading.
   - Lets the exact same `<burrtools version="3">` element stand alone as a top-level document (for APIs, tests, databases, or future unwrapped files once BurrTools ≤ 0.8 is retired).
4. **Notice text & original puzzle comment (Issue #218):**
   - Keep the canned notice free of `%` and `@` (FLTK interprets `@` prefixes as symbol codes in `fl_message`, and unescaped `%` risks format-string issues in older builds).
   - **Sanitized `<meta><comment>` preview:** When `<meta><comment>` is non-empty, the writer appends a `--- Puzzle description ---` divider followed by a sanitized copy of `<meta><comment>` with all `@` and `%` characters stripped, so users on BurrTools ≤ 0.8 can still read the puzzle description safely.
   - The v2 stub's `<comment>` is **generated purely on save** and **always discarded on load** by v3+ readers, so re-saving never duplicates the notice.

### 2.3 Reader Dispatch & Versioning Rules

A BurrTools ≥ 0.9 reader handles all inputs through one entry point:

| Root element | Child / attribute | Action |
|---|---|---|
| `<burrtools version="V">` | Standalone | Parse with the v3 reader when `V` is `3`; refuse every other `V` (naming the writer, below). |
| `<puzzle version="2">` | Contains direct child `<burrtools version="V">` | Discard outer v2 stub (`gridType`, `comment`); handle `<burrtools>` as above. |
| `<puzzle version="1\|2">` | No `<burrtools>` child | Parse with read-only legacy v1–v2 importer. |
| `<puzzle version=">2">` | No `<burrtools>` child | Throw friendly upgrade error with release URL. |

*(Because the local rotation-moves `<puzzle version="3">` was never released, no compatibility reader is required for it once v3 lands.)*

**Format versioning: one version per file, no compatible minor versions.**

`<burrtools version="3">` versions the **entire** file — both the puzzle definition and every problem's `<results>`. There is **one** sequence of format versions (3, 4, …): every change to the format takes the next number, and a file declares the lowest version whose features it uses. `<results>` carries no `version` attribute and is read strictly, just like every other section.

- **A reader decides by `<burrtools version>` before it reads the body, and never because of an error.** Everything in a known version is read strictly, so a corrupt file or a writer's bug always fails and is never silently ignored or taken for a newer feature:
  1. When `<burrtools version>` is `3`, a v3 reader parses the entire file strictly (including every `<results>`).
  2. When `<burrtools version>` is any other version, the reader refuses the file **as a whole**, reporting the program name and version from `<meta><generator name version>` (read without trusting the rest of the file; a name or version that looks like a link is left out). The download link it shows is always the official release page, `https://github.com/burr-tools/burr-tools/releases/`, never one from the file: files get passed around, and one must not be able to send users to a fake download.
- **Writers are smart:** a writer that knows several versions should write the **oldest** version that holds the puzzle (as `master` writes v2 unless only v3 keeps the puzzle).
- **Later versions are supersets:** a version after 3 adds elements and attributes and changes the meaning of none, so one writer chooses the version from the features a puzzle uses instead of keeping a serializer per version. A change that cannot be made this way needs a new decision when it comes.
- **Settings in released v2 (`master` only):** `master`'s v2 files also carry the physical model (`<puzzle rotationPlay rotationBevel>`) and a problem's rotation mode (`<problem rotationMode>`), which released v2 does not know. BurrTools ≤ 0.8 ignores them and drops them when it saves. This is accepted because they are settings rather than puzzle data; everything else that v2 cannot hold (turns, measured clearances, counted turns in summaries) makes the file v3. Once v3 is the default, this goes away.
- **Strict everywhere:** unknown elements or attributes are errors everywhere, `<meta>` and `<results>` included.
- **No XML namespace:** version 3 uses no `xmlns` declaration so files stay concise and unambiguous.
- **Within a version, a newer writer:** a file of version 3 written by a newer BurrTools release loads like any other, without a notice: since reading is strict, a writer that adds anything must also raise the version, so a file of a version the reader knows holds nothing it would lose or misread. `<generator version>` is never compared.

### 2.4 Write Policy

- **Phased rollout on `master` (current):**
  - **Default Save (`puzzleSaveFormat_e::Auto`, `puzzle_c::save(path)`):** Writes v3 inside the v2 compatibility envelope **when the puzzle holds what v2 cannot keep** (`needsV3`): rotation moves (in a disassembly, or counted in a summary) or measured clearance. A chosen `rotationModel` alone stays on v2 (`<puzzle rotationPlay rotationBevel>`). All other puzzles (across all five grids of section 3.3) continue saving as plain v2 for now.
  - **Explicit Save as v3 (`puzzleSaveFormat_e::V3` and `burrTxt -w <file> --v3`):** Forces writing v3 inside the v2 compatibility envelope for **any** puzzle, on every grid of section 3.3, allowing full end-to-end testing before v3 becomes the default.
- **Future default:** Once v3 has been exercised across all puzzle types, flip default Save to always write v3-in-v2 with an optional explicit *Legacy v2* export where compatible.

---

## 3. Format Specification (`<burrtools version="3">`)

Section 3 is self-contained and strictly mathematical: it specifies the on-disk puzzle representation without exposing internal solver algorithms or C++ storage details (except for the explicitly isolated, engine-opaque `<resume>` block for pausing/resuming a search).

### 3.1 Document Skeleton

Child elements of `<burrtools>` MUST appear in the fixed **definition-before-use** order shown below so single-pass streaming parsers (`QXmlStreamReader` / SAX) know the grid, colour palette, and shapes before reading any problem or solution (with zero DOM buffering even on huge solution files):

```xml
<burrtools version="3">              <!-- one format version for the whole file (section 2.3) -->
  <meta> ... </meta>                 <!-- optional -->
  <grid id="bricks"/>                <!-- required, exactly one -->
  <colors> ... </colors>             <!-- optional; non-empty if present -->
  <shapes> ... </shapes>             <!-- optional; non-empty if present -->
  <problems> ... </problems>         <!-- optional; non-empty if present -->
</burrtools>
```

**Single-representation rule for optional containers:** Every optional container (`<colors>`, `<shapes>`, `<problems>`, `<parts>`, `<colorRules>`, `<results>`, `<solutions>`, `<pending>`) MUST contain at least one child element when present. When empty, omit the container completely — there is only one valid way to represent "none".

**Global lexical conventions:**
- **IDs (`id` attributes):** Non-empty ASCII tokens matching `[A-Za-z_][A-Za-z0-9_.-]*` (valid XML `NCName`, never starting with a digit, no whitespace; locally scoped rather than document-wide `xs:ID`):
  - Colour IDs (`c1`, `c2`, …): unique within `<colors>`.
  - Shape IDs (`s1`, `s2`, …): unique within `<shapes>`.
  - Problem IDs (`prob1`, …): unique within `<problems>`.
  - Part IDs (`p1`, `p2`, …): unique within their `<problem>`.
  - Group IDs (`g1`, `g2`, …): scoped to their `<problem>` (shared across `<part>`s belonging to the same group, distinct within each `<part>`).
  - Placed-piece IDs (`p1`, `p2.1`, …): unique within their `<assembly>`.
- **Integers:** Strict canonical base-10 signed (`0|-?[1-9][0-9]*`) or unsigned (`0|[1-9][0-9]*`) integers with no leading `+`, no `-0`, no redundant leading zeros, no trailing characters, and full range checking. The components of a lattice vector (`n`, `t`, `dn`, `size`) lie in $[-2^{24}, 2^{24}]$, so that a reader can add many of them without overflow.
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
<grid id="bricks"/>
```

Attributes:
- `id` (required): Stable string identifier of the grid.

#### Built-in Grid Registry

Every grid of version 3 is a 3D lattice with translation group $T \cong \mathbb{Z}^3$ (`n` always has 3 integer components `nx ny nz`) and a fixed cell-kind count $K \ge 1$ (`k ∈ [0, K)`):

| `id` | Lattice $T$ | `kindCount` $K$ | Orientation encoding | Turn group |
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
<problem id="prob1">
  <physicalModel play="0.0126" bevel="0.032"/>
  …
</problem>
```

Describes the physical geometry of a problem's pieces (used by rotation moves, STL export, and 3D preview). It belongs to the problem, as the first child of `<problem>`: the same shapes may be made with different play for different problems. A program that keeps one model for the whole puzzle (BurrTools today) writes it into every problem and, reading, takes the one the problems that have one agree on (it refuses a file whose problems give different models); a puzzle without problems keeps no model. It is measured in physical grid units (cube edge length for `bricks`, or the grid's canonical physical unit scale for other grids):
- `play` (required): Gap between adjacent cells (`0 <= play < 1`). `play="0"` is valid in the format, for exact sliding puzzles and zero-clearance exports; rotation-move feasibility typically requires `play > 0` or `bevel > 0`. BurrTools needs `play >= 0.001` (its rotation geometry divides by the play) and refuses a smaller one by name; it also keeps a model only on `bricks`.
- `bevel` (required): 45° edge chamfer (`0 <= bevel < (1 - play) / 2`).
- When `<physicalModel>` is omitted, no model has been chosen. A program then uses its own default (BurrTools: `play = 0.002`, `bevel = 0.03`) and keeps the model unchosen, so saving writes no `<physicalModel>` again. The file's meaning never depends on a program's default: what depends on the model carries the values it was measured at (`<clearance atBevel atPlay>`, section 3.9).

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

A shape is a finite set of non-empty cells over `(n, k)`, with **no bounding box and no hotspot**. Each cell is one `<cell>` element directly inside `<shape>`; there is no other way to give cells (an empty shape simply has no child elements):

```xml
<shapes>
  <!-- Brick shape: k defaults to 0, state defaults to "filled" -->
  <shape id="s1" name="Corner" weight="1">
    <cell n="0 0 0"/>
    <cell n="1 0 0"/>
    <cell n="2 0 0"/>
    <cell n="0 1 0" color="c1"/>
    <cell n="0 2 0" state="variable" color="c2"/>
  </shape>

  <!-- Octahedra and tetrahedra: one octahedron, kinds explicit, one <cell> per (n, k) -->
  <shape id="s2" name="Octahedron">
    <cell n="0 0 0"/>
    <cell n="0 0 0" k="1"/>
    <cell n="0 0 0" k="2"/>
    <cell n="0 0 0" k="4"/>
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
- `n="nx ny nz"` and `size="sx sy sz"` (optional, must appear together): a lattice bounding box covering every cell `(n', k)` with $n_j \le n'_j < n_j + s_j$, all kinds. When present, every cell of the shape must lie in it.
- `<param name="box" value="X Y Z"/>` (optional): editor box in BurrTools' own voxels, three positive integers, for non-box workspaces on grids other than `bricks`. In version 3, only `name="box"` is valid; any unknown `<param>` name is a format error (and `name`s must be unique within `<workspace>`, so at most one `<param>` may appear). At least one of (`n` + `size`) or `<param name="box" .../>` is required when `<workspace>` is present.
- Without `<workspace>`, an editor shows the cells' extent. (BurrTools writes `n`/`size` for brick shapes, where it is exactly the editor's box. On the other four grids its box is no box of cells, so it writes `<param name="box" value="X Y Z"/>`.)

#### `<cell>`
`<cell n="nx ny nz"/>` is the cell `(n, k)`. Attributes:
- `n` (required): Lattice coordinate; negative values are valid.
- `k` (optional, default `"0"`): Cell kind in `[0, K)` (on single-kind grids where $K = 1$, `k` MUST be `0` or omitted).
- `state` (optional, default `"filled"`): `"filled"` or `"variable"`. (Empty cells are never stored.)
- `color` (optional, default neutral): Must reference a `<color id="…">`.

*(One encoding only: there is deliberately no block or run primitive such as `<box>`. Every reader and writer handles exactly one form, a shape's cells can be compared element by element, and file size is left to gzip.)*

**Validation & Canonicalisation:**
- A cell `(n, k)` given twice within the same `<shape>` MUST be rejected as a parse error.
- On save, a canonical writer SHOULD write the cells sorted by `n` (lexicographically), then `k`, so diffs stay deterministic.

> **Design trade-off — XML elements vs. custom text micro-syntax:**  
> A text micro-syntax (e.g. `0,0,0 1,0,0 4,1,0:c1`) would save ~15 bytes per cell uncompressed, but would reintroduce a custom parser, escape/delimiter rules, and opaque syntax that XML schemas cannot validate. Because `.xmpuzzle` files are gzipped, repeated `<cell>` tags compress to a few bytes each while remaining 100% standard XML.

---

### 3.7 Problems (`<problems>`, `<problem>`)

```xml
<problems>
  <problem id="prob1" name="6-Piece Burr" maxHoles="2">
    <physicalModel play="0.0126" bevel="0.032"/>   <!-- optional, section 3.4 -->
    <result shape="s2"/>

    <parts>
      <part id="p1" shape="s1" count="1"/>
      <part id="p2" shape="s3" count="2">
        <group id="g1" count="1"/>
      </part>
      <part id="p3" shape="s4" min="0" max="3">
        <group id="g1" count="2"/>
        <group id="g2" count="1"/>
      </part>
    </parts>

    <colorRules>
      <allow piece="c1" result="c1"/>
      <allow piece="c1" result="c2"/>
    </colorRules>

    <results>
      <solveStatus state="solving" assemblies="1420" solutions="18" elapsedSeconds="4.73" turns="true"/>

      <resume engine="assembler1:2.2:a1b2c3d4e5f60718" rotationMode="balanced">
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
Child elements MUST appear in the streaming order shown above (`<physicalModel>?`, `<result>?`, `<parts>?`, `<colorRules>?`, `<results>?`; inside `<results>`: `<solveStatus>?`, `<resume>?`, `<solutions>?`) so `<parts>` are always defined before `<resume>` and `<solutions>` reference them.
- **Attributes:** `id` (required, unique in `<problems>`), `name` (optional), `maxHoles` (optional non-negative integer; omitted means unlimited).
- **`<result shape="…"/>`:** Optional. Omitted when no result shape is assigned.
- **`<parts>` / `<part>`:** Optional (non-empty when present).
  - `id` (required, unique in `<problem>`), `shape` (required, references `<shape id="…">`).
  - **Counts (strict, explicit — no hidden defaults):** Exactly one of:
    - `count="N"` (`N >= 1`) → fixed count `N`.
    - Both `min="M"` and `max="N"` (`0 <= M < N`, strictly `min < max`) → piece range.
    - Omitting both, mixing `count` with `min`/`max`, or writing `min == max` is a parse error.
  - **Groups (one unified syntax):** Zero or more child `<group id="g1" count="C"/>` elements. Both `id` and `count` (`C >= 1`) are required; `count` is how many copies may be in that group, each group on its own: a copy that may go into either of two groups counts in both, so the counts may add up to more than `max`; group IDs within a single `<part>` must be distinct (multiple `<part>`s share the same group ID to form a common indivisible group).
- **`<colorRules>`:** Optional (non-empty when present). Contains `<allow piece="cA" result="cB"/>` pairs referencing `<color id="…">`: a piece cell of colour `cA` may fill a result cell of colour `cB`. A neutral cell, on the piece or on the result, fits any cell. A coloured piece cell fits a coloured result cell **only when the pair is listed**, even when both have the same colour; without `<colorRules>`, no coloured piece cell fits a coloured result cell. (This is BurrTools' rule since v1, `problem_c::placementAllowed`.)
- **`<results>`:** Optional — the problem's results, **omitted when it has none** (unsolved); non-empty when present. Carries no `version` attribute and is read strictly (the whole file shares `<burrtools version="3">`, section 2.3).
- **`<solveStatus>`** (in `<results>`): Optional — **omit completely when the problem is unsolved**. When present:
  - `state` (required):
    - `"solving"` — search paused in progress (may be followed by `<resume>`).
    - `"solved"` — exhaustive search completed.
    - `"unknown"` — solutions exist, but completeness is unknown (e.g. edited problem or externally imported solutions).
  - `assemblies`, `solutions` (optional, default `"0"`): 64-bit unsigned integers (`0 .. 2^64 - 1`).
  - `elapsedSeconds` (optional, default `"0"`): non-negative finite floating-point seconds.
  - `turns` (optional boolean): whether the search took rotation moves into account. `"false"`: it did not, so its assemblies and solutions do not depend on `<physicalModel>`, and a program keeps them when the model changes. `"true"`: they depend on it. Omitted when unknown, which readers treat as `"true"`. (The rotation mode itself is a setting of the paused search, `<resume rotationMode>`.)
- **`<resume>`** (in `<results>`; sole engine-opaque section — search progress storage only): Optional, valid ONLY when `<solveStatus state="solving"/>` is present. External tools MAY ignore or discard `<resume>` safely without affecting the puzzle definition or already-discovered `<solutions>`:
  - `engine` (required): non-empty opaque solver/engine/version/fingerprint identifier.
  - `rotationMode` (optional): `"off" | "fast" | "balanced" | "slow" | "mixed"` — the rotation mode the paused search ran with (`"mixed"`: runs with different modes, so it continues in none). A program continues the search only with the same mode. Omitted when unknown. When present, `<solveStatus turns>` must be present and agree: `"false"` exactly when the mode is `"off"`. Like the rest of `<resume>`, these names belong to the program that wrote them, not to the puzzle.
  - `<state>` (optional): opaque engine search state text (may be omitted if assembly enumeration finished and only `<pending>` disassembly items remain).
  - `<pending>` (optional, non-empty when present): one or more `<item><assembly>…</assembly></item>` elements found before pause and awaiting disassembly.
  - At least one of `<state>` or `<pending>` MUST be present.
  - **Elapsed time:** BurrTools counts whole seconds; it reads a fractional `elapsedSeconds` rounded to the nearest second.
  - **Compatibility contract:** `<resume>` carries no cross-solver, cross-version, or cross-machine guarantee; an unusable `<resume>` is rejected cleanly when continuing the search without preventing the file from loading.

---

### 3.8 Assemblies, Placements & Turns (`<assembly>`, `<place>`)

```xml
<!-- Finite-turn grid (bricks, triangular-prism, rhombic-tetrahedra, octahedral-tetrahedra) -->
<assembly>
  <place id="p1"   part="p1" rot="id"   t="0 0 0"/>
  <place id="p2.1" part="p2" rot="z90"  t="2 1 0"/>
  <place id="p2.2" part="p2" rot="x180" t="0 3 1"/>
</assembly>

<!-- Spheres grid (symbolic cubic turn name or primitive integer quaternion) -->
<assembly>
  <place id="p1" part="p1" rot="id"      t="0 0 0"/>
  <place id="p2" part="p2" rot="2 1 1 0" t="1 1 0"/>
</assembly>
```

#### `<place>` Rules
- `<assembly>` MUST contain at least one `<place>`.
- `id` (required): Unique placed-piece ID within this `<assembly>`. Every `<disassembly>` for this solution references pieces by these exact IDs. (Convention: `p1` when `max == 1`; `p2.1`, `p2.2`, … for multi-copy parts.)
- `part` (required): References `<part id="…">` in the enclosing `<problem>`.
- Unplaced copies of range parts are simply omitted (no `x` placeholders).
- `t` (required): 3-integer lattice translation vector `tx ty tz` in $\mathbb{Z}^3$.
- **`rot` (required — unified orientation attribute):**
  - On finite-turn grids: accepts either a symbolic turn name from the grid's normative turn table below, or an equivalent primitive integer quaternion `w x y z` (canonicalised to the symbolic name on write).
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
> Symbolic tokens add ~2–4 bytes per `<place>` before gzip (negligible after compression) and make every file self-documenting, hand-editable, and completely decoupled from internal C++ tables.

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
</solution>
```

- `assemblySeq`, `solutionSeq`: optional **1-based** 64-bit unsigned discovery numbers (`>= 1`; omitted if unset).
- Child order: `<clearance>?`, `<assembly>`, `(<disassembly> | <disassemblySummary>)?` (so `<assembly>` placed-piece IDs are always defined before `<disassembly>` references them).
- `<clearance>` (optional): physical feasibility interval bounds for this solution. Contains `<play>?` and `<bevel>?` (at least one required when `<clearance>` is present):
  - `<play lower="…" upper="…" atBevel="…"/>`: disassemblable at play `upper`, infeasible below `lower`, evaluated at bevel `atBevel`. Validates `0 <= lower <= upper < 1` and `atBevel >= 0`.
  - `<bevel lower="…" upper="…" atPlay="…"/>`: disassemblable at bevel `upper`, infeasible below `lower`, evaluated at play `atPlay`. Validates `0 <= lower <= upper < 0.5` and `0 < atPlay < 1`.
- At most one of `<disassembly>` or `<disassemblySummary>` may appear:
  - Omitting both means disassembly was not computed or not stored.
  - An empty `<disassembly/>` or `<disassemblySummary/>` denotes a verified **0-move** disassembly (valid only when the assembly contains a single placed piece or all placed pieces belong to one indivisible `<group>`).

#### `<disassembly>`: Binary Tree of Stages

A non-trivial `<disassembly>` contains a single root `<stage>` whose `pieces` lists all placed piece IDs from `<assembly>` (or `<disassembly/>` with no `<stage>` for a 0-move single-piece/single-group solution):

```xml
<disassembly>
  <stage pieces="p1 p2 p3 p4">
    <slide pieces="p2" dn="1 0 0"/>
    <turn pieces="p3" axis="z" pivot="1.5 2.5" angle="90"/>
    <exit pieces="p1 p3" dn="0 0 1"/>
    <!-- at most one child stage per part: the exit's pieces, the rest -->
    <stage pieces="p1 p3"> ... </stage>
    <stage pieces="p2 p4"> ... </stage>
  </stage>
</disassembly>
```

1. **Piece scope:** A `<stage>` takes $\ge 2$ placed pieces (`pieces`) apart into two parts. The root's `pieces` are all `<place>` ids.
2. **Initial pose:** at the root every piece starts at its `<assembly>` placement; in a child stage every piece starts where it was just before its parent's `<exit>`.
3. **Moves:** zero or more `<slide>`, `<turn>`, and `<step>` elements, one after the other. Each `<slide>` or `<turn>` moves the pieces it names (distinct pieces of the stage, not all of them); the others stay. A `<step>` groups 2 or more simultaneous `<slide>` sub-moves whose `pieces` sets are pairwise disjoint (and whose union is a proper subset of the stage's pieces), representing one coordinated translation step. (Simultaneous turns, or a turn coordinated with a slide, in `<step>` are not supported in version 3 and are tabled for a later format version, section 3.10.) No piece is pinned: a move names the pieces that move. (An animation player chooses the camera frame, e.g. keeping the heaviest part still.)
4. **Separation:** exactly one `<exit pieces="…" dn="…"/>` after the moves: its pieces leave along the lattice vector `dn`; the rest of the stage (non-empty) stays. These are the stage's two parts. Only the direction counts, so `dn` is **primitive**: the greatest common divisor of its three components is 1 (`0 0 1`, never `0 0 2`). Every grid of version 3 has the lattice $\mathbb{Z}^3$, so this is the same rule on all of them.
5. **Children:** at most one child `<stage>` per part, its `pieces` equal to that part. A part of $\ge 2$ pieces without a child stage is not taken apart further. A solver stops there when the pieces form one indivisible group (all their parts share a `<group>` id), but a reader does not check that: the groups may have been edited after the search.
6. **Depth:** stages nest at most 1000 levels deep, the root counted (so do the `<node>`s of a `<disassemblySummary>`). Readers go down the tree recursively; a real disassembly, which splits off at least one piece at each level, stays far below.

##### `<slide pieces="…" dn="dx dy dz"/>`
Translates `pieces` by the non-zero lattice vector `dn` (linearly over the move). Here the length counts: one `<slide>` is one move however far it goes.

##### `<turn>` — Planar Axial Rotation Move
```xml
<!-- Pure 90-degree turn (<waypoints> omitted) -->
<turn pieces="p2" axis="z" pivot="1.5 2.5" angle="90"/>

<!-- Planned turn with explicit polyline -->
<turn pieces="p2 p3" axis="z" pivot="2 1" angle="-90">
  <waypoints>
    0 0 0
    -5.625 0.014644660940672622 0
    -90 0 0
  </waypoints>
</turn>
```
Version 3 turns are quarter turns on the `bricks` grid that are symmetries of the grid, so the turned pieces end on the lattice and every later move, exit and child stage stays a lattice motion. (Other angles, other pivots and turns on the other grids are tabled, section 3.10.)
- `pieces` (required): the pieces that turn.
- `axis` (required): `"x" | "y" | "z"`.
- `pivot` (required): two numbers `u v` in physical grid units in the right-handed in-plane frame: `x` → `(y, z)`, `y` → `(z, x)`, `z` → `(x, y)`. Cell `n`'s centre is at `n`, so the pivot is a cube centre (two integers, `1 2`) or a cube corner (two halves, `1.5 2.5`); anything else (`1.5 2`, an edge's midpoint) is an error, since a quarter turn about it leaves the pieces half a cell off the grid.
- `angle` (required): `90` or `-90`: the right-handed rotation of `pieces` about `axis`, in degrees.
- `<waypoints>` (optional): whitespace-separated sequence of $\ge 2$ triples `theta du dv` (`theta` in degrees like `angle`, shifts in physical grid units) applied to `pieces`: rotate by `theta` about the pivot, then shift by `(du, dv)`; with equal parameter time per segment. The first triple is exactly `0 0 0` and the last exactly `angle 0 0` (degrees keep both ends exact numbers). When omitted, the pure turn `(0, 0, 0) → (angle, 0, 0)`.

#### `<disassemblySummary>` (Replacing `<separationInfo>`)

When the moves are dropped, the tree's shape and move counts are kept, each child naming the part of its parent's separation it describes (or empty `<disassemblySummary/>` for a 0-move solution):

```xml
<disassemblySummary>
  <node moves="5" rotations="1">
    <node part="exit" moves="2"/>
    <node part="rest" moves="1"/>
  </node>
</disassemblySummary>
```

- `moves` (required): the stage's moves including its exit ($\ge 1$).
- `rotations` (optional, default `"0"`): the moves that are turns ($\le$ `moves - 1`). A writer always knows it: it is counted when the moves are dropped.
- `part` (required on every node but the root): `"exit"` (the pieces that left) or `"rest"` (those that stayed); at most one child per part.

### 3.10 Tabled for Later Versions

Not in version 3, because nothing writes them yet; each comes with the version that first writes it, and is specified when a program produces and tests it:

- Simultaneous turns in `<step>` (or a `<turn>` coordinated with a `<slide>`), continuous 6-DOF motion (`<path>` with keyframed poses), exits in non-lattice directions, and separations into more than two parts.
- Turns other than quarter turns about cube centres and corners on `bricks`, and turns on the other grids.
- Further grids (`hexagonal-prism`, `cairo-prism`, cylindrical and helical grids) and extensible `<workspace><param>` keys beyond `box`.
- Puzzle metadata `<meta><title>`, `<meta><author>`, and colour labels (`<color name="…">`) — deferred until `puzzle_c` stores them.
- Discovery numbers of the paused search (`<resume nextSeq>`, `<pending><item assemblySeq>`) — deferred until BurrTools keeps them with the search state.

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
  <burrtools version="3">
    <meta>
      <generator name="BurrTools" version="0.9.0"/>
      <comment popup="false">Requires one 90-degree turn to disassemble.</comment>
    </meta>

    <grid id="bricks"/>

    <colors>
      <color id="c1" rgb="#d9534f"/>
    </colors>

    <shapes>
      <shape id="s1" name="Frame" weight="2">
        <workspace n="0 0 0" size="3 3 2"/>
        <cell n="0 0 0"/>
        <cell n="1 0 0"/>
        <cell n="2 0 0"/>
        <cell n="0 1 0"/>
        <cell n="1 1 0"/>
        <cell n="2 1 0"/>
        <cell n="0 2 0"/>
        <cell n="1 2 0"/>
        <cell n="2 2 0"/>
        <cell n="0 0 1"/>
        <cell n="2 0 1"/>
        <cell n="0 2 1"/>
        <cell n="2 2 1"/>
      </shape>
      <shape id="s2" name="Spinner">
        <cell n="0 0 0" color="c1"/>
        <cell n="1 0 0" color="c1"/>
        <cell n="1 1 0" color="c1"/>
      </shape>
      <shape id="s3" name="Goal">
        <cell n="0 0 0" state="variable"/>
        <cell n="1 0 0" state="variable"/>
        <cell n="2 0 0" state="variable"/>
        <cell n="0 1 0" state="variable"/>
        <cell n="1 1 0" state="variable"/>
        <cell n="2 1 0" state="variable"/>
        <cell n="0 2 0" state="variable"/>
        <cell n="1 2 0" state="variable"/>
        <cell n="2 2 0" state="variable"/>
        <cell n="0 0 1" state="variable"/>
        <cell n="1 0 1" state="variable"/>
        <cell n="2 0 1" state="variable"/>
        <cell n="0 1 1" state="variable"/>
        <cell n="1 1 1" state="variable"/>
        <cell n="2 1 1" state="variable"/>
        <cell n="0 2 1" state="variable"/>
        <cell n="1 2 1" state="variable"/>
        <cell n="2 2 1" state="variable"/>
      </shape>
    </shapes>

    <problems>
      <problem id="prob1" name="Main">
        <physicalModel play="0.0126" bevel="0.032"/>
        <result shape="s3"/>
        <parts>
          <part id="p1" shape="s1" count="1"/>
          <part id="p2" shape="s2" count="1"/>
        </parts>
        <results>
          <solveStatus state="solved" assemblies="1" solutions="1" elapsedSeconds="0.042" turns="true"/>
          <solutions>
            <solution assemblySeq="1" solutionSeq="1">
              <clearance>
                <play lower="0.0085" upper="0.0091" atBevel="0.032"/>
                <bevel lower="0.024" upper="0.0245" atPlay="0.0126"/>
              </clearance>
              <assembly>
                <place id="p1" part="p1" rot="id"  t="0 0 0"/>
                <place id="p2" part="p2" rot="z90" t="1 0 1"/>
              </assembly>
              <disassembly>
                <stage pieces="p1 p2">
                  <turn pieces="p2" axis="z" pivot="1.5 1.5" angle="90">
                    <waypoints>
                      0 0 0
                      45 0.02 0.02
                      90 0 0
                    </waypoints>
                  </turn>
                  <exit pieces="p2" dn="0 0 1"/>
                </stage>
              </disassembly>
            </solution>
          </solutions>
        </results>
      </problem>
    </problems>
  </burrtools>
</puzzle>
```

### 4.2 Spheres (Symbolic Cubic Turns & Primitive Integer Quaternions)

```xml
<grid id="spheres"/>
<!-- ... -->
<assembly>
  <place id="p1" part="p1" rot="id"      t="0 0 0"/>
  <place id="p2" part="p2" rot="3 1 1 1" t="2 0 1"/> <!-- 60° turn in (111) layer -->
  <place id="p3" part="p3" rot="3 0 0 1" t="0 2 0"/> <!-- non-120 spread-piece turn (cos θ = 4/5) -->
</assembly>
```

---

## 5. Validation, Migration & Architecture

### 5.1 Strict Validation Invariants

Every v3 reader MUST enforce:
1. **Strict numeric parsing (`std::from_chars`):** No `atoi`, no leading `+` on numbers, no trailing garbage, no overflow, no `NaN` or `Inf`.
2. **Referential integrity:** Every `color`, `shape`, `part`, and `piece` ID must resolve to a defined ID in its enclosing scope; duplicate IDs in the same scope are rejected.
3. **Geometry invariants:** Every `n`, `t`, `dn`, and `size` is a 3-tuple; every emitted `k` is in `[0, K)`; no cell appears twice in a `<shape>`; `rot` belongs to the enclosing grid's turn group; sphere `q` is non-zero, primitive, and canonical-sign.
4. **Problem invariants:** `<results>` carries no `version` attribute and, when present, is non-empty. `<resume rotationMode>` requires `<solveStatus turns>`, `"false"` exactly for `"off"`. Fixed `<part count="N">` has `N >= 1`; ranged `<part min="M" max="N">` has `0 <= M < N`; `<assembly>` placed-copy counts satisfy `count <= max`. They may be below `min`: released files hold such solutions (a problem edited after its search), and a reader keeps them.
5. **Disassembly invariants:**
   - Empty `<disassembly/>` or `<disassemblySummary/>` is valid only when the assembly contains a single placed piece or all placed pieces belong to one indivisible `<group>`.
   - Every `<stage>` has at least 2 distinct pieces, zero or more `<slide>`/`<turn>`/`<step>` moves and exactly one `<exit>`.
   - Every move's and the exit's pieces are distinct pieces of the stage, not all of them; every `<step>` contains at least 2 `<slide>` sub-moves with pairwise disjoint `pieces` sets whose union is a proper subset of the stage's `pieces`; a slide's `dn` is non-zero, an exit's `dn` is primitive (gcd 1).
   - `<turn>` is on `bricks`, its `angle` is `90` or `-90` and its `pivot` two integers or two halves; when `<waypoints>` is present, it starts at exactly `0 0 0`, ends at exactly `angle 0 0`, and has finite bounded shifts/angles.
   - Every child `<stage>`'s `pieces` equals the exit's pieces or the rest, at most one each; a part of several pieces without a child `<stage>` is not taken apart further, whatever the problem's groups are now.
   - In `<disassemblySummary>`, every `<node>` satisfies `rotations <= moves - 1`; children carry distinct `part`s, the root none.
6. **Shapes:** a `<workspace>` contains all of its shape's cells; only `<param name="box" .../>` is valid in v3, and its `value` is three positive integers.

### 5.2 Codebase & Storage Architecture

- **v1–v2 compatibility:** Released v1–v2 files continue to be read (and v2 files written when `puzzleSaveFormat_e::V2` or `Auto` without `needsV3`) by the existing v1/v2 reader and writer in `src/lib/puzzle.cpp`.
- **v3 codec and bridge (`src/lib/io/`):**
  - `xmpuzzle_v3_model.h` — value-type C++20 structs representing the complete v3 document (`Document`, `Meta`, `GridId`, `PhysicalModel`, `Color`, `Shape`, `Workspace`, `ShapeCell`, `Problem`, `Part`, `PartGroup`, `ColorRule`, `SolveStatus`, `Resume`, `PendingItem`, `Solution`, `Clearance`, `PlayBound`, `BevelBound`, `Assembly`, `Place`, `Disassembly`, `Stage`, `Step`, `Slide`, `Turn`, `Exit`, `DisassemblySummary`, `SummaryNode`) and the symbolic turn tables ($O$ and $D_6$).
  - `xmpuzzle_v3.{h,cpp}` — strict `pugixml`-based v3 reader/writer supporting standalone `<burrtools version="3">` and v2-wrapped `<puzzle version="2">` files, format detection (`v3::detect`), full validation against §5.1, and chunked streaming of `<solutions>` on both read (`readStreaming`) and write (`writeStreaming`).
  - `v3_grids.{h,cpp}` — normative grid geometry (Appendix A) for `bricks`, `triangular-prism`, `rhombic-tetrahedra`, `octahedral-tetrahedra`, and `spheres`.
  - `xmpuzzle_v3_bridge.{h,cpp}` — converts between `puzzle_c` and `v3::Document` (`toV3`, `fromV3`, `writeV3`, `loadStreaming`), mapping all five grids, preserving shapes' editor coordinates (absorbing `voxel_c` hotspots into `t`), mapping `stateRotation_t` and `<disassemblySummary>`, and keeping `<resume>` search state and `<pending>` stash items across v3 saves and loads.
- **Performance & size:**
  - A shape's payload grows with its number of cells, one `<cell>` each, not with its bounding box: sparse shapes on non-cubic grids no longer pay for the unused positions of dense embedded boxes.
  - Delta `<slide>` steps shrink disassembly payloads compared to repeating `<dx><dy><dz>` for every piece in every state, and pure turns omit `<waypoints>` completely.
  - Gzip compression reduces repetitive XML tag overhead (`<cell>`, `<place>`, `<slide>`) to a few bytes per element.
  - Streaming `<solutions>` on read and write avoids buffering an entire XML DOM for large solution sets.

### 5.3 Summary: Legacy Flaws Addressed

| Legacy Mistake | v3 Solution |
|---|---|
| Opaque integer grid types (`0..10`) | Stable string `<grid id="…">` |
| Dense embedded boxes wasting 80–89% space | Sparse `(n, k)` `<cell>`s directly inside `<shape>` |
| Hotspot `hx,hy,hz` coupling shapes to assemblies | Eliminated; exact `(g, t)` placement semantics |
| 63-colour cap & colour ID off-by-one bug | Explicit IDs (`c1..`), `#RRGGBB`, no colour limit |
| Positional shape/piece IDs & `x` placeholders | Explicit `id`s on shapes, parts, placed pieces; unplaced copies omitted |
| 8-bit turn indices (`TND = 255`) | Explicit symbolic `rot` names + primitive integer quaternions in `rot` for spheres |
| `0xFFFFFFFF` sentinels & 32-bit `atoi` truncation | Omitted optional elements/attributes, 64-bit counters, `from_chars` |
| `<shapes>` inside `<problem>`, `<bitmap>` for pairs | `<parts><part>`, `<colorRules><allow>` |
| Dual group encoding, split resume state | One `<group>` syntax inside `<part>`; isolated `<resume>` block |
| `±20000` sentinel destroying oblique removal directions | Explicit `<exit dn="…"/>` |
| Unlabelled `left`/`removed` summary children | `<node part="exit\|rest">` |
| `piece 0` inversion hack | Unpinned `<slide>`/`<turn>` naming the pieces that move |
| Cryptic off-by-one `<separationInfo>` | Labelled binary `<disassemblySummary><node part="…" moves="…" rotations="…">` |
| Single-space parsers & raw crash in BurrTools ≤ 0.8 | Whitespace-insensitive XML 1.0 embedded in issue #218 v2 shell |

---

## 6. Implementation Decisions & Notes

### 6.1 Implementation Decisions

| Topic | Decision |
|---|---|
| **Architecture** | Dedicated standalone v3 C++20 data model structs + strict `pugixml` v3 XML codec in `src/lib/io/`, bridged to `puzzle_c::load` / `puzzle_c::save` via `xmpuzzle_v3_bridge`. |
| **Legacy v1–v2 files** | Continue to be read by the existing v1/v2 reader in `src/lib/puzzle.cpp`; provisional unreleased `<puzzle version="3">` is dropped per [`llm_docs/compatibility.md`](../llm_docs/compatibility.md). |
| **Default write trigger (`Auto`)** | `puzzleSaveFormat_e::Auto` (default `puzzle_c::save(path)`) writes v3-in-v2 **only** when a puzzle has rotation moves (in a disassembly or a summary) or measured clearance (`needsV3`; custom `rotationModel` alone stays on v2). |
| **Explicit Save as v3** | `puzzle_c::save(path, puzzleSaveFormat_e)` (`Auto`, `V2`, `V3`), `puzzle_c::saveV3(path)`, and `--v3` alongside `-w` in `burrTxt`, supporting every grid of section 3.3. |
| **Non-brick grids** | `v3_grids.{h,cpp}` and `xmpuzzle_v3_bridge.{h,cpp}` implement the normative `(n, k)` lattice basis and cell-kind numbering tables in Appendix A and the exact grid mapping in A.4. |
| **Shape coordinates on save** | Preserve shapes' editor `(x, y, z)` coordinates on save (absorbing `voxel_c` hotspot `(hx, hy, hz)` into assembly `t`). On load into `voxel_c`, shift only if a shape contains negative coordinates (absorbing the shift into `t`). |
| **Turn encoding** | Symbolic `rot` tokens (`id`, `z90`, `xy180`, `f0`, …) for finite-turn grids, and primitive integer quaternions `rot="w x y z"` (or cubic `O` tokens) for `spheres`. |
| **v2 envelope `<comment popup="">`** | Canned upgrade notice (free of `@` and `%`), plus — when `<meta><comment>` is non-empty — a `--- Puzzle description ---` divider and sanitized copy of `<meta><comment>` with `@` and `%` stripped. |
| **`<meta>` fields on `puzzle_c`** | `puzzle_c` stores `comment`, `commentPopup`, and the generator's name and version (`writerName`, `writerVersion`); on save the bridge writes `<generator name="BurrTools" version="…"/>` and `<comment>`. |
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

- **Shape boxes:** brick shapes keep their editor box as `<workspace n size>`; the other grids keep it as `<workspace><param name="box">` (BurrTools' voxels), and a loaded shape's box is that box, grown where the cells reach beyond it, else the cells' extent from the origin (shifted by whole grid periods when a coordinate is negative). Hotspots are not stored; loaded shapes keep the default hotspot.
- **Legacy removals:** released files from before 0.8 moved removed pieces by ±10000/±30000 rather than 20000 × direction. The bridge recovers the direction from the sign (as the animation does) and scales it to the smallest lattice translation; every exit is written primitive.
- **Legacy text:** comments and names that are not UTF-8 are taken as Latin-1 (older versions wrote the platform encoding) and converted; control characters XML forbids are dropped. The reader rejects text that is not valid XML 1.0 UTF-8.
- **Rotation mode:** `problem_c`'s rotation mode is written as `<solveStatus turns>` (`"false"` for `off`) and, with a paused search, as `<resume rotationMode>`. Loading sets the mode from `<resume rotationMode>`, else to `off` for `turns="false"`, else leaves it unknown.
- **Turns in memory:** `master` keeps a stage's first piece in place during a turn (`stateRotation_t::inverse`). `toV3` names the pieces that follow the certified polyline (the others when inverted) and tracks the resulting frame change for later steps; `fromV3` turns a `<turn>` that moves the stage's first piece back into the inverted form. Slides and exits are stored as they are (older files move any piece).
- **Path families:** v3 stores polylines. A pure turn is written without `<waypoints>` and loads as `PATH_PURE`; every other path loads as `PATH_PLANNED` with the same polyline: the shifts bit for bit, the angles converted between `master`'s radians and the file's degrees (within about $10^{-16}$, far below any play; the ends are exact).
- **Summaries:** `master`'s left and removed parts are written as `part="rest"` and `part="exit"`. `separationInfo_c` counts each node's turns when a disassembly is reduced to its summary, so `rotations` is always the real count; a summary with turns makes the file v3. (Summaries from released v1–v2 files have no turns.)
- **Limits of BurrTools, not of the format.** It refuses a valid file that needs more, by name ("this program can not handle …"); another program may read it. A shape at most 4096 cells along an axis and $2^{30}$ voxels; a piece placed at most 30000 cells from the origin, and moved at most $2^{26}$ cells in a disassembly; an exit direction at most 10000 cells long; at most 10000 pieces in a problem, 65535 copies of a part, 65535 piece groups, 63 colours; a hole limit and sequence numbers below $2^{32}$; play at least 0.001, and a physical model only on `bricks`; turns only quarter turns about a cube centre or corner on `bricks`, one piece group at a time.
- **Older files moving every piece at once** (both halves apart): the move is written relative to the stage's first piece; a step moving pieces in several directions is refused rather than written wrongly.
- **Groups:** the "indivisible group" rule for 0-move disassemblies is: all pieces' parts share one group id. A part without a child `<stage>` needs no such group, since a problem's groups can be edited after its search and the solutions are kept. Counts are not checked (`master`'s disassembler does not check them either when it stops at a group).
- **Parts with a maximum of 0** (which `master`'s editor removes) are not written.
- **Validation:** the writer validates before writing, so it never produces a file the reader refuses.
- **Example check:** `test_burrtools "[.v3dump]"` writes every example puzzle and a feature document as v3 into `<temp>/burrtools-v3-examples`; all validate with `jing -c` against the `.rnc`.

