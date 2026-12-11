/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackDisplay.h>

#include <mitkLongiTrackExceptions.h>

#include <QmitkMxN3DCamera.h>
#include <QmitkMxNMultiWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkImage.h>
#include <mitkNodePredicateOr.h>
#include <mitkNodePredicateProperty.h>
#include <mitkPlaneGeometry.h>
#include <mitkRenderingManager.h>
#include <mitkSelectedPositionScope.h>
#include <mitkTransferFunctionPresets.h>
#include <mitkTransferFunctionProperty.h>
#include <mitkVolumeBlendMode.h>

#include <vtkCamera.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace
{
  using mitk::LongiTrack::CellRole;
  using mitk::LongiTrack::CellView;
  using mitk::LongiTrack::Column;

  constexpr std::array<CellRole, 3> Roles = { CellRole::Primary, CellRole::FirstSub, CellRole::SecondSub };

  // Start values for the Workbench: the margin around a lesion's mask, and
  // the field of view below which a fit does not zoom in.
  constexpr double FitMargin = 30.0;
  constexpr double FitFloor = 80.0;

  // Far enough from the point that the image around a lesion stays visible:
  // in mm, so that zooming in moves the plate away with the lesion's edge,
  // and at least clear of the point's label, which the point mapper draws
  // above and right of the point.
  constexpr double PlateGapMillimeters = 12.0;
  constexpr int MinimumPlateGap = 48;

  // Beyond the mask's edge, so that its outline stays visible beside the plate.
  constexpr double PlateBoxClearanceMillimeters = 4.0;

  /** A point a window shows the lesion at, and the timepoint whose entry has it. */
  struct ShownPoint
  {
    mitk::Point3D Point;
    std::size_t Timepoint = 0;
  };

  /** The entry's own point; without one, the nearest earlier entry's, over entries without a point, but not past a
   *  timepoint without entry. */
  std::optional<ShownPoint> FindShownPoint(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionUID& lesion,
    std::size_t timepoint, const mitk::LongiTrack::LesionEntry& entry)
  {
    if (entry.Point.has_value())
      return ShownPoint{ *entry.Point, timepoint };

    for (auto earlier = timepoint; earlier-- > 0;)
    {
      const auto previous = aCase.GetEntry(lesion, earlier);
      if (!previous.has_value())
        break;

      if (previous->Point.has_value())
        return ShownPoint{ *previous->Point, earlier };
    }

    return std::nullopt;
  }

  /** The case's own image, not its node's data: that can be replaced from outside before the case is closed. */
  bool IsInScan(const mitk::LongiTrack::Case& aCase, std::size_t timepoint, const mitk::Point3D& point)
  {
    return aCase.GetImage(timepoint)->GetGeometry()->IsInside(point);
  }

  std::string GroupOf(Column column)
  {
    return Column::Baseline == column ? "bl" : "fu";
  }

  // By role, not by view: the cells keep their ids when the arrangement changes.
  std::string LocalName(Column column, CellRole role)
  {
    switch (role)
    {
      case CellRole::Primary:
        return GroupOf(column) + "_primary";
      case CellRole::FirstSub:
        return GroupOf(column) + "_sub1";
      default:
        return GroupOf(column) + "_sub2";
    }
  }

  /** The view direction as MxN names it. */
  QString DirectionOf(CellView view)
  {
    switch (view)
    {
      case CellView::Axial:
        return "axial";
      case CellView::Sagittal:
        return "sagittal";
      case CellView::Coronal:
        return "coronal";
      default:
        return "free";
    }
  }

  // The cell's place, not its view: each cell shows its view direction itself.
  std::string DisplayName(Column column, CellRole role)
  {
    const std::string prefix = Column::Baseline == column ? "Baseline " : "Follow-up ";

    switch (role)
    {
      case CellRole::Primary:
        return prefix + "primary";
      case CellRole::FirstSub:
        return prefix + "lower left";
      default:
        return prefix + "lower right";
    }
  }

  nlohmann::json Window(const std::string& widgetName, Column column, CellRole role, CellView view)
  {
    const auto group = GroupOf(column);

    nlohmann::json window = {
      { "type", "window" },
      { "id", widgetName + "__" + LocalName(column, role) },
      { "name", DisplayName(column, role) },
      { "view_direction", DirectionOf(view).toStdString() }
    };

    if (CellView::ThreeD == view)
    {
      window["render_mode"] = "3d";
      window["links"] = { { "selection", group }, { "time", "global" }, { "zoom", "3d" } };
      return window;
    }

    // A click sets the cursor of its crosshair group and the cut point of its
    // slice group, so a column shares both: its other cells then show the
    // clicked point. Zoom is shared within the column and across the
    // timepoints. Pan is not linked: MxN pans in each plane's own
    // coordinates, so a sagittal cell would follow an axial one to an
    // unrelated region.
    window["links"] = {
      { "selection", group },
      { "time", "global" },
      { "slice", group },
      { "crosshair", group },
      { "zoom", "all2d" },
      { "windowing", "all2d" },
      { "lut", "all2d" }
    };

    return window;
  }

  nlohmann::json ColumnSplit(const std::string& widgetName, Column column, const mitk::LongiTrack::TrackingArrangement& arrangement)
  {
    auto primary = Window(widgetName, column, CellRole::Primary, arrangement.Primary);
    primary["size"] = 7;

    return {
      { "type", "split" },
      { "orientation", "vertical" },
      { "children", {
        primary,
        {
          { "type", "split" },
          { "orientation", "horizontal" },
          { "size", 3 },
          { "children", { Window(widgetName, column, CellRole::FirstSub, arrangement.FirstSub),
                          Window(widgetName, column, CellRole::SecondSub, arrangement.SecondSub) } }
        }
      } }
    };
  }

  mitk::BaseRenderer* RendererOf(const QString& windowId)
  {
    return mitk::BaseRenderer::GetByName(windowId.toStdString());
  }

  bool HasSize(const mitk::BaseRenderer* renderer)
  {
    return renderer->GetViewportSize()[0] > 0 && renderer->GetViewportSize()[1] > 0;
  }

  /** The case's images and segmentations plus every column's extra nodes. */
  std::vector<mitk::DataNode*> GetBoundNodes(const mitk::LongiTrack::Case& aCase, const std::vector<mitk::LongiTrack::DisplayColumn>& columns)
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

  constexpr const char* HIDDEN_BY_BINDING = "org.mitk.longitrack.binding.hidden";

  /** Each tool node of the case, with the timepoints whose image or segmentation it derives from. */
  std::map<mitk::DataNode*, std::set<std::size_t>> FindToolNodes(const mitk::LongiTrack::Case& aCase,
    const std::vector<mitk::LongiTrack::DisplayColumn>& columns)
  {
    const auto boundNodes = GetBoundNodes(aCase, columns);
    const std::set<const mitk::DataNode*> bound(boundNodes.begin(), boundNodes.end());

    // The nodes the cells' data selection leaves alone: it skips a node that
    // has either property at all, whatever its value.
    const auto isToolNode = mitk::NodePredicateOr::New(
      mitk::NodePredicateProperty::New("helper object"), mitk::NodePredicateProperty::New("hidden object"));

    std::map<mitk::DataNode*, std::set<std::size_t>> toolNodes;

    for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
    {
      for (const auto* source : { aCase.GetImageNode(timepoint), aCase.GetSegmentationNode(timepoint) })
      {
        const auto derivations = aCase.GetDataStorage()->GetDerivations(source, isToolNode, false);
        for (const auto& node : *derivations)
        {
          if (0 == bound.count(node.GetPointer()))
            toolNodes[node.GetPointer()].insert(timepoint);
        }
      }
    }

    return toolNodes;
  }

  /** Hides the node in the renderer unless it is hidden there already; true if it changed a property.
   *
   * A tool hides some of its nodes per window itself, e.g. nnInteractive its
   * prompts in the 3D windows. The marker tells the binding's own hiding
   * apart, so that only that is undone.
   */
  bool HideIn(mitk::DataNode* node, const mitk::BaseRenderer* renderer)
  {
    const std::string context = renderer->GetName();
    bool visible = true;

    if (node->PropertyIsOwned("visible", context, false) && node->GetBoolProperty("visible", visible, renderer) && !visible)
      return false;

    node->SetVisibility(false, renderer);
    node->SetBoolProperty(HIDDEN_BY_BINDING, true, renderer);
    return true;
  }

  /** Undoes the binding's own hiding of the node in the renderer, and nothing else; true if there was one. */
  bool UndoHidingIn(mitk::DataNode* node, const mitk::BaseRenderer* renderer)
  {
    const std::string context = renderer->GetName();

    // Owning the marker there proves that the context exists, without which RemoveProperty() throws.
    if (!node->PropertyIsOwned(HIDDEN_BY_BINDING, context, false))
      return false;

    node->RemoveProperty("visible", context);
    node->RemoveProperty(HIDDEN_BY_BINDING, context);
    return true;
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

mitk::LongiTrack::CellView mitk::LongiTrack::TrackingArrangement::GetView(CellRole role) const
{
  switch (role)
  {
    case CellRole::Primary:
      return Primary;
    case CellRole::FirstSub:
      return FirstSub;
    default:
      return SecondSub;
  }
}

std::array<mitk::LongiTrack::CellView, 2> mitk::LongiTrack::GetOtherPlanes(CellView primary)
{
  std::array<CellView, 2> others = { CellView::Sagittal, CellView::Coronal };
  std::size_t next = 0;

  for (const auto plane : { CellView::Axial, CellView::Sagittal, CellView::Coronal })
  {
    if (plane != primary && next < others.size())
      others[next++] = plane;
  }

  return others;
}

mitk::LongiTrack::CellView mitk::LongiTrack::GetSliceView(const BaseGeometry& geometry)
{
  // The slices are stacked along the third index axis; the world axis it
  // runs closest to is the slices' normal.
  const auto& matrix = geometry.GetIndexToWorldTransform()->GetMatrix();
  unsigned int normal = 0;

  for (unsigned int axis = 1; axis < 3; ++axis)
  {
    if (std::abs(matrix(axis, 2)) > std::abs(matrix(normal, 2)))
      normal = axis;
  }

  return 0 == normal ? CellView::Sagittal : (1 == normal ? CellView::Coronal : CellView::Axial);
}

QString mitk::LongiTrack::GetTrackingWindowId(const QString& widgetName, Column column, CellRole role)
{
  return widgetName + "__" + QString::fromStdString(LocalName(column, role));
}

nlohmann::json mitk::LongiTrack::CreateTrackingLayout(const std::string& widgetName, const TrackingArrangement& arrangement)
{
  if (CellView::ThreeD == arrangement.Primary)
    mitkThrowException(Exception) << "The primary cell of a tracking column must show a plane.";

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
      { "children", { ColumnSplit(widgetName, Column::Baseline, arrangement), ColumnSplit(widgetName, Column::Followup, arrangement) } }
    } }
  };
}

