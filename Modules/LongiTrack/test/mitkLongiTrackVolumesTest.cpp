/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackVolumes.h>

#include <mitkIOUtil.h>
#include <mitkImageStatisticsContainer.h>
#include <mitkImageStatisticsContainerManager.h>
#include <mitkImageWriteAccessor.h>
#include <mitkProperties.h>
#include <mitkStatisticsToImageRelationRule.h>
#include <mitkStatisticsToMaskRelationRule.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkUndoController.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>
#include <QEventLoop>
#include <QSemaphore>
#include <QThreadPool>
#include <QTimer>

#include <itksys/SystemTools.hxx>

namespace
{
  using Kind = mitk::LongiTrack::Volumes::Cell::Kind;

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 10u, 10u, 5u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);
    {
      mitk::ImageWriteAccessor accessor(image);
      auto* pixels = static_cast<short*>(accessor.GetData());
      for (unsigned int i = 0; i < 10 * 10 * 5; ++i)
        pixels[i] = static_cast<short>(i % 40);
    }

    mitk::Vector3D spacing;
    spacing[0] = 2.0;
    spacing[1] = 2.0;
    spacing[2] = 5.0;
    image->GetGeometry()->SetSpacing(spacing);

    mitk::Point3D origin;
    origin.Fill(0.0);
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);

    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(image);
    storage->Add(node);
    return node;
  }

  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  /** A full-size mask with the first n voxels set. */
  mitk::Image::Pointer Mask(unsigned int voxels)
  {
    auto mask = mitk::Image::New();
    unsigned int dim[3] = { 10u, 10u, 5u };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);
    mitk::ImageWriteAccessor accessor(mask);
    auto* data = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(data, 10 * 10 * 5, mitk::Label::PixelType(0));
    std::fill_n(data, voxels, mitk::Label::PixelType(1));
    return mask;
  }

  /** Processes events until the predicate holds; false on timeout. */
  template <class TPredicate>
  bool WaitFor(mitk::LongiTrack::Volumes& volumes, TPredicate predicate, int timeoutMs = 20000)
  {
    if (predicate())
      return true;

    QEventLoop loop;
    QObject::connect(&volumes, &mitk::LongiTrack::Volumes::Changed, &loop, [&]() { if (predicate()) loop.quit(); });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    return predicate();
  }

  /** Runs the event loop for the given time, e.g. past the generators' delayed recheck. */
  void ProcessEventsFor(int milliseconds)
  {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
  }

  /** Holds the thread pool's only thread, so that a computation queued meanwhile has taken its inputs but has not
   *  run yet. */
  class BlockedThreadPool
  {
  public:
    BlockedThreadPool()
      : m_Pool(QThreadPool::globalInstance()), m_MaxThreadCount(m_Pool->maxThreadCount())
    {
      m_Pool->setMaxThreadCount(1);
      m_Pool->start([this]() { m_Blocker.acquire(); });
    }

    ~BlockedThreadPool()
    {
      this->Release();
    }

    BlockedThreadPool(const BlockedThreadPool&) = delete;
    BlockedThreadPool& operator=(const BlockedThreadPool&) = delete;

    /** Lets the queued computations run and waits for them. They hand their results to this thread, so it keeps
     *  processing events while it waits. */
    void Release()
    {
      if (m_Released)
        return;

      m_Released = true;
      m_Blocker.release();
      while (!m_Pool->waitForDone(10))
        QCoreApplication::processEvents();
      m_Pool->setMaxThreadCount(m_MaxThreadCount);
    }

  private:
    QThreadPool* m_Pool;
    int m_MaxThreadCount;
    QSemaphore m_Blocker;
    bool m_Released = false;
  };

  constexpr double VoxelMilliliters = 2.0 * 2.0 * 5.0 / 1000.0;
}

