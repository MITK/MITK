/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackStubBackend_h
#define mitkLongiTrackStubBackend_h

#include <mitkLongiTrackBackend.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabel.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace mitk::LongiTrack::Test
{
  /** \brief A backend that answers from canned rules and records every call.
   *
   * Propagate maps each point through ProposalFor, the identity by default,
   * so a point keeps its voxel index. Track returns a box of 3x3x3 voxels
   * around each point, clipped to the scan, as a patch with its bounds.
   * Calls can be delayed; a delayed call ends early when cancelled.
   */
  class StubBackend : public Backend
  {
  public:
    struct Call
    {
      std::string Method;
      std::vector<fs::path> Scans;
      std::vector<ScanIndex> Points;
      /** The follow-up's shape. */
      ScanShape Shape = { 0, 0, 0 };
      std::optional<unsigned int> RefinementSteps;
      bool SegmentBaseline = false;
      bool DisableTestTimeAugmentation = false;
      ScanShape BaselineShape = { 0, 0, 0 };
    };

    std::function<std::optional<ScanIndex>(const ScanIndex&)> ProposalFor = [](const ScanIndex& index) { return index; };
    std::function<bool(const ScanIndex&)> OutOfBoundsFor = [](const ScanIndex&) { return false; };

    std::vector<Call> GetCalls() const
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      return m_Calls;
    }

    std::vector<Call> GetCalls(const std::string& method) const
    {
      std::vector<Call> calls;
      for (const auto& call : this->GetCalls())
      {
        if (call.Method == method)
          calls.push_back(call);
      }
      return calls;
    }

    /** \brief Waits until the method was called as often; false after 10 s. */
    bool WaitForCall(const std::string& method, std::size_t count = 1) const
    {
      std::unique_lock<std::mutex> lock(m_Mutex);
      return m_Condition.wait_for(lock, std::chrono::seconds(10), [&]()
        {
          return static_cast<std::size_t>(std::count_if(m_Calls.begin(), m_Calls.end(), [&](const Call& call) { return call.Method == method; })) >= count;
        });
    }

    /** \brief Delays the next calls of the method, one entry per call. */
    void AddDelay(const std::string& method, std::chrono::milliseconds delay)
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      m_Delays[method].push_back(delay);
    }

    void SetProgressMessage(const std::string& message)
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      m_ProgressMessage = message;
    }

    void PrepareScans(const std::vector<fs::path>& scans, const ProgressCallback& progress) override
    {
      this->Record({ "PrepareScans", scans });
      this->Wait("PrepareScans", progress);
    }

    std::vector<PointProposal> Propagate(const fs::path& baseline, const fs::path& followup, const std::vector<ScanIndex>& points,
      const ScanShape& followupShape, std::optional<unsigned int> refinementSteps, const ProgressCallback& progress) override
    {
      Call call{ "Propagate", { baseline, followup }, points, followupShape, refinementSteps };
      this->Record(call);
      this->Wait("Propagate", progress);

      std::vector<PointProposal> proposals;
      for (const auto& point : points)
        proposals.push_back({ this->ProposalFor(point), this->OutOfBoundsFor(point), {} });

      return proposals;
    }

    TrackResult Track(const fs::path& baseline, const ScanShape& baselineShape, const ScanIndex& baselinePoint,
      const fs::path& followup, const ScanShape& followupShape, const ScanIndex& followupPoint, bool segmentBaseline,
      bool disableTestTimeAugmentation, const ProgressCallback& progress) override
    {
      Call call{ "Track", { baseline, followup }, { baselinePoint, followupPoint }, followupShape };
      call.BaselineShape = baselineShape;
      call.SegmentBaseline = segmentBaseline;
      call.DisableTestTimeAugmentation = disableTestTimeAugmentation;
      this->Record(call);
      this->Wait("Track", progress);

      TrackResult result;
      result.Followup = this->BoxAround(followup, followupPoint);
      if (segmentBaseline)
        result.Baseline = this->BoxAround(baseline, baselinePoint);

      return result;
    }

    /** \brief Gives every mask a storage, whose release is recorded. */
    void SetStorageWithMasks(bool storage)
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      m_StorageWithMasks = storage;
    }

    /** \brief The threads on which mask storages were released, in order. */
    std::vector<std::thread::id> GetStorageReleaseThreads() const
    {
      std::lock_guard<std::mutex> lock(m_StorageReleases->Mutex);
      return m_StorageReleases->Threads;
    }

    void ReleaseScan(const fs::path& scan) override
    {
      this->Record({ "ReleaseScan", { scan } });
      this->Wait("ReleaseScan", {});
    }

    void Cancel() override
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      m_Cancelled = true;
      m_Condition.notify_all();
    }

  private:
    void Record(const Call& call)
    {
      {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Calls.push_back(call);
      }

      m_Condition.notify_all();
    }

    void Wait(const std::string& method, const ProgressCallback& progress)
    {
      std::unique_lock<std::mutex> lock(m_Mutex);

      if (!m_ProgressMessage.empty() && progress)
        progress(m_ProgressMessage);

      auto& delays = m_Delays[method];
      if (delays.empty())
        return;

      const auto delay = delays.front();
      delays.pop_front();

      if (m_Condition.wait_for(lock, delay, [this]() { return m_Cancelled; }))
      {
        m_Cancelled = false;
        mitkThrowException(CancelledException) << "Cancelled.";
      }
    }

    struct StorageReleases
    {
      std::mutex Mutex;
      std::vector<std::thread::id> Threads;
    };

    MaskResult BoxAround(const fs::path& scan, const ScanIndex& point)
    {
      const auto image = IOUtil::Load<Image>(scan.string());
      const std::array<long long, 3> shape = { image->GetDimension(2), image->GetDimension(1), image->GetDimension(0) };

      MaskResult result;
      for (unsigned int d = 0; d < 3; ++d)
      {
        const auto center = static_cast<long long>(std::llround(point[d]));
        result.Bounds[d] = { std::max(0LL, center - 1), std::min(shape[d], center + 2) };
      }

      unsigned int dim[3];
      for (unsigned int d = 0; d < 3; ++d)
        dim[d] = static_cast<unsigned int>(result.Bounds[2 - d][1] - result.Bounds[2 - d][0]);

      result.Mask = Image::New();
      result.Mask->Initialize(MakeScalarPixelType<Label::PixelType>(), 3, dim);
      result.Voxels = static_cast<unsigned long long>(dim[0]) * dim[1] * dim[2];

      {
        ImageWriteAccessor accessor(result.Mask);
        std::fill_n(static_cast<Label::PixelType*>(accessor.GetData()), result.Voxels, Label::PixelType(1));
      }

      std::lock_guard<std::mutex> lock(m_Mutex);
      if (m_StorageWithMasks)
      {
        result.Storage = std::shared_ptr<void>(new int(0), [releases = m_StorageReleases](void* storage)
          {
            delete static_cast<int*>(storage);
            std::lock_guard<std::mutex> releasesLock(releases->Mutex);
            releases->Threads.push_back(std::this_thread::get_id());
          });
      }

      return result;
    }

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Condition;
    std::vector<Call> m_Calls;
    std::map<std::string, std::deque<std::chrono::milliseconds>> m_Delays;
    std::string m_ProgressMessage;
    bool m_Cancelled = false;
    bool m_StorageWithMasks = false;

    // Shared with the storages, which can outlive the stub.
    std::shared_ptr<StorageReleases> m_StorageReleases = std::make_shared<StorageReleases>();
  };
}

#endif
