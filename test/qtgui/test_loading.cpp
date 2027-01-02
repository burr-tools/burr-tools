#include "test_loading.h"

#include "../../src/qtgui/app.h"
#include "../../src/qtgui/coloursmodel.h"
#include "../../src/qtgui/commandcontroller.h"
#include "../../src/qtgui/documentcontroller.h"
#include "../../src/qtgui/editorcontroller.h"
#include "../../src/qtgui/inspectorcontroller.h"
#include "../../src/qtgui/layoutcontroller.h"
#include "../../src/qtgui/puzzlecontroller.h"
#include "../../src/qtgui/settingscontroller.h"
#include "../../src/qtgui/shapesmodel.h"
#include "../../src/qtgui/solvercontroller.h"
#include "../../src/qtgui/statuscontroller.h"
#include "../../src/qtgui/toolscontroller.h"

#include "../../src/lib/problem.h"
#include "../../src/lib/puzzle.h"
#include "../../src/lib/voxel.h"
#include "../../src/tools/gzstream.h"
#include "../../src/tools/xml.h"

#include <QAbstractItemModelTester>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <functional>
#include <iterator>
#include <memory>
#include <sstream>

namespace {

  const QString kSolvable = QStringLiteral("examples/PelikanBurr.xmpuzzle");
  const QString kManyProblems = QStringLiteral("examples/PiecesOfEight.xmpuzzle");   // six, 97 solutions
  const QString kManySolutions = QStringLiteral("examples/SolidSixPieceBurrs.xmpuzzle");   // 314
  const QString kWait = QStringLiteral("Wait until the file is read");

  // the whole puzzle as it would be saved
  std::string textOf(const puzzle_c & p) {
    std::ostringstream s;
    p.save(s);
    return s.str();
  }

  std::string textOfFile(const QString & file) {
    auto in = openGzFile(file.toStdString());
    return in ? std::string(std::istreambuf_iterator<char>(*in), {}) : std::string();
  }

  void write(const QString & file, const std::string & text) {
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text.data(), qint64(text.size()));
  }

  /* PelikanBurr with its solution last, and in front of it enough with a
   * shorter disassembly for several batches */
  std::string withTheBestLast(void) {
    std::string text = textOfFile(kSolvable);
    const std::string begin = "<solution asmNum=\"9\">", close = "</solution>";
    const size_t at = text.find(begin), end = text.find(close, at) + close.size();
    const std::string best = text.substr(at, end - at);
    std::string lesser = best;
    const size_t second = lesser.find("<state>", lesser.find("</state>"));
    lesser.erase(second, lesser.find("</state>", second) + 8 - second);
    std::string all;
    for (int n = 1; n <= 100; n++)
      all += "<solution asmNum=\"" + std::to_string(n) + "\">" + lesser.substr(begin.size());
    all += "<solution asmNum=\"200\">" + best.substr(begin.size());
    return text.replace(at, end - at, all);
  }

  struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<App> app;

    Fixture() {
      app = std::make_unique<App>(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
      app->settings()->setWorkerThreads(2);
    }

    DocumentController * doc(void) const { return app->document(); }
    SolverController * solver(void) const { return app->solver(); }
    const puzzle_c & puzzle(void) const { return doc()->session().puzzle(); }

    // every file stages from here on, and nothing of one is put in but by step()
    void hold(void) {
      doc()->setStageFromForTesting(0);
      doc()->holdLoadingForTesting(true);
    }

    // one thing after the other until `there`, or the end of the file
    bool step(const std::function<bool()> & there) {
      return QTest::qWaitFor([&] {
        if (!there() && doc()->readOnly())
          doc()->loadStepForTesting();
        return there() || !doc()->readOnly();
      }, 20000) && there();
    }

    bool finish(void) {
      doc()->holdLoadingForTesting(false);
      return QTest::qWaitFor([&] { return !doc()->readOnly(); }, 60000);
    }

    unsigned int solutions(void) const {
      unsigned int n = 0;
      for (unsigned int k = 0; k < puzzle().getNumberOfProblems(); k++)
        n += puzzle().getProblem(k)->getNumberOfSavedSolutions();
      return n;
    }
  };
}

/* PR 216 review: a solve started while another file was being opened on a
 * thread went on in a document that was then replaced under it. */
