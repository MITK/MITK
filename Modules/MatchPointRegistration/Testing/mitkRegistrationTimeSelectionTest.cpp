/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkImage.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkImagePixelWriteAccessor.h>
#include <mitkPointSet.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkRegistrationTimeSelection.h>
#include <mitkSurface.h>

class mitkRegistrationTimeSelectionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationTimeSelectionTestSuite);
  MITK_TEST(StaticData_StepZeroAtAnyTimePoint);
  MITK_TEST(TimePoint_SelectsCoveringStep);
  MITK_TEST(SelectedTimePoint_UsedWithoutTimePoint);
  MITK_TEST(ExplicitStep_WinsOverTimePoint);
  MITK_TEST(ExplicitSteps_BothWithoutTimePoint);
  MITK_TEST(TimePointWithBothSteps_Ambiguous);
  MITK_TEST(ExplicitStep_OutOfRange);
  MITK_TEST(NoDataAtTimePoint);
  MITK_TEST(PointSet_NoDataAfterItsTimeStep);
  MITK_TEST(MaskStep_CoversStartOfImageStep);
  MITK_TEST(MaskStep_StaticImageUsesTimePoint);
  MITK_TEST(MaskStep_StaticMask);
  MITK_TEST(MaskStep_NoDataAtStartOfImageStep);
  MITK_TEST(MaskStep_ImageStepOutOfRange);
  MITK_TEST(StepData_StaticImageAsItIs);
  MITK_TEST(StepData_VolumeOfImageStep);
  MITK_TEST(StepData_SingleStep4DImageAsVolume);
  MITK_TEST(StepData_StaticPointSetAsItIs);
  MITK_TEST(StepData_PointsOfPointSetStep);
  MITK_TEST(StepData_StepOutOfRange);
  MITK_TEST(StepData_OtherDataRefused);
  CPPUNIT_TEST_SUITE_END();

  mitk::Image::Pointer m_Static;
  mitk::Image::Pointer m_Dynamic;
  mitk::Image::Pointer m_Mask;

  /** Image of 2x2x2 voxels; with a step duration, its steps cover [first + i * duration, first + (i+1) * duration). */
  static mitk::Image::Pointer CreateImage(unsigned int timeSteps, double firstTimePoint = 0.0, double stepDuration = 0.0)
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[4] = { 2, 2, 2, timeSteps };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), timeSteps > 1 ? 4 : 3, dimensions);

    if (stepDuration > 0.0)
    {
      auto timeGeometry = mitk::ProportionalTimeGeometry::New();
      timeGeometry->Initialize(image->GetGeometry(), timeSteps);
      timeGeometry->SetFirstTimePoint(firstTimePoint);
      timeGeometry->SetStepDuration(stepDuration);
      image->SetTimeGeometry(timeGeometry);
    }

    return image;
  }

  static mitk::Point3D MakePoint(double x)
  {
    mitk::Point3D point;
    mitk::FillVector3D(point, x, 2.0 * x, 3.0 * x);
    return point;
  }

