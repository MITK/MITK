/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkMxNTestSupport.h"
#include "QmitkTestQApplication.h"

#include <QmitkMxN3DCamera.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkDisplayActionEvents.h>
#include <mitkException.h>
#include <mitkImageGenerator.h>
#include <mitkInteractionEvent.h>
#include <mitkLevelWindow.h>
#include <mitkLevelWindowProperty.h>
#include <mitkLookupTable.h>
#include <mitkRenderWindowViewDirectionController.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStepper.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkTimeNavigationController.h>
#include <mitkVtkPropRenderer.h>

#include <vtkCamera.h>
#include <vtkMatrix4x4.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>

#include <nlohmann/json.hpp>

#include <cmath>

/**
 * Tests 3D cells of QmitkMxNMultiWidget without rendering (camera state is
 * read from the renderer's vtkCamera):
 *   - Loading a 3D cell switches its mapper and installs the MxN interactor
 *     style; render mode and direction round-trip through the layout.
 *   - A 3D cell's camera has the direction of projection and view-up of the
 *     camera of a 2D cell with the same direction and reference geometry,
 *     also for a rotated geometry.
 *   - Switching 2D <-> 3D keeps the direction and the global time step; a
 *     'free' cell turns 2D with the nearest standard plane. Back in 2D, a
 *     cell shows its groups' values, its groups of one included; alone in
 *     its slice group, it shows the slice through its cursor.
 *   - Camera rotations turn an unlinked cell 'free'; pan and dolly do not.
 *   - A view initialization, which turns 3D renderers anterior, is followed
 *     by the cell's direction again; 'free' cells are left alone.
 *   - Links on axes without 3D meaning are inactive: a 3D member neither
 *     seeds nor shows a slice group's value. Pan is relative for 3D cells:
 *     they neither seed nor show a pan group's value; zoom compares the
 *     visible half-height.
 *   - Camera gestures relay between 2D and 3D members of pan and zoom
 *     groups, and within 'free' orientation groups, exactly once.
 *   - Name-based window lookups prefer cells of the requested mode.
 */
