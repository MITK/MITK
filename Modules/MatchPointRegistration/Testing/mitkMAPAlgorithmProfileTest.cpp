/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkException.h>
#include <mitkFastSymmetricForcesDemonsMultiResDefaultRegistrationAlgorithm.h>
#include <mitkMAPAlgorithmProfile.h>
#include <mitkMultiModalTransDefaultRegistrationAlgorithm.h>
#include <mitkRigidClosedFormPointsDefaultRegistrationAlgorithm.h>

class mitkMAPAlgorithmProfileTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMAPAlgorithmProfileTestSuite);
  MITK_TEST(Parse_ImageAlgorithm);
  MITK_TEST(Parse_PointSetAlgorithm);
  MITK_TEST(Parse_InvalidProfileGivesIdentityOnly);
  MITK_TEST(Filter_NothingSetMatchesAll);
  MITK_TEST(Filter_DataType);
  MITK_TEST(Filter_TransformModel);
  MITK_TEST(Filter_Dimension);
  MITK_TEST(Filter_Modality);
  MITK_TEST(Filter_Keyword);
  MITK_TEST(Filter_Search);
  MITK_TEST(Filter_AllCriteriaMustHold);
  MITK_TEST(Capabilities_ImageAlgorithm);
  MITK_TEST(Capabilities_PointSetAlgorithm);
  MITK_TEST(Capabilities_MultiResolutionPDEAlgorithm);
  MITK_TEST(UIDText_FullUID);
  MITK_TEST(UIDText_BuildTagKeepsSeparators);
  MITK_TEST(UIDText_ManualRegistration);
  MITK_TEST(UIDText_NameOnly);
  MITK_TEST(UIDText_EmptyRefused);
  CPPUNIT_TEST_SUITE_END();

  using ImageAlgorithmType =
    mitk::MultiModalTranslationDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;
  using PointSetAlgorithmType =
    mitk::RigidClosedFormPointsDefaultRegistrationAlgorithm<::map::core::continuous::Elements<3>::InternalPointSetType>;
  using DataType = mitk::MAPAlgorithmFilter::DataType;

  template <typename TAlgorithm>
  static mitk::MAPAlgorithmProfile ParseProfileOf(const TAlgorithm& algorithm)
  {
    return mitk::MAPAlgorithmProfile::Parse(*algorithm.getUID(), algorithm.getAlgorithmProfile());
  }

  /** A profile as a deformable monomodal image algorithm would state it. */
  static mitk::MAPAlgorithmProfile MakeDeformableProfile()
  {
    mitk::MAPAlgorithmProfile profile;
    profile.m_Id = "org.test::Demons::1.0";
    profile.m_Name = "Demons";
    profile.m_Description = "Thirion's demons with fast symmetric forces.";
    profile.m_DataType = { "Image" };
    profile.m_MovingDimensions = 3;
    profile.m_TargetDimensions = 3;
    profile.m_MovingModality = { "any/monomodal" };
    profile.m_TargetModality = { "any/monomodal" };
    profile.m_TransformModel = { "deformable" };
    profile.m_Keywords = { "deformable", "multi resolution", "DIR" };
    return profile;
  }

  /** A profile as a rigid point set algorithm for MR only would state it. */
  static mitk::MAPAlgorithmProfile MakeMRPointSetProfile()
  {
    mitk::MAPAlgorithmProfile profile;
    profile.m_Id = "org.test::Points::1.0";
    profile.m_Name = "Points";
    profile.m_DataType = { "PointSet" };
    profile.m_MovingDimensions = 3;
    profile.m_TargetDimensions = 2;
    profile.m_MovingModality = { "MR" };
    profile.m_TargetModality = { "MR" };
    profile.m_TransformModel = { "Rigid" };
    profile.m_Keywords = { "point sets" };
    return profile;
  }

