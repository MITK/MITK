/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkAbstractDataStorageInspector.h>
#include <QmitkDataStorageSelectionHistoryInspector.h>
#include <QmitkEnums.h>
#include <QmitkNodeSelectionDialog.h>

#include <mitkCoreServices.h>
#include <mitkIOUtil.h>
#include <mitkIPreferencesService.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QAbstractItemView>

#include <algorithm>
#include <filesystem>
#include <memory>

namespace
{
  using NodeList = QmitkNodeSelectionDialog::NodeList;

  std::string Describe(const NodeList& nodes)
  {
    std::vector<std::string> names;

    for (const auto& node : nodes)
      names.push_back(node->GetName());

    std::sort(names.begin(), names.end());

    std::string result = "{";

    for (const auto& name : names)
      result += (result.size() > 1 ? ", " : "") + name;

    return result + "}";
  }

  QModelIndex FindIndex(const QAbstractItemView* view, const mitk::DataNode::Pointer& node)
  {
    const auto* model = view->model();

    if (nullptr == model || 0 == model->rowCount())
      return QModelIndex();

    const auto matches = model->match(model->index(0, 0), QmitkDataNodeRole,
      QVariant::fromValue<mitk::DataNode::Pointer>(node), 1, Qt::MatchRecursive);

    return matches.empty() ? QModelIndex() : matches.front();
  }

  /** What a click on the row of the node does in a view with multi selection. */
  void Toggle(QAbstractItemView* view, const mitk::DataNode::Pointer& node)
  {
    view->selectionModel()->select(FindIndex(view, node), QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
  }
}

class QmitkNodeSelectionDialogTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkNodeSelectionDialogTestSuite);
  MITK_TEST(MultiSelection_SelectNodeOfHistory_KeepsOtherNodes);
  MITK_TEST(MultiSelection_DeselectNodeOfHistory_KeepsOtherNodes);
  MITK_TEST(MultiSelection_ClicksInHistoryPanel_KeepNodesItDoesNotList);
  MITK_TEST(SingleSelection_ClickInHistoryPanel_ReplacesSelection);
  MITK_TEST(MultiSelection_Clicks_SelectionKeepsOrderOfClicks);
  CPPUNIT_TEST_SUITE_END();

  mitk::StandaloneDataStorage::Pointer m_DataStorage;
  mitk::DataNode::Pointer m_Recent;
  mitk::DataNode::Pointer m_Other1;
  mitk::DataNode::Pointer m_Other2;

  mitk::DataNode::Pointer AddNode(const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetName(name);
    m_DataStorage->Add(node);
    return node;
  }

  /** A dialog set up like the one of QmitkMultiNodeSelectionWidget. */
  std::unique_ptr<QmitkNodeSelectionDialog> MakeDialog(const NodeList& selection) const
  {
    auto dialog = std::make_unique<QmitkNodeSelectionDialog>();
    dialog->SetDataStorage(m_DataStorage);
    dialog->SetCurrentSelection(selection);
    dialog->SetSelectOnlyVisibleNodes(true);
    dialog->SetSelectionMode(QAbstractItemView::MultiSelection);
    return dialog;
  }

  /** The panels that list every node, i.e. the ones a user picks arbitrary nodes in. */
  std::vector<QmitkAbstractDataStorageInspector*> FindCompletePanels(const QmitkNodeSelectionDialog& dialog) const
  {
    std::vector<QmitkAbstractDataStorageInspector*> result;

    for (auto* inspector : dialog.findChildren<QmitkAbstractDataStorageInspector*>())
    {
      const auto* view = inspector->GetView();

      if (FindIndex(view, m_Recent).isValid() && FindIndex(view, m_Other1).isValid() && FindIndex(view, m_Other2).isValid())
        result.push_back(inspector);
    }

    return result;
  }

  /** Runs the clicks in every complete panel of a dialog of its own, as the outcome must not depend on the panel. */
  void CheckInEveryCompletePanel(const NodeList& selection, const std::vector<mitk::DataNode::Pointer>& clickedNodes,
    const std::string& expectedSelection) const
  {
    const auto panelCount = this->FindCompletePanels(*this->MakeDialog({})).size();
    CPPUNIT_ASSERT_MESSAGE("No panel lists all nodes.", panelCount > 0);

    for (std::size_t i = 0; i < panelCount; ++i)
    {
      const auto dialog = this->MakeDialog(selection);
      auto* panel = this->FindCompletePanels(*dialog).at(i);

      for (const auto& node : clickedNodes)
        Toggle(panel->GetView(), node);

      CPPUNIT_ASSERT_EQUAL_MESSAGE(std::string("Clicked in ") + panel->metaObject()->className(),
        expectedSelection, Describe(dialog->GetSelectedNodes()));
    }
  }

