/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkRenderingManager.h>

#include <mitkDisplayActionEventBroadcast.h>
#include <mitkExceptionMacro.h>
#include <mitkGeometry3D.h>
#include <mitkGlobalPosition.h>
#include <mitkImageGenerator.h>
#include <mitkMouseMoveEvent.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStepper.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkCommand.h>

#include <vtkRenderWindow.h>

#include <algorithm>
#include <functional>
#include <sstream>

namespace
{
  using Kind = mitk::ViewGeometryChange::Kind;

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
 * Core's view geometry change: the scope around InitializeView(s) and the
 * rotation loop, ViewGeometryChangedEvent, and the global position Core
 * sets on initializations of all 2D windows.
 *
 * Windows are VtkPropRenderers on offscreen vtkRenderWindows registered with
 * the global RenderingManager, as in mitkDisplayActionEventFunctionsTest.
 */
class mitkRenderingManagerViewGeometryChangeTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRenderingManagerViewGeometryChangeTestSuite);
  MITK_TEST(IsChangingViewGeometry_Idle_False);
  MITK_TEST(IsChangingViewGeometry_GlobalFit_TrueForEverySliceChangeIncludingCentring);
  MITK_TEST(IsChangingViewGeometry_SingleWindowFit_TrueForEverySliceChange);
  MITK_TEST(Event_GlobalFit_NamesEveryWindowFitted);
  MITK_TEST(Event_GlobalReinitWithoutFit_NamesEveryWindowNotFitted);
  MITK_TEST(Event_ReinitWithoutGeometry_NamesWindowsNotFitted);
  MITK_TEST(Event_InvalidBoundingBox_NamesWindowsNotFitted);
  MITK_TEST(Event_TwoDWindowsRequest_NamesOnlyTwoDWindows);
  MITK_TEST(Event_SingleWindowFit_NamesOnlyThatWindow);
  MITK_TEST(Event_SingleWindowWithoutGeometry_NotFitted);
  MITK_TEST(Event_NestedReinitFromViewsInitializedObserver_OneEvent);
  MITK_TEST(Event_ScopeOutsideRenderingManager_OneEventAtOutermostClose);
  MITK_TEST(Event_ObserverThrows_ReachesCallerAndClosesScope);
  MITK_TEST(Event_WindowRecordedTwice_FitOverInitializationOverTurn);
  MITK_TEST(Rotation_InsideScope_RotatedWindowsNamedTurned);
  MITK_TEST(Rotation_WithAPrefix_TurnsOnlyThatEditorsWindows);
  MITK_TEST(GlobalPosition_GlobalFitOddSlices_CutPointOnTheCentredSlices);
  MITK_TEST(GlobalPosition_GlobalFitEvenSlices_CutPointOnTheCentredSlices);
  MITK_TEST(GlobalPosition_GlobalFit_KeepsCursorAndNotifiesOnce);
  MITK_TEST(GlobalPosition_FirstFit_UnsetCursorStartsAtCutPoint);
  MITK_TEST(GlobalPosition_FirstSingleWindowFit_StartsTheUnsetPosition);
  MITK_TEST(GlobalPosition_FirstInitWithoutFit_StartsWhereAFitWould);
  MITK_TEST(GlobalPosition_GlobalFitWithoutWindows_SameAsWithDefaultWindows);
  MITK_TEST(GlobalPosition_SetBeforeTheEvent);
  MITK_TEST(GlobalPosition_ReinitWithoutFit_OutsideCoordinatesToMiddle);
  MITK_TEST(GlobalPosition_ReinitWithoutFit_InsideKeptWithoutNotification);
  MITK_TEST(GlobalPosition_SingleWindowFit_Unchanged);
  MITK_TEST(GlobalPosition_ThreeDWindowsRequest_Unchanged);
  MITK_TEST(GlobalPosition_NestedGlobalFits_NotifiedOnce);
  CPPUNIT_TEST_SUITE_END();

  struct Window
  {
    vtkRenderWindow* vtkWindow = nullptr;
    mitk::VtkPropRenderer::Pointer renderer;
  };

  std::vector<Window> m_Windows;
  std::vector<std::vector<mitk::ViewGeometryChangedEvent::Change>> m_Events;
  std::vector<mitk::Point3D> m_CutPointsAtEvents;
  unsigned int m_ViewsInitializedEvents = 0;
  unsigned int m_GlobalPositionNotifications = 0;
  unsigned long m_ViewGeometryObserverTag = 0;
  unsigned long m_ViewsInitializedObserverTag = 0;
  unsigned long m_GlobalPositionObserverTag = 0;
  std::function<void()> m_OnViewsInitialized;
  std::function<void()> m_OnViewGeometryChanged;

