/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkSliceNavigationHelper.h>

#include <mitkGeometry3D.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkSliceNavigationController.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkStepper.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkMath.h>

#include <cmath>
#include <sstream>

class mitkSliceNavigationHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkSliceNavigationHelperTestSuite);
  MITK_TEST(DragCursor_CursorInPlane_MovesByDisplacement);
  MITK_TEST(DragCursor_CursorWithinHalfThickness_Moves);
  MITK_TEST(DragCursor_CursorBeyondHalfThickness_Stays);
  MITK_TEST(DragCursor_ObliquePlane_UsesItsNormal);
  MITK_TEST(DragCursor_SeveralPlanes_AnyContainingPlaneDrags);
  MITK_TEST(DragCursor_NoPlanes_Stays);
  MITK_TEST(DragCursor_NullPlane_Throws);
  MITK_TEST(CursorAfterTurn_CursorWithinHalfASliceOfTheCutPoint_MovesAlong);
  MITK_TEST(CursorAfterTurn_CursorApartFromTheCutPoint_Stays);
  MITK_TEST(CursorAfterTurn_NoPlanes_Throws);
  MITK_TEST(CursorAfterTurn_NullPlane_Throws);
  MITK_TEST(MoveOutside_PointInside_Unchanged);
  MITK_TEST(MoveOutside_OneAxisOutside_OnlyThatAxisToMiddle);
  MITK_TEST(MoveOutside_ObliqueGeometry_AlongItsOwnAxes);
  MITK_TEST(MoveOutside_ImageGeometry_HalfVoxelBorder);
  MITK_TEST(MoveOutside_NonImageGeometry_BoundsBorder);
  MITK_TEST(MoveOutside_NullGeometry_Throws);
  MITK_TEST(ProjectedSlice_PointPastTheStack_LastSlice);
  MITK_TEST(ProjectedSlice_NoWorldGeometry_Throws);
  MITK_TEST(StepCutPoint_CursorInAnUnmovedPlane_IsDragged);
  MITK_TEST(StepCutPoint_CursorOffEveryPlane_Stays);
  MITK_TEST(StepCutPoint_MovedShowsTheCutPoint_Empty);
  MITK_TEST(StepCutPoint_CutPointPastTheStack_DragsTheCursorOneSlice);
  MITK_TEST(StepCutPoint_CursorAtTheCutPointPastTheStack_FollowsTheCutPoint);
  MITK_TEST(StepCutPoint_CutPointOffThePlane_CursorStaysOnTheScrolledSlice);
  MITK_TEST(StepCutPoint_NullUnmovedPlane_Throws);
  CPPUNIT_TEST_SUITE_END();

