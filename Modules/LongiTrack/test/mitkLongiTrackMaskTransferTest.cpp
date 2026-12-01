/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackMaskTransfer.h>

#include <mitkIOUtil.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkImageWriteAccessor.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

namespace
{
  using mitk::LongiTrack::ScanBounds;

  constexpr unsigned int SizeX = 12;
  constexpr unsigned int SizeY = 10;
  constexpr unsigned int SizeZ = 8;

  mitk::Image::Pointer BuildImage()
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { SizeX, SizeY, SizeZ };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    mitk::ImageWriteAccessor accessor(image);
    std::fill_n(static_cast<short*>(accessor.GetData()), SizeX * SizeY * SizeZ, short(0));

    mitk::Vector3D spacing;
    spacing[0] = 0.8;
    spacing[1] = 0.8;
    spacing[2] = 2.0;
    image->GetGeometry()->SetSpacing(spacing);

    mitk::Point3D origin;
    origin[0] = 10.0;
    origin[1] = -5.0;
    origin[2] = 30.0;
    image->GetGeometry()->SetOrigin(origin);
    return image;
  }

  /** A mask of the given (x,y,z) size, 1 inside the box [begin, end) in its own indices. */
  mitk::Image::Pointer BuildMask(std::array<unsigned int, 3> size, std::array<unsigned int, 3> begin, std::array<unsigned int, 3> end)
  {
    auto mask = mitk::Image::New();
    unsigned int dim[3] = { size[0], size[1], size[2] };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);

    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(voxels, size[0] * size[1] * size[2], mitk::Label::PixelType(0));

    for (auto z = begin[2]; z < end[2]; ++z)
      for (auto y = begin[1]; y < end[1]; ++y)
        for (auto x = begin[0]; x < end[0]; ++x)
          voxels[(z * size[1] + y) * size[0] + x] = 1;

    return mask;
  }

  mitk::Label::PixelType VoxelAt(const mitk::MultiLabelSegmentation* segmentation, unsigned int x, unsigned int y, unsigned int z)
  {
    mitk::ImagePixelReadAccessor<mitk::Label::PixelType, 3> accessor(segmentation->GetGroupImage(0));
    itk::Index<3> index = { { static_cast<itk::IndexValueType>(x), static_cast<itk::IndexValueType>(y), static_cast<itk::IndexValueType>(z) } };
    return accessor.GetPixelByIndex(index);
  }

  void SetVoxel(mitk::MultiLabelSegmentation* segmentation, unsigned int x, unsigned int y, unsigned int z, mitk::Label::PixelType value)
  {
    mitk::ImageWriteAccessor accessor(segmentation->GetGroupImage(0));
    static_cast<mitk::Label::PixelType*>(accessor.GetData())[(z * SizeY + y) * SizeX + x] = value;
  }

  void CheckBox(const itk::ImageRegion<3>& box, std::array<itk::IndexValueType, 3> index, std::array<itk::SizeValueType, 3> size)
  {
    for (unsigned int d = 0; d < 3; ++d)
    {
      CPPUNIT_ASSERT_EQUAL(index[d], box.GetIndex(d));
      CPPUNIT_ASSERT_EQUAL(size[d], box.GetSize(d));
    }
  }
}

