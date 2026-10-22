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
    Review
  };

  /** \brief A lesion as the pair's lesion table shows it. */
  struct LesionRow
  {
    LesionUID Lesion;
    unsigned int Number = 0;
    std::optional<LesionEntry> Baseline;
    std::optional<LesionEntry> Followup;

    /** A point of the pair is stale. */
    bool PointStale = false;

    /** A mask of the pair is stale. */
    bool MaskStale = false;

    /** A mask of the pair differs from what its transfer wrote. */
    bool EditedByHand = false;

    /** Segment would compute a mask of the lesion in this pair. */
    bool NeedsSegmentation = false;

    /** The follow-up's decision waits to be verified again, see Case::IsUnderReview(). */
    bool FollowupUnderReview = false;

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

    /** Inactive: the start waits in the previous pair. */
    Pending,

    /** Inactive: the chain ended before the follow-up. */
    Ended,

    /** Inactive: the lesion starts on the follow-up. */
    StartsLater
  };

  /** \brief Counts for the pair's progress line. */
  struct PairProgress
  {
    /** Follow-up entries the user decided: Accepted, Absent or NotAssessable. */
    std::size_t Verified = 0;

    /** Accepted follow-up entries with a current mask. */
    std::size_t Segmented = 0;

    /** Lesions with a stale point or mask in the pair. */
    std::size_t Stale = 0;

    /** Lesions pending in the previous pair. */
    std::size_t Pending = 0;

    /** Lesions with verification work in the pair; see HasVerificationWork(). */
    std::size_t ToVerify = 0;
  };

  /** \brief The lesions with an entry on the pair's baseline or follow-up, active ones first, each group by number. */
  MITKLONGITRACK_EXPORT std::vector<LesionRow> GetLesionRows(const Case& aCase, std::size_t pair);

  MITKLONGITRACK_EXPORT PairProgress GetPairProgress(const Case& aCase, std::size_t pair);

  /** \brief The first step with work left: Propagate, Verify, Segment; Prompt for a pair without lesions, otherwise Review. */
  MITKLONGITRACK_EXPORT Phase GetPhase(const Case& aCase, std::size_t pair);

  /** \brief The timepoints of the pair the action applies to for the lesion, in order of preference.
   *
   * Empty if the action is not available. Accept prefers an unlocked Prompted
   * baseline point over the follow-up, because the follow-up depends on it.
   * Delete is available for every lesion and returns the lesion's start.
   */
  MITKLONGITRACK_EXPORT std::vector<std::size_t> GetActionTimepoints(const Case& aCase, const LesionUID& lesion,
    std::size_t pair, LesionAction action);

  /** \brief Whether a point of the row waits for the user's verification: a Proposed or NoProposal follow-up of an
   *  active lesion, a follow-up decision under review, or an unlocked Prompted baseline. */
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

  /** \brief An active row with nothing left in the pair; the lesion table then shows its values. */
  MITKLONGITRACK_EXPORT bool IsComplete(const LesionRow& row);

  /** \brief An active row with a next step in the pair: neither complete nor inactive.
   *
   * Work on a timepoint counts in the pair that owns it. A stale mask of the
   * pair's baseline, for example, is open work of the previous pair, where
   * Segment updates it, not of this one.
   */
  MITKLONGITRACK_EXPORT bool HasOpenWork(const LesionRow& row);

  /** \brief The number of the pair's lesions with open work; see HasOpenWork(). */
  MITKLONGITRACK_EXPORT std::size_t GetOpenWorkCount(const Case& aCase, std::size_t pair);

  /** \brief The next step for the lesion in the pair, as one sentence for the user.
   *
   * While the lesion has verification work, the sentence starts with
   * "Verify k of N: ", counting the pair's active lesions that have
   * verification work or a decided follow-up.
   */
  MITKLONGITRACK_EXPORT std::string GetHint(const Case& aCase, const LesionUID& lesion, std::size_t pair);
}

#endif
