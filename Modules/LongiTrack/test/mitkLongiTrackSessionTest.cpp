/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkLongiTrackLogCapture.h"
#include "mitkLongiTrackStubBackend.h"

#include <mitkLongiTrackSession.h>

#include <mitkCoreServices.h>
#include <mitkIProgressListener.h>
#include <mitkIProgressService.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkMacro.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QStringList>
#include <QTimer>

#include <algorithm>
#include <mutex>

namespace
{
  using mitk::LongiTrack::Case;
  using mitk::LongiTrack::PointState;
  using mitk::LongiTrack::Session;
  using mitk::LongiTrack::Test::StubBackend;
  using namespace std::chrono_literals;

  /** Records every snapshot of every task, as the Workbench's progress cards see them. */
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

    /** The id of a running, cancelable LongiTrack task, or 0. */
    mitk::ProgressTaskId FindRunningCall() const
    {
      std::scoped_lock lock(m_Mutex);

      for (const auto& info : m_Snapshots)
      {
        if (info.Cancelable && !info.Finished && 0 == info.Name.rfind("LongiTrack:", 0))
          return info.Id;
      }

      return 0;
    }

  private:
    mutable std::mutex m_Mutex;
    std::vector<mitk::ProgressTaskInfo> m_Snapshots;
  };

  constexpr unsigned int SizeX = 12;
  constexpr unsigned int SizeY = 10;
  constexpr unsigned int SizeZ = 8;

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { SizeX, SizeY, SizeZ };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<short*>(accessor.GetData()), SizeX * SizeY * SizeZ, short(0));
    }

    mitk::Point3D origin;
    origin[0] = 1.0;
    origin[1] = 2.0;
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

  /** Processes events until the session is idle; false on timeout. */
  bool WaitUntilIdle(Session* session, int timeoutMs = 10000)
  {
    if (!session->IsBusy())
      return true;

    QEventLoop loop;
    QObject::connect(session, &Session::BusyChanged, &loop, [&loop](bool busy) { if (!busy) loop.quit(); });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    return !session->IsBusy();
  }

  mitk::Label::PixelType VoxelAt(const mitk::MultiLabelSegmentation* segmentation, unsigned int x, unsigned int y, unsigned int z)
  {
    mitk::ImagePixelReadAccessor<mitk::Label::PixelType, 3> accessor(segmentation->GetGroupImage(0));
    itk::Index<3> index = { { static_cast<itk::IndexValueType>(x), static_cast<itk::IndexValueType>(y), static_cast<itk::IndexValueType>(z) } };
    return accessor.GetPixelByIndex(index);
  }
}

