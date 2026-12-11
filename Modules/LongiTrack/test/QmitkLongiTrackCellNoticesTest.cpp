/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkLongiTrackCellNotices.h>
#include <QmitkLongiTrackDecisionPlates.h>
#include <mitkLongiTrackDisplay.h>

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>

#include <mitkImageGenerator.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QElapsedTimer>
#include <QScopeGuard>

#include <algorithm>

namespace
{
  using WindowNotice = QmitkLongiTrackCellNotices::WindowNotice;

  const QString WidgetName = "org.mitk.editors.longitrack.exploration";
  constexpr std::size_t NumberOfTimepoints = 3;

  void Pump(int milliseconds = 50)
  {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
      QApplication::processEvents(QEventLoop::AllEvents, 10);
  }

  QString WindowId(std::size_t timepoint)
  {
    return mitk::LongiTrack::GetExplorationWindowId(WidgetName, timepoint);
  }

  WindowNotice Notice(std::size_t timepoint, const QString& text, bool veiled = false)
  {
    return { WindowId(timepoint), text, Qt::red, veiled };
  }
}

/** Which windows of a display show a notice or a veil, where, and what reaches the render window through them.
 *
 * The renderers have no size under the minimal platform, but the widgets'
 * geometry and Qt's hit test work. */
class QmitkLongiTrackCellNoticesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkLongiTrackCellNoticesTestSuite);
  MITK_TEST(NoticesStandOnlyInTheirWindows);
  MITK_TEST(VeilOnlyWhereAsked);
  MITK_TEST(MouseInputReachesTheRenderWindow);
  MITK_TEST(TheNoticeStandsWhereADockedPlateStands);
  MITK_TEST(ANewLayoutGetsNewNotices);
  MITK_TEST(UnchangedNoticesChangeNothing);
  MITK_TEST(TheBoxFitsTheStyleSheetsFont);
  MITK_TEST(ANoticeWithoutColourHasNoSwatch);
  CPPUNIT_TEST_SUITE_END();

  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<QmitkMxNMultiWidget> m_Widget;
  std::unique_ptr<QmitkLongiTrackCellNotices> m_Notices;
  QFont m_ApplicationFont;

  QmitkRenderWindow* RenderWindow(const QString& windowId) const
  {
    auto* renderWindow = m_Widget->GetRenderWindow(windowId);
    CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + " exists", nullptr != renderWindow);
    return renderWindow;
  }

  /** The notice widget of the window, which must exist and stand in it. */
  QmitkLongiTrackCellNotice* ShownNotice(const QString& windowId) const
  {
    auto* notice = m_Notices->GetNoticeWidget(windowId);
    CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + " has a notice", nullptr != notice);
    CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + ": in its render window", this->RenderWindow(windowId) == notice->parentWidget());
    CPPUNIT_ASSERT_MESSAGE(windowId.toStdString() + ": visible", notice->isVisible());
    return notice;
  }

  /** Whether some notice widget is visible in the window, whether the controller still knows it or not. */
  bool ShowsANotice(const QString& windowId) const
  {
    const auto children = this->RenderWindow(windowId)->findChildren<QmitkLongiTrackCellNotice*>();
    return std::any_of(children.begin(), children.end(), [](const QmitkLongiTrackCellNotice* notice) { return notice->isVisible(); });
  }

