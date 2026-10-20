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
#include <mitkProportionalTimeGeometry.h>
#include <mitkRegistrationTimeSelection.h>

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
  MITK_TEST(MaskStep_CoversStartOfImageStep);
  MITK_TEST(MaskStep_StaticImageUsesTimePoint);
  MITK_TEST(MaskStep_StaticMask);
  MITK_TEST(MaskStep_NoDataAtStartOfImageStep);
  MITK_TEST(MaskStep_ImageStepOutOfRange);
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
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Static, *m_Static, std::nullopt, std::nullopt, 12345.0, -50.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Target);
  }

  void TimePoint_SelectsCoveringStep()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Static, std::nullopt, std::nullopt, 150.0, 0.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Target);
  }

  void SelectedTimePoint_UsedWithoutTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Static, *m_Dynamic, std::nullopt, std::nullopt, std::nullopt, 250.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(2), steps.m_Target);
  }

  void ExplicitStep_WinsOverTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Dynamic, 2, std::nullopt, 50.0, 250.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(2), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), steps.m_Target);
  }

  void ExplicitSteps_BothWithoutTimePoint()
  {
    const auto steps = mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Dynamic, 2, 1, std::nullopt, 0.0);

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(2), steps.m_Moving);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), steps.m_Target);
  }

  void TimePointWithBothSteps_Ambiguous()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Dynamic, 2, 1, 50.0, 0.0),
                         mitk::AmbiguousTimeSelectionException);
  }

  void ExplicitStep_OutOfRange()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Static, 3, std::nullopt, std::nullopt, 0.0),
                         mitk::InvalidTimeStepException);
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Static, std::nullopt, 1, std::nullopt, 0.0),
                         mitk::InvalidTimeStepException);
  }

  void NoDataAtTimePoint()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Dynamic, *m_Static, std::nullopt, std::nullopt, 300.0, 0.0),
                         mitk::NoDataAtTimePointException);
    CPPUNIT_ASSERT_THROW(mitk::SelectRegistrationTimeSteps(*m_Static, *m_Dynamic, std::nullopt, std::nullopt, std::nullopt, -1.0),
                         mitk::NoDataAtTimePointException);
  }

  void MaskStep_CoversStartOfImageStep()
  {
    // Image steps start at 0, 100 and 200 ms; mask steps cover [0, 150) and [150, 300).
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(*m_Dynamic, 0, *m_Mask, 280.0));
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(*m_Dynamic, 1, *m_Mask, 180.0));
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), mitk::SelectMaskTimeStep(*m_Dynamic, 2, *m_Mask, 0.0));
  }

  void MaskStep_StaticImageUsesTimePoint()
  {
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(*m_Static, 0, *m_Mask, 100.0));
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), mitk::SelectMaskTimeStep(*m_Static, 0, *m_Mask, 200.0));
  }

  void MaskStep_StaticMask()
  {
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), mitk::SelectMaskTimeStep(*m_Dynamic, 2, *m_Static, 0.0));
  }

  void MaskStep_NoDataAtStartOfImageStep()
  {
    const auto shortMask = CreateImage(1, 0.0, 100.0);

    CPPUNIT_ASSERT_THROW(mitk::SelectMaskTimeStep(*m_Dynamic, 2, *shortMask, 50.0), mitk::NoDataAtTimePointException);
  }

  void MaskStep_ImageStepOutOfRange()
  {
    CPPUNIT_ASSERT_THROW(mitk::SelectMaskTimeStep(*m_Dynamic, 3, *m_Mask, 0.0), mitk::InvalidTimeStepException);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationTimeSelection)
