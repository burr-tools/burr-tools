/* Qt Test cases for the Solver workspace: runs through SolverController, the
 * document's busy gate while a solve reads the puzzle, the list's filter and
 * sort, Manage, the background analysis, the player, the keys, the piece
 * display and the Movements explorer.
 */
#include "test_solver.h"

#include "app.h"
#include "layoutcontroller.h"
#include "movementscontroller.h"
#include "puzzlecontroller.h"
#include "settingscontroller.h"
#include "solvercontroller.h"
#include "statuscontroller.h"
#include "stlexportcontroller.h"
#include "theme.h"
#include "viewportcontroller.h"

#include "../../src/lib/assembly.h"
#include "../../src/lib/disassembly.h"
#include "../../src/lib/gridtype.h"
#include "../../src/lib/problem.h"
#include "../../src/lib/puzzle.h"
#include "../../src/lib/rotationtables.h"
#include "../../src/lib/solution.h"
#include "../../src/lib/voxel.h"
#include "../../src/tools/xml.h"
#include "../../src/uicore/problemlist.h"
#include "../../src/uicore/solver.h"

#include <QAbstractItemModelTester>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace {

  constexpr int kSolveTimeout = 60000;

  /* the explorer's search, on its worker, has ended */
  bool settled(MovementsController * m) {
    return QTest::qWaitFor([&] { return !m->busy(); }, kSolveTimeout);
  }

  /* an App in the Solver workspace on Pelikan Burr, its stored results gone */
  struct SolverFixture {
    QTemporaryDir dir;
    std::unique_ptr<App> app;

    explicit SolverFixture(bool clear = true) {
      app = std::make_unique<App>(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
      app->settings()->setWorkerThreads(1);
      if (!app->document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")))
        return;
      app->layout()->setWorkspace(LayoutController::Solver);
      if (clear) {
        app->document()->editResults([](puzzle_c & p) { p.getProblem(0)->removeAllSolutions(); });
        solver()->resetOptions();
        solver()->setDisassemble(false);
      }
      solver()->selectProblem(0);
    }

    SolverController * solver(void) const { return app->solver(); }
    const problem_c & problem(void) const { return *app->document()->session().puzzle().getProblem(0); }

    /* a run to its end, as the Start button does */
    bool solve(bool disassemble) {
      solver()->setDisassemble(disassemble);
      solver()->start();
      if (!solver()->solving())
        return false;
      return QTest::qWaitFor([&] { return !solver()->solving(); }, kSolveTimeout);
    }
  };
}

void TestSolver::aStoredResultOpensWithItsWayOfChecking() {
  // the file's solution was found with the disassembly: the list shows it so
  SolverFixture f(false);
  QVERIFY(f.solver()->disassemble());
  QCOMPARE(f.solver()->shownCount(), 1);
  QCOMPARE(f.solver()->runState(), int(SolverController::Finished));
  QCOMPARE(f.solver()->selectedRow(), 0);
  QCOMPARE(f.solver()->playerState(), int(SolverController::Playable));
  QVERIFY(f.solver()->totalMoves() > 0);
}

void TestSolver::aRunFindsTheSolutionsAndMarksTheFileUnsaved() {
  // AC-C19-04, J14
  SolverFixture f;
  QCOMPARE(f.solver()->emptyState(), int(SolverController::NeverRun));
  QVERIFY(f.solver()->canStart());
  QVERIFY(!f.solver()->canContinue());
  QVERIFY(f.solve(false));
  QCOMPARE(f.solver()->runState(), int(SolverController::Finished));
  QCOMPARE(f.solver()->savedCount(), 12);
  QCOMPARE(f.solver()->shownCount(), 12);
  QCOMPARE(f.solver()->assembliesText(), QStringLiteral("12"));
  QCOMPARE(f.solver()->solutionsText(), QStringLiteral("—"));      // Assemblies only
  QCOMPARE(f.solver()->progressText(), QStringLiteral("100.0 %"));
  QVERIFY(f.app->document()->modified());
  QVERIFY(!f.app->document()->busy());
  // results are not an undo step (overview/03)
  QVERIFY(!f.app->document()->canUndo());

  // Start again begins afresh; the disassembly keeps the one solution
  QVERIFY(f.solve(true));
  QCOMPARE(f.solver()->shownCount(), 1);
  QCOMPARE(f.solver()->solutionsText(), QStringLiteral("1"));
}

void TestSolver::theDocumentIsBusyWhileASolveRuns() {
  SolverFixture f;
  QSignalSpy busy(f.app->document(), &DocumentController::busyChanged);
  f.solver()->setDisassemble(true);
  f.solver()->start();
  QVERIFY(f.solver()->solving());
  QVERIFY(f.app->document()->busy());
  // nothing else may start meanwhile
  QVERIFY(!f.solver()->canStart());
  QVERIFY(!f.solver()->canPrepare());
  QVERIFY(!f.solver()->canManage());
  QVERIFY(QTest::qWaitFor([&] { return !f.solver()->solving(); }, kSolveTimeout));
  QVERIFY(!f.app->document()->busy());
  QCOMPARE(busy.count(), 2);
}

void TestSolver::nothingChangesThePuzzleWhileBusy() {
  // legacy threadStopped(): edits, strokes, undo, redo, New, Open, Save refuse
  SolverFixture f;
  DocumentController * d = f.app->document();
  QVERIFY(d->editStructure(0, [](puzzle_c & p) { p.getShape(0)->setName("renamed"); return true; }));
  QVERIFY(d->canUndo());
  QSignalSpy refused(d, &DocumentController::busyRefused);
  QSignalSpy newFile(d, &DocumentController::newFileTypeRequested);
  QSignalSpy saveAs(d, &DocumentController::saveAsRequested);
  d->setBusy(true);

  QVERIFY(!d->editStructure(0, [](puzzle_c & p) { p.getShape(0)->setName("again"); return true; }));
  QCOMPARE(QString::fromStdString(d->session().puzzle().getShape(0)->getName()), QStringLiteral("renamed"));
  d->beginStroke(puzzleHistory_c::AK_ENTITIES_GRID_PAINT, 0);
  QVERIFY(!d->strokeEdit(0, [](puzzle_c & p) { p.getShape(0)->setState(0, voxel_c::VX_EMPTY); return true; }));
  d->endStroke();
  d->undo();
  QCOMPARE(QString::fromStdString(d->session().puzzle().getShape(0)->getName()), QStringLiteral("renamed"));
  d->requestNew();
  QCOMPARE(newFile.count(), 0);
  d->requestSaveAs();
  QCOMPARE(saveAs.count(), 0);
  QVERIFY(!d->mayCostSolutions(true, [] {}));
  QVERIFY(refused.count() >= 6);
  QCOMPARE(refused.first().first().toString(), QStringLiteral("Stop the solver first"));

  // the solver's own results still go in
  d->editResults([](puzzle_c &) {});
  d->setBusy(false);
  QVERIFY(d->editStructure(0, [](puzzle_c & p) { p.getShape(0)->setName("again"); return true; }));
}

void TestSolver::theListShowsWhatComesApartWhenTheDisassemblyIsChecked() {
  // AC-C20-03
  SolverFixture f;
  QVERIFY(f.solve(false));
  QCOMPARE(f.solver()->shownCount(), 12);
  f.solver()->setDisassemble(true);
  QCOMPARE(f.solver()->shownCount(), 0);
  QCOMPARE(f.solver()->emptyState(), int(SolverController::NoneDisassemblable));
  QVERIFY(f.solver()->emptyText().contains(QStringLiteral("12 assemblies were found")));
  f.solver()->showAssemblies();
  QVERIFY(!f.solver()->disassemble());
  QCOMPARE(f.solver()->shownCount(), 12);
}

void TestSolver::theHeadersSortAndReverse() {
  SolverFixture f;
  QVERIFY(f.solve(false));
  RowsModel * rows = f.solver()->solutions();
  QCOMPARE(rows->value(0, QStringLiteral("number")).toInt(), 1);
  // Level and Moves wait for disassembly information; a click on them does nothing
  QVERIFY(!f.solver()->levelSortable());
  f.solver()->clickSort(int(btui::ListKey::Moves));
  QCOMPARE(f.solver()->sortKey(), int(btui::ListKey::Number));
  f.solver()->clickSort(int(btui::ListKey::Number));
  QVERIFY(f.solver()->sortDescending());       // it was the sort in effect, so it turns round
  QCOMPARE(rows->value(0, QStringLiteral("number")).toInt(), 12);
  // the selection is the same solution wherever it moved
  f.solver()->selectRow(0);
  const int number = f.solver()->selectedNumber();
  f.solver()->clickSort(int(btui::ListKey::Number));
  QCOMPARE(f.solver()->selectedNumber(), number);
  QCOMPARE(f.solver()->selectedRow(), 11);
}

void TestSolver::theHighestLevelComesFirstAndIsFollowed() {
  // a search that finds nothing for a long while: what it "finds" comes from here
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  QVERIFY(app.document()->loadPath(QStringLiteral("examples/Burr-Glar.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->setDisassemble(true);
  s->start();
  QVERIFY(QTest::qWaitFor([&] {
    return app.document()->session().puzzle().getProblem(0)->getSolveState() == SS_SOLVING;
  }, kSolveTimeout));
  QCOMPARE(s->shownCount(), 0);

  // a solution that takes `level` moves to its first piece, its pieces nowhere
  auto find = [&](int level) {
    app.document()->editResults([&](puzzle_c & p) {
      problem_c * pr = p.getProblem(0);
      auto * assembly = new assembly_c(p.getGridType());
      for (unsigned i = 0; i < pr->getNumberOfPieces(); i++)
        assembly->addNonPlacement();
      std::vector<state_c> states;
      for (int i = 0; i <= level; i++)
        states.emplace_back(1u);
      separation_c moves(std::unique_ptr<separation_c>(), std::unique_ptr<separation_c>(), { 0 });
      moves.addstates(std::move(states));
      pr->addSolution(assembly, new separationInfo_c(&moves));
    });
  };
  const auto level = [&] { return s->selectedLevel().toInt(); };
  find(3);
  QCOMPARE(s->sortKey(), int(btui::ListKey::Level));
  QVERIFY(s->sortDescending());
  QCOMPARE(level(), 3);
  find(2);                      // no better: it stays
  QCOMPARE(level(), 3);
  find(5);
  QCOMPARE(level(), 5);
  QCOMPARE(s->selectedRow(), 0);
  QCOMPARE(s->solutions()->value(2, QStringLiteral("level")).toString(), QStringLiteral("2"));

  // another one chosen: it stays, whatever is found
  s->selectRow(1);
  QCOMPARE(level(), 3);
  find(7);
  QCOMPARE(level(), 3);
  // the best one chosen again: it follows again, the list turned round too
  s->selectRow(0);
  s->clickSort(int(btui::ListKey::Level));
  QVERIFY(!s->sortDescending());
  QCOMPARE(level(), 7);
  find(9);
  QCOMPARE(level(), 9);
  QCOMPARE(s->selectedRow(), s->shownCount() - 1);
  // by number none is best: it stays
  s->clickSort(int(btui::ListKey::Number));
  find(11);
  QCOMPARE(level(), 9);

  // once the search is over the list may grow without moving the view
  s->clickSort(int(btui::ListKey::Level));
  s->selectRow(0);
  QCOMPARE(level(), 11);
  s->stopAndWait();
}

void TestSolver::theListAndTheSeeThroughWireframesAreRemembered() {
  QTemporaryDir dir;
  const QString rc = dir.filePath(QStringLiteral("s.rc")), legacy = dir.filePath(QStringLiteral("l.rc"));
  {
    App app(rc, legacy);
    QCOMPARE(app.solver()->view(), QStringLiteral("list"));
    QVERIFY(app.solver()->xray());
    app.solver()->setView(QStringLiteral("slider"));
    app.solver()->setXray(false);
  }
  App app(rc, legacy);
  QCOMPARE(app.solver()->view(), QStringLiteral("slider"));
  QVERIFY(!app.solver()->xray());
}

void TestSolver::removingIsNotAnUndoStepAndKeepsTheSelection() {
  // OQ-25, AC-C20-05
  SolverFixture f;
  QVERIFY(f.solve(false));
  f.solver()->selectRow(4);
  const int number = f.solver()->selectedNumber();
  QCOMPARE(f.solver()->removeCount(int(btui::RemoveKind::Before)), 4);
  QCOMPARE(f.solver()->removeCount(int(btui::RemoveKind::After)), 7);
  f.solver()->removeSolutions(int(btui::RemoveKind::Before));
  QCOMPARE(f.solver()->shownCount(), 8);
  QCOMPARE(f.solver()->selectedNumber(), number);
  QCOMPARE(f.solver()->selectedRow(), 0);
  QVERIFY(!f.app->document()->canUndo());
  QVERIFY(f.app->document()->modified());

  // At: the next one takes its place
  f.solver()->selectRow(2);
  const int next = f.solver()->solutions()->value(3, QStringLiteral("number")).toInt();
  f.solver()->removeSolutions(int(btui::RemoveKind::At));
  QCOMPARE(f.solver()->shownCount(), 7);
  QCOMPARE(f.solver()->selectedNumber(), next);

  f.solver()->removeSolutions(int(btui::RemoveKind::All));
  QCOMPARE(f.solver()->savedCount(), 0);
  QCOMPARE(f.solver()->selectedRow(), -1);
  QCOMPARE(f.solver()->playerState(), int(SolverController::NothingToPlay));
}

void TestSolver::theRemovePreviewMarksExactlyItsRows() {
  SolverFixture f;
  QVERIFY(f.solve(false));
  f.solver()->selectRow(9);
  f.solver()->setPreviewRemove(int(btui::RemoveKind::After));
  RowsModel * rows = f.solver()->solutions();
  int marked = 0;
  for (int r = 0; r < rows->count(); r++)
    if (rows->value(r, QStringLiteral("willDelete")).toBool()) {
      QVERIFY(r > 9);
      marked++;
    }
  QCOMPARE(marked, 2);
  f.solver()->setPreviewRemove(-1);
  for (int r = 0; r < rows->count(); r++)
    QVERIFY(!rows->value(r, QStringLiteral("willDelete")).toBool());
}

void TestSolver::analysingStoresDisassembliesInTheBackground() {
  // A A DA (OQ-25); "cannot be disassembled" marked (C20 DA column)
  SolverFixture f;
  QVERIFY(f.solve(false));
  QVERIFY(f.solver()->canAnalyse());
  f.solver()->analyse(QStringLiteral("all"));
  QVERIFY(f.solver()->analysing());
  QVERIFY(f.app->document()->busy());
  QVERIFY(!f.solver()->canManage());
  QVERIFY(QTest::qWaitFor([&] { return !f.solver()->analysing(); }, kSolveTimeout));
  QVERIFY(!f.app->document()->busy());
  int stored = 0, cannot = 0;
  RowsModel * rows = f.solver()->solutions();
  for (int r = 0; r < rows->count(); r++) {
    const int da = rows->value(r, QStringLiteral("da")).toInt();
    stored += da == int(btui::DaState::Stored) ? 1 : 0;
    cannot += da == int(btui::DaState::Cannot) ? 1 : 0;
  }
  QCOMPARE(stored, 1);
  QCOMPARE(cannot, 11);
  QVERIFY(f.solver()->levelSortable());
  // with the disassembly checked, the one that comes apart
  f.solver()->setDisassemble(true);
  QCOMPARE(f.solver()->shownCount(), 1);

  // D A DA keeps the assemblies, and the level (legacy removeDisassembly)
  f.solver()->setDisassemble(false);
  f.solver()->deleteDisassembly(true);
  QCOMPARE(f.solver()->savedCount(), 12);
  int levelOnly = 0;
  for (int r = 0; r < rows->count(); r++)
    levelOnly += rows->value(r, QStringLiteral("da")).toInt() == int(btui::DaState::LevelOnly) ? 1 : 0;
  QCOMPARE(levelOnly, 1);
}

void TestSolver::aSolveAddsRowsInPlaceAndSparesAHiddenList() {
  // a 5x8 domino tiling's 3,818 solutions with their disassemblies
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/dominoes-5x8.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->setDisassemble(true);
  s->setLimit(s->maxCount());
  RowsModel * rows = s->solutions();
  QAbstractItemModelTester tester(rows, QAbstractItemModelTester::FailureReportingMode::QtTest);

  // while another workspace shows, the polls leave the list unread; the end
  // of the run reads it once
  app.layout()->setWorkspace(LayoutController::Puzzle);
  s->start();
  QVERIFY(s->solving());
  // the start reads it once; a fast search has found some by then
  const int atStart = rows->count();
  while (s->solving()) {
    QCOMPARE(rows->count(), atStart);
    QTest::qWait(20);
  }
  QCOMPARE(rows->count(), 3818);
  app.layout()->setWorkspace(LayoutController::Solver);
  QCOMPARE(rows->count(), 3818);

  // shown and sorted by moves, best first: each read puts its new rows in
  // where they belong, Qt's model tester following every insertion
  s->clickSort(int(btui::ListKey::Moves));
  QCOMPARE(s->sortKey(), int(btui::ListKey::Moves));
  auto inOrder = [&] {
    for (int r = 1; r < rows->count(); r++) {
      const int m0 = rows->value(r - 1, QStringLiteral("moves")).toInt(), m1 = rows->value(r, QStringLiteral("moves")).toInt();
      const int n0 = rows->value(r - 1, QStringLiteral("number")).toInt(), n1 = rows->value(r, QStringLiteral("number")).toInt();
      if (m0 < m1 || (m0 == m1 && n0 > n1))
        return false;
    }
    return true;
  };
  QVERIFY(inOrder());
  QSignalSpy reset(rows, &QAbstractItemModel::modelReset);
  s->start();
  while (s->solving()) {
    QTest::qWait(20);
    QCOMPARE(rows->count(), s->shownCount());
    QVERIFY(inOrder());
  }
  QCOMPARE(rows->count(), 3818);
  QVERIFY(inOrder());
  QCOMPARE(reset.count(), 0);
}

void TestSolver::thePlayerStepsPlaysAndSeeks() {
  // AC-C20-04, OQ-30
  SolverFixture f;
  QVERIFY(f.solve(true));
  SolverController * s = f.solver();
  QCOMPARE(s->playerState(), int(SolverController::Playable));
  const double total = s->totalMoves();
  QVERIFY(total > 2);
  QCOMPARE(s->moveText(), QStringLiteral("Move 0.0 / %1").arg(int(total)));
  const quint64 scene = s->sceneRevision();
  s->transport(QStringLiteral("fwd"));
  QCOMPARE(s->position(), 1.0);
  QVERIFY(s->sceneRevision() > scene);
  s->seek(2.4);
  s->transport(QStringLiteral("back"));
  QCOMPARE(s->position(), 2.0);
  s->transport(QStringLiteral("end"));
  QCOMPARE(s->position(), total);
  // play from the end starts again from the assembly, and runs
  s->setSpeed(8);
  s->togglePlay();
  QVERIFY(s->playing());
  QVERIFY(QTest::qWaitFor([&] { return s->position() > 0.5; }, 5000));
  s->seek(1.0);                                   // dragging pauses
  QVERIFY(!s->playing());
  // a new solution starts assembled
  s->transport(QStringLiteral("start"));
  QCOMPARE(s->position(), 0.0);
}

void TestSolver::theKeyMapMovesThroughSolutionsAndMoves() {
  // AC-C20-07
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  s->selectRow(0);
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Down, false));
  QCOMPARE(s->selectedRow(), 1);
  QVERIFY(s->key(QStringLiteral("slider"), Qt::Key_PageDown, false));
  QCOMPARE(s->selectedRow(), 9);
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_End, false));
  QCOMPARE(s->selectedRow(), 11);
  QVERIFY(s->key(QStringLiteral("seekbar"), Qt::Key_Home, false));   // the moves', not the list's
  QCOMPARE(s->selectedRow(), 11);
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Home, false));
  QCOMPARE(s->selectedRow(), 0);
  // Delete is the card's (it asks first); a letter is nobody's
  QVERIFY(!s->key(QStringLiteral("list"), Qt::Key_Delete, false));
  QVERIFY(!s->key(QStringLiteral("list"), Qt::Key_A, false));
  // Space with nothing stored says so
  QSignalSpy flash(s, &SolverController::flashRequested);
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Space, false));
  QCOMPARE(flash.count(), 1);
  QVERIFY(!s->playing());
}

