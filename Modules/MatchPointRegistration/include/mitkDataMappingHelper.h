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
#include <mitkExceptionMacro.h>
#include <mitkImageMappingHelper.h>
#include <mitkMappingDirection.h>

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
    /** \brief Only refine the geometry of the input instead of resampling it (images and segmentations). */
    bool m_RefineGeometry = false;

    /**
     * \brief When resampling: fill result pixels outside the input, with m_PaddingValue for images and
     *        unlabeled (0) for segmentations. MatchPoint has no out-of-input check, so with false
     *        resampling always throws a map::core::ServiceException (an itk::ExceptionObject), also if
     *        the input covers the result. Geometry refinement and point sets ignore it.
     */
    bool m_AllowUndefinedPixels = true;

    /** \brief Value of result pixels outside the input when resampling an image. */
    double m_PaddingValue = 0.0;

    /**
     * \brief When resampling: fill result pixels the registration cannot map with m_ErrorValue;
     *        otherwise resampling fails there. Geometry refinement and point sets ignore it.
     */
    bool m_AllowUnregisteredPixels = true;

    /** \brief Value of result pixels the registration cannot map when resampling; a label value for segmentations. */
    double m_ErrorValue = 0.0;

    /**
     * \brief Interpolation when resampling images. Segmentations are always resampled nearest
     *        neighbor, and point sets are not resampled.
     */
    ImageMappingInterpolator::Type m_Interpolator = ImageMappingInterpolator::Linear;
  };

  /** \brief What DataMappingHelper::Map() reads and uses when it maps an input. */
  struct MITKMATCHPOINTREGISTRATION_EXPORT DataMappingUse
  {
    /** \brief The kernel of the registration the mapping reads. */
    MappingDirection m_Direction = MappingDirection::Inverse;
    /**
     * \brief Whether the input is resampled onto the reference geometry, which gives the grid of the
     *        result. Only then do DataMappingSettings::m_AllowUndefinedPixels and
     *        m_AllowUnregisteredPixels apply.
     */
    bool m_ReferenceGeometry = false;
    /** \brief Whether DataMappingSettings::m_Interpolator applies. */
    bool m_Interpolator = false;
    /** \brief Whether DataMappingSettings::m_PaddingValue applies. */
    bool m_PaddingValue = false;
    /** \brief Whether DataMappingSettings::m_ErrorValue applies. */
    bool m_ErrorValue = false;
  };

  /** \brief Thrown for data that DataMappingHelper::Map() cannot map: no image, segmentation or point set. */
  class MITKMATCHPOINTREGISTRATION_EXPORT UnmappableDataException : public Exception
  {
  public:
    mitkExceptionClassMacro(UnmappableDataException, Exception);
  };

  /** \brief Thrown for mappable data whose geometry cannot be refined: point sets. */
  class MITKMATCHPOINTREGISTRATION_EXPORT UnrefinableDataException : public Exception
  {
  public:
    mitkExceptionClassMacro(UnrefinableDataException, Exception);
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
     * geometry, or, with DataMappingSettings::m_RefineGeometry, are copied with their geometry
     * composed with the direct kernel. Point sets are mapped through the direct kernel;
     * MatchPoint does not report points of a point set that the registration cannot map. All time
     * steps of the input are mapped.
     *
     * \param[in] input The data to map.
     * \param[in] registration The registration to map with.
     * \param[in] referenceGeometry Geometry of the result grid; nullptr for the input's own.
     *            Ignored for point sets and for geometry refinement.
     * \param[in] settings How to map.
     * \return The mapped data.
     * \throw UnmappableDataException, UnrefinableDataException as GetDataMappingUse() does.
     * \throw mitk::Exception if a pointer is nullptr or the mapping fails.
     * \throw itk::ExceptionObject if MatchPoint refuses the mapping, e.g. for
     *        DataMappingSettings::m_AllowUndefinedPixels false when resampling.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT BaseData::Pointer Map(const BaseData* input,
                                                            const ::map::core::RegistrationBase* registration,
                                                            const BaseGeometry* referenceGeometry,
                                                            const DataMappingSettings& settings);

    /**
     * \brief What Map() reads and uses when it maps the input, as resampling or as geometry
     *        refinement.
     *
     * Resampling an image reads the inverse kernel and uses the reference geometry, the
     * interpolator, the padding and the error value. Resampling a segmentation reads the inverse
     * kernel and uses the reference geometry and the error value, as label value. Refining the
     * geometry of an image or a segmentation and mapping a point set read the direct kernel and
     * use none of them.
     *
     * \param[in] input The data to map.
     * \param[in] refineGeometry Whether to refine the geometry instead of resampling.
     * \throw UnmappableDataException if the input is no image, segmentation or point set.
     * \throw UnrefinableDataException if refineGeometry is true for a point set.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT DataMappingUse GetDataMappingUse(const BaseData& input, bool refineGeometry);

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
