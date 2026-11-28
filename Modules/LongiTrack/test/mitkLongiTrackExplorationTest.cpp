/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExploration.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkPropertyNameHelper.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTemporoSpatialStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

namespace
{
  using mitk::LongiTrack::Case;
  using mitk::LongiTrack::ChartAxis;
  using mitk::LongiTrack::ExplorationCell;
  using mitk::LongiTrack::ExplorationRow;
  using mitk::LongiTrack::LesionUID;
  using Kind = ExplorationCell::Kind;
  using OpenWork = ExplorationCell::OpenWork;

  constexpr unsigned int SizeX = 12;
  constexpr unsigned int SizeY = 10;
  constexpr unsigned int SizeZ = 8;

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ, const std::string& studyDate = {})
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { SizeX, SizeY, SizeZ };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dimensions);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<short*>(accessor.GetData()), SizeX * SizeY * SizeZ, short(0));
    }

    mitk::Point3D origin;
    origin.Fill(0.0);
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);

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

  mitk::Image::Pointer BuildMask(unsigned int x)
  {
    auto mask = mitk::Image::New();
    unsigned int dimensions[3] = { SizeX, SizeY, SizeZ };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dimensions);

    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(voxels, SizeX * SizeY * SizeZ, mitk::Label::PixelType(0));
    voxels[(3 * SizeY + 2) * SizeX + x] = 1;
    return mask;
  }

  /** Volumes as if computed: 10 ml times the timepoint's number. */
  mitk::LongiTrack::Volumes::Cell ComputedVolume(const LesionUID&, std::size_t timepoint)
  {
    mitk::LongiTrack::Volumes::Cell cell;
    cell.State = mitk::LongiTrack::Volumes::Cell::Kind::Value;
    cell.Milliliters = 10.0 * static_cast<double>(timepoint + 1);
    return cell;
  }

  ExplorationCell Cell(Kind state, double milliliters = 0.0)
  {
    ExplorationCell cell;
    cell.State = state;
    cell.Milliliters = milliliters;
    return cell;
  }
}

/** The exploration table's cells, their open counts and the chart's series, derived from the case. */
class mitkLongiTrackExplorationTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackExplorationTestSuite);
  MITK_TEST(SegmentedLesionsShowVolumesAndChange);
  MITK_TEST(AbsentIsZeroAndBlankAfterwards);
  MITK_TEST(NotAssessableIsFinalWithoutValue);
  MITK_TEST(LaterStartIsBlank);
  MITK_TEST(StartIsSegmentedWhereTheChainEndsRightAfterIt);
  MITK_TEST(OpenWorkIsNamed);
  MITK_TEST(ComputingAndFailedAreTransient);
  MITK_TEST(OpenCellsAreCountedPerTimepoint);
  MITK_TEST(ADecisionUnderReviewIsOpen);
  MITK_TEST(ChartSeriesFollowTheCells);
  MITK_TEST(ChartSeriesInPercentSinceFirst);
  MITK_TEST(DatesOnlyWhenEveryImageHasOne);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_Directory;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;

  mitk::LongiTrack::TimepointMask MaskFor(std::size_t timepoint, unsigned int x)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_Directory));
    }

    return { BuildMask(x), { { { 0, 1 }, { 0, 1 }, { 0, 1 } } }, m_Scans[timepoint].get() };
  }

  void Segment(std::size_t pair, unsigned int x)
  {
    for (const auto& request : m_Case->GetSegmentationRequests(pair))
    {
      std::optional<mitk::LongiTrack::TimepointMask> followup;
      if (request.FollowupPoint.has_value())
        followup = this->MaskFor(request.Pair + 1, x);

      std::optional<mitk::LongiTrack::TimepointMask> baseline;
      if (request.SegmentBaseline)
        baseline = this->MaskFor(request.Pair, x);

      m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MaskProvenance{ "owner/model@1.2", "Model", "/models/model", true });
    }
  }

  /** Prompted on the pair's baseline, accepted on its follow-up. */
  LesionUID Accepted(std::size_t pair, double x)
  {
    const auto lesion = m_Case->Prompt(pair, MakePoint(x, 3, 3 + 10.0 * pair));
    m_Case->ApplyPropagation(pair, { { lesion, MakePoint(x, 3, 13 + 10.0 * pair) } });
    m_Case->Accept(lesion, pair + 1);
    return lesion;
  }

  ExplorationRow RowOf(const LesionUID& lesion, const mitk::LongiTrack::VolumeLookup& volume = ComputedVolume) const
  {
    for (const auto& row : mitk::LongiTrack::GetExplorationRows(*m_Case, volume))
    {
      if (row.Lesion == lesion)
        return row;
    }

    CPPUNIT_FAIL("The lesion has no row.");
    return {};
  }

  static void CheckOpen(const ExplorationCell& cell, OpenWork work, const std::string& message)
  {
    CPPUNIT_ASSERT_MESSAGE(message, Kind::Open == cell.State && work == cell.Work);
  }