void TestSolver::aChipCyclesSolidWireframeHidden() {
  // AC-C20-06, AC-C21-01, AC-C21-02
  SolverFixture f(false);
  SolverController * s = f.solver();
  RowsModel * chips = s->pieces();
  QCOMPARE(chips->count(), 7);
  const size_t solid = s->sceneMesh()->opaque.size();
  QVERIFY(s->wire().empty());
  s->cyclePiece(0);
  QCOMPARE(chips->value(0, QStringLiteral("pieceState")).toInt(), int(btui::PieceState::Wireframe));
  QVERIFY(!s->wire().empty());
  QVERIFY(s->sceneMesh()->opaque.size() < solid);
  s->cyclePiece(0);
  QCOMPARE(chips->value(0, QStringLiteral("pieceState")).toInt(), int(btui::PieceState::Hidden));
  QVERIFY(s->wire().empty());
  /* the outlines are the Entities view's variable-voxel ones: drawn over
   * the solids (X-ray), or the mesh's own edges, depth-tested */
  s->cyclePiece(1);
  SceneFrame fr = f.app->viewport()->frame(1);
  QVERIFY(!fr.wireLines.empty());
  QVERIFY(fr.ghostLines.empty());
  QVERIFY(fr.mesh->edges.empty());
  s->setXray(false);
  QVERIFY(s->wire().empty());
  fr = f.app->viewport()->frame(1);
  QVERIFY(fr.wireLines.empty());
  QVERIFY(!fr.mesh->edges.empty());
  for (const btui::LineSeg & e : fr.mesh->edges)
    QVERIFY(e.dashDp > 0);
  // states stay with the piece's id while browsing; Show all resets
  s->showAllPieces();
  for (int r = 0; r < chips->count(); r++)
    QCOMPARE(chips->value(r, QStringLiteral("pieceState")).toInt(), int(btui::PieceState::Solid));
}

void TestSolver::theSceneIsFramedUnderTheToolbarAndClipsNoMovingPiece() {
  /* the toolbar's band is left free at the fitted view, as in the Puzzle
   * scene, and the clip planes reach as far as the pieces leave the
   * assembly (C21): one setScene for both */
  SolverFixture f(false);
  ViewportController * v = f.app->viewport();
  v->setViewportSize(800, 600);
  v->setTopInset(60);
  QCoreApplication::processEvents();
  QVERIFY(v->frame(1).mesh);
  const btui::Camera & c = v->camera();
  QCOMPARE(c.sceneShift(), 30.0f);
  const float r = f.solver()->sceneRadius();
  for (const btui::Vec3 dir : { btui::Vec3{ 0, 1, 0 }, btui::Vec3{ 0, -1, 0 }, btui::Vec3{ 1, 0, 0 } }) {
    const btui::Vec3 p = c.project(c.sceneCentre() + btui::rotate(btui::conjugate(c.orientation()), dir) * r);
    QVERIFY2(p.y >= 60 - 1e-2f && p.y <= 600 + 1e-2f, qPrintable(QString::number(p.y)));
  }
  float n, far;
  c.clipPlanes(&n, &far);
  QVERIFY(f.solver()->sceneReach() > 0);
  QVERIFY(far >= c.distance() + r + f.solver()->sceneReach());
  // the toolbar hidden: the whole view again
  v->setTopInset(0);
  QCOMPARE(v->camera().sceneShift(), 0.0f);
}

void TestSolver::theSceneFollowsTheVoxelColourView() {
  // Display ▸ Voxel colour reaches the Solver's scene (C06, C21)
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  QVERIFY(app.document()->loadPath(QStringLiteral("examples/DiagonalCube.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  QVERIFY(s->sceneMesh() && !s->sceneMesh()->empty());
  // Diagonal Cube's one colour, on some of its voxels
  auto coloured = [&] {
    for (const btui::MeshVertex & v : s->sceneMesh()->opaque)
      if (v.color.r == 128 && v.color.g == 52 && v.color.b == 59)
        return true;
    return false;
  };
  QVERIFY(!coloured());
  app.viewport()->setColourView(QStringLiteral("voxel"));
  QVERIFY(coloured());
  app.viewport()->setColourView(QStringLiteral("piece"));
  QVERIFY(!coloured());

  // set while the Solver is away, it is there when it comes back
  app.layout()->setWorkspace(LayoutController::Entities);
  app.viewport()->setColourView(QStringLiteral("voxel"));
  app.layout()->setWorkspace(LayoutController::Solver);
  QVERIFY(coloured());
}

void TestSolver::aPreparedSearchContinuesToItsEnd() {
  // AC-C19-05, OQ-29; legacy's assembler Step and placement browser are not
  // ported (product decisions 2026-12-10, 2026-12-12)
  SolverFixture f;
  SolverController * s = f.solver();
  s->prepare();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->runState(), int(SolverController::Ready));
  QVERIFY(s->canContinue());
  s->toggleExplorer(QStringLiteral("placements"));
  QVERIFY(s->explorer().isEmpty());
  s->resume();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->runState(), int(SolverController::Finished));
}

void TestSolver::movementsOpensASolutionWithOrWithoutItsDisassembly() {
  // the tree searches from any assembly; a stored disassembly marks its path
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  QVERIFY(s->canMovements());
  s->toggleExplorer(QStringLiteral("movements"));
  QCOMPARE(s->explorer(), QStringLiteral("movements"));
  QVERIFY(m->pathTotal() > 0);
  // the disassembly deleted: the tree stays, without a path
  s->deleteDisassembly(false);
  QCOMPARE(s->explorer(), QStringLiteral("movements"));
  QVERIFY(m->active());
  QCOMPARE(m->pathTotal(), 0);
  QCOMPARE(m->rows()->count(), 1);
  m->analyze();
  QVERIFY(settled(m));
  QVERIFY(m->rows()->count() > 1);               // the assembly's moves, found all the same
  // closed and opened again on it
  s->closeExplorer();
  QVERIFY(s->canMovements());
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(m->active());
  QCOMPARE(m->pathTotal(), 0);
}

namespace {

  /* the explorer's row of node `id`, -1 for none */
  int rowOfNode(MovementsController * m, int id) {
    for (int r = 0; r < m->rows()->count(); r++)
      if (m->rows()->value(r, QStringLiteral("key")).toInt() == id)
        return r;
    return -1;
  }
  int nodeAt(MovementsController * m, int row) {
    return m->rows()->value(row, QStringLiteral("key")).toInt();
  }
}

void TestSolver::theMovementsExplorerFoldsTheLeftCardAndWidensTheRight() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  LayoutController * l = f.app->layout();
  MovementsController * m = s->movements();
  QVERIFY(!l->leftCollapsed());
  QVERIFY(!m->active());
  s->toggleExplorer(QStringLiteral("movements"));
  QCOMPARE(s->explorer(), QStringLiteral("movements"));
  QVERIFY(m->active());
  // the left card folds to its rail, its collapse flag as it was; the right card may widen
  QVERIFY(l->leftShownAsRail());
  QVERIFY(!l->leftCollapsed());
  QVERIFY(l->rightResizable());
  const qreal right = l->rightWidth();
  l->dragRightWidth(right + 120);
  QCOMPARE(l->rightWidth(), right + 120);
  l->keepRightWidth();
  QCOMPARE(m->title(), QStringLiteral("Assembly #%1").arg(s->selectedNumber()));
  QCOMPARE(m->rows()->count(), 1);                 // the assembly, nothing analyzed yet
  QCOMPARE(m->selected(), 0);
  QVERIFY(m->pathTotal() > 0);
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(s->explorer().isEmpty());
  QVERIFY(!m->active());
  // closed: both cards as they were; a drag does nothing then
  QVERIFY(!l->leftShownAsRail());
  QVERIFY(!l->rightResizable());
  QCOMPARE(l->rightWidth(), right);
  l->dragRightWidth(right + 300);
  QCOMPARE(l->rightWidth(), right);
  // opened again, the width dragged last
  s->toggleExplorer(QStringLiteral("movements"));
  QCOMPARE(l->rightWidth(), right + 120);
  s->closeExplorer();
}

