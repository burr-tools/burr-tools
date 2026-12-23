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
#include "lazyrowsmodel.h"

#include <algorithm>
#include <utility>

LazyRowsModel::LazyRowsModel(QByteArrayList roles, Make make, QObject * parent) :
  QAbstractListModel(parent), m_roles(std::move(roles)), m_make(std::move(make))
{}

int LazyRowsModel::rowCount(const QModelIndex & parent) const {
  return parent.isValid() ? 0 : m_count;
}

QVariant LazyRowsModel::cell(int row, qsizetype column) const {
  if (row < 0 || row >= m_count || column < 0 || column >= m_roles.size() || m_keys.empty())
    return {};
  // half told of a change, a view may ask for a row past the new ones
  row = std::min(row, int(m_keys.size()) - 1);
  if (row != m_madeRow) {
    m_made = m_make(row);
    m_madeRow = row;
  }
  return m_made.value(column);
}

QVariant LazyRowsModel::data(const QModelIndex & index, int role) const {
  return index.isValid() ? cell(index.row(), role - Qt::UserRole) : QVariant();
}

QHash<int, QByteArray> LazyRowsModel::roleNames(void) const {
  QHash<int, QByteArray> names;
  for (int i = 0; i < m_roles.size(); i++)
    names.insert(Qt::UserRole + i, m_roles[i]);
  return names;
}

QVariant LazyRowsModel::value(int row, const QString & role) const {
  return cell(row, m_roles.indexOf(role.toUtf8()));
}

void LazyRowsModel::resizeRun(int at, int was, int now) {
  if (now > was) {
    beginInsertRows(QModelIndex(), at + was, at + now - 1);
    m_count += now - was;
    endInsertRows();
  } else if (now < was) {
    beginRemoveRows(QModelIndex(), at + now, at + was - 1);
    m_count -= was - now;
    endRemoveRows();
  }
}

void LazyRowsModel::setKeys(std::vector<int> keys, int anchor) {
  const std::vector<int> old = std::exchange(m_keys, std::move(keys));
  m_madeRow = -1;
  m_made.clear();

  // what stayed at both ends
  const int was = int(old.size()), now = int(m_keys.size()), least = std::min(was, now);
  int head = 0, tail = 0;
  while (head < least && old[size_t(head)] == m_keys[size_t(head)])
    head++;
  while (tail < least - head && old[size_t(was - 1 - tail)] == m_keys[size_t(now - 1 - tail)])
    tail++;
  // between them, the anchor's place in both
  const auto a = std::find(old.begin() + head, old.end() - tail, anchor);
  const auto b = std::find(m_keys.begin() + head, m_keys.end() - tail, anchor);
  if (a != old.end() - tail && b != m_keys.end() - tail) {
    const int from = int(a - old.begin()), to = int(b - m_keys.begin());
    // from the end: the rows before keep their numbers
    resizeRun(from + 1, was - tail - from - 1, now - tail - to - 1);
    resizeRun(head, from - head, to - head);
  } else
    resizeRun(head, was - tail - head, now - tail - head);

  if (now > 0)
    emit dataChanged(index(0), index(now - 1));
  if (now != was)
    emit countChanged();
  m_revision++;
  emit revisionChanged();
}
