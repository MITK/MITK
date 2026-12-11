/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackMockBackend.h"

#include <mitkEnvironment.h>
#include <mitkIOUtil.h>
#include <mitkImage.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabel.h>

#include <algorithm>
#include <chrono>
#include <cmath>

using mitk::LongiTrack::MaskResult;
using mitk::LongiTrack::PointProposal;
using mitk::LongiTrack::ProgressCallback;
using mitk::LongiTrack::ScanIndex;
using mitk::LongiTrack::ScanShape;
using mitk::LongiTrack::TrackResult;

namespace
{
  constexpr double NoiseSigma = 2.0;
  constexpr double NoProposalRate = 0.1;
  constexpr double MinRadius = 3.0;
  constexpr double MaxRadius = 12.0;
  constexpr std::chrono::milliseconds StepDuration(300);

  mitk::Point3D ToMitkIndex(const ScanIndex& index)
  {
    mitk::Point3D mitkIndex;
    mitkIndex[0] = index[2];
    mitkIndex[1] = index[1];
    mitkIndex[2] = index[0];
    return mitkIndex;
  }
}

bool QmitkLongiTrackMockBackend::IsRequested()
{
  return "1" == mitk::GetEnv("MITK_LONGITRACK_MOCK_BACKEND").value_or("");
}

void QmitkLongiTrackMockBackend::PrepareScans(const std::vector<fs::path>& scans, const ProgressCallback& progress)
{
  this->StartCall();

  for (std::size_t i = 0; i < scans.size(); ++i)
  {
    this->Pause(progress, "Mock: preparing scan " + std::to_string(i + 1) + " of " + std::to_string(scans.size()));
    this->GetScan(scans[i]);
  }
}

std::vector<PointProposal> QmitkLongiTrackMockBackend::Propagate(const fs::path& baseline, const fs::path& followup,
  const std::vector<ScanIndex>& points, const ScanShape& followupShape, [[maybe_unused]] std::optional<unsigned int> refinementSteps,
  const ProgressCallback& progress)
{
  this->StartCall();

  const auto& baselineScan = this->GetScan(baseline);
  const auto& followupScan = this->GetScan(followup);

  std::normal_distribution<double> noise(0.0, NoiseSigma);
  std::bernoulli_distribution noProposal(NoProposalRate);

  std::vector<PointProposal> proposals;
  for (std::size_t i = 0; i < points.size(); ++i)
  {
    this->Pause(progress, "Mock: propagating point " + std::to_string(i + 1) + " of " + std::to_string(points.size()));

    PointProposal proposal;
    if (noProposal(m_Random))
    {
      proposals.push_back(proposal);
      continue;
    }

    mitk::Point3D world;
    baselineScan.Geometry->IndexToWorld(ToMitkIndex(points[i]), world);
    for (unsigned int d = 0; d < 3; ++d)
      world[d] += noise(m_Random);

    mitk::Point3D mitkIndex;
    followupScan.Geometry->WorldToIndex(world, mitkIndex);

    ScanIndex index = { mitkIndex[2], mitkIndex[1], mitkIndex[0] };
    for (unsigned int d = 0; d < 3; ++d)
    {
      const auto clamped = std::clamp(index[d], 0.0, static_cast<double>(followupShape[d]) - 1.0);
      proposal.OutOfBounds = proposal.OutOfBounds || clamped != index[d];
      index[d] = clamped;
    }

    proposal.FollowupIndex = index;
    proposals.push_back(proposal);
  }

  return proposals;
}

TrackResult QmitkLongiTrackMockBackend::Track(const fs::path& baseline, [[maybe_unused]] const ScanShape& baselineShape,
  const ScanIndex& baselinePoint, const fs::path& followup, [[maybe_unused]] const ScanShape& followupShape,
  const ScanIndex& followupPoint, bool segmentBaseline, [[maybe_unused]] bool disableTestTimeAugmentation,
  const ProgressCallback& progress)
{
  this->StartCall();

  TrackResult result;
  this->Pause(progress, "Mock: segmenting the follow-up");
  result.Followup = this->MakeSphere(followup, followupPoint);

  if (segmentBaseline)
  {
    this->Pause(progress, "Mock: segmenting the baseline");
    result.Baseline = this->MakeSphere(baseline, baselinePoint);
  }

  // So that a mock mask never passes for one of a real model.
  result.Model = mitk::LongiTrack::ModelInfo{ "mock", "", "cpu" };
  return result;
}

