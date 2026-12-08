/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkImageGenerator.h>
#include <mitkLog.h>
#include <mitkLogBackendBase.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkRegEvaluationMapper2D.h>
#include <mitkRegEvaluationObject.h>
#include <mitkSliceNavigationController.h>
#include <mitkVtkPropRenderer.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkPlaneSource.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderWindow.h>
#include <vtkSmartPointer.h>

#include <string>

namespace
{
  /** Counts the warnings that name a node while registered. */
  class NodeWarningCounter : public mitk::LogBackendBase
  {
  public:
    explicit NodeWarningCounter(const std::string& nodeName) : m_NodeName(nodeName) {}

    void ProcessMessage(const mitk::LogMessage& message) override
    {
      if (mitk::LogLevel::Warn == message.Level && std::string::npos != message.Message.find(m_NodeName))
        ++m_Count;
    }

    OutputType GetOutputType() const override { return OutputType::Other; }

    unsigned int GetCount() const { return m_Count; }

  private:
    std::string m_NodeName;
    unsigned int m_Count = 0;
  };
}

/**
 * An evaluation whose moving image the 3D registration cannot map, inside the target. Kept apart
 * from mitkRegEvaluationMapper2DTimeStepTest: an update that throws would leave the shared
 * fixture in an unknown state.
 */
class mitkRegEvaluationMapper2DMappingErrorTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegEvaluationMapper2DMappingErrorTestSuite);
  MITK_TEST(UnmappableMoving_Update_ShowsNoSliceAndWarns);
  MITK_TEST(UnmappableMoving_NextSlice_DoesNotWarnAgain);
  CPPUNIT_TEST_SUITE_END();

  vtkSmartPointer<vtkRenderWindow> m_RenderWindow;
  mitk::VtkPropRenderer::Pointer m_Renderer;
  mitk::DataNode::Pointer m_TargetNode;
  mitk::DataNode::Pointer m_MovingNode;
  /** The mapper refers to its node without owning it. */
  mitk::DataNode::Pointer m_EvaluationNode;
  mitk::RegEvaluationMapper2D::Pointer m_Mapper;

  /** By position, not by stepper index: the axial stepper counts from the top slice. */
  void SelectSlice(double z)
  {
    mitk::Point3D point;
    mitk::FillVector3D(point, 8.0, 8.0, z);
    m_Renderer->GetSliceNavigationController()->SelectSliceByPoint(point);
  }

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
    m_Renderer = mitk::VtkPropRenderer::New("mitkRegEvaluationMapper2DMappingErrorTest", m_RenderWindow);

    // A world of 16 x 16 x 8 slices at z = 0 to 7, shown at z = 1.
    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8)->GetGeometry(), 1);
    timeGeometry->Update();

    auto* sliceNavigationController = m_Renderer->GetSliceNavigationController();
    sliceNavigationController->SetInputWorldTimeGeometry(timeGeometry);
    sliceNavigationController->SetViewDirection(mitk::AnatomicalPlane::Axial);
    sliceNavigationController->Update();
    this->SelectSlice(1.0);

    // A target of four slices, z = 0 to 3.
    m_TargetNode = mitk::DataNode::New();
    m_TargetNode->SetData(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 4));

    auto moving = mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: a 2D moving image, which a 3D registration does not map", 2u,
                                 moving->GetDimension());
    m_MovingNode = mitk::DataNode::New();
    m_MovingNode->SetData(moving);

    auto evaluationObject = mitk::RegEvaluationObject::New();
    evaluationObject->SetRegistration(mitk::GenerateIdentityRegistration3D());
    evaluationObject->SetTargetNode(m_TargetNode);
    evaluationObject->SetMovingNode(m_MovingNode);

    m_EvaluationNode = mitk::DataNode::New();
    m_EvaluationNode->SetData(evaluationObject);
    m_EvaluationNode->SetName("Unmappable evaluation");
    mitk::RegEvaluationMapper2D::SetDefaultProperties(m_EvaluationNode);

    m_Mapper = mitk::RegEvaluationMapper2D::New();
    m_Mapper->SetDataNode(m_EvaluationNode);
  }

  void tearDown() override
  {
    m_Mapper = nullptr;
    m_EvaluationNode = nullptr;
    m_MovingNode = nullptr;
    m_TargetNode = nullptr;
    m_Renderer = nullptr;
    m_RenderWindow = nullptr;
  }

  void UnmappableMoving_Update_ShowsNoSliceAndWarns()
  {
    NodeWarningCounter warnings(m_EvaluationNode->GetName());
    mitk::RegisterBackend(&warnings);
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("A render does not throw", m_Mapper->Update(m_Renderer));
    mitk::UnregisterBackend(&warnings);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice", !this->ShowsEvaluationSlice());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("One warning names the evaluation", 1u, warnings.GetCount());
  }

  void UnmappableMoving_NextSlice_DoesNotWarnAgain()
  {
    NodeWarningCounter warnings(m_EvaluationNode->GetName());
    mitk::RegisterBackend(&warnings);
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("A render does not throw", m_Mapper->Update(m_Renderer));

    this->SelectSlice(2.0);
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("The next render does not throw", m_Mapper->Update(m_Renderer));
    mitk::UnregisterBackend(&warnings);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice", !this->ShowsEvaluationSlice());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The window warns once", 1u, warnings.GetCount());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegEvaluationMapper2DMappingError)