/** Backend calls run off the UI thread, and the case does not change while one runs. */
class mitkLongiTrackSessionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackSessionTestSuite);
  MITK_TEST(PropagateConvertsThroughTheScanFiles);
  MITK_TEST(PropagateKeepsAClippedProposal);
  MITK_TEST(PropagateAndRepropagateAnnounceApart);
  MITK_TEST(SegmentRecordsTheModelThatRan);
  MITK_TEST(QualityMapsToBackendParameters);
  MITK_TEST(SegmentSendsSegmentBaselineAndTransfersMasks);
  MITK_TEST(ChainEndingOnTheFollowupSegmentsTheStartFromItself);
  MITK_TEST(CaseRefusesChangesDuringACall);
  MITK_TEST(CancelEndsTheBusyStateQuickly);
  MITK_TEST(SegmentationAppliesMasksComputedBeforeCancel);
  MITK_TEST(SegmentKeepsMasksComputedBeforeAFailure);
  MITK_TEST(AFailureNamesNoSourceFile);
  MITK_TEST(SegmentGoesOnPastARejectedLesion);
  MITK_TEST(NodeRemovedDuringACallDiscardsTheResult);
  MITK_TEST(NodeRemovedDuringACallEndsTheCallQuickly);
  MITK_TEST(NodeRemovedWhileIdleClosesTheSession);
  MITK_TEST(PairSwitchReleasesScansThatLeave);
  MITK_TEST(ProgressIsForwarded);
  MITK_TEST(CallsNeedABackend);
  MITK_TEST(AMaskEditedDuringSegmentIsKept);
  MITK_TEST(APointMovedDuringSegmentDiscardsTheResult);
  MITK_TEST(DataOfAnotherKindClosesTheSession);
  MITK_TEST(ChangedImageGetsANewScanFile);
  MITK_TEST(WritingAheadNeverMakesTheSessionBusy);
  MITK_TEST(SessionEndRemovesItsFolder);
  MITK_TEST(WritesEveryTimepointAheadWithoutACall);
  MITK_TEST(AnAppendedTimepointIsWrittenAheadAfterTheRest);
  MITK_TEST(ACancelBeforeTheBackendEndsTheCall);
  MITK_TEST(SegmentPassesTheScanShapes);
  MITK_TEST(SessionEndCancelsARunningRelease);
  MITK_TEST(ACancelOfTheTaskEndsTheCall);
  MITK_TEST(CancelFromTheViewMarksTheTask);
  MITK_TEST(ACallStartedFromAFinisherSignalStaysBusy);
  CPPUNIT_TEST_SUITE_END();

  QCoreApplication* m_App = nullptr;
  mitk::IProgressService* m_ProgressService = nullptr;
  std::unique_ptr<RecordingListener> m_Tasks;
  std::unique_ptr<mitk::LongiTrack::Test::LogCapture> m_Log;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::vector<mitk::DataNode::Pointer> m_ImageNodes;
  std::shared_ptr<StubBackend> m_Backend;
  std::unique_ptr<Session> m_Session;

  Case* GetCase() const
  {
    return m_Session->GetCase();
  }

  /** Waits until as many files were written ahead. False, with a log line, if
   *  the real temp drive lacks the room, so that writing ahead is off. */
  bool WaitForFilesWrittenAhead(std::size_t count)
  {
    const auto contains = [](const std::vector<std::string>& lines, const std::string& text)
      {
        return static_cast<std::size_t>(std::count_if(lines.begin(), lines.end(),
          [&text](const std::string& line) { return std::string::npos != line.find(text); }));
      };

    CPPUNIT_ASSERT(m_Log->WaitUntil([&](const std::vector<std::string>& lines)
      {
        return contains(lines, "(ahead)") >= count || contains(lines, "not writing ahead") > 0;
      }));

    const auto refusal = m_Log->Get("not writing ahead");
    if (!refusal.empty())
    {
      MITK_INFO << "Writing ahead was not checked: " << refusal.front();
      return false;
    }

    return true;
  }

  mitk::LongiTrack::LesionUID PromptProposeAccept(std::size_t pair, const mitk::Point3D& point)
  {
    const auto lesion = this->GetCase()->Prompt(pair, point);
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    this->GetCase()->Accept(lesion, pair + 1);
    return lesion;
  }

