/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackPointState_h
#define mitkLongiTrackPointState_h

#include <MitkLongiTrackExports.h>

#include <string>

namespace mitk::LongiTrack
{
  /** \brief The state of a lesion's point on one timepoint. */
  enum class PointState
  {
    /** Set by the user on the timepoint where the lesion starts. */
    Prompted,
    /** The backend proposed a point that awaits verification. */
    Proposed,
    /** The backend found no point; the user may place one. */
    NoProposal,
    /** Verified by the user. */
    Accepted,
    /** The lesion is gone (volume 0); the chain ends here. */
    Absent,
    /** No statement is possible; the chain ends here. */
    NotAssessable
  };

  /** \brief The persisted name of a state. */
  MITKLONGITRACK_EXPORT std::string ToString(PointState state);

  /** \brief Parses a persisted name.
   *  \throw mitk::LongiTrack::Exception for an unknown name. */
  MITKLONGITRACK_EXPORT PointState PointStateFromString(const std::string& name);
}

#endif
