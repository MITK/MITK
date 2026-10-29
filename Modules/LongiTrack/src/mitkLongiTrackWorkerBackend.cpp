/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackWorkerBackend.h>

#include "mitkLongiTrackWorkerModule.h"

#include <mitkGeometry3D.h>
#include <mitkLabel.h>
#include <mitkLog.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkSharedBuffer.h>

#include <nlohmann/json.hpp>

#include <atomic>
#include <mutex>

namespace
{
  /** A plain grid of the shape. The transfer puts the mask onto the segmentation's geometry. */
  mitk::TimeGeometry::Pointer MakeGrid(const mitk::LongiTrack::ScanShape& shape)
  {
    mitk::BoundingBox::BoundsArrayType bounds;
    bounds.Fill(0.0);
    bounds[1] = shape[2];
    bounds[3] = shape[1];
    bounds[5] = shape[0];

    auto geometry = mitk::Geometry3D::New();
    geometry->SetImageGeometry(true);
    geometry->SetBounds(bounds);

    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(geometry, 1);
    return timeGeometry.GetPointer();
  }

  std::shared_ptr<mitk::SharedBuffer> MakeMaskBuffer(const mitk::LongiTrack::ScanShape& shape)
  {
    return std::make_shared<mitk::SharedBuffer>(mitk::MakeScalarPixelType<mitk::Label::PixelType>(),
      std::vector<std::size_t>{ shape[0], shape[1], shape[2] });
  }

  /** The message of the worker module's exception, for the user: without the Python type in front. */
  std::string GetUserMessage(const mitk::PythonWorkerError& e)
  {
    const std::string description = e.GetDescription();
    const auto prefix = e.GetPythonType() + ": ";
    return 0 == description.rfind(prefix, 0) ? description.substr(prefix.size()) : description;
  }

  mitk::LongiTrack::MaskResult ToMaskResult(const nlohmann::json& entry, std::shared_ptr<mitk::SharedBuffer> buffer,
    const mitk::LongiTrack::ScanShape& shape)
  {
    mitk::LongiTrack::MaskResult result;
    result.Mask = buffer->AsImage(*MakeGrid(shape));
    result.Bounds = entry.at("bounds").get<mitk::LongiTrack::ScanBounds>();
    result.Voxels = entry.at("voxels").get<unsigned long long>();
    result.Notes = entry.at("notes").get<std::string>();
    result.Storage = std::move(buffer);
    return result;
  }
}

struct mitk::LongiTrack::WorkerBackend::Impl
{
  fs::path Python;
  fs::path CacheFolder;
  ConnectionSettings Settings;
  std::vector<PythonWorker::Module> Modules;

  // Used by one thread at a time, as the calls are.
  std::unique_ptr<PythonWorker> Worker;

  std::atomic<bool> CancelRequested{ false };
  std::atomic<bool> AbortRequested{ false };

  mutable std::mutex Mutex;
  std::string ModelLocation;
  std::optional<ModelInfo> Model;

  std::string GetModelLocation() const
  {
    std::lock_guard<std::mutex> lock(Mutex);
    return ModelLocation;
  }

  /** Calls a function of the worker module, after starting and connecting a worker if there is none. */
  nlohmann::json Call(const std::string& function, const nlohmann::json& params, const PythonWorker::Buffers& buffers,
    const ProgressCallback& progress)
  {
    // A cancel or abort concerns the call that runs when it comes.
    CancelRequested = false;
    AbortRequested = false;

    if (nullptr == Worker)
      this->StartAndConnect(progress);

    return this->CallWorker(function, params, buffers, progress);
  }

  void StartAndConnect(const ProgressCallback& progress)
  {
    Worker = std::make_unique<PythonWorker>(Python, Modules, "LongiTrack client");

    try
    {
      this->CallWorker("connect",
        { { "host", Settings.Host }, { "port", Settings.Port }, { "private_key", ToUtf8(Settings.PrivateKeyFile) },
          { "cache", ToUtf8(CacheFolder) } },
        {}, progress);
    }
    catch (...)
    {
      // Without a connection the worker is of no use; the next call starts over.
      Worker.reset();
      throw;
    }
  }

