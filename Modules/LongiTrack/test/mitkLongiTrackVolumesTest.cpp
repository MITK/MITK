/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackVolumes.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkUndoController.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>

#include <itksys/SystemTools.hxx>

namespace
{
  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 10u, 10u, 5u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);
    {
      mitk::ImageWriteAccessor accessor(image);
      auto* pixels = static_cast<short*>(accessor.GetData());
      for (unsigned int i = 0; i < 10 * 10 * 5; ++i)
        pixels[i] = static_cast<short>(i % 40);
    }

    mitk::Vector3D spacing;
    spacing[0] = 2.0;
    spacing[1] = 2.0;
    spacing[2] = 5.0;
    image->GetGeometry()->SetSpacing(spacing);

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

  /** A full-size mask with the first n voxels set. */
  mitk::Image::Pointer Mask(unsigned int voxels)
  {
    auto mask = mitk::Image::New();
    unsigned int dim[3] = { 10u, 10u, 5u };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);
    mitk::ImageWriteAccessor accessor(mask);
    auto* data = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(data, 10 * 10 * 5, mitk::Label::PixelType(0));
    std::fill_n(data, voxels, mitk::Label::PixelType(1));
    return mask;
  }

  constexpr double VoxelMilliliters = 2.0 * 2.0 * 5.0 / 1000.0;
}

/** Volumes are measured from the masks' voxels, per lesion and timepoint, and follow changes of the masks at once. */
class mitkLongiTrackVolumesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackVolumesTestSuite);
  MITK_TEST(SegmentedLesionGetsItsVolume);
  MITK_TEST(AVoxelChangeShowsAtOnce);
  MITK_TEST(AnUndoneDeleteGetsItsVolumesBack);
  MITK_TEST(AStaleMaskHasNoVolume);
  MITK_TEST(StatesWithoutMeasuring);
  MITK_TEST(LabelOnlyChangesKeepTheVolume);
  MITK_TEST(SegmentedButEmptyIsZero);
  MITK_TEST(ALockedGroupImageGivesNoValue);
  CPPUNIT_TEST_SUITE_END();

  QCoreApplication* m_App = nullptr;
  std::string m_TempPath;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;

  mitk::LongiTrack::LesionUID SegmentedLesion(unsigned int voxels)
  {
    const auto lesion = m_Case->Prompt(0, MakePoint(1, 1, 0));
    m_Case->ApplyPropagation(0, { { lesion, MakePoint(1, 1, 50) } });
    m_Case->Accept(lesion, 1);
    this->Segment(m_Case->GetSegmentationRequests(0).front(), voxels);
    return lesion;
  }

  void Segment(const mitk::LongiTrack::SegmentationRequest& request, unsigned int voxels)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_TempPath));
    }

    const mitk::LongiTrack::ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    std::optional<mitk::LongiTrack::TimepointMask> followup;
    if (request.FollowupPoint.has_value())
      followup = mitk::LongiTrack::TimepointMask{ Mask(voxels), bounds, m_Scans[request.Pair + 1].get() };

    std::optional<mitk::LongiTrack::TimepointMask> baseline;
    if (request.SegmentBaseline)
      baseline = mitk::LongiTrack::TimepointMask{ Mask(voxels), bounds, m_Scans[request.Pair].get() };

    m_Case->ApplySegmentation(request, followup, baseline, mitk::LongiTrack::MaskProvenance{ "", "", "", true });
  }

public:
  void setUp() override
  {
    static int argc = 0;
    m_App = new QCoreApplication(argc, nullptr);
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackVolumesTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
    m_Case = mitk::LongiTrack::Case::Create(m_Storage, { AddImage(m_Storage, "A", 0.0), AddImage(m_Storage, "B", 50.0) }, "patient");
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
    delete m_App;
    m_App = nullptr;
  }

  void SegmentedLesionGetsItsVolume()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 0).value(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);
  }

  void AVoxelChangeShowsAtOnce()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    const auto other = m_Case->Prompt(0, MakePoint(7, 7, 0));
    m_Case->ApplyPropagation(0, { { other, MakePoint(7, 7, 50) } });
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);

    // Focusing a lesion makes its label the active one, which changes no voxel.
    mitk::LongiTrack::ActivateLesionLabels(*m_Case, other);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);

    // As an undo or a Segmentation tool paints: the group image changes.
    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[20] = static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
    CPPUNIT_ASSERT_DOUBLES_EQUAL(13 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);

    this->Segment(m_Case->GetResegmentationRequest(lesion, 0), 30);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(30 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);
  }

  void AnUndoneDeleteGetsItsVolumesBack()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);

    m_Case->DeleteLesion(lesion);
    m_App->processEvents();
    CPPUNIT_ASSERT(m_Case->GetLesions().empty());

    // The undo restores the voxels without modifying the segmentation's node.
    mitk::UndoController::GetCurrentUndoModel()->Undo();
    m_App->processEvents();
    CPPUNIT_ASSERT(std::vector<mitk::LongiTrack::LesionUID>{ lesion } == m_Case->GetLesions());

    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 0).value(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);
  }

  void AStaleMaskHasNoVolume()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);

    m_Case->Unlock(lesion, 1);
    const auto entry = m_Case->GetEntry(lesion, 1);
    CPPUNIT_ASSERT_MESSAGE("the mask is stale", entry->MaskStale);
    CPPUNIT_ASSERT_MESSAGE("the mask keeps its basis", entry->Basis.has_value());

    CPPUNIT_ASSERT_MESSAGE("a stale mask shows no volume", !volumes.GetMilliliters(lesion, 1).has_value());
  }

  void StatesWithoutMeasuring()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());

    const auto absent = m_Case->Prompt(0, MakePoint(1, 1, 0));
    const auto notAssessable = m_Case->Prompt(0, MakePoint(3, 3, 0));
    m_Case->ApplyPropagation(0, { { absent, std::nullopt }, { notAssessable, std::nullopt } });
    m_Case->MarkAbsent(absent, 1);
    m_Case->MarkNotAssessable(notAssessable, 1);

    CPPUNIT_ASSERT(std::optional<double>(0.0) == volumes.GetMilliliters(absent, 1));
    CPPUNIT_ASSERT(!volumes.GetMilliliters(notAssessable, 1).has_value());
    CPPUNIT_ASSERT_MESSAGE("not segmented", !volumes.GetMilliliters(absent, 0).has_value());

    const auto later = m_Case->Prompt(0, MakePoint(5, 5, 0));
    CPPUNIT_ASSERT_MESSAGE("no entry", !volumes.GetMilliliters(later, 1).has_value());
  }

  void LabelOnlyChangesKeepTheVolume()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);

    // Verifying another lesion writes label properties only, as every point drag does.
    const auto other = m_Case->Prompt(0, MakePoint(7, 7, 0));
    m_Case->ApplyPropagation(0, { { other, MakePoint(7, 7, 50) } });
    m_Case->MovePoint(other, 1, MakePoint(8, 7, 50));
    m_Case->Accept(other, 1);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);
  }

  void SegmentedButEmptyIsZero()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(0);

    CPPUNIT_ASSERT(std::optional<double>(0.0) == volumes.GetMilliliters(lesion, 1));
  }

  void ALockedGroupImageGivesNoValue()
  {
    mitk::LongiTrack::Volumes volumes(m_Case.get());
    const auto lesion = this->SegmentedLesion(12);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(12 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);

    // No events are processed while the writer holds the group: the case's reconcile would read it, too.
    auto* groupImage = m_Case->GetSegmentation(1)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      static_cast<mitk::Label::PixelType*>(accessor.GetData())[20] = static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
      groupImage->Modified();

      CPPUNIT_ASSERT_MESSAGE("no value while another writer holds the voxels", !volumes.GetMilliliters(lesion, 1).has_value());
    }

    CPPUNIT_ASSERT_DOUBLES_EQUAL(13 * VoxelMilliliters, volumes.GetMilliliters(lesion, 1).value(), 1e-9);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackVolumes)
