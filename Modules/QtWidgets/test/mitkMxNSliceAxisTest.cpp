/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <mitkMxNSliceAxis.h>

#include <mitkBaseRenderer.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkSlicedGeometry3D.h>
#include <mitkStepper.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkRenderWindow.h>

#include <cmath>

/**
 * How a 2D window relates a slice group's cut point to its slices: the
 * projection that shows it, its inverse, and the parking of a window that
 * cannot show it. Offsets count displayed slices.
 */
class mitkMxNSliceAxisTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMxNSliceAxisTestSuite);
  MITK_TEST(Of_WindowWithoutGeometry_Empty);
  MITK_TEST(SliceCoordinates_FollowTheSpacing);
  MITK_TEST(Project_InsideTheStack_SelectsAsCoreDoes);
  MITK_TEST(CutPointForSlice_ProjectsBackToThatSlice);
  MITK_TEST(Offset_CountsDisplayedSlices);
  MITK_TEST(NegativeOffsetNearTheFirstDisplayedSlice_ParksBeforeIt);
  MITK_TEST(OffsetPastTheLastDisplayedSlice_ParksPastIt);
  MITK_TEST(CutPointShowing_WithoutOffset_IsThePointItself);
  MITK_TEST(CutPointShowing_WithOffset_ShowsThePoint);
  CPPUNIT_TEST_SUITE_END();

  mitk::Image::Pointer m_Image;
  vtkRenderWindow* m_Window = nullptr;
  mitk::BaseRenderer::Pointer m_Renderer;

