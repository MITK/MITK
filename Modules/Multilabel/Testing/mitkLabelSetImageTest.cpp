/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkIOUtil.h>
#include <mitkImageReadAccessor.h>
#include <mitkImageStatisticsHolder.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkLabelSetImageConverter.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkAutoCropImageFilter.h>
#include <mitkLookupTable.h>

#include <vtkMath.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace CppUnit
{
  namespace StringHelper
  {
    template<> inline std::string toString(const mitk::MultiLabelSegmentation::LabelValueVectorType& lvs)
    {
      std::ostringstream stream;
      stream << "[";
      for (mitk::MultiLabelSegmentation::LabelValueVectorType::const_iterator iter = lvs.begin(); iter!=lvs.end(); ++iter)
      {
        stream << *iter;
        if (iter + 1 != lvs.end()) stream << ", ";

      }
      stream << "]";
      return stream.str();
    }

    template<> inline std::string toString(const std::vector<std::string>& strings)
    {
      std::ostringstream stream;
      stream << "[";
      for (std::vector<std::string>::const_iterator iter = strings.begin(); iter != strings.end(); ++iter)
      {
        stream << *iter;
        if (iter + 1 != strings.end()) stream << ", ";

      }
      stream << "]";
      return stream.str();
    }

  }
}

class mitkLabelSetImageTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLabelSetImageTestSuite);
  MITK_TEST(TestInitialize);
  MITK_TEST(TestClone);
  MITK_TEST(TestAddLayer);
  MITK_TEST(TestGetActiveLabelSet);
  MITK_TEST(TestGetActiveLabel);
  MITK_TEST(TestInitializeByLabeledImage);
  MITK_TEST(TestGetLabel);
  MITK_TEST(TestGetLabelValues);
  MITK_TEST(TestGetLabelClassNames);
  MITK_TEST(TestSetUnlabeledLabelLock);
  MITK_TEST(TestGetTotalNumberOfLabels);
  MITK_TEST(TestGetNumberOfLabels);
  MITK_TEST(TestExistsLabel);
  MITK_TEST(TestExistsGroup);
  MITK_TEST(TestRemoveLayer);
  MITK_TEST(TestRemoveGroup_StaleActiveLabelReselection_Ignored);
  MITK_TEST(TestSetActiveLabel_StaleValueIgnored_ActiveLayerStaysValid);
  MITK_TEST(TestGetActiveLayer_StaleActiveDuringLabelRemovedEvent_FallsBack);
  MITK_TEST(TestRemoveGroup_GroupsQueriedDuringLabelRemovedEvent_AreConsistent);
  MITK_TEST(TestRemoveLabels);
  MITK_TEST(TestEraseLabels);
  MITK_TEST(TestEraseLabel_Dynamic);
  MITK_TEST(TestIsEmpty);
  MITK_TEST(TestIsEmpty_Static);
  MITK_TEST(TestMergeLabels);
  MITK_TEST(TestSplitLabelIntoConnectedComponents);
  MITK_TEST(TestSplitLabelIntoConnectedComponents_SingleComponent);
  MITK_TEST(TestSplitLabelIntoConnectedComponents_Dynamic);
  MITK_TEST(TestSplitLabelIntoConnectedComponents_Static);
  MITK_TEST(TestSplitLabelIntoConnectedComponents_OtherGroup);
  MITK_TEST(TestSplitLabelIntoConnectedComponents_HighestLabelValue);
  MITK_TEST(TestGetUnusedLabelValue_AfterHighestLabelValue);
  MITK_TEST(TestCreateLabelMask);
  MITK_TEST(TestUpdateCenterOfMass);
  MITK_TEST(TestUpdateCenterOfMass_ReusedUntilGroupImageChanges);
  MITK_TEST(TestUpdateCenterOfMass_EmptyLabel_ResetsCenter);
  MITK_TEST(TestUpdateCenterOfMass_Dynamic);
  MITK_TEST(TestMeasureLabels);
  MITK_TEST(TestGetVoxelVolume);
  MITK_TEST(TestSuggestNewLabelColor_FirstColorIsFirstPaletteColor);
  MITK_TEST(TestSuggestNewLabelColor_KeepsAwayFromPreviewColor);
  MITK_TEST(TestApplyLabelClassProperties_JoinsClassLikeItsLowestValue);
  MITK_TEST(TestApplyLabelClassProperties_NoOtherMemberInGroup_KeepsLabel);
  CPPUNIT_TEST_SUITE_END();

private:
  mitk::MultiLabelSegmentation::Pointer m_LabelSetImage;
  int m_LabelAddedEventCount;
  int m_LabelModifiedEventCount;
  int m_LabelRemovedEventCount;
  int m_LabelsChangedEventCount;
  int m_GroupAddedEventCount;
  int m_GroupModifiedEventCount;
  int m_GroupRemovedEventCount;

