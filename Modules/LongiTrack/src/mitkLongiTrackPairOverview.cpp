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

  /** The phase of an active lesion's next step. */
  mitk::LongiTrack::Phase PhaseOf(mitk::LongiTrack::NextStep step)
  {
    using mitk::LongiTrack::NextStep;
    using mitk::LongiTrack::Phase;

    switch (step)
    {
      case NextStep::Propagate:
        return Phase::Propagate;
      case NextStep::Segment:
        return Phase::Segment;
      case NextStep::ReviewMask:
        return Phase::Review;
      case NextStep::None:
        return Phase::Done;
      default:
        // Every other step of an active lesion is about its points.
        return Phase::Verify;
    }
  }

  /** The owned masks that are current and not accepted, in walk order. */
  std::vector<std::size_t> MasksToReview(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionUID& lesion, std::size_t pair)
  {
    std::vector<std::size_t> timepoints;

    for (const auto timepoint : mitk::LongiTrack::GetOwnedMasks(aCase, lesion, pair))
    {
      if (HasCurrentMask(aCase.GetEntry(lesion, timepoint)) && !aCase.IsMaskAccepted(lesion, timepoint))
        timepoints.push_back(timepoint);
    }

    return timepoints;
  }

  std::string ReviewHint(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint)
  {
    if (aCase.IsMaskChangedSinceAcceptance(lesion, timepoint))
      return "The mask changed after it was accepted: review it again.";

    return "Accept the mask, correct it, or segment again.";
  }

  /** The hint of a decided follow-up: Re-verify, Segment, Review mask or nothing left, worded by the decision. */
  std::string DecidedHint(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionRow& row, std::size_t pair)
  {
    const auto& lesion = row.Lesion;
    const auto& baseline = row.Baseline;
    const auto& followup = *row.Followup;

    switch (followup.State)
    {
      case PointState::Absent:
      case PointState::NotAssessable:
      {
        const std::string ended = PointState::Absent == followup.State ? "Absent" : "Not assessable";
        if (followup.PointStale)
          return ended + " was decided before the start moved: choose " + ended + " again to keep it, Shift+click the lesion "
            "if you find it, or ask for a new proposal.";
        if (aCase.GetStart(lesion) == pair && !HasCurrentMask(baseline))
          return ended + ": the chain ends here. Segment computes the lesion's mask on the baseline from the baseline alone.";
        if (const auto review = MasksToReview(aCase, lesion, pair); !review.empty())
          return ReviewHint(aCase, lesion, review.front());
        return ended + ": the chain ends here. Un-skip to revise.";
      }

      case PointState::Accepted:
        if (followup.PointStale)
          return "The point was accepted before the start moved: Accept to keep it, Shift+click to move it, or ask for a new proposal.";
        if ((followup.Basis.has_value() && followup.MaskStale) || (aCase.GetStart(lesion) == pair && baseline->Basis.has_value() && baseline->MaskStale))
          return "The mask is outdated because a point changed: Segment to update it.";
        if (!followup.Basis.has_value())
          return "Segment the accepted lesions to compute their masks.";
        if (const auto review = MasksToReview(aCase, lesion, pair); !review.empty())
          return ReviewHint(aCase, lesion, review.front());
        return "The masks are accepted. Correct hands a mask to the Segmentation tools; accept it again afterwards.";

      default:
        return {};
    }
  }

  /** The hint of the row's next step. */
  std::string StepHint(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionRow& row, std::size_t pair)
  {
    using mitk::LongiTrack::NextStep;

    switch (mitk::LongiTrack::GetNextStep(row))
    {
      case NextStep::StartsLater:
        return "The lesion starts on the follow-up; it is tracked in the next pair.";

      case NextStep::Ended:
        return "The lesion's chain ended on an earlier timepoint.";

      case NextStep::AcceptStart:
        return "Shift+click or drag the point to its place on the baseline, then Accept to confirm it again.";

      case NextStep::Pending:
        if (!row.Baseline.has_value())
          return "Pending: the lesion was not propagated to the baseline; propagate it in the previous pair first.";
        return "Pending: verify the lesion in the previous pair first.";

      case NextStep::Propagate:
        if (!row.Followup.has_value())
          return "Propagate to get a proposal on the follow-up.";
        // A stale proposal is a propagation input again; Re-propagate is for decided entries only.
        if (PointState::Proposed == row.Followup->State)
          return "The proposal is outdated because an earlier point changed: Propagate to update it, or Shift+click the lesion on the follow-up and Accept.";
        return "An earlier point changed since the backend found no proposal: Propagate to try again, or Shift+click the lesion on the follow-up.";

      case NextStep::CheckOutsideFieldOfView:
        return "The proposal lies outside the follow-up's field of view: the lesion is probably not on this scan. Mark it Not assessable, or Shift+click it if you find it.";

      case NextStep::VerifyPoint:
        return "Shift+click the lesion on the follow-up to move the point there, or drag it. Then Accept.";

      case NextStep::AcceptPoint:
        return "Accept the point you set, or Shift+click again to move it.";

      case NextStep::SetPoint:
        return "No proposal: Shift+click the lesion on the follow-up, then Accept. Or mark it Absent or Not assessable.";

      default:
        return DecidedHint(aCase, row, pair);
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

    row.NeedsSegmentation = std::any_of(requests.begin(), requests.end(),
      [&](const SegmentationRequest& request) { return request.Lesion == lesion; });
    row.FollowupUnderReview = aCase.IsUnderReview(lesion, pair + 1);
    row.StartsOnFollowup = !row.Baseline.has_value() && aCase.GetStart(lesion) == pair + 1;

    row.Inactive = !row.Baseline.has_value() || !row.Baseline->IsConfirmed();

    // An unlocked start is being edited in this pair, so it is not pending.
    if (Is(row.Baseline, PointState::Prompted) && row.Baseline->Unlocked)
      row.Inactive = false;

    if (!row.Inactive)
      row.MasksToReview = MasksToReview(aCase, lesion, pair);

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
    const auto owned = GetOwnedMasks(aCase, row.Lesion, pair);
    const bool ownedMaskStale = std::any_of(owned.begin(), owned.end(),
      [&](std::size_t timepoint) { return aCase.GetEntry(row.Lesion, timepoint)->MaskStale; });

    if ((row.Followup.has_value() && row.Followup->PointStale) || ownedMaskStale)
      ++progress.Stale;

    if (NextStep::Pending == GetNextStep(row))
    {
      ++progress.Pending;
      continue;
    }

    if (row.Inactive)
      continue;

    if (IsDecided(row.Followup) && !HasVerificationWork(row))
      ++progress.Verified;

    if (Is(row.Followup, PointState::Accepted) && HasCurrentMask(row.Followup))
      ++progress.Segmented;

    if (!owned.empty() && std::all_of(owned.begin(), owned.end(), [&](std::size_t timepoint) { return aCase.IsMaskAccepted(row.Lesion, timepoint); }))
      ++progress.Reviewed;
  }

  return progress;
}