bool mitk::LongiTrack::ShowsTrackingLayout(const QmitkMxNMultiWidget& widget, const TrackingArrangement& arrangement)
{
  const auto descriptors = widget.ListWindowDescriptors();
  if (2 * Roles.size() != descriptors.size())
    return false;

  const auto widgetName = widget.GetMultiWidgetName();

  for (const auto column : { Column::Baseline, Column::Followup })
  {
    for (const auto role : Roles)
    {
      const auto id = GetTrackingWindowId(widgetName, column, role);
      const auto view = arrangement.GetView(role);
      const auto descriptor = std::find_if(descriptors.begin(), descriptors.end(),
        [&id](const QmitkMxNMultiWidget::WindowDescriptor& candidate) { return candidate.id == id; });

      if (descriptors.end() == descriptor || DirectionOf(view) != descriptor->viewDirection ||
          (CellView::ThreeD == view) != (QmitkMxNMultiWidget::RenderMode::ThreeD == descriptor->renderMode))
        return false;
    }
  }

  return true;
}

std::vector<mitk::LongiTrack::DisplayColumn> mitk::LongiTrack::GetTrackingColumns(const QString& widgetName, std::size_t pair,
  const TrackingArrangement& arrangement)
{
  std::vector<DisplayColumn> columns;

  for (const auto column : { Column::Baseline, Column::Followup })
  {
    DisplayColumn display;
    display.Timepoint = Column::Baseline == column ? pair : pair + 1;
    display.CrosshairWindowId = GetTrackingWindowId(widgetName, column, CellRole::Primary);
    display.SelectionGroup = GroupOf(column);
    display.VolumeRendering = arrangement.VolumeRendering;

    for (const auto role : Roles)
    {
      const auto id = GetTrackingWindowId(widgetName, column, role);
      display.WindowIds.push_back(id);
      if (CellView::ThreeD != arrangement.GetView(role))
        display.CentredWindowIds.push_back(id);
    }

    columns.push_back(display);
  }

  return columns;
}

