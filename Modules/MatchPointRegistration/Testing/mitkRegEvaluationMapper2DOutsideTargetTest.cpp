/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkImageGenerator.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkRegEvaluationMapper2D.h>
#include <mitkRegEvaluationObject.h>
#include <mitkRenderingManager.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkSliceNavigationController.h>
#include <mitkTimeNavigationController.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkPlaneSource.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderWindow.h>
#include <vtkSmartPointer.h>

/**
 * A 2D window whose plane has never crossed the evaluation's target. Kept apart from
 * mitkRegEvaluationMapper2DTimeStepTest: a mapper that uses the slice it never made fails with an
 * access violation, which in a shared suite would hide the results of the other cases.
 */
class mitkRegEvaluationMapper2DOutsideTargetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegEvaluationMapper2DOutsideTargetTestSuite);
  MITK_TEST(PlaneNeverCrossedTarget_RegistrationChange_ShowsNoSlice);
  CPPUNIT_TEST_SUITE_END();

  vtkSmartPointer<vtkRenderWindow> m_RenderWindow;
  mitk::VtkPropRenderer::Pointer m_Renderer;
  /** The evaluation object and the mapper refer to their nodes without owning them. */
  mitk::DataNode::Pointer m_TargetNode;
  mitk::DataNode::Pointer m_MovingNode;
  mitk::DataNode::Pointer m_EvaluationNode;
  mitk::MAPRegistrationWrapper::Pointer m_Registration;
  mitk::RegEvaluationMapper2D::Pointer m_Mapper;

  bool ShowsEvaluationSlice()
  {
    auto* localStorage = m_Mapper->GetLocalStorage(m_Renderer);
    return nullptr != localStorage->m_EvaluationImage &&
           localStorage->m_Plane.GetPointer() == localStorage->m_Mapper->GetInputAlgorithm();
  }

public:
  void setUp() override
  {
    m_RenderWindow = vtkSmartPointer<vtkRenderWindow>::New();
    m_Renderer = mitk::VtkPropRenderer::New("mitkRegEvaluationMapper2DOutsideTargetTest", m_RenderWindow);

    // A world of 16 x 16 x 8 slices at z = 0 to 7, shown at z = 6.
    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8)->GetGeometry(), 1);
    timeGeometry->Update();

    auto* sliceNavigationController = m_Renderer->GetSliceNavigationController();
    sliceNavigationController->SetInputWorldTimeGeometry(timeGeometry);
    sliceNavigationController->SetViewDirection(mitk::AnatomicalPlane::Axial);
    sliceNavigationController->Update();

    // By position, not by stepper index: the axial stepper counts from the top slice.
    mitk::Point3D outsideTarget;
    mitk::FillVector3D(outsideTarget, 8.0, 8.0, 6.0);
    sliceNavigationController->SelectSliceByPoint(outsideTarget);

    // A target of four slices, z = 0 to 3.
    m_TargetNode = mitk::DataNode::New();
    m_TargetNode->SetData(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 4));
    m_MovingNode = mitk::DataNode::New();
    m_MovingNode->SetData(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8));
    m_Registration = mitk::GenerateIdentityRegistration3D();

    auto evaluationObject = mitk::RegEvaluationObject::New();
    evaluationObject->SetRegistration(m_Registration);
    evaluationObject->SetTargetNode(m_TargetNode);
    evaluationObject->SetMovingNode(m_MovingNode);

    m_EvaluationNode = mitk::DataNode::New();
    m_EvaluationNode->SetData(evaluationObject);
    mitk::RegEvaluationMapper2D::SetDefaultProperties(m_EvaluationNode);

    m_Mapper = mitk::RegEvaluationMapper2D::New();
    m_Mapper->SetDataNode(m_EvaluationNode);
  }

  void tearDown() override
  {
    m_Mapper = nullptr;
    m_Registration = nullptr;
    m_EvaluationNode = nullptr;
    m_MovingNode = nullptr;
    m_TargetNode = nullptr;
    m_Renderer = nullptr;
    m_RenderWindow = nullptr;
  }

  void PlaneNeverCrossedTarget_RegistrationChange_ShowsNoSlice()
  {
    m_Mapper->Update(m_Renderer);
    CPPUNIT_ASSERT_MESSAGE("Fixture: no evaluation slice outside the target", !this->ShowsEvaluationSlice());

    // As a PATCH of the registration's transform through REST does.
    mitk::RigidTransformParameters parameters;
    parameters.m_Translation[0] = 10.0;
    mitk::RigidRegistrationHelper::ReplaceTransform(*m_Registration, parameters, "mitkRegEvaluationMapper2DOutsideTargetTest");
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice outside the target after the registration changed",
                           !this->ShowsEvaluationSlice());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegEvaluationMapper2DOutsideTarget)
