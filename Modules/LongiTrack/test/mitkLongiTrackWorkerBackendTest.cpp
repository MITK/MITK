/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackClient.h>
#include <mitkLongiTrackWorkerBackend.h>

#include <mitkImageReadAccessor.h>
#include <mitkIOUtil.h>
#include <mitkLabel.h>
#include <mitkPythonHelper.h>
#include <mitkPythonWorker.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <nlohmann/json.hpp>

#include <itksys/SystemTools.hxx>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <sstream>
#include <thread>

namespace
{
  using mitk::LongiTrack::ClientState;
  using mitk::LongiTrack::ScanIndex;
  using mitk::LongiTrack::ScanShape;
  using mitk::LongiTrack::WorkerBackend;
  using Clock = std::chrono::steady_clock;
  using namespace std::chrono_literals;

  std::string ReadFile(const fs::path& path)
  {
    std::ifstream file(path);
    if (!file)
      CPPUNIT_FAIL("Cannot open " + path.string());

    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
  }

  std::string ToUtf8(const fs::path& path)
  {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
  }

  double SecondsSince(Clock::time_point start)
  {
    return std::chrono::duration<double>(Clock::now() - start).count();
  }

  std::size_t CountOnes(const mitk::Image* image)
  {
    mitk::ImageReadAccessor accessor(image);
    const auto* voxels = static_cast<const mitk::Label::PixelType*>(accessor.GetData());
    const std::size_t count = std::size_t(image->GetDimension(0)) * image->GetDimension(1) * image->GetDimension(2);
    return static_cast<std::size_t>(std::count(voxels, voxels + count, mitk::Label::PixelType(1)));
  }

  mitk::Label::PixelType VoxelAt(const mitk::Image* image, unsigned int x, unsigned int y, unsigned int z)
  {
    mitk::ImageReadAccessor accessor(image);
    const auto* voxels = static_cast<const mitk::Label::PixelType*>(accessor.GetData());
    return voxels[(std::size_t(z) * image->GetDimension(1) + y) * image->GetDimension(0) + x];
  }
}

/** The worker-backed backend with its worker module, against a stand-in for the client and its server. */
class mitkLongiTrackWorkerBackendTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackWorkerBackendTestSuite);
  MITK_TEST(ConnectDoesNotInitialize);
  MITK_TEST(TheFirstCallInitializesOnce);
  MITK_TEST(ANewModelLocationInitializesAgain);
  MITK_TEST(PreparingReleasesTheOtherScans);
  MITK_TEST(ACallLoadsReleasedScansAgain);
  MITK_TEST(ProgressIsForwarded);
  MITK_TEST(TrackCropsMasksToTheirBounds);
  MITK_TEST(AnEmptyMaskIsOneEmptyVoxel);
  MITK_TEST(TrackOfOneTimepointHasNoBaseline);
  MITK_TEST(CancelEndsTheCallAndKeepsTheModel);
  MITK_TEST(CancelEndsAConnectWithoutAnswer);
  MITK_TEST(CancelEndsACloseWithoutAnswer);
  MITK_TEST(ACancelledInitializeCountsAsDone);
  MITK_TEST(ACancelledReinitializeLoadsTheScansAgain);
  MITK_TEST(ACancelledLoadIsReleasedByTheNextPreparation);
  MITK_TEST(AFailedPreloadIsReleasedByTheNextPreparation);
  MITK_TEST(ACancelledReleaseLoadsTheScanAgain);
  MITK_TEST(ACancelledPairSwitchReleaseLoadsTheScanAgain);
  MITK_TEST(TrackReportsTheModelThatRan);
  MITK_TEST(AnExpiredSessionIsReplayedWithoutInitialize);
  MITK_TEST(APairSwitchInAnExpiredSessionReleasesTheLeavingScan);
  MITK_TEST(AReleaseInAnExpiredSessionIsReplayed);
  MITK_TEST(AServerRestartIsReplayedWithInitialize);
  MITK_TEST(ErrorsMapToTheirExceptions);
  MITK_TEST(ACrashedWorkerIsReplacedByTheNextCall);
  MITK_TEST(ReleaseAfterAnEndedWorkerStartsNone);
  MITK_TEST(AWorkerThatEndedBetweenCallsIsReplaced);
  MITK_TEST(ReleaseAfterAWorkerEndedBetweenCallsStartsNone);
  MITK_TEST(AThrowingProgressCallbackLeavesNoEndedWorker);
  MITK_TEST(AProgressMessageThatIsNoTextIsSkipped);
  MITK_TEST(AbortEndsTheWorker);
  MITK_TEST(CheckClientComparesWithThePins);
  MITK_TEST(CheckClientTreatsAnUnreadableReportAsUnusable);
  MITK_TEST(CheckClientReportsAMissingClient);
  MITK_TEST(TheInstallSpecLeavesOutTheClientsDependencies);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_Folder;
  fs::path m_StateFile;
  std::string m_FakeSource;
  std::unique_ptr<WorkerBackend> m_Backend;

  const fs::path m_ScanA = "C:/scans/a.nrrd";
  const fs::path m_ScanB = "C:/scans/b.nrrd";
  const fs::path m_ScanC = "C:/scans/c.nrrd";
  const ScanShape m_Shape = { 10, 12, 14 };