public:
  static mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  /** Origin (10, 20, 30), spacing (1, 2, 3), 10 voxels per axis, optionally rotated about the world x axis. */
  static mitk::Geometry3D::Pointer MakeGeometry(bool imageGeometry, double rotationAboutXInDegrees = 0.0)
  {
    const double angle = rotationAboutXInDegrees * itk::Math::pi / 180.0;
    const double spacing[3] = { 1.0, 2.0, 3.0 };

    mitk::AffineTransform3D::MatrixType matrix;
    matrix.SetIdentity();
    matrix(1, 1) = std::cos(angle);
    matrix(1, 2) = -std::sin(angle);
    matrix(2, 1) = std::sin(angle);
    matrix(2, 2) = std::cos(angle);
    for (int row = 0; row < 3; ++row)
    {
      for (int column = 0; column < 3; ++column)
      {
        matrix(row, column) *= spacing[column];
      }
    }

    auto transform = mitk::AffineTransform3D::New();
    transform->SetMatrix(matrix);
    mitk::AffineTransform3D::OutputVectorType offset;
    offset[0] = 10.0;
    offset[1] = 20.0;
    offset[2] = 30.0;
    transform->SetOffset(offset);

    auto geometry = mitk::Geometry3D::New();
    geometry->SetIndexToWorldTransform(transform);
    mitk::BaseGeometry::BoundsArrayType bounds;
    bounds[0] = 0.0;
    bounds[1] = 10.0;
    bounds[2] = 0.0;
    bounds[3] = 10.0;
    bounds[4] = 0.0;
    bounds[5] = 10.0;
    geometry->SetBounds(bounds);
    geometry->SetImageGeometry(imageGeometry);
    return geometry;
  }

  static mitk::SlicedGeometry3D::Pointer MakeSlices(const mitk::BaseGeometry* geometry, mitk::AnatomicalPlane orientation)
  {
    auto slices = mitk::SlicedGeometry3D::New();
    slices->InitializePlanes(geometry, orientation);
    return slices;
  }

  /** The world point at a continuous index of 'geometry'. */
  static mitk::Point3D AtIndex(const mitk::BaseGeometry* geometry, double i, double j, double k)
  {
    mitk::Point3D world;
    geometry->IndexToWorld(MakePoint(i, j, k), world);
    return world;
  }

  /** A controller without renderer, as a navigation panel uses one, showing the slice through 'point'. */
  static mitk::SliceNavigationController::Pointer MakeController(const mitk::BaseGeometry* geometry,
                                                                 mitk::AnatomicalPlane direction,
                                                                 const mitk::Point3D& point)
  {
    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(geometry, 1);
    auto controller = mitk::SliceNavigationController::New();
    controller->SetInputWorldTimeGeometry(timeGeometry);
    controller->SetViewDirection(direction);
    controller->Update();
    controller->SelectSliceByPoint(point);
    return controller;
  }

  static void AssertPointsEqual(const mitk::Point3D& expected, const mitk::Point3D& actual)
  {
    CPPUNIT_ASSERT_MESSAGE("expected " + ToString(expected) + ", got " + ToString(actual),
                           mitk::Equal(expected, actual, 1e-9, false));
  }

  static std::string ToString(const mitk::Point3D& point)
  {
    std::ostringstream stream;
    stream << point;
    return stream.str();
  }

  void ProjectedSlice_PointPastTheStack_LastSlice()
  {
    const auto geometry = MakeGeometry(true);
    const auto controller = MakeController(geometry, mitk::AnatomicalPlane::Sagittal, AtIndex(geometry, 5, 5, 5));
    const auto last = controller->GetStepper()->GetSteps() - 1;

    const auto first = mitk::SliceNavigationHelper::ProjectedSlice(controller, AtIndex(geometry, -4, 5, 5));
    const auto beyond = mitk::SliceNavigationHelper::ProjectedSlice(controller, AtIndex(geometry, 14, 5, 5));

    CPPUNIT_ASSERT_MESSAGE("Points past either end select an edge slice",
                           (0 == first && last == beyond) || (last == first && 0 == beyond));
  }

  void ProjectedSlice_NoWorldGeometry_Throws()
  {
    const auto controller = mitk::SliceNavigationController::New();
    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::ProjectedSlice(controller, MakePoint(0.0, 0.0, 0.0)), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::ProjectedSlice(nullptr, MakePoint(0.0, 0.0, 0.0)), mitk::Exception);
  }

  void StepCutPoint_CursorInAnUnmovedPlane_IsDragged()
  {
    const auto geometry = MakeGeometry(true);
    const auto cutPoint = AtIndex(geometry, 5, 5, 5);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, cutPoint);
    const auto sagittal = MakeController(geometry, mitk::AnatomicalPlane::Sagittal, cutPoint);
    const auto coronal = MakeController(geometry, mitk::AnatomicalPlane::Coronal, cutPoint);
    // Off the axial slice through the cut point, in the sagittal and coronal ones.
    const auto cursor = AtIndex(geometry, 5, 5, 8);

    axial->GetStepper()->Next();
    const auto newCutPoint = axial->GetCurrentPlaneGeometry()->ProjectPointOntoPlane(cutPoint);

    const auto withOtherWindows = mitk::SliceNavigationHelper::StepCutPoint(
      cutPoint, cursor, axial, { sagittal->GetCurrentPlaneGeometry(), coronal->GetCurrentPlaneGeometry() });
    CPPUNIT_ASSERT_MESSAGE("A slice step is a step", withOtherWindows.has_value());
    AssertPointsEqual(newCutPoint, withOtherWindows->cutPoint);
    AssertPointsEqual(cursor + (newCutPoint - cutPoint), withOtherWindows->cursor);

    const auto alone = mitk::SliceNavigationHelper::StepCutPoint(cutPoint, cursor, axial, {});
    CPPUNIT_ASSERT_MESSAGE("A slice step is a step", alone.has_value());
    AssertPointsEqual(cursor, alone->cursor);
  }

  void StepCutPoint_CursorOffEveryPlane_Stays()
  {
    const auto geometry = MakeGeometry(true);
    const auto cutPoint = AtIndex(geometry, 5, 5, 5);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, cutPoint);
    const auto sagittal = MakeController(geometry, mitk::AnatomicalPlane::Sagittal, cutPoint);
    const auto cursor = AtIndex(geometry, 8, 8, 8);

    axial->GetStepper()->Next();
    const auto step =
      mitk::SliceNavigationHelper::StepCutPoint(cutPoint, cursor, axial, { sagittal->GetCurrentPlaneGeometry() });

    CPPUNIT_ASSERT_MESSAGE("A slice step is a step", step.has_value());
    AssertPointsEqual(cursor, step->cursor);
  }

  void StepCutPoint_CutPointPastTheStack_DragsTheCursorOneSlice()
  {
    const auto geometry = MakeGeometry(true);
    // Far past the axial stack: the window shows the edge slice for it.
    const auto cutPoint = AtIndex(geometry, 5, 5, 40);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, AtIndex(geometry, 5, 5, 5));
    const auto edge = mitk::SliceNavigationHelper::ProjectedSlice(axial, cutPoint);
    axial->GetStepper()->SetPos(edge);

    const auto* slices = dynamic_cast<const mitk::SlicedGeometry3D*>(axial->GetCurrentGeometry3D());
    CPPUNIT_ASSERT_MESSAGE("Fixture: the controller shows slices", nullptr != slices);
    const auto cursor = slices->GetPlaneGeometry(edge)->ProjectPointOntoPlane(cutPoint);

    axial->GetStepper()->SetPos(0 == edge ? 1 : edge - 1);
    const auto* newPlane = axial->GetCurrentPlaneGeometry();
    const auto step = mitk::SliceNavigationHelper::StepCutPoint(cutPoint, cursor, axial, {});

    CPPUNIT_ASSERT_MESSAGE("A slice step is a step", step.has_value());
    CPPUNIT_ASSERT_MESSAGE("The cursor on the shown edge slice stays on the scrolled slice",
                           mitk::SliceNavigationHelper::IsInSlice(newPlane, step->cursor));
    AssertPointsEqual(newPlane->ProjectPointOntoPlane(cursor), step->cursor);
  }

  void StepCutPoint_CursorAtTheCutPointPastTheStack_FollowsTheCutPoint()
  {
    const auto geometry = MakeGeometry(true);
    // Past the axial stack, in the sagittal and coronal slices through it, off the axial edge slice.
    const auto cutPoint = AtIndex(geometry, 5, 5, 12);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, AtIndex(geometry, 5, 5, 5));
    const auto sagittal = MakeController(geometry, mitk::AnatomicalPlane::Sagittal, cutPoint);
    const auto coronal = MakeController(geometry, mitk::AnatomicalPlane::Coronal, cutPoint);
    const auto edge = mitk::SliceNavigationHelper::ProjectedSlice(axial, cutPoint);
    axial->GetStepper()->SetPos(edge);

    axial->GetStepper()->SetPos(0 == edge ? 1 : edge - 1);
    const auto newCutPoint = axial->GetCurrentPlaneGeometry()->ProjectPointOntoPlane(cutPoint);
    const auto step = mitk::SliceNavigationHelper::StepCutPoint(
      cutPoint, cutPoint, axial, { sagittal->GetCurrentPlaneGeometry(), coronal->GetCurrentPlaneGeometry() });

    CPPUNIT_ASSERT_MESSAGE("A slice step is a step", step.has_value());
    AssertPointsEqual(newCutPoint, step->cutPoint);
    AssertPointsEqual(newCutPoint, step->cursor);
  }

  void StepCutPoint_CutPointOffThePlane_CursorStaysOnTheScrolledSlice()
  {
    const auto geometry = MakeGeometry(true);
    // Both in axial slice 5, on either side of its plane.
    const auto cutPoint = AtIndex(geometry, 5, 5, 4.6);
    const auto cursor = AtIndex(geometry, 5, 5, 5.3);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, cutPoint);
    const auto oldOnPlane = axial->GetCurrentPlaneGeometry()->ProjectPointOntoPlane(cutPoint);

    axial->GetStepper()->Next();
    const auto* newPlane = axial->GetCurrentPlaneGeometry();
    const auto step = mitk::SliceNavigationHelper::StepCutPoint(cutPoint, cursor, axial, {});

    CPPUNIT_ASSERT_MESSAGE("A slice step is a step", step.has_value());
    AssertPointsEqual(cursor + (newPlane->ProjectPointOntoPlane(cutPoint) - oldOnPlane), step->cursor);
    CPPUNIT_ASSERT_MESSAGE("The cursor on the scrolled slice stays on it",
                           mitk::SliceNavigationHelper::IsInSlice(newPlane, step->cursor));
  }

  void StepCutPoint_NullUnmovedPlane_Throws()
  {
    const auto geometry = MakeGeometry(true);
    const auto cutPoint = AtIndex(geometry, 5, 5, 5);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, cutPoint);

    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::StepCutPoint(cutPoint, cutPoint, axial, { nullptr }),
                         mitk::Exception);
  }

  void StepCutPoint_MovedShowsTheCutPoint_Empty()
  {
    const auto geometry = MakeGeometry(true);
    const auto cutPoint = AtIndex(geometry, 5, 5, 5);
    const auto axial = MakeController(geometry, mitk::AnatomicalPlane::Axial, cutPoint);

    CPPUNIT_ASSERT_MESSAGE("A controller that shows the cut point made no step",
                           !mitk::SliceNavigationHelper::StepCutPoint(cutPoint, cutPoint, axial, {}).has_value());
  }

  void DragCursor_CursorInPlane_MovesByDisplacement()
  {
    const auto geometry = MakeGeometry(true);
    const auto slices = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto* plane = slices->GetPlaneGeometry(4);

    const auto cursor = plane->ProjectPointOntoPlane(MakePoint(12.0, 25.0, 0.0));
    const auto oldCutPoint = plane->ProjectPointOntoPlane(MakePoint(15.0, 30.0, 0.0));
    const auto newCutPoint = oldCutPoint + plane->GetNormal() * 2.0;

    const auto dragged = mitk::SliceNavigationHelper::DragCursor(cursor, oldCutPoint, newCutPoint, { plane });

    AssertPointsEqual(cursor + (newCutPoint - oldCutPoint), dragged);
  }

  void DragCursor_CursorWithinHalfThickness_Moves()
  {
    const auto geometry = MakeGeometry(true);
    const auto slices = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto* plane = slices->GetPlaneGeometry(4);
    auto normal = plane->GetNormal();
    normal.Normalize();

    // Axial slices of this geometry are 3 mm thick.
    const auto onPlane = plane->ProjectPointOntoPlane(MakePoint(12.0, 25.0, 0.0));
    const auto cursor = onPlane + normal * 1.4;
    const auto oldCutPoint = onPlane;
    const auto newCutPoint = onPlane + normal * 3.0;

    const auto dragged = mitk::SliceNavigationHelper::DragCursor(cursor, oldCutPoint, newCutPoint, { plane });

    AssertPointsEqual(cursor + (newCutPoint - oldCutPoint), dragged);
  }

  void DragCursor_CursorBeyondHalfThickness_Stays()
  {
    const auto geometry = MakeGeometry(true);
    const auto slices = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto* plane = slices->GetPlaneGeometry(4);
    auto normal = plane->GetNormal();
    normal.Normalize();

    const auto onPlane = plane->ProjectPointOntoPlane(MakePoint(12.0, 25.0, 0.0));
    const auto cursor = onPlane + normal * 1.6;
    const auto newCutPoint = onPlane + normal * 3.0;

    const auto dragged = mitk::SliceNavigationHelper::DragCursor(cursor, onPlane, newCutPoint, { plane });

    CPPUNIT_ASSERT(cursor == dragged);
  }

  void DragCursor_ObliquePlane_UsesItsNormal()
  {
    const auto geometry = MakeGeometry(true, 30.0);
    const auto slices = MakeSlices(geometry, mitk::AnatomicalPlane::Original);
    const auto* plane = slices->GetPlaneGeometry(4);
    auto normal = plane->GetNormal();
    normal.Normalize();

    // In world z the oblique plane moves, so a cursor 1.4 mm off along world z only is not
    // 1.4 mm off the plane; along the plane's normal it is.
    const auto onPlane = plane->ProjectPointOntoPlane(AtIndex(geometry, 3.0, 5.0, 4.0));
    const auto newCutPoint = onPlane + normal * 3.0;

    const auto inSlice = onPlane + normal * 1.4;
    AssertPointsEqual(inSlice + (newCutPoint - onPlane),
                      mitk::SliceNavigationHelper::DragCursor(inSlice, onPlane, newCutPoint, { plane }));

    const auto offSlice = onPlane + normal * 1.6;
    CPPUNIT_ASSERT(offSlice == mitk::SliceNavigationHelper::DragCursor(offSlice, onPlane, newCutPoint, { plane }));
  }

  void DragCursor_SeveralPlanes_AnyContainingPlaneDrags()
  {
    const auto geometry = MakeGeometry(true);
    const auto axial = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto sagittal = MakeSlices(geometry, mitk::AnatomicalPlane::Sagittal);
    const auto* axialPlane = axial->GetPlaneGeometry(0);
    const auto* sagittalPlane = sagittal->GetPlaneGeometry(6);

    // On the sagittal plane, far from the axial one (an outer slice, whichever end it is).
    const auto cursor = sagittalPlane->ProjectPointOntoPlane(AtIndex(geometry, 6.0, 5.0, 5.0));
    CPPUNIT_ASSERT(!mitk::SliceNavigationHelper::IsInSlice(axialPlane, cursor));

    const auto oldCutPoint = AtIndex(geometry, 6.0, 5.0, 1.0);
    const auto newCutPoint = AtIndex(geometry, 6.0, 5.0, 2.0);

    const auto dragged =
      mitk::SliceNavigationHelper::DragCursor(cursor, oldCutPoint, newCutPoint, { axialPlane, sagittalPlane });

    AssertPointsEqual(cursor + (newCutPoint - oldCutPoint), dragged);
  }

  void DragCursor_NoPlanes_Stays()
  {
    const auto cursor = MakePoint(1.0, 2.0, 3.0);

    const auto dragged =
      mitk::SliceNavigationHelper::DragCursor(cursor, MakePoint(0.0, 0.0, 0.0), MakePoint(0.0, 0.0, 5.0), {});

    CPPUNIT_ASSERT(cursor == dragged);
  }

  void DragCursor_NullPlane_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::DragCursor(
                           MakePoint(1.0, 2.0, 3.0), MakePoint(0.0, 0.0, 0.0), MakePoint(0.0, 0.0, 5.0), { nullptr }),
                         mitk::Exception);
  }

  void CursorAfterTurn_CursorWithinHalfASliceOfTheCutPoint_MovesAlong()
  {
    const auto geometry = MakeGeometry(true);
    const auto axial = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto sagittal = MakeSlices(geometry, mitk::AnatomicalPlane::Sagittal);
    const auto* axialPlane = axial->GetPlaneGeometry(4);
    const auto* sagittalPlane = sagittal->GetPlaneGeometry(6);
    auto normal = axialPlane->GetNormal();
    normal.Normalize();

    // What a scroll leaves: 1.4 mm along the axial normal, less than half of its 3 mm slices.
    const auto oldCutPoint = AtIndex(geometry, 6.0, 5.0, 4.0);
    const auto cursor = oldCutPoint + normal * 1.4;
    const auto newCutPoint = AtIndex(geometry, 6.3, 5.2, 4.0);

    AssertPointsEqual(cursor + (newCutPoint - oldCutPoint),
                      mitk::SliceNavigationHelper::CursorAfterTurn(cursor, oldCutPoint, newCutPoint,
                                                                   { axialPlane, sagittalPlane }));
  }

  void CursorAfterTurn_CursorApartFromTheCutPoint_Stays()
  {
    const auto geometry = MakeGeometry(true);
    const auto axial = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto sagittal = MakeSlices(geometry, mitk::AnatomicalPlane::Sagittal);
    const auto* axialPlane = axial->GetPlaneGeometry(4);
    const auto* sagittalPlane = sagittal->GetPlaneGeometry(6);

    // In the axial slice, where DragCursor would take it along, but five voxels from the cut point
    // along the sagittal normal.
    const auto oldCutPoint = AtIndex(geometry, 6.0, 5.0, 4.0);
    const auto cursor = AtIndex(geometry, 1.0, 5.0, 4.0);
    CPPUNIT_ASSERT(mitk::SliceNavigationHelper::IsInSlice(axialPlane, cursor));
    const auto newCutPoint = AtIndex(geometry, 6.3, 5.2, 4.0);

    CPPUNIT_ASSERT(cursor == mitk::SliceNavigationHelper::CursorAfterTurn(cursor, oldCutPoint, newCutPoint,
                                                                          { axialPlane, sagittalPlane }));
  }

  void CursorAfterTurn_NoPlanes_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::CursorAfterTurn(
                           MakePoint(1.0, 2.0, 3.0), MakePoint(1.0, 2.0, 3.0), MakePoint(0.0, 0.0, 5.0), {}),
                         mitk::Exception);
  }

  void CursorAfterTurn_NullPlane_Throws()
  {
    const auto geometry = MakeGeometry(true);
    const auto axial = MakeSlices(geometry, mitk::AnatomicalPlane::Axial);
    const auto* axialPlane = axial->GetPlaneGeometry(4);

    // The first plane already shows the cursor apart from the cut point; the null plane still throws.
    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::CursorAfterTurn(AtIndex(geometry, 6.0, 5.0, 0.0),
                                                                      AtIndex(geometry, 6.0, 5.0, 8.0),
                                                                      MakePoint(0.0, 0.0, 5.0), { axialPlane, nullptr }),
                         mitk::Exception);
  }

  void MoveOutside_PointInside_Unchanged()
  {
    const auto geometry = MakeGeometry(true, 30.0);
    const auto point = AtIndex(geometry, 2.3, 7.7, 0.1);

    const auto moved = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, point);

    CPPUNIT_ASSERT(point == moved);
  }

  void MoveOutside_OneAxisOutside_OnlyThatAxisToMiddle()
  {
    const auto geometry = MakeGeometry(true);
    const auto point = MakePoint(50.0, 25.0, 33.0);

    const auto moved = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, point);

    // Voxel centers along x run from 10 to 19, so the middle is 14.5.
    AssertPointsEqual(MakePoint(14.5, 25.0, 33.0), moved);
  }

  void MoveOutside_ObliqueGeometry_AlongItsOwnAxes()
  {
    const auto geometry = MakeGeometry(true, 30.0);
    const auto point = AtIndex(geometry, 2.0, -6.0, 3.0);

    const auto moved = mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, point);

    AssertPointsEqual(AtIndex(geometry, 2.0, 4.5, 3.0), moved);
  }

  void MoveOutside_ImageGeometry_HalfVoxelBorder()
  {
    const auto geometry = MakeGeometry(true);

    CPPUNIT_ASSERT(AtIndex(geometry, -0.4, 5.0, 5.0) ==
                   mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, -0.4, 5.0, 5.0)));
    CPPUNIT_ASSERT(AtIndex(geometry, 9.4, 5.0, 5.0) ==
                   mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, 9.4, 5.0, 5.0)));

    AssertPointsEqual(AtIndex(geometry, 4.5, 5.0, 5.0),
                      mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, -0.6, 5.0, 5.0)));
    AssertPointsEqual(AtIndex(geometry, 4.5, 5.0, 5.0),
                      mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, 9.6, 5.0, 5.0)));
  }

  void MoveOutside_NonImageGeometry_BoundsBorder()
  {
    const auto geometry = MakeGeometry(false);

    CPPUNIT_ASSERT(AtIndex(geometry, 10.0, 5.0, 5.0) ==
                   mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, 10.0, 5.0, 5.0)));

    AssertPointsEqual(AtIndex(geometry, 5.0, 5.0, 5.0),
                      mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, -0.4, 5.0, 5.0)));
    AssertPointsEqual(AtIndex(geometry, 5.0, 5.0, 5.0),
                      mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(geometry, AtIndex(geometry, 10.1, 5.0, 5.0)));
  }

  void MoveOutside_NullGeometry_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::SliceNavigationHelper::MoveOutsideCoordinatesToMiddle(nullptr, MakePoint(1.0, 2.0, 3.0)),
                         mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkSliceNavigationHelper)
