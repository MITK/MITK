/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkDataMappingHelper.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkImagePixelWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkPointSet.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkSurface.h>

#include <algorithm>

class mitkDataMappingHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkDataMappingHelperTestSuite);
  MITK_TEST(SelectableInterpolators_ViewOrder);
  MITK_TEST(InterpolatorNames_RoundTrip);
  MITK_TEST(InterpolatorFromName_Unknown);
  MITK_TEST(InterpolatorToName_UserDefined);
  MITK_TEST(GetDefaultSettings_Image);
  MITK_TEST(GetDefaultSettings_Segmentation);
  MITK_TEST(GenerateMappedDataName_WithAndWithoutRegistration);
  MITK_TEST(GenerateRegistrationName_CountsRegistrationsAndSkipsTakenNames);
  MITK_TEST(GenerateManualRegistrationName_WithAndWithoutBase);
  MITK_TEST(Map_Image);
  MITK_TEST(Map_PointSet);
  MITK_TEST(Map_PointSetWithTranslatedGeometry);
  MITK_TEST(Map_PointSetWithIdGap);
  MITK_TEST(Map_UnsupportedData);
  MITK_TEST(Map_RefineGeometryOfPointSet);
  MITK_TEST(Map_RefineGeometryOfSegmentation);
  MITK_TEST(Map_UndefinedPixels_Image);
  MITK_TEST(Map_UndefinedPixels_Segmentation);
  MITK_TEST(Map_DisallowUndefinedPixels_Throws);
  MITK_TEST(GetDataMappingUse_ResampleImage);
  MITK_TEST(GetDataMappingUse_ResampleSegmentation);
  MITK_TEST(GetDataMappingUse_RefineReadsTheDirectKernelOnly);
  MITK_TEST(GetDataMappingUse_PointSet);
  MITK_TEST(GetDataMappingUse_UnmappableData);
  MITK_TEST(Map_SegmentationWithoutReference);
  MITK_TEST(Map_SegmentationKeepsActiveLabel);
  // Last: a failure here is an access violation, which ends the run and would hide the results of the tests after it.
  MITK_TEST(Map_SegmentationWithoutActiveLabel);
  CPPUNIT_TEST_SUITE_END();

  static mitk::Image::Pointer CreateImage()
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { 4, 4, 4 };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);

    mitk::ImagePixelWriteAccessor<unsigned char, 3> accessor(image);
    auto* data = accessor.GetData();
    std::fill(data, data + 64, static_cast<unsigned char>(7));

    return image;
  }

  /** A segmentation of CreateImage()'s geometry with label 3 at index (1, 2, 3) only. */
  static mitk::MultiLabelSegmentation::Pointer CreateSegmentation()
  {
    using LabelValueType = mitk::MultiLabelSegmentation::LabelValueType;

    auto labelImage = mitk::Image::New();
    unsigned int dimensions[3] = { 4, 4, 4 };
    labelImage->Initialize(mitk::MakeScalarPixelType<LabelValueType>(), 3, dimensions);

    {
      mitk::ImagePixelWriteAccessor<LabelValueType, 3> accessor(labelImage);
      auto* data = accessor.GetData();
      std::fill(data, data + 64, static_cast<LabelValueType>(0));
      accessor.SetPixelByIndex({ { 1, 2, 3 } }, static_cast<LabelValueType>(3));
    }

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->InitializeByLabeledImage(labelImage);
    return segmentation;
  }

  /** An 8x8x8 grid with the origin and spacing of CreateImage(), so it extends beyond CreateImage()'s 4x4x4 grid. */
  static mitk::BaseGeometry::Pointer CreateEnclosingGeometry()
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { 8, 8, 8 };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);
    return image->GetGeometry()->Clone();
  }

  static mitk::DataNode::Pointer CreateNode(const std::string& name, mitk::BaseData* data)
  {
    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(data);
    return node;
  }