/** Volumes come from the image statistics, per lesion and timepoint, and follow changes of the masks. */
class mitkLongiTrackVolumesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackVolumesTestSuite);
  MITK_TEST(SegmentedLesionGetsItsVolume);
  MITK_TEST(VolumeFollowsAMaskChange);
  MITK_TEST(AnUndoneDeleteGetsItsVolumesBack);
  MITK_TEST(AnUndoDuringAComputationGetsItsVolumesBack);
  MITK_TEST(AFocusChangeDuringAComputationEndsInTheValue);
  MITK_TEST(AVoxelChangeWaitsUntilTheChangesSettle);
  MITK_TEST(OnlyVoxelChangesOutdateTheVolume);
  MITK_TEST(AVoxelChangeEndsInTheNewValue);
  MITK_TEST(FailureReasonComesFromTheResult);
  MITK_TEST(StatesWithoutComputation);
  MITK_TEST(SegmentedButEmptyIsZero);
  MITK_TEST(LabelOnlyChangesKeepTheVolume);
  MITK_TEST(ResultNodesAreTheStatisticsInTheStorage);
  CPPUNIT_TEST_SUITE_END();

  QCoreApplication* m_App = nullptr;
  std::string m_TempPath;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;

  mitk::LongiTrack::LesionUID SegmentedLesion(unsigned int voxels)
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 50) } });
    m_Case->Accept(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front(), voxels);
    return lesion;
  }

  void Segment(const mitk::LongiTrack::SegmentationRequest& request, unsigned int voxels)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_TempPath));
    }

    const mitk::LongiTrack::ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    std::optional<mitk::LongiTrack::TimepointMask> followup;
    if (request.FollowupPoint.has_value())
      followup = mitk::LongiTrack::TimepointMask{ Mask(voxels), bounds, m_Scans[request.Pair + 1].get() };

    std::optional<mitk::LongiTrack::TimepointMask> baseline;
    if (request.SegmentBaseline)
      baseline = mitk::LongiTrack::TimepointMask{ Mask(voxels), bounds, m_Scans[request.Pair].get() };

    m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MaskProvenance{ "", "", "", true });
  }

