/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkGlobalPositionBinding.h>

#include <mitkGlobalPosition.h>
#include <mitkRenderingManager.h>
#include <mitkTimeNavigationController.h>

#include <algorithm>
#include <limits>

std::optional<mitk::WorldBounds> mitk::ReadSceneWorldBounds()
{
  auto* const timeNavigationController = RenderingManager::GetInstance()->GetTimeNavigationController();
  if (nullptr == timeNavigationController)
    return std::nullopt;

  const auto timeGeometry = timeNavigationController->GetInputWorldTimeGeometry();
  if (nullptr == timeGeometry)
    return std::nullopt;

  const auto geometry = timeGeometry->GetGeometryForTimeStep(timeNavigationController->GetSelectedTimeStep());
  if (geometry.IsNull())
    return std::nullopt;

  WorldBounds bounds;
  bounds.minPosition.Fill(std::numeric_limits<double>::max());
  bounds.maxPosition.Fill(std::numeric_limits<double>::lowest());
  for (int cornerId = 0; cornerId < 8; ++cornerId)
  {
    const auto corner = geometry->GetCornerPoint(cornerId);
    for (int i = 0; i < 3; ++i)
    {
      bounds.minPosition[i] = std::min(bounds.minPosition[i], corner[i]);
      bounds.maxPosition[i] = std::max(bounds.maxPosition[i], corner[i]);
    }
  }
  return bounds;
}

void mitk::ConnectGlobalPosition(RenderWindowBridge& bridge)
{
  bridge.SetPositionGetter(
    []() -> SelectedPositionInfo
    {
      SelectedPositionInfo info;
      info.position = RenderingManager::GetInstance()->GetGlobalPosition()->GetCursor();
      info.bounds = ReadSceneWorldBounds();
      return info;
    });

  bridge.SetPositionSetter(
    [](const Point3D& position)
    {
      RenderingManager::GetInstance()->GetGlobalPosition()->Set(position, position);
    });
}