void TestSolver::theExplorerAnalyzesJumpsALoopAndPrunes() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(m->canAnalyze());
  QVERIFY(!m->canPrune());                         // nothing above the assembly
  m->analyze();
  QVERIFY(m->busy());                              // on the worker: the document waits
  QVERIFY(f.app->document()->busy());
  QVERIFY(!m->canAnalyze());
  QVERIFY(settled(m));
  QVERIFY(!f.app->document()->busy());
  QVERIFY(m->rows()->count() > 2);
  QVERIFY(m->note().startsWith(QStringLiteral("Found")));
  QCOMPARE(m->pathFound(), 1);                     // the path's first move is among them, first
  QVERIFY(m->rows()->value(1, QStringLiteral("onPath")).toBool());
  // a move, then its moves: one goes back to the assembly, a loop to it
  const int first = nodeAt(m, 1);
  m->select(first);
  QCOMPARE(m->selected(), first);
  m->analyze();
  QVERIFY(settled(m));
  int loop = -1;
  for (int r = 0; r < m->rows()->count(); r++)
    if (m->rows()->value(r, QStringLiteral("kind")).toInt() == MovementsController::Loop)
      loop = nodeAt(m, r);
  QVERIFY(loop >= 0);
  QVERIFY(!m->rows()->value(rowOfNode(m, loop), QStringLiteral("loops")).value<QList<int>>().isEmpty());
  m->select(loop);
  QVERIFY(!m->canAnalyze());                       // a loop is never expanded
  QCOMPARE(m->litLoop(), loop);
  m->jump(loop);
  QCOMPARE(m->selected(), 0);                      // the state it returns to
  // prune from a move under the first: the assembly's other moves go
  m->select(first);
  const int before = m->rows()->count();
  QVERIFY(m->canPrune());
  m->prune();
  QVERIFY(m->rows()->count() < before);
  QVERIFY(m->note().startsWith(QStringLiteral("Pruned")));
  QCOMPARE(rowOfNode(m, first), 1);
  QCOMPARE(m->rows()->value(1, QStringLiteral("column")).toInt(), 1);   // it keeps its column
}

void TestSolver::theExplorerFollowsThePlayerAndAPickedRowStopsIt() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  s->transport(QStringLiteral("fwd"));
  s->transport(QStringLiteral("fwd"));
  QCOMPARE(s->position(), 2.0);
  // the tree analyzed its way to the player's state, and shows it
  QVERIFY(m->selected() != 0);
  QVERIFY(m->selectedRow() > 0);
  QCOMPARE(m->pathFound(), 2);
  QVERIFY(m->rows()->value(m->selectedRow(), QStringLiteral("onPath")).toBool());
  QVERIFY(!m->leadsScene());                       // the player draws the scene meanwhile
  // the end: found through the parts that lead there (a part taken out on
  // the way is found when the player passes it)
  s->transport(QStringLiteral("end"));
  QVERIFY(m->pathFound() > 2);
  QVERIFY(m->pathFound() <= m->pathTotal());
  QVERIFY(m->rows()->value(m->selectedRow(), QStringLiteral("onPath")).toBool());
  // a row picked: the tree leads the scene, and the player stops
  s->transport(QStringLiteral("start"));
  s->setSpeed(1);
  s->togglePlay();
  QVERIFY(s->playing());
  const quint64 scene = s->sceneRevision();
  m->select(nodeAt(m, 1));
  QVERIFY(!s->playing());
  QVERIFY(m->leadsScene());
  QVERIFY(s->sceneRevision() > scene);
}

void TestSolver::hoveringAMoveBelowTheSelectionLightsItsPieces() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  m->analyze();
  QVERIFY(settled(m));
  const int move = nodeAt(m, 1);
  std::vector<btui::PieceState> states;
  m->highlight(states);
  QVERIFY(states.empty());                         // nothing hovered
  const quint64 scene = s->sceneRevision();
  m->setHovered(move);
  QVERIFY(s->sceneRevision() > scene);             // drawn again
  m->highlight(states);
  QVERIFY(!states.empty());
  int solid = 0, wire = 0;
  for (btui::PieceState p : states)
    (p == btui::PieceState::Solid ? solid : wire)++;
  QVERIFY(solid > 0 && wire > 0);
  QVERIFY(solid < wire);                           // the move's few pieces stand out
  // the selection itself, or a row not below it, lights nothing
  m->setHovered(0);
  states.clear();
  m->highlight(states);
  QVERIFY(states.empty());
  m->select(move);
  m->setHovered(nodeAt(m, 2));                     // a sibling, not below the selection
  states.clear();
  m->highlight(states);
  QVERIFY(states.empty());
}

void TestSolver::theExplorersWordsCountAsThePlayerDoes() {
  /* review of #246, items 4, 7 and 9: plurals spelled out, the path's rows
   * numbered as the player counts, a loop naming the move it goes back to,
   * and a hovered row that folds away hovered no more */
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  m->analyze();
  QVERIFY(settled(m));
  QVERIFY2(QRegularExpression(QStringLiteral("^Found \\d+ moves?( and \\d+ loops?)?$")).match(m->note()).hasMatch(),
           qPrintable(m->note()));
  QVERIFY2(!m->countsText().contains(QLatin1Char('(')), qPrintable(m->countsText()));
  QVERIFY2(QRegularExpression(QStringLiteral("^\\d+ states? · \\d+ loops?$")).match(m->countsText()).hasMatch(),
           qPrintable(m->countsText()));

  // a hovered child folded away: no longer hovered, nothing lit
  const int child = nodeAt(m, 1);
  m->setHovered(child);
  QCOMPARE(m->hovered(), child);
  m->toggle(0);
  QCOMPARE(m->rows()->count(), 1);
  QCOMPARE(m->hovered(), -1);
  std::vector<btui::PieceState> states;
  m->highlight(states);
  QVERIFY(states.empty());
  m->toggle(0);

  // a loop back to a move's state names that move, not only its step
  m->select(child);
  m->analyze();
  QVERIFY(settled(m));
  bool named = false;
  for (int r = 0; r < m->rows()->count(); r++) {
    const QString tag = m->rows()->value(r, QStringLiteral("tag")).toString();
    if (m->rows()->value(r, QStringLiteral("kind")).toInt() == MovementsController::Loop && tag.startsWith(QStringLiteral("back to step")))
      named = named || tag.contains(QLatin1Char('('));
  }
  if (!named)
    qInfo("no loop to a move's state among the first move's moves: only the assembly's");

  // the end of the path: its row says the player's move number, past the parts
  s->transport(QStringLiteral("end"));
  QCOMPARE(m->selectedLabel(), QStringLiteral("Step %1").arg(int(s->position())));
  QVERIFY(m->rows()->value(m->selectedRow(), QStringLiteral("name")).toString()
              .startsWith(QStringLiteral("Step %1:").arg(int(s->position()))));
}

void TestSolver::theExplorerKeepsUpWithTheColoursAndTheDisassembly() {
  /* review of #246, items 10 and 11: the rows' chips in the Settings' shape
   * colours, and a tree of the disassembly stored now, not the one before */
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  m->analyze();
  QVERIFY(settled(m));
  auto chip = [&] {
    return m->rows()->value(1, QStringLiteral("chipColors")).value<QList<QColor>>().value(0);
  };
  const QColor before = chip();
  QVERIFY(before.isValid());
  f.app->settings()->setShapeColours(f.app->settings()->shapeColours() == QStringLiteral("legacy") ? QStringLiteral("neon")
                                                                                                    : QStringLiteral("legacy"));
  QVERIFY(QTest::qWaitFor([&] { return chip() != before; }, 2000));
  QVERIFY(m->rows()->count() > 1);                 // the same tree, analyzed as it was

  // Analyse's result the same move for move: the tree and the player stay
  const int rows = m->rows()->count();
  const quint64 built = s->framingRevision();
  f.app->document()->editResults([](puzzle_c & p) {
    solution_c * sol = p.getProblem(0)->getSavedSolution(0);
    sol->setDisassembly(std::make_unique<separation_c>(sol->getDisassembly()));
  });
  QVERIFY(m->active());
  QCOMPARE(m->rows()->count(), rows);
  QCOMPARE(s->framingRevision(), built);
  // another disassembly in its place: a tree of its own, at the assembly, and
  // the player plays it (review of #247, item 6)
  f.app->document()->editResults([](puzzle_c & p) {
    solution_c * sol = p.getProblem(0)->getSavedSolution(0);
    auto other = std::make_unique<separation_c>(sol->getDisassembly());
    state_c * st = other->editState(1);
    st->set(0, st->getX(0) + 3, st->getY(0), st->getZ(0));
    sol->setDisassembly(std::move(other));
  });
  QVERIFY(m->active());
  QCOMPARE(m->rows()->count(), 1);
  QCOMPARE(m->pathFound(), 0);
  QVERIFY(s->framingRevision() > built);
}

void TestSolver::theExplorersKeysWalkTheTree() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  QSignalSpy heard(s, &SolverController::announceRequested);
  s->toggleExplorer(QStringLiteral("movements"));
  // Right on a state not analyzed yet analyzes it; again, goes to its first move
  QVERIFY(m->key(Qt::Key_Right, false));
  QVERIFY(settled(m));
  QVERIFY(m->rows()->count() > 2);
  QVERIFY(m->key(Qt::Key_Right, false));
  QCOMPARE(m->selectedRow(), 1);
  QVERIFY(m->key(Qt::Key_Down, false));
  QCOMPARE(m->selectedRow(), 2);
  QVERIFY(!heard.isEmpty());                       // a screen reader hears the row
  QVERIFY(m->key(Qt::Key_Left, false));            // a leaf: up to its parent
  QCOMPARE(m->selected(), 0);
  QVERIFY(m->key(Qt::Key_Left, false));            // collapsed
  QCOMPARE(m->rows()->count(), 1);
  QVERIFY(m->key(Qt::Key_End, false));
  // A analyzes, P prunes; off with Settings' single-key shortcuts
  m->select(0);
  QVERIFY(m->key(Qt::Key_A, false));
  QVERIFY(settled(m));
  f.app->settings()->setSingleKeyShortcuts(false);
  QVERIFY(!m->key(Qt::Key_P, false));
  QVERIFY(!m->key(Qt::Key_Escape, false));         // Esc is the panel's: it closes
}

void TestSolver::analyzeAllRunsInSlicesAndStops() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(m->canAnalyzeAll());
  m->analyzeAll();
  QVERIFY(m->busy());
  QVERIFY(f.app->document()->busy());              // the problem it reads stays as it is
  QVERIFY(!m->canAnalyze());                       // nothing else changes the tree meanwhile
  QVERIFY(!m->canPrune());
  const QString before = m->countsText();
  // it runs on a worker: the window's events go on, and the counts grow
  QVERIFY(QTest::qWaitFor([&] { return m->countsText() != before || !m->busy(); }, 20000));
  QTest::qWait(100);
  if (m->busy()) {
    m->analyzeAll();                               // Stop: the worker gives up at its next look
    QVERIFY(settled(m));
    QVERIFY(m->note().startsWith(QStringLiteral("Analyze all stopped")));
  }
  QVERIFY(!f.app->document()->busy());
  QVERIFY(m->pathFound() >= 1);
  // it opens what it analyzed: the whole tree shows (user feedback 2026-12-13)
  int open = 0;
  for (int r = 1; r < m->rows()->count(); r++)
    if (m->rows()->value(r, QStringLiteral("expanded")).toBool())
      open++;
  QVERIFY(open > 0);
  for (int r = 0; r < m->rows()->count(); r++)
    if (m->rows()->value(r, QStringLiteral("marker")).toInt() == MovementsController::Toggle)
      QVERIFY(m->rows()->value(r, QStringLiteral("expanded")).toBool());
  // closing the explorer mid-run ends it
  m->analyzeAll();
  s->closeExplorer();
  QVERIFY(!m->busy());
}

