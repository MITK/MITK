/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMxNDynamicLayout.h>

#include <QmitkMxNMultiWidget.h>

#include <mitkBaseGeometry.h>
#include <mitkExceptionMacro.h>
#include <mitkImage.h>
#include <mitkLevelWindow.h>
#include <mitkNodePredicateDataType.h>
#include <mitkPointSet.h>
#include <mitkPropertyNameHelper.h>
#include <mitkSurface.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <set>

namespace
{
  using NodeList = std::vector<mitk::DataNode::Pointer>;
  using Json = nlohmann::json;

  constexpr unsigned int ModalityGroup = 0x0008;
  constexpr unsigned int ModalityElement = 0x0060;
  constexpr unsigned int AcquisitionDateGroup = 0x0008;
  constexpr unsigned int AcquisitionDateElement = 0x0022;
  constexpr unsigned int FrameOfReferenceGroup = 0x0020;
  constexpr unsigned int FrameOfReferenceElement = 0x0052;

  bool HasTrueProperty(const mitk::DataNode& node, const char* key)
  {
    bool value = false;
    return node.GetBoolProperty(key, value) && value;
  }

  bool IsMultiLabelSegmentation(const mitk::DataNode& node)
  {
    // MitkQtWidgets does not depend on MitkMultilabel, hence the class name.
    return mitk::NodePredicateDataType::New("MultiLabelSegmentation")->CheckNode(&node);
  }

  bool IsThreeDRepresentation(const mitk::DataNode& node)
  {
    return IsMultiLabelSegmentation(node) || nullptr != dynamic_cast<const mitk::Surface*>(node.GetData());
  }

  std::optional<std::string> DicomTag(const mitk::DataNode& node, unsigned int group, unsigned int element)
  {
    const auto* data = node.GetData();
    std::string value;
    if (nullptr == data || !mitk::GetDICOMPropertyValue(group, element, data->GetPropertyList(), value))
    {
      return std::nullopt;
    }
    return value;
  }

  NodeList SegmentationDerivations(const mitk::DataNode& image, const mitk::DataStorage& dataStorage)
  {
    NodeList segmentations;
    // Held: a range-for over the dereferenced temporary iterates a freed set.
    const auto derivations = dataStorage.GetDerivations(&image, nullptr, true);
    for (const auto& derivation : *derivations)
    {
      if (QmitkMxNDynamicLayouts::IsOfDataClass(*derivation, QmitkMxNSlotDataClass::Segmentation))
      {
        segmentations.push_back(derivation);
      }
    }
    return segmentations;
  }

  int NodeLayer(const mitk::DataNode& node)
  {
    int layer = 0;
    node.GetIntProperty("layer", layer);
    return layer;
  }

  /** An image and its segmentations, bottom to top: the image, then its
   *  segmentation derivations by ascending node-global layer. */
  NodeList DatasetNodes(const mitk::DataNode::Pointer& image, const mitk::DataStorage& dataStorage)
  {
    auto segmentations = SegmentationDerivations(*image, dataStorage);
    std::stable_sort(segmentations.begin(), segmentations.end(),
                     [](const auto& a, const auto& b) { return NodeLayer(*a) < NodeLayer(*b); });
    NodeList nodes{ image };
    nodes.insert(nodes.end(), segmentations.begin(), segmentations.end());
    return nodes;
  }

  /** Identical geometry at time step 0 on all. */
  bool HaveIdenticalGeometry(const NodeList& images)
  {
    if (images.empty())
    {
      return false;
    }
    const auto geometryOf = [](const mitk::DataNode::Pointer& image) -> const mitk::BaseGeometry* {
      return nullptr != image->GetData() ? image->GetData()->GetGeometry(0) : nullptr;
    };
    const auto* first = geometryOf(images.front());
    return std::all_of(images.begin(), images.end(), [first, &geometryOf](const auto& image) {
      const auto* geometry = geometryOf(image);
      return nullptr != first && nullptr != geometry && mitk::Equal(*first, *geometry, mitk::eps, false);
    });
  }

  /** Identical geometry at time step 0, or one shared Frame of Reference UID
   *  on all. A mismatch only means "not aligned". */
  bool AreAligned(const NodeList& images)
  {
    if (images.empty())
    {
      return false;
    }
    if (HaveIdenticalGeometry(images))
    {
      return true;
    }

    const auto frameOfReference = DicomTag(*images.front(), FrameOfReferenceGroup, FrameOfReferenceElement);
    if (!frameOfReference.has_value())
    {
      return false;
    }
    return std::all_of(images.begin(), images.end(), [&frameOfReference](const auto& image) {
      return DicomTag(*image, FrameOfReferenceGroup, FrameOfReferenceElement) == frameOfReference;
    });
  }

  /** The geometry windows that zoom and pan together are fitted to, so they
   *  share a grid: the first image's when all have identical geometry, so an
   *  oblique acquisition keeps its planes; else the joint extent of all, along
   *  the world axes - the only frame that holds images of different extents. */
  mitk::TimeGeometry::ConstPointer SharedGeometry(const NodeList& images, const mitk::DataStorage& dataStorage)
  {
    if (HaveIdenticalGeometry(images))
    {
      return images.front()->GetData()->GetTimeGeometry();
    }
    auto nodes = mitk::DataStorage::SetOfObjects::New();
    for (const auto& image : images)
    {
      nodes->push_back(image);
    }
    return dataStorage.ComputeBoundingGeometry3D(nodes);
  }

