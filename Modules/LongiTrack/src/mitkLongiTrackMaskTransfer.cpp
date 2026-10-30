/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackMaskTransfer.h>

#include <mitkLongiTrackExceptions.h>

#include <mitkImageReadAccessor.h>

#include <iomanip>
#include <sstream>

namespace
{
  /** The voxel box of the mask in the segmentation's (x,y,z) index space. */
  std::array<long long, 3> MaskOffset(const mitk::Image* mask, const mitk::LongiTrack::ScanBounds& bounds,
    const mitk::LongiTrack::ScanShape& shape)
  {
    const std::array<long long, 3> maskSize = { mask->GetDimension(0), mask->GetDimension(1), mask->GetDimension(2) };
    const std::array<long long, 3> fullSize = { shape[2], shape[1], shape[0] };

    if (maskSize == fullSize)
      return { 0, 0, 0 };

    std::array<long long, 3> offset;

    for (unsigned int d = 0; d < 3; ++d)
    {
      // bounds are (z,y,x), MITK indices (x,y,z).
      const auto& [begin, end] = bounds[2 - d];

      if (begin < 0 || end > fullSize[d] || end - begin != maskSize[d])
        mitkThrowException(mitk::LongiTrack::Exception) << "The mask covers neither the full scan nor its bounds.";

      offset[d] = begin;
    }

    return offset;
  }

  /** Puts the mask onto the segmentation's grid, shifted to the mask's offset. */
  void AssignGeometry(mitk::Image* mask, const mitk::BaseGeometry* segmentationGeometry, const std::array<long long, 3>& offset)
  {
    mitk::Point3D firstIndex;
    for (unsigned int d = 0; d < 3; ++d)
      firstIndex[d] = static_cast<mitk::ScalarType>(offset[d]);

    mitk::Point3D origin;
    segmentationGeometry->IndexToWorld(firstIndex, origin);

    auto transform = mitk::AffineTransform3D::New();
    transform->SetMatrix(segmentationGeometry->GetIndexToWorldTransform()->GetMatrix());
    transform->SetOffset(origin.GetVectorFromOrigin());
    mask->GetGeometry()->SetIndexToWorldTransform(transform);

    // Part of the grid: a mask on a plain grid, as SharedBuffer::AsImage() gives, may lack it.
    mask->GetGeometry()->SetImageGeometry(segmentationGeometry->GetImageGeometry());
  }

  /** FNV-1a over the voxel's linear index; order-dependent, so the same set of positions visited in the same order gives the same value. */
  struct PositionHash
  {
    std::uint64_t Value = 14695981039346656037ull;

    void Add(std::uint64_t position)
    {
      for (unsigned int byte = 0; byte < 8; ++byte)
      {
        Value ^= (position >> (8 * byte)) & 0xFF;
        Value *= 1099511628211ull;
      }
    }

    std::string ToString() const
    {
      std::ostringstream stream;
      stream << std::hex << std::setw(16) << std::setfill('0') << Value;
      return stream.str();
    }
  };
}

void mitk::LongiTrack::TransferMask(Image* mask, const ScanBounds& bounds, const ScanFile& scan,
  MultiLabelSegmentation* segmentation, Label::PixelType lesionValue)
{
  if (nullptr == mask || nullptr == segmentation)
    mitkThrowException(Exception) << "Cannot transfer a mask without mask or segmentation.";

  if (3 != mask->GetDimension() || mask->GetPixelType() != MakeScalarPixelType<Label::PixelType>())
    mitkThrowException(Exception) << "A mask must be a 3D image of the label pixel type.";

  if (!segmentation->ExistLabel(lesionValue))
    mitkThrowException(Exception) << "The segmentation has no label " << lesionValue << ".";

  const auto* segmentationGeometry = segmentation->GetGeometry();
  scan.CheckGrid(*segmentationGeometry);

  AssignGeometry(mask, segmentationGeometry, MaskOffset(mask, bounds, scan.GetShape()));

  const auto group = segmentation->GetGroupIndexOfLabel(lesionValue);

  // TransferLabelContent decides from the lock state in this vector which
  // labels it may overwrite, so the vector, not the UI's locks, is what keeps
  // every other lesion intact.
  ConstLabelVector destinationLabels;
  for (const auto& label : segmentation->GetConstLabelsByValue(segmentation->GetLabelValuesByGroup(group)))
  {
    auto copy = label->Clone();
    copy->SetLocked(label->GetValue() != lesionValue);
    destinationLabels.push_back(copy.GetPointer());
  }

  mitk::TransferLabelContent(mask, segmentation->GetGroupImage(group), destinationLabels,
    MultiLabelSegmentation::UNLABELED_VALUE, MultiLabelSegmentation::UNLABELED_VALUE, false,
    { { 1, lesionValue } }, MultiLabelSegmentation::MergeStyle::Replace, MultiLabelSegmentation::OverwriteStyle::RegardLocks);
}

std::map<mitk::Label::PixelType, mitk::LongiTrack::MaskSnapshot> mitk::LongiTrack::ComputeMaskSnapshots(
  const MultiLabelSegmentation* segmentation, MultiLabelSegmentation::GroupIndexType group)
{
  const auto* groupImage = segmentation->GetGroupImage(group);
  ImageReadAccessor accessor(groupImage);
  const auto* voxels = static_cast<const Label::PixelType*>(accessor.GetData());

  std::uint64_t voxelCount = 1;
  for (unsigned int d = 0; d < groupImage->GetDimension(); ++d)
    voxelCount *= groupImage->GetDimension(d);

  std::map<Label::PixelType, std::pair<unsigned long long, PositionHash>> accumulated;

  for (std::uint64_t position = 0; position < voxelCount; ++position)
  {
    const auto value = voxels[position];
    if (MultiLabelSegmentation::UNLABELED_VALUE == value)
      continue;

    auto& [count, hash] = accumulated[value];
    ++count;
    hash.Add(position);
  }

  std::map<Label::PixelType, MaskSnapshot> snapshots;
  for (const auto& [value, entry] : accumulated)
    snapshots[value] = { entry.first, entry.second.ToString() };

  return snapshots;
}
