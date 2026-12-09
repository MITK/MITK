/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkTestingMacros.h"
#include "mitkTestFixture.h"

#include "mitkTimeFramesRegistrationHelper.h"

#include <mitkImagePixelWriteAccessor.h>
#include <mitkImageReadAccessor.h>
#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMultiModalRigidDefaultRegistrationAlgorithm.h>
#include <mitkProperties.h>

#include <mapDiscreteElements.h>
#include <mapMaskedRegistrationAlgorithmInterface.h>

#include <cmath>

namespace
{
  using RigidAlgorithmType =
    mitk::MultiModalRigidDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;
  using MaskedInterface = ::map::algorithm::facet::MaskedRegistrationAlgorithmInterface<3, 3>;

  constexpr unsigned int BlobImageSize = 32;

  /** A Gaussian blob, so that the registration of two frames has something to optimize. */
  mitk::Image::Pointer CreateBlobImage(double centerX)
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { BlobImageSize, BlobImageSize, BlobImageSize };
    image->Initialize(mitk::MakeScalarPixelType<float>(), 3, dimensions);

    mitk::ImagePixelWriteAccessor<float, 3> accessor(image);

    for (unsigned int z = 0; z < BlobImageSize; ++z)
    {
      for (unsigned int y = 0; y < BlobImageSize; ++y)
      {
        for (unsigned int x = 0; x < BlobImageSize; ++x)
        {
          const double dx = x - centerX, dy = y - 16.0, dz = z - 16.0;
          itk::Index<3> index = { { x, y, z } };
          accessor.SetPixelByIndex(index, static_cast<float>(1000.0 * std::exp(-(dx * dx + dy * dy + dz * dz) / 40.0)));
        }
      }
    }

    return image;
  }

  /** Two frames whose blobs lie 3 voxels apart. */
  mitk::Image::Pointer CreateTwoFrameBlobImage()
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[4] = { BlobImageSize, BlobImageSize, BlobImageSize, 2 };
    image->Initialize(mitk::MakeScalarPixelType<float>(), 4, dimensions);

    const double centers[2] = { 16.0, 13.0 };

    for (unsigned int t = 0; t < 2; ++t)
    {
      auto frame = CreateBlobImage(centers[t]);
      mitk::ImageReadAccessor accessor(frame);
      image->SetVolume(accessor.GetData(), t);
    }

    return image;
  }

  mitk::Image::Pointer CreateBlobMask()
  {
    auto mask = mitk::Image::New();
    unsigned int dimensions[3] = { BlobImageSize, BlobImageSize, BlobImageSize };
    mask->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);

    mitk::ImagePixelWriteAccessor<unsigned char, 3> accessor(mask);

    for (unsigned int z = 0; z < BlobImageSize; ++z)
    {
      for (unsigned int y = 0; y < BlobImageSize; ++y)
      {
        for (unsigned int x = 0; x < BlobImageSize; ++x)
        {
          const bool inside = x >= 6 && x < 26 && y >= 6 && y < 26 && z >= 6 && z < 26;
          itk::Index<3> index = { { x, y, z } };
          accessor.SetPixelByIndex(index, inside ? 1 : 0);
        }
      }
    }

    return mask;
  }
}

class mitkTimeFramesRegistrationHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkTimeFramesRegistrationHelperTestSuite);
  // Test the append method
  MITK_TEST(SetAllowUndefPixels_GetAllowUndefPixels);
  MITK_TEST(SetPaddingValue_GetPaddingValue);
  MITK_TEST(SetErrorValue_GetErrorValue);
  MITK_TEST(SetAllowUnregPixels_GetAllowUnregPixels);
  MITK_TEST(SetInterpolatorType_GetInterpolatorType);
  MITK_TEST(Set_Get_Clear_IgnoreList);
  MITK_TEST(Generate_TargetMaskRemoved_NextRunIsUnmasked);
  CPPUNIT_TEST_SUITE_END();
