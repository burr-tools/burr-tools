/* The Solver workspace's test class (test_solver.cpp), run by test_qtgui.cpp's
 * main(). In a header so moc sees it.
 */
#ifndef BTTEST_TEST_SOLVER_H
#define BTTEST_TEST_SOLVER_H

#include <QObject>

/* SolverController, the busy gate and the Solver scene (C19, C20, C21) */
class TestSolver : public QObject {
  Q_OBJECT
private slots:
  void aStoredResultOpensWithItsWayOfChecking();
  void aRunFindsTheSolutionsAndMarksTheFileUnsaved();
  void theDocumentIsBusyWhileASolveRuns();
  void nothingChangesThePuzzleWhileBusy();
  void theListShowsWhatComesApartWhenTheDisassemblyIsChecked();
  void theHeadersSortAndReverse();
  void theHighestLevelComesFirstAndIsFollowed();
  void theListAndTheSeeThroughWireframesAreRemembered();
  void removingIsNotAnUndoStepAndKeepsTheSelection();
  void theRemovePreviewMarksExactlyItsRows();
  void analysingStoresDisassembliesInTheBackground();
  void aSolveAddsRowsInPlaceAndSparesAHiddenList();
  void thePlayerStepsPlaysAndSeeks();
  void theKeyMapMovesThroughSolutionsAndMoves();
  void aChipCyclesSolidWireframeHidden();
  void theSceneFollowsTheVoxelColourView();
  void theSceneIsFramedUnderTheToolbarAndClipsNoMovingPiece();
  void aPreparedSearchContinuesToItsEnd();
  void movementsOpensASolutionWithOrWithoutItsDisassembly();
  void theMovementsExplorerFoldsTheLeftCardAndWidensTheRight();
  void theExplorerAnalyzesJumpsALoopAndPrunes();
  void theExplorerFollowsThePlayerAndAPickedRowStopsIt();
  void hoveringAMoveBelowTheSelectionLightsItsPieces();
  void theExplorersWordsCountAsThePlayerDoes();
  void theExplorerKeepsUpWithTheColoursAndTheDisassembly();
  void theExplorersKeysWalkTheTree();
  void analyzeAllRunsInSlicesAndStops();
  void analyzeAllTakesManyStatesACall();
  void moreLoopsThanLanesDrawTheLitOneAlone();
  void theExplorerOpensEmptyAndFollowsFromThePlayersNextMove();
  void optionsArePerProblemAndCountTheirChanges();
  void aSolutionExportsEachPlacedShapeOnce();
  void theSolversErrorsAreSaidInItsWords();
  void aGridWithoutADisassemblerRefusesTheCheck();
  void aProblemWithoutAResultDoesNotRun();
  void everySearchOptionCountsAsAChange();
  void theRestOfTheKeyMap();
  void stopPausesAndContinueFinishes();
  void escPausesOnlyWhilePlaying();
  void theEmptyListSaysWhy();
  void optionsFollowTheirProblemThroughAnUndo();
  void scrubbingSelectsAtOnceAndDrawsOnceAFrame();
  void theExplorerFollowsTheSelectionWithOrWithoutADisassembly();
  void quittingStopsTheSolverFirst();
  void quittingStopsAnAnalysisWithoutWaitingForIt();
  void stopEndsAnAnalysis();
  void stopEndsAnAnalysisFromAnotherProblem();
  void aContinueThatResetsTheSearchMarksTheFileUnsaved();
  void anUndoThatCostsSolutionsAsksOnceASession();
  void anAnalysisThatFindsNothingKeepsATurningDisassembly();
  void aProblemWhosePiecesMayRotateIsSolvedWithTurns();
  void anAnalysisTurnsPiecesWhereTheyMayRotate();
  void anAnalysisWithTurnsStoresThePiecesItCheckedThemFor();
  void aContinueAfterPrepareStoresThePiecesItsTurnsAreFor();
  void aMoreThoroughRotationSearchForgetsWhatCouldNotBeTakenApart();
  void anAnalysisThatSkippedTurnsGivesNoFinalVerdict();
  void anErrorWhileTheExplorerSearchesWaitsForItsWorker();
  void theExplorerTurnsPiecesWhereTheyMayRotate();
  void optimizeTurnsMeasuresAndKeepsOnlyWhenAsked();
  void optimizeTurnsRunningLetsTheDocumentGo();
  void quittingStopsTheExplorersSearchAndOptimizeTurns();
  void anUndoBackToLessPlayAsksBeforeDroppingTurns();
  void skippedTurnsSayWhyAfterTheRunEnds();
  void theExplorerSearchesTurnsAsTheSolveDoesAndStopCutsItShort();
  void theMovesSayTheTurnsAndThePlay();
  void solutionsSharingANumberAreSelectedAndAnalysedApart();
  void shapesOfOneNameExportToFilesOfTheirOwn();
  void theViewTagHasAShortAndAStackedForm();
};

#endif
