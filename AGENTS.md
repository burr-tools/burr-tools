This repository contains **BurrTools**, an application for designing, solving, and analyzing 3D interlocking burr puzzles.
It is written in C++20 and built with Meson. Its GUI, `burrtools`, is Qt 6 Quick (`src/qtgui`, on the toolkit-free `src/uicore`). The older FLTK GUI (`src/gui`) is still shipped beside it as `burrtools-legacy`.

## Build System & Common Commands

Use [`just`](justfile) to execute tasks. Do not invoke ad-hoc build steps when a target exists in the `justfile`. Run bare `just` for the authoritative, up-to-date recipe list.

For targeted information, consult these:

`llm_docs/coverage_tests.md` -- coverage and test suite docs
`llm_docs/architecture.md` -- code architecture


## Rules

1. **Assertions:** use `bt_assert(cond)` (`src/lib/bt_assert.h`) for runtime checks. It vanishes under `NDEBUG`, so the expression must be side-effect-free; use `bt_assert2` for mutating checks. Never use assert macros for control flow: validation callers rely on throws unconditionally via `bt_te()`.
2. **Third-party code:** never edit `subprojects/` or `src/lua/`; keep tools and regexes ignoring them.
3. **Tests** live in `test/` (Catch2 v3). Tests asserting debug-only behavior (`bt_assert` throwing, `assert_log`, bounds checks) need `#ifndef NDEBUG` (CI also tests release). Precedent: `test_halfedge.cpp`.
4. **UI work happens in the Qt GUI only.** `src/gui` is frozen: no new features there, no changes to how it looks or behaves, no porting of Qt GUI improvements to it. Touch it only to keep it building after a change in the code it shares, or to fix a crash or the loss of a user's data. A request about "the GUI", a dialog or the 3D view means the Qt GUI unless it says legacy.
5. **Verify** with `just build` and `just test`; leave the rest to CI.

## Consult when the task touches...

- Solver threads, shared solver state, or solver tests -> `llm_docs/solver_rules.md`
- File formats, saved search state, CLI/API changes -> `llm_docs/compatibility.md`
- The GUI (`src/qtgui/`, QML) -> `src/qtgui/AGENTS.md`, an index into `llm_docs/qt_gui_*.md`
- Toolkit-free UI logic (`src/uicore/`) -> `src/uicore/AGENTS.md`, an index into `llm_docs/uicore_*.md`
- The legacy FLTK GUI (`src/gui/`; frozen, rule 4) -> `llm_docs/fltk_gui.md`
- Release packages, the static Qt they link -> `BUILD.md`, "The release build", and `llm_docs/ci_gates.md`
- A new `BURRTOOLS_*` env var -> `llm_docs/qt_gui_rules.md`
- Performance work, benchmarks, solver env-var toggles -> `llm_docs/benchmarking.md`
- CI failures, SIMD/intrinsics, TSan, `spec/` TLA+ models, `src/lib` pool/budget headers -> `llm_docs/ci_gates.md`
- What to run before pushing/opening a PR (restacks, `just test-regression`) -> `llm_docs/verification.md`
