/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackPointSetInteraction.h>

#include <mitkBaseRenderer.h>
#include <mitkDataInteractor.h>
#include <mitkExclusiveInteraction.h>
#include <mitkImageGenerator.h>
#include <mitkMouseMoveEvent.h>
#include <mitkMousePressEvent.h>
#include <mitkMouseReleaseEvent.h>
#include <mitkRenderingTestHelper.h>
#include <mitkUndoController.h>
#include <mitkVerboseLimitedLinearUndo.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>
#include <QElapsedTimer>

#include <algorithm>
#include <cmath>
#include <memory>

namespace
{
  using mitk::InteractionEvent;
  using mitk::LongiTrack::Column;
  using Mode = mitk::LongiTrack::PointSetInteraction::Mode;

  void Pump(int milliseconds = 30)
  {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  }

  mitk::DataNode::Pointer MakeImageNode(const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(32, 32, 16, 1.0f, 1.0f, 2.0f));
    return node;
  }

  bool HasUndoStep(const std::string& description)
  {
    auto* undo = dynamic_cast<mitk::VerboseLimitedLinearUndo*>(mitk::UndoController::GetCurrentUndoModel());
    CPPUNIT_ASSERT(nullptr != undo);

    const auto steps = undo->GetUndoDescriptions();
    return std::any_of(steps.begin(), steps.end(), [&description](const auto& step) { return description == step.second; });
  }

  mitk::Point2D Offset(const mitk::Point2D& position, double dx, double dy)
  {
    auto result = position;
    result[0] += dx;
    result[1] += dy;
    return result;
  }

  mitk::Point3D Offset(const mitk::Point3D& point, double dx, double dy)
  {
    auto result = point;
    result[0] += dx;
    result[1] += dy;
    return result;
  }
}

/** Point gestures as the helper point sets' interactors take them. Their
 *  actions need position events from a real renderer: in the display test's
 *  MxN cells, which are 0x0 under the minimal platform, every display
 *  position maps to the same world position. The events go to the
 *  column's interactor directly, which takes only those of renderers that
 *  show its node. */
class mitkLongiTrackPointGestureTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackPointGestureTestSuite);
  MITK_TEST(PointGesturesStayOffTheUndoStack);
  MITK_TEST(HoveringAPointKeepsTheFocusMarker);
  MITK_TEST(DraggingAnotherLesionsPointKeepsDraggingIt);
  MITK_TEST(ADragWhileTheCaseIsBusyIsRefusedOnce);
  MITK_TEST(ShiftClickAwayFromAHoveredPointSetsThePoint);
  MITK_TEST(ShiftDragFromAPointReachedWithShiftMovesIt);
  MITK_TEST(ADragReleasedWithShiftHeldEnds);
  MITK_TEST(APromptModeDragReleasedWithShiftHeldEnds);
  MITK_TEST(ShiftMovingOffAPointUnselectsIt);
  MITK_TEST(AnArmedToolTakesTheInputOverPoints);
  MITK_TEST(AToolArmedOverAHoveredPointTakesThePress);
  MITK_TEST(APressAfterAKeyDisarmedToolLeavesTheLeftPoint);
  CPPUNIT_TEST_SUITE_END();

  QCoreApplication* m_App = nullptr;
  std::unique_ptr<mitk::RenderingTestHelper> m_Helper;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::unique_ptr<mitk::LongiTrack::PointSetInteraction> m_Points;
  mitk::BaseRenderer* m_Renderer = nullptr;

  /** Two lesions on the rendered plane of the follow-up, 8 mm apart, the first one focused. */
  struct TwoLesions
  {
    mitk::LongiTrack::LesionUID Focused;
    mitk::LongiTrack::LesionUID Other;

    /** The focused lesion's proposal; without one, the free spot where it would lie. */
    mitk::Point3D FocusedPoint;
    mitk::Point3D OtherPoint;

    /** A free spot 8 mm from both points. */
    mitk::Point3D Empty;
  };

  /** True if the interactor took the event; an untaken one goes on to an armed tool. */
  bool Send(Column column, InteractionEvent* event)
  {
    auto* editable = m_Points->GetNodes(column)[1];
    return editable->GetDataInteractor()->HandleEvent(event, editable);
  }

  void Hover(Column column, const mitk::Point2D& position, InteractionEvent::ModifierKeys modifiers = InteractionEvent::NoKey)
  {
    this->Send(column, mitk::MouseMoveEvent::New(m_Renderer, position, InteractionEvent::NoButton, modifiers));
  }

  /** A left click as a render window delivers it: the pointer arrives, presses and releases. */
  void Click(Column column, const mitk::Point2D& position, InteractionEvent::ModifierKeys modifiers = InteractionEvent::NoKey)
  {
    this->Hover(column, position, modifiers);
    this->Send(column, mitk::MousePressEvent::New(m_Renderer, position, InteractionEvent::LeftMouseButton, modifiers,
      InteractionEvent::LeftMouseButton));
    this->Send(column, mitk::MouseReleaseEvent::New(m_Renderer, position, InteractionEvent::NoButton, modifiers,
      InteractionEvent::LeftMouseButton));
    Pump();
  }

  void Drag(Column column, const mitk::Point2D& from, const mitk::Point2D& to, InteractionEvent::ModifierKeys modifiers)
  {
    this->Hover(column, from, modifiers);
    this->Send(column, mitk::MousePressEvent::New(m_Renderer, from, InteractionEvent::LeftMouseButton, modifiers,
      InteractionEvent::LeftMouseButton));
    this->Send(column, mitk::MouseMoveEvent::New(m_Renderer, to, InteractionEvent::LeftMouseButton, modifiers));
    this->Send(column, mitk::MouseReleaseEvent::New(m_Renderer, to, InteractionEvent::NoButton, modifiers,
      InteractionEvent::LeftMouseButton));
    Pump();
  }

  /** A drag during which the event loop runs, as it does between the moves of a real drag, so the case takes each
   *  step before the next one. */
  void SteppedDrag(Column column, const mitk::Point2D& from, const std::vector<mitk::Point2D>& steps)
  {
    this->Hover(column, from);
    this->Send(column, mitk::MousePressEvent::New(m_Renderer, from, InteractionEvent::LeftMouseButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    for (const auto& step : steps)
    {
      this->Send(column, mitk::MouseMoveEvent::New(m_Renderer, step, InteractionEvent::LeftMouseButton, InteractionEvent::NoKey));
      Pump();
    }
    this->Send(column, mitk::MouseReleaseEvent::New(m_Renderer, steps.back(), InteractionEvent::NoButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    Pump();
  }

  /** A plain drag during which Shift goes down: the last move and the release come with Shift. */
  void DragReleasingWithShift(Column column, const mitk::Point2D& from, const mitk::Point2D& mid, const mitk::Point2D& to)
  {
    this->Hover(column, from);
    this->Send(column, mitk::MousePressEvent::New(m_Renderer, from, InteractionEvent::LeftMouseButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    this->Send(column, mitk::MouseMoveEvent::New(m_Renderer, mid, InteractionEvent::LeftMouseButton, InteractionEvent::NoKey));
    Pump();
    this->Send(column, mitk::MouseMoveEvent::New(m_Renderer, to, InteractionEvent::LeftMouseButton, InteractionEvent::ShiftKey));
    this->Send(column, mitk::MouseReleaseEvent::New(m_Renderer, to, InteractionEvent::NoButton, InteractionEvent::ShiftKey,
      InteractionEvent::LeftMouseButton));
    Pump();
  }

  mitk::Point2D DisplayAt(const mitk::Point3D& world) const
  {
    mitk::Point2D display;
    m_Renderer->WorldToDisplay(world, display);
    return display;
  }

  mitk::Point3D WorldAt(const mitk::Point2D& display) const
  {
    mitk::Point3D world;
    m_Renderer->DisplayToWorld(display, world);
    return world;
  }

  /** Whether a node of the column shows the point selected, which is how the focused lesion's point is marked. */
  bool IsMarked(Column column, const mitk::Point3D& point) const
  {
    for (auto* node : m_Points->GetNodes(column))
    {
      const auto* pointSet = static_cast<const mitk::PointSet*>(node->GetData());
      for (auto iter = pointSet->Begin(); iter != pointSet->End(); ++iter)
      {
        if (pointSet->GetSelectInfo(iter->Index()) && iter->Value().EuclideanDistanceTo(point) < 1e-6)
          return true;
      }
    }

    return false;
  }

  /** Proposes both lesions' follow-up points; the focused lesion gets none unless \p focusedHasProposal. */
  TwoLesions ProposeTwoLesions(bool focusedHasProposal = true)
  {
    mitk::Point3D centre;
    m_Renderer->GetCurrentWorldPlaneGeometry()->Project(m_Case->GetImageNode(1)->GetData()->GetGeometry()->GetCenter(), centre);

    TwoLesions lesions;
    lesions.Focused = m_Case->Prompt(0, Offset(centre, -4.0, 0.0));
    lesions.Other = m_Case->Prompt(0, Offset(centre, 4.0, 0.0));
    lesions.FocusedPoint = Offset(centre, -4.0, 0.0);
    lesions.OtherPoint = Offset(centre, 4.0, 0.0);
    lesions.Empty = Offset(centre, 0.0, 8.0);

    std::optional<mitk::Point3D> focusedProposal;
    if (focusedHasProposal)
      focusedProposal = lesions.FocusedPoint;
    m_Case->ApplyPropagation(0, { { lesions.Focused, focusedProposal }, { lesions.Other, lesions.OtherPoint } });
    m_Points->SetFocusedLesion(lesions.Focused);

    for (const auto& point : { lesions.FocusedPoint, lesions.OtherPoint, lesions.Empty })
    {
      CPPUNIT_ASSERT_MESSAGE("the point lies in the follow-up image", m_Case->GetImageNode(1)->GetData()->GetGeometry()->IsInside(point));
      CPPUNIT_ASSERT_MESSAGE("its display position maps back onto it", this->WorldAt(this->DisplayAt(point)).EuclideanDistanceTo(point) < 1e-3);

      const auto step = this->WorldAt(Offset(this->DisplayAt(point), 10.0, 0.0)).EuclideanDistanceTo(point);
      CPPUNIT_ASSERT_MESSAGE("a 10 px step is a short, real move", std::isfinite(step) && step > 1e-3 && step < 3.0);
    }

    return lesions;
  }

public:
  void setUp() override
  {
    static int argc = 0;
    m_App = new QCoreApplication(argc, nullptr);

    m_Helper = std::make_unique<mitk::RenderingTestHelper>(400, 300);
    auto a = MakeImageNode("TP A");
    auto b = MakeImageNode("TP B");
    m_Helper->AddNodeToStorage(a);
    m_Helper->AddNodeToStorage(b);
    m_Helper->SetViewDirection(mitk::AnatomicalPlane::Axial);
    m_Helper->Render();
    m_Renderer = mitk::BaseRenderer::GetInstance(m_Helper->GetVtkRenderWindow());

    m_Case = mitk::LongiTrack::Case::Create(m_Helper->GetDataStorage(), { a, b }, "patient");
    m_Points = std::make_unique<mitk::LongiTrack::PointSetInteraction>(m_Case.get());

    // The interactors take only events of renderers that show their node.
    for (const auto column : { Column::Baseline, Column::Followup })
      m_Points->GetNodes(column)[1]->SetVisibility(true, m_Renderer);
  }

  void tearDown() override
  {
    m_Points.reset();
    m_Case.reset();
    m_Helper.reset();
    m_Renderer = nullptr;
    delete m_App;
    m_App = nullptr;
  }

  void PointGesturesStayOffTheUndoStack()
  {
    m_Points->SetMode(Mode::Prompt);
    mitk::UndoController::GetCurrentUndoModel()->Clear();

    mitk::Point2D position;
    position[0] = m_Renderer->GetSizeX() / 2.0;
    position[1] = m_Renderer->GetSizeY() / 2.0;
    this->Click(Column::Baseline, position);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("the click prompted a lesion", std::size_t(1), m_Case->GetLesions().size());
    CPPUNIT_ASSERT_MESSAGE("the interactor registered no undo step", !HasUndoStep("Add point"));
  }

  void HoveringAPointKeepsTheFocusMarker()
  {
    const auto lesions = this->ProposeTwoLesions();
    CPPUNIT_ASSERT(this->IsMarked(Column::Followup, lesions.FocusedPoint));

    this->Hover(Column::Followup, this->DisplayAt(lesions.OtherPoint));
    this->Hover(Column::Followup, this->DisplayAt(lesions.Empty));

    CPPUNIT_ASSERT_MESSAGE("the focused lesion's point stays marked", this->IsMarked(Column::Followup, lesions.FocusedPoint));
    CPPUNIT_ASSERT(!this->IsMarked(Column::Followup, lesions.OtherPoint));
  }

  void DraggingAnotherLesionsPointKeepsDraggingIt()
  {
    const auto lesions = this->ProposeTwoLesions();

    const auto from = this->DisplayAt(lesions.OtherPoint);
    const auto end = Offset(from, 20.0, 0.0);
    this->SteppedDrag(Column::Followup, from, { Offset(from, 10.0, 0.0), end });

    CPPUNIT_ASSERT_MESSAGE("the focused lesion's point stays", lesions.FocusedPoint == m_Case->GetEntry(lesions.Focused, 1)->Point.value());
    CPPUNIT_ASSERT_MESSAGE("the dragged point follows the whole drag",
      m_Case->GetEntry(lesions.Other, 1)->Point.value().EuclideanDistanceTo(this->WorldAt(end)) < 1e-3);
  }

  void ADragWhileTheCaseIsBusyIsRefusedOnce()
  {
    const auto lesions = this->ProposeTwoLesions();

    int failures = 0;
    QObject::connect(m_Points.get(), &mitk::LongiTrack::PointSetInteraction::ActionFailed, [&failures]() { ++failures; });

    m_Case->SetBusy(true);
    const auto from = this->DisplayAt(lesions.FocusedPoint);
    this->SteppedDrag(Column::Followup, from, { Offset(from, 10.0, 0.0), Offset(from, 20.0, 0.0), Offset(from, 30.0, 0.0) });
    m_Case->SetBusy(false);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("a refused move ends the drag, so it is reported once", 1, failures);
    CPPUNIT_ASSERT(lesions.FocusedPoint == m_Case->GetEntry(lesions.Focused, 1)->Point.value());
  }

  /** Editable data yields to an armed tool (see mitk::ExclusiveInteraction): a stroke over a point paints. */
  void AnArmedToolTakesTheInputOverPoints()
  {
    const auto lesions = this->ProposeTwoLesions(false);
    auto tool = mitk::ExclusiveInteraction::Acquire([]() { return true; });

    const auto from = this->DisplayAt(lesions.OtherPoint);
    this->Hover(Column::Followup, from);
    CPPUNIT_ASSERT_MESSAGE("the press goes on to the tool", !this->Send(Column::Followup, mitk::MousePressEvent::New(m_Renderer, from,
      InteractionEvent::LeftMouseButton, InteractionEvent::NoKey, InteractionEvent::LeftMouseButton)));
    this->Send(Column::Followup, mitk::MouseMoveEvent::New(m_Renderer, Offset(from, 20.0, 0.0), InteractionEvent::LeftMouseButton, InteractionEvent::NoKey));
    this->Send(Column::Followup, mitk::MouseReleaseEvent::New(m_Renderer, Offset(from, 20.0, 0.0), InteractionEvent::NoButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    Pump();
    CPPUNIT_ASSERT_MESSAGE("the point stays", lesions.OtherPoint == m_Case->GetEntry(lesions.Other, 1)->Point.value());

    const auto empty = this->DisplayAt(lesions.Empty);
    this->Hover(Column::Followup, empty, InteractionEvent::ShiftKey);
    CPPUNIT_ASSERT_MESSAGE("the Shift press goes on to the tool", !this->Send(Column::Followup, mitk::MousePressEvent::New(m_Renderer, empty,
      InteractionEvent::LeftMouseButton, InteractionEvent::ShiftKey, InteractionEvent::LeftMouseButton)));
    this->Send(Column::Followup, mitk::MouseReleaseEvent::New(m_Renderer, empty, InteractionEvent::NoButton, InteractionEvent::ShiftKey,
      InteractionEvent::LeftMouseButton));
    Pump();
    CPPUNIT_ASSERT_MESSAGE("the focused lesion gets no point", !m_Case->GetEntry(lesions.Focused, 1)->Point.has_value());

    tool.Reset();
    const auto end = Offset(from, 20.0, 0.0);
    this->SteppedDrag(Column::Followup, from, { Offset(from, 10.0, 0.0), end });
    CPPUNIT_ASSERT_MESSAGE("the points take input again once the tool is switched off",
      m_Case->GetEntry(lesions.Other, 1)->Point.value().EuclideanDistanceTo(this->WorldAt(end)) < 1e-3);
  }

  /** A tool armed by key while the pointer rests on a point: the point is selected already. */
  void AToolArmedOverAHoveredPointTakesThePress()
  {
    const auto lesions = this->ProposeTwoLesions();
    m_Points->SetFocusedLesion(std::nullopt);

    const auto from = this->DisplayAt(lesions.OtherPoint);
    this->Hover(Column::Followup, from);
    auto tool = mitk::ExclusiveInteraction::Acquire([]() { return true; });

    CPPUNIT_ASSERT_MESSAGE("the press goes on to the tool", !this->Send(Column::Followup, mitk::MousePressEvent::New(m_Renderer, from,
      InteractionEvent::LeftMouseButton, InteractionEvent::NoKey, InteractionEvent::LeftMouseButton)));
    this->Send(Column::Followup, mitk::MouseMoveEvent::New(m_Renderer, Offset(from, 20.0, 0.0), InteractionEvent::LeftMouseButton, InteractionEvent::NoKey));
    this->Send(Column::Followup, mitk::MouseReleaseEvent::New(m_Renderer, Offset(from, 20.0, 0.0), InteractionEvent::NoButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    Pump();
    CPPUNIT_ASSERT_MESSAGE("the point stays", lesions.OtherPoint == m_Case->GetEntry(lesions.Other, 1)->Point.value());
  }

  /** A tool armed by key over a hovered point and switched off by key, as a mask decision does, after the pointer
   *  left the point: no pointer event tells the point it was left. */
  void APressAfterAKeyDisarmedToolLeavesTheLeftPoint()
  {
    const auto lesions = this->ProposeTwoLesions();
    m_Points->SetFocusedLesion(std::nullopt);

    this->Hover(Column::Followup, this->DisplayAt(lesions.OtherPoint));
    auto tool = mitk::ExclusiveInteraction::Acquire([]() { return true; });

    const auto empty = this->DisplayAt(lesions.Empty);
    this->Hover(Column::Followup, empty);
    tool.Reset();

    CPPUNIT_ASSERT_MESSAGE("the press goes on to the display", !this->Send(Column::Followup, mitk::MousePressEvent::New(m_Renderer,
      empty, InteractionEvent::LeftMouseButton, InteractionEvent::NoKey, InteractionEvent::LeftMouseButton)));
    this->Send(Column::Followup, mitk::MouseMoveEvent::New(m_Renderer, Offset(empty, 20.0, 0.0), InteractionEvent::LeftMouseButton, InteractionEvent::NoKey));
    this->Send(Column::Followup, mitk::MouseReleaseEvent::New(m_Renderer, Offset(empty, 20.0, 0.0), InteractionEvent::NoButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    Pump();
    CPPUNIT_ASSERT_MESSAGE("the point the pointer left stays", lesions.OtherPoint == m_Case->GetEntry(lesions.Other, 1)->Point.value());
    CPPUNIT_ASSERT(!this->IsMarked(Column::Followup, lesions.OtherPoint));
  }

  void ShiftClickAwayFromAHoveredPointSetsThePoint()
  {
    const auto lesions = this->ProposeTwoLesions(false);
    const auto target = this->DisplayAt(lesions.FocusedPoint);

    // Shift is pressed only after the pointer has left the other lesion's point.
    this->Hover(Column::Followup, this->DisplayAt(lesions.OtherPoint));
    this->Hover(Column::Followup, target, InteractionEvent::ShiftKey);
    this->Click(Column::Followup, target, InteractionEvent::ShiftKey);

    const auto entry = m_Case->GetEntry(lesions.Focused, 1).value();
    CPPUNIT_ASSERT_MESSAGE("the Shift+click sets the focused lesion's point", entry.Point.has_value());
    CPPUNIT_ASSERT(entry.Point->EuclideanDistanceTo(this->WorldAt(target)) < 1e-3);
    CPPUNIT_ASSERT(lesions.OtherPoint == m_Case->GetEntry(lesions.Other, 1)->Point.value());
  }

  void ShiftDragFromAPointReachedWithShiftMovesIt()
  {
    const auto lesions = this->ProposeTwoLesions(false);

    // Shift is held before the pointer reaches the other lesion's point.
    this->Hover(Column::Followup, this->DisplayAt(lesions.Empty));
    const auto from = this->DisplayAt(lesions.OtherPoint);
    const auto to = Offset(from, 0.0, -10.0);
    this->Drag(Column::Followup, from, to, InteractionEvent::ShiftKey);

    CPPUNIT_ASSERT_MESSAGE("the Shift-drag moves the point it starts on",
      m_Case->GetEntry(lesions.Other, 1)->Point.value().EuclideanDistanceTo(this->WorldAt(to)) < 1e-3);
    CPPUNIT_ASSERT_MESSAGE("and sets no point", !m_Case->GetEntry(lesions.Focused, 1)->Point.has_value());
  }

  void ADragReleasedWithShiftHeldEnds()
  {
    const auto lesions = this->ProposeTwoLesions();

    // Without an editable focus, the follow-up's points can only be dragged.
    m_Points->SetFocusedLesion(std::nullopt);

    const auto from = this->DisplayAt(lesions.OtherPoint);
    const auto to = Offset(from, 20.0, 0.0);
    this->DragReleasingWithShift(Column::Followup, from, Offset(from, 10.0, 0.0), to);
    CPPUNIT_ASSERT_MESSAGE("the move with Shift held counts",
      m_Case->GetEntry(lesions.Other, 1)->Point.value().EuclideanDistanceTo(this->WorldAt(to)) < 1e-3);

    // A later plain drag elsewhere, as of the crosshair, leaves the point alone.
    const auto empty = this->DisplayAt(lesions.Empty);
    this->SteppedDrag(Column::Followup, empty, { Offset(empty, 10.0, 0.0) });
    CPPUNIT_ASSERT_MESSAGE("the release with Shift held ended the drag",
      m_Case->GetEntry(lesions.Other, 1)->Point.value().EuclideanDistanceTo(this->WorldAt(to)) < 1e-3);
  }

  void APromptModeDragReleasedWithShiftHeldEnds()
  {
    const auto lesions = this->ProposeTwoLesions();
    m_Case->Unlock(lesions.Other, 0);
    m_Points->SetMode(Mode::Prompt);

    const auto from = this->DisplayAt(lesions.OtherPoint);
    this->DragReleasingWithShift(Column::Baseline, from, Offset(from, 10.0, 0.0), Offset(from, 20.0, 0.0));
    this->Click(Column::Baseline, this->DisplayAt(lesions.Empty));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("the click after the drag prompts a lesion", std::size_t(3), m_Case->GetLesions().size());
  }

  void ShiftMovingOffAPointUnselectsIt()
  {
    const auto lesions = this->ProposeTwoLesions();
    m_Points->SetFocusedLesion(std::nullopt);

    const auto empty = this->DisplayAt(lesions.Empty);
    this->Hover(Column::Followup, this->DisplayAt(lesions.OtherPoint));
    this->Hover(Column::Followup, empty, InteractionEvent::ShiftKey);

    // Shift is let go, and a plain press and drag follow without a move before them.
    this->Send(Column::Followup, mitk::MousePressEvent::New(m_Renderer, empty, InteractionEvent::LeftMouseButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    this->Send(Column::Followup, mitk::MouseMoveEvent::New(m_Renderer, Offset(empty, 10.0, 0.0), InteractionEvent::LeftMouseButton,
      InteractionEvent::NoKey));
    this->Send(Column::Followup, mitk::MouseReleaseEvent::New(m_Renderer, Offset(empty, 10.0, 0.0), InteractionEvent::NoButton,
      InteractionEvent::NoKey, InteractionEvent::LeftMouseButton));
    Pump();

    CPPUNIT_ASSERT_MESSAGE("the point the pointer left stays", lesions.OtherPoint == m_Case->GetEntry(lesions.Other, 1)->Point.value());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackPointGesture)
