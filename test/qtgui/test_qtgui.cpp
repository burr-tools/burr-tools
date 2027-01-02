/* Qt Test cases for the redesigned GUI's C++ side: the controllers, the
 * theme and the icon provider, driven without any window
 * (QT_QPA_PLATFORM=offscreen). The toolkit-free logic underneath them is
 * covered by the [ui] cases in test_burrtools; these check the Qt layer:
 * signals, persistence and the asynchronous document flows.
 *
 * Example files are read relative to the project root, the test's working
 * directory.
 */
#include "app.h"
#include "commandcontroller.h"
#include "documentcontroller.h"
#include "earlydevice.h"
#include "filetype.h"
#include "guarded.h"
#include "iconprovider.h"
#include "keyboardcues.h"
#include "nativedialogs.h"
#include "popupwindowstyle.h"
#include "layoutcontroller.h"
#include "offscreenrenderer.h"
#include "qmloutlines.h"
#include "test_gpu.h"
#include "selfcheck.h"
#include "settingscontroller.h"
#include "shapesmodel.h"
#include "statuscontroller.h"
#include "theme.h"
#include "updatecontroller.h"
#include "test_editor.h"
#include "test_inspector.h"
#include "test_voxeltypes.h"
#include "test_puzzle.h"
#include "test_builds.h"
#include "test_saving.h"
#include "test_solver.h"
#include "test_viewport.h"

#include "../../src/tools/httpget.h"
#include "../../src/uicore/commands.h"
#include "../../src/uicore/palette.h"
#include "../../src/uicore/shapelist.h"
#include "../../src/lib/problem.h"
#include "../../src/lib/puzzle.h"
#include "../../src/lib/stl_2.h"
#include "../../src/lib/voxel.h"
#include "../../src/lib/bt_assert.h"
#include "../../src/tools/cliargs.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJSEngine>
#include <QKeyEvent>
#include <QMetaMethod>
#include <QMouseEvent>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QRawFont>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QHash>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QTimer>
#include <qpa/qplatformdialoghelper.h>

#include <ctime>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#endif

#include "../fdcompat.h"

namespace {

  /* A file in standard input's place, for as long as this lives. */
  class StdinFrom {

    public:

      explicit StdinFrom(const char * file) : saved(btfd::dup(btcli::stdinDescriptor())) {
        const int fd = btfd::openRead(file);
        if (saved < 0 || fd < 0 || btfd::dup2(fd, btcli::stdinDescriptor()) < 0)
          qFatal("could not put %s on standard input", file);
        btfd::close(fd);
      }

      ~StdinFrom() {
        btfd::dup2(saved, btcli::stdinDescriptor());
        btfd::close(saved);
      }

      StdinFrom(const StdinFrom &) = delete;
      StdinFrom & operator=(const StdinFrom &) = delete;

    private:

      int saved;
  };

  /* An App on scratch settings files: settings.rc (new GUI) and legacy.rc
   * (what it may seed from), both in a temporary directory.
   */
  struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<App> app;

    QString file(const char * name) const { return dir.filePath(QString::fromLatin1(name)); }

    void writeLegacy(const QByteArray & text) {
      QFile f(file("legacy.rc"));
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(text);
    }

    void make() {
      app = std::make_unique<App>(file("settings.rc"), file("legacy.rc"));
    }
  };

  /* a copy of an example in a folder of its own, opened: removing the
   * folder makes the next save fail */
  QString openCopy(Fixture & f, DocumentController * d) {
    const QString folder = f.file("doc");
    if (!QDir().mkpath(folder))
      return QString();
    const QString path = folder + QStringLiteral("/p.xmpuzzle");
    if (!QFile::copy(QStringLiteral("examples/PelikanBurr.xmpuzzle"), path)
        || !QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner) || !d->loadPath(path))
      return QString();
    return folder;
  }

  bool writeFile(const QString & path, const QByteArray & text) {
    QFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
  }

  /* Every signal an object has, counted: did anything at all happen? */
  class AnySignal {
  public:
    explicit AnySignal(QObject * o) {
      const QMetaObject * m = o->metaObject();
      for (int i = 0; i < m->methodCount(); i++)
        if (m->method(i).methodType() == QMetaMethod::Signal && m->method(i).access() == QMetaMethod::Public
            && m->method(i).name() != "destroyed" && m->method(i).name() != "objectNameChanged")
          spies.push_back(std::make_unique<QSignalSpy>(o, m->method(i)));
    }
    int count(void) const {
      int n = 0;
      for (const auto & s : spies)
        n += int(s->count());
      return n;
    }
    void clear(void) {
      for (auto & s : spies)
        s->clear();
    }
  private:
    std::vector<std::unique_ptr<QSignalSpy>> spies;
  };

  /* QDesktopServices hands https links here instead of to a browser */
  class UrlCatcher : public QObject {
    Q_OBJECT
  public:
    QList<QUrl> urls;
  public slots:
    void open(const QUrl & u) { urls << u; }
  };
}

// ---------------------------------------------------------------------------

class TestTheme : public QObject {
  Q_OBJECT

private slots:

  /* Section 6: "Respect OS reduce motion by setting durations to 0" --
   * every duration the theme hands out, the toolbar's fade, and the 3D
   * view's snaps, which end at once (C13: "snap instantly") */
  void reducedMotionStopsEveryAnimation() {
    Fixture f;
    f.make();
    Theme * t = Theme::instance();
    QVERIFY(t);
    auto restore = qScopeGuard([t] { t->setReducedMotionForTesting(-1); });
    t->setReducedMotionForTesting(0);
    QVERIFY(!t->reducedMotion());
    QCOMPARE(t->durCollapse(), 200);
    QCOMPARE(t->durChevron(), 150);
    QCOMPARE(t->durSwitch(), 150);
    ViewportController * v = f.app->viewport();
    v->turn(btui::ViewCube::Arrow::Left);
    QVERIFY(v->animating());                         // a 360 ms snap under way
    v->tick(1000);

    QSignalSpy changed(t, &Theme::changed);
    t->setReducedMotionForTesting(1);
    QCOMPARE(changed.count(), 1);
    QVERIFY(t->reducedMotion());
    for (int d : { t->durCollapse(), t->durChevron(), t->durReorder(), t->durSwitch(), t->toolbarFade() })
      QCOMPARE(d, 0);
    QCOMPARE(t->durFlash(), 2400);                  // how long a message stays is no motion
    const btui::Quat before = v->camera().orientation();
    v->turn(btui::ViewCube::Arrow::Left);
    QVERIFY(!v->animating());                        // there at once
    QVERIFY(btui::angleBetween(before, v->camera().orientation()) > 1.0f);
  }

  void parsesTheTokenColourForms() {
    QCOMPARE(Theme::parseColor(QStringLiteral("#2f6df6")), QColor(0x2f, 0x6d, 0xf6));
    QColor c = Theme::parseColor(QStringLiteral("rgba(47,109,246,0.12)"));
    QCOMPARE(c.red(), 47);
    QCOMPARE(c.blue(), 246);
    QVERIFY(qAbs(c.alphaF() - 0.12f) < 0.01f);
    QVERIFY(!Theme::parseColor(QStringLiteral("nonsense")).isValid());
  }

  /* design-tokens §2's sizes, as the token file has them (font.size.*).
   * They read 0 until 2026-12: a Text's font.pixelSize of 0 is ignored, and
   * every one of them showed in the application font's size instead. */
  void theFontSizesAreTheTokens() {
    Theme t(nullptr);
    QCOMPARE(t.fontDialogTitle(), 15.0);
    QCOMPARE(t.fontBody(), 13.0);
    QCOMPARE(t.fontActionTitle(), 12.5);
    QCOMPARE(t.fontSecondary(), 12.0);
    QCOMPARE(t.fontMicro(), 11.0);
    QCOMPARE(t.fontCaption(), 10.5);
    QCOMPARE(t.fontKeyBadge(), 9.5);
  }

  void theAppFontIsTheTokensStack() {
    // design-tokens §2: -apple-system, Segoe UI, Inter, Roboto, Helvetica
    // Neue, Arial -- the system UI font only on macOS, no generic family
    const QStringList stack = Theme::instance()->fontFamilies();
#ifdef Q_OS_MACOS
    QCOMPARE(stack.size(), 6);
    QCOMPARE(stack.at(1), QStringLiteral("Segoe UI"));
#else
    QCOMPARE(stack, QStringList({ QStringLiteral("Segoe UI"), QStringLiteral("Inter"), QStringLiteral("Roboto"),
                                  QStringLiteral("Helvetica Neue"), QStringLiteral("Arial") }));
#endif
    QTemporaryDir dir;
    App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
#if defined(Q_OS_WIN)
    // one family: fallback families would make Qt read every installed font
    // at the first text (App's constructor)
    QCOMPARE(QGuiApplication::font().families(), QStringList{ stack.first() });
#elif defined(Q_OS_MACOS)
    QCOMPARE(QGuiApplication::font().families(), stack);
#else
    // Selawik first, which comes with the program: Segoe UI's metrics
    QCOMPARE(QGuiApplication::font().families(), QStringList{ QStringLiteral("Selawik") } + stack);
#endif
  }

  /* The UI's own text has only characters Segoe UI has (Windows' app font,
   * App). One it lacks -- an emoji, a geometric arrow -- makes Qt look for a
   * fallback font where the text is laid out, which reads every installed
   * font: 0.3-0.8 s at every start. String literals of the QML (but the
   * gallery, a developer's page) and of the command table are checked;
   * comments may say what they like. */
  // the characters above ASCII in the UI's own string literals (the QML but
  // the gallery, the command table), outside // and /* */ comments
  static QMap<char32_t, QString> uiCharacters(void) {
    QStringList files;
    for (const QString & f : QDir(QStringLiteral("src/qtgui/qml")).entryList({ QStringLiteral("*.qml") }))
      if (f != QLatin1String("Gallery.qml"))
        files << QStringLiteral("src/qtgui/qml/") + f;
    files << QStringLiteral("src/uicore/commands.cpp");
    QMap<char32_t, QString> used;     // a character, a file that has it
    for (const QString & path : files) {
      QFile f(path);
      if (!f.open(QIODevice::ReadOnly))
        continue;
      const QString text = QString::fromUtf8(f.readAll());
      enum { Code, Line, Block, Str } state = Code;
      QChar quote;
      for (qsizetype i = 0; i < text.size(); i++) {
        const QChar c = text.at(i), next = i + 1 < text.size() ? text.at(i + 1) : QChar();
        switch (state) {
          case Code:
            if (c == u'/' && next == u'/') state = Line;
            else if (c == u'/' && next == u'*') state = Block;
            else if (c == u'"' || c == u'\'') { state = Str; quote = c; }
            break;
          case Line:
            if (c == u'\n') state = Code;
            break;
          case Block:
            if (c == u'*' && next == u'/') { state = Code; i++; }
            break;
          case Str:
            if (c == u'\\') i++;
            else if (c == quote || c == u'\n') state = Code;
            else if (c.unicode() > 127) {
              const char32_t u = c.isHighSurrogate() && next.isLowSurrogate() ? QChar::surrogateToUcs4(c, next) : c.unicode();
              used.insert(u, path);
              if (u > 0xFFFF) i++;
            }
            break;
        }
      }
    }
    return used;
  }

  void uiTextNeedsNoFallbackFont() {
    const QMap<char32_t, QString> used = uiCharacters();
    QVERIFY(used.size() > 5);
    const auto missingIn = [&](const QRawFont & font, std::initializer_list<char32_t> allowed) {
      QStringList missing;
      for (auto it = used.begin(); it != used.end(); ++it)
        if (!font.supportsCharacter(it.key()) && std::find(allowed.begin(), allowed.end(), it.key()) == allowed.end())
          missing << QStringLiteral("%1: U+%2").arg(it.value()).arg(uint(it.key()), 4, 16, QLatin1Char('0'));
      return missing;
    };
    // Selawik, which Linux and the other Unix desktops draw the UI in: all but
    // the arrows, the sort triangles and the minus sign, which come from the
    // next family there
    QVERIFY(App::registerBundledFonts());
    const QRawFont selawik = QRawFont::fromFont(QFont(QStringLiteral("Selawik")));
    QVERIFY(selawik.isValid());
    QCOMPARE(selawik.familyName(), QStringLiteral("Selawik"));
    const QStringList selawikMissing =
        missingIn(selawik, { U'←', U'↑', U'→', U'↓', U'▲', U'▼', U'−' });   // ← ↑ → ↓ ▲ ▼ −
    QVERIFY2(selawikMissing.isEmpty(), qPrintable(selawikMissing.join(QStringLiteral(", "))));
#ifdef Q_OS_WIN
    // Segoe UI, alone on Windows: a fallback there costs the start-up a font scan
    const QRawFont segoe = QRawFont::fromFont(QFont(QStringLiteral("Segoe UI")));
    QVERIFY(segoe.isValid());
    const QStringList segoeMissing = missingIn(segoe, {});
    QVERIFY2(segoeMissing.isEmpty(), qPrintable(segoeMissing.join(QStringLiteral(", "))));
#endif
  }

  /* Every panel and dialog opens with a wireframe of itself: a "// Wireframe"
   * comment block whose circled numbers (① ...) each mark, exactly once, the
   * code below that draws that part -- so the drawing and the code can be
   * read side by side (src/qtgui/README.md, "Reading the QML"). */
  void everyPanelAndDialogHasAWireframeNumberedToItsCode() {
    const QDir dir(QStringLiteral("src/qtgui/qml"));
    QStringList files = { "Main.qml", "WorkspaceRail.qml", "CollapsedRail.qml", "CollapsedShapes.qml", "ShapesCard.qml",
                          "CollapsedProblems.qml", "CollapsedSections.qml", "PuzzleLeftCard.qml", "PuzzleRightCard.qml",
                          "SolverLeftCard.qml", "SolverRightCard.qml", "MovementsPanel.qml", "SolverPlayer.qml",
                          "ViewportCard.qml", "VoxelEditorCard.qml", "ColourFooter.qml", "Inspector.qml", "StatusBar.qml",
                          "AppMenuBar.qml", "DisplayMenu.qml" };
    for (const QString & f : dir.entryList({ QStringLiteral("*Dialog.qml") }))
      if (f != QLatin1String("BtDialog.qml"))     // the frame the dialogs share
        files << f;
    QVERIFY(files.size() > 15);
    const auto isMarker = [](QChar c) { return c.unicode() >= 0x2460 && c.unicode() <= 0x2473; };
    const auto number = [](QChar c) { return QStringLiteral("marker %1").arg(c.unicode() - 0x2460 + 1); };
    QStringList problems;
    for (const QString & name : files) {
      QFile f(dir.filePath(name));
      QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(name));
      const QStringList lines = QString::fromUtf8(f.readAll()).split(u'\n');
      qsizetype i = 0;
      while (i < lines.size() && !lines.at(i).startsWith(QLatin1String("// Wireframe")))
        i++;
      if (i == lines.size()) {
        problems << name + QStringLiteral(": no \"// Wireframe\" header");
        continue;
      }
      QSet<QChar> drawn;
      for (; i < lines.size() && lines.at(i).startsWith(QLatin1String("//")); i++)
        for (QChar c : lines.at(i))
          if (isMarker(c))
            drawn << c;
      QHash<QChar, int> marked;
      for (; i < lines.size(); i++)
        for (QChar c : lines.at(i))
          if (isMarker(c))
            marked[c]++;
      if (drawn.isEmpty())
        problems << name + QStringLiteral(": the wireframe numbers nothing");
      for (QChar c : drawn)
        if (marked.value(c) != 1)
          problems << name + QStringLiteral(": %1 marks the code %2 times, not once").arg(number(c)).arg(marked.value(c));
      for (auto it = marked.cbegin(); it != marked.cend(); ++it)
        if (!drawn.contains(it.key()))
          problems << name + QStringLiteral(": %1 marks code but is not in the wireframe").arg(number(it.key()));
    }
    QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
  }

  void theMonoFontIsTheTokensStack() {
    // font.mono: ui-monospace, Menlo, Consolas, monospace -- the first one
    // installed, not whatever the system names its fixed font, so the key
    // badges look (and snapshot) the same on every Windows edition
    const QString mono = Theme::instance()->monoFamily();
    const QString fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
#if defined(Q_OS_MACOS)
    QCOMPARE(mono, fixed);
#else
    if (QFontDatabase::hasFamily(QStringLiteral("Menlo")))
      QCOMPARE(mono, QStringLiteral("Menlo"));
    else if (QFontDatabase::hasFamily(QStringLiteral("Consolas")))
      QCOMPARE(mono, QStringLiteral("Consolas"));
    else
      QCOMPARE(mono, fixed);
#endif
#ifdef Q_OS_WIN
    QCOMPARE(mono, QStringLiteral("Consolas"));   // on every Windows edition
#endif
  }

  void requestsTheForcedSchemeFromThePlatform() {
    // AC-C12-08: Light and Dark are asked of the platform (title bar, native
    // dialogs follow), System hands the choice back. Whether the platform
    // then redraws its frame needs a real one; the request is checked here.
    Theme * t = Theme::instance();
    t->setMode(QStringLiteral("dark"));
    QCOMPARE(t->requestedColorScheme(), Qt::ColorScheme::Dark);
    t->setMode(QStringLiteral("light"));
    QCOMPARE(t->requestedColorScheme(), Qt::ColorScheme::Light);
    t->setMode(QStringLiteral("system"));
    QCOMPARE(t->requestedColorScheme(), Qt::ColorScheme::Unknown);
  }

  void systemFollowsTheOperatingSystemAndFallsBackToLight() {
    Theme * t = Theme::instance();
    t->setMode(QStringLiteral("system"));
    const Qt::ColorScheme before = t->systemColorScheme();

    t->setSystemColorScheme(Qt::ColorScheme::Unknown);    // no preference given
    QVERIFY(!t->dark());

    QSignalSpy changed(t, &Theme::changed);
    t->setSystemColorScheme(Qt::ColorScheme::Dark);       // the OS turns dark
    QVERIFY(t->dark());
    QCOMPARE(changed.count(), 1);
    t->setSystemColorScheme(Qt::ColorScheme::Light);      // and back
    QVERIFY(!t->dark());

    // a forced theme ignores the operating system
    t->setMode(QStringLiteral("light"));
    t->setSystemColorScheme(Qt::ColorScheme::Dark);
    QVERIFY(!t->dark());
    t->setMode(QStringLiteral("system"));                 // System applies what it reported meanwhile
    QVERIFY(t->dark());

    t->setSystemColorScheme(before);
    t->setMode(QStringLiteral("light"));
  }

  void switchesPaletteAndDensity() {
    Theme * t = Theme::instance();
    QVERIFY(t);
    QSignalSpy changed(t, &Theme::changed);

    t->setMode(QStringLiteral("light"));
    QCOMPARE(t->dark(), false);
    QCOMPARE(t->panel(), QColor(QStringLiteral("#ffffff")));
    QCOMPARE(t->glyphFolder(), QStringLiteral("light"));

    t->setMode(QStringLiteral("dark"));
    QCOMPARE(t->dark(), true);
    QCOMPARE(t->panel(), QColor(QStringLiteral("#1a1d24")));
    QCOMPARE(t->glyphFolder(), QStringLiteral("dark"));
    QVERIFY(changed.count() >= 1);

    // density.md section 1
    t->setDensity(QStringLiteral("standard"));
    QCOMPARE(t->topBar(), 36.0);
    QCOMPARE(t->workspaceRail(), 60.0);
    QCOMPARE(t->collapsedRail(), 48.0);
    QCOMPARE(t->toolStrip(), 48.0);
    QCOMPARE(t->planeWidth(), 54.0);
    QCOMPARE(t->planeHeight(), 46.0);
    QCOMPARE(t->layerChipWidth(), 32.0);
    QCOMPARE(t->drawSwatch(), 32.0);
    QCOMPARE(t->button(), 28.0);
    QCOMPARE(t->statusBarFont(), 11.5);
    t->setDensity(QStringLiteral("minimal"));
    QCOMPARE(t->topBar(), 32.0);
    QCOMPARE(t->workspaceRail(), 44.0);
    QCOMPARE(t->cardRadius(), 0.0);
    QCOMPARE(t->toolStrip(), 36.0);
    QCOMPARE(t->mirrorSpan(), 32.0);
    QCOMPARE(t->planeWidth(), 38.0);
    QCOMPARE(t->layerChipHeight(), 22.0);
    QCOMPARE(t->stepper(), 26.0);
    QCOMPARE(t->drawSwatch(), 26.0);
    QCOMPARE(t->button(), 26.0);
    QCOMPARE(t->statusBarFont(), 11.0);
    t->setDensity(QStringLiteral("standard"));

    // anything that is not light or dark means "system"
    t->setMode(QStringLiteral("bogus"));
    QCOMPARE(t->mode(), QStringLiteral("system"));
  }
};

// ---------------------------------------------------------------------------

/* .xmpuzzle files in the file manager (filetype.h), registered below a key or
 * folder of the test's own: never the user's */
class TestFileType : public QObject {
  Q_OBJECT

  QTemporaryDir m_dir;

#ifdef Q_OS_WIN
  // one level below Software, so that cleaning up needs to know one key only
  const QString m_key = QStringLiteral("Software\\BurrToolsTest-%1").arg(QCoreApplication::applicationPid());

  /* the text value of a key below m_key, as reg.exe sees it: not through the
   * code under test */
  QString value(const QString & key, const QString & name = QString()) {
    QProcess reg;
    QStringList args{ QStringLiteral("query"), QStringLiteral("HKCU\\") + m_key + QLatin1Char('\\') + key };
    args += name.isEmpty() ? QStringList{ QStringLiteral("/ve") } : QStringList{ QStringLiteral("/v"), name };
    reg.start(QStringLiteral("reg"), args);
    reg.waitForFinished();
    if (reg.exitCode() != 0)
      return QStringLiteral("(none)");
    const QString out = QString::fromLocal8Bit(reg.readAllStandardOutput());
    const auto m = QRegularExpression(QStringLiteral("REG_SZ[ ]*([^\\r\\n]*)")).match(out);
    return m.hasMatch() ? m.captured(1) : QStringLiteral("(none)");
  }
  void regRun(const QStringList & args) { QProcess::execute(QStringLiteral("reg"), args); }
  void choose(const filetype::Place & p, const QString & where, const QString & type) {
    regRun({ QStringLiteral("add"), QStringLiteral("HKCU\\") + p.choice + QLatin1Char('\\') + where, QStringLiteral("/v"),
             QStringLiteral("ProgId"), QStringLiteral("/d"), type, QStringLiteral("/f") });
  }
#endif

  filetype::Place place(const QString & program) {
#ifdef Q_OS_WIN
    return { m_key, program, false, {} };
#else
    return { m_dir.path(), program, false, {} };
#endif
  }

private slots:

  void init() {
    if (!filetype::supported())
      QSKIP("the app bundle declares the type");
  }

  void cleanupTestCase() {
#ifdef Q_OS_WIN
    regRun({ QStringLiteral("delete"), QStringLiteral("HKCU\\") + m_key, QStringLiteral("/f") });
#endif
  }

  /* on, off, and a second copy of the program in between */
  void registersThisCopyAndTakesItBack() {
    const auto one = place(QStringLiteral("C:/Program Files/Burr, Tools/burrtools.exe"));
    const auto two = place(QStringLiteral("C:/other/burrtools.exe"));
    QVERIFY(!filetype::registered(one));
    QVERIFY(filetype::remove(one));          // nothing to take back
    QVERIFY(filetype::add(one));
    QVERIFY(filetype::registered(one));
    QVERIFY(!filetype::registered(two));
    QVERIFY(filetype::add(one));             // again: no harm

    // the other copy takes over, and the first leaves its registration alone
    QVERIFY(filetype::add(two));
    QVERIFY(filetype::registered(two));
    QVERIFY(!filetype::registered(one));
    QVERIFY(filetype::remove(one));
    QVERIFY(filetype::registered(two));
    QVERIFY(filetype::remove(two));
    QVERIFY(!filetype::registered(two));
  }

