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
#include <mitkSliceNavigationController.h>

#include <QmitkRenderWindow.h>

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace
{
  /** The geometry the coupled render windows of the part slice, or nullptr if there is none. */
  const mitk::BaseGeometry* GetCoupledWorldGeometry(const mitk::IRenderWindowPart* renderWindowPart)
  {
    if (nullptr == renderWindowPart || !renderWindowPart->HasCoupledRenderWindows())
      return nullptr;

    auto* renderWindow = renderWindowPart->GetQmitkRenderWindow("3d");

    if (nullptr == renderWindow)
      return nullptr;

    // Coupled render windows share the geometry they were initialized with. The world
    // geometry the 3D window creates from it is not comparable: unless that input is
    // already a SlicedGeometry3D, SlicedGeometry3D::InitializePlanes rebuilds it with its
    // bounding box starting at the center of the first slice.
    return renderWindow->GetSliceNavigationController()->GetSlicedInputWorldGeometry();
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

bool mitk::RenderWindowPartHelper::IsRenderWindowPartAlignedWithGeometry(const IRenderWindowPart* renderWindowPart, const BaseGeometry* geometry)
{
  if (nullptr == geometry)
    return true;

  const auto* renderWindowGeometry = GetCoupledWorldGeometry(renderWindowPart);

  if (nullptr == renderWindowGeometry)
    return true;

  return IsSameVoxelGrid(*geometry, *renderWindowGeometry, NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION);
}

bool mitk::RenderWindowPartHelper::IsGeometryInsideRenderWindowPart(const IRenderWindowPart* renderWindowPart, const BaseGeometry* geometry)
{
  if (nullptr == geometry)
    return true;

  const auto* renderWindowGeometry = GetCoupledWorldGeometry(renderWindowPart);

  if (nullptr == renderWindowGeometry)
    return true;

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
