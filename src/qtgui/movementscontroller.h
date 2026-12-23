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
#ifndef BTQT_MOVEMENTSCONTROLLER_H
#define BTQT_MOVEMENTSCONTROLLER_H

#include "lazyrowsmodel.h"

#include "../uicore/movedifficulty.h"
#include "../uicore/movementtree.h"
#include "../uicore/solver.h"

#include "../lib/rotationtables.h"

#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantAnimation>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class SettingsController;
class assembly_c;
class problem_c;
class rotationContext_c;
class separation_c;
struct solverSettings_t;

/* The Movements explorer (C19 §5, design/2026-12-10-qtgui-movements-explorer.md):
 * the lower part of the Solver's right card while open, for the selected solution. Its
 * tree is btui::MovementTree; this adapts it to the panel -- the rows as a
 * LazyRowsModel, the selection and the hover, Analyze, Analyze all (a
 * state's search on a worker thread, its rows added on the GUI thread),
 * Prune -- and to the scene:
 * the pieces where the selected state has them, eased there, and the pieces
 * of a move hovered below the selection solid with the rest as wireframe.
 * While the player moves, the tree follows it instead (playerAt). Owned by
 * SolverController (App.solver.movements), which opens and closes it.
 * Rate says how hard the assembly is to take apart (btui::MoveDifficulty), on
 * a worker and a tree of its own; SolverController keeps it with the solution.
 * Where the problem's pieces may rotate the tree turns them too, searched
 * as the solve searches: the rotation tables it needs are built first, on a
 * worker thread (prepareTables), and a turn is eased along its path
 * (MovementTree::moveAt). Balanced and slow run the planner, which can take
 * minutes on a state; Stop cuts it short and drops the state's search.
 */
class MovementsController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App.solver")

public:

  /* what a row's marker is: a toggle, a button that analyzes, or a dot */
  enum Marker { Toggle, Analyze, Leaf };
  Q_ENUM(Marker)
  enum Kind { Root, Move, Removal, Loop, Part };
  Q_ENUM(Kind)
  /* a row's turn: its arrow, seen from + on its axis */
  enum Turn { NoTurn, Counterclockwise, Clockwise };
  Q_ENUM(Turn)

private:

  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  Q_PROPERTY(QString title READ title NOTIFY changed FINAL)
  /* key (node), level, column, kind, marker, expanded, onPath, moveText
   * (a turn's axis alone), chipTexts, chipColors, tag, name, lines (5 ints
   * a column: column, top, bottom, elbowTo, elbowOnPath), loops (5 ints a
   * lane: lane, loop, up, down, arm) -- MoveLine and MoveLoopLine
   * flattened, so they stay typed -- and turn (Turn, its arrow) */
  Q_PROPERTY(LazyRowsModel * rows READ rows CONSTANT FINAL)
  Q_PROPERTY(int lanes READ lanes NOTIFY changed FINAL)
  /* the deepest column of all the rows (a double: the view does its sums with it) */
  Q_PROPERTY(double maxColumn READ maxColumn NOTIFY changed FINAL)
  /* how many rows the view shows (setView), and the column to have in its
   * middle where it is scrolled to: it goes sideways by itself as it goes
   * down (btui::viewColumn) */
  Q_PROPERTY(double viewRows READ viewRows NOTIFY viewRowsChanged FINAL)
  Q_PROPERTY(double viewColumn READ viewColumn NOTIFY viewColumnChanged FINAL)
  Q_PROPERTY(int selected READ selected NOTIFY selectionChanged FINAL)
  Q_PROPERTY(int selectedRow READ selectedRow NOTIFY selectionChanged FINAL)
  Q_PROPERTY(QString selectedLabel READ selectedLabel NOTIFY selectionChanged FINAL)
  Q_PROPERTY(QString selectedSentence READ selectedSentence NOTIFY selectionChanged FINAL)
  Q_PROPERTY(int hovered READ hovered WRITE setHovered NOTIFY hoverChanged FINAL)
  /* the loop whose arrow is lit: the hovered row's, else the selected one's */
  Q_PROPERTY(int litLoop READ litLoop NOTIFY hoverChanged FINAL)
  /* the lit loop's arrow when it has no lane of its own (more loops show
   * than lanes): its row and its state's row, drawn in the last lane; empty
   * otherwise */
  Q_PROPERTY(QList<int> litArrow READ litArrow NOTIFY hoverChanged FINAL)
  Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
  Q_PROPERTY(bool canAnalyze READ canAnalyze NOTIFY changed FINAL)
  Q_PROPERTY(bool canAnalyzeAll READ canAnalyzeAll NOTIFY changed FINAL)
  Q_PROPERTY(bool canPrune READ canPrune NOTIFY changed FINAL)
  Q_PROPERTY(bool canDeepest READ canDeepest NOTIFY changed FINAL)
  Q_PROPERTY(bool canRate READ canRate NOTIFY changed FINAL)
  /* how hard it is to take apart, once rated ("108 moves, feels like 273"),
   * and what that is made of; empty before */
  Q_PROPERTY(QString ratingText READ ratingText NOTIFY changed FINAL)
  Q_PROPERTY(QString ratingDetail READ ratingDetail NOTIFY changed FINAL)
  Q_PROPERTY(int pathFound READ pathFound NOTIFY changed FINAL)
  Q_PROPERTY(int pathTotal READ pathTotal NOTIFY changed FINAL)
  Q_PROPERTY(QString countsText READ countsText NOTIFY changed FINAL)
  /* what the last action did, or what the selection offers next */
  Q_PROPERTY(QString note READ note NOTIFY changed FINAL)

