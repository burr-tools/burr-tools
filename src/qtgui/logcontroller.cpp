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
#include "logcontroller.h"
#include "app.h"

#include "../lib/bt_assert.h"
#include "../lib/puzzle.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QMutex>
#include <QPointer>

#include <algorithm>
#include <limits>

using btui::LogCategory;
using btui::LogDetail;
using btui::LogEffect;
using btui::LogEntry;
using btui::LogFilter;
using btui::LogLevel;

static_assert(int(LogLevel::Info) == LogController::Info && int(LogLevel::Warning) == LogController::Warning &&
              int(LogLevel::Error) == LogController::Error);
static_assert(int(LogEffect::Unknown) == LogController::NoInput && int(LogEffect::Pending) == LogController::Pending &&
              int(LogEffect::Some) == LogController::Some && int(LogEffect::Nothing) == LogController::Nothing);

namespace {

  QString q(const std::string & s) { return QString::fromStdString(s); }

  // lower case as the user's language has it: the search finds "über" in "Über"
  std::string foldCase(std::string_view s) {
    return QString::fromUtf8(s.data(), qsizetype(s.size())).toCaseFolded().toStdString();
  }

  std::vector<LogDetail> lines(const QList<LogLine> & l) {
    std::vector<LogDetail> out;
    for (const LogLine & x : l)
      out.push_back({ x.name.toStdString(), x.value.toStdString() });
    return out;
  }

  LogController * theLog(void) {
    App * app = App::instance();
    return app ? app->log() : nullptr;
  }

  // a digest's `shape` when no shape's voxels can have changed
  constexpr int noShape = std::numeric_limits<int>::max();
}

int logEvent(LogCategory category, const QString & text, const QList<LogLine> & details, LogLevel level) {
  LogController * log = theLog();
  if (!log)
    return 0;
  LogEntry e;
  e.category = category;
  e.level = level;
  e.text = text.toStdString();
  e.details = lines(details);
  return int(log->add(std::move(e)));
}

void logDetail(int entry, const QString & name, const QString & value) {
  if (LogController * log = theLog(); log && entry > 0)
    log->amend((unsigned long long)(entry), [&](LogEntry & e) { e.details.push_back({ name.toStdString(), value.toStdString() }); });
}

void logNoUndo(int entry) {
  if (LogController * log = theLog(); log && entry > 0)
    log->noUndo((unsigned long long)(entry));
}

LogInBackground::LogInBackground() : m_log(theLog()) {
  if (m_log)
    m_log->setInBackground(true);
}

LogInBackground::~LogInBackground() {
  if (m_log)
    m_log->setInBackground(false);
}

// --- the model --------------------------------------------------------------------

LogModel::LogModel(const btui::EventLog & log, QObject * parent) : QAbstractListModel(parent), m_log(log) {}

int LogModel::rowCount(const QModelIndex & parent) const { return parent.isValid() ? 0 : count(); }

const LogEntry * LogModel::entryAt(int row) const {
  return row < 0 || row >= count() ? nullptr : m_log.find(m_rows[size_t(row)]);
}

QVariant LogModel::data(const QModelIndex & index, int role) const {
  const LogEntry * e = entryAt(index.row());
  if (!e)
    return {};
  switch (role) {
    case EntryId:    return int(e->id);
    case Time:       return LogController::timeText(e->timeMs);
    case Category:   return int(e->category);
    case Level:      return int(e->level);
    case Message:    return q(e->text);
    case Source:     return q(e->source);
    case Effect:     return int(e->effect);
    case EffectText: return q(e->effectText);
    case Repeat:     return e->repeat;
    case Undone:     return e->undone;
    default:         return {};
  }
}

QHash<int, QByteArray> LogModel::roleNames(void) const {
  return { { EntryId, "entryId" }, { Time, "time" }, { Category, "category" }, { Level, "level" }, { Message, "message" },
           { Source, "source" }, { Effect, "effect" }, { EffectText, "effectText" }, { Repeat, "repeat" }, { Undone, "undone" } };
}

int LogModel::rowOf(unsigned long long id) const {
  const auto it = std::lower_bound(m_rows.begin(), m_rows.end(), id);
  return it != m_rows.end() && *it == id ? int(it - m_rows.begin()) : -1;
}

