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
  CPPUNIT_TEST_SUITE_END();

  QCoreApplication* m_App = nullptr;
  std::unique_ptr<mitk::RenderingTestHelper> m_Helper;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::unique_ptr<mitk::LongiTrack::PointSetInteraction> m_Points;
  mitk::BaseRenderer* m_Renderer = nullptr;

  void Send(Column column, InteractionEvent* event)
  {
    auto* editable = m_Points->GetNodes(column)[1];
    editable->GetDataInteractor()->HandleEvent(event, editable);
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
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackPointGesture)
