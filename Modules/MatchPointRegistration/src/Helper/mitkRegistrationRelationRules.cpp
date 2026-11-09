/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkRegistrationRelationRules.h>

#include <mitkDataNode.h>
#include <mitkExceptionMacro.h>
#include <mitkLabelSetImage.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkPointSet.h>
#include <mitkPropertyKeyPath.h>
#include <mitkPropertyNameHelper.h>

#include <array>

namespace
{
  using DataRelationUIDVectorType = std::vector<std::pair<mitk::PropertyRelationRuleBase::RelationUIDType,
    mitk::PropertyRelationRuleBase::RuleIDType>>;

  const mitk::BaseData* GetData(const mitk::IPropertyProvider* provider)
  {
    const auto* node = dynamic_cast<const mitk::DataNode*>(provider);
    return nullptr != node ? node->GetData() : dynamic_cast<const mitk::BaseData*>(provider);
  }

  bool IsRegistration(const mitk::IPropertyProvider* provider)
  {
    return nullptr != dynamic_cast<const mitk::MAPRegistrationWrapper*>(GetData(provider));
  }

  bool IsMappableData(const mitk::IPropertyProvider* provider)
  {
    const auto* data = GetData(provider);
    return nullptr != dynamic_cast<const mitk::Image*>(data)
      || nullptr != dynamic_cast<const mitk::MultiLabelSegmentation*>(data)
      || nullptr != dynamic_cast<const mitk::PointSet*>(data);
  }

  std::string MakeRelationScopedKey(const std::string& instanceID, const std::string& name)
  {
    return mitk::PropertyKeyPathToPropertyName(
      mitk::PropertyRelationRuleBase::GetRootKeyPath().AddElement(instanceID).AddElement(name));
  }

  struct DICOMExtra
  {
    const char* name;
    unsigned int group;
    unsigned int element;
  };

  const std::array<DICOMExtra, 3> DICOM_EXTRAS = { {
    { mitk::RelationPropSourceSeriesInstanceUID, 0x0020, 0x000e },
    { mitk::RelationPropSourceFrameOfReferenceUID, 0x0020, 0x0052 },
    { mitk::RelationPropSourceStudyInstanceUID, 0x0020, 0x000d } } };

  /**
   * The legacy layer: legacyKey on the source holds destinationLegacyUID. A null destination
   * asks for any relation of the source.
   */
  DataRelationUIDVectorType DetectLegacyRelation(const mitk::PropertyRelationRuleBase& rule,
                                                 const mitk::IPropertyProvider* source,
                                                 const std::string& legacyKey,
                                                 const mitk::IPropertyProvider* destination,
                                                 const std::string& destinationLegacyUID)
  {
    DataRelationUIDVectorType result;

    if (!rule.IsSourceCandidate(source))
      return result;

    const auto legacyProp = source->GetConstProperty(legacyKey);
    if (legacyProp.IsNull())
      return result;

    // Next to an ID-layer relation of the rule, the legacy property describes that relation.
    if (!rule.GetExistingRelations(source, mitk::PropertyRelationRuleBase::RelationType::ID).empty())
      return result;

    if (nullptr == destination
      || (!destinationLegacyUID.empty() && destinationLegacyUID == legacyProp->GetValueAsString()))
    {
      result.emplace_back(mitk::RegistrationLegacyRelationUIDPrefix + legacyKey, rule.GetRuleID());
    }

    return result;
  }

  std::string GetDataUID(const mitk::IPropertyProvider* provider)
  {
    if (nullptr == provider)
      return {};

    const auto uidProp = provider->GetConstProperty(mitk::Prop_UID);
    return uidProp.IsNotNull() ? uidProp->GetValueAsString() : std::string();
  }

  std::string GetRegistrationUID(const mitk::IPropertyProvider* provider)
  {
    const auto* registration = dynamic_cast<const mitk::MAPRegistrationWrapper*>(GetData(provider));
    return nullptr != registration ? registration->GetUID() : std::string();
  }
}

mitk::RegistrationDataRelationRuleBase::RegistrationDataRelationRuleBase(const RuleIDType& purposeTag,
                                                                         const std::string& displayName,
                                                                         const std::string& sourceRole,
                                                                         const std::string& destinationRole,
                                                                         const std::string& legacyPropertyKey)
  : SourceImageRelationRule(purposeTag, displayName, sourceRole, destinationRole),
    m_LegacyPropertyKey(legacyPropertyKey)
{
}