  /** Columns and rows for 'n' equal windows: the shape whose aspect is
   *  closest to the editor's, with a penalty per empty place; never a whole
   *  empty row. On a tie, fewer columns. */
  std::pair<int, int> GridShape(int n, double aspect)
  {
    int bestColumns = 1;
    int bestRows = n;
    double bestScore = std::numeric_limits<double>::max();
    for (int columns = 1; columns <= n; ++columns)
    {
      const int rows = (n + columns - 1) / columns;
      const int empty = rows * columns - n;
      if (empty >= columns)
      {
        continue;
      }
      const double score = std::abs(std::log(aspect * rows / columns)) + 0.35 * empty;
      if (score < bestScore)
      {
        bestScore = score;
        bestColumns = columns;
        bestRows = rows;
      }
    }
    return { bestColumns, bestRows };
  }

  using Axis = QmitkMxNSyncAxis;

  const char* LinkKey(Axis axis)
  {
    return QmitkMxNSyncAxisToLinkKey(axis);
  }

  /** Links 2D windows that pan together on 'group' for the view direction as
   *  well: a pan is applied in each window's own plane, so windows that pan
   *  together only stay consistent while they turn together. */
  void LinkPanAndDirection(Json& links, const std::string& group)
  {
    links[LinkKey(Axis::Pan)] = group;
    links[LinkKey(Axis::Orientation)] = group;
  }

  /** Builds the document tree; windows are numbered in the order they are
   *  made, which callers keep equal to the tree's pre-order. */
  class DocumentBuilder
  {
  public:
    explicit DocumentBuilder(const QString& widgetName)
      : m_WidgetName(widgetName.toStdString())
    {
    }

    QString NextId() const
    {
      return QString::fromStdString(m_WidgetName + "__widget" + std::to_string(m_WindowCount));
    }

    Json Window(const char* direction, Json links, const QString& name = QString(), bool threeD = false)
    {
      links[LinkKey(Axis::Time)] = QmitkMxNGlobalGroupId;
      Json window = { { "type", "window" },
                      { "id", this->NextId().toStdString() },
                      { "view_direction", direction },
                      { "links", std::move(links) } };
      if (!name.isEmpty())
      {
        window["name"] = name.toStdString();
      }
      if (threeD)
      {
        window["render_mode"] = "3d";
      }
      ++m_WindowCount;
      return window;
    }

    static Json Split(const char* orientation, Json children)
    {
      return { { "type", "split" }, { "orientation", orientation }, { "children", std::move(children) } };
    }

    void SelectionGroup(const std::string& id, const std::string& name)
    {
      Json entry = { { "select_all", false } };
      if (!name.empty())
      {
        entry["name"] = name;
      }
      m_Groups[id] = std::move(entry);
    }

    void NavigationGroup(const std::string& id, const std::string& name)
    {
      m_Groups[id] = { { "name", name } };
    }

    Json Document(const QString& name, Json root) const
    {
      return { { "version", "3.0" }, { "name", name.toStdString() }, { "groups", m_Groups }, { "root", std::move(root) } };
    }

  private:
    std::string m_WidgetName;
    int m_WindowCount = 0;
    Json m_Groups = Json::object();
  };

  std::string DatasetGroupId(std::size_t index)
  {
    // Zero-padded, so that the groups' allocation order, and with it their
    // hue order, is the dataset order.
    return (index < 10 ? "ds0" : "ds") + std::to_string(index);
  }

  const NodeList& SlotNodes(const QmitkMxNSlotBindings& bindings, QmitkMxNSlot slot)
  {
    static const NodeList none;
    const auto it = bindings.find(slot);
    return it != bindings.end() ? it->second : none;
  }

  void ValidateBindings(const QmitkMxNTemplateDescription& description, const QmitkMxNSlotBindings& bindings)
  {
    for (const auto& [slot, nodes] : bindings)
    {
      const auto described = std::find_if(description.slotDescriptions.begin(), description.slotDescriptions.end(),
                                          [slot = slot](const auto& s) { return s.slot == slot; });
      if (described == description.slotDescriptions.end())
      {
        mitkThrow() << "Dynamic layout '" << description.name.toStdString()
                    << "': a binding names a slot the template does not have.";
      }
    }
    for (const auto& slot : description.slotDescriptions)
    {
      const auto& nodes = SlotNodes(bindings, slot.slot);
      const int count = static_cast<int>(nodes.size());
      if (count < slot.min || count > slot.max)
      {
        mitkThrow() << "Dynamic layout '" << description.name.toStdString() << "': slot '"
                    << slot.role.toStdString() << "' holds " << count << " nodes, it takes " << slot.min
                    << (slot.min == slot.max ? "" : " to " + std::to_string(slot.max)) << ".";
      }
      for (const auto& node : nodes)
      {
        if (node.IsNull() || !QmitkMxNDynamicLayouts::IsOfDataClass(*node, slot.dataClass))
        {
          mitkThrow() << "Dynamic layout '" << description.name.toStdString() << "': a node in slot '"
                      << slot.role.toStdString() << "' is not of the slot's data class.";
        }
      }
    }
    // A node in two roles would get the look of both on itself.
    std::set<const mitk::DataNode*> bound;
    for (const auto& [slot, nodes] : bindings)
    {
      for (const auto& node : nodes)
      {
        if (!bound.insert(node.GetPointer()).second)
        {
          mitkThrow() << "Dynamic layout '" << description.name.toStdString() << "': node '" << node->GetName()
                      << "' is bound more than once.";
        }
      }
    }
  }

