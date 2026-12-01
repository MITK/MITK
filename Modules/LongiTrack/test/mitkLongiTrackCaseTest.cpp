/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackExceptions.h>

#include <mitkIOUtil.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkImageWriteAccessor.h>
#include <mitkPropertyNameHelper.h>
#include <mitkSegmentationTaskList.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>
#include <mitkTemporoSpatialStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

#include <QStringList>

namespace
{
  using mitk::LongiTrack::Case;
  using mitk::LongiTrack::LesionUID;
  using mitk::LongiTrack::PointState;

  constexpr unsigned int SizeX = 12;
  constexpr unsigned int SizeY = 10;
  constexpr unsigned int SizeZ = 8;

  mitk::Image::Pointer BuildImage(double originZ)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { SizeX, SizeY, SizeZ };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    mitk::ImageWriteAccessor accessor(image);
    std::fill_n(static_cast<short*>(accessor.GetData()), SizeX * SizeY * SizeZ, short(0));

    mitk::Point3D origin;
    origin[0] = 0.0;
    origin[1] = 0.0;
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);
    return image;
  }

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ, const std::string& studyDate = {})
  {
    auto image = BuildImage(originZ);
    if (!studyDate.empty())
      image->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0020).c_str(), mitk::TemporoSpatialStringProperty::New(studyDate));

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

  /** A full-size backend mask with one voxel set at (x,y,z). */
  mitk::Image::Pointer BuildMask(unsigned int x, unsigned int y, unsigned int z)
  {
    auto mask = mitk::Image::New();
    unsigned int dim[3] = { SizeX, SizeY, SizeZ };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);

    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(voxels, SizeX * SizeY * SizeZ, mitk::Label::PixelType(0));
    voxels[(z * SizeY + y) * SizeX + x] = 1;
    return mask;
  }

  mitk::Label::PixelType VoxelAt(const mitk::MultiLabelSegmentation* segmentation, unsigned int x, unsigned int y, unsigned int z)
  {
    mitk::ImagePixelReadAccessor<mitk::Label::PixelType, 3> accessor(segmentation->GetGroupImage(0));
    itk::Index<3> index = { { static_cast<itk::IndexValueType>(x), static_cast<itk::IndexValueType>(y), static_cast<itk::IndexValueType>(z) } };
    return accessor.GetPixelByIndex(index);
  }
}

