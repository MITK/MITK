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
  using mitk::LongiTrack::LesionUID;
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
  MITK_TEST(VerificationIsCountedPerLesion);
  MITK_TEST(StatusNamesTheStateAndFlags);
  MITK_TEST(RowsNameTheSegmentationWorkLeft);
  MITK_TEST(StaleMaskHintSaysWhy);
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
    CPPUNIT_ASSERT_MESSAGE("without a point there is nothing to accept",
      mitk::LongiTrack::GetActionTimepoints(*m_Case, none, 0, LesionAction::Accept).empty());
    m_Case->MovePoint(none, 1, MakePoint(2, 2, 10));
    CPPUNIT_ASSERT(Timepoints({ 1 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, none, 0, LesionAction::Accept));

    // A start segmented alone can be segmented again.
    m_Case->MarkAbsent(none, 1);
    CPPUNIT_ASSERT(mitk::LongiTrack::GetActionTimepoints(*m_Case, none, 0, LesionAction::Resegment).empty());
    this->Segment(m_Case->GetSegmentationRequests(0).back());
    CPPUNIT_ASSERT(Timepoints({ 0 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, none, 0, LesionAction::Resegment));
    const auto again = m_Case->GetResegmentationRequest(none, 0);
    CPPUNIT_ASSERT(!again.FollowupPoint.has_value() && again.SegmentBaseline);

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

  void VerificationIsCountedPerLesion()
  {
    const auto first = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto second = m_Case->Prompt(0, MakePoint(2, 1, 0));
    const auto third = m_Case->Prompt(0, MakePoint(3, 1, 0));
    m_Case->ApplyPropagation(0, { { first, MakePoint(1, 1, 10) }, { second, std::nullopt }, { third, MakePoint(3, 1, 10) } });

    const auto startsWith = [](const std::string& text, const std::string& prefix) { return 0 == text.rfind(prefix, 0); };
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), mitk::LongiTrack::GetPairProgress(*m_Case, 0).ToVerify);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, first, 0), "Verify 1 of 3: "));

    m_Case->Accept(first, 1);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, second, 0), "Verify 2 of 3: "));
    CPPUNIT_ASSERT_MESSAGE("a verified lesion's hint has no count", !startsWith(mitk::LongiTrack::GetHint(*m_Case, first, 0), "Verify"));

    m_Case->MarkAbsent(second, 1);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, third, 0), "Verify 3 of 3: "));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 0).ToVerify);

    // Work on both of a lesion's points counts once.
    m_Case->Unlock(first, 0);
    const auto rows = mitk::LongiTrack::GetLesionRows(*m_Case, 0);
    const auto firstRow = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.Lesion == first; });
    CPPUNIT_ASSERT(mitk::LongiTrack::HasVerificationWork(*firstRow));
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), mitk::LongiTrack::GetPairProgress(*m_Case, 0).ToVerify);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, third, 0), "Verify 2 of 3: "));
  }

  void StatusNamesTheStateAndFlags()
  {
    const auto statusOf = [this](const LesionUID& lesion, std::size_t pair)
      {
        for (const auto& row : mitk::LongiTrack::GetLesionRows(*m_Case, pair))
        {
          if (row.Lesion == lesion)
            return mitk::LongiTrack::GetStatus(row);
        }
        return std::string("missing");
      };

    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    CPPUNIT_ASSERT_EQUAL(std::string("to propagate"), statusOf(lesion, 0));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    CPPUNIT_ASSERT_EQUAL(std::string("proposed"), statusOf(lesion, 0));
    CPPUNIT_ASSERT_EQUAL(std::string("pending"), statusOf(lesion, 1));
    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(std::string("accepted"), statusOf(lesion, 0));
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT_EQUAL(std::string("segmented"), statusOf(lesion, 0));
    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(std::string("proposed, M"), statusOf(lesion, 0));
    m_Case->Accept(lesion, 1);
    m_Case->Unlock(lesion, 0);
    CPPUNIT_ASSERT_MESSAGE("unlocking the start makes the follow-up's point stale, too",
      std::string("unlocked, P, M") == statusOf(lesion, 0));

    const auto none = m_Case->Prompt(0, MakePoint(2, 1, 0));
    m_Case->ApplyPropagation(0, { { none, std::nullopt } });
    CPPUNIT_ASSERT_EQUAL(std::string("no proposal"), statusOf(none, 0));
    m_Case->MovePoint(none, 1, MakePoint(2, 1, 10));
    CPPUNIT_ASSERT_EQUAL(std::string("point set"), statusOf(none, 0));
    m_Case->MarkAbsent(none, 1);
    CPPUNIT_ASSERT_EQUAL(std::string("absent"), statusOf(none, 0));
    CPPUNIT_ASSERT_EQUAL(std::string("ended"), statusOf(none, 1));

    const auto later = m_Case->Prompt(1, MakePoint(3, 1, 10));
    CPPUNIT_ASSERT_EQUAL(std::string("starts on follow-up"), statusOf(later, 0));
  }

  void RowsNameTheSegmentationWorkLeft()
  {
    const auto lesion = this->Accepted(0, 1);
    const auto rowOf = [this](const LesionUID& wanted)
      {
        const auto rows = mitk::LongiTrack::GetLesionRows(*m_Case, 0);
        return *std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.Lesion == wanted; });
      };

    CPPUNIT_ASSERT(rowOf(lesion).NeedsSegmentation);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT(!rowOf(lesion).NeedsSegmentation);

    const auto absent = m_Case->Prompt(0, MakePoint(5, 1, 0));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    CPPUNIT_ASSERT_MESSAGE("an absent lesion's start still needs its mask", rowOf(absent).NeedsSegmentation);
  }

  void StaleMaskHintSaysWhy()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->Unlock(lesion, 1);
    m_Case->Accept(lesion, 1);

    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->MaskStale);
    CPPUNIT_ASSERT_EQUAL(std::string("The mask is outdated because a point changed: Segment to update it."),
      mitk::LongiTrack::GetHint(*m_Case, lesion, 0));
  }

  void HintsNameTheNextStep()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, lesion, 0).find("Propagate") != std::string::npos);

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    CPPUNIT_ASSERT_EQUAL(std::string("Verify 1 of 1: Shift+click the lesion on the follow-up to move the point there, or drag it. Then Accept."),
      mitk::LongiTrack::GetHint(*m_Case, lesion, 0));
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
