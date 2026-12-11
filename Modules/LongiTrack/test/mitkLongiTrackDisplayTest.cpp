/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackPointSetInteraction.h>

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkCameraController.h>
#include <mitkDispatcher.h>
#include <mitkGeometry3D.h>
#include <mitkImageGenerator.h>
#include <mitkMouseMoveEvent.h>
#include <mitkMousePressEvent.h>
#include <mitkMouseReleaseEvent.h>
#include <mitkRenderingManager.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTransferFunctionProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkCamera.h>
#include <vtkRenderer.h>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QResizeEvent>
#include <QScopeGuard>

#include <cmath>
#include <fstream>
#include <set>

namespace
{
  using mitk::LongiTrack::CellNoticeKind;
  using mitk::LongiTrack::CellRole;
  using mitk::LongiTrack::CellView;

  /** Axial over sagittal and 3D, with volume rendering: every kind of cell, which most tests here need. */
  const mitk::LongiTrack::TrackingArrangement WithThreeD = { CellView::Axial, CellView::Sagittal, CellView::ThreeD, true };
  using mitk::LongiTrack::Column;
  using Mode = mitk::LongiTrack::PointSetInteraction::Mode;

  const QString WidgetName = "org.mitk.editors.longitrack";

  void Pump(int milliseconds = 50)
  {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
      QApplication::processEvents(QEventLoop::AllEvents, 10);
  }

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::ImageGenerator::GenerateGradientImage<short>(32, 32, 16, 1.0f, 1.0f, 2.0f);
    mitk::Point3D origin;
    origin[0] = 0.0;
    origin[1] = 0.0;
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);

    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(image);
    storage->Add(node);
    return node;
  }

  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  bool IsVisibleIn(const mitk::DataNode* node, const QString& windowId)
  {
    bool visible = false;
    node->GetBoolProperty("visible", visible, mitk::BaseRenderer::GetByName(windowId.toStdString()));
    return visible;
  }

  /** Renderer-specific "visible" of every node in every cell of the widget. */
  std::map<std::pair<std::string, const mitk::DataNode*>, std::optional<bool>> VisibilityState(
    const QmitkMxNMultiWidget& widget, const mitk::DataStorage* storage)
  {
    std::map<std::pair<std::string, const mitk::DataNode*>, std::optional<bool>> state;
    const auto nodes = storage->GetAll();

    for (const auto& descriptor : widget.ListWindowDescriptors())
    {
      const auto rendererName = descriptor.id.toStdString();
      for (const auto& node : *nodes)
      {
        std::optional<bool> visible;
        if (node->PropertyIsOwned("visible", rendererName, false))
        {
          bool value = false;
          node->GetBoolProperty("visible", value, mitk::BaseRenderer::GetByName(rendererName));
          visible = value;
        }
        state[{ rendererName, node }] = visible;
      }
    }

    return state;
  }

  /** Gives the nodes the layers a cell copies from the global ones when it first sees them: the segmentation under
   *  its image. The global layers put it over the image, as the Segmentation view does. */
  void CopyLayersWithTheSegmentationUnderItsImage(mitk::DataNode* image, mitk::DataNode* segmentation, const QString& windowId)
  {
    auto* renderer = mitk::BaseRenderer::GetByName(windowId.toStdString());
    image->SetIntProperty("layer", 8);
    segmentation->SetIntProperty("layer", 9);
    image->SetIntProperty("layer", 8, renderer);
    segmentation->SetIntProperty("layer", 1, renderer);
  }

  /** Fails unless each node lies over the one before it in the cell. */
  void CheckStacked(const QString& windowId, const std::vector<mitk::DataNode*>& stack)
  {
    auto* renderer = mitk::BaseRenderer::GetByName(windowId.toStdString());
    std::optional<int> below;

    for (const auto* node : stack)
    {
      int layer = 0;
      CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + ": " + node->GetName() + " has a layer",
        node->GetIntProperty("layer", layer, renderer));
      if (below.has_value())
        CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + ": " + node->GetName() + " lies over the node before it", layer > *below);
      below = layer;
    }
  }

  mitk::BaseRenderer* RendererOf(Column column, CellRole role)
  {
    return mitk::BaseRenderer::GetByName(mitk::LongiTrack::GetTrackingWindowId(WidgetName, column, role).toStdString());
  }

  std::vector<QString> GetWindowIdsOf(Column column)
  {
    std::vector<QString> ids;
    for (const auto role : { CellRole::Primary, CellRole::FirstSub, CellRole::SecondSub })
      ids.push_back(mitk::LongiTrack::GetTrackingWindowId(WidgetName, column, role));
    return ids;
  }

  constexpr const char* HIDDEN_BY_BINDING = "org.mitk.longitrack.binding.hidden";

  /** A node as a tool adds it under a case node: a helper object with a global "visible" true, as a Segmentation
   *  tool's preview. A bare node has no "visible" at all, which would read as hidden before any binding. */
  mitk::DataNode::Pointer MakeToolNode(const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetBoolProperty("helper object", true);
    node->SetVisibility(true);
    return node;
  }

  /** Complete before the Add: the cells decide in their own AddNodeEvent listener whether they leave a node alone. */
  mitk::DataNode::Pointer AddToolNode(mitk::DataStorage* storage, mitk::DataNode* parent, const std::string& name)
  {
    auto node = MakeToolNode(name);
    storage->Add(node, parent);
    return node;
  }

  /** The node owns a "visible" false and the binding's marker in the cell's own context, not just globally. */
  bool IsHiddenByBinding(const mitk::DataNode* node, const QString& windowId)
  {
    const auto context = windowId.toStdString();
    const auto* renderer = mitk::BaseRenderer::GetByName(context);
    bool visible = true;
    bool marked = false;

    return node->PropertyIsOwned("visible", context, false) && node->GetBoolProperty("visible", visible, renderer) && !visible &&
      node->PropertyIsOwned(HIDDEN_BY_BINDING, context, false) && node->GetBoolProperty(HIDDEN_BY_BINDING, marked, renderer) && marked;
  }

  /** The node owns neither a "visible" nor the binding's marker in the cell's own context. */
  bool IsLeftAlone(const mitk::DataNode* node, const QString& windowId)
  {
    const auto context = windowId.toStdString();
    return !node->PropertyIsOwned("visible", context, false) && !node->PropertyIsOwned(HIDDEN_BY_BINDING, context, false);
  }

  void CheckHiddenByBinding(const mitk::DataNode* node, const std::vector<QString>& windowIds)
  {
    for (const auto& id : windowIds)
      CPPUNIT_ASSERT_MESSAGE(node->GetName() + " is hidden by the binding in " + id.toStdString(), IsHiddenByBinding(node, id));
  }

  void CheckLeftAlone(const mitk::DataNode* node, const std::vector<QString>& windowIds)
  {
    for (const auto& id : windowIds)
      CPPUNIT_ASSERT_MESSAGE(node->GetName() + " is left alone in " + id.toStdString(), IsLeftAlone(node, id));
  }

  mitk::Point2D CentreOf(const mitk::BaseRenderer* renderer)
  {
    mitk::Point2D centre;
    centre[0] = renderer->GetSizeX() / 2.0;
    centre[1] = renderer->GetSizeY() / 2.0;
    return centre;
  }

  mitk::Point3D WorldAt(const mitk::BaseRenderer* renderer, const mitk::Point2D& position)
  {
    mitk::Point3D world;
    renderer->DisplayToWorld(position, world);
    return world;
  }

  void Send(mitk::BaseRenderer* renderer, mitk::InteractionEvent* event, bool* handled = nullptr)
  {
    const bool result = renderer->GetDispatcher()->ProcessEvent(event);
    if (nullptr != handled)
      *handled = result;
  }

  /** A left click as a render window delivers it: the pointer arrives, presses and releases.
   *  \return Whether an interactor took the press. */
  bool Click(mitk::BaseRenderer* renderer, const mitk::Point2D& position,
    mitk::InteractionEvent::ModifierKeys modifiers = mitk::InteractionEvent::NoKey)
  {
    using mitk::InteractionEvent;

    bool handled = false;
    Send(renderer, mitk::MouseMoveEvent::New(renderer, position, InteractionEvent::NoButton, modifiers));
    Send(renderer, mitk::MousePressEvent::New(renderer, position, InteractionEvent::LeftMouseButton, modifiers,
      InteractionEvent::LeftMouseButton), &handled);
    Send(renderer, mitk::MouseReleaseEvent::New(renderer, position, InteractionEvent::NoButton, modifiers,
      InteractionEvent::LeftMouseButton));
    Pump();
    return handled;
  }

  void Drag(mitk::BaseRenderer* renderer, const mitk::Point2D& from, const mitk::Point2D& to)
  {
    using mitk::InteractionEvent;

    Send(renderer, mitk::MouseMoveEvent::New(renderer, from, InteractionEvent::NoButton, InteractionEvent::NoKey));
    Send(renderer, mitk::MousePressEvent::New(renderer, from, InteractionEvent::LeftMouseButton, InteractionEvent::NoKey,
      InteractionEvent::LeftMouseButton));
    Send(renderer, mitk::MouseMoveEvent::New(renderer, to, InteractionEvent::LeftMouseButton, InteractionEvent::NoKey));
    Send(renderer, mitk::MouseReleaseEvent::New(renderer, to, InteractionEvent::NoButton, InteractionEvent::NoKey,
      InteractionEvent::LeftMouseButton));
    Pump();
  }
}

