#ifndef TEST_LOADING_H
#define TEST_LOADING_H

#include <QObject>

/* A large file shown while it is read (DocumentController::readOnly): until
 * all of it is in the puzzle can be looked at, in every workspace, and
 * nothing changes it, solves it or saves it; what replaces it goes ahead.
 * Every file stages here, and is put in step by step. */
class TestLoading : public QObject {
  Q_OBJECT

private slots:
  void nothingStartsWhileAFileOpensOverASolvablePuzzle();
  void thePuzzleFillsUpReadOnlyAndIsWholeAtTheEnd();
  void noEditGetsThroughWhileItIsRead_data();
  void noEditGetsThroughWhileItIsRead();
  void theSolverTakesItsOptionsFromTheSolutionsOnceTheyAreIn();
  void optionsChosenWhileItIsReadStay();
  void theSolverEndsOnTheSolutionOneReadAtOnceSelects_data();
  void theSolverEndsOnTheSolutionOneReadAtOnceSelects();
  void aSolutionChosenWhileItIsReadStays();
  void aVersion3FileShowsWholeWithItsSettings();
  void anotherDocumentStopsTheReading();
  void quittingWhileItIsReadAsksNothing();
  void aFileCutShortIsKeptButNotSavedOver();
  void aFileThatDoesNotOpenLeavesTheDocumentAsItWas();
  void aSolutionThatDoesNotReadIsLeftOut();
  void theFilesOfTheCommandLineWaitForEachOther();
  void theStatusBarSaysWhyNothingCanBeChanged();
};

#endif