  std::string NodeName(const mitk::DataNode::Pointer& node)
  {
    return node->GetName();
  }

  QmitkMxNDynamicLayout DatasetsByPlanes(const QmitkMxNSlotBindings& bindings,
                                         const QmitkMxNDatasetsByPlanesOptions& options,
                                         const QString& widgetName,
                                         const mitk::DataStorage& dataStorage)
  {
    const auto& datasets = SlotNodes(bindings, QmitkMxNSlot::Datasets);
    QmitkMxNDynamicLayout layout;
    DocumentBuilder builder(widgetName);
    if (options.aligned)
    {
      builder.NavigationGroup("ax", "Axial windows");
      builder.NavigationGroup("sag", "Sagittal windows");
      builder.NavigationGroup("cor", "Coronal windows");
    }

    const std::pair<const char*, const char*> planes[] = { { "axial", "ax" }, { "sagittal", "sag" },
                                                           { "coronal", "cor" } };
    const auto shared = options.aligned ? SharedGeometry(datasets, dataStorage) : nullptr;
    Json datasetSplits = Json::array();
    for (std::size_t i = 0; i < datasets.size(); ++i)
    {
      const auto group = DatasetGroupId(i);
      builder.SelectionGroup(group, NodeName(datasets[i]));
      layout.groupNodes[group] = DatasetNodes(datasets[i], dataStorage);

      Json windows = Json::array();
      for (const auto& [direction, plane] : planes)
      {
        // Aligned datasets share one world: all their windows show the
        // application's position. Otherwise each dataset's windows navigate
        // together on their own. Every member of the dataset's windowing and
        // LUT group shows the same image, so the group has something to act on.
        const std::string navigation = options.aligned ? QmitkMxNGlobalGroupId : group;
        Json links = { { LinkKey(Axis::Selection), group },
                       { LinkKey(Axis::Crosshair), navigation },
                       { LinkKey(Axis::Slice), navigation },
                       { LinkKey(Axis::Windowing), group },
                       { LinkKey(Axis::Lut), group } };
        if (options.aligned)
        {
          links[LinkKey(Axis::Zoom)] = plane;
          LinkPanAndDirection(links, plane);
        }
        // Aligned: every window fits the shared world, so that the windows of a
        // zoom and pan group share a grid. Otherwise each window fits its image,
        // so an oblique acquisition shows its own planes.
        layout.fits.push_back({ builder.NextId(), false,
                                options.aligned ? shared
                                                : mitk::TimeGeometry::ConstPointer(datasets[i]->GetData()->GetTimeGeometry()) });
        windows.push_back(builder.Window(direction, std::move(links)));
      }
      if (options.threeDColumn)
      {
        layout.fits.push_back({ builder.NextId(), false });
        windows.push_back(builder.Window("coronal", { { LinkKey(Axis::Selection), group } }, QString(), true));
      }
      datasetSplits.push_back(DocumentBuilder::Split(options.datasetsAsColumns ? "vertical" : "horizontal",
                                                     std::move(windows)));
    }

    layout.document = builder.Document(QmitkMxNDynamicLayouts::Template(QmitkMxNDynamicTemplate::DatasetsByPlanes).name,
                                       DocumentBuilder::Split(options.datasetsAsColumns ? "horizontal" : "vertical",
                                                              std::move(datasetSplits)));
    return layout;
  }

  /** The datasets in display order: by acquisition date when asked, stable,
   *  so datasets of one day keep the selection order; undated ones last. */
  NodeList OrderedDatasets(const NodeList& datasets, QmitkMxNDatasetOrder order)
  {
    NodeList ordered = datasets;
    if (QmitkMxNDatasetOrder::AcquisitionDate == order)
    {
      std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        const auto dateA = DicomTag(*a, AcquisitionDateGroup, AcquisitionDateElement);
        const auto dateB = DicomTag(*b, AcquisitionDateGroup, AcquisitionDateElement);
        if (dateA.has_value() != dateB.has_value())
        {
          return dateA.has_value();
        }
        return dateA.has_value() && *dateA < *dateB;
      });
    }
    return ordered;
  }

  QmitkMxNDynamicLayout OneViewPerDataset(const QmitkMxNSlotBindings& bindings,
                                          const QmitkMxNOneViewPerDatasetOptions& options,
                                          const QString& widgetName,
                                          double editorAspectRatio,
                                          const mitk::DataStorage& dataStorage)
  {
    const auto datasets = OrderedDatasets(SlotNodes(bindings, QmitkMxNSlot::Datasets), options.order);
    const bool threeD = QmitkMxNDatasetView::ThreeD == options.view;
    if (threeD && !std::all_of(datasets.begin(), datasets.end(), [&dataStorage](const auto& dataset) {
          return QmitkMxNDynamicLayouts::HasThreeDRepresentation(*dataset, dataStorage);
        }))
    {
      mitkThrow() << "Dynamic layout 'One view per dataset': the 3D view needs a 3D representation "
                  << "(a multi-label segmentation or a surface) for every dataset.";
    }

    QmitkMxNDynamicLayout layout;
    DocumentBuilder builder(widgetName);
    if (threeD)
    {
      builder.NavigationGroup("spin", "Turn together");
    }
    else if (options.aligned)
    {
      builder.NavigationGroup("nav", "Navigation");
    }

    const char* direction = "axial";
    switch (options.view)
    {
      case QmitkMxNDatasetView::Sagittal: direction = "sagittal"; break;
      case QmitkMxNDatasetView::Coronal:  direction = "coronal"; break;
      case QmitkMxNDatasetView::ThreeD:   direction = "free"; break;
      default: break;
    }

    const auto shared = options.aligned ? SharedGeometry(datasets, dataStorage) : nullptr;
    const int n = static_cast<int>(datasets.size());
    const auto [columns, rows] = GridShape(n, editorAspectRatio);
    Json rowSplits = Json::array();
    std::size_t index = 0;
    for (int row = 0; row < rows; ++row)
    {
      const int count = row < rows - 1 ? columns : n - columns * (rows - 1);
      Json windows = Json::array();
      for (int column = 0; column < count; ++column, ++index)
      {
        const auto group = DatasetGroupId(index);
        builder.SelectionGroup(group, NodeName(datasets[index]));
        layout.groupNodes[group] = DatasetNodes(datasets[index], dataStorage);

        Json links = { { LinkKey(Axis::Selection), group } };
        if (threeD)
        {
          links[LinkKey(Axis::Orientation)] = "spin";
          links[LinkKey(Axis::Zoom)] = "spin";
          // Panned together, windows that do not share a world would
          // push each other's subject out of view.
          if (options.aligned)
          {
            links[LinkKey(Axis::Pan)] = "spin";
          }
        }
        else if (options.aligned)
        {
          LinkPanAndDirection(links, "nav");
          links[LinkKey(Axis::Zoom)] = "nav";
          links[LinkKey(Axis::Slice)] = QmitkMxNGlobalGroupId;
          links[LinkKey(Axis::Crosshair)] = QmitkMxNGlobalGroupId;
        }
        // Aligned datasets share one world. The 3D views form one component
        // through their orientation group, which one fit from the first window
        // covers; the 2D views form one through theirs, and each fits the
        // shared world itself. Fitting to the first one's bounds would send
        // the other subjects of unaligned datasets out of view, so each fits
        // itself: a 2D view its image, a 3D view all it shows.
        if (options.aligned)
        {
          if (!threeD || 0 == index)
          {
            layout.fits.push_back({ builder.NextId(), threeD, shared });
          }
        }
        else
        {
          layout.fits.push_back({ builder.NextId(), false,
                                  threeD ? nullptr : datasets[index]->GetData()->GetTimeGeometry() });
        }
        windows.push_back(builder.Window(direction, std::move(links), QString(), threeD));
      }
      rowSplits.push_back(DocumentBuilder::Split("horizontal", std::move(windows)));
    }

    layout.document = builder.Document(QmitkMxNDynamicLayouts::Template(QmitkMxNDynamicTemplate::OneViewPerDataset).name,
                                       DocumentBuilder::Split("vertical", std::move(rowSplits)));
    return layout;
  }

  QmitkMxNDynamicLayout SharedBase(const QmitkMxNSlotBindings& bindings,
                                   const QmitkMxNSharedBaseOptions& options,
                                   const QString& widgetName,
                                   const mitk::DataStorage& dataStorage)
  {
    const auto& base = SlotNodes(bindings, QmitkMxNSlot::BaseImage).front();
    const auto& segmentations = SlotNodes(bindings, QmitkMxNSlot::Segmentations);
    NodeList shownData{ base };
    shownData.insert(shownData.end(), segmentations.begin(), segmentations.end());
    // The 2D windows zoom and pan together, so they fit one world: the base with all segmentations.
    const auto shared = SharedGeometry(shownData, dataStorage);
    const QString allSegmentationsName = QStringLiteral("All segmentations");

    QmitkMxNDynamicLayout layout;
    DocumentBuilder builder(widgetName);
    builder.NavigationGroup("nav", "Navigation");
    builder.NavigationGroup("look", "Base look");
    if (options.threeDRow)
    {
      builder.NavigationGroup("spin", "Turn together");
    }

    // The columns: one per segmentation, then the one with all of them.
    std::vector<std::pair<std::string, QString>> columns;
    for (std::size_t i = 0; i < segmentations.size(); ++i)
    {
      const auto group = "seg" + std::to_string(i);
      builder.SelectionGroup(group, NodeName(segmentations[i]));
      layout.groupNodes[group] = { base, segmentations[i] };
      columns.emplace_back(group, QString());
    }
    if (options.allSegmentationsWindow)
    {
      builder.SelectionGroup("all", allSegmentationsName.toStdString());
      NodeList all{ base };
      all.insert(all.end(), segmentations.begin(), segmentations.end());
      layout.groupNodes["all"] = all;
      columns.emplace_back("all", allSegmentationsName);
    }

    Json twoD = Json::array();
    for (const auto& [group, name] : columns)
    {
      // Every window shows the same base image, which the look group acts on.
      layout.fits.push_back({ builder.NextId(), false, shared });
      Json links = { { LinkKey(Axis::Selection), group },
                     { LinkKey(Axis::Crosshair), QmitkMxNGlobalGroupId },
                     { LinkKey(Axis::Slice), QmitkMxNGlobalGroupId },
                     { LinkKey(Axis::Zoom), "nav" },
                     { LinkKey(Axis::Windowing), "look" }, { LinkKey(Axis::Lut), "look" } };
      LinkPanAndDirection(links, "nav");
      twoD.push_back(builder.Window("axial", std::move(links), name));
    }
    Json root = DocumentBuilder::Split("horizontal", std::move(twoD));

    if (options.threeDRow)
    {
      Json threeD = Json::array();
      for (const auto& [group, name] : columns)
      {
        if (threeD.empty())
        {
          layout.fits.push_back({ builder.NextId(), true });
        }
        threeD.push_back(builder.Window("free",
                                        { { LinkKey(Axis::Selection), group }, { LinkKey(Axis::Orientation), "spin" },
                                          { LinkKey(Axis::Zoom), "spin" }, { LinkKey(Axis::Pan), "spin" } },
                                        name, true));
      }
      root = DocumentBuilder::Split("vertical", Json::array({ std::move(root),
                                                              DocumentBuilder::Split("horizontal", std::move(threeD)) }));
    }

    layout.document = builder.Document(QmitkMxNDynamicLayouts::Template(QmitkMxNDynamicTemplate::SharedBase).name,
                                       std::move(root));
    return layout;
  }

  mitk::LookupTable::LookupTableType LookupTableTypeOf(QmitkMxNFusionColormap colormap)
  {
    switch (colormap)
    {
      case QmitkMxNFusionColormap::HotIron:             return mitk::LookupTable::HOT_IRON;
      case QmitkMxNFusionColormap::JetTransparentFloor: return mitk::LookupTable::JET_TRANSPARENT;
      default:                                          return mitk::LookupTable::PET_COLOR;
    }
  }

  /** A MIP ramp over the image's level window: transparent at its lower
   *  bound, opaque at its upper one, white throughout. The MIP so shows the
   *  range the 2D windows show, and outliers that drive a ramp over the full
   *  scalar range do not dim the rest. */
  mitk::TransferFunction::Pointer LevelWindowRamp(const mitk::DataNode& image)
  {
    mitk::LevelWindow levelWindow;
    if (!image.GetLevelWindow(levelWindow))
    {
      levelWindow.SetAuto(dynamic_cast<const mitk::Image*>(image.GetData()));
    }
    auto transferFunction = mitk::TransferFunction::New();
    transferFunction->ClearScalarOpacityPoints();
    transferFunction->AddScalarOpacityPoint(levelWindow.GetLowerWindowBound(), 0.0);
    transferFunction->AddScalarOpacityPoint(levelWindow.GetUpperWindowBound(), 1.0);
    return transferFunction;
  }

  float OpacityOf(QmitkMxNFusionOpacity opacity)
  {
    switch (opacity)
    {
      case QmitkMxNFusionOpacity::Percent30: return 0.3f;
      case QmitkMxNFusionOpacity::Percent70: return 0.7f;
      default:                               return 0.5f;
    }
  }

  QmitkMxNDynamicLayout FusionPair(const QmitkMxNSlotBindings& bindings,
                                   const QmitkMxNFusionPairOptions& options,
                                   const QString& widgetName,
                                   const mitk::DataStorage& dataStorage)
  {
    const auto& anatomy = SlotNodes(bindings, QmitkMxNSlot::Anatomy).front();
    const auto& fused = SlotNodes(bindings, QmitkMxNSlot::FusedImage).front();
    const auto shared = SharedGeometry({ anatomy, fused }, dataStorage);
    // The fused column shows the PET in gray beside its colored fusion; any
    // other colormap is left to the fused image's own colormap there.
    const bool grayFusedColumn = QmitkMxNFusionColormap::PetColour == options.colormap;

    QmitkMxNDynamicLayout layout;
    DocumentBuilder builder(widgetName);
    builder.SelectionGroup("anat", NodeName(anatomy));
    builder.SelectionGroup("fused", NodeName(fused));
    builder.SelectionGroup("fusion", "Fusion");
    builder.NavigationGroup("ax", "Axial windows");
    builder.NavigationGroup("cor", "Coronal windows");
    builder.NavigationGroup("fusionlook", "Fusion look");
    if (grayFusedColumn)
    {
      builder.NavigationGroup("fusedlook", "Fused image look");
    }
    layout.groupNodes["anat"] = { anatomy };
    layout.groupNodes["fused"] = { fused };
    layout.groupNodes["fusion"] = { anatomy, fused };

    // No windowing link anywhere: both images keep their node-global
    // level/window, so the anatomy under the fusion looks as it does alone.
    struct Row
    {
      const char* direction;
      const char* plane;
      bool assignsLookupTables;  // a table reaches every member of its group
    };
    Json rows = Json::array();
    for (const auto& [direction, plane, assignsLookupTables] : { Row{ "axial", "ax", true }, Row{ "coronal", "cor", false } })
    {
      // Both rows show the application's position; each row zooms and pans on its own.
      const auto navigation = [plane = plane](const char* selection) {
        Json links = { { LinkKey(Axis::Selection), selection }, { LinkKey(Axis::Crosshair), QmitkMxNGlobalGroupId },
                       { LinkKey(Axis::Slice), QmitkMxNGlobalGroupId }, { LinkKey(Axis::Zoom), plane } };
        LinkPanAndDirection(links, plane);
        return links;
      };
      // A row zooms and pans together, so its windows fit one world: the one both images span.
      const auto fitShared = [&layout, &builder, &shared]() { layout.fits.push_back({ builder.NextId(), false, shared }); };
      Json windows = Json::array();
      fitShared();
      windows.push_back(builder.Window(direction, navigation("anat"), QStringLiteral("Anatomy")));

      auto fusedLinks = navigation("fused");
      if (grayFusedColumn)
      {
        fusedLinks[LinkKey(Axis::Lut)] = "fusedlook";
        if (assignsLookupTables)
        {
          layout.lookupTables.push_back({ builder.NextId(), fused, mitk::LookupTable::INVERSE_GRAYSCALE });
        }
      }
      fitShared();
      windows.push_back(builder.Window(direction, std::move(fusedLinks), QStringLiteral("Fused image")));

      auto fusionLinks = navigation("fusion");
      fusionLinks[LinkKey(Axis::Lut)] = "fusionlook";
      const auto fusionId = builder.NextId();
      if (assignsLookupTables)
      {
        layout.lookupTables.push_back({ fusionId, fused, LookupTableTypeOf(options.colormap) });
      }
      layout.opacities.push_back({ fusionId, fused, OpacityOf(options.opacity) });
      fitShared();
      windows.push_back(builder.Window(direction, std::move(fusionLinks), QStringLiteral("Fusion")));

      rows.push_back(DocumentBuilder::Split("horizontal", std::move(windows)));
    }

    Json root = DocumentBuilder::Split("vertical", std::move(rows));
    if (options.mipWindow)
    {
      root["size"] = 3;
      const auto mipId = builder.NextId();
      auto mip = builder.Window("coronal", { { LinkKey(Axis::Selection), "fused" } }, QStringLiteral("MIP"), true);
      mip["size"] = 1;
      layout.volumeRenderings.push_back({ mipId, fused, QmitkMxNVolumeBlendMode::MaximumIntensity, LevelWindowRamp(*fused) });
      layout.fits.push_back({ mipId, false });
      root = DocumentBuilder::Split("horizontal", Json::array({ std::move(root), std::move(mip) }));
    }

    layout.document = builder.Document(QmitkMxNDynamicLayouts::Template(QmitkMxNDynamicTemplate::FusionPair).name,
                                       std::move(root));
    return layout;
  }
}

const std::vector<QmitkMxNTemplateDescription>& QmitkMxNDynamicLayouts::Templates()
{
  using DataClass = QmitkMxNSlotDataClass;
  static const std::vector<QmitkMxNTemplateDescription> templates = {
    { QmitkMxNDynamicTemplate::DatasetsByPlanes, QStringLiteral("Datasets x planes"),
      { { QmitkMxNSlot::Datasets, QStringLiteral("Datasets"), DataClass::Image, 1, 4 } }, false },
    { QmitkMxNDynamicTemplate::OneViewPerDataset, QStringLiteral("One view per dataset"),
      { { QmitkMxNSlot::Datasets, QStringLiteral("Datasets"), DataClass::Image, 2, 16 } }, false },
    { QmitkMxNDynamicTemplate::SharedBase, QStringLiteral("Shared base, varying segmentation"),
      { { QmitkMxNSlot::BaseImage, QStringLiteral("Base image"), DataClass::Image, 1, 1 },
        { QmitkMxNSlot::Segmentations, QStringLiteral("Segmentations"), DataClass::Segmentation, 1, 4 } }, false },
    { QmitkMxNDynamicTemplate::FusionPair, QStringLiteral("Fusion pair"),
      { { QmitkMxNSlot::Anatomy, QStringLiteral("Anatomy"), DataClass::Image, 1, 1 },
        { QmitkMxNSlot::FusedImage, QStringLiteral("Fused image"), DataClass::Image, 1, 1 } }, true },
  };
  return templates;
}

const QmitkMxNTemplateDescription& QmitkMxNDynamicLayouts::Template(QmitkMxNDynamicTemplate templateId)
{
  const auto& templates = Templates();
  return *std::find_if(templates.begin(), templates.end(),
                       [templateId](const auto& description) { return description.id == templateId; });
}

bool QmitkMxNDynamicLayouts::IsOfDataClass(const mitk::DataNode& node, QmitkMxNSlotDataClass dataClass)
{
  if (nullptr == node.GetData() || HasTrueProperty(node, "helper object") || HasTrueProperty(node, "hidden object"))
  {
    return false;
  }
  const bool isImage = nullptr != dynamic_cast<const mitk::Image*>(node.GetData());
  const bool binary = HasTrueProperty(node, "binary");
  if (QmitkMxNSlotDataClass::Image == dataClass)
  {
    return isImage && !binary;
  }
  return IsMultiLabelSegmentation(node) || nullptr != dynamic_cast<const mitk::Surface*>(node.GetData())
         || nullptr != dynamic_cast<const mitk::PointSet*>(node.GetData()) || (isImage && binary);
}

bool QmitkMxNDynamicLayouts::HasThreeDRepresentation(const mitk::DataNode& image, const mitk::DataStorage& dataStorage)
{
  const auto segmentations = SegmentationDerivations(image, dataStorage);
  return std::any_of(segmentations.begin(), segmentations.end(),
                     [](const auto& segmentation) { return IsThreeDRepresentation(*segmentation); });
}

