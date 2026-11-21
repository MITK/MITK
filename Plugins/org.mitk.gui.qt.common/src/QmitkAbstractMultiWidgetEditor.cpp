/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkAbstractMultiWidgetEditor.h"

// mitk qt widgets module
#include <QmitkAbstractMultiWidget.h>
#include <QmitkRenderWindowWidget.h>

// mitk gui qt common plugin
#include "QmitkMultiWidgetDecorationManager.h"

#include <mitkCoreServices.h>
#include <mitkExceptionMacro.h>
#include <mitkGlobalPosition.h>
#include <mitkIPreferencesService.h>
#include <mitkIPreferences.h>
#include <mitkRenderingManager.h>

// berry
#include <berryIWorkbenchPartConstants.h>

#include <algorithm>

namespace
{
  /** The scope/id rule of QmitkAbstractMultiWidget::CheckSelectedPositionArguments for the
   *  Global scope, for an editor that has no multi widget to ask. */
  void CheckGlobalScopeArguments(const QString& id)
  {
    if (!id.isEmpty())
    {
      mitkThrow() << "A selected position names the window '" << id.toStdString() << "' for a scope other than Window.";
    }
  }

  mitk::IPreferences* GetPreferences()
  {
    mitk::CoreServicePointer<mitk::IPreferencesService> prefsService(mitk::CoreServices::GetPreferencesService());
    return prefsService->GetSystemPreferences()->Node("org.mitk.editors");
  }

  void ApplyConstrainedPanningZooming()
  {
    const auto* prefs = ::GetPreferences();
    const bool constrain = prefs->GetBool("Use constrained zooming and panning", true);
    mitk::RenderingManager::GetInstance()->SetConstrainedPanningZooming(constrain);
  }

  void ApplyAnimationFrameRate()
  {
    const auto* prefs = ::GetPreferences();
    // Only a hand-edited preference can be out of range: the preference page offers at most 60.
    const int framesPerSecond = std::min(prefs->GetInt("animation frame rate", 60), 60);

    if (0 < framesPerSecond)
      mitk::RenderingManager::GetInstance()->SetAnimationFrameRate(static_cast<unsigned int>(framesPerSecond));
  }
}

const QString QmitkAbstractMultiWidgetEditor::EDITOR_ID = "org.mitk.editors.abstractmultiwidget";

struct QmitkAbstractMultiWidgetEditor::Impl final
{
  Impl();
  ~Impl();

  void OnPreferencesChanged(const mitk::IPreferences* preferences);

  QmitkAbstractMultiWidget* m_MultiWidget;
  std::unique_ptr<QmitkMultiWidgetDecorationManager> m_MultiWidgetDecorationManager;
};

QmitkAbstractMultiWidgetEditor::Impl::Impl()
  : m_MultiWidget(nullptr)
{
  auto prefs = ::GetPreferences();

  if (prefs != nullptr)
  {
    prefs->OnChanged.AddListener(mitk::MessageDelegate1<Impl, const mitk::IPreferences*>(this, &Impl::OnPreferencesChanged));
    ApplyConstrainedPanningZooming();
    ApplyAnimationFrameRate();
  }
}

QmitkAbstractMultiWidgetEditor::Impl::~Impl()
{
  auto prefs = ::GetPreferences();

  if (prefs != nullptr)
    prefs->OnChanged.RemoveListener(mitk::MessageDelegate1<Impl, const mitk::IPreferences*>(this, &Impl::OnPreferencesChanged));
}

void QmitkAbstractMultiWidgetEditor::Impl::OnPreferencesChanged(const mitk::IPreferences* /*preferences*/)
{
  ApplyConstrainedPanningZooming();
  ApplyAnimationFrameRate();
  mitk::RenderingManager::GetInstance()->RequestUpdateAll(mitk::RenderingManager::REQUEST_UPDATE_2DWINDOWS);
}

QmitkAbstractMultiWidgetEditor::QmitkAbstractMultiWidgetEditor()
  : m_Impl(std::make_unique<Impl>())
{
}

QmitkAbstractMultiWidgetEditor::~QmitkAbstractMultiWidgetEditor() {}

QmitkRenderWindow* QmitkAbstractMultiWidgetEditor::GetActiveQmitkRenderWindow() const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr != multiWidget)
  {
    auto activeRenderWindowWidget = multiWidget->GetActiveRenderWindowWidget();
    if (nullptr != activeRenderWindowWidget)
    {
      return activeRenderWindowWidget->GetRenderWindow();
    }
  }

  return nullptr;
}

QHash<QString, QmitkRenderWindow*> QmitkAbstractMultiWidgetEditor::GetQmitkRenderWindows() const
{
  QHash<QString, QmitkRenderWindow*> result;
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return result;
  }

  result = multiWidget->GetRenderWindows();
  return result;
}

QmitkRenderWindow* QmitkAbstractMultiWidgetEditor::GetQmitkRenderWindow(const QString& id) const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return nullptr;
  }

  return multiWidget->GetRenderWindow(id);
}

QmitkRenderWindow* QmitkAbstractMultiWidgetEditor::GetQmitkRenderWindow(const mitk::AnatomicalPlane& orientation) const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return nullptr;
  }

  return multiWidget->GetRenderWindow(orientation);
}

