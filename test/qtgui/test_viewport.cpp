/* Qt Test cases for the 3D view: the controller's frames and gestures, the
 * view cube's painting, and real renders through an offscreen QRhi.
 *
 * TestViewportItem draws the real 3D view item the same way: Qt Quick
 * renders it through a QQuickRenderControl into the renderer's own QRhi.
 *
 * Render tests draw into a texture with no window, through the same
 * OffscreenRenderer the image export uses: Direct3D 11 on its WARP software
 * rasteriser on Windows (the same pixels on every machine, no GPU needed),
 * OpenGL elsewhere, or what BURRTOOLS_OFFSCREEN_RHI asks for (Linux CI:
 * vulkan, on Mesa's lavapipe). Where no backend can be made they skip, or
 * fail when BURRTOOLS_REQUIRE_GPU_TESTS is set (test_gpu.h). Renders are also
 * written next to the test binary (build/test/qtgui/render-*.png) for a look
 * by eye.
 *
 * They assert on pixels the spec fixes -- the background is the canvas
 * token, the shape covers the centre, the slab tints its layer -- rather
 * than comparing whole images, so driver rounding and anti-aliasing do not
 * make them flaky.
 */
#include "test_viewport.h"

#include "app.h"
#include "offscreenrenderer.h"
#include "pipelinecache.h"
#include "settingscontroller.h"
#include "test_gpu.h"
#include "scenerenderer.h"
#include "theme.h"
#include "viewcubeitem.h"
#include "editorcontroller.h"
#include "iconprovider.h"
#include "layoutcontroller.h"
#include "solvercontroller.h"
#include "viewportcontroller.h"
#include "voxelviewport.h"

#include "../../src/lib/gridtype.h"
#include "../../src/lib/puzzle.h"
#include "../../src/lib/voxel.h"
#include "../../src/uicore/commands.h"
#include "../../src/uicore/gridcells.h"
#include "../alloccount.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QStandardPaths>
#include <QImage>
#include <QPainter>
#include <QFile>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QQuickGraphicsConfiguration>
#include <QQuickGraphicsDevice>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

#include <cmath>
#include <memory>

namespace {

  struct AppFixture {
    QTemporaryDir dir;
    std::unique_ptr<App> app;

    AppFixture() {
      app = std::make_unique<App>(dir.filePath(QStringLiteral("s.rc")), dir.filePath(QStringLiteral("l.rc")));
      app->viewport()->setViewportSize(320, 240);
    }

    bool load(const char * file) { return app->document()->loadPath(QString::fromLatin1(file)); }
  };

  /* A renderer without a window and the size to draw at. Software where the
   * platform has a software rasteriser, so the pixels are the same everywhere. */
  struct OffscreenTarget {
    OffscreenRenderer renderer{ OffscreenRenderer::Backend::Software };
    QSize size;

    bool create(QSize s) {
      size = s;
      return renderer.isValid();
    }

    QImage render(const SceneFrame & f) { return renderer.render(f, size); }
  };

  bool near(QColor a, QColor b, int tol = 6) {
    return std::abs(a.red() - b.red()) <= tol && std::abs(a.green() - b.green()) <= tol &&
           std::abs(a.blue() - b.blue()) <= tol;
  }

  /* next to the test binary, in the build tree -- never in the sources */
  void saveForInspection(const QImage & img, const char * name) {
    img.save(QCoreApplication::applicationDirPath() + QStringLiteral("/render-%1.png").arg(QString::fromLatin1(name)));
  }
}

// ---------------------------------------------------------------------------

void TestViewportController::framesFollowTheDisplayOptions() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  QVERIFY(v->hasShape());

  // defaults (C06): axes, bounds and slab on, dimming off
  SceneFrame fr = v->frame(1);
  QVERIFY(fr.mesh);
  QCOMPARE(fr.dimAxis, -1);
  // 3 axes + 12 dashed boundary edges + 12 slab edges
  QCOMPARE(int(fr.lines.size()), 3 + 12 + 12);
  QCOMPARE(int(fr.overlayFaces.size()), 36);

  v->setDisplayAxes(false);
  v->setDisplayBounds(false);
  fr = v->frame(1);
  QCOMPARE(int(fr.lines.size()), 12);

  v->setDisplayDimOtherLayers(true);
  f.app->editor()->setPlane(EditorController::XZ);   // XZ: layers run along Y
  QCOMPARE(v->frame(1).dimAxis, 1);

  // a described grid: the faces' cells carry their layer, whatever its z
  f.app->document()->newDocument(gridType_c::GT_HEXAGONAL_PRISM);
  f.app->document()->editStructure(0, [](puzzle_c & p) { p.addShape(6, 6, 6); return true; });
  f.app->shapes()->select(0);
  EditorController * e = f.app->editor();
  const int layer = e->layerCount() / 2;
  e->setLayer(layer);
  for (const btui::GridCell & c : btui::gridLayout(*e->shape(), btui::Plane::XY, layer).cells) {
    e->press(c.col, c.row, false, Qt::NoModifier);
    e->release();
  }
  QTRY_VERIFY(v->frame(1).mesh && !v->frame(1).mesh->opaque.empty());
  fr = v->frame(1);
  QCOMPARE(fr.dimAxis, 2);
  QCOMPARE(int(fr.dimLayer), layer);
  for (const btui::MeshVertex & m : fr.mesh->opaque)
    QCOMPARE(int(m.cell[2]), layer);
}

void TestViewportController::slabAndDimOnlyWithTheEditorVisible() {
  // T-C06-9 / AC-C11-08
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  v->setDisplayDimOtherLayers(true);
  QVERIFY(!v->frame(1).overlayFaces.empty());

  f.app->layout()->setRightCollapsed(true);
  QVERIFY(!v->editorVisible());
  SceneFrame fr = v->frame(1);
  QVERIFY(fr.overlayFaces.empty());
  QCOMPARE(fr.dimAxis, -1);

  f.app->layout()->setRightCollapsed(false);
  f.app->layout()->toggleFocus3d();
  QVERIFY(v->frame(1).overlayFaces.empty());
  f.app->layout()->toggleFocus3d();
  f.app->layout()->toggleFocus2d();
  QVERIFY(!v->frame(1).overlayFaces.empty());
}

void TestViewportController::displayOptionsPersist() {
  QTemporaryDir dir;
  const QString s = dir.filePath(QStringLiteral("s.rc")), l = dir.filePath(QStringLiteral("l.rc"));
  {
    App app(s, l);
    app.viewport()->setDisplayAxes(false);
    app.viewport()->setProjection(QStringLiteral("orthographic"));
    app.viewport()->setColourView(QStringLiteral("voxel"));
  }
  App app(s, l);
  QCOMPARE(app.viewport()->displayAxes(), false);
  QCOMPARE(app.viewport()->projection(), QStringLiteral("orthographic"));
  QCOMPARE(app.viewport()->colourView(), QStringLiteral("voxel"));
  QCOMPARE(app.viewport()->camera().projection(), btui::Camera::Projection::Orthographic);
}

void TestViewportController::onlyEntitiesShowsTheShape() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  f.app->layout()->setWorkspace(LayoutController::Solver);
  SceneFrame fr = f.app->viewport()->frame(1);
  // the Solver draws its selected solution (C21), not the shape, and none of
  // the shape's overlays (axes, the grid's box)
  QVERIFY(fr.mesh);
  QCOMPARE(fr.mesh.get(), f.app->solver()->sceneMesh());
  QVERIFY(fr.lines.empty());
}

void TestViewportController::aClickWithinTheSlopDoesNotNavigate() {
  // T-C06-3: press, move 3 dp, release -> a click; no orbit
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  const btui::Quat before = v->camera().orientation();
  QSignalSpy clicked(v, &ViewportController::clicked);
  v->pointerPress(Qt::LeftButton, 100, 100, {});
  v->pointerMove(103, 100);
  v->pointerRelease(Qt::LeftButton, 103, 100);
  QCOMPARE(clicked.count(), 1);
  QVERIFY(btui::angleBetween(before, v->camera().orientation()) < 1e-6f);
}

void TestViewportController::dragsOrbitAndPanByMode() {
  // T-C06-7: Orbit mode: left orbits, Shift+left and middle pan;
  // Pan mode: left pans, Shift+left orbits
  for (const char * mode : { "orbit", "pan" }) {
    AppFixture f;
    QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
    ViewportController * v = f.app->viewport();
    v->setNavMode(QString::fromLatin1(mode));
    const bool panMode = QByteArray(mode) == "pan";

    auto drag = [&](Qt::MouseButton b, Qt::KeyboardModifiers m) {
      const btui::Quat q0 = v->camera().orientation();
      const float px = v->camera().panX();
      v->pointerPress(b, 100, 100, m);
      v->pointerMove(140, 110);
      v->pointerRelease(b, 140, 110);
      const bool rotated = btui::angleBetween(q0, v->camera().orientation()) > 1e-4f;
      const bool panned = std::fabs(v->camera().panX() - px) > 1e-6f;
      return std::pair{ rotated, panned };
    };

    auto plain = drag(Qt::LeftButton, {});
    QCOMPARE(plain.first, !panMode);
    QCOMPARE(plain.second, panMode);
    auto shifted = drag(Qt::LeftButton, Qt::ShiftModifier);
    QCOMPARE(shifted.first, panMode);
    QCOMPARE(shifted.second, !panMode);
    auto middle = drag(Qt::MiddleButton, {});
    QCOMPARE(middle.first, false);
    QCOMPARE(middle.second, true);
    // the right button is reserved
    auto right = drag(Qt::RightButton, {});
    QCOMPARE(right.first, false);
    QCOMPARE(right.second, false);
  }
}

void TestViewportController::theWheelZoomsAndHonoursReverseScroll() {
  AppFixture f;
  ViewportController * v = f.app->viewport();
  const float z = v->camera().zoomTarget();
  v->wheel(120);                       // away from the user: zoom in
  QVERIFY(v->camera().zoomTarget() > z);
  f.app->settings()->setReverseScroll(true);
  const float z2 = v->camera().zoomTarget();
  v->wheel(120);
  QVERIFY(v->camera().zoomTarget() < z2);
}

void TestViewportController::theCubeDrivesTheCamera() {
  AppFixture f;
  ViewportController * v = f.app->viewport();
  btui::ViewCube::Hit h;
  h.kind = btui::ViewCube::Kind::Region;
  h.dir = { 1, 0, 0 };
  v->cubeClick(h);
  QVERIFY(v->camera().animating());
  for (int i = 0; i < 30; i++)
    v->tick(16);
  QVERIFY(!v->camera().animating());
  QVERIFY(btui::dot(btui::viewAxisInWorld(v->camera().orientation(), 2), btui::Vec3{ 1, 0, 0 }) > 0.9999f);

  h.kind = btui::ViewCube::Kind::Home;
  v->cubeClick(h);
  for (int i = 0; i < 30; i++)
    v->tick(16);
  QVERIFY(btui::angleBetween(v->camera().orientation(), btui::Camera::homeOrientation()) < 1e-3f);
}

/* P2.4: a frame is built while the render thread waits (synchronize()), so
 * it reads the display options, lighting, voxel style and anti-aliasing
 * from members, not from the settings by string key: with nothing to draw
 * but the mesh it allocates nothing. Each string-keyed read allocated a
 * std::string -- seen on Linux and macOS; MinGW's shared libstdc++ makes
 * its strings inside the DLL, past the counting operator new. */
void TestViewportController::aFrameReadsNoSettings() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  v->setDisplayAxes(false);
  v->setDisplayBounds(false);
  v->setDisplayLayerSlab(false);
  v->setDisplayDimOtherLayers(false);
  QVERIFY(v->frame(1).mesh);                       // built, and the frame has it
  QCOMPARE(btui::test::probeAllocation(64), std::size_t(64));
  std::size_t bytes = 0;
  {
    const btui::test::AllocCount count;
    for (int i = 0; i < 10; i++) {
      const SceneFrame fr = v->frame(1);
      QVERIFY(fr.lines.empty());
    }
    QCOMPARE(v->wantedSamples(), 4);
    bytes = count.bytes();
  }
  QCOMPARE(bytes, std::size_t(0));

  // and the members follow the settings
  f.app->settings()->setLighting(false);
  QVERIFY(!v->frame(1).lighting);
  f.app->settings()->setAntialiasing(QStringLiteral("8x"));
  QCOMPARE(v->wantedSamples(), 8);
  v->setDisplayAxes(true);
  QVERIFY(!v->frame(1).lines.empty());
}