public:
  void SelectableInterpolators_ViewOrder()
  {
    const std::vector<mitk::ImageMappingInterpolator::Type> expected = {
      mitk::ImageMappingInterpolator::NearestNeighbor,
      mitk::ImageMappingInterpolator::Linear,
      mitk::ImageMappingInterpolator::BSpline_3,
      mitk::ImageMappingInterpolator::WSinc_Hamming,
      mitk::ImageMappingInterpolator::WSinc_Welch
    };

    CPPUNIT_ASSERT(expected == mitk::DataMappingHelper::GetSelectableInterpolators());
  }

  void InterpolatorNames_RoundTrip()
  {
    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::NearestNeighbor, mitk::DataMappingHelper::InterpolatorFromName("nearest"));
    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::Linear, mitk::DataMappingHelper::InterpolatorFromName("linear"));
    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::BSpline_3, mitk::DataMappingHelper::InterpolatorFromName("bspline3"));
    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::WSinc_Hamming, mitk::DataMappingHelper::InterpolatorFromName("wsinc_hamming"));
    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::WSinc_Welch, mitk::DataMappingHelper::InterpolatorFromName("wsinc_welch"));

    for (const auto interpolator : mitk::DataMappingHelper::GetSelectableInterpolators())
    {
      CPPUNIT_ASSERT_EQUAL(interpolator,
        mitk::DataMappingHelper::InterpolatorFromName(mitk::DataMappingHelper::InterpolatorToName(interpolator)));
    }
  }

  void InterpolatorFromName_Unknown()
  {
    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::InterpolatorFromName("cubic"), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::InterpolatorFromName("Linear"), mitk::Exception);
  }

  void InterpolatorToName_UserDefined()
  {
    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::InterpolatorToName(mitk::ImageMappingInterpolator::UserDefined), mitk::Exception);
  }

  void GetDefaultSettings_Image()
  {
    const auto settings = mitk::DataMappingHelper::GetDefaultSettings(CreateImage());

    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::Linear, settings.m_Interpolator);
    CPPUNIT_ASSERT_EQUAL(0.0, settings.m_PaddingValue);
    CPPUNIT_ASSERT_EQUAL(0.0, settings.m_ErrorValue);
    CPPUNIT_ASSERT(!settings.m_RefineGeometry);
    CPPUNIT_ASSERT(settings.m_AllowUndefinedPixels);
    CPPUNIT_ASSERT(settings.m_AllowUnregisteredPixels);

    const auto settingsWithoutInput = mitk::DataMappingHelper::GetDefaultSettings(nullptr);
    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::Linear, settingsWithoutInput.m_Interpolator);
  }

  void GetDefaultSettings_Segmentation()
  {
    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(CreateImage());

    const auto settings = mitk::DataMappingHelper::GetDefaultSettings(segmentation);

    CPPUNIT_ASSERT_EQUAL(mitk::ImageMappingInterpolator::NearestNeighbor, settings.m_Interpolator);
    CPPUNIT_ASSERT_EQUAL(0.0, settings.m_PaddingValue);
    CPPUNIT_ASSERT_EQUAL(0.0, settings.m_ErrorValue);
  }

  void GenerateMappedDataName_WithAndWithoutRegistration()
  {
    CPPUNIT_ASSERT_EQUAL(std::string("mapped_MR_by_Reg #1"),
                         mitk::DataMappingHelper::GenerateMappedDataName("MR", std::string("Reg #1")));
    CPPUNIT_ASSERT_EQUAL(std::string("resampled_MR"), mitk::DataMappingHelper::GenerateMappedDataName("MR", std::nullopt));
  }

  void GenerateRegistrationName_CountsRegistrationsAndSkipsTakenNames()
  {
    auto dataStorage = mitk::StandaloneDataStorage::New();
    CPPUNIT_ASSERT_EQUAL(std::string("Reg #1"), mitk::DataMappingHelper::GenerateRegistrationName(*dataStorage));

    dataStorage->Add(CreateNode("first", mitk::GenerateIdentityRegistration3D()));
    dataStorage->Add(CreateNode("second", mitk::GenerateIdentityRegistration3D()));
    dataStorage->Add(CreateNode("image", CreateImage()));
    CPPUNIT_ASSERT_EQUAL(std::string("Reg #3"), mitk::DataMappingHelper::GenerateRegistrationName(*dataStorage));

    dataStorage->Add(CreateNode("Reg #3", CreateImage()));
    CPPUNIT_ASSERT_EQUAL(std::string("Reg #4"), mitk::DataMappingHelper::GenerateRegistrationName(*dataStorage));
  }

  void GenerateManualRegistrationName_WithAndWithoutBase()
  {
    CPPUNIT_ASSERT_EQUAL(std::string("ManualRegistration"), mitk::DataMappingHelper::GenerateManualRegistrationName(std::nullopt));
    CPPUNIT_ASSERT_EQUAL(std::string("Reg #2 manual refined"),
                         mitk::DataMappingHelper::GenerateManualRegistrationName(std::string("Reg #2")));
  }

  void Map_Image()
  {
    const auto image = CreateImage();
    const auto registration = mitk::GenerateIdentityRegistration3D();

    const auto result = mitk::DataMappingHelper::Map(image, registration->GetRegistration(), image->GetGeometry(),
                                                     mitk::DataMappingSettings());

    const auto* resultImage = dynamic_cast<const mitk::Image*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping an image gives an image", nullptr != resultImage);
    CPPUNIT_ASSERT(mitk::Equal(*image->GetGeometry(), *resultImage->GetGeometry(), mitk::eps, mitk::eps, true));
  }

  void Map_PointSet()
  {
    auto pointSet = mitk::PointSet::New();
    mitk::Point3D point;
    mitk::FillVector3D(point, 1.0, 2.0, 3.0);
    pointSet->InsertPoint(0, point);

    const auto registration = mitk::GenerateIdentityRegistration3D();
    const auto result = mitk::DataMappingHelper::Map(pointSet, registration->GetRegistration(), nullptr,
                                                     mitk::DataMappingSettings());

    const auto* resultPointSet = dynamic_cast<const mitk::PointSet*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a point set gives a point set", nullptr != resultPointSet);
    CPPUNIT_ASSERT_EQUAL(1, resultPointSet->GetSize());
    CPPUNIT_ASSERT(mitk::Equal(point, resultPointSet->GetPoint(0)));
  }

  void Map_PointSetWithTranslatedGeometry()
  {
    auto pointSet = mitk::PointSet::New();
    mitk::Vector3D translation;
    mitk::FillVector3D(translation, 10.0, -5.0, 2.5);
    pointSet->GetGeometry()->Translate(translation);

    mitk::Point3D point;
    mitk::FillVector3D(point, 1.0, 2.0, 3.0);
    pointSet->InsertPoint(0, point);

    CPPUNIT_ASSERT_MESSAGE("The point set stores the point in index coordinates that differ from its world coordinates",
      !mitk::Equal(point, pointSet->GetPointSet()->GetPoint(0)));

    const auto registration = mitk::GenerateIdentityRegistration3D();
    const auto result = mitk::DataMappingHelper::Map(pointSet, registration->GetRegistration(), nullptr,
                                                     mitk::DataMappingSettings());

    const auto* resultPointSet = dynamic_cast<const mitk::PointSet*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a point set gives a point set", nullptr != resultPointSet);
    CPPUNIT_ASSERT_EQUAL(1, resultPointSet->GetSize());
    CPPUNIT_ASSERT_MESSAGE("The identity keeps the point at its world coordinates",
      mitk::Equal(point, resultPointSet->GetPoint(0)));
  }

  void Map_PointSetWithIdGap()
  {
    mitk::Point3D first;
    mitk::FillVector3D(first, 1.0, 2.0, 3.0);
    mitk::Point3D removed;
    mitk::FillVector3D(removed, 4.0, 5.0, 6.0);
    mitk::Point3D last;
    mitk::FillVector3D(last, 7.0, 8.0, 9.0);

    auto pointSet = mitk::PointSet::New();
    pointSet->InsertPoint(0, first);
    pointSet->InsertPoint(1, removed);
    pointSet->InsertPoint(2, last);
    pointSet->RemovePointIfExists(1);

    const auto registration = mitk::GenerateIdentityRegistration3D();
    const auto result = mitk::DataMappingHelper::Map(pointSet, registration->GetRegistration(), nullptr,
                                                     mitk::DataMappingSettings());

    const auto* resultPointSet = dynamic_cast<const mitk::PointSet*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a point set gives a point set", nullptr != resultPointSet);
    CPPUNIT_ASSERT_EQUAL(2, resultPointSet->GetSize());

    mitk::Point3D mapped;
    CPPUNIT_ASSERT_MESSAGE("The removed id stays free", !resultPointSet->GetPointIfExists(1, &mapped));
    CPPUNIT_ASSERT_MESSAGE("The point before the gap keeps its id", resultPointSet->GetPointIfExists(0, &mapped));
    CPPUNIT_ASSERT(mitk::Equal(first, mapped));
    CPPUNIT_ASSERT_MESSAGE("The point after the gap keeps its id", resultPointSet->GetPointIfExists(2, &mapped));
    CPPUNIT_ASSERT(mitk::Equal(last, mapped));
  }

  void Map_UnsupportedData()
  {
    const auto registration = mitk::GenerateIdentityRegistration3D();

    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::Map(mitk::Surface::New(), registration->GetRegistration(), nullptr,
                                                      mitk::DataMappingSettings()),
                         mitk::UnmappableDataException);
  }

  void Map_RefineGeometryOfPointSet()
  {
    const auto registration = mitk::GenerateIdentityRegistration3D();
    mitk::DataMappingSettings settings;
    settings.m_RefineGeometry = true;

    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::Map(mitk::PointSet::New(), registration->GetRegistration(), nullptr, settings),
                         mitk::UnrefinableDataException);
  }

  void Map_RefineGeometryOfSegmentation()
  {
    using LabelValueType = mitk::MultiLabelSegmentation::LabelValueType;

    const auto segmentation = CreateSegmentation();
    const auto inputGeometry = segmentation->GetGeometry()->Clone();

    mitk::RigidTransformParameters parameters;
    mitk::FillVector3D(parameters.m_Translation, 10.0, -5.0, 2.5);
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);

    mitk::DataMappingSettings settings;
    settings.m_RefineGeometry = true;
    const auto result = mitk::DataMappingHelper::Map(segmentation, registration.GetPointer(), nullptr, settings);

    const auto* refined = dynamic_cast<const mitk::MultiLabelSegmentation*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Refining a segmentation gives a segmentation", nullptr != refined);
    CPPUNIT_ASSERT_MESSAGE("Refining copies the segmentation", refined != segmentation.GetPointer());

    CPPUNIT_ASSERT_MESSAGE("The input keeps its geometry",
      mitk::Equal(*inputGeometry, *segmentation->GetGeometry(), mitk::eps, mitk::eps, true));
    CPPUNIT_ASSERT_MESSAGE("The direct kernel moves the geometry once",
      mitk::Equal(inputGeometry->GetOrigin() + parameters.m_Translation, refined->GetGeometry()->GetOrigin()));
    CPPUNIT_ASSERT(mitk::Equal(inputGeometry->GetSpacing(), refined->GetGeometry()->GetSpacing()));

    CPPUNIT_ASSERT_EQUAL(segmentation->GetNumberOfGroups(), refined->GetNumberOfGroups());
    for (mitk::MultiLabelSegmentation::GroupIndexType groupID = 0; groupID < refined->GetNumberOfGroups(); ++groupID)
    {
      CPPUNIT_ASSERT_MESSAGE("Group images have the geometry of their segmentation",
        mitk::Equal(*refined->GetGeometry(), *refined->GetGroupImage(groupID)->GetGeometry(), mitk::eps, mitk::eps, true));
    }

    CPPUNIT_ASSERT(refined->ExistLabel(3));
    mitk::ImagePixelReadAccessor<LabelValueType, 3> accessor(refined->GetGroupImage(0));
    CPPUNIT_ASSERT_EQUAL(static_cast<LabelValueType>(3), accessor.GetPixelByIndex({ { 1, 2, 3 } }));
    CPPUNIT_ASSERT_EQUAL(static_cast<LabelValueType>(0), accessor.GetPixelByIndex({ { 0, 0, 0 } }));
  }

  void Map_UndefinedPixels_Image()
  {
    const auto image = CreateImage();
    const auto reference = CreateEnclosingGeometry();
    const auto registration = mitk::GenerateIdentityRegistration3D();

    mitk::DataMappingSettings settings;
    settings.m_PaddingValue = 42.0;

    const auto result = mitk::DataMappingHelper::Map(image, registration->GetRegistration(), reference, settings);

    const auto* resultImage = dynamic_cast<const mitk::Image*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping an image gives an image", nullptr != resultImage);
    CPPUNIT_ASSERT(mitk::Equal(*reference, *resultImage->GetGeometry(), mitk::eps, mitk::eps, true));

    mitk::ImagePixelReadAccessor<unsigned char, 3> accessor(resultImage);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Pixels inside the input are mapped",
      7, static_cast<int>(accessor.GetPixelByIndex({ { 1, 1, 1 } })));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Pixels outside the input get the padding value",
      42, static_cast<int>(accessor.GetPixelByIndex({ { 7, 7, 7 } })));
  }

  void Map_UndefinedPixels_Segmentation()
  {
    using LabelValueType = mitk::MultiLabelSegmentation::LabelValueType;

    const auto segmentation = CreateSegmentation();
    const auto reference = CreateEnclosingGeometry();
    const auto registration = mitk::GenerateIdentityRegistration3D();

    // A padding value that is an existing label would mark the outside pixels with that label if it were used.
    auto settings = mitk::DataMappingHelper::GetDefaultSettings(segmentation);
    settings.m_PaddingValue = 3.0;

    const auto result = mitk::DataMappingHelper::Map(segmentation, registration->GetRegistration(), reference, settings);

    const auto* resultSegmentation = dynamic_cast<const mitk::MultiLabelSegmentation*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a segmentation gives a segmentation", nullptr != resultSegmentation);
    CPPUNIT_ASSERT(mitk::Equal(*reference, *resultSegmentation->GetGeometry(), mitk::eps, mitk::eps, true));

    mitk::ImagePixelReadAccessor<LabelValueType, 3> accessor(resultSegmentation->GetGroupImage(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Labels inside the input are mapped",
      static_cast<LabelValueType>(3), accessor.GetPixelByIndex({ { 1, 2, 3 } }));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Pixels outside the input are unlabeled, whatever the padding value",
      mitk::Label::UNLABELED_VALUE, accessor.GetPixelByIndex({ { 7, 7, 7 } }));
  }

  void Map_DisallowUndefinedPixels_Throws()
  {
    const auto image = CreateImage();
    const auto registration = mitk::GenerateIdentityRegistration3D();

    mitk::DataMappingSettings settings;
    CPPUNIT_ASSERT_NO_THROW(mitk::DataMappingHelper::Map(image, registration->GetRegistration(), image->GetGeometry(), settings));

    // MatchPoint cannot detect pixels outside the input, so it refuses the request even though the input covers the whole grid.
    settings.m_AllowUndefinedPixels = false;
    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::Map(image, registration->GetRegistration(), image->GetGeometry(), settings),
                         itk::ExceptionObject);
  }

  void Map_SegmentationWithoutReference()
  {
    using LabelValueType = mitk::MultiLabelSegmentation::LabelValueType;

    const auto segmentation = CreateSegmentation();

    mitk::RigidTransformParameters parameters;
    mitk::FillVector3D(parameters.m_Translation, 1.0, 0.0, 0.0);
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);

    const auto result = mitk::DataMappingHelper::Map(segmentation, registration.GetPointer(), nullptr,
                                                     mitk::DataMappingHelper::GetDefaultSettings(segmentation));

    const auto* resultSegmentation = dynamic_cast<const mitk::MultiLabelSegmentation*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a segmentation gives a segmentation", nullptr != resultSegmentation);
    CPPUNIT_ASSERT_EQUAL(segmentation->GetTimeSteps(), resultSegmentation->GetTimeSteps());
    CPPUNIT_ASSERT_MESSAGE("Without a reference geometry the result has the grid of the input",
      mitk::Equal(*segmentation->GetGeometry(), *resultSegmentation->GetGeometry(), mitk::eps, mitk::eps, true));

    mitk::ImagePixelReadAccessor<LabelValueType, 3> accessor(resultSegmentation->GetGroupImage(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The label moves with the translation",
      static_cast<LabelValueType>(3), accessor.GetPixelByIndex({ { 2, 2, 3 } }));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::UNLABELED_VALUE, accessor.GetPixelByIndex({ { 1, 2, 3 } }));
  }

  void Map_SegmentationKeepsActiveLabel()
  {
    const auto segmentation = CreateSegmentation();
    CPPUNIT_ASSERT_MESSAGE("Fixture: label 3 is active",
      nullptr != segmentation->GetActiveLabel() && 3 == segmentation->GetActiveLabel()->GetValue());

    const auto registration = mitk::GenerateIdentityRegistration3D();
    const auto result = mitk::DataMappingHelper::Map(segmentation, registration->GetRegistration(), nullptr,
                                                     mitk::DataMappingHelper::GetDefaultSettings(segmentation));

    const auto* resultSegmentation = dynamic_cast<const mitk::MultiLabelSegmentation*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a segmentation gives a segmentation", nullptr != resultSegmentation);
    CPPUNIT_ASSERT_MESSAGE("The result has the input's active label",
      nullptr != resultSegmentation->GetActiveLabel() && 3 == resultSegmentation->GetActiveLabel()->GetValue());
  }

  void Map_SegmentationWithoutActiveLabel()
  {
    const auto segmentation = CreateSegmentation();
    const auto remainingValue = segmentation->AddLabel("remaining", mitk::Color(1.0f), 0)->GetValue();

    // As a DELETE of the active label through REST leaves it.
    segmentation->RemoveLabel(3);
    CPPUNIT_ASSERT_MESSAGE("Fixture: no active label", nullptr == segmentation->GetActiveLabel());

    const auto registration = mitk::GenerateIdentityRegistration3D();
    const auto result = mitk::DataMappingHelper::Map(segmentation, registration->GetRegistration(), nullptr,
                                                     mitk::DataMappingHelper::GetDefaultSettings(segmentation));

    const auto* resultSegmentation = dynamic_cast<const mitk::MultiLabelSegmentation*>(result.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Mapping a segmentation gives a segmentation", nullptr != resultSegmentation);
    CPPUNIT_ASSERT_MESSAGE("The remaining label is mapped", resultSegmentation->ExistLabel(remainingValue));
    CPPUNIT_ASSERT_MESSAGE("The result has no active label either", nullptr == resultSegmentation->GetActiveLabel());
  }

  void GetDataMappingUse_ResampleImage()
  {
    const auto use = mitk::DataMappingHelper::GetDataMappingUse(*CreateImage(), false);

    CPPUNIT_ASSERT(mitk::MappingDirection::Inverse == use.m_Direction);
    CPPUNIT_ASSERT(use.m_ReferenceGeometry);
    CPPUNIT_ASSERT(use.m_Interpolator);
    CPPUNIT_ASSERT(use.m_PaddingValue);
    CPPUNIT_ASSERT(use.m_ErrorValue);
  }

  void GetDataMappingUse_ResampleSegmentation()
  {
    const auto use = mitk::DataMappingHelper::GetDataMappingUse(*CreateSegmentation(), false);

    CPPUNIT_ASSERT(mitk::MappingDirection::Inverse == use.m_Direction);
    CPPUNIT_ASSERT(use.m_ReferenceGeometry);
    CPPUNIT_ASSERT_MESSAGE("Labels are not interpolated", !use.m_Interpolator);
    CPPUNIT_ASSERT_MESSAGE("The segmentation helper has no padding value", !use.m_PaddingValue);
    CPPUNIT_ASSERT(use.m_ErrorValue);
  }

  void GetDataMappingUse_RefineReadsTheDirectKernelOnly()
  {
    for (const mitk::BaseData::Pointer& input : { mitk::BaseData::Pointer(CreateImage()), mitk::BaseData::Pointer(CreateSegmentation()) })
    {
      const auto use = mitk::DataMappingHelper::GetDataMappingUse(*input, true);

      CPPUNIT_ASSERT(mitk::MappingDirection::Direct == use.m_Direction);
      CPPUNIT_ASSERT(!use.m_ReferenceGeometry);
      CPPUNIT_ASSERT(!use.m_Interpolator);
      CPPUNIT_ASSERT(!use.m_PaddingValue);
      CPPUNIT_ASSERT(!use.m_ErrorValue);
    }
  }

  void GetDataMappingUse_PointSet()
  {
    const auto pointSet = mitk::PointSet::New();
    const auto use = mitk::DataMappingHelper::GetDataMappingUse(*pointSet, false);

    CPPUNIT_ASSERT(mitk::MappingDirection::Direct == use.m_Direction);
    CPPUNIT_ASSERT(!use.m_ReferenceGeometry);
    CPPUNIT_ASSERT(!use.m_Interpolator);
    CPPUNIT_ASSERT(!use.m_PaddingValue);
    CPPUNIT_ASSERT(!use.m_ErrorValue);

    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::GetDataMappingUse(*pointSet, true), mitk::UnrefinableDataException);
  }

  void GetDataMappingUse_UnmappableData()
  {
    const auto surface = mitk::Surface::New();

    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::GetDataMappingUse(*surface, false), mitk::UnmappableDataException);
    CPPUNIT_ASSERT_THROW(mitk::DataMappingHelper::GetDataMappingUse(*surface, true), mitk::UnmappableDataException);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkDataMappingHelper)
