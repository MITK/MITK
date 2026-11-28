/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkBaseRendererHelper.h>

#include <mitkNodePredicateGeometry.h>

bool mitk::BaseRendererHelper::IsRendererGeometryAlignedWithGeometry(BaseRenderer* renderer, const TimeGeometry* timeGeometry)
{
  if (nullptr == renderer)
  {
    return false;
  }

  if (nullptr == timeGeometry)
  {
    // no reference geometry given, so everything is fine
    return true;
  }

  const auto* renderWindowGeometry = renderer->GetSliceNavigationController()->GetSlicedInputWorldGeometry();
  if (nullptr == renderWindowGeometry)
  {
    return false;
  }

  const auto referenceGeometry =
    timeGeometry->GetGeometryForTimeStep(timeGeometry->TimePointToClampedTimeStep(renderer->GetTime()));

  return IsSameVoxelGrid(*referenceGeometry, *renderWindowGeometry, NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION);
}
