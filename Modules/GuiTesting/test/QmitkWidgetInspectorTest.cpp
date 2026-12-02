/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkWidgetInspector.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolBox>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>

/**
 * A client knows the application only through these listings, so they have
 * to name what a user sees: the kind of a control, its label, its value and
 * its state, under an id that still means the same widget later.
 */
class QmitkWidgetInspectorTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkWidgetInspectorTestSuite);

  MITK_TEST(DescribeTree_NamesKindLabelValueAndState);
  MITK_TEST(DescribeTree_KeepsALiteralAmpersand);
  MITK_TEST(DescribeTree_NamesToolTipsOfMenuEntriesHeadersAndAreas);
  MITK_TEST(DescribeTree_LeavesOutHiddenWidgets);
  MITK_TEST(DescribeTree_ListsTheItemsOfATree);
  MITK_TEST(Find_KeepsTheIdOfAWidget);
  MITK_TEST(Find_DoesNotFindHiddenWidgets);
  MITK_TEST(GetId_ForAWidgetAfterADestroyedOne_IsNew);
  MITK_TEST(Snapshot_ShowsAChangedValue);
  MITK_TEST(Snapshot_ShowsAChangeOfAnItemFarDownAList);
  MITK_TEST(GetDialogs_HoldsTheOpenWindows);
  MITK_TEST(GetDialogs_HoldsPopupsAndToolTipWindows);

  CPPUNIT_TEST_SUITE_END();

  std::unique_ptr<QDialog> m_Dialog;
  QLineEdit* m_Name = nullptr;
  QSpinBox* m_Count = nullptr;
  QPushButton* m_Apply = nullptr;
  QTreeWidget* m_Tree = nullptr;

  static void AssertContains(const QString& text, const QString& part)
  {
    CPPUNIT_ASSERT_MESSAGE(("\"" + part + "\" is missing in:\n" + text).toStdString(), text.contains(part));
  }

