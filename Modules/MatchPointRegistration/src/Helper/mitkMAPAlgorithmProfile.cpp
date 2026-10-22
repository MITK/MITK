/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMAPAlgorithmProfile.h>

#include <mitkExceptionMacro.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMaskedAlgorithmHelper.h>

#include <mapAlgorithmProfileHelper.h>
#include <mapIterativeAlgorithmInterface.h>
#include <mapMultiResRegistrationAlgorithmInterface.h>
#include <mapStoppableAlgorithmInterface.h>

#include <algorithm>
#include <cctype>

namespace
{
  std::string ToLower(std::string text)
  {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
  }

  bool ContainsValue(const std::vector<std::string>& values, const std::string& value)
  {
    const auto wanted = ToLower(value);
    return values.end() != std::find_if(values.begin(), values.end(),
      [&wanted](const std::string& candidate) { return ToLower(candidate) == wanted; });
  }

  bool ContainsText(const std::string& text, const std::string& part)
  {
    return std::string::npos != ToLower(text).find(ToLower(part));
  }

  /**
   * Profiles state that an algorithm takes any modality as "any", or as "any/<restriction>" like
   * "any/monomodal" for algorithms that need moving and target of the same modality.
   */
  bool AllowsAnyModality(const std::vector<std::string>& modalities)
  {
    return modalities.end() != std::find_if(modalities.begin(), modalities.end(), [](const std::string& modality) {
      const auto lower = ToLower(modality);
      return lower == "any" || lower.starts_with("any/");
    });
  }

  /** MITK's point set algorithms state "Points", other deployments "PointSet". */
  bool StatesDataType(const std::vector<std::string>& dataTypes, mitk::MAPAlgorithmFilter::DataType dataType)
  {
    using DataType = mitk::MAPAlgorithmFilter::DataType;

    return DataType::Image == dataType
      ? ContainsValue(dataTypes, "image")
      : ContainsValue(dataTypes, "points") || ContainsValue(dataTypes, "pointset");
  }

  std::vector<std::vector<unsigned int>> ToVectors(const ::map::algorithm::facet::MultiResRegistrationAlgorithmInterface::ScheduleType& schedule)
  {
    std::vector<std::vector<unsigned int>> result;

    for (unsigned int row = 0; row < schedule.rows(); ++row)
    {
      std::vector<unsigned int> level;

      for (unsigned int column = 0; column < schedule.cols(); ++column)
        level.push_back(schedule(row, column));

      result.push_back(level);
    }

    return result;
  }
}

std::string mitk::MAPAlgorithmProfile::GetId(const ::map::algorithm::UID& uid)
{
  return uid.getNamespace() + "::" + uid.getName() + "::" + uid.getVersion();
}

mitk::MAPAlgorithmUIDText mitk::MAPAlgorithmUIDText::Parse(const std::string& text)
{
  if (text.empty())
    mitkThrow() << "Cannot parse an algorithm UID from an empty text.";

  const std::string separator = "::";
  std::vector<std::string> parts;
  std::string::size_type start = 0;

  // The build tag is the rest of the text, whatever it holds.
  while (parts.size() < 3)
  {
    const auto end = text.find(separator, start);

    if (std::string::npos == end)
      break;

    parts.push_back(text.substr(start, end - start));
    start = end + separator.size();
  }

  parts.push_back(text.substr(start));

  MAPAlgorithmUIDText result;
  result.m_Id = text;

  switch (parts.size())
  {
    case 1:
      result.m_Name = parts[0];
      break;
    case 2:
      result.m_Namespace = parts[0];
      result.m_Name = parts[1];
      break;
    case 3:
      result.m_Namespace = parts[0];
      result.m_Name = parts[1];
      result.m_Version = parts[2];
      break;
    default:
      result.m_Namespace = parts[0];
      result.m_Name = parts[1];
      result.m_Version = parts[2];
      result.m_BuildTag = parts[3];
      result.m_Id = MAPAlgorithmProfile::GetId(*::map::algorithm::UID::New(parts[0], parts[1], parts[2], parts[3]));
      break;
  }

  return result;
}