  /* a desktop entry's Exec line: the four characters that need a backslash,
   * itself doubled by the file format, and the field codes' % */
  void theDesktopEntryQuotesTheProgram() {
    QCOMPARE(filetype::execLine(QStringLiteral("/opt/Burr Tools/b")), QStringLiteral("Exec=\"/opt/Burr Tools/b\" %f"));
    QCOMPARE(filetype::execLine(QStringLiteral("/a\"b`c$d%e\\f")),
             QStringLiteral("Exec=\"/a\\\\\"b\\\\`c\\\\$d%%e\\\\\\\\f\" %f"));
  }

#ifdef Q_OS_WIN
  /* what Explorer reads, and what was there before comes back */
  void windowsGetsTheIconTheCommandAndItsOldTypeBack() {
    regRun({ QStringLiteral("add"), QStringLiteral("HKCU\\") + m_key + QStringLiteral("\\.xmpuzzle"),
             QStringLiteral("/ve"), QStringLiteral("/d"), QStringLiteral("Other.Type"), QStringLiteral("/f") });
    const auto p = place(QStringLiteral("C:/Program Files/BurrTools/burrtools.exe"));
    QVERIFY(filetype::add(p));
    QCOMPARE(value(QStringLiteral(".xmpuzzle")), QStringLiteral("BurrTools.Puzzle"));
    QCOMPARE(value(QStringLiteral("BurrTools.Puzzle\\DefaultIcon")),
             QStringLiteral("\"C:\\Program Files\\BurrTools\\burrtools.exe\",-2"));
    QCOMPARE(value(QStringLiteral("BurrTools.Puzzle\\shell\\open\\command")),
             QStringLiteral("\"C:\\Program Files\\BurrTools\\burrtools.exe\" \"%1\""));
    QVERIFY(filetype::remove(p));
    QCOMPARE(value(QStringLiteral(".xmpuzzle")), QStringLiteral("Other.Type"));
    QCOMPARE(value(QStringLiteral("BurrTools.Puzzle")), QStringLiteral("(none)"));
    QCOMPARE(value(QStringLiteral(".xmpuzzle\\OpenWithProgids"), QStringLiteral("BurrTools.Puzzle")), QStringLiteral("(none)"));
  }

  /* the user's own choice of another program comes first: told, not hidden */
  void windowsKeepsTheUsersChoice() {
    auto p = place(QStringLiteral("C:/burrtools.exe"));
    QVERIFY(!filetype::overruled(p));
    p.choice = m_key + QStringLiteral("\\Choice1");
    QVERIFY(!filetype::overruled(p));        // none made
    choose(p, QStringLiteral("UserChoice"), QStringLiteral("Applications\\burrGui.exe"));
    QVERIFY(filetype::overruled(p));
    choose(p, QStringLiteral("UserChoice"), QStringLiteral("BurrTools.Puzzle"));
    QVERIFY(!filetype::overruled(p));
    // newer Windows 11: the second place counts, the first keeps an old choice
    choose(p, QStringLiteral("UserChoiceLatest\\ProgId"), QStringLiteral("Applications\\burrGui.exe"));
    QVERIFY(filetype::overruled(p));
  }

  /* this program chosen by hand: Windows' own type for it gets the document
   * icon, but not one that opens another program or has an icon already */
  void windowsShowsTheDocumentIconForAProgramChosenByHand() {
    auto p = place(QStringLiteral("C:/New Place/burrtools.exe"));
    p.choice = m_key + QStringLiteral("\\Choice2");
    const QString type = QStringLiteral("Applications\\burrtools.exe"), icon = type + QStringLiteral("\\DefaultIcon");
    const QString ours = QStringLiteral("\"C:\\New Place\\burrtools.exe\",-2");
    const auto set = [&](const QString & key, const QString & text) {
      QVERIFY(RegSetKeyValueW(HKEY_CURRENT_USER, reinterpret_cast<const wchar_t *>((m_key + QLatin1Char('\\') + key).utf16()),
                              nullptr, REG_SZ, text.utf16(), DWORD((text.size() + 1) * 2)) == ERROR_SUCCESS);
    };
    const QString command = type + QStringLiteral("\\shell\\open\\command");
    set(command, QStringLiteral("\"C:\\Old Place\\burrtools.exe\" \"%1\""));
    choose(p, QStringLiteral("UserChoiceLatest\\ProgId"), type);
    filetype::describeChosen(p);             // another copy's
    QCOMPARE(value(icon), QStringLiteral("(none)"));
    QVERIFY(filetype::overruled(p));

    set(command, QStringLiteral("\"C:\\New Place\\burrtools.exe\" \"%1\""));
    QVERIFY(!filetype::overruled(p));        // chosen already: nothing to tell
    filetype::describeChosen(p);
    QCOMPARE(value(icon), ours);
    QCOMPARE(value(type), QStringLiteral("BurrTools puzzle"));

    set(icon, QStringLiteral("\"C:\\Old Place\\burrtools.exe\",-2"));   // the program has moved
    filetype::describeChosen(p);
    QCOMPARE(value(icon), ours);

    set(icon, QStringLiteral("C:\\mine.ico"));
    filetype::describeChosen(p);
    QCOMPARE(value(icon), QStringLiteral("C:\\mine.ico"));
  }

  /* the program carries both icons under the names Windows looks for, and
   * the version it says it is */
  void theProgramHasItsIcons() {
    // 14 and 16: RT_GROUP_ICON and RT_VERSION, which are narrow without UNICODE
    const HMODULE self = GetModuleHandleW(nullptr);
    QVERIFY(FindResourceW(self, L"IDI_ICON1", MAKEINTRESOURCEW(14)));
    QVERIFY(FindResourceW(self, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(14)));
    QVERIFY(FindResourceW(self, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16)));
  }
#else   // not "but macOS": moc does not know that one there; init() skips it
  void theDesktopGetsItsFilesAndLosesThemAgain() {
    const auto p = place(QStringLiteral("/opt/burrtools"));
    const QDir root(m_dir.path());
    const QStringList files{ QStringLiteral("applications/burrtools.desktop"), QStringLiteral("mime/packages/burrtools.xml"),
      QStringLiteral("icons/hicolor/48x48/apps/burrtools.png"),
      QStringLiteral("icons/hicolor/256x256/mimetypes/application-x-burrtools-puzzle.png") };
    QVERIFY(filetype::add(p));
    for (const QString & f : files)
      QVERIFY2(QFileInfo(root.filePath(f)).size() > 100, qPrintable(f));
    QFile entry(root.filePath(files.first()));
    QVERIFY(entry.open(QIODevice::ReadOnly));
    const QByteArray text = entry.readAll();
    QVERIFY2(text.contains("\nExec=\"/opt/burrtools\" %f\n"), text.constData());
    QVERIFY(text.contains("\nMimeType=application/x-burrtools-puzzle;\n"));
    QVERIFY(filetype::remove(p));
    for (const QString & f : files)
      QVERIFY2(!root.exists(f), qPrintable(f));
  }

  /* APPIMAGE and APPDIR reach every program an AppImage starts: they count
   * only for one that runs from inside that image */
  void onlyAProgramInsideAnAppImageIsRegisteredAsIt() {
    const auto clear = [] { qunsetenv("APPIMAGE"); qunsetenv("APPDIR"); };
    const auto restore = qScopeGuard(clear);
    const QString self = QCoreApplication::applicationFilePath();
    clear();
    QCOMPARE(filetype::standard().program, self);
    qputenv("APPIMAGE", "/opt/Some.AppImage");
    QCOMPARE(filetype::standard().program, self);
    qputenv("APPDIR", QFile::encodeName(m_dir.path()));      // another program's
    QCOMPARE(filetype::standard().program, self);
    qputenv("APPDIR", QFile::encodeName(QCoreApplication::applicationDirPath()));
    QCOMPARE(filetype::standard().program, QStringLiteral("/opt/Some.AppImage"));
  }
#endif
};

class TestSettings : public QObject {
  Q_OBJECT

private slots:

  /* the word settings read back as their values; the same value again
   * changes nothing and says nothing */
  void wordSettingsReadBackAndRepeatsAreQuiet() {
    QTemporaryDir dir;
    SettingsController s(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("legacy.rc")));
    s.setRotationMethod(QStringLiteral("drag"));
    QCOMPARE(s.rotationMethod(), QStringLiteral("drag"));
    QCOMPARE(s.rotationMethodValue(), btui::Camera::RotationMethod::Drag);
    s.setTheme(QStringLiteral("dark"));
    QCOMPARE(s.themeValue(), btui::ThemeChoice::Dark);
    s.setAntialiasing(QStringLiteral("off"));
    const btui::Antialiasing aa = s.antialiasingValue();
    s.setAntialiasing(s.antialiasing());
    QCOMPARE(s.antialiasingValue(), aa);

    s.setUndoDepth(s.undoDepth());
    s.setWorkerThreads(s.workerThreads());
    QSignalSpy changed(&s, &SettingsController::changed);
    s.setUndoDepth(s.undoDepth());
    s.setWorkerThreads(s.workerThreads());
    s.setRotationMethod(s.rotationMethod());
    s.setTheme(s.theme());
    QCOMPARE(changed.count(), 0);
  }

  /* A settings file that is there but cannot be read (here a folder in its
   * place) is left as it is, for the user to look at: the session runs on
   * the defaults, changes work in memory and are said not to be saved. */
  void anUnreadableSettingsFileIsNeverWrittenOver() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("s.rc"));
    QVERIFY(QDir().mkpath(path));
    QFile marker(path + QStringLiteral("/keep.txt"));
    QVERIFY(marker.open(QIODevice::WriteOnly));
    marker.close();
    {
      SettingsController s(path, dir.filePath(QStringLiteral("legacy.rc")));
      QVERIFY(s.tooltips());                          // the default
      s.setTooltips(false);
      QVERIFY(!s.tooltips());                         // in memory
      QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("could not be read.*changes are not saved")));
      s.flush();
    }
    QVERIFY(QFileInfo(path).isDir());
    QVERIFY(QFileInfo::exists(path + QStringLiteral("/keep.txt")));
  }

  /* One that cannot be written (its folder is a file): said on stderr, and
   * the program goes on with its settings in memory. */
  void aSettingsFileThatCannotBeWrittenIsSaidAndSurvived() {
    QTemporaryDir dir;
    QFile blocker(dir.filePath(QStringLiteral("blocker")));
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    blocker.close();
    const QString path = dir.filePath(QStringLiteral("blocker/s.rc"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("could not be written")));  // the first start's seed
    SettingsController s(path, dir.filePath(QStringLiteral("legacy.rc")));
    s.setTooltips(false);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("could not be written")));
    s.flush();
    QVERIFY(!s.tooltips());
    QVERIFY(QFileInfo(dir.filePath(QStringLiteral("blocker"))).isFile());
  }

  void seedsFromTheLegacyFileOnFirstStart() {
    Fixture f;
    f.writeLegacy("tooltips = false\n"
                  "lightning = false\n"
                  "rotator = false\n"
                  "showviewcube = false\n"
                  "undodepth = 2\n"
                  "numthreads = 1\n"
                  "fadeout = false\n"
                  "displaylists = true\n"
                  "renderstyle = 2\n");
    f.make();
    SettingsController * s = f.app->settings();
    QCOMPARE(s->tooltips(), false);
    QCOMPARE(s->rotationMethod(), QStringLiteral("arcball"));
    QCOMPARE(s->showViewCube(), false);
    QCOMPARE(s->undoDepth(), 100);
    QCOMPARE(s->workerThreads(), 1);
    QCOMPARE(s->voxelStyle(), QStringLiteral("stl"));
    QVERIFY(QFile::exists(f.file("settings.rc")));
    // no settings of this GUI: the light and the fade are always on, and
    // there are no display lists
    QFile file(f.file("settings.rc"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray written = file.readAll();
    for (const char * word : { "view.lighting", "view.fadePieces", "view.displayLists" })
      QVERIFY2(!written.contains(word), word);
  }

  void takesOverTheLegacyRenderStyle_data() {
    QTest::addColumn<int>("legacy");
    QTest::addColumn<QString>("style");
    QTest::addColumn<bool>("edges");
    QTest::newRow("voxels") << 0 << QStringLiteral("legacy") << false;
    QTest::newRow("edges") << 1 << QStringLiteral("flat") << true;
    QTest::newRow("stl") << 2 << QStringLiteral("stl") << false;
    QTest::newRow("unknown") << 7 << QStringLiteral("legacy") << false;
  }

  void takesOverTheLegacyRenderStyle() {
    QFETCH(int, legacy);
    QFETCH(QString, style);
    QFETCH(bool, edges);
    Fixture f;
    f.writeLegacy("renderstyle = " + QByteArray::number(legacy) + "\n");
    f.make();
    QCOMPARE(f.app->settings()->voxelStyle(), style);
    QCOMPARE(f.app->settings()->edgesOnly(), edges);
  }

  void edgesOnlyIsAnOptionOfTheFlatStyle() {
    Fixture f;
    f.make();
    SettingsController * s = f.app->settings();
    QCOMPARE(s->voxelStyle(), QStringLiteral("legacy"));      // legacy's look by default
    s->setEdgesOnly(true);
    QVERIFY(s->voxelStyleValue() == btui::VoxelStyle::Legacy);
    s->setVoxelStyle(QStringLiteral("flat"));
    QVERIFY(s->voxelStyleValue() == btui::VoxelStyle::Edges);
    QCOMPARE(s->voxelStyle(), QStringLiteral("flat"));        // the setting's word stays
    s->setEdgesOnly(false);
    QVERIFY(s->voxelStyleValue() == btui::VoxelStyle::Flat);
  }

  void theUndoDepthIsFiftyUnlessChosen() {
    // legacy writes its default, 25, into every file: not a choice
    {
      Fixture f;
      f.make();
      QCOMPARE(f.app->settings()->undoDepth(), 50);
    }
    Fixture f;
    f.writeLegacy("undodepth = 0\n");
    f.make();
    QCOMPARE(f.app->settings()->undoDepth(), 50);
  }

  void antialiasingIsFourTimesByDefault() {
    // 4x: 8x smooths little more for about twice the graphics memory
    Fixture f;
    f.make();
    SettingsController * s = f.app->settings();
    QCOMPARE(s->antialiasing(), QStringLiteral("4x"));
    QCOMPARE(s->antialiasingSamples(), 4);
    const std::pair<const char *, int> choices[] = { { "off", 1 }, { "2x", 2 }, { "8x", 8 }, { "4x", 4 } };
    for (const auto & [name, samples] : choices) {
      s->setAntialiasing(QString::fromLatin1(name));
      QCOMPARE(s->antialiasing(), QString::fromLatin1(name));
      QCOMPARE(s->antialiasingSamples(), samples);
      QCOMPARE(f.app->viewport()->wantedSamples(), samples);
    }
    s->setAntialiasing(QStringLiteral("16x"));            // not offered: the default
    QCOMPARE(s->antialiasing(), QStringLiteral("4x"));
    s->setAntialiasing(QStringLiteral("8x"));
    s->resetSection(QStringLiteral("view3d"));            // its page's reset brings it back
    QCOMPARE(s->antialiasing(), QStringLiteral("4x"));
  }

  void startsInTheLightTheme() {
    // Light, as legacy looks, whatever the system's scheme (the spec's
    // default is System); restoring the defaults comes back to it
    Fixture f;
    f.make();
    QCOMPARE(f.app->settings()->theme(), QStringLiteral("light"));
    QCOMPARE(Theme::instance()->mode(), QStringLiteral("light"));
    QVERIFY(!Theme::instance()->dark());
    f.app->settings()->setTheme(QStringLiteral("system"));
    f.app->settings()->restoreAllDefaults();
    QCOMPARE(f.app->settings()->theme(), QStringLiteral("light"));
  }

  void neverWritesTheLegacyFile() {
    Fixture f;
    f.writeLegacy("tooltips = true\n");
    f.make();
    f.app->settings()->setTooltips(false);
    QFile legacy(f.file("legacy.rc"));
    QVERIFY(legacy.open(QIODevice::ReadOnly));
    QCOMPARE(legacy.readAll(), QByteArray("tooltips = true\n"));
  }

  void seedsOnlyOnce() {
    Fixture f;
    f.writeLegacy("tooltips = false\n");
    f.make();
    f.app->settings()->setTooltips(true);
    f.app.reset();
    f.make();
    // the new GUI's own choice wins over the legacy file from now on
    QCOMPARE(f.app->settings()->tooltips(), true);
  }

  void changesPersistOnceTheyStop() {
    // they apply at once, and reach the file half a second after the last
    // of a burst -- one write, not one per change -- or when the program goes
    Fixture f;
    f.make();
    auto onDisk = [&] {
      QFile file(f.file("settings.rc"));
      return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    f.app->settings()->setTheme(QStringLiteral("dark"));
    QVERIFY(!onDisk().contains("dark"));
    QTRY_VERIFY(onDisk().contains("dark"));
    f.app->settings()->setReverseScroll(true);
    f.app.reset();
    f.make();
    QCOMPARE(f.app->settings()->theme(), QStringLiteral("dark"));
    QCOMPARE(f.app->settings()->reverseScroll(), true);
    QCOMPARE(Theme::instance()->dark(), true);
  }

  void undoDepthSnapsToTheOfferedValues() {
    // C12 / T-C12-4: 30 loads as 25, 80 as 100
    QCOMPARE(SettingsController::snapUndoDepth(30), 25);
    QCOMPARE(SettingsController::snapUndoDepth(80), 100);
    QCOMPARE(SettingsController::snapUndoDepth(500), 500);
    QCOMPARE(SettingsController::snapUndoDepth(10000), 500);
  }

  void resetSectionTouchesOnlyItsPage() {
    Fixture f;
    f.make();
    SettingsController * s = f.app->settings();
    s->setShowViewCube(false);
    s->setTooltips(false);
    s->resetSection(QStringLiteral("view3d"));
    QCOMPARE(s->showViewCube(), true);
    QCOMPARE(s->tooltips(), false);
    s->restoreAllDefaults();
    QCOMPARE(s->tooltips(), true);

    const int threads = s->workerThreads();
    s->setWorkerThreads(threads > 1 ? 1 : s->maxWorkerThreads());
    s->resetSection(QStringLiteral("performance"));
    QCOMPARE(s->workerThreads(), threads);
  }

  void aSmallerUndoDepthTrimsTheHistory() {
    // AC-C12-08 end to end: the setting reaches the document's history
    Fixture f;
    f.make();
    SettingsController * s = f.app->settings();
    DocumentController * d = f.app->document();
    s->setUndoDepth(100);
    // steps that each record a state, changed or not
    const auto step = [d] { d->editStructure(0, [](puzzle_c &) { return true; }); };
    d->editStructure(0, [](puzzle_c & p) { p.addShape(2, 2, 2); return true; });
    for (int i = 0; i < 59; i++)
      step();
    s->setUndoDepth(25);
    int undos = 0;
    while (d->canUndo()) {
      d->undo();
      undos++;
    }
    QCOMPARE(undos, 25);

    s->setUndoDepth(500);                  // the largest choice is honoured, not capped
    for (int i = 0; i < 300; i++)
      step();
    undos = 0;
    while (d->canUndo()) {
      d->undo();
      undos++;
    }
    QCOMPARE(undos, 300);
  }

  void placementUsesTheSavedPlaceOnlyOnAScreen() {
    // proposal 3, through App: the saved place comes back while it is on
    // one of this run's screens, else the window is centred
    Fixture f;
    f.make();
    QVariantMap p = f.app->windowPlacement(960, 640);
    QVERIFY(!p.value(QStringLiteral("restored")).toBool());       // nothing saved yet
    const QRect a = f.app->availableGeometry();
    QCOMPARE(p.value(QStringLiteral("x")).toInt(), a.x() + (a.width() - p.value(QStringLiteral("width")).toInt()) / 2);

    const QRect screen = QGuiApplication::primaryScreen()->geometry();
    f.app->settings()->saveWindowGeometry(screen.x() + 10, screen.y() + 20, 970, 650, false);
    p = f.app->windowPlacement(960, 640);
    QVERIFY(p.value(QStringLiteral("restored")).toBool());
    QCOMPARE(p.value(QStringLiteral("x")).toInt(), screen.x() + 10);
    QCOMPARE(p.value(QStringLiteral("height")).toInt(), 650);

    // left on a monitor that is gone, then maximised (which keeps that rect)
    f.app->settings()->saveWindowGeometry(screen.right() + 5000, 0, 970, 650, false);
    f.app->settings()->saveWindowGeometry(0, 0, 0, 0, true);
    p = f.app->windowPlacement(960, 640);
    QVERIFY(!p.value(QStringLiteral("restored")).toBool());       // that monitor is gone
    QVERIFY(p.value(QStringLiteral("maximized")).toBool());       // still maximised
  }

  void theWindowComesBackWhereItWas() {
    Fixture f;
    f.make();
    QVERIFY(f.app->settings()->windowGeometry().isEmpty());     // first start: centred
    f.app->settings()->saveWindowGeometry(40, 50, 1200, 800, false);
    f.app->settings()->saveWindowGeometry(0, 0, 3000, 2000, true);   // maximised keeps the restore size
    f.app.reset();
    f.make();
    const QVariantMap g = f.app->settings()->windowGeometry();
    QCOMPARE(g.value(QStringLiteral("x")).toInt(), 40);
    QCOMPARE(g.value(QStringLiteral("width")).toInt(), 1200);
    QCOMPARE(g.value(QStringLiteral("maximized")).toBool(), true);
  }
};

// ---------------------------------------------------------------------------

class TestDocument : public QObject {
  Q_OBJECT

  static void makeModified(DocumentController * d) {
    d->editStructure(0, [](puzzle_c & p) { p.addShape(2, 2, 2); return true; });
  }

private slots:

  /* the flows that would replace the puzzle wait for the solver; a flow
   * that is cancelled forgets where it was going */
  void theDocumentsFlowsWaitForTheSolver() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    // an unsaved puzzle's folder is the working directory's
    QCOMPARE(d->folder(), QUrl::fromLocalFile(QDir::currentPath()));
    QSignalSpy open(d, &DocumentController::openFileRequested);
    d->requestOpen();
    QCOMPARE(open.count(), 1);
    QVERIFY(d->flowPending());
    d->cancelFlow();
    QVERIFY(!d->flowPending());

    QSignalSpy refused(d, &DocumentController::busyRefused);
    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    d->setBusy(true);
    d->newDocument(int(gridType_c::GT_SPHERES));
    QCOMPARE(replaced.count(), 0);
    QVERIFY(!d->flowPending());
    d->openFile(QUrl::fromLocalFile(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    d->importFile(QUrl::fromLocalFile(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    d->saveAsFile(QUrl::fromLocalFile(f.file("x.xmpuzzle")));
    d->save();
    d->requestOpenPath(QStringLiteral("examples/PelikanBurr.xmpuzzle"));
    QVERIFY(!d->convertTo(int(gridType_c::GT_SPHERES)));
    QCOMPARE(replaced.count(), 0);
    QVERIFY(!QFile::exists(f.file("x.xmpuzzle")));
    QVERIFY(refused.count() >= 7);
    d->setBusy(false);
    // quitting asks the solver to stop, and goes on once it has -- not
    // waiting for it here, so the window draws on meanwhile
    QSignalSpy quit(d, &DocumentController::quitApproved);
    d->setBusy(true);
    d->requestQuit();
    QCOMPARE(quit.count(), 0);
    QVERIFY(d->quitWaiting());
    QVERIFY(d->flowPending());
    d->requestQuit();                             // again: still the one Quit
    QCOMPARE(quit.count(), 0);
    d->setBusy(false);
    QTRY_COMPARE(quit.count(), 1);
    QVERIFY(!d->quitWaiting());
  }

  /* guarded(): an internal error under an entry point QML calls -- a failed
   * check, or any other std::exception -- is reported (rescue-save, then
   * App::internalError) and the call returns a default, instead of unwinding
   * through the QML engine. bt_te() throws in release builds too. */
  void anInternalErrorUnderAQmlEntryPointIsReportedNotThrown() {
    Fixture f;
    f.make();
    QSignalSpy reported(f.app.get(), &App::internalError);
    int r = 7;
    bool threw = false;
    try {
      r = guarded([]() -> int { bt_te("test"); });
      guarded([] { bt_te("test"); });
      guarded([] { throw std::bad_alloc(); });
      guarded([] { (void)std::vector<int>().at(1); });
    } catch (...) {
      threw = true;
    }
    QVERIFY(!threw);
    QCOMPARE(r, 0);
    QCOMPARE(reported.count(), 4);
    // an unsaved puzzle: beside the settings file
    QVERIFY(QFileInfo::exists(f.file("__rescue.xmpuzzle")));
    QVERIFY(reported.at(0).at(0).toString().contains(QDir::toNativeSeparators(f.file("__rescue.xmpuzzle"))));
  }

  /* An edit that fails half way (an internal check in the library) has
   * already changed the puzzle: the views are still told, so what they
   * show is what is there; the change is an undo step back to the state
   * before; and the error is reported, never thrown at QML. A stroke too. */
  void anEditThatFailsHalfWayIsShownAndUndoable() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);                                    // shape 0, 2x2x2, empty
    QSignalSpy reported(f.app.get(), &App::internalError);
    QSignalSpy edited(d, &DocumentController::puzzleEdited);
    auto filled = [&] { return int(d->session().puzzle().getShape(0)->countState(voxel_c::VX_FILLED)); };

    bool threw = false;
    try {
      guarded([&] {
        d->edit(puzzleHistory_c::AK_ENTITIES_STRUCTURAL, DocumentController::Change::Voxels, 0, 0, [](puzzle_c & p) {
          p.getShape(0)->setState(0, 0, 0, voxel_c::VX_FILLED);
          bt_te("half way");
          return true;
        });
      });
    } catch (...) {
      threw = true;
    }
    QVERIFY(!threw);
    QCOMPARE(reported.count(), 1);
    QCOMPARE(edited.count(), 1);                        // the views follow the half-made change
    QCOMPARE(filled(), 1);
    QVERIFY(d->canUndo());
    d->undo();
    QCOMPARE(filled(), 0);                              // one step back to before it

    // a stroke: each cell shown as it goes; the failing one still ends a step
    d->beginStroke(puzzleHistory_c::AK_ENTITIES_GRID_PAINT, 0);
    d->strokeEdit(0, [](puzzle_c & p) { p.getShape(0)->setState(1, 0, 0, voxel_c::VX_FILLED); return true; });
    guarded([&] {
      d->strokeEdit(0, [](puzzle_c & p) {
        p.getShape(0)->setState(1, 1, 0, voxel_c::VX_FILLED);
        bt_te("half way");
        return true;
      });
    });
    d->endStroke();
    QCOMPARE(reported.count(), 2);
    QCOMPARE(filled(), 2);
    QCOMPARE(edited.count(), 3);
    d->undo();
    QCOMPARE(filled(), 0);
  }

  /* The rescue file goes beside the open puzzle; where that folder cannot be
   * written, beside the settings file. */
  void theRescueSaveGoesBesideThePuzzleElseBesideTheSettings() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString folder = openCopy(f, d);
    QVERIFY(!folder.isEmpty());
    QCOMPARE(f.app->rescueSave(), QDir::toNativeSeparators(folder + QStringLiteral("/__rescue.xmpuzzle")));
    QVERIFY(QFileInfo::exists(folder + QStringLiteral("/__rescue.xmpuzzle")));

    QVERIFY(QDir(folder).removeRecursively());
    QCOMPARE(f.app->rescueSave(), QDir::toNativeSeparators(f.file("__rescue.xmpuzzle")));
    QVERIFY(QFileInfo::exists(f.file("__rescue.xmpuzzle")));
  }

  void newWithoutChangesGoesStraightToTheTypeChoice() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy confirm(d, &DocumentController::confirmDiscardRequested);
    QSignalSpy type(d, &DocumentController::newFileTypeRequested);
    d->requestNew();
    QCOMPARE(confirm.count(), 0);
    QCOMPARE(type.count(), 1);
    QVERIFY(d->flowPending());

    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    d->newDocument(gridType_c::GT_SPHERES);
    QCOMPARE(replaced.count(), 1);
    QVERIFY(!d->flowPending());
    QCOMPARE(d->gridTypeName(), QStringLiteral("Spheres"));
  }

  void unsavedChangesAreAskedAboutAndCancelKeepsThem() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy confirm(d, &DocumentController::confirmDiscardRequested);
    QSignalSpy open(d, &DocumentController::openFileRequested);
    d->requestOpen();
    QCOMPARE(confirm.count(), 1);
    QCOMPARE(confirm.at(0).at(0).toString(), QStringLiteral("open another puzzle"));
    d->resolveDiscard(DocumentController::Cancel);
    QCOMPARE(open.count(), 0);
    QVERIFY(!d->flowPending());
    QVERIFY(d->modified());
  }

  void discardContinuesTheFlow() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy open(d, &DocumentController::openFileRequested);
    d->requestOpen();
    d->resolveDiscard(DocumentController::Discard);
    QCOMPARE(open.count(), 1);

    d->openFile(QUrl::fromLocalFile(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QVERIFY(!d->modified());
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
  }

  void saveWithoutANameAsksForOneThenContinues() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy saveAs(d, &DocumentController::saveAsRequested);
    QSignalSpy type(d, &DocumentController::newFileTypeRequested);

    d->requestNew();
    d->resolveDiscard(DocumentController::Save);
    QCOMPARE(saveAs.count(), 1);
    QCOMPARE(type.count(), 0);

    d->saveAsFile(QUrl::fromLocalFile(f.file("saved")));
    QVERIFY(QFile::exists(f.file("saved.xmpuzzle")));
    QCOMPARE(type.count(), 1);
  }

  void cancellingTheSaveAsDialogEndsTheFlow() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy quit(d, &DocumentController::quitApproved);
    d->requestQuit();
    d->resolveDiscard(DocumentController::Save);
    d->cancelFlow();
    QCOMPARE(quit.count(), 0);
    QVERIFY(!d->flowPending());
    QVERIFY(d->modified());
  }

  void quitWithoutChangesIsApproved() {
    Fixture f;
    f.make();
    QSignalSpy quit(f.app->document(), &DocumentController::quitApproved);
    f.app->document()->requestQuit();
    QCOMPARE(quit.count(), 1);
  }

  void aFailedOpenReportsAndKeepsTheDocument() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QVERIFY(!d->loadPath(QStringLiteral("examples/nope.xmpuzzle")));
    QCOMPARE(msg.count(), 1);
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
  }

  /* A file that is there but damaged: refused with the reason, the puzzle
   * open stays, and nothing is an internal error (the user's file is at
   * fault, not the program). Plain XML reads as the gzip stream does. */
  void aDamagedFileIsRefusedAndTheDocumentKept_data() {
    QTest::addColumn<QByteArray>("content");
    const QByteArray good =
      "<?xml version=\"1.0\"?>\n<puzzle version=\"2\"><gridType type=\"0\"/><colors/><shapes>"
      "<voxel x=\"2\" y=\"1\" z=\"1\" type=\"0\">##</voxel><voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel>"
      "</shapes><problems><problem state=\"0\"><shapes><shape id=\"1\" count=\"2\"/></shapes>"
      "<result id=\"0\"/><bitmap/></problem></problems><comment/></puzzle>";
    auto with = [&](const char * from, const char * to) { return QByteArray(good).replace(from, to); };
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("not a puzzle") << QByteArray("hello, world\n");
    QTest::newRow("cut short") << good.left(good.size() / 2);
    QTest::newRow("another root") << with("<puzzle version=\"2\">", "<puzzles version=\"2\">");
    QTest::newRow("unknown grid type") << with("<gridType type=\"0\"/>", "<gridType type=\"42\"/>");
    QTest::newRow("too few voxels") << with(">##</voxel>", ">#</voxel>");
    QTest::newRow("a piece that is no shape") << with("<shape id=\"1\"", "<shape id=\"9\"");
    QTest::newRow("a negative size") << with("x=\"2\" y=\"1\"", "x=\"-2\" y=\"1\"");
  }
  void aDamagedFileIsRefusedAndTheDocumentKept() {
    QFETCH(QByteArray, content);
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    const unsigned shapes = d->session().puzzle().getNumberOfShapes();
    QFile file(f.file("damaged.xmpuzzle"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
    file.close();
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    QSignalSpy internal(f.app.get(), &App::internalError);
    QVERIFY(!d->loadPath(file.fileName()));
    QCOMPARE(msg.count(), 1);
    QVERIFY(!msg.at(0).at(1).toString().isEmpty());
    QCOMPARE(replaced.count(), 0);
    QCOMPARE(internal.count(), 0);
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    QCOMPARE(d->session().puzzle().getNumberOfShapes(), shapes);
  }

  /* File > Import of a file that is not PuzzleSolver3D, or cut short, or
   * not local: refused with a message, the puzzle open kept (until the
   * loader's fix a foreign file imported as an empty puzzle) */
  void aFailedImportIsReportedAndTheDocumentKept() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    for (const QByteArray & content : { QByteArray("<html>not a puzzle</html>\n"), QByteArray("PIECE 2,3,1\nXX\n") }) {
      QFile file(f.file("foreign.puz"));
      QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
      file.write(content);
      file.close();
      d->importFile(QUrl::fromLocalFile(file.fileName()));
    }
    d->importFile(QUrl(QStringLiteral("https://example.com/x.puz")));
    QCOMPARE(msg.count(), 3);
    QCOMPARE(msg.at(0).at(1).toString(), QStringLiteral("Could not load puzzle, sorry!"));
    QVERIFY(msg.at(2).at(1).toString().startsWith(QStringLiteral("Could not open")));
    QCOMPARE(replaced.count(), 0);
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    QVERIFY(!d->modified());
  }

  /* A result naming no shape is the library's "no result set" (legacy
   * loads it so): the file opens, the problem has no result, and editing
   * and undo around it are no internal error. */
  void aResultThatIsNoShapeLoadsAsNoResult() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QFile file(f.file("noresult.xmpuzzle"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("<?xml version=\"1.0\"?>\n<puzzle version=\"2\"><gridType type=\"0\"/><colors/><shapes>"
               "<voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes><problems><problem state=\"0\">"
               "<shapes><shape id=\"0\" count=\"1\"/></shapes><result id=\"7\"/><bitmap/></problem></problems>"
               "<comment/></puzzle>");
    file.close();
    QSignalSpy internal(f.app.get(), &App::internalError);
    QVERIFY(d->loadPath(file.fileName()));
    QVERIFY(!d->session().puzzle().getProblem(0)->resultValid());
    makeModified(d);
    d->undo();
    d->redo();
    QCOMPARE(d->session().puzzle().getNumberOfShapes(), 2u);
    QVERIFY(!d->session().puzzle().getProblem(0)->resultValid());
    QCOMPARE(internal.count(), 0);
  }

  void aFailedSaveIsReported() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy msg(d, &DocumentController::messageRequested);
    d->saveAsFile(QUrl::fromLocalFile(f.file("no/such/dir/x")));
    QCOMPARE(msg.count(), 1);
    QVERIFY(d->fileName().isEmpty());
  }

  /* A URL that is not a local file is not a file name: no
   * "https:/host/x.xmpuzzle" under the working directory */
  void aRemoteUrlIsNeitherSavedToNorOpened() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString cwd = QDir::currentPath();
    QVERIFY(QDir::setCurrent(f.dir.path()));
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    d->saveAsFile(QUrl(QStringLiteral("https://example.com/x.xmpuzzle")));
    d->openFile(QUrl(QStringLiteral("https://example.com/x.xmpuzzle")));
    const QStringList left = QDir(f.dir.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    QDir::setCurrent(cwd);
    QCOMPARE(msg.count(), 2);
    QCOMPARE(replaced.count(), 0);
    QVERIFY(d->fileName().isEmpty());
    QVERIFY2(!left.contains(QStringLiteral("https:")), qPrintable(left.join(u',')));
  }

  void undoAndRedoReportWhereTheChangeWas() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QVERIFY(d->canUndo());
    QSignalSpy applied(d, &DocumentController::historyApplied);
    d->undo();
    QCOMPARE(applied.count(), 1);
    QCOMPARE(d->session().puzzle().getNumberOfShapes(), 0u);
    QVERIFY(d->canRedo());
    d->redo();
    QCOMPARE(d->session().puzzle().getNumberOfShapes(), 1u);
  }

  void theCommentIsSavedState() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    d->setComment(QStringLiteral("hello"));
    QCOMPARE(d->comment(), QStringLiteral("hello"));
    QVERIFY(d->modified());
  }

  void theTitleNamesTheDocumentAsThePlatformDoes() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy state(d, &DocumentController::stateChanged);
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
#if defined(Q_OS_WIN)
    QCOMPARE(d->windowTitle(), QStringLiteral("PelikanBurr - BurrTools"));