QmitkMxNSlotBindings QmitkMxNDynamicLayouts::Prefill(QmitkMxNDynamicTemplate templateId,
                                                     const std::vector<mitk::DataNode::Pointer>& selection,
                                                     const mitk::DataStorage& dataStorage)
{
  NodeList images;
  NodeList segmentations;
  for (const auto& node : selection)
  {
    if (node.IsNull())
    {
      continue;
    }
    if (IsOfDataClass(*node, QmitkMxNSlotDataClass::Image))
    {
      images.push_back(node);
    }
    else if (IsOfDataClass(*node, QmitkMxNSlotDataClass::Segmentation))
    {
      segmentations.push_back(node);
    }
  }

  const auto& description = Template(templateId);
  QmitkMxNSlotBindings bindings;
  const auto take = [&bindings](QmitkMxNSlot slot, const NodeList& nodes, int max) {
    if (!nodes.empty())
    {
      bindings[slot] = NodeList(nodes.begin(), nodes.begin() + std::min<std::size_t>(nodes.size(), max));
    }
  };

  switch (templateId)
  {
    case QmitkMxNDynamicTemplate::DatasetsByPlanes:
    case QmitkMxNDynamicTemplate::OneViewPerDataset:
      take(QmitkMxNSlot::Datasets, images, description.slotDescriptions.front().max);
      break;

    case QmitkMxNDynamicTemplate::SharedBase:
    {
      mitk::DataNode::Pointer base = images.empty() ? nullptr : images.front();
      if (base.IsNull() && !segmentations.empty())
      {
        // The one direct source all selected segmentations share.
        std::optional<std::set<mitk::DataNode*>> shared;
        for (const auto& segmentation : segmentations)
        {
          std::set<mitk::DataNode*> sources;
          const auto segmentationSources = dataStorage.GetSources(segmentation, nullptr, true);
          for (const auto& source : *segmentationSources)
          {
            sources.insert(source.GetPointer());
          }
          if (!shared.has_value())
          {
            shared = sources;
            continue;
          }
          std::set<mitk::DataNode*> common;
          std::set_intersection(shared->begin(), shared->end(), sources.begin(), sources.end(),
                                std::inserter(common, common.begin()));
          shared = common;
        }
        if (shared.has_value() && 1 == shared->size() && IsOfDataClass(**shared->begin(), QmitkMxNSlotDataClass::Image))
        {
          base = *shared->begin();
        }
      }
      if (base.IsNotNull())
      {
        bindings[QmitkMxNSlot::BaseImage] = { base };
        if (segmentations.empty())
        {
          segmentations = SegmentationDerivations(*base, dataStorage);
        }
      }
      take(QmitkMxNSlot::Segmentations, segmentations, description.slotDescriptions.back().max);
      break;
    }

    case QmitkMxNDynamicTemplate::FusionPair:
    {
      NodeList cts;
      NodeList pts;
      for (const auto& image : images)
      {
        const auto modality = DicomTag(*image, ModalityGroup, ModalityElement);
        if (modality == "CT")
        {
          cts.push_back(image);
        }
        else if (modality == "PT")
        {
          pts.push_back(image);
        }
      }
      if (1 == cts.size() && 1 == pts.size())
      {
        bindings[QmitkMxNSlot::Anatomy] = cts;
        bindings[QmitkMxNSlot::FusedImage] = pts;
      }
      else
      {
        take(QmitkMxNSlot::Anatomy, images, 1);
        if (images.size() > 1)
        {
          bindings[QmitkMxNSlot::FusedImage] = { images[1] };
        }
      }
      break;
    }
  }
  return bindings;
}

std::vector<mitk::DataNode::Pointer> QmitkMxNDynamicLayouts::UnshownSelection(
  QmitkMxNDynamicTemplate templateId,
  const std::vector<mitk::DataNode::Pointer>& selection,
  const QmitkMxNSlotBindings& bindings,
  const mitk::DataStorage& dataStorage)
{
  std::set<const mitk::DataNode*> shown;
  for (const auto& [slot, nodes] : bindings)
  {
    for (const auto& node : nodes)
    {
      shown.insert(node.GetPointer());
    }
  }
  const auto datasets = bindings.find(QmitkMxNSlot::Datasets);
  if (datasets != bindings.end()
      && (QmitkMxNDynamicTemplate::DatasetsByPlanes == templateId || QmitkMxNDynamicTemplate::OneViewPerDataset == templateId))
  {
    for (const auto& dataset : datasets->second)
    {
      if (dataset.IsNull())
      {
        continue;
      }
      for (const auto& segmentation : SegmentationDerivations(*dataset, dataStorage))
      {
        shown.insert(segmentation.GetPointer());
      }
    }
  }

  std::vector<mitk::DataNode::Pointer> unshown;
  for (const auto& node : selection)
  {
    if (node.IsNull() || 0 != shown.count(node.GetPointer()))
    {
      continue;
    }
    if (IsOfDataClass(*node, QmitkMxNSlotDataClass::Image) || IsOfDataClass(*node, QmitkMxNSlotDataClass::Segmentation))
    {
      unshown.push_back(node);
    }
  }
  return unshown;
}

