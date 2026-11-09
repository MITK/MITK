/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkRegistrationTimeSelection.h"

#include <mitkImage.h>
#include <mitkImageTimeSelector.h>
#include <mitkPointSet.h>

#include <cmath>
#include <limits>

namespace
{
  void CheckTimeStep(const mitk::TimeGeometry& timeGeometry, mitk::TimeStepType timeStep, const char* role)
  {
    const auto count = timeGeometry.CountTimeSteps();

    if (timeStep >= count)
    {
      mitkThrowException(mitk::InvalidTimeStepException)
        << "The " << role << " data has no time step " << timeStep << "; it has " << count << " time step(s).";
    }
  }

  mitk::TimeStepType TimeStepAt(const mitk::TimeGeometry& timeGeometry, mitk::TimePointType timePoint, const char* role)
  {
    // TimePointToTimeStep() does not clamp, hence only for valid time points.
    if (!timeGeometry.IsValidTimePoint(timePoint))
    {
      mitkThrowException(mitk::NoDataAtTimePointException)
        << "The " << role << " data has no time step at time point " << timePoint << " ms.";
    }

    return timeGeometry.TimePointToTimeStep(timePoint);
  }

  mitk::TimeStepType SelectTimeStep(const mitk::TimeGeometry& timeGeometry,
                                    std::optional<mitk::TimeStepType> timeStep,
                                    mitk::TimePointType timePoint,
                                    const char* role)
  {
    if (timeStep.has_value())
    {
      CheckTimeStep(timeGeometry, *timeStep, role);
      return *timeStep;
    }

    return TimeStepAt(timeGeometry, timePoint, role);
  }
}

mitk::RegistrationTimeSteps mitk::SelectRegistrationTimeSteps(const TimeGeometry& moving,
                                                              const TimeGeometry& target,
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

mitk::TimeStepType mitk::SelectMaskTimeStep(const TimeGeometry& image,
                                            TimeStepType imageTimeStep,
                                            const TimeGeometry& mask,
                                            TimePointType timePoint)
{
  CheckTimeStep(image, imageTimeStep, "image");

  const auto stepStart = image.GetMinimumTimePoint(imageTimeStep);

  // Time geometries mark a step without start by the lowest representable time point.
  const bool hasStart = std::isfinite(stepStart) && stepStart > std::numeric_limits<TimePointType>::lowest() / 2;

  return TimeStepAt(mask, hasStart ? stepStart : timePoint, "mask");
}

mitk::BaseData::ConstPointer mitk::SelectRegistrationTimeStepData(const BaseData& data, TimeStepType timeStep)
{
  // Before the selection: SelectImageByTimeStep() clamps a time step out of range.
  CheckTimeStep(*data.GetTimeGeometry(), timeStep, "input");

  if (const auto* image = dynamic_cast<const Image*>(&data); nullptr != image)
    return SelectImageByTimeStep(image, timeStep).GetPointer();

  if (const auto* pointSet = dynamic_cast<const PointSet*>(&data); nullptr != pointSet)
  {
    if (1 == pointSet->GetTimeSteps())
      return pointSet;

    auto result = PointSet::New();

    for (auto point = pointSet->Begin(timeStep); point != pointSet->End(timeStep); ++point)
      result->InsertPoint(point->Index(), pointSet->GetPoint(point->Index(), timeStep));

    return result.GetPointer();
  }

  mitkThrow() << "Cannot select a time step of " << data.GetNameOfClass() << " for a registration. Only images and point sets are registered.";
}