#elif defined(Q_OS_MACOS)
    QCOMPARE(d->windowTitle(), QStringLiteral("PelikanBurr"));
#else
    QCOMPARE(d->windowTitle(), QStringLiteral("PelikanBurr – BurrTools"));
#endif
    makeModified(d);
    QVERIFY(state.count() > 0);            // the title notifies with the modified state
#if defined(Q_OS_MACOS)
    QCOMPARE(d->windowTitle(), QStringLiteral("PelikanBurr — Edited"));
#else
    QVERIFY(d->windowTitle().startsWith(QLatin1Char('*')));
#endif
    d->newDocument(0);
    QVERIFY(d->windowTitle().startsWith(QLatin1String("Untitled")));
  }

  void voxelTypeNamesFollowTheOfficialList() {
    QCOMPARE(DocumentController::gridTypeDisplayName(0), QStringLiteral("Brick"));
    QCOMPARE(DocumentController::gridTypeDisplayName(1), QStringLiteral("Triangular Prism"));
    QCOMPARE(DocumentController::gridTypeDisplayName(2), QStringLiteral("Spheres"));
    QCOMPARE(DocumentController::gridTypeDisplayName(3), QStringLiteral("Rhombic Tetrahedra"));
    QCOMPARE(DocumentController::gridTypeDisplayName(4), QStringLiteral("Tetrahedra-Octahedra"));
    QCOMPARE(DocumentController::gridTypeDisplayName(99), QString());
  }

  // --- the file flows against a real folder -------------------------------

  void saveWritesToTheFilesPath() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString folder = openCopy(f, d);
    QVERIFY(!folder.isEmpty());
    const QString path = folder + QStringLiteral("/p.xmpuzzle");
    QVERIFY(QFile::remove(path));
    makeModified(d);
    QSignalSpy saveAs(d, &DocumentController::saveAsRequested);
    QSignalSpy msg(d, &DocumentController::messageRequested);
    d->save();
    QCOMPARE(saveAs.count(), 0);
    QCOMPARE(msg.count(), 0);
    QVERIFY(QFile::exists(path));
    QVERIFY(!d->modified());
  }

  void saveWithoutANameAsksWhere() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy saveAs(d, &DocumentController::saveAsRequested);
    d->save();
    QCOMPARE(saveAs.count(), 1);
    d->requestSaveAs();
    QCOMPARE(saveAs.count(), 2);
  }

  void aSaveThatFailsSaysSoAndKeepsTheChanges() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString folder = openCopy(f, d);
    QVERIFY(!folder.isEmpty());
    makeModified(d);
    QVERIFY(QDir(folder).removeRecursively());
    QSignalSpy msg(d, &DocumentController::messageRequested);
    d->save();
    QCOMPARE(msg.count(), 1);
    QCOMPARE(msg.at(0).at(1).toString(), QStringLiteral("The puzzle was NOT saved."));
    QVERIFY(d->modified());
  }

  void savingFromTheQuestionSavesThenContinues() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString folder = openCopy(f, d);
    QVERIFY(!folder.isEmpty());
    const QString path = folder + QStringLiteral("/p.xmpuzzle");
    QVERIFY(QFile::remove(path));
    makeModified(d);
    QSignalSpy open(d, &DocumentController::openFileRequested);
    d->requestOpen();
    d->resolveDiscard(DocumentController::Save);
    QVERIFY(QFile::exists(path));
    QVERIFY(!d->modified());
    QCOMPARE(open.count(), 1);
    d->cancelFlow();
    QVERIFY(!d->flowPending());
  }

  void aFailedSaveFromTheQuestionEndsTheFlow() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString folder = openCopy(f, d);
    QVERIFY(!folder.isEmpty());
    makeModified(d);
    QVERIFY(QDir(folder).removeRecursively());
    QSignalSpy quit(d, &DocumentController::quitApproved);
    QSignalSpy msg(d, &DocumentController::messageRequested);
    d->requestQuit();
    d->resolveDiscard(DocumentController::Save);
    QCOMPARE(quit.count(), 0);
    QCOMPARE(msg.count(), 1);
    QCOMPARE(msg.at(0).at(1).toString(), QStringLiteral("The puzzle could not be saved."));
    QVERIFY(!d->flowPending());
    QVERIFY(d->modified());
  }

  void aFailedSaveAsFromTheQuestionEndsTheFlow() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy type(d, &DocumentController::newFileTypeRequested);
    d->requestNew();
    d->resolveDiscard(DocumentController::Save);
    QVERIFY(d->flowPending());
    d->saveAsFile(QUrl::fromLocalFile(f.file("no/such/dir/x")));
    QVERIFY(!d->flowPending());
    QCOMPARE(type.count(), 0);
  }

  void anAnswerWithNoQuestionIsIgnored() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy state(d, &DocumentController::stateChanged);
    d->resolveDiscard(DocumentController::Discard);
    d->cancelFlow();
    QCOMPARE(state.count(), 0);
  }

  void aSecondRequestWaitsForTheFirst() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy confirm(d, &DocumentController::confirmDiscardRequested);
    d->requestOpen();
    d->requestQuit();
    d->requestOpenPath(QStringLiteral("examples/PelikanBurr.xmpuzzle"));
    QCOMPARE(confirm.count(), 1);
    QCOMPARE(confirm.at(0).at(0).toString(), QStringLiteral("open another puzzle"));
  }

  void aPathFromTheSystemOpensAtOnceWithoutChanges() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy confirm(d, &DocumentController::confirmDiscardRequested);
    d->requestOpenPath(QStringLiteral("examples/PelikanBurr.xmpuzzle"));
    QCOMPARE(confirm.count(), 0);
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    QVERIFY(!d->flowPending());
  }

  /* A file dropped on the window: opened at once over a blank document, else
   * after a question; a file that is no puzzle is refused with the reason. */
  void aDroppedPuzzleOpensAtOnceOnlyOverABlankDocument() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy ask(d, &DocumentController::dropQuestionRequested);
    const QUrl pelikan = QUrl::fromLocalFile(QFileInfo(QStringLiteral("examples/PelikanBurr.xmpuzzle")).absoluteFilePath());
    const QUrl cube = QUrl::fromLocalFile(QFileInfo(QStringLiteral("examples/DiagonalCube.xmpuzzle")).absoluteFilePath());
    d->dropFiles({ pelikan });
    QCOMPARE(ask.count(), 0);
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));

    // the same file again, or two at once: said, nothing asked
    QSignalSpy flash(d, &DocumentController::flashRequested);
    d->dropFiles({ pelikan });
    d->dropFiles({ pelikan, cube });
    QCOMPARE(flash.count(), 2);
    QCOMPARE(ask.count(), 0);

    // another: asked, and kept, or opened here
    d->dropFiles({ cube });
    QCOMPARE(ask.count(), 1);
    QCOMPARE(ask.at(0), QVariantList({ QStringLiteral("DiagonalCube.xmpuzzle"), QStringLiteral("PelikanBurr.xmpuzzle"), false, true }));
    d->dropFiles({ cube });                       // one question at a time
    QCOMPARE(ask.count(), 1);
    d->resolveDrop(DocumentController::KeepDocument);
    QVERIFY(!d->flowPending());
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    d->dropFiles({ cube });
    d->resolveDrop(DocumentController::OpenHere);
    QVERIFY(!d->flowPending());
    QCOMPARE(d->fileName(), QStringLiteral("DiagonalCube.xmpuzzle"));
  }

  void aDroppedPuzzleOpensInAWindowOfItsOwn() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QStringList opened;
    bool starts = true;
    d->setWindowOpener([&](const QString & path) { opened << path; return starts; });
    QSignalSpy message(d, &DocumentController::dropFailed);
    const QString path = QFileInfo(QStringLiteral("examples/PelikanBurr.xmpuzzle")).absoluteFilePath();
    d->dropFiles({ QUrl::fromLocalFile(path) });
    d->resolveDrop(DocumentController::OpenInNewWindow);
    QCOMPARE(opened, QStringList(path));
    QCOMPARE(message.count(), 0);
    QVERIFY(d->modified());
    QVERIFY(d->fileName().isEmpty());
    // a window that does not come up is said
    starts = false;
    d->dropFiles({ QUrl::fromLocalFile(path) });
    d->resolveDrop(DocumentController::OpenInNewWindow);
    QCOMPARE(message.count(), 1);

    // while the document is busy, only that is offered
    QSignalSpy ask(d, &DocumentController::dropQuestionRequested);
    d->setBusy(true);
    d->dropFiles({ QUrl::fromLocalFile(path) });
    QCOMPARE(ask.count(), 1);
    QCOMPARE(ask.at(0).at(3).toBool(), false);
    d->resolveDrop(DocumentController::OpenHere);     // refused
    QVERIFY(!d->flowPending());
    QVERIFY(d->fileName().isEmpty());
    d->setBusy(false);
  }

  void unsavedChangesAreSavedBeforeADroppedPuzzleOpensHere() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QUrl cube = QUrl::fromLocalFile(QFileInfo(QStringLiteral("examples/DiagonalCube.xmpuzzle")).absoluteFilePath());
    QVERIFY(!openCopy(f, d).isEmpty());
    d->setComment(QStringLiteral("kept"));
    QSignalSpy ask(d, &DocumentController::dropQuestionRequested);
    d->dropFiles({ cube });
    QCOMPARE(ask.at(0).at(2).toBool(), true);
    d->resolveDrop(DocumentController::OpenHere);
    QCOMPARE(d->fileName(), QStringLiteral("DiagonalCube.xmpuzzle"));
    QVERIFY(d->loadPath(f.file("doc/p.xmpuzzle")));
    QCOMPARE(d->comment(), QStringLiteral("kept"));

    // never saved: a name is asked for first, and without one all stays
    d->newDocument(int(gridType_c::GT_BRICKS));
    makeModified(d);
    QSignalSpy saveAs(d, &DocumentController::saveAsRequested);
    d->dropFiles({ cube });
    d->resolveDrop(DocumentController::OpenHere);
    QCOMPARE(saveAs.count(), 1);
    d->cancelFlow();
    QVERIFY(d->modified());
    QVERIFY(d->fileName().isEmpty());
    d->dropFiles({ cube });
    d->resolveDrop(DocumentController::OpenHere);
    d->saveAsFile(QUrl::fromLocalFile(f.file("named")));
    QVERIFY(QFile::exists(f.file("named.xmpuzzle")));
    QCOMPARE(d->fileName(), QStringLiteral("DiagonalCube.xmpuzzle"));
  }

  void aDroppedFileThatIsNoPuzzleIsRefusedWithTheReason() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QVERIFY(writeFile(f.file("letter.xmpuzzle"), "Dear puzzle,"));
    QSignalSpy ask(d, &DocumentController::dropQuestionRequested);
    QSignalSpy message(d, &DocumentController::dropFailed);
    d->dropFiles({ QUrl::fromLocalFile(f.file("letter.xmpuzzle")) });
    d->dropFiles({ QUrl::fromLocalFile(f.dir.path()) });
    d->dropFiles({ QUrl(QStringLiteral("https://example.com/a.xmpuzzle")) });
    QCOMPARE(ask.count(), 0);
    QCOMPARE(message.count(), 3);
    QVERIFY(message.at(0).at(1).toString().contains(QStringLiteral("letter.xmpuzzle")));
    QVERIFY(!d->flowPending());
    QVERIFY(d->modified());
  }

  void aPathFromTheSystemAsksAboutChangesFirst() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    makeModified(d);
    QSignalSpy confirm(d, &DocumentController::confirmDiscardRequested);
    d->requestOpenPath(QStringLiteral("examples/PelikanBurr.xmpuzzle"));
    QCOMPARE(confirm.count(), 1);
    QCOMPARE(confirm.at(0).at(0).toString(), QStringLiteral("open that puzzle"));
    QVERIFY(d->fileName().isEmpty());
    d->resolveDiscard(DocumentController::Discard);
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    QVERIFY(!d->flowPending());
  }

  void aPuzzleSolver3DFileIsImported() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString src = f.file("cube.puz");
    QVERIFY(writeFile(src, "PIECE 1,1,1\nX\nRESULT 1,1,1\nX\n"));
    QSignalSpy pick(d, &DocumentController::importFileRequested);
    d->requestImport();
    QCOMPARE(pick.count(), 1);
    QVERIFY(d->flowPending());
    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    d->importFile(QUrl::fromLocalFile(src));
    QCOMPARE(replaced.count(), 1);
    QVERIFY(!d->flowPending());
    QVERIFY(d->modified());
    QVERIFY(d->fileName().isEmpty());
    QVERIFY(d->session().puzzle().getNumberOfShapes() > 0);
  }

  void anImportThatFailsSaysWhy() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QSignalSpy replaced(d, &DocumentController::documentReplaced);
    d->importFile(QUrl::fromLocalFile(f.file("no-such.puz")));
    QCOMPARE(msg.count(), 1);
    QCOMPARE(msg.at(0).at(0).toString(), QStringLiteral("Import"));
    QVERIFY(!msg.at(0).at(1).toString().isEmpty());
    QCOMPARE(replaced.count(), 0);
  }

  void aDamagedPuzzleFileIsReported() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString path = f.file("bad.xmpuzzle");
    QVERIFY(writeFile(path, "<?xml version=\"1.0\"?>\n<puzzle version=\"2\"><gridType type=\"0\"/><shapes>"));
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QVERIFY(!d->loadPath(path));
    QCOMPARE(msg.count(), 1);
    QVERIFY(msg.at(0).at(1).toString().startsWith(QLatin1String("load error")));
    QVERIFY(d->fileName().isEmpty());
  }

  /* a search saved half done; and a comment marked to show on opening */
  void anUnfinishedSearchAndAPopupCommentAreTold() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    const QString path = f.file("started.xmpuzzle");
    QVERIFY(writeFile(path,
      "<?xml version=\"1.0\"?>\n"
      "<puzzle version=\"2\">\n"
      "  <gridType type=\"0\"/>\n"
      "  <colors/>\n"
      "  <shapes><voxel x=\"1\" y=\"1\" z=\"1\" type=\"0\">#</voxel></shapes>\n"
      "  <problems>\n"
      "    <problem state=\"1\" assemblies=\"0\" solutions=\"0\" time=\"0\">\n"
      "      <shapes><shape id=\"0\" count=\"1\"/></shapes>\n"
      "      <result id=\"0\"/>\n"
      "      <bitmap/>\n"
      "    </problem>\n"
      "  </problems>\n"
      "  <comment popup=\"\">Read me first</comment>\n"
      "</puzzle>\n"));
    QSignalSpy msg(d, &DocumentController::messageRequested);
    QVERIFY(d->loadPath(path));
    QCOMPARE(msg.count(), 2);
    QCOMPARE(msg.at(0).at(1).toString(),
             QStringLiteral("This puzzle file contains started but not finished search for solutions."));
    QCOMPARE(msg.at(1).at(0).toString(), QStringLiteral("Comment"));
    QCOMPARE(msg.at(1).at(1).toString(), QStringLiteral("Read me first"));
  }

  void anUnknownGridTypeMakesBricks() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    d->newDocument(gridType_c::GT_SPHERES);
    d->newDocument(99);
    QCOMPARE(d->gridTypeName(), QStringLiteral("Brick"));
    d->newDocument(-1);
    QCOMPARE(d->gridTypeName(), QStringLiteral("Brick"));
  }

  void theFirstCommandLineFileThatLoadsWins() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(!d->startupFilesPending());
    d->setStartupFiles({ QStringLiteral("examples/nope.xmpuzzle"), QStringLiteral("examples/PelikanBurr.xmpuzzle"),
                         QStringLiteral("examples/BrokenSticks.xmpuzzle") });
    QVERIFY(d->startupFilesPending());
    QVERIFY(d->fileName().isEmpty());                  // nothing opened before it is asked
    QSignalSpy done(d, &DocumentController::startupFilesLoaded);
    QSignalSpy msg(d, &DocumentController::messageRequested);
    d->loadStartupFiles();
    QCOMPARE(done.count(), 1);
    QVERIFY(!d->startupFilesPending());
    QVERIFY(d->startupFileLoaded());
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    QVERIFY(msg.count() >= 1);                         // the missing one was reported
    d->loadStartupFiles();                             // once only
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
  }

  void noCommandLineFileStillSaysItIsDone() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy done(d, &DocumentController::startupFilesLoaded);
    d->loadStartupFiles();
    QCOMPARE(done.count(), 1);
    QVERIFY(!d->startupFileLoaded());
  }

  void aDashOnTheCommandLineReadsThePuzzleFromStandardInput() {
    StdinFrom in("examples/PelikanBurr.xmpuzzle");
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    d->setStartupFiles({ QStringLiteral("-"), QStringLiteral("examples/BrokenSticks.xmpuzzle") });
    d->loadStartupFiles();
    QVERIFY(d->startupFileLoaded());
    QVERIFY(d->fileName().isEmpty());                  // no file behind it, and not the next one
    QVERIFY(d->modified());                            // only here: closing has to ask
    QVERIFY(d->windowTitle().contains(QStringLiteral("Untitled")));
  }

  void aDashWithNothingOnStandardInputSaysSoAndTheNextFileLoads() {
    QTemporaryFile empty;
    QVERIFY(empty.open());
    empty.close();
    StdinFrom in(empty.fileName().toLocal8Bit().constData());
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    d->setStartupFiles({ QStringLiteral("-"), QStringLiteral("examples/PelikanBurr.xmpuzzle") });
    QSignalSpy msg(d, &DocumentController::messageRequested);
    d->loadStartupFiles();
    QVERIFY(msg.count() >= 1);                         // the puzzle's comment may follow
    QCOMPARE(msg.first().at(1).toString(), QStringLiteral("no puzzle on standard input"));
    QVERIFY(d->startupFileLoaded());
    QCOMPARE(d->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
  }

  /* where it does not apply -- a platform other than "windows", here the
   * tests' offscreen one -- the window keeps a device of Qt's own */
  void theEarlyDeviceIsOnlyHandedToAWindowsWindow() {
    EarlyGraphicsDevice early;
    QQuickWindow w;
    const bool adopted = early.adopt(&w);
    if (QGuiApplication::platformName() != QLatin1String("windows"))
      QVERIFY(!adopted);
    QVERIFY(!early.adopt(nullptr));
  }

  /* BURRTOOLS_QML_OUTLINES: the named items it outlines and where each
   * was declared */
  void theOutlinesNameEachItemAndWhereItWasDeclared() {
    QQmlEngine engine;
    QQmlComponent c(&engine);
    c.setData("import QtQuick\n"
              "Item {\n"
              "  objectName: \"outer\"\n"
              "  Item { objectName: \"inner\" }\n"
              "  Item { visible: false; Item { objectName: \"hidden\" } }\n"
              "  Item { Item { objectName: \"deep\" } }\n"
              "}\n", QUrl(QStringLiteral("qrc:/probe/Probe.qml")));
    std::unique_ptr<QObject> o(c.create());
    auto * root = qobject_cast<QQuickItem *>(o.get());
    QVERIFY2(root, qPrintable(c.errorString()));
    QStringList names;
    for (QQuickItem * i : QmlOutlines::namedItems(root))
      names << i->objectName();
    QCOMPARE(names, QStringList({ "outer", "inner", "deep" }));
    QCOMPARE(QmlOutlines::declaredAt(root), QStringLiteral("Probe.qml:2"));
    QCOMPARE(QmlOutlines::declaredAt(QmlOutlines::namedItems(root).at(2)), QStringLiteral("Probe.qml:6"));
    QObject plain;
    QVERIFY(QmlOutlines::declaredAt(&plain).isEmpty());
  }

  void undoAndRedoWithNothingToDoDoNothing() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QSignalSpy applied(d, &DocumentController::historyApplied);
    QSignalSpy state(d, &DocumentController::stateChanged);
    d->undo();
    d->redo();
    QCOMPARE(applied.count(), 0);
    QCOMPARE(state.count(), 0);
  }
};

// ---------------------------------------------------------------------------

class TestLayout : public QObject {
  Q_OBJECT

private slots:

  void collapsePersistsPerWorkspaceAndFocusDoesNot() {
    Fixture f;
    f.make();
    LayoutController * l = f.app->layout();
    l->setRightCollapsed(true);
    l->setWorkspace(LayoutController::Solver);
    l->setLeftCollapsed(true);
    l->toggleFocus3d();
    QCOMPARE(l->focus(), int(LayoutController::Focus3d));

    f.app.reset();
    f.make();
    l = f.app->layout();
    QCOMPARE(l->workspace(), int(LayoutController::Entities));
    QCOMPARE(l->focus(), int(LayoutController::FocusNone));
    QCOMPARE(l->rightCollapsed(), true);
    QCOMPARE(l->leftCollapsed(), false);
    l->setWorkspace(LayoutController::Solver);
    QCOMPARE(l->leftCollapsed(), true);
  }

  void widthsFollowWindowAndDensity() {
    Fixture f;
    f.make();
    LayoutController * l = f.app->layout();
    l->setWindowWidth(1600);
    QCOMPARE(l->leftWidth(), 320.0);
    QCOMPARE(l->centreWidth(), 864.0);
    QCOMPARE(l->rightWidth(), 340.0);
    QSignalSpy changed(l, &LayoutController::changed);
    f.app->settings()->setDensity(QStringLiteral("minimal"));
    QVERIFY(changed.count() >= 1);
    QCOMPARE(l->centreWidth(), 970.0);
    f.app->settings()->setDensity(QStringLiteral("standard"));
  }

  void escapeLeavesFocusOnly() {
    Fixture f;
    f.make();
    LayoutController * l = f.app->layout();
    QVERIFY(!l->escape());
    l->toggleFocus2d();
    QVERIFY(l->escape());
    QCOMPARE(l->focus(), int(LayoutController::FocusNone));
  }
};

// ---------------------------------------------------------------------------

class TestCommands : public QObject {
  Q_OBJECT

private slots:

  void menuBarAndItemsComeFromTheTable() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    const QVariantList bar = c->menuBar();
    QStringList keys;
    for (const QVariant & v : bar)
      keys << v.toMap().value(QStringLiteral("key")).toString();
    QCOMPARE(keys, QStringList({ "file", "edit", "view", "export", "help" }));

    const QVariantList file = c->menuItems(QStringLiteral("file"));
    QCOMPARE(file.first().toMap().value(QStringLiteral("key")).toString(), QStringLiteral("file.new"));
    QVERIFY(c->menuItems(QStringLiteral("nosuchmenu")).isEmpty());

    // labels as the platform writes them: Exit on Windows, no access keys on macOS
    QString quit;
    for (const QVariant & v : file)
      if (v.toMap().value(QStringLiteral("key")).toString() == QLatin1String("file.quit"))
        quit = v.toMap().value(QStringLiteral("label")).toString();
#if defined(Q_OS_WIN)
    QCOMPARE(quit, QStringLiteral("E&xit"));
#elif defined(Q_OS_MACOS)
    QCOMPARE(quit, QStringLiteral("Quit"));
#else
    QCOMPARE(quit, QStringLiteral("&Quit"));
#endif

    bool saveHasShortcut = false;
    for (const QVariant & v : file)
      if (v.toMap().value(QStringLiteral("key")).toString() == QLatin1String("file.save"))
        saveHasShortcut = !v.toMap().value(QStringLiteral("shortcutText")).toString().isEmpty();
    QVERIFY(saveHasShortcut);
  }

  void menuItemsOwnTheirFirstShortcut() {
    // on macOS the menu item owns Ctrl+O (Cmd+O, a key equivalent) and F3
    // stays a separate binding; elsewhere the menus only display keys.
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    QStringList openKeys;
    for (const QVariant & v : c->shortcuts())
      if (v.toMap().value(QStringLiteral("key")).toString() == QLatin1String("file.open"))
        openKeys = v.toMap().value(QStringLiteral("sequences")).toStringList();
    if (CommandController::menuItemsOwnShortcuts())
      QCOMPARE(openKeys, QStringList({ "F3" }));
    else
      QCOMPARE(openKeys, QStringList({ "Ctrl+O", "F3" }));

    // the menu shows up to two of them
    QString openText;
    for (const QVariant & v : c->menuItems(QStringLiteral("file")))
      if (v.toMap().value(QStringLiteral("key")).toString() == QLatin1String("file.open"))
        openText = v.toMap().value(QStringLiteral("shortcutText")).toString();
#ifdef Q_OS_MACOS
    QCOMPARE(openText.count(QStringLiteral(" / ")), 1);
#else
    QCOMPARE(openText, QStringLiteral("Ctrl+O / F3"));
#endif

    QVERIFY(!c->blocked());
    c->setBlocked(true);
    QVERIFY(c->blocked());
    c->setBlocked(false);
  }

  void showMenuBarIsACheckableToggle() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    QVERIFY(c->isCheckable(QStringLiteral("view.menuBar")));
    QVERIFY(!c->isCheckable(QStringLiteral("file.save")));
    QVERIFY(c->isChecked(QStringLiteral("view.menuBar")));
    QSignalSpy rev(c, &CommandController::revisionChanged);
    c->trigger(QStringLiteral("view.menuBar"));
    QVERIFY(!f.app->settings()->showMenuBar());
    QVERIFY(!c->isChecked(QStringLiteral("view.menuBar")));
    QVERIFY(rev.count() > 0);              // menus re-read the check mark
    f.app.reset();
    f.make();                              // it is remembered
    QVERIFY(!f.app->settings()->showMenuBar());
    f.app->settings()->restoreAllDefaults();
    QVERIFY(!f.app->settings()->showMenuBar());   // window state, not a Settings row

    // the item exists only where the menu bar can be hidden
    bool listed = false;
    for (const QVariant & v : f.app->commands()->menuItems(QStringLiteral("view")))
      if (v.toMap().value(QStringLiteral("key")).toString() == QLatin1String("view.menuBar"))
        listed = v.toMap().value(QStringLiteral("checkable")).toBool();
    QCOMPARE(listed, CommandController::menuBarHideable());
  }

  void theShortcutsWindowListsEveryKeyThatIsNotInAMenu() {
    // C22: the help window is the user-facing copy of the command table.
    // Menu commands show their keys in the menus; every other key must be
    // in the window, written as the window writes it.
    Fixture f;
    f.make();
    QSet<QString> listed;
    for (const QVariant & g : f.app->commands()->shortcutHelp()) {
      const QVariantMap group = g.toMap();
      QVERIFY(!group.value(QStringLiteral("title")).toString().isEmpty());
      const QVariantList rows = group.value(QStringLiteral("rows")).toList();
      QVERIFY(!rows.isEmpty());
      for (const QVariant & r : rows) {
        const QVariantMap row = r.toMap();
        QVERIFY(!row.value(QStringLiteral("action")).toString().isEmpty());
        const QVariantList keys = row.value(QStringLiteral("keys")).toList();
        QVERIFY2(!keys.isEmpty(), qPrintable(row.value(QStringLiteral("action")).toString()));
        for (const QVariant & alt : keys) {
          QStringList caps;
          for (const QVariant & part : alt.toList()) {
            QVERIFY(!part.toMap().value(QStringLiteral("text")).toString().isEmpty());
            caps << part.toMap().value(QStringLiteral("text")).toString();
          }
          listed.insert(caps.join(QLatin1Char('+')));
        }
      }
    }
    for (const auto & c : btui::commandTable()) {
      if (btui::menuOn(c, btui::currentPlatform()) != btui::Menu::None)
        continue;
      for (auto s : CommandController::platformShortcuts(c)) {
        const QString text = CommandController::keyCaps(s).join(QLatin1Char('+'));
        QVERIFY2(listed.contains(text), qPrintable(QStringLiteral("%1 (%2) is missing from Help > Keyboard shortcuts")
                                                      .arg(QString::fromUtf8(c.key.data(), qsizetype(c.key.size())), text)));
      }
    }
    // and the global keys the spec puts under "Everywhere", though they are in menus
    for (const char * key : { "settings", "help.shortcuts", "view.focus3d", "view.fullScreen", "workspace.entities" }) {
      const btui::CommandInfo * c = btui::findCommand(key);
      QVERIFY(c);
      for (auto s : CommandController::platformShortcuts(*c))
        QVERIFY2(listed.contains(CommandController::keyCaps(s).join(QLatin1Char('+'))), key);
    }
  }

  void keyCapsFollowThePlatform() {
#ifdef Q_OS_MACOS
    QCOMPARE(CommandController::keyCaps("Ctrl+Shift+F").size(), 1);
#else
    QCOMPARE(CommandController::keyCaps("Ctrl+Shift+F"), QStringList({ "Ctrl", "Shift", "F" }));
    QCOMPARE(CommandController::keyCaps("Ctrl++").last(), QStringLiteral("+"));
#endif
  }

  void undoIsDisabledWithNothingToUndo() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    QVERIFY(!c->isEnabled(QStringLiteral("edit.undo")));
    QSignalSpy applied(f.app->document(), &DocumentController::historyApplied);
    c->trigger(QStringLiteral("edit.undo"));
    QCOMPARE(applied.count(), 0);
  }

  void exportNeedsAShape() {
    // legacy updateInterface(): Image and STL grey out on an empty puzzle;
    // the vector export draws the current view and stays available
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    QVERIFY(!c->isEnabled(QStringLiteral("export.image")));
    QVERIFY(!c->isEnabled(QStringLiteral("export.stl")));
    QVERIFY(c->isEnabled(QStringLiteral("export.vector")));
    QSignalSpy stl(c, &CommandController::stlExportRequested);
    c->trigger(QStringLiteral("export.stl"));
    QCOMPARE(stl.count(), 0);

    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QVERIFY(c->isEnabled(QStringLiteral("export.image")));
    QVERIFY(c->isEnabled(QStringLiteral("export.stl")));
    c->trigger(QStringLiteral("export.stl"));
    QCOMPARE(stl.count(), 1);
  }

  void puzzleCadExportWritesTheSelectedProblem() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    PuzzleCadExportController * e = f.app->puzzleCad();
    QVERIFY(!c->isEnabled(QStringLiteral("export.puzzlecad")));       // no shape
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QVERIFY(c->isEnabled(QStringLiteral("export.puzzlecad")));

    f.app->shapes()->select(1);
    e->begin();
    QCOMPARE(e->selectionMode(), 0);
    QCOMPARE(e->problemIndex(), f.app->puzzle()->problem());
    QCOMPARE(e->shapeIndex(), 1);
    QCOMPARE(e->suggestedName(), QStringLiteral("PelikanBurr.scad"));

    const QString path = f.file("out.scad");
    QSignalSpy exported(e, &PuzzleCadExportController::exported);
    QSignalSpy failed(e, &PuzzleCadExportController::failed);
    QVERIFY(e->exportTo(QUrl::fromLocalFile(path)));
    QCOMPARE(exported.count(), 1);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray text = file.readAll();
    file.close();
    QVERIFY(text.startsWith("include <puzzlecad.scad>"));

    // a parameter that cannot be used leaves the file as it was
    e->setBevelText(QStringLiteral("-1"));
    QVERIFY(!e->exportTo(QUrl::fromLocalFile(path)));
    QCOMPARE(failed.count(), 1);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), text);

    // opening the dialog again starts from the defaults
    e->setSelectionMode(2);
    e->begin();
    QCOMPARE(e->selectionMode(), 0);
    QVERIFY(e->bevelText().isEmpty());
  }

  void menuToolsOpenTheirDialogs() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    QSignalSpy convert(c, &CommandController::convertRequested);
    QSignalSpy import(c, &CommandController::importAssembliesRequested);
    QSignalSpy status(c, &CommandController::statusRequested);
    c->trigger(QStringLiteral("file.convert"));
    c->trigger(QStringLiteral("file.importAssemblies"));
    c->trigger(QStringLiteral("status"));
    QSignalSpy vector(c, &CommandController::vectorExportRequested);
    c->trigger(QStringLiteral("export.vector"));
    QCOMPARE(vector.count(), 1);
    QCOMPARE(convert.count(), 1);
    QCOMPARE(import.count(), 1);
    QCOMPARE(status.count(), 1);

    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QSignalSpy image(c, &CommandController::imageExportRequested);
    c->trigger(QStringLiteral("export.image"));
    QCOMPARE(image.count(), 1);
  }

  void layoutCommandsReachTheLayout() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    c->trigger(QStringLiteral("workspace.puzzle"));
    QCOMPARE(f.app->layout()->workspace(), int(LayoutController::Puzzle));
    c->trigger(QStringLiteral("view.focus3d"));
    QCOMPARE(f.app->layout()->focus(), int(LayoutController::Focus3d));
    c->trigger(QStringLiteral("layout.toggleRight"));
    QCOMPARE(f.app->layout()->focus(), int(LayoutController::FocusNone));
  }

  /* Each command of the table, run from where it is enabled, does something
   * a window or controller would see -- a signal of the command,
   * document, layout, view or settings controller, or a link opened. */
  void everyCommandOfTheTableDoesSomething() {
    Fixture f;
    f.make();
    App * a = f.app.get();
    DocumentController * d = a->document();
    CommandController * c = a->commands();
    LayoutController * layout = a->layout();
    QVERIFY(!openCopy(f, d).isEmpty());
    // something to undo and redo
    d->editStructure(0, [](puzzle_c & p) { p.addShape(2, 2, 2); return true; });

    UrlCatcher links;
    QDesktopServices::setUrlHandler(QStringLiteral("https"), &links, "open");
    auto restore = qScopeGuard([] { QDesktopServices::unsetUrlHandler(QStringLiteral("https")); });

    std::vector<std::unique_ptr<AnySignal>> spies;
    for (QObject * o : std::initializer_list<QObject *>{ c, d, layout, a->viewport(), a->editor(), a->settings(), a->shapes(), a->puzzle() })
      spies.push_back(std::make_unique<AnySignal>(o));
    auto happened = [&] {
      int n = int(links.urls.size());
      for (const auto & s : spies)
        n += s->count();
      return n;
    };

    int run = 0;
    for (const auto & info : btui::commandTable()) {
      const QString key = QString::fromUtf8(info.key.data(), qsizetype(info.key.size()));
      // from where it can change something
      d->cancelFlow();
      layout->setWorkspace(key == QLatin1String("workspace.entities") ? LayoutController::Puzzle
                                                                      : LayoutController::Entities);
      if (key == QLatin1String("view.orbit"))
        a->viewport()->setNavMode(QStringLiteral("pan"));
      if (key == QLatin1String("editor.layerDown"))
        a->editor()->setLayer(1);
      // another tool than the one the key picks
      if (key.startsWith(QLatin1String("editor.tool.")))
        a->editor()->setTool(key == QLatin1String("editor.tool.fixed") ? EditorController::Paint : EditorController::Fixed);
      // a shape with one before it
      if (key.startsWith(QLatin1String("shapes.")))
        a->shapes()->select(1);
      // a problem with one before it, and a piece of it
      if (key.startsWith(QLatin1String("problems.")) || key.startsWith(QLatin1String("pieces."))) {
        layout->setWorkspace(LayoutController::Puzzle);
        PuzzleController * z = a->puzzle();
        while (z->problems()->count() < 2)
          z->newProblem();
        z->selectProblem(key == QLatin1String("problems.moveLater") ? 0 : 1);
        d->resolveSolutionsWarning(false);
        z->selectPiece(1);
        if (z->pieceMax() == 0)
          z->stepPiece(1, 1);
      }
      for (auto & s : spies)
        s->clear();
      links.urls.clear();

      QVERIFY2(c->isEnabled(key), qPrintable(key));
      c->trigger(key);
      QVERIFY2(happened() > 0, qPrintable(key + QStringLiteral(" did nothing")));
      run++;
    }
    QCOMPARE(run, int(btui::commandTable().size()));

    // the help link is the user guide's
    c->trigger(QStringLiteral("help.guide"));
    QCOMPARE(links.urls.size(), 1);
    QCOMPARE(links.urls.first(), QUrl(QStringLiteral("https://burr-tools.github.io/guide/")));
  }

  void aDisabledOrUnknownCommandDoesNothing() {
    Fixture f;
    f.make();
    App * a = f.app.get();
    CommandController * c = a->commands();
    QVERIFY(a->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    a->layout()->setWorkspace(LayoutController::Solver);
    const int layer = a->editor()->layer();
    QVERIFY(!c->isEnabled(QStringLiteral("editor.layerUp")));
    c->trigger(QStringLiteral("editor.layerUp"));
    c->trigger(QStringLiteral("editor.layerDown"));
    QCOMPARE(a->editor()->layer(), layer);
    QVERIFY(!c->isEnabled(QStringLiteral("no.such.command")));
    AnySignal any(c);
    c->trigger(QStringLiteral("no.such.command"));
    QCOMPARE(any.count(), 0);
  }

  void dialogCommandsAskQml() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    QSignalSpy about(c, &CommandController::aboutRequested);
    QSignalSpy comment(c, &CommandController::commentRequested);
    QSignalSpy settings(c, &CommandController::settingsRequested);
    QSignalSpy full(c, &CommandController::fullScreenToggleRequested);
    c->trigger(QStringLiteral("about"));
    c->trigger(QStringLiteral("editcomment"));
    c->trigger(QStringLiteral("settings"));
    c->trigger(QStringLiteral("view.fullScreen"));
    QCOMPARE(about.count(), 1);
    QCOMPARE(comment.count(), 1);
    QCOMPARE(settings.count(), 1);
    QCOMPARE(full.count(), 1);
  }

  void selfCheckPasses() {
    QCOMPARE(selfCheck(), QString());
  }
};

