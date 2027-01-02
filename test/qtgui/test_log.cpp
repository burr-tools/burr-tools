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
#include "test_log.h"
#include "budget.h"

#include "app.h"
#include "commandcontroller.h"
#include "editorcontroller.h"
#include "imageexportcontroller.h"
#include "inputlog.h"
#include "logcontroller.h"
#include "logevent.h"
#include "puzzlecadexportcontroller.h"
#include "puzzlecontroller.h"
#include "shapesmodel.h"
#include "solvercontroller.h"
#include "stlexportcontroller.h"

#include "../../src/lib/bt_assert.h"
#include "../../src/lib/problem.h"
#include "../../src/lib/puzzle.h"
#include "../../src/lib/voxel.h"
#include "../../src/uicore/puzzledigest.h"
#include "../../src/uicore/solver.h"

#include <QAbstractItemModelTester>
#include <QClipboard>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QTouchEvent>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <limits>
#include <memory>

using btui::LogCategory;
using btui::LogEntry;
using btui::LogLevel;

namespace {

  constexpr int kTimeout = 60000;

  struct LogFixture {
    QTemporaryDir dir;
    std::unique_ptr<App> app;

    LogFixture() {
      app = std::make_unique<App>(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
      app->settings()->setWorkerThreads(1);
      app->document()->newDocument(int(gridType_c::GT_BRICKS));
      app->shapes()->addShape();
    }

    /* Pelikan Burr, its stored results gone */
    void loadBurr(void) {
      QVERIFY(app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
      app->layout()->setWorkspace(LayoutController::Solver);
      app->document()->editResults([](puzzle_c & p) { p.getProblem(0)->removeAllSolutions(); });
      solver()->resetOptions();
      solver()->selectProblem(0);
    }
    bool solve(bool disassemble) {
      solver()->setDisassemble(disassemble);
      solver()->start();
      return solver()->solving() && QTest::qWaitFor([&] { return !solver()->solving(); }, kTimeout);
    }

    LogController * log(void) const { return app->log(); }
    SolverController * solver(void) const { return app->solver(); }
    const std::deque<LogEntry> & entries(void) const { return log()->log().entries(); }
    const LogEntry & last(void) const { return entries().back(); }
    QString text(void) const { return QString::fromStdString(last().text); }

    /* the newest entry with these words */
    const LogEntry * entry(const char * words) const {
      for (auto it = entries().rbegin(); it != entries().rend(); ++it)
        if (it->text.find(words) != std::string::npos)
          return &*it;
      return nullptr;
    }
    static QString detail(const LogEntry * e, const char * name) {
      if (e)
        for (const btui::LogDetail & d : e->details)
          if (d.name == name)
            return QString::fromStdString(d.value);
      return {};
    }
    /* everything, for a failure's message */
    QByteArray all(void) const {
      QString out = QStringLiteral("the log:\n");
      for (const LogEntry & e : entries())
        out += QString::fromStdString(btui::logEntryText(e, "")) + QLatin1Char('\n');
      return out.toUtf8();
    }
  };
}

void TestLog::startsWithTheProgramAndThePuzzle() {
  LogFixture f;
  QVERIFY(QString::fromStdString(f.entries().front().text).contains(QStringLiteral("started")));
  QCOMPARE(f.entries().front().category, LogCategory::File);
  QVERIFY(QString::fromStdString(f.entries().front().text).endsWith(QStringLiteral("started with a new Brick puzzle")));
  const LogEntry * e = f.entry("New Brick puzzle");
  QVERIFY2(e, f.all());
  QCOMPARE(e->category, LogCategory::File);
}

void TestLog::anEditSaysWhatItChanged() {
  LogFixture f;
  const size_t before = f.entries().size();
  f.app->shapes()->addShape();
  QCOMPARE(f.entries().size(), before + 1);
  QCOMPARE(f.last().category, LogCategory::Entities);
  QVERIFY2(f.text().contains(QStringLiteral("S2")), f.all());

  f.app->shapes()->renameShape(1, QStringLiteral("Key"));
  QVERIFY2(f.text().contains(QStringLiteral("Key")), f.all());
  f.app->shapes()->deleteShape(1);
  QVERIFY2(f.text().contains(QStringLiteral("S2")) && f.text().contains(QStringLiteral("deleted")), f.all());
  // what is no edit leaves nothing
  const size_t now = f.entries().size();
  f.app->shapes()->select(0);
  QCOMPARE(f.entries().size(), now);
}

void TestLog::aStrokeIsOneEntry() {
  LogFixture f;
  EditorController * e = f.app->editor();
  e->setTool(EditorController::Fixed);
  const size_t before = f.entries().size();
  QVERIFY(e->press(0, 1, false, Qt::NoModifier));
  e->dragTo(1, 1);
  e->dragTo(2, 1);
  e->release();
  QCOMPARE(f.entries().size(), before + 1);
  QCOMPARE(f.text(), QStringLiteral("S1: +3 fixed voxels (Default) at (0, 1, 0), (1, 1, 0), (2, 1, 0)"));
}

void TestLog::oneUndoStepIsOneEntry() {
  // the clicks that count a piece up are one undo step, so one entry
  LogFixture f;
  f.app->shapes()->addShape();
  f.app->puzzle()->newProblem();
  const size_t before = f.entries().size();
  f.app->puzzle()->stepPiece(1, 1);
  const size_t first = f.entries().size();
  QCOMPARE(first, before + 1);
  const auto step = f.app->document()->session().currentStep();
  f.app->puzzle()->stepPiece(1, 1);
  if (f.app->document()->session().currentStep() == step) {
    QCOMPARE(f.entries().size(), first);
    QVERIFY2(f.text().contains(QLatin1Char('2')), f.all());
    // and down again: still that step, and it says what came and went
    const QString up = f.text();
    f.app->puzzle()->stepPiece(1, -1);
    f.app->puzzle()->stepPiece(1, -1);
    QCOMPARE(f.entries().size(), first);
    QVERIFY2(f.text().endsWith(QStringLiteral(", and back")) && f.text() != up, f.all());
  } else
    QCOMPARE(f.entries().size(), first + 1);
}

void TestLog::undoAndRedoNameTheEdit() {
  LogFixture f;
  f.app->shapes()->addShape();
  f.app->shapes()->renameShape(1, QStringLiteral("Key"));
  const unsigned long long rename = f.last().id;
  const QString what = f.text();

  f.app->document()->undo();
  QCOMPARE(f.text(), QStringLiteral("Undo: ") + what);
  QVERIFY(f.log()->log().find(rename)->undone);
  f.app->document()->undo();
  QVERIFY2(f.text().startsWith(QStringLiteral("Undo: ")) && f.text().contains(QStringLiteral("S2")), f.all());

  f.app->document()->redo();
  QVERIFY2(f.text().startsWith(QStringLiteral("Redo: ")), f.all());
  QVERIFY(f.log()->log().find(rename)->undone);
  f.app->document()->redo();
  QCOMPARE(f.text(), QStringLiteral("Redo: ") + what);
  QVERIFY(!f.log()->log().find(rename)->undone);
}

void TestLog::anUndoDuringAStrokeSaysSo() {
  LogFixture f;
  EditorController * e = f.app->editor();
  QVERIFY(e->press(0, 0, false, Qt::NoModifier));
  e->dragTo(1, 0);
  f.app->document()->undo();
  QCOMPARE(f.text(), QStringLiteral("Undo: the stroke being painted"));
  const size_t n = f.entries().size();
  e->release();
  QCOMPARE(f.entries().size(), n);                       // nothing left to log
  // and the next edit is told from the puzzle as it is now
  QVERIFY(e->press(2, 2, false, Qt::NoModifier));
  e->release();
  QCOMPARE(f.text(), QStringLiteral("S1: +1 fixed voxel (Default) at (2, 2, 0)"));
}

void TestLog::aRedoDuringAStrokeLogsTheStroke() {
  // it ends the stroke, which is an edit of its own: nothing is left to do again
  LogFixture f;
  f.app->shapes()->addShape();
  const unsigned long long added = f.last().id;
  f.app->shapes()->select(0);
  EditorController * e = f.app->editor();
  QVERIFY(e->press(0, 0, false, Qt::NoModifier));
  e->release();
  f.app->document()->undo();
  const size_t n = f.entries().size();
  QVERIFY(e->press(1, 1, false, Qt::NoModifier));
  f.app->document()->redo();
  e->release();
  QCOMPARE(f.entries().size(), n + 1);
  QCOMPARE(f.text(), QStringLiteral("S1: +1 fixed voxel (Default) at (1, 1, 0)"));
  QVERIFY2(!f.log()->log().find(added)->undone, f.all());
  // and it is the edit an undo takes back
  const unsigned long long stroke = f.last().id;
  f.app->document()->undo();
  QCOMPARE(f.text(), QStringLiteral("Undo: S1: +1 fixed voxel (Default) at (1, 1, 0)"));
  QVERIFY(f.log()->log().find(stroke)->undone);
}

void TestLog::problemEditsArePuzzleEntries() {
  LogFixture f;
  f.app->shapes()->addShape();
  f.app->puzzle()->newProblem();
  QCOMPARE(f.last().category, LogCategory::Puzzle);
  const int problem = f.app->document()->session().puzzle().getNumberOfProblems() - 1;
  f.app->puzzle()->selectProblem(problem);
  f.app->puzzle()->setResult(0);
  QCOMPARE(f.last().category, LogCategory::Puzzle);
  QVERIFY2(f.text().contains(QStringLiteral("S1")), f.all());
  f.app->puzzle()->setCount(1, 3);
  QVERIFY2(f.text().contains(QStringLiteral("S2")) && f.text().contains(QLatin1Char('3')), f.all());
  f.app->puzzle()->renameProblem(problem, QStringLiteral("Hard"));
  QVERIFY2(f.text().contains(QStringLiteral("Hard")), f.all());
}

void TestLog::aRunLeavesItsSettingsAndItsOutcome() {
  LogFixture f;
  f.loadBurr();
  QVERIFY(f.solve(false));
  const LogEntry * started = f.entry("started on P1");
  QVERIFY2(started, f.all());
  QCOMPARE(started->category, LogCategory::Solver);
  // the puzzle, the problem and every setting
  QVERIFY2(LogFixture::detail(started, "File").endsWith(QStringLiteral("PelikanBurr.xmpuzzle")), f.all());
  QVERIFY2(LogFixture::detail(started, "Problem").startsWith(QStringLiteral("P1")), f.all());
  QVERIFY2(!LogFixture::detail(started, "Limit").isEmpty(), f.all());
  QVERIFY2(LogFixture::detail(started, "Outcome").startsWith(QStringLiteral("finished")), f.all());
  QVERIFY(started->details.size() >= 8);
  const LogEntry * ended = f.entry("finished");
  QVERIFY2(ended && ended->id > started->id, f.all());
  QVERIFY2(QString::fromStdString(ended->text).contains(QStringLiteral("12")), f.all());
  QCOMPARE(ended->level, LogLevel::Info);

  // the next one has a number of its own
  QVERIFY(f.solve(true));
  QVERIFY2(f.entry("Search 2 started on P1"), f.all());
}

void TestLog::aStoppedRunSaysSo() {
  LogFixture f;
  f.loadBurr();
  f.solver()->setDisassemble(true);
  f.solver()->start();
  QVERIFY(f.solver()->solving());
  f.solver()->stop();
  QVERIFY(QTest::qWaitFor([&] { return !f.solver()->solving(); }, kTimeout));
  QVERIFY2(f.entry("told to stop"), f.all());
  // stopped, or done in the moment before it heard
  QVERIFY2(f.entry("Search 1 stopped") || f.entry("Search 1 finished"), f.all());
}

void TestLog::anAnalysisIsLogged() {
  LogFixture f;
  f.loadBurr();
  QVERIFY(f.solve(false));
  f.solver()->analyse(QStringLiteral("all"));
  QVERIFY(QTest::qWaitFor([&] { return !f.app->document()->busy(); }, kTimeout));
  QVERIFY2(f.entry("Analysis 1 started"), f.all());
  QVERIFY2(f.entry("12 of 12 analysed"), f.all());
}

void TestLog::removedSolutionsAreNoUndoStep() {
  LogFixture f;
  f.loadBurr();
  QVERIFY(f.solve(false));
  QVERIFY(f.log()->permanentChange().isEmpty());
  f.solver()->removeSolutions(int(btui::RemoveKind::All));
  QCOMPARE(f.last().category, LogCategory::Solver);
  QCOMPARE(f.text(), QStringLiteral("12 solutions removed from P1"));
  // an undo now would not bring them back, and the log can say why
  QCOMPARE(f.log()->permanentChange(), f.text());
  // an edit made since is what an undo takes back
  f.app->shapes()->addShape();
  QVERIFY(f.log()->permanentChange().isEmpty());
  f.app->document()->undo();
  QVERIFY(!f.log()->permanentChange().isEmpty());
}

void TestLog::filesAreLogged() {
  LogFixture f;
  const QString path = f.dir.filePath(QStringLiteral("x.xmpuzzle"));
  f.app->document()->saveAsFile(QUrl::fromLocalFile(path));
  QCOMPARE(f.last().category, LogCategory::File);
  QVERIFY2(f.text().contains(QStringLiteral("x.xmpuzzle")), f.all());
  QVERIFY(f.app->document()->loadPath(path));
  QVERIFY2(f.entry("Opened x.xmpuzzle"), f.all());
  QVERIFY(!f.app->document()->loadPath(f.dir.filePath(QStringLiteral("gone.xmpuzzle"))));
  const LogEntry * e = f.entry("gone.xmpuzzle");
  QVERIFY2(e && e->level == LogLevel::Error, f.all());
  // one entry, with the message box's words
  QCOMPARE(e->id, f.last().id);
  QVERIFY2(!LogFixture::detail(e, "Message").isEmpty(), f.all());
}

void TestLog::aFileThatCannotBeDroppedIsLogged() {
  LogFixture f;
  f.app->document()->dropFiles({ QUrl::fromLocalFile(f.dir.filePath(QStringLiteral("gone.txt"))) });
  QVERIFY2(f.text().startsWith(QStringLiteral("Not a BurrTools puzzle: “gone.txt” cannot be opened.")), f.all());
  QCOMPARE(f.last().level, LogLevel::Warning);
  QCOMPARE(f.last().category, LogCategory::Messages);
}

void TestLog::exportsAreLogged() {
  LogFixture f;
  emit f.app->stl()->exported(QStringLiteral("a.stl"));
  QCOMPARE(f.text(), QStringLiteral("STL exported"));
  QCOMPARE(LogFixture::detail(&f.last(), "File"), QStringLiteral("a.stl"));
  emit f.app->puzzleCad()->exported(QStringLiteral("a.scad"));
  QCOMPARE(f.text(), QStringLiteral("puzzlecad file exported"));
  QCOMPARE(LogFixture::detail(&f.last(), "File"), QStringLiteral("a.scad"));
  emit f.app->puzzleCad()->failed(QStringLiteral("no"));
  QCOMPARE(f.text(), QStringLiteral("puzzlecad export failed: no"));
  QCOMPARE(f.last().level, LogLevel::Error);
  emit f.app->images()->finished(3, QStringLiteral("a001.png"));
  QCOMPARE(f.text(), QStringLiteral("3 images exported"));
  QCOMPARE(f.last().level, LogLevel::Info);
  emit f.app->stl()->failed(QStringLiteral("the disk is full"));
  QCOMPARE(f.text(), QStringLiteral("STL export failed: the disk is full"));
  QCOMPARE(f.last().level, LogLevel::Error);
  emit f.app->images()->failed(QStringLiteral("no"));
  QCOMPARE(f.text(), QStringLiteral("Image export failed: no"));
  QCOMPARE(f.last().level, LogLevel::Error);
  QCOMPARE(f.last().category, LogCategory::File);
}

void TestLog::aFailedExportIsOneLine() {
  LogFixture f;
  const QString image = QStringLiteral("Could not write the image to\n/x/a001.png\n\nCheck that the path exists and is writable.");
  emit f.app->images()->failed(image);
  QCOMPARE(f.text(), QStringLiteral("Image export failed: Could not write the image to"));
  QCOMPARE(LogFixture::detail(&f.last(), "Message"), image);
  const QString stl = QStringLiteral("a.stl: the disk is full\nb.stl: the disk is full");
  emit f.app->stl()->failed(stl);
  QCOMPARE(f.text(), QStringLiteral("STL export failed: a.stl: the disk is full"));
  QCOMPARE(LogFixture::detail(&f.last(), "Message"), stl);
  // one line is all there is to say
  emit f.app->stl()->failed(QStringLiteral("the disk is full"));
  QVERIFY(f.last().details.empty());
}

void TestLog::whatIsRefusedIsAWarning() {
  LogFixture f;
  f.loadBurr();
  f.solver()->setDisassemble(true);
  f.solver()->start();
  QVERIFY(f.solver()->solving());
  f.app->shapes()->addShape();
  const LogEntry * e = f.entry("Stop the solver first");
  QVERIFY2(e, f.all());
  QCOMPARE(e->level, LogLevel::Warning);
  QCOMPARE(QString::fromStdString(e->source), LogController::refusedSource());
  QVERIFY(QTest::qWaitFor([&] { return !f.solver()->solving(); }, kTimeout));
}

void TestLog::anInternalErrorIsAnError() {
  LogFixture f;
  f.log()->internalError(assert_exception("1 + 1 == 3"), QStringLiteral("rescue.xmpuzzle"));
  QCOMPARE(f.last().level, LogLevel::Error);
  QCOMPARE(f.last().category, LogCategory::Messages);
  QCOMPARE(LogFixture::detail(&f.last(), "Check"), QStringLiteral("1 + 1 == 3"));
  QVERIFY(LogFixture::detail(&f.last(), "Where").contains(QStringLiteral("test_log.cpp")));
  QCOMPARE(LogFixture::detail(&f.last(), "Rescue copy"), QStringLiteral("rescue.xmpuzzle"));
}

void TestLog::qtsWarningsAreLogged() {
  LogFixture f;
  LogController::captureQtMessages();
  QTest::ignoreMessage(QtWarningMsg, "a warning of Qt's");
  qWarning("a warning of Qt's");
  // from any thread, so in the next turn of the event loop
  QCoreApplication::sendPostedEvents();
  QCOMPARE(f.text(), QStringLiteral("a warning of Qt's"));
  QCOMPARE(f.last().level, LogLevel::Warning);
  QCOMPARE(f.last().category, LogCategory::Messages);
}

void TestLog::theInputLogWatchesOnlyWhatThereIs() {
  QTest::failOnWarning(QRegularExpression(QStringLiteral("InputLog")));
  LogFixture f;
  QVERIFY(f.app->inputLog()->watches().size() > 60);
  for (const InputLog::Watch & w : f.app->inputLog()->watches()) {
    QVERIFY(!w.name.isEmpty());
    w.value();
  }
}

void TestLog::countersCountAndKeepTheWorst() {
  LogFixture f;
  const auto count = [&](LogCategory c) { return f.log()->categories()->value(int(c), QStringLiteral("count")).toInt(); };
  const auto worst = [&](LogCategory c) { return f.log()->categories()->value(int(c), QStringLiteral("worst")).toInt(); };
  const int entities = count(LogCategory::Entities);
  const int total = f.log()->total();
  f.app->shapes()->addShape();
  QCOMPARE(count(LogCategory::Entities), entities + 1);
  QCOMPARE(f.log()->total(), total + 1);
  QCOMPARE(worst(LogCategory::Messages), int(LogController::Info));

  logEvent(LogCategory::Messages, QStringLiteral("w"), {}, LogLevel::Warning);
  QCOMPARE(worst(LogCategory::Messages), int(LogController::Warning));
  logEvent(LogCategory::Messages, QStringLiteral("e"), {}, LogLevel::Error);
  logEvent(LogCategory::Messages, QStringLiteral("i"));
  QCOMPARE(worst(LogCategory::Messages), int(LogController::Error));
  QCOMPARE(f.log()->warnings(), 1);
  QCOMPARE(f.log()->errors(), 1);
  // the counters stay whatever the panel shows
  f.log()->pickCategory(int(LogCategory::Solver), false);
  QCOMPARE(count(LogCategory::Entities), entities + 1);
}

void TestLog::categoriesFilter() {
  LogFixture f;
  LogController * log = f.log();
  const int entities = int(LogCategory::Entities), files = int(LogCategory::File);
  const auto shown = [&](int c) { return log->categories()->value(c, QStringLiteral("shown")).toBool(); };
  f.app->shapes()->addShape();
  QCOMPARE(log->entries()->count(), log->total());

  log->pickCategory(entities, false);
  QCOMPARE(log->entries()->count(), 2);
  QVERIFY(shown(entities) && !shown(files) && !log->allCategories());
  log->pickCategory(files, true);
  QCOMPARE(log->entries()->count(), log->total());      // nothing in the others yet
  QVERIFY(shown(entities) && shown(files) && !log->allCategories());
  log->pickCategory(entities, true);
  QVERIFY(!shown(entities));
  // new entries that do not pass stay out of the list
  const int rows = log->entries()->count();
  f.app->shapes()->addShape();
  QCOMPARE(log->entries()->count(), rows);
  log->pickCategory(files, false);
  QVERIFY(log->allCategories());                         // the only one, picked again
  QCOMPARE(log->entries()->count(), log->total());

  // the status bar's counter: opens on it, and closes again
  log->showCategory(entities);
  QVERIFY(log->isOpen() && !log->allCategories() && shown(entities));
  log->showCategory(files);
  QVERIFY(log->isOpen() && shown(files) && !shown(entities));
  log->showCategory(files);
  QVERIFY(!log->isOpen());
}

void TestLog::theSearchFilters() {
  LogFixture f;
  LogController * log = f.log();
  f.app->shapes()->addShape();
  f.app->shapes()->renameShape(0, QStringLiteral("Überbau"));
  log->setSearch(QStringLiteral("überbau"));
  QCOMPARE(log->entries()->count(), 1);
  log->setSearch(QStringLiteral("überbau nowhere"));
  QCOMPARE(log->entries()->count(), 0);
  log->setSearch(QString());
  QCOMPARE(log->entries()->count(), log->total());

  logEvent(LogCategory::Messages, QStringLiteral("w"), {}, LogLevel::Warning);
  log->setProblemsOnly(true);
  QCOMPARE(log->entries()->count(), 1);
  log->setProblemsOnly(false);
}

void TestLog::theSelectedEntryIsShownInFull() {
  LogFixture f;
  LogController * log = f.log();
  QCOMPARE(log->selectedRow(), -1);
  QVERIFY(!log->hasSelection());
  const int id = logEvent(LogCategory::Solver, QStringLiteral("Search 9 started"), { { QStringLiteral("Limit"), QStringLiteral("100") } });
  log->selectRow(log->entries()->count() - 1);
  QCOMPARE(log->selectedText(), QStringLiteral("Search 9 started"));
  const auto value = [&](const QString & name) {
    for (int i = 0; i < log->details()->count(); i++)
      if (log->details()->value(i, QStringLiteral("name")).toString() == name)
        return log->details()->value(i, QStringLiteral("value")).toString();
    return QString();
  };
  QCOMPARE(value(QStringLiteral("Limit")), QStringLiteral("100"));
  QCOMPARE(value(QStringLiteral("Category")), QStringLiteral("Solver"));
  // what is added to it later shows too
  logDetail(id, QStringLiteral("Outcome"), QStringLiteral("finished"));
  QCOMPARE(value(QStringLiteral("Outcome")), QStringLiteral("finished"));
}

void TestLog::theSelectionStaysOnItsEntry() {
  LogFixture f;
  LogController * log = f.log();
  f.app->shapes()->addShape();
  const QString text = f.text();
  log->selectRow(log->entries()->count() - 1);
  f.app->shapes()->addShape();
  logEvent(LogCategory::Messages, QStringLiteral("more"));
  QCOMPARE(log->selectedText(), text);
  log->pickCategory(int(LogCategory::Entities), false);
  QCOMPARE(log->selectedRow(), 1);
  // filtered out it is still the selected one, in no row
  log->pickCategory(int(LogCategory::File), false);
  QCOMPARE(log->selectedRow(), -1);
  QCOMPARE(log->selectedText(), text);
}

void TestLog::escapeGoesStepByStep() {
  LogFixture f;
  LogController * log = f.log();
  log->showCategory(int(LogCategory::File));
  log->setSearch(QStringLiteral("x"));
  log->escape();
  QVERIFY(log->search().isEmpty() && !log->allCategories() && log->isOpen());
  log->escape();
  QVERIFY(log->allCategories() && log->isOpen());
  log->escape();
  QVERIFY(!log->isOpen());
}

void TestLog::copiesAsText() {
  LogFixture f;
  LogController * log = f.log();
  QVERIFY(!log->copySelected());
  logEvent(LogCategory::Solver, QStringLiteral("Search 9 started"), { { QStringLiteral("Limit"), QStringLiteral("100") } });
  log->selectRow(log->entries()->count() - 1);
  QVERIFY(log->copySelected());
  const QString one = QGuiApplication::clipboard()->text();
  QVERIFY2(one.contains(QStringLiteral("Search 9 started")) && one.contains(QStringLiteral("Limit")) && one.contains(QStringLiteral("100")),
           qPrintable(one));
  QVERIFY(log->copyShown());
  QVERIFY(QGuiApplication::clipboard()->text().contains(QStringLiteral("started\n")) ||
          QGuiApplication::clipboard()->text().size() > one.size());
}

void TestLog::theListFollowsTheLog() {
  // the rows as the log's changes tell them, checked as Qt's views read them
  LogFixture f;
  LogController * log = f.log();
  QAbstractItemModelTester tester(log->entries(), QAbstractItemModelTester::FailureReportingMode::QtTest);
  const auto verifyRows = [&] {
    int row = 0;
    for (const LogEntry & e : f.entries()) {
      if (!log->log().matches(e, log->entries()->filter()))
        continue;
      const LogEntry * shown = log->entries()->entryAt(row++);
      QVERIFY(shown && shown->id == e.id);
    }
    QCOMPARE(log->entries()->count(), row);
  };
  f.app->shapes()->addShape();
  const int id = logEvent(LogCategory::Solver, QStringLiteral("Search 9 started"));
  logEvent(LogCategory::Messages, QStringLiteral("a"));
  logEvent(LogCategory::Messages, QStringLiteral("a"));     // counted, no row
  verifyRows();
  log->setSearch(QStringLiteral("finished"));
  QCOMPARE(log->entries()->count(), 0);
  logDetail(id, QStringLiteral("Outcome"), QStringLiteral("finished"));
  QCOMPARE(log->entries()->count(), 1);                     // it passes now, between the others
  log->amend(id, [](LogEntry & e) { e.details.clear(); });
  QCOMPARE(log->entries()->count(), 0);                     // ... and no longer
  log->setSearch(QString());
  verifyRows();
  log->discard(id);
  verifyRows();
}

void TestLog::aFullLogKeepsItsListAndSelection() {
  LogFixture f;
  LogController * log = f.log();
  const auto fill = [&](int n) {
    for (int i = 0; i < n; i++)
      logEvent(LogCategory::Solver, QStringLiteral("entry %1").arg(i));
  };
  fill(int(btui::EventLog::defaultCapacity) - log->entries()->count());
  QCOMPARE(log->entries()->count(), int(btui::EventLog::defaultCapacity));
  const int total = log->total();
  log->selectRow(log->entries()->count() - 1);
  const QString last = log->selectedText();
  fill(1);                                                  // the oldest tenth goes
  QCOMPARE(log->entries()->count(), int(f.entries().size()));
  QVERIFY(f.entries().size() < btui::EventLog::defaultCapacity);
  QCOMPARE(log->total(), total + 1);                        // what happened, not what is kept
  QCOMPARE(log->selectedText(), last);
  QCOMPARE(log->selectedRow(), log->entries()->count() - 2);
  // the selected one gone: none is
  log->selectRow(0);
  fill(int(btui::EventLog::defaultCapacity) / 10 + 1);
  QVERIFY(!log->hasSelection() && log->details()->count() == 0);
}

// --- inputs, on a window of its own ---------------------------------------------------

namespace {

