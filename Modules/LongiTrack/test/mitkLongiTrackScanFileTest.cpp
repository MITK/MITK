/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkImage.h>
#include <itkImageFileReader.h>
#include <itksys/SystemTools.hxx>

#include <vnl/vnl_math.h>

#include <cmath>

namespace
{
  /** A 3D image whose voxels are not cubes and, if rotated, whose axes are not the world's. */
  mitk::Image::Pointer BuildImage(bool rotated)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 20u, 18u, 16u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    mitk::ImageWriteAccessor accessor(image);
    auto* pixels = static_cast<short*>(accessor.GetData());
    for (unsigned int i = 0; i < 20 * 18 * 16; ++i)
      pixels[i] = static_cast<short>(i % 97);

    const double spacing[3] = { 0.7, 0.9, 2.5 };
    const double alpha = rotated ? vnl_math::pi / 6 : 0.0;
    const double beta = rotated ? vnl_math::pi / 18 : 0.0;

    // Rotation about z, then about x.
    vnl_matrix_fixed<double, 3, 3> rz;
    rz.set_identity();
    rz(0, 0) = std::cos(alpha); rz(0, 1) = -std::sin(alpha);
    rz(1, 0) = std::sin(alpha); rz(1, 1) = std::cos(alpha);

    vnl_matrix_fixed<double, 3, 3> rx;
    rx.set_identity();
    rx(1, 1) = std::cos(beta); rx(1, 2) = -std::sin(beta);
    rx(2, 1) = std::sin(beta); rx(2, 2) = std::cos(beta);

    const auto direction = rx * rz;

    mitk::AffineTransform3D::MatrixType matrix;
    for (unsigned int r = 0; r < 3; ++r)
      for (unsigned int c = 0; c < 3; ++c)
        matrix(r, c) = direction(r, c) * spacing[c];

    mitk::AffineTransform3D::OutputVectorType offset;
    offset[0] = -12.3;
    offset[1] = 45.6;
    offset[2] = -78.9;

    auto transform = mitk::AffineTransform3D::New();
    transform->SetMatrix(matrix);
    transform->SetOffset(offset);
    image->GetGeometry()->SetIndexToWorldTransform(transform);

    return image;
  }

  std::vector<mitk::Point3D> SamplePoints(const mitk::Image* image)
  {
    std::vector<mitk::Point3D> points;
    const std::vector<std::array<double, 3>> indices = { { 0, 0, 0 }, { 19, 17, 15 }, { 3.25, 11.5, 7.75 }, { 10, 0.5, 15 } };

    for (const auto& index : indices)
    {
      mitk::Point3D mitkIndex;
      for (unsigned int d = 0; d < 3; ++d)
        mitkIndex[d] = index[d];

      mitk::Point3D world;
      image->GetGeometry()->IndexToWorld(mitkIndex, world);
      points.push_back(world);
    }

    return points;
  }
}