/** The tracking editor's layout, its binding to the active pair, and the jump to a lesion. */
class mitkLongiTrackDisplayTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackDisplayTestSuite);
  MITK_TEST(TrackingLayoutApplies);
  MITK_TEST(DeclaredLayoutIsTheGeneratedOne);
  MITK_TEST(TheDefaultArrangementHasNoThreeDCell);
  MITK_TEST(TheArrangementChoosesTheCells);
  MITK_TEST(OtherPlanesFollowAxialSagittalCoronal);
  MITK_TEST(SliceViewIsThePlaneOfTheStoredSlices);
  MITK_TEST(BindingShowsEachColumnItsTimepoint);
  MITK_TEST(PairSwitchFlipsTheBinding);
  MITK_TEST(PointSetsAreShownOnlyInTheirColumn);
  MITK_TEST(BindingStacksSegmentationAndPointsOverTheImage);
  MITK_TEST(ExplorationBindingStacksTheSegmentationOverTheImage);
  MITK_TEST(BindingLeavesGlobalPropertiesAndOtherEditorsAlone);
  MITK_TEST(BindingMustBeRepeatedAfterApplyLayout);
  MITK_TEST(BindingMustBeRepeatedForAReopenedEditor);
  MITK_TEST(JumpSetsEachColumnToItsOwnPoint);
  MITK_TEST(JumpCentresEachThreeDCellOnItsOwnPoint);
  MITK_TEST(ACrosshairOnlyJumpLeavesTheViewWhereItIs);
  MITK_TEST(TheFitAndTheCentringSurviveAResize);
  MITK_TEST(ACentringJumpKeepsTheSharedZoom);
  MITK_TEST(AColumnWithoutTargetIsZoomedInPlace);
  MITK_TEST(SelectionGroupsCarryTheTimepointLabel);
  MITK_TEST(UnbindingHidesTheCase);
  MITK_TEST(AToolNodeShowsOnlyInItsTimepointsColumn);
  MITK_TEST(AToolNodeFollowsItsTimepointOnAPairSwitch);
  MITK_TEST(ToolNodesOfAnUnshownTimepointAreHiddenEverywhere);
  MITK_TEST(AnyHelperOrHiddenPropertyMakesAToolNode);
  MITK_TEST(AGloballyHiddenToolNodeStaysOutOfTheOtherColumn);
  MITK_TEST(BindingKeepsAToolsOwnHiding);
  MITK_TEST(BindingLeavesOtherNodesUnderTheCaseToTheCells);
  MITK_TEST(AToolNodeAddedAfterBindingIsBoundByBindToolNodes);
  MITK_TEST(AToolNodeIsBoundFromWithinItsAdd);
  MITK_TEST(UnbindingHidesTheToolNodes);
  MITK_TEST(ExplorationShowsAToolNodeOnlyInItsTimepointsCell);
  MITK_TEST(ExplorationLayoutAppliesForTwoToSixTimepoints);
  MITK_TEST(DeclaredExplorationLayoutIsTheGeneratedOne);
  MITK_TEST(ExplorationJumpLeavesColumnsWithoutPointAlone);
  MITK_TEST(ThreeDCellsVolumeRenderTheirImage);
  MITK_TEST(VolumeRenderingIsSwitchedOffWithoutTheArrangement);
  MITK_TEST(PromptClickOnTheBaselineAddsALesion);
  MITK_TEST(PromptClickReachesPointSetsCreatedBeforeTheDisplay);
  MITK_TEST(ClicksAddNothingOutsideTheirMode);
  MITK_TEST(DraggingMovesAnEditablePointInEveryMode);
  MITK_TEST(ShiftClickSetsTheFocusedLesionsPoint);
  MITK_TEST(FocusMakesTheLesionTheActiveLabel);
  MITK_TEST(JumpTargetWithoutAPointIsTheLastEarlierPoint);
  MITK_TEST(JumpWithoutAPointFindsTheLesionInAScanOfTheSameFrame);
  MITK_TEST(JumpLeavesAColumnWhoseScanMissesTheTarget);
  MITK_TEST(CellNoticeBeforeTheStart);
  MITK_TEST(CellNoticeAfterTheChainEnds);
  MITK_TEST(CellNoticeNotPropagatedYet);
  MITK_TEST(CellNoticeBorrowsTheEarlierPoint);
  MITK_TEST(CellNoticeWithoutAPositionInTheScan);
  MITK_TEST(CellNoticeForAnOwnPointOutsideTheScan);
  MITK_TEST(NoCellNoticeForAnOwnPoint);
  MITK_TEST(CellNoticeAgreesWithTheJumpTarget);
  CPPUNIT_TEST_SUITE_END();

  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::vector<mitk::DataNode::Pointer> m_ImageNodes;
  mitk::DataNode::Pointer m_OtherNode;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::unique_ptr<QmitkMxNMultiWidget> m_Widget;

  /** A shown editor on the given storage, the fixture's without one. */
  std::unique_ptr<QmitkMxNMultiWidget> MakeWidget(const QString& name, const nlohmann::json& layout,
    mitk::DataStorage* storage = nullptr) const
  {
    auto widget = std::make_unique<QmitkMxNMultiWidget>(nullptr, Qt::WindowFlags(), name);
    widget->SetDataStorage(nullptr != storage ? storage : m_Storage.GetPointer());
    widget->InitializeMultiWidget();
    widget->ApplyLayout(layout);
    widget->resize(800, 600);
    widget->show();
    Pump();
    return widget;
  }

  /** A tracking display of its own over two scans of 256 mm in different frames, its 2D cells sized and fitted to
   *  their scans. The fit to a lesion then zooms in from the whole scan, and the centring is not clamped. */
  struct FitDisplay
  {
    /** Without a mask, the fit shows the 80 mm floor in the square cells. */
    static constexpr double FloorHalfHeight = 40.0;

    mitk::StandaloneDataStorage::Pointer Storage;
    std::vector<mitk::DataNode::Pointer> Images;
    std::unique_ptr<mitk::LongiTrack::Case> Case;
    std::unique_ptr<QmitkMxNMultiWidget> Widget;
    std::vector<mitk::LongiTrack::DisplayColumn> Columns;
  };

  /** The sub cells are 200 px wide and 'subCellHeight' px high; the primary cells are square. */
  FitDisplay MakeFitDisplay(int subCellHeight = 200) const
  {
    FitDisplay display;
    display.Storage = mitk::StandaloneDataStorage::New();
    for (const double originZ : { 0.0, 300.0 })
    {
      auto image = mitk::ImageGenerator::GenerateGradientImage<short>(128, 128, 32, 2.0f, 2.0f, 4.0f);
      image->GetGeometry()->SetOrigin(MakePoint(0.0, 0.0, originZ));
      auto node = mitk::DataNode::New();
      node->SetName("TP " + std::to_string(display.Images.size() + 1));
      node->SetData(image);
      display.Storage->Add(node);
      display.Images.push_back(node);
    }
    display.Case = mitk::LongiTrack::Case::Create(display.Storage, { display.Images[0], display.Images[1] }, "patient");

    const QString name = "fit";
    display.Widget = this->MakeWidget(name, mitk::LongiTrack::CreateTrackingLayout(name.toStdString()), display.Storage);
    display.Columns = mitk::LongiTrack::GetTrackingColumns(name, 0);
    mitk::LongiTrack::BindColumns(display.Widget.get(), *display.Case, display.Columns);

    // The minimal platform leaves the cells at 0x0.
    for (const auto& column : display.Columns)
    {
      for (const auto& id : column.CentredWindowIds)
      {
        const int height = id == column.CrosshairWindowId ? 200 : subCellHeight;
        auto* renderWindow = display.Widget->GetRenderWindowWidget(id)->GetRenderWindow();
        renderWindow->GetVtkRenderWindow()->SetSize(200, height);
        renderWindow->GetRenderer()->Resize(200, height);
        renderWindow->GetRenderer()->PrepareRender();
      }
      mitk::LongiTrack::ReinitColumn(display.Widget.get(), column);
    }
    Pump();
    return display;
  }

  void Bind(std::size_t pair, const std::vector<mitk::DataNode*>& baselineExtras = {}, const std::vector<mitk::DataNode*>& followupExtras = {})
  {
    auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, pair, WithThreeD);
    columns[0].ExtraNodes = baselineExtras;
    columns[1].ExtraNodes = followupExtras;
    mitk::LongiTrack::BindColumns(m_Widget.get(), *m_Case, columns);
  }

  /** As the plugin's AddNodeEvent listener does, for pair 0. */
  void BindToolNodesOfFirstPair(const mitk::DataNode*)
  {
    mitk::LongiTrack::BindToolNodes(*m_Case, mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD));
  }

  /** As the tracking view binds a pair: with the point sets, each column fitted to its timepoint. */
  void BindWithPoints(std::size_t pair, const mitk::LongiTrack::PointSetInteraction& points)
  {
    this->Bind(pair, points.GetNodes(Column::Baseline), points.GetNodes(Column::Followup));
    for (const auto& column : mitk::LongiTrack::GetTrackingColumns(WidgetName, pair, WithThreeD))
      mitk::LongiTrack::ReinitColumn(m_Widget.get(), column);
    Pump();
  }

  void CheckColumnShows(Column column, std::size_t timepoint)
  {
    for (const auto role : { CellRole::Primary, CellRole::FirstSub, CellRole::SecondSub })
    {
      const auto id = mitk::LongiTrack::GetTrackingWindowId(WidgetName, column, role);
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(id.toStdString() + " image of TP" + std::to_string(tp + 1),
          tp == timepoint, IsVisibleIn(m_Case->GetImageNode(tp), id));
        CPPUNIT_ASSERT_EQUAL_MESSAGE(id.toStdString() + " segmentation of TP" + std::to_string(tp + 1),
          tp == timepoint, IsVisibleIn(m_Case->GetSegmentationNode(tp), id));
      }
      CPPUNIT_ASSERT_MESSAGE("unrelated data stays out of " + id.toStdString(), !IsVisibleIn(m_OtherNode, id));
    }
  }

