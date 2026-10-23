/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "org_mitk_matchpoint_core_helper_Activator.h"

#include "MatchPointBrowserPreferencesPage.h"

#include <mitkMAPAlgorithmCatalog.h>
#include <mitkMatchPointCoreHelperPluginConfig.h>

#include <QmitkIconTheme.h>
#include <QmitkNodeDescriptorManager.h>
#include <mitkNodePredicateDataType.h>

#include <usModuleInitialization.h>

#if MITK_HAS_RESTAPI
#include "QmitkRegistrationRestRoutes.h"

#include <mitkIRestServerService.h>
#include <mitkLog.h>

#include <usModule.h>
#include <usModuleContext.h>
#include <usModuleRegistry.h>
#endif

US_INITIALIZE_MODULE

ctkPluginContext* org_mitk_matchpoint_core_helper_Activator::m_Context = nullptr;
org_mitk_matchpoint_core_helper_Activator*
org_mitk_matchpoint_core_helper_Activator::m_Instance = nullptr;

org_mitk_matchpoint_core_helper_Activator::org_mitk_matchpoint_core_helper_Activator()
{
    m_Instance = this;
}

org_mitk_matchpoint_core_helper_Activator::~org_mitk_matchpoint_core_helper_Activator()
{
    m_Instance = nullptr;
}

void org_mitk_matchpoint_core_helper_Activator::start(ctkPluginContext* context)
{
    BERRY_REGISTER_EXTENSION_CLASS(MatchPointBrowserPreferencesPage, context)

        this->m_Context = context;

    QmitkNodeDescriptorManager* manager = QmitkNodeDescriptorManager::GetInstance();

    mitk::NodePredicateDataType::Pointer isMITKRegistrationWrapper =
        mitk::NodePredicateDataType::New("MAPRegistrationWrapper");
    auto desc = new QmitkNodeDescriptor(QObject::tr("MAPRegistrationWrapper"),
      QmitkIconTheme::GetIcon(QStringLiteral(":/QmitkMatchPointCore/MAPRegData.svg")), isMITKRegistrationWrapper, manager);

    manager->AddDescriptor(desc);

    m_AlgorithmCatalog = std::make_unique<mitk::MAPAlgorithmCatalog>();

#if MITK_HAS_RESTAPI
    // The REST server loads with the application's modules, before any plugin.
    auto* mitkContext = us::ModuleRegistry::GetModule(1)->GetModuleContext();
    const auto reference = mitkContext->GetServiceReference<mitk::IRestServerService>();
    m_RestServer = reference ? mitkContext->GetService(reference) : nullptr;

    if (m_RestServer != nullptr)
    {
      try
      {
        m_EvaluationCleanup = std::make_shared<QmitkRegistrationEvaluationCleanup>();

        for (const auto& route : CreateRegistrationRoutes(m_RestServer, m_EvaluationCleanup))
          m_RestRoutes.push_back(m_RestServer->AddRoute(route));
      }
      catch (const mitk::Exception& e)
      {
        MITK_ERROR << "Cannot offer the registration REST endpoints: " << e.GetDescription();
      }
    }
#endif
}

void org_mitk_matchpoint_core_helper_Activator::stop(ctkPluginContext* context)
{
    Q_UNUSED(context)

#if MITK_HAS_RESTAPI
    // The routes use the catalogue, so they go first.
    if (m_RestServer != nullptr)
    {
      for (const auto id : m_RestRoutes)
        m_RestServer->RemoveRoute(id);
    }

    m_RestRoutes.clear();
    m_RestServer = nullptr;

    // Detaches from the data storage here, unless a request that still runs holds the routes' share.
    m_EvaluationCleanup.reset();
#endif

    m_AlgorithmCatalog.reset();

        this->m_Context = nullptr;
}

ctkPluginContext* org_mitk_matchpoint_core_helper_Activator::getContext()
{
    return m_Context;
}

org_mitk_matchpoint_core_helper_Activator*
org_mitk_matchpoint_core_helper_Activator::getDefault()
{
    return m_Instance;
}

mitk::MAPAlgorithmCatalog* org_mitk_matchpoint_core_helper_Activator::GetAlgorithmCatalog()
{
    return nullptr != m_Instance ? m_Instance->m_AlgorithmCatalog.get() : nullptr;
}