void TestViewportController::layerStepsClampAndFollowThePlane() {
  // T-C08-1 (plane/layer part): a 4x3x5 shape has 5/3/4 layers
  AppFixture f;
  f.app->document()->editStructure(-1, [](puzzle_c & p) { p.addShape(4, 3, 5); return true; });
  f.app->shapes()->refresh();
  f.app->shapes()->select(0);
  EditorController * v = f.app->editor();
  QCOMPARE(v->layerCount(), 5);
  v->setLayer(4);
  v->setPlane(EditorController::XZ);
  QCOMPARE(v->layerCount(), 3);
  QCOMPARE(v->layer(), 2);           // clamped
  v->layerStep(+5);
  QCOMPARE(v->layer(), 2);
  v->layerStep(-1);
  QCOMPARE(v->layer(), 1);
  v->setPlane(EditorController::YZ);
  QCOMPARE(v->layerCount(), 4);
}

// ---------------------------------------------------------------------------

void TestViewCubePaint::drawsTheCubeAndHighlightsTheHoveredRegion() {
  for (bool persp : { false, true }) {
    QImage img(int(btui::ViewCube::kWidth), int(btui::ViewCube::kHeight), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
      QPainter p(&img);
      btui::ViewCube::Hit hover;
      hover.kind = btui::ViewCube::Kind::Region;
      hover.dir = { 0, 0, 1 };
      ViewCubeItem::paintCube(&p, btui::Camera::homeOrientation(), persp, hover, false);
    }
    // the +Z face centre is highlighted (#4f7df0); somewhere off the cube
    // stays transparent
    const QPointF c = [&] {
      btui::Vec3 s = btui::ViewCube::project(btui::Camera::homeOrientation(), persp, { 0.3f, -0.3f, 1 });
      return QPointF(s.x, s.y);
    }();
    QVERIFY(near(img.pixelColor(c.toPoint()), QColor(0x4f, 0x7d, 0xf0), 10));
    QCOMPARE(img.pixelColor(150, 165).alpha(), 0);
    saveForInspection(img, persp ? "viewcube-perspective" : "viewcube-orthographic");
  }
}

void TestViewCubePaint::showsTheArrowsOnlyFaceAligned() {
  auto paint = [](btui::Quat q) {
    QImage img(int(btui::ViewCube::kWidth), int(btui::ViewCube::kHeight), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    ViewCubeItem::paintCube(&p, q, true, {}, false);
    return img;
  };
  const QPoint rightArrow(int(btui::ViewCube::kCentreX + btui::ViewCube::kArrowOffset + 2), int(btui::ViewCube::kCentreY));
  QVERIFY(paint(btui::Camera::lookFrom({ 0, 0, 1 }, 0)).pixelColor(rightArrow).alpha() > 0);
  QCOMPARE(paint(btui::Camera::homeOrientation()).pixelColor(rightArrow).alpha(), 0);
}

// ---------------------------------------------------------------------------

void TestViewportController::theVoxelStyleSettingRebuildsTheMesh() {
  // Settings ▸ 3D view ▸ Voxel style: Flat (default) has outlined faces,
  // Classic legacy's bevelled checker; switching rebuilds the shape's mesh
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  QCOMPARE(f.app->settings()->voxelStyle(), QStringLiteral("flat"));
  auto outlined = [](const SceneFrame & fr) {
    for (const auto & vert : fr.mesh->opaque)
      if (vert.edge[0] < 1.5f || vert.edge[1] < 1.5f || vert.edge[2] < 1.5f)
        return true;
    return false;
  };
  const SceneFrame flat = v->frame(1);
  QVERIFY(flat.mesh);
  QVERIFY(outlined(flat));

  QSignalSpy rebuilt(v, &ViewportController::sceneChanged);
  f.app->settings()->setVoxelStyle(QStringLiteral("legacy"));
  QTRY_COMPARE(rebuilt.count(), 1);            // once the change is through
  QCoreApplication::processEvents();
  QCOMPARE(rebuilt.count(), 1);                // and only once
  const SceneFrame classic = v->frame(1);
  QVERIFY(classic.meshRevision != flat.meshRevision);
  QVERIFY(!outlined(classic));
  QVERIFY(classic.mesh->opaque.size() > flat.mesh->opaque.size());   // the bevels

  // another setting leaves the mesh alone
  f.app->settings()->setLighting(false);
  QCOMPARE(rebuilt.count(), 1);
  f.app->settings()->setLighting(true);

  f.app->settings()->resetSection(QStringLiteral("view3d"));
  QCOMPARE(f.app->settings()->voxelStyle(), QStringLiteral("flat"));
  QVERIFY(outlined(v->frame(1)));
}

void TestViewCubePaint::theItemHasRoomForTheAxisLabelsAndHitsThroughIt() {
  // the item is the design's 156 x 170 plus room at the left and the bottom
  // for the axis labels; a press is mapped back into the design's dp
  AppFixture f;
  ViewCubeItem item;
  QCOMPARE(item.implicitWidth(), double(btui::ViewCube::kWidth + btui::ViewCube::kPadLeft));
  QCOMPARE(item.implicitHeight(), double(btui::ViewCube::kHeight + btui::ViewCube::kPadBottom));
  item.setSize(QSizeF(item.implicitWidth(), item.implicitHeight()));
  item.setController(f.app->viewport());
  const btui::Quat q = f.app->viewport()->camera().orientation();
  const bool persp = f.app->viewport()->camera().projection() == btui::Camera::Projection::Perspective;
  // the +Z face's centre, in the design's coordinates, then in the item's
  const btui::Vec3 c = btui::ViewCube::project(q, persp, { 0, 0, 1 });
  const btui::ViewCube::Hit hit = item.hitAt(QPointF(c.x + btui::ViewCube::kPadLeft, c.y));
  QCOMPARE(int(hit.kind), int(btui::ViewCube::Kind::Region));
  QVERIFY(hit.dir == (btui::CubeDir{ 0, 0, 1 }));
  // the same point without the padding is somewhere else on the cube or off it
  QVERIFY(!(item.hitAt(QPointF(c.x, c.y)).dir == (btui::CubeDir{ 0, 0, 1 })) ||
          item.hitAt(QPointF(c.x, c.y)).kind != btui::ViewCube::Kind::Region);
  // the padding itself holds nothing to press
  QCOMPARE(int(item.hitAt(QPointF(4, 4)).kind), int(btui::ViewCube::Kind::None));
}

namespace {

  /* the items' event handlers, callable as the window would call them */
  struct InputCube : ViewCubeItem {
    using ViewCubeItem::hoverMoveEvent;
    using ViewCubeItem::hoverLeaveEvent;
    using ViewCubeItem::mousePressEvent;
    using ViewCubeItem::mouseMoveEvent;
    using ViewCubeItem::mouseReleaseEvent;
    using ViewCubeItem::mouseDoubleClickEvent;
  };

  struct InputView : VoxelViewport {
    using VoxelViewport::mousePressEvent;
    using VoxelViewport::mouseMoveEvent;
    using VoxelViewport::mouseReleaseEvent;
    using VoxelViewport::mouseUngrabEvent;
    using VoxelViewport::wheelEvent;
  };

  /* a cube on the fixture's 3D view, at its design size */
  struct CubeFixture : AppFixture {
    InputCube cube;
    CubeFixture() {
      cube.setSize(QSizeF(cube.implicitWidth(), cube.implicitHeight()));
      cube.setController(app->viewport());
    }
    btui::Camera & camera(void) { return app->viewport()->camera(); }
    /* the centre of the cube face pointing along `dir`, in item coordinates */
    QPointF faceCentre(btui::CubeDir dir) {
      const bool persp = camera().projection() == btui::Camera::Projection::Perspective;
      const btui::Vec3 c = btui::ViewCube::project(camera().orientation(), persp, dir.vec());
      return QPointF(c.x + btui::ViewCube::kPadLeft, c.y);
    }
  };

  QMouseEvent mouse(QEvent::Type t, QPointF p, Qt::MouseButton b = Qt::LeftButton,
                    Qt::KeyboardModifiers mods = Qt::NoModifier) {
    const Qt::MouseButtons held = t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(b);
    return QMouseEvent(t, p, p, t == QEvent::MouseMove ? Qt::NoButton : b, held, mods);
  }

  QHoverEvent hover(QEvent::Type t, QPointF p) {
    return QHoverEvent(t, p, p, p);
  }

  bool sameQuat(btui::Quat a, btui::Quat b) {
    // q and -q are the same rotation
    const float d = std::abs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z);
    return d > 0.9999f;
  }
}

void TestViewInput::hoveringTheCubeHighlightsAndLeavingClears() {
  CubeFixture f;
  const QPointF top = f.faceCentre({ 0, 0, 1 });
  QSignalSpy frames(f.app->viewport(), &SceneController::frameChanged);

  auto e = hover(QEvent::HoverMove, top);
  f.cube.hoverMoveEvent(&e);
  QCOMPARE(int(f.app->viewport()->cubeHover().kind), int(btui::ViewCube::Kind::Region));
  QVERIFY(f.app->viewport()->cubeHover().dir == (btui::CubeDir{ 0, 0, 1 }));
  QCOMPARE(f.cube.cursor().shape(), Qt::PointingHandCursor);
  QCOMPARE(frames.count(), 1);
  f.cube.hoverMoveEvent(&e);                       // the same region: no repaint
  QCOMPARE(frames.count(), 1);

  auto off = hover(QEvent::HoverMove, QPointF(4, 4));
  f.cube.hoverMoveEvent(&off);
  QCOMPARE(int(f.app->viewport()->cubeHover().kind), int(btui::ViewCube::Kind::None));
  QCOMPARE(f.cube.cursor().shape(), Qt::ArrowCursor);

  f.cube.hoverMoveEvent(&e);
  auto leave = hover(QEvent::HoverLeave, QPointF(-1, -1));
  f.cube.hoverLeaveEvent(&leave);
  QCOMPARE(int(f.app->viewport()->cubeHover().kind), int(btui::ViewCube::Kind::None));
  QCOMPARE(f.cube.cursor().shape(), Qt::ArrowCursor);
}

void TestViewInput::clickingAFaceTurnsTheViewThere() {
  CubeFixture f;
  const btui::Quat before = f.camera().orientation();
  const QPointF top = f.faceCentre({ 0, 0, 1 });
  auto press = mouse(QEvent::MouseButtonPress, top);
  f.cube.mousePressEvent(&press);
  QVERIFY(press.isAccepted());
  auto release = mouse(QEvent::MouseButtonRelease, top);
  f.cube.mouseReleaseEvent(&release);
  QVERIFY(f.camera().animating());
  QTRY_VERIFY_WITH_TIMEOUT(!f.camera().animating(), 5000);     // on the view's own timer
  QVERIFY(!sameQuat(before, f.camera().orientation()));
  // now looking straight at that face: its centre is the cube's centre
  const QPointF centre = f.faceCentre({ 0, 0, 1 });
  QVERIFY(std::abs(centre.x() - (btui::ViewCube::kCentreX + btui::ViewCube::kPadLeft)) < 1);
  QVERIFY(std::abs(centre.y() - btui::ViewCube::kCentreY) < 1);
}

