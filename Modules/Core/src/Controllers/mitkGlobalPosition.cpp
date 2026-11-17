/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkGlobalPosition.h>

mitk::GlobalPosition::GlobalPosition()
{
  m_CutPoint.Fill(0.0);
  m_Cursor.Fill(0.0);
}

mitk::Point3D mitk::GlobalPosition::GetCutPoint() const
{
  return m_CutPoint;
}

mitk::Point3D mitk::GlobalPosition::GetCursor() const
{
  return m_Cursor;
}

bool mitk::GlobalPosition::IsSet() const
{
  return m_IsSet;
}

void mitk::GlobalPosition::Set(const Point3D& cutPoint, const Point3D& cursor)
{
  m_IsSet = true;

  // Exact comparison: readers compare positions bit-exactly, and an epsilon
  // would swallow small but real moves.
  if (cutPoint == m_CutPoint && cursor == m_Cursor)
  {
    return;
  }

  m_CutPoint = cutPoint;
  m_Cursor = cursor;
  this->Modified();
}
