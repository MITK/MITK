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

  bool GetFlag(const mitk::Label* label, const std::string& key)
  {
    const auto* property = GetTyped<mitk::BoolProperty>(label, key);
    return nullptr != property && property->GetValue();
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
  entry.ProposalOutOfBounds = GetFlag(label, ProposalOutOfBoundsKey);
  entry.PointStale = GetFlag(label, PointStaleKey);
  entry.MaskStale = GetFlag(label, MaskStaleKey);
  entry.Unlocked = GetFlag(label, UnlockedKey);

  if (const auto* opacity = GetTyped<FloatProperty>(label, OpacityBeforeStaleKey); nullptr != opacity)
    entry.OpacityBeforeStale = opacity->GetValue();

  const auto baselinePoint = GetPoint(label, BasisBaselinePointKey);
  const auto followupPoint = GetPoint(label, BasisFollowupPointKey);
  const auto* voxels = GetTyped<UIntProperty>(label, BasisVoxelsKey);
  const auto* hash = GetTyped<StringProperty>(label, BasisHashKey);

  if (baselinePoint.has_value() && nullptr != voxels && nullptr != hash)
  {
    entry.Basis = MaskBasis{ *baselinePoint, followupPoint, { voxels->GetValue(), hash->GetValue() } };
  }
  else if (baselinePoint.has_value() || followupPoint.has_value() || nullptr != voxels || nullptr != hash)
  {
    mitkThrowException(Exception) << "The label's mask basis is incomplete.";
  }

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
    if (entry.Basis->Snapshot.Voxels > std::numeric_limits<unsigned int>::max())
      mitkThrowException(Exception) << "A mask of " << entry.Basis->Snapshot.Voxels << " voxels exceeds the record's range.";

    label->SetProperty(BasisBaselinePointKey, Point3dProperty::New(entry.Basis->BaselinePoint));
    SetPoint(label, BasisFollowupPointKey, entry.Basis->FollowupPoint);
    label->SetProperty(BasisVoxelsKey, UIntProperty::New(static_cast<unsigned int>(entry.Basis->Snapshot.Voxels)));
    label->SetProperty(BasisHashKey, StringProperty::New(entry.Basis->Snapshot.Hash));
  }
  else
  {
    for (const auto* key : { &BasisBaselinePointKey, &BasisFollowupPointKey, &BasisVoxelsKey, &BasisHashKey })
      label->RemoveProperty(*key);
  }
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

  return MaskProvenance{ location->GetValue(), version->GetValue(), GetFlag(label, TTAKey) };
}
