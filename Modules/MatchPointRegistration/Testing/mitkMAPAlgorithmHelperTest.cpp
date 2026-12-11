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
  MITK_TEST(SetData_PointSetsWithIdGap);
  CPPUNIT_TEST_SUITE_END();

  using MAPPointSetType = ::map::core::continuous::Elements<3>::InternalPointSetType;
  using PointSetAlgorithmType = mitk::RigidClosedFormPointsDefaultRegistrationAlgorithm<MAPPointSetType>;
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

  void SetData_PointSetsWithIdGap()
  {
    // CreatePointSet() puts id 0 at the origin, where a padded gap would put its point.
    const double coordinates[4][3] = { { 1, 2, 3 }, { 11, 2, 3 }, { 1, 22, 3 }, { 1, 2, 33 } };
    auto moving = mitk::PointSet::New();

    for (int i = 0; i < 4; ++i)
    {
      mitk::Point3D point;
      mitk::FillVector3D(point, coordinates[i][0], coordinates[i][1], coordinates[i][2]);
      moving->InsertPoint(i, point);
    }

    moving->RemovePointIfExists(1);

    auto algorithm = PointSetAlgorithmType::New();
    mitk::MAPAlgorithmHelper(algorithm).SetData(moving, CreatePointSet());

    const auto movingSet = algorithm->getMovingPointSet();
    CPPUNIT_ASSERT(movingSet.IsNotNull());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The id gap gives no extra point", MAPPointSetType::PointIdentifier(3),
                                 movingSet->GetNumberOfPoints());

    const mitk::PointSet::PointIdentifier ids[3] = { 0, 2, 3 };

    for (MAPPointSetType::PointIdentifier position = 0; position < 3; ++position)
    {
      MAPPointSetType::PointType point;
      point.Fill(0.0);
      CPPUNIT_ASSERT(movingSet->GetPoint(position, &point));

      const mitk::Point3D expected = moving->GetPoint(ids[position]);
      CPPUNIT_ASSERT_MESSAGE("Position " + std::to_string(position) + " holds the point of id " +
                               std::to_string(ids[position]),
                             point.EuclideanDistanceTo(expected) < 1e-9);
    }
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPAlgorithmHelper)
