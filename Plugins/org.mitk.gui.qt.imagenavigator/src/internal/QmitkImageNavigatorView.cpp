/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkImageNavigatorView.h"
#include <ui_QmitkImageNavigatorView.h>

#include <QmitkStepperAdapter.h>

#include <mitkGlobalPosition.h>
#include <mitkPlaneGeometry.h>
#include <mitkRenderingManager.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStepper.h>
#include <mitkTimeGeometry.h>
#include <mitkTimeNavigationController.h>

#include <berryConstants.h>

#include <itkCommand.h>

#include <algorithm>

const std::string QmitkImageNavigatorView::VIEW_ID = "org.mitk.views.imagenavigator";

namespace
{
  /** The slice 'controller' shows for 'cutPoint': the nearest one, clamped to its stack. */
  unsigned int ProjectedSlice(mitk::SliceNavigationController* controller, const mitk::Point3D& cutPoint)
  {
    const auto steps = controller->GetStepper()->GetSteps();
    const auto slice = mitk::SliceNavigationHelper::SelectSliceByPoint(controller->GetCreatedWorldGeometry(), cutPoint);
    return 0 == steps ? 0 : std::min(slice, steps - 1);
  }

  void SetBorderColor(QDoubleSpinBox* spinBox, const QString& hexColor)
  {
    spinBox->setStyleSheet(QString("border: 2px solid ") + hexColor + ";");
  }
}

QmitkImageNavigatorView::QmitkImageNavigatorView()
  : m_Ui(std::make_unique<Ui::QmitkImageNavigatorView>()),
    m_Sliders(),
    m_CoordinateSpinBoxes(),
    m_TimeStepperAdapter(nullptr),
    m_Parent(nullptr),
    m_Observing(false),
    m_GlobalPositionObserverTag(0),
    m_ViewGeometryObserverTag(0),
    m_TimeObserverTag(0),
    m_ShowingGlobalPosition(false)
{
}

QmitkImageNavigatorView::~QmitkImageNavigatorView()
{
  this->StopObservingGlobalState();
}

void QmitkImageNavigatorView::CreateQtPartControl(QWidget *parent)
{
  using Self = QmitkImageNavigatorView;

  m_Parent = parent;
  m_Ui->setupUi(parent);

  m_Sliders = {{
    { mitk::AnatomicalPlane::Axial, m_Ui->axialLabel, m_Ui->axialSliceNavWidget, nullptr, nullptr, 0 },
    { mitk::AnatomicalPlane::Sagittal, m_Ui->sagittalLabel, m_Ui->sagittalSliceNavWidget, nullptr, nullptr, 0 },
    { mitk::AnatomicalPlane::Coronal, m_Ui->coronalLabel, m_Ui->coronalSliceNavWidget, nullptr, nullptr, 0 }
  }};

  // Each slider runs on a controller of its own, which creates the slices a default window of
  // that orientation would show; no render window is involved.
  for (auto& slider : m_Sliders)
  {
    slider.Controller = mitk::SliceNavigationController::New();
    slider.Controller->SetDefaultViewDirection(slider.ViewDirection);
    slider.StepperAdapter = new QmitkStepperAdapter(slider.SliceNavWidget, slider.Controller->GetStepper());
  }

  m_CoordinateSpinBoxes = { m_Ui->xWorldCoordSpinBox, m_Ui->yWorldCoordSpinBox, m_Ui->zWorldCoordSpinBox };

  // The boxes keep the colours of the planes they are normal to: sagittal, coronal, axial.
  SetBorderColor(m_Ui->xWorldCoordSpinBox, "#00B000");
  SetBorderColor(m_Ui->yWorldCoordSpinBox, "#0080FF");
  SetBorderColor(m_Ui->zWorldCoordSpinBox, "#C00000");

  for (auto* spinBox : m_CoordinateSpinBoxes)
    connect(spinBox, &QDoubleSpinBox::valueChanged, this, &Self::OnCoordValueChanged);

  auto timeController = mitk::RenderingManager::GetInstance()->GetTimeNavigationController();

  if (m_TimeStepperAdapter)
    m_TimeStepperAdapter->deleteLater();

  m_TimeStepperAdapter = new QmitkStepperAdapter(m_Ui->timeSliceNavWidget, timeController->GetStepper());

  m_Ui->timeSliceNavWidget->setEnabled(true);
  m_Ui->timeLabel->setEnabled(true);

  this->ObserveGlobalState();
  this->OnGeometryChanged();
}

void QmitkImageNavigatorView::SetFocus()
{
  m_Ui->xWorldCoordSpinBox->setFocus();
}

int QmitkImageNavigatorView::GetSizeFlags(bool width)
{
  return !width
    ? berry::Constants::MIN | berry::Constants::MAX | berry::Constants::FILL
    : 0;
}

int QmitkImageNavigatorView::ComputePreferredSize(bool width, int, int, int preferredResult)
{
  return width
    ? preferredResult
    : 200;
}

void QmitkImageNavigatorView::ObserveGlobalState()
{
  if (m_Observing)
    return;

  auto* renderingManager = mitk::RenderingManager::GetInstance();

  auto positionCommand = itk::SimpleMemberCommand<QmitkImageNavigatorView>::New();
  positionCommand->SetCallbackFunction(this, &QmitkImageNavigatorView::OnGlobalPositionChanged);
  m_GlobalPositionObserverTag = renderingManager->GetGlobalPosition()->AddObserver(itk::ModifiedEvent(), positionCommand);

  auto geometryCommand = itk::SimpleMemberCommand<QmitkImageNavigatorView>::New();
  geometryCommand->SetCallbackFunction(this, &QmitkImageNavigatorView::OnGeometryChanged);
  m_ViewGeometryObserverTag = renderingManager->AddObserver(mitk::ViewGeometryChangedEvent(), geometryCommand);

  auto timeCommand = itk::SimpleMemberCommand<QmitkImageNavigatorView>::New();
  timeCommand->SetCallbackFunction(this, &QmitkImageNavigatorView::OnGeometryChanged);
  m_TimeObserverTag = renderingManager->GetTimeNavigationController()->AddObserver(
    mitk::TimeNavigationController::TimeEvent(0), timeCommand);

  for (std::size_t i = 0; i < m_Sliders.size(); ++i)
  {
    auto sliderCommand = itk::FunctionCommand::New();
    sliderCommand->SetCallback([this, i](const itk::EventObject&) { this->OnSliderMoved(i); });
    m_Sliders[i].StepperObserverTag =
      m_Sliders[i].Controller->GetStepper()->AddObserver(itk::ModifiedEvent(), sliderCommand);
  }

  m_Observing = true;
}

void QmitkImageNavigatorView::StopObservingGlobalState()
{
  if (!m_Observing)
    return;

  auto* renderingManager = mitk::RenderingManager::GetInstance();
  renderingManager->GetGlobalPosition()->RemoveObserver(m_GlobalPositionObserverTag);
  renderingManager->RemoveObserver(m_ViewGeometryObserverTag);
  renderingManager->GetTimeNavigationController()->RemoveObserver(m_TimeObserverTag);

  for (auto& slider : m_Sliders)
    slider.Controller->GetStepper()->RemoveObserver(slider.StepperObserverTag);

  m_Observing = false;
}

