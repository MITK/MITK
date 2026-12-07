/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestPopupProbe.h"
#include "QmitkTestQApplication.h"

#include <QmitkMxNAxisGlyph.h>
#include <QmitkMxNCellOverlay.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkMxNSyncBarcodeWidget.h>
#include <QmitkMxNSyncDimension.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowProximity.h>
#include <QmitkRenderWindowUtilityWidget.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkAnatomicalPlanes.h>
#include <mitkBaseRenderer.h>
#include <mitkException.h>
#include <mitkImageGenerator.h>
#include <mitkLevelWindow.h>
#include <mitkLevelWindowProperty.h>
#include <mitkRenderingManager.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <nlohmann/json.hpp>

#include <vtkCommand.h>
#include <vtkRenderWindow.h>

#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QImage>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QWheelEvent>

#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/**
 * Headless behavior tests for the MxN cell overlay's information
 * architecture: the plane label tracks the cell's view direction (and the
 * VTK cell-id annotation is blanked so the two do not double up), and the
 * frame's group identity follows the mono / complex rule over the cell's
 * per-dimension synchronization. The suite also covers how masked furniture
 * routes input (right click, wheel, lost grab, popups) and the mask's
 * lifecycle (resize, destruction). A 3D cell names its render mode in the
 * label, keeps only the time readout and navigator row, and its menus leave
 * out what has no 3D meaning. Presentation and animation are manual
 * acceptance.
 */
class QmitkMxNCellOverlayTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNCellOverlayTestSuite);
  MITK_TEST(CellIdAnnotation_IsBlank);
  MITK_TEST(PlaneLabel_TracksViewDirection);
  MITK_TEST(FrameIdentity_FreshCellIsMonoMain);
  MITK_TEST(FrameIdentity_MonoWhenSingleGroup);
  MITK_TEST(FrameIdentity_ComplexAcrossGroups);
  MITK_TEST(FrameIdentity_SelectionParticipates);
  MITK_TEST(FrameIdentity_ReservedGroupDoesNotCount);
  MITK_TEST(PaintPath_DoesNotCrash);
  MITK_TEST(GroupState_ShownOnEveryCellAfterGridGrows);
  MITK_TEST(GroupState_ShownOnEveryCellAfterAddGridRow);
  MITK_TEST(RightClick_OnMaskedFurnitureOpensTheMenuAndReachesVtk);
  MITK_TEST(Wheel_OverMaskedFurnitureReachesTheRenderWindow);
  MITK_TEST(CleanView_LeavingNearFurnitureRevealsTheFrame);
  MITK_TEST(Resize_RebuildsTheMask);
  MITK_TEST(Destruction_UnregistersRegions);
  MITK_TEST(Popup_FromTheFurnitureKeepsTheFrameUp);
  MITK_TEST(Popup_ContextMenuDoesNotRevealTheFrame);
  MITK_TEST(LostGrab_LeavesTheColorbarDragWorking);
  MITK_TEST(LostGrab_EndsAStaleColorbarDrag);
  MITK_TEST(PlaneLabel_NamesTheRenderModeAndFree);
  MITK_TEST(PlaneLabel_OriginalIsNamed);
  MITK_TEST(PlaneLabel_LockedThreeDCellSaysWhy);
  MITK_TEST(ThreeD_NoSliceReadoutOrNavigatorWithoutTime);
  MITK_TEST(ThreeD_TimeOnlyReadoutAndNavigator);
  MITK_TEST(ThreeD_ContextMenuLeavesOutTwoDEntries);
  MITK_TEST(Picker_OffersTheOtherRenderModeAndFree);
  MITK_TEST(Picker_DirectionLockedWhileOpen_EveryEntryIsInert);
  MITK_TEST(PlaneLabel_FreeGroupBackToItsDirection_RepaintsMembers);
  MITK_TEST(Title_FromALoadedDocument_ShowsInBothStripStates);
  MITK_TEST(Title_HiddenWithoutNameInCleanViewOrWhenSwitchedOff);
  MITK_TEST(Title_NarrowWindowHidesBothTitles);
  MITK_TEST(Title_RenameRepaintsAndResizes);
  MITK_TEST(LevelWindow_ActsOnTheImageUnderABinaryOverlay);
  MITK_TEST(TickLabels_WideRangeLabelIsMaskedAndClearOfTheNavigator);
  MITK_TEST(TickLabels_HugeRangeKeepsTheNavigator);
  MITK_TEST(TickLabels_FollowARangeChangeAlone);
  MITK_TEST(TickLabels_TooWideLabelKeepsSignAndMagnitude);
  MITK_TEST(ImageName_ShownAboveTheReadoutOnlyWhileRevealed);
  MITK_TEST(ImageName_FollowsTheImageTheColorbarActsOn);
  MITK_TEST(ImageName_FollowsARename);
  MITK_TEST(ImageName_RenameShowsOnTheNextReveal);
  MITK_TEST(ImageName_LongNameIsElidedAndStaysClear);
  MITK_TEST(OutOfRange_ParkedSlice_MarksTheCell);
  MITK_TEST(OutOfRange_LockedSlice_WarnsOfNothing);
  MITK_TEST(OutOfRange_ZoomLimit_RaisesNoWarning);
  MITK_TEST(OutOfRange_CrosshairOutsideTheView_WarnsUnlessSwitchedOff);
  MITK_TEST(OutOfRange_PlateBadgeAndTooltip);
  MITK_TEST(OutOfRange_MaskedFurnitureKeepsTheMarks);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::Image::Pointer m_Image;
  mitk::DataNode::Pointer m_ImageNode;
  std::unique_ptr<QmitkMxNMultiWidget> m_Editor;

  /** Closes a popup no QmitkTestPopupProbe claimed, so an unexpected menu
   *  fails the test instead of blocking it in the menu's event loop. A probe
   *  closes its popups within milliseconds; one still open on two consecutive
   *  ticks is stray. */
  class StrayPopupWatchdog
  {
  public:
    StrayPopupWatchdog()
    {
      m_Timer.setInterval(500);
      QObject::connect(&m_Timer, &QTimer::timeout, &m_Timer, [this]()
      {
        QWidget* popup = QmitkTestPopupProbe::FindOpenPopup();
        if (nullptr != popup && popup == m_Seen)
        {
          m_Stray.append(Describe(popup));
          popup->close();
          popup = nullptr;
        }
        m_Seen = popup;
      });
      m_Timer.start();
    }

    const QStringList& Stray() const
    {
      return m_Stray;
    }

  private:
    static QString Describe(const QWidget* popup)
    {
      QString description = QString::fromLatin1(popup->metaObject()->className());
      if (const auto* menu = qobject_cast<const QMenu*>(popup))
      {
        QStringList entries;
        for (const auto* action : menu->actions())
        {
          entries.append(action->text());
        }
        description += QStringLiteral(" [") + entries.join(QStringLiteral(", ")) + QStringLiteral("]");
      }
      return description;
    }

    QTimer m_Timer;
    QPointer<QWidget> m_Seen;
    QStringList m_Stray;
  };

  std::unique_ptr<StrayPopupWatchdog> m_Watchdog;

