/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackQuality_h
#define mitkLongiTrackQuality_h

#include <MitkLongiTrackExports.h>

#include <optional>
#include <string>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief Trade-off between speed and quality of the backend's results.
   *
   * The levels and their parameters are those of the LongiTrack napari
   * plugin, so the same name means the same settings in both front ends.
   */
  enum class Quality
  {
    Fastest,
    Fast,
    Balanced,
    Detailed,
    Best
  };

  MITKLONGITRACK_EXPORT std::vector<Quality> GetQualities();

  /** \brief The persisted and displayed name, e.g. "Balanced". */
  MITKLONGITRACK_EXPORT std::string ToString(Quality quality);

  /** \throw mitk::LongiTrack::Exception for an unknown name. */
  MITKLONGITRACK_EXPORT Quality QualityFromString(const std::string& name);

  /** \brief Refinement steps of the registration for propagation; none means no refinement. */
  MITKLONGITRACK_EXPORT std::optional<unsigned int> GetRefinementSteps(Quality quality);

  /** \brief Whether segmentation uses test-time augmentation. */
  MITKLONGITRACK_EXPORT bool UsesTestTimeAugmentation(Quality quality);
}

#endif
