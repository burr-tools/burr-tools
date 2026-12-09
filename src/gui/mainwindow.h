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
#ifndef __MAINWINDOW_H__
#define __MAINWINDOW_H__

#include "Images.h"

#include "Layouter.h"
#include "solveprogresscache.h"
#include "../lib/solver_config.h"

#include <iosfwd>
#include <memory>

class rotationContext_c;
struct solverSpec_t;
#include <string>

class VoxelEditGroup_c;
class ChangeSize;
class ToolTab;
class voxel_c;
class updateChecker_c;
class puzzle_c;
class puzzleHistory_c;
class problem_c;
class problemSolve_c;
class disasmToMoves_c;
class gridType_c;
class guiGridType_c;
class layouter_c;
class LToggleButton_c;
class Fl_Image;

class PieceSelector;
class ProblemSelector;
class ColorSelector;
class ResultViewer_c;
class PiecesList;
class PieceVisibility;
class ColorConstraintsEdit;
class ToolTabContainer;
class ButtonGroup_c;
class FlatButton;
class LStatusLine;
class LBlockListGroup_c;
class LView3dGroup;

class Fl_Tabs;
class Fl_Group;
class Fl_Check_Button;
class Fl_Value_Output;
class Fl_Output;
class Fl_Value_Slider;
class Fl_Value_Input;
class Fl_Menu_Bar;
class Fl_Choice;
class Fl_Progress;

class mainWindow_c : public LFl_Double_Window {

  std::unique_ptr<puzzle_c> puzzle;
  std::unique_ptr<guiGridType_c> ggt;  // this is the guigridtype for the puzzle, is must always be in sync
  std::string fname;
  std::unique_ptr<disasmToMoves_c> disassemble;
  std::unique_ptr<problemSolve_c> assmThread;
  bool SolutionEmpty;

  /* What the solve tab last painted for each problem.
   *
   * assmThread is destroyed the moment the worker reports ACT_PAUSING, and the
   * assembler that outlives it reports progress from live search state the
   * abort has already unwound. Without this the bar drops to 0% and the time
   * estimate vanishes the instant the user presses Stop, losing numbers that
   * were on screen a moment before. updateInterface() writes a snapshot on
   * every poll of a running solve and falls back to it when there is no
   * worker to ask.
   */
  solveProgressCache_c solveProgress;

  /* While a problem is being solved the view can track a solution as the list
   * changes underneath it. Two clear states:
   *   followingTail - if true, we follow the END of the list. What the end is
   *                   depends on followSortBy: at -1 (initial, no sort chosen)
   *                   it is simply the last/newest solution and we ride it; at
   *                   a value sort (level/moves/pieces) it is the best and we
   *                   jump to it only when a new solution strictly beats our
   *                   value (a tie does not bump us). Never true under number
   *                   sort, whose end is just the ever-newest.
   *   followAssembly - when NOT followingTail, the assembly number of the one
   *                   solution we sit on by identity (-1 = tracking nothing).
   *                   Also holds the tracked end while followingTail.
   *   followSortBy  - the sort in effect: -1 initial, 0 number, 1 level,
   *                   2 moves, 3 pieces. Defines "better" and the end.
   *   renderedAssembly - assembly number currently shown, so we only rebuild
   *                   the 3D view (which resets the camera) when it changes.
   */
  bool followingTail;
  int followAssembly;
  int followSortBy;
  int renderedAssembly;

  // record what the view should track, given the currently selected index
  void rememberFollow(problem_c * pr, unsigned int idx);

  /* Drop solveProgress entries that no longer describe anything: problems the
   * puzzle no longer has, and problems an edit has reset to SS_UNKNOWN.
   */
  void pruneSolveProgress(void);

  std::unique_ptr<puzzleHistory_c> puzzleHistory;
  int editSymmetries;

  /* Re-entrancy guard for openFromSystem(): true while a system-open request
   * is being handled, so a nested one (see openFromSystem()'s comment) is
   * ignored instead of stacking a second confirmDiscard() dialog. */
  bool handlingSystemOpen;

  /* last published menu activation state, so the system menu bar is only
   * rebuilt when it actually changes */
  bool menuExportActive;
  bool menuSTLActive;
  bool menuUndoActive;
  bool menuRedoActive;