public:

  explicit MovementsController(SettingsController * settings, QObject * parent = nullptr);
  ~MovementsController() override;

  /* A tree for `assembly` (number `number` + 1 in the list's words) and its
   * stored disassembly, with turns given `rotation`; `chips` name and colour
   * the pieces; `rating` the one kept with the solution, null for none.
   * Throws what the library throws (the caller is guarded). */
  void open(const problem_c & problem, const assembly_c & assembly, const separation_c * solution,
            const solverSettings_t & settings, std::shared_ptr<rotationContext_c> rotation, unsigned reach,
            int number, const std::vector<btui::PieceChip> & chips, const std::vector<QColor> & colours,
            const solutionDifficulty_t * rating = nullptr);
  /* The rotation tables `job` builds, which the tree of assembly `number`
   * needs for its turns: true when they are built and held here (or none
   * are needed). Otherwise they are built on a worker thread -- a few
   * seconds the first time, which the GUI thread must not wait for -- the
   * panel says so, and tablesReady() comes when they are. A build that
   * failed is not tried again for the same job: the panel says why. */
  bool prepareTables(const rotationTablesJob_c & job, int number);
  bool preparing(void) const { return m_preparing; }
  void close(void);
  /* the pieces' colours anew: the Settings' Shape colours or the style
   * changed while the tree is open (the rows' chips match the scene's) */
  void setPieceColours(const std::vector<btui::PieceChip> & chips, const std::vector<QColor> & colours);
  /* whether `solution` is the disassembly the tree marks, move for move */
  bool holdsPath(const separation_c * solution) const { return m_tree && m_tree->holdsSolution(solution); }

  bool active(void) const { return bool(m_tree); }
  QString title(void) const;
  LazyRowsModel * rows(void) const { return m_rows; }
  int lanes(void) const { return m_lanes; }
  double maxColumn(void) const { return m_rowData.maxColumn(); }
  double viewRows(void) const { return m_viewRows; }
  double viewColumn(void) const { return m_viewColumn; }
  int selected(void) const { return m_selected; }
  int selectedRow(void) const;
  QString selectedLabel(void) const;
  QString selectedSentence(void) const;
  int hovered(void) const { return m_hovered; }
  void setHovered(int id);
  int litLoop(void) const;
  QList<int> litArrow(void) const;
  /* a state's search runs (Analyze or Analyze all), or Rate: the document waits */
  bool busy(void) const { return m_stepping || m_rater; }
  bool canAnalyze(void) const;
  bool canAnalyzeAll(void) const;
  bool canPrune(void) const;
  bool canDeepest(void) const { return m_tree && !busy(); }
  bool canRate(void) const { return m_tree && !busy(); }
  const std::optional<solutionDifficulty_t> & rating(void) const { return m_rating; }
  QString ratingText(void) const;
  QString ratingDetail(void) const;
  int pathFound(void) const { return m_tree ? m_tree->solutionMovesFound() : 0; }
  int pathTotal(void) const { return m_tree ? m_tree->solutionMoves() : 0; }
  QString countsText(void) const;
  QString note(void) const { return m_note; }

  /* the scene: the tree's positions while it leads (a row picked), else the
   * player's; and the hover's highlight over the pieces' states */
  bool leadsScene(void) const { return m_tree && m_leads; }
  /* the player draws the scene, the tree keeps its selection */
  void givePlayerTheScene(void) { m_leads = false; }
  piecePositions_c * scenePositions(void) { return &m_shown; }
  void highlight(std::vector<btui::PieceState> & states) const;
  /* The player is at its step `step` (whole moves done): the tree selects
   * that state, analyzing along the path as needed, and gives the scene back
   * to the player. */
  void playerAt(int step);

  Q_INVOKABLE void select(int id);
  Q_INVOKABLE void toggle(int id);
  /* the row's own + button: analyze that state and open it */
  Q_INVOKABLE void analyzeNode(int id);
  Q_INVOKABLE void analyze(void);
  /* Analyze all from the selection, or Stop the search under way */
  Q_INVOKABLE void analyzeAll(void);
  Q_INVOKABLE void prune(void);
  /* Keep the deepest way from the assembly, and beside it the moves its
   * states offer with nothing below them (MovementTree::pruneToDeepest): the
   * stored disassembly's way, if there is one. Without, a tree nobody
   * analyzed yet is analyzed first, as Analyze all does -- stopped, it is
   * left as it is. The way's end is selected. */
  Q_INVOKABLE void deepest(void);
  /* Rate the assembly, for at most btui::MoveDifficulty::kLimit; the tree
   * shown stays as it is. Stop drops it. */
  Q_INVOKABLE void rate(void);
  /* a loop row: select the state it returns to */
  Q_INVOKABLE void jump(int id);
  /* the tree's keys, with the tree focused; true when the key was the tree's */
  Q_INVOKABLE bool key(int key, bool shift);
  /* the search under way gives up at its next look; busy until it has
   * (stepDone). Nothing when none runs */
  void stopSearch(void);
  /* the view says what it shows: the first row and how many, in fractions of
   * a row; `scrolled` by hand, not to show the selected row, which else stays
   * in sight sideways too */
  Q_INVOKABLE void setView(double top, double rows, bool scrolled);