class QmitkMxN3DCellTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxN3DCellTestSuite);

  MITK_TEST(Load_ThreeDCell_HasMapperAndStyle);
  MITK_TEST(Load_FreeCell_ReportsFree);
  MITK_TEST(RoundTrip_ThreeDAndFree_SerializesBack);
  MITK_TEST(RoundTrip_TwoDOnly_HasNoRenderMode);
  MITK_TEST(ViewFrame_MatchesTwoDCell_AxisAligned);
  MITK_TEST(ViewFrame_MatchesTwoDCell_RotatedGeometry);
  MITK_TEST(SetViewDirection_OriginalAndFreeOn2D_Throw);
  MITK_TEST(SetViewDirection_FreeOnLinkedCell_ThrowsConflict);
  MITK_TEST(SetViewDirection_FreeOnAllThreeDGroup_TurnsGroupFree);
  MITK_TEST(IsOrientationLinkAllowed_FollowsTheFreeAnchor);
  MITK_TEST(OrientationLink_FreeCellAlone_FormsFreeGroup);
  MITK_TEST(OrientationLink_FreeCellJoins_SnapsToGroup);
  MITK_TEST(OrientationLink_ThreeDJoinsCoronalGroup_Snaps);
  MITK_TEST(Lock_FollowsTheOrientationLink);
  MITK_TEST(Lock_LinkedCellRefusesRotateAndSpin);
  MITK_TEST(Switch_TwoDThreeDTwoD_KeepsDirection);
  MITK_TEST(Switch_TwoDThreeDTwoD_KeepsUnlinkedView);
  MITK_TEST(Switch_BackToTwoD_LinkedSliceFollowsGroup);
  MITK_TEST(Switch_BackToTwoD_UnlinkedSliceShowsItsCursor);
  MITK_TEST(Switch_DirectionChangedInThreeD_FitsTheNewPlane);
  MITK_TEST(Switch_GeometryChangedInThreeD_ShowsTheGroupsCutPoint);
  MITK_TEST(Switch_FreeToTwoD_TakesNearestPlane);
  MITK_TEST(Switch_KeepsTimeStep);
  MITK_TEST(ViewDirection_TwoD_KeepsTimeStep);
  MITK_TEST(OrientationJoin_TurnsTwoD_KeepsTimeStep);
  MITK_TEST(ViewDirection_ThreeDWithTwoDOrientationPeer_KeepsTimeStep);
  MITK_TEST(Switch_EmitsSyncLinksChanged);
  MITK_TEST(ExternalSwitch_FreeThreeDToAxial_LeavesFree);
  MITK_TEST(ExternalSwitch_TwoDToThreeD_InstallsMxNStyle);
  MITK_TEST(ExternalSwitch_CanonicalThreeDToAxial_JoinsSliceGroup);
  MITK_TEST(ExternalSwitch_ThreeDBeforeRender_TakesGroupZoom);
  MITK_TEST(ExternalSwitch_TwoDInBetween_ForgetsTheTwoDView);
  MITK_TEST(Lifecycle_ReusedIdOfFreeCell_IsCanonical);
  MITK_TEST(Rotation_Azimuth_TurnsCellFree);
  MITK_TEST(Rotation_Roll_TurnsCellFree);
  MITK_TEST(Rotation_Dolly_KeepsDirection);
  MITK_TEST(Rotation_LinkedCell_StaysCanonical);
  MITK_TEST(Reinit_RestoresDirection);
  MITK_TEST(Reinit_LeavesFreeCellAlone);
  MITK_TEST(Reinit_AfterLoad_RestoresDirection);
  MITK_TEST(Reinit_TwoEditors_EachKeepsItsDirection);
  MITK_TEST(Applicability_PerRenderMode);
  MITK_TEST(Time_AppliesTo2DAnd3D);
  MITK_TEST(Zoom_ThreeDAnchor_ConvergesTwoDToItsHalfHeight);
  MITK_TEST(Zoom_SwitchToThreeD_KeepsGroupZoom);
  MITK_TEST(Gate_PanGroup_ThreeDNeverSeeds);
  MITK_TEST(Gate_PanLink_MovesNoCamera);
  MITK_TEST(Gate_SliceGroup_ThreeDNeverSeeds);
  MITK_TEST(Gate_CrosshairGroup_ThreeDCarriesItsCursor);
  MITK_TEST(Routing_ThreeD_PrefersActiveThenFirst);
  MITK_TEST(Routing_Axial_PrefersTwoD);
  MITK_TEST(Routing_NoThreeDCell_ReturnsActive);
  MITK_TEST(InitializeViews_ThreeDActive_KeepsEveryCellsSlice);
  MITK_TEST(InitializeViews_ThreeDActive_InitializesFirstTwoDCell);
  MITK_TEST(InitializeViews_ThreeDActive_ThreeDCellTakesGeometryAcrossRoundTrip);
  MITK_TEST(InitializeViews_AllThreeD_InitializesActive);
  MITK_TEST(SelectedPosition_EmptyNameFollowsTwoDCellWhileThreeDIsActive);
  MITK_TEST(ThreeD_PanOffsetIsKeptButNotShown);
  MITK_TEST(Math_VisibleHalfHeight_ParallelAndPerspective);
  MITK_TEST(Math_Zoom_DividesHalfHeight);
  MITK_TEST(Math_PlaneAndWorldVectors);
  MITK_TEST(Relay_ThreeDToThreeD_StepsAddUpOnce);
  MITK_TEST(Relay_ThreeDToThreeD_WheelWithoutSteps);
  MITK_TEST(Relay_ThreeDToTwoD_PanFollowsInPlanePart);
  MITK_TEST(Relay_ThreeDToTwoD_PanMovesTheGroupValue_NotAClamp);
  MITK_TEST(Relay_ThreeDToTwoD_MixedPlanes_StepsTheValueOnItsOwnPlane);
  MITK_TEST(Relay_ThreeDPanAndDollyInOneStep_ProjectsOnce);
  MITK_TEST(Relay_ThreeDToTwoD_DollyZoomsTwoD);
  MITK_TEST(Relay_TwoDToThreeD_PanTranslatesByWorldVector);
  MITK_TEST(Relay_TwoDToThreeD_ZoomStepsTheGroupValue_PastTheTwoDLimit);
  MITK_TEST(Relay_UnlinkedThreeDCell_MovesNoOtherCamera);
  MITK_TEST(FreeGroup_JoinerTakesAnchorDirection);
  MITK_TEST(FreeGroup_RotationRelaysDirection);
  MITK_TEST(FreeGroup_ResetMemberReturnsToGroup);
  MITK_TEST(FreeGroup_ResetFirstMember_ResetsGroup);
  MITK_TEST(FreeGroup_TwoDJoin_ThrowsConflict);
  MITK_TEST(FreeGroup_MemberTurnsTwoD_LeavesGroup);
  MITK_TEST(FreeGroup_StandardDirection_TurnsWholeGroupCanonical);
  MITK_TEST(ViewDirectionChanged_AnnouncesEachChangedCellOnce);
  MITK_TEST(SyncHighlight_ThreeDCellExcludedOnInactiveAxis);
  MITK_TEST(FrameIdentity_IgnoresInactiveLinks);
  MITK_TEST(Windowing_ThreeDMemberIsNotWritten);
  MITK_TEST(Lut_ThreeDMemberIsNotWritten);
  MITK_TEST(WindowingAndLut_ThreeDSource_Throws);

  CPPUNIT_TEST_SUITE_END();

  using RenderMode = QmitkMxNMultiWidget::RenderMode;
  using ViewDirection = QmitkMxNMultiWidget::ViewDirection;

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::Image::Pointer m_Image;
  mitk::DataNode::Pointer m_ImageNode;
  std::unique_ptr<QmitkMxNMultiWidget> m_Editor;

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DataStorage = mitk::StandaloneDataStorage::New();
    // Anisotropic extents, so the three standard planes differ in size.
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 12, 8, 1.0f, 1.0f, 1.0f);

    // Explicit layer for the node-table-model comparator workaround (see
    // QmitkMxNSyncGroupApiTest).
    m_ImageNode = mitk::DataNode::New();
    m_ImageNode->SetName("image");
    m_ImageNode->SetData(m_Image);
    m_ImageNode->SetIntProperty("layer", 0);
    m_DataStorage->Add(m_ImageNode);
    QmitkMxNTest::SetGlobalPositionInto(m_Image->GetGeometry());

    m_Editor = this->MakeEditor("mxn");
    m_Editor->SetLayout(1, 3); // cells: mxn__widget0 .. mxn__widget2
    this->InitializeCells(*m_Editor, m_Image->GetTimeGeometry());
  }

  void tearDown() override
  {
    m_Editor.reset();
    m_ImageNode = nullptr;
    m_Image = nullptr;
    m_DataStorage = nullptr;
  }

  std::unique_ptr<QmitkMxNMultiWidget> MakeEditor(const QString& name) const
  {
    auto editor = std::make_unique<QmitkMxNMultiWidget>(nullptr, Qt::WindowFlags(), name);
    editor->SetDataStorage(m_DataStorage);
    editor->InitializeMultiWidget();
    return editor;
  }

  static void InitializeCells(const QmitkMxNMultiWidget& editor, const mitk::TimeGeometry* geometry)
  {
    for (const auto& [name, cell] : editor.GetRenderWindowWidgets())
    {
      mitk::RenderingManager::GetInstance()->InitializeView(cell->GetRenderWindow()->GetVtkRenderWindow(), geometry);
    }
  }

  static QString CellId(std::size_t index)
  {
    return QStringLiteral("mxn__widget") + QString::number(index);
  }

  mitk::BaseRenderer* Renderer(const QString& id) const
  {
    const auto cell = m_Editor->GetRenderWindowWidget(id);
    CPPUNIT_ASSERT(nullptr != cell);
    return mitk::BaseRenderer::GetInstance(cell->GetRenderWindow()->GetVtkRenderWindow());
  }

  mitk::BaseRenderer* Renderer(std::size_t index) const
  {
    return this->Renderer(CellId(index));
  }

  mitk::SliceNavigationController* Snc(std::size_t index) const
  {
    return m_Editor->GetRenderWindowWidget(CellId(index))->GetSliceNavigationController();
  }

  static vtkCamera* Camera(mitk::BaseRenderer* renderer)
  {
    return renderer->GetVtkRenderer()->GetActiveCamera();
  }

  static mitk::Vector3D DirectionOfProjection(mitk::BaseRenderer* renderer)
  {
    mitk::Vector3D result;
    Camera(renderer)->GetDirectionOfProjection(result.GetDataPointer());
    return result;
  }

  static mitk::Vector3D ViewUp(mitk::BaseRenderer* renderer)
  {
    mitk::Vector3D result;
    Camera(renderer)->GetViewUp(result.GetDataPointer());
    return result;
  }

  static mitk::Point3D FocalPoint(mitk::BaseRenderer* renderer)
  {
    mitk::Point3D result;
    Camera(renderer)->GetFocalPoint(result.GetDataPointer());
    return result;
  }

  static bool Near(const mitk::Vector3D& a, const mitk::Vector3D& b)
  {
    return (a - b).GetNorm() < 1e-6;
  }

  static std::string ToString(const mitk::Vector3D& v)
  {
    return "(" + std::to_string(v[0]) + ", " + std::to_string(v[1]) + ", " + std::to_string(v[2]) + ")";
  }

  /** The camera frame a 3D cell must have to look at 'plane' like a 2D cell. */
  static void AssertLooksAt(mitk::BaseRenderer* threeD, const mitk::PlaneGeometry* plane, const std::string& what)
  {
    CPPUNIT_ASSERT_MESSAGE(what + ": the 2D cell has a plane", nullptr != plane);
    auto normal = plane->GetNormal();
    normal.Normalize();
    auto axis1 = plane->GetAxisVector(1);
    axis1.Normalize();
    const auto dop = DirectionOfProjection(threeD);
    const auto up = ViewUp(threeD);
    CPPUNIT_ASSERT_MESSAGE(what + ": direction of projection " + ToString(dop) + " == -normal " + ToString(-normal),
                           Near(dop, -normal));
    CPPUNIT_ASSERT_MESSAGE(what + ": view-up " + ToString(up) + " == axis 1 " + ToString(axis1), Near(up, axis1));
  }

  /** The canonical frame of 'plane' on the editor's reference geometry. */
  mitk::PlaneGeometry::ConstPointer StandardPlane(mitk::AnatomicalPlane plane, const mitk::TimeGeometry* geometry)
  {
    auto* snc = Snc(2);
    snc->SetDefaultViewDirection(plane);
    mitk::RenderingManager::GetInstance()->InitializeView(Renderer(2)->GetRenderWindow(), geometry, true);
    return snc->GetCurrentPlaneGeometry();
  }

  static nlohmann::json ThreeDDoc()
  {
    return nlohmann::json::parse(R"json({
      "version": "3.0",
      "groups": { "main": { "select_all": true } },
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__slice", "view_direction": "sagittal",
            "links": { "selection": "main", "time": "global" } },
          { "type": "window", "id": "mxn__volume", "view_direction": "sagittal", "render_mode": "3d",
            "links": { "selection": "main", "time": "global" } },
          { "type": "window", "id": "mxn__overview", "view_direction": "free", "render_mode": "3d",
            "links": { "selection": "main", "time": "global" } }
        ]
      }
    })json");
  }

  static QmitkMxN3DInteractorStyle* Style(mitk::BaseRenderer* renderer)
  {
    auto* interactor = renderer->GetRenderWindow()->GetInteractor();
    return nullptr != interactor ? QmitkMxN3DInteractorStyle::SafeDownCast(interactor->GetInteractorStyle()) : nullptr;
  }

  /** A gesture as the interactor style reports it, with 'move' as the camera change. */
  template <typename Move>
  static void Gesture(mitk::BaseRenderer* renderer, Move move)
  {
    auto* style = Style(renderer);
    CPPUNIT_ASSERT(nullptr != style);
    style->InvokeEvent(vtkCommand::StartInteractionEvent);
    move(Camera(renderer));
    style->InvokeEvent(vtkCommand::EndInteractionEvent);
  }

  /** A mouse move of the style's own 'motion' (rotate, spin), as during a drag. */
  static void Drag(mitk::BaseRenderer* renderer, void (vtkInteractorStyle::*motion)())
  {
    auto* style = Style(renderer);
    CPPUNIT_ASSERT(nullptr != style);
    auto* interactor = renderer->GetRenderWindow()->GetInteractor();
    style->SetCurrentRenderer(renderer->GetVtkRenderer());
    interactor->SetEventPosition(40, 40);
    interactor->SetEventPosition(60, 55);
    (style->*motion)();
  }

  static mitk::Image::Pointer Tilted(const mitk::Image* image)
  {
    auto tilted = image->Clone();
    auto* geometry = tilted->GetGeometry();
    auto matrix = vtkSmartPointer<vtkMatrix4x4>::New();
    matrix->DeepCopy(geometry->GetVtkMatrix());
    const double angle = 20.0 * 3.14159265358979 / 180.0;
    auto rotation = vtkSmartPointer<vtkMatrix4x4>::New();
    rotation->Identity();
    rotation->SetElement(1, 1, std::cos(angle));
    rotation->SetElement(1, 2, -std::sin(angle));
    rotation->SetElement(2, 1, std::sin(angle));
    rotation->SetElement(2, 2, std::cos(angle));
    auto tiltedMatrix = vtkSmartPointer<vtkMatrix4x4>::New();
    vtkMatrix4x4::Multiply4x4(rotation, matrix, tiltedMatrix);
    geometry->SetIndexToWorldTransformByVtkMatrix(tiltedMatrix);
    return tilted;
  }

  void Load_ThreeDCell_HasMapperAndStyle()
  {
    m_Editor->ApplyLayout(ThreeDDoc());

    CPPUNIT_ASSERT(RenderMode::ThreeD == m_Editor->GetRenderMode("mxn__volume"));
    CPPUNIT_ASSERT(RenderMode::TwoD == m_Editor->GetRenderMode("mxn__slice"));
    CPPUNIT_ASSERT(mitk::BaseRenderer::Standard3D == Renderer(QStringLiteral("mxn__volume"))->GetMapperID());
    CPPUNIT_ASSERT_MESSAGE("The 3D cell navigates with the MxN interactor style",
                           nullptr != Style(Renderer(QStringLiteral("mxn__volume"))));
    CPPUNIT_ASSERT(ViewDirection::Sagittal == m_Editor->GetViewDirection("mxn__volume"));
  }

  void Load_FreeCell_ReportsFree()
  {
    m_Editor->ApplyLayout(ThreeDDoc());
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection("mxn__overview"));

    const auto descriptors = m_Editor->ListWindowDescriptors();
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), descriptors.size());
    CPPUNIT_ASSERT_EQUAL(std::string("free"), descriptors[2].viewDirection.toStdString());
    CPPUNIT_ASSERT_MESSAGE("the 3D cell must report RenderMode::ThreeD",
                           RenderMode::ThreeD == descriptors[2].renderMode);
    CPPUNIT_ASSERT_MESSAGE("a 2D cell must report RenderMode::TwoD",
                           RenderMode::TwoD == descriptors[0].renderMode);
  }

  /** The window nodes of a document, without the live splitter sizes. */
  static nlohmann::json Windows(nlohmann::json doc)
  {
    auto children = doc["root"]["children"];
    for (auto& child : children)
    {
      child.erase("size");
    }
    return children;
  }

  void RoundTrip_ThreeDAndFree_SerializesBack()
  {
    const auto doc = ThreeDDoc();
    m_Editor->ApplyLayout(doc);
    const auto saved = m_Editor->SerializeLayout();
    CPPUNIT_ASSERT_EQUAL(Windows(doc).dump(), Windows(saved).dump());

    // And the saved document loads into the same state.
    // The saved ids carry the name "mxn", which only one live widget may hold.
    m_Editor.reset();
    auto other = this->MakeEditor("mxn");
    other->ApplyLayout(saved);
    CPPUNIT_ASSERT_EQUAL(saved.dump(), other->SerializeLayout().dump());
  }

  void RoundTrip_TwoDOnly_HasNoRenderMode()
  {
    const auto saved = m_Editor->SerializeLayout();
    for (const auto& child : saved["root"]["children"].front()["children"])
    {
      CPPUNIT_ASSERT_MESSAGE("2D windows serialize as before", !child.contains("render_mode"));
    }
  }

  void AssertFramesMatch(const mitk::TimeGeometry* geometry, const std::string& what)
  {
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    for (const auto plane : { mitk::AnatomicalPlane::Axial, mitk::AnatomicalPlane::Coronal,
                              mitk::AnatomicalPlane::Sagittal })
    {
      Snc(0)->SetDefaultViewDirection(plane);
      renderingManager->InitializeView(Renderer(0)->GetRenderWindow(), geometry, true);
      renderingManager->InitializeView(Renderer(1)->GetRenderWindow(), geometry, true);
      m_Editor->SetViewDirection(CellId(1), plane);

      // The 2D camera as Core sets it before each render.
      Renderer(0)->GetCameraController()->AdjustCameraToPlane();
      this->AssertSameDirection(Renderer(1), Renderer(0), what + " plane " + std::to_string(static_cast<int>(plane)));
    }
  }

  void ViewFrame_MatchesTwoDCell_AxisAligned()
  {
    this->AssertFramesMatch(m_Image->GetTimeGeometry(), "axis-aligned");
  }

  void ViewFrame_MatchesTwoDCell_RotatedGeometry()
  {
    const auto tilted = Tilted(m_Image);
    this->AssertFramesMatch(tilted->GetTimeGeometry(), "tilted");
  }

  void SetViewDirection_OriginalAndFreeOn2D_Throw()
  {
    CPPUNIT_ASSERT_THROW(m_Editor->SetViewDirection(CellId(0), ViewDirection::Original), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Editor->SetViewDirection(CellId(0), ViewDirection::Free), mitk::Exception);
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    CPPUNIT_ASSERT_THROW(m_Editor->SetViewDirection(CellId(0), ViewDirection::Original), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Editor->SetViewDirection("mxn__nowhere", ViewDirection::Axial), mitk::Exception);
  }

  void SetViewDirection_FreeOnLinkedCell_ThrowsConflict()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT_THROW(m_Editor->SetViewDirection(CellId(0), ViewDirection::Free),
                         QmitkMxNOrientationConflictException);
    CPPUNIT_ASSERT(ViewDirection::Free != m_Editor->GetViewDirection(CellId(0)));
  }

  void SetViewDirection_FreeOnAllThreeDGroup_TurnsGroupFree()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT(m_Editor->IsFreeViewDirectionAllowed(CellId(1)));
    CPPUNIT_ASSERT(!m_Editor->IsFreeViewDirectionAllowed(CellId(0)));

    m_Editor->SetViewDirection(CellId(1), ViewDirection::Free);

    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(2)));
    CPPUNIT_ASSERT_MESSAGE("A free group rotates", !m_Editor->IsRotationLocked(CellId(2)));
  }

  void IsOrientationLinkAllowed_FollowsTheFreeAnchor()
  {
    const std::string group = "planes";
    this->m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);

    CPPUNIT_ASSERT_MESSAGE("A 3D cell can always link", this->m_Editor->IsOrientationLinkAllowed(CellId(1), group));
    CPPUNIT_ASSERT_MESSAGE("A 2D cell can link a group without an anchor",
                           this->m_Editor->IsOrientationLinkAllowed(CellId(0), group));
    CPPUNIT_ASSERT_THROW(this->m_Editor->IsOrientationLinkAllowed("mxn__nowhere", group), mitk::Exception);

    this->m_Editor->SetViewDirection(CellId(1), ViewDirection::Free);
    this->m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, group);

    CPPUNIT_ASSERT_MESSAGE("A 2D cell cannot follow a free anchor",
                           !this->m_Editor->IsOrientationLinkAllowed(CellId(0), group));
    CPPUNIT_ASSERT_MESSAGE("The free cell itself can link", this->m_Editor->IsOrientationLinkAllowed(CellId(1), group));
    CPPUNIT_ASSERT_THROW(this->m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, group),
                         QmitkMxNOrientationConflictException);

    this->m_Editor->ClearSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation);

    CPPUNIT_ASSERT_MESSAGE("Once the free cell has left, the group takes a 2D cell again",
                           this->m_Editor->IsOrientationLinkAllowed(CellId(0), group));
    CPPUNIT_ASSERT_NO_THROW(this->m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, group));
  }

  void OrientationLink_FreeCellAlone_FormsFreeGroup()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(0), ViewDirection::Free);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT(m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(0)));
  }

  void OrientationLink_FreeCellJoins_SnapsToGroup()
  {
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Sagittal);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Axial);
    Camera(Renderer(1))->Azimuth(30.0);
    m_Editor->SetViewDirection(CellId(1), ViewDirection::Free);

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");

    CPPUNIT_ASSERT(ViewDirection::Sagittal == m_Editor->GetViewDirection(CellId(1)));
    AssertLooksAt(Renderer(1), Snc(0)->GetCurrentPlaneGeometry(), "joined free cell");
  }

  void OrientationLink_ThreeDJoinsCoronalGroup_Snaps()
  {
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Coronal);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Axial);

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");

    CPPUNIT_ASSERT(ViewDirection::Coronal == m_Editor->GetViewDirection(CellId(1)));
    AssertLooksAt(Renderer(1), Snc(0)->GetCurrentPlaneGeometry(), "joined 3D cell");
  }

  void Lock_FollowsTheOrientationLink()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT_MESSAGE("A 2D cell has no rotation to lock", !m_Editor->IsRotationLocked(CellId(1)));

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    CPPUNIT_ASSERT(m_Editor->IsRotationLocked(CellId(1)));

    m_Editor->ClearSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation);
    CPPUNIT_ASSERT(!m_Editor->IsRotationLocked(CellId(1)));

    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    CPPUNIT_ASSERT_MESSAGE("An unlinked 3D cell rotates", !m_Editor->IsRotationLocked(CellId(2)));
  }

  void Lock_LinkedCellRefusesRotateAndSpin()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");

    const std::pair<const char*, void (vtkInteractorStyle::*)()> motions[] = {
      { "rotate", &vtkInteractorStyle::Rotate }, { "spin", &vtkInteractorStyle::Spin }
    };
    for (const auto& [name, motion] : motions)
    {
      const auto lockedDop = DirectionOfProjection(Renderer(1));
      const auto lockedUp = ViewUp(Renderer(1));
      Drag(Renderer(1), motion);
      CPPUNIT_ASSERT_MESSAGE(std::string(name) + ": the linked cell keeps its direction",
                             Near(lockedDop, DirectionOfProjection(Renderer(1))) && Near(lockedUp, ViewUp(Renderer(1))));

      // The same drag turns an unlinked 3D cell, so the gesture itself is real.
      const auto unlinkedDop = DirectionOfProjection(Renderer(2));
      const auto unlinkedUp = ViewUp(Renderer(2));
      Drag(Renderer(2), motion);
      CPPUNIT_ASSERT_MESSAGE(std::string(name) + ": the unlinked cell turns",
                             !Near(unlinkedDop, DirectionOfProjection(Renderer(2))) || !Near(unlinkedUp, ViewUp(Renderer(2))));
    }
  }

  void Switch_TwoDThreeDTwoD_KeepsDirection()
  {
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Sagittal);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    CPPUNIT_ASSERT(ViewDirection::Sagittal == m_Editor->GetViewDirection(CellId(1)));
    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    CPPUNIT_ASSERT(RenderMode::TwoD == m_Editor->GetRenderMode(CellId(1)));
    CPPUNIT_ASSERT(mitk::BaseRenderer::Standard2D == Renderer(1)->GetMapperID());
    CPPUNIT_ASSERT(ViewDirection::Sagittal == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT(mitk::AnatomicalPlane::Sagittal == Snc(1)->GetViewDirection());
  }

  void Switch_TwoDThreeDTwoD_KeepsUnlinkedView()
  {
    // The cell starts fitted, as a reset would leave it; the view to keep is
    // neither the middle slice nor the fitted camera.
    auto* controller = Renderer(1)->GetCameraController();
    const double fittedScale = Camera(Renderer(1))->GetParallelScale();
    const auto fittedPosition = controller->GetCameraPositionOnPlane();
    auto* stepper = Snc(1)->GetStepper();
    stepper->SetPos(1);
    CPPUNIT_ASSERT_MESSAGE("precondition: off the middle slice", 1u != stepper->GetSteps() / 2);
    // Through the editor, as a client sets a camera: the cell's zoom and pan become its groups' values.
    m_Editor->SetCamera(CellId(1), [](mitk::BaseRenderer* renderer)
    {
      renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(3.5);
      mitk::Point2D center;
      center[0] = 5.0;
      center[1] = 4.0;
      renderer->GetCameraController()->MoveCameraToPoint(center);
    });
    const double scale = Camera(Renderer(1))->GetParallelScale();
    const auto position = controller->GetCameraPositionOnPlane();
    CPPUNIT_ASSERT_MESSAGE("precondition: zoomed", std::abs(scale - fittedScale) > 0.1);
    CPPUNIT_ASSERT_MESSAGE("precondition: panned", (position - fittedPosition).GetNorm() > 0.1);

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    CPPUNIT_ASSERT_EQUAL(1u, Snc(1)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(scale, Camera(Renderer(1))->GetParallelScale(), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("The camera keeps its position on the plane",
                           (position - controller->GetCameraPositionOnPlane()).GetNorm() < 1e-9);
  }

  void Switch_BackToTwoD_LinkedSliceFollowsGroup()
  {
    for (const std::size_t index : { std::size_t(0), std::size_t(1) })
    {
      m_Editor->SetViewDirection(CellId(index), mitk::AnatomicalPlane::Axial);
      m_Editor->SetSyncLink(CellId(index), QmitkMxNSyncDimension::Slice, "nav");
    }
    Snc(1)->GetStepper()->SetPos(1);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    // The group moves on while the cell's slice link is inactive.
    Snc(0)->GetStepper()->SetPos(5);

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group's slice, not the remembered one", 5u, Snc(1)->GetStepper()->GetPos());
  }

  void Switch_BackToTwoD_UnlinkedSliceShowsItsCursor()
  {
    // The crosshair stays on 'global', so another cell moves the cursor while this one renders 3D.
    m_Editor->ClearSyncLink(CellId(1), QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the cell is in no slice group",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice).has_value());
    this->Snc(1)->GetStepper()->SetPos(1);
    mitk::Point3D index;
    index[0] = 12.0;
    index[1] = 6.0;
    index[2] = 4.0;
    mitk::Point3D cursor;
    m_Image->GetGeometry()->IndexToWorld(index, cursor);
    const auto cursorSlice = QmitkMxNTest::DisplayedSliceThrough(this->Renderer(1), cursor);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the cursor lies off the slice the cell shows",
                           cursorSlice != QmitkMxNTest::ShownSlice(this->Renderer(1)));

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetCursor(CellId(0), cursor);
    const auto threeDCursor = m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, CellId(1));
    CPPUNIT_ASSERT_MESSAGE("Fixture: the 3D cell's cursor moved along", mitk::Equal(cursor, threeDCursor));

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Alone in its slice group, the cell shows the slice through its cursor",
                                 cursorSlice, QmitkMxNTest::ShownSlice(this->Renderer(1)));
  }

  void Switch_DirectionChangedInThreeD_FitsTheNewPlane()
  {
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Axial);
    Snc(1)->GetStepper()->SetPos(1);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Sagittal);

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    auto* stepper = Snc(1)->GetStepper();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A slice of the axial plane means nothing on the sagittal one",
                                 stepper->GetSteps() / 2, stepper->GetPos());
  }

  void Switch_GeometryChangedInThreeD_ShowsTheGroupsCutPoint()
  {
    Snc(1)->GetStepper()->SetPos(1);
    CPPUNIT_ASSERT_MESSAGE("precondition: off the middle slice", 1u != Snc(1)->GetStepper()->GetSteps() / 2);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    const auto tilted = Tilted(m_Image);
    mitk::RenderingManager::GetInstance()->InitializeView(Renderer(1)->GetRenderWindow(), tilted->GetTimeGeometry());

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    // A slice index of other data means nothing here; the cell's slice group holds the position.
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The cell shows its slice group's cut point on the new geometry",
                                 QmitkMxNTest::DisplayedSliceThrough(Renderer(1), m_Editor->GetCutPoint(CellId(1))),
                                 QmitkMxNTest::ShownSlice(Renderer(1)));
  }

  void Switch_FreeToTwoD_TakesNearestPlane()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Coronal);
    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Azimuth(10.0); });
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);
    CPPUNIT_ASSERT(ViewDirection::Coronal == m_Editor->GetViewDirection(CellId(1)));
  }

  void Switch_KeepsTimeStep()
  {
    const auto image4D = mitk::ImageGenerator::GenerateRandomImage<short>(16, 12, 8, 4);
    this->InitializeCells(*m_Editor, image4D->GetTimeGeometry());
    auto* stepper = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetStepper();
    stepper->SetPos(2);

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    CPPUNIT_ASSERT_EQUAL(2u, stepper->GetPos());
    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);
    CPPUNIT_ASSERT_EQUAL(2u, stepper->GetPos());
  }

  /** Gives the editor's image node four time steps, initializes the cells to it and selects
   *  step 2. A plane change initializes from the visible data's bounds, so the 4D image must be
   *  the data the node shows; with empty bounds nothing would be initialized and no time reset. */
  mitk::Stepper* SelectStepTwoOfFourDImage()
  {
    const auto image4D = mitk::ImageGenerator::GenerateRandomImage<short>(16, 12, 8, 4);
    m_ImageNode->SetData(image4D);
    this->InitializeCells(*m_Editor, image4D->GetTimeGeometry());
    auto* stepper = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetStepper();
    stepper->SetPos(2);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Precondition: step 2 is selected", 2u, stepper->GetPos());
    return stepper;
  }

  void ViewDirection_TwoD_KeepsTimeStep()
  {
    auto* stepper = this->SelectStepTwoOfFourDImage();

    m_Editor->SetViewDirection(CellId(0), ViewDirection::Coronal);

    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell turned coronal",
                           ViewDirection::Coronal == m_Editor->GetViewDirection(CellId(0)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A plane change keeps the time step", 2u, stepper->GetPos());
  }

  void OrientationJoin_TurnsTwoD_KeepsTimeStep()
  {
    m_Editor->SetViewDirection(CellId(0), ViewDirection::Axial);
    m_Editor->SetViewDirection(CellId(1), ViewDirection::Coronal);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "o");
    auto* stepper = this->SelectStepTwoOfFourDImage();

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "o");

    CPPUNIT_ASSERT_MESSAGE("Precondition: the joiner took the group's plane",
                           ViewDirection::Axial == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Joining an orientation group keeps the time step", 2u, stepper->GetPos());
  }

  void ViewDirection_ThreeDWithTwoDOrientationPeer_KeepsTimeStep()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "o");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "o");
    auto* stepper = this->SelectStepTwoOfFourDImage();

    m_Editor->SetViewDirection(CellId(0), ViewDirection::Sagittal);

    CPPUNIT_ASSERT_MESSAGE("Precondition: the 2D peer turned sagittal",
                           ViewDirection::Sagittal == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A 3D direction change relayed to a 2D peer keeps the time step", 2u,
                                 stepper->GetPos());
  }

  void Switch_EmitsSyncLinksChanged()
  {
    int notifications = 0;
    QObject::connect(m_Editor.get(), &QmitkMxNMultiWidget::SyncLinksChanged, [&notifications]() { ++notifications; });
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    CPPUNIT_ASSERT_EQUAL(1, notifications);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("No change, no notification", 1, notifications);
  }

  void SwitchByRenderWindowManager(const std::string& direction, mitk::BaseRenderer* renderer) const
  {
    mitk::RenderWindowViewDirectionController controller;
    controller.SetDataStorage(m_DataStorage);
    controller.SetControlledRenderer({ renderer });
    controller.SetViewDirectionOfRenderer(direction, renderer);
  }

  void ExternalSwitch_FreeThreeDToAxial_LeavesFree()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), ViewDirection::Free);
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));

    this->SwitchByRenderWindowManager("axial", Renderer(1));

    CPPUNIT_ASSERT(RenderMode::TwoD == m_Editor->GetRenderMode(CellId(1)));
    CPPUNIT_ASSERT(ViewDirection::Free != m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT(ViewDirection::Axial == m_Editor->GetViewDirection(CellId(1)));

    const auto saved = m_Editor->SerializeLayout();
    // The saved ids carry the name "mxn", which only one live widget may hold.
    m_Editor.reset();
    auto other = this->MakeEditor("mxn");
    CPPUNIT_ASSERT_NO_THROW(other->ApplyLayout(saved));
  }

  void ExternalSwitch_TwoDToThreeD_InstallsMxNStyle()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT(nullptr == Style(Renderer(1)));

    this->SwitchByRenderWindowManager("3D", Renderer(1));

    CPPUNIT_ASSERT(RenderMode::ThreeD == m_Editor->GetRenderMode(CellId(1)));
    CPPUNIT_ASSERT_MESSAGE("The cell navigates with the MxN interactor style", nullptr != Style(Renderer(1)));
    CPPUNIT_ASSERT(m_Editor->IsRotationLocked(CellId(1)));
  }

  void ExternalSwitch_CanonicalThreeDToAxial_JoinsSliceGroup()
  {
    for (const std::size_t index : { std::size_t(0), std::size_t(1) })
    {
      m_Editor->SetViewDirection(CellId(index), mitk::AnatomicalPlane::Axial);
      m_Editor->SetSyncLink(CellId(index), QmitkMxNSyncDimension::Slice, "nav");
    }
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    Snc(0)->GetStepper()->SetPos(1);
    CPPUNIT_ASSERT_MESSAGE("precondition: off the middle slice", 1u != Snc(0)->GetStepper()->GetSteps() / 2);

    this->SwitchByRenderWindowManager("axial", Renderer(1));

    CPPUNIT_ASSERT(RenderMode::TwoD == m_Editor->GetRenderMode(CellId(1)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The cell converges on its slice group again", 1u, Snc(1)->GetStepper()->GetPos());
  }

  void ExternalSwitch_ThreeDBeforeRender_TakesGroupZoom()
  {
    Camera(Renderer(0))->SetParallelScale(5.0);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    // Nothing renders in between, so the cell still has the MxN interactor
    // style and only the recorded render mode tells the switch.
    CPPUNIT_ASSERT_MESSAGE("precondition: the MxN style is still installed", nullptr != Style(Renderer(1)));
    this->SwitchByRenderWindowManager("3D", Renderer(1));

    CPPUNIT_ASSERT(RenderMode::ThreeD == m_Editor->GetRenderMode(CellId(1)));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(5.0, HalfHeight(Renderer(1)), 1e-6);
  }

  void ExternalSwitch_TwoDInBetween_ForgetsTheTwoDView()
  {
    // Initialized like the Render Window Manager does, so only a remembered
    // 2D view that outlived its 2D phase could put the cell back on slice 1.
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Axial);
    mitk::RenderingManager::GetInstance()->InitializeViewByBoundingObjects(Renderer(1)->GetRenderWindow(), m_DataStorage);
    Snc(1)->GetStepper()->SetPos(1);
    CPPUNIT_ASSERT_MESSAGE("precondition: off the middle slice", 1u != Snc(1)->GetStepper()->GetSteps() / 2);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    this->SwitchByRenderWindowManager("axial", Renderer(1));
    Snc(1)->GetStepper()->SetPos(2);
    this->SwitchByRenderWindowManager("3D", Renderer(1));

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    CPPUNIT_ASSERT_MESSAGE("No slice of an earlier 2D phase", 1u != Snc(1)->GetStepper()->GetPos());
  }

  void Lifecycle_ReusedIdOfFreeCell_IsCanonical()
  {
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(2), ViewDirection::Free);
    m_Editor->SetLayout(1, 2);
    m_Editor->SetLayout(1, 3);

    CPPUNIT_ASSERT(nullptr != m_Editor->GetRenderWindowWidget(CellId(2)));
    CPPUNIT_ASSERT(ViewDirection::Free != m_Editor->GetViewDirection(CellId(2)));
    CPPUNIT_ASSERT(RenderMode::TwoD == m_Editor->GetRenderMode(CellId(2)));
  }

  void Rotation_Azimuth_TurnsCellFree()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Azimuth(10.0); });
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
  }

  void Rotation_Roll_TurnsCellFree()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Roll(10.0); });
    CPPUNIT_ASSERT_MESSAGE("A change of view-up alone is a rotation",
                           ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
  }

  void Rotation_Dolly_KeepsDirection()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    const auto before = m_Editor->GetViewDirection(CellId(1));
    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Dolly(1.5); });
    CPPUNIT_ASSERT(before == m_Editor->GetViewDirection(CellId(1)));
  }

  void Rotation_LinkedCell_StaysCanonical()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Azimuth(10.0); });
    CPPUNIT_ASSERT(ViewDirection::Free != m_Editor->GetViewDirection(CellId(1)));
  }

  void Reinit_RestoresDirection()
  {
    // Sagittal: coronal coincides with the anterior view the reset produces.
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Sagittal);
    const auto expected = this->StandardPlane(mitk::AnatomicalPlane::Sagittal, m_Image->GetTimeGeometry());

    mitk::RenderingManager::GetInstance()->InitializeView(
      Renderer(1)->GetRenderWindow(), m_Image->GetTimeGeometry(), true);
    AssertLooksAt(Renderer(1), expected, "after a reset");

    mitk::RenderingManager::GetInstance()->InitializeViewByBoundingObjects(Renderer(1)->GetRenderWindow(), m_DataStorage);
    AssertLooksAt(Renderer(1), expected, "after a reset to the data bounds");
  }

  void Reinit_LeavesFreeCellAlone()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), ViewDirection::Free);
    Camera(Renderer(1))->Azimuth(25.0);
    const auto dop = DirectionOfProjection(Renderer(1));

    mitk::RenderingManager::GetInstance()->InitializeView(
      Renderer(1)->GetRenderWindow(), m_Image->GetTimeGeometry(), false);
    CPPUNIT_ASSERT_MESSAGE("A view initialization without reset keeps the free camera",
                           Near(dop, DirectionOfProjection(Renderer(1))));
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
  }

  void Reinit_AfterLoad_RestoresDirection()
  {
    m_Editor->ApplyLayout(ThreeDDoc());
    mitk::RenderingManager::GetInstance()->InitializeViewByBoundingObjects(
      Renderer(QStringLiteral("mxn__slice"))->GetRenderWindow(), m_DataStorage);
    mitk::RenderingManager::GetInstance()->InitializeViewByBoundingObjects(
      Renderer(QStringLiteral("mxn__volume"))->GetRenderWindow(), m_DataStorage);

    const auto* slicePlane =
      m_Editor->GetRenderWindowWidget("mxn__slice")->GetSliceNavigationController()->GetCurrentPlaneGeometry();
    AssertLooksAt(Renderer(QStringLiteral("mxn__volume")), slicePlane, "loaded 3D cell after its first reinit");
  }

  void Reinit_TwoEditors_EachKeepsItsDirection()
  {
    auto other = this->MakeEditor("other");
    other->SetLayout(1, 1);
    const auto otherId = QStringLiteral("other__widget0");
    auto* otherRenderer = mitk::BaseRenderer::GetInstance(
      other->GetRenderWindowWidget(otherId)->GetRenderWindow()->GetVtkRenderWindow());
    mitk::RenderingManager::GetInstance()->InitializeView(otherRenderer->GetRenderWindow(), m_Image->GetTimeGeometry());
    other->SetRenderMode(otherId, RenderMode::ThreeD);
    other->SetViewDirection(otherId, mitk::AnatomicalPlane::Axial);

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Sagittal);

    const auto axial = this->StandardPlane(mitk::AnatomicalPlane::Axial, m_Image->GetTimeGeometry());
    const auto sagittal = this->StandardPlane(mitk::AnatomicalPlane::Sagittal, m_Image->GetTimeGeometry());
    mitk::RenderingManager::GetInstance()->InitializeViews(m_Image->GetTimeGeometry());

    AssertLooksAt(Renderer(1), sagittal, "first editor's 3D cell");
    AssertLooksAt(otherRenderer, axial, "second editor's 3D cell");
  }

  void Applicability_PerRenderMode()
  {
    for (int slot = 0; slot < QmitkMxNSyncAxisCount; ++slot)
    {
      CPPUNIT_ASSERT(m_Editor->IsAxisApplicable(CellId(0), *QmitkMxNSyncAxisFromSlot(slot)));
    }
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    for (int slot = 0; slot < QmitkMxNSyncAxisCount; ++slot)
    {
      const auto axis = *QmitkMxNSyncAxisFromSlot(slot);
      const bool expected = QmitkMxNSyncAxis::Pan == axis || QmitkMxNSyncAxis::Zoom == axis
                            || QmitkMxNSyncAxis::Orientation == axis || QmitkMxNSyncAxis::Selection == axis
                            || QmitkMxNSyncAxis::Time == axis;
      CPPUNIT_ASSERT_EQUAL_MESSAGE("slot " + std::to_string(slot), expected,
                                   m_Editor->IsAxisApplicable(CellId(0), axis));
    }
    CPPUNIT_ASSERT_THROW(m_Editor->IsAxisApplicable("mxn__nowhere", QmitkMxNSyncAxis::Pan), mitk::Exception);
  }

  void Time_AppliesTo2DAnd3D()
  {
    // Every window follows the application's time, whatever it renders.
    CPPUNIT_ASSERT(m_Editor->IsAxisApplicable(CellId(0), QmitkMxNSyncAxis::Time));
    CPPUNIT_ASSERT_EQUAL(std::string("global"), m_Editor->ResolveCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Time));
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    CPPUNIT_ASSERT(m_Editor->IsAxisApplicable(CellId(0), QmitkMxNSyncAxis::Time));
    CPPUNIT_ASSERT_EQUAL(std::string("global"), m_Editor->ResolveCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Time));
    CPPUNIT_ASSERT_MESSAGE("A 3D window shares Time with the others",
                           m_Editor->CellsSharingAxis(QStringLiteral("global"), QmitkMxNSyncAxis::Time)
                             .contains(CellId(0)));
  }

  static double HalfHeight(mitk::BaseRenderer* renderer)
  {
    return QmitkMxN3DCamera::VisibleHalfHeight(Camera(renderer));
  }

  void Zoom_ThreeDAnchor_ConvergesTwoDToItsHalfHeight()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    Camera(Renderer(0))->Dolly(1.7);
    Camera(Renderer(1))->SetParallelScale(7.0);
    const double threeDHalfHeight = HalfHeight(Renderer(0));
    CPPUNIT_ASSERT_MESSAGE("precondition: the cells differ", std::abs(threeDHalfHeight - 7.0) > 1e-3);

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav", 2.0);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(threeDHalfHeight, HalfHeight(Renderer(0)), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(threeDHalfHeight / 2.0, Camera(Renderer(1))->GetParallelScale(), 1e-9);
  }

  void Zoom_SwitchToThreeD_KeepsGroupZoom()
  {
    Camera(Renderer(0))->SetParallelScale(5.0);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav");

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(5.0, HalfHeight(Renderer(1)), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(5.0, Camera(Renderer(0))->GetParallelScale(), 1e-9);
  }

  void Gate_PanGroup_ThreeDNeverSeeds()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    auto* controller = Renderer(1)->GetCameraController();
    m_Editor->SetCamera(CellId(1), [](mitk::BaseRenderer* renderer)
    {
      mitk::Point2D target;
      target[0] = 3.0;
      target[1] = 2.0;
      renderer->GetCameraController()->MoveCameraToPoint(target);
    });
    const auto before = controller->GetCameraPositionOnPlane();

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");
    CPPUNIT_ASSERT((before - controller->GetCameraPositionOnPlane()).GetNorm() < 1e-9);
  }

  void Gate_PanLink_MovesNoCamera()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    const auto focalPoint = FocalPoint(Renderer(1));
    const auto twoD = Renderer(0)->GetCameraController()->GetCameraPositionOnPlane();

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");

    CPPUNIT_ASSERT((focalPoint - FocalPoint(Renderer(1))).GetNorm() < 1e-9);
    CPPUNIT_ASSERT((twoD - Renderer(0)->GetCameraController()->GetCameraPositionOnPlane()).GetNorm() < 1e-9);
  }

  /** Off the image's centre in every coordinate, so a seed shows whichever way a cell cuts. */
  static mitk::Point3D OffCentre()
  {
    mitk::Point3D point;
    point[0] = 12.0;
    point[1] = 2.0;
    point[2] = 6.0;
    return point;
  }

  void Gate_SliceGroup_ThreeDNeverSeeds()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    CPPUNIT_ASSERT_THROW_MESSAGE("A 3D member gives the group no cut point", m_Editor->GetCutPoint(CellId(0)),
                                 mitk::Exception);

    m_Editor->SetSelectedPosition(OffCentre(), mitk::SelectedPositionScope::Window, CellId(1));
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");

    CPPUNIT_ASSERT_MESSAGE("The first member that shows slices seeds the group",
                           mitk::Equal(OffCentre(), m_Editor->GetCutPoint(CellId(1)), 1e-9, false));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The joiner keeps its slice", QmitkMxNTest::DisplayedSliceThrough(Renderer(1), OffCentre()),
                                 QmitkMxNTest::ShownSlice(Renderer(1)));
  }

  void Gate_CrosshairGroup_ThreeDCarriesItsCursor()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    const auto cursor = m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, CellId(0));
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Crosshair, "cx");

    m_Editor->SetSelectedPosition(OffCentre(), mitk::SelectedPositionScope::Window, CellId(1));
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");

    CPPUNIT_ASSERT_MESSAGE("A 3D cell takes its cursor into a new crosshair group",
                           mitk::Equal(cursor, m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, CellId(0)),
                                       1e-9, false));
  }

  QmitkRenderWindow* Window(std::size_t index) const
  {
    return m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow();
  }

  void Activate(std::size_t index)
  {
    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(CellId(index)));
  }

  void Routing_ThreeD_PrefersActiveThenFirst()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);

    this->Activate(0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("first 3D cell in document order", Window(1), m_Editor->GetRenderWindow("3d"));
    this->Activate(2);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the active 3D cell", Window(2), m_Editor->GetRenderWindow("3d"));
  }

  void Routing_Axial_PrefersTwoD()
  {
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    this->Activate(0);
    CPPUNIT_ASSERT_EQUAL(Window(1), m_Editor->GetRenderWindow("axial"));
    CPPUNIT_ASSERT_EQUAL(Window(1), m_Editor->GetRenderWindow(mitk::AnatomicalPlane::Coronal));
    this->Activate(2);
    CPPUNIT_ASSERT_EQUAL(Window(2), m_Editor->GetRenderWindow("sagittal"));
  }

  void Routing_NoThreeDCell_ReturnsActive()
  {
    this->Activate(1);
    CPPUNIT_ASSERT_EQUAL(Window(1), m_Editor->GetRenderWindow("3d"));
    CPPUNIT_ASSERT_EQUAL(Window(1), m_Editor->GetRenderWindow("axial"));
  }

  void InitializeViews_ThreeDActive_KeepsEveryCellsSlice()
  {
    // Cell 2 alone in its slice group, so the two 2D cells show different
    // slices; a position off the volume's center tells them apart.
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    m_Editor->ClearSyncLink(CellId(2), QmitkMxNSyncDimension::Slice);
    mitk::Point3D position;
    position[0] = 2.0;
    position[1] = 2.0;
    position[2] = 2.0;
    m_Editor->SetSelectedPosition(position, mitk::SelectedPositionScope::Window, CellId(1));
    const auto slice1 = Snc(1)->GetStepper()->GetPos();
    const auto slice2 = Snc(2)->GetStepper()->GetPos();
    CPPUNIT_ASSERT_MESSAGE("precondition: the cells show different slices", slice1 != slice2);

    this->Activate(0);
    m_Editor->InitializeViews(m_Image->GetTimeGeometry(), false);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A re-initialization without fit keeps the first 2D cell's slice", slice1,
                                 Snc(1)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("No position is broadcast to the other cells", slice2,
                                 Snc(2)->GetStepper()->GetPos());
  }

  /** A volume whose extents differ from the fixture image's. */
  static mitk::Image::Pointer LargerImage()
  {
    return mitk::ImageGenerator::GenerateGradientImage<short>(32, 24, 16, 1.0f, 1.0f, 1.0f);
  }

  static bool SameGeometry(const mitk::TimeGeometry* actual, const mitk::TimeGeometry* expected)
  {
    return nullptr != actual && nullptr != expected && mitk::Equal(*actual, *expected, mitk::eps, false);
  }

  void InitializeViews_ThreeDActive_InitializesFirstTwoDCell()
  {
    const auto larger = LargerImage();
    CPPUNIT_ASSERT_MESSAGE("precondition: the 2D cell shows another geometry",
                           !SameGeometry(this->Snc(1)->GetInputWorldTimeGeometry(), larger->GetTimeGeometry()));

    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    this->Activate(0);
    m_Editor->InitializeViews(larger->GetTimeGeometry(), false);

    CPPUNIT_ASSERT_MESSAGE("The first 2D cell takes the geometry although a 3D cell is active",
                           SameGeometry(this->Snc(1)->GetInputWorldTimeGeometry(), larger->GetTimeGeometry()));
  }

  void InitializeViews_ThreeDActive_ThreeDCellTakesGeometryAcrossRoundTrip()
  {
    const auto larger = LargerImage();
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    this->Activate(0);
    m_Editor->InitializeViews(larger->GetTimeGeometry(), false);

    CPPUNIT_ASSERT_MESSAGE("The active 3D cell takes the geometry",
                           SameGeometry(this->Snc(0)->GetInputWorldTimeGeometry(), larger->GetTimeGeometry()));

    m_Editor->SetRenderMode(CellId(0), RenderMode::TwoD);
    CPPUNIT_ASSERT_MESSAGE("Back in 2D, the cell shows the new geometry, not the one it had before",
                           SameGeometry(this->Snc(0)->GetInputWorldTimeGeometry(), larger->GetTimeGeometry()));
  }

  void InitializeViews_AllThreeD_InitializesActive()
  {
    const auto larger = LargerImage();
    for (std::size_t index = 0; index < 3; ++index)
    {
      m_Editor->SetRenderMode(CellId(index), RenderMode::ThreeD);
    }
    this->Activate(1);

    CPPUNIT_ASSERT_NO_THROW_MESSAGE("Without a 2D cell, the active 3D cell stands in for it",
                                    m_Editor->InitializeViews(larger->GetTimeGeometry(), false));
    CPPUNIT_ASSERT_MESSAGE("The active 3D cell takes the geometry",
                           SameGeometry(this->Snc(1)->GetInputWorldTimeGeometry(), larger->GetTimeGeometry()));
  }

  void SelectedPosition_EmptyNameFollowsTwoDCellWhileThreeDIsActive()
  {
    // The 3D cell alone in its crosshair group, so its cursor can differ from the 2D cell's.
    m_Editor->ClearSyncLink(CellId(0), QmitkMxNSyncDimension::Crosshair);
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    mitk::Point3D position;
    position[0] = 2.0;
    position[1] = 2.0;
    position[2] = 2.0;
    m_Editor->SetSelectedPosition(position, mitk::SelectedPositionScope::Window, CellId(1));
    const auto twoDPosition = m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, CellId(1));
    CPPUNIT_ASSERT_MESSAGE("precondition: the 3D cell's position is stale",
                           !mitk::Equal(twoDPosition,
                                        m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, CellId(0))));

    this->Activate(0);
    CPPUNIT_ASSERT_MESSAGE("The active window is the first 2D cell while a 3D cell is active",
                           mitk::Equal(twoDPosition, m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::ActiveWindow)));

    this->Activate(1);
    CPPUNIT_ASSERT_MESSAGE("The active window is the active cell when it is 2D",
                           mitk::Equal(twoDPosition, m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::ActiveWindow)));
  }

  static QmitkMxNSyncBarcodeWidget::AxisSlot SlotOf(const QList<QmitkMxNSyncBarcodeWidget::AxisSlot>& axisSlots,
                                                    QmitkMxNSyncAxis axis)
  {
    for (const auto& slot : axisSlots)
    {
      if (axis == slot.axis)
      {
        return slot;
      }
    }
    CPPUNIT_FAIL("the barcode has no slot for the axis");
    return {};
  }

  void ThreeD_PanOffsetIsKeptButNotShown()
  {
    mitk::Vector2D pan;
    pan[0] = 5.0;
    pan[1] = -3.0;
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav", pan);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav", 2.0);

    auto axisSlots = m_Editor->BuildBarcodeSlots(CellId(1));
    CPPUNIT_ASSERT_MESSAGE("precondition: in 2D the pan offset is shown",
                           SlotOf(axisSlots, QmitkMxNSyncAxis::Pan).hasOffset);

    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);

    axisSlots = m_Editor->BuildBarcodeSlots(CellId(1));
    const auto panSlot = SlotOf(axisSlots, QmitkMxNSyncAxis::Pan);
    CPPUNIT_ASSERT_MESSAGE("A pan link stays applicable to a 3D cell and keeps its hue",
                           panSlot.applicable && panSlot.color.isValid());
    CPPUNIT_ASSERT_MESSAGE("A pan offset has no effect on a 3D cell, so the slot does not mark one",
                           !panSlot.hasOffset);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A pan offset has no effect on a 3D cell, so the slot does not word one",
                                 std::string(), panSlot.offsetText.toStdString());
    CPPUNIT_ASSERT_MESSAGE("The tooltip says the offset is kept for the 2D views: " + panSlot.tooltip.toStdString(),
                           panSlot.tooltip.contains(QStringLiteral("kept")));

    const auto zoomSlot = SlotOf(axisSlots, QmitkMxNSyncAxis::Zoom);
    CPPUNIT_ASSERT_MESSAGE("A zoom offset still applies to a 3D cell and is shown", zoomSlot.hasOffset);
    CPPUNIT_ASSERT_MESSAGE("The zoom offset is worded", !zoomSlot.offsetText.isEmpty());

    m_Editor->SetRenderMode(CellId(1), RenderMode::TwoD);

    const auto link = m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan);
    CPPUNIT_ASSERT_MESSAGE("The pan link survives the round trip",
                           link.has_value() && std::holds_alternative<mitk::Vector2D>(link->offset));
    const auto stored = std::get<mitk::Vector2D>(link->offset);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The stored pan offset is never cleared", 5.0, stored[0], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The stored pan offset is never cleared", -3.0, stored[1], 1e-9);
    CPPUNIT_ASSERT_MESSAGE("Back in 2D the pan offset is shown again",
                           SlotOf(m_Editor->BuildBarcodeSlots(CellId(1)), QmitkMxNSyncAxis::Pan).hasOffset);
  }

  // --- Camera synchronization ----------------------------------------------

  void Math_VisibleHalfHeight_ParallelAndPerspective()
  {
    auto camera = vtkSmartPointer<vtkCamera>::New();
    camera->ParallelProjectionOn();
    camera->SetParallelScale(12.5);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12.5, QmitkMxN3DCamera::VisibleHalfHeight(camera), 1e-12);

    camera->ParallelProjectionOff();
    camera->SetViewAngle(90.0);
    camera->SetPosition(0.0, 0.0, 40.0);
    camera->SetFocalPoint(0.0, 0.0, 0.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(40.0, QmitkMxN3DCamera::VisibleHalfHeight(camera), 1e-9);
  }

  void Math_Zoom_DividesHalfHeight()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    const double before = HalfHeight(Renderer(1));
    const auto focalPoint = FocalPoint(Renderer(1));
    QmitkMxN3DCamera::Zoom(Renderer(1)->GetVtkRenderer(), 2.5);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(before / 2.5, HalfHeight(Renderer(1)), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("A zoom keeps the focal point", (focalPoint - FocalPoint(Renderer(1))).GetNorm() < 1e-9);
  }

  void Math_PlaneAndWorldVectors()
  {
    const auto tilted = Tilted(m_Image);
    const auto plane = this->StandardPlane(mitk::AnatomicalPlane::Coronal, tilted->GetTimeGeometry());
    mitk::Vector2D planeVector;
    planeVector[0] = 3.0;
    planeVector[1] = -2.0;
    const auto world = QmitkMxN3DCamera::PlaneToWorld(*plane, planeVector);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(planeVector.GetNorm(), world.GetNorm(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, world * plane->GetNormal(), 1e-9);
    const auto back = QmitkMxN3DCamera::WorldToPlane(*plane, world);
    CPPUNIT_ASSERT((back - planeVector).GetNorm() < 1e-9);

    auto normal = plane->GetNormal();
    normal.Normalize();
    const auto projected = QmitkMxN3DCamera::WorldToPlane(*plane, world + normal * 4.0);
    CPPUNIT_ASSERT_MESSAGE("The normal part is dropped", (projected - planeVector).GetNorm() < 1e-9);
  }

  /** Links cells 1 and 2 (both 3D) on pan and zoom. */
  void LinkThreeDPair()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom })
    {
      m_Editor->SetSyncLink(CellId(1), dimension, "nav");
      m_Editor->SetSyncLink(CellId(2), dimension, "nav");
    }
  }

  static mitk::Vector3D WorldVector(double x, double y, double z)
  {
    mitk::Vector3D v;
    v[0] = x;
    v[1] = y;
    v[2] = z;
    return v;
  }

  static void Step(mitk::BaseRenderer* renderer)
  {
    Style(renderer)->InvokeEvent(vtkCommand::InteractionEvent);
  }

  void Relay_ThreeDToThreeD_StepsAddUpOnce()
  {
    this->LinkThreeDPair();
    const auto focalPoint = FocalPoint(Renderer(2));
    const double halfHeight = HalfHeight(Renderer(2));
    auto* style = Style(Renderer(1));
    auto* senderRenderer = Renderer(1)->GetVtkRenderer();

    style->InvokeEvent(vtkCommand::StartInteractionEvent);
    QmitkMxN3DCamera::Translate(senderRenderer, WorldVector(2.0, 0.0, 1.0));
    Step(Renderer(1));
    QmitkMxN3DCamera::Translate(senderRenderer, WorldVector(0.0, -3.0, 0.0));
    Camera(Renderer(1))->Dolly(1.25);
    Step(Renderer(1));
    Camera(Renderer(1))->Dolly(1.6);
    style->InvokeEvent(vtkCommand::EndInteractionEvent);

    const auto moved = FocalPoint(Renderer(2)) - focalPoint;
    CPPUNIT_ASSERT_MESSAGE("moved " + ToString(moved), Near(moved, WorldVector(2.0, -3.0, 1.0)));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(halfHeight / (1.25 * 1.6), HalfHeight(Renderer(2)), 1e-9);
  }

  void Relay_ThreeDToThreeD_WheelWithoutSteps()
  {
    this->LinkThreeDPair();
    const double halfHeight = HalfHeight(Renderer(2));
    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Dolly(1.5); });
    CPPUNIT_ASSERT_DOUBLES_EQUAL(halfHeight / 1.5, HalfHeight(Renderer(2)), 1e-9);
  }

  void Relay_ThreeDToTwoD_PanFollowsInPlanePart()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");
    auto* controller = Renderer(0)->GetCameraController();
    const auto before = controller->GetCameraPositionOnPlane();
    const auto* plane = Renderer(0)->GetCurrentWorldPlaneGeometry();
    auto normal = plane->GetNormal();
    normal.Normalize();
    mitk::Vector2D inPlane;
    inPlane[0] = 1.5;
    inPlane[1] = -1.0;
    const auto world = QmitkMxN3DCamera::PlaneToWorld(*plane, inPlane) + normal * 2.0;

    Gesture(Renderer(1), [&](vtkCamera*) { QmitkMxN3DCamera::Translate(Renderer(1)->GetVtkRenderer(), world); });

    const auto moved = controller->GetCameraPositionOnPlane() - before;
    CPPUNIT_ASSERT_DOUBLES_EQUAL(inPlane[0], moved[0], 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(inPlane[1], moved[1], 1e-6);
  }

  /**
   * Gives a 2D cell the window size and the camera setup of a first render. Headless, a VTK
   * window has no size, and without one Core's constrained panning clamps nothing.
   */
  void GiveDisplay(std::size_t index) const
  {
    auto* window = this->Window(index);
    window->GetVtkRenderWindow()->SetSize(200, 200);
    window->GetRenderer()->PrepareRender();
  }

  bool IsPanLimited(std::size_t index) const
  {
    const auto projection = m_Editor->GetCameraProjection(CellId(index));
    CPPUNIT_ASSERT_MESSAGE("The cell has a camera", projection.has_value());
    return projection->panMissMm > 1e-6;
  }

  void Relay_ThreeDToTwoD_PanMovesTheGroupValue_NotAClamp()
  {
    for (const std::size_t index : { std::size_t(0), std::size_t(2) })
    {
      m_Editor->SetViewDirection(CellId(index), mitk::AnatomicalPlane::Axial);
    }
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    for (const std::size_t index : { std::size_t(0), std::size_t(2) })
    {
      this->GiveDisplay(index);
      // Zoomed in, so the cell can pan in both directions.
      m_Editor->SetCamera(CellId(index), [](mitk::BaseRenderer* renderer)
      { renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(2.0); });
    }
    mitk::Vector2D offset;
    offset[0] = 100.0;
    offset[1] = 0.0;
    // Cell 2 links first, so the group takes its value from a cell that can show it; with its
    // offset, cell 0 shows the value beyond its panning range.
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav", offset);
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 0 is pan-limited", this->IsPanLimited(0));
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 2 shows the group's value", !this->IsPanLimited(2));
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 0 comes first in the editor's window order, which the relay follows",
                           CellId(0) == m_Editor->GetRenderWindowWidgets().begin()->first);

    auto* controller = this->Renderer(2)->GetCameraController();
    const auto before = controller->GetCameraPositionOnPlane();
    const auto* plane = this->Renderer(2)->GetCurrentWorldPlaneGeometry();
    auto normal = plane->GetNormal();
    normal.Normalize();
    mitk::Vector2D inPlane;
    inPlane[0] = 1.5;
    inPlane[1] = -1.0;
    const auto world = QmitkMxN3DCamera::PlaneToWorld(*plane, inPlane) + normal * 2.0;

    auto* sender = this->Renderer(1);
    Gesture(sender, [&](vtkCamera*) { QmitkMxN3DCamera::Translate(sender->GetVtkRenderer(), world); });

    const auto moved = controller->GetCameraPositionOnPlane() - before;
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group's value moves by the gesture's in-plane step", inPlane[0], moved[0],
                                         1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group's value moves by the gesture's in-plane step", inPlane[1], moved[1],
                                         1e-6);
  }

  void Relay_ThreeDToTwoD_MixedPlanes_StepsTheValueOnItsOwnPlane()
  {
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Sagittal);
    m_Editor->SetViewDirection(CellId(2), mitk::AnatomicalPlane::Axial);
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    for (const std::size_t index : { std::size_t(0), std::size_t(2) })
    {
      this->GiveDisplay(index);
      // Zoomed in, so the cell can pan in both directions.
      m_Editor->SetCamera(CellId(index), [](mitk::BaseRenderer* renderer)
      { renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(2.0); });
    }
    // Cell 2 links first, so the group's value is taken on the axial plane; the sagittal cell 0
    // comes first in the window order.
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 0 comes first in the editor's window order",
                           CellId(0) == m_Editor->GetRenderWindowWidgets().begin()->first);

    auto* controller = this->Renderer(2)->GetCameraController();
    const auto before = controller->GetCameraPositionOnPlane();
    mitk::Vector2D inPlane;
    inPlane[0] = 1.5;
    inPlane[1] = -1.0;
    const auto world = QmitkMxN3DCamera::PlaneToWorld(*this->Renderer(2)->GetCurrentWorldPlaneGeometry(), inPlane);

    auto* sender = this->Renderer(1);
    Gesture(sender, [&](vtkCamera*) { QmitkMxN3DCamera::Translate(sender->GetVtkRenderer(), world); });

    const auto moved = controller->GetCameraPositionOnPlane() - before;
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The axial value moves by the gesture's axial step", inPlane[0], moved[0], 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The axial value moves by the gesture's axial step", inPlane[1], moved[1], 1e-6);

    const auto stepped = controller->GetCameraPositionOnPlane();
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Coronal);
    CPPUNIT_ASSERT_MESSAGE("The value still belongs to the axial plane, which cell 2 shows",
                           (stepped - controller->GetCameraPositionOnPlane()).GetNorm() < 1e-6);
  }

  void Relay_ThreeDPanAndDollyInOneStep_ProjectsOnce()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");
    auto* controller = this->Renderer(0)->GetCameraController();
    const auto before = controller->GetCameraPositionOnPlane();
    const double halfHeight = HalfHeight(this->Renderer(1));
    const auto* plane = this->Renderer(0)->GetCurrentWorldPlaneGeometry();
    auto normal = plane->GetNormal();
    normal.Normalize();
    mitk::Vector2D inPlane;
    inPlane[0] = 1.5;
    inPlane[1] = -1.0;
    const auto world = QmitkMxN3DCamera::PlaneToWorld(*plane, inPlane) + normal * 2.0;

    auto* style = Style(this->Renderer(1));
    style->InvokeEvent(vtkCommand::StartInteractionEvent);
    QmitkMxN3DCamera::Translate(this->Renderer(1)->GetVtkRenderer(), world);
    Camera(this->Renderer(1))->Dolly(1.25);
    int projections = 0;
    const auto connection = QObject::connect(m_Editor.get(), &QmitkMxNMultiWidget::GroupValuesProjected,
                                             [&projections]() { ++projections; });
    Step(this->Renderer(1));
    QObject::disconnect(connection);
    style->InvokeEvent(vtkCommand::EndInteractionEvent);

    const auto moved = controller->GetCameraPositionOnPlane() - before;
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 2D member pans by the in-plane part", inPlane[0], moved[0], 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 2D member pans by the in-plane part", inPlane[1], moved[1], 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The sender keeps its dolly", halfHeight / 1.25, HalfHeight(this->Renderer(1)),
                                         1e-9);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("One step that pans and zooms shows the new values once", 1, projections);
  }

  void Relay_ThreeDToTwoD_DollyZoomsTwoD()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "nav", 2.0);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav");
    const double scale = Camera(Renderer(0))->GetParallelScale();

    Gesture(Renderer(1), [](vtkCamera* camera) { camera->Dolly(1.25); });

    CPPUNIT_ASSERT_DOUBLES_EQUAL(scale / 1.25, Camera(Renderer(0))->GetParallelScale(), 1e-9);
  }

  template <typename TDisplayEvent, typename... TArgs>
  void Fire(std::size_t senderIndex, TArgs&&... args)
  {
    auto interactionEvent = mitk::InteractionEvent::New(Renderer(senderIndex));
    m_Editor->GetInteractionEventHandler()->InvokeEvent(TDisplayEvent(interactionEvent, std::forward<TArgs>(args)...));
  }

  void Relay_TwoDToThreeD_PanTranslatesByWorldVector()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "nav");
    auto* controller = Renderer(0)->GetCameraController();
    const auto twoDBefore = controller->GetCameraPositionOnPlane();
    const auto focalPoint = FocalPoint(Renderer(1));

    mitk::Vector2D moveVector;
    moveVector[0] = 1.0;
    moveVector[1] = 2.0;
    Fire<mitk::DisplayMoveEvent>(0, moveVector);

    const auto twoDMove = controller->GetCameraPositionOnPlane() - twoDBefore;
    CPPUNIT_ASSERT_MESSAGE("precondition: the 2D cell moved", twoDMove.GetNorm() > 1e-3);
    const auto expected = QmitkMxN3DCamera::PlaneToWorld(*Renderer(0)->GetCurrentWorldPlaneGeometry(), twoDMove);
    const auto moved = FocalPoint(Renderer(1)) - focalPoint;
    CPPUNIT_ASSERT_MESSAGE("moved " + ToString(moved) + ", expected " + ToString(expected), Near(moved, expected));
  }

  void Relay_TwoDToThreeD_ZoomStepsTheGroupValue_PastTheTwoDLimit()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav", 3.0);
    mitk::Point2D center;
    center.Fill(6.0);

    double twoDBefore = Camera(Renderer(0))->GetParallelScale();
    double threeDBefore = HalfHeight(Renderer(1));
    Fire<mitk::DisplayZoomEvent>(0, 2.0f, center);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(twoDBefore / 2.0, Camera(Renderer(0))->GetParallelScale(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(threeDBefore / 2.0, HalfHeight(Renderer(1)), 1e-9);

    // Zooming far out is clamped in the 2D cell, but the 3D cell can show the
    // whole step, so the group's value takes it.
    const float factor = 0.01f;
    twoDBefore = Camera(Renderer(0))->GetParallelScale();
    threeDBefore = HalfHeight(Renderer(1));
    Fire<mitk::DisplayZoomEvent>(0, factor, center);
    const double shownFactor = twoDBefore / Camera(Renderer(0))->GetParallelScale();
    CPPUNIT_ASSERT_MESSAGE("precondition: the 2D zoom was clamped", std::abs(shownFactor - factor) > 1e-3);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 3D cell follows the whole step", threeDBefore / factor,
                                         HalfHeight(Renderer(1)), 1e-6 * threeDBefore / factor);
    const auto twoD = m_Editor->GetCameraProjection(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("The 2D cell shows its limit", twoD.has_value() && twoD->zoomLimited);
  }

  void Relay_UnlinkedThreeDCell_MovesNoOtherCamera()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    const auto focalPoint = FocalPoint(Renderer(2));
    const double halfHeight = HalfHeight(Renderer(2));
    const double scale = Camera(Renderer(0))->GetParallelScale();

    Gesture(Renderer(1), [&](vtkCamera* camera)
    {
      camera->Dolly(1.4);
      QmitkMxN3DCamera::Translate(Renderer(1)->GetVtkRenderer(), WorldVector(1.0, 1.0, 1.0));
    });

    CPPUNIT_ASSERT((focalPoint - FocalPoint(Renderer(2))).GetNorm() < 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(halfHeight, HalfHeight(Renderer(2)), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(scale, Camera(Renderer(0))->GetParallelScale(), 1e-9);
  }

  /** Cell 1 3D 'free', rotated, alone in orientation group "orbit"; cell 2 3D sagittal. */
  void MakeFreeGroup()
  {
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(2), mitk::AnatomicalPlane::Sagittal);
    Gesture(Renderer(1), [](vtkCamera* camera)
    {
      camera->Azimuth(30.0);
      camera->Elevation(20.0);
      camera->OrthogonalizeViewUp();
    });
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "orbit");
  }

  void AssertSameDirection(mitk::BaseRenderer* a, mitk::BaseRenderer* b, const std::string& what)
  {
    CPPUNIT_ASSERT_MESSAGE(what + ": direction " + ToString(DirectionOfProjection(a)) + " vs "
                             + ToString(DirectionOfProjection(b)),
                           Near(DirectionOfProjection(a), DirectionOfProjection(b)));
    CPPUNIT_ASSERT_MESSAGE(what + ": view-up", Near(ViewUp(a), ViewUp(b)));
  }

  void FreeGroup_JoinerTakesAnchorDirection()
  {
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");

    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(2)));
    CPPUNIT_ASSERT(!m_Editor->IsRotationLocked(CellId(2)));
    AssertSameDirection(Renderer(1), Renderer(2), "joined");
  }

  void FreeGroup_RotationRelaysDirection()
  {
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");
    const auto focalPoint = FocalPoint(Renderer(2));

    auto* style = Style(Renderer(2));
    style->InvokeEvent(vtkCommand::StartInteractionEvent);
    Camera(Renderer(2))->Azimuth(15.0);
    Step(Renderer(2));
    AssertSameDirection(Renderer(2), Renderer(1), "during the drag");
    Camera(Renderer(2))->Roll(10.0);
    style->InvokeEvent(vtkCommand::EndInteractionEvent);

    AssertSameDirection(Renderer(2), Renderer(1), "after the drag");
    CPPUNIT_ASSERT_MESSAGE("The sender turns about its own focal point",
                           (focalPoint - FocalPoint(Renderer(2))).GetNorm() < 1e-9);
  }

  void FreeGroup_ResetMemberReturnsToGroup()
  {
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");
    const auto rotated = DirectionOfProjection(Renderer(1));
    const auto rotatedUp = ViewUp(Renderer(1));

    mitk::RenderingManager::GetInstance()->InitializeView(
      Renderer(2)->GetRenderWindow(), m_Image->GetTimeGeometry(), true);

    CPPUNIT_ASSERT_MESSAGE("The group keeps its rotation",
                           Near(rotated, DirectionOfProjection(Renderer(1))) && Near(rotatedUp, ViewUp(Renderer(1))));
    AssertSameDirection(Renderer(2), Renderer(1), "after a reset");
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(2)));
  }

  void FreeGroup_ResetFirstMember_ResetsGroup()
  {
    // The group follows its first member in layout order (cell 1), so
    // resetting that one resets the group's direction.
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");

    mitk::RenderingManager::GetInstance()->InitializeView(
      Renderer(1)->GetRenderWindow(), m_Image->GetTimeGeometry(), true);

    for (const std::size_t index : { std::size_t(1), std::size_t(2) })
    {
      const auto what = "member " + std::to_string(index);
      CPPUNIT_ASSERT_MESSAGE(what + " looks anterior, " + ToString(DirectionOfProjection(Renderer(index))),
                             Near(WorldVector(0.0, 1.0, 0.0), DirectionOfProjection(Renderer(index))));
      CPPUNIT_ASSERT_MESSAGE(what + " stays free", ViewDirection::Free == m_Editor->GetViewDirection(CellId(index)));
    }
  }

  void FreeGroup_TwoDJoin_ThrowsConflict()
  {
    this->MakeFreeGroup();
    CPPUNIT_ASSERT_THROW(m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "orbit"),
                         QmitkMxNOrientationConflictException);
    CPPUNIT_ASSERT(!m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT(ViewDirection::Free != m_Editor->GetViewDirection(CellId(0)));
  }

  void FreeGroup_MemberTurnsTwoD_LeavesGroup()
  {
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");

    m_Editor->SetRenderMode(CellId(2), RenderMode::TwoD);

    CPPUNIT_ASSERT_MESSAGE("A 2D cell cannot follow the free group",
                           !m_Editor->GetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT(ViewDirection::Free != m_Editor->GetViewDirection(CellId(2)));
    CPPUNIT_ASSERT(ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT(m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation).has_value());
  }

  void FreeGroup_StandardDirection_TurnsWholeGroupCanonical()
  {
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");
    // Cell 0 is outside the group and shows the expected plane.
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Coronal);
    const auto* coronal = Snc(0)->GetCurrentPlaneGeometry();

    m_Editor->SetViewDirection(CellId(2), mitk::AnatomicalPlane::Coronal);

    for (const std::size_t index : { std::size_t(1), std::size_t(2) })
    {
      const auto what = "member " + std::to_string(index);
      CPPUNIT_ASSERT_MESSAGE(what, ViewDirection::Coronal == m_Editor->GetViewDirection(CellId(index)));
      CPPUNIT_ASSERT_MESSAGE(what + " is locked", m_Editor->IsRotationLocked(CellId(index)));
      AssertLooksAt(Renderer(index), coronal, what);
    }
  }

  void ViewDirectionChanged_AnnouncesEachChangedCellOnce()
  {
    this->MakeFreeGroup();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");
    QStringList announced;
    QObject::connect(m_Editor.get(), &QmitkMxNMultiWidget::ViewDirectionChanged,
                     [&announced](const QString& windowId) { announced.append(windowId); });

    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Coronal);
    announced.sort();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The cell and the member it relays to, once each",
                                 (QStringList{ CellId(1), CellId(2) }).join(',').toStdString(),
                                 announced.join(',').toStdString());

    announced.clear();
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Coronal);
    CPPUNIT_ASSERT_MESSAGE("No change, no announcement", announced.isEmpty());

    m_Editor->ApplyLayout(ThreeDDoc());
    CPPUNIT_ASSERT_MESSAGE("A layout load is announced by LayoutChanged", announced.isEmpty());
  }

  void SyncHighlight_ThreeDCellExcludedOnInactiveAxis()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "nav");
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);

    const QString group = QStringLiteral("nav");
    CPPUNIT_ASSERT_MESSAGE("The 3D cell keeps its Slice link",
                           m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice).has_value());

    const auto sliceMembers = m_Editor->CellsSharingAxis(group, QmitkMxNSyncAxis::Slice);
    CPPUNIT_ASSERT(!sliceMembers.contains(CellId(0)));
    CPPUNIT_ASSERT(sliceMembers.contains(CellId(1)));
    CPPUNIT_ASSERT(m_Editor->ResolveCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Slice).empty());

    CPPUNIT_ASSERT(m_Editor->CellsSharingAxis(group, QmitkMxNSyncAxis::Orientation).contains(CellId(0)));
    CPPUNIT_ASSERT_EQUAL(std::string("nav"),
                         m_Editor->ResolveCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Orientation));
  }

  void FrameIdentity_IgnoresInactiveLinks()
  {
    // A fresh cell ties Windowing, LUT and selection to "main". The Slice link
    // is set while the cell is 2D and survives the switch, but is inactive in 3D.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetRenderMode(CellId(0), RenderMode::ThreeD);
    CPPUNIT_ASSERT_MESSAGE("precondition: the 3D cell keeps its Slice link",
                           m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice).has_value());

    // Counting the inactive Slice link would span "nav" and "main" and read
    // Complex.
    const auto mono = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("An inactive link does not split the frame",
                           QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == mono.kind);
    CPPUNIT_ASSERT(mono.hue == m_Editor->GetSyncGroupColor("main"));

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    CPPUNIT_ASSERT_MESSAGE("An active link on another group splits the frame",
                           QmitkMxNMultiWidget::CellGroupIdentityKind::Complex
                             == m_Editor->ResolveCellGroupIdentity(CellId(0)).kind);
  }

  void LinkWindowingAndLutWithThreeDMember()
  {
    m_ImageNode->SetProperty("levelwindow", mitk::LevelWindowProperty::New(mitk::LevelWindow(100.0, 200.0)));
    for (const auto dimension : { QmitkMxNSyncDimension::Windowing, QmitkMxNSyncDimension::Lut })
    {
      m_Editor->SetSyncLink(CellId(0), dimension, "grp");
      m_Editor->SetSyncLink(CellId(1), dimension, "grp");
    }
    m_Editor->SetRenderMode(CellId(1), RenderMode::ThreeD);
  }

  void Windowing_ThreeDMemberIsNotWritten()
  {
    this->LinkWindowingAndLutWithThreeDMember();

    m_Editor->SetLevelWindow(CellId(0), m_ImageNode, mitk::LevelWindow(310.0, 420.0));

    auto* source = dynamic_cast<mitk::LevelWindowProperty*>(
      m_ImageNode->GetPropertyList(this->Renderer(0))->GetProperty("levelwindow"));
    CPPUNIT_ASSERT_MESSAGE("The 2D source gets a renderer-specific levelwindow", nullptr != source);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(310.0, source->GetLevelWindow().GetLevel(), 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The 3D member is not written",
      nullptr == m_ImageNode->GetPropertyList(this->Renderer(1))->GetProperty("levelwindow"));

    m_Editor->AdjustLevelWindow(CellId(0), m_ImageNode, 5.0, 10.0);

    CPPUNIT_ASSERT_MESSAGE("The 3D member is not written by a delta either",
      nullptr == m_ImageNode->GetPropertyList(this->Renderer(1))->GetProperty("levelwindow"));
  }

  void Lut_ThreeDMemberIsNotWritten()
  {
    this->LinkWindowingAndLutWithThreeDMember();

    m_Editor->SetLookupTable(CellId(0), m_ImageNode, mitk::LookupTable::New());

    CPPUNIT_ASSERT_MESSAGE("The 2D source gets a renderer-specific LookupTable",
      nullptr != m_ImageNode->GetPropertyList(this->Renderer(0))->GetProperty("LookupTable"));
    CPPUNIT_ASSERT_MESSAGE("The 3D member is not written",
      nullptr == m_ImageNode->GetPropertyList(this->Renderer(1))->GetProperty("LookupTable"));
  }

  void WindowingAndLut_ThreeDSource_Throws()
  {
    this->LinkWindowingAndLutWithThreeDMember();

    CPPUNIT_ASSERT_THROW(m_Editor->SetLevelWindow(CellId(1), m_ImageNode, mitk::LevelWindow(310.0, 420.0)),
                         mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Editor->AdjustLevelWindow(CellId(1), m_ImageNode, 5.0, 10.0), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Editor->SetLookupTable(CellId(1), m_ImageNode, mitk::LookupTable::New()),
                         mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxN3DCell)
