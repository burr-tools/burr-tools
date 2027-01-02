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
#include "imageexportcontroller.h"

#include "app.h"
#include "documentcontroller.h"
#include "guarded.h"
#include "localpath.h"
#include "offscreenrenderer.h"
#include "pipelinecache.h"
#include "settingscontroller.h"
#include "shapesmodel.h"

#include "../uicore/imagepages.h"

#include "../lib/assembly.h"
#include "../lib/bt_assert.h"
#include "../lib/disasmtomoves.h"
#include "../lib/disassembly.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/solution.h"

#include <QDir>
#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <optional>

namespace {

  QString word(std::string_view w) { return QString::fromLatin1(w.data(), qsizetype(w.size())); }

  // legacy draws the measuring pictures 600 x 200 and the final ones three
  // times as wide as high, then crops them to their content
  const int kMeasureHeight = 200;
  const int kWidthFactor = 3;

  // a page at most this many pixels wide and high: 16384 x 16384 is 1 GiB of
  // ARGB, and A4 at 1200 dpi (9921 x 14031) still fits
  const int kMaxPagePixels = 16384;

  /* the columns that hold something, as a multiple of `multiple` wide
   * (legacy image_c::minimizeWidth); at least one */
  QRect contentColumns(const QImage & img, int multiple) {
    int lo = img.width(), hi = -1;
    for (int y = 0; y < img.height(); y++) {
      const QRgb * line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
      for (int x = 0; x < img.width(); x++)
        if (qAlpha(line[x]) != 0) {
          lo = std::min(lo, x);
          hi = std::max(hi, x);
        }
    }
    if (hi < lo)
      return QRect(0, 0, std::max(1, multiple), img.height());
    int w = hi - lo + 1;
    w = (w + multiple - 1) / multiple * multiple;
    lo = std::min(lo, std::max(0, img.width() - w));
    return QRect(lo, 0, std::min(w, img.width()), img.height());
  }
}

ImageExportController::ImageExportController(SettingsController * settings, DocumentController * doc,
                                             ShapesModel * shapes, QObject * parent) :
  SceneController(settings, parent), m_doc(doc), m_shapes(shapes)
{
  m_timer.setSingleShot(true);
  m_timer.setInterval(0);
  connect(&m_timer, &QTimer::timeout, this, &ImageExportController::step);

  // a document opened from the Finder, or an undo, while the dialog is up:
  // the shape and problem chosen may no longer exist
  connect(doc, &DocumentController::documentReplaced, this, &ImageExportController::documentChanged);
  connect(doc, &DocumentController::historyApplied, this, &ImageExportController::documentChanged);
  // a large file being read: more can be exported as more of it is in
  const auto more = [this] {
    if (m_open)
      emit contentChanged();
  };
  connect(doc, &DocumentController::problemsAppended, this, more);
  connect(doc, &DocumentController::solutionsArrived, this, more);
  connect(doc, &DocumentController::loadFinished, this, more);
}

ImageExportController::~ImageExportController() = default;

// --- what to export ---------------------------------------------------------

bool ImageExportController::canShape(void) const {
  return m_doc->session().puzzle().getNumberOfShapes() > 0;
}

bool ImageExportController::canProblem(void) const {
  return m_doc->session().puzzle().getNumberOfProblems() > 0;
}

/* legacy looks at the first saved solution to decide; the list read under
 * its lock, as a solve may change it meanwhile */
bool ImageExportController::canAssembly(void) const {
  const puzzle_c & p = m_doc->session().puzzle();
  if (unsigned(m_problem) >= p.getNumberOfProblems())
    return false;
  const problem_c * pr = p.getProblem(unsigned(m_problem));
  auto lock = pr->lockSolutions();
  return pr->resultValid() && pr->getNumberOfSavedSolutions() > 0 && pr->getSavedSolution(0)->getAssembly();
}

bool ImageExportController::canSolution(void) const {
  if (!canAssembly())
    return false;
  const problem_c * pr = m_doc->session().puzzle().getProblem(unsigned(m_problem));
  auto lock = pr->lockSolutions();
  return pr->getNumberOfSavedSolutions() > 0 && pr->getSavedSolution(0)->getDisassembly() != nullptr;
}

