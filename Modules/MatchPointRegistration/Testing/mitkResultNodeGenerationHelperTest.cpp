/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkMAPAlgorithmHelper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkPointSet.h>
#include <mitkPropertyNameHelper.h>
#include <mitkRegEvaluationObject.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkStringProperty.h>
#include <mitkTemporoSpatialStringProperty.h>
#include <mitkUIDHelper.h>

#include <mapRegistrationManipulator.h>

class mitkResultNodeGenerationHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkResultNodeGenerationHelperTestSuite);
  MITK_TEST(RegistrationNode_ConnectsMovingAndTarget);
  MITK_TEST(RegistrationNode_LegacyPropertiesOnlyFromDataUIDs);
  MITK_TEST(RegistrationNode_SetsMissingAlgorithmTag);
  MITK_TEST(RegistrationNode_KeepsExistingAlgorithmTag);
  MITK_TEST(RegistrationNode_InvalidInputThrows);
  MITK_TEST(RegistrationNode_DisconnectRemovesRelation);
  MITK_TEST(MappedNode_ConnectsInputAndRegistration);
  MITK_TEST(MappedNode_IdentityHasNoRegistrationRelation);
  MITK_TEST(MappedNode_MappedClone_OneRelationEach);
  MITK_TEST(MappedNode_InvalidInputThrows);
  MITK_TEST(EvaluationNode_HoldsInputsAndDefaults);
  MITK_TEST(EvaluationNode_InvalidInputThrows);
  MITK_TEST(EvaluationNode_DimensionMismatchThrows);
  CPPUNIT_TEST_SUITE_END();

  using RelationType = mitk::PropertyRelationRuleBase::RelationType;

  static mitk::Image::Pointer CreateImage(unsigned int dimension = 3)
  {
    auto image = mitk::Image::New();
    const unsigned int dimensions[4] = { 2, 2, 2, 2 };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), dimension, dimensions);
    return image;
  }

  static void SetDICOMIdentity(mitk::BaseData* data, const std::string& sopInstanceUID)
  {
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0018), mitk::TemporoSpatialStringProperty::New(sopInstanceUID));
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0016), mitk::TemporoSpatialStringProperty::New("1.2.840.10008.5.1.4.1.1.4"));
  }

  static std::string GetString(const mitk::IPropertyProvider* provider, const std::string& key)
  {
    const auto prop = provider->GetConstProperty(key);
    return prop.IsNotNull() ? prop->GetValueAsString() : std::string();
  }

