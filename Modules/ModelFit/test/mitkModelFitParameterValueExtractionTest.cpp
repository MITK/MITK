/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkModelFitParameterValueExtraction.h>

#include <mitkImage.h>
#include <mitkImagePixelWriteAccessor.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

class mitkModelFitParameterValueExtractionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkModelFitParameterValueExtractionTestSuite);
  MITK_TEST(ReadVoxel_IndexInside_ReturnsValue);
  MITK_TEST(ReadVoxel_IndexOutsideWithOffsetInsideBuffer_Throws);
  MITK_TEST(ReadVoxel_IndexBeyondBuffer_Throws);
  MITK_TEST(ReadVoxel_NegativeIndex_Throws);
  MITK_TEST(ReadVoxel_IndexOutsideNoThrow_ReturnsZero);
  MITK_TEST(ReadVoxel_PositionOutside_Throws);
  CPPUNIT_TEST_SUITE_END();

  mitk::Image::Pointer m_Image;

  static constexpr unsigned int DIMENSIONS[3] = { 4, 3, 2 };

  static itk::Index<3> MakeIndex(itk::IndexValueType x, itk::IndexValueType y, itk::IndexValueType z)
  {
    itk::Index<3> index;
    index[0] = x;
    index[1] = y;
    index[2] = z;
    return index;
  }

  /** No voxel is 0, the value that is returned for a voxel that could not be read. */
  static short ExpectedValue(const itk::Index<3>& index)
  {
    return static_cast<short>(1 + index[0] + DIMENSIONS[0] * (index[1] + DIMENSIONS[1] * index[2]));
  }

public:
  void setUp() override
  {
    m_Image = mitk::Image::New();
    m_Image->Initialize(mitk::MakeScalarPixelType<short>(), 3, DIMENSIONS);

    mitk::ImagePixelWriteAccessor<short, 3> accessor(m_Image);

    for (unsigned int z = 0; z < DIMENSIONS[2]; ++z)
      for (unsigned int y = 0; y < DIMENSIONS[1]; ++y)
        for (unsigned int x = 0; x < DIMENSIONS[0]; ++x)
        {
          const auto index = MakeIndex(x, y, z);
          accessor.SetPixelByIndex(index, ExpectedValue(index));
        }
  }

  void tearDown() override
  {
    m_Image = nullptr;
  }

  void ReadVoxel_IndexInside_ReturnsValue()
  {
    const auto index = MakeIndex(3, 2, 1);

    CPPUNIT_ASSERT_EQUAL(static_cast<double>(ExpectedValue(index)), mitk::ReadVoxel(m_Image, index, 0, false));
  }

  /** The offset of such an index still lies inside the image buffer, in another row,
   * so a check of the address alone lets it pass and returns the value of another voxel. */
  void ReadVoxel_IndexOutsideWithOffsetInsideBuffer_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::ReadVoxel(m_Image, MakeIndex(5, 0, 0), 0, false), mitk::Exception);
  }

  void ReadVoxel_IndexBeyondBuffer_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::ReadVoxel(m_Image, MakeIndex(0, 0, 2), 0, false), mitk::Exception);
  }

  void ReadVoxel_NegativeIndex_Throws()
  {
    CPPUNIT_ASSERT_THROW(mitk::ReadVoxel(m_Image, MakeIndex(-1, 1, 1), 0, false), mitk::Exception);
  }

  void ReadVoxel_IndexOutsideNoThrow_ReturnsZero()
  {
    CPPUNIT_ASSERT_EQUAL(0.0, mitk::ReadVoxel(m_Image, MakeIndex(5, 0, 0), 0, true));
  }

  void ReadVoxel_PositionOutside_Throws()
  {
    mitk::Point3D position;
    position[0] = 5000.0;
    position[1] = 0.0;
    position[2] = 0.0;

    CPPUNIT_ASSERT_THROW(mitk::ReadVoxel(m_Image, position, 0, false), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkModelFitParameterValueExtraction)
