#!/usr/bin/env bash
# Make the release package of the platform this runs on: burrtools (the Qt
# GUI), burrtools-legacy (the old FLTK one), the command-line solvers and the
# example puzzles.
#
#   Windows  burrtools-<version>-windows-x86_64.zip
#   Linux    burrtools-<version>-linux-x86_64.tar.gz
#   macOS    BurrTools-<version>-macos-<arch>.dmg with both apps, the app
#            alone zipped, and the command-line solvers beside it
#
# usage: scripts/package-release.sh <dir with burrtools> <dir with the others> [output dir]
#        (scripts/build-qt-static.sh makes the first on Windows,
#        scripts/package-qt.sh elsewhere; the second holds burrtools-legacy,
#        burrTxt and burrTxt2, stripped; run from the project root)
set -euo pipefail

QT="${1:?usage: package-release.sh <dir with burrtools> <dir with the others> [output dir]}"
OTHERS="${2:?usage: package-release.sh <dir with burrtools> <dir with the others> [output dir]}"
OUT="${3:-artifacts/release}"
VERSION="${VERSION:-$(scripts/version.sh)}"
ARCH="$(uname -m)"
OS="$(uname -s)"
X=""
case "$OS" in MINGW* | MSYS*) X=.exe ;; esac

# only <pattern, expanded>: the one file it names
only() {
  if [ $# -ne 1 ] || [ ! -f "$1" ]; then
    echo "package-release.sh: expected one file: $*" >&2
    exit 1
  fi
  echo "$1"
}

mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
# a workflow artifact does not keep the executable bit
chmod +x "$OTHERS/burrtools-legacy$X" "$OTHERS/burrTxt$X" "$OTHERS/burrTxt2$X"

if [ "$OS" = Darwin ]; then
  APP="$(only "$QT"/BurrTools-*-app.zip)"
  scripts/create-macos-bundle.sh "$APP" "$OTHERS/burrtools-legacy" "$OUT" "$VERSION"
  # named by architecture: an Intel Mac runs none of what an Apple Silicon one builds
  cp "$OTHERS/burrTxt" "$OUT/burrTxt-$VERSION-macos-$ARCH"
  cp "$OTHERS/burrTxt2" "$OUT/burrTxt2-$VERSION-macos-$ARCH"
else
  DIR="$(mktemp -d)"
  trap 'rm -rf "$DIR"' EXIT
  if [ -n "$X" ]; then
    PROGRAM="$QT/burrtools.exe"
  else
    # named as the other programs are: an AppImage runs under any name
    PROGRAM="$(only "$QT"/burrtools-*.AppImage)"
  fi
  cp "$PROGRAM" "$DIR/burrtools$X"
  chmod +x "$DIR/burrtools$X"
  cp "$OTHERS/burrtools-legacy$X" "$OTHERS/burrTxt$X" "$OTHERS/burrTxt2$X" "$DIR/"
  cp -r examples "$DIR/"
  cp README.md COPYING THIRD-PARTY.md "$DIR/"
  cp src/qtgui/resources/fonts/OFL-Selawik.txt "$DIR/"
  # the licences of what is linked in, which ask for a copy of themselves
  cp -r licenses "$DIR/"
  if [ -n "$X" ]; then
    rm -f "$OUT/burrtools-$VERSION-windows-$ARCH.zip"
    (cd "$DIR" && zip -qr9 "$OUT/burrtools-$VERSION-windows-$ARCH.zip" ./*)
  else
    (cd "$DIR" && tar czf "$OUT/burrtools-$VERSION-linux-$ARCH.tar.gz" ./*)
  fi
fi
ls -la "$OUT"