  /* a window with nothing in it, and an input's events to it; what the
   * program does meanwhile is the test's to do */
  struct InputFixture : LogFixture {
    QQuickWindow window;
    QPointF at{ 50, 50 };

    InputFixture() {
      window.resize(200, 200);
      app->inputLog()->flush();
    }
    void mouse(QEvent::Type type, QPointF p) {
      const bool up = type == QEvent::MouseButtonRelease;
      QMouseEvent e(type, p, p, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(&window, &e);
    }
    void press(void) { mouse(QEvent::MouseButtonPress, at); }
    void release(void) {
      mouse(QEvent::MouseButtonRelease, at);
      app->inputLog()->flush();
    }
    void click(const std::function<void()> & does) {
      press();
      does();
      release();
    }
    int inputs(void) const { return log()->categories()->value(int(LogCategory::Input), QStringLiteral("count")).toInt(); }
  };
}

void TestLog::whatAnInputDidTakesItsDetails() {
  InputFixture f;
  const size_t n = f.entries().size();
  const int inputs = f.inputs();
  f.app->editor()->setMirror(0);
  f.click([&] {
    f.app->shapes()->addShape();
    f.app->editor()->setMirror(1);
  });
  // one line: the edit, by the click, and what else the click changed
  QCOMPARE(f.entries().size(), n + 1);
  QCOMPARE(f.inputs(), inputs + 1);
  QCOMPARE(f.last().category, LogCategory::Entities);
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Click"));
  QCOMPARE(LogFixture::detail(&f.last(), "Also"), QStringLiteral("Mirror: off → X"));
  // with nothing done, on nothing: no line; and the next edit is not the click's
  f.click([] {});
  QCOMPARE(f.entries().size(), n + 1);
  f.app->shapes()->addShape();
  QVERIFY2(f.last().source.empty() && !f.last().byInput, f.all());
}

void TestLog::whatEndsByItselfNamesNoInput() {
  // a search and an analysis that end while a button is held
  InputFixture f;
  f.loadBurr();
  f.app->inputLog()->flush();
  const int inputs = f.inputs();
  const auto endsDuringAPress = [&](const char * words) {
    f.press();
    QVERIFY(QTest::qWaitFor([&] { return !f.app->document()->busy(); }, kTimeout));
    f.release();
    const LogEntry * e = f.entry(words);
    QVERIFY2(e, f.all());
    QVERIFY2(e->source.empty() && !e->byInput, f.all());
    QCOMPARE(f.inputs(), inputs);
  };
  f.solver()->setDisassemble(false);
  f.solver()->start();
  QVERIFY(f.solver()->solving());
  endsDuringAPress("Search 1 finished");
  f.solver()->analyse(QStringLiteral("all"));
  QVERIFY(f.app->document()->busy());
  endsDuringAPress("Analysis 1 finished");
  // what the input itself does is still its
  f.click([&] { f.app->shapes()->addShape(); });
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Click"));
}

void TestLog::theSameRefusalAgainIsCounted() {
  InputFixture f;
  const int inputs = f.inputs();
  f.click([&] { f.log()->refused(QStringLiteral("Stop the solver first")); });
  const size_t n = f.entries().size();
  f.click([&] { f.log()->refused(QStringLiteral("Stop the solver first")); });
  f.click([&] { f.log()->refused(QStringLiteral("Stop the solver first")); });
  QCOMPARE(f.entries().size(), n);
  QCOMPARE(f.last().repeat, 3);
  QCOMPARE(f.last().level, LogLevel::Warning);
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Click"));
  QCOMPARE(f.inputs(), inputs + 3);
}

void TestLog::anErrorNamesTheInput() {
  InputFixture f;
  f.click([&] { f.log()->internalError(assert_exception("1 + 1 == 3"), QString()); });
  QCOMPARE(f.last().level, LogLevel::Error);
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Click"));
  QVERIFY(LogFixture::detail(&f.last(), "Where").contains(QStringLiteral("test_log.cpp")));
  QVERIFY(!LogFixture::detail(&f.last(), "Rescue copy").isEmpty());
}

void TestLog::aSecondInputTakesOverTheEditItAddsTo() {
  // two clicks that are one undo step: one entry, the last click's
  InputFixture f;
  f.app->shapes()->addShape();
  f.app->puzzle()->newProblem();
  f.click([&] { f.app->puzzle()->stepPiece(1, 1); });
  const size_t n = f.entries().size();
  const auto step = f.app->document()->session().currentStep();
  f.press();
  f.app->puzzle()->stepPiece(1, 1);
  QCOMPARE(f.app->document()->session().currentStep(), step);
  f.mouse(QEvent::MouseMove, f.at + QPointF(30, 0));
  f.release();
  QCOMPARE(f.entries().size(), n);
  QCOMPARE(f.last().category, LogCategory::Puzzle);
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Drag"));
  QVERIFY(f.last().byInput);
}

void TestLog::theWheelDuringADragIsPartOfIt() {
  InputFixture f;
  const size_t n = f.entries().size();
  f.press();
  f.mouse(QEvent::MouseMove, f.at + QPointF(20, 0));
  QWheelEvent wheel(f.at, f.at, {}, { 0, 120 }, Qt::LeftButton, Qt::NoModifier, Qt::NoScrollPhase, false);
  QCoreApplication::sendEvent(&f.window, &wheel);
  f.app->shapes()->addShape();
  f.release();
  QCOMPARE(f.entries().size(), n + 1);
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Drag"));
  // alone it is an input, and logged only for what it did
  QCoreApplication::sendEvent(&f.window, &wheel);
  f.app->inputLog()->flush();
  QCOMPARE(f.entries().size(), n + 1);
  QCoreApplication::sendEvent(&f.window, &wheel);
  f.app->shapes()->addShape();
  f.app->inputLog()->flush();
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Wheel"));
}

void TestLog::aTouchIsAnInput() {
  InputFixture f;
  const std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice());
  const auto touch = [&](QEvent::Type type, QEventPoint::State state) {
    QTouchEvent e(type, screen.get(), Qt::NoModifier, { QEventPoint(1, state, f.at, f.at) });
    // to the filter alone: Qt Quick would ask the device for the point
    QVERIFY(!f.app->inputLog()->eventFilter(&f.window, &e));
  };
  touch(QEvent::TouchBegin, QEventPoint::Pressed);
  f.app->shapes()->addShape();
  touch(QEvent::TouchEnd, QEventPoint::Released);
  f.app->inputLog()->flush();
  QVERIFY2(f.text().startsWith(QStringLiteral("Shape S2 added")), f.all());
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Touch"));
}

void TestLog::theSystemsMenuIsAnInput() {
  // macOS's menu bar: a command, and no key or click seen before it
  InputFixture f;
  f.app->shapes()->addShape();
  f.app->commands()->trigger(QStringLiteral("edit.undo"));
  f.app->inputLog()->flush();
  QVERIFY2(f.text().startsWith(QStringLiteral("Undo: Shape S2 added")), f.all());
  QCOMPARE(QString::fromStdString(f.last().source), QStringLiteral("Menu · Undo"));
}

void TestLog::aShortcutNobodyTookNamesItsCommand() {
  // macOS: Undo's menu item is off, and nothing tells of the key
  InputFixture f;
  f.app->document()->newDocument(int(gridType_c::GT_BRICKS));
  const auto key = [&](int k, Qt::KeyboardModifiers m, const QString & text) {
    QKeyEvent e(QEvent::KeyPress, k, m, text);
    QCoreApplication::sendEvent(&f.window, &e);
    f.app->inputLog()->flush();
  };
  key(Qt::Key_Z, Qt::ControlModifier, QString());
  QVERIFY2(f.text().endsWith(QStringLiteral(" · Undo")), f.all());
  QCOMPARE(QString::fromStdString(f.last().effectText), QStringLiteral("no effect: nothing to undo"));
  // one that is no command's
  key(Qt::Key_F9, Qt::NoModifier, QString());
  QCOMPARE(f.text(), QStringLiteral("F9"));
  QCOMPARE(QString::fromStdString(f.last().effectText), QStringLiteral("no effect: not a shortcut here"));
}

void TestLog::theLogKeepsUp() {
  /* What the log adds to an edit and to a click has to go unnoticed: far
   * less than a frame, on a puzzle bigger than people make -- 60 shapes of
   * 20 x 20 x 20. Each the best of several, the machine's own pauses aside. */
  InputFixture f;
  f.app->document()->editStructure(0, [](puzzle_c & p) {
    for (int s = 0; s < 60; s++) {
      voxel_c * v = p.getShape(p.addShape(20, 20, 20));
      v->skipRecalcBoundingBox(true);
      for (unsigned i = 0; i < v->getXYZ(); i += 1 + unsigned(s % 3))
        v->setState(i, voxel_c::VX_FILLED);
      v->skipRecalcBoundingBox(false);
    }
    return true;
  });
  const puzzle_c & p = f.app->document()->session().puzzle();
  const auto best = [](const auto & what) {
    qint64 ns = std::numeric_limits<qint64>::max();
    for (int i = 0; i < 9; i++) {
      QElapsedTimer t;
      t.start();
      what();
      ns = std::min(ns, t.nsecsElapsed());
    }
    return double(ns) / 1e6;
  };
  const btui::PuzzleDigest before = btui::digestOf(p);
  f.app->document()->editStructure(1, [](puzzle_c & q) {
    q.getShape(1)->setState(3, voxel_c::VX_EMPTY);
    return true;
  });
  bool any = false;
  const double edit = best([&] { any = btui::diffOf(before, btui::digestOf(p, &before)).any(); });
  QVERIFY(any);
  const double click = best([&] { f.click([] {}); });
  qInfo("the log's part of an edit that may have changed any of 60 shapes of 20^3: %.2f ms; of a click: %.3f ms", edit, click);
  VERIFY_BUDGET(edit, 8.0);
  VERIFY_BUDGET(click, 2.0);
}
