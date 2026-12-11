/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackExploration.h>
#include <mitkLongiTrackPairOverview.h>

#include <mitkIOUtil.h>
#include <mitkITKEventObserverGuard.h>
#include <mitkImageReadAccessor.h>
#include <mitkImageWriteAccessor.h>
#include <mitkProperties.h>
#include <mitkSegChangeOperationApplier.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkUndoController.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>
#include <QEventLoop>

#include <algorithm>
#include <memory>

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
    origin.Fill(0.0);
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);
    return image;
  }

  mitk::Image::Pointer BuildMask(unsigned int x)
  {
    auto mask = mitk::Image::New();
    unsigned int dim[3] = { SizeX, SizeY, SizeZ };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);

    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(voxels, SizeX * SizeY * SizeZ, mitk::Label::PixelType(0));
    voxels[(3 * SizeY + 2) * SizeX + x] = 1;
    return mask;
  }

  std::vector<mitk::Label::PixelType> Voxels(const mitk::Image* image)
  {
    mitk::ImageReadAccessor accessor(image);
    const auto* voxels = static_cast<const mitk::Label::PixelType*>(accessor.GetData());
    return { voxels, voxels + SizeX * SizeY * SizeZ };
  }

  mitk::UndoModel* UndoStack()
  {
    return mitk::UndoController::GetCurrentUndoModel();
  }

  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  /** Counts the ITK events of every object the case consists of. */
  class EventCounter
  {
  public:
    explicit EventCounter(const Case& aCase)
    {
      const auto observe = [this](const itk::Object* object)
        {
          m_Guards.emplace_back(object, itk::AnyEvent(), [this](const itk::EventObject&) { ++m_Count; });
        };

      for (auto* node : aCase.GetNodes())
      {
        observe(node);
        observe(node->GetData());
      }

      for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
      {
        const auto* segmentation = aCase.GetSegmentation(timepoint);
        observe(segmentation->GetGroupImage(0));
        for (const auto& label : segmentation->GetLabels())
          observe(label);
      }
    }

    int GetCount() const
    {
      return m_Count;
    }

  private:
    std::vector<mitk::ITKEventObserverGuard> m_Guards;
    int m_Count = 0;
  };
}

