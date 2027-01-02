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
#ifndef BTTEST_TEST_LOG_H
#define BTTEST_TEST_LOG_H

#include <QObject>

/* The log (LogController): what each part of the program leaves in it. What
 * keys and clicks leave (InputLog) on the program's own controls needs its
 * window: qml/tst_log.qml. */
class TestLog : public QObject {
  Q_OBJECT
private slots:
  void startsWithTheProgramAndThePuzzle();
  void anEditSaysWhatItChanged();
  void aStrokeIsOneEntry();
  void oneUndoStepIsOneEntry();
  void undoAndRedoNameTheEdit();
  void anUndoDuringAStrokeSaysSo();
  void aRedoDuringAStrokeLogsTheStroke();
  void problemEditsArePuzzleEntries();
  void aRunLeavesItsSettingsAndItsOutcome();
  void aStoppedRunSaysSo();
  void anAnalysisIsLogged();
  void removedSolutionsAreNoUndoStep();
  void filesAreLogged();
  void aFileThatCannotBeDroppedIsLogged();
  void exportsAreLogged();
  void aFailedExportIsOneLine();
  void whatIsRefusedIsAWarning();
  void anInternalErrorIsAnError();
  void qtsWarningsAreLogged();
  void theInputLogWatchesOnlyWhatThereIs();
  void countersCountAndKeepTheWorst();
  void categoriesFilter();
  void theSearchFilters();
  void theSelectedEntryIsShownInFull();
  void theSelectionStaysOnItsEntry();
  void escapeGoesStepByStep();
  void copiesAsText();
  void theListFollowsTheLog();
  void aFullLogKeepsItsListAndSelection();
  void whatAnInputDidTakesItsDetails();
  void whatEndsByItselfNamesNoInput();
  void theSameRefusalAgainIsCounted();
  void anErrorNamesTheInput();
  void aSecondInputTakesOverTheEditItAddsTo();
  void theWheelDuringADragIsPartOfIt();
  void aTouchIsAnInput();
  void theSystemsMenuIsAnInput();
  void aShortcutNobodyTookNamesItsCommand();
  void theLogKeepsUp();
};

#endif