void TestViewInput::aPressBesideTheCubeIsLeftToTheView() {
  CubeFixture f;
  auto press = mouse(QEvent::MouseButtonPress, QPointF(4, 4));
  f.cube.mousePressEvent(&press);
  QVERIFY(!press.isAccepted());
  auto dbl = mouse(QEvent::MouseButtonDblClick, QPointF(4, 4));
  f.cube.mouseDoubleClickEvent(&dbl);
  QVERIFY(!dbl.isAccepted());
  QVERIFY(!f.camera().animating());

  // without a 3D view to drive, the cube hits nothing and ignores input
  InputCube lone;
  lone.setSize(QSizeF(lone.implicitWidth(), lone.implicitHeight()));
  QCOMPARE(int(lone.hitAt(f.faceCentre({ 0, 0, 1 })).kind), int(btui::ViewCube::Kind::None));
  auto move = mouse(QEvent::MouseMove, QPointF(50, 50));
  lone.mouseMoveEvent(&move);
  auto release = mouse(QEvent::MouseButtonRelease, QPointF(50, 50));
  lone.mouseReleaseEvent(&release);
}

void TestViewInput::draggingTheCubeOrbitsAndSnaps() {
  CubeFixture f;
  const btui::Quat before = f.camera().orientation();
  const QPointF from = f.faceCentre({ 0, 0, 1 });
  auto press = mouse(QEvent::MouseButtonPress, from);
  f.cube.mousePressEvent(&press);
  // within the click slop nothing turns yet
  auto nudge = mouse(QEvent::MouseMove, from + QPointF(2, 1));
  f.cube.mouseMoveEvent(&nudge);
  QVERIFY(sameQuat(before, f.camera().orientation()));
  for (int i = 1; i <= 6; i++) {
    auto move = mouse(QEvent::MouseMove, from + QPointF(6 * i, 2 * i));
    f.cube.mouseMoveEvent(&move);
  }
  QVERIFY(!sameQuat(before, f.camera().orientation()));
  auto release = mouse(QEvent::MouseButtonRelease, from + QPointF(36, 12));
  f.cube.mouseReleaseEvent(&release);
  // a drag is not a click on the face it ended on; a nearby view may snap
  QTRY_VERIFY_WITH_TIMEOUT(!f.camera().animating(), 5000);
  QVERIFY(!sameQuat(before, f.camera().orientation()));
}

void TestViewInput::doubleClickingAFaceStraightensIt() {
  CubeFixture f;
  const QPointF top = f.faceCentre({ 0, 0, 1 });
  // the platform's sequence: press, release, double-click, release
  auto press = mouse(QEvent::MouseButtonPress, top);
  f.cube.mousePressEvent(&press);
  auto release = mouse(QEvent::MouseButtonRelease, top);
  f.cube.mouseReleaseEvent(&release);
  auto dbl = mouse(QEvent::MouseButtonDblClick, top);
  f.cube.mouseDoubleClickEvent(&dbl);
  QVERIFY(dbl.isAccepted());
  QVERIFY(f.camera().animating());
  auto release2 = mouse(QEvent::MouseButtonRelease, top);
  f.cube.mouseReleaseEvent(&release2);
  QTRY_VERIFY_WITH_TIMEOUT(!f.camera().animating(), 5000);
  const btui::Quat upright = f.camera().orientation();
  QVERIFY(sameQuat(upright, btui::ViewCube::uprightTarget({ 0, 0, 1 }, upright)));

  // only a face centre straightens: an edge does nothing
  btui::ViewCube::Hit edge;
  edge.kind = btui::ViewCube::Kind::Region;
  edge.dir = { 1, 0, 1 };
  f.app->viewport()->cubeDoubleClick(edge);
  QVERIFY(!f.camera().animating());
}

void TestViewInput::theViewOrbitsPansAndZooms() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  InputView view;
  view.setController(f.app->viewport());
  view.setSize(QSizeF(400, 300));
  btui::Camera & cam = f.app->viewport()->camera();
  QCOMPARE(cam.viewportWidth(), 400.0f);

  auto drag = [&](Qt::MouseButton b, Qt::KeyboardModifiers mods) {
    auto press = mouse(QEvent::MouseButtonPress, QPointF(200, 150), b, mods);
    view.mousePressEvent(&press);
    for (int i = 1; i <= 5; i++) {
      auto move = mouse(QEvent::MouseMove, QPointF(200 + 10 * i, 150 + 4 * i), b, mods);
      view.mouseMoveEvent(&move);
    }
    auto release = mouse(QEvent::MouseButtonRelease, QPointF(250, 170), b, mods);
    view.mouseReleaseEvent(&release);
  };

  const btui::Quat before = cam.orientation();
  drag(Qt::LeftButton, Qt::NoModifier);                         // orbit
  QVERIFY(!sameQuat(before, cam.orientation()));
  QCOMPARE(cam.panX(), 0.0f);

  const btui::Quat orbited = cam.orientation();
  drag(Qt::LeftButton, Qt::ShiftModifier);                      // Shift pans
  QVERIFY(sameQuat(orbited, cam.orientation()));
  QVERIFY(cam.panX() != 0.0f);
  const float panned = cam.panX();
  drag(Qt::MiddleButton, Qt::NoModifier);                       // so does the middle button
  QVERIFY(cam.panX() != panned);
  QVERIFY(sameQuat(orbited, cam.orientation()));
  const float x = cam.panX();
  drag(Qt::RightButton, Qt::NoModifier);                        // reserved: nothing
  QCOMPARE(cam.panX(), x);
  QVERIFY(sameQuat(orbited, cam.orientation()));

  const float zoom = cam.zoomTarget();
  QWheelEvent wheel(QPointF(200, 150), QPointF(200, 150), QPoint(), QPoint(0, 120),
                    Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
  view.wheelEvent(&wheel);
  QVERIFY(cam.zoomTarget() > zoom);                             // away from the user: in
  QTRY_VERIFY_WITH_TIMEOUT(std::abs(cam.zoom() - cam.zoomTarget()) < 1e-3f, 5000);
}

void TestViewInput::aPressWithinTheSlopIsAClick() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  InputView view;
  view.setController(f.app->viewport());
  view.setSize(QSizeF(400, 300));
  QSignalSpy clicked(f.app->viewport(), &SceneController::clicked);
  const btui::Quat before = f.app->viewport()->camera().orientation();
  auto press = mouse(QEvent::MouseButtonPress, QPointF(100, 100), Qt::LeftButton, Qt::ControlModifier);
  view.mousePressEvent(&press);
  auto move = mouse(QEvent::MouseMove, QPointF(103, 102));
  view.mouseMoveEvent(&move);
  auto release = mouse(QEvent::MouseButtonRelease, QPointF(103, 102));
  view.mouseReleaseEvent(&release);
  QCOMPARE(clicked.count(), 1);
  QCOMPARE(clicked.at(0).at(2).value<Qt::KeyboardModifiers>(), Qt::KeyboardModifiers(Qt::ControlModifier));
  QVERIFY(sameQuat(before, f.app->viewport()->camera().orientation()));
}

/* the grab taken away mid-drag (a modal opens, the window manager takes the
 * pointer), so no release comes: the next press starts a gesture of its own
 * instead of being ignored and continuing the old one */
void TestViewInput::aDragWhoseGrabIsTakenEndsThere() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  InputView view;
  view.setController(f.app->viewport());
  view.setSize(QSizeF(400, 300));
  btui::Camera & cam = f.app->viewport()->camera();
  QSignalSpy clicked(f.app->viewport(), &SceneController::clicked);

  auto press = mouse(QEvent::MouseButtonPress, QPointF(200, 150));
  view.mousePressEvent(&press);
  auto move = mouse(QEvent::MouseMove, QPointF(260, 170));
  view.mouseMoveEvent(&move);
  view.mouseUngrabEvent();
  const btui::Quat cancelled = cam.orientation();

  // a click somewhere else is a click, and turns nothing
  auto press2 = mouse(QEvent::MouseButtonPress, QPointF(50, 50));
  view.mousePressEvent(&press2);
  auto move2 = mouse(QEvent::MouseMove, QPointF(51, 51));
  view.mouseMoveEvent(&move2);
  auto release2 = mouse(QEvent::MouseButtonRelease, QPointF(51, 51));
  view.mouseReleaseEvent(&release2);
  QCOMPARE(clicked.count(), 1);
  QVERIFY(sameQuat(cancelled, cam.orientation()));
  view.mouseUngrabEvent();                       // nothing on: nothing to end
  QCOMPARE(clicked.count(), 1);
}

void TestViewInput::homeAndFitRunToTheirEnd() {
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  btui::Camera & cam = v->camera();
  const btui::Quat home = cam.orientation();
  cam.panBy(40, 10);
  cam.beginRotate(100, 100);
  cam.rotateTo(180, 140);
  cam.endRotate();
  QVERIFY(!sameQuat(home, cam.orientation()));

  v->fit();                                        // zoom and pan back, orientation kept
  const btui::Quat turned = cam.orientation();
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 5000);
  QCOMPARE(cam.panX(), 0.0f);
  QVERIFY(sameQuat(turned, cam.orientation()));

  v->home();
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 5000);
  QVERIFY(sameQuat(home, cam.orientation()));
}

void TestRender::rendersTheShapeOnTheCanvas() {
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  Theme::instance()->setMode(QStringLiteral("light"));
  QImage img = t.render(f.app->viewport()->frame(1));
  QVERIFY(!img.isNull());
  saveForInspection(img, "pelikan-light");

  // the corners are the canvas token, the centre is the shape (blue S1)
  const QColor canvas = Theme::instance()->canvas();
  QVERIFY(near(img.pixelColor(2, 2), canvas));
  QVERIFY(near(img.pixelColor(317, 237), canvas));
  const QColor mid = img.pixelColor(160, 120);
  QVERIFY(!near(mid, canvas, 20));
  QVERIFY(mid.blue() > mid.red() + 60);
}

void TestRender::hoveringTheGridDrawsTheGhost() {
  // AC-C08-10 / AC-C06-11: the 2D grid's hover shows in 3D -- a placed cube,
  // an erased voxel in danger, a cell inside the shape faint through the
  // voxels in front of it -- and leaves nothing behind
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  f.app->document()->editStructure(-1, [](puzzle_c & p) {
    p.addShape(3, 3, 3);
    for (unsigned x = 0; x < 3; x++)
      for (unsigned y = 0; y < 3; y++)
        for (unsigned z = 0; z < 2; z++)
          p.getShape(0)->setState(x, y, z, voxel_c::VX_FILLED);
    return true;
  });
  f.app->shapes()->refresh();
  f.app->shapes()->select(0);
  ViewportController * v = f.app->viewport();
  EditorController * e = f.app->editor();
  v->setDisplayLayerSlab(false);
  v->camera().setOrientation(btui::Camera::lookFrom({ 0, 0, 1 }, 0));
  const QPoint c(160, 120);                   // the middle cell, (1, 1)
  const QImage plainImage = t.render(v->frame(1));
  const QColor plain = plainImage.pixelColor(c);
  auto changed = [&](const QImage & img) {
    int n = 0;
    for (int y = 0; y < img.height(); y++)
      for (int x = 0; x < img.width(); x++)
        n += !near(img.pixelColor(x, y), plainImage.pixelColor(x, y), 20);
    return n;
  };

  // Fixed on the empty top layer: a cube in front of the voxels, in the
  // drawing colour -- Default, the shape's own -- outlined in accent
  e->setLayer(2);
  e->hover(1, 1);
  QVERIFY(!v->frame(1).ghostFaces.empty());
  const QImage placed = t.render(v->frame(1));
  saveForInspection(placed, "ghost-place");
  QVERIFY2(changed(placed) > 200, "the placed cube's outline shows");
  QVERIFY(near(placed.pixelColor(c), plain, 20));

  // Ctrl: Erase on the voxel below, in the danger colour
  e->setLayer(1);
  e->hover(1, 1);
  // the Erase quick tool: Ctrl, Option on macOS (Qt's Alt; its Control is Command)
  e->setModifiers(btui::currentPlatform() == btui::Platform::Mac ? Qt::AltModifier : Qt::ControlModifier);
  const QImage erased = t.render(v->frame(1));
  saveForInspection(erased, "ghost-erase");
  const QColor r = erased.pixelColor(c);
  QVERIFY2(r.red() > plain.red() + 80, qPrintable(r.name()));        // danger at 50 % over the voxel

  // the bottom layer, behind the voxels in front: still shows, fainter
  e->setLayer(0);
  e->hover(1, 1);
  const QImage hidden = t.render(v->frame(1));
  saveForInspection(hidden, "ghost-hidden");
  const QColor h = hidden.pixelColor(c);
  QVERIFY2(!near(h, plain, 8), qPrintable(h.name()));
  QVERIFY2(h.red() < r.red(), "fainter than in front");

  // off the grid: no ghost
  e->hover(-1, -1);
  QVERIFY(v->frame(1).ghostFaces.empty());
  QCOMPARE(changed(t.render(v->frame(1))), 0);
}

