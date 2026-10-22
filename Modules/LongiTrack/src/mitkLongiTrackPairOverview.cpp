/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackPairOverview.h>

#include <algorithm>

namespace
{
  using mitk::LongiTrack::LesionEntry;
  using mitk::LongiTrack::PointState;

  bool Is(const std::optional<LesionEntry>& entry, PointState state)
  {
    return entry.has_value() && state == entry->State;
  }

  bool HasCurrentMask(const std::optional<LesionEntry>& entry)
  {
    return entry.has_value() && entry->Basis.has_value() && !entry->MaskStale;
  }

  bool IsDecided(const std::optional<LesionEntry>& entry)
  {
    return entry.has_value() && (PointState::Accepted == entry->State || entry->EndsChain());
  }

  std::string StepHint(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionUID& lesion, std::size_t pair)
  {
    const auto baseline = aCase.GetEntry(lesion, pair);
    const auto followup = aCase.GetEntry(lesion, pair + 1);

    if (!baseline.has_value())
      return "The lesion starts on the follow-up; it is tracked in the next pair.";

    if (baseline->EndsChain())
      return "The lesion's chain ended on an earlier timepoint.";

    if (Is(baseline, PointState::Prompted) && baseline->Unlocked)
      return "Shift+click or drag the point to its place on the baseline, then Accept to confirm it again.";

    if (!baseline->IsConfirmed())
      return "Pending: verify the lesion in the previous pair first.";

    if (!followup.has_value())
      return "Propagate to get a proposal on the follow-up.";

    switch (followup->State)
    {
      case PointState::Proposed:
        // A stale proposal is a propagation input again; Re-propagate is for decided entries only.
        if (followup->PointStale)
          return "The proposal is outdated because an earlier point changed: Propagate to update it, or Shift+click the lesion on the follow-up and Accept.";
        if (followup->IsClippedProposal())
          return "The proposal lies outside the follow-up's field of view: the lesion is probably not on this scan. Mark it Not assessable, or Shift+click it if you find it.";
        return "Shift+click the lesion on the follow-up to move the point there, or drag it. Then Accept.";

      case PointState::NoProposal:
        if (followup->Point.has_value())
          return "Accept the point you set, or Shift+click again to move it.";
        if (followup->PointStale)
          return "An earlier point changed since the backend found no proposal: Propagate to try again, or Shift+click the lesion on the follow-up.";
        return "No proposal: Shift+click the lesion on the follow-up, then Accept. Or mark it Absent or Not assessable.";

      case PointState::Absent:
      case PointState::NotAssessable:
      {
        const std::string ended = PointState::Absent == followup->State ? "Absent" : "Not assessable";
        if (followup->PointStale)
          return ended + " was decided before the start moved: choose " + ended + " again to keep it, Shift+click the lesion "
            "if you find it, or ask for a new proposal.";
        if (aCase.GetStart(lesion) == pair && !HasCurrentMask(baseline))
          return ended + ": the chain ends here. Segment computes the lesion's mask on the baseline from the baseline alone.";
        return ended + ": the chain ends here. Un-skip to revise.";
      }

      case PointState::Accepted:
        if (followup->PointStale)
          return "The point was accepted before the start moved: Accept to keep it, Shift+click to move it, or ask for a new proposal.";
        if (followup->Basis.has_value() && followup->MaskStale)
          return "The mask is outdated because a point changed: Segment to update it.";
        if (!followup->Basis.has_value())
          return "Segment the accepted lesions to compute their masks.";
        if (aCase.IsEditedByHand(lesion, pair + 1))
          return "The mask was edited by hand. Re-segment would ask before overwriting it.";
        return "Review the volume. Correct hands the mask to the Segmentation tools.";

      default:
        return {};
    }
  }
}

