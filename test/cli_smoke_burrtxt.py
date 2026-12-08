#!/usr/bin/env python3
"""Smoke tests for the burrTxt command line tool.

Like cli_smoke.py for burrTxt2: these drive the real binary, because the
behaviour they pin down lives in main(), namely which runs it refuses to
start. A run that cannot do useful work has to say so and exit, not crash.
"""

import gzip
import os
import subprocess
import sys
import tempfile
from pathlib import Path

TIMEOUT = 120

failures = []


def run(binary, args, puzzle, label, env=None):
    """Run burrTxt on a puzzle, return (returncode, output); env: variables
    to set on top of the inherited ones (None as a value unsets one)."""
    environ = dict(os.environ)
    for k, v in (env or {}).items():
        if v is None:
            environ.pop(k, None)
        else:
            environ[k] = v
    try:
        proc = subprocess.run([binary] + args + [puzzle], stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, timeout=TIMEOUT, env=environ)
    except subprocess.TimeoutExpired:
        failures.append(f"{label}: did not terminate within {TIMEOUT}s")
        return None, ""
    return proc.returncode, proc.stdout


def check(label, condition, detail):
    if not condition:
        failures.append(f"{label}: {detail}")


# A puzzle on a grid without a disassembler: one sphere (grid type 2).
# The rhombic and tetra-octa examples served for this until they were read
# onto BurrTools NG's grids, which disassemble (cutCubeGrids_e in src/lib).
NO_DISASSEMBLER_PUZZLE = (
    '<?xml version="1.0"?>\n<puzzle version="2"><gridType type="2"/><colors/><shapes>'
    '<voxel x="1" y="1" z="1" type="0">#</voxel><voxel x="1" y="1" z="1" type="0">#</voxel>'
    '</shapes><problems><problem><shapes><shape id="1" count="1"/></shapes><result id="0"/>'
    '<bitmap/></problem></problems><comment/></puzzle>\n')


def write_no_disassembler_puzzle(folder):
    path = Path(folder) / "OneSphere.xmpuzzle"
    path.write_text(NO_DISASSEMBLER_PUZZLE)
    return str(path)


