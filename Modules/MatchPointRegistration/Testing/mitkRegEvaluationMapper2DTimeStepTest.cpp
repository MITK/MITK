/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkArbitraryTimeGeometry.h>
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

#include <vtkImageData.h>
#include <vtkPlaneSource.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderWindow.h>
#include <vtkSmartPointer.h>

#include <string>
#include <vector>

class mitkRegEvaluationMapper2DTimeStepTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegEvaluationMapper2DTimeStepTestSuite);
  MITK_TEST(StaticTarget_LaterTimePoint_KeepsEvaluationSlice);
  MITK_TEST(DynamicTargetInMilliseconds_ReslicesTargetTimeStep);
  MITK_TEST(RegistrationChangedInPlace_MapsNewTransform);
  MITK_TEST(ScrolledOutOfTarget_RegistrationChange_ShowsNoSlice);
  MITK_TEST(ScrolledOutOfTarget_PropertyChange_ShowsNoSlice);
  MITK_TEST(DynamicMoving_StaticTarget_ShowsMovingTimeStep);
  MITK_TEST(DynamicMoving_TimePointAfterItsRange_ShowsNoSlice);
  MITK_TEST(StaticMoving_DynamicTarget_ShowsMovingAtEveryStep);
  MITK_TEST(SingleTimeStep4DMoving_ShowsMovingVolume);
  MITK_TEST(SingleTimeStepMovingWithTimeBounds_AfterItsRange_ShowsNoSlice);
  CPPUNIT_TEST_SUITE_END();

  vtkSmartPointer<vtkRenderWindow> m_RenderWindow;
  mitk::VtkPropRenderer::Pointer m_Renderer;
  mitk::DataNode::Pointer m_TargetNode;
  mitk::DataNode::Pointer m_MovingNode;
  /** The mapper refers to its node without owning it. */
  mitk::DataNode::Pointer m_EvaluationNode;
  mitk::MAPRegistrationWrapper::Pointer m_Registration;
  mitk::RegEvaluationMapper2D::Pointer m_Mapper;

  /** The slices of the tests' world lie at z = 0 to 7. A target of four slices covers z = 0 to 3. */
  static constexpr double SliceInsideShortTarget = 1.0;
  static constexpr double SliceOutsideShortTarget = 6.0;

  /** By position, not by stepper index: the axial stepper counts from the top slice. */
  void SelectSlice(double z)
  {
    mitk::Point3D point;
    mitk::FillVector3D(point, 8.0, 8.0, z);
    m_Renderer->GetSliceNavigationController()->SelectSliceByPoint(point);
  }

  /** The largest value of the mapped moving slice; 0 once the moving image maps from outside. */
  double GetMappedSliceMaximum()
  {
    auto* localStorage = m_Mapper->GetLocalStorage(m_Renderer);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a mapped slice", localStorage->m_slicedMappedImage.IsNotNull());
    return localStorage->m_slicedMappedImage->GetVtkImageData()->GetScalarRange()[1];
  }

  /** Moves the registration in place far away, as a PATCH of its transform through REST does. */
  void ShiftRegistrationInPlace()
  {
    mitk::RigidTransformParameters parameters;
    parameters.m_Translation[0] = 1000.0;
    mitk::RigidRegistrationHelper::ReplaceTransform(*m_Registration, parameters, "mitkRegEvaluationMapper2DTimeStepTest");
  }

  static mitk::TimeNavigationController* GetTimeNavigationController()
  {
    return mitk::RenderingManager::GetInstance()->GetTimeNavigationController();
  }

  static void SelectGlobalTimeStep(unsigned int position)
  {
    GetTimeNavigationController()->GetStepper()->SetPos(position);
  }

  /** Four time steps of the given duration, for the world and the global time, over the space
   *  of the 16 x 16 x 8 images of the tests. */
  void SetUpTime(mitk::TimePointType stepDuration)
  {
    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8)->GetGeometry(), 4);
    timeGeometry->SetStepDuration(stepDuration);
    timeGeometry->Update();

    auto* sliceNavigationController = m_Renderer->GetSliceNavigationController();
    sliceNavigationController->SetInputWorldTimeGeometry(timeGeometry);
    sliceNavigationController->SetViewDirection(mitk::AnatomicalPlane::Axial);
    sliceNavigationController->Update();
    sliceNavigationController->GetStepper()->SetPos(4);

    auto* timeNavigationController = GetTimeNavigationController();
    timeNavigationController->SetInputWorldTimeGeometry(timeGeometry);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the time navigation takes the geometry",
                           timeGeometry.GetPointer() == timeNavigationController->GetInputWorldTimeGeometry());
    timeNavigationController->Update();
  }

  /** An image of the 16 x 16 x 8 grid of the tests, with one time step of duration 1 per value,
   *  filled with that value. A single value gives a static 3D image. */
  static mitk::Image::Pointer CreateConstantImage(const std::vector<unsigned char>& values)
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[4] = { 16, 16, 8, static_cast<unsigned int>(values.size()) };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), values.size() > 1 ? 4 : 3, dimensions);

    for (std::size_t t = 0; t < values.size(); ++t)
    {
      std::vector<unsigned char> volume(16 * 16 * 8, values[t]);
      image->SetVolume(volume.data(), static_cast<int>(t));
    }

    return image;
  }

  /** A static image of the 16 x 16 x 8 grid of the tests, filled with the value, whose single time step covers
   *  [0, 1) ms only, as the NRRD reader makes it from MITK's time metadata. Image::Initialize() replaces a time
   *  geometry of one step by one without bounds, so the geometry is set afterwards. */
  static mitk::Image::Pointer CreateConstantImageEndingAt1ms(unsigned char value)
  {
    auto image = CreateConstantImage({ value });

    auto timeGeometry = mitk::ArbitraryTimeGeometry::New();
    timeGeometry->ClearAllGeometries();
    timeGeometry->AppendNewTimeStepClone(image->GetGeometry(), 0.0, 1.0);
    timeGeometry->Update();
    image->SetTimeGeometry(timeGeometry);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: one time step", mitk::TimeStepType(1),
                                 image->GetTimeGeometry()->CountTimeSteps());
    CPPUNIT_ASSERT_MESSAGE("Fixture: no data at 1 ms", !image->GetTimeGeometry()->IsValidTimePoint(1.0));
    return image;
  }

  /** A mapper evaluating an identity registration of the moving image, a static random one by
   *  default, onto the given target. The first updates move time stamps of property lists
   *  lazily, which alone would let the next update regenerate, so it is updated twice. */
  void CreateUpdatedMapper(mitk::Image* target, mitk::Image* moving = nullptr)
  {
    m_TargetNode = mitk::DataNode::New();
    m_TargetNode->SetData(target);
    m_MovingNode = mitk::DataNode::New();

    if (nullptr != moving)
      m_MovingNode->SetData(moving);
    else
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
    m_Mapper->Update(m_Renderer);
    m_Mapper->Update(m_Renderer);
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
    m_Renderer = mitk::VtkPropRenderer::New("mitkRegEvaluationMapper2DTimeStepTest", m_RenderWindow);
  }

  void tearDown() override
  {
    // The time navigation is a process-wide singleton. Renderers and slice
    // navigations read its selected time point, which derives from the
    // stepper position; removing the input does not reset that position.
    GetTimeNavigationController()->SetInputWorldTimeGeometry(nullptr);
    SelectGlobalTimeStep(0);
    m_Mapper = nullptr;
    m_Registration = nullptr;
    m_EvaluationNode = nullptr;
    m_MovingNode = nullptr;
    m_TargetNode = nullptr;
    m_Renderer = nullptr;
    m_RenderWindow = nullptr;
  }

  void StaticTarget_LaterTimePoint_KeepsEvaluationSlice()
  {
    this->SetUpTime(1.0);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8));
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice at time step 0", this->ShowsEvaluationSlice());

    SelectGlobalTimeStep(1);
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("An evaluation slice of the static target at time point 1", this->ShowsEvaluationSlice());
  }

  void DynamicTargetInMilliseconds_ReslicesTargetTimeStep()
  {
    this->SetUpTime(1000.0);

    auto target = mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8, 4);
    auto* targetTimeGeometry = dynamic_cast<mitk::ProportionalTimeGeometry*>(target->GetTimeGeometry());
    CPPUNIT_ASSERT_MESSAGE("Fixture: a proportional target time geometry", nullptr != targetTimeGeometry);
    targetTimeGeometry->SetStepDuration(1000.0);
    targetTimeGeometry->Update();

    this->CreateUpdatedMapper(target);
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice at time step 0", this->ShowsEvaluationSlice());

    SelectGlobalTimeStep(1);
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("An evaluation slice at time point 1000", this->ShowsEvaluationSlice());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The target's time step resliced", mitk::TimeStepType(1),
                                 m_Mapper->GetLocalStorage(m_Renderer)->m_Reslicer->GetTimeStep());
  }

  void RegistrationChangedInPlace_MapsNewTransform()
  {
    this->SetUpTime(1.0);
    this->SelectSlice(SliceInsideShortTarget);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 4));
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice inside the target", this->ShowsEvaluationSlice());
    CPPUNIT_ASSERT_MESSAGE("Fixture: the moving image maps onto the slice", this->GetMappedSliceMaximum() > 0.0);

    this->ShiftRegistrationInPlace();
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The moving image maps from outside after the in-place change", 0.0,
                                 this->GetMappedSliceMaximum());
  }

  void ScrolledOutOfTarget_RegistrationChange_ShowsNoSlice()
  {
    this->SetUpTime(1.0);
    this->SelectSlice(SliceInsideShortTarget);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 4));
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice inside the target", this->ShowsEvaluationSlice());

    this->SelectSlice(SliceOutsideShortTarget);
    m_Mapper->Update(m_Renderer);
    CPPUNIT_ASSERT_MESSAGE("Fixture: no evaluation slice outside the target", !this->ShowsEvaluationSlice());

    this->ShiftRegistrationInPlace();
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice outside the target after the registration changed",
                           !this->ShowsEvaluationSlice());
  }

  void ScrolledOutOfTarget_PropertyChange_ShowsNoSlice()
  {
    this->SetUpTime(1.0);
    this->SelectSlice(SliceInsideShortTarget);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 4));
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice inside the target", this->ShowsEvaluationSlice());

    this->SelectSlice(SliceOutsideShortTarget);
    m_Mapper->Update(m_Renderer);
    CPPUNIT_ASSERT_MESSAGE("Fixture: no evaluation slice outside the target", !this->ShowsEvaluationSlice());

    m_EvaluationNode->SetFloatProperty("opacity", 0.5f);
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice outside the target after a property changed",
                           !this->ShowsEvaluationSlice());
  }

  void DynamicMoving_StaticTarget_ShowsMovingTimeStep()
  {
    this->SetUpTime(1.0);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8),
                              CreateConstantImage({ 10, 20, 30 }));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: step 0 of the moving image at time point 0", 10.0,
                                 this->GetMappedSliceMaximum());

    this->SelectGlobalTimeStep(1);
    m_Mapper->Update(m_Renderer);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Step 1 of the moving image at time point 1", 20.0, this->GetMappedSliceMaximum());

    this->SelectGlobalTimeStep(2);
    m_Mapper->Update(m_Renderer);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Step 2 of the moving image at time point 2", 30.0, this->GetMappedSliceMaximum());
  }

  void DynamicMoving_TimePointAfterItsRange_ShowsNoSlice()
  {
    this->SetUpTime(1.0);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8),
                              CreateConstantImage({ 10, 20, 30 }));
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice at time step 0", this->ShowsEvaluationSlice());

    this->SelectGlobalTimeStep(3);
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice after the time range of the moving image", !this->ShowsEvaluationSlice());
  }

  void StaticMoving_DynamicTarget_ShowsMovingAtEveryStep()
  {
    this->SetUpTime(1.0);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8, 4),
                              CreateConstantImage({ 10 }));

    for (unsigned int step = 0; step < 4; ++step)
    {
      this->SelectGlobalTimeStep(step);
      m_Mapper->Update(m_Renderer);

      const auto stepText = std::to_string(step);
      CPPUNIT_ASSERT_MESSAGE("An evaluation slice at time step " + stepText, this->ShowsEvaluationSlice());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The static moving image at time step " + stepText, 10.0,
                                   this->GetMappedSliceMaximum());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The target's time step resliced", mitk::TimeStepType(step),
                                   m_Mapper->GetLocalStorage(m_Renderer)->m_Reslicer->GetTimeStep());
    }
  }

  void SingleTimeStep4DMoving_ShowsMovingVolume()
  {
    this->SetUpTime(1.0);

    // As an NRRD file with a time axis of size 1 is read.
    auto moving = mitk::Image::New();
    const unsigned int dimensions[4] = { 16, 16, 8, 1 };
    moving->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 4, dimensions);
    std::vector<unsigned char> volume(16 * 16 * 8, 10);
    moving->SetVolume(volume.data(), 0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: image dimension 4 with one time step", 4u, moving->GetDimension());

    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8), moving);

    CPPUNIT_ASSERT_MESSAGE("An evaluation slice", this->ShowsEvaluationSlice());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The moving volume", 10.0, this->GetMappedSliceMaximum());
  }

  void SingleTimeStepMovingWithTimeBounds_AfterItsRange_ShowsNoSlice()
  {
    this->SetUpTime(1.0);
    this->CreateUpdatedMapper(mitk::ImageGenerator::GenerateRandomImage<unsigned char>(16, 16, 8, 4),
                              CreateConstantImageEndingAt1ms(10));
    CPPUNIT_ASSERT_MESSAGE("Fixture: an evaluation slice at time step 0", this->ShowsEvaluationSlice());

    this->SelectGlobalTimeStep(1);
    m_Mapper->Update(m_Renderer);

    CPPUNIT_ASSERT_MESSAGE("No evaluation slice after the time range of the moving image", !this->ShowsEvaluationSlice());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegEvaluationMapper2DTimeStep)
