/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkImageStatisticsDataGenerator.h>
#include <QApplication>
#include <QEventLoop>
#include <QSemaphore>
#include <QThreadPool>
#include <QTimer>
#include <mitkStandaloneDataStorage.h>
#include <mitkImage.h>
#include <mitkPlanarFigure.h>
#include <mitkIOUtil.h>

#include <mitkStatisticsToImageRelationRule.h>
#include <mitkStatisticsToMaskRelationRule.h>
#include <mitkImageStatisticsContainerManager.h>
#include <mitkNodePredicateDataType.h>
#include <mitkProperties.h>

#include <QmitkImageStatisticsCalculationRunnable.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

class TestQmitkImageStatisticsDataGenerator : public QmitkImageStatisticsDataGenerator
{
public:
  TestQmitkImageStatisticsDataGenerator(mitk::DataStorage::Pointer storage, QObject* parent = nullptr) : QmitkImageStatisticsDataGenerator(storage, parent)
  {
    connect(this, &QmitkDataGeneratorBase::NewDataAvailable, this, &TestQmitkImageStatisticsDataGenerator::NewDataAvailableEmited);
    connect(this, &QmitkDataGeneratorBase::DataGenerationStarted, this, &TestQmitkImageStatisticsDataGenerator::DataGenerationStartedEmited);
    connect(this, &QmitkDataGeneratorBase::GenerationFinished, this, &TestQmitkImageStatisticsDataGenerator::GenerationFinishedEmited);
    connect(this, &QmitkDataGeneratorBase::JobError, this, &TestQmitkImageStatisticsDataGenerator::JobErrorEmited);
  };

  mutable std::vector<mitk::DataStorage::SetOfObjects::ConstPointer> m_NewDataAvailable;
  void NewDataAvailableEmited(mitk::DataStorage::SetOfObjects::ConstPointer data) const
  {
    m_NewDataAvailable.emplace_back(data);
  };

  mutable int m_DataGenerationStartedEmited = 0;
  void DataGenerationStartedEmited(const mitk::DataNode* /*imageNode*/, const mitk::DataNode* /*roiNode*/, const QmitkDataGenerationJobBase* /*job*/) const
  {
    m_DataGenerationStartedEmited++;
  }

  mutable int m_GenerationFinishedEmited = 0;
  void GenerationFinishedEmited() const
  {
    m_GenerationFinishedEmited++;
    QCoreApplication::instance()->quit();
  }

  mutable std::vector<QString> m_JobErrorEmited_error;
  void JobErrorEmited(QString error, const QmitkDataGenerationJobBase* /*failedJob*/) const
  {
    m_JobErrorEmited_error.emplace_back(error);
  }

};

class QmitkImageStatisticsDataGeneratorTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkImageStatisticsDataGeneratorTestSuite);
  MITK_TEST(GetterSetterTest);
  MITK_TEST(NullTest);
  MITK_TEST(OneImageTest);
  MITK_TEST(MultiImageTest);
  MITK_TEST(ImageAndROITest);
  MITK_TEST(ImageAndMultiROITest);
  MITK_TEST(MultiMultiTest);
  MITK_TEST(InputChangedTest);
  MITK_TEST(SettingsChangedTest);
  MITK_TEST(DataStorageModificationTest);
  MITK_TEST(SourceRemovalTest);
  MITK_TEST(SourceRemovalDuringJobTest);
  MITK_TEST(ChangesAreCollectedTest);
  MITK_TEST(EditDuringJobTest);
  MITK_TEST(DataChangeDuringJobTest);
  MITK_TEST(FailedJobTest);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::DataNode::Pointer m_ImageNode1;
  mitk::DataNode::Pointer m_ImageNode2;
  mitk::DataNode::Pointer m_MaskImageNode;
  mitk::DataNode::Pointer m_PFNode;
  mitk::Image::Pointer m_Image1;
  mitk::Image::Pointer m_Image2;
  mitk::MultiLabelSegmentation::Pointer m_Mask;
  mitk::PlanarFigure::Pointer m_PF;

  QCoreApplication* m_TestApp;

