/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRenderWindowWidget_h
#define QmitkRenderWindowWidget_h

#include <MitkQtWidgetsExports.h>

// qt widgets module
#include <QmitkRenderWindow.h>

// mitk core
#include <mitkAnatomicalPlanes.h>
#include <mitkCrosshairManager.h>
#include <mitkDataStorage.h>
#include <mitkRenderWindow.h>
#include <QmitkRenderWindowUtilityWidget.h>

// qt
#include <QFrame>
#include <QMouseEvent>
#include <QVBoxLayout>

class vtkCornerAnnotation;
class QGraphicsOpacityEffect;
class QPropertyAnimation;

/**
* \brief The 'QmitkRenderWindowWidget' is a QFrame that holds a render window
*        and some associates properties, e.g. decorations.
*        Decorations are corner annotation (text and color), frame color or background color
*        and can be set using this class.
*        The 'QmitkRenderWindowWidget' is used inside a 'QmitkAbstractMultiWidget', where a map contains
*        several render window widgets to create the multi widget display.
*        This class uses a CrosshairManager, which allows to use plane geometries as crosshair.
*/
class MITKQTWIDGETS_EXPORT QmitkRenderWindowWidget : public QFrame
{
  Q_OBJECT

public:

  /**
  * \brief Construct a render-window widget.
  *
  * \param parent       Owning Qt parent. Must not be null.
  * \param widgetName   Canonical name registered with the rendering manager
  *                     (e.g. 'stdmulti.axial' for StdMulti, or 'mxn__widget0'
  *                     for MxN; the editor that owns this widget chooses the
  *                     convention). Must not be empty.
  * \param dataStorage  Data storage backing the render window. Must not be null;
  *                     the widget unconditionally talks to it during 'InitializeGUI'.
  * \param viewDirection  View direction of the render window. The widget
  *                     initializes its view once, in this direction, on the
  *                     data storage's bounding geometry.
  *
  *   Defaults intentionally not provided: the widget is unusable without a
  *   non-null data storage and a non-empty name. Earlier versions defaulted
  *   all three parameters; that hid construction errors at the call site.
  */
  QmitkRenderWindowWidget(
    QWidget* parent,
    const QString& widgetName,
    mitk::DataStorage* dataStorage,
    mitk::AnatomicalPlane viewDirection);

  ~QmitkRenderWindowWidget() override;

  void SetDataStorage(mitk::DataStorage* dataStorage);

  const QString& GetWidgetName() const { return m_WidgetName; };
  QmitkRenderWindow* GetRenderWindow() const { return m_RenderWindow; };

  /**
  * \brief Optional human-readable display label.
  *
  *   Persisted as the optional `name` field of the corresponding window leaf
  *   in the layout document (version 2.0 or 3.0); empty when the layout omits that field. Pure
  *   metadata: not used for routing, addressing, persisted-state keying, or
  *   REST URL construction (those all use the bare widget id, derivable from
  *   `GetWidgetName` via the editor-prefix strip).
  */
  const QString& GetDisplayName() const { return m_DisplayName; };

  /**
  * \brief Set the window's display name (its role in the layout; empty for
  *        none). Emits 'DisplayNameChanged' when the name changes.
  */
  void SetDisplayName(const QString& displayName);

  mitk::SliceNavigationController* GetSliceNavigationController() const;

  void RequestUpdate();
  void ForceImmediateUpdate();

  void AddUtilityWidget(QWidget* utilityWidget);
  QmitkRenderWindowUtilityWidget* GetUtilityWidget();
  const QmitkRenderWindowUtilityWidget* GetUtilityWidget() const;

  /**
  * \brief Auto-hide mode for the utility widget: instead of occupying a
  *        layout row, it floats over the render window's top edge and is
  *        shown/hidden via 'ShowUtilityWidget' (typically on pointer
  *        proximity), so revealing it never resizes the render window.
  */
  void SetUtilityWidgetAutoHide(bool autoHide);

  /** \brief Reveal/collapse the utility widget while in auto-hide mode. */
  void ShowUtilityWidget(bool show);

  void SetGradientBackgroundColors(const mitk::Color& upper, const mitk::Color& lower);
  void ShowGradientBackground(bool enable);
  std::pair<mitk::Color, mitk::Color> GetGradientBackgroundColors() const { return m_GradientBackgroundColors; };
  bool IsGradientBackgroundOn() const;

  void SetDecorationColor(const mitk::Color& color);
  mitk::Color GetDecorationColor() const { return m_DecorationColor; };

  void ShowColoredRectangle(bool show);
  bool IsColoredRectangleVisible() const;

  void ShowCornerAnnotation(bool show);
  bool IsCornerAnnotationVisible() const;
  void SetCornerAnnotationText(const std::string& cornerAnnotation);
  std::string GetCornerAnnotationText() const;

  bool IsRenderWindowMenuActivated() const;

  void SetCrosshairVisibility(bool visible);
  bool GetCrosshairVisibility();
  void SetCrosshairGap(unsigned int gapSize);

  void EnableCrosshair();
  void DisableCrosshair();

  /**
  * \brief Sets the point the crosshair marks.
  *
  *   The widget never moves the point by itself, neither on a slice change nor on a new
  *   geometry: the editor that shows the crosshair owns it and sets it here.
  */
  void SetCrosshairPosition(const mitk::Point3D& newPosition);
  mitk::Point3D GetCrosshairPosition() const;

public Q_SLOTS:

  /**
  * \brief "Align view to image": re-initializes the window to its renderer's interaction
  *        reference geometry without fitting the camera; the selected time step is kept.
  *
  *   Which slice the window shows afterwards is up to the editor that owns it, which keeps
  *   its slice position across such a re-initialization.
  */
  void OnResetGeometry();

Q_SIGNALS:

  /** \brief The display name changed; 'displayName' is the new one, empty for none. */
  void DisplayNameChanged(const QString& displayName);

protected:

  void resizeEvent(QResizeEvent* event) override;

private:

  void InitializeGUI(mitk::AnatomicalPlane viewDirection);
  void InitializeDecorations();
  void ResetGeometry(const mitk::TimeGeometry* referenceGeometry);
  void UpdateUtilityWidgetGeometry();

  QString m_WidgetName;
  QString m_DisplayName;
  QVBoxLayout* m_Layout;
  QWidget* m_UtilityWidget = nullptr;
  bool m_UtilityWidgetAutoHide = false;
  QGraphicsOpacityEffect* m_UtilityWidgetOpacity = nullptr;
  QPropertyAnimation* m_UtilityWidgetReveal = nullptr;

  mitk::DataStorage* m_DataStorage;

  QmitkRenderWindow* m_RenderWindow;

  mitk::CrosshairManager::Pointer m_CrosshairManager;

  std::pair<mitk::Color, mitk::Color> m_GradientBackgroundColors;
  mitk::Color m_DecorationColor;
  vtkSmartPointer<vtkCornerAnnotation> m_CornerAnnotation;

};

#endif
