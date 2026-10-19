/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackQuality.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

/** The quality levels mean what they mean in the napari plugin. */
class mitkLongiTrackQualityTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackQualityTestSuite);
  MITK_TEST(LevelsMatchTheNapariPlugin);
  MITK_TEST(NamesRoundTrip);
  CPPUNIT_TEST_SUITE_END();

public:
  void LevelsMatchTheNapariPlugin()
  {
    using mitk::LongiTrack::Quality;

    CPPUNIT_ASSERT(!mitk::LongiTrack::GetRefinementSteps(Quality::Fastest).has_value());
    CPPUNIT_ASSERT(!mitk::LongiTrack::UsesTestTimeAugmentation(Quality::Fastest));
    CPPUNIT_ASSERT(!mitk::LongiTrack::GetRefinementSteps(Quality::Fast).has_value());
    CPPUNIT_ASSERT(mitk::LongiTrack::UsesTestTimeAugmentation(Quality::Fast));
    CPPUNIT_ASSERT_EQUAL(10u, mitk::LongiTrack::GetRefinementSteps(Quality::Balanced).value());
    CPPUNIT_ASSERT_EQUAL(25u, mitk::LongiTrack::GetRefinementSteps(Quality::Detailed).value());
    CPPUNIT_ASSERT_EQUAL(50u, mitk::LongiTrack::GetRefinementSteps(Quality::Best).value());
    CPPUNIT_ASSERT(mitk::LongiTrack::UsesTestTimeAugmentation(Quality::Best));
  }

  void NamesRoundTrip()
  {
    CPPUNIT_ASSERT_EQUAL(std::size_t(5), mitk::LongiTrack::GetQualities().size());

    for (const auto quality : mitk::LongiTrack::GetQualities())
      CPPUNIT_ASSERT(quality == mitk::LongiTrack::QualityFromString(mitk::LongiTrack::ToString(quality)));

    CPPUNIT_ASSERT_EQUAL(std::string("Balanced"), mitk::LongiTrack::ToString(mitk::LongiTrack::Quality::Balanced));
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::QualityFromString("Medium"), mitk::LongiTrack::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackQuality)
