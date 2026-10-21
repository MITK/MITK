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

  /** Whether the path is the one of the referenced SOP Instance UIDs of a Source Image Sequence item. */
  bool IsReferencedSOPInstanceUIDPath(const mitk::PropertyKeyPath& path)
  {
    return 5 == path.GetSize() && "DICOM" == path.GetNode(0).name && "0008" == path.GetNode(1).name
      && "2112" == path.GetNode(2).name && "0008" == path.GetNode(3).name && "1155" == path.GetNode(4).name;
  }

  mitk::RelationReference ReadReference(const mitk::PropertyRelationRuleBase& rule, const mitk::IPropertyProvider* source,
    const std::string& relationUID)
  {
    mitk::RelationReference reference;

    // The legacy layer of the registration relation rules is the one property holding the data.UID.
    const bool isLegacy = relationUID.starts_with(mitk::RegistrationLegacyRelationUIDPrefix);
    const auto destinationUIDName = mitk::PropertyRelationRuleBase::GetRIIDestinationUIDPropertyKeyPath().GetLastNode().name;

    for (const auto& path : rule.GetRelationPropertyPaths(source, relationUID, mitk::PropertyRelationRuleBase::RelationType::Complete))
    {
      const auto name = mitk::PropertyKeyPathToPropertyName(path);
      const auto& leaf = path.GetLastNode().name;

      if (isLegacy || leaf == destinationUIDName)
        reference.dataUID = GetStringValue(source, name);
      else if (leaf == mitk::RelationPropSourceSeriesInstanceUID)
        reference.seriesInstanceUID = GetStringValue(source, name);
      else if (IsReferencedSOPInstanceUIDPath(path))
        AddUIDs(source->GetConstProperty(name), reference.sopInstanceUIDs);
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

  result.reference = ReadReference(rule, propertySource, relationUIDs.front());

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
