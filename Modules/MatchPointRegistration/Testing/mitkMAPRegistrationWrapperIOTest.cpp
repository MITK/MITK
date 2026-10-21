/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkCoreServices.h>
#include <mitkIOUtil.h>
#include <mitkIPropertyPersistence.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkPointSet.h>
#include <mitkProperties.h>
#include <mitkPropertyKeyPath.h>
#include <mitkPropertyNameHelper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkTemporoSpatialStringProperty.h>
#include <mitkUIDHelper.h>
#include <mitkVectorProperty.h>

#include <itksys/SystemTools.hxx>

class mitkMAPRegistrationWrapperIOTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMAPRegistrationWrapperIOTestSuite);
  MITK_TEST(RoundTrip_RelationsAndTypedParameters);
  MITK_TEST(RoundTrip_TagMapHoldsNoPropertyTags);
  MITK_TEST(Write_LeavesTagMapUnchanged);
  MITK_TEST(Write_SkipsPropertiesWithoutPersistence);
  MITK_TEST(OldFile_Loads);
  MITK_TEST(RemovedRelation_StaysRemoved);
  CPPUNIT_TEST_SUITE_END();

  using RelationType = mitk::PropertyRelationRuleBase::RelationType;

  std::vector<std::string> m_Files;
  mitk::Image::Pointer m_Moving;
  mitk::PointSet::Pointer m_Target;
  mitk::MAPRegistrationWrapper::Pointer m_Registration;

  static std::string ParameterName(const std::string& parameter)
  {
    return std::string(mitk::Prop_RegAlgParameters) + "." + parameter;
  }

  /**
   * The persistence of the DICOM tag paths comes from the DICOM image IO autoload module, which a
   * test process may not have loaded.
   */
  static void EnsureSourceImageSequencePersistence()
  {
    mitk::CoreServicePointer<mitk::IPropertyPersistence> persistence(mitk::CoreServices::GetPropertyPersistence());

    const std::vector<std::pair<std::string, mitk::PropertyKeyPath>> paths = {
      { "DICOM.0008.2112.[0].0008.1155",
        mitk::PropertyKeyPath().AddElement("DICOM").AddElement("0008").AddAnySelection("2112").AddElement("0008").AddElement("1155") },
      { "DICOM.0008.2112.[0].0008.1150",
        mitk::PropertyKeyPath().AddElement("DICOM").AddElement("0008").AddAnySelection("2112").AddElement("0008").AddElement("1150") },
      { "DICOM.0008.2112.[0].0040.A170.[0].0008.0104",
        mitk::PropertyKeyPath().AddElement("DICOM").AddElement("0008").AddAnySelection("2112").AddElement("0040").AddAnySelection("A170").AddElement("0008").AddElement("0104") } };

    for (const auto& [name, path] : paths)
    {
      if (persistence->HasInfo(name, true))
        continue;

      auto info = mitk::PropertyPersistenceInfo::New();
      info->UseRegEx(mitk::PropertyKeyPathToPropertyRegEx(path), mitk::PropertyKeyPathToPersistenceNameTemplate(path),
        mitk::PropertyKeyPathToPersistenceKeyRegEx(path), mitk::PropertyKeyPathToPersistenceKeyTemplate(path));
      info->SetSerializationFunction(mitk::PropertyPersistenceSerialization::serializeTemporoSpatialStringPropertyToJSON);
      info->SetDeserializationFunction(mitk::PropertyPersistenceDeserialization::deserializeJSONToTemporoSpatialStringProperty);
      persistence->AddInfo(info);
    }
  }

  std::string CreateFileName()
  {
    m_Files.push_back(mitk::IOUtil::CreateTemporaryFile("mapr_XXXXXX.mapr"));
    return m_Files.back();
  }

  mitk::MAPRegistrationWrapper::Pointer SaveAndLoad(const mitk::MAPRegistrationWrapper* registration)
  {
    const auto fileName = this->CreateFileName();
    mitk::IOUtil::Save(registration, fileName);
    auto loaded = mitk::IOUtil::Load<mitk::MAPRegistrationWrapper>(fileName);
    CPPUNIT_ASSERT(loaded.IsNotNull());
    return loaded;
  }