void TestRender::variableVoxelEdgesAreEvenDashes() {
  // C06: a variable voxel's outline is dashed. Seen close up along an edge
  // the dashes come and go at a steady pitch -- the line pipeline's 3 dp
  // dashes, the same from both faces the edge joins.
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  f.app->document()->editStructure(-1, [](puzzle_c & p) {
    p.addShape(1, 1, 1);
    p.getShape(0)->setState(0, 0, 0, voxel_c::VX_VARIABLE);
    return true;
  });
  f.app->shapes()->refresh();
  f.app->shapes()->select(0);
  ViewportController * v = f.app->viewport();
  v->setDisplayAxes(false);
  v->setDisplayBounds(false);
  v->setDisplayLayerSlab(false);
  // straight at the +Z face: its four edges are the square's sides
  v->camera().setOrientation(btui::Camera::lookFrom({ 0, 0, 1 }, 0));
  const SceneFrame fr = v->frame(1);
  QVERIFY(fr.mesh && fr.mesh->edges.size() == 12);
  const QImage img = t.render(fr);
  saveForInspection(img, "variable-edges");

  // the square's top side: find its row, then walk it
  int top = -1;
  for (int y = 0; y < img.height() && top < 0; y++)
    if (img.pixelColor(img.width() / 2, y) != img.pixelColor(img.width() / 2, 0))
      top = y;
  QVERIFY(top > 0);
  int left = -1, right = -1;
  for (int x = 0; x < img.width(); x++)
    if (img.pixelColor(x, top + 2) != img.pixelColor(0, top + 2)) {
      if (left < 0)
        left = x;
      right = x;
    }
  QVERIFY(right - left > 100);
  // dark runs (dashes) and light runs (gaps) along the side, inside its
  // corners: the darkest of the side's first rows, which the 1.2 dp line spans
  std::vector<int> runs;
  bool dark = false;
  int len = 0;
  const QColor face = img.pixelColor((left + right) / 2, img.height() / 2);
  for (int x = left + 8; x < right - 8; x++) {
    int l = 255;
    for (int y = top; y < top + 3; y++)
      l = std::min(l, img.pixelColor(x, y).lightness());
    const bool d = l < face.lightness() - 15;
    if (d != dark && len > 0) {
      runs.push_back(len);
      len = 0;
    }
    dark = d;
    len++;
  }
  QVERIFY2(runs.size() >= 10, qPrintable(QString::number(runs.size())));
  // every whole dash and gap (not the cut ones at the ends) within 2 px of the median
  std::vector<int> inner(runs.begin() + 1, runs.end() - 1);
  std::vector<int> sorted = inner;
  std::sort(sorted.begin(), sorted.end());
  const int median = sorted[sorted.size() / 2];
  for (int r : inner)
    QVERIFY2(std::abs(r - median) <= 2, qPrintable(QStringLiteral("run %1, median %2").arg(r).arg(median)));

  // and at an angle, a block of them, for a look
  f.app->document()->editStructure(0, [](puzzle_c & p) {
    voxel_c * s = p.getShape(0);
    s->resize(2, 2, 2, 0);
    s->setAll(voxel_c::VX_VARIABLE);
    s->setState(0, 0, 0, voxel_c::VX_FILLED);
    return true;
  });
  v->camera().setOrientation(btui::Camera::lookFrom({ 1.0f, 0.7f, 1.4f }, 0));
  saveForInspection(t.render(v->frame(1)), "variable-edges-angled");
}

void TestRender::theTargetsOutgrowTheViewInSteps() {
  // the scene's (multisampled, half-float) targets are made in 64 px steps
  // and kept while the view fits, so a window resize does not make them anew
  // for every pixel; a view drawn in the corner of bigger targets looks the
  // same as one drawn in targets of its own size
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  Theme::instance()->setMode(QStringLiteral("light"));
  const SceneFrame frame = f.app->viewport()->frame(1);

  QVERIFY(!t.render(frame).isNull());
  QCOMPARE(t.renderer.sceneTargetSize(), QSize(320, 256));
  t.size = QSize(330, 250);                       // grows: a step wider
  QVERIFY(!t.render(frame).isNull());
  QCOMPARE(t.renderer.sceneTargetSize(), QSize(384, 256));
  t.size = QSize(320, 256);                       // fits, and uses enough of it: kept
  const QImage inCorner = t.render(frame);
  QCOMPARE(t.renderer.sceneTargetSize(), QSize(384, 256));

  OffscreenTarget own;                            // a whole number of steps: targets its own size
  QVERIFY(own.create(QSize(320, 256)));
  const QImage alone = own.render(frame);
  QCOMPARE(own.renderer.sceneTargetSize(), QSize(320, 256));
  QCOMPARE(inCorner.size(), alone.size());
  int differing = 0;
  for (int y = 0; y < alone.height(); y++)
    for (int x = 0; x < alone.width(); x++)
      if (!near(inCorner.pixelColor(x, y), alone.pixelColor(x, y), 3))
        differing++;
  QCOMPARE(differing, 0);

  t.size = QSize(100, 100);                       // far smaller: given back
  QVERIFY(!t.render(frame).isNull());
  QCOMPARE(t.renderer.sceneTargetSize(), QSize(128, 128));
}

void TestRender::theTargetsMemoryStaysInBudget() {
  // the scene targets' graphics memory follows from their size, format and
  // samples: a large view on a high-DPI screen (1350 x 1250 dp at 150 %,
  // 2025 x 1875 px, targets of 2048 x 1920) stays under 256 MB at the
  // default 4x; 8x nearly doubles it (why 4x is the default)
  const QSize big(2048, 1920);
  const qint64 px = qint64(big.width()) * big.height();
  const qint64 mb = 1024 * 1024;
  const qint64 at4 = SceneRenderer::targetBytes(big, true, 4);
  const qint64 at8 = SceneRenderer::targetBytes(big, true, 8);
  QCOMPARE(at4, px * (8 * 4 + 8 + 4 * 4));        // RGBA16F x4, resolved RGBA16F, depth x4
  QCOMPARE(SceneRenderer::targetBytes(big, true, 1), px * (8 + 4));
  QCOMPARE(SceneRenderer::targetBytes(big, false, 4), px * (4 * 4 + 4 + 4 * 4));
  QVERIFY2(at4 < 256 * mb, qPrintable(QStringLiteral("%1 MB").arg(at4 / mb)));
  QVERIFY(at8 * 10 > at4 * 17);

  // and a renderer counts what it made
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  QVERIFY(!t.render(f.app->viewport()->frame(1)).isNull());
  QCOMPARE(t.renderer.sceneTargetBytes(),
           SceneRenderer::targetBytes(t.renderer.sceneTargetSize(), t.renderer.linearLight(), 1));
}

void TestRender::framesDoNotAllocatePerTriangle() {
  // orbiting a translucent shape sorts its triangles again every frame; the
  // sort and the line list keep their storage, so what a frame allocates (in
  // our code -- Qt keeps its own) is small and does not grow with the mesh.
  // Sorting into new lists, a 16^3 chequerboard of variable voxels (~25k
  // triangles: every other voxel, each a body of its own) took some 400 KB
  // a frame.
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(96, 72)));
  AppFixture f;
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));    // only a store for the shapes
  auto variableCube = [&](unsigned edge) {
    p.addShape(edge, edge, edge);
    voxel_c * v = p.getShape(p.getNumberOfShapes() - 1);
    for (unsigned z = 0; z < edge; z++)
      for (unsigned y = 0; y < edge; y++)
        for (unsigned x = 0; x < edge; x++)
          if ((x + y + z) % 2 == 0)
            v->setState(x, y, z, voxel_c::VX_VARIABLE);
    btui::MeshOptions seeThrough;
    seeThrough.variableAlpha = 0.6f;
    return std::make_shared<const btui::ShapeMesh>(btui::buildShapeMesh(*v, seeThrough));
  };
  auto perFrame = [&](const std::shared_ptr<const btui::ShapeMesh> & mesh, quint64 revision) {
    btui::Camera cam;
    cam.setViewport(96, 72);
    cam.setScene((mesh->boundsMin + mesh->boundsMax) * 0.5f, btui::length(mesh->boundsMax - mesh->boundsMin) * 0.5f);
    SceneFrame fr;
    fr.mesh = mesh;
    fr.meshRevision = revision;
    fr.translucentLayers = true;
    fr.lighting = false;
    btui::addBoxEdges(fr.lines, btui::Box{ mesh->boundsMin, mesh->boundsMax }, btui::Rgba8{ 0, 0, 0, 255 }, 1.0f);
    auto turn = [&](int step) {
      const float a = float(step) * 0.05f;
      cam.setOrientation(btui::Camera::lookFrom({ std::sin(a), 0.4f, std::cos(a) }, 0));
      fr.view = cam.viewMatrix();
      fr.projection = cam.projectionMatrix();
      return !t.render(fr).isNull();
    };
    for (int i = 0; i < 3; i++)                   // the first sort sizes the lists
      if (!turn(i))
        return std::size_t(~0u);
    const btui::test::AllocCount count;
    const int frames = 10;
    for (int i = 3; i < 3 + frames; i++)
      if (!turn(i))
        return std::size_t(~0u);
    return count.bytes() / frames;
  };
  // the counter does see this program's allocations
  QCOMPARE(btui::test::probeAllocation(4000), std::size_t(4000));
  const auto small = variableCube(2), big = variableCube(16);
  QVERIFY(big->translucent.size() / 3 > 20000);
  const std::size_t smallBytes = perFrame(small, 1), bigBytes = perFrame(big, 2);
  const QString got = QStringLiteral("per frame: %1 B for 2^3, %2 B for 16^3").arg(smallBytes).arg(bigBytes);
  qInfo().noquote() << got;
  QVERIFY2(bigBytes < 8192, qPrintable(got));
  QVERIFY2(bigBytes <= smallBytes + 1024, qPrintable(got));
}

void TestRender::classicSeamsShowTheFarSide() {
  // The Classic style draws legacy's bevelled mesh, whose seams between
  // voxels are open (the faces between voxels are not drawn). Legacy draws
  // opaque pieces from both sides, so the far side's faces, seen from
  // behind, fill the grooves; culled, the seams showed the background (and
  // the grid's dashed bounds through them).
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(600, 450)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  f.app->shapes()->select(1);                       // S2, the cage
  f.app->settings()->setVoxelStyle(QStringLiteral("legacy"));
  ViewportController * v = f.app->viewport();
  v->setViewportSize(600, 450);
  btui::Camera & cam = v->camera();
  cam.setOrientation(btui::Camera::lookFrom({ 0.45f, 0.55f, 0.7f }, 0));
  for (int i = 0; i < 6; i++)
    cam.wheel(-100);                                // close in, the seams a pixel or more wide
  cam.tick(100000);

  SceneFrame classic = v->frame(1);
  QVERIFY(!classic.cullBackFaces);
  classic.lines.clear();
  classic.clear = QColor(0, 0, 0, 0);
  auto empty = [](const QImage & img) {
    int n = 0;
    for (int y = 0; y < img.height(); y++)
      for (int x = 0; x < img.width(); x++)
        if (img.pixelColor(x, y).alpha() == 0)
          n++;
    return n;
  };
  const int bothSides = empty(t.render(classic));
  SceneFrame culled = classic;
  culled.cullBackFaces = true;
  const int frontOnly = empty(t.render(culled));
  const QString got = QStringLiteral("background pixels: %1 drawn from both sides, %2 culled").arg(bothSides).arg(frontOnly);
  qInfo().noquote() << got;
  QVERIFY2(frontOnly - bothSides > 200, qPrintable(got));

  // the Flat style's mesh is closed: it keeps culling
  f.app->settings()->setVoxelStyle(QStringLiteral("flat"));
  QVERIFY(v->frame(1).cullBackFaces);
}

