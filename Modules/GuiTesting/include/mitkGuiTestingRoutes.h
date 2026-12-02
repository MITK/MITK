/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkGuiTestingRoutes_h
#define mitkGuiTestingRoutes_h

#include <MitkGuiTestingExports.h>

#include <mitkIRestServerService.h>

#include <memory>
#include <vector>

namespace mitk
{
  /**
   * \brief The routes below /api/v1/gui, through which a client operates the
   *        widgets of the application like a user, for tests.
   *
   * GET /gui/state and GET /gui/widgets describe the application as text,
   * with an id for every widget. The POST routes act on a widget, wait until
   * the application has settled, and answer with what changed meanwhile.
   * GET /gui/widgets/:id/screenshot answers with a picture. GET and POST
   * /gui/clipboard read the clipboard and put back what it held.
   *
   * The routes reach everything a user reaches, file dialogs included. They
   * are therefore not bound by the file access restrictions of the server.
   */
  class MITKGUITESTING_EXPORT GuiTestingRoutes
  {
  public:
    /** \brief Adds the routes to the server, which must outlive this object. */
    explicit GuiTestingRoutes(IRestServerService* server);

    /** \brief Removes the routes. Call in the GUI thread. */
    ~GuiTestingRoutes();

    GuiTestingRoutes(const GuiTestingRoutes&) = delete;
    GuiTestingRoutes& operator=(const GuiTestingRoutes&) = delete;

  private:
    struct Session;

    IRestServerService* m_Server;
    std::shared_ptr<Session> m_Session;
    std::vector<RestRouteId> m_RouteIds;
  };
}

#endif
