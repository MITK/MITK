/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackMockBackend_h
#define QmitkLongiTrackMockBackend_h

#include <mitkLongiTrackBackend.h>

#include <condition_variable>
#include <map>
#include <mutex>
#include <random>

/** \brief A stand-in for the LongiTrack backend that runs no model, so the workflow can be tried without a backend.
 *
 * Its results are random but plausible:
 * - Propagation carries each point through the world coordinates of the two
 *   scans and adds noise (sigma 2 mm per axis). One point in ten gets no
 *   proposal, so that setting a point by hand can be tried.
 * - Each mask is a sphere around its point, with a radius drawn from 3 to
 *   12 mm for every mask, so volumes change between timepoints.
 *
 * Every point and mask takes about 0.3 s, with a progress message, so that
 * the busy state and Cancel can be tried, too.
 */
class QmitkLongiTrackMockBackend : public mitk::LongiTrack::Backend
{
public:
  /** \brief Whether Connect is to use the mock: the Workbench was started with MITK_LONGITRACK_MOCK_BACKEND=1. */
  static bool IsRequested();

  void PrepareScans(const std::vector<fs::path>& scans, const mitk::LongiTrack::ProgressCallback& progress) override;

  std::vector<mitk::LongiTrack::PointProposal> Propagate(const fs::path& baseline, const fs::path& followup,
    const std::vector<mitk::LongiTrack::ScanIndex>& points, const mitk::LongiTrack::ScanShape& followupShape,
    std::optional<unsigned int> refinementSteps, const mitk::LongiTrack::ProgressCallback& progress) override;

  mitk::LongiTrack::TrackResult Track(const fs::path& baseline, const mitk::LongiTrack::ScanShape& baselineShape,
    const mitk::LongiTrack::ScanIndex& baselinePoint, const fs::path& followup, const mitk::LongiTrack::ScanShape& followupShape,
    const mitk::LongiTrack::ScanIndex& followupPoint, bool segmentBaseline, bool disableTestTimeAugmentation,
    const mitk::LongiTrack::ProgressCallback& progress) override;

  void ReleaseScan(const fs::path& scan) override;

  void Cancel() override;

private:
  struct Scan
  {
    mitk::BaseGeometry::Pointer Geometry;
    mitk::LongiTrack::ScanShape Shape = { 0, 0, 0 };
  };

  const Scan& GetScan(const fs::path& path);
  void StartCall();
  void Pause(const mitk::LongiTrack::ProgressCallback& progress, const std::string& message);
  mitk::LongiTrack::MaskResult MakeSphere(const fs::path& scan, const mitk::LongiTrack::ScanIndex& centre);

  std::mutex m_Mutex;
  std::condition_variable m_Condition;
  bool m_Cancelled = false;

  std::map<fs::path, Scan> m_Scans;
  std::mt19937 m_Random{ std::random_device{}() };
};

#endif