  nlohmann::json CallWorker(const std::string& function, const nlohmann::json& params, const PythonWorker::Buffers& buffers,
    const ProgressCallback& progress)
  {
    const auto hook = [this, &progress](const nlohmann::json& report)
      {
        if (AbortRequested)
          mitkThrowException(CancelledException) << "Cancelled.";

        if (report.is_object() && report.contains("message") && progress)
          progress(report.at("message").get<std::string>());

        return !CancelRequested;
      };

    nlohmann::json result;

    try
    {
      result = Worker->Call("longitrack_worker." + function, params, buffers, hook);
    }
    catch (const CancelledException&)
    {
      // Only the hook throws it, which has ended the worker.
      Worker.reset();
      throw;
    }
    catch (const PythonWorkerError& e)
    {
      const auto& type = e.GetPythonType();

      if ("Cancelled" == type)
        mitkThrowException(CancelledException) << "Cancelled.";

      if ("ConnectionFailed" == type)
        mitkThrowException(ConnectionException) << GetUserMessage(e);

      if ("IncompatibleBackend" == type)
        mitkThrowException(IncompatibleBackendException) << GetUserMessage(e);

      if ("RequestRejected" == type)
        mitkThrowException(BackendRequestException) << "The LongiTrack backend rejected the request: " << GetUserMessage(e);

      MITK_WARN << "The LongiTrack client failed:\n" << e.GetTraceback();
      mitkThrowException(Exception) << "The LongiTrack client failed: " << e.GetDescription();
    }
    catch (const PythonWorkerExitedException& e)
    {
      Worker.reset();
      mitkThrowException(WorkerExitedException) << e.GetDescription();
    }

    if (const auto model = result.find("model"); model != result.end() && model->is_object())
    {
      std::lock_guard<std::mutex> lock(Mutex);
      Model = ModelInfo{ model->at("name").get<std::string>(), model->at("folder").get<std::string>(),
        model->at("device").get<std::string>() };
    }

    return result;
  }
};

mitk::LongiTrack::WorkerBackend::WorkerBackend(const fs::path& python, const fs::path& cacheFolder,
  const ConnectionSettings& settings, const std::vector<PythonWorker::Module>& extraModules)
  : m_Impl(std::make_unique<Impl>())
{
  m_Impl->Python = python;
  m_Impl->CacheFolder = cacheFolder;
  m_Impl->Settings = settings;
  m_Impl->Modules = extraModules;
  m_Impl->Modules.push_back(ReadWorkerModule());
}

mitk::LongiTrack::WorkerBackend::~WorkerBackend() = default;

void mitk::LongiTrack::WorkerBackend::Connect(const ProgressCallback& progress)
{
  m_Impl->CancelRequested = false;
  m_Impl->AbortRequested = false;
  m_Impl->Worker.reset();
  m_Impl->StartAndConnect(progress);
}

void mitk::LongiTrack::WorkerBackend::Close()
{
  if (nullptr == m_Impl->Worker)
    return;

  try
  {
    m_Impl->CallWorker("close", nlohmann::json::object(), {}, {});
  }
  catch (const mitk::Exception& e)
  {
    MITK_INFO << "Could not end the LongiTrack backend session: " << e.GetDescription();
  }
}

const mitk::LongiTrack::ConnectionSettings& mitk::LongiTrack::WorkerBackend::GetSettings() const
{
  return m_Impl->Settings;
}

void mitk::LongiTrack::WorkerBackend::SetModelLocation(const std::string& location)
{
  std::lock_guard<std::mutex> lock(m_Impl->Mutex);
  m_Impl->ModelLocation = location;
}

std::optional<mitk::LongiTrack::ModelInfo> mitk::LongiTrack::WorkerBackend::GetModelInfo() const
{
  std::lock_guard<std::mutex> lock(m_Impl->Mutex);
  return m_Impl->Model;
}

