/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRegistrationRestRoutes_h
#define QmitkRegistrationRestRoutes_h

#include <mitkRestRoute.h>

#include <vector>

namespace mitk
{
  struct IRestServerService;
}

/**
 * \brief REST endpoints for registration with MatchPoint, as the MatchPoint views offer it,
 *        without any of them open.
 */
std::vector<mitk::RestRoute> CreateRegistrationRoutes(mitk::IRestServerService* server);

#endif