public:
  void setUp() override
  {
    EnsureQApplication();

    // The dialog reads the panels to show from the preferences.
    auto preferencesFile = mitk::IOUtil::CreateTemporaryFile("prefs_XXXXXX.xml");
    std::filesystem::remove(preferencesFile); // The storage takes the name of a file that does not exist yet.
    mitk::CoreServices::GetPreferencesService()->InitializeStorage(preferencesFile);

    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_Recent = this->AddNode("recent");
    m_Other1 = this->AddNode("other1");
    m_Other2 = this->AddNode("other2");

    // The history panel lists this node only, so it shows a part of every selection made in another panel.
    QmitkDataStorageSelectionHistoryInspector::ResetHistory();
    QmitkDataStorageSelectionHistoryInspector::AddNodeToHistory(m_Recent);
  }

  void tearDown() override
  {
    QmitkDataStorageSelectionHistoryInspector::ResetHistory();
    m_DataStorage = nullptr;
    mitk::CoreServices::GetPreferencesService()->UninitializeStorage();
  }

  void MultiSelection_SelectNodeOfHistory_KeepsOtherNodes()
  {
    this->CheckInEveryCompletePanel({}, { m_Other1, m_Recent }, "{other1, recent}");
  }

  void MultiSelection_DeselectNodeOfHistory_KeepsOtherNodes()
  {
    this->CheckInEveryCompletePanel({ m_Recent, m_Other1, m_Other2 }, { m_Recent }, "{other1, other2}");
  }

  /** A panel that lists a part of the nodes only decides about that part. */
  void MultiSelection_ClicksInHistoryPanel_KeepNodesItDoesNotList()
  {
    const auto dialog = this->MakeDialog({ m_Other1 });
    auto* history = dialog->findChild<QmitkDataStorageSelectionHistoryInspector*>();
    CPPUNIT_ASSERT_MESSAGE("The dialog has no history panel.", nullptr != history);

    Toggle(history->GetView(), m_Recent);
    CPPUNIT_ASSERT_EQUAL(std::string("{other1, recent}"), Describe(dialog->GetSelectedNodes()));

    Toggle(history->GetView(), m_Recent);
    CPPUNIT_ASSERT_EQUAL(std::string("{other1}"), Describe(dialog->GetSelectedNodes()));
  }

  void SingleSelection_ClickInHistoryPanel_ReplacesSelection()
  {
    QmitkNodeSelectionDialog dialog;
    dialog.SetDataStorage(m_DataStorage);
    dialog.SetCurrentSelection({ m_Other1 });
    dialog.SetSelectOnlyVisibleNodes(true);
    dialog.SetSelectionMode(QAbstractItemView::SingleSelection);

    auto* history = dialog.findChild<QmitkDataStorageSelectionHistoryInspector*>();
    CPPUNIT_ASSERT_MESSAGE("The dialog has no history panel.", nullptr != history);

    history->GetView()->selectionModel()->select(FindIndex(history->GetView(), m_Recent),
      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);

    CPPUNIT_ASSERT_EQUAL(std::string("{recent}"), Describe(dialog.GetSelectedNodes()));
  }

  void MultiSelection_Clicks_SelectionKeepsOrderOfClicks()
  {
    const auto dialog = this->MakeDialog({});
    auto* panel = this->FindCompletePanels(*dialog).front();

    for (const auto& node : { m_Other2, m_Recent, m_Other1 })
      Toggle(panel->GetView(), node);

    const NodeList expected = { m_Other2, m_Recent, m_Other1 };
    CPPUNIT_ASSERT(expected == dialog->GetSelectedNodes());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkNodeSelectionDialog)
