/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkCrosshairDisplay.h>

#include <mitkException.h>
#include <mitkGeometry3D.h>
#include <mitkSlicedGeometry3D.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkMath.h>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

class mitkCrosshairDisplayTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkCrosshairDisplayTestSuite);
  MITK_TEST(Style_CursorInTheSlice_Normal);
  MITK_TEST(Style_CursorWithinHalfThickness_Normal);
  MITK_TEST(Style_CursorOffTheSlice_Shadow);
  MITK_TEST(Style_CursorInTheSliceOutsideTheGeometry_Shadow);
  MITK_TEST(Style_ObliquePlane_UsesItsNormal);
  MITK_TEST(Style_NoPlaneOrGeometry_None);
  MITK_TEST(Segments_CenterInside_LeaveTheGapOnBothLines);
  MITK_TEST(Segments_CenterBeyondTheEnd_LeaveThatLineWhole);
  MITK_TEST(Segments_GapOverTheEnd_DropsTheEmptyPiece);
  MITK_TEST(Segments_SwappedExtent_GiveTheSameLines);
  MITK_TEST(Viewport_SegmentInside_IsIn);
  MITK_TEST(Viewport_SegmentCrossing_IsIn);
  MITK_TEST(Viewport_SegmentBesideIt_IsOut);
  MITK_TEST(Viewport_DiagonalPastTheCorner_IsOut);
  MITK_TEST(Viewport_NoSegments_IsOut);
  MITK_TEST(Dashes_LongSegment_OnlyThoseInView);
  MITK_TEST(Dashes_PhaseFollowsTheSegmentStart);
  MITK_TEST(Dashes_SegmentBesideTheViewport_None);
  MITK_TEST(Dashes_SegmentInView_Unchanged);
  MITK_TEST(Dashes_NoDashLength_Throws);
  CPPUNIT_TEST_SUITE_END();