/** A backend mask lands in exactly the voxels it covers and never in another lesion's. */
class mitkLongiTrackMaskTransferTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackMaskTransferTestSuite);
  MITK_TEST(PatchLandsAtItsBounds);
  MITK_TEST(FullSizeMaskLandsInPlace);
  MITK_TEST(AMaskWithoutImageGeometryLandsInPlace);
  MITK_TEST(OtherLesionsStayUnchangedWhileUnlocked);
  MITK_TEST(ReplaceClearsThePreviousMask);
  MITK_TEST(AnEmptyMaskClearsTheLesion);
  MITK_TEST(GridMismatchThrows);
  MITK_TEST(MaskOfWrongSizeThrows);
  MITK_TEST(SnapshotsCountAndHashPositions);
  MITK_TEST(SnapshotHashesArePinned);
  MITK_TEST(ScanBoxesHoldEveryVoxel);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;
  mitk::Image::Pointer m_Image;
  mitk::MultiLabelSegmentation::Pointer m_Segmentation;
  std::unique_ptr<mitk::LongiTrack::ScanFile> m_Scan;

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackMaskTransferTest-XXXXXX");
    m_Image = BuildImage();
    m_Scan = std::make_unique<mitk::LongiTrack::ScanFile>(m_Image, m_TempPath);

    m_Segmentation = mitk::MultiLabelSegmentation::New();
    m_Segmentation->Initialize(m_Image);
    for (mitk::Label::PixelType value = 1; value <= 3; ++value)
    {
      auto label = mitk::Label::New(value, "Lesion " + std::to_string(value));
      label->SetLocked(false);
      m_Segmentation->AddLabel(label, 0, false, false);
    }
  }

  void tearDown() override
  {
    m_Scan.reset();
    m_Segmentation = nullptr;
    m_Image = nullptr;
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void PatchLandsAtItsBounds()
  {
    // (z,y,x) bounds, half-open: x 4..7, y 2..5, z 1..3.
    const ScanBounds bounds = { { { 1, 3 }, { 2, 5 }, { 4, 7 } } };
    auto mask = BuildMask({ 3, 3, 2 }, { 0, 0, 0 }, { 3, 3, 2 });

    mitk::LongiTrack::TransferMask(mask, bounds, *m_Scan, m_Segmentation, 2);

    std::size_t marked = 0;
    for (unsigned int z = 0; z < SizeZ; ++z)
      for (unsigned int y = 0; y < SizeY; ++y)
        for (unsigned int x = 0; x < SizeX; ++x)
        {
          const bool inside = 4 <= x && x < 7 && 2 <= y && y < 5 && 1 <= z && z < 3;
          const auto value = VoxelAt(m_Segmentation, x, y, z);
          CPPUNIT_ASSERT_EQUAL(inside ? mitk::Label::PixelType(2) : mitk::Label::PixelType(0), value);
          marked += inside ? 1 : 0;
        }

    CPPUNIT_ASSERT_EQUAL(std::size_t(18), marked);
  }

  void FullSizeMaskLandsInPlace()
  {
    const ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    auto mask = BuildMask({ SizeX, SizeY, SizeZ }, { 11, 9, 7 }, { 12, 10, 8 });

    mitk::LongiTrack::TransferMask(mask, bounds, *m_Scan, m_Segmentation, 1);

    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Segmentation, 11, 9, 7));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Segmentation, 0, 0, 0));
  }

  void AMaskWithoutImageGeometryLandsInPlace()
  {
    // As images on a plain grid from SharedBuffer::AsImage(), e.g. the worker backend's masks.
    const ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    auto mask = BuildMask({ SizeX, SizeY, SizeZ }, { 11, 9, 7 }, { 12, 10, 8 });
    mask->GetGeometry()->SetImageGeometry(false);

    mitk::LongiTrack::TransferMask(mask, bounds, *m_Scan, m_Segmentation, 1);

    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Segmentation, 11, 9, 7));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Segmentation, 0, 0, 0));
  }

  void AnEmptyMaskClearsTheLesion()
  {
    SetVoxel(m_Segmentation, 5, 3, 2, 1);
    SetVoxel(m_Segmentation, 11, 9, 7, 1);
    SetVoxel(m_Segmentation, 6, 4, 1, 3);

    // What the worker backend returns when the backend found no voxel: one empty voxel at the scan's start.
    const ScanBounds bounds = { { { 0, 1 }, { 0, 1 }, { 0, 1 } } };
    mitk::LongiTrack::TransferMask(BuildMask({ 1, 1, 1 }, { 0, 0, 0 }, { 0, 0, 0 }), bounds, *m_Scan, m_Segmentation, 1);

    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Segmentation, 5, 3, 2));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Segmentation, 11, 9, 7));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(3), VoxelAt(m_Segmentation, 6, 4, 1));
  }

  void OtherLesionsStayUnchangedWhileUnlocked()
  {
    SetVoxel(m_Segmentation, 5, 3, 2, 1);
    SetVoxel(m_Segmentation, 6, 4, 1, 3);
    CPPUNIT_ASSERT(!m_Segmentation->GetLabel(1)->GetLocked());

    const ScanBounds bounds = { { { 1, 3 }, { 2, 5 }, { 4, 7 } } };
    mitk::LongiTrack::TransferMask(BuildMask({ 3, 3, 2 }, { 0, 0, 0 }, { 3, 3, 2 }), bounds, *m_Scan, m_Segmentation, 2);

    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(1), VoxelAt(m_Segmentation, 5, 3, 2));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(3), VoxelAt(m_Segmentation, 6, 4, 1));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(2), VoxelAt(m_Segmentation, 4, 2, 1));
  }

  void ReplaceClearsThePreviousMask()
  {
    SetVoxel(m_Segmentation, 0, 0, 0, 2);

    const ScanBounds bounds = { { { 1, 3 }, { 2, 5 }, { 4, 7 } } };
    mitk::LongiTrack::TransferMask(BuildMask({ 3, 3, 2 }, { 0, 0, 0 }, { 1, 1, 1 }), bounds, *m_Scan, m_Segmentation, 2);

    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), VoxelAt(m_Segmentation, 0, 0, 0));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(2), VoxelAt(m_Segmentation, 4, 2, 1));
  }

  void GridMismatchThrows()
  {
    auto other = BuildImage();
    auto origin = other->GetGeometry()->GetOrigin();
    origin[2] += 1.0;
    other->GetGeometry()->SetOrigin(origin);
    const mitk::LongiTrack::ScanFile otherScan(other, m_TempPath);

    const ScanBounds bounds = { { { 1, 3 }, { 2, 5 }, { 4, 7 } } };
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::TransferMask(BuildMask({ 3, 3, 2 }, { 0, 0, 0 }, { 3, 3, 2 }), bounds, otherScan, m_Segmentation, 2),
      mitk::LongiTrack::GridMismatchException);
  }

  void MaskOfWrongSizeThrows()
  {
    const ScanBounds bounds = { { { 1, 3 }, { 2, 5 }, { 4, 7 } } };
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::TransferMask(BuildMask({ 2, 3, 2 }, { 0, 0, 0 }, { 2, 3, 2 }), bounds, *m_Scan, m_Segmentation, 2),
      mitk::LongiTrack::Exception);

    const ScanBounds outside = { { { 7, 9 }, { 2, 5 }, { 4, 7 } } };
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::TransferMask(BuildMask({ 3, 3, 2 }, { 0, 0, 0 }, { 3, 3, 2 }), outside, *m_Scan, m_Segmentation, 2),
      mitk::LongiTrack::Exception);
  }

  void SnapshotsCountAndHashPositions()
  {
    SetVoxel(m_Segmentation, 1, 1, 1, 2);
    SetVoxel(m_Segmentation, 2, 1, 1, 2);
    const auto before = mitk::LongiTrack::ScanMasks(m_Segmentation, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), before.size());
    CPPUNIT_ASSERT_EQUAL(2ull, before.at(2).Snapshot.Voxels);

    // Erase one voxel and paint another: the count stays, the hash does not.
    SetVoxel(m_Segmentation, 2, 1, 1, 0);
    SetVoxel(m_Segmentation, 3, 1, 1, 2);
    const auto after = mitk::LongiTrack::ScanMasks(m_Segmentation, 0);
    CPPUNIT_ASSERT_EQUAL(2ull, after.at(2).Snapshot.Voxels);
    CPPUNIT_ASSERT(before.at(2).Snapshot.Hash != after.at(2).Snapshot.Hash);

    SetVoxel(m_Segmentation, 3, 1, 1, 0);
    SetVoxel(m_Segmentation, 2, 1, 1, 2);
    CPPUNIT_ASSERT(before.at(2).Snapshot == mitk::LongiTrack::ScanMasks(m_Segmentation, 0).at(2).Snapshot);
  }

  void SnapshotHashesArePinned()
  {
    // Saved cases hold these strings: any other value reads as an edit from outside, so changing them raises the
    // lesion record's format version.
    SetVoxel(m_Segmentation, 0, 0, 0, 1);
    SetVoxel(m_Segmentation, SizeX - 1, 0, 0, 1);
    SetVoxel(m_Segmentation, 3, 2, 0, 2);
    SetVoxel(m_Segmentation, 4, 2, 0, 1);
    SetVoxel(m_Segmentation, 5, 7, 3, 2);
    SetVoxel(m_Segmentation, SizeX - 1, SizeY - 1, SizeZ - 1, 3);

    const auto scans = mitk::LongiTrack::ScanMasks(m_Segmentation, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), scans.size());
    CPPUNIT_ASSERT_EQUAL(3ull, scans.at(1).Snapshot.Voxels);
    CPPUNIT_ASSERT_EQUAL(std::string("c4ac2003d7b725d2"), scans.at(1).Snapshot.Hash);
    CPPUNIT_ASSERT_EQUAL(2ull, scans.at(2).Snapshot.Voxels);
    CPPUNIT_ASSERT_EQUAL(std::string("5c8344f9c3b2a144"), scans.at(2).Snapshot.Hash);
    CPPUNIT_ASSERT_EQUAL(1ull, scans.at(3).Snapshot.Voxels);
    CPPUNIT_ASSERT_EQUAL(std::string("0c1273c9d5a347ff"), scans.at(3).Snapshot.Hash);
  }

  void ScanBoxesHoldEveryVoxel()
  {
    SetVoxel(m_Segmentation, 2, 3, 1, 1);
    SetVoxel(m_Segmentation, SizeX - 1, SizeY - 1, SizeZ - 1, 1);
    SetVoxel(m_Segmentation, 5, 0, 4, 2);
    SetVoxel(m_Segmentation, 7, 0, 4, 3);
    SetVoxel(m_Segmentation, 9, 0, 4, 3);

    const auto scans = mitk::LongiTrack::ScanMasks(m_Segmentation, 0);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), scans.size());
    CheckBox(scans.at(1).Box, { 2, 3, 1 }, { SizeX - 2, SizeY - 3, SizeZ - 1 });
    CheckBox(scans.at(2).Box, { 5, 0, 4 }, { 1, 1, 1 });
    CheckBox(scans.at(3).Box, { 7, 0, 4 }, { 3, 1, 1 });

    SetVoxel(m_Segmentation, 5, 0, 4, 0);
    CPPUNIT_ASSERT_MESSAGE("a label without voxels has no box", 0 == mitk::LongiTrack::ScanMasks(m_Segmentation, 0).count(2));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackMaskTransfer)