void mitk::LongiTrack::BindColumns(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns)
{
  const auto boundNodes = GetBoundNodes(aCase, columns);

  for (const auto& column : columns)
  {
    auto* imageNode = aCase.GetImageNode(column.Timepoint);
    std::vector<DataNode*> stack = { imageNode, aCase.GetSegmentationNode(column.Timepoint) };
    stack.insert(stack.end(), column.ExtraNodes.begin(), column.ExtraNodes.end());
    const std::set<const DataNode*> shown(stack.begin(), stack.end());

    for (const auto& windowId : column.WindowIds)
    {
      auto* renderer = RendererOf(windowId);
      if (nullptr == renderer)
        continue;

      for (auto* node : boundNodes)
        node->SetVisibility(shown.count(node) > 0, renderer);

      // A cell copies a node's global layer when it first sees the node and
      // keeps that copy, so the global order of a later moment, such as the
      // Segmentation view putting its segmentation over the image, never
      // reaches it.
      for (std::size_t layer = 0; layer < stack.size(); ++layer)
        stack[layer]->SetIntProperty("layer", static_cast<int>(layer), renderer);

      if (BaseRenderer::Standard3D == renderer->GetMapperID())
      {
        if (column.VolumeRendering)
          EnsureTransferFunction(imageNode);

        imageNode->SetBoolProperty("volumerendering", column.VolumeRendering, renderer);
      }

      RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
    }

    const auto groups = widget->GetSyncGroupInfos();
    const bool hasGroup = std::any_of(groups.begin(), groups.end(),
      [&column](const QmitkMxNMultiWidget::SyncGroupInfo& group) { return group.id == column.SelectionGroup; });

    if (hasGroup)
      widget->SetSyncGroupDisplayName(column.SelectionGroup, aCase.GetTimepointLabel(column.Timepoint));
  }

  BindToolNodes(aCase, columns);
}

