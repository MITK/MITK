/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkLongiTrackDecisionPlates.h>
#include <mitkLongiTrackDisplay.h>

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkImageGenerator.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QShortcut>
#include <QWindow>

namespace
{
  using mitk::LongiTrack::CellRole;
  using mitk::LongiTrack::Column;
  using mitk::LongiTrack::LesionAction;
  using Form = QmitkLongiTrackDecisionPlate::Form;

  const QString WidgetName = "org.mitk.editors.longitrack";

  // Longer than the disarm after a lesion change.
  constexpr int Armed = 500;

  void Pump(int milliseconds = 50)
  {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
      QApplication::processEvents(QEventLoop::AllEvents, 10);
  }

  void SendMouse(QWidget* widget, QEvent::Type type, const QPoint& position, Qt::MouseButton button, Qt::MouseButtons buttons)
  {
    QMouseEvent event(type, QPointF(position), QPointF(widget->mapToGlobal(position)), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
  }

  void Click(QWidget* widget, const QPoint& position)
  {
    SendMouse(widget, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton);
    SendMouse(widget, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton);
    Pump();
  }

  void SendShift(QWidget* widget, QEvent::Type type)
  {
    QKeyEvent event(type, Qt::Key_Shift, QEvent::KeyPress == type ? Qt::ShiftModifier : Qt::NoModifier);
    QApplication::sendEvent(widget->window()->windowHandle(), &event);
    Pump();
  }

  /** Counts the presses that reach a widget. */
  class PressCounter : public QObject
  {
  public:
    int Presses = 0;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
      if (QEvent::MouseButtonPress == event->type())
        ++Presses;
      return QObject::eventFilter(watched, event);
    }
  };

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(32, 32, 16, 1.0f, 1.0f, 2.0f));
    storage->Add(node);
    return node;
  }
}

/** Where the tracking display shows the decision plate, what reaches it, and its keys.
 *
 * The renderers have no size under the minimal platform, so these tests
 * use the plate without an anchor, which docks in the window's corner. Its
 * placement beside a point is covered by mitkLongiTrackWindowAnchorTest. */
class QmitkLongiTrackDecisionPlatesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkLongiTrackDecisionPlatesTestSuite);
  MITK_TEST(PlateShowsInTheAxialCellOfTheDecisionsColumn);
  MITK_TEST(AClickOnThePlateNeverReachesTheRenderWindow);
  MITK_TEST(ADoubleClickDecidesOnce);
  MITK_TEST(ClicksRightAfterALesionChangeDoNothing);
  MITK_TEST(ShiftGhostsThePlateUntilItIsReleased);
  MITK_TEST(ANarrowWindowGetsTheCompactPlate);
  MITK_TEST(ANewLayoutGetsANewPlate);
  MITK_TEST(KeysActExactlyWhileTheFocusIsInAScope);
  MITK_TEST(NoDecisionRemovesThePlate);
  MITK_TEST(APointDragGhostsThePlateUntilTheRelease);
  MITK_TEST(OtherDragsHideThePlate);
  MITK_TEST(ALongNoteWrapsInsteadOfWideningThePlate);
  CPPUNIT_TEST_SUITE_END();

  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<QmitkMxNMultiWidget> m_Widget;
  std::unique_ptr<QmitkLongiTrackDecisionPlates> m_Plates;
  std::vector<std::pair<LesionAction, std::size_t>> m_Triggered;
  QFont m_ApplicationFont;

  static QmitkLongiTrackDecisionPlates::Decision MakeDecision(const QString& lesion = "L1")
  {
    QmitkLongiTrackDecisionPlates::Decision decision;
    decision.Column = Column::Followup;
    decision.Timepoint = 1;
    decision.Lesion = lesion;
    decision.Color = Qt::red;
    decision.Title = lesion + " follow-up (TP2)";
    decision.Options = { { LesionAction::Accept, "Accept", QKeySequence(Qt::Key_A) }, { LesionAction::Absent, "Absent", QKeySequence(Qt::Key_Q) } };
    decision.Note = "Shift+click the lesion to set its point";
    return decision;
  }

  QmitkRenderWindowWidget* Cell(Column column, CellRole role) const
  {
    return m_Widget->GetRenderWindowWidget(mitk::LongiTrack::GetTrackingWindowId(WidgetName, column, role)).get();
  }

  QmitkRenderWindow* RenderWindow(Column column, CellRole role) const
  {
    return this->Cell(column, role)->GetRenderWindow();
  }

  void Resize(int width, int height)
  {
    m_Widget->resize(width, height);
    Pump(200);
  }

  /** Presses in the window and moves with the button held, without releasing. */
  void StartDrag(QWidget* window)
  {
    const QPoint start(window->width() / 2, window->height() / 2);
    SendMouse(window, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    SendMouse(window, QEvent::MouseMove, start + QPoint(10, 5), Qt::NoButton, Qt::LeftButton);
  }

  void EndDrag(QWidget* window)
  {
    SendMouse(window, QEvent::MouseButtonRelease, QPoint(window->width() / 2 + 10, window->height() / 2 + 5), Qt::LeftButton, Qt::NoButton);
    Pump();
  }

public:
  void setUp() override
  {
    EnsureQApplication();
    m_Storage = mitk::StandaloneDataStorage::New();
    AddImage(m_Storage, "TP A");

    // The minimal platform draws every glyph as a box as wide as the font's
    // pixel size; a small font gives the plate about its size in the Workbench.
    m_ApplicationFont = QApplication::font();
    QFont font = m_ApplicationFont;
    font.setPixelSize(6);
    QApplication::setFont(font);

    m_Widget = std::make_unique<QmitkMxNMultiWidget>(nullptr, Qt::WindowFlags(), WidgetName);
    m_Widget->SetDataStorage(m_Storage);
    m_Widget->InitializeMultiWidget();
    m_Widget->ApplyLayout(mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString()));
    m_Widget->resize(800, 600);
    m_Widget->show();
    Pump();

    m_Plates = std::make_unique<QmitkLongiTrackDecisionPlates>(m_Widget.get(), std::vector<QWidget*>{ m_Widget.get() });
    m_Triggered.clear();
    QObject::connect(m_Plates.get(), &QmitkLongiTrackDecisionPlates::ActionTriggered, [this](LesionAction action, std::size_t timepoint)
      {
        m_Triggered.emplace_back(action, timepoint);
      });
  }

  void tearDown() override
  {
    m_Plates.reset();
    m_Widget.reset();
    m_Storage = nullptr;
    QApplication::setFont(m_ApplicationFont);
  }

  void PlateShowsInTheAxialCellOfTheDecisionsColumn()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);

    auto* shown = m_Plates->GetShownPlate();
    CPPUNIT_ASSERT(nullptr != shown);
    CPPUNIT_ASSERT(this->RenderWindow(Column::Followup, CellRole::Primary) == shown->parentWidget());
    CPPUNIT_ASSERT(Form::Panel == shown->GetForm());
    CPPUNIT_ASSERT(shown->isVisible());
    CPPUNIT_ASSERT_MESSAGE("the plate keeps clear of the window's edges", shown->x() > 0 && shown->y() > 0);
  }

  void AClickOnThePlateNeverReachesTheRenderWindow()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);

    PressCounter counter;
    auto* renderWindow = this->RenderWindow(Column::Followup, CellRole::Primary);
    renderWindow->installEventFilter(&counter);

    auto* plate = m_Plates->GetShownPlate();
    Click(plate, plate->GetOptionRect(1).center());
    Click(plate, QPoint(2, 2));
    renderWindow->removeEventFilter(&counter);

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Triggered.size());
    CPPUNIT_ASSERT(LesionAction::Absent == m_Triggered.front().first);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Triggered.front().second);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("also a click beside the options stays on the plate", 0, counter.Presses);
  }

  void ADoubleClickDecidesOnce()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);

    auto* plate = m_Plates->GetShownPlate();
    const auto position = plate->GetOptionRect(0).center();
    SendMouse(plate, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton);
    SendMouse(plate, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton);
    SendMouse(plate, QEvent::MouseButtonDblClick, position, Qt::LeftButton, Qt::LeftButton);
    SendMouse(plate, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton);
    Pump();

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Triggered.size());
  }

  void ClicksRightAfterALesionChangeDoNothing()
  {
    m_Plates->SetDecision(MakeDecision("L1"));
    Pump(Armed);

    m_Plates->SetDecision(MakeDecision("L2"));
    Pump();
    auto* plate = m_Plates->GetShownPlate();
    Click(plate, plate->GetOptionRect(0).center());
    CPPUNIT_ASSERT_MESSAGE("the next lesion's plate is disarmed at first", m_Triggered.empty());

    Pump(Armed);
    Click(plate, plate->GetOptionRect(0).center());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Triggered.size());

    m_Plates->SetDecision(MakeDecision("L2"));
    Pump();
    Click(plate, plate->GetOptionRect(0).center());
    CPPUNIT_ASSERT_MESSAGE("the same lesion again does not disarm", 2 == m_Triggered.size());
  }

  void ShiftGhostsThePlateUntilItIsReleased()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    auto* plate = m_Plates->GetShownPlate();

    SendShift(m_Widget.get(), QEvent::KeyPress);
    CPPUNIT_ASSERT(plate->IsGhosted());
    CPPUNIT_ASSERT_MESSAGE("a Shift+click must land in the image", plate->testAttribute(Qt::WA_TransparentForMouseEvents));
    CPPUNIT_ASSERT(plate->isVisible());

    SendShift(m_Widget.get(), QEvent::KeyRelease);
    CPPUNIT_ASSERT(!plate->IsGhosted());
    CPPUNIT_ASSERT(!plate->testAttribute(Qt::WA_TransparentForMouseEvents));

    m_Plates->SetGhostOpacity(0.0);
    SendShift(m_Widget.get(), QEvent::KeyPress);
    CPPUNIT_ASSERT_MESSAGE("opacity 0 hides it", !plate->isVisible());
    SendShift(m_Widget.get(), QEvent::KeyRelease);
    CPPUNIT_ASSERT(plate->isVisible());
  }

  void ANarrowWindowGetsTheCompactPlate()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    CPPUNIT_ASSERT(Form::Panel == m_Plates->GetShownPlate()->GetForm());

    // Narrowed until the panel no longer fits; the row of keys and glyphs, which is narrower, still does.
    QmitkLongiTrackDecisionPlate* plate = nullptr;
    for (int width = 760; width >= 200; width -= 20)
    {
      this->Resize(width, 600);
      Pump(100);
      plate = m_Plates->GetShownPlate();
      if (nullptr == plate || Form::Panel != plate->GetForm())
        break;
    }

    CPPUNIT_ASSERT(nullptr != plate);
    CPPUNIT_ASSERT(Form::Compact == plate->GetForm());
    CPPUNIT_ASSERT(plate->isVisible());

    Click(plate, plate->GetOptionRect(1).center());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Triggered.size());
    CPPUNIT_ASSERT(LesionAction::Absent == m_Triggered.front().first);
  }

  void ANewLayoutGetsANewPlate()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    QPointer<QmitkLongiTrackDecisionPlate> before = m_Plates->GetShownPlate();

    m_Widget->ApplyLayout(mitk::LongiTrack::CreateTrackingLayout(WidgetName.toStdString()));
    Pump(Armed);

    CPPUNIT_ASSERT(before.isNull());
    auto* shown = m_Plates->GetShownPlate();
    CPPUNIT_ASSERT(nullptr != shown);
    CPPUNIT_ASSERT(this->RenderWindow(Column::Followup, CellRole::Primary) == shown->parentWidget());
    CPPUNIT_ASSERT(shown->isVisible());
  }

  void KeysActExactlyWhileTheFocusIsInAScope()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    const auto shortcuts = [this]() { return m_Widget->findChildren<QShortcut*>(); };

    // The minimal platform gives the focus only within the active window, which is the one shown last.
    auto* renderWindow = this->RenderWindow(Column::Followup, CellRole::Primary);
    renderWindow->setFocus();
    Pump();
    CPPUNIT_ASSERT(renderWindow == QApplication::focusWidget());

    CPPUNIT_ASSERT(m_Plates->AreKeysActive());
    CPPUNIT_ASSERT(m_Plates->GetShownPlate()->AreKeysActive());
    const auto enabled = shortcuts();
    CPPUNIT_ASSERT(std::any_of(enabled.begin(), enabled.end(), [](const QShortcut* shortcut)
      {
        return shortcut->isEnabled() && QKeySequence(Qt::Key_A) == shortcut->key() && !shortcut->autoRepeat();
      }));

    QWidget outside;
    outside.setFocusPolicy(Qt::StrongFocus);
    outside.show();
    outside.setFocus();
    Pump();
    CPPUNIT_ASSERT(&outside == QApplication::focusWidget());
    CPPUNIT_ASSERT(!m_Plates->AreKeysActive());
    CPPUNIT_ASSERT(!m_Plates->GetShownPlate()->AreKeysActive());
    const auto disabled = shortcuts();
    CPPUNIT_ASSERT_MESSAGE("the option keys are off; the display's own shortcuts stay as they are",
      std::none_of(disabled.begin(), disabled.end(), [](const QShortcut* shortcut)
        {
          return shortcut->isEnabled() && (QKeySequence(Qt::Key_A) == shortcut->key() || QKeySequence(Qt::Key_Q) == shortcut->key());
        }));
  }

  void NoDecisionRemovesThePlate()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    QPointer<QmitkLongiTrackDecisionPlate> plate = m_Plates->GetShownPlate();

    m_Plates->SetDecision(std::nullopt);
    Pump();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    CPPUNIT_ASSERT(nullptr == m_Plates->GetShownPlate());
    CPPUNIT_ASSERT(plate.isNull());
    CPPUNIT_ASSERT(!m_Plates->AreKeysActive());
  }

  void APointDragGhostsThePlateUntilTheRelease()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    auto* plate = m_Plates->GetShownPlate();
    auto* window = this->RenderWindow(Column::Followup, CellRole::Primary);

    this->StartDrag(window);
    m_Plates->NotePointDrag();
    CPPUNIT_ASSERT_MESSAGE("the decision stays at hand while the point moves", plate->isVisible());
    CPPUNIT_ASSERT(plate->IsGhosted());
    CPPUNIT_ASSERT(plate->testAttribute(Qt::WA_TransparentForMouseEvents));

    this->EndDrag(window);
    CPPUNIT_ASSERT(plate->isVisible());
    CPPUNIT_ASSERT(!plate->IsGhosted());
    CPPUNIT_ASSERT(!plate->testAttribute(Qt::WA_TransparentForMouseEvents));
  }

  void OtherDragsHideThePlate()
  {
    m_Plates->SetDecision(MakeDecision());
    Pump(Armed);
    auto* plate = m_Plates->GetShownPlate();
    auto* window = this->RenderWindow(Column::Followup, CellRole::Primary);

    this->StartDrag(window);
    CPPUNIT_ASSERT_MESSAGE("panning, zooming or windowing", !plate->isVisible());

    this->EndDrag(window);
    CPPUNIT_ASSERT(plate->isVisible());

    m_Plates->NotePointDrag();
    CPPUNIT_ASSERT_MESSAGE("a point moved without a drag in this window changes nothing", !plate->IsGhosted());
  }

  void ALongNoteWrapsInsteadOfWideningThePlate()
  {
    auto decision = MakeDecision();
    decision.Note = "Short";
    m_Plates->SetDecision(decision);
    Pump(Armed);
    const auto shortNote = m_Plates->GetShownPlate()->size();

    decision.Note = "Correct it in the Segmentation view and accept it once the mask is right\nEdited by hand";
    m_Plates->SetDecision(decision);
    Pump(Armed);
    const auto longNote = m_Plates->GetShownPlate()->size();

    CPPUNIT_ASSERT_EQUAL(shortNote.width(), longNote.width());
    CPPUNIT_ASSERT(longNote.height() > shortNote.height());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkLongiTrackDecisionPlates)
