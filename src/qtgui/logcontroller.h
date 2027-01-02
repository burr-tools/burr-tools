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
#ifndef BTQT_LOGCONTROLLER_H
#define BTQT_LOGCONTROLLER_H

#include "documentcontroller.h"
#include "logevent.h"
#include "rowsmodel.h"

#include "../uicore/eventlog.h"
#include "../uicore/puzzledigest.h"

#include <QAbstractListModel>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <deque>
#include <map>
#include <vector>

class LogController;

/* The log's entries that pass the filter, oldest first. */
class LogModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by LogController")

  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

public:

  enum Role { EntryId = Qt::UserRole + 1, Time, Category, Level, Message, Source, Effect, EffectText, Repeat, Undone };

  explicit LogModel(const btui::EventLog & log, QObject * parent);

  int rowCount(const QModelIndex & parent = QModelIndex()) const override;
  QVariant data(const QModelIndex & index, int role) const override;
  QHash<int, QByteArray> roleNames(void) const override;

  int count(void) const { return int(m_rows.size()); }
  const btui::LogEntry * entryAt(int row) const;
  int rowOf(unsigned long long id) const;           ///< -1 when it is not shown

  /* the entry is new or changed: its row appears, goes or is drawn again */
  void entryChanged(unsigned long long id);
  void entryGone(unsigned long long id);
  void setFilter(const btui::LogFilter & f);
  void refilter(void);
  const btui::LogFilter & filter(void) const { return m_filter; }

signals:

  void countChanged(void);

private:

  const btui::EventLog & m_log;
  btui::LogFilter m_filter;
  std::deque<unsigned long long> m_rows;            ///< the entries' ids, ascending
};

/* The log console: a record of the session, opened from below (App.log).
 *
 *   edits      every change of the puzzle, told from the puzzle itself
 *              (btui::diffOf) at the document's signals: no edit has to say
 *              what it did, and none can be missed. An undo or redo names
 *              the edit it takes back or does again.
 *   solver     its runs, analyses and removals (logEvent, SolverController)
 *   files      new, open, import, convert, save, the exports
 *   inputs     keys, clicks and drags with what they did (InputLog)
 *   messages   what the status bar flashes, the message dialogs, refusals,
 *              internal errors, and Qt's and QML's own warnings
 *
 * Read-only, and kept in memory: the log goes with the program. */
class LogController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App")

public:

  /* btui::LogLevel and btui::LogEffect, for QML */
  enum Level { Info, Warning, Error };
  Q_ENUM(Level)
  enum Effect { NoInput, Pending, Some, Nothing };
  Q_ENUM(Effect)

private:

  /* the panel; not a setting: each start has it closed */
  Q_PROPERTY(bool open READ isOpen WRITE setOpen NOTIFY openChanged FINAL)
  /* its height as dragged, 0 for the default (LogPanel clamps it) */
  Q_PROPERTY(double height READ height WRITE setHeight NOTIFY heightChanged FINAL)
  Q_PROPERTY(bool detailsShown READ detailsShown WRITE setDetailsShown NOTIFY detailsShownChanged FINAL)

  Q_PROPERTY(LogModel * entries READ entries CONSTANT FINAL)
  /* the categories: key (a LogCategory), name, iconName, count, countText,
   * shown (by the filter) and worst (the worst level in it: a LogLevel) */
  Q_PROPERTY(RowsModel * categories READ categories CONSTANT FINAL)
  Q_PROPERTY(int total READ total NOTIFY countsChanged FINAL)
  Q_PROPERTY(int warnings READ warnings NOTIFY countsChanged FINAL)
  Q_PROPERTY(int errors READ errors NOTIFY countsChanged FINAL)

  Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY filterChanged FINAL)
  Q_PROPERTY(bool allCategories READ allCategories NOTIFY filterChanged FINAL)
  Q_PROPERTY(bool problemsOnly READ problemsOnly WRITE setProblemsOnly NOTIFY filterChanged FINAL)

  /* the selected entry: its row (-1: none, or filtered out) and what the
   * sidebar says of it */
  Q_PROPERTY(int selectedRow READ selectedRow NOTIFY selectionChanged FINAL)
  Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged FINAL)
  Q_PROPERTY(QString selectedText READ selectedText NOTIFY selectionChanged FINAL)
  Q_PROPERTY(RowsModel * details READ details CONSTANT FINAL)

