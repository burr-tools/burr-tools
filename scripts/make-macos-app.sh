#!/bin/bash
# Make <output dir>/<name>.app of a program: a bundle with its icons, the
# .xmpuzzle document type and the oldest macOS it runs on, signed ad hoc. For
# create-macos-bundle.sh (BurrTools Legacy) and package-qt.sh (BurrTools,
# which then gets its Qt).
#
# usage: scripts/make-macos-app.sh <program> <name> <bundle id> <rank> <icon in mac/> <output dir> <version>
#        (run from the project root; the output dir must hold no such app yet)
#
# The rank decides which app Finder opens an .xmpuzzle file with when both
# are installed: Owner before Alternate.
set -euo pipefail

USAGE="usage: make-macos-app.sh <program> <name> <bundle id> <rank> <icon in mac/> <output dir> <version>"
PROGRAM="${1:?$USAGE}"
NAME="${2:?$USAGE}"
ID="${3:?$USAGE}"
RANK="${4:?$USAGE}"
ICON="${5:?$USAGE}"
OUT="${6:?$USAGE}"
VERSION="${7:?$USAGE}"
# macOS wants numbers: no "v", and for the build version no suffix either
SHORT_VERSION="${VERSION#v}"
BUNDLE_VERSION="${SHORT_VERSION%%-*}"

BUNDLE="${OUT}/${NAME}.app"
EXE="$(basename "${PROGRAM}")"
if [ -e "${BUNDLE}" ]; then
	echo "make-macos-app.sh: ${BUNDLE} exists" >&2
	exit 1
fi
mkdir -p "${BUNDLE}/Contents/MacOS" "${BUNDLE}/Contents/Resources"
cp "${PROGRAM}" "${BUNDLE}/Contents/MacOS/${EXE}"
chmod +x "${BUNDLE}/Contents/MacOS/${EXE}"
# made by design/app-icon/make-icons.js, legacy's by scripts/make-macos-icons.sh
cp "mac/${ICON}.icns" mac/BurrToolsDoc.icns "${BUNDLE}/Contents/Resources/"
# the app is also a download of its own (BurrTools-*-app.zip): the licences go with it
mkdir "${BUNDLE}/Contents/Resources/Licenses"
cp COPYING THIRD-PARTY.md src/qtgui/resources/fonts/OFL-Selawik.txt licenses/*.txt \
	"${BUNDLE}/Contents/Resources/Licenses/"
# the macOS the binary was linked for (-Dmacos_deployment_target,
# -Dqt_macos_deployment_target), not a copy of the default that a build
# with another target would contradict
MINOS="$(vtool -show-build "${PROGRAM}" | sed -n 's/^ *minos //p' | head -n 1)"
if [ -z "${MINOS}" ]; then
	echo "make-macos-app.sh: ${PROGRAM} does not say which macOS it needs" >&2
	exit 1
fi
cat > "${BUNDLE}/Contents/Info.plist" << EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>${EXE}</string>
	<key>CFBundleIdentifier</key>
	<string>${ID}</string>
	<key>CFBundleName</key>
	<string>${NAME}</string>
	<key>CFBundleDisplayName</key>
	<string>${NAME}</string>
	<key>CFBundleIconFile</key>
	<string>${ICON}</string>
	<key>CFBundleVersion</key>
	<string>${BUNDLE_VERSION}</string>
	<key>CFBundleShortVersionString</key>
	<string>${SHORT_VERSION}</string>
	<key>CFBundlePackageType</key>
	<string>APPL</string>
	<key>CFBundleSignature</key>
	<string>BTLS</string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>NSHighResolutionCapable</key>
	<true/>
	<key>LSMinimumSystemVersion</key>
	<string>${MINOS}</string>
	<key>NSHumanReadableCopyright</key>
	<string>Copyright (C) 2003-2027 the BurrTools contributors. GNU General Public License, version 3</string>
	<key>CFBundleDocumentTypes</key>
	<array>
		<dict>
			<key>CFBundleTypeExtensions</key>
			<array>
				<string>xmpuzzle</string>
			</array>
			<key>CFBundleTypeName</key>
			<string>BurrTools Puzzle File</string>
			<key>CFBundleTypeIconFile</key>
			<string>BurrToolsDoc</string>
			<key>CFBundleTypeRole</key>
			<string>Editor</string>
			<key>LSHandlerRank</key>
			<string>${RANK}</string>
		</dict>
	</array>
</dict>
</plist>
EOF
# the whole bundle, ad hoc: Apple Silicon runs nothing unsigned
codesign --force --sign - "${BUNDLE}"
echo "App bundle created: ${NAME}.app (macOS ${MINOS} and later)"