void QmitkAbstractMultiWidgetEditor::InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera)
{
  const auto& multiWidget = this->GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return;
  }

  multiWidget->InitializeViews(geometry, resetCamera);
}

void QmitkAbstractMultiWidgetEditor::SetInteractionReferenceGeometry(const mitk::TimeGeometry* referenceGeometry)
{
  const auto& multiWidget = this->GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return;
  }

  multiWidget->SetInteractionReferenceGeometry(referenceGeometry);
}

bool QmitkAbstractMultiWidgetEditor::HasCoupledRenderWindows() const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return false;
  }

  return multiWidget->HasCoupledRenderWindows();
}

mitk::Point3D QmitkAbstractMultiWidgetEditor::GetSelectedPosition(mitk::SelectedPositionScope scope,
                                                                 const QString& id) const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    // The global position needs no window, so the editor serves it before its widget exists.
    if (mitk::SelectedPositionScope::Global == scope)
    {
      CheckGlobalScopeArguments(id);
      return mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCursor();
    }
    mitkThrowException(mitk::NoRenderWindowException) << "The editor has no multi widget to read a selected position from.";
  }

  return multiWidget->GetSelectedPosition(scope, id);
}

void QmitkAbstractMultiWidgetEditor::SetSelectedPosition(const mitk::Point3D& pos,
                                                         mitk::SelectedPositionScope scope,
                                                         const QString& id)
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    if (mitk::SelectedPositionScope::Global == scope)
    {
      CheckGlobalScopeArguments(id);
      mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(pos, pos);
      return;
    }
    mitkThrowException(mitk::NoRenderWindowException) << "The editor has no multi widget to set a selected position in.";
  }

  multiWidget->SetSelectedPosition(pos, scope, id);
}

void QmitkAbstractMultiWidgetEditor::EnableDecorations(bool enable, const QStringList& decorations)
{
  // The manager exists only once a multi widget has been set; an editor can
  // fail to create its widget and stay without one.
  if (nullptr != m_Impl->m_MultiWidgetDecorationManager)
  {
    m_Impl->m_MultiWidgetDecorationManager->ShowDecorations(enable, decorations);
  }
}

bool QmitkAbstractMultiWidgetEditor::IsDecorationEnabled(const QString& decoration) const
{
  return nullptr != m_Impl->m_MultiWidgetDecorationManager
    && m_Impl->m_MultiWidgetDecorationManager->IsDecorationVisible(decoration);
}

QStringList QmitkAbstractMultiWidgetEditor::GetDecorations() const
{
  return nullptr != m_Impl->m_MultiWidgetDecorationManager
    ? m_Impl->m_MultiWidgetDecorationManager->GetDecorations()
    : QStringList();
}

QmitkRenderWindow* QmitkAbstractMultiWidgetEditor::GetQmitkRenderWindowByIndex(int index) const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return nullptr;
  }

  QString renderWindowName = multiWidget->GetNameFromIndex(index);
  return multiWidget->GetRenderWindow(renderWindowName);
}

QmitkRenderWindow* QmitkAbstractMultiWidgetEditor::GetQmitkRenderWindowByIndex(int row, int column) const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return nullptr;
  }

  QString renderWindowName = multiWidget->GetNameFromIndex(row, column);
  return multiWidget->GetRenderWindow(renderWindowName);
}

void QmitkAbstractMultiWidgetEditor::SetMultiWidget(QmitkAbstractMultiWidget* multiWidget)
{
  m_Impl->m_MultiWidget = multiWidget;
  m_Impl->m_MultiWidgetDecorationManager.reset(new QmitkMultiWidgetDecorationManager(multiWidget));
}

QmitkAbstractMultiWidget* QmitkAbstractMultiWidgetEditor::GetMultiWidget() const
{
  return m_Impl->m_MultiWidget;
}

int QmitkAbstractMultiWidgetEditor::GetRowCount() const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return 0;
  }

  return multiWidget->GetRowCount();
}

int QmitkAbstractMultiWidgetEditor::GetColumnCount() const
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr == multiWidget)
  {
    return 0;
  }

  return multiWidget->GetColumnCount();
}

void QmitkAbstractMultiWidgetEditor::OnLayoutSet(int row, int column)
{
  const auto& multiWidget = GetMultiWidget();
  if (nullptr != multiWidget)
  {
    multiWidget->SetLayout(row, column);
    FirePropertyChange(berry::IWorkbenchPartConstants::PROP_INPUT);
  }
}

 void QmitkAbstractMultiWidgetEditor::OnSynchronize(bool synchronized)
 {
   const auto& multiWidget = GetMultiWidget();
   if (nullptr != multiWidget)
   {
     multiWidget->Synchronize(synchronized);
   }
 }

 void QmitkAbstractMultiWidgetEditor::OnInteractionSchemeChanged(mitk::InteractionSchemeSwitcher::InteractionScheme scheme)
 {
   const auto& multiWidget = GetMultiWidget();
   if (nullptr != multiWidget)
   {
     multiWidget->SetInteractionScheme(scheme);
   }
 }

 QmitkMultiWidgetDecorationManager* QmitkAbstractMultiWidgetEditor::GetDecorationManager() const
 {
   return m_Impl->m_MultiWidgetDecorationManager.get();
 }