std::vector<mitk::LongiTrack::LesionRow> mitk::LongiTrack::GetLesionRows(const Case& aCase, std::size_t pair)
{
  std::vector<LesionRow> active;
  std::vector<LesionRow> inactive;
  const auto requests = aCase.GetSegmentationRequests(pair);

  for (const auto& lesion : aCase.GetLesions())
  {
    LesionRow row;
    row.Lesion = lesion;
    row.Number = aCase.GetLesionNumber(lesion);
    row.Baseline = aCase.GetEntry(lesion, pair);
    row.Followup = aCase.GetEntry(lesion, pair + 1);

    if (!row.Baseline.has_value() && !row.Followup.has_value())
      continue;

    for (const auto& entry : { row.Baseline, row.Followup })
    {
      if (!entry.has_value())
        continue;

      row.PointStale = row.PointStale || entry->PointStale;
      row.MaskStale = row.MaskStale || (entry->MaskStale && entry->Basis.has_value());
    }

    for (const auto timepoint : { pair, pair + 1 })
      row.EditedByHand = row.EditedByHand || aCase.IsEditedByHand(lesion, timepoint);

    row.NeedsSegmentation = std::any_of(requests.begin(), requests.end(),
      [&](const SegmentationRequest& request) { return request.Lesion == lesion; });
    row.FollowupUnderReview = aCase.IsUnderReview(lesion, pair + 1);

    row.Inactive = !row.Baseline.has_value() || !row.Baseline->IsConfirmed();

    // An unlocked start is being edited in this pair, so it is not pending.
    if (Is(row.Baseline, PointState::Prompted) && row.Baseline->Unlocked)
      row.Inactive = false;

    (row.Inactive ? inactive : active).push_back(row);
  }

  active.insert(active.end(), inactive.begin(), inactive.end());
  return active;
}

mitk::LongiTrack::PairProgress mitk::LongiTrack::GetPairProgress(const Case& aCase, std::size_t pair)
{
  PairProgress progress;

  for (const auto& row : GetLesionRows(aCase, pair))
  {
    if (row.PointStale || row.MaskStale)
      ++progress.Stale;

    if (HasVerificationWork(row))
      ++progress.ToVerify;

    if (aCase.IsPending(row.Lesion, pair))
    {
      ++progress.Pending;
      continue;
    }

    if (row.Inactive)
      continue;

    if (IsDecided(row.Followup) && !row.FollowupUnderReview)
      ++progress.Verified;

    if (Is(row.Followup, PointState::Accepted) && HasCurrentMask(row.Followup))
      ++progress.Segmented;
  }

  return progress;
}

mitk::LongiTrack::Phase mitk::LongiTrack::GetPhase(const Case& aCase, std::size_t pair)
{
  if (!aCase.GetPropagationInputs(pair).empty())
    return Phase::Propagate;

  const auto rows = GetLesionRows(aCase, pair);
  const bool verifying = std::any_of(rows.begin(), rows.end(), [](const LesionRow& row)
    {
      return !row.Inactive && (Is(row.Followup, PointState::Proposed) || Is(row.Followup, PointState::NoProposal) || row.FollowupUnderReview);
    });

  if (verifying)
    return Phase::Verify;

  if (!aCase.GetSegmentationRequests(pair).empty())
    return Phase::Segment;

  const bool hasActive = std::any_of(rows.begin(), rows.end(), [](const LesionRow& row) { return !row.Inactive; });
  return hasActive ? Phase::Review : Phase::Prompt;
}