public:
  void setUp() override
  {
    EnsureQApplication();
    m_Watchdog = std::make_unique<StrayPopupWatchdog>();

    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f);

    m_ImageNode = mitk::DataNode::New();
    m_ImageNode->SetName("image");
    m_ImageNode->SetData(m_Image);
    m_ImageNode->SetIntProperty("layer", 0);
    m_DataStorage->Add(m_ImageNode);

    m_Editor = std::make_unique<QmitkMxNMultiWidget>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 3); // cells: mxn__widget0 .. mxn__widget2

    for (const auto& [name, cell] : m_Editor->GetRenderWindowWidgets())
    {
      mitk::RenderingManager::GetInstance()->InitializeView(
        cell->GetRenderWindow()->GetVtkRenderWindow(), m_Image->GetTimeGeometry());
    }
  }

  void tearDown() override
  {
    const QStringList stray = m_Watchdog->Stray();
    m_Watchdog.reset();
    m_Editor.reset();
    m_ImageNode = nullptr;
    m_Image = nullptr;
    m_DataStorage = nullptr;

    CPPUNIT_ASSERT_MESSAGE(
      "No popup opens that the test did not expect: " + stray.join(QStringLiteral("; ")).toStdString(),
      stray.isEmpty());
  }

  static QString CellId(std::size_t index)
  {
    return QStringLiteral("mxn__widget") + QString::number(index);
  }

  QmitkMxNCellOverlay* Overlay(std::size_t index) const
  {
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(index));
    CPPUNIT_ASSERT(nullptr != cell);
    auto* overlay = cell->findChild<QmitkMxNCellOverlay*>();
    CPPUNIT_ASSERT_MESSAGE("Every cell carries a composite overlay", nullptr != overlay);
    return overlay;
  }

  /** Records the mouse and wheel events a watched widget receives. */
  class EventRecorder : public QObject
  {
  public:
    std::vector<std::pair<QEvent::Type, Qt::MouseButton>> events;

    bool Saw(QEvent::Type type, Qt::MouseButton button = Qt::NoButton) const
    {
      for (const auto& [seenType, seenButton] : events)
      {
        if (seenType == type && seenButton == button)
        {
          return true;
        }
      }
      return false;
    }

  protected:
    bool eventFilter(QObject* /*watched*/, QEvent* event) override
    {
      switch (event->type())
      {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
          events.emplace_back(event->type(), static_cast<QMouseEvent*>(event)->button());
          break;
        case QEvent::Wheel:
          events.emplace_back(event->type(), Qt::NoButton);
          break;
        default:
          break;
      }
      return false;
    }
  };

  /** Give the editor real geometry; -platform minimal makes show() work
   *  without a display. */
  void ShowEditor()
  {
    m_Editor->resize(640, 480);
    m_Editor->show();
    // Long enough for the first render and the value refresh it triggers, so
    // a test sees only what its own action causes.
    QmitkTestPopupProbe::Pump(200);
  }

  QmitkRenderWindowProximity* Proximity(std::size_t index) const
  {
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(index));
    auto* proximity = cell->findChild<QmitkRenderWindowProximity*>();
    CPPUNIT_ASSERT(nullptr != proximity);
    return proximity;
  }

  /** A point on the bottom furniture of cell 'index', in cell coordinates. */
  QPoint BottomFurniturePoint(std::size_t index) const
  {
    const QRect area = m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow()->geometry();
    return QPoint(area.center().x(), area.bottom() - 1);
  }

  /** Rest the pointer on the bottom furniture of cell 'index' so its overlay
   *  takes input there. */
  QmitkMxNCellOverlay* MaskOverlay(std::size_t index) const
  {
    this->Proximity(index)->HandlePointerMoved(this->BottomFurniturePoint(index));
    auto* overlay = this->Overlay(index);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the overlay takes input over the furniture",
                           !overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    return overlay;
  }

  static void SendMouse(QWidget* target, QEvent::Type type, const QPoint& position, Qt::MouseButton button)
  {
    const Qt::MouseButtons buttons =
      QEvent::MouseButtonRelease == type ? Qt::MouseButtons(Qt::NoButton) : Qt::MouseButtons(button);
    QMouseEvent event(type, QPointF(position), QPointF(position), QPointF(target->mapToGlobal(position)), button,
                      buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &event);
  }

  void RightClick_OnMaskedFurnitureOpensTheMenuAndReachesVtk()
  {
    this->ShowEditor();
    auto* overlay = this->MaskOverlay(0);
    auto* renderWindow = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow();
    EventRecorder recorder;
    renderWindow->installEventFilter(&recorder);

    QmitkTestPopupProbe probe;
    const QPoint at = this->BottomFurniturePoint(0);
    SendMouse(overlay, QEvent::MouseButtonPress, at, Qt::RightButton);
    SendMouse(overlay, QEvent::MouseButtonRelease, at, Qt::RightButton);
    QmitkTestPopupProbe::Pump();
    renderWindow->removeEventFilter(&recorder);

    CPPUNIT_ASSERT_MESSAGE("The right-button gesture reaches the render window",
                           recorder.Saw(QEvent::MouseButtonPress, Qt::RightButton)
                             && recorder.Saw(QEvent::MouseButtonRelease, Qt::RightButton));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A right click on the furniture opens the context menu", 1, probe.Count());
  }

  void Wheel_OverMaskedFurnitureReachesTheRenderWindow()
  {
    this->ShowEditor();
    auto* overlay = this->MaskOverlay(0);
    auto* renderWindow = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow();
    EventRecorder recorder;
    renderWindow->installEventFilter(&recorder);

    const QPointF at(this->BottomFurniturePoint(0));
    QWheelEvent wheel(at, QPointF(overlay->mapToGlobal(at.toPoint())), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(overlay, &wheel);
    renderWindow->removeEventFilter(&recorder);

    CPPUNIT_ASSERT_MESSAGE("A wheel over the furniture scrolls the render window", recorder.Saw(QEvent::Wheel));
  }

  void CleanView_LeavingNearFurnitureRevealsTheFrame()
  {
    // The pointer rests on the furniture through the whole round trip, so no
    // region changes state when clean view ends; the frame must still come back.
    this->ShowEditor();
    auto* overlay = this->MaskOverlay(0);
    auto* utility = m_Editor->GetRenderWindowWidget(CellId(0))->GetUtilityWidget();

    m_Editor->SetCleanView(true);
    QmitkTestPopupProbe::Pump(400);
    m_Editor->SetCleanView(false);
    QmitkTestPopupProbe::Pump(400);

    CPPUNIT_ASSERT_MESSAGE("The furniture is revealed again", overlay->RevealProgress() > 0.99);
    CPPUNIT_ASSERT_MESSAGE("...and so is the utility strip", utility->isVisible());
  }

  void Resize_RebuildsTheMask()
  {
    this->ShowEditor();
    auto* overlay = this->MaskOverlay(0);
    auto* renderWindow = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow();
    const QRect before = renderWindow->geometry();

    // Let the reveal animation settle: each of its frames rebuilds the mask.
    QmitkTestPopupProbe::Pump(300);

    // Wider only, so the pointer stays on the bottom furniture.
    m_Editor->resize(900, 480);
    QmitkTestPopupProbe::Pump(50);
    const QRect after = renderWindow->geometry();
    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell grew", after.right() > before.right() + 20);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the overlay still takes input",
                           !overlay->testAttribute(Qt::WA_TransparentForMouseEvents));

    // The active-cell corner squares are part of the mask.
    CPPUNIT_ASSERT_MESSAGE("The mask follows the new geometry",
                           overlay->mask().contains(after.bottomRight() - QPoint(2, 2)));
  }

  void Destruction_UnregistersRegions()
  {
    auto* proximity = this->Proximity(0);
    // The overlay is the cell's only registrant, and ids start at 0.
    CPPUNIT_ASSERT_NO_THROW(proximity->GetRegionState(0));

    delete this->Overlay(0);

    CPPUNIT_ASSERT_THROW_MESSAGE("A destroyed overlay leaves no region behind that calls into it",
                                 proximity->GetRegionState(0), mitk::Exception);
  }

  double LevelIn(std::size_t index) const
  {
    auto* renderWindow = m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow();
    mitk::LevelWindow levelWindow;
    CPPUNIT_ASSERT(m_ImageNode->GetLevelWindow(
      levelWindow, mitk::BaseRenderer::GetInstance(renderWindow->GetVtkRenderWindow())));
    return levelWindow.GetLevel();
  }

  void LostGrab_LeavesTheColorbarDragWorking()
  {
    this->ShowEditor();
    auto* overlay = this->MaskOverlay(0);
    const QPoint furniture = this->BottomFurniturePoint(0);

    // A gesture forwarded to the render window whose release never arrives:
    // the grab went elsewhere (a window switch, a popup), and the pointer comes
    // back with no button held.
    SendMouse(overlay, QEvent::MouseButtonPress, furniture, Qt::RightButton);
    SendMouse(overlay, QEvent::MouseMove, furniture + QPoint(0, -1), Qt::NoButton);

    // The colorbar body drags the level.
    const QRect area = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow()->geometry();
    const QPoint onColorbar(area.right() - 2, area.center().y());
    const double before = this->LevelIn(0);
    SendMouse(overlay, QEvent::MouseButtonPress, onColorbar, Qt::LeftButton);
    QMouseEvent drag(QEvent::MouseMove, QPointF(onColorbar - QPoint(0, 40)), QPointF(onColorbar - QPoint(0, 40)),
                     QPointF(overlay->mapToGlobal(onColorbar - QPoint(0, 40))), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QCoreApplication::sendEvent(overlay, &drag);
    SendMouse(overlay, QEvent::MouseButtonRelease, onColorbar - QPoint(0, 40), Qt::LeftButton);

    CPPUNIT_ASSERT_MESSAGE("A colorbar drag works after a gesture lost its release", this->LevelIn(0) > before);
  }

  void LostGrab_EndsAStaleColorbarDrag()
  {
    this->ShowEditor();
    auto* overlay = this->MaskOverlay(0);

    // A colorbar drag whose release never arrives: the pointer comes back with
    // no button held, and hovering must not keep dragging the level.
    const QRect area = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow()->geometry();
    const QPoint onColorbar(area.right() - 2, area.center().y());
    const double before = this->LevelIn(0);
    SendMouse(overlay, QEvent::MouseButtonPress, onColorbar, Qt::LeftButton);
    SendMouse(overlay, QEvent::MouseMove, onColorbar - QPoint(0, 40), Qt::NoButton);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A hover after a lost colorbar release leaves the level alone",
                                         before, this->LevelIn(0), 1e-9);
  }

  void Popup_FromTheFurnitureKeepsTheFrameUp()
  {
    // A popup takes a pointer grab, and the cell reads that as the pointer
    // leaving; the furniture it was opened from must stay up beneath it.
    this->ShowEditor();
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Axial);
    auto* overlay = this->MaskOverlay(0);
    auto* proximity = this->Proximity(0);
    const QRect planeLabel = overlay->PlaneLabelRect();
    CPPUNIT_ASSERT(planeLabel.isValid());

    bool pinnedWhileOpen = false;
    QmitkTestPopupProbe probe;
    probe.inspect = [&](QWidget*) { pinnedWhileOpen = proximity->IsPinned(); };
    SendMouse(overlay, QEvent::MouseButtonPress, planeLabel.center(), Qt::LeftButton);
    SendMouse(overlay, QEvent::MouseButtonRelease, planeLabel.center(), Qt::LeftButton);
    QmitkTestPopupProbe::Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The plane label opens the direction picker", 1, probe.Count());
    CPPUNIT_ASSERT_MESSAGE("The frame is pinned while the picker is open", pinnedWhileOpen);
    CPPUNIT_ASSERT_MESSAGE("...and released once it closes", !proximity->IsPinned());
  }

  void Popup_ContextMenuDoesNotRevealTheFrame()
  {
    // The context menu opens over the image, not from the furniture; pinning
    // would pop the whole frame in under it.
    auto* renderWindow = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow();
    auto* proximity = this->Proximity(0);
    bool pinnedWhileOpen = false;
    QmitkTestPopupProbe probe;
    probe.inspect = [&](QWidget*) { pinnedWhileOpen = proximity->IsPinned(); };
    QContextMenuEvent request(QContextMenuEvent::Keyboard, renderWindow->rect().center(),
                              renderWindow->mapToGlobal(renderWindow->rect().center()));
    QCoreApplication::sendEvent(renderWindow, &request);
    QmitkTestPopupProbe::Pump();

    CPPUNIT_ASSERT_EQUAL(1, probe.Count());
    CPPUNIT_ASSERT_MESSAGE("The context menu leaves the frame as it was", !pinnedWhileOpen);
  }

  void CellIdAnnotation_IsBlank()
  {
    for (std::size_t i = 0; i < 3; ++i)
    {
      const auto cell = m_Editor->GetRenderWindowWidget(CellId(i));
      CPPUNIT_ASSERT(nullptr != cell);
      CPPUNIT_ASSERT_MESSAGE("MxN blanks the VTK cell-id corner annotation; the plane "
                             "label lives in the Qt overlay instead",
                             cell->GetCornerAnnotationText().empty());
    }
  }

  void PlaneLabel_TracksViewDirection()
  {
    auto* overlay = this->Overlay(0);

    // The label is resolved live from the cell's view direction, so setting a
    // direction is reflected without a render or a separate signal.
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Axial);
    CPPUNIT_ASSERT_EQUAL(std::string("Axial"), overlay->PlaneLabel().toStdString());

    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Coronal);
    CPPUNIT_ASSERT_EQUAL(std::string("Coronal"), overlay->PlaneLabel().toStdString());

    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Sagittal);
    CPPUNIT_ASSERT_EQUAL(std::string("Sagittal"), overlay->PlaneLabel().toStdString());
  }

  void FrameIdentity_FreshCellIsMonoMain()
  {
    // A fresh cell links Windowing, LUT, and selection to "main", so its frame is
    // a solid "main" hue - there is no group-less "None" resting state.
    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("A fresh cell's frame is Mono",
      QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT_MESSAGE("A fresh cell's frame hue is 'main's color",
      identity.hue == m_Editor->GetSyncGroupColor("main"));
  }

  void FrameIdentity_MonoWhenSingleGroup()
  {
    // Wholly one group across every tied axis (the appearance defaults cleared,
    // navigation and selection all on "nav") reads Mono.
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      m_Editor->ClearSyncLink(CellId(0), dimension);
    }
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "nav");
    m_Editor->SetCellSelectionGroup(CellId(0), "nav");

    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("A cell whose tied axes all name one group is mono",
      QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT_MESSAGE("A mono cell carries the group hue", identity.hue.isValid());
  }

  void FrameIdentity_ComplexAcrossGroups()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing, "detail");

    CPPUNIT_ASSERT_MESSAGE("A cell spanning more than one group is complex, not a single hue",
      QmitkMxNMultiWidget::CellGroupIdentityKind::Complex
        == m_Editor->ResolveCellGroupIdentity(CellId(0)).kind);
  }

  void FrameIdentity_ReservedGroupDoesNotCount()
  {
    // A fresh cell is Mono "main"; following the application's position adds no group of windows.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId);

    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("Links to the reserved group leave the frame Mono",
      QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT(identity.hue == m_Editor->GetSyncGroupColor("main"));
  }

  void FrameIdentity_SelectionParticipates()
  {
    // Selection is a frame axis too. A cell whose only group tie is a deliberate
    // data-selection group (the appearance defaults cleared) reads Mono of that
    // group - selection drives the frame like any other axis.
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      m_Editor->ClearSyncLink(CellId(0), dimension);
    }
    m_Editor->SetCellSelectionGroup(CellId(0), "sel");

    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("A selection-only cell is Mono of its selection group",
      QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT_MESSAGE("The frame hue is the selection group's color",
      identity.hue == m_Editor->GetSyncGroupColor("sel"));
  }

  /** Every cell's furniture shows its group state: the barcode slots of the
   *  appearance axes carry the "main" hue, and the frame is drawn in it. */
  void AssertEveryCellShowsMainGroup(const std::string& when) const
  {
    const auto mainHue = m_Editor->GetSyncGroupColor("main");
    for (const auto& [windowId, cell] : m_Editor->GetRenderWindowWidgets())
    {
      const auto where = when + ", cell " + windowId.toStdString();
      auto* utility = cell->GetUtilityWidget();
      CPPUNIT_ASSERT(nullptr != utility);
      auto* barcode = utility->findChild<QmitkMxNSyncBarcodeWidget*>();
      CPPUNIT_ASSERT(nullptr != barcode);
      const auto axisSlots = barcode->Slots();
      CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount, static_cast<int>(axisSlots.size()));
      for (const auto axis : { QmitkMxNSyncAxis::Windowing, QmitkMxNSyncAxis::Lut })
      {
        CPPUNIT_ASSERT_MESSAGE("The barcode shows the appearance link: " + where,
                               axisSlots[QmitkMxNSyncAxisToSlot(axis)].color == mainHue);
      }
      CPPUNIT_ASSERT_MESSAGE("The frame carries the group hue: " + where,
                             cell->styleSheet().contains(mainHue.name(QColor::HexRgb)));
    }
  }

  void GroupState_ShownOnEveryCellAfterGridGrows()
  {
    m_Editor->SetLayout(2, 3);
    QCoreApplication::processEvents();
    CPPUNIT_ASSERT_EQUAL(std::size_t(6), m_Editor->GetRenderWindowWidgets().size());
    this->AssertEveryCellShowsMainGroup("after SetLayout grows the grid");
  }

  void GroupState_ShownOnEveryCellAfterAddGridRow()
  {
    m_Editor->AddGridRow();
    QCoreApplication::processEvents();
    CPPUNIT_ASSERT_EQUAL(std::size_t(6), m_Editor->GetRenderWindowWidgets().size());
    this->AssertEveryCellShowsMainGroup("after AddGridRow");
  }

  void PaintPath_DoesNotCrash()
  {
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(0));
    CPPUNIT_ASSERT(nullptr != cell);

    // Give the cell real geometry offscreen so paintEvent exercises its
    // arithmetic instead of early-returning on an invalid rect
    // (-platform minimal makes show() work without a display).
    m_Editor->resize(640, 480);
    m_Editor->show();
    QApplication::processEvents();
    CPPUNIT_ASSERT_MESSAGE("The cell must have real geometry for the paint smoke to be meaningful",
      cell->GetRenderWindow()->width() > 0 && cell->GetRenderWindow()->height() > 0);

    // A heterogeneous cell (a complex frame) with a fully revealed, expanded
    // navigator drives the widest set of paint branches: colorbar tick scale,
    // colormap chip, navigator slider rows, coordinate line, and barcode.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing, "detail");
    m_Editor->SetNavigatorExpanded(true);

    auto* overlay = this->Overlay(0);
    overlay->SetRevealProgress(1.0);
    overlay->grab();  // forces a synchronous paintEvent
    m_Editor->SetNavigatorExpanded(false);
    overlay->SetRevealProgress(1.0);
    overlay->grab();

    m_Editor->hide();

    // Reaching here means the paint path did not crash across those branches.
    CPPUNIT_ASSERT(true);
  }

  void PlaneLabel_NamesTheRenderModeAndFree()
  {
    auto* overlay = this->Overlay(1);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Coronal);
    CPPUNIT_ASSERT_EQUAL(std::string("3D | Coronal"), overlay->PlaneLabel().toStdString());

    m_Editor->SetViewDirection(CellId(1), QmitkMxNMultiWidget::ViewDirection::Free);
    CPPUNIT_ASSERT_EQUAL(std::string("3D | Free"), overlay->PlaneLabel().toStdString());

    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::TwoD);
    CPPUNIT_ASSERT_EQUAL(std::string("Coronal"), overlay->PlaneLabel().toStdString());
  }

  void PlaneLabel_OriginalIsNamed()
  {
    m_Editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__w0", "view_direction": "original", "links": { "selection": "main", "time": "global" } } ] }
    })json"));
    auto* overlay = m_Editor->GetRenderWindowWidget("mxn__w0")->findChild<QmitkMxNCellOverlay*>();
    CPPUNIT_ASSERT(nullptr != overlay);
    CPPUNIT_ASSERT_EQUAL(std::string("Original"), overlay->PlaneLabel().toStdString());
  }

  void PlaneLabel_LockedThreeDCellSaysWhy()
  {
    auto* overlay = this->Overlay(1);
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Coronal);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    CPPUNIT_ASSERT(overlay->PlaneLabelToolTip().isEmpty());

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT_EQUAL(std::string("3D | Coronal (locked)"), overlay->PlaneLabel().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("Rotation locked by orientation group planes"),
                         overlay->PlaneLabelToolTip().toStdString());

    m_Editor->SetSyncGroupDisplayName("planes", "Planes A");
    CPPUNIT_ASSERT_EQUAL(std::string("Rotation locked by orientation group Planes A"),
                         overlay->PlaneLabelToolTip().toStdString());

    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::TwoD);
    CPPUNIT_ASSERT_EQUAL(std::string("Coronal"), overlay->PlaneLabel().toStdString());
    CPPUNIT_ASSERT(overlay->PlaneLabelToolTip().isEmpty());
  }

  void ThreeD_NoSliceReadoutOrNavigatorWithoutTime()
  {
    this->ShowEditor();
    CPPUNIT_ASSERT_MESSAGE("Precondition: a 2D cell has a slice readout", this->Overlay(1)->SliceReadoutRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("Precondition: a 2D cell has a navigator", this->Overlay(1)->NavigatorBandRect().isValid());

    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    CPPUNIT_ASSERT_MESSAGE("No slice readout in 3D", !this->Overlay(1)->SliceReadoutRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("No navigator in 3D without time steps", !this->Overlay(1)->NavigatorBandRect().isValid());
    CPPUNIT_ASSERT(this->Overlay(1)->IsThreeD());
    CPPUNIT_ASSERT_MESSAGE("No hairline in 3D without time steps", !this->Overlay(1)->ShowsHairline());
  }

  void ThreeD_TimeOnlyReadoutAndNavigator()
  {
    const auto image4D = mitk::ImageGenerator::GenerateRandomImage<short>(16, 16, 8, 4);
    for (const auto& [name, cell] : m_Editor->GetRenderWindowWidgets())
    {
      mitk::RenderingManager::GetInstance()->InitializeView(
        cell->GetRenderWindow()->GetVtkRenderWindow(), image4D->GetTimeGeometry());
    }
    this->ShowEditor();
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);

    const auto twoDReadout = this->Overlay(0)->SliceReadoutRect();
    const auto threeDReadout = this->Overlay(1)->SliceReadoutRect();
    CPPUNIT_ASSERT_MESSAGE("A 3D cell reads out the time", threeDReadout.isValid());
    CPPUNIT_ASSERT_MESSAGE("...and only the time", threeDReadout.width() < twoDReadout.width());

    const auto twoDBand = this->Overlay(0)->NavigatorBandRect();
    const auto threeDBand = this->Overlay(1)->NavigatorBandRect();
    CPPUNIT_ASSERT_MESSAGE("A 3D cell navigates time", threeDBand.isValid());
    CPPUNIT_ASSERT_MESSAGE("...in a single row", threeDBand.height() < twoDBand.height());

    CPPUNIT_ASSERT_MESSAGE("A 3D cell's hairline carries the time marker", this->Overlay(1)->ShowsHairline());
    CPPUNIT_ASSERT_MESSAGE("A 2D cell keeps its hairline", this->Overlay(0)->ShowsHairline());
  }

  static QStringList ActionTexts(const QMenu& menu)
  {
    QStringList texts;
    for (const auto* action : menu.actions())
    {
      if (!action->isSeparator())
      {
        texts.append(action->text());
      }
    }
    return texts;
  }

  static const QAction* ActionNamed(const QMenu& menu, const QString& text)
  {
    for (const auto* action : menu.actions())
    {
      if (action->text() == text)
      {
        return action;
      }
    }
    return nullptr;
  }

  void ThreeD_ContextMenuLeavesOutTwoDEntries()
  {
    QMenu twoDMenu;
    this->Overlay(0)->PopulateContextMenu(&twoDMenu, QPoint());
    CPPUNIT_ASSERT(ActionTexts(twoDMenu).contains(QStringLiteral("Set level/window...")));
    CPPUNIT_ASSERT(ActionTexts(twoDMenu).contains(QStringLiteral("Go to coordinate...")));
    CPPUNIT_ASSERT_MESSAGE("Groups hold their values; there is nothing to re-converge",
                           !ActionTexts(twoDMenu).contains(QStringLiteral("Re-converge sync groups")));

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "nav");
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    QMenu threeDMenu;
    this->Overlay(1)->PopulateContextMenu(&threeDMenu, QPoint());
    const auto texts = ActionTexts(threeDMenu);
    CPPUNIT_ASSERT_MESSAGE("No level/window in 3D", !texts.contains(QStringLiteral("Set level/window...")));
    CPPUNIT_ASSERT_MESSAGE("No coordinate entry in 3D", !texts.contains(QStringLiteral("Go to coordinate...")));
    CPPUNIT_ASSERT_MESSAGE("No re-converge in 3D either", !texts.contains(QStringLiteral("Re-converge sync groups")));
  }

  void Picker_OffersTheOtherRenderModeAndFree()
  {
    QMenu twoDMenu;
    this->Overlay(0)->PopulateDirectionMenu(&twoDMenu);
    CPPUNIT_ASSERT(ActionTexts(twoDMenu).contains(QStringLiteral("3D view")));
    CPPUNIT_ASSERT(!ActionTexts(twoDMenu).contains(QStringLiteral("Free")));

    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    QMenu threeDMenu;
    this->Overlay(1)->PopulateDirectionMenu(&threeDMenu);
    CPPUNIT_ASSERT(ActionTexts(threeDMenu).contains(QStringLiteral("2D view")));
    const auto* free = ActionNamed(threeDMenu, QStringLiteral("Free"));
    CPPUNIT_ASSERT(nullptr != free && free->isEnabled());

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    QMenu linkedMenu;
    this->Overlay(1)->PopulateDirectionMenu(&linkedMenu);
    const auto* linkedFree = ActionNamed(linkedMenu, QStringLiteral("Free"));
    CPPUNIT_ASSERT(nullptr != linkedFree);
    CPPUNIT_ASSERT_MESSAGE("A view sharing its orientation group with a 2D view cannot go free",
                           !linkedFree->isEnabled());
    CPPUNIT_ASSERT(!linkedFree->toolTip().isEmpty());

    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    QMenu allThreeDMenu;
    this->Overlay(1)->PopulateDirectionMenu(&allThreeDMenu);
    CPPUNIT_ASSERT_MESSAGE("An all-3D orientation group may go free",
                           ActionNamed(allThreeDMenu, QStringLiteral("Free"))->isEnabled());
  }

  void Picker_DirectionLockedWhileOpen_EveryEntryIsInert()
  {
    // QMenu::exec runs a nested event loop, so the owning plugin can lock
    // between the menu being built and an entry being triggered.
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    for (const int cell : { 0, 1 })
    {
      m_Editor->SetLayoutLocks({});
      QMenu menu;
      this->Overlay(cell)->PopulateDirectionMenu(&menu);
      m_Editor->SetLayoutLocks(QmitkMxNLayoutLock::Direction);

      for (auto* action : menu.actions())
      {
        if (action->isSeparator())
        {
          continue;
        }
        const auto direction = m_Editor->GetViewDirection(CellId(cell));
        const auto renderMode = m_Editor->GetRenderMode(CellId(cell));
        action->trigger();
        const auto where = " ('" + action->text().toStdString() + "' on cell " + std::to_string(cell) + ")";
        CPPUNIT_ASSERT_MESSAGE("The view direction stays" + where,
                               direction == m_Editor->GetViewDirection(CellId(cell)));
        CPPUNIT_ASSERT_MESSAGE("The render mode stays" + where,
                               renderMode == m_Editor->GetRenderMode(CellId(cell)));
      }
    }
  }

  /** Counts the paint events a widget receives. */
  class PaintCounter : public QObject
  {
  public:
    int count = 0;

    bool eventFilter(QObject*, QEvent* event) override
    {
      if (QEvent::Paint == event->type())
      {
        ++count;
      }
      return false;
    }
  };

  void PlaneLabel_FreeGroupBackToItsDirection_RepaintsMembers()
  {
    // A free group that has not been rotated still shares its former camera:
    // turning it back to that direction moves no camera and renders nothing,
    // yet every member's label changes.
    this->ShowEditor();
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(2), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Sagittal);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "orbit");
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "orbit");
    m_Editor->SetViewDirection(CellId(1), QmitkMxNMultiWidget::ViewDirection::Free);
    QmitkTestPopupProbe::Pump(200);
    CPPUNIT_ASSERT_EQUAL(std::string("3D | Free"), this->Overlay(2)->PlaneLabel().toStdString());

    PaintCounter paints;
    this->Overlay(2)->installEventFilter(&paints);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Sagittal);
    QmitkTestPopupProbe::Pump(200);
    this->Overlay(2)->removeEventFilter(&paints);

    CPPUNIT_ASSERT_EQUAL(std::string("3D | Sagittal (locked)"), this->Overlay(2)->PlaneLabel().toStdString());
    CPPUNIT_ASSERT_MESSAGE("The other member repaints its label", paints.count > 0);
  }

  // --- The window title ------------------------------------------------------

  /** Bring the pointer to the top edge of cell 'index', which reveals its strip. */
  void RevealStrip(std::size_t index) const
  {
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(index));
    this->Proximity(index)->HandlePointerMoved(QPoint(cell->width() / 2, 2));
    QmitkTestPopupProbe::Pump(300);
  }

  void Title_FromALoadedDocument_ShowsInBothStripStates()
  {
    // A layout load names a cell only after its furniture exists.
    m_Editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "groups": { "main": { "select_all": true } },
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__widget0", "name": "Working plane", "view_direction": "axial",
          "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__widget1", "view_direction": "sagittal", "links": { "selection": "main", "time": "global" } }
      ] }
    })json"));
    // Wide enough that the strip's controls leave room around the centre.
    m_Editor->resize(1600, 480);
    m_Editor->show();
    QmitkTestPopupProbe::Pump(200);

    CPPUNIT_ASSERT_MESSAGE("Collapsed, the overlay paints the loaded name", this->Overlay(0)->TitleRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("An unnamed window shows no title", !this->Overlay(1)->TitleRect().isValid());

    this->RevealStrip(0);
    auto* strip = m_Editor->GetRenderWindowWidget(CellId(0))->GetUtilityWidget();
    CPPUNIT_ASSERT_MESSAGE("Revealed, the overlay paints no title", !this->Overlay(0)->TitleRect().isValid());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("...and the strip shows the loaded name", std::string("Working plane"),
                                 strip->TitleText().toStdString());
  }

  void Title_HiddenWithoutNameInCleanViewOrWhenSwitchedOff()
  {
    this->ShowEditor();
    CPPUNIT_ASSERT_MESSAGE("An unnamed window shows no title", !this->Overlay(0)->TitleRect().isValid());

    m_Editor->SetCellDisplayName(CellId(0), QStringLiteral("Overview"));
    CPPUNIT_ASSERT_MESSAGE("A named window shows its title", this->Overlay(0)->TitleRect().isValid());

    m_Editor->SetCleanView(true);
    CPPUNIT_ASSERT_MESSAGE("Clean view hides it", !this->Overlay(0)->TitleRect().isValid());
    m_Editor->SetCleanView(false);
    CPPUNIT_ASSERT_MESSAGE("...and gives it back", this->Overlay(0)->TitleRect().isValid());

    m_Editor->SetWindowTitlesVisible(false);
    CPPUNIT_ASSERT_MESSAGE("Switching titles off hides it", !this->Overlay(0)->TitleRect().isValid());
    m_Editor->SetLayout(1, 4);
    m_Editor->SetCellDisplayName(CellId(3), QStringLiteral("Detail"));
    CPPUNIT_ASSERT_MESSAGE("...in cells created later, too", !this->Overlay(3)->TitleRect().isValid());
    m_Editor->SetWindowTitlesVisible(true);
    CPPUNIT_ASSERT_MESSAGE("Switching them on shows it again", this->Overlay(3)->TitleRect().isValid());
  }

  void Title_NarrowWindowHidesBothTitles()
  {
    m_Editor->SetLayout(1, 1);
    m_Editor->SetCellDisplayName(CellId(0), QStringLiteral("Overview"));
    m_Editor->resize(30, 300);
    m_Editor->show();
    QmitkTestPopupProbe::Pump(200);

    const auto cell = m_Editor->GetRenderWindowWidget(CellId(0));
    const QFontMetrics metrics(QmitkMxNCellOverlay::TitleFont(cell->font()));
    CPPUNIT_ASSERT_MESSAGE("Precondition: the window is narrower than the title's minimum",
                           cell->contentsRect().width()
                             < QmitkMxNCellOverlay::TitleMinimumCharacters * metrics.averageCharWidth() + 10);

    CPPUNIT_ASSERT_MESSAGE("The collapsed title is hidden", !this->Overlay(0)->TitleRect().isValid());
    this->RevealStrip(0);
    CPPUNIT_ASSERT_MESSAGE("...and so is the strip's", cell->GetUtilityWidget()->TitleText().isEmpty());
  }

  void Title_RenameRepaintsAndResizes()
  {
    this->ShowEditor();
    m_Editor->SetCellDisplayName(CellId(0), QStringLiteral("Edit"));
    QmitkTestPopupProbe::Pump(100);
    const QRect before = this->Overlay(0)->TitleRect();

    PaintCounter paints;
    this->Overlay(0)->installEventFilter(&paints);
    m_Editor->SetCellDisplayName(CellId(0), QStringLiteral("Working plane"));
    QmitkTestPopupProbe::Pump(100);
    this->Overlay(0)->removeEventFilter(&paints);

    CPPUNIT_ASSERT_MESSAGE("A rename repaints the title", paints.count > 0);
    CPPUNIT_ASSERT_MESSAGE("The title fits the new name", this->Overlay(0)->TitleRect().width() > before.width());
  }

  // --- Level/window target -------------------------------------------------

  void LevelWindow_ActsOnTheImageUnderABinaryOverlay()
  {
    // A binary mask drawn above an image, as a segmentation overlay is, has no
    // level/window of its own; the furniture must act on the image under it.
    m_ImageNode->SetProperty("levelwindow", mitk::LevelWindowProperty::New(mitk::LevelWindow(100.0, 50.0)));
    auto maskNode = mitk::DataNode::New();
    maskNode->SetName("mask");
    maskNode->SetData(mitk::ImageGenerator::GenerateGradientImage<unsigned char>(16, 16, 8, 1.0f, 1.0f, 1.0f));
    maskNode->SetBoolProperty("binary", true);
    maskNode->SetIntProperty("layer", 1);
    m_DataStorage->Add(maskNode);
    this->ShowEditor();

    CPPUNIT_ASSERT_MESSAGE("Precondition: the mask is drawn in the cell",
                           maskNode->IsVisible(mitk::BaseRenderer::GetInstance(
                             m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow()->GetVtkRenderWindow())));
    CPPUNIT_ASSERT_MESSAGE("The level/window furniture acts on the image, not on the mask",
                           m_ImageNode.GetPointer() == this->Overlay(0)->LevelWindowNode());
  }

  /** Gives the image a level window spanning its whole range [rangeMin, rangeMax]. */
  void SetFullRangeLevelWindow(double rangeMin, double rangeMax) const
  {
    mitk::LevelWindow levelWindow;
    levelWindow.SetRangeMinMax(rangeMin, rangeMax);
    levelWindow.SetWindowBounds(rangeMin, rangeMax);
    m_ImageNode->SetProperty("levelwindow", mitk::LevelWindowProperty::New(levelWindow));
  }

  /** Rests the pointer on the colorbar of cell 'index' and reveals its tick scale. */
  QmitkMxNCellOverlay* PointAtTheColorbar(std::size_t index) const
  {
    const QRect area = m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow()->geometry();
    this->Proximity(index)->HandlePointerMoved(QPoint(area.right() - 2, area.center().y()));
    auto* overlay = this->Overlay(index);
    overlay->SetRevealProgress(1.0);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the overlay takes input over the colorbar",
                           !overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    return overlay;
  }

  void TickLabels_WideRangeLabelIsMaskedAndClearOfTheNavigator()
  {
    // The lowest tick label is the range minimum, far wider than a few digits.
    this->SetFullRangeLevelWindow(-100000.0, 100.0);
    this->ShowEditor();
    auto* overlay = this->PointAtTheColorbar(0);

    const QRect ribbon = overlay->RibbonRect();
    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell has a colorbar", ribbon.isValid());
    // The labels end 7 px left of the colorbar, right-aligned, in the readout font.
    const QFontMetrics metrics(QmitkMxNCellOverlay::TitleFont(overlay->font()));
    const QPoint labelLeft(ribbon.left() - 7 - metrics.horizontalAdvance(QStringLiteral("-100000")),
                           ribbon.center().y());
    CPPUNIT_ASSERT_MESSAGE("The mask covers the widest tick label, so it is painted completely",
                           overlay->mask().contains(labelLeft));

    const QRect band = overlay->NavigatorBandRect();
    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell has a navigator band", band.isValid());
    CPPUNIT_ASSERT_MESSAGE("The navigator band ends left of the tick labels", band.right() < labelLeft.x());
    overlay->grab();
  }

  void TickLabels_HugeRangeKeepsTheNavigator()
  {
    // A float image with outliers: its labels cannot all fit, but the column stays bounded.
    this->SetFullRangeLevelWindow(-1e300, 1e300);
    m_Editor->resize(1200, 480);
    m_Editor->show();
    QmitkTestPopupProbe::Pump(200);
    auto* overlay = this->PointAtTheColorbar(0);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell is about 400 px wide", overlay->width() >= 380);

    CPPUNIT_ASSERT_MESSAGE("The navigator band keeps room", overlay->NavigatorBandRect().isValid());
    overlay->grab();
  }

  void TickLabels_FollowARangeChangeAlone()
  {
    mitk::LevelWindow narrow;
    narrow.SetRangeMinMax(-100.0, 100.0);
    narrow.SetWindowBounds(-50.0, 50.0);
    m_ImageNode->SetProperty("levelwindow", mitk::LevelWindowProperty::New(narrow));
    this->ShowEditor();
    auto* overlay = this->PointAtTheColorbar(0);
    const QRect bandBefore = overlay->NavigatorBandRect();
    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell has a navigator band", bandBefore.isValid());

    // What the level window's "Change range" does: the range changes, level and window stay.
    mitk::LevelWindow wide;
    wide.SetRangeMinMax(-100000.0, 100.0);
    wide.SetWindowBounds(-50.0, 50.0);
    CPPUNIT_ASSERT_MESSAGE("Precondition: level and window stay",
                           narrow.GetLevel() == wide.GetLevel() && narrow.GetWindow() == wide.GetWindow());
    m_ImageNode->SetProperty("levelwindow", mitk::LevelWindowProperty::New(wide));
    this->AnnounceRenderEnd(0);

    CPPUNIT_ASSERT_MESSAGE("The navigator band makes room for the wider labels",
                           overlay->NavigatorBandRect().right() < bandBefore.right());
    const QRect ribbon = overlay->RibbonRect();
    const QFontMetrics metrics(QmitkMxNCellOverlay::TitleFont(overlay->font()));
    const QPoint labelLeft(ribbon.left() - 7 - metrics.horizontalAdvance(QStringLiteral("-100000")),
                           ribbon.center().y());
    CPPUNIT_ASSERT_MESSAGE("The mask covers the widest tick label of the new range",
                           overlay->mask().contains(labelLeft));
  }

  void TickLabels_TooWideLabelKeepsSignAndMagnitude()
  {
    const QFontMetrics metrics(QmitkMxNCellOverlay::TitleFont(QApplication::font()));
    // The bound of the label column.
    const int width = metrics.horizontalAdvance(QStringLiteral("-9999999"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A label that fits is the rounded value", std::string("-1022"),
                                 QmitkMxNCellOverlay::TickLabelText(-1022.0, metrics, width).toStdString());
    for (const double value : { -123456789.0, 1e15, 1e300, -1e300 })
    {
      const QString text = QmitkMxNCellOverlay::TickLabelText(value, metrics, width);
      const std::string context = std::to_string(value) + " reads \"" + text.toStdString() + "\"";
      CPPUNIT_ASSERT_MESSAGE("The label fits the column: " + context, metrics.horizontalAdvance(text) <= width);
      bool isNumber = false;
      const double shown = text.toDouble(&isNumber);
      CPPUNIT_ASSERT_MESSAGE("The label is a number: " + context, isNumber);
      CPPUNIT_ASSERT_MESSAGE("The label keeps the sign: " + context, (shown < 0.0) == (value < 0.0));
      CPPUNIT_ASSERT_MESSAGE("The label keeps the order of magnitude: " + context,
                             std::abs(std::log10(std::abs(shown)) - std::log10(std::abs(value))) < 1.0);
    }
  }

  // --- Image name -----------------------------------------------------------

  mitk::BaseRenderer* Renderer(std::size_t index) const
  {
    return mitk::BaseRenderer::GetInstance(
      m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow()->GetVtkRenderWindow());
  }

  /** ShowEditor, wide enough that names of different lengths fit uncut beside
   *  the plane label even in the minimal platform's wide font. */
  void ShowWideEditor()
  {
    this->ShowEditor();
    m_Editor->resize(1600, 480);
    QmitkTestPopupProbe::Pump(200);
  }

  /** What the end of a render of cell 'index' does: its overlay refreshes its
   *  values. VTK does not render on the minimal platform the tests run on, so
   *  the end is announced here. */
  void AnnounceRenderEnd(std::size_t index) const
  {
    m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow()->GetVtkRenderWindow()->InvokeEvent(
      vtkCommand::EndEvent);
    QmitkTestPopupProbe::Pump(200);
  }

  void ImageName_ShownAboveTheReadoutOnlyWhileRevealed()
  {
    this->ShowEditor();
    auto* overlay = this->Overlay(0);

    overlay->SetRevealProgress(0.0);
    CPPUNIT_ASSERT_MESSAGE("At rest the name is not painted", !overlay->ImageNameRect().isValid());

    overlay->SetRevealProgress(1.0);
    const QRect name = overlay->ImageNameRect();
    const QRect readout = overlay->WindowLevelRect();
    CPPUNIT_ASSERT_MESSAGE("Revealed, the name is painted", name.isValid());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Right-aligned with the W/L readout", readout.right(), name.right());
    CPPUNIT_ASSERT_MESSAGE("Directly above the W/L readout",
                           name.bottom() < readout.top() && readout.top() - name.bottom() <= 2);
    CheckClearOfTheBottomFurniture(*overlay, " (a short name)");
  }

  /** The image name shares the bottom of the window with the readouts, the
   *  navigator band and the warning stack, and must not run into any of them. */
  static void CheckClearOfTheBottomFurniture(const QmitkMxNCellOverlay& overlay, const std::string& where)
  {
    const QRect name = overlay.ImageNameRect();
    const std::vector<std::pair<std::string, QRect>> others = {
      { "the W/L readout", overlay.WindowLevelRect() },  { "the plane label", overlay.PlaneLabelRect() },
      { "the slice readout", overlay.SliceReadoutRect() }, { "the navigator band", overlay.NavigatorBandRect() },
      { "the warning stack", overlay.WarningStackRect() } };
    for (const auto& [what, rect] : others)
    {
      CPPUNIT_ASSERT_MESSAGE("The name stays clear of " + what + where, !name.intersects(rect));
    }
  }

  void ImageName_FollowsTheImageTheColorbarActsOn()
  {
    auto upperNode = mitk::DataNode::New();
    upperNode->SetName("a second image with a longer name");
    upperNode->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f));
    upperNode->SetIntProperty("layer", 1);
    m_DataStorage->Add(upperNode);
    this->ShowWideEditor();
    auto* overlay = this->Overlay(0);
    overlay->SetRevealProgress(1.0);

    CPPUNIT_ASSERT_MESSAGE("Precondition: the colorbar acts on the upper image",
                           upperNode.GetPointer() == overlay->LevelWindowNode());
    const int upperWidth = overlay->ImageNameRect().width();

    upperNode->SetVisibility(false, this->Renderer(0));
    this->AnnounceRenderEnd(0);

    CPPUNIT_ASSERT_MESSAGE("Hidden in this window, the colorbar acts on the image below",
                           m_ImageNode.GetPointer() == overlay->LevelWindowNode());
    CPPUNIT_ASSERT_MESSAGE("The name follows to the shorter one", overlay->ImageNameRect().width() < upperWidth);
  }

  void ImageName_FollowsARename()
  {
    this->ShowWideEditor();
    auto* overlay = this->Overlay(0);
    overlay->SetRevealProgress(1.0);
    const int before = overlay->ImageNameRect().width();

    m_ImageNode->SetName("a renamed image");
    this->AnnounceRenderEnd(0);

    CPPUNIT_ASSERT_MESSAGE("The name follows a rename", overlay->ImageNameRect().width() > before);
  }

  /** A rename in the Data Manager renders nothing, and the pointer leaves the window for it: the
   *  name must be current when the pointer comes back, before anything renders the window. */
  void ImageName_RenameShowsOnTheNextReveal()
  {
    this->ShowWideEditor();
    auto* overlay = this->Overlay(0);
    overlay->SetRevealProgress(1.0);
    const int before = overlay->ImageNameRect().width();
    overlay->SetRevealProgress(0.0);
    CPPUNIT_ASSERT_MESSAGE("Precondition: at rest the name is not shown", !overlay->ImageNameRect().isValid());

    m_ImageNode->SetName("a renamed image");
    QmitkTestPopupProbe::Pump(200);
    this->Proximity(0)->HandlePointerMoved(this->BottomFurniturePoint(0));
    QmitkTestPopupProbe::Pump(300);

    CPPUNIT_ASSERT_MESSAGE("Precondition: the pointer revealed the furniture", overlay->ImageNameRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("The renamed image shows on the next reveal", overlay->ImageNameRect().width() > before);
  }

  void ImageName_LongNameIsElidedAndStaysClear()
  {
    m_ImageNode->SetName(std::string(200, 'x'));
    this->ShowWideEditor();
    auto* overlay = this->Overlay(0);
    overlay->SetRevealProgress(1.0);

    const QRect name = overlay->ImageNameRect();
    const QRect area = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow()->geometry();
    CPPUNIT_ASSERT_MESSAGE("A long name is still shown", name.isValid());
    CPPUNIT_ASSERT_MESSAGE("in at most half the window", name.width() <= area.width() / 2);
    CheckClearOfTheBottomFurniture(*overlay, " (a long name)");

    // In a narrow window a long plane label leaves the name less than half the
    // line. Where that starts depends on the font, so a range of widths is tried.
    m_Editor->SetViewDirection(CellId(0), QmitkMxNMultiWidget::ViewDirection::Sagittal);
    for (int width = 240; width <= 720; width += 20)
    {
      m_Editor->resize(width, 480);
      QmitkTestPopupProbe::Pump(50);
      overlay->SetRevealProgress(1.0);
      CheckClearOfTheBottomFurniture(*overlay, " (a long name, the editor " + std::to_string(width) + " px wide)");
    }
  }

  // --- Out of range ---------------------------------------------------------

  /** The overlay as painted now, with the rects of its furniture in device pixels. */
  QImage Painted(std::size_t index) const
  {
    QApplication::processEvents();
    return this->Overlay(index)->grab().toImage();
  }

  static QRect ToDevice(const QImage& image, const QRect& rect)
  {
    const qreal ratio = image.devicePixelRatio();
    return QRect(qRound(rect.left() * ratio), qRound(rect.top() * ratio), qRound(rect.width() * ratio),
                 qRound(rect.height() * ratio));
  }

  /** Pixels in 'rect' (logical) painted in the warning red. The group hues, rose among them,
   *  stay below its saturation. */
  static int WarningRedPixels(const QImage& image, const QRect& rect)
  {
    int count = 0;
    const QRect device = ToDevice(image, rect).intersected(image.rect());
    for (int y = device.top(); y <= device.bottom(); ++y)
    {
      for (int x = device.left(); x <= device.right(); ++x)
      {
        const QColor color = image.pixelColor(x, y);
        if (color.alpha() > 128 && color.red() > 200 && color.green() < 90 && color.blue() < 90)
        {
          ++count;
        }
      }
    }
    return count;
  }

  QRect RenderArea(std::size_t index) const
  {
    return m_Editor->GetRenderWindowWidget(CellId(index))->GetRenderWindow()->geometry();
  }

  QRect HairlineRect(std::size_t index) const
  {
    const QRect area = this->RenderArea(index);
    return QRect(area.left(), area.bottom() - 8, area.width(), 9);
  }

  /** The layer that veils a window whose image is not at its group's position. */
  QWidget* Veil(std::size_t index) const
  {
    return m_Editor->GetRenderWindowWidget(CellId(index))->findChild<QWidget*>(QStringLiteral("mxnOutOfRangeVeil"));
  }

  /** The opacity the veil of cell 'index' paints at 'position', in the cell's coordinates. */
  int VeilAlpha(std::size_t index, const QPoint& position) const
  {
    const QImage image = this->Veil(index)->grab().toImage();
    const QRect device = ToDevice(image, QRect(position, QSize(1, 1)));
    return image.pixelColor(device.topLeft()).alpha();
  }

  /** Whether the veil of cell 'index' shows and paints over the middle of its image. */
  bool IsVeiled(std::size_t index) const
  {
    auto* veil = this->Veil(index);
    if (nullptr == veil || !veil->isVisible())
    {
      return false;
    }
    return this->VeilAlpha(index, this->RenderArea(index).center()) > 0;
  }

  bool HasOutOfRange(std::size_t index, QmitkMxNSyncAxis axis) const
  {
    for (const auto& entry : m_Editor->GetOutOfRange(CellId(index)))
    {
      if (entry.axis == axis)
      {
        return true;
      }
    }
    return false;
  }

  /** Cells 0 and 1 axial in one slice group; cell 1 twenty slices on, past the end of the
   *  eight-slice stack. */
  void ParkCellOne()
  {
    this->ShowEditor();
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Axial);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Axial);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 20);
    QmitkTestPopupProbe::Pump(100);

    const auto projection = m_Editor->GetSliceProjection(CellId(1));
    CPPUNIT_ASSERT_MESSAGE("Precondition: cell 1 is parked past the last slice",
                           projection.has_value() && projection->parked && projection->pastLastSlice);
    CPPUNIT_ASSERT_MESSAGE("Precondition: cell 0 shows the group's slice",
                           !m_Editor->GetSliceProjection(CellId(0))->parked);
  }

  void OutOfRange_ParkedSlice_MarksTheCell()
  {
    this->ParkCellOne();
    this->Overlay(0)->SetRevealProgress(1.0);
    this->Overlay(1)->SetRevealProgress(1.0);
    const QImage parked = this->Painted(1);
    const QImage shown = this->Painted(0);

    CPPUNIT_ASSERT_MESSAGE("The slice number is red",
                           WarningRedPixels(parked, this->Overlay(1)->SliceReadoutRect()) > 0);
    CPPUNIT_ASSERT_MESSAGE("The knob and its chevron are red",
                           WarningRedPixels(parked, this->Overlay(1)->NavigatorBandRect()) > 0);
    CPPUNIT_ASSERT_MESSAGE("The hairline tick is red", WarningRedPixels(parked, this->HairlineRect(1)) > 0);
    const QRect chip = this->Overlay(1)->OutOfRangeChipRect();
    CPPUNIT_ASSERT_MESSAGE("A chip names the parking", chip.isValid() && WarningRedPixels(parked, chip) > 0);
    const QRect stack = this->Overlay(1)->WarningStackRect();
    CPPUNIT_ASSERT_MESSAGE("The slice glyph stands in the warning stack",
                           stack.isValid() && WarningRedPixels(parked, stack) > 0);
    CPPUNIT_ASSERT_MESSAGE("A veil lies over the parked image", this->IsVeiled(1));
    const QRect veiled = this->RenderArea(1);
    CPPUNIT_ASSERT_MESSAGE("stronger at the image's edges than over its middle",
                           this->VeilAlpha(1, QPoint(veiled.left(), veiled.center().y()))
                             > this->VeilAlpha(1, veiled.center()));
    CPPUNIT_ASSERT_MESSAGE("and none over the image at the group's position", !this->IsVeiled(0));

    CPPUNIT_ASSERT_MESSAGE("The cell that shows the group's slice has no red number",
                           0 == WarningRedPixels(shown, this->Overlay(0)->SliceReadoutRect()));
    CPPUNIT_ASSERT_MESSAGE("nor a red knob", 0 == WarningRedPixels(shown, this->Overlay(0)->NavigatorBandRect()));
    CPPUNIT_ASSERT_MESSAGE("nor a red tick", 0 == WarningRedPixels(shown, this->HairlineRect(0)));
    CPPUNIT_ASSERT_MESSAGE("nor a chip or a warning stack",
                           !this->Overlay(0)->OutOfRangeChipRect().isValid()
                             && !this->Overlay(0)->WarningStackRect().isValid());

    // Back within reach, the marks go.
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 0);
    QmitkTestPopupProbe::Pump(100);
    const QImage back = this->Painted(1);
    CPPUNIT_ASSERT_MESSAGE("The chip and the stack go with the parking",
                           !this->Overlay(1)->OutOfRangeChipRect().isValid()
                             && !this->Overlay(1)->WarningStackRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("and so does the red", 0 == WarningRedPixels(back, this->HairlineRect(1)));
  }

  void OutOfRange_LockedSlice_WarnsOfNothing()
  {
    this->ShowEditor();
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Axial);
    m_Editor->SetViewDirection(CellId(1), mitk::AnatomicalPlane::Axial);
    auto* lockedStepper = m_Editor->GetRenderWindowWidget(CellId(1))->GetSliceNavigationController()->GetStepper();
    m_Editor->GetRenderWindowWidget(CellId(1))->GetSliceNavigationController()->SetSliceLocked(true);
    const auto lockedSlice = lockedStepper->GetPos();
    // Twenty slices on, the group's slice for cell 1 lies past the end of the eight-slice stack.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 20);
    QmitkTestPopupProbe::Pump(100);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the locked cell keeps its slice", lockedSlice, lockedStepper->GetPos());

    CPPUNIT_ASSERT_MESSAGE("A locked cell does not follow its group's cut point",
                           !m_Editor->GetSliceProjection(CellId(1)).has_value());
    CPPUNIT_ASSERT_MESSAGE("so it warns of no slice", !this->HasOutOfRange(1, QmitkMxNSyncAxis::Slice));
    CPPUNIT_ASSERT_MESSAGE("and is not veiled", !this->IsVeiled(1));
  }

  void OutOfRange_ZoomLimit_RaisesNoWarning()
  {
    this->ShowEditor();
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "z");
    // A twentieth of the group's zoom: far beyond how much of its plane the cell can show.
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "z", 0.05);
    QmitkTestPopupProbe::Pump(100);
    const auto camera = m_Editor->GetCameraProjection(CellId(1));
    CPPUNIT_ASSERT_MESSAGE("Precondition: cell 1 cannot zoom out that far",
                           camera.has_value() && camera->zoomLimited);

    CPPUNIT_ASSERT_MESSAGE("The limit is no out-of-range entry", !this->HasOutOfRange(1, QmitkMxNSyncAxis::Zoom));
    const QImage limited = this->Painted(1);
    CPPUNIT_ASSERT_MESSAGE("No warning stack", !this->Overlay(1)->WarningStackRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("no chip", !this->Overlay(1)->OutOfRangeChipRect().isValid());
    CPPUNIT_ASSERT_MESSAGE("and no veil", !this->IsVeiled(1));
    CPPUNIT_ASSERT_MESSAGE("and no red slice number",
                           0 == WarningRedPixels(limited, this->Overlay(1)->SliceReadoutRect()));
  }

  void OutOfRange_CrosshairOutsideTheView_WarnsUnlessSwitchedOff()
  {
    this->ShowEditor();
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Axial);
    // Headless, nothing renders: the VTK window has no size of its own, and the camera is not
    // turned parallel, which a render would do first. Without both nothing is ever out of view.
    auto* renderWindow = m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow();
    renderWindow->GetVtkRenderWindow()->SetSize(200, 200);
    renderWindow->GetRenderer()->Resize(200, 200);
    mitk::RenderingManager::GetInstance()->InitializeView(renderWindow->GetVtkRenderWindow(), m_Image->GetTimeGeometry());
    renderWindow->GetRenderer()->PrepareRender();
    const auto center = m_Image->GetGeometry()->GetCenter();
    auto away = center;
    away[0] += 1000.0;
    away[1] += 1000.0;

    m_Editor->SetCursor(CellId(0), center);
    QmitkTestPopupProbe::Pump(100);
    CPPUNIT_ASSERT_MESSAGE("A crosshair in view raises no warning",
                           !this->HasOutOfRange(0, QmitkMxNSyncAxis::Crosshair));

    m_Editor->SetCursor(CellId(0), away);
    QmitkTestPopupProbe::Pump(100);
    CPPUNIT_ASSERT_MESSAGE("Nothing of the crosshair in view raises the warning",
                           this->HasOutOfRange(0, QmitkMxNSyncAxis::Crosshair));
    const QRect stack = this->Overlay(0)->WarningStackRect();
    CPPUNIT_ASSERT_MESSAGE("The crosshair glyph stands in the warning stack",
                           stack.isValid() && WarningRedPixels(this->Painted(0), stack) > 0);

    m_Editor->SetCrosshairVisibility(false);
    QmitkTestPopupProbe::Pump(100);
    CPPUNIT_ASSERT_MESSAGE("A crosshair switched off warns of nothing",
                           !this->HasOutOfRange(0, QmitkMxNSyncAxis::Crosshair));
    CPPUNIT_ASSERT_MESSAGE("and leaves no stack", !this->Overlay(0)->WarningStackRect().isValid());

    m_Editor->SetCrosshairVisibility(true);
    m_Editor->SetCursor(CellId(0), center);
  }

  static bool Covers(const QRegion& mask, const QRect& rect)
  {
    return rect.isValid() && (QRegion(rect) - mask).isEmpty();
  }

  void OutOfRange_MaskedFurnitureKeepsTheMarks()
  {
    // The bottom furniture takes input through a mask, which clips the overlay's painting too.
    this->ParkCellOne();
    auto* overlay = this->MaskOverlay(1);
    QmitkTestPopupProbe::Pump(300);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the mask is up", !overlay->mask().isEmpty());

    const QImage masked = this->Painted(1);
    CPPUNIT_ASSERT_MESSAGE("The mask leaves the warning stack in place",
                           Covers(overlay->mask(), overlay->WarningStackRect()));
    CPPUNIT_ASSERT_MESSAGE("and it is painted", WarningRedPixels(masked, overlay->WarningStackRect()) > 0);
    CPPUNIT_ASSERT_MESSAGE("The mask leaves the chip in place", Covers(overlay->mask(), overlay->OutOfRangeChipRect()));
    CPPUNIT_ASSERT_MESSAGE("and it is painted", WarningRedPixels(masked, overlay->OutOfRangeChipRect()) > 0);

    // The veil covers the whole image, which no input mask can: it lies on a layer that never
    // takes input.
    const auto* veil = this->Veil(1);
    CPPUNIT_ASSERT_MESSAGE("The veil has a layer of its own", nullptr != veil);
    CPPUNIT_ASSERT_MESSAGE("which shows over the parked image", this->IsVeiled(1));
    CPPUNIT_ASSERT_MESSAGE("and takes no input", veil->testAttribute(Qt::WA_TransparentForMouseEvents));
    CPPUNIT_ASSERT_MESSAGE("and has no mask", veil->mask().isEmpty());
  }

  void OutOfRange_PlateBadgeAndTooltip()
  {
    this->ParkCellOne();
    auto* overlay = this->Overlay(1);
    const int box = QmitkMxNCellOverlay::PeekGlyphBoxMin;
    overlay->SetSyncPeek(true, std::nullopt, box);
    overlay->SetPeekProgress(1.0);
    const QImage plate = this->Painted(1);

    const QRect area = this->RenderArea(1);
    const auto layout =
      QmitkMxNCellOverlay::ComputePeekPlate(area.size(), box, -1, QmitkMxNCellOverlay::PeekTextLineHeight(overlay->font()));
    CPPUNIT_ASSERT_MESSAGE("Precondition: the cell hosts a plate", layout.plate.isValid());
    const auto badgeOf = [&](QmitkMxNSyncAxis axis)
    {
      return QmitkMxNCellOverlay::PeekBadgeRect(layout.glyphs[QmitkMxNSyncAxisToSlot(axis)], box)
        .translated(area.topLeft());
    };
    CPPUNIT_ASSERT_MESSAGE("The slice glyph carries the badge",
                           WarningRedPixels(plate, badgeOf(QmitkMxNSyncAxis::Slice)) > 0);
    CPPUNIT_ASSERT_MESSAGE("an axis the cell shows does not",
                           0 == WarningRedPixels(plate, badgeOf(QmitkMxNSyncAxis::Pan)));

    // The plate and the strip read one set of slots: the reason is in the slice slot's tooltip.
    const auto axisSlots =
      m_Editor->GetRenderWindowWidget(CellId(1))->GetUtilityWidget()->GetSyncBarcodeSlots();
    const auto& sliceSlot = axisSlots[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice)];
    CPPUNIT_ASSERT_MESSAGE("The slot carries the warning", !sliceSlot.warning.isEmpty());
    CPPUNIT_ASSERT_MESSAGE("and its tooltip the reason: " + sliceSlot.tooltip.toStdString(),
                           sliceSlot.tooltip.contains(QStringLiteral("past the last slice")));

    overlay->SetSyncPeek(false, std::nullopt, box);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNCellOverlay)