/** World coordinates reach the backend as (z,y,x) indices of the file it reads, and come back unchanged. */
class mitkLongiTrackScanFileTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackScanFileTestSuite);
  MITK_TEST(RoundTrip_IdentityDirection);
  MITK_TEST(RoundTrip_RotatedDirection);
  MITK_TEST(IndicesMatchAPlainITKRead_IdentityDirection);
  MITK_TEST(IndicesMatchAPlainITKRead_RotatedDirection);
  MITK_TEST(ShapeIsZYX);
  MITK_TEST(GridCheckAcceptsTheImageAndRejectsAShiftedGrid);
  MITK_TEST(GridCheckAcceptsTheFileRoundingOfALargeImage);
  MITK_TEST(GridCheckAcceptsTheFileRoundingOfAFarOrigin);
  MITK_TEST(FileIsRemovedWithTheObject);
  MITK_TEST(RejectsImagesThatAreNot3DWithOneTimeStep);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;

  void CheckRoundTrip(bool rotated)
  {
    const auto image = BuildImage(rotated);
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);

    for (const auto& world : SamplePoints(image))
    {
      const auto back = scan.IndexToWorld(scan.WorldToIndex(world));
      CPPUNIT_ASSERT_MESSAGE("world -> (z,y,x) -> world within 1e-3 mm", world.EuclideanDistanceTo(back) < 1e-3);
    }
  }

  void CheckAgainstITK(bool rotated)
  {
    const auto image = BuildImage(rotated);
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);

    using ITKImage = itk::Image<short, 3>;
    auto reader = itk::ImageFileReader<ITKImage>::New();
    reader->SetFileName(scan.GetPath().string());
    reader->Update();
    const auto* itkImage = reader->GetOutput();

    for (const auto& world : SamplePoints(image))
    {
      ITKImage::PointType physical;
      for (unsigned int d = 0; d < 3; ++d)
        physical[d] = world[d];

      const auto expected = itkImage->TransformPhysicalPointToContinuousIndex<double>(physical);
      const auto actual = scan.WorldToIndex(world);

      // The backend's array is the ITK image's buffer seen as (z,y,x).
      for (unsigned int d = 0; d < 3; ++d)
        CPPUNIT_ASSERT_DOUBLES_EQUAL(expected[d], actual[2 - d], 1e-4);
    }
  }

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackScanFileTest-XXXXXX");
  }

  void tearDown() override
  {
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void RoundTrip_IdentityDirection() { this->CheckRoundTrip(false); }
  void RoundTrip_RotatedDirection() { this->CheckRoundTrip(true); }
  void IndicesMatchAPlainITKRead_IdentityDirection() { this->CheckAgainstITK(false); }
  void IndicesMatchAPlainITKRead_RotatedDirection() { this->CheckAgainstITK(true); }

  void ShapeIsZYX()
  {
    const mitk::LongiTrack::ScanFile scan(BuildImage(true), m_TempPath);
    const mitk::LongiTrack::ScanShape expected = { 16u, 18u, 20u };
    CPPUNIT_ASSERT(expected == scan.GetShape());
  }

  void GridCheckAcceptsTheImageAndRejectsAShiftedGrid()
  {
    const auto image = BuildImage(true);
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);

    CPPUNIT_ASSERT_NO_THROW(scan.CheckGrid(*image->GetGeometry()));

    auto shifted = image->GetGeometry()->Clone();
    auto origin = shifted->GetOrigin();
    origin[0] += 0.01;
    shifted->SetOrigin(origin);
    CPPUNIT_ASSERT_THROW(scan.CheckGrid(*shifted), mitk::LongiTrack::GridMismatchException);
  }

  /** A CT slice grid as dcmqi's ct-3slice series has it: NIfTI keeps the
   *  spacing in single precision, which shifts the far end of 512 voxels by
   *  a few nanometres. */
  void GridCheckAcceptsTheFileRoundingOfALargeImage()
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 512u, 512u, 3u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<short*>(accessor.GetData()), 512 * 512 * 3, short(0));
    }

    mitk::Vector3D spacing;
    spacing[0] = 0.810547;
    spacing[1] = 0.810547;
    spacing[2] = 1.0;
    image->GetGeometry()->SetSpacing(spacing);

    mitk::Point3D origin;
    origin[0] = -235.2;
    origin[1] = -226.8;
    origin[2] = -128.69;
    image->GetGeometry()->SetOrigin(origin);

    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);
    CPPUNIT_ASSERT_NO_THROW(scan.CheckGrid(*image->GetGeometry()));
  }

  /** An abdominal CT with thin slices far up the table: NIfTI keeps the
   *  origin's 1513.003 mm as 1513.0030518 mm, 1.3e-4 of a 0.4 mm slice. */
  void GridCheckAcceptsTheFileRoundingOfAFarOrigin()
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 8u, 8u, 8u };
    image->Initialize(mitk::MakeScalarPixelType<int>(), 3, dim);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<int*>(accessor.GetData()), 8 * 8 * 8, 0);
    }

    mitk::Vector3D spacing;
    spacing[0] = 0.90074609375;
    spacing[1] = 0.90074609375;
    spacing[2] = 0.4;
    image->GetGeometry()->SetSpacing(spacing);

    mitk::Point3D origin;
    origin[0] = -231.521627;
    origin[1] = -391.140627;
    origin[2] = 1513.003;
    image->GetGeometry()->SetOrigin(origin);

    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);
    CPPUNIT_ASSERT_NO_THROW(scan.CheckGrid(*image->GetGeometry()));

    auto otherExtent = image->GetGeometry()->Clone();
    auto bounds = otherExtent->GetBounds();
    bounds[5] += 1.0;
    otherExtent->SetBounds(bounds);
    CPPUNIT_ASSERT_THROW_MESSAGE("a grid with another extent is no match", scan.CheckGrid(*otherExtent), mitk::LongiTrack::GridMismatchException);
  }

  void FileIsRemovedWithTheObject()
  {
    fs::path path;
    {
      const mitk::LongiTrack::ScanFile scan(BuildImage(false), m_TempPath);
      path = scan.GetPath();
      CPPUNIT_ASSERT(fs::exists(path));
      CPPUNIT_ASSERT_EQUAL(std::string(mitk::LongiTrack::ScanFileExtension),
        path.filename().string().substr(path.filename().string().size() - 7));
    }
    CPPUNIT_ASSERT(!fs::exists(path));
  }

  void RejectsImagesThatAreNot3DWithOneTimeStep()
  {
    auto image = mitk::Image::New();
    unsigned int dim[4] = { 4u, 4u, 4u, 2u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 4, dim);
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::ScanFile(image, m_TempPath), mitk::LongiTrack::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackScanFile)
