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
#include <mitkBaseRendererHelper.h>
#include <mitkNodePredicateGeometry.h>
#include <mitkSliceNavigationController.h>
#include <mitkTimeGeometry.h>

#include <QmitkRenderWindow.h>

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace
{
  /** The 3D render window of a part with coupled render windows, or nullptr if there is none. */
  QmitkRenderWindow* GetCoupled3DRenderWindow(const mitk::IRenderWindowPart* renderWindowPart)
  {
    if (nullptr == renderWindowPart || !renderWindowPart->HasCoupledRenderWindows())
      return nullptr;

    return renderWindowPart->GetQmitkRenderWindow("3d");
  }

  using IndexRange = std::array<std::pair<mitk::ScalarType, mitk::ScalarType>, 3>;

  /** The range of the corner points of geometry in the continuous index coordinates of indexGeometry. */
  IndexRange GetCornerIndexRange(const mitk::BaseGeometry& geometry, const mitk::BaseGeometry& indexGeometry)
  {
    IndexRange range;
    range.fill({ std::numeric_limits<mitk::ScalarType>::max(), std::numeric_limits<mitk::ScalarType>::lowest() });

    for (int corner = 0; corner < 8; ++corner)
    {
      mitk::Point3D index;
      indexGeometry.WorldToIndex(geometry.GetCornerPoint(corner), index);

      for (unsigned int axis = 0; axis < 3; ++axis)
      {
        range[axis].first = std::min(range[axis].first, index[axis]);
        range[axis].second = std::max(range[axis].second, index[axis]);
      }
    }

    return range;
  }
}

bool mitk::RenderWindowPartHelper::IsRenderWindowPartAlignedWithGeometry(const IRenderWindowPart* renderWindowPart, const TimeGeometry* timeGeometry)
{
  if (nullptr == timeGeometry)
    return true;

  auto* renderWindow = GetCoupled3DRenderWindow(renderWindowPart);

  // Render windows without a world geometry have nothing to check yet, whereas the
  // renderer check reports them as not aligned.
  if (nullptr == renderWindow || nullptr == renderWindow->GetSliceNavigationController()->GetSlicedInputWorldGeometry())
    return true;

  return BaseRendererHelper::IsRendererGeometryAlignedWithGeometry(renderWindow->GetRenderer(), timeGeometry);
}

bool mitk::RenderWindowPartHelper::IsGeometryInsideRenderWindowPart(const IRenderWindowPart* renderWindowPart, const TimeGeometry* timeGeometry)
{
  if (nullptr == timeGeometry)
    return true;

  auto* renderWindow = GetCoupled3DRenderWindow(renderWindowPart);

  if (nullptr == renderWindow)
    return true;

  // Coupled render windows share the geometry they were initialized with. The world
  // geometry the 3D window creates from it is not comparable: unless that input is
  // already a SlicedGeometry3D, SlicedGeometry3D::InitializePlanes rebuilds it with its
  // bounding box starting at the center of the first slice.
  const auto* renderWindowGeometry = renderWindow->GetSliceNavigationController()->GetSlicedInputWorldGeometry();

  if (nullptr == renderWindowGeometry)
    return true;

  const auto geometry = timeGeometry->GetGeometryForTimeStep(
    timeGeometry->TimePointToClampedTimeStep(renderWindow->GetRenderer()->GetTime()));

  // Both ranges in the index coordinates of the render window geometry, so the order and
  // sign of the axes of the given geometry do not matter.
  const auto range = GetCornerIndexRange(*geometry, *renderWindowGeometry);
  const auto renderWindowRange = GetCornerIndexRange(*renderWindowGeometry, *renderWindowGeometry);
  const auto spacing = renderWindowGeometry->GetSpacing();

  for (unsigned int axis = 0; axis < 3; ++axis)
  {
    const auto tolerance = NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION / spacing[axis];

    if (range[axis].first < renderWindowRange[axis].first - tolerance
      || range[axis].second > renderWindowRange[axis].second + tolerance)
      return false;
  }

  return true;
}