std::vector<std::size_t> mitk::LongiTrack::GetActionTimepoints(const Case& aCase, const LesionUID& lesion,
  std::size_t pair, LesionAction action)
{
  const auto baseline = aCase.GetEntry(lesion, pair);
  const auto followup = aCase.GetEntry(lesion, pair + 1);
  const auto baselineTimepoint = pair;
  const auto followupTimepoint = pair + 1;

  if (LesionAction::Delete == action)
    return { aCase.GetStart(lesion) };

  const bool baselineUnlocked = Is(baseline, PointState::Prompted) && baseline->Unlocked;
  const bool baselineConfirmed = baseline.has_value() && baseline->IsConfirmed();

  // Work on the follow-up needs the baseline point it was derived from.
  if (!baselineConfirmed && !baselineUnlocked)
    return {};

  std::vector<std::size_t> timepoints;
  const bool underReview = aCase.IsUnderReview(lesion, followupTimepoint);

  switch (action)
  {
    case LesionAction::Accept:
      if (baselineUnlocked)
        timepoints.push_back(baselineTimepoint);
      if (Is(followup, PointState::Proposed) || (Is(followup, PointState::NoProposal) && followup->Point.has_value()) ||
          (Is(followup, PointState::Accepted) && underReview))
        timepoints.push_back(followupTimepoint);
      break;

    case LesionAction::Absent:
    case LesionAction::NotAssessable:
      if (baselineConfirmed && (Is(followup, PointState::Proposed) || Is(followup, PointState::NoProposal) || underReview))
        timepoints.push_back(followupTimepoint);
      break;

    case LesionAction::Unskip:
      if (followup.has_value() && followup->EndsChain())
        timepoints.push_back(followupTimepoint);
      break;

    case LesionAction::Unlock:
      if (baselineConfirmed)
        timepoints.push_back(baselineTimepoint);
      if (Is(followup, PointState::Accepted))
        timepoints.push_back(followupTimepoint);
      break;

    case LesionAction::Repropagate:
      if (aCase.CanRepropagate(lesion, pair))
        timepoints.push_back(followupTimepoint);
      break;

    case LesionAction::Resegment:
      if (baselineConfirmed && Is(followup, PointState::Accepted))
        timepoints.push_back(followupTimepoint);
      else if (baselineConfirmed && followup.has_value() && followup->EndsChain() && aCase.GetStart(lesion) == pair &&
               baseline->Basis.has_value())
        timepoints.push_back(baselineTimepoint);
      break;

    case LesionAction::Correct:
      if (baseline.has_value() && baseline->Basis.has_value())
        timepoints.push_back(baselineTimepoint);
      if (followup.has_value() && followup->Basis.has_value())
        timepoints.push_back(followupTimepoint);
      break;

    default:
      break;
  }

  return timepoints;
}

bool mitk::LongiTrack::HasVerificationWork(const LesionRow& row)
{
  if (Is(row.Baseline, PointState::Prompted) && row.Baseline->Unlocked)
    return true;

  return !row.Inactive && (Is(row.Followup, PointState::Proposed) || Is(row.Followup, PointState::NoProposal) || row.FollowupUnderReview);
}

std::string mitk::LongiTrack::GetStatus(const LesionRow& row)
{
  std::string status;

  if (!row.Baseline.has_value())
    status = "starts on follow-up";
  else if (row.Baseline->EndsChain())
    status = "ended";
  else if (Is(row.Baseline, PointState::Prompted) && row.Baseline->Unlocked)
    status = "unlocked";
  else if (row.Inactive)
    status = "pending";
  else if (!row.Followup.has_value())
    status = "to propagate";
  else
  {
    switch (row.Followup->State)
    {
      case PointState::Proposed:
        status = "proposed";
        break;
      case PointState::NoProposal:
        status = row.Followup->Point.has_value() ? "point set" : "no proposal";
        break;
      case PointState::Accepted:
        status = HasCurrentMask(row.Followup) ? "segmented" : "accepted";
        break;
      case PointState::Absent:
        status = "absent";
        break;
      default:
        status = "not assessable";
        break;
    }
  }

  if (row.PointStale)
    status += ", P";
  if (row.MaskStale)
    status += ", M";
  if (row.EditedByHand)
    status += ", E";

  return status;
}

std::string mitk::LongiTrack::GetHint(const Case& aCase, const LesionUID& lesion, std::size_t pair)
{
  const auto hint = StepHint(aCase, lesion, pair);

  const auto rows = GetLesionRows(aCase, pair);
  const auto row = std::find_if(rows.begin(), rows.end(), [&](const LesionRow& candidate) { return candidate.Lesion == lesion; });
  if (rows.end() == row || !HasVerificationWork(*row))
    return hint;

  // Counted per lesion, so that a lesion with work on both of its points counts once.
  std::size_t total = 0;
  std::size_t open = 0;
  for (const auto& candidate : rows)
  {
    const bool work = HasVerificationWork(candidate);
    if (work || (!candidate.Inactive && IsDecided(candidate.Followup)))
      ++total;
    if (work)
      ++open;
  }

  return "Verify " + std::to_string(total - open + 1) + " of " + std::to_string(total) + ": " + hint;
}

