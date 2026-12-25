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
#include "stlexportcontroller.h"

#include "documentcontroller.h"
#include "localpath.h"
#include "shapesmodel.h"

#include "../uicore/assemblyscene.h"
#include "../uicore/stlnames.h"

#include "../halfedge/polyhedron.h"
#include "../halfedge/volume.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/rotationtables.h"
#include "../lib/stl.h"
#include "../lib/voxel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVariantMap>

#include <algorithm>

namespace {

  // legacy's message for anything but an stlException_c
  const char * const faultyMesh = "The generated mesh is faulty in some way, try to tweak the parameter";

  QString typeName(stlExporter_c::parameterTypes t) {
    switch (t) {
      case stlExporter_c::PAR_TYP_POS_DOUBLE:  return QStringLiteral("posDouble");
      case stlExporter_c::PAR_TYP_POS_INTEGER: return QStringLiteral("posInt");
      case stlExporter_c::PAR_TYP_SWITCH:      return QStringLiteral("switch");
      case stlExporter_c::PAR_TYP_DOUBLE:      return QStringLiteral("double");
    }
    return QStringLiteral("double");
  }
}

StlExportController::StlExportController(SettingsController * settings, DocumentController * doc, ShapesModel * shapes,
                                         QObject * parent) :
  SceneController(settings, parent), m_doc(doc), m_shapes(shapes)
{
  // a document opened from the Finder, or an undo, while the dialog is up:
  // the grid and the shape chosen may no longer be the puzzle's
  connect(doc, &DocumentController::documentReplaced, this, &StlExportController::documentChanged);
  connect(doc, &DocumentController::historyApplied, this, &StlExportController::documentChanged);
}

StlExportController::~StlExportController() = default;

bool StlExportController::available(const DocumentController * doc) {
  const puzzle_c & p = doc->session().puzzle();
  return (p.getGridType()->getCapabilities() & gridType_c::CAP_STLEXPORT) && p.getNumberOfShapes() > 0;
}

int StlExportController::parameterCount(void) const {
  return m_stl ? int(m_stl->numParameters()) : 0;
}

QVariantMap StlExportController::parameter(int index) const {
  QVariantMap e;
  if (index < 0 || index >= parameterCount())
    return e;
  const unsigned int i = unsigned(index);
  const auto type = m_stl->getParameterType(i);
  const double v = m_stl->getParameter(i);
  e.insert(QStringLiteral("index"), index);
  e.insert(QStringLiteral("name"), QString::fromUtf8(m_stl->getParameterName(i)));
  e.insert(QStringLiteral("tooltip"), QString::fromUtf8(m_stl->getParameterTooltip(i)).trimmed());
  e.insert(QStringLiteral("type"), typeName(type));
  e.insert(QStringLiteral("value"), v);
  // the legacy fields: four significant digits for numbers (stlParameterText), "%i" for counts
  e.insert(QStringLiteral("text"), type == stlExporter_c::PAR_TYP_POS_INTEGER ? QString::number(int(v))
                                                                           : QString::number(v, 'g', 4));
  return e;
}

void StlExportController::begin(void) {
  // the 3D view's projection: Display > Projection changes it without a
  // settings signal (view state, not a preference)
  readSettings();
  m_open = true;
  makeExporter();
  m_insides = false;
  const int n = int(m_doc->session().puzzle().getNumberOfShapes());
  m_shape = std::clamp(m_shapes->selected(), 0, std::max(0, n - 1));
  // a solution's export previews its own shapes, the first to begin with
  if (!m_solution.isEmpty() && !m_solution.contains(m_shape))
    m_shape = m_solution.first();
  followShapeModel(true);
  m_camera.home();
  m_revision++;
  emit parametersChanged();
  emit valuesChanged();
  emit shapeChanged();
  emit optionsChanged();
  rebuild();
}