  bool expertMode;

  pixmapList_c pm;

  Fl_Tabs *TaskSelectionTab;
  layouter_c *TabPieces;
  Fl_Group *MinSizeSelector;

  PieceSelector * PcSel;
  ProblemSelector * problemSelector;
  ProblemSelector * solutionProblem;
  ColorSelector * colorAssignmentSelector;
  PieceSelector * shapeAssignmentSelector;
  ResultViewer_c * problemResult;
  PiecesList * PiecesCountList;
  PieceVisibility * PcVis;
  ColorConstraintsEdit * colconstrList;

  layouter_c *TabProblems;

  ToolTabContainer * pieceTools;
  ButtonGroup_c *editChoice;
  ButtonGroup_c *editMode;

  layouter_c *TabSolve;
  Fl_Check_Button *SolveDisasm, *JustCount, *DropDisassemblies, *CompleteRotations;
  /* Rotation moves: Off, Fast, Balanced, Slow (rotationMode()); per solve,
   * never saved */
  Fl_Choice *RotationMoves;
  /* the mode RotationMoves chooses, ROTATION_OFF for off */
  rotationMode_e rotationMode(void) const;
  /* the selected problem's model for rotation moves: play and bevel of its pieces */
  Fl_Value_Input *RotationPlay, *RotationBevel;

  /* the solver settings for this GUI: its preferences, the rest from the
   * environment and the defaults (solverConfig_t); false, after telling the
   * user, when a BURRTOOLS_ variable is malformed */
  bool solverSettings(solverSettings_t & out);

  /* the rotation context for disassembling the given problem right here
   * with the mode RotationMoves chooses, nullptr when it is off */
  std::shared_ptr<rotationContext_c> rotationContextForGui(std::shared_ptr<const solverSpec_t> pr, const solverSettings_t & settings);

  FlatButton *BtnPrepare, *BtnStart, *BtnCont, *BtnStop, *BtnPlacement, *BtnMovement;
  FlatButton *BtnNewShape, *BtnDelShape, *BtnCpyShape, *BtnRenShape, *BtnShapeLeft, *BtnShapeRight, *BtnWeightInc, *BtnWeightDec;
  FlatButton *BtnNewColor, *BtnDelColor, *BtnChnColor;
  FlatButton *BtnNewProb, *BtnDelProb, *BtnCpyProb, *BtnRenProb, *BtnProbLeft, *BtnProbRight;
  FlatButton *BtnColSrtPc, *BtnColSrtRes, *BtnColAdd, *BtnColRem;
  FlatButton *BtnSetResult, *BtnAddShape, *BtnRemShape, *BtnMinZero, *BtnAddAll, *BtnRemAll, *BtnSetAllRange, *BtnGroup, *BtnProbShapeLeft, *BtnProbShapeRight;

  Fl_Progress *SolvingProgress;
  Fl_Value_Output *OutputAssemblies;
  Fl_Value_Output *OutputSolutions;
  Fl_Output *OutputActivity;
  Fl_Check_Button *ReducePositions;
  Fl_Value_Slider *SolutionSel;
  Fl_Value_Slider *SolutionAnim;
  Fl_Value_Output *SolutionsInfo;
  Fl_Output *MovesInfo;

  Fl_Output *TimeUsed, *TimeEst;

  LView3dGroup * View3D;

  Fl_Group *MinSizeTools;
  Fl_Menu_Bar *MainMenu;
  LStatusLine *StatusLine;

  ColorSelector * colorSelector;

  VoxelEditGroup_c *pieceEdit;

  Fl_Choice * sortMethod;
  Fl_Value_Input *solDrop, *solLimit;

  Fl_Value_Output *SolutionNumber, *AssemblyNumber;

  FlatButton *BtnSrtFind, *BtnSrtLevel, *BtnSrtMoves, *BtnSrtPieces;
  FlatButton *BtnDelAll, *BtnDelBefore, *BtnDelAt, *BtnDelAfter, *BtnDelDisasm;
  FlatButton *BtnDisasmDel, *BtnDisasmDelAll, *BtnDisasmAdd, *BtnDisasmAddAll, *BtnDisasmAddMissing;
  FlatButton *BtnExportSolutionSTL;
  FlatButton *BtnOptimizeTurns;

