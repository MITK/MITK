/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackQuality.h>

#include <mitkLongiTrackExceptions.h>

#include <array>

namespace
{
  using mitk::LongiTrack::Quality;

  struct Level
  {
    Quality Value;
    const char* Name;
    std::optional<unsigned int> RefinementSteps;
    bool TestTimeAugmentation;
  };

  // Mirrors QUALITY_MODES of the LongiTrack napari plugin.
  const std::array<Level, 5> Levels = { {
    { Quality::Fastest, "Fastest", std::nullopt, false },
    { Quality::Fast, "Fast", std::nullopt, true },
    { Quality::Balanced, "Balanced", 10u, true },
    { Quality::Detailed, "Detailed", 25u, true },
    { Quality::Best, "Best", 50u, true }
  } };

  const Level& Find(Quality quality)
  {
    for (const auto& level : Levels)
    {
      if (level.Value == quality)
        return level;
    }

    mitkThrowException(mitk::LongiTrack::Exception) << "Unknown quality " << static_cast<int>(quality) << ".";
  }
}

std::vector<mitk::LongiTrack::Quality> mitk::LongiTrack::GetQualities()
{
  std::vector<Quality> qualities;
  for (const auto& level : Levels)
    qualities.push_back(level.Value);

  return qualities;
}

std::string mitk::LongiTrack::ToString(Quality quality)
{
  return Find(quality).Name;
}

mitk::LongiTrack::Quality mitk::LongiTrack::QualityFromString(const std::string& name)
{
  for (const auto& level : Levels)
  {
    if (name == level.Name)
      return level.Value;
  }

  mitkThrowException(Exception) << "Unknown quality \"" << name << "\".";
}

std::optional<unsigned int> mitk::LongiTrack::GetRefinementSteps(Quality quality)
{
  return Find(quality).RefinementSteps;
}

bool mitk::LongiTrack::UsesTestTimeAugmentation(Quality quality)
{
  return Find(quality).TestTimeAugmentation;
}