/** The case notices what the rest of the application does to its data. */
class mitkLongiTrackOutsideChangesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackOutsideChangesTestSuite);
  MITK_TEST(ReadingTheCaseWritesNothing);
  MITK_TEST(AnOutsideEditGivesOneChange);
  MITK_TEST(OwnActionsNeedNoSecondChange);
  MITK_TEST(TheDescriptionFollowsAnOutsideEdit);
  MITK_TEST(HandlingAChangeAgainWritesNothing);
  MITK_TEST(ARemovedEntryMakesTheLaterEntriesWait);
  MITK_TEST(AGapLeftFromOutsideIsNotPropagated);
  MITK_TEST(ARemovedStartDeletesTheLesion);
  MITK_TEST(AReplacedSegmentationIsTakenOver);
  MITK_TEST(RepropagatingAReplacedFollowupMakesItsOldMaskStale);
  MITK_TEST(AProposalIntoASegmentationReplacedDuringTheCallIsRefused);
  MITK_TEST(AProposalWhoseLaterSegmentationWasReplacedIsRefused);
  MITK_TEST(AMaskIntoASegmentationReplacedDuringTheCallIsRefused);
  MITK_TEST(TakingOverASegmentationAfterTheCallIsAChange);
  MITK_TEST(UnlockLeavesAnUnchangedStartOutOfItsUndoStep);
  MITK_TEST(DataOfAnotherKindInvalidatesTheCase);
  MITK_TEST(ASegmentationOffTheImageGridInvalidatesTheCase);
  MITK_TEST(AReplacedImageInvalidatesTheCase);
  MITK_TEST(ABrokenRecordInvalidatesTheCase);
  MITK_TEST(OpeningAnUntouchedCaseKeepsItSaved);
  MITK_TEST(UndoingAnOutsideDeleteOfTheStartKeepsTheCase);
  MITK_TEST(UndoRevertsAResegmentBeforeAnEarlierPaint);
  MITK_TEST(UndoAndRedoOfAPromptKeepTheCaseValid);
  MITK_TEST(UndoRevertsTheLatestCaseAction);
  MITK_TEST(ADragIsOneUndoStep);
  MITK_TEST(AReplacedStartsMaskWaitsForReview);
  CPPUNIT_TEST_SUITE_END();

  QCoreApplication* m_App = nullptr;
  std::string m_TempPath;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;
  int m_Changes = 0;

  void ProcessEvents()
  {
    m_App->processEvents(QEventLoop::AllEvents);
  }

  /** A replaced start segmentation keeps its mask current, but the mask needs review again. */
  void AReplacedStartsMaskWaitsForReview()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 0);
    m_Case->AcceptMask(lesion, 1);

    m_Case->GetSegmentationNode(0)->SetData(m_Case->GetSegmentation(0)->Clone());
    this->ProcessEvents();

    const auto start = m_Case->GetEntry(lesion, 0).value();
    CPPUNIT_ASSERT(start.Unlocked && !start.MaskStale);
    CPPUNIT_ASSERT(!m_Case->IsMaskAccepted(lesion, 0));

    const auto rows = mitk::LongiTrack::GetLesionRows(*m_Case, 0);
    const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& candidate) { return candidate.Lesion == lesion; });
    CPPUNIT_ASSERT(rows.end() != row);
    CPPUNIT_ASSERT_MESSAGE("the start's mask waits for review", std::find(row->MasksToReview.begin(), row->MasksToReview.end(),
      std::size_t(0)) != row->MasksToReview.end());
  }

  /** A lesion from TP1 over TP2 to TP3, accepted and segmented in both pairs. */
  LesionUID TrackedLesion()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } });
    m_Case->Accept(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front());
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(3, 3, 23) } });
    m_Case->Accept(lesion, 2);
    this->Segment(m_Case->GetSegmentationRequests(1).front());
    return lesion;
  }

  void Segment(const mitk::LongiTrack::SegmentationRequest& request, unsigned int x = 4)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(m_Case->GetImage(tp), m_TempPath));
    }

    const mitk::LongiTrack::ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    std::optional<mitk::LongiTrack::TimepointMask> followup;
    if (request.FollowupPoint.has_value())
      followup = mitk::LongiTrack::TimepointMask{ BuildMask(x), bounds, m_Scans[request.Pair + 1].get() };

    std::optional<mitk::LongiTrack::TimepointMask> baseline;
    if (request.SegmentBaseline)
      baseline = mitk::LongiTrack::TimepointMask{ BuildMask(x), bounds, m_Scans[request.Pair].get() };

    m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MaskProvenance{});
  }

  /** Paints one voxel of the lesion, as a Segmentation tool does. */
  void PaintVoxel(std::size_t timepoint, const LesionUID& lesion, unsigned int x)
  {
    auto* groupImage = m_Case->GetSegmentation(timepoint)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[(6 * SizeY + 8) * SizeX + x] =
        static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
    m_Case->GetSegmentationNode(timepoint)->Modified();
  }

  /** Removes the lesion's label, as the label inspector does. */
  void RemoveLabel(std::size_t timepoint, const LesionUID& lesion)
  {
    m_Case->GetSegmentation(timepoint)->RemoveLabels({ static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion)) });
    m_Case->GetSegmentationNode(timepoint)->Modified();
  }

  mitk::Label* LabelOf(const LesionUID& lesion, std::size_t timepoint) const
  {
    for (const auto& label : m_Case->GetSegmentation(timepoint)->GetLabels())
    {
      if (label->GetTrackingUID() == lesion)
        return label;
    }
    return nullptr;
  }

  /** Everything the tracking and exploration views read on a refresh. */
  void ReadAsTheViewsDo() const
  {
    m_Case->HasUnsavedChanges();

    for (std::size_t pair = 0; pair < m_Case->GetNumberOfPairs(); ++pair)
    {
      mitk::LongiTrack::GetLesionRows(*m_Case, pair);
      mitk::LongiTrack::GetPairProgress(*m_Case, pair);
      mitk::LongiTrack::GetPhase(*m_Case, pair);
      mitk::LongiTrack::GetOpenWorkCount(*m_Case, pair);
      for (const auto& lesion : m_Case->GetLesions())
        mitk::LongiTrack::GetHint(*m_Case, lesion, pair);
    }

    for (const auto& lesion : m_Case->GetLesions())
    {
      for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
      {
        m_Case->IsEditedByHand(lesion, timepoint);
        m_Case->IsPointCoveredByMask(lesion, timepoint);
        m_Case->IsMaskAccepted(lesion, timepoint);
      }
    }
  }

