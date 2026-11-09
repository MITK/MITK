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

#include <itkRGBPixel.h>

class mitkMAPAlgorithmHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMAPAlgorithmHelperTestSuite);
  MITK_TEST(CheckData_PointSetsForPointSetAlgorithm);
  MITK_TEST(CheckData_PointSetsForImageAlgorithm);
  MITK_TEST(CheckData_ImagesForImageAlgorithm);
  MITK_TEST(CheckData_ImagesForPointSetAlgorithm);
  MITK_TEST(CheckData_2DImagesFor3DImageAlgorithm);
  MITK_TEST(CheckData_2DMovingFor3DImageAlgorithm);
  MITK_TEST(CheckData_RGBImagesForImageAlgorithm);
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

  static mitk::Image::Pointer CreateImage(unsigned int dimension = 3,
                                          const mitk::PixelType& pixelType = mitk::MakeScalarPixelType<float>())
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { 4, 4, 4 };
    image->Initialize(pixelType, dimension, dimensions);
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

  void CheckData_2DImagesFor3DImageAlgorithm()
  {
    const auto moving = CreateImage(2);
    const auto target = CreateImage(2);
    auto error = mitk::MAPAlgorithmHelper::CheckError::none;
    bool result = true;

    CPPUNIT_ASSERT_NO_THROW(result = Check(ImageAlgorithmType::New(), moving, target, error));
    CPPUNIT_ASSERT(!result);
    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmHelper::CheckError::wrongDimension, error);
  }

  void CheckData_2DMovingFor3DImageAlgorithm()
  {
    const auto moving = CreateImage(2);
    const auto target = CreateImage(3);
    auto error = mitk::MAPAlgorithmHelper::CheckError::none;
    bool result = true;

    CPPUNIT_ASSERT_NO_THROW(result = Check(ImageAlgorithmType::New(), moving, target, error));
    CPPUNIT_ASSERT(!result);
    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmHelper::CheckError::wrongDimension, error);
  }

  void CheckData_RGBImagesForImageAlgorithm()
  {
    const auto rgbPixelType = mitk::MakePixelType<itk::RGBPixel<unsigned char>, 3>(3);
    const auto moving = CreateImage(3, rgbPixelType);
    const auto target = CreateImage(3, rgbPixelType);
    auto error = mitk::MAPAlgorithmHelper::CheckError::none;
    bool result = true;

    CPPUNIT_ASSERT_NO_THROW(result = Check(ImageAlgorithmType::New(), moving, target, error));
    CPPUNIT_ASSERT(!result);
    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmHelper::CheckError::unsupportedDataType, error);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPAlgorithmHelper)
