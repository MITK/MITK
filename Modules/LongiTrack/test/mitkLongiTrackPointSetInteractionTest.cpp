/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackPointSetInteraction.h>

#include <mitkLongiTrackScanFile.h>

#include <mitkDisplayActionEventBroadcast.h>
#include <mitkIOUtil.h>
#include <mitkImageGenerator.h>
#include <mitkImageWriteAccessor.h>
#include <mitkInteractionConst.h>
#include <mitkMousePressEvent.h>
#include <mitkPointOperation.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

#include <QElapsedTimer>

#include <algorithm>

namespace
{
  using mitk::LongiTrack::Column;
  using Mode = mitk::LongiTrack::PointSetInteraction::Mode;

  void Pump(int milliseconds = 30)
  {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
      QApplication::processEvents(QEventLoop::AllEvents, 10);
  }

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8);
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

  mitk::PointSet* PointsOf(mitk::DataNode* node)
  {
    return static_cast<mitk::PointSet*>(node->GetData());
  }

  /** What the point set interactor does when the user clicks or drags. */
  void Interact(mitk::DataNode* node, mitk::OperationType type, int id, const mitk::Point3D& point)
  {
    mitk::PointOperation operation(type, 0, point, id);
    PointsOf(node)->ExecuteOperation(&operation);
  }

  /** Whether a node of the column shows the point selected, which is how the focused lesion's point is marked. */
  bool IsMarked(const mitk::LongiTrack::PointSetInteraction& points, Column column, const mitk::Point3D& point)
  {
    for (auto* node : points.GetNodes(column))
    {
      const auto* pointSet = PointsOf(node);
      for (auto iter = pointSet->Begin(); iter != pointSet->End(); ++iter)
      {
        if (pointSet->GetSelectInfo(iter->Index()) && iter->Value().EuclideanDistanceTo(point) < 1e-6)
          return true;
      }
    }

    return false;
  }

  std::string LabelOf(mitk::DataNode* node)
  {
    return node->GetProperty("label")->GetValueAsString();
  }

  /** Counts the events a display broadcast lets through to its state machine. */
  class CountingBroadcast : public mitk::DisplayActionEventBroadcast
  {
  public:
    mitkClassMacro(CountingBroadcast, mitk::DisplayActionEventBroadcast);
    itkFactorylessNewMacro(Self);

    int NumberOfHandledEvents = 0;

  protected:
    bool FilterEvents(mitk::InteractionEvent*, mitk::DataNode*) override
    {
      ++NumberOfHandledEvents;
      return false;
    }
  };

  bool PassesLeftPress(CountingBroadcast* broadcast)
  {
    mitk::Point2D position;
    position.Fill(0.0);
    const auto before = broadcast->NumberOfHandledEvents;
    broadcast->Notify(mitk::MousePressEvent::New(nullptr, position, mitk::InteractionEvent::LeftMouseButton,
      mitk::InteractionEvent::NoKey, mitk::InteractionEvent::LeftMouseButton).GetPointer(), false);
    return broadcast->NumberOfHandledEvents > before;
  }

  /** A full-size backend mask with one voxel set at (x,y,z). */
  mitk::Image::Pointer BuildMask(const mitk::Image* image, unsigned int x, unsigned int y, unsigned int z)
  {
    auto mask = mitk::Image::New();
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, image->GetDimensions());

    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    const auto sizeX = image->GetDimension(0);
    const auto sizeY = image->GetDimension(1);
    std::fill_n(voxels, sizeX * sizeY * image->GetDimension(2), mitk::Label::PixelType(0));
    voxels[(z * sizeY + y) * sizeX + x] = 1;
    return mask;
  }
}