void QmitkLongiTrackMockBackend::ReleaseScan(const fs::path& scan)
{
  m_Scans.erase(scan);
}

void QmitkLongiTrackMockBackend::Cancel()
{
  std::lock_guard<std::mutex> lock(m_Mutex);
  m_Cancelled = true;
  m_Condition.notify_all();
}

const QmitkLongiTrackMockBackend::Scan& QmitkLongiTrackMockBackend::GetScan(const fs::path& path)
{
  const auto iter = m_Scans.find(path);
  if (m_Scans.end() != iter)
    return iter->second;

  const auto image = mitk::IOUtil::Load<mitk::Image>(path.string());

  Scan scan;
  scan.Geometry = image->GetGeometry()->Clone();
  scan.Shape = { image->GetDimension(2), image->GetDimension(1), image->GetDimension(0) };
  return m_Scans.emplace(path, scan).first->second;
}

void QmitkLongiTrackMockBackend::StartCall()
{
  // A cancel that arrived between calls must not end the next one.
  std::lock_guard<std::mutex> lock(m_Mutex);
  m_Cancelled = false;
}

void QmitkLongiTrackMockBackend::Pause(const ProgressCallback& progress, const std::string& message)
{
  if (progress)
    progress(message);

  std::unique_lock<std::mutex> lock(m_Mutex);
  if (m_Condition.wait_for(lock, StepDuration, [this]() { return m_Cancelled; }))
    mitkThrowException(mitk::LongiTrack::CancelledException) << "Cancelled.";
}

MaskResult QmitkLongiTrackMockBackend::MakeSphere(const fs::path& scanPath, const ScanIndex& centre)
{
  const auto& scan = this->GetScan(scanPath);
  const auto spacing = scan.Geometry->GetSpacing();
  const std::array<double, 3> zyxSpacing = { spacing[2], spacing[1], spacing[0] };
  const auto radius = std::uniform_real_distribution<double>(MinRadius, MaxRadius)(m_Random);

  MaskResult result;
  for (unsigned int d = 0; d < 3; ++d)
  {
    const auto reach = radius / zyxSpacing[d];
    const auto shape = static_cast<long long>(scan.Shape[d]);
    const auto begin = std::clamp(static_cast<long long>(std::floor(centre[d] - reach)), 0LL, shape);
    const auto end = std::clamp(static_cast<long long>(std::ceil(centre[d] + reach)) + 1, begin, shape);
    result.Bounds[d] = { begin, end };
  }

  const std::array<unsigned int, 3> extent = {
    static_cast<unsigned int>(result.Bounds[0][1] - result.Bounds[0][0]),
    static_cast<unsigned int>(result.Bounds[1][1] - result.Bounds[1][0]),
    static_cast<unsigned int>(result.Bounds[2][1] - result.Bounds[2][0])
  };

  if (0 == extent[0] || 0 == extent[1] || 0 == extent[2])
    mitkThrowException(mitk::LongiTrack::BackendRequestException) << "Mock: the point lies outside the scan.";

  unsigned int dimensions[3] = { extent[2], extent[1], extent[0] };
  result.Mask = mitk::Image::New();
  result.Mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dimensions);

  mitk::ImageWriteAccessor accessor(result.Mask);
  auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());

  for (unsigned int z = 0; z < extent[0]; ++z)
  {
    const auto dz = (static_cast<double>(result.Bounds[0][0] + z) - centre[0]) * zyxSpacing[0];
    for (unsigned int y = 0; y < extent[1]; ++y)
    {
      const auto dy = (static_cast<double>(result.Bounds[1][0] + y) - centre[1]) * zyxSpacing[1];
      for (unsigned int x = 0; x < extent[2]; ++x)
      {
        const auto dx = (static_cast<double>(result.Bounds[2][0] + x) - centre[2]) * zyxSpacing[2];
        const bool inside = dx * dx + dy * dy + dz * dz <= radius * radius;
        voxels[(static_cast<std::size_t>(z) * extent[1] + y) * extent[2] + x] = inside ? 1 : 0;
        result.Voxels += inside ? 1 : 0;
      }
    }
  }

  return result;
}