void QmitkImageNavigatorView::OnGeometryChanged()
{
  const auto* timeNavigationController = mitk::RenderingManager::GetInstance()->GetTimeNavigationController();
  this->SetVisibilityOfTimeSlider(timeNavigationController->GetStepper()->GetSteps());

  const auto* timeGeometry = timeNavigationController->GetInputWorldTimeGeometry();
  const bool hasGeometry = nullptr != timeGeometry && 0 != timeGeometry->CountTimeSteps();
  m_Parent->setEnabled(hasGeometry);

  if (!hasGeometry)
    return;

  const mitk::BaseGeometry::ConstPointer geometry = timeGeometry->GetGeometryForTimeStep(
    timeGeometry->TimePointToClampedTimeStep(timeNavigationController->GetSelectedTimePoint()));

  if (geometry.IsNull())
    return;

  const bool wasShowing = m_ShowingGlobalPosition;
  m_ShowingGlobalPosition = true;

  for (auto& slider : m_Sliders)
  {
    slider.Controller->SetInputWorldTimeGeometry(timeGeometry);
    slider.Controller->SetViewDirectionToDefault();
    slider.Controller->Update();

    if (const auto* sliceGeometry = slider.Controller->GetCurrentGeometry3D(); nullptr != sliceGeometry)
    {
      slider.SliceNavWidget->SetInverseDirection(
        mitk::SliceNavigationHelper::IsSliceIndexInverted(geometry, sliceGeometry, slider.ViewDirection));
    }
  }

  m_ShowingGlobalPosition = wasShowing;

  auto bounds = geometry->GetBounds();

  auto indexCornerPts = std::make_pair(
    mitk::Point3D(bounds[0], bounds[2], bounds[4]),
    mitk::Point3D(bounds[1], bounds[3], bounds[5])
  );

  if (!geometry->GetImageGeometry())
  {
    indexCornerPts.first += mitk::Vector3D(0.5);
    indexCornerPts.second -= mitk::Vector3D(0.5);
  }

  std::pair<mitk::Point3D, mitk::Point3D> worldCornerPts;
  geometry->IndexToWorld(indexCornerPts.first, worldCornerPts.first);
  geometry->IndexToWorld(indexCornerPts.second, worldCornerPts.second);

  for (size_t i = 0; i < 3; ++i)
  {
    m_CoordinateSpinBoxes[i]->blockSignals(true);
    m_CoordinateSpinBoxes[i]->setMinimum(std::min(worldCornerPts.first[i], worldCornerPts.second[i]));
    m_CoordinateSpinBoxes[i]->setMaximum(std::max(worldCornerPts.first[i], worldCornerPts.second[i]));
    m_CoordinateSpinBoxes[i]->blockSignals(false);
  }

  this->OnGlobalPositionChanged();
}

void QmitkImageNavigatorView::OnGlobalPositionChanged()
{
  const auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  const auto cutPoint = globalPosition->GetCutPoint();
  const auto cursor = globalPosition->GetCursor();

  // Showing the cut point as a slider index must not write it back, which would snap the
  // application's position to this panel's slices.
  const bool wasShowing = m_ShowingGlobalPosition;
  m_ShowingGlobalPosition = true;

  for (auto& slider : m_Sliders)
  {
    if (nullptr != slider.Controller->GetCreatedWorldGeometry())
      slider.Controller->GetStepper()->SetPos(ProjectedSlice(slider.Controller, cutPoint));
  }

  for (size_t i = 0; i < 3; ++i)
  {
    m_CoordinateSpinBoxes[i]->blockSignals(true);
    m_CoordinateSpinBoxes[i]->setValue(cursor[i]);
    m_CoordinateSpinBoxes[i]->blockSignals(false);
  }

  m_ShowingGlobalPosition = wasShowing;
}

void QmitkImageNavigatorView::OnSliderMoved(std::size_t sliderIndex)
{
  if (m_ShowingGlobalPosition)
    return;

  auto* controller = m_Sliders[sliderIndex].Controller.GetPointer();
  const auto* slicedGeometry = dynamic_cast<const mitk::SlicedGeometry3D*>(controller->GetCurrentGeometry3D());
  if (nullptr == slicedGeometry)
    return;

  auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  const auto oldCutPoint = globalPosition->GetCutPoint();
  const auto shownForCutPoint = ProjectedSlice(controller, oldCutPoint);

  if (controller->GetStepper()->GetPos() == shownForCutPoint)
    return;

  const auto* oldPlane = slicedGeometry->GetPlaneGeometry(shownForCutPoint);
  const auto* newPlane = controller->GetCurrentPlaneGeometry();
  if (nullptr == oldPlane || nullptr == newPlane)
    return;

  // The cut point moves along the slider's normal onto the chosen slice; the cursor moves along
  // if it lay in the slice shown before.
  const auto newCutPoint = newPlane->ProjectPointOntoPlane(oldCutPoint);
  const auto newCursor =
    mitk::SliceNavigationHelper::DragCursor(globalPosition->GetCursor(), oldCutPoint, newCutPoint, { oldPlane });

  globalPosition->Set(newCutPoint, newCursor);
}

void QmitkImageNavigatorView::OnCoordValueChanged()
{
  mitk::Point3D position;

  for (size_t i = 0; i < 3; ++i)
    position[i] = m_CoordinateSpinBoxes[i]->value();

  mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(position, position);
}

void QmitkImageNavigatorView::SetVisibilityOfTimeSlider(mitk::TimeStepType timeSteps)
{
  bool isVisible = timeSteps > 1;

  m_Ui->timeSliceNavWidget->setVisible(isVisible);
  m_Ui->timeLabel->setVisible(isVisible);
}
