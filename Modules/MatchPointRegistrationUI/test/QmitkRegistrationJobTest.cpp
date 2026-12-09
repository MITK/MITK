/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QmitkFramesRegistrationJob.h>
#include <QmitkMappingJob.h>
#include <QmitkRegistrationJob.h>

#include <mitkActionOriginScope.h>
#include <mitkCoreServices.h>
#include <mitkFastSymmetricForcesDemonsMultiResDefaultRegistrationAlgorithm.h>
#include <mitkIProgressListener.h>
#include <mitkIProgressService.h>
#include <mitkImagePixelWriteAccessor.h>
#include <mitkImageReadAccessor.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkPointSet.h>
#include <mitkProperties.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkRigidClosedFormPointsDefaultRegistrationAlgorithm.h>
#include <mitkMultiModalRigidDefaultRegistrationAlgorithm.h>
#include <mitkMultiModalTransDefaultRegistrationAlgorithm.h>

#include <mapAlgorithmEvents.h>
#include <mapContinuousElements.h>
#include <mapDiscreteElements.h>
#include <mapStoppableAlgorithmInterface.h>

#include <itkCommand.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
  class RecordingListener : public mitk::IProgressListener
  {
  public:
    void OnTaskUpdated(const mitk::ProgressTaskInfo& info) override
    {
      std::scoped_lock lock(m_Mutex);
      m_Snapshots.push_back(info);
    }

    std::vector<mitk::ProgressTaskInfo> GetSnapshots(mitk::ProgressTaskId id) const
    {
      std::scoped_lock lock(m_Mutex);
      std::vector<mitk::ProgressTaskInfo> snapshots;

      for (const auto& info : m_Snapshots)
      {
        if (info.Id == id)
          snapshots.push_back(info);
      }

      return snapshots;
    }

  private:
    mutable std::mutex m_Mutex;
    std::vector<mitk::ProgressTaskInfo> m_Snapshots;
  };

  using PointSetAlgorithmType =
    mitk::RigidClosedFormPointsDefaultRegistrationAlgorithm<::map::core::continuous::Elements<3>::InternalPointSetType>;
  using ImageAlgorithmType =
    mitk::MultiModalTranslationDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;
  using RigidAlgorithmType =
    mitk::MultiModalRigidDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;
  using DemonsAlgorithmType =
    mitk::FastSymmetricForcesDemonsMultiResDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;

  mitk::PointSet::Pointer CreatePointSet(double shift)
  {
    auto pointSet = mitk::PointSet::New();
    const double coordinates[4][3] = { { 0, 0, 0 }, { 10, 0, 0 }, { 0, 20, 0 }, { 0, 0, 30 } };

    for (int i = 0; i < 4; ++i)
    {
      mitk::Point3D point;
      mitk::FillVector3D(point, coordinates[i][0] + shift, coordinates[i][1], coordinates[i][2]);
      pointSet->InsertPoint(i, point);
    }

    return pointSet;
  }

  /** A 32^3 image with a Gaussian blob, so that a translation registration has something to optimize. */
  mitk::Image::Pointer CreateBlobImage(double centerX)
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { 32, 32, 32 };
    image->Initialize(mitk::MakeScalarPixelType<float>(), 3, dimensions);

    mitk::ImagePixelWriteAccessor<float, 3> accessor(image);

    for (unsigned int z = 0; z < 32; ++z)
    {
      for (unsigned int y = 0; y < 32; ++y)
      {
        for (unsigned int x = 0; x < 32; ++x)
        {
          const double dx = x - centerX, dy = y - 16.0, dz = z - 16.0;
          itk::Index<3> index = { { x, y, z } };
          accessor.SetPixelByIndex(index, static_cast<float>(1000.0 * std::exp(-(dx * dx + dy * dy + dz * dz) / 40.0)));
        }
      }
    }

    return image;
  }

  /** A 3D+t image whose time steps are blob images with the given centers along x. */
  mitk::Image::Pointer CreateBlobTimeSeries(const std::vector<double>& centersX)
  {
    const auto firstFrame = CreateBlobImage(centersX.front());

    auto image = mitk::Image::New();
    image->Initialize(firstFrame->GetPixelType(), *firstFrame->GetGeometry(), 1, centersX.size());

    for (mitk::TimeStepType t = 0; t < centersX.size(); ++t)
    {
      const auto frame = CreateBlobImage(centersX[t]);
      mitk::ImageReadAccessor accessor(frame);
      image->SetVolume(accessor.GetData(), t);
    }

    return image;
  }

  /** Requests the cancel of a task on the first iteration of the algorithm it observes. */
  class CancelOnFirstIteration
  {
  public:
    explicit CancelOnFirstIteration(mitk::IProgressService* service) : m_Service(service), m_TaskId(0), m_Iterations(0) {}

    void SetTaskId(mitk::ProgressTaskId id) { m_TaskId = id; }
    unsigned int GetIterations() const { return m_Iterations; }

    void OnEvent(itk::Object*, const itk::EventObject& event)
    {
      if (nullptr != dynamic_cast<const ::map::events::AlgorithmIterationEvent*>(&event) && 0 == m_Iterations++)
        m_Service->RequestCancel(m_TaskId);
    }

  private:
    mitk::IProgressService* m_Service;
    mitk::ProgressTaskId m_TaskId;
    std::atomic<unsigned int> m_Iterations;
  };
}

class QmitkRegistrationJobTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkRegistrationJobTestSuite);
  MITK_TEST(RegistrationJob_TaskShowsTheRun);
  MITK_TEST(RegistrationJob_CountsAsRunUntilDeleted);
  MITK_TEST(RegistrationJob_DeletedWithoutRun);
  MITK_TEST(RegistrationJob_CancelStopsTheAlgorithm);
  MITK_TEST(RegistrationJob_CancelBeforeRunSkipsTheRun);
  MITK_TEST(RegistrationJob_CancelOriginNamesWhoCanceled);
  MITK_TEST(RegistrationJob_CancelAfterLastIterationDeliversNothing);
  MITK_TEST(RegistrationJob_StoresTheParametersTheRunStartedWith);
  MITK_TEST(RegistrationJob_ReportsProgressAndStopCondition);
  MITK_TEST(RegistrationJob_ProgressNeverFallsBack);
  MITK_TEST(RegistrationJob_RegistersPointSetsInWorldCoordinates);
  MITK_TEST(RegistrationJob_RegistersPointSetsWithIdGap);
  MITK_TEST(FramesRegistrationJob_CountsAsRunAndShowsTask);
  MITK_TEST(FramesRegistrationJob_StepsFollowTheCorrectedFrames);
  MITK_TEST(MappingJob_TaskIsIndeterminateAndNotCancelable);
  MITK_TEST(MappingJob_ReleasesItsUseWhenDone);
  CPPUNIT_TEST_SUITE_END();

  mitk::IProgressService* m_Service = nullptr;
  RecordingListener* m_Listener = nullptr;

  mitk::ProgressTaskInfo GetFirstSnapshot(mitk::ProgressTaskId id) const
  {
    const auto snapshots = m_Listener->GetSnapshots(id);
    CPPUNIT_ASSERT_MESSAGE("The task was reported", !snapshots.empty());
    return snapshots.front();
  }

  bool IsFinished(mitk::ProgressTaskId id) const
  {
    const auto snapshots = m_Listener->GetSnapshots(id);
    return !snapshots.empty() && snapshots.back().Finished;
  }

  /** Limits an image registration algorithm to a few iterations per level, so that a run stays short. */
  template <typename TAlgorithm>
  static void LimitIterations(TAlgorithm& algorithm)
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;
    ParameterHelper::SetParameterValue(algorithm, *ParameterHelper::GetParameterInfo(algorithm, "NumberOfIterations"),
                                       *mitk::UIntProperty::New(7));
  }

  /** A registration of two blob images, limited to a few iterations per level. */
  template <typename TAlgorithm>
  static QmitkRegistrationJob* CreateShortImageJob(TAlgorithm* algorithm)
  {
    LimitIterations(*algorithm);

    auto* job = new QmitkRegistrationJob(algorithm, "short");
    job->m_spMovingData = CreateBlobImage(13.0);
    job->m_spTargetData = CreateBlobImage(16.0);
    return job;
  }

  /** Runs a short registration and checks the run progress at each of its iteration and level notifications. */
  template <typename TAlgorithm>
  static void CheckProgressNeverFallsBack(const std::string& algorithmName)
  {
    auto algorithm = TAlgorithm::New();
    auto* job = CreateShortImageJob(algorithm.GetPointer());

    std::vector<double> fractions;
    bool iterated = false;
    bool levelChangedAfterIteration = false;

    const auto snapshot = [&fractions, job]() {
      const auto fraction = job->GetRunProgress().m_Fraction;

      if (fraction.has_value())
        fractions.push_back(fraction.value());

      return fraction.has_value();
    };

    QObject::connect(job, &QmitkRegistrationJob::AlgorithmIterated,
                     [&snapshot, &iterated](QString, bool, unsigned long) { iterated = snapshot() || iterated; });
    QObject::connect(job, &QmitkRegistrationJob::LevelChanged,
                     [&snapshot, &iterated, &levelChangedAfterIteration](QString, bool, unsigned long)
                     {
                       if (snapshot() && iterated)
                         levelChangedAfterIteration = true;
                     });

    job->run();
    delete job;

    CPPUNIT_ASSERT_MESSAGE(algorithmName + ": a level change was reported after iterations", levelChangedAfterIteration);

    for (std::size_t i = 1; i < fractions.size(); ++i)
    {
      CPPUNIT_ASSERT_MESSAGE(algorithmName + ": the progress falls back from " + std::to_string(fractions[i - 1]) +
                               " to " + std::to_string(fractions[i]),
                             fractions[i] >= fractions[i - 1]);
    }
  }

  static QmitkMappingJob* CreatePointSetMappingJob(const std::string& taskName)
  {
    auto* job = new QmitkMappingJob(taskName);
    job->m_spInputData = CreatePointSet(0.0);
    job->m_spRegNode = mitk::DataNode::New();
    job->m_spRegNode->SetData(mitk::GenerateIdentityRegistration3D());
    return job;
  }

