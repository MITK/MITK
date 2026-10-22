/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackDisplay.h>

#include <QmitkMxN3DCamera.h>
#include <QmitkMxNMultiWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkDisplayActionEvents.h>
#include <mitkImage.h>
#include <mitkInteractionEvent.h>
#include <mitkInteractionEventHandler.h>
#include <mitkRenderingManager.h>
#include <mitkTransferFunctionPresets.h>
#include <mitkTransferFunctionProperty.h>
#include <mitkVolumeBlendMode.h>

#include <vtkCamera.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace
{
  using mitk::LongiTrack::CellRole;
  using mitk::LongiTrack::Column;

  std::string GroupOf(Column column)
  {
    return Column::Baseline == column ? "bl" : "fu";
  }

  std::string LocalName(Column column, CellRole role)
  {
    switch (role)
    {
      case CellRole::Axial:
        return GroupOf(column) + "_axial";
      case CellRole::Sagittal:
        return GroupOf(column) + "_sagittal";
      default:
        return GroupOf(column) + "_3d";
    }
  }

  std::string DisplayName(Column column, CellRole role)
  {
    const std::string prefix = Column::Baseline == column ? "Baseline" : "Follow-up";

    switch (role)
    {
      case CellRole::Axial:
        return prefix + " axial";
      case CellRole::Sagittal:
        return prefix + " sagittal";
      default:
        return prefix + " 3D";
    }
  }

  nlohmann::json Window(const std::string& widgetName, Column column, CellRole role)
  {
    const auto group = GroupOf(column);

    nlohmann::json window = {
      { "type", "window" },
      { "id", widgetName + "__" + LocalName(column, role) },
      { "name", DisplayName(column, role) }
    };

    if (CellRole::ThreeD == role)
    {
      window["view_direction"] = "free";
      window["render_mode"] = "3d";
      window["links"] = { { "selection", group }, { "zoom", "3d" } };
      return window;
    }

    // Zoom is shared within the column and across the timepoints. Pan is not
    // linked: MxN pans in each plane's own coordinates, so a sagittal cell
    // would follow an axial one to an unrelated region.
    window["view_direction"] = CellRole::Axial == role ? "axial" : "sagittal";
    window["links"] = {
      { "selection", group },
      { "crosshair", group },
      { "zoom", "all2d" },
      { "windowing", "all2d" },
      { "lut", "all2d" }
    };

    return window;
  }

  nlohmann::json ColumnSplit(const std::string& widgetName, Column column)
  {
    auto axial = Window(widgetName, column, CellRole::Axial);
    axial["size"] = 7;

    return {
      { "type", "split" },
      { "orientation", "vertical" },
      { "children", {
        axial,
        {
          { "type", "split" },
          { "orientation", "horizontal" },
          { "size", 3 },
          { "children", { Window(widgetName, column, CellRole::Sagittal), Window(widgetName, column, CellRole::ThreeD) } }
        }
      } }
    };
  }

  mitk::BaseRenderer* RendererOf(const QString& windowId)
  {
    return mitk::BaseRenderer::GetByName(windowId.toStdString());
  }

  /** The case's images and segmentations plus every column's extra nodes. */
  std::vector<mitk::DataNode*> BoundNodes(const mitk::LongiTrack::Case& aCase, const std::vector<mitk::LongiTrack::DisplayColumn>& columns)
  {
    std::vector<mitk::DataNode*> nodes;
    for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
    {
      nodes.push_back(aCase.GetImageNode(timepoint));
      nodes.push_back(aCase.GetSegmentationNode(timepoint));
    }

    for (const auto& column : columns)
      nodes.insert(nodes.end(), column.ExtraNodes.begin(), column.ExtraNodes.end());

    return nodes;
  }

  /** What the Volume Visualization view would start the image with. Global,
   *  so that its edits there reach the tracking display, too. */
  void EnsureTransferFunction(mitk::DataNode* imageNode)
  {
    if (nullptr != imageNode->GetProperty("TransferFunction"))
      return;

    static const mitk::TransferFunctionPresets presets;
    auto blendMode = mitk::VolumeBlendMode::Composite;
    auto transferFunction = presets.CreateTransferFunction(presets.GetDefaultPresetName(imageNode->GetDataAs<mitk::Image>()), blendMode);

    if (transferFunction.IsNull())
      return;

    imageNode->SetProperty("TransferFunction", mitk::TransferFunctionProperty::New(transferFunction));
    mitk::SetVolumeBlendMode(imageNode, blendMode);
  }
}

QString mitk::LongiTrack::GetTrackingWindowId(const QString& widgetName, Column column, CellRole role)
{
  return widgetName + "__" + QString::fromStdString(LocalName(column, role));
}

nlohmann::json mitk::LongiTrack::CreateTrackingLayout(const std::string& widgetName)
{
  return {
    { "version", "3.0" },
    { "name", "LongiTrack tracking" },
    { "groups", {
      { "bl", { { "select_all", false }, { "name", "Baseline" } } },
      { "fu", { { "select_all", false }, { "name", "Follow-up" } } },
      { "3d", nlohmann::json::object() },
      { "all2d", nlohmann::json::object() }
    } },
    { "root", {
      { "type", "split" },
      { "orientation", "horizontal" },
      { "children", { ColumnSplit(widgetName, Column::Baseline), ColumnSplit(widgetName, Column::Followup) } }
    } }
  };
}

std::vector<mitk::LongiTrack::DisplayColumn> mitk::LongiTrack::GetTrackingColumns(const QString& widgetName, std::size_t pair)
{
  std::vector<DisplayColumn> columns;

  for (const auto column : { Column::Baseline, Column::Followup })
  {
    DisplayColumn display;
    display.Timepoint = Column::Baseline == column ? pair : pair + 1;
    display.CrosshairWindowId = GetTrackingWindowId(widgetName, column, CellRole::Axial);
    display.CentredWindowIds = { display.CrosshairWindowId, GetTrackingWindowId(widgetName, column, CellRole::Sagittal) };
    display.WindowIds = { display.CrosshairWindowId, display.CentredWindowIds[1], GetTrackingWindowId(widgetName, column, CellRole::ThreeD) };
    display.SelectionGroup = GroupOf(column);
    columns.push_back(display);
  }

  return columns;
}

void mitk::LongiTrack::BindColumns(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns)
{
  const auto boundNodes = BoundNodes(aCase, columns);

  for (const auto& column : columns)
  {
    auto* imageNode = aCase.GetImageNode(column.Timepoint);
    std::set<const DataNode*> shown(column.ExtraNodes.begin(), column.ExtraNodes.end());
    shown.insert(imageNode);
    shown.insert(aCase.GetSegmentationNode(column.Timepoint));

    for (const auto& windowId : column.WindowIds)
    {
      auto* renderer = RendererOf(windowId);
      if (nullptr == renderer)
        continue;

      for (auto* node : boundNodes)
        node->SetVisibility(shown.count(node) > 0, renderer);

      if (BaseRenderer::Standard3D == renderer->GetMapperID())
      {
        EnsureTransferFunction(imageNode);
        imageNode->SetBoolProperty("volumerendering", true, renderer);
      }

      RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
    }

    const auto groups = widget->GetSyncGroupInfos();
    const bool hasGroup = std::any_of(groups.begin(), groups.end(),
      [&column](const QmitkMxNMultiWidget::SyncGroupInfo& group) { return group.id == column.SelectionGroup; });

    if (hasGroup)
      widget->SetSyncGroupDisplayName(column.SelectionGroup, aCase.GetTimepointLabel(column.Timepoint));
  }
}

void mitk::LongiTrack::UnbindColumns(const Case& aCase, const std::vector<DisplayColumn>& columns)
{
  const auto boundNodes = BoundNodes(aCase, columns);

  for (const auto& column : columns)
  {
    for (const auto& windowId : column.WindowIds)
    {
      auto* renderer = RendererOf(windowId);
      if (nullptr == renderer)
        continue;

      for (auto* node : boundNodes)
        node->SetVisibility(false, renderer);

      RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
    }
  }
}

