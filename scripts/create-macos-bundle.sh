#!/bin/bash
# The macOS apps and their disk image, for a release:
#   BurrTools.app         the Qt GUI (burrtools)
#   BurrTools Legacy.app  the old FLTK GUI (burrtools-legacy)
#   BurrTools-<version>-macos-<arch>.dmg      both, with the examples
#   BurrTools-<version>-macos-<arch>-app.zip  BurrTools.app alone
#
# usage: scripts/create-macos-bundle.sh <app zip> <burrtools-legacy> <output dir> [version]
#        (run from the project root; scripts/package-release.sh does)
#
# The app zip is BurrTools.app as scripts/package-qt.sh packed it.
set -euo pipefail

QT_ZIP="${1:?usage: create-macos-bundle.sh <app zip> <burrtools-legacy> <output dir> [version]}"
LEGACY_EXE="${2:?usage: create-macos-bundle.sh <app zip> <burrtools-legacy> <output dir> [version]}"
OUT="${3:?usage: create-macos-bundle.sh <app zip> <burrtools-legacy> <output dir> [version]}"
VERSION="${4:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}"

# Name artifacts after the architecture they were actually built for, so an
# Apple Silicon build is never mistaken for an Intel one on the release page.
ARCH="$(uname -m)"
DMG="${OUT}/BurrTools-${VERSION}-macos-${ARCH}.dmg"
if [ "${ARCH}" = "arm64" ]; then
	ARCH_LINE="This build runs on Apple Silicon Macs (M1 and later). On an Intel Mac,"
else
	ARCH_LINE="This build runs on Intel Macs (${ARCH}). On an Apple Silicon Mac,"
fi

DMG_DIR="$(mktemp -d)"
trap 'rm -rf "${DMG_DIR}"' EXIT

# BurrTools.app as it was packed, with its Qt inside
ditto -x -k "${QT_ZIP}" "${DMG_DIR}"
scripts/make-macos-app.sh "${LEGACY_EXE}" "BurrTools Legacy" org.burrtools.burrtools-legacy Alternate "${DMG_DIR}" "${VERSION}"

# BurrTools.app starts on its own: its window drawn once
SMOKE="$(mktemp -d)"
BURRTOOLS_QT_SETTINGS="${SMOKE}/settings.rc" \
	"${DMG_DIR}/BurrTools.app/Contents/MacOS/burrtools" "--screenshot=${SMOKE}/window.png"
test -s "${SMOKE}/window.png"
rm -rf "${SMOKE}"

cp "${QT_ZIP}" "${OUT}/BurrTools-${VERSION}-macos-${ARCH}-app.zip"

cp -r examples "${DMG_DIR}/Examples"
cp COPYING THIRD-PARTY.md src/qtgui/resources/fonts/OFL-Selawik.txt "${DMG_DIR}/"
cat > "${DMG_DIR}/README.txt" << READMEEOF
BurrTools - Burr Puzzle Design and Analysis Software
Version ${VERSION}

BurrTools is a library to solve burr-type puzzles. Bundled with the
library comes a graphical program that lets you edit the puzzles and
view the found solutions.

${ARCH_LINE}
build from source: https://github.com/burr-tools/burr-tools/blob/master/BUILD.md

GETTING STARTED ON macOS:
1. Drag BurrTools.app to your Applications folder
2. Open Terminal and run:  xattr -cr /Applications/BurrTools.app
3. Launch BurrTools normally
4. Open example puzzles from the Examples folder using File > Open...

BurrTools.app needs macOS 14 Sonoma or later.

BURRTOOLS LEGACY:
BurrTools Legacy.app is the program BurrTools was up to version 0.8. It gets
fixes only and comes along for now. It opens the same puzzle files and
runs on macOS 13.3 Ventura and later. If you want it, drag it to Applications
too, and run:  xattr -cr "/Applications/BurrTools Legacy.app"

ABOUT "BURRTOOLS.APP IS DAMAGED AND CAN'T BE OPENED":
The app is not damaged. BurrTools is an open-source project distributed
without an Apple Developer signature, so macOS quarantines it on download and
then reports the missing signature with that message. Step 2 above clears the
quarantine flag, and only needs to be done once.

If you would rather not use Terminal, try to open the app once, then go to
System Settings > Privacy & Security, scroll to the Security section, and
click "Open Anyway" next to the message about BurrTools.

Control-clicking the app and choosing "Open" does not get past this message,
and no longer bypasses Gatekeeper at all as of macOS 15 Sequoia.

EXAMPLE PUZZLES:
The Examples folder contains sample puzzle files (.xmpuzzle) that you can
open with BurrTools to explore various puzzle types and designs. Simply use
File > Open... in BurrTools and navigate to the Examples folder, or
double-click an .xmpuzzle file in the Finder.

DOCUMENTATION:
The user guide is published online. Help > BurrTools User Guide in the
application opens it in your browser; the link is also listed below. Its
pictures still show the legacy program.

For more information, documentation, and source code:
https://github.com/burr-tools/burr-tools

User Guide: https://burrtools.sourceforge.net/gui-doc/toc.html
Library documentation: https://burrtools.sourceforge.net/lib-doc/index.html

Report issues at:
https://github.com/burr-tools/burr-tools/issues
READMEEOF

hdiutil create -volname "BurrTools ${VERSION}" -srcfolder "${DMG_DIR}" -ov -format UDZO "${DMG}"
echo "Created: ${DMG}"