mitk::LongiTrack::Phase mitk::LongiTrack::GetPhase(const Case& aCase, std::size_t pair)
{
  // Phase lists the steps in work order, so the pair is in the earliest one
  // of its active lesions.
  std::optional<Phase> phase;

  for (const auto& row : GetLesionRows(aCase, pair))
  {
    if (row.Inactive)
      continue;

    const auto rowPhase = PhaseOf(GetNextStep(row));
    if (!phase.has_value() || rowPhase < *phase)
      phase = rowPhase;
  }

  return phase.value_or(Phase::Prompt);
}

std::vector<std::size_t> mitk::LongiTrack::GetOwnedMasks(const Case& aCase, const LesionUID& lesion, std::size_t pair)
{
  std::vector<std::size_t> timepoints;

  const auto baseline = aCase.GetEntry(lesion, pair);
  if (baseline.has_value() && baseline->Basis.has_value() && aCase.GetStart(lesion) == pair)
    timepoints.push_back(pair);

  // A start mask belongs to the pair whose baseline the start is.
  const auto followup = aCase.GetEntry(lesion, pair + 1);
  if (followup.has_value() && followup->Basis.has_value() && aCase.GetStart(lesion) != pair + 1)
    timepoints.push_back(pair + 1);

  return timepoints;
}

