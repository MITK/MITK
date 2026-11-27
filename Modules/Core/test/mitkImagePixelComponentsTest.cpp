/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkImagePixelComponents.h>

#include <mitkImageCast.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkDiffusionTensor3D.h>
#include <itkMatrix.h>
#include <itkNrrdImageIO.h>
#include <itkRGBAPixel.h>
#include <itkRGBPixel.h>
#include <itkSymmetricSecondRankTensor.h>
#include <itkVectorImage.h>

#include <vtkImageData.h>
#include <vtkSmartPointer.h>

#include <complex>
#include <limits>

namespace
{
  const itk::Size<3> ImageSize = { { 2, 3, 2 } };
  const itk::Index<3> PixelIndex = { { 1, 2, 1 } };

  /** An image of ImageSize that holds the given pixel at PixelIndex and zeros elsewhere. */
  template <typename TPixel>
  typename itk::Image<TPixel, 3>::Pointer MakeItkImage(const TPixel& pixel)
  {
    auto image = itk::Image<TPixel, 3>::New();
    image->SetRegions(ImageSize);
    image->Allocate(true);
    image->SetPixel(PixelIndex, pixel);

    return image;
  }

  template <typename TItkImage>
  mitk::Image::Pointer ToMitkImage(const TItkImage* itkImage)
  {
    mitk::Image::Pointer image;
    mitk::CastToMitkImage(itkImage, image);

    return image;
  }

  /**
   * The image with the pixel type that the file reader gives it, which takes it from ITK's image IO. That way,
   * MITK holds pixel types that it cannot derive from an ITK image type.
   */
  template <typename TPixel>
  mitk::Image::Pointer MakeImageLikeFileReader(const TPixel& pixel)
  {
    auto imageIO = itk::NrrdImageIO::New();
    imageIO->SetPixelTypeInfo(static_cast<const TPixel*>(nullptr));

    const auto itkImage = MakeItkImage(pixel);
    const unsigned int dimensions[] = { 2, 3, 2 };

    auto image = mitk::Image::New();
    image->Initialize(mitk::MakePixelType(imageIO.GetPointer()), 3, dimensions);
    image->SetVolume(itkImage->GetBufferPointer());

    return image;
  }
}

class mitkImagePixelComponentsTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkImagePixelComponentsTestSuite);
  MITK_TEST(ScalarsOfEveryComponentTypeAreRead);
  MITK_TEST(ComponentsFollowTheOrderOfThePixelType);
  MITK_TEST(VectorImagesAreRead);
  MITK_TEST(ImagesMadeFromVtkAreRead);
  MITK_TEST(PixelTypesOfFileReadersAreRead);
  MITK_TEST(ImagesOfTwoDimensionsAreRead);
  MITK_TEST(TimeStepsAreRead);
  MITK_TEST(PixelsOutsideTheImageThrow);
  CPPUNIT_TEST_SUITE_END();

  template <typename TComponent>
  void AssertScalarsAreRead()
  {
    // The lowest and the largest value give away a wrong size or signedness.
    for (const auto value : { std::numeric_limits<TComponent>::lowest(), std::numeric_limits<TComponent>::max(), static_cast<TComponent>(42) })
    {
      const auto image = ToMitkImage(MakeItkImage(value).GetPointer());
      const auto components = mitk::ReadPixelComponents(image, PixelIndex, 0);

      CPPUNIT_ASSERT_EQUAL(std::size_t(1), components.size());
      CPPUNIT_ASSERT_EQUAL(static_cast<double>(value), components[0]);
      CPPUNIT_ASSERT_EQUAL(0.0, mitk::ReadPixelComponents(image, itk::Index<3>{ { 0, 2, 1 } }, 0)[0]);
    }
  }

  template <typename TPixel>
  void AssertComponents(const std::vector<double>& expected, itk::IOPixelEnum pixelType, const TPixel& pixel)
  {
    const auto image = ToMitkImage(MakeItkImage(pixel).GetPointer());

    CPPUNIT_ASSERT(pixelType == image->GetPixelType().GetPixelType());
    CPPUNIT_ASSERT(expected == mitk::ReadPixelComponents(image, PixelIndex, 0));
  }