public:
  void setUp() override
  {
    EnsureQApplication();
    m_Storage = mitk::StandaloneDataStorage::New();

    auto node = mitk::DataNode::New();
    node->SetName("TP A");
    node->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(32, 32, 16, 1.0f, 1.0f, 2.0f));
    m_Storage->Add(node);

    // The minimal platform draws every glyph as a box as wide as the font's
    // pixel size; a small font gives the notice about its size in the Workbench.
    m_ApplicationFont = QApplication::font();
    QFont font = m_ApplicationFont;
    font.setPixelSize(6);
    QApplication::setFont(font);

    m_Widget = std::make_unique<QmitkMxNMultiWidget>(nullptr, Qt::WindowFlags(), WidgetName);
    m_Widget->SetDataStorage(m_Storage);
    m_Widget->InitializeMultiWidget();
    m_Widget->ApplyLayout(mitk::LongiTrack::CreateExplorationLayout(WidgetName.toStdString(), NumberOfTimepoints));
    m_Widget->resize(800, 600);
    m_Widget->show();
    Pump();

    m_Notices = std::make_unique<QmitkLongiTrackCellNotices>(m_Widget.get());
  }

  void tearDown() override
  {
    m_Notices.reset();
    m_Widget.reset();
    m_Storage = nullptr;
    QApplication::setFont(m_ApplicationFont);
  }

  void NoticesStandOnlyInTheirWindows()
  {
    m_Notices->SetNotices({ Notice(0, "L1 starts on TP2"), Notice(1, "L1 not propagated to TP2 yet") });
    Pump();

    for (const std::size_t timepoint : { 0, 1 })
      CPPUNIT_ASSERT_MESSAGE("shows its text", !this->ShownNotice(WindowId(timepoint))->GetNoticeRect().isEmpty());

    CPPUNIT_ASSERT(nullptr == m_Notices->GetNoticeWidget(WindowId(2)));
    CPPUNIT_ASSERT_MESSAGE("a window without notice shows none", !this->ShowsANotice(WindowId(2)));

    m_Notices->SetNotices({});
    Pump();

    for (std::size_t timepoint = 0; timepoint < NumberOfTimepoints; ++timepoint)
      CPPUNIT_ASSERT_MESSAGE("an empty list clears the display", !this->ShowsANotice(WindowId(timepoint)));
  }

  void VeilOnlyWhereAsked()
  {
    m_Notices->SetNotices({ Notice(0, "L1 starts on TP2", true), Notice(1, "L1 not propagated to TP2 yet") });
    Pump();

    const auto* veiled = this->ShownNotice(WindowId(0));
    CPPUNIT_ASSERT(veiled->IsVeiled());
    CPPUNIT_ASSERT_MESSAGE("the veil covers the window", this->RenderWindow(WindowId(0))->rect() == veiled->geometry());

    const auto* plain = this->ShownNotice(WindowId(1));
    CPPUNIT_ASSERT(!plain->IsVeiled());
    CPPUNIT_ASSERT_MESSAGE("without veil, only the notice's box", plain->GetNoticeRect() == plain->geometry());
    CPPUNIT_ASSERT(this->RenderWindow(WindowId(1))->rect() != plain->geometry());

    m_Widget->resize(1000, 700);
    Pump(200);
    CPPUNIT_ASSERT_MESSAGE("the veil follows the window's size", this->RenderWindow(WindowId(0))->rect() == veiled->geometry());
  }

  void MouseInputReachesTheRenderWindow()
  {
    m_Notices->SetNotices({ Notice(0, "L1 starts on TP2", true), Notice(1, "L1 not propagated to TP2 yet") });
    Pump();

    // childAt() skips hidden widgets and those transparent for mouse events,
    // so the probes count only for a visible widget over them.
    for (const std::size_t timepoint : { 0, 1 })
    {
      const auto* renderWindow = this->RenderWindow(WindowId(timepoint));
      const auto* notice = this->ShownNotice(WindowId(timepoint));
      CPPUNIT_ASSERT(notice->testAttribute(Qt::WA_TransparentForMouseEvents));
      CPPUNIT_ASSERT(Qt::NoFocus == notice->focusPolicy());

      std::vector<QPoint> probes = { notice->GetNoticeRect().center() };
      if (notice->IsVeiled())
        probes.push_back(QPoint(renderWindow->width() / 2, renderWindow->height() / 2));

      for (const auto& probe : probes)
      {
        CPPUNIT_ASSERT_MESSAGE("the widget lies over the probe", notice->geometry().contains(probe));
        CPPUNIT_ASSERT_MESSAGE("and the hit test passes it", notice != renderWindow->childAt(probe));
      }
    }
  }

  void TheNoticeStandsWhereADockedPlateStands()
  {
    const QString trackingName = "org.mitk.editors.longitrack";
    m_Notices.reset();
    m_Widget.reset();

    m_Widget = std::make_unique<QmitkMxNMultiWidget>(nullptr, Qt::WindowFlags(), trackingName);
    m_Widget->SetDataStorage(m_Storage);
    m_Widget->InitializeMultiWidget();
    m_Widget->ApplyLayout(mitk::LongiTrack::CreateTrackingLayout(trackingName.toStdString()));
    m_Widget->resize(800, 600);
    m_Widget->show();
    Pump();
    m_Notices = std::make_unique<QmitkLongiTrackCellNotices>(m_Widget.get());

    QmitkLongiTrackDecisionPlates plates(m_Widget.get(), { m_Widget.get() });
    QmitkLongiTrackDecisionPlates::Decision decision;
    decision.Column = mitk::LongiTrack::Column::Followup;
    decision.Timepoint = 1;
    decision.Lesion = "L1";
    decision.Color = Qt::red;
    decision.Title = "L1 follow-up (TP2)";
    decision.Options = { { mitk::LongiTrack::LesionAction::Accept, "Accept", QKeySequence(Qt::Key_A) } };
    plates.SetDecision(decision);

    const auto primary = mitk::LongiTrack::GetTrackingWindowId(trackingName, mitk::LongiTrack::Column::Followup,
      mitk::LongiTrack::CellRole::Primary);
    m_Notices->SetNotices({ { primary, "L1 has no point on TP2: shown at TP1's position", Qt::red, false } });
    Pump(200);

    auto* plate = plates.GetShownPlate();
    CPPUNIT_ASSERT(nullptr != plate);
    CPPUNIT_ASSERT(QmitkLongiTrackDecisionPlate::Form::Panel == plate->GetForm());
    const auto noticeCorner = this->ShownNotice(primary)->GetNoticeRect().topLeft();
    CPPUNIT_ASSERT_MESSAGE("plate at " + std::to_string(plate->x()) + "," + std::to_string(plate->y()) + ", notice at " +
      std::to_string(noticeCorner.x()) + "," + std::to_string(noticeCorner.y()), plate->pos() == noticeCorner);
  }

  void ANewLayoutGetsNewNotices()
  {
    m_Notices->SetNotices({ Notice(0, "L1 starts on TP2", true), Notice(1, "L1 not propagated to TP2 yet"),
      Notice(2, "L1 not propagated to TP3 yet") });
    Pump();
    QPointer<QmitkLongiTrackCellNotice> before = this->ShownNotice(WindowId(0));

    m_Widget->ApplyLayout(mitk::LongiTrack::CreateExplorationLayout(WidgetName.toStdString(), NumberOfTimepoints));
    Pump(200);

    CPPUNIT_ASSERT_MESSAGE("the old cell's notice is gone", before.isNull());
    for (std::size_t timepoint = 0; timepoint < NumberOfTimepoints; ++timepoint)
      CPPUNIT_ASSERT_MESSAGE("shows its text", !this->ShownNotice(WindowId(timepoint))->GetNoticeRect().isEmpty());

    CPPUNIT_ASSERT(this->ShownNotice(WindowId(0))->IsVeiled());
  }

  void UnchangedNoticesChangeNothing()
  {
    const std::vector<WindowNotice> notices = { Notice(0, "L1 starts on TP2", true), Notice(1, "L1 not propagated") };
    m_Notices->SetNotices(notices);
    Pump();

    std::vector<QmitkLongiTrackCellNotice*> before;
    std::vector<QRect> geometries;
    for (const std::size_t timepoint : { 0, 1 })
    {
      before.push_back(this->ShownNotice(WindowId(timepoint)));
      geometries.push_back(before.back()->geometry());
    }

    m_Notices->SetNotices(notices);
    Pump();

    for (const std::size_t timepoint : { 0, 1 })
    {
      CPPUNIT_ASSERT_MESSAGE("the same widget", before[timepoint] == this->ShownNotice(WindowId(timepoint)));
      CPPUNIT_ASSERT_MESSAGE("at the same place", geometries[timepoint] == before[timepoint]->geometry());
    }

    const auto box = before[1]->GetNoticeRect();
    m_Notices->SetNotices({ notices[0], Notice(1, "L1 has no point on TP2: shown at TP1's position") });
    Pump();
    CPPUNIT_ASSERT_MESSAGE("a changed text changes the box", box != this->ShownNotice(WindowId(1))->GetNoticeRect());
  }

  void TheBoxFitsTheStyleSheetsFont()
  {
    // As the Workbench sets its font: a widget gets it only once it is polished, after it was created.
    const auto sheet = qApp->styleSheet();
    const auto restore = qScopeGuard([&sheet]() { qApp->setStyleSheet(sheet); });
    qApp->setStyleSheet("* { font-size: 12px; }");
    Pump();

    const QString text = "L1 on TP2";
    m_Notices->SetNotices({ Notice(1, text) });
    Pump();

    const auto* notice = this->ShownNotice(WindowId(1));
    const auto box = notice->GetNoticeRect();
    CPPUNIT_ASSERT_MESSAGE("the box holds the text in the polished font",
      box.width() > notice->fontMetrics().horizontalAdvance(text));
    CPPUNIT_ASSERT_MESSAGE("the widget is " + std::to_string(notice->width()) + " px wide, its box " + std::to_string(box.width()) + " px",
      box == notice->geometry());
  }

  void ANoticeWithoutColourHasNoSwatch()
  {
    // Short enough that neither box reaches the window's width, where both would be clamped to it.
    const QString text = "Prompts go to TP1";

    m_Notices->SetNotices({ Notice(1, text) });
    Pump();
    const auto withSwatch = this->ShownNotice(WindowId(1))->GetNoticeRect();
    CPPUNIT_ASSERT(withSwatch.width() < this->RenderWindow(WindowId(1))->width() / 2);

    m_Notices->SetNotices({ { WindowId(1), text, QColor(), false } });
    Pump();
    const auto withoutSwatch = this->ShownNotice(WindowId(1))->GetNoticeRect();

    CPPUNIT_ASSERT_MESSAGE("without colour " + std::to_string(withoutSwatch.width()) + " px wide, with colour " +
      std::to_string(withSwatch.width()) + " px", withoutSwatch.width() < withSwatch.width());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkLongiTrackCellNotices)
