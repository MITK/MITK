/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackLesionEntry.h>

#include <mitkIOUtil.h>
#include <mitkLabelSetImage.h>
#include <mitkProperties.h>
#include <mitkStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

namespace
{
  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }
}

/** A lesion's record lives on its label and survives saving the segmentation as NRRD. */
class mitkLongiTrackLesionEntryTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackLesionEntryTestSuite);
  MITK_TEST(EntryRoundTripsThroughNrrd);
  MITK_TEST(EmptyOptionalsRemoveTheirProperties);
  MITK_TEST(IncompleteBasisIsRejected);
  MITK_TEST(AMissingFlagMakesTheRecordMalformed);
  MITK_TEST(BasisFromItsOwnTimepointHasNoFollowupPoint);
  MITK_TEST(StateNamesRoundTrip);
  MITK_TEST(ProvenanceSplitsTheVersion);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackLesionEntryTest-XXXXXX");
  }

  void tearDown() override
  {
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void EntryRoundTripsThroughNrrd()
  {
    mitk::LongiTrack::LesionEntry entry;
    entry.State = mitk::LongiTrack::PointState::Proposed;
    entry.Point = MakePoint(1.25, -2.5, 3.0000001);
    entry.Proposal = MakePoint(1.0, -2.0, 3.0);
    entry.ProposalOutOfBounds = true;
    entry.PointStale = true;
    entry.MaskStale = true;
    entry.Unlocked = false;
    entry.Basis = mitk::LongiTrack::MaskBasis{ MakePoint(0.5, 0.5, 0.5), MakePoint(1.5, 1.5, 1.5), { 123u, "00ff00ff00ff00ff" } };
    entry.AcceptedMask = mitk::LongiTrack::MaskSnapshot{ 120u, "00ff00ff00ff00fe" };
    entry.OpacityBeforeStale = 0.75f;

    auto label = mitk::Label::New(4, "Lesion 4");
    mitk::LongiTrack::WriteLesionEntry(entry, label);
    mitk::LongiTrack::WriteMaskProvenance(mitk::LongiTrack::MakeMaskProvenance("owner/model@2.0", false), label);

    auto image = mitk::Image::New();
    unsigned int dim[3] = { 4u, 4u, 4u };
    image->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);
    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(image);
    segmentation->AddLabel(label, 0, false, false);

    const auto path = m_TempPath + "/entry.nrrd";
    mitk::IOUtil::Save(segmentation, path);
    const auto loaded = mitk::IOUtil::Load<mitk::MultiLabelSegmentation>(path);
    const auto loadedLabel = loaded->GetLabel(4);

    CPPUNIT_ASSERT(mitk::LongiTrack::HasLesionEntry(loadedLabel));
    const auto read = mitk::LongiTrack::ReadLesionEntry(loadedLabel);
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::Proposed == read.State);
    CPPUNIT_ASSERT(entry.Point.value() == read.Point.value());
    CPPUNIT_ASSERT(entry.Proposal.value() == read.Proposal.value());
    CPPUNIT_ASSERT(read.ProposalOutOfBounds);
    CPPUNIT_ASSERT(read.PointStale);
    CPPUNIT_ASSERT(read.MaskStale);
    CPPUNIT_ASSERT(!read.Unlocked);
    CPPUNIT_ASSERT(read.Basis.has_value());
    CPPUNIT_ASSERT(entry.Basis->BaselinePoint == read.Basis->BaselinePoint);
    CPPUNIT_ASSERT(entry.Basis->FollowupPoint == read.Basis->FollowupPoint);
    CPPUNIT_ASSERT(entry.Basis->Snapshot == read.Basis->Snapshot);
    CPPUNIT_ASSERT(entry.AcceptedMask == read.AcceptedMask);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.75, read.OpacityBeforeStale.value(), 1e-6);

    const auto provenance = mitk::LongiTrack::ReadMaskProvenance(loadedLabel).value();
    CPPUNIT_ASSERT_EQUAL(std::string("owner/model"), provenance.ModelLocation);
    CPPUNIT_ASSERT_EQUAL(std::string("2.0"), provenance.ModelVersion);
    CPPUNIT_ASSERT(!provenance.TestTimeAugmentation);
  }

  void EmptyOptionalsRemoveTheirProperties()
  {
    auto label = mitk::Label::New(1, "Lesion 1");
    mitk::LongiTrack::LesionEntry entry;
    entry.Point = MakePoint(1, 2, 3);
    entry.Proposal = MakePoint(1, 2, 3);
    entry.Basis = mitk::LongiTrack::MaskBasis{ MakePoint(0, 0, 0), MakePoint(1, 1, 1), { 1u, "0" } };
    entry.AcceptedMask = mitk::LongiTrack::MaskSnapshot{ 1u, "0" };
    mitk::LongiTrack::WriteLesionEntry(entry, label);

    entry.Point.reset();
    entry.Proposal.reset();
    entry.Basis.reset();
    entry.AcceptedMask.reset();
    mitk::LongiTrack::WriteLesionEntry(entry, label);

    const auto read = mitk::LongiTrack::ReadLesionEntry(label);
    CPPUNIT_ASSERT(!read.Point.has_value());
    CPPUNIT_ASSERT(!read.Proposal.has_value());
    CPPUNIT_ASSERT(!read.Basis.has_value());
    CPPUNIT_ASSERT(!read.AcceptedMask.has_value());
    CPPUNIT_ASSERT(!mitk::LongiTrack::ReadMaskProvenance(label).has_value());
  }

  void IncompleteBasisIsRejected()
  {
    auto label = mitk::Label::New(1, "Lesion 1");
    mitk::LongiTrack::WriteLesionEntry({}, label);
    label->SetProperty("org.mitk.longitrack.maskBasis.hash", mitk::StringProperty::New("0"));

    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::ReadLesionEntry(label), mitk::LongiTrack::Exception);
    CPPUNIT_ASSERT(!mitk::LongiTrack::HasLesionEntry(mitk::Label::New(2, "plain")));

    auto onlyFollowup = mitk::Label::New(3, "Lesion 3");
    mitk::LongiTrack::WriteLesionEntry({}, onlyFollowup);
    onlyFollowup->SetProperty("org.mitk.longitrack.maskBasis.followupPoint", mitk::Point3dProperty::New(MakePoint(1, 1, 1)));
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::ReadLesionEntry(onlyFollowup), mitk::LongiTrack::Exception);

    auto halfAccepted = mitk::Label::New(4, "Lesion 4");
    mitk::LongiTrack::WriteLesionEntry({}, halfAccepted);
    halfAccepted->SetProperty("org.mitk.longitrack.acceptedMask.voxels", mitk::UIntProperty::New(1u));
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::ReadLesionEntry(halfAccepted), mitk::LongiTrack::Exception);
  }

  void AMissingFlagMakesTheRecordMalformed()
  {
    for (const std::string flag : { "proposalOutOfBounds", "pointStale", "maskStale", "unlocked" })
    {
      auto label = mitk::Label::New(1, "Lesion 1");
      mitk::LongiTrack::WriteLesionEntry({}, label);
      label->RemoveProperty("org.mitk.longitrack." + flag);

      CPPUNIT_ASSERT_THROW_MESSAGE(flag, mitk::LongiTrack::ReadLesionEntry(label), mitk::LongiTrack::Exception);
    }

    auto label = mitk::Label::New(1, "Lesion 1");
    mitk::LongiTrack::WriteMaskProvenance(mitk::LongiTrack::MakeMaskProvenance("/srv/models/lt@1.0", true), label);
    label->RemoveProperty("org.mitk.longitrack.provenance.testTimeAugmentation");
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::ReadMaskProvenance(label), mitk::LongiTrack::Exception);

    auto withoutProvenance = mitk::Label::New(2, "Lesion 2");
    CPPUNIT_ASSERT(!mitk::LongiTrack::ReadMaskProvenance(withoutProvenance).has_value());
  }

  void BasisFromItsOwnTimepointHasNoFollowupPoint()
  {
    auto label = mitk::Label::New(1, "Lesion 1");
    mitk::LongiTrack::LesionEntry entry;
    entry.Point = MakePoint(1, 2, 3);
    entry.Basis = mitk::LongiTrack::MaskBasis{ MakePoint(1, 2, 3), MakePoint(4, 4, 4), { 1u, "0" } };
    mitk::LongiTrack::WriteLesionEntry(entry, label);

    entry.Basis->FollowupPoint.reset();
    mitk::LongiTrack::WriteLesionEntry(entry, label);

    const auto read = mitk::LongiTrack::ReadLesionEntry(label);
    CPPUNIT_ASSERT(read.Basis.has_value());
    CPPUNIT_ASSERT(MakePoint(1, 2, 3) == read.Basis->BaselinePoint);
    CPPUNIT_ASSERT_MESSAGE("rewriting drops the follow-up point of the earlier basis", !read.Basis->FollowupPoint.has_value());
  }

  void StateNamesRoundTrip()
  {
    using mitk::LongiTrack::PointState;
    for (const auto state : { PointState::Prompted, PointState::Proposed, PointState::NoProposal, PointState::Accepted,
                              PointState::Absent, PointState::NotAssessable })
    {
      CPPUNIT_ASSERT(state == mitk::LongiTrack::PointStateFromString(mitk::LongiTrack::ToString(state)));
    }

    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::PointStateFromString("Skipped"), mitk::LongiTrack::Exception);
  }

  void ProvenanceSplitsTheVersion()
  {
    auto provenance = mitk::LongiTrack::MakeMaskProvenance("", true);
    CPPUNIT_ASSERT_EQUAL(std::string("backend default"), provenance.ModelLocation);
    CPPUNIT_ASSERT_EQUAL(std::string("backend default"), provenance.ModelVersion);

    provenance = mitk::LongiTrack::MakeMaskProvenance("ykirchhoff/LongiTrack", true);
    CPPUNIT_ASSERT_EQUAL(std::string("ykirchhoff/LongiTrack"), provenance.ModelLocation);
    CPPUNIT_ASSERT_EQUAL(std::string("backend default"), provenance.ModelVersion);

    provenance = mitk::LongiTrack::MakeMaskProvenance("/srv/models/lt@1.10.2", true);
    CPPUNIT_ASSERT_EQUAL(std::string("/srv/models/lt"), provenance.ModelLocation);
    CPPUNIT_ASSERT_EQUAL(std::string("1.10.2"), provenance.ModelVersion);

    provenance = mitk::LongiTrack::MakeMaskProvenance("/srv/user@host/model", true);
    CPPUNIT_ASSERT_EQUAL(std::string("/srv/user@host/model"), provenance.ModelLocation);
    CPPUNIT_ASSERT_EQUAL(std::string("backend default"), provenance.ModelVersion);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackLesionEntry)