// ---------------------------------------------------------------------------

class TestKeyboardCues : public QObject {
  Q_OBJECT

  static void press(QObject * target, int key) {
    QKeyEvent e(QEvent::KeyPress, key, key == Qt::Key_Alt ? Qt::AltModifier : Qt::NoModifier);
    QCoreApplication::sendEvent(target, &e);
  }

  static void release(QObject * target, int key) {
    QKeyEvent e(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &e);
  }
  static bool send(QObject * target, QEvent::Type type, int key, Qt::KeyboardModifiers mods) {
    // claimed: a filter took it, or someone accepted it (events start accepted,
    // so it starts ignored here, as Qt sends a ShortcutOverride)
    QKeyEvent e(type, key, mods);
    e.ignore();
    const bool filtered = QCoreApplication::sendEvent(target, &e);
    return filtered || e.isAccepted();
  }
  static void tapAlt(QObject * target) {
    press(target, Qt::Key_Alt);
    release(target, Qt::Key_Alt);
  }

private slots:

  void theKeyboardMovingTheFocusIsToldFromTheMouse() {
    // a click focuses without a ring; Tab or an arrow starts them, a click ends them
    KeyboardCues cues;
    QSignalSpy changed(&cues, &KeyboardCues::navigatingChanged);
    QVERIFY(!cues.navigating());
    QWindow w;
    const auto key = [&](int k) {
      QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier);
      QCoreApplication::sendEvent(&w, &e);
    };
    const auto press = [&] {
      QMouseEvent e(QEvent::MouseButtonPress, QPointF(1, 1), QPointF(1, 1), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(&w, &e);
    };
    key(Qt::Key_A);
    QVERIFY(!cues.navigating());
    key(Qt::Key_Tab);
    QVERIFY(cues.navigating());
    press();
    QVERIFY(!cues.navigating());
    key(Qt::Key_Backtab);
    QVERIFY(cues.navigating());
    press();
    key(Qt::Key_Down);
    QVERIFY(cues.navigating());
    QCOMPARE(changed.count(), 5);
  }


  void altShowsTheAccessKeysUntilTheKeyboardIsDone() {
    // Windows convention: underlines appear from an Alt press until a click,
    // Esc, leaving the application or running a menu command
    if (KeyboardCues::alwaysShown())
      QSKIP("this system underlines access keys always");
    KeyboardCues cues;
    QObject target;          // any receiver: the cues watch the whole application
    QSignalSpy changed(&cues, &KeyboardCues::changed);
    QVERIFY(!cues.showAccessKeys());

    press(&target, Qt::Key_Alt);
    QVERIFY(cues.showAccessKeys());
    QCOMPARE(changed.count(), 1);
    press(&target, Qt::Key_F);              // Alt+F opening a menu keeps them
    QVERIFY(cues.showAccessKeys());
    press(&target, Qt::Key_Escape);
    QVERIFY(!cues.showAccessKeys());

    press(&target, Qt::Key_Alt);
    QMouseEvent click(QEvent::MouseButtonPress, QPointF(1, 1), QPointF(1, 1), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &click);
    QVERIFY(!cues.showAccessKeys());

    press(&target, Qt::Key_Alt);
    QEvent away(QEvent::ApplicationDeactivate);
    QCoreApplication::sendEvent(qApp, &away);
    QVERIFY(!cues.showAccessKeys());

    press(&target, Qt::Key_Alt);
    cues.reset();                           // a menu command ran
    QVERIFY(!cues.showAccessKeys());
    QCOMPARE(changed.count(), 8);
  }

  void escTakenByAShortcutEndsThemToo() {
    // the layout's Esc shortcut takes the key: it arrives only as the
    // ShortcutOverride sent ahead of it, never as a key press
    if (KeyboardCues::alwaysShown())
      QSKIP("this system underlines access keys always");
    KeyboardCues cues;
    QObject target;
    press(&target, Qt::Key_Alt);
    QVERIFY(cues.showAccessKeys());
    QKeyEvent overrideEsc(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &overrideEsc);
    QVERIFY(!cues.showAccessKeys());
  }

  void otherKeysLeaveThemAlone() {
    if (KeyboardCues::alwaysShown())
      QSKIP("this system underlines access keys always");
    KeyboardCues cues;
    QObject target;
    press(&target, Qt::Key_A);
    press(&target, Qt::Key_Escape);
    QVERIFY(!cues.showAccessKeys());
  }


  void anAltTapArmsTheMenusAndALetterOpensOne() {
    // Windows: Alt pressed and released alone arms the menu bar; a menu's
    // access key then opens that menu, and no shortcut sees the letter
    KeyboardCues cues;
    cues.setMenuKeys(QStringLiteral("FEVXH"));
    QObject target;
    QSignalSpy opened(&cues, &KeyboardCues::menuKeyPressed);

    tapAlt(&target);
    QVERIFY(cues.menuArmed());
    QVERIFY(cues.showAccessKeys());
    // the letter claims its ShortcutOverride (so the P / O shortcuts never
    // fire) and then its press
    QVERIFY(send(&target, QEvent::ShortcutOverride, Qt::Key_X, Qt::NoModifier));
    QVERIFY(send(&target, QEvent::KeyPress, Qt::Key_X, Qt::NoModifier));
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.at(0).at(0).toInt(), 3);      // Export
    QVERIFY(!cues.menuArmed());

    // a letter that is no menu's is swallowed while armed
    tapAlt(&target);
    QVERIFY(send(&target, QEvent::ShortcutOverride, Qt::Key_P, Qt::NoModifier));
    QCOMPARE(opened.count(), 1);
    QVERIFY(cues.menuArmed());
    // a second tap disarms; so does Esc, which the layout then never sees
    tapAlt(&target);
    QVERIFY(!cues.menuArmed());
    QVERIFY(KeyboardCues::alwaysShown() || !cues.showAccessKeys());
    tapAlt(&target);
    QVERIFY(send(&target, QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier));
    QVERIFY(!cues.menuArmed());
    // with the bar armed, another key ends it and goes on as usual
    tapAlt(&target);
    send(&target, QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QVERIFY(!cues.menuArmed());
  }

  void altWithAKeyOrAClickIsNoTap() {
    // Alt held for the Voxel editor's quick tool (Alt+click) or Alt+Up/Down
    // in the shapes list arms nothing
    KeyboardCues cues;
    cues.setMenuKeys(QStringLiteral("FEVXH"));
    QObject target;
    QSignalSpy opened(&cues, &KeyboardCues::menuKeyPressed);

    press(&target, Qt::Key_Alt);
    QMouseEvent click(QEvent::MouseButtonPress, QPointF(1, 1), QPointF(1, 1), Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
    QCoreApplication::sendEvent(&target, &click);
    release(&target, Qt::Key_Alt);
    QVERIFY(!cues.menuArmed());

    press(&target, Qt::Key_Alt);
    send(&target, QEvent::KeyPress, Qt::Key_Up, Qt::AltModifier);
    release(&target, Qt::Key_Alt);
    QVERIFY(!cues.menuArmed());
    QCOMPARE(opened.count(), 0);

    // Alt+letter that no shortcut took opens that menu (the hidden bar's)
    press(&target, Qt::Key_Alt);
    QVERIFY(send(&target, QEvent::KeyPress, Qt::Key_F, Qt::AltModifier));
    release(&target, Qt::Key_Alt);
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.at(0).at(0).toInt(), 0);
    QVERIFY(!cues.menuArmed());
  }

  void aDialogKeepsAltFromTheMenus() {
    // while a dialog is up the menus neither arm nor open, and the letters
    // typed into the dialog stay its own
    KeyboardCues cues;
    cues.setMenuKeys(QStringLiteral("FEVXH"));
    bool dialogUp = true;
    cues.setBlockedBy([&dialogUp] { return dialogUp; });
    QObject target;
    QSignalSpy opened(&cues, &KeyboardCues::menuKeyPressed);

    tapAlt(&target);
    QVERIFY(!cues.menuArmed());
    QVERIFY(!send(&target, QEvent::ShortcutOverride, Qt::Key_F, Qt::NoModifier));   // not claimed
    send(&target, QEvent::KeyPress, Qt::Key_F, Qt::AltModifier);
    QCOMPARE(opened.count(), 0);

    dialogUp = false;
    tapAlt(&target);
    QVERIFY(cues.menuArmed());
  }

  void withoutAccessKeysAltReachesNoMenus() {
    // macOS: the labels carry no access keys
    KeyboardCues cues;
    QObject target;
    QSignalSpy opened(&cues, &KeyboardCues::menuKeyPressed);
    tapAlt(&target);
    QVERIFY(!cues.menuArmed());
    send(&target, QEvent::KeyPress, Qt::Key_F, Qt::AltModifier);
    QCOMPARE(opened.count(), 0);
  }

  void theAccessKeyIsUnderlinedOnlyWhenAsked() {
    QCOMPARE(KeyboardCues::accessKeyText(QStringLiteral("E&xport"), false), QStringLiteral("Export"));
    QCOMPARE(KeyboardCues::accessKeyText(QStringLiteral("E&xport"), true), QStringLiteral("E<u>x</u>port"));
    QCOMPARE(KeyboardCues::accessKeyText(QStringLiteral("Fish && &Chips"), true), QStringLiteral("Fish & <u>C</u>hips"));
    QCOMPARE(KeyboardCues::accessKeyText(QStringLiteral("Plain"), true), QStringLiteral("Plain"));
  }
  void onlyWindowsCanAskForThemAlways() {
#ifndef Q_OS_WIN
    QVERIFY(!KeyboardCues::alwaysShown());
#endif
    KeyboardCues cues;
    QCOMPARE(cues.showAccessKeys(), KeyboardCues::alwaysShown());
  }
  /* Alt with a menu's key opens the rail's menu and that submenu at once:
   * the submenu waits for the menu's window to be exposed (Qt 6.12 would
   * otherwise leave a filter on that window that opens the submenu again
   * once the menu has closed), and is opened only once */
  void aSubmenuWaitsForItsMenusWindowOnce() {
    QJSEngine js;
    js.globalObject().setProperty(QStringLiteral("calls"), 0);
    const QJSValue callback = js.evaluate(QStringLiteral("(function () { calls++ })"));
    auto calls = [&js] { return js.globalObject().property(QStringLiteral("calls")).toInt(); };
    PopupWindowStyle style;
    QQuickWindow window;
    window.resize(100, 100);
    QQuickItem item;
    item.setParentItem(window.contentItem());

    style.whenExposed(&item, callback);
    QCOMPARE(calls(), 0);                 // not shown yet
    window.show();
    QTRY_COMPARE(calls(), 1);
    window.hide();                        // a later expose calls nothing
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(20);
    QCOMPARE(calls(), 1);

    style.whenExposed(&item, callback);   // exposed already: at once
    QCOMPARE(calls(), 2);
    style.whenExposed(nullptr, callback); // nothing to wait for: at once
    QCOMPARE(calls(), 3);
  }
};


// ---------------------------------------------------------------------------

/* a platform plugin's message dialog, as cocoa's: exec() clicks one of its
 * buttons, or leaves it as closing the alert does */
class FakeAlert : public QPlatformMessageDialogHelper {

public:

  bool shows = true;
  QString press;                              // the button's text; "" none
  Qt::WindowModality modality = Qt::NonModal;

  bool show(Qt::WindowFlags, Qt::WindowModality m, QWindow *) override { modality = m; return shows; }
  void hide(void) override {}
  void exec(void) override {
    if (press == QLatin1String("Cancel"))
      emit clicked(Cancel, RejectRole);
    else if (press == QLatin1String("OK"))
      emit clicked(Ok, AcceptRole);
    else if (press.isEmpty())
      emit reject();
    for (const auto & b : options()->customButtons())
      if (b.label == press)
        emit clicked(StandardButton(b.id), b.role);
  }
};

/* The system's dialog for unsaved changes and drops (NativeDialogs):
 * offscreen, as here, the shell's own; on Windows the task dialog, its buttons
 * clicked as a person would, once it is up; what macOS's alert is asked and
 * answers, with a stand-in for it */
class TestNativeDialogs : public QObject {
  Q_OBJECT

private slots:

  void offscreenKeepsTheShellsDialog() {
    NativeDialogs d;
    QVERIFY(!d.available());
    QSignalSpy answered(&d, &NativeDialogs::answered), failed(&d, &NativeDialogs::failed);
    d.ask(nullptr, QStringLiteral("text"), QStringLiteral("question"), QStringLiteral("yes"), QString(), false);   // asks nothing
    QVERIFY(!d.asking());
    QTest::qWait(20);
    QCOMPARE(answered.count() + failed.count(), 0);
  }

  void macosAsksWithItsAlert_data() {
    using D = NativeDialogs;
    QTest::addColumn<QString>("accept");
    QTest::addColumn<QString>("other");
    QTest::addColumn<bool>("otherLoses");
    QTest::addColumn<QString>("press");
    QTest::addColumn<int>("choice");
    const QString save = QStringLiteral("&Save"), dont = QStringLiteral("Do&n't Save");
    const QString here = QStringLiteral("&Open here"), window = QStringLiteral("Open in &new window");
    const QString cancel = QStringLiteral("Cancel"), none;
    QTest::newRow("save") << save << dont << true << save << int(D::Accept);
    QTest::newRow("don't save") << save << dont << true << dont << int(D::Other);
    QTest::newRow("cancel") << save << dont << true << cancel << int(D::Cancel);
    QTest::newRow("closed") << save << dont << true << none << int(D::Cancel);
    QTest::newRow("open here") << here << window << false << here << int(D::Accept);
    QTest::newRow("a new window") << here << window << false << window << int(D::Other);
    QTest::newRow("only a new window") << window << none << false << window << int(D::Accept);
    QTest::newRow("a notice's OK") << none << none << false << QStringLiteral("OK") << int(D::Accept);
  }
  void macosAsksWithItsAlert() {
    QFETCH(QString, accept);
    QFETCH(QString, other);
    QFETCH(bool, otherLoses);
    QFETCH(QString, press);
    QFETCH(int, choice);
    using Helper = QPlatformDialogHelper;
    FakeAlert alert;
    alert.press = press;
    const auto ask = [&] {
      return NativeDialogs::askWith(alert, nullptr, QStringLiteral("BurrTools"), QStringLiteral("text"),
                                    QStringLiteral("more"), accept, other, otherLoses);
    };
    const std::optional<NativeDialogs::Choice> got = ask();
    QVERIFY(got.has_value());
    QCOMPARE(int(*got), choice);
    // no sheet: Qt has none for macOS 26
    QCOMPARE(alert.modality, Qt::ApplicationModal);
    const auto & o = alert.options();
    QCOMPARE(o->text(), QStringLiteral("text"));
    QCOMPARE(o->informativeText(), QStringLiteral("more"));
    const auto buttons = o->customButtons();
    QCOMPARE(int(buttons.size()), int(!accept.isEmpty()) + int(!other.isEmpty()));
    if (buttons.isEmpty()) {
      QCOMPARE(o->standardButtons(), Helper::StandardButtons(Helper::Ok));
    } else {
      QCOMPARE(o->standardButtons(), Helper::StandardButtons(Helper::Cancel));
      QCOMPARE(buttons.first().label, accept);
      QCOMPARE(buttons.first().role, Helper::AcceptRole);
    }
    if (buttons.size() == 2) {
      QCOMPARE(buttons.last().label, other);
      QCOMPARE(buttons.last().role, otherLoses ? Helper::DestructiveRole : Helper::AcceptRole);
    }
    // it cannot be shown: no answer, and the shell asks with its own
    alert.shows = false;
    QVERIFY(!ask().has_value());
  }

  void windowsAsksWithItsTaskDialog_data() {
    QTest::addColumn<QString>("accept");
    QTest::addColumn<QString>("other");
    QTest::addColumn<int>("button");
    QTest::addColumn<int>("choice");
    // nativedialogs.cpp's ids for the two buttons; the system's Cancel and OK
    const QString save = QStringLiteral("&Save"), dont = QStringLiteral("Do&n't Save");
    QTest::newRow("accept") << save << dont << 100 << int(NativeDialogs::Accept);
    QTest::newRow("other") << save << dont << 101 << int(NativeDialogs::Other);
    QTest::newRow("cancel") << save << dont << 2 << int(NativeDialogs::Cancel);
    QTest::newRow("one answer") << save << QString() << 100 << int(NativeDialogs::Accept);
    QTest::newRow("a notice's OK") << QString() << QString() << 1 << int(NativeDialogs::Accept);
  }
  void windowsAsksWithItsTaskDialog() {
#ifndef Q_OS_WIN
    QVERIFY(!NativeDialogs::systemHasIt());
    QSKIP("the task dialog is Windows'");
#else
    QFETCH(QString, accept);
    QFETCH(QString, other);
    QFETCH(int, button);
    QFETCH(int, choice);
    QVERIFY2(NativeDialogs::systemHasIt(), "common controls 6, named by test_qtgui's manifest");
    const QString title = QStringLiteral("BurrTools test %1").arg(QString::fromLatin1(QTest::currentDataTag()));
    // the dialog runs its own loop, which runs Qt's timers: find it, click
    struct Find { std::wstring title; HWND hwnd = nullptr; } find{ title.toStdWString() };
    int tries = 0;
    QTimer click;
    click.setInterval(20);
    connect(&click, &QTimer::timeout, this, [&] {
      if (++tries > 250)                // 5 s: it never came up
        click.stop();
      EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM p) -> BOOL {
        auto * f = reinterpret_cast<Find *>(p);
        wchar_t text[64] = {};
        GetWindowTextW(w, text, int(std::size(text)));
        if (f->title == text) {
          f->hwnd = w;
          return FALSE;
        }
        return TRUE;
      }, reinterpret_cast<LPARAM>(&find));
      if (find.hwnd) {
        click.stop();
        PostMessageW(find.hwnd, TDM_CLICK_BUTTON, WPARAM(button), 0);
      }
    });
    click.start();
    const std::optional<NativeDialogs::Choice> got =
      NativeDialogs::systemAsk(nullptr, title, QStringLiteral("The puzzle has unsaved changes."),
                               QStringLiteral("Save before you quit?"), accept, other, true);
    QVERIFY2(find.hwnd, "the dialog came up");
    QVERIFY(got.has_value());
    QCOMPARE(int(*got), choice);
#endif
  }
};


// ---------------------------------------------------------------------------

/* Help > Check for updates and the launch check, up to the network: what
 * needs no request is checked here, and no test asks GitHub anything. */
class TestUpdates : public QObject {
  Q_OBJECT

  static void installed(const char * version) {
    qputenv("BURRTOOLS_UPDATE_VERSION_OVERRIDE", version);
  }

  /* GitHub's answers, canned: a release, a failure */
  static HttpResult release(const char * tag, const char * notes = "Bug fixes") {
    HttpResult r;
    r.kind = HttpResult::Kind::Ok;
    r.status = 200;
    r.body = std::string("{\"tag_name\":\"") + tag + "\",\"html_url\":"
             "\"https://github.com/burr-tools/burr-tools/releases/tag/" + tag + "\","
             "\"name\":\"BurrTools " + (tag + 1) + "\",\"draft\":false,\"prerelease\":false,"
             "\"body\":\"" + notes + "\"}";
    return r;
  }
  static HttpResult failed(HttpResult::Kind kind, long status = 0, const char * error = "") {
    HttpResult r;
    r.kind = kind;
    r.status = status;
    r.error = error;
    return r;
  }
  /* the controller answered with r: the check started, and finished */
  static void answer(UpdateController * u, HttpResult r, bool manual = true) {
    u->setFetch([r] { return r; });
    manual ? u->checkNow() : u->checkAtLaunch();
    QVERIFY(u->checking());
    QTRY_VERIFY(!u->checking());
  }

private slots:

  void cleanup() {
    qunsetenv("BURRTOOLS_UPDATE_VERSION_OVERRIDE");
  }

  void theCommandIsInTheHelpMenu() {
    Fixture f;
    f.make();
    QStringList keys;
    for (const QVariant & it : f.app->commands()->menuItems(QStringLiteral("help")))
      keys << it.toMap().value(QStringLiteral("key")).toString();
    QVERIFY2(keys.contains(QStringLiteral("help.checkForUpdates")), qPrintable(keys.join(u' ')));
    QVERIFY(keys.indexOf(QStringLiteral("help.checkForUpdates")) < keys.indexOf(QStringLiteral("about")));
  }

  void anUncomparableBuildIsOfferedTheReleasesPage() {
    // legacy: "can't be compared ... open the releases page?" -- no request
    installed("not-a-version");
    Fixture f;
    f.make();
    UpdateController * u = f.app->updates();
    QSignalSpy offer(u, &UpdateController::offer);
    u->checkNow();
    QCOMPARE(offer.count(), 1);
    QCOMPARE(offer.at(0).at(2).toString(), QStringLiteral("https://github.com/burr-tools/burr-tools/releases"));
    QVERIFY(!offer.at(0).at(3).toBool());           // nothing to skip
    QVERIFY(!u->checking());
  }

