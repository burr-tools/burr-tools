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
#ifndef BTQT_DRAGCURSOR_H
#define BTQT_DRAGCURSOR_H

#include <QObject>
#include <QtQml/qqmlregistration.h>

/* The closed hand while something is dragged out of or along a list: shown
 * wherever the pointer goes, not only over the item it was taken from, as the
 * application's override cursor. It goes with its owner too -- an edit under
 * a drag can take the row away, and with it the release. */
class DragCursor : public QObject {
  Q_OBJECT
  QML_ELEMENT

  Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY shownChanged FINAL)

public:

  explicit DragCursor(QObject * parent = nullptr) : QObject(parent) {}
  ~DragCursor() override { setShown(false); }

  bool shown(void) const { return m_shown; }
  void setShown(bool shown);

signals:

  void shownChanged(void);

private:

  bool m_shown = false;
};

#endif
