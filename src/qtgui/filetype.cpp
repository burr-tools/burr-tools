/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "filetype.h"

#include <QCoreApplication>
#include <QDir>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#elif !defined(Q_OS_MACOS)
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#endif

namespace filetype {

  QString execLine(const QString & program) {
    /* inside quotes " ` $ and \ take a backslash, and the file format takes
     * one more for each of those; % starts a field code */
    QString out;
    for (const QChar c : program) {
      if (c == QLatin1Char('\\'))
        out += QStringLiteral("\\\\\\\\");
      else if (c == QLatin1Char('"') || c == QLatin1Char('`') || c == QLatin1Char('$'))
        out += QStringLiteral("\\\\") + c;
      else if (c == QLatin1Char('%'))
        out += QStringLiteral("%%");
      else
        out += c;
    }
    return QStringLiteral("Exec=\"") + out + QStringLiteral("\" %f");
  }

#ifdef Q_OS_WIN

  namespace {

    const QString kType = QStringLiteral("BurrTools.Puzzle");
    const QString kExtension = QStringLiteral(".xmpuzzle");
    // what the extension opened with before, in the type's own key
    const QString kBefore = QStringLiteral("PreviousType");

    const wchar_t * w(const QString & s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

    /* a key's text value, the default one without a name; empty: none */
    QString read(const QString & key, const QString & name = QString()) {
      DWORD bytes = 0;
      if (RegGetValueW(HKEY_CURRENT_USER, w(key), w(name), RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS)
        return {};
      QString out(int(bytes / sizeof(wchar_t)), QChar(0));
      if (RegGetValueW(HKEY_CURRENT_USER, w(key), w(name), RRF_RT_REG_SZ, nullptr, out.data(), &bytes) != ERROR_SUCCESS)
        return {};
      return out.left(int(bytes / sizeof(wchar_t)) - 1);   // without its final zero
    }

    bool write(const QString & key, const QString & value, const QString & name = QString()) {
      return RegSetKeyValueW(HKEY_CURRENT_USER, w(key), w(name), REG_SZ, w(value),
                             DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }

    bool gone(LSTATUS s) { return s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND; }

    bool drop(const QString & key, const QString & name = QString()) {
      return gone(RegDeleteKeyValueW(HKEY_CURRENT_USER, w(key), w(name)));
    }

    QString key(const Place & p, const QString & sub) { return p.root + QLatin1Char('\\') + sub; }

    QString command(const Place & p) {
      return QLatin1Char('"') + QDir::toNativeSeparators(p.program) + QStringLiteral("\" \"%1\"");
    }

    // 2: the document icon (burrtools.rc)
    QString icon(const Place & p) {
      return QLatin1Char('"') + QDir::toNativeSeparators(p.program) + QStringLiteral("\",-2");
    }

    bool opensHere(const Place & p, const QString & type) {
      return read(key(p, type + QStringLiteral("\\shell\\open\\command"))).compare(command(p), Qt::CaseInsensitive) == 0;
    }

    /* the type of the program the user chose, empty: none. Newer Windows 11
     * keeps it in a second place and leaves an old choice in the first. */
    QString chosen(const Place & p) {
      if (p.choice.isEmpty())
        return {};
      const QString latest = read(p.choice + QStringLiteral("\\UserChoiceLatest\\ProgId"), QStringLiteral("ProgId"));
      return latest.isEmpty() ? read(p.choice + QStringLiteral("\\UserChoice"), QStringLiteral("ProgId")) : latest;
    }

    /* what Explorer shows for a type's files */
    bool describe(const Place & p, const QString & type) {
      const bool named = write(key(p, type), QStringLiteral("BurrTools puzzle"));
      return write(key(p, type + QStringLiteral("\\DefaultIcon")), icon(p)) && named;
    }

    void tell(const Place & p) {
      if (p.live)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
  }

  bool supported(void) { return true; }

  Place standard(void) {
    return { QStringLiteral("Software\\Classes"), QCoreApplication::applicationFilePath(), true,
             QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\") + kExtension };
  }

  bool overruled(const Place & p) {
    const QString type = chosen(p);
    return !type.isEmpty() && type != kType && !opensHere(p, type);
  }

  void describeChosen(const Place & p) {
    const QString type = chosen(p);
    if (type.isEmpty() || type == kType || !opensHere(p, type))
      return;
    // an icon that is not one of ours stays: somebody put it there
    const QString now = read(key(p, type + QStringLiteral("\\DefaultIcon")));
    if (now == icon(p) || !(now.isEmpty() || now.endsWith(QStringLiteral("\",-2"))))
      return;
    describe(p, type);
    tell(p);
  }

  bool registered(const Place & p) {
    return read(key(p, kExtension)) == kType && opensHere(p, kType);
  }

  bool add(const Place & p) {
    const QString type = key(p, kType), extension = key(p, kExtension);
    const QString before = read(extension);
    bool ok = describe(p, kType);
    ok = write(type + QStringLiteral("\\shell\\open\\command"), command(p)) && ok;
    if (!before.isEmpty() && before != kType)
      ok = write(type, before, kBefore) && ok;
    // Open with lists it even where the user has chosen another program,
    // which Windows lets nobody but the user change
    ok = write(extension + QStringLiteral("\\OpenWithProgids"), QString(), kType) && ok;
    ok = write(extension, kType) && ok;
    tell(p);
    return ok;
  }

  bool remove(const Place & p) {
    if (!registered(p))
      return true;
    const QString type = key(p, kType), extension = key(p, kExtension);
    const QString before = read(type, kBefore);
    bool ok = before.isEmpty() ? drop(extension) : write(extension, before);
    ok = drop(extension + QStringLiteral("\\OpenWithProgids"), kType) && ok;
    ok = gone(RegDeleteTreeW(HKEY_CURRENT_USER, w(type))) && ok;
    tell(p);
    return ok;
  }

#elif defined(Q_OS_MACOS)

  bool supported(void) { return false; }
  Place standard(void) { return {}; }
  bool registered(const Place &) { return false; }
  bool overruled(const Place &) { return false; }
  void describeChosen(const Place &) {}
  bool add(const Place &) { return false; }
  bool remove(const Place &) { return false; }

#else

  namespace {

    const QString kEntry = QStringLiteral("/applications/burrtools.desktop");
    const QString kMime = QStringLiteral("/mime/packages/burrtools.xml");
    const QString kIcons = QStringLiteral(":/burrtools/linux/icons");

    bool put(const QString & file, const QByteArray & data) {
      if (!QDir().mkpath(QFileInfo(file).path()))
        return false;
      QSaveFile f(file);
      return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
    }

    QByteArray resource(const QString & name) {
      QFile f(name);
      return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    bool drop(const QString & file) { return !QFile::exists(file) || QFile::remove(file); }

    /* `fn(resource, its file below the data directory)` for every icon */
    template <class F>
    void eachIcon(const Place & p, F fn) {
      QDirIterator it(kIcons, QDir::Files, QDirIterator::Subdirectories);
      while (it.hasNext()) {
        const QString from = it.next();
        fn(from, p.root + QStringLiteral("/icons") + from.mid(kIcons.size()));
      }
    }

    /* The desktop's lists of types, programs and icons are made anew by
     * tools of the system. One that is missing leaves its list to the next
     * login; on the way out nothing waits for them. */
    void tell(const Place & p, bool added) {
      if (!p.live)
        return;
      QString script = QStringLiteral(
        "update-mime-database \"$1/mime\"; update-desktop-database \"$1/applications\"; "
        // only a cache that is there: a new one would hide the icons other
        // programs put beside ours later without renewing it
        "if [ -e \"$1/icons/hicolor/icon-theme.cache\" ]; then gtk-update-icon-cache -f -t \"$1/icons/hicolor\"; "
        "else touch \"$1/icons/hicolor\"; fi; ");
      if (added)
        script += QStringLiteral("xdg-mime default burrtools.desktop application/x-burrtools-puzzle; ");
      QProcess tools;
      tools.setProgram(QStringLiteral("sh"));
      tools.setArguments({ QStringLiteral("-c"), script, QStringLiteral("sh"), p.root });
      tools.setStandardOutputFile(QProcess::nullDevice());
      tools.setStandardErrorFile(QProcess::nullDevice());
      tools.startDetached();
    }
  }

  bool supported(void) { return true; }

  Place standard(void) {
    /* Inside an AppImage the program's own path is gone when it quits: the
     * image it is. Every program an AppImage starts inherits APPIMAGE and
     * APPDIR, where the image is mounted, so they are another program's
     * unless this one runs from there. */
    const QString self = QCoreApplication::applicationFilePath();
    const QString image = qEnvironmentVariable("APPIMAGE");
    const QString mount = QFileInfo(qEnvironmentVariable("APPDIR")).canonicalFilePath();
    const bool inside = !image.isEmpty() && !mount.isEmpty() && self.startsWith(mount + QLatin1Char('/'));
    return { QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation), inside ? image : self, true, {} };
  }

  bool overruled(const Place &) { return false; }
  void describeChosen(const Place &) {}

  bool registered(const Place & p) {
    return resource(p.root + kEntry).split('\n').contains(execLine(p.program).toUtf8());
  }

  bool add(const Place & p) {
    QByteArray entry = resource(QStringLiteral(":/burrtools/linux/burrtools.desktop"));
    entry.replace("Exec=burrtools %f", execLine(p.program).toUtf8());
    bool ok = true;
    eachIcon(p, [&](const QString & from, const QString & to) { ok = put(to, resource(from)) && ok; });
    ok = put(p.root + kMime, resource(QStringLiteral(":/burrtools/linux/burrtools-mime.xml"))) && ok;
    // last: registered() goes by it
    ok = ok && put(p.root + kEntry, entry);
    tell(p, true);
    return ok;
  }

  bool remove(const Place & p) {
    if (!registered(p))
      return true;
    bool ok = drop(p.root + kEntry);
    ok = drop(p.root + kMime) && ok;
    eachIcon(p, [&](const QString &, const QString & to) { ok = drop(to) && ok; });
    tell(p, false);
    return ok;
  }

#endif
}