/** The active pair's points follow the case, and edits of them become case actions. */
class mitkLongiTrackPointSetInteractionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackPointSetInteractionTestSuite);
  MITK_TEST(NodesAreHiddenHelperObjects);
  MITK_TEST(PointsAreRebuiltFromTheLabels);
  MITK_TEST(EveryPointReadsItsLesionNumber);
  MITK_TEST(TheFocusedLesionsPointIsMarked);
  MITK_TEST(PromptModeAddsALesion);
  MITK_TEST(ClicksOutsideAModeAreReverted);
  MITK_TEST(ShiftClickSetsTheFocusedLesionsEditablePoint);
  MITK_TEST(APointUnderReviewIsEditable);
  MITK_TEST(ClickWithoutAnEditableFocusIsReverted);
  MITK_TEST(PromptModeKeepsLeftClicksFromTheDisplay);
  MITK_TEST(PointsCoveredByACurrentMaskAreHidden);
  MITK_TEST(DraggingAnEditablePointMovesTheCasePoint);
  MITK_TEST(ArmingAnotherToolEndsTheMode);
  MITK_TEST(ARefusedClaimLeavesTheModeOff);
  MITK_TEST(OnlyTheActivePairIsShown);
  MITK_TEST(NodesLeaveTheStorageWithTheInteraction);
  CPPUNIT_TEST_SUITE_END();

  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::unique_ptr<mitk::LongiTrack::PointSetInteraction> m_Points;

  mitk::DataNode* Confirmed(Column column) const { return m_Points->GetNodes(column)[0]; }
  mitk::DataNode* Editable(Column column) const { return m_Points->GetNodes(column)[1]; }