void TestLoading::nothingStartsWhileAFileOpensOverASolvablePuzzle() {
  Fixture f;
  QVERIFY(f.doc()->loadPath(kSolvable));
  f.app->layout()->setWorkspace(LayoutController::Solver);
  f.solver()->selectProblem(0);
  QVERIFY(f.solver()->canStart());
  QVERIFY(f.solver()->canManage());
  QVERIFY(f.solver()->canMovements());
  // an open tree lets go of the document that is about to go
  f.solver()->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(!f.solver()->explorer().isEmpty());

  f.hold();
  QSignalSpy refused(f.doc(), &DocumentController::busyRefused);
  QVERIFY(f.doc()->loadPath(kManyProblems));
  QVERIFY(f.doc()->readOnly());
  QVERIFY(!f.doc()->reading());                                    // still the one before
  QCOMPARE(f.doc()->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
  QVERIFY(f.solver()->explorer().isEmpty());

  // the buttons, and what they do if pressed all the same
  QVERIFY(!f.solver()->canPrepare());
  QVERIFY(!f.solver()->canStart());
  QVERIFY(!f.solver()->canContinue());
  QVERIFY(!f.solver()->canManage());
  QVERIFY(!f.solver()->canAnalyse());
  QVERIFY(!f.solver()->canMovements());
  const std::string before = textOf(f.puzzle());
  for (const auto & run : { &SolverController::start, &SolverController::prepare, &SolverController::resume }) {
    refused.clear();
    (f.solver()->*run)();
    QVERIFY(!f.solver()->solving());
    QCOMPARE(refused.count(), 1);
    QCOMPARE(refused.first().first().toString(), kWait);
  }
  f.solver()->analyse(QStringLiteral("all"));
  QVERIFY(!f.solver()->analysing());
  f.solver()->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(f.solver()->explorer().isEmpty());
  f.solver()->removeSolutions(4);
  f.solver()->deleteDisassembly(true);
  QCOMPARE(textOf(f.puzzle()), before);

  // nor once the new one shows
  QVERIFY(f.step([&] { return f.puzzle().getNumberOfProblems() > 0 && f.doc()->reading(); }));
  QCOMPARE(f.doc()->fileName(), QStringLiteral("PiecesOfEight.xmpuzzle"));
  QVERIFY(!f.solver()->canStart());
  f.solver()->start();
  QVERIFY(!f.solver()->solving());

  // and at the end it does
  QVERIFY(f.finish());
  f.solver()->selectProblem(0);
  QVERIFY(f.solver()->canStart());
  f.solver()->start();
  QVERIFY(f.solver()->solving());
  f.solver()->stopAndWait();
}

void TestLoading::thePuzzleFillsUpReadOnlyAndIsWholeAtTheEnd() {
  btui::DocumentSession whole;
  QVERIFY(whole.load(kManyProblems.toStdString()).ok);

  Fixture f;
  f.app->layout()->setWorkspace(LayoutController::Solver);
  RowsModel * problems = f.app->puzzle()->problems();
  RowsModel * rows = f.solver()->solutions();
  QAbstractItemModelTester problemsTester(problems, QAbstractItemModelTester::FailureReportingMode::QtTest);
  QAbstractItemModelTester rowsTester(rows, QAbstractItemModelTester::FailureReportingMode::QtTest);
  f.hold();
  QSignalSpy replaced(f.doc(), &DocumentController::documentReplaced);
  QSignalSpy appended(f.doc(), &DocumentController::problemsAppended);
  QSignalSpy finished(f.doc(), &DocumentController::loadFinished);
  QSignalSpy flashed(f.doc(), &DocumentController::flashRequested);
  QSignalSpy busy(f.doc(), &DocumentController::busyChanged);
  QVERIFY(f.doc()->loadPath(kManyProblems));
  QVERIFY(f.doc()->busy());
  QCOMPARE(busy.count(), 1);

  // the shapes first, no problem yet: not "make one"
  QVERIFY(f.step([&] { return f.doc()->reading(); }));
  QCOMPARE(replaced.count(), 1);
  QCOMPARE(f.app->shapes()->count(), int(whole.puzzle().getNumberOfShapes()));
  QCOMPARE(f.puzzle().getNumberOfProblems(), 0u);
  QCOMPARE(f.solver()->emptyState(), int(SolverController::Reading));

  // then a problem at a time, the lists following
  int seen = 0;
  while (f.doc()->readOnly()) {
    const unsigned int next = f.puzzle().getNumberOfProblems() + 1;
    if (!f.step([&] { return f.puzzle().getNumberOfProblems() >= next; }))
      break;
    seen++;
    QCOMPARE(problems->count(), int(next));
    QCOMPARE(f.solver()->problem(), 0);            // the first: it stays while others come
    QCOMPARE(f.app->puzzle()->problem(), 0);
    QVERIFY(!f.doc()->modified());
    QVERIFY(f.doc()->loadProgress() >= 0 && f.doc()->loadProgress() <= 1);
  }
  QCOMPARE(seen, 6);
  QCOMPARE(appended.count(), 6);
  QVERIFY(f.finish());
  QCOMPARE(finished.count(), 1);
  QCOMPARE(replaced.count(), 1);
  QCOMPARE(busy.count(), 2);
  QVERIFY(!f.doc()->busy());
  QCOMPARE(f.doc()->loadProgress(), 1.0);
  QVERIFY(!f.doc()->incomplete());

  // what the whole reading gives, and nothing to undo or save
  QCOMPARE(textOf(f.puzzle()), textOf(whole.puzzle()));
  QVERIFY(!f.doc()->modified());
  QVERIFY(!f.doc()->canUndo());
  QCOMPARE(rows->count(), f.solver()->shownCount());
  QCOMPARE(f.solver()->savedCount(), 6);
  for (int k = 0; k < problems->count(); k++)
    QCOMPARE(problems->value(k, QStringLiteral("solutions")).toInt(),
             int(whole.puzzle().getProblem(unsigned(k))->getNumberOfSavedSolutions()));
  QCOMPARE(flashed.count(), 1);
  QCOMPARE(flashed.first().first().toString(), QStringLiteral("97 solutions read"));

  // an ordinary document from here on
  f.app->shapes()->addShape();
  QVERIFY(f.doc()->modified());
  QVERIFY(f.doc()->canUndo());
  f.doc()->undo();
  QVERIFY(!f.doc()->modified());
}

void TestLoading::noEditGetsThroughWhileItIsRead_data() {
  QTest::addColumn<int>("edit");
  int n = 0;
  for (const char * name : { "add a shape", "duplicate a shape", "delete a shape", "move a shape", "rename a shape",
                             "weigh a shape", "size of a shape", "inspector task", "add a colour", "new problem",
                             "duplicate a problem", "delete a problem", "move a problem", "rename a problem",
                             "result", "piece count", "piece range", "one of each", "remove all pieces", "new group",
                             "colour rule", "rotation", "play and bevel", "undo", "redo", "comment", "convert",
                             "import assemblies", "save", "save as" })
    QTest::newRow(name) << n++;
}

void TestLoading::noEditGetsThroughWhileItIsRead() {
  QFETCH(int, edit);
  static std::unique_ptr<Fixture> f;                      // one half-read puzzle for all of them
  static std::string before;
  if (edit == 0) {
    f = std::make_unique<Fixture>();
    QFile::copy(kManyProblems, f->dir.filePath(QStringLiteral("copy.xmpuzzle")));
    f->hold();
    QVERIFY(f->doc()->loadPath(f->dir.filePath(QStringLiteral("copy.xmpuzzle"))));
    QVERIFY(f->step([&] { return f->puzzle().getNumberOfProblems() >= 3; }));
    before = textOf(f->puzzle());
  }
  QVERIFY(f && f->doc()->reading());
  const std::string file = textOfFile(f->dir.filePath(QStringLiteral("copy.xmpuzzle")));
  App & a = *f->app;
  a.shapes()->select(1);
  a.puzzle()->selectProblem(1);
  QSignalSpy refused(a.document(), &DocumentController::busyRefused);
  QSignalSpy edited(a.document(), &DocumentController::puzzleEdited);
  QSignalSpy asked(a.document(), &DocumentController::solutionsWarningRequested);
  QSignalSpy dropAsked(a.puzzle(), &PuzzleController::rotationDropRequested);
  switch (edit) {
    case 0: a.shapes()->addShape(); break;
    case 1: a.shapes()->duplicateShape(1); break;
    case 2: a.shapes()->requestDelete(1); break;
    case 3: a.shapes()->moveShape(1, 0); break;
    case 4: a.shapes()->renameShape(1, QStringLiteral("other")); break;
    case 5: a.shapes()->changeWeight(1, 1); break;
    case 6: a.editor()->setSize(0, a.editor()->size(0) + 1); break;
    case 7:
      for (int t = 0; t < 60; t++)
        a.inspector()->run(t);
      break;
    case 8: a.colours()->addColour(); a.colours()->chooseColour(QColor(Qt::red)); break;
    case 9: a.puzzle()->newProblem(); break;
    case 10: a.puzzle()->duplicateProblem(1); break;
    case 11: a.puzzle()->deleteProblem(1); break;
    case 12: a.puzzle()->moveProblem(1, 0); break;
    case 13: a.puzzle()->renameProblem(1, QStringLiteral("other")); break;
    case 14: a.puzzle()->setResult(1); break;
    case 15: a.puzzle()->stepPiece(1, 1); break;
    case 16: a.puzzle()->setRange(1, 0, 3); break;
    case 17: a.puzzle()->addOneOfEach(); break;
    case 18: a.puzzle()->removeAllPieces(); break;
    case 19: a.puzzle()->newGroup(1); break;
    case 20: a.puzzle()->toggleRule(1, 1); break;
    case 21: a.puzzle()->setRotation(true); break;
    case 22: a.puzzle()->setRotationModel(0.3, 0.1); break;
    case 23: a.document()->undo(); a.commands()->trigger(QStringLiteral("edit.undo")); break;
    case 24: a.document()->redo(); a.commands()->trigger(QStringLiteral("edit.redo")); break;
    case 25: a.document()->setComment(QStringLiteral("other")); break;
    case 26: a.document()->convertTo(gridType_c::GT_SPHERES); break;
    case 27: a.tools()->importAssemblies({ { QStringLiteral("destination"), QStringLiteral("new") } }); break;
    case 28: a.document()->save(); break;
    case 29: a.document()->saveAsFile(QUrl::fromLocalFile(f->dir.filePath(QStringLiteral("as.xmpuzzle")))); break;
  }
  QCOMPARE(textOf(f->puzzle()), before);
  QCOMPARE(edited.count(), 0);
  QCOMPARE(asked.count(), 0);                    // no question about what is then refused
  QCOMPARE(dropAsked.count(), 0);
  // said, but where there is nothing to do at all
  if (edit != 20 && edit != 7)
    QVERIFY(refused.count() >= 1);
  for (const auto & r : refused)
    QCOMPARE(r.first().toString(), kWait);
  QVERIFY(!a.document()->modified());
  QCOMPARE(textOfFile(f->dir.filePath(QStringLiteral("copy.xmpuzzle"))), file);
  QVERIFY(!QFile::exists(f->dir.filePath(QStringLiteral("as.xmpuzzle"))));
  // the menus say so, and leave what looks or replaces
  for (const char * key : { "edit.undo", "edit.redo", "edit.comment", "file.save", "file.saveAs", "file.convert" })
    QVERIFY2(!a.commands()->isEnabled(QString::fromLatin1(key)), key);
  for (const char * key : { "file.new", "file.open", "file.quit", "export.image", "view.home" })
    QVERIFY2(a.commands()->isEnabled(QString::fromLatin1(key)), key);

  if (edit == 29)
    f.reset();                                   // closed half read: the reading stops with it
}

void TestLoading::theSolverTakesItsOptionsFromTheSolutionsOnceTheyAreIn() {
  // PelikanBurr's solution was found with the disassembly
  Fixture f;
  f.app->layout()->setWorkspace(LayoutController::Solver);
  f.hold();
  QVERIFY(f.doc()->loadPath(kSolvable));
  QVERIFY(f.step([&] { return f.puzzle().getNumberOfProblems() == 1; }));
  QCOMPARE(f.solutions(), 0u);
  QCOMPARE(f.solver()->emptyState(), int(SolverController::Reading));
  f.solver()->setOptionsOpen(true);
  QVERIFY(f.finish());
  QVERIFY(f.solver()->disassemble());
  QCOMPARE(f.solver()->shownCount(), 1);
  QCOMPARE(f.solver()->selectedRow(), 0);
  QCOMPARE(f.solver()->playerState(), int(SolverController::Playable));
  QCOMPARE(f.solver()->emptyState(), int(SolverController::NotEmpty));
}

void TestLoading::optionsChosenWhileItIsReadStay() {
  Fixture f;
  f.app->layout()->setWorkspace(LayoutController::Solver);
  f.hold();
  QVERIFY(f.doc()->loadPath(kSolvable));
  QVERIFY(f.step([&] { return f.puzzle().getNumberOfProblems() == 1; }));
  // looking is allowed, and so is choosing how to solve it later
  f.solver()->setDisassemble(!f.solver()->disassemble());
  f.solver()->setDisassemble(false);
  f.solver()->setLimit(7);
  QVERIFY(f.finish());
  QVERIFY(!f.solver()->disassemble());
  QCOMPARE(f.solver()->limit(), 7);
}

void TestLoading::theSolverEndsOnTheSolutionOneReadAtOnceSelects_data() {
  QTest::addColumn<int>("clicks");               // on the Number column
  QTest::addColumn<bool>("away");                // another workspace is shown as the reading ends
  QTest::newRow("by level") << 0 << false;
  QTest::newRow("by level, away") << 0 << true;
  QTest::newRow("by number, last first") << 2 << false;
}

void TestLoading::theSolverEndsOnTheSolutionOneReadAtOnceSelects() {
  QFETCH(int, clicks);
  QFETCH(bool, away);
  Fixture f;
  const QString file = f.dir.filePath(QStringLiteral("best.xmpuzzle"));
  write(file, withTheBestLast());
  f.app->layout()->setWorkspace(LayoutController::Solver);
  QVERIFY(f.doc()->loadPath(kSolvable));         // solutions to sort
  for (int i = 0; i < clicks; i++)
    f.solver()->clickSort(int(btui::ListKey::Number));
  f.hold();
  QVERIFY(f.doc()->loadPath(file));
  QVERIFY(f.step([&] { return f.doc()->reading() && f.solutions() > 0; }));
  QVERIFY(f.solutions() < 101u);
  QTRY_VERIFY(f.solver()->shownCount() > 0);
  QCOMPARE(f.solver()->selectedRow(), 0);
  QVERIFY(f.solver()->selectedNumber() != 201);
  if (away)
    f.app->layout()->setWorkspace(LayoutController::Puzzle);
  QVERIFY(f.finish());
  f.app->layout()->setWorkspace(LayoutController::Solver);
  QCOMPARE(f.solver()->shownCount(), 101);
  QCOMPARE(f.solver()->selectedRow(), 0);
  QCOMPARE(f.solver()->selectedNumber(), 201);

  // the same file read at once
  f.doc()->setStageFromForTesting(1e12);
  QVERIFY(f.doc()->loadPath(file));
  QVERIFY(!f.doc()->readOnly());
  QCOMPARE(f.solver()->selectedRow(), 0);
  QCOMPARE(f.solver()->selectedNumber(), 201);
}

void TestLoading::aSolutionChosenWhileItIsReadStays() {
  // the first row too, selected before it is chosen and the best of those read so far
  for (const int row : { 0, 3 }) {
    Fixture f;
    const QString file = f.dir.filePath(QStringLiteral("best.xmpuzzle"));
    write(file, withTheBestLast());
    f.app->layout()->setWorkspace(LayoutController::Solver);
    f.hold();
    QVERIFY(f.doc()->loadPath(file));
    QVERIFY(f.step([&] { return f.solutions() > 0; }));
    QVERIFY(f.solutions() < 101u);
    QTRY_VERIFY(f.solver()->shownCount() > row);
    f.solver()->selectRow(row);
    const int number = f.solver()->selectedNumber();
    QVERIFY(f.finish());
    QCOMPARE(f.solver()->selectedNumber(), number);
    QCOMPARE(f.solver()->selectedRow(), row + 1);       // below the best
  }
}

void TestLoading::aVersion3FileShowsWholeWithItsSettings() {
  // nothing of it shows before all of it can: its pieces' play and bevel are there from the first look
  const QString file = QStringLiteral("test/data/turning-disassembly.xmpuzzle");
  Fixture whole;
  whole.app->layout()->setWorkspace(LayoutController::Solver);
  QVERIFY(whole.doc()->loadPath(file));
  QVERIFY(!whole.doc()->readOnly());
  QVERIFY(whole.solver()->rotates());

  Fixture f;
  f.app->layout()->setWorkspace(LayoutController::Solver);
  QVERIFY(f.doc()->loadPath(kSolvable));
  f.hold();
  QVERIFY(f.doc()->loadPath(file));
  QVERIFY(f.doc()->readOnly() && !f.doc()->reading());
  QCOMPARE(f.doc()->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
  QVERIFY(f.step([&] { return f.doc()->reading(); }));
  QCOMPARE(textOf(f.puzzle()), textOf(whole.puzzle()));
  const auto same = [&] {
    QCOMPARE(f.solver()->problem(), 0);
    QVERIFY(f.solver()->rotates());
    QCOMPARE(f.solver()->rotationSearch(), whole.solver()->rotationSearch());
    QCOMPARE(f.solver()->disassemble(), whole.solver()->disassemble());
    QCOMPARE(f.solver()->shownCount(), whole.solver()->shownCount());
    QCOMPARE(f.solver()->selectedNumber(), whole.solver()->selectedNumber());
  };
  same();
  f.solver()->setLimit(7);                       // an option chosen before the end takes nothing away
  QVERIFY(f.finish());
  same();
  QVERIFY(!f.doc()->modified() && !f.doc()->incomplete());
}

void TestLoading::anotherDocumentStopsTheReading() {
  for (const bool shown : { false, true }) {
    Fixture f;
    QVERIFY(f.doc()->loadPath(kSolvable));
    f.app->layout()->setWorkspace(LayoutController::Solver);
    f.hold();
    const auto half = [&](const QString & file) {
      return f.doc()->loadPath(file) && (!shown || f.step([&] { return f.doc()->reading() && f.solutions() > 0; })) &&
             f.doc()->reading() == shown;
    };

    // a new one
    QVERIFY(half(kManySolutions));
    QSignalSpy question(f.doc(), &DocumentController::confirmDiscardRequested);
    f.doc()->requestNew();
    f.doc()->newDocument(gridType_c::GT_SPHERES);
    QVERIFY(!f.doc()->readOnly() && !f.doc()->busy());
    QCOMPARE(f.doc()->gridTypeName(), QStringLiteral("Spheres"));
    QCOMPARE(f.solver()->problem(), -1);

    // a small one, read whole: the solver may start in it at once
    QVERIFY(half(kManySolutions));
    f.doc()->setStageFromForTesting(1e12);
    f.doc()->openFile(QUrl::fromLocalFile(QFileInfo(kSolvable).absoluteFilePath()));
    QVERIFY(!f.doc()->readOnly());
    QCOMPARE(f.doc()->fileName(), QStringLiteral("PelikanBurr.xmpuzzle"));
    f.solver()->selectProblem(0);
    QVERIFY(f.solver()->canStart());
    f.doc()->setStageFromForTesting(0);

    // another large one: the half-read document is gone at once, every view with it
    QVERIFY(half(kManySolutions));
    QSignalSpy replaced(f.doc(), &DocumentController::documentReplaced);
    f.doc()->openFile(QUrl::fromLocalFile(QFileInfo(kManyProblems).absoluteFilePath()));
    QVERIFY(f.doc()->readOnly() && !f.doc()->reading());
    QCOMPARE(replaced.count(), shown ? 1 : 0);
    if (shown)
      QCOMPARE(f.app->shapes()->count(), int(f.puzzle().getNumberOfShapes()));
    QVERIFY(f.finish());
    QCOMPARE(f.doc()->fileName(), QStringLiteral("PiecesOfEight.xmpuzzle"));
    QCOMPARE(f.solutions(), 97u);

    // one that cannot be opened stops nothing
    f.doc()->holdLoadingForTesting(true);
    QVERIFY(half(kManySolutions));
    QVERIFY(!f.doc()->loadPath(QStringLiteral("examples/nope.xmpuzzle")));
    QVERIFY(f.doc()->readOnly());
    QVERIFY(f.finish());
    QCOMPARE(f.solutions(), 314u);
    QCOMPARE(question.count(), 0);               // nothing of it is the user's
  }
}

void TestLoading::quittingWhileItIsReadAsksNothing() {
  Fixture f;
  // unsaved work, let go for the file being opened
  f.app->shapes()->addShape();
  QVERIFY(f.doc()->modified());
  f.hold();
  QVERIFY(f.doc()->loadPath(kManySolutions));
  QSignalSpy question(f.doc(), &DocumentController::confirmDiscardRequested);
  QSignalSpy quit(f.doc(), &DocumentController::quitApproved);
  f.doc()->requestQuit();
  QCOMPARE(question.count(), 0);
  QCOMPARE(quit.count(), 1);
  QVERIFY(f.step([&] { return f.solutions() > 0; }));
  f.doc()->requestQuit();
  QCOMPARE(question.count(), 0);
  QCOMPARE(quit.count(), 2);
}

void TestLoading::aFileCutShortIsKeptButNotSavedOver() {
  Fixture f;
  const QString file = f.dir.filePath(QStringLiteral("cut.xmpuzzle"));
  std::string text = textOfFile(kManyProblems);
  text.resize(text.size() * 3 / 4);
  write(file, text);
  f.doc()->setStageFromForTesting(0);
  QSignalSpy messages(f.doc(), &DocumentController::messageRequested);
  QSignalSpy refused(f.doc(), &DocumentController::busyRefused);
  QVERIFY(f.doc()->loadPath(file));
  QVERIFY(QTest::qWaitFor([&] { return !f.doc()->readOnly(); }, 20000));

  // what was read, and what is wrong with it
  QVERIFY(f.doc()->incomplete());
  QVERIFY(f.puzzle().getNumberOfProblems() >= 1);
  QVERIFY(messages.count() >= 1);
  QVERIFY(messages.first().at(1).toString().contains(QStringLiteral("read only in part")));
  QVERIFY(f.doc()->windowTitle().contains(QStringLiteral("cut (incomplete)")));

  // Save never replaces the file, nor does Save as to it
  f.doc()->save();
  QCOMPARE(refused.count(), 1);
  QVERIFY(refused.first().first().toString().contains(QStringLiteral("Save as")));
  messages.clear();
  f.doc()->saveAsFile(QUrl::fromLocalFile(file));
  QCOMPARE(messages.count(), 1);
  QVERIFY(messages.first().at(1).toString().contains(QStringLiteral("Choose another file")));
  QCOMPARE(textOfFile(file), text);
  QVERIFY(f.doc()->incomplete());

  // it can be edited; unsaved, closing it offers another file
  f.app->shapes()->addShape();
  QVERIFY(f.doc()->modified());
  QSignalSpy saveAs(f.doc(), &DocumentController::saveAsRequested);
  QSignalSpy quit(f.doc(), &DocumentController::quitApproved);
  f.doc()->requestQuit();
  f.doc()->resolveDiscard(DocumentController::Save);
  QCOMPARE(saveAs.count(), 1);
  QCOMPARE(quit.count(), 0);
  const QString other = f.dir.filePath(QStringLiteral("rest.xmpuzzle"));
  f.doc()->saveAsFile(QUrl::fromLocalFile(other));
  QCOMPARE(quit.count(), 1);
  QVERIFY(QFile::exists(other));

  // an ordinary document then
  QVERIFY(!f.doc()->incomplete());
  QVERIFY(!f.doc()->windowTitle().contains(QStringLiteral("incomplete")));
  btui::DocumentSession again;
  QVERIFY(again.load(other.toStdString()).ok);
  QCOMPARE(textOf(again.puzzle()), textOf(f.puzzle()));
}

void TestLoading::aFileThatDoesNotOpenLeavesTheDocumentAsItWas() {
  Fixture f;
  QVERIFY(f.doc()->loadPath(kSolvable));
  f.app->shapes()->addShape();
  const std::string before = textOf(f.puzzle());
  const QString file = f.dir.filePath(QStringLiteral("none.xmpuzzle"));
  write(file, "<?xml version=\"1.0\"?>\n<puzzle version=\"2\">\n<gridType type=\"0\"/>\n<shapes><voxel");
  f.hold();
  QSignalSpy messages(f.doc(), &DocumentController::messageRequested);
  QSignalSpy replaced(f.doc(), &DocumentController::documentReplaced);
  QVERIFY(f.doc()->loadPath(file));
  QVERIFY(f.doc()->readOnly());
  QVERIFY(!f.doc()->canUndo());
  QVERIFY(f.finish());
  QCOMPARE(messages.count(), 1);
  QCOMPARE(replaced.count(), 0);
  QCOMPARE(textOf(f.puzzle()), before);
  QVERIFY(f.doc()->modified());
  QVERIFY(!f.doc()->incomplete());
  QVERIFY(f.doc()->canUndo());                   // its own steps are still there
  f.doc()->undo();
  QVERIFY(!f.doc()->modified());
}

void TestLoading::aSolutionThatDoesNotReadIsLeftOut() {
  Fixture f;
  const QString file = f.dir.filePath(QStringLiteral("broken.xmpuzzle"));
  std::string text = textOfFile(kManySolutions);
  const size_t at = text.find("<assembly>");
  QVERIFY(at != std::string::npos);
  text.insert(at + 10, "q");
  write(file, text);
  f.doc()->setStageFromForTesting(0);
  QSignalSpy messages(f.doc(), &DocumentController::messageRequested);
  QVERIFY(f.doc()->loadPath(file));
  QVERIFY(QTest::qWaitFor([&] { return !f.doc()->readOnly(); }, 20000));
  QVERIFY(!f.doc()->incomplete());
  QCOMPARE(f.solutions(), 313u);
  QVERIFY(messages.count() >= 1);
  QVERIFY(messages.first().at(1).toString().startsWith(
    QStringLiteral("1 solution in the file could not be read and was left out.")));
}

void TestLoading::theFilesOfTheCommandLineWaitForEachOther() {
  // the first is broken from the start: the second is opened, the third not tried
  Fixture f;
  const QString file = f.dir.filePath(QStringLiteral("none.xmpuzzle"));
  write(file, "<?xml version=\"1.0\"?>\n<puzzle version=\"2\"><shapes><voxel");
  f.doc()->setStageFromForTesting(0);
  QSignalSpy done(f.doc(), &DocumentController::startupFilesLoaded);
  f.doc()->setStartupFiles({ file, kManySolutions, kSolvable });
  f.doc()->loadStartupFiles();
  QCOMPARE(f.doc()->fileName(), QStringLiteral("SolidSixPieceBurrs.xmpuzzle"));   // shown when the window is made
  QVERIFY(QTest::qWaitFor([&] { return done.count() > 0; }, 20000));
  QVERIFY(f.doc()->startupFileLoaded());
  QVERIFY(!f.doc()->readOnly());
  QCOMPARE(f.solutions(), 314u);
  QTest::qWait(150);
  QCOMPARE(done.count(), 1);
  QCOMPARE(f.doc()->fileName(), QStringLiteral("SolidSixPieceBurrs.xmpuzzle"));

  // another document asked for meanwhile: no further file replaces it
  Fixture g;
  g.hold();
  QSignalSpy gone(g.doc(), &DocumentController::startupFilesLoaded);
  g.doc()->setStartupFiles({ file, kSolvable });
  g.doc()->loadStartupFiles();
  QVERIFY(g.doc()->readOnly());
  QCOMPARE(gone.count(), 0);
  g.doc()->newDocument(gridType_c::GT_SPHERES);
  QCOMPARE(gone.count(), 1);
  g.doc()->holdLoadingForTesting(false);
  QTest::qWait(150);
  QVERIFY(g.doc()->fileName().isEmpty());
  QCOMPARE(g.doc()->gridTypeName(), QStringLiteral("Spheres"));
}

void TestLoading::theStatusBarSaysWhyNothingCanBeChanged() {
  Fixture f;
  f.hold();
  QVERIFY(f.doc()->loadPath(kManySolutions));
  const auto text = [&] { return f.app->status()->plainText(); };
  QVERIFY2(text().contains(QStringLiteral("Opening SolidSixPieceBurrs.xmpuzzle")), qPrintable(text()));
  QVERIFY(f.step([&] { return f.solutions() > 0; }));
  for (const auto w : { LayoutController::Entities, LayoutController::Puzzle, LayoutController::Solver }) {
    f.app->layout()->setWorkspace(w);
    QVERIFY2(text().contains(QStringLiteral("read only until all of it is in")), qPrintable(text()));
  }
  // a key pressed all the same: why, for a moment
  f.app->commands()->trigger(QStringLiteral("file.save"));
  QCOMPARE(text(), kWait);
  QVERIFY(f.finish());
  f.app->status()->endFlash();
  QVERIFY(!text().contains(QStringLiteral("read only")));
}