void LogModel::entryChanged(unsigned long long id) {
  const LogEntry * e = m_log.find(id);
  const bool show = e && m_log.matches(*e, m_filter);
  const int row = rowOf(id);
  if (row >= 0 && show)
    emit dataChanged(index(row), index(row));
  else if (row >= 0)
    entryGone(id);
  else if (show) {
    const int at = int(std::lower_bound(m_rows.begin(), m_rows.end(), id) - m_rows.begin());
    beginInsertRows({}, at, at);
    m_rows.insert(m_rows.begin() + at, id);
    endInsertRows();
    emit countChanged();
  }
}

void LogModel::entryGone(unsigned long long id) {
  const int row = rowOf(id);
  if (row < 0)
    return;
  beginRemoveRows({}, row, row);
  m_rows.erase(m_rows.begin() + row);
  endRemoveRows();
  emit countChanged();
}

void LogModel::setFilter(const LogFilter & f) {
  if (f == m_filter)
    return;
  m_filter = f;
  refilter();
}

void LogModel::refilter(void) {
  beginResetModel();
  m_rows.clear();
  for (const LogEntry & e : m_log.entries())
    if (m_log.matches(e, m_filter))
      m_rows.push_back(e.id);
  endResetModel();
  emit countChanged();
}

// --- the controller -----------------------------------------------------------------

LogController::LogController(DocumentController * doc, QObject * parent) :
  QObject(parent), m_doc(doc), m_log(btui::EventLog::defaultCapacity, foldCase),
  m_model(new LogModel(m_log, this)),
  m_categories(new RowsModel({ "key", "name", "iconName", "count", "countText", "shown", "worst" }, this)),
  m_details(new RowsModel({ "name", "value" }, this))
{
  connect(m_doc, &DocumentController::puzzleEdited, this, [this](int selected, DocumentController::Change change, int shape) {
    if (m_doc->session().inStroke()) {
      // shown stroke by stroke, logged once at its end (settleStroke)
      m_strokePending = true;
      m_strokeShape = shape;
    } else
      edited(selected, change, shape);
  });
  connect(m_doc, &DocumentController::stateChanged, this, &LogController::settleStroke);
  connect(m_doc, &DocumentController::historyApplied, this, &LogController::historyApplied);
  connect(m_doc, &DocumentController::documentReplaced, this, &LogController::documentReplaced);
  connect(m_doc, &DocumentController::resultsChanged, this, &LogController::resultsChanged);
  connect(m_doc, &DocumentController::busyChanged, this, [this] {
    if (m_resultsPending && !m_doc->busy())
      resultsChanged();
  });
  connect(this, &LogController::filterChanged, this, &LogController::refreshCounts);
  // rows come and go before the selected one
  connect(m_model, &LogModel::countChanged, this, &LogController::selectionChanged);
  documentReplaced();
  refreshCounts();
}

LogController::~LogController() = default;

QString LogController::timeText(long long ms) {
  return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("HH:mm:ss.zzz"));
}

QString LogController::categoryName(LogCategory c) {
  switch (c) {
    case LogCategory::Entities: return tr("Entities");
    case LogCategory::Puzzle:   return tr("Puzzle");
    case LogCategory::Solver:   return tr("Solver");
    case LogCategory::File:     return tr("File");
    case LogCategory::Input:    return tr("Input");
    case LogCategory::Messages: return tr("Messages");
  }
  return {};
}

QString LogController::refusedSource(void) { return tr("Refused"); }

// --- the panel ------------------------------------------------------------------------

void LogController::setOpen(bool on) {
  if (on == m_open)
    return;
  m_open = on;
  emit openChanged();
}

void LogController::setHeight(double h) {
  if (h == m_height)
    return;
  m_height = h;
  emit heightChanged();
}

void LogController::setDetailsShown(bool on) {
  if (on == m_detailsShown)
    return;
  m_detailsShown = on;
  emit detailsShownChanged();
}

int LogController::total(void) const {
  long n = 0;
  for (int l = 0; l < btui::logLevels; l++)
    n += m_log.count(LogLevel(l));
  return int(n);
}

