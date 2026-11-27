/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkStdMultiWidget_h
#define QmitkStdMultiWidget_h

// qt widgets module
#include <MitkQtWidgetsExports.h>
#include <QmitkAbstractMultiWidget.h>

#include <array>

namespace itk
{
  class EventObject;
}

namespace mitk
{
  class SliceNavigationController;
}

/**
* \brief The 'QmitkStdMultiWidget' is a 'QmitkAbstractMultiWidget' that is used to display multiple render windows at once.
*        Render windows are predefined in a 2x2 design with 3 different 2D view planes and a 3D render window.
*
* Its three 2D windows always show the application's global cut point (mitk::GlobalPosition, owned
* by mitk::RenderingManager), so they move together with every other window that follows it. A
* click sets the global position, cursor and cut point alike; a slice change of one of its windows,
* by scrolling or by any other code that moves a slice stepper, moves the cut point along that
* window's normal. After a geometry change the windows show the cut point on their new geometry.
* Initializations without fit keep it, except that an initialization of all windows moves its
* coordinates outside the new geometry to the middle; a fit moves it to the fitted center, unless
* the fitted windows already show it. A rotation in its rotation modes turns its own windows only,
* around where its three planes cross; other editors' windows keep their planes and follow the cut
* point like after any other gesture. The rotation is a gesture in the turned windows: each keeps
* the slice through that crossing, and when a window no longer shows the cut point, the cut point
* moves to the crossing. The cursor moves along if it showed as the cut point and stays otherwise
* (mitk::SliceNavigationHelper::CursorAfterTurn).
*/
class MITKQTWIDGETS_EXPORT QmitkStdMultiWidget : public QmitkAbstractMultiWidget
{
  Q_OBJECT

public:
  QmitkStdMultiWidget(
    QWidget *parent = nullptr,
    Qt::WindowFlags f = {},
    const QString &name = "stdmulti");

  ~QmitkStdMultiWidget() override;

  virtual void InitializeMultiWidget() override;

  virtual QmitkRenderWindow* GetRenderWindow(const QString& widgetName) const override;
  virtual QmitkRenderWindow* GetRenderWindow(const mitk::AnatomicalPlane& orientation) const override;

  /**
  * \brief Initialize all render windows of the StdMultiWidget to the given geometry.
  *        Overridem from 'QmitkAbstractMultiWidget'.
  *
  * \param geometry       The geometry to be used to initialize / update all
  *                       render window's time and slice navigation controller.
  * \param resetCamera    If true, the slices are centered and the cameras fitted; the global cut point moves to
  *                       the center, the cursor stays (one nobody has set yet starts at the cut point). If false,
  *                       the slice position (the global cut point), the camera zoom and the selected time step are
  *                       kept; coordinates of the cut point outside the new geometry move to its middle.
  */
  void InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera) override;

  /**
  * \brief Not implemented in this class.
  *        Overridem from 'QmitkAbstractMultiWidget'.
  */
  void SetInteractionReferenceGeometry(const mitk::TimeGeometry* referenceGeometry) override;

  /**
  * \brief Returns true if the render windows are coupled; false if not.
  *
  * For the StdMultiWidget the render windows are typically coupled.
  */
  bool HasCoupledRenderWindows() const override;

  /**
   * \brief Sets the application's global position, cursor and cut point, to 'newPosition'.
   *
   * All windows of the widget are in the global group, so every scope moves the global position.
   * A window name is still checked.
   */
  void SetSelectedPosition(const mitk::Point3D& newPosition,
                           mitk::SelectedPositionScope scope,
                           const QString& widgetName = QString()) override;
  /**
   * \brief The application's global cursor, for every scope but AllWindows.
   *
   * The cursor can lie off the cut point the windows show, after a scroll in another editor's
   * window, for example.
   */
  mitk::Point3D GetSelectedPosition(mitk::SelectedPositionScope scope,
                                    const QString& widgetName = QString()) const override;

  virtual void SetCrosshairVisibility(bool) override;
  virtual bool GetCrosshairVisibility() const override;
  void SetCrosshairGap(unsigned int gapSize) override;

  /**
  * \brief Set the crosshair visibility in the 3D render window only.
  *
  * Sets the 'visible' property of the three plane nodes on the 3D
  * render window's renderer-specific property list, which takes
  * precedence over the general property list. This leaves the
  * crosshair visibility in the 2D render windows untouched.
  */
  void SetCrosshair3DVisibility(bool visible);

  virtual void ResetCrosshair() override;

  virtual void SetWidgetPlaneMode(QmitkCrosshairRotationMode mode) override;


  void AddPlanesToDataStorage();
  void RemovePlanesFromDataStorage();

  /**
   * \brief Convenience method to get a render window widget.
   * \param   number of the widget (0-3)
   * \return  The render window widget
   */
  QmitkRenderWindow* GetRenderWindow(unsigned int number) const;
  QmitkRenderWindow* GetRenderWindow1() const;
  QmitkRenderWindow* GetRenderWindow2() const;
  QmitkRenderWindow* GetRenderWindow3() const;
  QmitkRenderWindow* GetRenderWindow4() const;

  /**
  * \brief Convenience method to get a widget plane.
  * \param   number of the widget plane (1-3)
  * \return  The widget plane as data node
  */
  mitk::DataNode::Pointer GetWidgetPlane(unsigned int number) const;
  mitk::DataNode::Pointer GetWidgetPlane1() const;
  mitk::DataNode::Pointer GetWidgetPlane2() const;
  mitk::DataNode::Pointer GetWidgetPlane3() const;

  /**
  * \brief SetDecorationColor Set the color of the decoration of the 4 widgets.
  *
  * This is used to color the frame of the renderwindow and the corner annatation.
  * For the first 3 widgets, this color is a property of the helper object nodes
  * which contain the respective plane geometry. For widget 4, this is a member,
  * since there is no data node for this widget.
  */
  void SetDecorationColor(unsigned int widgetNumber, mitk::Color color);
  /**
   * \brief GetDecorationColorForWidget Get the color for annotation, crosshair and rectangle.
   * \param widgetNumber Number of the renderwindow (0-3).
   * \return Color in mitk format.
   */
  mitk::Color GetDecorationColor(unsigned int widgetNumber);

