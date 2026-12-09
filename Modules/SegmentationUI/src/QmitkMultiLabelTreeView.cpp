/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMultiLabelTreeView.h>

#include <QmitkMultiLabelTreeModel.h>

#include <QHeaderView>
#include <QMouseEvent>
#include <QStyle>

#include <algorithm>

namespace
{
  constexpr int FewRows = 3;
  constexpr int SomeRows = 6;
}

QmitkMultiLabelTreeView::QmitkMultiLabelTreeView(QWidget* parent) : QTreeView(parent)
{
}

QSize QmitkMultiLabelTreeView::minimumSizeHint() const
{
  const auto firstRow = this->model() != nullptr
    ? this->model()->index(0, 0, this->rootIndex())
    : QModelIndex();

  auto rowHeight = firstRow.isValid()
    ? this->rowHeight(firstRow)
    : 0;

  // Without a row to measure, as high as a line of text next to an icon.
  if (rowHeight <= 0)
    rowHeight = std::max(this->fontMetrics().height(), this->style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, this)) + 4;

  const auto visibleRows = this->CountVisibleRows(SomeRows + 1);
  const auto rows = visibleRows > SomeRows ? 10.5 : (visibleRows > FewRows ? 6.5 : 3.5);
  const auto headerHeight = this->isHeaderHidden() ? 0 : this->header()->sizeHint().height();

  return { QTreeView::minimumSizeHint().width(), 2 * this->frameWidth() + headerHeight + qRound(rows * rowHeight) };
}

QSize QmitkMultiLabelTreeView::sizeHint() const
{
  return { QTreeView::sizeHint().width(), this->minimumSizeHint().height() };
}

void QmitkMultiLabelTreeView::updateGeometries()
{
  QTreeView::updateGeometries();

  // Rows were added, removed, expanded or collapsed, which may change the room the view needs.
  const auto minimumHeight = this->minimumSizeHint().height();

  if (minimumHeight != m_MinimumHeight)
  {
    m_MinimumHeight = minimumHeight;
    this->updateGeometry();
  }
}

int QmitkMultiLabelTreeView::CountVisibleRows(int limit) const
{
  if (this->model() == nullptr)
    return 0;

  int rows = 0;

  for (auto index = this->model()->index(0, 0, this->rootIndex()); index.isValid() && rows < limit; index = this->indexBelow(index))
    ++rows;

  return rows;
}

QItemSelectionModel::SelectionFlags QmitkMultiLabelTreeView::selectionCommand(const QModelIndex& index, const QEvent* event) const
{
  auto value = index.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole);
  if (index.column()!=0 || !value.isValid())
  {
    return QItemSelectionModel::NoUpdate;
  }

  return   QAbstractItemView::selectionCommand(index, event);
}

void QmitkMultiLabelTreeView::leaveEvent(QEvent* event)
{
  QTreeView::leaveEvent(event);
  emit MouseLeave();
}

void QmitkMultiLabelTreeView::mouseMoveEvent(QMouseEvent* event)
{
  QModelIndex index = this->indexAt(event->pos());
  if (!index.isValid())
  {
    if (viewport()->rect().contains(event->pos()))
    {
      emit MouseLeave();
    }
  }

  QTreeView::mouseMoveEvent(event);
}
