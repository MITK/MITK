/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkDispatcherTestSupport.h"
#include "QmitkRotationTestSupport.h"
#include "QmitkTestQApplication.h"

#include <QmitkRenderWindow.h>
#include <QmitkStdMultiWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkDisplayActionEventBroadcast.h>
#include <mitkDisplayActionEvents.h>
#include <mitkGlobalPosition.h>
#include <mitkImageGenerator.h>
#include <mitkInteractionEvent.h>
#include <mitkMouseMoveEvent.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStepper.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkCommand.h>

#include <vtkCamera.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>

#include <array>
#include <memory>
#include <sstream>
#include <string>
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
 * The StdMultiWidget as one member of the application's global position: it
 * follows the global cut point, writes it on a click, a scroll or any other
 * slice change of its windows, keeps it on re-initializations without fit,
 * takes the fitted center on a fit, and moves it to where its planes cross
 * when a rotation turns a window off it.
 */
class QmitkStdMultiWidgetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkStdMultiWidgetTestSuite);
  MITK_TEST(Click_SetsTheGlobalPositionOnce_PlanesFollow);
  MITK_TEST(GlobalPositionChange_PlanesFollow);
  MITK_TEST(Scroll_MovesTheCutPointAlongThatWindowsNormal);
  MITK_TEST(Scroll_CursorInTheScrolledSlice_IsDragged);
  MITK_TEST(Scroll_CursorOffTheScrolledSlice_Stays);
  MITK_TEST(ExternalStepperChange_MovesTheCutPoint);
  MITK_TEST(GlobalFit_NotifiesOnce_KeepsTheCursor);
  MITK_TEST(GlobalReinitWithoutFit_KeepsAndShowsTheCutPoint);
  MITK_TEST(InitializeViewsWithoutFit_KeepsAndShowsTheCutPoint);
  MITK_TEST(Rotation_TurnedLineKeepsTheRotationCentre);
  MITK_TEST(CoupledRotation_TurnedLinesKeepTheRotationCentre);
  MITK_TEST(Rotation_CutPointPastTheAxialStack_CursorStaysInTheEdgeSlice);
  MITK_TEST(SelectedPosition_EveryScopeIsTheGlobalPosition);
  MITK_TEST(SelectedPosition_InvalidArgumentsThrow);
  MITK_TEST(NewWidget_ShowsTheGlobalPosition_MovesNothing);
  MITK_TEST(Click_ThroughTheDispatcher_SetsTheGlobalPosition);
  MITK_TEST(Scroll_ThroughTheDispatcher_MovesTheCutPoint);
  MITK_TEST(ZoomAndPan_ThroughTheDispatcher_MoveTheCamera);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::Image::Pointer m_Image;
  mitk::DataNode::Pointer m_ImageNode;
  std::unique_ptr<QmitkStdMultiWidget> m_Widget;
  unsigned int m_Notifications = 0;
  unsigned long m_ObserverTag = 0;

