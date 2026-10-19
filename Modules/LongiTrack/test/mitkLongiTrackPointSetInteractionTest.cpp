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

#include <mitkImageGenerator.h>
#include <mitkInteractionConst.h>
#include <mitkPointOperation.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QElapsedTimer>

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

  std::string LabelOf(mitk::DataNode* node)
  {
    return node->GetProperty("label")->GetValueAsString();
  }
}

/** The active pair's points follow the case, and edits of them become case actions. */
class mitkLongiTrackPointSetInteractionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackPointSetInteractionTestSuite);
  MITK_TEST(NodesAreHiddenHelperObjects);
  MITK_TEST(PointsAreRebuiltFromTheLabels);
  MITK_TEST(EveryPointReadsItsLesionNumber);
  MITK_TEST(TheFocusedLesionsPointIsSelected);
  MITK_TEST(PromptModeAddsALesion);
  MITK_TEST(ClicksOutsideAModeAreReverted);
  MITK_TEST(PlaceModeAcceptsThePointOfTheFocusedLesion);
  MITK_TEST(PlaceNeedsAFocusedLesionWithoutProposal);
  MITK_TEST(DraggingAnEditablePointMovesTheCasePoint);
  MITK_TEST(ArmingAnotherToolEndsTheMode);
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

  void TheFocusedLesionsPointIsSelected()
  {
    const auto first = m_Case->Prompt(0, MakePoint(3, 4, 2));
    const auto second = m_Case->Prompt(0, MakePoint(5, 4, 2));

    m_Points->SetFocusedLesion(second);
    CPPUNIT_ASSERT(PointsOf(Confirmed(Column::Baseline))->GetSelectInfo(2));
    CPPUNIT_ASSERT(!PointsOf(Confirmed(Column::Baseline))->GetSelectInfo(1));

    m_Points->SetFocusedLesion(first);
    CPPUNIT_ASSERT(PointsOf(Confirmed(Column::Baseline))->GetSelectInfo(1));
    CPPUNIT_ASSERT(!PointsOf(Confirmed(Column::Baseline))->GetSelectInfo(2));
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

  void PlaceModeAcceptsThePointOfTheFocusedLesion()
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->ApplyPropagation(0, { { lesion, std::nullopt } });
    m_Points->SetFocusedLesion(lesion);
    m_Points->SetMode(Mode::Place);

    Interact(Editable(Column::Followup), mitk::OpINSERT, 0, MakePoint(4, 5, 53));
    Pump();

    const auto entry = m_Case->GetEntry(lesion, 1).value();
    CPPUNIT_ASSERT(mitk::LongiTrack::PointState::Accepted == entry.State);
    CPPUNIT_ASSERT(MakePoint(4, 5, 53) == entry.Point.value());
    CPPUNIT_ASSERT_MESSAGE("Place ends after one point", Mode::None == m_Points->GetMode());
  }

  void PlaceNeedsAFocusedLesionWithoutProposal()
  {
    CPPUNIT_ASSERT_THROW(m_Points->SetMode(Mode::Place), mitk::LongiTrack::InvalidActionException);

    const auto lesion = m_Case->Prompt(0, MakePoint(3, 4, 2));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(3, 4, 52) } });
    m_Points->SetFocusedLesion(lesion);
    CPPUNIT_ASSERT_THROW(m_Points->SetMode(Mode::Place), mitk::LongiTrack::InvalidActionException);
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