public:
  void setUp() override
  {
    EnsureQApplication();
    m_Storage = mitk::StandaloneDataStorage::New();
    m_ImageNodes = { AddImage(m_Storage, "TP A", 0.0), AddImage(m_Storage, "TP B", 100.0), AddImage(m_Storage, "TP C", 200.0) };
    m_OtherNode = AddImage(m_Storage, "unrelated", 0.0);
    m_Case = mitk::LongiTrack::Case::Create(m_Storage, { m_ImageNodes[0], m_ImageNodes[1], m_ImageNodes[2] }, "patient");
    m_Widget = this->MakeWidget(WidgetName, mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), WithThreeD));
  }

  void tearDown() override
  {
    m_Widget.reset();
    m_Case.reset();
    m_OtherNode = nullptr;
    m_ImageNodes.clear();
    m_Storage = nullptr;
  }

  void TrackingLayoutApplies()
  {
    const auto descriptors = m_Widget->ListWindowDescriptors();
    CPPUNIT_ASSERT_EQUAL(std::size_t(6), descriptors.size());

    const std::vector<std::pair<QString, QString>> expected = {
      { "bl_primary", "Baseline primary" }, { "bl_sub1", "Baseline lower left" }, { "bl_sub2", "Baseline lower right" },
      { "fu_primary", "Follow-up primary" }, { "fu_sub1", "Follow-up lower left" }, { "fu_sub2", "Follow-up lower right" }
    };

    for (std::size_t i = 0; i < expected.size(); ++i)
    {
      CPPUNIT_ASSERT_EQUAL((WidgetName + "__" + expected[i].first).toStdString(), descriptors[i].id.toStdString());
      CPPUNIT_ASSERT_EQUAL(expected[i].second.toStdString(), descriptors[i].displayName.toStdString());
    }

    const auto blAxial = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Baseline, CellRole::Primary);
    const auto blSagittal = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Baseline, CellRole::FirstSub);
    const auto bl3d = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Baseline, CellRole::SecondSub);
    const auto fuAxial = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Followup, CellRole::Primary);

    CPPUNIT_ASSERT(QmitkMxNMultiWidget::RenderMode::ThreeD == m_Widget->GetRenderMode(bl3d));
    CPPUNIT_ASSERT_EQUAL(std::string("bl"), m_Widget->GetSyncLink(blAxial, QmitkMxNSyncDimension::Crosshair).value().group);
    CPPUNIT_ASSERT_EQUAL(std::string("bl"), m_Widget->GetSyncLink(blSagittal, QmitkMxNSyncDimension::Crosshair).value().group);
    CPPUNIT_ASSERT_EQUAL(std::string("fu"), m_Widget->GetSyncLink(fuAxial, QmitkMxNSyncDimension::Crosshair).value().group);
    // A click moves the cut point of its slice group, so each column's cells share one.
    CPPUNIT_ASSERT_EQUAL(std::string("bl"), m_Widget->GetSyncLink(blAxial, QmitkMxNSyncDimension::Slice).value().group);
    CPPUNIT_ASSERT_EQUAL(std::string("bl"), m_Widget->GetSyncLink(blSagittal, QmitkMxNSyncDimension::Slice).value().group);
    CPPUNIT_ASSERT_EQUAL(std::string("fu"), m_Widget->GetSyncLink(fuAxial, QmitkMxNSyncDimension::Slice).value().group);
    CPPUNIT_ASSERT(!m_Widget->GetSyncLink(bl3d, QmitkMxNSyncDimension::Slice).has_value());
    // Zoom is shared by every 2D cell: within a column and across the timepoints.
    for (const auto& id : { blAxial, blSagittal, fuAxial })
      CPPUNIT_ASSERT_EQUAL(std::string("all2d"), m_Widget->GetSyncLink(id, QmitkMxNSyncDimension::Zoom).value().group);
    CPPUNIT_ASSERT_EQUAL(std::string("3d"), m_Widget->GetSyncLink(bl3d, QmitkMxNSyncDimension::Zoom).value().group);
    CPPUNIT_ASSERT_EQUAL(std::string("all2d"), m_Widget->GetSyncLink(fuAxial, QmitkMxNSyncDimension::Windowing).value().group);

    // Not linked: MxN pans in each plane's own coordinates, which differ between axial and sagittal.
    CPPUNIT_ASSERT(!m_Widget->GetSyncLink(blAxial, QmitkMxNSyncDimension::Pan).has_value());
  }

  void DeclaredLayoutIsTheGeneratedOne()
  {
    CPPUNIT_ASSERT_MESSAGE("The test needs the plugin's resource directory as last argument", !globalCmdLineArgs.empty());
    const QDir resources(QString::fromStdString(globalCmdLineArgs.back()));
    QFile file(resources.filePath("LongiTrackTracking.json"));

    const auto generated = mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString());
    CPPUNIT_ASSERT_MESSAGE("Missing declared layout; it should be:\n" + generated.dump(2), file.open(QIODevice::ReadOnly));

    const auto declared = nlohmann::json::parse(file.readAll().toStdString());
    CPPUNIT_ASSERT_MESSAGE("The declared layout differs from the generated one:\n" + generated.dump(2), declared == generated);
  }

  void TheDefaultArrangementHasNoThreeDCell()
  {
    const mitk::LongiTrack::TrackingArrangement arrangement;
    for (const auto role : { CellRole::Primary, CellRole::FirstSub, CellRole::SecondSub })
      CPPUNIT_ASSERT(CellView::ThreeD != arrangement.GetView(role));

    CPPUNIT_ASSERT(CellView::Coronal == arrangement.SecondSub);
    CPPUNIT_ASSERT(!arrangement.VolumeRendering);
  }

  void TheArrangementChoosesTheCells()
  {
    const mitk::LongiTrack::TrackingArrangement coronal = { CellView::Coronal, CellView::Axial, CellView::ThreeD, false };
    CPPUNIT_ASSERT(mitk::LongiTrack::ShowsTrackingLayout(*m_Widget, WithThreeD));
    CPPUNIT_ASSERT(!mitk::LongiTrack::ShowsTrackingLayout(*m_Widget, coronal));

    m_Widget->ApplyLayout(mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), coronal));
    Pump();
    CPPUNIT_ASSERT(mitk::LongiTrack::ShowsTrackingLayout(*m_Widget, coronal));

    const auto primary = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Followup, CellRole::Primary);
    const auto descriptors = m_Widget->ListWindowDescriptors();
    const auto descriptor = std::find_if(descriptors.begin(), descriptors.end(), [&](const auto& candidate) { return candidate.id == primary; });
    CPPUNIT_ASSERT(descriptors.end() != descriptor);
    CPPUNIT_ASSERT_EQUAL(std::string("coronal"), descriptor->viewDirection.toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("Follow-up primary"), descriptor->displayName.toStdString());

    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, coronal);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), columns[0].WindowIds.size());
    CPPUNIT_ASSERT_MESSAGE("a jump centres the 2D cells only", 2 == columns[0].CentredWindowIds.size());
    CPPUNIT_ASSERT(primary == columns[1].CrosshairWindowId);

    const mitk::LongiTrack::TrackingArrangement threeDPrimary = { CellView::ThreeD, CellView::Axial, CellView::Sagittal, false };
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), threeDPrimary), mitk::LongiTrack::Exception);
  }

  void OtherPlanesFollowAxialSagittalCoronal()
  {
    using Planes = std::array<CellView, 2>;
    CPPUNIT_ASSERT(Planes({ CellView::Sagittal, CellView::Coronal }) == mitk::LongiTrack::GetOtherPlanes(CellView::Axial));
    CPPUNIT_ASSERT(Planes({ CellView::Axial, CellView::Coronal }) == mitk::LongiTrack::GetOtherPlanes(CellView::Sagittal));
    CPPUNIT_ASSERT(Planes({ CellView::Axial, CellView::Sagittal }) == mitk::LongiTrack::GetOtherPlanes(CellView::Coronal));
  }

  void SliceViewIsThePlaneOfTheStoredSlices()
  {
    // Columns are the index axes in world coordinates; the third one stacks the slices.
    const auto viewOf = [](const std::array<std::array<double, 3>, 3>& columns)
      {
        mitk::AffineTransform3D::MatrixType matrix;
        for (unsigned int column = 0; column < 3; ++column)
          for (unsigned int row = 0; row < 3; ++row)
            matrix(row, column) = columns[column][row];

        auto transform = mitk::AffineTransform3D::New();
        transform->SetMatrix(matrix);
        auto geometry = mitk::Geometry3D::New();
        geometry->SetIndexToWorldTransform(transform);
        return mitk::LongiTrack::GetSliceView(*geometry);
      };

    CPPUNIT_ASSERT(CellView::Axial == viewOf({ { { 0.8, 0, 0 }, { 0, 0.8, 0 }, { 0, 0, 0.4 } } }));
    CPPUNIT_ASSERT(CellView::Coronal == viewOf({ { { 0.7, 0, 0 }, { 0, 0, -0.7 }, { 0, 3.0, 0 } } }));
    CPPUNIT_ASSERT(CellView::Sagittal == viewOf({ { { 0, 0.7, 0 }, { 0, 0, -0.7 }, { 2.0, 0.1, 0 } } }));
  }

  void BindingShowsEachColumnItsTimepoint()
  {
    this->Bind(0);
    this->CheckColumnShows(Column::Baseline, 0);
    this->CheckColumnShows(Column::Followup, 1);
  }

  void PairSwitchFlipsTheBinding()
  {
    this->Bind(0);
    this->Bind(1);
    this->CheckColumnShows(Column::Baseline, 1);
    this->CheckColumnShows(Column::Followup, 2);
  }

  void PointSetsAreShownOnlyInTheirColumn()
  {
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    this->Bind(0, points.GetNodes(Column::Baseline), points.GetNodes(Column::Followup));

    for (const auto role : { CellRole::Primary, CellRole::FirstSub })
    {
      const auto bl = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Baseline, role);
      const auto fu = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Followup, role);

      for (auto* node : points.GetNodes(Column::Baseline))
      {
        CPPUNIT_ASSERT(IsVisibleIn(node, bl));
        CPPUNIT_ASSERT(!IsVisibleIn(node, fu));
      }
      for (auto* node : points.GetNodes(Column::Followup))
      {
        CPPUNIT_ASSERT(!IsVisibleIn(node, bl));
        CPPUNIT_ASSERT(IsVisibleIn(node, fu));
      }
    }

    for (auto* node : points.GetNodes(Column::Baseline))
    {
      bool visible = true;
      CPPUNIT_ASSERT(node->GetBoolProperty("visible", visible) && !visible);
    }
  }

  /** A cell keeps the layer it copied when it first saw a node; global layers changed later do not reach it. */
  void BindingStacksSegmentationAndPointsOverTheImage()
  {
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 1, WithThreeD);

    for (const auto& column : columns)
    {
      for (const auto& id : column.WindowIds)
        CopyLayersWithTheSegmentationUnderItsImage(m_Case->GetImageNode(column.Timepoint), m_Case->GetSegmentationNode(column.Timepoint), id);
    }

    this->Bind(1, points.GetNodes(Column::Baseline), points.GetNodes(Column::Followup));

    // Moved in the Data Manager after the binding.
    for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
    {
      m_Case->GetImageNode(timepoint)->SetIntProperty("layer", 30);
      m_Case->GetSegmentationNode(timepoint)->SetIntProperty("layer", 0);
    }

    for (const auto column : { Column::Baseline, Column::Followup })
    {
      const auto& displayColumn = columns[Column::Baseline == column ? 0 : 1];
      std::vector<mitk::DataNode*> stack = {
        m_Case->GetImageNode(displayColumn.Timepoint), m_Case->GetSegmentationNode(displayColumn.Timepoint) };
      const auto pointSets = points.GetNodes(column);
      stack.insert(stack.end(), pointSets.begin(), pointSets.end());

      for (const auto& id : displayColumn.WindowIds)
        CheckStacked(id, stack);
    }
  }

  void ExplorationBindingStacksTheSegmentationOverTheImage()
  {
    const QString name = "org.mitk.editors.longitrack.exploration";
    const auto widget = this->MakeWidget(name, mitk::LongiTrack::CreateExplorationLayout(name.toStdString(), 3));
    const auto columns = mitk::LongiTrack::GetExplorationColumns(name, 3);

    for (const auto& column : columns)
    {
      for (const auto& id : column.WindowIds)
        CopyLayersWithTheSegmentationUnderItsImage(m_Case->GetImageNode(column.Timepoint), m_Case->GetSegmentationNode(column.Timepoint), id);
    }

    mitk::LongiTrack::BindColumns(widget.get(), *m_Case, columns);

    for (const auto& column : columns)
    {
      for (const auto& id : column.WindowIds)
        CheckStacked(id, { m_Case->GetImageNode(column.Timepoint), m_Case->GetSegmentationNode(column.Timepoint) });
    }
  }

  void BindingLeavesGlobalPropertiesAndOtherEditorsAlone()
  {
    const auto stock = this->MakeWidget("mxn", {
      { "version", "3.0" },
      { "root", { { "type", "split" }, { "orientation", "horizontal" }, { "children", {
        { { "type", "window" }, { "id", "mxn__left" }, { "view_direction", "axial" }, { "links", { { "selection", "main" }, { "time", "global" } } } },
        { { "type", "window" }, { "id", "mxn__right" }, { "view_direction", "sagittal" }, { "links", { { "selection", "main" }, { "time", "global" } } } }
      } } } }
    });

    const auto toolNode = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");

    std::map<const mitk::DataNode*, bool> globalVisible;
    for (const auto* node : m_Case->GetNodes())
    {
      bool visible = false;
      node->GetBoolProperty("visible", visible);
      globalVisible[node] = visible;
    }

    // The tool node is not among the case's nodes.
    bool toolNodeVisible = false;
    toolNode->GetBoolProperty("visible", toolNodeVisible);
    const auto stockBefore = VisibilityState(*stock, m_Storage);

    this->Bind(0);
    this->Bind(1);

    for (const auto* node : m_Case->GetNodes())
    {
      bool visible = false;
      node->GetBoolProperty("visible", visible);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("global visibility of " + node->GetName(), globalVisible[node], visible);
    }
    bool visible = false;
    toolNode->GetBoolProperty("visible", visible);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("global visibility of the tool node", toolNodeVisible, visible);
    CPPUNIT_ASSERT_MESSAGE("no global marker on the tool node", !toolNode->PropertyIsOwned(HIDDEN_BY_BINDING));
    CPPUNIT_ASSERT_MESSAGE("the stock editor's cells are untouched", stockBefore == VisibilityState(*stock, m_Storage));
  }

  void BindingMustBeRepeatedAfterApplyLayout()
  {
    const auto toolNode = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    this->Bind(0);
    m_Widget->ApplyLayout(mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), WithThreeD));
    Pump();

    const auto blAxial = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Baseline, CellRole::Primary);
    CPPUNIT_ASSERT_MESSAGE("rebuilt cells forget the binding", !IsVisibleIn(m_Case->GetImageNode(0), blAxial));
    CheckLeftAlone(toolNode, GetWindowIdsOf(Column::Baseline));

    this->Bind(0);
    this->CheckColumnShows(Column::Baseline, 0);
    this->CheckColumnShows(Column::Followup, 1);
    CheckHiddenByBinding(toolNode, GetWindowIdsOf(Column::Baseline));
  }

  void BindingMustBeRepeatedForAReopenedEditor()
  {
    this->Bind(0);
    m_Widget.reset();
    m_Widget = this->MakeWidget(WidgetName, mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), WithThreeD));

    this->Bind(0);
    this->CheckColumnShows(Column::Baseline, 0);
    this->CheckColumnShows(Column::Followup, 1);
  }

  void JumpSetsEachColumnToItsOwnPoint()
  {
    this->Bind(0);
    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD);
    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_Widget.get(), column);
    Pump();

    // One lesion, at a different place on each timepoint.
    const std::array<mitk::Point3D, 2> points = { MakePoint(10.0, 20.0, 8.0), MakePoint(14.0, 9.0, 118.0) };

    for (std::size_t i = 0; i < 2; ++i)
      mitk::LongiTrack::JumpColumn(m_Widget.get(), columns[i], points[i]);
    Pump();

    for (std::size_t i = 0; i < 2; ++i)
    {
      for (const auto& windowId : columns[i].CentredWindowIds)
      {
        auto* renderer = mitk::BaseRenderer::GetByName(windowId.toStdString());
        const auto* plane = renderer->GetCurrentWorldPlaneGeometry();
        CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + " shows the plane through the point", plane->Distance(points[i]) < 1.01);

        const auto crosshair = m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, windowId);
        CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + " has its crosshair on the point", crosshair.EuclideanDistanceTo(points[i]) < 1.01);

        mitk::Point2D expected;
        plane->Map(points[i], expected);
        const auto camera = renderer->GetCameraController()->GetCameraPositionOnPlane();
        CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + " is centred on the point", expected.EuclideanDistanceTo(camera) < 1e-3);
      }
    }
  }

  void ACrosshairOnlyJumpLeavesTheViewWhereItIs()
  {
    this->Bind(0);
    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD);
    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_Widget.get(), column);
    Pump();

    const auto& windowId = columns[0].CrosshairWindowId;
    auto* renderer = mitk::BaseRenderer::GetByName(windowId.toStdString());
    const auto cameraBefore = renderer->GetCameraController()->GetCameraPositionOnPlane();

    const auto point = MakePoint(10.0, 20.0, 8.0);
    mitk::LongiTrack::JumpColumn(m_Widget.get(), columns[0], point, mitk::LongiTrack::JumpMode::CrosshairOnly);
    Pump();

    CPPUNIT_ASSERT(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, windowId).EuclideanDistanceTo(point) < 1.01);
    CPPUNIT_ASSERT_MESSAGE("the camera stays", cameraBefore.EuclideanDistanceTo(renderer->GetCameraController()->GetCameraPositionOnPlane()) < 1e-6);
  }

  /** MxN keeps each cell's zoom and pan as values of its groups and shows them again whenever a cell is resized. */
  void TheFitAndTheCentringSurviveAResize()
  {
    const auto display = this->MakeFitDisplay();
    const std::array<mitk::Point3D, 2> targets = { MakePoint(60.0, 180.0, 40.0), MakePoint(200.0, 60.0, 340.0) };
    const auto lesion = display.Case->Prompt(0, targets[0]);
    display.Case->ApplyPropagation(0, { { lesion, targets[1] } });

    mitk::LongiTrack::JumpToLesion(display.Widget.get(), *display.Case, display.Columns, lesion);
    Pump();

    const auto check = [&display, &targets](const std::string& when)
    {
      for (std::size_t i = 0; i < display.Columns.size(); ++i)
      {
        for (const auto& id : display.Columns[i].CentredWindowIds)
        {
          auto* renderer = mitk::BaseRenderer::GetByName(id.toStdString());
          const auto message = id.toStdString() + " " + when;

          CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(message + " is fitted", FitDisplay::FloorHalfHeight,
            renderer->GetVtkRenderer()->GetActiveCamera()->GetParallelScale(), 1e-6);

          mitk::Point2D expected;
          renderer->GetCurrentWorldPlaneGeometry()->Map(targets[i], expected);
          CPPUNIT_ASSERT_MESSAGE(message + " is centred",
            expected.EuclideanDistanceTo(renderer->GetCameraController()->GetCameraPositionOnPlane()) < 1e-3);
        }
      }
    };

    check("after the jump");

    auto* window = display.Widget->GetRenderWindowWidget(display.Columns[1].CrosshairWindowId)->GetRenderWindow();
    QResizeEvent resize(window->size(), window->size());
    QCoreApplication::sendEvent(window, &resize);
    Pump();

    check("after a resize");
  }

  /** A cell at its zoom-out limit shows less than the shared zoom; centring it must not lower the zoom of all. */
  void ACentringJumpKeepsTheSharedZoom()
  {
    const auto display = this->MakeFitDisplay(100);

    double sharedHalfHeight = 0.0;
    for (const auto& column : display.Columns)
    {
      for (const auto& id : column.CentredWindowIds)
      {
        const auto projection = display.Widget->GetCameraProjection(id);
        CPPUNIT_ASSERT(projection.has_value());
        if (0.0 == sharedHalfHeight)
          sharedHalfHeight = projection->requestedHalfHeight;

        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(id.toStdString() + " shares the zoom", sharedHalfHeight, projection->requestedHalfHeight, 1e-6);
        CPPUNIT_ASSERT_MESSAGE(id.toStdString() + ": a sub cell stands at its limit",
          id == column.CrosshairWindowId || projection->zoomLimited);
      }
    }

    mitk::LongiTrack::JumpColumn(display.Widget.get(), display.Columns[0], MakePoint(60.0, 180.0, 40.0));
    Pump();

    for (const auto& column : display.Columns)
    {
      for (const auto& id : column.CentredWindowIds)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(id.toStdString() + " keeps the shared zoom", sharedHalfHeight,
          display.Widget->GetCameraProjection(id)->requestedHalfHeight, 1e-6);
      }

      auto* primary = mitk::BaseRenderer::GetByName(column.CrosshairWindowId.toStdString());
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(column.CrosshairWindowId.toStdString() + " still shows it", sharedHalfHeight,
        primary->GetVtkRenderer()->GetActiveCamera()->GetParallelScale(), 1e-6);
    }
  }

  void AColumnWithoutTargetIsZoomedInPlace()
  {
    const auto display = this->MakeFitDisplay();
    const auto lesion = display.Case->Prompt(0, MakePoint(60.0, 180.0, 40.0));

    std::map<QString, mitk::Point2D> before;
    for (const auto& id : display.Columns[1].CentredWindowIds)
      before[id] = mitk::BaseRenderer::GetByName(id.toStdString())->GetCameraController()->GetCameraPositionOnPlane();

    mitk::LongiTrack::JumpToLesion(display.Widget.get(), *display.Case, display.Columns, lesion);
    Pump();

    for (const auto& id : display.Columns[1].CentredWindowIds)
    {
      auto* renderer = mitk::BaseRenderer::GetByName(id.toStdString());
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(id.toStdString() + " has the baseline's height", FitDisplay::FloorHalfHeight,
        renderer->GetVtkRenderer()->GetActiveCamera()->GetParallelScale(), 1e-6);
      CPPUNIT_ASSERT_MESSAGE(id.toStdString() + " stays where it is",
        before[id].EuclideanDistanceTo(renderer->GetCameraController()->GetCameraPositionOnPlane()) < 1e-6);
    }
  }

  void JumpCentresEachThreeDCellOnItsOwnPoint()
  {
    this->Bind(0);
    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD);
    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_Widget.get(), column);
    Pump();

    const std::array<mitk::Point3D, 2> points = { MakePoint(10.0, 20.0, 8.0), MakePoint(14.0, 9.0, 118.0) };
    const std::array<vtkCamera*, 2> cameras = {
      RendererOf(Column::Baseline, CellRole::SecondSub)->GetVtkRenderer()->GetActiveCamera(),
      RendererOf(Column::Followup, CellRole::SecondSub)->GetVtkRenderer()->GetActiveCamera()
    };

    std::array<mitk::Vector3D, 2> directions;
    std::array<double, 2> distances;
    for (std::size_t i = 0; i < 2; ++i)
    {
      cameras[i]->GetDirectionOfProjection(directions[i].GetDataPointer());
      distances[i] = cameras[i]->GetDistance();
    }

    for (std::size_t i = 0; i < 2; ++i)
      mitk::LongiTrack::JumpColumn(m_Widget.get(), columns[i], points[i]);
    Pump();

    for (std::size_t i = 0; i < 2; ++i)
    {
      mitk::Point3D focalPoint;
      cameras[i]->GetFocalPoint(focalPoint.GetDataPointer());
      CPPUNIT_ASSERT_MESSAGE("the 3D cell of column " + std::to_string(i) + " is centred on its point",
        focalPoint.EuclideanDistanceTo(points[i]) < 1e-6);

      mitk::Vector3D direction;
      cameras[i]->GetDirectionOfProjection(direction.GetDataPointer());
      CPPUNIT_ASSERT_MESSAGE("the orientation is kept", (direction - directions[i]).GetNorm() < 1e-6);
      CPPUNIT_ASSERT_MESSAGE("the zoom is kept", std::abs(cameras[i]->GetDistance() - distances[i]) < 1e-6);
    }
  }

  void ExplorationLayoutAppliesForTwoToSixTimepoints()
  {
    const QString name = "org.mitk.editors.longitrack.exploration";
    const std::map<std::size_t, std::vector<std::size_t>> rowsFor = {
      { 2, { 2 } }, { 3, { 3 } }, { 4, { 4 } }, { 5, { 3, 2 } }, { 6, { 3, 3 } }
    };

    for (const auto& [numberOfTimepoints, rows] : rowsFor)
    {
      const auto layout = mitk::LongiTrack::CreateExplorationLayout(name.toStdString(), numberOfTimepoints);
      const auto& root = layout["root"];
      const auto label = std::to_string(numberOfTimepoints) + " timepoints";

      if (1 == rows.size())
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(label, rows.front(), root["children"].size());
      }
      else
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(label, std::string("vertical"), root["orientation"].get<std::string>());
        for (std::size_t row = 0; row < rows.size(); ++row)
          CPPUNIT_ASSERT_EQUAL_MESSAGE(label, rows[row], root["children"][row]["children"].size());
      }

      const auto widget = this->MakeWidget(name, layout);
      const auto descriptors = widget->ListWindowDescriptors();
      CPPUNIT_ASSERT_EQUAL_MESSAGE(label, numberOfTimepoints, descriptors.size());

      for (std::size_t timepoint = 0; timepoint < numberOfTimepoints; ++timepoint)
      {
        const auto id = mitk::LongiTrack::GetExplorationWindowId(name, timepoint);
        const auto group = "tp" + std::to_string(timepoint + 1);
        CPPUNIT_ASSERT_EQUAL(id.toStdString(), descriptors[timepoint].id.toStdString());
        CPPUNIT_ASSERT_EQUAL("TP" + std::to_string(timepoint + 1) + " axial", descriptors[timepoint].displayName.toStdString());
        CPPUNIT_ASSERT_EQUAL(group, widget->GetSyncLink(id, QmitkMxNSyncDimension::Crosshair).value().group);
        CPPUNIT_ASSERT_EQUAL(group, widget->GetSyncLink(id, QmitkMxNSyncDimension::Slice).value().group);
        CPPUNIT_ASSERT_EQUAL(std::string("all"), widget->GetSyncLink(id, QmitkMxNSyncDimension::Zoom).value().group);
        CPPUNIT_ASSERT_EQUAL(std::string("all"), widget->GetSyncLink(id, QmitkMxNSyncDimension::Windowing).value().group);
        CPPUNIT_ASSERT(!widget->GetSyncLink(id, QmitkMxNSyncDimension::Pan).has_value());
      }
    }
  }

  void DeclaredExplorationLayoutIsTheGeneratedOne()
  {
    CPPUNIT_ASSERT_MESSAGE("The test needs the plugin's resource directory as last argument", !globalCmdLineArgs.empty());
    const QDir resources(QString::fromStdString(globalCmdLineArgs.back()));
    QFile file(resources.filePath("LongiTrackExploration.json"));

    const auto generated = mitk::LongiTrack::CreateExplorationLayout("org.mitk.editors.longitrack.exploration", 2);
    CPPUNIT_ASSERT_MESSAGE("Missing declared layout; it should be:\n" + generated.dump(2), file.open(QIODevice::ReadOnly));

    const auto declared = nlohmann::json::parse(file.readAll().toStdString());
    CPPUNIT_ASSERT_MESSAGE("The declared layout differs from the generated one:\n" + generated.dump(2), declared == generated);
  }

  void ExplorationJumpLeavesColumnsWithoutPointAlone()
  {
    const QString name = "org.mitk.editors.longitrack.exploration";
    const auto widget = this->MakeWidget(name, mitk::LongiTrack::CreateExplorationLayout(name.toStdString(), 3));
    const auto columns = mitk::LongiTrack::GetExplorationColumns(name, 3);
    mitk::LongiTrack::BindColumns(widget.get(), *m_Case, columns);
    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(widget.get(), column);
    Pump();

    // A lesion on TP1 and TP2 only.
    const auto lesion = m_Case->Prompt(0, MakePoint(10.0, 20.0, 8.0));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(14.0, 9.0, 118.0) } });

    const auto untouched = widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[2].CrosshairWindowId);
    mitk::LongiTrack::JumpToLesion(widget.get(), *m_Case, columns, lesion);
    Pump();

    CPPUNIT_ASSERT(widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[0].CrosshairWindowId).EuclideanDistanceTo(MakePoint(10.0, 20.0, 8.0)) < 1.01);
    CPPUNIT_ASSERT(widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[1].CrosshairWindowId).EuclideanDistanceTo(MakePoint(14.0, 9.0, 118.0)) < 1.01);
    CPPUNIT_ASSERT_MESSAGE("TP3 has no point, so it stays where it was",
      widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[2].CrosshairWindowId).EuclideanDistanceTo(untouched) < 1e-6);
  }

  void UnbindingHidesTheCase()
  {
    this->Bind(0);
    mitk::LongiTrack::UnbindColumns(*m_Case, mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD));

    for (const auto column : { Column::Baseline, Column::Followup })
    {
      const auto id = mitk::LongiTrack::GetTrackingWindowId(WidgetName, column, CellRole::Primary);
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
      {
        CPPUNIT_ASSERT(!IsVisibleIn(m_Case->GetImageNode(tp), id));
        CPPUNIT_ASSERT(!IsVisibleIn(m_Case->GetSegmentationNode(tp), id));
      }
    }
  }

  void AToolNodeShowsOnlyInItsTimepointsColumn()
  {
    const auto preview = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    const auto contour = AddToolNode(m_Storage, m_Case->GetSegmentationNode(1), "contour");
    this->Bind(0);

    for (const auto* node : { preview.GetPointer(), contour.GetPointer() })
    {
      CheckHiddenByBinding(node, GetWindowIdsOf(Column::Baseline));
      CheckLeftAlone(node, GetWindowIdsOf(Column::Followup));
    }
  }

  void AToolNodeFollowsItsTimepointOnAPairSwitch()
  {
    const auto node = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    this->Bind(0);
    this->Bind(1);

    CheckLeftAlone(node, GetWindowIdsOf(Column::Baseline));
    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Followup));
  }

  void ToolNodesOfAnUnshownTimepointAreHiddenEverywhere()
  {
    const auto node = AddToolNode(m_Storage, m_Case->GetImageNode(2), "preview");
    this->Bind(0);

    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Baseline));
    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Followup));
  }

  /** The cells leave a node alone if it has either property at all, whatever its value. */
  void AnyHelperOrHiddenPropertyMakesAToolNode()
  {
    auto onlyHidden = mitk::DataNode::New();
    onlyHidden->SetName("only hidden object");
    onlyHidden->SetBoolProperty("hidden object", true);
    onlyHidden->SetVisibility(true);

    auto helperFalse = mitk::DataNode::New();
    helperFalse->SetName("helper object false");
    helperFalse->SetBoolProperty("helper object", false);
    helperFalse->SetVisibility(true);

    for (auto* node : { onlyHidden.GetPointer(), helperFalse.GetPointer() })
      m_Storage->Add(node, m_Case->GetImageNode(1));

    this->Bind(0);

    CheckHiddenByBinding(onlyHidden, GetWindowIdsOf(Column::Baseline));
    CheckHiddenByBinding(helperFalse, GetWindowIdsOf(Column::Baseline));
  }

  /** A global "visible" false is no hiding of a tool's own in a cell: the tool shows the node again through it. */
  void AGloballyHiddenToolNodeStaysOutOfTheOtherColumn()
  {
    auto node = MakeToolNode("preview");
    node->SetVisibility(false);
    m_Storage->Add(node, m_Case->GetImageNode(1));
    this->Bind(0);

    node->SetVisibility(true);
    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Baseline));
  }

  /** nnInteractive hides its prompts in the 3D windows before it adds them. */
  void BindingKeepsAToolsOwnHiding()
  {
    const auto threeD = mitk::LongiTrack::GetTrackingWindowId(WidgetName, Column::Followup, CellRole::SecondSub);
    auto node = MakeToolNode("prompt");
    node->SetVisibility(false, mitk::BaseRenderer::GetByName(threeD.toStdString()));
    m_Storage->Add(node, m_Case->GetImageNode(1));

    for (const std::size_t pair : std::array<std::size_t, 3>{ 0, 1, 0 })
    {
      this->Bind(pair);

      const auto context = threeD.toStdString();
      const auto label = "after binding pair " + std::to_string(pair) + ": ";
      bool visible = true;
      CPPUNIT_ASSERT_MESSAGE(label + "the tool's own hiding stays", node->PropertyIsOwned("visible", context, false) &&
        node->GetBoolProperty("visible", visible, mitk::BaseRenderer::GetByName(context)) && !visible);
      CPPUNIT_ASSERT_MESSAGE(label + "it is not taken for the binding's", !node->PropertyIsOwned(HIDDEN_BY_BINDING, context, false));
    }
  }

  /** The cells may have written a "visible" of their own for such a node; the binding keeps out of it. */
  void BindingLeavesOtherNodesUnderTheCaseToTheCells()
  {
    auto node = mitk::DataNode::New();
    node->SetName("new segmentation");
    node->SetVisibility(true);
    m_Storage->Add(node, m_Case->GetImageNode(1));

    const auto readStateOfTheNode = [this, &node]()
      {
        auto state = VisibilityState(*m_Widget, m_Storage);
        std::erase_if(state, [&node](const auto& entry) { return entry.first.second != node.GetPointer(); });
        return state;
      };
    const auto before = readStateOfTheNode();

    this->Bind(0);
    this->Bind(1);
    CPPUNIT_ASSERT_MESSAGE("the cells' visibility of the node is unchanged", before == readStateOfTheNode());
  }

  void AToolNodeAddedAfterBindingIsBoundByBindToolNodes()
  {
    this->Bind(0);
    const auto node = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    mitk::LongiTrack::BindToolNodes(*m_Case, mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD));

    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Baseline));
  }

  /** The storage announces a node once its parent links exist and its lock is free; a deadlock would hang here. */
  void AToolNodeIsBoundFromWithinItsAdd()
  {
    this->Bind(0);

    using Delegate = mitk::MessageDelegate1<mitkLongiTrackDisplayTestSuite, const mitk::DataNode*>;
    m_Storage->AddNodeEvent.AddListener(Delegate(this, &mitkLongiTrackDisplayTestSuite::BindToolNodesOfFirstPair));
    const auto removeListener = qScopeGuard([this]()
      {
        m_Storage->AddNodeEvent.RemoveListener(Delegate(this, &mitkLongiTrackDisplayTestSuite::BindToolNodesOfFirstPair));
      });

    const auto node = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Baseline));
  }

  void UnbindingHidesTheToolNodes()
  {
    const auto node = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    this->Bind(0);
    mitk::LongiTrack::UnbindColumns(*m_Case, mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD));

    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Baseline));
    CheckHiddenByBinding(node, GetWindowIdsOf(Column::Followup));

    this->Bind(0);
    CheckLeftAlone(node, GetWindowIdsOf(Column::Followup));
  }

  void ExplorationShowsAToolNodeOnlyInItsTimepointsCell()
  {
    const QString name = "org.mitk.editors.longitrack.exploration";
    const auto widget = this->MakeWidget(name, mitk::LongiTrack::CreateExplorationLayout(name.toStdString(), 3));
    const auto node = AddToolNode(m_Storage, m_Case->GetImageNode(1), "preview");
    const auto columns = mitk::LongiTrack::GetExplorationColumns(name, 3);
    mitk::LongiTrack::BindColumns(widget.get(), *m_Case, columns);

    CheckHiddenByBinding(node, columns[0].WindowIds);
    CheckLeftAlone(node, columns[1].WindowIds);
    CheckHiddenByBinding(node, columns[2].WindowIds);
  }

  void SelectionGroupsCarryTheTimepointLabel()
  {
    this->Bind(1);
    CPPUNIT_ASSERT_EQUAL(std::string("TP2 (TP B)"), m_Widget->GetSyncGroupDisplayName("bl"));
    CPPUNIT_ASSERT_EQUAL(std::string("TP3 (TP C)"), m_Widget->GetSyncGroupDisplayName("fu"));
  }

  void ThreeDCellsVolumeRenderTheirImage()
  {
    auto ownTransferFunction = mitk::TransferFunction::New();
    m_Case->GetImageNode(1)->SetProperty("TransferFunction", mitk::TransferFunctionProperty::New(ownTransferFunction));
    this->Bind(0);

    for (const auto column : { Column::Baseline, Column::Followup })
    {
      auto* image = m_Case->GetImageNode(Column::Baseline == column ? 0 : 1);
      const auto name = image->GetName();

      bool volume = false;
      CPPUNIT_ASSERT_MESSAGE(name + " in its 3D cell",
        image->GetBoolProperty("volumerendering", volume, RendererOf(column, CellRole::SecondSub)) && volume);

      const auto axial = mitk::LongiTrack::GetTrackingWindowId(WidgetName, column, CellRole::Primary).toStdString();
      CPPUNIT_ASSERT_MESSAGE(name + " only in 3D cells", !image->PropertyIsOwned("volumerendering", axial, false));

      volume = false;
      image->GetBoolProperty("volumerendering", volume);
      CPPUNIT_ASSERT_MESSAGE(name + " not in other displays", !volume);

      CPPUNIT_ASSERT_MESSAGE(name + " has a transfer function",
        nullptr != dynamic_cast<mitk::TransferFunctionProperty*>(image->GetProperty("TransferFunction")));
    }

    const auto* kept = dynamic_cast<mitk::TransferFunctionProperty*>(m_Case->GetImageNode(1)->GetProperty("TransferFunction"));
    CPPUNIT_ASSERT_MESSAGE("an image's own transfer function is kept", ownTransferFunction == kept->GetValue());
    CPPUNIT_ASSERT_MESSAGE("an image not shown in 3D gets none", nullptr == m_Case->GetImageNode(2)->GetProperty("TransferFunction"));
  }

  void VolumeRenderingIsSwitchedOffWithoutTheArrangement()
  {
    this->Bind(0);

    auto withoutVolume = WithThreeD;
    withoutVolume.VolumeRendering = false;
    auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, withoutVolume);
    mitk::LongiTrack::BindColumns(m_Widget.get(), *m_Case, columns);

    bool volume = true;
    CPPUNIT_ASSERT(m_Case->GetImageNode(0)->GetBoolProperty("volumerendering", volume, RendererOf(Column::Baseline, CellRole::SecondSub)));
    CPPUNIT_ASSERT_MESSAGE("the 3D cell shows the image without volume rendering", !volume);
  }

  void PromptClickOnTheBaselineAddsALesion()
  {
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    this->BindWithPoints(0, points);
    points.SetMode(Mode::Prompt);

    auto* renderer = RendererOf(Column::Baseline, CellRole::Primary);
    const auto centre = CentreOf(renderer);
    CPPUNIT_ASSERT_MESSAGE("the point set interactor takes the click", Click(renderer, centre));

    const auto lesions = m_Case->GetLesions();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), lesions.size());
    CPPUNIT_ASSERT(m_Case->GetEntry(lesions.front(), 0)->Point.value().EuclideanDistanceTo(WorldAt(renderer, centre)) < 1e-3);
  }

  void PromptClickReachesPointSetsCreatedBeforeTheDisplay()
  {
    m_Widget.reset();
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    m_Widget = this->MakeWidget(WidgetName, mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), WithThreeD));
    this->BindWithPoints(0, points);
    points.SetMode(Mode::Prompt);

    Click(RendererOf(Column::Baseline, CellRole::Primary), CentreOf(RendererOf(Column::Baseline, CellRole::Primary)));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Case->GetLesions().size());
  }

  void ClicksAddNothingOutsideTheirMode()
  {
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    this->BindWithPoints(0, points);

    auto* baseline = RendererOf(Column::Baseline, CellRole::Primary);
    CPPUNIT_ASSERT_MESSAGE("without a mode the click is left to the crosshair", !Click(baseline, CentreOf(baseline)));

    points.SetMode(Mode::Prompt);
    auto* followup = RendererOf(Column::Followup, CellRole::Primary);
    CPPUNIT_ASSERT_MESSAGE("Prompt adds on the baseline only", !Click(followup, CentreOf(followup)));

    CPPUNIT_ASSERT(m_Case->GetLesions().empty());
  }

  void DraggingMovesAnEditablePointInEveryMode()
  {
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    this->BindWithPoints(0, points);

    auto* renderer = RendererOf(Column::Baseline, CellRole::Primary);
    auto from = CentreOf(renderer);
    const auto lesion = m_Case->Prompt(0, WorldAt(renderer, from));
    m_Case->Unlock(lesion, 0);

    for (const auto mode : { Mode::None, Mode::Prompt })
    {
      points.SetMode(mode);
      auto to = from;
      to[0] += 20.0;
      Drag(renderer, from, to);

      CPPUNIT_ASSERT_EQUAL_MESSAGE("a drag adds no lesion", std::size_t(1), m_Case->GetLesions().size());
      CPPUNIT_ASSERT_MESSAGE("the drag moves the point",
        m_Case->GetEntry(lesion, 0)->Point.value().EuclideanDistanceTo(WorldAt(renderer, to)) < 1e-3);
      from = to;
    }
  }

  void ShiftClickSetsTheFocusedLesionsPoint()
  {
    using mitk::InteractionEvent;
    mitk::LongiTrack::PointSetInteraction points(m_Case.get());
    this->BindWithPoints(0, points);

    // Without a proposal there is no point to hit, so every click lands
    // beside one, whatever size the render window has.
    auto* baseline = RendererOf(Column::Baseline, CellRole::Primary);
    auto* followup = RendererOf(Column::Followup, CellRole::Primary);
    const auto lesion = m_Case->Prompt(0, WorldAt(baseline, CentreOf(baseline)));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    const auto target = CentreOf(followup);

    CPPUNIT_ASSERT_MESSAGE("without a focused lesion a Shift+click sets nothing", !Click(followup, target, InteractionEvent::ShiftKey));

    points.SetFocusedLesion(lesion);
    CPPUNIT_ASSERT_MESSAGE("a plain click is left to the crosshair", !Click(followup, target));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->Point.has_value());

    CPPUNIT_ASSERT_MESSAGE("the point set interactor takes the Shift+click", Click(followup, target, InteractionEvent::ShiftKey));
    const auto entry = m_Case->GetEntry(lesion, 1).value();
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::NoProposal == entry.State);
    CPPUNIT_ASSERT(entry.Point.value().EuclideanDistanceTo(WorldAt(followup, target)) < 1e-3);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Case->GetLesions().size());

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("a confirmed point takes no Shift+click", !Click(followup, target, InteractionEvent::ShiftKey));
  }

  void FocusMakesTheLesionTheActiveLabel()
  {
    const auto first = m_Case->Prompt(0, MakePoint(2, 2, 2));
    const auto second = m_Case->Prompt(0, MakePoint(5, 2, 2));
    m_Case->ApplyPropagation(0, { { first, MakePoint(2, 2, 52) }, { second, MakePoint(5, 2, 52) } });

    mitk::LongiTrack::ActivateLesionLabels(*m_Case, second);
    for (const std::size_t tp : { 0, 1 })
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(2), m_Case->GetSegmentation(tp)->GetActiveLabel()->GetValue());

    const auto* thirdBefore = m_Case->GetSegmentation(2)->GetActiveLabel();
    mitk::LongiTrack::ActivateLesionLabels(*m_Case, first);
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), m_Case->GetSegmentation(0)->GetActiveLabel()->GetValue());
    CPPUNIT_ASSERT_MESSAGE("a timepoint without the lesion keeps its active label", thirdBefore == m_Case->GetSegmentation(2)->GetActiveLabel());
  }

  void JumpTargetWithoutAPointIsTheLastEarlierPoint()
  {
    // Scans of one frame: the same world position is the same place in the body.
    const auto frame = mitk::LongiTrack::Case::Create(m_Storage, { AddImage(m_Storage, "frame A", 0.0), AddImage(m_Storage, "frame B", 0.0) }, "frame");

    const auto start = MakePoint(10.0, 20.0, 8.0);
    const auto lesion = frame->Prompt(0, start);
    CPPUNIT_ASSERT(start == mitk::LongiTrack::GetJumpTarget(*frame, lesion, 0).value());
    CPPUNIT_ASSERT_MESSAGE("no entry, no target", !mitk::LongiTrack::GetJumpTarget(*frame, lesion, 1).has_value());

    frame->ApplyPropagation(0, { { lesion, std::nullopt } });
    CPPUNIT_ASSERT(start == mitk::LongiTrack::GetJumpTarget(*frame, lesion, 1).value());

    frame->MarkAbsent(lesion, 1);
    CPPUNIT_ASSERT(start == mitk::LongiTrack::GetJumpTarget(*frame, lesion, 1).value());

    frame->Unskip(lesion, 1);
    const auto own = MakePoint(12.0, 20.0, 8.0);
    frame->MovePoint(lesion, 1, own);
    CPPUNIT_ASSERT(own == mitk::LongiTrack::GetJumpTarget(*frame, lesion, 1).value());

    // TP B of the fixture lies 100 mm above TP A, so TP A's point is outside it.
    const auto apart = m_Case->Prompt(0, start);
    m_Case->ApplyPropagation(0, { { apart, std::nullopt } });
    CPPUNIT_ASSERT_MESSAGE("a position outside the scan is no target", !mitk::LongiTrack::GetJumpTarget(*m_Case, apart, 1).has_value());
  }

  void JumpWithoutAPointFindsTheLesionInAScanOfTheSameFrame()
  {
    // Scans of one frame: the same world position is the same place in the body.
    m_Widget.reset();
    m_Case.reset();
    m_Case = mitk::LongiTrack::Case::Create(m_Storage, { AddImage(m_Storage, "frame A", 0.0), AddImage(m_Storage, "frame B", 0.0) }, "frame");
    m_Widget = this->MakeWidget(WidgetName, mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString(), WithThreeD));
    this->Bind(0);
    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD);
    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_Widget.get(), column);
    Pump();

    const auto start = MakePoint(10.0, 20.0, 8.0);
    const auto lesion = m_Case->Prompt(0, start);
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });

    mitk::LongiTrack::JumpToLesion(m_Widget.get(), *m_Case, columns, lesion);
    Pump();

    CPPUNIT_ASSERT(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[1].CrosshairWindowId).EuclideanDistanceTo(start) < 1.01);
  }

  void JumpLeavesAColumnWhoseScanMissesTheTarget()
  {
    this->Bind(0);
    const auto columns = mitk::LongiTrack::GetTrackingColumns(WidgetName, 0, WithThreeD);
    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_Widget.get(), column);
    Pump();

    // TP B lies 100 mm above TP A, so TP A's point is outside it.
    const auto start = MakePoint(10.0, 20.0, 8.0);
    const auto lesion = m_Case->Prompt(0, start);
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });

    const auto untouched = m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[1].CrosshairWindowId);
    mitk::LongiTrack::JumpToLesion(m_Widget.get(), *m_Case, columns, lesion);
    Pump();

    CPPUNIT_ASSERT(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[0].CrosshairWindowId).EuclideanDistanceTo(start) < 1.01);
    CPPUNIT_ASSERT(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, columns[1].CrosshairWindowId).EuclideanDistanceTo(untouched) < 1e-6);
  }

  /** Three scans of one frame: the same world position is the same place in the body. */
  std::unique_ptr<mitk::LongiTrack::Case> MakeFrameCase()
  {
    return mitk::LongiTrack::Case::Create(m_Storage,
      { AddImage(m_Storage, "frame A", 0.0), AddImage(m_Storage, "frame B", 0.0), AddImage(m_Storage, "frame C", 0.0) }, "frame");
  }

  static void CheckNotice(const std::optional<mitk::LongiTrack::CellNotice>& notice, CellNoticeKind kind,
    const std::optional<std::size_t>& timepoint, bool veiled, const std::string& message)
  {
    CPPUNIT_ASSERT_MESSAGE(message + ": a notice", notice.has_value());
    CPPUNIT_ASSERT_MESSAGE(message + ": its kind", kind == notice->Kind);
    CPPUNIT_ASSERT_MESSAGE(message + ": the timepoint it names", timepoint == notice->Timepoint);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(message + ": veiled", veiled, notice->IsVeiled());

    if (CellNoticeKind::AfterEnd != kind)
      CPPUNIT_ASSERT_MESSAGE(message + ": no end state", !notice->EndState.has_value());
  }

  void CellNoticeBeforeTheStart()
  {
    const auto lesion = m_Case->Prompt(1, MakePoint(10.0, 20.0, 108.0));

    CheckNotice(mitk::LongiTrack::GetCellNotice(*m_Case, lesion, 0), CellNoticeKind::BeforeStart, 1, true, "TP1 before a start on TP2");
  }

  void CellNoticeAfterTheChainEnds()
  {
    const auto absent = m_Case->Prompt(0, MakePoint(10.0, 20.0, 8.0));
    const auto notAssessable = m_Case->Prompt(0, MakePoint(5.0, 5.0, 8.0));
    m_Case->ApplyPropagation(0, { { absent, MakePoint(10.0, 20.0, 108.0) }, { notAssessable, MakePoint(5.0, 5.0, 108.0) } });
    m_Case->MarkAbsent(absent, 1);
    m_Case->MarkNotAssessable(notAssessable, 1);

    const auto afterAbsent = mitk::LongiTrack::GetCellNotice(*m_Case, absent, 2);
    CheckNotice(afterAbsent, CellNoticeKind::AfterEnd, 1, true, "TP3 after Absent on TP2");
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::Absent == afterAbsent->EndState);

    const auto afterNotAssessable = mitk::LongiTrack::GetCellNotice(*m_Case, notAssessable, 2);
    CheckNotice(afterNotAssessable, CellNoticeKind::AfterEnd, 1, true, "TP3 after Not assessable on TP2");
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::NotAssessable == afterNotAssessable->EndState);

    m_Case->Unskip(absent, 1);
    CheckNotice(mitk::LongiTrack::GetCellNotice(*m_Case, absent, 2), CellNoticeKind::NotPropagated, std::nullopt, false,
      "TP3 after Un-skip on TP2");
  }

  void CellNoticeNotPropagatedYet()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(10.0, 20.0, 8.0));

    CheckNotice(mitk::LongiTrack::GetCellNotice(*m_Case, lesion, 1), CellNoticeKind::NotPropagated, std::nullopt, false, "TP2");
    CheckNotice(mitk::LongiTrack::GetCellNotice(*m_Case, lesion, 2), CellNoticeKind::NotPropagated, std::nullopt, false,
      "TP3, two timepoints after the last entry");
  }

  void CellNoticeBorrowsTheEarlierPoint()
  {
    const auto frame = this->MakeFrameCase();
    const auto lesion = frame->Prompt(0, MakePoint(10.0, 20.0, 8.0));
    frame->ApplyPropagation(0, { { lesion, std::nullopt } });

    CheckNotice(mitk::LongiTrack::GetCellNotice(*frame, lesion, 1), CellNoticeKind::BorrowedPosition, 0, false, "NoProposal on TP2");

    frame->MarkAbsent(lesion, 1);
    CheckNotice(mitk::LongiTrack::GetCellNotice(*frame, lesion, 1), CellNoticeKind::BorrowedPosition, 0, false, "Absent on TP2");
  }

  void CellNoticeWithoutAPositionInTheScan()
  {
    // TP B of the fixture lies 100 mm above TP A, so TP A's point is outside it.
    const auto lesion = m_Case->Prompt(0, MakePoint(10.0, 20.0, 8.0));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });

    CheckNotice(mitk::LongiTrack::GetCellNotice(*m_Case, lesion, 1), CellNoticeKind::NoPosition, 0, false, "NoProposal on TP2");
  }

  void CellNoticeForAnOwnPointOutsideTheScan()
  {
    const auto frame = this->MakeFrameCase();
    const auto lesion = frame->Prompt(0, MakePoint(10.0, 20.0, 8.0));
    frame->ApplyPropagation(0, { { lesion, std::nullopt } });
    frame->MovePoint(lesion, 1, MakePoint(10.0, 20.0, 500.0));

    CheckNotice(mitk::LongiTrack::GetCellNotice(*frame, lesion, 1), CellNoticeKind::NoPosition, 1, false, "TP2's own point");
    CPPUNIT_ASSERT_MESSAGE("the window does not jump there", !mitk::LongiTrack::GetJumpTarget(*frame, lesion, 1).has_value());
  }

  void NoCellNoticeForAnOwnPoint()
  {
    const auto frame = this->MakeFrameCase();
    const auto proposed = frame->Prompt(0, MakePoint(10.0, 20.0, 8.0));
    const auto placed = frame->Prompt(0, MakePoint(5.0, 5.0, 8.0));
    frame->ApplyPropagation(0, { { proposed, MakePoint(11.0, 20.0, 8.0) }, { placed, std::nullopt } });
    frame->MovePoint(placed, 1, MakePoint(6.0, 5.0, 8.0));

    CPPUNIT_ASSERT_MESSAGE("a Prompted start", !mitk::LongiTrack::GetCellNotice(*frame, proposed, 0).has_value());
    CPPUNIT_ASSERT_MESSAGE("a Proposed follow-up", !mitk::LongiTrack::GetCellNotice(*frame, proposed, 1).has_value());
    CPPUNIT_ASSERT_MESSAGE("a NoProposal follow-up with the user's point", !mitk::LongiTrack::GetCellNotice(*frame, placed, 1).has_value());

    CheckNotice(mitk::LongiTrack::GetCellNotice(*frame, proposed, 2), CellNoticeKind::NotPropagated, std::nullopt, false,
      "the next timepoint");
  }

  /** On three timepoints with their image origins at the given heights: a lesion starting on TP2, one Absent on TP2,
   *  one NoProposal on TP2, one whose own point on TP2 lies outside the scan, one Proposed on TP2. */
  static std::vector<mitk::LongiTrack::LesionUID> AddEveryKind(mitk::LongiTrack::Case& aCase, const std::array<double, 3>& originZ)
  {
    const auto at = [&originZ](double x, std::size_t timepoint) { return MakePoint(x, 20.0, originZ[timepoint] + 8.0); };

    const auto late = aCase.Prompt(1, at(2.0, 1));
    const auto absent = aCase.Prompt(0, at(6.0, 0));
    const auto noProposal = aCase.Prompt(0, at(10.0, 0));
    const auto outside = aCase.Prompt(0, at(14.0, 0));
    const auto proposed = aCase.Prompt(0, at(18.0, 0));

    aCase.ApplyPropagation(0, { { absent, at(6.0, 1) }, { noProposal, std::nullopt }, { outside, std::nullopt }, { proposed, at(18.0, 1) } });
    aCase.MarkAbsent(absent, 1);
    aCase.MovePoint(outside, 1, MakePoint(14.0, 20.0, 500.0));

    return { late, absent, noProposal, outside, proposed };
  }

  void CellNoticeAgreesWithTheJumpTarget()
  {
    const auto frame = this->MakeFrameCase();
    const std::vector<std::pair<mitk::LongiTrack::Case*, std::array<double, 3>>> cases = {
      { frame.get(), { 0.0, 0.0, 0.0 } },
      { m_Case.get(), { 0.0, 100.0, 200.0 } }
    };

    std::set<std::optional<CellNoticeKind>> seen;

    for (const auto& [aCase, originZ] : cases)
    {
      for (const auto& lesion : AddEveryKind(*aCase, originZ))
      {
        for (std::size_t timepoint = 0; timepoint < aCase->GetNumberOfTimepoints(); ++timepoint)
        {
          const auto notice = mitk::LongiTrack::GetCellNotice(*aCase, lesion, timepoint);
          if (notice.has_value())
            seen.insert(notice->Kind);
          else
            seen.insert(std::nullopt);

          const bool shown = !notice.has_value() || CellNoticeKind::BorrowedPosition == notice->Kind;
          CPPUNIT_ASSERT_EQUAL_MESSAGE("L" + std::to_string(aCase->GetLesionNumber(lesion)) + " on TP" + std::to_string(timepoint + 1),
            shown, mitk::LongiTrack::GetJumpTarget(*aCase, lesion, timepoint).has_value());
        }
      }
    }

    CPPUNIT_ASSERT_MESSAGE("every kind and none are covered", 6 == seen.size());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackDisplay)
