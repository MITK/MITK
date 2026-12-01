/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExceptions.h>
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
  MITK_TEST(ActionsFollowTheStateTable);
  MITK_TEST(UnlockAndCorrectOfferBothTimepoints);
  MITK_TEST(PhaseFollowsTheWorkLeft);
  MITK_TEST(ProgressCountsThePair);
  MITK_TEST(VerificationIsCountedPerLesion);
  MITK_TEST(RowsNameTheSegmentationWorkLeft);
  MITK_TEST(StaleMaskHintSaysWhy);
  MITK_TEST(HintsNameTheNextStep);
  MITK_TEST(EveryStepHasItsHint);
  MITK_TEST(StaleProposalHintNamesPropagate);
  MITK_TEST(StaleEndedHintOffersToKeepTheDecision);
  MITK_TEST(ADecisionUnderReviewIsVerificationWork);
  MITK_TEST(ClippedProposalHintSaysWhy);
  MITK_TEST(GlyphsAndStepsFollowALesionThroughThePair);
  MITK_TEST(GlyphsAndStepsOfOtherEndings);
  MITK_TEST(InactiveRowsSayWhy);
  MITK_TEST(OpenWorkIsWhatIsNotComplete);
  MITK_TEST(AStaleMaskIsOpenWorkOfThePairThatOwnsIt);
  MITK_TEST(AStartMaskBelongsToThePairItStarts);
  MITK_TEST(OpenWorkIsCountedPerPair);
  MITK_TEST(MasksAreReviewedInThePairThatOwnsThem);
  MITK_TEST(ReviewIsCountedPerMask);
  MITK_TEST(VolumesShowFromTheReviewOn);
  MITK_TEST(PhaseWaitsForAnUnlockedStart);
  MITK_TEST(ALesionWithoutProposalWaitsForAPoint);
  MITK_TEST(AnUnlockedStartIsNotPending);
  MITK_TEST(CorrectNeedsACurrentMask);
  MITK_TEST(HintOfALesionOutsideThePair);
  CPPUNIT_TEST_SUITE_END();

  mitk::LongiTrack::LesionRow RowOf(const LesionUID& lesion, std::size_t pair) const
  {
    const auto rows = mitk::LongiTrack::GetLesionRows(*m_Case, pair);
    const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& candidate) { return candidate.Lesion == lesion; });
    CPPUNIT_ASSERT(rows.end() != row);
    return *row;
  }

  void CheckRow(const LesionUID& lesion, std::size_t pair, mitk::LongiTrack::EntryGlyph baseline, mitk::LongiTrack::EntryGlyph followup,
    mitk::LongiTrack::NextStep step, const std::string& when) const
  {
    const auto row = this->RowOf(lesion, pair);
    CPPUNIT_ASSERT_MESSAGE(when + ": baseline glyph", baseline == mitk::LongiTrack::GetBaselineGlyph(row));
    CPPUNIT_ASSERT_MESSAGE(when + ": follow-up glyph", followup == mitk::LongiTrack::GetFollowupGlyph(row));
    CPPUNIT_ASSERT_MESSAGE(when + ": next step", step == mitk::LongiTrack::GetNextStep(row));
    CPPUNIT_ASSERT_MESSAGE(when + ": complete", (mitk::LongiTrack::NextStep::None == step) == mitk::LongiTrack::IsComplete(row));
  }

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

    m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MaskProvenance{ "", "", "", true });
  }

  /** Accepts every mask the pair owns of the lesion. */
  void AcceptMasks(const LesionUID& lesion, std::size_t pair)
  {
    for (const auto timepoint : mitk::LongiTrack::GetOwnedMasks(*m_Case, lesion, pair))
      m_Case->AcceptMask(lesion, timepoint);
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

    this->AcceptMasks(lesion, 0);
    CPPUNIT_ASSERT(Phase::Done == mitk::LongiTrack::GetPhase(*m_Case, 0));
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
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), progress.Reviewed);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), progress.Stale);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), progress.Pending);

    this->AcceptMasks(segmented, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 0).Reviewed);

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
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, first, 0), "Verify 1 of 3: "));

    m_Case->Accept(first, 1);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, second, 0), "Verify 2 of 3: "));
    CPPUNIT_ASSERT_MESSAGE("a verified lesion's hint has no count", !startsWith(mitk::LongiTrack::GetHint(*m_Case, first, 0), "Verify"));

    m_Case->MarkAbsent(second, 1);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, third, 0), "Verify 3 of 3: "));

    // Work on both of a lesion's points counts once.
    m_Case->Unlock(first, 0);
    const auto rows = mitk::LongiTrack::GetLesionRows(*m_Case, 0);
    const auto firstRow = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.Lesion == first; });
    CPPUNIT_ASSERT(mitk::LongiTrack::HasVerificationWork(*firstRow));
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, third, 0), "Verify 2 of 3: "));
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

      CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, ended, 0).find("Accept the mask") != std::string::npos);

      this->AcceptMasks(ended, 0);
      CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, ended, 0).find("Un-skip") != std::string::npos);
    }
  }

  /** One lesion per state, each hint checked by the sentence that tells it from the others. */
  void EveryStepHasItsHint()
  {
    const auto check = [this](const LesionUID& lesion, std::size_t pair, const std::string& phrase)
      {
        const auto hint = mitk::LongiTrack::GetHint(*m_Case, lesion, pair);
        CPPUNIT_ASSERT_MESSAGE(phrase + " | " + hint, std::string::npos != hint.find(phrase));
      };
    const auto withoutProposal = [this](double x)
      {
        const auto lesion = m_Case->Prompt(0, MakePoint(x, 1, 0));
        m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
        return lesion;
      };
    const auto moveTheStart = [this](const LesionUID& lesion, double x)
      {
        m_Case->Unlock(lesion, 0);
        m_Case->MovePoint(lesion, 0, MakePoint(x, 2, 0));
        m_Case->Accept(lesion, 0);
      };
    const auto segment = [this](const LesionUID& lesion)
      {
        for (const auto& request : m_Case->GetSegmentationRequests(0))
        {
          if (request.Lesion == lesion)
            this->Segment(request);
        }
      };

    const auto prompted = m_Case->Prompt(0, MakePoint(1, 1, 0));
    check(prompted, 0, "Propagate to get a proposal on the follow-up.");
    check(prompted, 1, "The lesion has no point in this pair.");

    const auto unlocked = this->Accepted(0, 2);
    m_Case->Unlock(unlocked, 0);
    check(unlocked, 0, "Shift+click or drag the point to its place on the baseline");

    const auto proposed = m_Case->Prompt(0, MakePoint(3, 1, 0));
    m_Case->ApplyPropagation(0, { { proposed, MakePoint(3, 1, 10) } });
    check(proposed, 1, "Pending: verify the lesion in the previous pair first.");

    const auto staleProposal = m_Case->Prompt(0, MakePoint(4, 1, 0));
    m_Case->ApplyPropagation(0, { { staleProposal, MakePoint(4, 1, 10) } });
    moveTheStart(staleProposal, 4);
    check(staleProposal, 0, "The proposal is outdated because an earlier point changed");

    const auto noProposal = withoutProposal(5);
    check(noProposal, 0, "No proposal: Shift+click the lesion on the follow-up");

    const auto pointSet = withoutProposal(6);
    m_Case->MovePoint(pointSet, 1, MakePoint(6, 1, 10));
    check(pointSet, 0, "Accept the point you set");

    const auto staleNoProposal = withoutProposal(7);
    moveTheStart(staleNoProposal, 7);
    check(staleNoProposal, 0, "An earlier point changed since the backend found no proposal");

    const auto ended = withoutProposal(8);
    m_Case->MarkAbsent(ended, 1);
    check(ended, 0, "Absent: the chain ends here. Segment computes the lesion's mask on the baseline");
    check(ended, 1, "The lesion's chain ended on an earlier timepoint.");

    const auto staleAccepted = this->Accepted(0, 9);
    moveTheStart(staleAccepted, 9);
    check(staleAccepted, 0, "The point was accepted before the start moved");

    const auto accepted = this->Accepted(0, 10);
    check(accepted, 0, "Segment the accepted lesions to compute their masks.");
    segment(accepted);
    check(accepted, 0, "Accept the mask, correct it, or segment again.");
    this->AcceptMasks(accepted, 0);
    check(accepted, 0, "The masks are accepted.");
  }

  void StaleProposalHintNamesPropagate()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(2, 1, 0));
    m_Case->Accept(lesion, 0);

    const auto followup = m_Case->GetEntry(lesion, 1);
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::Proposed == followup->State && followup->PointStale);

    // Re-propagate is offered only for an Accepted or ended follow-up; a
    // stale proposal is a propagation input again.
    const auto hint = mitk::LongiTrack::GetHint(*m_Case, lesion, 0);
    CPPUNIT_ASSERT_MESSAGE(hint, hint.find("Propagate") != std::string::npos);
    CPPUNIT_ASSERT_MESSAGE(hint, hint.find("Re-propagate") == std::string::npos);
    CPPUNIT_ASSERT_MESSAGE("a stale proposal waits for Propagate, not for a decision",
      !mitk::LongiTrack::HasVerificationWork(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT_MESSAGE(hint, 0 != hint.rfind("Verify", 0));

    // A point the user moves after the start moved is no longer stale.
    m_Case->MovePoint(lesion, 1, MakePoint(3, 1, 10));
    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::VerifyPoint == mitk::LongiTrack::GetNextStep(this->RowOf(lesion, 0)));
  }

  void StaleEndedHintOffersToKeepTheDecision()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    m_Case->MarkAbsent(lesion, 1);
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(2, 1, 0));
    m_Case->Accept(lesion, 0);

    CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 1));

    // Keeping the decision needs no backend; a new proposal is one choice of several.
    const auto hint = mitk::LongiTrack::GetHint(*m_Case, lesion, 0);
    CPPUNIT_ASSERT_MESSAGE(hint, hint.find("Absent again to keep it") != std::string::npos);
    CPPUNIT_ASSERT_MESSAGE(hint, 0 == hint.rfind("Verify ", 0));
  }

  void ADecisionUnderReviewIsVerificationWork()
  {
    using Timepoints = std::vector<std::size_t>;

    const auto accepted = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    const auto absent = m_Case->Prompt(0, MakePoint(3, 1, 0));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), mitk::LongiTrack::GetPairProgress(*m_Case, 0).Verified);

    for (const auto& lesion : { accepted, absent })
    {
      m_Case->Unlock(lesion, 0);
      CPPUNIT_ASSERT_MESSAGE("the start comes first", !m_Case->IsUnderReview(lesion, 1));
      m_Case->Accept(lesion, 0);
      CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 1));
      CPPUNIT_ASSERT(mitk::LongiTrack::HasVerificationWork(this->RowOf(lesion, 0)));
    }

    const auto progress = mitk::LongiTrack::GetPairProgress(*m_Case, 0);
    CPPUNIT_ASSERT_MESSAGE("a decision under review is no longer verified", 0 == progress.Verified);
    CPPUNIT_ASSERT(Phase::Verify == mitk::LongiTrack::GetPhase(*m_Case, 0));

    const auto timepointsOf = [&](const LesionUID& lesion, LesionAction action)
      {
        return mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, action);
      };
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(accepted, LesionAction::Accept));
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(accepted, LesionAction::Absent));
    CPPUNIT_ASSERT_MESSAGE("an absent lesion has no point to accept", timepointsOf(absent, LesionAction::Accept).empty());
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(absent, LesionAction::Absent));
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(absent, LesionAction::NotAssessable));
    CPPUNIT_ASSERT(Timepoints({ 1 }) == timepointsOf(absent, LesionAction::Repropagate));
  }

  void ClippedProposalHintSaysWhy()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10), true } });
    CPPUNIT_ASSERT(mitk::LongiTrack::GetHint(*m_Case, lesion, 0).find("outside the follow-up's field of view") != std::string::npos);

    m_Case->MovePoint(lesion, 1, MakePoint(2, 1, 10));
    CPPUNIT_ASSERT_MESSAGE("the user's own point needs no warning",
      mitk::LongiTrack::GetHint(*m_Case, lesion, 0).find("field of view") == std::string::npos);
  }

  void GlyphsAndStepsFollowALesionThroughThePair()
  {
    using Glyph = mitk::LongiTrack::EntryGlyph;
    using Step = mitk::LongiTrack::NextStep;

    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Undefined, Step::Propagate, "prompted");

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Open, Step::VerifyPoint, "propagated");

    m_Case->Accept(lesion, 1);
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Accepted, Step::Segment, "accepted");

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Accepted, Step::ReviewMask, "segmented");

    this->AcceptMasks(lesion, 0);
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Accepted, Step::None, "masks accepted");

    m_Case->Unlock(lesion, 1);
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Open, Step::VerifyPoint, "follow-up unlocked");

    m_Case->Accept(lesion, 1);
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Accepted, Step::Segment, "follow-up accepted again");

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->Unlock(lesion, 0);
    this->CheckRow(lesion, 0, Glyph::Open, Glyph::Accepted, Step::AcceptStart, "start unlocked");

    m_Case->Accept(lesion, 0);
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Accepted, Step::Reverify, "start accepted");

    m_Case->Accept(lesion, 1);
    this->CheckRow(lesion, 0, Glyph::Accepted, Glyph::Accepted, Step::Segment, "follow-up point kept");
  }

  void GlyphsAndStepsOfOtherEndings()
  {
    using Glyph = mitk::LongiTrack::EntryGlyph;
    using Step = mitk::LongiTrack::NextStep;

    const auto none = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto clipped = m_Case->Prompt(0, MakePoint(2, 1, 0));
    const auto ended = m_Case->Prompt(0, MakePoint(3, 1, 0));
    m_Case->ApplyPropagation(0, { { none, std::nullopt }, { clipped, MakePoint(2, 1, 10), true }, { ended, std::nullopt } });

    this->CheckRow(none, 0, Glyph::Accepted, Glyph::Undefined, Step::SetPoint, "no proposal");
    this->CheckRow(clipped, 0, Glyph::Accepted, Glyph::Open, Step::CheckOutsideFieldOfView, "clipped proposal");

    m_Case->MovePoint(none, 1, MakePoint(1, 1, 10));
    this->CheckRow(none, 0, Glyph::Accepted, Glyph::Open, Step::AcceptPoint, "point set");

    m_Case->MarkNotAssessable(clipped, 1);
    this->CheckRow(clipped, 0, Glyph::Accepted, Glyph::NotAssessable, Step::Segment, "not assessable, start without mask");

    m_Case->MarkAbsent(ended, 1);
    this->CheckRow(ended, 0, Glyph::Accepted, Glyph::Absent, Step::Segment, "absent, start without mask");

    for (const auto& request : m_Case->GetSegmentationRequests(0))
    {
      if (request.Lesion == ended)
        this->Segment(request);
    }
    this->CheckRow(ended, 0, Glyph::Accepted, Glyph::Absent, Step::ReviewMask, "absent, start segmented");

    m_Case->AcceptMask(ended, 0);
    this->CheckRow(ended, 0, Glyph::Accepted, Glyph::Absent, Step::None, "absent, start's mask accepted");

    m_Case->Unlock(ended, 0);
    m_Case->Accept(ended, 0);
    CPPUNIT_ASSERT_MESSAGE("keeping a decision needs no backend", !mitk::LongiTrack::IsBackendStep(mitk::LongiTrack::GetNextStep(this->RowOf(ended, 0))));
    this->CheckRow(ended, 0, Glyph::Accepted, Glyph::Absent, Step::Reverify, "absent before the start moved");
    CPPUNIT_ASSERT(mitk::LongiTrack::IsBackendStep(Step::Segment));
    CPPUNIT_ASSERT(!mitk::LongiTrack::IsBackendStep(Step::AcceptPoint));
  }

  void InactiveRowsSayWhy()
  {
    using Glyph = mitk::LongiTrack::EntryGlyph;
    using Step = mitk::LongiTrack::NextStep;

    const auto pending = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto ended = m_Case->Prompt(0, MakePoint(2, 1, 0));
    m_Case->ApplyPropagation(0, { { pending, MakePoint(1, 1, 10) }, { ended, std::nullopt } });
    m_Case->MarkAbsent(ended, 1);
    const auto later = m_Case->Prompt(1, MakePoint(3, 1, 10));

    this->CheckRow(pending, 1, Glyph::Open, Glyph::None, Step::Pending, "pending");
    this->CheckRow(ended, 1, Glyph::Absent, Glyph::None, Step::Ended, "ended");
    this->CheckRow(later, 0, Glyph::None, Glyph::Accepted, Step::StartsLater, "starts later");

    CPPUNIT_ASSERT_EQUAL(std::string("Pending in TP1 -> TP2"), mitk::LongiTrack::ToString(Step::Pending, 1));
    CPPUNIT_ASSERT_EQUAL(std::string("Ended at TP2"), mitk::LongiTrack::ToString(Step::Ended, 1));
    CPPUNIT_ASSERT_EQUAL(std::string("Starts on TP2"), mitk::LongiTrack::ToString(Step::StartsLater, 0));
    CPPUNIT_ASSERT(mitk::LongiTrack::ToString(Step::None, 0).empty());
  }

  void OpenWorkIsWhatIsNotComplete()
  {
    const auto check = [this](const LesionUID& lesion, std::size_t pair, bool open, const std::string& when)
      {
        const auto row = this->RowOf(lesion, pair);
        CPPUNIT_ASSERT_MESSAGE(when, open == mitk::LongiTrack::HasOpenWork(row));
        CPPUNIT_ASSERT_MESSAGE(when + ": the table agrees", row.Inactive || open != mitk::LongiTrack::IsComplete(row));
      };

    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    check(lesion, 0, true, "prompted");

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 10) } });
    check(lesion, 0, true, "propagated");
    check(lesion, 1, false, "pending in the next pair");

    m_Case->Accept(lesion, 1);
    check(lesion, 0, true, "accepted");
    check(lesion, 1, true, "the next pair's start");

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    check(lesion, 0, true, "segmented, masks to review");

    this->AcceptMasks(lesion, 0);
    check(lesion, 0, false, "masks accepted");

    m_Case->Unlock(lesion, 0);
    check(lesion, 0, true, "start unlocked");
  }

  void AStaleMaskIsOpenWorkOfThePairThatOwnsIt()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(1, 1, 20) } });
    m_Case->Accept(lesion, 2);
    this->Segment(m_Case->GetSegmentationRequests(1).front());

    // TP2 is unlocked and accepted again in TP1 -> TP2. Its follow-up in
    // TP2 -> TP3 is kept and segmented again, but TP2's own mask stays stale.
    m_Case->Unlock(lesion, 1);
    m_Case->Accept(lesion, 1);
    m_Case->Accept(lesion, 2);
    this->Segment(m_Case->GetSegmentationRequests(1).front());
    this->AcceptMasks(lesion, 1);

    const auto later = this->RowOf(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("TP2's mask is stale", m_Case->GetEntry(lesion, 1)->MaskStale);
    CPPUNIT_ASSERT(mitk::LongiTrack::IsComplete(later));
    CPPUNIT_ASSERT_MESSAGE("nothing is left to do in TP2 -> TP3", !mitk::LongiTrack::HasOpenWork(later));
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a complete lesion counts as verified, which tells a done pair from an empty one",
      std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 1).Verified);

    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::Segment == mitk::LongiTrack::GetNextStep(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 0));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("stale counts where it is open work", std::size_t(0), mitk::LongiTrack::GetPairProgress(*m_Case, 1).Stale);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 0).Stale);
  }

  void AStartMaskBelongsToThePairItStarts()
  {
    using Timepoints = std::vector<std::size_t>;

    const auto lesion = this->Accepted(1, 1);
    this->Segment(m_Case->GetSegmentationRequests(1).front());
    CPPUNIT_ASSERT(Timepoints({ 1, 2 }) == mitk::LongiTrack::GetOwnedMasks(*m_Case, lesion, 1));
    CPPUNIT_ASSERT_MESSAGE("the earlier pair has no work on the start", mitk::LongiTrack::GetOwnedMasks(*m_Case, lesion, 0).empty());

    // Unlocking the follow-up makes the start's mask stale, which is open work of the pair that computes it.
    m_Case->Unlock(lesion, 2);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->MaskStale);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), mitk::LongiTrack::GetPairProgress(*m_Case, 0).Stale);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 1).Stale);
  }

  void OpenWorkIsCountedPerPair()
  {
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 0));

    const auto verified = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto proposed = m_Case->Prompt(0, MakePoint(2, 1, 0));
    m_Case->Prompt(0, MakePoint(3, 1, 0));
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 0));

    m_Case->ApplyPropagation(0, { { verified, MakePoint(1, 1, 10) }, { proposed, MakePoint(2, 1, 10) } });
    m_Case->Accept(verified, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("masks to review are open work", std::size_t(3), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 0));

    this->AcceptMasks(verified, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 0));

    // Pending lesions are no work of the later pair: their start waits.
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 1));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 1).Pending);

    // A decision under review is open again.
    m_Case->Unlock(verified, 0);
    m_Case->Accept(verified, 0);
    CPPUNIT_ASSERT(m_Case->IsUnderReview(verified, 1));
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), mitk::LongiTrack::GetOpenWorkCount(*m_Case, 0));
  }

  void MasksAreReviewedInThePairThatOwnsThem()
  {
    // Starts on TP1 and goes on to TP3: TP1's and TP2's masks belong to
    // TP1 -> TP2, TP3's to TP2 -> TP3.
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(1, 1, 20) } });
    m_Case->Accept(lesion, 2);
    this->Segment(m_Case->GetSegmentationRequests(1).front());

    CPPUNIT_ASSERT(Timepoints({ 0, 1 }) == mitk::LongiTrack::GetOwnedMasks(*m_Case, lesion, 0));
    CPPUNIT_ASSERT_MESSAGE("a continuing lesion's baseline mask belongs to the previous pair",
      Timepoints({ 2 }) == mitk::LongiTrack::GetOwnedMasks(*m_Case, lesion, 1));
    CPPUNIT_ASSERT(Timepoints({ 0, 1 }) == this->RowOf(lesion, 0).MasksToReview);
    CPPUNIT_ASSERT(Timepoints({ 2 }) == this->RowOf(lesion, 1).MasksToReview);
    CPPUNIT_ASSERT(Timepoints({ 0, 1 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, LesionAction::AcceptMask));

    // Correct is offered on every mask the pair shows; one the pair does not own is corrected in its owning pair.
    CPPUNIT_ASSERT(Timepoints({ 1, 2 }) == mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 1, LesionAction::Correct));
    CPPUNIT_ASSERT(std::optional<std::size_t>(0) == mitk::LongiTrack::GetOwningPair(*m_Case, lesion, 0));
    CPPUNIT_ASSERT(std::optional<std::size_t>(0) == mitk::LongiTrack::GetOwningPair(*m_Case, lesion, 1));
    CPPUNIT_ASSERT(std::optional<std::size_t>(1) == mitk::LongiTrack::GetOwningPair(*m_Case, lesion, 2));

    m_Case->AcceptMask(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("accepting the follow-up's mask leaves the start's", Timepoints({ 0 }) == this->RowOf(lesion, 0).MasksToReview);
    CPPUNIT_ASSERT_MESSAGE("TP2's mask is no work of TP2 -> TP3", Timepoints({ 2 }) == this->RowOf(lesion, 1).MasksToReview);

    m_Case->AcceptMask(lesion, 0);
    CPPUNIT_ASSERT(mitk::LongiTrack::IsComplete(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::ReviewMask == mitk::LongiTrack::GetNextStep(this->RowOf(lesion, 1)));
  }

  void ReviewIsCountedPerMask()
  {
    const auto starting = this->Accepted(0, 1);
    const auto ended = m_Case->Prompt(0, MakePoint(3, 1, 0));
    m_Case->ApplyPropagation(0, { { ended, std::nullopt } });
    m_Case->MarkAbsent(ended, 1);
    for (const auto& request : m_Case->GetSegmentationRequests(0))
      this->Segment(request);

    // L1 owns two masks, the absent lesion its start's mask.
    const auto startsWith = [](const std::string& text, const std::string& prefix) { return 0 == text.rfind(prefix, 0); };
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, starting, 0), "Review mask 1 of 3: "));

    m_Case->AcceptMask(starting, 0);
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, starting, 0), "Review mask 2 of 3: "));
    CPPUNIT_ASSERT(startsWith(mitk::LongiTrack::GetHint(*m_Case, ended, 0), "Review mask 2 of 3: "));

    m_Case->AcceptMask(starting, 1);
    m_Case->AcceptMask(ended, 0);
    CPPUNIT_ASSERT_MESSAGE("nothing to count once every mask is accepted", !startsWith(mitk::LongiTrack::GetHint(*m_Case, starting, 0), "Review"));
  }

  void VolumesShowFromTheReviewOn()
  {
    const auto lesion = this->Accepted(0, 1);
    CPPUNIT_ASSERT(!mitk::LongiTrack::ShowsVolumes(this->RowOf(lesion, 0)));

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    const auto reviewing = this->RowOf(lesion, 0);
    CPPUNIT_ASSERT_MESSAGE("values show during the review, in a row that is not complete",
      mitk::LongiTrack::ShowsVolumes(reviewing) && !mitk::LongiTrack::IsComplete(reviewing));

    this->AcceptMasks(lesion, 0);
    CPPUNIT_ASSERT(mitk::LongiTrack::ShowsVolumes(this->RowOf(lesion, 0)));

    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT(!mitk::LongiTrack::ShowsVolumes(this->RowOf(lesion, 0)));
  }

  void PhaseWaitsForAnUnlockedStart()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    this->AcceptMasks(lesion, 0);
    CPPUNIT_ASSERT(Phase::Done == mitk::LongiTrack::GetPhase(*m_Case, 0));

    m_Case->Unlock(lesion, 0);
    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::AcceptStart == mitk::LongiTrack::GetNextStep(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT_MESSAGE("the stale masks are no finished Segment step", Phase::Verify == mitk::LongiTrack::GetPhase(*m_Case, 0));
  }

  void ALesionWithoutProposalWaitsForAPoint()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::SetPoint == mitk::LongiTrack::GetNextStep(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT_MESSAGE("Propagate would find nothing again", Phase::Verify == mitk::LongiTrack::GetPhase(*m_Case, 0));

    // Once the start moved, the backend may find the lesion.
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(2, 1, 0));
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::Propagate == mitk::LongiTrack::GetNextStep(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT(Phase::Propagate == mitk::LongiTrack::GetPhase(*m_Case, 0));
    CPPUNIT_ASSERT(!mitk::LongiTrack::HasVerificationWork(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT(0 != mitk::LongiTrack::GetHint(*m_Case, lesion, 0).rfind("Verify", 0));
  }

  void AnUnlockedStartIsNotPending()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->Unlock(lesion, 0);
    CPPUNIT_ASSERT_MESSAGE("an unlocked start keeps its row active", !this->RowOf(lesion, 0).Inactive);

    const auto progress = mitk::LongiTrack::GetPairProgress(*m_Case, 0);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("pair 0 has no previous pair to wait in", std::size_t(0), progress.Pending);
    CPPUNIT_ASSERT(mitk::LongiTrack::HasVerificationWork(this->RowOf(lesion, 0)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a decision behind an unlocked start is not verified", std::size_t(0), progress.Verified);
  }

  void CorrectNeedsACurrentMask()
  {
    const auto lesion = this->Accepted(0, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());

    // Both masks turn stale: the follow-up's by its Unlock, the start's as computed with the follow-up's point.
    m_Case->Unlock(lesion, 1);
    m_Case->Accept(lesion, 1);

    CPPUNIT_ASSERT(mitk::LongiTrack::GetActionTimepoints(*m_Case, lesion, 0, LesionAction::Correct).empty());
    CPPUNIT_ASSERT_THROW_MESSAGE("a corrected stale mask could not be accepted", m_Case->AcceptMask(lesion, 1),
      mitk::LongiTrack::InvalidActionException);
  }

  void HintOfALesionOutsideThePair()
  {
    const auto waiting = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto later = m_Case->Prompt(1, MakePoint(3, 1, 10));

    const auto hint = mitk::LongiTrack::GetHint(*m_Case, waiting, 1);
    CPPUNIT_ASSERT_MESSAGE(hint, std::string::npos == hint.find("starts on the follow-up"));
    CPPUNIT_ASSERT(std::string::npos != mitk::LongiTrack::GetHint(*m_Case, later, 0).find("starts on the follow-up"));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackPairOverview)