public:
  void setUp() override
  {
    static int argc = 0;
    m_App = new QCoreApplication(argc, nullptr);
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackVolumesTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
    m_Case = mitk::LongiTrack::Case::Create(m_Storage, { AddImage(m_Storage, "A", 0.0), AddImage(m_Storage, "B", 50.0) }, "patient");
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
    delete m_App;
    m_App = nullptr;
  }

  void ResultNodesAreTheStatisticsInTheStorage()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT(WaitFor(volumes, [&]()
      {
        return Kind::Value == volumes.Get(lesion, 0).State && Kind::Value == volumes.Get(lesion, 1).State;
      }));

    const auto results = volumes.GetResultNodes();
    CPPUNIT_ASSERT_MESSAGE("one result per timepoint at least", results.size() >= 2);
    for (const auto* node : results)
    {
      CPPUNIT_ASSERT(m_Storage->Exists(node));
      CPPUNIT_ASSERT(nullptr != dynamic_cast<const mitk::ImageStatisticsContainer*>(node->GetData()));
    }
  }

  void SegmentedLesionGetsItsVolume()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);

    const auto initial = volumes.Get(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("a fresh mask is shown as being computed first", Kind::Pending == initial.State || Kind::Value == initial.State);

    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.Get(lesion, 1).Milliliters, 1e-9);

    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 0).State; }));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.Get(lesion, 0).Milliliters, 1e-9);
  }

  void AnUndoneDeleteGetsItsVolumesBack()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    const auto bothValues = [&]()
      {
        return Kind::Value == volumes.Get(lesion, 0).State && Kind::Value == volumes.Get(lesion, 1).State;
      };
    CPPUNIT_ASSERT(WaitFor(volumes, bothValues));

    m_Case->DeleteLesion(lesion);
    m_App->processEvents();
    CPPUNIT_ASSERT(m_Case->GetLesions().empty());

    // As in the Workbench: the computation the delete started ends before the undo.
    CPPUNIT_ASSERT(WaitFor(volumes, [this]()
      {
        for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
        {
          if (mitk::ImageStatisticsContainerManager::GetImageStatistics(m_Storage, m_Case->GetImageNode(timepoint)->GetData(),
                m_Case->GetSegmentationNode(timepoint)->GetData()).IsNull())
            return false;
        }

        return true;
      }));

    // The undo restores the voxels without modifying the segmentation's node.
    mitk::UndoController::GetCurrentUndoModel()->Undo();
    m_App->processEvents();
    CPPUNIT_ASSERT(std::vector<mitk::LongiTrack::LesionUID>{ lesion } == m_Case->GetLesions());

    CPPUNIT_ASSERT_MESSAGE("the restored voxels are computed again", WaitFor(volumes, bothValues, 5000));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.Get(lesion, 1).Milliliters, 1e-9);
  }

  void AnUndoDuringAComputationGetsItsVolumesBack()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    const auto bothValues = [&]()
      {
        return Kind::Value == volumes.Get(lesion, 0).State && Kind::Value == volumes.Get(lesion, 1).State;
      };
    CPPUNIT_ASSERT(WaitFor(volumes, bothValues));

    BlockedThreadPool pool;
    m_Case->DeleteLesion(lesion);
    ProcessEventsFor(600);

    // The computation the delete started has taken its inputs when the undo restores the voxels.
    mitk::UndoController::GetCurrentUndoModel()->Undo();
    m_App->processEvents();
    CPPUNIT_ASSERT(std::vector<mitk::LongiTrack::LesionUID>{ lesion } == m_Case->GetLesions());
    pool.Release();

    CPPUNIT_ASSERT_MESSAGE("the restored voxels are computed again", WaitFor(volumes, bothValues, 5000));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.Get(lesion, 1).Milliliters, 1e-9);
  }

  void AFocusChangeDuringAComputationEndsInTheValue()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    const auto other = m_Case->Prompt(0, MakePoint(7, 7, 0));
    m_Case->ApplyPropagation(0, { { other, MakePoint(7, 7, 50) } });
    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));

    BlockedThreadPool pool;
    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[20] = static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
    m_Case->GetSegmentationNode(1)->Modified();
    ProcessEventsFor(600);

    // Focusing a lesion makes its label the active one, which changes the segmentation but not its node.
    mitk::LongiTrack::ActivateLesionLabels(*m_Case, other);
    pool.Release();

    CPPUNIT_ASSERT_MESSAGE("the painted voxel is computed", WaitFor(volumes, [&]()
      {
        const auto cell = volumes.Get(lesion, 1);
        return Kind::Value == cell.State && std::abs(cell.Milliliters - 13 * VoxelMilliliters) < 1e-9;
      }, 5000));
  }

  /** Voxel changes from outside, an undo among them, are computed once they have settled, as node changes are. */
  void AVoxelChangeWaitsUntilTheChangesSettle()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));

    // As an undo restores voxels: the group image changes, its node does not.
    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[20] = static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
    m_App->processEvents();

    const auto latest = mitk::ImageStatisticsContainerManager::GetImageStatistics(m_Storage, m_Case->GetImageNode(1)->GetData(),
      m_Case->GetSegmentationNode(1)->GetData(), false, 100, false, false);
    CPPUNIT_ASSERT_MESSAGE("no computation starts before the changes have settled", latest.IsNull() || !latest->IsWIP());

    CPPUNIT_ASSERT_MESSAGE("the change is computed after the delay", WaitFor(volumes, [&]()
      {
        const auto cell = volumes.Get(lesion, 1);
        return Kind::Value == cell.State && std::abs(cell.Milliliters - 13 * VoxelMilliliters) < 1e-9;
      }, 5000));
  }

  void VolumeFollowsAMaskChange()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));

    // Nothing here tells the volumes to recompute; the generators notice the modified segmentation.
    this->Segment(m_Case->GetResegmentationRequest(lesion, 0), 30);

    CPPUNIT_ASSERT(WaitFor(volumes, [&]()
      {
        const auto cell = volumes.Get(lesion, 1);
        return Kind::Value == cell.State && std::abs(cell.Milliliters - 30 * VoxelMilliliters) < 1e-9;
      }));
  }

  void OnlyVoxelChangesOutdateTheVolume()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    const auto other = m_Case->Prompt(0, MakePoint(7, 7, 0));
    m_Case->ApplyPropagation(0, { { other, MakePoint(7, 7, 50) } });
    m_Case->GetSegmentationNode(1)->Modified();
    CPPUNIT_ASSERT(WaitFor(volumes, [&]()
      {
        const auto cell = volumes.Get(lesion, 1);
        return Kind::Value == cell.State;
      }));

    // Focusing a lesion makes its label the active one, which changes no voxel.
    mitk::LongiTrack::ActivateLesionLabels(*m_Case, other);
    CPPUNIT_ASSERT_MESSAGE("a focus change keeps the volume", Kind::Value == volumes.Get(lesion, 1).State);

    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[0] = 1;
    }
    groupImage->Modified();
    const auto cell = volumes.Get(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("a voxel change hides the volume until the next computation", Kind::Pending == cell.State);
    CPPUNIT_ASSERT_EQUAL(0.0, cell.Milliliters);
  }

  /** A hidden volume must come back: the change that hides it also starts its computation. */
  void AVoxelChangeEndsInTheNewValue()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));

    // As a Segmentation tool paints: the group image changes, and so does the node.
    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[20] = static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
    m_Case->GetSegmentationNode(1)->Modified();
    CPPUNIT_ASSERT(Kind::Pending == volumes.Get(lesion, 1).State);

    CPPUNIT_ASSERT(WaitFor(volumes, [&]()
      {
        const auto cell = volumes.Get(lesion, 1);
        return Kind::Value == cell.State && std::abs(cell.Milliliters - 13 * VoxelMilliliters) < 1e-9;
      }));
  }

  /** As another generator, e.g. the Image Statistics view's, leaves a failed computation behind. */
  void FailureReasonComesFromTheResult()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));

    auto failed = mitk::ImageStatisticsContainer::New();
    failed->SetTimeGeometry(m_Case->GetImage(1)->GetTimeGeometry()->Clone());
    mitk::StatisticsToImageRelationRule::New()->Connect(failed, m_Case->GetImage(1));
    mitk::StatisticsToMaskRelationRule::New()->Connect(failed, m_Case->GetSegmentation(1));
    failed->SetProperty(mitk::STATS_HISTOGRAM_BIN_PROPERTY_NAME.c_str(), mitk::UIntProperty::New(100));
    failed->SetProperty(mitk::STATS_IGNORE_ZERO_VOXEL_PROPERTY_NAME.c_str(), mitk::BoolProperty::New(false));
    failed->SetProperty(mitk::STATS_GENERATION_STATUS_PROPERTY_NAME.c_str(), mitk::StringProperty::New(mitk::STATS_GENERATION_STATUS_VALUE_FAILED));
    failed->SetProperty(mitk::STATS_GENERATION_FAILURE_REASON_PROPERTY_NAME.c_str(), mitk::StringProperty::New("test reason"));

    auto node = mitk::DataNode::New();
    node->SetData(failed);
    node->SetBoolProperty("helper object", true);
    m_Storage->Add(node);

    // Before the event loop, so that no generator removes the result first.
    const auto cell = volumes.Get(lesion, 1);
    m_Storage->Remove(node);

    CPPUNIT_ASSERT(Kind::Failed == cell.State);
    CPPUNIT_ASSERT_EQUAL(std::string("test reason"), cell.Error);
  }

  void StatesWithoutComputation()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());

    const auto absent = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto notAssessable = m_Case->Prompt(0, MakePoint(3, 3, 0));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt }, { notAssessable, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    m_Case->MarkNotAssessable(notAssessable, 1);

    const auto absentCell = volumes.Get(absent, 1);
    CPPUNIT_ASSERT(Kind::Value == absentCell.State);
    CPPUNIT_ASSERT_EQUAL(0.0, absentCell.Milliliters);
    CPPUNIT_ASSERT(Kind::None == volumes.Get(notAssessable, 1).State);
    CPPUNIT_ASSERT_MESSAGE("not segmented", Kind::None == volumes.Get(absent, 0).State);

    const auto later = m_Case->Prompt(0, MakePoint(5, 5, 0));
    CPPUNIT_ASSERT_MESSAGE("no entry", Kind::None == volumes.Get(later, 1).State);
  }

  void LabelOnlyChangesKeepTheVolume()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));

    // Verifying another lesion writes label properties only, as every point drag does.
    const auto other = m_Case->Prompt(0, MakePoint(7, 7, 0));
    m_Case->ApplyPropagation(0, { { other, MakePoint(7, 7, 50) } });
    m_Case->MovePoint(other, 1, MakePoint(8, 7, 50));
    m_Case->Accept(other, 1);

    auto cell = volumes.Get(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("a change without voxels keeps the last volume", Kind::Value == cell.State);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, cell.Milliliters, 1e-9);
  }

  void SegmentedButEmptyIsZero()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(0);

    CPPUNIT_ASSERT(WaitFor(volumes, [&]() { return Kind::Value == volumes.Get(lesion, 1).State; }));
    CPPUNIT_ASSERT_EQUAL(0.0, volumes.Get(lesion, 1).Milliliters);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackVolumes)