void TestSolver::analyzeAllTakesManyStatesACall() {
  /* a state takes microseconds, a trip through the event queue up to a
   * frame: one trip a state made Analyze all take 24 s for 20,000 rows */
  struct Trips : QObject {
    int count = 0;
    bool eventFilter(QObject *, QEvent * e) override {
      if (e->type() == QEvent::MetaCall)
        count++;
      return false;
    }
  } trips;
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  m->installEventFilter(&trips);
  QElapsedTimer t;
  t.start();
  m->analyzeAll();
  QVERIFY(settled(m));
  int states = 0;                                  // the ones with moves: nearly all
  for (int r = 0; r < m->rows()->count(); r++)
    if (m->rows()->value(r, QStringLiteral("marker")).toInt() == MovementsController::Toggle)
      states++;
  qInfo("Analyze all: %d rows, %d states, %d trips, %lld ms", m->rows()->count(), states, trips.count, t.elapsed());
  QVERIFY(states > 1000);
  QVERIFY2(trips.count < states / 2, qPrintable(QString::number(trips.count)));
}

void TestSolver::moreLoopsThanLanesDrawTheLitOneAlone() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  m->analyze();
  QVERIFY(settled(m));
  // the assembly's moves, each opened: each has a loop back to the assembly,
  // all crossing its row -- more than there are lanes
  QList<int> moves;
  for (int r = 1; r < m->rows()->count(); r++)
    moves << nodeAt(m, r);
  QVERIFY(moves.size() > btui::MovementTree::maxLanes);
  for (int id : moves) {
    m->analyzeNode(id);
    QVERIFY(settled(m));
  }
  QCOMPARE(m->lanes(), btui::MovementTree::maxLanes + 1);   // and one for the lit arrow
  // a loop without an arrow of its own says where it goes, and lit, is drawn alone
  int loop = -1, loopRow = -1;
  for (int r = 0; r < m->rows()->count() && loop < 0; r++) {
    if (m->rows()->value(r, QStringLiteral("kind")).toInt() != MovementsController::Loop)
      continue;
    const QList<int> lanes = m->rows()->value(r, QStringLiteral("loops")).value<QList<int>>();
    bool own = false;
    for (qsizetype i = 0; i + 1 < lanes.size(); i += 5)
      own = own || lanes[i + 1] == nodeAt(m, r);
    if (!own) {
      loop = nodeAt(m, r);
      loopRow = r;
    }
  }
  QVERIFY(loop >= 0);
  QVERIFY(m->rows()->value(loopRow, QStringLiteral("tag")).toString().startsWith(QStringLiteral("back to")));
  QVERIFY(m->litArrow().isEmpty());
  m->setHovered(loop);
  QCOMPARE(m->litLoop(), loop);
  QCOMPARE(m->litArrow().size(), 2);
  QCOMPARE(m->litArrow()[0], loopRow);
  // into a state's row
  QVERIFY(m->litArrow()[1] != loopRow);
  QVERIFY(m->rows()->value(m->litArrow()[1], QStringLiteral("kind")).toInt() != MovementsController::Loop);
  m->setHovered(-1);
  QVERIFY(m->litArrow().isEmpty());
}

void TestSolver::theExplorerOpensEmptyAndFollowsFromThePlayersNextMove() {
  SolverFixture f(false);
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  s->transport(QStringLiteral("fwd"));
  s->transport(QStringLiteral("fwd"));
  s->transport(QStringLiteral("fwd"));
  QVERIFY(m->rows()->count() > 1);
  // closed, it is empty; opened again, the assembly alone, the scene still the player's
  s->closeExplorer();
  QCOMPARE(m->rows()->count(), 0);
  QVERIFY(!m->active());
  s->toggleExplorer(QStringLiteral("movements"));
  QCOMPARE(m->rows()->count(), 1);
  QCOMPARE(m->selected(), 0);
  QVERIFY(!m->leadsScene());
  QCOMPARE(s->position(), 3.0);
  // the player's next move: the tree follows, each step a column right of the one before
  s->transport(QStringLiteral("fwd"));
  QVERIFY(m->selected() != 0);
  QCOMPARE(m->rows()->count(), 5);
  for (int r = 0; r < 5; r++)
    QCOMPARE(m->rows()->value(r, QStringLiteral("column")).toInt(), r);
}

void TestSolver::optionsArePerProblemAndCountTheirChanges() {
  // AC-C19-03, decision 4 of the plan
  SolverFixture f;
  SolverController * s = f.solver();
  QCOMPARE(s->changedOptions(), 0);
  s->setThoroughRotation(true);
  s->setLimit(50);
  QCOMPARE(s->changedOptions(), 2);
  // Level and Moves need the disassembly
  QVERIFY(!s->searchSortAvailable(int(btui::SearchSort::Level)));
  s->setDisassemble(true);
  QVERIFY(s->searchSortAvailable(int(btui::SearchSort::Level)));
  s->setDropDisassemblies(true);
  s->setDisassemble(false);
  QVERIFY(!s->dropDisassemblies());              // the sub-switch goes with its card

  f.app->document()->editStructure(-1, [](puzzle_c & p) {
    p.addProblem();
    return true;
  });
  s->selectProblem(1);
  QCOMPARE(s->changedOptions(), 0);
  s->selectProblem(0);
  QCOMPARE(s->changedOptions(), 2);
  s->resetOptions();
  QCOMPARE(s->changedOptions(), 0);
}

void TestSolver::aSolutionExportsEachPlacedShapeOnce() {
  // OQ-33: legacy stlExportSolution_c, one file per shape the solution places
  SolverFixture f(false);
  const QList<int> shapes = f.solver()->selectedShapes();
  QVERIFY(!shapes.isEmpty());
  StlExportController * stl = f.app->stl();
  stl->setSolutionShapes(shapes);
  stl->begin();
  QVERIFY(shapes.contains(stl->shape()));
  QTemporaryDir out;
  const QUrl folder = QUrl::fromLocalFile(out.path());
  QCOMPARE(stl->existingSolutionFiles(folder), 0);
  QSignalSpy exported(stl, &StlExportController::exported);
  QCOMPARE(stl->exportSolution(folder), int(shapes.size()));
  QCOMPARE(exported.count(), 1);
  QCOMPARE(QDir(out.path()).entryList({ QStringLiteral("*.stl") }).size(), shapes.size());
  QCOMPARE(stl->existingSolutionFiles(folder), int(shapes.size()));
  stl->end();
  QVERIFY(stl->solutionShapes().isEmpty());       // the plain Export ▸ STL again
}

namespace {

  /* a new brick puzzle: a result of `result` voxels in a row, one piece of
   * `piece` voxels in a row (or a `side` x `side` square result) */
  struct Made {
    QTemporaryDir dir;
    std::unique_ptr<App> app;
    Made(int gridType, int resultX, int resultY, int piece) {
      app = std::make_unique<App>(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
      app->settings()->setWorkerThreads(1);
      app->document()->newDocument(gridType);
      app->document()->editStructure(0, [&](puzzle_c & p) {
        const unsigned r = p.addShape(unsigned(resultX), unsigned(resultY), 1);
        p.getShape(r)->setAll(voxel_c::VX_FILLED);
        const unsigned s = p.addShape(unsigned(piece), 1, 1);
        p.getShape(s)->setAll(voxel_c::VX_FILLED);
        const int i = btui::newProblem(p);
        btui::setResult(p, i, int(r));      // a new problem has none (2026-11-14)
        btui::setPieceCount(p, i, int(s), 1, 1);
        return true;
      });
      app->layout()->setWorkspace(LayoutController::Solver);
      app->solver()->selectProblem(0);
    }
  };

  /* what the run says when it ends in an error */
  QString errorOf(Made & m) {
    QSignalSpy said(m.app->solver(), &SolverController::messageRequested);
    m.app->solver()->start();
    if (!QTest::qWaitFor([&] { return !m.app->solver()->solving(); }, kSolveTimeout))
      return QStringLiteral("(still solving)");
    return said.isEmpty() ? QString() : said.last().at(1).toString();
  }
}

void TestSolver::theSolversErrorsAreSaidInItsWords() {
  // legacy mainWindow_c::update()'s messages, as the run ends
  {
    Made m(int(gridType_c::GT_BRICKS), 2, 1, 3);
    QCOMPARE(errorOf(m), QStringLiteral("Pieces contain 1 units too many"));
    QVERIFY(!m.app->document()->busy());
  }
  {
    Made m(int(gridType_c::GT_BRICKS), 3, 1, 1);
    QCOMPARE(errorOf(m), QStringLiteral("Pieces contain 2 units less than required"));
  }
  {
    // four voxels each, but the bar fits nowhere in the square: legacy then
    // shows that shape in Entities
    Made m(int(gridType_c::GT_BRICKS), 2, 2, 4);
    QSignalSpy shown(m.app->solver(), &SolverController::shapeRequested);
    QCOMPARE(errorOf(m), QStringLiteral("Piece 2 can be placed nowhere within the result"));
    QCOMPARE(shown.count(), 1);
    QCOMPARE(m.app->layout()->workspace(), int(LayoutController::Entities));
    QCOMPARE(m.app->shapes()->selected(), 1);
  }
}

void TestSolver::aGridWithoutADisassemblerRefusesTheCheck() {
  // spheres have an assembler and no disassembler (legacy CAP_DISASSEMBLE)
  Made m(int(gridType_c::GT_SPHERES), 2, 1, 2);
  SolverController * s = m.app->solver();
  QVERIFY(!s->canDisassemble());
  s->setDisassemble(true);
  QSignalSpy said(s, &SolverController::messageRequested);
  s->start();
  QVERIFY(!s->solving());
  QCOMPARE(said.count(), 1);
  QVERIFY(said.first().at(1).toString().contains(QStringLiteral("doesn't have a disassembler")));
  // the assemblies alone run, and nothing can be analysed
  s->setDisassemble(false);
  s->start();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QVERIFY(s->savedCount() > 0);
  QVERIFY(!s->canAnalyse());
}

void TestSolver::aProblemWithoutAResultDoesNotRun() {
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.document()->newDocument(int(gridType_c::GT_BRICKS));
  app.document()->editStructure(0, [](puzzle_c & p) {
    p.addShape(1, 1, 1);
    p.addProblem();                        // no result
    return true;
  });
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  QVERIFY(!s->canStart());
  QCOMPARE(s->problemDetail(), QStringLiteral("No result · 0 piece shapes"));
  QSignalSpy said(s, &SolverController::messageRequested);
  s->start();                              // the button is off; the call says why
  QCOMPARE(said.count(), 1);
  QCOMPARE(said.first().at(1).toString(), QStringLiteral("A result shape must be defined"));
  QCOMPARE(s->sceneMessage(), QStringLiteral("Run the solver to see solutions here"));
  QCOMPARE(s->statusText(), QStringLiteral("Problem <b>P1</b> — not solved yet"));
}

void TestSolver::everySearchOptionCountsAsAChange() {
  SolverFixture f;
  SolverController * s = f.solver();
  s->setThoroughRotation(true);
  s->setKeepEvery(3);
  s->setSearchSort(int(btui::SearchSort::Pieces));
  s->setLimit(50);
  QCOMPARE(s->changedOptions(), 4);
  s->setDisassemble(true);                 // What to check is not a Search option
  QCOMPARE(s->changedOptions(), 4);
  s->setDropDisassemblies(true);           // Don't keep the disassemblies is
  QCOMPARE(s->changedOptions(), 5);
  s->setDisassemble(false);                // and goes with the disassembly check
  QCOMPARE(s->changedOptions(), 4);
  s->setDisassemble(true);
  s->setDropDisassemblies(true);
  s->resetOptions();                       // the Search options reset, What to check kept
  QVERIFY(s->disassemble());
  QVERIFY(!s->dropDisassemblies());
  QCOMPARE(s->changedOptions(), 0);
  s->setThoroughRotation(true);
  s->setKeepEvery(3);
  s->setSearchSort(int(btui::SearchSort::Pieces));
  s->setLimit(50);
  s->setDisassemble(false);
  s->setSearchSort(99);                    // no such sort: nothing changes
  QCOMPARE(s->searchSort(), int(btui::SearchSort::Pieces));
  QVERIFY(s->thoroughRotation());
  QCOMPARE(s->keepEvery(), 3);
  // Just count, Keep mirror and Keep rotated are not offered (#226)
  for (const char * gone : { "justCount", "keepMirror", "keepRotated" })
    QCOMPARE(s->metaObject()->indexOfProperty(gone), -1);
  // every 3rd of the 12 assemblies kept
  QVERIFY(f.solve(false));
  QCOMPARE(s->savedCount(), 4);
  QCOMPARE(s->assembliesText(), QStringLiteral("12"));
}

void TestSolver::theRestOfTheKeyMap() {
  // the stored solution plays: Enter, Return and Space toggle, the arrows step
  SolverFixture f(false);
  SolverController * s = f.solver();
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Right, false));
  QCOMPARE(s->position(), 1.0);
  QVERIFY(s->key(QStringLiteral("seekbar"), Qt::Key_Left, false));
  QCOMPARE(s->position(), 0.0);
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Right, true));
  QCOMPARE(s->position(), s->totalMoves());
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Left, true));
  QCOMPARE(s->position(), 0.0);
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Return, false));
  QVERIFY(s->playing());
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Escape, false));
  QVERIFY(!s->playing());
  QVERIFY(s->key(QStringLiteral("slider"), Qt::Key_Enter, false));
  QVERIFY(s->playing());
  s->togglePlay();
  QVERIFY(!s->playing());
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Up, false));
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_PageUp, false));
  QCOMPARE(s->selectedRow(), 0);
  QVERIFY(!s->key(QStringLiteral("list"), Qt::Key_Backspace, false));   // the card's: it asks first
  // the speeds snap to the player's own
  s->setSpeed(3);
  QCOMPARE(s->speed(), 2.0);
  s->setSpeed(100);
  QCOMPARE(s->speed(), 8.0);
}