std::optional<ImageExportController::Job> ImageExportController::assemblyJob(unsigned int problem, unsigned int solution,
                                                                             bool withTree) const {
  const puzzle_c & p = m_doc->session().puzzle();
  if (problem >= p.getNumberOfProblems())
    return std::nullopt;
  const problem_c * pr = p.getProblem(problem);
  auto lock = pr->lockSolutions();
  if (solution >= pr->getNumberOfSavedSolutions())
    return std::nullopt;
  const solution_c * s = pr->getSavedSolution(solution);
  if (!s->getAssembly() || (withTree && !s->getDisassembly()))
    return std::nullopt;
  Job j;
  j.assembly = true;
  j.problem = problem;
  j.pieces = std::make_shared<const assembly_c>(s->getAssembly());
  if (withTree)
    j.tree = std::make_shared<const separation_c>(s->getDisassembly());
  return j;
}

/* legacy cb_Update3DView: an unavailable choice falls back to the next */
void ImageExportController::fixMode(void) {
  if ((m_mode == btui::ImageMode::Disassembly || m_mode == btui::ImageMode::Solution) && !canSolution())
    m_mode = btui::ImageMode::Assembly;
  if (m_mode == btui::ImageMode::Assembly && !canAssembly())
    m_mode = btui::ImageMode::Problem;
  if (m_mode == btui::ImageMode::Problem && !canProblem())
    m_mode = btui::ImageMode::Shape;
}

QString ImageExportController::mode(void) const {
  return word(btui::kImageModes.word(m_mode));
}

void ImageExportController::setMode(const QString & m) {
  const std::optional<btui::ImageMode> v = btui::kImageModes.find(m.toStdString());
  if (!v || *v == m_mode)
    return;
  m_mode = *v;
  fixMode();
  rebuildPreview();
}

void ImageExportController::documentChanged(void) {
  if (!m_open)
    return;
  cancel();      // its jobs name shapes and problems of the puzzle that was
  const puzzle_c & p = m_doc->session().puzzle();
  m_shape = std::clamp(m_shape, 0, std::max(0, int(p.getNumberOfShapes()) - 1));
  m_problem = std::clamp(m_problem, 0, std::max(0, int(p.getNumberOfProblems()) - 1));
  fixMode();
  rebuildPreview();
}

void ImageExportController::setShape(int s) {
  const int n = int(m_doc->session().puzzle().getNumberOfShapes());
  s = std::clamp(s, 0, std::max(0, n - 1));
  if (s == m_shape)
    return;
  m_shape = s;
  rebuildPreview();
}

void ImageExportController::setProblem(int p) {
  const int n = int(m_doc->session().puzzle().getNumberOfProblems());
  p = std::clamp(p, 0, std::max(0, n - 1));
  if (p == m_problem)
    return;
  m_problem = p;
  fixMode();
  rebuildPreview();
}

btui::ColorMode ImageExportController::colorMode(void) const {
  return m_constraint ? btui::ColorMode::Voxel : btui::ColorMode::Piece;
}

btui::SceneContent ImageExportController::sceneFor(const Job & j) const {
  const puzzle_c & p = m_doc->session().puzzle();
  // the pictures look like the 3D view: Settings ▸ Voxel style
  if (!j.assembly)
    return btui::buildShapeScene(p, j.shape, colorMode(), m_voxelStyle);
  if (j.problem >= p.getNumberOfProblems() || !j.pieces)
    return btui::SceneContent();
  const problem_c & pr = *p.getProblem(j.problem);
  if (j.step < 0 || !j.tree)
    return btui::buildAssemblyScene(pr, *j.pieces, colorMode(), nullptr, false, m_voxelStyle);
  disasmToMoves_c dtm(j.tree.get(), 20, pr.getNumberOfPieces());
  dtm.setStep(float(j.step), false, true);
  return btui::buildAssemblyScene(pr, *j.pieces, colorMode(), &dtm, j.dim, m_voxelStyle);
}

/* the preview shows what legacy's does: the shape, the problem's result,
 * or the first solution's assembly */
void ImageExportController::rebuildPreview(void) {
  const puzzle_c & p = m_doc->session().puzzle();
  std::optional<Job> j;
  if (m_mode == btui::ImageMode::Shape) {
    if (canShape())
      j = Job{ false, unsigned(m_shape) };
  } else if (m_mode == btui::ImageMode::Problem) {
    if (canProblem() && p.getProblem(unsigned(m_problem))->resultValid())
      j = Job{ false, p.getProblem(unsigned(m_problem))->getResultId() };
  } else if (canAssembly()) {
    j = assemblyJob(unsigned(m_problem), 0, false);
  }

  m_mesh.reset();
  if (j) {
    // reached from every option QML sets
    guarded([&] {
      btui::SceneContent c = sceneFor(*j);
      m_camera.setScene(c.centre, c.radius);
      m_mesh = std::make_shared<btui::ShapeMesh>(std::move(c.mesh));
    });
  }
  m_meshRevision++;
  emit contentChanged();
  emit frameChanged();
}

