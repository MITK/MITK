/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkImageMappingHelper.h>
#include <mitkLabelSetImage.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMultiLabelSegmentationMappingHelper.h>
#include <mitkPointSet.h>
#include <mitkRegistrationHelper.h>
#include <mitkResultNodeGenerationHelper.h>

#include <mapNullRegistrationKernel.h>
#include <mapRegistration.h>
#include <mapRegistrationManipulator.h>

#include <itkRGBPixel.h>

#include <functional>
#include <vector>

/** Pins which data the registration views, the evaluation and the mapping accept, one row per kind of data,
 *  each built as the image readers build it. With a 3D registration, every check must agree with the row's
 *  single "accepted" column: what the selectors offer is what Start accepts and what map() maps. */
class mitkRegistrationInputDimensionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationInputDimensionTestSuite);
  MITK_TEST(Map_PerRow);
  MITK_TEST(EvaluationNode_MovingSlot_PerRow);
  MITK_TEST(EvaluationNode_TargetSlot_PerRow);
  MITK_TEST(EvaluationNode_RegistrationNot3DThrows);
  MITK_TEST(TimeStepDimension_PerRow);
  MITK_TEST(NodePredicate_PerRow);
  CPPUNIT_TEST_SUITE_END();

  struct DataCase
  {
    std::string row;
    std::function<mitk::Image::Pointer()> create;
    unsigned int timeStepDimension;
    bool accepted;
  };

  struct SegmentationCase
  {
    std::string row;
    std::function<mitk::MultiLabelSegmentation::Pointer()> create;
  };

  enum class Outcome
  {
    Accepted,
    RefusedAsDimension,
    OtherError
  };

  static mitk::Image::Pointer CreateImage(const mitk::PixelType& pixelType, const std::vector<unsigned int>& dimensions)
  {
    auto image = mitk::Image::New();
    image->Initialize(pixelType, static_cast<unsigned int>(dimensions.size()), dimensions.data());

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the image keeps the dimension it is initialized with",
      static_cast<unsigned int>(dimensions.size()), image->GetDimension());

    const auto voxelsPerVolume = dimensions[0] * dimensions[1] * (dimensions.size() > 2 ? dimensions[2] : 1u);
    std::vector<unsigned char> volume(voxelsPerVolume * pixelType.GetSize(), 10);

    for (unsigned int t = 0; t < image->GetTimeSteps(); ++t)
      image->SetVolume(volume.data(), t);

    return image;
  }

  static mitk::Image::Pointer CreateScalarImage(const std::vector<unsigned int>& dimensions)
  {
    return CreateImage(mitk::MakeScalarPixelType<unsigned char>(), dimensions);
  }

  static mitk::Image::Pointer CreateRGBImage(const std::vector<unsigned int>& dimensions)
  {
    return CreateImage(mitk::MakePixelType<itk::RGBPixel<unsigned char>, 3>(3), dimensions);
  }

  /** One row per kind of image, with its time step dimension and whether a 3D registration accepts it. */
  static std::vector<DataCase> GetCases()
  {
    return {
      { "1: 3D image", [] { return CreateScalarImage({ 16, 16, 8 }); }, 3, true },
      { "2: 3D+t", [] { return CreateScalarImage({ 16, 16, 8, 3 }); }, 3, true },
      { "3: labelled 4D with one time step", [] { return CreateScalarImage({ 16, 16, 8, 1 }); }, 3, true },
      { "3: labelled 4D with one slice and one time step", [] { return CreateScalarImage({ 16, 16, 1, 1 }); }, 3, true },
      { "4: 3D with one slice", [] { return CreateScalarImage({ 16, 16, 1 }); }, 3, true },
      { "5: 2D+t", [] { return CreateScalarImage({ 16, 16, 1, 3 }); }, 3, true },
      { "6: plain 2D", [] { return CreateScalarImage({ 16, 16 }); }, 2, false },
      { "6: RGB plain 2D", [] { return CreateRGBImage({ 16, 16 }); }, 2, false },
      { "7: RGB 3D", [] { return CreateRGBImage({ 16, 16, 8 }); }, 3, true },
      { "7: RGB 3D+t", [] { return CreateRGBImage({ 16, 16, 8, 3 }); }, 3, true },
      { "8: RGB 2D+t", [] { return CreateRGBImage({ 16, 16, 1, 3 }); }, 3, true },
      { "8: RGB 3D with one slice", [] { return CreateRGBImage({ 16, 16, 1 }); }, 3, true }
    };
  }

  /** Initialized from an image of the given dimensions, so the segmentation takes over its dimension. */
  static mitk::MultiLabelSegmentation::Pointer CreateSegmentation(const std::vector<unsigned int>& dimensions)
  {
    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(CreateScalarImage(dimensions));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the segmentation takes over the image's dimension",
      static_cast<unsigned int>(dimensions.size()), segmentation->GetDimension());
    return segmentation;
  }

  /** A segmentation keeps a group image as it is added, as the reader adds the layers of a vector image after the first.
   *  The group images it generates itself take their dimension from the time geometry, 3 for one time step. */
  static mitk::MultiLabelSegmentation::Pointer CreateSegmentationWith4DGroupOfOneTimeStep()
  {
    const std::vector<unsigned int> dimensions = { 16, 16, 8, 1 };
    auto segmentation = CreateSegmentation(dimensions);

    using LabelValueType = mitk::MultiLabelSegmentation::LabelValueType;
    const auto groupImage = CreateImage(mitk::MakePixelType<LabelValueType, LabelValueType, 1>(), dimensions);
    groupImage->SetClonedTimeGeometry(segmentation->GetTimeGeometry());
    const auto groupID = segmentation->AddGroup(groupImage);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the added group image is labelled 4D", 4u,
      segmentation->GetGroupImage(groupID)->GetDimension());
    return segmentation;
  }

  /** One row per kind of segmentation; a 3D registration accepts each of them. */
  static std::vector<SegmentationCase> GetSegmentationCases()
  {
    return {
      { "S1: 3D segmentation", [] { return CreateSegmentation({ 16, 16, 8 }); } },
      { "S2: 3D+t segmentation", [] { return CreateSegmentation({ 16, 16, 8, 3 }); } },
      { "S3: segmentation with a group image labelled 4D with one time step", [] { return CreateSegmentationWith4DGroupOfOneTimeStep(); } }
    };
  }

  static mitk::DataNode::Pointer CreateNode(mitk::BaseData* data, const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetData(data);
    node->SetName(name);
    return node;
  }

  static mitk::MAPRegistrationWrapper::Pointer Create2DRegistration()
  {
    using RegistrationType = ::map::core::Registration<2, 2>;
    auto registration = RegistrationType::New();
    ::map::core::RegistrationManipulator<RegistrationType> manipulator(registration);
    manipulator.setDirectMapping(::map::core::NullRegistrationKernel<2, 2>::New());
    manipulator.setInverseMapping(::map::core::NullRegistrationKernel<2, 2>::New());

    auto wrapper = mitk::MAPRegistrationWrapper::New(registration);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: a 2D registration", 2u, wrapper->GetMovingDimensions());
    return wrapper;
  }

  static Outcome GenerateEvaluationNode(mitk::MAPRegistrationWrapper* registration, const mitk::DataNode* movingNode,
    const mitk::DataNode* targetNode)
  {
    try
    {
      mitk::generateRegEvaluationNode("Evaluation", registration, movingNode, targetNode);
      return Outcome::Accepted;
    }
    catch (const mitk::RegEvaluationDimensionException&)
    {
      return Outcome::RefusedAsDimension;
    }
    catch (const std::exception&)
    {
      return Outcome::OtherError;
    }
  }

  static std::string Describe(Outcome outcome)
  {
    switch (outcome)
    {
      case Outcome::Accepted:
        return "accepted";
      case Outcome::RefusedAsDimension:
        return "refused with RegEvaluationDimensionException";
      default:
        return "failed with another exception";
    }
  }

  static std::string ListMismatches(const std::vector<std::string>& mismatches)
  {
    std::string text = "Rows that differ from the table:";

    for (const auto& mismatch : mismatches)
      text += "\n  " + mismatch;

    return text;
  }

  /** Every row's outcome as moving or target image, with a 3D image of row 1 in the other slot, with a 3D
   *  registration and without one, which compares the images through a 3D identity. */
  static std::vector<std::string> CheckEvaluationSlot(bool movingSlot)
  {
    const auto otherNode = CreateNode(CreateScalarImage({ 16, 16, 8 }), "3D image");
    std::vector<std::string> mismatches;

    for (const auto& [registration, description] : { std::pair{ mitk::GenerateIdentityRegistration3D(), "" },
           std::pair{ mitk::MAPRegistrationWrapper::Pointer(), " (without registration)" } })
    {
      for (const auto& dataCase : GetCases())
      {
        const auto node = CreateNode(dataCase.create(), dataCase.row);
        const auto outcome = movingSlot
          ? GenerateEvaluationNode(registration, node, otherNode)
          : GenerateEvaluationNode(registration, otherNode, node);
        const auto expected = dataCase.accepted ? Outcome::Accepted : Outcome::RefusedAsDimension;

        if (outcome != expected)
          mismatches.push_back(dataCase.row + description + ": " + Describe(outcome) + ", expected " + Describe(expected));
      }
    }

    return mismatches;
  }