std::optional<std::size_t> mitk::LongiTrack::GetOwningPair(const Case& aCase, const LesionUID& lesion, std::size_t timepoint)
{
  const auto entry = aCase.GetEntry(lesion, timepoint);
  if (!entry.has_value() || !entry->Basis.has_value())
    return std::nullopt;

  // The first timepoint holds only start masks, so its pair is always the first one.
  return aCase.GetStart(lesion) == timepoint ? timepoint : timepoint - 1;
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

    case LesionAction::AcceptMask:
      if (baselineConfirmed)
        timepoints = MasksToReview(aCase, lesion, pair);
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

    // A stale mask is recomputed, not corrected: only a current one can be accepted.
    case LesionAction::Correct:
      if (HasCurrentMask(baseline))
        timepoints.push_back(baselineTimepoint);
      if (HasCurrentMask(followup))
        timepoints.push_back(followupTimepoint);
      break;

    default:
      break;
  }

  return timepoints;
}

bool mitk::LongiTrack::HasVerificationWork(const LesionRow& row)
{
  return !row.Inactive && Phase::Verify == PhaseOf(GetNextStep(row));
}

std::string mitk::LongiTrack::GetHint(const Case& aCase, const LesionUID& lesion, std::size_t pair)
{
  return GetHint(aCase, GetLesionRows(aCase, pair), lesion, pair);
}

std::string mitk::LongiTrack::GetHint(const Case& aCase, const std::vector<LesionRow>& rows, const LesionUID& lesion,
  std::size_t pair)
{
  const auto row = std::find_if(rows.begin(), rows.end(), [&](const LesionRow& candidate) { return candidate.Lesion == lesion; });

  // It waits in an earlier pair, ended before, or starts later.
  if (rows.end() == row)
    return "The lesion has no point in this pair.";

  const auto hint = StepHint(aCase, *row, pair);

  if (!HasVerificationWork(*row))
  {
    if (!HasReviewWork(*row))
      return hint;

    // Counted per mask: a lesion that starts on the baseline has two to review.
    std::size_t total = 0;
    std::size_t open = 0;
    for (const auto& candidate : rows)
    {
      if (candidate.Inactive)
        continue;

      for (const auto timepoint : GetOwnedMasks(aCase, candidate.Lesion, pair))
        total += HasCurrentMask(aCase.GetEntry(candidate.Lesion, timepoint)) ? 1 : 0;

      open += candidate.MasksToReview.size();
    }

    return "Review mask " + std::to_string(total - open + 1) + " of " + std::to_string(total) + ": " + hint;
  }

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

  // Without a baseline entry, a lesion that started earlier lost it to an outside change.
  if (!baseline.has_value())
    return row.StartsOnFollowup ? NextStep::StartsLater : NextStep::Pending;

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
      // Decided, but the decision may rest on an older start, and the masks may be missing or unreviewed.
      if (row.FollowupUnderReview)
        return NextStep::Reverify;
      if (row.NeedsSegmentation)
        return NextStep::Segment;
      return row.MasksToReview.empty() ? NextStep::None : NextStep::ReviewMask;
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
    case NextStep::ReviewMask:
      return "Review mask";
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

bool mitk::LongiTrack::HasReviewWork(const LesionRow& row)
{
  return !row.Inactive && NextStep::ReviewMask == GetNextStep(row);
}

bool mitk::LongiTrack::ShowsVolumes(const LesionRow& row)
{
  const auto step = GetNextStep(row);
  return !row.Inactive && (NextStep::None == step || NextStep::ReviewMask == step);
}

bool mitk::LongiTrack::HasOpenWork(const LesionRow& row)
{
  return !row.Inactive && NextStep::None != GetNextStep(row);
}

std::size_t mitk::LongiTrack::GetOpenWorkCount(const Case& aCase, std::size_t pair)
{
  const auto rows = GetLesionRows(aCase, pair);
  return static_cast<std::size_t>(std::count_if(rows.begin(), rows.end(), [](const LesionRow& row) { return HasOpenWork(row); }));
}
