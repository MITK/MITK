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
#include <mitkIPropertyRelations.h>
#include <mitkLabelSetImage.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkPointSet.h>
#include <mitkPropertyNameHelper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkRelationDestinationResolver.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>
#include <mitkTemporoSpatialStringProperty.h>

class mitkRegistrationRelationRulesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationRelationRulesTestSuite);
  MITK_TEST(RulesAreRegistered);
  MITK_TEST(NamesAndIDs);
  MITK_TEST(Candidates);
  MITK_TEST(Connect_RefusesNonCandidates);
  MITK_TEST(Connect_IDLayer_ImagesSegmentationsPointSets);
  MITK_TEST(Connect_DICOMLayer_SequenceItemAndExtras);
  MITK_TEST(Connect_MovingAndTargetShareSequenceByPurpose);
  MITK_TEST(Disconnect_RemovesExtras);
  MITK_TEST(Legacy_Detected);
  MITK_TEST(Legacy_NextToIDLayer_CountsOnce);
  MITK_TEST(Legacy_Disconnected);
  MITK_TEST(MappingRegistration_IDAndLegacy);
  MITK_TEST(MappingRegistration_RegistrationIsNoSource);
  MITK_TEST(GetRelationPropertyPaths);
  MITK_TEST(Resolve_NoRelation);
  MITK_TEST(Resolve_Complete);
  MITK_TEST(Resolve_ID);
  MITK_TEST(Resolve_Data);
  MITK_TEST(Resolve_Legacy);
  MITK_TEST(Resolve_IDDecidesOverData);
  MITK_TEST(Resolve_Ambiguous);
  MITK_TEST(Resolve_Unresolved_Reference);
  MITK_TEST(Resolve_LegacyUnresolved_Reference);
  MITK_TEST(Resolve_SkipsTheSource);
  CPPUNIT_TEST_SUITE_END();

  using RelationType = mitk::PropertyRelationRuleBase::RelationType;
  using Status = mitk::RelationDestination::Status;

  static mitk::Image::Pointer CreateImage()
  {
    auto image = mitk::Image::New();
    const unsigned int dimensions[3] = { 2, 2, 2 };
    image->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);
    return image;
  }

  static mitk::MultiLabelSegmentation::Pointer CreateSegmentation()
  {
    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(CreateImage());
    return segmentation;
  }

  static void SetDICOMIdentity(mitk::BaseData* data, const std::string& sopInstanceUID)
  {
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0018), mitk::TemporoSpatialStringProperty::New(sopInstanceUID));
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0016), mitk::TemporoSpatialStringProperty::New("1.2.840.10008.5.1.4.1.1.4"));
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0020, 0x000e), mitk::TemporoSpatialStringProperty::New(sopInstanceUID + ".series"));
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0020, 0x0052), mitk::TemporoSpatialStringProperty::New(sopInstanceUID + ".for"));
    data->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0020, 0x000d), mitk::TemporoSpatialStringProperty::New(sopInstanceUID + ".study"));
  }

  static std::string GetString(const mitk::IPropertyProvider* provider, const std::string& key)
  {
    const auto prop = provider->GetConstProperty(key);
    return prop.IsNotNull() ? prop->GetValueAsString() : std::string();
  }

  static mitk::DataNode::Pointer AddNode(mitk::DataStorage* storage, mitk::BaseData* data, const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetData(data);
    node->SetName(name);
    storage->Add(node);
    return node;
  }

  mitk::RegistrationMovingDataRelationRule::Pointer m_MovingRule;
  mitk::RegistrationTargetDataRelationRule::Pointer m_TargetRule;
  mitk::MappingInputRelationRule::Pointer m_InputRule;
  mitk::MappingRegistrationRelationRule::Pointer m_RegistrationRule;
  mitk::MAPRegistrationWrapper::Pointer m_Registration;
  mitk::StandaloneDataStorage::Pointer m_Storage;