public:
  void setUp() override
  {
    static int argc = 0;
    m_App = new QCoreApplication(argc, nullptr);

    // The undo stack is process-wide; the Workbench's interactors create it.
    [[maybe_unused]] const mitk::UndoController undoController(mitk::UndoController::VERBOSE_LIMITEDLINEARUNDO);
    UndoStack()->Clear();

    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackOutsideChangesTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();

    std::vector<mitk::DataNode*> images;
    for (int tp = 0; tp < 3; ++tp)
    {
      auto node = mitk::DataNode::New();
      node->SetName("TP" + std::to_string(tp));
      node->SetData(BuildImage(10.0 * tp));
      m_Storage->Add(node);
      images.push_back(node);
    }

    m_Case = Case::Create(m_Storage, images, "patient");
    m_Changes = 0;
    QObject::connect(m_Case.get(), &Case::Changed, [this]() { ++m_Changes; });
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;

    std::error_code error;
    fs::remove_all(m_TempPath, error);

    UndoStack()->Clear();
    delete m_App;
    m_App = nullptr;
  }

  void ReadingTheCaseWritesNothing()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 1);
    m_Case->SetWorkingDirectory(fs::path(m_TempPath) / "case");

    // A label added as a copy, as from another segmentation, has properties
    // newer than itself. Reading the label's time would catch up with them
    // by modifying the label, and with it the segmentation.
    m_Case->GetSegmentation(0)->AddLabel(mitk::Label::New(50, "drawn by hand"), 0, true, false);
    this->ProcessEvents();

    EventCounter events(*m_Case);
    this->ReadAsTheViewsDo();
    CPPUNIT_ASSERT_EQUAL(0, events.GetCount());
    CPPUNIT_ASSERT_MESSAGE("the added label is a change", m_Case->HasUnsavedChanges());
  }

  void AnOutsideEditGivesOneChange()
  {
    const auto lesion = this->TrackedLesion();
    this->ProcessEvents();

    m_Changes = 0;
    this->PaintVoxel(1, lesion, 9);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("handled once the edit is done, not within it", 0, m_Changes);
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("voxels", 1, m_Changes);

    m_Changes = 0;
    m_Case->GetSegmentation(2)->GetLabel(static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion)))->SetName("renamed");
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("label", 1, m_Changes);

    m_Changes = 0;
    this->RemoveLabel(2, lesion);
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("label removed", 1, m_Changes);

    m_Changes = 0;
    m_Case->GetSegmentationNode(1)->SetData(m_Case->GetSegmentation(1)->Clone());
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("data replaced", 1, m_Changes);

    m_Changes = 0;
    m_Case->GetSegmentationNode(1)->SetBoolProperty("visible", false);
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a node's property is no change of the case", 0, m_Changes);
  }

  void OwnActionsNeedNoSecondChange()
  {
    const auto lesion = this->TrackedLesion();
    this->ProcessEvents();

    m_Changes = 0;
    m_Case->Unlock(lesion, 2);
    CPPUNIT_ASSERT_EQUAL(1, m_Changes);
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL(1, m_Changes);
  }

  void TheDescriptionFollowsAnOutsideEdit()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask accepted"), this->LabelOf(lesion, 1)->GetDescription());

    this->PaintVoxel(1, lesion, 9);
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask not reviewed"), this->LabelOf(lesion, 1)->GetDescription());
    CPPUNIT_ASSERT_MESSAGE("the acceptance is kept, so the review knows the mask changed after it",
      m_Case->IsMaskChangedSinceAcceptance(lesion, 1));

    for (std::size_t timepoint = 0; timepoint < 3; ++timepoint)
      CPPUNIT_ASSERT_MESSAGE("the edit may be the correction itself, so no mask turns stale", !m_Case->GetEntry(lesion, timepoint)->MaskStale);
  }

  void HandlingAChangeAgainWritesNothing()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 2);
    this->RemoveLabel(1, lesion);
    this->PaintVoxel(2, lesion, 9);
    this->ProcessEvents();

    // A label event without a change makes the case look again.
    m_Changes = 0;
    m_Case->GetSegmentation(2)->InvokeEvent(mitk::LabelModifiedEvent(static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion))));
    EventCounter events(*m_Case);
    this->ProcessEvents();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("nothing is written twice", 0, events.GetCount());
    CPPUNIT_ASSERT_EQUAL(1, m_Changes);
  }

  void ARemovedEntryMakesTheLaterEntriesWait()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 0);
    m_Case->AcceptMask(lesion, 2);

    this->RemoveLabel(1, lesion);
    this->ProcessEvents();

    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1).has_value());
    CPPUNIT_ASSERT_MESSAGE("Propagate offers the lesion again", !m_Case->GetPropagationInputs(0).empty());

    const auto later = m_Case->GetEntry(lesion, 2).value();
    CPPUNIT_ASSERT(later.PointStale);
    CPPUNIT_ASSERT(later.MaskStale);
    CPPUNIT_ASSERT_MESSAGE("the start's mask was predicted with the removed entry", m_Case->GetEntry(lesion, 0)->MaskStale);
  }

  void AGapLeftFromOutsideIsNotPropagated()
  {
    using Kind = mitk::LongiTrack::ExplorationCell::Kind;
    using OpenWork = mitk::LongiTrack::ExplorationCell::OpenWork;
    using mitk::LongiTrack::CellNoticeKind;

    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } });
    m_Case->Accept(lesion, 1);
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(3, 3, 23) } });
    m_Case->MarkAbsent(lesion, 2);

    this->RemoveLabel(1, lesion);
    this->ProcessEvents();
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1).has_value());
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 2).has_value());

    const auto rows = mitk::LongiTrack::GetExplorationRows(*m_Case, [](const LesionUID&, std::size_t)
      {
        return std::optional<double>();
      });
    const auto& gap = rows.front().Cells[1];
    CPPUNIT_ASSERT_MESSAGE("the chain goes on past the gap, so Propagate fills it",
      Kind::Open == gap.State && OpenWork::NotPropagated == gap.Work);
    CPPUNIT_ASSERT_EQUAL(1u, mitk::LongiTrack::GetOpenCounts(rows, m_Case->GetNumberOfTimepoints())[1]);

    const auto gapNotice = mitk::LongiTrack::GetCellNotice(*m_Case, lesion, 1);
    CPPUNIT_ASSERT(gapNotice.has_value() && CellNoticeKind::NotPropagated == gapNotice->Kind);

    const auto afterGap = mitk::LongiTrack::GetCellNotice(*m_Case, lesion, 2);
    CPPUNIT_ASSERT_MESSAGE("no earlier position across the gap",
      afterGap.has_value() && CellNoticeKind::NoPosition == afterGap->Kind && !afterGap->Timepoint.has_value());

    // The pair table agrees: the lesion started on TP1, so in TP2 -> TP3 it waits for the gap to be filled.
    const auto row = mitk::LongiTrack::GetLesionRows(*m_Case, 1).front();
    CPPUNIT_ASSERT(mitk::LongiTrack::NextStep::Pending == mitk::LongiTrack::GetNextStep(row));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::LongiTrack::GetPairProgress(*m_Case, 1).Pending);
    const auto hint = mitk::LongiTrack::GetHint(*m_Case, lesion, 1);
    CPPUNIT_ASSERT_MESSAGE(hint, 0 == hint.rfind("Pending", 0));
    CPPUNIT_ASSERT_MESSAGE(hint, std::string::npos != hint.find("propagate"));
  }

  void ARemovedStartDeletesTheLesion()
  {
    const auto lesion = this->TrackedLesion();
    QStringList notices;
    QObject::connect(m_Case.get(), &Case::Notice, [&notices](const QString& notice) { notices << notice; });

    this->RemoveLabel(0, lesion);
    this->ProcessEvents();

    CPPUNIT_ASSERT(m_Case->GetLesions().empty());
    CPPUNIT_ASSERT_EQUAL(qsizetype(1), notices.size());
    CPPUNIT_ASSERT(notices.front().contains("L1"));
  }

  void AReplacedSegmentationIsTakenOver()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 1);

    auto replacement = m_Case->GetSegmentation(1)->Clone();
    replacement->GetPropertyList()->RemoveProperty("org.mitk.longitrack.caseUID");
    replacement->GetPropertyList()->RemoveProperty("org.mitk.longitrack.taskIndex");
    m_Case->GetSegmentationNode(1)->SetData(replacement);
    this->ProcessEvents();

    CPPUNIT_ASSERT(replacement.GetPointer() == m_Case->GetSegmentation(1));
    CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 1));
    CPPUNIT_ASSERT_MESSAGE("its masks need review again", !m_Case->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1)->MaskStale);
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 2)->PointStale);

    // The case is found again from its nodes.
    CPPUNIT_ASSERT_NO_THROW(Case::Open(m_Storage, m_Case->GetTaskListNode()));
  }

  void RepropagatingAReplacedFollowupMakesItsOldMaskStale()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->GetSegmentationNode(1)->SetData(m_Case->GetSegmentation(1)->Clone());
    this->ProcessEvents();

    CPPUNIT_ASSERT(m_Case->CanRepropagate(lesion, 0));
    CPPUNIT_ASSERT_MESSAGE("the replacement may hold the corrected mask", !m_Case->GetEntry(lesion, 1)->MaskStale);

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 3, 13) } });
    CPPUNIT_ASSERT_MESSAGE("the mask was computed with the old point", m_Case->GetEntry(lesion, 1)->MaskStale);

    m_Case->Accept(lesion, 1);
    const auto requests = m_Case->GetSegmentationRequests(0);
    CPPUNIT_ASSERT(std::any_of(requests.begin(), requests.end(), [&lesion](const auto& request) { return request.Lesion == lesion; }));
  }

  void AProposalIntoASegmentationReplacedDuringTheCallIsRefused()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    QStringList notices;
    QObject::connect(m_Case.get(), &Case::Notice, [&notices](const QString& notice) { notices << notice; });

    m_Case->SetBusy(true);
    auto replacement = m_Case->GetSegmentation(1)->Clone();
    m_Case->GetSegmentationNode(1)->SetData(replacement);
    this->ProcessEvents();
    m_Case->SetBusy(false);

    // As the session's finisher does: right after the call, before the deferred handling runs.
    CPPUNIT_ASSERT_THROW(m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } }), mitk::LongiTrack::InvalidActionException);
    this->ProcessEvents();

    CPPUNIT_ASSERT(replacement.GetPointer() == m_Case->GetSegmentation(1));
    CPPUNIT_ASSERT(!m_Case->GetEntry(lesion, 1).has_value());
    const auto inputs = m_Case->GetPropagationInputs(0);
    CPPUNIT_ASSERT(std::any_of(inputs.begin(), inputs.end(), [&lesion](const auto& input) { return input.Lesion == lesion; }));
    CPPUNIT_ASSERT(notices.isEmpty());
  }

  void AProposalWhoseLaterSegmentationWasReplacedIsRefused()
  {
    const auto lesion = this->TrackedLesion();
    this->ProcessEvents();

    m_Case->SetBusy(true);
    auto replacement = m_Case->GetSegmentation(2)->Clone();
    m_Case->GetSegmentationNode(2)->SetData(replacement);
    this->ProcessEvents();
    m_Case->SetBusy(false);

    // The new point on TP2 would turn TP3's point and mask stale, in a segmentation the case no longer keeps.
    CPPUNIT_ASSERT_THROW(m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 3, 13) } }),
      mitk::LongiTrack::SegmentationReplacedException);
    this->ProcessEvents();

    CPPUNIT_ASSERT(replacement.GetPointer() == m_Case->GetSegmentation(2));
    CPPUNIT_ASSERT(MakePoint(3, 3, 13) == m_Case->GetEntry(lesion, 1)->Point.value());
  }

  void AMaskIntoASegmentationReplacedDuringTheCallIsRefused()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } });
    m_Case->Accept(lesion, 1);
    const auto request = m_Case->GetSegmentationRequests(0).front();
    this->ProcessEvents();

    m_Case->SetBusy(true);
    m_Case->GetSegmentationNode(1)->SetData(m_Case->GetSegmentation(1)->Clone());
    this->ProcessEvents();
    m_Case->SetBusy(false);

    CPPUNIT_ASSERT_THROW(this->Segment(request), mitk::LongiTrack::SegmentationReplacedException);
  }

  void TakingOverASegmentationAfterTheCallIsAChange()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    this->ProcessEvents();

    m_Case->SetBusy(true);
    auto replacement = m_Case->GetSegmentation(0)->Clone();
    m_Case->GetSegmentationNode(0)->SetData(replacement);
    this->ProcessEvents();

    m_Changes = 0;
    m_Case->SetBusy(false);
    this->ProcessEvents();

    CPPUNIT_ASSERT(replacement.GetPointer() == m_Case->GetSegmentation(0));
    CPPUNIT_ASSERT(m_Case->GetEntry(lesion, 0)->Unlocked);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the views learn of the segmentation taken over", 1, m_Changes);
  }

  void UnlockLeavesAnUnchangedStartOutOfItsUndoStep()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } });
    m_Case->Accept(lesion, 1);
    m_Case->Unlock(lesion, 1);
    this->ProcessEvents();

    // Without a mask, the start has nothing to turn stale, so undoing the unlock leaves its labels alone.
    int events = 0;
    const mitk::ITKEventObserverGuard guard(m_Case->GetSegmentation(0), itk::AnyEvent(), [&events](const itk::EventObject&) { ++events; });
    mitk::UndoController::GetCurrentUndoModel()->Undo();

    CPPUNIT_ASSERT_EQUAL(0, events);
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::Accepted == m_Case->GetEntry(lesion, 1)->State);
  }

  void DataOfAnotherKindInvalidatesTheCase()
  {
    this->TrackedLesion();
    QString reason;
    QObject::connect(m_Case.get(), &Case::Invalidated, [&reason](const QString& why) { reason = why; });

    m_Case->GetSegmentationNode(1)->SetData(BuildImage(10.0));
    CPPUNIT_ASSERT_MESSAGE("at once, before anything reads the data", !reason.isEmpty());
    CPPUNIT_ASSERT(reason == m_Case->GetInvalidReason());

    m_Changes = 0;
    this->ProcessEvents();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("an invalid case is quiet", 0, m_Changes);
    CPPUNIT_ASSERT_NO_THROW(this->ReadAsTheViewsDo());
  }

  void ASegmentationOffTheImageGridInvalidatesTheCase()
  {
    this->TrackedLesion();
    this->ProcessEvents();
    QString reason;
    QObject::connect(m_Case.get(), &Case::Invalidated, [&reason](const QString& why) { reason = why; });

    // As Autocrop leaves it: the labels with their records, on a grid of its own.
    const auto* held = m_Case->GetSegmentation(1);
    auto replacement = mitk::MultiLabelSegmentation::New();
    replacement->Initialize(BuildImage(15.0));
    replacement->ReplaceGroupLabels(0, held->GetConstLabelsByValue(held->GetLabelValuesByGroup(0)));
    m_Case->GetSegmentationNode(1)->SetData(replacement);
    CPPUNIT_ASSERT_MESSAGE("at once, as for data of another kind", reason.contains("voxel grid"));
    CPPUNIT_ASSERT(reason == m_Case->GetInvalidReason());

    m_Changes = 0;
    this->ProcessEvents();
    CPPUNIT_ASSERT_MESSAGE("not taken over", held == m_Case->GetSegmentation(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("an invalid case is quiet", 0, m_Changes);
    CPPUNIT_ASSERT_NO_THROW(this->ReadAsTheViewsDo());
  }

  void AReplacedImageInvalidatesTheCase()
  {
    bool invalidated = false;
    QObject::connect(m_Case.get(), &Case::Invalidated, [&invalidated]() { invalidated = true; });

    m_Case->GetImageNode(0)->SetData(BuildImage(0.0));
    CPPUNIT_ASSERT(invalidated);
  }

  void ABrokenRecordInvalidatesTheCase()
  {
    const auto lesion = this->TrackedLesion();
    this->ProcessEvents();

    QString reason;
    QObject::connect(m_Case.get(), &Case::Invalidated, [&reason](const QString& why) { reason = why; });

    // The label now names another lesion, which shares the value of the first.
    const auto value = QString::number(m_Case->GetLesionNumber(lesion));
    this->LabelOf(lesion, 2)->SetTrackingUID("1.2.3");
    this->ProcessEvents();
    CPPUNIT_ASSERT_MESSAGE("a changed Tracking UID", !reason.isEmpty());
    CPPUNIT_ASSERT_MESSAGE(reason.toStdString(), reason.contains("label value " + value));
    CPPUNIT_ASSERT_MESSAGE(reason.toStdString(), !reason.contains("Tracking UID was changed"));
  }

  void OpeningAnUntouchedCaseKeepsItSaved()
  {
    const auto lesion = this->TrackedLesion();
    m_Case->AcceptMask(lesion, 0);
    m_Case->AcceptMask(lesion, 1);
    m_Case->SetWorkingDirectory(fs::path(m_TempPath) / "case");

    auto storage = mitk::StandaloneDataStorage::New();
    const auto reopened = Case::OpenFile(storage, fs::path(m_TempPath) / "case" / mitk::LongiTrack::CaseFileName);
    CPPUNIT_ASSERT(!reopened->HasUnsavedChanges());
    CPPUNIT_ASSERT(reopened->IsMaskAccepted(lesion, 1));
    CPPUNIT_ASSERT(!reopened->IsMaskAccepted(lesion, 2));
  }

  void UndoingAnOutsideDeleteOfTheStartKeepsTheCase()
  {
    const auto lesion = this->TrackedLesion();
    this->ProcessEvents();

    // As the label inspector removes a label.
    auto* segmentation = m_Case->GetSegmentation(0);
    {
      mitk::SegGroupModifyUndoRedoHelper undo(segmentation, { 0 }, true);
      segmentation->RemoveLabels({ static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion)) });
      undo.RegisterUndoRedoOperationEvent("Remove label");
    }
    this->ProcessEvents();
    CPPUNIT_ASSERT(m_Case->GetLesions().empty());

    UndoStack()->Undo();
    this->ProcessEvents();

    CPPUNIT_ASSERT_MESSAGE(m_Case->GetInvalidReason().toStdString(), m_Case->GetInvalidReason().isEmpty());
    CPPUNIT_ASSERT(std::vector<LesionUID>{ lesion } == m_Case->GetLesions());
    CPPUNIT_ASSERT(PointState::Prompted == m_Case->GetEntry(lesion, 0)->State);
  }

  void UndoRevertsAResegmentBeforeAnEarlierPaint()
  {
    const auto lesion = this->TrackedLesion();
    this->ProcessEvents();

    // As a Segmentation tool registers a stroke.
    {
      mitk::SegGroupModifyUndoRedoHelper undo(m_Case->GetSegmentation(1), { 0 }, false, 0, true, false, true);
      this->PaintVoxel(1, lesion, 9);
      undo.RegisterUndoRedoOperationEvent("Paint");
    }
    this->ProcessEvents();
    const auto painted = Voxels(m_Case->GetSegmentation(1)->GetGroupImage(0));

    this->Segment(m_Case->GetResegmentationRequest(lesion, 0), 5);
    this->ProcessEvents();
    CPPUNIT_ASSERT(painted != Voxels(m_Case->GetSegmentation(1)->GetGroupImage(0)));

    UndoStack()->Undo();
    this->ProcessEvents();
    CPPUNIT_ASSERT_MESSAGE("the re-segment is undone, not the paint before it", painted == Voxels(m_Case->GetSegmentation(1)->GetGroupImage(0)));

    UndoStack()->Redo();
    this->ProcessEvents();
    CPPUNIT_ASSERT_MESSAGE(m_Case->GetInvalidReason().toStdString(), m_Case->GetInvalidReason().isEmpty());
    CPPUNIT_ASSERT_MESSAGE("the redone mask is the transferred one", !m_Case->IsEditedByHand(lesion, 1));
  }

  void UndoAndRedoOfAPromptKeepTheCaseValid()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    const auto number = m_Case->GetLesionNumber(lesion);

    UndoStack()->Undo();
    this->ProcessEvents();
    CPPUNIT_ASSERT(m_Case->GetLesions().empty());

    UndoStack()->Redo();
    this->ProcessEvents();
    CPPUNIT_ASSERT_MESSAGE(m_Case->GetInvalidReason().toStdString(), m_Case->GetInvalidReason().isEmpty());
    CPPUNIT_ASSERT(std::vector<LesionUID>{ lesion } == m_Case->GetLesions());
    CPPUNIT_ASSERT_EQUAL(number, m_Case->GetLesionNumber(lesion));
  }

  void UndoRevertsTheLatestCaseAction()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } });
    m_Case->Accept(lesion, 1);

    UndoStack()->Undo();
    this->ProcessEvents();
    CPPUNIT_ASSERT(PointState::Proposed == m_Case->GetEntry(lesion, 1)->State);
  }

  void ADragIsOneUndoStep()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 3, 13) } });

    // A drag moves the point once per event loop pass.
    for (const double x : { 4.0, 5.0, 6.0 })
      m_Case->MovePoint(lesion, 1, MakePoint(x, 3, 13));

    UndoStack()->Undo();
    this->ProcessEvents();
    CPPUNIT_ASSERT(MakePoint(3, 3, 13) == m_Case->GetEntry(lesion, 1)->Point.value());

    UndoStack()->Undo();
    this->ProcessEvents();
    CPPUNIT_ASSERT_MESSAGE("the step before the drag is the propagation", !m_Case->GetEntry(lesion, 1).has_value());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackOutsideChanges)
