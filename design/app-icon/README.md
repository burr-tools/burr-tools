# The BurrTools icon

An assembled six-piece burr seen along its diagonal, one colour for each
direction. `node make-icons.js` draws it (`burr.js` has the geometry) and
writes everything below; it needs `playwright-core` and Google Chrome.
Paths are from the root of the repository.

| Files | For |
|---|---|
| `design/app-icon/svg/burrtools.svg`, `burrtools-small.svg` | the drawing: six pieces from 48 px, three bars up to 32 px |
| `design/app-icon/svg/burrtools-macos*.svg`, `burrtools-avatar.svg`, `burrtools-document*.svg` | on the macOS plate, on a full square, on a sheet for puzzle files (up to 32 px one drawing for each size) |
| `src/qtgui/burrtools.ico` | the Windows program and its windows (`src/qtgui/burrtools.rc`), 16 to 256 px |
| `src/qtgui/burrtools-document.ico` | puzzle files on Windows (`src/qtgui/filetype.cpp`) |
| `mac/BurrTools.icns`, `mac/BurrToolsDoc.icns` | the macOS app and its puzzle files (`scripts/make-macos-app.sh`) |
| `linux/icons/hicolor/` | the windows and puzzle files on Linux (`src/qtgui/resources/linux.qrc`), the AppImage and the About box; an icon theme folder, 16 to 512 px and scalable |
| `design/app-icon/web/` | the web site: favicon (`.ico`, `.svg`), touch icon, 192 and 512 px |
| `design/app-icon/github/avatar.png` | the organization's picture |

BurrTools Legacy keeps the icon it had, `mac/BurrToolsLegacy.icns`.