public:
  void setUp() override
  {
    m_DataStorage = mitk::StandaloneDataStorage::New();

    m_ImageNode1 = mitk::DataNode::New();
    m_ImageNode1->SetName("Image_1");
    auto pic3DCroppedFile = this->GetTestDataFilePath("ImageStatisticsTestData/Pic3D_cropped.nrrd");
    m_Image1 = mitk::IOUtil::Load<mitk::Image>(pic3DCroppedFile);
    CPPUNIT_ASSERT_MESSAGE("Failed loading Pic3D_cropped", m_Image1.IsNotNull());
    m_ImageNode1->SetData(m_Image1);
    m_DataStorage->Add(m_ImageNode1);

    m_ImageNode2 = mitk::DataNode::New();
    m_ImageNode2->SetName("Image_2");
    m_Image2 = mitk::IOUtil::Load<mitk::Image>(pic3DCroppedFile);
    CPPUNIT_ASSERT_MESSAGE("Failed loading Pic3D_cropped", m_Image2.IsNotNull());
    m_ImageNode2->SetData(m_Image2);
    m_DataStorage->Add(m_ImageNode2);

    m_MaskImageNode = mitk::DataNode::New();
    m_MaskImageNode->SetName("Mask");
    auto pic3DCroppedBinMaskFile = this->GetTestDataFilePath("ImageStatisticsTestData/Pic3D_croppedBinMask.nrrd");
    m_Mask = mitk::IOUtil::Load<mitk::MultiLabelSegmentation>(pic3DCroppedBinMaskFile);
    CPPUNIT_ASSERT_MESSAGE("Failed loading Pic3D binary mask", m_Mask.IsNotNull());
    m_MaskImageNode->SetData(m_Mask);
    m_DataStorage->Add(m_MaskImageNode);

    m_PFNode = mitk::DataNode::New();
    m_PFNode->SetName("PF");
    auto pic3DCroppedPlanarFigureFile = this->GetTestDataFilePath("ImageStatisticsTestData/Pic3D_croppedPF.pf");
    m_PF = mitk::IOUtil::Load<mitk::PlanarFigure>(pic3DCroppedPlanarFigureFile);
    CPPUNIT_ASSERT_MESSAGE("Failed loading Pic3D planar figure", m_PF.IsNotNull());
    m_PFNode->SetData(m_PF);
    m_DataStorage->Add(m_PFNode);

    static int argc = 0;
    char** argv = nullptr;
    m_TestApp = new QCoreApplication(argc, argv);
  }

  void tearDown() override
  {
    delete m_TestApp;
  }


  /** Runs the event loop longer than the generator waits for changes to settle (250 ms), so a generation it wrongly starts shows. */
  void ProcessEventsBeyondRecheck()
  {
    QEventLoop loop;
    QTimer::singleShot(500, &loop, &QEventLoop::quit);
    loop.exec();
  }

  bool CheckResultNode(const std::vector<mitk::DataNode::Pointer> resultNodes, const mitk::DataNode* imageNode, const mitk::DataNode* roiNode, unsigned int histBin = 100, bool noZero = false)
  {
    for (auto& resultNode : resultNodes)
    {
      bool result = false;

      if (resultNode && resultNode->GetData() && imageNode && imageNode->GetData())
      {
        auto imageRule = mitk::StatisticsToImageRelationRule::New();
        result = !imageRule->GetRelationUIDs(resultNode, imageNode).empty();

        if (roiNode)
        {
          auto maskRule = mitk::StatisticsToMaskRelationRule::New();
          result = result && !maskRule->GetRelationUIDs(resultNode, roiNode).empty();
        }

        auto prop = resultNode->GetData()->GetProperty(mitk::STATS_HISTOGRAM_BIN_PROPERTY_NAME.c_str());
        auto binProp = dynamic_cast<const mitk::UIntProperty*>(prop.GetPointer());
        result = result && binProp->GetValue() == histBin;

        prop = resultNode->GetData()->GetProperty(mitk::STATS_IGNORE_ZERO_VOXEL_PROPERTY_NAME.c_str());
        auto zeroProp = dynamic_cast<const mitk::BoolProperty*>(prop.GetPointer());
        result = result && zeroProp->GetValue() == noZero;
      }

      if (result)
      { //node was in the result set
        return true;
      }

    }

    return false;
  }

  void NullTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(nullptr);

    generator.Generate();
    CPPUNIT_ASSERT_EQUAL(0, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(0, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(generator.m_NewDataAvailable.empty());

    generator.SetDataStorage(m_DataStorage);
    generator.Generate();
    CPPUNIT_ASSERT_EQUAL(0, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(0, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(generator.m_NewDataAvailable.empty());
  }

  void GetterSetterTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(nullptr);
    CPPUNIT_ASSERT(nullptr == generator.GetDataStorage());
    generator.SetDataStorage(m_DataStorage);
    CPPUNIT_ASSERT(m_DataStorage == generator.GetDataStorage());

    TestQmitkImageStatisticsDataGenerator generator2(m_DataStorage);
    CPPUNIT_ASSERT(m_DataStorage == generator.GetDataStorage());

    CPPUNIT_ASSERT_EQUAL(100u, generator.GetHistogramNBins());
    CPPUNIT_ASSERT_EQUAL(false, generator.GetIgnoreZeroValueVoxel());
    CPPUNIT_ASSERT_EQUAL(false, generator.GetAutoUpdate());

    generator.SetHistogramNBins(3);
    CPPUNIT_ASSERT_EQUAL(3u, generator.GetHistogramNBins());
    CPPUNIT_ASSERT_EQUAL(false, generator.GetIgnoreZeroValueVoxel());
    CPPUNIT_ASSERT_EQUAL(false, generator.GetAutoUpdate());

    generator.SetIgnoreZeroValueVoxel(true);
    CPPUNIT_ASSERT_EQUAL(3u, generator.GetHistogramNBins());
    CPPUNIT_ASSERT_EQUAL(true, generator.GetIgnoreZeroValueVoxel());
    CPPUNIT_ASSERT_EQUAL(false, generator.GetAutoUpdate());

    generator.SetAutoUpdate(true);
    CPPUNIT_ASSERT_EQUAL(3u, generator.GetHistogramNBins());
    CPPUNIT_ASSERT_EQUAL(true, generator.GetIgnoreZeroValueVoxel());
    CPPUNIT_ASSERT_EQUAL(true, generator.GetAutoUpdate());
  }

  void OneImageTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes { m_ImageNode1 };

    generator.SetImageNodes(imageNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable.front()->front() }, m_ImageNode1, nullptr));

    CPPUNIT_ASSERT_MESSAGE("Error: Rerun has generated new data.", generator.Generate());
  }

  void MultiImageTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes { m_ImageNode1, m_ImageNode2 };

    generator.SetImageNodes(imageNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(2u == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front() }, m_ImageNode1, nullptr));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front() }, m_ImageNode2, nullptr));

    CPPUNIT_ASSERT_MESSAGE("Error: Rerun has generated new data.", generator.Generate());
  }

  void ImageAndROITest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes { m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes { m_MaskImageNode };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front() }, m_ImageNode1, m_MaskImageNode));

    CPPUNIT_ASSERT_MESSAGE("Error: Rerun has generated new data.", generator.Generate());

    roiNodes = { m_PFNode };

    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(2, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(2 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[1]->front() }, m_ImageNode1, m_PFNode));

    CPPUNIT_ASSERT_MESSAGE("Error: Rerun has generated new data.", generator.Generate());
  }

  void ImageAndMultiROITest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_PFNode, m_MaskImageNode, nullptr };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(3, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(3 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(), generator.m_NewDataAvailable[2]->front()}, m_ImageNode1, m_PFNode));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(), generator.m_NewDataAvailable[2]->front() }, m_ImageNode1, m_MaskImageNode));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(), generator.m_NewDataAvailable[2]->front() }, m_ImageNode1, nullptr));

    CPPUNIT_ASSERT_MESSAGE("Error: Rerun has generated new data.", generator.Generate());
  }

  void MultiMultiTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1, m_ImageNode2 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_PFNode, m_MaskImageNode, nullptr };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(6, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(6 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(),
                                     generator.m_NewDataAvailable[2]->front(), generator.m_NewDataAvailable[3]->front(),
                                     generator.m_NewDataAvailable[4]->front(), generator.m_NewDataAvailable[5]->front() }, m_ImageNode1, m_PFNode));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(),
                                     generator.m_NewDataAvailable[2]->front(), generator.m_NewDataAvailable[3]->front(),
                                     generator.m_NewDataAvailable[4]->front(), generator.m_NewDataAvailable[5]->front() }, m_ImageNode1, m_MaskImageNode));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(),
                                     generator.m_NewDataAvailable[2]->front(), generator.m_NewDataAvailable[3]->front(),
                                     generator.m_NewDataAvailable[4]->front(), generator.m_NewDataAvailable[5]->front() }, m_ImageNode1, nullptr));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(),
                                     generator.m_NewDataAvailable[2]->front(), generator.m_NewDataAvailable[3]->front(),
                                     generator.m_NewDataAvailable[4]->front(), generator.m_NewDataAvailable[5]->front() }, m_ImageNode2, m_PFNode));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(),
                                     generator.m_NewDataAvailable[2]->front(), generator.m_NewDataAvailable[3]->front(),
                                     generator.m_NewDataAvailable[4]->front(), generator.m_NewDataAvailable[5]->front() }, m_ImageNode2, m_MaskImageNode));
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front(), generator.m_NewDataAvailable[1]->front(),
                                     generator.m_NewDataAvailable[2]->front(), generator.m_NewDataAvailable[3]->front(),
                                     generator.m_NewDataAvailable[4]->front(), generator.m_NewDataAvailable[5]->front() }, m_ImageNode2, nullptr));

    CPPUNIT_ASSERT_MESSAGE("Error: Rerun has generated new data.", generator.Generate());
  }

  void InputChangedTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode2 };

    generator.SetImageNodes(imageNodes);
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL(0, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(0, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(0 == generator.m_NewDataAvailable.size());

    imageNodes = { m_ImageNode1 };

    generator.SetAutoUpdate(true);
    generator.SetImageNodes(imageNodes);
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", 1 == generator.m_NewDataAvailable.size());

    generator.SetImageNodes(imageNodes);
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but input does not really change.", 1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but input does not really change.", 1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but input does not really change.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but input does not really change.", 1 == generator.m_NewDataAvailable.size());

    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_MaskImageNode };

    generator.SetAutoUpdate(true);
    generator.SetROINodes(roiNodes);
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 2, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", 2 == generator.m_NewDataAvailable.size());
  }

  void SettingsChangedTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };

    generator.SetImageNodes(imageNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[0]->front() }, m_ImageNode1, nullptr));

    generator.SetHistogramNBins(50);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(2, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(2 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[1]->front() }, m_ImageNode1, nullptr, 50));

    generator.SetIgnoreZeroValueVoxel(true);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(3, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(3, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(3 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[2]->front() }, m_ImageNode1, nullptr, 50, true));

    //now check auto update feature
    generator.SetAutoUpdate(true);
    generator.SetHistogramNBins(5);
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 4, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 4, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", 4 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[3]->front() }, m_ImageNode1, nullptr, 5, true));

    generator.SetHistogramNBins(5);
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but input does not really change.", 4, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but input does not really change.", 4, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but input does not really change.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but input does not really change.", 4 == generator.m_NewDataAvailable.size());

    generator.SetIgnoreZeroValueVoxel(false);
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 5, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 5, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", 5 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(CheckResultNode({ generator.m_NewDataAvailable[4]->front() }, m_ImageNode1, nullptr, 5, false));

    generator.SetIgnoreZeroValueVoxel(false);
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but input does not really change.", 5, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but input does not really change.", 5, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but input does not really change.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but input does not really change.", 5 == generator.m_NewDataAvailable.size());
  }

  void DataStorageModificationTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_PFNode };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());

    m_PF->Modified();
    m_PFNode->Modified();
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());

    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(2, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(2 == generator.m_NewDataAvailable.size());

    //now check auto update feature
    generator.SetAutoUpdate(true);
    m_PF->Modified();
    m_PFNode->Modified();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 3, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update seemed not to work.", 3, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update seemed not to work.", 3 == generator.m_NewDataAvailable.size());


    m_DataStorage->Add(mitk::DataNode::New());
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", 3, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", 3, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", 3 == generator.m_NewDataAvailable.size());

    m_Image2->Modified();
    m_ImageNode2->Modified();
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", 3, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", 3, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT_MESSAGE("Error: Auto update was triggered, but only irrelevant node was added.", 3 == generator.m_NewDataAvailable.size());
  }

  std::vector<mitk::DataNode::Pointer> GetStatisticsNodes() const
  {
    const auto predicate = mitk::TNodePredicateDataType<mitk::ImageStatisticsContainer>::New();
    return m_DataStorage->GetSubset(predicate)->CastToSTLConstContainer();
  }

  void SourceRemovalTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);

    generator.SetImageNodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ m_ImageNode1, m_ImageNode2 });
    generator.Generate();
    m_TestApp->exec();

    generator.SetROINodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ m_MaskImageNode });
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Precondition failed: statistics are missing.", std::size_t(4), this->GetStatisticsNodes().size());

    m_DataStorage->Remove(m_MaskImageNode);
    this->ProcessEventsBeyondRecheck();

    auto statisticsNodes = this->GetStatisticsNodes();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Statistics of the removed mask were kept.", std::size_t(2), statisticsNodes.size());
    CPPUNIT_ASSERT(this->CheckResultNode(statisticsNodes, m_ImageNode1, nullptr));
    CPPUNIT_ASSERT(this->CheckResultNode(statisticsNodes, m_ImageNode2, nullptr));

    m_DataStorage->Remove(m_ImageNode1);
    this->ProcessEventsBeyondRecheck();

    statisticsNodes = this->GetStatisticsNodes();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Statistics of the removed image were kept.", std::size_t(1), statisticsNodes.size());
    CPPUNIT_ASSERT(this->CheckResultNode(statisticsNodes, m_ImageNode2, nullptr));

    auto sharingNode = mitk::DataNode::New();
    sharingNode->SetData(m_Image2);
    m_DataStorage->Add(sharingNode);
    m_DataStorage->Remove(sharingNode);
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Statistics of data still held by another node were removed.", std::size_t(1), this->GetStatisticsNodes().size());
  }

  void SourceRemovalDuringJobTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    generator.SetImageNodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ m_ImageNode1 });

    // With the only thread of the pool blocked, the image is removed while the job waits with its inputs taken.
    auto* threadPool = QThreadPool::globalInstance();
    const auto maxThreadCount = threadPool->maxThreadCount();
    threadPool->setMaxThreadCount(1);

    QSemaphore blocker;
    threadPool->start([&blocker]() { blocker.acquire(); });

    generator.Generate();
    m_DataStorage->Remove(m_ImageNode1);

    blocker.release();

    // The job needs the event loop of this thread, e.g. for calls the data storage dispatches to it.
    while (!threadPool->waitForDone(10))
      QCoreApplication::processEvents();

    threadPool->setMaxThreadCount(maxThreadCount);
    this->ProcessEventsBeyondRecheck();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_MESSAGE("The result of the removed image was added.", generator.m_NewDataAvailable.empty());
    CPPUNIT_ASSERT_MESSAGE("Statistics of the removed image were kept.", this->GetStatisticsNodes().empty());
  }

  void ChangesAreCollectedTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_PFNode };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);

    // Like dragging a planar figure: the ROI changes again and again in quick
    // succession.
    generator.SetAutoUpdate(true);

    for (int i = 0; i < 5; ++i)
    {
      m_PF->Modified();
      m_PFNode->Modified();
      m_TestApp->processEvents();
    }

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Generation started before the changes settled.", 1, generator.m_DataGenerationStartedEmited);

    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Changes were not collected into one generation.", 2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(2, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(2 == generator.m_NewDataAvailable.size());
  }

  void EditDuringJobTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_PFNode };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.SetAutoUpdate(true);

    // With the only thread of the pool blocked, the job computes after the edit,
    // so its result is newer than the edit although it describes the figure before.
    auto* threadPool = QThreadPool::globalInstance();
    const auto maxThreadCount = threadPool->maxThreadCount();
    threadPool->setMaxThreadCount(1);

    QSemaphore blocker;
    threadPool->start([&blocker]() { blocker.acquire(); });

    generator.Generate();

    m_PF->Modified();
    m_PFNode->Modified();

    blocker.release();
    m_TestApp->exec();

    threadPool->waitForDone();
    threadPool->setMaxThreadCount(maxThreadCount);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: The result of the figure before the edit was taken as current.", 2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(generator.Generate());
  }

  void DataChangeDuringJobTest()
  {
    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ m_MaskImageNode };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.SetAutoUpdate(true);

    // With the only thread of the pool blocked, the mask changes while the job waits with its inputs taken.
    auto* threadPool = QThreadPool::globalInstance();
    const auto maxThreadCount = threadPool->maxThreadCount();
    threadPool->setMaxThreadCount(1);

    QSemaphore blocker;
    threadPool->start([&blocker]() { blocker.acquire(); });

    generator.Generate();

    // As an undo restores voxels: the data changes, its node is not modified.
    m_Mask->GetGroupImage(0)->Modified();

    blocker.release();

    // Without a recheck, nothing would end the event loop.
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, []() { QCoreApplication::quit(); });
    guard.start(10000);
    m_TestApp->exec();

    threadPool->waitForDone();
    threadPool->setMaxThreadCount(maxThreadCount);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: The discarded result was not computed again.", 2, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT(generator.m_JobErrorEmited_error.empty());
    CPPUNIT_ASSERT(1 == generator.m_NewDataAvailable.size());
    CPPUNIT_ASSERT(generator.Generate());
  }

  void FailedJobTest()
  {
    // A segmentation off the voxel grid of the image lets the computation fail.
    auto shiftedImage = m_Image1->Clone();
    auto origin = shiftedImage->GetGeometry()->GetOrigin();
    origin[0] += 0.5 * shiftedImage->GetGeometry()->GetSpacing()[0];
    shiftedImage->GetGeometry()->SetOrigin(origin);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(shiftedImage);

    auto segmentationNode = mitk::DataNode::New();
    segmentationNode->SetName("Shifted segmentation");
    segmentationNode->SetData(segmentation);
    m_DataStorage->Add(segmentationNode);

    TestQmitkImageStatisticsDataGenerator generator(m_DataStorage);
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType imageNodes{ m_ImageNode1 };
    QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType roiNodes{ segmentationNode };

    generator.SetImageNodes(imageNodes);
    generator.SetROINodes(roiNodes);
    generator.Generate();
    m_TestApp->exec();

    CPPUNIT_ASSERT_EQUAL(1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
    CPPUNIT_ASSERT_EQUAL(size_t(1), generator.m_JobErrorEmited_error.size());
    CPPUNIT_ASSERT(generator.m_NewDataAvailable.empty());

    const auto resultNode = generator.GetLatestResult(m_ImageNode1, segmentationNode, true, false);
    CPPUNIT_ASSERT(resultNode.IsNotNull());

    const auto* statistics = dynamic_cast<const mitk::ImageStatisticsContainer*>(resultNode->GetData());
    CPPUNIT_ASSERT(nullptr != statistics);
    CPPUNIT_ASSERT(statistics->IsFailed());
    CPPUNIT_ASSERT(!statistics->IsWIP());
    CPPUNIT_ASSERT_MESSAGE("The failed placeholder must tell why the computation failed.",
      std::string::npos != statistics->GetFailureReason().find("sub geometry"));
    CPPUNIT_ASSERT_MESSAGE("The reason is shown to users and must not reveal the source location.",
      std::string::npos == statistics->GetFailureReason().find("mitkImageStatisticsCalculator.cpp"));

    CPPUNIT_ASSERT_MESSAGE("Error: Failed pair is not settled.", generator.Generate());
    m_TestApp->processEvents();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Error: Failed computation was restarted.", 1, generator.m_DataGenerationStartedEmited);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_GenerationFinishedEmited);
  }

};

MITK_TEST_SUITE_REGISTRATION(QmitkImageStatisticsDataGenerator)
