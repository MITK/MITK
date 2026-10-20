/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkRegistrationTimeSelection.h"

#include <cmath>
#include <limits>

namespace
{
  void CheckTimeStep(const mitk::BaseData& data, mitk::TimeStepType timeStep, const char* role)
  {
    const auto count = data.GetTimeGeometry()->CountTimeSteps();

    if (timeStep >= count)
    {
      mitkThrowException(mitk::InvalidTimeStepException)
        << "The " << role << " data has no time step " << timeStep << "; it has " << count << " time step(s).";
    }
  }

  mitk::TimeStepType TimeStepAt(const mitk::BaseData& data, mitk::TimePointType timePoint, const char* role)
  {
    const auto* timeGeometry = data.GetTimeGeometry();

    // TimePointToTimeStep() does not clamp, hence only for valid time points.
    if (!timeGeometry->IsValidTimePoint(timePoint))
    {
      mitkThrowException(mitk::NoDataAtTimePointException)
        << "The " << role << " data has no time step at time point " << timePoint << " ms.";
    }

    return timeGeometry->TimePointToTimeStep(timePoint);
  }

  mitk::TimeStepType SelectTimeStep(const mitk::BaseData& data,
                                    std::optional<mitk::TimeStepType> timeStep,
                                    mitk::TimePointType timePoint,
                                    const char* role)
  {
    if (timeStep.has_value())
    {
      CheckTimeStep(data, *timeStep, role);
      return *timeStep;
    }

    return TimeStepAt(data, timePoint, role);
  }
}

mitk::RegistrationTimeSteps mitk::SelectRegistrationTimeSteps(const BaseData& moving,
                                                              const BaseData& target,
                                                              std::optional<TimeStepType> movingTimeStep,
                                                              std::optional<TimeStepType> targetTimeStep,
                                                              std::optional<TimePointType> timePoint,
                                                              TimePointType selectedTimePoint)
{
  if (timePoint.has_value() && movingTimeStep.has_value() && targetTimeStep.has_value())
  {
    mitkThrowException(AmbiguousTimeSelectionException)
      << "A time point together with time steps for both moving and target data selects nothing.";
  }

  const auto effectiveTimePoint = timePoint.value_or(selectedTimePoint);

  RegistrationTimeSteps result;
  result.m_Moving = SelectTimeStep(moving, movingTimeStep, effectiveTimePoint, "moving");
  result.m_Target = SelectTimeStep(target, targetTimeStep, effectiveTimePoint, "target");
  return result;
}

mitk::TimeStepType mitk::SelectMaskTimeStep(const BaseData& image,
                                            TimeStepType imageTimeStep,
                                            const BaseData& mask,
                                            TimePointType timePoint)
{
  CheckTimeStep(image, imageTimeStep, "image");

  const auto stepStart = image.GetTimeGeometry()->GetMinimumTimePoint(imageTimeStep);

  // Time geometries mark a step without start by the lowest representable time point.
  const bool hasStart = std::isfinite(stepStart) && stepStart > std::numeric_limits<TimePointType>::lowest() / 2;

  return TimeStepAt(mask, hasStart ? stepStart : timePoint, "mask");
}