public:
  void ScalarsOfEveryComponentTypeAreRead()
  {
    this->AssertScalarsAreRead<char>();
    this->AssertScalarsAreRead<unsigned char>();
    this->AssertScalarsAreRead<short>();
    this->AssertScalarsAreRead<unsigned short>();
    this->AssertScalarsAreRead<int>();
    this->AssertScalarsAreRead<unsigned int>();
    this->AssertScalarsAreRead<long>();
    this->AssertScalarsAreRead<unsigned long>();
    this->AssertScalarsAreRead<float>();
    this->AssertScalarsAreRead<double>();
  }

  void ComponentsFollowTheOrderOfThePixelType()
  {
    itk::RGBPixel<unsigned char> rgb;
    rgb.Set(255, 128, 1);
    this->AssertComponents({ 255.0, 128.0, 1.0 }, itk::IOPixelEnum::RGB, rgb);

    itk::RGBAPixel<float> rgba;
    rgba.Set(0.25f, 0.5f, 0.75f, 1.0f);
    this->AssertComponents({ 0.25, 0.5, 0.75, 1.0 }, itk::IOPixelEnum::RGBA, rgba);

    itk::Vector<float, 3> vector;
    vector[0] = 1.5f;
    vector[1] = -2.5f;
    vector[2] = 3.5f;
    this->AssertComponents({ 1.5, -2.5, 3.5 }, itk::IOPixelEnum::VECTOR, vector);

    // xx, xy, xz, yy, yz, zz
    const std::vector<double> upperTriangle = { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0 };

    itk::DiffusionTensor3D<float> diffusionTensor;
    diffusionTensor(0, 0) = 1.0f;
    diffusionTensor(0, 1) = 2.0f;
    diffusionTensor(0, 2) = 3.0f;
    diffusionTensor(1, 1) = 4.0f;
    diffusionTensor(1, 2) = 5.0f;
    diffusionTensor(2, 2) = 6.0f;
    this->AssertComponents(upperTriangle, itk::IOPixelEnum::DIFFUSIONTENSOR3D, diffusionTensor);

    // MITK has no name for this pixel type unless it comes from a file; its values are read all the same.
    itk::SymmetricSecondRankTensor<double, 3> tensor;
    tensor(0, 0) = 1.0;
    tensor(0, 1) = 2.0;
    tensor(0, 2) = 3.0;
    tensor(1, 1) = 4.0;
    tensor(1, 2) = 5.0;
    tensor(2, 2) = 6.0;
    this->AssertComponents(upperTriangle, itk::IOPixelEnum::UNKNOWNPIXELTYPE, tensor);
  }

  void VectorImagesAreRead()
  {
    itk::VariableLengthVector<short> pixel(5);

    for (int i = 0; i < 5; ++i)
      pixel[i] = static_cast<short>(10 * i - 20);

    auto itkImage = itk::VectorImage<short, 3>::New();
    itkImage->SetRegions(ImageSize);
    itkImage->SetVectorLength(pixel.GetSize());
    itkImage->Allocate(true);
    itkImage->SetPixel(PixelIndex, pixel);

    const auto image = ToMitkImage(itkImage.GetPointer());

    CPPUNIT_ASSERT((std::vector<double>{ -20.0, -10.0, 0.0, 10.0, 20.0 }) == mitk::ReadPixelComponents(image, PixelIndex, 0));
    CPPUNIT_ASSERT(std::vector<double>(5, 0.0) == mitk::ReadPixelComponents(image, itk::Index<3>{ { 0, 2, 1 } }, 0));
  }

  void ImagesMadeFromVtkAreRead()
  {
    auto vtkImage = vtkSmartPointer<vtkImageData>::New();
    vtkImage->SetDimensions(2, 3, 2);
    vtkImage->AllocateScalars(VTK_UNSIGNED_SHORT, 3);

    for (int component = 0; component < 3; ++component)
      vtkImage->SetScalarComponentFromDouble(1, 2, 1, component, 1000.0 * (component + 1));

    auto image = mitk::Image::New();
    image->Initialize(vtkImage);
    image->SetVolume(vtkImage->GetScalarPointer());

    // VTK knows components only, so this is a scalar image with three components.
    CPPUNIT_ASSERT(itk::IOPixelEnum::SCALAR == image->GetPixelType().GetPixelType());
    CPPUNIT_ASSERT((std::vector<double>{ 1000.0, 2000.0, 3000.0 }) == mitk::ReadPixelComponents(image, PixelIndex, 0));
  }

  void PixelTypesOfFileReadersAreRead()
  {
    const auto complexImage = MakeImageLikeFileReader(std::complex<float>(1.5f, -2.5f));

    CPPUNIT_ASSERT(itk::IOPixelEnum::COMPLEX == complexImage->GetPixelType().GetPixelType());
    CPPUNIT_ASSERT((std::vector<double>{ 1.5, -2.5 }) == mitk::ReadPixelComponents(complexImage, PixelIndex, 0));

    itk::Matrix<float, 3, 3> matrix;

    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
        matrix(row, column) = 10.0f * row + column;
    }

    const auto matrixImage = MakeImageLikeFileReader(matrix);

    CPPUNIT_ASSERT(itk::IOPixelEnum::MATRIX == matrixImage->GetPixelType().GetPixelType());
    CPPUNIT_ASSERT((std::vector<double>{ 0.0, 1.0, 2.0, 10.0, 11.0, 12.0, 20.0, 21.0, 22.0 }) == mitk::ReadPixelComponents(matrixImage, PixelIndex, 0));

    // Beyond 32 bits, and still exact as double.
    const long long large = (1LL << 40) + 1;

    const auto signedImage = MakeImageLikeFileReader(-large);

    CPPUNIT_ASSERT(itk::IOComponentEnum::LONGLONG == signedImage->GetPixelType().GetComponentType());
    CPPUNIT_ASSERT(std::vector<double>{ static_cast<double>(-large) } == mitk::ReadPixelComponents(signedImage, PixelIndex, 0));

    const auto unsignedImage = MakeImageLikeFileReader(static_cast<unsigned long long>(large));

    CPPUNIT_ASSERT(itk::IOComponentEnum::ULONGLONG == unsignedImage->GetPixelType().GetComponentType());
    CPPUNIT_ASSERT(std::vector<double>{ static_cast<double>(large) } == mitk::ReadPixelComponents(unsignedImage, PixelIndex, 0));
  }

  void ImagesOfTwoDimensionsAreRead()
  {
    auto itkImage = itk::Image<unsigned char, 2>::New();
    itkImage->SetRegions(itk::Size<2>{ { 3, 2 } });
    itkImage->Allocate(true);
    itkImage->SetPixel(itk::Index<2>{ { 2, 1 } }, 7);

    const auto image = ToMitkImage(itkImage.GetPointer());

    CPPUNIT_ASSERT(std::vector<double>{ 7.0 } == mitk::ReadPixelComponents(image, itk::Index<3>{ { 2, 1, 0 } }, 0));
    CPPUNIT_ASSERT_THROW(mitk::ReadPixelComponents(image, itk::Index<3>{ { 2, 1, 1 } }, 0), mitk::Exception);
  }

  void TimeStepsAreRead()
  {
    auto itkImage = itk::Image<short, 4>::New();
    itkImage->SetRegions(itk::Size<4>{ { 2, 3, 2, 3 } });
    itkImage->Allocate(true);

    for (int timeStep = 0; timeStep < 3; ++timeStep)
      itkImage->SetPixel(itk::Index<4>{ { 1, 2, 1, timeStep } }, static_cast<short>(100 + timeStep));

    const auto image = ToMitkImage(itkImage.GetPointer());

    for (mitk::TimeStepType timeStep = 0; timeStep < 3; ++timeStep)
      CPPUNIT_ASSERT(std::vector<double>{ 100.0 + timeStep } == mitk::ReadPixelComponents(image, PixelIndex, timeStep));

    CPPUNIT_ASSERT_THROW(mitk::ReadPixelComponents(image, PixelIndex, 3), mitk::Exception);
  }

  void PixelsOutsideTheImageThrow()
  {
    const auto image = ToMitkImage(MakeItkImage<short>(1).GetPointer());

    for (const auto& index : std::vector<itk::Index<3>>{ { { -1, 0, 0 } }, { { 0, -1, 0 } }, { { 0, 0, -1 } }, { { 2, 0, 0 } }, { { 0, 3, 0 } }, { { 0, 0, 2 } } })
      CPPUNIT_ASSERT_THROW(mitk::ReadPixelComponents(image, index, 0), mitk::Exception);

    CPPUNIT_ASSERT_THROW(mitk::ReadPixelComponents(image, PixelIndex, 1), mitk::Exception);
    CPPUNIT_ASSERT_THROW(mitk::ReadPixelComponents(nullptr, PixelIndex, 0), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkImagePixelComponents)
