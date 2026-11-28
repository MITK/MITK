/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "org_mitk_gui_qt_application_Activator.h"

#include "QmitkGeneralPreferencePage.h"
#include "QmitkEditorsPreferencePage.h"
#include "QmitkToolBarsPreferencePage.h"

#include <QmitkLinkHandler.h>
#include <QmitkRegisterClasses.h>

#include "QmitkShowPreferencePageHandler.h"

#include <berryIIntroManager.h>
#include <berryIWorkbench.h>
#include <berryPlatformUI.h>

#include <mitkCoreServices.h>
#include <mitkIPreferencesService.h>

#include <usModuleInitialization.h>
#include <usGetModuleContext.h>
#include <usServiceProperties.h>

US_INITIALIZE_MODULE

namespace
{
  bool OpenPreferencePage(const QString& page)
  {
    return mitk::CoreServices::GetPreferencesService()->OpenPreferencesDialog(page.toStdString());
  }

  // The intro part comes from the plugin of the application, which is only
  // activated once the intro is shown. An intro part with pages offers an
  // invokable "bool SelectPage(const QString&)" for them.
  bool ShowWelcomeScreen(const QString& page)
  {
    if (!berry::PlatformUI::IsWorkbenchRunning())
      return false;

    auto* workbench = berry::PlatformUI::GetWorkbench();
    auto* introManager = workbench->GetIntroManager();

    if (!introManager->HasIntro())
      return false;

    auto intro = introManager->ShowIntro(workbench->GetActiveWorkbenchWindow(), false);
    auto* introObject = dynamic_cast<QObject*>(intro.GetPointer());

    if (introObject == nullptr)
      return false;

    if (page.isEmpty())
      return true;

    bool selected = false;

    return QMetaObject::invokeMethod(introObject, "SelectPage", Qt::DirectConnection,
      Q_RETURN_ARG(bool, selected), Q_ARG(QString, page)) && selected;
  }
}

namespace mitk
{
  ctkPluginContext* org_mitk_gui_qt_application_Activator::m_Context = nullptr;

  void org_mitk_gui_qt_application_Activator::start(ctkPluginContext* context)
  {
    m_Context = context;

    BERRY_REGISTER_EXTENSION_CLASS(QmitkGeneralPreferencePage, context)
    BERRY_REGISTER_EXTENSION_CLASS(QmitkEditorsPreferencePage, context)
    BERRY_REGISTER_EXTENSION_CLASS(QmitkToolBarsPreferencePage, context)
    BERRY_REGISTER_EXTENSION_CLASS(QmitkShowPreferencePageHandler, context)

    QmitkRegisterClasses();

    m_PreferencesService.reset(new QmitkPreferencesService);

    us::ServiceProperties props;
    props[us::ServiceConstants::SERVICE_RANKING()] = 10;

    auto moduleContext = us::GetModuleContext();
    moduleContext->RegisterService<mitk::IPreferencesService>(m_PreferencesService.get(), props);

    QmitkLinkHandler::AddRoute("preferences", OpenPreferencePage);
    QmitkLinkHandler::AddRoute("welcome", ShowWelcomeScreen);
  }

  void org_mitk_gui_qt_application_Activator::stop(ctkPluginContext* context)
  {
    Q_UNUSED(context)

    QmitkLinkHandler::RemoveRoute("welcome");
    QmitkLinkHandler::RemoveRoute("preferences");

    m_Context = nullptr;
  }

  ctkPluginContext* org_mitk_gui_qt_application_Activator::GetContext()
  {
    return m_Context;
  }

}
