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
#include "scenecontroller.h"

#include "settingscontroller.h"
#include "theme.h"

#include "../uicore/dragball.h"

#include <cmath>

SceneController::SceneController(SettingsController * settings, QObject * parent) :
  QObject(parent), m_settings(settings)
{
  m_timer.setInterval(16);
  connect(&m_timer, &QTimer::timeout, this, &SceneController::onTimer);

  readSettings();
  connect(m_settings, &SettingsController::changed, this, [this] {
    readSettings();
    emit frameChanged();
  });
  if (Theme * t = Theme::instance())
    connect(t, &Theme::changed, this, &SceneController::frameChanged);
}

void SceneController::readSettings(void) {
  m_camera.setRotationMethod(m_settings->rotationMethodValue());
  m_camera.setProjection(btui::kProjections.parse(
      m_settings->stringValue(QStringLiteral("view.projection"), QString()).toStdString()));
  m_lighting = m_settings->lighting();
  m_voxelStyle = m_settings->voxelStyleValue();
  m_samples = m_settings->antialiasingSamples();
}

void SceneController::applyStyle(SceneFrame & f, btui::VoxelStyle style) {
  switch (style) {
    case btui::VoxelStyle::Flat:
    case btui::VoxelStyle::Stl:
      // the see-through variable voxels are one layer: its nearest surface
      // only, as the FLTK GUI composites them (scenemesh.h, VoxelStyle)
      f.translucentLayers = false;
      f.cullBackFaces = true;
      return;
    case btui::VoxelStyle::Legacy:
      f.translucentLayers = false;
      f.cullBackFaces = false;
      return;
  }
}

SceneFrame SceneController::baseFrame(float devicePixelRatio) const {
  SceneFrame f;
  const Theme * t = Theme::instance();
  f.clear = t ? t->canvas() : QColor(228, 232, 239);
  f.view = m_camera.viewMatrix();
  f.projection = m_camera.projectionMatrix();
  f.devicePixelRatio = devicePixelRatio;
  f.lighting = m_lighting;
  f.meshRevision = ~quint64(0) - 1;
  return f;
}

SceneFrame SceneController::frame(float devicePixelRatio) const {
  return baseFrame(devicePixelRatio);
}

// --- animation -------------------------------------------------------------

void SceneController::startTicking(void) {
  // reduced motion (the system's): a snap, a turn or the eased zoom ends at once
  if (const Theme * t = Theme::instance(); t && t->reducedMotion()) {
    m_camera.tick(1.0e6f);
    m_timer.stop();
    return;
  }
  if (!m_timer.isActive()) {
    m_clock.start();
    m_timer.start();
  }
}

void SceneController::onTimer(void) {
  const float dt = float(m_clock.restart());
  if (!tick(dt))
    m_timer.stop();
}

bool SceneController::tick(float dtMs) {
  const bool more = m_camera.tick(dtMs);
  emit frameChanged();
  return more;
}

void SceneController::home(void) {
  m_camera.home();
  startTicking();
  emit frameChanged();
}

void SceneController::followOrientation(btui::Quat q) {
  const btui::Quat o = m_camera.orientation();
  /* q and -q are one turn; the camera normalizes, so a copy may differ in the
   * last bits. Compared component by component, not by their dot product: a
   * dot product near 1 moves with the square of the angle, so any tolerance
   * that covers rounding there also swallows a slow drag's last steps. Here a
   * turn of more than about 4e-6 rad (0.0002°) always passes. */
  const float s = btui::quatDot(o, q) < 0 ? -1.0f : 1.0f;
  constexpr float kRounding = 1e-6f;
  if (std::abs(o.w - s * q.w) <= kRounding && std::abs(o.x - s * q.x) <= kRounding &&
      std::abs(o.y - s * q.y) <= kRounding && std::abs(o.z - s * q.z) <= kRounding)
    return;
  m_camera.cancelAnimation();
  m_camera.setOrientation(q);
  emit frameChanged();
}

void SceneController::fit(void) {
  m_camera.fit();
  startTicking();
  emit frameChanged();
}

// --- pointer ----------------------------------------------------------------

void SceneController::setViewportSize(float w, float h) {
  m_camera.setViewport(w, h);
  emit frameChanged();
}

void SceneController::pointerPress(Qt::MouseButton b, float x, float y, Qt::KeyboardModifiers mods) {
  if (m_gesture != Gesture::None)
    return;
  m_button = b;
  m_pressMods = mods;
  m_pressX = m_lastX = x;
  m_pressY = m_lastY = y;

  if (b == Qt::LeftButton)
    m_pendingKind = (m_pan != bool(mods & Qt::ShiftModifier)) ? Gesture::Pan : Gesture::Orbit;
  else if (b == Qt::MiddleButton)
    m_pendingKind = Gesture::Pan;
  else
    return;    // right button: reserved
  m_gesture = Gesture::Pending;
}

void SceneController::pointerMove(float x, float y) {
  if (m_gesture == Gesture::Pending) {
    if (std::hypot(x - m_pressX, y - m_pressY) <= kClickSlopDp)
      return;
    // past the slop: navigation starts from the press point, so nothing jumps
    if (m_pendingKind == Gesture::Orbit) {
      m_camera.beginRotate(m_pressX, m_pressY, ballAt(m_pressX, m_pressY));
      m_gesture = Gesture::Orbit;
    } else {
      m_camera.cancelAnimation();
      m_gesture = Gesture::Pan;
    }
    m_lastX = m_pressX;
    m_lastY = m_pressY;
    navigationStarted();
  }

  if (m_gesture == Gesture::Orbit) {
    m_camera.rotateTo(x, y);
  } else if (m_gesture == Gesture::Pan) {
    m_camera.panBy(x - m_lastX, y - m_lastY);
  } else {
    return;
  }
  m_lastX = x;
  m_lastY = y;
  emit frameChanged();
}