public:
  void setUp() override
  {
    m_Service = mitk::CoreServices::GetProgressService();
    CPPUNIT_ASSERT_MESSAGE("Progress service is registered by the core activator", nullptr != m_Service);
    m_Listener = new RecordingListener;
    m_Service->AddListener(m_Listener);
  }

  void tearDown() override
  {
    if (nullptr != m_Service)
    {
      m_Service->RemoveListener(m_Listener);
      mitk::CoreServices::Unget(m_Service);
      m_Service = nullptr;
    }

    delete m_Listener;
    m_Listener = nullptr;
  }

  void RegistrationJob_TaskShowsTheRun()
  {
    auto* job = new QmitkRegistrationJob(PointSetAlgorithmType::New(), "Register 'a' onto 'b' as 'Reg #1'");
    job->m_spMovingData = CreatePointSet(5.0);
    job->m_spTargetData = CreatePointSet(0.0);

    const auto id = job->GetTaskId();
    CPPUNIT_ASSERT(0 != id);

    const auto first = this->GetFirstSnapshot(id);
    CPPUNIT_ASSERT_EQUAL(std::string("Register 'a' onto 'b' as 'Reg #1'"), first.Name);
    CPPUNIT_ASSERT_MESSAGE("The closed-form algorithm cannot stop", !first.Cancelable);

    mitk::MAPRegistrationWrapper::Pointer result;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&result](mitk::MAPRegistrationWrapper::Pointer registration, const QmitkRegistrationJob*) { result = registration; });

    job->run();

    CPPUNIT_ASSERT(result.IsNotNull());
    CPPUNIT_ASSERT(!job->IsCanceledBeforeResult());
    CPPUNIT_ASSERT_MESSAGE("The task runs until the job is deleted", !this->IsFinished(id));
    CPPUNIT_ASSERT_EQUAL(id, job->GetTaskId());

    delete job;

    CPPUNIT_ASSERT(this->IsFinished(id));
  }

  void RegistrationJob_CountsAsRunUntilDeleted()
  {
    const auto before = QmitkRegistrationJob::GetLiveRunCount();

    auto* job = new QmitkRegistrationJob(PointSetAlgorithmType::New(), "count");
    job->m_spMovingData = CreatePointSet(5.0);
    job->m_spTargetData = CreatePointSet(0.0);
    CPPUNIT_ASSERT_EQUAL(before + 1, QmitkRegistrationJob::GetLiveRunCount());

    job->run();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A finished run counts until its job is deleted", before + 1,
                                 QmitkRegistrationJob::GetLiveRunCount());

    delete job;
    CPPUNIT_ASSERT_EQUAL(before, QmitkRegistrationJob::GetLiveRunCount());
  }

  void RegistrationJob_DeletedWithoutRun()
  {
    const auto before = QmitkRegistrationJob::GetLiveRunCount();

    auto* job = new QmitkRegistrationJob(PointSetAlgorithmType::New(), "never run");
    const auto id = job->GetTaskId();
    delete job;

    CPPUNIT_ASSERT_EQUAL(before, QmitkRegistrationJob::GetLiveRunCount());
    CPPUNIT_ASSERT(this->IsFinished(id));
  }

  void RegistrationJob_CancelStopsTheAlgorithm()
  {
    auto algorithm = ImageAlgorithmType::New();
    const auto* stoppable = dynamic_cast<const ::map::algorithm::facet::StoppableAlgorithmInterface*>(algorithm.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("The translation algorithm can stop", nullptr != stoppable && stoppable->isStoppable());

    auto* job = new QmitkRegistrationJob(algorithm, "cancel");
    job->m_spMovingData = CreateBlobImage(13.0);
    job->m_spTargetData = CreateBlobImage(16.0);
    CPPUNIT_ASSERT(this->GetFirstSnapshot(job->GetTaskId()).Cancelable);

    CancelOnFirstIteration canceller(m_Service);
    canceller.SetTaskId(job->GetTaskId());
    auto command = itk::MemberCommand<CancelOnFirstIteration>::New();
    command->SetCallbackFunction(&canceller, &CancelOnFirstIteration::OnEvent);
    const auto observerId = algorithm->AddObserver(::map::events::AlgorithmIterationEvent(), command);

    bool delivered = false;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&delivered](mitk::MAPRegistrationWrapper::Pointer, const QmitkRegistrationJob*) { delivered = true; });

    bool failed = false;
    QObject::connect(job, &QmitkRegistrationJob::Error, [&failed](QString) { failed = true; });

    job->run();
    algorithm->RemoveObserver(observerId);

    CPPUNIT_ASSERT(job->IsCanceledBeforeResult());
    CPPUNIT_ASSERT_MESSAGE("The algorithm stopped long before its 3 x 200 iterations", canceller.GetIterations() < 50);

    // MatchPoint aborts a stopped run without result, as after the Stop of the views.
    CPPUNIT_ASSERT(!delivered);
    CPPUNIT_ASSERT(failed);

    const auto snapshots = m_Listener->GetSnapshots(job->GetTaskId());
    const bool hasSteps = std::any_of(snapshots.begin(), snapshots.end(),
      [](const mitk::ProgressTaskInfo& info) { return 3u * 200u == info.StepsToDo; });
    const bool hasProgress = std::any_of(snapshots.begin(), snapshots.end(),
      [](const mitk::ProgressTaskInfo& info) { return info.Progress > 0; });
    CPPUNIT_ASSERT_MESSAGE("Steps are the 3 levels times 200 iterations of the algorithm", hasSteps);
    CPPUNIT_ASSERT_MESSAGE("Iterations advance the task", hasProgress);

    delete job;
  }

  void RegistrationJob_CancelBeforeRunSkipsTheRun()
  {
    auto algorithm = ImageAlgorithmType::New();
    auto* job = new QmitkRegistrationJob(algorithm, "cancel before run");
    job->m_spMovingData = CreateBlobImage(13.0);
    job->m_spTargetData = CreateBlobImage(16.0);

    bool delivered = false;
    bool finished = false;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&delivered](mitk::MAPRegistrationWrapper::Pointer, const QmitkRegistrationJob*) { delivered = true; });
    QObject::connect(job, &QmitkRegistrationJob::Finished, [&finished]() { finished = true; });

    m_Service->RequestCancel(job->GetTaskId());
    job->run();

    CPPUNIT_ASSERT(job->IsCanceledBeforeResult());
    CPPUNIT_ASSERT(!delivered);
    CPPUNIT_ASSERT(finished);

    delete job;
  }

  void RegistrationJob_CancelOriginNamesWhoCanceled()
  {
    auto algorithm = ImageAlgorithmType::New();
    auto* byUser = new QmitkRegistrationJob(algorithm, "canceled by the user");
    auto* byClient = new QmitkRegistrationJob(algorithm, "canceled by a client");

    CPPUNIT_ASSERT_MESSAGE("No origin while no cancel was requested", byUser->GetCancelOrigin().empty());

    // As the progress notification does: a click in the Workbench sets no origin.
    m_Service->RequestCancel(byUser->GetTaskId());

    {
      // As a REST request does for its client.
      const mitk::ActionOriginScope scope("REST client");
      m_Service->RequestCancel(byClient->GetTaskId());
    }

    CPPUNIT_ASSERT_EQUAL(std::string(), byUser->GetCancelOrigin());
    CPPUNIT_ASSERT_EQUAL(std::string("REST client"), byClient->GetCancelOrigin());

    delete byUser;
    delete byClient;
  }

  void RegistrationJob_CancelAfterLastIterationDeliversNothing()
  {
    auto algorithm = ImageAlgorithmType::New();
    auto* job = CreateShortImageJob(algorithm.GetPointer());
    const auto id = job->GetTaskId();
    CPPUNIT_ASSERT_MESSAGE("A cancel request reaches the task", this->GetFirstSnapshot(id).Cancelable);

    // No iteration or level event follows the finalization, so the algorithm never hears of this cancel.
    bool finalizing = false;
    const auto observerId = algorithm->AddObserver(::map::events::FinalizingAlgorithmEvent(),
                                                   [this, id, &finalizing](const itk::EventObject&)
                                                   {
                                                     finalizing = true;
                                                     this->m_Service->RequestCancel(id);
                                                   });

    bool delivered = false;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&delivered](mitk::MAPRegistrationWrapper::Pointer, const QmitkRegistrationJob*) { delivered = true; });

    job->run();
    algorithm->RemoveObserver(observerId);

    const bool canceledBeforeResult = job->IsCanceledBeforeResult();
    delete job;

    CPPUNIT_ASSERT_MESSAGE("The run went through all iterations into finalization", finalizing);
    CPPUNIT_ASSERT_MESSAGE("The cancel counts as before the result", canceledBeforeResult);
    CPPUNIT_ASSERT_MESSAGE("A canceled run delivers no registration, even one the algorithm completed", !delivered);
  }

  void RegistrationJob_StoresTheParametersTheRunStartedWith()
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto algorithm = RigidAlgorithmType::New();
    auto* job = CreateShortImageJob(algorithm.GetPointer());
    const auto configured = ParameterHelper::GetParameterValues(*algorithm);

    mitk::MAPRegistrationWrapper::Pointer result;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&result](mitk::MAPRegistrationWrapper::Pointer registration, const QmitkRegistrationJob*) { result = registration; });

    job->run();
    delete job;

    CPPUNIT_ASSERT(result.IsNotNull());
    const auto stored = ParameterHelper::GetStoredParameterValues(*result);

    const auto* iterations = dynamic_cast<const mitk::UIntProperty*>(stored.at("NumberOfIterations").GetPointer());
    CPPUNIT_ASSERT(nullptr != iterations);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A value that was set is stored", 7u, iterations->GetValue());

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Every readable parameter is stored", configured.size(), stored.size());

    for (const auto& [name, value] : configured)
    {
      CPPUNIT_ASSERT_MESSAGE("Stored as configured: " + name, *value == *stored.at(name));
    }
  }

  void RegistrationJob_ReportsProgressAndStopCondition()
  {
    auto algorithm = ImageAlgorithmType::New();
    auto* job = CreateShortImageJob(algorithm.GetPointer());

    CPPUNIT_ASSERT(job->GetStopCondition().empty());
    CPPUNIT_ASSERT(!job->GetRunProgress().m_Fraction.has_value());

    std::vector<QmitkRegistrationJob::RunProgress> reported;
    QObject::connect(job, &QmitkRegistrationJob::AlgorithmIterated,
                     [&reported, job](QString, bool, unsigned long) { reported.push_back(job->GetRunProgress()); });

    job->run();

    CPPUNIT_ASSERT(!reported.empty());

    for (const auto& progress : reported)
    {
      CPPUNIT_ASSERT_EQUAL(3ul, progress.m_Levels.value());
      CPPUNIT_ASSERT(progress.m_Level.value() >= 1 && progress.m_Level.value() <= 3);
      CPPUNIT_ASSERT_EQUAL(7ul, progress.m_MaxIterations.value());
      CPPUNIT_ASSERT(progress.m_Iteration.value() <= 7);
      CPPUNIT_ASSERT(progress.m_Fraction.value() >= 0.0 && progress.m_Fraction.value() <= 1.0);
    }

    CPPUNIT_ASSERT_MESSAGE("Later iterations are further", reported.back().m_Fraction.value() > reported.front().m_Fraction.value());
    CPPUNIT_ASSERT_EQUAL(3ul, reported.back().m_Level.value());
    CPPUNIT_ASSERT_MESSAGE("The optimizer tells why it stopped", !job->GetStopCondition().empty());

    delete job;
  }

  void RegistrationJob_ProgressNeverFallsBack()
  {
    // The multi-resolution PDE algorithms report a level change after each level, the image
    // registration algorithms before it.
    CheckProgressNeverFallsBack<ImageAlgorithmType>("Translation");
    CheckProgressNeverFallsBack<DemonsAlgorithmType>("Demons");
  }

  void RegistrationJob_RegistersPointSetsInWorldCoordinates()
  {
    auto target = CreatePointSet(0.0);
    auto moving = CreatePointSet(0.0);

    // Translated after the points are inserted, so that the stored values stay those of the
    // target while the world points move.
    mitk::Vector3D offset;
    mitk::FillVector3D(offset, 5.0, 0.0, 0.0);
    moving->GetGeometry()->Translate(offset);

    for (mitk::PointSet::PointIdentifier id = 0; id < 4; ++id)
    {
      mitk::PointSet::PointType movingStored, targetStored;
      CPPUNIT_ASSERT(moving->GetPointSet()->GetPoint(id, &movingStored));
      CPPUNIT_ASSERT(target->GetPointSet()->GetPoint(id, &targetStored));
      CPPUNIT_ASSERT_MESSAGE("The moving set stores the values of the target", movingStored.EuclideanDistanceTo(targetStored) < 1e-9);

      const mitk::Point3D targetWorld = target->GetPoint(id);
      const mitk::Point3D movingWorld = moving->GetPoint(id);
      CPPUNIT_ASSERT_MESSAGE("The moving set lies 5 mm along x from the target in world coordinates",
                             std::abs(movingWorld[0] - targetWorld[0] - 5.0) < 1e-9 &&
                               std::abs(movingWorld[1] - targetWorld[1]) < 1e-9 &&
                               std::abs(movingWorld[2] - targetWorld[2]) < 1e-9);
    }

    auto* job = new QmitkRegistrationJob(PointSetAlgorithmType::New(), "world");
    job->m_spMovingData = moving;
    job->m_spTargetData = target;

    mitk::MAPRegistrationWrapper::Pointer result;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&result](mitk::MAPRegistrationWrapper::Pointer registration, const QmitkRegistrationJob*) { result = registration; });

    job->run();
    delete job;

    CPPUNIT_ASSERT(result.IsNotNull());

    for (mitk::PointSet::PointIdentifier id = 0; id < 4; ++id)
    {
      const mitk::Point3D movingWorld = moving->GetPoint(id);
      mitk::Point3D mapped;
      CPPUNIT_ASSERT((result->MapPoint<3, 3>(movingWorld, mapped)));
      CPPUNIT_ASSERT_MESSAGE("A moving point maps onto its target point in world coordinates",
                             mapped.EuclideanDistanceTo(target->GetPoint(id)) < 1e-3);
    }
  }

  void RegistrationJob_RegistersPointSetsWithIdGap()
  {
    auto target = CreatePointSet(0.0);
    auto moving = CreatePointSet(5.0);
    target->RemovePointIfExists(1);
    moving->RemovePointIfExists(1);

    auto* job = new QmitkRegistrationJob(PointSetAlgorithmType::New(), "gap");
    job->m_spMovingData = moving;
    job->m_spTargetData = target;

    mitk::MAPRegistrationWrapper::Pointer result;
    QObject::connect(job, &QmitkRegistrationJob::RegResultIsAvailable,
                     [&result](mitk::MAPRegistrationWrapper::Pointer registration, const QmitkRegistrationJob*) { result = registration; });

    job->run();
    delete job;

    CPPUNIT_ASSERT(result.IsNotNull());

    const mitk::PointSet::PointIdentifier remainingIds[] = { 0, 2, 3 };

    for (const auto id : remainingIds)
    {
      mitk::Point3D mapped;
      CPPUNIT_ASSERT((result->MapPoint<3, 3>(moving->GetPoint(id), mapped)));
      CPPUNIT_ASSERT_MESSAGE("Moving point " + std::to_string(id) + " maps onto its target partner",
                             mapped.EuclideanDistanceTo(target->GetPoint(id)) < 1e-6);
    }
  }

  void FramesRegistrationJob_CountsAsRunAndShowsTask()
  {
    const auto before = QmitkRegistrationJob::GetLiveRunCount();

    auto* job = new QmitkFramesRegistrationJob(ImageAlgorithmType::New(), "Register frames of '4D'");
    const auto id = job->GetTaskId();
    CPPUNIT_ASSERT(0 != id);
    CPPUNIT_ASSERT_EQUAL(before + 1, QmitkRegistrationJob::GetLiveRunCount());

    const auto first = this->GetFirstSnapshot(id);
    CPPUNIT_ASSERT_EQUAL(std::string("Register frames of '4D'"), first.Name);
    CPPUNIT_ASSERT_MESSAGE("Frame registration cannot stop between frames", !first.Cancelable);

    delete job;

    CPPUNIT_ASSERT_EQUAL(before, QmitkRegistrationJob::GetLiveRunCount());
    CPPUNIT_ASSERT(this->IsFinished(id));
  }

  void FramesRegistrationJob_StepsFollowTheCorrectedFrames()
  {
    auto algorithm = ImageAlgorithmType::New();
    LimitIterations(*algorithm);

    auto* job = new QmitkFramesRegistrationJob(algorithm, "frames");
    job->m_spTargetData = CreateBlobTimeSeries({ 16.0, 13.0, 19.0 });
    const auto id = job->GetTaskId();

    bool delivered = false;
    QString error;
    QObject::connect(job, &QmitkFramesRegistrationJob::ResultIsAvailable,
                     [&delivered](mitk::Image::Pointer, const QmitkFramesRegistrationJob*) { delivered = true; });
    QObject::connect(job, &QmitkFramesRegistrationJob::Error, [&error](QString err) { error = err; });

    job->run();

    // Taken before the job is deleted: deleting it finishes the task, and a finished task
    // always shows all its steps as done.
    const auto snapshots = m_Listener->GetSnapshots(id);
    delete job;

    CPPUNIT_ASSERT_MESSAGE("The run failed: " + error.toStdString(), error.isEmpty());
    CPPUNIT_ASSERT(delivered);

    CPPUNIT_ASSERT_MESSAGE("The task has steps", std::any_of(snapshots.begin(), snapshots.end(),
      [](const mitk::ProgressTaskInfo& info) { return 0 != info.StepsToDo; }));

    for (const auto& info : snapshots)
    {
      if (0 != info.StepsToDo)
        CPPUNIT_ASSERT_EQUAL_MESSAGE("One step per frame registered onto frame 0", 2u, info.StepsToDo);
    }

    const auto reached = [&snapshots](unsigned int progress)
    {
      return std::any_of(snapshots.begin(), snapshots.end(),
        [progress](const mitk::ProgressTaskInfo& info) { return !info.Finished && progress == info.Progress; });
    };

    CPPUNIT_ASSERT_MESSAGE("The first corrected frame is one step", reached(1));
    CPPUNIT_ASSERT_MESSAGE("The last corrected frame completes the task", reached(2));
  }

  void MappingJob_TaskIsIndeterminateAndNotCancelable()
  {
    auto* job = CreatePointSetMappingJob("Map 'points' as 'mapped'");
    const auto id = job->GetTaskId();
    CPPUNIT_ASSERT(0 != id);

    const auto first = this->GetFirstSnapshot(id);
    CPPUNIT_ASSERT_EQUAL(std::string("Map 'points' as 'mapped'"), first.Name);
    CPPUNIT_ASSERT_EQUAL(mitk::ProgressTask::Indeterminate, first.StepsToDo);
    CPPUNIT_ASSERT(!first.Cancelable);

    mitk::BaseData::Pointer result;
    QObject::connect(job, &QmitkMappingJob::MapResultIsAvailable,
                     [&result](mitk::BaseData::Pointer data, const QmitkMappingJob*) { result = data; });

    job->run();
    CPPUNIT_ASSERT(result.IsNotNull());

    delete job;
    CPPUNIT_ASSERT(this->IsFinished(id));
  }

  void MappingJob_ReleasesItsUseWhenDone()
  {
    auto* job = CreatePointSetMappingJob("releases its use");
    auto* wrapper = dynamic_cast<mitk::MAPRegistrationWrapper*>(job->m_spRegNode->GetData());

    bool mapped = false;
    QObject::connect(job, &QmitkMappingJob::MapResultIsAvailable,
                     [&mapped](mitk::BaseData::Pointer, const QmitkMappingJob*) { mapped = true; });

    std::thread worker([job]() { job->run(); });
    worker.join();
    CPPUNIT_ASSERT(mapped);

    // A use guard the job kept would refuse this for as long as the registration exists.
    CPPUNIT_ASSERT_NO_THROW(mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, mitk::RigidTransformParameters(), "a test"));

    delete job;
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkRegistrationJob)
