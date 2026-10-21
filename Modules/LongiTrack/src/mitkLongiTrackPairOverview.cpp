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
        return followup->PointStale ? "The proposal is stale: Re-propagate, or Shift+click the lesion on the follow-up and Accept."
                                    : "Shift+click the lesion on the follow-up to move the point there, or drag it. Then Accept.";

      case PointState::NoProposal:
        return followup->Point.has_value()
          ? "Accept the point you set, or Shift+click again to move it."
          : "No proposal: Shift+click the lesion on the follow-up, then Accept. Or mark it Absent or Not assessable.";

      case PointState::Absent:
      case PointState::NotAssessable:
      {
        const std::string ended = PointState::Absent == followup->State ? "Absent" : "Not assessable";
        if (aCase.GetStart(lesion) == pair && !HasCurrentMask(baseline))
          return ended + ": the chain ends here. Segment computes the lesion's mask on the baseline from the baseline alone.";
        return ended + ": the chain ends here. Un-skip to revise.";
      }

      case PointState::Accepted:
        if (followup->PointStale)
          return "An earlier point changed: Re-propagate, or Unlock and check the point.";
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

    if (IsDecided(row.Followup))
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
      return !row.Inactive && (Is(row.Followup, PointState::Proposed) || Is(row.Followup, PointState::NoProposal));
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

  switch (action)
  {
    case LesionAction::Accept:
      if (baselineUnlocked)
        timepoints.push_back(baselineTimepoint);
      if (Is(followup, PointState::Proposed) || (Is(followup, PointState::NoProposal) && followup->Point.has_value()))
        timepoints.push_back(followupTimepoint);
      break;

    case LesionAction::Absent:
    case LesionAction::NotAssessable:
      if (baselineConfirmed && (Is(followup, PointState::Proposed) || Is(followup, PointState::NoProposal)))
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

  return !row.Inactive && (Is(row.Followup, PointState::Proposed) || Is(row.Followup, PointState::NoProposal));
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