SceneFrame ImageExportController::frame(float devicePixelRatio) const {
  SceneFrame f = baseFrame(devicePixelRatio);
  applyStyle(f, m_voxelStyle);                                       // as the pictures
  if (m_mesh) {
    f.mesh = m_mesh;
    f.meshRevision = m_meshRevision;
  }
  return f;
}

// --- how ----------------------------------------------------------------------

void ImageExportController::setTransparent(bool t) {
  if (t == m_transparent) return;
  m_transparent = t;
  emit optionsChanged();
}

void ImageExportController::setSupersampling(int aa) {
  aa = std::clamp(aa, 1, 5);
  if (aa == m_aa) return;
  m_aa = aa;
  emit optionsChanged();
}

void ImageExportController::setConstraintColours(bool c) {
  if (c == m_constraint) return;
  m_constraint = c;
  emit optionsChanged();
  rebuildPreview();
}

void ImageExportController::setDimStatic(bool d) {
  if (d == m_dim) return;
  m_dim = d;
  emit optionsChanged();
}

// --- pages --------------------------------------------------------------------

/* legacy cb_SzUpdate: a paper size sets the millimetres, and millimetres
 * with a DPI set the pixels; an empty (0) field leaves its pixels alone */
void ImageExportController::recomputePixels(void) {
  const auto px = [](int mm, int dpi) {
    return int(std::min(unsigned(kMaxPagePixels), btui::pixelsFor(unsigned(mm), unsigned(dpi))));
  };
  if (m_mmX > 0 && m_dpi > 0) m_pxX = px(m_mmX, m_dpi);
  if (m_mmY > 0 && m_dpi > 0) m_pxY = px(m_mmY, m_dpi);
  emit sizeChanged();
}

QString ImageExportController::paper(void) const {
  return word(btui::kPapers.word(m_paper));
}

void ImageExportController::setPaper(const QString & p) {
  const std::optional<btui::Paper> v = btui::kPapers.find(p.toStdString());
  if (!v)
    return;
  btui::PaperSize s{ 0, 0 };
  switch (*v) {
    case btui::Paper::Manual: break;
    case btui::Paper::A4Portrait: s = btui::kA4Portrait; break;
    case btui::Paper::A4Landscape: s = btui::kA4Landscape; break;
    case btui::Paper::LetterPortrait: s = btui::kLetterPortrait; break;
    case btui::Paper::LetterLandscape: s = btui::kLetterLandscape; break;
  }
  m_paper = *v;
  if (s.widthMm) {
    m_mmX = int(s.widthMm);
    m_mmY = int(s.heightMm);
  }
  recomputePixels();
}

void ImageExportController::setSizeXmm(int v) { m_mmX = std::max(0, v); recomputePixels(); }
void ImageExportController::setSizeYmm(int v) { m_mmY = std::max(0, v); recomputePixels(); }
void ImageExportController::setDpi(int v) { m_dpi = std::max(0, v); recomputePixels(); }
void ImageExportController::setPixelX(int v) { if (v == m_pxX) return; m_pxX = std::clamp(v, 1, kMaxPagePixels); emit sizeChanged(); }
void ImageExportController::setPixelY(int v) { if (v == m_pxY) return; m_pxY = std::clamp(v, 1, kMaxPagePixels); emit sizeChanged(); }
void ImageExportController::setPages(int v) { if (v == m_pages) return; m_pages = std::max(1, v); emit sizeChanged(); }

QUrl ImageExportController::folder(void) const {
  // legacy: the puzzle's folder, else the home directory
  if (m_doc->session().fileName().empty())
    return QUrl::fromLocalFile(QDir::homePath());
  return m_doc->folder();
}

QString ImageExportController::suggestedName(void) const {
  if (m_doc->session().fileName().empty())
    return QStringLiteral("test.png");      // legacy's default name
  return QFileInfo(m_doc->fileName()).completeBaseName() + QStringLiteral(".png");
}

// --- the dialog -------------------------------------------------------------

void ImageExportController::begin(void) {
  // the 3D view's projection (Display > Projection sends no settings signal)
  readSettings();
  // a fresh dialog has legacy's defaults
  m_open = true;
  m_mode = btui::ImageMode::Solution;
  m_shape = 0;
  m_problem = 0;
  m_transparent = m_constraint = m_dim = false;
  m_aa = 3;
  m_paper = btui::Paper::Manual;
  m_mmX = m_mmY = 0;
  m_dpi = 300;
  m_pxX = m_pxY = 300;
  m_pages = 1;
  m_progress.clear();
  m_camera.home();
  fixMode();
  emit optionsChanged();
  emit sizeChanged();
  emit progressChanged();
  rebuildPreview();
}

