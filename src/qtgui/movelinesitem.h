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
#ifndef BTQT_MOVELINESITEM_H
#define BTQT_MOVELINESITEM_H

#include <QColor>
#include <QList>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <limits>

/* A row's lines in the Movements tree, all of them in one item: the tree's,
 * from a state to its moves (`lines`), or the loops' arrows in their lanes
 * (`loops`); btui::MoveLine and MoveLoopLine flattened, five numbers each, as
 * the rows model has them. An item and three Rectangles a column came to 150
 * items a row in an open tree, and a frame of scrolling to 200 ms.
 *
 * Made of the scene graph's rectangles, which every renderer draws. */
class MoveLinesItem : public QQuickItem {
  Q_OBJECT
  QML_NAMED_ELEMENT(MoveLines)

  /* column, above, below (0 none, 1 plain, 2 on the path), the column its
   * elbow goes to (-1: none), whether the elbow is on the path */
  Q_PROPERTY(QList<int> lines READ lines WRITE setLines NOTIFY changed FINAL)
  /* lane, loop, up, down, arm (0 none, 1 from the loop, 2 into its state, with the arrowhead) */
  Q_PROPERTY(QList<int> loops READ loops WRITE setLoops NOTIFY changed FINAL)
  /* the first column's or lane's centre, and from one to the next */
  Q_PROPERTY(double first READ first WRITE setFirst NOTIFY changed FINAL)
  Q_PROPERTY(double gap READ gap WRITE setGap NOTIFY changed FINAL)
  /* what of the lines can be seen, from `seenFrom` to `seenTo` in the item: a deep
   * tree is several cards wide, and what is beside the card is not drawn */
  Q_PROPERTY(double seenFrom READ seenFrom WRITE setSeenFrom NOTIFY changed FINAL)
  Q_PROPERTY(double seenTo READ seenTo WRITE setSeenTo NOTIFY changed FINAL)
  Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed FINAL)
  Q_PROPERTY(QColor pathColor READ pathColor WRITE setPathColor NOTIFY changed FINAL)
  /* the loop drawn strong; the others are faint */
  Q_PROPERTY(int litLoop READ litLoop WRITE setLitLoop NOTIFY changed FINAL)

public:

  explicit MoveLinesItem(QQuickItem * parent = nullptr);

  QList<int> lines(void) const { return m_lines; }
  void setLines(const QList<int> & v) { set(m_lines, v); }
  QList<int> loops(void) const { return m_loops; }
  void setLoops(const QList<int> & v) { set(m_loops, v); }
  double first(void) const { return m_first; }
  void setFirst(double v) { set(m_first, v); }
  double gap(void) const { return m_gap; }
  void setGap(double v) { set(m_gap, v); }
  double seenFrom(void) const { return m_seenFrom; }
  void setSeenFrom(double v) { set(m_seenFrom, v); }
  double seenTo(void) const { return m_seenTo; }
  void setSeenTo(double v) { set(m_seenTo, v); }
  QColor color(void) const { return m_color; }
  void setColor(const QColor & v) { set(m_color, v); }
  QColor pathColor(void) const { return m_pathColor; }
  void setPathColor(const QColor & v) { set(m_pathColor, v); }
  int litLoop(void) const { return m_litLoop; }
  void setLitLoop(int v);

  /* one rectangle of the picture, turned by `turn` degrees around the middle
   * of its left edge (an arrowhead's); public for the tests */
  struct Bar {
    QRectF rect;
    QColor color;
    double turn = 0;
  };
  QList<Bar> bars(void) const;

signals:

  void changed(void);

protected:

  QSGNode * updatePaintNode(QSGNode * old, UpdatePaintNodeData *) override;
  void geometryChange(const QRectF & now, const QRectF & was) override;

private:

  template <class T> void set(T & member, const T & value) {
    if (member == value)
      return;
    member = value;
    update();
    emit changed();
  }

  QList<int> m_lines, m_loops;
  double m_first = 0, m_gap = 0;
  double m_seenFrom = 0, m_seenTo = std::numeric_limits<double>::infinity();
  QColor m_color, m_pathColor;
  int m_litLoop = -1;
};

#endif
