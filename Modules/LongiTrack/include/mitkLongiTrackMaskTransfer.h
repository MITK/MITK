/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackMaskTransfer_h
#define mitkLongiTrackMaskTransfer_h

#include <mitkLongiTrackScanFile.h>

#include <mitkLabelSetImage.h>

#include <itkImageRegion.h>

#include <map>
#include <string>

namespace mitk::LongiTrack
{
  /** \brief Copies a backend mask into one lesion's label.
   *
   * The mask's voxels are 1 inside the lesion and 0 elsewhere. It covers
   * either the scan's full voxel grid or exactly the box given by \c bounds.
   * This function assigns the mask its geometry: the segmentation's grid, or
   * the part of it at \c bounds.
   *
   * The lesion's previous voxels are replaced. Voxels of every other label of
   * the group stay unchanged, whatever their lock state in the UI.
   *
   * \throw mitk::LongiTrack::GridMismatchException if the scan's grid differs from the segmentation's.
   * \throw mitk::LongiTrack::Exception if the mask or the segmentation is null, the mask is not a 3D image of
   *        mitk::Label::PixelType, the segmentation has no label \c lesionValue, or the mask does not fit the scan
   *        or \c bounds.
   */
  MITKLONGITRACK_EXPORT void TransferMask(Image* mask, const ScanBounds& bounds, const ScanFile& scan,
    MultiLabelSegmentation* segmentation, Label::PixelType lesionValue);

  /** \brief What a label's voxels were at one moment, to tell later whether they changed. */
  struct MaskSnapshot
  {
    unsigned long long Voxels = 0;

    /** Hash of the voxel positions; it also changes when as many voxels are added as removed. */
    std::string Hash;

    bool operator==(const MaskSnapshot&) const = default;
  };

  /** \brief A label's snapshot, and where its voxels are. */
  struct MaskScan
  {
    MaskSnapshot Snapshot;

    /** The smallest region of the group image's index space that holds every voxel of the label. */
    itk::ImageRegion<3> Box;
  };

  /** \brief Scans every label in a group, in one pass.
   *
   * Labels without voxels get no entry.
   */
  MITKLONGITRACK_EXPORT std::map<Label::PixelType, MaskScan> ScanMasks(
    const MultiLabelSegmentation* segmentation, MultiLabelSegmentation::GroupIndexType group);
}

#endif
