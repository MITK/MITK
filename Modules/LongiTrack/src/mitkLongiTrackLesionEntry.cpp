/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackLesionEntry.h>

#include <mitkLongiTrackExceptions.h>

#include <mitkProperties.h>
#include <mitkStringProperty.h>

#include <algorithm>
#include <limits>

namespace
{
  // NRRD keeps custom label properties, DICOM SEG does not; the prefix keeps
  // them apart from MITK's own label properties.
  const std::string Prefix = "org.mitk.longitrack.";
  const std::string StateKey = Prefix + "state";
  const std::string PointKey = Prefix + "point";
  const std::string ProposalKey = Prefix + "proposal";
  const std::string ProposalOutOfBoundsKey = Prefix + "proposalOutOfBounds";
  const std::string PointStaleKey = Prefix + "pointStale";
  const std::string MaskStaleKey = Prefix + "maskStale";
  const std::string UnlockedKey = Prefix + "unlocked";
  const std::string OpacityBeforeStaleKey = Prefix + "opacityBeforeStale";
  const std::string BasisBaselinePointKey = Prefix + "maskBasis.baselinePoint";
  const std::string BasisFollowupPointKey = Prefix + "maskBasis.followupPoint";
  const std::string BasisVoxelsKey = Prefix + "maskBasis.voxels";
  const std::string BasisHashKey = Prefix + "maskBasis.hash";
  const std::string AcceptedVoxelsKey = Prefix + "acceptedMask.voxels";
  const std::string AcceptedHashKey = Prefix + "acceptedMask.hash";
  const std::string ModelLocationKey = Prefix + "provenance.modelLocation";
  const std::string ModelVersionKey = Prefix + "provenance.modelVersion";
  const std::string TTAKey = Prefix + "provenance.testTimeAugmentation";

  const std::string BackendDefault = "backend default";

  template <class TProperty>
  const TProperty* GetTyped(const mitk::Label* label, const std::string& key)
  {
    const auto property = label->GetConstProperty(key);
    if (property.IsNull())
      return nullptr;

    const auto* typed = dynamic_cast<const TProperty*>(property.GetPointer());
    if (nullptr == typed)
      mitkThrowException(mitk::LongiTrack::Exception) << "Label property " << key << " has an unexpected type.";

    return typed;
  }

  std::optional<mitk::Point3D> GetPoint(const mitk::Label* label, const std::string& key)
  {
    const auto* property = GetTyped<mitk::Point3dProperty>(label, key);
    return nullptr != property ? std::optional<mitk::Point3D>(property->GetValue()) : std::nullopt;
  }

  bool GetRequiredFlag(const mitk::Label* label, const std::string& key)
  {
    const auto* property = GetTyped<mitk::BoolProperty>(label, key);
    if (nullptr == property)
      mitkThrowException(mitk::LongiTrack::Exception) << "The label's record lacks " << key << ".";

    return property->GetValue();
  }

  std::optional<mitk::LongiTrack::MaskSnapshot> GetSnapshot(const mitk::Label* label, const std::string& voxelsKey,
    const std::string& hashKey)
  {
    const auto* voxels = GetTyped<mitk::UIntProperty>(label, voxelsKey);
    const auto* hash = GetTyped<mitk::StringProperty>(label, hashKey);

    if (nullptr == voxels && nullptr == hash)
      return std::nullopt;

    if (nullptr == voxels || nullptr == hash)
      mitkThrowException(mitk::LongiTrack::Exception) << "The label's record has an incomplete mask snapshot.";

    return mitk::LongiTrack::MaskSnapshot{ voxels->GetValue(), hash->GetValue() };
  }

  void SetSnapshot(mitk::Label* label, const std::string& voxelsKey, const std::string& hashKey,
    const std::optional<mitk::LongiTrack::MaskSnapshot>& snapshot)
  {
    if (!snapshot.has_value())
    {
      label->RemoveProperty(voxelsKey);
      label->RemoveProperty(hashKey);
      return;
    }

    if (snapshot->Voxels > std::numeric_limits<unsigned int>::max())
      mitkThrowException(mitk::LongiTrack::Exception) << "A mask of " << snapshot->Voxels << " voxels exceeds the record's range.";

    label->SetProperty(voxelsKey, mitk::UIntProperty::New(static_cast<unsigned int>(snapshot->Voxels)));
    label->SetProperty(hashKey, mitk::StringProperty::New(snapshot->Hash));
  }

  void SetPoint(mitk::Label* label, const std::string& key, const std::optional<mitk::Point3D>& point)
  {
    if (point.has_value())
      label->SetProperty(key, mitk::Point3dProperty::New(*point));
    else
      label->RemoveProperty(key);
  }
}

bool mitk::LongiTrack::LesionEntry::IsConfirmed() const
{
  return (PointState::Prompted == State && !Unlocked) || PointState::Accepted == State;
}

bool mitk::LongiTrack::LesionEntry::EndsChain() const
{
  return PointState::Absent == State || PointState::NotAssessable == State;
}

bool mitk::LongiTrack::LesionEntry::IsClippedProposal() const
{
  return PointState::Proposed == State && ProposalOutOfBounds && Point.has_value() && Point == Proposal;
}