void ImageExportController::end(void) {
  cancel();
  m_open = false;
  m_renderer.reset();
  m_mesh.reset();
  m_meshRevision++;
  emit frameChanged();
}

// --- the export -------------------------------------------------------------

/* legacy cb_Export */
std::vector<ImageExportController::Job> ImageExportController::jobs(void) const {
  std::vector<Job> out;
  const puzzle_c & p = m_doc->session().puzzle();

  if (m_mode == btui::ImageMode::Shape) {
    if (canShape())
      out.push_back(Job{ false, unsigned(m_shape) });
    return out;
  }
  if (!canProblem())
    return out;
  const unsigned int prob = unsigned(m_problem);
  const problem_c * pr = p.getProblem(prob);

  if (m_mode == btui::ImageMode::Problem) {
    if (pr->resultValid())
      out.push_back(Job{ false, pr->getResultId() });
    for (unsigned int part = 0; part < pr->getNumberOfParts(); part++)
      out.push_back(Job{ false, pr->getShapeIdOfPart(part) });
    return out;
  }
  if (!canAssembly())
    return out;
  if (m_mode == btui::ImageMode::Assembly) {
    // the first solution, as legacy exports it
    if (std::optional<Job> a = assemblyJob(prob, 0, false))
      out.push_back(*a);
    return out;
  }

  // the steps of the last solution's disassembly ("for the moment only for
  // the last solution", legacy says), copied with it under the list's lock
  std::optional<Job> newest;
  {
    auto lock = pr->lockSolutions();
    if (pr->getNumberOfSavedSolutions() > 0)
      newest = assemblyJob(prob, pr->getNumberOfSavedSolutions() - 1, true);
  }
  if (!newest)
    return out;
  Job base = *newest;
  const int moves = int(base.tree->sumMoves());
  base.dim = m_dim;
  if (m_mode == btui::ImageMode::Disassembly) {
    for (int s = 0; s < moves; s++) {
      Job j = base;
      j.step = s;
      out.push_back(j);
    }
  } else {
    // the assembly: the disassembly backwards, ending assembled, undimmed
    for (int s = moves - 1; s > 0; s--) {
      Job j = base;
      j.step = s;
      out.push_back(j);
    }
    Job last = base;
    last.step = 0;
    last.dim = false;
    out.push_back(last);
  }
  return out;
}

/* One picture: drawn kWidthFactor times as wide as high, supersampled,
 * cropped to the columns with content and scaled to `height`. Within the
 * render budget (btui::planRender): a large one with less supersampling,
 * a huge one lower and scaled up. */
