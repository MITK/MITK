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

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>

namespace
{
  /** The index of the mask's first voxel in the segmentation's (x,y,z) index space; the mask covers the full scan or
   *  exactly its bounds. */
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

  /** FNV-1a over the voxel's linear index; order-dependent, so the same set of positions visited in the same order gives the same value.
   *  The values are part of the saved lesion records: another definition or scan order raises the record version. */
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

std::map<mitk::Label::PixelType, mitk::LongiTrack::MaskScan> mitk::LongiTrack::ScanMasks(
  const MultiLabelSegmentation* segmentation, MultiLabelSegmentation::GroupIndexType group)
{
  const auto* groupImage = segmentation->GetGroupImage(group);
  ImageReadAccessor accessor(groupImage);
  const auto* voxels = static_cast<const Label::PixelType*>(accessor.GetData());

  std::uint64_t voxelCount = 1;
  for (unsigned int d = 0; d < groupImage->GetDimension(); ++d)
    voxelCount *= groupImage->GetDimension(d);

  const std::uint64_t sizeX = groupImage->GetDimension(0);
  const std::uint64_t sizeY = groupImage->GetDimension(1);
  const auto unlabeled = MultiLabelSegmentation::UNLABELED_VALUE;

  struct Accumulated
  {
    unsigned long long Count = 0;
    PositionHash Hash;
    std::array<itk::IndexValueType, 3> Min = { std::numeric_limits<itk::IndexValueType>::max(),
      std::numeric_limits<itk::IndexValueType>::max(), std::numeric_limits<itk::IndexValueType>::max() };
    std::array<itk::IndexValueType, 3> Max = { -1, -1, -1 };
  };

  std::map<Label::PixelType, Accumulated> accumulated;

  // Row by row in the order of the linear index, so the hash stays the one
  // saved cases hold. Most rows hold no label at all; a branch-free pass
  // over a row tells so at the cost of reading it.
  for (std::uint64_t row = 0; row < voxelCount / sizeX; ++row)
  {
    const auto* rowVoxels = voxels + row * sizeX;

    unsigned int labelled = 0;
    for (std::uint64_t x = 0; x < sizeX; ++x)
      labelled |= rowVoxels[x] ^ unlabeled;

    if (0 == labelled)
      continue;

    const auto y = static_cast<itk::IndexValueType>(row % sizeY);
    const auto z = static_cast<itk::IndexValueType>(row / sizeY);

    for (std::uint64_t x = 0; x < sizeX; ++x)
    {
      const auto value = rowVoxels[x];
      if (unlabeled == value)
        continue;

      auto& entry = accumulated[value];
      ++entry.Count;
      entry.Hash.Add(row * sizeX + x);

      const std::array<itk::IndexValueType, 3> index = { static_cast<itk::IndexValueType>(x), y, z };
      for (unsigned int d = 0; d < 3; ++d)
      {
        entry.Min[d] = std::min(entry.Min[d], index[d]);
        entry.Max[d] = std::max(entry.Max[d], index[d]);
      }
    }
  }

  std::map<Label::PixelType, MaskScan> scans;
  for (const auto& [value, entry] : accumulated)
  {
    itk::ImageRegion<3> box;
    for (unsigned int d = 0; d < 3; ++d)
    {
      box.SetIndex(d, entry.Min[d]);
      box.SetSize(d, static_cast<itk::SizeValueType>(entry.Max[d] - entry.Min[d] + 1));
    }

    scans[value] = { { entry.Count, entry.Hash.ToString() }, box };
  }

  return scans;
}