void TestRender::lightingChangesTheShading() {
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  SceneFrame lit = f.app->viewport()->frame(1);
  lit.lines.clear();
  lit.overlayFaces.clear();
  SceneFrame flat = lit;
  flat.lighting = false;
  const QImage a = t.render(lit), b = t.render(flat);
  QVERIFY(a.pixelColor(160, 120) != b.pixelColor(160, 120));
}

void TestRender::translucencyBlendsInLinearLight() {
  // Gamma-correct rendering: a white face at 50 % over black is half the
  // light, which sRGB encodes as about 188 (blending the stored sRGB values
  // would give 128). Unlit faces are shaded 0.92 first, as the mock does.
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(64, 64)));
  auto mesh = std::make_shared<btui::ShapeMesh>();
  const float tri[3][2] = { { -1, -1 }, { 3, -1 }, { -1, 3 } };    // counter-clockwise, covers the view
  for (const auto & p : tri) {
    btui::MeshVertex v;
    v.pos[0] = p[0]; v.pos[1] = p[1]; v.pos[2] = 0.5f;
    v.normal[2] = 1;
    v.color = { 255, 255, 255, 128 };
    mesh->translucent.push_back(v);
  }
  SceneFrame fr;
  fr.clear = Qt::black;
  fr.mesh = mesh;
  fr.meshRevision = 1;
  fr.lighting = false;
  const QImage img = t.render(fr);
  QVERIFY(!img.isNull());
  if (!t.renderer.linearLight())
    QSKIP("the device cannot render to RGBA16F: blended as stored");
  auto lin = [](double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
  auto enc = [](double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055; };
  const int expected = int(std::lround(255 * enc((128.0 / 255) * lin(0.92))));
  const QColor px = img.pixelColor(32, 32);
  QVERIFY2(std::abs(px.red() - expected) <= 3 && std::abs(px.green() - expected) <= 3,
           qPrintable(QStringLiteral("%1, expected %2").arg(px.red()).arg(expected)));
}

void TestRender::variableVoxelsAreOneBodyShowingTheirNearestSurface() {
  // The flat style: two variable voxels one behind the other, red and green.
  // They are one see-through body with no face between them, and the
  // renderer blends its nearest surface only: from the front the pixel is
  // the red voxel's at the variable alpha, from the back the green one's,
  // in both compositing modes -- never both colours piled up.
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(64, 64)));
  AppFixture f;
  puzzle_c p(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));    // only a store for the shape and colours
  // voxels take colour ids, which run from 1: addColor's index + 1
  const unsigned red = p.addColor(255, 0, 0) + 1, green = p.addColor(0, 255, 0) + 1;
  p.addShape(1, 1, 2);
  voxel_c * v = p.getShape(p.getNumberOfShapes() - 1);
  v->setState(0, 0, 0, voxel_c::VX_VARIABLE);
  v->setState(0, 0, 1, voxel_c::VX_VARIABLE);
  v->setColor(0, 0, 0, green);          // the back, seen from +z
  v->setColor(0, 0, 1, red);
  btui::MeshOptions opt;
  opt.colors = btui::ColorMode::Voxel;
  for (unsigned i = 0; i < p.colorNumber(); i++) {
    unsigned char r, g, b;
    p.getColor(i, &r, &g, &b);
    opt.palette.push_back({ r / 255.0f, g / 255.0f, b / 255.0f });
  }
  auto mesh = std::make_shared<btui::ShapeMesh>(btui::buildShapeMesh(*v, opt));
  QVERIFY(!mesh->translucent.empty());
  QVERIFY(mesh->opaque.empty());
  QCOMPARE(mesh->translucent.size(), std::size_t(10 * 2 * 3));   // the outer faces of the pair

  auto look = [&](btui::Vec3 from, bool layers) {
    btui::Camera cam;
    cam.setViewport(64, 64);
    cam.setScene((mesh->boundsMin + mesh->boundsMax) * 0.5f, 1.2f);
    cam.setOrientation(btui::Camera::lookFrom(from, 0));
    SceneFrame fr;
    fr.clear = QColor(0, 0, 0, 0);
    fr.view = cam.viewMatrix();
    fr.projection = cam.projectionMatrix();
    fr.mesh = mesh;
    fr.meshRevision = 1;
    fr.lighting = false;
    fr.translucentLayers = layers;
    return t.render(fr).pixelColor(32, 32);
  };
  const double a = opt.variableAlpha;
  for (bool layers : { false, true }) {
    const QColor front = look({ 0, 0, 1 }, layers);
    QVERIFY2(std::abs(front.alphaF() - a) < 0.03, qPrintable(QString::number(front.alphaF())));
    QVERIFY2(front.red() > front.green(), qPrintable(QStringLiteral("red %1 green %2").arg(front.red()).arg(front.green())));
    const QColor back = look({ 0, 0, -1 }, layers);
    QVERIFY2(std::abs(back.alphaF() - a) < 0.03, qPrintable(QString::number(back.alphaF())));
    QVERIFY2(back.green() > back.red(), qPrintable(QStringLiteral("red %1 green %2").arg(back.red()).arg(back.green())));
  }
}

void TestRender::theFlatStyleOutlinesEveryVoxelFace() {
  // C06 / the mock: each voxel face stroked darker, the boundaries between
  // the voxels of a flat region as strongly as the shape's edges; Classic
  // (legacy's bevels and checker) has no such lines. Rendered with and
  // without the outline, only the outline pixels change -- and they get darker.
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  Theme::instance()->setMode(QStringLiteral("light"));
  ViewportController * v = f.app->viewport();
  v->setDisplayAxes(false);
  v->setDisplayBounds(false);
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 3000);

  int strong = 0;   // the full lines: much darker
  auto compareOutline = [&](int * darker, int * lighter) {
    SceneFrame fr = v->frame(1);
    fr.lines.clear();
    fr.overlayFaces.clear();
    const QImage with = t.render(fr);
    fr.outlineStrength = 0;
    const QImage without = t.render(fr);
    *darker = *lighter = strong = 0;
    for (int y = 0; y < with.height(); y++)
      for (int x = 0; x < with.width(); x++) {
        const QColor a = with.pixelColor(x, y), b = without.pixelColor(x, y);
        const int d = (a.red() + a.green() + a.blue()) - (b.red() + b.green() + b.blue());
        if (d < -12) (*darker)++;
        if (d < -70) strong++;
        if (d > 12) (*lighter)++;
      }
    return with;
  };

  int darker = 0, lighter = 0;
  const QImage flat = compareOutline(&darker, &lighter);
  saveForInspection(flat, "pelikan-flat");
  // an 8x8x8 cube shows three faces of 64 voxel faces each, every one
  // stroked in full: well over the few hundred strong pixels its nine edges
  // alone would give
  QVERIFY2(darker > 1500, qPrintable(QStringLiteral("%1 outline pixels").arg(darker)));
  QVERIFY2(strong > 1500, qPrintable(QStringLiteral("%1 strong outline pixels").arg(strong)));
  QCOMPARE(lighter, 0);

  f.app->settings()->setVoxelStyle(QStringLiteral("legacy"));
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 3000);
  saveForInspection(compareOutline(&darker, &lighter), "pelikan-classic");
  QCOMPARE(darker, 0);
  QCOMPARE(lighter, 0);
  f.app->settings()->setVoxelStyle(QStringLiteral("flat"));
}

void TestRender::darkThemeUsesTheDarkCanvas() {
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(160, 120)));
  AppFixture f;
  Theme::instance()->setMode(QStringLiteral("dark"));
  QImage img = t.render(f.app->viewport()->frame(1));
  QVERIFY(near(img.pixelColor(80, 60), Theme::instance()->canvas()));
  Theme::instance()->setMode(QStringLiteral("light"));
}

void TestRender::darkThemeRebuildsTheMeshInTheDarkPieceColours() {
  // the piece colour is baked into the mesh; a theme switch rebuilds it
  // with the other set, so the drawn shape changes colour with the chips
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(160, 120)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  ViewportController * v = f.app->viewport();
  v->setDisplayAxes(false);
  v->setDisplayBounds(false);
  v->setDisplayLayerSlab(false);
  Theme::instance()->setMode(QStringLiteral("light"));
  auto restore = qScopeGuard([] { Theme::instance()->setMode(QStringLiteral("light")); });
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 3000);
  const QColor light = t.render(v->frame(1)).pixelColor(80, 60);

  Theme::instance()->setMode(QStringLiteral("dark"));
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 3000);
  const QColor dark = t.render(v->frame(1)).pixelColor(80, 60);
  QVERIFY(dark != light);
  // both are the blue of shape 1, the dark set's lighter
  QVERIFY(light.blue() > light.red() && light.blue() > light.green());
  QVERIFY(dark.blue() > dark.red() && dark.blue() > dark.green());
  QVERIFY(dark.lightnessF() > light.lightnessF());
}

void TestRender::theSlabTintsItsLayer() {
  // a flat 6x6x1 plate seen from the front: the slab of its only layer
  // covers it, and with the slab off the pixels differ
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  f.app->document()->editStructure(-1, [](puzzle_c & p) {
    p.addShape(6, 6, 2);
    for (unsigned x = 0; x < 6; x++)
      for (unsigned y = 0; y < 6; y++)
        p.getShape(0)->setState(x, y, 0, voxel_c::VX_FILLED);
    return true;
  });
  f.app->shapes()->refresh();
  f.app->shapes()->select(0);
  ViewportController * v = f.app->viewport();
  f.app->editor()->setLayer(1);   // the empty upper layer: the slab sits in front of the plate
  v->camera().setOrientation(btui::Camera::lookFrom({ 0, 0, 1 }, 0));
  const QImage with = t.render(v->frame(1));
  v->setDisplayLayerSlab(false);
  const QImage without = t.render(v->frame(1));
  saveForInspection(with, "slab-on");
  const QColor a = with.pixelColor(160, 120), b = without.pixelColor(160, 120);
  QVERIFY(a != b);
  // a tint, not a repaint: the plate's hue (blue) still dominates under it.
  // (The earlier check that the blue channel rose sampled a voxel grid line,
  // which the flat style no longer draws across a flat face.)
  QVERIFY(a.blue() > a.red() && a.blue() > a.green());
}

void TestRender::dimmingLeavesTheActiveLayerAsItIs() {
  // With only the active layer holding voxels, Dim other layers dims
  // nothing: the picture is the one without it, though it is drawn back to
  // front -- the Classic variable voxels' markers whole (a face's triangles
  // sorted as one), the slab's edges in front of them without a halo (only
  // a line's solid core writing depth)
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  for (const char * style : { "legacy", "flat" }) {
    AppFixture f;
    f.app->settings()->setVoxelStyle(QString::fromLatin1(style));
    f.app->document()->editStructure(-1, [](puzzle_c & p) {
      // inside the grid, off its edges: the bounds' and the slab's edges
      // pass in front of the voxels without lying on theirs
      p.addShape(5, 5, 2);
      for (unsigned i = 1; i < 4; i++)
        p.getShape(0)->setState(i, i, 0, voxel_c::VX_VARIABLE);
      p.getShape(0)->setState(1, 3, 0, voxel_c::VX_FILLED);
      return true;
    });
    f.app->shapes()->refresh();
    f.app->shapes()->select(0);
    ViewportController * v = f.app->viewport();
    f.app->editor()->setLayer(0);
    v->camera().setOrientation(btui::Camera::lookFrom({ 0.8f, -0.5f, 1.0f }, 0));
    const QImage plain = t.render(v->frame(1));
    v->setDisplayDimOtherLayers(true);
    const QImage dimmed = t.render(v->frame(1));
    saveForInspection(plain, qPrintable(QStringLiteral("dim-none-%1").arg(QLatin1String(style))));
    saveForInspection(dimmed, qPrintable(QStringLiteral("dim-active-%1").arg(QLatin1String(style))));
    // inside the voxels (blue faces, the variable ones' light see-through
    // blue, dark markers; lines over them blue too): the same picture. A
    // lost marker half is navy against blue, a halo the light canvas, a
    // variable voxel seen through another a darker blue; a line's
    // anti-aliased edge may differ a little.
    // (Lines elsewhere differ by design: in this mode the slab's tint is
    // drawn over them.)
    int voxel = 0, differing = 0;
    for (int y = 0; y < plain.height(); y++)
      for (int x = 0; x < plain.width(); x++) {
        const QColor p = plain.pixelColor(x, y);
        if (p.blue() < p.red() + 40 || p.lightness() > 235)
          continue;
        voxel++;
        differing += !near(p, dimmed.pixelColor(x, y), 60);
      }
    QVERIFY2(voxel > 2000, style);
    QVERIFY2(differing < 20, qPrintable(QStringLiteral("%1: %2 of %3 voxel pixels differ")
                                            .arg(QLatin1String(style)).arg(differing).arg(voxel)));
  }
}

