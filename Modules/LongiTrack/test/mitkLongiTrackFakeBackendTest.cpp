/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackMaskTransfer.h>
#include <mitkLongiTrackScanFile.h>
#include <mitkLongiTrackWorkerBackend.h>

#include <mitkEnvironment.h>
#include <mitkIOUtil.h>
#include <mitkImageReadAccessor.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkTestNotRunException.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/Process.h>
#include <itksys/System.h>
#include <itksys/SystemTools.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <future>
#include <sstream>
#include <thread>

namespace
{
  using mitk::LongiTrack::ScanFile;
  using mitk::LongiTrack::ScanIndex;
  using mitk::LongiTrack::ScanShape;
  using mitk::LongiTrack::WorkerBackend;
  using Clock = std::chrono::steady_clock;
  using namespace std::chrono_literals;

  /** The interpreter of an environment with the LongiTrack client, as CLIENT_VENV_NAME holds it. */
  const std::string ClientPythonVariable = "MITK_LONGITRACK_TEST_CLIENT_PYTHON";

  /** A command that runs a Python with longitrack-backend on Linux, e.g. "wsl.exe -d <distro> --exec <venv>/bin/python"
   *  on Windows. It runs in the test's folder, so it gets only relative paths, which hold on both sides of WSL. */
  const std::string ServerPythonVariable = "MITK_LONGITRACK_TEST_SERVER_PYTHON";

  std::string GetSetting(const std::string& name)
  {
    return mitk::GetEnv(name).value_or("");
  }

  /** The file's content; empty if it does not exist (yet). */
  std::string ReadFile(const fs::path& path)
  {
    std::ifstream file(path);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
  }

  double SecondsSince(Clock::time_point start)
  {
    return std::chrono::duration<double>(Clock::now() - start).count();
  }

  std::vector<std::string> SplitCommand(const std::string& command)
  {
    char** parsed = itksysSystem_Parse_CommandForUnix(command.c_str(), 0);
    if (nullptr == parsed)
      CPPUNIT_FAIL("Cannot parse the command " + command);

    std::vector<std::string> arguments;
    for (auto** argument = parsed; nullptr != *argument; ++argument)
    {
      arguments.emplace_back(*argument);
      std::free(*argument);
    }
    std::free(parsed);
    return arguments;
  }

  /** The fake-compute backend in a process of its own.
   *
   * It runs in the given folder, which holds its script and key; its work
   * folder and output are named after it. Killing it is a server crash or
   * restart as the client sees it.
   */
  class FakeServer
  {
  public:
    FakeServer(const std::vector<std::string>& python, const fs::path& folder, const std::string& name,
      const std::vector<std::string>& options)
      : m_Output(folder / (name + ".out")),
        m_Log(folder / (name + ".log"))
    {
      std::vector<std::string> command = python;
      command.insert(command.end(), { "longitrack_fake_backend.py", "--key", "key.pem", "--work-dir", name });
      command.insert(command.end(), options.begin(), options.end());

      std::vector<const char*> argv;
      for (const auto& argument : command)
        argv.push_back(argument.c_str());
      argv.push_back(nullptr);

      m_Process = itksysProcess_New();
      itksysProcess_SetCommand(m_Process, argv.data());
      itksysProcess_SetWorkingDirectory(m_Process, folder.string().c_str());
      itksysProcess_SetPipeFile(m_Process, itksysProcess_Pipe_STDOUT, m_Output.string().c_str());
      itksysProcess_SetPipeFile(m_Process, itksysProcess_Pipe_STDERR, m_Log.string().c_str());
      itksysProcess_SetOption(m_Process, itksysProcess_Option_HideWindow, 1);
      itksysProcess_Execute(m_Process);

      const auto deadline = Clock::now() + 60s;

      while (0 == m_Port)
      {
        const auto output = ReadFile(m_Output);
        const auto ready = output.find("READY ");

        if (std::string::npos != ready && std::string::npos != output.find('\n', ready))
        {
          const auto line = output.substr(ready, output.find('\n', ready) - ready);
          m_Port = std::stoi(line.substr(line.rfind(':') + 1));
          break;
        }

        double timeout = 0.1;
        if (0 != itksysProcess_WaitForExit(m_Process, &timeout) || Clock::now() > deadline)
        {
          this->Stop();
          CPPUNIT_FAIL("The fake-compute backend did not start:\n" + ReadFile(m_Log));
        }
      }
    }

    ~FakeServer()
    {
      this->Stop();
    }

    FakeServer(const FakeServer&) = delete;
    FakeServer& operator=(const FakeServer&) = delete;

