# BurrTools Task Runner (just)

# Default recipe: list available recipes
default: help

# List all available recipes
help:
    @just --list

# Configure Meson build directory if not already set up
setup:
    @if [ ! -d "build" ]; then meson setup build; fi

# Reconfigure existing Meson build directory
reconfigure:
    meson setup --reconfigure build

# Build BurrTools binaries with Ninja
build: setup
    ninja -C build

# Clean build artifacts
clean:
    ninja -C build clean

# Delete build directory and rebuild from scratch
rebuild:
    rm -rf build
    meson setup build
    ninja -C build

# Run the fast test suite (everything but the stress cases)
test: build
    meson test -C build --suite fast --print-errorlogs

# Run only the slow/stress cases
test-slow: build
    meson test -C build --suite slow --print-errorlogs

# Run every test, fast and slow. This is what CI runs.
# Named suites rather than "everything", so a vendored subproject's own test
# suite (libpng ships one) cannot gate this project's CI.
test-all: build
    meson test -C build --suite fast --suite slow --print-errorlogs

# Run Python wrapper test suite
test-py: build
    PYTHONPATH=build python3 -m unittest discover -s test/python -v

# Run regression test comparing burrTxt and burrTxt2 against known-good 0.7.1 release output
test-regression: build
    python3 test/test_examples_regression.py

# Run fast static analysis (cppcheck) on BurrTools source files
#
# Every suppression here is scoped to third-party or system code. Deliberately
# absent are blanket `--suppress=syntaxError` / `--suppress=unknownMacro`: those
# hide cppcheck *parse* failures anywhere in the tree, so a file cppcheck can no
# longer parse reports zero warnings and sails through the --error-exitcode=1
# gate below -- precisely the failure that gate exists to catch. Should a single
# file ever genuinely need one, use an inline `// cppcheck-suppress <id>` comment
# (--inline-suppr is on) instead of re-adding a global suppression.
#
# Also absent is `--suppress="*:*test*"`: as a substring glob it matches any path
# merely containing "test", not the test directory; `-i test` above already
# excludes that directory, so don't add it back.
#
# Which findings cppcheck reports depends on its version: CI installs Ubuntu's
# cppcheck while macOS developers get Homebrew's newer one, and a newer release
# can flag code an older one passes. The version is printed first so a local
# failure that CI doesn't reproduce can be traced to the checker.
#
# Where Qt is found the build has the Qt GUI: --library=qt teaches cppcheck
# Qt's macros (Q_PROPERTY, QT_CONFIG, ...), `-i build` skips what moc and
# qmlcachegen generate, and the framework glob covers macOS Qt's headers
# (Homebrew's and the official), which /usr/include does not.
check-cppcheck: setup
    @cppcheck --version
    cppcheck --project=build/compile_commands.json \
             -i subprojects \
             -i src/lua \
             -i test \
             -i build \
             --library=qt \
             --suppress="*:*subprojects*" \
             --suppress="*:*src/lua*" \
             --suppress="*:*/usr/include/*" \
             --suppress="*:*/Qt*.framework/*" \
             --suppress="preprocessorErrorDirective:*python*" \
             --suppress="preprocessorErrorDirective:*qt6*" \
             --enable=warning,performance,portability \
             --inline-suppr \
             --error-exitcode=1 \
             --quiet \
             -j$(getconf _NPROCESSORS_ONLN)

# Run clang-tidy across BurrTools source files (excluding subprojects and lua)
#
# Homebrew's llvm is keg-only, so its run-clang-tidy and clang-tidy are not on
# PATH. When run-clang-tidy isn't found on PATH, the recipe looks in the llvm
# keg, and passes the clang-tidy next to it explicitly, since run-clang-tidy
# otherwise searches PATH for clang-tidy too.
check-tidy pattern="burr-tools/src/(?!lua/).*": setup
    #!/usr/bin/env bash
    set -euo pipefail
    tidy=$(command -v run-clang-tidy || true)
    if [ -z "$tidy" ] && command -v brew >/dev/null; then
        keg_tidy="$(brew --prefix llvm)/bin/run-clang-tidy"
        if [ -x "$keg_tidy" ]; then tidy=$keg_tidy; fi
    fi
    if [ -z "$tidy" ]; then
        echo "error: run-clang-tidy not found on PATH or in Homebrew's llvm keg." >&2
        echo "Install it with 'brew install llvm' (macOS) or 'apt-get install clang-tidy' (Linux)." >&2
        exit 1
    fi
    args=(-p build)
    sibling="$(dirname "$tidy")/clang-tidy"
    if [ -x "$sibling" ]; then args+=(-clang-tidy-binary "$sibling"); fi
    exec "$tidy" "${args[@]}" "{{pattern}}"

