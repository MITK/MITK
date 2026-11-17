/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkSliceNavigationListener.h"

#include <mitkGlobalPosition.h>
#include <mitkRenderingManager.h>
#include <mitkTimeNavigationController.h>

#include <itkCommand.h>

#include <QTimer>

QmitkSliceNavigationListener::QmitkSliceNavigationListener()
  : m_PendingGlobalPositionChange(false),
    m_GlobalPositionObserverTag(0),
    m_TimeObserverTag(0)
{
  auto* renderingManager = mitk::RenderingManager::GetInstance();
  const auto* globalPosition = renderingManager->GetGlobalPosition();
  auto* timeNavigationController = renderingManager->GetTimeNavigationController();

  m_CurrentCutPoint = globalPosition->GetCutPoint();
  m_CurrentSelectedPosition = globalPosition->GetCursor();
  m_CurrentSelectedTimePoint = timeNavigationController->GetSelectedTimePoint();

  auto positionCommand = itk::SimpleMemberCommand<QmitkSliceNavigationListener>::New();
  positionCommand->SetCallbackFunction(this, &QmitkSliceNavigationListener::OnGlobalPositionChanged);
  m_GlobalPositionObserverTag = renderingManager->GetGlobalPosition()->AddObserver(itk::ModifiedEvent(), positionCommand);

  auto timeCommand = itk::MemberCommand<QmitkSliceNavigationListener>::New();
  timeCommand->SetCallbackFunction(this, &QmitkSliceNavigationListener::OnTimeChanged);
  m_TimeObserverTag = timeNavigationController->AddObserver(mitk::TimeNavigationController::TimeEvent(0), timeCommand);
}

QmitkSliceNavigationListener::~QmitkSliceNavigationListener()
{
  auto* renderingManager = mitk::RenderingManager::GetInstance();
  renderingManager->GetGlobalPosition()->RemoveObserver(m_GlobalPositionObserverTag);
  renderingManager->GetTimeNavigationController()->RemoveObserver(m_TimeObserverTag);
}

mitk::TimePointType QmitkSliceNavigationListener::GetCurrentSelectedTimePoint() const
{
  return m_CurrentSelectedTimePoint;
}

mitk::Point3D QmitkSliceNavigationListener::GetCurrentSelectedPosition() const
{
  return m_CurrentSelectedPosition;
}

mitk::Point3D QmitkSliceNavigationListener::GetCurrentCutPoint() const
{
  return m_CurrentCutPoint;
}

void QmitkSliceNavigationListener::OnGlobalPositionChanged()
{
  // Editors follow a change of the global position in its observers; reading it after the
  // current event is done lets readers see what all windows show, once per change.
  if (!m_PendingGlobalPositionChange)
  {
    m_PendingGlobalPositionChange = true;
    QTimer::singleShot(0, this, &QmitkSliceNavigationListener::OnGlobalPositionChangedDelayed);
  }
}

void QmitkSliceNavigationListener::OnGlobalPositionChangedDelayed()
{
  m_PendingGlobalPositionChange = false;

  const auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  const auto cutPoint = globalPosition->GetCutPoint();
  const auto cursor = globalPosition->GetCursor();

  if (cutPoint != m_CurrentCutPoint)
  {
    m_CurrentCutPoint = cutPoint;
    emit SliceChanged();
  }

  if (cursor != m_CurrentSelectedPosition)
  {
    m_CurrentSelectedPosition = cursor;
    emit SelectedPositionChanged(cursor);
  }
}

void QmitkSliceNavigationListener::OnTimeChanged(itk::Object* sender, const itk::EventObject& e)
{
  if (!dynamic_cast<const mitk::TimeNavigationController::TimeEvent*>(&e))
  {
    return;
  }

  const auto* timeNavigationController = dynamic_cast<mitk::TimeNavigationController*>(sender);
  if (nullptr == timeNavigationController)
  {
    return;
  }

  const mitk::TimePointType newSelectedTimePoint = timeNavigationController->GetSelectedTimePoint();
  if (newSelectedTimePoint != m_CurrentSelectedTimePoint)
  {
    m_CurrentSelectedTimePoint = newSelectedTimePoint;
    emit SliceChanged();
    emit SelectedTimePointChanged(newSelectedTimePoint);
  }
}

void QmitkSliceNavigationListener::RenderWindowPartActivated(mitk::IRenderWindowPart*)
{
}

void QmitkSliceNavigationListener::RenderWindowPartDeactivated(mitk::IRenderWindowPart*)
{
}

void QmitkSliceNavigationListener::RenderWindowPartInputChanged(mitk::IRenderWindowPart*)
{
}
