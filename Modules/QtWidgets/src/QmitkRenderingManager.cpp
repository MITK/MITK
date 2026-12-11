/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkRenderingManager.h>

#include <mitkBaseRenderer.h>
#include <mitkGeometry3D.h>
#include <mitkSliceNavigationController.h>

#include <QApplication>
#include <QTimer>

QmitkRenderingManager::QmitkRenderingManager()
  : m_AnimationTimer(new QTimer(this)),
    m_InteractionTimer(new QTimer(this))
{
  pendingTimerCallbacks = 0;

  m_AnimationTimer->setTimerType(Qt::PreciseTimer);
  connect(m_AnimationTimer, &QTimer::timeout, this, [this]() { this->ExecuteAnimationFrame(); });

  // Bridges the steps of a quick spin of the wheel, which come a few ms apart. Single notches come
  // a quarter to a whole second apart; bridging those would hold back every full frame as long.
  m_InteractionTimer->setSingleShot(true);
  m_InteractionTimer->setInterval(std::chrono::milliseconds(200));
  connect(m_InteractionTimer, &QTimer::timeout, this, [this]() { this->EndInteraction(); });
}

void QmitkRenderingManager::DoMonitorRendering()
{
}

void QmitkRenderingManager::DoFinishAbortRendering()
{
}

QmitkRenderingManager::~QmitkRenderingManager()
{
}

void QmitkRenderingManager::GenerateRenderingRequestEvent()
{
  QApplication::postEvent(this, new QmitkRenderingRequestEvent);
}

void QmitkRenderingManager::StartOrResetTimer()
{
  QTimer::singleShot(200, this, SLOT(TimerCallback()));
  pendingTimerCallbacks++;
}

void QmitkRenderingManager::TimerCallback()
{
  if (!--pendingTimerCallbacks)
    this->ExecutePendingHighResRenderingRequest();
}

void QmitkRenderingManager::StartAnimationTimer(std::chrono::milliseconds interval)
{
  m_AnimationTimer->start(interval);
}

void QmitkRenderingManager::StopAnimationTimer()
{
  m_AnimationTimer->stop();
}

bool QmitkRenderingManager::RestartInteractionTimer()
{
  m_InteractionTimer->start();
  return m_InteractionTimer->isActive();
}

bool QmitkRenderingManager::event(QEvent *event)
{
  if (event->type() == (QEvent::Type)QmitkRenderingRequestEvent::RenderingRequest)
  {
    // Directly process all pending rendering requests
    this->ExecutePendingRequests();
    return true;
  }

  return false;
}
