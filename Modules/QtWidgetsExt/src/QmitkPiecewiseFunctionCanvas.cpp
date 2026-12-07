/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkPiecewiseFunctionCanvas.h>

QmitkPiecewiseFunctionCanvas::QmitkPiecewiseFunctionCanvas(QWidget *parent, Qt::WindowFlags f)
  : QmitkTransferFunctionCanvas(parent, f), m_PiecewiseFunction(nullptr)
{
  // used for drawing a border
  setContentsMargins(1, 1, 1, 1);
}

int QmitkPiecewiseFunctionCanvas::GetNearHandle(int x, int y, unsigned int maxSquaredDistance)
{
  // The nearest rather than the first within reach: handles a few pixels apart
  // are both within it, and the first would take a click aimed at its neighbor.
  // A tie goes to the later point, which is the one painted on top.
  int nearest = -1;
  unsigned int nearestDistance = maxSquaredDistance;

  const double *dp = m_PiecewiseFunction->GetDataPointer();

  for (int i = 0; i < m_PiecewiseFunction->GetSize(); ++i)
  {
    const auto point = this->FunctionToCanvas(std::make_pair(dp[i * 2], dp[i * 2 + 1]));
    const int dx = point.first - x;
    const int dy = point.second - y;
    const auto squaredDistance = static_cast<unsigned int>(dx * dx + dy * dy);

    if (squaredDistance <= nearestDistance)
    {
      nearest = i;
      nearestDistance = squaredDistance;
    }
  }

  return nearest;
}

void QmitkPiecewiseFunctionCanvas::MoveFunctionPoint(int index, std::pair<double, double> pos)
{
  RemoveFunctionPoint(GetFunctionX(index));
  m_GrabbedHandle = AddFunctionPoint(pos.first, pos.second);
}
