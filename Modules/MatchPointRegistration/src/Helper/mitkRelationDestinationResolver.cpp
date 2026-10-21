/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkRelationDestinationResolver.h>

#include <mitkDataStorage.h>
#include <mitkExceptionMacro.h>
#include <mitkPropertyKeyPath.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkTemporoSpatialStringProperty.h>

#include <algorithm>
#include <array>
#include <regex>

namespace
{
  /** Relation properties live on the data; a node only forwards property reads to it. */
  const mitk::IPropertyProvider* GetPropertySource(const mitk::IPropertyProvider* provider)
  {
    const auto* node = dynamic_cast<const mitk::DataNode*>(provider);
    if (nullptr != node && nullptr != node->GetData())
      return node->GetData();

    return provider;
  }

  std::string GetStringValue(const mitk::IPropertyProvider* provider, const std::string& key)
  {
    const auto prop = provider->GetConstProperty(key);
    return prop.IsNotNull() ? prop->GetValueAsString() : std::string();
  }

  std::string GetRelationScopedValue(const mitk::IPropertyProvider* provider, const std::string& instanceID, const std::string& name)
  {
    return GetStringValue(provider, mitk::PropertyKeyPathToPropertyName(
      mitk::PropertyRelationRuleBase::GetRootKeyPath().AddElement(instanceID).AddElement(name)));
  }

  void AddUIDs(const mitk::BaseProperty* prop, std::vector<std::string>& uids)
  {
    auto add = [&uids](const std::string& uid)
    {
      if (!uid.empty() && uids.end() == std::find(uids.begin(), uids.end(), uid))
        uids.push_back(uid);
    };

    if (const auto* perSliceProp = dynamic_cast<const mitk::TemporoSpatialStringProperty*>(prop))
    {
      for (const auto timeStep : perSliceProp->GetAvailableTimeSteps())
      {
        for (const auto slice : perSliceProp->GetAvailableSlices(timeStep))
          add(perSliceProp->GetValue(timeStep, slice));
      }
    }
    else if (nullptr != prop)
    {
      add(prop->GetValueAsString());
    }
  }

  std::string FindInstanceID(const mitk::IPropertyProvider* source, const std::string& relationUID)
  {
    const std::regex regEx(mitk::PropertyKeyPathToPropertyRegEx(mitk::PropertyRelationRuleBase::GetRIIRelationUIDPropertyKeyPath()));

    for (const auto& key : source->GetPropertyKeys())
    {
      std::smatch match;
      if (std::regex_match(key, match, regEx) && match.size() > 1 && GetStringValue(source, key) == relationUID)
        return match[1];
    }

    return {};
  }

  mitk::RelationReference ReadReference(const mitk::IPropertyProvider* source, const std::string& relationUID)
  {
    mitk::RelationReference reference;

    const std::string legacyPrefix = mitk::RegistrationLegacyRelationUIDPrefix;
    if (relationUID.starts_with(legacyPrefix))
    {
      reference.dataUID = GetStringValue(source, relationUID.substr(legacyPrefix.size()));
      return reference;
    }

    // SourceImageRelationRule names a relation found only on the DICOM data layer by the
    // property that holds the referenced SOP Instance UIDs.
    if (relationUID.starts_with("DICOM."))
    {
      AddUIDs(source->GetConstProperty(relationUID), reference.sopInstanceUIDs);
      return reference;
    }

    const auto instanceID = FindInstanceID(source, relationUID);
    if (instanceID.empty())
      return reference;

    reference.dataUID = GetStringValue(source, mitk::PropertyKeyPathToPropertyName(
      mitk::PropertyRelationRuleBase::GetRIIDestinationUIDPropertyKeyPath(instanceID)));
    reference.seriesInstanceUID = GetRelationScopedValue(source, instanceID, mitk::RelationPropSourceSeriesInstanceUID);

    const auto itemIndex = GetRelationScopedValue(source, instanceID, "SourceImageSequenceItem");
    if (!itemIndex.empty())
    {
      try
      {
        mitk::PropertyKeyPath sopInstanceUIDsPath;
        sopInstanceUIDsPath.AddElement("DICOM").AddElement("0008").AddSelection("2112", std::stoull(itemIndex))
          .AddElement("0008").AddElement("1155");
        AddUIDs(source->GetConstProperty(mitk::PropertyKeyPathToPropertyName(sopInstanceUIDsPath)), reference.sopInstanceUIDs);
      }
      catch (const std::exception& e)
      {
        MITK_WARN << "Malformed Source Image Sequence item index \"" << itemIndex << "\" of relation " << relationUID << ": " << e.what();
      }
    }

    return reference;
  }

  bool Contains(const mitk::PropertyRelationRuleBase::RelationVectorType& types, mitk::PropertyRelationRuleBase::RelationType type)
  {
    return types.end() != std::find(types.begin(), types.end(), type);
  }
}

mitk::RelationDestination mitk::ResolveRelationDestination(const PropertyRelationRuleBase& rule,
  const IPropertyProvider* source, const DataStorage& storage)
{
  if (nullptr == source)
    mitkThrow() << "Cannot resolve the destination of a relation. The source is nullptr.";

  using RelationType = PropertyRelationRuleBase::RelationType;

  const auto* propertySource = GetPropertySource(source);
  RelationDestination result;

  const auto relationUIDs = rule.GetExistingRelations(propertySource);
  if (relationUIDs.empty())
    return result;

  result.reference = ReadReference(propertySource, relationUIDs.front());

  std::vector<std::pair<DataNode::Pointer, RelationLayer>> matches;
  const std::string legacyPrefix = RegistrationLegacyRelationUIDPrefix;

  const auto nodes = storage.GetAll();
  for (const auto& node : *nodes)
  {
    const BaseData* data = node->GetData();
    if (nullptr == data || static_cast<const IPropertyProvider*>(data) == propertySource || !rule.IsDestinationCandidate(data))
      continue;

    const auto types = rule.GetRelationTypes(propertySource, data);
    if (Contains(types, RelationType::Complete))
    {
      matches.emplace_back(node, RelationLayer::Complete);
    }
    else if (Contains(types, RelationType::ID))
    {
      matches.emplace_back(node, RelationLayer::ID);
    }
    else if (Contains(types, RelationType::Data))
    {
      const auto uids = rule.GetRelationUIDs(propertySource, data);
      const bool isLegacy = std::any_of(uids.begin(), uids.end(),
        [&legacyPrefix](const std::string& uid) { return uid.starts_with(legacyPrefix); });
      matches.emplace_back(node, isLegacy ? RelationLayer::Legacy : RelationLayer::Data);
    }
  }

  const std::array<std::vector<RelationLayer>, 3> ranks = { {
    { RelationLayer::Complete, RelationLayer::ID },
    { RelationLayer::Data },
    { RelationLayer::Legacy } } };

  for (const auto& rank : ranks)
  {
    std::vector<std::pair<DataNode::Pointer, RelationLayer>> hits;
    std::copy_if(matches.begin(), matches.end(), std::back_inserter(hits), [&rank](const auto& match)
      { return rank.end() != std::find(rank.begin(), rank.end(), match.second); });

    if (1 == hits.size())
    {
      result.status = RelationDestination::Status::Resolved;
      result.node = hits.front().first;
      result.layer = hits.front().second;
      return result;
    }

    if (hits.size() > 1)
    {
      result.status = RelationDestination::Status::Ambiguous;
      for (const auto& hit : hits)
        result.candidates.push_back(hit.first);
      return result;
    }
  }

  result.status = RelationDestination::Status::Unresolved;
  return result;
}