  void theLaunchCheckWaitsForItsSettingAndItsDay() {
    installed("0.7.1");
    Fixture f;
    f.make();
    SettingsController * s = f.app->settings();
    UpdateController * u = f.app->updates();
    QVERIFY(s->checkForUpdates());                  // on by default, as legacy
    s->setUpdateLastCheck(std::time(nullptr) - 60); // asked a minute ago
    u->checkAtLaunch();
    QVERIFY(!u->checking());
    s->setUpdateLastCheck(std::time(nullptr) - 2 * 86400);
    s->setCheckForUpdates(false);                   // a day ago, but switched off
    u->checkAtLaunch();
    QVERIFY(!u->checking());
    s->setCheckForUpdates(true);
    installed("0.7.1-42-gabc123");                  // a development build never asks by itself
    u->checkAtLaunch();
    QVERIFY(!u->checking());
  }

  void aManualCheckSaysWhatItFound() {
    // legacy's messages: up to date, each failure said, a newer release offered
    installed("0.7.1");
    Fixture f;
    f.make();
    UpdateController * u = f.app->updates();
    SettingsController * s = f.app->settings();
    QSignalSpy message(u, &UpdateController::message);
    QSignalSpy offer(u, &UpdateController::offer);
    auto said = [&] { return message.isEmpty() ? QString() : message.last().at(1).toString(); };

    answer(u, release("v0.7.1"));
    QCOMPARE(message.count(), 1);
    QVERIFY2(said().contains(QStringLiteral("latest version")) && said().contains(QStringLiteral("0.7.1")), qPrintable(said()));
    QVERIFY(s->updateLastCheck() > 0);                // a good answer is noted

    answer(u, failed(HttpResult::Kind::Transport, 0, "timed out"));
    QCOMPARE(said(), QStringLiteral("Couldn't reach GitHub: timed out"));
    answer(u, failed(HttpResult::Kind::Status, 429));
    QVERIFY2(said().contains(QStringLiteral("rate limited")), qPrintable(said()));
    answer(u, failed(HttpResult::Kind::Status, 500));
    QCOMPARE(said(), QStringLiteral("GitHub returned HTTP 500."));
    answer(u, failed(HttpResult::Kind::TooLarge));
    QCOMPARE(said(), QStringLiteral("Unexpected response from GitHub."));
    HttpResult garbage = release("v0.8.1");
    garbage.body = "not json";
    answer(u, garbage);
    QVERIFY2(said().startsWith(QStringLiteral("Unexpected response from GitHub:")), qPrintable(said()));
    QCOMPARE(offer.count(), 0);

    // a newer release: its heading, notes and page; a manual check offers no Skip
    answer(u, release("v0.8.1", "Faster solver"));
    QCOMPARE(offer.count(), 1);
    QVERIFY(offer.at(0).at(0).toString().contains(QStringLiteral("0.8.1 is available. You have 0.7.1")));
    QCOMPARE(offer.at(0).at(1).toString(), QStringLiteral("Faster solver"));
    QCOMPARE(offer.at(0).at(2).toString(), QStringLiteral("https://github.com/burr-tools/burr-tools/releases/tag/v0.8.1"));
    QVERIFY(!offer.at(0).at(3).toBool());
    QCOMPARE(message.count(), 6);                      // and nothing said besides
  }

  void aSkippedReleaseIsOfferedAtLaunchNoMore() {
    // the launch check offers Skip; a skipped release stays quiet at launch,
    // a later one is offered, and Help > Check for updates still shows it
    installed("0.7.1");
    Fixture f;
    f.make();
    UpdateController * u = f.app->updates();
    SettingsController * s = f.app->settings();
    QSignalSpy message(u, &UpdateController::message);
    QSignalSpy offer(u, &UpdateController::offer);
    auto dayOld = [&] { s->setUpdateLastCheck(std::time(nullptr) - 2 * 86400); };

    dayOld();
    answer(u, release("v0.8.1"), false);
    QCOMPARE(offer.count(), 1);
    QVERIFY(offer.at(0).at(3).toBool());              // Skip offered
    u->skipOffered();
    QVERIFY(s->updateSkippedVersion() > 0);

    dayOld();
    answer(u, release("v0.8.1"), false);
    QCOMPARE(offer.count(), 1);                       // skipped: quiet
    dayOld();
    answer(u, release("v0.8.2"), false);
    QCOMPARE(offer.count(), 2);                       // a newer one is not
    answer(u, release("v0.8.1"));
    QCOMPARE(offer.count(), 3);                       // asked for: shown

    // a launch check that fails says nothing
    dayOld();
    answer(u, failed(HttpResult::Kind::Transport, 0, "offline"), false);
    QCOMPARE(message.count(), 0);
  }

  void onlyGitHubReleasePagesAreOpened() {
    // the URL comes from the network: only BurrTools' release pages open
    Fixture f;
    f.make();
    UrlCatcher links;
    for (const char * scheme : { "https", "http", "file" })
      QDesktopServices::setUrlHandler(QString::fromLatin1(scheme), &links, "open");
    auto restore = qScopeGuard([] {
      for (const char * scheme : { "https", "http", "file" })
        QDesktopServices::unsetUrlHandler(QString::fromLatin1(scheme));
    });
    f.app->updates()->openPage(QStringLiteral("file:///etc/passwd"));
    f.app->updates()->openPage(QStringLiteral("https://example.com/burr-tools/burr-tools/"));
    QVERIFY(links.urls.isEmpty());
    f.app->updates()->openPage(QStringLiteral("https://github.com/burr-tools/burr-tools/releases/tag/v0.8.1"));
    QCOMPARE(links.urls.size(), 1);
  }
};
// ---------------------------------------------------------------------------

class TestShapesAndStatus : public QObject {
  Q_OBJECT

private slots:

  void shapesListFollowsTheDocument() {
    Fixture f;
    f.make();
    ShapesModel * m = f.app->shapes();
    QCOMPARE(m->count(), 0);
    QCOMPARE(m->selected(), -1);

    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    const int n = int(f.app->document()->session().puzzle().getNumberOfShapes());
    QCOMPARE(m->count(), n);
    QCOMPARE(m->selected(), 0);
    QCOMPARE(m->data(m->index(1), ShapesModel::IdTextRole).toString(), QStringLiteral("S2"));
    f.app->settings()->setShapeColours(QStringLiteral("legacy"));
    QCOMPARE(m->data(m->index(0), ShapesModel::ColorRole).value<QColor>(), QColor(0, 0, 255));

    m->select(n + 10);
    QCOMPARE(m->selected(), n - 1);
    m->select(-5);
    QCOMPARE(m->selected(), -1);
  }

  void theChipColoursFollowTheThemesBackground() {
    // the piece colours come in a light-background and a dark-background
    // set; switching the theme swaps them and tells the list, so the chips
    // repaint (the viewport rebuilds its mesh the same way, TestRender)
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    Theme * t = Theme::instance();
    t->setMode(QStringLiteral("light"));
    auto restore = qScopeGuard([t] { t->setMode(QStringLiteral("light")); });
    QVERIFY(!btui::pieceColorsForDarkBackground());
    const QColor light = m->data(m->index(0), ShapesModel::ColorRole).value<QColor>();

    QSignalSpy told(m, &ShapesModel::dataChanged);
    t->setMode(QStringLiteral("dark"));
    QVERIFY(btui::pieceColorsForDarkBackground());
    QVERIFY(told.count() >= 1);
    const QColor dark = m->data(m->index(0), ShapesModel::ColorRole).value<QColor>();
    QVERIFY(dark != light);
    QCOMPARE(dark, ShapesModel::chipColor(0));
    QVERIFY(dark.lightnessF() > light.lightnessF());   // the same hue, lighter, for the dark canvas

    t->setMode(QStringLiteral("light"));
    QCOMPARE(m->data(m->index(0), ShapesModel::ColorRole).value<QColor>(), light);
  }

  void aNewEmptyDocumentClearsTheSelectionForTheViews() {
    // File > New gives a puzzle with no shapes: the selection goes to none,
    // and the views (QML binds to selected) are told so -- they kept
    // highlighting the old row when the reset skipped the notification
    Fixture f;
    f.make();
    ShapesModel * m = f.app->shapes();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    m->select(2);
    QCOMPARE(m->selected(), 2);
    QSignalSpy changed(m, &ShapesModel::selectedChanged);
    f.app->document()->newDocument(0);
    QCOMPARE(m->count(), 0);
    QCOMPARE(m->selected(), -1);
    QCOMPARE(changed.count(), 1);
  }

  void anEditKeepsTheRowsAndBuildsTheSceneOnce() {
    // an edit used to reset the whole list (every delegate made again) and
    // build the 3D view's mesh two or three times over; now the rows stay,
    // new ones come at the end, and the mesh is built once per change
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle")));
    QCoreApplication::processEvents();
    ShapesModel * m = f.app->shapes();
    ViewportController * v = f.app->viewport();
    const int shapes = m->count();
    const quint64 rev = v->frame(1).meshRevision;
    QSignalSpy reset(m, &QAbstractItemModel::modelReset);
    QSignalSpy inserted(m, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(m, &QAbstractItemModel::rowsRemoved);
    QSignalSpy counted(m, &ShapesModel::countChanged);

    const int added = f.app->tools()->importAssemblies({ { "destination", "new" } });
    QVERIFY(added > 0);
    QCoreApplication::processEvents();
    QCOMPARE(reset.count(), 0);
    QCOMPARE(inserted.count(), 1);
    QCOMPARE(inserted.first().at(1).toInt(), shapes);
    QCOMPARE(inserted.first().at(2).toInt(), shapes + added - 1);
    QCOMPARE(counted.count(), 1);
    QCOMPARE(v->frame(1).meshRevision, rev + 1);

    f.app->document()->undo();
    QCoreApplication::processEvents();
    QCOMPARE(reset.count(), 0);
    QCOMPARE(removed.count(), 1);
    QCOMPARE(m->count(), shapes);
    QCOMPARE(v->frame(1).meshRevision, rev + 2);

    // the voxel counts, kept per row, still follow the puzzle
    const voxel_c * s = f.app->document()->session().puzzle().getShape(0);
    QCOMPARE(m->data(m->index(0), ShapesModel::FixedRole).toInt(), int(s->countState(voxel_c::VX_FILLED)));
    QCOMPARE(m->data(m->index(0), ShapesModel::VariableRole).toInt(), int(s->countState(voxel_c::VX_VARIABLE)));
  }

  void theListsActionsAreUndoStepsThatSelectAndRenumber() {
    // C01: each action one undo step, the selection on the shape it leaves,
    // and the status bar told when shapes were renumbered
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    StatusController * status = f.app->status();
    const puzzle_c & p = d->session().puzzle();
    const int n = m->count();
    QVERIFY(n >= 3);
    auto label = [&](int row) { return m->data(m->index(row), ShapesModel::LabelRole).toString(); };

    // New: as big as the selected shape, appended and selected
    m->select(1);
    m->addShape();
    QCOMPARE(m->count(), n + 1);
    QCOMPARE(m->selected(), n);
    QCOMPARE(p.getShape(unsigned(n))->getX(), p.getShape(1)->getX());
    QVERIFY(d->canUndo());
    d->undo();
    QCOMPARE(m->count(), n);

    // Duplicate: appended, a copy, selected
    m->renameShape(1, QStringLiteral("Arm"));
    QCOMPARE(label(1), QStringLiteral("Arm"));
    m->duplicateShape(1);
    QCOMPARE(m->count(), n + 1);
    QCOMPARE(m->selected(), n);
    QCOMPARE(label(n), QStringLiteral("Arm"));

    // weight: steps, stops at 0
    const int w = m->data(m->index(n), ShapesModel::WeightRole).toInt();
    m->changeWeight(n, +1);
    QCOMPARE(m->data(m->index(n), ShapesModel::WeightRole).toInt(), w + 1);
    m->changeWeight(n, -1000);
    QCOMPARE(m->data(m->index(n), ShapesModel::WeightRole).toInt(), 0);
    QSignalSpy edited(d, &DocumentController::puzzleEdited);
    m->changeWeight(n, -1);
    QCOMPARE(edited.count(), 0);                        // nothing changed, no undo step

    // a move renumbers; the selection follows the shape
    m->moveShape(n, 0);
    QCOMPARE(m->selected(), 0);
    QCOMPARE(label(0), QStringLiteral("Arm"));
    QCOMPARE(label(2), QStringLiteral("Arm"));
    QCOMPARE(status->text(), QStringLiteral("Order changed — shapes renumbered S1…S%1").arg(n + 1));

    // a delete renumbers the later ones and selects the one now in its place
    m->deleteShape(0);
    QCOMPARE(m->count(), n);
    QCOMPARE(m->selected(), 0);
    QCOMPARE(label(1), QStringLiteral("Arm"));
    QCOMPARE(status->text(), QStringLiteral("Shape S1 deleted — later shapes renumbered S1…S%1").arg(n));
    // the last one renumbers nothing; deleted while selected, its neighbour is
    m->select(n - 1);
    m->deleteShape(n - 1);
    QCOMPARE(m->selected(), n - 2);
    QCOMPARE(status->text(), QStringLiteral("Shape S%1 deleted").arg(n));

    // rows that are no shape do nothing
    edited.clear();
    for (int row : { -1, m->count() }) {
      m->duplicateShape(row);
      m->deleteShape(row);
      m->renameShape(row, QStringLiteral("x"));
      m->moveShape(row, 0);
      m->changeWeight(row, 1);
    }
    QCOMPARE(edited.count(), 0);

    // undo walks it all back, one step each
    while (d->canUndo())
      d->undo();
    QCOMPARE(m->count(), n);
    QVERIFY(label(1) != QStringLiteral("Arm"));
  }

  void deletingAnotherRowKeepsTheSelectionOnItsShape() {
    // a row's own trash button deletes a row that is not selected: the
    // selected shape stays selected (a row up when it came after), with one
    // selectedChanged for the end state
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    const puzzle_c & p = f.app->document()->session().puzzle();
    m->select(4);
    const voxel_c * selected = p.getShape(4);
    QSignalSpy changed(m, &ShapesModel::selectedChanged);
    m->deleteShape(1);
    QCOMPARE(m->selected(), 3);
    QCOMPARE(p.getShape(3), selected);
    QCOMPARE(changed.count(), 1);

    changed.clear();
    m->deleteShape(m->count() - 1);                   // after it: it stays
    QCOMPARE(m->selected(), 3);
    QCOMPARE(changed.count(), 0);
  }

  void renameAndWeightUpdateTheirRowAlone() {
    // one row, its label roles: no other delegate re-reads, no voxel recount
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    QSignalSpy data(m, &QAbstractItemModel::dataChanged);
    m->renameShape(2, QStringLiteral("Arm"));
    QCOMPARE(data.count(), 1);
    QCOMPARE(data.first().at(0).toModelIndex().row(), 2);
    QCOMPARE(data.first().at(1).toModelIndex().row(), 2);
    const QList<int> labelRoles{ ShapesModel::LabelRole, ShapesModel::WeightRole };
    QCOMPARE(data.first().at(2).value<QList<int>>(), labelRoles);
    data.clear();
    m->changeWeight(2, +1);
    QCOMPARE(data.count(), 1);
    QCOMPARE(data.first().at(2).value<QList<int>>(), labelRoles);
    // and undo, which may change anything, refreshes them all
    data.clear();
    f.app->document()->undo();
    QCOMPARE(data.count(), 1);
    QCOMPARE(data.first().at(0).toModelIndex().row(), 0);
  }

  void shapeActionsRedo() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    const int n = m->count();
    auto label = [&](int row) { return m->data(m->index(row), ShapesModel::LabelRole).toString(); };
    const QString first = label(0);
    m->moveShape(0, 2);
    m->duplicateShape(2);
    m->deleteShape(1);
    const int afterAll = m->count();
    while (d->canUndo())
      d->undo();
    QCOMPARE(m->count(), n);
    QCOMPARE(label(0), first);
    d->redo();
    QCOMPARE(label(2), first);
    d->redo();
    QCOMPARE(m->count(), n + 1);
    QCOMPARE(label(n), first);
    d->redo();
    QCOMPARE(m->count(), afterAll);
    QVERIFY(!d->canRedo());
  }

  void deleteKeepsOneShape() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    ShapesModel * m = f.app->shapes();
    QVERIFY(!m->canDelete());
    m->addShape();
    QCOMPARE(m->count(), 1);
    QVERIFY(!m->canDelete());
    m->requestDelete(0);
    m->deleteShape(0);
    QCOMPARE(m->count(), 1);
    QSignalSpy can(m, &ShapesModel::countChanged);
    m->addShape();
    QVERIFY(m->canDelete());
    QCOMPARE(can.count(), 1);
    QVERIFY(d->canUndo());
  }

  void deleteAsksFirstOnlyWhenSolutionsWouldBeLost() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    const puzzle_c & p = d->session().puzzle();
    int used = -1;
    for (int s = 0; s < m->count() && used < 0; s++)
      if (btui::deleteLosesSolutions(p, s))
        used = s;
    QVERIFY(used >= 0);
    const int n = m->count();

    QSignalSpy ask(d, &DocumentController::solutionsWarningRequested);
    m->requestDelete(used);
    QCOMPARE(ask.count(), 1);
    QCOMPARE(m->count(), n);                            // nothing yet: QML warns
    d->resolveSolutionsWarning(true);                   // the answer
    QCOMPARE(m->count(), n - 1);

    // a shape no problem uses goes at once
    m->addShape();
    ask.clear();
    m->requestDelete(m->count() - 1);
    QCOMPARE(ask.count(), 0);
    QCOMPARE(m->count(), n - 1);
  }

  void theListsKeysWorkOnlyInTheirScope() {
    Fixture f;
    f.make();
    CommandController * c = f.app->commands();
    const QString list = QStringLiteral("shapesList");
#ifdef Q_OS_MACOS
    QCOMPARE(c->keyInScope(list, Qt::Key_Backspace, 0), QStringLiteral("shapes.delete"));
#endif
    QCOMPARE(c->keyInScope(list, Qt::Key_Delete, 0), QStringLiteral("shapes.delete"));
    QCOMPARE(c->keyInScope(list, Qt::Key_Return, 0), QStringLiteral("shapes.rename"));
    QCOMPARE(c->keyInScope(list, Qt::Key_Enter, Qt::KeypadModifier), QStringLiteral("shapes.rename"));
    QCOMPARE(c->keyInScope(list, Qt::Key_D, Qt::ControlModifier), QStringLiteral("shapes.duplicate"));
    QCOMPARE(c->keyInScope(list, Qt::Key_Up, Qt::AltModifier), QStringLiteral("shapes.moveEarlier"));
    QCOMPARE(c->keyInScope(list, Qt::Key_Down, Qt::AltModifier | Qt::KeypadModifier), QStringLiteral("shapes.moveLater"));
    // F2 is Save, the window's; plain arrows are the list's own navigation
    QVERIFY(c->keyInScope(list, Qt::Key_F2, 0).isEmpty());
    QVERIFY(c->keyInScope(list, Qt::Key_Up, 0).isEmpty());
    QVERIFY(c->keyInScope(QStringLiteral("elsewhere"), Qt::Key_Delete, 0).isEmpty());

    // and none of them is bound window-wide
    for (const QVariant & v : c->shortcuts())
      QVERIFY(!v.toMap().value(QStringLiteral("key")).toString().startsWith(QLatin1String("shapes.")));

    // they act on the selected shape, in Entities only
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ShapesModel * m = f.app->shapes();
    m->select(0);
    QVERIFY(!c->isEnabled(QStringLiteral("shapes.moveEarlier")));
    QVERIFY(c->isEnabled(QStringLiteral("shapes.moveLater")));
    c->trigger(QStringLiteral("shapes.moveLater"));
    QCOMPARE(m->selected(), 1);
    QSignalSpy rename(m, &ShapesModel::renameRequested);
    c->trigger(QStringLiteral("shapes.rename"));
    QCOMPARE(rename.count(), 1);
    QCOMPARE(rename.first().at(0).toInt(), 1);
    f.app->layout()->setWorkspace(LayoutController::Puzzle);
    for (const char * key : { "shapes.rename", "shapes.duplicate", "shapes.delete", "shapes.moveEarlier", "shapes.moveLater" })
      QVERIFY2(!c->isEnabled(QString::fromLatin1(key)), key);
  }

  void theColourListFollowsTheDocument() {
    // C09: Default first, always; a new document starts drawing with it
    Fixture f;
    f.make();
    ColoursModel * c = f.app->colours();
    QCOMPARE(c->count(), 1);
    QCOMPARE(c->drawColour(), 0);
    QCOMPARE(c->drawName(), QStringLiteral("Default"));
    QVERIFY(!c->drawRgb().isValid());                 // the shape's colour
    QVERIFY(c->canAdd());
    QCOMPARE(c->data(c->index(0), ColoursModel::IsDefaultRole).toBool(), true);
    c->select(5);
    QCOMPARE(c->drawColour(), 0);                     // clamped
  }

  void addIsQuickAndEditGoesThroughTheChooserAsUndoSteps() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    ColoursModel * c = f.app->colours();
    QSignalSpy chooser(c, &ColoursModel::chooserRequested);

    // Add: the first preset at once, no chooser, and drawn with
    c->addColour();
    QCOMPARE(chooser.count(), 0);
    QCOMPARE(c->count(), 2);
    QCOMPARE(c->drawColour(), 1);
    QCOMPARE(c->drawName(), QStringLiteral("C1"));
    const QColor first(0xef, 0x44, 0x44);
    QCOMPARE(c->drawRgb(), first);
    c->addColour();
    QVERIFY(c->colourOf(2) != first);                 // the next preset, a different one

    // Edit: Default cannot be edited; a colour can, starting from its own
    c->requestEdit(0);
    QCOMPARE(chooser.count(), 0);
    c->requestEdit(1);
    QCOMPARE(chooser.count(), 1);
    QCOMPARE(chooser.last().at(1).value<QColor>(), first);
    c->chooseColour(QColor(0, 0, 255));
    QCOMPARE(c->colourOf(1), QColor(0, 0, 255));

    // a cancelled chooser changes nothing, and a late answer is ignored
    c->requestEdit(1);
    c->cancelChoose();
    c->chooseColour(QColor(1, 2, 3));
    QCOMPARE(c->colourOf(1), QColor(0, 0, 255));

    // each was one undo step; undoing the adds leaves Default to draw with
    d->undo();
    QCOMPARE(c->colourOf(1), first);
    d->undo();
    d->undo();
    QCOMPARE(c->count(), 1);
    QCOMPARE(c->drawColour(), 0);
  }

  void theChooserIsCancelledWhenTheColoursChangeUnderIt() {
    // Edit's chooser is up for C1; an undo renumbers the colours: the answer
    // would go to another colour, so the chooser is closed and the answer
    // dropped. The same when the document is replaced.
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    ColoursModel * c = f.app->colours();
    c->addColour();
    c->addColour();
    const QColor second = c->colourOf(2);
    QSignalSpy cancelled(c, &ColoursModel::chooserCancelled);
    c->requestEdit(2);
    d->undo();                                        // C2 goes
    QCOMPARE(cancelled.count(), 1);
    c->chooseColour(QColor(1, 2, 3));                 // the late answer
    QCOMPARE(c->colourOf(1), QColor(0xef, 0x44, 0x44));
    d->redo();
    QCOMPARE(c->colourOf(2), second);

    c->requestEdit(1);
    d->newDocument(0);
    QCOMPARE(cancelled.count(), 2);
    c->chooseColour(QColor(1, 2, 3));
    QCOMPARE(c->count(), 1);

    // an edit that renumbers nothing leaves it up
    c->addColour();
    c->requestEdit(1);
    f.app->shapes()->addShape();
    QCOMPARE(cancelled.count(), 2);
    c->chooseColour(QColor(1, 2, 3));
    QCOMPARE(c->colourOf(1), QColor(1, 2, 3));
  }

  void theDrawingColourSignalsOnlyWhenItChanges() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ColoursModel * c = f.app->colours();
    ShapesModel * m = f.app->shapes();
    c->addColour();
    QSignalSpy draw(c, &ColoursModel::drawColourChanged);
    QSignalSpy rows(c, &QAbstractItemModel::dataChanged);
    m->renameShape(0, QStringLiteral("Arm"));         // a shape edit: nothing of the colours
    m->changeWeight(1, +1);
    QCOMPARE(draw.count(), 0);
    QCOMPARE(rows.count(), 0);
    // Default shows the selected shape's colour: a new selection is a change
    c->select(0);
    draw.clear();
    m->select(1);
    QCOMPARE(draw.count(), 1);
    QCOMPARE(c->drawShown(), ShapesModel::chipColor(1));
    // an Edit changes that colour's row alone
    c->requestEdit(1);
    c->chooseColour(QColor(9, 9, 9));
    QCOMPARE(rows.count(), 1);
    QCOMPARE(rows.first().at(0).toModelIndex().row(), 1);
  }

  void removingAColourIsAnnouncedAndRedoes() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    ColoursModel * c = f.app->colours();
    StatusController * status = f.app->status();
    c->addColour();
    c->addColour();
    const QColor second = c->colourOf(2);
    c->removeColour(1);
    QCOMPARE(status->text(), QStringLiteral("Colour C1 removed — C2 is now C1"));
    QCOMPARE(c->colourOf(1), second);                 // C2 is C1 now
    c->removeColour(1);
    QCOMPARE(status->text(), QStringLiteral("Colour C1 removed"));
    d->undo();
    d->undo();
    QCOMPARE(c->count(), 3);
    d->redo();
    QCOMPARE(c->count(), 2);
    QCOMPARE(c->colourOf(1), second);
  }

  void aPuzzleHasAtMost63Colours() {
    Fixture f;
    f.make();
    ColoursModel * c = f.app->colours();
    for (int i = 0; i < 63; i++)
      c->addColour();
    QCOMPARE(c->count(), 64);
    QVERIFY(!c->canAdd());
    QSignalSpy edited(f.app->document(), &DocumentController::puzzleEdited);
    c->addColour();                                   // refused, no assert
    QCOMPARE(c->count(), 64);
    QCOMPARE(edited.count(), 0);
  }

  void removeAsksFirstOnlyWhenSolutionsWouldBeLost() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle")));
    ColoursModel * c = f.app->colours();
    const int before = c->count();
    // two new colours: the first on a voxel of every shape, the second on none
    c->addColour();
    c->addColour();
    const int used = before, unused = before + 1;
    d->edit(puzzleHistory_c::AK_COLOR_PALETTE, 0, [&](puzzle_c & p) {
      for (unsigned s = 0; s < p.getNumberOfShapes(); s++)
        for (unsigned j = 0; j < p.getShape(s)->getXYZ(); j++)
          if (p.getShape(s)->getState(j) != voxel_c::VX_EMPTY) {
            p.getShape(s)->setColor(j, unsigned(used));
            break;
          }
      return true;
    });

    QSignalSpy ask(f.app->document(), &DocumentController::solutionsWarningRequested);
    c->select(unused);
    c->requestRemove(unused);                         // goes at once
    QCOMPARE(ask.count(), 0);
    QCOMPARE(c->count(), before + 1);
    QCOMPARE(c->drawColour(), 0);                     // C09: back to Default

    c->requestRemove(used);
    QCOMPARE(ask.count(), 1);
    QCOMPARE(c->count(), before + 1);                 // nothing yet: QML warns
    f.app->document()->resolveSolutionsWarning(true); // the answer
    QCOMPARE(c->count(), before);

    c->requestRemove(0);                              // Default cannot go
    c->removeColour(0);
    QCOMPARE(c->count(), before);
  }

  void statusTextIsTheLegacySentence() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    f.app->shapes()->select(1);
    const voxel_c * v = f.app->document()->session().puzzle().getShape(1);
    const unsigned fx = v->countState(voxel_c::VX_FILLED), vr = v->countState(voxel_c::VX_VARIABLE);
    QCOMPARE(f.app->status()->text(),
             QStringLiteral("Shape <b>S2</b> has <b>%1</b> voxels (%2 fixed, %3 variable)").arg(fx + vr).arg(fx).arg(vr));

    // the Solver's own (C21): the file's results, found with the disassembly;
    // Puzzle's is TestPuzzle's
    f.app->layout()->setWorkspace(LayoutController::Solver);
    QCOMPARE(f.app->status()->text(),
             QStringLiteral("Problem <b>P1</b> — 12 assemblies found, 1 can be disassembled · Activity: finished"));
  }

  void theCursorReadoutShowsWhatItIsGiven() {
    // C10's cursor readout ("Cursor X1 Y2 · Z0"); the 2D grid feeds it (P4)
    StatusController s;
    QSignalSpy changed(&s, &StatusController::changed);
    s.setCursorText(QStringLiteral("Cursor X1 Y2 · Z0"));
    QCOMPARE(s.cursorText(), QStringLiteral("Cursor X1 Y2 · Z0"));
    QCOMPARE(changed.count(), 1);
    s.setCursorText(QStringLiteral("Cursor X1 Y2 · Z0"));    // the same: nothing to tell
    QCOMPARE(changed.count(), 1);
    s.flash(QStringLiteral("Saved"));                                 // a flash leaves it alone
    QCOMPARE(s.cursorText(), QStringLiteral("Cursor X1 Y2 · Z0"));
    s.setCursorText(QString());
    QVERIFY(s.cursorText().isEmpty());
  }

  void aNewDocumentEndsTheFlash() {
    // a message about the old document does not stay over the new one
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    f.app->shapes()->deleteShape(0);
    QVERIFY(f.app->status()->flashing());
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QVERIFY(!f.app->status()->flashing());
    QVERIFY(f.app->status()->text().startsWith(QStringLiteral("Shape <b>S1</b>")));
  }

  void aFlashReplacesTheTextThenReverts() {
    StatusController s;
    s.setFlashDuration(50);
    s.setLiveText(QStringLiteral("live"));
    s.flash(QStringLiteral("Blocked: <x>"));
    QCOMPARE(s.text(), QStringLiteral("Blocked: &lt;x&gt;"));
    QVERIFY(s.flashing());
    QTRY_COMPARE_WITH_TIMEOUT(s.text(), QStringLiteral("live"), 2000);
  }
};