public:
  void setUp() override
  {
    EnsureQApplication();

    auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
    const auto origin = MakePoint(0.0, 0.0, 0.0);
    globalPosition->Set(origin, origin);

    m_DataStorage = mitk::StandaloneDataStorage::New();
    // Odd and even slice counts, spacing != 1.
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(15, 16, 9, 1.0f, 2.0f, 3.0f);
    m_ImageNode = mitk::DataNode::New();
    m_ImageNode->SetName("image");
    m_ImageNode->SetData(m_Image);
    m_DataStorage->Add(m_ImageNode);

    m_Widget = std::make_unique<QmitkStdMultiWidget>();
    m_Widget->SetDataStorage(m_DataStorage);
    m_Widget->InitializeMultiWidget();

    for (unsigned int i = 0; i < 4; ++i)
    {
      auto* window = m_Widget->GetRenderWindow(i);
      window->GetVtkRenderWindow()->SetSize(200, 200);
      window->GetRenderer()->Resize(200, 200);
    }

    mitk::RenderingManager::GetInstance()->InitializeViews(
      m_Image->GetTimeGeometry(), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    m_Notifications = 0;
    auto command = itk::SimpleMemberCommand<QmitkStdMultiWidgetTestSuite>::New();
    command->SetCallbackFunction(this, &QmitkStdMultiWidgetTestSuite::OnGlobalPositionModified);
    m_ObserverTag = globalPosition->AddObserver(itk::ModifiedEvent(), command);
  }

  void tearDown() override
  {
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->RemoveObserver(m_ObserverTag);
    m_Widget.reset();
    m_ImageNode = nullptr;
    m_Image = nullptr;
    m_DataStorage = nullptr;
  }

  void OnGlobalPositionModified()
  {
    ++m_Notifications;
  }

  static mitk::GlobalPosition* GlobalPosition()
  {
    return mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  }

  mitk::SliceNavigationController* Controller(unsigned int index) const
  {
    return m_Widget->GetRenderWindow(index)->GetSliceNavigationController();
  }

  /** Every 2D window shows the slice through 'point'. */
  void AssertPlanesShow(const mitk::Point3D& point)
  {
    for (unsigned int i = 0; i < 3; ++i)
    {
      auto* controller = this->Controller(i);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("window " + std::to_string(i) + " at " + ToString(point),
                                   mitk::SliceNavigationHelper::SelectSliceByPoint(controller->GetCreatedWorldGeometry(), point),
                                   controller->GetStepper()->GetPos());
    }
  }

  void Click(unsigned int windowIndex, const mitk::Point3D& point)
  {
    auto interactionEvent = mitk::InteractionEvent::New(m_Widget->GetRenderWindow(windowIndex)->GetRenderer());
    m_Widget->GetInteractionEventHandler()->InvokeEvent(mitk::DisplaySetCrosshairEvent(interactionEvent, point));
  }

  /** A point inside the image, off the center on every axis. */
  mitk::Point3D InsidePoint() const
  {
    mitk::Point3D point;
    m_Image->GetGeometry()->IndexToWorld(MakePoint(3.0, 11.0, 6.0), point);
    return point;
  }

  void Click_SetsTheGlobalPositionOnce_PlanesFollow()
  {
    const auto point = this->InsidePoint();

    this->Click(0, point);

    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
    CPPUNIT_ASSERT(point == GlobalPosition()->GetCutPoint());
    CPPUNIT_ASSERT(point == GlobalPosition()->GetCursor());
    this->AssertPlanesShow(point);
  }

  void GlobalPositionChange_PlanesFollow()
  {
    const auto cutPoint = this->InsidePoint();
    const auto cursor = MakePoint(-100.0, -100.0, -100.0);

    GlobalPosition()->Set(cutPoint, cursor);

    this->AssertPlanesShow(cutPoint);
  }

  void Scroll_MovesTheCutPointAlongThatWindowsNormal()
  {
    const auto start = this->InsidePoint();
    this->Click(0, start);
    const auto sagittalBefore = this->Controller(1)->GetStepper()->GetPos();
    const auto coronalBefore = this->Controller(2)->GetStepper()->GetPos();
    m_Notifications = 0;

    auto interactionEvent = mitk::InteractionEvent::New(m_Widget->GetRenderWindow(0)->GetRenderer());
    m_Widget->GetInteractionEventHandler()->InvokeEvent(mitk::DisplayScrollEvent(interactionEvent, 1, false));

    const auto cutPoint = GlobalPosition()->GetCutPoint();
    auto* axial = this->Controller(0)->GetCurrentPlaneGeometry();
    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE(ToString(cutPoint), axial->DistanceFromPlane(cutPoint) < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, start.EuclideanDistanceTo(cutPoint), 0.5);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(start[0], cutPoint[0], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(start[1], cutPoint[1], 1e-9);
    CPPUNIT_ASSERT_EQUAL(sagittalBefore, this->Controller(1)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_EQUAL(coronalBefore, this->Controller(2)->GetStepper()->GetPos());
  }

  void Scroll_CursorInTheScrolledSlice_IsDragged()
  {
    const auto start = this->InsidePoint();
    this->Click(0, start);
    const auto oldCutPoint = GlobalPosition()->GetCutPoint();

    this->Controller(0)->GetStepper()->Next();

    const auto newCutPoint = GlobalPosition()->GetCutPoint();
    CPPUNIT_ASSERT(oldCutPoint != newCutPoint);
    CPPUNIT_ASSERT(mitk::Equal(start + (newCutPoint - oldCutPoint), GlobalPosition()->GetCursor(), 1e-9, false));
  }

  void Scroll_CursorOffTheScrolledSlice_Stays()
  {
    const auto cutPoint = this->InsidePoint();
    // Two slices off along every axis, so off all three shown slices. A cursor in any of them
    // would be dragged: it stays on the planes it lay on.
    auto cursor = cutPoint;
    cursor[0] += 2.0;
    cursor[1] += 4.0;
    cursor[2] += 6.0;
    GlobalPosition()->Set(cutPoint, cursor);

    this->Controller(0)->GetStepper()->Next();

    CPPUNIT_ASSERT(cutPoint != GlobalPosition()->GetCutPoint());
    CPPUNIT_ASSERT(cursor == GlobalPosition()->GetCursor());
  }

  void ExternalStepperChange_MovesTheCutPoint()
  {
    const auto start = this->InsidePoint();
    this->Click(0, start);
    m_Notifications = 0;

    auto* sagittal = this->Controller(1);
    sagittal->GetStepper()->SetPos(2);

    const auto cutPoint = GlobalPosition()->GetCutPoint();
    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
    CPPUNIT_ASSERT(sagittal->GetCurrentPlaneGeometry()->DistanceFromPlane(cutPoint) < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(start[1], cutPoint[1], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(start[2], cutPoint[2], 1e-9);
    this->AssertPlanesShow(cutPoint);
  }

  void GlobalFit_NotifiesOnce_KeepsTheCursor()
  {
    const auto cursor = MakePoint(1.25, -3.5, 7.125);
    GlobalPosition()->Set(this->InsidePoint(), cursor);
    m_Notifications = 0;

    mitk::RenderingManager::GetInstance()->InitializeViews(
      m_Image->GetTimeGeometry(), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
    CPPUNIT_ASSERT(cursor == GlobalPosition()->GetCursor());
    this->AssertPlanesShow(GlobalPosition()->GetCutPoint());
    for (unsigned int i = 0; i < 3; ++i)
    {
      const auto* stepper = this->Controller(i)->GetStepper();
      CPPUNIT_ASSERT_EQUAL(stepper->GetSteps() / 2, stepper->GetPos());
    }
  }

  void GlobalReinitWithoutFit_KeepsAndShowsTheCutPoint()
  {
    const auto cutPoint = this->InsidePoint();
    GlobalPosition()->Set(cutPoint, cutPoint);
    m_Notifications = 0;

    mitk::RenderingManager::GetInstance()->InitializeViews(
      m_Image->GetTimeGeometry(), mitk::RenderingManager::REQUEST_UPDATE_ALL, false);

    CPPUNIT_ASSERT_EQUAL(0u, m_Notifications);
    CPPUNIT_ASSERT(cutPoint == GlobalPosition()->GetCutPoint());
    this->AssertPlanesShow(cutPoint);
  }

  void InitializeViewsWithoutFit_KeepsAndShowsTheCutPoint()
  {
    const auto cutPoint = this->InsidePoint();
    const auto cursor = MakePoint(-1.0, -2.0, -3.0);
    GlobalPosition()->Set(cutPoint, cursor);
    m_Notifications = 0;

    m_Widget->InitializeViews(m_Image->GetTimeGeometry(), false);

    CPPUNIT_ASSERT_EQUAL(0u, m_Notifications);
    CPPUNIT_ASSERT(cutPoint == GlobalPosition()->GetCutPoint());
    CPPUNIT_ASSERT(cursor == GlobalPosition()->GetCursor());
    this->AssertPlanesShow(cutPoint);
  }

  void Rotation_TurnedLineKeepsTheRotationCentre()
  {
    this->AssertRotationKeepsTheCentre(false);
  }

  void CoupledRotation_TurnedLinesKeepTheRotationCentre()
  {
    this->AssertRotationKeepsTheCentre(true);
  }

  /**
   * Drags the sagittal line in the axial window in four steps to about 50 degrees, after a click off the slice
   * centres. The line turns around the crossing the windows draw, every turned window keeps the slice through
   * it, and no other window moves: the cut point moves to the crossing once, the cursor with it.
   */
  void AssertRotationKeepsTheCentre(bool coupled)
  {
    // The windows cross at the centre of this voxel. The click lies 0.45, 0.45 and 0.4 voxels off it, so in
    // the turned stack the slice nearest to the click is a neighbour of the one through the centre.
    const auto centre = this->InsidePoint();
    auto click = centre;
    click[0] += 0.45;
    click[1] += 0.9;
    click[2] += 1.2;
    this->Click(0, click);
    for (unsigned int i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: window " + std::to_string(i) + " shows the slice through the centre",
                             QmitkRotationTest::DistanceFromShownPlane(this->Controller(i), centre) < 1e-6);
    }
    const auto axialSlice = this->Controller(0)->GetStepper()->GetPos();
    const auto coronalSlice = this->Controller(2)->GetStepper()->GetPos();
    const auto sagittalNormal = this->Controller(1)->GetCurrentPlaneGeometry()->GetNormal();
    m_Notifications = 0;

    // On the sagittal line, far from the coronal one (Core's threshold is 12 slice thicknesses).
    auto grab = centre;
    grab[1] += 50.0;
    std::vector<mitk::Point3D> drags;
    for (int step = 1; step <= 4; ++step)
    {
      auto drag = grab;
      drag[0] -= 15.0 * step;
      drags.push_back(drag);
    }

    auto* axialRenderer = m_Widget->GetRenderWindow(0)->GetRenderer();
    axialRenderer->PrepareRender();
    auto broadcast = QmitkRotationTest::MakeRotatingBroadcast(coupled);
    QmitkRotationTest::DragRotation(broadcast, axialRenderer, grab, drags,
                                    [&](const std::string& where)
    {
      CPPUNIT_ASSERT_MESSAGE("Fixture: the sagittal line turned" + where,
                             !mitk::Equal(sagittalNormal, this->Controller(1)->GetCurrentPlaneGeometry()->GetNormal(),
                                          1e-3, false));
      CPPUNIT_ASSERT_MESSAGE("The turned sagittal window keeps the slice through the rotation centre" + where,
                             QmitkRotationTest::DistanceFromShownPlane(this->Controller(1), centre) < 1e-6);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The axial window keeps its slice" + where, axialSlice,
                                   this->Controller(0)->GetStepper()->GetPos());
      if (coupled)
      {
        CPPUNIT_ASSERT_MESSAGE("The turned coronal window keeps the slice through the rotation centre" + where,
                               QmitkRotationTest::DistanceFromShownPlane(this->Controller(2), centre) < 1e-6);
      }
      else
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE("The coronal window keeps its slice" + where, coronalSlice,
                                     this->Controller(2)->GetStepper()->GetPos());
      }
      this->AssertPlanesShow(GlobalPosition()->GetCutPoint());
    });

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The cut point moved once", 1u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE("The cut point moved to the rotation centre: " + ToString(GlobalPosition()->GetCutPoint()),
                           mitk::Equal(centre, GlobalPosition()->GetCutPoint(), 1e-6, false));
    CPPUNIT_ASSERT_MESSAGE("The cursor moved with it: " + ToString(GlobalPosition()->GetCursor()),
                           mitk::Equal(GlobalPosition()->GetCutPoint(), GlobalPosition()->GetCursor(), 1e-6, false));
  }

  /**
   * The cut point lies far past the axial stack, so the axial window shows its edge slice, and the cursor lies in
   * that slice, apart from the cut point. Turning the sagittal line there moves the cut point to where the planes
   * cross; the cursor, which never showed as the cut point, stays in the edge slice.
   */
  void Rotation_CutPointPastTheAxialStack_CursorStaysInTheEdgeSlice()
  {
    auto cutPoint = this->InsidePoint();
    cutPoint[0] += 0.45;
    cutPoint[1] += 0.9;
    cutPoint[2] = 300.0;
    auto cursor = cutPoint;
    cursor[2] = 24.0;
    GlobalPosition()->Set(cutPoint, cursor);
    const auto* axialPlane = this->Controller(0)->GetCurrentPlaneGeometry();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the axial window shows its edge slice, with the cursor in it",
                           mitk::SliceNavigationHelper::IsInSlice(axialPlane, cursor)
                             && !mitk::SliceNavigationHelper::IsInSlice(axialPlane, cutPoint));

    // On the sagittal line in the edge slice, far from the coronal one.
    auto grab = this->InsidePoint();
    grab[1] += 50.0;
    grab[2] = 24.0;
    std::vector<mitk::Point3D> drags;
    for (int step = 1; step <= 4; ++step)
    {
      auto drag = grab;
      drag[0] -= 15.0 * step;
      drags.push_back(drag);
    }

    auto* axialRenderer = m_Widget->GetRenderWindow(0)->GetRenderer();
    axialRenderer->PrepareRender();
    auto broadcast = QmitkRotationTest::MakeRotatingBroadcast(false);
    QmitkRotationTest::DragRotation(broadcast, axialRenderer, grab, drags, [&](const std::string& where)
    {
      const auto now = GlobalPosition()->GetCursor();
      CPPUNIT_ASSERT_MESSAGE("The cursor stays inside the data" + where + ": " + ToString(now),
                             m_Image->GetGeometry()->IsInside(now));
      CPPUNIT_ASSERT_MESSAGE("The cursor stays in the axial edge slice" + where,
                             mitk::SliceNavigationHelper::IsInSlice(this->Controller(0)->GetCurrentPlaneGeometry(), now));
    });
    CPPUNIT_ASSERT_MESSAGE("Fixture: the turn moved the cut point", cutPoint != GlobalPosition()->GetCutPoint());
  }

  void SelectedPosition_EveryScopeIsTheGlobalPosition()
  {
    const auto cutPoint = this->InsidePoint();
    const auto cursor = MakePoint(1.0, 2.0, 3.0);
    GlobalPosition()->Set(cutPoint, cursor);

    CPPUNIT_ASSERT(cursor == m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::ActiveWindow));
    CPPUNIT_ASSERT(cursor == m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Global));
    CPPUNIT_ASSERT(cursor == m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, "sagittal"));

    for (const auto scope : { mitk::SelectedPositionScope::ActiveWindow,
                              mitk::SelectedPositionScope::Global,
                              mitk::SelectedPositionScope::AllWindows,
                              mitk::SelectedPositionScope::Window })
    {
      auto point = this->InsidePoint();
      point[0] += static_cast<double>(scope);
      m_Widget->SetSelectedPosition(point, scope, mitk::SelectedPositionScope::Window == scope ? "coronal" : "");

      CPPUNIT_ASSERT(point == GlobalPosition()->GetCutPoint());
      CPPUNIT_ASSERT(point == GlobalPosition()->GetCursor());
      this->AssertPlanesShow(point);
    }
  }

  /** Prepares the window for display transforms and returns where 'world' is shown in it. */
  mitk::Point2D DisplayPointOf(unsigned int index, const mitk::Point3D& world)
  {
    auto* renderer = m_Widget->GetRenderWindow(index)->GetRenderer();
    renderer->PrepareRender();
    mitk::Point2D display;
    renderer->WorldToDisplay(world, display);
    return display;
  }

  void Click_ThroughTheDispatcher_SetsTheGlobalPosition()
  {
    auto* renderer = m_Widget->GetRenderWindow(0)->GetRenderer();
    // On the shown plane: a display point maps back to a world point on it.
    const auto point = renderer->GetCurrentWorldPlaneGeometry()->ProjectPointOntoPlane(this->InsidePoint());
    const auto display = this->DisplayPointOf(0, point);
    m_Notifications = 0;

    QmitkDispatcherTest::Click(renderer, display);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A left click through the interaction chain writes the global position once", 1u,
                                 m_Notifications);
    CPPUNIT_ASSERT_MESSAGE(ToString(point) + " vs " + ToString(GlobalPosition()->GetCursor()),
                           mitk::Equal(point, GlobalPosition()->GetCursor(), 1e-3, false));
    CPPUNIT_ASSERT_MESSAGE(ToString(point) + " vs " + ToString(GlobalPosition()->GetCutPoint()),
                           mitk::Equal(point, GlobalPosition()->GetCutPoint(), 1e-3, false));
  }

  void Scroll_ThroughTheDispatcher_MovesTheCutPoint()
  {
    auto* renderer = m_Widget->GetRenderWindow(0)->GetRenderer();
    const auto display = this->DisplayPointOf(0, this->InsidePoint());
    const auto before = GlobalPosition()->GetCutPoint();

    QmitkDispatcherTest::Wheel(renderer, display, 120);

    CPPUNIT_ASSERT_MESSAGE("A wheel step through the interaction chain moves the cut point",
                           before != GlobalPosition()->GetCutPoint());
  }

  void ZoomAndPan_ThroughTheDispatcher_MoveTheCamera()
  {
    auto* renderer = m_Widget->GetRenderWindow(0)->GetRenderer();
    const auto display = this->DisplayPointOf(0, this->InsidePoint());
    auto* camera = renderer->GetVtkRenderer()->GetActiveCamera();

    const double scaleBefore = camera->GetParallelScale();
    QmitkDispatcherTest::Drag(renderer, mitk::InteractionEvent::RightMouseButton, display, QmitkDispatcherTest::Up());
    CPPUNIT_ASSERT_MESSAGE("A right drag upwards through the interaction chain zooms in",
                           camera->GetParallelScale() < scaleBefore);

    const mitk::Point3D positionBefore(camera->GetPosition());
    QmitkDispatcherTest::Drag(renderer, mitk::InteractionEvent::MiddleMouseButton, display, QmitkDispatcherTest::Right());
    CPPUNIT_ASSERT_MESSAGE("A middle drag through the interaction chain pans",
                           (positionBefore - mitk::Point3D(camera->GetPosition())).GetNorm() > 1e-6);
  }

  void NewWidget_ShowsTheGlobalPosition_MovesNothing()
  {
    const auto cutPoint = this->InsidePoint();
    GlobalPosition()->Set(cutPoint, cutPoint);
    m_Widget.reset();
    m_Notifications = 0;

    m_Widget = std::make_unique<QmitkStdMultiWidget>();
    m_Widget->SetDataStorage(m_DataStorage);
    m_Widget->InitializeMultiWidget();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Opening the widget moves no position", 0u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE("Opening the widget moves no position", cutPoint == GlobalPosition()->GetCutPoint());
    this->AssertPlanesShow(cutPoint);
  }

  void SelectedPosition_InvalidArgumentsThrow()
  {
    const auto point = this->InsidePoint();

    CPPUNIT_ASSERT_THROW(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::AllWindows), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Widget->SetSelectedPosition(point, mitk::SelectedPositionScope::Global, "axial"),
                         mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_Widget->GetSelectedPosition(mitk::SelectedPositionScope::Window, "nosuchwindow"),
                         mitk::UnknownRenderWindowException);
    CPPUNIT_ASSERT_THROW(m_Widget->SetSelectedPosition(point, mitk::SelectedPositionScope::Window, "nosuchwindow"),
                         mitk::UnknownRenderWindowException);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkStdMultiWidget)