public:
  void RegistrationNode_ConnectsMovingAndTarget()
  {
    auto moving = CreateImage();
    SetDICOMIdentity(moving, "1.2.3");
    auto target = mitk::PointSet::New();
    const auto movingUID = mitk::EnsureUID(moving);
    const auto targetUID = mitk::EnsureUID(target);
    auto registration = mitk::GenerateIdentityRegistration3D();

    auto node = mitk::generateRegistrationResultNode("Reg", registration, "org.mitk::test::1.0", moving, target);

    CPPUNIT_ASSERT(node->GetData() == registration.GetPointer());
    CPPUNIT_ASSERT_EQUAL(std::string("Reg"), node->GetName());
    CPPUNIT_ASSERT(mitk::RegistrationMovingDataRelationRule::New()->HasRelation(registration, moving, RelationType::Complete));
    CPPUNIT_ASSERT(mitk::RegistrationTargetDataRelationRule::New()->HasRelation(registration, target, RelationType::ID));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::RegistrationMovingDataRelationRule::New()->GetExistingRelations(registration).size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::RegistrationTargetDataRelationRule::New()->GetExistingRelations(registration).size());

    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::test::1.0"), GetString(registration, mitk::Prop_RegAlgUsed));
    CPPUNIT_ASSERT_EQUAL(movingUID, GetString(registration, mitk::Prop_RegAlgMovingData));
    CPPUNIT_ASSERT_EQUAL(targetUID, GetString(registration, mitk::Prop_RegAlgTargetData));
    CPPUNIT_ASSERT_EQUAL(registration->GetUID(), GetString(registration, mitk::Prop_RegUID));
  }

  void RegistrationNode_LegacyPropertiesOnlyFromDataUIDs()
  {
    auto moving = CreateImage();
    auto target = CreateImage();
    auto registration = mitk::GenerateIdentityRegistration3D();

    mitk::generateRegistrationResultNode("Reg", registration, "org.mitk::test::1.0", moving, target);

    CPPUNIT_ASSERT(registration->GetConstProperty(mitk::Prop_RegAlgMovingData).IsNull());
    CPPUNIT_ASSERT(registration->GetConstProperty(mitk::Prop_RegAlgTargetData).IsNull());
    CPPUNIT_ASSERT(mitk::RegistrationMovingDataRelationRule::New()->HasRelation(registration, moving, RelationType::ID));
  }

  void RegistrationNode_SetsMissingAlgorithmTag()
  {
    // Manual registrations are made by no algorithm and have no AlgorithmUID tag.
    auto registration = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));
    std::string value;
    CPPUNIT_ASSERT(!registration->GetTagValue(::map::tags::AlgorithmUID, value));

    mitk::generateRegistrationResultNode("Reg", registration, "org.mitk::manual_registration", CreateImage(), CreateImage());

    CPPUNIT_ASSERT(registration->GetTagValue(::map::tags::AlgorithmUID, value));
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::manual_registration"), value);
  }

  void RegistrationNode_KeepsExistingAlgorithmTag()
  {
    auto registration = mitk::GenerateIdentityRegistration3D();
    ::map::core::RegistrationBaseManipulator manipulator(registration->GetRegistration());
    manipulator.getTagValues()[::map::tags::AlgorithmUID] = "org.mitk::from.the.algorithm::1.0";

    mitk::generateRegistrationResultNode("Reg", registration, "org.mitk::other::1.0", CreateImage(), CreateImage());

    std::string value;
    CPPUNIT_ASSERT(registration->GetTagValue(::map::tags::AlgorithmUID, value));
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::from.the.algorithm::1.0"), value);
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::other::1.0"), GetString(registration, mitk::Prop_RegAlgUsed));
  }

  void RegistrationNode_InvalidInputThrows()
  {
    auto image = CreateImage();
    CPPUNIT_ASSERT_THROW(mitk::generateRegistrationResultNode("Reg", nullptr, "alg", image, image), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::generateRegistrationResultNode("Reg", mitk::GenerateIdentityRegistration3D(), "alg", nullptr, image), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::generateRegistrationResultNode("Reg", mitk::GenerateIdentityRegistration3D(), "alg", image, nullptr), mitk::Exception);
  }

  void RegistrationNode_DisconnectRemovesRelation()
  {
    auto moving = CreateImage();
    mitk::EnsureUID(moving);
    auto target = CreateImage();
    mitk::EnsureUID(target);
    auto registration = mitk::GenerateIdentityRegistration3D();
    mitk::generateRegistrationResultNode("Reg", registration, "org.mitk::test::1.0", moving, target);

    auto movingRule = mitk::RegistrationMovingDataRelationRule::New();
    movingRule->Disconnect(registration, moving);

    CPPUNIT_ASSERT(movingRule->GetExistingRelations(registration).empty());
    CPPUNIT_ASSERT(!movingRule->HasRelation(registration, moving));
  }

  void MappedNode_ConnectsInputAndRegistration()
  {
    auto input = CreateImage();
    const auto inputUID = mitk::EnsureUID(input);
    auto registration = mitk::GenerateIdentityRegistration3D();
    auto mapped = CreateImage();

    auto node = mitk::generateMappedResultNode("Mapped", mapped.GetPointer(), registration, input, false, mitk::ImageMappingInterpolator::Linear);

    CPPUNIT_ASSERT(node->GetData() == mapped.GetPointer());
    CPPUNIT_ASSERT(mitk::MappingInputRelationRule::New()->HasRelation(mapped, input, RelationType::ID));
    CPPUNIT_ASSERT(mitk::MappingRegistrationRelationRule::New()->HasRelation(mapped, registration, RelationType::ID));
    CPPUNIT_ASSERT_EQUAL(inputUID, GetString(mapped, mitk::Prop_MappingInputData));
    CPPUNIT_ASSERT_EQUAL(registration->GetUID(), GetString(mapped, mitk::Prop_RegUID));
    CPPUNIT_ASSERT_EQUAL(std::string("linear"), GetString(mapped, mitk::Prop_MappingInterpolator));
    CPPUNIT_ASSERT(!GetString(mapped, mitk::Prop_UID).empty());
  }

  void MappedNode_IdentityHasNoRegistrationRelation()
  {
    auto input = mitk::PointSet::New();
    auto mapped = mitk::PointSet::New();

    mitk::generateMappedResultNode("Mapped", mapped.GetPointer(), nullptr, input, false, mitk::ImageMappingInterpolator::Linear);

    CPPUNIT_ASSERT(mitk::MappingInputRelationRule::New()->HasRelation(mapped, input, RelationType::ID));
    CPPUNIT_ASSERT(mitk::MappingRegistrationRelationRule::New()->GetExistingRelations(mapped).empty());
    CPPUNIT_ASSERT(mapped->GetConstProperty(mitk::Prop_RegUID).IsNull());
    CPPUNIT_ASSERT_EQUAL(std::string("none"), GetString(mapped, mitk::Prop_MappingInterpolator));
  }

  void MappedNode_MappedClone_OneRelationEach()
  {
    // origin (DICOM) --resampled--> resampled --refined (clone)--> refined
    auto origin = CreateImage();
    SetDICOMIdentity(origin, "1.2.3");
    mitk::EnsureUID(origin);
    auto resampled = CreateImage();
    auto firstRegistration = mitk::GenerateIdentityRegistration3D();
    mitk::generateMappedResultNode("Resampled", resampled.GetPointer(), firstRegistration, origin, false, mitk::ImageMappingInterpolator::Linear);
    // A source image relation of another rule, which a result in another space cannot vouch for.
    mitk::SourceImageRelationRule::New("other purpose")->Connect(resampled, origin);

    auto refined = resampled->Clone();
    auto secondRegistration = mitk::GenerateIdentityRegistration3D();
    mitk::generateMappedResultNode("Refined", refined.GetPointer(), secondRegistration, resampled, true, mitk::ImageMappingInterpolator::Linear);

    auto inputRule = mitk::MappingInputRelationRule::New();
    auto registrationRule = mitk::MappingRegistrationRelationRule::New();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), inputRule->GetExistingRelations(refined).size());
    CPPUNIT_ASSERT(inputRule->HasRelation(refined, resampled, RelationType::ID));
    CPPUNIT_ASSERT(!inputRule->HasRelation(refined, origin));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), registrationRule->GetExistingRelations(refined).size());
    CPPUNIT_ASSERT(registrationRule->HasRelation(refined, secondRegistration, RelationType::ID));
    CPPUNIT_ASSERT(mitk::SourceImageRelationRule::New()->GetExistingRelations(refined).size() == 1);

    CPPUNIT_ASSERT(!GetString(refined, mitk::Prop_UID).empty());
    CPPUNIT_ASSERT(GetString(refined, mitk::Prop_UID) != GetString(resampled, mitk::Prop_UID));
    CPPUNIT_ASSERT_EQUAL(GetString(resampled, mitk::Prop_UID), GetString(refined, mitk::Prop_MappingInputData));
    CPPUNIT_ASSERT_EQUAL(secondRegistration->GetUID(), GetString(refined, mitk::Prop_RegUID));
    CPPUNIT_ASSERT_EQUAL(std::string("none"), GetString(refined, mitk::Prop_MappingInterpolator));
  }

  void MappedNode_InvalidInputThrows()
  {
    auto image = CreateImage();
    CPPUNIT_ASSERT_THROW(mitk::generateMappedResultNode("Mapped", nullptr, nullptr, image, false, mitk::ImageMappingInterpolator::Linear), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::generateMappedResultNode("Mapped", CreateImage().GetPointer(), nullptr, nullptr, false,
      mitk::ImageMappingInterpolator::Linear), mitk::Exception);
  }

  void EvaluationNode_HoldsInputsAndDefaults()
  {
    auto movingNode = mitk::DataNode::New();
    movingNode->SetData(CreateImage());
    auto targetNode = mitk::DataNode::New();
    targetNode->SetData(CreateImage());
    auto registration = mitk::GenerateIdentityRegistration3D();

    auto node = mitk::generateRegEvaluationNode("Eval", registration, movingNode, targetNode);

    const auto* evaluation = dynamic_cast<const mitk::RegEvaluationObject*>(node->GetData());
    CPPUNIT_ASSERT(nullptr != evaluation);
    CPPUNIT_ASSERT(evaluation->GetRegistration() == registration.GetPointer());
    CPPUNIT_ASSERT(evaluation->GetMovingNode() == movingNode.GetPointer());
    CPPUNIT_ASSERT(evaluation->GetTargetNode() == targetNode.GetPointer());
    CPPUNIT_ASSERT_EQUAL(std::string("Eval"), node->GetName());
    CPPUNIT_ASSERT(nullptr != node->GetProperty(mitk::nodeProp_RegEvalStyle));
    CPPUNIT_ASSERT_MESSAGE("Callers decide whether the node is a helper object", nullptr == node->GetProperty("helper object"));

    auto withoutRegistration = mitk::generateRegEvaluationNode("Eval", nullptr, movingNode, targetNode);
    const auto* identityEvaluation = dynamic_cast<const mitk::RegEvaluationObject*>(withoutRegistration->GetData());
    CPPUNIT_ASSERT(nullptr != identityEvaluation);
    CPPUNIT_ASSERT_MESSAGE("Without registration the data is compared through an identity",
      nullptr != identityEvaluation->GetRegistration() && nullptr != identityEvaluation->GetRegistration()->GetRegistration());
  }

  void EvaluationNode_InvalidInputThrows()
  {
    auto imageNode = mitk::DataNode::New();
    imageNode->SetData(CreateImage());
    auto pointSetNode = mitk::DataNode::New();
    pointSetNode->SetData(mitk::PointSet::New());

    CPPUNIT_ASSERT_THROW(mitk::generateRegEvaluationNode("Eval", nullptr, nullptr, imageNode), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::generateRegEvaluationNode("Eval", nullptr, imageNode, nullptr), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::generateRegEvaluationNode("Eval", nullptr, pointSetNode, imageNode), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::generateRegEvaluationNode("Eval", nullptr, imageNode, pointSetNode), mitk::Exception);
  }

  void EvaluationNode_DimensionMismatchThrows()
  {
    auto targetNode = mitk::DataNode::New();
    targetNode->SetData(CreateImage());
    auto movingNode2D = mitk::DataNode::New();
    movingNode2D->SetData(CreateImage(2));
    auto dynamicMovingNode = mitk::DataNode::New();
    dynamicMovingNode->SetData(CreateImage(4));
    auto singleTimeStepImage = mitk::Image::New();
    const unsigned int singleTimeStepDimensions[4] = { 2, 2, 2, 1 };
    singleTimeStepImage->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 4, singleTimeStepDimensions);
    auto singleTimeStepMovingNode = mitk::DataNode::New();
    singleTimeStepMovingNode->SetData(singleTimeStepImage);
    auto registration = mitk::GenerateIdentityRegistration3D();

    CPPUNIT_ASSERT_THROW_MESSAGE("A 3D registration cannot map a 2D image",
      mitk::generateRegEvaluationNode("Eval", registration, movingNode2D, targetNode), mitk::Exception);
    CPPUNIT_ASSERT_THROW_MESSAGE("Without registration, the 3D identity is used",
      mitk::generateRegEvaluationNode("Eval", nullptr, movingNode2D, targetNode), mitk::Exception);
    CPPUNIT_ASSERT_NO_THROW_MESSAGE("A dynamic 3D image is mapped time step by time step",
      mitk::generateRegEvaluationNode("Eval", registration, dynamicMovingNode, targetNode));
    CPPUNIT_ASSERT_THROW_MESSAGE("A 4D image with a single time step is mapped as a whole, which only 2D and 3D images can be",
      mitk::generateRegEvaluationNode("Eval", registration, singleTimeStepMovingNode, targetNode), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkResultNodeGenerationHelper)
