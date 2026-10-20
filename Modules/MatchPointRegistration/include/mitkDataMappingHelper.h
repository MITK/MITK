/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkDataMappingHelper_h
#define mitkDataMappingHelper_h

#include <mitkBaseData.h>
#include <mitkDataStorage.h>
#include <mitkImageMappingHelper.h>

#include <mapRegistrationBase.h>

#include <optional>
#include <string>
#include <vector>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief How data is mapped with a registration.
   *
   * The defaults are those for images; DataMappingHelper::GetDefaultSettings() gives the
   * defaults for a given input.
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT DataMappingSettings
  {
    /** \brief Only refine the geometry of the input instead of resampling it (images only). */
    bool m_RefineGeometry = false;

    /** \brief Fill result pixels outside the input with m_PaddingValue; otherwise mapping fails there. */
    bool m_AllowUndefinedPixels = true;

    /** \brief Value of result pixels outside the input. */
    double m_PaddingValue = 0.0;

    /** \brief Fill result pixels the registration cannot map with m_ErrorValue; otherwise mapping fails there. */
    bool m_AllowUnregisteredPixels = true;

    /** \brief Value of result pixels the registration cannot map. */
    double m_ErrorValue = 0.0;

    /** \brief Interpolation when resampling images; segmentations and point sets use none. */
    ImageMappingInterpolator::Type m_Interpolator = ImageMappingInterpolator::Linear;
  };

  /**
   * \brief Maps images, segmentations and point sets with a registration, and names the results.
   */
  namespace DataMappingHelper
  {
    /**
     * \brief Maps an image, a segmentation or a point set with a registration.
     *
     * Images and segmentations are resampled through the inverse kernel onto the reference
     * geometry, or, with DataMappingSettings::m_RefineGeometry, get a refined geometry (images
     * only). Point sets are mapped through the direct kernel. All time steps of the input are
     * mapped.
     *
     * \param[in] input The data to map.
     * \param[in] registration The registration to map with.
     * \param[in] referenceGeometry Geometry of the result grid; nullptr for the input's own.
     *            Ignored for point sets and for geometry refinement.
     * \param[in] settings How to map.
     * \return The mapped data.
     * \throw mitk::Exception if the input is no supported type or the mapping fails.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT BaseData::Pointer Map(const BaseData* input,
                                                            const ::map::core::RegistrationBase* registration,
                                                            const BaseGeometry* referenceGeometry,
                                                            const DataMappingSettings& settings);

    /**
     * \brief The defaults for mapping the input: nearest neighbor interpolation and padding
     *        and error value 0 for segmentations, the DataMappingSettings defaults otherwise.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT DataMappingSettings GetDefaultSettings(const BaseData* input);

    /**
     * \brief The interpolators a user can choose, in the order the views list them.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT const std::vector<ImageMappingInterpolator::Type>& GetSelectableInterpolators();

    /**
     * \brief The interpolator of a name: "nearest", "linear", "bspline3", "wsinc_hamming" or "wsinc_welch".
     * \throw mitk::Exception for any other name.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT ImageMappingInterpolator::Type InterpolatorFromName(const std::string& name);

    /**
     * \brief The name of a selectable interpolator, as InterpolatorFromName() takes it.
     * \throw mitk::Exception for ImageMappingInterpolator::UserDefined.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::string InterpolatorToName(ImageMappingInterpolator::Type interpolator);

    /**
     * \brief Default name of mapped data: "mapped_<input>_by_<registration>", or
     *        "resampled_<input>" for a mapping without registration.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::string GenerateMappedDataName(const std::string& inputName,
                                                                         const std::optional<std::string>& registrationName);

    /**
     * \brief Default name of a computed registration, "Reg #<n>", that no node of the
     *        data storage has yet.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::string GenerateRegistrationName(const DataStorage& dataStorage);

    /**
     * \brief Default name of a manual registration: "ManualRegistration", or
     *        "<base> manual refined" if it builds on a base registration.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::string GenerateManualRegistrationName(const std::optional<std::string>& baseRegistrationName);
  }
}

#endif
