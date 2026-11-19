/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkSliceNavigationListener_h
#define QmitkSliceNavigationListener_h

#include <mitkTimeGeometry.h>
#include <mitkPoint.h>

#include <itkEventObject.h>

#include <QObject>

#include <org_mitk_gui_qt_common_Export.h>

namespace itk
{
  class Object;
}

namespace mitk
{
  struct IRenderWindowPart;
}


/** @brief Helper class to allow QmitkAbstractView and derived classes to react on changes of the application's
 position and time point.

 The listener follows the application's global position (mitk::GlobalPosition, owned by mitk::RenderingManager)
 and the global time navigation controller, from its construction on and with any editor or none:
 - the cut point is the slice position, where the slices of the windows in the global group cut;
 - the cursor is the point the user picked (the selected position).
 Either can change without the other (see mitk::GlobalPosition), so each position signal fires only for a change of its own
 value. Position signals are emitted after the current event, once every editor has followed the change; time
 signals are emitted at once, from the time navigation controller's event. GetCurrentCutPoint() and
 GetCurrentSelectedPosition() return the position as last signalled.

 The RenderWindowPart* slots are kept for views that forward their render window part; the listener does not
 depend on a render window part.

 - View class must connect the signals of the listener as see fit.
*/
class MITK_QT_COMMON QmitkSliceNavigationListener : public QObject
  {
    Q_OBJECT

  public:
    QmitkSliceNavigationListener();
    ~QmitkSliceNavigationListener() override;

    mitk::TimePointType GetCurrentSelectedTimePoint() const;
    /** The application's global cursor, the point the user picked. */
    mitk::Point3D GetCurrentSelectedPosition() const;
    /** The application's global cut point, the slice position. */
    mitk::Point3D GetCurrentCutPoint() const;

  signals:
    /** The application's slice position (the global cut point) or the selected time point changed.*/
    void SliceChanged();
    /** Convenience signal that can be used if you are only interested in changes of the current selected time point.
     Changes in spatial position will be ignored.*/
    void SelectedTimePointChanged(const mitk::TimePointType& newTimePoint);
    /** The application's global cursor, the point the user picked, changed. Changes in time and of the slice
     position alone are ignored.*/
    void SelectedPositionChanged(const mitk::Point3D& newPoint);

  public slots:
    void RenderWindowPartActivated(mitk::IRenderWindowPart* renderWindowPart);
    void RenderWindowPartDeactivated(mitk::IRenderWindowPart* renderWindowPart);
    void RenderWindowPartInputChanged(mitk::IRenderWindowPart* renderWindowPart);

  private:
    /** Reads the global position once every editor has finished following a change. */
    void OnGlobalPositionChangedDelayed();
    void OnGlobalPositionChanged();
    void OnTimeChanged(itk::Object* sender, const itk::EventObject& e);

    bool m_PendingGlobalPositionChange;
    unsigned long m_GlobalPositionObserverTag;
    unsigned long m_TimeObserverTag;

    mitk::Point3D m_CurrentCutPoint;
    mitk::Point3D m_CurrentSelectedPosition;
    mitk::TimePointType m_CurrentSelectedTimePoint;
  };

#endif