void TestSolver::stopPausesAndContinueFinishes() {
  // OQ-29: Stop pauses a search that Continue takes up where it was
  SolverFixture f;
  SolverController * s = f.solver();
  s->setDisassemble(true);
  s->start();
  QVERIFY(s->canStop());
  s->stop();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  if (s->runState() == int(SolverController::Paused)) {
    QVERIFY(s->canContinue());
    QCOMPARE(s->activityText(), QStringLiteral("stopped"));
    s->resume();
    QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  }
  QCOMPARE(s->runState(), int(SolverController::Finished));
  QCOMPARE(s->shownCount(), 1);
}

void TestSolver::escPausesOnlyWhilePlaying() {
  // Esc pauses the player; otherwise it is not the player's (a menu or the view takes it)
  SolverFixture f(false);
  SolverController * s = f.solver();
  QVERIFY(!s->key(QStringLiteral("list"), Qt::Key_Escape, false));
  s->togglePlay();
  QVERIFY(s->playing());
  QVERIFY(s->key(QStringLiteral("list"), Qt::Key_Escape, false));
  QVERIFY(!s->playing());
  QVERIFY(!s->key(QStringLiteral("list"), Qt::Key_Escape, false));
}

void TestSolver::theEmptyListSaysWhy() {
  // C20's empty states: prepared but not run, everything removed
  SolverFixture f;
  SolverController * s = f.solver();
  QSignalSpy scene(s, &SolverController::sceneChanged);
  s->prepare();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->emptyState(), int(SolverController::NotFinished));
  QCOMPARE(s->emptyTitle(), QStringLiteral("Search not finished"));
  QVERIFY(s->sceneMessage().contains(QStringLiteral("not finished")));
  QVERIFY(scene.count() > 0);                     // the view's message follows
  s->resume();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->emptyState(), int(SolverController::NotEmpty));
  s->removeSolutions(int(btui::RemoveKind::All));
  QCOMPARE(s->emptyState(), int(SolverController::NoneKept));
  QVERIFY(s->emptyText().startsWith(QStringLiteral("12 assemblies were found")));
}


void TestSolver::optionsFollowTheirProblemThroughAnUndo() {
  // options are kept per problem for the session; a structure edit keeps them
  // with their problem, and so does an undo or redo, which leaves the
  // problems it does not change in place
  SolverFixture f;
  SolverController * s = f.solver();
  DocumentController * d = f.app->document();
  s->setThoroughRotation(true);
  QVERIFY(d->editStructure(-1, [](puzzle_c & p) { p.addProblem(); return true; }));
  QCOMPARE(s->changedOptions(), 1);
  s->selectProblem(1);
  s->setLimit(50);
  s->selectProblem(0);
  QCOMPARE(s->changedOptions(), 1);
  QVERIFY(s->thoroughRotation());
  d->undo();                                      // the added problem goes, its options with it
  QCOMPARE(s->problem(), 0);
  QCOMPARE(s->changedOptions(), 1);
  QVERIFY(s->thoroughRotation());
  d->redo();                                      // a new problem: the defaults
  s->selectProblem(1);
  QCOMPARE(s->changedOptions(), 0);
  s->selectProblem(0);
  QVERIFY(s->thoroughRotation());

  // an unrelated edit undone (an empty shape added): the options stay
  s->setKeepEvery(3);
  QVERIFY(d->editStructure(-1, [](puzzle_c & p) { p.addShape(1, 1, 1); return true; }));
  d->undo();
  QCOMPARE(s->keepEvery(), 3);
  QCOMPARE(s->changedOptions(), 2);
}

void TestSolver::scrubbingSelectsAtOnceAndDrawsOnceAFrame() {
  // the slider's drag: title and tiles at once, the scene on the next frame
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  s->selectRow(0);
  const quint64 scene = s->sceneRevision();
  s->scrubTo(3);
  s->scrubTo(5);
  QCOMPARE(s->selectedRow(), 5);
  QCOMPARE(s->sceneRevision(), scene);
  QVERIFY(QTest::qWaitFor([&] { return s->sceneRevision() > scene; }, 2000));
  const quint64 drawn = s->sceneRevision();
  QTest::qWait(100);
  QCOMPARE(s->sceneRevision(), drawn);            // once for both moves
}

void TestSolver::theExplorerFollowsTheSelectionWithOrWithoutADisassembly() {
  // the tree shows the selected solution: another selected, its tree, a path or not
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  MovementsController * m = s->movements();
  s->analyse(QStringLiteral("all"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  RowsModel * rows = s->solutions();
  int stored = -1;
  for (int r = 0; r < rows->count() && stored < 0; r++)
    if (rows->value(r, QStringLiteral("da")).toInt() == int(btui::DaState::Stored))
      stored = r;
  QVERIFY(stored >= 0);
  s->selectRow(stored);
  QVERIFY(s->canMovements());
  s->toggleExplorer(QStringLiteral("movements"));
  QCOMPARE(s->explorer(), QStringLiteral("movements"));
  QVERIFY(m->pathTotal() > 0);
  const int other = stored == 0 ? 1 : 0;
  QVERIFY(rows->value(other, QStringLiteral("da")).toInt() != int(btui::DaState::Stored));
  s->selectRow(other);
  QVERIFY(s->canMovements());
  QCOMPARE(s->explorer(), QStringLiteral("movements"));
  QCOMPARE(m->title(), QStringLiteral("Assembly #%1").arg(s->selectedNumber()));
  QCOMPARE(m->pathTotal(), 0);
  // a search running: no tree
  s->start();
  if (s->solving()) {
    QVERIFY(!s->canMovements());
    QVERIFY(s->explorer().isEmpty());
    s->stop();
    QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  }
}

void TestSolver::quittingStopsTheSolverFirst() {
  // Quit while a solve runs: the solver told to stop, the window drawing on
  // meanwhile; once it has, the usual question
  SolverFixture f;
  SolverController * s = f.solver();
  DocumentController * d = f.app->document();
  QSignalSpy refused(d, &DocumentController::busyRefused);
  QSignalSpy quit(d, &DocumentController::quitApproved);
  QSignalSpy asked(d, &DocumentController::confirmDiscardRequested);
  s->setDisassemble(true);
  s->start();
  QVERIFY(s->solving());
  d->requestQuit();
  QVERIFY(d->quitWaiting());                     // returned at once, nothing asked yet
  QCOMPARE(quit.count() + asked.count(), 0);
  QVERIFY(QTest::qWaitFor([&] { return quit.count() + asked.count() > 0; }, kSolveTimeout));
  QVERIFY(!s->solving());
  QVERIFY(!d->busy());
  QVERIFY(!d->quitWaiting());
  QCOMPARE(quit.count() + asked.count(), 1);
  QCOMPARE(refused.count(), 0);
}

void TestSolver::quittingStopsAnAnalysisWithoutWaitingForIt() {
  // the analysis given up on at its next node: Quit goes on soon after
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  DocumentController * d = f.app->document();
  QSignalSpy quit(d, &DocumentController::quitApproved);
  QSignalSpy asked(d, &DocumentController::confirmDiscardRequested);
  s->analyse(QStringLiteral("all"));
  QVERIFY(s->analysing());
  d->requestQuit();
  QVERIFY(d->quitWaiting());
  QVERIFY(QTest::qWaitFor([&] { return quit.count() + asked.count() > 0; }, kSolveTimeout));
  QVERIFY(!s->analysing());
  QVERIFY(!d->busy());
}

void TestSolver::stopEndsAnAnalysis() {
  // Analyse makes the document busy; Stop is the way out, and the refusals say so
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  DocumentController * d = f.app->document();
  QSignalSpy refused(d, &DocumentController::busyRefused);
  s->analyse(QStringLiteral("all"));
  QVERIFY(s->analysing());
  QVERIFY(s->canStop());
  QVERIFY(d->refuseWhileBusy());
  QCOMPARE(refused.last().at(0).toString(), QStringLiteral("Stop the analysis first"));
  s->stop();
  QVERIFY(!s->canStop());                        // told once
  QVERIFY(s->analysingText().startsWith(QStringLiteral("Stopping")));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QVERIFY(!d->busy());
  QVERIFY(!d->refuseWhileBusy());
  QVERIFY(s->canManage());
}

void TestSolver::stopEndsAnAnalysisFromAnotherProblem() {
  // the document stays busy whichever problem is shown: Stop stays too
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  DocumentController * d = f.app->document();
  QVERIFY(d->editStructure(-1, [](puzzle_c & p) {
    p.addProblem();
    return true;
  }));
  s->selectProblem(0);
  s->analyse(QStringLiteral("all"));
  QVERIFY(s->analysing());
  s->selectProblem(1);
  QVERIFY(d->busy());
  QVERIFY(s->canStop());
  QVERIFY(!s->canStart());
  s->stop();
  QVERIFY(!s->canStop());
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QVERIFY(!d->busy());
}

void TestSolver::aContinueThatResetsTheSearchMarksTheFileUnsaved() {
  // a saved search that does not restore is dropped (problem_c::setAssembler):
  // a change, so the file reads unsaved and Quit asks
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("stale.xmpuzzle"));
  {
    SolverFixture f;
    f.solver()->prepare();
    QVERIFY(QTest::qWaitFor([&] { return !f.solver()->solving(); }, kSolveTimeout));
    QVERIFY(f.solver()->canContinue());
    std::ostringstream out;
    f.app->document()->session().puzzle().save(out);
    std::string text = out.str();
    const std::string tag = "<resume engine=\"";
    const size_t at = text.find(tag);
    QVERIFY(at != std::string::npos);
    text.insert(at + tag.size(), "stale ");       // a version no assembler writes
    std::ofstream(path.toStdString(), std::ios::binary) << text;
  }
  SolverFixture f(false);
  DocumentController * d = f.app->document();
  QVERIFY(d->loadPath(path));
  f.solver()->selectProblem(0);
  QVERIFY(!d->modified());
  QVERIFY(f.solver()->canContinue());
  QSignalSpy said(f.solver(), &SolverController::messageRequested);
  QSignalSpy results(d, &DocumentController::resultsChanged);
  f.solver()->resume();
  QVERIFY(QTest::qWaitFor([&] { return !f.solver()->solving(); }, kSolveTimeout));
  QCOMPARE(said.count(), 1);
  QVERIFY(said.last().at(1).toString().contains(QStringLiteral("internal format changed")));
  QVERIFY(d->modified());
  QVERIFY(results.count() > 0);
  QVERIFY(!f.solver()->canContinue());
}

void TestSolver::anUndoThatCostsSolutionsAsksOnceASession() {
  // the history keeps no solutions: an undo or redo that would drop some asks
  // first, under the session's one warning; Cancel leaves everything as it was
  SolverFixture f;
  DocumentController * d = f.app->document();
  QSignalSpy asked(d, &DocumentController::solutionsWarningRequested);
  const unsigned int shape = f.problem().getShapeIdOfPart(0);
  const unsigned int max = f.problem().getShapeMaximum(shape);
  const auto setMax = [&](unsigned int m) {
    return d->editStructure(-1, [&](puzzle_c & p) { p.getProblem(0)->setShapeMaximum(shape, m); return true; });
  };
  QVERIFY(setMax(max + 1));
  QVERIFY(setMax(max));                           // back as it was, two steps on

  d->undo();                                      // nothing at stake: no question
  d->redo();
  QCOMPARE(asked.count(), 0);
  QCOMPARE(f.problem().getShapeMaximum(shape), max);

  QVERIFY(f.solve(false));
  QCOMPARE(int(f.problem().getNumberOfSavedSolutions()), 12);
  d->undo();
  QCOMPARE(asked.count(), 1);
  QCOMPARE(f.problem().getShapeMaximum(shape), max);         // nothing yet
  d->resolveSolutionsWarning(false);
  QCOMPARE(int(f.problem().getNumberOfSavedSolutions()), 12);
  QCOMPARE(f.solver()->shownCount(), 12);
  QVERIFY(!d->solutionsWarned());

  d->undo();
  QCOMPARE(asked.count(), 2);
  d->resolveSolutionsWarning(true);
  QCOMPARE(f.problem().getShapeMaximum(shape), max + 1);
  QCOMPARE(int(f.problem().getNumberOfSavedSolutions()), 0);

  // told once: a redo, a solve and an undo that costs them just go
  d->redo();
  QVERIFY(f.solve(false));
  d->undo();
  QCOMPARE(asked.count(), 2);
  QCOMPARE(f.problem().getShapeMaximum(shape), max + 1);
  QCOMPARE(int(f.problem().getNumberOfSavedSolutions()), 0);
}

void TestSolver::anAnalysisThatFindsNothingKeepsATurningDisassembly() {
  /* akoehn's case on #216: solved with turns (burrTxt -d -R balanced), then
   * Analyse, which searches without them and finds nothing. The stored
   * disassembly stays, as legacy keeps it, and the flash says why. The
   * player plays it, turns and all (#231). */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  QCOMPARE(s->selectedDa(), int(btui::DaState::Stored));
  QCOMPARE(s->playerState(), int(SolverController::Playable));
  /* through every step, turns included: each frame is drawn */
  const separation_c * stored = app.document()->session().puzzle().getProblem(0)->getSavedSolution(0)->getDisassembly();
  QCOMPARE(s->moveText(), QStringLiteral("Move 0.0 / %1").arg(stored->sumMoves()));
  // (at the end every piece has left; one that fades is translucent)
  for (double at = 0; at < double(stored->sumMoves()); at += 0.25) {
    s->seek(at);
    const btui::ShapeMesh * m = s->sceneMesh();
    QVERIFY2(m && m->opaque.size() + m->translucent.size() > 0, qPrintable(QString::number(at)));
  }
  s->seek(0);
  QSignalSpy flash(s, &SolverController::flashRequested);
  s->togglePlay();
  QVERIFY(s->playing());
  s->togglePlay();
  QVERIFY(!s->playing());

  // the search without turns: the pieces only slide (Puzzle ▸ Movement)
  QVERIFY(s->rotates());
  app.puzzle()->refresh();                        // the problem it shows: the first
  app.puzzle()->setRotation(false);
  QVERIFY(!s->rotates());

  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  const std::string level = pr.getSavedSolution(0)->getDisassembly()->movesText();
  QVERIFY(s->canAnalyse());
  s->analyse(QStringLiteral("current"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QCOMPARE(flash.last().at(0).toString(),
           QStringLiteral("Kept the stored disassembly: this search found none (it may need turns)"));
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);
  QCOMPARE(pr.getSavedSolution(0)->getDisassembly()->movesText(), level);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly()->sumRotations() > 0);
  QCOMPARE(s->selectedDa(), int(btui::DaState::Stored));          // not "cannot be taken apart"
  QCOMPARE(s->playerState(), int(SolverController::Playable));
}

namespace {
  /* the turning file at the loose model the library's tests use, its
   * assembly analysed again there: Optimize turns measures that disassembly
   * in seconds (the stored one, found at play 0.002, takes minutes) */
  void looseTurning(App & app) {
    QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
    app.layout()->setWorkspace(LayoutController::Solver);
    SolverController * s = app.solver();
    s->selectProblem(0);
    app.puzzle()->refresh();
    app.puzzle()->setRotationModel(0.081, 0.032);
    app.puzzle()->confirmRotationModel();          // its search starts over
    const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
    QVERIFY(pr.getRotationModel() && pr.getRotationModel()->play == 0.081);
    s->selectRow(0);
    s->analyse(QStringLiteral("current"));
    QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
    s->selectRow(0);
    QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);
    QVERIFY(pr.getSavedSolution(0)->getDisassembly()->sumRotations() > 0);
  }
}