public:
  void setUp() override
  {
    // Create a new labelset image
    m_LabelSetImage = mitk::MultiLabelSegmentation::New();
    mitk::Image::Pointer regularImage = mitk::Image::New();
    unsigned int dimensions[3] = { 96, 128, 52 };
    regularImage->Initialize(mitk::MakeScalarPixelType<char>(), 3, dimensions);
    m_LabelSetImage->Initialize(regularImage);

    this->ResetEvents();
    m_LabelSetImage->AddObserver(mitk::LabelAddedEvent(), [this](const itk::EventObject&) { ++(this->m_LabelAddedEventCount); });
    m_LabelSetImage->AddObserver(mitk::LabelModifiedEvent(), [this](const itk::EventObject&) { ++(this->m_LabelModifiedEventCount); });
    m_LabelSetImage->AddObserver(mitk::LabelRemovedEvent(), [this](const itk::EventObject&) { ++(this->m_LabelRemovedEventCount); });
    m_LabelSetImage->AddObserver(mitk::LabelsChangedEvent(), [this](const itk::EventObject&) { ++(this->m_LabelsChangedEventCount); });
    m_LabelSetImage->AddObserver(mitk::GroupAddedEvent(), [this](const itk::EventObject&) { ++(this->m_GroupAddedEventCount); });
    m_LabelSetImage->AddObserver(mitk::GroupModifiedEvent(), [this](const itk::EventObject&) { ++(this->m_GroupModifiedEventCount); });
    m_LabelSetImage->AddObserver(mitk::GroupRemovedEvent(), [this](const itk::EventObject&) { ++(this->m_GroupRemovedEventCount); });
  }

  void tearDown() override
  {
    // Delete MultiLabelSegmentation
    m_LabelSetImage = nullptr;
  }

  void ResetEvents()
  {
    m_LabelAddedEventCount = 0;
    m_LabelModifiedEventCount = 0;
    m_LabelRemovedEventCount = 0;
    m_LabelsChangedEventCount = 0;
    m_GroupAddedEventCount = 0;
    m_GroupModifiedEventCount = 0;
    m_GroupRemovedEventCount = 0;
  }

  bool CheckEvents(int lAdd, int lMod, int lRem, int lsC, int gAdd, int gMod, int gRem)
  {
    return m_GroupAddedEventCount == gAdd && m_GroupModifiedEventCount == gMod && m_GroupRemovedEventCount == gRem
      && m_LabelAddedEventCount == lAdd && m_LabelModifiedEventCount == lMod && m_LabelRemovedEventCount == lRem
      && m_LabelsChangedEventCount == lsC;
  }

  void InitializeTestSegmentation()
  {
    mitk::Label::Pointer label1 = mitk::Label::New(1, "Label1");
    mitk::Label::Pointer label2 = mitk::Label::New(20, "Label2");
    mitk::Label::Pointer label22 = mitk::Label::New(22, "Label2");
    mitk::Label::Pointer label3 = mitk::Label::New(30, "Label3");

    m_LabelSetImage->AddLabel(label1, 0);
    m_LabelSetImage->AddGroup({ label2, label22, label3 });
    m_LabelSetImage->AddGroup();
    this->ResetEvents();
  }

  void TestInitialize()
  {
    // LabelSet image should always has the pixel type mitk::Label::PixelType
    CPPUNIT_ASSERT_MESSAGE("MultiLabelSegmentation has wrong pixel type",
                           m_LabelSetImage->GetGroupImage(0)->GetPixelType() == mitk::MakeScalarPixelType<mitk::Label::PixelType>());

    mitk::Image::Pointer regularImage = mitk::Image::New();
    unsigned int dimensions[3] = { 96, 128, 52 };
    regularImage->Initialize(mitk::MakeScalarPixelType<char>(), 3, dimensions);

    mitk::BaseGeometry::Pointer regularImageGeo = regularImage->GetGeometry();
    mitk::BaseGeometry::Pointer labelImageGeo = m_LabelSetImage->GetGeometry();
    MITK_ASSERT_EQUAL(labelImageGeo, regularImageGeo, "MultiLabelSegmentation has wrong geometry");

    // By default one layer should be added
    CPPUNIT_ASSERT_MESSAGE("Image was not correctly initialized - number of layers is not one",
                           m_LabelSetImage->GetNumberOfGroups() == 1);
    CPPUNIT_ASSERT_MESSAGE("Image was not correctly initialized - active layer has wrong ID",
                           m_LabelSetImage->GetActiveLayer() == 0);

    CPPUNIT_ASSERT_MESSAGE("Image was not correctly initialized - no active label should be selected",
                           m_LabelSetImage->GetActiveLabel() == nullptr);
  }

  void TestClone()
  {
    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(200);

    mitk::Label::Pointer label3 = mitk::Label::New();
    label2->SetName("Label3");
    label2->SetValue(300);

    m_LabelSetImage->AddLabel(label1, 0);
    m_LabelSetImage->AddGroup({ label2, label3 });

    auto clone = m_LabelSetImage->Clone();
    MITK_ASSERT_EQUAL(m_LabelSetImage, clone, "MultiLabelSegmentation clone is not equal.");
  }

  void TestAddLayer()
  {
    CPPUNIT_ASSERT_MESSAGE("Number of layers is not zero", m_LabelSetImage->GetNumberOfGroups() == 1);

    m_LabelSetImage->AddGroup();
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - number of layers is not one",
                           m_LabelSetImage->GetNumberOfGroups() == 2);
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - active layer has wrong ID",
                           m_LabelSetImage->GetActiveLayer() == 0);

    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - no active label should be selected",
                           m_LabelSetImage->GetActiveLabel() == nullptr);

    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0,0,0,0,1,0,0));

    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(200);


    const auto layerID = m_LabelSetImage->AddGroup({ label1, label2 });
    m_LabelSetImage->SetActiveLabel(200);
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - number of layers is not two",
                           m_LabelSetImage->GetNumberOfGroups() == 3);
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - active layer has wrong ID",
                           m_LabelSetImage->GetActiveLayer() == layerID);
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - active label is wrong",
                           m_LabelSetImage->GetActiveLabel()->GetValue() == 200);

    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0, 0, 0, 0, 2, 0, 0));
  }

  void TestGetActiveLabelSet()
  {
    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(200);

    mitk::MultiLabelSegmentation::ConstLabelVectorType refLayer = { label1, label2 };
    unsigned int layerID = m_LabelSetImage->AddGroup(refLayer);
    m_LabelSetImage->SetActiveLabel(200);

    auto activeLayer = m_LabelSetImage->GetConstLabelsByValue(m_LabelSetImage->GetLabelValuesByGroup(m_LabelSetImage->GetActiveLayer()));

    CPPUNIT_ASSERT_MESSAGE("Wrong layer ID was returned", layerID == 1);
    CPPUNIT_ASSERT_MESSAGE("Wrong layer ID was returned", layerID == m_LabelSetImage->GetActiveLayer());

    CPPUNIT_ASSERT_MESSAGE("Wrong active labelset returned", mitk::Equal(refLayer, activeLayer, 0.00001, true));
  }

  void TestGetActiveLabel()
  {
    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    mitk::Label::PixelType value1 = 1;
    label1->SetValue(value1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    mitk::Label::PixelType value2 = 200;
    label2->SetValue(value2);

    m_LabelSetImage->AddLabel(label1,0);
    m_LabelSetImage->AddLabel(label2,0);
    m_LabelSetImage->SetActiveLabel(1);
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - active label is wrong",
                           m_LabelSetImage->GetActiveLabel()->GetValue() == value1);
    m_LabelSetImage->SetActiveLabel(value2);
    CPPUNIT_ASSERT_MESSAGE("Layer was not added correctly to image - active label is wrong",
                           m_LabelSetImage->GetActiveLabel()->GetValue() == value2);

    CPPUNIT_ASSERT_MESSAGE("Active Label was not correctly retrieved with const getter",
      const_cast<const mitk::MultiLabelSegmentation*>(m_LabelSetImage.GetPointer())->GetActiveLabel()->GetValue() == value2);

  }

  void TestInitializeByLabeledImage()
  {
    mitk::Image::Pointer image =
      mitk::IOUtil::Load<mitk::Image>(GetTestDataFilePath("Multilabel/LabelSetTestInitializeImage.nrrd"));
    m_LabelSetImage->InitializeByLabeledImage(image);
    CPPUNIT_ASSERT_MESSAGE("Image - number of labels is not 5", m_LabelSetImage->GetNumberOfLabels(0) == 5);
  }

  void TestGetLabel()
  {
    mitk::Label::Pointer label1 = mitk::Label::New(1, "Label1");
    mitk::Label::Pointer label2 = mitk::Label::New(20,"Label2");

    m_LabelSetImage->AddLabel(label1,0);
    m_LabelSetImage->AddGroup();
    m_LabelSetImage->AddLabel(label2,1);
    this->ResetEvents();

    CPPUNIT_ASSERT_MESSAGE("Wrong label retrieved for active layer",
                           mitk::Equal(*m_LabelSetImage->GetLabel(1), *label1, 0.0001, true));
    CPPUNIT_ASSERT_MESSAGE("Wrong label retrieved for layer 1",
                           mitk::Equal(*m_LabelSetImage->GetLabel(20), *label2, 0.0001, true));

    // Try to get a non existing label
    mitk::Label *unkownLabel = m_LabelSetImage->GetLabel(1000);
    CPPUNIT_ASSERT_MESSAGE("Non existing label should be nullptr", unkownLabel == nullptr);
    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0, 0, 0, 0, 0, 0, 0));
  }

  void TestGetLabelValues()
  {
    InitializeTestSegmentation();

    auto labels = m_LabelSetImage->GetLabelValuesByGroup(0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for group 0",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 1 }), labels);

    labels = m_LabelSetImage->GetLabelValuesByGroup(1);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for group 1",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 20, 22, 30 }), labels);

    labels = m_LabelSetImage->GetLabelValuesByGroup(2);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for group 2",
      mitk::MultiLabelSegmentation::LabelValueVectorType(), labels);

    CPPUNIT_ASSERT_THROW(m_LabelSetImage->GetLabelValuesByGroup(3), mitk::Exception);

    labels = m_LabelSetImage->GetLabelValuesByName(0, "Label1");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for \"Label2\" in group 0",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 1 }), labels);

    labels = m_LabelSetImage->GetLabelValuesByName(1, "Label2");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for \"Label2\" in group 1",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 20, 22 }), labels);

    labels = m_LabelSetImage->GetLabelValuesByName(1, "Label3");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for \"Label3\" in group 1",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 30 }), labels);

    labels = m_LabelSetImage->GetLabelValuesByName(2, "Label1");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for group 2",
      mitk::MultiLabelSegmentation::LabelValueVectorType(), labels);

    labels = m_LabelSetImage->GetLabelValuesByName(0, "unkown");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for unkown name",
      mitk::MultiLabelSegmentation::LabelValueVectorType(), labels);

    CPPUNIT_ASSERT_THROW(m_LabelSetImage->GetLabelValuesByName(3,"invalid"), mitk::Exception);

    labels = m_LabelSetImage->GetAllLabelValues();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong label values retrieved for unkown name",
      mitk::MultiLabelSegmentation::LabelValueVectorType({1,20,22,30}), labels);

    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0, 0, 0, 0, 0, 0, 0));
  }


  void TestGetLabelClassNames()
  {
    InitializeTestSegmentation();

    auto names = m_LabelSetImage->GetLabelClassNames();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong names retrieved",
      std::vector<std::string>({ "Label1", "Label2", "Label3"}), names);
    names = m_LabelSetImage->GetLabelClassNamesByGroup(0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong names retrieved for group 0",
      std::vector<std::string>({ "Label1"}), names);
    names = m_LabelSetImage->GetLabelClassNamesByGroup(1);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong names retrieved for group 1",
      std::vector<std::string>({"Label2", "Label3" }), names);
    names = m_LabelSetImage->GetLabelClassNamesByGroup(2);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong names retrieved for group 2",
      std::vector<std::string>(), names);

    CPPUNIT_ASSERT_THROW(m_LabelSetImage->GetLabelValuesByGroup(3), mitk::Exception);

    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0, 0, 0, 0, 0, 0, 0));
  }

  void TestSetUnlabeledLabelLock()
  {
    auto locked = m_LabelSetImage->GetUnlabeledLabelLock();
    CPPUNIT_ASSERT_MESSAGE("Wrong UnlabeledLabelLock default state",
      locked == false);

    m_LabelSetImage->SetUnlabeledLabelLock(true);
    locked = m_LabelSetImage->GetUnlabeledLabelLock();
    CPPUNIT_ASSERT_MESSAGE("Wrong UnlabeledLabelLock state",
      locked == true);
  }

  void TestGetTotalNumberOfLabels()
  {
    this->InitializeTestSegmentation();
    CPPUNIT_ASSERT_MESSAGE(
      "Wrong total number of labels",
      m_LabelSetImage->GetTotalNumberOfLabels() == 4);
    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0, 0, 0, 0, 0, 0, 0));
  }

  void TestGetNumberOfLabels()
  {
    this->InitializeTestSegmentation();
    CPPUNIT_ASSERT_MESSAGE(
      "Wrong number of labels in group 0",
      m_LabelSetImage->GetNumberOfLabels(0) == 1);
    CPPUNIT_ASSERT_MESSAGE(
      "Wrong number of labels in group 1",
      m_LabelSetImage->GetNumberOfLabels(1) == 3);
    CPPUNIT_ASSERT_MESSAGE(
      "Wrong number of labels in group 2",
      m_LabelSetImage->GetNumberOfLabels(2) == 0);

    CPPUNIT_ASSERT_THROW(m_LabelSetImage->GetNumberOfLabels(3), mitk::Exception);

    CPPUNIT_ASSERT_MESSAGE("Event count incorrect", CheckEvents(0, 0, 0, 0, 0, 0, 0));
  }

  void TestExistsLabel()
  {
    mitk::Label::Pointer label = mitk::Label::New();
    label->SetName("Label2");
    mitk::Label::PixelType value = 200;
    label->SetValue(value);

    m_LabelSetImage->AddGroup();
    m_LabelSetImage->AddLabel(label,1);
    CPPUNIT_ASSERT_MESSAGE("Existing label was not found", m_LabelSetImage->ExistLabel(value) == true);

    CPPUNIT_ASSERT_MESSAGE("Non existing label was found", m_LabelSetImage->ExistLabel(10000) == false);
  }

  void TestExistsGroup()
  {
    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(200);

    m_LabelSetImage->AddGroup({label1, label2});

    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(0) == true);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(1) == true);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(20) == false);
  }

  void TestRemoveLayer()
  {
    // Cache active layer
    m_LabelSetImage->AddLabel(mitk::Label::New(1, "Initial Label"),0,false);
    auto refActiveLayer = m_LabelSetImage->GetConstLabelsByValue(m_LabelSetImage->GetLabelValuesByGroup(m_LabelSetImage->GetActiveLayer()));

    // Add new layers
    m_LabelSetImage->AddGroup();

    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(10);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(200);

    mitk::MultiLabelSegmentation::ConstLabelVectorType newlayer = { label1, label2 };
    m_LabelSetImage->AddGroup(newlayer);
    m_LabelSetImage->SetActiveLabel(200);

    auto activeLayer = m_LabelSetImage->GetConstLabelsByValue(m_LabelSetImage->GetLabelValuesByGroup(m_LabelSetImage->GetActiveLayer()));
    CPPUNIT_ASSERT_MESSAGE("Wrong active labelset returned",
                           mitk::Equal(newlayer, activeLayer, 0.00001, true));

    m_LabelSetImage->RemoveGroup(1);
    CPPUNIT_ASSERT_MESSAGE("Wrong number of layers, after a layer was removed",
                           m_LabelSetImage->GetNumberOfGroups() == 2);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(2) == false);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(1) == true);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(0) == true);

    m_LabelSetImage->RemoveGroup(1);
    activeLayer = m_LabelSetImage->GetConstLabelsByValue(m_LabelSetImage->GetLabelValuesByGroup(m_LabelSetImage->GetActiveLayer()));
    CPPUNIT_ASSERT_MESSAGE("Wrong number of layers, after a layer was removed",
                           m_LabelSetImage->GetNumberOfGroups() == 1);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(1) == false);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(0) == true);
    CPPUNIT_ASSERT_MESSAGE("Wrong active layer",
                           mitk::Equal(refActiveLayer, activeLayer, 0.00001, true));

    m_LabelSetImage->RemoveGroup(0);
    CPPUNIT_ASSERT_MESSAGE("Wrong number of layers, after a layer was removed",
                           m_LabelSetImage->GetNumberOfGroups() == 0);
    CPPUNIT_ASSERT_MESSAGE("Check for existing layer failed", m_LabelSetImage->ExistGroup(0) == false);
    CPPUNIT_ASSERT_THROW_MESSAGE("GetActiveLayers does not fail although all layer have been removed",
                           m_LabelSetImage->GetActiveLayer(), mitk::Exception);
  }

  void TestRemoveGroup_StaleActiveLabelReselection_Ignored()
  {
    // Reproduces the reported crash layout: group 0 holds labels {1, 2},
    // group 1 holds label {3}, and label 3 is the active label.
    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(2);

    mitk::Label::Pointer label3 = mitk::Label::New();
    label3->SetName("Label3");
    label3->SetValue(3);

    m_LabelSetImage->AddLabel(label1, 0);
    m_LabelSetImage->AddLabel(label2, 0);
    m_LabelSetImage->AddGroup({ label3 });
    m_LabelSetImage->SetActiveLabel(3);

    m_LabelSetImage->RemoveGroup(1);

    // RemoveGroup leaves the model consistent: label 3 is gone and the active
    // label falls back to a surviving label, so GetActiveLayer works.
    CPPUNIT_ASSERT_MESSAGE("Label 3 must not exist after its group was removed",
                           !m_LabelSetImage->ExistLabel(3));
    CPPUNIT_ASSERT_MESSAGE("Active label should fall back to a surviving label",
                           nullptr != m_LabelSetImage->GetActiveLabel() &&
                           1 == m_LabelSetImage->GetActiveLabel()->GetValue());
    CPPUNIT_ASSERT_NO_THROW(m_LabelSetImage->GetActiveLayer());

    // A stale re-selection of the removed value is ignored (tolerated), not
    // fatal, and must not mutate the object (no Modified(), hence no
    // AfterChangeLayerEvent).
    const auto mTimeBefore = m_LabelSetImage->GetMTime();
    CPPUNIT_ASSERT_NO_THROW(m_LabelSetImage->SetActiveLabel(3));
    CPPUNIT_ASSERT_MESSAGE("Ignoring a stale value must not modify the segmentation",
                           mTimeBefore == m_LabelSetImage->GetMTime());
    CPPUNIT_ASSERT_MESSAGE("Active label should be unchanged after ignoring a stale value",
                           nullptr != m_LabelSetImage->GetActiveLabel() &&
                           1 == m_LabelSetImage->GetActiveLabel()->GetValue());
    CPPUNIT_ASSERT_NO_THROW(m_LabelSetImage->GetActiveLayer());
  }

  void TestSetActiveLabel_StaleValueIgnored_ActiveLayerStaysValid()
  {
    // setUp created a single empty group; no label is active (UNLABELED).
    CPPUNIT_ASSERT_MESSAGE("Precondition: no active label expected",
                           nullptr == m_LabelSetImage->GetActiveLabel());

    // Selecting a non-existent value while UNLABELED is ignored, not poisoning.
    CPPUNIT_ASSERT_NO_THROW(m_LabelSetImage->SetActiveLabel(3));
    CPPUNIT_ASSERT_MESSAGE("Active label should remain unset after ignoring a stale value",
                           nullptr == m_LabelSetImage->GetActiveLabel());

    // GetActiveLayer is total here: it falls back to group 0 rather than throwing.
    unsigned int activeLayer = 1;
    CPPUNIT_ASSERT_NO_THROW(activeLayer = m_LabelSetImage->GetActiveLayer());
    CPPUNIT_ASSERT_MESSAGE("GetActiveLayer should fall back to group 0", 0 == activeLayer);
  }

  void TestGetActiveLayer_StaleActiveDuringLabelRemovedEvent_FallsBack()
  {
    mitk::Label::Pointer label1 = mitk::Label::New();
    label1->SetName("Label1");
    label1->SetValue(1);

    mitk::Label::Pointer label2 = mitk::Label::New();
    label2->SetName("Label2");
    label2->SetValue(2);

    m_LabelSetImage->AddLabel(label1, 0);
    m_LabelSetImage->AddGroup({ label2 });
    m_LabelSetImage->SetActiveLabel(2); // active label lives in the group to be removed

    // Observers of LabelRemovedEvent query the active layer while the group of the
    // active label is removed. GetActiveLayer must not throw for them.
    bool observerThrew = false;
    std::string description;
    auto tag = m_LabelSetImage->AddObserver(mitk::LabelRemovedEvent(),
      [this, &observerThrew, &description](const itk::EventObject&)
      {
        try { m_LabelSetImage->GetActiveLayer(); }
        catch (const mitk::Exception &e) { observerThrew = true; description = e.GetDescription(); }
      });

    CPPUNIT_ASSERT_NO_THROW(m_LabelSetImage->RemoveGroup(1));
    m_LabelSetImage->RemoveObserver(tag);
    CPPUNIT_ASSERT_MESSAGE("GetActiveLayer must not throw while the group of the active label is removed: " + description,
                           !observerThrew);
  }

  /** Observers query the segmentation while they handle an event, e.g. for the labels of a group.
   * An exception out of an observer ends RemoveGroup() where it is, so a group that still lists
   * an already removed label at that time would stay behind half removed. */
  void TestRemoveGroup_GroupsQueriedDuringLabelRemovedEvent_AreConsistent()
  {
    m_LabelSetImage->AddLabel(mitk::Label::New(1, "Label1"), 0);
    m_LabelSetImage->AddGroup({ mitk::Label::New(2, "Label2"), mitk::Label::New(3, "Label3") });

    auto tag = m_LabelSetImage->AddObserver(mitk::LabelRemovedEvent(),
      [this](const itk::EventObject&)
      {
        for (mitk::MultiLabelSegmentation::GroupIndexType group = 0; group < m_LabelSetImage->GetNumberOfGroups(); ++group)
          m_LabelSetImage->GetConstLabelsByValue(m_LabelSetImage->GetLabelValuesByGroup(group));
      });

    CPPUNIT_ASSERT_NO_THROW(m_LabelSetImage->RemoveGroup(1));
    m_LabelSetImage->RemoveObserver(tag);

    CPPUNIT_ASSERT_EQUAL(1u, m_LabelSetImage->GetNumberOfGroups());
    CPPUNIT_ASSERT(mitk::MultiLabelSegmentation::LabelValueVectorType({ 1 }) == m_LabelSetImage->GetAllLabelValues());
  }

  void TestRemoveLabels()
  {
    mitk::Image::Pointer image =
      mitk::IOUtil::Load<mitk::Image>(GetTestDataFilePath("Multilabel/LabelSetTestInitializeImage.nrrd"));

    m_LabelSetImage = nullptr;
    m_LabelSetImage = mitk::MultiLabelSegmentation::New();
    m_LabelSetImage->InitializeByLabeledImage(image);

    CPPUNIT_ASSERT_MESSAGE("Image - number of labels is not 6", m_LabelSetImage->GetNumberOfLabels(0) == 5);
    // 2ndMin because of unlabeled pixels = 0
    CPPUNIT_ASSERT_MESSAGE("Wrong MIN value", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValue2ndMin() == 1);
    CPPUNIT_ASSERT_MESSAGE("Wrong MAX value", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 7);

    CPPUNIT_ASSERT_MESSAGE("Label with ID 3 does not exist after initialization",
                           m_LabelSetImage->ExistLabel(3) == true);

    m_LabelSetImage->RemoveLabel(1);
    std::vector<mitk::Label::PixelType> labelsToBeRemoved;
    labelsToBeRemoved.push_back(3);
    labelsToBeRemoved.push_back(7);
    m_LabelSetImage->RemoveLabels(labelsToBeRemoved);

    CPPUNIT_ASSERT_MESSAGE("Wrong number of labels after some have been removed",
                           m_LabelSetImage->GetNumberOfLabels(0) == 2);
    // Values within the image are 0, 1, 3, 5, 6, 7 - New Min / Max value should be 5 / 6
    // 2ndMin because of unlabeled pixels = 0
    CPPUNIT_ASSERT_MESSAGE("Labels with value 1 and 3 were not removed from the image",
                           m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValue2ndMin() == 5);
    CPPUNIT_ASSERT_MESSAGE("Label with value 7 was not removed from the image",
                           m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 6);
  }

  void TestEraseLabels()
  {
    mitk::Image::Pointer image =
      mitk::IOUtil::Load<mitk::Image>(GetTestDataFilePath("Multilabel/LabelSetTestInitializeImage.nrrd"));

    m_LabelSetImage = nullptr;
    m_LabelSetImage = mitk::MultiLabelSegmentation::New();
    m_LabelSetImage->InitializeByLabeledImage(image);

    CPPUNIT_ASSERT_MESSAGE("Image - number of labels is not 6", m_LabelSetImage->GetNumberOfLabels(0) == 5);
    // 2ndMin because of unlabeled pixels = 0
    CPPUNIT_ASSERT_MESSAGE("Wrong MIN value", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValue2ndMin() == 1);
    CPPUNIT_ASSERT_MESSAGE("Wrong MAX value", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 7);

    CPPUNIT_ASSERT_MESSAGE("Label with ID 3 does not exist after initialization",
      m_LabelSetImage->ExistLabel(3) == true);

    m_LabelSetImage->EraseLabel(1);
    std::vector<mitk::Label::PixelType> labelsToBeErased;
    labelsToBeErased.push_back(3);
    labelsToBeErased.push_back(7);
    m_LabelSetImage->EraseLabels(labelsToBeErased);

    CPPUNIT_ASSERT_MESSAGE("Wrong number of labels since none have been removed",
      m_LabelSetImage->GetNumberOfLabels(0) == 5);
    // Values within the image are 0, 1, 3, 5, 6, 7 - New Min / Max value should be 5 / 6
    // 2ndMin because of unlabeled pixels = 0
    CPPUNIT_ASSERT_MESSAGE("Labels with value 1 and 3 were not erased from the image",
      m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValue2ndMin() == 5);
    CPPUNIT_ASSERT_MESSAGE("Label with value 7 was not erased from the image",
      m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 6);
  }

  void TestMergeLabels()
  {
    mitk::Image::Pointer image =
      mitk::IOUtil::Load<mitk::Image>(GetTestDataFilePath("Multilabel/LabelSetTestInitializeImage.nrrd"));

    m_LabelSetImage = nullptr;
    m_LabelSetImage = mitk::MultiLabelSegmentation::New();
    m_LabelSetImage->InitializeByLabeledImage(image);

    CPPUNIT_ASSERT_MESSAGE("Image - number of labels is not 6", m_LabelSetImage->GetNumberOfLabels(0) == 5);
    // 2ndMin because of unlabeled pixels = 0
    CPPUNIT_ASSERT_MESSAGE("Wrong MIN value", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValue2ndMin() == 1);
    CPPUNIT_ASSERT_MESSAGE("Wrong MAX value", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 7);

    CPPUNIT_ASSERT_MESSAGE("Label with ID 6 does not exist after initialization",
      m_LabelSetImage->ExistLabel(6) == true);

    // Merge label 7 with label 6. Result should be that label 7 is not present anymore.
    m_LabelSetImage->MergeLabel(6, 7);
    CPPUNIT_ASSERT_MESSAGE("Label with value 7 was not removed from the image", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 6);

    // Count all pixels with value 6 = 507
    // Count all pixels with value 7 = 823
    // Check if merged label has 507 + 823 = 1330 pixels
    CPPUNIT_ASSERT_MESSAGE("Labels were not correctly merged", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetCountOfMaxValuedVoxels() == 1330);

    CPPUNIT_ASSERT_MESSAGE("Label with ID 3 does not exist after initialization",
      m_LabelSetImage->ExistLabel(3) == true);
    CPPUNIT_ASSERT_MESSAGE("Label with ID 5 does not exist after initialization",
      m_LabelSetImage->ExistLabel(5) == true);

    // Merge labels 5 and 6 with 3. Result should be that labels 5 and 6 are not present anymore.
    std::vector<mitk::Label::PixelType> vectorOfSourcePixelValues{ 5, 6 };
    m_LabelSetImage->MergeLabels(3, vectorOfSourcePixelValues);
    // Values within the image are 0, 1, 3, 5, 6, 7 - New Max value should be 3
    CPPUNIT_ASSERT_MESSAGE("Labels with value 5 and 6 were not removed from the image", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetScalarValueMax() == 3);

    // Count all pixels with value 3 = 1893
    // Count all pixels with value 5 = 2143
    // Count all pixels with value 6 = 1330
    // Check if merged label has 1893 + 2143 + 1330 = 5366 pixels
    CPPUNIT_ASSERT_MESSAGE("Labels were not correctly merged", m_LabelSetImage->GetGroupImage(0)->GetStatistics()->GetCountOfMaxValuedVoxels() == 5366);
  }

  void TestCreateLabelMask()
  {
    mitk::Image::Pointer image =
      mitk::IOUtil::Load<mitk::Image>(GetTestDataFilePath("Multilabel/LabelSetTestInitializeImage.nrrd"));

    m_LabelSetImage = nullptr;
    m_LabelSetImage = mitk::MultiLabelSegmentation::New();
    m_LabelSetImage->InitializeByLabeledImage(image);

    auto labelMask = mitk::CreateLabelMask(m_LabelSetImage,6);

    mitk::AutoCropImageFilter::Pointer cropFilter = mitk::AutoCropImageFilter::New();
    cropFilter->SetInput(labelMask);
    cropFilter->SetBackgroundValue(0);
    cropFilter->SetMarginFactor(1.15);
    cropFilter->Update();
    auto maskImage = cropFilter->GetOutput();

    // Count all pixels with value 6 = 507
    CPPUNIT_ASSERT_MESSAGE("Label mask not correctly created", maskImage->GetStatistics()->GetCountOfMaxValuedVoxels() == 507);
  }

  static mitk::MultiLabelSegmentation::Pointer CreateCenterOfMassTestSegmentation(mitk::TimeStepType timeSteps)
  {
    auto referenceImage = mitk::Image::New();
    unsigned int dimensions[4] = { 96, 128, 52, static_cast<unsigned int>(timeSteps) };
    referenceImage->Initialize(mitk::MakeScalarPixelType<char>(), 1 < timeSteps ? 4 : 3, dimensions);

    mitk::Vector3D spacing;
    mitk::FillVector3D(spacing, 0.5, 2.0, 3.0);
    referenceImage->SetSpacing(spacing);

    mitk::Point3D origin;
    mitk::FillVector3D(origin, 10.0, -20.0, 30.0);
    referenceImage->SetOrigin(origin);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(referenceImage);
    segmentation->AddLabel(mitk::Label::New(5, "Target"), 0);
    segmentation->AddLabel(mitk::Label::New(6, "Other"), 0);

    return segmentation;
  }

  /** Sets all voxels of the inclusive index box [first, last] at the time step to the value. */
  static void PaintBox(mitk::Image* groupImage, mitk::TimeStepType timeStep,
    const std::array<std::size_t, 3>& first, const std::array<std::size_t, 3>& last, mitk::Label::PixelType value)
  {
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      auto* pixels = static_cast<mitk::Label::PixelType*>(accessor.GetData());

      const std::size_t sizeX = groupImage->GetDimension(0);
      const std::size_t sizeY = groupImage->GetDimension(1);
      const std::size_t sizeZ = groupImage->GetDimension(2);

      for (auto z = first[2]; z <= last[2]; ++z)
      {
        for (auto y = first[1]; y <= last[1]; ++y)
        {
          for (auto x = first[0]; x <= last[0]; ++x)
            pixels[((timeStep * sizeZ + z) * sizeY + y) * sizeX + x] = value;
        }
      }
    }

    groupImage->Modified();
  }

  /** Converts without BaseGeometry::IndexToWorld() to check it independently. Assumes no rotation. */
  static mitk::Point3D IndexToWorld(const mitk::BaseGeometry* geometry, const mitk::Point3D& index)
  {
    const auto origin = geometry->GetOrigin();
    const auto spacing = geometry->GetSpacing();

    mitk::Point3D world;
    for (unsigned int i = 0; i < 3; ++i)
      world[i] = origin[i] + spacing[i] * index[i];

    return world;
  }

  void TestUpdateCenterOfMass()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    auto* groupImage = segmentation->GetGroupImage(0);

    // Two boxes of different size far apart in z, so that the sums of several chunks are combined.
    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);  // 2000 voxels around (14.5, 24.5, 14.5)
    PaintBox(groupImage, 0, { 60, 20, 35 }, { 69, 29, 44 }, 5); // 1000 voxels around (64.5, 24.5, 39.5)
    PaintBox(groupImage, 0, { 80, 100, 0 }, { 95, 127, 51 }, 6);

    segmentation->UpdateCenterOfMass(5, 0);

    mitk::Point3D expectedIndex;
    mitk::FillVector3D(expectedIndex, (2000 * 14.5 + 1000 * 64.5) / 3000, 24.5, (2000 * 14.5 + 1000 * 39.5) / 3000);

    const auto label = segmentation->GetLabel(5);
    CPPUNIT_ASSERT_MESSAGE("Wrong center of mass index",
      mitk::Equal(label->GetCenterOfMassIndex(), expectedIndex, mitk::eps, true));
    CPPUNIT_ASSERT_MESSAGE("Wrong center of mass coordinates",
      mitk::Equal(label->GetCenterOfMassCoordinates(), IndexToWorld(segmentation->GetGeometry(), expectedIndex), mitk::eps, true));
  }

  void TestUpdateCenterOfMass_ReusedUntilGroupImageChanges()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    auto* groupImage = segmentation->GetGroupImage(0);
    const auto label = segmentation->GetLabel(5);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);
    segmentation->UpdateCenterOfMass(5, 0);
    const auto centerOfMassMTime = label->GetCenterOfMassMTime();

    segmentation->UpdateCenterOfMass(5, 0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Center of mass was recomputed although the group image did not change",
      centerOfMassMTime, label->GetCenterOfMassMTime());

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 0);
    PaintBox(groupImage, 0, { 60, 20, 35 }, { 69, 29, 44 }, 5);
    segmentation->UpdateCenterOfMass(5, 0);

    mitk::Point3D expectedIndex;
    mitk::FillVector3D(expectedIndex, 64.5, 24.5, 39.5);
    CPPUNIT_ASSERT_MESSAGE("Center of mass was not recomputed after the group image changed",
      mitk::Equal(label->GetCenterOfMassIndex(), expectedIndex, mitk::eps, true));
  }

  void TestUpdateCenterOfMass_EmptyLabel_ResetsCenter()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    auto* groupImage = segmentation->GetGroupImage(0);
    const auto label = segmentation->GetLabel(5);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);
    segmentation->UpdateCenterOfMass(5, 0);
    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 0);
    segmentation->UpdateCenterOfMass(5, 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Center of mass of an empty label was not reset",
      itk::ModifiedTimeType(0), label->GetCenterOfMassMTime());
  }

  void TestUpdateCenterOfMass_Dynamic()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(2);
    auto* groupImage = segmentation->GetGroupImage(0);
    const auto label = segmentation->GetLabel(5);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);
    PaintBox(groupImage, 1, { 60, 20, 35 }, { 69, 29, 44 }, 5);

    mitk::Point3D expectedIndex0;
    mitk::FillVector3D(expectedIndex0, 14.5, 24.5, 14.5);
    mitk::Point3D expectedIndex1;
    mitk::FillVector3D(expectedIndex1, 64.5, 24.5, 39.5);

    segmentation->UpdateCenterOfMass(5, 0);
    CPPUNIT_ASSERT_MESSAGE("Wrong center of mass index at time step 0",
      mitk::Equal(label->GetCenterOfMassIndex(), expectedIndex0, mitk::eps, true));

    segmentation->UpdateCenterOfMass(5, 1);
    CPPUNIT_ASSERT_MESSAGE("Wrong center of mass index at time step 1",
      mitk::Equal(label->GetCenterOfMassIndex(), expectedIndex1, mitk::eps, true));
    CPPUNIT_ASSERT_MESSAGE("Wrong center of mass coordinates at time step 1",
      mitk::Equal(label->GetCenterOfMassCoordinates(), IndexToWorld(segmentation->GetGeometry(1), expectedIndex1), mitk::eps, true));

    segmentation->UpdateCenterOfMass(5, 0);
    CPPUNIT_ASSERT_MESSAGE("Center of mass of time step 1 was reused for time step 0",
      mitk::Equal(label->GetCenterOfMassIndex(), expectedIndex0, mitk::eps, true));

    CPPUNIT_ASSERT_THROW(segmentation->UpdateCenterOfMass(5, 2), mitk::Exception);
  }

  void TestMeasureLabels()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(2);
    auto* groupImage = segmentation->GetGroupImage(0);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);  // 2000 voxels around (14.5, 24.5, 14.5)
    PaintBox(groupImage, 0, { 60, 20, 35 }, { 69, 29, 44 }, 6); // 1000 voxels around (64.5, 24.5, 39.5)
    PaintBox(groupImage, 0, { 1, 1, 1 }, { 1, 1, 1 }, 7);       // a value without a label
    PaintBox(groupImage, 1, { 95, 127, 51 }, { 95, 127, 51 }, 5);

    const auto first = segmentation->MeasureLabels(0, 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Only labels with pixels are measured", std::size_t(2), first.size());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t(2000), first.at(5).VoxelCount);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t(1000), first.at(6).VoxelCount);

    mitk::Point3D expected;
    mitk::FillVector3D(expected, 14.5, 24.5, 14.5);
    CPPUNIT_ASSERT_MESSAGE("Wrong centroid of label 5", mitk::Equal(first.at(5).CentroidIndex, expected, mitk::eps, true));
    mitk::FillVector3D(expected, 64.5, 24.5, 39.5);
    CPPUNIT_ASSERT_MESSAGE("Wrong centroid of label 6", mitk::Equal(first.at(6).CentroidIndex, expected, mitk::eps, true));

    const auto second = segmentation->MeasureLabels(0, 1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong labels at time step 1", std::size_t(1), second.size());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t(1), second.at(5).VoxelCount);
    mitk::FillVector3D(expected, 95.0, 127.0, 51.0);
    CPPUNIT_ASSERT_MESSAGE("Wrong centroid of the last voxel", mitk::Equal(second.at(5).CentroidIndex, expected, mitk::eps, true));

    CPPUNIT_ASSERT_THROW(segmentation->MeasureLabels(0, 2), mitk::Exception);
    CPPUNIT_ASSERT_THROW(segmentation->MeasureLabels(1, 0), mitk::Exception);

    mitk::ImageWriteAccessor writer(groupImage);
    CPPUNIT_ASSERT_THROW(segmentation->MeasureLabels(0, 0), mitk::MemoryIsLockedException);
  }

  void TestGetVoxelVolume()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(2);
    PaintBox(segmentation->GetGroupImage(0), 0, { 10, 20, 5 }, { 19, 29, 24 }, 5); // 2000 voxels

    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, segmentation->GetVoxelVolume(0), mitk::eps);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, segmentation->GetVoxelVolume(1), mitk::eps);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(6000.0,
      static_cast<double>(segmentation->MeasureLabels(0, 0).at(5).VoxelCount) * segmentation->GetVoxelVolume(0), mitk::eps);

    CPPUNIT_ASSERT_THROW(segmentation->GetVoxelVolume(2), mitk::Exception);
  }

  void TestEraseLabel_Dynamic()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(2);
    auto* groupImage = segmentation->GetGroupImage(0);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);
    PaintBox(groupImage, 1, { 60, 20, 35 }, { 69, 29, 44 }, 5);
    PaintBox(groupImage, 1, { 1, 1, 1 }, { 1, 1, 1 }, 6);

    segmentation->EraseLabel(5);

    CPPUNIT_ASSERT_MESSAGE("Label was not erased at time step 0", segmentation->IsEmpty(5, 0));
    CPPUNIT_ASSERT_MESSAGE("Label was not erased at time step 1", segmentation->IsEmpty(5, 1));
    CPPUNIT_ASSERT_MESSAGE("Another label was erased", !segmentation->IsEmpty(6, 1));
  }

  void TestIsEmpty()
  {
    // 128 * 128 * 100 voxels per time step, so that the scan is split into a block of 2^20 voxels and a shorter one.
    auto referenceImage = mitk::Image::New();
    unsigned int dimensions[4] = { 128, 128, 100, 2 };
    referenceImage->Initialize(mitk::MakeScalarPixelType<char>(), 4, dimensions);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(referenceImage);
    segmentation->AddLabel(mitk::Label::New(5, "Target"), 0);
    auto* groupImage = segmentation->GetGroupImage(0);

    CPPUNIT_ASSERT_MESSAGE("Label without pixels is not empty", segmentation->IsEmpty(5, 0));
    CPPUNIT_ASSERT_MESSAGE("Label without pixels is not empty at time step 1", segmentation->IsEmpty(5, 1));

    // The last voxel of the first block, the first voxel of the second block, and the last voxel of the time step.
    const std::array<std::array<std::size_t, 3>, 3> voxels = { { { 127, 127, 63 }, { 0, 0, 64 }, { 127, 127, 99 } } };

    for (const auto& voxel : voxels)
    {
      PaintBox(groupImage, 1, voxel, voxel, 5);

      CPPUNIT_ASSERT_MESSAGE("Label is not empty at time step 0 although only time step 1 was painted", segmentation->IsEmpty(5, 0));
      CPPUNIT_ASSERT_MESSAGE("Label with a pixel is empty", !segmentation->IsEmpty(5, 1));
      CPPUNIT_ASSERT_MESSAGE("Label overload disagrees with the value overload", !segmentation->IsEmpty(segmentation->GetLabel(5), 1));

      PaintBox(groupImage, 1, voxel, voxel, mitk::MultiLabelSegmentation::UNLABELED_VALUE);
    }

    CPPUNIT_ASSERT_THROW(segmentation->IsEmpty(5, 2), mitk::Exception);
  }

  void TestIsEmpty_Static()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    PaintBox(segmentation->GetGroupImage(0), 0, { 1, 1, 1 }, { 1, 1, 1 }, 5);

    CPPUNIT_ASSERT_MESSAGE("Static segmentation was not checked for a later time step", !segmentation->IsEmpty(5, 3));
  }

  static std::size_t CountVoxels(const mitk::Image* groupImage, mitk::TimeStepType timeStep, mitk::Label::PixelType value)
  {
    mitk::ImageReadAccessor accessor(groupImage, groupImage->GetVolumeData(timeStep));
    const auto* pixels = static_cast<const mitk::Label::PixelType*>(accessor.GetData());
    const std::size_t numPixels = std::size_t(1) * groupImage->GetDimension(0) * groupImage->GetDimension(1) * groupImage->GetDimension(2);

    return static_cast<std::size_t>(std::count(pixels, pixels + numPixels, value));
  }

  void TestSplitLabelIntoConnectedComponents()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    auto* groupImage = segmentation->GetGroupImage(0);
    const auto label = segmentation->GetLabel(5);
    label->SetTrackingID("Nodule");
    label->SetTrackingUID("1.2.3");

    // In raster order the smallest component comes first and the largest last, so the result order comes from sorting.
    PaintBox(groupImage, 0, { 90, 5, 0 }, { 90, 5, 0 }, 5);
    PaintBox(groupImage, 0, { 60, 20, 10 }, { 69, 29, 19 }, 5);
    PaintBox(groupImage, 0, { 10, 20, 25 }, { 19, 29, 44 }, 5);
    PaintBox(groupImage, 0, { 70, 20, 10 }, { 75, 29, 19 }, 6); // Touches the medium component, but belongs to another label.

    const auto result = mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,5, 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong number of instances", std::size_t(3), result.size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The split label does not come first", mitk::Label::PixelType(5), result[0]);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label does not keep the largest component", std::size_t(2000), CountVoxels(groupImage, 0, 5));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong second instance", std::size_t(1000), CountVoxels(groupImage, 0, result[1]));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong third instance", std::size_t(1), CountVoxels(groupImage, 0, result[2]));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Another label was changed", std::size_t(600), CountVoxels(groupImage, 0, 6));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Instances were not added", 4u, segmentation->GetNumberOfLabels(0));
    CPPUNIT_ASSERT_MESSAGE("The label lost its tracking ID", label->HasTrackingID() && label->HasTrackingUID());

    for (std::size_t i = 1; i < result.size(); ++i)
    {
      const auto instance = segmentation->GetLabel(result[i]);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Instance is in another group", mitk::MultiLabelSegmentation::GroupIndexType(0), segmentation->GetGroupIndexOfLabel(result[i]));
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Instance has another name", label->GetName(), instance->GetName());
      CPPUNIT_ASSERT_MESSAGE("Instance has another color", label->GetColor() == instance->GetColor());
      CPPUNIT_ASSERT_MESSAGE("Instance kept the tracking ID of the label", !instance->HasTrackingID() && !instance->HasTrackingUID());
    }
  }

  void TestSplitLabelIntoConnectedComponents_SingleComponent()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    auto* groupImage = segmentation->GetGroupImage(0);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);
    PaintBox(groupImage, 0, { 20, 30, 25 }, { 20, 30, 25 }, 5); // Touches the box at a corner only.

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A label connected at a corner was split",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 5 }), mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,5, 0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("An empty label was split",
      mitk::MultiLabelSegmentation::LabelValueVectorType({ 6 }), mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,6, 0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Labels were added", 2u, segmentation->GetNumberOfLabels(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label content changed", std::size_t(2001), CountVoxels(groupImage, 0, 5));
    CPPUNIT_ASSERT_THROW(mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,7, 0), mitk::Exception);
  }

  void TestSplitLabelIntoConnectedComponents_Dynamic()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(2);
    auto* groupImage = segmentation->GetGroupImage(0);

    for (mitk::TimeStepType timeStep = 0; timeStep < 2; ++timeStep)
    {
      PaintBox(groupImage, timeStep, { 10, 20, 5 }, { 19, 29, 24 }, 5);
      PaintBox(groupImage, timeStep, { 60, 20, 35 }, { 69, 29, 44 }, 5);
    }

    const auto result = mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,5, 1);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong number of instances", std::size_t(2), result.size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Time step 0 was split", std::size_t(3000), CountVoxels(groupImage, 0, 5));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Instance has content at time step 0", std::size_t(0), CountVoxels(groupImage, 0, result[1]));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label does not keep the largest component", std::size_t(2000), CountVoxels(groupImage, 1, 5));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong instance at time step 1", std::size_t(1000), CountVoxels(groupImage, 1, result[1]));
    CPPUNIT_ASSERT_THROW(mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,5, 2), mitk::Exception);
  }

  void TestSplitLabelIntoConnectedComponents_Static()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    auto* groupImage = segmentation->GetGroupImage(0);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 5);
    PaintBox(groupImage, 0, { 60, 20, 35 }, { 69, 29, 44 }, 5);

    // As for an image of several time steps, which the single time step serves.
    const auto result = mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,5, 3);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong number of instances", std::size_t(2), result.size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label does not keep the largest component", std::size_t(2000), CountVoxels(groupImage, 0, 5));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong instance", std::size_t(1000), CountVoxels(groupImage, 0, result[1]));
  }

  void TestSplitLabelIntoConnectedComponents_OtherGroup()
  {
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    const auto group = segmentation->AddGroup();
    segmentation->AddLabel(mitk::Label::New(7, "Second group"), group);
    auto* groupImage = segmentation->GetGroupImage(group);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, 7);
    PaintBox(groupImage, 0, { 60, 20, 35 }, { 69, 29, 44 }, 7);

    const auto result = mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,7, 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong number of instances", std::size_t(2), result.size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Instance is in another group", group, segmentation->GetGroupIndexOfLabel(result[1]));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label does not keep the largest component", std::size_t(2000), CountVoxels(groupImage, 0, 7));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong instance", std::size_t(1000), CountVoxels(groupImage, 0, result[1]));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The first group was changed", std::size_t(0), CountVoxels(segmentation->GetGroupImage(0), 0, result[1]));
  }

  void TestSplitLabelIntoConnectedComponents_HighestLabelValue()
  {
    // As a segmentation converted from a 16 bit mask whose foreground is the highest value.
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    segmentation->AddLabel(mitk::Label::New(mitk::Label::MAX_LABEL_VALUE, "Highest"), 0);
    auto* groupImage = segmentation->GetGroupImage(0);

    PaintBox(groupImage, 0, { 10, 20, 5 }, { 19, 29, 24 }, mitk::Label::MAX_LABEL_VALUE);
    PaintBox(groupImage, 0, { 60, 20, 35 }, { 69, 29, 44 }, mitk::Label::MAX_LABEL_VALUE);

    const auto result = mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(segmentation,mitk::Label::MAX_LABEL_VALUE, 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Wrong number of instances", std::size_t(2), result.size());
    CPPUNIT_ASSERT_MESSAGE("The instance got the unlabeled value", mitk::MultiLabelSegmentation::UNLABELED_VALUE != result[1]);
    CPPUNIT_ASSERT_MESSAGE("A label with the unlabeled value exists", !segmentation->ExistLabel(mitk::MultiLabelSegmentation::UNLABELED_VALUE));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label does not keep the largest component", std::size_t(2000), CountVoxels(groupImage, 0, mitk::Label::MAX_LABEL_VALUE));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Voxels of the instance were lost", std::size_t(1000), CountVoxels(groupImage, 0, result[1]));
  }

  void TestGetUnusedLabelValue_AfterHighestLabelValue()
  {
    // Labels 5 and 6, and the highest value.
    auto segmentation = CreateCenterOfMassTestSegmentation(1);
    segmentation->AddLabel(mitk::Label::New(mitk::Label::MAX_LABEL_VALUE, "Highest"), 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The value after the highest one wrapped to an unusable value",
      mitk::MultiLabelSegmentation::LabelValueType(1), segmentation->GetUnusedLabelValue());

    segmentation->AddLabel(mitk::Label::New(1, "One"), 0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The lowest unused value was not found",
      mitk::MultiLabelSegmentation::LabelValueType(2), segmentation->GetUnusedLabelValue());
  }

  void TestSuggestNewLabelColor_FirstColorIsFirstPaletteColor()
  {
    double paletteColor[3];
    mitk::LookupTable::GetMultiLabelColor(0, paletteColor);

    const auto color = mitk::LabelSetImageHelper::SuggestNewLabelColor({});

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Red differs from the first palette color", paletteColor[0], color.GetRed(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Green differs from the first palette color", paletteColor[1], color.GetGreen(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Blue differs from the first palette color", paletteColor[2], color.GetBlue(), 1e-6);
  }

  void TestSuggestNewLabelColor_KeepsAwayFromPreviewColor()
  {
    const auto toLab = [](const mitk::Color& color) {
      const double rgb[3] = { color.GetRed(), color.GetGreen(), color.GetBlue() };
      std::array<double, 3> lab{};
      vtkMath::RGBToLab(rgb, lab.data());
      return lab;
    };

    const auto previewLab = toLab(mitk::LabelSetImageHelper::GetPreviewColor());
    std::vector<mitk::Color> usedColors;

    // As many colors as the palette holds, which once included a green next to the preview color.
    for (int i = 0; i < mitk::LookupTable::GetMultiLabelColorCount(); ++i)
    {
      const auto color = mitk::LabelSetImageHelper::SuggestNewLabelColor(usedColors);
      const auto lab = toLab(color);
      const auto distance = std::sqrt(std::pow(lab[0] - previewLab[0], 2) + std::pow(lab[1] - previewLab[1], 2) + std::pow(lab[2] - previewLab[2], 2));

      CPPUNIT_ASSERT_MESSAGE("Color " + std::to_string(i) + " looks like the preview color", distance > 20.0);
      usedColors.push_back(color);
    }
  }

  /** Group 0 holds the class "Liver" with the values 5 (red, coded) and 3 (green, coded differently),
   * group 1 a "Liver" of its own. */
  static mitk::MultiLabelSegmentation::Pointer CreateLabelClassTestSegmentation()
  {
    auto referenceImage = mitk::Image::New();
    unsigned int dimensions[3] = { 4, 4, 4 };
    referenceImage->Initialize(mitk::MakeScalarPixelType<char>(), 3, dimensions);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(referenceImage);
    segmentation->AddGroup();

    auto red = mitk::Label::New(5, "Liver");
    red->SetColor(mitk::MakeColor(1.0f, 0.0f, 0.0f));
    red->SetSegmentedPropertyType(mitk::DICOMCodeSequenceWithModifiers("10200004", "SCT", "Liver"));
    segmentation->AddLabel(red, 0);

    auto green = mitk::Label::New(3, "Liver");
    green->SetColor(mitk::MakeColor(0.0f, 1.0f, 0.0f));
    green->SetSegmentedPropertyType(mitk::DICOMCodeSequenceWithModifiers("1", "TEST", "Other"));
    segmentation->AddLabel(green, 0);

    auto otherGroup = mitk::Label::New(9, "Liver");
    otherGroup->SetColor(mitk::MakeColor(0.0f, 0.0f, 1.0f));
    segmentation->AddLabel(otherGroup, 1);

    return segmentation;
  }

  void TestApplyLabelClassProperties_JoinsClassLikeItsLowestValue()
  {
    auto segmentation = CreateLabelClassTestSegmentation();

    auto label = mitk::Label::New(7, "Liver");
    label->SetColor(mitk::MakeColor(1.0f, 1.0f, 0.0f));
    label->SetVisible(false);
    label->SetDescription("Own description");
    label->SetSegmentedPropertyCategory(mitk::DICOMCodeSequence("2", "TEST", "Stale category"));

    CPPUNIT_ASSERT_MESSAGE("The label did not join the class.",
      mitk::LabelSetImageHelper::ApplyLabelClassProperties(label, segmentation, 0));

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The color is not the one of the lowest value.", 1.0, label->GetColor().GetGreen(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, label->GetColor().GetRed(), 1e-6);
    CPPUNIT_ASSERT_MESSAGE("The type code is not the one of the lowest value.",
      label->GetSegmentedPropertyType().has_value() && "1" == label->GetSegmentedPropertyType()->GetValue());
    CPPUNIT_ASSERT_MESSAGE("A code the class does not have survived.", !label->GetSegmentedPropertyCategory().has_value());
    CPPUNIT_ASSERT_MESSAGE("The visibility was taken from the class.", !label->GetVisible());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The description was taken from the class.", std::string("Own description"), label->GetDescription());
  }

  void TestApplyLabelClassProperties_NoOtherMemberInGroup_KeepsLabel()
  {
    auto segmentation = CreateLabelClassTestSegmentation();

    auto unknownClass = mitk::Label::New(7, "Spleen");
    unknownClass->SetColor(mitk::MakeColor(1.0f, 1.0f, 0.0f));
    CPPUNIT_ASSERT(!mitk::LabelSetImageHelper::ApplyLabelClassProperties(unknownClass, segmentation, 0));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(1.0, unknownClass->GetColor().GetRed(), 1e-6);

    // Renamed together, the members of group 0 do not count. Group 1 has a class of that name, but
    // classes do not reach beyond their group.
    auto renamed = segmentation->GetLabel(3);
    CPPUNIT_ASSERT(!mitk::LabelSetImageHelper::ApplyLabelClassProperties(renamed, segmentation, 0, { 3, 5 }));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(1.0, renamed->GetColor().GetGreen(), 1e-6);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLabelSetImage)
