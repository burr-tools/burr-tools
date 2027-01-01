#!/usr/bin/env python3
"""Forward slashes in the resource paths meson's qt.qml_module writes.

meson's Qt module joins the module's resource prefix with os.path.join. MSYS2's
Python uses '/' when MSYSTEM is set (an MSYS2 shell, CI) but '\\' when it is
not (meson or ninja run from PowerShell or cmd, a reconfigure included), and a
plain Windows Python always uses '\\'. Qt's resource paths are '/'-only, so the
module's QML is then compiled in at ':/qt\\qml\\BurrTools\\Ui' and every type in
it "is not a type". The two places that matter:

  * the .qrc files' <qresource prefix="/qt\\qml\\..."> (the QML and the qmldir)
  * the qmldir's "prefer :/qt\\qml\\.../" line

The files' own <file> paths stay as they are: they are file system paths,
which rcc reads either way. meson writes these files when it configures, so
src/qtgui/qml/meson.build runs this right after qt.qml_module(), on Windows.
A file already right is left untouched (and keeps its time stamp).

usage: fix_qml_module_paths.py FILE...
"""
import re
import sys


def fix(text):
    text = re.sub(r'(<qresource prefix=")([^"]*)(")',
                  lambda m: m.group(1) + m.group(2).replace('\\', '/') + m.group(3), text)
    # meson writes the qmldir in text mode: CRLF on Windows
    text = re.sub(r'^(prefer :)([^\r\n]*)',
                  lambda m: m.group(1) + m.group(2).replace('\\', '/'), text, flags=re.M)
    return text


def main(paths):
    for path in paths:
        with open(path, encoding='utf-8', newline='') as f:
            text = f.read()
        fixed = fix(text)
        if fixed != text:
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(fixed)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