public:
  void setUp() override
  {
    m_Static = CreateImage(1);
    m_Dynamic = CreateImage(3, 0.0, 100.0);
    m_Mask = CreateImage(2, 0.0, 150.0);
  }

  void tearDown() override
  {
    m_Static = nullptr;
    m_Dynamic = nullptr;
    m_Mask = nullptr;
  }

  void StaticData_StepZeroAtAnyTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Static->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
      std::nullopt, std::nullopt, 12345.0, -50.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Target);
  }

  void TimePoint_SelectsCoveringStep()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
      std::nullopt, std::nullopt, 150.0, 0.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Target);
  }

  void SelectedTimePoint_UsedWithoutTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Static->GetTimeGeometry(), *m_Dynamic->GetTimeGeometry(),
      std::nullopt, std::nullopt, std::nullopt, 250.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(2), steps.m_Target);
  }

  void ExplicitStep_WinsOverTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Dynamic->GetTimeGeometry(),
      2, std::nullopt, 50.0, 250.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(2), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Target);
  }

  void ExplicitSteps_BothWithoutTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Dynamic->GetTimeGeometry(),
      2, 1, std::nullopt, 0.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(2), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), steps.m_Target);
  }

  void TimePointWithBothSteps_Ambiguous()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Dynamic->GetTimeGeometry(),
                           2, 1, 50.0, 0.0),
                         mitk::AmbiguousTimeSelectionException);
  }

  void ExplicitStep_OutOfRange()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
                           3, std::nullopt, std::nullopt, 0.0),
                         mitk::InvalidTimeStepException);
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
                           std::nullopt, 1, std::nullopt, 0.0),
                         mitk::InvalidTimeStepException);
  }

  void NoDataAtTimePoint()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
                           std::nullopt, std::nullopt, 300.0, 0.0),
                         mitk::NoDataAtTimePointException);
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Static->GetTimeGeometry(), *m_Dynamic->GetTimeGeometry(),
                           std::nullopt, std::nullopt, std::nullopt, -1.0),
                         mitk::NoDataAtTimePointException);
  }

  void PointSet_NoDataAfterItsTimeStep()
  {
    // Point sets get time steps of 1 ms from 0 ms, as the views show them, so a point set with one time step has no
    // data at later time points.
    auto pointSet = mitk::PointSet::New();
    pointSet->InsertPoint(0, MakePoint(1.0));

    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*pointSet->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
                           std::nullopt, std::nullopt, std::nullopt, 150.0),
                         mitk::NoDataAtTimePointException);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0),
                         mitk::SelectRegistrationTimeSteps(*pointSet->GetTimeGeometry(), *m_Static->GetTimeGeometry(),
                           0, std::nullopt, std::nullopt, 150.0).m_Moving);
  }

  void MaskStep_CoversStartOfImageStep()
  {
    const auto& image = *m_Dynamic->GetTimeGeometry();
    const auto& mask = *m_Mask->GetTimeGeometry();

    // Image steps start at 0, 100 and 200 ms; mask steps cover [0, 150) and [150, 300).
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(image, 0, mask, 280.0));
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(image, 1, mask, 180.0));
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), mitk::SelectMaskTimeStep(image, 2, mask, 0.0));
  }

  void MaskStep_StaticImageUsesTimePoint()
  {
    const auto& image = *m_Static->GetTimeGeometry();
    const auto& mask = *m_Mask->GetTimeGeometry();

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(image, 0, mask, 100.0));
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), mitk::SelectMaskTimeStep(image, 0, mask, 200.0));
  }

  void MaskStep_StaticMask()
  {
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0),
                         mitk::SelectMaskTimeStep(*m_Dynamic->GetTimeGeometry(), 2, *m_Static->GetTimeGeometry(), 0.0));
  }

  void MaskStep_NoDataAtStartOfImageStep()
  {
    const auto shortMask = CreateImage(1, 0.0, 100.0);

    CPPUNIT_ASSERT_THROW(mitk::SelectMaskTimeStep(*m_Dynamic->GetTimeGeometry(), 2, *shortMask->GetTimeGeometry(), 50.0),
                         mitk::NoDataAtTimePointException);
  }

  void MaskStep_ImageStepOutOfRange()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectMaskTimeStep(*m_Dynamic->GetTimeGeometry(), 3, *m_Mask->GetTimeGeometry(), 0.0),
                         mitk::InvalidTimeStepException);
  }

  void StepData_StaticImageAsItIs()
  {
    const auto data = mitk::SelectRegistrationTimeStepData(*m_Static, 0);

    CPPUNIT_ASSERT(data.GetPointer() == m_Static.GetPointer());
  }

  void StepData_VolumeOfImageStep()
  {
    for (unsigned int step = 0; step < 3; ++step)
    {
      mitk::ImagePixelWriteAccessor<unsigned char, 3> accessor(m_Dynamic, m_Dynamic->GetVolumeData(step));
      accessor.SetPixelByIndex({ { 1, 0, 0 } }, static_cast<unsigned char>(10 + step));
    }

    const auto data = mitk::SelectRegistrationTimeStepData(*m_Dynamic, 1);
    const auto* volume = dynamic_cast<const mitk::Image*>(data.GetPointer());

    CPPUNIT_ASSERT(nullptr != volume);
    CPPUNIT_ASSERT_EQUAL(3u, volume->GetDimension());
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), volume->GetTimeSteps());

    mitk::ImagePixelReadAccessor<unsigned char, 3> accessor(volume);
    CPPUNIT_ASSERT_EQUAL(static_cast<unsigned char>(11), accessor.GetPixelByIndex({ { 1, 0, 0 } }));
  }

  void StepData_SingleStep4DImageAsVolume()
  {
    // A 4D image with one time step keeps dimension 4, which the registration algorithms do not take.
    auto image = mitk::Image::New();
    unsigned int dimensions[4] = { 2, 2, 2, 1 };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 4, dimensions);

    {
      mitk::ImagePixelWriteAccessor<unsigned char, 3> accessor(image, image->GetVolumeData(0));
      accessor.SetPixelByIndex({ { 1, 0, 0 } }, static_cast<unsigned char>(17));
    }

    const auto data = mitk::SelectRegistrationTimeStepData(*image, 0);
    const auto* volume = dynamic_cast<const mitk::Image*>(data.GetPointer());

    CPPUNIT_ASSERT(nullptr != volume);
    CPPUNIT_ASSERT_EQUAL(3u, volume->GetDimension());
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), volume->GetTimeSteps());

    mitk::ImagePixelReadAccessor<unsigned char, 3> accessor(volume);
    CPPUNIT_ASSERT_EQUAL(static_cast<unsigned char>(17), accessor.GetPixelByIndex({ { 1, 0, 0 } }));
  }

  void StepData_StaticPointSetAsItIs()
  {
    auto pointSet = mitk::PointSet::New();
    pointSet->InsertPoint(0, MakePoint(1.0));

    CPPUNIT_ASSERT(mitk::SelectRegistrationTimeStepData(*pointSet, 0).GetPointer() == pointSet.GetPointer());
  }

  void StepData_PointsOfPointSetStep()
  {
    auto pointSet = mitk::PointSet::New();
    pointSet->InsertPoint(0, MakePoint(1.0), 0);
    pointSet->InsertPoint(3, MakePoint(2.0), 1);
    pointSet->InsertPoint(4, MakePoint(3.0), 1);

    const auto data = mitk::SelectRegistrationTimeStepData(*pointSet, 1);
    const auto* step = dynamic_cast<const mitk::PointSet*>(data.GetPointer());

    CPPUNIT_ASSERT(nullptr != step);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), step->GetTimeSteps());
    CPPUNIT_ASSERT_EQUAL(2, step->GetSize(0));
    CPPUNIT_ASSERT(MakePoint(2.0) == step->GetPoint(3, 0));
    CPPUNIT_ASSERT(MakePoint(3.0) == step->GetPoint(4, 0));
  }

  void StepData_StepOutOfRange()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeStepData(*m_Dynamic, 3), mitk::InvalidTimeStepException);
  }

  void StepData_OtherDataRefused()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeStepData(*mitk::Surface::New(), 0), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationTimeSelection)
