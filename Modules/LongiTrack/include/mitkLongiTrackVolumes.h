/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackVolumes_h
#define mitkLongiTrackVolumes_h

#include <mitkLongiTrackCase.h>

#include <map>
#include <optional>
#include <utility>

namespace mitk::LongiTrack
{
  /** \brief Lesion volumes of a case: a mask's voxel count times the voxel volume, see
   *  MultiLabelSegmentation::MeasureLabels() and MultiLabelSegmentation::GetVoxelVolume().
   *
   * Measured on the calling thread when asked, and kept until the voxels of
   * the lesion's group change, so a value always belongs to the current
   * voxels. A change of a lesion's record or of the active label keeps it.
   * Use it from the thread that changes the case.
   */
  class MITKLONGITRACK_EXPORT Volumes
  {
  public:
    explicit Volumes(const Case* aCase);

    /** \brief The lesion's volume on the timepoint in ml.
     *
     * Absent: 0 ml. A current mask: its volume, 0 ml without voxels. None:
     * no entry, NotAssessable, not segmented, or a stale mask. None also
     * while another thread writes the lesion's voxels; the write's end
     * changes the case, and the next call measures.
     */
    std::optional<double> GetMilliliters(const LesionUID& lesion, std::size_t timepoint) const;

  private:
    struct Measured
    {
      itk::ModifiedTimeType GroupImageTime = 0;
      MultiLabelSegmentation::LabelMeasureMapType Measures;
    };

    const Case* m_Case;
    mutable std::map<std::pair<const MultiLabelSegmentation*, MultiLabelSegmentation::GroupIndexType>, Measured> m_Cache;
  };
}

#endif