  // the zoom levels for all 3 tabs independent, so that the problem
  // tab can have a wider view
  double ViewSizes[3];
  int currentTab;

  /* ViewSizes[1] only records the Problems-tab zoom left behind on the *first*
   * tab switch away from it (see cb_TaskSelectionTab); it says nothing about
   * whether the user has manually zoomed while still sitting on that tab. This
   * flag tracks that directly, so a manual zoom always wins over auto-fit and
   * keeps winning, independent of tab-switch history. Set from View3D's zoom
   * change callback (cb_View3dZoomChanged, declared below in the public
   * section since its stub is a free function), cleared wherever ViewSizes[]
   * itself is reset. */
  bool problemZoomTouched = false;

  /* Load a puzzle file. Returns false if it could not be loaded.
   *
   * Some failures are reported to the user by this function (a parse error
   * shows "load error: ...") and some are silent (no name, file gone,
   * stream could not be opened). A caller that wants to put up its own
   * message on failure must pass 'reportedError' and only speak up when it
   * comes back false, or the user sees two dialogs stacked for one failure.
   */
  bool tryToLoad(const char *fname, bool * reportedError = 0);

  /* Load the puzzle on standard input: the file name "-" on the command line.
   * It says why when there is none, as asking for it was no accident.
   */
  bool tryToLoadStdin(void);

  /* What the two above share. Without a name no file stands behind the puzzle:
   * it stays unnamed and counts as unsaved, so that the first Save asks where
   * and closing the window does not silently lose it.
   */
  bool loadPuzzle(std::istream & str, const char * name, bool * reportedError);

  /* Ask about unsaved changes before an operation that would discard them.
   * Returns false if the caller should abort. 'action' is the verb shown to
   * the user, e.g. "create a new puzzle".
   */
  bool confirmDiscard(const char * action);

  void CreateShapeTab(void);
  void CreateProblemTab(void);
  void CreateSolveTab(void);


  bool is3DViewBig;
  bool shapeEditorWithBig3DView;

  void Toggle3DView(void);
  void Big3DView(void);
  void Small3DView(void);

  void StatPieceInfo(unsigned int pc);
  void StatPieceInfo(unsigned int pc, bool withCoords, int x, int y, int z, unsigned int missingMirrors = 0);

  /* the mirror buttons of the shape editor, greyed out when the
   * current shape's grid has no such mirror in its space */
  LToggleButton_c * mirrorXButton = nullptr;
  LToggleButton_c * mirrorYButton = nullptr;
  LToggleButton_c * mirrorZButton = nullptr;
  /* their images greyed out, for when they are deactivated (FLTK draws a
   * button's image unchanged otherwise) */
  std::unique_ptr<Fl_Image> mirrorXGrey, mirrorYGrey, mirrorZGrey;
  void updateMirrorButtons(void);
  void StatProblemInfo(unsigned int pr);

  void changeShape(unsigned int nr);
  void changeProblem(unsigned int nr);
  void changeColor(unsigned int nr);

  void ReplacePuzzle(std::unique_ptr<puzzle_c> newPuzzle);

  void activateShape(unsigned int number);
  void activateProblem(unsigned int prob);
  void activateSolution(unsigned int prob, unsigned int num);
  void activateClear(void);

  bool threadStopped(void);

  void updateInterface(void);
  void updateUndoRedoMenu(void);
  // restores tab (0=Entities, 1=Puzzle, 2=Solver) and shape selection after undo/redo
  void applyHistoryRestore(unsigned int tab, unsigned int selectedShape);
  bool confirmHistoryDrop(unsigned int dropped, const char * step, const char * other);

  updateChecker_c * updateChecker;

public:

  mainWindow_c(gridType_c * gt);
  virtual ~mainWindow_c();

  int handle(int event);

  using LFl_Double_Window::show;
  // cppcheck-suppress duplInheritedMember
  void show(int argn, char ** argv);

  /* Open a document the operating system handed us -- a Finder
   * double-click, a drop on the Dock icon. Guards unsaved changes, which
   * tryToLoad() does not.
   */
  void openFromSystem(const char * filename);

  // overwrite hide to check for changes in all possible exit situations
  void hide(void);