# Run Clang Static Analyzer (scan-build) and output report
check-scan: setup
    ninja -C build scan-build

# Build with GCC -fanalyzer static analysis enabled
check-analyzer:
    @if [ ! -d "build-analyzer" ]; then meson setup build-analyzer -Dcpp_args="-fanalyzer" -Dc_args="-fanalyzer"; fi
    ninja -C build-analyzer

# Run default static check (cppcheck)
check: check-cppcheck

# Run full static check suite (cppcheck + clang-tidy)
check-all: check-cppcheck check-tidy

# Pinned TLA+ tools (SANY, TLC, PlusCal translator) for the protocol models
# in spec/. Pinned so model-checking results reproduce across machines.
# Jar lives in build-tla/ (matched by the build-*/ gitignore), never in git.
tla_jar := "build-tla/tla2tools.jar"
tla_version := "1.7.4"

# Fetch the pinned TLA+ tools jar (fail loudly on HTTP errors and never
# leave a half-downloaded jar behind: without -f curl exits 0 on a 404
# and the error page would be cached as the jar).
spec-tools:
    @mkdir -p build-tla
    @if [ ! -f "{{tla_jar}}" ]; then curl -fsSL -o "{{tla_jar}}.part" "https://github.com/tlaplus/tlaplus/releases/download/v{{tla_version}}/tla2tools.jar" && mv "{{tla_jar}}.part" "{{tla_jar}}"; fi

# Guard against pcal.trans silently truncating the algorithm on brace
# imbalance: every declared PlusCal process must appear in the generated
# translation. A stray `};` once dropped 3 of 4 processes while TLC stayed
# green on the worker-only remainder, so this runs inside spec-check.
spec-lint:
    #!/usr/bin/env bash
    set -euo pipefail
    mkdir -p tmp-tla
    for m in spec/AssemblyPool spec/DisasmPool spec/Pipeline; do
      awk '/BEGIN TRANSLATION/{f=1} f{print} /END TRANSLATION/{f=0}' "$m.tla" > tmp-tla/trans.chk
      grep -oE 'process \([A-Za-z_][A-Za-z0-9_]*' "$m.tla" | sed -E 's/.*\(//' | sort -u |
        while read -r p; do
          grep -qw "$p" tmp-tla/trans.chk || { echo "spec-lint: process '$p' missing from translation in $m"; exit 1; }
        done
    done
    rm -f tmp-tla/trans.chk

# Translate the PlusCal protocol models and model-check them with TLC.
# AssemblyPool (uncapped + forced-parking), DisasmPool (normal + tight),
# Pipeline (minimal + wide + wide with two disassemblers) contention.
# All three translate first, then one lint pass covers them all, then the
# seven TLC configs run. The ND=2 Pipeline model takes ~2 min; everything
# else is seconds to ~2 min.
spec-check: spec-tools
    java -cp "{{tla_jar}}" pcal.trans spec/AssemblyPool.tla && rm -f spec/AssemblyPool.old
    java -cp "{{tla_jar}}" pcal.trans spec/DisasmPool.tla && rm -f spec/DisasmPool.old
    java -cp "{{tla_jar}}" pcal.trans spec/Pipeline.tla && rm -f spec/Pipeline.old
    just spec-lint
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/AssemblyPool.cfg spec/AssemblyPool
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/AssemblyPoolLowBudget.cfg spec/AssemblyPool
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/DisasmPool.cfg spec/DisasmPool
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/DisasmPoolTight.cfg spec/DisasmPool
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/Pipeline.cfg spec/Pipeline
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/PipelineWide.cfg spec/Pipeline
    java -cp "{{tla_jar}}" tlc2.TLC -workers 4 -config spec/PipelineWideND2.cfg spec/Pipeline