void LogController::refreshCounts(void) {
  static const char * const icons[btui::logCategories] = { "rail-entities", "rail-puzzle", "rail-solver", "log-file", "log-input", "log-messages" };
  std::vector<RowsModel::Row> rows;
  for (int c = 0; c < btui::logCategories; c++) {
    const LogCategory cat = LogCategory(c);
    const long n = m_log.count(cat);
    const int worst = m_log.count(cat, LogLevel::Error) > 0 ? int(LogLevel::Error)
                    : m_log.count(cat, LogLevel::Warning) > 0 ? int(LogLevel::Warning) : int(LogLevel::Info);
    rows.push_back({ c, categoryName(cat), QString::fromLatin1(icons[c]), int(n),
                     n > 9999 ? tr("%1k").arg(n / 1000) : QString::number(n),
                     bool(m_model->filter().categories & LogFilter::bit(cat)), worst });
  }
  m_categories->setRows(std::move(rows));
  emit countsChanged();
}

void LogController::applyFilter(const LogFilter & f) {
  if (f == m_model->filter())
    return;
  m_model->setFilter(f);
  emit filterChanged();
  emit selectionChanged();       // its row
}

void LogController::setSearch(const QString & s) {
  if (s == m_search)
    return;
  m_search = s;
  LogFilter f = m_model->filter();
  f.search = s.toStdString();
  applyFilter(f);
}

void LogController::setProblemsOnly(bool on) {
  LogFilter f = m_model->filter();
  f.levels = on ? LogFilter::bit(LogLevel::Warning) | LogFilter::bit(LogLevel::Error) : LogFilter::everything;
  applyFilter(f);
}

void LogController::pickCategory(int category, bool add) {
  LogFilter f = m_model->filter();
  constexpr unsigned int all = (1u << btui::logCategories) - 1;
  if (category < 0 || category >= btui::logCategories)
    f.categories = LogFilter::everything;
  else {
    const unsigned int bit = LogFilter::bit(LogCategory(category));
    if (!add)
      // the only one shown, picked again: every one comes back
      f.categories = (f.categories & all) == bit ? LogFilter::everything : bit;
    else {
      f.categories = (f.categories & all) ^ bit;
      if (f.categories == all || f.categories == 0)
        f.categories = LogFilter::everything;
    }
  }
  applyFilter(f);
}

void LogController::showCategory(int category) {
  if (category < 0 || category >= btui::logCategories)
    return;
  const unsigned int bit = LogFilter::bit(LogCategory(category));
  if (m_open && m_model->filter().categories == bit) {
    setOpen(false);
    return;
  }
  LogFilter f = m_model->filter();
  f.categories = bit;
  applyFilter(f);
  setOpen(true);
}

void LogController::escape(void) {
  if (!m_search.isEmpty())
    setSearch(QString());
  else if (!allCategories() || problemsOnly())
    applyFilter({});
  else
    setOpen(false);
}

int LogController::selectedRow(void) const { return m_selected == 0 ? -1 : m_model->rowOf(m_selected); }

void LogController::selectRow(int row) {
  const LogEntry * e = m_model->entryAt(row);
  const unsigned long long id = e ? e->id : 0;
  if (id == m_selected)
    return;
  m_selected = id;
  refreshDetails();
  emit selectionChanged();
  emit detailsReset();
}

QString LogController::selectedText(void) const {
  const LogEntry * e = m_log.find(m_selected);
  return e ? q(e->text) : QString();
}

void LogController::refreshDetails(void) {
  std::vector<RowsModel::Row> rows;
  if (const LogEntry * e = m_log.find(m_selected)) {
    const auto say = [&rows](const QString & name, const QString & value) { rows.push_back({ name, value }); };
    say(tr("Time"), e->repeat > 1 ? tr("%1, %2 times since %3").arg(timeText(e->timeMs)).arg(e->repeat).arg(timeText(e->firstMs))
                                  : timeText(e->timeMs));
    say(tr("Category"), categoryName(e->category));
    if (e->level != LogLevel::Info)
      say(tr("Level"), e->level == LogLevel::Error ? tr("Error") : tr("Warning"));
    if (!e->source.empty())
      say(e->category == LogCategory::Messages ? tr("From") : tr("Caused by"), q(e->source));
    if (!e->effectText.empty())
      say(tr("Effect"), q(e->effectText));
    if (e->undone)
      say(tr("State"), tr("Undone"));
    for (const LogDetail & d : e->details)
      say(q(d.name), q(d.value));
  }
  m_details->setRows(std::move(rows));
}