QImage ImageExportController::drawPicture(const Job & j, int height, int aa) {
  static quint64 revision = 0;
  btui::SceneContent c = sceneFor(j);
  const btui::RenderSize r = btui::planRender(unsigned(height), unsigned(kWidthFactor), unsigned(aa));
  aa = int(r.supersampling);
  const int h = int(r.height) * aa, w = h * kWidthFactor;

  btui::Camera cam;
  cam.setViewport(float(w), float(h));
  cam.setProjection(m_camera.projection());
  cam.setOrientation(m_camera.orientation());
  cam.setScene(c.centre, c.radius);

  SceneFrame f;
  f.clear = QColor(0, 0, 0, 0);
  f.view = cam.viewMatrix();
  f.projection = cam.projectionMatrix();
  f.mesh = std::make_shared<btui::ShapeMesh>(std::move(c.mesh));   // moved, not copied
  f.meshRevision = ++revision;
  applyStyle(f, m_voxelStyle);                                       // as the 3D view

  QImage img = m_renderer->render(f, QSize(w, h));
  if (img.isNull())
    return img;
  img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  img = img.copy(contentColumns(img, aa));
  if (h != height)
    img = img.scaled(int(qint64(img.width()) * height / h), height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  return img;
}

void ImageExportController::start(const QUrl & file) {
  if (busy())
    return;
  QString path = localPath(file);
  if (path.isEmpty())
    return;
  if (path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
    path.chop(4);
  m_base = path;
  m_written.clear();

  m_jobs = jobs();
  if (m_jobs.empty()) {
    stop(QString());
    return;
  }
  if (!m_renderer) {
    m_renderer = std::make_unique<OffscreenRenderer>();
    m_renderer->setPipelineCacheFile(PipelineCache::offscreenFile(m_settings->file()));
  }
  if (!m_renderer->isValid()) {
    stop(tr("Failed"));
    emit failed(tr("There is no graphics backend to draw the images with."));
    return;
  }
  m_ratios.clear();
  m_next = 0;
  m_phase = Phase::Measure;
  m_progress = tr("create Preview image %1 / %2").arg(1).arg(m_jobs.size());
  emit progressChanged();
  m_timer.start();
}

void ImageExportController::cancel(void) {
  if (busy())
    stop(QString());
}

void ImageExportController::stop(const QString & text) {
  m_timer.stop();
  m_phase = Phase::Idle;
  m_jobs.clear();
  m_placer.reset();
  m_page = QImage();
  m_progress = text;
  emit progressChanged();
}

void ImageExportController::step(void) {
  try {
    if (m_phase == Phase::Measure) {
      const QImage img = drawPicture(m_jobs[m_next], kMeasureHeight, 1);
      if (img.isNull()) {
        stop(tr("Failed"));
        emit failed(tr("The image could not be drawn."));
        return;
      }
      m_ratios.push_back(double(img.width()) / kMeasureHeight);
      if (++m_next < m_jobs.size()) {
        m_progress = tr("create Preview image %1 / %2").arg(m_next + 1).arg(m_jobs.size());
      } else {
        m_lineHeight = int(btui::planLineHeight(m_ratios, unsigned(m_pxX), unsigned(m_pxY), unsigned(m_pages)));
        m_placer.emplace(unsigned(m_pxX), unsigned(m_pxY), unsigned(m_lineHeight));
        m_next = 0;
        m_phase = Phase::Draw;
        m_progress = tr("create image %1 / %2").arg(1).arg(m_jobs.size());
      }
    } else if (m_phase == Phase::Draw) {
      const QImage img = drawPicture(m_jobs[m_next], m_lineHeight, m_aa);
      if (img.isNull()) {
        stop(tr("Failed"));
        emit failed(tr("The image could not be drawn."));
        return;
      }
      if (!placePicture(img))
        return;
      if (++m_next < m_jobs.size()) {
        m_progress = tr("create image %1 / %2").arg(m_next + 1).arg(m_jobs.size());
      } else {
        if (!writePage())
          return;
        const int pages = int(m_written.size());
        stop(tr("Done"));
        emit finished(pages, m_written.isEmpty() ? QString() : QFileInfo(m_written.first()).fileName());
        return;
      }
    } else {
      return;
    }
  } catch (const std::exception & e) {
    stop(tr("Failed"));
    if (App * app = App::instance())
      app->handleInternalError(e);
    return;
  }
  emit progressChanged();
  m_timer.start();
}

/* Put a drawn picture on its page. A picture that lands on the next page
 * completes the one before, which is written and let go first: only the
 * page being filled is held, never every picture of the export. False (and
 * the export stopped) when a page could not be made or written. */
bool ImageExportController::placePicture(const QImage & img) {
  const btui::Placement p = m_placer->next(unsigned(img.width()));
  if (!m_page.isNull() && p.page != m_pageIndex && !writePage())
    return false;
  if (m_page.isNull()) {
    m_page = QImage(m_pxX, m_pxY, QImage::Format_ARGB32_Premultiplied);
    if (m_page.isNull()) {
      stop(tr("Failed"));
      emit failed(tr("There is not enough memory for a page of %1 × %2 pixels.").arg(m_pxX).arg(m_pxY));
      return false;
    }
    m_page.fill(m_transparent ? QColor(0, 0, 0, 0) : QColor(Qt::white));
    m_pageIndex = p.page;
  }
  QPainter painter(&m_page);
  painter.drawImage(int(p.x), int(p.y), img);
  return true;
}

/* Write the page being filled, if any, and let it go. */
bool ImageExportController::writePage(void) {
  if (m_page.isNull())
    return true;
  const QString name = m_base + QStringLiteral("%1.png").arg(m_pageIndex, 3, 10, QLatin1Char('0'));
  m_progress = tr("save page %1").arg(m_pageIndex);
  emit progressChanged();
  const bool saved = m_page.save(name, "PNG");
  m_page = QImage();
  if (!saved) {
    // one failed page fails the export: the rest would fail the same way
    stop(tr("Failed"));
    emit failed(tr("Could not write the image to\n%1\n\nCheck that the path exists and is writable.")
                  .arg(QDir::toNativeSeparators(name)));
    return false;
  }
  m_written << name;
  return true;
}

void ImageExportController::finish(void) {
  while (busy()) {
    m_timer.stop();
    step();
  }
}