void TestRender::dimmingFadesTheOtherLayersInEveryStyle() {
  // AC-C06-05 / AC-C11-08: a 6x6x2 block seen from +Z shows its layer 1;
  // dimming around layer 0 fades it, around layer 1 leaves it as it is
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  for (const char * style : { "flat", "legacy", "stl" }) {
    AppFixture f;
    f.app->settings()->setVoxelStyle(QString::fromLatin1(style));
    f.app->document()->editStructure(-1, [](puzzle_c & p) {
      p.addShape(6, 6, 2);
      p.getShape(0)->setAll(voxel_c::VX_FILLED);
      return true;
    });
    f.app->shapes()->refresh();
    f.app->shapes()->select(0);
    ViewportController * v = f.app->viewport();
    v->setDisplayLayerSlab(false);
    v->camera().setOrientation(btui::Camera::lookFrom({ 0, 0, 1 }, 0));
    const QImage plain = t.render(v->frame(1));
    v->setDisplayDimOtherLayers(true);
    f.app->editor()->setLayer(1);
    const QImage own = t.render(v->frame(1));
    f.app->editor()->setLayer(0);
    const QImage other = t.render(v->frame(1));
    saveForInspection(other, qPrintable(QStringLiteral("dim-%1").arg(QLatin1String(style))));
    // a cell's middle, off its outline: a dimmed voxel is drawn see-through
    // (C06: at 28 %) over what is behind it -- the canvas, or in the classic
    // style the active layer's far faces; its own layer is drawn as it is.
    // The picture stays opaque: the window shows no alpha.
    const QPoint c(147, 107);
    QVERIFY2(near(own.pixelColor(c), plain.pixelColor(c), 3), style);
    QCOMPARE(other.pixelColor(c).alpha(), 255);
    QVERIFY2(!near(other.pixelColor(c), plain.pixelColor(c), 30),
             qPrintable(QStringLiteral("%1: %2 -> %3").arg(QLatin1String(style), plain.pixelColor(c).name(),
                                                           other.pixelColor(c).name())));
  }
}

void TestRender::everyGridTypeRenders() {
  // T-C14 / AC-C18-05 for the Entities view: one example of each grid type
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(240, 180)));
  const char * files[] = {
    "examples/PelikanBurr.xmpuzzle", "examples/Bermuda.xmpuzzle", "examples/BallRoom.xmpuzzle",
    "examples/12PieceSeparation.xmpuzzle", "examples/FourPieceTetrahedron.xmpuzzle",
  };
  for (const char * file : files) {
    AppFixture f;
    f.app->viewport()->setViewportSize(240, 180);
    QVERIFY2(f.load(file), file);
    SceneFrame fr = f.app->viewport()->frame(1);
    QVERIFY2(fr.mesh && !fr.mesh->empty(), file);
    QImage img = t.render(fr);
    // some pixel of the picture is not canvas
    const QColor canvas = fr.clear;
    int drawn = 0;
    for (int y = 0; y < img.height(); y += 4)
      for (int x = 0; x < img.width(); x += 4)
        if (!near(img.pixelColor(x, y), canvas, 12))
          drawn++;
    QVERIFY2(drawn > 50, file);
    saveForInspection(img, QFileInfo(QString::fromLatin1(file)).baseName().toLatin1().constData());
  }
}

void TestRender::orthographicDiffersFromPerspective() {
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  const QImage persp = t.render(f.app->viewport()->frame(1));
  f.app->viewport()->setProjection(QStringLiteral("orthographic"));
  const QImage ortho = t.render(f.app->viewport()->frame(1));
  saveForInspection(ortho, "pelikan-ortho");
  QVERIFY(persp != ortho);
}

void TestRender::theSolversWireframeLooksTheSameShownThroughOrNot() {
  // AC-C21-02: nothing hides a wireframe, Show through solid pieces on or off
  // draws it alike; a solid in front hides it only with the option off
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  f.app->layout()->setWorkspace(LayoutController::Solver);
  SolverController * s = f.app->solver();
  s->selectProblem(0);
  s->selectRow(0);
  QCOMPARE(s->pieces()->count(), 7);
  for (int i = 0; i < 7; i++)
    s->cyclePiece(i);
  s->setXray(true);
  const QImage over = t.render(f.app->viewport()->frame(1));
  s->setXray(false);
  const QImage depth = t.render(f.app->viewport()->frame(1));
  saveForInspection(over, "solver-wireframes");
  // drawn at all: dark dashes on the canvas
  const QColor canvas = over.pixelColor(2, 2);
  int drawn = 0;
  for (int y = 0; y < over.height(); y += 2)
    for (int x = 0; x < over.width(); x += 2)
      if (over.pixelColor(x, y) != canvas)
        drawn++;
  QVERIFY(drawn > 100);
  QCOMPARE(over, depth);

  // one piece solid: it hides some lines with the option off, not with it on
  s->cyclePiece(0);
  s->cyclePiece(0);                       // wireframe -> hidden -> solid
  s->setXray(true);
  const QImage mixedOver = t.render(f.app->viewport()->frame(1));
  s->setXray(false);
  const QImage mixedDepth = t.render(f.app->viewport()->frame(1));
  QVERIFY(mixedOver != mixedDepth);
}

void TestRender::theStlPreviewDrawsTheMeshAndItsInsides() {
  OffscreenTarget t;
  GPU_OR_SKIP(t.create(QSize(320, 240)));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  Theme::instance()->setMode(QStringLiteral("light"));
  StlExportController * stl = f.app->stl();
  stl->setViewportSize(320, 240);
  stl->begin();
  stl->setShape(2);     // a solid piece: the centre of the view is covered

  const QImage solid = t.render(stl->frame(1));
  QVERIFY(!solid.isNull());
  saveForInspection(solid, "stl-preview");
  const QColor canvas = Theme::instance()->canvas();
  QVERIFY(near(solid.pixelColor(2, 2), canvas));
  const QColor mid = solid.pixelColor(160, 120);
  QVERIFY(!near(mid, canvas, 20));
  // one grey: no piece colour
  QVERIFY(std::abs(mid.red() - mid.blue()) < 12);

  stl->setInsides(true);
  const QImage xray = t.render(stl->frame(1));
  saveForInspection(xray, "stl-preview-insides");
  const QColor see = xray.pixelColor(160, 120);
  // see-through: between the solid grey and the canvas
  QVERIFY(!near(see, canvas, 4));
  QVERIFY(see.lightness() > mid.lightness() + 10);
  stl->end();
}

// ---------------------------------------------------------------------------

namespace {

  /* Qt Quick without a window: a QQuickRenderControl drawing into a texture
   * of the offscreen renderer's QRhi, read back after every frame. The
   * window's own colour is magenta, so wherever an item fails to draw, it
   * shows. */
  struct QuickTarget {
    OffscreenRenderer renderer{ OffscreenRenderer::Backend::Software };
    QQuickRenderControl control;
    std::unique_ptr<QQuickWindow> window;
    std::unique_ptr<QRhiTexture> tex;
    std::unique_ptr<QRhiRenderBuffer> depth;
    std::unique_ptr<QRhiRenderPassDescriptor> rp;
    std::unique_ptr<QRhiTextureRenderTarget> rt;

    ~QuickTarget() {
      // the item's resources go with the window, before the device
      window.reset();
      rt.reset();
      rp.reset();
      depth.reset();
      tex.reset();
    }

    bool create(QSize size) {
      QRhi * rhi = renderer.rhi();
      if (!rhi)
        return false;
      // Qt Quick's RHI renderer (main() chose it) for the device's API
      switch (rhi->backend()) {
        case QRhi::D3D11: QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11); break;
        case QRhi::Vulkan: QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan); break;
        case QRhi::Metal: QQuickWindow::setGraphicsApi(QSGRendererInterface::Metal); break;
        case QRhi::OpenGLES2: QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL); break;
        default: return false;
      }
      window = std::make_unique<QQuickWindow>(&control);
#if BTQT_VULKAN
      if (QVulkanInstance * vk = renderer.vulkanInstance())
        window->setVulkanInstance(vk);
#endif
      window->setGraphicsDevice(QQuickGraphicsDevice::fromRhi(rhi));
      if (!control.initialize())
        return false;
      tex.reset(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
      depth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
      if (!tex->create() || !depth->create())
        return false;
      QRhiTextureRenderTargetDescription desc{ QRhiColorAttachment(tex.get()) };
      desc.setDepthStencilBuffer(depth.get());
      rt.reset(rhi->newTextureRenderTarget(desc));
      rp.reset(rt->newCompatibleRenderPassDescriptor());
      rt->setRenderPassDescriptor(rp.get());
      if (!rt->create())
        return false;
      window->setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(rt.get()));
      window->setGeometry(0, 0, size.width(), size.height());
      window->contentItem()->setSize(size);
      window->setColor(Qt::magenta);
      return true;
    }

    QImage frame(void) {
      QRhi * rhi = renderer.rhi();
      control.polishItems();
      control.beginFrame();
      control.sync();
      control.render();
      QRhiReadbackResult rb;
      QRhiResourceUpdateBatch * u = rhi->nextResourceUpdateBatch();
      u->readBackTexture({ tex.get() }, &rb);
      control.commandBuffer()->resourceUpdate(u);
      control.endFrame();     // an offscreen frame: waits for the readback
      QImage img(reinterpret_cast<const uchar *>(rb.data.constData()), rb.pixelSize.width(), rb.pixelSize.height(),
                 QImage::Format_RGBA8888_Premultiplied);
      if (rhi->isYUpInFramebuffer())
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        img = img.flipped(Qt::Vertical);
#else
        img = img.mirrored(false, true);  // flipped() arrived in 6.9; 6.8 is the floor
#endif
      return img.copy();
    }
  };

  bool isMagenta(QColor c) {
    return c.red() > 230 && c.green() < 25 && c.blue() > 230;
  }
}

void TestViewportItem::redrawsAtTheFinalSizeAfterTheCardGrows() {
  // AC-C11-07: when a side card collapses, the centre card grows over the
  // 200 ms transition; afterwards the 3D view must show a fresh frame at
  // its final size -- not the old frame stretched, nor the window behind it
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  Theme::instance()->setMode(QStringLiteral("light"));
  ViewportController * v = f.app->viewport();
  QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 3000);

  const QSize full(720, 300);
  QuickTarget t;
  GPU_OR_SKIP(t.create(full));

  auto * view = new VoxelViewport(t.window->contentItem());
  view->setController(v);
  view->setSize(QSizeF(400, 300));
  const QImage before = t.frame();
  QCOMPARE(view->effectiveColorBufferSize(), QSize(400, 300));
  QVERIFY(isMagenta(before.pixelColor(600, 150)));          // the window, right of the view
  QVERIFY(near(before.pixelColor(4, 4), Theme::instance()->canvas()));

  // the width as the animation steps it, one frame each
  for (int w : { 430, 500, 590, 670, 710, 720 }) {
    view->setWidth(w);
    t.frame();
  }
  const QImage after = t.frame();
  saveForInspection(after, "viewport-after-grow");
  QCOMPARE(view->effectiveColorBufferSize(), full);
  QCOMPARE(v->viewportSize(), QSizeF(full));

  // nothing of the window shows through: the view covers its new size
  int holes = 0;
  for (int y = 0; y < after.height(); y += 3)
    for (int x = 0; x < after.width(); x += 3)
      if (isMagenta(after.pixelColor(x, y)))
        holes++;
  QCOMPARE(holes, 0);

  // and the frame is the one a view made at that size draws
  delete view;
  auto * fresh = new VoxelViewport(t.window->contentItem());
  fresh->setController(v);
  fresh->setSize(QSizeF(full));
  const QImage reference = t.frame();
  saveForInspection(reference, "viewport-fresh");
  int differing = 0;
  for (int y = 0; y < after.height(); y++)
    for (int x = 0; x < after.width(); x++)
      if (!near(after.pixelColor(x, y), reference.pixelColor(x, y), 8))
        differing++;
  QVERIFY2(differing <= after.width() * after.height() / 1000,
           qPrintable(QStringLiteral("%1 pixels differ from a fresh render").arg(differing)));
  // the shape really is there, centred in the wider view
  QVERIFY(!near(after.pixelColor(360, 150), Theme::instance()->canvas(), 20));
}