void mitk::LongiTrack::WorkerBackend::PrepareScans(const std::vector<fs::path>& scans, const ProgressCallback& progress)
{
  auto paths = nlohmann::json::array();
  for (const auto& scan : scans)
    paths.push_back(ToUtf8(scan));

  m_Impl->Call("prepare", { { "scans", paths }, { "model_location", m_Impl->GetModelLocation() } }, {}, progress);
}

std::vector<mitk::LongiTrack::PointProposal> mitk::LongiTrack::WorkerBackend::Propagate(const fs::path& baseline,
  const fs::path& followup, const std::vector<ScanIndex>& points, const ScanShape& followupShape,
  std::optional<unsigned int> refinementSteps, const ProgressCallback& progress)
{
  const auto result = m_Impl->Call("propagate",
    { { "baseline_scan", ToUtf8(baseline) }, { "followup_scan", ToUtf8(followup) }, { "points", points },
      { "followup_shape", followupShape },
      { "refinement_steps", refinementSteps.has_value() ? nlohmann::json(*refinementSteps) : nlohmann::json(nullptr) },
      { "model_location", m_Impl->GetModelLocation() } },
    {}, progress);

  std::vector<PointProposal> proposals;

  for (const auto& entry : result.at("proposals"))
  {
    PointProposal proposal;

    if (const auto& index = entry.at("followup_index"); !index.is_null())
      proposal.FollowupIndex = index.get<ScanIndex>();

    proposal.OutOfBounds = entry.at("out_of_bounds").get<bool>();

    if (const auto& error = entry.at("error"); !error.is_null())
      proposal.Error = error.get<std::string>();

    proposals.push_back(proposal);
  }

  return proposals;
}

mitk::LongiTrack::TrackResult mitk::LongiTrack::WorkerBackend::Track(const fs::path& baseline, const ScanShape& baselineShape,
  const ScanIndex& baselinePoint, const fs::path& followup, const ScanShape& followupShape, const ScanIndex& followupPoint,
  bool segmentBaseline, bool disableTestTimeAugmentation, const ProgressCallback& progress)
{
  // Full size, written by the worker at the mask's bounds. Buffers sized to
  // the bounds would need a second call once the bounds are known, and save
  // well below a second per call even for thin-slice CTs.
  auto followupBuffer = MakeMaskBuffer(followupShape);
  std::shared_ptr<SharedBuffer> baselineBuffer;

  // Buffers and parameters share the function's keyword arguments, so their
  // names must differ.
  PythonWorker::Buffers buffers = { { "followup_mask", followupBuffer.get() } };

  if (segmentBaseline)
  {
    baselineBuffer = MakeMaskBuffer(baselineShape);
    buffers["baseline_mask"] = baselineBuffer.get();
  }

  const auto result = m_Impl->Call("track",
    { { "baseline_scan", ToUtf8(baseline) }, { "baseline_point", baselinePoint }, { "followup_scan", ToUtf8(followup) },
      { "followup_point", followupPoint }, { "segment_baseline", segmentBaseline },
      { "disable_tta", disableTestTimeAugmentation }, { "model_location", m_Impl->GetModelLocation() } },
    buffers, progress);

  TrackResult trackResult;
  trackResult.Followup = ToMaskResult(result.at("followup"), std::move(followupBuffer), followupShape);

  if (segmentBaseline)
    trackResult.Baseline = ToMaskResult(result.at("baseline"), std::move(baselineBuffer), baselineShape);

  return trackResult;
}

void mitk::LongiTrack::WorkerBackend::ReleaseScan(const fs::path& scan)
{
  m_Impl->Call("release", { { "scan", ToUtf8(scan) } }, {}, {});
}

void mitk::LongiTrack::WorkerBackend::Cancel()
{
  m_Impl->CancelRequested = true;
}

void mitk::LongiTrack::WorkerBackend::Abort()
{
  m_Impl->AbortRequested = true;
}
