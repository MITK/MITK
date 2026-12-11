/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackVolumes.h>

#include <mitkImageAccessorBase.h>

mitk::LongiTrack::Volumes::Volumes(const Case* aCase)
  : m_Case(aCase)
{
  if (nullptr == m_Case)
    mitkThrowException(Exception) << "Volumes need a case.";
}

std::optional<double> mitk::LongiTrack::Volumes::GetMilliliters(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = m_Case->GetEntry(lesion, timepoint);

  if (!entry.has_value())
    return std::nullopt;

  // The chain ended: the label's voxels were erased.
  if (PointState::Absent == entry->State)
    return 0.0;

  // A stale mask no longer fits the lesion's points; its volume would be read as the lesion's.
  if (PointState::NotAssessable == entry->State || !entry->Basis.has_value() || entry->MaskStale)
    return std::nullopt;

  const auto* segmentation = m_Case->GetSegmentation(timepoint);
  const auto value = static_cast<Label::PixelType>(m_Case->GetLesionNumber(lesion));
  const auto group = segmentation->GetGroupIndexOfLabel(value);
  const auto groupImageTime = segmentation->GetGroupImage(group)->GetMTime();

  auto& measured = m_Cache[{ segmentation, group }];
  if (measured.GroupImageTime != groupImageTime)
  {
    try
    {
      measured.Measures = segmentation->MeasureLabels(group, 0);
    }
    catch (const MemoryIsLockedException&)
    {
      // Only while another thread writes the group; nothing is cached, so the next call measures.
      measured.GroupImageTime = 0;
      return std::nullopt;
    }

    measured.GroupImageTime = groupImageTime;
  }

  const auto measure = measured.Measures.find(value);
  if (measured.Measures.end() == measure)
    return 0.0;

  return static_cast<double>(measure->second.VoxelCount) * segmentation->GetVoxelVolume(0) / 1000.0;
}
