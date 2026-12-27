#!/usr/bin/env bash
# Pack burrtools, the Qt GUI, for macOS and Linux as releases ship it: one
# file to start, with the shared Qt it was built with inside.
#
#   macOS   BurrTools.app, by macdeployqt, zipped:
#           BurrTools-<version>-macos-<arch>-app.zip
#   Linux   an AppImage, by linuxdeploy and its Qt plugin:
#           burrtools-<version>-linux-<arch>.AppImage
#
# (Windows links a static Qt in instead: scripts/build-qt-static.sh.)
#
# usage: scripts/package-qt.sh [build dir] [output dir]
#        (defaults: build-rel, artifacts/qt; run from the project root)
#
# scripts/package-release.sh puts the result into the release package. An
# AppImage runs on systems with a glibc as new as the build machine's, so
# releases build it in the container of scripts/linux-release.Dockerfile.
set -euo pipefail

BUILD="${1:-build-rel}"
OUT="${2:-artifacts/qt}"
VERSION="${VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}"
ARCH="$(uname -m)"
# Qt Quick Controls styles other than Basic, which main() sets and the
# program never leaves
STYLES="FluentWinUI3 Fusion Imagine Material Universal"

mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK:?}"' EXIT

# smoke <program>: it must start on its own, so its main window is drawn once
# with the Qt it was built against out of sight; a missing library, plugin or
# QML module (on macOS a bad signature too) fails here
smoke() {
  env -u QT_PLUGIN_PATH -u QML2_IMPORT_PATH -u QML_IMPORT_PATH -u LD_LIBRARY_PATH \
    -u DYLD_LIBRARY_PATH -u DYLD_FRAMEWORK_PATH BURRTOOLS_QT_SETTINGS="$WORK/smoke.rc" \
    "$@" "--screenshot=$WORK/smoke.png"
  test -s "$WORK/smoke.png"
}

case "$(uname -s)" in

  Darwin)
    scripts/make-macos-app.sh "$BUILD/burrtools" BurrTools org.burrtools.burrtools Owner "$WORK" "$VERSION"
    APP="$WORK/BurrTools.app/Contents"
    macdeployqt "$WORK/BurrTools.app" -qmldir=src/qtgui/qml
    # what the QML imports pull in but the program never loads: the other
    # styles, and plugin types such as SQL drivers, networking and TLS
    for style in $STYLES iOS macOS; do
      rm -rf "${APP:?}/Resources/qml/QtQuick/Controls/$style"
    done
    rm -rf "${APP:?}/Resources/qml/QtQuick/NativeStyle"
    for fw in FluentWinUI3StyleImpl Fusion FusionStyleImpl Imagine ImagineStyleImpl Material MaterialStyleImpl \
              Universal UniversalStyleImpl IOSStyleImpl MacOSStyleImpl; do
      rm -rf "${APP:?}/Frameworks/QtQuickControls2$fw.framework"
    done
    rm -rf "${APP:?}/PlugIns/"{sqldrivers,networkinformation,tls,qmltooling,generic}
    # Qt's binaries hold code for Intel and Apple Silicon Macs, the program
    # only this one's: the other half goes
    find "$APP" -type f | while read -r f; do
      if archs="$(lipo -archs "$f" 2>/dev/null)" && [ "$archs" != "$ARCH" ]; then
        lipo "$f" -thin "$ARCH" -output "$WORK/thin"
        cat "$WORK/thin" > "$f"     # keeps the file's mode
      fi
    done
    # the build rpath to the Qt it was built against (meson.build) has no
    # place on another Mac, and would hide a framework missing from the bundle
    BIN="$APP/MacOS/burrtools"
    otool -l "$BIN" | awk '/LC_RPATH/ { getline; getline; print $2 }' | { grep -v '^@' || true; } |
      while read -r rp; do install_name_tool -delete_rpath "$rp" "$BIN"; done
    # all this voids the ad-hoc signatures, without which Apple Silicon
    # refuses to run a binary: sign the whole bundle again
    codesign --force --deep --sign - "$WORK/BurrTools.app"
    codesign --verify --deep --strict "$WORK/BurrTools.app"
    smoke "$BIN"
    ditto -c -k --keepParent "$WORK/BurrTools.app" "$OUT/BurrTools-$VERSION-macos-$ARCH-app.zip"
    du -sh "$WORK/BurrTools.app"
    ;;

  Linux)
    APPDIR="$WORK/AppDir"
    mkdir "$WORK/tools"
    for t in linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage \
             linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage; do
      curl -fsSL --retry 5 -o "$WORK/tools/$(basename "$t")" "https://github.com/$t"
    done
    chmod +x "$WORK/tools/"*
    # linuxdeploy takes square icons of the usual sizes only; the source is
    # neither (1066 x 1093), so fit it into 256 and pad it out square
    convert mac/icon-source.png -resize 256x256 -background none -gravity center -extent 256x256 \
      "$WORK/burrtools.png"
    cat > "$WORK/burrtools.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=BurrTools