    int GetPort() const
    {
      return m_Port;
    }

    /** How many requests of the type the server received, from its log. */
    std::size_t CountRequests(const std::string& type) const
    {
      std::istringstream log(ReadFile(m_Log));
      const auto expected = "REQUEST " + type;

      std::size_t count = 0;
      for (std::string line; std::getline(log, line);)
      {
        if (!line.empty() && '\r' == line.back())
          line.pop_back();

        if (expected == line)
          ++count;
      }
      return count;
    }

    /** How long the server's handler took for each request of the type, in order, from its log. */
    std::vector<double> GetDurations(const std::string& type) const
    {
      std::istringstream log(ReadFile(m_Log));
      const auto prefix = "DONE " + type + " in ";

      std::vector<double> durations;
      for (std::string line; std::getline(log, line);)
      {
        if (0 == line.rfind(prefix, 0))
          durations.push_back(std::stod(line.substr(prefix.size())));
      }
      return durations;
    }

    void Stop()
    {
      if (nullptr == m_Process)
        return;

      itksysProcess_Kill(m_Process);
      itksysProcess_WaitForExit(m_Process, nullptr);
      itksysProcess_Delete(m_Process);
      m_Process = nullptr;
    }

  private:
    fs::path m_Output;
    fs::path m_Log;
    itksysProcess* m_Process = nullptr;
    int m_Port = 0;
  };

  /** Voxel values from the linear index, on a grid with the given (x,y,z) size, spacing, origin and direction columns. */
  mitk::Image::Pointer BuildImage(std::array<unsigned int, 3> size, std::array<double, 3> spacing,
    std::array<double, 3> origin, std::array<std::array<double, 3>, 3> direction)
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { size[0], size[1], size[2] };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dimensions);

    {
      mitk::ImageWriteAccessor accessor(image);
      auto* voxels = static_cast<short*>(accessor.GetData());
      for (std::size_t i = 0; i < std::size_t(size[0]) * size[1] * size[2]; ++i)
        voxels[i] = static_cast<short>(i % 2000) - 1000;
    }

    auto transform = mitk::AffineTransform3D::New();
    mitk::AffineTransform3D::MatrixType matrix;
    mitk::AffineTransform3D::OutputVectorType offset;

    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
        matrix[row][column] = direction[row][column] * spacing[column];
      offset[row] = origin[row];
    }

    transform->SetMatrix(matrix);
    transform->SetOffset(offset);
    image->GetGeometry()->SetIndexToWorldTransform(transform);
    return image;
  }

  std::size_t CountOnes(const mitk::Image* image)
  {
    mitk::ImageReadAccessor accessor(image);
    const auto* voxels = static_cast<const mitk::Label::PixelType*>(accessor.GetData());
    const std::size_t count = std::size_t(image->GetDimension(0)) * image->GetDimension(1) * image->GetDimension(2);
    return static_cast<std::size_t>(std::count(voxels, voxels + count, mitk::Label::PixelType(1)));
  }

  mitk::Label::PixelType VoxelAt(const mitk::Image* image, const ScanIndex& index)
  {
    mitk::ImageReadAccessor accessor(image);
    const auto* voxels = static_cast<const mitk::Label::PixelType*>(accessor.GetData());
    const auto z = static_cast<std::size_t>(index[0]);
    const auto y = static_cast<std::size_t>(index[1]);
    const auto x = static_cast<std::size_t>(index[2]);
    return voxels[(z * image->GetDimension(1) + y) * image->GetDimension(0) + x];
  }

  bool Contains(const mitk::LongiTrack::ScanBounds& bounds, const ScanIndex& index)
  {
    for (unsigned int d = 0; d < 3; ++d)
    {
      if (index[d] < bounds[d][0] || index[d] >= bounds[d][1])
        return false;
    }
    return true;
  }
}

/** The worker-backed backend with the real client against the real server, whose compute is canned.
 *
 * Needs an environment with the pinned client and a Python that runs the
 * server (see ClientPythonVariable and ServerPythonVariable); without them,
 * it is not run.
 */
class mitkLongiTrackFakeBackendTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackFakeBackendTestSuite);
  MITK_TEST(TheCallsAgreeWithMITKsGeometry);
  MITK_TEST(CancelEndsALongCallAndKeepsTheSession);
  MITK_TEST(AnIdleExpiryIsReplayedWithoutInitialize);
  MITK_TEST(AServerRestartIsReplayedWithInitialize);
  MITK_TEST(AnAbortedWorkerIsReplacedByTheNextCall);
  MITK_TEST(AnUnknownKeyIsRejected);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_ClientPython;
  std::vector<std::string> m_ServerPython;

  fs::path m_Folder;
  mitk::Image::Pointer m_FollowupImage;
  std::unique_ptr<ScanFile> m_Baseline;
  std::unique_ptr<ScanFile> m_Followup;
  std::unique_ptr<FakeServer> m_Server;
  std::unique_ptr<WorkerBackend> m_Backend;

  const ScanIndex m_BaselinePoint = { 20.0, 24.0, 32.0 };

public:
  mitkLongiTrackFakeBackendTestSuite()
  {
    // Thrown while the suite is built, which the registration reports as a test not run.
    if (GetSetting(ClientPythonVariable).empty() || GetSetting(ServerPythonVariable).empty())
    {
      mitkThrowException(mitk::TestNotRunException) << "Set " << ClientPythonVariable << " and " << ServerPythonVariable
        << " to run the LongiTrack client against the fake-compute backend.";
    }
  }

  void setUp() override
  {
    m_ClientPython = GetSetting(ClientPythonVariable);
    m_ServerPython = SplitCommand(GetSetting(ServerPythonVariable));

    m_Folder = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackFakeBackend-XXXXXX");
    fs::copy_file(MITK_LONGITRACK_FAKE_BACKEND, m_Folder / "longitrack_fake_backend.py");

    // A rotated baseline and an axis-permuted, flipped follow-up, so a mix-up of axes or directions shows.
    const double c = std::cos(3.14159265358979 / 6);
    const double s = std::sin(3.14159265358979 / 6);
    const auto baseline = BuildImage({ 64, 48, 40 }, { 0.8, 0.9, 2.5 }, { 10.0, -20.0, 30.0 },
      { { { c, -s, 0 }, { s, c, 0 }, { 0, 0, 1 } } });
    m_FollowupImage = BuildImage({ 50, 60, 70 }, { 1.0, 1.2, 1.5 }, { -35.0, 40.0, 25.0 },
      { { { 0, 1, 0 }, { -1, 0, 0 }, { 0, 0, 1 } } });

    fs::create_directories(m_Folder / "scans");
    m_Baseline = std::make_unique<ScanFile>(baseline, m_Folder / "scans");
    m_Followup = std::make_unique<ScanFile>(m_FollowupImage, m_Folder / "scans");
  }

  void tearDown() override
  {
    m_Backend.reset();
    m_Server.reset();
    m_Baseline.reset();
    m_Followup.reset();
    itksys::SystemTools::RemoveADirectory(m_Folder.string());
  }

  void StartServer(const std::vector<std::string>& options = {}, const std::string& name = "server")
  {
    m_Server = std::make_unique<FakeServer>(m_ServerPython, m_Folder, name, options);
  }

  std::unique_ptr<WorkerBackend> MakeBackend(int port, const fs::path& key) const
  {
    return std::make_unique<WorkerBackend>(m_ClientPython, m_Folder / "client-cache",
      mitk::LongiTrack::ConnectionSettings{ "127.0.0.1", port, key });
  }

  void Connect()
  {
    m_Backend = this->MakeBackend(m_Server->GetPort(), m_Folder / "key.pem");
    m_Backend->Connect({});
  }

  void Prepare()
  {
    m_Backend->PrepareScans({ m_Baseline->GetPath(), m_Followup->GetPath() }, {});
  }

  std::vector<mitk::LongiTrack::PointProposal> Propagate(const mitk::LongiTrack::ProgressCallback& progress = {})
  {
    return m_Backend->Propagate(m_Baseline->GetPath(), m_Followup->GetPath(), { m_BaselinePoint }, m_Followup->GetShape(),
      std::nullopt, progress);
  }

  mitk::LongiTrack::TrackResult Track(const ScanIndex& followupPoint)
  {
    return m_Backend->Track(m_Baseline->GetPath(), m_Baseline->GetShape(), m_BaselinePoint, m_Followup->GetPath(),
      m_Followup->GetShape(), followupPoint, true, true, {});
  }

  /** MITK's own mapping of a baseline point to the follow-up: rounded, then clipped to the follow-up's volume. */
  std::pair<ScanIndex, bool> MapToFollowup(const ScanIndex& point) const
  {
    ScanIndex rounded;
    for (unsigned int d = 0; d < 3; ++d)
      rounded[d] = std::round(point[d]);

    const auto raw = m_Followup->WorldToIndex(m_Baseline->IndexToWorld(rounded));
    const auto shape = m_Followup->GetShape();

    ScanIndex expected;
    bool outOfBounds = false;
    for (unsigned int d = 0; d < 3; ++d)
    {
      expected[d] = std::clamp(std::round(raw[d]), 0.0, shape[d] - 1.0);
      outOfBounds = outOfBounds || std::abs(raw[d] - expected[d]) > 0.5;
    }
    return { expected, outOfBounds };
  }

  /** Runs a propagation that takes long, and returns once the server has started its registration. */
  std::future<void> StartLongPropagation()
  {
    auto started = std::make_shared<std::promise<void>>();
    auto startedFuture = started->get_future();
    auto reported = std::make_shared<std::atomic<bool>>(false);

    auto call = std::async(std::launch::async, [this, started, reported]()
      {
        this->Propagate([started, reported](const std::string& message)
          {
            if (std::string::npos != message.find("Registering") && !reported->exchange(true))
              started->set_value();
          });
      });

    CPPUNIT_ASSERT_MESSAGE("the registration starts", std::future_status::ready == startedFuture.wait_for(30s));
    return call;
  }

  void TheCallsAgreeWithMITKsGeometry()
  {
    this->StartServer();
    this->Connect();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("connect does not initialize", std::size_t(0), m_Server->CountRequests("initialize"));

    this->Prepare();

    const std::vector<ScanIndex> points = { m_BaselinePoint, { 5.2, 10.7, 50.4 }, { 0.0, 0.0, 0.0 } };
    std::vector<std::string> messages;
    const auto proposals = m_Backend->Propagate(m_Baseline->GetPath(), m_Followup->GetPath(), points,
      m_Followup->GetShape(), std::nullopt, [&messages](const std::string& message) { messages.push_back(message); });

    CPPUNIT_ASSERT_EQUAL(points.size(), proposals.size());
    CPPUNIT_ASSERT_MESSAGE("progress reaches the caller", !messages.empty());

    for (std::size_t i = 0; i < points.size(); ++i)
    {
      const auto [expected, outOfBounds] = this->MapToFollowup(points[i]);
      CPPUNIT_ASSERT_MESSAGE("proposal " + std::to_string(i), expected == proposals[i].FollowupIndex.value());
      CPPUNIT_ASSERT_EQUAL(outOfBounds, proposals[i].OutOfBounds);
    }

    CPPUNIT_ASSERT_MESSAGE("the points include one out of bounds",
      std::any_of(proposals.begin(), proposals.end(), [](const auto& proposal) { return proposal.OutOfBounds; }));

    const auto model = m_Backend->GetModelInfo();
    CPPUNIT_ASSERT(model.has_value());
    CPPUNIT_ASSERT_EQUAL(std::string("cpu"), model->Device);

    const auto followupPoint = proposals.front().FollowupIndex.value();
    const auto result = this->Track(followupPoint);

    for (const auto& [mask, point] : { std::pair(&result.Followup, followupPoint), std::pair(&result.Baseline.value(), m_BaselinePoint) })
    {
      // The mask covers exactly its bounds, (z,y,x) and half-open.
      const auto& bounds = mask->Bounds;
      CPPUNIT_ASSERT_EQUAL(static_cast<unsigned int>(bounds[2][1] - bounds[2][0]), mask->Mask->GetDimension(0));
      CPPUNIT_ASSERT_EQUAL(static_cast<unsigned int>(bounds[1][1] - bounds[1][0]), mask->Mask->GetDimension(1));
      CPPUNIT_ASSERT_EQUAL(static_cast<unsigned int>(bounds[0][1] - bounds[0][0]), mask->Mask->GetDimension(2));
      CPPUNIT_ASSERT(mask->Voxels > 0);
      CPPUNIT_ASSERT_EQUAL(static_cast<std::size_t>(mask->Voxels), CountOnes(mask->Mask));
      CPPUNIT_ASSERT_MESSAGE("the mask lies around its point", Contains(bounds, point));

      const ScanIndex inBox = { point[0] - bounds[0][0], point[1] - bounds[1][0], point[2] - bounds[2][0] };
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(mask->Mask, inBox));
    }

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(m_FollowupImage);
    segmentation->AddLabel(mitk::Label::New(1, "Lesion 1"), 0, false, false);
    mitk::LongiTrack::TransferMask(result.Followup.Mask, result.Followup.Bounds, *m_Followup, segmentation, 1);
    CPPUNIT_ASSERT_EQUAL(result.Followup.Voxels, mitk::LongiTrack::ScanMasks(segmentation, 0).at(1).Snapshot.Voxels);

    m_Backend->ReleaseScan(m_Baseline->GetPath());

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Server->CountRequests("open_session"));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Server->CountRequests("initialize"));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Server->CountRequests("load_scans"));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Server->CountRequests("release_scan"));
  }

  void CancelEndsALongCallAndKeepsTheSession()
  {
    this->StartServer({ "--propagate-seconds", "4" });
    this->Connect();
    this->Prepare();

    auto call = this->StartLongPropagation();
    const auto cancelled = Clock::now();
    m_Backend->Cancel();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);
    CPPUNIT_ASSERT_MESSAGE("the call ends at once", SecondsSince(cancelled) < 1.0);

    const auto proposals = this->Propagate();
    CPPUNIT_ASSERT(this->MapToFollowup(m_BaselinePoint).first == proposals.front().FollowupIndex.value());

    // The server finished the abandoned registration, and the next propagation reused it.
    const auto durations = m_Server->GetDurations("propagate");
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), durations.size());
    CPPUNIT_ASSERT(durations.front() >= 4.0);
    CPPUNIT_ASSERT(durations.back() < 1.0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("no initialize after a cancel", std::size_t(1), m_Server->CountRequests("initialize"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the session survives", std::size_t(1), m_Server->CountRequests("open_session"));
  }

  void AnIdleExpiryIsReplayedWithoutInitialize()
  {
    this->StartServer({ "--session-idle-seconds", "2" });
    this->Connect();
    this->Prepare();

    std::this_thread::sleep_for(3s);
    const auto proposals = this->Propagate();
    CPPUNIT_ASSERT(this->MapToFollowup(m_BaselinePoint).first == proposals.front().FollowupIndex.value());

    CPPUNIT_ASSERT_EQUAL(std::size_t(2), m_Server->CountRequests("open_session"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("both scans are uploaded again", std::size_t(4), m_Server->CountRequests("upload_scan"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the expired session's scans are released", std::size_t(2), m_Server->CountRequests("release_scan"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("an idle expiry keeps the model", std::size_t(1), m_Server->CountRequests("initialize"));
  }

  void AServerRestartIsReplayedWithInitialize()
  {
    this->StartServer();
    this->Connect();
    this->Prepare();

    const auto port = m_Server->GetPort();
    m_Server.reset();
    this->StartServer({ "--port", std::to_string(port) }, "restarted");

    const auto proposals = this->Propagate();
    const auto result = this->Track(proposals.front().FollowupIndex.value());
    CPPUNIT_ASSERT(result.Followup.Voxels > 0);

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Server->CountRequests("open_session"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a restart loses the model", std::size_t(1), m_Server->CountRequests("initialize"));
  }

  void AnAbortedWorkerIsReplacedByTheNextCall()
  {
    this->StartServer({ "--propagate-seconds", "3" });
    this->Connect();
    this->Prepare();

    auto call = this->StartLongPropagation();
    const auto aborted = Clock::now();
    m_Backend->Abort();
    CPPUNIT_ASSERT_THROW(call.get(), mitk::LongiTrack::CancelledException);
    CPPUNIT_ASSERT_MESSAGE("the call ends at once", SecondsSince(aborted) < 1.0);

    const auto proposals = this->Propagate();
    CPPUNIT_ASSERT(this->MapToFollowup(m_BaselinePoint).first == proposals.front().FollowupIndex.value());

    CPPUNIT_ASSERT_EQUAL_MESSAGE("the new worker connects", std::size_t(2), m_Server->CountRequests("open_session"));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the new worker initializes", std::size_t(2), m_Server->CountRequests("initialize"));
  }

  void AnUnknownKeyIsRejected()
  {
    // A first server creates a key that the second one does not know.
    this->StartServer({}, "other");
    m_Server->Stop();
    fs::rename(m_Folder / "key.pem", m_Folder / "unknown.pem");
    this->StartServer();

    const auto port = m_Server->GetPort();
    const auto backend = this->MakeBackend(port, m_Folder / "unknown.pem");

    try
    {
      backend->Connect({});
      CPPUNIT_FAIL("The connect must fail.");
    }
    catch (const mitk::LongiTrack::ConnectionException& e)
    {
      const std::string expected = "Could not connect to the LongiTrack backend at 127.0.0.1:" + std::to_string(port);
      CPPUNIT_ASSERT_MESSAGE(e.GetDescription(), 0 == std::string(e.GetDescription()).rfind(expected, 0));
    }

    CPPUNIT_ASSERT_EQUAL(std::size_t(0), m_Server->CountRequests("open_session"));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackFakeBackend)