  /* this is used on assert to save the current puzzle */
  const puzzle_c * getPuzzle(void) const { return puzzle.get(); }

  /* update the interface to represent the latest state of
   * the solving progress, that works in background
   */
  void update(void);

  /* Starts an update check: manual ones report every outcome, automatic
   * ones only an available update.
   */
  void startUpdateCheck(bool manual);

  /* the callback functions, as they are called from normal functions we need
   * to make them public, even though they should not be used from the outside
   */
  void cb_AddColor(void);
  void cb_RemoveColor(void);
  void cb_ChangeColor(void);

  void cb_NewShape(void);
  void cb_DeleteShape(void);
  void cb_CopyShape(void);
  void cb_NameShape(void);
  void cb_ShapeExchange(int with);
  void cb_WeightChange(int by);

  void cb_NewProblem(void);
  void cb_DeleteProblem(void);
  void cb_CopyProblem(void);
  void cb_RenameProblem(void);
  void cb_ProblemExchange(int with);

  void cb_ColorAssSel(void);
  void cb_ColorConstrSel(void);

  void cb_ShapeToResult(void);

  void cb_TaskSelectionTab(Fl_Tabs*);
  void cb_View3dZoomChanged(void);

  void cb_SelectProblemShape(void);
  void cb_AddShapeToProblem(void);
  void cb_SetShapeMinimumToZero(void);
  void cb_AddAllShapesToProblem(void);
  void cb_RemoveShapeFromProblem(void);
  void cb_RemoveAllShapesFromProblem(void);
  void cb_SetAllRange(void);
  void cb_ProbShapeExchange(int with);

  void cb_PcSel(LBlockListGroup_c* reason);
  void cb_ColSel(LBlockListGroup_c* reason);
  void cb_ProbSel(LBlockListGroup_c* reason);

  void cb_PiecesClicked(void);

  void cb_TransformPiece(void);
  void cb_TransformPreview(voxel_c * preview, unsigned int shapeNum, int kind = 0,
                            float axisX = 0, float axisY = 0, float axisZ = 1, float angleDeg = 0);
  void cb_pieceEdit(VoxelEditGroup_c* o);
  void cb_EditChoice(void);
  void cb_EditSym(int onoff, int value);
  void cb_EditMode(void);

  void cb_TransformResult(void);

  void cb_AllowColor(void);
  void cb_DisallowColor(void);
  void cb_CCSort(bool byResult);

  void cb_BtnPrepare(void);
  void cb_BtnStart(bool prep_only);
  void cb_BtnCont(bool prep_only);
  void cb_BtnStop(void);
  void cb_BtnPlacementBrowser(void);
  void cb_BtnMovementBrowser(void);

  void cb_SolutionSel(Fl_Value_Slider*);
  void cb_SolutionAnim(Fl_Value_Slider*);

  void cb_PcVis(void);

  void cb_Status(void);
  void cb_3dClick(void);

  void cb_Undo(void);
  void cb_Redo(void);

  void cb_New(void);
  void cb_Load(void);
  void cb_Load_Ps3d(void);
  void cb_Save(void);
  void cb_SaveAs(void);
  /* write the puzzle to a file; false, after telling the user why, when that failed */
  bool savePuzzle(const std::string & file);
  void cb_Convert(void);
  void cb_AssembliesToShapes(void);
  void cb_Quit(void);
  void cb_About(void);
  void cb_CheckForUpdates(void);
  void cb_Help(void);
  void cb_Config(void);
  void cb_Coment(void);
  void cb_Toggle3D(void);
  void cb_SolProbSel(LBlockListGroup_c* reason);
  void cb_RotationModel(void);
  void cb_RotationMode(void);

  void cb_ShapeGroup(void);
  void cb_ImageExport(void);
  void cb_ImageExportVector(void);
  void cb_STLExport(void);
  void cb_StatusWindow(void);

  void cb_SortSolutions(unsigned int by);
  void cb_DeleteSolutions(unsigned int which);

  void cb_DeleteDisasm(void);
  void cb_DeleteAllDisasm(void);
  void cb_AddDisasm(void);
  void cb_AddAllDisasm(bool all);
  void cb_ExportSolutionSTL(void);
  void cb_OptimizeTurns(void);

  void activateConfigOptions(void);
};

#endif
