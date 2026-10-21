/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackPairOverview.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

namespace
{
  using mitk::LongiTrack::LesionAction;
  using mitk::LongiTrack::Phase;
  using Timepoints = std::vector<std::size_t>;

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 8u, 8u, 4u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);
    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<short*>(accessor.GetData()), 8 * 8 * 4, short(0));
    }

    mitk::Point3D origin;
    origin.Fill(0.0);
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);

    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(image);
    storage->Add(node);
    return node;
  }

  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  mitk::Image::Pointer FullMask()
  {
    auto mask = mitk::Image::New();
    unsigned int dim[3] = { 8u, 8u, 4u };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);
    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(voxels, 8 * 8 * 4, mitk::Label::PixelType(0));
    voxels[0] = 1;
    return mask;
  }
}

/** The tracking view's table, actions, hint, progress and phase, derived from the case. */
class mitkLongiTrackPairOverviewTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackPairOverviewTestSuite);
  MITK_TEST(RowsListActiveLesionsFirst);
  MITK_TEST(RowsCarryTheFlags);
  MITK_TEST(ActionsFollowTheStateTable);
  MITK_TEST(UnlockAndCorrectOfferBothTimepoints);
  MITK_TEST(PhaseFollowsTheWorkLeft);
  MITK_TEST(ProgressCountsThePair);
  MITK_TEST(HintsNameTheNextStep);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;

  mitk::LongiTrack::LesionUID Accepted(std::size_t pair, double x)
  {
    const auto lesion = m_Case->Prompt(pair, MakePoint(x, 1, 10.0 * pair));
    m_Case->ApplyPropagation(pair, { { lesion, MakePoint(x, 1, 10.0 * pair + 10) } });
    m_Case->Accept(lesion, pair + 1);
    return lesion;
  }

  void Segment(const mitk::LongiTrack::SegmentationRequest& request)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_TempPath));
    }

    const mitk::LongiTrack::ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    std::optional<mitk::LongiTrack::TimepointMask> followup;
    if (request.FollowupPoint.has_value())
      followup = mitk::LongiTrack::TimepointMask{ FullMask(), bounds, m_Scans[request.Pair + 1].get() };

    std::optional<mitk::LongiTrack::TimepointMask> baseline;
    if (request.SegmentBaseline)
      baseline = mitk::LongiTrack::TimepointMask{ FullMask(), bounds, m_Scans[request.Pair].get() };

    m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MakeMaskProvenance("", true));
  }

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackPairOverviewTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
    m_Case = mitk::LongiTrack::Case::Create(m_Storage,
      { AddImage(m_Storage, "A", 0.0), AddImage(m_Storage, "B", 10.0), AddImage(m_Storage, "C", 20.0) }, "patient");
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void RowsListActiveLesionsFirst()
  {
    const auto pendingInPair1 = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { pendingInPair1, MakePoint(1, 1, 10) } });
    const auto active = m_Case->Prompt(1, MakePoint(2, 2, 10));
    const auto startsLater = m_Case->Prompt(1, MakePoint(3, 3, 10));
    (void)startsLater;

    const auto rows = mitk::LongiTrack::GetLesionRows(*m_Case, 1);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), rows.size());
    CPPUNIT_ASSERT_EQUAL(active, rows[0].Lesion);
    CPPUNIT_ASSERT(!rows[0].Inactive);
    CPPUNIT_ASSERT_EQUAL(pendingInPair1, rows[2].Lesion);
    CPPUNIT_ASSERT(rows[2].Inactive);

    const auto pair0 = mitk::LongiTrack::GetLesionRows(*m_Case, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), pair0.size());
    CPPUNIT_ASSERT_MESSAGE("a lesion starting on the follow-up has no work in the pair", pair0.back().Inactive);
  }

  void RowsCarryTheFlags()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->Unlock(lesion, 0);

    auto row = mitk::LongiTrack::GetLesionRows(*m_Case, 0).front();
    CPPUNIT_ASSERT(row.PointStale);
    CPPUNIT_ASSERT(row.MaskStale);
    CPPUNIT_ASSERT(!row.EditedByHand);
    CPPUNIT_ASSERT(!row.Inactive);
  }

  void ActionsFollowTheStateTable()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto timepointsOf = [&](LesionAction action) { return mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, action); };

    CPPUNIT_ASSERT(timepointsOf(LesionAction::Accept).empty());
    CPPUNIT_ASSERT(timepointsOf(LesionAction::Absent).empty());
    CPPUNIT_ASSERT(Timepoints({ 0 }) == timepointsOf(LesionAction::Unlock));
    CPPUNIT_ASSERT(Timepoints({ 0 }) == timepointsOf(LesionAction::Delete));

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(LesionAction::Accept));
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(LesionAction::Absent));
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(LesionAction::NotAssessable));
    CPPUNIT_ASSERT(timepointsOf(LesionAction::Place).empty());

    m_Case->ApplyPropagation(0, {});
    m_Case->MarkNotAssessable(lesion, 1);
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(LesionAction::Unskip));
    CPPUNIT_ASSERT(timepointsOf(LesionAction::Accept).empty());

    m_Case->Unskip(lesion, 1);
    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(LesionAction::Resegment));
    CPPUNIT_ASSERT(timepointsOf(LesionAction::Repropagate).empty());
    CPPUNIT_ASSERT(timepointsOf(LesionAction::Correct).empty());

    const auto none = m_Case->Prompt(0, MakePoint(2, 2, 0));
    m_Case->ApplyPropagation(0, { { none, std::nullopt } });
    CPPUNIT_ASSERT(Timepoints({ 1 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, none, 0, LesionAction::Place));

    // A pending lesion offers nothing but Delete in the next pair.
    const auto pending = m_Case->Prompt(0, MakePoint(3, 3, 0));
    m_Case->ApplyPropagation(0, { { pending, MakePoint(3, 3, 10) } });
    for (const auto action : { LesionAction::Accept, LesionAction::Unlock, LesionAction::Resegment, LesionAction::Correct })
      CPPUNIT_ASSERT(mitk::LongiTrack::GetActionTimepoints(*m_Case, pending, 1, action).empty());
    CPPUNIT_ASSERT(!mitk::LongiTrack::GetActionTimepoints(*m_Case, pending, 1, LesionAction::Delete).empty());
  }

  void UnlockAndCorrectOfferBothTimepoints()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());

    CPPUNIT_ASSERT(Timepoints({ 0, 1 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, LesionAction::Unlock));
    CPPUNIT_ASSERT(Timepoints({ 0, 1 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, LesionAction::Correct));

    m_Case->Unlock(lesion, 0);
    CPPUNIT_ASSERT_MESSAGE("Accept confirms the unlocked start first",
      Timepoints({ 0 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, LesionAction::Accept));
  }

  void PhaseFollowsTheWorkLeft()
  {
    CPPUNIT_ASSERT(Phase::Prompt == mitk::LongiTrack::GetPhase(*m_Case, 0));

    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    CPPUNIT_ASSERT(Phase::Propagate == mitk::LongiTrack::GetPhase(*m_Case, 0));

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    CPPUNIT_ASSERT(Phase::Verify == mitk::LongiTrack::GetPhase(*m_Case, 0));

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(Phase::Segment == mitk::LongiTrack::GetPhase(*m_Case, 0));

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT(Phase::Review == mitk::LongiTrack::GetPhase(*m_Case, 0));
  }

  void ProgressCountsThePair()
  {
    const auto segmented = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    this->Accepted(0, 2);
    const auto absent = m_Case->Prompt(0, MakePoint(3, 1, 0));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    m_Case->Prompt(0, MakePoint(4, 1, 0));

    auto progress = mitk::LongiTrack::GetPairProgress(*m_Case, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), progress.Verified);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), progress.Segmented);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), progress.Stale);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), progress.Pending);

    m_Case->Unlock(segmented, 1);
    progress = mitk::LongiTrack::GetPairProgress(*m_Case, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), progress.Stale);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), progress.Verified);

    const auto next = mitk::LongiTrack::GetPairProgress(*m_Case, 1);
    CPPUNIT_ASSERT_MESSAGE("the unlocked lesion is pending in the next pair", next.Pending >= 1);
  }

  void HintsNameTheNextStep()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, lesion, 0).find("Propagate") != std::string::npos);

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    CPPUNIT_ASSERT_EQUAL(std::string("Drag the cyan point to correct it, then Accept."), mitk::LongiTrack::GetHint(*m_Case, lesion, 0));
    CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, lesion, 1).find("Pending") != std::string::npos);

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, lesion, 0).find("Segment") != std::string::npos);

    for (const bool absent : { true, false })
    {
      const auto ended = m_Case->Prompt(0, MakePoint(absent ? 5 : 7, 5, 0));
      m_Case->ApplyPropagation(0, { { ended, std::nullopt } });
      if (absent)
        m_Case->MarkAbsent(ended, 1);
      else
        m_Case->MarkNotAssessable(ended, 1);

      CPPUNIT_ASSERT_MESSAGE("the start still gets its mask", mitk::LongiTrack::GetHint(*m_Case, ended, 0).find("Segment") != std::string::npos);
      CPPUNIT_ASSERT(Phase::Segment == mitk::LongiTrack::GetPhase(*m_Case, 0));

      const auto requests = m_Case->GetSegmentationRequests(0);
      for (const auto& request : requests)
        this->Segment(request);

      CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, ended, 0).find("Un-skip") != std::string::npos);
    }
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackPairOverview)
