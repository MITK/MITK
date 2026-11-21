/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkCrosshairDisplay_h
#define mitkCrosshairDisplay_h

#include <MitkCoreExports.h>

#include <mitkPoint.h>
#include <mitkVector.h>

#include <vector>

namespace mitk
{
  class BaseGeometry;
  class BaseRenderer;
  class PlaneGeometry;

  /**
  * \brief How a 2D render window shows a crosshair cursor.
  *
  * The crosshair is a horizontal and a vertical line through the cursor's projection onto the
  * shown plane, spanning the window's world bounds, with a gap around the cursor. A cursor in
  * the shown slice is drawn as normal lines; a cursor off the slice, or outside the window's
  * world geometry, in the shadow style, so the window still tells where the cursor is.
  *
  * The crosshair mapper draws exactly what ComputeLayout returns, so a caller can tell from
  * the same layout whether anything of the crosshair is on screen.
  */
  namespace CrosshairDisplay
  {
    enum class Style
    {
      None,   /**< nothing to draw: the window has no plane or no world geometry */
      Normal, /**< the cursor lies in the shown slice and inside the world geometry */
      Shadow  /**< the cursor lies off the shown slice or outside the world geometry */
    };

    /**
    * \brief The style of the crosshair at 'cursor' in a window that shows 'plane' of 'geometry'.
    *
    * "In the slice" is SliceNavigationHelper::IsInSlice: at most half the plane's slice
    * thickness away from it, for planes of any orientation.
    */
    MITKCORE_EXPORT Style ComputeStyle(const Point3D& cursor, const PlaneGeometry* plane, const BaseGeometry* geometry);

    /** \brief A line segment in display coordinates. */
    struct Segment
    {
      Point2D start;
      Point2D end;
    };

    /**
    * \brief The crosshair lines in display coordinates.
    *
    * A horizontal line at the height of 'center' spans 'extentMinimum'[0] to 'extentMaximum'[0],
    * a vertical line at its x spans 'extentMinimum'[1] to 'extentMaximum'[1]. Each line leaves
    * out 'gap' on either side of 'center'. The gap is clamped to the line: a center less than
    * 'gap' beyond a line's end still shortens it, a center at least 'gap' beyond leaves it
    * whole, and pieces of no length are left out. The minimum and maximum may come in either
    * order.
    */
    MITKCORE_EXPORT std::vector<Segment> ComputeSegments(const Point2D& center,
                                                         const Point2D& extentMinimum,
                                                         const Point2D& extentMaximum,
                                                         double gap);

    /** \brief Whether any of 'segments' crosses the viewport from (0, 0) to 'viewportSize'. */
    MITKCORE_EXPORT bool IsAnySegmentInViewport(const std::vector<Segment>& segments, const Vector2D& viewportSize);

    /**
    * \brief The dashes of 'segment' that cross the viewport from (0, 0) to 'viewportSize', each
    *        'dashLength' long and 'dashSpace' apart.
    *
    * The pattern is counted from the segment's start, so the dashes stay on the image while the
    * view pans. A dash that starts before the viewport is returned whole.
    *
    * \throws mitk::Exception if 'dashLength' is not positive or 'dashSpace' is negative.
    */
    MITKCORE_EXPORT std::vector<Segment> ComputeDashes(const Segment& segment,
                                                       const Vector2D& viewportSize,
                                                       double dashLength,
                                                       double dashSpace);

    /** \brief What a window draws for a crosshair cursor. */
    struct Layout
    {
      Style style = Style::None;
      /** \brief In the renderer's display coordinates; empty for Style::None. */
      std::vector<Segment> segments;
    };

    /**
    * \brief What 'renderer' draws for the crosshair at 'cursor' with a gap of 'gap' display
    *        units: the style for its current plane and world geometry, and the lines through
    *        the cursor's projection, spanning its world bounds.
    */
    MITKCORE_EXPORT Layout ComputeLayout(const Point3D& cursor, const BaseRenderer* renderer, double gap);

    /**
    * \brief Whether the crosshair at 'cursor' is drawn but nothing of it lies in the renderer's
    *        viewport: the cursor lies outside the view. False for Style::None.
    */
    MITKCORE_EXPORT bool IsOutsideView(const Point3D& cursor, const BaseRenderer* renderer, double gap);
  }
}

#endif