const problem_c * StlExportController::modelProblem(void) const {
  const puzzle_c & p = m_doc->session().puzzle();
  if (m_solution.isEmpty() || m_solutionProblem < 0 || unsigned(m_solutionProblem) >= p.getNumberOfProblems())
    return nullptr;
  return p.getProblem(unsigned(m_solutionProblem));
}

void StlExportController::followShapeModel(bool start) {
  /* a new exporter follows only a model the solution's problem stores for
   * pieces that may rotate: else bevel and offset stay the exporter's mm,
   * as in earlier releases */
  const std::optional<rotationGeometry::model_t> model = btui::drawnRotationModel(modelProblem());
  if (!m_stl)
    return;
  if (start ? model.has_value() : m_stl->followsModel())
    m_stl->followModel(model.value_or(slideModel));
}

QString StlExportController::modelNote(void) const {
  if (!m_stl)
    return {};
  const puzzle_c & p = m_doc->session().puzzle();
  if (unsigned(m_shape) >= p.getNumberOfShapes())
    return {};
  /* a solution's pieces are its problem's; a shape alone is compared with
   * the problems that turn it (review of #247) */
  const problem_c * pr = modelProblem();
  const std::optional<rotationGeometry::model_t> expected = pr ? rotationModelOf(*pr) : shapeRotationModel(p, unsigned(m_shape));
  const stlModelState_t s = stlModelState(*m_stl, expected.value_or(slideModel));
  auto f = [](double v) { return QString::number(v, 'f', 4); };
  if (!expected && s.match != stlModelState_t::NO_CUBES)
    return tr("Play %1, bevel %2. The problems that turn this shape check rotation moves for different play and bevel.")
      .arg(f(s.now.play), f(s.now.chamfer));
  switch (s.match) {
    case stlModelState_t::NO_CUBES:
      return {};
    case stlModelState_t::MATCHES:
      return tr("Play %1, bevel %2: the pieces rotation moves are checked for.").arg(f(s.now.play), f(s.now.chamfer));
    case stlModelState_t::DIFFERS:
      return tr("Play %1, bevel %2, but rotation moves are checked for play %3, bevel %4.")
        .arg(f(s.now.play), f(s.now.chamfer), f(s.expected.play), f(s.expected.chamfer));
  }
  return {};
}

/* the exporter of the puzzle's grid, with its default parameters */
void StlExportController::makeExporter(void) {
  const gridType_c * g = m_doc->session().puzzle().getGridType();
  m_stl.reset(g->getStlExporter());
  m_gridType = int(g->getType());
  if (m_stl)
    m_binary = m_stl->getBinaryMode();
}

void StlExportController::documentChanged(void) {
  if (!m_open)
    return;
  const puzzle_c & p = m_doc->session().puzzle();
  // another grid takes another exporter; the same keeps its parameters
  bool fresh = false;
  if (int(p.getGridType()->getType()) != m_gridType) {
    makeExporter();
    fresh = true;
    m_revision++;
    emit parametersChanged();
    emit valuesChanged();
    emit optionsChanged();
  }
  m_shape = std::clamp(m_shape, 0, std::max(0, int(p.getNumberOfShapes()) - 1));
  followShapeModel(fresh);  // an undo may have changed the problems' models; a new exporter starts following
  m_revision++;
  emit valuesChanged();
  emit shapeChanged();      // also the folder and the name suggested
  rebuild();
}

void StlExportController::end(void) {
  m_open = false;
  setSolutionShapes({});
  setSolutionProblem(-1);
  m_stl.reset();
  m_mesh.reset();
  m_meshRevision++;
  m_volumeText.clear();
  m_error.clear();
  emit parametersChanged();
  emit meshChanged();
  emit frameChanged();
}

void StlExportController::setShape(int s) {
  const int n = int(m_doc->session().puzzle().getNumberOfShapes());
  s = std::clamp(s, 0, std::max(0, n - 1));
  if (s == m_shape)
    return;
  m_shape = s;
  followShapeModel(false);
  m_revision++;
  emit valuesChanged();     // bevel and offset, the model note
  emit shapeChanged();
  rebuild();
}

