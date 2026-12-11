/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMultiLabelTreeView_h
#define QmitkMultiLabelTreeView_h

#include <MitkSegmentationUIExports.h>

#include <QTreeView>

/**
* \brief Customized QTreeView for displaying multi-label segmentation data.
*
* The view needs room for three and a half rows at least, for six and a half
* rows once it shows more than three rows, and for ten and a half rows once it
* shows more than six, so that a longer list does not shrink to a peephole.
* It grows in these steps rather than row by row, so that adding labels
* rarely moves the widgets below it. It asks for no more than that room, so
* that a layout can leave the rest to the widgets around it.
*/
class MITKSEGMENTATIONUI_EXPORT QmitkMultiLabelTreeView : public QTreeView
{
  Q_OBJECT

public:
  QmitkMultiLabelTreeView(QWidget* parent = nullptr);

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;

Q_SIGNALS:
  void MouseLeave() const;

protected:
  QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index, const QEvent* event = nullptr) const override;

  void leaveEvent(QEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void updateGeometries() override;

private:
  /** The number of rows the view shows, counted up to the limit. */
  int CountVisibleRows(int limit) const;

  int m_MinimumHeight = 0;
};

#endif
