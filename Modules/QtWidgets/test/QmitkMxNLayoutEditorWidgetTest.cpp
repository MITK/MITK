/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include "QmitkMxNTestSupport.h"

#include <QmitkInfoCard.h>
#include <QmitkMxNArrangeMode.h>
#include <QmitkMxNCellOverlay.h>
#include <QmitkMxNDynamicLayoutDialog.h>
#include <QmitkMxNGroupJoinMode.h>
#include <QmitkMxNLayoutEditorWidget.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkMxNSyncBarcodeWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowUtilityWidget.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkException.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <nlohmann/json.hpp>

#include <QApplication>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPointF>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyleOptionViewItem>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <typeinfo>
#include <utility>
#include <variant>
#include <vector>

/**
 * Drives the layout editor widget's mutation API against a real
 * QmitkMxNMultiWidget (no delegate, no mocks) and asserts the resulting
 * engine link state. The underlying engine behavior itself is covered by
 * QmitkMxNSyncGroupApiTest / QmitkMxNNavLinksTest.
 */
class QmitkMxNLayoutEditorWidgetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNLayoutEditorWidgetTestSuite);

  MITK_TEST(CreateGroup_RegistersEngineGroup);
  MITK_TEST(Assign_EmptyGroup_LinksNavigationBundleByDefault);
  MITK_TEST(Assign_GroupWithDimensions_LinksThoseDimensions);
  MITK_TEST(AssignCells_JoinsEveryGivenCell);
  MITK_TEST(Remove_ClearsEveryDimension);
  MITK_TEST(ApplyDimension_TogglesForAllMembers);
  MITK_TEST(GroupBarcode_TriStateAllNoneSome);
  MITK_TEST(EditorChange_RefreshesCellBarcode);
  MITK_TEST(Selection_TogglesViaEditorAndRoundTrips);
  MITK_TEST(Selection_MoveIsSingleValued);
  MITK_TEST(Rebuild_PopulatesWithoutTouchingLinks);
  MITK_TEST(LayoutShrink_EmitsLayoutChanged);
  MITK_TEST(IncrementalCards_AddKeepsExistingCards);
  MITK_TEST(IncrementalCards_RemoveDropsOnlyItsCard);
  MITK_TEST(IncrementalCards_OrderMatchesEngine);
  MITK_TEST(EmptyGroupCache_TogglesWithoutTouchingEngine);
  MITK_TEST(EmptyGroupCache_AppliedOnFirstAssignmentThenCleared);
  MITK_TEST(EmptyGroup_AxisClickCaches_EvenWithSelection);

  MITK_TEST(NewCell_DefaultLinksWindowingAndLutToMain);
  MITK_TEST(NewCell_FrameIsMonoMain);
  MITK_TEST(Frame_SelectionDivergesFromNav_IsComplex);
  MITK_TEST(Frame_WhollyOneGroup_IsMono);
  MITK_TEST(AssignReplace_ClearsOtherGroupLinks);
  MITK_TEST(Membership_SelectionTieCountsAsMember);
  MITK_TEST(MainCard_Live_AxisClickHomogenizes);
  MITK_TEST(AssignReplace_ReclaimsEmptiedSelectionGroup);
  MITK_TEST(AssignReplace_MultiCellReclaim_OnlyWhenLastLeaves);
  MITK_TEST(MainCard_LinkNavigation_LinksAllCells);
  MITK_TEST(NewCell_BarcodePaintsAppearanceDefault);
  MITK_TEST(LoadedLayout_NoWindowingInjection);

  MITK_TEST(Assign_ReplaceMode_ClearsOthers);
  MITK_TEST(Assign_FillEmptyMode_KeepsLinkedAxes);
  MITK_TEST(Assign_ReplaceMode_DropsASliceTieBackToGlobal);
  MITK_TEST(Remove_PutsSliceAndCrosshairBackOnGlobal);
  MITK_TEST(ToggleAxisOff_PutsSliceAndCrosshairBackOnGlobal);
  MITK_TEST(ToggleAxisOff_OnTheDefaultGroup_UnlinksWindowing);
  MITK_TEST(Remove_FromTheDefaultGroup_UnlinksWindowingAndLut);
  MITK_TEST(Assign_FillEmptyMode_SelectionOnlyWhenResting);
  MITK_TEST(Assign_MergeMode_OverwritesCoveredKeepsRest);
  MITK_TEST(Selection_TogglesForUserGroup);
  MITK_TEST(CardLastUnlink_Cancel_KeepsTheMembers);
  MITK_TEST(CardLastUnlink_Yes_RegisteredGroupStaysEmpty);
  MITK_TEST(CardLastUnlink_Yes_LinkOnlyGroupIsRemoved);
  MITK_TEST(CardUnlink_OtherTieRemains_AsksNothing);
  MITK_TEST(CardLastUnlink_Selection_Asks);
  MITK_TEST(CardUnlink_DefaultGroupSelection_AsksNothing);
  MITK_TEST(CardLastUnlink_DeliveredWhileBusy_IsDropped);
  MITK_TEST(MultiSelect_SurvivesActiveMirror);

  MITK_TEST(NonTrivialConfig_FalseForFreshDefault);
  MITK_TEST(NonTrivialConfig_TrueOnceASecondGroupExists);
  MITK_TEST(NonTrivialSyncConfig_FalseForSingleCustomDefaultGroup);
  MITK_TEST(NonTrivialConfig_TrueForNavigationLinksOnDefaultGroup);
  MITK_TEST(NonTrivialConfig_TrueForUnlinkedSliceOrGlobalOffset);
  MITK_TEST(NonTrivialConfig_TrueForDetachedWindowing);
  MITK_TEST(NonTrivialConfig_FalseAfterACreatedGroupIsDeleted);
  MITK_TEST(MultiTileDrop_AssignsEverySelectedCell);
  MITK_TEST(CardDrop_AskMenuIsParentless);
  MITK_TEST(CardDrop_AskMenuSurvivesCardRemoval);
  MITK_TEST(GridDialog_DynamicLayoutClosesThePickerAndOpensTheDialog);

  MITK_TEST(SyncHighlight_CellsSharingDimensionAxis);
  MITK_TEST(SyncHighlight_CellsSharingSelectionAxis);
  MITK_TEST(ArrangeSelection_ARebindStopsTheOldEditorsMirror);
  MITK_TEST(ArrangeRequests_AssignAndRemoveTheirWindows);

  MITK_TEST(DeleteGroup_RemovesMemberBearingGroup);
  MITK_TEST(DeleteGroup_RemovesEmptyCreatedGroup);
  MITK_TEST(DeleteGroup_RecreatedGroupStartsClean);
  MITK_TEST(DeleteGroup_MainIsNoOp);
  MITK_TEST(DeleteGroup_NotifiesOnce);

  MITK_TEST(Matrix_UnlinkedCellCarriesNoChipOrOffset);
  MITK_TEST(Matrix_IsOnlyAsTallAsItsRows);
  MITK_TEST(Matrix_HeaderGlyphsFollowAPaletteChange);
  MITK_TEST(ArrangeHint_WarnsWhileAWindowIsMaximized);
  MITK_TEST(Matrix_LinkedCellChipNamesGroupAndOffset);
  MITK_TEST(Matrix_AxisAssignAndClearRoundTrip);
  MITK_TEST(Matrix_SelectionAxisClearReturnsToDefault);
  MITK_TEST(Matrix_RegroupKeepsTheAuthoredOffset);
  MITK_TEST(Group_LinkActionsKeepAuthoredOffsets);
  MITK_TEST(Save_NavigationOnlyGroupRoundTripsToItself);
  MITK_TEST(Save_NavigationOnlyGroupStaysRegistered);
  MITK_TEST(DefaultGroup_SurvivesRoundTripWithoutSelectionMembers);
  MITK_TEST(Matrix_OffsetOnUnlinkedCellIsIgnored);
  MITK_TEST(Matrix_SliceRampSpreadsOverCellsInOrder);
  MITK_TEST(Matrix_SliceRampShowsAMovieFrame);
  MITK_TEST(Matrix_TracksAnEditMadeOnTheCards);
  MITK_TEST(Matrix_DetachLeavesNoChipsBehind);
  MITK_TEST(Matrix_CtrlClickOnRowHeaderAddsTheRow);
  MITK_TEST(Matrix_MixedOffsetsReadAsMultiple);
  MITK_TEST(Matrix_MixedOffsetMarkerIsNotWritable);
  MITK_TEST(Matrix_RampHiddenForCellsInDifferentGroups);
  MITK_TEST(Matrix_ColumnGrowsToFitALongGroupName);
  MITK_TEST(Matrix_EditNotifiesTheSyncFurniture);
  MITK_TEST(Matrix_BatchNotifiesOnceForTheWholeGesture);
  MITK_TEST(SyncHighlight_MatrixMarksTheSharedCells);
  MITK_TEST(SyncHighlight_MatrixMarkingClearsWithTheMap);
  MITK_TEST(Matrix_HighlightFadesTheOtherChips);
  MITK_TEST(Offset_CellBarcodeMarksAndWordsTheOffset);
  MITK_TEST(Offset_GroupBarcodeMarksWithoutNumbering);
  MITK_TEST(Offset_WordingIsTheSameOnEverySurface);
  MITK_TEST(ActionBar_NamesTheAxisWithItsGlyph);
  MITK_TEST(ActionBar_OffsetCommitAfterDetachIsHarmless);
  MITK_TEST(Arrange_BatchRemoveNotifiesOnce);
  MITK_TEST(Matrix_OffsetFocusPassWritesNothing);
  MITK_TEST(Matrix_OffsetFocusPassKeepsPrecision);
  MITK_TEST(Matrix_OffsetRealEditWrites);
  MITK_TEST(Matrix_PanOffsetEditKeepsMillimetreFractions);
  MITK_TEST(EmptyGroupCache_DroppedOnceTheGroupGainsAMember);
  MITK_TEST(Matrix_FirstBuildMirrorsThePlateSelection);
  MITK_TEST(Assign_ReplaceDropStartsTheOffsetFresh);
  MITK_TEST(Refresh_DeferredWhileApplyingLayout);
  MITK_TEST(Preset_AppliesToTheDefaultNamedEditor);
  MITK_TEST(Preset_IsRequalifiedForACustomNamedEditor);

  MITK_TEST(ThreeD_CellBarcodeMarksTwoDOnlyAxes);
  MITK_TEST(ThreeD_BackToTwoDRestoresApplicabilityAndHues);
  MITK_TEST(ThreeD_MatrixShowsNotApplicableChips);
  MITK_TEST(ThreeD_GroupWithTwoDMemberIsSolidNotPartial);
  MITK_TEST(ThreeD_AllThreeDGroupShowsNotApplicable);
  MITK_TEST(ThreeD_NotApplicableGroupAxisKeepsLinks);
  MITK_TEST(ThreeD_NotApplicableGroupAxisCreatesNoLinks);
  MITK_TEST(ThreeD_TwoDCellJoiningFreeGroupSkipsOnlyOrientation);
  MITK_TEST(ThreeD_FreeGroupConflictFromMatrixIsReported);
  MITK_TEST(ThreeD_FreeGroupOrientationSlotUnlinksFromStrip);
  MITK_TEST(ThreeD_FreeGroupRelinkKeepsFree);
  MITK_TEST(ThreeD_FreeGroupConflictFromPlateMenuStaysReported);
  MITK_TEST(ThreeD_MatrixChipKeepsPanOffsetOutOfSight);
  MITK_TEST(ThreeD_GroupBarcodeMarksPanOffsetOnlyForConvergingMembers);
  MITK_TEST(ThreeD_ActionBarHidesPanOffsetForThreeDSelection);

  MITK_TEST(SetCellAxisGroup_Time_ThrowsAndKeepsSelection);
  MITK_TEST(ClearCellAxis_Time_ThrowsAndKeepsSelection);
  MITK_TEST(CellAxisTime_WithoutMultiWidget_Throws);
  MITK_TEST(UserCard_TimeSlotIsInert);
  MITK_TEST(EmptyUserCard_TimeTakesNoIntent);
  MITK_TEST(GlobalCard_IsFirstAndReserved);
  MITK_TEST(GlobalCard_ShowsWindowsLinkedOnSliceAndCrosshair);
  MITK_TEST(GlobalCard_IsNoDragSourceOrDropTarget);
  MITK_TEST(GlobalCard_RefusesAssign);
  MITK_TEST(GlobalCard_RefusesSelectionToggle);
  MITK_TEST(GlobalGroup_ActionsChangeNothing);
  MITK_TEST(GlobalGroup_ReinitLeavesGeometry);
  MITK_TEST(GlobalCard_FollowsAStyleSwitch);
  MITK_TEST(GlobalCard_TimeAxisHoversWithoutOfferingAClick);
  MITK_TEST(PlateMenu_OmitsGlobal);
  MITK_TEST(Matrix_PickerOffersGlobalOnSliceAndCrosshairOnly);
  MITK_TEST(Matrix_ContextMenuOffersGlobal);
  MITK_TEST(Matrix_NineColumnsInFamilyOrder);
  MITK_TEST(Matrix_TimeChipIsGlobalAndNotSelectable);
  MITK_TEST(RenameToGlobal_ShowsTheReasonInTheNotice);
  MITK_TEST(ReservedColor_ShowsTheReasonInTheNotice);

  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  std::unique_ptr<QmitkMxNMultiWidget> m_Editor;
  std::unique_ptr<QmitkMxNLayoutEditorWidget> m_Widget;

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DataStorage = mitk::StandaloneDataStorage::New();

    m_Editor = std::make_unique<QmitkMxNMultiWidget>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 3);  // cells: mxn__widget0 .. mxn__widget2

    m_Widget = std::make_unique<QmitkMxNLayoutEditorWidget>();
    m_Widget->SetMultiWidget(m_Editor.get());
  }

  void tearDown() override
  {
    m_Widget.reset();
    m_Editor.reset();
    m_DataStorage = nullptr;
  }

  static QString CellId(std::size_t index)
  {
    return QStringLiteral("mxn__widget") + QString::number(index);
  }

  bool IsLinked(std::size_t cell, QmitkMxNSyncDimension dimension, const std::string& group) const
  {
    const auto link = m_Editor->GetSyncLink(CellId(cell), dimension);
    return link.has_value() && link->group == group;
  }

  /** Fire the coalesced, QTimer::singleShot(0)-deferred card rebuild. Twice, so a
   *  refresh that schedules follow-up work still settles. */
  static void Pump()
  {
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
  }

  /** The barcode slot of a sync dimension. */
  static int AxisIndexOf(QmitkMxNSyncDimension dimension)
  {
    return QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxisOf(dimension));
  }

  /** Raise the "Advanced" face, which is what makes the matrix track the engine
   *  (see QmitkMxNLayoutEditorWidget::AdvancedFaceIsCurrent), and let its build
   *  settle. */
  void RaiseAdvancedFace() const
  {
    auto* faces = m_Widget->findChild<QTabWidget*>(QStringLiteral("QmitkMxNLayoutEditorFaces"));
    CPPUNIT_ASSERT_MESSAGE("The editor has its two faces on a tab widget", nullptr != faces);
    faces->setCurrentIndex(1);
    Pump();
  }

  /** Count SyncLinksChanged over a scope: the signal the per-cell barcodes, frame
   *  colors and cell overlays repaint on, so it is the contract an editor
   *  mutation owes to every surface outside this widget. */
  class SyncNotificationCounter
  {
  public:
    explicit SyncNotificationCounter(QmitkMxNMultiWidget* editor)
    {
      m_Connection = QObject::connect(editor, &QmitkMxNMultiWidget::SyncLinksChanged,
                                      [this]() { ++m_Count; });
    }
    ~SyncNotificationCounter() { QObject::disconnect(m_Connection); }
    SyncNotificationCounter(const SyncNotificationCounter&) = delete;
    SyncNotificationCounter& operator=(const SyncNotificationCounter&) = delete;
    int Count() const { return m_Count; }

  private:
    QMetaObject::Connection m_Connection;
    int m_Count = 0;
  };

  /** The advanced matrix, by its stable object name. */
  QTableWidget* Matrix() const
  {
    auto* matrix =
      m_Widget->findChild<QTableWidget*>(QStringLiteral("QmitkMxNLayoutEditorMatrix"));
    CPPUNIT_ASSERT_MESSAGE("The advanced face holds the matrix", nullptr != matrix);
    return matrix;
  }

  /** Select one matrix cell per (row, axis) pair, as a drag across the grid would. */
  void SelectMatrixCells(const std::vector<std::pair<int, int>>& cells) const
  {
    auto* matrix = Matrix();
    QItemSelection selection;
    for (const auto& [row, axis] : cells)
    {
      const auto index = matrix->model()->index(row, axis);
      selection.select(index, index);
    }
    matrix->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    Pump();
  }

  /** The group's card widget by its stable object name, or nullptr. */
  QWidget* CardFor(const std::string& groupId) const
  {
    return m_Widget->findChild<QWidget*>(
      QStringLiteral("mxnGroupCard__") + QString::fromStdString(groupId));
  }

  /** The group ids of the cards in the order they sit in the card layout, read
   *  through the public layout of the container a card is parented to. */
  QStringList CardOrder() const
  {
    const QString prefix = QStringLiteral("mxnGroupCard__");
    QWidget* container = nullptr;
    for (auto* w : m_Widget->findChildren<QWidget*>())
    {
      if (w->objectName().startsWith(prefix))
      {
        container = w->parentWidget();
        break;
      }
    }
    QStringList order;
    if (nullptr == container || nullptr == container->layout())
    {
      return order;
    }
    auto* layout = container->layout();
    for (int i = 0; i < layout->count(); ++i)
    {
      auto* item = layout->itemAt(i);
      auto* w = (nullptr == item) ? nullptr : item->widget();
      if (nullptr != w && w->objectName().startsWith(prefix))
      {
        order << w->objectName().mid(prefix.length());
      }
    }
    return order;
  }

  void CreateGroup_RegistersEngineGroup()
  {
    const auto id = m_Widget->CreateGroup();
    CPPUNIT_ASSERT(!id.empty());

    const auto infos = m_Editor->GetSyncGroupInfos();
    const auto found = std::any_of(infos.begin(), infos.end(),
                                   [&id](const auto& info) { return info.id == id; });
    CPPUNIT_ASSERT_MESSAGE("A created group must appear in the group registry", found);
  }

  void Assign_EmptyGroup_LinksNavigationBundleByDefault()
  {
    const auto id = m_Widget->CreateGroup();

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);

    for (std::size_t cell : { std::size_t(0), std::size_t(1) })
    {
      for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                    QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
      {
        CPPUNIT_ASSERT_MESSAGE("Joining an empty group links the navigation bundle",
                               IsLinked(cell, dimension, id));
      }
      CPPUNIT_ASSERT_MESSAGE("Windowing is not part of the navigation bundle",
                             !IsLinked(cell, QmitkMxNSyncDimension::Windowing, id));
    }
    CPPUNIT_ASSERT_MESSAGE("A non-member keeps showing the global position",
                           IsLinked(2, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
  }

  void Assign_GroupWithDimensions_LinksThoseDimensions()
  {
    // Group already synchronizes windowing only (established via cell 0).
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing, "wl");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, "wl");

    CPPUNIT_ASSERT(IsLinked(1, QmitkMxNSyncDimension::Windowing, "wl"));
    CPPUNIT_ASSERT_MESSAGE("Joining follows the group's existing dimension set, not the bundle",
                           !IsLinked(1, QmitkMxNSyncDimension::Slice, "wl"));
  }

  void AssignCells_JoinsEveryGivenCell()
  {
    // The drag-and-drop / assign-selection path.
    const auto id = m_Widget->CreateGroup();

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(2) }, id);

    CPPUNIT_ASSERT(IsLinked(0, QmitkMxNSyncDimension::Slice, id));
    CPPUNIT_ASSERT(IsLinked(2, QmitkMxNSyncDimension::Slice, id));
    CPPUNIT_ASSERT_MESSAGE("The unassigned cell keeps showing the global position",
                           IsLinked(1, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
  }

  void Remove_ClearsEveryDimension()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "other");

    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0) }, "nav");

    CPPUNIT_ASSERT_MESSAGE("Leaving puts the slice back where a new cell rests",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
    CPPUNIT_ASSERT_MESSAGE("Leaving puts the windowing back on the default group, where a new cell rests",
                           IsLinked(0, QmitkMxNSyncDimension::Windowing, "main"));
    CPPUNIT_ASSERT_MESSAGE("Links to other groups survive leaving",
                           IsLinked(0, QmitkMxNSyncDimension::Zoom, "other"));
  }

  void ApplyDimension_TogglesForAllMembers()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");

    m_Widget->ApplyDimensionToGroup("nav", QmitkMxNSyncDimension::Windowing, true);
    CPPUNIT_ASSERT(IsLinked(0, QmitkMxNSyncDimension::Windowing, "nav"));
    CPPUNIT_ASSERT(IsLinked(1, QmitkMxNSyncDimension::Windowing, "nav"));
    CPPUNIT_ASSERT_MESSAGE("A non-member keeps its default 'main' windowing link, untouched by the group toggle",
                           IsLinked(2, QmitkMxNSyncDimension::Windowing, "main"));

    m_Widget->ApplyDimensionToGroup("nav", QmitkMxNSyncDimension::Windowing, false);
    CPPUNIT_ASSERT_MESSAGE("Switching windowing off puts the members back on the default group",
                           IsLinked(0, QmitkMxNSyncDimension::Windowing, "main")
                             && IsLinked(1, QmitkMxNSyncDimension::Windowing, "main"));
    CPPUNIT_ASSERT_MESSAGE("Disabling a dimension keeps the membership dimension",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "nav"));
  }

  void GroupBarcode_TriStateAllNoneSome()
  {
    // The group perspective is tri-state per axis over the group's members:
    // all linked, none linked, or some. Link Slice on all three cells, Pan on
    // only two, and leave Windowing unlinked; the group header's slots must read
    // solid / dashed / gap respectively.
    const auto id = m_Widget->CreateGroup();
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      m_Editor->SetSyncLink(CellId(cell), QmitkMxNSyncDimension::Slice, id);
    }
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, id);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, id);

    const auto slotIndex = [](QmitkMxNSyncDimension dimension) { return AxisIndexOf(dimension); };

    const auto axisSlots = m_Widget->BuildGroupBarcodeSlots(id);
    CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount,
                         static_cast<int>(axisSlots.size()));

    const auto& sliceSlot = axisSlots[slotIndex(QmitkMxNSyncDimension::Slice)];
    CPPUNIT_ASSERT_MESSAGE("all members linked on Slice -> solid",
                           sliceSlot.color.isValid() && !sliceSlot.partial);

    const auto& panSlot = axisSlots[slotIndex(QmitkMxNSyncDimension::Pan)];
    CPPUNIT_ASSERT_MESSAGE("some but not all members linked on Pan -> partial",
                           panSlot.color.isValid() && panSlot.partial);

    const auto& windowingSlot = axisSlots[slotIndex(QmitkMxNSyncDimension::Windowing)];
    CPPUNIT_ASSERT_MESSAGE("no members linked on Windowing -> gap",
                           !windowingSlot.color.isValid());
  }

  void EditorChange_RefreshesCellBarcode()
  {
    // An edit made in the layout editor must refresh the per-cell utility-strip
    // barcode, not just the editor's own view; the editor's mutators route
    // through RefreshSyncControls (SyncLinksChanged) for that. A fresh cell
    // already links Windowing to "main", so only the slot's colour tells the
    // refreshed barcode from the stale one.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Widget->ApplyDimensionToGroup("nav", QmitkMxNSyncDimension::Windowing, true);

    const auto cell = m_Editor->GetRenderWindowWidget(CellId(0));
    CPPUNIT_ASSERT(nullptr != cell);
    auto* utility = cell->GetUtilityWidget();
    CPPUNIT_ASSERT(nullptr != utility);
    auto* barcode = utility->findChild<QmitkMxNSyncBarcodeWidget*>();
    CPPUNIT_ASSERT(nullptr != barcode);

    const int windowingSlot = AxisIndexOf(QmitkMxNSyncDimension::Windowing);

    const QColor navHue = m_Editor->GetSyncGroupColor("nav");
    CPPUNIT_ASSERT_MESSAGE("The two groups must be told apart by hue",
                           navHue != m_Editor->GetSyncGroupColor("main"));
    const auto axisSlots = barcode->Slots();
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "An editor dimension toggle must refresh the cell's barcode without a manual refresh",
      navHue.name().toStdString(), axisSlots[windowingSlot].color.name().toStdString());
  }

  void Selection_TogglesViaEditorAndRoundTrips()
  {
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);  // nav-links them

    m_Widget->ApplySelectionToGroup(id, true);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Enabling selection joins the members' selection group",
                                 id, m_Editor->GetCellSelectionGroup(CellId(0)));
    CPPUNIT_ASSERT_EQUAL(id, m_Editor->GetCellSelectionGroup(CellId(1)));
    CPPUNIT_ASSERT_MESSAGE("A non-member keeps the default selection group",
                           m_Editor->GetCellSelectionGroup(CellId(2)) != id);

    // The selection group survives a layout-document round-trip like any axis.
    const auto doc = m_Editor->SerializeLayout();
    m_Editor->ApplyLayout(doc);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Selection group survives serialize/apply",
                                 id, m_Editor->GetCellSelectionGroup(CellId(0)));
    CPPUNIT_ASSERT_EQUAL(id, m_Editor->GetCellSelectionGroup(CellId(1)));

    m_Widget->ApplySelectionToGroup(id, false);
    CPPUNIT_ASSERT_MESSAGE("Disabling selection returns the cell to the default group",
                           m_Editor->GetCellSelectionGroup(CellId(0)) != id);
  }

  void Selection_MoveIsSingleValued()
  {
    // Cell 0 belongs to two groups on different dimensions, so it is a member of
    // both for the selection toggle.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "A");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "B");

    m_Widget->ApplySelectionToGroup("A", true);
    CPPUNIT_ASSERT_EQUAL(std::string("A"), m_Editor->GetCellSelectionGroup(CellId(0)));

    // Selection is single-valued per cell: enabling it on B moves the cell.
    m_Widget->ApplySelectionToGroup("B", true);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The cell's single selection group moves A -> B",
                                 std::string("B"), m_Editor->GetCellSelectionGroup(CellId(0)));
  }

  void Rebuild_PopulatesWithoutTouchingLinks()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");

    // Let the coalesced rebuild run (registered via SetMultiWidget and the
    // engine's change signals).
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();

    CPPUNIT_ASSERT_MESSAGE("A rebuild must not mutate engine state",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "nav")
                             && IsLinked(1, QmitkMxNSyncDimension::Slice, "nav"));
    CPPUNIT_ASSERT_MESSAGE("The rebuild shows the default group's card", nullptr != CardFor("main"));
    CPPUNIT_ASSERT_MESSAGE("The rebuild shows the new group's card", nullptr != CardFor("nav"));
  }

  void LayoutShrink_EmitsLayoutChanged()
  {
    // Removing cells through the layout controls must notify layout-tracking
    // furniture; a silent shrink leaves e.g. the layout editor rendering
    // dead cells.
    int layoutChanges = 0;
    const auto conn = QObject::connect(m_Editor.get(), &QmitkMxNMultiWidget::LayoutChanged,
                                       [&layoutChanges]() { ++layoutChanges; });

    m_Editor->SetLayout(1, 2);

    QObject::disconnect(conn);
    CPPUNIT_ASSERT_MESSAGE("Shrinking the layout must emit LayoutChanged", layoutChanges >= 1);
  }

  void IncrementalCards_AddKeepsExistingCards()
  {
    Pump();
    CPPUNIT_ASSERT(nullptr != CardFor("main"));

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "alpha");
    Pump();
    auto* mainCard = CardFor("main");
    auto* alphaCard = CardFor("alpha");
    CPPUNIT_ASSERT(nullptr != mainCard);
    CPPUNIT_ASSERT(nullptr != alphaCard);

    // Adding a third group must not destroy or recreate the existing cards.
    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, "beta");
    Pump();
    CPPUNIT_ASSERT_MESSAGE("The 'main' card must survive an add", mainCard == CardFor("main"));
    CPPUNIT_ASSERT_MESSAGE("The 'alpha' card must survive an add", alphaCard == CardFor("alpha"));
    CPPUNIT_ASSERT_MESSAGE("The new 'beta' card must exist", nullptr != CardFor("beta"));
  }

  void IncrementalCards_RemoveDropsOnlyItsCard()
  {
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "alpha");
    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, "beta");
    Pump();
    auto* mainCard = CardFor("main");
    auto* betaCard = CardFor("beta");
    CPPUNIT_ASSERT(nullptr != CardFor("alpha"));
    CPPUNIT_ASSERT(nullptr != mainCard);
    CPPUNIT_ASSERT(nullptr != betaCard);

    // Unlinking alpha's only member drops it from the group set.
    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0) }, "alpha");
    Pump();
    CPPUNIT_ASSERT_MESSAGE("The removed group's card must be gone", nullptr == CardFor("alpha"));
    CPPUNIT_ASSERT_MESSAGE("Other cards survive a remove (moved, not recreated)",
                           mainCard == CardFor("main"));
    CPPUNIT_ASSERT_MESSAGE("Other cards survive a remove (moved, not recreated)",
                           betaCard == CardFor("beta"));
  }

  void IncrementalCards_OrderMatchesEngine()
  {
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "alpha");
    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, "beta");
    Pump();

    // The reserved group's card leads; the user's groups follow in engine order.
    QStringList expected{ QStringLiteral("global") };
    for (const auto& info : m_Editor->GetSyncGroupInfos())
    {
      expected << QString::fromStdString(info.id);
    }
    CPPUNIT_ASSERT_EQUAL(expected.join(QStringLiteral(",")).toStdString(),
                         CardOrder().join(QStringLiteral(",")).toStdString());
  }

  void EmptyGroupCache_TogglesWithoutTouchingEngine()
  {
    const auto group = m_Widget->CreateGroup();
    CPPUNIT_ASSERT(!group.empty());
    Pump();

    // An axis click on this empty group toggles the intent cache, not the
    // engine.
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);
    const int windowingAxis = AxisIndexOf(QmitkMxNSyncDimension::Windowing);
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Windowing);

    // The barcode reflects exactly those two axes as linked (a valid hue).
    const auto barcodeSlots = m_Widget->BuildGroupBarcodeSlots(group);
    CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount,
                         static_cast<int>(barcodeSlots.size()));
    for (int i = 0; i < barcodeSlots.size(); ++i)
    {
      const bool expectedOn = (i == sliceAxis || i == windowingAxis);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Cache toggle sets exactly the toggled axes",
                                   expectedOn, barcodeSlots[i].color.isValid());
    }

    // The engine is untouched: no cell links or selects the group.
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      for (const auto dimension : QmitkMxNAllSyncDimensions)
      {
        CPPUNIT_ASSERT_MESSAGE("Cache toggle must not mutate the engine",
                               !IsLinked(cell, dimension, group));
      }
      CPPUNIT_ASSERT_MESSAGE("Cache toggle must not set a selection group",
                             m_Editor->GetCellSelectionGroup(CellId(cell)) != group);
    }

    // Toggling both axes back off returns the barcode to all-gap.
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Windowing);
    for (const auto& slot : m_Widget->BuildGroupBarcodeSlots(group))
    {
      CPPUNIT_ASSERT_MESSAGE("Toggling every axis back off clears the displayed intent",
                             !slot.color.isValid());
    }
  }

  void EmptyGroupCache_AppliedOnFirstAssignmentThenCleared()
  {
    const auto group = m_Widget->CreateGroup();
    Pump();
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);  // cache Slice only

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, group);

    // Exactly the cached axis lands - not the navigation-bundle default.
    CPPUNIT_ASSERT_MESSAGE("The cached Slice axis is applied to the assigned window",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, group));
    for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                  QmitkMxNSyncDimension::Crosshair })
    {
      CPPUNIT_ASSERT_MESSAGE("Only the cached axis is applied, not the nav-bundle default",
                             !IsLinked(0, dimension, group));
    }

    // The cache was cleared: emptying the group again shows an all-gap barcode
    // rather than the flushed intent re-appearing.
    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0) }, group);
    for (const auto& slot : m_Widget->BuildGroupBarcodeSlots(group))
    {
      CPPUNIT_ASSERT_MESSAGE("A flushed cache must not re-appear when the group empties",
                             !slot.color.isValid());
    }
  }

  void EmptyGroup_AxisClickCaches_EvenWithSelection()
  {
    const auto group = m_Widget->CreateGroup();
    Pump();

    // Make widget1 the active window; the editor mirrors that into the window
    // selection. Configuring an empty group must still only toggle the intent
    // cache - it must NOT assign the active/selected cell to the group.
    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(CellId(1)));

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);

    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      CPPUNIT_ASSERT_MESSAGE("Configuring an empty group must not assign the selected cell",
                             !IsLinked(cell, QmitkMxNSyncDimension::Slice, group));
      CPPUNIT_ASSERT_MESSAGE("Configuring an empty group must not set a cell's selection group",
                             m_Editor->GetCellSelectionGroup(CellId(cell)) != group);
    }
    // The click cached the axis instead (visible through the group's barcode).
    const auto axisSlots = m_Widget->BuildGroupBarcodeSlots(group);
    CPPUNIT_ASSERT_MESSAGE("The clicked axis is cached, shown on the group barcode",
                           axisSlots[AxisIndexOf(QmitkMxNSyncDimension::Slice)].color.isValid());
  }

  void Selection_TogglesForUserGroup()
  {
    // The data-selection axis toggles on/off for a non-default group like any
    // other axis (this is the empty-group path's non-empty counterpart).
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "G");  // cell 0 is a member of G

    m_Widget->ToggleGroupAxis("G", QmitkMxNSyncAxis::Selection);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Toggling the selection axis on links the member's selection to the group",
                                 std::string("G"), m_Editor->GetCellSelectionGroup(CellId(0)));

    m_Widget->ToggleGroupAxis("G", QmitkMxNSyncAxis::Selection);
    CPPUNIT_ASSERT_MESSAGE("Toggling it off returns the member to the default selection group",
                           m_Editor->GetCellSelectionGroup(CellId(0)) != "G");
  }

  // --- Confirmation before the card's last unlink -------------------------------

  /** Clicks 'axis' on the card strip of 'groupId' and answers every message box that comes up
   *  with 'answer'; returns the texts of the boxes seen. */
  QStringList ClickCardAxis(const std::string& groupId, QmitkMxNSyncAxis axis, QMessageBox::StandardButton answer)
  {
    Pump();
    auto* card = CardFor(groupId);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the group has a card", nullptr != card);
    auto* strip = card->findChild<QmitkMxNSyncBarcodeWidget*>();
    CPPUNIT_ASSERT_MESSAGE("Precondition: the card has an axis strip", nullptr != strip);

    QStringList texts;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, [&texts, answer]()
    {
      if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()); nullptr != box)
      {
        texts.append(box->text());
        box->button(answer)->click();
      }
    });
    poll.start();
    emit strip->AxisClicked(QmitkMxNSyncAxisToSlot(axis));
    // A click that asks is posted, so its dialog comes up in this pump.
    Pump();
    poll.stop();
    Pump();
    return texts;
  }

  /** Identifies the last-unlink box by its text: macOS message boxes have no window title. */
  static bool IsLastUnlinkText(const QString& text)
  {
    return text.contains(QStringLiteral("No other axis ties its windows to this group"));
  }

  void CardLastUnlink_Cancel_KeepsTheMembers()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "G");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "G");

    const auto texts = this->ClickCardAxis("G", QmitkMxNSyncAxis::Zoom, QMessageBox::Cancel);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Unlinking the only axis that ties the windows asks once", 1,
                                 static_cast<int>(texts.size()));
    CPPUNIT_ASSERT_MESSAGE("The box is the last-unlink confirmation, not some other one",
                           IsLastUnlinkText(texts.front()));
    CPPUNIT_ASSERT_MESSAGE("Cancel keeps both windows in the group",
                           IsLinked(0, QmitkMxNSyncDimension::Zoom, "G") && IsLinked(1, QmitkMxNSyncDimension::Zoom, "G"));
  }

  void CardLastUnlink_Yes_RegisteredGroupStaysEmpty()
  {
    const auto group = m_Widget->CreateGroup();
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, group);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, group);

    const auto texts = this->ClickCardAxis(group, QmitkMxNSyncAxis::Zoom, QMessageBox::Yes);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The last unlink asks once", 1, static_cast<int>(texts.size()));
    CPPUNIT_ASSERT_MESSAGE("Yes unlinks both windows",
                           !IsLinked(0, QmitkMxNSyncDimension::Zoom, group) && !IsLinked(1, QmitkMxNSyncDimension::Zoom, group));
    CPPUNIT_ASSERT_MESSAGE("A group created with \"+ Group\" stays as an empty card", nullptr != CardFor(group));
  }

  void CardLastUnlink_Yes_LinkOnlyGroupIsRemoved()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "G");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "G");

    const auto texts = this->ClickCardAxis("G", QmitkMxNSyncAxis::Zoom, QMessageBox::Yes);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The last unlink asks once", 1, static_cast<int>(texts.size()));
    const auto infos = m_Editor->GetSyncGroupInfos();
    CPPUNIT_ASSERT_MESSAGE("A group only its links defined is gone",
                           std::none_of(infos.begin(), infos.end(), [](const auto& info) { return "G" == info.id; }));
    CPPUNIT_ASSERT_MESSAGE("and so is its card", nullptr == CardFor("G"));
  }

  void CardUnlink_OtherTieRemains_AsksNothing()
  {
    for (const std::size_t cell : { 0, 1 })
    {
      m_Editor->SetSyncLink(CellId(cell), QmitkMxNSyncDimension::Zoom, "G");
      m_Editor->SetSyncLink(CellId(cell), QmitkMxNSyncDimension::Pan, "G");
    }

    const auto texts = this->ClickCardAxis("G", QmitkMxNSyncAxis::Zoom, QMessageBox::Cancel);

    CPPUNIT_ASSERT_MESSAGE("Pan still ties the windows, so nothing asks", texts.isEmpty());
    CPPUNIT_ASSERT_MESSAGE("Zoom is unlinked",
                           !IsLinked(0, QmitkMxNSyncDimension::Zoom, "G") && !IsLinked(1, QmitkMxNSyncDimension::Zoom, "G"));
    CPPUNIT_ASSERT_MESSAGE("and both windows stay in the group",
                           IsLinked(0, QmitkMxNSyncDimension::Pan, "G") && IsLinked(1, QmitkMxNSyncDimension::Pan, "G"));
  }

  void CardLastUnlink_Selection_Asks()
  {
    const auto group = m_Widget->CreateGroup();
    m_Editor->SetCellSelectionGroup(CellId(0), group);
    m_Editor->SetCellSelectionGroup(CellId(1), group);

    const auto texts = this->ClickCardAxis(group, QmitkMxNSyncAxis::Selection, QMessageBox::Cancel);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Unlinking the data selection that alone ties the windows asks once", 1,
                                 static_cast<int>(texts.size()));
    CPPUNIT_ASSERT_MESSAGE("Cancel keeps both windows in the group",
                           group == m_Editor->GetCellSelectionGroup(CellId(0))
                             && group == m_Editor->GetCellSelectionGroup(CellId(1)));
  }

  void CardUnlink_DefaultGroupSelection_AsksNothing()
  {
    // New windows are on the default group for level/window and colormap too; without them,
    // only the data selection ties them, which the default group never gives up.
    const auto defaultGroup = m_Editor->GetDefaultSyncGroupName();
    for (const std::size_t cell : { 0, 1, 2 })
    {
      m_Editor->ClearSyncLink(CellId(cell), QmitkMxNSyncDimension::Windowing);
      m_Editor->ClearSyncLink(CellId(cell), QmitkMxNSyncDimension::Lut);
      CPPUNIT_ASSERT_MESSAGE("Precondition: the window is on the default group by its data selection",
                             defaultGroup == m_Editor->GetCellSelectionGroup(CellId(cell)));
    }

    const auto texts = this->ClickCardAxis(defaultGroup, QmitkMxNSyncAxis::Selection, QMessageBox::Cancel);

    CPPUNIT_ASSERT_MESSAGE("The click takes no window out of the default group, so nothing asks", texts.isEmpty());
    for (const std::size_t cell : { 0, 1, 2 })
    {
      CPPUNIT_ASSERT_EQUAL(defaultGroup, m_Editor->GetCellSelectionGroup(CellId(cell)));
    }
  }

  void CardLastUnlink_DeliveredWhileBusy_IsDropped()
  {
    // A click that asks is posted. A layout change that starts before it is delivered pumps the
    // event loop while the cell tree is half built, and replaces the clicked card.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, "G");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "G");
    Pump();
    auto* card = CardFor("G");
    CPPUNIT_ASSERT_MESSAGE("Precondition: the group has a card", nullptr != card);
    auto* strip = card->findChild<QmitkMxNSyncBarcodeWidget*>();
    CPPUNIT_ASSERT_MESSAGE("Precondition: the card has an axis strip", nullptr != strip);

    QStringList texts;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, [&texts]()
    {
      if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()); nullptr != box)
      {
        texts.append(box->text());
        box->button(QMessageBox::Yes)->click();
      }
    });
    poll.start();
    emit strip->AxisClicked(QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Zoom));
    m_Editor->ShowLayoutLoadFeedback();
    Pump();
    const bool askedWhileBusy = !texts.isEmpty();
    const bool linkedWhileBusy =
      IsLinked(0, QmitkMxNSyncDimension::Zoom, "G") && IsLinked(1, QmitkMxNSyncDimension::Zoom, "G");
    m_Editor->HideLayoutLoadFeedback();

    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 200)
    {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    poll.stop();

    CPPUNIT_ASSERT_MESSAGE("Nothing asks while a layout is being applied", !askedWhileBusy);
    CPPUNIT_ASSERT_MESSAGE("and no link changes", linkedWhileBusy);
    CPPUNIT_ASSERT_MESSAGE("The click is dropped, not asked once the load is over", texts.isEmpty());
    CPPUNIT_ASSERT_MESSAGE("Both windows stay in the group",
                           IsLinked(0, QmitkMxNSyncDimension::Zoom, "G") && IsLinked(1, QmitkMxNSyncDimension::Zoom, "G"));
  }

  // --- Selection as an axis, "main" default, Replace join ----------------------

  void NewCell_DefaultLinksWindowingAndLutToMain()
  {
    // A fresh interactive cell auto-links the appearance axes to "main" so its
    // level/window and LUT stay inside the editor's group instead of the classic
    // node-global write, and shows the global position on slice and crosshair.
    // The other axes stay unlinked; selection is "main".
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      CPPUNIT_ASSERT_MESSAGE("A fresh cell links Windowing to 'main'",
                             IsLinked(cell, QmitkMxNSyncDimension::Windowing, "main"));
      CPPUNIT_ASSERT_MESSAGE("A fresh cell links LUT to 'main'",
                             IsLinked(cell, QmitkMxNSyncDimension::Lut, "main"));
      CPPUNIT_ASSERT_MESSAGE("A fresh cell links Slice to 'global'",
                             IsLinked(cell, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
      CPPUNIT_ASSERT_MESSAGE("A fresh cell links Crosshair to 'global'",
                             IsLinked(cell, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId));
      for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                    QmitkMxNSyncDimension::Orientation })
      {
        CPPUNIT_ASSERT_MESSAGE("A fresh cell leaves pan, zoom and orientation unlinked",
                               !m_Editor->GetSyncLink(CellId(cell), dimension).has_value());
      }
      CPPUNIT_ASSERT_EQUAL_MESSAGE("A fresh cell's selection group is 'main'",
                                   std::string("main"), m_Editor->GetCellSelectionGroup(CellId(cell)));
    }
  }

  void NewCell_FrameIsMonoMain()
  {
    // The fresh cell reads a solid "main" frame: it links Windowing, LUT, and
    // selection to "main", so the frame resolves to Mono("main").
    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("A fresh cell's frame is Mono",
                           QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT_MESSAGE("A fresh cell's frame hue is 'main's color",
                           identity.hue == m_Editor->GetSyncGroupColor("main"));
  }

  void Frame_SelectionDivergesFromNav_IsComplex()
  {
    // Selection is a frame axis too: a cell whose navigation/intensity axes all
    // name one group but whose selection stays on "main" is an honest split ->
    // Complex (gray). With selection excluded it would misread as Mono.
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      m_Editor->ClearSyncLink(CellId(0), dimension);
    }
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "X");  // nav on X, selection still main

    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("Nav on X but selection on 'main' spans two groups -> Complex",
                           QmitkMxNMultiWidget::CellGroupIdentityKind::Complex == identity.kind);
  }

  void Frame_WhollyOneGroup_IsMono()
  {
    // A cell wholly on one group across all its axes reads Mono.
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      m_Editor->ClearSyncLink(CellId(0), dimension);
    }
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "X");
    m_Editor->SetCellSelectionGroup(CellId(0), "X");

    const auto identity = m_Editor->ResolveCellGroupIdentity(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("All axes on X -> Mono(X)",
                           QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT_MESSAGE("Mono hue is X's color",
                           identity.hue == m_Editor->GetSyncGroupColor("X"));
  }

  void AssignReplace_ClearsOtherGroupLinks()
  {
    // The default join mode is Replace: assigning a cell to a group drops its
    // ties to every other group, so it ends synchronized only on the target and
    // on the groups where a new window rests.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "X");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing, "Y");
    // Give G a known synchronized dimension (Slice) via a second cell.
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "G");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G");

    CPPUNIT_ASSERT_MESSAGE("Replace links the target group's dimension",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "G"));
    CPPUNIT_ASSERT_MESSAGE("Replace clears the cell's link to another group (Pan/X)",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan).has_value());
    CPPUNIT_ASSERT_MESSAGE("Replace puts the cell's windowing back on the default group (Windowing/Y)",
                           IsLinked(0, QmitkMxNSyncDimension::Windowing, m_Editor->GetDefaultSyncGroupName()));
  }

  void Membership_SelectionTieCountsAsMember()
  {
    // Membership counts the selection tie: a cell tied to a group
    // only through data selection is a member, so a group axis toggle reaches it.
    // Driven through the public ApplyDimensionToGroup, whose members come from
    // GroupMembers.
    m_Editor->SetCellSelectionGroup(CellId(0), "S");  // sole tie to S is selection

    m_Widget->ApplyDimensionToGroup("S", QmitkMxNSyncDimension::Slice, true);

    CPPUNIT_ASSERT_MESSAGE("A selection-only member is reached by a group dimension toggle",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "S"));
  }

  void MainCard_Live_AxisClickHomogenizes()
  {
    // With every cell a member of "main" (via the appearance axes), the "main"
    // card is a live group: an axis-glyph click homogenizes that axis across all
    // members rather than toggling an empty-group intent cache.
    m_Widget->ToggleGroupAxis("main", QmitkMxNSyncAxis::Slice);

    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      CPPUNIT_ASSERT_MESSAGE("Clicking Slice on the live 'main' card links every cell",
                             IsLinked(cell, QmitkMxNSyncDimension::Slice, "main"));
    }
  }

  void AssignReplace_ReclaimsEmptiedSelectionGroup()
  {
    // A Replace drop reverts the cell's selection to "main"; when that was the
    // last tie to a method-allocated group, the group is reclaimed and drops out
    // of the registry. Pins the intended reclaim (not a leak).
    m_Editor->SetCellSelectionGroup(CellId(0), "H");  // allocates selection group H
    const auto hasH = [this]()
    {
      const auto infos = m_Editor->GetSyncGroupInfos();
      return std::any_of(infos.begin(), infos.end(), [](const auto& info) { return info.id == "H"; });
    };
    CPPUNIT_ASSERT_MESSAGE("H exists once a cell selects it", hasH());

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G");  // Replace: reverts selection to main

    CPPUNIT_ASSERT_MESSAGE("H is reclaimed when its last selection tie leaves", !hasH());
  }

  void AssignReplace_MultiCellReclaim_OnlyWhenLastLeaves()
  {
    // Two cells share a method-allocated selection group; a replace of the first
    // must not reclaim it while the second still holds it - only the last tie
    // leaving reclaims. Guards the per-cell reclaim ordering the single-cell test
    // cannot exercise.
    m_Editor->SetCellSelectionGroup(CellId(0), "H");
    m_Editor->SetCellSelectionGroup(CellId(1), "H");
    const auto hasH = [this]()
    {
      const auto infos = m_Editor->GetSyncGroupInfos();
      return std::any_of(infos.begin(), infos.end(), [](const auto& info) { return info.id == "H"; });
    };
    CPPUNIT_ASSERT_MESSAGE("H exists while two cells select it", hasH());

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G");
    CPPUNIT_ASSERT_MESSAGE("H survives while the other cell still selects it", hasH());

    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, "G");
    CPPUNIT_ASSERT_MESSAGE("H is reclaimed once its last selection tie leaves", !hasH());
  }

  void MainCard_LinkNavigation_LinksAllCells()
  {
    // "main" is a live members-bearing group (every cell, via the appearance
    // axes), so its "Link navigation" action links the navigation bundle across
    // every cell, so the main card's actions reach the whole editor.
    m_Widget->LinkNavigationBundle("main");

    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                    QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
      {
        CPPUNIT_ASSERT_MESSAGE("Link navigation on the live 'main' card links every cell",
                               IsLinked(cell, dimension, "main"));
      }
    }
  }

  void NewCell_BarcodePaintsAppearanceDefault()
  {
    // The fresh cell's utility-strip barcode reflects the "main" appearance
    // default with no intervening mutation: SetLayout emits LayoutChanged after
    // creating the cells with their default links, which refreshes the barcodes.
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(0));
    CPPUNIT_ASSERT(nullptr != cell);
    auto* utility = cell->GetUtilityWidget();
    CPPUNIT_ASSERT(nullptr != utility);
    auto* barcode = utility->findChild<QmitkMxNSyncBarcodeWidget*>();
    CPPUNIT_ASSERT(nullptr != barcode);

    const auto axisSlots = barcode->Slots();
    const int windowingSlot = AxisIndexOf(QmitkMxNSyncDimension::Windowing);
    const int lutSlot = AxisIndexOf(QmitkMxNSyncDimension::Lut);
    CPPUNIT_ASSERT_MESSAGE("A fresh cell's Windowing barcode slot is filled (main hue), no manual refresh",
                           axisSlots[windowingSlot].color.isValid());
    CPPUNIT_ASSERT_MESSAGE("A fresh cell's LUT barcode slot is filled (main hue), no manual refresh",
                           axisSlots[lutSlot].color.isValid());
  }

  void LoadedLayout_NoWindowingInjection()
  {
    // The appearance default lives in the interactive create path only. A
    // document that declares no Windowing/LUT link must round-trip verbatim -
    // ApplyLayout injects nothing, and serialize/apply is identity.
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      m_Editor->ClearSyncLink(CellId(cell), QmitkMxNSyncDimension::Windowing);
      m_Editor->ClearSyncLink(CellId(cell), QmitkMxNSyncDimension::Lut);
    }
    m_Editor->ApplyLayout(m_Editor->SerializeLayout());  // "load" the appearance-link-free document

    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      CPPUNIT_ASSERT_MESSAGE("ApplyLayout injects no Windowing link a document did not declare",
                             !m_Editor->GetSyncLink(CellId(cell), QmitkMxNSyncDimension::Windowing).has_value());
      CPPUNIT_ASSERT_MESSAGE("ApplyLayout injects no LUT link a document did not declare",
                             !m_Editor->GetSyncLink(CellId(cell), QmitkMxNSyncDimension::Lut).has_value());
    }

    // Round-trip identity from a loaded state onward - a fixpoint, robust to the
    // SetLayout-vs-ApplyLayout normalization of the initial grid.
    const auto loaded = m_Editor->SerializeLayout();
    m_Editor->ApplyLayout(loaded);
    CPPUNIT_ASSERT_MESSAGE("A loaded layout round-trips to itself",
                           loaded == m_Editor->SerializeLayout());
  }

  // --- The FillEmpty and MergeOverwriteCollisions join modes -------------------

  void Assign_ReplaceMode_ClearsOthers()
  {
    // Explicit Replace matches the default: the cell's links to other groups are
    // cleared, so it ends synchronized only on the target.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "X");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "G");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G", QmitkMxNGroupJoinMode::Replace);

    CPPUNIT_ASSERT_MESSAGE("Replace links the target group's dimension",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "G"));
    CPPUNIT_ASSERT_MESSAGE("Replace clears the cell's link to another group",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan).has_value());
  }

  void Assign_FillEmptyMode_KeepsLinkedAxes()
  {
    // FillEmpty sets only the cell's currently-unlinked axes; an axis already
    // linked (to any group, the global one included) is left untouched.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "X");
    // G synchronizes Pan, Zoom and Slice (established via a second cell).
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "G");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, "G");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "G");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G", QmitkMxNGroupJoinMode::FillEmpty);

    CPPUNIT_ASSERT_MESSAGE("FillEmpty leaves an already-linked axis on its group",
                           IsLinked(0, QmitkMxNSyncDimension::Pan, "X"));
    CPPUNIT_ASSERT_MESSAGE("FillEmpty leaves an axis on the global group alone",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
    CPPUNIT_ASSERT_MESSAGE("FillEmpty sets a previously-unlinked covered axis to the group",
                           IsLinked(0, QmitkMxNSyncDimension::Zoom, "G"));
  }

  void Assign_ReplaceMode_DropsASliceTieBackToGlobal()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "X");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "G");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G", QmitkMxNGroupJoinMode::Replace);

    CPPUNIT_ASSERT(IsLinked(0, QmitkMxNSyncDimension::Pan, "G"));
    CPPUNIT_ASSERT_MESSAGE("Replace drops the slice tie back where a new cell rests",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
  }

  void Remove_PutsSliceAndCrosshairBackOnGlobal()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Crosshair, "nav");

    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0) }, "nav");

    CPPUNIT_ASSERT(IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
    CPPUNIT_ASSERT(IsLinked(0, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId));
  }

  void ToggleAxisOff_PutsSliceAndCrosshairBackOnGlobal()
  {
    // Switching an axis off on a card drops the members' tie on it, as leaving
    // the group does: slice and crosshair go back where a new window rests.
    const auto group = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, group);
    for (std::size_t cell = 0; cell < 2; ++cell)
    {
      for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                    QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
      {
        CPPUNIT_ASSERT_MESSAGE(std::string("Fixture: joining links the navigation bundle, here ")
                                 + QmitkMxNSyncDimensionToLinkKey(dimension),
                               this->IsLinked(cell, dimension, group));
      }
    }

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Crosshair);
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Pan);

    for (std::size_t cell = 0; cell < 2; ++cell)
    {
      CPPUNIT_ASSERT_MESSAGE("Switching Slice off puts the member's slice back on the global group",
                             this->IsLinked(cell, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
      CPPUNIT_ASSERT_MESSAGE("Switching Crosshair off puts the member's crosshair back on the global group",
                             this->IsLinked(cell, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId));
      CPPUNIT_ASSERT_MESSAGE("Switching Pan off unlinks the member's pan",
                             !m_Editor->GetSyncLink(CellId(cell), QmitkMxNSyncDimension::Pan).has_value());
      CPPUNIT_ASSERT_MESSAGE("An axis left on stays on the group",
                             this->IsLinked(cell, QmitkMxNSyncDimension::Zoom, group));
    }
  }

  void ToggleAxisOff_OnTheDefaultGroup_UnlinksWindowing()
  {
    // Windowing rests on the default group, so switching it off there cannot
    // fall back to where the window rests: it unlinks.
    const auto defaultGroup = m_Editor->GetDefaultSyncGroupName();
    CPPUNIT_ASSERT_MESSAGE("Fixture: a new window links windowing to the default group",
                           this->IsLinked(0, QmitkMxNSyncDimension::Windowing, defaultGroup));

    m_Widget->ToggleGroupAxis(defaultGroup, QmitkMxNSyncAxis::Windowing);

    CPPUNIT_ASSERT_MESSAGE("Switching windowing off on the default group unlinks it",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing).has_value());
  }

  void Remove_FromTheDefaultGroup_UnlinksWindowingAndLut()
  {
    // Windowing and LUT rest on the default group, so taking a window out of it cannot fall
    // back to where the window rests: they unlink, as switching the axis off there does.
    const auto defaultGroup = m_Editor->GetDefaultSyncGroupName();
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, defaultGroup);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a new window links windowing to the default group",
                           this->IsLinked(0, QmitkMxNSyncDimension::Windowing, defaultGroup));
    CPPUNIT_ASSERT_MESSAGE("Fixture: and its LUT", this->IsLinked(0, QmitkMxNSyncDimension::Lut, defaultGroup));

    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0) }, defaultGroup);

    CPPUNIT_ASSERT_MESSAGE("Its windowing is unlinked",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing).has_value());
    CPPUNIT_ASSERT_MESSAGE("Its LUT is unlinked", !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Lut).has_value());
    CPPUNIT_ASSERT_MESSAGE("Its slice goes back on the global group",
                           this->IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Its data selection stays on the default group (it has no unlinked state)",
                                 defaultGroup, m_Editor->GetCellSelectionGroup(CellId(0)));
    CPPUNIT_ASSERT_MESSAGE("Another window's windowing stays",
                           this->IsLinked(1, QmitkMxNSyncDimension::Windowing, defaultGroup));
  }

  void Assign_FillEmptyMode_SelectionOnlyWhenResting()
  {
    // FillEmpty adopts a selection-syncing group's selection only for a cell
    // resting on the default group; a cell explicitly placed elsewhere keeps it.
    // The mode is load-bearing: under Replace, cell 2's move off "P" would reclaim
    // the (empty) "P" group and the "keeps P" assertion would flip.
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "G");
    m_Editor->SetCellSelectionGroup(CellId(1), "G");  // G synchronizes selection
    m_Editor->SetCellSelectionGroup(CellId(2), "P");  // cell 2 is explicitly on P

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G", QmitkMxNGroupJoinMode::FillEmpty);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A cell resting on the default adopts the group's selection",
                                 std::string("G"), m_Editor->GetCellSelectionGroup(CellId(0)));

    m_Widget->AssignCellsToGroup(QStringList{ CellId(2) }, "G", QmitkMxNGroupJoinMode::FillEmpty);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A cell explicitly on another selection group keeps it under FillEmpty",
                                 std::string("P"), m_Editor->GetCellSelectionGroup(CellId(2)));
  }

  void Assign_MergeMode_OverwritesCoveredKeepsRest()
  {
    // Merge overwrites the group's covered axes (collisions) but keeps the cell's
    // links on axes the group does not cover.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Pan, "X");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Windowing, "Y");
    // G synchronizes Pan only.
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan, "G");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "G",
                                 QmitkMxNGroupJoinMode::MergeOverwriteCollisions);

    CPPUNIT_ASSERT_MESSAGE("Merge overwrites the covered axis (Pan X -> G)",
                           IsLinked(0, QmitkMxNSyncDimension::Pan, "G"));
    CPPUNIT_ASSERT_MESSAGE("Merge keeps a link on an axis the group does not cover (Windowing/Y)",
                           IsLinked(0, QmitkMxNSyncDimension::Windowing, "Y"));
  }

  void MultiSelect_SurvivesActiveMirror()
  {
    // Selecting several windows makes the first the active render window, which
    // fires ActiveRenderWindowChanged back into SelectActiveWindow. That mirror
    // must not collapse the multi-selection to the single active cell.
    auto* arrangeMode = m_Editor->GetArrangeMode();
    Pump();

    arrangeMode->SetSelectedWindowIds(QStringList{ CellId(0), CellId(1) });
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A multi-selection must survive the active-window mirror",
                                 2, static_cast<int>(arrangeMode->GetSelectedWindowIds().size()));
    CPPUNIT_ASSERT_MESSAGE("The first selected window became the active one",
                           m_Editor->GetActiveRenderWindowWidget() == m_Editor->GetRenderWindowWidget(CellId(0)));
  }

  // --- Destructive-layout-change guard predicate ------------------------------

  void NonTrivialConfig_FalseForFreshDefault()
  {
    // setUp leaves the fresh default: the sole group is "main" and every cell
    // resolves to Mono("main"). That is exactly the "everything bound to main"
    // state the layout-replace warning treats as trivial (no prompt).
    CPPUNIT_ASSERT_MESSAGE("The fresh default configuration is trivial",
                           !m_Widget->HasNonTrivialSyncConfig());
  }

  void NonTrivialConfig_TrueOnceASecondGroupExists()
  {
    // Assigning a cell to a new group adds a group beyond "main" and links
    // synchronization the user built - a layout replace would discard it, so the
    // predicate must report the configuration as non-trivial.
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, "alpha");

    CPPUNIT_ASSERT_MESSAGE("A user-created group makes the configuration non-trivial",
                           m_Widget->HasNonTrivialSyncConfig());
  }

  void NonTrivialSyncConfig_FalseForSingleCustomDefaultGroup()
  {
    // A document whose sole group is not literally named "main" (a custom
    // default label, here "left") is still the fresh/clean configuration when
    // its windows link exactly what a fresh window links: windowing, LUT and
    // selection on that group, slice and crosshair on the global group,
    // nothing else. The predicate must not warn just because that group's
    // name differs from the literal "main".
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__w0", "view_direction": "axial",
            "links": { "windowing": "left", "lut": "left", "selection": "left", "time": "global",
                       "slice": "global", "crosshair": "global" } }
        ]
      }
    })json");
    CPPUNIT_ASSERT_NO_THROW(m_Editor->ApplyLayout(doc));

    // Pin the load itself, so a failure below points at the predicate rather
    // than at the document not loading as intended.
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The window rests on the document's sole group",
                                 std::string("left"), m_Editor->GetCellSelectionGroup(QStringLiteral("mxn__w0")));
    const auto infos = m_Editor->GetSyncGroupInfos();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The document registers exactly one group", std::size_t{1}, infos.size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("That group is 'left', not 'main'", std::string("left"), infos.front().id);
    CPPUNIT_ASSERT_EQUAL(std::string("left"), m_Editor->GetDefaultSyncGroupName());

    CPPUNIT_ASSERT_MESSAGE("A single custom-named default group is trivial, like 'main' would be",
                           !m_Widget->HasNonTrivialSyncConfig());
  }

  void NonTrivialConfig_TrueForNavigationLinksOnDefaultGroup()
  {
    // Navigation links on the default group (the main card's "Link navigation",
    // an axis click, authored offsets) are user-built synchronization even
    // though no second group exists; a layout replace would discard them.
    const auto defaultGroup = m_Editor->GetDefaultSyncGroupName();
    for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                  QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair,
                                  QmitkMxNSyncDimension::Orientation })
    {
      m_Editor->SetSyncLink(CellId(0), dimension, defaultGroup);
      CPPUNIT_ASSERT_MESSAGE(std::string("A '") + QmitkMxNSyncDimensionToLinkKey(dimension)
                               + "' link on the default group makes the configuration non-trivial",
                             m_Widget->HasNonTrivialSyncConfig());
      // A fresh window rests on the global group on slice and crosshair, and is unlinked otherwise.
      if (QmitkMxNSyncDimension::Slice == dimension || QmitkMxNSyncDimension::Crosshair == dimension)
      {
        m_Editor->SetSyncLink(CellId(0), dimension, QmitkMxNGlobalGroupId);
      }
      else
      {
        m_Editor->ClearSyncLink(CellId(0), dimension);
      }
      CPPUNIT_ASSERT_MESSAGE("Restoring the fresh link restores the trivial default",
                             !m_Widget->HasNonTrivialSyncConfig());
    }
  }

  void NonTrivialConfig_TrueForUnlinkedSliceOrGlobalOffset()
  {
    m_Editor->ClearSyncLink(CellId(0), QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("A slice taken off the global group is user-built",
                           m_Widget->HasNonTrivialSyncConfig());

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId, 2);
    CPPUNIT_ASSERT_MESSAGE("A slice offset on the global group is user-built",
                           m_Widget->HasNonTrivialSyncConfig());

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);
    CPPUNIT_ASSERT(!m_Widget->HasNonTrivialSyncConfig());
  }

  void NonTrivialConfig_TrueForDetachedWindowing()
  {
    // A window detached from the default group's windowing or LUT no longer
    // matches a fresh window, so replacing the layout would discard that choice.
    m_Editor->ClearSyncLink(CellId(1), QmitkMxNSyncDimension::Windowing);
    CPPUNIT_ASSERT_MESSAGE("A window detached from windowing makes the configuration non-trivial",
                           m_Widget->HasNonTrivialSyncConfig());

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Windowing, m_Editor->GetDefaultSyncGroupName());
    m_Editor->ClearSyncLink(CellId(2), QmitkMxNSyncDimension::Lut);
    CPPUNIT_ASSERT_MESSAGE("A window detached from the LUT makes the configuration non-trivial",
                           m_Widget->HasNonTrivialSyncConfig());
  }

  void NonTrivialConfig_FalseAfterACreatedGroupIsDeleted()
  {
    const auto group = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, group);
    for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                  QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
    {
      CPPUNIT_ASSERT_MESSAGE(std::string("Fixture: the window joined the group on ")
                               + QmitkMxNSyncDimensionToLinkKey(dimension),
                             this->IsLinked(0, dimension, group));
    }
    const auto defaultGroup = m_Editor->GetDefaultSyncGroupName();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window keeps windowing and LUT on the default group",
                           this->IsLinked(0, QmitkMxNSyncDimension::Windowing, defaultGroup)
                             && this->IsLinked(0, QmitkMxNSyncDimension::Lut, defaultGroup));
    CPPUNIT_ASSERT_MESSAGE("Fixture: the group makes the configuration non-trivial",
                           m_Widget->HasNonTrivialSyncConfig());

    m_Widget->DeleteGroup(group);

    CPPUNIT_ASSERT_MESSAGE("Fixture: the group is gone", !this->RegistryHasGroup(group));
    CPPUNIT_ASSERT_MESSAGE("Creating and deleting a group leaves the configuration trivial",
                           !m_Widget->HasNonTrivialSyncConfig());
  }

  // --- Multi-tile drag-and-drop -----------------------------------------------

  void MultiTileDrop_AssignsEverySelectedCell()
  {
    // A plate drag carries the whole selection; a drop on a group card must
    // assign every one. Real Qt drag loops cannot run headlessly, so build the
    // drag's payload through the arrange mode and deliver it as a synthetic
    // drop onto the card, driving the real encode/decode seam and the card's
    // AssignCellsToGroup handler.
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Slice, "grp");  // grp syncs Slice
    Pump();
    auto* card = CardFor("grp");
    CPPUNIT_ASSERT(nullptr != card);

    m_Editor->GetArrangeMode()->SetSelectedWindowIds(QStringList{ CellId(0), CellId(1) });
    Pump();

    const std::unique_ptr<QMimeData> dragged(m_Editor->GetArrangeMode()->CreateDragMimeData());
    QMimeData mime;
    mime.setData(QmitkMxNCellsMimeType, dragged->data(QmitkMxNCellsMimeType));

    // Dispatch straight to the card's virtual event() (via the public QObject
    // overload; QWidget narrows the override to protected). QApplication::notify
    // routes real drag-and-drop events through the platform drag manager, so a
    // plain sendEvent would never reach dropEvent here.
    QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    static_cast<QObject*>(card)->event(&drop);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("A multi-tile drop assigns the first selected cell",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "grp"));
    CPPUNIT_ASSERT_MESSAGE("A multi-tile drop assigns the second selected cell",
                           IsLinked(1, QmitkMxNSyncDimension::Slice, "grp"));
    CPPUNIT_ASSERT_MESSAGE("The pre-existing member keeps its link",
                           IsLinked(2, QmitkMxNSyncDimension::Slice, "grp"));
  }

  // --- Nested event loops on a group card ------------------------------------

  void CardDrop_AskMenuIsParentless()
  {
    // A right-button drop asks for its join mode through a menu whose event
    // loop can deliver a layout apply that deletes the card. Owned by the card,
    // the stack-local menu would be deleted from under its own frame.
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Slice, "grp");
    Pump();
    auto* card = CardFor("grp");
    CPPUNIT_ASSERT(nullptr != card);

    const std::unique_ptr<QMimeData> mime(QmitkMxNCreateCellsMimeData(QStringList{ CellId(0) }, true));

    bool opened = false;
    bool parentless = false;
    // Scopes the timer: if no menu loop runs it, it dies with this test.
    QObject timerContext;
    QTimer::singleShot(0, &timerContext, [&]()
    {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      opened = nullptr != menu;
      if (!opened)
      {
        return;
      }
      parentless = nullptr == menu->parentWidget();
      menu->close();
    });

    // Dispatched to the card's event() for the reason given in
    // MultiTileDrop_AssignsEverySelectedCell.
    QDropEvent drop(QPointF(5, 5), Qt::CopyAction, mime.get(), Qt::RightButton, Qt::NoModifier);
    static_cast<QObject*>(card)->event(&drop);

    CPPUNIT_ASSERT_MESSAGE("An ask-mode drop on a card opens the join-mode menu", opened);
    CPPUNIT_ASSERT_MESSAGE("The join-mode menu has no parent the card's teardown could delete", parentless);
    CPPUNIT_ASSERT_MESSAGE("A dismissed menu assigns nothing", !IsLinked(0, QmitkMxNSyncDimension::Slice, "grp"));
  }

  void CardDrop_AskMenuSurvivesCardRemoval()
  {
    // A layout applied while the join-mode menu is open (a REST request does
    // that) removes the card's group and so the card. The drop must not touch
    // the deleted card afterwards, even when the user picks a mode.
    const auto baseline = m_Editor->SerializeLayout();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Slice, "grp");
    Pump();
    const QPointer<QWidget> card = CardFor("grp");
    CPPUNIT_ASSERT(!card.isNull());

    const std::unique_ptr<QMimeData> mime(QmitkMxNCreateCellsMimeData(QStringList{ CellId(0) }, true));

    bool opened = false;
    bool cardGone = false;
    QObject timerContext;
    QTimer::singleShot(0, &timerContext, [&]()
    {
      const QPointer<QMenu> menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      opened = !menu.isNull();
      if (!opened)
      {
        return;
      }
      m_Editor->ApplyLayout(baseline);
      Pump();  // runs the deferred card reconcile inside the menu's loop
      cardGone = card.isNull();
      if (menu.isNull())
      {
        return;
      }
      // Pick "Replace" the way a user does, so the menu returns a mode.
      menu->setActiveAction(menu->actions().front());
      QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QCoreApplication::sendEvent(menu, &press);
    });

    QDropEvent drop(QPointF(5, 5), Qt::CopyAction, mime.get(), Qt::RightButton, Qt::NoModifier);
    static_cast<QObject*>(card.data())->event(&drop);

    CPPUNIT_ASSERT_MESSAGE("An ask-mode drop on a card opens the join-mode menu", opened);
    CPPUNIT_ASSERT_MESSAGE("The applied layout removed the card while its menu was open", cardGone);
    CPPUNIT_ASSERT_MESSAGE("A drop whose card is gone recreates no group", !this->RegistryHasGroup("grp"));
    CPPUNIT_ASSERT_MESSAGE("A drop whose card is gone assigns nothing",
                           !IsLinked(0, QmitkMxNSyncDimension::Slice, "grp"));
  }

  // --- Grid dialog -------------------------------------------------------------

  void GridDialog_DynamicLayoutClosesThePickerAndOpensTheDialog()
  {
    m_Widget->SetDataStorage(m_DataStorage);
    QToolButton* editGrid = nullptr;
    for (auto* button : m_Widget->findChildren<QToolButton*>())
    {
      if (button->text() == QStringLiteral("Edit grid..."))
      {
        editGrid = button;
      }
    }
    CPPUNIT_ASSERT(nullptr != editGrid);

    // Each modal runs its own loop; the poll answers whichever is up.
    QPointer<QDialog> gridDialog;
    bool gridDialogClosed = false;
    bool dynamicDialogFound = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, [&]()
    {
      auto* modal = QApplication::activeModalWidget();
      if (auto* dynamicDialog = qobject_cast<QmitkMxNDynamicLayoutDialog*>(modal))
      {
        dynamicDialogFound = true;
        gridDialogClosed = !gridDialog.isNull() && !gridDialog->isVisible();
        dynamicDialog->reject();
        return;
      }
      auto* dialog = qobject_cast<QDialog*>(modal);
      if (nullptr != dialog && gridDialog.isNull())
      {
        gridDialog = dialog;
        if (auto* dynamicLayout = dialog->findChild<QPushButton*>(QStringLiteral("dynamicLayoutButton")))
        {
          dynamicLayout->click();
        }
        else
        {
          dialog->reject();
        }
      }
    });
    poll.start();
    editGrid->click();
    poll.stop();

    CPPUNIT_ASSERT_MESSAGE("Edit grid opens the modal grid dialog", !gridDialog.isNull());
    CPPUNIT_ASSERT_MESSAGE("Dynamic layout... opens the dynamic layout dialog", dynamicDialogFound);
    CPPUNIT_ASSERT_MESSAGE("...once the grid dialog has closed", gridDialogClosed);
  }

  // --- Group removal -----------------------------------------------------------

  bool RegistryHasGroup(const std::string& id) const
  {
    const auto infos = m_Editor->GetSyncGroupInfos();
    return std::any_of(infos.begin(), infos.end(),
                       [&id](const auto& info) { return info.id == id; });
  }

  void DeleteGroup_RemovesMemberBearingGroup()
  {
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, "grp");  // nav-links them
    for (std::size_t cell = 0; cell < 2; ++cell)
    {
      for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                    QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
      {
        CPPUNIT_ASSERT_MESSAGE(std::string("Fixture: joining links the navigation bundle, here ")
                                 + QmitkMxNSyncDimensionToLinkKey(dimension),
                               this->IsLinked(cell, dimension, "grp"));
      }
    }
    CPPUNIT_ASSERT(this->RegistryHasGroup("grp"));

    m_Widget->DeleteGroup("grp");

    for (std::size_t cell = 0; cell < 2; ++cell)
    {
      for (const auto dimension : QmitkMxNAllSyncDimensions)
      {
        CPPUNIT_ASSERT_MESSAGE("Deleting a group clears every member link to it",
                               !IsLinked(cell, dimension, "grp"));
      }
      // Deleting drops the members' ties as leaving the group does.
      CPPUNIT_ASSERT_MESSAGE("A former member's slice goes back on the global group",
                             this->IsLinked(cell, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
      CPPUNIT_ASSERT_MESSAGE("A former member's crosshair goes back on the global group",
                             this->IsLinked(cell, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId));
      CPPUNIT_ASSERT_MESSAGE("A former member's pan is unlinked",
                             !m_Editor->GetSyncLink(CellId(cell), QmitkMxNSyncDimension::Pan).has_value());
      CPPUNIT_ASSERT_MESSAGE("A former member's zoom is unlinked",
                             !m_Editor->GetSyncLink(CellId(cell), QmitkMxNSyncDimension::Zoom).has_value());
    }
    CPPUNIT_ASSERT_MESSAGE("A deleted group leaves the registry", !this->RegistryHasGroup("grp"));
  }

  void DeleteGroup_NotifiesOnce()
  {
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, "grp");

    SyncNotificationCounter counter(m_Editor.get());
    m_Widget->DeleteGroup("grp");

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Deleting a group notifies once", 1, counter.Count());
  }

  void DeleteGroup_RemovesEmptyCreatedGroup()
  {
    // A "+ Group" group is registered with no members; the per-member reclaim
    // cannot drop it, so removal must erase its registry entry explicitly.
    const auto id = m_Widget->CreateGroup();
    CPPUNIT_ASSERT(!id.empty());
    CPPUNIT_ASSERT_MESSAGE("A freshly created empty group is registered", this->RegistryHasGroup(id));

    m_Widget->DeleteGroup(id);

    CPPUNIT_ASSERT_MESSAGE("Deleting an empty '+ Group' group removes its registry entry",
                           !this->RegistryHasGroup(id));
  }

  void DeleteGroup_RecreatedGroupStartsClean()
  {
    // A group's engine index is recycled by the next CreateGroup() once freed;
    // its cosmetics (display name, color) must not survive the recycling, or a
    // brand-new group reappears already renamed and recolored by a stranger's
    // edits.
    auto groupIds = [this]()
    {
      std::vector<std::string> ids;
      for (const auto& info : m_Editor->GetSyncGroupInfos())
      {
        ids.push_back(info.id);
      }
      return ids;
    };
    // The one id in 'after' that was not in 'before' - the group a single
    // CreateGroup() call just added, read from the registry so the id checks
    // below do not depend on CreateGroup()'s return value, which the final
    // assertion checks separately.
    auto newGroupId = [](const std::vector<std::string>& before, const std::vector<std::string>& after)
    {
      for (const auto& id : after)
      {
        if (std::find(before.begin(), before.end(), id) == before.end())
        {
          return id;
        }
      }
      return std::string();
    };

    const auto beforeA = groupIds();
    m_Widget->CreateGroup();
    const auto idA = newGroupId(beforeA, groupIds());
    CPPUNIT_ASSERT_MESSAGE("Group A registers under a fresh id", !idA.empty());

    const auto beforeB = groupIds();
    m_Widget->CreateGroup();
    const auto idB = newGroupId(beforeB, groupIds());
    CPPUNIT_ASSERT_MESSAGE("Group B registers under a fresh id", !idB.empty());

    const auto colorB = m_Editor->GetSyncGroupColor(idB);

    m_Editor->SetSyncGroupDisplayName(idA, "Tumor");
    m_Editor->SetSyncGroupColor(idA, QColor(Qt::red));

    m_Widget->DeleteGroup(idA);

    const auto beforeA2 = groupIds();
    const auto returnedA2 = m_Widget->CreateGroup();
    const auto idA2 = newGroupId(beforeA2, groupIds());
    CPPUNIT_ASSERT_MESSAGE("The recreated group registers under a fresh id", !idA2.empty());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The recreated group reuses A's reclaimed engine id", idA, idA2);

    const auto infos = m_Editor->GetSyncGroupInfos();
    const auto found = std::find_if(infos.begin(), infos.end(),
                                    [&idA2](const auto& info) { return info.id == idA2; });
    CPPUNIT_ASSERT_MESSAGE("The recreated group appears in the registry", infos.end() != found);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A recreated group must not inherit the deleted group's display name",
                                 idA2, found->displayName);
    CPPUNIT_ASSERT_MESSAGE("A recreated group must not inherit the deleted group's color",
                           !found->hasExplicitColor);

    CPPUNIT_ASSERT_MESSAGE("An unrelated group's color is unaffected by another group's delete/recreate",
                           colorB == m_Editor->GetSyncGroupColor(idB));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("CreateGroup must return the new group's id, not its display name",
                                 idA2, returnedA2);
  }

  void DeleteGroup_MainIsNoOp()
  {
    m_Widget->DeleteGroup("main");

    CPPUNIT_ASSERT_MESSAGE("The default 'main' group is never removed", this->RegistryHasGroup("main"));
    CPPUNIT_ASSERT_MESSAGE("Cells keep their default 'main' windowing link",
                           IsLinked(0, QmitkMxNSyncDimension::Windowing, "main"));
  }

  // --- Sync-highlight-on-hover -------------------------------------------------

  void SyncHighlight_CellsSharingDimensionAxis()
  {
    // Two cells joined to a group share the navigation bundle (incl. Slice); the
    // resolver behind the hover highlight lists exactly them for that axis.
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(2) }, id);

    QStringList members =
      m_Editor->CellsSharingAxis(QString::fromStdString(id), QmitkMxNSyncAxis::Slice);
    members.sort();
    QStringList expected{ CellId(0), CellId(2) };
    expected.sort();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The Slice axis lists exactly the group's linked cells",
                                 expected.join(QStringLiteral(",")).toStdString(),
                                 members.join(QStringLiteral(",")).toStdString());

    CPPUNIT_ASSERT_MESSAGE("An axis no member links resolves to nothing",
                           m_Editor->CellsSharingAxis(QString::fromStdString(id),
                             QmitkMxNSyncAxis::Orientation).isEmpty());
    CPPUNIT_ASSERT_MESSAGE("An unknown group resolves to nothing",
                           m_Editor->CellsSharingAxis(QStringLiteral("no-such-group"),
                             QmitkMxNSyncAxis::Slice).isEmpty());
  }

  void ArrangeRequests_AssignAndRemoveTheirWindows()
  {
    // The plates only ask; the layout editor performs the change.
    auto* arrangeMode = m_Editor->GetArrangeMode();
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Slice, "grp");
    arrangeMode->RequestAssign(QStringLiteral("grp"), CellId(0), QmitkMxNGroupJoinMode::Replace);
    CPPUNIT_ASSERT_MESSAGE("An assign request joins the window to the group",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "grp"));

    arrangeMode->RequestRemove(QStringLiteral("grp"), CellId(0));
    CPPUNIT_ASSERT_MESSAGE("A remove request takes it out again",
                           !IsLinked(0, QmitkMxNSyncDimension::Slice, "grp"));
    CPPUNIT_ASSERT_MESSAGE("...and leaves the other member alone",
                           IsLinked(2, QmitkMxNSyncDimension::Slice, "grp"));
  }

  void ArrangeSelection_ARebindStopsTheOldEditorsMirror()
  {
    // The old editor's selection names one of the new editor's windows, so a
    // leaking connection would visibly move its active window.
    QmitkMxNMultiWidget other(nullptr, {}, QStringLiteral("other"));
    const auto otherCell = [](int i) { return QStringLiteral("other__widget") + QString::number(i); };
    other.SetDataStorage(m_DataStorage);
    other.InitializeMultiWidget();
    other.SetLayout(1, 3);
    other.SetActiveRenderWindowWidget(other.GetRenderWindowWidget(otherCell(1)));
    m_Widget->SetMultiWidget(&other);

    m_Editor->GetArrangeMode()->SetSelectedWindowIds(QStringList{ otherCell(0) });
    CPPUNIT_ASSERT_MESSAGE("The previously bound editor's selection no longer drives the widget",
                           other.GetActiveRenderWindowWidget() == other.GetRenderWindowWidget(otherCell(1)));

    other.GetArrangeMode()->SetSelectedWindowIds(QStringList{ otherCell(2) });
    CPPUNIT_ASSERT_MESSAGE("The bound editor's selection does",
                           other.GetActiveRenderWindowWidget() == other.GetRenderWindowWidget(otherCell(2)));
    m_Widget->SetMultiWidget(m_Editor.get());
  }

  void SyncHighlight_CellsSharingSelectionAxis()
  {
    // The data-selection axis (the last barcode slot) resolves over the selection
    // connector, not the per-dimension links.
    m_Editor->SetCellSelectionGroup(CellId(0), "sel");
    m_Editor->SetCellSelectionGroup(CellId(1), "sel");

    QStringList members = m_Editor->CellsSharingAxis(QStringLiteral("sel"), QmitkMxNSyncAxis::Selection);
    members.sort();
    QStringList expected{ CellId(0), CellId(1) };
    expected.sort();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The selection axis lists cells sharing that selection group",
                                 expected.join(QStringLiteral(",")).toStdString(),
                                 members.join(QStringLiteral(",")).toStdString());
  }

  // --- The advanced matrix -----------------------------------------------------

  void ArrangeHint_WarnsWhileAWindowIsMaximized()
  {
    auto* hint = m_Widget->findChild<QLabel*>(QStringLiteral("QmitkMxNLayoutEditorArrangeHint"));
    CPPUNIT_ASSERT(nullptr != hint);
    CPPUNIT_ASSERT_MESSAGE("The everyday hint is plain", hint->styleSheet().isEmpty());
    const QString everyday = hint->text();

    m_Editor->SetMaximizedCell(CellId(1));
    CPPUNIT_ASSERT_MESSAGE("A maximized window changes the hint", hint->text() != everyday);
    CPPUNIT_ASSERT_MESSAGE("...into a warning", hint->styleSheet().contains(QStringLiteral("bold")));

    m_Editor->SetMaximizedCell(QString());
    CPPUNIT_ASSERT(hint->styleSheet().isEmpty());
    CPPUNIT_ASSERT(everyday == hint->text());
  }

  void Matrix_IsOnlyAsTallAsItsRows()
  {
    // A few windows must not stretch the matrix over the whole page: the action
    // bar belongs right under the rows it edits.
    m_Widget->resize(600, 1200);
    m_Widget->show();
    this->RaiseAdvancedFace();
    Pump();

    auto* matrix = m_Widget->findChild<QTableWidget*>(QStringLiteral("QmitkMxNLayoutEditorMatrix"));
    CPPUNIT_ASSERT(nullptr != matrix);
    int rowsHeight = matrix->horizontalHeader()->height() + 2 * matrix->frameWidth();
    for (int row = 0; row < matrix->rowCount(); ++row)
    {
      rowsHeight += matrix->rowHeight(row);
    }
    CPPUNIT_ASSERT_EQUAL(3, matrix->rowCount());
    CPPUNIT_ASSERT_MESSAGE("Every row is shown without a scroll bar",
                           !matrix->verticalScrollBar()->isVisible());
    CPPUNIT_ASSERT_MESSAGE("...and the matrix is no taller than its rows need",
                           matrix->height() <= rowsHeight + matrix->horizontalScrollBar()->sizeHint().height());
  }

  void Matrix_HeaderGlyphsFollowAPaletteChange()
  {
    // A style switch that leaves the cells and groups alone only refreshes the
    // matrix; its header glyphs must still take the new text color.
    m_Widget->show();
    this->RaiseAdvancedFace();
    Pump();

    const auto inkOf = [this](int column)
    {
      const QImage glyph = Matrix()->horizontalHeaderItem(column)->icon().pixmap(16).toImage();
      QColor ink;
      int alpha = 0;
      for (int y = 0; y < glyph.height(); ++y)
      {
        for (int x = 0; x < glyph.width(); ++x)
        {
          const QColor pixel = glyph.pixelColor(x, y);
          if (pixel.alpha() > alpha)
          {
            alpha = pixel.alpha();
            ink = pixel;
          }
        }
      }
      return ink;
    };

    for (const QColor text : { QColor(Qt::red), QColor(Qt::blue) })
    {
      auto palette = m_Widget->palette();
      palette.setColor(QPalette::Text, text);
      m_Widget->setPalette(palette);
      Pump();

      for (int column = 0; column < Matrix()->columnCount(); ++column)
      {
        const QColor ink = inkOf(column);
        CPPUNIT_ASSERT_EQUAL_MESSAGE("Header glyph " + std::to_string(column) + " takes the new text color",
                                     text.name().toStdString(), QColor(ink.rgb()).name().toStdString());
      }
    }
  }

  void Matrix_UnlinkedCellCarriesNoChipOrOffset()
  {
    // A cell that is not linked on a dimension has no group and no offset to
    // show. Zoom in particular: the neutral factor is 1, which must not read as
    // an authored "x1" relationship on a cell that is not in a zoom group.
    this->RaiseAdvancedFace();

    CPPUNIT_ASSERT_MESSAGE("The fixture's cells start unlinked on zoom",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom).has_value());

    const auto cell =
      m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Zoom);
    CPPUNIT_ASSERT_MESSAGE("An unlinked cell names no group", cell.group.empty());
    CPPUNIT_ASSERT_MESSAGE("An unlinked cell shows no offset", cell.offset.isEmpty());
  }

  void Matrix_LinkedCellChipNamesGroupAndOffset()
  {
    this->RaiseAdvancedFace();

    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, 2);
    Pump();

    const auto slice =
      m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The chip names the linked group", id, slice.group);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A positive slice offset reads with its sign",
                                 std::string("+2"), slice.offset.toStdString());

    // Crosshair carries no offset, so its chip shows the group alone.
    const auto crosshair =
      m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Crosshair);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The navigation bundle links crosshair too", id, crosshair.group);
    CPPUNIT_ASSERT_MESSAGE("An offset-free dimension shows no offset", crosshair.offset.isEmpty());
  }

  void Matrix_AxisAssignAndClearRoundTrip()
  {
    const auto id = m_Widget->CreateGroup();

    m_Widget->SetCellAxisGroup(CellId(1), QmitkMxNSyncAxis::Pan, id);
    CPPUNIT_ASSERT_MESSAGE("Assigning one axis links exactly it",
                           IsLinked(1, QmitkMxNSyncDimension::Pan, id));
    CPPUNIT_ASSERT_MESSAGE("Assigning one axis leaves the others alone",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom).has_value());

    m_Widget->ClearCellAxis(CellId(1), QmitkMxNSyncAxis::Pan);
    CPPUNIT_ASSERT_MESSAGE("Clearing the axis unlinks it",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan).has_value());
  }

  void Matrix_SelectionAxisClearReturnsToDefault()
  {
    // Data selection has no unlinked state, so clearing its axis returns
    // the cell to the default group rather than leaving it in none.
    const auto id = m_Widget->CreateGroup();

    m_Widget->SetCellAxisGroup(CellId(2), QmitkMxNSyncAxis::Selection, id);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The selection axis moves to the named group", id,
                                 m_Editor->GetCellSelectionGroup(CellId(2)));

    m_Widget->ClearCellAxis(CellId(2), QmitkMxNSyncAxis::Selection);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Clearing returns the selection to the default group",
                                 std::string("main"), m_Editor->GetCellSelectionGroup(CellId(2)));
  }

  void Matrix_RegroupKeepsTheAuthoredOffset()
  {
    // Moving a cell to another group changes what its offset is measured from,
    // not the relationship the user authored.
    const auto first = m_Widget->CreateGroup();
    const auto second = m_Widget->CreateGroup();

    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Slice, first);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, -3);
    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Slice, second);

    const auto link = m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("The cell is now in the second group",
                           link.has_value() && link->group == second);
    CPPUNIT_ASSERT_MESSAGE("The slice offset survives the move",
                           std::holds_alternative<int>(link->offset)
                             && -3 == std::get<int>(link->offset));
  }

  void Group_LinkActionsKeepAuthoredOffsets()
  {
    // A group-level link action touches only the cells it actually links; a
    // cell already on the group keeps the offset the user authored.
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, -2);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Zoom, 2.0);
    // A third member on another axis only, so the group's slice slot is partial.
    m_Widget->SetCellAxisGroup(CellId(2), QmitkMxNSyncAxis::Pan, id);

    auto assertOffsetsKept = [this, &id](const char* after)
    {
      const auto slice = m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice);
      CPPUNIT_ASSERT_MESSAGE(std::string("Slice offset survives ") + after,
                             slice.has_value() && slice->group == id
                               && std::holds_alternative<int>(slice->offset)
                               && -2 == std::get<int>(slice->offset));
      const auto zoom = m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom);
      CPPUNIT_ASSERT_MESSAGE(std::string("Zoom offset survives ") + after,
                             zoom.has_value() && zoom->group == id
                               && std::holds_alternative<double>(zoom->offset)
                               && 2.0 == std::get<double>(zoom->offset));
    };

    m_Widget->ToggleGroupAxis(id, QmitkMxNSyncAxis::Slice);
    CPPUNIT_ASSERT_MESSAGE("Linking a partial axis links the missing member",
                           IsLinked(2, QmitkMxNSyncDimension::Slice, id));
    assertOffsetsKept("linking a partial axis");

    m_Widget->LinkNavigationBundle(id);
    assertOffsetsKept("\"Link navigation\"");

    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id,
                                 QmitkMxNGroupJoinMode::MergeOverwriteCollisions);
    assertOffsetsKept("a merge join onto the same group");
  }

  void Save_NavigationOnlyGroupRoundTripsToItself()
  {
    // A group created on the cards and joined on the navigation axes only has
    // no selection state; save and load must agree on how it is declared.
    m_Editor->ApplyLayout(m_Editor->SerializeLayout());
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);
    CPPUNIT_ASSERT_MESSAGE("The group joins on navigation, not selection",
                           m_Editor->GetCellSelectionGroup(CellId(0)) != id);

    const auto saved = m_Editor->SerializeLayout();
    m_Editor->ApplyLayout(saved);
    CPPUNIT_ASSERT_MESSAGE("Save and load are a fixpoint", saved == m_Editor->SerializeLayout());
  }

  void Save_NavigationOnlyGroupStaysRegistered()
  {
    // A group created on the cards stays a card after its last member leaves,
    // and a save and load must not turn it into a group that goes with its
    // last link.
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);

    const auto saved = m_Editor->SerializeLayout();
    CPPUNIT_ASSERT_MESSAGE("Save writes the group's select_all",
                           saved.at("groups").at(id).contains("select_all"));

    m_Editor->ApplyLayout(saved);
    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0) }, id);
    const auto infos = m_Editor->GetSyncGroupInfos();
    CPPUNIT_ASSERT_MESSAGE("The group is still a card without members",
                           std::any_of(infos.begin(), infos.end(),
                                       [&id](const auto& info) { return info.id == id; }));
  }

  void DefaultGroup_SurvivesRoundTripWithoutSelectionMembers()
  {
    // Every window's selection moves to another group; the windows stay linked
    // to the default group on windowing and LUT.
    const auto id = m_Widget->CreateGroup();
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      m_Editor->SetCellSelectionGroup(CellId(cell), id);
    }

    m_Editor->ApplyLayout(m_Editor->SerializeLayout());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The default group stays the default group",
                                 std::string("main"), m_Editor->GetDefaultSyncGroupName());
  }

  void Matrix_OffsetOnUnlinkedCellIsIgnored()
  {
    // An offset is relative to a group's reference, so a cell with no group has
    // nothing for it to be relative to.
    m_Editor->ClearSyncLink(CellId(1), QmitkMxNSyncDimension::Slice);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 5);

    CPPUNIT_ASSERT_MESSAGE("An unlinked cell is not linked by setting an offset",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice).has_value());
  }

  void Matrix_SliceRampSpreadsOverCellsInOrder()
  {
    // The movie-frame case: three windows on one slice group showing -1 / 0 / +1.
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1), CellId(2) }, id);

    m_Widget->ApplySliceOffsetRamp(QStringList{ CellId(0), CellId(1), CellId(2) }, -1, 1);

    const std::array<int, 3> expected{ -1, 0, 1 };
    for (std::size_t cell = 0; cell < expected.size(); ++cell)
    {
      const auto link = m_Editor->GetSyncLink(CellId(cell), QmitkMxNSyncDimension::Slice);
      CPPUNIT_ASSERT_MESSAGE("Every ramped cell keeps its group",
                             link.has_value() && link->group == id);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The ramp steps once per cell in the given order",
                                   expected[cell], std::get<int>(link->offset));
    }
  }

  void Matrix_SliceRampShowsAMovieFrame()
  {
    // The ramp's offsets are what the windows show, the group's first window
    // included.
    const auto image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f);
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      mitk::RenderingManager::GetInstance()->InitializeView(
        m_Editor->GetRenderWindowWidget(CellId(cell))->GetRenderWindow()->GetVtkRenderWindow(),
        image->GetTimeGeometry());
      SliceNavigation(cell)->GetStepper()->SetPos(4);
    }
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1), CellId(2) }, id);

    m_Widget->ApplySliceOffsetRamp(QStringList{ CellId(0), CellId(1), CellId(2) }, -1, 1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The first and the middle window are one slice apart",
                                 ShownSlice(0) + 1, ShownSlice(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The middle and the last window are one slice apart",
                                 ShownSlice(1) + 1, ShownSlice(2));
  }

  mitk::SliceNavigationController* SliceNavigation(std::size_t cell) const
  {
    const auto widget = m_Editor->GetRenderWindowWidget(CellId(cell));
    CPPUNIT_ASSERT(nullptr != widget);
    return widget->GetSliceNavigationController();
  }

  /** The displayed slice index: the one the navigator shows and slice offsets count. */
  unsigned int ShownSlice(std::size_t cell) const
  {
    auto* navigation = SliceNavigation(cell);
    const auto* renderer = mitk::BaseRenderer::GetInstance(
      m_Editor->GetRenderWindowWidget(CellId(cell))->GetRenderWindow()->GetVtkRenderWindow());
    const auto* stepper = navigation->GetStepper();
    const unsigned int last = stepper->GetSteps() - 1;
    const bool inverted = mitk::SliceNavigationHelper::IsSliceIndexInverted(
      navigation->GetInputWorldTimeGeometry()->GetGeometryForTimeStep(0),
      renderer->GetCurrentWorldGeometry(), navigation->GetViewDirection());
    return inverted ? last - stepper->GetPos() : stepper->GetPos();
  }

  void Matrix_TracksAnEditMadeOnTheCards()
  {
    // The two faces are two views of one state: an assignment made through the
    // cards' API shows on the matrix's chips without reopening the face.
    this->RaiseAdvancedFace();

    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(2) }, id);
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "The chip follows an edit made on the other face", id,
      m_Widget->AdvancedMatrixCell(CellId(2), QmitkMxNSyncAxis::Slice).group);

    m_Widget->RemoveCellsFromGroup(QStringList{ CellId(2) }, id);
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "The chip follows the cell back to the global group when it leaves the group",
      std::string(QmitkMxNGlobalGroupId), m_Widget->AdvancedMatrixCell(CellId(2), QmitkMxNSyncAxis::Slice).group);
  }

  void Matrix_DetachLeavesNoChipsBehind()
  {
    // Detaching must empty the matrix rather than leave it painting the state of
    // an editor it no longer follows.
    this->RaiseAdvancedFace();

    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);
    Pump();
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "The attached editor's links are on the chips", id,
      m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).group);

    m_Widget->SetMultiWidget(nullptr);
    Pump();

    CPPUNIT_ASSERT_MESSAGE(
      "A detached editor leaves no chip behind",
      m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice)
        .group.empty());
  }

  void Matrix_CtrlClickOnRowHeaderAddsTheRow()
  {
    // A plain header press selects the whole line through QTableView's own
    // handling. Qt resolves that selection without the press's modifiers, so
    // Ctrl would replace the selection; the editor's event filter takes
    // modifier-held presses and adds the line instead. The release must not
    // re-run the selection, or the Ctrl-added row would toggle straight back
    // off.
    this->RaiseAdvancedFace();
    auto* matrix = Matrix();
    auto* header = matrix->verticalHeader();

    const auto pressRow = [header](int row, Qt::KeyboardModifiers modifiers)
    {
      const QPointF pos(5.0, header->sectionViewportPosition(row) + header->sectionSize(row) / 2.0);
      const QPointF global = header->viewport()->mapToGlobal(pos);
      QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton,
                        modifiers);
      QCoreApplication::sendEvent(header->viewport(), &press);
      QMouseEvent release(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton,
                          modifiers);
      QCoreApplication::sendEvent(header->viewport(), &release);
      Pump();
    };

    pressRow(0, Qt::NoModifier);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A plain header click takes exactly its own row", 1,
                                 static_cast<int>(matrix->selectionModel()->selectedRows().size()));

    pressRow(2, Qt::ControlModifier);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Ctrl adds the second row rather than replacing the first", 2,
                                 static_cast<int>(matrix->selectionModel()->selectedRows().size()));
  }

  void Matrix_MixedOffsetsReadAsMultiple()
  {
    // Cells that disagree must read as disagreeing, not as whichever one came
    // first - the same contract a text editor gives a mixed font size.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, 1);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 4);
    Pump();

    auto* sliceOffset = m_Widget->findChild<QSpinBox*>(QStringLiteral("mxnMatrixSliceOffset"));
    CPPUNIT_ASSERT(nullptr != sliceOffset);
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);

    SelectMatrixCells({ { 0, sliceAxis } });
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A single cell shows its own offset", 1, sliceOffset->value());

    SelectMatrixCells({ { 0, sliceAxis }, { 1, sliceAxis } });
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Disagreeing cells rest on the 'multiple' marker",
                                 sliceOffset->minimum(), sliceOffset->value());
    CPPUNIT_ASSERT_MESSAGE("The marker is shown as text, not as a number",
                           !sliceOffset->specialValueText().isEmpty());

    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 1);
    Pump();
    SelectMatrixCells({ { 0, sliceAxis }, { 1, sliceAxis } });
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Agreeing cells show their shared offset", 1,
                                 sliceOffset->value());
  }

  void Matrix_MixedOffsetMarkerIsNotWritable()
  {
    // Committing the marker would flatten a mixed selection onto a value nobody
    // chose, so it is refused.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, 1);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 4);
    Pump();

    auto* sliceOffset = m_Widget->findChild<QSpinBox*>(QStringLiteral("mxnMatrixSliceOffset"));
    CPPUNIT_ASSERT(nullptr != sliceOffset);
    SelectMatrixCells({ { 0, AxisIndexOf(QmitkMxNSyncDimension::Slice) },
                        { 1, AxisIndexOf(QmitkMxNSyncDimension::Slice) } });

    emit sliceOffset->editingFinished();
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "The first cell keeps its own offset", 1,
      std::get<int>(m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice)->offset));
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "The second cell keeps its own offset", 4,
      std::get<int>(m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice)->offset));
  }

  void Matrix_RampHiddenForCellsInDifferentGroups()
  {
    // A ramp lays out positions within one series; offsets in different groups
    // are measured from different references, so spreading across them means nothing.
    this->RaiseAdvancedFace();
    const auto first = m_Widget->CreateGroup();
    const auto second = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, first);
    m_Widget->AssignCellsToGroup(QStringList{ CellId(2) }, second);
    Pump();

    auto* rampApply = m_Widget->findChild<QToolButton*>(QStringLiteral("mxnMatrixRampApply"));
    CPPUNIT_ASSERT(nullptr != rampApply);
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);

    SelectMatrixCells({ { 0, sliceAxis }, { 1, sliceAxis } });
    CPPUNIT_ASSERT_MESSAGE("Cells of one group can be ramped",
                           rampApply->isVisibleTo(rampApply->parentWidget()));

    SelectMatrixCells({ { 0, sliceAxis }, { 2, sliceAxis } });
    CPPUNIT_ASSERT_MESSAGE("Cells of different groups cannot",
                           !rampApply->isVisibleTo(rampApply->parentWidget()));
  }

  void Matrix_ColumnGrowsToFitALongGroupName()
  {
    // A group name is only ever shortened by a column width the user chose; a
    // chip that outgrows its column widens it instead of eliding. Renaming an
    // established group is the case a structural rebuild does not cover - the
    // cell and group sets are unchanged, so only the in-place refresh runs.
    this->RaiseAdvancedFace();
    auto* matrix = Matrix();
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);

    const auto id = m_Widget->CreateGroup();
    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Slice, id);
    Pump();
    const int before = matrix->columnWidth(sliceAxis);

    m_Editor->SetSyncGroupDisplayName(id, "a-deliberately-long-group-name");
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The chip carries the whole group name",
                                 std::string("a-deliberately-long-group-name"),
                                 matrix->item(0, sliceAxis)->text().toStdString());
    CPPUNIT_ASSERT_MESSAGE("The column grows to fit the longer chip",
                           matrix->columnWidth(sliceAxis) > before);
  }

  void Matrix_EditNotifiesTheSyncFurniture()
  {
    // The matrix is not the only surface that reads link state: the per-cell
    // barcodes, frame colors and cell overlays repaint on SyncLinksChanged, so
    // an edit made here has to raise it or they go stale.
    const auto id = m_Widget->CreateGroup();

    {
      SyncNotificationCounter counter(m_Editor.get());
      m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Slice, id);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Linking a cell notifies once", 1, counter.Count());
    }
    {
      SyncNotificationCounter counter(m_Editor.get());
      m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, 2);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Changing an offset notifies once", 1, counter.Count());
    }
    {
      SyncNotificationCounter counter(m_Editor.get());
      m_Widget->ClearCellAxis(CellId(0), QmitkMxNSyncAxis::Slice);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Unlinking a cell notifies once", 1, counter.Count());
    }
  }

  void SyncHighlight_MatrixMarksTheSharedCells()
  {
    // The display's rings and the matrix are two views of one synchronization,
    // so a hover resolved on either marks the same set on both.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(2) }, id);
    Pump();

    m_Widget->HighlightGroupAxis(QString::fromStdString(id), QmitkMxNSyncAxis::Slice);

    CPPUNIT_ASSERT_MESSAGE("The hovered cell is marked",
                           m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).highlighted);
    CPPUNIT_ASSERT_MESSAGE("Its synchronized partner is marked too",
                           m_Widget->AdvancedMatrixCell(CellId(2), QmitkMxNSyncAxis::Slice).highlighted);
    CPPUNIT_ASSERT_MESSAGE("A window outside the group is not",
                           !m_Widget->AdvancedMatrixCell(CellId(1), QmitkMxNSyncAxis::Slice).highlighted);
    CPPUNIT_ASSERT_MESSAGE("Only the hovered axis is marked, not the whole row",
                           !m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Pan).highlighted);

    QStringList ringed = m_Editor->GetArrangeMode()->GetHighlightedWindowIds();
    ringed.sort();
    QStringList expected{ CellId(0), CellId(2) };
    expected.sort();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The display rings exactly the same windows",
                                 expected.join(QStringLiteral(",")).toStdString(),
                                 ringed.join(QStringLiteral(",")).toStdString());
  }

  void SyncHighlight_MatrixMarkingClearsWithTheMap()
  {
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(2) }, id);
    Pump();

    m_Widget->HighlightGroupAxis(QString::fromStdString(id), QmitkMxNSyncAxis::Slice);
    CPPUNIT_ASSERT(m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).highlighted);

    m_Widget->ClearSyncHighlight();
    CPPUNIT_ASSERT_MESSAGE("Clearing unmarks the hovered cell",
                           !m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).highlighted);
    CPPUNIT_ASSERT_MESSAGE("Clearing unmarks its partner",
                           !m_Widget->AdvancedMatrixCell(CellId(2), QmitkMxNSyncAxis::Slice).highlighted);

    // A marking left over from before a grid change must not survive onto the
    // items the rebuild puts in its place.
    m_Widget->HighlightGroupAxis(QString::fromStdString(id), QmitkMxNSyncAxis::Slice);
    m_Editor->SetLayout(1, 2);
    Pump();
    CPPUNIT_ASSERT_MESSAGE("A rebuild leaves no stale marking",
                           !m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).highlighted);
  }

  /** The chip at ('row', 'axis') as the matrix's delegate paints it, unselected, on black. */
  QImage PaintChip(int row, QmitkMxNSyncAxis axis) const
  {
    auto* matrix = Matrix();
    QStyleOptionViewItem option;
    option.initFrom(matrix);
    option.rect = QRect(0, 0, 90, 24);
    option.state &= ~QStyle::State_Selected;

    QImage canvas(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::black);
    QPainter painter(&canvas);
    matrix->itemDelegate()->paint(&painter, option,
                                  matrix->model()->index(row, QmitkMxNSyncAxisToSlot(axis)));
    return canvas;
  }

  static qint64 ImageInk(const QImage& image)
  {
    qint64 ink = 0;
    for (int y = 0; y < image.height(); ++y)
    {
      for (int x = 0; x < image.width(); ++x)
      {
        const QRgb pixel = image.pixel(x, y);
        ink += qRed(pixel) + qGreen(pixel) + qBlue(pixel);
      }
    }
    return ink;
  }

  void Matrix_HighlightFadesTheOtherChips()
  {
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(2) }, id);
    Pump();

    // Row 0's slice chip shares the synchronization the highlight names; row
    // 1's windowing chip (the default group) does not.
    const QImage sharingAtRest = PaintChip(0, QmitkMxNSyncAxis::Slice);
    const QImage otherAtRest = PaintChip(1, QmitkMxNSyncAxis::Windowing);
    CPPUNIT_ASSERT_MESSAGE("Both chips are drawn", ImageInk(sharingAtRest) > 0 && ImageInk(otherAtRest) > 0);

    m_Widget->HighlightGroupAxis(QString::fromStdString(id), QmitkMxNSyncAxis::Slice);
    CPPUNIT_ASSERT_MESSAGE("A chip sharing the synchronization keeps its look",
                           sharingAtRest == PaintChip(0, QmitkMxNSyncAxis::Slice));
    const double ratio = static_cast<double>(ImageInk(PaintChip(1, QmitkMxNSyncAxis::Windowing)))
                         / static_cast<double>(ImageInk(otherAtRest));
    CPPUNIT_ASSERT_MESSAGE("Every other chip fades to 35 % of its look", ratio > 0.28 && ratio < 0.42);

    m_Widget->ClearSyncHighlight();
    CPPUNIT_ASSERT_MESSAGE("Clearing the highlight restores the other chips",
                           otherAtRest == PaintChip(1, QmitkMxNSyncAxis::Windowing));
  }

  void Offset_CellBarcodeMarksAndWordsTheOffset()
  {
    // An offset is otherwise invisible outside the matrix: a window parked at
    // slice -1 would read exactly like one sitting on its group.
    const auto id = m_Widget->CreateGroup();
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);

    auto axisSlots = m_Editor->BuildBarcodeSlots(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("An unshifted cell carries no mark", !axisSlots[sliceAxis].hasOffset);
    CPPUNIT_ASSERT_MESSAGE("nor a value", axisSlots[sliceAxis].offsetText.isEmpty());

    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, -1);
    axisSlots = m_Editor->BuildBarcodeSlots(CellId(0));
    CPPUNIT_ASSERT_MESSAGE("A shifted cell is marked", axisSlots[sliceAxis].hasOffset);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("and words the shift with its sign", std::string("-1"),
                                 axisSlots[sliceAxis].offsetText.toStdString());
    CPPUNIT_ASSERT_MESSAGE("The tooltip says it too",
                           axisSlots[sliceAxis].tooltip.contains(QStringLiteral("-1")));

    const auto partner = m_Editor->BuildBarcodeSlots(CellId(1));
    CPPUNIT_ASSERT_MESSAGE("A partner that was not shifted stays unmarked",
                           !partner[sliceAxis].hasOffset);

    // An offset-free dimension can never take the mark.
    CPPUNIT_ASSERT_MESSAGE("Crosshair carries no offset",
                           !axisSlots[AxisIndexOf(QmitkMxNSyncDimension::Crosshair)].hasOffset);
  }

  void Offset_GroupBarcodeMarksWithoutNumbering()
  {
    // The group perspective speaks for several windows, so it can say that an
    // offset exists but not whose it is.
    const auto id = m_Widget->CreateGroup();
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);

    auto axisSlots = m_Widget->BuildGroupBarcodeSlots(id);
    CPPUNIT_ASSERT_MESSAGE("A group with no shifted member is unmarked",
                           !axisSlots[sliceAxis].hasOffset);

    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 3);
    axisSlots = m_Widget->BuildGroupBarcodeSlots(id);
    CPPUNIT_ASSERT_MESSAGE("One shifted member marks the group's axis",
                           axisSlots[sliceAxis].hasOffset);
    CPPUNIT_ASSERT_MESSAGE("but the group perspective names no number",
                           axisSlots[sliceAxis].offsetText.isEmpty());

    const int selectionAxis = QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Selection);
    CPPUNIT_ASSERT_MESSAGE("Data selection never takes the mark",
                           !axisSlots[selectionAxis].hasOffset);
  }

  void Offset_WordingIsTheSameOnEverySurface()
  {
    // The barcodes, the sync peek and the matrix all read one rule, so a shift
    // cannot be worded one way on the tile and another in the editor.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Slice, 2);
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "The chip and the barcode word the shift identically",
      m_Editor->BuildBarcodeSlots(CellId(0))[sliceAxis].offsetText.toStdString(),
      m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).offset.toStdString());

    // The neutral value of each dimension is not an authored shift.
    CPPUNIT_ASSERT_MESSAGE(
      "Slice 0 is no shift",
      QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Slice, 0).isEmpty());
    CPPUNIT_ASSERT_MESSAGE(
      "Zoom x1 is no shift",
      QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Zoom, 1.0).isEmpty());
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "Zoom reads as a factor", std::string("x2"),
      QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Zoom, 2.0).toStdString());
    CPPUNIT_ASSERT_MESSAGE(
      "Crosshair has no offset to word",
      QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Crosshair, {}).isEmpty());

    // A pan is two numbers, and must not read as one: "5,-3" could pass for a
    // single value with a separator.
    mitk::Vector2D pan;
    pan[0] = 5.0;
    pan[1] = -3.0;
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "A pan reads as a pair", std::string("(5|-3)"),
      QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Pan, pan).toStdString());
    CPPUNIT_ASSERT_MESSAGE(
      "A pan of zero is no shift",
      QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Pan,
                                            mitk::Vector2D(0.0)).isEmpty());

    // A pan offset a 3D view keeps without showing is worded the same way by
    // the barcode and the chip.
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Pan, pan);
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    Pump();
    const auto kept = QStringLiteral("offset %1 kept for 2D views")
                        .arg(QmitkMxNMultiWidget::FormatSyncOffset(QmitkMxNSyncDimension::Pan, pan));
    const auto barcodeTip = m_Editor->BuildBarcodeSlots(CellId(0))[AxisIndexOf(QmitkMxNSyncDimension::Pan)].tooltip;
    const auto chipTip = m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Pan).toolTip;
    CPPUNIT_ASSERT_MESSAGE("The barcode tooltip says the offset is kept for 2D views: " + barcodeTip.toStdString(),
                           barcodeTip.contains(kept));
    CPPUNIT_ASSERT_MESSAGE("The chip tooltip says the offset is kept for 2D views: " + chipTip.toStdString(),
                           chipTip.contains(kept));
  }

  void ActionBar_NamesTheAxisWithItsGlyph()
  {
    // The bar acts on a column of the grid, so it carries that column's glyph -
    // but only when the selection is on one axis, since a glyph for "three
    // dimensions" would name none of them.
    this->RaiseAdvancedFace();
    auto* icon = m_Widget->findChild<QLabel*>(QStringLiteral("mxnMatrixAxisIcon"));
    CPPUNIT_ASSERT_MESSAGE("The action bar has an axis icon", nullptr != icon);

    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);
    const int panAxis = AxisIndexOf(QmitkMxNSyncDimension::Pan);

    SelectMatrixCells({ { 0, sliceAxis }, { 1, sliceAxis } });
    CPPUNIT_ASSERT_MESSAGE("One axis: the glyph shows", !icon->pixmap().isNull());

    SelectMatrixCells({ { 0, sliceAxis }, { 0, panAxis } });
    CPPUNIT_ASSERT_MESSAGE("Two axes: no glyph names the selection",
                           !icon->isVisibleTo(icon->parentWidget()));

    SelectMatrixCells({});
    CPPUNIT_ASSERT_MESSAGE("Nothing selected: no glyph",
                           !icon->isVisibleTo(icon->parentWidget()));
  }

  void ActionBar_OffsetCommitAfterDetachIsHarmless()
  {
    // Detaching drops the editor and disables the widget, which moves focus out
    // of whichever offset editor holds it - and a spin box losing focus commits.
    // So the commit can arrive with nothing left to write to.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);
    Pump();
    SelectMatrixCells({ { 0, AxisIndexOf(QmitkMxNSyncDimension::Slice) } });

    auto* sliceOffset = m_Widget->findChild<QSpinBox*>(QStringLiteral("mxnMatrixSliceOffset"));
    auto* zoomOffset = m_Widget->findChild<QDoubleSpinBox*>(QStringLiteral("mxnMatrixZoomOffset"));
    auto* panOffset = m_Widget->findChild<QDoubleSpinBox*>(QStringLiteral("mxnMatrixPanOffsetX"));
    CPPUNIT_ASSERT(nullptr != sliceOffset && nullptr != zoomOffset && nullptr != panOffset);

    m_Widget->SetMultiWidget(nullptr);
    Pump();

    sliceOffset->setValue(3);
    emit sliceOffset->editingFinished();
    zoomOffset->setValue(2.0);
    emit zoomOffset->editingFinished();
    panOffset->setValue(5.0);
    emit panOffset->editingFinished();
    Pump();

    CPPUNIT_ASSERT_MESSAGE("A commit after detaching changes nothing and does not crash",
                           nullptr == m_Widget->GetMultiWidget());
  }

  void Matrix_BatchNotifiesOnceForTheWholeGesture()
  {
    // One gesture, one notification: the furniture must not repaint a
    // half-applied batch, and a ramp over N cells is one edit, not N.
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1), CellId(2) }, id);

    SyncNotificationCounter counter(m_Editor.get());
    m_Widget->ApplySliceOffsetRamp(QStringList{ CellId(0), CellId(1), CellId(2) }, -1, 1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A three-cell ramp notifies once, not three times", 1,
                                 counter.Count());
  }

  void Arrange_BatchRemoveNotifiesOnce()
  {
    // Removing a plate selection from a group is one gesture: the furniture
    // must not repaint once per window, half way through the batch.
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      m_Editor->SetSyncLink(CellId(cell), QmitkMxNSyncDimension::Slice, "grp");
    }
    auto* arrangeMode = m_Editor->GetArrangeMode();
    arrangeMode->SetSelectedWindowIds(QStringList{ CellId(0), CellId(1) });
    Pump();

    SyncNotificationCounter counter(m_Editor.get());
    arrangeMode->RequestRemove(QStringLiteral("grp"), CellId(0));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A two-window removal notifies once", 1, counter.Count());
    CPPUNIT_ASSERT_MESSAGE("Both selected windows leave the group",
                           !IsLinked(0, QmitkMxNSyncDimension::Slice, "grp")
                             && !IsLinked(1, QmitkMxNSyncDimension::Slice, "grp"));
    CPPUNIT_ASSERT_MESSAGE("The unselected member stays",
                           IsLinked(2, QmitkMxNSyncDimension::Slice, "grp"));
  }

  void Matrix_OffsetFocusPassWritesNothing()
  {
    // Focus passing through an offset editor commits it. Without an edit that
    // must not write: a write re-links the member and notifies every listener.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 2);
    Pump();
    SelectMatrixCells({ { 1, AxisIndexOf(QmitkMxNSyncDimension::Slice) } });

    auto* sliceOffset = m_Widget->findChild<QSpinBox*>(QStringLiteral("mxnMatrixSliceOffset"));
    CPPUNIT_ASSERT(nullptr != sliceOffset);

    SyncNotificationCounter counter(m_Editor.get());
    emit sliceOffset->editingFinished();
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A commit without an edit writes nothing", 0, counter.Count());
  }

  void Matrix_OffsetFocusPassKeepsPrecision()
  {
    // An offset loaded with more precision than the editor shows must survive
    // the editor being focused and left.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    mitk::Vector2D pan;
    pan[0] = 12.3456;
    pan[1] = 0.0;
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Pan, pan);
    Pump();
    SelectMatrixCells({ { 1, AxisIndexOf(QmitkMxNSyncDimension::Pan) } });

    auto* panOffset = m_Widget->findChild<QDoubleSpinBox*>(QStringLiteral("mxnMatrixPanOffsetX"));
    CPPUNIT_ASSERT(nullptr != panOffset);
    emit panOffset->editingFinished();
    Pump();

    const auto link = m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan);
    CPPUNIT_ASSERT(link.has_value() && std::holds_alternative<mitk::Vector2D>(link->offset));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The stored pan offset keeps its precision", 12.3456,
                                 std::get<mitk::Vector2D>(link->offset)[0]);
  }

  void Matrix_OffsetRealEditWrites()
  {
    // The positive control of the focus-pass tests: a value the user dials is
    // written.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    Pump();
    SelectMatrixCells({ { 1, AxisIndexOf(QmitkMxNSyncDimension::Slice) } });

    auto* sliceOffset = m_Widget->findChild<QSpinBox*>(QStringLiteral("mxnMatrixSliceOffset"));
    CPPUNIT_ASSERT(nullptr != sliceOffset);
    sliceOffset->setValue(3);
    emit sliceOffset->editingFinished();
    Pump();

    const auto link = m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("A dialed offset is written",
                           link.has_value() && std::holds_alternative<int>(link->offset)
                             && 3 == std::get<int>(link->offset));
  }

  void Matrix_PanOffsetEditKeepsMillimetreFractions()
  {
    // A pan offset is world mm; a sub-millimetre part the user dials must be
    // written as dialed, not rounded by the editor's display precision.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    Pump();
    SelectMatrixCells({ { 1, AxisIndexOf(QmitkMxNSyncDimension::Pan) } });

    auto* panX = m_Widget->findChild<QDoubleSpinBox*>(QStringLiteral("mxnMatrixPanOffsetX"));
    CPPUNIT_ASSERT(nullptr != panX);
    panX->setValue(12.345);
    emit panX->editingFinished();
    Pump();

    const auto link = m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Pan);
    CPPUNIT_ASSERT(link.has_value() && std::holds_alternative<mitk::Vector2D>(link->offset));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The dialed millimetre fraction is stored",
                                         12.345, std::get<mitk::Vector2D>(link->offset)[0], 1e-9);
  }

  void EmptyGroupCache_DroppedOnceTheGroupGainsAMember()
  {
    // The intent prepared on an empty group is for its first members. Once the
    // group has members by any route it is spent, and must not come back when
    // the group empties again.
    const auto group = m_Widget->CreateGroup();
    Pump();
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);

    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Pan, group);
    Pump();
    m_Widget->ClearCellAxis(CellId(0), QmitkMxNSyncAxis::Pan);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("The spent intent does not re-appear on the emptied group",
                           !m_Widget->BuildGroupBarcodeSlots(group)
                              [AxisIndexOf(QmitkMxNSyncDimension::Slice)].color.isValid());

    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, group);
    for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                  QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
    {
      CPPUNIT_ASSERT_MESSAGE("The next join gets the navigation bundle, not the spent intent",
                             IsLinked(1, dimension, group));
    }
  }

  void Matrix_FirstBuildMirrorsThePlateSelection()
  {
    // Windows selected on the plates before the matrix was ever shown are
    // selected in it once it is.
    Pump();
    m_Editor->GetArrangeMode()->SetSelectedWindowIds(QStringList{ CellId(0), CellId(2) });
    Pump();

    this->RaiseAdvancedFace();

    const auto rows = Matrix()->selectionModel()->selectedRows();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Both plate-selected windows are selected rows", 2,
                                 static_cast<int>(rows.size()));
    for (const auto& row : rows)
    {
      CPPUNIT_ASSERT_MESSAGE("Only the rows of the plate-selected windows",
                             0 == row.row() || 2 == row.row());
    }
  }

  void Assign_ReplaceDropStartsTheOffsetFresh()
  {
    // A drop onto a group is a fresh join, measured anew from the target group.
    // Only the matrix, which edits one link, carries an offset over.
    const auto first = m_Widget->CreateGroup();
    const auto second = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, first);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Slice, 2);

    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, second);

    const auto link = m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("The window joined the second group",
                           link.has_value() && link->group == second);
    CPPUNIT_ASSERT_MESSAGE("A replacing drop starts without an offset",
                           std::holds_alternative<int>(link->offset)
                             && 0 == std::get<int>(link->offset));
  }

  void Refresh_DeferredWhileApplyingLayout()
  {
    // While a layout is applied the cell tree is half built, and the load
    // pumps the event loop. The editor's deferred refresh must wait it out,
    // and still run once the load is over.
    Pump();
    m_Editor->ShowLayoutLoadFeedback();
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "x");
    m_Editor->RefreshSyncControls();
    Pump();
    const bool cardWhileBusy = nullptr != CardFor("x");
    m_Editor->HideLayoutLoadFeedback();

    QElapsedTimer clock;
    clock.start();
    while (nullptr == CardFor("x") && clock.elapsed() < 2000)
    {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }

    CPPUNIT_ASSERT_MESSAGE("No refresh while a layout is being applied", !cardWhileBusy);
    CPPUNIT_ASSERT_MESSAGE("The refresh runs once the load is over", nullptr != CardFor("x"));
  }

  static bool AppliesIn3D(QmitkMxNSyncAxis axis)
  {
    return QmitkMxNSyncAxis::Pan == axis || QmitkMxNSyncAxis::Zoom == axis || QmitkMxNSyncAxis::Orientation == axis
           || QmitkMxNSyncAxis::Selection == axis || QmitkMxNSyncAxis::Time == axis;
  }

  void ThreeD_CellBarcodeMarksTwoDOnlyAxes()
  {
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    const auto axisSlots = m_Editor->BuildBarcodeSlots(CellId(0));

    // The strip and the peek plate are positional: a 3D window keeps every slot.
    CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount, static_cast<int>(axisSlots.size()));
    for (int slot = 0; slot < QmitkMxNSyncAxisCount; ++slot)
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("slot " + std::to_string(slot),
                                   AppliesIn3D(*QmitkMxNSyncAxisFromSlot(slot)), axisSlots[slot].applicable);
    }
    for (const auto& slot : m_Editor->BuildBarcodeSlots(CellId(1)))
    {
      CPPUNIT_ASSERT_MESSAGE("Every axis applies to a 2D window", slot.applicable);
    }
  }

  void ThreeD_BackToTwoDRestoresApplicabilityAndHues()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    const auto sliceSlot = QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice);
    const auto hue = m_Editor->BuildBarcodeSlots(CellId(0))[sliceSlot].color;
    CPPUNIT_ASSERT(hue.isValid());

    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    CPPUNIT_ASSERT(!m_Editor->BuildBarcodeSlots(CellId(0))[sliceSlot].applicable);

    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::TwoD);
    const auto restored = m_Editor->BuildBarcodeSlots(CellId(0))[sliceSlot];
    CPPUNIT_ASSERT(restored.applicable);
    CPPUNIT_ASSERT_MESSAGE("The kept link shows its hue again", hue == restored.color);
  }

  void ThreeD_MatrixShowsNotApplicableChips()
  {
    this->RaiseAdvancedFace();
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncGroupDisplayName("nav", "Navigation");
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    Pump();

    for (int slot = 0; slot < QmitkMxNSyncAxisCount; ++slot)
    {
      const auto axis = *QmitkMxNSyncAxisFromSlot(slot);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("slot " + std::to_string(slot), AppliesIn3D(axis),
                                   m_Widget->AdvancedMatrixCell(CellId(0), axis).applicable);
    }
    CPPUNIT_ASSERT_MESSAGE("An n/a chip names no group, even with a kept link",
                           m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).group.empty());
    const auto toolTip = m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Slice).toolTip;
    CPPUNIT_ASSERT_MESSAGE("The tooltip names the kept link's group by its display name: " + toolTip.toStdString(),
                           toolTip.contains(QStringLiteral("Navigation")));
    CPPUNIT_ASSERT(m_Widget->AdvancedMatrixCell(CellId(1), QmitkMxNSyncAxis::Slice).applicable);
  }

  void ThreeD_GroupWithTwoDMemberIsSolidNotPartial()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);

    const auto slice = m_Widget->BuildGroupBarcodeSlots("nav")[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice)];
    CPPUNIT_ASSERT(slice.applicable);
    CPPUNIT_ASSERT(slice.color.isValid());
    CPPUNIT_ASSERT_MESSAGE("A 3D member does not make a 2D-only axis partial", !slice.partial);
  }

  void ThreeD_AllThreeDGroupShowsNotApplicable()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);

    const auto groupSlots = m_Widget->BuildGroupBarcodeSlots("nav");
    CPPUNIT_ASSERT(!groupSlots[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice)].applicable);
    CPPUNIT_ASSERT(groupSlots[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Orientation)].applicable);
  }

  void ThreeD_NotApplicableGroupAxisKeepsLinks()
  {
    // The links kept on an axis the 3D members cannot use are what the cells
    // take back up when they return to 2D; a click on the n/a slot is not an
    // edit.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "nav");
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    const int sliceSlot = QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice);
    CPPUNIT_ASSERT_MESSAGE("precondition: the slice slot is n/a for an all-3D group",
                           !m_Widget->BuildGroupBarcodeSlots("nav")[sliceSlot].applicable);

    m_Widget->ToggleGroupAxis("nav", QmitkMxNSyncAxis::Slice);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("Toggling an n/a axis keeps the link of cell 0",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, "nav"));
    CPPUNIT_ASSERT_MESSAGE("Toggling an n/a axis keeps the link of cell 1",
                           IsLinked(1, QmitkMxNSyncDimension::Slice, "nav"));

    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::TwoD);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::TwoD);
    CPPUNIT_ASSERT_MESSAGE("The kept link is there again in 2D", IsLinked(0, QmitkMxNSyncDimension::Slice, "nav"));
    CPPUNIT_ASSERT_MESSAGE("for every member", IsLinked(1, QmitkMxNSyncDimension::Slice, "nav"));
    const auto slice = m_Widget->BuildGroupBarcodeSlots("nav")[sliceSlot];
    CPPUNIT_ASSERT_MESSAGE("The slot applies again", slice.applicable);
    CPPUNIT_ASSERT_MESSAGE("and shows the group hue", slice.color.isValid());
  }

  void ThreeD_NotApplicableGroupAxisCreatesNoLinks()
  {
    // A toggle on an axis no member can use must not link it for cells that
    // cannot show it either.
    const auto group = m_Widget->CreateGroup();
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Zoom, group);
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Zoom, group);
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    CPPUNIT_ASSERT_MESSAGE("precondition: the slice slot is n/a for an all-3D group",
                           !m_Widget->BuildGroupBarcodeSlots(group)[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice)]
                              .applicable);

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Slice);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("Toggling an n/a axis links no slice to the group for cell 0",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
    CPPUNIT_ASSERT_MESSAGE("nor for cell 1", IsLinked(1, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
    CPPUNIT_ASSERT_MESSAGE("The group's applicable axis stays linked", IsLinked(0, QmitkMxNSyncDimension::Zoom, group));
  }

  QmitkInfoCard* ConflictNotice() const
  {
    return m_Widget->findChild<QmitkInfoCard*>(QStringLiteral("QmitkMxNLayoutEditorConflictNotice"));
  }

  bool ConflictNoticeShown() const
  {
    const auto* notice = this->ConflictNotice();
    return nullptr != notice && !notice->isHidden();
  }

  /** Cell 1 3D 'free' and the only member of a new group "Orbit" that links
   *  orientation and windowing; returns the group's id. */
  std::string MakeFreeOrientationGroup()
  {
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetViewDirection(CellId(1), QmitkMxNMultiWidget::ViewDirection::Free);
    const auto group = m_Widget->CreateGroup();
    m_Editor->SetSyncGroupDisplayName(group, "Orbit");
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Orientation);
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Windowing);
    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, group);
    CPPUNIT_ASSERT_MESSAGE("precondition: a free orientation group",
                           IsLinked(1, QmitkMxNSyncDimension::Orientation, group));
    CPPUNIT_ASSERT_MESSAGE("precondition: no conflict, no notice", !this->ConflictNoticeShown());
    return group;
  }

  void ThreeD_TwoDCellJoiningFreeGroupSkipsOnlyOrientation()
  {
    const auto group = this->MakeFreeOrientationGroup();

    // A 2D cell cannot follow a freely rotated 3D view.
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, group);
    Pump();

    CPPUNIT_ASSERT(!m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT(QmitkMxNMultiWidget::ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT_MESSAGE("The group's other axes still apply",
                           IsLinked(0, QmitkMxNSyncDimension::Windowing, group));

    CPPUNIT_ASSERT_MESSAGE("The skipped orientation link is reported", this->ConflictNoticeShown());
    const auto* notice = this->ConflictNotice();
    CPPUNIT_ASSERT(QmitkInfoCard::Severity::Warning == notice->GetSeverity());
    CPPUNIT_ASSERT_MESSAGE("The notice names the group by its display name: " + notice->GetMessage().toStdString(),
                           notice->GetMessage().contains(QStringLiteral("Orbit")));

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Windowing);
    CPPUNIT_ASSERT_MESSAGE("The next link change clears the notice", !this->ConflictNoticeShown());
  }

  void ThreeD_FreeGroupConflictFromMatrixIsReported()
  {
    const auto group = this->MakeFreeOrientationGroup();

    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Orientation, group);
    Pump();
    CPPUNIT_ASSERT(!m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT_MESSAGE("from the matrix", this->ConflictNoticeShown());
  }

  void ThreeD_FreeGroupOrientationSlotUnlinksFromStrip()
  {
    const auto group = this->MakeFreeOrientationGroup();

    // Cell 0 joins on windowing only. It could never follow the group's free
    // orientation, so it does not make the orientation slot partial.
    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Windowing, group);
    Pump();
    const auto slot = m_Widget->BuildGroupBarcodeSlots(group)[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Orientation)];
    CPPUNIT_ASSERT_MESSAGE("The orientation slot shows the group's link", slot.color.isValid());
    CPPUNIT_ASSERT_MESSAGE("A 2D member that cannot link does not make the slot partial", !slot.partial);

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Orientation);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("One click on the full slot unlinks the free cell",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT_MESSAGE("The 2D cell stays unlinked",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT_MESSAGE("Unlinking leaves the free cell's view direction alone",
                           QmitkMxNMultiWidget::ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT_MESSAGE("Unlinking reports no conflict", !this->ConflictNoticeShown());
  }

  void ThreeD_FreeGroupRelinkKeepsFree()
  {
    const auto group = this->MakeFreeOrientationGroup();
    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Windowing, group);
    m_Widget->ClearCellAxis(CellId(1), QmitkMxNSyncAxis::Orientation);
    Pump();
    CPPUNIT_ASSERT_MESSAGE("precondition: the group links no orientation any more",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT_MESSAGE("precondition: the free cell is still free",
                           QmitkMxNMultiWidget::ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT_MESSAGE("precondition: no notice", !this->ConflictNoticeShown());

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Orientation);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("The free cell links, and anchors the group",
                           IsLinked(1, QmitkMxNSyncDimension::Orientation, group));
    CPPUNIT_ASSERT_MESSAGE("Linking does not take the free cell's view direction",
                           QmitkMxNMultiWidget::ViewDirection::Free == m_Editor->GetViewDirection(CellId(1)));
    CPPUNIT_ASSERT_MESSAGE("The 2D cell cannot follow it",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT_MESSAGE("The skipped link is reported", this->ConflictNoticeShown());
  }

  void ThreeD_FreeGroupConflictFromPlateMenuStaysReported()
  {
    const auto group = this->MakeFreeOrientationGroup();

    // The plate menu's "Add to group", which joins wholly.
    m_Editor->GetArrangeMode()->RequestAssign(QString::fromStdString(group), CellId(0),
                                              QmitkMxNGroupJoinMode::Replace);
    Pump();

    CPPUNIT_ASSERT(!m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation).has_value());
    CPPUNIT_ASSERT(IsLinked(0, QmitkMxNSyncDimension::Windowing, group));
    CPPUNIT_ASSERT_MESSAGE("The notice outlasts the queued rebuild", this->ConflictNoticeShown());
  }

  static mitk::Vector2D PanOffsetOf(double x, double y)
  {
    mitk::Vector2D pan;
    pan[0] = x;
    pan[1] = y;
    return pan;
  }

  void ThreeD_MatrixChipKeepsPanOffsetOutOfSight()
  {
    // A 3D view does not pan the way a 2D one does, so it shows no pan offset;
    // the offset is still stored and applies again in 2D.
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, id);
    m_Widget->SetCellDimensionOffset(CellId(0), QmitkMxNSyncDimension::Pan, PanOffsetOf(5.0, -3.0));
    Pump();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("precondition: a 2D chip words the pan offset", std::string("(5|-3)"),
                                 m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Pan).offset.toStdString());

    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    Pump();

    const auto chip = m_Widget->AdvancedMatrixCell(CellId(0), QmitkMxNSyncAxis::Pan);
    CPPUNIT_ASSERT_MESSAGE("Pan applies to a 3D view", chip.applicable);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The chip still names the linked group", id, chip.group);
    CPPUNIT_ASSERT_MESSAGE("The chip of a 3D view shows no pan offset: " + chip.offset.toStdString(),
                           chip.offset.isEmpty());
    CPPUNIT_ASSERT_MESSAGE("The tooltip says the offset is kept for 2D views: " + chip.toolTip.toStdString(),
                           chip.toolTip.contains(QStringLiteral("kept")));
    const auto* item = Matrix()->item(0, AxisIndexOf(QmitkMxNSyncDimension::Pan));
    CPPUNIT_ASSERT_MESSAGE("The chip stays selectable", nullptr != item && item->flags().testFlag(Qt::ItemIsSelectable));
  }

  void ThreeD_GroupBarcodeMarksPanOffsetOnlyForConvergingMembers()
  {
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    m_Widget->SetCellDimensionOffset(CellId(1), QmitkMxNSyncDimension::Pan, PanOffsetOf(5.0, -3.0));
    const int panSlot = AxisIndexOf(QmitkMxNSyncDimension::Pan);
    CPPUNIT_ASSERT_MESSAGE("precondition: a 2D member's pan offset marks the group",
                           m_Widget->BuildGroupBarcodeSlots(id)[panSlot].hasOffset);

    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    CPPUNIT_ASSERT_MESSAGE("A 2D member that still converges keeps the mark",
                           m_Widget->BuildGroupBarcodeSlots(id)[panSlot].hasOffset);

    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    const auto slot = m_Widget->BuildGroupBarcodeSlots(id)[panSlot];
    CPPUNIT_ASSERT_MESSAGE("Pan applies to 3D views", slot.applicable);
    CPPUNIT_ASSERT_MESSAGE("An offset only 3D members carry is not marked", !slot.hasOffset);
  }

  void ThreeD_ActionBarHidesPanOffsetForThreeDSelection()
  {
    this->RaiseAdvancedFace();
    const auto id = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, id);
    Pump();
    m_Editor->SetRenderMode(CellId(0), QmitkMxNMultiWidget::RenderMode::ThreeD);
    Pump();
    const int panAxis = AxisIndexOf(QmitkMxNSyncDimension::Pan);
    auto* panOffset = m_Widget->findChild<QDoubleSpinBox*>(QStringLiteral("mxnMatrixPanOffsetX"));
    CPPUNIT_ASSERT(nullptr != panOffset);

    this->SelectMatrixCells({ { 1, panAxis } });
    CPPUNIT_ASSERT_MESSAGE("A 2D selection offers the pan offset", panOffset->isVisibleTo(m_Widget.get()));

    this->SelectMatrixCells({ { 0, panAxis } });
    CPPUNIT_ASSERT_MESSAGE("A 3D selection offers no pan offset", !panOffset->isVisibleTo(m_Widget.get()));

    this->SelectMatrixCells({ { 0, panAxis }, { 1, panAxis } });
    CPPUNIT_ASSERT_MESSAGE("One 3D cell in the selection hides the pan offset",
                           !panOffset->isVisibleTo(m_Widget.get()));
  }

  /** Every window id in a layout document's tree. */
  static void CollectWindowIds(const nlohmann::json& node, std::vector<std::string>& ids)
  {
    if (node.contains("id"))
    {
      ids.push_back(node["id"].get<std::string>());
    }
    if (node.contains("children"))
    {
      for (const auto& child : node["children"])
      {
        CollectWindowIds(child, ids);
      }
    }
  }

  /** Pick the first entry of the layout editor's "Presets" menu, apply what it
   *  emits to the editor as the hosting view does, and return the window ids of
   *  the emitted document. */
  static std::vector<std::string> ApplyFirstPreset(QmitkMxNLayoutEditorWidget& layoutEditor,
                                                   QmitkMxNMultiWidget& editor)
  {
    QToolButton* presetButton = nullptr;
    for (auto* button : layoutEditor.findChildren<QToolButton*>())
    {
      if (QStringLiteral("Presets") == button->text())
      {
        presetButton = button;
        break;
      }
    }
    CPPUNIT_ASSERT_MESSAGE("The editor offers a Presets button", nullptr != presetButton);
    CPPUNIT_ASSERT_MESSAGE("The Presets button has a menu", nullptr != presetButton->menu());
    CPPUNIT_ASSERT_MESSAGE("The Presets menu lists the shipped presets",
                           !presetButton->menu()->actions().isEmpty());

    std::vector<std::string> ids;
    const auto connection = QObject::connect(
      &layoutEditor, &QmitkMxNLayoutEditorWidget::LoadLayout,
      [&ids, &editor](const nlohmann::json* doc)
      {
        CollectWindowIds((*doc)["root"], ids);
        editor.ApplyLayout(*doc);
      });
    presetButton->menu()->actions().first()->trigger();
    QObject::disconnect(connection);
    return ids;
  }

  void Preset_AppliesToTheDefaultNamedEditor()
  {
    std::vector<std::string> ids;
    CPPUNIT_ASSERT_NO_THROW(ids = ApplyFirstPreset(*m_Widget, *m_Editor));

    CPPUNIT_ASSERT_MESSAGE("The preset has windows", !ids.empty());
    for (const auto& id : ids)
    {
      CPPUNIT_ASSERT_MESSAGE("A window id carries the editor's name: " + id,
                             0 == id.rfind("mxn__", 0));
    }
    CPPUNIT_ASSERT_MESSAGE("The preset's windows exist after the apply",
                           nullptr != m_Editor->GetRenderWindowWidget(QString::fromStdString(ids.front())));
  }

  void Preset_IsRequalifiedForACustomNamedEditor()
  {
    QmitkMxNMultiWidget custom(nullptr, Qt::WindowFlags{}, QStringLiteral("custom"));
    custom.SetDataStorage(m_DataStorage);
    custom.InitializeMultiWidget();
    QmitkMxNLayoutEditorWidget customWidget;
    customWidget.SetMultiWidget(&custom);

    std::vector<std::string> ids;
    CPPUNIT_ASSERT_NO_THROW(ids = ApplyFirstPreset(customWidget, custom));

    CPPUNIT_ASSERT_MESSAGE("The preset has windows", !ids.empty());
    for (const auto& id : ids)
    {
      CPPUNIT_ASSERT_MESSAGE("A window id is qualified with the target editor's name: " + id,
                             0 == id.rfind("custom__", 0));
    }
    CPPUNIT_ASSERT_MESSAGE("The preset's windows exist after the apply",
                           nullptr != custom.GetRenderWindowWidget(QString::fromStdString(ids.front())));
  }

  // ---------- Time ----------

  void SetCellAxisGroup_Time_ThrowsAndKeepsSelection()
  {
    const auto group = m_Widget->CreateGroup();
    const auto selectionBefore = m_Editor->GetCellSelectionGroup(CellId(0));

    CPPUNIT_ASSERT_THROW(m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Time, group),
                         QmitkMxNReservedGroupException);
    CPPUNIT_ASSERT_THROW(m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Time, QmitkMxNGlobalGroupId),
                         QmitkMxNReservedGroupException);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Time has no other group, and selection is not Time",
                                 selectionBefore, m_Editor->GetCellSelectionGroup(CellId(0)));
  }

  void ClearCellAxis_Time_ThrowsAndKeepsSelection()
  {
    const auto group = m_Widget->CreateGroup();
    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Selection, group);
    CPPUNIT_ASSERT_EQUAL(group, m_Editor->GetCellSelectionGroup(CellId(0)));

    CPPUNIT_ASSERT_THROW(m_Widget->ClearCellAxis(CellId(0), QmitkMxNSyncAxis::Time), QmitkMxNReservedGroupException);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Clearing Time leaves the selection group alone",
                                 group, m_Editor->GetCellSelectionGroup(CellId(0)));
  }

  void CellAxisTime_WithoutMultiWidget_Throws()
  {
    // Time is refused for the argument alone, before the editor looks at what
    // it is attached to.
    m_Widget->SetMultiWidget(nullptr);
    Pump();

    CPPUNIT_ASSERT_THROW(m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Time, "g"),
                         QmitkMxNReservedGroupException);
    CPPUNIT_ASSERT_THROW(m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Time, QmitkMxNGlobalGroupId),
                         QmitkMxNReservedGroupException);
    CPPUNIT_ASSERT_THROW(m_Widget->ClearCellAxis(CellId(0), QmitkMxNSyncAxis::Time), QmitkMxNReservedGroupException);
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("Other axes stay a no-op without a multi widget",
                                    m_Widget->SetCellAxisGroup(CellId(0), QmitkMxNSyncAxis::Pan, "g"));
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("...also when cleared",
                                    m_Widget->ClearCellAxis(CellId(0), QmitkMxNSyncAxis::Pan));
  }

  void UserCard_TimeSlotIsInert()
  {
    const auto group = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, group);
    Pump();
    std::vector<std::string> selectionBefore;
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      selectionBefore.push_back(m_Editor->GetCellSelectionGroup(CellId(cell)));
    }

    const auto timeSlot = m_Widget->BuildGroupBarcodeSlots(group)[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time)];
    CPPUNIT_ASSERT_MESSAGE("A user card strikes Time through", !timeSlot.applicable);

    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Time);
    Pump();
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Toggling Time changes no window's selection",
                                   selectionBefore[cell], m_Editor->GetCellSelectionGroup(CellId(cell)));
    }
  }

  void EmptyUserCard_TimeTakesNoIntent()
  {
    // An empty group records the axes its first windows get. Time is no such
    // axis, so toggling it must leave the group without a recorded intent and
    // the first window joins the way it would have without the toggle.
    const auto group = m_Widget->CreateGroup();
    m_Widget->ToggleGroupAxis(group, QmitkMxNSyncAxis::Time);
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, group);
    Pump();

    for (const auto dimension : { QmitkMxNSyncDimension::Pan, QmitkMxNSyncDimension::Zoom,
                                  QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
    {
      CPPUNIT_ASSERT_MESSAGE(std::string("The window takes the navigation default on ")
                               + QmitkMxNSyncDimensionToLinkKey(dimension),
                             IsLinked(0, dimension, group));
    }
  }

  // ---------- The reserved group's card ----------

  void GlobalCard_IsFirstAndReserved()
  {
    Pump();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The reserved group's card leads", std::string("global"),
                                 CardOrder().value(0).toStdString());
    auto* card = CardFor("global");
    CPPUNIT_ASSERT(nullptr != card);

    QStringList texts;
    for (const auto* label : card->findChildren<QLabel*>())
    {
      texts << label->text();
    }
    CPPUNIT_ASSERT_MESSAGE("Its name is the reserved display name", texts.contains(QStringLiteral("Global")));
    CPPUNIT_ASSERT_MESSAGE("Its members are every window", texts.contains(QStringLiteral("3 window(s)")));

    auto* badge = card->findChild<QWidget*>(QStringLiteral("mxnReservedBadge"));
    CPPUNIT_ASSERT_MESSAGE("A badge stands where the menu would be", nullptr != badge);
    CPPUNIT_ASSERT_MESSAGE("saying it is reserved", texts.contains(QStringLiteral("reserved")));
    CPPUNIT_ASSERT_EQUAL(std::string("Reserved group: follows the application's value. It can't be renamed, "
                                     "recolored or deleted."),
                         badge->toolTip().toStdString());
    for (const auto* button : card->findChildren<QToolButton*>())
    {
      CPPUNIT_ASSERT_MESSAGE("The card offers no menu", nullptr == button->menu());
    }

    const auto axisSlots = m_Widget->BuildGroupBarcodeSlots("global");
    CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount, static_cast<int>(axisSlots.size()));
    for (const auto axis : QmitkMxNAllSyncAxes)
    {
      const auto& slot = axisSlots[QmitkMxNSyncAxisToSlot(axis)];
      if (QmitkMxNSyncAxis::Time == axis)
      {
        CPPUNIT_ASSERT_MESSAGE("Time is lit for every window", slot.applicable && !slot.partial);
        CPPUNIT_ASSERT(m_Editor->GetSyncGroupColor("global") == slot.color);
      }
      else if (QmitkMxNSyncAxis::Slice == axis || QmitkMxNSyncAxis::Crosshair == axis)
      {
        CPPUNIT_ASSERT_MESSAGE("Slice and crosshair are lit for every window, which a new window links",
                               slot.applicable && !slot.partial && slot.color.isValid());
      }
      else
      {
        CPPUNIT_ASSERT_MESSAGE("Every other axis is struck through", !slot.applicable);
      }
    }

    // Its axes are not the user's to toggle.
    std::vector<std::string> selectionBefore;
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      selectionBefore.push_back(m_Editor->GetCellSelectionGroup(CellId(cell)));
    }
    for (const auto axis : QmitkMxNAllSyncAxes)
    {
      m_Widget->ToggleGroupAxis("global", axis);
    }
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      CPPUNIT_ASSERT_EQUAL(selectionBefore[cell], m_Editor->GetCellSelectionGroup(CellId(cell)));
    }
  }

  void GlobalCard_ShowsWindowsLinkedOnSliceAndCrosshair()
  {
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      m_Editor->ClearSyncLink(CellId(cell), QmitkMxNSyncDimension::Slice);
      m_Editor->ClearSyncLink(CellId(cell), QmitkMxNSyncDimension::Crosshair);
    }
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "global");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Crosshair, "Global");
    Pump();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("One card for the reserved group", 1,
                                 static_cast<int>(CardOrder().count(QStringLiteral("global"))));

    const auto axisSlots = m_Widget->BuildGroupBarcodeSlots("global");
    for (const auto axis : { QmitkMxNSyncAxis::Slice, QmitkMxNSyncAxis::Crosshair })
    {
      const auto& slot = axisSlots[QmitkMxNSyncAxisToSlot(axis)];
      CPPUNIT_ASSERT_MESSAGE("A window linked to it lights the axis", slot.applicable && slot.color.isValid());
      CPPUNIT_ASSERT_MESSAGE("for one of the three windows", slot.partial);
    }
  }

  void GlobalCard_IsNoDragSourceOrDropTarget()
  {
    Pump();
    const auto id = m_Widget->CreateGroup();
    Pump();
    auto* reserved = CardFor("global");
    auto* user = CardFor(id);
    CPPUNIT_ASSERT(nullptr != reserved && nullptr != user);
    CPPUNIT_ASSERT_MESSAGE("A user card takes window drops", user->acceptDrops());
    CPPUNIT_ASSERT_MESSAGE("The reserved card takes none", !reserved->acceptDrops());
    // The user cards are a QFrame subclass that starts a group drag; the
    // reserved card is a plain frame, which starts none.
    CPPUNIT_ASSERT_MESSAGE("The reserved card is no drag source", typeid(*reserved) == typeid(QFrame));
    CPPUNIT_ASSERT_MESSAGE("unlike a user card", typeid(*user) != typeid(QFrame));
  }

  void GlobalCard_FollowsAStyleSwitch()
  {
    // The reserved group takes the style's icon color, so a switch between
    // the Dark and the Light style recolours its card and its matrix chips.
    this->RaiseAdvancedFace();
    const QColor icon(QStringLiteral("#123456"));
    const QmitkMxNTest::ScopedStyleSheet style(QmitkMxNTest::IconColorStyleSheet(icon.name()));
    Pump();

    bool barRecoloured = false;
    for (const auto* frame : CardFor("global")->findChildren<QFrame*>())
    {
      barRecoloured = barRecoloured || frame->styleSheet().contains(icon.name());
    }
    CPPUNIT_ASSERT_MESSAGE("The card's bar takes the new icon color", barRecoloured);

    // The chip's fill, right of its label.
    const QImage chip = PaintChip(0, QmitkMxNSyncAxis::Time);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The Time chips take it too", icon.name().toStdString(),
                                 QColor(chip.pixel(chip.width() - 6, chip.height() - 6)).name().toStdString());
  }

  void GlobalCard_RefusesAssign()
  {
    const auto other = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, other);
    Pump();

    const auto snapshot = [this]()
    {
      std::vector<std::string> state;
      for (std::size_t cell = 0; cell < 3; ++cell)
      {
        state.push_back(m_Editor->GetCellSelectionGroup(CellId(cell)));
        for (const auto dimension : QmitkMxNAllSyncDimensions)
        {
          const auto link = m_Editor->GetSyncLink(CellId(cell), dimension);
          state.push_back(link.has_value() ? link->group : std::string("-"));
        }
      }
      return state;
    };
    const auto before = snapshot();
    // The engine reserves the id in every spelling, so a Replace join under any
    // of them must be refused before it clears a window's other links.
    for (const std::string spelling : { "global", "Global", "GLOBAL", " global " })
    {
      for (const auto mode : { QmitkMxNGroupJoinMode::Replace, QmitkMxNGroupJoinMode::MergeOverwriteCollisions,
                               QmitkMxNGroupJoinMode::FillEmpty })
      {
        m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, spelling, mode);
        Pump();
        CPPUNIT_ASSERT_MESSAGE("Assigning to the reserved group, spelled '" + spelling + "', changes no link (mode "
                                 + std::to_string(static_cast<int>(mode)) + ")",
                               before == snapshot());
      }
    }
  }

  void GlobalCard_RefusesSelectionToggle()
  {
    // Every window counts as a member of the reserved group, so toggling
    // selection on it would move or reset every window's selection group.
    const auto other = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0), CellId(1) }, other);
    m_Widget->ApplySelectionToGroup(other, true);
    Pump();
    std::vector<std::string> before;
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      before.push_back(m_Editor->GetCellSelectionGroup(CellId(cell)));
    }
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A window must sit in a user group's selection for the test to mean anything",
                                 other, before[0]);

    for (const std::string spelling : { "global", "Global" })
    {
      for (const bool enabled : { false, true })
      {
        m_Widget->ApplySelectionToGroup(spelling, enabled);
        Pump();
        for (std::size_t cell = 0; cell < 3; ++cell)
        {
          CPPUNIT_ASSERT_EQUAL_MESSAGE("Toggling selection on the reserved group, spelled '" + spelling + "', to "
                                         + (enabled ? "on" : "off") + ", keeps every window's selection group",
                                       before[cell], m_Editor->GetCellSelectionGroup(CellId(cell)));
        }
      }
    }
  }

  void GlobalGroup_ActionsChangeNothing()
  {
    // Every window counts as a member of the reserved group, which the user
    // cannot edit: a group action on it must neither touch a window nor tell
    // the surfaces that something changed.
    const auto other = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(0) }, other);
    Pump();
    const auto snapshot = [this]()
    {
      std::vector<std::string> state;
      for (std::size_t cell = 0; cell < 3; ++cell)
      {
        state.push_back(m_Editor->GetCellSelectionGroup(CellId(cell)));
        for (const auto dimension : QmitkMxNAllSyncDimensions)
        {
          const auto link = m_Editor->GetSyncLink(CellId(cell), dimension);
          state.push_back(link.has_value() ? link->group : std::string("-"));
        }
      }
      return state;
    };
    const auto before = snapshot();

    std::vector<std::pair<std::string, std::function<void()>>> actions;
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      for (const bool enabled : { true, false })
      {
        actions.emplace_back(std::string("ApplyDimensionToGroup ") + QmitkMxNSyncDimensionToLinkKey(dimension)
                               + (enabled ? " on" : " off"),
                             [this, dimension, enabled]()
                             { m_Widget->ApplyDimensionToGroup(QmitkMxNGlobalGroupId, dimension, enabled); });
      }
    }
    actions.emplace_back("LinkNavigationBundle", [this]() { m_Widget->LinkNavigationBundle(QmitkMxNGlobalGroupId); });
    actions.emplace_back("RemoveCellsFromGroup",
                         [this]()
                         { m_Widget->RemoveCellsFromGroup(QStringList{ CellId(0), CellId(1) }, QmitkMxNGlobalGroupId); });
    for (const auto& [name, action] : actions)
    {
      const SyncNotificationCounter notifications(m_Editor.get());
      action();
      Pump();
      CPPUNIT_ASSERT_EQUAL_MESSAGE(name + " on the reserved group reports no change", 0, notifications.Count());
      CPPUNIT_ASSERT_MESSAGE(name + " on the reserved group changes no link", before == snapshot());
    }
  }

  void GlobalGroup_ReinitLeavesGeometry()
  {
    auto image = mitk::DataNode::New();
    image->SetName("image");
    image->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f));
    image->SetIntProperty("layer", 0);
    m_DataStorage->Add(image);
    for (const auto& [windowId, cell] : m_Editor->GetRenderWindowWidgets())
    {
      mitk::RenderingManager::GetInstance()->InitializeView(cell->GetRenderWindow()->GetVtkRenderWindow(),
                                                            image->GetData()->GetTimeGeometry());
    }
    const auto* navigation = m_Editor->GetRenderWindowWidget(CellId(0))->GetSliceNavigationController();
    const auto* before = navigation->GetInputWorldTimeGeometry();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window has a geometry", nullptr != before);

    m_Widget->ReinitGroupGeometry(QmitkMxNGlobalGroupId);

    CPPUNIT_ASSERT_MESSAGE("Re-initializing the reserved group leaves the first window's geometry alone",
                           before == navigation->GetInputWorldTimeGeometry());
  }

  static void MoveTo(QWidget& target, const QPoint& position)
  {
    const QPointF local(position);
    QMouseEvent move(QEvent::MouseMove, local, local, local, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    static_cast<QObject&>(target).event(&move);
  }

  static void ClickAt(QWidget& target, const QPoint& position)
  {
    const QPointF local(position);
    QMouseEvent press(QEvent::MouseButtonPress, local, local, local, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, local, local, local, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    static_cast<QObject&>(target).event(&press);
    static_cast<QObject&>(target).event(&release);
  }

  /** Move across 'strip''s middle until it reports hovering 'slot'; returns
   *  where it did, or a null point when it never does. */
  static QPoint HoverSlot(QmitkMxNSyncBarcodeWidget& strip, int slot, const QList<int>& hovered)
  {
    for (int x = 0; x < strip.width(); ++x)
    {
      const QPoint position(x, strip.height() / 2);
      MoveTo(strip, position);
      if (!hovered.isEmpty() && slot == hovered.back())
      {
        return position;
      }
    }
    return QPoint();
  }

  void GlobalCard_TimeAxisHoversWithoutOfferingAClick()
  {
    const auto user = m_Widget->CreateGroup();
    Pump();
    auto* reservedStrip = CardFor("global")->findChild<QmitkMxNSyncBarcodeWidget*>();
    auto* userStrip = CardFor(user)->findChild<QmitkMxNSyncBarcodeWidget*>();
    CPPUNIT_ASSERT(nullptr != reservedStrip && nullptr != userStrip);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The reserved card's strip must show its axes for the test to mean anything",
                                 QmitkMxNSyncAxisCount, static_cast<int>(reservedStrip->Slots().size()));
    CPPUNIT_ASSERT_MESSAGE("and Time must apply, or no slot would offer a click anyway",
                           reservedStrip->Slots()[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time)].applicable);
    reservedStrip->resize(240, 24);
    userStrip->resize(240, 24);

    QList<int> hovered;
    int clicks = 0;
    QObject::connect(reservedStrip, &QmitkMxNSyncBarcodeWidget::AxisHovered,
                     [&hovered](int index) { hovered.append(index); });
    QObject::connect(reservedStrip, &QmitkMxNSyncBarcodeWidget::AxisClicked, [&clicks](int) { ++clicks; });
    QObject::connect(reservedStrip, &QmitkMxNSyncBarcodeWidget::Clicked, [&clicks]() { ++clicks; });

    const QPoint onTime = HoverSlot(*reservedStrip, QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time), hovered);
    CPPUNIT_ASSERT_MESSAGE("Pointing at Time is reported, so the windows that follow it light up", !onTime.isNull());
    CPPUNIT_ASSERT_MESSAGE("but the slot offers no click",
                           Qt::PointingHandCursor != reservedStrip->cursor().shape());
    ClickAt(*reservedStrip, onTime);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("and a click on it reports nothing", 0, clicks);

    QList<int> userHovered;
    QObject::connect(userStrip, &QmitkMxNSyncBarcodeWidget::AxisHovered,
                     [&userHovered](int index) { userHovered.append(index); });
    CPPUNIT_ASSERT(!HoverSlot(*userStrip, QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Slice), userHovered).isNull());
    CPPUNIT_ASSERT_MESSAGE("A user card's axis still invites a click",
                           Qt::PointingHandCursor == userStrip->cursor().shape());
  }

  void PlateMenu_OmitsGlobal()
  {
    // Window 0 is as new: on Global for slice and crosshair. Window 1 is in a named group.
    const auto group = m_Widget->CreateGroup();
    m_Widget->AssignCellsToGroup(QStringList{ CellId(1) }, group);
    Pump();
    CPPUNIT_ASSERT_MESSAGE("Fixture: window 0 rests on Global",
                           IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));

    for (const std::size_t cell : { std::size_t{ 0 }, std::size_t{ 1 } })
    {
      auto* overlay = m_Editor->GetRenderWindowWidget(CellId(cell))->findChild<QmitkMxNCellOverlay*>();
      CPPUNIT_ASSERT(nullptr != overlay);
      QMenu menu;
      overlay->PopulatePlateMenu(&menu);
      int submenus = 0;
      for (const auto* action : menu.actions())
      {
        if (nullptr == action->menu())
        {
          continue;
        }
        ++submenus;
        for (const auto* entry : action->menu()->actions())
        {
          // The entries show display names, or the raw id where a group has none.
          CPPUNIT_ASSERT_MESSAGE("Window " + std::to_string(cell) + ": " + action->text().toStdString()
                                   + " does not offer the reserved group",
                                 0 != entry->text().compare(QString::fromLatin1(QmitkMxNGlobalGroupId),
                                                            Qt::CaseInsensitive));
        }
      }
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Add to group and Remove from group", 2, submenus);
    }
  }

  void Matrix_PickerOffersGlobalOnSliceAndCrosshairOnly()
  {
    this->RaiseAdvancedFace();
    auto* picker = m_Widget->findChild<QComboBox*>(QStringLiteral("mxnMatrixGroupPicker"));
    CPPUNIT_ASSERT(nullptr != picker);
    const auto globalId = QString::fromUtf8(QmitkMxNGlobalGroupId);
    const int sliceAxis = AxisIndexOf(QmitkMxNSyncDimension::Slice);
    const int crosshairAxis = AxisIndexOf(QmitkMxNSyncDimension::Crosshair);
    const int zoomAxis = AxisIndexOf(QmitkMxNSyncDimension::Zoom);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a new window rests on the global group on slice",
                           this->IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));

    this->SelectMatrixCells({ { 0, sliceAxis } });
    const int globalIndex = picker->findData(globalId);
    CPPUNIT_ASSERT_MESSAGE("The picker offers the global group on slice", globalIndex >= 0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("and rests on it for a window that is on it", globalIndex, picker->currentIndex());
    const int defaultIndex = picker->findData(QString::fromStdString(m_Editor->GetDefaultSyncGroupName()));
    CPPUNIT_ASSERT_MESSAGE("The user's groups follow it", defaultIndex > globalIndex);

    this->SelectMatrixCells({ { 0, crosshairAxis } });
    CPPUNIT_ASSERT_MESSAGE("The picker offers the global group on crosshair", picker->findData(globalId) >= 0);

    this->SelectMatrixCells({ { 0, zoomAxis } });
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Zoom cannot take the global group", -1, picker->findData(globalId));

    this->SelectMatrixCells({ { 0, sliceAxis }, { 0, zoomAxis } });
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Nor can a selection holding an axis that cannot take it", -1,
                                 picker->findData(globalId));

    m_Widget->ClearCellAxis(CellId(0), QmitkMxNSyncAxis::Slice);
    Pump();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window's slice is unlinked",
                           !m_Editor->GetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice).has_value());
    this->SelectMatrixCells({ { 0, sliceAxis } });
    const int offeredIndex = picker->findData(globalId);
    CPPUNIT_ASSERT_MESSAGE("An unlinked slice is offered the global group as well", offeredIndex >= 0);

    emit picker->activated(offeredIndex);
    Pump();

    CPPUNIT_ASSERT_MESSAGE("Choosing it puts the slice back on the global group",
                           this->IsLinked(0, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId));
  }

  void Matrix_ContextMenuOffersGlobal()
  {
    this->RaiseAdvancedFace();
    auto* matrix = this->Matrix();
    const int crosshairAxis = AxisIndexOf(QmitkMxNSyncDimension::Crosshair);
    m_Widget->ClearCellAxis(CellId(1), QmitkMxNSyncAxis::Crosshair);
    Pump();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window's crosshair is unlinked",
                           !m_Editor->GetSyncLink(CellId(1), QmitkMxNSyncDimension::Crosshair).has_value());

    this->SelectMatrixCells({ { 1, crosshairAxis } });
    const auto selectsOnlyTheCrosshairCell = [matrix, crosshairAxis]()
    {
      const auto selected = matrix->selectionModel()->selectedIndexes();
      return 1 == selected.size() && 1 == selected.front().row() && crosshairAxis == selected.front().column();
    };
    CPPUNIT_ASSERT_MESSAGE("Fixture: the window's crosshair cell is the selection", selectsOnlyTheCrosshairCell());

    // The menu runs its own loop; the poll answers it. It always closes the
    // menu, so a missing entry fails below instead of blocking the test.
    const auto globalName = QString::fromStdString(m_Editor->GetSyncGroupDisplayName(QmitkMxNGlobalGroupId));
    bool opened = false;
    bool selectionKept = false;
    bool offered = false;
    QStringList entries;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, [&]()
    {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (opened || nullptr == menu)
      {
        return;
      }
      opened = true;
      selectionKept = selectsOnlyTheCrosshairCell();
      QAction* global = nullptr;
      for (auto* action : menu->actions())
      {
        if (action->isSeparator())
        {
          continue;
        }
        entries << action->text();
        if (nullptr == global && globalName == action->text())
        {
          global = action;
        }
      }
      offered = nullptr != global;
      if (offered)
      {
        global->trigger();
      }
      menu->close();
    });
    poll.start();
    // An invalid index leaves the selection as it is (see the matrix's
    // customContextMenuRequested handler), so the menu edits exactly that cell.
    emit matrix->customContextMenuRequested(QPoint(-1, -1));
    poll.stop();

    CPPUNIT_ASSERT_MESSAGE("Fixture: a right click on the matrix opens its group menu", opened);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the menu opened on the selected crosshair cell", selectionKept);
    CPPUNIT_ASSERT_MESSAGE("The menu offers '" + globalName.toStdString() + "' on crosshair; it offers: "
                             + entries.join(QStringLiteral(", ")).toStdString(),
                           offered);
    CPPUNIT_ASSERT_MESSAGE("Choosing it puts the crosshair back on the global group",
                           this->IsLinked(1, QmitkMxNSyncDimension::Crosshair, QmitkMxNGlobalGroupId));
  }

  void Matrix_NineColumnsInFamilyOrder()
  {
    this->RaiseAdvancedFace();
    auto* matrix = Matrix();
    CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount, matrix->columnCount());
    const QStringList expected{ "Orientation", "Pan", "Zoom", "Slice", "Time", "Crosshair",
                                "Data selection", "Windowing", "LUT" };
    QStringList headers;
    for (int column = 0; column < matrix->columnCount(); ++column)
    {
      headers << matrix->horizontalHeaderItem(column)->toolTip();
    }
    CPPUNIT_ASSERT_EQUAL(expected.join(QLatin1Char(',')).toStdString(), headers.join(QLatin1Char(',')).toStdString());
  }

  void Matrix_TimeChipIsGlobalAndNotSelectable()
  {
    this->RaiseAdvancedFace();
    const int timeColumn = QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time);
    for (std::size_t cell = 0; cell < 3; ++cell)
    {
      const auto chip = m_Widget->AdvancedMatrixCell(CellId(cell), QmitkMxNSyncAxis::Time);
      CPPUNIT_ASSERT_EQUAL(std::string("global"), chip.group);
      CPPUNIT_ASSERT_EQUAL(std::string("Locked: every window follows the application's time"),
                           chip.toolTip.toStdString());
      const auto* item = Matrix()->item(static_cast<int>(cell), timeColumn);
      CPPUNIT_ASSERT_EQUAL(std::string("Global"), item->text().toStdString());
      CPPUNIT_ASSERT_MESSAGE("A Time chip cannot be selected", !(item->flags() & Qt::ItemIsSelectable));
    }

    SelectMatrixCells({ { 0, timeColumn }, { 1, timeColumn } });
    CPPUNIT_ASSERT_MESSAGE("so the action bar never edits Time",
                           Matrix()->selectionModel()->selectedIndexes().isEmpty());
  }

  // ---------- Refused edits ----------

  /** The menu of 'group''s card, populated as it is when it opens. */
  QMenu* CardMenu(const std::string& group) const
  {
    auto* card = CardFor(group);
    CPPUNIT_ASSERT(nullptr != card);
    for (auto* button : card->findChildren<QToolButton*>())
    {
      if (nullptr != button->menu())
      {
        emit button->menu()->aboutToShow();
        return button->menu();
      }
    }
    CPPUNIT_FAIL("The card has a menu");
    return nullptr;
  }

  static QAction* ActionNamed(QMenu* menu, const QString& text)
  {
    for (auto* action : menu->actions())
    {
      if (action->text() == text)
      {
        return action;
      }
    }
    CPPUNIT_FAIL("The menu offers " + text.toStdString());
    return nullptr;
  }

  void RenameToGlobal_ShowsTheReasonInTheNotice()
  {
    const auto group = m_Widget->CreateGroup();
    Pump();
    CPPUNIT_ASSERT_MESSAGE("precondition: no notice", !this->ConflictNoticeShown());

    // The dialog runs its own loop; the poll answers it.
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, []()
    {
      if (auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget()))
      {
        dialog->setTextValue(QStringLiteral(" global "));
        dialog->accept();
      }
    });
    poll.start();
    ActionNamed(CardMenu(group), QStringLiteral("Rename..."))->trigger();
    poll.stop();

    CPPUNIT_ASSERT_MESSAGE("The reason is shown, not only logged", this->ConflictNoticeShown());
    CPPUNIT_ASSERT_MESSAGE("It names the reserved name: " + this->ConflictNotice()->GetMessage().toStdString(),
                           this->ConflictNotice()->GetMessage().contains(QStringLiteral("reserved")));
    CPPUNIT_ASSERT_EQUAL(group, m_Editor->GetSyncGroupDisplayName(group));
  }

  void ReservedColor_ShowsTheReasonInTheNotice()
  {
    const auto group = m_Widget->CreateGroup();
    Pump();
    const auto before = m_Editor->GetSyncGroupColor(group);

    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, []()
    {
      if (auto* dialog = qobject_cast<QColorDialog*>(QApplication::activeModalWidget()))
      {
        dialog->setCurrentColor(QColor(QStringLiteral("#c7c7c7")));
        dialog->accept();
      }
    });
    poll.start();
    ActionNamed(CardMenu(group), QStringLiteral("Change color..."))->trigger();
    poll.stop();

    CPPUNIT_ASSERT_MESSAGE("The reason is shown, not only logged", this->ConflictNoticeShown());
    CPPUNIT_ASSERT_MESSAGE("It names the reserved colour: " + this->ConflictNotice()->GetMessage().toStdString(),
                           this->ConflictNotice()->GetMessage().contains(QStringLiteral("reserved")));
    CPPUNIT_ASSERT(before == m_Editor->GetSyncGroupColor(group));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNLayoutEditorWidget)
