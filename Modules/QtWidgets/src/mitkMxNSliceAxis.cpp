/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMxNSliceAxis.h>

#include <mitkBaseRenderer.h>
#include <mitkExceptionMacro.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkSlicedGeometry3D.h>

#include <algorithm>
#include <cmath>

std::optional<mitk::MxNSliceAxis> mitk::MxNSliceAxis::Of(mitk::BaseRenderer* renderer)
{
  if (nullptr == renderer || nullptr == renderer->GetSliceNavigationController())
  {
    return std::nullopt;
  }

  const mitk::SlicedGeometry3D* slicedGeometry = nullptr;
  try
  {
    slicedGeometry = dynamic_cast<const mitk::SlicedGeometry3D*>(
      renderer->GetSliceNavigationController()->GetCurrentGeometry3D());
  }
  catch (const mitk::Exception&)
  {
    return std::nullopt;
  }
  if (nullptr == slicedGeometry || 0 == slicedGeometry->GetSlices())
  {
    return std::nullopt;
  }

  const auto* firstSlice = slicedGeometry->GetPlaneGeometry(0);
  if (nullptr == firstSlice)
  {
    return std::nullopt;
  }

  mitk::MxNSliceAxis axis;
  axis.m_Steps = slicedGeometry->GetSlices();
  axis.m_Origin = firstSlice->GetOrigin();
  axis.m_Normal = firstSlice->GetNormal();
  axis.m_Normal.Normalize();
  if (1 < axis.m_Steps)
  {
    const auto* secondSlice = slicedGeometry->GetPlaneGeometry(1);
    if (nullptr != secondSlice && (secondSlice->GetOrigin() - axis.m_Origin) * axis.m_Normal < 0.0)
    {
      axis.m_Normal *= -1.0;
    }
  }

  // The spacing Core's slice selection divides by, so that a point inside the stack selects
  // the same slice here as through SliceNavigationController::SelectSliceByPoint.
  axis.m_EvenlySpaced = slicedGeometry->GetEvenlySpaced();
  axis.m_Spacing = slicedGeometry->GetSpacing()[2];
  if (!axis.m_EvenlySpaced)
  {
    for (unsigned int slice = 0; slice < axis.m_Steps; ++slice)
    {
      const auto* plane = slicedGeometry->GetPlaneGeometry(static_cast<int>(slice));
      if (nullptr == plane)
      {
        return std::nullopt;
      }
      axis.m_SliceCoordinates.push_back((plane->GetOrigin() - axis.m_Origin) * axis.m_Normal);
    }
  }
  if (axis.m_Spacing <= 0.0)
  {
    return std::nullopt;
  }

  try
  {
    axis.m_DisplayInverted = mitk::SliceNavigationHelper::IsDisplayedSliceInverted(renderer);
  }
  catch (const mitk::Exception&)
  {
    return std::nullopt;
  }

  return axis;
}

const mitk::Vector3D& mitk::MxNSliceAxis::GetNormal() const
{
  return m_Normal;
}

unsigned int mitk::MxNSliceAxis::GetSteps() const
{
  return m_Steps;
}

bool mitk::MxNSliceAxis::IsDisplayInverted() const
{
  return m_DisplayInverted;
}

double mitk::MxNSliceAxis::Coordinate(const mitk::Point3D& point) const
{
  return (point - m_Origin) * m_Normal;
}

double mitk::MxNSliceAxis::SliceCoordinate(long stepperPosition) const
{
  if (m_EvenlySpaced)
  {
    return static_cast<double>(stepperPosition) * m_Spacing;
  }

  const long last = static_cast<long>(m_Steps) - 1;
  if (stepperPosition < 0)
  {
    const double firstGap = 0 < last ? m_SliceCoordinates[1] - m_SliceCoordinates[0] : m_Spacing;
    return m_SliceCoordinates[0] + static_cast<double>(stepperPosition) * firstGap;
  }
  if (stepperPosition > last)
  {
    const double lastGap = 0 < last ? m_SliceCoordinates[last] - m_SliceCoordinates[last - 1] : m_Spacing;
    return m_SliceCoordinates[last] + static_cast<double>(stepperPosition - last) * lastGap;
  }
  return m_SliceCoordinates[stepperPosition];
}

long mitk::MxNSliceAxis::NearestSlice(double coordinate) const
{
  if (m_EvenlySpaced)
  {
    return static_cast<long>(std::floor(coordinate / m_Spacing + 0.5));
  }

  const long last = static_cast<long>(m_Steps) - 1;
  if (coordinate <= m_SliceCoordinates.front())
  {
    const double firstGap = 0 < last ? m_SliceCoordinates[1] - m_SliceCoordinates[0] : m_Spacing;
    return static_cast<long>(std::floor((coordinate - m_SliceCoordinates.front()) / firstGap + 0.5));
  }
  if (coordinate >= m_SliceCoordinates.back())
  {
    const double lastGap = 0 < last ? m_SliceCoordinates[last] - m_SliceCoordinates[last - 1] : m_Spacing;
    return last + static_cast<long>(std::floor((coordinate - m_SliceCoordinates.back()) / lastGap + 0.5));
  }

  const auto above = std::lower_bound(m_SliceCoordinates.begin(), m_SliceCoordinates.end(), coordinate);
  const auto below = std::prev(above);
  const auto nearest = (coordinate - *below) <= (*above - coordinate) ? below : above;
  return static_cast<long>(std::distance(m_SliceCoordinates.begin(), nearest));
}

long mitk::MxNSliceAxis::StepperOffset(int displayedOffset) const
{
  return m_DisplayInverted ? -displayedOffset : displayedOffset;
}

mitk::MxNSliceProjection mitk::MxNSliceAxis::Project(const mitk::Point3D& cutPoint, int displayedOffset) const
{
  const double coordinate = this->Coordinate(cutPoint);
  const long nearest = this->NearestSlice(coordinate);
  const long stepperOffset = this->StepperOffset(displayedOffset);
  const long last = static_cast<long>(m_Steps) - 1;

  mitk::MxNSliceProjection projection;
  projection.unclampedPosition = nearest + stepperOffset;
  const long clamped = std::clamp(projection.unclampedPosition, 0L, last);
  projection.stepperPosition = static_cast<unsigned int>(clamped);
  projection.parked = clamped != projection.unclampedPosition;
  if (projection.parked)
  {
    projection.pastLastSlice = (projection.unclampedPosition > last) != m_DisplayInverted;
    const double target = coordinate + this->SliceCoordinate(projection.unclampedPosition) - this->SliceCoordinate(nearest);
    projection.distanceMm = std::abs(target - this->SliceCoordinate(clamped));
  }
  return projection;
}

mitk::Point3D mitk::MxNSliceAxis::CutPointForSlice(const mitk::Point3D& cutPoint,
                                                 long stepperPosition,
                                                 int displayedOffset) const
{
  const double target = this->SliceCoordinate(stepperPosition - this->StepperOffset(displayedOffset));
  return cutPoint + m_Normal * (target - this->Coordinate(cutPoint));
}

mitk::Point3D mitk::MxNSliceAxis::CutPointShowing(const mitk::Point3D& point, int displayedOffset) const
{
  const long shown = this->NearestSlice(this->Coordinate(point));
  const long stepperOffset = this->StepperOffset(displayedOffset);
  return point + m_Normal * (this->SliceCoordinate(shown - stepperOffset) - this->SliceCoordinate(shown));
}