void StlExportController::setBinary(bool b) {
  if (b == m_binary)
    return;
  m_binary = b;
  emit optionsChanged();
}

void StlExportController::setInsides(bool on) {
  if (on == m_insides)
    return;
  m_insides = on;
  emit optionsChanged();
  rebuild();
}

void StlExportController::setParameter(int index, double value) {
  if (!m_stl || index < 0 || unsigned(index) >= m_stl->numParameters())
    return;
  switch (m_stl->getParameterType(unsigned(index))) {
    case stlExporter_c::PAR_TYP_POS_DOUBLE:  value = std::max(0.0, value); break;
    // an upper limit, such as the spheres' Recursions, is the exporter's own
    case stlExporter_c::PAR_TYP_POS_INTEGER: value = std::max(0.0, std::floor(value)); break;
    case stlExporter_c::PAR_TYP_SWITCH:      value = value != 0 ? 1 : 0; break;
    case stlExporter_c::PAR_TYP_DOUBLE:      break;
  }
  /* a field commits when it loses focus, edited or not: the number its
   * text shows (rounded, see parameter()) is no change, and must not stop
   * bevel and offset from following the rotation model (stlParameterText).
   * Any other value is one, however close */
  const double now = m_stl->getParameter(unsigned(index));
  const auto type = m_stl->getParameterType(unsigned(index));
  if (type != stlExporter_c::PAR_TYP_SWITCH &&
      (value == now || (type != stlExporter_c::PAR_TYP_POS_INTEGER && value == QString::number(now, 'g', 4).toDouble())))
    return;
  m_stl->setParameter(unsigned(index), value);
  m_revision++;
  emit valuesChanged();
  rebuild();
}

/* legacy cb_Update3DView */
void StlExportController::rebuild(void) {
  m_mesh.reset();
  m_volumeText.clear();
  m_error.clear();
  const puzzle_c & p = m_doc->session().puzzle();

  if (m_stl && unsigned(m_shape) < p.getNumberOfShapes()) {
    std::unique_ptr<Polyhedron> poly;
    try {
      poly.reset(m_stl->getMesh(*p.getShape(unsigned(m_shape))));
    } catch (const stlException_c & e) {
      m_error = QString::fromUtf8(e.comment);
    } catch (...) {
      m_error = QString::fromLatin1(faultyMesh);
    }
    if (poly && poly->vBegin() != poly->vEnd()) {
      auto mesh = std::make_shared<btui::ShapeMesh>(btui::buildPolyhedronMesh(*poly, m_insides));
      const btui::Vec3 c = (mesh->boundsMin + mesh->boundsMax) * 0.5f;
      m_camera.setScene(c, std::max(0.5f, btui::length(mesh->boundsMax - mesh->boundsMin) * 0.5f));
      m_mesh = std::move(mesh);
      m_volumeText = tr("Volume: %1 cubic-units").arg(double(volume(*poly)), 0, 'f', 1);
    }
  }
  m_meshRevision++;
  emit meshChanged();
  emit frameChanged();
}

SceneFrame StlExportController::frame(float devicePixelRatio) const {
  SceneFrame f = baseFrame(devicePixelRatio);
  if (m_mesh) {
    f.mesh = m_mesh;
    f.meshRevision = m_meshRevision;
    f.xray = m_insides;
  }
  return f;
}

QUrl StlExportController::folder(void) const {
  /* legacy: the puzzle's folder, or the home directory for an unsaved
   * puzzle -- it exists and is writable, unlike the working directory of an
   * application started from a bundle or a shortcut */
  const auto & name = m_doc->session().fileName();
  if (name.empty())
    return QUrl::fromLocalFile(QDir::homePath());
  return m_doc->folder();
}

QString StlExportController::suggestedName(void) const {
  const QString shape = QStringLiteral("S%1").arg(m_shape + 1);
  const auto & name = m_doc->session().fileName();
  if (name.empty())
    return shape + QStringLiteral(".stl");
  return QFileInfo(m_doc->fileName()).completeBaseName() + QLatin1Char('-') + shape + QStringLiteral(".stl");
}