void TestViewportItem::dimmingShowsInTheViewInEveryStyle() {
  // AC-C06-05 / AC-C11-08 as the window shows it: voxels outside the active
  // layer fade toward the canvas, in every voxel style
  for (const char * style : { "flat", "legacy", "stl" }) {
    AppFixture f;
    f.app->settings()->setVoxelStyle(QString::fromLatin1(style));
    QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
    Theme::instance()->setMode(QStringLiteral("light"));
    ViewportController * v = f.app->viewport();
    QTRY_VERIFY_WITH_TIMEOUT(!v->animating(), 3000);
    QuickTarget t;
    GPU_OR_SKIP(t.create(QSize(320, 240)));
    auto * view = new VoxelViewport(t.window->contentItem());
    view->setController(v);
    view->setSize(QSizeF(320, 240));
    // the front of the shell, low left: layer 0 is at the back
    const QPoint at(95, 165);
    const QColor plain = t.frame().pixelColor(at);
    v->setDisplayDimOtherLayers(true);
    const QImage dimmed = t.frame();
    saveForInspection(dimmed, qPrintable(QStringLiteral("item-dim-%1").arg(QLatin1String(style))));
    const QColor c = dimmed.pixelColor(at);
    // see-through, never the window behind the view
    QVERIFY2(!isMagenta(c) && c.alpha() == 255, style);
    QVERIFY2(!near(c, plain, 30), qPrintable(QStringLiteral("%1: %2 -> %3")
                                                    .arg(QLatin1String(style), plain.name(), c.name())));
  }
}

void TestViewportItem::theCardShowsItsCanvas() {
  // The real ViewportCard, drawn by Qt Quick: the shape shows in the middle
  // of the card. (Its canvas sits at z -1, after the toolbar in Tab order --
  // behind the card's own fill, had the card one.) The QML tests have no 3D
  // device and the render tests draw the scene alone: neither sees this.
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  Theme::instance()->setMode(QStringLiteral("light"));
  f.app->settings()->setShapeColours(QStringLiteral("legacy"));
  QTRY_VERIFY_WITH_TIMEOUT(!f.app->viewport()->animating(), 3000);
  QuickTarget t;
  GPU_OR_SKIP(t.create(QSize(480, 360)));
  QQmlEngine engine;
  engine.addImageProvider(QStringLiteral("icon"), new IconProvider);
  engine.addImageProvider(QStringLiteral("editglyph"), new EditGlyphProvider);
  QQmlComponent c(&engine);
  c.setData("import BurrTools.Ui\nViewportCard { width: 480; height: 360 }", QUrl());
  std::unique_ptr<QObject> o(c.create());
  QVERIFY2(o, qPrintable(c.errorString()));
  auto * card = qobject_cast<QQuickItem *>(o.get());
  card->setParentItem(t.window->contentItem());
  t.frame();
  QTRY_VERIFY_WITH_TIMEOUT(!f.app->viewport()->animating(), 3000);
  const QImage img = t.frame();
  saveForInspection(img, "item-card");
  // the shape's blue (S1) fills the middle; never the canvas or the window behind
  const QColor mid = img.pixelColor(240, 200);
  QVERIFY2(mid.blue() > mid.red() + 80 && mid.blue() > mid.green() + 80, qPrintable(mid.name()));
}

namespace {
  /* a scene that counts the hovers it is asked to pick */
  struct CountingScene : SceneController {
    using SceneController::SceneController;
    int hovers = 0;
    float lastX = -1;
    Qt::KeyboardModifiers lastMods;
    void pointerHover(float x, float, Qt::KeyboardModifiers m) override {
      hovers++;
      lastX = x;
      lastMods = m;
    }
  };
}

void TestViewportItem::hoverPicksAtMostOnceAFrame() {
  // the Qt Quick guide, section 7: the hover pick throttled to the frame
  // -- ten pointer moves between two frames, one pick, at the last point
  AppFixture f;
  QuickTarget t;
  GPU_OR_SKIP(t.create(QSize(200, 150)));
  CountingScene scene(f.app->settings());
  auto * view = new VoxelViewport(t.window->contentItem());
  view->setController(&scene);
  view->setSize(QSizeF(200, 150));
  t.frame();
  QHoverEvent enter(QEvent::HoverEnter, QPointF(10, 10), QPointF(10, 10), QPointF(10, 10));
  QCoreApplication::sendEvent(view, &enter);
  for (int i = 1; i <= 10; i++) {
    QHoverEvent move(QEvent::HoverMove, QPointF(10 + i, 10), QPointF(10 + i, 10), QPointF(9 + i, 10));
    QCoreApplication::sendEvent(view, &move);
  }
  QCOMPARE(scene.hovers, 0);                         // none yet: the frame picks
  t.frame();
  QCOMPARE(scene.hovers, 1);
  QCOMPARE(scene.lastX, 20.0f);
  t.frame();
  QCOMPARE(scene.hovers, 1);                         // nothing new, no pick
  view->setController(nullptr);
}

void TestViewportItem::theFramesRepeatedHoverAsksTheKeyboard() {
  // Qt Quick repeats the hover at a still pointer after a frame that changed
  // items, with QGuiApplication::keyboardModifiers(); on Windows that still
  // holds a modifier the user just let go of, and the repeat put the quick
  // tool back on: the Edit button stayed lit until the pointer moved. A
  // hover where the last one was picks with the keyboard's state.
  if (QGuiApplication::queryKeyboardModifiers() != Qt::NoModifier)
    QSKIP("a modifier is held on this keyboard");
  AppFixture f;
  QuickTarget t;
  GPU_OR_SKIP(t.create(QSize(200, 150)));
  CountingScene scene(f.app->settings());
  auto * view = new VoxelViewport(t.window->contentItem());
  view->setController(&scene);
  view->setSize(QSizeF(200, 150));
  t.frame();
  const QPointF p(40, 40);
  QHoverEvent enter(QEvent::HoverEnter, p, p, p);
  QCoreApplication::sendEvent(view, &enter);
  QHoverEvent held(QEvent::HoverMove, p + QPointF(1, 0), p + QPointF(1, 0), p, Qt::ShiftModifier);
  QCoreApplication::sendEvent(view, &held);          // a move: the event's keys
  t.frame();
  QCOMPARE(scene.lastMods, Qt::KeyboardModifiers(Qt::ShiftModifier));
  QHoverEvent repeat(QEvent::HoverMove, p + QPointF(1, 0), p + QPointF(1, 0), p + QPointF(1, 0), Qt::ShiftModifier);
  QCoreApplication::sendEvent(view, &repeat);        // the frame's repeat, Shift let go
  t.frame();
  QCOMPARE(scene.lastMods, Qt::KeyboardModifiers(Qt::NoModifier));
  view->setController(nullptr);
}

void TestViewportItem::drawsWithTheBestMultisamplingTheDeviceHas() {
  // smooth voxel edges: as many samples as Settings ▸ Anti-aliasing asks
  // for (4x by default), as far as the device goes, else fewer or none
  QCOMPARE(VoxelViewport::bestSampleCount({ 1, 2, 4, 8, 16 }), 8);
  QCOMPARE(VoxelViewport::bestSampleCount({ 1, 4 }), 4);
  QCOMPARE(VoxelViewport::bestSampleCount({ 1, 2 }), 2);
  QCOMPARE(VoxelViewport::bestSampleCount({ 1 }), 1);
  QCOMPARE(VoxelViewport::bestSampleCount({}), 1);
  QCOMPARE(VoxelViewport::bestSampleCount({ 1, 2, 4, 8 }, 4), 4);
  QCOMPARE(VoxelViewport::bestSampleCount({ 1, 2, 8 }, 4), 2);
  QCOMPARE(VoxelViewport::bestSampleCount({ 1, 2, 4, 8 }, 1), 1);

  AppFixture f;
  QuickTarget t;
  GPU_OR_SKIP(t.create(QSize(200, 150)));
  auto * view = new VoxelViewport(t.window->contentItem());
  view->setController(f.app->viewport());
  view->setSize(QSizeF(200, 150));
  const QList<int> supported = t.renderer.rhi()->supportedSampleCounts();
  QTRY_COMPARE(view->msaaSamples(), VoxelViewport::bestSampleCount(supported, 4));
  QCOMPARE(view->sampleCount(), 1);          // the item's texture: the scene multisamples itself
  QVERIFY(!t.frame().isNull());
  QCOMPARE(view->effectiveColorBufferSize(), QSize(200, 150));

  // the setting changes it, and the next frame draws with it
  f.app->settings()->setAntialiasing(QStringLiteral("8x"));
  QCOMPARE(view->msaaSamples(), VoxelViewport::bestSampleCount(supported, 8));
  QVERIFY(!t.frame().isNull());
  f.app->settings()->setAntialiasing(QStringLiteral("off"));
  QCOMPARE(view->msaaSamples(), 1);
  QVERIFY(!t.frame().isNull());
}

// ---------------------------------------------------------------------------

namespace {

