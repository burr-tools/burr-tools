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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "puzzlecadexportcontroller.h"

#include "documentcontroller.h"
#include "guarded.h"
#include "localpath.h"
#include "puzzlecontroller.h"
#include "shapesmodel.h"

#include "../lib/gridtype.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/voxel.h"

#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace {

bool parseOptionalNumber(const QString & raw, std::optional<double> & out) {
  out.reset();
  const QString trimmed = raw.trimmed();
  if (trimmed.isEmpty())
    return true;
  bool ok = false;
  const double v = QLocale::c().toDouble(trimmed, &ok);
  if (!ok || !std::isfinite(v))
    return false;
  out = v;
  return true;
}

} // namespace

PuzzleCadExportController::PuzzleCadExportController(DocumentController * doc, ShapesModel * shapes,
                                                     PuzzleController * puzzle, QObject * parent)
  : QObject(parent), m_doc(doc), m_shapes(shapes), m_puzzle(puzzle)
{
  // a document opened from the Finder, or an undo, while the dialog is up:
  // the grid and the problem or shape chosen may no longer be the puzzle's
  connect(m_doc, &DocumentController::documentReplaced, this, &PuzzleCadExportController::documentChanged);
  connect(m_doc, &DocumentController::historyApplied, this, &PuzzleCadExportController::documentChanged);
}

void PuzzleCadExportController::documentChanged(void) {
  if (m_open)
    begin();
}

bool PuzzleCadExportController::available(const DocumentController * doc) {
  if (!doc)
    return false;
  const puzzle_c & p = doc->session().puzzle();
  return p.getNumberOfShapes() > 0 &&
         (p.getGridType()->getCapabilities() & gridType_c::CAP_PUZZLECADEXPORT) != 0;
}

void PuzzleCadExportController::begin(void) {
  const puzzle_c & p = m_doc->session().puzzle();
  m_open = true;
  m_selectionMode = p.getNumberOfProblems() > 0 ? 0 : 1;
  m_problemIndex = std::clamp(m_puzzle->problem(), 0, std::max(0, int(p.getNumberOfProblems()) - 1));
  m_shapeIndex = std::clamp(m_shapes->selected(), 0, std::max(0, int(p.getNumberOfShapes()) - 1));
  m_includeDuplicates = true;
  m_autoScale = true;
  m_insetText.clear();
  m_bevelText.clear();
  m_autoLayout = !isRhombic();
  m_unitBeveled = false;
  m_detachedJoints = false;
  refreshAutoScale();
  emit stateChanged();
}

void PuzzleCadExportController::setSelectionMode(int mode) {
  mode = std::clamp(mode, 0, 3);
  if (mode == 0 && !hasProblems())
    mode = 1;
  if (mode == m_selectionMode)
    return;
  m_selectionMode = mode;
  refreshAutoScale();
  emit stateChanged();
}

void PuzzleCadExportController::setProblemIndex(int idx) {
  const int count = int(m_doc->session().puzzle().getNumberOfProblems());
  idx = count > 0 ? std::clamp(idx, 0, count - 1) : 0;
  if (idx == m_problemIndex)
    return;
  m_problemIndex = idx;
  refreshAutoScale();
  emit stateChanged();
}

void PuzzleCadExportController::setShapeIndex(int idx) {
  const int count = int(m_doc->session().puzzle().getNumberOfShapes());
  idx = count > 0 ? std::clamp(idx, 0, count - 1) : 0;
  if (idx == m_shapeIndex)
    return;
  m_shapeIndex = idx;
  refreshAutoScale();
  emit stateChanged();
}

void PuzzleCadExportController::setIncludeDuplicates(bool on) {
  if (on == m_includeDuplicates)
    return;
  m_includeDuplicates = on;
  emit stateChanged();
}

void PuzzleCadExportController::setAutoScale(bool on) {
  if (on == m_autoScale)
    return;
  m_autoScale = on;
  refreshAutoScale();
  emit stateChanged();
}

void PuzzleCadExportController::setScale(double s) {
  if (s == m_scale)
    return;
  // a scale that cannot be used changes nothing, but the field, which shows
  // it, must go back to the one that will be
  if (std::isfinite(s) && s > 0.0)
    m_scale = s;
  emit stateChanged();
}

void PuzzleCadExportController::setInsetText(const QString & text) {
  if (text == m_insetText)
    return;
  m_insetText = text;
  emit stateChanged();
}

void PuzzleCadExportController::setBevelText(const QString & text) {
  if (text == m_bevelText)
    return;
  m_bevelText = text;
  emit stateChanged();
}

void PuzzleCadExportController::setAutoLayout(bool on) {
  if (isRhombic())
    on = false;
  if (on == m_autoLayout)
    return;
  m_autoLayout = on;
  emit stateChanged();
}

void PuzzleCadExportController::setUnitBeveled(bool on) {
  if (on == m_unitBeveled)
    return;
  m_unitBeveled = on;
  emit stateChanged();
}

void PuzzleCadExportController::setDetachedJoints(bool on) {
  if (on == m_detachedJoints)
    return;
  m_detachedJoints = on;
  emit stateChanged();
}

bool PuzzleCadExportController::isRhombic(void) const {
  return m_doc->session().puzzle().getGridType()->getType() == gridType_c::GT_RHOMBIC;
}

