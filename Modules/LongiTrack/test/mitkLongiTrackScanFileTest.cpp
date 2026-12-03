/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkArbitraryTimeGeometry.h>
#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkLocaleSwitch.h>
#include <mitkLog.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkImage.h>
#include <itkImageFileReader.h>
#include <itksys/SystemTools.hxx>

#include <vnl/vnl_math.h>

#include <algorithm>
#include <array>
#include <clocale>
#include <cmath>
#include <fstream>
#include <memory>
#include <optional>
#include <thread>

namespace
{
  using ITKImage = itk::Image<short, 3>;

  /** Rotation about z, then about x, or the identity. */
  vnl_matrix_fixed<double, 3, 3> Direction(bool rotated)
  {
    const double alpha = rotated ? vnl_math::pi / 6 : 0.0;
    const double beta = rotated ? vnl_math::pi / 18 : 0.0;

    vnl_matrix_fixed<double, 3, 3> rz;
    rz.set_identity();
    rz(0, 0) = std::cos(alpha); rz(0, 1) = -std::sin(alpha);
    rz(1, 0) = std::sin(alpha); rz(1, 1) = std::cos(alpha);

    vnl_matrix_fixed<double, 3, 3> rx;
    rx.set_identity();
    rx(1, 1) = std::cos(beta); rx(1, 2) = -std::sin(beta);
    rx(2, 1) = std::sin(beta); rx(2, 2) = std::cos(beta);

    return rx * rz;
  }

  void SetGrid(mitk::Image* image, const mitk::Vector3D& spacing, const mitk::Point3D& origin, bool rotated)
  {
    const auto direction = Direction(rotated);

    mitk::AffineTransform3D::MatrixType matrix;
    for (unsigned int r = 0; r < 3; ++r)
      for (unsigned int c = 0; c < 3; ++c)
        matrix(r, c) = direction(r, c) * spacing[c];

    mitk::AffineTransform3D::OutputVectorType offset;
    for (unsigned int d = 0; d < 3; ++d)
      offset[d] = origin[d];

    auto transform = mitk::AffineTransform3D::New();
    transform->SetMatrix(matrix);
    transform->SetOffset(offset);
    image->GetGeometry()->SetIndexToWorldTransform(transform);
  }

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

    mitk::Vector3D spacing;
    spacing[0] = 0.7;
    spacing[1] = 0.9;
    spacing[2] = 2.5;

    mitk::Point3D origin;
    origin[0] = -12.3;
    origin[1] = 45.6;
    origin[2] = -78.9;

