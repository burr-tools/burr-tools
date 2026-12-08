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
#ifndef BTQT_PUZZLECADEXPORTCONTROLLER_H
#define BTQT_PUZZLECADEXPORTCONTROLLER_H

#include "../lib/puzzlecad.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

class DocumentController;
class PuzzleController;
class ShapesModel;

/* Export ▸ puzzlecad: configures puzzlecadOptions_t and writes a .scad file
 * via exportPuzzleCad() using QSaveFile.
 */
class PuzzleCadExportController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("owned by App")

  Q_PROPERTY(int selectionMode READ selectionMode WRITE setSelectionMode NOTIFY stateChanged FINAL)
  Q_PROPERTY(int problemIndex READ problemIndex WRITE setProblemIndex NOTIFY stateChanged FINAL)
  Q_PROPERTY(int shapeIndex READ shapeIndex WRITE setShapeIndex NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool includeDuplicates READ includeDuplicates WRITE setIncludeDuplicates NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool autoScale READ autoScale WRITE setAutoScale NOTIFY stateChanged FINAL)
  Q_PROPERTY(double scale READ scale WRITE setScale NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString insetText READ insetText WRITE setInsetText NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString bevelText READ bevelText WRITE setBevelText NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool autoLayout READ autoLayout WRITE setAutoLayout NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool unitBeveled READ unitBeveled WRITE setUnitBeveled NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool detachedJoints READ detachedJoints WRITE setDetachedJoints NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool isRhombic READ isRhombic NOTIFY stateChanged FINAL)
  Q_PROPERTY(bool hasProblems READ hasProblems NOTIFY stateChanged FINAL)
  Q_PROPERTY(QStringList problemLabels READ problemLabels NOTIFY stateChanged FINAL)
  Q_PROPERTY(QStringList shapeLabels READ shapeLabels NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString modelNote READ modelNote NOTIFY stateChanged FINAL)
  Q_PROPERTY(QUrl folder READ folder NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString suggestedName READ suggestedName NOTIFY stateChanged FINAL)

public:

  PuzzleCadExportController(DocumentController * doc, ShapesModel * shapes, PuzzleController * puzzle,
                            QObject * parent = nullptr);

  static bool available(const DocumentController * doc);

  int selectionMode(void) const { return m_selectionMode; }
  void setSelectionMode(int mode);
  int problemIndex(void) const { return m_problemIndex; }
  void setProblemIndex(int idx);
  int shapeIndex(void) const { return m_shapeIndex; }
  void setShapeIndex(int idx);
  bool includeDuplicates(void) const { return m_includeDuplicates; }
  void setIncludeDuplicates(bool on);
  bool autoScale(void) const { return m_autoScale; }
  void setAutoScale(bool on);
  double scale(void) const { return m_scale; }
  void setScale(double s);
  QString insetText(void) const { return m_insetText; }
  void setInsetText(const QString & text);
  QString bevelText(void) const { return m_bevelText; }
  void setBevelText(const QString & text);
  bool autoLayout(void) const { return m_autoLayout; }
  void setAutoLayout(bool on);
  bool unitBeveled(void) const { return m_unitBeveled; }
  void setUnitBeveled(bool on);
  bool detachedJoints(void) const { return m_detachedJoints; }
  void setDetachedJoints(bool on);

  bool isRhombic(void) const;
  bool hasProblems(void) const;
  QStringList problemLabels(void) const;
  QStringList shapeLabels(void) const;
  QString modelNote(void) const;
  QUrl folder(void) const;
  QString suggestedName(void) const;

  /* The dialog opens: the defaults, for the selected problem and shape. */
  Q_INVOKABLE void begin(void);
  /* The dialog closed: stop following the document. */
  Q_INVOKABLE void end(void) { m_open = false; }
  Q_INVOKABLE bool exportTo(const QUrl & file);

signals:
  void stateChanged(void);
  void exported(const QString & fileName);
  void failed(const QString & message);

private:

  puzzlecadOptions_t buildOptions(QString & error) const;
  void refreshAutoScale(void);

  void documentChanged(void);

  DocumentController * m_doc;
  ShapesModel * m_shapes;
  PuzzleController * m_puzzle;
  bool m_open = false;
  int m_selectionMode = 0; // 0: Problem, 1: NonResultShapes, 2: AllShapes, 3: SingleShape
  int m_problemIndex = 0;
  int m_shapeIndex = 0;
  bool m_includeDuplicates = true;
  bool m_autoScale = true;
  double m_scale = 17.0;
  QString m_insetText;
  QString m_bevelText;
  bool m_autoLayout = true;
  bool m_unitBeveled = false;
  bool m_detachedJoints = false;
};

#endif
