/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackDisplay.h>

#include <mitkBaseRenderer.h>
#include <mitkImageGenerator.h>
#include <mitkImageWriteAccessor.h>
#include <mitkPlaneGeometry.h>
#include <mitkRenderingTestHelper.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkCamera.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <memory>

namespace
{
  using mitk::LongiTrack::LesionUID;

  // 400 x 400 mm in plane, so that a cell's whole-image fit lies above what the masks need.
  constexpr unsigned int ImageSize = 200;
  constexpr unsigned int ImageSlices = 10;
  constexpr float InPlaneSpacing = 2.0f;

  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  mitk::Image::Pointer MakeImage()
  {
    return mitk::ImageGenerator::GenerateGradientImage<short>(ImageSize, ImageSize, ImageSlices, InPlaneSpacing, InPlaneSpacing, 4.0f);
  }

  std::vector<mitk::Point3D> BoxCorners(const mitk::Point3D& min, const mitk::Point3D& max)
  {
    std::vector<mitk::Point3D> corners;
    for (unsigned int corner = 0; corner < 8; ++corner)
    {
      mitk::Point3D point;
      for (unsigned int d = 0; d < 3; ++d)
        point[d] = 0 != (corner & (1u << d)) ? max[d] : min[d];
      corners.push_back(point);
    }
    return corners;
  }

  /** A plane through a 200 mm cube. */
  mitk::PlaneGeometry::Pointer MakePlane(mitk::AnatomicalPlane orientation)
  {
    const auto image = mitk::ImageGenerator::GenerateGradientImage<short>(20, 20, 20, 10.0f, 10.0f, 10.0f);
    auto plane = mitk::PlaneGeometry::New();
    plane->InitializeStandardPlane(image->GetGeometry(), orientation, 10.0);
    return plane;
  }

  mitk::BaseRenderer* RendererOf(mitk::RenderingTestHelper& helper)
  {
    return mitk::BaseRenderer::GetInstance(helper.GetVtkRenderWindow());
  }

  double ParallelScaleOf(mitk::RenderingTestHelper& helper)
  {
    return RendererOf(helper)->GetVtkRenderer()->GetActiveCamera()->GetParallelScale();
  }

  mitk::LongiTrack::DisplayColumn ColumnOf(mitk::RenderingTestHelper& helper, std::size_t timepoint)
  {
    const auto id = QString::fromStdString(RendererOf(helper)->GetName());

    mitk::LongiTrack::DisplayColumn column;
    column.Timepoint = timepoint;
    column.WindowIds = { id };
    column.CentredWindowIds = { id };
    column.CrosshairWindowId = id;
    return column;
  }
}

/** The fit of the tracking display's 2D cells to a lesion's masks. The MxN
 *  cells have size 0x0 under the minimal platform, so the cells here are
 *  sized offscreen renderers. */
class mitkLongiTrackFitTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackFitTestSuite);
  MITK_TEST(WithoutAMaskTheFloorCounts);
  MITK_TEST(ALargeMaskGetsTheMarginAroundIt);
  MITK_TEST(TheWidthDecidesInATallCell);
  MITK_TEST(ATargetOffTheMasksCentreMeasuresToTheFartherEdge);
  MITK_TEST(ASagittalCellShowsTheMasksHeightVertically);
  MITK_TEST(AVoxelSpansOneSpacing);
  MITK_TEST(EveryCellGetsTheHeightTheLargestMaskNeeds);
  MITK_TEST(AColumnWithoutTargetGetsTheHeightAndKeepsItsCentre);
  MITK_TEST(AMaskAsLargeAsTheImageStopsAtTheWholeImageFit);
  MITK_TEST(NothingZoomsWithoutATarget);
  CPPUNIT_TEST_SUITE_END();

  std::unique_ptr<mitk::RenderingTestHelper> m_Wide;
  std::unique_ptr<mitk::RenderingTestHelper> m_Tall;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<mitk::LongiTrack::Case> m_Case;

  static std::unique_ptr<mitk::RenderingTestHelper> MakeCell(int width, int height)
  {
    auto helper = std::make_unique<mitk::RenderingTestHelper>(width, height);
    auto node = mitk::DataNode::New();
    node->SetData(MakeImage());
    helper->AddNodeToStorage(node);
    helper->SetViewDirection(mitk::AnatomicalPlane::Axial);
    helper->Render();

    // The expected scales follow from the cell's aspect ratio, which a window manager that widens a small window
    // would change.
    const auto* renderer = RendererOf(*helper);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the cell keeps its width", width, renderer->GetSizeX());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the cell keeps its height", height, renderer->GetSizeY());
    return helper;
  }

  mitk::DataNode::Pointer AddImage(const std::string& name)
  {
    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(MakeImage());
    m_Storage->Add(node);
    return node;
  }

  mitk::Point3D ImageCentre() const
  {
    mitk::Point3D centre;
    m_Case->GetSegmentation(0)->GetGeometry()->IndexToWorld(MakePoint(ImageSize / 2, ImageSize / 2, ImageSlices / 2), centre);
    return centre;
  }

  /** Writes the lesion's value into the voxels of the index box, both ends included. */
  void PaintBox(std::size_t timepoint, const LesionUID& lesion, std::array<unsigned int, 3> from, std::array<unsigned int, 3> to)
  {
    auto* groupImage = m_Case->GetSegmentation(timepoint)->GetGroupImage(0);
    {
      mitk::ImageWriteAccessor accessor(groupImage);
      auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
      for (auto z = from[2]; z <= to[2]; ++z)
        for (auto y = from[1]; y <= to[1]; ++y)
          for (auto x = from[0]; x <= to[0]; ++x)
            voxels[(z * ImageSize + y) * ImageSize + x] = static_cast<mitk::Label::PixelType>(m_Case->GetLesionNumber(lesion));
    }
    groupImage->Modified();
  }

  /** A cube of the given half size in voxels around the image's centre. */
  void PaintCube(std::size_t timepoint, const LesionUID& lesion, unsigned int halfSize)
  {
    constexpr unsigned int centre = ImageSize / 2;
    this->PaintBox(timepoint, lesion, { centre - halfSize, centre - halfSize, ImageSlices / 2 },
      { centre + halfSize, centre + halfSize, ImageSlices / 2 });
  }

  /** A lesion at the image's centre on both timepoints. */
  LesionUID LesionOnBoth()
  {
    const auto lesion = m_Case->Prompt(0, this->ImageCentre());
    m_Case->ApplyPropagation(0, { { lesion, this->ImageCentre() } });
    return lesion;
  }