bool LogController::copySelected(void) {
  const LogEntry * e = m_log.find(m_selected);
  if (!e || !QGuiApplication::clipboard())
    return false;
  QGuiApplication::clipboard()->setText(q(btui::logEntryText(*e, timeText(e->timeMs).toStdString())));
  return true;
}

bool LogController::copyShown(void) {
  if (m_model->count() == 0 || !QGuiApplication::clipboard())
    return false;
  QString all;
  for (int row = 0; row < m_model->count(); row++) {
    const LogEntry * e = m_model->entryAt(row);
    all += q(btui::logEntryText(*e, timeText(e->timeMs).toStdString())) + QLatin1Char('\n');
  }
  QGuiApplication::clipboard()->setText(all);
  return true;
}

// --- adding -----------------------------------------------------------------------------

unsigned long long LogController::add(LogEntry e) {
  e.timeMs = QDateTime::currentMSecsSinceEpoch();
  const bool input = e.category == LogCategory::Input;
  if (e.source.empty() && !input && !cause().isEmpty()) {
    e.source = cause().toStdString();
    e.byInput = true;
  }
  const bool byInput = e.byInput;
  const btui::EventLog::Added added = m_log.add(std::move(e));
  if (added.dropped) {
    m_model->refilter();
    if (!hasSelection())
      m_selected = 0;
    emit selectionChanged();
  } else
    m_model->entryChanged(added.id);
  if (byInput)
    m_effects.push_back(added.id);
  if (!input)
    setFresh(added.id);
  if (added.id == m_selected || added.dropped)
    refreshDetails();
  refreshCounts();
  return added.id;
}

bool LogController::amend(unsigned long long id, const std::function<void(LogEntry &)> & f) {
  if (!m_log.amend(id, f))
    return false;
  m_model->entryChanged(id);
  if (id == m_selected)
    refreshDetails();
  refreshCounts();
  return true;
}

void LogController::settle(unsigned long long id) {
  if (id != lastId() || !m_log.foldLast())
    return;
  const unsigned long long into = lastId();
  m_model->entryGone(id);
  m_model->entryChanged(into);
  if (m_selected == id)
    m_selected = into;
  if (m_selected == into) {
    refreshDetails();
    emit selectionChanged();
  }
}

void LogController::discard(unsigned long long id) {
  if (!m_log.remove(id))
    return;
  m_model->entryGone(id);
  refreshCounts();
}

void LogController::setFresh(unsigned long long id) {
  if (m_fresh == 0)
    QMetaObject::invokeMethod(this, [this] { m_fresh = 0; }, Qt::QueuedConnection);
  m_fresh = id;
}

std::vector<unsigned long long> LogController::takeEffects(void) { return std::exchange(m_effects, {}); }

// --- messages ----------------------------------------------------------------------------

void LogController::message(const QString & title, const QString & text, LogLevel level) {
  // the failure just logged, with its details, is what the box says
  if (const LogEntry * fresh = m_log.find(m_fresh); fresh && level != LogLevel::Info && fresh->level != LogLevel::Info) {
    amend(m_fresh, [&](LogEntry & e) { e.details.push_back({ tr("Message").toStdString(), text.toStdString() }); });
    return;
  }
  const QString line = text.section(QLatin1Char('\n'), 0, 0, QString::SectionSkipEmpty).trimmed();
  LogEntry e;
  e.category = LogCategory::Messages;
  e.level = level;
  e.text = tr("%1: %2").arg(title, line).toStdString();
  if (line != text.trimmed())
    e.details.push_back({ tr("Message").toStdString(), text.trimmed().toStdString() });
  add(std::move(e));
}

void LogController::flash(const QString & text) {
  if (const LogEntry * fresh = m_log.find(m_fresh)) {
    if (q(fresh->text).contains(text))
      return;
    amend(m_fresh, [&](LogEntry & e) {
      const LogDetail d{ tr("Message").toStdString(), text.toStdString() };
      if (std::find(e.details.begin(), e.details.end(), d) == e.details.end())
        e.details.push_back(d);
    });
    return;
  }
  LogEntry e;
  e.category = LogCategory::Messages;
  e.text = text.toStdString();
  add(std::move(e));
}