public Q_SLOTS:

  // mouse events
  virtual void mousePressEvent(QMouseEvent*) override;
  virtual void moveEvent(QMoveEvent* e) override;
  virtual void wheelEvent(QWheelEvent* e) override;

  void Fit();

  void AddDisplayPlaneSubTree();

  void EnsureDisplayContainsPoint(mitk::BaseRenderer *renderer, const mitk::Point3D &p);

  void SetWidgetPlaneVisibility(const char *widgetName, bool visible, mitk::BaseRenderer *renderer = nullptr);

  void SetWidgetPlanesVisibility(bool visible, mitk::BaseRenderer *renderer = nullptr);

Q_SIGNALS:

  void NotifyCrosshairVisibilityChanged(bool visible);
  void NotifyCrosshair3DVisibilityChanged(bool visible);

  void WheelMoved(QWheelEvent *);
  void Moved();

private:

  virtual void SetLayoutImpl() override;

  void CreateRenderWindowWidgets();

  std::array<mitk::SliceNavigationController*, 3> TwoDControllers() const;

  void ObserveGlobalPosition();
  void StopObservingGlobalPosition();

  void OnGlobalPositionModified();
  void OnViewGeometryChanged(const itk::EventObject& event);
  void OnSliceChanged(std::size_t windowIndex);

  /** Selects in every 2D window the slice through the global cut point. */
  void FollowGlobalPosition();

  bool m_ObservingGlobalPosition = false;
  unsigned long m_GlobalPositionObserverTag = 0;
  unsigned long m_ViewGeometryObserverTag = 0;
  std::array<unsigned long, 3> m_SliceObserverTags = {};

  /** Depth of the widget's own slice writes; slice changes inside them are not gestures. */
  unsigned int m_OwnWriteDepth = 0;
  bool m_GlobalPositionChangedDuringOwnWrite = false;

  /**
  * \brief The 3 helper objects which contain the plane geometry.
  */
  mitk::DataNode::Pointer m_PlaneNode1;
  mitk::DataNode::Pointer m_PlaneNode2;
  mitk::DataNode::Pointer m_PlaneNode3;

  /**
   * \brief m_ParentNodeForGeometryPlanes This helper object is added to the datastorage
   * and contains the 3 planes for displaying the image geometry (crosshair and 3D planes).
   */
  mitk::DataNode::Pointer m_ParentNodeForGeometryPlanes;

  /**
   * \brief m_DecorationColorWidget4 color for annotation and rectangle of widget 4.
   *
   * For other widgets1-3, the color is a property of the respective data node.
   * There is no node for widget 4, hence, we need an extra member.
   */
  mitk::Color m_DecorationColorWidget4;

};

#endif
