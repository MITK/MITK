/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

// MITK
#include <mitkIOUtil.h>
#include <mitkNodePredicateDataType.h>
#include <mitkRenderingManager.h>
#include <mitkRenderingTestHelper.h>
#include <mitkSurface.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkTimeNavigationController.h>
#include <mitkVtkMapper.h>

// VTK
#include <vtkCamera.h>
#include <vtkPolyData.h>
#include <vtkProp.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkSphereSource.h>

#include <cmath>
#include <string>

class mitkSurfaceVtkMapper2DTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkSurfaceVtkMapper2DTestSuite);
  MITK_TEST(RenderBall);
  MITK_TEST(RenderOpaqueBall);
  MITK_TEST(RenderRedBall);
  MITK_TEST(RenderBallWithGeometry);
  MITK_TEST(RenderRedBinary);
  MITK_TEST(RenderEmptyTimeStep_DrawsNothing);
  MITK_TEST(RenderSliceBesideSurfaces_DrawsNothing);
  MITK_TEST(RenderNormals_DrawsThemOnlyWhileEnabled);
  MITK_TEST(RenderNormalsOfScaledSurface_UsesWorldNormals);
  CPPUNIT_TEST_SUITE_END();

private:
  /** Members used inside the different test methods. All members are initialized via setUp().*/
  mitk::RenderingTestHelper m_RenderingTestHelper;
  std::vector<std::string> m_CommandlineArgs;
  std::string m_PathToBall;
  std::string m_PathToBinary;

