/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkDispatcherTestSupport.h"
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

namespace
{
  /** Exposes the rotation actions, which the state machine normally calls. */
  class RotatingBroadcast : public mitk::DisplayActionEventBroadcast
  {
  public:
    mitkClassMacro(RotatingBroadcast, mitk::DisplayActionEventBroadcast);
    itkFactorylessNewMacro(Self);

    using Superclass::CheckRotationPossible;
    using Superclass::Rotate;
  };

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
 * slice change of its windows, keeps it on rotations and re-initializations
 * without fit, and takes the fitted center on a fit.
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
  MITK_TEST(Rotation_MovesNoCutPoint);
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

  void Rotation_MovesNoCutPoint()
  {
    // Off the slice centers, as after a click.
    auto cutPoint = this->InsidePoint();
    cutPoint[0] += 0.3;
    cutPoint[1] += 0.7;
    cutPoint[2] += 1.1;
    this->Click(0, cutPoint);
    m_Notifications = 0;

    auto* axialRenderer = m_Widget->GetRenderWindow(0)->GetRenderer();
    // Far from the coronal line, on the sagittal one (Core's threshold is 12 slice thicknesses).
    auto grab = cutPoint;
    grab[1] += 50.0;
    auto drag = grab;
    drag[0] += 50.0;
    mitk::Point2D grabOnDisplay;
    mitk::Point2D dragOnDisplay;
    axialRenderer->WorldToDisplay(grab, grabOnDisplay);
    axialRenderer->WorldToDisplay(drag, dragOnDisplay);

    auto broadcast = RotatingBroadcast::New();
    auto grabEvent = mitk::MouseMoveEvent::New(
      axialRenderer, grabOnDisplay, mitk::InteractionEvent::LeftMouseButton, mitk::InteractionEvent::NoKey);
    CPPUNIT_ASSERT_MESSAGE("rotation not possible at the grab point", broadcast->CheckRotationPossible(grabEvent));
    const auto sagittalNormalBefore = this->Controller(1)->GetCurrentPlaneGeometry()->GetNormal();

    auto dragEvent = mitk::MouseMoveEvent::New(
      axialRenderer, dragOnDisplay, mitk::InteractionEvent::LeftMouseButton, mitk::InteractionEvent::NoKey);
    broadcast->Rotate(nullptr, dragEvent);

    CPPUNIT_ASSERT_MESSAGE("the sagittal plane did not rotate",
                           !mitk::Equal(sagittalNormalBefore, this->Controller(1)->GetCurrentPlaneGeometry()->GetNormal(), 1e-3, false));
    CPPUNIT_ASSERT_EQUAL(0u, m_Notifications);
    CPPUNIT_ASSERT(cutPoint == GlobalPosition()->GetCutPoint());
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
