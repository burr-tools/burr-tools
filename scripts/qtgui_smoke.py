#!/usr/bin/env python3
"""Runs the real burrtools the ways CI and the documentation do.

The Qt tests drive the controllers and the QML in their own programs; this
starts the application itself, headless (QT_QPA_PLATFORM=offscreen), on a
scratch settings file, and checks each run exits cleanly and writes what it
was asked to:

  --self-check                  the invariant check, before any window
  <puzzle> --screenshot=<png>   a puzzle opened and the window grabbed
  --gallery --screenshot=<png>  the component gallery instead of the window
  --command=<key>               a command run once the window is up
  <missing file>                a file that does not load still starts
  <puzzle> --help, -h <puzzle>  the help, wherever the flag is among the others
  --self-check <puzzle>         the same for the invariant check
  --check-for-updates           the update check, printed
  --bogus                       an unknown option is named and ignored
  BURRTOOLS_RHI=<unknown>       an unknown graphics API is named and ignored
  -qmljsdebugger=<...>          qmlprofiler's argument is not a puzzle

usage: qtgui_smoke.py BURRTOOLS_QT_EXE
"""
import os
import subprocess
import sys
import tempfile

# absolute: Windows does not start a relative path written with '/'
EXE = os.path.abspath(sys.argv[1])
failures = []


def run(name, args, env=None, expect_png=None, expect_stderr=None, expect_stdout=None, codes=(0,)):
    with tempfile.TemporaryDirectory() as tmp:
        e = dict(os.environ)
        e.update({
            'QT_QPA_PLATFORM': 'offscreen',
            'QSG_RHI_DISABLE_DISK_CACHE': '1',
            'BURRTOOLS_QT_SETTINGS': os.path.join(tmp, 'settings.ini'),
        })
        e.update(env or {})
        png = os.path.join(tmp, 'shot.png')
        args = [a.replace('{png}', png) for a in args]
        try:
            p = subprocess.run([EXE] + args, env=e, capture_output=True, text=True, timeout=60)
        except subprocess.TimeoutExpired:
            failures.append(f'{name}: did not exit within 60 s')
            return
        problems = []
        if p.returncode not in codes:
            problems.append(f'exit code {p.returncode}')
        if expect_png and not (os.path.isfile(png) and os.path.getsize(png) > 1000):
            problems.append('no screenshot written')
        if expect_stderr and expect_stderr not in p.stderr:
            problems.append(f'stderr does not say "{expect_stderr}"')
        if expect_stdout and expect_stdout not in p.stdout:
            problems.append(f'stdout does not say "{expect_stdout}"')
        if problems:
            failures.append(f'{name}: {", ".join(problems)}\n--- stdout\n{p.stdout}--- stderr\n{p.stderr}')
        print(f'{"FAIL" if problems else "ok  "}  {name}')


puzzle = os.path.join('examples', 'PelikanBurr.xmpuzzle')

run('self-check', ['--self-check'])
run('a puzzle, grabbed', [puzzle, '--screenshot={png}'], expect_png=True)
run('the gallery, grabbed', ['--gallery', '--screenshot={png}'], expect_png=True)
run('a command once the window is up', [puzzle, '--command=export.stl', '--screenshot={png}'], expect_png=True)
run('a file that does not load', ['no-such-puzzle.xmpuzzle', '--screenshot={png}'], expect_png=True)
run('an unknown graphics API', ['--screenshot={png}'], env={'BURRTOOLS_RHI': 'bogus'},
    expect_png=True, expect_stderr='BURRTOOLS_RHI=bogus is not one of')
run('qmlprofiler\'s argument', ['-qmljsdebugger=port:3768', puzzle, '--screenshot={png}'], expect_png=True)
run('--help after a file', [puzzle, '--help'], expect_stdout='burrtools [options]')
run('-h before a file', ['-h', puzzle], expect_stdout='burrtools [options]')
run('--self-check with a file', ['--self-check', puzzle], expect_stdout='self-check OK')
# 1: no network, or GitHub's rate limit; the answer is not this test's
run('--check-for-updates', ['--check-for-updates'], env={'BURRTOOLS_UPDATE_VERSION_OVERRIDE': '0.0.1'},
    expect_stdout='installed: 0.0.1', codes=(0, 1))
run('an unknown option', ['--bogus', '--screenshot={png}'], expect_png=True,
    expect_stderr='unknown option --bogus ignored')
run('the start-up trace, quitting once ready', [], env={'BURRTOOLS_STARTUP_TRACE': 'quit'},
    expect_stderr='app ready: the GUI thread is idle')
run('the start-up trace with a puzzle', [puzzle, '--screenshot={png}'], env={'BURRTOOLS_STARTUP_TRACE': '1'},
    expect_png=True, expect_stderr='first frame on screen')
run('the QML outlines, drawn into the grab', [puzzle, '--screenshot={png}'], env={'BURRTOOLS_QML_OUTLINES': '1'},
    expect_png=True)
if sys.platform == 'win32':     # headless Linux CI has no OpenGL under offscreen
    run('a graphics API by name', ['--screenshot={png}'], env={'BURRTOOLS_RHI': 'd3d11'}, expect_png=True)
run('the Finder\'s process serial number', ['-psn_0_12345', puzzle, '--screenshot={png}'], expect_png=True)

for f in failures:
    print(f, file=sys.stderr)
sys.exit(1 if failures else 0)