public:
  /**
   * @brief mitkSurfaceVtkMapper2DTestSuite Because the RenderingTestHelper does not have an
   * empty default constructor, we need this constructor to initialize the helper with a
   * resolution.
   */
  mitkSurfaceVtkMapper2DTestSuite() : m_RenderingTestHelper(640, 480) {}
  /**
   * @brief Setup Initialize a fresh rendering test helper and a vector of strings
   * to simulate commandline arguments for vtkTesting::Test.
   */
  void setUp()
  {
    m_RenderingTestHelper = mitk::RenderingTestHelper(640, 480);

    m_PathToBall = GetTestDataFilePath("ball.stl");
    m_PathToBinary = GetTestDataFilePath("binary.stl");

    // Build a command line for the vtkTesting::Test method.
    // See VTK documentation and RenderingTestHelper for more information.
    // Use the following command line option to save the difference image
    // and the test image in some tmp folder
    // m_CommandlineArgs.push_back("-T");
    // m_CommandlineArgs.push_back("/path/to/save/tmp/difference/images/");
    m_CommandlineArgs.push_back("-V");
  }

  void tearDown() {}
  void RenderBall()
  {
    mitk::DataNode::Pointer node = mitk::DataNode::New();
    node->SetData(mitk::IOUtil::Load(m_PathToBall)[0]);
    m_RenderingTestHelper.AddNodeToStorage(node);

    // reference screenshot for this test
    m_CommandlineArgs.push_back(GetTestDataFilePath("RenderingTestData/ReferenceScreenshots/ball640x480REF.png"));
    // Convert vector of strings to argc/argv
    mitk::RenderingTestHelper::ArgcHelperClass arg(m_CommandlineArgs);
    CPPUNIT_ASSERT(m_RenderingTestHelper.CompareRenderWindowAgainstReference(arg.GetArgc(), arg.GetArgv()) == true);
  }

  void RenderBallWithGeometry()
  {
    mitk::DataNode::Pointer node = mitk::DataNode::New();
    node->SetData(mitk::IOUtil::Load(m_PathToBall)[0]);
    // Modify the geometry a little
    mitk::Vector3D spacing;
    spacing[0] = 0.5;
    spacing[1] = 1.5;
    spacing[2] = 0.75;
    node->GetData()->GetGeometry()->SetSpacing(spacing);
    m_RenderingTestHelper.AddNodeToStorage(node);

    // reference screenshot for this test
    m_CommandlineArgs.push_back(
      GetTestDataFilePath("RenderingTestData/ReferenceScreenshots/ballWithGeometry640x480REF.png"));
    // Convert vector of strings to argc/argv
    mitk::RenderingTestHelper::ArgcHelperClass arg(m_CommandlineArgs);
    CPPUNIT_ASSERT(m_RenderingTestHelper.CompareRenderWindowAgainstReference(arg.GetArgc(), arg.GetArgv()) == true);
  }

  void RenderOpaqueBall()
  {
    mitk::DataNode::Pointer node = mitk::DataNode::New();
    node->SetData(mitk::IOUtil::Load(m_PathToBall)[0]);
    node->SetOpacity(0.5);
    m_RenderingTestHelper.AddNodeToStorage(node);

    // reference screenshot for this test
    m_CommandlineArgs.push_back(
      GetTestDataFilePath("RenderingTestData/ReferenceScreenshots/ballOpacity640x480REF.png"));
    // Convert vector of strings to argc/argv
    mitk::RenderingTestHelper::ArgcHelperClass arg(m_CommandlineArgs);
    CPPUNIT_ASSERT(m_RenderingTestHelper.CompareRenderWindowAgainstReference(arg.GetArgc(), arg.GetArgv()) == true);
  }

  void RenderRedBall()
  {
    mitk::DataNode::Pointer node = mitk::DataNode::New();
    node->SetData(mitk::IOUtil::Load(m_PathToBall)[0]);
    node->SetProperty("color", mitk::ColorProperty::New(1.0f, 0.0f, 0.0f));
    m_RenderingTestHelper.AddNodeToStorage(node);

    // reference screenshot for this test
    m_CommandlineArgs.push_back(
      GetTestDataFilePath("RenderingTestData/ReferenceScreenshots/ballColorRed640x480REF.png"));
    // Convert vector of strings to argc/argv
    mitk::RenderingTestHelper::ArgcHelperClass arg(m_CommandlineArgs);
    CPPUNIT_ASSERT(m_RenderingTestHelper.CompareRenderWindowAgainstReference(arg.GetArgc(), arg.GetArgv()) == true);
  }

  void RenderRedBinary()
  {
    mitk::DataNode::Pointer node = mitk::DataNode::New();
    node->SetData(mitk::IOUtil::Load(m_PathToBinary)[0]);
    node->SetProperty("color", mitk::ColorProperty::New(1.0f, 0.0f, 0.0f));
    m_RenderingTestHelper.AddNodeToStorage(node);

    // reference screenshot for this test
    m_CommandlineArgs.push_back(
      GetTestDataFilePath("RenderingTestData/ReferenceScreenshots/binaryColorRed640x480REF.png"));
    // Convert vector of strings to argc/argv
    mitk::RenderingTestHelper::ArgcHelperClass arg(m_CommandlineArgs);
    CPPUNIT_ASSERT(m_RenderingTestHelper.CompareRenderWindowAgainstReference(arg.GetArgc(), arg.GetArgv()) == true);
  }

  void RenderEmptyTimeStep_DrawsNothing()
  {
    // A sphere in the first and the last time step and nothing in between,
    // like polygon models of segmentations at time steps without the label.
    auto sphere = vtkSmartPointer<vtkSphereSource>::New();
    sphere->SetRadius(10.0);
    sphere->Update();

    auto surface = mitk::Surface::New();
    surface->SetVtkPolyData(sphere->GetOutput(), 0);
    surface->SetVtkPolyData(vtkSmartPointer<vtkPolyData>::New(), 1);
    surface->SetVtkPolyData(sphere->GetOutput(), 2);

    auto node = mitk::DataNode::New();
    node->SetData(surface);
    m_RenderingTestHelper.AddNodeToStorage(node);

    auto *stepper = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetStepper();

    // The empty time step is entered from both of its neighbors.
    for (const unsigned int timeStep : { 0u, 1u, 2u, 1u })
    {
      stepper->SetPos(timeStep);

      CPPUNIT_ASSERT_EQUAL_MESSAGE("Time step " + std::to_string(timeStep),
                                   timeStep != 1,
                                   m_RenderingTestHelper.RendersAnything());
    }

    // A render that changes nothing about the surface or the slice, like
    // zooming, must not bring back the cut of the previous time step.
    m_RenderingTestHelper.GetVtkRenderer()->GetActiveCamera()->Zoom(1.5);
    CPPUNIT_ASSERT_MESSAGE("Time step 1 after zooming", !m_RenderingTestHelper.RendersAnything());
  }

  void RenderSliceBesideSurfaces_DrawsNothing()
  {
    // Like the polygon models of many small labels, of which a slice passes through few.
    for (const double z : { 0.0, 100.0 })
    {
      auto sphere = vtkSmartPointer<vtkSphereSource>::New();
      sphere->SetCenter(0.0, 0.0, z);
      sphere->SetRadius(10.0);
      sphere->Update();

      auto surface = mitk::Surface::New();
      surface->SetVtkPolyData(sphere->GetOutput());

      auto node = mitk::DataNode::New();
      node->SetData(surface);
      m_RenderingTestHelper.AddNodeToStorage(node);
    }

    mitk::Vector3D normal;
    normal[0] = 0.0;
    normal[1] = 0.0;
    normal[2] = 1.0;

    // A slice that misses both is entered from both of them.
    for (const double z : { 0.0, 50.0, 100.0, 50.0, 0.0 })
    {
      mitk::Point3D origin;
      origin[0] = 0.0;
      origin[1] = 0.0;
      origin[2] = z;
      m_RenderingTestHelper.ReorientSlices(origin, normal);

      CPPUNIT_ASSERT_EQUAL_MESSAGE("Slice at z = " + std::to_string(z),
                                   z != 50.0,
                                   m_RenderingTestHelper.RendersAnything());
    }
  }

  void RenderNormals_DrawsThemOnlyWhileEnabled()
  {
    auto sphere = vtkSmartPointer<vtkSphereSource>::New();
    sphere->SetRadius(10.0);
    sphere->Update();

    auto surface = mitk::Surface::New();
    surface->SetVtkPolyData(sphere->GetOutput());

    // The cut has the color of the background, so only the normals show.
    auto node = mitk::DataNode::New();
    node->SetData(surface);
    node->SetColor(0.0f, 0.0f, 0.0f);
    m_RenderingTestHelper.AddNodeToStorage(node);

    CPPUNIT_ASSERT_MESSAGE("Without normals", !m_RenderingTestHelper.RendersAnything());

    for (const std::string property : { "draw normals 2D", "invert normals" })
    {
      node->SetBoolProperty(property.c_str(), true);
      CPPUNIT_ASSERT_MESSAGE(property + " on", m_RenderingTestHelper.RendersAnything());

      node->SetBoolProperty(property.c_str(), false);
      CPPUNIT_ASSERT_MESSAGE(property + " off", !m_RenderingTestHelper.RendersAnything());
    }
  }

  void RenderNormalsOfScaledSurface_UsesWorldNormals()
  {
    auto sphere = vtkSmartPointer<vtkSphereSource>::New();
    sphere->SetRadius(10.0);
    sphere->SetThetaResolution(64);
    sphere->SetPhiResolution(64);
    sphere->Update();

    auto surface = mitk::Surface::New();
    surface->SetVtkPolyData(sphere->GetOutput());

    // In the world, the sphere becomes an ellipsoid that is three times as long along z.
    mitk::Vector3D spacing;
    spacing[0] = 1.0;
    spacing[1] = 1.0;
    spacing[2] = 3.0;
    surface->GetGeometry()->SetSpacing(spacing);

    const float arrowLength = 10.0f;

    auto node = mitk::DataNode::New();
    node->SetData(surface);
    node->SetBoolProperty("draw normals 2D", true);
    node->SetFloatProperty("front normal length (px)", arrowLength);
    m_RenderingTestHelper.AddNodeToStorage(node);

    // Off-center, as the normals of the central slice lie in the slice for any scaling.
    mitk::Point3D origin;
    origin[0] = 0.0;
    origin[1] = 0.0;
    origin[2] = 15.0;

    mitk::Vector3D normal;
    normal[0] = 0.0;
    normal[1] = 0.0;
    normal[2] = 1.0;

    m_RenderingTestHelper.ReorientSlices(origin, normal);
    m_RenderingTestHelper.Render();

    auto *mapper = dynamic_cast<mitk::VtkMapper *>(node->GetMapper(mitk::BaseRenderer::Standard2D));
    CPPUNIT_ASSERT(mapper != nullptr);

    auto *renderer = mitk::BaseRenderer::GetInstance(m_RenderingTestHelper.GetVtkRenderWindow());
    const double *bounds = mapper->GetVtkProp(renderer)->GetBounds();
    CPPUNIT_ASSERT(bounds != nullptr);

    // The ellipsoid is a level set of x^2 + y^2 + (z/3)^2, so its normals are along
    // (x, y, z/9). The slice cuts it in a circle with a squared radius of 100 - (15/3)^2.
    const double normalZ = (origin[2] / 9.0) / std::sqrt(75.0 + std::pow(origin[2] / 9.0, 2));
    const double arrowTipZ = origin[2] + arrowLength * normalZ;

    // Arrows along the normals of the sphere, scaled like its points, would reach z = 30.
    // The tolerance covers the head of an arrow, which is wider than its tip.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(arrowTipZ, bounds[5], 0.2);
  }
};
MITK_TEST_SUITE_REGISTRATION(mitkSurfaceVtkMapper2D)
