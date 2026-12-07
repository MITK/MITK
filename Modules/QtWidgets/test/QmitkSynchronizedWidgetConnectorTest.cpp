/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkCustomVariants.h>
#include <QmitkEnums.h>
#include <QmitkRenderWindowDataNodeTableModel.h>
#include <QmitkSynchronizedNodeSelectionWidget.h>
#include <QmitkSynchronizedWidgetConnector.h>

#include <mitkBaseRenderer.h>
#include <mitkException.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkVtkPropRenderer.h>

#include <vtkRenderWindow.h>
#include <vtkSmartPointer.h>

#include <QCheckBox>

#include <algorithm>
#include <memory>

/**
 * Test-only subclass that surfaces the protected `SeedFromMember` contract
 * for direct unit testing. Production code reaches `SeedFromMember` through
 * `QmitkMxNMultiWidget` (a friend of the base connector).
 */
class TestableSynchronizedWidgetConnector : public QmitkSynchronizedWidgetConnector
{
public:
  using QmitkSynchronizedWidgetConnector::SeedFromMember;
};

/**
 * Direct unit test for QmitkSynchronizedWidgetConnector. The connector hub
 * mediates selection / select-all / visibility synchronization across attached
 * QmitkSynchronizedNodeSelectionWidgets. It has no direct test today; this
 * suite covers:
 *   - Connect/Disconnect lifecycle and the auto-reset of m_SelectAll when the
 *     internal counter drops to zero (observable via GetSelectionMode())
 *   - SynchronizeWidget propagates select-all and explicit-selection state
 *   - ChangeSelection notifies attached widgets
 *
 * Counter behavior is verified indirectly through the documented "rearm
 * select-all when last widget detaches" rule (DeregisterWidget) -- a more
 * faithful black-box probe than reaching into the private counter.
 */
class QmitkSynchronizedWidgetConnectorTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkSynchronizedWidgetConnectorTestSuite);
  MITK_TEST(InitialState_IsSelectAllTrueAndEmptySelection);
  MITK_TEST(ConnectDisconnect_RearmsSelectAllOnLastDetach);
  MITK_TEST(ConnectDisconnect_KeepsModeWhileWidgetsRemain);
  MITK_TEST(SynchronizeWidget_PropagatesSelectAllOn);
  MITK_TEST(SynchronizeWidget_PropagatesExplicitSelection);
  MITK_TEST(ChangeSelection_StoresSelection);
  MITK_TEST(ChangeSelection_EmitsOnlyWhenChanged);
  MITK_TEST(ChangeSelectionMode_EmitsOnlyWhenChanged);

  // group seeding contract
  MITK_TEST(SeedFromMember_NullRenderer_Throws);
  MITK_TEST(SeedFromMember_ReplacesInternalSelection);
  MITK_TEST(SeedFromMember_DoesNotTouchSelectAll);

  // bookkeeping of the hidden nodes a joining widget gets
  MITK_TEST(HiddenNodeRemovedAndReselected_JoinerShowsIt);
  MITK_TEST(DisconnectedWidget_NoLongerWritesTheGroupsHiddenSet);
  MITK_TEST(NodeDeletedWithMembers_JoinerGetsNoReplay);
  MITK_TEST(HiddenWhileSelectionLags_NodeDeleted_JoinerGetsNoReplay);
  MITK_TEST(LastWidgetLeaves_HiddenSetIsCleared);

  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::DataNode::Pointer m_Node1;
  mitk::DataNode::Pointer m_Node2;
  mitk::DataNode::Pointer m_Node3;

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
    //       'QmitkMxNSyncGroupApiTest.cpp' -- keep both in sync
    //       and remove together.
    m_Node1 = mitk::DataNode::New();
    m_Node1->SetName("node1");
    m_Node1->SetIntProperty("layer", 0);
    m_DataStorage->Add(m_Node1);

    m_Node2 = mitk::DataNode::New();
    m_Node2->SetName("node2");
    m_Node2->SetIntProperty("layer", 1);
    m_DataStorage->Add(m_Node2);

    m_Node3 = mitk::DataNode::New();
    m_Node3->SetName("node3");
    m_Node3->SetIntProperty("layer", 2);
    m_DataStorage->Add(m_Node3);
  }

  void tearDown() override
  {
    m_Node1 = nullptr;
    m_Node2 = nullptr;
    m_Node3 = nullptr;
    m_DataStorage = nullptr;
  }

  static bool ListContains(const QmitkSynchronizedWidgetConnector::NodeList& list,
                           const mitk::DataNode* node)
  {
    return std::any_of(list.begin(), list.end(),
                       [node](const mitk::DataNode::Pointer& entry) { return entry.GetPointer() == node; });
  }

  // ---------- Initial state ----------

  void InitialState_IsSelectAllTrueAndEmptySelection()
  {
    QmitkSynchronizedWidgetConnector connector;
    CPPUNIT_ASSERT_EQUAL(true, connector.GetSelectionMode());
    CPPUNIT_ASSERT(connector.GetNodeSelection().isEmpty());
  }

  // ---------- Connect / Disconnect lifecycle ----------

  void ConnectDisconnect_RearmsSelectAllOnLastDetach()
  {
    QmitkSynchronizedWidgetConnector connector;
    QmitkSynchronizedNodeSelectionWidget w(nullptr);
    w.SetDataStorage(m_DataStorage);

    connector.ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL(false, connector.GetSelectionMode());

    connector.ConnectWidget(&w);
    connector.DisconnectWidget(&w);

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "When the last widget disconnects, the connector must rearm select-all "
      "so subsequent attachments do not silently miss new storage nodes",
      true, connector.GetSelectionMode());
  }

  void ConnectDisconnect_KeepsModeWhileWidgetsRemain()
  {
    QmitkSynchronizedWidgetConnector connector;
    QmitkSynchronizedNodeSelectionWidget w1(nullptr);
    QmitkSynchronizedNodeSelectionWidget w2(nullptr);
    w1.SetDataStorage(m_DataStorage);
    w2.SetDataStorage(m_DataStorage);

    connector.ChangeSelectionMode(false);
    connector.ConnectWidget(&w1);
    connector.ConnectWidget(&w2);

    connector.DisconnectWidget(&w1);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "While widgets remain attached, the connector must keep its mode",
      false, connector.GetSelectionMode());

    connector.DisconnectWidget(&w2);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "Once the last widget detaches, mode must rearm to select-all",
      true, connector.GetSelectionMode());
  }

  // ---------- SynchronizeWidget ----------

  void SynchronizeWidget_PropagatesSelectAllOn()
  {
    QmitkSynchronizedWidgetConnector connector;
    QmitkSynchronizedNodeSelectionWidget w(nullptr);
    w.SetDataStorage(m_DataStorage);

    // Default state: m_SelectAll == true.
    connector.ConnectWidget(&w);
    connector.SynchronizeWidget(&w);

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "Widget should reflect the connector's select-all mode",
      true, w.GetSelectAll());
  }

  void SynchronizeWidget_PropagatesExplicitSelection()
  {
    QmitkSynchronizedWidgetConnector connector;
    QmitkSynchronizedNodeSelectionWidget w(nullptr);
    w.SetDataStorage(m_DataStorage);

    QmitkSynchronizedWidgetConnector::NodeList selection;
    selection.append(m_Node2);
    connector.ChangeSelectionMode(false);
    connector.ChangeSelection(selection);

    connector.ConnectWidget(&w);
    connector.SynchronizeWidget(&w);

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "Widget should not be in select-all mode after sync",
      false, w.GetSelectAll());

    auto current = w.GetSelectedNodes();
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "Selection should contain exactly the connector's stored nodes",
      1, static_cast<int>(current.size()));
    CPPUNIT_ASSERT_MESSAGE("Stored node should be present",
                           ListContains(current, m_Node2));
  }

  // ---------- ChangeSelection / ChangeSelectionMode signal contracts ----------

  void ChangeSelection_StoresSelection()
  {
    QmitkSynchronizedWidgetConnector connector;
    QmitkSynchronizedWidgetConnector::NodeList selection;
    selection.append(m_Node1);
    selection.append(m_Node3);

    connector.ChangeSelection(selection);

    auto stored = connector.GetNodeSelection();
    CPPUNIT_ASSERT_EQUAL(2, static_cast<int>(stored.size()));
    CPPUNIT_ASSERT(ListContains(stored, m_Node1));
    CPPUNIT_ASSERT(ListContains(stored, m_Node3));
  }

  void ChangeSelection_EmitsOnlyWhenChanged()
  {
    QmitkSynchronizedWidgetConnector connector;
    int emissions = 0;
    QObject::connect(&connector, &QmitkSynchronizedWidgetConnector::NodeSelectionChanged,
                     [&emissions](QmitkSynchronizedWidgetConnector::NodeList) { ++emissions; });

    QmitkSynchronizedWidgetConnector::NodeList sel1;
    sel1.append(m_Node1);

    connector.ChangeSelection(sel1);
    CPPUNIT_ASSERT_EQUAL(1, emissions);

    // Same logical selection (order-independent equality): no re-emission.
    QmitkSynchronizedWidgetConnector::NodeList sel1Reordered;
    sel1Reordered.append(m_Node1);
    connector.ChangeSelection(sel1Reordered);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Equal selection should not re-emit",
                                 1, emissions);

    // Different selection: re-emission.
    QmitkSynchronizedWidgetConnector::NodeList sel2;
    sel2.append(m_Node2);
    connector.ChangeSelection(sel2);
    CPPUNIT_ASSERT_EQUAL(2, emissions);
  }

  // ---------- SeedFromMember (group seeding contract) ----------

  void SeedFromMember_NullRenderer_Throws()
  {
    TestableSynchronizedWidgetConnector connector;
    QmitkSynchronizedWidgetConnector::NodeList sel;
    sel.append(m_Node1);
    CPPUNIT_ASSERT_THROW(connector.SeedFromMember(sel, nullptr), mitk::Exception);
  }

  void SeedFromMember_ReplacesInternalSelection()
  {
    TestableSynchronizedWidgetConnector connector;

    // Pre-load with a different selection.
    QmitkSynchronizedWidgetConnector::NodeList preExisting;
    preExisting.append(m_Node1);
    connector.ChangeSelection(preExisting);
    CPPUNIT_ASSERT(ListContains(connector.GetNodeSelection(), m_Node1));

    // Build a real renderer so SeedFromMember can call IsVisible(...) on
    // its node entries. The renderer's GL state is irrelevant for this
    // assertion; only the BaseRenderer pointer must be non-null and have
    // a registered association with the vtkRenderWindow. VtkPropRenderer's
    // constructor performs that registration via BaseRenderer::AddInstance.
    auto vtkWindow = vtkSmartPointer<vtkRenderWindow>::New();
    mitk::VtkPropRenderer::Pointer renderer =
      mitk::VtkPropRenderer::New("seed-test-renderer", vtkWindow);
    CPPUNIT_ASSERT_MESSAGE("Test setup: renderer must instantiate",
                           renderer.IsNotNull());

    QmitkSynchronizedWidgetConnector::NodeList seed;
    seed.append(m_Node2);
    seed.append(m_Node3);
    connector.SeedFromMember(seed, renderer.GetPointer());

    const auto stored = connector.GetNodeSelection();
    CPPUNIT_ASSERT_EQUAL(2, static_cast<int>(stored.size()));
    CPPUNIT_ASSERT_MESSAGE("Seeded selection must contain m_Node2",
                           ListContains(stored, m_Node2));
    CPPUNIT_ASSERT_MESSAGE("Seeded selection must contain m_Node3",
                           ListContains(stored, m_Node3));
    CPPUNIT_ASSERT_MESSAGE("Pre-existing selection must be replaced",
                           !ListContains(stored, m_Node1));

    // Drop the renderer; ~BaseRenderer removes the registration before the
    // vtk window dies.
    renderer = nullptr;
  }

  void SeedFromMember_DoesNotTouchSelectAll()
  {
    TestableSynchronizedWidgetConnector connector;
    connector.ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL(false, connector.GetSelectionMode());

    auto vtkWindow = vtkSmartPointer<vtkRenderWindow>::New();
    mitk::VtkPropRenderer::Pointer renderer =
      mitk::VtkPropRenderer::New("seed-test-renderer", vtkWindow);
    CPPUNIT_ASSERT(renderer.IsNotNull());

    QmitkSynchronizedWidgetConnector::NodeList seed;
    seed.append(m_Node1);
    connector.SeedFromMember(seed, renderer.GetPointer());

    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "select_all is group-scoped and must not be derived from any single cell",
      false, connector.GetSelectionMode());

    renderer = nullptr;
  }

  void ChangeSelectionMode_EmitsOnlyWhenChanged()
  {
    QmitkSynchronizedWidgetConnector connector;
    int emissions = 0;
    bool lastValue = true;
    QObject::connect(&connector, &QmitkSynchronizedWidgetConnector::SelectionModeChanged,
                     [&](bool selectAll) { ++emissions; lastValue = selectAll; });

    // Already true; should be a no-op.
    connector.ChangeSelectionMode(true);
    CPPUNIT_ASSERT_EQUAL(0, emissions);

    connector.ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL(1, emissions);
    CPPUNIT_ASSERT_EQUAL(false, lastValue);

    connector.ChangeSelectionMode(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Unchanged mode should not re-emit",
                                 1, emissions);
  }

  // ---------- Hidden nodes replayed onto a joining widget ----------

  /** A selection widget bound to a renderer of its own, as in a render window. Members are
   *  destroyed in reverse order: the widget before the renderer it removes its properties from. */
  struct Member
  {
    vtkSmartPointer<vtkRenderWindow> window;
    mitk::VtkPropRenderer::Pointer renderer;
    std::unique_ptr<QmitkSynchronizedNodeSelectionWidget> widget;
  };

  std::unique_ptr<Member> MakeMember(const std::string& name) const
  {
    auto member = std::make_unique<Member>();
    member->window = vtkSmartPointer<vtkRenderWindow>::New();
    member->renderer = mitk::VtkPropRenderer::New(name.c_str(), member->window);
    member->widget = std::make_unique<QmitkSynchronizedNodeSelectionWidget>(nullptr);
    member->widget->SetDataStorage(m_DataStorage);
    member->widget->SetBaseRenderer(member->renderer);
    return member;
  }

  static void Join(QmitkSynchronizedWidgetConnector& connector, const Member& member)
  {
    connector.ConnectWidget(member.widget.get());
    connector.SynchronizeWidget(member.widget.get());
  }

  /** Clicks the node list's cell of 'node' in 'column' (1: the eye, 3: the remove "x"). */
  static void ClickNodeCell(const Member& member, const mitk::DataNode* node, int column)
  {
    auto* model = member.widget->GetStorageModel();
    for (int row = 0; row < model->rowCount(); ++row)
    {
      const auto index = model->index(row, column);
      if (index.data(QmitkDataNodeRole).value<mitk::DataNode::Pointer>().GetPointer() == node)
      {
        CPPUNIT_ASSERT(QMetaObject::invokeMethod(member.widget.get(), "OnTableClicked", Qt::DirectConnection,
                                                 Q_ARG(QModelIndex, index)));
        return;
      }
    }
    CPPUNIT_FAIL("Test setup: the node is not listed in the widget");
  }

  void HiddenNodeRemovedAndReselected_JoinerShowsIt()
  {
    QmitkSynchronizedWidgetConnector connector;
    const auto w0 = this->MakeMember("connector-test-w0");
    Join(connector, *w0);

    ClickNodeCell(*w0, m_Node2, 1);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the eye hides node2", !m_Node2->IsVisible(w0->renderer));
    ClickNodeCell(*w0, m_Node2, 3);
    CPPUNIT_ASSERT_MESSAGE("Precondition: \"x\" removes node2 from the selection",
                           !ListContains(connector.GetNodeSelection(), m_Node2));
    auto* selectAll = w0->widget->findChild<QCheckBox*>(QStringLiteral("selectionModeCheckBox"));
    CPPUNIT_ASSERT(nullptr != selectAll);
    selectAll->click();
    CPPUNIT_ASSERT_MESSAGE("Precondition: \"Select all data\" selects node2 again",
                           ListContains(connector.GetNodeSelection(), m_Node2));
    CPPUNIT_ASSERT_MESSAGE("Precondition: and shows it", m_Node2->IsVisible(w0->renderer));

    const auto w1 = this->MakeMember("connector-test-w1");
    Join(connector, *w1);

    CPPUNIT_ASSERT_MESSAGE("A joining widget shows node2, as the group does", m_Node2->IsVisible(w1->renderer));
  }

  void DisconnectedWidget_NoLongerWritesTheGroupsHiddenSet()
  {
    QmitkSynchronizedWidgetConnector groupA;
    QmitkSynchronizedWidgetConnector groupB;
    const auto w0 = this->MakeMember("connector-test-w0");
    Join(groupA, *w0);
    groupA.DisconnectWidget(w0->widget.get());
    Join(groupB, *w0);

    ClickNodeCell(*w0, m_Node2, 1);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the eye hides node2", !m_Node2->IsVisible(w0->renderer));

    const auto w1 = this->MakeMember("connector-test-w1");
    Join(groupA, *w1);

    CPPUNIT_ASSERT_MESSAGE("A group the widget left does not take its hidden nodes",
                           m_Node2->IsVisible(w1->renderer));
  }

  void NodeDeletedWithMembers_JoinerGetsNoReplay()
  {
    QmitkSynchronizedWidgetConnector connector;
    const auto w0 = this->MakeMember("connector-test-w0");
    Join(connector, *w0);

    ClickNodeCell(*w0, m_Node3, 1);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the eye hides node3", !m_Node3->IsVisible(w0->renderer));
    // The test keeps m_Node3 alive, so a replay of the removed node shows as a property instead
    // of a write through a freed pointer.
    m_DataStorage->Remove(m_Node3);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the removed node left the selection",
                           !ListContains(connector.GetNodeSelection(), m_Node3));

    const auto w1 = this->MakeMember("connector-test-w1");
    Join(connector, *w1);

    const auto* rendererProperties = m_Node3->GetPropertyList(w1->renderer);
    const auto* visible = nullptr != rendererProperties ? rendererProperties->GetProperty("visible") : nullptr;
    CPPUNIT_ASSERT_MESSAGE("A removed node is not written for a joining widget", nullptr == visible);
  }

  void HiddenWhileSelectionLags_NodeDeleted_JoinerGetsNoReplay()
  {
    // A group that stored its selection before node3 was loaded. A select-all widget that holds
    // every node already reports nothing when it joins, so the stored selection lags behind.
    QmitkSynchronizedWidgetConnector connector;
    QmitkSynchronizedWidgetConnector::NodeList before;
    before.append(m_Node1);
    before.append(m_Node2);
    connector.ChangeSelection(before);
    const auto w0 = this->MakeMember("connector-test-w0");
    w0->widget->SelectAll();
    Join(connector, *w0);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the stored selection lags behind the widget's",
                           !ListContains(connector.GetNodeSelection(), m_Node3));

    ClickNodeCell(*w0, m_Node3, 1);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the eye hides node3", !m_Node3->IsVisible(w0->renderer));
    // The test keeps m_Node3 alive, so a replay of the removed node shows as a property instead
    // of a write through a freed pointer.
    m_DataStorage->Remove(m_Node3);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the removed node left the widget's selection",
                           !ListContains(w0->widget->GetSelectedNodes(), m_Node3));

    const auto w1 = this->MakeMember("connector-test-w1");
    Join(connector, *w1);

    const auto* rendererProperties = m_Node3->GetPropertyList(w1->renderer);
    const auto* visible = nullptr != rendererProperties ? rendererProperties->GetProperty("visible") : nullptr;
    CPPUNIT_ASSERT_MESSAGE("A removed node is not written for a joining widget", nullptr == visible);
  }

  void LastWidgetLeaves_HiddenSetIsCleared()
  {
    QmitkSynchronizedWidgetConnector connector;
    const auto w0 = this->MakeMember("connector-test-w0");
    Join(connector, *w0);

    ClickNodeCell(*w0, m_Node2, 1);
    CPPUNIT_ASSERT_MESSAGE("Precondition: the eye hides node2", !m_Node2->IsVisible(w0->renderer));
    connector.DisconnectWidget(w0->widget.get());

    const auto w1 = this->MakeMember("connector-test-w1");
    Join(connector, *w1);

    CPPUNIT_ASSERT_MESSAGE("A group every widget left starts with all data shown, as select-all is re-armed",
                           m_Node2->IsVisible(w1->renderer));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkSynchronizedWidgetConnector)
