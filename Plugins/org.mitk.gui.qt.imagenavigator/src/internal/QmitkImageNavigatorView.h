/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkImageNavigatorView_h
#define QmitkImageNavigatorView_h

#include <QmitkAbstractView.h>
#include <berryISizeProvider.h>

#include <mitkAnatomicalPlanes.h>
#include <mitkSliceNavigationController.h>

#include <array>
#include <memory>

class QmitkSliceNavigationWidget;
class QmitkStepperAdapter;

class QDoubleSpinBox;
class QLabel;

namespace itk
{
  class EventObject;
}

namespace Ui
{
  class QmitkImageNavigatorView;
}

/**
 * \brief The panel of the application's global position and time.
 *
 * The axial, sagittal and coronal sliders show and move the global cut point (the slice
 * position every window in the global group shows), on the slices default windows of those
 * orientations would show for the time navigation controller's geometry. The coordinate boxes
 * show the global cursor; entering a coordinate moves cursor and cut point there, as a click
 * would. The panel works with any editor or none.
 *
 * \ingroup org_mitk_gui_qt_imagenavigator_internal
 */
class QmitkImageNavigatorView :
    public QmitkAbstractView,
    public berry::ISizeProvider
{
  Q_OBJECT

public:

  static const std::string VIEW_ID;

  QmitkImageNavigatorView();
  ~QmitkImageNavigatorView() override;

  void CreateQtPartControl(QWidget *parent) override;

  int GetSizeFlags(bool width) override;
  int ComputePreferredSize(bool width, int availableParallel, int availablePerpendicular, int preferredResult) override;

private:
  struct Slider
  {
    mitk::AnatomicalPlane ViewDirection;
    QLabel* Label;
    QmitkSliceNavigationWidget* SliceNavWidget;
    mitk::SliceNavigationController::Pointer Controller;
    QmitkStepperAdapter* StepperAdapter;
    unsigned long StepperObserverTag;
  };

  void SetFocus() override;

  void ObserveGlobalState();
  void StopObservingGlobalState();

  /** Sets the sliders up for the time navigation controller's geometry. */
  void OnGeometryChanged();
  /** Shows the global position on the sliders and in the coordinate boxes. */
  void OnGlobalPositionChanged();
  void OnSliderMoved(std::size_t sliderIndex);
  /** Moves the global position as a click would, with only coordinate 'axis' of the cursor set to 'value'. */
  void OnCoordValueChanged(std::size_t axis, double value);

  void SetVisibilityOfTimeSlider(mitk::TimeStepType timeSteps);

  std::unique_ptr<Ui::QmitkImageNavigatorView> m_Ui;
  std::array<Slider, 3> m_Sliders;
  std::array<QDoubleSpinBox*, 3> m_CoordinateSpinBoxes;

  QmitkStepperAdapter* m_TimeStepperAdapter;
  QWidget* m_Parent;

  bool m_Observing;
  unsigned long m_GlobalPositionObserverTag;
  unsigned long m_ViewGeometryObserverTag;
  unsigned long m_TimeObserverTag;

  /** True while the panel shows the global position; slider changes then are not user input. */
  bool m_ShowingGlobalPosition;
};

#endif