bool StlExportController::exportTo(const QUrl & file) {
  const puzzle_c & p = m_doc->session().puzzle();
  if (!m_stl || unsigned(m_shape) >= p.getNumberOfShapes())
    return false;
  QString path = localPath(file);
  if (path.isEmpty())
    return false;
  if (QFileInfo(path).suffix().isEmpty())
    path += QStringLiteral(".stl");

  m_stl->setBinaryMode(m_binary);
  try {
    // the exporter opens the file with fopen(): a narrow, local 8-bit name,
    // the same limit legacy has on Windows outside the active code page
    m_stl->write(QFile::encodeName(QDir::toNativeSeparators(path)).constData(), *p.getShape(unsigned(m_shape)));
  } catch (const stlException_c & e) {
    emit failed(QString::fromUtf8(e.comment));
    return false;
  } catch (...) {
    emit failed(QString::fromLatin1(faultyMesh));
    return false;
  }
  emit exported(QFileInfo(path).fileName());
  return true;
}

// --- Export Solution to STL -------------------------------------------------

void StlExportController::setSolutionShapes(const QList<int> & shapes) {
  if (shapes == m_solution)
    return;
  m_solution = shapes;
  // the preview starts on the solution's first shape
  if (!m_solution.isEmpty() && !m_solution.contains(m_shape))
    setShape(m_solution.first());
  emit solutionChanged();
}

void StlExportController::setSolutionProblem(int problem) {
  if (problem == m_solutionProblem)
    return;
  m_solutionProblem = problem;
  emit solutionChanged();
}

QStringList StlExportController::solutionPaths(const QString & folder) const {
  // named together, so shapes whose names clash get files of their own
  const puzzle_c & p = m_doc->session().puzzle();
  std::vector<std::string> names;
  std::vector<unsigned int> numbers;
  for (int shape : m_solution) {
    names.push_back(unsigned(shape) < p.getNumberOfShapes() ? p.getShape(unsigned(shape))->getName() : std::string());
    numbers.push_back(unsigned(shape) + 1);
  }
  QStringList out;
  for (const std::string & name : btui::pieceFileNames(names, numbers))
    out << QDir(folder).filePath(QString::fromStdString(name + ".stl"));
  return out;
}

int StlExportController::existingSolutionFiles(const QUrl & folder) const {
  const QString dir = localPath(folder);
  if (dir.isEmpty())
    return 0;
  int n = 0;
  for (const QString & path : solutionPaths(dir))
    n += QFileInfo::exists(path) ? 1 : 0;
  return n;
}

int StlExportController::exportSolution(const QUrl & folder) {
  const puzzle_c & p = m_doc->session().puzzle();
  const QString dir = localPath(folder);
  if (!m_stl || dir.isEmpty() || m_solution.isEmpty())
    return 0;
  m_stl->setBinaryMode(m_binary);
  int written = 0;
  QStringList errors;
  const QStringList paths = solutionPaths(dir);
  for (qsizetype i = 0; i < m_solution.size(); i++) {
    const int shape = m_solution[i];
    if (unsigned(shape) >= p.getNumberOfShapes())
      continue;
    const QString & path = paths[i];
    try {
      // fopen() inside: a local 8-bit name, as exportTo()
      m_stl->write(QFile::encodeName(QDir::toNativeSeparators(path)).constData(), *p.getShape(unsigned(shape)));
      written++;
    } catch (const stlException_c & e) {
      errors << tr("%1: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.comment));
    } catch (...) {
      errors << tr("%1: %2").arg(QFileInfo(path).fileName(), QString::fromLatin1(faultyMesh));
    }
  }
  if (!errors.isEmpty())
    emit failed(errors.join(QLatin1Char('\n')));
  if (written > 0)
    emit exported(written == 1 ? tr("1 piece shape") : tr("%1 piece shapes").arg(written));
  return written;
}