    SetGrid(image, spacing, origin, rotated);
    return image;
  }

  mitk::Image::Pointer BuildEmptyImage(const std::array<unsigned int, 3>& size, const mitk::Vector3D& spacing, const mitk::Point3D& origin, bool rotated)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { size[0], size[1], size[2] };
    image->Initialize(mitk::MakeScalarPixelType<int>(), 3, dim);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<int*>(accessor.GetData()), size[0] * size[1] * size[2], 0);
    }

    SetGrid(image, spacing, origin, rotated);
    return image;
  }

  constexpr double LargeCTSpacing = 0.810547;
  constexpr std::array<double, 3> LargeCTOrigin = { -235.2, -226.8, -128.69 };

  /** A CT slice grid as dcmqi's ct-3slice series has it. Its spacing and
   *  origin have no exact single-precision representation; with
   *  singlePrecision, the grid is the one a format such as NIfTI keeps. */
  mitk::Image::Pointer BuildLargeCTImage(bool singlePrecision)
  {
    // Rounded in constant expressions, which the compiler must evaluate
    // exactly. GCC 11 dropped the same rounding done in a loop at run time.
    constexpr double spacingSingle = static_cast<float>(LargeCTSpacing);
    constexpr std::array<double, 3> originSingle = { static_cast<float>(LargeCTOrigin[0]),
      static_cast<float>(LargeCTOrigin[1]), static_cast<float>(LargeCTOrigin[2]) };

    mitk::Vector3D spacing;
    spacing[0] = singlePrecision ? spacingSingle : LargeCTSpacing;
    spacing[1] = spacing[0];
    spacing[2] = 1.0;

    mitk::Point3D origin;
    for (unsigned int d = 0; d < 3; ++d)
      origin[d] = singlePrecision ? originSingle[d] : LargeCTOrigin[d];

    return BuildEmptyImage({ 512u, 512u, 3u }, spacing, origin, false);
  }

  /** An abdominal CT with thin slices far up the table. */
  mitk::Image::Pointer BuildFarOriginImage(bool rotated)
  {
    mitk::Vector3D spacing;
    spacing[0] = 0.90074609375;
    spacing[1] = 0.90074609375;
    spacing[2] = 0.4;

    mitk::Point3D origin;
    origin[0] = -231.521627;
    origin[1] = -391.140627;
    origin[2] = 1513.003;

    return BuildEmptyImage({ 8u, 8u, 8u }, spacing, origin, rotated);
  }

  /** A one-step image whose time geometry is arbitrary, as for an image read from a file that recorded its time points. */
  mitk::Image::Pointer BuildArbitraryTimeImage()
  {
    auto image = BuildImage(false);

    auto timeGeometry = mitk::ArbitraryTimeGeometry::New();
    timeGeometry->AppendNewTimeStepClone(image->GetGeometry(), 0.0, 1.0);
    image->SetTimeGeometry(timeGeometry);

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

  /** The text lines of a NRRD header; the attached data starts after the first empty line. */
  std::vector<std::string> ReadNRRDHeader(const fs::path& path)
  {
    std::ifstream file(path, std::ios::binary);
    std::vector<std::string> lines;

    for (std::string line; std::getline(file, line) && !line.empty();)
      lines.push_back(line);

    return lines;
  }

  ITKImage::Pointer ReadImageInformation(const fs::path& path, itk::MetaDataDictionary* dictionary = nullptr)
  {
    auto reader = itk::ImageFileReader<ITKImage>::New();
    reader->SetFileName(path.string());
    reader->UpdateOutputInformation();

    if (nullptr != dictionary)
      *dictionary = reader->GetImageIO()->GetMetaDataDictionary();

    ITKImage::Pointer image = reader->GetOutput();
    image->DisconnectPipeline();
    return image;
  }

  void AssertGridEquals(const std::string& what, const mitk::BaseGeometry* expected, const ITKImage* actual)
  {
    constexpr double Tolerance = 1e-9;

    const auto& matrix = expected->GetIndexToWorldTransform()->GetMatrix();
    const auto spacing = expected->GetSpacing();
    const auto origin = expected->GetOrigin();

    for (unsigned int d = 0; d < 3; ++d)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(what + ": origin", origin[d], actual->GetOrigin()[d], Tolerance);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(what + ": spacing", spacing[d], actual->GetSpacing()[d], Tolerance);
    }

    for (unsigned int r = 0; r < 3; ++r)
    {
      for (unsigned int c = 0; c < 3; ++c)
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE(what + ": direction", matrix(r, c) / spacing[c], actual->GetDirection()(r, c), Tolerance);
    }
  }

  /** Makes a decimal-comma locale the process's, under any of its usual names; returns the name that worked. */
  std::optional<std::string> SetCommaLocale()
  {
    for (const char* name : { "de_DE.UTF-8", "de_DE.utf8", "de_DE", "de-DE", "German" })
    {
      if (nullptr != std::setlocale(LC_ALL, name) && std::string(",") == std::localeconv()->decimal_point)
        return name;
    }

    return std::nullopt;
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
  MITK_TEST(FileGridEqualsScanGeometry_Rotated);
  MITK_TEST(FileGridEqualsScanGeometry_LargeCTGrid);
  MITK_TEST(FileGridEqualsScanGeometry_FarOrigin);
  MITK_TEST(HeaderNumbersIgnoreTheProcessLocale);
  MITK_TEST(GridCheckAcceptsTheImageAndRejectsAShiftedGrid);
  MITK_TEST(GridCheckRejectsAnotherExtent);
  MITK_TEST(GridCheckRejectsASinglePrecisionGrid);
  MITK_TEST(GridCheckAcceptsASegmentationReopenedFromNRRD);
  MITK_TEST(FileCarriesNoMetadata);
  MITK_TEST(FileIsGzipEncoded);
  MITK_TEST(FileIsRemovedWithTheObject);
  MITK_TEST(RejectsImagesThatAreNot3DWithOneTimeStep);
  MITK_TEST(AFailedWriteNamesNoSourceFile);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;
  std::optional<std::string> m_SavedLocale;

  void RestoreLocale()
  {
    if (m_SavedLocale.has_value())
      std::setlocale(LC_ALL, m_SavedLocale->c_str());

    m_SavedLocale.reset();
  }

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

  /** The backend reads the file's grid, MITK converts with the scan's geometry, and masks land on the image's grid: all three must agree. */
  void CheckFileGrid(const mitk::Image* image)
  {
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);
    const auto file = ReadImageInformation(scan.GetPath());

    AssertGridEquals("file vs. image", image->GetGeometry(), file);
    AssertGridEquals("file vs. scan geometry", scan.GetGeometry(), file);
    CPPUNIT_ASSERT_NO_THROW(scan.CheckGrid(*image->GetGeometry()));
  }

  void CheckNoMetadata(const mitk::Image* image)
  {
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);

    for (const auto& line : ReadNRRDHeader(scan.GetPath()))
      CPPUNIT_ASSERT_MESSAGE("no key/value line in the header: " + line, std::string::npos == line.find(":="));

    itk::MetaDataDictionary dictionary;
    ReadImageInformation(scan.GetPath(), &dictionary);

    for (const auto& key : dictionary.GetKeys())
    {
      const bool readerKey = 0 == key.rfind("ITK_", 0) || 0 == key.rfind("NRRD_", 0);
      CPPUNIT_ASSERT_MESSAGE("only the reader's own keys: " + key, readerKey);
    }
  }

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackScanFileTest-XXXXXX");
  }

  void tearDown() override
  {
    this->RestoreLocale();

    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void RoundTrip_IdentityDirection() { this->CheckRoundTrip(false); }
  void RoundTrip_RotatedDirection() { this->CheckRoundTrip(true); }
  void IndicesMatchAPlainITKRead_IdentityDirection() { this->CheckAgainstITK(false); }
  void IndicesMatchAPlainITKRead_RotatedDirection() { this->CheckAgainstITK(true); }

  void AFailedWriteNamesNoSourceFile()
  {
    // The pixels are locked for writing, so reading them for the file fails at once.
    auto image = BuildImage(false);
    const mitk::ImageWriteAccessor lock(image);

    try
    {
      const mitk::LongiTrack::ScanFile scan(image, m_TempPath);
      CPPUNIT_FAIL("the write fails");
    }
    catch (const mitk::Exception& e)
    {
      const std::string description = e.GetDescription();
      CPPUNIT_ASSERT_MESSAGE(description, std::string::npos == description.find(".cpp"));
    }
  }

  void ShapeIsZYX()
  {
    const mitk::LongiTrack::ScanFile scan(BuildImage(true), m_TempPath);
    const mitk::LongiTrack::ScanShape expected = { 16u, 18u, 20u };
    CPPUNIT_ASSERT(expected == scan.GetShape());
  }

  void FileGridEqualsScanGeometry_Rotated() { this->CheckFileGrid(BuildImage(true)); }
  void FileGridEqualsScanGeometry_LargeCTGrid() { this->CheckFileGrid(BuildLargeCTImage(false)); }
  void FileGridEqualsScanGeometry_FarOrigin() { this->CheckFileGrid(BuildFarOriginImage(false)); }

  /** Scan files are written next to other threads' file IO, which may switch
   *  the process locale at any moment; the file's numbers must not follow it. */
  void HeaderNumbersIgnoreTheProcessLocale()
  {
    m_SavedLocale = std::setlocale(LC_ALL, nullptr);

    const auto commaLocale = SetCommaLocale();
    if (!commaLocale.has_value())
    {
#ifdef _WIN32
      CPPUNIT_FAIL("No decimal-comma locale was found, although de-DE ships with Windows.");
#else
      MITK_INFO << "No decimal-comma locale was found, so the scan file was not checked against one.";
      return;
#endif
    }

    MITK_INFO << "Writing a scan file while the process locale is " << *commaLocale;

    const auto image = BuildImage(true);
    std::unique_ptr<mitk::LongiTrack::ScanFile> scan;
    std::string error;

    std::thread writer([&]()
      {
        try
        {
          scan = std::make_unique<mitk::LongiTrack::ScanFile>(image, m_TempPath);
        }
        catch (const std::exception& e)
        {
          error = e.what();
        }
      });
    writer.join();

    this->RestoreLocale();
    CPPUNIT_ASSERT_MESSAGE(error, error.empty());

    // ITK's reader parses with the process locale.
    mitk::LocaleSwitch localeSwitch("C");
    AssertGridEquals("file vs. image", image->GetGeometry(), ReadImageInformation(scan->GetPath()));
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

  void GridCheckRejectsAnotherExtent()
  {
    const auto image = BuildFarOriginImage(false);
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);

    auto otherExtent = image->GetGeometry()->Clone();
    auto bounds = otherExtent->GetBounds();
    bounds[5] += 1.0;
    otherExtent->SetBounds(bounds);
    CPPUNIT_ASSERT_THROW(scan.CheckGrid(*otherExtent), mitk::LongiTrack::GridMismatchException);
  }

  /** The grid a single-precision format such as NIfTI keeps. Over 512
   *  voxels, the rounded spacing moves the far end by 3e-6 mm. */
  void GridCheckRejectsASinglePrecisionGrid()
  {
    const auto image = BuildLargeCTImage(false);
    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);

    const auto rounded = BuildLargeCTImage(true);

    CPPUNIT_ASSERT_THROW(scan.CheckGrid(*rounded->GetGeometry()), mitk::LongiTrack::GridMismatchException);
  }

  /** A case reopens its timepoint images and their segmentations from files. */
  void GridCheckAcceptsASegmentationReopenedFromNRRD()
  {
    const auto imagePath = m_TempPath + "/image.nrrd";
    mitk::IOUtil::Save(BuildFarOriginImage(true), imagePath);
    const auto image = mitk::IOUtil::Load<mitk::Image>(imagePath);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(image);

    const auto segmentationPath = m_TempPath + "/segmentation.nrrd";
    mitk::IOUtil::Save(segmentation, segmentationPath);
    const auto reopened = mitk::IOUtil::Load<mitk::MultiLabelSegmentation>(segmentationPath);

    const mitk::LongiTrack::ScanFile scan(image, m_TempPath);
    CPPUNIT_ASSERT_NO_THROW(scan.CheckGrid(*reopened->GetGeometry()));
  }

  void FileCarriesNoMetadata()
  {
    this->CheckNoMetadata(BuildImage(true));

    const auto image = BuildArbitraryTimeImage();
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType{1}, image->GetTimeSteps());
    CPPUNIT_ASSERT(nullptr != dynamic_cast<const mitk::ArbitraryTimeGeometry*>(image->GetTimeGeometry()));
    this->CheckNoMetadata(image);
  }

  void FileIsGzipEncoded()
  {
    const mitk::LongiTrack::ScanFile scan(BuildImage(false), m_TempPath);
    const auto header = ReadNRRDHeader(scan.GetPath());
    CPPUNIT_ASSERT(std::find(header.begin(), header.end(), "encoding: gzip") != header.end());
  }

  void FileIsRemovedWithTheObject()
  {
    fs::path path;
    {
      const mitk::LongiTrack::ScanFile scan(BuildImage(false), m_TempPath);
      path = scan.GetPath();
      CPPUNIT_ASSERT(fs::exists(path));
      CPPUNIT_ASSERT_EQUAL(std::string(mitk::LongiTrack::ScanFileExtension), path.extension().string());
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
