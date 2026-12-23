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
#ifndef BTQT_LAZYROWSMODEL_H
#define BTQT_LAZYROWSMODEL_H

#include <QAbstractListModel>
#include <QByteArrayList>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <vector>

/* A list of rows made when a view asks for them, for lists too long to make
 * whole (the Movements explorer's half a million rows, of which a view shows
 * thirty): the owner names the roles and a function that makes a row, and
 * after each change says which rows there are, by a unique key each. For
 * QML it is as RowsModel is.
 *
 * The rows at both ends whose keys stayed keep their delegates, and so does
 * the row with the key `anchor`: opening, shutting or filling one row of a
 * tree is one insertion or removal, and a change everywhere is one before
 * the anchor and one after it. What the rows kept hold is asked for again. */
class LazyRowsModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by a controller")

  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
  // changes with any row: a binding that calls value() reads this too, to follow it
  Q_PROPERTY(int revision READ revision NOTIFY revisionChanged FINAL)

public:

  /* the row's values, in the roles' order; the rows are those of the last
   * setKeys, or, while it runs, those it was called for */
  using Make = std::function<QVariantList(int row)>;

  LazyRowsModel(QByteArrayList roles, Make make, QObject * parent = nullptr);

  int rowCount(const QModelIndex & parent = QModelIndex()) const override;
  QVariant data(const QModelIndex & index, int role) const override;
  QHash<int, QByteArray> roleNames(void) const override;

  int count(void) const { return m_count; }
  int revision(void) const { return m_revision; }

  /* a cell by its role's name, invalid for no such cell */
  Q_INVOKABLE QVariant value(int row, const QString & role) const;

  void setKeys(std::vector<int> keys, int anchor = -1);

signals:

  void countChanged(void);
  void revisionChanged(void);

private:

  QVariant cell(int row, qsizetype column) const;
  // the rows [at, at + was) become `now` rows
  void resizeRun(int at, int was, int now);

  QByteArrayList m_roles;
  Make m_make;
  std::vector<int> m_keys;
  int m_count = 0;               // m_keys', but while setKeys tells the views
  int m_revision = 0;
  // the row made last: a delegate asks for each of its roles
  mutable int m_madeRow = -1;
  mutable QVariantList m_made;
};

#endif