# Configure the coverage build directory if not already set up
setup-cov:
    @if [ ! -d "build-cov" ]; then meson setup build-cov -Db_coverage=true; fi

# Shared gcovr options, used by both `coverage` and `coverage-html` so the two
# recipes can never silently drift and report different numbers. Excluding
# build-cov/subprojects skips walking vendored coverage data the filters would
# discard anyway (~44s saved); it must not change the reported TOTAL.
# The assembler's worker threads race on gcov's counters, which newer gcc
# (15) can report as negative hits (gcc bug 68080); gcovr counts those lines
# as not run and warns, rather than failing the whole report.
gcovr_base := "--root . " + \
    "--exclude 'src/lua/' " + \
    "--gcov-ignore-parse-errors=negative_hits.warn_once_per_file " + \
    "--exclude-directories 'build-cov/subprojects' " + \
    ( if os() == "macos" { '--gcov-executable "xcrun llvm-cov gcov"' } else { "" } )

# What is measured, reported as one figure per area. The library is the
# canonical figure compared across pull requests; the redesigned GUI's two
# layers stand beside it. The GUI suites run library code too, so the
# library's figure is taken from the library's own tests alone, before they
# run (_coverage-tests) -- adding them never shifts the library's number.
# src/qtgui counts its C++ only: QML is not compiled code gcov sees.
gcovr_lib := "--filter 'src/lib/' --filter 'src/tools/' --filter 'src/halfedge/'"
gcovr_uicore := "--filter 'src/uicore/'"
gcovr_qtgui := "--filter 'src/qtgui/'"

