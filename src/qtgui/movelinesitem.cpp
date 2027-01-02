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
#include "movelinesitem.h"

#include <QMatrix4x4>
#include <QQuickWindow>
#include <QSGNode>
#include <QSGRectangleNode>

#include <cmath>
#include <memory>

MoveLinesItem::MoveLinesItem(QQuickItem * parent) : QQuickItem(parent) {
  setFlag(ItemHasContents);
}

void MoveLinesItem::setLitLoop(int v) {
  if (v == m_litLoop)
    return;
  // most rows have neither the one lit before nor the one lit now
  bool here = false;
  for (qsizetype i = 0; i + 4 < m_loops.size(); i += 5)
    here = here || m_loops[i + 1] == v || m_loops[i + 1] == m_litLoop;
  m_litLoop = v;
  if (here)
    update();
  emit changed();
}

void MoveLinesItem::geometryChange(const QRectF & now, const QRectF & was) {
  QQuickItem::geometryChange(now, was);
  if (now.size() != was.size())
    update();
}

QList<MoveLinesItem::Bar> MoveLinesItem::bars(void) const {
  QList<Bar> out;
  const double h = height(), middle = std::round(h / 2);

  for (qsizetype i = 0; i + 4 < m_lines.size(); i += 5) {
    const double x = m_first + m_lines[i] * m_gap;
    const int above = m_lines[i + 1], below = m_lines[i + 2], elbowTo = m_lines[i + 3];
    if (x - 1 > m_seenTo || std::max(x, m_first + elbowTo * m_gap) + 1 < m_seenFrom)
      continue;
    const auto wide = [](int kind) { return kind == 2 ? 2.0 : 1.0; };
    const auto colour = [this](int kind) { return kind == 2 ? m_pathColor : m_color; };
    // most are trunks that only pass
    if (above > 0 && above == below && elbowTo < 0) {
      out.append({ QRectF(x - wide(above) / 2, 0, wide(above), h), colour(above) });
      continue;
    }
    if (above > 0)
      out.append({ QRectF(x - wide(above) / 2, 0, wide(above), middle + (elbowTo >= 0 ? wide(above) / 2 : 0)),
                   colour(above) });
    if (below > 0)
      out.append({ QRectF(x - wide(below) / 2, middle, wide(below), h - middle), colour(below) });
    if (elbowTo > m_lines[i]) {
      const int kind = m_lines[i + 4] != 0 ? 2 : 1;
      out.append({ QRectF(x, middle - wide(kind) / 2, (elbowTo - m_lines[i]) * m_gap, wide(kind)), colour(kind) });
    }
  }

  for (qsizetype i = 0; i + 4 < m_loops.size(); i += 5) {
    const double x = m_first + m_loops[i] * m_gap;
    const bool lit = m_loops[i + 1] == m_litLoop;
    const int arm = m_loops[i + 4];
    const double w = lit ? 2 : 1.5;
    QColor c = m_pathColor;
    if (!lit)
      c.setAlphaF(c.alphaF() * 0.4f);
    if (m_loops[i + 2] != 0)
      out.append({ QRectF(x - w / 2, 0, w, middle + w / 2), c });
    if (m_loops[i + 3] != 0)
      out.append({ QRectF(x - w / 2, middle - w / 2, w, h - middle + w / 2), c });
    if (arm > 0)      // from the loop's row, or into the state it returns to
      out.append({ QRectF(0, middle - w / 2, x + w / 2, w), c });
    if (arm == 2) {   // the arrowhead, pointing at the state
      out.append({ QRectF(0, middle, 6, w), c, -40 });
      out.append({ QRectF(0, middle - w, 6, w), c, 40 });
    }
  }
  return out;
}

QSGNode * MoveLinesItem::updatePaintNode(QSGNode * old, UpdatePaintNodeData *) {
  /* a transform node a bar with its rectangle below: the nodes of the row
   * shown here before are used again, and only an arrowhead turns */
  QSGNode * root = old ? old : new QSGNode;
  QSGNode * at = root->firstChild();
  for (const Bar & b : bars()) {
    QSGRectangleNode * rect = nullptr;
    QSGTransformNode * place = nullptr;
    if (at) {
      place = static_cast<QSGTransformNode *>(at);
      rect = static_cast<QSGRectangleNode *>(at->firstChild());
      at = at->nextSibling();
    } else {
      place = new QSGTransformNode;
      rect = window()->createRectangleNode();
      place->appendChildNode(rect);
      root->appendChildNode(place);
    }
    QMatrix4x4 m;
    if (b.turn != 0) {
      m.translate(float(b.rect.x()), float(b.rect.y() + b.rect.height() / 2));
      m.rotate(float(b.turn), 0, 0, 1);
      m.translate(float(-b.rect.x()), float(-b.rect.y() - b.rect.height() / 2));
    }
    if (place->matrix() != m)
      place->setMatrix(m);
    rect->setRect(b.rect);
    rect->setColor(b.color);
  }
  while (at) {
    std::unique_ptr<QSGNode> gone(at);
    at = at->nextSibling();
    root->removeChildNode(gone.get());
  }
  return root;
}