public:
  using Style = mitk::CrosshairDisplay::Style;
  using Segment = mitk::CrosshairDisplay::Segment;

  static mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  static mitk::Point2D MakePoint(double x, double y)
  {
    mitk::Point2D point;
    point[0] = x;
    point[1] = y;
    return point;
  }

  static mitk::Vector2D MakeSize(double width, double height)
  {
    mitk::Vector2D size;
    size[0] = width;
    size[1] = height;
    return size;
  }

  static Segment MakeSegment(double x0, double y0, double x1, double y1)
  {
    return { MakePoint(x0, y0), MakePoint(x1, y1) };
  }

  /** Origin (10, 20, 30), spacing (1, 2, 3), 10 voxels per axis, optionally rotated about the
   *  world x axis. Its axial slices are 3 mm thick. */
  static mitk::Geometry3D::Pointer MakeGeometry(double rotationAboutXInDegrees = 0.0)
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
    geometry->SetImageGeometry(true);
    return geometry;
  }

  static mitk::SlicedGeometry3D::Pointer MakeAxialSlices(const mitk::BaseGeometry* geometry)
  {
    auto slices = mitk::SlicedGeometry3D::New();
    slices->InitializePlanes(geometry, mitk::AnatomicalPlane::Axial);
    return slices;
  }

  static mitk::Point3D AtIndex(const mitk::BaseGeometry* geometry, double i, double j, double k)
  {
    mitk::Point3D world;
    geometry->IndexToWorld(MakePoint(i, j, k), world);
    return world;
  }

  static mitk::Vector3D UnitNormal(const mitk::PlaneGeometry* plane)
  {
    auto normal = plane->GetNormal();
    normal.Normalize();
    return normal;
  }

  static std::string ToString(const std::vector<Segment>& segments)
  {
    std::ostringstream stream;
    for (const auto& segment : segments)
    {
      stream << "[" << segment.start << " - " << segment.end << "] ";
    }
    return stream.str();
  }

  static void AssertSegments(const std::vector<Segment>& expected, const std::vector<Segment>& actual)
  {
    const auto message = "expected " + ToString(expected) + ", got " + ToString(actual);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(message, expected.size(), actual.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
      CPPUNIT_ASSERT_MESSAGE(message, mitk::Equal(expected[i].start, actual[i].start, 1e-9, false));
      CPPUNIT_ASSERT_MESSAGE(message, mitk::Equal(expected[i].end, actual[i].end, 1e-9, false));
    }
  }

  void Style_CursorInTheSlice_Normal()
  {
    const auto geometry = MakeGeometry();
    const auto slices = MakeAxialSlices(geometry);
    const auto* plane = slices->GetPlaneGeometry(4);

    const auto cursor = plane->ProjectPointOntoPlane(AtIndex(geometry, 3.0, 5.0, 4.0));

    CPPUNIT_ASSERT(Style::Normal == mitk::CrosshairDisplay::ComputeStyle(cursor, plane, geometry));
  }

  void Style_CursorWithinHalfThickness_Normal()
  {
    const auto geometry = MakeGeometry();
    const auto slices = MakeAxialSlices(geometry);
    const auto* plane = slices->GetPlaneGeometry(4);

    // A click point lies up to half a slice off the plane it was picked on.
    const auto cursor = plane->ProjectPointOntoPlane(AtIndex(geometry, 3.0, 5.0, 4.0)) + UnitNormal(plane) * 1.4;

    CPPUNIT_ASSERT(Style::Normal == mitk::CrosshairDisplay::ComputeStyle(cursor, plane, geometry));
  }

  void Style_CursorOffTheSlice_Shadow()
  {
    const auto geometry = MakeGeometry();
    const auto slices = MakeAxialSlices(geometry);
    const auto* plane = slices->GetPlaneGeometry(4);

    const auto cursor = plane->ProjectPointOntoPlane(AtIndex(geometry, 3.0, 5.0, 4.0)) + UnitNormal(plane) * 1.6;

    CPPUNIT_ASSERT(Style::Shadow == mitk::CrosshairDisplay::ComputeStyle(cursor, plane, geometry));
  }

  void Style_CursorInTheSliceOutsideTheGeometry_Shadow()
  {
    const auto geometry = MakeGeometry();
    const auto slices = MakeAxialSlices(geometry);
    const auto* plane = slices->GetPlaneGeometry(4);

    // Fifteen voxels along x: in the plane, beyond the geometry's ten.
    const auto cursor = plane->ProjectPointOntoPlane(AtIndex(geometry, 15.0, 5.0, 4.0));

    CPPUNIT_ASSERT(Style::Shadow == mitk::CrosshairDisplay::ComputeStyle(cursor, plane, geometry));
  }

  void Style_ObliquePlane_UsesItsNormal()
  {
    const auto geometry = MakeGeometry(30.0);
    const auto slices = MakeAxialSlices(geometry);
    const auto* plane = slices->GetPlaneGeometry(4);
    const auto onPlane = plane->ProjectPointOntoPlane(AtIndex(geometry, 3.0, 5.0, 4.0));

    CPPUNIT_ASSERT_MESSAGE("within half a slice along the oblique normal",
                           Style::Normal == mitk::CrosshairDisplay::ComputeStyle(onPlane + UnitNormal(plane) * 1.4,
                                                                                 plane, geometry));
    CPPUNIT_ASSERT_MESSAGE("beyond half a slice along the oblique normal",
                           Style::Shadow == mitk::CrosshairDisplay::ComputeStyle(onPlane + UnitNormal(plane) * 1.6,
                                                                                 plane, geometry));
  }

  void Style_NoPlaneOrGeometry_None()
  {
    const auto geometry = MakeGeometry();
    const auto slices = MakeAxialSlices(geometry);
    const auto* plane = slices->GetPlaneGeometry(4);
    const auto cursor = AtIndex(geometry, 3.0, 5.0, 4.0);

    CPPUNIT_ASSERT(Style::None == mitk::CrosshairDisplay::ComputeStyle(cursor, nullptr, geometry));
    CPPUNIT_ASSERT(Style::None == mitk::CrosshairDisplay::ComputeStyle(cursor, plane, nullptr));
  }

  void Segments_CenterInside_LeaveTheGapOnBothLines()
  {
    const auto segments =
      mitk::CrosshairDisplay::ComputeSegments(MakePoint(50.0, 40.0), MakePoint(0.0, 0.0), MakePoint(100.0, 80.0), 10.0);

    AssertSegments({ MakeSegment(0.0, 40.0, 40.0, 40.0), MakeSegment(60.0, 40.0, 100.0, 40.0),
                     MakeSegment(50.0, 0.0, 50.0, 30.0), MakeSegment(50.0, 50.0, 50.0, 80.0) },
                   segments);
  }

  void Segments_CenterBeyondTheEnd_LeaveThatLineWhole()
  {
    // The cursor lies right of the extent: its horizontal line has no gap to leave, and its
    // vertical line runs beside the extent.
    const auto segments =
      mitk::CrosshairDisplay::ComputeSegments(MakePoint(130.0, 40.0), MakePoint(0.0, 0.0), MakePoint(100.0, 80.0), 10.0);

    AssertSegments({ MakeSegment(0.0, 40.0, 100.0, 40.0),
                     MakeSegment(130.0, 0.0, 130.0, 30.0), MakeSegment(130.0, 50.0, 130.0, 80.0) },
                   segments);
  }

  void Segments_GapOverTheEnd_DropsTheEmptyPiece()
  {
    const auto segments =
      mitk::CrosshairDisplay::ComputeSegments(MakePoint(5.0, 40.0), MakePoint(0.0, 0.0), MakePoint(100.0, 80.0), 10.0);

    AssertSegments({ MakeSegment(15.0, 40.0, 100.0, 40.0),
                     MakeSegment(5.0, 0.0, 5.0, 30.0), MakeSegment(5.0, 50.0, 5.0, 80.0) },
                   segments);
  }

  void Segments_SwappedExtent_GiveTheSameLines()
  {
    // An inverted view direction maps the world minimum to the display maximum.
    const auto ordered =
      mitk::CrosshairDisplay::ComputeSegments(MakePoint(50.0, 40.0), MakePoint(0.0, 0.0), MakePoint(100.0, 80.0), 10.0);
    const auto swapped =
      mitk::CrosshairDisplay::ComputeSegments(MakePoint(50.0, 40.0), MakePoint(100.0, 80.0), MakePoint(0.0, 0.0), 10.0);

    AssertSegments(ordered, swapped);
  }

  void Viewport_SegmentInside_IsIn()
  {
    CPPUNIT_ASSERT(mitk::CrosshairDisplay::IsAnySegmentInViewport({ MakeSegment(10.0, 10.0, 20.0, 10.0) },
                                                                  MakeSize(100.0, 50.0)));
  }

  void Viewport_SegmentCrossing_IsIn()
  {
    // Both ends lie outside, the line runs through.
    CPPUNIT_ASSERT(mitk::CrosshairDisplay::IsAnySegmentInViewport({ MakeSegment(-10.0, 5.0, 200.0, 5.0) },
                                                                  MakeSize(100.0, 50.0)));
  }

  void Viewport_SegmentBesideIt_IsOut()
  {
    CPPUNIT_ASSERT(!mitk::CrosshairDisplay::IsAnySegmentInViewport(
      { MakeSegment(-30.0, 10.0, -10.0, 10.0), MakeSegment(150.0, -20.0, 150.0, 80.0),
        MakeSegment(-20.0, 60.0, 120.0, 60.0) },
      MakeSize(100.0, 50.0)));
  }

  void Viewport_DiagonalPastTheCorner_IsOut()
  {
    // Both ends are within the viewport's range on one axis each; the line passes the corner.
    CPPUNIT_ASSERT(!mitk::CrosshairDisplay::IsAnySegmentInViewport({ MakeSegment(95.0, 60.0, 110.0, 45.0) },
                                                                   MakeSize(100.0, 50.0)));
  }

  void Viewport_NoSegments_IsOut()
  {
    CPPUNIT_ASSERT(!mitk::CrosshairDisplay::IsAnySegmentInViewport({}, MakeSize(100.0, 50.0)));
  }

  void Dashes_LongSegment_OnlyThoseInView()
  {
    // Zoomed in far, a line over the world extent is much longer than the viewport.
    const auto dashes = mitk::CrosshairDisplay::ComputeDashes(
      MakeSegment(-50000.0, 50.0, 50000.0, 50.0), MakeSize(200.0, 100.0), 6.0, 4.0);

    // A dash starts every 10 units from -50000; those at 0, 10, ..., 200 reach the viewport.
    CPPUNIT_ASSERT_MESSAGE("no dashes", !dashes.empty());
    CPPUNIT_ASSERT_MESSAGE(std::to_string(dashes.size()) + " dashes", dashes.size() <= 21);
    for (const auto& dash : dashes)
    {
      CPPUNIT_ASSERT_MESSAGE(ToString({ dash }),
                             std::min(dash.start[0], dash.end[0]) <= 200.0 &&
                               std::max(dash.start[0], dash.end[0]) >= 0.0);
    }
  }

  void Dashes_PhaseFollowsTheSegmentStart()
  {
    // Counted from -1003, a dash runs from -3 to 3: across the viewport's left edge, kept whole.
    const auto dashes = mitk::CrosshairDisplay::ComputeDashes(
      MakeSegment(-1003.0, 50.0, 5000.0, 50.0), MakeSize(200.0, 100.0), 6.0, 4.0);

    CPPUNIT_ASSERT_MESSAGE("no dashes", !dashes.empty());
    AssertSegments({ MakeSegment(-3.0, 50.0, 3.0, 50.0) }, { dashes.front() });
  }

  void Dashes_SegmentBesideTheViewport_None()
  {
    const auto dashes = mitk::CrosshairDisplay::ComputeDashes(
      MakeSegment(-300.0, 50.0, -10.0, 50.0), MakeSize(200.0, 100.0), 6.0, 4.0);

    AssertSegments({}, dashes);
  }

  void Dashes_SegmentInView_Unchanged()
  {
    const auto dashes = mitk::CrosshairDisplay::ComputeDashes(
      MakeSegment(0.0, 50.0, 25.0, 50.0), MakeSize(200.0, 100.0), 6.0, 4.0);

    // The last dash ends with the segment.
    AssertSegments({ MakeSegment(0.0, 50.0, 6.0, 50.0), MakeSegment(10.0, 50.0, 16.0, 50.0),
                     MakeSegment(20.0, 50.0, 25.0, 50.0) },
                   dashes);
  }

  void Dashes_NoDashLength_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::CrosshairDisplay::ComputeDashes(
                           MakeSegment(0.0, 50.0, 25.0, 50.0), MakeSize(200.0, 100.0), 0.0, 4.0),
                         mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkCrosshairDisplay)