mitk::MAPAlgorithmProfile mitk::MAPAlgorithmProfile::Parse(const ::map::algorithm::UID& uid, const std::string& profileString)
{
  namespace profile = ::map::algorithm::profile;

  MAPAlgorithmProfile result;
  result.m_Id = GetId(uid);
  result.m_Namespace = uid.getNamespace();
  result.m_Name = uid.getName();
  result.m_Version = uid.getVersion();
  result.m_BuildTag = uid.getBuildTag();

  const auto root = profile::parseProfileString(profileString);
  if (root.IsNull())
    return result;

  result.m_Description = profile::getDescription(root);
  result.m_Contact = profile::getContact(root);

  std::string terms;
  if (profile::getTerms(root, terms))
    result.m_Terms = terms;

  result.m_Citation = profile::getCitation(root);
  result.m_DataType = profile::getDataType(root);
  result.m_ComputationStyle = profile::getComputationStyle(root);

  if (profile::isDeterministic(root))
    result.m_Deterministic = true;

  result.m_ResolutionStyle = profile::getResolutionStyle(root);

  unsigned int dimensions = 0;
  if (profile::getMovingDimensions(root, dimensions))
    result.m_MovingDimensions = dimensions;
  if (profile::getTargetDimensions(root, dimensions))
    result.m_TargetDimensions = dimensions;

  result.m_MovingModality = profile::getMovingModality(root);
  result.m_TargetModality = profile::getTargetModality(root);
  result.m_Subject = profile::getSubject(root);
  result.m_Object = profile::getObject(root);
  result.m_TransformModel = profile::getTransformModel(root);
  result.m_TransformDomain = profile::getTransformDomain(root);
  result.m_Metric = profile::getMetric(root);
  result.m_Optimization = profile::getOptimization(root);
  result.m_Keywords = profile::getKeywords(root);

  return result;
}

bool mitk::MAPAlgorithmFilter::Matches(const MAPAlgorithmProfile& profile) const
{
  if (m_DataType.has_value() && !StatesDataType(profile.m_DataType, *m_DataType))
    return false;

  if (m_TransformModel.has_value() && !ContainsValue(profile.m_TransformModel, *m_TransformModel))
    return false;

  if (m_Dimension.has_value() && (profile.m_MovingDimensions != m_Dimension || profile.m_TargetDimensions != m_Dimension))
    return false;

  if (m_Modality.has_value()
    && !ContainsValue(profile.m_MovingModality, *m_Modality) && !ContainsValue(profile.m_TargetModality, *m_Modality)
    && !AllowsAnyModality(profile.m_MovingModality) && !AllowsAnyModality(profile.m_TargetModality))
  {
    return false;
  }

  if (m_Keyword.has_value() && !ContainsValue(profile.m_Keywords, *m_Keyword))
    return false;

  if (m_Search.has_value())
  {
    const auto& search = *m_Search;
    const bool inKeywords = profile.m_Keywords.end() != std::find_if(profile.m_Keywords.begin(), profile.m_Keywords.end(),
      [&search](const std::string& keyword) { return ContainsText(keyword, search); });

    if (!ContainsText(profile.m_Name, search) && !ContainsText(profile.m_Description, search) && !inKeywords)
      return false;
  }

  return true;
}

mitk::MAPAlgorithmCapabilities mitk::MAPAlgorithmCapabilities::Get(const ::map::algorithm::RegistrationAlgorithmBase& algorithm)
{
  MAPAlgorithmCapabilities result;
  result.m_ImageInput = MAPAlgorithmHelper::HasImageAlgorithmInterface(&algorithm);
  result.m_PointSetInput = MAPAlgorithmHelper::HasPointSetAlgorithmInterface(&algorithm);
  result.m_Masks = MaskedAlgorithmHelper::HasMaskedRegistrationAlgorithmInterface(&algorithm);

  if (const auto* stoppable = dynamic_cast<const ::map::algorithm::facet::StoppableAlgorithmInterface*>(&algorithm))
    result.m_Stoppable = stoppable->isStoppable();

  if (const auto* iterative = dynamic_cast<const ::map::algorithm::facet::IterativeAlgorithmInterface*>(&algorithm))
  {
    Iterative info;
    if (iterative->hasMaxIterationCount())
      info.m_MaxIterations = iterative->getMaxIterations();

    result.m_Iterative = info;
  }

  if (const auto* multiRes = dynamic_cast<const ::map::algorithm::facet::MultiResRegistrationAlgorithmInterface*>(&algorithm))
  {
    MultiResolution info;
    info.m_Levels = multiRes->getResolutionLevels();
    info.m_MovingSchedule = ToVectors(multiRes->getMovingSchedule());
    info.m_TargetSchedule = ToVectors(multiRes->getTargetSchedule());
    result.m_MultiResolution = info;
  }

  return result;
}
