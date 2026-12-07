/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkMeasurementTreeWidget.h"

#include <QMouseEvent>

QModelIndex QmitkMeasurementTreeWidget::moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers)
{
  const auto index = QTreeWidget::moveCursor(cursorAction, modifiers);
  const auto figureIndex = index.parent();

  // Qt steps over hidden and disabled rows only, and selecting a row that is not
  // selectable clears the selection.
  if (!figureIndex.isValid())
    return index;

  switch (cursorAction)
  {
    case MoveUp:
    case MovePrevious:
    case MovePageUp:
    case MoveHome:
      return figureIndex;

    case MoveDown:
    case MoveNext:
    case MovePageDown:
    case MoveEnd:
    {
      // Stays on the last figure, the one the value row belongs to.
      const auto nextFigureIndex = figureIndex.siblingAtRow(figureIndex.row() + 1);
      return nextFigureIndex.isValid() ? nextFigureIndex : figureIndex;
    }

    default:
      // E.g. Right on an expanded figure, which would go to its first value row.
      return this->currentIndex();
  }
}

void QmitkMeasurementTreeWidget::keyboardSearch(const QString&)
{
}

void QmitkMeasurementTreeWidget::mousePressEvent(QMouseEvent* event)
{
  const auto position = this->GetFigureRowPosition(event->position());

  if (!position.has_value())
  {
    QTreeWidget::mousePressEvent(event);
    return;
  }

  // Qt keeps the position of the press, e.g. as the start of a drag that selects a range.
  QMouseEvent figureRowPress(QEvent::MouseButtonPress, *position, this->viewport()->mapToGlobal(*position),
    event->button(), event->buttons(), event->modifiers(), event->pointingDevice());

  QTreeWidget::mousePressEvent(&figureRowPress);
  event->setAccepted(figureRowPress.isAccepted());
}

void QmitkMeasurementTreeWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
  // As a press, since a double-click on the figure row would start to rename the figure.
  if (this->GetFigureRowPosition(event->position()).has_value())
    this->mousePressEvent(event);
  else
    QTreeWidget::mouseDoubleClickEvent(event);
}

std::optional<QPointF> QmitkMeasurementTreeWidget::GetFigureRowPosition(const QPointF& position) const
{
  const auto index = this->indexAt(position.toPoint());

  if (!index.parent().isValid())
    return std::nullopt;

  // The center of the cell keeps clear of the expand arrow of the figure row.
  return QRectF(this->visualRect(index.parent().siblingAtColumn(index.column()))).center();
}