void TestSolver::optimizeTurnsMeasuresAndKeepsOnlyWhenAsked() {
  /* R6 of design/2026-12-13-qtgui-rotations.md: Manage ▸ Optimize turns
   * measures the selected solution's turns on a worker; it only reports
   * until Keep, which stores the play and the turns' paths, never the
   * problem's play and bevel */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  looseTurning(app);
  if (QTest::currentTestFailed())
    return;
  SolverController * s = app.solver();
  OptimizeController * o = s->optimize();
  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  const separation_c * before = pr.getSavedSolution(0)->getDisassembly();
  const unsigned turns = before->sumRotations();
  const std::string moves = before->movesText();
  QVERIFY(s->canOptimize());
  QVERIFY(!pr.getSavedSolution(0)->getPlay());

  // Cancel: the run stops, the document is free again, the solution as it was
  QSignalSpy asked(s, &SolverController::optimizeRequested);
  s->optimizeTurns();
  QCOMPARE(asked.count(), 1);
  QVERIFY(o->running());
  QVERIFY(o->text().startsWith(QStringLiteral("Measuring the play and the bevel ")));
  QVERIFY2(!o->text().contains(QStringLiteral("(s)")), qPrintable(o->text()));
  QVERIFY(app.document()->busy());
  QVERIFY(!s->canManage());
  QVERIFY(!s->canOptimize());
  o->dismiss();
  QVERIFY(QTest::qWaitFor([&] { return !o->active(); }, 10000));
  QVERIFY(!app.document()->busy());
  QVERIFY(s->canOptimize());
  QCOMPARE(pr.getSavedSolution(0)->getDisassembly(), before);
  QVERIFY(!pr.getSavedSolution(0)->getPlay());

  // measured, then Close: still nothing stored
  s->optimizeTurns();
  QVERIFY(o->waitForResult(kSolveTimeout));
  QCOMPARE(o->state(), int(OptimizeController::Measured));
  QVERIFY(o->canKeep());
  QVERIFY(app.document()->busy());                // a result shown: nothing changes under it
  QVERIFY2(o->playText().startsWith(QStringLiteral("Play: at bevel 0.0320 this disassembly needs ")), qPrintable(o->playText()));
  QVERIFY2(o->playText().contains(QStringLiteral("The problem's play is 0.0810, margin +")), qPrintable(o->playText()));
  QVERIFY(o->bevelText().startsWith(QStringLiteral("Bevel: at play 0.0810 ")));
  o->dismiss();
  QVERIFY(!o->active());
  QVERIFY(!app.document()->busy());
  QCOMPARE(pr.getSavedSolution(0)->getDisassembly(), before);

  // measured and kept: the play with the solution, the turns' paths; the model stays
  QSignalSpy flash(s, &SolverController::flashRequested);
  s->optimizeTurns();
  QVERIFY(o->waitForResult(kSolveTimeout));
  QVERIFY(o->canKeep());
  s->keepOptimizedTurns();
  QVERIFY(!o->active());
  QVERIFY(!app.document()->busy());
  QVERIFY(app.document()->modified());
  const separation_c * after = pr.getSavedSolution(0)->getDisassembly();
  QVERIFY(after != nullptr);
  QCOMPARE(after->sumRotations(), turns);
  QCOMPARE(after->movesText(), moves);
  QVERIFY(pr.getSavedSolution(0)->getPlay().has_value());
  QVERIFY(pr.getSavedSolution(0)->getPlay()->upper > 0);
  QCOMPARE(pr.getRotationModel()->play, 0.081);
  QCOMPARE(pr.getRotationModel()->chamfer, 0.032);
  QCOMPARE(flash.last().at(0).toString(), QStringLiteral("The measured play is kept with the solution"));
  // the moves line says the play now; the player plays the kept paths
  QVERIFY2(s->selectedMoves().contains(QStringLiteral("play")), qPrintable(s->selectedMoves()));
  QCOMPARE(s->playerState(), int(SolverController::Playable));
  for (double at = 0; at < double(after->sumMoves()); at += 0.5) {
    s->seek(at);
    QVERIFY(s->sceneMesh() != nullptr);
  }
}

void TestSolver::optimizeTurnsRunningLetsTheDocumentGo() {
  /* quitting, or a Save from the discard dialog, while it measures: it
   * stops within a planner run and keeps nothing */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  const separation_c * before = pr.getSavedSolution(0)->getDisassembly();
  // the stored disassembly, at play 0.002: minutes of measuring
  s->optimizeTurns();
  QVERIFY(s->optimize()->running());
  QTest::qWait(200);
  QElapsedTimer t;
  t.start();
  s->stopAndWait();
  QVERIFY2(t.elapsed() < 10000, qPrintable(QString::number(t.elapsed())));
  QVERIFY(!s->optimize()->active());
  QVERIFY(!app.document()->busy());
  QCOMPARE(pr.getSavedSolution(0)->getDisassembly(), before);
  QVERIFY(!pr.getSavedSolution(0)->getPlay());
  // another document: nothing holds the old one
  QVERIFY(app.document()->loadPath(QStringLiteral("examples/PelikanBurr.xmpuzzle")));
}

void TestSolver::quittingStopsTheExplorersSearchAndOptimizeTurns() {
  /* review of #247, item 4: Quit stops whatever keeps the document busy,
   * not only the solve and the analysis */
  auto quitWhile = [](auto busyWith) {
    QTemporaryDir dir;
    App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
    app.settings()->setWorkerThreads(1);
    QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
    app.layout()->setWorkspace(LayoutController::Solver);
    SolverController * s = app.solver();
    s->selectProblem(0);
    s->selectRow(0);
    busyWith(app);
    DocumentController * d = app.document();
    QVERIFY(d->busy());
    QSignalSpy quit(d, &DocumentController::quitApproved);
    QSignalSpy asked(d, &DocumentController::confirmDiscardRequested);
    d->requestQuit();
    QVERIFY(d->quitWaiting());
    QVERIFY(QTest::qWaitFor([&] { return quit.count() + asked.count() > 0; }, 10000));
    QVERIFY(!d->busy());
  };
  // a slow Analyze all of the turning file: far longer than the wait
  quitWhile([](App & app) {
    SolverController * s = app.solver();
    MovementsController * m = s->movements();
    s->setRotationSearch(int(btui::RotationSearch::Slow));
    s->toggleExplorer(QStringLiteral("movements"));
    QVERIFY(QTest::qWaitFor([&] { return m->active(); }, kSolveTimeout));
    m->analyzeAll();
    QVERIFY(m->busy());
  });
  // minutes of measuring
  quitWhile([](App & app) {
    app.solver()->optimizeTurns();
    QVERIFY(app.solver()->optimize()->running());
  });
}

void TestSolver::anUndoBackToLessPlayAsksBeforeDroppingTurns() {
  /* R8: an undo or redo that brings back less play or bevel drops the
   * disassemblies that turn pieces, and one that brings back another can
   * start the search over, as the Puzzle tab's edit does; it asks first
   * (FLTK confirmHistoryDrop), each time */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Puzzle);
  DocumentController * d = app.document();
  const problem_c & pr = *d->session().puzzle().getProblem(0);
  app.puzzle()->refresh();
  const double play = pr.getRotationModel()->play;
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);

  // more play keeps the disassembly; undoing it brings back less
  QSignalSpy asked(d, &DocumentController::turnsDropRequested);
  app.puzzle()->setRotationModel(0.081, 0.032);
  app.puzzle()->confirmRotationModel();            // its search starts over
  QCOMPARE(pr.getRotationModel()->play, 0.081);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);
  QCOMPARE(asked.count(), 0);

  d->undo();
  QCOMPARE(asked.count(), 1);
  QCOMPARE(asked.last().at(0).toString(), QStringLiteral("Drop 1 disassembly?"));
  QVERIFY(asked.last().at(1).toString().startsWith(QStringLiteral("Undo brings back less play")));
  QCOMPARE(pr.getRotationModel()->play, 0.081);       // nothing yet
  d->resolveTurnsDrop(false);
  QCOMPARE(pr.getRotationModel()->play, 0.081);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);

  d->undo();
  QCOMPARE(asked.count(), 2);                         // every time
  d->resolveTurnsDrop(true);
  QCOMPARE(pr.getRotationModel()->play, play);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() == nullptr);
  QVERIFY(d->modified());                             // the history holds no disassembly

  // the redo gives more play again: nothing to ask
  d->redo();
  QCOMPARE(asked.count(), 2);
  QCOMPARE(pr.getRotationModel()->play, 0.081);

  // once it is solved again, the redo starts that search over: asked too
  // (review of #247, 2026-12-25)
  d->undo();
  QCOMPARE(asked.count(), 2);
  app.solver()->start();
  QVERIFY(QTest::qWaitFor([&] { return !app.solver()->solving(); }, kSolveTimeout));
  QCOMPARE(pr.getSolveState(), SS_SOLVED);
  d->redo();
  QCOMPARE(asked.count(), 3);
  QCOMPARE(asked.last().at(0).toString(), QStringLiteral("Start the search over?"));
  QVERIFY(asked.last().at(1).toString().startsWith(QStringLiteral("Redo brings back another play or bevel")));
  QVERIFY(!asked.last().at(1).toString().contains(QStringLiteral("disassembl")));
  QCOMPARE(asked.last().at(2).toString(), QStringLiteral("Change the pieces"));
  d->resolveTurnsDrop(false);
  QCOMPARE(pr.getSolveState(), SS_SOLVED);
  QCOMPARE(pr.getRotationModel()->play, play);
  d->redo();
  d->resolveTurnsDrop(true);
  QCOMPARE(asked.count(), 4);
  QCOMPARE(pr.getSolveState(), SS_UNKNOWN);
  QCOMPARE(pr.getRotationModel()->play, 0.081);
  QVERIFY(d->modified());
}