mitk::RegistrationDataRelationRuleBase::RegistrationDataRelationRuleBase(const RegistrationDataRelationRuleBase& other)
  : SourceImageRelationRule(other),
    m_LegacyPropertyKey(other.m_LegacyPropertyKey)
{
}

mitk::RegistrationDataRelationRuleBase::RelationUIDType mitk::RegistrationDataRelationRuleBase::Connect(
  IPropertyOwner* source, const IPropertyProvider* destination) const
{
  // The base Connect checks no candidacy.
  if (!this->IsSourceCandidate(source))
    mitkThrow() << "Cannot connect by rule \"" << this->GetDisplayName() << "\": the source is no " << this->GetSourceRoleName() << " candidate.";
  if (!this->IsDestinationCandidate(destination))
    mitkThrow() << "Cannot connect by rule \"" << this->GetDisplayName() << "\": the destination is no " << this->GetDestinationRoleName() << " candidate.";

  return PropertyRelationRuleBase::Connect(source, destination);
}

bool mitk::RegistrationDataRelationRuleBase::IsDestinationCandidate(const IPropertyProvider* owner) const
{
  return IsMappableData(owner);
}

mitk::RegistrationDataRelationRuleBase::DataRelationUIDVectorType
mitk::RegistrationDataRelationRuleBase::GetRelationUIDs_DataLayer(const IPropertyProvider* source,
  const IPropertyProvider* destination, const InstanceIDVectorType& instances_IDLayer) const
{
  auto result = Superclass::GetRelationUIDs_DataLayer(source, destination, instances_IDLayer);

  // Next to a DICOM-layer relation of the rule to any destination, the legacy property describes
  // that relation, so it must not appear as another one for a destination the DICOM layer misses.
  if (result.empty() && nullptr != source && source->GetConstProperty(m_LegacyPropertyKey).IsNotNull()
      && (nullptr == destination || Superclass::GetRelationUIDs_DataLayer(source, nullptr, instances_IDLayer).empty()))
  {
    result = DetectLegacyRelation(*this, source, m_LegacyPropertyKey, destination, GetDataUID(destination));
  }

  return result;
}

void mitk::RegistrationDataRelationRuleBase::Connect_datalayer(IPropertyOwner* source,
                                                               const IPropertyProvider* destination,
                                                               const InstanceIDType& instanceID) const
{
  Superclass::Connect_datalayer(source, destination, instanceID);

  for (const auto& extra : DICOM_EXTRAS)
  {
    const auto prop = destination->GetConstProperty(GeneratePropertyNameForDICOMTag(extra.group, extra.element));
    if (prop.IsNotNull())
    {
      source->SetProperty(MakeRelationScopedKey(instanceID, extra.name), prop->Clone());
    }
  }
}

void mitk::RegistrationDataRelationRuleBase::Disconnect_datalayer(IPropertyOwner* source,
                                                                  const RelationUIDType& relationUID) const
{
  // The instance ID is found through the relation properties the base removes, so the extras go first.
  const auto instanceID = this->GetInstanceIDByRelationUID(source, relationUID);
  if (!instanceID.empty())
  {
    for (const auto& extra : DICOM_EXTRAS)
    {
      source->RemoveProperty(MakeRelationScopedKey(instanceID, extra.name));
    }
  }

  Superclass::Disconnect_datalayer(source, relationUID);

  // A source has one relation per rule, which a legacy property next to it describes as well;
  // left in place, it would bring the relation back once the ID layer is gone.
  source->RemoveProperty(m_LegacyPropertyKey);
}

std::vector<mitk::PropertyKeyPath> mitk::RegistrationDataRelationRuleBase::GetRelationPropertyPaths_DataLayer(
  const IPropertyProvider* source, const RelationUIDType& relationUID) const
{
  if (relationUID.starts_with(RegistrationLegacyRelationUIDPrefix))
    return { PropertyNameToPropertyKeyPath(m_LegacyPropertyKey) };

  return Superclass::GetRelationPropertyPaths_DataLayer(source, relationUID);
}

mitk::RegistrationMovingDataRelationRule::RegistrationMovingDataRelationRule()
  : RegistrationDataRelationRuleBase("Registration moving data",
                                     "registration moving data",
                                     "registration",
                                     "moving data",
                                     Prop_RegAlgMovingData)
{
}

mitk::RegistrationMovingDataRelationRule::RegistrationMovingDataRelationRule(const RegistrationMovingDataRelationRule& other)
  : RegistrationDataRelationRuleBase(other)
{
}

