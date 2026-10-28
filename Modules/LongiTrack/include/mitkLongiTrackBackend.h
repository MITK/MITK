/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackBackend_h
#define mitkLongiTrackBackend_h

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackScanFile.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief A backend call ended because the user cancelled it. */
  class MITKLONGITRACK_EXPORT CancelledException : public Exception
  {
  public:
    mitkExceptionClassMacro(CancelledException, Exception);
  };

  /** \brief The backend rejected a request. */
  class MITKLONGITRACK_EXPORT BackendRequestException : public Exception
  {
  public:
    mitkExceptionClassMacro(BackendRequestException, Exception);
  };

  /** \brief The backend's proposal for one propagated point. */
  struct PointProposal
  {
    /** The point on the follow-up, or none if the backend found none. */
    std::optional<ScanIndex> FollowupIndex;

    /** The proposal was clipped to the follow-up's volume. */
    bool OutOfBounds = false;

    /** Why the backend could not propagate the point, if it could not. */
    std::string Error;
  };

  /** \brief A lesion mask on one scan. */
  struct MaskResult
  {
    /** Voxels of mitk::Label::PixelType, 1 inside, covering the scan's full grid or exactly Bounds.
     *  Its geometry is not meaningful; TransferMask() assigns it. */
    Image::Pointer Mask;

    ScanBounds Bounds;

    /** 0 means the backend found no lesion voxel. */
    unsigned long long Voxels = 0;

    std::string Notes;
  };

  /** \brief The masks of one lesion in one pair. */
  struct TrackResult
  {
    MaskResult Followup;

    /** Only if the baseline was requested. */
    std::optional<MaskResult> Baseline;
  };

  /** \brief Receives the backend's progress messages, on the thread that makes the call. */
  using ProgressCallback = std::function<void(const std::string& message)>;

  /** \brief The LongiTrack backend as the session uses it.
   *
   * Scans are addressed by the paths of their scan files. Before the first
   * call that uses a scan, PrepareScans() makes it available to the backend.
   *
   * All calls except Cancel() block and come from one thread, which is never
   * the UI thread. Cancel() may come from any thread; the call that runs at
   * that moment then throws mitk::LongiTrack::CancelledException.
   *
   * A call must not run an event loop on its thread: the session queues
   * other jobs there, which that loop would run in the middle of the call.
   */
  class MITKLONGITRACK_EXPORT Backend
  {
  public:
    virtual ~Backend();

    virtual void PrepareScans(const std::vector<fs::path>& scans, const ProgressCallback& progress) = 0;

    /** \brief Proposes each baseline point's position on the follow-up, one result per point in input order. */
    virtual std::vector<PointProposal> Propagate(const fs::path& baseline, const fs::path& followup,
      const std::vector<ScanIndex>& points, const ScanShape& followupShape, std::optional<unsigned int> refinementSteps,
      const ProgressCallback& progress) = 0;

    /** \brief Segments one lesion of a pair from its verified points. */
    virtual TrackResult Track(const fs::path& baseline, const ScanIndex& baselinePoint, const fs::path& followup,
      const ScanIndex& followupPoint, bool segmentBaseline, bool disableTestTimeAugmentation, const ProgressCallback& progress) = 0;

    virtual void ReleaseScan(const fs::path& scan) = 0;

    virtual void Cancel() = 0;
  };
}

#endif