// ---------------------------------------------------------------------------

class TestIcons : public QObject {
  Q_OBJECT

  /* width / height of an SVG as declared, and of its viewBox */
  static bool proportions(const QString & file, double * declared, double * box) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
      return false;
    const QString svg = QString::fromUtf8(f.read(4096));
    // the <svg> element's own width and height (not stroke-width)
    const QRegularExpression w(QStringLiteral("<svg[^>]*\\swidth=\"([0-9.]+)\"")),
                             h(QStringLiteral("<svg[^>]*\\sheight=\"([0-9.]+)\"")),
                             vb(QStringLiteral("viewBox=\"[-0-9.]+ [-0-9.]+ ([0-9.]+) ([0-9.]+)\""));
    const auto mw = w.match(svg), mh = h.match(svg), mv = vb.match(svg);
    if (!mv.hasMatch())
      return false;
    *box = mv.captured(1).toDouble() / mv.captured(2).toDouble();
    *declared = (mw.hasMatch() && mh.hasMatch()) ? mw.captured(1).toDouble() / mh.captured(1).toDouble() : *box;
    return true;
  }

private slots:

  void everyAssetIsDeclaredInItsOwnProportions() {
    // Qt's SVG renderer stretches a drawing to the size the file declares;
    // the edit-tool glyphs once declared 48 x 48 round a 28 x 24 drawing and
    // came out squeezed. Every glyph and icon keeps its viewBox's shape.
    Fixture f;
    f.make();
    int checked = 0;
    for (const char * folder : { "glyphs/light", "glyphs/dark", "icons" })
      for (const QString & name : f.app->assetNames(QString::fromLatin1(folder))) {
        const QString file = QStringLiteral(":/burrtools/%1/%2.svg").arg(QString::fromLatin1(folder), name);
        double declared = 0, box = 0;
        QVERIFY2(proportions(file, &declared, &box), qPrintable(file));
        QVERIFY2(std::abs(declared - box) < 0.01 * box,
                 qPrintable(QStringLiteral("%1: declared %2, drawn %3").arg(file).arg(declared).arg(box)));
        checked++;
      }
    QVERIFY(checked > 100);
  }

  void tintsCurrentColor() {
    QByteArray svg = IconProvider::tintedSvg(QStringLiteral("gear"), QStringLiteral("#ff0000"));
    QVERIFY(!svg.isEmpty());
    QVERIFY(!svg.contains("currentColor"));
    QVERIFY(svg.contains("#ff0000"));
  }

  void refusesPathsOutsideTheIconFolder() {
    QVERIFY(IconProvider::tintedSvg(QStringLiteral("../design-tokens"), QStringLiteral("#000")).isEmpty());
    QVERIFY(IconProvider::tintedSvg(QStringLiteral("glyphs/light/tool-fixed"), QStringLiteral("#000")).isEmpty());
    QVERIFY(IconProvider::tintedSvg(QStringLiteral("no-such-icon"), QStringLiteral("#000")).isEmpty());
  }

  void rendersAtTheRequestedSize() {
    IconProvider p;
    QSize size;
    QImage img = p.requestImage(QStringLiteral("gear?color=2f6df6"), &size, QSize(48, 48));
    QCOMPARE(size, QSize(48, 48));
    QCOMPARE(img.size(), QSize(48, 48));
    // some pixel is the requested accent colour
    bool found = false;
    for (int y = 0; y < img.height() && !found; y++)
      for (int x = 0; x < img.width() && !found; x++) {
        QColor c = img.pixelColor(x, y);
        if (c.alpha() == 255 && c.red() == 0x2f && c.blue() == 0xf6)
          found = true;
      }
    QVERIFY(found);
  }
};

// ---------------------------------------------------------------------------

class TestTools : public QObject {
  Q_OBJECT

  /* a brick document with S1, S2 = S1, S3 hollow, S4 two loose voxels */
  static void fourShapes(Fixture & f) {
    f.app->document()->newDocument(0);
    f.app->document()->editStructure(-1, [](puzzle_c & p) {
      for (int i = 0; i < 3; i++) {
        unsigned s = p.addShape(3, 3, 3);
        p.getShape(s)->setAll(voxel_c::VX_FILLED);
      }
      p.getShape(2)->setState(1, 1, 1, voxel_c::VX_EMPTY);
      unsigned s = p.addShape(3, 1, 1);
      p.getShape(s)->setState(0, 0, 0, voxel_c::VX_FILLED);
      p.getShape(s)->setState(2, 0, 0, voxel_c::VX_FILLED);
      return true;
    });
  }

private slots:

  void convertReplacesThePuzzle() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    const int shapes = f.app->shapes()->count();
    const QVariantList targets = f.app->tools()->convertTargets();
    QVERIFY(!targets.isEmpty());
    const QVariantMap first = targets.first().toMap();
    QVERIFY(!first.value(QStringLiteral("name")).toString().isEmpty());

    QSignalSpy replaced(f.app->document(), &DocumentController::documentReplaced);
    QVERIFY(f.app->tools()->convert(first.value(QStringLiteral("type")).toInt()));
    QCOMPARE(replaced.count(), 1);
    QCOMPARE(f.app->document()->gridType(), first.value(QStringLiteral("type")).toInt());
    QVERIFY(f.app->document()->modified());
    QVERIFY(!f.app->document()->canUndo());
    QCOMPARE(f.app->shapes()->count(), shapes);
  }

  void aFailedConvertSaysSo() {
    Fixture f;
    f.make();
    QSignalSpy message(f.app->document(), &DocumentController::messageRequested);
    QVERIFY(!f.app->tools()->convert(99));
    QCOMPARE(message.count(), 1);
  }

  void problemsAreListedTheLegacyWay() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle")));
    const QVariantList probs = f.app->tools()->problems();
    QCOMPARE(probs.size(), int(f.app->document()->session().puzzle().getNumberOfProblems()));
    const QVariantMap p0 = probs.first().toMap();
    QVERIFY(p0.value(QStringLiteral("label")).toString().startsWith(QLatin1String("P1")));
    QCOMPARE(p0.value(QStringLiteral("color")).value<QColor>(), ShapesModel::chipColor(0));
  }

  void importOptionsKeepTheLegacyDefaults() {
    btui::ImportAssembliesOptions o = ToolsController::importOptions({});
    QVERIFY(o.destination == btui::ImportAssembliesOptions::Destination::JustAddShapes);
    QVERIFY(o.dropDisconnected && o.dropIdentical && !o.dropMirror);
    QCOMPARE(o.rangeMax, 1u);
    QCOMPARE(o.shapeMax, 1000000u);

    o = ToolsController::importOptions({ { "destination", "existing" }, { "target", 2 }, { "rangeMin", -4 },
                                         { "dropIdentical", false }, { "shapeMin", 7 } });
    QVERIFY(o.destination == btui::ImportAssembliesOptions::Destination::ExistingProblem);
    QCOMPARE(o.destinationProblem, 2u);
    QCOMPARE(o.rangeMin, 0u);
    QVERIFY(!o.dropIdentical);
    QCOMPARE(o.shapeMin, 7u);
  }

  void importAddsShapesAsOneUndoStep() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle")));
    const int shapes = f.app->shapes()->count();
    const unsigned problems = f.app->document()->session().puzzle().getNumberOfProblems();

    const int added = f.app->tools()->importAssemblies({ { "destination", "new" } });
    QVERIFY(added > 0);
    QCOMPARE(f.app->shapes()->count(), shapes + added);
    QCOMPARE(f.app->document()->session().puzzle().getNumberOfProblems(), problems + 1);
    QVERIFY(f.app->document()->canUndo());
    QVERIFY(f.app->document()->modified());

    f.app->document()->undo();
    QCOMPARE(f.app->shapes()->count(), shapes);
    QCOMPARE(f.app->document()->session().puzzle().getNumberOfProblems(), problems);
  }

  void anImportThatAddsNothingLeavesNoUndoStep() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle")));
    QCOMPARE(f.app->tools()->importAssemblies({ { "shapeMin", 1000000 } }), 0);
    QVERIFY(!f.app->document()->canUndo());
    QCOMPARE(f.app->tools()->importAssemblies({ { "source", 999 } }), 0);
  }

  void statusTableFillsInStepByStep() {
    Fixture f;
    f.make();
    fourShapes(f);
    ShapeStatusModel * m = f.app->tools()->shapeStatus();
    m->start();
    QVERIFY(m->busy());
    QVERIFY(m->bricks());
    QTRY_VERIFY(!m->busy());
    QCOMPARE(m->rowCount(), 4);
    QCOMPARE(m->progress(), 1.0);

    auto at = [m](int row, int role) { return m->data(m->index(row), role); };
    QCOMPARE(at(0, ShapeStatusModel::IdTextRole).toString(), QStringLiteral("S1"));
    QCOMPARE(at(0, ShapeStatusModel::FixedRole).toInt(), 27);
    QCOMPARE(at(0, ShapeStatusModel::ShapeRole).toInt(), 0);
    QCOMPARE(at(1, ShapeStatusModel::ShapeRole).toInt(), 1);     // equals S1
    QCOMPARE(at(2, ShapeStatusModel::Holes3dRole).toBool(), true);
    QCOMPARE(at(3, ShapeStatusModel::FaceRole).toBool(), false);
    QCOMPARE(at(3, ShapeStatusModel::TotalRole).toInt(), 2);
    QVERIFY(!at(0, ShapeStatusModel::SymmetryRole).toString().isEmpty());
  }

  void cancelKeepsTheRowsSoFar() {
    Fixture f;
    f.make();
    fourShapes(f);
    ShapeStatusModel * m = f.app->tools()->shapeStatus();
    m->start();
    m->cancel();
    QVERIFY(!m->busy());
    QVERIFY(m->rowCount() < 4);
    m->selectHoles();     // acts on computed rows only: nothing to do
    QCOMPARE(m->selectedCount(), 0);
  }

  void selectAndRemoveShapes() {
    Fixture f;
    f.make();
    fourShapes(f);
    ShapeStatusModel * m = f.app->tools()->shapeStatus();
    m->start();
    m->finish();

    m->selectIdentical(QStringLiteral("shape"));
    QCOMPARE(m->selectedCount(), 1);
    QVERIFY(m->data(m->index(1), ShapeStatusModel::SelectedRole).toBool());
    m->selectHoles();
    QCOMPARE(m->selectedCount(), 2);
    m->setSelected(2, false);
    QCOMPARE(m->selectedCount(), 1);

    QCOMPARE(m->removeSelected(), 1);
    QCOMPARE(f.app->shapes()->count(), 3);
    QVERIFY(m->busy());                  // computed again, as legacy reopens
    m->finish();
    QCOMPARE(m->rowCount(), 3);
    QCOMPARE(m->selectedCount(), 0);
    QCOMPARE(m->removeSelected(), 0);

    f.app->document()->undo();
    QCOMPARE(f.app->shapes()->count(), 4);
    QCOMPARE(m->rowCount(), 0);          // the table was about another puzzle
  }

  void aNewDocumentClearsTheTable() {
    Fixture f;
    f.make();
    fourShapes(f);
    ShapeStatusModel * m = f.app->tools()->shapeStatus();
    m->start();
    m->finish();
    QCOMPARE(m->rowCount(), 4);
    f.app->document()->newDocument(2);
    QCOMPARE(m->rowCount(), 0);
    QVERIFY(!m->busy());
  }
};

// ---------------------------------------------------------------------------

class TestStlExport : public QObject {
  Q_OBJECT

private slots:

  void beginBuildsThePreviewOfTheSelectedShape() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    f.app->shapes()->select(2);
    StlExportController * s = f.app->stl();
    s->setViewportSize(320, 240);
    s->begin();
    QCOMPARE(s->shape(), 2);
    QCOMPARE(s->parameterCount(), 6);     // the brick exporter's
    QVERIFY(s->hasMesh());
    QVERIFY(s->error().isEmpty());
    QVERIFY(s->volumeText().startsWith(QLatin1String("Volume: ")));
    const SceneFrame fr = s->frame(1);
    QVERIFY(fr.mesh && !fr.mesh->opaque.empty());
    QVERIFY(!fr.xray);
    QCOMPARE(s->suggestedName(), QStringLiteral("PelikanBurr-S3.stl"));