public:
  void setUp() override
  {
    EnsureQApplication();

    // Origin != 0 and spacing != 1, so slice indices and world coordinates differ.
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(10, 12, 8, 1.5f, 2.0f, 3.0f);
    mitk::Point3D origin;
    origin[0] = -20.0;
    origin[1] = 35.0;
    origin[2] = 100.0;
    m_Image->GetGeometry()->SetOrigin(origin);

    m_Window = vtkRenderWindow::New();
    m_Renderer = mitk::VtkPropRenderer::New("sliceaxis__w0", m_Window);
    mitk::BaseRenderer::AddInstance(m_Window, m_Renderer);
    mitk::RenderingManager::GetInstance()->AddRenderWindow(m_Window);
  }

  void tearDown() override
  {
    mitk::RenderingManager::GetInstance()->RemoveRenderWindow(m_Window);
    mitk::BaseRenderer::RemoveInstance(m_Window);
    m_Renderer = nullptr;
    m_Window->Delete();
    m_Window = nullptr;
    m_Image = nullptr;
  }

  mitk::MxNSliceAxis Show(mitk::AnatomicalPlane plane)
  {
    m_Renderer->GetSliceNavigationController()->SetDefaultViewDirection(plane);
    mitk::RenderingManager::GetInstance()->InitializeView(m_Window, m_Image->GetTimeGeometry());
    const auto axis = mitk::MxNSliceAxis::Of(m_Renderer);
    CPPUNIT_ASSERT_MESSAGE("A window with a sliced geometry has a slice axis", axis.has_value());
    return *axis;
  }

  const mitk::PlaneGeometry* Plane(unsigned int stepperPosition) const
  {
    const auto* sliced = dynamic_cast<const mitk::SlicedGeometry3D*>(
      m_Renderer->GetSliceNavigationController()->GetCurrentGeometry3D());
    CPPUNIT_ASSERT(nullptr != sliced);
    return sliced->GetPlaneGeometry(static_cast<int>(stepperPosition));
  }

  /** A point on the plane at 'stepperPosition', away from the plane's centre. */
  mitk::Point3D PointOn(unsigned int stepperPosition) const
  {
    const auto* plane = this->Plane(stepperPosition);
    auto point = plane->ProjectPointOntoPlane(plane->GetCenter());
    point += plane->GetAxisVector(0) * 0.2;
    return point;
  }

  /** The stepper position of the displayed slice 'displayed'. */
  static unsigned int StepperOf(const mitk::MxNSliceAxis& axis, unsigned int displayed)
  {
    return axis.IsDisplayInverted() ? axis.GetSteps() - 1 - displayed : displayed;
  }

  void Of_WindowWithoutGeometry_Empty()
  {
    CPPUNIT_ASSERT_MESSAGE("No slices before the window was initialized", !mitk::MxNSliceAxis::Of(m_Renderer).has_value());
    CPPUNIT_ASSERT(!mitk::MxNSliceAxis::Of(nullptr).has_value());
  }

  void SliceCoordinates_FollowTheSpacing()
  {
    const std::pair<mitk::AnatomicalPlane, double> planes[] = {
      { mitk::AnatomicalPlane::Axial, 3.0 }, { mitk::AnatomicalPlane::Sagittal, 1.5 },
      { mitk::AnatomicalPlane::Coronal, 2.0 } };
    for (const auto& [plane, spacing] : planes)
    {
      const auto axis = this->Show(plane);
      for (long slice = -2; slice < static_cast<long>(axis.GetSteps()) + 2; ++slice)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL(spacing, axis.SliceCoordinate(slice + 1) - axis.SliceCoordinate(slice), 1e-9);
      }
      for (unsigned int slice = 0; slice < axis.GetSteps(); ++slice)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A slice's coordinate is that of its plane", axis.SliceCoordinate(slice),
                                             axis.Coordinate(this->PointOn(slice)), 1e-9);
      }
    }
  }

  void Project_InsideTheStack_SelectsAsCoreDoes()
  {
    for (const auto plane : { mitk::AnatomicalPlane::Axial, mitk::AnatomicalPlane::Sagittal,
                              mitk::AnatomicalPlane::Coronal })
    {
      const auto axis = this->Show(plane);
      const auto* created = m_Renderer->GetSliceNavigationController()->GetCreatedWorldGeometry();
      for (unsigned int slice = 0; slice < axis.GetSteps(); ++slice)
      {
        // A point a third of a slice off the plane still selects it.
        const auto point = this->PointOn(slice) + axis.GetNormal() * (0.3 * (axis.SliceCoordinate(1) - axis.SliceCoordinate(0)));
        const auto projection = axis.Project(point, 0);
        CPPUNIT_ASSERT_EQUAL(slice, projection.stepperPosition);
        CPPUNIT_ASSERT_EQUAL(mitk::SliceNavigationHelper::SelectSliceByPoint(created, point), projection.stepperPosition);
        CPPUNIT_ASSERT(!projection.parked);
      }
    }
  }

  void CutPointForSlice_ProjectsBackToThatSlice()
  {
    for (const auto plane : { mitk::AnatomicalPlane::Axial, mitk::AnatomicalPlane::Sagittal,
                              mitk::AnatomicalPlane::Coronal })
    {
      const auto axis = this->Show(plane);
      const auto reference = this->PointOn(axis.GetSteps() / 2);
      for (const int offset : { -3, 0, 2 })
      {
        for (unsigned int slice = 0; slice < axis.GetSteps(); ++slice)
        {
          const auto cutPoint = axis.CutPointForSlice(reference, slice, offset);
          const auto projection = axis.Project(cutPoint, offset);
          CPPUNIT_ASSERT_EQUAL(slice, projection.stepperPosition);
          CPPUNIT_ASSERT_MESSAGE("The window shows the slice, whatever the offset", !projection.parked);
          // Only the component along the normal changes.
          const auto moved = cutPoint - reference;
          CPPUNIT_ASSERT_DOUBLES_EQUAL(moved.GetNorm(), std::abs(moved * axis.GetNormal()), 1e-9);
        }
      }
    }
  }

  void Offset_CountsDisplayedSlices()
  {
    const auto axial = this->Show(mitk::AnatomicalPlane::Axial);
    CPPUNIT_ASSERT_MESSAGE("Fixture: an axial window of an identity-direction image runs inverted",
                           axial.IsDisplayInverted());
    CPPUNIT_ASSERT_EQUAL(mitk::SliceNavigationHelper::IsDisplayedSliceInverted(m_Renderer), axial.IsDisplayInverted());
    const auto onAxial = this->PointOn(4);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A later displayed slice is an earlier stepper position", 3u,
                                 axial.Project(onAxial, 1).stepperPosition);
    CPPUNIT_ASSERT_EQUAL(6u, axial.Project(onAxial, -2).stepperPosition);

    const auto sagittal = this->Show(mitk::AnatomicalPlane::Sagittal);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a sagittal window runs along its stepper", !sagittal.IsDisplayInverted());
    const auto onSagittal = this->PointOn(4);
    CPPUNIT_ASSERT_EQUAL(5u, sagittal.Project(onSagittal, 1).stepperPosition);
    CPPUNIT_ASSERT_EQUAL(2u, sagittal.Project(onSagittal, -2).stepperPosition);
  }

  void NegativeOffsetNearTheFirstDisplayedSlice_ParksBeforeIt()
  {
    for (const auto plane : { mitk::AnatomicalPlane::Axial, mitk::AnatomicalPlane::Sagittal })
    {
      const auto axis = this->Show(plane);
      const double spacing = std::abs(axis.SliceCoordinate(1) - axis.SliceCoordinate(0));
      const auto onSecond = this->PointOn(StepperOf(axis, 1));

      const auto projection = axis.Project(onSecond, -3);

      CPPUNIT_ASSERT(projection.parked);
      CPPUNIT_ASSERT_MESSAGE("Before the first displayed slice", !projection.pastLastSlice);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("Shows the first displayed slice", StepperOf(axis, 0), projection.stepperPosition);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Two slices beyond it", 2.0 * spacing, projection.distanceMm, 1e-9);
    }
  }

  void OffsetPastTheLastDisplayedSlice_ParksPastIt()
  {
    for (const auto plane : { mitk::AnatomicalPlane::Axial, mitk::AnatomicalPlane::Coronal })
    {
      const auto axis = this->Show(plane);
      const double spacing = std::abs(axis.SliceCoordinate(1) - axis.SliceCoordinate(0));
      const unsigned int last = axis.GetSteps() - 1;
      const auto onSecondToLast = this->PointOn(StepperOf(axis, last - 1));

      const auto projection = axis.Project(onSecondToLast, 4);

      CPPUNIT_ASSERT(projection.parked);
      CPPUNIT_ASSERT(projection.pastLastSlice);
      CPPUNIT_ASSERT_EQUAL(StepperOf(axis, last), projection.stepperPosition);
      CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0 * spacing, projection.distanceMm, 1e-9);
    }
  }

  void CutPointShowing_WithoutOffset_IsThePointItself()
  {
    const auto axis = this->Show(mitk::AnatomicalPlane::Coronal);
    const auto point = this->PointOn(5) + axis.GetNormal() * 0.4;
    CPPUNIT_ASSERT(point == axis.CutPointShowing(point, 0));
  }

  void CutPointShowing_WithOffset_ShowsThePoint()
  {
    for (const auto plane : { mitk::AnatomicalPlane::Axial, mitk::AnatomicalPlane::Sagittal })
    {
      const auto axis = this->Show(plane);
      const auto point = this->PointOn(3) + axis.GetNormal() * 0.4;
      for (const int offset : { -2, 3 })
      {
        const auto cutPoint = axis.CutPointShowing(point, offset);
        CPPUNIT_ASSERT_EQUAL_MESSAGE("The window shows the slice through the point", 3u,
                                     axis.Project(cutPoint, offset).stepperPosition);
        const auto moved = cutPoint - point;
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Moved back along the normal only", moved.GetNorm(),
                                             std::abs(moved * axis.GetNormal()), 1e-9);
      }
    }
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMxNSliceAxis)