public:

  explicit LogController(DocumentController * doc, QObject * parent = nullptr);
  ~LogController() override;

  bool isOpen(void) const { return m_open; }
  void setOpen(bool on);
  double height(void) const { return m_height; }
  void setHeight(double h);
  bool detailsShown(void) const { return m_detailsShown; }
  void setDetailsShown(bool on);

  LogModel * entries(void) const { return m_model; }
  RowsModel * categories(void) const { return m_categories; }
  int total(void) const;
  int warnings(void) const { return int(m_log.count(btui::LogLevel::Warning)); }
  int errors(void) const { return int(m_log.count(btui::LogLevel::Error)); }

  const QString & search(void) const { return m_search; }
  void setSearch(const QString & s);
  bool allCategories(void) const { return m_model->filter().categories == btui::LogFilter::everything; }
  bool problemsOnly(void) const { return m_model->filter().levels != btui::LogFilter::everything; }
  void setProblemsOnly(bool on);

  int selectedRow(void) const;
  bool hasSelection(void) const { return m_log.find(m_selected) != nullptr; }
  QString selectedText(void) const;
  RowsModel * details(void) const { return m_details; }

  /* A category's chip: it alone; `add` (Ctrl or Shift held) takes it in or
   * out beside the others. -1: every category again. */
  Q_INVOKABLE void pickCategory(int category, bool add);
  /* The status bar's counter: opens the log on that category, or closes it
   * when that is what it shows. */
  Q_INVOKABLE void showCategory(int category);
  Q_INVOKABLE void selectRow(int row);
  /* the selected entry with its details, or every entry shown, as text to
   * the clipboard; false when there is nothing to copy */
  Q_INVOKABLE bool copySelected(void);
  Q_INVOKABLE bool copyShown(void);
  /* Esc in the panel: the search goes, then the filter, then the panel */
  Q_INVOKABLE void escape(void);

  // --- what is logged ------------------------------------------------------

  const btui::EventLog & log(void) const { return m_log; }
  unsigned long long add(btui::LogEntry e);
  bool amend(unsigned long long id, const std::function<void(btui::LogEntry &)> & f);
  /* an entry amended to its last state (an input whose effects are known):
   * folded into the one before when it says the same */
  void settle(unsigned long long id);
  /* an input that did nothing worth a line: its entry goes again */
  void discard(unsigned long long id);
  unsigned long long lastId(void) const { return m_log.entries().empty() ? 0 : m_log.entries().back().id; }

  /* a message box, titled as it is; a status bar flash */
  void message(const QString & title, const QString & text, btui::LogLevel level);
  void flash(const QString & text);
  void refused(const QString & text);
  void internalError(const std::exception & e, const QString & rescue);
  /* the last entry that changed the puzzle and is no undo step (logNoUndo),
   * when it came after the edit an undo would take back now */
  void noUndo(unsigned long long id);
  QString permanentChange(void) const;
  /* what the edits from now on came from: the key or click being handled
   * (InputLog); empty outside one */
  void setCause(const QString & cause) { m_cause = cause; }
  /* ... and nothing of it while this is on (LogInBackground); nests */
  void setInBackground(bool on) { m_background += on ? 1 : -1; }
  /* the entries made or changed from here on that the cause is the source
   * of: what an input did. takeEffects() hands them over and starts anew. */
  std::vector<unsigned long long> takeEffects(void);
  /* an entry's source that says the program refused something */
  static QString refusedSource(void);

  /* Qt's, QML's and the program's warnings (qWarning), into the log of the
   * App there is and on to where they went before. From any thread. main()
   * installs it. */
  static void captureQtMessages(void);

  /* "12:03:44.512" */
  static QString timeText(long long ms);
  static QString categoryName(btui::LogCategory c);

signals:

  void openChanged(void);
  void heightChanged(void);
  void detailsShownChanged(void);
  void countsChanged(void);
  void filterChanged(void);
  void selectionChanged(void);
  /* another entry is selected: its details are read from their top */
  void detailsReset(void);

private:

  QString cause(void) const { return m_background > 0 ? QString() : m_cause; }
  void refreshCounts(void);
  void refreshDetails(void);
  void applyFilter(const btui::LogFilter & f);

  // the document's signals
  void edited(int selectedShape, DocumentController::Change change, int shape);
  void historyApplied(void);
  void settleStroke(void);
  void documentReplaced(void);
  void resultsChanged(void);
  void logEdit(const btui::PuzzleDiff & d, unsigned long long step, bool sameStep);
  /* the entry made in this turn of the event loop: what is said with it
   * (a flash) is a detail of it */
  void setFresh(unsigned long long id);

  DocumentController * m_doc;
  btui::EventLog m_log;
  LogModel * m_model;
  RowsModel * m_categories;
  RowsModel * m_details;
  bool m_open = false;
  double m_height = 0;
  bool m_detailsShown = true;
  QString m_search;
  unsigned long long m_selected = 0;

  btui::PuzzleDigest m_now;            ///< the puzzle as last logged
  btui::PuzzleDigest m_base;           ///< ... before the last edit, whose step a further edit may join
  unsigned long long m_step = 0;       ///< the undo step the puzzle stood at then
  bool m_joinable = false;             ///< m_base and the last edit's entry are still that step's
  int m_strokeShape = -1;
  bool m_strokePending = false;        ///< a stroke changed voxels, not logged before it ends
  bool m_resultsPending = false;       ///< the solver changed problems while it had them
  struct Step {
    unsigned long long entry = 0;
    std::string text;                  ///< kept past the entry (a full log)
    std::string change;                ///< the last change it made: a step can come back to where it began
    btui::LogCategory category = btui::LogCategory::Entities;
    long long timeMs = 0;
  };
  std::map<unsigned long long, Step> m_steps;   ///< by puzzleHistory_c::currentStep()
  unsigned long long m_fresh = 0;
  unsigned long long m_permanent = 0;
  QString m_cause;
  int m_background = 0;
  std::vector<unsigned long long> m_effects;
};

#endif