void LogController::refused(const QString & text) {
  LogEntry e;
  e.category = LogCategory::Messages;
  e.level = LogLevel::Warning;
  e.text = text.toStdString();
  if (cause().isEmpty())
    e.source = refusedSource().toStdString();
  add(std::move(e));
}

void LogController::internalError(const std::exception & e, const QString & rescue) {
  LogEntry l;
  l.category = LogCategory::Messages;
  l.level = LogLevel::Error;
  if (cause().isEmpty())
    l.source = tr("Internal error").toStdString();
  const std::string what = QString::fromLocal8Bit(e.what()).toStdString();
  l.text = tr("Internal error: %1").arg(q(what).section(QLatin1Char('\n'), 0, 0)).toStdString();
  if (const auto * a = dynamic_cast<const assert_exception *>(&e))
    l.details = lines({ { tr("Check"), QString::fromLocal8Bit(a->expr) },
                        { tr("Where"), tr("%1:%2").arg(QString::fromLocal8Bit(a->file)).arg(a->line) },
                        { tr("Function"), QString::fromLocal8Bit(a->function) } });
  else
    l.details = lines({ { tr("Error"), q(what) } });
  l.details.push_back({ tr("Rescue copy").toStdString(), (rescue.isEmpty() ? tr("could not be saved") : rescue).toStdString() });
  add(std::move(l));
}

void LogController::noUndo(unsigned long long id) { m_permanent = id; }

QString LogController::permanentChange(void) const {
  const auto top = m_steps.find(m_step);
  const LogEntry * e = m_log.find(m_permanent);
  return e && (top == m_steps.end() || top->second.entry < m_permanent) ? q(e->text) : QString();
}

// --- the edits -------------------------------------------------------------------------------

void LogController::documentReplaced(void) {
  m_now = btui::digestOf(m_doc->session().puzzle());
  m_base = {};
  m_step = m_doc->session().currentStep();
  m_joinable = m_strokePending = m_resultsPending = false;
  m_steps.clear();
  m_permanent = 0;
}

void LogController::resultsChanged(void) {
  // the solver's thread writes the problems while it has the document
  m_resultsPending = m_doc->busy();
  if (m_resultsPending)
    return;
  btui::refreshProblems(m_now, m_doc->session().puzzle());
  // the digest before the last edit knows nothing of these results
  m_joinable = false;
}

void LogController::settleStroke(void) {
  if (m_strokePending && !m_doc->session().inStroke())
    edited(m_strokeShape, DocumentController::Change::Voxels, m_strokeShape);
}

void LogController::edited(int selectedShape, DocumentController::Change change, int shape) {
  using Change = DocumentController::Change;
  // an edit that ended a stroke: what both changed is found in every shape
  const bool alone = !m_strokePending || (change == Change::Voxels && shape == m_strokeShape);
  m_strokePending = false;
  int only = -1;
  if (alone && change == Change::Voxels)
    only = shape;
  else if (alone && (change == Change::Label || change == Change::Problem))
    only = noShape;
  btui::PuzzleDigest next = btui::digestOf(m_doc->session().puzzle(), &m_now, only);
  const unsigned long long step = m_doc->session().currentStep();
  const bool same = m_joinable && step == m_step;
  const btui::PuzzleDiff d = btui::diffOf(same ? m_base : m_now, next, change == Change::Structure ? selectedShape : -1);
  if (!same)
    m_base = std::move(m_now);
  m_now = std::move(next);
  m_step = step;
  m_joinable = true;
  logEdit(d, step, same);
}

void LogController::logEdit(const btui::PuzzleDiff & d, unsigned long long step, bool sameStep) {
  Step & s = m_steps[step];
  if (d.any())
    s.change = d.headline;
  const auto fill = [&](LogEntry & e) {
    // "P1: S4 × 1 → 2, and back": the clicks up and down are one step
    e.text = d.any() ? d.headline
           : (sameStep && !s.change.empty() ? tr("%1, and back").arg(q(s.change)) : tr("Edited, with nothing different")).toStdString();
    e.details = d.details;
  };
  if (sameStep && s.entry != 0) {
    long long now = QDateTime::currentMSecsSinceEpoch();
    if (amend(s.entry, [&](LogEntry & e) {
          fill(e);
          e.timeMs = now;
          if (!cause().isEmpty()) {
            e.source = cause().toStdString();
            e.byInput = true;
          }
        })) {
      s.text = m_log.find(s.entry)->text;
      if (!cause().isEmpty())
        m_effects.push_back(s.entry);
      setFresh(s.entry);
      return;
    }
  }
  LogEntry e;
  e.category = d.problems && !d.entities ? LogCategory::Puzzle : LogCategory::Entities;
  fill(e);
  s.text = e.text;
  s.category = e.category;
  s.timeMs = QDateTime::currentMSecsSinceEpoch();
  s.entry = add(std::move(e));
}