bool PuzzleCadExportController::hasProblems(void) const {
  return m_doc->session().puzzle().getNumberOfProblems() > 0;
}

QStringList PuzzleCadExportController::problemLabels(void) const {
  QStringList out;
  const puzzle_c & p = m_doc->session().puzzle();
  for (unsigned int i = 0; i < p.getNumberOfProblems(); i++) {
    QString lbl = QStringLiteral("P%1").arg(i + 1);
    const std::string & name = p.getProblem(i)->getName();
    if (!name.empty())
      lbl += QStringLiteral(": ") + QString::fromUtf8(name.data(), qsizetype(name.size()));
    out.append(lbl);
  }
  return out;
}

QStringList PuzzleCadExportController::shapeLabels(void) const {
  QStringList out;
  const puzzle_c & p = m_doc->session().puzzle();
  for (unsigned int i = 0; i < p.getNumberOfShapes(); i++) {
    QString lbl = QStringLiteral("S%1").arg(i + 1);
    const std::string & name = p.getShape(i)->getName();
    if (!name.empty())
      lbl += QStringLiteral(": ") + QString::fromUtf8(name.data(), qsizetype(name.size()));
    out.append(lbl);
  }
  return out;
}

QString PuzzleCadExportController::modelNote(void) const {
  const puzzle_c & p = m_doc->session().puzzle();
  const auto rmInset = rotationModelPuzzleCadInset(p, m_scale);
  const auto rmBevel = rotationModelPuzzleCadBevel(p, m_scale);
  if (!rmInset || !rmBevel)
    return {};
  return tr("Rotation model defaults: inset %1 mm, bevel %2 mm")
      .arg(QLocale::c().toString(*rmInset, 'g', 4),
           QLocale::c().toString(*rmBevel, 'g', 4));
}

QUrl PuzzleCadExportController::folder(void) const {
  const auto & name = m_doc->session().fileName();
  if (name.empty())
    return QUrl::fromLocalFile(QDir::homePath());
  return m_doc->folder();
}

QString PuzzleCadExportController::suggestedName(void) const {
  const auto & name = m_doc->session().fileName();
  if (name.empty())
    return QStringLiteral("puzzle.scad");
  return QFileInfo(m_doc->fileName()).completeBaseName() + QStringLiteral(".scad");
}

puzzlecadOptions_t PuzzleCadExportController::buildOptions(QString & error) const {
  puzzlecadOptions_t opts;
  switch (m_selectionMode) {
    case 0: opts.selection = puzzlecadOptions_t::SelectionMode::Problem; break;
    case 1: opts.selection = puzzlecadOptions_t::SelectionMode::NonResultShapes; break;
    case 2: opts.selection = puzzlecadOptions_t::SelectionMode::AllShapes; break;
    default: opts.selection = puzzlecadOptions_t::SelectionMode::SingleShape; break;
  }
  opts.problemIndex = unsigned(std::max(0, m_problemIndex));
  opts.shapeIndex = unsigned(std::max(0, m_shapeIndex));
  opts.includeDuplicates = m_includeDuplicates;

  if (!m_autoScale) {
    if (!std::isfinite(m_scale) || m_scale <= 0.0) {
      error = tr("Scale must be a positive number.");
      return opts;
    }
    opts.burrScale = m_scale;
  }

  if (!parseOptionalNumber(m_insetText, opts.burrInset)) {
    error = tr("Inset must be a valid number or blank.");
    return opts;
  }
  if (!parseOptionalNumber(m_bevelText, opts.burrBevel) || (opts.burrBevel && *opts.burrBevel < 0.0)) {
    error = tr("Bevel must be a non-negative number or blank.");
    return opts;
  }

  opts.autoLayout = !isRhombic() && m_autoLayout;
  opts.unitBeveled = m_unitBeveled;
  opts.detachedJoints = m_detachedJoints;
  return opts;
}

void PuzzleCadExportController::refreshAutoScale(void) {
  if (!m_autoScale)
    return;
  QString err;
  puzzlecadOptions_t opts = buildOptions(err);
  opts.burrScale.reset();
  m_scale = defaultPuzzleCadScale(m_doc->session().puzzle(), opts);
}

bool PuzzleCadExportController::exportTo(const QUrl & file) {
  return guarded([&] {
    QString err;
    const puzzlecadOptions_t opts = buildOptions(err);
    if (!err.isEmpty()) {
      emit failed(err);
      return false;
    }

    QString path = localPath(file);
    if (path.isEmpty())
      return false;
    if (QFileInfo(path).suffix().isEmpty())
      path += QStringLiteral(".scad");

    std::ostringstream ss;
    const std::string srcName = m_doc->fileName().toUtf8().toStdString();
    try {
      exportPuzzleCad(m_doc->session().puzzle(), opts, ss, srcName);
    } catch (const std::runtime_error & e) {
      emit failed(QString::fromUtf8(e.what()));
      return false;
    }

    QSaveFile save(path);
    if (!save.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      emit failed(tr("Could not open file for writing."));
      return false;
    }
    const std::string content = ss.str();
    if (save.write(content.data(), qint64(content.size())) != qint64(content.size()) || !save.commit()) {
      emit failed(tr("The file could not be written."));
      return false;
    }

    emit exported(QFileInfo(path).fileName());
    return true;
  });
}
