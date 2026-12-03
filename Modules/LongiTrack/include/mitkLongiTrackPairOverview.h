/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackPairOverview_h
#define mitkLongiTrackPairOverview_h

#include <mitkLongiTrackCase.h>

#include <optional>
#include <string>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief What a user can do with a lesion in a pair. */
  enum class LesionAction
  {
    Accept,
    AcceptMask,
    Absent,
    NotAssessable,
    Unskip,
    Unlock,
    Repropagate,
    Resegment,
    Correct,
    Delete
  };

  /** \brief Where a pair's work stands, derived from its lesions' states. */
  enum class Phase
  {
    Prompt,
    Propagate,
    Verify,
    Segment,

    /** Masks wait for the user's review. */
    Review,

    /** Every lesion of the pair is finished. */
    Done
  };

  /** \brief A lesion as the pair's lesion table shows it. */
  struct LesionRow
  {
    LesionUID Lesion;
    unsigned int Number = 0;
    std::optional<LesionEntry> Baseline;
    std::optional<LesionEntry> Followup;

    /** Segment would compute a mask of the lesion in this pair. */
    bool NeedsSegmentation = false;

    /** The follow-up's decision waits to be verified again, see Case::IsUnderReview(). */
    bool FollowupUnderReview = false;

    /** The lesion starts on the pair's follow-up, see Case::GetStart(); set only for a row without a baseline entry. */
    bool StartsOnFollowup = false;

    /** The timepoints of the pair whose current mask of the lesion waits for review, baseline first; see
     *  GetOwnedMasks(). */
    std::vector<std::size_t> MasksToReview;

    /** The pair has no work on the lesion: pending in the previous pair,
     *  ended before the follow-up, or starting on the follow-up. */
    bool Inactive = false;
  };

  /** \brief Where a lesion's point stands on one timepoint, as the lesion table shows it. */
  enum class EntryGlyph
  {
    /** No entry: the lesion has no business on this timepoint. */
    None,

    /** The lesion should have a point here and has none yet. */
    Undefined,

    /** A point waits for a decision. */
    Open,

    Accepted,
    Absent,
    NotAssessable
  };

  /** \brief The next thing to do with a lesion in a pair, in the order the work depends on: the start, the follow-up
   *  point, the masks. */
  enum class NextStep
  {
    /** Nothing left in the pair. */
    None,

    Propagate,
    VerifyPoint,
    AcceptPoint,
    SetPoint,
    CheckOutsideFieldOfView,
    AcceptStart,

    /** The follow-up's decision was made before the start moved: keep it or change it. */
    Reverify,

    Segment,

    /** A mask the pair computed waits for the user's decision: accept it, correct it, or segment again. */
    ReviewMask,

    /** Inactive: the baseline's entry waits in the previous pair: not verified yet, or not propagated again after
     *  an outside change removed it. */
    Pending,

    /** Inactive: the chain ended before the follow-up. */
    Ended,

    /** Inactive: the lesion starts on the follow-up. */
    StartsLater
  };

  /** \brief Counts for the pair's progress line. */
  struct PairProgress
  {
    /** Follow-up entries the user decided (Accepted, Absent or NotAssessable) with no verification work left: not
     *  under review, and not behind an unlocked start; see HasVerificationWork(). */
    std::size_t Verified = 0;

    /** Accepted follow-up entries with a current mask. */
    std::size_t Segmented = 0;

    /** Lesions whose masks in the pair are all accepted; see GetOwnedMasks(). */
    std::size_t Reviewed = 0;

    /** Lesions with a stale point or mask that the pair owns: the follow-up's point, and the masks of
     *  GetOwnedMasks(). The baseline's point belongs to the previous pair. */
    std::size_t Stale = 0;

    /** Lesions pending in the previous pair. */
    std::size_t Pending = 0;
  };

  /** \brief The lesions with an entry on the pair's baseline or follow-up, active ones first, each group by number. */
  MITKLONGITRACK_EXPORT std::vector<LesionRow> GetLesionRows(const Case& aCase, std::size_t pair);

  MITKLONGITRACK_EXPORT PairProgress GetPairProgress(const Case& aCase, std::size_t pair);

  /** \brief The first step with work left: Propagate, Verify, Segment, Review; Prompt for a pair without active lesions,
   *  otherwise Done. It is the earliest next step of the pair's active lesions, see GetNextStep(). */
  MITKLONGITRACK_EXPORT Phase GetPhase(const Case& aCase, std::size_t pair);

  /** \brief The timepoints of the pair whose mask of the lesion the pair computes and the user reviews in it, baseline
   *  first, as far as the masks exist.
   *
   * A lesion's start mask belongs to the pair whose baseline the start is;
   * every later mask belongs to the pair whose follow-up it is.
   */
  MITKLONGITRACK_EXPORT std::vector<std::size_t> GetOwnedMasks(const Case& aCase, const LesionUID& lesion, std::size_t pair);

  /** \brief The pair that computes the lesion's mask on the timepoint and in which the user reviews and corrects it,
   *  see GetOwnedMasks(); none without a mask.
   *
   * A pair that shows a mask it does not own hands a correction of it to
   * this pair.
   */
  MITKLONGITRACK_EXPORT std::optional<std::size_t> GetOwningPair(const Case& aCase, const LesionUID& lesion, std::size_t timepoint);

  /** \brief The timepoints of the pair the action applies to for the lesion, in order of preference.
   *
   * Empty if the action is not available. Accept prefers an unlocked Prompted
   * baseline point over the follow-up, because the follow-up depends on it.
   * Delete is available for every lesion and returns the lesion's start.
   */
  MITKLONGITRACK_EXPORT std::vector<std::size_t> GetActionTimepoints(const Case& aCase, const LesionUID& lesion,
    std::size_t pair, LesionAction action);

  /** \brief Whether a point of the row waits for the user's decision: an unlocked start, a current proposal, a
   *  NoProposal follow-up to set or accept, or a decision under review. A stale proposal waits for Propagate instead. */
  MITKLONGITRACK_EXPORT bool HasVerificationWork(const LesionRow& row);

  MITKLONGITRACK_EXPORT EntryGlyph GetBaselineGlyph(const LesionRow& row);

  /** \brief Undefined also for an active lesion's follow-up without an entry yet, which Propagate gives one. */
  MITKLONGITRACK_EXPORT EntryGlyph GetFollowupGlyph(const LesionRow& row);

  MITKLONGITRACK_EXPORT NextStep GetNextStep(const LesionRow& row);

  /** \brief The step as one short command for the lesion table, e.g. "Verify point"; an inactive row's reason names
   *  the timepoints, e.g. "Pending in TP1 -> TP2". Empty for NextStep::None. */
  MITKLONGITRACK_EXPORT std::string ToString(NextStep step, std::size_t pair);

  /** \brief Whether the step is a backend call: Propagate and Segment. */
  MITKLONGITRACK_EXPORT bool IsBackendStep(NextStep step);

  /** \brief An active row with nothing left in the pair: its follow-up is decided and every mask the pair owns is
   *  accepted. */
  MITKLONGITRACK_EXPORT bool IsComplete(const LesionRow& row);

  /** \brief Whether a mask of the row waits for review; see LesionRow::MasksToReview. */
  MITKLONGITRACK_EXPORT bool HasReviewWork(const LesionRow& row);

  /** \brief Whether the lesion table shows the row's volumes: its masks are computed, so all that may be left is
   *  reviewing them. In a row that is not complete, the values are provisional. */
  MITKLONGITRACK_EXPORT bool ShowsVolumes(const LesionRow& row);

  /** \brief An active row with a next step in the pair: neither complete nor inactive.
   *
   * Work on a timepoint counts in the pair that owns it. A stale mask of a
   * continuing lesion's baseline, for example, is open work of the previous
   * pair, where Segment updates it, not of this one.
   */
  MITKLONGITRACK_EXPORT bool HasOpenWork(const LesionRow& row);

  /** \brief The number of the pair's lesions with open work; see HasOpenWork(). */
  MITKLONGITRACK_EXPORT std::size_t GetOpenWorkCount(const Case& aCase, std::size_t pair);

  /** \brief The next step for the lesion in the pair, as one sentence for the user.
   *
   * While the lesion has verification work, the sentence starts with
   * "Verify k of N: ", counting the pair's active lesions that have
   * verification work or a decided follow-up. While a mask of it waits for
   * review, it starts with "Review mask k of N: ", counting the pair's
   * current masks it owns.
   */
  MITKLONGITRACK_EXPORT std::string GetHint(const Case& aCase, const LesionUID& lesion, std::size_t pair);

  /** \brief As above, with the pair's rows as GetLesionRows(aCase, pair) returns them for the case as it is, so that a
   *  caller with the rows at hand does not derive them again. */
  MITKLONGITRACK_EXPORT std::string GetHint(const Case& aCase, const std::vector<LesionRow>& rows, const LesionUID& lesion,
    std::size_t pair);
}

#endif