private:
  mitk::TimeFramesRegistrationHelper::Pointer frameRegHelper;
  mitk::TimeFramesRegistrationHelper::IgnoreListType ignoreList;

public:
  void setUp() override
  {
    frameRegHelper = mitk::TimeFramesRegistrationHelper::New();
    ignoreList.clear();
    ignoreList.push_back(2);
    ignoreList.push_back(13);
  }

  void tearDown() override
  {
  }

  void SetAllowUndefPixels_GetAllowUndefPixels()
  {
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on default value", true,
                                 frameRegHelper->GetAllowUndefPixels());
    frameRegHelper->SetAllowUndefPixels(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on changed value", false,
                                 frameRegHelper->GetAllowUndefPixels());
  }

  void SetPaddingValue_GetPaddingValue()
  {
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on default value", 0.0,
                                 frameRegHelper->GetPaddingValue());
    frameRegHelper->SetPaddingValue(11);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on changed value", 11.0,
                                 frameRegHelper->GetPaddingValue());
  }

  void SetAllowUnregPixels_GetAllowUnregPixels()
  {
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on default value", true,
                                 frameRegHelper->GetAllowUnregPixels());
    frameRegHelper->SetAllowUnregPixels(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on changed value", false,
                                 frameRegHelper->GetAllowUnregPixels());
  }

  void SetErrorValue_GetErrorValue()
  {
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on default value", 0.0, frameRegHelper->GetErrorValue());
    frameRegHelper->SetErrorValue(15);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on changed value", 15.0,
                                 frameRegHelper->GetErrorValue());
  }

  void SetInterpolatorType_GetInterpolatorType()
  {
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on default value", mitk::ImageMappingInterpolator::Linear,
                                 frameRegHelper->GetInterpolatorType());
    frameRegHelper->SetInterpolatorType(mitk::ImageMappingInterpolator::NearestNeighbor);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Check getter on changed value",
                                 mitk::ImageMappingInterpolator::NearestNeighbor, frameRegHelper->GetInterpolatorType());
  }

  void Set_Get_Clear_IgnoreList()
  {
    CPPUNIT_ASSERT(frameRegHelper->GetIgnoreList().empty());

    itk::ModifiedTimeType mtime = frameRegHelper->GetMTime();
    frameRegHelper->SetIgnoreList(ignoreList);
    CPPUNIT_ASSERT(mtime < frameRegHelper->GetMTime());
    CPPUNIT_ASSERT(ignoreList == frameRegHelper->GetIgnoreList());

    mtime = frameRegHelper->GetMTime();
    frameRegHelper->ClearIgnoreList();
    CPPUNIT_ASSERT(mtime < frameRegHelper->GetMTime());
    CPPUNIT_ASSERT(frameRegHelper->GetIgnoreList().empty());
  }

  void Generate_TargetMaskRemoved_NextRunIsUnmasked()
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto algorithm = RigidAlgorithmType::New();
    ParameterHelper::SetParameterValue(*algorithm, *ParameterHelper::GetParameterInfo(*algorithm, "NumberOfIterations"),
                                       *mitk::UIntProperty::New(7));
    const auto* masked = dynamic_cast<const MaskedInterface*>(algorithm.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("The rigid algorithm takes masks", nullptr != masked);

    frameRegHelper->Set4DImage(CreateTwoFrameBlobImage());
    frameRegHelper->SetAlgorithm(algorithm);
    frameRegHelper->SetTargetMask(CreateBlobMask());
    frameRegHelper->Generate();
    CPPUNIT_ASSERT_MESSAGE("The first run is masked", masked->getTargetMask().IsNotNull());

    frameRegHelper->SetTargetMask(nullptr);
    frameRegHelper->Generate();
    CPPUNIT_ASSERT_MESSAGE("A run without mask does not keep the mask of an earlier run", masked->getTargetMask().IsNull());
  }

};

MITK_TEST_SUITE_REGISTRATION(mitkTimeFramesRegistrationHelper)