# Build the coverage build and run the suites that feed it: test_burrtools
# (the library and, as its [ui] cases, src/uicore), then the Qt GUI's suites
# when the coverage build has the Qt GUI (Qt >= 6.8 found). Headless Linux
# needs the render tests' platform set up as the qt-linux CI job does.
# areas="qtgui" runs the Qt GUI's suites alone: CI's coverage-qt job reports
# only that figure, the coverage job measures the other two.
# The library's cases run one process each, each pinned to a CPU
# (scripts/test-cases-pinned.sh): the coverage build's atomic counters are
# slow when a case's threads run on different CPUs. Cases tagged
# [nocoverage] are too slow instrumented for what they add.
_coverage-tests areas="all": setup-cov
    #!/usr/bin/env bash
    set -euo pipefail
    ninja -C build-cov
    # counters add up across runs: start from zero, so the library's figure
    # below holds the library's tests only, not an earlier run's GUI suites
    find build-cov -name '*.gcda' -delete
    if [ "{{ areas }}" = qtgui ]; then
        if [ ! -d build-cov/test/qtgui ]; then
            echo "error: build-cov has no Qt GUI (Qt >= 6.8 not found)" >&2
            exit 1
        fi
    else
        ./scripts/test-cases-pinned.sh ./build-cov/test_burrtools '~[ui]~[nocoverage]' --reporter compact
        gcovr {{ gcovr_base }} {{ gcovr_lib }} --json build-cov/coverage-lib.json build-cov
        ./build-cov/test_burrtools '[ui]'
    fi
    if [ -d build-cov/test/qtgui ]; then
        # test_qtgui on one CPU, as the library's cases: it builds rotation tables
        # with a thread per CPU, which fight over the counters (a turning solve
        # took 118 s of CPU time on 4 CPUs, 18 s on one). The others beside it;
        # meson names a wrapped run's log after the wrapper (testlog-taskset.txt).
        pin=()
        if command -v taskset >/dev/null; then
            cpu=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*\([0-9]*\).*/\1/p' /proc/self/status)
            pin=(--wrapper "taskset -c $cpu")
        fi
        if [ ${#pin[@]} -gt 0 ]; then
            meson test -C build-cov --no-rebuild --print-errorlogs "${pin[@]}" qtgui &
            pinned=$!
            status=0
            meson test -C build-cov --no-rebuild --print-errorlogs qtgui_qml qtgui_gallery_150 qtgui_gallery_200 qtgui_smoke || status=$?
            wait "$pinned" || status=$?
            exit "$status"
        fi
        meson test -C build-cov --print-errorlogs qtgui qtgui_qml qtgui_gallery_150 qtgui_gallery_200 qtgui_smoke
    fi

# One gcov pass into a JSON tracefile (and an HTML report of every area when
# html names its index file), then a summary per area read back from it --
# the library's from the tracefile _coverage-tests took after its own tests.
# (The HTML report shows every suite's hits, the library's files included.)
# areas="qtgui" reports, and puts in the HTML, the Qt GUI's area only.
_coverage-summary html="" areas="all":
    #!/usr/bin/env bash
    set -euo pipefail
    html_args=()
    if [ -n "{{ html }}" ]; then
        mkdir -p "$(dirname "{{ html }}")"
        html_args=(--html-details "{{ html }}")
    fi
    if [ "{{ areas }}" = qtgui ]; then
        filters=({{ gcovr_qtgui }})
    else
        filters=({{ gcovr_lib }} {{ gcovr_uicore }} {{ gcovr_qtgui }})
    fi
    gcovr {{ gcovr_base }} "${filters[@]}" \
        --json build-cov/coverage.json ${html_args[@]+"${html_args[@]}"} build-cov
    area() {
        echo "== $1"     # the CI report picks these lines out of the build's output
        local tracefile="$2"
        shift 2
        # the summary is what is wanted; the full text report goes to a file
        # (gcovr refuses /dev/null as an output)
        gcovr --root . --add-tracefile "$tracefile" "$@" --print-summary --output build-cov/coverage-area.txt
    }
    if [ "{{ areas }}" != qtgui ]; then
        area "library: src/lib, src/tools, src/halfedge -- compared across pull requests" build-cov/coverage-lib.json {{ gcovr_lib }}
        area "UI core: src/uicore" build-cov/coverage.json {{ gcovr_uicore }}
    fi
    if [ -d build-cov/test/qtgui ]; then
        area "Qt GUI: src/qtgui, C++ only" build-cov/coverage.json {{ gcovr_qtgui }}
    fi

# Report test coverage per area (library, UI core, Qt GUI)
coverage: _coverage-tests _coverage-summary

# Per-area coverage summary plus an HTML report in coverage-html/ (areas="qtgui": the Qt GUI's alone)
coverage-html areas="all": (_coverage-tests areas) (_coverage-summary "coverage-html/index.html" areas)

# Run the single-commit snapshot benchmark over the fixed puzzle corpus
# (bench/run_snapshot.sh); extra args are forwarded, e.g. `just bench --runs 5`
# Always measures the release+ndebug binary (dev-build assertion overhead
# would pollute every snapshot), then prints a comparison against the
# previous snapshot so one command shows the change's impact.
bench *args: build-release
    ./bench/run_snapshot.sh --binary build-rel/burrTxt {{args}}

# QML bindings qmlcachegen leaves to the JS engine, per file, against the baseline (--update writes it)
qml-aot *args: build-qt
    python3 scripts/qml_aot_report.py --qrc build/src/qtgui/qml/BurrTools_Ui_qml.qrc --sources src/qtgui/qml --import build/src/qtgui/qml/import --baseline test/qtgui/qml_aot_baseline.json {{args}}

# burrtools cold and warm start-up times (scripts/profile-qt.sh) into artifacts/profile
startup-time: build-qt
    bash scripts/profile-qt.sh build artifacts/profile startup

# A qmlprofiler trace of burrtools in artifacts/profile/qml.qtd (a -Dqml_debug=true build of its own)
profile-qml:
    @if [ ! -d "build-prof" ]; then meson setup build-prof --buildtype=debugoptimized -Dqt_gui=enabled -Dqml_debug=true; fi
    meson compile -C build-prof burrtools:executable
    bash scripts/profile-qt.sh build-prof artifacts/profile qml

# A heaptrack profile of burrtools in artifacts/profile (Linux, heaptrack installed)
heap-qt: build-qt
    bash scripts/profile-qt.sh build artifacts/profile heap

# Micro-benchmarks of the Qt GUI's hot paths in src/uicore (release build); extra args go to Catch2
bench-ui *args: build-release
    ./build-rel/test_burrtools "[bench]" {{args}}

# Build with AddressSanitizer and UndefinedBehaviorSanitizer (test-asan-qt adds the Qt GUI)
build-asan:
    @if [ ! -d "build-asan" ]; then meson setup build-asan -Db_sanitize=address,undefined -Db_lundef=false -Dqt_gui=disabled -Dpython=disabled; fi
    ninja -C build-asan

# The unit tests under ASan + UBSan, leaks included (CI: master only, so a PR's author runs it; llm_docs/verification.md)
# MINK_STRESS=1: one random shape per grid and setting in "Minkowski mesher:
# random shapes", not three -- a memory error shows on any of them, and under
# ASan the case took over 3 minutes.
test-asan: build-asan
    MINK_STRESS=1 \
    ASAN_OPTIONS="halt_on_error=1:detect_leaks=1:strict_string_checks=1" \
    UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
    ./build-asan/test_burrtools --reporter compact

# The Qt GUI's suites under ASan + UBSan (needs Qt >= 6.8). Leaks are not
# checked: Qt and the Mesa driver are not instrumented and keep memory to the end.
# Instrumented, the suites run several times slower, and the runners vary by a
# third: qtgui_qml took 137-146 s of its 180 and timed out on a slow one (2026-11-15).
test-asan-qt:
    @if [ ! -d "build-asan" ]; then meson setup build-asan -Db_sanitize=address,undefined -Db_lundef=false -Dpython=disabled; fi
    meson configure build-asan -Dqt_gui=enabled
    ninja -C build-asan
    ASAN_OPTIONS="halt_on_error=1:detect_leaks=0" \
    UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
    meson test -C build-asan --print-errorlogs --timeout-multiplier 2 qtgui qtgui_qml qtgui_gallery_150 qtgui_gallery_200 qtgui_smoke

# Build with ThreadSanitizer (detect concurrency data races)
build-tsan:
    @if [ ! -d "build-tsan" ]; then meson setup build-tsan -Db_sanitize=thread; fi
    ninja -C build-tsan

# Cross-compile for Windows using MinGW
build-win:
    @if [ ! -d "build-win" ]; then meson setup build-win --cross-file cross-mingw64.txt; fi
    ninja -C build-win

# Build with warnings treated as errors (excluding vendored code and subprojects)
build-werror:
    @if [ ! -d "build-werror" ]; then meson setup build-werror --werror; fi
    ninja -C build-werror

# Build an optimized release binary (assertions off) for benchmarking.
# The default `build` dir carries _GLIBCXX_ASSERTIONS and live bt_assert
# checks, which cost ~15-30% solver time in the exact-cover hot loops
# (see design/2026-09-24-benchmark-speedup-analysis.md). Benchmarks must
# use this binary, never the dev build.
# --werror is deliberate: this mirrors the CI ship jobs, so warnings that
# would fail a PR (including NDEBUG-gated ones invisible to `just build`)
# fail here first.
build-release:
    @if [ ! -d "build-rel" ]; then meson setup build-rel --buildtype=release -Db_ndebug=true --werror; else meson configure build-rel --buildtype=release -Db_ndebug=true -Dwerror=true; fi
    ninja -C build-rel

# Run the test suites against the release binary (the configuration CI
# ships and gates on): the dev build neither treats warnings as errors nor
# disables assertions. CI's build-linux job runs the same, so this is for
# reproducing a failure there, not a step before every push
# (llm_docs/verification.md, "Leave the rest to CI").
test-release:
    meson test -C build-rel --suite fast --suite slow --print-errorlogs

# Headless invariant check of the legacy GUI (menu table consistency)
check-gui: build
    ./build/burrtools-legacy --self-check

# --- burrtools, the Qt GUI (src/qtgui) --------------------------------------
# Built by `just build` whenever Qt >= 6.8 and meson >= 1.7 are installed
# (-Dqt_gui=auto); these recipes insist on it and fail when it is not.

# Configure the build directory with the Qt GUI required, then build
build-qt: setup
    meson configure build -Dqt_gui=enabled
    ninja -C build

# Run burrtools, optionally with a puzzle file: just run-qt examples/PelikanBurr.xmpuzzle
run-qt *args: build-qt
    ./build/burrtools {{args}}

# Open the component gallery: every primitive in every state (light/dark toggle)
run-gallery: build-qt
    ./build/burrtools --gallery

# Run only the Qt GUI tests (controllers, QML shell, gallery at each dp ratio)
# plus its self-check
test-qt: build-qt
    ./build/burrtools --self-check
    meson test -C build --print-errorlogs qtgui qtgui_qml qtgui_gallery_150 qtgui_gallery_200 qtgui_smoke

# Rewrite changed gallery references (test/qtgui/snapshots/<os>), all rows or e.g. `button,switch`
update-snapshots rows="": build-qt
    BURRTOOLS_UPDATE_SNAPSHOTS=1 BURRTOOLS_SNAPSHOTS_ONLY="{{rows}}" meson test -C build --print-errorlogs qtgui_qml qtgui_gallery_150 qtgui_gallery_200

# burrtools as releases ship it, in artifacts/qt: .exe with a static Qt (Windows), .app (macOS), AppImage (Linux); BUILD.md, "The release build"
[windows]
deploy-qt:
    bash scripts/build-qt-static.sh build-static artifacts/qt

[unix]
deploy-qt:
    @if [ ! -d "build-rel" ]; then meson setup build-rel --buildtype=release -Db_ndebug=true -Dqt_gui=enabled; else meson configure build-rel -Dqt_gui=enabled; fi
    meson compile -C build-rel burrtools:executable
    bash scripts/package-qt.sh build-rel artifacts/qt

# Generate the Doxygen API reference into gendoc/html
#
# Two settings are appended to Doxyfile rather than stored in it, because both
# depend on the machine rather than the project: the version stamp comes from
# `git describe`, and HAVE_DOT is switched off when graphviz is absent so the
# docs still build (without diagrams) on a machine that lacks it. Doxygen reads
# its config from stdin when given "-", and later assignments win, so piping
# the file plus the overrides needs no temporary file.
docs:
    #!/usr/bin/env bash
    set -euo pipefail
    if ! command -v doxygen >/dev/null 2>&1; then
        echo "doxygen not found. Install it with 'brew install doxygen graphviz'" >&2
        echo "on macOS, or 'apt-get install doxygen graphviz' on Debian/Ubuntu." >&2
        exit 1
    fi
    version=$(git describe --tags --always --dirty 2>/dev/null || echo unknown)
    if command -v dot >/dev/null 2>&1; then
        have_dot=YES
    else
        have_dot=NO
        echo "graphviz not found; generating without diagrams." >&2
    fi
    # Created up front: doxygen opens WARN_LOGFILE before it creates
    # OUTPUT_DIRECTORY, so the log's directory has to exist already.
    rm -rf gendoc/html gendoc/doxygen-warnings.log
    mkdir -p gendoc
    # Doxygen reports broken doc comments but still exits 0, so the warning log
    # is captured and checked explicitly. Without this the CI job would go green
    # over a reference full of mangled documentation.
    #
    # The exit status is collected rather than left to `set -e` so that a
    # doxygen that fails outright still gets its warning log printed -- that log
    # usually says why.
    status=0
    {
        cat Doxyfile
        echo "PROJECT_NUMBER = \"$version\""
        echo "HAVE_DOT = $have_dot"
        echo "WARN_LOGFILE = gendoc/doxygen-warnings.log"
    } | doxygen - || status=$?
    if [ -s gendoc/doxygen-warnings.log ]; then
        echo "Doxygen reported warnings:" >&2
        cat gendoc/doxygen-warnings.log >&2
        status=1
    fi
    if [ "$status" -ne 0 ]; then
        exit "$status"
    fi
    echo "Documentation written to gendoc/html/index.html"

# Build the user guide (doc/guide/*.md) into gendoc/guide and check its links and images (needs uv)
guide:
    uv run doc/guide/build.py --out gendoc/guide

# Build the user guide and serve it locally; its chapter URLs need HTTP, not file://
guide-serve port="8000": guide
    @echo "User guide: http://localhost:{{port}}/guide/"
    python3 -m http.server --bind 127.0.0.1 -d gendoc {{port}}