def main():
    if len(sys.argv) != 3:
        print("usage: cli_smoke_burrtxt.py <path to burrTxt> <source root>", file=sys.stderr)
        return 2

    binary, source_root = sys.argv[1], sys.argv[2]
    # meson passes the program relative to the build's parent (build/burrTxt.exe);
    # Windows' CreateProcess cannot start a relative path with forward slashes
    binary = str(Path(binary).resolve())
    scratch = tempfile.TemporaryDirectory()
    sticks = write_no_disassembler_puzzle(scratch.name)

    # A grid without a disassembler must be refused up front: the
    # disassembler fails on the movement cache such a grid does not provide,
    # inside a worker, and took the process down with a segfault.
    for args in (["-d", "-q"], ["-x", "-q"]):
        label = f"burrTxt {' '.join(args)} on a grid that has no disassembler"
        rc, out = run(binary, args, sticks, label)
        if rc is not None:
            check(label, rc == 2, f"exited {rc}\n{out}")
            check(label, "doesn't have a disassembler" in out,
                  f"did not explain that the grid has no disassembler\n{out}")

    # The same grid assembles fine, so without -d the run must still work.
    label = "burrTxt on a grid that has no disassembler, assembling only"
    rc, out = run(binary, ["-q"], sticks, label)
    if rc is not None:
        check(label, rc == 0, f"exited {rc}\n{out}")
        check(label, "assemblies" in out, f"did not finish\n{out}")

    scratch.cleanup()   # the puzzle without a disassembler is done with

    # Rhombic puzzles are read onto NG's grid, which has a disassembler;
    # --native-grids keeps the native grid, which has none.
    broken = f"{source_root}/examples/BrokenSticks.xmpuzzle"
    label = "burrTxt -d on a rhombic puzzle"
    rc, out = run(binary, ["-d", "-q"], broken, label)
    if rc is not None:
        check(label, rc == 0 and "1 solutions" in out, f"exited {rc}\n{out}")
    label = "burrTxt --native-grids -d on a rhombic puzzle"
    rc, out = run(binary, ["--native-grids", "-d", "-q"], broken, label)
    if rc is not None:
        check(label, rc == 2 and "doesn't have a disassembler" in out, f"exited {rc}\n{out}")

    # Printing a disassembly where a piece range leaves pieces unplaced.
    label = "burrTxt -d -p with unplaced pieces"
    rc, out = run(binary, ["-d", "-p", "-n"], f"{source_root}/examples/DemoMirrorParadox.xmpuzzle", label)
    if rc is not None:
        check(label, rc == 0 and "puzzle separates into" in out, f"exited {rc}\n{out[-2000:]}")

    # -m sets the physical model of rotation moves; nonsense is refused.
    aaa = f"{source_root}/examples/AAA_most_rotations.xmpuzzle"
    for model in ("0", "0.1", "0.1,0.5", "0.1,0,0.05", "0.1,0.05x"):
        label = f"burrTxt -m {model}"
        rc, out = run(binary, ["-d", "-R", "-q", "-m", model], aaa, label)
        if rc is not None:
            check(label, rc == 1 and "-m requires" in out, f"was not refused (rc={rc})\n{out}")

    label = "burrTxt -R with beveled cubes"
    rc, out = run(binary, ["-d", "-R", "-q", "-m", "0.081,0.05"], aaa, label)
    if rc is not None:
        check(label, rc == 0 and "1 solutions" in out, f"exited {rc}\n{out}")

    # -R takes an optional mode; the counters show which one ran: fast
    # hands no turn to the planner, balanced and slow do on this puzzle.
    # Without a mode it is balanced, unless BURRTOOLS_ROT_MODE says otherwise.
    stats = {"BURRTOOLS_ROT_STATS": "1", "BURRTOOLS_ROT_MODE": None}
    for mode, planned in (("fast", False), ("balanced", True), ("slow", True), (None, True)):
        args = ["-d", "-R"] + ([mode] if mode else []) + ["-q", "-m", "0.081,0.032"]
        label = f"burrTxt {' '.join(args)}"
        rc, out = run(binary, args, aaa, label, stats)
        if rc is not None:
            check(label, rc == 0 and "assemblies and" in out, f"exited {rc}\n{out}")
            check(label, ("gate 0 " not in out) == planned, f"the planner {'did not run' if planned else 'ran'}\n{out}")
            if mode != "fast":
                check(label, "1 solutions" in out, f"did not come apart\n{out}")

    # over before its tables are built: the exit waits for both sets
    mirror = os.path.join(os.path.dirname(aaa), "DemoMirrorParadox.xmpuzzle")
    label = "burrTxt -R balanced ending while the tables are built"
    rc, out = run(binary, ["-d", "-R", "balanced", "-q", "-o", "1"], mirror, label)
    check(label, rc == 0, f"exit code {rc}")

    label = "burrTxt -R with BURRTOOLS_ROT_MODE=fast"
    rc, out = run(binary, ["-d", "-R", "-q", "-m", "0.081,0.032"], aaa, label,
                  {"BURRTOOLS_ROT_STATS": "1", "BURRTOOLS_ROT_MODE": "fast"})
    if rc is not None:
        check(label, rc == 0 and "gate 0 " in out, f"the planner ran\n{out}")

    # a bad mode in the environment is refused with a hint rather than ignored
    for name, value, says in (("BURRTOOLS_ROT_MODE", "quick", "BURRTOOLS_ROT_MODE must be"),):
        label = f"burrTxt -R with {name}={value}"
        rc, out = run(binary, ["-d", "-R", "-q"], aaa, label, {name: value})
        if rc is not None:
            check(label, rc == 1 and says in out, f"was not refused (rc={rc})\n{out}")

    # -w writes the solved puzzle: the model the disassemblies are for and,
    # with -P, the play each one was measured to need; -x -w reads it back.
    with tempfile.TemporaryDirectory() as tmp:
        written = os.path.join(tmp, "solved.xmpuzzle")
        label = "burrTxt -d -R -P -w"
        rc, out = run(binary, ["-d", "-R", "-P", "-q", "-m", "0.07,0.04", "-w", written], aaa, label)
        if rc is not None:
            check(label, rc == 0 and os.path.exists(written), f"exited {rc}\n{out}")
        if os.path.exists(written):
            with gzip.open(written, "rt") as f:
                xml = f.read()
            # turns and measured play need the v3 format, in the v2 envelope
            check(label, '<puzzle version="2">' in xml and '<burrtools version="3">' in xml,
                  "the file is not v3 in the v2 envelope")
            check(label, '<physicalModel play="0.07" bevel="0.04" />' in xml, "the model is not in the file")
            check(label, 'atBevel="0.04"' in xml and "<play lower=" in xml, "the measured play is not in the file")
            check(label, 'state="solved"' in xml and 'solutions="1"' in xml, "the problem is not solved in the file")

            again = os.path.join(tmp, "again.xmpuzzle")
            label = "burrTxt -x -R -P -w on the written file"
            rc, out = run(binary, ["-x", "-R", "-P", "-w", again], written, label)
            if rc is not None:
                check(label, rc == 0 and "works at play" in out, f"exited {rc}\n{out}")
                check(label, os.path.exists(again), "nothing written")

            # -m replaces the file's model with -x too
            remodeled = os.path.join(tmp, "remodeled.xmpuzzle")
            label = "burrTxt -x -R -m -w"
            rc, out = run(binary, ["-x", "-R", "-q", "-m", "0.05,0.04", "-w", remodeled], written, label)
            if rc is not None:
                check(label, os.path.exists(remodeled), "nothing written")
            if os.path.exists(remodeled):
                with gzip.open(remodeled, "rt") as f:
                    check(label, '<physicalModel play="0.05"' in f.read(), "-m was not applied")

            # -m only on cubes: no file keeps a model on another grid
            label = "burrTxt -x -m -w off the cube grid"
            balls = os.path.join(tmp, "balls.xmpuzzle")
            rc, out = run(binary, ["-x", "-q", "-m", "0.05,0.04", "-w", balls],
                          f"{source_root}/examples/BallRoom.xmpuzzle", label)
            if rc is not None:
                check(label, rc == 1 and "only on the cube grid" in out and not os.path.exists(balls),
                      f"was not refused (rc={rc})\n{out}")

            # without -R the turns are gone: a disassembly that no longer
            # comes apart is not kept
            plain = os.path.join(tmp, "plain.xmpuzzle")
            label = "burrTxt -x -w without -R"
            rc, out = run(binary, ["-x", "-q", "-w", plain], written, label)
            if rc is not None:
                check(label, os.path.exists(plain), "nothing written")
            if os.path.exists(plain):
                with gzip.open(plain, "rt") as f:
                    xml = f.read()
                check(label, "<separation" not in xml and "<stage" not in xml and "<clearance" not in xml,
                      "the old disassembly was kept")

        # -R off or -R without -d does not run rotation moves and must not
        # stamp a rotation model onto a v2 puzzle
        for extra, label in (
            (["-d", "-R", "off", "-q"], "burrTxt -d -R off -w keeps v2"),
            (["-R", "-q"], "burrTxt -R -w without -d keeps v2"),
        ):
            out_path = os.path.join(tmp, f"{abs(hash(label))}.xmpuzzle")
            rc, out = run(binary, extra + ["-w", out_path], aaa, label)
            if rc is not None:
                check(label, rc == 0 and os.path.exists(out_path), f"exited {rc}\n{out}")
            if os.path.exists(out_path):
                with gzip.open(out_path, "rt") as f:
                    xml = f.read()
                check(label, "rotationPlay=" not in xml and '<puzzle version="2"' in xml and "<burrtools" not in xml,
                      "unexpectedly stored a rotation model")

        # --v3 writes v3 whatever the puzzle holds, and needs -w
        label = "burrTxt -R --v3 -w"
        out_path = os.path.join(tmp, "forced.xmpuzzle")
        rc, out = run(binary, ["-R", "-q", "--v3", "-w", out_path], aaa, label)
        if rc is not None:
            check(label, rc == 0 and os.path.exists(out_path), f"exited {rc}\n{out}")
        if os.path.exists(out_path):
            with gzip.open(out_path, "rt") as f:
                xml = f.read()
            check(label, '<burrtools version="3">' in xml and "<physicalModel" not in xml,
                  "the file is not v3, or has a model")
        label = "burrTxt --v3 without -w"
        rc, out = run(binary, ["-q", "--v3"], aaa, label)
        if rc is not None:
            check(label, rc == 1 and "--v3 needs -w" in out, f"was not refused (rc={rc})\n{out}")

    for f in failures:
        print(f"FAILED  {f}")

    if failures:
        return 1

    print("all burrTxt cli smoke tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
