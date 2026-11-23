/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkCameraController.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingManager.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkCamera.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>

/**
 * The zoom-out limit and the constrained camera position of a 2D renderer, on an
 * offscreen render window whose viewport is wider than high.
 */
class mitkCameraControllerTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkCameraControllerTestSuite);
  MITK_TEST(MaxParallelScale_IsTheScaleOfAFit);
  MITK_TEST(FittedPosition_IsThePositionOfAFit);
  MITK_TEST(ConstrainedPosition_ClampsAFarPointOntoTheRangeEdge);
  MITK_TEST(ConstrainedPosition_KeepsAnInsidePoint);
  MITK_TEST(ConstrainedPosition_WithoutConstraints_KeepsThePoint);
  CPPUNIT_TEST_SUITE_END();

  mitk::Image::Pointer m_Image;
  vtkRenderWindow* m_VtkWindow = nullptr;
  mitk::VtkPropRenderer::Pointer m_Renderer;

public:
  void setUp() override
  {
    // A plane of 16 x 32 mm.
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 2.0f, 1.0f);

    m_VtkWindow = vtkRenderWindow::New();
    m_Renderer = mitk::VtkPropRenderer::New("mitkCameraControllerTest", m_VtkWindow);
    mitk::BaseRenderer::AddInstance(m_VtkWindow, m_Renderer);
    mitk::RenderingManager::GetInstance()->AddRenderWindow(m_VtkWindow);
    // The limits follow from the viewport, which an offscreen window has only once it is sized.
    m_VtkWindow->SetSize(200, 100);
    m_Renderer->Resize(200, 100);
    mitk::RenderingManager::GetInstance()->InitializeView(m_VtkWindow, m_Image->GetTimeGeometry());
    m_Renderer->SetConstrainZoomingAndPanning(true);
  }

  void tearDown() override
  {
    mitk::RenderingManager::GetInstance()->RemoveRenderWindow(m_VtkWindow);
    mitk::BaseRenderer::RemoveInstance(m_VtkWindow);
    m_Renderer = nullptr;
    m_VtkWindow->Delete();
    m_VtkWindow = nullptr;
    m_Image = nullptr;
  }

  mitk::CameraController* Controller() const
  {
    return m_Renderer->GetCameraController();
  }

  double PlaneExtent(unsigned int axis) const
  {
    return m_Renderer->GetCurrentWorldPlaneGeometry()->GetExtentInMM(axis);
  }

  /** Half the visible width and height in mm at the parallel scale 'scale'. */
  mitk::Vector2D HalfView(double scale) const
  {
    const int* viewportSize = m_Renderer->GetViewportSize();
    mitk::Vector2D halfView;
    halfView[0] = scale * viewportSize[0] / viewportSize[1];
    halfView[1] = scale;
    return halfView;
  }

  /** A scale at which the view is smaller than the plane along both axes. */
  double ZoomedInScale() const
  {
    const double scale = 0.1 * this->Controller()->ComputeMaxParallelScale();
    const auto halfView = this->HalfView(scale);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the view is narrower than the plane", 2.0 * halfView[0] < this->PlaneExtent(0));
    CPPUNIT_ASSERT_MESSAGE("Fixture: the view is lower than the plane", 2.0 * halfView[1] < this->PlaneExtent(1));
    return scale;
  }

  static mitk::Point2D MakePoint(double x, double y)
  {
    mitk::Point2D point;
    point[0] = x;
    point[1] = y;
    return point;
  }

  void MaxParallelScale_IsTheScaleOfAFit()
  {
    this->Controller()->Fit();

    CPPUNIT_ASSERT_DOUBLES_EQUAL(m_Renderer->GetVtkRenderer()->GetActiveCamera()->GetParallelScale(),
                                 this->Controller()->ComputeMaxParallelScale(), 1e-9);
  }

  void FittedPosition_IsThePositionOfAFit()
  {
    this->Controller()->Fit();

    const auto position = this->Controller()->GetCameraPositionOnPlane();
    const auto fitted = this->Controller()->ComputeFittedCameraPosition();
    // The position on the plane is read back through the camera, as in the other position checks.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(position[0], fitted[0], 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(position[1], fitted[1], 1e-6);
  }

  void ConstrainedPosition_ClampsAFarPointOntoTheRangeEdge()
  {
    const double scale = this->ZoomedInScale();
    const auto halfView = this->HalfView(scale);

    const auto constrained = this->Controller()->ComputeConstrainedCameraPosition(
      MakePoint(this->PlaneExtent(0) + 1000.0, -1000.0), scale);

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Beyond the plane's right edge: the view's right edge on it",
                                         this->PlaneExtent(0) - halfView[0], constrained[0], 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Before the plane's lower edge: the view's lower edge on it", halfView[1],
                                         constrained[1], 1e-9);
  }

  void ConstrainedPosition_KeepsAnInsidePoint()
  {
    const auto inside = MakePoint(0.5 * this->PlaneExtent(0), 0.5 * this->PlaneExtent(1));

    const auto constrained = this->Controller()->ComputeConstrainedCameraPosition(inside, this->ZoomedInScale());

    CPPUNIT_ASSERT_DOUBLES_EQUAL(inside[0], constrained[0], 1e-12);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(inside[1], constrained[1], 1e-12);
  }

  void ConstrainedPosition_WithoutConstraints_KeepsThePoint()
  {
    const double scale = this->ZoomedInScale();
    m_Renderer->SetConstrainZoomingAndPanning(false);
    const auto distant = MakePoint(this->PlaneExtent(0) + 1000.0, -1000.0);

    const auto constrained = this->Controller()->ComputeConstrainedCameraPosition(distant, scale);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(distant[0], constrained[0], 1e-12);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(distant[1], constrained[1], 1e-12);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkCameraController)
