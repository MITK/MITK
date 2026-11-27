/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkSliceNavigationHelper.h>

#include <mitkBaseRenderer.h>
#include <mitkSliceNavigationController.h>

#include <mitkExceptionMacro.h>

#include <mitkArbitraryTimeGeometry.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkPoint.h>
#include <mitkRenderingManager.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkTimeNavigationController.h>

#include <itkSpatialOrientationAdapter.h>

#include <algorithm>
#include <cmath>

unsigned int mitk::SliceNavigationHelper::SelectSliceByPoint(const TimeGeometry* timeGeometry,
                                                             const Point3D& point)
{
  int selectedSlice = -1;
  if (nullptr == timeGeometry)
  {
    return selectedSlice;
  }

  // get the BaseGeometry of the selected time point
  const auto selectedTimePoint = RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
  const auto currentGeometry =
    timeGeometry->GetGeometryForTimeStep(timeGeometry->TimePointToClampedTimeStep(selectedTimePoint));

  const auto* slicedGeometry = dynamic_cast<mitk::SlicedGeometry3D*>(currentGeometry.GetPointer());
  if (nullptr == slicedGeometry)
  {
    return selectedSlice;
  }

  double bestDistance = itk::NumericTraits<double>::max();
  if (slicedGeometry->GetEvenlySpaced())
  {
    PlaneGeometry* plane = slicedGeometry->GetPlaneGeometry(0);
    const Vector3D& direction = slicedGeometry->GetDirectionVector();

    Point3D projectedPoint;
    plane->Project(point, projectedPoint);

    // check whether the point is somewhere within the slice stack volume
    if (direction[0] * (point[0] - projectedPoint[0]) + direction[1] * (point[1] - projectedPoint[1]) +
        direction[2] * (point[2] - projectedPoint[2]) >= 0)
    {
      selectedSlice = static_cast<int>(plane->Distance(point) / slicedGeometry->GetSpacing()[2] + 0.5);
    }
  }
  else
  {
    const int numberOfSlices = slicedGeometry->GetSlices();
    Point3D projectedPoint;
    for (int slice = 0; slice < numberOfSlices; ++slice)
    {
      slicedGeometry->GetPlaneGeometry(slice)->Project(point, projectedPoint);
      const Vector3D distance = projectedPoint - point;
      ScalarType currentDistance = distance.GetSquaredNorm();

      if (currentDistance < bestDistance)
      {
        bestDistance = currentDistance;
        selectedSlice = slice;
      }
    }
  }

  if (selectedSlice < 0)
  {
    selectedSlice = 0; // do not allow negative slices
  }

  return selectedSlice;
}

mitk::TimeGeometry::Pointer mitk::SliceNavigationHelper::CreateOrientedTimeGeometry(const TimeGeometry* timeGeometry,
                                                                                    AnatomicalPlane orientation,
                                                                                    bool top,
                                                                                    bool frontside,
                                                                                    bool rotated)
{
  if (nullptr == timeGeometry)
  {
    return nullptr;
  }

  // initialize the viewplane
  SlicedGeometry3D::Pointer slicedGeometry;
  BaseGeometry::ConstPointer currentGeometry;

  // get the BaseGeometry of the selected time point
  const auto selectedTimePoint = RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
  currentGeometry = timeGeometry->GetGeometryForTimeStep(timeGeometry->TimePointToClampedTimeStep(selectedTimePoint));

  slicedGeometry = SlicedGeometry3D::New();
  slicedGeometry->InitializePlanes(currentGeometry, orientation, top, frontside, rotated);

  // use the existing time geometry but replace all time steps with the newly created
  // sliced geometry (base geometry), initialized to the desired plane orientation
  auto createdTimeGeometry = timeGeometry->Clone();
  createdTimeGeometry->ReplaceTimeStepGeometries(slicedGeometry);
  return createdTimeGeometry;
}

mitk::PlaneGeometry* mitk::SliceNavigationHelper::GetCurrentPlaneGeometry(const TimeGeometry* timeGeometry,
                                                                          TimePointType timePoint,
                                                                          unsigned int slicePosition)
{
  if (nullptr == timeGeometry)
  {
    return nullptr;
  }

  const auto* slicedGeometry =
    dynamic_cast<SlicedGeometry3D*>(timeGeometry->GetGeometryForTimePoint(timePoint).GetPointer());

  if (nullptr == slicedGeometry)
  {
    // time point not valid for the time geometry
    mitkThrow() << "Cannot extract a sliced geometry. A time point is selected that is not covered by"
                << "the given time geometry. Selected time point: " << timePoint;
  }

  return slicedGeometry->GetPlaneGeometry(slicePosition);
}