void mitk::LongiTrack::BindToolNodes(const Case& aCase, const std::vector<DisplayColumn>& columns)
{
  const auto toolNodes = FindToolNodes(aCase, columns);
  if (toolNodes.empty())
    return;

  for (const auto& column : columns)
  {
    for (const auto& windowId : column.WindowIds)
    {
      auto* renderer = RendererOf(windowId);
      if (nullptr == renderer)
        continue;

      bool changed = false;
      for (const auto& [node, timepoints] : toolNodes)
      {
        const bool own = timepoints.count(column.Timepoint) > 0;
        if (own ? UndoHidingIn(node, renderer) : HideIn(node, renderer))
          changed = true;
      }

      // A renderer-specific property does not mark the node modified.
      if (changed)
        RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
    }
  }
}

void mitk::LongiTrack::UnbindColumns(const Case& aCase, const std::vector<DisplayColumn>& columns)
{
  const auto boundNodes = GetBoundNodes(aCase, columns);
  const auto toolNodes = FindToolNodes(aCase, columns);

  for (const auto& column : columns)
  {
    for (const auto& windowId : column.WindowIds)
    {
      auto* renderer = RendererOf(windowId);
      if (nullptr == renderer)
        continue;

      for (auto* node : boundNodes)
        node->SetVisibility(false, renderer);

      for (const auto& toolNode : toolNodes)
        HideIn(toolNode.first, renderer);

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

void mitk::LongiTrack::JumpColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column, const Point3D& point, JumpMode mode)
{
  if (nullptr == RendererOf(column.CrosshairWindowId))
    return;

  widget->SetSelectedPosition(point, SelectedPositionScope::Window, column.CrosshairWindowId);

  if (JumpMode::CrosshairOnly == mode)
    return;

  for (const auto& windowId : column.CentredWindowIds)
  {
    // A 3D cell is translated below; an arrangement can place one among the centred cells.
    auto* renderer = RendererOf(windowId);
    if (nullptr == renderer || BaseRenderer::Standard3D == renderer->GetMapperID())
      continue;

    Point2D planePoint;
    renderer->GetCurrentWorldPlaneGeometry()->Map(point, planePoint);
    widget->SetCameraPosition(windowId, planePoint);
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

  // A borrowed position lies outside the scan when the scans do not share a frame.
  const auto shown = FindShownPoint(aCase, lesion, timepoint, *entry);
  if (!shown.has_value() || !IsInScan(aCase, timepoint, shown->Point))
    return std::nullopt;

  return shown->Point;
}

bool mitk::LongiTrack::CellNotice::IsVeiled() const
{
  return CellNoticeKind::BeforeStart == Kind || CellNoticeKind::AfterEnd == Kind;
}

std::optional<mitk::LongiTrack::CellNotice> mitk::LongiTrack::GetCellNotice(const Case& aCase, const LesionUID& lesion, std::size_t timepoint)
{
  const auto entry = aCase.GetEntry(lesion, timepoint);

  if (!entry.has_value())
  {
    const auto start = aCase.GetStart(lesion);
    if (timepoint < start)
      return CellNotice{ CellNoticeKind::BeforeStart, start };

    // The nearest earlier entry decides: a gap left by an entry removed from
    // outside is open, as the chain goes on past it and Propagate fills it.
    for (auto earlier = timepoint; earlier-- > start;)
    {
      const auto previous = aCase.GetEntry(lesion, earlier);
      if (!previous.has_value())
        continue;

      if (previous->EndsChain())
        return CellNotice{ CellNoticeKind::AfterEnd, earlier, previous->State };

      break;
    }

    return CellNotice{ CellNoticeKind::NotPropagated };
  }

  const auto shown = FindShownPoint(aCase, lesion, timepoint, *entry);
  if (!shown.has_value())
    return CellNotice{ CellNoticeKind::NoPosition };

  if (!IsInScan(aCase, timepoint, shown->Point))
    return CellNotice{ CellNoticeKind::NoPosition, shown->Timepoint };

  if (timepoint == shown->Timepoint)
    return std::nullopt;

  return CellNotice{ CellNoticeKind::BorrowedPosition, shown->Timepoint };
}

std::array<mitk::Point3D, 8> mitk::LongiTrack::GetRegionCorners(const BaseGeometry& geometry, const itk::ImageRegion<3>& region)
{
  // An image geometry puts the voxel centres on whole indices.
  const ScalarType edge = geometry.GetImageGeometry() ? 0.5 : 0.0;
  std::array<Point3D, 8> corners;

  for (unsigned int corner = 0; corner < corners.size(); ++corner)
  {
    Point3D index;
    for (unsigned int d = 0; d < 3; ++d)
    {
      const bool upper = 0 != (corner & (1u << d));
      index[d] = static_cast<ScalarType>(region.GetIndex(d)) - edge + (upper ? static_cast<ScalarType>(region.GetSize(d)) : 0.0);
    }

    geometry.IndexToWorld(index, corners[corner]);
  }

  return corners;
}

std::vector<mitk::Point3D> mitk::LongiTrack::GetMaskCorners(const Case& aCase, const LesionUID& lesion, std::size_t timepoint)
{
  const auto region = aCase.GetMaskRegion(lesion, timepoint);
  if (!region.has_value())
    return {};

  const auto corners = GetRegionCorners(*aCase.GetSegmentation(timepoint)->GetGeometry(), *region);
  return { corners.begin(), corners.end() };
}

double mitk::LongiTrack::GetFitHalfHeight(const PlaneGeometry& plane, const Point3D& target, const std::vector<Point3D>& corners,
  double width, double height)
{
  Point2D centre;
  plane.Map(target, centre);

  double reachX = 0.0;
  double reachY = 0.0;

  for (const auto& corner : corners)
  {
    Point2D mapped;
    plane.Map(corner, mapped);
    reachX = std::max(reachX, std::abs(mapped[0] - centre[0]));
    reachY = std::max(reachY, std::abs(mapped[1] - centre[1]));
  }

  const double halfWidth = std::max(reachX + FitMargin, FitFloor / 2.0);
  const double halfHeight = std::max(reachY + FitMargin, FitFloor / 2.0);

  // The camera's parallel scale is the half-height; the width follows from the cell's aspect.
  return std::max(halfHeight, halfWidth * height / width);
}

std::optional<double> mitk::LongiTrack::GetLesionFitHalfHeight(const Case& aCase, const std::vector<DisplayColumn>& columns,
  const LesionUID& lesion)
{
  std::optional<double> halfHeight;
  auto cap = std::numeric_limits<double>::max();

  for (const auto& column : columns)
  {
    const auto target = GetJumpTarget(aCase, lesion, column.Timepoint);
    const auto corners = target.has_value() ? GetMaskCorners(aCase, lesion, column.Timepoint) : std::vector<Point3D>();

    for (const auto& windowId : column.CentredWindowIds)
    {
      const auto* renderer = RendererOf(windowId);
      const auto* plane = nullptr != renderer ? renderer->GetCurrentWorldPlaneGeometry() : nullptr;
      if (nullptr == plane || !HasSize(renderer))
        continue;

      const double width = renderer->GetViewportSize()[0];
      const double height = renderer->GetViewportSize()[1];

      // The whole plane fitted as CameraController::Fit() does.
      cap = std::min(cap, 0.5 * std::max(plane->GetExtentInMM(1), plane->GetExtentInMM(0) * height / width));

      if (target.has_value())
        halfHeight = std::max(halfHeight.value_or(0.0), GetFitHalfHeight(*plane, *target, corners, width, height));
    }
  }

  if (!halfHeight.has_value())
    return std::nullopt;

  return std::min(*halfHeight, cap);
}

void mitk::LongiTrack::ZoomToLesion(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns,
  const LesionUID& lesion)
{
  const auto halfHeight = GetLesionFitHalfHeight(aCase, columns, lesion);
  if (!halfHeight.has_value())
    return;

  for (const auto& column : columns)
  {
    for (const auto& windowId : column.CentredWindowIds)
    {
      const auto* renderer = RendererOf(windowId);
      if (nullptr == renderer || !HasSize(renderer))
        continue;

      // The scale is set from the cell's own viewport height, which the controller multiplies back.
      widget->SetCamera(windowId, [shown = *halfHeight](BaseRenderer* cell)
        {
          cell->GetCameraController()->SetScaleFactorInMMPerDisplayUnit(2.0 * shown / cell->GetViewportSize()[1]);
        });
    }
  }
}

void mitk::LongiTrack::JumpToLesion(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns,
  const LesionUID& lesion, JumpMode mode)
{
  if (JumpMode::Centre == mode)
    ZoomToLesion(widget, aCase, columns, lesion);

  for (const auto& column : columns)
  {
    const auto target = GetJumpTarget(aCase, lesion, column.Timepoint);
    if (target.has_value())
      JumpColumn(widget, column, *target, mode);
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

std::optional<QRect> mitk::LongiTrack::PlaceBeside(const QRect& area, const QPointF& anchor, const QSize& size, int gap,
  bool preferLeft)
{
  if (size.width() > area.width() || size.height() > area.height())
    return std::nullopt;

  const int top = std::clamp(static_cast<int>(std::lround(anchor.y() - size.height() / 2.0)), area.top(), area.bottom() + 1 - size.height());
  const int right = static_cast<int>(std::lround(anchor.x())) + gap;
  const int left = static_cast<int>(std::lround(anchor.x())) - gap - size.width();
  const auto fits = [&area, &size](int x) { return x >= area.left() && x + size.width() <= area.right() + 1; };

  for (const int x : preferLeft ? std::array{ left, right } : std::array{ right, left })
  {
    if (fits(x))
      return QRect(QPoint(x, top), size);
  }

  return std::nullopt;
}

int mitk::LongiTrack::GetPlateGap(const BaseRenderer* renderer, const WindowAnchor& anchor, const std::vector<Point3D>& boxCorners,
  double devicePixelRatio)
{
  const auto gap = std::max(MinimumPlateGap, static_cast<int>(std::lround(PlateGapMillimeters * anchor.PixelsPerMillimeter)));

  const auto* plane = renderer->GetCurrentWorldPlaneGeometry();
  if (nullptr == plane || boxCorners.empty())
    return gap;

  // One gap for both sides keeps PlaceBeside() as it is.
  double reach = 0.0;
  for (const auto& corner : boxCorners)
  {
    Point3D projected;
    if (!plane->Project(corner, projected))
      continue;

    Point2D display;
    renderer->WorldToDisplay(projected, display);
    reach = std::max(reach, std::abs(display[0] / devicePixelRatio - anchor.Position.x()));
  }

  const auto clear = static_cast<int>(std::lround(reach + PlateBoxClearanceMillimeters * anchor.PixelsPerMillimeter));
  return std::max(gap, clear);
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
        { "time", "global" },
        { "slice", group },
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