public:
  void setUp() override
  {
    m_Folder = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackWorkerBackend-XXXXXX");
    m_StateFile = m_Folder / "state.json";

    m_FakeSource = "_STATE_FILE = " + nlohmann::json(ToUtf8(m_StateFile)).dump() + "\n" +
      ReadFile(MITK_LONGITRACK_FAKE_CLIENT);

    this->WriteState({ { "initialized", nullptr }, { "sessions", nlohmann::json::array() },
      { "engine", nlohmann::json::array() }, { "calls", nlohmann::json::array() }, { "options", nlohmann::json::object() } });

    m_Backend = this->MakeBackend();
  }

  void tearDown() override
  {
    m_Backend.reset();
    itksys::SystemTools::RemoveADirectory(m_Folder.string());
  }

  std::unique_ptr<WorkerBackend> MakeBackend()
  {
    return std::make_unique<WorkerBackend>(mitk::PythonHelper::GetExecutablePath(), m_Folder / "cache",
      mitk::LongiTrack::ConnectionSettings{ "127.0.0.1", 8765, {} },
      std::vector<mitk::PythonWorker::Module>{ { "longitrack_fake_client", m_FakeSource } });
  }

  nlohmann::json ReadState() const
  {
    return nlohmann::json::parse(ReadFile(m_StateFile));
  }

  void WriteState(const nlohmann::json& state) const
  {
    std::ofstream file(m_StateFile);
    file << state.dump();
  }

  void SetOption(const std::string& name, const nlohmann::json& value) const
  {
    auto state = this->ReadState();
    state["options"][name] = value;
    this->WriteState(state);
  }

  std::vector<nlohmann::json> GetCalls(const std::string& name) const
  {
    // Bound first: a range-for over a member of the temporary would dangle.
    const auto state = this->ReadState();

    std::vector<nlohmann::json> calls;
    for (const auto& call : state.at("calls"))
    {
      if (call.at("name") == name)
        calls.push_back(call);
    }
    return calls;
  }

  std::vector<mitk::LongiTrack::PointProposal> PropagateAB()
  {
    return m_Backend->Propagate(m_ScanA, m_ScanB, { { 4.0, 5.0, 6.0 } }, m_Shape, std::nullopt, {});
  }

  mitk::LongiTrack::TrackResult TrackAB(bool segmentBaseline = true)
  {
    return m_Backend->Track(m_ScanA, m_Shape, { 4.0, 5.0, 6.0 }, m_ScanB, m_Shape, { 5.0, 5.0, 6.0 }, segmentBaseline, true, {});
  }

  void ConnectDoesNotInitialize()
  {
    m_Backend->Connect({});

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT(this->GetCalls("initialize").empty());
    CPPUNIT_ASSERT(!m_Backend->GetModelInfo().has_value());
  }

  void TheFirstCallInitializesOnce()
  {
    m_Backend->Connect({});
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("initialize").size());
    CPPUNIT_ASSERT(this->GetCalls("initialize").front().at("location").is_null());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("upload_scan").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("load_scans").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("preload_registration_scans").size());
    CPPUNIT_ASSERT_EQUAL(std::string("cpu"), m_Backend->GetModelInfo().value().Device);
    CPPUNIT_ASSERT_EQUAL(std::string("FakeLongiTrack"), m_Backend->GetModelInfo().value().Name);

    const auto proposals = this->PropagateAB();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), proposals.size());
    CPPUNIT_ASSERT(ScanIndex({ 5.0, 5.0, 6.0 }) == proposals.front().FollowupIndex.value());
    CPPUNIT_ASSERT(!proposals.front().OutOfBounds);
    CPPUNIT_ASSERT(proposals.front().Error.empty());

    this->TrackAB();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("prepared scans are neither uploaded nor loaded again", std::size_t(2), this->GetCalls("upload_scan").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("load_scans").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("initialize").size());
  }

  void ANewModelLocationInitializesAgain()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    m_Backend->SetModelLocation("owner/model@1.1");
    this->PropagateAB();

    const auto initializations = this->GetCalls("initialize");
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), initializations.size());
    CPPUNIT_ASSERT_EQUAL(std::string("owner/model@1.1"), initializations.back().at("location").get<std::string>());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the new engine holds no scan, so they are loaded again", std::size_t(2), this->GetCalls("load_scans").size());
  }

  void PreparingReleasesTheOtherScans()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {});

    const auto releases = this->GetCalls("release_scan");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), releases.size());
    CPPUNIT_ASSERT(std::string::npos != releases.front().at("path").get<std::string>().find("a.nrrd"));
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->ReadState().at("engine").size());

    m_Backend->ReleaseScan(m_ScanC);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->ReadState().at("engine").size());
  }

  void ACallLoadsReleasedScansAgain()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {});

    // The session's scan cache still counts A as prepared, so it calls
    // without preparing first.
    const auto result = this->TrackAB();

    CPPUNIT_ASSERT_EQUAL(std::size_t(27), CountOnes(result.Followup.Mask));
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), this->GetCalls("load_scans").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("uploads stay with the session", std::size_t(3), this->GetCalls("upload_scan").size());
  }

  void ProgressIsForwarded()
  {
    std::vector<std::string> messages;
    m_Backend->Propagate(m_ScanA, m_ScanB, { { 4.0, 5.0, 6.0 } }, m_Shape, 10u,
      [&messages](const std::string& message) { messages.push_back(message); });

    CPPUNIT_ASSERT(std::find(messages.begin(), messages.end(), "Registering...") != messages.end());
    CPPUNIT_ASSERT_EQUAL(10, this->GetCalls("propagate").back().at("refinement_steps").get<int>());
  }

  void TrackCropsMasksToTheirBounds()
  {
    const auto result = this->TrackAB();

    for (const auto* mask : { &result.Followup, &result.Baseline.value() })
    {
      CPPUNIT_ASSERT_EQUAL(3u, mask->Mask->GetDimension(0));
      CPPUNIT_ASSERT_EQUAL(3u, mask->Mask->GetDimension(1));
      CPPUNIT_ASSERT_EQUAL(3u, mask->Mask->GetDimension(2));
      CPPUNIT_ASSERT_EQUAL(27ull, mask->Voxels);
      CPPUNIT_ASSERT_EQUAL(std::size_t(27), CountOnes(mask->Mask));
    }

    // The fake's box spans one voxel around the point, in (z,y,x).
    const mitk::LongiTrack::ScanBounds followup = { { { 4, 7 }, { 4, 7 }, { 5, 8 } } };
    const mitk::LongiTrack::ScanBounds baseline = { { { 3, 6 }, { 4, 7 }, { 5, 8 } } };
    CPPUNIT_ASSERT(followup == result.Followup.Bounds);
    CPPUNIT_ASSERT(baseline == result.Baseline->Bounds);

    CPPUNIT_ASSERT(this->GetCalls("track").back().at("disable_tta").get<bool>());
  }

  void AnEmptyMaskIsOneEmptyVoxel()
  {
    this->SetOption("empty_masks", true);
    const auto result = this->TrackAB();

    for (const auto* mask : { &result.Followup, &result.Baseline.value() })
    {
      CPPUNIT_ASSERT_EQUAL(0ull, mask->Voxels);
      CPPUNIT_ASSERT_EQUAL(1u, mask->Mask->GetDimension(0));
      CPPUNIT_ASSERT_EQUAL(1u, mask->Mask->GetDimension(1));
      CPPUNIT_ASSERT_EQUAL(1u, mask->Mask->GetDimension(2));
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(mask->Mask, 0, 0, 0));

      const mitk::LongiTrack::ScanBounds first = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
      CPPUNIT_ASSERT(first == mask->Bounds);
    }
  }

  void TrackOfOneTimepointHasNoBaseline()
  {
    const auto result = m_Backend->Track(m_ScanA, m_Shape, { 4.0, 5.0, 6.0 }, m_ScanA, m_Shape, { 4.0, 5.0, 6.0 }, false, false, {});

    CPPUNIT_ASSERT(!result.Baseline.has_value());
    CPPUNIT_ASSERT_EQUAL(std::size_t(27), CountOnes(result.Followup.Mask));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("one scan, uploaded once", std::size_t(1), this->GetCalls("upload_scan").size());
  }

  void CancelEndsTheCallAndKeepsTheModel()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("delays", { { "propagate", 20 } });

    auto call = std::async(std::launch::async, [this]() { this->PropagateAB(); });
    std::this_thread::sleep_for(500ms);

    const auto start = Clock::now();
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);
    CPPUNIT_ASSERT_MESSAGE("the call ends at once", SecondsSince(start) < 1.0);

    this->SetOption("delays", nlohmann::json::object());
    CPPUNIT_ASSERT_NO_THROW(this->PropagateAB());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("no initialize after a cancel", std::size_t(1), this->GetCalls("initialize").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the session survived", std::size_t(1), this->GetCalls("connect_tcp").size());
  }

  void CancelEndsAConnectWithoutAnswer()
  {
    this->SetOption("delays", { { "connect_tcp", 30 } });

    auto connect = std::async(std::launch::async, [this]() { m_Backend->Connect({}); });
    std::this_thread::sleep_for(500ms);

    const auto start = Clock::now();
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(connect.get(), mitk::LongiTrack::CancelledException);
    CPPUNIT_ASSERT_MESSAGE("the connect ends at once", SecondsSince(start) < 1.0);

    this->SetOption("delays", nlohmann::json::object());
    CPPUNIT_ASSERT_NO_THROW(m_Backend->Connect({}));
  }

  void CancelEndsACloseWithoutAnswer()
  {
    m_Backend->Connect({});
    this->SetOption("delays", { { "shutdown", 10 } });

    // Best effort: a cancelled close ends without an error.
    auto close = std::async(std::launch::async, [this]() { m_Backend->Close(); });
    std::this_thread::sleep_for(500ms);
    m_Backend->Cancel();

    CPPUNIT_ASSERT_MESSAGE("the close ends at once", std::future_status::ready == close.wait_for(1s));
    CPPUNIT_ASSERT_NO_THROW(close.get());
    this->SetOption("delays", nlohmann::json::object());
  }

  void ACancelledInitializeCountsAsDone()
  {
    this->SetOption("delays", { { "initialize", 20 } });

    auto call = std::async(std::launch::async, [this]() { m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {}); });
    std::this_thread::sleep_for(500ms);
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);

    this->SetOption("delays", nlohmann::json::object());
    CPPUNIT_ASSERT_NO_THROW(m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {}));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->GetCalls("initialize").size());
  }

  void ACancelledReinitializeLoadsTheScansAgain()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    CPPUNIT_ASSERT(m_Backend->GetModelInfo().has_value());

    m_Backend->SetModelLocation("owner/model@1.1");
    this->SetOption("delays", { { "initialize", 20 } });

    auto call = std::async(std::launch::async, [this]() { this->TrackAB(); });
    std::this_thread::sleep_for(500ms);
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);

    this->SetOption("delays", nlohmann::json::object());
    mitk::LongiTrack::TrackResult result;
    CPPUNIT_ASSERT_NO_THROW(result = this->TrackAB());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a cancelled initialize counts as done", std::size_t(2), this->GetCalls("initialize").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the rebuilt engine gets the scans again", std::size_t(2), this->GetCalls("load_scans").size());

    // The cancelled call returns nothing; the next one says that no model is known.
    CPPUNIT_ASSERT_MESSAGE("no model is known until an initialize completes", !m_Backend->GetModelInfo().has_value());
    CPPUNIT_ASSERT_MESSAGE("its masks name no model", !result.Model.has_value());
    CPPUNIT_ASSERT_EQUAL(std::string("owner/model@1.1"), result.ModelLocation);
  }

  /** The backend finishes a request whose client cancelled it: the scans of a cancelled load are loaded. */
  void ACancelledLoadIsReleasedByTheNextPreparation()
  {
    // Connected first, so that starting the worker stays out of the time before the cancel.
    m_Backend->Connect({});
    this->SetOption("delays", { { "load_scans", 20 } });

    auto call = std::async(std::launch::async, [this]() { m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {}); });
    std::this_thread::sleep_for(500ms);
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);

    const auto leaving = this->EnginePathOf("a.nrrd");
    this->SetOption("delays", nlohmann::json::object());
    m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {});
    this->CheckEngineHoldsOnly(leaving);
  }

  /** A preload can fail after its load succeeded: the backend holds the scans then. */
  void AFailedPreloadIsReleasedByTheNextPreparation()
  {
    this->SetOption("reject", { { "preload_registration_scans", "The registration cache is full." } });
    CPPUNIT_ASSERT_THROW(m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {}), mitk::LongiTrack::BackendRequestException);

    const auto leaving = this->EnginePathOf("a.nrrd");
    m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {});
    this->CheckEngineHoldsOnly(leaving);
  }

  void ACancelledReleaseLoadsTheScanAgain()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("delays", { { "release_scan", 20 } });

    auto call = std::async(std::launch::async, [this]() { m_Backend->ReleaseScan(m_ScanA); });
    std::this_thread::sleep_for(500ms);
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);

    this->SetOption("delays", nlohmann::json::object());
    CPPUNIT_ASSERT_NO_THROW(this->TrackAB());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the released scan is loaded again", std::size_t(2), this->GetCalls("load_scans").size());
  }

  void ACancelledPairSwitchReleaseLoadsTheScanAgain()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("delays", { { "release_scan", 20 } });

    // The switch to B and C releases A first; the cancel comes during that release.
    auto call = std::async(std::launch::async, [this]() { m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {}); });
    std::this_thread::sleep_for(500ms);
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);

    this->SetOption("delays", nlohmann::json::object());
    CPPUNIT_ASSERT_NO_THROW(this->TrackAB());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the released scan is loaded again", std::size_t(2), this->GetCalls("load_scans").size());
  }

  void TrackReportsTheModelThatRan()
  {
    m_Backend->SetModelLocation("owner/model@1.1");
    const auto result = this->TrackAB();

    CPPUNIT_ASSERT_EQUAL(std::string("owner/model@1.1"), result.ModelLocation);
    CPPUNIT_ASSERT(result.Model.has_value());
    CPPUNIT_ASSERT_EQUAL(std::string("FakeLongiTrack"), result.Model->Name);
    CPPUNIT_ASSERT_EQUAL(std::string("/models/fake"), result.Model->Folder);
  }

  /** The backend's path of the scan whose file name it is. */
  std::string EnginePathOf(const std::string& fileName) const
  {
    // Bound first: a range-for over a member of the temporary would dangle.
    const auto state = this->ReadState();

    for (const auto& path : state.at("engine"))
    {
      const auto value = path.get<std::string>();
      if (value.size() >= fileName.size() && 0 == value.compare(value.size() - fileName.size(), fileName.size(), fileName))
        return value;
    }

    CPPUNIT_FAIL("The backend holds no " + fileName + ".");
    return {};
  }

  void CheckEngineHoldsOnly(const std::string& released) const
  {
    const auto state = this->ReadState();

    std::vector<std::string> engine;
    for (const auto& path : state.at("engine"))
      engine.push_back(path.get<std::string>());

    CPPUNIT_ASSERT_MESSAGE("the leaving scan is released", std::find(engine.begin(), engine.end(), released) == engine.end());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), engine.size());
  }

  void APairSwitchInAnExpiredSessionReleasesTheLeavingScan()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    const auto leaving = this->EnginePathOf("a.nrrd");
    this->SetOption("expire_next", true);

    m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {});
    this->CheckEngineHoldsOnly(leaving);
  }

  void AReleaseInAnExpiredSessionIsReplayed()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    const auto leaving = this->EnginePathOf("a.nrrd");
    this->SetOption("expire_next", true);

    CPPUNIT_ASSERT_NO_THROW(m_Backend->ReleaseScan(m_ScanA));
    m_Backend->PrepareScans({ m_ScanB, m_ScanC }, {});
    this->CheckEngineHoldsOnly(leaving);
  }

  void AnExpiredSessionIsReplayedWithoutInitialize()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    const auto oldPaths = this->ReadState().at("engine");
    this->SetOption("expire_next", true);

    CPPUNIT_ASSERT_NO_THROW(this->PropagateAB());

    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("both scans are uploaded again", std::size_t(4), this->GetCalls("upload_scan").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("load_scans").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("an idle expiry keeps the model", std::size_t(1), this->GetCalls("initialize").size());

    // The scans the old session loaded are released through the new one.
    std::vector<std::string> released;
    for (const auto& call : this->GetCalls("release_scan"))
      released.push_back(call.at("path").get<std::string>());
    for (const auto& path : oldPaths)
      CPPUNIT_ASSERT(std::find(released.begin(), released.end(), path.get<std::string>()) != released.end());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->ReadState().at("engine").size());
  }

  void AServerRestartIsReplayedWithInitialize()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("expire_next", true);
    this->SetOption("restart", true);

    const auto result = this->TrackAB();

    CPPUNIT_ASSERT_EQUAL(std::size_t(27), CountOnes(result.Followup.Mask));
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a restart loses the model", std::size_t(2), this->GetCalls("initialize").size());
  }

  void ErrorsMapToTheirExceptions()
  {
    this->SetOption("connect_error", "refused");

    try
    {
      m_Backend->Connect({});
      CPPUNIT_FAIL("A refused connection must throw.");
    }
    catch (const mitk::LongiTrack::ConnectionException& e)
    {
      CPPUNIT_ASSERT_EQUAL(std::string("Nothing accepts connections at 127.0.0.1:8765. Is the backend running, and is the port right?"),
        std::string(e.GetDescription()));
    }

    this->SetOption("connect_error", "authentication");
    CPPUNIT_ASSERT_THROW(m_Backend->Connect({}), mitk::LongiTrack::ConnectionException);

    this->SetOption("connect_error", "incompatible");
    CPPUNIT_ASSERT_THROW(m_Backend->Connect({}), mitk::LongiTrack::IncompatibleBackendException);

    this->SetOption("connect_error", nullptr);
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("reject", { { "track", "The point lies outside the scan." } });

    try
    {
      this->TrackAB();
      CPPUNIT_FAIL("A rejected request must throw.");
    }
    catch (const mitk::LongiTrack::BackendRequestException& e)
    {
      CPPUNIT_ASSERT_EQUAL(std::string("The LongiTrack backend rejected the request: The point lies outside the scan."),
        std::string(e.GetDescription()));
    }
  }

  void ACrashedWorkerIsReplacedByTheNextCall()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("crash_on", "track");

    CPPUNIT_ASSERT_THROW(this->TrackAB(), mitk::LongiTrack::WorkerExitedException);

    const auto result = this->TrackAB();
    CPPUNIT_ASSERT_EQUAL(std::size_t(27), CountOnes(result.Followup.Mask));
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a new worker initializes", std::size_t(2), this->GetCalls("initialize").size());
  }

  void ReleaseAfterAnEndedWorkerStartsNone()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("crash_on", "track");
    CPPUNIT_ASSERT_THROW(this->TrackAB(), mitk::LongiTrack::WorkerExitedException);

    const auto releases = this->GetCalls("release_scan").size();
    CPPUNIT_ASSERT_NO_THROW(m_Backend->ReleaseScan(m_ScanA));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("no worker is started to release nothing", std::size_t(1), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT_EQUAL(releases, this->GetCalls("release_scan").size());
  }

  /** Polls instead of sleeping: the fake ends its process a moment after the call. */
  void WaitForTheWorkerToEnd() const
  {
    const auto python = mitk::PythonHelper::GetExecutablePath();
    for (int attempt = 0; attempt < 200; ++attempt)
    {
      if (!mitk::PythonWorker::IsAnyRunning(python))
        return;

      std::this_thread::sleep_for(50ms);
    }

    CPPUNIT_FAIL("The worker did not end.");
  }

  void AWorkerThatEndedBetweenCallsIsReplaced()
  {
    this->SetOption("exit_after", "preload_registration_scans");
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->WaitForTheWorkerToEnd();

    CPPUNIT_ASSERT_NO_THROW(this->TrackAB());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a new worker initializes", std::size_t(2), this->GetCalls("initialize").size());
  }

  void ReleaseAfterAWorkerEndedBetweenCallsStartsNone()
  {
    this->SetOption("exit_after", "preload_registration_scans");
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->WaitForTheWorkerToEnd();

    const auto releases = this->GetCalls("release_scan").size();
    CPPUNIT_ASSERT_NO_THROW(m_Backend->ReleaseScan(m_ScanA));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("no worker is started to release nothing", std::size_t(1), this->GetCalls("connect_tcp").size());
    CPPUNIT_ASSERT_EQUAL(releases, this->GetCalls("release_scan").size());
  }

  void AThrowingProgressCallbackLeavesNoEndedWorker()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});

    CPPUNIT_ASSERT_THROW(m_Backend->Propagate(m_ScanA, m_ScanB, { { 4.0, 5.0, 6.0 } }, m_Shape, std::nullopt,
      [](const std::string&) { throw std::runtime_error("The callback failed."); }), std::runtime_error);

    CPPUNIT_ASSERT_NO_THROW(this->PropagateAB());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("connect_tcp").size());
  }

  /** A progress line is cosmetic: one of the wrong type must not end a call. */
  void AProgressMessageThatIsNoTextIsSkipped()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("progress_message", 42);

    std::vector<std::string> messages;
    CPPUNIT_ASSERT_NO_THROW(m_Backend->Propagate(m_ScanA, m_ScanB, { { 4.0, 5.0, 6.0 } }, m_Shape, std::nullopt,
      [&](const std::string& message) { messages.push_back(message); }));
    CPPUNIT_ASSERT(messages.empty());
  }

  void AbortEndsTheWorker()
  {
    m_Backend->PrepareScans({ m_ScanA, m_ScanB }, {});
    this->SetOption("delays", { { "propagate", 20 } });

    auto call = std::async(std::launch::async, [this]() { this->PropagateAB(); });
    std::this_thread::sleep_for(500ms);

    const auto start = Clock::now();
    m_Backend->Abort();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);
    CPPUNIT_ASSERT(SecondsSince(start) < 1.0);

    this->SetOption("delays", nlohmann::json::object());
    CPPUNIT_ASSERT_NO_THROW(this->PropagateAB());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->GetCalls("connect_tcp").size());
  }

  void CheckClientComparesWithThePins()
  {
    const auto python = mitk::PythonHelper::GetExecutablePath();
    const std::vector<mitk::PythonWorker::Module> fake = { { "longitrack_fake_client", m_FakeSource } };
    const auto packages = mitk::LongiTrack::GetClientPackages();

    nlohmann::json installed;
    for (const auto& package : packages)
      installed[package.Distribution] = { { "version", "0.1.0" }, { "url", package.Url } };

    this->SetOption("distributions", installed);
    CPPUNIT_ASSERT(ClientState::Installed == mitk::LongiTrack::CheckClient(python, m_Folder / "cache", fake).State);

    installed[packages.front().Distribution]["url"] = "https://example.org/other.zip";
    this->SetOption("distributions", installed);
    const auto outdated = mitk::LongiTrack::CheckClient(python, m_Folder / "cache", fake);
    CPPUNIT_ASSERT(ClientState::Outdated == outdated.State);
    CPPUNIT_ASSERT(std::string::npos != outdated.Details.find("https://example.org/other.zip"));

    installed[packages.back().Distribution] = nullptr;
    this->SetOption("distributions", installed);
    CPPUNIT_ASSERT(ClientState::Unusable == mitk::LongiTrack::CheckClient(python, m_Folder / "cache", fake).State);

    this->SetOption("client_missing", true);
    CPPUNIT_ASSERT(ClientState::Unusable == mitk::LongiTrack::CheckClient(python, m_Folder / "cache", fake).State);
  }

  void CheckClientTreatsAnUnreadableReportAsUnusable()
  {
    const auto python = mitk::PythonHelper::GetExecutablePath();
    const std::vector<mitk::PythonWorker::Module> fake = { { "longitrack_fake_client", m_FakeSource } };
    const auto packages = mitk::LongiTrack::GetClientPackages();

    nlohmann::json installed;
    for (const auto& package : packages)
      installed[package.Distribution] = { { "version", "0.1.0" }, { "url", package.Url } };

    // As a damaged environment may report it: a URL that is no text.
    installed[packages.front().Distribution]["url"] = 42;
    this->SetOption("distributions", installed);

    mitk::LongiTrack::ClientStatus status;
    CPPUNIT_ASSERT_NO_THROW(status = mitk::LongiTrack::CheckClient(python, m_Folder / "cache", fake));
    CPPUNIT_ASSERT(ClientState::Unusable == status.State);
    CPPUNIT_ASSERT(!status.Details.empty());
  }

  void CheckClientReportsAMissingClient()
  {
    // MITK's own Python has no LongiTrack packages.
    const auto status = mitk::LongiTrack::CheckClient(mitk::PythonHelper::GetExecutablePath(), m_Folder / "cache");
    CPPUNIT_ASSERT(ClientState::Unusable == status.State);
    CPPUNIT_ASSERT(!status.Details.empty());

    CPPUNIT_ASSERT(ClientState::NotInstalled == mitk::LongiTrack::CheckClient({}, m_Folder / "cache").State);
  }

  void TheInstallSpecLeavesOutTheClientsDependencies()
  {
    const auto spec = mitk::LongiTrack::BuildClientInstallSpec();
    const auto packages = mitk::LongiTrack::GetClientPackages();

    CPPUNIT_ASSERT_EQUAL(std::string(mitk::LongiTrack::CLIENT_VENV_NAME), spec.venvName);
    CPPUNIT_ASSERT_EQUAL(packages.size(), spec.groups.size());

    for (std::size_t i = 0; i < packages.size(); ++i)
    {
      CPPUNIT_ASSERT_EQUAL(packages[i].Distribution + " @ " + packages[i].Url, spec.groups[i].requirements.front());
      const bool noDeps = std::find(spec.groups[i].extraPipArgs.begin(), spec.groups[i].extraPipArgs.end(), "--no-deps") !=
        spec.groups[i].extraPipArgs.end();
      CPPUNIT_ASSERT_EQUAL(packages[i].WithoutDependencies, noDeps);
    }

    CPPUNIT_ASSERT_MESSAGE("the client's package comes last", packages.back().WithoutDependencies);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackWorkerBackend)