QmitkMxNDynamicOptions QmitkMxNDynamicLayouts::DefaultOptions(QmitkMxNDynamicTemplate templateId,
                                                              const QmitkMxNSlotBindings& bindings,
                                                              const mitk::DataStorage& dataStorage)
{
  const auto hasThreeD = [&dataStorage](const NodeList& images) {
    return std::any_of(images.begin(), images.end(),
                       [&dataStorage](const auto& image) { return HasThreeDRepresentation(*image, dataStorage); });
  };

  switch (templateId)
  {
    case QmitkMxNDynamicTemplate::DatasetsByPlanes:
    {
      const auto& datasets = SlotNodes(bindings, QmitkMxNSlot::Datasets);
      QmitkMxNDatasetsByPlanesOptions options;
      options.aligned = AreAligned(datasets);
      options.threeDColumn = hasThreeD(datasets);
      return options;
    }
    case QmitkMxNDynamicTemplate::OneViewPerDataset:
    {
      const auto& datasets = SlotNodes(bindings, QmitkMxNSlot::Datasets);
      QmitkMxNOneViewPerDatasetOptions options;
      options.aligned = AreAligned(datasets);
      const bool allDated = !datasets.empty() && std::all_of(datasets.begin(), datasets.end(), [](const auto& dataset) {
        return DicomTag(*dataset, AcquisitionDateGroup, AcquisitionDateElement).has_value();
      });
      options.order = allDated ? QmitkMxNDatasetOrder::AcquisitionDate : QmitkMxNDatasetOrder::Selection;
      return options;
    }
    case QmitkMxNDynamicTemplate::SharedBase:
    {
      const auto& segmentations = SlotNodes(bindings, QmitkMxNSlot::Segmentations);
      QmitkMxNSharedBaseOptions options;
      options.threeDRow = std::any_of(segmentations.begin(), segmentations.end(),
                                      [](const auto& segmentation) { return IsThreeDRepresentation(*segmentation); });
      return options;
    }
    case QmitkMxNDynamicTemplate::FusionPair:
    default:
    {
      QmitkMxNFusionPairOptions options;
      const auto& fused = SlotNodes(bindings, QmitkMxNSlot::FusedImage);
      if (!fused.empty())
      {
        const auto modality = DicomTag(*fused.front(), ModalityGroup, ModalityElement);
        if (modality.has_value() && "PT" != *modality)
        {
          options.colormap = QmitkMxNFusionColormap::HotIron;
          options.mipWindow = false;
        }
      }
      return options;
    }
  }
}

QmitkMxNDynamicTemplate QmitkMxNDynamicLayouts::TemplateOf(const QmitkMxNDynamicOptions& options)
{
  // The alternatives are in the order of the template enumerators.
  return static_cast<QmitkMxNDynamicTemplate>(options.index());
}

QmitkMxNDynamicLayout QmitkMxNDynamicLayouts::Generate(const QmitkMxNSlotBindings& bindings,
                                                       const QmitkMxNDynamicOptions& options,
                                                       const QString& widgetName,
                                                       double editorAspectRatio,
                                                       const mitk::DataStorage& dataStorage)
{
  if (!QmitkMxNIsValidMultiWidgetName(widgetName))
  {
    mitkThrow() << "Dynamic layout: '" << widgetName.toStdString() << "' is not a valid MxN widget name.";
  }
  if (!std::isfinite(editorAspectRatio) || editorAspectRatio <= 0.0)
  {
    mitkThrow() << "Dynamic layout: the editor aspect ratio must be positive, not " << editorAspectRatio << ".";
  }
  ValidateBindings(Template(TemplateOf(options)), bindings);

  switch (TemplateOf(options))
  {
    case QmitkMxNDynamicTemplate::DatasetsByPlanes:
      return DatasetsByPlanes(bindings, std::get<QmitkMxNDatasetsByPlanesOptions>(options), widgetName, dataStorage);
    case QmitkMxNDynamicTemplate::OneViewPerDataset:
      return OneViewPerDataset(bindings, std::get<QmitkMxNOneViewPerDatasetOptions>(options), widgetName,
                               editorAspectRatio, dataStorage);
    case QmitkMxNDynamicTemplate::SharedBase:
      return SharedBase(bindings, std::get<QmitkMxNSharedBaseOptions>(options), widgetName, dataStorage);
    case QmitkMxNDynamicTemplate::FusionPair:
    default:
      return FusionPair(bindings, std::get<QmitkMxNFusionPairOptions>(options), widgetName, dataStorage);
  }
}