void mitk::LongiTrack::ReinitColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column)
{
  for (const auto& windowId : column.WindowIds)
  {
    if (nullptr != RendererOf(windowId))
      widget->ReinitSyncGroupGeometry(windowId);
  }
}

void mitk::LongiTrack::JumpColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column, const Point3D& point)
{
  auto* sender = RendererOf(column.CrosshairWindowId);
  if (nullptr == sender)
    return;

  auto interactionEvent = InteractionEvent::New(sender);
  widget->GetInteractionEventHandler()->InvokeEvent(DisplaySetCrosshairEvent(interactionEvent, point));

  for (const auto& windowId : column.CentredWindowIds)
  {
    auto* renderer = RendererOf(windowId);
    if (nullptr == renderer)
      continue;

    Point2D planePoint;
    renderer->GetCurrentWorldPlaneGeometry()->Map(point, planePoint);
    renderer->GetCameraController()->MoveCameraToPoint(planePoint);
    RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
  }

  for (const auto& windowId : column.WindowIds)
  {
    auto* renderer = RendererOf(windowId);
    if (nullptr == renderer || BaseRenderer::Standard3D != renderer->GetMapperID())
      continue;

    auto* vtkRenderer = renderer->GetVtkRenderer();
    Point3D focalPoint;
    vtkRenderer->GetActiveCamera()->GetFocalPoint(focalPoint.GetDataPointer());
    QmitkMxN3DCamera::Translate(vtkRenderer, point - focalPoint);
    RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
  }
}

std::optional<mitk::Point3D> mitk::LongiTrack::GetJumpTarget(const Case& aCase, const LesionUID& lesion, std::size_t timepoint)
{
  const auto entry = aCase.GetEntry(lesion, timepoint);
  if (!entry.has_value())
    return std::nullopt;

  auto target = entry->Point;

  for (auto earlier = timepoint; !target.has_value() && earlier-- > 0;)
  {
    const auto previous = aCase.GetEntry(lesion, earlier);
    if (!previous.has_value())
      break;

    target = previous->Point;
  }

  // A borrowed position lies outside the scan when the scans do not share a frame.
  if (target.has_value() && !aCase.GetImageNode(timepoint)->GetData()->GetGeometry()->IsInside(*target))
    return std::nullopt;

  return target;
}

void mitk::LongiTrack::JumpToLesion(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns,
  const LesionUID& lesion)
{
  for (const auto& column : columns)
  {
    const auto target = GetJumpTarget(aCase, lesion, column.Timepoint);
    if (target.has_value())
      JumpColumn(widget, column, *target);
  }
}

std::optional<mitk::LongiTrack::WindowAnchor> mitk::LongiTrack::GetWindowAnchor(const BaseRenderer* renderer,
  const Point3D& point, double devicePixelRatio)
{
  if (nullptr == renderer || BaseRenderer::Standard2D != renderer->GetMapperID() || renderer->GetSizeX() <= 0 ||
      renderer->GetSizeY() <= 0 || devicePixelRatio <= 0.0)
    return std::nullopt;

  const auto* plane = renderer->GetCurrentWorldPlaneGeometry();
  const auto* world = renderer->GetCurrentWorldGeometry();
  if (nullptr == plane || nullptr == world)
    return std::nullopt;

  Point3D projected;
  if (!plane->Project(point, projected))
    return std::nullopt;

  Point2D display;
  renderer->WorldToDisplay(projected, display);

  // VTK counts device pixels from the bottom left, Qt logical pixels from the top left.
  WindowAnchor anchor;
  anchor.Position = QPointF(display[0] / devicePixelRatio, (renderer->GetSizeY() - display[1]) / devicePixelRatio);
  anchor.PlaneDistance = plane->Distance(point);
  anchor.SliceThickness = world->GetSpacing()[2];
  anchor.PixelsPerMillimeter = 1.0 / (renderer->GetScaleFactorMMPerDisplayUnit() * devicePixelRatio);
  return anchor;
}

