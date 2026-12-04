# Selawik

`selawk.ttf` (Regular), `selawksb.ttf` (Semibold) and `selawkb.ttf` (Bold) are
Selawik 1.01, Microsoft's open-source font made with Segoe UI's metrics:
https://github.com/microsoft/Selawik, release 1.01 (Selawik_Release.zip,
SHA-256 3f62c51e05e3b5a1e6241cf92a371f0be2ea1183aa87b30718bbd40832a8d423),
unmodified. Licensed under the SIL Open Font License 1.1 (`OFL-Selawik.txt`);
"Selawik" is a Reserved Font Name, so a modified copy must be renamed.

burrtools-qt uses it where there is no Segoe UI and no system UI font of
its own -- Linux and the other Unix desktops -- so that text takes exactly
the room it takes on Windows, which the layout is measured against
(src/qtgui/app.cpp).