void SceneController::pointerRelease(Qt::MouseButton b, float x, float y) {
  if (b != m_button)
    return;
  if (m_gesture == Gesture::Pending && b == Qt::LeftButton)
    emit clicked(x, y, m_pressMods);
  if (m_gesture == Gesture::Orbit)
    m_camera.endRotate();
  m_gesture = Gesture::None;
  m_button = Qt::NoButton;
  emit frameChanged();
}

void SceneController::pointerCancel(void) {
  if (m_gesture == Gesture::None)
    return;
  if (m_gesture == Gesture::Orbit)
    m_camera.endRotate();
  m_gesture = Gesture::None;
  m_button = Qt::NoButton;
  emit frameChanged();
}

void SceneController::pointerHover(float, float, Qt::KeyboardModifiers) {}

void SceneController::pointerLeave(void) {}

void SceneController::orbitStep(float rightDeg, float upDeg) {
  m_camera.cancelAnimation();
  // about the view's up axis, then its right axis: the view's own frame
  const btui::Quat q = btui::Quat::axisAngle({ 1, 0, 0 }, btui::radians(-upDeg)) *
                       btui::Quat::axisAngle({ 0, 1, 0 }, btui::radians(rightDeg)) * m_camera.orientation();
  m_camera.setOrientation(q);
  emit frameChanged();
}

void SceneController::panStep(float dxDp, float dyDp) {
  m_camera.cancelAnimation();
  m_camera.panBy(dxDp, dyDp);
  emit frameChanged();
}

void SceneController::zoomStep(int notches) {
  wheel(notches * 120 * (m_settings->reverseScroll() ? -1 : 1));
  emit frameChanged();
}

void SceneController::turn(btui::ViewCube::Arrow a) {
  btui::ViewCube::Hit h;
  h.kind = btui::ViewCube::Kind::Arrow;
  h.arrow = a;
  cubeClick(h);
}

void SceneController::roll(int direction) {
  btui::ViewCube::Hit h;
  h.kind = btui::ViewCube::Kind::Roll;
  h.roll = direction;
  cubeClick(h);
}

void SceneController::viewFrom(btui::CubeDir face) {
  btui::ViewCube::Hit h;
  h.kind = btui::ViewCube::Kind::Region;
  h.dir = face;
  cubeClick(h);
}

void SceneController::wheel(int angleDeltaY) {
  // the spec's delta follows the browser: about 100 per notch, positive
  // toward the user (zoom out); Qt reports 120 per notch, positive away
  float delta = -float(angleDeltaY) * (100.0f / 120.0f);
  if (m_settings->reverseScroll())
    delta = -delta;
  m_camera.wheel(delta);
  startTicking();
}

// --- view cube --------------------------------------------------------------

void SceneController::setCubeHover(const btui::ViewCube::Hit & h) {
  if (h == m_cubeHover)
    return;
  m_cubeHover = h;
  emit frameChanged();
}

void SceneController::cubeClick(const btui::ViewCube::Hit & h) {
  if (h.kind == btui::ViewCube::Kind::Home) {
    home();
    return;
  }
  if (auto q = btui::ViewCube::target(h, m_camera.orientation())) {
    m_camera.animateTo(*q, false);
    startTicking();
    emit frameChanged();
  }
}

void SceneController::cubeDoubleClick(const btui::ViewCube::Hit & h) {
  // only a face centre has a double-click meaning (C13)
  if (h.kind != btui::ViewCube::Kind::Region || h.dir.count() != 1)
    return;
  m_camera.animateTo(btui::ViewCube::uprightTarget(h.dir, m_camera.orientation()), false);
  startTicking();
  emit frameChanged();
}

/* The cube is dragged in its own widget coordinates. Drag rolls the cube
 * itself; for Arc-ball the drag is scaled to the main view's size, so that it
 * sees a proportionate move. */
QPointF SceneController::cubePoint(float x, float y) const {
  if (m_camera.rotationMethod() == btui::Camera::RotationMethod::Drag)
    return { x, y };
  return { x * m_camera.viewportWidth() / btui::ViewCube::kWidth, y * m_camera.viewportHeight() / btui::ViewCube::kHeight };
}

void SceneController::cubeDragBegin(float x, float y) {
  m_cubeDragging = true;
  const QPointF p = cubePoint(x, y);
  m_camera.beginRotate(float(p.x()), float(p.y()), btui::kMinBallDp);
}

void SceneController::cubeDragMove(float x, float y) {
  if (!m_cubeDragging)
    return;
  const QPointF p = cubePoint(x, y);
  m_camera.rotateTo(float(p.x()), float(p.y()));
  emit frameChanged();
}

void SceneController::cubeDragEnd(void) {
  if (!m_cubeDragging)
    return;
  m_cubeDragging = false;
  m_camera.endRotate();
  if (auto q = btui::ViewCube::snapNearest(m_camera.orientation())) {
    m_camera.animateTo(*q, false);
    startTicking();
  }
  emit frameChanged();
}