public:
  void setUp() override
  {
    // Wide enough that no window manager widens them: Windows did so to a 200 px wide window at high display
    // scaling.
    m_Wide = MakeCell(1000, 750);
    m_Tall = MakeCell(500, 750);

    m_Storage = mitk::StandaloneDataStorage::New();
    const auto baseline = this->AddImage("TP A");
    const auto followup = this->AddImage("TP B");
    m_Case = mitk::LongiTrack::Case::Create(m_Storage, { baseline, followup }, "patient");
  }

  void tearDown() override
  {
    m_Case.reset();
    m_Storage = nullptr;
    m_Tall.reset();
    m_Wide.reset();
  }

  void WithoutAMaskTheFloorCounts()
  {
    const auto plane = MakePlane(mitk::AnatomicalPlane::Axial);
    const auto target = MakePoint(100.0, 100.0, 100.0);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(40.0, mitk::LongiTrack::GetFitHalfHeight(*plane, target, {}, 400.0, 300.0), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("a tall cell shows the 80 mm across", 40.0 * 400.0 / 300.0,
      mitk::LongiTrack::GetFitHalfHeight(*plane, target, {}, 300.0, 400.0), 1e-9);
  }

  void ALargeMaskGetsTheMarginAroundIt()
  {
    const auto plane = MakePlane(mitk::AnatomicalPlane::Axial);
    const auto corners = BoxCorners(MakePoint(70.0, 80.0, 95.0), MakePoint(130.0, 120.0, 105.0));

    CPPUNIT_ASSERT_DOUBLES_EQUAL(30.0 + 30.0, mitk::LongiTrack::GetFitHalfHeight(*plane, MakePoint(100.0, 100.0, 100.0), corners, 300.0, 300.0), 1e-9);
  }

  void TheWidthDecidesInATallCell()
  {
    const auto plane = MakePlane(mitk::AnatomicalPlane::Axial);
    const auto corners = BoxCorners(MakePoint(50.0, 95.0, 95.0), MakePoint(150.0, 105.0, 105.0));

    // 80 mm half-width in a cell twice as tall as wide.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(160.0, mitk::LongiTrack::GetFitHalfHeight(*plane, MakePoint(100.0, 100.0, 100.0), corners, 200.0, 400.0), 1e-9);
  }

  void ATargetOffTheMasksCentreMeasuresToTheFartherEdge()
  {
    const auto plane = MakePlane(mitk::AnatomicalPlane::Axial);
    const auto corners = BoxCorners(MakePoint(90.0, 95.0, 95.0), MakePoint(150.0, 105.0, 105.0));

    CPPUNIT_ASSERT_DOUBLES_EQUAL(50.0 + 30.0, mitk::LongiTrack::GetFitHalfHeight(*plane, MakePoint(100.0, 100.0, 100.0), corners, 300.0, 300.0), 1e-9);
  }

  void ASagittalCellShowsTheMasksHeightVertically()
  {
    const auto plane = MakePlane(mitk::AnatomicalPlane::Sagittal);
    const auto corners = BoxCorners(MakePoint(95.0, 95.0, 40.0), MakePoint(105.0, 105.0, 160.0));

    CPPUNIT_ASSERT_DOUBLES_EQUAL(60.0 + 30.0, mitk::LongiTrack::GetFitHalfHeight(*plane, MakePoint(100.0, 100.0, 100.0), corners, 300.0, 300.0), 1e-9);
  }

  void AVoxelSpansOneSpacing()
  {
    const auto image = mitk::ImageGenerator::GenerateGradientImage<short>(10, 10, 10, 0.8f, 0.8f, 2.0f);
    itk::ImageRegion<3> region;
    region.SetIndex({ { 2, 3, 1 } });
    region.SetSize({ { 1, 1, 1 } });

    const auto corners = mitk::LongiTrack::GetRegionCorners(*image->GetGeometry(), region);

    mitk::Point3D centre;
    image->GetGeometry()->IndexToWorld(MakePoint(2.0, 3.0, 1.0), centre);
    const double spacing[3] = { 0.8, 0.8, 2.0 };

    for (unsigned int d = 0; d < 3; ++d)
    {
      const auto [low, high] = std::minmax_element(corners.begin(), corners.end(),
        [d](const mitk::Point3D& a, const mitk::Point3D& b) { return a[d] < b[d]; });
      CPPUNIT_ASSERT_DOUBLES_EQUAL(spacing[d], (*high)[d] - (*low)[d], 1e-6);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("the voxel's centre lies in the middle", centre[d], ((*high)[d] + (*low)[d]) / 2.0, 1e-6);
    }
  }

  void EveryCellGetsTheHeightTheLargestMaskNeeds()
  {
    const auto lesion = this->LesionOnBoth();
    this->PaintCube(0, lesion, 2);
    this->PaintCube(1, lesion, 20);

    mitk::LongiTrack::ZoomToLesion(*m_Case, { ColumnOf(*m_Wide, 0), ColumnOf(*m_Tall, 1) }, lesion);

    // The follow-up's mask reaches 20.5 voxels of 2 mm from the target: 71 mm with the margin,
    // across a cell 1.5 times as tall as wide.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(71.0 * 1.5, ParallelScaleOf(*m_Tall), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("one height for both timepoints", 71.0 * 1.5, ParallelScaleOf(*m_Wide), 1e-6);
  }

  void AColumnWithoutTargetGetsTheHeightAndKeepsItsCentre()
  {
    const auto lesion = m_Case->Prompt(0, this->ImageCentre());
    this->PaintCube(0, lesion, 20);

    double focalBefore[3];
    RendererOf(*m_Tall)->GetVtkRenderer()->GetActiveCamera()->GetFocalPoint(focalBefore);

    mitk::LongiTrack::ZoomToLesion(*m_Case, { ColumnOf(*m_Wide, 0), ColumnOf(*m_Tall, 1) }, lesion);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(71.0, ParallelScaleOf(*m_Wide), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(71.0, ParallelScaleOf(*m_Tall), 1e-6);

    double focalAfter[3];
    RendererOf(*m_Tall)->GetVtkRenderer()->GetActiveCamera()->GetFocalPoint(focalAfter);
    for (unsigned int d = 0; d < 3; ++d)
      CPPUNIT_ASSERT_DOUBLES_EQUAL(focalBefore[d], focalAfter[d], 1e-9);
  }

  void AMaskAsLargeAsTheImageStopsAtTheWholeImageFit()
  {
    const auto lesion = this->LesionOnBoth();
    this->PaintBox(0, lesion, { 0, 0, 0 }, { 0, 0, 0 });
    this->PaintBox(0, lesion, { ImageSize - 1, ImageSize - 1, ImageSlices - 1 }, { ImageSize - 1, ImageSize - 1, ImageSlices - 1 });

    mitk::LongiTrack::ZoomToLesion(*m_Case, { ColumnOf(*m_Wide, 0), ColumnOf(*m_Tall, 1) }, lesion);

    // The wide cell fits its 400 mm high plane at a half-height of 200 mm; the tall one would need 300 mm.
    CPPUNIT_ASSERT_DOUBLES_EQUAL(200.0, ParallelScaleOf(*m_Wide), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(200.0, ParallelScaleOf(*m_Tall), 1e-6);
  }

  void NothingZoomsWithoutATarget()
  {
    const auto lesion = m_Case->Prompt(0, this->ImageCentre());
    this->PaintCube(0, lesion, 20);
    const auto before = ParallelScaleOf(*m_Tall);

    mitk::LongiTrack::ZoomToLesion(*m_Case, { ColumnOf(*m_Tall, 1) }, lesion);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(before, ParallelScaleOf(*m_Tall), 1e-9);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackFit)
