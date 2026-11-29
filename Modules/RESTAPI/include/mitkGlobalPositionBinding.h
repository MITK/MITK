/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkGlobalPositionBinding_h
#define mitkGlobalPositionBinding_h

#include <MitkRESTAPIExports.h>

#include <mitkRenderWindowBridge.h>

#include <optional>

namespace mitk
{
  /**
   * \brief The world-space bounding box of the time navigation controller's input geometry at the
   *        selected time step, the geometry the views are fitted to; none while it has no geometry.
   */
  MITKRESTAPI_EXPORT std::optional<WorldBounds> ReadSceneWorldBounds();

  /**
   * \brief Connects the bridge's global selected-position getter and setter to the application's
   *        global position (mitk::GlobalPosition, owned by mitk::RenderingManager).
   *
   * The getter reads the global cursor, the point the user picked, with ReadSceneWorldBounds();
   * until the global position is first set (the first initialization of views to data, a
   * click, or a PUT), that is the origin with no bounds. The setter moves the cursor and the
   * cut point to the given point, as a click there would.
   * Every window in the global group, in every editor, follows. Neither needs an editor.
   */
  MITKRESTAPI_EXPORT void ConnectGlobalPosition(RenderWindowBridge& bridge);
}

#endif