public:
  void setUp() override
  {
    static int argc = 0;
    m_App = new QCoreApplication(argc, nullptr);

    m_ProgressService = mitk::CoreServices::GetProgressService();
    CPPUNIT_ASSERT(nullptr != m_ProgressService);
    m_Tasks = std::make_unique<RecordingListener>();
    m_ProgressService->AddListener(m_Tasks.get());

    // Before the session, whose thread logs from its first job on.
    m_Log = std::make_unique<mitk::LongiTrack::Test::LogCapture>();

    m_Storage = mitk::StandaloneDataStorage::New();
    m_ImageNodes = { AddImage(m_Storage, "TP A", 0.0), AddImage(m_Storage, "TP B", 10.0), AddImage(m_Storage, "TP C", 20.0) };
    m_Session = std::make_unique<Session>(Case::Create(m_Storage, { m_ImageNodes[0], m_ImageNodes[1], m_ImageNodes[2] }, "patient"));
    m_Backend = std::make_shared<StubBackend>();
    m_Session->SetBackend(m_Backend);
  }

  void tearDown() override
  {
    m_Session.reset();
    m_Log.reset();
    m_Backend.reset();
    m_ImageNodes.clear();
    m_Storage = nullptr;

    // tearDown also runs when setUp failed before the service was found.
    if (nullptr != m_ProgressService)
    {
      m_ProgressService->RemoveListener(m_Tasks.get());
      mitk::CoreServices::Unget(m_ProgressService);
      m_ProgressService = nullptr;
    }
    m_Tasks.reset();

    delete m_App;
    m_App = nullptr;
  }

  /** Starts a Propagate that waits for 30 s and returns its task's id once the task shows. */
  mitk::ProgressTaskId StartALongPropagate()
  {
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Backend->AddDelay("Propagate", 30000ms);
    m_Session->Propagate();

    QElapsedTimer timer;
    timer.start();
    while (0 == m_Tasks->FindRunningCall() && timer.elapsed() < 5000)
      m_App->processEvents(QEventLoop::AllEvents, 10);

    return m_Tasks->FindRunningCall();
  }

  void ACancelOfTheTaskEndsTheCall()
  {
    const auto id = this->StartALongPropagate();
    CPPUNIT_ASSERT_MESSAGE("the call shows as a cancelable task", 0 != id);
    CPPUNIT_ASSERT(m_Backend->WaitForCall("Propagate"));

    QElapsedTimer timer;
    timer.start();
    m_ProgressService->RequestCancel(id);

    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get(), 5000));
    CPPUNIT_ASSERT_MESSAGE("the busy state ends within 1 s of the cancel", timer.elapsed() < 1000);
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(this->GetCase()->GetLesions().front(), 1).has_value());
    CPPUNIT_ASSERT(m_Tasks->GetSnapshots(id).back().Finished);
  }

  void CancelFromTheViewMarksTheTask()
  {
    const auto id = this->StartALongPropagate();
    CPPUNIT_ASSERT_MESSAGE("the call shows as a cancelable task", 0 != id);
    CPPUNIT_ASSERT(m_Backend->WaitForCall("Propagate"));

    m_Session->Cancel();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get(), 5000));

    const auto snapshots = m_Tasks->GetSnapshots(id);
    CPPUNIT_ASSERT(snapshots.back().Finished);
    CPPUNIT_ASSERT(std::any_of(snapshots.begin(), snapshots.end(), [](const auto& snapshot) { return snapshot.CancelRequested; }));
  }

  void PropagateConvertsThroughTheScanFiles()
  {
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(m_Session->IsBusy());
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    const auto prepare = m_Backend->GetCalls("PrepareScans");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), prepare.size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), prepare.front().Scans.size());

    const auto propagate = m_Backend->GetCalls("Propagate");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), propagate.size());
    CPPUNIT_ASSERT(prepare.front().Scans == propagate.front().Scans);
    const mitk::LongiTrack::ScanShape shape = { SizeZ, SizeY, SizeX };
    CPPUNIT_ASSERT(shape == propagate.front().Shape);

    // World (4,5,3) is voxel (x,y,z) = (3,3,3) of the first timepoint, sent as (z,y,x).
    const auto& sent = propagate.front().Points.front();
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, sent[0], 1e-4);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, sent[1], 1e-4);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, sent[2], 1e-4);

    // The same voxel on the follow-up lies 10 mm further in z.
    const auto entry = this->GetCase()->GetEntry(lesion, 1).value();
    CPPUNIT_ASSERT(PointState::Proposed == entry.State);
    CPPUNIT_ASSERT(MakePoint(4, 5, 13).EuclideanDistanceTo(entry.Proposal.value()) < 1e-3);
  }

  void PropagateKeepsAClippedProposal()
  {
    m_Backend->OutOfBoundsFor = [](const mitk::LongiTrack::ScanIndex&) { return true; };
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT(this->GetCase()->GetEntry(lesion, 1)->ProposalOutOfBounds);
  }

  void PropagateAndRepropagateAnnounceApart()
  {
    int announced = 0;
    QStringList repropagated;
    QObject::connect(m_Session.get(), &Session::Propagated, [&announced]() { ++announced; });
    QObject::connect(m_Session.get(), &Session::Repropagated, [&repropagated](const QString& lesion) { repropagated << lesion; });

    const auto lesion = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    CPPUNIT_ASSERT_EQUAL(1, announced);
    CPPUNIT_ASSERT(repropagated.isEmpty());

    this->GetCase()->Unlock(lesion, 0);
    this->GetCase()->Accept(lesion, 0);
    m_Session->Repropagate(lesion);
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT_MESSAGE("Re-propagate concerns the focused lesion only", 1 == announced);
    CPPUNIT_ASSERT_MESSAGE("its outcome is announced for its lesion", QStringList{ QString::fromStdString(lesion) } == repropagated);
  }

  void SegmentRecordsTheModelThatRan()
  {
    m_Backend->ModelLocation = "stub/model@3";
    m_Backend->Model = mitk::LongiTrack::ModelInfo{ "Stub", "/models/stub", "cpu" };
    this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    for (std::size_t timepoint = 0; timepoint < 2; ++timepoint)
    {
      const auto provenance = mitk::LongiTrack::ReadMaskProvenance(this->GetCase()->GetSegmentation(timepoint)->GetLabel(1)).value();
      CPPUNIT_ASSERT_EQUAL(std::string("stub/model@3"), provenance.RequestedLocation);
      CPPUNIT_ASSERT_EQUAL(std::string("Stub"), provenance.ModelName);
      CPPUNIT_ASSERT_EQUAL(std::string("/models/stub"), provenance.ModelFolder);
    }
  }

  void QualityMapsToBackendParameters()
  {
    m_Session->SetQuality(mitk::LongiTrack::Quality::Fastest);
    const auto lesion = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT(!m_Backend->GetCalls("Propagate").back().RefinementSteps.has_value());
    CPPUNIT_ASSERT(m_Backend->GetCalls("Track").back().DisableTestTimeAugmentation);
    CPPUNIT_ASSERT(!mitk::LongiTrack::ReadMaskProvenance(this->GetCase()->GetSegmentation(1)->GetLabel(1)).value().TestTimeAugmentation);

    m_Session->SetQuality(mitk::LongiTrack::Quality::Balanced);
    this->GetCase()->Unlock(lesion, 0);
    this->GetCase()->Accept(lesion, 0);
    m_Session->Repropagate(lesion);
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT_EQUAL(10u, m_Backend->GetCalls("Propagate").back().RefinementSteps.value());

    this->GetCase()->Accept(lesion, 1);
    m_Session->Segment({ this->GetCase()->GetResegmentationRequest(lesion, 0) });
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT(!m_Backend->GetCalls("Track").back().DisableTestTimeAugmentation);
  }

  void SegmentSendsSegmentBaselineAndTransfersMasks()
  {
    const auto lesion = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    auto tracks = m_Backend->GetCalls("Track");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), tracks.size());
    CPPUNIT_ASSERT_MESSAGE("the first pair segments the lesion's start", tracks.back().SegmentBaseline);

    // The stub's box covers voxels 2..4 around (3,3,3) on both timepoints.
    for (std::size_t tp = 0; tp < 2; ++tp)
    {
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(this->GetCase()->GetSegmentation(tp), 3, 3, 3));
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(this->GetCase()->GetSegmentation(tp), 2, 4, 2));
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(this->GetCase()->GetSegmentation(tp), 5, 3, 3));
      CPPUNIT_ASSERT_EQUAL(27ull, this->GetCase()->GetEntry(lesion, tp)->Basis.value().Snapshot.Voxels);
    }

    m_Session->SetActivePair(1);
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    this->GetCase()->ApplyPropagation(1, { { lesion, MakePoint(4, 5, 23) } });
    this->GetCase()->Accept(lesion, 2);
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(1));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    tracks = m_Backend->GetCalls("Track");
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), tracks.size());
    CPPUNIT_ASSERT_MESSAGE("a continuing lesion is segmented on the follow-up only", !tracks.back().SegmentBaseline);
  }

  void ChainEndingOnTheFollowupSegmentsTheStartFromItself()
  {
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    this->GetCase()->MarkAbsent(lesion, 1);
    const auto preparedBefore = m_Backend->GetCalls("PrepareScans").size();

    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    const auto tracks = m_Backend->GetCalls("Track");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), tracks.size());
    CPPUNIT_ASSERT_MESSAGE("the start's scan is paired with itself", tracks.back().Scans.at(0) == tracks.back().Scans.at(1));
    CPPUNIT_ASSERT(tracks.back().Points.at(0) == tracks.back().Points.at(1));
    CPPUNIT_ASSERT(!tracks.back().SegmentBaseline);

    // Voxel (3,3,3) of the first timepoint, as in the paired case; the follow-up keeps no mask.
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(this->GetCase()->GetSegmentation(0), 3, 3, 3));
    CPPUNIT_ASSERT_EQUAL(27ull, this->GetCase()->GetEntry(lesion, 0)->Basis.value().Snapshot.Voxels);
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(lesion, 0)->Basis->FollowupPoint.has_value());
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(lesion, 1)->Basis.has_value());

    const auto prepared = m_Backend->GetCalls("PrepareScans");
    for (auto i = preparedBefore; i < prepared.size(); ++i)
      CPPUNIT_ASSERT(prepared[i].Scans.size() <= 1);
  }

  void CaseRefusesChangesDuringACall()
  {
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Backend->AddDelay("Propagate", 5000ms);
    m_Session->Propagate();
    CPPUNIT_ASSERT(m_Session->IsBusy());

    CPPUNIT_ASSERT_THROW(this->GetCase()->Prompt(0, MakePoint(2, 2, 2)), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(this->GetCase()->DeleteLesion(lesion), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(this->GetCase()->Unlock(lesion, 0), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(m_Session->SetActivePair(1), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(m_Session->Propagate(), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_NO_THROW(this->GetCase()->GetLesions());

    m_Session->Cancel();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT_NO_THROW(this->GetCase()->Unlock(lesion, 0));
  }

  void CancelEndsTheBusyStateQuickly()
  {
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Backend->AddDelay("Propagate", 30000ms);
    m_Session->Propagate();

    // Let the call reach the backend before cancelling it.
    QElapsedTimer started;
    started.start();
    while (m_Backend->GetCalls("Propagate").empty() && started.elapsed() < 5000)
      m_App->processEvents(QEventLoop::AllEvents, 10);

    QElapsedTimer timer;
    timer.start();
    m_Session->Cancel();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get(), 5000));
    CPPUNIT_ASSERT_MESSAGE("the busy state ends within 1 s of Cancel", timer.elapsed() < 1000);

    CPPUNIT_ASSERT_MESSAGE("a cancelled propagation proposes nothing", !this->GetCase()->GetEntry(lesion, 1).has_value());
  }

  void SegmentationAppliesMasksComputedBeforeCancel()
  {
    const auto first = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    const auto second = this->PromptProposeAccept(0, MakePoint(9, 8, 6));

    m_Backend->AddDelay("Track", 0ms);
    m_Backend->AddDelay("Track", 30000ms);
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));

    QElapsedTimer started;
    started.start();
    while (m_Backend->GetCalls("Track").size() < 2 && started.elapsed() < 5000)
      m_App->processEvents(QEventLoop::AllEvents, 10);

    m_Session->Cancel();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT(this->GetCase()->GetEntry(first, 1)->Basis.has_value());
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(second, 1)->Basis.has_value());
  }

  void SegmentKeepsMasksComputedBeforeAFailure()
  {
    const auto first = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    const auto second = this->PromptProposeAccept(0, MakePoint(9, 8, 6));

    QStringList failures;
    int segmented = 0;
    QObject::connect(m_Session.get(), &Session::Failed, [&failures](const QString& message) { failures << message; });
    QObject::connect(m_Session.get(), &Session::Segmented, [&segmented]() { ++segmented; });

    m_Backend->FailCall("Track", 2, []() { mitkThrowException(mitk::LongiTrack::WorkerExitedException) << "gone"; });
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT_MESSAGE("computed before the failure", this->GetCase()->GetEntry(first, 1)->Basis.has_value());
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(second, 1)->Basis.has_value());
    CPPUNIT_ASSERT_EQUAL(1, segmented);
    CPPUNIT_ASSERT_EQUAL(qsizetype(1), failures.size());
    CPPUNIT_ASSERT_MESSAGE(failures.front().toStdString(), failures.front().contains("gone"));
  }

  void AFailureNamesNoSourceFile()
  {
    QStringList failures;
    QObject::connect(m_Session.get(), &Session::Failed, [&failures](const QString& message) { failures << message; });

    // As a full disk fails a write in ITK: a plain itk::ExceptionObject, whose what() names the source file.
    m_Backend->FailCall("Propagate", 1, []() { throw itk::ExceptionObject(__FILE__, __LINE__, "The disk is full.", "Test"); });
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT_EQUAL(qsizetype(1), failures.size());
    CPPUNIT_ASSERT_EQUAL(std::string("The disk is full."), failures.front().toStdString());
  }

  void SegmentGoesOnPastARejectedLesion()
  {
    const auto first = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    const auto second = this->PromptProposeAccept(0, MakePoint(9, 8, 6));

    QStringList failures;
    QObject::connect(m_Session.get(), &Session::Failed, [&failures](const QString& message) { failures << message; });

    m_Backend->FailCall("Track", 1, []() { mitkThrowException(mitk::LongiTrack::BackendRequestException) << "no lesion"; });
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(first, 1)->Basis.has_value());
    CPPUNIT_ASSERT_MESSAGE("a rejection concerns its lesion alone", this->GetCase()->GetEntry(second, 1)->Basis.has_value());
    CPPUNIT_ASSERT_EQUAL(qsizetype(1), failures.size());
    CPPUNIT_ASSERT_MESSAGE(failures.front().toStdString(), failures.front().contains("L1: no lesion"));
  }

  void NodeRemovedDuringACallDiscardsTheResult()
  {
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    QString closedReason;
    QObject::connect(m_Session.get(), &Session::Closed, [&closedReason](const QString& reason) { closedReason = reason; });

    m_Backend->AddDelay("Propagate", 500ms);
    m_Session->Propagate();
    m_Storage->Remove(this->GetCase()->GetSegmentationNode(2));
    CPPUNIT_ASSERT_MESSAGE("the session stays open until the call returns", !m_Session->IsClosed());

    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT(m_Session->IsClosed());
    CPPUNIT_ASSERT(closedReason.contains("removed"));
    CPPUNIT_ASSERT_MESSAGE("the result was discarded", !this->GetCase()->GetEntry(lesion, 1).has_value());
    CPPUNIT_ASSERT_THROW(m_Session->Propagate(), mitk::LongiTrack::Exception);
  }

  void NodeRemovedDuringACallEndsTheCallQuickly()
  {
    const auto lesion = this->GetCase()->Prompt(0, MakePoint(4, 5, 3));

    m_Backend->AddDelay("Propagate", 30000ms);
    m_Session->Propagate();
    CPPUNIT_ASSERT(m_Backend->WaitForCall("Propagate"));

    QElapsedTimer timer;
    timer.start();
    m_Storage->Remove(this->GetCase()->GetSegmentationNode(2));

    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get(), 5000));
    CPPUNIT_ASSERT_MESSAGE("the busy state ends within 1 s of the removal", timer.elapsed() < 1000);
    CPPUNIT_ASSERT(m_Session->IsClosed());
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(lesion, 1).has_value());
  }

  void NodeRemovedWhileIdleClosesTheSession()
  {
    bool closed = false;
    QObject::connect(m_Session.get(), &Session::Closed, [&closed]() { closed = true; });

    m_Storage->Remove(m_ImageNodes[1]);
    CPPUNIT_ASSERT(closed);
    CPPUNIT_ASSERT(m_Session->IsClosed());

    CPPUNIT_ASSERT_NO_THROW(m_Storage->Remove(m_ImageNodes[0]));
  }

  void PairSwitchReleasesScansThatLeave()
  {
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    const auto pair0Scans = m_Backend->GetCalls("PrepareScans").front().Scans;

    m_Session->SetActivePair(1);
    CPPUNIT_ASSERT_MESSAGE("the release makes nothing busy", !m_Session->IsBusy());
    CPPUNIT_ASSERT(m_Backend->WaitForCall("ReleaseScan"));

    const auto releases = m_Backend->GetCalls("ReleaseScan");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), releases.size());
    CPPUNIT_ASSERT_MESSAGE("the first timepoint leaves the pair", pair0Scans[0] == releases.front().Scans.front());

    // A call runs after any release the switch queued.
    m_Session->SetActivePair(1);
    this->GetCase()->Prompt(1, MakePoint(4, 5, 13));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Backend->GetCalls("ReleaseScan").size());
  }

  void ProgressIsForwarded()
  {
    QStringList messages;
    QObject::connect(m_Session.get(), &Session::Progress, [&messages](const QString& message) { messages << message; });

    m_Backend->SetProgressMessage("Registering...");
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT(messages.contains("Registering..."));
  }

  void CallsNeedABackend()
  {
    m_Session->SetBackend(nullptr);
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    CPPUNIT_ASSERT_THROW(m_Session->Propagate(), mitk::LongiTrack::Exception);
    CPPUNIT_ASSERT_NO_THROW(m_Session->SetActivePair(1));
    CPPUNIT_ASSERT(!m_Session->IsBusy());
  }

  void AMaskEditedDuringSegmentIsKept()
  {
    const auto lesion = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    QString failure;
    int segmented = 0;
    QObject::connect(m_Session.get(), &Session::Failed, [&failure](const QString& message) { failure = message; });
    QObject::connect(m_Session.get(), &Session::Segmented, [&segmented]() { ++segmented; });

    m_Backend->AddDelay("Track", 500ms);
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));

    // The user paints the follow-up's lesion while the backend computes.
    auto* groupImage = this->GetCase()->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[(6 * SizeY + 8) * SizeX + 9] = 1;
    }
    groupImage->Modified();

    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT_EQUAL(1, segmented);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the edit stays", mitk::Label::PixelType(1), VoxelAt(this->GetCase()->GetSegmentation(1), 9, 8, 6));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the result for it is dropped", mitk::Label::PixelType(0), VoxelAt(this->GetCase()->GetSegmentation(1), 3, 3, 3));
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(lesion, 1)->Basis.has_value());
    CPPUNIT_ASSERT_MESSAGE("the baseline's mask was not edited", this->GetCase()->GetEntry(lesion, 0)->Basis.has_value());
    CPPUNIT_ASSERT_MESSAGE(failure.toStdString(), failure.contains("edited during the call"));
  }

  void APointMovedDuringSegmentDiscardsTheResult()
  {
    const auto lesion = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    m_Backend->AddDelay("Track", 300ms);
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));

    // Busy cases refuse actions, but an outside edit of the record cannot
    // be refused; it stands for any change of the points during the call.
    auto entry = this->GetCase()->GetEntry(lesion, 1).value();
    entry.Point = MakePoint(5, 5, 13);
    for (const auto& label : this->GetCase()->GetSegmentation(1)->GetLabels())
    {
      if (label->GetTrackingUID() == lesion)
        mitk::LongiTrack::WriteLesionEntry(entry, label);
    }

    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(lesion, 1)->Basis.has_value());
    CPPUNIT_ASSERT(!this->GetCase()->GetEntry(lesion, 0)->Basis.has_value());
  }

  void DataOfAnotherKindClosesTheSession()
  {
    QString reason;
    QObject::connect(m_Session.get(), &Session::Closed, [&reason](const QString& why) { reason = why; });

    this->GetCase()->GetSegmentationNode(1)->SetData(mitk::Image::New());
    CPPUNIT_ASSERT(m_Session->IsClosed());
    CPPUNIT_ASSERT_MESSAGE(reason.toStdString(), reason.contains("no segmentation"));
  }

  void ChangedImageGetsANewScanFile()
  {
    const auto lesion = this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    const auto oldPath = m_Backend->GetCalls("PrepareScans").front().Scans.at(0);

    m_ImageNodes[0]->GetData()->Modified();

    this->GetCase()->Unlock(lesion, 0);
    this->GetCase()->Accept(lesion, 0);
    m_Session->Repropagate(lesion);
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    const auto releases = m_Backend->GetCalls("ReleaseScan");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the backend releases the outdated scan", std::size_t(1), releases.size());
    CPPUNIT_ASSERT(oldPath == releases.front().Scans.front());

    const auto prepares = m_Backend->GetCalls("PrepareScans");
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), prepares.size());
    const auto newPath = prepares.back().Scans.at(0);
    CPPUNIT_ASSERT(oldPath != newPath);
    CPPUNIT_ASSERT(newPath == m_Backend->GetCalls("Propagate").back().Scans.at(0));
  }

  void WritingAheadNeverMakesTheSessionBusy()
  {
    CPPUNIT_ASSERT(!m_Session->IsBusy());
    CPPUNIT_ASSERT(!this->GetCase()->IsBusy());
    CPPUNIT_ASSERT_NO_THROW(m_Session->SetActivePair(1));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
  }

  void SessionEndRemovesItsFolder()
  {
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    const auto folder = m_Backend->GetCalls("PrepareScans").front().Scans.front().parent_path();
    CPPUNIT_ASSERT(fs::is_directory(folder));

    m_Session.reset();
    CPPUNIT_ASSERT(!fs::exists(folder));
  }

  void WritesEveryTimepointAheadWithoutACall()
  {
    if (!this->WaitForFilesWrittenAhead(3))
      return;

    const auto lines = m_Log->Get("wrote ");
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), lines.size());

    // Labelled by number, not by the nodes' names; the images carry no date.
    const std::vector<std::string> labels = { "TP1", "TP2", "TP3" };
    for (std::size_t i = 0; i < labels.size(); ++i)
      CPPUNIT_ASSERT_MESSAGE(lines[i], std::string::npos != lines[i].find("wrote " + labels[i] + " (ahead)"));

    CPPUNIT_ASSERT(m_Backend->GetCalls().empty());
  }

  void AnAppendedTimepointIsWrittenAheadAfterTheRest()
  {
    if (!this->WaitForFilesWrittenAhead(3))
      return;

    this->GetCase()->AppendTimepoint(AddImage(m_Storage, "TP D", 30.0));
    CPPUNIT_ASSERT(m_Log->WaitFor("wrote TP4 (ahead)"));
  }

  void ACancelBeforeTheBackendEndsTheCall()
  {
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
    const auto prepared = m_Backend->GetCalls("PrepareScans").size();

    // The pair switch's release holds the session thread, as a file being
    // written ahead would.
    m_Backend->AddDelay("ReleaseScan", 30000ms);
    m_Session->SetActivePair(1);
    CPPUNIT_ASSERT(m_Backend->WaitForCall("ReleaseScan"));

    this->GetCase()->Prompt(1, MakePoint(4, 5, 13));
    m_Session->Propagate();
    m_Session->Cancel();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    CPPUNIT_ASSERT_EQUAL(prepared, m_Backend->GetCalls("PrepareScans").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Backend->GetCalls("Propagate").size());
  }

  void SegmentPassesTheScanShapes()
  {
    this->PromptProposeAccept(0, MakePoint(4, 5, 3));
    m_Session->Segment(this->GetCase()->GetSegmentationRequests(0));
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    const auto track = m_Backend->GetCalls("Track").back();
    const mitk::LongiTrack::ScanShape expected = { SizeZ, SizeY, SizeX };
    CPPUNIT_ASSERT(expected == track.BaselineShape);
    CPPUNIT_ASSERT(expected == track.Shape);
  }

  void SessionEndCancelsARunningRelease()
  {
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));
    m_Session->Propagate();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));

    // A release runs between calls, so the session is not busy meanwhile.
    m_Backend->AddDelay("ReleaseScan", 30000ms);
    m_Session->SetActivePair(1);
    CPPUNIT_ASSERT(m_Backend->WaitForCall("ReleaseScan"));
    CPPUNIT_ASSERT(!m_Session->IsBusy());

    QElapsedTimer timer;
    timer.start();
    m_Session.reset();
    CPPUNIT_ASSERT_MESSAGE("the release ended with the session", timer.elapsed() < 5000);
  }

  void ACallStartedFromAFinisherSignalStaysBusy()
  {
    this->GetCase()->Prompt(0, MakePoint(4, 5, 3));

    // The first call fails at once; the one its failure starts runs until cancelled.
    m_Backend->FailCall("Propagate", 1, []() { mitkThrowException(mitk::LongiTrack::WorkerExitedException) << "gone"; });
    m_Backend->AddDelay("Propagate", 30000ms);

    bool restarted = false;
    QObject::connect(m_Session.get(), &Session::Failed, m_Session.get(), [this, &restarted](const QString&)
      {
        if (!restarted)
        {
          restarted = true;
          m_Session->Propagate();
        }
      }, Qt::DirectConnection);

    std::vector<std::pair<bool, bool>> announced;
    QObject::connect(m_Session.get(), &Session::BusyChanged, m_Session.get(),
      [this, &announced](bool busy) { announced.emplace_back(busy, m_Session->IsBusy()); }, Qt::DirectConnection);

    m_Session->Propagate();
    WaitUntilIdle(m_Session.get(), 2000);
    CPPUNIT_ASSERT(m_Backend->WaitForCall("Propagate", 2));

    const bool idleWhileBusy = std::any_of(announced.begin(), announced.end(), [](const auto& entry) { return !entry.first && entry.second; });
    CPPUNIT_ASSERT_MESSAGE("no \"not busy\" while the call started from the finisher runs", !idleWhileBusy);
    CPPUNIT_ASSERT(m_Session->IsBusy());

    m_Session->Cancel();
    CPPUNIT_ASSERT(WaitUntilIdle(m_Session.get()));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackSession)