std::optional<QRect> mitk::LongiTrack::PlaceBeside(const QRect& area, const QPointF& anchor, const QSize& size, int gap)
{
  if (size.width() > area.width() || size.height() > area.height())
    return std::nullopt;

  const int top = std::clamp(static_cast<int>(std::lround(anchor.y() - size.height() / 2.0)), area.top(), area.bottom() + 1 - size.height());
  const int right = static_cast<int>(std::lround(anchor.x())) + gap;
  const int left = static_cast<int>(std::lround(anchor.x())) - gap - size.width();

  if (right >= area.left() && right + size.width() <= area.right() + 1)
    return QRect(QPoint(right, top), size);

  if (left >= area.left() && left + size.width() <= area.right() + 1)
    return QRect(QPoint(left, top), size);

  return std::nullopt;
}

void mitk::LongiTrack::ActivateLesionLabels(const Case& aCase, const LesionUID& lesion)
{
  const auto value = static_cast<Label::PixelType>(aCase.GetLesionNumber(lesion));

  for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
  {
    auto* segmentation = aCase.GetSegmentation(timepoint);
    const auto* active = segmentation->GetActiveLabel();
    if (aCase.GetEntry(lesion, timepoint).has_value() && (nullptr == active || active->GetValue() != value))
      segmentation->SetActiveLabel(value);
  }
}

QString mitk::LongiTrack::GetExplorationWindowId(const QString& widgetName, std::size_t timepoint)
{
  return widgetName + "__tp" + QString::number(timepoint + 1);
}

nlohmann::json mitk::LongiTrack::CreateExplorationLayout(const std::string& widgetName, std::size_t numberOfTimepoints)
{
  nlohmann::json groups = { { "all", nlohmann::json::object() } };
  std::vector<nlohmann::json> windows;

  for (std::size_t timepoint = 0; timepoint < numberOfTimepoints; ++timepoint)
  {
    const auto group = "tp" + std::to_string(timepoint + 1);
    groups[group] = { { "select_all", false }, { "name", "TP" + std::to_string(timepoint + 1) } };

    windows.push_back({
      { "type", "window" },
      { "id", GetExplorationWindowId(QString::fromStdString(widgetName), timepoint).toStdString() },
      { "name", "TP" + std::to_string(timepoint + 1) + " axial" },
      { "view_direction", "axial" },
      { "links", {
        { "selection", group },
        { "crosshair", group },
        { "zoom", "all" },
        { "windowing", "all" },
        { "lut", "all" }
      } }
    });
  }

  const auto numberOfRows = (numberOfTimepoints + 3) / 4;
  std::vector<nlohmann::json> rows;
  auto next = windows.begin();

  for (std::size_t row = 0; row < numberOfRows; ++row)
  {
    // The first rows take one cell more when the cells do not divide evenly.
    const auto cells = numberOfTimepoints / numberOfRows + (row < numberOfTimepoints % numberOfRows ? 1 : 0);
    rows.push_back({
      { "type", "split" },
      { "orientation", "horizontal" },
      { "children", std::vector<nlohmann::json>(next, next + cells) }
    });
    next += cells;
  }

  return {
    { "version", "3.0" },
    { "name", "LongiTrack exploration" },
    { "groups", groups },
    { "root", 1 == rows.size() ? rows.front() : nlohmann::json{ { "type", "split" }, { "orientation", "vertical" }, { "children", rows } } }
  };
}

std::vector<mitk::LongiTrack::DisplayColumn> mitk::LongiTrack::GetExplorationColumns(const QString& widgetName, std::size_t numberOfTimepoints)
{
  std::vector<DisplayColumn> columns;

  for (std::size_t timepoint = 0; timepoint < numberOfTimepoints; ++timepoint)
  {
    DisplayColumn column;
    column.Timepoint = timepoint;
    column.CrosshairWindowId = GetExplorationWindowId(widgetName, timepoint);
    column.CentredWindowIds = { column.CrosshairWindowId };
    column.WindowIds = { column.CrosshairWindowId };
    column.SelectionGroup = "tp" + std::to_string(timepoint + 1);
    columns.push_back(column);
  }

  return columns;
}