public:
  void setUp() override
  {
    m_MovingRule = mitk::RegistrationMovingDataRelationRule::New();
    m_TargetRule = mitk::RegistrationTargetDataRelationRule::New();
    m_InputRule = mitk::MappingInputRelationRule::New();
    m_RegistrationRule = mitk::MappingRegistrationRelationRule::New();
    m_Registration = mitk::GenerateIdentityRegistration3D();
    m_Storage = mitk::StandaloneDataStorage::New();
  }

  void tearDown() override
  {
    m_Storage = nullptr;
    m_Registration = nullptr;
  }

  void RulesAreRegistered()
  {
    mitk::CoreServicePointer<mitk::IPropertyRelations> relations(mitk::CoreServices::GetPropertyRelations());
    for (const auto& ruleID : { m_MovingRule->GetRuleID(), m_TargetRule->GetRuleID(), m_InputRule->GetRuleID(), m_RegistrationRule->GetRuleID() })
    {
      CPPUNIT_ASSERT_MESSAGE(ruleID, relations->GetRule(ruleID).IsNotNull());
    }
  }

  void NamesAndIDs()
  {
    CPPUNIT_ASSERT_EQUAL(std::string("SourceImageRelation Registration moving data"), m_MovingRule->GetRuleID());
    CPPUNIT_ASSERT_EQUAL(std::string("SourceImageRelation Registration target data"), m_TargetRule->GetRuleID());
    CPPUNIT_ASSERT_EQUAL(std::string("SourceImageRelation Mapping input"), m_InputRule->GetRuleID());
    CPPUNIT_ASSERT_EQUAL(std::string("MappingRegistrationRelation"), m_RegistrationRule->GetRuleID());

    CPPUNIT_ASSERT_EQUAL(std::string("registration moving data"), m_MovingRule->GetDisplayName());
    CPPUNIT_ASSERT_EQUAL(std::string("registration"), m_MovingRule->GetSourceRoleName());
    CPPUNIT_ASSERT_EQUAL(std::string("moving data"), m_MovingRule->GetDestinationRoleName());
    CPPUNIT_ASSERT_EQUAL(std::string("target data"), m_TargetRule->GetDestinationRoleName());
    CPPUNIT_ASSERT_EQUAL(std::string("mapped data"), m_InputRule->GetSourceRoleName());
    CPPUNIT_ASSERT_EQUAL(std::string("mapping input"), m_InputRule->GetDestinationRoleName());
    CPPUNIT_ASSERT_EQUAL(std::string("mapping registration"), m_RegistrationRule->GetDisplayName());
    CPPUNIT_ASSERT_EQUAL(std::string("registration"), m_RegistrationRule->GetDestinationRoleName());

    CPPUNIT_ASSERT(!m_MovingRule->IsAbstract());
    CPPUNIT_ASSERT(!m_RegistrationRule->IsAbstract());

    // A registration is no source image, so the mapping registration rule must stay out of the
    // source image relations.
    auto mapped = CreateImage();
    m_RegistrationRule->Connect(mapped, m_Registration);
    auto abstractSourceImageRule = mitk::SourceImageRelationRule::New();
    CPPUNIT_ASSERT(!abstractSourceImageRule->IsSource(mapped));
  }

  void Candidates()
  {
    auto image = CreateImage();
    auto segmentation = CreateSegmentation();
    auto pointSet = mitk::PointSet::New();
    auto node = mitk::DataNode::New();
    node->SetData(m_Registration);

    CPPUNIT_ASSERT(m_MovingRule->IsSourceCandidate(m_Registration));
    CPPUNIT_ASSERT(m_MovingRule->IsSourceCandidate(node));
    CPPUNIT_ASSERT(!m_MovingRule->IsSourceCandidate(image));
    CPPUNIT_ASSERT(m_TargetRule->IsSourceCandidate(m_Registration));
    CPPUNIT_ASSERT(!m_TargetRule->IsSourceCandidate(pointSet));

    for (const mitk::IPropertyProvider* data : { static_cast<mitk::IPropertyProvider*>(image.GetPointer()),
      static_cast<mitk::IPropertyProvider*>(segmentation.GetPointer()), static_cast<mitk::IPropertyProvider*>(pointSet.GetPointer()) })
    {
      CPPUNIT_ASSERT(m_MovingRule->IsDestinationCandidate(data));
      CPPUNIT_ASSERT(m_TargetRule->IsDestinationCandidate(data));
      CPPUNIT_ASSERT(m_InputRule->IsSourceCandidate(data));
      CPPUNIT_ASSERT(m_InputRule->IsDestinationCandidate(data));
      CPPUNIT_ASSERT(m_RegistrationRule->IsSourceCandidate(data));
      CPPUNIT_ASSERT(!m_RegistrationRule->IsDestinationCandidate(data));
    }

    CPPUNIT_ASSERT(!m_MovingRule->IsDestinationCandidate(m_Registration));
    CPPUNIT_ASSERT(!m_InputRule->IsSourceCandidate(m_Registration));
    CPPUNIT_ASSERT(m_RegistrationRule->IsDestinationCandidate(m_Registration));
    CPPUNIT_ASSERT(m_RegistrationRule->IsDestinationCandidate(node));
  }

  void Connect_RefusesNonCandidates()
  {
    auto image = CreateImage();
    auto otherImage = CreateImage();

    CPPUNIT_ASSERT_THROW(m_MovingRule->Connect(image, otherImage), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_MovingRule->Connect(m_Registration, m_Registration), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_InputRule->Connect(m_Registration, image), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_RegistrationRule->Connect(image, otherImage), mitk::Exception);
    CPPUNIT_ASSERT_THROW(m_RegistrationRule->Connect(m_Registration, m_Registration), mitk::Exception);
    CPPUNIT_ASSERT(!m_MovingRule->IsSource(m_Registration));
  }

  void Connect_IDLayer_ImagesSegmentationsPointSets()
  {
    auto image = CreateImage();
    auto segmentation = CreateSegmentation();
    auto pointSet = mitk::PointSet::New();

    m_MovingRule->Connect(m_Registration, image);
    m_TargetRule->Connect(m_Registration, pointSet);

    CPPUNIT_ASSERT(m_MovingRule->HasRelation(m_Registration, image, RelationType::ID));
    CPPUNIT_ASSERT(!m_MovingRule->HasRelation(m_Registration, pointSet));
    CPPUNIT_ASSERT(m_TargetRule->HasRelation(m_Registration, pointSet, RelationType::ID));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_MovingRule->GetExistingRelations(m_Registration).size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_TargetRule->GetExistingRelations(m_Registration).size());

    auto mapped = CreateSegmentation();
    m_InputRule->Connect(mapped, segmentation);
    m_RegistrationRule->Connect(mapped, m_Registration);
    CPPUNIT_ASSERT(m_InputRule->HasRelation(mapped, segmentation, RelationType::ID));
    CPPUNIT_ASSERT(m_RegistrationRule->HasRelation(mapped, m_Registration, RelationType::ID));
  }

  void Connect_DICOMLayer_SequenceItemAndExtras()
  {
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");

    m_MovingRule->Connect(m_Registration, image);

    CPPUNIT_ASSERT(m_MovingRule->HasRelation(m_Registration, image, RelationType::Complete));
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3"), GetString(m_Registration, "DICOM.0008.2112.[0].0008.1155"));
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.840.10008.5.1.4.1.1.4"), GetString(m_Registration, "DICOM.0008.2112.[0].0008.1150"));
    CPPUNIT_ASSERT_EQUAL(std::string("Registration moving data"), GetString(m_Registration, "DICOM.0008.2112.[0].0040.A170.[0].0008.0104"));

    const auto instanceKeys = m_Registration->GetPropertyKeys();
    std::string seriesKey;
    for (const auto& key : instanceKeys)
    {
      if (key.starts_with("MITK.Relations.") && key.ends_with(mitk::RelationPropSourceSeriesInstanceUID))
        seriesKey = key;
    }
    CPPUNIT_ASSERT(!seriesKey.empty());
    const auto prefix = seriesKey.substr(0, seriesKey.size() - std::string(mitk::RelationPropSourceSeriesInstanceUID).size());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.series"), GetString(m_Registration, seriesKey));
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.for"), GetString(m_Registration, prefix + mitk::RelationPropSourceFrameOfReferenceUID));
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.study"), GetString(m_Registration, prefix + mitk::RelationPropSourceStudyInstanceUID));

    // Without the ID layer the DICOM layer alone still finds the relation.
    m_MovingRule->Disconnect(m_Registration, image, RelationType::ID);
    CPPUNIT_ASSERT(m_MovingRule->HasRelation(m_Registration, image, RelationType::Data));
  }

  void Connect_MovingAndTargetShareSequenceByPurpose()
  {
    auto moving = CreateImage();
    SetDICOMIdentity(moving, "1.2.3");
    auto target = CreateImage();
    SetDICOMIdentity(target, "4.5.6");

    m_MovingRule->Connect(m_Registration, moving);
    m_TargetRule->Connect(m_Registration, target);

    CPPUNIT_ASSERT(m_MovingRule->HasRelation(m_Registration, moving, RelationType::Complete));
    CPPUNIT_ASSERT(m_TargetRule->HasRelation(m_Registration, target, RelationType::Complete));
    CPPUNIT_ASSERT(!m_MovingRule->HasRelation(m_Registration, target));
    CPPUNIT_ASSERT(!m_TargetRule->HasRelation(m_Registration, moving));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_MovingRule->GetExistingRelations(m_Registration).size());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_TargetRule->GetExistingRelations(m_Registration).size());
  }

  void Disconnect_RemovesExtras()
  {
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");
    m_MovingRule->Connect(m_Registration, image);

    m_MovingRule->Disconnect(m_Registration, image);

    CPPUNIT_ASSERT(!m_MovingRule->HasRelation(m_Registration, image));
    for (const auto& key : m_Registration->GetPropertyKeys())
    {
      CPPUNIT_ASSERT_MESSAGE(key, !key.starts_with("MITK.Relations."));
      CPPUNIT_ASSERT_MESSAGE(key, !key.starts_with("DICOM.0008.2112."));
    }
  }

  void Legacy_Detected()
  {
    auto image = CreateImage();
    image->SetProperty(mitk::Prop_UID, mitk::StringProperty::New("legacy-moving"));
    auto otherImage = CreateImage();
    otherImage->SetProperty(mitk::Prop_UID, mitk::StringProperty::New("other"));
    m_Registration->SetProperty(mitk::Prop_RegAlgMovingData, mitk::StringProperty::New("legacy-moving"));

    CPPUNIT_ASSERT(m_MovingRule->HasRelation(m_Registration, image, RelationType::Data));
    CPPUNIT_ASSERT(!m_MovingRule->HasRelation(m_Registration, image, RelationType::ID));
    CPPUNIT_ASSERT(!m_MovingRule->HasRelation(m_Registration, otherImage));
    CPPUNIT_ASSERT(!m_TargetRule->HasRelation(m_Registration, image));

    const auto relations = m_MovingRule->GetExistingRelations(m_Registration);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), relations.size());
    CPPUNIT_ASSERT(relations.front().starts_with(mitk::RegistrationLegacyRelationUIDPrefix));

    // A node destination is read through to its data.
    auto node = mitk::DataNode::New();
    node->SetData(image);
    CPPUNIT_ASSERT(m_MovingRule->HasRelation(m_Registration, node, RelationType::Data));
  }

  void Legacy_NextToIDLayer_CountsOnce()
  {
    auto image = CreateImage();
    image->SetProperty(mitk::Prop_UID, mitk::StringProperty::New("legacy-moving"));
    m_MovingRule->Connect(m_Registration, image);
    m_Registration->SetProperty(mitk::Prop_RegAlgMovingData, mitk::StringProperty::New("legacy-moving"));

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_MovingRule->GetExistingRelations(m_Registration).size());
    const auto types = m_MovingRule->GetRelationTypes(m_Registration, image);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), types.size());
    CPPUNIT_ASSERT(RelationType::ID == types.front());
  }

  void Legacy_Disconnected()
  {
    auto image = CreateImage();
    image->SetProperty(mitk::Prop_UID, mitk::StringProperty::New("legacy-moving"));
    m_Registration->SetProperty(mitk::Prop_RegAlgMovingData, mitk::StringProperty::New("legacy-moving"));
    m_Registration->SetProperty(mitk::Prop_RegAlgTargetData, mitk::StringProperty::New("legacy-target"));

    m_MovingRule->Disconnect(m_Registration, image);

    CPPUNIT_ASSERT(m_Registration->GetConstProperty(mitk::Prop_RegAlgMovingData).IsNull());
    CPPUNIT_ASSERT(m_MovingRule->GetExistingRelations(m_Registration).empty());
    CPPUNIT_ASSERT(m_Registration->GetConstProperty(mitk::Prop_RegAlgTargetData).IsNotNull());

    auto mapped = CreateImage();
    mapped->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(m_Registration->GetUID()));
    m_RegistrationRule->Connect(mapped, m_Registration);
    m_RegistrationRule->Disconnect(mapped, m_Registration);
    CPPUNIT_ASSERT(m_RegistrationRule->GetExistingRelations(mapped).empty());
  }

  void MappingRegistration_IDAndLegacy()
  {
    auto mapped = CreateImage();
    auto legacyMapped = CreateImage();
    legacyMapped->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(m_Registration->GetUID()));
    auto otherRegistration = mitk::GenerateIdentityRegistration3D();

    m_RegistrationRule->Connect(mapped, m_Registration);

    CPPUNIT_ASSERT(m_RegistrationRule->HasRelation(mapped, m_Registration, RelationType::ID));
    CPPUNIT_ASSERT(!m_RegistrationRule->HasRelation(mapped, otherRegistration));
    CPPUNIT_ASSERT(m_RegistrationRule->HasRelation(legacyMapped, m_Registration, RelationType::Data));
    CPPUNIT_ASSERT(!m_RegistrationRule->HasRelation(legacyMapped, otherRegistration));

    mapped->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(m_Registration->GetUID()));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_RegistrationRule->GetExistingRelations(mapped).size());
  }

  void MappingRegistration_RegistrationIsNoSource()
  {
    // Registrations carry Prop_RegUID with their own UID; that is no relation to themselves.
    m_Registration->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(m_Registration->GetUID()));

    CPPUNIT_ASSERT(m_RegistrationRule->GetExistingRelations(m_Registration).empty());
  }

  void GetRelationPropertyPaths()
  {
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");
    const auto relation = m_MovingRule->Connect(m_Registration, image);

    std::vector<std::string> dataLayer;
    for (const auto& path : m_MovingRule->GetRelationPropertyPaths(m_Registration, relation))
      dataLayer.push_back(mitk::PropertyKeyPathToPropertyName(path));
    std::sort(dataLayer.begin(), dataLayer.end());
    CPPUNIT_ASSERT(std::vector<std::string>({ "DICOM.0008.2112.[0].0008.1150", "DICOM.0008.2112.[0].0008.1155",
      "DICOM.0008.2112.[0].0040.A170.[0].0008.0104" }) == dataLayer);

    // The DICOM extras are kept below MITK.Relations.<instanceID>, so they belong to the ID layer.
    std::vector<std::string> idLayerLeaves;
    for (const auto& path : m_MovingRule->GetRelationPropertyPaths(m_Registration, relation, RelationType::ID))
      idLayerLeaves.push_back(path.GetLastNode().name);
    for (const auto* leaf : { mitk::RelationPropSourceSeriesInstanceUID, mitk::RelationPropSourceFrameOfReferenceUID,
                              mitk::RelationPropSourceStudyInstanceUID })
      CPPUNIT_ASSERT_MESSAGE(leaf, idLayerLeaves.end() != std::find(idLayerLeaves.begin(), idLayerLeaves.end(), leaf));

    auto legacyMapped = CreateImage();
    legacyMapped->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(m_Registration->GetUID()));
    const auto legacyRelations = m_RegistrationRule->GetExistingRelations(legacyMapped);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), legacyRelations.size());
    const auto legacyPaths = m_RegistrationRule->GetRelationPropertyPaths(legacyMapped, legacyRelations.front(), RelationType::Complete);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), legacyPaths.size());
    CPPUNIT_ASSERT_EQUAL(std::string(mitk::Prop_RegUID), mitk::PropertyKeyPathToPropertyName(legacyPaths.front()));
  }

  void Resolve_NoRelation()
  {
    AddNode(m_Storage, CreateImage(), "image");

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::NoRelation == result.status);
    CPPUNIT_ASSERT(result.node.IsNull());
  }

  void Resolve_Complete()
  {
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");
    auto node = AddNode(m_Storage, image, "moving");
    AddNode(m_Storage, CreateImage(), "other");
    m_MovingRule->Connect(m_Registration, image);

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Resolved == result.status);
    CPPUNIT_ASSERT(node == result.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::Complete == result.layer);
    CPPUNIT_ASSERT_EQUAL(image->GetUID(), result.reference.dataUID);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), result.reference.sopInstanceUIDs.size());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3"), result.reference.sopInstanceUIDs.front());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.series"), result.reference.seriesInstanceUID);
  }

  void Resolve_ID()
  {
    auto pointSet = mitk::PointSet::New();
    auto node = AddNode(m_Storage, pointSet, "target");
    m_TargetRule->Connect(m_Registration, pointSet);

    auto registrationNode = mitk::DataNode::New();
    registrationNode->SetData(m_Registration);
    const auto result = mitk::ResolveRelationDestination(*m_TargetRule, registrationNode, *m_Storage);

    CPPUNIT_ASSERT(Status::Resolved == result.status);
    CPPUNIT_ASSERT(node == result.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::ID == result.layer);
  }

  void Resolve_Data()
  {
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");
    m_MovingRule->Connect(m_Registration, image);

    // Loaded again from DICOM: same DICOM identity, new data object.
    auto reloaded = CreateImage();
    SetDICOMIdentity(reloaded, "1.2.3");
    auto node = AddNode(m_Storage, reloaded, "moving reloaded");

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Resolved == result.status);
    CPPUNIT_ASSERT(node == result.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::Data == result.layer);
  }

  void Resolve_Legacy()
  {
    auto image = CreateImage();
    image->SetProperty(mitk::Prop_UID, mitk::StringProperty::New("legacy-moving"));
    auto node = AddNode(m_Storage, image, "moving");
    AddNode(m_Storage, CreateImage(), "other");
    m_Registration->SetProperty(mitk::Prop_RegAlgMovingData, mitk::StringProperty::New("legacy-moving"));

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Resolved == result.status);
    CPPUNIT_ASSERT(node == result.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::Legacy == result.layer);
  }

  void Resolve_IDDecidesOverData()
  {
    // A clone shares the DICOM identity but not the Identifiable UID.
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");
    auto node = AddNode(m_Storage, image, "moving");
    AddNode(m_Storage, image->Clone(), "moving clone");
    m_MovingRule->Connect(m_Registration, image);

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Resolved == result.status);
    CPPUNIT_ASSERT(node == result.node);
    CPPUNIT_ASSERT(mitk::RelationLayer::Complete == result.layer);
  }

  void Resolve_Ambiguous()
  {
    auto image = CreateImage();
    image->SetProperty(mitk::Prop_UID, mitk::StringProperty::New("legacy-moving"));
    auto node = AddNode(m_Storage, image, "moving");
    auto clone = AddNode(m_Storage, image->Clone(), "moving clone");
    m_Registration->SetProperty(mitk::Prop_RegAlgMovingData, mitk::StringProperty::New("legacy-moving"));

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Ambiguous == result.status);
    CPPUNIT_ASSERT(result.node.IsNull());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), result.candidates.size());
    CPPUNIT_ASSERT(result.candidates.end() != std::find(result.candidates.begin(), result.candidates.end(), node));
    CPPUNIT_ASSERT(result.candidates.end() != std::find(result.candidates.begin(), result.candidates.end(), clone));
  }

  void Resolve_Unresolved_Reference()
  {
    auto image = CreateImage();
    SetDICOMIdentity(image, "1.2.3");
    m_MovingRule->Connect(m_Registration, image);
    AddNode(m_Storage, CreateImage(), "other");

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Unresolved == result.status);
    CPPUNIT_ASSERT(result.node.IsNull());
    CPPUNIT_ASSERT_EQUAL(image->GetUID(), result.reference.dataUID);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), result.reference.sopInstanceUIDs.size());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3"), result.reference.sopInstanceUIDs.front());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.series"), result.reference.seriesInstanceUID);
  }

  void Resolve_LegacyUnresolved_Reference()
  {
    m_Registration->SetProperty(mitk::Prop_RegAlgMovingData, mitk::StringProperty::New("legacy-moving"));

    const auto result = mitk::ResolveRelationDestination(*m_MovingRule, m_Registration, *m_Storage);

    CPPUNIT_ASSERT(Status::Unresolved == result.status);
    CPPUNIT_ASSERT_EQUAL(std::string("legacy-moving"), result.reference.dataUID);
    CPPUNIT_ASSERT(result.reference.sopInstanceUIDs.empty());
  }

  void Resolve_SkipsTheSource()
  {
    // A refined result is a clone of its input and shares its DICOM identity; with the input
    // gone, it must not resolve to itself.
    auto input = CreateImage();
    SetDICOMIdentity(input, "1.2.3");
    auto mapped = input->Clone();
    m_InputRule->Connect(mapped, input);
    m_InputRule->Disconnect(mapped, input, RelationType::ID);
    auto mappedNode = AddNode(m_Storage, mapped, "mapped");

    const auto result = mitk::ResolveRelationDestination(*m_InputRule, mappedNode, *m_Storage);

    CPPUNIT_ASSERT(Status::Unresolved == result.status);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationRelationRules)