bool mitk::RegistrationMovingDataRelationRule::IsSourceCandidate(const IPropertyProvider* owner) const
{
  return IsRegistration(owner);
}

mitk::RegistrationTargetDataRelationRule::RegistrationTargetDataRelationRule()
  : RegistrationDataRelationRuleBase("Registration target data",
                                     "registration target data",
                                     "registration",
                                     "target data",
                                     Prop_RegAlgTargetData)
{
}

mitk::RegistrationTargetDataRelationRule::RegistrationTargetDataRelationRule(const RegistrationTargetDataRelationRule& other)
  : RegistrationDataRelationRuleBase(other)
{
}

bool mitk::RegistrationTargetDataRelationRule::IsSourceCandidate(const IPropertyProvider* owner) const
{
  return IsRegistration(owner);
}

mitk::MappingInputRelationRule::MappingInputRelationRule()
  : RegistrationDataRelationRuleBase("Mapping input",
                                     "mapping input",
                                     "mapped data",
                                     "mapping input",
                                     Prop_MappingInputData)
{
}

mitk::MappingInputRelationRule::MappingInputRelationRule(const MappingInputRelationRule& other)
  : RegistrationDataRelationRuleBase(other)
{
}

bool mitk::MappingInputRelationRule::IsSourceCandidate(const IPropertyProvider* owner) const
{
  return IsMappableData(owner);
}

mitk::MappingRegistrationRelationRule::MappingRegistrationRelationRule(const MappingRegistrationRelationRule& other)
  : PropertyRelationRuleBase(other)
{
}

mitk::MappingRegistrationRelationRule::RuleIDType mitk::MappingRegistrationRelationRule::GetRuleID() const
{
  return "MappingRegistrationRelation";
}

bool mitk::MappingRegistrationRelationRule::IsAbstract() const
{
  return false;
}

std::string mitk::MappingRegistrationRelationRule::GetDisplayName() const
{
  return "mapping registration";
}

std::string mitk::MappingRegistrationRelationRule::GetSourceRoleName() const
{
  return "mapped data";
}

std::string mitk::MappingRegistrationRelationRule::GetDestinationRoleName() const
{
  return "registration";
}

bool mitk::MappingRegistrationRelationRule::IsSourceCandidate(const IPropertyProvider* owner) const
{
  return IsMappableData(owner);
}

bool mitk::MappingRegistrationRelationRule::IsDestinationCandidate(const IPropertyProvider* owner) const
{
  return IsRegistration(owner);
}

mitk::MappingRegistrationRelationRule::RelationUIDType mitk::MappingRegistrationRelationRule::Connect(
  IPropertyOwner* source, const IPropertyProvider* destination) const
{
  if (!this->IsSourceCandidate(source))
    mitkThrow() << "Cannot connect by rule \"" << this->GetDisplayName() << "\": the source is no " << this->GetSourceRoleName() << " candidate.";
  if (!this->IsDestinationCandidate(destination))
    mitkThrow() << "Cannot connect by rule \"" << this->GetDisplayName() << "\": the destination is no " << this->GetDestinationRoleName() << " candidate.";

  return PropertyRelationRuleBase::Connect(source, destination);
}

mitk::MappingRegistrationRelationRule::DataRelationUIDVectorType
mitk::MappingRegistrationRelationRule::GetRelationUIDs_DataLayer(const IPropertyProvider* source,
  const IPropertyProvider* destination, const InstanceIDVectorType& /*instances_IDLayer*/) const
{
  return DetectLegacyRelation(*this, source, Prop_RegUID, destination, GetRegistrationUID(destination));
}

void mitk::MappingRegistrationRelationRule::Connect_datalayer(IPropertyOwner* /*source*/,
                                                              const IPropertyProvider* /*destination*/,
                                                              const InstanceIDType& /*instanceID*/) const
{
  // The legacy property is deprecated and not written by Connect.
}

void mitk::MappingRegistrationRelationRule::Disconnect_datalayer(IPropertyOwner* source,
                                                                 const RelationUIDType& /*relationUID*/) const
{
  // See RegistrationDataRelationRuleBase::Disconnect_datalayer.
  source->RemoveProperty(Prop_RegUID);
}

std::vector<mitk::PropertyKeyPath> mitk::MappingRegistrationRelationRule::GetRelationPropertyPaths_DataLayer(
  const IPropertyProvider* /*source*/, const RelationUIDType& relationUID) const
{
  if (relationUID.starts_with(RegistrationLegacyRelationUIDPrefix))
    return { PropertyNameToPropertyKeyPath(Prop_RegUID) };

  return {};
}
