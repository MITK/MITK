/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkDICOMSegWriterChecks_h
#define mitkDICOMSegWriterChecks_h

#include <mitkExceptionMacro.h>
#include <mitkLabelSetImage.h>

#include <algorithm>
#include <functional>

// Header-only: the Multilabel test driver tests these checks without linking this autoload module.
namespace mitk::DICOMSegWriterChecks
{
  /**
   * \brief Thrown by CheckSegmentOrder when the segment images of a DICOM SEG group are not in
   *        strictly ascending label value order.
   *
   * Reports an internal error of the DICOM SEG writer, not a property of the segmentation: the
   * writer orders the images itself, so no change to the input or the write options avoids it.
   */
  class SegmentOrderException : public mitk::Exception
  {
  public:
    mitkExceptionClassMacro(SegmentOrderException, mitk::Exception);
  };

  /**
   * \brief Checks that the label values of the segment images of one group, in the order the
   *        DICOM SEG writer hands the images to dcmqi, are strictly ascending.
   *
   * dcmqi numbers the segments by their position among the images that have voxels. Only in
   * ascending value order is that number the label's rank among the labels with voxels, which
   * is its value if these are 1..N; in any other order the labels would be renumbered without
   * notice.
   *
   * \param labelValues The label values of the segment images, in the order handed to dcmqi.
   * \param group The group the images belong to; named in the exception.
   * \throw SegmentOrderException naming the group if a value is not greater than the one before it.
   */
  inline void CheckSegmentOrder(const MultiLabelSegmentation::LabelValueVectorType& labelValues,
                                MultiLabelSegmentation::GroupIndexType group)
  {
    const auto it = std::adjacent_find(labelValues.begin(), labelValues.end(), std::greater_equal<>());
    if (it != labelValues.end())
      mitkThrowException(SegmentOrderException)
        << "Cannot write DICOM SEG group " << group << ": internal error, its segment images are not in "
        << "strictly ascending label value order (" << *it << " before " << *(it + 1)
        << "), so dcmqi would number the segments wrongly.";
  }
}

#endif
