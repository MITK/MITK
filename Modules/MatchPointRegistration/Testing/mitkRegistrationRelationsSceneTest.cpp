/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkIOUtil.h>
#include <mitkPointSet.h>
#include <mitkPropertyNameHelper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkRelationDestinationResolver.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkSceneIO.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTemporoSpatialStringProperty.h>
#include <mitkUIDHelper.h>

#include <itksys/SystemTools.hxx>

class mitkRegistrationRelationsSceneTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationRelationsSceneTestSuite);
  MITK_TEST(RoundTrip_RelationsResolve);
  MITK_TEST(RoundTrip_DisconnectedRelationStaysRemoved);
  CPPUNIT_TEST_SUITE_END();

  using Status = mitk::RelationDestination::Status;

  std::string m_SceneFile;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  mitk::Image::Pointer m_Moving;
  mitk::MAPRegistrationWrapper::Pointer m_Registration;

  static mitk::Image::Pointer CreateImage()
  {
    auto image = mitk::Image::New();
    const unsigned int dimensions[3] = { 2, 2, 2 };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);
    return image;
  }

  static mitk::DataNode::Pointer CreateNode(mitk::BaseData* data, const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetData(data);
    node->SetName(name);
    return node;
  }

  mitk::DataStorage::Pointer SaveAndLoad()
  {
    m_SceneFile = mitk::IOUtil::CreateTemporaryFile("relations_XXXXXX.mitk");
    CPPUNIT_ASSERT(mitk::SceneIO::New()->SaveScene(m_Storage->GetAll(), m_Storage, m_SceneFile));

    auto loaded = mitk::SceneIO::New()->LoadScene(m_SceneFile);
    CPPUNIT_ASSERT(loaded.IsNotNull());
    return loaded;
  }

public:
  void setUp() override
  {
    m_Storage = mitk::StandaloneDataStorage::New();

    m_Moving = CreateImage();
    m_Moving->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0018), mitk::TemporoSpatialStringProperty::New("1.2.3"));
    m_Moving->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0016), mitk::TemporoSpatialStringProperty::New("1.2.840.10008.5.1.4.1.1.4"));
    mitk::EnsureUID(m_Moving);
    m_Storage->Add(CreateNode(m_Moving, "moving"));

    // An empty point set cannot be saved.
    auto target = mitk::PointSet::New();
    target->InsertPoint(mitk::Point3D(1.0));
    mitk::EnsureUID(target);
    m_Storage->Add(CreateNode(target, "target"));

    m_Registration = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));
    m_Storage->Add(mitk::generateRegistrationResultNode("registration", m_Registration, "org.mitk::test::1.0", m_Moving, target));

    m_Storage->Add(mitk::generateMappedResultNode("mapped", CreateImage().GetPointer(), m_Registration, m_Moving, false,
      mitk::ImageMappingInterpolator::Linear));
  }

  void tearDown() override
  {
    if (!m_SceneFile.empty())
      itksys::SystemTools::RemoveFile(m_SceneFile);
    m_SceneFile.clear();
  }

  void RoundTrip_RelationsResolve()
  {
    auto loaded = this->SaveAndLoad();

    const auto* registrationNode = loaded->GetNamedNode("registration");
    const auto* mappedNode = loaded->GetNamedNode("mapped");
    CPPUNIT_ASSERT(nullptr != registrationNode);
    CPPUNIT_ASSERT(nullptr != mappedNode);

    const auto moving = mitk::ResolveRelationDestination(*mitk::RegistrationMovingDataRelationRule::New(), registrationNode, *loaded);
    CPPUNIT_ASSERT(Status::Resolved == moving.status);
    CPPUNIT_ASSERT(loaded->GetNamedNode("moving") == moving.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::Complete == moving.layer);

    const auto target = mitk::ResolveRelationDestination(*mitk::RegistrationTargetDataRelationRule::New(), registrationNode, *loaded);
    CPPUNIT_ASSERT(Status::Resolved == target.status);
    CPPUNIT_ASSERT(loaded->GetNamedNode("target") == target.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::ID == target.layer);

    const auto input = mitk::ResolveRelationDestination(*mitk::MappingInputRelationRule::New(), mappedNode, *loaded);
    CPPUNIT_ASSERT(Status::Resolved == input.status);
    CPPUNIT_ASSERT(loaded->GetNamedNode("moving") == input.node);

    const auto registration = mitk::ResolveRelationDestination(*mitk::MappingRegistrationRelationRule::New(), mappedNode, *loaded);
    CPPUNIT_ASSERT(Status::Resolved == registration.status);
    CPPUNIT_ASSERT(registrationNode == registration.node);
  }

  void RoundTrip_DisconnectedRelationStaysRemoved()
  {
    mitk::RegistrationMovingDataRelationRule::New()->Disconnect(m_Registration, m_Moving);

    auto loaded = this->SaveAndLoad();

    const auto moving = mitk::ResolveRelationDestination(*mitk::RegistrationMovingDataRelationRule::New(),
      loaded->GetNamedNode("registration"), *loaded);
    CPPUNIT_ASSERT(Status::NoRelation == moving.status);

    const auto target = mitk::ResolveRelationDestination(*mitk::RegistrationTargetDataRelationRule::New(),
      loaded->GetNamedNode("registration"), *loaded);
    CPPUNIT_ASSERT(Status::Resolved == target.status);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationRelationsScene)