public:
  void setUp() override
  {
    EnsureSourceImageSequencePersistence();

    m_Moving = mitk::Image::New();
    const unsigned int dimensions[3] = { 2, 2, 2 };
    m_Moving->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);
    m_Moving->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0018), mitk::TemporoSpatialStringProperty::New("1.2.3"));
    m_Moving->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0016), mitk::TemporoSpatialStringProperty::New("1.2.840.10008.5.1.4.1.1.4"));
    m_Moving->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0020, 0x000e), mitk::TemporoSpatialStringProperty::New("1.2.3.series"));
    mitk::EnsureUID(m_Moving);

    m_Target = mitk::PointSet::New();
    mitk::EnsureUID(m_Target);

    mitk::RigidTransformParameters parameters;
    parameters.m_Translation[2] = 5.0;
    m_Registration = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters));
    mitk::generateRegistrationResultNode("Reg", m_Registration, "org.mitk::test::1.0", m_Moving, m_Target);

    m_Registration->SetProperty(ParameterName("NumberOfIterations"), mitk::UIntProperty::New(200));
    m_Registration->SetProperty(ParameterName("MaximumStepLength"), mitk::DoubleProperty::New(2.5));
    m_Registration->SetProperty(ParameterName("UseAllPixels"), mitk::BoolProperty::New(true));
    m_Registration->SetProperty(ParameterName("TransformParameters"), mitk::DoubleVectorProperty::New({ 0.1, 0.0, 0.0, 1.0, 2.0, 3.0 }));
  }

  void tearDown() override
  {
    for (const auto& file : m_Files)
      itksys::SystemTools::RemoveFile(file);
    m_Files.clear();
  }

  void RoundTrip_RelationsAndTypedParameters()
  {
    auto loaded = this->SaveAndLoad(m_Registration);

    CPPUNIT_ASSERT_EQUAL(m_Registration->GetUID(), loaded->GetUID());
    CPPUNIT_ASSERT(mitk::RegistrationMovingDataRelationRule::New()->HasRelation(loaded, m_Moving, RelationType::Complete));
    CPPUNIT_ASSERT(mitk::RegistrationTargetDataRelationRule::New()->HasRelation(loaded, m_Target, RelationType::ID));

    // The DICOM layer alone, as after loading the moving data from DICOM again.
    auto reloadedMoving = m_Moving->Clone();
    CPPUNIT_ASSERT(mitk::RegistrationMovingDataRelationRule::New()->HasRelation(loaded, reloadedMoving, RelationType::Data));

    const auto* iterations = dynamic_cast<const mitk::UIntProperty*>(loaded->GetConstProperty(ParameterName("NumberOfIterations")).GetPointer());
    CPPUNIT_ASSERT(nullptr != iterations);
    CPPUNIT_ASSERT_EQUAL(200u, iterations->GetValue());

    const auto* stepLength = dynamic_cast<const mitk::DoubleProperty*>(loaded->GetConstProperty(ParameterName("MaximumStepLength")).GetPointer());
    CPPUNIT_ASSERT(nullptr != stepLength);
    CPPUNIT_ASSERT_EQUAL(2.5, stepLength->GetValue());

    const auto* useAllPixels = dynamic_cast<const mitk::BoolProperty*>(loaded->GetConstProperty(ParameterName("UseAllPixels")).GetPointer());
    CPPUNIT_ASSERT(nullptr != useAllPixels);
    CPPUNIT_ASSERT(useAllPixels->GetValue());

    const auto* transformParameters = dynamic_cast<const mitk::DoubleVectorProperty*>(loaded->GetConstProperty(ParameterName("TransformParameters")).GetPointer());
    CPPUNIT_ASSERT(nullptr != transformParameters);
    CPPUNIT_ASSERT(std::vector<double>({ 0.1, 0.0, 0.0, 1.0, 2.0, 3.0 }) == transformParameters->GetValue());

    // Not persisted in .mapr: the AlgorithmUID tag carries the algorithm, and the legacy
    // properties only work with a data.UID, which no file keeps.
    CPPUNIT_ASSERT(loaded->GetConstProperty(mitk::Prop_RegAlgUsed).IsNull());
    CPPUNIT_ASSERT(loaded->GetConstProperty(mitk::Prop_RegAlgMovingData).IsNull());
    std::string algorithmUID;
    CPPUNIT_ASSERT(loaded->GetTagValue(::map::tags::AlgorithmUID, algorithmUID));
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::test::1.0"), algorithmUID);
  }

  void RoundTrip_TagMapHoldsNoPropertyTags()
  {
    auto loaded = this->SaveAndLoad(m_Registration);

    CPPUNIT_ASSERT(m_Registration->GetTags() == loaded->GetTags());
  }

  void Write_LeavesTagMapUnchanged()
  {
    const auto tagsBefore = m_Registration->GetTags();

    mitk::IOUtil::Save(m_Registration, this->CreateFileName());

    CPPUNIT_ASSERT(tagsBefore == m_Registration->GetTags());
  }

  void Write_SkipsPropertiesWithoutPersistence()
  {
    m_Registration->SetProperty("some.transient.property", mitk::StringProperty::New("value"));

    auto loaded = this->SaveAndLoad(m_Registration);

    CPPUNIT_ASSERT(loaded->GetConstProperty("some.transient.property").IsNull());
  }

  void OldFile_Loads()
  {
    // Files written before the IO kept properties hold MatchPoint's own tags only.
    auto plain = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));

    auto loaded = this->SaveAndLoad(plain);

    CPPUNIT_ASSERT_EQUAL(plain->GetUID(), loaded->GetUID());
    CPPUNIT_ASSERT(mitk::RegistrationMovingDataRelationRule::New()->GetExistingRelations(loaded).empty());
    CPPUNIT_ASSERT(plain->GetTags() == loaded->GetTags());
  }

  void RemovedRelation_StaysRemoved()
  {
    auto loaded = this->SaveAndLoad(m_Registration);
    auto movingRule = mitk::RegistrationMovingDataRelationRule::New();
    movingRule->Disconnect(loaded, m_Moving);
    CPPUNIT_ASSERT(movingRule->GetExistingRelations(loaded).empty());

    auto reloaded = this->SaveAndLoad(loaded);

    CPPUNIT_ASSERT(movingRule->GetExistingRelations(reloaded).empty());
    CPPUNIT_ASSERT(mitk::RegistrationTargetDataRelationRule::New()->HasRelation(reloaded, m_Target, RelationType::ID));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPRegistrationWrapperIO)