void TestSolver::aProblemWhosePiecesMayRotateIsSolvedWithTurns() {
  /* design/2026-12-13-qtgui-rotations.md, R4: AAA_most_rotations comes apart
   * only with turns */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  QVERIFY(s->rotates());                          // solved with turns before (D4)
  QCOMPARE(s->rotationSearch(), int(btui::RotationSearch::Balanced));
  QCOMPARE(s->changedOptions(), 0);

  // a loose model: the planner's turns pass sooner, and the test stays quick
  app.puzzle()->refresh();
  app.puzzle()->setRotationModel(0.081, 0.032);
  app.puzzle()->confirmRotationModel();            // its search starts over
  QCOMPARE(pr.getRotationModel()->play, 0.081);
  s->setDisassemble(true);
  s->start();
  QVERIFY(s->solving());
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(pr.getNumSolutions(), 1UL);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly()->sumRotations() > 0);
  // the search and the model it used are the problem's, in the file
  QVERIFY(pr.solvedWithRotationMode(ROTATION_BALANCED));
  QVERIFY(pr.getRotationModel());
  // once a free piece has slid out, pivots past the tables' reach are not
  // tried; burrTxt notes the same, and so does the Activity after the run
  QCOMPARE(s->activityText(), QStringLiteral("finished, turns may be missing"));
  QVERIFY2(s->activityTip().startsWith(QStringLiteral("Turns about pivots more than 5 cells from a turning cube")),
           qPrintable(s->activityTip()));

  // another rotation search: the results are not its
  s->setRotationSearch(int(btui::RotationSearch::Slow));
  QCOMPARE(s->changedOptions(), 1);
  QCOMPARE(s->activityText(), QStringLiteral("finished, with other rotation moves"));
  s->setRotationSearch(int(btui::RotationSearch::Balanced));
  QCOMPARE(s->activityText(), QStringLiteral("finished, turns may be missing"));

  // the pieces only slide: the assembly does not come apart
  app.puzzle()->refresh();                        // the problem it shows: the first
  app.puzzle()->setRotation(false);
  QVERIFY(!s->rotates());
  QCOMPARE(s->activityText(), QStringLiteral("finished, with other rotation moves"));
  s->start();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(pr.getNumAssemblies(), 1UL);
  QCOMPARE(pr.getNumSolutions(), 0UL);
  QVERIFY(pr.solvedWithRotationMode(ROTATION_OFF));
}

void TestSolver::theExplorerTurnsPiecesWhereTheyMayRotate() {
  /* design/2026-12-13-qtgui-rotations.md, R7: where the problem's pieces may
   * rotate, the Movements tree turns them; its tables are built on a worker
   * first, never on the GUI thread */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  QVERIFY(s->rotates());
  QVERIFY(s->canMovements());
  MovementsController * m = s->movements();

  // loading released the tables: the explorer waits for them, and says so
  releaseRotationTables();
  QSignalSpy ready(m, &MovementsController::tablesReady);
  s->toggleExplorer(QStringLiteral("movements"));
  QCOMPARE(s->explorer(), QStringLiteral("movements"));
  QVERIFY(!m->active());
  QVERIFY(m->preparing());
  QCOMPARE(m->note(), QStringLiteral("Preparing the turns…"));
  QCOMPARE(m->title(), QStringLiteral("Assembly #%1").arg(s->selectedNumber()));
  QVERIFY(QTest::qWaitFor([&] { return m->active(); }, kSolveTimeout));
  QCOMPARE(ready.count(), 1);
  QVERIFY(!m->preparing());
  QCOMPARE(m->rows()->count(), 1);

  // the stored path, turns and all, as the player plays it
  QVERIFY(m->pathTotal() > 0);
  s->transport(QStringLiteral("end"));
  QCOMPARE(m->pathFound(), m->pathTotal());

  // a turn's row: its axis and sense, tagged, said in words
  int turnRow = -1;
  for (int r = 0; r < m->rows()->count() && turnRow < 0; r++)
    if (m->rows()->value(r, QStringLiteral("tag")).toString() == QStringLiteral("turn"))
      turnRow = r;
  QVERIFY(turnRow > 0);
  // its arrow an icon (the bundled fonts have no ↺ ↻), then the axis
  QCOMPARE(m->rows()->value(turnRow, QStringLiteral("moveText")).toString(), QStringLiteral("x"));
  QVERIFY(m->rows()->value(turnRow, QStringLiteral("turn")).toInt() != MovementsController::NoTurn);
  QCOMPARE(m->rows()->value(0, QStringLiteral("turn")).toInt(), int(MovementsController::NoTurn));
  QVERIFY(m->rows()->value(turnRow, QStringLiteral("name")).toString().contains(QStringLiteral("a quarter turn about x")));

  // picked after its state, the scene turns the pieces along the move's path
  const int level = m->rows()->value(turnRow, QStringLiteral("level")).toInt();
  int parentRow = turnRow - 1;
  while (m->rows()->value(parentRow, QStringLiteral("level")).toInt() != level - 1)
    parentRow--;
  m->select(nodeAt(m, parentRow));
  QVERIFY(QTest::qWaitFor([&] { return !s->playing(); }, 1000));
  QTest::qWait(2 * Theme::instance()->durCollapse() + 50);
  m->select(nodeAt(m, turnRow));
  QVERIFY(m->selectedSentence().contains(QStringLiteral("make a quarter turn about x")));
  auto turning = [&] {
    for (unsigned p = 0; p < 8; p++) {
      piecePositions_c::turn_t t;
      if (m->scenePositions()->getTurn(p, &t))
        return true;
    }
    return false;
  };
  QVERIFY(QTest::qWaitFor(turning, 2000));
  QVERIFY(QTest::qWaitFor([&] { return !turning(); }, 2000));

  // pieces that only slide: the tree follows the path up to its first turn
  s->closeExplorer();
  app.puzzle()->refresh();
  app.puzzle()->setRotation(false);
  QVERIFY(!s->rotates());
  s->selectRow(0);
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(m->active());                            // nothing to build
  s->transport(QStringLiteral("end"));
  QVERIFY(m->pathFound() < m->pathTotal());
  for (int r = 0; r < m->rows()->count(); r++)
    QVERIFY(m->rows()->value(r, QStringLiteral("tag")).toString() != QStringLiteral("turn"));
  s->closeExplorer();
}

void TestSolver::anAnalysisTurnsPiecesWhereTheyMayRotate() {
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  // a loose model: the planner's turns pass sooner, and the test stays quick
  app.puzzle()->refresh();
  app.puzzle()->setRotationModel(0.081, 0.032);
  app.puzzle()->confirmRotationModel();            // its search starts over
  QCOMPARE(pr.getRotationModel()->play, 0.081);
  s->selectRow(0);
  s->deleteDisassembly(false);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() == nullptr);

  QVERIFY(s->canAnalyse());
  s->analyse(QStringLiteral("current"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly()->sumRotations() > 0);
  QCOMPARE(s->playerState(), int(SolverController::Playable));
}

namespace {
  /* a copy of the turning file whose problem stores no play and bevel and
   * whose pieces only slide, its assembly kept without its disassembly */
  QString slidingCopy(const QTemporaryDir & dir) {
    const QString path = dir.filePath(QStringLiteral("sliding.xmpuzzle"));
    const auto p = puzzle_c::load("test/data/turning-disassembly.xmpuzzle");
    problem_c & pr = *p->getProblem(0);
    pr.getSavedSolution(0)->setDisassembly(nullptr);
    pr.setRotations(false);
    pr.adoptRotationModel(std::nullopt);
    p->save(std::filesystem::path(path.toStdString()));
    return path;
  }

  /* a closed shell, its walls one cube thick, packed with unit cubes:
   * nothing slides, so an analysis looks for turns, and finds none */
  QString packedShell(const QTemporaryDir & dir, unsigned int sx, unsigned int sy, unsigned int sz) {
    const QString path = dir.filePath(QStringLiteral("shell.xmpuzzle"));
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    const unsigned int result = p.addShape(sx, sy, sz);
    const unsigned int shell = p.addShape(sx, sy, sz);
    const unsigned int cube = p.addShape(1, 1, 1);
    for (unsigned int x = 0; x < sx; x++)
      for (unsigned int y = 0; y < sy; y++)
        for (unsigned int z = 0; z < sz; z++) {
          p.getShape(result)->set(x, y, z, voxel_c::VX_FILLED);
          if (x == 0 || x + 1 == sx || y == 0 || y + 1 == sy || z == 0 || z + 1 == sz)
            p.getShape(shell)->set(x, y, z, voxel_c::VX_FILLED);
        }
    p.getShape(cube)->set(0, 0, 0, voxel_c::VX_FILLED);
    problem_c & pr = *p.getProblem(p.addProblem());
    pr.setResultId(result);
    pr.setShapeMaximum(shell, 1);
    pr.setShapeMaximum(cube, (sx - 2) * (sy - 2) * (sz - 2));
    pr.setRotations(true);
    p.save(std::filesystem::path(path.toStdString()));
    return path;
  }
}

void TestSolver::anAnalysisWithTurnsStoresThePiecesItCheckedThemFor() {
  /* the turns an analysis finds are proven for one play and bevel: the
   * problem stores them, as a solve's does, so that the file names them and
   * an undo that makes the pieces slide again asks, and drops, what turns */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(slidingCopy(dir)));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  DocumentController * d = app.document();
  s->selectProblem(0);
  const problem_c & pr = *d->session().puzzle().getProblem(0);
  QVERIFY(!pr.getRotationModel());

  // an analysis that only slides says nothing of the pieces
  s->selectRow(0);
  s->analyse(QStringLiteral("current"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QVERIFY(!pr.getRotationModel());
  QVERIFY(!pr.getRotations());

  app.puzzle()->refresh();
  app.puzzle()->setRotation(true);
  QVERIFY(s->rotates());
  s->setDisassemble(false);                       // the list shows it, apart or not
  s->selectRow(0);
  s->analyse(QStringLiteral("current"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() != nullptr);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly()->sumRotations() > 0);
  QVERIFY(pr.getRotationModel());
  QCOMPARE(pr.getRotationModel()->play, turnModel.play);
  QCOMPARE(pr.getRotationModel()->chamfer, turnModel.chamfer);

  QSignalSpy asked(d, &DocumentController::turnsDropRequested);
  d->undo();
  QCOMPARE(asked.count(), 1);
  QCOMPARE(asked.last().at(0).toString(), QStringLiteral("Drop 1 disassembly?"));
  QVERIFY(pr.getRotations());                     // nothing yet
  d->resolveTurnsDrop(true);
  QVERIFY(!pr.getRotations());
  QCOMPARE(rotationModelOf(pr).play, slideModel.play);
  QVERIFY(pr.getSavedSolution(0)->getDisassembly() == nullptr);
}

void TestSolver::aContinueAfterPrepareStoresThePiecesItsTurnsAreFor() {
  // Prepare disassembles nothing and stores none; the Continue after it does
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(slidingCopy(dir)));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  app.puzzle()->refresh();
  app.puzzle()->setRotation(true);
  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  s->setDisassemble(true);
  s->prepare();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QVERIFY(s->canContinue());
  QVERIFY(!pr.getRotationModel());
  s->resume();
  QVERIFY(s->solving());
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(pr.getSolveState(), SS_SOLVED);
  QVERIFY(pr.getRotationModel());
  QCOMPARE(pr.getRotationModel()->play, turnModel.play);
  QCOMPARE(pr.getRotationModel()->chamfer, turnModel.chamfer);
}

void TestSolver::aMoreThoroughRotationSearchForgetsWhatCouldNotBeTakenApart() {
  /* "cannot be taken apart" is the word of the Rotation search that said it:
   * a more thorough one tries turns that one did not */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(packedShell(dir, 3, 3, 4)));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->setDisassemble(false);
  s->start();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->shownCount(), 1);
  s->selectRow(0);

  QSignalSpy flash(s, &SolverController::flashRequested);
  auto analyse = [&](const char * which) {
    s->analyse(QString::fromLatin1(which));
    return QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout);
  };
  s->setRotationSearch(int(btui::RotationSearch::Fast));
  QVERIFY(analyse("all"));
  QCOMPARE(s->selectedDa(), int(btui::DaState::Cannot));
  QVERIFY(analyse("missing"));
  QCOMPARE(flash.last().at(0).toString(), QStringLiteral("Nothing to analyse"));

  // another option says nothing of the turns
  s->setThoroughRotation(!s->thoroughRotation());
  QCOMPARE(s->selectedDa(), int(btui::DaState::Cannot));

  for (const btui::RotationSearch more : { btui::RotationSearch::Balanced, btui::RotationSearch::Slow }) {
    s->setRotationSearch(int(more));
    QCOMPARE(s->selectedDa(), int(btui::DaState::NotChecked));
    QCOMPARE(s->playerState(), int(SolverController::NotChecked));
    QVERIFY(analyse("missing"));
    QCOMPARE(flash.last().at(0).toString(), QStringLiteral("1 assembly analysed"));
    QCOMPARE(s->selectedDa(), int(btui::DaState::Cannot));
  }

  // what Slow could not take apart, the quicker ones cannot either
  s->setRotationSearch(int(btui::RotationSearch::Fast));
  QCOMPARE(s->selectedDa(), int(btui::DaState::Cannot));

  // changed while the analysis runs: its word is not the new search's
  s->analyse(QStringLiteral("all"));
  QVERIFY(s->analysing());
  s->setRotationSearch(int(btui::RotationSearch::Slow));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QCOMPARE(s->selectedDa(), int(btui::DaState::NotChecked));
}