void LogController::historyApplied(void) {
  // a redo during a stroke ends it first: the stroke is a new step, and nothing is left to do again
  if (const unsigned long long now = m_doc->session().currentStep(); m_strokePending && now > m_step && !m_steps.contains(now)) {
    settleStroke();
    return;
  }
  const bool stroke = std::exchange(m_strokePending, false);
  btui::PuzzleDigest next = btui::digestOf(m_doc->session().puzzle(), &m_now);
  const unsigned long long step = m_doc->session().currentStep();
  // a step's number is higher than those before it; an undone stroke's is gone
  const bool back = step < m_step || (stroke && step == m_step);
  const auto it = m_steps.find(back ? m_step : step);
  const btui::PuzzleDiff d = btui::diffOf(m_now, next);

  LogEntry e;
  e.category = d.problems && !d.entities ? LogCategory::Puzzle : LogCategory::Entities;
  QString what = q(d.headline);
  if (stroke && step == m_step)
    what = tr("the stroke being painted");
  else if (it != m_steps.end()) {
    what = q(it->second.text);
    e.category = it->second.category;
    e.details.push_back({ tr("Edit made").toStdString(), timeText(it->second.timeMs).toStdString() });
    amend(it->second.entry, [back](LogEntry & l) { l.undone = back; });
  }
  e.text = (back ? tr("Undo: %1") : tr("Redo: %1")).arg(what).toStdString();
  e.details.insert(e.details.end(), d.details.begin(), d.details.end());
  if (const QString stays = permanentChange(); back && !stays.isEmpty())
    e.details.push_back({ tr("Not undone").toStdString(), tr("“%1” came later, but is no undo step: it stays").arg(stays).toStdString() });

  m_now = std::move(next);
  m_step = step;
  m_joinable = false;
  add(std::move(e));
}

// --- Qt's messages ------------------------------------------------------------------------------

namespace {

  QtMessageHandler s_before = nullptr;

  /* a warning the log's own rows raise would make a row, and that a warning:
   * those are not logged, and no source of them can flood the log */
  bool worthLogging(const QMessageLogContext & context) {
    if (context.file && QByteArrayView(context.file).endsWith("LogPanel.qml"))
      return false;
    static QMutex mutex;
    static qint64 second = 0;
    static int inSecond = 0;
    QMutexLocker lock(&mutex);
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (now != second) {
      second = now;
      inSecond = 0;
    }
    return ++inSecond <= 50;
  }

  void toLog(QtMsgType type, const QMessageLogContext & context, const QString & text) {
    if (s_before)
      s_before(type, context, text);
    if (type == QtFatalMsg || !QCoreApplication::instance() || !worthLogging(context))
      return;
    LogEntry e;
    e.category = LogCategory::Messages;
    e.level = type == QtCriticalMsg ? LogLevel::Error : type == QtWarningMsg ? LogLevel::Warning : LogLevel::Info;
    e.text = text.section(QLatin1Char('\n'), 0, 0).toStdString();
    e.source = context.category && qstrcmp(context.category, "default") != 0 ? context.category : "Qt";
    if (text.contains(QLatin1Char('\n')))
      e.details.push_back({ LogController::tr("Message").toStdString(), text.toStdString() });
    if (context.file)
      e.details.push_back({ LogController::tr("Where").toStdString(), std::string(context.file) + ":" + std::to_string(context.line) });
    // from any thread, and never in the middle of what warned
    QMetaObject::invokeMethod(QCoreApplication::instance(), [e = std::move(e)] {
      if (LogController * log = theLog())
        log->add(e);
    }, Qt::QueuedConnection);
  }
}

void LogController::captureQtMessages(void) {
  if (s_before)
    return;
  s_before = qInstallMessageHandler(toLog);
}
