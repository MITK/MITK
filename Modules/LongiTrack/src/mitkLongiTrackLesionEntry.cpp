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
  const std::string RequestedLocationKey = Prefix + "provenance.requestedLocation";
  const std::string ModelNameKey = Prefix + "provenance.modelName";
  const std::string ModelFolderKey = Prefix + "provenance.modelFolder";
  const std::string TTAKey = Prefix + "provenance.testTimeAugmentation";
  const std::string RecordVersionKey = Prefix + "recordVersion";

  // Raise it whenever a key is added, removed or renamed, or changes its
  // meaning, the snapshot hash included (see PositionHash); the reader then
  // chooses the required fields per version. A record of another version is
  // not guessed at.
  constexpr int RecordVersion = 1;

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

  void CheckRecordVersion(const mitk::Label* label)
  {
    const auto* version = GetTyped<mitk::IntProperty>(label, RecordVersionKey);
    if (nullptr == version)
      mitkThrowException(mitk::LongiTrack::Exception) << "The label's record lacks " << RecordVersionKey << ".";

    if (RecordVersion != version->GetValue())
      mitkThrowException(mitk::LongiTrack::Exception) << "The record has format version " << version->GetValue()
        << "; this LongiTrack reads version " << RecordVersion << ".";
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

  CheckRecordVersion(label);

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

  if (!entry.Point.has_value() &&
      (PointState::Prompted == entry.State || PointState::Proposed == entry.State || PointState::Accepted == entry.State))
    mitkThrowException(Exception) << "The label's record has no point for the state " << ToString(entry.State) << ".";

  return entry;
}

void mitk::LongiTrack::WriteLesionEntry(const LesionEntry& entry, Label* label)
{
  label->SetProperty(RecordVersionKey, IntProperty::New(RecordVersion));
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

    // The provenance describes the mask the basis stands for.
    label->RemoveProperty(RequestedLocationKey);
    label->RemoveProperty(ModelNameKey);
    label->RemoveProperty(ModelFolderKey);
    label->RemoveProperty(TTAKey);
  }

  SetSnapshot(label, AcceptedVoxelsKey, AcceptedHashKey, entry.AcceptedMask);
}

void mitk::LongiTrack::WriteMaskProvenance(const MaskProvenance& provenance, Label* label)
{
  label->SetProperty(RecordVersionKey, IntProperty::New(RecordVersion));
  label->SetProperty(RequestedLocationKey, StringProperty::New(provenance.RequestedLocation));
  label->SetProperty(ModelNameKey, StringProperty::New(provenance.ModelName));
  label->SetProperty(ModelFolderKey, StringProperty::New(provenance.ModelFolder));
  label->SetProperty(TTAKey, BoolProperty::New(provenance.TestTimeAugmentation));
}

std::optional<mitk::LongiTrack::MaskProvenance> mitk::LongiTrack::ReadMaskProvenance(const Label* label)
{
  const auto* location = GetTyped<StringProperty>(label, RequestedLocationKey);
  if (nullptr == location)
    return std::nullopt;

  CheckRecordVersion(label);

  const auto* name = GetTyped<StringProperty>(label, ModelNameKey);
  const auto* folder = GetTyped<StringProperty>(label, ModelFolderKey);
  if (nullptr == name || nullptr == folder)
    mitkThrowException(Exception) << "The label's mask provenance is incomplete.";

  return MaskProvenance{ location->GetValue(), name->GetValue(), folder->GetValue(), GetRequiredFlag(label, TTAKey) };
}
