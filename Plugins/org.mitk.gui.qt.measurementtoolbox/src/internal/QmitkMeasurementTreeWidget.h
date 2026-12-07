/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMeasurementTreeWidget_h
#define QmitkMeasurementTreeWidget_h

#include <QTreeWidget>

#include <optional>

/**
 * \brief The list of measurements: a row per figure, with its value rows as children.
 *
 * Value rows are not selectable, so that a selection ranges over the figure rows only. A value
 * row stands for its figure instead: a press or a double-click on it acts as a press on the
 * figure row, including selecting it and emitting itemPressed() for it. The keyboard steps over
 * value rows from figure to figure, and there is no keyboard search, which would stop on them.
 */
class QmitkMeasurementTreeWidget : public QTreeWidget
{
  Q_OBJECT

public:
  using QTreeWidget::QTreeWidget;

  void keyboardSearch(const QString& search) override;

protected:
  QModelIndex moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
  /** Where to press the figure row instead of a value row at the given position; none elsewhere. */
  std::optional<QPointF> GetFigureRowPosition(const QPointF& position) const;
};

#endif