public:
  void setUp() override
  {
    EnsureQApplication();
    m_Storage = mitk::StandaloneDataStorage::New();
    auto a = AddImage(m_Storage, "TP A", 0.0);
    auto b = AddImage(m_Storage, "TP B", 50.0);
    auto c = AddImage(m_Storage, "TP C", 100.0);
    m_Case = mitk::LongiTrack::Case::Create(m_Storage, { a, b, c }, "patient");
    m_Points = std::make_unique<mitk::LongiTrack::PointSetInteraction>(m_Case.get());
  }

  void tearDown() override
  {
    m_Points.reset();
    m_Case.reset();
    m_Storage = nullptr;
  }

  void NodesAreHiddenHelperObjects()
  {
    for (const auto column : { Column::Baseline, Column::Followup })
    {
      for (auto* node : m_Points->GetNodes(column))
      {
        CPPUNIT_ASSERT(m_Storage->Exists(node));
        bool helper = false;
        CPPUNIT_ASSERT(node->GetBoolProperty("helper object", helper) && helper);
        bool visible = true;
        CPPUNIT_ASSERT(node->GetBoolProperty("visible", visible) && !visible);
      }
    }

    CPPUNIT_ASSERT(nullptr == Confirmed(Column::Baseline)->GetDataInteractor());
    CPPUNIT_ASSERT(nullptr != Editable(Column::Baseline)->GetDataInteractor());
  }

  void PointsAreRebuiltFromTheLabels()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    CPPUNIT_ASSERT_EQUAL(1, PointsOf(Confirmed(Column::Baseline))->GetSize());
    CPPUNIT_ASSERT(MakePoint(3, 4, 2) == PointsOf(Confirmed(Column::Baseline))->GetPoint(1));
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Followup))->GetSize());

    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 4, 52) } });
    CPPUNIT_ASSERT_EQUAL(1, PointsOf(Editable(Column::Followup))->GetSize());
    CPPUNIT_ASSERT(MakePoint(3, 4, 52) == PointsOf(Editable(Column::Followup))->GetPoint(1));

    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Followup))->GetSize());
    CPPUNIT_ASSERT_EQUAL(1, PointsOf(Confirmed(Column::Followup))->GetSize());

    m_Case->Unlock(lesion, 0);
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Confirmed(Column::Baseline))->GetSize());
    CPPUNIT_ASSERT_EQUAL(1, PointsOf(Editable(Column::Baseline))->GetSize());

    const auto none = m_Case->Prompt(0, MakePoint(9, 9, 2));
    m_Case->ApplyPropagation(0, { { none, std::nullopt } });
    CPPUNIT_ASSERT_MESSAGE("an entry without point shows none", !PointsOf(Editable(Column::Followup))->IndexExists(2));
  }

  void EveryPointReadsItsLesionNumber()
  {
    m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->Prompt(0, MakePoint(5, 4, 2));
    m_Case->DeleteLesion(m_Case->GetLesions().front());
    CPPUNIT_ASSERT_EQUAL(std::string("L2"), LabelOf(Confirmed(Column::Baseline)));

    m_Case->Prompt(0, MakePoint(7, 4, 2));
    CPPUNIT_ASSERT_MESSAGE("with several points the mapper appends each id", "L" == LabelOf(Confirmed(Column::Baseline)));
    CPPUNIT_ASSERT(PointsOf(Confirmed(Column::Baseline))->IndexExists(2));
    CPPUNIT_ASSERT(PointsOf(Confirmed(Column::Baseline))->IndexExists(3));
  }

  void TheFocusedLesionsPointIsMarked()
  {
    const auto first = m_Case->Prompt(0, MakePoint(3, 4, 2));
    const auto second = m_Case->Prompt(0, MakePoint(5, 4, 2));

    m_Points->SetFocusedLesion(second);
    CPPUNIT_ASSERT(IsMarked(*m_Points, Column::Baseline, MakePoint(5, 4, 2)));
    CPPUNIT_ASSERT(!IsMarked(*m_Points, Column::Baseline, MakePoint(3, 4, 2)));

    m_Points->SetFocusedLesion(first);
    CPPUNIT_ASSERT(IsMarked(*m_Points, Column::Baseline, MakePoint(3, 4, 2)));
    CPPUNIT_ASSERT(!IsMarked(*m_Points, Column::Baseline, MakePoint(5, 4, 2)));
  }

  void PromptModeAddsALesion()
  {
    QStringList prompted;
    QObject::connect(m_Points.get(), &mitk::LongiTrack::PointSetInteraction::LesionPrompted,
      [&prompted](const QString& lesion) { prompted << lesion; });

    m_Points->SetMode(Mode::Prompt);
    Interact(Editable(Column::Baseline), mitk::OpINSERT, 0, MakePoint(6, 7, 4));
    Pump();

    const auto lesions = m_Case->GetLesions();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), lesions.size());
    CPPUNIT_ASSERT(MakePoint(6, 7, 4) == m_Case->GetEntry(lesions.front(), 0)->Point.value());
    CPPUNIT_ASSERT(prompted == QStringList({ QString::fromStdString(lesions.front()) }));
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Baseline))->GetSize());
    CPPUNIT_ASSERT(Mode::Prompt == m_Points->GetMode());
  }

  void ClicksOutsideAModeAreReverted()
  {
    Interact(Editable(Column::Baseline), mitk::OpINSERT, 0, MakePoint(6, 7, 4));
    Pump();

    CPPUNIT_ASSERT(m_Case->GetLesions().empty());
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Baseline))->GetSize());
  }

  void ShiftClickSetsTheFocusedLesionsEditablePoint()
  {
    using mitk::LongiTrack::PointState;
    const auto none = m_Case->Prompt(0, MakePoint(3, 4, 2));
    const auto proposed = m_Case->Prompt(0, MakePoint(7, 4, 2));
    m_Case->ApplyPropagation(0, { { none, std::nullopt }, { proposed, MakePoint(7, 4, 52) } });

    // The interactor adds the clicked point; the case moves the focused lesion's point there.
    m_Points->SetFocusedLesion(none);
    Interact(Editable(Column::Followup), mitk::OpINSERT, 0, MakePoint(4, 5, 53));
    Pump();
    auto entry = m_Case->GetEntry(none, 1).value();
    CPPUNIT_ASSERT_MESSAGE("setting the point does not accept it", PointState::NoProposal == entry.State);
    CPPUNIT_ASSERT(MakePoint(4, 5, 53) == entry.Point.value());
    CPPUNIT_ASSERT(MakePoint(4, 5, 53) == PointsOf(Editable(Column::Followup))->GetPoint(1));

    m_Points->SetFocusedLesion(proposed);
    Interact(Editable(Column::Followup), mitk::OpINSERT, 0, MakePoint(8, 6, 55));
    Pump();
    entry = m_Case->GetEntry(proposed, 1).value();
    CPPUNIT_ASSERT(PointState::Proposed == entry.State);
    CPPUNIT_ASSERT(MakePoint(8, 6, 55) == entry.Point.value());
    CPPUNIT_ASSERT(MakePoint(7, 4, 52) == entry.Proposal.value());

    // An unlocked start is the editable point on the baseline.
    m_Case->Unlock(proposed, 0);
    Interact(Editable(Column::Baseline), mitk::OpINSERT, 0, MakePoint(6, 5, 3));
    Pump();
    CPPUNIT_ASSERT(MakePoint(6, 5, 3) == m_Case->GetEntry(proposed, 0)->Point.value());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), m_Case->GetLesions().size());
  }

  void APointUnderReviewIsEditable()
  {
    using mitk::LongiTrack::PointState;
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 4, 52) } });
    m_Case->Accept(lesion, 1);
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Followup))->GetSize());

    m_Case->Unlock(lesion, 0);
    m_Case->Accept(lesion, 0);
    CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 1));
    CPPUNIT_ASSERT_MESSAGE("the accepted point is open for review", PointsOf(Editable(Column::Followup))->IndexExists(1));
    CPPUNIT_ASSERT(!PointsOf(Confirmed(Column::Followup))->IndexExists(1));

    m_Points->SetFocusedLesion(lesion);
    Interact(Editable(Column::Followup), mitk::OpINSERT, 0, MakePoint(4, 5, 53));
    Pump();
    const auto entry = m_Case->GetEntry(lesion, 1).value();
    CPPUNIT_ASSERT(MakePoint(4, 5, 53) == entry.Point.value());
    CPPUNIT_ASSERT_MESSAGE("the moved point waits for Accept", PointState::Proposed == entry.State);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Case->GetLesions().size());
  }

  void ClickWithoutAnEditableFocusIsReverted()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 4, 52) } });
    m_Case->Accept(lesion, 1);
    m_Points->SetFocusedLesion(lesion);

    Interact(Editable(Column::Followup), mitk::OpINSERT, 0, MakePoint(9, 9, 53));
    Pump();

    CPPUNIT_ASSERT(MakePoint(3, 4, 52) == m_Case->GetEntry(lesion, 1)->Point.value());
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Followup))->GetSize());
  }

  void PromptModeKeepsLeftClicksFromTheDisplay()
  {
    auto broadcast = CountingBroadcast::New();
    CPPUNIT_ASSERT(PassesLeftPress(broadcast));

    m_Points->SetMode(Mode::Prompt);
    CPPUNIT_ASSERT_MESSAGE("like a segmentation tool, Prompt mode keeps the crosshair still", !PassesLeftPress(broadcast));

    m_Points->SetMode(Mode::None);
    CPPUNIT_ASSERT(PassesLeftPress(broadcast));

    m_Points->SetMode(Mode::Prompt);
    auto other = mitk::ExclusiveInteraction::Acquire([]() { return true; });
    Pump();
    CPPUNIT_ASSERT_MESSAGE("a mode ended by another tool releases the block", PassesLeftPress(broadcast));
  }

  void PointsCoveredByACurrentMaskAreHidden()
  {
    const auto tempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackPointSetInteractionTest-XXXXXX");
    {
      auto* image = static_cast<mitk::Image*>(m_Case->GetImageNode(0)->GetData());
      mitk::LongiTrack::ScanFile baselineScan(image, tempPath);
      mitk::LongiTrack::ScanFile followupScan(static_cast<mitk::Image*>(m_Case->GetImageNode(1)->GetData()), tempPath);

      const auto covered = m_Case->Prompt(0, MakePoint(3, 4, 2));
      const auto missed = m_Case->Prompt(0, MakePoint(9, 4, 2));
      m_Case->ApplyPropagation(0, { { covered, MakePoint(3, 4, 52) }, { missed, MakePoint(9, 4, 52) } });
      m_Case->Accept(covered, 1);
      m_Case->Accept(missed, 1);

      const mitk::LongiTrack::ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
      for (const auto& request : m_Case->GetSegmentationRequests(0))
      {
        // The covered lesion's masks hold its points; the other's lie two voxels off.
        const unsigned int x = request.Lesion == covered ? 3 : 7;
        m_Case->ApplySegmentation(request, mitk::LongiTrack::TimepointMask{ BuildMask(image, x, 4, 2), bounds, &followupScan },
          mitk::LongiTrack::TimepointMask{ BuildMask(image, x, 4, 2), bounds, &baselineScan },
          mitk::LongiTrack::MaskProvenance{});
      }

      for (const auto column : { Column::Baseline, Column::Followup })
      {
        CPPUNIT_ASSERT_MESSAGE("a current mask shows the lesion instead of its point", !PointsOf(Confirmed(column))->IndexExists(1));
        CPPUNIT_ASSERT_MESSAGE("a mask that misses its point leaves the point shown", PointsOf(Confirmed(column))->IndexExists(2));
      }

      m_Points->SetShowPointsUnderMasks(true);
      m_Points->SetFocusedLesion(covered);
      for (const auto column : { Column::Baseline, Column::Followup })
        CPPUNIT_ASSERT_MESSAGE("shown under its mask when asked for", PointsOf(Confirmed(column))->IndexExists(1));
      CPPUNIT_ASSERT_MESSAGE("the focus marker shows under the mask, too", IsMarked(*m_Points, Column::Baseline, MakePoint(3, 4, 2)));
      CPPUNIT_ASSERT_MESSAGE("the focus marker shows under the mask, too", IsMarked(*m_Points, Column::Followup, MakePoint(3, 4, 52)));

      m_Points->SetPair(1);
      CPPUNIT_ASSERT_MESSAGE("the next pair shows the point it builds on", PointsOf(Confirmed(Column::Baseline))->IndexExists(1));

      m_Points->SetShowPointsUnderMasks(false);
      CPPUNIT_ASSERT_MESSAGE("switched off, it is hidden again", !PointsOf(Confirmed(Column::Baseline))->IndexExists(1));

      m_Points->SetPair(0);
      m_Points->SetFocusedLesion(std::nullopt);

      m_Case->Unlock(covered, 1);
      CPPUNIT_ASSERT_MESSAGE("an editable point is always shown", PointsOf(Editable(Column::Followup))->IndexExists(1));
      CPPUNIT_ASSERT_MESSAGE("a stale mask shows its point again", PointsOf(Confirmed(Column::Baseline))->IndexExists(1));
    }
    itksys::SystemTools::RemoveADirectory(tempPath);
  }

  void DraggingAnEditablePointMovesTheCasePoint()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 4, 52) } });

    Interact(Editable(Column::Followup), mitk::OpMOVE, 1, MakePoint(4, 4, 52));
    Interact(Editable(Column::Followup), mitk::OpMOVE, 1, MakePoint(5, 6, 52));
    Pump();

    const auto entry = m_Case->GetEntry(lesion, 1).value();
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::Proposed == entry.State);
    CPPUNIT_ASSERT(MakePoint(5, 6, 52) == entry.Point.value());
    CPPUNIT_ASSERT(MakePoint(3, 4, 52) == entry.Proposal.value());
    CPPUNIT_ASSERT(MakePoint(5, 6, 52) == PointsOf(Editable(Column::Followup))->GetPoint(1));
  }

  void ArmingAnotherToolEndsTheMode()
  {
    m_Points->SetMode(Mode::Prompt);
    auto other = mitk::ExclusiveInteraction::Acquire([]() { return true; });
    Pump();

    CPPUNIT_ASSERT(Mode::None == m_Points->GetMode());
    CPPUNIT_ASSERT(other.IsActive());

    m_Points->SetMode(Mode::Prompt);
    CPPUNIT_ASSERT_MESSAGE("a mode disarms the other tool", !other.IsActive());
  }

  void ARefusedClaimLeavesTheModeOff()
  {
    // An armed tool whose user keeps its unconfirmed results refuses to give up the slot.
    auto holder = mitk::ExclusiveInteraction::Acquire([]() { return false; });
    auto broadcast = CountingBroadcast::New();

    m_Points->SetMode(Mode::Prompt);

    CPPUNIT_ASSERT(Mode::None == m_Points->GetMode());
    CPPUNIT_ASSERT_MESSAGE("the tool keeps its slot", holder.IsActive());
    CPPUNIT_ASSERT_MESSAGE("left clicks still reach the display", PassesLeftPress(broadcast));

    Interact(Editable(Column::Baseline), mitk::OpINSERT, 0, MakePoint(6, 7, 4));
    Pump();
    CPPUNIT_ASSERT_MESSAGE("a click adds no lesion", m_Case->GetLesions().empty());

    holder.Reset();
  }

  void OnlyTheActivePairIsShown()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 4, 52) } });
    m_Case->Accept(lesion, 1);

    m_Points->SetPair(1);
    CPPUNIT_ASSERT(MakePoint(3, 4, 52) == PointsOf(Confirmed(Column::Baseline))->GetPoint(1));
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Confirmed(Column::Followup))->GetSize());
    CPPUNIT_ASSERT_EQUAL(0, PointsOf(Editable(Column::Followup))->GetSize());
  }

  void NodesLeaveTheStorageWithTheInteraction()
  {
    const auto nodes = m_Points->GetNodes(Column::Baseline);
    std::vector<mitk::DataNode::Pointer> kept(nodes.begin(), nodes.end());
    m_Points.reset();

    for (const auto& node : kept)
      CPPUNIT_ASSERT(!m_Storage->Exists(node));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackPointSetInteraction)
