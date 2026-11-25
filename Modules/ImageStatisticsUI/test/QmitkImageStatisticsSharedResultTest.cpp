/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkImageStatisticsDataGenerator.h>

#include <mitkImageStatisticsConstants.h>
#include <mitkImageStatisticsContainer.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>
#include <QTimer>

namespace
{
  class CountingGenerator : public QmitkImageStatisticsDataGenerator
  {
  public:
    explicit CountingGenerator(mitk::DataStorage::Pointer storage)
      : QmitkImageStatisticsDataGenerator(storage)
    {
      connect(this, &QmitkDataGeneratorBase::DataGenerationStarted, this, [this]() { ++m_Started; });
      connect(this, &QmitkDataGeneratorBase::GenerationFinished, this, [this]() { ++m_Finished; QCoreApplication::quit(); });
      connect(this, &QmitkDataGeneratorBase::JobError, this, [this](QString error) { m_Errors.push_back(error.toStdString()); });
    }

    int m_Started = 0;
    int m_Finished = 0;
    std::vector<std::string> m_Errors;
  };

  /** Runs the event loop until a generator finishes, or gives up after the timeout. */
  void RunUntilFinished(QCoreApplication* app, int timeoutMs = 20000)
  {
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, app, &QCoreApplication::quit);
    timeout.start(timeoutMs);
    app->exec();
    timeout.stop();
  }

  mitk::Image::Pointer BuildImage()
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 12u, 10u, 4u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    mitk::ImageWriteAccessor accessor(image);
    auto* pixels = static_cast<short*>(accessor.GetData());
    for (unsigned int i = 0; i < 12 * 10 * 4; ++i)
      pixels[i] = static_cast<short>(i % 50);

    mitk::Vector3D spacing;
    spacing[0] = 0.8;
    spacing[1] = 0.8;
    spacing[2] = 2.5;
    image->GetGeometry()->SetSpacing(spacing);
    return image;
  }

  /** Fills a box of the group image with the label value and returns the number of voxels set. */
  std::size_t Paint(mitk::MultiLabelSegmentation* seg, mitk::Label::PixelType value, unsigned int x0, unsigned int x1)
  {
    auto* groupImage = seg->GetGroupImage(0);
    mitk::ImageWriteAccessor accessor(groupImage);
    auto* pixels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    const auto* dims = groupImage->GetDimensions();

    std::size_t count = 0;
    for (unsigned int z = 0; z < 2; ++z)
      for (unsigned int y = 2; y < 5; ++y)
        for (unsigned int x = x0; x < x1; ++x)
        {
          pixels[(z * dims[1] + y) * dims[0] + x] = value;
          ++count;
        }

    return count;
  }
}

/** Two generators with the same settings share one result, a multi-label
 *  region yields a volume per label, and a changed segmentation is picked
 *  up by auto-update. */
class QmitkImageStatisticsSharedResultTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkImageStatisticsSharedResultTestSuite);
  MITK_TEST(SecondGeneratorReusesResult);
  MITK_TEST(VolumePerLabelIncludingEmptyLabel);
  MITK_TEST(AutoUpdateAfterSegmentationChange);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_Storage;
  mitk::DataNode::Pointer m_ImageNode;
  mitk::DataNode::Pointer m_SegNode;
  mitk::MultiLabelSegmentation::Pointer m_Seg;
  std::size_t m_Label1Voxels = 0;
  std::size_t m_Label3Voxels = 0;
  QCoreApplication* m_App = nullptr;

  double VoxelVolume() const
  {
    const auto spacing = m_Seg->GetGeometry()->GetSpacing();
    return spacing[0] * spacing[1] * spacing[2];
  }

  const mitk::ImageStatisticsContainer* LatestStatistics(const QmitkImageStatisticsDataGenerator& generator) const
  {
    auto node = generator.GetLatestResult(m_ImageNode, m_SegNode, true, true);
    CPPUNIT_ASSERT_MESSAGE("an up-to-date final result exists", node.IsNotNull());
    const auto* statistics = dynamic_cast<const mitk::ImageStatisticsContainer*>(node->GetData());
    CPPUNIT_ASSERT(nullptr != statistics);
    return statistics;
  }

  void SetInputs(QmitkImageStatisticsDataGenerator& generator) const
  {
    generator.SetImageNodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ m_ImageNode.GetPointer() });
    generator.SetROINodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ m_SegNode.GetPointer() });
  }