public:
  void setUp() override
  {
    m_Directory = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackExplorationTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
    m_Case = Case::Create(m_Storage, { AddImage(m_Storage, "A", 0.0), AddImage(m_Storage, "B", 10.0),
      AddImage(m_Storage, "C", 20.0), AddImage(m_Storage, "D", 30.0) }, "patient");
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;

    std::error_code error;
    fs::remove_all(m_Directory, error);
  }

  void SegmentedLesionsShowVolumesAndChange()
  {
    const auto lesion = this->Accepted(0, 3);
    this->Segment(0, 3);

    const auto row = this->RowOf(lesion);
    CPPUNIT_ASSERT(Kind::Volume == row.Cells[0].State && 10.0 == row.Cells[0].Milliliters);
    CPPUNIT_ASSERT(!row.Cells[0].PercentFromPrevious.has_value());
    CPPUNIT_ASSERT(Kind::Volume == row.Cells[1].State && 20.0 == row.Cells[1].Milliliters);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(100.0, row.Cells[1].PercentFromPrevious.value(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(100.0, row.PercentSinceFirst.value(), 1e-9);

    CheckOpen(row.Cells[2], OpenWork::NotPropagated, "the chain goes on, so the next timepoint is open");
    CheckOpen(row.Cells[3], OpenWork::NotPropagated, "every timepoint after the last entry is open");
    CPPUNIT_ASSERT_MESSAGE("the change since first is not final yet", row.HasOpenWork);
  }

  void AbsentIsZeroAndBlankAfterwards()
  {
    const auto lesion = this->Accepted(0, 3);
    this->Segment(0, 3);
    m_Case->ApplyPropagation(1, { { lesion, MakePoint(3, 3, 23) } });
    m_Case->MarkAbsent(lesion, 2);

    const auto row = this->RowOf(lesion);
    CPPUNIT_ASSERT(Kind::Absent == row.Cells[2].State && 0.0 == row.Cells[2].Milliliters);
    CPPUNIT_ASSERT_MESSAGE("a blank after an Absent, not open work", Kind::Blank == row.Cells[3].State);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(-100.0, row.PercentSinceFirst.value(), 1e-9);
    CPPUNIT_ASSERT(!row.HasOpenWork);
  }

  void NotAssessableIsFinalWithoutValue()
  {
    const auto lesion = this->Accepted(0, 3);
    this->Segment(0, 3);
    m_Case->ApplyPropagation(1, { { lesion, std::nullopt } });
    m_Case->MarkNotAssessable(lesion, 2);

    const auto row = this->RowOf(lesion);
    CPPUNIT_ASSERT(Kind::NotAssessable == row.Cells[2].State && row.Cells[2].IsFinal() && !row.Cells[2].HasValue());
    CPPUNIT_ASSERT(Kind::Blank == row.Cells[3].State);
  }

  void LaterStartIsBlank()
  {
    const auto lesion = m_Case->Prompt(1, MakePoint(5, 3, 13));
    CPPUNIT_ASSERT(Kind::Blank == this->RowOf(lesion).Cells[0].State);
  }

  void StartIsSegmentedWhereTheChainEndsRightAfterIt()
  {
    const auto absent = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    CheckOpen(this->RowOf(absent).Cells[0], OpenWork::NotSegmented, "the start of an absent lesion gets its mask, too");

    const auto notAssessable = m_Case->Prompt(0, MakePoint(6, 3, 3));
    m_Case->ApplyPropagation(0, { { notAssessable, std::nullopt } });
    m_Case->MarkNotAssessable(notAssessable, 1);
    CheckOpen(this->RowOf(notAssessable).Cells[0], OpenWork::NotSegmented, "the start of a not assessable lesion gets its mask, too");

    this->Segment(0, 3);
    CPPUNIT_ASSERT(Kind::Volume == this->RowOf(absent).Cells[0].State);
    CPPUNIT_ASSERT(Kind::Absent == this->RowOf(absent).Cells[1].State);
    CPPUNIT_ASSERT(Kind::Volume == this->RowOf(notAssessable).Cells[0].State);
  }

  void OpenWorkIsNamed()
  {
    const auto proposed = m_Case->Prompt(0, MakePoint(3, 3, 3));
    const auto noProposal = m_Case->Prompt(0, MakePoint(6, 3, 3));
    m_Case->ApplyPropagation(0, { { proposed, MakePoint(3, 3, 13) }, { noProposal, std::nullopt } });
    CheckOpen(this->RowOf(proposed).Cells[1], OpenWork::Proposed, "a proposal waits for Accept");
    CheckOpen(this->RowOf(noProposal).Cells[1], OpenWork::NoProposal, "no proposal waits for a point or an end");

    m_Case->Accept(proposed, 1);
    CheckOpen(this->RowOf(proposed).Cells[0], OpenWork::NotSegmented, "the start without mask");
    CheckOpen(this->RowOf(proposed).Cells[1], OpenWork::NotSegmented, "the follow-up without mask");

    this->Segment(0, 3);
    m_Case->Unlock(proposed, 0);
    CheckOpen(this->RowOf(proposed).Cells[0], OpenWork::Proposed, "an unlocked start waits for Accept");
    CheckOpen(this->RowOf(proposed).Cells[1], OpenWork::Stale, "derived from the unlocked point");
  }

  void ComputingAndFailedAreTransient()
  {
    const auto lesion = this->Accepted(0, 3);
    this->Segment(0, 3);

    const auto pending = this->RowOf(lesion, [](const LesionUID&, std::size_t)
      {
        mitk::LongiTrack::Volumes::Cell cell;
        cell.State = mitk::LongiTrack::Volumes::Cell::Kind::Pending;
        return cell;
      });
    CPPUNIT_ASSERT(Kind::Computing == pending.Cells[0].State && !pending.Cells[0].IsFinal());

    const auto failed = this->RowOf(lesion, [](const LesionUID&, std::size_t)
      {
        mitk::LongiTrack::Volumes::Cell cell;
        cell.State = mitk::LongiTrack::Volumes::Cell::Kind::Failed;
        return cell;
      });
    CPPUNIT_ASSERT(Kind::Failed == failed.Cells[0].State && !failed.Cells[0].IsFinal());
  }

  void OpenCellsAreCountedPerTimepoint()
  {
    this->Accepted(0, 3);
    this->Segment(0, 3);
    const auto proposed = m_Case->Prompt(0, MakePoint(6, 3, 3));
    m_Case->ApplyPropagation(0, { { proposed, MakePoint(6, 3, 13) } });

    // The segmented lesion is final on TP1 and TP2; the proposed one's start
    // still waits for its mask, and both go on after TP2.
    const auto rows = mitk::LongiTrack::GetExplorationRows(*m_Case, ComputedVolume);
    const auto counts = mitk::LongiTrack::GetOpenCounts(rows, m_Case->GetNumberOfTimepoints());
    CPPUNIT_ASSERT(std::vector<unsigned int>({ 1, 1, 2, 2 }) == counts);
  }

  void ADecisionUnderReviewIsOpen()
  {
    const auto absent = m_Case->Prompt(0, MakePoint(3, 3, 3));
    const auto notAssessable = m_Case->Prompt(0, MakePoint(6, 3, 3));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt }, { notAssessable, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    m_Case->MarkNotAssessable(notAssessable, 1);

    for (const auto& lesion : { absent, notAssessable })
    {
      m_Case->Unlock(lesion, 0);
      CheckOpen(this->RowOf(lesion).Cells[1], OpenWork::Stale, "an ending behind an unlocked start is open");

      m_Case->MovePoint(lesion, 0, MakePoint(m_Case->GetEntry(lesion, 0)->Point.value()[0], 4, 3));
      m_Case->Accept(lesion, 0);
      CPPUNIT_ASSERT(m_Case->IsUnderReview(lesion, 1));
      CheckOpen(this->RowOf(lesion).Cells[1], OpenWork::Stale, "an ending under review is open");
    }

    const auto rows = mitk::LongiTrack::GetExplorationRows(*m_Case, ComputedVolume);
    CPPUNIT_ASSERT_EQUAL(2u, mitk::LongiTrack::GetOpenCounts(rows, m_Case->GetNumberOfTimepoints())[1]);
  }

  void ChartSeriesFollowTheCells()
  {
    ExplorationRow row;
    row.Lesion = "lesion";
    row.Cells = { Cell(Kind::Volume, 10.0), Cell(Kind::Volume, 20.0), Cell(Kind::Open), Cell(Kind::NotAssessable),
      Cell(Kind::Blank) };

    ExplorationRow absent;
    absent.Lesion = "absent";
    absent.Cells = { Cell(Kind::Blank), Cell(Kind::Volume, 5.0), Cell(Kind::Absent), Cell(Kind::Blank), Cell(Kind::Blank) };

    ExplorationRow valueless;
    valueless.Lesion = "valueless";
    valueless.Cells = { Cell(Kind::Blank), Cell(Kind::Absent), Cell(Kind::Blank), Cell(Kind::Blank), Cell(Kind::Blank) };

    const auto series = mitk::LongiTrack::GetChartSeries({ row, absent, valueless }, ChartAxis::Milliliters);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), series.size());

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), series[0].Runs.size());
    const auto& points = series[0].Runs[0];
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), points.size());
    CPPUNIT_ASSERT(points[0].Final && 10.0 == points[0].Value);
    CPPUNIT_ASSERT(points[1].Final && 20.0 == points[1].Value);
    CPPUNIT_ASSERT_MESSAGE("an open cell carries the last final value forward", !points[2].Final && 20.0 == points[2].Value && 2 == points[2].Timepoint);

    const auto& absentPoints = series[1].Runs.at(0);
    CPPUNIT_ASSERT(2 == absentPoints.size() && absentPoints[1].Final && 0.0 == absentPoints[1].Value);

    CPPUNIT_ASSERT_MESSAGE("an Absent is a value, too", 1 == series[2].Runs.at(0).size());

    ExplorationRow broken;
    broken.Lesion = "broken";
    broken.Cells = { Cell(Kind::Volume, 10.0), Cell(Kind::NotAssessable), Cell(Kind::Volume, 12.0) };
    const auto runs = mitk::LongiTrack::GetChartSeries({ broken }, ChartAxis::Milliliters).front().Runs;
    CPPUNIT_ASSERT_MESSAGE("Not assessable breaks the curve", 2 == runs.size());
  }

  void ChartSeriesInPercentSinceFirst()
  {
    ExplorationRow row;
    row.Lesion = "lesion";
    row.Cells = { Cell(Kind::Volume, 10.0), Cell(Kind::Volume, 15.0), Cell(Kind::Absent) };

    ExplorationRow empty;
    empty.Lesion = "empty";
    empty.Cells = { Cell(Kind::Volume, 0.0), Cell(Kind::Volume, 3.0), Cell(Kind::Blank) };

    const auto series = mitk::LongiTrack::GetChartSeries({ row, empty }, ChartAxis::PercentSinceFirst);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("no percent curve from a first value of 0", std::size_t(1), series.size());

    const auto& points = series[0].Runs.at(0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, points[0].Value, 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(50.0, points[1].Value, 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(-100.0, points[2].Value, 1e-9);
  }

  void DatesOnlyWhenEveryImageHasOne()
  {
    CPPUNIT_ASSERT(mitk::LongiTrack::GetDates(*m_Case).empty());

    auto storage = mitk::StandaloneDataStorage::New();
    const auto dated = Case::Create(storage, { AddImage(storage, "A", 0.0, "20240312"), AddImage(storage, "B", 10.0, "20240915") }, "patient");
    const auto dates = mitk::LongiTrack::GetDates(*dated);
    CPPUNIT_ASSERT(std::vector<QDate>({ QDate(2024, 3, 12), QDate(2024, 9, 15) }) == dates);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackExploration)
