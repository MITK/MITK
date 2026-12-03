/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackWorkerBackend.h>

#include "mitkLongiTrackWorkerModule.h"

#include <mitkImageWriteAccessor.h>
#include <mitkLabel.h>
#include <mitkLog.h>
#include <mitkSharedBuffer.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <mutex>

namespace
{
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

  /** The box of the bounds, (z,y,x) and half-open, out of the full-grid buffer. */
  mitk::Image::Pointer CopyBox(const mitk::SharedBuffer& buffer, const mitk::LongiTrack::ScanShape& shape,
    const mitk::LongiTrack::ScanBounds& bounds)
  {
    for (unsigned int d = 0; d < 3; ++d)
    {
      const auto& [begin, end] = bounds[d];
      if (begin < 0 || end > static_cast<long long>(shape[d]) || end <= begin)
        mitkThrowException(mitk::LongiTrack::BackendRequestException) << "The LongiTrack backend returned a mask outside its scan.";
    }

    const auto& [zBegin, zEnd] = bounds[0];
    const auto& [yBegin, yEnd] = bounds[1];
    const auto& [xBegin, xEnd] = bounds[2];
    unsigned int size[3] = { static_cast<unsigned int>(xEnd - xBegin), static_cast<unsigned int>(yEnd - yBegin),
      static_cast<unsigned int>(zEnd - zBegin) };

    auto box = mitk::Image::New();
    box->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, size);

    mitk::ImageWriteAccessor accessor(box);
    auto* target = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    const auto* source = static_cast<const mitk::Label::PixelType*>(buffer.GetData());

    for (auto z = zBegin; z < zEnd; ++z)
    {
      for (auto y = yBegin; y < yEnd; ++y)
      {
        const auto* row = source + (static_cast<std::size_t>(z) * shape[1] + y) * shape[2] + xBegin;
        target = std::copy(row, row + size[0], target);
      }
    }

    return box;
  }

  /** The mask's box only: the full grid would hold the shared memory of every mask of a call until the
   *  transfer, and make the transfer run over the whole scan. The buffer is released by the caller. */
  mitk::LongiTrack::MaskResult ToMaskResult(const nlohmann::json& entry, const mitk::SharedBuffer& buffer,
    const mitk::LongiTrack::ScanShape& shape)
  {
    mitk::LongiTrack::MaskResult result;
    result.Voxels = entry.at("voxels").get<unsigned long long>();

    // An empty mask clears the lesion as well when it is one empty voxel.
    result.Bounds = 0 != result.Voxels ? entry.at("bounds").get<mitk::LongiTrack::ScanBounds>()
                                       : mitk::LongiTrack::ScanBounds{ { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    result.Mask = CopyBox(buffer, shape, result.Bounds);
    return result;
  }

  /** None while the worker's engine is rebuilt with a model not known yet. */
  std::optional<mitk::LongiTrack::ModelInfo> ToModelInfo(const nlohmann::json& model)
  {
    if (!model.is_object())
      return std::nullopt;

    return mitk::LongiTrack::ModelInfo{ model.at("name").get<std::string>(), model.at("folder").get<std::string>(),
      model.at("device").get<std::string>() };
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

    if (!this->HasWorker())
    {
      if (nullptr != Worker)
        MITK_WARN << Worker->GetExitDescription();

      this->StartAndConnect(progress);
    }

    return this->CallWorker(function, params, buffers, progress);
  }

  /** False also for a worker whose process has ended between calls. */
  bool HasWorker() const
  {
    return nullptr != Worker && Worker->IsRunning();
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

        // A progress line is cosmetic: one of another type must not end the call.
        if (progress && report.is_object() && report.contains("message") && report.at("message").is_string())
          progress(report.at("message").get<std::string>());

        return !CancelRequested;
      };

    nlohmann::json result;

    try
    {
      result = Worker->Call("longitrack_worker." + function, params, buffers, hook);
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
    catch (const PythonWorkerException&)
    {
      // Refused before anything was sent, e.g. an overlapping call; the worker still serves.
      throw;
    }
    catch (...)
    {
      // Anything else comes from the hook, the abort included, and PythonWorker has ended the worker then.
      Worker.reset();
      throw;
    }

    if (const auto model = result.find("model"); model != result.end())
    {
      std::lock_guard<std::mutex> lock(Mutex);
      Model = ToModelInfo(*model);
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

  // The worker initializes whenever the location differs from the last one, so the model it reports was loaded
  // from the location sent with this call.
  const auto modelLocation = m_Impl->GetModelLocation();

  const auto result = m_Impl->Call("track",
    { { "baseline_scan", ToUtf8(baseline) }, { "baseline_point", baselinePoint }, { "followup_scan", ToUtf8(followup) },
      { "followup_point", followupPoint }, { "segment_baseline", segmentBaseline },
      { "disable_tta", disableTestTimeAugmentation }, { "model_location", modelLocation } },
    buffers, progress);

  TrackResult trackResult;
  trackResult.ModelLocation = modelLocation;
  trackResult.Model = ToModelInfo(result.at("model"));
  trackResult.Followup = ToMaskResult(result.at("followup"), *followupBuffer, followupShape);

  if (segmentBaseline)
    trackResult.Baseline = ToMaskResult(result.at("baseline"), *baselineBuffer, baselineShape);

  return trackResult;
}

void mitk::LongiTrack::WorkerBackend::ReleaseScan(const fs::path& scan)
{
  if (!m_Impl->HasWorker())
    return;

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