public:
  void setUp() override
  {
    static int argc = 0;
    m_App = new QCoreApplication(argc, nullptr);

    m_Storage = mitk::StandaloneDataStorage::New();

    auto image = BuildImage();
    m_ImageNode = mitk::DataNode::New();
    m_ImageNode->SetName("image");
    m_ImageNode->SetData(image);
    m_Storage->Add(m_ImageNode);

    m_Seg = mitk::MultiLabelSegmentation::New();
    m_Seg->Initialize(image);
    for (mitk::Label::PixelType value = 1; value <= 3; ++value)
      m_Seg->AddLabel(mitk::Label::New(value, "Lesion " + std::to_string(value)), 0, false, false);
    m_Label1Voxels = Paint(m_Seg, 1, 0, 3);
    m_Label3Voxels = Paint(m_Seg, 3, 5, 9);

    m_SegNode = mitk::DataNode::New();
    m_SegNode->SetName("segmentation");
    m_SegNode->SetData(m_Seg);
    m_Storage->Add(m_SegNode);
  }

  void tearDown() override
  {
    m_SegNode = nullptr;
    m_ImageNode = nullptr;
    m_Seg = nullptr;
    m_Storage = nullptr;
    delete m_App;
    m_App = nullptr;
  }

  void SecondGeneratorReusesResult()
  {
    CountingGenerator first(m_Storage);
    this->SetInputs(first);
    first.Generate();
    RunUntilFinished(m_App);
    CPPUNIT_ASSERT_EQUAL(1, first.m_Started);
    CPPUNIT_ASSERT(first.m_Errors.empty());

    CountingGenerator second(m_Storage);
    this->SetInputs(second);
    CPPUNIT_ASSERT_MESSAGE("the second generator finds everything up to date", second.Generate());
    m_App->processEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the second generator starts no job", 0, second.m_Started);

    CPPUNIT_ASSERT(first.GetLatestResult(m_ImageNode, m_SegNode, true, true) ==
                   second.GetLatestResult(m_ImageNode, m_SegNode, true, true));
  }

  void VolumePerLabelIncludingEmptyLabel()
  {
    CountingGenerator generator(m_Storage);
    this->SetInputs(generator);
    generator.Generate();
    RunUntilFinished(m_App);

    for (const auto& error : generator.m_Errors)
      MITK_INFO << "job error: " << error;
    CPPUNIT_ASSERT_MESSAGE("a multi-label region with an empty label computes without error", generator.m_Errors.empty());

    const auto* statistics = this->LatestStatistics(generator);

    using mitk::ImageStatisticsConstants;
    const auto volume1 = statistics->GetStatistics(1, 0).GetValueConverted<mitk::ImageStatisticsContainer::RealType>(ImageStatisticsConstants::VOLUME());
    const auto volume3 = statistics->GetStatistics(3, 0).GetValueConverted<mitk::ImageStatisticsContainer::RealType>(ImageStatisticsConstants::VOLUME());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(m_Label1Voxels * this->VoxelVolume(), volume1, 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(m_Label3Voxels * this->VoxelVolume(), volume3, 1e-6);

    CPPUNIT_ASSERT_MESSAGE("a label without voxels gets no statistics entry", !statistics->StatisticsExist(2, 0));
  }

  void AutoUpdateAfterSegmentationChange()
  {
    CountingGenerator generator(m_Storage);
    this->SetInputs(generator);
    generator.SetAutoUpdate(true);
    generator.Generate();
    RunUntilFinished(m_App);
    CPPUNIT_ASSERT_EQUAL(1, generator.m_Started);

    const auto addedVoxels = Paint(m_Seg, 1, 3, 5);
    m_Seg->GetGroupImage(0)->Modified();
    m_Seg->Modified();
    // Auto-update listens to the data storage, which only reports the node's Modified().
    m_SegNode->Modified();
    RunUntilFinished(m_App);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("auto-update recomputes after the change", 2, generator.m_Started);
    const auto volume1 = this->LatestStatistics(generator)->GetStatistics(1, 0).GetValueConverted<mitk::ImageStatisticsContainer::RealType>(mitk::ImageStatisticsConstants::VOLUME());
    CPPUNIT_ASSERT_DOUBLES_EQUAL((m_Label1Voxels + addedVoxels) * this->VoxelVolume(), volume1, 1e-6);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkImageStatisticsSharedResult)
