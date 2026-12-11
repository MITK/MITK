/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkGuiTestingRoutes.h>

#include <mitkIRestServerService.h>
#include <mitkLog.h>

#include <usModuleActivator.h>
#include <usModuleContext.h>
#include <usServiceEvent.h>
#include <usServiceProperties.h>

#include <QCoreApplication>

#include <memory>
#include <string>

namespace mitk
{
  /**
   * Offers the GUI testing routes through the REST server of the
   * application. The server comes with another autoload module, which may
   * load before or after this one, so the server is waited for.
   */
  class GuiTestingActivator : public us::ModuleActivator
  {
  public:
    void Load(us::ModuleContext* context) override
    {
      // A native menu bar (macOS) has no widgets that the routes could list
      // and click. Takes effect for menu bars created from now on, which
      // includes the one of the main window.
      QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);

      m_Context = context;

      const auto filter = "(" + us::ServiceConstants::OBJECTCLASS() + "=" + us_service_interface_iid<IRestServerService>() + ")";
      context->AddServiceListener(this, &GuiTestingActivator::OnServerChanged, filter);

      if (const auto reference = context->GetServiceReference<IRestServerService>(); reference)
        this->AddRoutes(reference);
    }

    void Unload(us::ModuleContext* context) override
    {
      try
      {
        context->RemoveServiceListener(this, &GuiTestingActivator::OnServerChanged);
      }
      catch (const std::exception& e)
      {
        MITK_WARN << "Could not stop listening for the REST server: " << e.what();
      }

      this->RemoveRoutes();
      m_Context = nullptr;
    }

  private:
    void OnServerChanged(const us::ServiceEvent event)
    {
      const us::ServiceReference<IRestServerService> reference = event.GetServiceReference();

      if (event.GetType() == us::ServiceEvent::REGISTERED)
      {
        this->AddRoutes(reference);
      }
      else if (event.GetType() == us::ServiceEvent::UNREGISTERING && reference == m_Server)
      {
        this->RemoveRoutes();

        // The leaving server is still registered while it is unregistering.
        for (const auto& other : m_Context->GetServiceReferences<IRestServerService>())
        {
          if (other != reference)
          {
            this->AddRoutes(other);
            break;
          }
        }
      }
    }

    void AddRoutes(const us::ServiceReference<IRestServerService>& reference)
    {
      if (m_Routes != nullptr)
        return;

      auto* server = m_Context->GetService(reference);

      if (server == nullptr)
        return;

      m_Server = reference;
      m_Routes = std::make_unique<GuiTestingRoutes>(server);

      MITK_INFO << "GUI testing is available: clients of the REST API can operate every control of the application.";
    }

    void RemoveRoutes()
    {
      if (m_Routes == nullptr)
        return;

      m_Routes.reset();
      m_Context->UngetService(m_Server);
      m_Server = us::ServiceReference<IRestServerService>();
    }

    us::ModuleContext* m_Context = nullptr;
    us::ServiceReference<IRestServerService> m_Server;
    std::unique_ptr<GuiTestingRoutes> m_Routes;
  };
}

US_EXPORT_MODULE_ACTIVATOR(mitk::GuiTestingActivator)