public:
  void Parse_ImageAlgorithm()
  {
    auto algorithm = ImageAlgorithmType::New();
    const auto profile = ParseProfileOf(*algorithm);

    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::MultiModal.translation.default::1.0.1"), profile.m_Id);
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk"), profile.m_Namespace);
    CPPUNIT_ASSERT_EQUAL(std::string("MultiModal.translation.default"), profile.m_Name);
    CPPUNIT_ASSERT_EQUAL(std::string("1.0.1"), profile.m_Version);
    CPPUNIT_ASSERT_EQUAL(algorithm->getUID()->getBuildTag(), profile.m_BuildTag);
    CPPUNIT_ASSERT(profile.m_Description.starts_with("Algorithm is used as default solution"));

    CPPUNIT_ASSERT(std::vector<std::string>({ "Image" }) == profile.m_DataType);
    CPPUNIT_ASSERT(std::vector<std::string>({ "translation" }) == profile.m_TransformModel);
    CPPUNIT_ASSERT(std::vector<std::string>({ "Mattes mutual information" }) == profile.m_Metric);
    CPPUNIT_ASSERT(std::vector<std::string>({ "basic", "pre initialization", "translation", "multimodal" }) == profile.m_Keywords);
    CPPUNIT_ASSERT(std::vector<std::string>({ "any" }) == profile.m_MovingModality);
    CPPUNIT_ASSERT_EQUAL(3u, profile.m_MovingDimensions.value());
    CPPUNIT_ASSERT_EQUAL(3u, profile.m_TargetDimensions.value());

    // Not stated by this profile.
    CPPUNIT_ASSERT(profile.m_ComputationStyle.empty());
    CPPUNIT_ASSERT(profile.m_Citation.empty());
    CPPUNIT_ASSERT(!profile.m_Terms.has_value());
    CPPUNIT_ASSERT(!profile.m_Deterministic.has_value());
  }

  void Parse_PointSetAlgorithm()
  {
    auto algorithm = PointSetAlgorithmType::New();
    const auto profile = ParseProfileOf(*algorithm);

    CPPUNIT_ASSERT(std::vector<std::string>({ "Points" }) == profile.m_DataType);
    CPPUNIT_ASSERT(std::vector<std::string>({ "analytic" }) == profile.m_ComputationStyle);
    CPPUNIT_ASSERT(profile.m_Deterministic.value());
    CPPUNIT_ASSERT(std::vector<std::string>({ "Ralf Floca; https://github.com/MITK/MITK/issues" }) == profile.m_Contact);
  }

  void Parse_InvalidProfileGivesIdentityOnly()
  {
    auto algorithm = PointSetAlgorithmType::New();

    for (const auto* text : { "", "no xml at all" })
    {
      const auto profile = mitk::MAPAlgorithmProfile::Parse(*algorithm->getUID(), text);

      CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmProfile::GetId(*algorithm->getUID()), profile.m_Id);
      CPPUNIT_ASSERT(profile.m_Description.empty());
      CPPUNIT_ASSERT(profile.m_DataType.empty());
      CPPUNIT_ASSERT(!profile.m_MovingDimensions.has_value());
    }
  }

  void Filter_NothingSetMatchesAll()
  {
    const mitk::MAPAlgorithmFilter filter;

    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));
    CPPUNIT_ASSERT(filter.Matches(mitk::MAPAlgorithmProfile()));
  }

  void Filter_DataType()
  {
    mitk::MAPAlgorithmFilter filter;

    filter.m_DataType = DataType::Image;
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));
    CPPUNIT_ASSERT(!filter.Matches(MakeMRPointSetProfile()));

    filter.m_DataType = DataType::PointSet;
    CPPUNIT_ASSERT(!filter.Matches(MakeDeformableProfile()));
    CPPUNIT_ASSERT(filter.Matches(MakeMRPointSetProfile()));
    CPPUNIT_ASSERT(filter.Matches(ParseProfileOf(*PointSetAlgorithmType::New())));
  }

  void Filter_TransformModel()
  {
    mitk::MAPAlgorithmFilter filter;
    filter.m_TransformModel = "rigid";

    CPPUNIT_ASSERT(filter.Matches(MakeMRPointSetProfile()));
    CPPUNIT_ASSERT(!filter.Matches(MakeDeformableProfile()));

    filter.m_TransformModel = "DEFORMABLE";
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));

    // A value, not a part of one.
    filter.m_TransformModel = "form";
    CPPUNIT_ASSERT(!filter.Matches(MakeDeformableProfile()));
  }

  void Filter_Dimension()
  {
    mitk::MAPAlgorithmFilter filter;
    filter.m_Dimension = 3;

    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));
    CPPUNIT_ASSERT(!filter.Matches(MakeMRPointSetProfile()));
    CPPUNIT_ASSERT(!filter.Matches(mitk::MAPAlgorithmProfile()));
  }

  void Filter_Modality()
  {
    mitk::MAPAlgorithmFilter filter;

    filter.m_Modality = "mr";
    CPPUNIT_ASSERT(filter.Matches(MakeMRPointSetProfile()));
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));

    filter.m_Modality = "CT";
    CPPUNIT_ASSERT(!filter.Matches(MakeMRPointSetProfile()));
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));
    CPPUNIT_ASSERT(filter.Matches(ParseProfileOf(*ImageAlgorithmType::New())));
  }

  void Filter_Keyword()
  {
    mitk::MAPAlgorithmFilter filter;

    filter.m_Keyword = "dir";
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));

    filter.m_Keyword = "multi";
    CPPUNIT_ASSERT(!filter.Matches(MakeDeformableProfile()));
  }

  void Filter_Search()
  {
    mitk::MAPAlgorithmFilter filter;

    filter.m_Search = "DEMONS";
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));

    filter.m_Search = "symmetric forces";
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));

    filter.m_Search = "multi";
    CPPUNIT_ASSERT(filter.Matches(MakeDeformableProfile()));

    filter.m_Search = "affine";
    CPPUNIT_ASSERT(!filter.Matches(MakeDeformableProfile()));
  }

  void Filter_AllCriteriaMustHold()
  {
    mitk::MAPAlgorithmFilter filter;
    filter.m_DataType = DataType::Image;
    filter.m_TransformModel = "rigid";

    CPPUNIT_ASSERT(!filter.Matches(MakeDeformableProfile()));
    CPPUNIT_ASSERT(!filter.Matches(MakeMRPointSetProfile()));
  }

  void Capabilities_ImageAlgorithm()
  {
    auto algorithm = ImageAlgorithmType::New();
    const auto capabilities = mitk::MAPAlgorithmCapabilities::Get(*algorithm);

    CPPUNIT_ASSERT(capabilities.m_ImageInput);
    CPPUNIT_ASSERT(!capabilities.m_PointSetInput);
    CPPUNIT_ASSERT(capabilities.m_Masks);
    CPPUNIT_ASSERT(capabilities.m_Stoppable);
    CPPUNIT_ASSERT(capabilities.m_Iterative.has_value());
    CPPUNIT_ASSERT(capabilities.m_MultiResolution.has_value());

    const auto& multiRes = *capabilities.m_MultiResolution;
    CPPUNIT_ASSERT_EQUAL(static_cast<std::size_t>(multiRes.m_Levels), multiRes.m_MovingSchedule.size());
    CPPUNIT_ASSERT_EQUAL(static_cast<std::size_t>(multiRes.m_Levels), multiRes.m_TargetSchedule.size());
    for (const auto& level : multiRes.m_MovingSchedule)
      CPPUNIT_ASSERT_EQUAL(std::size_t(3), level.size());
  }

  void Capabilities_PointSetAlgorithm()
  {
    auto algorithm = PointSetAlgorithmType::New();
    const auto capabilities = mitk::MAPAlgorithmCapabilities::Get(*algorithm);

    CPPUNIT_ASSERT(!capabilities.m_ImageInput);
    CPPUNIT_ASSERT(capabilities.m_PointSetInput);
    CPPUNIT_ASSERT(!capabilities.m_Masks);
    CPPUNIT_ASSERT(!capabilities.m_Stoppable);
    CPPUNIT_ASSERT(!capabilities.m_Iterative.has_value());
    CPPUNIT_ASSERT(!capabilities.m_MultiResolution.has_value());
  }

  void Capabilities_MultiResolutionPDEAlgorithm()
  {
    using DemonsAlgorithmType =
      mitk::FastSymmetricForcesDemonsMultiResDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;

    auto algorithm = DemonsAlgorithmType::New();
    const auto capabilities = mitk::MAPAlgorithmCapabilities::Get(*algorithm);

    CPPUNIT_ASSERT(capabilities.m_Iterative.has_value());
    CPPUNIT_ASSERT(capabilities.m_MultiResolution.has_value());

    // Before a run, the algorithm reports the maximum of its first level: the default of 10 iterations.
    CPPUNIT_ASSERT(capabilities.m_Iterative->m_MaxIterations.has_value());
    CPPUNIT_ASSERT_EQUAL(10ul, *capabilities.m_Iterative->m_MaxIterations);
  }

  void UIDText_FullUID()
  {
    const auto uid = ::map::algorithm::UID::New("org.mitk", "MultiModal.rigid.default", "1.0.0", "Oct 19 2026 14:03:22; MAP 2.0.0; ITK 5.4.0");
    const auto text = mitk::MAPAlgorithmUIDText::Parse(uid->toStr());

    CPPUNIT_ASSERT_EQUAL(mitk::MAPAlgorithmProfile::GetId(*uid), text.m_Id);
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk"), text.m_Namespace);
    CPPUNIT_ASSERT_EQUAL(std::string("MultiModal.rigid.default"), text.m_Name);
    CPPUNIT_ASSERT_EQUAL(std::string("1.0.0"), text.m_Version);
    CPPUNIT_ASSERT_EQUAL(std::string("Oct 19 2026 14:03:22; MAP 2.0.0; ITK 5.4.0"), text.m_BuildTag);
  }

  void UIDText_BuildTagKeepsSeparators()
  {
    const auto text = mitk::MAPAlgorithmUIDText::Parse("de.dkfz::Algo::2.1::tag::with::colons");

    CPPUNIT_ASSERT_EQUAL(std::string("de.dkfz::Algo::2.1"), text.m_Id);
    CPPUNIT_ASSERT_EQUAL(std::string("tag::with::colons"), text.m_BuildTag);
  }

  void UIDText_ManualRegistration()
  {
    const auto text = mitk::MAPAlgorithmUIDText::Parse("org.mitk::manual_registration");

    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::manual_registration"), text.m_Id);
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk"), text.m_Namespace);
    CPPUNIT_ASSERT_EQUAL(std::string("manual_registration"), text.m_Name);
    CPPUNIT_ASSERT(text.m_Version.empty());
    CPPUNIT_ASSERT(text.m_BuildTag.empty());
  }

  void UIDText_NameOnly()
  {
    const auto text = mitk::MAPAlgorithmUIDText::Parse("SomeAlgorithm");

    CPPUNIT_ASSERT_EQUAL(std::string("SomeAlgorithm"), text.m_Id);
    CPPUNIT_ASSERT_EQUAL(std::string("SomeAlgorithm"), text.m_Name);
    CPPUNIT_ASSERT(text.m_Namespace.empty());
  }

  void UIDText_EmptyRefused()
  {
    CPPUNIT_ASSERT_THROW(mitk::MAPAlgorithmUIDText::Parse(""), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPAlgorithmProfile)
