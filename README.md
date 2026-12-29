This repository contains the BurrTools code with some modernisations
to make it run on modern systems.

## Download and install

Grab the file for your platform from the
[Releases page](https://github.com/burr-tools/burr-tools/releases/latest).

| Platform | Download | Notes |
| :--- | :--- | :--- |
| macOS 13.3 Ventura or later, Apple Silicon (M1/M2/M3/M4) | the `.dmg` disk image | Read the Gatekeeper note below before first launch |
| macOS, Intel | — | No prebuilt binary; [build from source](BUILD.md) |
| Windows, 64-bit | the `-windows-x86_64.zip` archive | Unpack and run `burrtools.exe` |
| Linux, 64-bit | the `-linux-x86_64.tar.gz` archive | Unpack and run `./burrtools` |

The macOS downloads are built for Apple Silicon only. An `-app.zip` is also
published, containing just `BurrTools.app` without the example puzzles or
this note — prefer the `.dmg` unless you know you want only the app.

`burrTxt` and `burrTxt2` are the command-line solvers. They ship inside the
Linux and Windows archives; the macOS builds publish them as separate
downloads.

All the programs can take the puzzle from a pipe instead of a file, compressed
or plain, with the file name `-`: `gunzip -c puzzle.xmpuzzle | burrtools -`.
The command-line solvers also read a pipe when given no file at all. `burrTxt2`
then writes the solved puzzle to standard output instead of a file, and its
messages to standard error: `gunzip -c puzzle.xmpuzzle | burrTxt2 -d > solved.xml`.
As its standard input is taken, input there no longer stops it: killing it does,
and loses the result. In the GUIs the puzzle has no file behind it, so it opens
as Untitled and unsaved.

### Preview: the redesigned GUI

A redesigned interface, `burrtools-qt` (Qt 6 Quick), is being built next to
the classic one; see [`src/qtgui/README.md`](src/qtgui/README.md) for what
it is and what is done. It is not released yet: preview builds for each
platform are attached to every CI run (Actions ▸ a run ▸ Artifacts ▸
`burrtools-qt-<os>`), and [`BUILD.md`](BUILD.md#qt-gui-burrtools-qt) shows how
to build it.

### macOS: "BurrTools.app is damaged and can't be opened"

This is expected on a first launch, and the app is not damaged. BurrTools is
distributed without an Apple Developer signature, so macOS quarantines it on
download and then reports the missing signature with that message.

To clear the quarantine flag, open the disk image, drag `BurrTools.app` to
your Applications folder, and run:

```bash
xattr -cr /Applications/BurrTools.app
```

BurrTools will then open normally, and the command does not need to be
repeated. If you would rather not use Terminal, try to open the app once,
then go to **System Settings → Privacy & Security**, scroll to the Security
section, and click **Open Anyway** next to the message about BurrTools.

Note that Control-clicking the app and choosing **Open** — the usual advice
for unsigned apps — does not get past this particular message, and no longer
bypasses Gatekeeper at all as of macOS 15 Sequoia.

## Pausing a search and continuing later

You can stop a running search and save the puzzle; opening the file again
and pressing Continue picks the search up where it stopped, without
repeating anything it already reported.

A file in the new format (v3) also keeps what the search was run with, such as
the limit, the sort order and whether to disassemble, and continues with it. A
file in the format of BurrTools 0.8 has no place for that: choose the same
options again before you continue.

Stop takes effect at once: disassemblies being worked out are interrupted,
not finished. No assembly is lost. The interrupted ones are saved with the
puzzle and come first when you continue, but the work done on them is lost:
their disassembly starts again from the beginning. So a disassembly that
takes longer than BurrTools is ever left running never finishes.

This only works with the same BurrTools version that paused the search.
A paused search saved by a different (for example an older) version cannot
be continued: BurrTools reports that the saved search state cannot be
restored. The assemblies found so far stay visible, but the search has to
be started again from the beginning, which discards them and finds them
again. Finish long searches with the version that
started them, or plan to restart them after an upgrade. Puzzle files
themselves, and completed searches with their solutions, load in every
version as before.

BurrTools was written by Andreas Röver, small patches provided by
several authors. Original README below.

---

BurrTools is a library to solve burr-type puzzles. Bundled with the
library comes a graphical program that lets you edit the puzzles and
view the found solutions.

The real documentation is inside the executable-file as on-line help.
And also available as a pdf for off-line reading or printouts.

I've also been able to bundle a few puzzles with the program to
demonstrate its features. Thanks to the designers. You can find these
puzzles in the examples subdirectory.

The library that contains all the mathematical and algorithmical stuff
is documented using doxygen. You can generate that documentation using
the doxygen.cfg file that is in the source-code of the program. I tried
to include algorithmic as well as organisatorical comments into the
doxygen documentation.

Have fun.


   Andreas Röver

---

* [Build Instructions](BUILD.md)
* [User Guide](https://burrtools.sourceforge.net/gui-doc/toc.html)
* [Library documentation](https://burr-tools.github.io/burr-tools/) — the
  Doxygen API reference, regenerated from `master` on every push. Run
  `just docs` to build it locally into `gendoc/html`.