    s->end();
    QVERIFY(!s->hasMesh());
    QCOMPARE(s->parameterCount(), 0);
    QVERIFY(!s->frame(1).mesh);
  }

  void aSwitchTakesOnlyOnOrOffAndTheFolderIsThePuzzlesOwn() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    QCOMPARE(s->folder(), f.app->document()->folder());
    int switches = 0, doubles = 0;
    for (int i = 0; i < s->parameterCount(); i++) {
      const QVariantMap p = s->parameter(i);
      const QString type = p.value(QStringLiteral("type")).toString();
      if (type == QLatin1String("switch")) {
        switches++;
        s->setParameter(i, 7);
        QCOMPARE(s->parameter(i).value(QStringLiteral("value")).toDouble(), 1.0);
        s->setParameter(i, 0);
        QCOMPARE(s->parameter(i).value(QStringLiteral("value")).toDouble(), 0.0);
      }
      doubles += type == QLatin1String("double") ? 1 : 0;
    }
    QVERIFY(switches > 0);
    QVERIFY(doubles + switches <= s->parameterCount());
    s->end();
  }

  void parametersAreTypedAndRebuildThePreview() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    s->setShape(2);
    const QVariantMap unit = s->parameter(0);
    QCOMPARE(unit.value(QStringLiteral("name")).toString(), QStringLiteral("Unit Size"));
    QVERIFY(!unit.value(QStringLiteral("tooltip")).toString().isEmpty());
    QVERIFY(s->parameter(99).isEmpty());

    const QString volumeBefore = s->volumeText();
    QSignalSpy values(s, &StlExportController::valuesChanged);
    QSignalSpy count(s, &StlExportController::parametersChanged);
    s->setParameter(0, unit.value(QStringLiteral("value")).toDouble() * 2);
    QCOMPARE(values.count(), 1);
    QCOMPARE(count.count(), 0);           // the fields stay; only values change
    QVERIFY(s->volumeText() != volumeBefore);

    // a positive parameter does not take a negative value
    for (int i = 0; i < s->parameterCount(); i++) {
      const QVariantMap p = s->parameter(i);
      if (p.value(QStringLiteral("type")).toString() == QLatin1String("posDouble")) {
        s->setParameter(i, -3);
        QCOMPARE(s->parameter(i).value(QStringLiteral("value")).toDouble(), 0.0);
        break;
      }
    }
  }

  void bevelAndOffsetFollowTheRotationModel() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    f.app->shapes()->select(2);
    s->begin();
    auto value = [s](int i) { return s->parameter(i).value(QStringLiteral("value")).toDouble(); };
    enum { UNIT = 0, BEVEL = 3, OFFSET = 4 };

    // a puzzle that stores no model: the export's values from before rotation
    // moves, 0.01 and 0.3 mm, which are the default model at 10 mm (play 0.002
    // is 2 x 0.01 mm, bevel 0.03 is 0.3 mm)
    QVERIFY(qAbs(value(OFFSET) - 0.01) < 1e-12);
    QVERIFY(qAbs(value(BEVEL) - 0.3) < 1e-12);
    QCOMPARE(s->parameter(OFFSET).value(QStringLiteral("text")).toString(), QStringLiteral("0.01"));
    QVERIFY(s->modelNote().contains(QLatin1String("the pieces rotation moves are checked for")));
    // they stay at another unit size, as in earlier releases, and the note says so
    s->setParameter(UNIT, 20);
    QVERIFY(qAbs(value(OFFSET) - 0.01) < 1e-9);
    QVERIFY(s->modelNote().contains(QLatin1String("but rotation moves are checked for play 0.0020")));

    // a problem that stores its model for pieces that may rotate (as a solve
    // with turns does): the plain export, of shapes all problems share,
    // still does not follow it (D5)...
    QVERIFY(f.app->document()->editStructure(2, [](puzzle_c & p) {
      p.getProblem(0)->setRotations(true);
      p.getProblem(0)->setRotationModel({ 0.002, 0.03 });
      return true;
    }));
    s->begin();
    s->setParameter(UNIT, 20);
    QVERIFY(qAbs(value(OFFSET) - 0.01) < 1e-9);
    s->setParameter(UNIT, 10);
    s->end();
    // ...the export of one of its solutions does: they follow the unit size;
    // a field committed unchanged keeps them following
    s->setSolutionShapes({ 2 });
    s->setSolutionProblem(0);
    s->begin();
    s->setParameter(UNIT, 20);
    QVERIFY(qAbs(value(OFFSET) - 0.02) < 1e-9);
    s->setParameter(BEVEL, value(BEVEL));
    s->setParameter(UNIT, 10);
    QVERIFY(qAbs(value(OFFSET) - 0.01) < 1e-9);

    // set by hand, they stay, and the note says what was checked
    s->setParameter(OFFSET, 0.1);
    s->setParameter(UNIT, 20);
    QCOMPARE(value(OFFSET), 0.1);
    QVERIFY(s->modelNote().contains(QLatin1String("but rotation moves are checked for play 0.0020")));

    // an edit finer than the four digits shown is still one
    s->setParameter(UNIT, 20.001);
    QCOMPARE(value(UNIT), 20.001);
  }

  void aNewExporterFollowsTheRotationModel() {
    // a puzzle whose pieces have play 0.05 and bevel 0.04
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QVERIFY(d->editStructure(2, [](puzzle_c & p) {
      p.getProblem(0)->setRotations(true);
      p.getProblem(0)->setRotationModel({ 0.05, 0.04 });
      return true;
    }));
    const QString modeled = f.file("modeled.xmpuzzle");
    d->saveAsFile(QUrl::fromLocalFile(modeled));
    QVERIFY(QFile::exists(modeled));

    // the dialog is up on another grid; the cube puzzle comes back while it is.
    // An empty puzzle, so the dialog meshes nothing: a shape of the other
    // grids goes through the Minkowski mesher, and a HexSticks piece took
    // 11 s in a debug build, most of the suite's time limit under ASan
    d->newDocument(gridType_c::GT_SPHERES);
    StlExportController * s = f.app->stl();
    s->begin();
    QCOMPARE(s->parameterCount(), 8);     // the sphere exporter's
    QVERIFY(s->modelNote().isEmpty());    // it makes no cubes
    QVERIFY(d->loadPath(modeled));
    f.app->shapes()->select(2);
    s->setShape(2);
    auto value = [s](int i) { return s->parameter(i).value(QStringLiteral("value")).toDouble(); };
    enum { BEVEL = 3, OFFSET = 4 };
    // the plain export keeps the exporter's own: the shapes are every problem's (D5)
    QVERIFY(qAbs(value(OFFSET) - 0.01) < 1e-9);
    // ...and its note compares with the pieces of the problem that turns the
    // shape, not the default (review of #247)
    QVERIFY(d->session().puzzle().getProblem(0)->usesShape(2));
    QVERIFY2(s->modelNote().contains(QLatin1String("but rotation moves are checked for play 0.0500, bevel 0.0400")),
             qPrintable(s->modelNote()));
    // a solution's export follows its problem's pieces
    s->end();
    s->setSolutionShapes({ 2 });
    s->setSolutionProblem(0);
    s->begin();
    // at 10 mm: play 0.05 is 2 x 0.25 mm, bevel 0.04 is 0.4 mm
    QVERIFY(qAbs(value(OFFSET) - 0.25) < 1e-9);
    QVERIFY(qAbs(value(BEVEL) - 0.4) < 1e-9);
    QVERIFY(s->modelNote().contains(QLatin1String("the pieces rotation moves are checked for")));
  }

  void insidesMakesTheMeshSeeThrough() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    s->setShape(2);
    s->setInsides(true);
    const SceneFrame fr = s->frame(1);
    QVERIFY(fr.xray);
    QVERIFY(fr.mesh->opaque.empty());
    QVERIFY(!fr.mesh->translucent.empty());
    s->begin();                           // a new dialog starts normal
    QVERIFY(!s->insides());
  }

  void exportWritesBinaryOrTextStl() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    s->setShape(2);

    QSignalSpy exported(s, &StlExportController::exported);
    const QString bin = f.file("shape");
    QVERIFY(s->exportTo(QUrl::fromLocalFile(bin)));
    QCOMPARE(exported.count(), 1);
    QCOMPARE(exported.first().first().toString(), QStringLiteral("shape.stl"));
    QFile b(bin + QStringLiteral(".stl"));
    QVERIFY(b.open(QIODevice::ReadOnly));
    const QByteArray data = b.readAll();
    QVERIFY(data.size() > 84);
    QCOMPARE((data.size() - 84) % 50, 0);   // header, count, 50 bytes a triangle

    s->setBinary(false);
    const QString text = f.file("shape-text.stl");
    QVERIFY(s->exportTo(QUrl::fromLocalFile(text)));
    QFile t(text);
    QVERIFY(t.open(QIODevice::ReadOnly));
    QVERIFY(t.readAll().startsWith("solid "));
  }

  void aShapeThatCannotBeExportedSaysWhy() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    s->setShape(0);                       // S1 has variable voxels
    QVERIFY(!s->hasMesh());
    QCOMPARE(s->error(), QStringLiteral("Shapes with variable voxels cannot be exported"));
    QVERIFY(s->volumeText().isEmpty());
    QVERIFY(!s->frame(1).mesh);           // the preview does not keep the last mesh
    s->setShape(2);
    QVERIFY(s->hasMesh());
    QVERIFY(s->error().isEmpty());
  }

  /* a document replaced while the dialog is up (an open from the Finder):
   * the shape stays in range, and another grid gets its own exporter */
  void theDialogFollowsAReplacedDocument() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    s->setShape(2);
    s->setParameter(0, 7.5);
    QVERIFY(s->hasMesh());

    QSignalSpy count(s, &StlExportController::parametersChanged);
    d->newDocument(gridType_c::GT_BRICKS);           // no shapes, the same grid
    QCOMPARE(s->shape(), 0);
    QVERIFY(!s->hasMesh());
    QCOMPARE(count.count(), 0);
    QCOMPARE(s->parameter(0).value(QStringLiteral("value")).toDouble(), 7.5);   // kept
    QVERIFY(!s->exportTo(QUrl::fromLocalFile(f.file("x.stl"))));

    d->newDocument(gridType_c::GT_SPHERES);
    QCOMPARE(count.count(), 1);
    QCOMPARE(s->parameterCount(), 8);     // the sphere exporter's
    s->end();

    // a closed dialog does not follow
    d->newDocument(gridType_c::GT_BRICKS);
    QCOMPARE(s->parameterCount(), 0);
  }

  /* the spheres' Recursions is limited by the library's exporter, and the
   * field shows the value it took */
  void theSpheresRecursionsStopAtTheExportersLimit() {
    Fixture f;
    f.make();
    f.app->document()->newDocument(gridType_c::GT_SPHERES);
    StlExportController * s = f.app->stl();
    s->begin();
    int recursions = -1;
    for (int i = 0; i < s->parameterCount(); i++)
      if (s->parameter(i).value(QStringLiteral("name")).toString() == QLatin1String("Recursions"))
        recursions = i;
    QVERIFY(recursions >= 0);

    s->setParameter(recursions, 50);
    QCOMPARE(s->parameter(recursions).value(QStringLiteral("value")).toDouble(), double(stlExporter_2_c::MAX_RECURSION));
    QCOMPARE(s->parameter(recursions).value(QStringLiteral("text")).toString(), QString::number(stlExporter_2_c::MAX_RECURSION));

    s->setParameter(recursions, 2.7);     // a count: whole steps only
    QCOMPARE(s->parameter(recursions).value(QStringLiteral("value")).toDouble(), 2.0);
    s->end();
  }

  void anUnwritableFileSaysSo() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    StlExportController * s = f.app->stl();
    s->begin();
    s->setShape(2);
    QSignalSpy failed(s, &StlExportController::failed);
    QVERIFY(!s->exportTo(QUrl::fromLocalFile(f.file("no/such/folder/x.stl"))));
    QCOMPARE(failed.count(), 1);
  }

  void theVectorExportWritesTheView() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ViewportController * v = f.app->viewport();
    v->setViewportSize(400, 300);
    for (int fmt = 0; fmt <= 5; fmt++) {
      const QString path = f.file("view.") + ViewportController::vectorExtension(fmt);
      QVERIFY2(v->exportVector(QUrl::fromLocalFile(path), fmt), qPrintable(path));
      QFile o(path);
      QVERIFY(o.open(QIODevice::ReadOnly));
      QVERIFY(o.size() > 50);
    }
    QFile svg(f.file("view.svg"));
    QVERIFY(svg.open(QIODevice::ReadOnly));
    const QByteArray s = svg.readAll();
    QVERIFY(s.contains("width=\"400pt\" height=\"300pt\""));
    QVERIFY(s.contains("<polygon"));
    QVERIFY(!v->exportVector(QUrl::fromLocalFile(f.file("no/such/dir/x.svg")), 4));
    QVERIFY(!v->exportVector(QUrl::fromLocalFile(f.file("x.svg")), 9));
  }

  void anUnsavedPuzzleExportsToTheHomeFolder() {
    Fixture f;
    f.make();
    f.app->document()->newDocument(0);
    QCOMPARE(f.app->stl()->folder(), QUrl::fromLocalFile(QDir::homePath()));
    QCOMPARE(f.app->stl()->suggestedName(), QStringLiteral("S1.stl"));
  }
};

// ---------------------------------------------------------------------------

class TestImageExport : public QObject {
  Q_OBJECT

  static bool haveGraphics(void) {
    static const bool ok = OffscreenRenderer().isValid();
    return ok;
  }

private slots:

  void startsWithLegacyDefaultsAndFallsBack() {
    Fixture f;
    f.make();
    ImageExportController * e = f.app->images();
    e->begin();
    QCOMPARE(e->mode(), QStringLiteral("shape"));     // nothing else on an empty puzzle
    QVERIFY(!e->canProblem());

    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    e->begin();
    QCOMPARE(e->mode(), QStringLiteral("solution"));
    QVERIFY(e->canSolution());
    QCOMPARE(e->supersampling(), 3);
    QCOMPARE(e->pixelX(), 300);
    QCOMPARE(e->pages(), 1);
    QVERIFY(e->frame(1).mesh);                        // the preview shows the assembly
    e->setMode(QStringLiteral("bogus"));
    QCOMPARE(e->mode(), QStringLiteral("solution"));
  }

  void paperSizesSetThePixels() {
    Fixture f;
    f.make();
    ImageExportController * e = f.app->images();
    e->begin();
    e->setPaper(QStringLiteral("a4p"));
    QCOMPARE(e->sizeXmm(), 210);
    QCOMPARE(e->pixelX(), 2480);
    QCOMPARE(e->pixelY(), 3508);
    e->setDpi(100);
    QCOMPARE(e->pixelX(), 827);
    e->setPaper(QStringLiteral("manual"));
    e->setSizeXmm(100);
    QCOMPARE(e->pixelX(), 394);
    e->setPixelX(50);                                 // pixels can be typed directly
    QCOMPARE(e->pixelX(), 50);

    e->setPaper(QStringLiteral("letterl"));
    QCOMPARE(e->sizeXmm(), 279);
    QCOMPARE(e->sizeYmm(), 216);
    e->setPaper(QStringLiteral("bogus"));             // not a paper: ignored
    QCOMPARE(e->paper(), QStringLiteral("letterl"));
    e->setSizeYmm(-4);                                // an empty field: pixels stay
    QCOMPARE(e->sizeYmm(), 0);
    QCOMPARE(e->pixelY(), 850);
    e->setPixelY(0);
    QCOMPARE(e->pixelY(), 1);
    e->setPixelY(20000);                              // a page is at most 16384 wide and high
    QCOMPARE(e->pixelY(), 16384);
    e->setDpi(5000);
    QCOMPARE(e->pixelX(), 16384);
    e->setPages(0);
    QCOMPARE(e->pages(), 1);
  }

  void theProblemIsOneThatExists() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    d->editStructure(-1, [](puzzle_c & p) { p.addProblem(); return true; });   // a second, empty one
    ImageExportController * e = f.app->images();
    e->begin();
    QSignalSpy content(e, &ImageExportController::contentChanged);
    e->setProblem(99);
    QCOMPARE(e->problem(), int(d->session().puzzle().getNumberOfProblems()) - 1);
    QVERIFY(!e->canSolution());                       // the new one has none
    QCOMPARE(e->mode(), QStringLiteral("problem"));   // so the mode falls back
    e->setProblem(-3);
    QCOMPARE(e->problem(), 0);
    QVERIFY(content.count() > 0);
  }

  /* a document replaced while the dialog is up (an open from the Finder)
   * takes the shape and problem chosen back into the new puzzle */
  void theChoicesFollowAReplacedDocument() {
    Fixture f;
    f.make();
    DocumentController * d = f.app->document();
    QVERIFY(d->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    d->editStructure(-1, [](puzzle_c & p) { p.addProblem(); return true; });
    ImageExportController * e = f.app->images();
    e->begin();
    e->setProblem(1);
    e->setShape(int(d->session().puzzle().getNumberOfShapes()) - 1);
    QVERIFY(e->problem() == 1 && e->shape() > 0);

    d->newDocument(gridType_c::GT_BRICKS);           // no shapes, no problems
    QCOMPARE(e->problem(), 0);
    QCOMPARE(e->shape(), 0);
    QCOMPARE(e->mode(), QStringLiteral("shape"));
    QVERIFY(!e->frame(1).mesh);
    e->end();
  }

  void constraintColoursRedrawThePreview() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    QSignalSpy options(e, &ImageExportController::optionsChanged);
    QSignalSpy frames(e, &SceneController::frameChanged);
    e->setConstraintColours(true);
    QVERIFY(e->constraintColours());
    QCOMPARE(options.count(), 1);
    QVERIFY(frames.count() > 0);
    e->setConstraintColours(true);                    // unchanged: nothing
    QCOMPARE(options.count(), 1);
  }

  void picturesGoNextToThePuzzle() {
    Fixture f;
    f.make();
    ImageExportController * e = f.app->images();
    // legacy: the home folder and test.png for a puzzle never saved
    QCOMPARE(e->folder(), QUrl::fromLocalFile(QDir::homePath()));
    QCOMPARE(e->suggestedName(), QStringLiteral("test.png"));
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    QCOMPARE(e->folder(), f.app->document()->folder());
    QCOMPARE(e->suggestedName(), QStringLiteral("PelikanBurr.png"));
  }

  void aMissingGraphicsBackendIsReported() {
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    const QByteArray was = qgetenv("BURRTOOLS_OFFSCREEN_RHI");
    qputenv("BURRTOOLS_OFFSCREEN_RHI", "bogus");
    auto restore = qScopeGuard([&] {
      if (was.isEmpty())
        qunsetenv("BURRTOOLS_OFFSCREEN_RHI");
      else
        qputenv("BURRTOOLS_OFFSCREEN_RHI", was);
    });
    QSignalSpy failed(e, &ImageExportController::failed);
    e->start(QUrl::fromLocalFile(f.file("x.png")));
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.at(0).at(0).toString(), QStringLiteral("There is no graphics backend to draw the images with."));
    QVERIFY(!e->busy());
    QVERIFY(e->writtenFiles().isEmpty());
  }

  void nothingToDrawWritesNothing() {
    Fixture f;
    f.make();
    ImageExportController * e = f.app->images();
    e->begin();                                       // an empty puzzle: no shape to draw
    QSignalSpy done(e, &ImageExportController::finished);
    QSignalSpy failed(e, &ImageExportController::failed);
    e->start(QUrl::fromLocalFile(f.file("x.png")));
    e->start(QUrl());                                 // no file: nothing
    QVERIFY(!e->busy());
    QCOMPARE(failed.count(), 0);
    QVERIFY(e->writtenFiles().isEmpty());
  }

  /* "assembly" is one picture, the first solution assembled;
   * "disassembly" one picture per move of the last solution's disassembly */
  void theAssemblyAndEveryStepOfTheDisassembly() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->setSupersampling(1);
    e->setPixelX(300);
    e->setPixelY(100);

    e->setMode(QStringLiteral("assembly"));
    QCOMPARE(e->mode(), QStringLiteral("assembly"));
    e->start(QUrl::fromLocalFile(f.file("a.png")));
    e->finish();
    QCOMPARE(e->writtenFiles(), QStringList{ f.file("a000.png") });

    e->setMode(QStringLiteral("disassembly"));
    e->setPages(50);
    QSignalSpy done(e, &ImageExportController::finished);
    e->start(QUrl::fromLocalFile(f.file("d.png")));
    e->finish();
    QCOMPARE(done.count(), 1);
    QVERIFY(e->writtenFiles().size() > 1);
  }

  /* The pictures are drawn from the solution as it was when the export
   * began: a solve that starts afresh meanwhile empties the list the
   * export's later pictures would otherwise read */
  void anExportDrawsTheSolutionItBeganWith() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->setSupersampling(1);
    e->setPixelX(300);
    e->setPixelY(100);
    e->setMode(QStringLiteral("disassembly"));
    e->setPages(50);
    QSignalSpy done(e, &ImageExportController::finished);
    e->start(QUrl::fromLocalFile(f.file("d.png")));
    QVERIFY(e->busy());
    f.app->document()->editResults([](puzzle_c & p) { p.getProblem(0)->removeAllSolutions(); });
    e->finish();
    QCOMPARE(done.count(), 1);
    QVERIFY(e->writtenFiles().size() > 1);
  }

  void aShapeBecomesOnePage() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->setMode(QStringLiteral("shape"));
    e->setShape(2);
    e->setSupersampling(2);
    e->setPixelX(400);
    e->setPixelY(200);
    QSignalSpy done(e, &ImageExportController::finished);
    e->start(QUrl::fromLocalFile(f.file("piece.png")));
    QVERIFY(e->busy());
    e->finish();
    QCOMPARE(done.count(), 1);
    QCOMPARE(e->writtenFiles(), QStringList{ f.file("piece000.png") });
    QImage page(f.file("piece000.png"));
    QCOMPARE(page.size(), QSize(400, 200));
    QCOMPARE(page.pixelColor(399, 199), QColor(Qt::white));
    // the picture starts at the left edge and is the piece's red
    bool red = false;
    for (int x = 0; x < 200 && !red; x++)
      for (int y = 0; y < 200 && !red; y++) {
        const QColor c = page.pixelColor(x, y);
        red = c.red() > c.blue() + 80 && c.red() > c.green() + 80;
      }
    QVERIFY(red);
    QCOMPARE(e->progressText(), QStringLiteral("Done"));
  }

  /* A page is written as soon as a picture lands on the next one, while the
   * export still draws: only the page being filled is held in memory. */
  void pagesAreWrittenAsTheyFill() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->setMode(QStringLiteral("disassembly"));
    e->setSupersampling(1);
    e->setPixelX(300);
    e->setPixelY(100);
    e->setPages(50);
    QStringList firstOut;          // the files written when the first was, mid-export
    bool onDisk = false;
    connect(e, &ImageExportController::progressChanged, e, [&] {
      if (firstOut.isEmpty() && e->busy() && !e->writtenFiles().isEmpty()) {
        firstOut = e->writtenFiles();
        onDisk = QFileInfo::exists(firstOut.first());
      }
    });
    e->start(QUrl::fromLocalFile(f.file("s.png")));
    e->finish();
    QCOMPARE(firstOut, QStringList{ f.file("s000.png") });
    QVERIFY(onDisk);
    const QStringList files = e->writtenFiles();
    QVERIFY(files.size() > 1);
    for (int i = 0; i < files.size(); i++)
      QCOMPARE(files[i], f.file("s") + QStringLiteral("%1.png").arg(i, 3, 10, QLatin1Char('0')));
  }

  void aSolutionFillsThePagesAskedFor() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->setTransparent(true);
    e->setSupersampling(1);
    e->setDimStatic(true);
    e->setPixelX(600);
    e->setPixelY(400);
    e->setPages(2);
    e->start(QUrl::fromLocalFile(f.file("steps")));
    e->finish();
    const QStringList files = e->writtenFiles();
    QVERIFY(!files.isEmpty());
    QVERIFY(files.size() <= 2);
    QImage first(files.first());
    QCOMPARE(first.pixelColor(599, 399).alpha(), 0);  // transparent background
  }

  void anUnwritablePlaceFailsOnce() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->setMode(QStringLiteral("problem"));
    e->setSupersampling(1);
    e->setPages(3);
    QSignalSpy failed(e, &ImageExportController::failed);
    e->start(QUrl::fromLocalFile(f.file("no/such/dir/x.png")));
    e->finish();
    QCOMPARE(failed.count(), 1);
    QVERIFY(e->writtenFiles().isEmpty());
    QCOMPARE(e->progressText(), QStringLiteral("Failed"));
  }

  void cancelStopsTheExport() {
    GPU_OR_SKIP(haveGraphics());
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    ImageExportController * e = f.app->images();
    e->begin();
    e->start(QUrl::fromLocalFile(f.file("c.png")));
    QVERIFY(e->busy());
    e->cancel();
    QVERIFY(!e->busy());
    QTest::qWait(50);
    QVERIFY(e->writtenFiles().isEmpty());
  }

  void bigPicturesAreDrawnInTiles() {
    OffscreenRenderer whole(OffscreenRenderer::Backend::Software), tiled(OffscreenRenderer::Backend::Software);
    GPU_OR_SKIP(whole.isValid());
    tiled.setMaxTile(64);
    Fixture f;
    f.make();
    QVERIFY(f.app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
    f.app->viewport()->setViewportSize(300, 200);
    const SceneFrame fr = f.app->viewport()->frame(1);
    const QImage a = whole.render(fr, QSize(300, 200)).convertToFormat(QImage::Format_ARGB32);
    const QImage b = tiled.render(fr, QSize(300, 200)).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(a.size(), b.size());
    int differ = 0;
    for (int y = 0; y < a.height(); y++)
      for (int x = 0; x < a.width(); x++) {
        const QColor p = a.pixelColor(x, y), q = b.pixelColor(x, y);
        if (std::abs(p.red() - q.red()) + std::abs(p.green() - q.green()) + std::abs(p.blue() - q.blue()) > 12)
          differ++;
      }
    // only the odd pixel on a tile seam may differ
    QVERIFY2(differ < a.width() * a.height() / 200, qPrintable(QString::number(differ)));
    QVERIFY(whole.render(fr, QSize()).isNull());      // nothing to draw
  }
};

// ---------------------------------------------------------------------------

int main(int argc, char ** argv) {
  /* Headless by default. BURRTOOLS_TEST_QPA picks another platform plugin:
   * Linux CI runs this binary as "xcb" under Xvfb, because Vulkan (Mesa's
   * lavapipe, for the render tests) needs an instance from a windowing
   * plugin and "offscreen" cannot provide one. */
  const QByteArray qpa = qgetenv("BURRTOOLS_TEST_QPA");
  if (!qpa.isEmpty())
    qputenv("QT_QPA_PLATFORM", qpa);
  else if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  QGuiApplication app(argc, argv);
  bt_assert_init();
  Theme theme(nullptr);
  /* Qt Quick's RHI renderer even on the headless platform, which would pick
   * the software one: TestViewportItem draws the real 3D view item into an
   * offscreen QRhi. Chosen once per process, before any Qt Quick item. */
  QQuickWindow::setSceneGraphBackend(QStringLiteral("rhi"));

  /* QTest's console output does not reach a piped stdout with the MSYS2
   * MinGW Qt (meson's test log stayed empty, failures included), so each
   * class writes its plain-text results to a scratch file that is then
   * copied to stdout. With an explicit -o the caller's choice is used as is.
   */
  const QStringList baseArgs = QCoreApplication::arguments();
  const bool ownOutput = !baseArgs.contains(QStringLiteral("-o"));
  QTemporaryDir logDir;

  int failures = 0, classes = 0;
  auto run = [&](QObject && t) {
    classes++;
    QStringList args = baseArgs;
    const QString log = logDir.filePath(QStringLiteral("class%1.txt").arg(classes));
    if (ownOutput)
      args << QStringLiteral("-o") << log + QStringLiteral(",txt");
    failures += QTest::qExec(&t, args);
    if (ownOutput) {
      QFile f(log);
      if (f.open(QIODevice::ReadOnly))
        fwrite(f.readAll().constData(), 1, size_t(f.size()), stdout);
    }
  };
  {
    // which graphics API the render tests use here, for the CI log
    OffscreenRenderer probe(OffscreenRenderer::Backend::Software);
    printf("test_qtgui: platform %s, render tests on %s\n", qPrintable(QGuiApplication::platformName()),
           probe.isValid() ? qPrintable(probe.backendName() + QStringLiteral(" (") + probe.deviceName() + QStringLiteral(")"))
                           : "no graphics backend");
  }
  run(TestTheme());
  run(TestFileType());
  run(TestSettings());
  run(TestDocument());
  run(TestLayout());
  run(TestCommands());
  run(TestKeyboardCues());
  run(TestNativeDialogs());
  run(TestUpdates());
  run(TestShapesAndStatus());
  run(TestIcons());
  run(TestTools());
  run(TestStlExport());
  run(TestImageExport());
  run(TestViewportController());
  run(TestEditor());
  run(TestEdit3d());
  run(TestInspector());
  run(TestVoxelTypes());
  run(TestSaving());
  run(TestPuzzle());
  run(TestBuilds());
  run(TestSolver());
  run(TestViewCubePaint());
  run(TestViewInput());
  run(TestRender());
  run(TestViewportItem());
  run(TestPipelineCache());
  printf("test_qtgui: %d test classes, %d failing test function(s)\n", classes, failures);
  return failures ? 1 : 0;
}

#include "test_qtgui.moc"
