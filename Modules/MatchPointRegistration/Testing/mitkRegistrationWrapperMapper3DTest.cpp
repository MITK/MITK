/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMAPRegistrationWrapper.h>
#include <mitkRegVisHelper.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkRegistrationWrapperMapper3D.h>
#include <mitkRenderingTestHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkVectorProperty.h>

#include <vtkPolyData.h>

#include <cmath>
#include <string>

class mitkRegistrationWrapperMapper3DTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationWrapperMapper3DTestSuite);
  MITK_TEST(InPlaceTransformChange_RegeneratesGrid);
  MITK_TEST(FieldOfViewWrittenAsProperties_IsBounded);
  MITK_TEST(GridFrequencyZeroWrittenAsProperty_IsNotDrawn);
  CPPUNIT_TEST_SUITE_END();

public:
  void FieldOfViewWrittenAsProperties_IsBounded()
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));

    auto node = mitk::DataNode::New();
    node->SetData(wrapper);
    mitk::InitializeRegVisProperties(node);
    mitk::SetRegVisSettings(node, mitk::GetRegVisSettings(node));

    // Written as properties, as generic property clients do, the field of view skips the settings
    // check: 121 x 121 x 121 points.
    node->SetProperty(mitk::nodeProp_RegVisFOVSize, mitk::Vector3DProperty::New(mitk::Vector3D(60.0)));
    node->SetProperty(mitk::nodeProp_RegVisFOVSpacing, mitk::Vector3DProperty::New(mitk::Vector3D(0.5)));

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(node);
    renderingHelper.SetMapperIDToRender3D();

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper3D*>(node->GetMapper(mitk::BaseRenderer::Standard3D));
    CPPUNIT_ASSERT(nullptr != mapper);

    renderingHelper.Render();

    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    auto* storage = mapper->m_LSH.GetLocalStorage(renderer);
    CPPUNIT_ASSERT_MESSAGE("The mapper generated its data", nullptr != storage->m_DeformedGridData);

    const auto points = storage->m_DeformedGridData->GetNumberOfPoints();
    CPPUNIT_ASSERT_MESSAGE("The mapper drew " + std::to_string(points) + " grid points", points <= 1'000'000);
  }

  void GridFrequencyZeroWrittenAsProperty_IsNotDrawn()
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));

    auto node = mitk::DataNode::New();
    node->SetData(wrapper);
    mitk::InitializeRegVisProperties(node);
    mitk::SetRegVisSettings(node, mitk::GetRegVisSettings(node));

    // Written as a property, as generic property clients do, the frequency skips the settings check.
    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, 0);

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(node);
    renderingHelper.SetMapperIDToRender3D();

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper3D*>(node->GetMapper(mitk::BaseRenderer::Standard3D));
    CPPUNIT_ASSERT(nullptr != mapper);

    renderingHelper.Render();

    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    auto* storage = mapper->m_LSH.GetLocalStorage(renderer);
    CPPUNIT_ASSERT_MESSAGE("The mapper generated its data", nullptr != storage->m_DeformedGridData);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("No grid is drawn", vtkIdType(0), storage->m_DeformedGridData->GetNumberOfPoints());
  }

  void InPlaceTransformChange_RegeneratesGrid()
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));

    auto node = mitk::DataNode::New();
    node->SetData(wrapper);
    mitk::InitializeRegVisProperties(node);

    // As the visualizer view does: setting the visualization makes the drawn grid the registration's
    // geometry. Without it the registration has no time step, and no mapper draws it.
    mitk::SetRegVisSettings(node, mitk::GetRegVisSettings(node));

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(node);
    renderingHelper.SetMapperIDToRender3D();

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper3D*>(node->GetMapper(mitk::BaseRenderer::Standard3D));
    CPPUNIT_ASSERT(nullptr != mapper);

    renderingHelper.Render();

    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    auto* storage = mapper->m_LSH.GetLocalStorage(renderer);
    CPPUNIT_ASSERT(nullptr != storage->m_DeformedGridData);
    CPPUNIT_ASSERT(storage->m_DeformedGridData->GetNumberOfPoints() > 0);

    double before[3];
    storage->m_DeformedGridData->GetPoint(0, before);

    mitk::RigidTransformParameters moved;
    mitk::FillVector3D(moved.m_Translation, 10.0, 0.0, 0.0);
    mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, moved, "org.mitk::manual_registration");

    renderingHelper.Render();

    CPPUNIT_ASSERT(nullptr != storage->m_DeformedGridData);
    CPPUNIT_ASSERT(storage->m_DeformedGridData->GetNumberOfPoints() > 0);

    double after[3];
    storage->m_DeformedGridData->GetPoint(0, after);

    const double distance = std::sqrt(
      (after[0] - before[0]) * (after[0] - before[0]) +
      (after[1] - before[1]) * (after[1] - before[1]) +
      (after[2] - before[2]) * (after[2] - before[2]));

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The grid shows the transform before the change", 10.0, distance, 1e-6);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationWrapperMapper3D)
