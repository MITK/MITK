/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkDispatcherTestSupport.h"
#include "QmitkMxNTestSupport.h"
#include "QmitkRotationTestSupport.h"
#include "QmitkTestQApplication.h"

#include <QmitkMxN3DCamera.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkMxNPresets.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>
#include <QmitkStdMultiWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkDisplayActionEvents.h>
#include <mitkException.h>
#include <mitkGeometry3D.h>
#include <mitkGlobalPosition.h>
#include <mitkImageGenerator.h>
#include <mitkInteractionEvent.h>
#include <mitkPlaneGeometry.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStepper.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkCommand.h>

#include <nlohmann/json.hpp>

#include <vtkCamera.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>

#include <cmath>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{
  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  std::string ToString(const mitk::Point3D& point)
  {
    std::ostringstream stream;
    stream << point;
    return stream.str();
  }
}

/**
 * The MxN editor's navigation state: groups hold their value (the cut point
 * of a slice group, the cursor of a crosshair group), and every member shows
 * that value plus its offset, or parks at its edge slice where it cannot.
 */
class QmitkMxNGroupStateTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNGroupStateTestSuite);
  MITK_TEST(AlignViewToImage_AfterAScroll_KeepsTheSlice);
  MITK_TEST(Global_ClickInStd_MovesMxNGlobalCellsOnly);
  MITK_TEST(Global_ClickInMxN_MovesStdAndASecondEditor);
  MITK_TEST(NamedGroups_DoNotCrossEditors);
  MITK_TEST(CrosshairOnly_ScrollDragsTheCursorInEveryWindow_NoOtherSliceMoves);
  MITK_TEST(CrosshairAndSlice_ScrollInTheAxialWindow_OrthogonalSlicesStay);
  MITK_TEST(CrosshairLinkAlone_MovesNoSlice);
  MITK_TEST(NewCrosshairGroupBeforeData_StartsAtTheFittedCutPoint);
  MITK_TEST(Click_MovesOnlyTheClickedCellsSliceGroup_OffsetsKept);
  MITK_TEST(Lightbox_ScrollInAnyTile_DragsTheCursor);
  MITK_TEST(Lightbox_OffSliceCursor_Stays);
  MITK_TEST(StackEnd_GroupMovesWhileAnyMemberCanFollow);
  MITK_TEST(StackEnd_NoMemberShowsTheCutPoint_StepsFromTheEdgeSlice);
  MITK_TEST(Scroll_CutPointOutsideEveryStack_DragsTheCursorOneSlice);
  MITK_TEST(Scroll_OneMemberShowsTheCutPoint_DragsTheCursorOneSlice);
  MITK_TEST(Scroll_Mpr_CursorOnTheAxialEdge_CutPointPastTheStack_MovesOneSlice);
  MITK_TEST(Scroll_Mpr_CursorAtTheCutPointPastTheStack_FollowsTheCutPoint);
  MITK_TEST(Lightbox_OffPlaneCutPoint_CursorOnAnotherTile_StaysOnItsSlice);
  MITK_TEST(StackEnd_LockedMemberWithALargerOffset_StopsAtTheUnlockedEnd);
  MITK_TEST(Pacs_WrapsOnceAtTheEndsOfTheUnion);
  MITK_TEST(SingleSliceSender_StepsTheGlobalTime);
  MITK_TEST(TimeStepKey_StdAndMxNOpen_StepsOnce);
  MITK_TEST(SliceLocked_SenderMovesNoGroup);
  MITK_TEST(ExternalStepperChange_MovesTheGroup_DragsTheCursor);
  MITK_TEST(Echoes_MoveNoCutPoint);
  MITK_TEST(GeometryChange_MovesNoCutPoint);
  MITK_TEST(StdRotation_StdFirst_TurnsNoCell);
  MITK_TEST(StdRotation_MxNFirst_TurnsNoCell);
  MITK_TEST(StdRotation_LightboxOpen_TurnsTheGrabbedLine);
  MITK_TEST(StdRotationMode_DragInACell_TurnsNothing);
  MITK_TEST(StdRotation_CentreNearAnOffsetCell_DoesNotSlideTheGlobalPosition);
  MITK_TEST(StdCoupledRotation_CentreNearAnOffsetCell_DoesNotJumpTheGlobalPosition);
  MITK_TEST(Rotation_NamedGroup_TurnedCellKeepsTheRotationCentre);
  MITK_TEST(Rotation_GlobalCutPointPastTheTurnedStack_CursorStaysInTheData);
  MITK_TEST(GlobalFit_KeepsCursors_CentresGroups_NotifiesOnce);
  MITK_TEST(SingleWindowFit_ChangesOnlyThatWindowsGroups);
  MITK_TEST(SingleWindowFit_CentresEveryMemberOnTheFittedGeometry);
  MITK_TEST(FailedOwnFit_TheNextGlobalFitCentresTheGroups);
  MITK_TEST(OrientationFlip_KeepsTheGroupAndItsOtherMembers);
  MITK_TEST(OrientationFlip_FirstInitializedComponentMember_KeepsTheGroupsValue);
  MITK_TEST(OrientationFlip_LoneCell_ShowsTheFittedPan);
  MITK_TEST(OrientationFlip_WholePanGroup_ReseedsFromTheFit);
  MITK_TEST(OrientationFlip_PartOfAMixedPanGroup_KeepsTheGroupValue);
  MITK_TEST(OrientationFlip_PanGroupOneAfterAnother_ReseedsFromTheFit);
  MITK_TEST(RenderModeRoundTrip_KeepsTheGroupAndItsOtherMembers);
  MITK_TEST(ReinitWithoutFit_KeepsCutPointsAndCursors);
  MITK_TEST(NamedGroupOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle);
  MITK_TEST(NamedGroupOutsideTheNewGeometry_FitsTheGroupsCameras);
  MITK_TEST(LoneCellOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle);
  MITK_TEST(LoneCellOutsideTheNewGeometry_FitsItsCamera);
  MITK_TEST(EditorReinitWithoutFit_GroupOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle);
  MITK_TEST(SingleWindowReinit_ThatCannotShowTheCutPoint_Parks);
  MITK_TEST(Drift_ScrollPastTheStackEndAndBack_KeepsTheOffsets);
  MITK_TEST(Drift_PacsWrap_KeepsTheOffsets);
  MITK_TEST(Drift_ClickInAnOffsetWindow_MovesTheGroupOnce);
  MITK_TEST(Drift_SetSelectedPosition_FollowsGroupsAndOffsets);
  MITK_TEST(Presets_GestureSet_KeepEveryGroupShown);
  MITK_TEST(Zoom_TwoDSender_SetsTheZoomGroup_ItsPanReachesOnlyItsPanGroup);
  MITK_TEST(Zoom_TwoDSenderPastItsZoomOutLimit_ZoomsTheGroupOut);
  MITK_TEST(Zoom_ThreeDSender_SetsTheGroupValue_TwoDClampsAndComesBack);
  MITK_TEST(Zoom_LimitedTwoDSender_ZoomOutZoomsTheThreeDMemberOut);
  MITK_TEST(Zoom_LimitedTwoDSender_ZoomInStepsTheGroupValue);
  MITK_TEST(Zoom_AllMembersAtTheirLimit_ZoomOutIsRefused);
  MITK_TEST(Zoom_ValueBeyondEveryMember_ZoomOutLeavesEveryMember);
  MITK_TEST(Pan_SetsTheGroupValue_MembersKeepTheirOffsets);
  MITK_TEST(Pan_ZoomAtTheLimitOnAPanLimitedSender_KeepsTheGroupPan);
  MITK_TEST(Pan_InwardOnAPanLimitedSender_MovesTheGroupValueByTheStep);
  MITK_TEST(Zoom_SenderBesideAMemberThatShowsMore_PansAsALoneWindow);
  MITK_TEST(Pan_PastTheSendersEdge_ComesBackAtOnce);
  MITK_TEST(CameraJoin_TakesTheGroupValue_LeaveKeepsTheCamera);
  MITK_TEST(CameraLeave_AsThreeD_KeepsTheGroupsPanNotAnEarlierOne);
  MITK_TEST(SetCamera_SetsTheZoomAndPanGroups);
  MITK_TEST(SetCameraPosition_OnAZoomLimitedMember_KeepsTheGroupZoom);
  MITK_TEST(Fit_SetsZoomAndPanFromAFittedTwoDMember);
  MITK_TEST(ReinitWithoutFit_KeepsZoomAndPan);
  MITK_TEST(RenderModeRoundTrip_KeepsTheZoomGroup);
  MITK_TEST(Gestures_ThroughTheDispatcher_ReachTheEditor);
  MITK_TEST(Gestures_AThrowingPositionObserver_DoesNotReachTheBroadcast);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::Image::Pointer m_Image;
  std::unique_ptr<QmitkMxNMultiWidget> m_Editor;
  std::unique_ptr<QmitkMxNMultiWidget> m_Second;
  std::unique_ptr<QmitkStdMultiWidget> m_Std;
  unsigned int m_Notifications = 0;
  unsigned long m_ObserverTag = 0;

  // Inside the image: voxel (5, 5, 3) and voxel (10, 5, 7).
  const mitk::Point3D m_Inside = MakePoint(-15.0, 45.0, 109.0);
  const mitk::Point3D m_OtherInside = MakePoint(-10.0, 45.0, 121.0);

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DataStorage = mitk::StandaloneDataStorage::New();

    // Origin != 0 and spacing != 1, so slice indices and world coordinates differ.
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 12, 1.0f, 2.0f, 3.0f);
    m_Image->GetGeometry()->SetOrigin(MakePoint(-20.0, 35.0, 100.0));

    auto node = mitk::DataNode::New();
    node->SetName("image");
    node->SetData(m_Image);
    m_DataStorage->Add(node);

    m_Editor = std::make_unique<QmitkMxNMultiWidget>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 3);

    // The global position outlives every test of the process.
    QmitkMxNTest::SetGlobalPositionInto(m_Image->GetGeometry());

    auto command = itk::SimpleMemberCommand<QmitkMxNGroupStateTestSuite>::New();
    command->SetCallbackFunction(this, &QmitkMxNGroupStateTestSuite::OnGlobalPositionModified);
    m_ObserverTag = mitk::RenderingManager::GetInstance()->GetGlobalPosition()->AddObserver(itk::ModifiedEvent(), command);
    m_Notifications = 0;
  }

  void tearDown() override
  {
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->RemoveObserver(m_ObserverTag);
    m_Std.reset();
    m_Second.reset();
    m_Editor.reset();
    m_Image = nullptr;
    m_DataStorage = nullptr;
  }

  void OnGlobalPositionModified()
  {
    ++m_Notifications;
  }

  // ----- helpers -----

  static QString Id(std::size_t index)
  {
    return QmitkMxNTest::CellId(index);
  }

  mitk::BaseRenderer* Renderer(std::size_t index) const
  {
    return QmitkMxNTest::Renderer(*m_Editor, index);
  }

  mitk::Stepper* Stepper(std::size_t index) const
  {
    return QmitkMxNTest::SliceStepper(*m_Editor, index);
  }

  unsigned int Shown(std::size_t index) const
  {
    return QmitkMxNTest::ShownSlice(this->Renderer(index));
  }

  unsigned int Through(std::size_t index, const mitk::Point3D& point) const
  {
    return QmitkMxNTest::DisplayedSliceThrough(this->Renderer(index), point);
  }

  mitk::Point3D Cursor(std::size_t index) const
  {
    return m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, Id(index));
  }

  mitk::Point3D CutPoint(std::size_t index) const
  {
    return m_Editor->GetCutPoint(Id(index));
  }

  mitk::MxNSliceProjection Projection(std::size_t index) const
  {
    const auto projection = m_Editor->GetSliceProjection(Id(index));
    CPPUNIT_ASSERT_MESSAGE("The cell shows slices of its group", projection.has_value());
    return *projection;
  }

  void Click(std::size_t index, const mitk::Point3D& point)
  {
    QmitkMxNTest::Fire<mitk::DisplaySetCrosshairEvent>(*m_Editor, this->Renderer(index), point);
    this->Invariant();
  }

  void Scroll(std::size_t index, int delta, bool autoRepeat = false)
  {
    QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, this->Renderer(index), delta, autoRepeat);
    this->Invariant();
  }

  void Invariant() const
  {
    QmitkMxNTest::AssertGroupInvariant(*m_Editor);
  }

  void Direction(std::size_t index, mitk::AnatomicalPlane plane)
  {
    m_Editor->SetViewDirection(Id(index), plane);
  }

  void Link(std::size_t index, QmitkMxNSyncDimension dimension, const std::string& group,
            const QmitkMxNMultiWidget::SyncOffset& offset = {})
  {
    m_Editor->SetSyncLink(Id(index), dimension, group, offset);
  }

  vtkRenderWindow* Window(std::size_t index) const
  {
    return this->Renderer(index)->GetRenderWindow();
  }

  vtkCamera* Camera(std::size_t index) const
  {
    return this->Renderer(index)->GetVtkRenderer()->GetActiveCamera();
  }

  double Scale(std::size_t index) const
  {
    return this->Camera(index)->GetParallelScale();
  }

  mitk::Point2D Position(std::size_t index) const
  {
    return this->Renderer(index)->GetCameraController()->GetCameraPositionOnPlane();
  }

  QmitkMxNMultiWidget::CameraProjection CameraOf(std::size_t index) const
  {
    const auto projection = m_Editor->GetCameraProjection(Id(index));
    CPPUNIT_ASSERT_MESSAGE("The cell has a camera", projection.has_value());
    return *projection;
  }

  void Zoom(std::size_t index, double factor)
  {
    mitk::Point2D point;
    point.Fill(8.0);
    QmitkMxNTest::Fire<mitk::DisplayZoomEvent>(*m_Editor, this->Renderer(index), factor, point);
    this->Invariant();
  }

  void Pan(std::size_t index, double x, double y)
  {
    mitk::Vector2D move;
    move[0] = x;
    move[1] = y;
    QmitkMxNTest::Fire<mitk::DisplayMoveEvent>(*m_Editor, this->Renderer(index), move);
    this->Invariant();
  }

  /** Set a cell's camera as a client does (REST camera PUT). */
  void SetCamera(std::size_t index, std::optional<double> scale, std::optional<mitk::Point2D> position = std::nullopt)
  {
    m_Editor->SetCamera(Id(index), [scale, position](mitk::BaseRenderer* renderer)
    {
      if (scale.has_value())
      {
        renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(*scale);
      }
      if (position.has_value())
      {
        renderer->GetCameraController()->MoveCameraToPoint(*position);
      }
    });
    this->Invariant();
  }

  static mitk::Point2D MakePlanePoint(double x, double y)
  {
    mitk::Point2D point;
    point[0] = x;
    point[1] = y;
    return point;
  }

  void AssertSagittalRunsAlongItsStepper(std::size_t index) const
  {
    CPPUNIT_ASSERT_MESSAGE("Fixture: a sagittal cell's displayed slice is its stepper position",
                           !mitk::SliceNavigationHelper::IsDisplayedSliceInverted(this->Renderer(index)));
  }

  static void AssertSamePoint(const std::string& message, const mitk::Point3D& expected, const mitk::Point3D& actual)
  {
    CPPUNIT_ASSERT_MESSAGE(message + ": " + ToString(expected) + " vs " + ToString(actual),
                           mitk::Equal(expected, actual, 1e-9, false));
  }

  std::unique_ptr<QmitkStdMultiWidget> MakeStdMultiWidget()
  {
    auto widget = std::make_unique<QmitkStdMultiWidget>();
    widget->SetDataStorage(m_DataStorage);
    widget->InitializeMultiWidget();
    for (auto* window : { widget->GetRenderWindow1(), widget->GetRenderWindow2(), widget->GetRenderWindow3() })
    {
      mitk::RenderingManager::GetInstance()->InitializeView(window->GetVtkRenderWindow(), m_Image->GetTimeGeometry());
    }
    // A fit of a window in the global group moves the global position; start from a known one.
    QmitkMxNTest::SetGlobalPositionInto(m_Image->GetGeometry());
    m_Notifications = 0;
    return widget;
  }

  std::unique_ptr<QmitkMxNMultiWidget> MakeSecondEditor(int columns)
  {
    auto editor = std::make_unique<QmitkMxNMultiWidget>(nullptr, Qt::WindowFlags(), QStringLiteral("mxn2"));
    editor->SetDataStorage(m_DataStorage);
    editor->InitializeMultiWidget();
    editor->SetLayout(1, columns);
    QmitkMxNTest::SetGlobalPositionInto(m_Image->GetGeometry());
    m_Notifications = 0;
    return editor;
  }

  /** Cells 'indices', sagittal, unlinked from the global group, in slice group 'group' with
   *  the offsets 'offsets', and in crosshair group 'group'. */
  void MakeSagittalGroup(const std::vector<std::size_t>& indices, const std::vector<int>& offsets,
                         const std::string& group)
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    for (std::size_t i = 0; i < indices.size(); ++i)
    {
      this->AssertSagittalRunsAlongItsStepper(indices[i]);
      this->Link(indices[i], QmitkMxNSyncDimension::Slice, group, offsets[i]);
      this->Link(indices[i], QmitkMxNSyncDimension::Crosshair, group);
    }
    this->Invariant();
  }

  /** Replace the editor by one created while its data storage held no data: its cells have no
   *  geometry until something initializes them. */
  void RecreateEditorWithoutData()
  {
    m_Editor.reset();
    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_Editor = std::make_unique<QmitkMxNMultiWidget>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 3);
  }

  /** The distance of 'point' from the plane cell 'index' shows at the stepper position 'position'. */
  double DistanceFromSlice(std::size_t index, unsigned int position, const mitk::Point3D& point) const
  {
    const auto* slicedGeometry = dynamic_cast<const mitk::SlicedGeometry3D*>(
      this->Renderer(index)->GetSliceNavigationController()->GetCurrentGeometry3D());
    CPPUNIT_ASSERT_MESSAGE("The cell shows slices", nullptr != slicedGeometry);
    const auto* plane = slicedGeometry->GetPlaneGeometry(static_cast<int>(position));
    CPPUNIT_ASSERT_MESSAGE("The cell has the slice", nullptr != plane);
    return plane->DistanceFromPlane(point);
  }

  /**
   * Give the 2D cell 'index' what its first render would, a viewport with an extent and a
   * parallel camera, without which display and plane points do not convert headless, and fit
   * it to the image.
   */
  void ShowTwoD(std::size_t index)
  {
    auto* renderWindow = m_Editor->GetRenderWindowWidget(Id(index))->GetRenderWindow();
    renderWindow->GetVtkRenderWindow()->SetSize(200, 200);
    renderWindow->GetRenderer()->Resize(200, 200);
    renderWindow->GetRenderer()->PrepareRender();
    mitk::RenderingManager::GetInstance()->InitializeView(renderWindow->GetVtkRenderWindow(),
                                                          m_Image->GetTimeGeometry());
  }

  /** A standard plane other than the one cell 'index' shows. */
  mitk::AnatomicalPlane OtherPlaneThan(std::size_t index) const
  {
    const auto current = this->Renderer(index)->GetSliceNavigationController()->GetDefaultViewDirection();
    return mitk::AnatomicalPlane::Axial == current ? mitk::AnatomicalPlane::Coronal : mitk::AnatomicalPlane::Axial;
  }

  /** Where mitk::CameraController::Fit puts the camera of cell 'index' on the plane it shows. */
  mitk::Point2D FittedCenter(std::size_t index) const
  {
    const auto* plane = this->Renderer(index)->GetCurrentWorldPlaneGeometry();
    return MakePlanePoint(0.5 * plane->GetExtentInMM(0), 0.5 * plane->GetExtentInMM(1));
  }

  /** Core's own zoom-out leaves cell 'index' as it is, which it does at the zoom-out limit only. */
  void AssertAtZoomOutLimit(std::size_t index)
  {
    const double scale = this->Scale(index);
    this->Renderer(index)->GetCameraController()->Zoom(0.5, this->Position(index));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: window " + std::to_string(index) + " is at its zoom-out limit",
                                         scale, this->Scale(index), 1e-12);
  }

  /** Cell 1 in 3D and cell 0 in 2D share zoom group "z", whose value cell 1 has zoomed out
   *  beyond what cell 0 can show. */
  void ZoomTheGroupBeyondTheTwoDLimit()
  {
    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    this->ShowTwoD(0);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");

    QmitkMxNTest::ThreeDGesture(this->Renderer(1), [](vtkCamera* camera) { camera->Dolly(0.02); });
    this->Invariant();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the 2D member cannot zoom out that far", this->CameraOf(0).zoomLimited);
    this->AssertAtZoomOutLimit(0);
  }

  /** Cells 0 and 1 in 2D share pan group "p". Cell 0 constrains neither zoom nor pan, so it
   *  shows any position, as an overview zoomed out beyond the image shows positions its
   *  detail cannot. */
  void PanBesideAMemberThatShowsAnyPosition()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    this->Renderer(0)->SetConstrainZoomingAndPanning(false);
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p");
  }

  /** A zoom gesture on cell 'index' about 'point' leaves it where Core's zoom leaves a lone
   *  window (mitk::CameraController::Zoom), and its pan group at what it shows. */
  void ZoomAsALoneWindow(std::size_t index, double factor, const mitk::Point2D& point, const std::string& where)
  {
    const auto before = this->Position(index);
    const double scaleBefore = this->Scale(index);
    QmitkMxNTest::Fire<mitk::DisplayZoomEvent>(*m_Editor, this->Renderer(index), factor, point);
    this->Invariant();

    const double scale = this->Scale(index);
    const auto expected = this->Renderer(index)->GetCameraController()->ComputeConstrainedCameraPosition(
      before + (point - before) * (scaleBefore / scale - 1.0), scale);
    CPPUNIT_ASSERT_MESSAGE("The sender pans as a lone window" + where,
                           (expected - this->Position(index)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The pan group holds what the sender shows" + where, 0.0,
                                         this->CameraOf(index).panMissMm, 1e-6);
  }

  // ----- tests -----

  void AlignViewToImage_AfterAScroll_KeepsTheSlice()
  {
    // "Align view to image" re-initializes the cell to the editor's interaction reference geometry
    // without a camera reset; the slice shown before must stay.
    m_Editor->SetInteractionReferenceGeometry(m_Image->GetTimeGeometry());
    const auto cell = m_Editor->GetRenderWindowWidget(Id(0));
    mitk::RenderingManager::GetInstance()->InitializeView(
      cell->GetRenderWindow()->GetVtkRenderWindow(), m_Image->GetTimeGeometry(), true);

    auto* stepper = this->Stepper(0);
    stepper->SetPos(3);
    const auto shownSlice = stepper->GetPos();
    const auto shownPlaneOrigin = this->Renderer(0)->GetSliceNavigationController()->GetCurrentPlaneGeometry()->GetOrigin();

    cell->OnResetGeometry();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The slice shown before the alignment stays", shownSlice, stepper->GetPos());
    CPPUNIT_ASSERT(mitk::Equal(shownPlaneOrigin,
                               this->Renderer(0)->GetSliceNavigationController()->GetCurrentPlaneGeometry()->GetOrigin(),
                               1e-6, false));
  }

  void Global_ClickInStd_MovesMxNGlobalCellsOnly()
  {
    m_Std = this->MakeStdMultiWidget();
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);
    this->Link(0, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId);
    this->Link(1, QmitkMxNSyncDimension::Slice, "own");
    const auto ownSlice = this->Stepper(1)->GetPos();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the click moves the global cell", this->Through(0, m_Inside) != this->Shown(0));
    m_Notifications = 0;

    auto* stdRenderer = m_Std->GetRenderWindow1()->GetRenderer();
    m_Std->GetInteractionEventHandler()->InvokeEvent(
      mitk::DisplaySetCrosshairEvent(mitk::InteractionEvent::New(stdRenderer), m_Inside));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("One write of the global position", 1u, m_Notifications);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The MxN cell in the global group follows", this->Through(0, m_Inside), this->Shown(0));
    AssertSamePoint("Its cursor is the click", m_Inside, this->Cursor(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A named group stays", ownSlice, this->Stepper(1)->GetPos());
    this->Invariant();
  }

  void Global_ClickInMxN_MovesStdAndASecondEditor()
  {
    m_Std = this->MakeStdMultiWidget();
    m_Second = this->MakeSecondEditor(2);
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    m_Notifications = 0;

    this->Click(0, m_Inside);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("One write of the global position", 1u, m_Notifications);
    AssertSamePoint("The global cursor", m_Inside, m_Std->GetSelectedPosition(mitk::SelectedPositionScope::Global));
    for (auto* window : { m_Std->GetRenderWindow1(), m_Std->GetRenderWindow2(), m_Std->GetRenderWindow3() })
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The StdMultiWidget's planes cut through the click",
                                   QmitkMxNTest::DisplayedSliceThrough(window->GetRenderer(), m_Inside),
                                   QmitkMxNTest::ShownSlice(window->GetRenderer()));
    }
    for (std::size_t i = 0; i < 2; ++i)
    {
      auto* renderer = QmitkMxNTest::Renderer(*m_Second, i);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The second editor's global cells follow",
                                   QmitkMxNTest::DisplayedSliceThrough(renderer, m_Inside),
                                   QmitkMxNTest::ShownSlice(renderer));
    }
    QmitkMxNTest::AssertGroupInvariant(*m_Second);
  }

  void NamedGroups_DoNotCrossEditors()
  {
    m_Second = this->MakeSecondEditor(1);
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    QmitkMxNTest::UnlinkFromGlobal(*m_Second);
    this->Link(0, QmitkMxNSyncDimension::Slice, "s");
    m_Second->SetSyncLink(QmitkMxNTest::CellId(0, QStringLiteral("mxn2")), QmitkMxNSyncDimension::Slice, "s");
    const auto otherSlice = QmitkMxNTest::SliceStepper(*m_Second, 0)->GetPos();

    this->Scroll(0, 1);
    this->Click(0, m_Inside);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A group of the same name in another editor is another group", otherSlice,
                                 QmitkMxNTest::SliceStepper(*m_Second, 0)->GetPos());
  }

  void CrosshairOnly_ScrollDragsTheCursorInEveryWindow_NoOtherSliceMoves()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->Direction(1, mitk::AnatomicalPlane::Sagittal);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    for (std::size_t i = 0; i < 3; ++i)
    {
      this->Link(i, QmitkMxNSyncDimension::Crosshair, "c");
    }
    const auto sagittal = this->Stepper(1)->GetPos();
    const auto coronal = this->Stepper(2)->GetPos();

    this->Click(0, m_Inside);
    for (std::size_t i = 0; i < 3; ++i)
    {
      AssertSamePoint("Every crosshair-linked window shows the click", m_Inside, this->Cursor(i));
    }
    CPPUNIT_ASSERT_EQUAL(sagittal, this->Stepper(1)->GetPos());
    CPPUNIT_ASSERT_EQUAL(coronal, this->Stepper(2)->GetPos());

    const auto axial = this->Stepper(0)->GetPos();
    this->Scroll(0, 1);

    CPPUNIT_ASSERT_EQUAL(axial + 1, this->Stepper(0)->GetPos());
    const auto moved = this->Cursor(0) - m_Inside;
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cursor moved with the axial slice, along z", 3.0, std::abs(moved[2]), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, moved[0], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, moved[1], 1e-9);
    for (std::size_t i = 1; i < 3; ++i)
    {
      AssertSamePoint("The dragged cursor shows in every window", this->Cursor(0), this->Cursor(i));
    }
    CPPUNIT_ASSERT_EQUAL_MESSAGE("No other slice moves", sagittal, this->Stepper(1)->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("No other slice moves", coronal, this->Stepper(2)->GetPos());
  }

  void CrosshairAndSlice_ScrollInTheAxialWindow_OrthogonalSlicesStay()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->Direction(1, mitk::AnatomicalPlane::Sagittal);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    for (std::size_t i = 0; i < 3; ++i)
    {
      this->Link(i, QmitkMxNSyncDimension::Crosshair, "c");
      this->Link(i, QmitkMxNSyncDimension::Slice, "s");
    }

    this->Click(0, m_Inside);
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Every slice cuts through the click", this->Through(i, m_Inside), this->Shown(i));
    }
    const auto sagittal = this->Stepper(1)->GetPos();
    const auto coronal = this->Stepper(2)->GetPos();

    this->Scroll(0, 1);
    this->Scroll(0, 1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A slice across the axial normal does not move", sagittal, this->Stepper(1)->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A slice across the axial normal does not move", coronal, this->Stepper(2)->GetPos());
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cursor is dragged along z", 6.0, std::abs(this->Cursor(0)[2] - m_Inside[2]),
                                         1e-9);
  }

  void CrosshairLinkAlone_MovesNoSlice()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(0, QmitkMxNSyncDimension::Crosshair, "c");
    this->Link(1, QmitkMxNSyncDimension::Crosshair, "c");
    CPPUNIT_ASSERT_MESSAGE("Fixture: the click is on another slice than cell 1's",
                           this->Through(1, m_Inside) != this->Shown(1));
    const auto slice = this->Stepper(1)->GetPos();

    this->Click(0, m_Inside);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A crosshair link alone moves no slice", slice, this->Stepper(1)->GetPos());
    AssertSamePoint("It moves the cursor", m_Inside, this->Cursor(1));
    AssertSamePoint("The crosshair shows it", m_Inside,
                    m_Editor->GetRenderWindowWidget(Id(1))->GetCrosshairPosition());
  }

  void NewCrosshairGroupBeforeData_StartsAtTheFittedCutPoint()
  {
    this->RecreateEditorWithoutData();
    m_Editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "groups": { "main": { "select_all": true }, "c": {} },
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__w0", "view_direction": "axial",
            "links": { "selection": "main", "time": "global", "crosshair": "c" } }
        ]
      }
    })json"));
    const QString id = QStringLiteral("mxn__w0");
    const auto link = m_Editor->GetSyncLink(id, QmitkMxNSyncDimension::Crosshair);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window is in crosshair group 'c'", link.has_value() && "c" == link->group);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window shows no slices yet", !m_Editor->GetSliceProjection(id).has_value());

    mitk::RenderingManager::GetInstance()->InitializeView(
      m_Editor->GetRenderWindowWidget(id)->GetRenderWindow()->GetVtkRenderWindow(), m_Image->GetTimeGeometry());
    CPPUNIT_ASSERT_MESSAGE("Fixture: the fit gave the window slices", m_Editor->GetSliceProjection(id).has_value());

    AssertSamePoint("Nobody chose a cursor before: the group's starts where the slices cut",
                    m_Editor->GetCutPoint(id), m_Editor->GetSelectedPosition(mitk::SelectedPositionScope::Window, id));
    this->Invariant();
  }

  void Click_MovesOnlyTheClickedCellsSliceGroup_OffsetsKept()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->AssertSagittalRunsAlongItsStepper(0);
    this->Link(0, QmitkMxNSyncDimension::Slice, "a");
    this->Link(1, QmitkMxNSyncDimension::Slice, "a", 2);
    this->Link(2, QmitkMxNSyncDimension::Slice, "b");
    const auto other = this->Stepper(2)->GetPos();

    this->Click(0, m_Inside);
    CPPUNIT_ASSERT_EQUAL(5u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The offset stays", 7u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Another slice group stays", other, this->Stepper(2)->GetPos());

    this->Click(1, m_OtherInside);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The clicked offset window shows the click", 10u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The offset stays", 8u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(other, this->Stepper(2)->GetPos());
  }

  void Lightbox_ScrollInAnyTile_DragsTheCursor()
  {
    this->MakeSagittalGroup({ 0, 1, 2 }, { -1, 0, 1 }, "lb");
    this->Click(0, m_Inside);
    CPPUNIT_ASSERT_EQUAL(5u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(6u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL(7u, this->Shown(2));

    this->Scroll(2, 1);

    CPPUNIT_ASSERT_EQUAL(6u, this->Shown(0));
    const auto cursor = this->Cursor(0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cursor stays on the clicked tile's slice", m_Inside[0] + 1.0, cursor[0], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(m_Inside[1], cursor[1], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(m_Inside[2], cursor[2], 1e-9);
  }

  void Lightbox_OffSliceCursor_Stays()
  {
    this->MakeSagittalGroup({ 0, 1, 2 }, { -1, 0, 1 }, "lb");
    this->Click(0, m_Inside);
    // On none of the tiles' slices (5, 6, 7).
    const auto offSlice = MakePoint(-8.0, 45.0, 109.0);
    m_Editor->SetCursor(Id(1), offSlice);
    this->Invariant();

    this->Scroll(1, 1);

    AssertSamePoint("A cursor off the scrolled slices stays", offSlice, this->Cursor(0));
  }

  void Lightbox_OffPlaneCutPoint_CursorOnAnotherTile_StaysOnItsSlice()
  {
    this->MakeSagittalGroup({ 0, 1, 2 }, { -1, 0, 1 }, "lb");
    // In tile 1's slice x = -15, 0.4 off its plane; the tiles show x = -16, -15, -14.
    this->Click(1, MakePoint(-15.4, 45.0, 109.0));
    CPPUNIT_ASSERT_EQUAL(4u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(6u, this->Shown(2));
    // In tile 2's slice, 0.3 off its plane, in no other tile's slice.
    m_Editor->SetCursor(Id(1), MakePoint(-13.7, 45.0, 109.0));
    this->Invariant();

    this->Scroll(0, 1);

    CPPUNIT_ASSERT_EQUAL(7u, this->Shown(2));
    AssertSamePoint("A cursor on a tile's slice moves by the slice step, whichever tile was scrolled",
                    MakePoint(-12.7, 45.0, 109.0), this->Cursor(0));
  }

  void StackEnd_LockedMemberWithALargerOffset_StopsAtTheUnlockedEnd()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, -2 }, "e");
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;
    m_Editor->SetShownSlice(Id(0), last);
    this->Invariant();
    this->Renderer(1)->GetSliceNavigationController()->SetSliceLocked(true);
    const auto cutPoint = this->CutPoint(0);

    QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, this->Renderer(0), 1, false);

    AssertSamePoint("A locked member keeps its slice, so it cannot carry the group past the others' end", cutPoint,
                    this->CutPoint(0));
    CPPUNIT_ASSERT_EQUAL(last, this->Shown(0));
  }

  void StackEnd_GroupMovesWhileAnyMemberCanFollow()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, -2 }, "e");
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;
    m_Editor->SetShownSlice(Id(0), last - 1);
    this->Invariant();
    CPPUNIT_ASSERT_EQUAL(last - 3, this->Shown(1));

    this->Scroll(0, 1);
    CPPUNIT_ASSERT_EQUAL(last, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(last - 2, this->Shown(1));

    this->Scroll(0, 1);
    CPPUNIT_ASSERT_MESSAGE("The member that cannot follow parks", this->Projection(0).parked);
    CPPUNIT_ASSERT(this->Projection(0).pastLastSlice);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(1.0, this->Projection(0).distanceMm, 1e-9);
    CPPUNIT_ASSERT_EQUAL(last, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group moves while a member can follow", last - 1, this->Shown(1));

    this->Scroll(0, 1);
    CPPUNIT_ASSERT_EQUAL(last, this->Shown(1));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(2.0, this->Projection(0).distanceMm, 1e-9);
    const auto cutPoint = this->CutPoint(0);

    this->Scroll(0, 1);
    AssertSamePoint("No member can follow: the group stays", cutPoint, this->CutPoint(0));
    CPPUNIT_ASSERT_EQUAL(last, this->Shown(1));
    CPPUNIT_ASSERT(!this->Projection(1).parked);
  }

  void StackEnd_NoMemberShowsTheCutPoint_StepsFromTheEdgeSlice()
  {
    // Every cell is sagittal on 'global'; another window set the global position three slices
    // beyond the last sagittal slice (x = -5).
    this->AssertSagittalRunsAlongItsStepper(0);
    auto outside = m_Inside;
    outside[0] = -2.0;
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(outside, outside);
    this->Invariant();
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: no member shows the cut point", this->Projection(i).parked);
    }
    const bool pastLastSlice = this->Projection(0).pastLastSlice;
    const int outward = pastLastSlice ? 1 : -1;
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;

    QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, this->Renderer(0), outward, false);
    AssertSamePoint("A step away from every stack, from the edge slice, stops", outside, this->CutPoint(0));

    QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, this->Renderer(0), -outward, false);
    CPPUNIT_ASSERT_MESSAGE("A step back from the edge slice shows the group again", !this->Projection(0).parked);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("...one slice inside the stack", pastLastSlice ? last - 1 : 1u, this->Shown(0));
    this->Invariant();
  }

  void Scroll_CutPointOutsideEveryStack_DragsTheCursorOneSlice()
  {
    // Every cell is sagittal on 'global'; the cut point lies three slices beyond the last
    // sagittal slice (x = -5), the cursor on that last slice, which every cell shows.
    this->AssertSagittalRunsAlongItsStepper(0);
    auto outside = m_Inside;
    outside[0] = -2.0;
    auto onTheEdge = m_Inside;
    onTheEdge[0] = -5.0;
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(outside, onTheEdge);
    this->Invariant();
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: no member shows the cut point", this->Projection(i).parked);
    }
    CPPUNIT_ASSERT_MESSAGE("Fixture: the cut point lies past the last slice", this->Projection(0).pastLastSlice);

    this->Scroll(0, -1);

    auto expected = onTheEdge;
    expected[0] = -6.0;
    AssertSamePoint("The cursor on the scrolled slice moves by the step", expected, this->Cursor(0));
  }

  void Scroll_OneMemberShowsTheCutPoint_DragsTheCursorOneSlice()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, -3 }, "e");
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;
    // Cell 1 shows the last slice, so the group's cut point lies three slices past cell 0's stack.
    m_Editor->SetShownSlice(Id(1), last);
    this->Invariant();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the sender is parked", this->Projection(0).parked);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the other member shows the cut point", !this->Projection(1).parked);
    auto onTheEdge = m_Inside;
    onTheEdge[0] = -5.0;
    m_Editor->SetCursor(Id(0), onTheEdge);
    this->Invariant();

    this->Scroll(0, -1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group moves one slice", last - 1, this->Shown(1));
    auto expected = onTheEdge;
    expected[0] = -6.0;
    AssertSamePoint("The cursor moves by the step", expected, this->Cursor(0));
  }

  /** Cells 0, 1, 2 axial, sagittal and coronal on 'global'; the global cut point three slices
   *  past the last axial slice (z = 133), where only the axial cell cannot show it. Returns the
   *  stepper delta of a scroll back into the axial stack. */
  int MakeMprWithTheCutPointPastTheAxialStack(const mitk::Point3D& cursor)
  {
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->Direction(1, mitk::AnatomicalPlane::Sagittal);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(MakePoint(-15.0, 45.0, 142.0), cursor);
    this->Invariant();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the axial cell cannot show the cut point", this->Projection(0).parked);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the sagittal cell shows it", !this->Projection(1).parked);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the coronal cell shows it", !this->Projection(2).parked);
    const long last = static_cast<long>(this->Stepper(0)->GetSteps()) - 1;
    return this->Projection(0).unclampedPosition > last ? -1 : 1;
  }

  void Scroll_Mpr_CursorOnTheAxialEdge_CutPointPastTheStack_MovesOneSlice()
  {
    const auto inward = this->MakeMprWithTheCutPointPastTheAxialStack(MakePoint(-15.0, 45.0, 133.0));

    this->Scroll(0, inward);

    AssertSamePoint("The cut point comes onto the slice next to the edge", MakePoint(-15.0, 45.0, 130.0),
                    this->CutPoint(0));
    AssertSamePoint("The cursor on the scrolled edge slice moves by the step", MakePoint(-15.0, 45.0, 130.0),
                    this->Cursor(0));
  }

  void Scroll_Mpr_CursorAtTheCutPointPastTheStack_FollowsTheCutPoint()
  {
    const auto inward = this->MakeMprWithTheCutPointPastTheAxialStack(MakePoint(-15.0, 45.0, 142.0));

    this->Scroll(0, inward);

    AssertSamePoint("The cut point comes onto the slice next to the edge", MakePoint(-15.0, 45.0, 130.0),
                    this->CutPoint(0));
    AssertSamePoint("A cursor only in the other windows' slices moves with the cut point",
                    MakePoint(-15.0, 45.0, 130.0), this->Cursor(0));
  }

  void Pacs_WrapsOnceAtTheEndsOfTheUnion()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, -2 }, "e");
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;
    // The end of the union: the member with offset -2 shows the last slice.
    m_Editor->SetShownSlice(Id(1), last);
    this->Invariant();
    CPPUNIT_ASSERT(this->Projection(0).parked);

    this->Scroll(0, 1, true);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wraps to the start of the union", 0u, this->Shown(0));
    CPPUNIT_ASSERT(!this->Projection(0).parked);
    CPPUNIT_ASSERT_MESSAGE("The other member parks before its first slice",
                           this->Projection(1).parked && !this->Projection(1).pastLastSlice);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(2.0, this->Projection(1).distanceMm, 1e-9);

    this->Scroll(0, -1, true);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wraps back to the end of the union", last, this->Shown(1));
    CPPUNIT_ASSERT(!this->Projection(1).parked);
    CPPUNIT_ASSERT(this->Projection(0).parked);
  }

  void SingleSliceSender_StepsTheGlobalTime()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    const auto thin = mitk::ImageGenerator::GenerateRandomImage<short>(16, 16, 1, 3, 1.0, 2.0, 3.0);
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    mitk::RenderingManager::GetInstance()->InitializeView(this->Window(0), thin->GetTimeGeometry());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: a single slice", 1u, this->Stepper(0)->GetSteps());
    auto* time = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetStepper();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: three time steps", 3u, time->GetSteps());
    time->SetPos(0);

    this->Scroll(0, 1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A scroll on a single slice steps the time", 1u, time->GetPos());
  }

  void TimeStepKey_StdAndMxNOpen_StepsOnce()
  {
    m_Std = this->MakeStdMultiWidget();
    auto* stdAxial = m_Std->GetRenderWindow1();
    const auto fourD = mitk::ImageGenerator::GenerateRandomImage<short>(16, 16, 12, 3, 1.0, 2.0, 3.0);
    mitk::RenderingManager::GetInstance()->InitializeView(stdAxial->GetVtkRenderWindow(), fourD->GetTimeGeometry());
    auto* time = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetStepper();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: three time steps", 3u, time->GetSteps());
    time->SetPos(0);

    QmitkDispatcherTest::Key(stdAxial->GetRenderer(), mitk::InteractionEvent::KeyArrowRight);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("One key press in the StdMultiWidget steps the time once", 1u, time->GetPos());
  }

  void SliceLocked_SenderMovesNoGroup()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, 0 }, "l");
    this->Click(0, m_Inside);
    this->Renderer(0)->GetSliceNavigationController()->SetSliceLocked(true);
    const auto cutPoint = this->CutPoint(0);
    const auto other = this->Shown(1);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the next slice exists", this->Shown(0) + 1 < this->Stepper(0)->GetSteps());

    CPPUNIT_ASSERT_THROW_MESSAGE("A locked cell's slice cannot be set",
                                 m_Editor->SetShownSlice(Id(0), this->Shown(0) + 1), mitk::Exception);
    QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, this->Renderer(0), 1, false);

    AssertSamePoint("A locked cell's slice gestures move no group", cutPoint, this->CutPoint(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("...and no other member", other, this->Shown(1));
  }

  void ExternalStepperChange_MovesTheGroup_DragsTheCursor()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, 1 }, "x");
    this->Click(0, m_Inside);
    CPPUNIT_ASSERT_EQUAL(6u, this->Shown(1));

    this->Stepper(0)->SetPos(8);
    this->Invariant();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group follows a stepper set from outside", 9u, this->Shown(1));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cursor on the old slice is dragged", m_Inside[0] + 3.0,
                                         this->Cursor(0)[0], 1e-9);
  }

  void Echoes_MoveNoCutPoint()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, 3 }, "e");
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;
    m_Editor->SetShownSlice(Id(0), last - 1);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a parked member", this->Projection(1).parked);
    const auto cutPoint = this->CutPoint(0);

    // A stepper that tells its observers again what it shows: a range change echoes this way.
    this->Stepper(1)->Modified();
    this->Stepper(0)->Modified();

    AssertSamePoint("An echo is no slice gesture", cutPoint, this->CutPoint(0));
    CPPUNIT_ASSERT(this->Projection(1).parked);
    this->Invariant();
  }

  void GeometryChange_MovesNoCutPoint()
  {
    this->MakeSagittalGroup({ 0, 1 }, { 0, 0 }, "r");
    this->Click(0, m_Inside);
    const auto cutPoint = this->CutPoint(0);
    const auto shown = this->Stepper(0)->GetPos();

    {
      // As an initialization without fit does: steppers move inside a view geometry change.
      mitk::ViewGeometryChangeScope scope;
      scope.AddWindow(this->Window(0), mitk::ViewGeometryChange::Kind::Kept);
      this->Stepper(0)->SetPos(shown + 4);
    }

    AssertSamePoint("A geometry change moves no cut point", cutPoint, this->CutPoint(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The changed window shows the cut point again", shown, this->Stepper(0)->GetPos());
    this->Invariant();
  }

  /** m_Inside, the centre of voxel (5, 5, 3), plus 0.45, 0.45 and 0.4 voxels: a click there leaves the cut point
   *  off every shown plane, so in a turned stack its nearest slice is a neighbour of the one through m_Inside. */
  mitk::Point3D OffTheSliceCentres() const
  {
    auto point = m_Inside;
    point[0] += 0.45;
    point[1] += 0.9;
    point[2] += 1.2;
    return point;
  }

  /** Four drag points that turn a line grabbed at m_Inside + 50 mm in y to about 50 degrees. */
  std::pair<mitk::Point3D, std::vector<mitk::Point3D>> GrabAndDrags() const
  {
    auto grab = m_Inside;
    grab[1] += 50.0;
    std::vector<mitk::Point3D> drags;
    for (int step = 1; step <= 4; ++step)
    {
      auto drag = grab;
      drag[0] -= 15.0 * step;
      drags.push_back(drag);
    }
    return { grab, drags };
  }

  /** The editor again, created after everything that exists now: it observes the rendering manager last. */
  void RecreateEditorLast()
  {
    m_Editor.reset();
    m_Editor = std::make_unique<QmitkMxNMultiWidget>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 3);
    QmitkMxNTest::SetGlobalPositionInto(m_Image->GetGeometry());
  }

  /** The StdMultiWidget's axial, sagittal and coronal windows. */
  std::vector<mitk::SliceNavigationController*> StdControllers() const
  {
    return { m_Std->GetRenderWindow1()->GetSliceNavigationController(),
             m_Std->GetRenderWindow2()->GetSliceNavigationController(),
             m_Std->GetRenderWindow3()->GetSliceNavigationController() };
  }

  /** Sizes the StdMultiWidget's 2D windows and the cells and sets up their cameras, so that world points map to
   *  the display, and clicks the StdMultiWidget's axial window at 'click'. */
  void PrepareDisplayInput(const mitk::Point3D& click)
  {
    std::vector<QmitkRenderWindow*> windows = { m_Std->GetRenderWindow1(), m_Std->GetRenderWindow2(),
                                                m_Std->GetRenderWindow3() };
    for (std::size_t i = 0; i < 3; ++i)
    {
      windows.push_back(m_Editor->GetRenderWindowWidget(Id(i))->GetRenderWindow());
    }
    for (auto* window : windows)
    {
      window->GetVtkRenderWindow()->SetSize(200, 200);
      window->GetRenderer()->Resize(200, 200);
      window->GetRenderer()->PrepareRender();
    }
    auto* stdAxial = m_Std->GetRenderWindow1()->GetRenderer();
    m_Std->GetInteractionEventHandler()->InvokeEvent(
      mitk::DisplaySetCrosshairEvent(mitk::InteractionEvent::New(stdAxial), click));
  }

  /** The normals of the StdMultiWidget's 2D windows (first) and of the cells. */
  std::vector<mitk::Vector3D> Normals() const
  {
    std::vector<mitk::Vector3D> normals;
    for (auto* controller : this->StdControllers())
    {
      normals.push_back(controller->GetCurrentPlaneGeometry()->GetNormal());
    }
    for (std::size_t i = 0; i < 3; ++i)
    {
      normals.push_back(this->Renderer(i)->GetCurrentWorldPlaneGeometry()->GetNormal());
    }
    return normals;
  }

  void AssertCellsNotTurned(const std::vector<mitk::Vector3D>& normalsBefore, const std::string& where) const
  {
    const auto normals = this->Normals();
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Cell " + std::to_string(i) + " is not turned" + where,
                             mitk::Equal(normalsBefore[3 + i], normals[3 + i], 1e-9, false));
    }
  }

  /**
   * The StdMultiWidget's sagittal line, dragged in its axial window in the widget's own rotation mode after a click
   * there off the slice centres. The drag turns the widget's sagittal window around where the widget's planes
   * cross. It turns no MxN cell, not even cell 0, a sagittal member of 'global' showing the same plane: an editor's
   * rotation stays within its own windows, and the cells follow the global position it moves.
   */
  void AssertStdRotationTurnsNoCell()
  {
    this->Direction(0, mitk::AnatomicalPlane::Sagittal);
    this->Direction(1, mitk::AnatomicalPlane::Axial);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    const auto link = m_Editor->GetSyncLink(Id(0), QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 0 is in 'global'", link.has_value() && QmitkMxNGlobalGroupId == link->group);
    this->PrepareDisplayInput(this->OffTheSliceCentres());

    const auto stdControllers = this->StdControllers();
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: Std window " + std::to_string(i) + " shows the slice through the centre",
                             QmitkRotationTest::DistanceFromShownPlane(stdControllers[i], m_Inside) < 1e-6);
      CPPUNIT_ASSERT_MESSAGE("Fixture: cell " + std::to_string(i) + " shows the slice through the centre",
                             QmitkRotationTest::DistanceFromShownPlane(
                               this->Renderer(i)->GetSliceNavigationController(), m_Inside) < 1e-6);
    }
    const auto stdAxialSlice = stdControllers[0]->GetStepper()->GetPos();
    const auto stdCoronalSlice = stdControllers[2]->GetStepper()->GetPos();
    const auto axialCellSlice = this->Stepper(1)->GetPos();
    const auto coronalCellSlice = this->Stepper(2)->GetPos();
    const auto normals = this->Normals();
    m_Notifications = 0;

    m_Std->SetWidgetPlaneMode(QmitkCrosshairRotationMode::Single);
    const auto [grab, drags] = this->GrabAndDrags();
    QmitkRotationTest::DispatchRotation(m_Std->GetRenderWindow1()->GetRenderer(), grab, drags,
                                        [&](const std::string& where)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: the Std sagittal line turned" + where,
                             !mitk::Equal(normals[1], stdControllers[1]->GetCurrentPlaneGeometry()->GetNormal(), 1e-3,
                                          false));
      this->AssertCellsNotTurned(normals, where);
      CPPUNIT_ASSERT_MESSAGE("The turned Std window keeps the slice through the rotation centre" + where,
                             QmitkRotationTest::DistanceFromShownPlane(stdControllers[1], m_Inside) < 1e-6);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The Std axial window stays" + where, stdAxialSlice, stdControllers[0]->GetStepper()->GetPos());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The Std coronal window stays" + where, stdCoronalSlice,
                                   stdControllers[2]->GetStepper()->GetPos());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The axial cell stays" + where, axialCellSlice, this->Stepper(1)->GetPos());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The coronal cell stays" + where, coronalCellSlice, this->Stepper(2)->GetPos());
      this->Invariant();
    });

    const auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The global position moved once", 1u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE("The cut point moved to where the Std widget's planes cross: " +
                             ToString(globalPosition->GetCutPoint()),
                           mitk::Equal(m_Inside, globalPosition->GetCutPoint(), 1e-6, false));
    CPPUNIT_ASSERT_MESSAGE("The cursor moved with it: " + ToString(globalPosition->GetCursor()),
                           mitk::Equal(globalPosition->GetCutPoint(), globalPosition->GetCursor(), 1e-6, false));
  }

  void StdRotation_StdFirst_TurnsNoCell()
  {
    m_Std = this->MakeStdMultiWidget();
    this->RecreateEditorLast();
    this->AssertStdRotationTurnsNoCell();
  }

  void StdRotation_MxNFirst_TurnsNoCell()
  {
    m_Std = this->MakeStdMultiWidget();
    this->AssertStdRotationTurnsNoCell();
  }

  /**
   * The cells are axial members of 'global' one slice apart (offsets -1, 0 and +1), so in the StdMultiWidget's
   * sagittal window their planes lie within Core's reach of the widget's axial line. They belong to another editor:
   * dragging that line in the widget's rotation mode turns it.
   */
  void StdRotation_LightboxOpen_TurnsTheGrabbedLine()
  {
    m_Std = this->MakeStdMultiWidget();
    for (std::size_t i = 0; i < 3; ++i)
    {
      this->Direction(i, mitk::AnatomicalPlane::Axial);
      this->Link(i, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId, static_cast<int>(i) - 1);
    }
    this->PrepareDisplayInput(m_Inside);

    const auto stdControllers = this->StdControllers();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the Std axial window shows the slice through the centre",
                           QmitkRotationTest::DistanceFromShownPlane(stdControllers[0], m_Inside) < 1e-6);
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 0 shows the slice below",
                           QmitkRotationTest::DistanceFromShownPlane(this->Renderer(0)->GetSliceNavigationController(),
                                                                     m_Inside) > 1.0);
    const auto normals = this->Normals();

    // In the sagittal window: on the axial line, far from the coronal one; dragged along z.
    auto grab = m_Inside;
    grab[1] += 50.0;
    std::vector<mitk::Point3D> drags;
    for (int step = 1; step <= 4; ++step)
    {
      auto drag = grab;
      drag[2] -= 15.0 * step;
      drags.push_back(drag);
    }

    m_Std->SetWidgetPlaneMode(QmitkCrosshairRotationMode::Single);
    QmitkRotationTest::DispatchRotation(m_Std->GetRenderWindow2()->GetRenderer(), grab, drags,
                                        [&](const std::string& where)
    {
      CPPUNIT_ASSERT_MESSAGE("The Std axial line turned" + where,
                             !mitk::Equal(normals[0], stdControllers[0]->GetCurrentPlaneGeometry()->GetNormal(), 1e-3,
                                          false));
      CPPUNIT_ASSERT_MESSAGE("The turned Std window keeps the slice through the rotation centre" + where,
                             QmitkRotationTest::DistanceFromShownPlane(stdControllers[0], m_Inside) < 1e-6);
      this->AssertCellsNotTurned(normals, where);
      this->Invariant();
    });
  }

  /** With the StdMultiWidget in its coupled rotation mode, a drag in a cell across the widget's sagittal line
   *  turns nothing: the widget's rotation reacts to its own windows only. */
  void StdRotationMode_DragInACell_TurnsNothing()
  {
    m_Std = this->MakeStdMultiWidget();
    this->Direction(0, mitk::AnatomicalPlane::Sagittal);
    this->Direction(1, mitk::AnatomicalPlane::Axial);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    this->PrepareDisplayInput(m_Inside);
    const auto normals = this->Normals();

    m_Std->SetWidgetPlaneMode(QmitkCrosshairRotationMode::Coupled);
    const auto [grab, drags] = this->GrabAndDrags();
    QmitkRotationTest::DispatchRotation(this->Renderer(1), grab, drags, [&](const std::string& where)
    {
      const auto now = this->Normals();
      for (std::size_t i = 0; i < 3; ++i)
      {
        CPPUNIT_ASSERT_MESSAGE("Std window " + std::to_string(i) + " is not turned" + where,
                               mitk::Equal(normals[i], now[i], 1e-9, false));
      }
      this->AssertCellsNotTurned(normals, where);
    });
  }

  /**
   * The StdMultiWidget created first and the editor after it, so the cells are registered last. Cell 2 is a
   * coronal member of 'global' with slice offset +3, three slices from the widget's coronal plane and the last
   * coronal plane Core sees. The widget's sagittal line, dragged in its axial window far from every coronal line,
   * turns around where the widget's own planes cross: the global position moves once, to that crossing, and no
   * window the drag does not turn moves.
   */
  void AssertStdRotationIgnoresAnOffsetCell(bool coupled)
  {
    m_Std = this->MakeStdMultiWidget();
    this->RecreateEditorLast();
    this->Direction(0, mitk::AnatomicalPlane::Sagittal);
    this->Direction(1, mitk::AnatomicalPlane::Axial);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    this->Link(2, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId, 3);
    this->PrepareDisplayInput(this->OffTheSliceCentres());

    const auto stdControllers = this->StdControllers();
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: Std window " + std::to_string(i) + " shows the slice through the centre",
                             QmitkRotationTest::DistanceFromShownPlane(stdControllers[i], m_Inside) < 1e-6);
    }
    const auto click = mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCutPoint();
    const auto stdAxialSlice = stdControllers[0]->GetStepper()->GetPos();
    const auto stdCoronalSlice = stdControllers[2]->GetStepper()->GetPos();
    const auto axialCellSlice = this->Stepper(1)->GetPos();
    const auto coronalCellSlice = this->Stepper(2)->GetPos();
    const auto normals = this->Normals();
    m_Notifications = 0;

    m_Std->SetWidgetPlaneMode(coupled ? QmitkCrosshairRotationMode::Coupled : QmitkCrosshairRotationMode::Single);
    const auto [grab, drags] = this->GrabAndDrags();
    QmitkRotationTest::DispatchRotation(m_Std->GetRenderWindow1()->GetRenderer(), grab, drags,
                                        [&](const std::string& where)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: the Std sagittal line turned" + where,
                             !mitk::Equal(normals[1], stdControllers[1]->GetCurrentPlaneGeometry()->GetNormal(), 1e-3,
                                          false));
      const auto cutPoint = mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCutPoint();
      CPPUNIT_ASSERT_MESSAGE("The cut point stays or moves to where the Std widget's planes cross" + where + ": " +
                               ToString(cutPoint),
                             click == cutPoint || mitk::Equal(m_Inside, cutPoint, 1e-6, false));
      CPPUNIT_ASSERT_MESSAGE("The global position moves at most once" + where, m_Notifications <= 1);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The Std axial window stays" + where, stdAxialSlice,
                                   stdControllers[0]->GetStepper()->GetPos());
      if (coupled)
      {
        CPPUNIT_ASSERT_MESSAGE("The turned Std coronal window keeps the slice through the rotation centre" + where,
                               QmitkRotationTest::DistanceFromShownPlane(stdControllers[2], m_Inside) < 1e-6);
      }
      else
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE("The Std coronal window stays" + where, stdCoronalSlice,
                                     stdControllers[2]->GetStepper()->GetPos());
      }
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The axial cell stays" + where, axialCellSlice, this->Stepper(1)->GetPos());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The coronal cell stays" + where, coronalCellSlice, this->Stepper(2)->GetPos());
      this->AssertCellsNotTurned(normals, where);
      this->Invariant();
    });
  }

  void StdRotation_CentreNearAnOffsetCell_DoesNotSlideTheGlobalPosition()
  {
    this->AssertStdRotationIgnoresAnOffsetCell(false);
  }

  void StdCoupledRotation_CentreNearAnOffsetCell_DoesNotJumpTheGlobalPosition()
  {
    this->AssertStdRotationIgnoresAnOffsetCell(true);
  }

  /**
   * A rotation in MxN cell 0 of a named group turns cell 1 of the same group: the turned cell keeps the slice
   * through the rotation centre, and the group's other member does not move.
   */
  void Rotation_NamedGroup_TurnedCellKeepsTheRotationCentre()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->Direction(1, mitk::AnatomicalPlane::Sagittal);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    for (std::size_t i = 0; i < 3; ++i)
    {
      this->Link(i, QmitkMxNSyncDimension::Slice, "g");
      this->Link(i, QmitkMxNSyncDimension::Crosshair, "g");
      this->ShowTwoD(i);
    }
    this->Click(0, this->OffTheSliceCentres());
    for (std::size_t i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: cell " + std::to_string(i) + " shows the slice through the centre",
                             QmitkRotationTest::DistanceFromShownPlane(
                               this->Renderer(i)->GetSliceNavigationController(), m_Inside) < 1e-6);
    }
    const auto axialSlice = this->Stepper(0)->GetPos();
    const auto coronalSlice = this->Stepper(2)->GetPos();
    const auto sagittalNormal = this->Renderer(1)->GetCurrentWorldPlaneGeometry()->GetNormal();

    const auto [grab, drags] = this->GrabAndDrags();
    auto broadcast = QmitkRotationTest::MakeRotatingBroadcast(false);
    QmitkRotationTest::DragRotation(broadcast, this->Renderer(0), grab, drags, [&](const std::string& where)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: the sagittal cell turned" + where,
                             !mitk::Equal(sagittalNormal, this->Renderer(1)->GetCurrentWorldPlaneGeometry()->GetNormal(),
                                          1e-3, false));
      CPPUNIT_ASSERT_MESSAGE("The turned cell keeps the slice through the rotation centre" + where,
                             QmitkRotationTest::DistanceFromShownPlane(
                               this->Renderer(1)->GetSliceNavigationController(), m_Inside) < 1e-6);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The axial cell stays" + where, axialSlice, this->Stepper(0)->GetPos());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The coronal cell stays" + where, coronalSlice, this->Stepper(2)->GetPos());
      this->Invariant();
    });
  }

  /**
   * The global cut point lies far past the sagittal stack, so the sagittal cell is parked on its edge slice, and
   * the cursor lies inside the data, apart from the cut point. Turning the sagittal line in the axial cell moves
   * the cut point onto the turned slice; the cursor, which never showed as the cut point, stays where it was.
   */
  void Rotation_GlobalCutPointPastTheTurnedStack_CursorStaysInTheData()
  {
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->Direction(1, mitk::AnatomicalPlane::Sagittal);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    for (std::size_t i = 0; i < 3; ++i)
    {
      auto* renderWindow = m_Editor->GetRenderWindowWidget(Id(i))->GetRenderWindow();
      renderWindow->GetVtkRenderWindow()->SetSize(200, 200);
      renderWindow->GetRenderer()->Resize(200, 200);
      renderWindow->GetRenderer()->PrepareRender();
    }
    auto cutPoint = m_Inside;
    cutPoint[0] = 300.0;
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(cutPoint, m_Inside);
    this->Invariant();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the sagittal cell is parked", this->Projection(1).parked);

    // On the sagittal cell's edge slice in the axial cell, far from the coronal line.
    auto grab = m_Inside;
    grab[0] = -5.0;
    grab[1] += 50.0;
    std::vector<mitk::Point3D> drags;
    for (int step = 1; step <= 4; ++step)
    {
      auto drag = grab;
      drag[0] -= 15.0 * step;
      drags.push_back(drag);
    }

    auto broadcast = QmitkRotationTest::MakeRotatingBroadcast(false);
    QmitkRotationTest::DragRotation(broadcast, this->Renderer(0), grab, drags, [&](const std::string& where)
    {
      const auto cursor = this->Cursor(0);
      CPPUNIT_ASSERT_MESSAGE("The cursor stays inside the data" + where + ": " + ToString(cursor),
                             m_Image->GetGeometry()->IsInside(cursor));
      AssertSamePoint("The cursor stays where it was" + where, m_Inside, cursor);
      this->Invariant();
    });
  }

  void GlobalFit_KeepsCursors_CentresGroups_NotifiesOnce()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);
    this->Link(0, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "n", 2);
    this->Link(1, QmitkMxNSyncDimension::Crosshair, "n");
    this->Click(0, m_Inside);
    m_Editor->SetShownSlice(Id(1), 2);
    m_Editor->SetCursor(Id(1), m_OtherInside);
    m_Notifications = 0;

    mitk::RenderingManager::GetInstance()->InitializeViews(m_Image->GetTimeGeometry(),
                                                           mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    this->Invariant();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The global position notifies once", 1u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE("The global cursor is kept bit-exactly", m_Inside == this->Cursor(0));
    CPPUNIT_ASSERT_MESSAGE("A named group's cursor is kept bit-exactly", m_OtherInside == this->Cursor(1));
    for (const std::size_t index : { std::size_t(0), std::size_t(1) })
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Window " + std::to_string(index) + " is centered",
                                   this->Stepper(index)->GetSteps() / 2, this->Stepper(index)->GetPos());
    }
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The offset stays", this->Shown(1) + 2, this->Shown(2));
  }

  void SingleWindowFit_ChangesOnlyThatWindowsGroups()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "m");
    m_Editor->SetShownSlice(Id(1), 2);
    m_Editor->SetShownSlice(Id(2), 2);
    const auto other = this->CutPoint(2);

    mitk::RenderingManager::GetInstance()->InitializeView(this->Window(1), m_Image->GetTimeGeometry());
    this->Invariant();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The fitted window's group is centered", this->Stepper(1)->GetSteps() / 2,
                                 this->Stepper(1)->GetPos());
    AssertSamePoint("Another group stays", other, this->CutPoint(2));
    CPPUNIT_ASSERT_EQUAL(2u, this->Shown(2));
  }

  void SingleWindowFit_CentresEveryMemberOnTheFittedGeometry()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->Direction(1, mitk::AnatomicalPlane::Sagittal);
    this->Direction(2, mitk::AnatomicalPlane::Coronal);
    for (std::size_t i = 0; i < 3; ++i)
    {
      this->Link(i, QmitkMxNSyncDimension::Slice, "n");
    }
    // Every member slices the image's own geometry. Its center lies between two slices of the
    // sagittal and coronal stacks (16 slices each, spacing 1 and 2).
    mitk::RenderingManager::GetInstance()->InitializeViews(m_Image->GetTimeGeometry(),
                                                           mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    for (const std::size_t index : { std::size_t(1), std::size_t(2) })
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: the center lies off the centered slice of window " + std::to_string(index),
                             this->DistanceFromSlice(index, this->Stepper(index)->GetSteps() / 2,
                                                     m_Image->GetGeometry()->GetCenter()) > 0.25);
    }
    this->Click(0, m_Inside);

    mitk::RenderingManager::GetInstance()->InitializeView(this->Window(0), m_Image->GetTimeGeometry());
    this->Invariant();

    const auto cutPoint = this->CutPoint(0);
    for (std::size_t i = 0; i < 3; ++i)
    {
      const unsigned int centred = this->Stepper(i)->GetSteps() / 2;
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The fitted value lies on the centered slice of window " + std::to_string(i),
                                           0.0, this->DistanceFromSlice(i, centred, cutPoint), 1e-6);
    }
  }

  void FailedOwnFit_TheNextGlobalFitCentresTheGroups()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    m_Editor->SetShownSlice(Id(1), 2);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the group is off the center",
                           this->Stepper(1)->GetSteps() / 2 != this->Stepper(1)->GetPos());
    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(Id(1)));

    // Core cannot give a bounding box with an extent to a dimension beyond double precision.
    auto flat = mitk::Geometry3D::New();
    mitk::BaseGeometry::BoundsArrayType bounds;
    bounds[0] = 0.0;
    bounds[1] = 10.0;
    bounds[2] = 0.0;
    bounds[3] = 10.0;
    bounds[4] = 1e20;
    bounds[5] = 1e20;
    flat->SetBounds(bounds);
    auto degenerate = mitk::ProportionalTimeGeometry::New();
    degenerate->Initialize(flat, 1);
    CPPUNIT_ASSERT_THROW_MESSAGE("Fixture: the editor's own fit fails", m_Editor->InitializeViews(degenerate, true),
                                 mitk::Exception);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the failed fit moved nothing", 2u, this->Stepper(1)->GetPos());

    mitk::RenderingManager::GetInstance()->InitializeViews(m_Image->GetTimeGeometry(),
                                                           mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    this->Invariant();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The fit of every window centers the group of the window the failed fit touched",
                                 this->Stepper(1)->GetSteps() / 2, this->Stepper(1)->GetPos());
  }

  void OrientationFlip_KeepsTheGroupAndItsOtherMembers()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "n");
    this->Click(1, m_Inside);
    const auto cutPoint = this->CutPoint(1);
    const auto slice = this->Stepper(1)->GetPos();

    this->Direction(2, mitk::AnatomicalPlane::Axial);
    this->Invariant();

    AssertSamePoint("A flip changes no value", cutPoint, this->CutPoint(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The other member stays", slice, this->Stepper(1)->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The flipped cell shows the cut point", this->Through(2, cutPoint), this->Shown(2));
  }

  void OrientationFlip_FirstInitializedComponentMember_KeepsTheGroupsValue()
  {
    // Cell 1 never had a geometry; the flip of cell 2 gives it its group's geometry with a fit,
    // inside the flip's own initialization.
    this->RecreateEditorWithoutData();
    auto node = mitk::DataNode::New();
    node->SetName("image");
    node->SetData(m_Image);
    m_DataStorage->Add(node);
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    for (std::size_t i = 0; i < 3; ++i)
    {
      this->Link(i, QmitkMxNSyncDimension::Slice, "n");
    }
    mitk::RenderingManager::GetInstance()->InitializeView(this->Window(0), m_Image->GetTimeGeometry());
    mitk::RenderingManager::GetInstance()->InitializeView(this->Window(2), m_Image->GetTimeGeometry());
    this->Click(0, m_Inside);
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 1 has no geometry",
                           nullptr == this->Renderer(1)->GetSliceNavigationController()->GetInputWorldTimeGeometry());
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 1 shows no slices", !m_Editor->GetSliceProjection(Id(1)).has_value());

    this->Direction(2, mitk::AnatomicalPlane::Axial);
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("Fixture: the flip initialized cell 1", m_Editor->GetSliceProjection(Id(1)).has_value());
    AssertSamePoint("A flip changes no value", m_Inside, this->CutPoint(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The member initialized first shows it", this->Through(1, m_Inside), this->Shown(1));
  }

  void OrientationFlip_LoneCell_ShowsTheFittedPan()
  {
    this->ShowTwoD(0);
    // Zoomed in, so the panning range does not clamp the position to the center.
    const double zoomed = 0.25 * this->Scale(0);
    this->SetCamera(0, zoomed, MakePlanePoint(5.0, 6.0));

    this->Direction(0, this->OtherPlaneThan(0));
    this->Invariant();

    const auto center = this->FittedCenter(0);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the new plane's center is not the old pan value",
                           (center - MakePlanePoint(5.0, 6.0)).GetNorm() > 1.0);
    CPPUNIT_ASSERT_MESSAGE("A pan value of the old plane is not shown on the new one",
                           (center - this->Position(0)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A flip keeps the zoom", zoomed, this->Scale(0), 1e-9);
  }

  void OrientationFlip_WholePanGroup_ReseedsFromTheFit()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    for (const std::size_t index : { 0, 1 })
    {
      this->Link(index, QmitkMxNSyncDimension::Pan, "p");
      this->Link(index, QmitkMxNSyncDimension::Zoom, "z");
      this->Link(index, QmitkMxNSyncDimension::Orientation, "o");
    }
    this->SetCamera(0, 0.25 * this->Scale(0), MakePlanePoint(5.0, 6.0));

    this->Direction(0, this->OtherPlaneThan(0));
    this->Invariant();

    for (const std::size_t index : { 0, 1 })
    {
      const auto center = this->FittedCenter(index);
      CPPUNIT_ASSERT_MESSAGE("Fixture: the new plane's center is not the old pan value",
                             (center - MakePlanePoint(5.0, 6.0)).GetNorm() > 1.0);
      CPPUNIT_ASSERT_MESSAGE("Window " + std::to_string(index) + " shows the new plane's fitted center",
                             (center - this->Position(index)).GetNorm() < 1e-6);
    }
  }

  void OrientationFlip_PartOfAMixedPanGroup_KeepsTheGroupValue()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    for (const std::size_t index : { 0, 1 })
    {
      this->Link(index, QmitkMxNSyncDimension::Pan, "p");
      this->Link(index, QmitkMxNSyncDimension::Zoom, "z");
    }
    this->SetCamera(0, 0.25 * this->Scale(0), MakePlanePoint(5.0, 6.0));
    const auto position = this->Position(0);

    this->Direction(1, this->OtherPlaneThan(1));
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("A member that keeps its plane keeps the group's pan",
                           (position - this->Position(0)).GetNorm() < 1e-6);
  }

  void OrientationFlip_PanGroupOneAfterAnother_ReseedsFromTheFit()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    for (const std::size_t index : { 0, 1 })
    {
      this->Link(index, QmitkMxNSyncDimension::Pan, "p");
      this->Link(index, QmitkMxNSyncDimension::Zoom, "z");
    }
    this->SetCamera(0, 0.25 * this->Scale(0), MakePlanePoint(5.0, 6.0));
    const double zoomed = this->Scale(0);
    const auto plane = this->OtherPlaneThan(0);

    this->Direction(0, plane);
    this->Invariant();
    this->Direction(1, plane);
    this->Invariant();

    for (const std::size_t index : { 0, 1 })
    {
      const auto center = this->FittedCenter(index);
      CPPUNIT_ASSERT_MESSAGE("Fixture: the new plane's center is not the old pan value",
                             (center - MakePlanePoint(5.0, 6.0)).GetNorm() > 1.0);
      CPPUNIT_ASSERT_MESSAGE("Window " + std::to_string(index) + " shows the new plane's fitted center",
                             (center - this->Position(index)).GetNorm() < 1e-6);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A flip keeps the zoom", zoomed, this->Scale(index), 1e-9);
    }
  }

  void RenderModeRoundTrip_KeepsTheGroupAndItsOtherMembers()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "n");
    this->Click(1, m_Inside);
    const auto cutPoint = this->CutPoint(1);
    const auto slice = this->Stepper(1)->GetPos();

    m_Editor->SetRenderMode(Id(2), QmitkMxNMultiWidget::RenderMode::ThreeD);
    AssertSamePoint("Turning 3D changes no value", cutPoint, this->CutPoint(1));
    CPPUNIT_ASSERT_EQUAL(slice, this->Stepper(1)->GetPos());

    m_Editor->SetRenderMode(Id(2), QmitkMxNMultiWidget::RenderMode::TwoD);
    this->Invariant();
    AssertSamePoint("Turning back changes no value", cutPoint, this->CutPoint(1));
    CPPUNIT_ASSERT_EQUAL(slice, this->Stepper(1)->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The cell shows the group's cut point again", this->Through(2, cutPoint),
                                 this->Shown(2));
  }

  void ReinitWithoutFit_KeepsCutPointsAndCursors()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);
    this->Link(0, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(1, QmitkMxNSyncDimension::Crosshair, "n");
    this->Click(0, m_OtherInside);
    this->Click(1, m_Inside);

    // Another origin, both points still inside.
    auto shifted = m_Image->Clone();
    shifted->GetGeometry()->SetOrigin(MakePoint(-18.0, 39.0, 106.0));

    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(Id(1)));
    m_Editor->InitializeViews(shifted->GetTimeGeometry(), false);
    this->Invariant();
    AssertSamePoint("The named cut point stays", m_Inside, this->CutPoint(1));
    AssertSamePoint("The named cursor stays", m_Inside, this->Cursor(1));
    AssertSamePoint("The global cut point stays", m_OtherInside, this->CutPoint(0));
    AssertSamePoint("The global cursor stays", m_OtherInside, this->Cursor(0));
    CPPUNIT_ASSERT_EQUAL(this->Through(1, m_Inside), this->Shown(1));

    m_Editor->SetInteractionReferenceGeometry(m_Image->GetTimeGeometry());
    m_Editor->GetRenderWindowWidget(Id(1))->OnResetGeometry();
    this->Invariant();
    AssertSamePoint("Aligning the view keeps the cut point", m_Inside, this->CutPoint(1));
    AssertSamePoint("Aligning the view keeps the cursor", m_Inside, this->Cursor(1));
    CPPUNIT_ASSERT_EQUAL(this->Through(1, m_Inside), this->Shown(1));
  }

  void NamedGroupOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "n");
    this->Click(1, m_Inside);
    auto elsewhere = mitk::ImageGenerator::GenerateGradientImage<short>(8, 8, 8, 1.0f, 1.0f, 1.0f);
    elsewhere->GetGeometry()->SetOrigin(MakePoint(200.0, 200.0, 200.0));

    {
      mitk::ViewGeometryChangeScope scope;
      mitk::RenderingManager::GetInstance()->InitializeView(this->Window(1), elsewhere->GetTimeGeometry(), false);
      mitk::RenderingManager::GetInstance()->InitializeView(this->Window(2), elsewhere->GetTimeGeometry(), false);
    }
    this->Invariant();

    const auto expected = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(elsewhere->GetGeometry(), m_Inside);
    CPPUNIT_ASSERT_MESSAGE(ToString(expected) + " vs " + ToString(this->CutPoint(1)),
                           mitk::Equal(expected, this->CutPoint(1), 1e-6, false));
    AssertSamePoint("The cursor stays", m_Inside, this->Cursor(1));
    CPPUNIT_ASSERT(!this->Projection(1).parked);
  }

  void NamedGroupOutsideTheNewGeometry_FitsTheGroupsCameras()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "n");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(2, QmitkMxNSyncDimension::Zoom, "z");
    this->Click(1, m_Inside);
    const double zoomed = 0.25 * this->Scale(1);
    this->SetCamera(1, zoomed);
    auto elsewhere = mitk::ImageGenerator::GenerateGradientImage<short>(8, 8, 8, 1.0f, 1.0f, 1.0f);
    elsewhere->GetGeometry()->SetOrigin(MakePoint(200.0, 200.0, 200.0));

    {
      mitk::ViewGeometryChangeScope scope;
      mitk::RenderingManager::GetInstance()->InitializeView(this->Window(1), elsewhere->GetTimeGeometry(), false);
      mitk::RenderingManager::GetInstance()->InitializeView(this->Window(2), elsewhere->GetTimeGeometry(), false);
    }
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("The windows fit their cameras: the zoom group no longer holds the zoom it had",
                           std::abs(this->CameraOf(1).requestedHalfHeight - zoomed) > 1e-3);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("...but the fitted one", this->Scale(1), this->CameraOf(1).requestedHalfHeight, 1e-9);
  }

  void LoneCellOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Click(1, m_Inside);
    auto elsewhere = mitk::ImageGenerator::GenerateGradientImage<short>(8, 8, 8, 1.0f, 1.0f, 1.0f);
    elsewhere->GetGeometry()->SetOrigin(MakePoint(200.0, 200.0, 200.0));

    {
      mitk::ViewGeometryChangeScope scope;
      mitk::RenderingManager::GetInstance()->InitializeView(this->Window(1), elsewhere->GetTimeGeometry(), false);
    }
    this->Invariant();

    const auto expected = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(elsewhere->GetGeometry(), m_Inside);
    CPPUNIT_ASSERT_MESSAGE("A cell without a slice link is a group of one: " + ToString(expected) + " vs " +
                             ToString(this->CutPoint(1)),
                           mitk::Equal(expected, this->CutPoint(1), 1e-6, false));
    AssertSamePoint("The cursor stays", m_Inside, this->Cursor(1));
    CPPUNIT_ASSERT(!this->Projection(1).parked);
  }

  void LoneCellOutsideTheNewGeometry_FitsItsCamera()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Click(1, m_Inside);
    const double zoomed = 0.25 * this->Scale(1);
    this->SetCamera(1, zoomed);
    auto elsewhere = mitk::ImageGenerator::GenerateGradientImage<short>(8, 8, 8, 1.0f, 1.0f, 1.0f);
    elsewhere->GetGeometry()->SetOrigin(MakePoint(200.0, 200.0, 200.0));

    {
      mitk::ViewGeometryChangeScope scope;
      mitk::RenderingManager::GetInstance()->InitializeView(this->Window(1), elsewhere->GetTimeGeometry(), false);
    }
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("The window fits its camera: its zoom value is no longer the zoom it had",
                           std::abs(this->CameraOf(1).requestedHalfHeight - zoomed) > 1e-3);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("...but the fitted one", this->Scale(1), this->CameraOf(1).requestedHalfHeight, 1e-9);
  }

  void EditorReinitWithoutFit_GroupOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    // A group of one named member, so no other member still contains the cut point.
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Click(1, m_Inside);
    auto elsewhere = mitk::ImageGenerator::GenerateGradientImage<short>(8, 8, 8, 1.0f, 1.0f, 1.0f);
    elsewhere->GetGeometry()->SetOrigin(MakePoint(200.0, 200.0, 200.0));

    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(Id(1)));
    m_Editor->InitializeViews(elsewhere->GetTimeGeometry(), false);
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("Fixture: the editor re-initialized cell 1",
                           elsewhere->GetGeometry()->IsInside(this->Renderer(1)->GetCurrentWorldPlaneGeometry()->GetCenter()));
    const auto expected = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(elsewhere->GetGeometry(), m_Inside);
    CPPUNIT_ASSERT_MESSAGE("The editor's re-init without fit follows the same rule as RenderingManager's: " +
                             ToString(expected) + " vs " + ToString(this->CutPoint(1)),
                           mitk::Equal(expected, this->CutPoint(1), 1e-6, false));
    AssertSamePoint("The cursor stays", m_Inside, this->Cursor(1));
    CPPUNIT_ASSERT(!this->Projection(1).parked);
  }

  void SingleWindowReinit_ThatCannotShowTheCutPoint_Parks()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(1, QmitkMxNSyncDimension::Slice, "n");
    this->Link(2, QmitkMxNSyncDimension::Slice, "n");
    this->Click(1, m_Inside);
    auto elsewhere = mitk::ImageGenerator::GenerateGradientImage<short>(8, 8, 8, 1.0f, 1.0f, 1.0f);
    elsewhere->GetGeometry()->SetOrigin(MakePoint(200.0, 200.0, 200.0));

    mitk::RenderingManager::GetInstance()->InitializeView(this->Window(2), elsewhere->GetTimeGeometry(), false);
    this->Invariant();

    AssertSamePoint("A re-init of one window moves no value", m_Inside, this->CutPoint(1));
    CPPUNIT_ASSERT_MESSAGE("The window that cannot show it parks", this->Projection(2).parked);
  }

  void Drift_ScrollPastTheStackEndAndBack_KeepsTheOffsets()
  {
    this->MakeSagittalGroup({ 0, 1, 2 }, { -1, 0, 1 }, "lb");
    m_Editor->SetShownSlice(Id(1), 12);
    this->Invariant();

    for (int i = 0; i < 6; ++i)
    {
      this->Scroll(1, 1);
    }
    // Four of the six steps moved the group; the last two found no member to follow.
    for (int i = 0; i < 4; ++i)
    {
      this->Scroll(1, -1);
    }

    CPPUNIT_ASSERT_EQUAL(11u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(12u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL(13u, this->Shown(2));
  }

  void Drift_PacsWrap_KeepsTheOffsets()
  {
    this->MakeSagittalGroup({ 0, 1, 2 }, { -1, 0, 1 }, "lb");
    const unsigned int last = this->Stepper(0)->GetSteps() - 1;
    // The end of the union: the tile with offset -1 shows the last slice.
    m_Editor->SetShownSlice(Id(0), last);
    this->Invariant();

    this->Scroll(1, 1, true);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group wraps once: the tile with offset +1 shows the first slice", 0u,
                                 this->Shown(2));
    CPPUNIT_ASSERT(!this->Projection(2).parked);

    this->Scroll(1, 1);
    this->Scroll(1, 1);

    CPPUNIT_ASSERT_EQUAL(0u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(1u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL(2u, this->Shown(2));
  }

  void Drift_ClickInAnOffsetWindow_MovesTheGroupOnce()
  {
    this->MakeSagittalGroup({ 0, 1, 2 }, { -1, 0, 1 }, "ctx");

    this->Click(1, m_Inside);
    CPPUNIT_ASSERT_EQUAL(4u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(5u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL(6u, this->Shown(2));

    this->Click(0, m_OtherInside);
    CPPUNIT_ASSERT_EQUAL(10u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(11u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL(12u, this->Shown(2));
  }

  void Drift_SetSelectedPosition_FollowsGroupsAndOffsets()
  {
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);
    this->Link(0, QmitkMxNSyncDimension::Slice, "ctx");
    this->Link(1, QmitkMxNSyncDimension::Slice, "ctx", 1);
    this->Link(2, QmitkMxNSyncDimension::Slice, "other");
    const auto other = this->Stepper(2)->GetPos();

    m_Editor->SetSelectedPosition(m_Inside, mitk::SelectedPositionScope::Window, Id(0));
    this->Invariant();
    CPPUNIT_ASSERT_EQUAL(5u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(6u, this->Shown(1));
    CPPUNIT_ASSERT_EQUAL(other, this->Stepper(2)->GetPos());

    m_Editor->SetSelectedPosition(m_OtherInside, mitk::SelectedPositionScope::Global);
    this->Invariant();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The global position reaches no named group", 5u, this->Shown(0));
    CPPUNIT_ASSERT_EQUAL(other, this->Stepper(2)->GetPos());
  }

  void Presets_GestureSet_KeepEveryGroupShown()
  {
    for (const auto& preset : QmitkMxNPresets::All())
    {
      const std::string where = " (preset " + preset.id.toStdString() + ")";
      m_Editor->ApplyLayout(QmitkMxNPresets::DocumentFor(preset, QStringLiteral("mxn")));
      QmitkMxNTest::SetGlobalPositionInto(m_Image->GetGeometry());
      QmitkMxNTest::AssertGroupInvariant(*m_Editor);

      for (const auto& descriptor : m_Editor->ListWindowDescriptors())
      {
        if (QmitkMxNMultiWidget::RenderMode::ThreeD == m_Editor->GetRenderMode(descriptor.id))
        {
          continue;
        }
        auto* renderer = mitk::BaseRenderer::GetInstance(
          m_Editor->GetRenderWindowWidget(descriptor.id)->GetRenderWindow()->GetVtkRenderWindow());
        const auto* plane = renderer->GetSliceNavigationController()->GetCurrentPlaneGeometry();
        CPPUNIT_ASSERT_MESSAGE("A 2D window has a plane" + where, nullptr != plane);

        QmitkMxNTest::Fire<mitk::DisplaySetCrosshairEvent>(*m_Editor, renderer,
                                                           plane->ProjectPointOntoPlane(plane->GetCenter()));
        QmitkMxNTest::AssertGroupInvariant(*m_Editor);

        const int steps = static_cast<int>(renderer->GetSliceNavigationController()->GetStepper()->GetSteps());
        for (const int delta : { 1, -1 })
        {
          for (int i = 0; i < steps + 2; ++i)
          {
            QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, renderer, delta, false);
          }
          QmitkMxNTest::AssertGroupInvariant(*m_Editor);
        }

        m_Editor->SetSelectedPosition(m_Inside, mitk::SelectedPositionScope::Window, descriptor.id);
        QmitkMxNTest::AssertGroupInvariant(*m_Editor);
      }

      mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(m_OtherInside, m_OtherInside);
      QmitkMxNTest::AssertGroupInvariant(*m_Editor);

      // Zoom to the limit and back, and a pan, in every window; a 3D window zooms by dollying.
      for (const auto& descriptor : m_Editor->ListWindowDescriptors())
      {
        auto* renderer = mitk::BaseRenderer::GetInstance(
          m_Editor->GetRenderWindowWidget(descriptor.id)->GetRenderWindow()->GetVtkRenderWindow());
        if (QmitkMxNMultiWidget::RenderMode::ThreeD == m_Editor->GetRenderMode(descriptor.id))
        {
          QmitkMxNTest::ThreeDGesture(renderer, [](vtkCamera* camera) { camera->Dolly(0.05); });
          QmitkMxNTest::AssertGroupInvariant(*m_Editor);
          QmitkMxNTest::ThreeDGesture(renderer, [](vtkCamera* camera) { camera->Dolly(20.0); });
          QmitkMxNTest::AssertGroupInvariant(*m_Editor);
          continue;
        }
        mitk::Point2D point;
        point.Fill(8.0);
        for (const double factor : { 0.5, 2.0 })
        {
          for (int i = 0; i < 8; ++i)
          {
            QmitkMxNTest::Fire<mitk::DisplayZoomEvent>(*m_Editor, renderer, factor, point);
          }
          QmitkMxNTest::AssertGroupInvariant(*m_Editor);
        }
        mitk::Vector2D move;
        move[0] = 3.0;
        move[1] = -2.0;
        QmitkMxNTest::Fire<mitk::DisplayMoveEvent>(*m_Editor, renderer, move);
        QmitkMxNTest::AssertGroupInvariant(*m_Editor);
      }
    }
  }

  // ----- zoom and pan -----

  void Zoom_TwoDSender_SetsTheZoomGroup_ItsPanReachesOnlyItsPanGroup()
  {
    // Cells 0 and 1 zoom together (1 twice as close); cells 0 and 2 pan together.
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z", 2.0);
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(2, QmitkMxNSyncDimension::Pan, "p");
    const auto otherPosition = this->Position(1);
    const double unzoomedScale = this->Scale(2);
    const auto senderPosition = this->Position(0);
    const double senderScale = this->Scale(0);

    this->ZoomAsALoneWindow(0, 2.0, MakePlanePoint(8.0, 8.0), "");

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The sender zoomed", 0.5 * senderScale, this->Scale(0), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the zoom panned the sender", (senderPosition - this->Position(0)).GetNorm() > 1e-3);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom group shows the sender's zoom, with its factor",
                                         this->Scale(0) / 2.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("A member outside the sender's pan group zooms about its own center",
                           (otherPosition - this->Position(1)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The sender's pan group takes the pan the zoom caused",
                           (this->Position(0) - this->Position(2)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("...without zooming", unzoomedScale, this->Scale(2), 1e-9);
  }

  void Zoom_TwoDSenderPastItsZoomOutLimit_ZoomsTheGroupOut()
  {
    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    const double halfHeight = QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1));

    // A factor below 1 zooms out: the half-height is divided by it.
    for (int i = 0; i < 4; ++i)
    {
      this->Zoom(0, 0.5);
    }

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Each zoom-out steps the group's value out, past the 2D sender's limit; "
                                         "the 3D member shows it",
                                         16.0 * halfHeight, QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1)),
                                         1e-6 * 16.0 * halfHeight);
    CPPUNIT_ASSERT_MESSAGE("The 2D sender shows its limit", this->CameraOf(0).zoomLimited);
    this->AssertAtZoomOutLimit(0);
  }

  void Zoom_ThreeDSender_SetsTheGroupValue_TwoDClampsAndComesBack()
  {
    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z", 2.0);
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    const double before = QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1));

    QmitkMxNTest::ThreeDGesture(this->Renderer(1), [](vtkCamera* camera) { camera->Dolly(0.02); });
    this->Invariant();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the 2D member cannot zoom out that far", this->CameraOf(0).zoomLimited);

    QmitkMxNTest::ThreeDGesture(this->Renderer(1), [](vtkCamera* camera) { camera->Dolly(50.0); });
    this->Invariant();
    const double back = QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: the 3D sender is back", before, back, 1e-6 * before);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 2D member shows the group's zoom with its factor again, no drift",
                                         back / 2.0, this->Scale(0), 1e-6 * back);
  }

  /** A pan-only setter: the limited member passes its position on, not its limit. */
  void SetCameraPosition_OnAZoomLimitedMember_KeepsTheGroupZoom()
  {
    this->ZoomTheGroupBeyondTheTwoDLimit();
    const double requested = this->CameraOf(0).requestedHalfHeight;
    const double threeD = QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1));

    auto position = this->Position(0);
    position[0] += 1.0;
    m_Editor->SetCameraPosition(Id(0), position);
    this->Invariant();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom group keeps its value", requested, this->CameraOf(0).requestedHalfHeight,
                                         1e-6 * requested);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 3D member keeps its zoom", threeD,
                                         QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1)), 1e-6 * threeD);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The pan value is what the cell shows", 0.0, this->CameraOf(0).panMissMm, 1e-6);
    CPPUNIT_ASSERT_THROW(m_Editor->SetCameraPosition(Id(1), position), mitk::Exception);
  }

  void Zoom_LimitedTwoDSender_ZoomOutZoomsTheThreeDMemberOut()
  {
    this->ZoomTheGroupBeyondTheTwoDLimit();
    const double halfHeight = QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1));

    // A factor below 1 zooms out: the half-height is divided by it.
    const double factor = 0.5;
    this->Zoom(0, factor);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom-out steps the group's value out; the 3D member shows it",
                                         halfHeight / factor, QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1)),
                                         1e-6 * halfHeight / factor);
    CPPUNIT_ASSERT_MESSAGE("The 2D sender stays at its limit", this->CameraOf(0).zoomLimited);
  }

  void Zoom_LimitedTwoDSender_ZoomInStepsTheGroupValue()
  {
    this->ZoomTheGroupBeyondTheTwoDLimit();
    const double halfHeight = QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1));
    CPPUNIT_ASSERT_MESSAGE("Fixture: half the group's value is still beyond what the 2D member can show",
                           0.5 * halfHeight > 1.01 * this->CameraOf(0).shownHalfHeight);

    this->Zoom(0, 2.0);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom-in halves the group's value; the 3D member shows it",
                                         0.5 * halfHeight, QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1)),
                                         1e-6 * halfHeight);
    CPPUNIT_ASSERT_MESSAGE("The 2D sender stays at its limit", this->CameraOf(0).zoomLimited);
  }

  void Zoom_AllMembersAtTheirLimit_ZoomOutIsRefused()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->AssertAtZoomOutLimit(0);
    this->AssertAtZoomOutLimit(1);
    const double scale0 = this->Scale(0);
    const double scale1 = this->Scale(1);

    this->Zoom(0, 0.5);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("No member can show the zoom-out: nothing changes", scale0, this->Scale(0),
                                         1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(scale1, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group keeps the value its members show", scale0,
                                         this->CameraOf(0).requestedHalfHeight, 1e-9);

    this->Zoom(0, 2.0);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A zoom-in acts at once: no value hides beyond the limit", 0.5 * scale0,
                                         this->Scale(0), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.5 * scale1, this->Scale(1), 1e-9);
  }

  void Zoom_ValueBeyondEveryMember_ZoomOutLeavesEveryMember()
  {
    // Cell 1 can zoom out four times as far as cell 0 in the group's units. A 3D member zooms
    // the group beyond both, then leaves: no member shows the value any more.
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    m_Editor->SetRenderMode(Id(2), QmitkMxNMultiWidget::RenderMode::ThreeD);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z", 4.0);
    this->Link(2, QmitkMxNSyncDimension::Zoom, "z");
    QmitkMxNTest::ThreeDGesture(this->Renderer(2), [](vtkCamera* camera) { camera->Dolly(0.02); });
    this->Invariant();
    m_Editor->ClearSyncLink(Id(2), QmitkMxNSyncDimension::Zoom);
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 0 cannot show the value", this->CameraOf(0).zoomLimited);
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 1 cannot show the value", this->CameraOf(1).zoomLimited);
    this->AssertAtZoomOutLimit(0);
    this->AssertAtZoomOutLimit(1);
    const double scale0 = this->Scale(0);
    const double scale1 = this->Scale(1);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a step out from cell 0's limit stays within cell 1's",
                           scale0 / 0.8 < 4.0 * scale1);
    const double value = this->CameraOf(0).requestedHalfHeight;

    this->Zoom(0, 0.8);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A zoom-out zooms no member in", scale1, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(scale0, this->Scale(0), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group keeps its value", value, this->CameraOf(0).requestedHalfHeight,
                                         1e-9 * value);
  }

  void Pan_SetsTheGroupValue_MembersKeepTheirOffsets()
  {
    mitk::Vector2D offset;
    offset[0] = 4.0;
    offset[1] = -1.0;
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p", offset);
    // Zoomed in, so the pan is not clamped by the cells' panning range.
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->SetCamera(0, 0.25 * this->Scale(0));
    const auto senderBefore = this->Position(0);
    const auto memberBefore = this->Position(1);

    this->Pan(0, 2.0, 1.0);

    const auto step = MakePlanePoint(2.0, 1.0) - MakePlanePoint(0.0, 0.0);
    CPPUNIT_ASSERT_MESSAGE("The sender pans by the step", ((this->Position(0) - senderBefore) - step).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The member pans with it", ((this->Position(1) - memberBefore) - step).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The member shows the group's position plus its offset",
                           ((this->Position(1) - this->Position(0)) - offset).GetNorm() < 1e-6);
  }

  void Pan_ZoomAtTheLimitOnAPanLimitedSender_KeepsTheGroupPan()
  {
    // A sender at its fit, its zoom-out limit, that cannot show its pan group's value, as the
    // overview of preset 08 (Overview + detail) once the detail has panned.
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    mitk::Vector2D offset;
    offset[0] = 100.0;
    offset[1] = 0.0;
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p", offset);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the offset member cannot pan that far", this->CameraOf(1).panMissMm > 1e-6);
    this->AssertAtZoomOutLimit(1);
    const double miss = this->CameraOf(1).panMissMm;
    const auto position = this->Position(0);

    this->Zoom(1, 0.5);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A zoom that cannot happen moves no pan value", miss,
                                         this->CameraOf(1).panMissMm, 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The other member stays", (position - this->Position(0)).GetNorm() < 1e-6);
  }

  void Pan_InwardOnAPanLimitedSender_MovesTheGroupValueByTheStep()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    // Zoomed in, so the group's value and its step lie inside cell 0's panning range, while
    // cell 1's offset puts its own beyond its range.
    this->SetCamera(0, 0.25 * this->Scale(0));
    this->SetCamera(1, 0.25 * this->Scale(1));
    mitk::Vector2D offset;
    offset[0] = 100.0;
    offset[1] = 0.0;
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p", offset);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the offset member cannot pan that far", this->CameraOf(1).panMissMm > 1e-6);
    const double miss = this->CameraOf(1).panMissMm;
    CPPUNIT_ASSERT_MESSAGE("Fixture: the step does not reach the member's range", miss > 3.0);

    // Towards the range: the offset lies along +x.
    this->Pan(1, -2.0, 0.0);

    CPPUNIT_ASSERT_MESSAGE("The sender is still limited", this->CameraOf(1).panMissMm > 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group's value moved by the step", miss - 2.0,
                                         this->CameraOf(1).panMissMm, 1e-6);
  }

  void Zoom_SenderBesideAMemberThatShowsMore_PansAsALoneWindow()
  {
    // Zooming about a point near a corner takes the sender to the edges of its panning range,
    // which shrinks to a single position at its zoom-out limit and grows again on the way in.
    this->PanBesideAMemberThatShowsAnyPosition();
    mitk::Point2D point;
    point.Fill(3.0);
    for (int i = 0; i < 10; ++i)
    {
      this->ZoomAsALoneWindow(1, 1.25, point, " (in, step " + std::to_string(i) + ")");
    }
    for (int i = 0; i < 14; ++i)
    {
      this->ZoomAsALoneWindow(1, 0.8, point, " (out, step " + std::to_string(i) + ")");
    }
    this->AssertAtZoomOutLimit(1);
    for (int i = 0; i < 10; ++i)
    {
      this->ZoomAsALoneWindow(1, 1.25, point, " (in again, step " + std::to_string(i) + ")");
    }
  }

  void Pan_PastTheSendersEdge_ComesBackAtOnce()
  {
    this->PanBesideAMemberThatShowsAnyPosition();
    // Zoomed in, so the sender can pan, within its range.
    this->SetCamera(1, 0.25 * this->Scale(1));

    this->Pan(1, 500.0, 0.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group's position stops where the sender stops", 0.0,
                                         this->CameraOf(1).panMissMm, 1e-6);
    const auto atEdge = this->Position(1);

    this->Pan(1, -2.0, 0.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Back from its edge, the sender moves with the first step", atEdge[0] - 2.0,
                                         this->Position(1)[0], 1e-6);
  }

  void CameraJoin_TakesTheGroupValue_LeaveKeepsTheCamera()
  {
    this->SetCamera(0, 3.0);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->SetCamera(1, 2.0);

    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The joiner takes the group's zoom", 3.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group keeps it", 3.0, this->Scale(0), 1e-9);

    m_Editor->ClearSyncLink(Id(1), QmitkMxNSyncDimension::Zoom);
    this->Invariant();
    this->Zoom(0, 2.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: the group zoomed", 1.5, this->Scale(0), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cell that left keeps its zoom", 3.0, this->Scale(1), 1e-9);
  }

  void CameraLeave_AsThreeD_KeepsTheGroupsPanNotAnEarlierOne()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    // Cell 1's own pan before it joins the group.
    this->SetCamera(1, 0.25 * this->Scale(1), MakePlanePoint(5.0, 6.0));
    this->SetCamera(0, 0.25 * this->Scale(0), MakePlanePoint(20.0, 25.0));
    const double zoomed = this->Scale(1);
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p");
    CPPUNIT_ASSERT_MESSAGE("Fixture: cell 1 shows the group's pan",
                           (MakePlanePoint(20.0, 25.0) - this->Position(1)).GetNorm() < 1e-6);

    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->ClearSyncLink(Id(1), QmitkMxNSyncDimension::Pan);
    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::TwoD);
    this->Invariant();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: cell 1 keeps its zoom", zoomed, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("Back in 2D, the cell shows the pan it had when it left, not an earlier one",
                           (MakePlanePoint(20.0, 25.0) - this->Position(1)).GetNorm() < 1e-6);
  }

  void SetCamera_SetsTheZoomAndPanGroups()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z", 2.0);
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p");
    CPPUNIT_ASSERT_MESSAGE("Fixture: the pan group is elsewhere",
                           (this->Position(1) - MakePlanePoint(7.0, 9.0)).GetNorm() > 1.0);

    this->SetCamera(0, 2.0, MakePlanePoint(7.0, 9.0));

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom group follows", 1.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("The pan group takes the position",
                           (this->Position(0) - MakePlanePoint(7.0, 9.0)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The pan group follows", (this->Position(1) - MakePlanePoint(7.0, 9.0)).GetNorm() < 1e-6);
  }

  void Fit_SetsZoomAndPanFromAFittedTwoDMember()
  {
    this->ShowTwoD(0);
    this->ShowTwoD(1);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p");
    this->SetCamera(0, 1.5, MakePlanePoint(7.0, 9.0));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: the group zoomed in", 1.5, this->Scale(1), 1e-9);

    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(Id(0)));
    m_Editor->InitializeViews(m_Image->GetTimeGeometry(), true);
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("The fit set the group's zoom", std::abs(this->Scale(0) - 1.5) > 1e-3);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The other member shows it", this->Scale(0), this->Scale(1), 1e-9);
    for (const std::size_t index : { 0, 1 })
    {
      CPPUNIT_ASSERT_MESSAGE("The fit set the group's pan, shown by window " + std::to_string(index),
                             (this->Position(index) - this->FittedCenter(index)).GetNorm() < 1e-6);
    }
  }

  void ReinitWithoutFit_KeepsZoomAndPan()
  {
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p");
    this->SetCamera(0, 3.0, MakePlanePoint(6.0, 5.0));
    const auto position = this->Position(0);
    auto moved = m_Image->Clone();
    moved->GetGeometry()->SetOrigin(MakePoint(-18.0, 37.0, 103.0));

    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(Id(0)));
    m_Editor->InitializeViews(moved->GetTimeGeometry(), false);
    this->Invariant();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom is kept", 3.0, this->Scale(0), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("...in the group", 3.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("The pan keeps its plane position", (position - this->Position(0)).GetNorm() < 1e-6);
  }

  void RenderModeRoundTrip_KeepsTheZoomGroup()
  {
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->SetCamera(0, 3.0);

    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    this->Invariant();
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 3D member shows the group's zoom", 3.0,
                                         QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1)), 1e-6);
    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::TwoD);
    this->Invariant();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Back in 2D as well", 3.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The other member is untouched", 3.0, this->Scale(0), 1e-9);
  }

  void Gestures_AThrowingPositionObserver_DoesNotReachTheBroadcast()
  {
    // A reader outside the editor that throws on the global position's notification.
    unsigned int throws = 0;
    auto command = itk::FunctionCommand::New();
    command->SetCallback([&throws](const itk::EventObject&)
    {
      ++throws;
      mitkThrow() << "A reader of the global position failed.";
    });
    auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
    // The global position outlives the test: remove the observer even when an assert fails.
    struct ObserverRemoval
    {
      mitk::GlobalPosition* position;
      unsigned long tag;
      ~ObserverRemoval() { position->RemoveObserver(tag); }
    };
    const ObserverRemoval removal{ globalPosition, globalPosition->AddObserver(itk::ModifiedEvent(), command) };

    CPPUNIT_ASSERT_NO_THROW_MESSAGE("A click on a global cell",
      QmitkMxNTest::Fire<mitk::DisplaySetCrosshairEvent>(*m_Editor, this->Renderer(0), m_Inside));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The click reached the throwing reader", 1u, throws);
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("A scroll on a global cell",
      QmitkMxNTest::Fire<mitk::DisplayScrollEvent>(*m_Editor, this->Renderer(0), 1, false));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The scroll reached it too", 2u, throws);
  }

  void Gestures_ThroughTheDispatcher_ReachTheEditor()
  {
    this->Direction(0, mitk::AnatomicalPlane::Axial);
    this->ShowTwoD(0);
    auto* renderer = this->Renderer(0);
    // On the shown plane: a display point maps back to a world point on it.
    const auto clicked = renderer->GetCurrentWorldPlaneGeometry()->ProjectPointOntoPlane(m_Inside);
    mitk::Point2D display;
    renderer->WorldToDisplay(clicked, display);

    m_Notifications = 0;
    QmitkDispatcherTest::Click(renderer, display);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A left click writes the global position once", 1u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE("The click sets the cursor: " + ToString(clicked) + " vs " + ToString(this->Cursor(0)),
                           mitk::Equal(clicked, this->Cursor(0), 1e-3, false));
    CPPUNIT_ASSERT_MESSAGE("and the cut point: " + ToString(clicked) + " vs " + ToString(this->CutPoint(0)),
                           mitk::Equal(clicked, this->CutPoint(0), 1e-3, false));

    const auto cutPoint = this->CutPoint(0);
    QmitkDispatcherTest::Wheel(renderer, display, 120);
    CPPUNIT_ASSERT_MESSAGE("A wheel step moves the cell's cut point", cutPoint != this->CutPoint(0));

    const double scale = this->Scale(0);
    QmitkDispatcherTest::Drag(renderer, mitk::InteractionEvent::RightMouseButton, display, QmitkDispatcherTest::Up());
    CPPUNIT_ASSERT_MESSAGE("A right drag upwards zooms in", this->Scale(0) < scale);

    const auto position = this->Position(0);
    QmitkDispatcherTest::Drag(renderer, mitk::InteractionEvent::MiddleMouseButton, display, QmitkDispatcherTest::Right());
    CPPUNIT_ASSERT_MESSAGE("A middle drag pans", (position - this->Position(0)).GetNorm() > 1e-6);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNGroupState)
