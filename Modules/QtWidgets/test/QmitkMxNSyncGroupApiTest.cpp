/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include "QmitkMxNTestSupport.h"

#include <QmitkMultiWidgetLayoutManager.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindowWidget.h>
#include <QmitkSynchronizedNodeSelectionWidget.h>
#include <QmitkSynchronizedWidgetConnector.h>

#include <mitkException.h>
#include <mitkGlobalPosition.h>
#include <mitkRenderingManager.h>
#include <mitkSelectedPositionScope.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QPalette>

#include <string>
#include <vector>

/**
 * Tests the canonical sync-group lifecycle API on QmitkMxNMultiWidget:
 *   - AddSynchronizationGroup throws on invalid index / null storage
 *   - AddSynchronizationGroup is idempotent
 *   - SetSynchronizationGroup auto-creates, moves between groups, and is
 *     edge-idempotent on the same group
 *   - NextFreeSyncGroupIndex picks gaps
 *   - The reserved group 'global' cannot be created, joined, removed,
 *     renamed or recoloured; its display name and a band of colours around
 *     the colours it takes are reserved as well
 *
 * The test surfaces the protected 'GetSyncGroupConnector' / 'GetSyncGroupCount'
 * accessors via a thin subclass to inspect connector identity and registered
 * group count without leaking these into the production public API. Connector
 * state (m_SelectAll auto-reset when the connection counter drops to zero) is
 * used to detect double-Connect regressions without probing the counter.
 */
class TestableQmitkMxNMultiWidget : public QmitkMxNMultiWidget
{
public:
  using QmitkMxNMultiWidget::QmitkMxNMultiWidget;
  using QmitkMxNMultiWidget::GetSyncGroupConnector;
  using QmitkMxNMultiWidget::GetSyncGroupCount;
};

class QmitkMxNSyncGroupApiTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNSyncGroupApiTestSuite);
  MITK_TEST(Add_RejectsZero);
  MITK_TEST(Add_RejectsNegative);
  MITK_TEST(Add_ThrowsWithoutDataStorage);
  MITK_TEST(Add_EmitsSignalOnFirstCall);
  MITK_TEST(Add_IsIdempotent);
  MITK_TEST(Add_ExplicitNameTakenByOtherIndex_Throws);
  MITK_TEST(Add_InvalidExplicitName_Throws);
  MITK_TEST(Set_RejectsNullWidget);
  MITK_TEST(Set_AutoCreatesMissingGroup);
  MITK_TEST(Set_AssignsWidgetToTargetGroup);
  MITK_TEST(Set_MovesWidgetBetweenGroups);
  MITK_TEST(Set_IsIdempotentOnSameGroup);
  MITK_TEST(NextFreeSyncGroupIndex_PicksLowestUnused);
  MITK_TEST(SetSyncLink_ReservedGroup_StoredCanonicallyOnPositionAxes);
  MITK_TEST(SelectedPosition_UnknownWindowThrows);
  MITK_TEST(SelectedPosition_NoCellThrowsNoRenderWindow);
  MITK_TEST(SelectedPosition_AliasNamesTheCellItResolvesTo);
  MITK_TEST(SelectedPosition_ScopeAndNameMismatchThrows);
  MITK_TEST(SelectedPosition_AllWindowsHasNoSinglePoint);
  MITK_TEST(SelectedPosition_GlobalReadsAndWritesTheGlobalPosition);
  MITK_TEST(Reserved_AddSynchronizationGroup_Throws);
  MITK_TEST(Reserved_SetSyncLink_ThrowsOnRefusingDimensions);
  MITK_TEST(Reserved_SetCellSelectionGroup_Throws);
  MITK_TEST(Reserved_RemoveSynchronizationGroup_Throws);
  MITK_TEST(RemoveSynchronizationGroup_TiesFallBackToRest);
  MITK_TEST(RestSyncLink_KeepsALinkAtRestWithItsOffset);
  MITK_TEST(GetRestSyncGroup_IsWhereANewWindowLinks);
  MITK_TEST(Reserved_SetSyncGroupDisplayNameOfGlobal_Throws);
  MITK_TEST(Reserved_SetSyncGroupColorOfGlobal_Throws);
  MITK_TEST(Reserved_DisplayNameGlobal_Throws);
  MITK_TEST(ReservedBand_RefusesNearBothIconColors);
  MITK_TEST(ReservedBand_RefusesTheLiveIconColor);
  MITK_TEST(GetSyncGroupInfos_DoesNotListGlobal);
  MITK_TEST(GetSyncGroupColorAndName_GlobalIsReserved);
  MITK_TEST(GetSyncGroupColor_GlobalFollowsTheStyleSheet);
  MITK_TEST(GetSyncGroupColor_LightStyleTakesDarkGrayIcons);
  MITK_TEST(GlobalTakesNoPaletteSlot);
  MITK_TEST(ResolveCellGroupIdentity_FreshWindowStaysMono);
  MITK_TEST(SyncAxes_AreInFamilyOrder);
  MITK_TEST(SyncAxisDimension_TimeAndSelectionHaveNone);
  MITK_TEST(BuildBarcodeSlots_NineSlotsInFamilyOrder_TimeIsGlobal);
  MITK_TEST(BuildBarcodeSlots_GlobalUsesTheOverlayColorInEveryStyle);
  MITK_TEST(CellsSharingAxis_TimeIsGlobalOnly);
  MITK_TEST(CellsSharingAxis_EmptyWhileNoCellTree);
  MITK_TEST(ResolveCellAxisGroup_TimeNeverTouchesSelection);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::DataNode::Pointer m_Node1;
  mitk::DataNode::Pointer m_Node2;

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DataStorage = mitk::StandaloneDataStorage::New();

    // QmitkRenderWindowDataNodeTableModel sorts its node list by the int
    // "layer" property and its comparator returns true unconditionally when
    // the lookup fails for either side, which violates strict-weak-ordering
    // and trips MSVC's debug-mode _Debug_lt_pred check during SelectAll().
    // Test nodes therefore carry an explicit node-level layer so the lookup
    // always succeeds with the (renderer-less) widgets used here.
    // TODO: drop the SetIntProperty("layer", ...) calls below once
    //       QmitkRenderWindowDataNodeTableModel::UpdateModelData's comparator
    //       is fixed to be strict-weak-ordered (return false when neither
    //       node has the property).
    //       NOTE: the same workaround is duplicated in
    //       'QmitkSynchronizedWidgetConnectorTest.cpp' -- keep both in sync
    //       and remove together.
    m_Node1 = mitk::DataNode::New();
    m_Node1->SetName("node1");
    m_Node1->SetIntProperty("layer", 0);
    m_DataStorage->Add(m_Node1);

    m_Node2 = mitk::DataNode::New();
    m_Node2->SetName("node2");
    m_Node2->SetIntProperty("layer", 1);
    m_DataStorage->Add(m_Node2);
  }

  void tearDown() override
  {
    m_Node1 = nullptr;
    m_Node2 = nullptr;
    m_DataStorage = nullptr;
  }

  /**
   * Records SyncGroupAdded emissions via a lambda connection. Avoids the
   * QSignalSpy dependency on Qt::Test (not linked into MitkQtWidgets).
   */
  struct AddedRecorder
  {
    int count = 0;
    int lastIndex = -1;
    QMetaObject::Connection conn;

    explicit AddedRecorder(QmitkMxNMultiWidget& widget)
    {
      conn = QObject::connect(&widget, &QmitkMxNMultiWidget::SyncGroupAdded,
                              [this](int index) { ++count; lastIndex = index; });
    }
    ~AddedRecorder() { QObject::disconnect(conn); }
  };

  /** Returns the connector for `index` or nullptr if no group exists. */
  static QmitkSynchronizedWidgetConnector* ConnectorOf(const TestableQmitkMxNMultiWidget& w,
                                                       int index)
  {
    return w.GetSyncGroupConnector(index);
  }

  static std::size_t ConnectorCount(const TestableQmitkMxNMultiWidget& w)
  {
    return w.GetSyncGroupCount();
  }

  // ---------- Add ----------

  void Add_RejectsZero()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    AddedRecorder rec(widget);

    CPPUNIT_ASSERT_THROW(widget.AddSynchronizationGroup(0), mitk::Exception);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, ConnectorCount(widget));
    CPPUNIT_ASSERT_EQUAL(0, rec.count);
  }

  void Add_RejectsNegative()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    AddedRecorder rec(widget);

    CPPUNIT_ASSERT_THROW(widget.AddSynchronizationGroup(-1), mitk::Exception);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, ConnectorCount(widget));
    CPPUNIT_ASSERT_EQUAL(0, rec.count);
  }

  void Add_ThrowsWithoutDataStorage()
  {
    TestableQmitkMxNMultiWidget widget;
    // Deliberately do not set a data storage.
    CPPUNIT_ASSERT_THROW(widget.AddSynchronizationGroup(1), mitk::Exception);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, ConnectorCount(widget));
  }

  void Add_EmitsSignalOnFirstCall()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    AddedRecorder rec(widget);

    widget.AddSynchronizationGroup(7);

    CPPUNIT_ASSERT_EQUAL(1, rec.count);
    CPPUNIT_ASSERT_EQUAL(7, rec.lastIndex);
    CPPUNIT_ASSERT(nullptr != ConnectorOf(widget, 7));
  }

  void Add_IsIdempotent()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    AddedRecorder rec(widget);

    widget.AddSynchronizationGroup(1);
    auto* const firstConnector = ConnectorOf(widget, 1);
    CPPUNIT_ASSERT(nullptr != firstConnector);

    // Mutate connector state so a silent replacement would be observable.
    firstConnector->ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL(false, firstConnector->GetSelectionMode());

    widget.AddSynchronizationGroup(1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Idempotent Add must not re-emit",
                                 1, rec.count);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Map size must remain 1",
                                 std::size_t{1}, ConnectorCount(widget));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Connector instance must be preserved",
                                 firstConnector, ConnectorOf(widget, 1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Connector state must be preserved",
                                 false, firstConnector->GetSelectionMode());
  }

  void Add_ExplicitNameTakenByOtherIndex_Throws()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.AddSynchronizationGroup(1, "main");
    AddedRecorder rec(widget);

    CPPUNIT_ASSERT_THROW(widget.AddSynchronizationGroup(3, "main"), mitk::Exception);

    CPPUNIT_ASSERT_MESSAGE("A rejected name must not leave a connector behind",
                           nullptr == ConnectorOf(widget, 3));
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, ConnectorCount(widget));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A rejected name must not announce a group", 0, rec.count);
  }

  void Add_InvalidExplicitName_Throws()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    AddedRecorder rec(widget);

    CPPUNIT_ASSERT_THROW(widget.AddSynchronizationGroup(2, "not/url safe"), mitk::Exception);

    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, ConnectorCount(widget));
    CPPUNIT_ASSERT_EQUAL(0, rec.count);
  }

  // ---------- Set ----------

  void Set_RejectsNullWidget()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);

    CPPUNIT_ASSERT_THROW(widget.SetSynchronizationGroup(nullptr, 1), mitk::Exception);
  }

  void Set_AutoCreatesMissingGroup()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    AddedRecorder rec(widget);

    QmitkSynchronizedNodeSelectionWidget nodeWidget(nullptr);
    nodeWidget.SetDataStorage(m_DataStorage);

    widget.SetSynchronizationGroup(&nodeWidget, 5);

    CPPUNIT_ASSERT_EQUAL(1, rec.count);
    CPPUNIT_ASSERT_EQUAL(5, rec.lastIndex);
    CPPUNIT_ASSERT(nullptr != ConnectorOf(widget, 5));
  }

  void Set_AssignsWidgetToTargetGroup()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);

    QmitkSynchronizedNodeSelectionWidget nodeWidget(nullptr);
    nodeWidget.SetDataStorage(m_DataStorage);

    widget.SetSynchronizationGroup(&nodeWidget, 3);

    CPPUNIT_ASSERT_EQUAL(3, nodeWidget.GetSyncGroup());
  }

  void Set_MovesWidgetBetweenGroups()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);

    QmitkSynchronizedNodeSelectionWidget nodeWidget(nullptr);
    nodeWidget.SetDataStorage(m_DataStorage);

    widget.SetSynchronizationGroup(&nodeWidget, 1);
    CPPUNIT_ASSERT_EQUAL(1, nodeWidget.GetSyncGroup());

    widget.SetSynchronizationGroup(&nodeWidget, 2);
    CPPUNIT_ASSERT_EQUAL(2, nodeWidget.GetSyncGroup());

    auto* const g1 = ConnectorOf(widget, 1);
    auto* const g2 = ConnectorOf(widget, 2);
    CPPUNIT_ASSERT(nullptr != g1);
    CPPUNIT_ASSERT(nullptr != g2);

    // Toggling the target group's mode should propagate to the widget.
    g2->ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Widget must follow its target group",
                                 false, nodeWidget.GetSelectAll());

    // Reset; toggling the old group must NOT propagate to the moved widget.
    nodeWidget.SetSelectAll(true);
    g1->ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Widget must be disconnected from its old group",
                                 true, nodeWidget.GetSelectAll());
  }

  void Set_IsIdempotentOnSameGroup()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);

    QmitkSynchronizedNodeSelectionWidget nodeWidget(nullptr);
    nodeWidget.SetDataStorage(m_DataStorage);

    widget.SetSynchronizationGroup(&nodeWidget, 1);
    auto* const connector = ConnectorOf(widget, 1);
    CPPUNIT_ASSERT(nullptr != connector);

    // Drive m_SelectAll false. After ONE legitimate Disconnect the connection
    // counter must reach zero and the connector auto-rearms m_SelectAll = true
    // (see QmitkSynchronizedWidgetConnector::DeregisterWidget). If Set had
    // double-Connected, one disconnect would leave the counter at 1 and
    // m_SelectAll would stay false.
    connector->ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL(false, connector->GetSelectionMode());

    widget.SetSynchronizationGroup(&nodeWidget, 1);  // idempotent
    widget.SetSynchronizationGroup(&nodeWidget, 1);  // idempotent again

    widget.SetSynchronizationGroup(&nodeWidget, 2);  // single Disconnect on group 1

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "A single Disconnect must drive group-1's counter to zero "
      "(no double-Connect)",
      true, connector->GetSelectionMode());
  }

  // ---------- NextFreeSyncGroupIndex ----------

  void NextFreeSyncGroupIndex_PicksLowestUnused()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);

    CPPUNIT_ASSERT_EQUAL(1, widget.NextFreeSyncGroupIndex());

    widget.AddSynchronizationGroup(1);
    CPPUNIT_ASSERT_EQUAL(2, widget.NextFreeSyncGroupIndex());

    widget.AddSynchronizationGroup(3);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Should fill the gap at 2",
                                 2, widget.NextFreeSyncGroupIndex());

    widget.AddSynchronizationGroup(2);
    CPPUNIT_ASSERT_EQUAL(4, widget.NextFreeSyncGroupIndex());
  }

  void SetSyncLink_ReservedGroup_StoredCanonicallyOnPositionAxes()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto cell = widget.GetRenderWindowWidgets().begin()->first;

    widget.SetSyncLink(cell, QmitkMxNSyncDimension::Slice, "Global", 2);
    widget.SetSyncLink(cell, QmitkMxNSyncDimension::Crosshair, "global");

    const auto slice = widget.GetSyncLink(cell, QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT(slice.has_value());
    CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNGlobalGroupId), slice->group);
    CPPUNIT_ASSERT_EQUAL(2, std::get<int>(slice->offset));
    CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNGlobalGroupId),
                         widget.GetSyncLink(cell, QmitkMxNSyncDimension::Crosshair)->group);

    for (const auto& info : widget.GetSyncGroupInfos())
    {
      CPPUNIT_ASSERT_MESSAGE("The reserved group takes no palette entry", QmitkMxNGlobalGroupId != info.id);
    }
  }

  void SelectedPosition_UnknownWindowThrows()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    mitk::Point3D position;
    position.Fill(0.0);
    const auto unknown = QStringLiteral("mxn__nosuchwindow");
    CPPUNIT_ASSERT_THROW(widget.SetSelectedPosition(position, mitk::SelectedPositionScope::Window, unknown),
                         mitk::UnknownRenderWindowException);
    CPPUNIT_ASSERT_THROW(widget.GetSelectedPosition(mitk::SelectedPositionScope::Window, unknown),
                         mitk::UnknownRenderWindowException);
    CPPUNIT_ASSERT_EQUAL(1u, widget.GetNumberOfRenderWindowWidgets());
  }

  void SelectedPosition_NoCellThrowsNoRenderWindow()
  {
    // Not initialized: no cell and so no active one, the state a layout rebuild
    // passes through.
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the editor has no active window", nullptr == widget.GetActiveRenderWindowWidget());

    mitk::Point3D position;
    position.Fill(0.0);
    CPPUNIT_ASSERT_THROW(widget.SetSelectedPosition(position, mitk::SelectedPositionScope::ActiveWindow),
                         mitk::NoRenderWindowException);
    CPPUNIT_ASSERT_THROW(widget.GetSelectedPosition(mitk::SelectedPositionScope::ActiveWindow),
                         mitk::NoRenderWindowException);
  }

  void SelectedPosition_AliasNamesTheCellItResolvesTo()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto cell = FirstWindow(widget);
    const auto alias = QStringLiteral("axial");
    CPPUNIT_ASSERT_MESSAGE("Fixture: the only window is the active one",
                           nullptr != widget.GetActiveRenderWindowWidget()
                             && widget.GetActiveRenderWindowWidget() == widget.GetRenderWindowWidget(cell));
    CPPUNIT_ASSERT_MESSAGE("Fixture: the alias resolves to that window",
                           widget.GetRenderWindow(alias) == widget.GetRenderWindowWidget(cell)->GetRenderWindow());

    mitk::Point3D position;
    position[0] = 4.5;
    position[1] = -6.0;
    position[2] = 7.25;
    CPPUNIT_ASSERT_MESSAGE("Fixture: the position is not already selected",
                           position != mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCursor());

    CPPUNIT_ASSERT_NO_THROW_MESSAGE("The alias names a window in the Window scope",
                                    widget.SetSelectedPosition(position, mitk::SelectedPositionScope::Window, alias));
    CPPUNIT_ASSERT_MESSAGE("Reading through the alias gives the position written",
                           position == widget.GetSelectedPosition(mitk::SelectedPositionScope::Window, alias));
    CPPUNIT_ASSERT_MESSAGE("The window the alias resolves to holds it",
                           position == widget.GetSelectedPosition(mitk::SelectedPositionScope::Window, cell));
  }

  void SelectedPosition_ScopeAndNameMismatchThrows()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto cell = widget.GetRenderWindowWidgets().begin()->first;

    mitk::Point3D position;
    position.Fill(0.0);
    // A mismatch is a plain mitk::Exception, not an unknown window.
    const auto throwsMismatch = [](const auto& call)
    {
      try
      {
        call();
      }
      catch (const mitk::UnknownRenderWindowException&)
      {
        return false;
      }
      catch (const mitk::Exception&)
      {
        return true;
      }
      return false;
    };
    CPPUNIT_ASSERT(throwsMismatch([&]() { widget.SetSelectedPosition(position, mitk::SelectedPositionScope::Window); }));
    CPPUNIT_ASSERT(throwsMismatch([&]() { widget.GetSelectedPosition(mitk::SelectedPositionScope::Window); }));
    for (const auto scope : { mitk::SelectedPositionScope::ActiveWindow,
                              mitk::SelectedPositionScope::Global,
                              mitk::SelectedPositionScope::AllWindows })
    {
      CPPUNIT_ASSERT_THROW(widget.SetSelectedPosition(position, scope, cell), mitk::Exception);
      CPPUNIT_ASSERT_THROW(widget.GetSelectedPosition(scope, cell), mitk::Exception);
    }
  }

  void SelectedPosition_AllWindowsHasNoSinglePoint()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    CPPUNIT_ASSERT_THROW(widget.GetSelectedPosition(mitk::SelectedPositionScope::AllWindows), mitk::Exception);
  }

  void SelectedPosition_GlobalReadsAndWritesTheGlobalPosition()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();

    mitk::Point3D position;
    position[0] = 1.5;
    position[1] = -2.0;
    position[2] = 3.25;
    widget.SetSelectedPosition(position, mitk::SelectedPositionScope::Global);

    CPPUNIT_ASSERT(position == globalPosition->GetCutPoint());
    CPPUNIT_ASSERT(position == globalPosition->GetCursor());

    mitk::Point3D cursor;
    cursor[0] = 7.0;
    cursor[1] = 8.0;
    cursor[2] = 9.0;
    globalPosition->Set(position, cursor);
    CPPUNIT_ASSERT(cursor == widget.GetSelectedPosition(mitk::SelectedPositionScope::Global));
  }

  // ---------- The reserved group 'global' ----------

  /** The id of the reserved group, in the spellings that all name it. */
  static std::vector<std::string> GlobalSpellings()
  {
    return { "global", "Global", "GLOBAL", "gLoBaL" };
  }

  static QString FirstWindow(const QmitkMxNMultiWidget& widget)
  {
    return widget.ListWindowDescriptors().front().id;
  }

  void Reserved_AddSynchronizationGroup_Throws()
  {
    TestableQmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.AddSynchronizationGroup(1);
    AddedRecorder rec(widget);

    for (const auto& id : GlobalSpellings())
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(id, widget.AddSynchronizationGroup(2, id), QmitkMxNReservedGroupException);
      // Naming it is a caller's bug also where the call would be idempotent.
      CPPUNIT_ASSERT_THROW_MESSAGE(id, widget.AddSynchronizationGroup(1, id), QmitkMxNReservedGroupException);
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{ 1 }, ConnectorCount(widget));
    CPPUNIT_ASSERT_EQUAL(0, rec.count);
  }

  void Reserved_SetSyncLink_ThrowsOnRefusingDimensions()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto windowId = FirstWindow(widget);

    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      // Slice and crosshair take the reserved group, see SetSyncLink_ReservedGroup_StoredCanonicallyOnPositionAxes.
      if (QmitkMxNSyncAxisAcceptsGlobal(QmitkMxNSyncAxisOf(dimension)))
      {
        continue;
      }
      const auto before = widget.GetSyncLink(windowId, dimension);
      for (const auto& id : GlobalSpellings())
      {
        CPPUNIT_ASSERT_THROW_MESSAGE(std::string(QmitkMxNSyncDimensionToLinkKey(dimension)) + " " + id,
                                     widget.SetSyncLink(windowId, dimension, id), QmitkMxNReservedGroupException);
      }
      const auto after = widget.GetSyncLink(windowId, dimension);
      CPPUNIT_ASSERT_MESSAGE(std::string("The link on ") + QmitkMxNSyncDimensionToLinkKey(dimension) + " stays",
                             before.has_value() == after.has_value()
                               && (!before.has_value() || before->group == after->group));
    }
  }

  void Reserved_SetCellSelectionGroup_Throws()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto windowId = FirstWindow(widget);
    const auto before = widget.GetCellSelectionGroup(windowId);

    for (const auto& id : GlobalSpellings())
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(id, widget.SetCellSelectionGroup(windowId, id), QmitkMxNReservedGroupException);
    }
    CPPUNIT_ASSERT_EQUAL(before, widget.GetCellSelectionGroup(windowId));
  }

  void Reserved_RemoveSynchronizationGroup_Throws()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    for (const auto& id : GlobalSpellings())
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(id, widget.RemoveSynchronizationGroup(id), QmitkMxNReservedGroupException);
    }
  }

  void RemoveSynchronizationGroup_TiesFallBackToRest()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto windowId = FirstWindow(widget);
    widget.AddSynchronizationGroup(widget.NextFreeSyncGroupIndex(), "removed");
    for (const auto dimension : { QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair,
                                  QmitkMxNSyncDimension::Windowing, QmitkMxNSyncDimension::Lut,
                                  QmitkMxNSyncDimension::Pan })
    {
      widget.SetSyncLink(windowId, dimension, "removed");
    }

    widget.RemoveSynchronizationGroup("removed");

    // Where a new window rests, as the layout editor's delete leaves it.
    const auto groupOn = [&](QmitkMxNSyncDimension dimension)
    {
      const auto link = widget.GetSyncLink(windowId, dimension);
      CPPUNIT_ASSERT_MESSAGE(std::string("A link on ") + QmitkMxNSyncDimensionToLinkKey(dimension), link.has_value());
      return link->group;
    };
    CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNGlobalGroupId), groupOn(QmitkMxNSyncDimension::Slice));
    CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNGlobalGroupId), groupOn(QmitkMxNSyncDimension::Crosshair));
    CPPUNIT_ASSERT_EQUAL(widget.GetDefaultSyncGroupName(), groupOn(QmitkMxNSyncDimension::Windowing));
    CPPUNIT_ASSERT_EQUAL(widget.GetDefaultSyncGroupName(), groupOn(QmitkMxNSyncDimension::Lut));
    CPPUNIT_ASSERT_MESSAGE("Pan unlinks", !widget.GetSyncLink(windowId, QmitkMxNSyncDimension::Pan).has_value());
  }

  void RestSyncLink_KeepsALinkAtRestWithItsOffset()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto windowId = FirstWindow(widget);
    widget.SetSyncLink(windowId, QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId, 2);

    widget.RestSyncLink(windowId, QmitkMxNSyncDimension::Slice);

    const auto link = widget.GetSyncLink(windowId, QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("The link stays on its rest group",
                           link.has_value() && std::string(QmitkMxNGlobalGroupId) == link->group);
    CPPUNIT_ASSERT_MESSAGE("with its offset", std::holds_alternative<int>(link->offset) && 2 == std::get<int>(link->offset));
  }

  void GetRestSyncGroup_IsWhereANewWindowLinks()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto windowId = FirstWindow(widget);

    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      const auto link = widget.GetSyncLink(windowId, dimension);
      const auto rest = widget.GetRestSyncGroup(dimension);
      CPPUNIT_ASSERT_MESSAGE(std::string("A new window links ") + QmitkMxNSyncDimensionToLinkKey(dimension)
                               + " to where it rests",
                             (link.has_value() ? std::optional<std::string>(link->group) : std::nullopt) == rest);
    }
  }

  void Reserved_SetSyncGroupDisplayNameOfGlobal_Throws()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    for (const auto& id : GlobalSpellings())
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(id, widget.SetSyncGroupDisplayName(id, "Everything"),
                                   QmitkMxNReservedGroupException);
    }
    CPPUNIT_ASSERT_EQUAL(std::string("Global"), widget.GetSyncGroupDisplayName(QmitkMxNGlobalGroupId));
  }

  void Reserved_SetSyncGroupColorOfGlobal_Throws()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto before = widget.GetSyncGroupColor(QmitkMxNGlobalGroupId);

    for (const auto& id : GlobalSpellings())
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(id, widget.SetSyncGroupColor(id, QColor("#E1707A")),
                                   QmitkMxNReservedGroupException);
    }
    CPPUNIT_ASSERT(before == widget.GetSyncGroupColor(QmitkMxNGlobalGroupId));
  }

  void Reserved_DisplayNameGlobal_Throws()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto group = widget.GetDefaultSyncGroupName();
    widget.SetSyncGroupDisplayName(group, "Tumor");

    for (const auto* name : { "Global", "global", " global ", "GLOBAL\t" })
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(name, widget.SetSyncGroupDisplayName(group, name), QmitkMxNReservedGroupException);
    }
    CPPUNIT_ASSERT_EQUAL(std::string("Tumor"), widget.GetSyncGroupDisplayName(group));

    // Only the name itself is reserved.
    widget.SetSyncGroupDisplayName(group, "Global view");
    CPPUNIT_ASSERT_EQUAL(std::string("Global view"), widget.GetSyncGroupDisplayName(group));
  }

  void ReservedBand_RefusesNearBothIconColors()
  {
    // As in the Light style, the live icon color lies on the fixed band, so
    // that the band alone decides.
    const QmitkMxNTest::ScopedStyleSheet style(QmitkMxNTest::IconColorStyleSheet(QStringLiteral("#424242")));
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto group = widget.GetDefaultSyncGroupName();
    widget.SetSyncGroupColor(group, QColor("#ff0000"));

    // Below a CIE76 distance of 15 to #c7c7c7 or to #424242.
    for (const auto* color : { "#c7c7c7", "#e8e8e8", "#a0a0a0", "#c7c0c0", "#424242", "#303030", "#505050" })
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(color, widget.SetSyncGroupColor(group, QColor(color)),
                                   QmitkMxNReservedGroupException);
      CPPUNIT_ASSERT_MESSAGE(std::string("The colour stays after refusing ") + color,
                             QColor("#ff0000") == widget.GetSyncGroupColor(group));
    }

    // Just outside the band, and every default hue.
    for (const auto* color : { "#ffffff", "#808080", "#000000", "#6FA8DC", "#93C47D", "#B08FD9", "#76C7C0",
                               "#C9C97A", "#D08FB8", "#F0B26B", "#E1707A" })
    {
      CPPUNIT_ASSERT_NO_THROW_MESSAGE(color, widget.SetSyncGroupColor(group, QColor(color)));
      CPPUNIT_ASSERT_MESSAGE(color, QColor(color) == widget.GetSyncGroupColor(group));
    }

    // The edge of the band at 15: the grays one step inside and one step outside
    // it, at about 14.9 / 15.3 above #c7c7c7, 14.8 / 15.1 below it, 14.8 / 15.2
    // above #424242 and 14.7 / 15.2 below it.
    for (const auto* color : { "#f1f1f1", "#9f9f9f", "#656565", "#222222" })
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(color, widget.SetSyncGroupColor(group, QColor(color)),
                                   QmitkMxNReservedGroupException);
    }
    for (const auto* color : { "#f2f2f2", "#9e9e9e", "#666666", "#212121" })
    {
      CPPUNIT_ASSERT_NO_THROW_MESSAGE(color, widget.SetSyncGroupColor(group, QColor(color)));
    }
  }

  void ReservedBand_RefusesTheLiveIconColor()
  {
    // A custom style sheet whose icon color is neither #424242 nor #c7c7c7
    // still keeps user groups from looking like the reserved one.
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto group = widget.GetDefaultSyncGroupName();

    CPPUNIT_ASSERT_NO_THROW_MESSAGE("Fixture: #808080 lies outside the fixed band",
                                    widget.SetSyncGroupColor(group, QColor("#808080")));
    widget.SetSyncGroupColor(group, QColor("#ff0000"));

    const QmitkMxNTest::ScopedStyleSheet style(QmitkMxNTest::IconColorStyleSheet(QStringLiteral("#808080")));

    for (const auto* color : { "#808080", "#888888" })
    {
      CPPUNIT_ASSERT_THROW_MESSAGE(color, widget.SetSyncGroupColor(group, QColor(color)),
                                   QmitkMxNReservedGroupException);
      CPPUNIT_ASSERT_MESSAGE(std::string("The color stays after refusing ") + color,
                             QColor("#ff0000") == widget.GetSyncGroupColor(group));
    }
  }

  void GetSyncGroupInfos_DoesNotListGlobal()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    const auto infos = widget.GetSyncGroupInfos();
    CPPUNIT_ASSERT_EQUAL(std::size_t{ 1 }, infos.size());
    CPPUNIT_ASSERT_EQUAL(widget.GetDefaultSyncGroupName(), infos.front().id);
  }

  void GetSyncGroupColorAndName_GlobalIsReserved()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    CPPUNIT_ASSERT_EQUAL(std::string("Global"), widget.GetSyncGroupDisplayName(QmitkMxNGlobalGroupId));

    for (const auto* icon : { "#000000", "#c7c7c7", "#123456" })
    {
      const QmitkMxNTest::ScopedStyleSheet style(QmitkMxNTest::IconColorStyleSheet(QString::fromLatin1(icon)));
      CPPUNIT_ASSERT_MESSAGE(std::string("The reserved group takes the style's icon color ") + icon,
                             QColor(icon) == widget.GetSyncGroupColor(QmitkMxNGlobalGroupId));
    }
  }

  /** A Workbench style sheet as the BlueBerry plugin ships it. */
  static QString WorkbenchStyleSheet(const char* path)
  {
    QFile file(QString::fromUtf8(path));
    CPPUNIT_ASSERT_MESSAGE(std::string("Fixture: the style sheet is readable: ") + path,
                           file.open(QIODevice::ReadOnly | QIODevice::Text));
    return QString::fromUtf8(file.readAll());
  }

  void GetSyncGroupColor_GlobalFollowsTheStyleSheet()
  {
    // The reserved band and the dark furniture carry a copy of the Dark style's
    // icon color, since this module cannot read the plugin's sheet; a change of
    // the sheet must not leave them behind.
    const QmitkMxNTest::ScopedStyleSheet style(WorkbenchStyleSheet(MITK_DARKSTYLE_QSS_PATH));

    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto icon = widget.GetSyncGroupColor(QmitkMxNGlobalGroupId);
    const auto axisSlots = widget.BuildBarcodeSlots(FirstWindow(widget));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The Dark style's icon color is the one the strips give the reserved group",
                                 axisSlots[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time)].color.name().toStdString(),
                                 icon.name().toStdString());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("... and the arrange frames",
                                 widget.GetSyncGroupOverlayColor(QmitkMxNGlobalGroupId).name().toStdString(),
                                 icon.name().toStdString());
    CPPUNIT_ASSERT_THROW_MESSAGE("... and lies in the reserved band",
                                 widget.SetSyncGroupColor(widget.GetDefaultSyncGroupName(), icon),
                                 QmitkMxNReservedGroupException);
  }

  void GetSyncGroupColor_LightStyleTakesDarkGrayIcons()
  {
    // The band anchors the Light style on #424242: its icon color must stay there.
    const QmitkMxNTest::ScopedStyleSheet style(WorkbenchStyleSheet(MITK_LIGHTSTYLE_QSS_PATH));
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    const auto icon = widget.GetSyncGroupColor(QmitkMxNGlobalGroupId);
    CPPUNIT_ASSERT_EQUAL(std::string("#424242"), icon.name().toStdString());
    CPPUNIT_ASSERT_THROW_MESSAGE("It lies in the reserved band",
                                 widget.SetSyncGroupColor(widget.GetDefaultSyncGroupName(), icon),
                                 QmitkMxNReservedGroupException);
  }

  void GlobalTakesNoPaletteSlot()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    widget.GetSyncGroupColor(QmitkMxNGlobalGroupId);
    widget.AddSynchronizationGroup(widget.NextFreeSyncGroupIndex());

    const auto infos = widget.GetSyncGroupInfos();
    CPPUNIT_ASSERT_EQUAL(std::size_t{ 2 }, infos.size());
    CPPUNIT_ASSERT_EQUAL(std::string("#6fa8dc"), infos[0].color.name().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("#93c47d"), infos[1].color.name().toStdString());
  }

  void ResolveCellGroupIdentity_FreshWindowStaysMono()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    const auto identity = widget.ResolveCellGroupIdentity(FirstWindow(widget));
    CPPUNIT_ASSERT(QmitkMxNMultiWidget::CellGroupIdentityKind::Mono == identity.kind);
    CPPUNIT_ASSERT(widget.GetSyncGroupColor(widget.GetDefaultSyncGroupName()) == identity.hue);
  }

  // ---------- The axes and Time ----------

  void SyncAxes_AreInFamilyOrder()
  {
    using Axis = QmitkMxNSyncAxis;
    const std::vector<Axis> expected{ Axis::Orientation, Axis::Pan,       Axis::Zoom,
                                      Axis::Slice,       Axis::Time,      Axis::Crosshair,
                                      Axis::Selection,   Axis::Windowing, Axis::Lut };
    CPPUNIT_ASSERT_EQUAL(9, QmitkMxNSyncAxisCount);
    for (int slot = 0; slot < QmitkMxNSyncAxisCount; ++slot)
    {
      const auto axis = expected[static_cast<std::size_t>(slot)];
      CPPUNIT_ASSERT_MESSAGE("slot " + std::to_string(slot), axis == QmitkMxNAllSyncAxes[static_cast<std::size_t>(slot)]);
      CPPUNIT_ASSERT_EQUAL(slot, QmitkMxNSyncAxisToSlot(axis));
      CPPUNIT_ASSERT(axis == *QmitkMxNSyncAxisFromSlot(slot));
    }
    CPPUNIT_ASSERT(!QmitkMxNSyncAxisFromSlot(QmitkMxNSyncAxisCount).has_value());
  }

  void SyncAxisDimension_TimeAndSelectionHaveNone()
  {
    CPPUNIT_ASSERT(!QmitkMxNSyncAxisDimension(QmitkMxNSyncAxis::Time).has_value());
    CPPUNIT_ASSERT(!QmitkMxNSyncAxisDimension(QmitkMxNSyncAxis::Selection).has_value());
    for (const auto dimension : QmitkMxNAllSyncDimensions)
    {
      const auto axis = QmitkMxNSyncAxisOf(dimension);
      CPPUNIT_ASSERT(dimension == *QmitkMxNSyncAxisDimension(axis));
      CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNSyncDimensionToLinkKey(dimension)),
                           std::string(QmitkMxNSyncAxisToLinkKey(axis)));
    }
    CPPUNIT_ASSERT_EQUAL(std::string("time"), std::string(QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis::Time)));
    CPPUNIT_ASSERT_EQUAL(std::string("selection"),
                         std::string(QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis::Selection)));
  }

  void BuildBarcodeSlots_NineSlotsInFamilyOrder_TimeIsGlobal()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    const auto axisSlots = widget.BuildBarcodeSlots(FirstWindow(widget));
    CPPUNIT_ASSERT_EQUAL(QmitkMxNSyncAxisCount, static_cast<int>(axisSlots.size()));
    for (const auto axis : QmitkMxNAllSyncAxes)
    {
      CPPUNIT_ASSERT(axis == axisSlots[QmitkMxNSyncAxisToSlot(axis)].axis);
    }

    const auto& time = axisSlots[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time)];
    CPPUNIT_ASSERT_EQUAL(std::string("#c7c7c7"), time.color.name().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("Time"), time.label.toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("Time - group Global"), time.tooltip.toStdString());
    CPPUNIT_ASSERT(!time.hasOffset && time.offsetText.isEmpty());
    CPPUNIT_ASSERT(time.applicable);
  }

  void BuildBarcodeSlots_GlobalUsesTheOverlayColorInEveryStyle()
  {
    // The strip and the plates are dark in every style, so they keep the gray
    // while the style's own icon color is black.
    const QmitkMxNTest::ScopedStyleSheet style(QmitkMxNTest::IconColorStyleSheet(QStringLiteral("#000000")));
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();

    CPPUNIT_ASSERT_EQUAL(std::string("#000000"), widget.GetSyncGroupColor(QmitkMxNGlobalGroupId).name().toStdString());
    const auto window = FirstWindow(widget);
    for (const auto dimension : { QmitkMxNSyncDimension::Slice, QmitkMxNSyncDimension::Crosshair })
    {
      const auto link = widget.GetSyncLink(window, dimension);
      CPPUNIT_ASSERT_MESSAGE(std::string("Fixture: a new window rests on the global group on ")
                               + QmitkMxNSyncDimensionToLinkKey(dimension),
                             link.has_value() && QmitkMxNGlobalGroupId == link->group);
    }
    const auto axisSlots = widget.BuildBarcodeSlots(window);
    CPPUNIT_ASSERT_EQUAL(std::string("#c7c7c7"),
                         axisSlots[QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis::Time)].color.name().toStdString());
    for (const auto axis : { QmitkMxNSyncAxis::Slice, QmitkMxNSyncAxis::Crosshair })
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE(std::string("A '") + QmitkMxNSyncAxisToLinkKey(axis)
                                     + "' slot on the global group takes the same color as Time",
                                   std::string("#c7c7c7"),
                                   axisSlots[QmitkMxNSyncAxisToSlot(axis)].color.name().toStdString());
    }
  }

  void CellsSharingAxis_TimeIsGlobalOnly()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    widget.SetLayout(2, 2);

    QStringList every;
    for (const auto& descriptor : widget.ListWindowDescriptors())
    {
      every.append(descriptor.id);
    }
    CPPUNIT_ASSERT_EQUAL(4, static_cast<int>(every.size()));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Every window, in pre-order, shares Time through 'global'",
                                 every.join(QLatin1Char(',')).toStdString(),
                                 widget.CellsSharingAxis(QStringLiteral("global"), QmitkMxNSyncAxis::Time)
                                   .join(QLatin1Char(',')).toStdString());
    CPPUNIT_ASSERT_MESSAGE("A user group shares no Time",
                           widget.CellsSharingAxis(QString::fromStdString(widget.GetDefaultSyncGroupName()),
                                                   QmitkMxNSyncAxis::Time).isEmpty());
    CPPUNIT_ASSERT_MESSAGE("'global' takes no other axis yet",
                           widget.CellsSharingAxis(QStringLiteral("global"), QmitkMxNSyncAxis::Selection).isEmpty());
  }

  void CellsSharingAxis_EmptyWhileNoCellTree()
  {
    // A layout rebuild tears the cell tree down while the cells are still
    // registered. The hover handlers that ask who shares an axis cannot be
    // told apart from that state and rely on an empty answer.
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    widget.SetLayout(1, 2);
    std::vector<QString> ids;
    for (const auto& descriptor : widget.ListWindowDescriptors())
    {
      ids.push_back(descriptor.id);
    }
    widget.GetMultiWidgetLayoutManager()->ClearLayout();

    for (const auto& id : ids)
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the cell is still registered and follows Time through 'global'",
                                   std::string(QmitkMxNGlobalGroupId),
                                   widget.ResolveCellAxisGroup(id, QmitkMxNSyncAxis::Time));
    }
    QStringList time;
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("Time",
                                    time = widget.CellsSharingAxis(QStringLiteral("global"), QmitkMxNSyncAxis::Time));
    CPPUNIT_ASSERT(time.isEmpty());
    QStringList slice;
    CPPUNIT_ASSERT_NO_THROW_MESSAGE(
      "Slice", slice = widget.CellsSharingAxis(QString::fromStdString(widget.GetDefaultSyncGroupName()),
                                               QmitkMxNSyncAxis::Slice));
    CPPUNIT_ASSERT(slice.isEmpty());
  }

  void ResolveCellAxisGroup_TimeNeverTouchesSelection()
  {
    QmitkMxNMultiWidget widget;
    widget.SetDataStorage(m_DataStorage);
    widget.InitializeMultiWidget();
    widget.SetLayout(1, 2);
    const auto descriptors = widget.ListWindowDescriptors();
    widget.SetCellSelectionGroup(descriptors.front().id, "tumor");

    for (const auto& descriptor : descriptors)
    {
      const auto selectionBefore = widget.GetCellSelectionGroup(descriptor.id);
      CPPUNIT_ASSERT_EQUAL(std::string("global"),
                           widget.ResolveCellAxisGroup(descriptor.id, QmitkMxNSyncAxis::Time));
      CPPUNIT_ASSERT_EQUAL(selectionBefore, widget.GetCellSelectionGroup(descriptor.id));
    }
    CPPUNIT_ASSERT_EQUAL(std::string("tumor"),
                         widget.ResolveCellAxisGroup(descriptors.front().id, QmitkMxNSyncAxis::Selection));
    CPPUNIT_ASSERT_MESSAGE("An unknown window has no Time group",
                           widget.ResolveCellAxisGroup(QStringLiteral("mxn__nosuch"), QmitkMxNSyncAxis::Time).empty());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNSyncGroupApi)