bool mitk::SliceNavigationHelper::IsSliceIndexInverted(const BaseGeometry* referenceGeometry,
                                                       const BaseGeometry* rendererWorldGeometry,
                                                       AnatomicalPlane viewDirection)
{
  if (nullptr == referenceGeometry || nullptr == rendererWorldGeometry)
  {
    mitkThrow() << "Cannot determine the slice index direction without a reference and a renderer world geometry.";
  }

  int worldAxis = 0;
  switch (viewDirection)
  {
    case AnatomicalPlane::Sagittal:
      worldAxis = 0;
      break;
    case AnatomicalPlane::Coronal:
      worldAxis = 1;
      break;
    case AnatomicalPlane::Axial:
      worldAxis = 2;
      break;
    default:
      mitkThrow() << "Cannot determine the slice index direction for a view direction without a fixed world axis.";
  }

  auto matrix = referenceGeometry->GetIndexToWorldTransform()->GetMatrix();
  matrix.GetVnlMatrix().normalize_columns();
  const auto inverseMatrix = matrix.GetInverse();

  const auto dominantIndexAxis = itk::Function::Max3(
    inverseMatrix[0][worldAxis], inverseMatrix[1][worldAxis], inverseMatrix[2][worldAxis]);

  const bool referenceAxisInverted = inverseMatrix[dominantIndexAxis][worldAxis] < 0;
  const bool rendererAxisInverted = rendererWorldGeometry->GetAxisVector(2)[worldAxis] < 0;

  return referenceAxisInverted != rendererAxisInverted;
}

bool mitk::SliceNavigationHelper::IsDisplayedSliceInverted(BaseRenderer* renderer)
{
  if (nullptr == renderer)
  {
    mitkThrow() << "Cannot determine the displayed slice direction without a renderer.";
  }

  const auto* sliceNavigation = renderer->GetSliceNavigationController();
  if (nullptr == sliceNavigation)
  {
    return false;
  }

  const auto viewDirection = sliceNavigation->GetViewDirection();
  if (AnatomicalPlane::Original == viewDirection)
  {
    return false;
  }

  const auto* inputTimeGeometry = sliceNavigation->GetInputWorldTimeGeometry();
  const auto* timeNavigation = RenderingManager::GetInstance()->GetTimeNavigationController();
  if (nullptr == inputTimeGeometry || nullptr == timeNavigation || 0 == inputTimeGeometry->CountTimeSteps())
  {
    return false;
  }

  // The same time step CreateWorldGeometry uses to build the renderer planes.
  const BaseGeometry::ConstPointer referenceGeometry = inputTimeGeometry->GetGeometryForTimeStep(
    inputTimeGeometry->TimePointToClampedTimeStep(timeNavigation->GetSelectedTimePoint()));
  const auto* rendererGeometry = renderer->GetCurrentWorldGeometry();
  if (referenceGeometry.IsNull() || nullptr == rendererGeometry)
  {
    return false;
  }

  return IsSliceIndexInverted(referenceGeometry, rendererGeometry, viewDirection);
}

bool mitk::SliceNavigationHelper::IsInSlice(const PlaneGeometry* plane, const Point3D& point)
{
  if (nullptr == plane)
  {
    mitkThrow() << "Cannot tell whether a point lies in the slice of a nullptr plane.";
  }

  return plane->DistanceFromPlane(point) <= 0.5 * plane->GetSpacing()[2];
}

mitk::Point3D mitk::SliceNavigationHelper::DragCursor(const Point3D& cursor,
                                                      const Point3D& oldCutPoint,
                                                      const Point3D& newCutPoint,
                                                      const std::vector<const PlaneGeometry*>& planes)
{
  bool inAnySlice = false;
  for (const auto* plane : planes)
  {
    if (nullptr == plane)
    {
      mitkThrow() << "Cannot drag the cursor along a nullptr plane.";
    }

    inAnySlice = inAnySlice || IsInSlice(plane, cursor);
  }

  if (!inAnySlice)
  {
    return cursor;
  }

  return cursor + (newCutPoint - oldCutPoint);
}