bool mitk::LongiTrack::HasLesionEntry(const Label* label)
{
  return nullptr != label && label->GetConstProperty(StateKey).IsNotNull();
}

mitk::LongiTrack::LesionEntry mitk::LongiTrack::ReadLesionEntry(const Label* label)
{
  if (!HasLesionEntry(label))
    mitkThrowException(Exception) << "The label has no LongiTrack record.";

  LesionEntry entry;
  entry.State = PointStateFromString(label->GetConstProperty(StateKey)->GetValueAsString());
  entry.Point = GetPoint(label, PointKey);
  entry.Proposal = GetPoint(label, ProposalKey);
  entry.ProposalOutOfBounds = GetRequiredFlag(label, ProposalOutOfBoundsKey);
  entry.PointStale = GetRequiredFlag(label, PointStaleKey);
  entry.MaskStale = GetRequiredFlag(label, MaskStaleKey);
  entry.Unlocked = GetRequiredFlag(label, UnlockedKey);

  if (const auto* opacity = GetTyped<FloatProperty>(label, OpacityBeforeStaleKey); nullptr != opacity)
    entry.OpacityBeforeStale = opacity->GetValue();

  const auto baselinePoint = GetPoint(label, BasisBaselinePointKey);
  const auto followupPoint = GetPoint(label, BasisFollowupPointKey);
  const auto snapshot = GetSnapshot(label, BasisVoxelsKey, BasisHashKey);

  if (baselinePoint.has_value() && snapshot.has_value())
  {
    entry.Basis = MaskBasis{ *baselinePoint, followupPoint, *snapshot };
  }
  else if (baselinePoint.has_value() || followupPoint.has_value() || snapshot.has_value())
  {
    mitkThrowException(Exception) << "The label's mask basis is incomplete.";
  }

  entry.AcceptedMask = GetSnapshot(label, AcceptedVoxelsKey, AcceptedHashKey);

  return entry;
}

void mitk::LongiTrack::WriteLesionEntry(const LesionEntry& entry, Label* label)
{
  label->SetProperty(StateKey, StringProperty::New(ToString(entry.State)));
  SetPoint(label, PointKey, entry.Point);
  SetPoint(label, ProposalKey, entry.Proposal);
  label->SetProperty(ProposalOutOfBoundsKey, BoolProperty::New(entry.ProposalOutOfBounds));
  label->SetProperty(PointStaleKey, BoolProperty::New(entry.PointStale));
  label->SetProperty(MaskStaleKey, BoolProperty::New(entry.MaskStale));
  label->SetProperty(UnlockedKey, BoolProperty::New(entry.Unlocked));

  if (entry.OpacityBeforeStale.has_value())
    label->SetProperty(OpacityBeforeStaleKey, FloatProperty::New(*entry.OpacityBeforeStale));
  else
    label->RemoveProperty(OpacityBeforeStaleKey);

  if (entry.Basis.has_value())
  {
    SetSnapshot(label, BasisVoxelsKey, BasisHashKey, entry.Basis->Snapshot);
    label->SetProperty(BasisBaselinePointKey, Point3dProperty::New(entry.Basis->BaselinePoint));
    SetPoint(label, BasisFollowupPointKey, entry.Basis->FollowupPoint);
  }
  else
  {
    SetSnapshot(label, BasisVoxelsKey, BasisHashKey, std::nullopt);
    label->RemoveProperty(BasisBaselinePointKey);
    label->RemoveProperty(BasisFollowupPointKey);
  }

  SetSnapshot(label, AcceptedVoxelsKey, AcceptedHashKey, entry.AcceptedMask);
}

mitk::LongiTrack::MaskProvenance mitk::LongiTrack::MakeMaskProvenance(const std::string& modelLocation, bool testTimeAugmentation)
{
  MaskProvenance provenance{ modelLocation, BackendDefault, testTimeAugmentation };

  if (modelLocation.empty())
  {
    provenance.ModelLocation = BackendDefault;
    return provenance;
  }

  const auto at = modelLocation.rfind('@');
  if (std::string::npos == at || at + 1 == modelLocation.size())
    return provenance;

  const auto version = modelLocation.substr(at + 1);
  const bool isVersion = std::all_of(version.begin(), version.end(), [](char c) { return '.' == c || ('0' <= c && c <= '9'); });

  if (isVersion)
  {
    provenance.ModelLocation = modelLocation.substr(0, at);
    provenance.ModelVersion = version;
  }

  return provenance;
}

void mitk::LongiTrack::WriteMaskProvenance(const MaskProvenance& provenance, Label* label)
{
  label->SetProperty(ModelLocationKey, StringProperty::New(provenance.ModelLocation));
  label->SetProperty(ModelVersionKey, StringProperty::New(provenance.ModelVersion));
  label->SetProperty(TTAKey, BoolProperty::New(provenance.TestTimeAugmentation));
}

std::optional<mitk::LongiTrack::MaskProvenance> mitk::LongiTrack::ReadMaskProvenance(const Label* label)
{
  const auto* location = GetTyped<StringProperty>(label, ModelLocationKey);
  const auto* version = GetTyped<StringProperty>(label, ModelVersionKey);

  if (nullptr == location || nullptr == version)
    return std::nullopt;

  return MaskProvenance{ location->GetValue(), version->GetValue(), GetRequiredFlag(label, TTAKey) };
}