namespace
{
  mitk::LongiTrack::EntryGlyph GlyphOf(const LesionEntry& entry)
  {
    using mitk::LongiTrack::EntryGlyph;

    switch (entry.State)
    {
      case PointState::Prompted:
        return entry.Unlocked ? EntryGlyph::Open : EntryGlyph::Accepted;
      case PointState::Accepted:
        return EntryGlyph::Accepted;
      case PointState::Proposed:
        return EntryGlyph::Open;
      case PointState::NoProposal:
        return entry.Point.has_value() ? EntryGlyph::Open : EntryGlyph::Undefined;
      case PointState::Absent:
        return EntryGlyph::Absent;
      default:
        return EntryGlyph::NotAssessable;
    }
  }
}

mitk::LongiTrack::EntryGlyph mitk::LongiTrack::GetBaselineGlyph(const LesionRow& row)
{
  return row.Baseline.has_value() ? GlyphOf(*row.Baseline) : EntryGlyph::None;
}

mitk::LongiTrack::EntryGlyph mitk::LongiTrack::GetFollowupGlyph(const LesionRow& row)
{
  if (row.Followup.has_value())
    return GlyphOf(*row.Followup);

  return row.Inactive ? EntryGlyph::None : EntryGlyph::Undefined;
}

mitk::LongiTrack::NextStep mitk::LongiTrack::GetNextStep(const LesionRow& row)
{
  const auto& baseline = row.Baseline;
  const auto& followup = row.Followup;

  if (!baseline.has_value())
    return NextStep::StartsLater;

  if (baseline->EndsChain())
    return NextStep::Ended;

  if (Is(baseline, PointState::Prompted) && baseline->Unlocked)
    return NextStep::AcceptStart;

  if (!baseline->IsConfirmed())
    return NextStep::Pending;

  if (!followup.has_value())
    return NextStep::Propagate;

  switch (followup->State)
  {
    case PointState::Proposed:
      if (followup->PointStale)
        return NextStep::Propagate;
      return followup->IsClippedProposal() ? NextStep::CheckOutsideFieldOfView : NextStep::VerifyPoint;

    case PointState::NoProposal:
      if (followup->Point.has_value())
        return NextStep::AcceptPoint;
      // The start moved since the backend found nothing; it may find the lesion now.
      return followup->PointStale ? NextStep::Propagate : NextStep::SetPoint;

    default:
      // Decided, but the decision may rest on an older start, and the masks may be missing.
      if (row.FollowupUnderReview)
        return NextStep::Reverify;
      return row.NeedsSegmentation ? NextStep::Segment : NextStep::None;
  }
}

std::string mitk::LongiTrack::ToString(NextStep step, std::size_t pair)
{
  switch (step)
  {
    case NextStep::Propagate:
      return "Propagate";
    case NextStep::VerifyPoint:
      return "Verify point";
    case NextStep::AcceptPoint:
      return "Accept point";
    case NextStep::SetPoint:
      return "Set point";
    case NextStep::CheckOutsideFieldOfView:
      return "Check: outside FOV";
    case NextStep::AcceptStart:
      return "Accept start";
    case NextStep::Segment:
      return "Segment";
    case NextStep::Reverify:
      return "Re-verify";
    case NextStep::Pending:
      return "Pending in TP" + std::to_string(pair) + " -> TP" + std::to_string(pair + 1);
    case NextStep::Ended:
      return "Ended at TP" + std::to_string(pair + 1);
    case NextStep::StartsLater:
      return "Starts on TP" + std::to_string(pair + 2);
    default:
      return {};
  }
}

bool mitk::LongiTrack::IsBackendStep(NextStep step)
{
  return NextStep::Propagate == step || NextStep::Segment == step;
}

bool mitk::LongiTrack::IsComplete(const LesionRow& row)
{
  return !row.Inactive && NextStep::None == GetNextStep(row);
}
