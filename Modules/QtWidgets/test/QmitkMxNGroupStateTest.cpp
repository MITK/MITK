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
#include <QmitkMxNPresets.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>
#include <QmitkStdMultiWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkDisplayActionEvents.h>
#include <mitkGlobalPosition.h>
#include <mitkImageGenerator.h>
#include <mitkInteractionEvent.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStepper.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkCommand.h>

#include <vtkCamera.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>

#include <cmath>
#include <memory>
#include <optional>
#include <sstream>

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
  MITK_TEST(Click_MovesOnlyTheClickedCellsSliceGroup_OffsetsKept);
  MITK_TEST(Lightbox_ScrollInAnyTile_DragsTheCursor);
  MITK_TEST(Lightbox_OffSliceCursor_Stays);
  MITK_TEST(StackEnd_GroupMovesWhileAnyMemberCanFollow);
  MITK_TEST(Pacs_WrapsOnceAtTheEndsOfTheUnion);
  MITK_TEST(SingleSliceSender_StepsTheGlobalTime);
  MITK_TEST(ExternalStepperChange_MovesTheGroup_DragsTheCursor);
  MITK_TEST(Echoes_MoveNoCutPoint);
  MITK_TEST(GeometryChange_MovesNoCutPoint);
  MITK_TEST(GlobalFit_KeepsCursors_CentresGroups_NotifiesOnce);
  MITK_TEST(SingleWindowFit_ChangesOnlyThatWindowsGroups);
  MITK_TEST(OrientationFlip_KeepsTheGroupAndItsOtherMembers);
  MITK_TEST(RenderModeRoundTrip_KeepsTheGroupAndItsOtherMembers);
  MITK_TEST(ReinitWithoutFit_KeepsCutPointsAndCursors);
  MITK_TEST(NamedGroupOutsideTheNewGeometry_MovesOutsideCoordinatesToTheMiddle);
  MITK_TEST(NamedGroupOutsideTheNewGeometry_FitsTheGroupsCameras);
  MITK_TEST(SingleWindowReinit_ThatCannotShowTheCutPoint_Parks);
  MITK_TEST(Drift_ScrollPastTheStackEndAndBack_KeepsTheOffsets);
  MITK_TEST(Drift_PacsWrap_KeepsTheOffsets);
  MITK_TEST(Drift_ClickInAnOffsetWindow_MovesTheGroupOnce);
  MITK_TEST(Drift_SetSelectedPosition_FollowsGroupsAndOffsets);
  MITK_TEST(Presets_GestureSet_KeepEveryGroupShown);
  MITK_TEST(Zoom_TwoDSender_SetsTheZoomGroup_ItsPanReachesOnlyItsPanGroup);
  MITK_TEST(Zoom_TwoDSenderAtItsZoomOutLimit_SetsTheGroupValue);
  MITK_TEST(Zoom_ThreeDSender_SetsTheGroupValue_TwoDClampsAndComesBack);
  MITK_TEST(Pan_SetsTheGroupValue_MembersKeepTheirOffsets);
  MITK_TEST(CameraJoin_TakesTheGroupValue_LeaveKeepsTheCamera);
  MITK_TEST(SetCamera_SetsTheZoomAndPanGroups);
  MITK_TEST(Fit_SetsZoomAndPanFromAFittedTwoDMember);
  MITK_TEST(ReinitWithoutFit_KeepsZoomAndPan);
  MITK_TEST(RenderModeRoundTrip_KeepsTheZoomGroup);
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

  QmitkMxNSliceProjection Projection(std::size_t index) const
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
      // As a rotation does: steppers move inside a view geometry change.
      mitk::ViewGeometryChangeScope scope;
      scope.AddWindow(this->Window(0), false);
      this->Stepper(0)->SetPos(shown + 4);
    }

    AssertSamePoint("A geometry change moves no cut point", cutPoint, this->CutPoint(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The changed window shows the cut point again", shown, this->Stepper(0)->GetPos());
    this->Invariant();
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
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Window " + std::to_string(index) + " is centred",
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

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The fitted window's group is centred", this->Stepper(1)->GetSteps() / 2,
                                 this->Stepper(1)->GetPos());
    AssertSamePoint("Another group stays", other, this->CutPoint(2));
    CPPUNIT_ASSERT_EQUAL(2u, this->Shown(2));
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

    this->Zoom(0, 2.0);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom group shows the sender's zoom, with its factor",
                                         this->Scale(0) / 2.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("A member outside the sender's pan group zooms about its own centre",
                           (otherPosition - this->Position(1)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The sender's pan group takes the pan the zoom caused",
                           (this->Position(0) - this->Position(2)).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("...without zooming", unzoomedScale, this->Scale(2), 1e-9);
  }

  void Zoom_TwoDSenderAtItsZoomOutLimit_SetsTheGroupValue()
  {
    m_Editor->SetRenderMode(Id(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");

    for (int i = 0; i < 12; ++i)
    {
      this->Zoom(0, 0.5);
    }

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 3D member stops where the 2D sender stops",
                                         this->Scale(0),
                                         QmitkMxN3DCamera::VisibleHalfHeight(this->Camera(1)), 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The sender shows the group's value", !this->CameraOf(0).zoomLimited);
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

    this->Pan(0, 2.0, 1.0);

    CPPUNIT_ASSERT_MESSAGE("The member shows the group's position plus its offset",
                           ((this->Position(1) - this->Position(0)) - offset).GetNorm() < 1e-6);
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
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cell that left keeps its zoom", 3.0, this->Scale(1), 1e-9);
  }

  void SetCamera_SetsTheZoomAndPanGroups()
  {
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z", 2.0);
    this->Link(0, QmitkMxNSyncDimension::Pan, "p");
    this->Link(1, QmitkMxNSyncDimension::Pan, "p");

    this->SetCamera(0, 2.0, MakePlanePoint(7.0, 9.0));

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom group follows", 1.0, this->Scale(1), 1e-9);
    CPPUNIT_ASSERT_MESSAGE("The pan group follows", (this->Position(0) - this->Position(1)).GetNorm() < 1e-6);
  }

  void Fit_SetsZoomAndPanFromAFittedTwoDMember()
  {
    this->Link(0, QmitkMxNSyncDimension::Zoom, "z");
    this->Link(1, QmitkMxNSyncDimension::Zoom, "z");
    this->SetCamera(0, 1.5);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: the group zoomed in", 1.5, this->Scale(1), 1e-9);

    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(Id(0)));
    m_Editor->InitializeViews(m_Image->GetTimeGeometry(), true);
    this->Invariant();

    CPPUNIT_ASSERT_MESSAGE("The fit set the group's zoom", std::abs(this->Scale(0) - 1.5) > 1e-3);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The other member shows it", this->Scale(0), this->Scale(1), 1e-9);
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
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNGroupState)