void TestSolver::anAnalysisThatSkippedTurnsGivesNoFinalVerdict() {
  /* 32 cubes in their shell: 33 pieces are more than turns can address, so
   * none was looked for, and the assembly may come apart after all */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(packedShell(dir, 4, 6, 6)));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->setDisassemble(false);
  s->start();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->shownCount(), 1);
  s->selectRow(0);

  QSignalSpy flash(s, &SolverController::flashRequested);
  for (const char * which : { "all", "missing" }) {       // not left out as known
    s->analyse(QString::fromLatin1(which));
    QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
    QCOMPARE(flash.last().at(0).toString(), QStringLiteral("1 assembly analysed. It did not come apart, but turns may be missing"));
    QCOMPARE(s->selectedDa(), int(btui::DaState::NotChecked));
    QCOMPARE(s->playerState(), int(SolverController::NotChecked));
  }

  // without turns none is skipped: the verdict is final
  app.puzzle()->refresh();
  app.puzzle()->setRotation(false);
  s->selectRow(0);
  s->analyse(QStringLiteral("all"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QCOMPARE(s->selectedDa(), int(btui::DaState::Cannot));
}

void TestSolver::anErrorWhileTheExplorerSearchesWaitsForItsWorker() {
  /* Analyze all posts the next state to the worker, then tells the views: an
   * exception from one of them ends the search, whose memory the worker uses
   * until it has given up. Slow: a state takes long enough for the worker to
   * be in the midst of one. Memory freed too early shows under a memory
   * checker (ASan, libgmalloc) and only now and then without one. */
  QTemporaryDir dir;
  // the error's rescue file goes beside the puzzle
  const QString path = dir.filePath(QStringLiteral("turning.xmpuzzle"));
  QVERIFY(QFile::copy(QStringLiteral("test/data/turning-disassembly.xmpuzzle"), path));
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(path));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->setRotationSearch(int(btui::RotationSearch::Slow));
  s->selectRow(0);
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(QTest::qWaitFor([&] { return m->active(); }, kSolveTimeout));

  QSignalSpy reported(&app, &App::internalError);
  bool fail = false;
  connect(m, &MovementsController::changed, this, [&] {
    if (std::exchange(fail, false))
      throw std::bad_alloc();
  });
  for (int round = 1; round <= 3; round++) {
    m->analyzeAll();
    QVERIFY(m->busy());
    fail = true;
    QVERIFY(QTest::qWaitFor([&] { return reported.count() == round; }, kSolveTimeout));
    QVERIFY(!m->busy());
    QVERIFY(!app.document()->busy());
    QVERIFY(m->active());
  }

  // the tree goes on: what is left of it is searched as before
  m->analyzeAll();
  QVERIFY(m->busy());
  m->analyzeAll();                                 // Stop
  QVERIFY(settled(m));
  QCOMPARE(reported.count(), 3);
  s->closeExplorer();
}

void TestSolver::theMovesSayTheTurnsAndThePlay() {
  // legacy's moves line: the turns, and the play measured (burrTxt -P, Optimize turns)
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  const separation_c * d = app.document()->session().puzzle().getProblem(0)->getSavedSolution(0)->getDisassembly();
  const unsigned turns = d->sumRotations();
  QVERIFY(turns > 0);
  const QString turnWords = turns == 1 ? QStringLiteral("1 turn") : QStringLiteral("%1 turns").arg(turns);
  QCOMPARE(s->selectedMoves(), QStringLiteral("%1 · %2").arg(d->sumMoves()).arg(turnWords));
  QVERIFY(s->selectedMovesTip().isEmpty());

  app.document()->editResults([](puzzle_c & p) {
    solutionPlay_t play;
    play.upper = 0.004;
    play.lower = 0.0021;
    play.bevel = 0.03;
    p.getProblem(0)->getSavedSolution(0)->setPlay(play);
  });
  QVERIFY(s->selectedMoves().endsWith(QStringLiteral(" · play 0.002–0.004")));
  QCOMPARE(s->selectedMovesTip(),
           QStringLiteral("It works at play 0.0040; no motion the planner tries works below 0.0021. Both at bevel 0.0300."));
}

void TestSolver::solutionsSharingANumberAreSelectedAndAnalysedApart() {
  /* A file whose solutions carry no asmNum (older files) reads them all as
   * assembly 0: each row is still its own, for the selection, the scene,
   * an analysis and a removal. */
  QString path;
  QTemporaryDir dir;
  {
    SolverFixture f;
    QVERIFY(f.solve(false));
    std::ostringstream out;
    f.app->document()->session().puzzle().save(out);
    std::string text = out.str();
    const std::string attr = " asmNum=\"";
    for (size_t at = text.find(attr); at != std::string::npos; at = text.find(attr, at))
      text.erase(at, text.find('"', at + attr.size()) + 1 - at);
    path = dir.filePath(QStringLiteral("numberless.xmpuzzle"));
    std::ofstream(path.toStdString(), std::ios::binary) << text;
  }
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(path));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  QCOMPARE(s->shownCount(), 12);
  const problem_c & pr = *app.document()->session().puzzle().getProblem(0);
  QCOMPARE(pr.getSavedSolution(5)->getAssemblyNumber(), 0u);

  // each row selects its own solution, and the view tag says which
  s->selectRow(0);
  s->selectRow(5);
  QCOMPARE(s->selectedRow(), 5);
  QCOMPARE(s->tagText(), QStringLiteral("Solution 6 of 12"));

  // Analyse this one: its result goes to it, not to the first of number 0
  s->analyse(QStringLiteral("current"));
  QVERIFY(QTest::qWaitFor([&] { return !s->analysing(); }, kSolveTimeout));
  QCOMPARE(s->selectedRow(), 5);
  QVERIFY(s->selectedDa() != int(btui::DaState::NotChecked));
  s->selectRow(0);
  QCOMPARE(s->selectedDa(), int(btui::DaState::NotChecked));

  // a removal above it: the analysed one keeps its verdict and its selection
  s->selectRow(5);
  const int verdict = s->selectedDa();
  s->removeSolutions(int(btui::RemoveKind::Before));
  QCOMPARE(s->shownCount(), 7);
  QCOMPARE(s->selectedRow(), 0);
  QCOMPARE(s->selectedDa(), verdict);
  for (int row = 1; row < 7; row++) {            // a mark that did not move would land on one of these
    s->selectRow(row);
    QCOMPARE(s->selectedDa(), int(btui::DaState::NotChecked));
  }
}

void TestSolver::shapesOfOneNameExportToFilesOfTheirOwn() {
  // legacy pieceFileNames (now btui's): clashing names get S<n>_ in front
  SolverFixture f(false);
  QVERIFY(f.app->document()->editStructure(-1, [](puzzle_c & p) {
    for (unsigned i = 0; i < p.getNumberOfShapes(); i++)
      p.getShape(i)->setName("piece");
    return true;
  }));
  f.solver()->selectRow(0);
  const QList<int> shapes = f.solver()->selectedShapes();
  QVERIFY(shapes.size() > 1);
  StlExportController * stl = f.app->stl();
  stl->setSolutionShapes(shapes);
  stl->begin();
  QTemporaryDir out;
  const QUrl folder = QUrl::fromLocalFile(out.path());
  QCOMPARE(stl->exportSolution(folder), int(shapes.size()));
  const QStringList files = QDir(out.path()).entryList({ QStringLiteral("*.stl") });
  QCOMPARE(files.size(), shapes.size());
  for (int shape : shapes)
    QVERIFY2(files.contains(QStringLiteral("S%1_piece.stl").arg(shape + 1)), qPrintable(files.join(u' ')));
  QCOMPARE(stl->existingSolutionFiles(folder), int(shapes.size()));
  stl->end();
}

void TestSolver::theViewTagHasAShortAndAStackedForm() {
  // what the view tag falls back to where "Solution 1 of 12" does not fit
  SolverFixture f;
  QVERIFY(f.solve(false));
  SolverController * s = f.solver();
  s->selectRow(1);
  QCOMPARE(s->tagText(), QStringLiteral("Solution 2 of 12"));
  QCOMPARE(s->tagShortText(), QStringLiteral("Soln 2/12"));
  QCOMPARE(s->tagStackedText(), QStringLiteral("Solution\n2 of 12"));
}

void TestSolver::skippedTurnsSayWhyAfterTheRunEnds() {
  /* R4 of design/2026-12-13-qtgui-rotations.md: a run that skipped turns
   * says "turns may be missing", and the Activity's tooltip says why, as
   * burrTxt's notes do -- also once the run has ended, until the next one.
   * A closed shell round 32 packed unit cubes: nothing slides, so turns
   * are looked for, and 33 pieces are more than turns can address */
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("shell.xmpuzzle"));
  {
    puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
    const unsigned int result = p.addShape(4, 6, 6);
    const unsigned int shell = p.addShape(4, 6, 6);
    const unsigned int cube = p.addShape(1, 1, 1);
    for (unsigned int x = 0; x < 4; x++)
      for (unsigned int y = 0; y < 6; y++)
        for (unsigned int z = 0; z < 6; z++) {
          p.getShape(result)->set(x, y, z, voxel_c::VX_FILLED);
          const bool inside = x >= 1 && x <= 2 && y >= 1 && y <= 4 && z >= 1 && z <= 4;
          if (!inside)
            p.getShape(shell)->set(x, y, z, voxel_c::VX_FILLED);
        }
    p.getShape(cube)->set(0, 0, 0, voxel_c::VX_FILLED);
    problem_c & pr = *p.getProblem(p.addProblem());
    pr.setResultId(result);
    pr.setShapeMaximum(shell, 1);
    pr.setShapeMaximum(cube, 32);
    pr.setRotations(true);
    p.save(std::filesystem::path(path.toStdString()));
  }
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(path));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->resetOptions();
  s->selectProblem(0);
  QVERIFY(s->activityTip().isEmpty());

  s->setDisassemble(true);
  s->start();
  QVERIFY(s->solving());
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QCOMPARE(s->assembliesText(), QStringLiteral("1"));
  QCOMPARE(s->solutionsText(), QStringLiteral("0"));   // it cannot come apart
  QVERIFY2(s->activityText().endsWith(QStringLiteral(", turns may be missing")), qPrintable(s->activityText()));
  QCOMPARE(s->activityTip(), QStringLiteral("Rotation moves were not considered in (sub)problems of more than 32 pieces."));

  // an Assemblies-only run turns nothing: the reason goes with the note
  s->setDisassemble(false);
  s->start();
  QVERIFY(QTest::qWaitFor([&] { return !s->solving(); }, kSolveTimeout));
  QVERIFY(!s->activityText().contains(QStringLiteral("turns may be missing")));
  QVERIFY(s->activityTip().isEmpty());
}

void TestSolver::theExplorerSearchesTurnsAsTheSolveDoesAndStopCutsItShort() {
  /* R4 of design/2026-12-13-qtgui-rotations.md: the Movements tree searches
   * turns with the Rotation search a solve would use, on a worker; another
   * Rotation search opens another tree, and Stop cuts the planner short,
   * the tree going on as before */
  QTemporaryDir dir;
  App app(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
  app.settings()->setWorkerThreads(1);
  QVERIFY(app.document()->loadPath(QStringLiteral("test/data/turning-disassembly.xmpuzzle")));
  app.layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = app.solver();
  s->selectProblem(0);
  s->selectRow(0);
  MovementsController * m = s->movements();
  s->toggleExplorer(QStringLiteral("movements"));
  QVERIFY(QTest::qWaitFor([&] { return m->active(); }, kSolveTimeout));
  m->analyze();
  QVERIFY(settled(m));
  QVERIFY(m->rows()->count() > 1);

  // Slow: the planner decides every turn the fixed paths cannot make
  s->setRotationSearch(int(btui::RotationSearch::Slow));
  QVERIFY(QTest::qWaitFor([&] { return m->active(); }, kSolveTimeout));
  QCOMPARE(m->rows()->count(), 1);                 // a tree of its own, at the assembly
  m->analyzeAll();
  QVERIFY(m->busy());
  QTest::qWait(300);
  QVERIFY2(m->busy(), "a slow Analyze all of the turning file runs for longer than this");
  QVERIFY(app.document()->busy());
  QElapsedTimer stop;
  stop.start();
  m->analyzeAll();                                 // Stop
  QVERIFY(m->busy());                              // until the worker has given up
  QCOMPARE(m->note(), QStringLiteral("Stopping…"));
  QVERIFY(settled(m));
  QVERIFY2(stop.elapsed() < 3000, qPrintable(QString::number(stop.elapsed())));
  QVERIFY(m->note().startsWith(QStringLiteral("Analyze all stopped")));
  QVERIFY(!app.document()->busy());

  // the tree goes on: the stored path, turns and all, and Analyze where it stopped
  // (what a resumed context decides: test_ui_movementtree.cpp)
  s->transport(QStringLiteral("end"));
  QCOMPARE(m->pathFound(), m->pathTotal());
  int turns = 0, fresh = -1;
  for (int r = 0; r < m->rows()->count(); r++) {
    if (m->rows()->value(r, QStringLiteral("tag")).toString() == QStringLiteral("turn"))
      turns++;
    if (fresh < 0 && m->rows()->value(r, QStringLiteral("marker")).toInt() == MovementsController::Analyze)
      fresh = nodeAt(m, r);
  }
  QVERIFY(turns >= 1);
  // the state the Stop cut short need not be among the rows shown: when every
  // state shown was searched, there is nothing here to analyze again
  if (fresh >= 0) {
    m->analyzeNode(fresh);
    QVERIFY(m->busy());
    QVERIFY(settled(m));
    QVERIFY2(m->note().startsWith(QStringLiteral("Found")) || m->note().startsWith(QStringLiteral("No new moves")),
             qPrintable(m->note()));
  }

  // closing mid-search does not wait for the planner either
  m->select(0);
  m->analyzeAll();
  QVERIFY(m->busy());
  stop.restart();
  s->closeExplorer();
  QVERIFY(!m->busy());
  QVERIFY2(stop.elapsed() < 3000, qPrintable(QString::number(stop.elapsed())));
  QVERIFY(!app.document()->busy());
}
