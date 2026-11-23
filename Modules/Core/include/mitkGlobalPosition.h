/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkGlobalPosition_h
#define mitkGlobalPosition_h

#include <MitkCoreExports.h>

#include <mitkCommon.h>
#include <mitkPoint.h>

#include <itkObject.h>

namespace mitk
{
  /**
   * \brief The application's global position in world coordinates.
   *
   * The windows that follow the position form the global group: the 2D
   * windows of the StdMultiWidget, and the MxN windows linked to the group
   * 'global' on slice, crosshair or both. A window follows by showing the
   * position after every change and after a ViewGeometryChangedEvent that
   * names the window, and by writing its gestures to the position.
   *
   * The cut point is the point every window in the global slice group shows;
   * the cursor is the point every window in the global crosshair group shows.
   * The two can differ. A click in a window that is in the global group on
   * slice and crosshair sets both, the cut point so that the window shows the
   * clicked point; other changes can move one alone, a fit for example only
   * the cut point.
   *
   * Navigation not tied to an editor (the Image Navigator, REST, readers of
   * the selected position) reads and writes the position directly, with any
   * editor or none; it reaches a window only if the window follows the
   * position. Until it is first set both points are the origin; the first
   * initialization of views to a geometry (InitializeView or InitializeViews of
   * the RenderingManager, of one window or all) sets the cut point where a fit
   * would and the cursor on it; later initializations keep the cursor.
   *
   * Observers get itk::ModifiedEvent, sent only when a value changes.
   *
   * The instance is owned by the RenderingManager
   * (RenderingManager::GetGlobalPosition()).
   */
  class MITKCORE_EXPORT GlobalPosition : public itk::Object
  {
  public:
    mitkClassMacroItkParent(GlobalPosition, itk::Object);
    itkFactorylessNewMacro(Self);

    Point3D GetCutPoint() const;
    Point3D GetCursor() const;

    /**
     * \brief Whether the position was ever set. Until then both points are the origin, which is
     *        no position anybody chose.
     */
    bool IsSet() const;

    /**
     * \brief Sets both points with one notification; a click in a window without a slice offset
     *        passes the same point twice.
     *
     * Sends itk::ModifiedEvent only if at least one point differs from the stored one.
     */
    void Set(const Point3D& cutPoint, const Point3D& cursor);

  protected:
    GlobalPosition();
    ~GlobalPosition() override = default;

  private:
    Point3D m_CutPoint;
    Point3D m_Cursor;
    bool m_IsSet = false;
  };
}

#endif
