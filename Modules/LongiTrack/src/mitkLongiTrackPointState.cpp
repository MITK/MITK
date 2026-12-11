/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackPointState.h>

#include <mitkLongiTrackExceptions.h>

#include <array>
#include <utility>

namespace
{
  using mitk::LongiTrack::PointState;

  constexpr std::array<std::pair<PointState, const char*>, 6> Names = { {
    { PointState::Prompted, "Prompted" },
    { PointState::Proposed, "Proposed" },
    { PointState::NoProposal, "NoProposal" },
    { PointState::Accepted, "Accepted" },
    { PointState::Absent, "Absent" },
    { PointState::NotAssessable, "NotAssessable" }
  } };
}

std::string mitk::LongiTrack::ToString(PointState state)
{
  for (const auto& [value, name] : Names)
  {
    if (value == state)
      return name;
  }

  mitkThrowException(Exception) << "Unknown point state " << static_cast<int>(state) << ".";
}

mitk::LongiTrack::PointState mitk::LongiTrack::PointStateFromString(const std::string& name)
{
  for (const auto& [value, persistedName] : Names)
  {
    if (name == persistedName)
      return value;
  }

  mitkThrowException(Exception) << "Unknown point state \"" << name << "\".";
}
