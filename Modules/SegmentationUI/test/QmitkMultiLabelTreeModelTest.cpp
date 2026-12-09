/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QColor>
#include <QmitkMultiLabelTreeModel.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QAbstractItemModelTester>
#include <QPersistentModelIndex>

#include <string>
#include <vector>

namespace
{
  /** Collects the Qt warnings issued while it lives, e.g. the ones of QAbstractItemModelTester and of
   * the checks Qt itself runs on announced row changes. */
  class QtWarningCollector
  {
  public:
    QtWarningCollector()
    {
      s_Warnings.clear();
      m_PreviousHandler = qInstallMessageHandler(&QtWarningCollector::Collect);
    }

    ~QtWarningCollector()
    {
      qInstallMessageHandler(m_PreviousHandler);
    }

    QtWarningCollector(const QtWarningCollector&) = delete;
    QtWarningCollector& operator=(const QtWarningCollector&) = delete;

    std::string GetWarnings() const
    {
      std::string result;

      for (const auto& warning : s_Warnings)
        result += warning + '\n';

      return result;
    }

  private:
    static void Collect(QtMsgType type, const QMessageLogContext&, const QString& message)
    {
      if (QtDebugMsg != type && QtInfoMsg != type)
        s_Warnings.push_back(message.toStdString());
    }

    static inline std::vector<std::string> s_Warnings;
    QtMessageHandler m_PreviousHandler = nullptr;
  };
}

class QmitkMultiLabelTreeModelTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMultiLabelTreeModelTestSuite);
  MITK_TEST(NullTest);
  MITK_TEST(GetterSetterTest);
  MITK_TEST(IndexOfGroupTest);
  MITK_TEST(AddingLabelTest);
  MITK_TEST(AddingLayerTest);
  MITK_TEST(RemovingLabelTest);
  MITK_TEST(RemovingLayerTest);
  MITK_TEST(ModifyLabelNameTest);
  MITK_TEST(ModifyLabelTest);
  MITK_TEST(InstanceCountChanges_FollowModelContract);

  CPPUNIT_TEST_SUITE_END();

  mitk::MultiLabelSegmentation::Pointer m_Segmentation;

