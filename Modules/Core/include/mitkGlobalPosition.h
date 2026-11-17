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
   * The cut point is the point every window in the global slice group shows;
   * the cursor is the point every window in the global crosshair group shows.
   * The two can differ: a scroll can move the cut point away from the cursor,
   * and a click in the slice already shown moves only the cursor.
   *
   * Editors follow it and write it; the Image Navigator and REST read and
   * write it directly, so it works with any editor or none. Until it is first
   * set both points are the origin; the first initialization of all 2D windows
   * then sets the cursor to the cut point, later ones keep it.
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
     * \brief Sets both points with one notification; a click passes the same point twice.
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