  /* everything said through Qt's message handler while alive -- a cache
   * that is missing, broken or someone else's must pass without a word */
  struct MessageLog {
    static QStringList & lines(void) { static QStringList l; return l; }
    QtMessageHandler previous;
    MessageLog() {
      lines().clear();
      previous = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext &, const QString & m) {
        if (t != QtDebugMsg && t != QtInfoMsg)
          lines().append(m);
      });
    }
    ~MessageLog() { qInstallMessageHandler(previous); }
  };

  /* one frame of the 3D view's renderer through an offscreen renderer
   * keeping its pipeline cache in `file` */
  struct CachedRender {
    OffscreenRenderer renderer{ OffscreenRenderer::Backend::Software };
    explicit CachedRender(const QString & file) { renderer.setPipelineCacheFile(file); }
    bool draw(const SceneFrame & f) { return !renderer.render(f, QSize(96, 72)).isNull(); }
  };

  /* A Qt Quick window that Qt gives a QRhi of its own (as the main window
   * gets), drawn through a QQuickRenderControl, with the pipeline cache
   * configured as main() configures the main window's. */
  struct CachedWindow {
    std::unique_ptr<QQuickRenderControl> control = std::make_unique<QQuickRenderControl>();
    std::unique_ptr<QQuickWindow> window;
#if BTQT_VULKAN
    QVulkanInstance vulkan;
#endif
    std::unique_ptr<QRhiTexture> tex;
    std::unique_ptr<QRhiRenderBuffer> depth;
    std::unique_ptr<QRhiRenderPassDescriptor> rp;
    std::unique_ptr<QRhiTextureRenderTarget> rt;

    bool create(const QString & file) {
      // the graphics API the render tests use (OffscreenRenderer's choice)
      QSGRendererInterface::GraphicsApi api = QSGRendererInterface::Direct3D11;
      {
        OffscreenRenderer probe(OffscreenRenderer::Backend::Software);
        if (!probe.isValid())
          return false;
        switch (probe.rhi()->backend()) {
          case QRhi::D3D11: api = QSGRendererInterface::Direct3D11; break;
          case QRhi::Vulkan: api = QSGRendererInterface::Vulkan; break;
          case QRhi::Metal: api = QSGRendererInterface::Metal; break;
          case QRhi::OpenGLES2: api = QSGRendererInterface::OpenGL; break;
          default: return false;
        }
      }
      QQuickWindow::setGraphicsApi(api);
      window = std::make_unique<QQuickWindow>(control.get());
#if BTQT_VULKAN
      if (api == QSGRendererInterface::Vulkan) {
        vulkan.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        if (!vulkan.create())
          return false;
        window->setVulkanInstance(&vulkan);
      }
#endif
      QQuickGraphicsConfiguration config;
      config.setPreferSoftwareDevice(true);         // WARP on Windows, as the render tests
      config.setAutomaticPipelineCache(false);
      window->setGraphicsConfiguration(config);
      PipelineCache::configureWindow(window.get(), file);
      if (!control->initialize())
        return false;
      QRhi * rhi = control->rhi();
      const QSize size(96, 72);
      tex.reset(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
      depth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
      if (!tex->create() || !depth->create())
        return false;
      QRhiTextureRenderTargetDescription desc{ QRhiColorAttachment(tex.get()) };
      desc.setDepthStencilBuffer(depth.get());
      rt.reset(rhi->newTextureRenderTarget(desc));
      rp.reset(rt->newCompatibleRenderPassDescriptor());
      rt->setRenderPassDescriptor(rp.get());
      if (!rt->create())
        return false;
      window->setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(rt.get()));
      window->setGeometry(0, 0, size.width(), size.height());
      window->contentItem()->setSize(size);
      return true;
    }

    void frame(void) {
      control->polishItems();
      control->beginFrame();
      control->sync();
      control->render();
      control->endFrame();
    }

    /* Qt Quick writes the cache when the device goes, which needs the
     * window still there to read its configuration */
    ~CachedWindow() {
      rt.reset();
      rp.reset();
      depth.reset();
      tex.reset();
      control.reset();
      window.reset();
    }
  };
}

void TestPipelineCache::theFilesLiveBesideTheSettings() {
  const QString dir = QStringLiteral("C:/somewhere/BurrTools");
  QCOMPARE(PipelineCache::windowFile(dir + QStringLiteral("/.burrtools-qt.rc")), dir + QStringLiteral("/.burrtools-qt.pipelines"));
  QCOMPARE(PipelineCache::offscreenFile(dir + QStringLiteral("/.burrtools-qt.rc")),
           dir + QStringLiteral("/.burrtools-qt.offscreen.pipelines"));
  // a scratch settings file (BURRTOOLS_QT_SETTINGS) takes its caches along,
  // also before it exists (none of these paths do, nor need the user's)
  QCOMPARE(PipelineCache::windowFile(QStringLiteral("/tmp/run/s.rc")), QStringLiteral("/tmp/run/s.pipelines"));
  QVERIFY(PipelineCache::windowFile(QString()).isEmpty());

  // the user's own settings: the cache folder, not the settings folder
  // (Documents on Windows, which often syncs)
  const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
  const QString user = SettingsController::defaultFile();
  QCOMPARE(QFileInfo(PipelineCache::windowFile(user)).absolutePath(), QFileInfo(cache + QStringLiteral("/x")).absolutePath());
  QVERIFY(PipelineCache::offscreenFile(user) != PipelineCache::windowFile(user));
  QVERIFY(QFileInfo(PipelineCache::offscreenFile(user)).absolutePath() != QFileInfo(user).absolutePath());

  // the App's settings decide: the tests' App is on a scratch file, never the user's
  AppFixture f;
  QCOMPARE(QFileInfo(PipelineCache::windowFile(f.app->settings()->file())).absolutePath(),
           QFileInfo(f.dir.filePath(QStringLiteral("s.rc"))).absolutePath());
}

void TestPipelineCache::aWindowLoadsOnlyACacheThatExists() {
  QTemporaryDir dir;
  const QString file = dir.filePath(QStringLiteral("w.pipelines"));
  QQuickWindow w;
  PipelineCache::configureWindow(&w, file);
  QCOMPARE(w.graphicsConfiguration().pipelineCacheSaveFile(), file);
  QVERIFY(w.graphicsConfiguration().pipelineCacheLoadFile().isEmpty());     // nothing to load yet
  QVERIFY(PipelineCache::write(file, QByteArray("x")));
  PipelineCache::configureWindow(&w, file);
  QCOMPARE(w.graphicsConfiguration().pipelineCacheLoadFile(), file);
}

void TestPipelineCache::theOffscreenRendererKeepsItsCache() {
  QTemporaryDir dir;
  const QString file = dir.filePath(QStringLiteral("o.pipelines"));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  const SceneFrame frame = f.app->viewport()->frame(1);
  {
    CachedRender first(file);
    GPU_OR_SKIP(first.renderer.isValid());
    if (!first.renderer.rhi()->isFeatureSupported(QRhi::PipelineCacheDataLoadSave))
      QSKIP("this graphics backend keeps no pipeline cache");
    QVERIFY(!first.renderer.pipelineCacheSeeded());             // no file yet
    QVERIFY(first.draw(frame));
    // a device may claim the feature and still hand back nothing (Metal on
    // macOS CI's virtual GPU): then there is no cache to keep, nor a file
    if (first.renderer.rhi()->pipelineCacheData().isEmpty())
      QSKIP("this device hands back no pipeline cache data");
  }
  QVERIFY2(QFileInfo(file).size() > 0, "no cache written");

  // the second start begins with the first one's pipelines
  {
    CachedRender second(file);
    QVERIFY(second.renderer.pipelineCacheSeeded());
    QVERIFY(second.draw(frame));
  }

  // a broken, a cut-short or someone else's file: ignored without a word,
  // the picture drawn, and a good cache written in its place
  const QByteArray good = PipelineCache::read(file);
  QFile self(QCoreApplication::applicationFilePath());
  QVERIFY(self.open(QIODevice::ReadOnly));
  const QByteArray bad[] = { QByteArray("not a pipeline cache"), good.left(good.size() / 2), self.read(200000) };
  for (const QByteArray & b : bad) {
    QVERIFY(PipelineCache::write(file, b));
    MessageLog log;
    {
      CachedRender r(file);
      QVERIFY(!r.renderer.pipelineCacheSeeded());
      QVERIFY(r.draw(frame));
    }
    QVERIFY2(MessageLog::lines().isEmpty(), qPrintable(MessageLog::lines().join(QLatin1Char('\n'))));
    CachedRender again(file);
    QVERIFY(again.renderer.pipelineCacheSeeded());
  }

  // no file at all: the same as an empty cache
  QFile::remove(file);
  MessageLog log;
  CachedRender none(file);
  QVERIFY(!none.renderer.pipelineCacheSeeded());
  QVERIFY(none.draw(frame));
  QVERIFY(MessageLog::lines().isEmpty());
}

void TestPipelineCache::theWindowWritesItsCacheAndTheNextStartLoadsIt() {
  QTemporaryDir dir;
  const QString file = dir.filePath(QStringLiteral("w.pipelines"));
  AppFixture f;
  QVERIFY(f.load("examples/PelikanBurr.xmpuzzle"));
  {
    CachedWindow w;
    GPU_OR_SKIP(w.create(file));
    if (!w.control->rhi()->isFeatureSupported(QRhi::PipelineCacheDataLoadSave))
      QSKIP("this graphics backend keeps no pipeline cache");
    QVERIFY(w.control->rhi()->pipelineCacheData().isEmpty());   // a first start: nothing cached
    auto * view = new VoxelViewport(w.window->contentItem());
    view->setController(f.app->viewport());
    view->setSize(QSizeF(96, 72));
    w.frame();
    w.frame();
    if (w.control->rhi()->pipelineCacheData().isEmpty())     // as above
      QSKIP("this device hands back no pipeline cache data");
  }
  QVERIFY2(QFileInfo(file).size() > 0, "the window wrote no cache");

  // the next start: the device holds the pipelines before drawing anything
  MessageLog log;
  {
    CachedWindow w;
    QVERIFY(w.create(file));
    QVERIFY(!w.control->rhi()->pipelineCacheData().isEmpty());
  }
  // and a broken file is ignored as quietly
  QVERIFY(PipelineCache::write(file, QByteArray("garbage")));
  {
    CachedWindow w;
    QVERIFY(w.create(file));
    QVERIFY(w.control->rhi()->pipelineCacheData().isEmpty());
  }
  QVERIFY2(MessageLog::lines().isEmpty(), qPrintable(MessageLog::lines().join(QLatin1Char('\n'))));
}


// defined in the generated shaders_embed.cpp (shaders/embed_shaders.py)
QShader burrtoolsShader(const char * name);

/* Every shader in every form QRhi may ask for. Direct3D's is compiled DXBC
 * when the build found fxc (-Ddxbc, P2.7), so no start-up compiles it, and
 * HLSL source otherwise. */
void TestRender::theShadersCarryEveryGraphicsApi() {
  for (const char * name : { "mesh.vert.qsb", "mesh.frag.qsb", "line.vert.qsb", "line.frag.qsb",
                             "composite.vert.qsb", "composite.frag.qsb" }) {
    const QShader s = burrtoolsShader(name);
    QVERIFY2(s.isValid(), name);
    const QList<QShaderKey> keys = s.availableShaders();
    auto has = [&](QShader::Source src, QShaderVersion v) {
      for (const QShaderKey & k : keys)
        if (k.source() == src && k.sourceVersion() == v)
          return true;
      return false;
    };
    QVERIFY2(has(QShader::SpirvShader, QShaderVersion(100)), name);
    QVERIFY2(has(QShader::GlslShader, QShaderVersion(100, QShaderVersion::GlslEs)), name);
    QVERIFY2(has(QShader::GlslShader, QShaderVersion(120)), name);
    QVERIFY2(has(QShader::GlslShader, QShaderVersion(150)), name);
    QVERIFY2(has(QShader::MslShader, QShaderVersion(12)), name);
#ifdef BURRTOOLS_DXBC
    QVERIFY2(has(QShader::DxbcShader, QShaderVersion(50)), name);
    QVERIFY2(!has(QShader::HlslShader, QShaderVersion(50)), name);
#else
    QVERIFY2(has(QShader::HlslShader, QShaderVersion(50)), name);
#endif
  }
}

/* The two stages of a program declare their uniform block alike: GLSL wants
 * a block of one name to match across a program's stages, and Mesa's OpenGL
 * (the default on Linux) refuses to link it otherwise, while Vulkan and most
 * other drivers accept the mismatch (PR 213 review: line.frag lacked
 * line.vert's modelView). */
void TestRender::theShaderStagesShareTheirUniformBlock() {
  for (const char * program : { "mesh", "line" }) {
    const QShader vs = burrtoolsShader(qPrintable(QStringLiteral("%1.vert.qsb").arg(QLatin1String(program))));
    const QShader fs = burrtoolsShader(qPrintable(QStringLiteral("%1.frag.qsb").arg(QLatin1String(program))));
    QVERIFY2(vs.isValid() && fs.isValid(), program);
    const auto block = [](const QShader & s) {
      for (const QShaderDescription::UniformBlock & b : s.description().uniformBlocks())
        if (b.blockName == "Buf")
          return b;
      return QShaderDescription::UniformBlock();
    };
    const QShaderDescription::UniformBlock v = block(vs), f = block(fs);
    QVERIFY2(!v.members.isEmpty() && !f.members.isEmpty(), program);
    const auto layout = [](const QShaderDescription::UniformBlock & b) {
      QStringList out;
      for (const QShaderDescription::BlockVariable & m : b.members)
        out << QStringLiteral("%1:%2@%3+%4").arg(QString::fromLatin1(m.name)).arg(int(m.type)).arg(m.offset).arg(m.size);
      return out.join(QLatin1Char(' '));
    };
    QCOMPARE(layout(f), layout(v));
    QCOMPARE(f.size, v.size);
    QCOMPARE(f.binding, v.binding);
  }
}