public:
  mitk::MultiLabelSegmentation::Pointer GenerateSegmentation()
  {
    // Create a new labelset image
    auto seg = mitk::MultiLabelSegmentation::New();
    mitk::Image::Pointer regularImage = mitk::Image::New();
    unsigned int dimensions[3] = { 5, 5, 5 };
    regularImage->Initialize(mitk::MakeScalarPixelType<char>(), 3, dimensions);
    seg->Initialize(regularImage);
    return seg;
  }

  QColor GetQColor(const mitk::Label* label)
  {
    return QColor(label->GetColor().GetRed() * 255, label->GetColor().GetGreen() * 255, label->GetColor().GetBlue() * 255);
  }

  mitk::Label::Pointer CreateLabel(const std::string& name, mitk::Label::PixelType value)
  {
    auto label = mitk::Label::New();
    label->SetName(name);
    label->SetValue(value);
    label->SetColor(mitk::Color(value / 255.));
    return label;
  }

  /** Populate a seg with a following setup (in brackets the order of addition).
  * - Group 1 (1)
  *  - Label A
  *   - Instance 1 (1)
  *   - Instance 5 (2)
  *   - Instance 10 (8)
  *  - Label B
  *   - Instance 4 (3)
  *  - Label D
  *   - Instance 2 (7)
  * - Group 2 (4)
  * - Group 3 (5)
  *  - Label B
  *   - Instance 9 (6)
  */
  void PopulateSegmentation(mitk::MultiLabelSegmentation* seg)
  {
    seg->AddLabel(CreateLabel("A", 1),0);
    seg->AddLabel(CreateLabel("A", 5),0);
    seg->AddLabel(CreateLabel("B", 4),0);

    seg->AddGroup();
    seg->AddGroup();

    seg->AddLabel(CreateLabel("B", 9),2);

    seg->AddLabel(CreateLabel("D", 2),0);
    seg->AddLabel(CreateLabel("A", 10),0);
  }

  void setUp() override
  {
    m_Segmentation = GenerateSegmentation();

    PopulateSegmentation(m_Segmentation);
  }

  void tearDown() override
  {
  }

  QModelIndex GetIndex(const QmitkMultiLabelTreeModel& model, const std::vector<int>& rows, int column = 0) const
  {
    QModelIndex testIndex;

    int i = 0;
    for (auto row : rows)
    {
      if (static_cast<std::vector<int>::size_type>(i) + 1 < rows.size())
      {
        testIndex = model.index(row, 0, testIndex);
      }
      else
      {
        testIndex = model.index(row, column, testIndex);
      }
      i++;
    }

    return testIndex;
  }

  bool CheckModelItem(const QmitkMultiLabelTreeModel& model, const std::vector<int>& rows, const QVariant& reference, int column, const mitk::Label* /*label = nullptr*/) const
  {
    QModelIndex testIndex = GetIndex(model, rows, column);

    auto value = model.data(testIndex);

    bool test = value == reference;

    if (!test) std::cerr << std::endl <<"    Model item error. Expected: '" << reference.toString().toStdString() << "'; actual: '" << value.toString().toStdString()  <<"'";
    return test;
  }

  bool CheckModelRow(const QmitkMultiLabelTreeModel& model, const std::vector<int>& rows, const std::vector<QVariant> references) const
  {
    int column = 0;
    bool test = true;
    for (const auto& ref : references)
    {
      test = test & CheckModelItem(model, rows, ref, column, nullptr);
      column++;
    }
    return test;
  }

  void CheckModelGroup0Default(const QmitkMultiLabelTreeModel& model)
  {
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (3 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [5]"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,2 }, { QString("A [10]"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));

    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
  }

  void CheckModelGroup1Default(const QmitkMultiLabelTreeModel& model)
  {
    CPPUNIT_ASSERT(CheckModelRow(model, { 1 }, { QString("Group 2"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 1 })));
  }

  void CheckModelGroup2Default(const QmitkMultiLabelTreeModel& model)
  {
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("Group 3"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2,0 }, { QString("B"), QVariant(true), QVariant(QColor(9,9,9)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 2,0 })));
  }

  void CheckModelDefault(const QmitkMultiLabelTreeModel& model)
  {
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);
  }

  void NullTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);

    CPPUNIT_ASSERT(nullptr == model.GetSegmentation());
  }

  void GetterSetterTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    CheckModelDefault(model);

    model.SetSegmentation(nullptr);
    CPPUNIT_ASSERT(nullptr == model.GetSegmentation());
    CPPUNIT_ASSERT(false == model.hasChildren(QModelIndex()));
  }

  /** An unknown group must yield an invalid index instead of dereferencing a null item. */
  void IndexOfGroupTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    CPPUNIT_ASSERT(model.indexOfGroup(0) == GetIndex(model, { 0 }));
    CPPUNIT_ASSERT(model.indexOfGroup(2) == GetIndex(model, { 2 }));
    CPPUNIT_ASSERT(!model.indexOfGroup(3).isValid());

    model.SetSegmentation(nullptr);
    CPPUNIT_ASSERT(!model.indexOfGroup(0).isValid());
  }

  void AddingLabelTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    //Add label instance (not visible) to label with multiple instances (at the end)
    auto newLabel = CreateLabel("A", 100);
    newLabel->SetVisible(false);
    m_Segmentation->AddLabel(newLabel,0);

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (4 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(4, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [5]"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,2 }, { QString("A [10]"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,3 }, { QString("A [100]"), QVariant(true), QVariant(QColor(100,100,100)), QVariant(false) }));

    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));

    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //Add label instance (not locked) to label with multiple instances (in between)
    newLabel = CreateLabel("A", 7);
    newLabel->SetLocked(false);
    m_Segmentation->AddLabel(newLabel,0);

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (5 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(5, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [5]"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,2 }, { QString("A [7]"), QVariant(false), QVariant(QColor(7,7,7)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,3 }, { QString("A [10]"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,4 }, { QString("A [100]"), QVariant(true), QVariant(QColor(100,100,100)), QVariant(false) }));

    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));

    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //reset everything
    m_Segmentation = GenerateSegmentation();
    PopulateSegmentation(m_Segmentation);
    model.SetSegmentation(m_Segmentation);

    //Add label instance to an empty group
    newLabel = CreateLabel("A", 3);
    m_Segmentation->AddLabel(newLabel,1);

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 1 }, { QString("Group 2"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1,0 }, { QString("A"), QVariant(true), QVariant(QColor(3,3,3)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 1,0 })));

    CheckModelGroup2Default(model);
  }

  void AddingLayerTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    m_Segmentation->AddGroup();

    CPPUNIT_ASSERT_EQUAL(4, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 3 }, { QString("Group 4"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 3 })));
  }

  void RenameGroupTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    m_Segmentation->SetGroupName(0, "First group");
    m_Segmentation->SetGroupName(2, "3rd group");

    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("First group"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1 }, { QString("Group 2"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("3rd group"), QVariant(), QVariant(), QVariant() }));

    m_Segmentation->SetGroupName(0, "");
    m_Segmentation->SetGroupName(1, "cool name");
    m_Segmentation->SetGroupName(2, "");

    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1 }, { QString("cool name"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("Group 3"), QVariant(), QVariant(), QVariant() }));

    CPPUNIT_ASSERT_THROW(m_Segmentation->SetGroupName(4, "invalid group"), mitk::Exception);
  }

  void RemovingLabelTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);
    //remove label instance from label with multiple instances (middle)
    m_Segmentation->RemoveLabel(5);
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (2 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [10]"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //remove label instance from label with multiple instances (first)
    m_Segmentation->RemoveLabel(1);
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);


    //reset everything
    m_Segmentation = GenerateSegmentation();
    PopulateSegmentation(m_Segmentation);
    model.SetSegmentation(m_Segmentation);

    //remove label instance from label with multiple instances (at the end)
    m_Segmentation->RemoveLabel(10);
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (2 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [5]"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //reset everything
    m_Segmentation = GenerateSegmentation();
    PopulateSegmentation(m_Segmentation);
    model.SetSegmentation(m_Segmentation);

    //remove label instance from label with only one instance
    m_Segmentation->RemoveLabel(9);
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("Group 3"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 2 })));
  }

  void RemovingLayerTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);
    //remove group in the middle
    m_Segmentation->RemoveGroup(1);
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 1 }, { QString("Group 2"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1,0 }, { QString("B"), QVariant(true), QVariant(QColor(9,9,9)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 1,0 })));

    //remove groups in the end
    m_Segmentation->RemoveGroup(1);
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);

    //remove all groups
    m_Segmentation->RemoveGroup(0);
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(QModelIndex()));

    //reset everything
    m_Segmentation = GenerateSegmentation();
    PopulateSegmentation(m_Segmentation);
    model.SetSegmentation(m_Segmentation);

    //remove first group
    m_Segmentation->RemoveGroup(0);
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1 }, { QString("Group 2"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1,0 }, { QString("B"), QVariant(true), QVariant(QColor(9,9,9)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 1,0 })));
  }


  void ModifyLabelNameTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);
    //move from multiple instance to new label in the middle
    auto label = m_Segmentation->GetLabel(5);
    label->SetName("C");

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(4, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (2 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [10]"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("C"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,3 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,3 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //move from multiple instance to new label at the end
    label = m_Segmentation->GetLabel(10);
    label->SetName("E");

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(5, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("C"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,3 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,3 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,4 }, { QString("E"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,4 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //move last instance to new label
    label = m_Segmentation->GetLabel(10);
    label->SetName("F");

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(5, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("C"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,3 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,3 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,4 }, { QString("F"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,4 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);

    //move last instance to an existing label
    label->SetName("B");

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0 }, { QString("Group 1"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(4, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B (2 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1,0 }, { QString("B [4]"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1,1 }, { QString("B [10]"), QVariant(true), QVariant(QColor(10,10,10)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,2 }, { QString("C"), QVariant(true), QVariant(QColor(5,5,5)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,3 }, { QString("D"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 0,3 })));
    CheckModelGroup1Default(model);
    CheckModelGroup2Default(model);
  }

  void ModifyLabelTest()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    auto label = m_Segmentation->GetLabel(9);

    //check single instance modifications
    label->SetVisible(false);
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("Group 3"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2,0 }, { QString("B"), QVariant(true), QVariant(QColor(9,9,9)), QVariant(false) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 2,0 })));

    label->SetLocked(false);
    label->SetColor(mitk::Color(22 / 255.));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("Group 3"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2,0 }, { QString("B"), QVariant(false), QVariant(QColor(22,22,22)), QVariant(false) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 2,0 })));

    //check instance modifications with multi instance label
    m_Segmentation->AddLabel(CreateLabel("B", 33),2);
    label->SetVisible(true);
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CheckModelGroup0Default(model);
    CheckModelGroup1Default(model);
    CPPUNIT_ASSERT(CheckModelRow(model, { 2 }, { QString("Group 3"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 2 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2,0 }, { QString("B (2 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 2,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2,0,0 }, { QString("B [9]"), QVariant(false), QVariant(QColor(22,22,22)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 2,0,1 }, { QString("B [33]"), QVariant(true), QVariant(QColor(33,33,33)), QVariant(true) }));
  }

  /** A label with one instance is a plain row, a label with more instances has a row per instance.
   * Views and persistent indexes rely on every change between the two being announced correctly. */
  void InstanceCountChanges_FollowModelContract()
  {
    QmitkMultiLabelTreeModel model(nullptr);
    model.SetSegmentation(m_Segmentation);

    QtWarningCollector warnings;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Warning);

    const auto assertContractKept = [&warnings](const std::string& change) {
      const auto violations = warnings.GetWarnings();
      CPPUNIT_ASSERT_MESSAGE("The model broke the item model contract when " + change + ":\n" + violations, violations.empty());
    };

    const QPersistentModelIndex labelRowA(GetIndex(model, { 0,0 }));
    const QPersistentModelIndex instanceRowA1(GetIndex(model, { 0,0,0 }));
    const QPersistentModelIndex labelRowB(GetIndex(model, { 0,1 }));

    m_Segmentation->RemoveLabel(5);
    assertContractKept("removing one of three instances");
    CPPUNIT_ASSERT_MESSAGE("The row of a remaining instance was lost.", instanceRowA1.isValid());
    CPPUNIT_ASSERT_EQUAL(0, instanceRowA1.row());

    m_Segmentation->RemoveLabel(10);
    assertContractKept("removing one of two instances");
    CPPUNIT_ASSERT_MESSAGE("The label row was lost.", labelRowA.isValid());
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(labelRowA));
    CPPUNIT_ASSERT_MESSAGE("The instance row of a label with one instance is still valid.", !instanceRowA1.isValid());

    m_Segmentation->AddLabel(CreateLabel("B", 6), 0);
    assertContractKept("adding a second instance");
    CPPUNIT_ASSERT_MESSAGE("The label row was lost.", labelRowB.isValid());
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(labelRowB));

    m_Segmentation->AddLabel(CreateLabel("B", 3), 0);
    assertContractKept("adding a third instance");

    // D (one instance) joins B, then A (one instance) gets it.
    m_Segmentation->GetLabel(2)->SetName("B");
    m_Segmentation->GetLabel(2)->SetName("A");
    assertContractKept("renaming a label into another class");

    m_Segmentation->RemoveLabel(9);
    m_Segmentation->AddLabel(CreateLabel("C", 7), 1);
    assertContractKept("removing the last label of a group and adding the first label of a group");

    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(QModelIndex()));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0 }, { QString("A (2 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(2, model.rowCount(GetIndex(model, { 0,0 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,0 }, { QString("A [1]"), QVariant(true), QVariant(QColor(1,1,1)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,0,1 }, { QString("A [2]"), QVariant(true), QVariant(QColor(2,2,2)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1 }, { QString("B (3 instances)"), QVariant(), QVariant(), QVariant() }));
    CPPUNIT_ASSERT_EQUAL(3, model.rowCount(GetIndex(model, { 0,1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1,0 }, { QString("B [3]"), QVariant(true), QVariant(QColor(3,3,3)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1,1 }, { QString("B [4]"), QVariant(true), QVariant(QColor(4,4,4)), QVariant(true) }));
    CPPUNIT_ASSERT(CheckModelRow(model, { 0,1,2 }, { QString("B [6]"), QVariant(true), QVariant(QColor(6,6,6)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(1, model.rowCount(GetIndex(model, { 1 })));
    CPPUNIT_ASSERT(CheckModelRow(model, { 1,0 }, { QString("C"), QVariant(true), QVariant(QColor(7,7,7)), QVariant(true) }));
    CPPUNIT_ASSERT_EQUAL(0, model.rowCount(GetIndex(model, { 2 })));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMultiLabelTreeModel)
