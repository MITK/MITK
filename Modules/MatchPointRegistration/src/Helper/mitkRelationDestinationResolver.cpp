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
#include <optional>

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

    // The legacy layer of the registration relation rules is one property, holding the data.UID of the destination
    // or, for the mapping registration rule, its registration UID.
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

  /** The layer on which the source relates to the destination by the rule, if it does. */
  std::optional<mitk::RelationLayer> GetRelationLayer(const mitk::PropertyRelationRuleBase& rule,
    const mitk::IPropertyProvider* source, const mitk::IPropertyProvider* destination)
  {
    using RelationType = mitk::PropertyRelationRuleBase::RelationType;

    const auto types = rule.GetRelationTypes(source, destination);

    if (Contains(types, RelationType::Complete))
      return mitk::RelationLayer::Complete;

    if (Contains(types, RelationType::ID))
      return mitk::RelationLayer::ID;

    if (Contains(types, RelationType::Data))
    {
      const auto uids = rule.GetRelationUIDs(source, destination);
      const bool isLegacy = std::any_of(uids.begin(), uids.end(),
        [](const std::string& uid) { return uid.starts_with(mitk::RegistrationLegacyRelationUIDPrefix); });
      return isLegacy ? mitk::RelationLayer::Legacy : mitk::RelationLayer::Data;
    }

    return std::nullopt;
  }
}

bool mitk::RelationDestination::Refers(const DataNode* other) const
{
  if (Status::Resolved == status)
    return node.GetPointer() == other;

  return Status::Ambiguous == status &&
    std::any_of(candidates.begin(), candidates.end(), [other](const DataNode::Pointer& candidate) { return candidate.GetPointer() == other; });
}

mitk::RelationDestination mitk::ResolveRelationDestination(const PropertyRelationRuleBase& rule,
  const IPropertyProvider* source, const DataStorage& storage)
{
  if (nullptr == source)
    mitkThrow() << "Cannot resolve the destination of a relation. The source is nullptr.";

  const auto* propertySource = GetPropertySource(source);
  RelationDestination result;

  const auto relationUIDs = rule.GetExistingRelations(propertySource);
  if (relationUIDs.empty())
    return result;

  result.reference = ReadReference(rule, propertySource, relationUIDs.front());

  std::vector<std::pair<DataNode::Pointer, RelationLayer>> matches;

  // Data mapped with a registration is never one of its inputs, although a refined or point-set-mapped
  // clone keeps its input's DICOM identity and, from scenes of older versions, its data.UID.
  const auto mappingRegistrationRule = MappingRegistrationRelationRule::New();
  const bool sourceIsRegistration = mappingRegistrationRule->IsDestinationCandidate(propertySource);

  const auto nodes = storage.GetAll();
  for (const auto& node : *nodes)
  {
    const BaseData* data = node->GetData();
    if (nullptr == data || static_cast<const IPropertyProvider*>(data) == propertySource || !rule.IsDestinationCandidate(data))
      continue;

    const auto layer = GetRelationLayer(rule, propertySource, data);
    if (!layer.has_value())
      continue;

    if (sourceIsRegistration && mappingRegistrationRule->HasRelation(data, propertySource))
      continue;

    matches.emplace_back(node, *layer);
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

std::vector<mitk::RelationSource> mitk::FindRelationSources(const PropertyRelationRuleBase& rule,
  const DataNode* destination, const DataStorage& storage)
{
  if (nullptr == destination)
    mitkThrow() << "Cannot find the sources of relations. The destination is nullptr.";

  std::vector<RelationSource> result;
  const BaseData* destinationData = destination->GetData();

  if (nullptr == destinationData || !rule.IsDestinationCandidate(destinationData))
    return result;

  const auto nodes = storage.GetAll();
  for (const auto& node : *nodes)
  {
    const BaseData* data = node->GetData();
    if (nullptr == data || node.GetPointer() == destination || !rule.IsSourceCandidate(data))
      continue;

    const auto layer = GetRelationLayer(rule, data, destinationData);
    if (!layer.has_value())
      continue;

    const auto resolved = ResolveRelationDestination(rule, data, storage);
    if (resolved.Refers(destination))
      result.push_back({ node, *layer, RelationDestination::Status::Ambiguous == resolved.status });
  }

  return result;
}
