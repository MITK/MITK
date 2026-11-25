/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMAPRegistrationWrapper.h>
#include <mitkPointSet.h>
#include <mitkRegVisHelper.h>
#include <mitkRegistrationWrapperMapper2D.h>
#include <mitkRenderingTestHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkPolyData.h>

#include <string>

class mitkRegistrationWrapperMapper2DTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationWrapperMapper2DTestSuite);
  MITK_TEST(FinePlaneGrid_IsBounded);
  MITK_TEST(CoarsePlaneGrid_IsDrawn);
  CPPUNIT_TEST_SUITE_END();

  /**
   * The number of grid points the 2D mapper draws for a field of view of 1 mm at the given spacing.
   * The scene is 200 mm wide, because the 2D mapper grids the renderer's whole plane.
   */
  static vtkIdType CountDrawnGridPoints(double spacing)
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));

    auto node = mitk::DataNode::New();
    node->SetData(wrapper);
    mitk::InitializeRegVisProperties(node);

    auto settings = mitk::GetRegVisSettings(node);
    settings.m_FieldOfView.m_Origin.Fill(0.0);
    settings.m_FieldOfView.m_Size.Fill(1.0);
    settings.m_FieldOfView.m_Spacing.Fill(spacing);
    mitk::SetRegVisSettings(node, settings);

    auto points = mitk::PointSet::New();
    mitk::Point3D corner;
    mitk::FillVector3D(corner, 0.0, 0.0, 0.0);
    points->InsertPoint(0, corner);
    mitk::FillVector3D(corner, 200.0, 200.0, 200.0);
    points->InsertPoint(1, corner);

    auto pointsNode = mitk::DataNode::New();
    pointsNode->SetData(points);

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(pointsNode);
    renderingHelper.AddNodeToStorage(node);

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper2D*>(node->GetMapper(mitk::BaseRenderer::Standard2D));
    CPPUNIT_ASSERT(nullptr != mapper);

    renderingHelper.Render();

    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    CPPUNIT_ASSERT_MESSAGE("Fixture: the plane spans the scene, not the field of view",
      renderer->GetCurrentWorldPlaneGeometry()->GetExtentInMM(0) > 150.0);

    auto* storage = mapper->m_LSH.GetLocalStorage(renderer);
    CPPUNIT_ASSERT_MESSAGE("The mapper generated its data", nullptr != storage->m_DeformedGridData);
    return storage->m_DeformedGridData->GetNumberOfPoints();
  }

public:
  void FinePlaneGrid_IsBounded()
  {
    // The settings check passes 6 x 6 x 6 points; the 200 mm plane would need about 1000 x 1000 x 2.
    const auto points = CountDrawnGridPoints(0.2);
    CPPUNIT_ASSERT_MESSAGE("The mapper drew " + std::to_string(points) + " grid points", points <= 1'000'000);
  }

  void CoarsePlaneGrid_IsDrawn()
  {
    CPPUNIT_ASSERT(CountDrawnGridPoints(2.0) > 0);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationWrapperMapper2D)