public:
  void setUp() override
  {
    EnsureQApplication();

    m_Dialog = std::make_unique<QDialog>();
    m_Dialog->setWindowTitle("Settings");

    auto* layout = new QVBoxLayout(m_Dialog.get());
    layout->addWidget(new QLabel("Name of the result"));

    m_Name = new QLineEdit("first");
    layout->addWidget(m_Name);

    m_Count = new QSpinBox;
    m_Count->setRange(0, 10);
    m_Count->setValue(3);
    m_Count->setAccessibleName("Count");
    layout->addWidget(m_Count);

    auto* group = new QGroupBox("Options");
    auto* groupLayout = new QVBoxLayout(group);

    auto* smooth = new QCheckBox("Smooth");
    smooth->setChecked(true);
    groupLayout->addWidget(smooth);

    auto* someSteps = new QCheckBox("Some steps");
    someSteps->setCheckState(Qt::PartiallyChecked);
    groupLayout->addWidget(someSteps);

    auto* method = new QComboBox;
    method->addItems({ "Fast", "Exact" });
    method->setCurrentIndex(1);
    method->setToolTip("How the result is computed");
    groupLayout->addWidget(method);

    layout->addWidget(group);

    auto* form = new QFormLayout;
    form->addRow("Keep the selection", new QCheckBox);
    layout->addLayout(form);

    auto* grid = new QGridLayout;
    grid->addWidget(new QLabel("Magnification:"), 0, 0);
    auto* magnification = new QSpinBox;
    magnification->setRange(1, 10);
    grid->addWidget(magnification, 0, 1);
    grid->addWidget(new QLabel("Pixels:"), 1, 0);
    grid->addWidget(new QLabel("512"), 1, 1);
    layout->addLayout(grid);

    auto* toolBox = new QToolBox;
    toolBox->addItem(new QLabel("Content of the first page"), "First page");
    toolBox->addItem(new QLabel("Content of the second page"), "Second page");
    layout->addWidget(toolBox);

    layout->addWidget(new QLabel("<img src=':/no-such-image.png'/>"));

    m_Tree = new QTreeWidget;
    m_Tree->setHeaderHidden(true);

    auto* organs = new QTreeWidgetItem(m_Tree, { "Organs" });
    auto* liver = new QTreeWidgetItem(organs, { "Liver" });
    liver->setCheckState(0, Qt::Checked);
    new QTreeWidgetItem(organs, { "Spleen" });
    new QTreeWidgetItem(m_Tree, { "Vessels" });
    organs->setExpanded(true);
    m_Tree->setCurrentItem(liver);
    layout->addWidget(m_Tree);

    m_Apply = new QPushButton("Apply");
    m_Apply->setEnabled(false);
    layout->addWidget(m_Apply);

    m_Dialog->show();
    QCoreApplication::processEvents();
  }

  void tearDown() override
  {
    m_Dialog.reset();
  }

  void DescribeTree_NamesKindLabelValueAndState()
  {
    QmitkWidgetInspector inspector;
    const auto text = inspector.DescribeTree(m_Dialog.get());

    AssertContains(text, "dialog \"Settings\"");
    AssertContains(text, "label \"Name of the result\"");
    AssertContains(text, "text field value=\"first\"");
    AssertContains(text, "number field \"Count\" value=3 range=0..10");
    AssertContains(text, "group \"Options\"");
    AssertContains(text, "checkbox \"Smooth\" (checked)");
    AssertContains(text, "checkbox \"Some steps\" (partially checked)");
    AssertContains(text, "checkbox \"Keep the selection\" (unchecked)");
    AssertContains(text, "number field \"Magnification:\" value=1 range=1..10");
    AssertContains(text, "label \"512\"");
    AssertContains(text, "button \"First page\" (open)");
    AssertContains(text, "button \"Second page\" (closed)");
    AssertContains(text, "label \"Content of the first page\"");
    CPPUNIT_ASSERT_MESSAGE("The page that is not open does not show", !text.contains("Content of the second page"));
    CPPUNIT_ASSERT_MESSAGE("A label that only shows an image has no text to list", !text.contains("label \"\"") && !text.contains(QChar::ObjectReplacementCharacter));
    AssertContains(text, "dropdown \"How the result is computed\" value=\"Exact\" options: Fast, Exact");
    AssertContains(text, "button \"Apply\" (disabled)");
    AssertContains(text, QString("[%1] button").arg(inspector.GetId(m_Apply)));
  }

  void DescribeTree_KeepsALiteralAmpersand()
  {
    CPPUNIT_ASSERT(QmitkWidgetInspector::StripMnemonic("&Open") == "Open");
    CPPUNIT_ASSERT(QmitkWidgetInspector::StripMnemonic("Feedback && &Contribution") == "Feedback & Contribution");

    auto* layout = m_Dialog->layout();
    layout->addWidget(new QPushButton("Feedback && Contribution"));
    layout->addWidget(new QLabel("Tom & Jerry"));
    auto* buddyLabel = new QLabel("&Width && height:");
    buddyLabel->setBuddy(m_Count);
    layout->addWidget(buddyLabel);
    QCoreApplication::processEvents();

    QmitkWidgetInspector inspector;
    const auto text = inspector.DescribeTree(m_Dialog.get());

    AssertContains(text, "button \"Feedback & Contribution\"");
    AssertContains(text, "label \"Tom & Jerry\"");
    AssertContains(text, "label \"Width & height:\"");
  }

  void DescribeTree_NamesToolTipsOfMenuEntriesHeadersAndAreas()
  {
    QMenu menu;
    menu.addAction("Open...")->setToolTip("Open a file");
    menu.addAction("&Save...");

    QmitkWidgetInspector inspector;
    const auto menuText = inspector.DescribeTree(&menu);

    AssertContains(menuText, "- Open... tooltip: \"Open a file\"");
    CPPUNIT_ASSERT_MESSAGE("An action without a tool tip of its own answers with its text: " + menuText.toStdString(), !menuText.contains("tooltip: \"Save\""));

    auto* table = new QTableWidget(1, 2);
    auto* nameHeader = new QTableWidgetItem("Name");
    nameHeader->setToolTip("What the structure is called");
    table->setHorizontalHeaderItem(0, nameHeader);
    table->setHorizontalHeaderItem(1, new QTableWidgetItem("Volume"));
    auto* rowHeader = new QTableWidgetItem("Liver");
    rowHeader->setToolTip("An organ");
    table->setVerticalHeaderItem(0, rowHeader);
    table->setItem(0, 0, new QTableWidgetItem("Liver"));
    table->setItem(0, 1, new QTableWidgetItem("1.5 l"));
    m_Dialog->layout()->addWidget(table);

    auto* area = new QWidget;
    area->setToolTip("Projections light nothing.");
    (new QVBoxLayout(area))->addWidget(new QCheckBox("Shading"));
    area->setEnabled(false);
    m_Dialog->layout()->addWidget(area);
    QCoreApplication::processEvents();

    const auto text = inspector.DescribeTree(m_Dialog.get());

    AssertContains(text, "columns: Name (tooltip: \"What the structure is called\") | Volume");
    AssertContains(text, "- Liver | 1.5 l row header: \"Liver\" row header tooltip: \"An organ\"");
    AssertContains(text, "area (disabled) tooltip: \"Projections light nothing.\"");
    AssertContains(text, "checkbox \"Shading\" (unchecked, disabled)");
  }

  void DescribeTree_LeavesOutHiddenWidgets()
  {
    m_Name->hide();

    QmitkWidgetInspector inspector;
    CPPUNIT_ASSERT(!inspector.DescribeTree(m_Dialog.get()).contains("text field"));
  }

  void DescribeTree_ListsTheItemsOfATree()
  {
    QmitkWidgetInspector inspector;
    const auto text = inspector.DescribeTree(m_Tree);

    AssertContains(text, "- Organs");
    AssertContains(text, "  - [x] Liver (selected)");
    AssertContains(text, "  - Spleen");
    AssertContains(text, "- Vessels");

    m_Tree->topLevelItem(0)->setExpanded(false);
    const auto collapsed = inspector.DescribeTree(m_Tree);

    AssertContains(collapsed, "- Organs (collapsed)");
    CPPUNIT_ASSERT_MESSAGE("The items of a collapsed item do not show", !collapsed.contains("Spleen"));

    // What hovering shows belongs to an item, unless it only repeats its text.
    m_Tree->topLevelItem(1)->setToolTip(0, "Arteries and veins");
    m_Tree->topLevelItem(0)->setToolTip(0, "Organs");
    const auto withToolTips = inspector.DescribeTree(m_Tree);

    AssertContains(withToolTips, "- Vessels tooltip: \"Arteries and veins\"");
    CPPUNIT_ASSERT(!withToolTips.contains("tooltip: \"Organs\""));
  }

  void Snapshot_ShowsAChangeOfAnItemFarDownAList()
  {
    for (int i = 0; i < 300; ++i)
      new QTreeWidgetItem(m_Tree, { QString("Structure %1").arg(i) });

    QmitkWidgetInspector inspector;
    const auto id = inspector.GetId(m_Tree);
    const auto before = inspector.Snapshot(m_Dialog.get()).at(id);

    CPPUNIT_ASSERT_MESSAGE("Not all items fit into the description", !before.contains("Structure 299"));

    m_Tree->topLevelItem(m_Tree->topLevelItemCount() - 1)->setText(0, "Renamed");
    const auto after = inspector.Snapshot(m_Dialog.get()).at(id);

    CPPUNIT_ASSERT_MESSAGE((before + "\n" + after).toStdString(), before != after);
  }

  void Find_KeepsTheIdOfAWidget()
  {
    QmitkWidgetInspector inspector;
    const auto id = inspector.GetId(m_Count);

    CPPUNIT_ASSERT(inspector.GetId(m_Name) != id);
    CPPUNIT_ASSERT_EQUAL(id, inspector.GetId(m_Count));
    CPPUNIT_ASSERT(inspector.Find(id) == m_Count);
    CPPUNIT_ASSERT(inspector.Find(id + 100) == nullptr);
  }

  void Find_DoesNotFindHiddenWidgets()
  {
    QmitkWidgetInspector inspector;
    const auto id = inspector.GetId(m_Count);

    m_Count->hide();
    CPPUNIT_ASSERT(inspector.Find(id) == nullptr);

    m_Count->show();
    CPPUNIT_ASSERT(inspector.Find(id) == m_Count);

    // The pointer of a destroyed widget is no widget any more.
    delete m_Count;
    CPPUNIT_ASSERT(inspector.Find(id) == nullptr);
  }

  void GetId_ForAWidgetAfterADestroyedOne_IsNew()
  {
    QmitkWidgetInspector inspector;

    // The second widget often takes the address of the first.
    auto* first = new QLabel;
    const auto firstId = inspector.GetId(first);
    delete first;

    QLabel second;
    CPPUNIT_ASSERT(inspector.GetId(&second) != firstId);
    CPPUNIT_ASSERT(inspector.Find(firstId) == nullptr);
  }

  void Snapshot_ShowsAChangedValue()
  {
    QmitkWidgetInspector inspector;
    const auto id = inspector.GetId(m_Count);
    const auto before = inspector.Snapshot(m_Dialog.get());

    m_Count->setValue(4);
    const auto after = inspector.Snapshot(m_Dialog.get());

    CPPUNIT_ASSERT(before.count(id) == 1 && after.count(id) == 1);
    CPPUNIT_ASSERT(before.at(id) != after.at(id));
    AssertContains(after.at(id), "value=4");

    const auto nameId = inspector.GetId(m_Name);
    CPPUNIT_ASSERT_MESSAGE("What did not change reads the same", before.at(nameId) == after.at(nameId));
  }

  void GetDialogs_HoldsTheOpenWindows()
  {
    QmitkWidgetInspector inspector;
    auto dialogs = inspector.GetDialogs();
    CPPUNIT_ASSERT(std::find(dialogs.begin(), dialogs.end(), m_Dialog.get()) != dialogs.end());

    m_Dialog->hide();
    dialogs = inspector.GetDialogs();
    CPPUNIT_ASSERT(std::find(dialogs.begin(), dialogs.end(), m_Dialog.get()) == dialogs.end());
  }

  void GetDialogs_HoldsPopupsAndToolTipWindows()
  {
    // Like the information a view shows over its controls.
    QLabel overlay("Three labels match", nullptr, Qt::ToolTip);
    overlay.show();

    auto* method = m_Dialog->findChild<QComboBox*>();
    method->showPopup();
    QCoreApplication::processEvents();

    QmitkWidgetInspector inspector;
    const auto dialogs = inspector.GetDialogs();
    auto* list = method->view()->window();

    CPPUNIT_ASSERT(std::find(dialogs.begin(), dialogs.end(), &overlay) != dialogs.end());
    CPPUNIT_ASSERT(std::find(dialogs.begin(), dialogs.end(), list) != dialogs.end());

    AssertContains(inspector.Describe(&overlay), "label \"Three labels match\"");
    AssertContains(inspector.Describe(list), "popup");
    AssertContains(inspector.DescribeTree(list), "- Exact");

    method->hidePopup();
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkWidgetInspector)