mitk::Point3D mitk::SliceNavigationHelper::CursorAfterTurn(const Point3D& cursor,
                                                           const Point3D& oldCutPoint,
                                                           const Point3D& newCutPoint,
                                                           const std::vector<const PlaneGeometry*>& planes)
{
  if (planes.empty())
  {
    mitkThrow() << "Cannot tell whether the cursor showed as the cut point without a plane.";
  }

  bool showedAsTheCutPoint = true;
  for (const auto* plane : planes)
  {
    if (nullptr == plane)
    {
      mitkThrow() << "Cannot tell whether the cursor showed as the cut point on a nullptr plane.";
    }

    const auto apart = std::abs(plane->SignedDistanceFromPlane(cursor) - plane->SignedDistanceFromPlane(oldCutPoint));
    showedAsTheCutPoint = showedAsTheCutPoint && apart <= 0.5 * plane->GetSpacing()[2];
  }

  if (!showedAsTheCutPoint)
  {
    return cursor;
  }

  return cursor + (newCutPoint - oldCutPoint);
}

unsigned int mitk::SliceNavigationHelper::ProjectedSlice(const SliceNavigationController* controller,
                                                         const Point3D& point)
{
  if (nullptr == controller || nullptr == controller->GetCreatedWorldGeometry())
  {
    mitkThrow() << "Cannot project a point onto the slices of a controller without a world geometry.";
  }

  const auto steps = controller->GetStepper()->GetSteps();
  const auto slice = SelectSliceByPoint(controller->GetCreatedWorldGeometry(), point);
  return 0 == steps ? 0 : std::min(slice, steps - 1);
}

std::optional<mitk::SliceNavigationHelper::CutPointAndCursor> mitk::SliceNavigationHelper::StepCutPoint(
  const Point3D& cutPoint,
  const Point3D& cursor,
  SliceNavigationController* moved,
  const std::vector<const PlaneGeometry*>& unmovedPlanes)
{
  if (nullptr == moved)
  {
    mitkThrow() << "Cannot step the cut point along a nullptr controller.";
  }
  if (std::any_of(unmovedPlanes.cbegin(), unmovedPlanes.cend(), [](const PlaneGeometry* plane) { return nullptr == plane; }))
  {
    mitkThrow() << "Cannot step the cut point with a nullptr among the unmoved planes.";
  }

  const auto* slicedGeometry = dynamic_cast<const SlicedGeometry3D*>(moved->GetCurrentGeometry3D());
  if (nullptr == slicedGeometry || nullptr == moved->GetCreatedWorldGeometry())
  {
    return std::nullopt;
  }

  const auto shownForCutPoint = ProjectedSlice(moved, cutPoint);
  if (moved->GetStepper()->GetPos() == shownForCutPoint)
  {
    return std::nullopt;
  }

  const auto* oldPlane = slicedGeometry->GetPlaneGeometry(shownForCutPoint);
  const auto* newPlane = moved->GetCurrentPlaneGeometry();
  if (nullptr == oldPlane || nullptr == newPlane)
  {
    return std::nullopt;
  }

  std::vector<const PlaneGeometry*> planesBefore = { oldPlane };
  planesBefore.insert(planesBefore.end(), unmovedPlanes.begin(), unmovedPlanes.end());

  const auto newCutPoint = newPlane->ProjectPointOntoPlane(cutPoint);
  const auto measuredFrom = IsInSlice(oldPlane, cursor) ? oldPlane->ProjectPointOntoPlane(cutPoint) : cutPoint;
  return CutPointAndCursor{ newCutPoint, DragCursor(cursor, measuredFrom, newCutPoint, planesBefore) };
}

mitk::Point3D mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(const BaseGeometry* geometry,
                                                                          const Point3D& point)
{
  if (nullptr == geometry)
  {
    mitkThrow() << "Cannot move a point into a nullptr geometry.";
  }

  Point3D index;
  geometry->WorldToIndex(point, index);

  // An image geometry's bounds run from voxel corners, its voxel centers sit at whole indices:
  // the same half-voxel shift BaseGeometry::IsIndexInside and GetCenter apply.
  const bool imageGeometry = geometry->GetImageGeometry();
  const ScalarType shift = imageGeometry ? 0.5 : 0.0;
  const auto& bounds = geometry->GetBounds();

  Vector3D indexShift;
  indexShift.Fill(0.0);
  bool outside = false;

  for (int axis = 0; axis < 3; ++axis)
  {
    const ScalarType lower = bounds[2 * axis] - shift;
    const ScalarType upper = bounds[2 * axis + 1] - shift;
    const bool inside = imageGeometry ? (lower <= index[axis] && index[axis] < upper)
                                      : (lower <= index[axis] && index[axis] <= upper);

    if (!inside)
    {
      indexShift[axis] = 0.5 * (lower + upper) - index[axis];
      outside = true;
    }
  }

  if (!outside)
  {
    return point;
  }

  // Shift in world along the outside axes only, so the inside coordinates keep their values.
  Vector3D worldShift;
  geometry->IndexToWorld(indexShift, worldShift);
  return point + worldShift;
}
