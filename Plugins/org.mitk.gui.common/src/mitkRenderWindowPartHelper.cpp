/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkRenderWindowPartHelper.h"

#include "mitkIRenderWindowPart.h"

#include <mitkBaseGeometry.h>
#include <mitkNodePredicateGeometry.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>

#include <QmitkRenderWindow.h>

bool mitk::RenderWindowPartHelper::IsRenderWindowPartAlignedWithGeometry(const IRenderWindowPart* renderWindowPart, const BaseGeometry* geometry)
{
  if (nullptr == renderWindowPart || nullptr == geometry || !renderWindowPart->HasCoupledRenderWindows())
    return true;

  auto* renderWindow = renderWindowPart->GetQmitkRenderWindow("3d");

  if (nullptr == renderWindow)
    return true;

  // Coupled render windows share the geometry they were initialized with. The world
  // geometry the 3D window creates from it is not comparable: unless that input is
  // already a SlicedGeometry3D, SlicedGeometry3D::InitializePlanes rebuilds it with its
  // bounding box starting at the center of the first slice.
  const auto* inputTimeGeometry = renderWindow->GetSliceNavigationController()->GetInputWorldTimeGeometry();

  if (nullptr == inputTimeGeometry || 0 == inputTimeGeometry->CountTimeSteps())
    return true;

  // Same time step the slice navigation controller builds the displayed world geometry from.
  const auto selectedTimePoint = RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
  const auto renderWindowGeometry =
    inputTimeGeometry->GetGeometryForTimeStep(inputTimeGeometry->TimePointToClampedTimeStep(selectedTimePoint));

  return IsSameVoxelGrid(*geometry, *renderWindowGeometry, NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION);
}
