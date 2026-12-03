/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackLesionEntry_h
#define mitkLongiTrackLesionEntry_h

#include <mitkLongiTrackMaskTransfer.h>
#include <mitkLongiTrackPointState.h>

#include <mitkLabel.h>

#include <optional>

namespace mitk::LongiTrack
{
  /** \brief What a lesion's mask on a timepoint was computed from. Its presence means "segmented". */
  struct MaskBasis
  {
    Point3D BaselinePoint;

    /** Absent for a mask computed from its own timepoint alone. */
    std::optional<Point3D> FollowupPoint;

    /** The mask right after the transfer; a mask that differs from it was edited by hand. */
    MaskSnapshot Snapshot;
  };

  /** \brief A lesion's record on one timepoint. It lives on the lesion's label, so it is saved with the segmentation. */
  struct MITKLONGITRACK_EXPORT LesionEntry
  {
    PointState State = PointState::Prompted;

    /** The current point in world coordinates; absent while there is none. Prompted, Proposed and Accepted
     *  entries always have one. */
    std::optional<Point3D> Point;

    /** The backend's proposal in world coordinates. */
    std::optional<Point3D> Proposal;

    /** The backend clipped the proposal to the follow-up's volume, so the lesion probably lies outside the scan. */
    bool ProposalOutOfBounds = false;

    /** An earlier point of the lesion changed since this point was confirmed or proposed. */
    bool PointStale = false;

    /** A point this mask was computed from changed since. */
    bool MaskStale = false;

    /** A Prompted point the user unlocked and has not accepted again. */
    bool Unlocked = false;

    std::optional<MaskBasis> Basis;

    /** The mask as the user accepted it. The acceptance holds only while the current mask is still this one. */
    std::optional<MaskSnapshot> AcceptedMask;

    /** The label's opacity before its mask went stale, restored once the mask is current again. */
    std::optional<float> OpacityBeforeStale;

    /** Prompted and locked, or Accepted: the point counts for the chain. */
    bool IsConfirmed() const;

    /** Absent or NotAssessable: no later timepoint follows. */
    bool EndsChain() const;

    /** Proposed, and the point is still the backend's proposal clipped to the follow-up's volume. */
    bool IsClippedProposal() const;
  };

  /** \brief Provenance of a lesion's mask beyond what DICOM SEG records. */
  struct MaskProvenance
  {
    /** The model location the computation asked for, with any version; empty means the backend's default. */
    std::string RequestedLocation;

    /** The name of the model that computed the mask, as the backend reported it; empty if it did not know. */
    std::string ModelName;

    /** The folder on the backend of the model that computed the mask; empty if the backend did not know. */
    std::string ModelFolder;

    bool TestTimeAugmentation = false;
  };

  /** \brief Whether the label carries a LongiTrack record. */
  MITKLONGITRACK_EXPORT bool HasLesionEntry(const Label* label);

  /** \brief Reads the record from the label.
   *  \throw mitk::LongiTrack::Exception if the label has none, it is malformed, or it has another format version than
   *  the one this LongiTrack writes. */
  MITKLONGITRACK_EXPORT LesionEntry ReadLesionEntry(const Label* label);

  /** \brief Writes the record, with its format version, onto the label, removing properties of empty optionals; a
   *  record without mask basis loses its mask provenance, too. */
  MITKLONGITRACK_EXPORT void WriteLesionEntry(const LesionEntry& entry, Label* label);

  /** \brief Writes the provenance, with the record's format version, onto the label. */
  MITKLONGITRACK_EXPORT void WriteMaskProvenance(const MaskProvenance& provenance, Label* label);

  /** \brief The label's provenance; none if it has no requested model location.
   *  \throw mitk::LongiTrack::Exception if it has one but lacks the model name, the model folder or the test-time
   *  augmentation flag, or has another format version than the one this LongiTrack writes. */
  MITKLONGITRACK_EXPORT std::optional<MaskProvenance> ReadMaskProvenance(const Label* label);
}

#endif