public:
  void setUp() override
  {
    auto* renderingManager = mitk::RenderingManager::GetInstance();

    const auto origin = MakePoint(0.0, 0.0, 0.0);
    renderingManager->GetGlobalPosition()->Set(origin, origin);

    m_Events.clear();
    m_CutPointsAtEvents.clear();
    m_ViewsInitializedEvents = 0;
    m_GlobalPositionNotifications = 0;
    m_OnViewsInitialized = nullptr;
    m_OnViewGeometryChanged = nullptr;

    auto viewGeometryCommand = itk::MemberCommand<mitkRenderingManagerViewGeometryChangeTestSuite>::New();
    viewGeometryCommand->SetCallbackFunction(this, &mitkRenderingManagerViewGeometryChangeTestSuite::OnViewGeometryChanged);
    m_ViewGeometryObserverTag =
      renderingManager->AddObserver(mitk::ViewGeometryChangedEvent(), viewGeometryCommand);

    auto viewsInitializedCommand = itk::SimpleMemberCommand<mitkRenderingManagerViewGeometryChangeTestSuite>::New();
    viewsInitializedCommand->SetCallbackFunction(this, &mitkRenderingManagerViewGeometryChangeTestSuite::OnViewsInitialized);
    m_ViewsInitializedObserverTag =
      renderingManager->AddObserver(mitk::RenderingManagerViewsInitializedEvent(), viewsInitializedCommand);

    auto globalPositionCommand = itk::SimpleMemberCommand<mitkRenderingManagerViewGeometryChangeTestSuite>::New();
    globalPositionCommand->SetCallbackFunction(this, &mitkRenderingManagerViewGeometryChangeTestSuite::OnGlobalPositionModified);
    m_GlobalPositionObserverTag =
      renderingManager->GetGlobalPosition()->AddObserver(itk::ModifiedEvent(), globalPositionCommand);
  }

  void tearDown() override
  {
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    renderingManager->RemoveObserver(m_ViewGeometryObserverTag);
    renderingManager->RemoveObserver(m_ViewsInitializedObserverTag);
    renderingManager->GetGlobalPosition()->RemoveObserver(m_GlobalPositionObserverTag);

    for (auto& window : m_Windows)
    {
      DestroyWindow(window);
    }
    m_Windows.clear();
  }

  void OnViewGeometryChanged(itk::Object*, const itk::EventObject& event)
  {
    const auto* viewGeometryEvent = dynamic_cast<const mitk::ViewGeometryChangedEvent*>(&event);
    CPPUNIT_ASSERT(nullptr != viewGeometryEvent);
    m_Events.push_back(viewGeometryEvent->GetChanges());
    m_CutPointsAtEvents.push_back(mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCutPoint());

    if (m_OnViewGeometryChanged)
    {
      // One shot: a hook that throws must not throw again on the next initialization.
      auto onViewGeometryChanged = m_OnViewGeometryChanged;
      m_OnViewGeometryChanged = nullptr;
      onViewGeometryChanged();
    }
  }

  void OnViewsInitialized()
  {
    ++m_ViewsInitializedEvents;
    if (m_OnViewsInitialized)
    {
      // One shot: the nested re-init sends this event again.
      auto onViewsInitialized = m_OnViewsInitialized;
      m_OnViewsInitialized = nullptr;
      onViewsInitialized();
    }
  }

  void OnGlobalPositionModified()
  {
    ++m_GlobalPositionNotifications;
  }

  Window& AddWindow(const char* name, mitk::AnatomicalPlane viewDirection, bool threeD = false)
  {
    Window window;
    window.vtkWindow = vtkRenderWindow::New();
    window.vtkWindow->SetSize(200, 200);
    window.renderer = mitk::VtkPropRenderer::New(name, window.vtkWindow);
    mitk::BaseRenderer::AddInstance(window.vtkWindow, window.renderer);
    window.renderer->SetMapperID(threeD ? mitk::BaseRenderer::Standard3D : mitk::BaseRenderer::Standard2D);
    window.renderer->GetSliceNavigationController()->SetDefaultViewDirection(viewDirection);
    window.renderer->Resize(200, 200);
    mitk::RenderingManager::GetInstance()->AddRenderWindow(window.vtkWindow);
    m_Windows.push_back(window);
    return m_Windows.back();
  }

  void AddThreeTwoDWindows()
  {
    AddWindow("axial", mitk::AnatomicalPlane::Axial);
    AddWindow("sagittal", mitk::AnatomicalPlane::Sagittal);
    AddWindow("coronal", mitk::AnatomicalPlane::Coronal);
  }

  static void DestroyWindow(Window& window)
  {
    mitk::RenderingManager::GetInstance()->RemoveRenderWindow(window.vtkWindow);
    mitk::BaseRenderer::RemoveInstance(window.vtkWindow);
    window.renderer = nullptr;
    window.vtkWindow->Delete();
    window.vtkWindow = nullptr;
  }

  static mitk::TimeGeometry::Pointer MakeImageGeometry(unsigned int x, unsigned int y, unsigned int z)
  {
    auto image = mitk::ImageGenerator::GenerateGradientImage<short>(x, y, z, 1.0f, 2.0f, 3.0f);
    return image->GetTimeGeometry()->Clone();
  }

  /** Origin (100, 200, 300), spacing 1, extent 10 per axis. */
  static mitk::Geometry3D::Pointer MakeShiftedGeometry()
  {
    auto geometry = mitk::Geometry3D::New();
    geometry->SetImageGeometry(true);
    mitk::BaseGeometry::BoundsArrayType bounds;
    for (int i = 0; i < 3; ++i)
    {
      bounds[2 * i] = 0.0;
      bounds[2 * i + 1] = 10.0;
    }
    geometry->SetBounds(bounds);
    geometry->SetOrigin(MakePoint(100.0, 200.0, 300.0));
    return geometry;
  }

  static mitk::SliceNavigationController* Controller(const Window& window)
  {
    return window.renderer->GetSliceNavigationController();
  }

  static void AssertNamesExactly(const std::vector<mitk::ViewGeometryChangedEvent::Change>& changes,
                                 const std::vector<const Window*>& windows,
                                 Kind kind)
  {
    CPPUNIT_ASSERT_EQUAL(windows.size(), changes.size());
    for (const auto* window : windows)
    {
      const auto change = std::find_if(changes.cbegin(), changes.cend(), [window](const auto& candidate) {
        return candidate.renderWindow == window->vtkWindow;
      });
      CPPUNIT_ASSERT_MESSAGE(window->renderer->GetName(), change != changes.cend());
      CPPUNIT_ASSERT_MESSAGE(window->renderer->GetName(), kind == change->kind);
    }
  }

  std::vector<const Window*> AllWindows() const
  {
    std::vector<const Window*> windows;
    for (const auto& window : m_Windows)
    {
      windows.push_back(&window);
    }
    return windows;
  }

  /** The cut point lies on each 2D window's shown plane, so selecting by it gives the shown slice. */
  void AssertCutPointOnShownSlices(const mitk::Point3D& cutPoint)
  {
    for (const auto& window : m_Windows)
    {
      if (mitk::BaseRenderer::Standard2D != window.renderer->GetMapperID())
      {
        continue;
      }

      auto* controller = Controller(window);
      const auto* plane = controller->GetCurrentPlaneGeometry();
      CPPUNIT_ASSERT(nullptr != plane);
      CPPUNIT_ASSERT_MESSAGE(window.renderer->GetName() + std::string(": ") + ToString(cutPoint),
                             plane->DistanceFromPlane(cutPoint) < 1e-6);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(window.renderer->GetName(),
                                   controller->GetStepper()->GetPos(),
                                   mitk::SliceNavigationHelper::SelectSliceByPoint(controller->GetCreatedWorldGeometry(), cutPoint));
    }
  }

  void IsChangingViewGeometry_Idle_False()
  {
    CPPUNIT_ASSERT(!mitk::RenderingManager::GetInstance()->IsChangingViewGeometry());
  }

  /** Records IsChangingViewGeometry() on every slice change of every 2D window during 'action'. */
  std::vector<bool> RecordScopeOnSliceChanges(const std::function<void()>& action)
  {
    std::vector<bool> recorded;
    std::vector<std::pair<mitk::Stepper*, unsigned long>> observers;
    for (const auto& window : m_Windows)
    {
      auto command = itk::FunctionCommand::New();
      auto* stepper = Controller(window)->GetStepper();
      command->SetCallback([&recorded](const itk::EventObject&) {
        recorded.push_back(mitk::RenderingManager::GetInstance()->IsChangingViewGeometry());
      });
      observers.emplace_back(stepper, stepper->AddObserver(itk::ModifiedEvent(), command));
    }

    action();

    for (const auto& [stepper, tag] : observers)
    {
      stepper->RemoveObserver(tag);
    }
    return recorded;
  }

  void IsChangingViewGeometry_GlobalFit_TrueForEverySliceChangeIncludingCentring()
  {
    AddThreeTwoDWindows();
    const auto geometry = MakeImageGeometry(9, 10, 7);

    const auto recorded = RecordScopeOnSliceChanges([&geometry]() {
      mitk::RenderingManager::GetInstance()->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    });

    CPPUNIT_ASSERT(!recorded.empty());
    CPPUNIT_ASSERT(std::all_of(recorded.cbegin(), recorded.cend(), [](bool inside) { return inside; }));
    CPPUNIT_ASSERT(!mitk::RenderingManager::GetInstance()->IsChangingViewGeometry());

    // The centering after the controllers' update happened, and inside the scope.
    for (const auto& window : m_Windows)
    {
      const auto* stepper = Controller(window)->GetStepper();
      CPPUNIT_ASSERT_EQUAL(stepper->GetSteps() / 2, stepper->GetPos());
    }
  }

  void IsChangingViewGeometry_SingleWindowFit_TrueForEverySliceChange()
  {
    auto& axial = AddWindow("axial", mitk::AnatomicalPlane::Axial);
    const auto geometry = MakeImageGeometry(9, 10, 7);

    const auto recorded = RecordScopeOnSliceChanges([&axial, &geometry]() {
      mitk::RenderingManager::GetInstance()->InitializeView(axial.vtkWindow, geometry, true);
    });

    CPPUNIT_ASSERT(!recorded.empty());
    CPPUNIT_ASSERT(std::all_of(recorded.cbegin(), recorded.cend(), [](bool inside) { return inside; }));
  }

  void Event_GlobalFit_NamesEveryWindowFitted()
  {
    AddThreeTwoDWindows();
    AddWindow("3d", mitk::AnatomicalPlane::Original, true);

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), AllWindows(), Kind::Fitted);
  }

  void Event_GlobalReinitWithoutFit_NamesEveryWindowNotFitted()
  {
    AddThreeTwoDWindows();
    AddWindow("3d", mitk::AnatomicalPlane::Original, true);

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_ALL, false);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), AllWindows(), Kind::Kept);
  }

  void Event_ReinitWithoutGeometry_NamesWindowsNotFitted()
  {
    AddThreeTwoDWindows();
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    renderingManager->InitializeViews(MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    m_Events.clear();

    renderingManager->InitializeViews(mitk::RenderingManager::REQUEST_UPDATE_ALL);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), AllWindows(), Kind::Kept);
  }

  void Event_InvalidBoundingBox_NamesWindowsNotFitted()
  {
    AddThreeTwoDWindows();

    auto emptyGeometry = mitk::Geometry3D::New();
    mitk::BaseGeometry::BoundsArrayType bounds;
    bounds.Fill(0.0);
    emptyGeometry->SetBounds(bounds);

    mitk::RenderingManager::GetInstance()->InitializeViews(
      emptyGeometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), AllWindows(), Kind::Kept);
  }

  void Event_TwoDWindowsRequest_NamesOnlyTwoDWindows()
  {
    AddThreeTwoDWindows();
    AddWindow("3d", mitk::AnatomicalPlane::Original, true);

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_2DWINDOWS, true);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), { &m_Windows[0], &m_Windows[1], &m_Windows[2] }, Kind::Fitted);
  }

  void Event_SingleWindowFit_NamesOnlyThatWindow()
  {
    AddThreeTwoDWindows();

    mitk::RenderingManager::GetInstance()->InitializeView(m_Windows[1].vtkWindow, MakeImageGeometry(9, 10, 7), true);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), { &m_Windows[1] }, Kind::Fitted);
  }

  void Event_SingleWindowWithoutGeometry_NotFitted()
  {
    AddThreeTwoDWindows();

    mitk::RenderingManager::GetInstance()->InitializeView(m_Windows[1].vtkWindow);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), { &m_Windows[1] }, Kind::Kept);
  }

  void Event_NestedReinitFromViewsInitializedObserver_OneEvent()
  {
    AddThreeTwoDWindows();
    auto& threeD = AddWindow("3d", mitk::AnatomicalPlane::Original, true);
    const auto geometry = MakeImageGeometry(9, 10, 7);
    auto* renderingManager = mitk::RenderingManager::GetInstance();

    // An observer re-inits windows in reaction, as MxN's reconciliation does: a window
    // already fitted (stays fitted) and one not part of the outer re-init.
    m_OnViewsInitialized = [&]() {
      renderingManager->InitializeView(m_Windows[0].vtkWindow, geometry, false);
      renderingManager->InitializeView(threeD.vtkWindow, geometry, false);
    };

    renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_2DWINDOWS, true);

    CPPUNIT_ASSERT_EQUAL(3u, m_ViewsInitializedEvents);
    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    CPPUNIT_ASSERT_EQUAL(size_t(4), m_Events.front().size());
    AssertNamesExactly({ m_Events.front()[0], m_Events.front()[1], m_Events.front()[2] },
                       { &m_Windows[0], &m_Windows[1], &m_Windows[2] }, Kind::Fitted);
    CPPUNIT_ASSERT(threeD.vtkWindow == m_Events.front()[3].renderWindow);
    CPPUNIT_ASSERT(Kind::Kept == m_Events.front()[3].kind);
  }

  void Event_ScopeOutsideRenderingManager_OneEventAtOutermostClose()
  {
    AddThreeTwoDWindows();
    const auto geometry = MakeImageGeometry(9, 10, 7);
    auto* renderingManager = mitk::RenderingManager::GetInstance();

    {
      mitk::ViewGeometryChangeScope scope;
      CPPUNIT_ASSERT(renderingManager->IsChangingViewGeometry());
      scope.AddWindow(m_Windows[2].vtkWindow, Kind::Kept);

      renderingManager->InitializeView(m_Windows[0].vtkWindow, geometry, true);

      CPPUNIT_ASSERT(renderingManager->IsChangingViewGeometry());
      CPPUNIT_ASSERT(m_Events.empty());
    }

    CPPUNIT_ASSERT(!renderingManager->IsChangingViewGeometry());
    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    CPPUNIT_ASSERT_EQUAL(size_t(2), m_Events.front().size());
    CPPUNIT_ASSERT(m_Windows[2].vtkWindow == m_Events.front()[0].renderWindow);
    CPPUNIT_ASSERT(Kind::Kept == m_Events.front()[0].kind);
    CPPUNIT_ASSERT(m_Windows[0].vtkWindow == m_Events.front()[1].renderWindow);
    CPPUNIT_ASSERT(Kind::Fitted == m_Events.front()[1].kind);
  }

  void Event_ObserverThrows_ReachesCallerAndClosesScope()
  {
    this->AddThreeTwoDWindows();
    const auto geometry = MakeImageGeometry(9, 10, 7);
    auto* renderingManager = mitk::RenderingManager::GetInstance();

    // An observer's exception must reach the caller of the initialization, not terminate the
    // application.
    m_OnViewGeometryChanged = []() { mitkThrow() << "observer failed"; };

    CPPUNIT_ASSERT_THROW(renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, true),
                         mitk::Exception);
    CPPUNIT_ASSERT(!renderingManager->IsChangingViewGeometry());

    // A scope left open would hold the next event back; recorded changes left over would show up in it.
    m_Events.clear();
    renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, false);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertNamesExactly(m_Events.front(), this->AllWindows(), Kind::Kept);
  }

  void Rotation_InsideScope_RotatedWindowsNamedTurned()
  {
    AddThreeTwoDWindows();
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    renderingManager->InitializeViews(MakeImageGeometry(40, 40, 40), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    m_Events.clear();

    auto& axial = m_Windows[0];

    // In the axial window, grab the sagittal plane's line far enough from the coronal one that
    // only one line is under the cursor (Core's threshold is 12 slice thicknesses).
    const auto cutPoint = renderingManager->GetGlobalPosition()->GetCutPoint();
    auto grab = cutPoint;
    grab[1] += 50.0;
    auto drag = grab;
    drag[0] += 10.0;

    mitk::Point2D grabOnDisplay;
    mitk::Point2D dragOnDisplay;
    axial.renderer->WorldToDisplay(grab, grabOnDisplay);
    axial.renderer->WorldToDisplay(drag, dragOnDisplay);

    auto broadcast = RotatingBroadcast::New();
    auto grabEvent = mitk::MouseMoveEvent::New(
      axial.renderer, grabOnDisplay, mitk::InteractionEvent::LeftMouseButton, mitk::InteractionEvent::NoKey);
    CPPUNIT_ASSERT_MESSAGE(ToString(grabEvent->GetPositionInWorld()) + " vs " + ToString(grab),
                           mitk::Equal(grab, grabEvent->GetPositionInWorld(), 1e-3, false));
    CPPUNIT_ASSERT_MESSAGE("rotation not possible at the grab point", broadcast->CheckRotationPossible(grabEvent));

    auto dragEvent = mitk::MouseMoveEvent::New(
      axial.renderer, dragOnDisplay, mitk::InteractionEvent::LeftMouseButton, mitk::InteractionEvent::NoKey);
    const auto recorded = this->RecordScopeOnSliceChanges([&]() { broadcast->Rotate(nullptr, dragEvent); });

    CPPUNIT_ASSERT_MESSAGE("the rotation moved no slice", !recorded.empty());
    CPPUNIT_ASSERT(std::all_of(recorded.cbegin(), recorded.cend(), [](bool inside) { return inside; }));
    CPPUNIT_ASSERT(!renderingManager->IsChangingViewGeometry());

    // The sender's plane never rotates; with linked planes (the default) the coronal one
    // rotates along with the grabbed sagittal one.
    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    const auto& changes = m_Events.front();
    const auto names = [&changes](const Window& window) {
      return std::any_of(changes.cbegin(), changes.cend(),
                         [&window](const auto& change) { return change.renderWindow == window.vtkWindow; });
    };
    CPPUNIT_ASSERT(names(m_Windows[1]));
    CPPUNIT_ASSERT_MESSAGE("the coronal plane rotates along", names(m_Windows[2]));
    CPPUNIT_ASSERT(!names(axial));
    CPPUNIT_ASSERT(std::all_of(changes.cbegin(), changes.cend(), [](const auto& change) { return Kind::Turned == change.kind; }));
  }

  void Rotation_WithAPrefix_TurnsOnlyThatEditorsWindows()
  {
    AddWindow("a.axial", mitk::AnatomicalPlane::Axial);
    AddWindow("a.sagittal", mitk::AnatomicalPlane::Sagittal);
    AddWindow("a.coronal", mitk::AnatomicalPlane::Coronal);
    AddWindow("b.axial", mitk::AnatomicalPlane::Axial);
    AddWindow("b.sagittal", mitk::AnatomicalPlane::Sagittal);
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    renderingManager->InitializeViews(MakeImageGeometry(40, 40, 40), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    m_Events.clear();

    // On the sagittal line of both editors, far from the coronal one.
    auto grab = renderingManager->GetGlobalPosition()->GetCutPoint();
    grab[1] += 50.0;
    auto drag = grab;
    drag[0] += 10.0;
    const auto moveTo = [](const Window& window, const mitk::Point3D& world)
    {
      mitk::Point2D display;
      window.renderer->WorldToDisplay(world, display);
      return mitk::MouseMoveEvent::New(window.renderer, display, mitk::InteractionEvent::LeftMouseButton,
                                       mitk::InteractionEvent::NoKey);
    };

    auto broadcast = RotatingBroadcast::New();
    broadcast->SetPrefixFilter("a.");
    CPPUNIT_ASSERT_MESSAGE("A drag in another editor's window starts no rotation",
                           !broadcast->CheckRotationPossible(moveTo(m_Windows[3], grab)));
    CPPUNIT_ASSERT_MESSAGE("Fixture: rotation possible at the grab point",
                           broadcast->CheckRotationPossible(moveTo(m_Windows[0], grab)));
    broadcast->Rotate(nullptr, moveTo(m_Windows[0], drag));

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    const auto& changes = m_Events.front();
    const auto names = [&changes](const Window& window) {
      return std::any_of(changes.cbegin(), changes.cend(),
                         [&window](const auto& change) { return change.renderWindow == window.vtkWindow; });
    };
    CPPUNIT_ASSERT_MESSAGE("The grabbed sagittal plane turns", names(m_Windows[1]));
    CPPUNIT_ASSERT_MESSAGE("The coronal plane turns along", names(m_Windows[2]));
    CPPUNIT_ASSERT_MESSAGE("The other editor's sagittal plane on the same line does not turn", !names(m_Windows[4]));
    CPPUNIT_ASSERT_EQUAL(size_t(2), changes.size());
  }

  void Event_WindowRecordedTwice_FitOverInitializationOverTurn()
  {
    AddThreeTwoDWindows();
    {
      mitk::ViewGeometryChangeScope scope;
      scope.AddWindow(m_Windows[0].vtkWindow, Kind::Turned);
      scope.AddWindow(m_Windows[0].vtkWindow, Kind::Kept);
      scope.AddWindow(m_Windows[1].vtkWindow, Kind::Kept);
      scope.AddWindow(m_Windows[1].vtkWindow, Kind::Turned);
      scope.AddWindow(m_Windows[2].vtkWindow, Kind::Fitted);
      scope.AddWindow(m_Windows[2].vtkWindow, Kind::Kept);
    }

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    CPPUNIT_ASSERT_EQUAL(size_t(3), m_Events.front().size());
    CPPUNIT_ASSERT_MESSAGE("An initialization after a turn decides", Kind::Kept == m_Events.front()[0].kind);
    CPPUNIT_ASSERT_MESSAGE("A turn after an initialization does not", Kind::Kept == m_Events.front()[1].kind);
    CPPUNIT_ASSERT_MESSAGE("A fit decides over everything", Kind::Fitted == m_Events.front()[2].kind);
  }

  void AssertGlobalFitCutPoint(unsigned int x, unsigned int y, unsigned int z)
  {
    AddThreeTwoDWindows();

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(x, y, z), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    AssertCutPointOnShownSlices(mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCutPoint());
  }

  void GlobalPosition_GlobalFitOddSlices_CutPointOnTheCentredSlices()
  {
    AssertGlobalFitCutPoint(9, 11, 7);
  }

  void GlobalPosition_GlobalFitEvenSlices_CutPointOnTheCentredSlices()
  {
    AssertGlobalFitCutPoint(8, 10, 6);
  }

  void GlobalPosition_GlobalFit_KeepsCursorAndNotifiesOnce()
  {
    AddThreeTwoDWindows();
    auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
    const auto cursor = MakePoint(1.25, -3.5, 7.125);
    globalPosition->Set(cursor, cursor);
    m_GlobalPositionNotifications = 0;

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT(cursor == globalPosition->GetCursor());
    CPPUNIT_ASSERT_EQUAL(1u, m_GlobalPositionNotifications);
  }

  void GlobalPosition_FirstFit_UnsetCursorStartsAtCutPoint()
  {
    // A manager of its own, whose global position nobody has set yet.
    auto renderingManager = mitk::RenderingManager::New();
    CPPUNIT_ASSERT(renderingManager.IsNotNull());
    auto* globalPosition = renderingManager->GetGlobalPosition();
    CPPUNIT_ASSERT_MESSAGE("Fixture: unset", !globalPosition->IsSet());

    renderingManager->InitializeViews(MakeImageGeometry(9, 11, 7), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT(globalPosition->IsSet());
    CPPUNIT_ASSERT_MESSAGE(ToString(globalPosition->GetCursor()) + " vs " + ToString(globalPosition->GetCutPoint()),
                           globalPosition->GetCursor() == globalPosition->GetCutPoint());
  }

  /** The cut point a fit of all windows to 'geometry' starts an unset position at, on a
   *  manager of its own without windows. */
  static mitk::Point3D FirstFitCutPoint(const mitk::TimeGeometry* geometry)
  {
    auto renderingManager = mitk::RenderingManager::New();
    renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    return renderingManager->GetGlobalPosition()->GetCutPoint();
  }

  void GlobalPosition_FirstSingleWindowFit_StartsTheUnsetPosition()
  {
    AddThreeTwoDWindows();
    const auto geometry = MakeImageGeometry(8, 10, 6);
    auto renderingManager = mitk::RenderingManager::New();
    auto* globalPosition = renderingManager->GetGlobalPosition();
    CPPUNIT_ASSERT_MESSAGE("Fixture: unset", !globalPosition->IsSet());

    renderingManager->InitializeView(m_Windows[0].vtkWindow, geometry, true);

    CPPUNIT_ASSERT_MESSAGE("The first initialization with a geometry starts the position", globalPosition->IsSet());
    CPPUNIT_ASSERT(globalPosition->GetCursor() == globalPosition->GetCutPoint());
    const auto expected = FirstFitCutPoint(geometry);
    CPPUNIT_ASSERT_MESSAGE(ToString(expected) + " vs " + ToString(globalPosition->GetCutPoint()),
                           mitk::Equal(expected, globalPosition->GetCutPoint(), 1e-9, false));
  }

  void GlobalPosition_FirstInitWithoutFit_StartsWhereAFitWould()
  {
    // The geometry contains the origin, where an unset position lies.
    const auto geometry = MakeImageGeometry(9, 11, 7);
    auto renderingManager = mitk::RenderingManager::New();
    auto* globalPosition = renderingManager->GetGlobalPosition();
    CPPUNIT_ASSERT_MESSAGE("Fixture: unset", !globalPosition->IsSet());

    renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, false);

    CPPUNIT_ASSERT(globalPosition->IsSet());
    const auto expected = FirstFitCutPoint(geometry);
    CPPUNIT_ASSERT_MESSAGE("A position nobody set has nothing to keep: " + ToString(expected) + " vs "
                             + ToString(globalPosition->GetCutPoint()),
                           mitk::Equal(expected, globalPosition->GetCutPoint(), 1e-9, false));
    CPPUNIT_ASSERT(globalPosition->GetCursor() == globalPosition->GetCutPoint());
  }

  void GlobalPosition_GlobalFitWithoutWindows_SameAsWithDefaultWindows()
  {
    for (const auto& [x, y, z] : { std::tuple<unsigned int, unsigned int, unsigned int>{ 9, 11, 7 }, { 8, 10, 6 } })
    {
      const auto geometry = MakeImageGeometry(x, y, z);
      auto* renderingManager = mitk::RenderingManager::GetInstance();

      renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
      const auto withoutWindows = renderingManager->GetGlobalPosition()->GetCutPoint();

      AddThreeTwoDWindows();
      renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
      const auto withWindows = renderingManager->GetGlobalPosition()->GetCutPoint();

      CPPUNIT_ASSERT_MESSAGE(ToString(withoutWindows) + " vs " + ToString(withWindows),
                             mitk::Equal(withWindows, withoutWindows, 1e-9, false));

      for (auto& window : m_Windows)
      {
        DestroyWindow(window);
      }
      m_Windows.clear();
    }
  }

  void GlobalPosition_SetBeforeTheEvent()
  {
    AddThreeTwoDWindows();

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT_EQUAL(size_t(1), m_CutPointsAtEvents.size());
    CPPUNIT_ASSERT(mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCutPoint() == m_CutPointsAtEvents.front());
  }

  void GlobalPosition_ReinitWithoutFit_OutsideCoordinatesToMiddle()
  {
    AddThreeTwoDWindows();
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    auto* globalPosition = renderingManager->GetGlobalPosition();

    // Inside the shifted geometry along y only.
    const auto cutPoint = MakePoint(3.0, 204.25, 7.0);
    const auto cursor = MakePoint(-50.0, 0.0, 1.0);
    globalPosition->Set(cutPoint, cursor);

    renderingManager->InitializeViews(MakeShiftedGeometry(), mitk::RenderingManager::REQUEST_UPDATE_ALL, false);

    CPPUNIT_ASSERT_MESSAGE(ToString(globalPosition->GetCutPoint()),
                           mitk::Equal(MakePoint(104.5, 204.25, 304.5), globalPosition->GetCutPoint(), 1e-9, false));
    CPPUNIT_ASSERT(cursor == globalPosition->GetCursor());
  }

  void GlobalPosition_ReinitWithoutFit_InsideKeptWithoutNotification()
  {
    AddThreeTwoDWindows();
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    auto* globalPosition = renderingManager->GetGlobalPosition();
    const auto cutPoint = MakePoint(103.0, 204.25, 307.0);
    globalPosition->Set(cutPoint, cutPoint);
    m_GlobalPositionNotifications = 0;

    renderingManager->InitializeViews(MakeShiftedGeometry(), mitk::RenderingManager::REQUEST_UPDATE_ALL, false);

    CPPUNIT_ASSERT(cutPoint == globalPosition->GetCutPoint());
    CPPUNIT_ASSERT_EQUAL(0u, m_GlobalPositionNotifications);
  }

  void GlobalPosition_SingleWindowFit_Unchanged()
  {
    AddThreeTwoDWindows();
    const auto cutPoint = MakePoint(1.0, 2.0, 3.0);
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(cutPoint, cutPoint);
    m_GlobalPositionNotifications = 0;

    mitk::RenderingManager::GetInstance()->InitializeView(m_Windows[0].vtkWindow, MakeImageGeometry(9, 10, 7), true);

    CPPUNIT_ASSERT_EQUAL(0u, m_GlobalPositionNotifications);
  }

  void GlobalPosition_ThreeDWindowsRequest_Unchanged()
  {
    AddThreeTwoDWindows();
    AddWindow("3d", mitk::AnatomicalPlane::Original, true);
    const auto cutPoint = MakePoint(1.0, 2.0, 3.0);
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(cutPoint, cutPoint);
    m_GlobalPositionNotifications = 0;

    mitk::RenderingManager::GetInstance()->InitializeViews(
      MakeImageGeometry(9, 10, 7), mitk::RenderingManager::REQUEST_UPDATE_3DWINDOWS, true);

    CPPUNIT_ASSERT_EQUAL(0u, m_GlobalPositionNotifications);
  }

  void GlobalPosition_NestedGlobalFits_NotifiedOnce()
  {
    AddThreeTwoDWindows();
    const auto first = MakeImageGeometry(9, 10, 7);
    const auto second = MakeImageGeometry(8, 10, 6);
    auto* renderingManager = mitk::RenderingManager::GetInstance();

    m_OnViewsInitialized = [&]() {
      renderingManager->InitializeViews(second, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);
    };

    renderingManager->InitializeViews(first, mitk::RenderingManager::REQUEST_UPDATE_ALL, true);

    CPPUNIT_ASSERT_EQUAL(1u, m_GlobalPositionNotifications);
    CPPUNIT_ASSERT_EQUAL(size_t(1), m_Events.size());
    AssertCutPointOnShownSlices(renderingManager->GetGlobalPosition()->GetCutPoint());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRenderingManagerViewGeometryChange)
