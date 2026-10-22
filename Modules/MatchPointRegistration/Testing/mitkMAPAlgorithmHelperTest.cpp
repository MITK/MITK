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
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMultiModalRigidDefaultRegistrationAlgorithm.h>
#include <mitkPointSet.h>
#include <mitkRigidClosedFormPointsDefaultRegistrationAlgorithm.h>

#include <mapContinuousElements.h>
#include <mapDiscreteElements.h>

class mitkMAPAlgorithmHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMAPAlgorithmHelperTestSuite);
  MITK_TEST(CheckData_PointSetsForPointSetAlgorithm);
  MITK_TEST(CheckData_PointSetsForImageAlgorithm);
  MITK_TEST(CheckData_ImagesForImageAlgorithm);
  MITK_TEST(CheckData_ImagesForPointSetAlgorithm);
  CPPUNIT_TEST_SUITE_END();

  using PointSetAlgorithmType =
    mitk::RigidClosedFormPointsDefaultRegistrationAlgorithm<::map::core::continuous::Elements<3>::InternalPointSetType>;
  using ImageAlgorithmType =
    mitk::MultiModalRigidDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;

  static mitk::PointSet::Pointer CreatePointSet()
  {
    auto pointSet = mitk::PointSet::New();

    for (int i = 0; i < 4; ++i)
    {
      mitk::Point3D point;
      mitk::FillVector3D(point, i, 2 * i, i * i);
      pointSet->InsertPoint(i, point);
    }

    return pointSet;
  }

  static mitk::Image::Pointer CreateImage()
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { 4, 4, 4 };
    image->Initialize(mitk::MakeScalarPixelType<float>(), 3, dimensions);
    return image;
  }

  static bool Check(map::algorithm::RegistrationAlgorithmBase* algorithm, const mitk::BaseData* moving,
                    const mitk::BaseData* target, mitk::MAPAlgorithmHelper::CheckError::Type& error)
  {
    error = mitk::MAPAlgorithmHelper::CheckError::none;
    return mitk::MAPAlgorithmHelper(algorithm).CheckData(moving, target, error);
  }

public:
  void CheckData_PointSetsForPointSetAlgorithm()
  {
    auto error = mitk::MAPAlgorithmHelper::CheckError::unsupportedDataType;

    CPPUNIT_ASSERT(Check(PointSetAlgorithmType::New(), CreatePointSet(), CreatePointSet(), error));
    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmHelper::CheckError::none, error);
  }

  void CheckData_PointSetsForImageAlgorithm()
  {
    auto error = mitk::MAPAlgorithmHelper::CheckError::none;

    CPPUNIT_ASSERT(!Check(ImageAlgorithmType::New(), CreatePointSet(), CreatePointSet(), error));
    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmHelper::CheckError::unsupportedDataType, error);
  }

  void CheckData_ImagesForImageAlgorithm()
  {
    auto error = mitk::MAPAlgorithmHelper::CheckError::unsupportedDataType;

    CPPUNIT_ASSERT(Check(ImageAlgorithmType::New(), CreateImage(), CreateImage(), error));
    CPPUNIT_ASSERT(mitk::MAPAlgorithmHelper::CheckError::none == error ||
                   mitk::MAPAlgorithmHelper::CheckError::onlyByCasting == error);
  }

  void CheckData_ImagesForPointSetAlgorithm()
  {
    auto error = mitk::MAPAlgorithmHelper::CheckError::none;

    CPPUNIT_ASSERT(!Check(PointSetAlgorithmType::New(), CreateImage(), CreateImage(), error));
    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmHelper::CheckError::unsupportedDataType, error);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPAlgorithmHelper)
