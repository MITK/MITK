/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkDataMappingHelper.h"

#include <mitkExceptionMacro.h>
#include <mitkLabelSetImage.h>
#include <mitkMultiLabelSegmentationMappingHelper.h>
#include <mitkPointSetMappingHelper.h>
#include <mitkRegistrationHelper.h>

#include <algorithm>
#include <utility>

namespace
{
  const std::vector<std::pair<mitk::ImageMappingInterpolator::Type, std::string>>& GetInterpolatorNames()
  {
    static const std::vector<std::pair<mitk::ImageMappingInterpolator::Type, std::string>> names = {
      { mitk::ImageMappingInterpolator::NearestNeighbor, "nearest" },
      { mitk::ImageMappingInterpolator::Linear, "linear" },
      { mitk::ImageMappingInterpolator::BSpline_3, "bspline3" },
      { mitk::ImageMappingInterpolator::WSinc_Hamming, "wsinc_hamming" },
      { mitk::ImageMappingInterpolator::WSinc_Welch, "wsinc_welch" }
    };

    return names;
  }
}

mitk::BaseData::Pointer mitk::DataMappingHelper::Map(const BaseData* input,
                                                     const ::map::core::RegistrationBase* registration,
                                                     const BaseGeometry* referenceGeometry,
                                                     const DataMappingSettings& settings)
{
  if (nullptr == input)
    mitkThrow() << "Cannot map data. Input is null.";

  if (nullptr == registration)
    mitkThrow() << "Cannot map data. Registration is null.";

  // Refuses exactly the inputs GetDataMappingUse() refuses, with its exceptions.
  GetDataMappingUse(*input, settings.m_RefineGeometry);

  const auto* inputImage = dynamic_cast<const Image*>(input);
  const auto* inputSegmentation = dynamic_cast<const MultiLabelSegmentation*>(input);

  if (settings.m_RefineGeometry)
  {
    if (nullptr != inputImage)
      return ImageMappingHelper::refineGeometry(inputImage, registration, true).GetPointer();

    return MultiLabelSegmentationMappingHelper::refineGeometry(inputSegmentation, registration).GetPointer();
  }

  if (nullptr != inputImage)
  {
    return ImageMappingHelper::map(inputImage,
                                   registration,
                                   !settings.m_AllowUndefinedPixels,
                                   settings.m_PaddingValue,
                                   referenceGeometry,
                                   !settings.m_AllowUnregisteredPixels,
                                   settings.m_ErrorValue,
                                   settings.m_Interpolator).GetPointer();
  }

  if (nullptr != inputSegmentation)
  {
    return MultiLabelSegmentationMappingHelper::map(inputSegmentation,
                                                    registration,
                                                    !settings.m_AllowUndefinedPixels,
                                                    referenceGeometry,
                                                    !settings.m_AllowUnregisteredPixels,
                                                    settings.m_ErrorValue).GetPointer();
  }

  PointSet::PointDataType errorValue;
  errorValue.id = -1;
  errorValue.pointSpec = PTUNDEFINED;
  errorValue.selected = false;

  return PointSetMappingHelper::map(static_cast<const PointSet*>(input), registration, TIMESTEP_INVALID, false, errorValue).GetPointer();
}

mitk::DataMappingUse mitk::DataMappingHelper::GetDataMappingUse(const BaseData& input, bool refineGeometry)
{
  const bool isImage = nullptr != dynamic_cast<const Image*>(&input);
  const bool isSegmentation = nullptr != dynamic_cast<const MultiLabelSegmentation*>(&input);
  const bool isPointSet = nullptr != dynamic_cast<const PointSet*>(&input);

  if (!isImage && !isSegmentation && !isPointSet)
  {
    mitkThrowException(UnmappableDataException) << "Cannot map " << input.GetNameOfClass()
                                                << " data. Only images, segmentations and point sets are supported.";
  }

  if (refineGeometry && isPointSet)
  {
    mitkThrowException(UnrefinableDataException) << "Cannot refine the geometry of " << input.GetNameOfClass()
                                                 << " data. Only images and segmentations are supported.";
  }

  DataMappingUse use;

  if (refineGeometry || isPointSet)
  {
    use.m_Direction = MappingDirection::Direct;
    return use;
  }

  use.m_Direction = MappingDirection::Inverse;
  use.m_ReferenceGeometry = true;
  use.m_Interpolator = isImage;
  use.m_PaddingValue = isImage;
  use.m_ErrorValue = true;
  return use;
}

mitk::DataMappingSettings mitk::DataMappingHelper::GetDefaultSettings(const BaseData* input)
{
  DataMappingSettings settings;

  if (nullptr != dynamic_cast<const MultiLabelSegmentation*>(input))
  {
    settings.m_Interpolator = ImageMappingInterpolator::NearestNeighbor;
    settings.m_PaddingValue = 0.0;
    settings.m_ErrorValue = 0.0;
  }

  return settings;
}

const std::vector<mitk::ImageMappingInterpolator::Type>& mitk::DataMappingHelper::GetSelectableInterpolators()
{
  static const std::vector<ImageMappingInterpolator::Type> interpolators = [] {
    std::vector<ImageMappingInterpolator::Type> result;

    for (const auto& [interpolator, name] : GetInterpolatorNames())
      result.push_back(interpolator);

    return result;
  }();

  return interpolators;
}

mitk::ImageMappingInterpolator::Type mitk::DataMappingHelper::InterpolatorFromName(const std::string& name)
{
  const auto& names = GetInterpolatorNames();
  const auto pos = std::find_if(names.begin(), names.end(), [&name](const auto& entry) { return entry.second == name; });

  if (pos == names.end())
    mitkThrow() << "Unknown interpolator \"" << name << "\".";

  return pos->first;
}

std::string mitk::DataMappingHelper::InterpolatorToName(ImageMappingInterpolator::Type interpolator)
{
  const auto& names = GetInterpolatorNames();
  const auto pos = std::find_if(names.begin(), names.end(), [interpolator](const auto& entry) { return entry.first == interpolator; });

  if (pos == names.end())
    mitkThrow() << "Interpolator " << interpolator << " has no name.";

  return pos->second;
}

std::string mitk::DataMappingHelper::GenerateMappedDataName(const std::string& inputName,
                                                            const std::optional<std::string>& registrationName)
{
  if (registrationName.has_value())
    return "mapped_" + inputName + "_by_" + *registrationName;

  return "resampled_" + inputName;
}

std::string mitk::DataMappingHelper::GenerateRegistrationName(const DataStorage& dataStorage)
{
  auto index = dataStorage.GetSubset(MITKRegistrationHelper::RegNodePredicate())->Size();
  std::string name;

  do
  {
    ++index;
    name = "Reg #" + std::to_string(index);
  } while (nullptr != dataStorage.GetNamedNode(name));

  return name;
}

std::string mitk::DataMappingHelper::GenerateManualRegistrationName(const std::optional<std::string>& baseRegistrationName)
{
  if (baseRegistrationName.has_value())
    return *baseRegistrationName + " manual refined";

  return "ManualRegistration";
}