public:
  void Map_PerRow()
  {
    const auto registration = mitk::GenerateIdentityRegistration3D();
    std::vector<std::string> mismatches;

    for (const auto& dataCase : GetCases())
    {
      const auto image = dataCase.create();
      bool mapped = false;

      try
      {
        const auto result = mitk::ImageMappingHelper::map(image, registration.GetPointer());
        mapped = result.IsNotNull() && result->GetTimeSteps() == image->GetTimeSteps();
      }
      catch (const std::exception&)
      {
      }

      if (mapped != dataCase.accepted)
        mismatches.push_back(dataCase.row + (mapped ? ": mapped" : ": not mapped"));
    }

    for (const auto& segmentationCase : GetSegmentationCases())
    {
      const auto segmentation = segmentationCase.create();
      bool mapped = false;

      try
      {
        const auto result = mitk::MultiLabelSegmentationMappingHelper::map(segmentation, registration.GetPointer());
        mapped = result.IsNotNull() && result->GetTimeSteps() == segmentation->GetTimeSteps();
      }
      catch (const std::exception&)
      {
      }

      if (!mapped)
        mismatches.push_back(segmentationCase.row + ": not mapped");
    }

    CPPUNIT_ASSERT_MESSAGE(ListMismatches(mismatches), mismatches.empty());
  }

  void EvaluationNode_MovingSlot_PerRow()
  {
    const auto mismatches = CheckEvaluationSlot(true);
    CPPUNIT_ASSERT_MESSAGE(ListMismatches(mismatches), mismatches.empty());
  }

  void EvaluationNode_TargetSlot_PerRow()
  {
    const auto mismatches = CheckEvaluationSlot(false);
    CPPUNIT_ASSERT_MESSAGE(ListMismatches(mismatches), mismatches.empty());
  }

  void EvaluationNode_RegistrationNot3DThrows()
  {
    const auto registration = Create2DRegistration();
    const auto movingNode = CreateNode(CreateScalarImage({ 16, 16, 8 }), "moving");
    const auto targetNode = CreateNode(CreateScalarImage({ 16, 16, 8 }), "target");

    const auto outcome = GenerateEvaluationNode(registration, movingNode, targetNode);
    CPPUNIT_ASSERT_MESSAGE("9: a 2D registration with 3D images was " + Describe(outcome),
      Outcome::RefusedAsDimension == outcome);
  }

  void TimeStepDimension_PerRow()
  {
    std::vector<std::string> mismatches;

    const auto check = [&mismatches](const std::string& row, const mitk::BaseData& data, unsigned int expected)
    {
      const auto dimension = mitk::MITKRegistrationHelper::GetTimeStepDimension(data);

      if (dimension != expected)
        mismatches.push_back(row + ": " + std::to_string(dimension) + ", expected " + std::to_string(expected));
    };

    for (const auto& dataCase : GetCases())
      check(dataCase.row, *dataCase.create(), dataCase.timeStepDimension);

    for (const auto& segmentationCase : GetSegmentationCases())
      check(segmentationCase.row, *segmentationCase.create(), 3);

    check("a point set", *mitk::PointSet::New(), 0);

    CPPUNIT_ASSERT_MESSAGE(ListMismatches(mismatches), mismatches.empty());
  }

  void NodePredicate_PerRow()
  {
    const auto predicate = mitk::MITKRegistrationHelper::TimeStepDimensionNodePredicate(3);
    std::vector<std::string> mismatches;

    for (const auto& dataCase : GetCases())
    {
      const auto node = CreateNode(dataCase.create(), dataCase.row);
      const bool accepted = predicate->CheckNode(node);

      if (accepted != dataCase.accepted)
        mismatches.push_back(dataCase.row + (accepted ? ": offered" : ": not offered"));

      if (!mitk::MITKRegistrationHelper::TimeStepDimensionNodePredicate(dataCase.timeStepDimension)->CheckNode(node))
        mismatches.push_back(dataCase.row + ": not offered for its own time step dimension");
    }

    for (const auto& segmentationCase : GetSegmentationCases())
    {
      if (!predicate->CheckNode(CreateNode(segmentationCase.create(), segmentationCase.row)))
        mismatches.push_back(segmentationCase.row + ": not offered");
    }

    if (predicate->CheckNode(CreateNode(mitk::PointSet::New(), "point set")))
      mismatches.push_back("a point set: offered");

    if (predicate->CheckNode(mitk::DataNode::New()))
      mismatches.push_back("a node without data: offered");

    CPPUNIT_ASSERT_MESSAGE(ListMismatches(mismatches), mismatches.empty());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationInputDimension)
