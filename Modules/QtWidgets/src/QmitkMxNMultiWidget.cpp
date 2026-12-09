/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMxNMultiWidget.h>

// mitk core
#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkCrosshairDisplay.h>
#include <mitkDisplayActionEventFunctions.h>
#include <mitkDisplayActionEventHandlerSynchronized.h>
#include <mitkDisplayActionEvents.h>
#include <mitkExceptionMacro.h>
#include <mitkGlobalPosition.h>
#include <mitkImageVtkMapper2D.h>
#include <mitkLevelWindow.h>
#include <mitkLevelWindowProperty.h>
#include <mitkNodePredicateNot.h>
#include <mitkNodePredicateAnd.h>
#include <mitkNodePredicateProperty.h>
#include <mitkProperties.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkTransferFunctionProperty.h>
#include <mitkVtkPropRenderer.h>

// itk
#include <itkCommand.h>

// vtk
#include <vtkCamera.h>
#include <vtkMath.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkVolumeMapper.h>

// mitk qt widget
#include <QmitkMultiWidgetLayoutManager.h>
#include <QmitkMxNDynamicLayout.h>
#include <QmitkMxN3DCamera.h>
#include <QmitkMxNArrangeMode.h>
#include <QmitkMxNCellOverlay.h>
#include <QmitkIconTheme.h>
#include <QmitkRenderWindowProximity.h>
#include <QmitkMxNSyncBarcodeWidget.h>
#include <QmitkRenderWindowUtilityWidget.h>
#include <QmitkRenderWindowWidget.h>

// qt
#include <QBoxLayout>
#include <QCoreApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QSet>
#include <QShortcut>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <fstream>
#include <span>
#include <utility>
#include <vector>

namespace
{
  // Names of the live widgets; the GUI is single-threaded.
  QSet<QString>& LiveMultiWidgetNames()
  {
    static QSet<QString> names;
    return names;
  }

  // Where per-cell construction sits on the load dialog's bar; the ends leave
  // room for the teardown before it and the group wiring after.
  constexpr int LoadPercentCellsBegin = 15;
  constexpr int LoadPercentCellsEnd = 80;

  // The no-underscore rule on the editor-name segment is what makes the
  // first-`__` split into editor-name and bare-id unambiguous.
  const QRegularExpression EDITOR_NAME_PATTERN(QStringLiteral("^[A-Za-z][A-Za-z0-9.-]*$"));

  const QString NAMESPACE_DELIMITER = QStringLiteral("__");

  // Window-id and group-name patterns mirror the layout schemas (identical
  // in v2 and v3).
  // Enforced by PrewalkValidate so callers that do not run a JSON-schema
  // validator still fail loudly at load rather than letting unsafe
  // characters reach REST URLs or property-context keys downstream.
  const QRegularExpression WINDOW_ID_PATTERN(
    QStringLiteral("^[A-Za-z][A-Za-z0-9.-]*__[A-Za-z0-9_.-]+$"));
  const QRegularExpression GROUP_NAME_PATTERN(
    QStringLiteral("^[A-Za-z0-9_.-]+$"));

  // Persisted group hue (`groups.<id>.color`). A cosmetic field: a value
  // failing this pattern is ignored with a warning, never a load failure.
  const QRegularExpression GROUP_COLOR_PATTERN(
    QStringLiteral("^#[0-9A-Fa-f]{6}$"));


  using ViewDirection = QmitkMxNMultiWidget::ViewDirection;
  using RenderMode = QmitkMxNMultiWidget::RenderMode;

  // Translation helpers for the layout document's `view_direction` and
  // `render_mode` enums. Closed mappings that throw on anything else; `free`
  // and `render_mode` exist from v3.0 on.

  ViewDirection ParseViewDirection(const std::string& s, bool isV3)
  {
    if (s == "axial")    return ViewDirection::Axial;
    if (s == "sagittal") return ViewDirection::Sagittal;
    if (s == "coronal")  return ViewDirection::Coronal;
    if (s == "original") return ViewDirection::Original;
    if (s == "free")
    {
      if (!isV3)
      {
        mitkThrow() << "view_direction 'free' requires a version '3.0' layout document.";
      }
      return ViewDirection::Free;
    }
    mitkThrow() << "Unknown view_direction '" << s
                << "' (expected 'axial', 'sagittal', 'coronal'"
                << (isV3 ? ", 'original' or 'free')." : " or 'original').");
  }

  std::string ViewDirectionToString(ViewDirection direction)
  {
    switch (direction)
    {
      case ViewDirection::Axial:    return "axial";
      case ViewDirection::Sagittal: return "sagittal";
      case ViewDirection::Coronal:  return "coronal";
      case ViewDirection::Original: return "original";
      case ViewDirection::Free:     return "free";
    }
    mitkThrow() << "ViewDirectionToString: unsupported ViewDirection enum value.";
  }

  RenderMode ParseRenderMode(const std::string& s)
  {
    if (s == "2d") return RenderMode::TwoD;
    if (s == "3d") return RenderMode::ThreeD;
    mitkThrow() << "Unknown render_mode '" << s << "' (expected '2d' or '3d').";
  }

  std::string RenderModeToString(RenderMode mode)
  {
    return RenderMode::ThreeD == mode ? "3d" : "2d";
  }

  // The slice navigation controller's direction for a canonical view
  // direction; 'Free' has none.
  std::optional<mitk::AnatomicalPlane> ToAnatomicalPlane(ViewDirection direction)
  {
    switch (direction)
    {
      case ViewDirection::Axial:    return mitk::AnatomicalPlane::Axial;
      case ViewDirection::Sagittal: return mitk::AnatomicalPlane::Sagittal;
      case ViewDirection::Coronal:  return mitk::AnatomicalPlane::Coronal;
      case ViewDirection::Original: return mitk::AnatomicalPlane::Original;
      case ViewDirection::Free:     return std::nullopt;
    }
    return std::nullopt;
  }

  ViewDirection FromAnatomicalPlane(mitk::AnatomicalPlane plane)
  {
    switch (plane)
    {
      case mitk::AnatomicalPlane::Axial:    return ViewDirection::Axial;
      case mitk::AnatomicalPlane::Sagittal: return ViewDirection::Sagittal;
      case mitk::AnatomicalPlane::Coronal:  return ViewDirection::Coronal;
      case mitk::AnatomicalPlane::Original: return ViewDirection::Original;
    }
    mitkThrow() << "FromAnatomicalPlane: unsupported AnatomicalPlane enum value.";
  }

  bool IsThreeD(const mitk::BaseRenderer* renderer)
  {
    return nullptr != renderer && mitk::BaseRenderer::Standard3D == renderer->GetMapperID();
  }

  int ToVtkBlendMode(QmitkMxNVolumeBlendMode mode)
  {
    switch (mode)
    {
      case QmitkMxNVolumeBlendMode::Composite:        return vtkVolumeMapper::COMPOSITE_BLEND;
      case QmitkMxNVolumeBlendMode::MaximumIntensity: return vtkVolumeMapper::MAXIMUM_INTENSITY_BLEND;
      case QmitkMxNVolumeBlendMode::MinimumIntensity: return vtkVolumeMapper::MINIMUM_INTENSITY_BLEND;
      case QmitkMxNVolumeBlendMode::AverageIntensity: return vtkVolumeMapper::AVERAGE_INTENSITY_BLEND;
      case QmitkMxNVolumeBlendMode::Additive:         return vtkVolumeMapper::ADDITIVE_BLEND;
    }
    mitkThrow() << "ToVtkBlendMode: unsupported QmitkMxNVolumeBlendMode value.";
  }

  /** The nodes a fit bounds: not excluded from the bounding box and no
   *  helper objects. Core's own reinit leaves helper objects in; a fit here
   *  must not frame a crosshair or an interactor's handle. */
  mitk::DataStorage::SetOfObjects::ConstPointer BoundingNodes(const mitk::DataStorage& dataStorage)
  {
    const auto includeInBoundingBox =
      mitk::NodePredicateProperty::New("includeInBoundingBox", mitk::BoolProperty::New(false));
    const auto helperObject = mitk::NodePredicateProperty::New("helper object", mitk::BoolProperty::New(true));
    return dataStorage.GetSubset(mitk::NodePredicateAnd::New(mitk::NodePredicateNot::New(includeInBoundingBox),
                                                             mitk::NodePredicateNot::New(helperObject)));
  }

  /** View initializations reset the application-global time: set it to
   *  'timeGeometry' (null: leave it), and to 'timePoint' where that lies in it. */
  void RestoreGlobalTime(mitk::TimeNavigationController* timeNavigation, const mitk::TimeGeometry* timeGeometry,
                         mitk::TimePointType timePoint)
  {
    if (nullptr != timeGeometry && timeGeometry != timeNavigation->GetInputWorldTimeGeometry())
    {
      timeNavigation->SetInputWorldTimeGeometry(timeGeometry);
      timeNavigation->Update();
    }
    const auto* current = timeNavigation->GetInputWorldTimeGeometry();
    if (nullptr != current && current->IsValidTimePoint(timePoint))
    {
      timeNavigation->GetStepper()->SetPos(static_cast<unsigned int>(current->TimePointToTimeStep(timePoint)));
    }
  }

  mitk::BaseRenderer* RendererOf(const QmitkRenderWindowWidget* cell)
  {
    return nullptr != cell ? mitk::BaseRenderer::GetInstance(cell->GetRenderWindow()->GetVtkRenderWindow())
                           : nullptr;
  }

  // The window-level keys of a v3.0 document (the schema's window
  // definition is closed).
  const std::set<std::string> V3_WINDOW_KEYS{ "type", "id", "name", "size", "view_direction", "render_mode", "links" };

  // Default group hues, handed out by first-registration order (wrapping).
  // Colorblind-aware and desaturated enough to stay legible on the dark
  // Workbench style; the only saturated colors the viewport furniture uses.
  constexpr std::array<const char*, 8> GROUP_HUE_PALETTE{
    "#6FA8DC",  // sky
    "#93C47D",  // moss
    "#B08FD9",  // violet
    "#76C7C0",  // teal
    "#C9C97A",  // olive
    "#D08FB8",  // orchid
    "#F0B26B",  // amber
    "#E1707A"   // rose
  };

  // The Dark style's icon color: the reserved group's color on furniture
  // that is dark in every style. On furniture that follows the style it takes
  // that style's icon color instead (see GetSyncGroupColor).
  constexpr const char* GLOBAL_GROUP_OVERLAY_COLOR = "#c7c7c7";

  // The Light style's icon color.
  constexpr const char* LIGHT_STYLE_ICON_COLOR = "#424242";

  constexpr const char* GLOBAL_GROUP_DISPLAY_NAME = "Global";

  std::array<double, 3> ToLab(const QColor& color)
  {
    const double rgb[3]{ color.redF(), color.greenF(), color.blueF() };
    std::array<double, 3> lab{};
    vtkMath::RGBToLab(rgb, lab.data());
    return lab;
  }

  // A group colour this close (CIE76) to a colour the reserved group takes
  // could not be told apart from it.
  bool IsTooCloseTo(const QColor& color, const QColor& reserved)
  {
    constexpr double ReservedBandDistance = 15.0;
    const auto lab = ToLab(color);
    const auto other = ToLab(reserved);
    return std::hypot(lab[0] - other[0], lab[1] - other[1], lab[2] - other[2]) < ReservedBandDistance;
  }

  // The band around the Dark style's icon color and the Light style's. It
  // does not follow the current style, so that a layout loads the same in
  // either.
  bool IsInReservedColorBand(const QColor& color)
  {
    return IsTooCloseTo(color, QColor(GLOBAL_GROUP_OVERLAY_COLOR))
      || IsTooCloseTo(color, QColor(LIGHT_STYLE_ICON_COLOR));
  }

  [[noreturn]] void ThrowReservedLinkTarget(const std::string& windowId, QmitkMxNSyncAxis axis)
  {
    std::string acceptingKeys;
    for (const auto acceptingAxis : QmitkMxNAllSyncAxes)
    {
      if (QmitkMxNSyncAxisAcceptsGlobal(acceptingAxis))
      {
        acceptingKeys += (acceptingKeys.empty() ? "'links." : ", 'links.")
                         + std::string(QmitkMxNSyncAxisToLinkKey(acceptingAxis)) + "'";
      }
    }
    mitkThrow() << "Layout window '" << windowId << "': 'links." << QmitkMxNSyncAxisToLinkKey(axis)
                << "' targets the reserved group '" << QmitkMxNGlobalGroupId << "'. '" << QmitkMxNGlobalGroupId
                << "' is accepted only on: " << acceptingKeys << ".";
  }

  /**
   * The link target to store for 'group' on 'axis': the reserved group's canonical id for any
   * spelling of it, 'group' unchanged otherwise. Empty when 'group' names the reserved group and
   * 'axis' does not accept it; the caller throws with its own context. Every path that stores a
   * link (the loader, SetSyncLink, SetCellSelectionGroup) goes through it, so the reserved group is
   * stored under one spelling that the exact comparisons with QmitkMxNGlobalGroupId find.
   */
  std::optional<std::string> ResolveLinkTarget(QmitkMxNSyncAxis axis, const std::string& group)
  {
    if (!QmitkMxNMultiWidget::NamesReservedGroup(group))
    {
      return group;
    }
    if (!QmitkMxNSyncAxisAcceptsGlobal(axis))
    {
      return std::nullopt;
    }
    return std::string(QmitkMxNGlobalGroupId);
  }

  std::size_t DimensionIndex(QmitkMxNSyncDimension dimension)
  {
    return static_cast<std::size_t>(dimension);
  }

  /** The dimensions whose groups hold a value every member shows: slice, crosshair, zoom and pan. */
  bool HoldsNavigationValue(QmitkMxNSyncDimension dimension)
  {
    return QmitkMxNSyncDimension::Slice == dimension || QmitkMxNSyncDimension::Crosshair == dimension
           || QmitkMxNSyncDimension::Zoom == dimension || QmitkMxNSyncDimension::Pan == dimension;
  }

  // One parsed `links.<dim>` entry of a window node (v3 object or string form).
  struct NavLinkSpec
  {
    QmitkMxNSyncDimension dimension;
    std::string group;
    QmitkMxNMultiWidget::SyncOffset offset;
  };

  // Everything the validation pre-walk collects for the later engine passes.
  struct PrewalkResult
  {
    std::set<std::string> windowIds;
    std::set<std::string> selectionGroups;
    // (windowId, selectionGroup) in pre-order traversal order (splits'
    // children walked in array order); the selection seeding pass uses the
    // first cell per group as that group's seed.
    std::vector<std::pair<std::string, std::string>> seedingOrder;
    // Per-window navigation links in the same pre-order; document order
    // defines each navigation group's seed cell as well.
    std::vector<std::pair<std::string, std::vector<NavLinkSpec>>> navLinks;
    std::set<std::string> navGroups;
    // Per-window render mode and view direction in pre-order, for the
    // checks that span several windows (see ValidateOrientationGroups).
    struct WindowView
    {
      std::string id;
      RenderMode renderMode;
      ViewDirection viewDirection;
      std::optional<std::string> orientationGroup;
    };
    std::vector<WindowView> windowViews;
  };

  // The orientation-group rules no single window can violate on its own: an
  // orientation group whose direction is 'free' shows one rotated 3D camera
  // direction, which a 2D member cannot follow and a member with a standard
  // direction does not show. The writer produces neither state.
  void ValidateOrientationGroups(const PrewalkResult& result)
  {
    std::map<std::string, std::vector<const PrewalkResult::WindowView*>> members;
    for (const auto& view : result.windowViews)
    {
      if (view.orientationGroup.has_value())
      {
        members[*view.orientationGroup].push_back(&view);
      }
    }
    for (const auto& [group, views] : members)
    {
      const auto freeView = std::find_if(views.begin(), views.end(),
        [](const auto* view) { return ViewDirection::Free == view->viewDirection; });
      if (freeView == views.end())
      {
        continue;
      }
      const auto twoDView = std::find_if(views.begin(), views.end(),
        [](const auto* view) { return RenderMode::TwoD == view->renderMode; });
      if (twoDView != views.end())
      {
        mitkThrow() << "Layout window '" << (*freeView)->id << "' has view_direction 'free' and window '"
                    << (*twoDView)->id << "' renders 2D, but both link orientation group '" << group
                    << "'. A 2D window cannot follow a freely rotated 3D view.";
      }
      const auto canonicalView = std::find_if(views.begin(), views.end(),
        [](const auto* view) { return ViewDirection::Free != view->viewDirection; });
      if (canonicalView != views.end())
      {
        mitkThrow() << "Layout window '" << (*freeView)->id << "' has view_direction 'free' and window '"
                    << (*canonicalView)->id << "' has '" << ViewDirectionToString((*canonicalView)->viewDirection)
                    << "', but both link orientation group '" << group
                    << "'. The members of an orientation group share one view direction.";
      }
    }
  }

  void ValidateGroupNamePattern(const std::string& windowId, const std::string& groupName)
  {
    if (!GROUP_NAME_PATTERN.match(QString::fromStdString(groupName)).hasMatch())
    {
      mitkThrow() << "Layout window '" << windowId
                  << "' references group name '" << groupName
                  << "' which does not match the required pattern '"
                  << GROUP_NAME_PATTERN.pattern().toStdString()
                  << "' (URL-segment-safe).";
    }
  }

  // Group-name target of a link value in either the string shorthand or the
  // object form. Only call on values whose shape has been validated.
  std::string LinkTarget(const nlohmann::json& linkValue)
  {
    return linkValue.is_string() ? linkValue.get<std::string>()
                                 : linkValue.at("target").get<std::string>();
  }

  // Validates one v3 link value and extracts (group, offset). Enforces the
  // closed modifier set: `target` everywhere; `offset` only on slice / zoom /
  // pan, each with its dimension-typed shape. `dimension` is empty for
  // `selection` and `time`, which accept no modifiers at all.
  std::pair<std::string, QmitkMxNMultiWidget::SyncOffset> ParseV3LinkValue(
    const std::string& windowId,
    const std::string& key,
    std::optional<QmitkMxNSyncDimension> dimension,
    const nlohmann::json& value)
  {
    if (value.is_string())
    {
      const auto group = value.get<std::string>();
      ValidateGroupNamePattern(windowId, group);
      return { group, {} };
    }
    if (!value.is_object())
    {
      mitkThrow() << "Layout window '" << windowId << "' has a 'links." << key
                  << "' value that is neither a group-name string nor a link object.";
    }
    if (!value.contains("target") || !value["target"].is_string())
    {
      mitkThrow() << "Layout window '" << windowId << "' has a 'links." << key
                  << "' object without the required 'target' string.";
    }
    const auto group = value["target"].get<std::string>();
    ValidateGroupNamePattern(windowId, group);

    QmitkMxNMultiWidget::SyncOffset offset;
    for (auto it = value.begin(); it != value.end(); ++it)
    {
      if (it.key() == "target")
      {
        continue;
      }
      if (it.key() != "offset")
      {
        mitkThrow() << "Layout window '" << windowId << "' has unknown modifier '"
                    << it.key() << "' on 'links." << key << "'.";
      }
      if (!dimension.has_value())
      {
        mitkThrow() << "Layout window '" << windowId
                    << "': 'links." << key << "' does not accept an 'offset' modifier.";
      }
      switch (*dimension)
      {
        case QmitkMxNSyncDimension::Slice:
          if (!it->is_number_integer())
          {
            mitkThrow() << "Layout window '" << windowId
                        << "': 'links.slice' offset must be an integer (displayed slices).";
          }
          offset = it->get<int>();
          break;
        case QmitkMxNSyncDimension::Zoom:
          if (!it->is_number() || it->get<double>() <= 0.0)
          {
            mitkThrow() << "Layout window '" << windowId
                        << "': 'links.zoom' offset must be a number > 0 (multiplicative factor).";
          }
          offset = it->get<double>();
          break;
        case QmitkMxNSyncDimension::Pan:
          if (!it->is_array() || it->size() != 2 || !(*it)[0].is_number() || !(*it)[1].is_number())
          {
            mitkThrow() << "Layout window '" << windowId
                        << "': 'links.pan' offset must be an array of two numbers (in-plane world-mm).";
          }
          {
            mitk::Vector2D panOffset;
            panOffset[0] = (*it)[0].get<double>();
            panOffset[1] = (*it)[1].get<double>();
            offset = panOffset;
          }
          break;
        default:
          mitkThrow() << "Layout window '" << windowId << "': dimension 'links." << key
                      << "' does not accept an 'offset' modifier.";
      }
    }
    return { group, offset };
  }

  // Pre-walks a 'root' subtree to validate structural shape and collect
  // per-window ids, referenced group labels, and (v3) navigation links.
  // Throws on missing required field, type mismatch on a known field, or
  // duplicate window id. Does not mutate engine state.
  //
  // Version scope: for a "3.0" document the window and its `links` object are
  // closed (unknown keys, unknown modifiers, and misplaced or mistyped offsets
  // throw). A "2.0" document keeps its historical lenient behavior:
  // `links.selection` must be a bare string, and every other link key and
  // unknown window key is silently ignored, including a typo'd key. Two
  // exceptions throw: the v3 additions `render_mode` and `free`, since
  // ignoring them would load a 3D window as 2D; and a `links.selection`
  // target naming the reserved group 'global', for the reason given at its
  // check.
  void PrewalkValidate(const nlohmann::json& node, bool isV3, PrewalkResult& result)
  {
    if (!node.is_object() || !node.contains("type") || !node["type"].is_string())
    {
      mitkThrow() << "Layout node is missing the 'type' string field.";
    }
    const auto type = node["type"].get<std::string>();

    if (type == "split")
    {
      if (!node.contains("orientation") || !node["orientation"].is_string())
      {
        mitkThrow() << "Layout split node is missing the 'orientation' field.";
      }
      const auto orientation = node["orientation"].get<std::string>();
      if (orientation != "horizontal" && orientation != "vertical")
      {
        mitkThrow() << "Layout split node has invalid orientation '" << orientation
                    << "' (expected 'horizontal' or 'vertical').";
      }
      if (!node.contains("children") || !node["children"].is_array() || node["children"].empty())
      {
        mitkThrow() << "Layout split node is missing a non-empty 'children' array.";
      }
      for (const auto& child : node["children"])
      {
        // 'size' is the weight the parent assigns, so it is checked here; a
        // size on the root has no parent to apply it and stays ignored.
        if (child.is_object() && child.contains("size"))
        {
          const auto& size = child["size"];
          if (!size.is_number_integer() || size.get<std::int64_t>() < 1
              || size.get<std::int64_t>() > std::numeric_limits<int>::max())
          {
            mitkThrow() << "Layout child has invalid 'size' " << size.dump()
                        << "; size must be an integer >= 1.";
          }
        }
        PrewalkValidate(child, isV3, result);
      }
    }
    else if (type == "window")
    {
      if (!node.contains("id") || !node["id"].is_string())
      {
        mitkThrow() << "Layout window node is missing the 'id' string field.";
      }
      const auto id = node["id"].get<std::string>();
      if (id.empty())
      {
        mitkThrow() << "Layout window node has an empty 'id'.";
      }
      if (!WINDOW_ID_PATTERN.match(QString::fromStdString(id)).hasMatch())
      {
        mitkThrow() << "Layout window id '" << id
                    << "' does not match the required pattern '"
                    << WINDOW_ID_PATTERN.pattern().toStdString()
                    << "' (URL-segment-safe, qualified `<editor_name>__<bare_id>`).";
      }
      if (!result.windowIds.insert(id).second)
      {
        mitkThrow() << "Layout document contains duplicate window id '" << id << "'.";
      }
      if (isV3)
      {
        for (auto it = node.begin(); it != node.end(); ++it)
        {
          if (V3_WINDOW_KEYS.count(it.key()) == 0)
          {
            mitkThrow() << "Layout window '" << id << "' has unknown key '" << it.key() << "'.";
          }
        }
      }
      // v2.0 ignores unknown window keys, so a 3D window would silently load
      // as 2D; its render mode is rejected rather than dropped.
      else if (node.contains("render_mode"))
      {
        mitkThrow() << "Layout window '" << id
                    << "' has a 'render_mode', which requires a version '3.0' layout document.";
      }
      // Optional display label: free-form, not unique. If present, must be
      // a non-empty string. Anything else (wrong type, empty string) throws.
      if (node.contains("name"))
      {
        if (!node["name"].is_string())
        {
          mitkThrow() << "Layout window '" << id
                      << "' has a 'name' field that is not a string.";
        }
        if (node["name"].get<std::string>().empty())
        {
          mitkThrow() << "Layout window '" << id
                      << "' has an empty 'name'. Omit the field instead of"
                         " emitting an empty string.";
        }
      }
      if (!node.contains("view_direction") || !node["view_direction"].is_string())
      {
        mitkThrow() << "Layout window '" << id
                    << "' is missing the 'view_direction' string field.";
      }
      PrewalkResult::WindowView windowView{ id, RenderMode::TwoD,
        ParseViewDirection(node["view_direction"].get<std::string>(), isV3), std::nullopt };
      if (node.contains("render_mode"))
      {
        if (!node["render_mode"].is_string())
        {
          mitkThrow() << "Layout window '" << id << "' has a 'render_mode' that is not a string.";
        }
        windowView.renderMode = ParseRenderMode(node["render_mode"].get<std::string>());
      }
      if (ViewDirection::Free == windowView.viewDirection && RenderMode::TwoD == windowView.renderMode)
      {
        mitkThrow() << "Layout window '" << id
                    << "' has view_direction 'free', which only a 'render_mode' of '3d' allows.";
      }
      if (!node.contains("links") || !node["links"].is_object())
      {
        mitkThrow() << "Layout window '" << id << "' is missing the 'links' object.";
      }
      const auto& links = node["links"];
      const std::string selectionKey = QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis::Selection);
      if (!links.contains(selectionKey))
      {
        mitkThrow() << "Layout window '" << id
                    << "' is missing the required 'links.selection' string.";
      }

      std::string selectionGroup;
      if (isV3)
      {
        const auto resolved = ResolveLinkTarget(
          QmitkMxNSyncAxis::Selection, ParseV3LinkValue(id, selectionKey, std::nullopt, links[selectionKey]).first);
        if (!resolved.has_value())
        {
          ThrowReservedLinkTarget(id, QmitkMxNSyncAxis::Selection);
        }
        selectionGroup = *resolved;
      }
      else
      {
        if (!links[selectionKey].is_string())
        {
          mitkThrow() << "Layout window '" << id
                      << "' is missing the required 'links.selection' string.";
        }
        selectionGroup = links[selectionKey].get<std::string>();
        ValidateGroupNamePattern(id, selectionGroup);
        // Loading it as an ordinary group now would change the file's meaning
        // once 'global' follows the application's selection.
        if (QmitkMxNMultiWidget::NamesReservedGroup(selectionGroup))
        {
          mitkThrow() << "Layout window '" << id << "': 'links.selection' targets the reserved group '"
                      << QmitkMxNGlobalGroupId << "'. Rename the group; '" << QmitkMxNGlobalGroupId
                      << "' is reserved.";
        }
      }
      result.selectionGroups.insert(selectionGroup);
      result.seedingOrder.emplace_back(id, selectionGroup);

      std::vector<NavLinkSpec> navSpecs;
      bool hasTimeLink = false;
      for (auto it = links.begin(); it != links.end(); ++it)
      {
        const auto axis = QmitkMxNSyncAxisFromLinkKey(it.key());
        if (QmitkMxNSyncAxis::Selection == axis)
        {
          continue;
        }
        if (!isV3)
        {
          continue;
        }
        // Every window follows the application's time, so 'global' is the only
        // time target, and nothing is stored for it.
        if (QmitkMxNSyncAxis::Time == axis)
        {
          const auto group = ParseV3LinkValue(id, it.key(), std::nullopt, it.value()).first;
          if (ResolveLinkTarget(*axis, group) != QmitkMxNGlobalGroupId)
          {
            mitkThrow() << "Layout window '" << id << "': 'links.time' targets group '" << group
                        << "', but time supports only the reserved group '" << QmitkMxNGlobalGroupId << "'.";
          }
          hasTimeLink = true;
          continue;
        }
        const auto dimension = axis.has_value() ? QmitkMxNSyncAxisDimension(*axis) : std::nullopt;
        if (!dimension.has_value())
        {
          mitkThrow() << "Layout window '" << id << "' has unknown link key 'links."
                      << it.key() << "'.";
        }
        auto [parsedGroup, offset] = ParseV3LinkValue(id, it.key(), dimension, it.value());
        const auto resolved = ResolveLinkTarget(*axis, parsedGroup);
        if (!resolved.has_value())
        {
          ThrowReservedLinkTarget(id, *axis);
        }
        auto group = *resolved;
        result.navGroups.insert(group);
        if (QmitkMxNSyncDimension::Orientation == *dimension)
        {
          windowView.orientationGroup = group;
        }
        navSpecs.push_back({ *dimension, std::move(group), offset });
      }
      // Required while 'global' is the only time group, so that a document
      // written now keeps its meaning once a missing link means "independent"
      // on time as it does on every other axis.
      if (isV3 && !hasTimeLink)
      {
        mitkThrow() << "Layout window '" << id << "' is missing the required 'links.time'. Every window follows "
                    << "the application's time, written as \"time\": \"" << QmitkMxNGlobalGroupId << "\".";
      }
      if (!navSpecs.empty())
      {
        result.navLinks.emplace_back(id, std::move(navSpecs));
      }
      result.windowViews.push_back(std::move(windowView));
    }
    else
    {
      mitkThrow() << "Unknown layout node type '" << type
                  << "' (expected 'split' or 'window').";
    }
  }

  void ValidateIdsHavePrefix(const nlohmann::json& doc, const std::string& requiredPrefix)
  {
    // The schema's id pattern cannot encode "matches THIS editor instance's
    // `multiWidgetName`" - that is a loader-instance constraint. Walk every
    // window node and reject ids that do not start with this editor's prefix.
    std::function<void(const nlohmann::json&)> walk = [&](const nlohmann::json& node)
    {
      if (!node.is_object() || !node.contains("type") || !node["type"].is_string())
      {
        // Shape errors are surfaced by PrewalkValidate; this pass focuses on
        // the prefix check and only inspects well-shaped window nodes.
        return;
      }
      const auto type = node["type"].get<std::string>();
      if (type == "split")
      {
        if (node.contains("children") && node["children"].is_array())
        {
          for (const auto& child : node["children"])
          {
            walk(child);
          }
        }
      }
      else if (type == "window")
      {
        if (!node.contains("id") || !node["id"].is_string())
        {
          return;  // Defer to PrewalkValidate for the missing/wrong-type message.
        }
        const auto id = node["id"].get<std::string>();
        if (id.rfind(requiredPrefix, 0) != 0)
        {
          mitkThrow() << "ApplyLayout: window id '" << id
                      << "' does not start with this editor's required prefix '"
                      << requiredPrefix
                      << "'. The layout was written for a different editor instance, "
                      << "or the id is malformed.";
        }
      }
    };

    if (doc.is_object() && doc.contains("root"))
    {
      walk(doc.at("root"));
    }
  }

  /** The checks every layout load runs before it changes anything: the
   *  version and root, the window ids' editor prefix 'requiredIdPrefix', each
   *  node's shape and links, and the orientation-group rules. Returns what
   *  the pre-walk collected. */
  PrewalkResult ValidateLayoutStructure(const nlohmann::json& doc, const std::string& requiredIdPrefix)
  {
    if (!doc.is_object())
    {
      mitkThrow() << "Layout document must be a JSON object.";
    }
    if (!doc.contains("version") || !doc["version"].is_string())
    {
      mitkThrow() << "Layout document is missing the 'version' string field; only '2.0' and '3.0' are supported.";
    }
    const auto version = doc["version"].get<std::string>();
    if (version != "2.0" && version != "3.0")
    {
      // Point v1.x documents at the migration documentation. This message
      // surfaces to end users via the QMessageBox load wrapper, so it stays
      // neutral about install location: the developer documentation is the
      // canonical reference for the migration tool. The phrase 'migration
      // tool' is pinned by the 'Version_RejectsAllNonV2' test for v1.x
      // versions.
      const bool looksV1 = version.size() >= 2 && version[0] == '1' && version[1] == '.';
      if (looksV1)
      {
        mitkThrow() << "Layout document version is '" << version
                    << "'; only '2.0' and '3.0' are supported. If this is a v1.x layout "
                    << "from before the format change, see the MxN layout "
                    << "developer documentation for the migration tool "
                    << "(Modules/QtWidgets/resource/migrate-mxn-layout-v1-to-v2.py).";
      }
      mitkThrow() << "Layout document version is '" << version
                  << "'; only '2.0' and '3.0' are supported.";
    }
    const bool isV3 = ("3.0" == version);
    if (!doc.contains("root"))
    {
      mitkThrow() << "Layout document is missing the 'root' field.";
    }

    // Run the prefix check before PrewalkValidate so a misrouted document
    // fails with a precise "wrong editor" message rather than a downstream
    // symptom. Both passes run before any engine state is mutated.
    ValidateIdsHavePrefix(doc, requiredIdPrefix);

    // Pre-walk: validate structural shape, collect window ids + referenced
    // group labels + navigation links, and capture document-order seeding
    // pairs for the post-build group-seeding pass.
    PrewalkResult prewalk;
    PrewalkValidate(doc.at("root"), isV3, prewalk);
    ValidateOrientationGroups(prewalk);
    return prewalk;
  }

  /**
   * The display actions of the MxN editor.
   *
   * Scroll, click, move and zoom are the editor's own (it changes its groups'
   * cut points, cursors, camera positions and half-heights, see
   * QmitkMxNMultiWidget::OnScrollGesture, OnClickGesture, OnMoveGesture and
   * OnZoomGesture): only the editor sees a group's members, so only it can
   * step a group's value while any member can show it, and stop the step at
   * what its members can show together. No camera is moved before the editor
   * sees the gesture, so no member's limit enters a group's value.
   * Level-window is Core's synchronized action with the editor's membership
   * predicates.
   */
  class MxNSynchronizedEventHandler : public mitk::DisplayActionEventHandler
  {
  public:
    using Gesture = std::function<void(const itk::EventObject& event)>;

    MxNSynchronizedEventHandler(const mitk::DisplayActionEventHandlerSynchronized::Predicates& predicates,
                                Gesture move, Gesture zoom, Gesture scroll, Gesture click)
      : m_Predicates(predicates)
      , m_Move(std::move(move))
      , m_Zoom(std::move(zoom))
      , m_Scroll(std::move(scroll))
      , m_Click(std::move(click))
    {
    }

  protected:
    void InitActionsImpl([[maybe_unused]] const std::string& prefixFilter) override
    {
      using namespace mitk::DisplayActionEventFunctions;
      this->ConnectDisplayActionEvent(mitk::DisplayMoveEvent(nullptr, mitk::Vector2D()), Guarded("move", m_Move));
      this->ConnectDisplayActionEvent(mitk::DisplayZoomEvent(nullptr, 0.0, mitk::Point2D()), Guarded("zoom", m_Zoom));
      this->ConnectDisplayActionEvent(mitk::DisplaySetLevelWindowEvent(nullptr, mitk::ScalarType(), mitk::ScalarType()),
                                      SetLevelWindowSynchronizedAction(m_Predicates.levelWindowScope,
                                                                       m_Predicates.levelWindow));
      this->ConnectDisplayActionEvent(mitk::DisplayScrollEvent(nullptr, 0, true), Guarded("scroll", m_Scroll));
      this->ConnectDisplayActionEvent(mitk::DisplaySetCrosshairEvent(nullptr, mitk::Point3D()), Guarded("click", m_Click));
    }

  private:
    /** The gesture runs inside the interaction broadcast, which must not see a throw: one that
     *  escapes ends the broadcast, and the observers after this one never get the event. */
    static Gesture Guarded(const char* name, const Gesture& gesture)
    {
      return [name, gesture](const itk::EventObject& event)
      {
        try
        {
          gesture(event);
        }
        catch (const mitk::Exception& e)
        {
          const auto* displayEvent = dynamic_cast<const mitk::DisplayActionEvent*>(&event);
          const auto* sender = nullptr != displayEvent ? displayEvent->GetSender() : nullptr;
          MITK_WARN << "MxN: following the " << name << " gesture of '"
                    << (nullptr != sender ? sender->GetName() : "an unknown window") << "' failed: "
                    << e.GetDescription();
        }
      };
    }

    mitk::DisplayActionEventHandlerSynchronized::Predicates m_Predicates;
    Gesture m_Move;
    Gesture m_Zoom;
    Gesture m_Scroll;
    Gesture m_Click;
  };

}  // namespace

// Comparing every cell's direction before and after, rather than announcing
// at each write, also catches the members an orientation group relays to and
// a flip of the 'free' state that leaves the standard direction as it was.
class QmitkMxNMultiWidget::ViewDirectionNotifier
{
public:
  explicit ViewDirectionNotifier(QmitkMxNMultiWidget* editor)
    : m_Editor(editor), m_Outermost(0 == editor->m_ViewDirectionNotifierDepth)
  {
    ++m_Editor->m_ViewDirectionNotifierDepth;
    if (m_Outermost)
    {
      m_Before = m_Editor->SnapshotViewDirections();
    }
  }

  ~ViewDirectionNotifier()
  {
    --m_Editor->m_ViewDirectionNotifierDepth;
    if (!m_Outermost || m_Editor->IsBusy())
    {
      return;
    }
    for (const auto& [windowId, after] : m_Editor->SnapshotViewDirections())
    {
      const auto before = m_Before.find(windowId);
      if (before != m_Before.end() && before->second != after)
      {
        emit m_Editor->ViewDirectionChanged(windowId);
      }
    }
  }

  ViewDirectionNotifier(const ViewDirectionNotifier&) = delete;
  ViewDirectionNotifier& operator=(const ViewDirectionNotifier&) = delete;

private:
  QmitkMxNMultiWidget* m_Editor;
  bool m_Outermost;
  std::map<QString, ViewDirection> m_Before;
};

// The editor's projections set steppers and so send slice events; inside this
// scope they are not slice gestures. A change that arrives meanwhile from
// elsewhere (the global position, a slice event) is taken up when the
// outermost scope closes.
class QmitkMxNMultiWidget::NavigationWrite
{
public:
  explicit NavigationWrite(QmitkMxNMultiWidget* editor)
    : m_Editor(editor)
  {
    ++m_Editor->m_NavigationWriteDepth;
  }

  ~NavigationWrite()
  {
    if (0 < --m_Editor->m_NavigationWriteDepth)
    {
      return;
    }
    // A destructor must not throw; what failed to follow stays as it was.
    try
    {
      m_Editor->FinishNavigationWrite();
    }
    catch (const std::exception& e)
    {
      MITK_WARN << "MxN: following a change made during a navigation write failed: " << e.what();
    }
  }

  NavigationWrite(const NavigationWrite&) = delete;
  NavigationWrite& operator=(const NavigationWrite&) = delete;

private:
  QmitkMxNMultiWidget* m_Editor;
};

std::map<QString, QmitkMxNMultiWidget::ViewDirection> QmitkMxNMultiWidget::SnapshotViewDirections() const
{
  std::map<QString, ViewDirection> directions;
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    // Read from ViewDirectionNotifier's destructor, which must not throw;
    // GetViewDirection throws only for a corrupt controller direction.
    try
    {
      directions.emplace(windowId, this->GetViewDirection(windowId));
    }
    catch (const mitk::Exception&)
    {
    }
  }
  return directions;
}

QmitkMxNLayoutLocks QmitkMxNParseLayoutLocks(const QString& tokens)
{
  QmitkMxNLayoutLocks locks;
  if (tokens.trimmed().isEmpty())
  {
    return locks;
  }

  for (const auto& rawToken : tokens.split(QLatin1Char(',')))
  {
    const auto token = rawToken.trimmed();
    if (token == QLatin1String("structure"))
      locks |= QmitkMxNLayoutLock::Structure;
    else if (token == QLatin1String("direction"))
      locks |= QmitkMxNLayoutLock::Direction;
    else if (token == QLatin1String("proportions"))
      locks |= QmitkMxNLayoutLock::Proportions;
    else if (token == QLatin1String("content"))
      locks |= QmitkMxNLayoutLock::Content;
    else
    {
      mitkThrow() << "Unknown layout lock token '" << token.toStdString() << "' in '"
                  << tokens.toStdString()
                  << "' (expected a comma-separated list of 'structure', 'direction', "
                  << "'proportions', 'content').";
    }
  }
  return locks;
}

bool QmitkMxNIsValidMultiWidgetName(const QString& name)
{
  return EDITOR_NAME_PATTERN.match(name).hasMatch();
}

QmitkMxNMultiWidget::QmitkMxNMultiWidget(QWidget* parent,
                                         Qt::WindowFlags f/* = 0*/,
                                         const QString& multiWidgetName/* = "mxn"*/)
  : QmitkAbstractMultiWidget(parent, f, multiWidgetName)
  , m_CrosshairVisibility(true)
{
  // Reject malformed names at construction; once stored, an `_` in the
  // editor name would later produce schema-invalid ids or break the
  // first-`__` split rule that separates editor-name from bare-id segments.
  if (!QmitkMxNIsValidMultiWidgetName(multiWidgetName))
  {
    mitkThrow() << "QmitkMxNMultiWidget: multiWidgetName '"
                << multiWidgetName.toStdString()
                << "' does not match the required pattern '"
                << EDITOR_NAME_PATTERN.pattern().toStdString()
                << "'. Editor names must start with a letter, contain no '_', "
                << "and use only the alphabet [A-Za-z0-9.-].";
  }

  if (LiveMultiWidgetNames().contains(multiWidgetName))
  {
    mitkThrowException(QmitkMxNWidgetNameInUseException)
      << "An MxN widget named '" << multiWidgetName.toStdString()
      << "' already exists; its render-window IDs would collide.";
  }

  // A cell's frame carries its group identity (mono group hue, else neutral),
  // and the per-cell utility-strip sync barcodes track the same per-dimension
  // membership the layout editor shows; refresh both whenever the links change
  // or the layout (and thus the set of cells) does.
  connect(this, &QmitkMxNMultiWidget::LayoutChanged, this, &QmitkMxNMultiWidget::RefreshFrameColors);
  connect(this, &QmitkMxNMultiWidget::SyncLinksChanged, this, &QmitkMxNMultiWidget::RefreshFrameColors);
  connect(this, &QmitkMxNMultiWidget::LayoutChanged, this, &QmitkMxNMultiWidget::RefreshSyncBarcodes);
  connect(this, &QmitkMxNMultiWidget::SyncLinksChanged, this, &QmitkMxNMultiWidget::RefreshSyncBarcodes);

  m_SyncPeekDwell = new QTimer(this);
  m_SyncPeekDwell->setSingleShot(true);
  connect(m_SyncPeekDwell, &QTimer::timeout, this, [this]()
  {
    this->SetSyncPeek(true, m_SyncPeekPendingAxis);
  });
  m_SyncPeekGrace = new QTimer(this);
  m_SyncPeekGrace->setSingleShot(true);
  connect(m_SyncPeekGrace, &QTimer::timeout, this, [this]()
  {
    this->SetSyncPeek(false, std::nullopt);
  });

  // The peek answers a question about the cells as they are now: a layout
  // change tears down the strip the gesture came from, and maximizing leaves
  // the plates the comparison was made of hidden. Clean view already suppresses
  // the paint, but lowering there too keeps a pending dwell from firing into a
  // suppressed layout and leaving stale state behind.
  connect(this, &QmitkMxNMultiWidget::LayoutChanged, this, &QmitkMxNMultiWidget::LowerSyncPeek);
  connect(this, &QmitkMxNMultiWidget::MaximizedCellChanged, this, &QmitkMxNMultiWidget::LowerSyncPeek);
  connect(this, &QmitkMxNMultiWidget::CleanViewChanged, this, &QmitkMxNMultiWidget::LowerSyncPeek);

  // Scoped to the editor so the key is only taken while the user works in it.
  // It cannot be gated on the furniture being revealed: clean view hides the
  // furniture, and the key is the way back.
  auto* cleanViewShortcut = new QShortcut(CleanViewShortcut(), this);
  cleanViewShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  connect(cleanViewShortcut, &QShortcut::activated, this, [this]()
  {
    this->SetCleanView(!m_CleanView);
  });

  m_ArrangeMode = new QmitkMxNArrangeMode(this);
  connect(m_ArrangeMode, &QmitkMxNArrangeMode::ActiveChanged, this, [this](bool active)
  {
    if (!active)
    {
      m_ArrangeMode->ClearHighlight(QmitkMxNArrangeMode::HighlightSource::Plate);
      m_ArrangeMode->ClearHighlight(QmitkMxNArrangeMode::HighlightSource::Strip);
      m_ArrangeMode->ClearHighlight(QmitkMxNArrangeMode::HighlightSource::Editor);
    }
    this->RefreshSyncPeekPlates();
  });
  connect(m_ArrangeMode, &QmitkMxNArrangeMode::HighlightChanged,
          this, &QmitkMxNMultiWidget::RefreshSyncPeekPlates);
  connect(this, &QmitkMxNMultiWidget::LayoutChanged,
          m_ArrangeMode, &QmitkMxNArrangeMode::PruneToExistingCells);

  // Every view initialization (global reinit, a cell's reset, a geometry
  // alignment) turns 3D renderers to the anterior view; the event names no
  // renderer, so this editor re-applies the direction of each of its 3D cells.
  auto viewsInitialized = itk::SimpleMemberCommand<QmitkMxNMultiWidget>::New();
  viewsInitialized->SetCallbackFunction(this, &QmitkMxNMultiWidget::OnViewsInitialized);
  m_ViewsInitializedObserverTag = mitk::RenderingManager::GetInstance()->AddObserver(
    mitk::RenderingManagerViewsInitializedEvent(), viewsInitialized);

  // Cells in 'global' follow the application's global position, whoever moves it.
  auto globalPositionModified = itk::SimpleMemberCommand<QmitkMxNMultiWidget>::New();
  globalPositionModified->SetCallbackFunction(this, &QmitkMxNMultiWidget::OnGlobalPositionModified);
  m_GlobalPositionObserverTag = mitk::RenderingManager::GetInstance()->GetGlobalPosition()->AddObserver(
    itk::ModifiedEvent(), globalPositionModified);

  // Re-initializations change the geometry the cells slice, never the values they show (unless
  // they fit); they are handled once, when the outermost view geometry change has ended.
  auto viewGeometryChanged = itk::FunctionCommand::New();
  viewGeometryChanged->SetCallback([this](const itk::EventObject& event) { this->OnViewGeometryChanged(event); });
  m_ViewGeometryObserverTag = mitk::RenderingManager::GetInstance()->AddObserver(
    mitk::ViewGeometryChangedEvent(), viewGeometryChanged);

  // Last, so that a throw above leaves no entry behind: the destructor that
  // would remove it does not run for a widget whose constructor threw.
  LiveMultiWidgetNames().insert(multiWidgetName);
}

QmitkMxNMultiWidget::~QmitkMxNMultiWidget()
{
  // The rendering manager outlives every editor.
  auto* renderingManager = mitk::RenderingManager::GetInstance();
  renderingManager->RemoveObserver(m_ViewsInitializedObserverTag);
  renderingManager->RemoveObserver(m_ViewGeometryObserverTag);
  renderingManager->GetGlobalPosition()->RemoveObserver(m_GlobalPositionObserverTag);
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    if (const auto tag = m_SliceObserverTags.find(windowId); tag != m_SliceObserverTags.end())
    {
      cell->GetSliceNavigationController()->RemoveObserver(tag->second);
    }
  }
  m_SliceObserverTags.clear();

  // A reopened editor takes the same cell ids again.
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    this->ClearCellRendererProperties(windowId);
    // The cells outlive this destructor (the base class releases them), but
    // their overlays query this editor; they go while it is still whole.
    delete cell->findChild<QmitkMxNCellOverlay*>();
  }

  LiveMultiWidgetNames().remove(this->GetMultiWidgetName());
}

void QmitkMxNMultiWidget::RemoveRenderWindowWidget(const QString& widgetName)
{
  // Cell ids are reused; a new cell under this id starts canonical, with
  // nothing remembered - not its appearance either, which a dynamic layout
  // writes beyond level/window and lookup table (opacity, volume rendering).
  this->ClearCellRendererProperties(widgetName);
  m_FreeCells.erase(widgetName);
  m_SeenRenderModes.erase(widgetName);
  std::erase(m_CellsToFitWhenShown, widgetName);
  m_CameraChangesAfterFit.erase(widgetName);
  m_CellCutPoints.erase(widgetName);
  m_CellCursors.erase(widgetName);
  m_CellHalfHeights.erase(widgetName);
  m_CellCameraPositions.erase(widgetName);
  m_SliceChangesDuringWrite.erase(widgetName);
  const auto cell = this->GetRenderWindowWidget(widgetName);
  if (nullptr != cell)
  {
    m_OwnInitializedWindows.erase(cell->GetRenderWindow()->GetVtkRenderWindow());
  }
  if (const auto tag = m_SliceObserverTags.find(widgetName); tag != m_SliceObserverTags.end())
  {
    if (nullptr != cell)
    {
      cell->GetSliceNavigationController()->RemoveObserver(tag->second);
    }
    m_SliceObserverTags.erase(tag);
  }
  QmitkAbstractMultiWidget::RemoveRenderWindowWidget(widgetName);
}

void QmitkMxNMultiWidget::ClearCellRendererProperties(const QString& windowId)
{
  const auto* dataStorage = this->GetDataStorage();
  if (nullptr == dataStorage)
  {
    return;
  }

  const auto context = windowId.toStdString();
  const auto nodes = dataStorage->GetAll();
  for (const auto& node : *nodes)
  {
    const auto contexts = node->GetPropertyListNames();
    // GetPropertyList would create the list of a context the node lacks.
    if (std::find(contexts.begin(), contexts.end(), context) != contexts.end())
    {
      node->GetPropertyList(context)->Clear();
    }
  }
}

void QmitkMxNMultiWidget::RemoveCellRendererProperties(const QString& windowId,
                                                       std::initializer_list<const char*> propertyKeys)
{
  const auto* dataStorage = this->GetDataStorage();
  if (nullptr == dataStorage)
  {
    return;
  }

  // Cell ids are the renderer names, i.e. the property contexts. GetAll()
  // returns a fresh container its smart pointer alone keeps alive, so hold it.
  const auto context = windowId.toStdString();
  const auto nodes = dataStorage->GetAll();
  for (const auto& node : *nodes)
  {
    const auto contexts = node->GetPropertyListNames();
    if (std::find(contexts.begin(), contexts.end(), context) == contexts.end())
    {
      continue;  // RemoveProperty throws for a context the node does not have
    }
    for (const auto* propertyKey : propertyKeys)
    {
      node->RemoveProperty(propertyKey, context);
    }
  }
}

void QmitkMxNMultiWidget::InitializeMultiWidget()
{

  AddSynchronizationGroup(1);
  SetLayout(1, 1);
  this->InstallSynchronizedHandler();
}

void QmitkMxNMultiWidget::InstallSynchronizedHandler()
{
  mitk::DisplayActionEventHandlerSynchronized::Predicates predicates;
  predicates.levelWindowScope = [this](const mitk::BaseRenderer* sender)
  {
    return this->WindowingScopeOf(sender);
  };
  predicates.levelWindow = [this](const mitk::BaseRenderer* sender, const mitk::BaseRenderer* target)
  {
    return this->IsWindowingTarget(sender, target);
  };
  auto handler = std::make_unique<MxNSynchronizedEventHandler>(predicates,
    [this](const itk::EventObject& event)
    {
      this->OnMoveGesture(event);
    },
    [this](const itk::EventObject& event)
    {
      this->OnZoomGesture(event);
    },
    [this](const itk::EventObject& event)
    {
      this->OnScrollGesture(event);
    },
    [this](const itk::EventObject& event)
    {
      this->OnClickGesture(event);
    });
  this->SetDisplayActionEventHandler(std::move(handler));

  auto displayActionEventHandler = this->GetDisplayActionEventHandler();
  if (nullptr != displayActionEventHandler)
  {
    displayActionEventHandler->InitActions((this->GetMultiWidgetName() + NAMESPACE_DELIMITER).toStdString());
  }
}

bool QmitkMxNMultiWidget::IsNavTarget(QmitkMxNSyncDimension dimension,
                                      const mitk::BaseRenderer* sender,
                                      const mitk::BaseRenderer* target) const
{
  // Only this editor's cells participate, in both roles: every editor's
  // broadcast observes every interaction event application-wide, so
  // admitting foreign renderers here would double-handle windows that
  // their own editor's handler already serves.
  const auto editorPrefix = this->GetMultiWidgetName() + NAMESPACE_DELIMITER;
  const auto senderId = QString::fromUtf8(sender->GetName());
  const auto targetId = QString::fromUtf8(target->GetName());
  if (!senderId.startsWith(editorPrefix) || !targetId.startsWith(editorPrefix))
  {
    return false;
  }

  // A cell always receives its own gesture; an unlinked cell is thereby a
  // singleton group and behaves desynchronized without extra bookkeeping.
  if (sender == target)
  {
    return true;
  }

  // A link on an axis without meaning in a cell's render mode stays inactive.
  if (!IsAxisApplicableTo(sender, QmitkMxNSyncAxisOf(dimension))
      || !IsAxisApplicableTo(target, QmitkMxNSyncAxisOf(dimension)))
  {
    return false;
  }

  const auto senderLinks = m_CellSyncLinks.find(senderId);
  const auto targetLinks = m_CellSyncLinks.find(targetId);
  if (senderLinks == m_CellSyncLinks.end() || targetLinks == m_CellSyncLinks.end())
  {
    return false;
  }
  const auto& senderGroup = senderLinks->second.groups[DimensionIndex(dimension)];
  const auto& targetGroup = targetLinks->second.groups[DimensionIndex(dimension)];
  return senderGroup.has_value() && targetGroup.has_value() && *senderGroup == *targetGroup;
}

mitk::DisplayActionEventFunctions::LevelWindowScope QmitkMxNMultiWidget::WindowingScopeOf(
  const mitk::BaseRenderer* sender) const
{
  using mitk::DisplayActionEventFunctions::LevelWindowScope;

  const auto editorPrefix = this->GetMultiWidgetName() + NAMESPACE_DELIMITER;
  const auto senderId = QString::fromUtf8(sender->GetName());
  if (!senderId.startsWith(editorPrefix))
  {
    return LevelWindowScope::Foreign;
  }

  const auto senderLinks = m_CellSyncLinks.find(senderId);
  if (senderLinks == m_CellSyncLinks.end()
      || !senderLinks->second.groups[DimensionIndex(QmitkMxNSyncDimension::Windowing)].has_value())
  {
    return LevelWindowScope::Ungrouped;
  }
  return LevelWindowScope::Grouped;
}

bool QmitkMxNMultiWidget::IsWindowingTarget(const mitk::BaseRenderer* sender,
                                            const mitk::BaseRenderer* target) const
{
  const auto editorPrefix = this->GetMultiWidgetName() + NAMESPACE_DELIMITER;
  const auto senderId = QString::fromUtf8(sender->GetName());
  const auto targetId = QString::fromUtf8(target->GetName());
  if (!senderId.startsWith(editorPrefix) || !targetId.startsWith(editorPrefix))
  {
    return false;
  }
  if (!IsAxisApplicableTo(sender, QmitkMxNSyncAxis::Windowing)
      || !IsAxisApplicableTo(target, QmitkMxNSyncAxis::Windowing))
  {
    return false;
  }

  const auto senderLinks = m_CellSyncLinks.find(senderId);
  const auto targetLinks = m_CellSyncLinks.find(targetId);
  if (senderLinks == m_CellSyncLinks.end() || targetLinks == m_CellSyncLinks.end())
  {
    return false;
  }
  const auto& senderGroup = senderLinks->second.groups[DimensionIndex(QmitkMxNSyncDimension::Windowing)];
  const auto& targetGroup = targetLinks->second.groups[DimensionIndex(QmitkMxNSyncDimension::Windowing)];
  return senderGroup.has_value() && targetGroup.has_value() && *senderGroup == *targetGroup;
}

QmitkRenderWindow* QmitkMxNMultiWidget::GetRenderWindow(const QString& widgetName) const
{
  if ("axial" == widgetName || "sagittal" == widgetName || "coronal" == widgetName || "3d" == widgetName)
  {
    return this->RenderWindowForMode("3d" == widgetName ? RenderMode::ThreeD : RenderMode::TwoD);
  }

  return QmitkAbstractMultiWidget::GetRenderWindow(widgetName);
}

QmitkRenderWindow* QmitkMxNMultiWidget::GetRenderWindow(const mitk::AnatomicalPlane& /*orientation*/) const
{
  // Cells are not bound to a plane; any plane asks for a 2D cell.
  return this->RenderWindowForMode(RenderMode::TwoD);
}

QmitkRenderWindow* QmitkMxNMultiWidget::RenderWindowForMode(RenderMode mode) const
{
  // No active cell while a layout is being rebuilt; its event pump can still
  // deliver a caller that asks.
  const auto activeWidget = this->GetActiveRenderWindowWidget();
  if (nullptr == activeWidget)
  {
    return nullptr;
  }

  // The active cell wins when it renders in the requested mode, so the user
  // chooses which cell e.g. volume visualization controls. Callers asking
  // for a plane use the window as a 2D slice, so a 3D active cell defers to
  // the first 2D cell; with no cell in the mode, the active cell keeps the
  // result non-null.
  const auto wantsThreeD = RenderMode::ThreeD == mode;
  if (IsThreeD(RendererOf(activeWidget.get())) == wantsThreeD)
  {
    return activeWidget->GetRenderWindow();
  }
  std::function<QmitkRenderWindowWidget*(const QSplitter*)> findFirst =
    [&](const QSplitter* split) -> QmitkRenderWindowWidget*
  {
    for (int i = 0; i < split->count(); ++i)
    {
      auto* child = split->widget(i);
      if (const auto* sub = dynamic_cast<const QSplitter*>(child))
      {
        if (auto* found = findFirst(sub))
        {
          return found;
        }
      }
      else if (auto* cell = dynamic_cast<QmitkRenderWindowWidget*>(child))
      {
        if (IsThreeD(RendererOf(cell)) == wantsThreeD)
        {
          return cell;
        }
      }
    }
    return nullptr;
  };
  const auto* root = this->RootSplitter();
  auto* match = nullptr != root ? findFirst(root) : nullptr;
  return nullptr != match ? match->GetRenderWindow() : activeWidget->GetRenderWindow();
}

void QmitkMxNMultiWidget::SetActiveRenderWindowWidget(RenderWindowWidgetPointer activeRenderWindowWidget)
{
  auto currentActiveRenderWindowWidget = GetActiveRenderWindowWidget();
  if (currentActiveRenderWindowWidget == activeRenderWindowWidget)
  {
    return;
  }

  QmitkAbstractMultiWidget::SetActiveRenderWindowWidget(activeRenderWindowWidget);

  // The frame color carries group identity, not active-ness; the active cell is
  // marked by white corner brackets the overlay paints. Restyle every cell and
  // repaint the overlays so the brackets follow the active-cell change.
  this->RefreshFrameColors();
}

void QmitkMxNMultiWidget::InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera)
{
  // A layout rebuild in progress has no active cell yet; it initializes the
  // cells it creates itself.
  const auto activeWidget = this->GetActiveRenderWindowWidget();
  if (nullptr == activeWidget)
  {
    return;
  }

  auto* renderingManager = mitk::RenderingManager::GetInstance();
  mitk::TimeStepType imageTimeStep = 0;
  if (!resetCamera)
  {
    // The re-initialization resets the global time navigation; the time step selected before stays.
    const mitk::TimePointType currentTimePoint = renderingManager->GetTimeNavigationController()->GetSelectedTimePoint();
    if (geometry->IsValidTimePoint(currentTimePoint))
    {
      imageTimeStep = geometry->TimePointToTimeStep(currentTimePoint);
    }
  }

  // A 3D active cell cannot stand in for the slice cells, so the first 2D cell
  // takes the geometry too; the active 3D cell takes it as well so it shows
  // the new geometry when it returns to 2D. Both are the same window when the
  // active cell is 2D or no 2D cell exists.
  auto* const activeWindow = activeWidget->GetRenderWindow();
  auto* const twoDWindow = this->RenderWindowForMode(RenderMode::TwoD);
  std::vector<QString> windowIds;
  for (auto* window : { twoDWindow, activeWindow })
  {
    const auto windowId = nullptr != window ? QString::fromUtf8(window->GetRenderer()->GetName()) : QString();
    if (!windowId.isEmpty() && windowIds.end() == std::find(windowIds.begin(), windowIds.end(), windowId))
    {
      windowIds.push_back(windowId);
    }
  }

  if (resetCamera)
  {
    this->InitializeCells(windowIds, geometry);
  }
  else
  {
    {
      // Not an own initialization: ViewGeometryChangedEvent reports these windows as kept, and
      // the editor treats them as it treats the same re-initialization made by anyone else.
      mitk::ViewGeometryChangeScope scope(*renderingManager);
      for (const auto& windowId : windowIds)
      {
        renderingManager->InitializeView(
          this->GetRenderWindowWidget(windowId)->GetRenderWindow()->GetVtkRenderWindow(), geometry, false);
      }
    }
    renderingManager->GetTimeNavigationController()->GetStepper()->SetPos(static_cast<unsigned int>(imageTimeStep));
  }
}

void QmitkMxNMultiWidget::SetInteractionReferenceGeometry(const mitk::TimeGeometry* referenceGeometry)
{
  // Set the interaction reference referenceGeometry for all render windows.
  auto allRenderWindows = this->GetRenderWindows();
  for (auto& renderWindow : allRenderWindows)
  {
    auto* baseRenderer = mitk::BaseRenderer::GetInstance(renderWindow->GetVtkRenderWindow());
    baseRenderer->SetInteractionReferenceGeometry(referenceGeometry);
  }
}

bool QmitkMxNMultiWidget::HasCoupledRenderWindows() const
{
  return false;
}

void QmitkMxNMultiWidget::SetSelectedPosition(const mitk::Point3D& newPosition,
                                              mitk::SelectedPositionScope scope,
                                              const QString& widgetName)
{
  this->CheckSelectedPositionArguments(scope, widgetName);

  switch (scope)
  {
    case mitk::SelectedPositionScope::Global:
      mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(newPosition, newPosition);
      break;
    case mitk::SelectedPositionScope::AllWindows:
    {
      NavigationWrite write(this);
      bool global = false;
      for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
      {
        for (const auto dimension : { QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
        {
          const auto group = this->NavigationGroupOf(windowId, dimension);
          const bool slice = QmitkMxNSyncDimension::Slice == dimension;
          if (group.has_value() && QmitkMxNGlobalGroupId == *group)
          {
            global = true;
          }
          else if (group.has_value())
          {
            (slice ? m_GroupCutPoints : m_GroupCursors)[*group] = newPosition;
          }
          else
          {
            (slice ? m_CellCutPoints : m_CellCursors)[windowId] = newPosition;
          }
        }
      }
      if (global)
      {
        mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(newPosition, newPosition);
      }
      this->ProjectNavigation();
      break;
    }
    case mitk::SelectedPositionScope::ActiveWindow:
      this->ClickAt(this->SelectedPositionCell()->GetWidgetName(), newPosition);
      break;
    case mitk::SelectedPositionScope::Window:
      this->ClickAt(this->SelectedPositionWindowId(widgetName), newPosition);
      break;
  }
}

mitk::Point3D QmitkMxNMultiWidget::GetSelectedPosition(mitk::SelectedPositionScope scope,
                                                      const QString& widgetName) const
{
  this->CheckSelectedPositionArguments(scope, widgetName);

  switch (scope)
  {
    case mitk::SelectedPositionScope::Global:
      return mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCursor();
    case mitk::SelectedPositionScope::ActiveWindow:
      return this->CursorOf(this->SelectedPositionCell()->GetWidgetName());
    case mitk::SelectedPositionScope::Window:
      return this->CursorOf(this->SelectedPositionWindowId(widgetName));
    case mitk::SelectedPositionScope::AllWindows:
      break;
  }

  mitkThrow() << "The selected position of all windows is not a single point.";
}

QmitkMxNMultiWidget::RenderWindowWidgetPointer QmitkMxNMultiWidget::SelectedPositionCell() const
{
  // ActiveWindow acts as a click, and a 3D cell shows no slices, so a click there would move no
  // slice: a 3D active cell defers to the first 2D cell, if the editor has one.
  auto* const window = this->RenderWindowForMode(RenderMode::TwoD);
  if (nullptr == window)
  {
    mitkThrowException(mitk::NoRenderWindowException) << "The editor has no render window for a selected position.";
  }
  return this->GetRenderWindowWidget(QString::fromUtf8(window->GetRenderer()->GetName()));
}

QString QmitkMxNMultiWidget::SelectedPositionWindowId(const QString& widgetName) const
{
  // The arguments were checked through GetRenderWindow, which also resolves the aliases.
  return QString::fromUtf8(this->GetRenderWindow(widgetName)->GetRenderer()->GetName());
}

void QmitkMxNMultiWidget::SetCrosshairVisibility(bool visible)
{
  m_CrosshairVisibility = visible;

  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    try
    {
      renderWindowWidget->SetCrosshairVisibility(visible);
    }
    catch (const mitk::Exception& e)
    {
      // The crosshair node reaches the data storage when the editor part opens
      // (EnableCrosshair); until then a cell has no crosshair to show or hide.
      MITK_WARN << "Crosshair visibility for " << windowId.toStdString()
                << " ignored: " << e.GetDescription();
    }
  }

  emit CrosshairVisibilityChanged(visible);
}

bool QmitkMxNMultiWidget::GetCrosshairVisibility() const
{
  return m_CrosshairVisibility;
}

void QmitkMxNMultiWidget::SetCrosshairGap(unsigned int gapSize)
{
  m_CrosshairGap = gapSize;

  auto renderWindowWidgets = this->GetRenderWindowWidgets();
  for (const auto& renderWindowWidget : renderWindowWidgets)
  {
    renderWindowWidget.second->SetCrosshairGap(gapSize);
  }
}

void QmitkMxNMultiWidget::ResetCrosshair()
{
  auto dataStorage = GetDataStorage();
  if (nullptr == dataStorage)
  {
    return;
  }

  // get the specific render window that sent the signal
  QmitkRenderWindow* renderWindow = qobject_cast<QmitkRenderWindow*>(sender());
  if (nullptr == renderWindow)
  {
    return;
  }

  this->RunOwnInitialization({ QString::fromUtf8(renderWindow->GetRenderer()->GetName()) }, InitEffect::Fit, [&]()
  {
    mitk::RenderingManager::GetInstance()->InitializeViewByBoundingObjects(renderWindow->GetVtkRenderWindow(), dataStorage);
  });

  // Resetting the rotation mode would switch to a MITK scheme, so PACS mode
  // is left alone here.
  if (!IsPACSScheme(this->GetInteractionScheme()))
  {
    this->SetWidgetPlaneMode(QmitkCrosshairRotationMode::None);
  }
}

void QmitkMxNMultiWidget::SetWidgetPlaneMode(QmitkCrosshairRotationMode mode)
{
  switch (mode)
  {
    case QmitkCrosshairRotationMode::None:
      this->SetInteractionScheme(mitk::InteractionSchemeSwitcher::MITKStandard);
      break;
    case QmitkCrosshairRotationMode::Single:
      this->SetInteractionScheme(mitk::InteractionSchemeSwitcher::MITKRotationUncoupled);
      break;
    case QmitkCrosshairRotationMode::Coupled:
      this->SetInteractionScheme(mitk::InteractionSchemeSwitcher::MITKRotationCoupled);
      break;
  }
}

void QmitkMxNMultiWidget::EnableCrosshair()
{
  m_CrosshairEnabled = true;

  auto renderWindowWidgets = this->GetRenderWindowWidgets();
  for (const auto& renderWindowWidget : renderWindowWidgets)
  {
    renderWindowWidget.second->EnableCrosshair();
  }
}

void QmitkMxNMultiWidget::DisableCrosshair()
{
  m_CrosshairEnabled = false;

  auto renderWindowWidgets = this->GetRenderWindowWidgets();
  for (const auto& renderWindowWidget : renderWindowWidgets)
  {
    renderWindowWidget.second->DisableCrosshair();
  }
}

//////////////////////////////////////////////////////////////////////////
// PUBLIC SLOTS
// MOUSE EVENTS
//////////////////////////////////////////////////////////////////////////
void QmitkMxNMultiWidget::wheelEvent(QWheelEvent* e)
{
  emit WheelMoved(e);
}

void QmitkMxNMultiWidget::mousePressEvent(QMouseEvent*)
{
  // nothing here, but necessary for mouse interactions (.xml-configuration files)
}

void QmitkMxNMultiWidget::moveEvent(QMoveEvent* e)
{
  QWidget::moveEvent(e);

  // it is necessary to readjust the position of the overlays as the MultiWidget has moved
  // unfortunately it's not done by QmitkRenderWindow::moveEvent -> must be done here
  emit Moved();
}

//////////////////////////////////////////////////////////////////////////
// PRIVATE
//////////////////////////////////////////////////////////////////////////
void QmitkMxNMultiWidget::SetLayoutImpl()
{
  // The maximized cell is a view state over the current grid; the grid is about
  // to change underneath it, so drop it rather than leave siblings hidden.
  this->SetMaximizedCell(QString());

  // The grid is rebuilt in the order the user reads the current tree, with new
  // cells appended. The window ids cannot stand in for that order: grid
  // operations and loaded documents leave ids that do not sort the way the
  // cells sit on screen.
  std::vector<QString> readingOrder;
  for (const auto& [id, rect] : this->GetNormalizedCellRects())
  {
    readingOrder.push_back(id);
  }

  const int requiredRenderWindowWidgets = this->GetRowCount() * this->GetColumnCount();
  const int existingRenderWindowWidgets = this->GetRenderWindowWidgets().size();

  int difference = requiredRenderWindowWidgets - existingRenderWindowWidgets;
  std::vector<QString> newCells;
  while (0 < difference)
  {
    newCells.push_back(this->CreateRenderWindowWidget()->GetWidgetName());
    readingOrder.push_back(newCells.back());
    --difference;
  }

  if (0 > difference)
  {
    // A shrink trims from the end in reading order, so the cells the user
    // sees first survive.
    const auto excess = std::min<std::size_t>(-difference, readingOrder.size());
    for (auto it = readingOrder.end() - excess; it != readingOrder.end(); ++it)
    {
      const auto cell = this->GetRenderWindowWidget(*it);
      if (nullptr == cell)
      {
        MITK_WARN << "SetLayout: reading-order cell '" << it->toStdString()
                  << "' no longer resolves - skipping.";
        continue;
      }
      this->DetachAndDestroyCell(cell.get());
      ++difference;
    }
    readingOrder.resize(readingOrder.size() - excess);

    if (0 > difference)
    {
      MITK_WARN << "SetLayout: cannot shrink to " << requiredRenderWindowWidgets
                << " cells - " << this->GetNumberOfRenderWindowWidgets()
                << " cells remain. Layout dimensions ("
                << this->GetRowCount() << "x" << this->GetColumnCount()
                << ") are now out of sync with the cell count. Use ApplyLayout "
                   "or RollBackToSingleDefaultCell to recover a consistent state.";
    }
  }

  this->BuildGridTree(readingOrder);
  this->FitNewCellsToTheirSize(newCells);

  if (auto firstCell = this->FirstCellInReadingOrder())
  {
    this->SetActiveRenderWindowWidget(firstCell);
  }

  // Layout-tracking furniture (layout editor, sync plates) follows this signal;
  // without it a shrink leaves them rendering removed cells.
  this->ConfigureLayoutSplitters();
  emit LayoutChanged();
}

QmitkAbstractMultiWidget::RenderWindowWidgetPointer QmitkMxNMultiWidget::CreateRenderWindowWidget()
{
  // Pick the smallest non-negative 'i' such that
  // '<multiWidgetName>__widget<i>' is not already registered in this editor.
  // Replaces the old 'widget<count>' form, which silently collided when
  // custom-id'd cells already used the same index (e.g. existing
  // {widget0, widget3} + adding a 4th cell would have produced 'widget3'
  // again, which std::map::insert silently rejects).
  const auto prefix = this->GetMultiWidgetName() + NAMESPACE_DELIMITER + QStringLiteral("widget");
  std::size_t i = 0;
  while (this->GetRenderWindowWidget(prefix + QString::number(i)) != nullptr)
  {
    ++i;
  }

  // The positional convenience overload owns the editor's "default group 1"
  // convention: the cell is placed into engine sync-group 1 right after
  // construction. The explicit-id overload stays free of side effects so
  // ApplyLayout can move the cell to its document-declared group
  // without churning through an intermediate group-1 placement.
  const auto id = prefix + QString::number(i);
  auto renderWindowWidget = this->CreateRenderWindowWidget(id, mitk::AnatomicalPlane::Sagittal);
  this->SetSynchronizationGroup(renderWindowWidget->GetUtilityWidget()->GetNodeSelectionWidget(), 1);

  // A new cell links every dimension to where it rests (GetRestSyncGroup). Index 1 is
  // registered before the first cell (InitializeMultiWidget adds it ahead of SetLayout, and the
  // SetSynchronizationGroup call above auto-creates it otherwise), so the default group always
  // resolves. This lives in the positional overload only: the explicit-id overload stays
  // side-effect-free so ApplyLayout honors a loaded document's links verbatim.
  auto& links = m_CellSyncLinks[id];
  for (const auto dimension : QmitkMxNAllSyncDimensions)
  {
    links.groups[DimensionIndex(dimension)] = this->GetRestSyncGroup(dimension);
  }
  // On 'global' the cell shows the application's position and never moves it by joining; the
  // values it started with as a group of one would come back stale if it left again.
  m_CellCutPoints.erase(id);
  m_CellCursors.erase(id);
  this->ProjectNavigation();
  return renderWindowWidget;
}

QmitkAbstractMultiWidget::RenderWindowWidgetPointer QmitkMxNMultiWidget::CreateRenderWindowWidget(const QString& id,
                                              mitk::AnatomicalPlane viewDirection)
{
  if (id.isEmpty())
  {
    mitkThrow() << "CreateRenderWindowWidget: id must not be empty.";
  }

  // Guards in-process API misuse (an unqualified bare name slipping through);
  // document-driven creation is additionally gated by ValidateIdsHavePrefix.
  const auto requiredPrefix = this->GetMultiWidgetName() + NAMESPACE_DELIMITER;
  if (!id.startsWith(requiredPrefix))
  {
    mitkThrow() << "CreateRenderWindowWidget: id '" << id.toStdString()
                << "' does not start with this editor's required prefix '"
                << requiredPrefix.toStdString() << "'.";
  }

  // Use the public lookup rather than reaching into m_RenderWindowWidgets so
  // the canonical accessor stays the single source of truth for what is
  // registered.
  if (this->GetRenderWindowWidget(id) != nullptr)
  {
    mitkThrow() << "CreateRenderWindowWidget: a render window with name '"
                << id.toStdString() << "' already exists in this editor.";
  }

  // create the render window widget and connect signal / slot
  // A new widget starts with no stylesheet, so any colour remembered for this
  // id belongs to a cell that no longer exists.
  m_CellBorderColors.erase(id);
  this->TickLayoutLoadFeedbackCell();

  RenderWindowWidgetPointer renderWindowWidget = std::make_shared<QmitkRenderWindowWidget>(
    this, id, this->GetDataStorage(), viewDirection);
  // The cell's plane label is drawn by the Qt overlay in the same layer as the
  // slice readout (so the two align); the VTK corner annotation, which would
  // otherwise show the internal cell id, is blanked to avoid a second, stale
  // label in the OpenGL scene.
  renderWindowWidget->SetCornerAnnotationText(std::string());
  this->AddRenderWindowWidget(id, renderWindowWidget);
  m_SeenRenderModes[id] = this->GetRenderMode(id);

  renderWindowWidget->GetRenderWindow()->installEventFilter(this);

  // The catch-all: a slice change no gesture of this editor made (see OnCellSliceChanged).
  auto onSliceChanged = itk::FunctionCommand::New();
  onSliceChanged->SetCallback([this, id](const itk::EventObject&) { this->OnCellSliceChanged(id); });
  m_SliceObserverTags[id] = renderWindowWidget->GetSliceNavigationController()->AddObserver(
    mitk::SliceNavigationController::GeometrySliceEvent(nullptr, 0), onSliceChanged);

  // A new cell is a group of one: it starts with what its construction shows, and its cursor
  // where its slices cut.
  if (const auto cutPoint = this->CutPointShownBy(id); cutPoint.has_value())
  {
    m_CellCutPoints[id] = *cutPoint;
    m_CellCursors[id] = *cutPoint;
    renderWindowWidget->SetCrosshairPosition(*cutPoint);
  }

  auto renderWindow = renderWindowWidget->GetRenderWindow();

  QmitkRenderWindowUtilityWidget* utilityWidget = new QmitkRenderWindowUtilityWidget(this, renderWindow, this->GetDataStorage());
  renderWindowWidget->AddUtilityWidget(utilityWidget);

  // Viewport furniture: one proximity controller and one composite overlay
  // per cell, both children of the cell (they die with it; the editor
  // reaches them via findChild, so no pointer bookkeeping can go stale).
  auto* proximity = new QmitkRenderWindowProximity(renderWindowWidget.get(), renderWindowWidget.get());
  proximity->AddEventSource(renderWindow);
  proximity->SetSuppressed(m_CleanView);

  auto* cellOverlay = new QmitkMxNCellOverlay(renderWindowWidget.get(), this, proximity);
  cellOverlay->SetReadoutVisible(m_LevelWindowReadoutVisible);
  cellOverlay->SetTitleVisible(m_WindowTitlesVisible);
  cellOverlay->SetCleanView(m_CleanView);
  cellOverlay->SetNavigatorExpanded(m_NavigatorExpanded);

  // ApplyLayout names a cell after creating it, so the strip follows the name
  // rather than reading it once.
  utilityWidget->SetTitleVisible(m_WindowTitlesVisible);
  utilityWidget->SetTitle(renderWindowWidget->GetDisplayName());
  connect(renderWindowWidget.get(), &QmitkRenderWindowWidget::DisplayNameChanged,
          utilityWidget, &QmitkRenderWindowUtilityWidget::SetTitle);

  // The utility row auto-hides into a top-edge strip; approaching the top
  // reveals it as a floating panel, so the render window never resizes.
  renderWindowWidget->SetUtilityWidgetAutoHide(true);
  proximity->AddEventSource(utilityWidget);

  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::PopupVisibilityChanged,
          proximity, &QmitkRenderWindowProximity::SetPinned);

  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::CleanViewToggled,
          this, &QmitkMxNMultiWidget::SetCleanView);
  connect(this, &QmitkMxNMultiWidget::CleanViewChanged,
          utilityWidget, &QmitkRenderWindowUtilityWidget::SetCleanViewChecked);
  utilityWidget->SetCleanViewChecked(m_CleanView);

  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::NavigatorToggled,
          this, &QmitkMxNMultiWidget::SetNavigatorExpanded);
  connect(this, &QmitkMxNMultiWidget::NavigatorExpandedChanged,
          utilityWidget, &QmitkRenderWindowUtilityWidget::SetNavigatorChecked);
  utilityWidget->SetNavigatorChecked(m_NavigatorExpanded);

  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::CrosshairToggled,
          this, &QmitkMxNMultiWidget::SetCrosshairVisibility);
  connect(this, &QmitkMxNMultiWidget::CrosshairVisibilityChanged,
          utilityWidget, &QmitkRenderWindowUtilityWidget::SetCrosshairChecked);
  utilityWidget->SetCrosshairChecked(m_CrosshairVisibility);
  renderWindowWidget->SetCrosshairVisibility(m_CrosshairVisibility);
  renderWindowWidget->SetCrosshairGap(m_CrosshairGap);
  if (m_CrosshairEnabled)
  {
    renderWindowWidget->EnableCrosshair();
  }

  // Maximizing is the one per-cell toggle in the strip, so the cell's id is
  // bound here; every strip then mirrors the single maximized cell, which is
  // what lets any of them restore the grid.
  const QString cellId = renderWindowWidget->GetWidgetName();
  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::MaximizeToggled,
          this, [this, cellId](bool maximized) {
            this->SetMaximizedCell(maximized ? cellId : QString());
          });
  connect(this, &QmitkMxNMultiWidget::MaximizedCellChanged,
          utilityWidget, [utilityWidget, cellId](const QString& maximizedId) {
            utilityWidget->SetMaximizeChecked(maximizedId == cellId);
          });
  utilityWidget->SetMaximizeChecked(m_MaximizedCell == cellId);

  // Initialize the node selection widget with all nodes. The cell is left
  // unattached to any sync group; placement into a group is the caller's
  // responsibility (the positional overload assigns group 1; ApplyLayout
  // assigns the document-declared target group). This keeps the
  // explicit-name path free of side-effects so it does not auto-create a
  // phantom group 1 for documents that never reference it.
  utilityWidget->GetNodeSelectionWidget()->SelectAll();

  // LayoutDesignChanged is deliberately not connected: the layout manager's
  // generic designs rebuild the splitter tree behind this editor's grid,
  // maximize and layout-document state.
  connect(renderWindow, &QmitkRenderWindow::ResetView, this, &QmitkMxNMultiWidget::ResetCrosshair);
  connect(renderWindow, &QmitkRenderWindow::CrosshairVisibilityChanged, this, &QmitkMxNMultiWidget::SetCrosshairVisibility);

  // The cell's sync barcode toggles the editor-wide layout editor; the view
  // hosting it lives above this module, so the request is only relayed.
  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::LayoutEditorRequested, this,
          [this]() { emit LayoutEditorRequested(LayoutEditorRequest::Toggle); });

  // Pointing at an axis in one cell's barcode asks a question about the whole
  // layout, so the strip only reports and the editor answers in every cell.
  // The strip also says whose barcode it is, so arrange mode can mark the
  // cells sharing that cell's synchronization on the pointed-at axis.
  connect(utilityWidget, &QmitkRenderWindowUtilityWidget::SyncPeekHovered, this,
          [this, id](bool overStrip, std::optional<QmitkMxNSyncAxis> axis)
          {
            if (overStrip)
            {
              m_SyncPeekHoverCell = id;
            }
            this->OnSyncPeekHovered(overStrip, axis);
          });

  this->ApplyLayoutLocksToCell(*renderWindowWidget);

  return renderWindowWidget;
}

namespace
{
  // Even distribution for a freshly built splitter: every splitter of a
  // SetLayout grid and the new bottom row of AddGridRow, so a grid op and a
  // fresh SetLayout size cells identically.
  void DistributeSplitterEvenly(QSplitter* splitter)
  {
    QList<int> sizes;
    for (int i = 0; i < splitter->count(); ++i)
    {
      sizes.append(1000);
    }
    splitter->setSizes(sizes);
  }

  // Give the just-added trailing child a fair, non-zero size (matching an
  // existing sibling) while leaving the other children's divider positions
  // untouched - the grid ops must not move existing cells. A widget added to an
  // unrealized (never-shown) splitter otherwise reports size 0, which
  // SerializeLayout would emit and ApplyLayout would reject ("size must be
  // >= 1"); blanket even re-distribution would instead discard the user's
  // divider positions.
  void SizeNewTrailingChild(QSplitter* splitter)
  {
    auto sizes = splitter->sizes();
    if (sizes.size() >= 2)
    {
      sizes.last() = sizes.first();
      splitter->setSizes(sizes);
    }
  }
}

void QmitkMxNMultiWidget::BuildGridTree(const std::vector<QString>& readingOrder)
{
  this->GetMultiWidgetLayoutManager()->ClearLayout();

  auto* hBoxLayout = new QHBoxLayout(this);
  hBoxLayout->setContentsMargins({});
  auto* rootSplitter = new QSplitter(Qt::Vertical);
  hBoxLayout->addWidget(rootSplitter);

  const int rows = this->GetRowCount();
  const int columns = this->GetColumnCount();
  auto next = readingOrder.begin();
  for (int row = 0; row < rows && next != readingOrder.end(); ++row)
  {
    auto* rowSplitter = new QSplitter(Qt::Horizontal);
    for (int column = 0; column < columns && next != readingOrder.end(); ++column, ++next)
    {
      const auto cell = this->GetRenderWindowWidget(*next);
      if (nullptr == cell)
      {
        mitkThrow() << "BuildGridTree: no render window '" << next->toStdString() << "' in this editor.";
      }
      rowSplitter->addWidget(cell.get());
      cell->show();
    }
    DistributeSplitterEvenly(rowSplitter);
    rootSplitter->addWidget(rowSplitter);
  }
  DistributeSplitterEvenly(rootSplitter);
}

QmitkAbstractMultiWidget::RenderWindowWidgetPointer QmitkMxNMultiWidget::FirstCellInReadingOrder() const
{
  const auto rects = this->GetNormalizedCellRects();
  return rects.empty() ? nullptr : this->GetRenderWindowWidget(rects.front().first);
}

void QmitkMxNMultiWidget::SetMaximizedCell(const QString& windowId)
{
  auto* root = this->RootSplitter();
  if (nullptr == root)
  {
    // Nothing to maximize without a tree. No maximize state can be pending
    // here: every path that replaces the tree resets the maximize first.
    return;
  }

  // Leave any current maximize first, so switching cells never stacks two.
  auto restoreGrid = [this]()
  {
    for (const auto& [splitter, sizes] : m_PreMaximizeSizes)
    {
      // Every tree rebuild resets the maximize first, so the captured
      // splitters are alive here; the guarded pointer only keeps a broken
      // invariant from turning into a use-after-free.
      if (nullptr == splitter)
      {
        continue;
      }
      for (int i = 0; i < splitter->count(); ++i)
      {
        splitter->widget(i)->show();
      }
      splitter->setSizes(sizes);
    }
    m_PreMaximizeSizes.clear();
  };
  restoreGrid();

  const auto cells = this->GetRenderWindowWidgets();
  const auto target = cells.find(windowId);
  QmitkRenderWindowWidget* maximized = windowId.isEmpty() || target == cells.end()
    ? nullptr
    : target->second.get();

  // Only the siblings along the target's ancestor chain are hidden, so only
  // the splitters on that chain change their sizes; a hidden sibling subtree
  // keeps its inner proportions. Hiding a child zeroes its splitter size,
  // which would otherwise both lose the user's divider positions and put an
  // unloadable size 0 into a saved layout, so each chain splitter's sizes are
  // captured first.
  for (QWidget* onPath = maximized; nullptr != onPath && onPath != root;)
  {
    auto* splitter = qobject_cast<QSplitter*>(onPath->parentWidget());
    if (nullptr == splitter)
    {
      MITK_WARN << "SetMaximizedCell: window '" << windowId.toStdString()
                << "' is not part of the layout tree; restoring the grid.";
      restoreGrid();
      maximized = nullptr;
      break;
    }

    m_PreMaximizeSizes.emplace_back(splitter, splitter->sizes());
    for (int i = 0; i < splitter->count(); ++i)
    {
      auto* child = splitter->widget(i);
      if (child != onPath)
      {
        child->hide();
      }
    }
    onPath = splitter;
  }

  const QString resolved = nullptr != maximized ? windowId : QString();
  if (resolved == m_MaximizedCell)
  {
    return;
  }

  m_MaximizedCell = resolved;
  emit MaximizedCellChanged(m_MaximizedCell);
}

QString QmitkMxNMultiWidget::GetMaximizedCell() const
{
  return m_MaximizedCell;
}

void QmitkMxNMultiWidget::ConfigureLayoutSplitters()
{
  auto* root = this->RootSplitter();
  if (nullptr == root)
  {
    return;
  }

  // Every rebuild of the splitter tree ends here, so this is where the
  // Proportions lock reaches handles that did not exist before.
  const bool handlesEnabled = !m_LayoutLocks.testFlag(QmitkMxNLayoutLock::Proportions);
  std::function<void(QSplitter*)> walk = [this, &walk, handlesEnabled](QSplitter* split)
  {
    // Signal to signal, and deliberately not a lambda: Qt honours
    // Qt::UniqueConnection only for member-function connections, so a functor
    // here would silently stack another connection every time the tree is
    // re-walked, and one drag would then emit once per structural change the
    // editor has seen. The arity difference is fine - a connection may drop
    // trailing arguments.
    connect(split, &QSplitter::splitterMoved,
            this, &QmitkMxNMultiWidget::LayoutProportionsChanged, Qt::UniqueConnection);
    split->setChildrenCollapsible(false);

    for (int i = 0; i < split->count(); ++i)
    {
      split->handle(i)->setEnabled(handlesEnabled);
      if (auto* sub = dynamic_cast<QSplitter*>(split->widget(i)))
      {
        walk(sub);
      }
    }
  };

  walk(root);
}

std::vector<std::pair<QString, QRectF>> QmitkMxNMultiWidget::GetNormalizedCellRects() const
{
  std::vector<std::pair<QString, QRectF>> rects;

  const auto* root = this->RootSplitter();
  if (nullptr == root)
  {
    return rects;
  }

  // Recursion mirrors SerializeSplitter's walk, and reads the same sizes it
  // serializes - including the pre-maximize capture, so a maximized editor
  // still reports the grid it will return to instead of one full-width cell
  // and a row of zeroes.
  std::function<void(const QSplitter*, const QRectF&)> walk =
    [this, &rects, &walk](const QSplitter* split, const QRectF& area)
  {
    QList<int> sizes = split->sizes();
    for (const auto& [captured, capturedSizes] : m_PreMaximizeSizes)
    {
      if (captured == split)
      {
        sizes = capturedSizes;
        break;
      }
    }

    const int total = std::accumulate(sizes.begin(), sizes.end(), 0);
    const bool vertical = split->orientation() == Qt::Vertical;
    const int count = split->count();

    double offset = 0.0;
    for (int i = 0; i < count; ++i)
    {
      // An all-zero splitter has no proportions to read; fall back to equal
      // shares so the map still describes the structure.
      const double fraction = total > 0 && i < sizes.size()
        ? static_cast<double>(sizes[i]) / total
        : 1.0 / std::max(1, count);

      const QRectF childArea = vertical
        ? QRectF(area.x(), area.y() + offset * area.height(), area.width(), fraction * area.height())
        : QRectF(area.x() + offset * area.width(), area.y(), fraction * area.width(), area.height());

      auto* child = split->widget(i);
      if (auto* sub = dynamic_cast<const QSplitter*>(child))
      {
        walk(sub, childArea);
      }
      else if (auto* cell = dynamic_cast<const QmitkRenderWindowWidget*>(child))
      {
        rects.emplace_back(cell->GetWidgetName(), childArea);
      }

      offset += fraction;
    }
  };

  walk(root, QRectF(0.0, 0.0, 1.0, 1.0));
  return rects;
}

QSplitter* QmitkMxNMultiWidget::RootSplitter() const
{
  auto* topLayout = this->layout();
  if (nullptr == topLayout || topLayout->count() == 0)
  {
    return nullptr;
  }
  auto* item = topLayout->itemAt(0);
  auto* widget = (nullptr == item) ? nullptr : item->widget();
  return dynamic_cast<QSplitter*>(widget);
}

bool QmitkMxNMultiWidget::ResolveGridShape(int& rows, int& columns) const
{
  rows = 0;
  columns = 0;

  auto* root = this->RootSplitter();
  if (nullptr == root || root->orientation() != Qt::Vertical)
  {
    return false;
  }

  const int rowCount = root->count();
  if (0 == rowCount)
  {
    return false;
  }

  int columnCount = -1;
  for (int r = 0; r < rowCount; ++r)
  {
    auto* rowSplit = dynamic_cast<QSplitter*>(root->widget(r));
    if (nullptr == rowSplit || rowSplit->orientation() != Qt::Horizontal)
    {
      return false;
    }

    const int cells = rowSplit->count();
    if (0 == cells)
    {
      return false;
    }
    for (int c = 0; c < cells; ++c)
    {
      if (nullptr == dynamic_cast<QmitkRenderWindowWidget*>(rowSplit->widget(c)))
      {
        return false;
      }
    }

    if (columnCount < 0)
    {
      columnCount = cells;
    }
    else if (cells != columnCount)
    {
      return false;
    }
  }

  rows = rowCount;
  columns = columnCount;
  return true;
}

void QmitkMxNMultiWidget::DetachAndDestroyCell(QmitkRenderWindowWidget* cell)
{
  if (nullptr == cell)
  {
    return;
  }
  const auto id = cell->GetWidgetName();

  // Read the selection group index before removal: RemoveRenderWindowWidget can
  // drop the cell's last owning reference and destroy it (and its utility
  // widget), after which this read would be use-after-free.
  GroupSyncIndexType selectionIndex = -1;
  if (auto* utility = cell->GetUtilityWidget())
  {
    selectionIndex = utility->GetSyncGroup();
  }

  this->RemoveRenderWindowWidget(id);
  m_CellSyncLinks.erase(id);
  // After the map erase, so the cell is not counted as its own last member.
  this->ReclaimSelectionGroupIfEmpty(selectionIndex);
  this->PruneNavigationValues();
}

void QmitkMxNMultiWidget::ResetActiveIfRemoved(const std::vector<QmitkRenderWindowWidget*>& removalSet)
{
  const auto active = this->GetActiveRenderWindowWidget();
  if (nullptr == active)
  {
    return;
  }

  bool activeRemoved = false;
  for (auto* cell : removalSet)
  {
    if (active.get() == cell)
    {
      activeRemoved = true;
      break;
    }
  }
  if (!activeRemoved)
  {
    return;
  }

  // The top-left cell (tree row 0, column 0) survives both trailing-edge
  // removals, so it is always a valid repoint target.
  auto* root = this->RootSplitter();
  auto* firstRow = (nullptr == root || 0 == root->count())
                     ? nullptr : dynamic_cast<QSplitter*>(root->widget(0));
  auto* survivorWidget = (nullptr == firstRow || 0 == firstRow->count())
                           ? nullptr : dynamic_cast<QmitkRenderWindowWidget*>(firstRow->widget(0));
  if (nullptr == survivorWidget)
  {
    return;
  }
  const auto survivor = this->GetRenderWindowWidget(survivorWidget->GetWidgetName());
  if (nullptr != survivor)
  {
    this->SetActiveRenderWindowWidget(survivor);
  }
}

void QmitkMxNMultiWidget::FinalizeGridSurgery()
{
  int rows = 0;
  int columns = 0;
  if (this->ResolveGridShape(rows, columns))
  {
    this->SetGridDimensions(rows, columns);
  }
  this->ConfigureLayoutSplitters();
  emit LayoutChanged();
}

void QmitkMxNMultiWidget::AddGridColumn()
{
  int rows = 0;
  int columns = 0;
  if (!this->ResolveGridShape(rows, columns))
  {
    MITK_WARN << "AddGridColumn: current layout is not a rectangular grid; no-op.";
    return;
  }

  this->SetMaximizedCell(QString());

  auto* root = this->RootSplitter();
  // The tree is transiently non-rectangular during this loop (already-grown rows
  // have columns+1 cells, later rows still columns). Nothing reads
  // ResolveGridShape mid-loop; the furniture refreshes once, on the
  // LayoutChanged that FinalizeGridSurgery emits.
  std::vector<QString> newCells;
  for (int r = 0; r < rows; ++r)
  {
    auto* rowSplit = dynamic_cast<QSplitter*>(root->widget(r));
    auto cell = this->CreateRenderWindowWidget();
    rowSplit->addWidget(cell.get());
    cell->show();
    SizeNewTrailingChild(rowSplit);
    newCells.push_back(cell->GetWidgetName());
  }

  this->FitNewCellsToTheirSize(newCells);
  this->FinalizeGridSurgery();
}

void QmitkMxNMultiWidget::RemoveGridColumn()
{
  int rows = 0;
  int columns = 0;
  if (!this->ResolveGridShape(rows, columns))
  {
    MITK_WARN << "RemoveGridColumn: current layout is not a rectangular grid; no-op.";
    return;
  }
  if (columns <= 1)
  {
    MITK_WARN << "RemoveGridColumn: a grid must keep at least one column; no-op.";
    return;
  }

  this->SetMaximizedCell(QString());

  auto* root = this->RootSplitter();

  std::vector<QmitkRenderWindowWidget*> removalSet;
  removalSet.reserve(rows);
  for (int r = 0; r < rows; ++r)
  {
    auto* rowSplit = dynamic_cast<QSplitter*>(root->widget(r));
    removalSet.push_back(dynamic_cast<QmitkRenderWindowWidget*>(rowSplit->widget(rowSplit->count() - 1)));
  }

  this->ResetActiveIfRemoved(removalSet);
  for (auto* cell : removalSet)
  {
    this->DetachAndDestroyCell(cell);
  }

  this->FinalizeGridSurgery();
}

void QmitkMxNMultiWidget::AddGridRow()
{
  int rows = 0;
  int columns = 0;
  if (!this->ResolveGridShape(rows, columns))
  {
    MITK_WARN << "AddGridRow: current layout is not a rectangular grid; no-op.";
    return;
  }

  this->SetMaximizedCell(QString());

  auto* root = this->RootSplitter();

  // Build the row fully before attaching it, so the tree is never observably
  // mid-construction (a childless row-split would fail ResolveGridShape and the
  // SerializeLayout walk). QSplitter::addWidget reparents, so the end state is
  // identical to constructing with 'root' as parent, with the trailing
  // placement made explicit.
  auto* rowSplit = new QSplitter(Qt::Horizontal);
  std::vector<QString> newCells;
  for (int c = 0; c < columns; ++c)
  {
    auto cell = this->CreateRenderWindowWidget();
    rowSplit->addWidget(cell.get());
    cell->show();
    newCells.push_back(cell->GetWidgetName());
  }
  DistributeSplitterEvenly(rowSplit);
  root->addWidget(rowSplit);
  rowSplit->show();
  SizeNewTrailingChild(root);

  this->FitNewCellsToTheirSize(newCells);
  this->FinalizeGridSurgery();
}

void QmitkMxNMultiWidget::RemoveGridRow()
{
  int rows = 0;
  int columns = 0;
  if (!this->ResolveGridShape(rows, columns))
  {
    MITK_WARN << "RemoveGridRow: current layout is not a rectangular grid; no-op.";
    return;
  }
  if (rows <= 1)
  {
    MITK_WARN << "RemoveGridRow: a grid must keep at least one row; no-op.";
    return;
  }

  this->SetMaximizedCell(QString());

  auto* root = this->RootSplitter();
  auto* lastRow = dynamic_cast<QSplitter*>(root->widget(rows - 1));

  std::vector<QmitkRenderWindowWidget*> removalSet;
  removalSet.reserve(lastRow->count());
  for (int c = 0; c < lastRow->count(); ++c)
  {
    removalSet.push_back(dynamic_cast<QmitkRenderWindowWidget*>(lastRow->widget(c)));
  }

  this->ResetActiveIfRemoved(removalSet);
  for (auto* cell : removalSet)
  {
    this->DetachAndDestroyCell(cell);
  }

  // The removed cells' owning shared_ptrs are gone, so 'lastRow' is now
  // childless; delete it rather than leave an empty split node. Deleting a
  // splitter that still held cells would be undefined - cells live in shared_ptr
  // control blocks, outside Qt's parent-delete domain.
  delete lastRow;

  this->FinalizeGridSurgery();
}

QmitkAbstractMultiWidget::RenderWindowWidgetPointer QmitkMxNMultiWidget::GetWindowFromIndex(size_t index)
{
  if (index >= GetRenderWindowWidgets().size())
  {
    return nullptr;
  }

  auto renderWindowName = this->GetNameFromIndex(index);
  auto renderWindowWidgets = GetRenderWindowWidgets();
  auto it = renderWindowWidgets.find(renderWindowName);
  if (it != renderWindowWidgets.end())
  {
    return it->second;
  }
  else
  {
    MITK_ERROR << "Could not find render window " << renderWindowName.toStdString() << ", although it should be there.";
    return nullptr;
  }
}

//////////////////////////////////////////////////////////////////////////
// LAYOUT FORMAT - Serialize (v3.0) / Apply (v2.0, v3.0); see mxn-layout-v3.schema.json
//////////////////////////////////////////////////////////////////////////

void QmitkMxNMultiWidget::SaveLayout(std::ostream* outStream)
{
  if (outStream == nullptr)
  {
    return;
  }
  *outStream << this->SerializeLayout().dump(4) << std::endl;
}

void QmitkMxNMultiWidget::LoadLayout(const nlohmann::json* jsonData)
{
  if (jsonData == nullptr || jsonData->is_null())
  {
    mitkThrow() << "LoadLayout: jsonData must not be null.";
  }
  this->ApplyLayout(*jsonData);
}

nlohmann::json QmitkMxNMultiWidget::SerializeLayout() const
{
  // Validate layout shape: top-level layout must contain exactly one QSplitter
  // (the canonical post-load shape).
  auto* topLayout = this->layout();
  if (nullptr == topLayout || topLayout->count() == 0)
  {
    mitkThrow() << "SerializeLayout: editor has no top-level layout to serialize.";
  }
  auto* item = topLayout->itemAt(0);
  auto* widget = (item == nullptr) ? nullptr : item->widget();
  auto* rootSplitter = dynamic_cast<QSplitter*>(widget);
  if (nullptr == rootSplitter)
  {
    mitkThrow() << "SerializeLayout: top-level widget is not a QSplitter.";
  }

  // Pre-walk: collect engine-internal sync-group indices encountered in the
  // cell tree, then look up each one's bare name in the engine's group-name
  // registry ('m_GroupNameByIndex'). The registry is populated by every
  // 'AddSynchronizationGroup' call, so every group in the cell tree must
  // have an entry. A missing entry here would indicate engine-state
  // corruption and is surfaced as a throw rather than papered over.
  std::map<GroupSyncIndexType, std::string> groupNames;
  std::function<void(const QSplitter*)> walk = [&](const QSplitter* split)
  {
    for (int i = 0; i < split->count(); ++i)
    {
      auto* child = split->widget(i);
      if (auto* sub = dynamic_cast<QSplitter*>(child))
      {
        walk(sub);
      }
      else if (auto* cell = dynamic_cast<QmitkRenderWindowWidget*>(child))
      {
        const auto idx = cell->GetUtilityWidget()->GetSyncGroup();
        if (groupNames.find(idx) == groupNames.end())
        {
          const auto recorded = m_GroupNameByIndex.find(idx);
          if (recorded == m_GroupNameByIndex.end())
          {
            mitkThrow() << "SerializeLayout: cell sync group " << idx
                        << " has no entry in the group-name registry; "
                        << "engine state is corrupt.";
          }
          groupNames[idx] = recorded->second;
        }
      }
    }
  };
  walk(rootSplitter);

  // Emit the strict-mode 'groups' dict for every registered group, not only
  // those a cell references: an empty group is still a card in the editor.
  // Every registered group carries its select_all, whether or not a cell is
  // in its selection: the loader registers a declared group whose entry has
  // select_all, so a registered group stays registered across save and load.
  nlohmann::json groupsJson = nlohmann::json::object();
  for (const auto& [idx, name] : m_GroupNameByIndex)
  {
    bool selectAll = true;
    if (auto* connector = this->GetSyncGroupConnector(idx))
    {
      selectAll = connector->GetSelectionMode();
    }
    groupsJson[name] = nlohmann::json{ { "select_all", selectAll } };
  }
  // Strict mode requires every referenced group declared, across all
  // dimensions (shared namespace). A group only navigation links name and
  // that is not registered has no selection state; it is declared with an
  // empty entry, which the loader reads back as such a group.
  for (const auto dimension : QmitkMxNAllSyncDimensions)
  {
    for (const auto& navGroup : this->GetSyncGroupNames(dimension))
    {
      if (QmitkMxNGlobalGroupId != navGroup && !groupsJson.contains(navGroup))
      {
        groupsJson[navGroup] = nlohmann::json::object();
      }
    }
  }
  // Cosmetic per-group fields, emitted only when set so a document that
  // never carried them stays shaped as before.
  for (auto& [name, entry] : groupsJson.items())
  {
    const auto color = m_GroupColors.find(name);
    if (color != m_GroupColors.end())
    {
      entry["color"] = color->second;
    }
    const auto displayName = m_GroupDisplayNames.find(name);
    if (displayName != m_GroupDisplayNames.end() && !displayName->second.empty())
    {
      entry["name"] = displayName->second;
    }
  }

  nlohmann::json doc;
  doc["version"] = "3.0";
  // Round-trip the optional `name` from the document that produced the
  // current state; emit the field only when set so empty strings never
  // land on disk.
  if (!m_LayoutName.empty())
  {
    doc["name"] = m_LayoutName;
  }
  doc["groups"] = groupsJson;
  // The recurser attaches 'size' to each child inside its parent's loop; the
  // root has no parent loop here, so it never gets a 'size' field. See the
  // matching note inside SerializeSplitter.
  doc["root"] = this->SerializeSplitter(rootSplitter, groupNames);
  return doc;
}

nlohmann::json QmitkMxNMultiWidget::SerializeSplitter(
  const QSplitter* splitter,
  const std::map<GroupSyncIndexType, std::string>& groupNames) const
{
  nlohmann::json node;
  node["type"] = "split";
  node["orientation"] = (splitter->orientation() == Qt::Vertical) ? "vertical" : "horizontal";

  // While a cell is maximized its siblings are hidden, so the live sizes read
  // 0 for them - and the loader rejects size < 1. Serialize the proportions the
  // grid had before, so a layout saved from a maximized editor still describes
  // the grid and can be loaded back.
  QList<int> sizes = splitter->sizes();
  for (const auto& [captured, capturedSizes] : m_PreMaximizeSizes)
  {
    if (captured == splitter)
    {
      sizes = capturedSizes;
      break;
    }
  }

  auto children = nlohmann::json::array();
  for (int i = 0; i < splitter->count(); ++i)
  {
    auto* child = splitter->widget(i);
    nlohmann::json childJson;
    if (auto* sub = dynamic_cast<QSplitter*>(child))
    {
      childJson = this->SerializeSplitter(sub, groupNames);
    }
    else if (auto* cell = dynamic_cast<QmitkRenderWindowWidget*>(child))
    {
      // Sanity: the pre-walk must have visited every cell and added its
      // sync-group index to 'groupNames'. A miss here would be engine
      // corruption (cell with an index not seen during the pre-walk).
      const auto idx = cell->GetUtilityWidget()->GetSyncGroup();
      if (groupNames.find(idx) == groupNames.end())
      {
        mitkThrow() << "SerializeLayout: cell sync group " << idx
                    << " was not seen during the pre-walk pass.";
      }
      const auto descriptor = this->MakeWindowDescriptor(cell);
      childJson["type"] = "window";
      childJson["id"] = descriptor.id.toStdString();
      // Optional display label: omit the JSON key when the cell has no
      // display name, so empty strings never appear on disk (see schema:
      // `name` requires minLength 1 when present).
      if (!descriptor.displayName.isEmpty())
      {
        childJson["name"] = descriptor.displayName.toStdString();
      }
      childJson["view_direction"] = descriptor.viewDirection.toStdString();
      // 2D is the default; omitting it keeps 2D-only documents as they were.
      if (RenderMode::ThreeD == descriptor.renderMode)
      {
        childJson["render_mode"] = RenderModeToString(descriptor.renderMode);
      }

      nlohmann::json linksJson{
        { QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis::Selection), descriptor.selectionGroup.toStdString() },
        { QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis::Time), QmitkMxNGlobalGroupId } };
      const auto linksIt = m_CellSyncLinks.find(descriptor.id);
      if (linksIt != m_CellSyncLinks.end())
      {
        const auto& links = linksIt->second;
        for (const auto dimension : QmitkMxNAllSyncDimensions)
        {
          const auto& group = links.groups[DimensionIndex(dimension)];
          if (!group.has_value())
          {
            continue;
          }
          // Identity offsets serialize as the string shorthand; only a real
          // offset needs the object form.
          nlohmann::json linkValue = *group;
          switch (dimension)
          {
            case QmitkMxNSyncDimension::Slice:
              if (0 != links.sliceOffset)
              {
                linkValue = nlohmann::json{ { "target", *group }, { "offset", links.sliceOffset } };
              }
              break;
            case QmitkMxNSyncDimension::Zoom:
              if (1.0 != links.zoomOffset)
              {
                linkValue = nlohmann::json{ { "target", *group }, { "offset", links.zoomOffset } };
              }
              break;
            case QmitkMxNSyncDimension::Pan:
              if (0.0 != links.panOffset[0] || 0.0 != links.panOffset[1])
              {
                linkValue = nlohmann::json{
                  { "target", *group },
                  { "offset", nlohmann::json::array({ links.panOffset[0], links.panOffset[1] }) } };
              }
              break;
            default:
              break;
          }
          linksJson[QmitkMxNSyncDimensionToLinkKey(dimension)] = linkValue;
        }
      }
      childJson["links"] = linksJson;
    }
    else
    {
      mitkThrow() << "SerializeLayout: unknown child widget type at splitter index " << i << ".";
    }
    // A child Qt reports at 0 (collapsed, hidden, or not yet realized) would
    // make the document unloadable: the loader and both schemas require >= 1.
    childJson["size"] = std::max(1, sizes[i]);
    children.push_back(childJson);
  }
  node["children"] = children;

  // Note: the root has no 'size' field structurally - the parent loop above
  // attaches 'size' to each child before pushing into the children array,
  // and the root, having no parent loop, never gets one.
  return node;
}

QmitkMxNMultiWidget::WindowDescriptor
QmitkMxNMultiWidget::MakeWindowDescriptor(const QmitkRenderWindowWidget* cell) const
{
  if (nullptr == cell)
  {
    mitkThrow() << "MakeWindowDescriptor: null cell.";
  }

  WindowDescriptor descriptor;
  descriptor.id = cell->GetWidgetName();
  descriptor.displayName = cell->GetDisplayName();
  descriptor.viewDirection = QString::fromStdString(
    ViewDirectionToString(this->GetViewDirection(descriptor.id)));
  descriptor.renderMode = this->GetRenderMode(descriptor.id);

  const auto idx = cell->GetUtilityWidget()->GetSyncGroup();
  const auto recorded = m_GroupNameByIndex.find(idx);
  if (recorded == m_GroupNameByIndex.end())
  {
    mitkThrow() << "MakeWindowDescriptor: cell sync group " << idx
                << " has no entry in the group-name registry; "
                << "engine state is corrupt.";
  }
  descriptor.selectionGroup = QString::fromStdString(recorded->second);
  return descriptor;
}

std::vector<QmitkMxNMultiWidget::WindowDescriptor>
QmitkMxNMultiWidget::ListWindowDescriptors() const
{
  // Validate layout shape: same precondition as SerializeLayout.
  auto* topLayout = this->layout();
  if (nullptr == topLayout || topLayout->count() == 0)
  {
    mitkThrow() << "ListWindowDescriptors: editor has no top-level layout.";
  }
  auto* item = topLayout->itemAt(0);
  auto* widget = (item == nullptr) ? nullptr : item->widget();
  auto* rootSplitter = dynamic_cast<QSplitter*>(widget);
  if (nullptr == rootSplitter)
  {
    mitkThrow() << "ListWindowDescriptors: top-level widget is not a QSplitter.";
  }

  std::vector<WindowDescriptor> result;
  std::function<void(const QSplitter*)> walk = [&](const QSplitter* split)
  {
    for (int i = 0; i < split->count(); ++i)
    {
      auto* child = split->widget(i);
      if (auto* sub = dynamic_cast<QSplitter*>(child))
      {
        walk(sub);
      }
      else if (auto* cell = dynamic_cast<QmitkRenderWindowWidget*>(child))
      {
        result.push_back(this->MakeWindowDescriptor(cell));
      }
      else
      {
        mitkThrow() << "ListWindowDescriptors: unknown child widget type at splitter index " << i << ".";
      }
    }
  };
  walk(rootSplitter);
  return result;
}

QSplitter* QmitkMxNMultiWidget::BuildSplitterFromJson(
  const nlohmann::json& splitNode,
  const std::map<std::string, GroupSyncIndexType>& nameToInt,
  QSplitter* parentSplitter)
{
  const auto orientationStr = splitNode["orientation"].get<std::string>();
  const auto orientation = (orientationStr == "vertical") ? Qt::Vertical : Qt::Horizontal;

  // Hold the root via unique_ptr until ownership transfers to the parent
  // splitter (via 'addWidget') or, for the top-level call where
  // 'parentSplitter == nullptr', to the layout in 'ApplyLayout' (which
  // calls 'release()' once the layout has taken ownership). A throw inside
  // the recursive construction loop would otherwise leak the splitter
  // (and its sub-splitters) since the catch in 'ApplyLayout' has no handle
  // on this allocation.
  std::unique_ptr<QSplitter> split(new QSplitter(orientation, parentSplitter));
  QList<int> sizes;

  try
  {
    for (const auto& child : splitNode["children"])
    {
      const auto type = child["type"].get<std::string>();
      // 'size' is optional; default weight 1 matches the schema default.
      // Only the ratio between siblings matters. PrewalkValidate has
      // rejected anything but an integer >= 1.
      sizes.append(child.value("size", 1));

      if (type == "split")
      {
        auto* sub = this->BuildSplitterFromJson(child, nameToInt, split.get());
        split->addWidget(sub);
      }
      else  // "window"
      {
        // Id and view direction pass through verbatim - validation already
        // happened upstream (PrewalkValidate + ValidateIdsHavePrefix).
        const auto id = QString::fromStdString(child["id"].get<std::string>());
        const auto viewDirection = ParseViewDirection(child["view_direction"].get<std::string>(), true);
        const auto renderMode = child.contains("render_mode")
                                  ? ParseRenderMode(child["render_mode"].get<std::string>())
                                  : RenderMode::TwoD;
        const auto groupName = LinkTarget(child["links"][QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis::Selection)]);
        const auto targetIdx = nameToInt.at(groupName);

        auto window = this->CreateRenderWindowWidget(
          id, ToAnatomicalPlane(viewDirection).value_or(mitk::AnatomicalPlane::Axial));
        // The explicit-id overload leaves the cell unattached to any sync
        // group; place it into its document-declared target group here.
        this->SetSynchronizationGroup(window->GetUtilityWidget()->GetNodeSelectionWidget(), targetIdx);
        if (RenderMode::ThreeD == renderMode)
        {
          this->SwitchCellToThreeD(window.get());
        }
        // A 'free' cell's camera is whatever its first initialization gives;
        // its controller's direction only frames the geometry.
        if (ViewDirection::Free == viewDirection)
        {
          m_FreeCells.insert(id);
        }
        // Optional display label (free-form, non-unique). Pre-walk has
        // already validated type and non-emptiness.
        if (child.contains("name"))
        {
          window->SetDisplayName(QString::fromStdString(child["name"].get<std::string>()));
        }
        split->addWidget(window.get());
        window->show();
      }
    }
  }
  catch (...)
  {
    // Drain every cell currently in 'm_RenderWindowWidgets' through the
    // canonical shared_ptr-drop path. Cells were 'make_shared'-allocated;
    // letting the unique_ptr's destructor cascade-delete them via Qt's
    // 'deleteChildren' would call 'operator delete' on memory that isn't a
    // standalone heap allocation - undefined behaviour that shows up as heap
    // corruption. Document errors never get here (PrewalkValidate rejects
    // them before teardown); this path guards engine-side failures.
    //
    // After the drain, every cell has been destroyed via '~QmitkRenderWindow
    // Widget' (which removes the cell from its splitter's child list); the
    // unique_ptr's cascade then only touches QSplitter objects, which are
    // plain 'new'-allocated and safe to delete. Recursion is naturally
    // handled: the innermost catch drains everything; outer catches find
    // an empty map and become no-ops. 'ApplyLayout' has already run
    // 'TearDownAllCells' at the start, so every cell currently in the map
    // was created by this same call - draining them all here is correct.
    std::vector<QString> names;
    for ([[maybe_unused]] const auto& [name, widget] : this->GetRenderWindowWidgets())
    {
      names.push_back(name);
    }
    for (const auto& name : names)
    {
      this->RemoveRenderWindowWidget(name);
    }
    throw;
  }

  // QSplitter takes sizes in pixels and raises each to its widget's minimum,
  // so weights like 3:1 would come out about even. Scaled up they stay clear
  // of any minimum, and the splitter keeps their ratio when it is laid out.
  const double totalWeight = std::accumulate(sizes.begin(), sizes.end(), 0.0);
  for (auto& size : sizes)
  {
    size = std::max(1, static_cast<int>(std::lround(size * 100000.0 / totalWeight)));
  }
  split->setSizes(sizes);
  return split.release();
}

void QmitkMxNMultiWidget::SeedAndNormalizeGroups(
  const std::vector<std::pair<std::string, std::string>>& seedingOrder,
  const std::map<std::string, GroupSyncIndexType>& nameToInt)
{
  // Resolve the seed cell per group: first window in document order whose
  // links.selection names that group. 'seedingOrder' is captured pre-order
  // during validation (cells did not exist yet); resolve to widget pointers
  // now that the cell map is populated.
  std::map<std::string, RenderWindowWidgetPointer> seedCells;
  std::map<std::string, std::vector<RenderWindowWidgetPointer>> groupMembers;
  for (const auto& [id, groupName] : seedingOrder)
  {
    const auto cell = this->GetRenderWindowWidget(QString::fromStdString(id));
    if (nullptr == cell)
    {
      // Engine-state corruption: the validation pass said this cell would
      // exist. Surface rather than silently skip.
      mitkThrow() << "SeedAndNormalizeGroups: cell '" << id
                  << "' referenced in seeding order is not registered after build.";
    }
    groupMembers[groupName].push_back(cell);
    seedCells.emplace(groupName, cell);  // emplace: first wins
  }

  // Cap noisy warnings - cross-scene loads where the same data node has
  // diverged across renderers could otherwise emit one warning per node.
  // Document the cap so suppressed warnings are not invisible.
  //
  // Note: on a fresh ApplyLayout, this divergence pass is silent by design.
  // TearDownAllCells() destroys the previous renderers and connector state;
  // the new cells are constructed in lock-step against a fresh connector
  // and therefore have no per-renderer divergence to detect at the moment
  // SeedAndNormalizeGroups runs. The instrumentation surfaces drift if a
  // scene applied AFTER the layout reintroduces divergence between the
  // seed and other group members before normalisation completes.
  constexpr int kWarnCap = 16;
  int warnCount = 0;
  bool warnCapHit = false;
  // The divergence path is not covered by CI: a fresh layout has no
  // divergence to detect, so exercising it takes a scene applied after the
  // layout that injects per-renderer divergence.
  auto emitDivergence = [&](const std::string& groupName,
                            const std::string& dim,
                            const std::string& nodeLabel,
                            const QString& cellName)
  {
    if (warnCount < kWarnCap)
    {
      MITK_WARN << "ApplyLayout: per-renderer '" << dim << "' divergence in group '"
                << groupName << "' for node '" << nodeLabel << "' between seed and cell '"
                << cellName.toStdString() << "'; normalising to seed value.";
      ++warnCount;
    }
    else
    {
      warnCapHit = true;
    }
  };

  for (const auto& [groupName, seedCell] : seedCells)
  {
    auto* const seedUtility = seedCell->GetUtilityWidget();
    if (nullptr == seedUtility)
    {
      mitkThrow() << "SeedAndNormalizeGroups: seed cell for group '" << groupName
                  << "' has no utility widget.";
    }
    auto* const seedSelectionWidget = seedUtility->GetNodeSelectionWidget();
    auto* const seedRenderer = mitk::BaseRenderer::GetInstance(
      seedCell->GetRenderWindow()->GetVtkRenderWindow());
    if (nullptr == seedRenderer)
    {
      mitkThrow() << "SeedAndNormalizeGroups: seed cell for group '" << groupName
                  << "' has no base renderer.";
    }

    const auto groupIt = nameToInt.find(groupName);
    if (groupIt == nameToInt.end())
    {
      mitkThrow() << "SeedAndNormalizeGroups: group '" << groupName
                  << "' has no engine-internal index assigned.";
    }
    auto* connector = this->GetSyncGroupConnector(groupIt->second);
    if (nullptr == connector)
    {
      mitkThrow() << "SeedAndNormalizeGroups: connector for group '" << groupName
                  << "' is missing.";
    }

    // A fresh cell selects every node. That is the state a select-all group
    // wants, but no seed for a curated group: a document cannot name the
    // nodes it curates, so a curated group starts empty and is populated
    // explicitly.
    const auto seedSelection = connector->GetSelectionMode()
      ? seedSelectionWidget->GetSelectedNodes()
      : QmitkSynchronizedNodeSelectionWidget::NodeList();

    // Divergence detection (pre-seed): compare every non-seed member's
    // per-renderer 'visible' / 'layer' to the seed's, for each node in the
    // seed's selection. This is best-effort observability for cross-scene
    // loads where the same data node appears in both old and new layouts
    // with divergent per-renderer state. For fresh editor loads, every cell
    // starts in lock-step, so this loop emits nothing.
    const auto memberIt = groupMembers.find(groupName);
    if (memberIt != groupMembers.end())
    {
      for (const auto& member : memberIt->second)
      {
        if (member.get() == seedCell.get())
        {
          continue;
        }
        auto* const memberRenderer = mitk::BaseRenderer::GetInstance(
          member->GetRenderWindow()->GetVtkRenderWindow());
        if (nullptr == memberRenderer)
        {
          continue;
        }

        for (const auto& node : seedSelection)
        {
          if (node.IsNull())
          {
            continue;
          }
          const auto nodeLabel = node->GetName();
          if (node->IsVisible(seedRenderer) != node->IsVisible(memberRenderer))
          {
            emitDivergence(groupName, "visible", nodeLabel, member->GetWidgetName());
          }
          int seedLayer = 0;
          int memberLayer = 0;
          const bool seedHasLayer   = node->GetIntProperty("layer", seedLayer,   seedRenderer);
          const bool memberHasLayer = node->GetIntProperty("layer", memberLayer, memberRenderer);
          if (seedHasLayer && memberHasLayer && seedLayer != memberLayer)
          {
            emitDivergence(groupName, "layer", nodeLabel, member->GetWidgetName());
          }
        }
      }
    }

    // Seed the connector, then push the seeded state to every member
    // (including the seed - for a select-all group this is a no-op for it).
    connector->SeedFromMember(seedSelection, seedRenderer);

    if (memberIt != groupMembers.end())
    {
      for (const auto& member : memberIt->second)
      {
        auto* const memberUtility = member->GetUtilityWidget();
        if (nullptr == memberUtility)
        {
          mitkThrow() << "SeedAndNormalizeGroups: member cell '"
                      << member->GetWidgetName().toStdString()
                      << "' in group '" << groupName << "' has no utility widget.";
        }
        connector->SynchronizeWidget(memberUtility->GetNodeSelectionWidget());
      }
    }
  }

  if (warnCapHit)
  {
    MITK_WARN << "ApplyLayout: per-renderer divergence warnings capped at "
              << kWarnCap << "; further occurrences suppressed.";
  }
}

void QmitkMxNMultiWidget::TearDownAllCells()
{
  // Drop every strong ref we hold before the layout goes, so that the cells
  // are destroyed here rather than surviving as parked children:
  //   1. Drop the active-widget pointer (also a shared_ptr).
  //   2. Snapshot only the *keys* of the cell map (a value-copy of the map
  //      itself would copy the shared_ptrs along with it and keep cells
  //      alive past the loop).
  //   3. Remove cells one-by-one through the public name-keyed path. Each
  //      removal drops the map's shared_ptr; with no other strong refs left,
  //      the cell self-destructs.
  // The maximize is a view state over the cells about to go, and its captured
  // sizes describe splitters that go with them.
  this->SetMaximizedCell(QString());
  this->SetActiveRenderWindowWidget(nullptr);
  m_CellBorderColors.clear();

  std::vector<QString> names;
  for ([[maybe_unused]] const auto& [name, widget] : this->GetRenderWindowWidgets())
  {
    names.push_back(name);
  }
  for (const auto& name : names)
  {
    this->RemoveRenderWindowWidget(name);
  }

  // Drop sync-group connectors. Selection state is not preserved across
  // layout loads; the next ApplyLayout pass re-allocates the groups it
  // needs from the document.
  m_SynchronizedWidgetConnectors.clear();
  m_GroupNameByIndex.clear();
  m_GroupHueOrder.clear();
  m_GroupDisplayNames.clear();
  m_GroupColors.clear();
  m_SelectionGroupsAllocatedForLinks.clear();

  // Per-cell synchronization links die with their cells; the document (or
  // the user) defines the links of the next cell set.
  m_CellSyncLinks.clear();
  m_GroupCutPoints.clear();
  m_GroupCursors.clear();
  m_GroupHalfHeights.clear();
  m_GroupCameraPositions.clear();

  // The rolled-back single-default-cell state has no preset name to claim.
  m_LayoutName.clear();

  this->GetMultiWidgetLayoutManager()->ClearLayout();
}

void QmitkMxNMultiWidget::RollBackToSingleDefaultCell()
{
  this->TearDownAllCells();
  // SetLayout(1, 1) walks SetLayoutImpl, which auto-creates one cell via the
  // positional CreateRenderWindowWidget path (bare name 'widget0'). That
  // path also assigns the cell to the default sync group 1.
  this->SetLayout(1, 1);
}

void QmitkMxNMultiWidget::ApplyLayout(const nlohmann::json& doc)
{
  if (m_Busy)
  {
    mitkThrowException(QmitkMxNLayoutBusyException)
      << "The editor is busy rebuilding or laying out its windows; retry once it has finished.";
  }
  // Outside the load so its rollback, which pumps the event loop as well,
  // still runs with the flag set.
  const QScopedValueRollback<bool> busy(m_Busy, true);
  this->LoadLayoutDocument(doc);
}

void QmitkMxNMultiWidget::ApplyDynamicLayout(const QmitkMxNDynamicLayout& layout)
{
  if (m_Busy)
  {
    mitkThrowException(QmitkMxNLayoutBusyException)
      << "The editor is busy rebuilding or laying out its windows; retry once it has finished.";
  }
  const QScopedValueRollback<bool> busy(m_Busy, true);
  this->ValidateDynamicLayout(layout);
  // Every view initialization resets the global time step: the new cells'
  // own on creation, and the fits below.
  auto* timeNavigation = mitk::RenderingManager::GetInstance()->GetTimeNavigationController();
  const auto timePoint = timeNavigation->GetSelectedTimePoint();
  this->LoadLayoutDocument(layout.document);

  // Validated above, so a throw from here on is a defect; it must not leave a
  // half-applied layout behind a caller that expects a clean failure.
  const auto guarded = [](const char* step, const std::function<void()>& action)
  {
    try
    {
      action();
    }
    catch (const mitk::Exception& e)
    {
      MITK_WARN << "Dynamic layout: " << step << " failed: " << e.GetDescription();
    }
  };

  guarded("binding the selection groups", [this, &layout]()
  {
    for (const auto& [group, nodes] : layout.groupNodes)
    {
      const auto index = std::find_if(m_GroupNameByIndex.begin(), m_GroupNameByIndex.end(),
                                      [&group = group](const auto& entry) { return entry.second == group; });
      auto* connector = index != m_GroupNameByIndex.end() ? this->GetSyncGroupConnector(index->first) : nullptr;
      if (nullptr == connector)
      {
        continue;
      }
      connector->ChangeSelectionMode(false);
      connector->ChangeSelection(QmitkSynchronizedWidgetConnector::NodeList(nodes.begin(), nodes.end()));

      // The selection group copies the node-global layers, so the order the
      // layout asks for is written per renderer.
      for (const auto& descriptor : this->ListWindowDescriptors())
      {
        if (descriptor.selectionGroup.toStdString() != group)
        {
          continue;
        }
        auto* renderer = RendererOf(this->GetRenderWindowWidget(descriptor.id).get());
        for (std::size_t layer = 0; layer < nodes.size(); ++layer)
        {
          nodes[layer]->SetIntProperty("layer", static_cast<int>(layer), renderer);
        }
      }
    }
  });

  guarded("writing the lookup tables", [this, &layout]()
  {
    for (const auto& assignment : layout.lookupTables)
    {
      auto lookupTable = mitk::LookupTable::New();
      lookupTable->SetType(assignment.type);
      this->SetLookupTable(assignment.windowId, assignment.node, lookupTable);
    }
  });

  guarded("writing the opacities and volume renderings", [this, &layout]()
  {
    for (const auto& assignment : layout.opacities)
    {
      assignment.node->SetOpacity(assignment.opacity, RendererOf(this->GetRenderWindowWidget(assignment.windowId).get()));
    }
    for (const auto& assignment : layout.volumeRenderings)
    {
      auto* renderer = RendererOf(this->GetRenderWindowWidget(assignment.windowId).get());
      assignment.node->SetBoolProperty("volumerendering", true, renderer);
      assignment.node->SetIntProperty("volumerendering.blendmode", ToVtkBlendMode(assignment.blendMode), renderer);
      assignment.node->SetProperty("TransferFunction", mitk::TransferFunctionProperty::New(assignment.transferFunction),
                                   renderer);
    }
  });

  guarded("fitting the views", [this, &layout, timeNavigation, timePoint]()
  {
    for (const auto& fit : layout.fits)
    {
      if (fit.geometry.IsNotNull())
      {
        if (fit.wholeComponent)
        {
          this->InitializeGeometryComponent(fit.windowId, fit.geometry);
        }
        else
        {
          this->InitializeCells({ fit.windowId }, fit.geometry);
        }
      }
      else if (fit.wholeComponent)
      {
        this->ReinitSyncGroupGeometry(fit.windowId);
      }
      else
      {
        this->FitCellToVisibleData(fit.windowId);
      }
    }
    // Each fit set the global time to its own geometry; the layout replaced
    // what the display shows, so the time covers all of that, as a global
    // reinit does.
    RestoreGlobalTime(timeNavigation, this->ComputeShownTimeGeometry(), timePoint);
  });

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkMxNMultiWidget::ValidateDynamicLayout(const QmitkMxNDynamicLayout& layout) const
{
  const auto prewalk =
    ValidateLayoutStructure(layout.document, (this->GetMultiWidgetName() + NAMESPACE_DELIMITER).toStdString());
  std::set<std::string> threeDWindows;
  for (const auto& view : prewalk.windowViews)
  {
    if (RenderMode::ThreeD == view.renderMode)
    {
      threeDWindows.insert(view.id);
    }
  }
  std::set<std::string> lutLinkedWindows;
  for (const auto& [windowId, specs] : prewalk.navLinks)
  {
    if (std::any_of(specs.begin(), specs.end(),
                    [](const NavLinkSpec& spec) { return QmitkMxNSyncDimension::Lut == spec.dimension; }))
    {
      lutLinkedWindows.insert(windowId);
    }
  }

  const auto* dataStorage = this->GetDataStorage();
  const auto checkNode = [dataStorage](const mitk::DataNode::Pointer& node, const std::string& where)
  {
    if (node.IsNull() || nullptr == dataStorage || !dataStorage->Exists(node))
    {
      mitkThrow() << "ApplyDynamicLayout: " << where << " names a node that is not in the data storage.";
    }
  };
  const auto checkWindow = [&prewalk](const QString& windowId, const std::string& where)
  {
    auto id = windowId.toStdString();
    if (0 == prewalk.windowIds.count(id))
    {
      mitkThrow() << "ApplyDynamicLayout: " << where << " names window '" << id
                  << "', which the document does not have.";
    }
    return id;
  };

  for (const auto& [group, nodes] : layout.groupNodes)
  {
    if (0 == prewalk.selectionGroups.count(group))
    {
      mitkThrow() << "ApplyDynamicLayout: the data of group '" << group
                  << "' is bound to no group a window of the document links on 'selection'.";
    }
    for (const auto& node : nodes)
    {
      checkNode(node, "group '" + group + "'");
    }
  }
  for (const auto& assignment : layout.lookupTables)
  {
    if (0 == lutLinkedWindows.count(checkWindow(assignment.windowId, "a lookup table")))
    {
      mitkThrow() << "ApplyDynamicLayout: a lookup table goes to window '" << assignment.windowId.toStdString()
                  << "', which the document does not link on 'lut'.";
    }
    checkNode(assignment.node, "a lookup table");
  }
  for (const auto& assignment : layout.opacities)
  {
    checkWindow(assignment.windowId, "an opacity");
    checkNode(assignment.node, "an opacity");
  }
  for (const auto& assignment : layout.volumeRenderings)
  {
    if (0 == threeDWindows.count(checkWindow(assignment.windowId, "a volume rendering")))
    {
      mitkThrow() << "ApplyDynamicLayout: a volume rendering goes to window '" << assignment.windowId.toStdString()
                  << "', which is not a 3D window.";
    }
    if (assignment.transferFunction.IsNull())
    {
      mitkThrow() << "ApplyDynamicLayout: the volume rendering of window '" << assignment.windowId.toStdString()
                  << "' has no transfer function.";
    }
    checkNode(assignment.node, "a volume rendering");
  }
  for (const auto& fit : layout.fits)
  {
    checkWindow(fit.windowId, "a fit");
  }
}

void QmitkMxNMultiWidget::FitCellToVisibleData(const QString& windowId)
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  const auto* dataStorage = this->GetDataStorage();
  if (nullptr == widget || nullptr == dataStorage)
  {
    return;
  }
  const auto bounds = dataStorage->ComputeBoundingGeometry3D(BoundingNodes(*dataStorage), "visible",
                                                             RendererOf(widget.get()));
  if (bounds.IsNotNull())
  {
    this->InitializeCells({ windowId }, bounds);
  }
}

mitk::TimeGeometry::ConstPointer QmitkMxNMultiWidget::ComputeShownTimeGeometry() const
{
  const auto* dataStorage = this->GetDataStorage();
  if (nullptr == dataStorage)
  {
    return nullptr;
  }
  std::vector<const mitk::BaseRenderer*> renderers;
  for ([[maybe_unused]] const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    renderers.push_back(RendererOf(cell.get()));
  }
  auto shown = mitk::DataStorage::SetOfObjects::New();
  // Held: a range-for over the dereferenced temporary iterates a freed set.
  const auto candidates = BoundingNodes(*dataStorage);
  for (const auto& node : *candidates)
  {
    if (std::any_of(renderers.begin(), renderers.end(),
                    [&node](const mitk::BaseRenderer* renderer) { return node->IsVisible(renderer); }))
    {
      shown->push_back(node);
    }
  }
  return dataStorage->ComputeBoundingGeometry3D(shown);
}

void QmitkMxNMultiWidget::FitNewCellsToTheirSize(const std::vector<QString>& windowIds)
{
  if (windowIds.empty())
  {
    return;
  }
  if (this->isVisible())
  {
    // A cell fits its camera when it is constructed, before it is laid out.
    // Core narrows a fit when a window shrinks but never widens it, so a cell
    // laid out narrower than it was constructed would show its plane cut off
    // at the sides. One pass of the event loop lays the new cells out; user
    // input stays excluded, as while the load feedback is shown. The pass also
    // delivers queued calls, which must find the editor busy, as during a
    // load, so they do not rebuild the cells under the running operation. Not
    // held longer: the operation's LayoutChanged handlers skip their refresh
    // while the editor is busy.
    const QScopedValueRollback<bool> busy(m_Busy, true);
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  }
  if (!this->isVisible())
  {
    // A hidden editor is not laid out, also when a call the pass above
    // delivered hid it; its cells get their size when shown.
    for (const auto& windowId : windowIds)
    {
      if (std::find(m_CellsToFitWhenShown.begin(), m_CellsToFitWhenShown.end(), windowId)
          == m_CellsToFitWhenShown.end())
      {
        m_CellsToFitWhenShown.push_back(windowId);
      }
    }
    return;
  }

  auto* renderingManager = mitk::RenderingManager::GetInstance();
  auto* timeNavigation = renderingManager->GetTimeNavigationController();
  // A repair of the cells' cameras; the time it found stays.
  const mitk::TimeGeometry::ConstPointer timeGeometry = timeNavigation->GetInputWorldTimeGeometry();
  const auto timePoint = timeNavigation->GetSelectedTimePoint();

  // A group whose members were all just fitted took its value from cameras that meant
  // nothing (cells built while the editor was hidden): it takes the fitted one. A group with
  // other members keeps its value, and the fitted cells show it. Dropped before any cell is
  // touched: the view initialization of a 3D cell below projects the group values, and an
  // old value would replace the fit of a 2D cell.
  const std::set<QString> fitted(windowIds.begin(), windowIds.end());
  for (const auto dimension : { QmitkMxNSyncDimension::Zoom, QmitkMxNSyncDimension::Pan })
  {
    for (const auto& group : this->GetSyncGroupNames(dimension))
    {
      const auto descriptors = this->ListWindowDescriptors();
      const bool onlyFitted = std::none_of(descriptors.begin(), descriptors.end(), [&](const auto& descriptor)
      {
        return this->NavigationGroupOf(descriptor.id, dimension) == group && 0 == fitted.count(descriptor.id);
      });
      if (onlyFitted && QmitkMxNSyncDimension::Zoom == dimension)
      {
        m_GroupHalfHeights.erase(group);
      }
      else if (onlyFitted)
      {
        m_GroupCameraPositions.erase(group);
      }
    }
  }

  // The 2D cells first, then the 3D cells in one view geometry change: the projection that
  // follows it seeds a group without a value from its first member in layout order, 2D or 3D,
  // so every camera must be fitted by then.
  std::vector<QString> threeDCells;
  for (const auto& windowId : windowIds)
  {
    const auto cell = this->GetRenderWindowWidget(windowId);
    auto* renderer = RendererOf(cell.get());
    if (nullptr == renderer)
    {
      continue;
    }
    if (IsThreeD(renderer))
    {
      threeDCells.push_back(windowId);
    }
    else if (nullptr != renderer->GetCurrentWorldPlaneGeometry())
    {
      // The camera only: slice and time step stay as the construction set them.
      renderer->GetCameraController()->Fit();
      renderingManager->RequestUpdate(cell->GetRenderWindow()->GetVtkRenderWindow());
      // The construction camera the cell's own groups took their values from meant nothing.
      m_CellHalfHeights.erase(windowId);
      m_CellCameraPositions.erase(windowId);
    }
  }
  if (!threeDCells.empty())
  {
    // Not opened without a 3D cell: closing a change notifies also when it changed no view.
    mitk::ViewGeometryChangeScope scope(*renderingManager);
    for (const auto& windowId : threeDCells)
    {
      // A cell turned 3D while it was built still has the camera of its 2D
      // construction. It gets the view initialization a cell switched to 3D
      // later gets; the editor applies its direction afterwards.
      const auto cell = this->GetRenderWindowWidget(windowId);
      const auto* geometry = nullptr != cell ? cell->GetSliceNavigationController()->GetInputWorldTimeGeometry() : nullptr;
      if (nullptr != geometry)
      {
        renderingManager->InitializeView(cell->GetRenderWindow()->GetVtkRenderWindow(), geometry, true);
      }
    }
  }
  RestoreGlobalTime(timeNavigation, timeGeometry, timePoint);
  this->ProjectCameras();
}

void QmitkMxNMultiWidget::showEvent(QShowEvent* event)
{
  QmitkAbstractMultiWidget::showEvent(event);
  if (!m_CellsToFitWhenShown.empty())
  {
    // Queued: the fit lets the event loop lay the cells out, which must not
    // run inside this event.
    QTimer::singleShot(0, this, [this]() { this->FitCellsDeferredWhileHidden(); });
  }
}

void QmitkMxNMultiWidget::FitCellsDeferredWhileHidden()
{
  // A running layout operation fits the cells it builds itself; the cells
  // deferred before it, if they survive it, are fitted once it has finished.
  if (this->IsBusy())
  {
    if (!m_CellsToFitWhenShown.empty())
    {
      QTimer::singleShot(50, this, [this]() { this->FitCellsDeferredWhileHidden(); });
    }
    return;
  }
  std::vector<QString> windowIds;
  for (const auto& windowId : std::exchange(m_CellsToFitWhenShown, {}))
  {
    // Cells may have gone, e.g. with a layout applied in the meantime.
    if (nullptr != this->GetRenderWindowWidget(windowId))
    {
      windowIds.push_back(windowId);
    }
  }
  this->FitNewCellsToTheirSize(windowIds);
  if (!this->isVisible())
  {
    return;  // Hidden again: deferred once more.
  }
  try
  {
    this->ProjectNavigation();
    this->ProjectCameras();
  }
  catch (const mitk::Exception& e)
  {
    MITK_WARN << "MxN display: showing the groups' values after the deferred fit failed: " << e.GetDescription();
  }
  // A camera set while the cell waited comes last, as it would have on a
  // shown display, and sets its zoom and pan groups' values then: the camera
  // of a cell that was never laid out tells nothing.
  for (const auto& windowId : windowIds)
  {
    const auto changes = m_CameraChangesAfterFit.find(windowId);
    if (changes == m_CameraChangesAfterFit.end())
    {
      continue;
    }
    const auto cell = this->GetRenderWindowWidget(windowId);
    bool setsZoom = false;
    for (const auto& deferred : changes->second)
    {
      setsZoom = setsZoom || deferred.setsZoom;
      try
      {
        deferred.change(RendererOf(cell.get()));
      }
      catch (const std::exception& e)
      {
        MITK_WARN << "MxN display: re-applying a camera change to '" << windowId.toStdString()
                  << "' after its deferred fit failed: " << e.what();
      }
    }
    try
    {
      this->WriteCameraValues(windowId, setsZoom ? std::optional<double>(this->ShownHalfHeight(windowId)) : std::nullopt,
                              IsThreeD(RendererOf(cell.get())) ? std::nullopt
                                                               : std::optional<mitk::Point2D>(this->ShownCameraPosition(windowId)));
    }
    catch (const mitk::Exception& e)
    {
      MITK_WARN << "MxN display: a camera change to '" << windowId.toStdString()
                << "' reached no group after its deferred fit: " << e.GetDescription();
    }
    mitk::RenderingManager::GetInstance()->RequestUpdate(cell->GetRenderWindow()->GetVtkRenderWindow());
  }
  m_CameraChangesAfterFit.clear();
}

void QmitkMxNMultiWidget::LoadLayoutDocument(const nlohmann::json& doc)
{
  // 'didMutate' guards rollback. As long as we are in the validation phase
  // (no engine state touched yet) a throw must rethrow without rolling back,
  // so a malformed document does not destroy the user's existing layout.
  // Once 'TearDownAllCells()' has run, every subsequent failure must roll
  // back to a usable single-cell state before rethrowing.
  bool didMutate = false;
  try
  {
    // ----- Validation pass (no engine mutation) -----
    const auto prewalk =
      ValidateLayoutStructure(doc, (this->GetMultiWidgetName() + NAMESPACE_DELIMITER).toStdString());
    const auto& seedingOrder = prewalk.seedingOrder;

    // Group resolution. Strict mode = top-level 'groups' present; lazy mode
    // (no 'groups' block) defaults every referenced label to select_all=true.
    // The declaration requirement of strict mode covers every dimension
    // (shared group namespace). Every declared group is registered with its
    // select_all, except one that only navigation links reference and whose
    // entry has no select_all: that group exists only while a cell links it.
    const bool strictMode = doc.contains("groups");
    std::map<std::string, bool> groupSelectAll;
    std::map<std::string, std::string> groupColors;
    std::map<std::string, std::string> groupDisplayNames;
    std::map<std::string, bool> memberlessGroupSelectAll;
    if (strictMode)
    {
      const auto& groupsDict = doc.at("groups");
      if (!groupsDict.is_object())
      {
        mitkThrow() << "Layout 'groups' field must be a JSON object.";
      }
      // Covers group names declared in 'groups' but never referenced by a
      // cell - those would not pass through PrewalkValidate's per-cell loop.
      for (auto it = groupsDict.begin(); it != groupsDict.end(); ++it)
      {
        if (!GROUP_NAME_PATTERN.match(QString::fromStdString(it.key())).hasMatch())
        {
          mitkThrow() << "Layout 'groups' contains key '" << it.key()
                      << "' which does not match the required pattern '"
                      << GROUP_NAME_PATTERN.pattern().toStdString()
                      << "' (URL-segment-safe).";
        }
        if (NamesReservedGroup(it.key()))
        {
          mitkThrow() << "Layout 'groups' declares the reserved group '" << QmitkMxNGlobalGroupId
                      << "'. It always exists and takes no entry.";
        }
        if (!it.value().is_object())
        {
          mitkThrow() << "Layout 'groups." << it.key() << "' entry must be a JSON object.";
        }
        // Cosmetic per-group fields. Purely presentational, so malformed
        // values are ignored with a warning - a color must never make a
        // layout unloadable. The same holds for the cosmetics the reserved
        // group keeps to itself.
        const auto& entry = it.value();
        if (entry.contains("color"))
        {
          const auto& color = entry.at("color");
          if (!color.is_string()
              || !GROUP_COLOR_PATTERN.match(QString::fromStdString(color.get<std::string>())).hasMatch())
          {
            MITK_WARN << "Ignoring malformed 'groups." << it.key()
                      << ".color' (expected '#RRGGBB'); using the default hue.";
          }
          else if (IsInReservedColorBand(QColor(QString::fromStdString(color.get<std::string>()))))
          {
            MITK_WARN << "Ignoring 'groups." << it.key() << ".color' " << color.get<std::string>()
                      << ": too close to the colors of the reserved group '" << QmitkMxNGlobalGroupId
                      << "'; using the default hue.";
          }
          else
          {
            groupColors[it.key()] = color.get<std::string>();
          }
        }
        if (entry.contains("name"))
        {
          const auto& displayName = entry.at("name");
          if (!displayName.is_string() || displayName.get<std::string>().empty())
          {
            MITK_WARN << "Ignoring malformed 'groups." << it.key()
                      << ".name' (expected a non-empty string); using the group id.";
          }
          else if (NamesReservedGroup(displayName.get<std::string>()))
          {
            MITK_WARN << "Ignoring 'groups." << it.key() << ".name' '" << displayName.get<std::string>()
                      << "': it is the reserved group's display name; using the group id.";
          }
          else
          {
            groupDisplayNames[it.key()] = displayName.get<std::string>();
          }
        }
      }
      for (const auto& g : prewalk.selectionGroups)
      {
        if (!groupsDict.contains(g))
        {
          mitkThrow() << "Layout references group '" << g
                      << "' which is not declared in the 'groups' dict.";
        }
        groupSelectAll[g] = groupsDict.at(g).value("select_all", true);
      }
      for (const auto& g : prewalk.navGroups)
      {
        if (QmitkMxNGlobalGroupId != g && !groupsDict.contains(g))
        {
          mitkThrow() << "Layout references group '" << g
                      << "' which is not declared in the 'groups' dict.";
        }
      }
      for (auto it = groupsDict.begin(); it != groupsDict.end(); ++it)
      {
        const bool linkOnly = prewalk.navGroups.find(it.key()) != prewalk.navGroups.end()
                              && !it.value().contains("select_all");
        if (groupSelectAll.find(it.key()) == groupSelectAll.end() && !linkOnly)
        {
          memberlessGroupSelectAll[it.key()] = it.value().value("select_all", true);
        }
      }
    }
    else
    {
      for (const auto& g : prewalk.selectionGroups)
      {
        groupSelectAll[g] = true;
      }
    }

    // Read the optional `name` here, after validation but before mutation,
    // so a malformed document does not pollute the existing stash.
    std::string stashedName;
    if (doc.contains("name") && doc.at("name").is_string())
    {
      stashedName = doc.at("name").get<std::string>();
    }

    // ----- Tear down existing state -----
    // Invalidate the grid-layout sentinel BEFORE tearing down: from this
    // point on the editor no longer holds a regular grid, so GetRowCount()
    // / GetColumnCount() return 0 to signal callers that the cell set must
    // be enumerated through the cell map. The rollback path also re-runs
    // SetLayout(1, 1), which restores both fields to (1, 1).
    m_LoadCellTarget = static_cast<int>(seedingOrder.size());
    m_LoadCellsDone = 0;
    this->StepLayoutLoadFeedback(2, tr("Closing the previous layout"));
    this->ResetGridState();
    this->TearDownAllCells();
    m_LayoutName = stashedName;
    // Install the cosmetic group state before any group is allocated, so
    // 'SyncGroupAdded' already carries the document's display names.
    m_GroupColors = std::move(groupColors);
    m_GroupDisplayNames = std::move(groupDisplayNames);
    didMutate = true;

    // ----- Allocate engine-internal sync groups -----
    // 'main' (if declared) pins to engine index 1 to preserve the editor's
    // default-group convention; other names get the next free index in
    // ascending allocation order. Group properties (select_all) are written
    // to each connector before any cell is wired up.
    std::map<std::string, GroupSyncIndexType> nameToInt;
    if (groupSelectAll.find("main") != groupSelectAll.end())
    {
      this->AddSynchronizationGroup(1, "main");
      this->GetSyncGroupConnector(1)->ChangeSelectionMode(groupSelectAll.at("main"));
      nameToInt["main"] = 1;
    }
    else if (const auto emptyMain = memberlessGroupSelectAll.find("main");
             emptyMain != memberlessGroupSelectAll.end())
    {
      // A declared "main" is the default group even while no cell is in it.
      this->AddSynchronizationGroup(1, "main");
      this->GetSyncGroupConnector(1)->ChangeSelectionMode(emptyMain->second);
      memberlessGroupSelectAll.erase(emptyMain);
    }
    else if (!groupSelectAll.empty())
    {
      // No 'main' group declared - the first referenced label takes engine
      // index 1 to preserve the editor's default-group convention. Iterating
      // 'groupSelectAll' (a std::map) walks groups in alphabetical order,
      // matching the assignment order used by the loop below.
      const auto& firstName = groupSelectAll.begin()->first;
      this->AddSynchronizationGroup(1, firstName);
      this->GetSyncGroupConnector(1)->ChangeSelectionMode(groupSelectAll.at(firstName));
      nameToInt[firstName] = 1;
    }
    for (const auto& [groupName, selectAll] : groupSelectAll)
    {
      if (nameToInt.find(groupName) != nameToInt.end())
      {
        continue;
      }
      const auto idx = this->NextFreeSyncGroupIndex();
      this->AddSynchronizationGroup(idx, groupName);
      this->GetSyncGroupConnector(idx)->ChangeSelectionMode(selectAll);
      nameToInt[groupName] = idx;
    }
    // A declared group no cell references is an empty group, which the editor
    // keeps and shows. So is a group that only navigation links reach but
    // whose entry carries select_all: it was registered when it was saved.
    // Registering it keeps it across a save, and keeps its cosmetics bound to
    // it rather than to whichever new group would later be given its name.
    // After the referenced groups, so that without a declared 'main' the
    // default group stays a referenced one.
    for (const auto& [groupName, selectAll] : memberlessGroupSelectAll)
    {
      const auto idx = this->NextFreeSyncGroupIndex();
      this->AddSynchronizationGroup(idx, groupName);
      this->GetSyncGroupConnector(idx)->ChangeSelectionMode(selectAll);
    }

    // ----- Construct the new cell tree -----
    this->StepLayoutLoadFeedback(LoadPercentCellsBegin, tr("Creating windows"));
    auto* rootSplitter = this->BuildSplitterFromJson(doc.at("root"), nameToInt, /*parent=*/nullptr);
    auto* hBoxLayout = new QHBoxLayout(this);
    this->setLayout(hBoxLayout);
    hBoxLayout->addWidget(rootSplitter);
    this->StepLayoutLoadFeedback(LoadPercentCellsEnd, tr("Linking synchronization groups"));
    // Before the links: the seed of a zoom or pan group gives the group its
    // value from its camera, so the seed's fit has to be final.
    std::vector<QString> newCells;
    for ([[maybe_unused]] const auto& [windowId, cell] : this->GetRenderWindowWidgets())
    {
      newCells.push_back(windowId);
    }
    this->FitNewCellsToTheirSize(newCells);

    // ----- Group seeding pass + divergence detection -----
    // Make the seed cell of each group authoritative for the group's runtime
    // synchronized state (per the seeding rule documented on the schema's
    // 'groups' field): seed = cell that appears first in document order whose
    // links.selection names that group. After seeding, normalize every other
    // member to the seed's per-renderer values for the keys we fan out
    // (visible, layer). Divergence is reported via MITK_WARN, capped to keep
    // the log usable when many nodes are involved.
    this->SeedAndNormalizeGroups(seedingOrder, nameToInt);

    // ----- Navigation links (v3) -----
    // Applied in document order, so the first cell to link a group becomes
    // its seed and gives the group its value, which every later member shows on joining (windows
    // without world geometry yet show their groups' values once they have one).
    bool threeDPanOffsetLogged = false;
    for (const auto& [windowId, specs] : prewalk.navLinks)
    {
      for (const auto& spec : specs)
      {
        const auto cellId = QString::fromStdString(windowId);
        if (QmitkMxNSyncDimension::Pan == spec.dimension && !threeDPanOffsetLogged
            && std::holds_alternative<mitk::Vector2D>(spec.offset)
            && !this->ConvergesOn(cellId, QmitkMxNSyncDimension::Pan))
        {
          MITK_INFO << "Layout window '" << windowId
                    << "' renders 3D; its pan offset is kept but has no effect while it does.";
          threeDPanOffsetLogged = true;
        }
        this->SetSyncLink(cellId, spec.dimension, spec.group, spec.offset);
      }
    }
    this->StepLayoutLoadFeedback(92, tr("Preparing the views"));
    this->RefreshSyncControls();

    // Point at the first cell so downstream code that dereferences
    // GetActive... has a sane target after a fresh load.
    auto firstCell = this->FirstCellInReadingOrder();
    if (nullptr != firstCell)
    {
      this->SetActiveRenderWindowWidget(firstCell);
    }

    this->EnableCrosshair();
    this->ConfigureLayoutSplitters();

    // The views-initialized hook stands still while a layout is applied.
    this->RestoreThreeDViewDirections();
    emit LayoutChanged();
  }
  catch (const mitk::Exception&)
  {
    if (didMutate)
    {
      this->RollBackToSingleDefaultCell();
    }
    throw;
  }
  catch (const nlohmann::json::exception& e)
  {
    // Catches the entire 'parse_error / type_error / out_of_range /
    // invalid_iterator / other_error' family - the base class is exactly
    // 'nlohmann::json::exception'.
    if (didMutate)
    {
      this->RollBackToSingleDefaultCell();
    }
    mitkThrow() << "Layout document JSON error: " << e.what();
  }
  catch (const std::exception& e)
  {
    if (didMutate)
    {
      this->RollBackToSingleDefaultCell();
    }
    mitkThrow() << "Layout document load failed: " << e.what();
  }
}

bool QmitkMxNMultiWidget::IsBusy() const
{
  return m_Busy || m_LayoutLoadPending;
}

void QmitkMxNMultiWidget::SetCamera(const QString& windowId, const std::function<void(mitk::BaseRenderer*)>& change)
{
  const auto cell = this->GetRenderWindowWidget(windowId);
  auto* renderer = RendererOf(cell.get());
  if (nullptr == renderer)
  {
    mitkThrow() << "SetCamera: '" << windowId.toStdString() << "' names no window with a renderer.";
  }
  change(renderer);
  mitk::RenderingManager::GetInstance()->RequestUpdate(cell->GetRenderWindow()->GetVtkRenderWindow());
  if (std::find(m_CellsToFitWhenShown.begin(), m_CellsToFitWhenShown.end(), windowId) != m_CellsToFitWhenShown.end())
  {
    // Applied again, and taken as the groups' values again, once the cell is laid out.
    m_CameraChangesAfterFit[windowId].push_back({ change, true });
  }
  // The cell's new camera is the value of its zoom and pan groups.
  if (this->HasRealizedCamera(windowId))
  {
    this->WriteCameraValues(windowId, this->ShownHalfHeight(windowId),
                            IsThreeD(renderer) ? std::nullopt
                                               : std::optional<mitk::Point2D>(this->ShownCameraPosition(windowId)));
  }
}

void QmitkMxNMultiWidget::SetCameraPosition(const QString& windowId, const mitk::Point2D& position)
{
  const auto cell = this->GetRenderWindowWidget(windowId);
  auto* renderer = RendererOf(cell.get());
  if (nullptr == renderer)
  {
    mitkThrow() << "SetCameraPosition: '" << windowId.toStdString() << "' names no window with a renderer.";
  }
  if (IsThreeD(renderer))
  {
    mitkThrow() << "SetCameraPosition: '" << windowId.toStdString() << "' is a 3D window.";
  }
  const auto change = [position](mitk::BaseRenderer* target) { target->GetCameraController()->MoveCameraToPoint(position); };
  change(renderer);
  mitk::RenderingManager::GetInstance()->RequestUpdate(cell->GetRenderWindow()->GetVtkRenderWindow());
  if (std::find(m_CellsToFitWhenShown.begin(), m_CellsToFitWhenShown.end(), windowId) != m_CellsToFitWhenShown.end())
  {
    m_CameraChangesAfterFit[windowId].push_back({ change, false });
  }
  // Only the pan: a cell at its zoom-out limit shows less than its zoom group asks for.
  if (this->HasRealizedCamera(windowId))
  {
    this->WriteCameraValues(windowId, std::nullopt, this->ShownCameraPosition(windowId));
  }
}

void QmitkMxNMultiWidget::SetLayoutLocks(QmitkMxNLayoutLocks locks)
{
  if (locks == m_LayoutLocks)
  {
    return;
  }

  // Locks gate only the user-facing seams (cell chrome, the cell overlay's
  // menus and plane label, the splitter handles, the layout editor view),
  // never the mutating API: ApplyLayout and the plugin owning the widget call
  // those same setters, and both must keep working on a locked widget.
  const auto changed = m_LayoutLocks ^ locks;
  m_LayoutLocks = locks;

  // Maximize-hidden cells stay in the map, so they are re-gated as well.
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    this->ApplyLayoutLocksToCell(*cell);
  }
  if (changed.testFlag(QmitkMxNLayoutLock::Proportions))
  {
    this->ConfigureLayoutSplitters();
  }

  emit LayoutLocksChanged(m_LayoutLocks);
}

void QmitkMxNMultiWidget::ApplyLayoutLocksToCell(QmitkRenderWindowWidget& cell)
{
  auto* utility = cell.GetUtilityWidget();
  if (nullptr == utility)
  {
    return;
  }
  utility->SetSyncBarcodeClickable(!m_LayoutLocks.testFlag(QmitkMxNLayoutLock::Structure));
  utility->SetDataSelectionVisible(!m_LayoutLocks.testFlag(QmitkMxNLayoutLock::Content));
}

QmitkMxNLayoutLocks QmitkMxNMultiWidget::GetLayoutLocks() const
{
  return m_LayoutLocks;
}

void QmitkMxNMultiWidget::AddSynchronizationGroup(const GroupSyncIndexType index, const std::string& name)
{
  if (NamesReservedGroup(name))
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "AddSynchronizationGroup: group id '" << name << "' is reserved; the group '" << QmitkMxNGlobalGroupId
      << "' always exists.";
  }
  if (index < 1)
  {
    mitkThrow() << "Invalid synchronization group index '" << index
                << "'. Group index must be >= 1.";
  }

  // Idempotent: an existing group is preserved (no replacement, no extra
  // signal, and the previously recorded name wins over any new one passed in).
  if (m_SynchronizedWidgetConnectors.find(index) != m_SynchronizedWidgetConnectors.end())
  {
    return;
  }

  // Ids resolve to the first matching index, so a second group under the same
  // name would be unreachable. Only the selection registry counts: a name that
  // so far only navigation links use is the same group in the shared
  // namespace, and registering it here is how it gains a selection bundle.
  if (!name.empty())
  {
    if (!GROUP_NAME_PATTERN.match(QString::fromStdString(name)).hasMatch())
    {
      mitkThrow() << "Cannot create synchronization group " << index << ": name '" << name
                  << "' does not match the required pattern '"
                  << GROUP_NAME_PATTERN.pattern().toStdString() << "' (URL-segment-safe).";
    }
    for (const auto& [otherIndex, otherName] : m_GroupNameByIndex)
    {
      if (otherName == name)
      {
        mitkThrow() << "Cannot create synchronization group " << index << ": name '" << name
                    << "' is already registered under index " << otherIndex << ".";
      }
    }
  }

  const auto dataStorage = this->GetDataStorage();
  if (nullptr == dataStorage)
  {
    mitkThrow() << "Cannot create synchronization group '" << index
                << "': no data storage set on the multi widget.";
  }

  const auto noHelperObjects = mitk::NodePredicateAnd::New();
  noHelperObjects->AddPredicate(mitk::NodePredicateNot::New(mitk::NodePredicateProperty::New("helper object")));
  noHelperObjects->AddPredicate(mitk::NodePredicateNot::New(mitk::NodePredicateProperty::New("hidden object")));
  const auto allNodes = dataStorage->GetSubset(noHelperObjects);

  QmitkSynchronizedNodeSelectionWidget::NodeList currentSelection;
  for (const auto& node : *allNodes)
  {
    currentSelection.append(node);
  }

  auto connector = std::make_unique<QmitkSynchronizedWidgetConnector>();
  connector->ChangeSelection(currentSelection);
  m_SynchronizedWidgetConnectors[index] = std::move(connector);

  std::string resolvedName = name;
  if (resolvedName.empty() && 1 == index)
  {
    resolvedName = "main";
  }
  else if (resolvedName.empty())
  {
    // Derived from the index, but a loaded layout names its groups freely and
    // may already use "g_<index>" for a group at another index.
    auto suffix = index;
    do
    {
      resolvedName = "g_" + std::to_string(suffix++);
    } while (this->SyncGroupExists(resolvedName));
    // A free name can still carry the cosmetics of a group that ceased to
    // exist; a new group starts clean.
    m_GroupDisplayNames.erase(resolvedName);
    m_GroupColors.erase(resolvedName);
  }
  m_GroupNameByIndex[index] = resolvedName;
  this->RegisterGroupForHue(m_GroupNameByIndex[index]);

  emit SyncGroupAdded(index, QString::fromStdString(this->GetSyncGroupDisplayName(m_GroupNameByIndex[index])));
}

void QmitkMxNMultiWidget::RemoveSynchronizationGroup(const std::string& id)
{
  if (NamesReservedGroup(id))
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "RemoveSynchronizationGroup: group id '" << id << "' is reserved; the group '" << QmitkMxNGlobalGroupId
      << "' cannot be removed.";
  }

  // Resolve the id to its engine index, if it is a registered group.
  GroupSyncIndexType registeredIndex = 0;
  for (const auto& [index, name] : m_GroupNameByIndex)
  {
    if (name == id)
    {
      registeredIndex = index;
      break;
    }
  }

  // The default group (engine index 1) is never removable.
  if (registeredIndex == 1)
  {
    return;
  }

  // Return every cell's ties to the group to where a new window rests: each dimension link
  // naming it, and the data selection when it names it (which reverts the cell to the default
  // group).
  for ([[maybe_unused]] const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      const auto link = this->GetSyncLink(windowId, dimension);
      if (link.has_value() && link->group == id)
      {
        this->RestSyncLink(windowId, dimension);
      }
    }
    if (this->GetCellSelectionGroup(windowId) == id)
    {
      this->ClearCellSelectionGroup(windowId);
    }
  }

  // A group registered with no members (created empty via the layout editor's
  // "+ Group" button) is not reclaimed by the per-member selection reclaim, so
  // drop its registry entry here. The index-1 guard above keeps this off the
  // default group.
  if (registeredIndex != 0)
  {
    m_SynchronizedWidgetConnectors.erase(registeredIndex);
    m_SelectionGroupsAllocatedForLinks.erase(registeredIndex);
    m_GroupNameByIndex.erase(registeredIndex);
  }

  // The id can be reused by a later created group, which must start clean;
  // the hue slot stays so other groups' default hues do not shift. This runs
  // whether or not the id was registered, so a link-only group (never given
  // an engine index) also loses its cosmetics.
  m_GroupDisplayNames.erase(id);
  m_GroupColors.erase(id);

  this->RefreshSyncControls();
}

void QmitkMxNMultiWidget::SetSynchronizationGroup(QmitkSynchronizedNodeSelectionWidget* synchronizedWidget, const GroupSyncIndexType index)
{
  if (nullptr == synchronizedWidget)
  {
    mitkThrow() << "SetSynchronizationGroup: synchronizedWidget must not be null.";
  }

  // Auto-create on first reference. Add() validates index >= 1 and storage presence.
  if (m_SynchronizedWidgetConnectors.find(index) == m_SynchronizedWidgetConnectors.end())
  {
    this->AddSynchronizationGroup(index);
  }

  const auto old_index = synchronizedWidget->GetSyncGroup();

  if (old_index == index)
  {
    // Already on this group. Connector edge stays (no double-Connect that would
    // double-bump the connection counter); just refresh state from the connector
    // so the freshly attached widget sees the cached selection / select-all mode.
    m_SynchronizedWidgetConnectors[index]->SynchronizeWidget(synchronizedWidget);
    return;
  }

  // For the initial setting of the synchronization, nothing old is there to disconnect.
  if (old_index != -1)
  {
    const auto oldIt = m_SynchronizedWidgetConnectors.find(old_index);
    if (oldIt != m_SynchronizedWidgetConnectors.end())
    {
      oldIt->second->DisconnectWidget(synchronizedWidget);
    }
  }

  synchronizedWidget->SetSyncGroup(index);
  m_SynchronizedWidgetConnectors[index]->ConnectWidget(synchronizedWidget);
  m_SynchronizedWidgetConnectors[index]->SynchronizeWidget(synchronizedWidget);
}

QmitkSynchronizedWidgetConnector* QmitkMxNMultiWidget::GetSyncGroupConnector(const GroupSyncIndexType index) const
{
  const auto it = m_SynchronizedWidgetConnectors.find(index);
  return (it == m_SynchronizedWidgetConnectors.end()) ? nullptr : it->second.get();
}

std::size_t QmitkMxNMultiWidget::GetSyncGroupCount() const
{
  return m_SynchronizedWidgetConnectors.size();
}

QmitkMxNMultiWidget::GroupSyncIndexType QmitkMxNMultiWidget::NextFreeSyncGroupIndex() const
{
  // m_SynchronizedWidgetConnectors is a std::map with int keys, so iteration is
  // in ascending key order. Walk from 1 and return the first gap.
  GroupSyncIndexType candidate = 1;
  for (const auto& entry : m_SynchronizedWidgetConnectors)
  {
    if (entry.first != candidate)
    {
      break;
    }
    ++candidate;
  }
  return candidate;
}

QmitkMxNMultiWidget::GroupSyncIndexType
QmitkMxNMultiWidget::EnsureSelectionGroupIndex(const std::string& group)
{
  // Reuse the existing selection connector for this string id if there is one
  // (a group created with the layout editor's "+ Group" button, a document
  // group, or one this method allocated earlier).
  for (const auto& [index, name] : m_GroupNameByIndex)
  {
    if (name == group)
    {
      return index;
    }
  }
  // Otherwise allocate one and remember it so it can be reclaimed when empty.
  const auto index = this->NextFreeSyncGroupIndex();
  this->AddSynchronizationGroup(index, group);
  m_SelectionGroupsAllocatedForLinks.insert(index);
  return index;
}

void QmitkMxNMultiWidget::ReclaimSelectionGroupIfEmpty(GroupSyncIndexType index)
{
  // Only connectors this method allocated are reclaimed; a document- or
  // default-seed group persists even when empty (it stays assignable).
  if (m_SelectionGroupsAllocatedForLinks.find(index) == m_SelectionGroupsAllocatedForLinks.end())
  {
    return;
  }
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    auto* utility = cell->GetUtilityWidget();
    if (nullptr != utility && utility->GetSyncGroup() == index)
    {
      return;  // still has a member
    }
  }
  m_SynchronizedWidgetConnectors.erase(index);
  m_GroupNameByIndex.erase(index);
  m_SelectionGroupsAllocatedForLinks.erase(index);
}

void QmitkMxNMultiWidget::SetCellSelectionGroup(const QString& windowId, const std::string& group)
{
  if (!ResolveLinkTarget(QmitkMxNSyncAxis::Selection, group).has_value())
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "SetCellSelectionGroup: group id '" << group << "' is reserved; '" << QmitkMxNGlobalGroupId
      << "' is not accepted on 'links.selection'.";
  }
  const auto cell = this->GetRenderWindowWidget(windowId);
  if (nullptr == cell || nullptr == cell->GetUtilityWidget())
  {
    return;
  }
  auto* widget = cell->GetUtilityWidget()->GetNodeSelectionWidget();
  if (nullptr == widget)
  {
    return;
  }

  const auto newIndex = this->EnsureSelectionGroupIndex(group);
  const auto oldIndex = widget->GetSyncGroup();
  if (oldIndex == newIndex)
  {
    return;
  }

  this->SetSynchronizationGroup(widget, newIndex);
  this->ReclaimSelectionGroupIfEmpty(oldIndex);
}

void QmitkMxNMultiWidget::ClearCellSelectionGroup(const QString& windowId)
{
  const auto cell = this->GetRenderWindowWidget(windowId);
  if (nullptr == cell || nullptr == cell->GetUtilityWidget())
  {
    return;
  }
  auto* widget = cell->GetUtilityWidget()->GetNodeSelectionWidget();
  if (nullptr == widget)
  {
    return;
  }

  // Index 1 is the default selection group every cell starts in; unlinking a
  // cell's selection means returning it to that default (there is no "no
  // selection group" state - every cell always belongs to one).
  constexpr GroupSyncIndexType defaultGroup = 1;
  const auto oldIndex = widget->GetSyncGroup();
  if (oldIndex == defaultGroup)
  {
    return;
  }
  this->SetSynchronizationGroup(widget, defaultGroup);
  this->ReclaimSelectionGroupIfEmpty(oldIndex);
}

std::string QmitkMxNMultiWidget::GetCellSelectionGroup(const QString& windowId) const
{
  const auto cell = this->GetRenderWindowWidget(windowId);
  if (nullptr == cell || nullptr == cell->GetUtilityWidget())
  {
    return {};
  }
  const auto index = cell->GetUtilityWidget()->GetSyncGroup();
  const auto it = m_GroupNameByIndex.find(index);
  return (it != m_GroupNameByIndex.end()) ? it->second : std::string();
}

void QmitkMxNMultiWidget::SetSyncLink(const QString& windowId,
                                      QmitkMxNSyncDimension dimension,
                                      const std::string& requestedGroup,
                                      const SyncOffset& offset)
{
  ViewDirectionNotifier notifier(this);
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "SetSyncLink: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (!GROUP_NAME_PATTERN.match(QString::fromStdString(requestedGroup)).hasMatch())
  {
    mitkThrow() << "SetSyncLink: group name '" << requestedGroup
                << "' does not match the required pattern '"
                << GROUP_NAME_PATTERN.pattern().toStdString() << "' (URL-segment-safe).";
  }
  const auto resolvedGroup = ResolveLinkTarget(QmitkMxNSyncAxisOf(dimension), requestedGroup);
  if (!resolvedGroup.has_value())
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "SetSyncLink: group id '" << requestedGroup << "' is reserved; '" << QmitkMxNGlobalGroupId
      << "' is not accepted on 'links." << QmitkMxNSyncDimensionToLinkKey(dimension) << "'.";
  }
  const auto& group = *resolvedGroup;

  if (QmitkMxNSyncDimension::Orientation == dimension && !this->IsOrientationLinkAllowed(windowId, group))
  {
    mitkThrowException(QmitkMxNOrientationConflictException)
      << "SetSyncLink: orientation group '" << group << "' has the view direction 'free'; the 2D cell '"
      << windowId.toStdString() << "' cannot follow a freely rotated 3D view.";
  }

  NavigationWrite write(this);

  // Slice, crosshair, zoom and pan groups hold values, which the cell takes or
  // keeps (UpdateNavigationValuesForLink); what it showed is read before the write.
  const auto previousGroup = this->NavigationGroupOf(windowId, dimension);
  const auto previous = this->NavigationValuesShownBy(windowId);

  // A cell joining an orientation group adopts the plane of the group's seed.
  const auto anchorId =
    QmitkMxNSyncDimension::Orientation == dimension ? this->FindSyncGroupSeed(dimension, group) : QString();

  auto& links = m_CellSyncLinks[windowId];
  switch (dimension)
  {
    case QmitkMxNSyncDimension::Slice:
      if (std::holds_alternative<int>(offset))
      {
        links.sliceOffset = std::get<int>(offset);
      }
      else if (std::holds_alternative<std::monostate>(offset))
      {
        links.sliceOffset = 0;
      }
      else
      {
        mitkThrow() << "SetSyncLink: the 'Slice' offset must be an integer (displayed slices).";
      }
      break;
    case QmitkMxNSyncDimension::Zoom:
      if (std::holds_alternative<double>(offset))
      {
        if (std::get<double>(offset) <= 0.0)
        {
          mitkThrow() << "SetSyncLink: the 'Zoom' offset must be > 0 (multiplicative factor).";
        }
        links.zoomOffset = std::get<double>(offset);
      }
      else if (std::holds_alternative<std::monostate>(offset))
      {
        links.zoomOffset = 1.0;
      }
      else
      {
        mitkThrow() << "SetSyncLink: the 'Zoom' offset must be a number > 0 (multiplicative factor).";
      }
      break;
    case QmitkMxNSyncDimension::Pan:
      if (std::holds_alternative<mitk::Vector2D>(offset))
      {
        links.panOffset = std::get<mitk::Vector2D>(offset);
      }
      else if (std::holds_alternative<std::monostate>(offset))
      {
        links.panOffset = mitk::Vector2D(0.0);
      }
      else
      {
        mitkThrow() << "SetSyncLink: the 'Pan' offset must be a 2D in-plane world-mm vector.";
      }
      break;
    default:
      if (!std::holds_alternative<std::monostate>(offset))
      {
        mitkThrow() << "SetSyncLink: dimension '" << QmitkMxNSyncDimensionToLinkKey(dimension)
                    << "' does not accept an offset.";
      }
      break;
  }
  links.groups[DimensionIndex(dimension)] = group;
  this->RegisterGroupForHue(group);
  if (HoldsNavigationValue(dimension))
  {
    this->UpdateNavigationValuesForLink(windowId, dimension, previousGroup, previous);
    this->PruneNavigationValues();
  }

  // An orientation link aligns the joining cell's plane to the group's
  // (absolute state; joining means adopting the group's plane). Adopting a
  // plane re-initializes the cell's stepper and camera, so a plane the cell
  // already shows is left alone.
  if (QmitkMxNSyncDimension::Orientation == dimension && !anchorId.isEmpty() && anchorId != windowId)
  {
    const auto anchorWidget = this->GetRenderWindowWidget(anchorId);
    const auto memberWidget = this->GetRenderWindowWidget(windowId);
    if (nullptr != anchorWidget && nullptr != memberWidget && nullptr != memberWidget->GetUtilityWidget()
        && m_FreeCells.count(anchorId) > 0)
    {
      // A 'Free' group shares one camera direction, which the joiner takes.
      m_FreeCells.insert(windowId);
      auto* anchorCamera = RendererOf(anchorWidget.get())->GetVtkRenderer()->GetActiveCamera();
      const auto anchorState = QmitkMxN3DCamera::CaptureState(anchorCamera);
      if (QmitkMxN3DCamera::ApplyDirection(RendererOf(memberWidget.get())->GetVtkRenderer(),
                                           anchorState.directionOfProjection, anchorState.viewUp))
      {
        mitk::RenderingManager::GetInstance()->RequestUpdate(memberWidget->GetRenderWindow()->GetVtkRenderWindow());
      }
    }
    else if (nullptr != anchorWidget && nullptr != memberWidget && nullptr != memberWidget->GetUtilityWidget())
    {
      const auto groupPlane = anchorWidget->GetSliceNavigationController()->GetDefaultViewDirection();
      m_FreeCells.erase(windowId);
      if (IsThreeD(RendererOf(memberWidget.get())))
      {
        // The slice-plane path would refit the 3D camera to the anterior
        // view; a 3D cell only turns its camera.
        memberWidget->GetSliceNavigationController()->SetDefaultViewDirection(groupPlane);
        this->ApplyThreeDViewDirection(windowId);
      }
      else if (memberWidget->GetSliceNavigationController()->GetDefaultViewDirection() != groupPlane)
      {
        // Silent path: adopting the group plane is a relayed change, not a
        // new orientation gesture; the cell keeps its values.
        this->RunOwnInitialization({ windowId }, InitEffect::KeepValues, [&]()
        {
          memberWidget->GetUtilityWidget()->SetViewDirectionSelection(groupPlane);
        });
      }
    }
  }

  // Slice and orientation need a shared reference geometry (a step index or
  // a plane name means different physical locations across divergent
  // geometries); align the cell to its geometry-authority component.
  if (QmitkMxNSyncDimension::Slice == dimension || QmitkMxNSyncDimension::Orientation == dimension)
  {
    this->EnforceComponentGeometry(windowId);
  }

  // A windowing / lut member keeps its own value; only later changes propagate.
  this->ProjectNavigation();
  this->ProjectCameras();
}

void QmitkMxNMultiWidget::ClearSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension)
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "ClearSyncLink: unknown render window '" << windowId.toStdString() << "'.";
  }
  const auto it = m_CellSyncLinks.find(windowId);
  if (it == m_CellSyncLinks.end())
  {
    return;
  }
  NavigationWrite write(this);
  const auto previousGroup = this->NavigationGroupOf(windowId, dimension);
  const auto previous = this->NavigationValuesShownBy(windowId);
  auto& links = it->second;
  links.groups[DimensionIndex(dimension)].reset();
  if (HoldsNavigationValue(dimension))
  {
    this->UpdateNavigationValuesForLink(windowId, dimension, previousGroup, previous);
    this->PruneNavigationValues();
    this->ProjectNavigation();
    this->ProjectCameras();
  }
  switch (dimension)
  {
    case QmitkMxNSyncDimension::Slice: links.sliceOffset = 0; break;
    case QmitkMxNSyncDimension::Zoom:  links.zoomOffset = 1.0; break;
    case QmitkMxNSyncDimension::Pan:   links.panOffset = mitk::Vector2D(0.0); break;
    case QmitkMxNSyncDimension::Windowing:
    {
      // An unlinked cell renders the node-global level/window again, which is
      // what keeps it coupled to the global level/window controls.
      this->RemoveCellRendererProperties(windowId, { "levelwindow" });
      const auto widget = this->GetRenderWindowWidget(windowId);
      mitk::RenderingManager::GetInstance()->RequestUpdate(widget->GetRenderWindow()->GetVtkRenderWindow());
      break;
    }
    case QmitkMxNSyncDimension::Lut:
    {
      // Same coupling as windowing: back to the node-global colormap.
      this->RemoveCellRendererProperties(windowId, { "LookupTable" });
      const auto widget = this->GetRenderWindowWidget(windowId);
      mitk::RenderingManager::GetInstance()->RequestUpdate(widget->GetRenderWindow()->GetVtkRenderWindow());
      break;
    }
    default: break;
  }
}

std::optional<std::string> QmitkMxNMultiWidget::GetRestSyncGroup(QmitkMxNSyncDimension dimension) const
{
  if (QmitkMxNSyncDimensionRestsOnGlobal(dimension))
  {
    return std::string(QmitkMxNGlobalGroupId);
  }
  if (QmitkMxNSyncDimension::Windowing == dimension || QmitkMxNSyncDimension::Lut == dimension)
  {
    return this->GetDefaultSyncGroupName();
  }
  return std::nullopt;
}

void QmitkMxNMultiWidget::RestSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension)
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "RestSyncLink: unknown render window '" << windowId.toStdString() << "'.";
  }
  const auto rest = this->GetRestSyncGroup(dimension);
  if (!rest.has_value())
  {
    this->ClearSyncLink(windowId, dimension);
    return;
  }
  const auto link = this->GetSyncLink(windowId, dimension);
  if (!link.has_value() || *rest != link->group)
  {
    this->SetSyncLink(windowId, dimension, *rest);
  }
}

std::optional<QmitkMxNMultiWidget::SyncLinkState>
QmitkMxNMultiWidget::GetSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension) const
{
  const auto it = m_CellSyncLinks.find(windowId);
  if (it == m_CellSyncLinks.end())
  {
    return std::nullopt;
  }
  const auto& links = it->second;
  const auto& group = links.groups[DimensionIndex(dimension)];
  if (!group.has_value())
  {
    return std::nullopt;
  }

  SyncLinkState state;
  state.group = *group;
  switch (dimension)
  {
    case QmitkMxNSyncDimension::Slice: state.offset = links.sliceOffset; break;
    case QmitkMxNSyncDimension::Zoom:  state.offset = links.zoomOffset; break;
    case QmitkMxNSyncDimension::Pan:   state.offset = links.panOffset; break;
    default: break;
  }
  return state;
}

std::vector<std::string> QmitkMxNMultiWidget::GetSyncGroupNames(QmitkMxNSyncDimension dimension) const
{
  // Only live cells count; stale map entries of removed cells must not
  // resurface as offered group names.
  std::set<std::string> names;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    const auto it = m_CellSyncLinks.find(windowId);
    if (it != m_CellSyncLinks.end())
    {
      const auto& group = it->second.groups[DimensionIndex(dimension)];
      if (group.has_value())
      {
        names.insert(*group);
      }
    }
  }
  return { names.begin(), names.end() };
}

void QmitkMxNMultiWidget::RefreshSyncControls()
{
  emit SyncLinksChanged();
}

QString QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension dimension,
                                              const SyncOffset& offset)
{
  switch (dimension)
  {
    case QmitkMxNSyncDimension::Slice:
      if (std::holds_alternative<int>(offset))
      {
        const int steps = std::get<int>(offset);
        return 0 == steps ? QString()
                          : QStringLiteral("%1%2").arg(steps > 0 ? "+" : "").arg(steps);
      }
      break;
    case QmitkMxNSyncDimension::Zoom:
      if (std::holds_alternative<double>(offset))
      {
        const double factor = std::get<double>(offset);
        return std::abs(factor - 1.0) < 1e-6 ? QString()
                                             : QStringLiteral("x%1").arg(factor, 0, 'g', 3);
      }
      break;
    case QmitkMxNSyncDimension::Pan:
      if (std::holds_alternative<mitk::Vector2D>(offset))
      {
        const auto pan = std::get<mitk::Vector2D>(offset);
        // Bracketed and bar-separated: "5,-3" reads as one number with a
        // thousands separator, "(5|-3)" can only be a pair.
        return pan.GetNorm() < 1e-6
                 ? QString()
                 : QStringLiteral("(%1|%2)").arg(pan[0], 0, 'f', 0).arg(pan[1], 0, 'f', 0);
      }
      break;
    default:
      break;
  }
  return {};
}

QString QmitkMxNMultiWidget::FindSyncGroupSeed(QmitkMxNSyncDimension dimension,
                                               const std::string& group,
                                               const std::set<QString>& excluded) const
{
  for (const auto& descriptor : this->ListWindowDescriptors())
  {
    if (excluded.count(descriptor.id) > 0)
    {
      continue;
    }
    // A member that does not converge on the dimension (a 3D cell on a
    // 2D-only axis, or on relative pan) must not give the group its value.
    if (!this->ConvergesOn(descriptor.id, dimension))
    {
      continue;
    }
    const auto it = m_CellSyncLinks.find(descriptor.id);
    if (it != m_CellSyncLinks.end() && it->second.groups[DimensionIndex(dimension)] == group)
    {
      return descriptor.id;
    }
  }
  return {};
}

void QmitkMxNMultiWidget::SetViewDirection(const QString& windowId, mitk::AnatomicalPlane viewDirection)
{
  if (mitk::AnatomicalPlane::Axial != viewDirection && mitk::AnatomicalPlane::Coronal != viewDirection
      && mitk::AnatomicalPlane::Sagittal != viewDirection)
  {
    mitkThrow() << "SetViewDirection: only the standard anatomical planes "
                << "(axial, coronal, sagittal) are supported.";
  }
  this->SetViewDirection(windowId, FromAnatomicalPlane(viewDirection));
}

void QmitkMxNMultiWidget::SetViewDirection(const QString& windowId, ViewDirection viewDirection)
{
  ViewDirectionNotifier notifier(this);
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "SetViewDirection: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (ViewDirection::Original == viewDirection)
  {
    mitkThrow() << "SetViewDirection: 'original' is the reference geometry's own slicing and comes only "
                << "from a layout document.";
  }
  const bool threeD = IsThreeD(RendererOf(widget.get()));

  if (ViewDirection::Free == viewDirection)
  {
    if (!threeD)
    {
      mitkThrow() << "SetViewDirection: 'free' is a 3D camera rotation; cell '" << windowId.toStdString()
                  << "' renders 2D.";
    }
    if (!this->IsFreeViewDirectionAllowed(windowId))
    {
      mitkThrowException(QmitkMxNOrientationConflictException)
        << "SetViewDirection: cell '" << windowId.toStdString() << "' shares its orientation group with a 2D "
        << "cell, which cannot follow a freely rotated 3D view.";
    }
    // The group shares the canonical camera direction at this moment, so
    // every member turns 'Free' as it is.
    m_FreeCells.insert(windowId);
    for (const auto& memberId : this->ActiveGroupPeers(windowId, QmitkMxNSyncDimension::Orientation))
    {
      m_FreeCells.insert(memberId);
    }
    return;
  }

  const auto plane = *ToAnatomicalPlane(viewDirection);
  auto* utilityWidget = widget->GetUtilityWidget();
  if (!threeD && nullptr == utilityWidget)
  {
    mitkThrow() << "SetViewDirection: cell '" << windowId.toStdString()
                << "' has no utility widget.";
  }

  // The flipped cells are re-initialized with a fit, but a flip changes no value: they show
  // their groups' cut points in the new plane.
  auto flipped = this->ActiveGroupPeers(windowId, QmitkMxNSyncDimension::Orientation);
  flipped.push_back(windowId);
  // Held: the fit replaces the geometry of a flipped authority.
  const mitk::TimeGeometry::ConstPointer componentGeometry = this->ComponentReferenceGeometry(windowId);
  this->RunOwnInitialization(flipped, InitEffect::KeepValues, [&]()
  {
    m_FreeCells.erase(windowId);
    if (threeD)
    {
      // The slice-plane path would refit the 3D camera to the anterior view; a
      // 3D cell only turns its camera.
      widget->GetSliceNavigationController()->SetDefaultViewDirection(plane);
      this->ApplyThreeDViewDirection(windowId);
    }
    else
    {
      utilityWidget->SetViewDirectionSelection(plane);
    }
    this->PropagateOrientation(windowId, plane, componentGeometry);
  });
}

QmitkMxNMultiWidget::ViewDirection QmitkMxNMultiWidget::GetViewDirection(const QString& windowId) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "GetViewDirection: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (m_FreeCells.count(windowId) > 0)
  {
    return ViewDirection::Free;
  }
  return FromAnatomicalPlane(widget->GetSliceNavigationController()->GetDefaultViewDirection());
}

bool QmitkMxNMultiWidget::IsRotationLocked(const QString& windowId) const
{
  return RenderMode::ThreeD == this->GetRenderMode(windowId) && 0 == m_FreeCells.count(windowId)
         && this->GetSyncLink(windowId, QmitkMxNSyncDimension::Orientation).has_value();
}

void QmitkMxNMultiWidget::SetRenderMode(const QString& windowId, RenderMode mode)
{
  ViewDirectionNotifier notifier(this);
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "SetRenderMode: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (this->GetRenderMode(windowId) == mode)
  {
    return;
  }

  auto* renderer = RendererOf(widget.get());
  auto* sliceNavigation = widget->GetSliceNavigationController();
  auto* renderingManager = mitk::RenderingManager::GetInstance();
  const mitk::TimeGeometry::ConstPointer referenceGeometry = sliceNavigation->GetInputWorldTimeGeometry();

  // The initialization fits the camera (a 3D cell needs its view set up), but a render-mode
  // switch changes no value: back in 2D, the cell shows its groups' values again.
  this->RunOwnInitialization({ windowId }, InitEffect::KeepValues, [&]()
  {
    if (RenderMode::ThreeD == mode)
    {
      this->SwitchCellToThreeD(widget.get());
    }
    else
    {
      // A 2D cell needs a plane; a rotated camera shows the one it looks at most.
      if (this->ReleaseFreeCellForTwoD(windowId) && referenceGeometry.IsNotNull())
      {
        mitk::Vector3D directionOfProjection;
        renderer->GetVtkRenderer()->GetActiveCamera()->GetDirectionOfProjection(directionOfProjection.GetDataPointer());
        sliceNavigation->SetDefaultViewDirection(QmitkMxN3DCamera::NearestStandardPlane(
          *referenceGeometry->GetGeometryForTimeStep(0), directionOfProjection));
      }
      m_SeenRenderModes[windowId] = RenderMode::TwoD;
      renderer->SetMapperID(mitk::BaseRenderer::Standard2D);
    }

    if (referenceGeometry.IsNotNull())
    {
      renderingManager->InitializeView(widget->GetRenderWindow()->GetVtkRenderWindow(), referenceGeometry, true);
    }

    if (RenderMode::ThreeD == mode)
    {
      this->FinishThreeDAdoption(windowId);
    }
    else
    {
      this->FinishTwoDAdoption(windowId);
    }
  });
  this->RefreshSyncControls();
}

bool QmitkMxNMultiWidget::ReleaseFreeCellForTwoD(const QString& windowId)
{
  // A 2D cell cannot follow a 'free' group's rotated camera. Leaving the
  // group first also takes the cell out of the group's geometry component
  // before the 2D path aligns it.
  if (m_FreeCells.count(windowId) > 0 && this->GetSyncLink(windowId, QmitkMxNSyncDimension::Orientation).has_value())
  {
    MITK_WARN << "Render window '" << windowId.toStdString() << "' turns 2D and leaves its orientation group "
              << "'" << this->GetSyncLink(windowId, QmitkMxNSyncDimension::Orientation)->group
              << "', whose view direction is 'free'.";
    this->ClearSyncLink(windowId, QmitkMxNSyncDimension::Orientation);
  }
  return m_FreeCells.erase(windowId) > 0;
}

void QmitkMxNMultiWidget::FinishTwoDAdoption(const QString& windowId)
{
  // Alone in its slice group, the cell shows the slice through its cursor, not the slice it showed
  // before it turned 3D: the cursor is its current state and may have moved since.
  if (!this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice).has_value())
  {
    m_CellCutPoints[windowId] = this->CursorOf(windowId);
  }

  // The 2D-only links are active again: the cell converges like a joiner.
  this->EnforceComponentGeometry(windowId);
  this->ProjectNavigation();
  this->ProjectCameras();
}

void QmitkMxNMultiWidget::FinishThreeDAdoption(const QString& windowId)
{
  this->ApplyThreeDViewDirection(windowId);
  // The initialization fitted the camera; zoom is absolute across render
  // modes, so the cell shows its zoom group's value again.
  this->ProjectCameras();
}

QmitkMxNMultiWidget::RenderMode QmitkMxNMultiWidget::GetRenderMode(const QString& windowId) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "GetRenderMode: unknown render window '" << windowId.toStdString() << "'.";
  }
  return IsThreeD(RendererOf(widget.get())) ? RenderMode::ThreeD : RenderMode::TwoD;
}

bool QmitkMxNMultiWidget::IsAxisApplicable(const QString& windowId, QmitkMxNSyncAxis axis) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "IsAxisApplicable: unknown render window '" << windowId.toStdString() << "'.";
  }
  return IsAxisApplicableTo(RendererOf(widget.get()), axis);
}

bool QmitkMxNMultiWidget::IsAxisApplicableTo(const mitk::BaseRenderer* renderer, QmitkMxNSyncAxis axis)
{
  if (!IsThreeD(renderer))
  {
    return true;
  }
  // A 3D camera has no slice and shows no crosshair, and without image planes
  // in 3D there is no level/window or lookup table to show. It does show a
  // time step.
  return QmitkMxNSyncAxis::Pan == axis || QmitkMxNSyncAxis::Zoom == axis || QmitkMxNSyncAxis::Orientation == axis
         || QmitkMxNSyncAxis::Selection == axis || QmitkMxNSyncAxis::Time == axis;
}

bool QmitkMxNMultiWidget::IsDimensionApplicable(const QString& windowId, QmitkMxNSyncDimension dimension) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  return nullptr != widget && IsAxisApplicableTo(RendererOf(widget.get()), QmitkMxNSyncAxisOf(dimension));
}

bool QmitkMxNMultiWidget::IsConvergenceApplicable(const QString& windowId, QmitkMxNSyncDimension dimension) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "IsConvergenceApplicable: unknown render window '" << windowId.toStdString() << "'.";
  }
  return IsConvergenceApplicableTo(RendererOf(widget.get()), dimension);
}

bool QmitkMxNMultiWidget::IsConvergenceApplicableTo(const mitk::BaseRenderer* renderer,
                                                    QmitkMxNSyncDimension dimension)
{
  return IsAxisApplicableTo(renderer, QmitkMxNSyncAxisOf(dimension))
         && !(IsThreeD(renderer) && QmitkMxNSyncDimension::Pan == dimension);
}

bool QmitkMxNMultiWidget::ConvergesOn(const QString& windowId, QmitkMxNSyncDimension dimension) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  return nullptr != widget && IsConvergenceApplicableTo(RendererOf(widget.get()), dimension);
}

bool QmitkMxNMultiWidget::IsFreeViewDirectionAllowed(const QString& windowId) const
{
  if (RenderMode::ThreeD != this->GetRenderMode(windowId))
  {
    return false;
  }
  const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Orientation);
  if (!link.has_value())
  {
    return true;
  }
  for (const auto& [memberId, member] : this->GetRenderWindowWidgets())
  {
    const auto memberLink = this->GetSyncLink(memberId, QmitkMxNSyncDimension::Orientation);
    if (memberLink.has_value() && memberLink->group == link->group && !IsThreeD(RendererOf(member.get())))
    {
      return false;
    }
  }
  return true;
}

bool QmitkMxNMultiWidget::IsOrientationLinkAllowed(const QString& windowId, const std::string& group) const
{
  if (RenderMode::TwoD != this->GetRenderMode(windowId))
  {
    return true;
  }
  const auto anchorId = this->FindSyncGroupSeed(QmitkMxNSyncDimension::Orientation, group, { windowId });
  return anchorId.isEmpty() || 0 == m_FreeCells.count(anchorId);
}

std::vector<QString> QmitkMxNMultiWidget::ActiveGroupPeers(const QString& windowId,
                                                           QmitkMxNSyncDimension dimension) const
{
  std::vector<QString> peers;
  const auto link = this->GetSyncLink(windowId, dimension);
  if (!link.has_value() || !this->IsDimensionApplicable(windowId, dimension))
  {
    return peers;
  }
  for (const auto& [memberId, member] : this->GetRenderWindowWidgets())
  {
    if (memberId == windowId || !this->IsDimensionApplicable(memberId, dimension))
    {
      continue;
    }
    const auto memberLink = this->GetSyncLink(memberId, dimension);
    if (memberLink.has_value() && memberLink->group == link->group)
    {
      peers.push_back(memberId);
    }
  }
  return peers;
}

void QmitkMxNMultiWidget::SwitchCellToThreeD(QmitkRenderWindowWidget* cell)
{
  m_SeenRenderModes[cell->GetWidgetName()] = RenderMode::ThreeD;
  RendererOf(cell)->SetMapperID(mitk::BaseRenderer::Standard3D);
  this->InstallThreeDInteractorStyle(cell);
}

void QmitkMxNMultiWidget::InstallThreeDInteractorStyle(QmitkRenderWindowWidget* cell)
{
  auto* renderer = RendererOf(cell);

  // Core installs its own interactor style on the first render after a
  // mapper switch. Preparing the render now makes that happen here, once, so
  // the style installed below is not replaced by the next render.
  if (auto* propRenderer = dynamic_cast<mitk::VtkPropRenderer*>(renderer))
  {
    propRenderer->PrepareRender();
  }

  auto* interactor = renderer->GetRenderWindow()->GetInteractor();
  if (nullptr == interactor)
  {
    return;
  }
  auto style = vtkSmartPointer<QmitkMxN3DInteractorStyle>::New();
  style->SetObservedRenderer(renderer->GetVtkRenderer());
  const auto windowId = cell->GetWidgetName();
  style->SetRotationCallback([this, windowId]() { this->OnThreeDCameraRotated(windowId); });
  // Asked from within VTK's event dispatch, which must not see an exception.
  style->SetRotationLock([this, windowId]()
  { return nullptr != this->GetRenderWindowWidget(windowId) && this->IsRotationLocked(windowId); });
  style->SetCameraStepCallback(
    [this, windowId](const QmitkMxN3DCameraState& from, const QmitkMxN3DCameraState& to)
    { this->OnThreeDCameraStep(windowId, from, to); });
  interactor->SetInteractorStyle(style);
}

void QmitkMxNMultiWidget::ApplyThreeDViewDirection(const QString& windowId)
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  auto* renderer = RendererOf(widget.get());
  if (!IsThreeD(renderer) || m_FreeCells.count(windowId) > 0)
  {
    return;
  }
  auto* sliceNavigation = widget->GetSliceNavigationController();
  if (nullptr == sliceNavigation->GetInputWorldTimeGeometry())
  {
    return;
  }
  // The camera follows the plane a 2D cell with this direction would show;
  // setting only the default direction leaves a live controller's plane as
  // it is.
  if (sliceNavigation->GetViewDirection() != sliceNavigation->GetDefaultViewDirection())
  {
    sliceNavigation->SetViewDirectionToDefault();
    sliceNavigation->Update();
  }
  const auto* plane = sliceNavigation->GetCurrentPlaneGeometry();
  if (nullptr != plane && QmitkMxN3DCamera::ApplyViewFrame(renderer->GetVtkRenderer(), *plane))
  {
    mitk::RenderingManager::GetInstance()->RequestUpdate(widget->GetRenderWindow()->GetVtkRenderWindow());
  }
}

void QmitkMxNMultiWidget::OnViewsInitialized()
{
  // A layout being applied re-applies the directions once at its end.
  if (this->IsBusy())
  {
    return;
  }
  // Called from the rendering manager's event dispatch, on behalf of
  // whatever initialized a view, which must not see this editor's errors.
  try
  {
    this->ReconcileExternalRenderModes();
    this->RestoreThreeDViewDirections();
  }
  catch (const mitk::Exception& e)
  {
    MITK_WARN << "MxN: 3D view directions not restored after a view initialization: " << e.GetDescription();
  }
}

void QmitkMxNMultiWidget::ReconcileExternalRenderModes()
{
  ViewDirectionNotifier notifier(this);
  bool reconciled = false;
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    auto* renderer = RendererOf(cell.get());
    const auto mode = IsThreeD(renderer) ? RenderMode::ThreeD : RenderMode::TwoD;
    // Recorded first: the finishing steps initialize views, which re-enters here.
    const bool switched = std::exchange(m_SeenRenderModes[windowId], mode) != mode;
    if (switched)
    {
      // Whoever switched the mapper fitted the window while at it (this runs inside that
      // initialization), but a render-mode switch changes no value: the cell's fit is no fit
      // of its groups.
      m_OwnInitializedWindows.insert(cell->GetRenderWindow()->GetVtkRenderWindow());
    }
    if (RenderMode::ThreeD == mode)
    {
      // Core installs its own style on the first render after a mapper
      // switch, so a cell switched away and back between two view
      // initializations needs the MxN style again in an unchanged mode.
      auto* interactor = renderer->GetRenderWindow()->GetInteractor();
      const bool hasStyle =
        nullptr == interactor || nullptr != QmitkMxN3DInteractorStyle::SafeDownCast(interactor->GetInteractorStyle());
      if (!switched && hasStyle)
      {
        continue;
      }
      this->InstallThreeDInteractorStyle(cell.get());
      this->FinishThreeDAdoption(windowId);
      reconciled = true;
    }
    else
    {
      const bool wasFree = this->ReleaseFreeCellForTwoD(windowId);
      if (!switched && !wasFree)
      {
        continue;
      }
      // The caller chose the plane by setting the default direction.
      this->FinishTwoDAdoption(windowId);
      reconciled = true;
    }
  }
  if (reconciled)
  {
    this->RefreshSyncControls();
  }
}

void QmitkMxNMultiWidget::RestoreThreeDViewDirections()
{
  std::set<std::string> freeGroups;
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    this->ApplyThreeDViewDirection(windowId);
    const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Orientation);
    if (link.has_value() && m_FreeCells.count(windowId) > 0)
    {
      freeGroups.insert(link->group);
    }
  }
  for (const auto& group : freeGroups)
  {
    this->ConvergeFreeOrientationGroup(group);
  }
}

void QmitkMxNMultiWidget::ConvergeFreeOrientationGroup(const std::string& group)
{
  const auto anchorId = this->FindSyncGroupSeed(QmitkMxNSyncDimension::Orientation, group);
  if (anchorId.isEmpty())
  {
    return;
  }
  const auto anchorWidget = this->GetRenderWindowWidget(anchorId);
  auto* anchorRenderer = RendererOf(anchorWidget.get());
  if (!IsThreeD(anchorRenderer))
  {
    return;
  }
  const auto anchorState = QmitkMxN3DCamera::CaptureState(anchorRenderer->GetVtkRenderer()->GetActiveCamera());
  for (const auto& memberId : this->ActiveGroupPeers(anchorId, QmitkMxNSyncDimension::Orientation))
  {
    const auto memberWidget = this->GetRenderWindowWidget(memberId);
    auto* memberRenderer = RendererOf(memberWidget.get());
    if (IsThreeD(memberRenderer)
        && QmitkMxN3DCamera::ApplyDirection(memberRenderer->GetVtkRenderer(), anchorState.directionOfProjection,
                                            anchorState.viewUp))
    {
      mitk::RenderingManager::GetInstance()->RequestUpdate(memberWidget->GetRenderWindow()->GetVtkRenderWindow());
    }
  }
}

void QmitkMxNMultiWidget::OnThreeDCameraStep(const QString& windowId,
                                             const QmitkMxN3DCameraState& from,
                                             const QmitkMxN3DCameraState& to)
{
  // Relays move other cameras programmatically, which no interactor style
  // reports; the guard keeps it that way should a relay ever reach a style.
  if (m_CameraRelayDepth > 0 || nullptr == this->GetRenderWindowWidget(windowId))
  {
    return;
  }
  QScopedValueRollback<unsigned int> guard(m_CameraRelayDepth, m_CameraRelayDepth + 1);
  auto* renderingManager = mitk::RenderingManager::GetInstance();

  // A 3D camera has no limits, so the half-height it shows after the step is its zoom group's
  // value, divided by its factor.
  std::optional<double> halfHeight;
  if (to.visibleHalfHeight > 0.0 && std::abs(from.visibleHalfHeight - to.visibleHalfHeight) > QmitkMxN3DCamera::Tolerance)
  {
    halfHeight = to.visibleHalfHeight * this->ZoomFactorOf(windowId);
  }

  // A pan group holds plane coordinates, which a 3D camera cannot show: the
  // other 3D members move by the step's world vector, and the group's value by
  // its part in the plane the value was taken on, measured in a 2D member that
  // shows that plane. Zoom and pan are shown together, once.
  std::optional<PanValue> panValue;
  const auto worldPan = to.focalPoint - from.focalPoint;
  if (worldPan.GetNorm() > QmitkMxN3DCamera::Tolerance)
  {
    const auto value = this->PanValueOf(windowId);
    for (const auto& memberId : this->ActiveGroupPeers(windowId, QmitkMxNSyncDimension::Pan))
    {
      const auto member = this->GetRenderWindowWidget(memberId);
      auto* memberRenderer = RendererOf(member.get());
      if (IsThreeD(memberRenderer))
      {
        QmitkMxN3DCamera::Translate(memberRenderer->GetVtkRenderer(), worldPan);
        renderingManager->RequestUpdate(member->GetRenderWindow()->GetVtkRenderWindow());
      }
      else if (const auto* plane = memberRenderer->GetCurrentWorldPlaneGeometry();
               !panValue.has_value() && value.has_value() && nullptr != plane && this->HasRealizedCamera(memberId)
               && this->PanPlaneOf(memberId) == value->plane)
      {
        panValue = PanValue{ value->position + QmitkMxN3DCamera::WorldToPlane(*plane, worldPan), value->plane };
      }
    }
  }

  if (halfHeight.has_value() || panValue.has_value())
  {
    this->StoreCameraValues(windowId, halfHeight, panValue);
    this->ProjectCameras();
  }

  // Only a 'Free' cell turns while linked on orientation (a canonical one is
  // locked), and its group is 'Free' throughout.
  if (m_FreeCells.count(windowId) > 0)
  {
    for (const auto& memberId : this->ActiveGroupPeers(windowId, QmitkMxNSyncDimension::Orientation))
    {
      const auto member = this->GetRenderWindowWidget(memberId);
      auto* memberRenderer = RendererOf(member.get());
      if (IsThreeD(memberRenderer)
          && QmitkMxN3DCamera::ApplyDirection(memberRenderer->GetVtkRenderer(), to.directionOfProjection, to.viewUp))
      {
        renderingManager->RequestUpdate(member->GetRenderWindow()->GetVtkRenderWindow());
      }
    }
  }
}

void QmitkMxNMultiWidget::RelayTwoDPanToThreeD(const mitk::BaseRenderer* sender, const mitk::Vector2D& panVector)
{
  const auto* plane = sender->GetCurrentWorldPlaneGeometry();
  if (panVector.GetNorm() <= QmitkMxN3DCamera::Tolerance || nullptr == plane)
  {
    return;
  }
  const auto worldPan = QmitkMxN3DCamera::PlaneToWorld(*plane, panVector);

  for (const auto& [memberId, member] : this->GetRenderWindowWidgets())
  {
    auto* memberRenderer = RendererOf(member.get());
    if (memberRenderer != sender && IsThreeD(memberRenderer)
        && this->IsNavTarget(QmitkMxNSyncDimension::Pan, sender, memberRenderer))
    {
      QmitkMxN3DCamera::Translate(memberRenderer->GetVtkRenderer(), worldPan);
      mitk::RenderingManager::GetInstance()->RequestUpdate(member->GetRenderWindow()->GetVtkRenderWindow());
    }
  }
}

void QmitkMxNMultiWidget::OnThreeDCameraRotated(const QString& windowId)
{
  ViewDirectionNotifier notifier(this);
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget || !IsThreeD(RendererOf(widget.get())) || m_FreeCells.count(windowId) > 0)
  {
    return;
  }
  // An orientation-linked cell keeps the group's direction.
  if (this->GetSyncLink(windowId, QmitkMxNSyncDimension::Orientation).has_value())
  {
    return;
  }
  m_FreeCells.insert(windowId);
}

void QmitkMxNMultiWidget::PropagateOrientation(const QString& sourceId, mitk::AnatomicalPlane viewDirection,
                                               const mitk::TimeGeometry* componentGeometry)
{
  // A change that arrives while a relay is in flight is itself a relayed
  // change; dropping it here is what makes orientation sync cycle-free.
  if (m_OrientationPropagationDepth > 0)
  {
    return;
  }
  if (mitk::AnatomicalPlane::Axial != viewDirection && mitk::AnatomicalPlane::Coronal != viewDirection
      && mitk::AnatomicalPlane::Sagittal != viewDirection)
  {
    return;
  }

  struct DepthGuard
  {
    unsigned int& depth;
    explicit DepthGuard(unsigned int& d) : depth(d) { ++depth; }
    ~DepthGuard() { --depth; }
  } guard(m_OrientationPropagationDepth);

  const auto sourceLink = this->GetSyncLink(sourceId, QmitkMxNSyncDimension::Orientation);
  if (sourceLink.has_value())
  {
    for (const auto& descriptor : this->ListWindowDescriptors())
    {
      if (descriptor.id == sourceId)
      {
        continue;
      }
      const auto memberLink = this->GetSyncLink(descriptor.id, QmitkMxNSyncDimension::Orientation);
      if (!memberLink.has_value() || memberLink->group != sourceLink->group)
      {
        continue;
      }
      const auto memberWidget = this->GetRenderWindowWidget(descriptor.id);
      auto* memberUtility = (nullptr != memberWidget) ? memberWidget->GetUtilityWidget() : nullptr;
      if (nullptr == memberUtility)
      {
        continue;
      }
      m_FreeCells.erase(descriptor.id);
      if (IsThreeD(RendererOf(memberWidget.get())))
      {
        // The slice-plane path would refit the 3D camera to the anterior
        // view; a 3D member only turns its camera.
        memberWidget->GetSliceNavigationController()->SetDefaultViewDirection(viewDirection);
        this->ApplyThreeDViewDirection(descriptor.id);
      }
      else
      {
        memberUtility->SetViewDirectionSelection(viewDirection);
      }
      ++m_OrientationApplyCount;
    }
  }

  // A plane flip re-initializes the stepper and camera of the source (linked
  // on orientation or not) and of each relayed member; restore the
  // component's shared geometry, then every cell shows its groups' values.
  this->EnforceComponentGeometry(sourceId, componentGeometry);
  this->ProjectNavigation();
  this->ProjectCameras();
}

std::vector<QString> QmitkMxNMultiWidget::ComputeGeometryComponent(const QString& windowId) const
{
  const auto descriptors = this->ListWindowDescriptors();

  auto sharesGeometryGroup = [this](const QString& a, const QString& b)
  {
    for (const auto dimension : { QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Orientation })
    {
      // A 3D cell shares the reference geometry through its orientation link
      // only; its inactive slice link connects nothing.
      if (!this->IsDimensionApplicable(a, dimension) || !this->IsDimensionApplicable(b, dimension))
      {
        continue;
      }
      const auto linkA = this->GetSyncLink(a, dimension);
      const auto linkB = this->GetSyncLink(b, dimension);
      // The reserved group shares a world point, which every member shows on its own geometry,
      // as every other window following the application's position does; it ties no grids.
      if (linkA.has_value() && linkB.has_value() && linkA->group == linkB->group
          && QmitkMxNGlobalGroupId != linkA->group)
      {
        return true;
      }
    }
    return false;
  };

  std::set<QString> component{ windowId };
  bool grew = true;
  while (grew)
  {
    grew = false;
    for (const auto& descriptor : descriptors)
    {
      if (component.count(descriptor.id) > 0)
      {
        continue;
      }
      for (const auto& member : component)
      {
        if (sharesGeometryGroup(descriptor.id, member))
        {
          component.insert(descriptor.id);
          grew = true;
          break;
        }
      }
    }
  }

  std::vector<QString> preOrder;
  for (const auto& descriptor : descriptors)
  {
    if (component.count(descriptor.id) > 0)
    {
      preOrder.push_back(descriptor.id);
    }
  }
  return preOrder;
}

const mitk::TimeGeometry* QmitkMxNMultiWidget::ComponentReferenceGeometry(const QString& windowId) const
{
  const auto component = this->ComputeGeometryComponent(windowId);
  if (component.size() < 2)
  {
    return nullptr;
  }

  const auto authorityIt = std::find_if(component.begin(), component.end(),
    [&windowId](const QString& id) { return id != windowId; });
  const auto authorityWidget = this->GetRenderWindowWidget(*authorityIt);
  return nullptr != authorityWidget ? authorityWidget->GetSliceNavigationController()->GetInputWorldTimeGeometry()
                                    : nullptr;
}

void QmitkMxNMultiWidget::EnforceComponentGeometry(const QString& windowId)
{
  this->EnforceComponentGeometry(windowId, this->ComponentReferenceGeometry(windowId));
}

void QmitkMxNMultiWidget::EnforceComponentGeometry(const QString& windowId,
                                                   const mitk::TimeGeometry* referenceGeometry)
{
  if (nullptr == referenceGeometry)
  {
    return;
  }

  std::vector<QString> reinitialized;
  const auto component = this->ComputeGeometryComponent(windowId);

  auto* renderingManager = mitk::RenderingManager::GetInstance();
  std::vector<QString> fitted;
  std::vector<QString> kept;
  for (const auto& memberId : component)
  {
    const auto memberWidget = this->GetRenderWindowWidget(memberId);
    if (nullptr == memberWidget)
    {
      continue;
    }
    auto* sliceNavigation = memberWidget->GetSliceNavigationController();
    const auto* memberGeometry = sliceNavigation->GetInputWorldTimeGeometry();
    if (nullptr != memberGeometry && mitk::Equal(*memberGeometry, *referenceGeometry, mitk::eps, false))
    {
      continue;
    }
    // Nothing to keep yet: a first initialization fits the camera.
    const bool first = nullptr == memberGeometry || nullptr == sliceNavigation->GetCurrentPlaneGeometry();
    (first ? fitted : kept).push_back(memberId);
    reinitialized.push_back(memberId);
  }

  // Only the reference geometry changes; zoom, pan, the slice position and the time step stay
  // what the user set. Re-initializing resets the slice stepper, which the cells' slice groups
  // restore. A fitted first initialization has no value to keep either: the cell shows its
  // groups' values.
  this->RunOwnInitialization(reinitialized, InitEffect::KeepValues, [&]()
  {
    for (const auto& memberId : fitted)
    {
      renderingManager->InitializeView(
        this->GetRenderWindowWidget(memberId)->GetRenderWindow()->GetVtkRenderWindow(), referenceGeometry);
    }
    for (const auto& memberId : kept)
    {
      renderingManager->InitializeView(
        this->GetRenderWindowWidget(memberId)->GetRenderWindow()->GetVtkRenderWindow(), referenceGeometry, false);
    }
  });
}

void QmitkMxNMultiWidget::ReinitSyncGroupGeometry(const QString& windowId)
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "ReinitSyncGroupGeometry: unknown render window '" << windowId.toStdString() << "'.";
  }
  const auto dataStorage = this->GetDataStorage();
  if (nullptr == dataStorage)
  {
    mitkThrow() << "ReinitSyncGroupGeometry: no data storage set on the multi widget.";
  }
  auto* triggerRenderer = mitk::BaseRenderer::GetInstance(widget->GetRenderWindow()->GetVtkRenderWindow());

  // Evaluated with the triggering cell's visibility - "last reinit wins" for
  // the component.
  const auto bounds = dataStorage->ComputeBoundingGeometry3D(BoundingNodes(*dataStorage), "visible", triggerRenderer);
  this->InitializeGeometryComponent(windowId, bounds);
}

void QmitkMxNMultiWidget::InitializeGeometryComponent(const QString& windowId, const mitk::TimeGeometry* geometry)
{
  const auto component = this->ComputeGeometryComponent(windowId);
  this->InitializeCells(component, geometry);
}

void QmitkMxNMultiWidget::InitializeCells(const std::vector<QString>& windowIds, const mitk::TimeGeometry* geometry)
{
  this->RunOwnInitialization(windowIds, InitEffect::Fit, [&]()
  {
    for (const auto& windowId : windowIds)
    {
      if (const auto widget = this->GetRenderWindowWidget(windowId); nullptr != widget)
      {
        mitk::RenderingManager::GetInstance()->InitializeView(widget->GetRenderWindow()->GetVtkRenderWindow(), geometry);
      }
    }
  });
}

void QmitkMxNMultiWidget::RunOwnInitialization(const std::vector<QString>& windowIds, InitEffect effect,
                                               const std::function<void()>& initialize)
{
  auto* renderingManager = mitk::RenderingManager::GetInstance();
  auto* timeNavigation = renderingManager->GetTimeNavigationController();
  const bool opens = !renderingManager->IsChangingViewGeometry();
  const bool own = opens || m_InOwnViewGeometryChange;
  // Every view initialization resets the application-global time step. A run nested in an own
  // change starts after an outer initialization did, so the whole change keeps the time point
  // its first run found.
  const auto timePoint = m_InOwnViewGeometryChange ? m_OwnChangeTimePoint : timeNavigation->GetSelectedTimePoint();
  NavigationWrite write(this);
  mitk::ViewGeometryChangeScope scope(*renderingManager);
  // Restored before the scope closes, so that the flag covers exactly this editor's own work.
  const QScopedValueRollback<bool> ownChange(m_InOwnViewGeometryChange, own);
  const QScopedValueRollback<mitk::TimePointType> ownChangeTime(m_OwnChangeTimePoint, timePoint);
  if (own)
  {
    for (const auto& windowId : windowIds)
    {
      if (const auto widget = this->GetRenderWindowWidget(windowId); nullptr != widget)
      {
        m_OwnInitializedWindows.insert(widget->GetRenderWindow()->GetVtkRenderWindow());
      }
    }
  }
  try
  {
    initialize();
    if (InitEffect::KeepValues == effect)
    {
      // Before the projections, so that they show the values at the user's time step. A time
      // point the new time geometry does not cover keeps the step the initialization set.
      RestoreGlobalTime(timeNavigation, nullptr, timePoint);
    }
    else
    {
      this->TakeFittedValues(windowIds);
      this->TakeFittedCameraValues(windowIds);
    }
    this->ProjectNavigation();
    this->ProjectCameras();
  }
  catch (...)
  {
    // The change ends without ViewGeometryChangedEvent, which would have taken the marks.
    if (opens)
    {
      m_OwnInitializedWindows.clear();
    }
    throw;
  }
}

unsigned int QmitkMxNMultiWidget::GetOrientationApplyCount() const
{
  return m_OrientationApplyCount;
}

void QmitkMxNMultiWidget::SetLookupTable(const QString& windowId, mitk::DataNode* node, mitk::LookupTable* lookupTable)
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "SetLookupTable: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (nullptr == node)
  {
    mitkThrow() << "SetLookupTable: node must not be null.";
  }
  if (nullptr == lookupTable)
  {
    mitkThrow() << "SetLookupTable: lookupTable must not be null.";
  }

  if (!this->IsDimensionApplicable(windowId, QmitkMxNSyncDimension::Lut))
  {
    mitkThrow() << "SetLookupTable: a lookup table does not apply to window '" << windowId.toStdString()
                << "' (a 3D view).";
  }

  const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Lut);
  if (!link.has_value())
  {
    // Unlinked cells keep the classic node-global write, staying coupled to
    // the global colormap controls like an unlinked cell's level/window.
    mitk::ImageVtkMapper2D::ApplyLookupTable(node, lookupTable);
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    return;
  }

  std::vector<QString> targets{ windowId };
  for (const auto& peerId : this->ActiveGroupPeers(windowId, QmitkMxNSyncDimension::Lut))
  {
    targets.push_back(peerId);
  }

  for (const auto& targetId : targets)
  {
    const auto targetWidget = this->GetRenderWindowWidget(targetId);
    if (nullptr == targetWidget)
    {
      continue;
    }
    auto* targetRenderer = mitk::BaseRenderer::GetInstance(
      targetWidget->GetRenderWindow()->GetVtkRenderWindow());
    if (nullptr == targetRenderer)
    {
      continue;
    }
    mitk::ImageVtkMapper2D::ApplyLookupTable(node, lookupTable, targetRenderer);
    mitk::RenderingManager::GetInstance()->RequestUpdate(
      targetWidget->GetRenderWindow()->GetVtkRenderWindow());
  }
}

void QmitkMxNMultiWidget::SetLevelWindow(const QString& windowId, mitk::DataNode* node,
                                         const mitk::LevelWindow& levelWindow)
{
  this->ApplyLevelWindow(windowId, node,
    [&levelWindow](mitk::LevelWindow& value) { value = levelWindow; });
}

void QmitkMxNMultiWidget::AdjustLevelWindow(const QString& windowId, mitk::DataNode* node,
                                            mitk::ScalarType levelDelta, mitk::ScalarType windowDelta)
{
  this->ApplyLevelWindow(windowId, node,
    [levelDelta, windowDelta](mitk::LevelWindow& value)
    {
      value.SetLevelWindow(value.GetLevel() + levelDelta, value.GetWindow() + windowDelta);
    });
}

void QmitkMxNMultiWidget::ApplyLevelWindow(const QString& windowId, mitk::DataNode* node,
                                           const std::function<void(mitk::LevelWindow&)>& modify)
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "ApplyLevelWindow: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (nullptr == node)
  {
    mitkThrow() << "ApplyLevelWindow: node must not be null.";
  }

  if (!this->IsDimensionApplicable(windowId, QmitkMxNSyncDimension::Windowing))
  {
    mitkThrow() << "ApplyLevelWindow: level/window does not apply to window '" << windowId.toStdString()
                << "' (a 3D view).";
  }

  const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Windowing);
  if (!link.has_value())
  {
    // Unlinked cells keep the classic node-global write, staying coupled to
    // the global level/window controls like the gesture path's fallback.
    mitk::LevelWindow levelWindow;
    node->GetLevelWindow(levelWindow);
    modify(levelWindow);
    node->SetProperty("levelwindow", mitk::LevelWindowProperty::New(levelWindow));
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    return;
  }

  std::vector<QString> targets{ windowId };
  for (const auto& peerId : this->ActiveGroupPeers(windowId, QmitkMxNSyncDimension::Windowing))
  {
    targets.push_back(peerId);
  }

  for (const auto& targetId : targets)
  {
    const auto targetWidget = this->GetRenderWindowWidget(targetId);
    if (nullptr == targetWidget)
    {
      continue;
    }
    auto* targetRenderer = mitk::BaseRenderer::GetInstance(
      targetWidget->GetRenderWindow()->GetVtkRenderWindow());
    if (nullptr == targetRenderer)
    {
      continue;
    }
    // Read renderer-specific with node-global fallback, write renderer-
    // specific: same per-member semantics as the synchronized gesture, so the
    // mapper prefers the member's own value from now on.
    mitk::LevelWindow levelWindow;
    if (!node->GetLevelWindow(levelWindow, targetRenderer))
    {
      continue;  // nothing to derive a member value from
    }
    modify(levelWindow);
    node->SetProperty("levelwindow", mitk::LevelWindowProperty::New(levelWindow), targetRenderer);
    mitk::RenderingManager::GetInstance()->RequestUpdate(
      targetWidget->GetRenderWindow()->GetVtkRenderWindow());
  }
}

void QmitkMxNMultiWidget::SetCleanView(bool cleanView)
{
  if (cleanView == m_CleanView)
  {
    return;
  }

  m_CleanView = cleanView;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    if (auto* proximity = renderWindowWidget->findChild<QmitkRenderWindowProximity*>(
          QString(), Qt::FindDirectChildrenOnly))
    {
      proximity->SetSuppressed(cleanView);
    }
    if (auto* cellOverlay = renderWindowWidget->findChild<QmitkMxNCellOverlay*>(
          QString(), Qt::FindDirectChildrenOnly))
    {
      cellOverlay->SetCleanView(cleanView);
    }
  }

  emit CleanViewChanged(cleanView);
}

bool QmitkMxNMultiWidget::IsCleanView() const
{
  return m_CleanView;
}

QKeySequence QmitkMxNMultiWidget::CleanViewShortcut()
{
  // F11 is the Workbench's full screen; its shifted sibling is the
  // distraction-free idiom, and nothing in MITK binds it.
  return QKeySequence(Qt::SHIFT | Qt::Key_F11);
}

void QmitkMxNMultiWidget::SetLevelWindowReadoutVisible(bool visible)
{
  m_LevelWindowReadoutVisible = visible;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    if (auto* cellOverlay = renderWindowWidget->findChild<QmitkMxNCellOverlay*>(
          QString(), Qt::FindDirectChildrenOnly))
    {
      cellOverlay->SetReadoutVisible(visible);
    }
  }
}

void QmitkMxNMultiWidget::SetWindowTitlesVisible(bool visible)
{
  m_WindowTitlesVisible = visible;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    if (auto* cellOverlay = renderWindowWidget->findChild<QmitkMxNCellOverlay*>(
          QString(), Qt::FindDirectChildrenOnly))
    {
      cellOverlay->SetTitleVisible(visible);
    }
    if (auto* utilityWidget = renderWindowWidget->GetUtilityWidget(); nullptr != utilityWidget)
    {
      utilityWidget->SetTitleVisible(visible);
    }
  }
}

void QmitkMxNMultiWidget::SetNavigatorExpanded(bool expanded)
{
  if (expanded == m_NavigatorExpanded)
  {
    return;
  }

  m_NavigatorExpanded = expanded;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    if (auto* cellOverlay = renderWindowWidget->findChild<QmitkMxNCellOverlay*>(
          QString(), Qt::FindDirectChildrenOnly))
    {
      cellOverlay->SetNavigatorExpanded(expanded);
    }
  }

  emit NavigatorExpandedChanged(expanded);
}

bool QmitkMxNMultiWidget::IsNavigatorExpanded() const
{
  return m_NavigatorExpanded;
}

void QmitkMxNMultiWidget::RequestLayoutEditor(LayoutEditorRequest request)
{
  emit LayoutEditorRequested(request);
}

void QmitkMxNMultiWidget::ShowLayoutLoadFeedback()
{
  // Busy from here on, dialog or not: the caller defers the apply, and a REST
  // layout request accepted in between would collide with it.
  m_LayoutLoadPending = true;

  if (!this->isVisible() || !m_LoadDialog.isNull())
  {
    return;
  }

  auto* dialog = new QDialog(this);
  dialog->setWindowTitle(tr("Loading layout"));
  // Modal, and the pumping during the rebuild excludes user input, so the user
  // cannot reach the half rebuilt cell tree. Posted events, timers and queued
  // cross-thread calls (such as REST requests) are still delivered:
  // 'ApplyLayout' refuses to be re-entered and the REST bindings refuse MxN
  // requests while 'IsBusy()' holds, but other callers - a view's
  // timer, a non-MxN REST endpoint, a DataStorage change - do reach the editor
  // mid-rebuild. The accessors they use tolerate the missing active cell.
  dialog->setWindowModality(Qt::ApplicationModal);

  auto* label = new QLabel(tr("Reading the layout..."), dialog);
  auto* bar = new QProgressBar(dialog);
  bar->setRange(0, 100);
  bar->setValue(0);
  bar->setTextVisible(false);

  auto* dialogLayout = new QVBoxLayout(dialog);
  dialogLayout->addWidget(label);
  dialogLayout->addWidget(bar);
  dialog->setFixedWidth(360);
  dialog->show();

  // The caller blocks the UI thread immediately after this, and a window the
  // platform has not exposed yet is never presented - Qt paints it into a
  // surface nobody is showing. The first dialog of a session is the slow one
  // (window creation plus the stylesheet cascade); a later one is instant
  // because the first already paid for it. Waiting for the exposure here rather
  // than trusting a fixed delay is what makes the first load behave like the
  // rest. Safe at this point: the editor has not been touched yet, so nothing
  // delivered can reach a half-rebuilt cell tree, and user input stays out.
  QElapsedTimer exposeClock;
  exposeClock.start();
  while (exposeClock.elapsed() < 1000)
  {
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
    auto* handle = dialog->windowHandle();
    if (nullptr != handle && handle->isExposed())
    {
      break;
    }
  }

  m_LoadDialog = dialog;
  m_LoadLabel = label;
  m_LoadBar = bar;
}

void QmitkMxNMultiWidget::StepLayoutLoadFeedback(int percent, const QString& label)
{
  if (m_LoadDialog.isNull())
  {
    return;
  }

  if (!m_LoadLabel.isNull())
  {
    m_LoadLabel->setText(label);
  }
  if (!m_LoadBar.isNull())
  {
    m_LoadBar->setValue(percent);
  }

  // The rebuild holds the UI thread, and a thread that pumps no messages gets
  // nothing composited - so without this the bar would not move at all. User
  // input stays excluded and the dialog is modal, but posted events, timers
  // and queued cross-thread calls are delivered here, in the middle of the
  // rebuild (see ShowLayoutLoadFeedback for who is kept out and who is not).
  QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void QmitkMxNMultiWidget::TickLayoutLoadFeedbackCell()
{
  if (m_LoadDialog.isNull() || m_LoadCellTarget <= 0)
  {
    return;
  }

  ++m_LoadCellsDone;
  // Cell construction dominates a load, so it owns the middle of the bar.
  const int span = LoadPercentCellsEnd - LoadPercentCellsBegin;
  this->StepLayoutLoadFeedback(
    LoadPercentCellsBegin + span * (m_LoadCellsDone - 1) / m_LoadCellTarget,
    tr("Creating window %1 of %2").arg(m_LoadCellsDone).arg(m_LoadCellTarget));
}

void QmitkMxNMultiWidget::HideLayoutLoadFeedback()
{
  m_LayoutLoadPending = false;
  m_LoadCellTarget = 0;
  m_LoadCellsDone = 0;
  if (m_LoadDialog.isNull())
  {
    return;
  }

  auto* dialog = m_LoadDialog.data();
  m_LoadDialog = nullptr;
  m_LoadLabel = nullptr;
  m_LoadBar = nullptr;

  // Not now: applying a layout leaves the realization of the new windows and
  // their first render to the event loop, and that tail is as long as the
  // blocking part. Closing when the apply returns uncovers a still-frozen
  // editor for the rest of it.
  QTimer::singleShot(0, dialog, [dialog]()
  {
    dialog->close();
    dialog->deleteLater();
  });
}

namespace
{
  // What a plate's glyphs should measure against the cell they sit in, before
  // the cell's own ceiling and the legible range cut it down.
  constexpr double PeekDesiredShortEdgeFraction = 0.13;

  /** \brief The size a cell's peek plate is laid out against: its render
   *         window, the same rect the cell overlay centres the plate in. */
  QSize PeekCellSize(const QmitkRenderWindowWidget* cell)
  {
    auto* renderWindow = cell->GetRenderWindow();
    return nullptr != renderWindow ? renderWindow->geometry().size() : QSize();
  }
}

QmitkMxNMultiWidget::PeekGeometry QmitkMxNMultiWidget::ResolvePeekGeometry() const
{
  // Every cell inherits this widget's font, which is what lets one line height
  // stand for all of them.
  const int textLineHeight = QmitkMxNCellOverlay::PeekTextLineHeight(this->font());

  int box = 0;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    // A maximized layout keeps the hidden cells registered; sizing from a
    // hidden sliver would shrink the one plate the user can see.
    if (!renderWindowWidget->isVisible())
    {
      continue;
    }

    const QSize cellSize = PeekCellSize(renderWindowWidget.get());
    const int maxBox = QmitkMxNCellOverlay::MaxPeekGlyphBox(cellSize, textLineHeight);
    if (maxBox <= 0)
    {
      continue;
    }

    const int shortEdge = std::min(cellSize.width(), cellSize.height());
    const int desired = std::min(qRound(PeekDesiredShortEdgeFraction * shortEdge), maxBox);
    box = box == 0 ? desired : std::min(box, desired);
  }

  // Clamping up to the floor is safe: every cell counted admits at least that
  // much, so no eligible cell is asked for more than it can host.
  PeekGeometry geometry;
  geometry.glyphBox =
    box == 0 ? 0 : std::clamp(box, QmitkMxNCellOverlay::PeekGlyphBoxMin, QmitkMxNCellOverlay::PeekGlyphBoxMax);
  return geometry;
}

void QmitkMxNMultiWidget::SetSyncPeek(bool visible, std::optional<QmitkMxNSyncAxis> axis)
{
  m_SyncPeekVisible = visible;
  m_SyncPeekAxis = visible ? axis : std::nullopt;

  // In arrange mode the plates are already up, so the strip only moves the
  // emphasis - through the arrange mode, which arbitrates between the strip
  // and the other surfaces that point at an axis.
  if (m_SyncPeekVisible)
  {
    QStringList partners;
    QColor hue;
    if (m_SyncPeekAxis.has_value() && !m_SyncPeekHoverCell.isEmpty())
    {
      const std::string group = this->ResolveCellAxisGroup(m_SyncPeekHoverCell, *m_SyncPeekAxis);
      if (!group.empty())
      {
        try
        {
          hue = this->GetSyncGroupOverlayColor(group);
          partners = this->CellsSharingAxis(QString::fromStdString(group), *m_SyncPeekAxis);
        }
        catch (const mitk::Exception&)
        {
          hue = QColor();
        }
      }
    }
    m_ArrangeMode->SetHighlight(QmitkMxNArrangeMode::HighlightSource::Strip, m_SyncPeekAxis,
                                partners, hue, m_SyncPeekHoverCell);
  }
  else
  {
    m_ArrangeMode->ClearHighlight(QmitkMxNArrangeMode::HighlightSource::Strip);
  }
  this->RefreshSyncPeekPlates();
}

QmitkMxNArrangeMode* QmitkMxNMultiWidget::GetArrangeMode() const
{
  return m_ArrangeMode;
}

void QmitkMxNMultiWidget::RequestSyncPeekRefresh()
{
  // Only arrange mode keeps plates up across a resize; the hover peek is torn
  // down by the layout changes that resize cells.
  if (m_SyncPeekRefreshPending || nullptr == m_ArrangeMode || !m_ArrangeMode->IsActive())
  {
    return;
  }
  m_SyncPeekRefreshPending = true;
  QTimer::singleShot(0, this, [this]()
  {
    m_SyncPeekRefreshPending = false;
    this->RefreshSyncPeekPlates();
  });
}

void QmitkMxNMultiWidget::RefreshSyncPeekPlates()
{
  const bool arranging = nullptr != m_ArrangeMode && m_ArrangeMode->IsActive();
  const bool up = arranging || m_SyncPeekVisible;
  const auto axis = arranging ? m_ArrangeMode->GetHighlightAxis() : m_SyncPeekAxis;
  // The plate of the window the pointed-at element belongs to names the axis.
  const QString namingWindowId = arranging ? m_ArrangeMode->GetHighlightNamingWindowId()
                                           : (axis.has_value() ? m_SyncPeekHoverCell : QString());

  const PeekGeometry geometry = up ? this->ResolvePeekGeometry() : PeekGeometry();
  const int box = geometry.glyphBox;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    auto* cellOverlay = renderWindowWidget->findChild<QmitkMxNCellOverlay*>(
      QString(), Qt::FindDirectChildrenOnly);
    if (nullptr == cellOverlay)
    {
      continue;
    }
    // Only hosting and sizing are decided over the visible cells; lowering
    // reaches every cell, or one hidden while the peek was up would come back
    // still showing it.
    const bool hosts = box > 0 && renderWindowWidget->isVisible();
    cellOverlay->SetSyncPeek(hosts, axis, hosts ? box : 0, namingWindowId);
  }
}

bool QmitkMxNMultiWidget::IsSyncPeekVisible() const
{
  return m_SyncPeekVisible;
}

std::optional<QmitkMxNSyncAxis> QmitkMxNMultiWidget::GetSyncPeekAxis() const
{
  return m_SyncPeekAxis;
}

void QmitkMxNMultiWidget::SetSyncPeekTimings(int dwellMs, int graceMs)
{
  m_SyncPeekDwellMs = std::max(0, dwellMs);
  m_SyncPeekGraceMs = std::max(0, graceMs);
}

void QmitkMxNMultiWidget::OnSyncPeekHovered(bool overStrip, std::optional<QmitkMxNSyncAxis> axis)
{
  // With arrange mode on the plates are up already, so there is nothing for a
  // dwell to guard: the strip answers at once, like a peek that is up.
  const bool platesUp = m_SyncPeekVisible || m_ArrangeMode->IsActive();
  if (overStrip)
  {
    m_SyncPeekGrace->stop();
    if (platesUp)
    {
      // Once the peek is up the user is comparing axes; a per-axis delay there
      // would feel sluggish. The dwell guards only the first engagement.
      //
      // The emphasis latches: the gaps between glyph boxes are an artifact of
      // the strip's layout, not the user withdrawing the question, and letting
      // them clear it makes a slide along the row flicker axis - none - axis at
      // every boundary. It moves only when another glyph claims it, and is
      // dropped only when the pointer leaves the strip.
      this->SetSyncPeek(true, axis.has_value() ? axis : m_SyncPeekAxis);
      return;
    }

    if (axis.has_value())
    {
      // A different glyph restarts the rest, which is what keeps a pointer that
      // sweeps across the strip from raising anything.
      m_SyncPeekPendingAxis = axis;
      m_SyncPeekDwell->start(m_SyncPeekDwellMs);
    }
    else if (!m_SyncPeekDwell->isActive())
    {
      // Entered the strip on a gap: still an engagement, just not on an axis yet.
      m_SyncPeekDwell->start(m_SyncPeekDwellMs);
    }
    return;
  }

  // The pointer left the strip. A short grace covers a clipped corner on the way
  // along it and the crossing from one cell's strip to another's, where Qt sends
  // the leave before the enter.
  if (platesUp)
  {
    m_SyncPeekGrace->start(m_SyncPeekGraceMs);
    return;
  }
  m_SyncPeekDwell->stop();
  m_SyncPeekPendingAxis.reset();
}

void QmitkMxNMultiWidget::LowerSyncPeek()
{
  m_SyncPeekDwell->stop();
  m_SyncPeekGrace->stop();
  m_SyncPeekPendingAxis.reset();
  this->SetSyncPeek(false, std::nullopt);
}

QStringList QmitkMxNMultiWidget::CellsSharingAxis(const QString& group, QmitkMxNSyncAxis axis) const
{
  QStringList result;
  const auto groupId = group.toStdString();
  try
  {
    // Every window follows the application's time, which is all 'global'
    // stands for on Time; no other group holds a window on it.
    if (QmitkMxNSyncAxis::Time == axis)
    {
      if (QmitkMxNGlobalGroupId == groupId)
      {
        for (const auto& descriptor : this->ListWindowDescriptors())
        {
          result.append(descriptor.id);
        }
      }
      return result;
    }

    const auto dimension = QmitkMxNSyncAxisDimension(axis);
    for (const auto& info : this->GetSyncGroupInfos())
    {
      if (info.id != groupId)
      {
        continue;
      }
      if (QmitkMxNSyncAxis::Selection == axis)
      {
        for (const auto& windowId : info.selectionMembers)
        {
          result.append(windowId);
        }
      }
      else if (dimension.has_value())
      {
        // 'members' is keyed only for dimensions some cell links, so a missing
        // key is the common "nobody links this axis" case, not an error.
        const auto it = info.members.find(*dimension);
        if (it != info.members.end())
        {
          for (const auto& windowId : it->second)
          {
            if (this->IsDimensionApplicable(windowId, *dimension))
            {
              result.append(windowId);
            }
          }
        }
      }
      break;
    }
  }
  catch (const mitk::Exception&)
  {
    result.clear();  // transient mid-layout-change state
  }
  return result;
}

std::string QmitkMxNMultiWidget::ResolveCellAxisGroup(const QString& windowId, QmitkMxNSyncAxis axis) const
{
  if (QmitkMxNSyncAxis::Time == axis)
  {
    return nullptr != this->GetRenderWindowWidget(windowId) ? QmitkMxNGlobalGroupId : std::string();
  }
  // Selection is single-valued per cell and lives on the connector, not in the
  // per-dimension links.
  if (QmitkMxNSyncAxis::Selection == axis)
  {
    return this->GetCellSelectionGroup(windowId);
  }
  const auto dimension = QmitkMxNSyncAxisDimension(axis);
  if (!dimension.has_value() || !this->IsDimensionApplicable(windowId, *dimension))
  {
    return std::string();
  }
  if (const auto link = this->GetSyncLink(windowId, *dimension))
  {
    return link->group;
  }
  return std::string();
}

void QmitkMxNMultiWidget::SetCellDisplayName(const QString& windowId, const QString& name)
{
  const auto cell = this->GetRenderWindowWidget(windowId);
  if (nullptr == cell)
  {
    mitkThrow() << "SetCellDisplayName: unknown window '" << windowId.toStdString() << "'.";
  }

  const auto displayName = name.trimmed();
  if (displayName == cell->GetDisplayName())
  {
    return;
  }
  cell->SetDisplayName(displayName);
  emit SyncLinksChanged();
}

QString QmitkMxNMultiWidget::CellLabel(const QString& windowId) const
{
  const auto cell = this->GetRenderWindowWidget(windowId);
  if (nullptr != cell && !cell->GetDisplayName().isEmpty())
  {
    return cell->GetDisplayName();
  }
  // A layout built by SetLayout never names its cells, so the bare tail of the
  // id is what a window is called in the absence of a display name.
  const auto separator = windowId.indexOf(QStringLiteral("__"));
  return separator >= 0 ? windowId.mid(separator + 2) : windowId;
}


QList<QmitkMxNSyncBarcodeWidget::AxisSlot>
QmitkMxNMultiWidget::BuildBarcodeSlots(const QString& windowId) const
{
  QList<QmitkMxNSyncBarcodeWidget::AxisSlot> axisSlots;
  axisSlots.reserve(QmitkMxNSyncAxisCount);

  // The selection axis is single-valued per cell: every cell carries exactly one
  // selection group, including the default group every cell starts in. The slot
  // shows that group's hue - consistently with the group card and the render
  // frame - so the default group is not treated as a special "no sync" case.
  const auto selectionSlot = [this, &windowId](QmitkMxNSyncAxis axis, const QString& label)
  {
    QmitkMxNSyncBarcodeWidget::AxisSlot slot;
    slot.axis = axis;
    slot.label = label;
    const auto renderWindowWidget = this->GetRenderWindowWidget(windowId);
    auto* utilityWidget = renderWindowWidget ? renderWindowWidget->GetUtilityWidget() : nullptr;
    if (nullptr != utilityWidget)
    {
      const auto index = utilityWidget->GetSyncGroup();
      if (const auto recorded = m_GroupNameByIndex.find(index); recorded != m_GroupNameByIndex.end())
      {
        try
        {
          slot.color = this->GetSyncGroupColor(recorded->second);
          slot.tooltip = tr("%1 - group %2").arg(
            label, QString::fromStdString(this->GetSyncGroupDisplayName(recorded->second)));
        }
        catch (const mitk::Exception&)
        {
        }
      }
    }
    if (!slot.color.isValid())
    {
      slot.tooltip = tr("%1 - not linked").arg(label);
    }
    return slot;
  };

  for (const auto axis : QmitkMxNAllSyncAxes)
  {
    const QString label = QmitkMxNSyncAxisLabel(axis);
    if (QmitkMxNSyncAxis::Time == axis)
    {
      // Every window follows the application's time through 'global', drawn in
      // the colour it takes on furniture that is dark in every style.
      QmitkMxNSyncBarcodeWidget::AxisSlot slot;
      slot.axis = axis;
      slot.label = label;
      slot.color = this->GetSyncGroupOverlayColor(QmitkMxNGlobalGroupId);
      slot.tooltip = tr("%1 - group %2").arg(label, QString::fromStdString(GLOBAL_GROUP_DISPLAY_NAME));
      axisSlots.append(slot);
      continue;
    }
    if (QmitkMxNSyncAxis::Selection == axis)
    {
      axisSlots.append(selectionSlot(axis, label));
      continue;
    }
    const auto maybeDimension = QmitkMxNSyncAxisDimension(axis);
    if (!maybeDimension.has_value())
    {
      continue;
    }
    const auto dimension = *maybeDimension;

    // A per-dimension axis: the slot carries the group hue when linked and is an
    // unsynced gap otherwise, plus the axis glyph the barcode draws when wide
    // enough.
    QmitkMxNSyncBarcodeWidget::AxisSlot slot;
    slot.axis = axis;
    slot.label = label;
    if (const auto link = this->GetSyncLink(windowId, dimension); link.has_value())
    {
      try
      {
        slot.color = this->GetSyncGroupOverlayColor(link->group);
        const auto offsetText = FormatSyncOffset(dimension, link->offset);
        // A link that does not converge on this cell (pan on a 3D view) keeps
        // its stored offset for the 2D views; showing it here would mark a
        // shift the cell does not exhibit.
        const bool offsetHidden = !this->ConvergesOn(windowId, dimension);
        if (!offsetHidden)
        {
          slot.offsetText = offsetText;
          slot.hasOffset = !slot.offsetText.isEmpty();
        }
        const auto groupName = QString::fromStdString(this->GetSyncGroupDisplayName(link->group));
        if (offsetText.isEmpty())
        {
          slot.tooltip = tr("%1 - group %2").arg(label, groupName);
        }
        else if (offsetHidden)
        {
          slot.tooltip = tr("%1 - group %2, offset %3 kept for 2D views").arg(label, groupName, offsetText);
        }
        else
        {
          slot.tooltip = tr("%1 - group %2, offset %3").arg(label, groupName, offsetText);
        }
      }
      catch (const mitk::Exception&)
      {
        // Group not registered mid-change; leave the slot a gap this round.
      }
    }
    if (!slot.color.isValid())
    {
      slot.tooltip = tr("%1 - not linked").arg(label);
    }
    slot.applicable = this->IsDimensionApplicable(windowId, dimension);
    if (!slot.applicable)
    {
      slot.tooltip = tr("%1 - not applicable to 3D views").arg(label);
    }
    axisSlots.append(slot);
  }

  for (const auto& [axis, reason] : this->GetOutOfRange(windowId))
  {
    const int index = QmitkMxNSyncAxisToSlot(axis);
    if (index >= axisSlots.size())
    {
      continue;
    }
    auto& slot = axisSlots[index];
    slot.warning = reason;
    slot.tooltip += QStringLiteral("\n") + reason;
  }

  return axisSlots;
}

void QmitkMxNMultiWidget::RefreshSyncBarcodes()
{
  std::map<QmitkRenderWindowUtilityWidget::GroupSyncIndexType, int> selectionGroupSizes;
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    if (const auto* utilityWidget = renderWindowWidget->GetUtilityWidget(); nullptr != utilityWidget)
    {
      ++selectionGroupSizes[utilityWidget->GetSyncGroup()];
    }
  }

  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    auto* utilityWidget = renderWindowWidget->GetUtilityWidget();
    if (nullptr == utilityWidget)
    {
      continue;
    }
    utilityWidget->SetSyncBarcodeSlots(this->BuildBarcodeSlots(windowId));

    // The Data popup states with whom its selection is shared, from the same
    // registry the barcode's selection slot reads.
    const auto index = utilityWidget->GetSyncGroup();
    const int groupSize = selectionGroupSizes[index];
    QString scopeText;
    if (1 == groupSize)
    {
      scopeText = tr("Only this window");
    }
    else if (const auto recorded = m_GroupNameByIndex.find(index); recorded != m_GroupNameByIndex.end())
    {
      scopeText = tr("Shared with %1 (%2 windows)")
                    .arg(QString::fromStdString(this->GetSyncGroupDisplayName(recorded->second)))
                    .arg(groupSize);
    }
    utilityWidget->GetNodeSelectionWidget()->SetScopeText(scopeText);
  }
}

QColor QmitkMxNMultiWidget::GetSyncGroupOverlayColor(const std::string& group) const
{
  return QmitkMxNGlobalGroupId == group ? QColor(GLOBAL_GROUP_OVERLAY_COLOR) : this->GetSyncGroupColor(group);
}

QColor QmitkMxNMultiWidget::GetSyncGroupColor(const std::string& group) const
{
  if (QmitkMxNGlobalGroupId == group)
  {
    return QColor(QmitkIconTheme::GetColor());
  }

  // A layout-designer-set color wins over the default hue and is honored
  // verbatim (not themed), so a designed layout looks the same in dark and
  // light styles.
  const auto explicitColor = m_GroupColors.find(group);
  if (explicitColor != m_GroupColors.end())
  {
    return QColor(QString::fromStdString(explicitColor->second));
  }

  const auto it = std::find(m_GroupHueOrder.begin(), m_GroupHueOrder.end(), group);
  if (it == m_GroupHueOrder.end())
  {
    mitkThrow() << "GetSyncGroupColor: unknown group '" << group << "'.";
  }

  const auto position = static_cast<std::size_t>(std::distance(m_GroupHueOrder.begin(), it));
  return QColor(GROUP_HUE_PALETTE[position % GROUP_HUE_PALETTE.size()]);
}

QmitkMxNMultiWidget::CellGroupIdentity
QmitkMxNMultiWidget::ResolveCellGroupIdentity(const QString& windowId) const
{
  CellGroupIdentity identity;

  std::vector<std::string> distinctGroups;  // in dimension order, de-duplicated
  for (const auto dimension : QmitkMxNAllSyncDimensions)
  {
    if (!this->IsDimensionApplicable(windowId, dimension))
    {
      continue;
    }
    // The reserved group follows the application, not a group of windows, so it says nothing about
    // which group a cell belongs to.
    const auto link = this->GetSyncLink(windowId, dimension);
    if (!link.has_value() || QmitkMxNGlobalGroupId == link->group)
    {
      continue;
    }
    if (std::find(distinctGroups.begin(), distinctGroups.end(), link->group) == distinctGroups.end())
    {
      distinctGroups.push_back(link->group);
    }
  }

  // Data selection counts toward frame identity like the dimensions. A solid
  // hue means the cell is wholly one group across those axes; a cell
  // whose axes (selection included) name more than one group is an honest split
  // and reads gray. Every cell always has a selection group (default group,
  // engine index 1), so a fresh cell is at least Mono(default group) and
  // 'None' is not normally reachable.
  const auto selectionGroup = this->GetCellSelectionGroup(windowId);
  if (!selectionGroup.empty() &&
      std::find(distinctGroups.begin(), distinctGroups.end(), selectionGroup) == distinctGroups.end())
  {
    distinctGroups.push_back(selectionGroup);
  }

  if (distinctGroups.empty())
  {
    return identity;
  }

  // A single hue only when every linked dimension names the same group; a
  // heterogeneous cell stays neutral rather than picking one hue that would
  // misrepresent it (the barcode and editor carry the per-dimension detail).
  try
  {
    if (distinctGroups.size() == 1)
    {
      identity.hue = this->GetSyncGroupColor(distinctGroups.front());
      identity.kind = CellGroupIdentityKind::Mono;
    }
    else
    {
      identity.kind = CellGroupIdentityKind::Complex;
    }
  }
  catch (const mitk::Exception&)
  {
    // Group not registered mid-layout-change; treat as no identity this pass.
    return CellGroupIdentity();
  }

  return identity;
}

void QmitkMxNMultiWidget::RefreshFrameColors()
{
  for (const auto& [windowId, renderWindowWidget] : this->GetRenderWindowWidgets())
  {
    // The border always carries group identity - the mono group hue, else a
    // neutral gray (ungrouped or heterogeneous) - so an active grouped cell
    // keeps its hue rather than losing it to a highlight color. Active-ness is
    // marked by white corner brackets the cell overlay paints on top. This is
    // the single MxN writer of the border stylesheet; it never touches the
    // shared 'SetDecorationColor' (which would leak into StdMultiWidget).
    // Dark-theme colors; a light theme would derive its own (deferred).
    const auto identity = this->ResolveCellGroupIdentity(windowId);
    const QColor border = (CellGroupIdentityKind::Mono == identity.kind) ? identity.hue : QColor(0x60, 0x60, 0x60);

    // Writing the sheet repolishes the whole cell subtree, which costs
    // milliseconds; every refresh walks all cells while a change usually
    // touches few of them, so almost every write here would re-set a border to
    // the colour it already has.
    QColor& lastBorder = m_CellBorderColors[windowId];
    if (lastBorder != border)
    {
      lastBorder = border;
      renderWindowWidget->setStyleSheet("QmitkRenderWindowWidget { border: 2px solid " +
                                        border.name(QColor::HexRgb) + "; }");
    }

    // Repaint the overlay so its active-corner brackets track the active change.
    if (auto* overlay = renderWindowWidget->findChild<QmitkMxNCellOverlay*>(QString(), Qt::FindDirectChildrenOnly))
    {
      overlay->update();
    }
  }
}

std::vector<QmitkMxNMultiWidget::SyncGroupInfo> QmitkMxNMultiWidget::GetSyncGroupInfos() const
{
  // Registered selection groups appear even while empty (a group freshly
  // created with the layout editor's "+ Group" button must be assignable);
  // link groups exist exactly as long as a live cell links them.
  std::set<std::string> selectionGroupIds;
  for (const auto& [index, name] : m_GroupNameByIndex)
  {
    selectionGroupIds.insert(name);
  }

  const auto descriptors = this->ListWindowDescriptors();

  std::vector<SyncGroupInfo> infos;
  for (const auto& id : m_GroupHueOrder)
  {
    SyncGroupInfo info;
    info.id = id;
    info.displayName = this->GetSyncGroupDisplayName(id);
    info.color = this->GetSyncGroupColor(id);
    info.hasExplicitColor = m_GroupColors.find(id) != m_GroupColors.end();

    for (const auto& descriptor : descriptors)
    {
      if (descriptor.selectionGroup.toStdString() == id)
      {
        info.selectionMembers.push_back(descriptor.id);
      }
      for (const auto dimension : QmitkMxNAllSyncDimensions)
      {
        const auto link = this->GetSyncLink(descriptor.id, dimension);
        if (link.has_value() && link->group == id)
        {
          info.members[dimension].push_back(descriptor.id);
        }
      }
    }

    if (info.selectionMembers.empty() && info.members.empty()
        && selectionGroupIds.find(id) == selectionGroupIds.end())
    {
      continue;
    }
    infos.push_back(std::move(info));
  }

  return infos;
}

std::string QmitkMxNMultiWidget::GetSyncGroupDisplayName(const std::string& id) const
{
  if (QmitkMxNGlobalGroupId == id)
  {
    return GLOBAL_GROUP_DISPLAY_NAME;
  }
  const auto it = m_GroupDisplayNames.find(id);
  return (it != m_GroupDisplayNames.end() && !it->second.empty()) ? it->second : id;
}

QString QmitkMxNMultiWidget::GetSyncGroupDisplayName(GroupSyncIndexType index) const
{
  const auto it = m_GroupNameByIndex.find(index);
  if (it == m_GroupNameByIndex.end())
  {
    mitkThrow() << "GetSyncGroupDisplayName: no group with engine index " << index << ".";
  }
  return QString::fromStdString(this->GetSyncGroupDisplayName(it->second));
}

bool QmitkMxNMultiWidget::NamesReservedGroup(const std::string& text)
{
  // The display name differs from the id only in case, and a typed display
  // name is trimmed.
  return 0 == QString::fromStdString(text).trimmed().compare(QLatin1String(QmitkMxNGlobalGroupId),
                                                             Qt::CaseInsensitive);
}

std::string QmitkMxNMultiWidget::GetSyncGroupName(GroupSyncIndexType index) const
{
  const auto it = m_GroupNameByIndex.find(index);
  if (it == m_GroupNameByIndex.end())
  {
    mitkThrow() << "GetSyncGroupName: no group with engine index " << index << ".";
  }
  return it->second;
}

std::string QmitkMxNMultiWidget::GetDefaultSyncGroupName() const
{
  return this->GetSyncGroupName(1);
}

void QmitkMxNMultiWidget::SetSyncGroupDisplayName(const std::string& id, const std::string& displayName)
{
  if (NamesReservedGroup(id))
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "SetSyncGroupDisplayName: group id '" << id << "' is reserved; the group '" << QmitkMxNGlobalGroupId
      << "' cannot be renamed.";
  }
  if (!this->SyncGroupExists(id))
  {
    mitkThrow() << "SetSyncGroupDisplayName: unknown group '" << id << "'.";
  }
  if (NamesReservedGroup(displayName))
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "SetSyncGroupDisplayName: the display name '" << displayName << "' is reserved for the group '"
      << QmitkMxNGlobalGroupId << "'.";
  }

  if (displayName.empty())
  {
    m_GroupDisplayNames.erase(id);
  }
  else
  {
    m_GroupDisplayNames[id] = displayName;
  }

  // Selection groups surface the label in every cell's group selector.
  for (const auto& [index, name] : m_GroupNameByIndex)
  {
    if (name == id)
    {
      emit SyncGroupLabelChanged(index, QString::fromStdString(this->GetSyncGroupDisplayName(id)));
    }
  }
  emit SyncLinksChanged();
}

void QmitkMxNMultiWidget::SetSyncGroupColor(const std::string& id, const QColor& color)
{
  if (NamesReservedGroup(id))
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "SetSyncGroupColor: group id '" << id << "' is reserved; the group '" << QmitkMxNGlobalGroupId
      << "' cannot be recolored.";
  }
  if (!this->SyncGroupExists(id))
  {
    mitkThrow() << "SetSyncGroupColor: unknown group '" << id << "'.";
  }
  if (!color.isValid())
  {
    mitkThrow() << "SetSyncGroupColor: invalid color for group '" << id << "'.";
  }
  // The live icon color as well: a custom style sheet can give one
  // outside the fixed band, and the editor shows the reserved group in it.
  if (IsInReservedColorBand(color) || IsTooCloseTo(color, this->GetSyncGroupColor(QmitkMxNGlobalGroupId)))
  {
    mitkThrowException(QmitkMxNReservedGroupException)
      << "SetSyncGroupColor: color " << color.name(QColor::HexRgb).toStdString()
      << " is reserved; it is too close to the colors of the group '" << QmitkMxNGlobalGroupId << "'.";
  }

  m_GroupColors[id] = color.name(QColor::HexRgb).toStdString();
  emit SyncLinksChanged();
}

void QmitkMxNMultiWidget::RegisterGroupForHue(const std::string& group)
{
  if (QmitkMxNGlobalGroupId == group)
  {
    return;
  }
  if (std::find(m_GroupHueOrder.begin(), m_GroupHueOrder.end(), group) == m_GroupHueOrder.end())
  {
    m_GroupHueOrder.push_back(group);
  }
}

bool QmitkMxNMultiWidget::SyncGroupExists(const std::string& id) const
{
  for (const auto& [index, name] : m_GroupNameByIndex)
  {
    if (name == id)
    {
      return true;
    }
  }
  for (const auto dimension : QmitkMxNAllSyncDimensions)
  {
    const auto linkedGroups = this->GetSyncGroupNames(dimension);
    if (std::find(linkedGroups.begin(), linkedGroups.end(), id) != linkedGroups.end())
    {
      return true;
    }
  }
  return false;
}

//////////////////////////////////////////////////////////////////////////
// SLICE AND CROSSHAIR STATE
//////////////////////////////////////////////////////////////////////////

namespace
{
  bool IsGlobalGroup(const std::optional<std::string>& group)
  {
    return group.has_value() && QmitkMxNGlobalGroupId == *group;
  }

  mitk::GlobalPosition* TheGlobalPosition()
  {
    return mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  }

  /** The geometry 'controller' slices at the selected time point; null without one. */
  mitk::BaseGeometry::ConstPointer InputGeometryAtSelectedTime(const mitk::SliceNavigationController* controller)
  {
    const auto* timeGeometry = controller->GetInputWorldTimeGeometry();
    if (nullptr == timeGeometry || 0 == timeGeometry->CountTimeSteps())
    {
      return nullptr;
    }
    const auto timePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
    return timeGeometry->GetGeometryForTimeStep(timeGeometry->TimePointToClampedTimeStep(timePoint)).GetPointer();
  }

  /** Whether a member's slices move along with a slice step of the sender: those across the
   *  sender's normal do not. */
  bool MovesWith(const mitk::MxNSliceAxis& member, const mitk::MxNSliceAxis& sender)
  {
    return std::abs(member.GetNormal() * sender.GetNormal()) > 1e-6;
  }
}

std::optional<std::string> QmitkMxNMultiWidget::NavigationGroupOf(const QString& windowId,
                                                                  QmitkMxNSyncDimension dimension) const
{
  const auto link = this->GetSyncLink(windowId, dimension);
  return link.has_value() ? std::optional<std::string>(link->group) : std::nullopt;
}

int QmitkMxNMultiWidget::SliceOffsetOf(const QString& windowId) const
{
  const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Slice);
  return link.has_value() && std::holds_alternative<int>(link->offset) ? std::get<int>(link->offset) : 0;
}

std::optional<mitk::MxNSliceAxis> QmitkMxNMultiWidget::SliceAxisOf(const QString& windowId) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  auto* renderer = nullptr != widget ? RendererOf(widget.get()) : nullptr;
  if (nullptr == renderer || !IsAxisApplicableTo(renderer, QmitkMxNSyncAxis::Slice))
  {
    return std::nullopt;
  }
  return mitk::MxNSliceAxis::Of(renderer);
}

std::optional<mitk::Point3D> QmitkMxNMultiWidget::CutPointShownBy(const QString& windowId) const
{
  const auto axis = this->SliceAxisOf(windowId);
  if (!axis.has_value())
  {
    return std::nullopt;
  }
  auto* controller = this->GetRenderWindowWidget(windowId)->GetSliceNavigationController();
  const auto* plane = controller->GetCurrentPlaneGeometry();
  if (nullptr == plane)
  {
    return std::nullopt;
  }
  // The plane's bounding box is one slice thick, so its center lies half a slice off the plane.
  return axis->CutPointForSlice(plane->ProjectPointOntoPlane(plane->GetCenter()), controller->GetStepper()->GetPos(),
                                this->SliceOffsetOf(windowId));
}

std::optional<mitk::Point3D> QmitkMxNMultiWidget::CutPointOf(const QString& windowId) const
{
  const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
  if (IsGlobalGroup(group))
  {
    return TheGlobalPosition()->GetCutPoint();
  }
  if (!group.has_value())
  {
    const auto stored = m_CellCutPoints.find(windowId);
    return stored != m_CellCutPoints.end() ? std::optional<mitk::Point3D>(stored->second)
                                           : this->CutPointShownBy(windowId);
  }

  const auto stored = m_GroupCutPoints.find(*group);
  if (stored != m_GroupCutPoints.end())
  {
    return stored->second;
  }
  for (const auto& descriptor : this->ListWindowDescriptors())
  {
    if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Slice) == group)
    {
      if (const auto seeded = this->CutPointShownBy(descriptor.id); seeded.has_value())
      {
        return seeded;
      }
    }
  }
  return std::nullopt;
}

mitk::Point3D QmitkMxNMultiWidget::CursorOf(const QString& windowId) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    mitkThrow() << "Unknown render window '" << windowId.toStdString() << "'.";
  }

  const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Crosshair);
  if (IsGlobalGroup(group))
  {
    return TheGlobalPosition()->GetCursor();
  }

  // A group nobody has given a cursor yet starts where its first member's slices cut.
  std::vector<QString> members;
  if (group.has_value())
  {
    if (const auto stored = m_GroupCursors.find(*group); stored != m_GroupCursors.end())
    {
      return stored->second;
    }
    for (const auto& descriptor : this->ListWindowDescriptors())
    {
      if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Crosshair) == group)
      {
        members.push_back(descriptor.id);
      }
    }
  }
  else
  {
    if (const auto stored = m_CellCursors.find(windowId); stored != m_CellCursors.end())
    {
      return stored->second;
    }
    members.push_back(windowId);
  }
  for (const auto& memberId : members)
  {
    if (const auto cutPoint = this->CutPointOf(memberId); cutPoint.has_value())
    {
      return *cutPoint;
    }
  }
  return widget->GetCrosshairPosition();
}

void QmitkMxNMultiWidget::EnsureNavigationValues()
{
  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    const auto sliceGroup = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
    const bool hasCutPoint = IsGlobalGroup(sliceGroup)
                             || (sliceGroup.has_value() ? 0 < m_GroupCutPoints.count(*sliceGroup)
                                                        : 0 < m_CellCutPoints.count(windowId));
    if (!hasCutPoint)
    {
      if (const auto cutPoint = this->CutPointOf(windowId); cutPoint.has_value())
      {
        (sliceGroup.has_value() ? m_GroupCutPoints[*sliceGroup] : m_CellCutPoints[windowId]) = *cutPoint;
      }
    }

    const auto crosshairGroup = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Crosshair);
    const bool hasCursor = IsGlobalGroup(crosshairGroup)
                           || (crosshairGroup.has_value() ? 0 < m_GroupCursors.count(*crosshairGroup)
                                                          : 0 < m_CellCursors.count(windowId));
    // A cursor only from a cut point: before any member shows slices, nobody has chosen one.
    if (!hasCursor && this->CutPointOf(windowId).has_value())
    {
      (crosshairGroup.has_value() ? m_GroupCursors[*crosshairGroup] : m_CellCursors[windowId]) =
        this->CursorOf(windowId);
    }
  }
}

void QmitkMxNMultiWidget::WriteNavigationValues(const QString& windowId,
                                                const std::optional<mitk::Point3D>& cutPoint,
                                                const std::optional<mitk::Point3D>& cursor)
{
  NavigationWrite write(this);

  std::optional<mitk::Point3D> globalCutPoint;
  std::optional<mitk::Point3D> globalCursor;
  if (cutPoint.has_value())
  {
    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
    if (IsGlobalGroup(group))
    {
      globalCutPoint = cutPoint;
    }
    else
    {
      (group.has_value() ? m_GroupCutPoints[*group] : m_CellCutPoints[windowId]) = *cutPoint;
    }
  }
  if (cursor.has_value())
  {
    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Crosshair);
    if (IsGlobalGroup(group))
    {
      globalCursor = cursor;
    }
    else
    {
      (group.has_value() ? m_GroupCursors[*group] : m_CellCursors[windowId]) = *cursor;
    }
  }

  // One write, so that every editor and reader follows a gesture once.
  if (globalCutPoint.has_value() || globalCursor.has_value())
  {
    auto* globalPosition = TheGlobalPosition();
    globalPosition->Set(globalCutPoint.value_or(globalPosition->GetCutPoint()),
                        globalCursor.value_or(globalPosition->GetCursor()));
  }

  this->ProjectNavigation();
}

void QmitkMxNMultiWidget::ProjectNavigation()
{
  NavigationWrite write(this);
  this->EnsureNavigationValues();

  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    const auto cursor = this->CursorOf(windowId);
    if (cell->GetCrosshairPosition() != cursor)
    {
      cell->SetCrosshairPosition(cursor);
    }

    const auto projection = this->GetSliceProjection(windowId);
    if (!projection.has_value())
    {
      continue;
    }
    auto* stepper = cell->GetSliceNavigationController()->GetStepper();
    if (stepper->GetPos() != projection->stepperPosition)
    {
      stepper->SetPos(projection->stepperPosition);
    }
  }
  emit GroupValuesProjected();
}

std::vector<QString> QmitkMxNMultiWidget::SliceGroupMembers(const QString& windowId) const
{
  std::vector<QString> members;
  const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
  if (!group.has_value())
  {
    if (this->SliceAxisOf(windowId).has_value())
    {
      members.push_back(windowId);
    }
    return members;
  }
  for (const auto& descriptor : this->ListWindowDescriptors())
  {
    if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Slice) == group
        && this->SliceAxisOf(descriptor.id).has_value())
    {
      members.push_back(descriptor.id);
    }
  }
  return members;
}

void QmitkMxNMultiWidget::TakeTurnedValues(const std::vector<QString>& windowIds)
{
  struct Turn
  {
    QString windowId;
    mitk::Point3D oldCutPoint;
    mitk::Point3D newCutPoint;
  };

  std::vector<Turn> turns;
  for (const auto& windowId : windowIds)
  {
    const auto widget = this->GetRenderWindowWidget(windowId);
    const auto axis = this->SliceAxisOf(windowId);
    const auto cutPoint = this->CutPointOf(windowId);
    if (nullptr == widget || widget->GetSliceNavigationController()->GetSliceLocked() || !axis.has_value()
        || !cutPoint.has_value())
    {
      continue;
    }

    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
    auto turn = std::find_if(turns.begin(), turns.end(), [this, &group](const Turn& candidate)
    {
      return group.has_value() && this->NavigationGroupOf(candidate.windowId, QmitkMxNSyncDimension::Slice) == group;
    });
    if (turns.end() == turn)
    {
      turn = turns.insert(turns.end(), Turn{ windowId, *cutPoint, *cutPoint });
    }

    const auto offset = this->SliceOffsetOf(windowId);
    const auto shown = widget->GetSliceNavigationController()->GetStepper()->GetPos();
    if (axis->Project(turn->newCutPoint, offset).stepperPosition != shown)
    {
      turn->newCutPoint = axis->CutPointForSlice(turn->newCutPoint, shown, offset);
    }
  }

  for (const auto& turn : turns)
  {
    if (turn.newCutPoint == turn.oldCutPoint)
    {
      continue;
    }
    std::vector<const mitk::PlaneGeometry*> planes;
    for (const auto& memberId : this->SliceGroupMembers(turn.windowId))
    {
      auto* controller = this->GetRenderWindowWidget(memberId)->GetSliceNavigationController();
      if (const auto* plane = controller->GetCurrentPlaneGeometry(); !controller->GetSliceLocked() && nullptr != plane)
      {
        planes.push_back(plane);
      }
    }
    this->WriteNavigationValues(turn.windowId, turn.newCutPoint,
                                mitk::SliceNavigationHelper::CursorAfterTurn(this->CursorOf(turn.windowId),
                                                                             turn.oldCutPoint, turn.newCutPoint, planes));
  }
}

void QmitkMxNMultiWidget::MoveSliceGroup(const QString& windowId, long fromPosition, long toPosition)
{
  const auto axis = this->SliceAxisOf(windowId);
  const auto oldCutPoint = this->CutPointOf(windowId);
  if (!axis.has_value() || !oldCutPoint.has_value())
  {
    mitkThrow() << "MoveSliceGroup: render window '" << windowId.toStdString() << "' shows no slices.";
  }
  const auto offset = this->SliceOffsetOf(windowId);
  const auto newCutPoint = axis->CutPointForSlice(*oldCutPoint, toPosition, offset);
  const auto cursor = this->CursorOf(windowId);

  // The slices the group's members showed for the old cut point; the cursor follows the step if
  // it lay in one of them. A slice-locked member shows none of them.
  std::vector<const mitk::PlaneGeometry*> planesBefore;
  bool onAMovingSlice = false;
  for (const auto& memberId : this->SliceGroupMembers(windowId))
  {
    auto* controller = this->GetRenderWindowWidget(memberId)->GetSliceNavigationController();
    const auto memberAxis = this->SliceAxisOf(memberId);
    const auto* slicedGeometry = dynamic_cast<const mitk::SlicedGeometry3D*>(controller->GetCurrentGeometry3D());
    if (controller->GetSliceLocked() || !memberAxis.has_value() || nullptr == slicedGeometry)
    {
      continue;
    }
    const auto projection = memberAxis->Project(*oldCutPoint, this->SliceOffsetOf(memberId));
    const auto* plane = slicedGeometry->GetPlaneGeometry(static_cast<int>(projection.stepperPosition));
    if (nullptr == plane)
    {
      continue;
    }
    planesBefore.push_back(plane);
    onAMovingSlice =
      onAMovingSlice || (MovesWith(*memberAxis, *axis) && mitk::SliceNavigationHelper::IsInSlice(plane, cursor));
  }

  // A cursor on a slice that moves with the step moves by the slice step, so it stays on that
  // slice even when the cut point lies off it or outside the stack; one only in a slice across
  // the step moves with the cut point.
  const auto measuredFrom = onAMovingSlice ? axis->CutPointForSlice(*oldCutPoint, fromPosition, offset) : *oldCutPoint;
  this->WriteNavigationValues(windowId, newCutPoint,
                              mitk::SliceNavigationHelper::DragCursor(cursor, measuredFrom, newCutPoint, planesBefore));
}

void QmitkMxNMultiWidget::TakeFittedValues(const std::vector<QString>& windowIds)
{
  std::map<std::string, std::vector<QString>> namedGroups;
  std::vector<QString> globalMembers;
  std::vector<QString> alone;
  for (const auto& windowId : windowIds)
  {
    if (!this->SliceAxisOf(windowId).has_value())
    {
      continue;
    }
    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
    if (IsGlobalGroup(group))
    {
      globalMembers.push_back(windowId);
    }
    else if (group.has_value())
    {
      namedGroups[*group].push_back(windowId);
    }
    else
    {
      alone.push_back(windowId);
    }
  }

  // The point the fitted cells show: the geometry's center, moved onto the middle slice of every
  // member of the group that slices the fitted geometry, the fitted cells and those fitted to it
  // before. So the value does not depend on how the fits were split into calls (a dynamic layout
  // fits one window per call). With an even slice count the center lies between two slices; on
  // the slice it selects exactly the centered one. Taken from the slice axes, not from the
  // steppers: a global fit moves the global position before this runs, and showing it again puts
  // the members of other groups back on their old slices. Offsets are not taken out: the group is
  // centered, its members keep their offsets.
  const auto fittedCentre = [this](const std::vector<QString>& fittedCells) -> std::optional<mitk::Point3D>
  {
    const auto* fittedController = this->GetRenderWindowWidget(fittedCells.front())->GetSliceNavigationController();
    const auto geometry = InputGeometryAtSelectedTime(fittedController);
    const auto* fittedTimeGeometry = fittedController->GetInputWorldTimeGeometry();
    if (geometry.IsNull() || nullptr == fittedTimeGeometry)
    {
      return std::nullopt;
    }
    auto centre = geometry->GetCenter();
    for (const auto& memberId : this->SliceGroupMembers(fittedCells.front()))
    {
      if (std::find(fittedCells.begin(), fittedCells.end(), memberId) == fittedCells.end())
      {
        const auto* memberTimeGeometry =
          this->GetRenderWindowWidget(memberId)->GetSliceNavigationController()->GetInputWorldTimeGeometry();
        if (nullptr == memberTimeGeometry || !mitk::Equal(*memberTimeGeometry, *fittedTimeGeometry, mitk::eps, false))
        {
          continue;
        }
      }
      if (const auto axis = this->SliceAxisOf(memberId); axis.has_value())
      {
        centre = axis->CutPointForSlice(centre, axis->GetSteps() / 2, 0);
      }
    }
    return centre;
  };

  for (const auto& [group, members] : namedGroups)
  {
    if (const auto centre = fittedCentre(members); centre.has_value())
    {
      m_GroupCutPoints[group] = *centre;
    }
  }
  for (const auto& windowId : alone)
  {
    if (const auto centre = fittedCentre({ windowId }); centre.has_value())
    {
      m_CellCutPoints[windowId] = *centre;
    }
  }

  // Core moves the global cut point on a fit of all 2D windows, and starts a position nobody has
  // set yet on any first fit, with the cursor on it, when the view geometry change ends; writing it
  // here too, with other rounding, would notify twice. A fit of single windows that leaves them
  // off it is a gesture in the global group.
  auto* globalPosition = TheGlobalPosition();
  if (globalMembers.empty() || !globalPosition->IsSet())
  {
    return;
  }
  const bool missed = std::any_of(globalMembers.begin(), globalMembers.end(), [this, globalPosition](const QString& id)
  {
    const auto axis = this->SliceAxisOf(id);
    return axis->Project(globalPosition->GetCutPoint(), 0).stepperPosition != axis->GetSteps() / 2;
  });
  if (missed)
  {
    if (const auto centre = fittedCentre(globalMembers); centre.has_value())
    {
      globalPosition->Set(*centre, globalPosition->GetCursor());
    }
  }
}

QmitkMxNMultiWidget::ShownNavigationValues QmitkMxNMultiWidget::NavigationValuesShownBy(const QString& windowId) const
{
  ShownNavigationValues shown;
  shown.cutPoint = this->CutPointOf(windowId);
  shown.cursor = this->CursorOf(windowId);
  if (const auto halfHeight = this->HalfHeightOf(windowId); halfHeight.has_value())
  {
    shown.halfHeight = *halfHeight / this->ZoomFactorOf(windowId);
  }
  if (const auto pan = this->PanValueOf(windowId); pan.has_value())
  {
    shown.pan = PanValue{ pan->position + this->PanOffsetOf(windowId), pan->plane };
  }
  return shown;
}

void QmitkMxNMultiWidget::UpdateNavigationValuesForLink(const QString& windowId,
                                                        QmitkMxNSyncDimension dimension,
                                                        const std::optional<std::string>& previousGroup,
                                                        const ShownNavigationValues& previous)
{
  const auto group = this->NavigationGroupOf(windowId, dimension);
  // Only the offset changed: the cell shows the group's value with its new offset.
  if (group == previousGroup)
  {
    return;
  }

  // As in EnsureNavigationValues: whether anybody chose the cursor the cell showed.
  const bool hadCursor = IsGlobalGroup(previousGroup)
                         || (previousGroup.has_value() ? 0 < m_GroupCursors.count(*previousGroup)
                                                       : 0 < m_CellCursors.count(windowId));

  // A cell has a value of its own only while it is unlinked; one it kept from before would come
  // back stale when it leaves again.
  if (group.has_value())
  {
    switch (dimension)
    {
      case QmitkMxNSyncDimension::Slice: m_CellCutPoints.erase(windowId); break;
      case QmitkMxNSyncDimension::Crosshair: m_CellCursors.erase(windowId); break;
      case QmitkMxNSyncDimension::Zoom: m_CellHalfHeights.erase(windowId); break;
      case QmitkMxNSyncDimension::Pan: m_CellCameraPositions.erase(windowId); break;
      default: break;
    }
  }

  // Zoom and pan: a cell that leaves keeps what it shows; a group it creates starts from what
  // it shows, with its offset taken out; a group with a value keeps it.
  if (QmitkMxNSyncDimension::Zoom == dimension || QmitkMxNSyncDimension::Pan == dimension)
  {
    if (!this->ConvergesOn(windowId, dimension) || !this->HasRealizedCamera(windowId))
    {
      // A cell whose camera cannot be read (a 3D cell on pan, an unrealized camera) keeps what
      // it would show: its group's value with its offset.
      if (!group.has_value())
      {
        if (QmitkMxNSyncDimension::Zoom == dimension && previous.halfHeight.has_value())
        {
          m_CellHalfHeights[windowId] = *previous.halfHeight;
        }
        else if (QmitkMxNSyncDimension::Pan == dimension && previous.pan.has_value())
        {
          m_CellCameraPositions[windowId] = *previous.pan;
        }
      }
      return;
    }
    if (QmitkMxNSyncDimension::Zoom == dimension)
    {
      const double shown = this->ShownHalfHeight(windowId);
      if (!group.has_value())
      {
        m_CellHalfHeights[windowId] = shown;
      }
      else if (0 == m_GroupHalfHeights.count(*group))
      {
        m_GroupHalfHeights[*group] = shown * this->ZoomFactorOf(windowId);
      }
    }
    else
    {
      const auto shown = this->ShownCameraPosition(windowId);
      if (!group.has_value())
      {
        m_CellCameraPositions[windowId] = PanValue{ shown, this->PanPlaneOf(windowId) };
      }
      else if (0 == m_GroupCameraPositions.count(*group))
      {
        m_GroupCameraPositions[*group] = PanValue{ shown - this->PanOffsetOf(windowId), this->PanPlaneOf(windowId) };
      }
    }
    return;
  }

  if (QmitkMxNSyncDimension::Crosshair == dimension)
  {
    // A cursor nobody chose gives a group none; the group starts at its cut point once it has one.
    if (!hadCursor)
    {
      return;
    }
    if (!group.has_value())
    {
      m_CellCursors[windowId] = previous.cursor;
    }
    else if (!IsGlobalGroup(group) && 0 == m_GroupCursors.count(*group))
    {
      m_GroupCursors[*group] = previous.cursor;
    }
    return;
  }

  // What the cell showed: its current slice, the other components from its previous cut point.
  const auto axis = this->SliceAxisOf(windowId);
  std::optional<mitk::Point3D> shown = previous.cutPoint;
  if (axis.has_value() && previous.cutPoint.has_value())
  {
    shown = axis->CutPointForSlice(
      *previous.cutPoint, this->GetRenderWindowWidget(windowId)->GetSliceNavigationController()->GetStepper()->GetPos(), 0);
  }

  // A cell that leaves keeps what it showed.
  if (!group.has_value())
  {
    if (shown.has_value())
    {
      m_CellCutPoints[windowId] = *shown;
    }
    return;
  }
  // Joining the global group never moves the application's position; the cell shows it. A cell
  // that shows no slices gives a group no cut point; the first member that shows slices does.
  if (IsGlobalGroup(group) || !shown.has_value() || !axis.has_value())
  {
    return;
  }

  const auto joiner = axis->CutPointShowing(*shown, this->SliceOffsetOf(windowId));
  const auto stored = m_GroupCutPoints.find(*group);
  if (stored == m_GroupCutPoints.end())
  {
    m_GroupCutPoints[*group] = joiner;
    return;
  }

  // Along the directions no other member's normal constrains, the group takes the joiner's
  // position, so the joiner does not jump there (an all-axial group says nothing about x and y).
  std::vector<mitk::Vector3D> constrained;
  for (const auto& memberId : this->SliceGroupMembers(windowId))
  {
    if (memberId == windowId)
    {
      continue;
    }
    auto direction = this->SliceAxisOf(memberId)->GetNormal();
    for (const auto& basis : constrained)
    {
      direction -= basis * (direction * basis);
    }
    if (direction.GetNorm() > 1e-6)
    {
      direction.Normalize();
      constrained.push_back(direction);
    }
  }
  auto free = axis->GetNormal();
  for (const auto& basis : constrained)
  {
    free -= basis * (free * basis);
  }
  if (free.GetNorm() > 1e-6)
  {
    free.Normalize();
    stored->second += free * ((joiner - stored->second) * free);
  }
}

void QmitkMxNMultiWidget::PruneNavigationValues()
{
  const auto sliceGroups = this->GetSyncGroupNames(QmitkMxNSyncDimension::Slice);
  const auto crosshairGroups = this->GetSyncGroupNames(QmitkMxNSyncDimension::Crosshair);
  std::erase_if(m_GroupCutPoints, [&sliceGroups](const auto& entry)
  {
    return sliceGroups.end() == std::find(sliceGroups.begin(), sliceGroups.end(), entry.first);
  });
  std::erase_if(m_GroupCursors, [&crosshairGroups](const auto& entry)
  {
    return crosshairGroups.end() == std::find(crosshairGroups.begin(), crosshairGroups.end(), entry.first);
  });
  const auto zoomGroups = this->GetSyncGroupNames(QmitkMxNSyncDimension::Zoom);
  const auto panGroups = this->GetSyncGroupNames(QmitkMxNSyncDimension::Pan);
  std::erase_if(m_GroupHalfHeights, [&zoomGroups](const auto& entry)
  {
    return zoomGroups.end() == std::find(zoomGroups.begin(), zoomGroups.end(), entry.first);
  });
  std::erase_if(m_GroupCameraPositions, [&panGroups](const auto& entry)
  {
    return panGroups.end() == std::find(panGroups.begin(), panGroups.end(), entry.first);
  });
}

void QmitkMxNMultiWidget::FinishNavigationWrite()
{
  if (std::exchange(m_GlobalPositionChangedDuringWrite, false))
  {
    this->ProjectNavigation();
  }
  for (const auto& windowId : std::exchange(m_SliceChangesDuringWrite, {}))
  {
    this->OnCellSliceChanged(windowId);
  }
}

void QmitkMxNMultiWidget::OnGlobalPositionModified()
{
  if (0 < m_NavigationWriteDepth)
  {
    m_GlobalPositionChangedDuringWrite = true;
    return;
  }
  // Called on behalf of whoever moved the global position, which must not see this editor's errors.
  try
  {
    this->ProjectNavigation();
  }
  catch (const mitk::Exception& e)
  {
    MITK_WARN << "MxN: following the global position failed: " << e.GetDescription();
  }
}

void QmitkMxNMultiWidget::OnViewGeometryChanged(const itk::EventObject& event)
{
  const auto* changedEvent = dynamic_cast<const mitk::ViewGeometryChangedEvent*>(&event);
  if (nullptr == changedEvent)
  {
    return;
  }
  const auto ownInitialized = std::exchange(m_OwnInitializedWindows, {});

  std::vector<QString> fitted;
  std::vector<QString> kept;
  std::vector<QString> turned;
  for (const auto& change : changedEvent->GetChanges())
  {
    if (0 < ownInitialized.count(change.renderWindow))
    {
      continue;
    }
    for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
    {
      if (cell->GetRenderWindow()->GetVtkRenderWindow() == change.renderWindow)
      {
        switch (change.kind)
        {
          case mitk::ViewGeometryChange::Kind::Fitted:
            fitted.push_back(windowId);
            break;
          case mitk::ViewGeometryChange::Kind::Kept:
            kept.push_back(windowId);
            break;
          case mitk::ViewGeometryChange::Kind::Turned:
            turned.push_back(windowId);
            break;
        }
      }
    }
  }
  if (fitted.empty() && kept.empty() && turned.empty())
  {
    return;
  }

  // Called on behalf of whatever changed the views, which must not see this editor's errors.
  try
  {
    NavigationWrite write(this);
    this->TakeTurnedValues(turned);
    this->TakeFittedValues(fitted);
    this->TakeFittedCameraValues(fitted);
    this->MoveCutPointsOntoTheData(kept);
    this->ProjectNavigation();
    this->ProjectCameras();
  }
  catch (const mitk::Exception& e)
  {
    MITK_WARN << "MxN: showing the slice positions after a view initialization failed: " << e.GetDescription();
  }
}

void QmitkMxNMultiWidget::MoveCutPointsOntoTheData(const std::vector<QString>& windowIds)
{
  // A cut point none of the group's new geometries contains (the data under it was removed, say)
  // moves the coordinates that lie outside to the middle, so the views stay on the data, and the
  // members' cameras are fitted, since their view might show nothing of it.
  const auto moveOntoTheData = [this](mitk::Point3D& cutPoint, const std::vector<QString>& candidates)
  {
    std::vector<mitk::BaseGeometry::ConstPointer> geometries;
    std::vector<QString> members;
    for (const auto& memberId : candidates)
    {
      if (auto geometry = InputGeometryAtSelectedTime(this->GetRenderWindowWidget(memberId)->GetSliceNavigationController());
          geometry.IsNotNull())
      {
        geometries.push_back(geometry);
        members.push_back(memberId);
      }
    }
    if (geometries.empty() || std::any_of(geometries.begin(), geometries.end(), [&cutPoint](const auto& geometry)
                                          { return geometry->IsInside(cutPoint); }))
    {
      return;
    }
    cutPoint = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometries.front(), cutPoint);
    for (const auto& memberId : members)
    {
      RendererOf(this->GetRenderWindowWidget(memberId).get())->GetCameraController()->Fit();
    }
    this->TakeFittedCameraValues(members);
  };

  std::set<std::string> groups;
  for (const auto& windowId : windowIds)
  {
    if (!this->SliceAxisOf(windowId).has_value())
    {
      continue;
    }
    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Slice);
    if (!group.has_value())
    {
      if (const auto stored = m_CellCutPoints.find(windowId); stored != m_CellCutPoints.end())
      {
        moveOntoTheData(stored->second, { windowId });
      }
    }
    else if (!IsGlobalGroup(group))
    {
      groups.insert(*group);
    }
  }
  for (const auto& group : groups)
  {
    const auto stored = m_GroupCutPoints.find(group);
    if (stored == m_GroupCutPoints.end())
    {
      continue;
    }
    std::vector<QString> members;
    for (const auto& descriptor : this->ListWindowDescriptors())
    {
      if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Slice) == group
          && this->SliceAxisOf(descriptor.id).has_value())
      {
        members.push_back(descriptor.id);
      }
    }
    moveOntoTheData(stored->second, members);
  }
}

void QmitkMxNMultiWidget::OnCellSliceChanged(const QString& windowId)
{
  if (0 < m_NavigationWriteDepth)
  {
    m_SliceChangesDuringWrite.insert(windowId);
    return;
  }
  // Initializations and rotations write steppers too; they are taken once the change ends (see
  // OnViewGeometryChanged).
  if (mitk::RenderingManager::GetInstance()->IsChangingViewGeometry())
  {
    return;
  }
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget || widget->GetSliceNavigationController()->GetSliceLocked())
  {
    return;
  }
  const auto axis = this->SliceAxisOf(windowId);
  const auto cutPoint = this->CutPointOf(windowId);
  if (!axis.has_value() || !cutPoint.has_value())
  {
    return;
  }

  // A cell that shows its projection echoes a write or a stepper range change; a parked cell
  // stays parked under such echoes.
  const auto shown = widget->GetSliceNavigationController()->GetStepper()->GetPos();
  const auto projected = axis->Project(*cutPoint, this->SliceOffsetOf(windowId)).stepperPosition;
  if (projected == shown)
  {
    return;
  }

  // Called from the slice navigation controller on behalf of whoever moved the stepper.
  try
  {
    this->MoveSliceGroup(windowId, projected, shown);
  }
  catch (const mitk::Exception& e)
  {
    MITK_WARN << "MxN: following the slice change of '" << windowId.toStdString() << "' failed: "
              << e.GetDescription();
  }
}

void QmitkMxNMultiWidget::OnScrollGesture(const itk::EventObject& event)
{
  const auto* scrollEvent = dynamic_cast<const mitk::DisplayScrollEvent*>(&event);
  auto* sender = nullptr != scrollEvent ? scrollEvent->GetSender() : nullptr;
  if (nullptr == sender || mitk::BaseRenderer::Standard2D != sender->GetMapperID())
  {
    return;
  }
  // Every editor's handler observes every interaction event application-wide.
  const auto senderId = QString::fromUtf8(sender->GetName());
  if (!senderId.startsWith(this->GetMultiWidgetName() + NAMESPACE_DELIMITER)
      || nullptr == this->GetRenderWindowWidget(senderId))
  {
    return;
  }
  auto* controller = sender->GetSliceNavigationController();
  if (nullptr == controller || controller->GetSliceLocked() || nullptr == controller->GetStepper())
  {
    return;
  }

  // A scroll on a single-slice window steps the application's global time instead.
  if (controller->GetStepper()->GetSteps() <= 1)
  {
    auto* timeStepper = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetStepper();
    timeStepper->SetAutoRepeat(scrollEvent->GetAutoRepeat());
    timeStepper->MoveSlice(scrollEvent->GetSliceDelta());
    return;
  }

  const auto axis = this->SliceAxisOf(senderId);
  const auto cutPoint = this->CutPointOf(senderId);
  if (!axis.has_value() || !cutPoint.has_value())
  {
    return;
  }
  const auto offset = this->SliceOffsetOf(senderId);

  // The group moves while any member whose slices move along with the sender's can show the cut
  // point; members across the sender's normal do not move, and a slice-locked member keeps its
  // slice. Only this editor knows the members, which is why it owns the scroll: the stop and the
  // PACS wrap come from the union of their stacks, once per group, instead of each member
  // wrapping at its own end.
  std::vector<std::pair<mitk::MxNSliceAxis, int>> moving;
  for (const auto& memberId : this->SliceGroupMembers(senderId))
  {
    const auto memberAxis = this->SliceAxisOf(memberId);
    if (MovesWith(*memberAxis, *axis)
        && !this->GetRenderWindowWidget(memberId)->GetSliceNavigationController()->GetSliceLocked())
    {
      moving.emplace_back(*memberAxis, this->SliceOffsetOf(memberId));
    }
  }
  const auto anyShows = [&](long stepperPosition)
  {
    const auto candidate = axis->CutPointForSlice(*cutPoint, stepperPosition, offset);
    return std::any_of(moving.begin(), moving.end(), [&candidate](const auto& member)
                       { return !member.first.Project(candidate, member.second).parked; });
  };

  // A cut point no member shows (one set outside this editor's stacks) is stepped from the
  // sender's edge slice, as Core's stepper does: a step back shows a slice at once, a step away
  // stops, and the cut point cannot run away unseen.
  const auto projection = axis->Project(*cutPoint, offset);
  const long current = anyShows(projection.unclampedPosition) ? projection.unclampedPosition
                                                              : static_cast<long>(projection.stepperPosition);
  long next = current + scrollEvent->GetSliceDelta();
  if (!anyShows(next) && anyShows(current))
  {
    if (!scrollEvent->GetAutoRepeat())
    {
      return;
    }
    const long back = next > current ? -1 : 1;
    std::size_t unionSize = 0;
    for (const auto& member : moving)
    {
      unionSize += member.first.GetSteps() + static_cast<std::size_t>(std::abs(member.second));
    }
    next = current;
    for (std::size_t step = 0; step < unionSize && anyShows(next + back); ++step)
    {
      next += back;
    }
  }

  this->MoveSliceGroup(senderId, current, next);
}

void QmitkMxNMultiWidget::OnClickGesture(const itk::EventObject& event)
{
  const auto* crosshairEvent = dynamic_cast<const mitk::DisplaySetCrosshairEvent*>(&event);
  auto* sender = nullptr != crosshairEvent ? crosshairEvent->GetSender() : nullptr;
  if (nullptr == sender)
  {
    return;
  }
  const auto senderId = QString::fromUtf8(sender->GetName());
  if (!senderId.startsWith(this->GetMultiWidgetName() + NAMESPACE_DELIMITER)
      || nullptr == this->GetRenderWindowWidget(senderId))
  {
    return;
  }
  this->ClickAt(senderId, crosshairEvent->GetPosition());
}

void QmitkMxNMultiWidget::ClickAt(const QString& windowId, const mitk::Point3D& point)
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "Unknown render window '" << windowId.toStdString() << "'.";
  }
  // The cell shows the clicked point: its slice group's cut point goes through it, moved back by
  // the cell's offset; other slice groups stay. A cell without slices (3D) sets only the cursor.
  const auto axis = this->SliceAxisOf(windowId);
  const auto cutPoint = axis.has_value()
                          ? std::optional<mitk::Point3D>(axis->CutPointShowing(point, this->SliceOffsetOf(windowId)))
                          : std::nullopt;
  this->WriteNavigationValues(windowId, cutPoint, point);
}

void QmitkMxNMultiWidget::SetShownSlice(const QString& windowId, unsigned int displayedSlice)
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "SetShownSlice: unknown render window '" << windowId.toStdString() << "'.";
  }
  const auto axis = this->SliceAxisOf(windowId);
  const auto cutPoint = this->CutPointOf(windowId);
  if (!axis.has_value() || !cutPoint.has_value())
  {
    mitkThrow() << "SetShownSlice: render window '" << windowId.toStdString() << "' shows no slices.";
  }
  if (displayedSlice >= axis->GetSteps())
  {
    mitkThrow() << "SetShownSlice: slice " << displayedSlice << " lies outside the " << axis->GetSteps()
                << " slices of render window '" << windowId.toStdString() << "'.";
  }
  // A locked cell keeps its slice, and its slice gestures move nothing (as its scroll does not),
  // so it cannot show another one.
  if (this->GetRenderWindowWidget(windowId)->GetSliceNavigationController()->GetSliceLocked())
  {
    mitkThrow() << "SetShownSlice: the slice of render window '" << windowId.toStdString() << "' is locked.";
  }
  const long stepperPosition = axis->IsDisplayInverted() ? static_cast<long>(axis->GetSteps()) - 1 - displayedSlice
                                                         : static_cast<long>(displayedSlice);
  this->MoveSliceGroup(windowId, axis->Project(*cutPoint, this->SliceOffsetOf(windowId)).stepperPosition,
                       stepperPosition);
}

void QmitkMxNMultiWidget::SetCursor(const QString& windowId, const mitk::Point3D& cursor)
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "SetCursor: unknown render window '" << windowId.toStdString() << "'.";
  }
  this->WriteNavigationValues(windowId, std::nullopt, cursor);
}

mitk::Point3D QmitkMxNMultiWidget::GetCutPoint(const QString& windowId) const
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "GetCutPoint: unknown render window '" << windowId.toStdString() << "'.";
  }
  const auto cutPoint = this->CutPointOf(windowId);
  if (!cutPoint.has_value())
  {
    mitkThrow() << "GetCutPoint: no member of the slice group of '" << windowId.toStdString()
                << "' shows slices yet.";
  }
  return *cutPoint;
}

std::optional<mitk::MxNSliceProjection> QmitkMxNMultiWidget::GetSliceProjection(const QString& windowId) const
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "GetSliceProjection: unknown render window '" << windowId.toStdString() << "'.";
  }
  // A slice-locked cell keeps its slice, as it does under every other slice navigation.
  const auto axis = this->SliceAxisOf(windowId);
  const auto cutPoint = this->CutPointOf(windowId);
  if (!axis.has_value() || !cutPoint.has_value()
      || this->GetRenderWindowWidget(windowId)->GetSliceNavigationController()->GetSliceLocked())
  {
    return std::nullopt;
  }
  return axis->Project(*cutPoint, this->SliceOffsetOf(windowId));
}

//////////////////////////////////////////////////////////////////////////
// ZOOM AND PAN STATE
//////////////////////////////////////////////////////////////////////////

double QmitkMxNMultiWidget::ZoomFactorOf(const QString& windowId) const
{
  const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Zoom);
  return link.has_value() && std::holds_alternative<double>(link->offset) ? std::get<double>(link->offset) : 1.0;
}

mitk::Vector2D QmitkMxNMultiWidget::PanOffsetOf(const QString& windowId) const
{
  const auto link = this->GetSyncLink(windowId, QmitkMxNSyncDimension::Pan);
  return link.has_value() && std::holds_alternative<mitk::Vector2D>(link->offset)
           ? std::get<mitk::Vector2D>(link->offset)
           : mitk::Vector2D(0.0);
}

bool QmitkMxNMultiWidget::HasRealizedCamera(const QString& windowId) const
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  const auto* renderer = nullptr != widget ? RendererOf(widget.get()) : nullptr;
  // Unrealized windows (no world geometry yet) carry a default camera that means nothing.
  return nullptr != renderer && nullptr != renderer->GetCurrentWorldGeometry();
}

double QmitkMxNMultiWidget::ShownHalfHeight(const QString& windowId) const
{
  auto* renderer = RendererOf(this->GetRenderWindowWidget(windowId).get());
  auto* camera = renderer->GetVtkRenderer()->GetActiveCamera();
  // A 2D cell's parallel scale is its half-height whatever the camera's projection flag says
  // (Core sets it on the first render only).
  return IsThreeD(renderer) ? QmitkMxN3DCamera::VisibleHalfHeight(camera) : camera->GetParallelScale();
}

mitk::Point2D QmitkMxNMultiWidget::ShownCameraPosition(const QString& windowId) const
{
  return RendererOf(this->GetRenderWindowWidget(windowId).get())->GetCameraController()->GetCameraPositionOnPlane();
}

std::optional<double> QmitkMxNMultiWidget::HalfHeightOf(const QString& windowId) const
{
  const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Zoom);
  std::vector<QString> members;
  if (group.has_value())
  {
    if (const auto stored = m_GroupHalfHeights.find(*group); stored != m_GroupHalfHeights.end())
    {
      return stored->second;
    }
    for (const auto& descriptor : this->ListWindowDescriptors())
    {
      if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Zoom) == group)
      {
        members.push_back(descriptor.id);
      }
    }
  }
  else
  {
    if (const auto stored = m_CellHalfHeights.find(windowId); stored != m_CellHalfHeights.end())
    {
      return stored->second;
    }
    members.push_back(windowId);
  }
  for (const auto& memberId : members)
  {
    if (this->ConvergesOn(memberId, QmitkMxNSyncDimension::Zoom) && this->HasRealizedCamera(memberId))
    {
      const double shown = this->ShownHalfHeight(memberId);
      if (shown > 0.0)
      {
        return shown * this->ZoomFactorOf(memberId);
      }
    }
  }
  return std::nullopt;
}

std::optional<mitk::Point2D> QmitkMxNMultiWidget::CameraPositionOf(const QString& windowId) const
{
  const auto value = this->PanValueOf(windowId);
  return value.has_value() ? std::optional<mitk::Point2D>(value->position) : std::nullopt;
}

mitk::AnatomicalPlane QmitkMxNMultiWidget::PanPlaneOf(const QString& windowId) const
{
  return this->GetRenderWindowWidget(windowId)->GetSliceNavigationController()->GetDefaultViewDirection();
}

std::optional<QmitkMxNMultiWidget::PanValue> QmitkMxNMultiWidget::PanValueOf(const QString& windowId) const
{
  const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Pan);
  std::vector<QString> members;
  if (group.has_value())
  {
    if (const auto stored = m_GroupCameraPositions.find(*group); stored != m_GroupCameraPositions.end())
    {
      return stored->second;
    }
    for (const auto& descriptor : this->ListWindowDescriptors())
    {
      if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Pan) == group)
      {
        members.push_back(descriptor.id);
      }
    }
  }
  else
  {
    if (const auto stored = m_CellCameraPositions.find(windowId); stored != m_CellCameraPositions.end())
    {
      return stored->second;
    }
    members.push_back(windowId);
  }
  // Only 2D members have a camera position on a plane. A group without a value starts from the
  // fitted view, not from what a member shows: that may be a dropped value applied as is.
  for (const auto& memberId : members)
  {
    if (this->ConvergesOn(memberId, QmitkMxNSyncDimension::Pan) && this->HasRealizedCamera(memberId))
    {
      const auto fitted =
        RendererOf(this->GetRenderWindowWidget(memberId).get())->GetCameraController()->ComputeFittedCameraPosition();
      return PanValue{ fitted - this->PanOffsetOf(memberId), this->PanPlaneOf(memberId) };
    }
  }
  return std::nullopt;
}

void QmitkMxNMultiWidget::EnsureCameraValues()
{
  // A group whose 2D members partly show other planes applies its value to them as is (see
  // SyncOffset); a group without a 2D member keeps its value for a member that returns to 2D. A
  // dropped value starts over from the fitted view (PanValueOf).
  const auto showsPlane = [this](std::span<const QString> candidates, mitk::AnatomicalPlane plane)
  {
    bool hasTwoDMember = false;
    for (const auto& candidate : candidates)
    {
      if (this->ConvergesOn(candidate, QmitkMxNSyncDimension::Pan))
      {
        hasTwoDMember = true;
        if (this->PanPlaneOf(candidate) == plane)
        {
          return true;
        }
      }
    }
    return !hasTwoDMember;
  };
  std::erase_if(m_CellCameraPositions, [&showsPlane](const auto& entry)
                { return !showsPlane(std::span(&entry.first, 1), entry.second.plane); });
  std::erase_if(m_GroupCameraPositions, [this, &showsPlane](const auto& entry)
  {
    std::vector<QString> members;
    for (const auto& descriptor : this->ListWindowDescriptors())
    {
      if (this->NavigationGroupOf(descriptor.id, QmitkMxNSyncDimension::Pan) == entry.first)
      {
        members.push_back(descriptor.id);
      }
    }
    return !showsPlane(members, entry.second.plane);
  });

  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    const auto zoomGroup = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Zoom);
    const bool hasHalfHeight = zoomGroup.has_value() ? 0 < m_GroupHalfHeights.count(*zoomGroup)
                                                     : 0 < m_CellHalfHeights.count(windowId);
    if (!hasHalfHeight)
    {
      if (const auto halfHeight = this->HalfHeightOf(windowId); halfHeight.has_value())
      {
        (zoomGroup.has_value() ? m_GroupHalfHeights[*zoomGroup] : m_CellHalfHeights[windowId]) = *halfHeight;
      }
    }

    const auto panGroup = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Pan);
    const bool hasPosition = panGroup.has_value() ? 0 < m_GroupCameraPositions.count(*panGroup)
                                                  : 0 < m_CellCameraPositions.count(windowId);
    if (!hasPosition)
    {
      if (const auto value = this->PanValueOf(windowId); value.has_value())
      {
        (panGroup.has_value() ? m_GroupCameraPositions[*panGroup] : m_CellCameraPositions[windowId]) = *value;
      }
    }
  }
}

void QmitkMxNMultiWidget::StoreCameraValues(const QString& windowId,
                                            const std::optional<double>& halfHeight,
                                            const std::optional<PanValue>& panValue)
{
  if (halfHeight.has_value())
  {
    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Zoom);
    (group.has_value() ? m_GroupHalfHeights[*group] : m_CellHalfHeights[windowId]) = *halfHeight;
  }
  if (panValue.has_value())
  {
    const auto group = this->NavigationGroupOf(windowId, QmitkMxNSyncDimension::Pan);
    (group.has_value() ? m_GroupCameraPositions[*group] : m_CellCameraPositions[windowId]) = *panValue;
  }
}

void QmitkMxNMultiWidget::WriteCameraValues(const QString& windowId,
                                            const std::optional<double>& shownHalfHeight,
                                            const std::optional<mitk::Point2D>& shownPosition)
{
  this->StoreCameraValues(windowId,
                          shownHalfHeight.has_value() && *shownHalfHeight > 0.0
                            ? std::optional<double>(*shownHalfHeight * this->ZoomFactorOf(windowId))
                            : std::nullopt,
                          shownPosition.has_value()
                            ? std::optional<PanValue>(
                                PanValue{ *shownPosition - this->PanOffsetOf(windowId), this->PanPlaneOf(windowId) })
                            : std::nullopt);
  this->ProjectCameras();
}

void QmitkMxNMultiWidget::ProjectCameras()
{
  this->EnsureCameraValues();

  for (const auto& [windowId, cell] : this->GetRenderWindowWidgets())
  {
    if (!this->HasRealizedCamera(windowId))
    {
      continue;
    }
    auto* renderer = RendererOf(cell.get());
    auto* camera = renderer->GetVtkRenderer()->GetActiveCamera();
    const bool threeD = IsThreeD(renderer);
    // Non-positive when the cell has no zoom value to take; the zoom is then left as it is.
    double targetScale = 0.0;
    if (this->ConvergesOn(windowId, QmitkMxNSyncDimension::Zoom))
    {
      if (const auto halfHeight = this->HalfHeightOf(windowId); halfHeight.has_value())
      {
        targetScale = *halfHeight / this->ZoomFactorOf(windowId);
      }
    }
    const auto position = this->ConvergesOn(windowId, QmitkMxNSyncDimension::Pan) ? this->CameraPositionOf(windowId)
                                                                                  : std::nullopt;

    if (threeD)
    {
      const double shown = QmitkMxN3DCamera::VisibleHalfHeight(camera);
      if (shown > 0.0 && targetScale > 0.0 && std::abs(shown - targetScale) > 1e-9 * targetScale)
      {
        QmitkMxN3DCamera::Zoom(renderer->GetVtkRenderer(), shown / targetScale);
        mitk::RenderingManager::GetInstance()->RequestUpdate(cell->GetRenderWindow()->GetVtkRenderWindow());
      }
      continue;
    }

    // Zoom first: the camera position a 2D cell can take is constrained by its zoom. A value
    // the cell cannot show is shown as near as it can; it is set again each time, so the cell
    // shows the value once it can (after a resize, or when the group comes back).
    auto* controller = renderer->GetCameraController();
    const double scaleBefore = camera->GetParallelScale();
    const auto positionBefore = controller->GetCameraPositionOnPlane();
    bool zoomSet = false;
    if (targetScale > 0.0 && std::abs(scaleBefore - targetScale) > 1e-9 * targetScale)
    {
      camera->SetParallelScale(targetScale);
      zoomSet = true;
    }
    if (position.has_value())
    {
      const auto target = *position + this->PanOffsetOf(windowId);
      // Read back through the display, a camera position carries rounding noise far below a voxel.
      if (zoomSet || (target - positionBefore).GetNorm() > 1e-6)
      {
        controller->MoveCameraToPoint(target);
      }
    }
    else if (zoomSet)
    {
      // About the cell's own center, within its zoom-out limit.
      controller->AdjustCameraToPlane();
    }
    if (camera->GetParallelScale() != scaleBefore || controller->GetCameraPositionOnPlane() != positionBefore)
    {
      mitk::RenderingManager::GetInstance()->RequestUpdate(cell->GetRenderWindow()->GetVtkRenderWindow());
    }
  }
  emit GroupValuesProjected();
}

void QmitkMxNMultiWidget::TakeFittedCameraValues(const std::vector<QString>& windowIds)
{
  const std::set<QString> fitted(windowIds.begin(), windowIds.end());
  const auto descriptors = this->ListWindowDescriptors();

  // The fitted members of each zoom or pan group, in layout order, so the group's seed comes
  // first when it was fitted.
  for (const auto dimension : { QmitkMxNSyncDimension::Zoom, QmitkMxNSyncDimension::Pan })
  {
    std::set<std::string> namedDone;
    for (const auto& windowId : windowIds)
    {
      if (!this->HasRealizedCamera(windowId) || !this->ConvergesOn(windowId, dimension))
      {
        continue;
      }
      const auto group = this->NavigationGroupOf(windowId, dimension);
      if (!group.has_value())
      {
        if (QmitkMxNSyncDimension::Zoom == dimension)
        {
          m_CellHalfHeights[windowId] = this->ShownHalfHeight(windowId);
        }
        else
        {
          m_CellCameraPositions[windowId] = PanValue{ this->ShownCameraPosition(windowId), this->PanPlaneOf(windowId) };
        }
        continue;
      }
      if (!namedDone.insert(*group).second)
      {
        continue;
      }

      // A 3D "fit" turns the camera anterior; it is no fit of a group's 2D members.
      std::optional<QString> source;
      bool hasTwoDMember = false;
      for (const auto& descriptor : descriptors)
      {
        if (this->NavigationGroupOf(descriptor.id, dimension) != group || !this->ConvergesOn(descriptor.id, dimension))
        {
          continue;
        }
        const bool twoD = !IsThreeD(RendererOf(this->GetRenderWindowWidget(descriptor.id).get()));
        hasTwoDMember = hasTwoDMember || twoD;
        if (0 < fitted.count(descriptor.id) && this->HasRealizedCamera(descriptor.id)
            && (!source.has_value() || (twoD && IsThreeD(RendererOf(this->GetRenderWindowWidget(*source).get())))))
        {
          source = descriptor.id;
        }
      }
      if (!source.has_value()
          || (hasTwoDMember && IsThreeD(RendererOf(this->GetRenderWindowWidget(*source).get()))))
      {
        continue;
      }
      if (QmitkMxNSyncDimension::Zoom == dimension)
      {
        m_GroupHalfHeights[*group] = this->ShownHalfHeight(*source) * this->ZoomFactorOf(*source);
      }
      else
      {
        m_GroupCameraPositions[*group] =
          PanValue{ this->ShownCameraPosition(*source) - this->PanOffsetOf(*source), this->PanPlaneOf(*source) };
      }
    }
  }
}

std::vector<QString> QmitkMxNMultiWidget::CameraGroupMembers(const QString& windowId,
                                                             QmitkMxNSyncDimension dimension) const
{
  std::vector<QString> members;
  const auto group = this->NavigationGroupOf(windowId, dimension);
  for (const auto& descriptor : this->ListWindowDescriptors())
  {
    const bool member = group.has_value() ? this->NavigationGroupOf(descriptor.id, dimension) == group
                                          : descriptor.id == windowId;
    if (member && this->ConvergesOn(descriptor.id, dimension) && this->HasRealizedCamera(descriptor.id))
    {
      members.push_back(descriptor.id);
    }
  }
  return members;
}

double QmitkMxNMultiWidget::ZoomOutLimitOf(const QString& windowId) const
{
  auto* renderer = RendererOf(this->GetRenderWindowWidget(windowId).get());
  if (IsThreeD(renderer) || !renderer->GetConstrainZoomingAndPanning())
  {
    return std::numeric_limits<double>::infinity();
  }
  return renderer->GetCameraController()->ComputeMaxParallelScale() * this->ZoomFactorOf(windowId);
}

double QmitkMxNMultiWidget::ProjectedScaleOf(const QString& windowId) const
{
  auto* renderer = RendererOf(this->GetRenderWindowWidget(windowId).get());
  const auto halfHeight = this->ConvergesOn(windowId, QmitkMxNSyncDimension::Zoom) ? this->HalfHeightOf(windowId)
                                                                                   : std::nullopt;
  const double scale = halfHeight.has_value() ? *halfHeight / this->ZoomFactorOf(windowId)
                                              : this->ShownHalfHeight(windowId);
  return renderer->GetConstrainZoomingAndPanning()
           ? std::min(scale, renderer->GetCameraController()->ComputeMaxParallelScale())
           : scale;
}

mitk::Point2D QmitkMxNMultiWidget::ShownPanValueOf(const QString& windowId, const mitk::Point2D& position) const
{
  auto* renderer = RendererOf(this->GetRenderWindowWidget(windowId).get());
  const auto offset = this->PanOffsetOf(windowId);
  return renderer->GetCameraController()->ComputeConstrainedCameraPosition(position + offset,
                                                                            this->ProjectedScaleOf(windowId))
         - offset;
}

bool QmitkMxNMultiWidget::StepZoomValue(const QString& senderId, double factor)
{
  const auto value = this->HalfHeightOf(senderId);
  if (!value.has_value())
  {
    return false;
  }
  double farthest = 0.0;
  for (const auto& memberId : this->CameraGroupMembers(senderId, QmitkMxNSyncDimension::Zoom))
  {
    farthest = std::max(farthest, this->ZoomOutLimitOf(memberId));
  }
  // The tolerance of GetCameraProjection's 'zoomLimited'.
  const auto shown = [farthest](double halfHeight) { return halfHeight * (1.0 - 1e-6) <= farthest; };

  // Every member stands at its limit while no member shows the value, so a zoom-out changes no
  // view; stepping it from the sender's limit could even take the value below what another
  // member shows. A zoom-in starts from what the sender shows of the value, its limit, so it
  // shows at once. A step no member can follow stops at the farthest a member shows; members
  // that all stand at their limits leave the value as it is.
  if (!shown(*value) && factor < 1.0)
  {
    return false;
  }
  const double from = shown(*value) ? *value : this->ZoomOutLimitOf(senderId);
  const double candidate = from / factor;
  const double stepped = shown(candidate) ? candidate : farthest;
  if (std::abs(stepped - *value) <= 1e-9 * *value)
  {
    return false;
  }
  this->StoreCameraValues(senderId, stepped, std::nullopt);
  return true;
}

mitk::Vector2D QmitkMxNMultiWidget::StepPanValue(const QString& senderId, const mitk::Vector2D& step)
{
  const auto value = this->PanValueOf(senderId);
  if (!value.has_value())
  {
    return mitk::Vector2D(0.0);
  }
  // The sender's camera still shows the view from before the gesture. Core's panning range
  // shrinks to a single position partway through a zoom and grows again; a group value kept
  // beyond the sender's range would take the sender to that position and back. Moving the
  // value by what the sender moves keeps it where a lone window would be.
  const auto shown = this->ShownCameraPosition(senderId) - this->PanOffsetOf(senderId);
  const auto moved = this->ShownPanValueOf(senderId, shown + step) - shown;
  this->StoreCameraValues(senderId, std::nullopt, PanValue{ value->position + moved, value->plane });
  return moved;
}

std::optional<QString> QmitkMxNMultiWidget::CameraGestureSenderId(const mitk::DisplayActionEvent* event) const
{
  const auto* sender = nullptr != event ? event->GetSender() : nullptr;
  // A 3D cell's camera gestures come from its interactor style (see OnThreeDCameraStep).
  if (nullptr == sender || mitk::BaseRenderer::Standard2D != sender->GetMapperID())
  {
    return std::nullopt;
  }
  // Every editor's handler observes every interaction event application-wide.
  const auto senderId = QString::fromUtf8(sender->GetName());
  if (!senderId.startsWith(this->GetMultiWidgetName() + NAMESPACE_DELIMITER)
      || nullptr == this->GetRenderWindowWidget(senderId) || !this->HasRealizedCamera(senderId))
  {
    return std::nullopt;
  }
  return senderId;
}

void QmitkMxNMultiWidget::OnMoveGesture(const itk::EventObject& event)
{
  const auto* moveEvent = dynamic_cast<const mitk::DisplayMoveEvent*>(&event);
  const auto senderId = this->CameraGestureSenderId(moveEvent);
  if (!senderId.has_value())
  {
    return;
  }
  this->EnsureCameraValues();
  const auto step = this->StepPanValue(*senderId, moveEvent->GetMoveVector());
  this->ProjectCameras();
  this->RelayTwoDPanToThreeD(moveEvent->GetSender(), step);
}

void QmitkMxNMultiWidget::OnZoomGesture(const itk::EventObject& event)
{
  const auto* zoomEvent = dynamic_cast<const mitk::DisplayZoomEvent*>(&event);
  const auto senderId = this->CameraGestureSenderId(zoomEvent);
  if (!senderId.has_value() || zoomEvent->GetZoomFactor() <= 0.0f || 1.0f == zoomEvent->GetZoomFactor())
  {
    return;
  }
  const double scaleBefore = this->ShownHalfHeight(*senderId);
  const auto positionBefore = this->ShownCameraPosition(*senderId);
  this->EnsureCameraValues();
  if (!this->StepZoomValue(*senderId, zoomEvent->GetZoomFactor()))
  {
    return;
  }
  // A zoom about the pointer also pans the sender, as Core's camera controller does, so that
  // the point under the pointer stays; by the zoom the sender shows, so not at all while it
  // stands at its limit. That pan is a pan gesture in the sender's pan group only, while the
  // other members of its zoom group zoom about their own center. It runs even when it is
  // nothing: a zoom-out shrinks the sender's panning range, which moves it as it moves a lone
  // window, and the group's value moves with it.
  const double shownFactor = scaleBefore / this->ProjectedScaleOf(*senderId);
  const auto step = this->StepPanValue(
    *senderId, (zoomEvent->GetStartCoordinate() - positionBefore) * (shownFactor - 1.0));
  this->ProjectCameras();
  this->RelayTwoDPanToThreeD(zoomEvent->GetSender(), step);
}

void QmitkMxNMultiWidget::QueueCameraProjection()
{
  if (m_CameraProjectionQueued)
  {
    return;
  }
  m_CameraProjectionQueued = true;
  QTimer::singleShot(0, this, [this]()
  {
    m_CameraProjectionQueued = false;
    // A running layout operation shows every value at its end.
    if (this->IsBusy())
    {
      return;
    }
    try
    {
      this->ProjectCameras();
    }
    catch (const mitk::Exception& e)
    {
      MITK_WARN << "MxN: showing the zoom and pan after a resize failed: " << e.GetDescription();
    }
  });
}

bool QmitkMxNMultiWidget::eventFilter(QObject* watched, QEvent* event)
{
  if (QEvent::Resize == event->type() && nullptr != qobject_cast<QmitkRenderWindow*>(watched))
  {
    // Queued: the render window takes its new size in its own resize handling.
    this->QueueCameraProjection();
  }
  return QmitkAbstractMultiWidget::eventFilter(watched, event);
}

std::optional<QmitkMxNMultiWidget::CameraProjection> QmitkMxNMultiWidget::GetCameraProjection(
  const QString& windowId) const
{
  if (nullptr == this->GetRenderWindowWidget(windowId))
  {
    mitkThrow() << "GetCameraProjection: unknown render window '" << windowId.toStdString() << "'.";
  }
  if (!this->HasRealizedCamera(windowId))
  {
    return std::nullopt;
  }

  CameraProjection projection;
  projection.shownHalfHeight = this->ShownHalfHeight(windowId);
  if (this->ConvergesOn(windowId, QmitkMxNSyncDimension::Zoom))
  {
    if (const auto halfHeight = this->HalfHeightOf(windowId); halfHeight.has_value())
    {
      projection.requestedHalfHeight = *halfHeight / this->ZoomFactorOf(windowId);
      projection.zoomLimited = projection.shownHalfHeight < projection.requestedHalfHeight * (1.0 - 1e-6);
    }
  }
  if (this->ConvergesOn(windowId, QmitkMxNSyncDimension::Pan))
  {
    if (const auto position = this->CameraPositionOf(windowId); position.has_value())
    {
      projection.requestedPosition = *position + this->PanOffsetOf(windowId);
      projection.panMissMm = (*projection.requestedPosition - this->ShownCameraPosition(windowId)).GetNorm();
    }
  }
  return projection;
}

std::vector<QmitkMxNMultiWidget::OutOfRange> QmitkMxNMultiWidget::GetOutOfRange(const QString& windowId) const
{
  std::vector<OutOfRange> outOfRange;
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget)
  {
    return outOfRange;
  }
  auto* renderer = RendererOf(widget.get());

  // A zoom or pan a cell cannot reach is no warning: the cell shows the nearest view it can,
  // as its zoom factor or pan offset implies, and there is nothing for the user to fix.
  if (const auto slice = this->GetSliceProjection(windowId); slice.has_value() && slice->parked)
  {
    const auto distance = QString::number(slice->distanceMm, 'f', 1);
    outOfRange.push_back({ QmitkMxNSyncAxis::Slice,
                           slice->pastLastSlice ? tr("Slice %1 mm past the last slice").arg(distance)
                                                : tr("Slice %1 mm before the first slice").arg(distance) });
  }

  if (this->IsDimensionApplicable(windowId, QmitkMxNSyncDimension::Crosshair))
  {
    try
    {
      // Switched off, the crosshair is meant to be gone: nothing to warn about.
      if (widget->GetCrosshairVisibility()
          && mitk::CrosshairDisplay::IsOutsideView(widget->GetCrosshairPosition(), renderer, m_CrosshairGap))
      {
        outOfRange.push_back({ QmitkMxNSyncAxis::Crosshair, tr("Crosshair outside the view") });
      }
    }
    catch (const mitk::Exception&)
    {
      // A cell whose crosshair is not set up yet draws none.
    }
  }
  return outOfRange;
}

void QmitkMxNMultiWidget::RefreshOutOfRangeIndicators(const QString& windowId)
{
  const auto widget = this->GetRenderWindowWidget(windowId);
  if (nullptr == widget || nullptr == widget->GetUtilityWidget())
  {
    return;
  }
  widget->GetUtilityWidget()->SetSyncBarcodeSlots(this->BuildBarcodeSlots(windowId));
}