Comment=Design and solve interlocking burr puzzles
Exec=burrtools
Icon=burrtools
Categories=Game;LogicGame;Education;
DESKTOP
    export PATH="$WORK/tools:$PATH"       # the Qt plugin is found by name
    export APPIMAGE_EXTRACT_AND_RUN=1     # CI runners and containers have no FUSE
    export QML_SOURCES_PATHS="$PWD/src/qtgui/qml"
    export QMAKE="${QMAKE:-$(command -v qmake6 || command -v qmake)}"
    # Wayland beside X11: one plugin since Qt 6.10, two before; and OpenGL on
    # it, which linuxdeploy's Qt plugin does not know of
    PLUGINS="$("$QMAKE" -query QT_INSTALL_PLUGINS)"
    EXTRA_PLATFORM_PLUGINS="$(cd "$PLUGINS/platforms" && ls libqwayland*.so | paste -sd ';')"
    export EXTRA_PLATFORM_PLUGINS
    EGL=wayland-graphics-integration-client
    mkdir -p "$APPDIR/usr/plugins/$EGL"
    cp "$PLUGINS/$EGL/libqt-plugin-wayland-egl.so" "$APPDIR/usr/plugins/$EGL/"
    linuxdeploy-x86_64.AppImage --appdir "$APPDIR" \
      --deploy-deps-only "$APPDIR/usr/plugins/$EGL" \
      --executable "$BUILD/burrtools" \
      --desktop-file "$WORK/burrtools.desktop" \
      --icon-file "$WORK/burrtools.png" \
      --plugin qt
    # what the program never loads: the other styles, networking and TLS
    # plugins, and Qt's translations
    for style in $STYLES; do
      rm -rf "${APPDIR:?}/usr/qml/QtQuick/Controls/$style" "${APPDIR:?}/usr/lib/libQt6QuickControls2$style"*
    done
    rm -rf "${APPDIR:?}/usr/plugins/"{networkinformation,tls} "${APPDIR:?}/usr/translations"
    # what it takes from the system has to be on every desktop: glibc and the
    # C++ runtime, the graphics drivers' libraries, X11, Wayland, and fonts
    find "$APPDIR/usr" -type f \( -name '*.so*' -o -path '*/bin/burrtools' \) > "$WORK/binaries"
    outside="$(xargs -d '\n' objdump -p < "$WORK/binaries" | awk '/NEEDED/ { print $2 }' | sort -u |
      while read -r so; do
        [ -e "$APPDIR/usr/lib/$so" ] || case "$so" in
          ld-linux* | libc.so.* | libm.so.* | libdl.so.* | libpthread.so.* | librt.so.* | libresolv.so.*) ;;
          libstdc++.so.* | libgcc_s.so.*) ;;
          libGL.so.* | libGLX.so.* | libOpenGL.so.* | libEGL.so.*) ;;
          libX11.so.* | libX11-xcb.so.* | libxcb.so.* | libwayland-client.so.*) ;;
          libfontconfig.so.* | libfreetype.so.* | libz.so.*) ;;
          libcom_err.so.2 | libgpg-error.so.0) ;;   # for D-Bus and Kerberos; linuxdeploy leaves them out too
          *) echo "$so" ;;
        esac
      done)"
    if [ -n "$outside" ]; then
      echo "package-qt.sh: burrtools needs libraries other computers may not have:" $outside >&2
      exit 1
    fi
    echo "the newest glibc it needs: $(xargs -d '\n' objdump -T < "$WORK/binaries" |
      grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -n 1)"
    IMAGE="$OUT/burrtools-$VERSION-linux-$ARCH.AppImage"
    LDAI_OUTPUT="$IMAGE" linuxdeploy-x86_64.AppImage --appdir "$APPDIR" --output appimage
    du -sh "$APPDIR"
    # on a virtual screen, by Qt Quick's software renderer, which needs no GPU
    QT_QUICK_BACKEND=software smoke xvfb-run -a "$IMAGE"
    ;;

  *)
    echo "package-qt.sh: for macOS and Linux; on Windows scripts/build-qt-static.sh makes the program" >&2
    exit 1
    ;;
esac

ls -la "$OUT"