/** The case model: its structure and the chain rules every lesion follows. */
class mitkLongiTrackCaseTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackCaseTestSuite);
  MITK_TEST(CreateBuildsTaskListAndSegmentations);
  MITK_TEST(CreateRejectsInvalidImages);
  MITK_TEST(OrderByDateOnlyWhenEveryImageHasOne);
  MITK_TEST(DisplayNameIsDateOrNodeName);
  MITK_TEST(ShortLabelIsNumberAndDate);
  MITK_TEST(DateFallsBackToTheOtherDicomDates);
  MITK_TEST(OpenFindsTheCaseAgain);
  MITK_TEST(ReorderOnlyUntilFirstPrompt);
  MITK_TEST(AppendAddsLastTimepointAndPair);
  MITK_TEST(LesionIdentityIsSharedByAllTimepoints);
  MITK_TEST(LesionNumbersAreNeverReused);
  MITK_TEST(DeleteRemovesTheLesionEverywhere);
  MITK_TEST(PropagateSendsConfirmedBaselinesWithOpenFollowups);
  MITK_TEST(PropagationGivesProposedOrNoProposal);
  MITK_TEST(RepropagateOnlyStaleClosedEntries);
  MITK_TEST(AcceptConfirmsProposed);
  MITK_TEST(EditThenAccept);
  MITK_TEST(SetPointForNoProposalThenAccept);
  MITK_TEST(PropagateKeepsAPointTheUserSet);
  MITK_TEST(AbsentAndNotAssessableEndTheChain);
  MITK_TEST(EndingTheChainRemovesLaterEntriesAndMask);
  MITK_TEST(UnskipRestoresTheProposal);
  MITK_TEST(UnlockAcceptedMarksDerivedDataStale);
  MITK_TEST(UnlockPromptedNeedsAcceptToConfirmAgain);
  MITK_TEST(PendingLesionsAreNeitherPropagatedNorSegmented);
  MITK_TEST(SegmentBaselineOnlyWhereTheLesionStarts);
  MITK_TEST(LesionStartingAtSecondTimepoint);
  MITK_TEST(ChainEndingOnTheFollowupStillSegmentsTheStart);
  MITK_TEST(UnskipMakesAMaskFromTheStartAloneStale);
  MITK_TEST(RepropagatingAnEndedChainMakesAMaskFromTheStartAloneStale);
  MITK_TEST(ApplySegmentationChecksTheMasksAgainstTheRequest);
  MITK_TEST(PointsAreCoveredOnlyByTheirCurrentMask);
  MITK_TEST(StaleMasksAreFadedUntilTheyAreCurrentAgain);
  MITK_TEST(SegmentationRecordsBasisAndProvenance);
  MITK_TEST(ManualEditsAreDetected);
  MITK_TEST(ResegmentOverwritesTheMasksThePairOwns);
  MITK_TEST(BusyCaseRefusesChanges);
  MITK_TEST(ChangesAreSignalled);
  MITK_TEST(TimepointChangesAreSignalledBeforeTheChange);
  MITK_TEST(OutOfBoundsBelongsToTheProposal);
  MITK_TEST(ADecisionClearsTheStalePoint);
  MITK_TEST(ADecisionUnderReviewIsKeptOrChanged);
  MITK_TEST(MovingAPointUnderReviewReopensTheDecision);
  MITK_TEST(MovingAPointUnderReviewMakesTheStartMaskStale);
  MITK_TEST(EndingAChainUnderReviewMakesTheStartMaskStale);
  MITK_TEST(MovingAPointUnderReviewMakesTheLaterEntriesWait);
  MITK_TEST(MovingAStaleProposalKeepsTheUsersPoint);
  MITK_TEST(ErrorsNameLesionsByNumber);
  MITK_TEST(AcceptMaskTakesTheCurrentMask);
  MITK_TEST(AcceptanceEndsWithEveryNewOrStaleMask);
  MITK_TEST(AVoxelChangeUnacceptsTheMask);
  MITK_TEST(MaskRegionFollowsTheVoxels);
  MITK_TEST(PointWorkKeepsTheMaskScans);
  MITK_TEST(PromptSkipsValuesInUse);
  MITK_TEST(AForeignLabelBlocksTheLesionsValue);
  MITK_TEST(OpenNeedsTwoTimepoints);
  MITK_TEST(OpenRejectsARecordWithoutItsPoint);
  MITK_TEST(ReopeningAPointTheUserSetKeepsNoProposal);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::vector<mitk::DataNode::Pointer> m_ImageNodes;
  std::unique_ptr<Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;

  const mitk::LongiTrack::ScanFile* Scan(std::size_t timepoint)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_TempPath));
    }

    return m_Scans[timepoint].get();
  }

  mitk::LongiTrack::TimepointMask MaskFor(std::size_t timepoint, unsigned int x)
  {
    return { BuildMask(x, 2, 3), { { { 0, 1 }, { 0, 1 }, { 0, 1 } } }, this->Scan(timepoint) };
  }

  void Segment(const mitk::LongiTrack::SegmentationRequest& request, unsigned int x = 4)
  {
    std::optional<mitk::LongiTrack::TimepointMask> followup;
    if (request.FollowupPoint.has_value())
      followup = this->MaskFor(request.Pair + 1, x);

    std::optional<mitk::LongiTrack::TimepointMask> baseline;
    if (request.SegmentBaseline)
      baseline = this->MaskFor(request.Pair, x);

    m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MaskProvenance{ "owner/model@1.2", "Model", "/models/model", true });
  }

  /** Prompts on the pair's baseline, propagates with a proposal and accepts it. */
  LesionUID PromptAndAccept(std::size_t pair = 0)
  {
    const auto lesion = m_Case->Prompt(pair, MakePoint(3, 3, 3 + 10.0 * pair));
    m_Case->ApplyPropagation(pair, { { lesion, MakePoint(4, 4, 4 + 10.0 * pair) } });
    m_Case->Accept(lesion, pair + 1);
    return lesion;
  }

  PointState StateOf(const LesionUID& lesion, std::size_t timepoint) const
  {
    return m_Case->GetEntry(lesion, timepoint).value().State;
  }

  /** Paints one voxel of the lesion, as a Segmentation tool does. */
  void PaintVoxel(std::size_t timepoint, const LesionUID& lesion, unsigned int x, unsigned int y, unsigned int z)
  {
    auto* groupImage = m_Case->GetSegmentation(timepoint)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[(z * SizeY + y) * SizeX + x] =
        static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
    m_Case->GetSegmentationNode(timepoint)->Modified();
  }

  std::string DescriptionOf(const LesionUID& lesion, std::size_t timepoint) const
  {
    for (const auto& label : m_Case->GetSegmentation(timepoint)->GetLabels())
    {
      if (label->GetTrackingUID() == lesion)
        return label->GetDescription();
    }
    return {};
  }

  static bool Contains(const std::vector<mitk::LongiTrack::PropagationInput>& inputs, const LesionUID& lesion)
  {
    return std::any_of(inputs.begin(), inputs.end(), [&](const auto& input) { return input.Lesion == lesion; });
  }

  const mitk::LongiTrack::SegmentationRequest* FindRequest(const std::vector<mitk::LongiTrack::SegmentationRequest>& requests,
    const LesionUID& lesion) const
  {
    for (const auto& request : requests)
    {
      if (request.Lesion == lesion)
        return &request;
    }
    return nullptr;
  }

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackCaseTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
    m_ImageNodes = { AddImage(m_Storage, "TP A", 0.0), AddImage(m_Storage, "TP B", 10.0), AddImage(m_Storage, "TP C", 20.0) };
    m_Case = Case::Create(m_Storage, { m_ImageNodes[0], m_ImageNodes[1], m_ImageNodes[2] }, "patient");
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_ImageNodes.clear();
    m_Storage = nullptr;
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void CreateBuildsTaskListAndSegmentations()
  {
    auto* taskListNode = m_Case->GetTaskListNode();
    CPPUNIT_ASSERT(m_Storage->Exists(taskListNode));
    CPPUNIT_ASSERT(Case::IsCaseNode(taskListNode));
    CPPUNIT_ASSERT_EQUAL(std::string("patient"), taskListNode->GetData()->GetProperty("name")->GetValueAsString());

    bool helper = false;
    CPPUNIT_ASSERT(taskListNode->GetBoolProperty("helper object", helper) && helper);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), static_cast<std::size_t>(m_Storage->GetDerivations(taskListNode)->Size()));

    const auto* taskList = static_cast<const mitk::SegmentationTaskList*>(taskListNode->GetData());
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), taskList->GetNumberOfTasks());
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), m_Case->GetNumberOfTimepoints());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), m_Case->GetNumberOfPairs());

    for (std::size_t tp = 0; tp < 3; ++tp)
    {
      CPPUNIT_ASSERT(m_ImageNodes[tp] == m_Case->GetImageNode(tp));
      auto* segmentationNode = m_Case->GetSegmentationNode(tp);
      const auto parents = m_Storage->GetSources(segmentationNode, nullptr, true);
      CPPUNIT_ASSERT_EQUAL(std::size_t(1), static_cast<std::size_t>(parents->Size()));
      CPPUNIT_ASSERT(parents->front() == m_ImageNodes[tp]);
      CPPUNIT_ASSERT(mitk::Equal(*m_Case->GetSegmentation(tp)->GetGeometry(), *m_ImageNodes[tp]->GetData()->GetGeometry(), mitk::eps, true));
      CPPUNIT_ASSERT_EQUAL("TP" + std::to_string(tp + 1), taskList->GetTask(tp)->GetName());
    }
  }

  void CreateRejectsInvalidImages()
  {
    CPPUNIT_ASSERT_THROW(Case::Create(m_Storage, { m_ImageNodes[0] }, "one"), mitk::LongiTrack::InvalidCaseException);
    CPPUNIT_ASSERT_THROW(Case::Create(m_Storage, { m_ImageNodes[0], m_ImageNodes[0] }, "twice"), mitk::LongiTrack::InvalidCaseException);

    auto dynamicImage = mitk::Image::New();
    unsigned int dim[4] = { 4u, 4u, 4u, 2u };
    dynamicImage->Initialize(mitk::MakeScalarPixelType<short>(), 4, dim);
    auto dynamicNode = mitk::DataNode::New();
    dynamicNode->SetData(dynamicImage);
    m_Storage->Add(dynamicNode);
    CPPUNIT_ASSERT_THROW(Case::Create(m_Storage, { m_ImageNodes[0], dynamicNode }, "4D"), mitk::LongiTrack::InvalidCaseException);

    CPPUNIT_ASSERT(!Case::IsValidTimepointImage(m_Case->GetSegmentationNode(0)));
  }

  void OrderByDateOnlyWhenEveryImageHasOne()
  {
    auto a = AddImage(m_Storage, "a", 0.0, "20240312");
    auto b = AddImage(m_Storage, "b", 0.0, "20230101");
    auto c = AddImage(m_Storage, "c", 0.0, "20240312");
    auto undated = AddImage(m_Storage, "undated", 0.0);

    const auto ordered = Case::OrderByDate({ a, b, c });
    CPPUNIT_ASSERT(ordered == std::vector<mitk::DataNode*>({ b, a, c }));

    const auto unchanged = Case::OrderByDate({ a, b, undated });
    CPPUNIT_ASSERT(unchanged == std::vector<mitk::DataNode*>({ a, b, undated }));
  }

  void DisplayNameIsDateOrNodeName()
  {
    auto dated = AddImage(m_Storage, "dated", 0.0, "20240312");
    auto undated = AddImage(m_Storage, "undated", 0.0);
    const auto dateCase = Case::Create(m_Storage, { dated, undated }, "dates");

    CPPUNIT_ASSERT_EQUAL(std::string("2024-03-12"), dateCase->GetDisplayName(0));
    CPPUNIT_ASSERT_EQUAL(std::string("undated"), dateCase->GetDisplayName(1));
  }

  void ShortLabelIsNumberAndDate()
  {
    auto dated = AddImage(m_Storage, "dated", 0.0, "20240312");
    auto undated = AddImage(m_Storage, "undated", 0.0);
    const auto dateCase = Case::Create(m_Storage, { dated, undated }, "dates");

    CPPUNIT_ASSERT_EQUAL(std::string("TP1 2024-03-12"), dateCase->GetShortTimepointLabel(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("no node name", std::string("TP2"), dateCase->GetShortTimepointLabel(1));
  }

  void DateFallsBackToTheOtherDicomDates()
  {
    const auto withDate = [this](const std::string& name, unsigned int element, const std::string& date)
      {
        auto node = AddImage(m_Storage, name, 0.0);
        node->GetData()->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, element).c_str(),
          mitk::TemporoSpatialStringProperty::New(date));
        return node;
      };

    // Study Date (0008,0020) wins over Acquisition Date (0008,0022).
    auto study = withDate("study", 0x0022, "20240313");
    study->GetData()->SetProperty(mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x0020).c_str(),
      mitk::TemporoSpatialStringProperty::New("20240312"));
    auto series = withDate("series", 0x0021, "20230101");
    auto acquisition = withDate("acquisition", 0x0022, "20220202");
    auto content = withDate("content", 0x0023, "20210303");

    const auto dateCase = Case::Create(m_Storage, { study, series, acquisition, content }, "fallbacks");
    CPPUNIT_ASSERT_EQUAL(std::string("2024-03-12"), dateCase->GetDate(0));
    CPPUNIT_ASSERT_EQUAL(std::string("2023-01-01"), dateCase->GetDate(1));
    CPPUNIT_ASSERT_EQUAL(std::string("2022-02-02"), dateCase->GetDate(2));
    CPPUNIT_ASSERT_EQUAL(std::string("2021-03-03"), dateCase->GetDisplayName(3));

    CPPUNIT_ASSERT(Case::OrderByDate({ study, series, acquisition, content }) ==
      std::vector<mitk::DataNode*>({ content, acquisition, series, study }));
  }

  void OpenFindsTheCaseAgain()
  {
    const auto lesion = this->PromptAndAccept();
    const auto reopened = Case::Open(m_Storage, m_Case->GetTaskListNode());

    CPPUNIT_ASSERT_EQUAL(m_Case->GetUID(), reopened->GetUID());
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), reopened->GetNumberOfTimepoints());
    for (std::size_t tp = 0; tp < 3; ++tp)
    {
      CPPUNIT_ASSERT(m_Case->GetImageNode(tp) == reopened->GetImageNode(tp));
      CPPUNIT_ASSERT(m_Case->GetSegmentationNode(tp) == reopened->GetSegmentationNode(tp));
    }

    CPPUNIT_ASSERT(reopened->GetLesions() == std::vector<LesionUID>({ lesion }));
    CPPUNIT_ASSERT(PointState::Accepted == reopened->GetEntry(lesion, 1)->State);

    CPPUNIT_ASSERT_THROW(Case::Open(m_Storage, m_ImageNodes[0]), mitk::LongiTrack::InvalidCaseException);
  }

  void ReorderOnlyUntilFirstPrompt()
  {
    CPPUNIT_ASSERT(m_Case->CanReorder());
    m_Case->Reorder({ 2, 0, 1 });

    CPPUNIT_ASSERT(m_ImageNodes[2] == m_Case->GetImageNode(0));
    CPPUNIT_ASSERT(m_ImageNodes[0] == m_Case->GetImageNode(1));
    CPPUNIT_ASSERT(m_ImageNodes[1] == m_Case->GetImageNode(2));

    const auto reopened = Case::Open(m_Storage, m_Case->GetTaskListNode());
    CPPUNIT_ASSERT(m_ImageNodes[2] == reopened->GetImageNode(0));

    CPPUNIT_ASSERT_THROW(m_Case->Reorder({ 0, 0, 1 }), mitk::LongiTrack::InvalidActionException);
    CPPUNIT_ASSERT_THROW(m_Case->Reorder({}), mitk::LongiTrack::InvalidActionException);

    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 21));
    m_Case->DeleteLesion(lesion);
    CPPUNIT_ASSERT_MESSAGE("reordering stays locked after the first prompt, even without lesions", !m_Case->CanReorder());
    CPPUNIT_ASSERT_THROW(m_Case->Reorder({ 0, 1, 2 }), mitk::LongiTrack::InvalidActionException);
  }

  void AppendAddsLastTimepointAndPair()
  {
    const auto lesion = this->PromptAndAccept();
    auto fourth = AddImage(m_Storage, "TP D", 30.0);
    m_Case->AppendTimepoint(fourth);

    CPPUNIT_ASSERT_EQUAL(std::size_t(4), m_Case->GetNumberOfTimepoints());
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), m_Case->GetNumberOfPairs());
    CPPUNIT_ASSERT(fourth == m_Case->GetImageNode(3));
    CPPUNIT_ASSERT(PointState::Accepted == this->StateOf(lesion, 1));

    CPPUNIT_ASSERT_THROW(m_Case->AppendTimepoint(fourth), mitk::LongiTrack::InvalidCaseException);

    const auto reopened = Case::Open(m_Storage, m_Case->GetTaskListNode());
    CPPUNIT_ASSERT(fourth == reopened->GetImageNode(3));
  }

  void LesionIdentityIsSharedByAllTimepoints()
  {
    const auto first = this->PromptAndAccept(0);
    m_Case->ApplyPropagation(1, { { first, MakePoint(5, 5, 25) } });
    m_Case->Accept(first, 2);
    const auto second = m_Case->Prompt(0, MakePoint(8, 8, 3));

    CPPUNIT_ASSERT(m_Case->GetLesions() == std::vector<LesionUID>({ first, second }));
    CPPUNIT_ASSERT(first != second);

    for (std::size_t tp = 0; tp < 3; ++tp)
    {
      const auto& label = m_Case->GetSegmentation(tp)->GetLabel(1);
      CPPUNIT_ASSERT(label.IsNotNull());
      CPPUNIT_ASSERT_EQUAL(std::string("Lesion 1"), label->GetName());
      CPPUNIT_ASSERT_EQUAL(std::string("Lesion 1"), label->GetTrackingID());
      CPPUNIT_ASSERT_EQUAL(first, label->GetTrackingUID());
      CPPUNIT_ASSERT(m_Case->GetLesionColor(first) == label->GetColor());
    }

    CPPUNIT_ASSERT_EQUAL(2u, m_Case->GetLesionNumber(second));
    CPPUNIT_ASSERT_EQUAL(std::string("Lesion 2"), m_Case->GetSegmentation(0)->GetLabel(2)->GetTrackingID());
    CPPUNIT_ASSERT_MESSAGE("lesions get distinct colours", m_Case->GetLesionColor(first) != m_Case->GetLesionColor(second));
  }

  void LesionNumbersAreNeverReused()
  {
    const auto first = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->DeleteLesion(first);
    const auto second = m_Case->Prompt(0, MakePoint(1, 1, 1));
    CPPUNIT_ASSERT_EQUAL(2u, m_Case->GetLesionNumber(second));
  }

  void DeleteRemovesTheLesionEverywhere()
  {
    const auto lesion = this->PromptAndAccept();
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Case->GetSegmentation(1), 4, 2, 3));

    m_Case->DeleteLesion(lesion);

    CPPUNIT_ASSERT(m_Case->GetLesions().empty());
    for (std::size_t tp = 0; tp < 3; ++tp)
      CPPUNIT_ASSERT(!m_Case->GetSegmentation(tp)->ExistLabel(1));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Case->GetSegmentation(1), 4, 2, 3));
  }

  void PropagateSendsConfirmedBaselinesWithOpenFollowups()
  {
    const auto missing = m_Case->Prompt(0, MakePoint(1, 1, 1));
    const auto noProposal = m_Case->Prompt(0, MakePoint(2, 2, 2));
    const auto proposed = m_Case->Prompt(0, MakePoint(3, 3, 3));
    const auto accepted = m_Case->Prompt(0, MakePoint(4, 4, 4));
    m_Case->ApplyPropagation(0, { { noProposal, std::nullopt }, { proposed, MakePoint(3, 3, 13) }, { accepted, MakePoint(4, 4, 14) } });
    m_Case->Accept(accepted, 1);

    auto inputs = m_Case->GetPropagationInputs(0);
    CPPUNIT_ASSERT(Contains(inputs, missing));
    CPPUNIT_ASSERT(Contains(inputs, noProposal));
    CPPUNIT_ASSERT(!Contains(inputs, proposed));
    CPPUNIT_ASSERT(!Contains(inputs, accepted));

    // A stale proposal is sent again.
    m_Case->Unlock(proposed, 0);
    m_Case->Accept(proposed, 0);
    CPPUNIT_ASSERT(m_Case->GetEntry(proposed, 1)->PointStale);
    inputs = m_Case->GetPropagationInputs(0);
    CPPUNIT_ASSERT(Contains(inputs, proposed));

    const auto input = std::find_if(inputs.begin(), inputs.end(), [&](const auto& i) { return i.Lesion == missing; });
    CPPUNIT_ASSERT(MakePoint(1, 1, 1) == input->BaselinePoint);
  }

  void PropagationGivesProposedOrNoProposal()
  {
    const auto withProposal = m_Case->Prompt(0, MakePoint(1, 1, 1));
    const auto without = m_Case->Prompt(0, MakePoint(2, 2, 2));
    m_Case->ApplyPropagation(0, { { withProposal, MakePoint(1, 1, 11) }, { without, std::nullopt } });

    const auto proposed = m_Case->GetEntry(withProposal, 1).value();
    CPPUNIT_ASSERT(PointState::Proposed == proposed.State);
    CPPUNIT_ASSERT(MakePoint(1, 1, 11) == proposed.Proposal.value());
    CPPUNIT_ASSERT(MakePoint(1, 1, 11) == proposed.Point.value());
    CPPUNIT_ASSERT(!proposed.PointStale);

    const auto none = m_Case->GetEntry(without, 1).value();
    CPPUNIT_ASSERT(PointState::NoProposal == none.State);
    CPPUNIT_ASSERT(!none.Point.has_value());
  }

  void RepropagateOnlyStaleClosedEntries()
  {
    const auto lesion = this->PromptAndAccept();
    CPPUNIT_ASSERT(!m_Case->CanRepropagate(lesion, 0));
    CPPUNIT_ASSERT_THROW(m_Case->GetRepropagationInput(lesion, 0), mitk::LongiTrack::InvalidActionException);

    m_Case->Unlock(lesion, 0);
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(m_Case->CanRepropagate(lesion, 0));
    CPPUNIT_ASSERT(MakePoint(3, 3, 3) == m_Case->GetRepropagationInput(lesion, 0).BaselinePoint);

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(6, 6, 16) } });
    CPPUNIT_ASSERT(PointState::Proposed == this->StateOf(lesion, 1));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->PointStale);

    const auto absent = this->PromptAndAccept();
    m_Case->Unlock(absent, 1);
    m_Case->MarkAbsent(absent, 1);
    CPPUNIT_ASSERT(!m_Case->CanRepropagate(absent, 0));
    m_Case->Unlock(absent, 0);
    m_Case->Accept(absent, 0);
    CPPUNIT_ASSERT(m_Case->CanRepropagate(absent, 0));
  }

  void AcceptConfirmsProposed()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    CPPUNIT_ASSERT_THROW(m_Case->Accept(lesion, 0), mitk::LongiTrack::InvalidActionException);

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });
    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(PointState::Accepted == this->StateOf(lesion, 1));
    CPPUNIT_ASSERT(MakePoint(1, 1, 11) == m_Case->GetEntry(lesion, 1)->Point.value());
    CPPUNIT_ASSERT_THROW(m_Case->Accept(lesion, 1), mitk::LongiTrack::InvalidActionException);

    const auto none = m_Case->Prompt(0, MakePoint(2, 2, 2));
    m_Case->ApplyPropagation(0, { { none, std::nullopt } });
    CPPUNIT_ASSERT_THROW(m_Case->Accept(none, 1), mitk::LongiTrack::InvalidActionException);
  }

  void EditThenAccept()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    CPPUNIT_ASSERT_THROW(m_Case->MovePoint(lesion, 0, MakePoint(2, 2, 2)), mitk::LongiTrack::InvalidActionException);

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });
    m_Case->MovePoint(lesion, 1, MakePoint(2, 3, 12));
    CPPUNIT_ASSERT(PointState::Proposed == this->StateOf(lesion, 1));
    CPPUNIT_ASSERT(MakePoint(1, 1, 11) == m_Case->GetEntry(lesion, 1)->Proposal.value());

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(MakePoint(2, 3, 12) == m_Case->GetEntry(lesion, 1)->Point.value());
    CPPUNIT_ASSERT_THROW(m_Case->MovePoint(lesion, 1, MakePoint(2, 2, 2)), mitk::LongiTrack::InvalidActionException);
  }

  void SetPointForNoProposalThenAccept()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    CPPUNIT_ASSERT_THROW(m_Case->Accept(lesion, 1), mitk::LongiTrack::InvalidActionException);

    m_Case->MovePoint(lesion, 1, MakePoint(7, 7, 17));
    CPPUNIT_ASSERT_MESSAGE("setting the point does not accept it", PointState::NoProposal == this->StateOf(lesion, 1));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->Proposal.has_value());

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(PointState::Accepted == this->StateOf(lesion, 1));
    CPPUNIT_ASSERT(MakePoint(7, 7, 17) == m_Case->GetEntry(lesion, 1)->Point.value());
    CPPUNIT_ASSERT_THROW(m_Case->MovePoint(lesion, 1, MakePoint(7, 7, 17)), mitk::LongiTrack::InvalidActionException);
  }

  void PropagateKeepsAPointTheUserSet()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    CPPUNIT_ASSERT_MESSAGE("a lesion without proposal is propagated again", Contains(m_Case->GetPropagationInputs(0), lesion));

    m_Case->MovePoint(lesion, 1, MakePoint(7, 7, 17));
    m_Case->Prompt(0, MakePoint(4, 4, 4));
    CPPUNIT_ASSERT_MESSAGE("propagating it again would replace the user's point", !Contains(m_Case->GetPropagationInputs(0), lesion));
  }

  void AbsentAndNotAssessableEndTheChain()
  {
    const auto absent = m_Case->Prompt(0, MakePoint(1, 1, 1));
    const auto notAssessable = m_Case->Prompt(0, MakePoint(2, 2, 2));
    const auto accepted = this->PromptAndAccept();
    m_Case->ApplyPropagation(0, { { absent, MakePoint(1, 1, 11) }, { notAssessable, std::nullopt } });

    m_Case->MarkAbsent(absent, 1);
    m_Case->MarkNotAssessable(notAssessable, 1);
    CPPUNIT_ASSERT(PointState::Absent == this->StateOf(absent, 1));
    CPPUNIT_ASSERT(PointState::NotAssessable == this->StateOf(notAssessable, 1));
    CPPUNIT_ASSERT(m_Case->GetEntry(absent, 1)->EndsChain());

    // An ended chain is not continued into the next pair.
    CPPUNIT_ASSERT(!Contains(m_Case->GetPropagationInputs(1), absent));

    CPPUNIT_ASSERT_THROW(m_Case->MarkAbsent(accepted, 1), mitk::LongiTrack::InvalidActionException);
    CPPUNIT_ASSERT_THROW(m_Case->MarkAbsent(absent, 0), mitk::LongiTrack::InvalidActionException);
  }

  void EndingTheChainRemovesLaterEntriesAndMask()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(5, 5, 25) } });
    m_Case->Accept(lesion, 2);
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Case->GetSegmentation(1), 4, 2, 3));

    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Case->GetNumberOfLaterEntries(lesion, 1));
    CPPUNIT_ASSERT(mitk::LongiTrack::ReadMaskProvenance(m_Case->GetSegmentation(1)->GetLabel(1)).has_value());
    m_Case->MarkAbsent(lesion, 1);

    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 2).has_value());
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), m_Case->GetNumberOfLaterEntries(lesion, 1));
    const auto absent = m_Case->GetEntry(lesion, 1).value();
    CPPUNIT_ASSERT(!absent.Basis.has_value());
    CPPUNIT_ASSERT_MESSAGE("Absent clears the mask of its timepoint", 0 == VoxelAt(m_Case->GetSegmentation(1), 4, 2, 3));
    CPPUNIT_ASSERT(m_Case->GetSegmentation(1)->ExistLabel(1));
    CPPUNIT_ASSERT_MESSAGE("no provenance for a mask that is gone",
      !mitk::LongiTrack::ReadMaskProvenance(m_Case->GetSegmentation(1)->GetLabel(1)).has_value());
  }

  void UnskipRestoresTheProposal()
  {
    const auto withProposal = m_Case->Prompt(0, MakePoint(1, 1, 1));
    const auto without = m_Case->Prompt(0, MakePoint(2, 2, 2));
    m_Case->ApplyPropagation(0, { { withProposal, MakePoint(1, 1, 11) }, { without, std::nullopt } });
    m_Case->MarkAbsent(withProposal, 1);
    m_Case->MarkNotAssessable(without, 1);

    m_Case->Unskip(withProposal, 1);
    m_Case->Unskip(without, 1);
    CPPUNIT_ASSERT(PointState::Proposed == this->StateOf(withProposal, 1));
    CPPUNIT_ASSERT(MakePoint(1, 1, 11) == m_Case->GetEntry(withProposal, 1)->Point.value());
    CPPUNIT_ASSERT(PointState::NoProposal == this->StateOf(without, 1));
    CPPUNIT_ASSERT_THROW(m_Case->Unskip(without, 1), mitk::LongiTrack::InvalidActionException);
  }

  void UnlockAcceptedMarksDerivedDataStale()
  {
    // Chain over three timepoints, segmented in both pairs.
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(5, 5, 25) } });
    m_Case->Accept(lesion, 2);
    this->Segment(m_Case->GetSegmentationRequests(1).front());

    for (std::size_t tp = 0; tp < 3; ++tp)
      CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, tp)->MaskStale);

    m_Case->Unlock(lesion, 1);

    const auto start = m_Case->GetEntry(lesion, 0).value();
    const auto unlocked = m_Case->GetEntry(lesion, 1).value();
    const auto later = m_Case->GetEntry(lesion, 2).value();

    CPPUNIT_ASSERT(PointState::Proposed == unlocked.State);
    CPPUNIT_ASSERT(MakePoint(4, 4, 4) == unlocked.Point.value());
    CPPUNIT_ASSERT(unlocked.MaskStale);
    CPPUNIT_ASSERT(!unlocked.PointStale);
    CPPUNIT_ASSERT_MESSAGE("the start's mask was predicted with the unlocked point as context", start.MaskStale);
    CPPUNIT_ASSERT(!start.PointStale);
    CPPUNIT_ASSERT(later.PointStale);
    CPPUNIT_ASSERT(later.MaskStale);
    CPPUNIT_ASSERT(PointState::Accepted == later.State);

    // Accepting again clears pointStale only where the point is.
    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->PointStale);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->MaskStale);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 2)->PointStale);
  }

  void UnlockPromptedNeedsAcceptToConfirmAgain()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());

    m_Case->Unlock(lesion, 0);
    auto start = m_Case->GetEntry(lesion, 0).value();
    CPPUNIT_ASSERT(PointState::Prompted == start.State);
    CPPUNIT_ASSERT(start.Unlocked);
    CPPUNIT_ASSERT(!start.IsConfirmed());
    CPPUNIT_ASSERT(start.MaskStale);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->PointStale);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->MaskStale);

    m_Case->MovePoint(lesion, 0, MakePoint(3, 4, 3));
    CPPUNIT_ASSERT(m_Case->GetSegmentationRequests(0).empty());

    m_Case->Accept(lesion, 0);
    start = m_Case->GetEntry(lesion, 0).value();
    CPPUNIT_ASSERT(!start.Unlocked);
    CPPUNIT_ASSERT(start.IsConfirmed());
    CPPUNIT_ASSERT(MakePoint(3, 4, 3) == start.Point.value());
  }

  void PendingLesionsAreNeitherPropagatedNorSegmented()
  {
    // Proposed on TP2 but not yet accepted: pending in the pair (TP2,TP3).
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });

    CPPUNIT_ASSERT(!Contains(m_Case->GetPropagationInputs(1), lesion));
    CPPUNIT_ASSERT(m_Case->GetSegmentationRequests(1).empty());
  }

  void SegmentBaselineOnlyWhereTheLesionStarts()
  {
    const auto lesion = this->PromptAndAccept(0);

    auto requests = m_Case->GetSegmentationRequests(0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), requests.size());
    CPPUNIT_ASSERT_EQUAL(lesion, requests.front().Lesion);
    CPPUNIT_ASSERT_MESSAGE("the first pair also segments the start", requests.front().SegmentBaseline);
    CPPUNIT_ASSERT(MakePoint(3, 3, 3) == requests.front().BaselinePoint);
    CPPUNIT_ASSERT(MakePoint(4, 4, 4) == requests.front().FollowupPoint);
    this->Segment(requests.front());
    CPPUNIT_ASSERT(m_Case->GetSegmentationRequests(0).empty());

    m_Case->ApplyPropagation(1, { { lesion, MakePoint(5, 5, 25) } });
    m_Case->Accept(lesion, 2);
    requests = m_Case->GetSegmentationRequests(1);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), requests.size());
    CPPUNIT_ASSERT_MESSAGE("a continuing lesion's baseline mask belongs to the previous pair", !requests.front().SegmentBaseline);
  }

  void LesionStartingAtSecondTimepoint()
  {
    const auto lesion = m_Case->Prompt(1, MakePoint(2, 2, 12));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Case->GetStart(lesion));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 0).has_value());
    CPPUNIT_ASSERT(Contains(m_Case->GetPropagationInputs(1), lesion));
    CPPUNIT_ASSERT(!Contains(m_Case->GetPropagationInputs(0), lesion));

    m_Case->ApplyPropagation(1, { { lesion, MakePoint(2, 2, 22) } });
    m_Case->Accept(lesion, 2);
    const auto requests = m_Case->GetSegmentationRequests(1);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), requests.size());
    CPPUNIT_ASSERT(requests.front().SegmentBaseline);
    this->Segment(requests.front());
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->Basis.has_value());
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 2)->Basis.has_value());
  }

  void ChainEndingOnTheFollowupStillSegmentsTheStart()
  {
    const auto absent = m_Case->Prompt(0, MakePoint(1, 1, 1));
    const auto notAssessable = m_Case->Prompt(0, MakePoint(2, 2, 2));
    m_Case->ApplyPropagation(0, { { absent, MakePoint(1, 1, 11) }, { notAssessable, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    m_Case->MarkNotAssessable(notAssessable, 1);

    const auto requests = m_Case->GetSegmentationRequests(0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), requests.size());

    for (const auto& lesion : { absent, notAssessable })
    {
      const auto* request = this->FindRequest(requests, lesion);
      CPPUNIT_ASSERT(nullptr != request);
      CPPUNIT_ASSERT(request->SegmentBaseline);
      CPPUNIT_ASSERT_MESSAGE("the start is segmented from its own timepoint alone", !request->FollowupPoint.has_value());
      CPPUNIT_ASSERT(!m_Case->WouldOverwriteManualEdits(*request));
      this->Segment(*request);

      const auto start = m_Case->GetEntry(lesion, 0).value();
      CPPUNIT_ASSERT(start.Basis.has_value());
      CPPUNIT_ASSERT(!start.Basis->FollowupPoint.has_value());
      CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->Basis.has_value());
    }

    CPPUNIT_ASSERT(m_Case->GetSegmentationRequests(0).empty());
    const auto again = m_Case->GetResegmentationRequest(absent, 0);
    CPPUNIT_ASSERT_MESSAGE("Re-segment computes the start alone again", !again.FollowupPoint.has_value() && again.SegmentBaseline);

    // A continuing lesion's absence leaves its baseline mask to the previous pair.
    const auto continuing = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->ApplyPropagation(1, { { continuing, MakePoint(5, 5, 25) } });
    m_Case->MarkAbsent(continuing, 2);
    CPPUNIT_ASSERT(m_Case->GetSegmentationRequests(1).empty());
  }

  void UnskipMakesAMaskFromTheStartAloneStale()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });
    m_Case->MarkAbsent(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 0)->MaskStale);

    m_Case->Unskip(lesion, 1);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 0)->MaskStale);

    m_Case->Accept(lesion, 1);
    const auto requests = m_Case->GetSegmentationRequests(0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), requests.size());
    CPPUNIT_ASSERT_MESSAGE("the start's mask is computed with the follow-up as context again", requests.front().SegmentBaseline);
    CPPUNIT_ASSERT(requests.front().FollowupPoint.has_value());

    this->Segment(requests.front());
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 0)->Basis->FollowupPoint.has_value());
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 0)->MaskStale);
  }

  void RepropagatingAnEndedChainMakesAMaskFromTheStartAloneStale()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });
    m_Case->MarkAbsent(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());

    // Moving the start makes the Absent entry stale, which Re-propagate reopens.
    m_Case->Unlock(lesion, 0);
    m_Case->Accept(lesion, 0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT(m_Case->CanRepropagate(lesion, 0));

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 12) } });
    CPPUNIT_ASSERT(PointState::Proposed == this->StateOf(lesion, 1));
    CPPUNIT_ASSERT_MESSAGE("a reopened chain's start needs its mask with the follow-up as context",
      m_Case->GetEntry(lesion, 0)->MaskStale);
  }

  void PointsAreCoveredOnlyByTheirCurrentMask()
  {
    // Voxel (4,2,3) is world (4,2,3) on TP A and (4,2,13) on TP B.
    const auto lesion = m_Case->Prompt(0, MakePoint(4, 2, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 2, 13) } });
    CPPUNIT_ASSERT(!m_Case->IsPointCoveredByMask(lesion, 0));

    m_Case->Accept(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front(), 4);
    CPPUNIT_ASSERT(m_Case->IsPointCoveredByMask(lesion, 0));
    CPPUNIT_ASSERT(m_Case->IsPointCoveredByMask(lesion, 1));

    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("a stale mask covers nothing", !m_Case->IsPointCoveredByMask(lesion, 0));
    CPPUNIT_ASSERT(!m_Case->IsPointCoveredByMask(lesion, 1));

    m_Case->Accept(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front(), 6);
    CPPUNIT_ASSERT_MESSAGE("a mask beside the point does not cover it", !m_Case->IsPointCoveredByMask(lesion, 0));

    const auto outside = m_Case->Prompt(0, MakePoint(40, 2, 3));
    m_Case->ApplyPropagation(0, { { outside, MakePoint(40, 2, 13) } });
    m_Case->Accept(outside, 1);
    this->Segment(*this->FindRequest(m_Case->GetSegmentationRequests(0), outside), 4);
    CPPUNIT_ASSERT(!m_Case->IsPointCoveredByMask(outside, 0));
  }

  void StaleMasksAreFadedUntilTheyAreCurrentAgain()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());

    const auto label = m_Case->GetSegmentation(1)->GetLabel(1);
    label->SetOpacity(0.8f);
    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.2, label->GetOpacity(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.8, m_Case->GetEntry(lesion, 1)->OpacityBeforeStale.value(), 1e-6);

    // Writing the entry again while stale keeps the recorded opacity.
    m_Case->MovePoint(lesion, 1, MakePoint(4, 5, 4));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.8, m_Case->GetEntry(lesion, 1)->OpacityBeforeStale.value(), 1e-6);

    m_Case->Accept(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.8, label->GetOpacity(), 1e-6);
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->OpacityBeforeStale.has_value());
  }

  void ApplySegmentationChecksTheMasksAgainstTheRequest()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });
    m_Case->MarkAbsent(lesion, 1);
    const auto request = m_Case->GetSegmentationRequests(0).front();
    const auto provenance = mitk::LongiTrack::MaskProvenance{};

    CPPUNIT_ASSERT_THROW(m_Case->ApplySegmentation(request, this->MaskFor(1, 4), this->MaskFor(0, 4), provenance),
      mitk::LongiTrack::InvalidActionException);
    CPPUNIT_ASSERT_THROW(m_Case->ApplySegmentation(request, std::nullopt, std::nullopt, provenance),
      mitk::LongiTrack::InvalidActionException);

    auto withoutBaseline = request;
    withoutBaseline.SegmentBaseline = false;
    CPPUNIT_ASSERT_THROW(m_Case->ApplySegmentation(withoutBaseline, std::nullopt, std::nullopt, provenance),
      mitk::LongiTrack::InvalidActionException);
  }

  void SegmentationRecordsBasisAndProvenance()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front(), 6);

    for (std::size_t tp = 0; tp < 2; ++tp)
    {
      const auto entry = m_Case->GetEntry(lesion, tp).value();
      CPPUNIT_ASSERT(entry.Basis.has_value());
      CPPUNIT_ASSERT(MakePoint(3, 3, 3) == entry.Basis->BaselinePoint);
      CPPUNIT_ASSERT(MakePoint(4, 4, 4) == entry.Basis->FollowupPoint);
      CPPUNIT_ASSERT_EQUAL(1ull, entry.Basis->Snapshot.Voxels);
      CPPUNIT_ASSERT(!entry.MaskStale);
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Case->GetSegmentation(tp), 6, 2, 3));

      const auto label = m_Case->GetSegmentation(tp)->GetLabel(1);
      CPPUNIT_ASSERT(mitk::Label::AlgorithmType::SEMIAUTOMATIC == label->GetAlgorithmType());
      CPPUNIT_ASSERT(label->GetAlgorithmName().find("LongiTrack") != std::string::npos);

      const auto provenance = mitk::LongiTrack::ReadMaskProvenance(label).value();
      CPPUNIT_ASSERT_EQUAL(std::string("owner/model@1.2"), provenance.RequestedLocation);
      CPPUNIT_ASSERT_EQUAL(std::string("Model"), provenance.ModelName);
      CPPUNIT_ASSERT_EQUAL(std::string("/models/model"), provenance.ModelFolder);
      CPPUNIT_ASSERT(provenance.TestTimeAugmentation);
    }

    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 2).has_value());
  }

  void ManualEditsAreDetected()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT(!m_Case->IsEditedByHand(lesion, 1));

    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
      voxels[(3 * SizeY + 2) * SizeX + 4] = 0;
      voxels[(3 * SizeY + 2) * SizeX + 5] = 1;
    }

    CPPUNIT_ASSERT_MESSAGE("the voxels are read again only after a modification", !m_Case->IsEditedByHand(lesion, 1));

    // As every segmentation tool does after writing.
    groupImage->Modified();
    CPPUNIT_ASSERT_MESSAGE("moving a voxel keeps the count but is an edit", m_Case->IsEditedByHand(lesion, 1));
    CPPUNIT_ASSERT(!m_Case->IsEditedByHand(lesion, 0));

    const auto request = m_Case->GetResegmentationRequest(lesion, 0);
    CPPUNIT_ASSERT(m_Case->WouldOverwriteManualEdits(request));
  }

  void ResegmentOverwritesTheMasksThePairOwns()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front(), 4);

    const auto request = m_Case->GetResegmentationRequest(lesion, 0);
    CPPUNIT_ASSERT(request.SegmentBaseline);
    CPPUNIT_ASSERT(!m_Case->WouldOverwriteManualEdits(request));
    this->Segment(request, 7);

    for (std::size_t tp = 0; tp < 2; ++tp)
    {
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Case->GetSegmentation(tp), 4, 2, 3));
      CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Case->GetSegmentation(tp), 7, 2, 3));
    }

    m_Case->ApplyPropagation(1, { { lesion, MakePoint(5, 5, 25) } });
    m_Case->Accept(lesion, 2);
    CPPUNIT_ASSERT(!m_Case->GetResegmentationRequest(lesion, 1).SegmentBaseline);
  }

  void BusyCaseRefusesChanges()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->SetBusy(true);

    CPPUNIT_ASSERT_THROW(m_Case->Prompt(0, MakePoint(2, 2, 2)), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(m_Case->DeleteLesion(lesion), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(m_Case->Unlock(lesion, 0), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } }), mitk::LongiTrack::CaseBusyException);
    CPPUNIT_ASSERT_THROW(m_Case->AppendTimepoint(AddImage(m_Storage, "late", 40.0)), mitk::LongiTrack::CaseBusyException);

    CPPUNIT_ASSERT_NO_THROW(m_Case->GetPropagationInputs(0));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Case->GetLesions().size());

    m_Case->SetBusy(false);
    CPPUNIT_ASSERT_NO_THROW(m_Case->Unlock(lesion, 0));
  }

  void ChangesAreSignalled()
  {
    int changes = 0;
    QObject::connect(m_Case.get(), &Case::Changed, [&changes]() { ++changes; });

    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 11) } });
    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(3, changes);
  }

  void TimepointChangesAreSignalledBeforeTheChange()
  {
    QStringList emitted;
    QObject::connect(m_Case.get(), &Case::TimepointsChanged, [&emitted]() { emitted << "timepoints"; });
    QObject::connect(m_Case.get(), &Case::Changed, [&emitted]() { emitted << "changed"; });

    m_Case->Reorder({ 1, 0, 2 });
    m_Case->AppendTimepoint(AddImage(m_Storage, "late", 40.0));
    CPPUNIT_ASSERT(QStringList({ "timepoints", "changed", "timepoints", "changed" }) == emitted);

    emitted.clear();
    m_Case->Prompt(0, MakePoint(1, 1, 1));
    CPPUNIT_ASSERT_MESSAGE("lesion changes leave the timepoints alone", QStringList({ "changed" }) == emitted);
  }

  void OutOfBoundsBelongsToTheProposal()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 13), true } });
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->ProposalOutOfBounds);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->IsClippedProposal());

    m_Case->MovePoint(lesion, 1, MakePoint(5, 5, 13));
    CPPUNIT_ASSERT_MESSAGE("a point the user moved is no clipped proposal", !m_Case->GetEntry(lesion, 1)->IsClippedProposal());

    m_Case->MarkNotAssessable(lesion, 1);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->ProposalOutOfBounds);
    m_Case->Unskip(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("Un-skip restores the clipped proposal", m_Case->GetEntry(lesion, 1)->IsClippedProposal());

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 13) } });
    CPPUNIT_ASSERT_MESSAGE("a new proposal replaces the flag", !m_Case->GetEntry(lesion, 1)->ProposalOutOfBounds);

    m_Case->ApplyPropagation(0, { { lesion, std::nullopt, true } });
    CPPUNIT_ASSERT_MESSAGE("without a proposal nothing is clipped", !m_Case->GetEntry(lesion, 1)->ProposalOutOfBounds);
  }

  void ADecisionClearsTheStalePoint()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 13) } });
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(3, 4, 3));
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->PointStale);

    // Deciding on the follow-up after the start moved is the check the stale flag asks for.
    m_Case->MarkAbsent(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("an Absent decided after the start moved is current", !m_Case->GetEntry(lesion, 1)->PointStale);
  }

  /** The lesion's follow-up decided, then its start moved and accepted again. */
  void MoveTheStart(const LesionUID& lesion)
  {
    m_Case->Unlock(lesion, 0);
    CPPUNIT_ASSERT_MESSAGE("not while the start is unlocked", !m_Case->IsUnderReview(lesion, 1));
    m_Case->MovePoint(lesion, 0, MakePoint(3, 4, 3));
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 1));
  }

  void ADecisionUnderReviewIsKeptOrChanged()
  {
    const auto accepted = this->PromptAndAccept(0);
    const auto acceptedPoint = m_Case->GetEntry(accepted, 1)->Point.value();
    this->MoveTheStart(accepted);
    m_Case->Accept(accepted, 1);
    CPPUNIT_ASSERT(!m_Case->IsUnderReview(accepted, 1));
    CPPUNIT_ASSERT(PointState::Accepted == m_Case->GetEntry(accepted, 1)->State);
    CPPUNIT_ASSERT_MESSAGE("keeping leaves the point where it was", acceptedPoint == m_Case->GetEntry(accepted, 1)->Point.value());

    const auto absent = m_Case->Prompt(0, MakePoint(5, 5, 3));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    this->MoveTheStart(absent);
    m_Case->MarkNotAssessable(absent, 1);
    CPPUNIT_ASSERT(!m_Case->IsUnderReview(absent, 1));
    CPPUNIT_ASSERT(PointState::NotAssessable == m_Case->GetEntry(absent, 1)->State);

    CPPUNIT_ASSERT_THROW_MESSAGE("a current decision cannot be decided again", m_Case->MarkAbsent(absent, 1), mitk::LongiTrack::InvalidActionException);
  }

  void MovingAPointUnderReviewReopensTheDecision()
  {
    const auto absent = m_Case->Prompt(0, MakePoint(5, 5, 3));
    m_Case->ApplyPropagation(0, { { absent, MakePoint(5, 5, 13) } });
    m_Case->MarkAbsent(absent, 1);
    this->MoveTheStart(absent);

    m_Case->MovePoint(absent, 1, MakePoint(6, 5, 13));
    auto entry = m_Case->GetEntry(absent, 1).value();
    CPPUNIT_ASSERT_MESSAGE("found after all: the point waits for Accept", PointState::Proposed == entry.State);
    CPPUNIT_ASSERT(MakePoint(6, 5, 13) == entry.Point.value());
    CPPUNIT_ASSERT(!entry.PointStale);
    CPPUNIT_ASSERT(!m_Case->IsUnderReview(absent, 1));

    m_Case->Accept(absent, 1);
    CPPUNIT_ASSERT(PointState::Accepted == m_Case->GetEntry(absent, 1)->State);
  }

  /** A lesion whose start was segmented with the follow-up under review, after the start moved. */
  LesionUID SegmentedUnderReview()
  {
    const auto lesion = this->PromptAndAccept(0);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    this->MoveTheStart(lesion);
    this->Segment(m_Case->GetSegmentationRequests(0).front());

    const auto start = m_Case->GetEntry(lesion, 0).value();
    CPPUNIT_ASSERT(start.Basis.has_value() && start.Basis->FollowupPoint.has_value());
    CPPUNIT_ASSERT(!start.MaskStale);
    return lesion;
  }

  void MovingAPointUnderReviewMakesTheStartMaskStale()
  {
    const auto lesion = this->SegmentedUnderReview();

    m_Case->MovePoint(lesion, 1, MakePoint(6, 5, 14));
    CPPUNIT_ASSERT_MESSAGE("the start's mask was computed with the old follow-up point", m_Case->GetEntry(lesion, 0)->MaskStale);

    m_Case->Accept(lesion, 1);
    const auto requests = m_Case->GetSegmentationRequests(0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), requests.size());
    CPPUNIT_ASSERT(requests.front().SegmentBaseline);
  }

  void EndingAChainUnderReviewMakesTheStartMaskStale()
  {
    const auto lesion = this->SegmentedUnderReview();

    m_Case->MarkAbsent(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("the start's mask was computed with a point now absent", m_Case->GetEntry(lesion, 0)->MaskStale);

    const auto requests = m_Case->GetSegmentationRequests(0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), requests.size());
    CPPUNIT_ASSERT(!requests.front().FollowupPoint.has_value());
    CPPUNIT_ASSERT(requests.front().SegmentBaseline);
  }

  void MovingAPointUnderReviewMakesTheLaterEntriesWait()
  {
    const auto lesion = this->PromptAndAccept(0);
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(4, 4, 24) } });
    m_Case->Accept(lesion, 2);
    this->MoveTheStart(lesion);
    CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 2));

    m_Case->Accept(lesion, 2);
    CPPUNIT_ASSERT_MESSAGE("kept early", !m_Case->GetEntry(lesion, 2)->PointStale);

    m_Case->MovePoint(lesion, 1, MakePoint(6, 4, 14));
    CPPUNIT_ASSERT_MESSAGE("derived from the point that moved", m_Case->GetEntry(lesion, 2)->PointStale);

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 2));
  }

  void MovingAStaleProposalKeepsTheUsersPoint()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 13) } });
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(3, 4, 3));
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->PointStale);

    m_Case->MovePoint(lesion, 1, MakePoint(5, 4, 13));
    CPPUNIT_ASSERT_MESSAGE("the user's point is newer than the start's move", !m_Case->GetEntry(lesion, 1)->PointStale);
    CPPUNIT_ASSERT_MESSAGE("Propagate would replace the user's point", m_Case->GetPropagationInputs(0).empty());
  }

  void ErrorsNameLesionsByNumber()
  {
    const auto lesion = this->PromptAndAccept(0);
    const auto request = m_Case->GetSegmentationRequests(0).front();
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(3, 4, 3));

    try
    {
      this->Segment(request);
      CPPUNIT_FAIL("A request for a changed lesion must be refused.");
    }
    catch (const mitk::LongiTrack::InvalidActionException& e)
    {
      const std::string description = e.GetDescription();
      CPPUNIT_ASSERT_MESSAGE(description, std::string::npos != description.find("L1"));
      CPPUNIT_ASSERT_MESSAGE(description, std::string::npos == description.find(lesion));
    }
  }

  void AcceptMaskTakesTheCurrentMask()
  {
    const auto lesion = this->PromptAndAccept();
    CPPUNIT_ASSERT_THROW_MESSAGE("no mask yet", m_Case->AcceptMask(lesion, 1), mitk::LongiTrack::InvalidActionException);

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    CPPUNIT_ASSERT(!m_Case->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask not reviewed"), this->DescriptionOf(lesion, 1));

    m_Case->AcceptMask(lesion, 1);
    CPPUNIT_ASSERT(m_Case->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT_MESSAGE("each mask is accepted on its own", !m_Case->IsMaskAccepted(lesion, 0));
    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask accepted"), this->DescriptionOf(lesion, 1));
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 1)->AcceptedMask.has_value());
  }

  void AcceptanceEndsWithEveryNewOrStaleMask()
  {
    const auto lesion = this->PromptAndAccept();
    const auto acceptBoth = [&]()
      {
        m_Case->AcceptMask(lesion, 0);
        m_Case->AcceptMask(lesion, 1);
      };

    this->Segment(m_Case->GetSegmentationRequests(0).front());
    acceptBoth();
    this->Segment(m_Case->GetResegmentationRequest(lesion, 0));
    CPPUNIT_ASSERT_MESSAGE("a new mask needs review, also when it is the same",
      !m_Case->IsMaskAccepted(lesion, 0) && !m_Case->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->AcceptedMask.has_value());

    acceptBoth();
    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT(!m_Case->IsMaskAccepted(lesion, 1) && !m_Case->GetEntry(lesion, 1)->AcceptedMask.has_value());
    CPPUNIT_ASSERT_MESSAGE("the start's mask was predicted with the follow-up", !m_Case->IsMaskAccepted(lesion, 0));
    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask not reviewed"), this->DescriptionOf(lesion, 1));

    // Ending the chain clears the follow-up's mask; the start's mask, then
    // computed alone, goes stale with Un-skip.
    m_Case->MarkAbsent(lesion, 1);
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->AcceptedMask.has_value());
    CPPUNIT_ASSERT_MESSAGE("no mask, nothing to describe", this->DescriptionOf(lesion, 1).empty());
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->AcceptMask(lesion, 0);
    m_Case->Unskip(lesion, 1);
    CPPUNIT_ASSERT(!m_Case->IsMaskAccepted(lesion, 0) && !m_Case->GetEntry(lesion, 0)->AcceptedMask.has_value());

    const auto other = this->PromptAndAccept();
    this->Segment(*this->FindRequest(m_Case->GetSegmentationRequests(0), other), 6);
    m_Case->AcceptMask(other, 1);
    m_Case->Unlock(other, 1);
    m_Case->MarkNotAssessable(other, 1);
    CPPUNIT_ASSERT(!m_Case->GetEntry(other, 1)->AcceptedMask.has_value());
  }

  void AVoxelChangeUnacceptsTheMask()
  {
    const auto lesion = this->PromptAndAccept();
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->AcceptMask(lesion, 1);

    this->PaintVoxel(1, lesion, 9, 8, 6);
    CPPUNIT_ASSERT_MESSAGE("no observer needed: the voxels are read", !m_Case->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT(m_Case->IsMaskChangedSinceAcceptance(lesion, 1));
    CPPUNIT_ASSERT_MESSAGE("an outside edit does not make the mask stale", !m_Case->GetEntry(lesion, 1)->MaskStale);

    m_Case->AcceptMask(lesion, 1);
    CPPUNIT_ASSERT(m_Case->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT(!m_Case->IsMaskChangedSinceAcceptance(lesion, 1));
  }

  void MaskRegionFollowsTheVoxels()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    CPPUNIT_ASSERT(!m_Case->GetMaskRegion(lesion, 0).has_value());

    this->PaintVoxel(0, lesion, 2, 3, 4);
    CPPUNIT_ASSERT_EQUAL(itk::SizeValueType(1), m_Case->GetMaskRegion(lesion, 0).value().GetNumberOfPixels());

    this->PaintVoxel(0, lesion, 6, 5, 4);
    const auto region = m_Case->GetMaskRegion(lesion, 0);
    CPPUNIT_ASSERT(region.has_value());
    CPPUNIT_ASSERT_EQUAL(itk::IndexValueType(2), region->GetIndex(0));
    CPPUNIT_ASSERT_EQUAL(itk::IndexValueType(3), region->GetIndex(1));
    CPPUNIT_ASSERT_EQUAL(itk::IndexValueType(4), region->GetIndex(2));
    CPPUNIT_ASSERT_EQUAL(itk::SizeValueType(5), region->GetSize(0));
    CPPUNIT_ASSERT_EQUAL(itk::SizeValueType(3), region->GetSize(1));
    CPPUNIT_ASSERT_EQUAL(itk::SizeValueType(1), region->GetSize(2));

    this->PaintVoxel(1, lesion, 2, 3, 4);
    CPPUNIT_ASSERT_MESSAGE("voxels of the lesion's value where it has no label are not its mask",
      !m_Case->GetMaskRegion(lesion, 1).has_value());
  }

  void PointWorkKeepsTheMaskScans()
  {
    // The scans are cached by the group images' MTime; work on points alone must not cost a scan.
    const auto groupImageTimes = [this]()
      {
        std::vector<itk::ModifiedTimeType> times;
        for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
          times.push_back(m_Case->GetSegmentation(tp)->GetGroupImage(0)->GetMTime());
        return times;
      };
    const auto before = groupImageTimes();

    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 4) } });
    m_Case->MovePoint(lesion, 1, MakePoint(5, 4, 4));
    m_Case->Accept(lesion, 1);
    m_Case->GetSegmentation(1)->SetActiveLabel(static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion)));

    CPPUNIT_ASSERT(before == groupImageTimes());
  }

  void PromptSkipsValuesInUse()
  {
    m_Case->GetSegmentation(1)->AddLabel(mitk::Label::New(1, "drawn by hand"), 0, false, false);

    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    CPPUNIT_ASSERT_EQUAL(2u, m_Case->GetLesionNumber(lesion));
    CPPUNIT_ASSERT_EQUAL(3u, m_Case->GetLesionNumber(m_Case->Prompt(0, MakePoint(4, 3, 3))));
  }

  void AForeignLabelBlocksTheLesionsValue()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->GetSegmentation(1)->AddLabel(mitk::Label::New(1, "drawn by hand"), 0, false, false);

    try
    {
      m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 14) } });
      CPPUNIT_FAIL("the label drawn by hand blocks the lesion's value");
    }
    catch (const mitk::LongiTrack::InvalidActionException& e)
    {
      const std::string description = e.GetDescription();
      CPPUNIT_ASSERT_MESSAGE(description, std::string::npos != description.find("of L1."));
      CPPUNIT_ASSERT_MESSAGE(description, std::string::npos == description.find("lesion 1"));
    }

    CPPUNIT_ASSERT_EQUAL(std::string("drawn by hand"), m_Case->GetSegmentation(1)->GetLabel(1)->GetName());
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1).has_value());
  }

  void OpenNeedsTwoTimepoints()
  {
    auto taskList = mitk::SegmentationTaskList::New();
    taskList->SetProperty("org.mitk.longitrack.caseUID", mitk::StringProperty::New("1.2.3"));
    auto node = mitk::DataNode::New();
    node->SetData(taskList);
    m_Storage->Add(node);

    CPPUNIT_ASSERT_THROW(Case::Open(m_Storage, node), mitk::LongiTrack::InvalidCaseException);
  }

  void OpenRejectsARecordWithoutItsPoint()
  {
    this->PromptAndAccept(0);
    m_Case->GetSegmentation(1)->GetLabel(1)->RemoveProperty("org.mitk.longitrack.point");

    CPPUNIT_ASSERT_THROW(Case::Open(m_Storage, m_Case->GetTaskListNode()), mitk::LongiTrack::InvalidCaseException);
  }

  void ReopeningAPointTheUserSetKeepsNoProposal()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 1));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    m_Case->MovePoint(lesion, 1, MakePoint(7, 7, 17));
    m_Case->Accept(lesion, 1);

    m_Case->Unlock(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("unlocking keeps that the backend never proposed a point", PointState::NoProposal == this->StateOf(lesion, 1));

    // A point the user set is never replaced by a propagation, even after the start moved.
    m_Case->Unlock(lesion, 0);
    m_Case->MovePoint(lesion, 0, MakePoint(1, 2, 1));
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(!Contains(m_Case->GetPropagationInputs(0), lesion));
    CPPUNIT_ASSERT(MakePoint(7, 7, 17) == m_Case->GetEntry(lesion, 1)->Point.value());

    m_Case->Accept(lesion, 1);
    this->MoveTheStart(lesion);
    m_Case->MovePoint(lesion, 1, MakePoint(8, 7, 17));
    CPPUNIT_ASSERT_MESSAGE("moving it under review keeps it, too", PointState::NoProposal == this->StateOf(lesion, 1));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackCase)
