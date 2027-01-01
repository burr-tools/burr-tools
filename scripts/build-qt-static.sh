#!/usr/bin/env bash
# Build burrtools for Windows as releases ship it: one program with Qt and
# the C++ runtime linked in, that needs nothing installed or beside it.
#
# usage: scripts/build-qt-static.sh [build dir] [output dir]
#        (defaults: build-static, artifacts/qt; run from the project root in
#        an MSYS2 UCRT64 shell)
#        JOBS=n limits the compile jobs (default: ninja's)
#
# The static Qt is MSYS2's mingw-w64-ucrt-x86_64-qt6-static; the shared one
# has to be installed too, for its build tools (moc, qmlcachegen, qsb).
#
# Writes <output dir>/burrtools.exe, stripped, after checking which DLLs it
# loads and running its self-check. scripts/package-release.sh makes the
# release package of it; CI's package-windows job runs both. How the static
# link works: meson -Dqt_static=true, see scripts/qt_static_link.py and
# src/qtgui/meson.build. The macOS and Linux programs come with the shared
# Qt: scripts/package-qt.sh.
set -euo pipefail

BUILD="${1:-build-static}"
OUT="${2:-artifacts/qt}"
EXE=burrtools.exe
case "$(uname -s)" in
  MINGW* | MSYS*) ;;
  *) echo "build-qt-static.sh: for Windows; elsewhere scripts/package-qt.sh packs the program" >&2; exit 1 ;;
esac

mkdir -p "$BUILD"
# absolute: meson runs the qmake from the build directory and its own
BUILD_ABS="$(cd "$BUILD" && pwd)"

# meson finds the static Qt through its qmake, named in a native file; the
# files stay in the build directory, as meson reads them again whenever it
# regenerates the build.
NATIVE="$BUILD_ABS/qt-static.ini"
PREFIX="${MINGW_PREFIX:-/ucrt64}"
QMAKE="$PREFIX/qt6-static/bin/qmake6.exe"
if [ ! -x "$QMAKE" ]; then
  echo "build-qt-static.sh: no static Qt at $PREFIX/qt6-static;" \
       "install mingw-w64-ucrt-x86_64-qt6-static" >&2
  exit 1
fi
# The qmake is run with a qt.conf of the package's real layout: MSYS2's
# qt6-static 6.12 reports <prefix>/include, <prefix>/qml, <prefix>/plugins
# and bin for the tools, where the package has include/qt6 and
# share/qt6/{qml,plugins,bin} (6.11's qmake reported those)
WRAPPER="$BUILD_ABS/qmake-static.bat"
STATIC="$(cygpath -m "$PREFIX/qt6-static")"
QTCONF="$BUILD_ABS/qt-static.conf"
cat > "$QTCONF" <<CONF
[Paths]
Prefix=$STATIC
Headers=include/qt6
LibraryExecutables=share/qt6/bin
Plugins=share/qt6/plugins
QmlImports=share/qt6/qml
ArchData=share/qt6
Data=share/qt6
Translations=share/qt6/translations
HostPrefix=$STATIC
HostLibraryExecutables=share/qt6/bin
HostData=share/qt6
CONF
printf '@"%s" -qtconf "%s" %%*\r\n' "$(cygpath -w "$QMAKE")" "$(cygpath -w "$QTCONF")" > "$WRAPPER"
QMAKE="$(cygpath -m "$WRAPPER")"
NATIVE="$(cygpath -m "$NATIVE")"
# under both names the build looks for: since meson 1.13 a qmake6 on the PATH
# comes before a qmake named here
printf "[binaries]\nqmake6 = '%s'\nqmake = '%s'\n" "$QMAKE" "$QMAKE" > "$NATIVE.new"
# configured with another qmake: anew
if [ "$(cat "$NATIVE.new")" != "$(cat "$NATIVE" 2>/dev/null)" ]; then
  rm -f "$BUILD_ABS/build.ninja"
  rm -rf "$BUILD_ABS/meson-private" "$BUILD_ABS/meson-info"
fi
mv "$NATIVE.new" "$NATIVE"
if [ ! -f "$BUILD/build.ninja" ]; then
  meson setup "$BUILD" --buildtype=release -Db_ndebug=true -Dpython=disabled \
    -Dqt_gui=enabled -Dqt_static=true --native-file "$NATIVE"
fi
ninja -C "$BUILD" ${JOBS:+-j "$JOBS"} "$EXE"

mkdir -p "$OUT"
rm -f "$OUT/$EXE"
cp "$BUILD/$EXE" "$OUT/$EXE"

# the symbol table is more than half the file
strip -s "$OUT/$EXE"

# none of its DLLs may be one that only MSYS2 has
leaked=""
for dll in $(objdump -p "$OUT/$EXE" | awk '/DLL Name/ { print $3 }'); do
  if [ -e "$PREFIX/bin/$dll" ] && [ ! -e "/c/Windows/System32/$dll" ]; then
    leaked="$leaked $dll"
  fi
done
if [ -n "$leaked" ]; then
  echo "build-qt-static.sh: $EXE needs libraries other computers may not have:$leaked" >&2
  exit 1
fi
"$OUT/$EXE" --self-check
ls -la "$OUT/$EXE"
