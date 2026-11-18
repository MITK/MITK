/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkCrosshairDisplay.h>

#include <mitkBaseGeometry.h>
#include <mitkBaseRenderer.h>
#include <mitkPlaneGeometry.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkTimeGeometry.h>

#include <algorithm>
#include <utility>

namespace
{
  /** Appends the piece of the line from 'from' to 'to' (both at 'fixed' on 'axis'), unless it
   *  has no length. */
  void AppendPiece(std::vector<mitk::CrosshairDisplay::Segment>& segments, int axis, double fixed,
                   double from, double to)
  {
    if (to <= from)
    {
      return;
    }
    mitk::CrosshairDisplay::Segment segment;
    segment.start[axis] = from;
    segment.start[1 - axis] = fixed;
    segment.end[axis] = to;
    segment.end[1 - axis] = fixed;
    segments.push_back(segment);
  }

  bool IsInViewport(const mitk::Point2D& point, const mitk::Vector2D& viewportSize)
  {
    return point[0] >= 0.0 && point[0] <= viewportSize[0] && point[1] >= 0.0 && point[1] <= viewportSize[1];
  }
}

mitk::CrosshairDisplay::Style mitk::CrosshairDisplay::ComputeStyle(const Point3D& cursor,
                                                                   const PlaneGeometry* plane,
                                                                   const BaseGeometry* geometry)
{
  if (nullptr == plane || nullptr == geometry)
  {
    return Style::None;
  }
  return geometry->IsInside(cursor) && SliceNavigationHelper::IsInSlice(plane, cursor) ? Style::Normal : Style::Shadow;
}

std::vector<mitk::CrosshairDisplay::Segment> mitk::CrosshairDisplay::ComputeSegments(const Point2D& center,
                                                                                    const Point2D& extentMinimum,
                                                                                    const Point2D& extentMaximum,
                                                                                    double gap)
{
  std::vector<Segment> segments;
  for (int axis = 0; axis < 2; ++axis)
  {
    const double low = std::min(extentMinimum[axis], extentMaximum[axis]);
    const double high = std::max(extentMinimum[axis], extentMaximum[axis]);
    // The line along 'axis' sits at the center's other coordinate. Each piece ends at the gap,
    // but never beyond the line, so a center outside the extent leaves the line whole.
    const double fixed = center[1 - axis];
    AppendPiece(segments, axis, fixed, low, std::min(center[axis] - gap, high));
    AppendPiece(segments, axis, fixed, std::max(center[axis] + gap, low), high);
  }
  return segments;
}

bool mitk::CrosshairDisplay::IsAnySegmentInViewport(const std::vector<Segment>& segments, const Vector2D& viewportSize)
{
  for (const auto& segment : segments)
  {
    // Liang-Barsky: clip the parameter range [0, 1] of the segment against the four edges.
    const double direction[2] = { segment.end[0] - segment.start[0], segment.end[1] - segment.start[1] };
    double entering = 0.0;
    double leaving = 1.0;
    bool crosses = true;
    for (int axis = 0; axis < 2 && crosses; ++axis)
    {
      const double toLowEdge = segment.start[axis];
      const double toHighEdge = viewportSize[axis] - segment.start[axis];
      for (const auto& [p, q] : { std::pair(-direction[axis], toLowEdge), std::pair(direction[axis], toHighEdge) })
      {
        if (0.0 == p)
        {
          if (q < 0.0)
          {
            crosses = false;  // parallel to this edge and outside it
          }
          continue;
        }
        const double t = q / p;
        if (p < 0.0)
        {
          entering = std::max(entering, t);
        }
        else
        {
          leaving = std::min(leaving, t);
        }
      }
    }
    if (crosses && entering <= leaving)
    {
      return true;
    }
  }
  return false;
}

mitk::CrosshairDisplay::Layout mitk::CrosshairDisplay::ComputeLayout(const Point3D& cursor,
                                                                    const BaseRenderer* renderer,
                                                                    double gap)
{
  Layout layout;
  if (nullptr == renderer || nullptr == renderer->GetWorldTimeGeometry())
  {
    return layout;
  }
  layout.style = ComputeStyle(cursor, renderer->GetCurrentWorldPlaneGeometry(), renderer->GetCurrentWorldGeometry());
  if (Style::None == layout.style)
  {
    return layout;
  }

  const auto worldBounds = renderer->GetWorldTimeGeometry()->GetBoundsInWorld();
  Point3D worldMinimum;
  Point3D worldMaximum;
  for (int axis = 0; axis < 3; ++axis)
  {
    worldMinimum[axis] = worldBounds[2 * axis];
    worldMaximum[axis] = worldBounds[2 * axis + 1];
  }
  Point2D displayMinimum;
  Point2D displayMaximum;
  Point2D center;
  renderer->WorldToDisplay(worldMinimum, displayMinimum);
  renderer->WorldToDisplay(worldMaximum, displayMaximum);
  // A parallel projection drops the distance to the plane: this is the cursor's projection.
  renderer->WorldToDisplay(cursor, center);

  layout.segments = ComputeSegments(center, displayMinimum, displayMaximum, gap);
  return layout;
}

bool mitk::CrosshairDisplay::IsOutsideView(const Point3D& cursor, const BaseRenderer* renderer, double gap)
{
  const auto layout = ComputeLayout(cursor, renderer, gap);
  if (Style::None == layout.style)
  {
    return false;
  }

  Vector2D viewportSize;
  viewportSize[0] = renderer->GetSizeX();
  viewportSize[1] = renderer->GetSizeY();

  // The gap can leave no line of a small view; a cursor in the viewport is still in view then.
  Point2D center;
  renderer->WorldToDisplay(cursor, center);
  return !IsInViewport(center, viewportSize) && !IsAnySegmentInViewport(layout.segments, viewportSize);
}