signals:

  void changed(void);
  void selectionChanged(void);
  void hoverChanged(void);
  void viewRowsChanged(void);
  void viewColumnChanged(void);
  /* the scene is to be drawn again: positions or highlight changed */
  void sceneChanged(void);
  /* the user picked a state: the player stops */
  void userSelected(void);
  void announceRequested(const QString & text);
  /* the tables prepareTables asked for are built: open the tree now */
  void tablesReady(void);
  /* rating() is new: to be kept with the solution */
  void rated(void);
  void busyChanged(void);

private:

  void selectNow(int id, bool animate);
  void refreshRows(void);
  QVariantList rowAt(int row) const;   // m_rows' values, made as its views ask
  void placeView(void);
  void takeColours(const std::vector<btui::PieceChip> & chips, const std::vector<QColor> & colours);
  void setNote(const QString & text, bool announce);
  // a state's search: a step on the worker, its end here (stepDone)
  void runStep(void);
  void stepDone(void);
  bool takeStep(void);         // one state's end; whether the next one's search was posted
  /* the step under way cut short and waited for, before the tree goes */
  void waitForSearch(void);
  void searchEnded(void);
  void startSearchAll(int from);
  // Rate's worker: what it does so far, its end, and its end before the tree goes
  void rateTick(void);
  void rateDone(int serial);
  void dropRating(void);
  void showDeepest(void);
  int highlighted(void) const;
  QString moveText(const btui::MoveNode & n) const;
  /* a move as a screen reader says it: a turn in words */
  QString spokenMove(const btui::MoveNode & n) const;
  void startTables(const rotationTablesJob_c & job);
  void tablesBuilt(void);
  QString tablesErrorText(void) const;
  QString piecesText(const std::vector<unsigned> & pieces) const;
  QString nameOf(int id) const;
  QString foundText(int moves, int loops) const;
  QString loopsText(int loops) const;
  int stepNumber(const btui::MoveNode & n) const;
  QString loopTargetText(const btui::MoveNode & n) const;

  SettingsController * m_settings;
  LazyRowsModel * m_rows;
  std::unique_ptr<btui::MovementTree> m_tree;
  int m_number = 0;
  int m_pieceCount = 0;
  std::vector<QString> m_pieceNames;                ///< by piece number
  std::vector<QColor> m_pieceColours;
  btui::MoveRows m_rowData;
  int m_lanes = 0;
  bool m_crowded = false;        ///< a loop shown has no lane: the last lane is the lit one's
  int m_shownChanges = 0;        ///< the tree's shownChanges() at the last refreshRows
  double m_viewTop = 0, m_viewRows = 0, m_viewColumn = 0;
  bool m_viewHolds = true;       ///< the view shows the selected row: not scrolled since it was picked
  int m_selected = 0;
  int m_hovered = -1;
  QString m_note;
  bool m_leads = true;

  // the scene: from the positions shown when the selection changed to the new one's
  btui::MovePositions m_from, m_to, m_shown;
  QVariantAnimation m_ease;
  /* the turn the ease follows along its path (backwards: from its state to
   * its parent's), -1 for a straight line */
  int m_easeTurn = -1;
  bool m_easeBack = false;

  // a state's search: the tree's rotation context, which Stop cuts short;
  // Analyze's state (-1: Analyze all) and its children before
  std::shared_ptr<rotationContext_c> m_context;
  int m_one = -1;
  bool m_thenDeepest = false;   ///< deepest() waits for the Analyze all under way
  std::vector<int> m_had;

  // Rate: a fresh tree of what open() was given, the worker, the result
  std::function<std::unique_ptr<btui::MovementTree>(void)> m_freshTree;
  std::optional<solutionDifficulty_t> m_rating;
  QTimer m_rateTimer;
  QElapsedTimer m_rateClock;
  int m_rateSerial = 0;
  struct Rater;
  std::unique_ptr<Rater> m_rater;
  bool m_stepping = false;
  bool m_inSlice = false;      // stepDone's loop runs: it asks for the next state itself
  bool m_stopping = false;
  QElapsedTimer m_allClock;   // since Analyze all began
  QElapsedTimer m_rowsClock;
  qint64 m_rowsCost = 0;      // what the last refresh of the rows took, in ms, while Analyze all runs

  // the rotation tables: held once built, a build under way, one asked for after it
  rotationTablesJob_c m_tablesJob;
  std::vector<std::shared_ptr<const rotationGeometry::rotationTables_c>> m_tables;
  QString m_tablesError;                    ///< why m_tablesJob's build failed; empty when it did not
  bool m_preparing = false;
  std::optional<rotationTablesJob_c> m_nextJob;
  struct Searcher;
  // after m_tree: its thread steps the tree, and is joined first
  std::unique_ptr<Searcher> m_searcher;
  struct TablesBuild;
  // last: a build under way is joined before the rest goes
  std::unique_ptr<TablesBuild> m_build;
};

#endif
