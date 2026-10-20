/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkColorProperty.h>
#include <mitkGeometry3D.h>
#include <mitkProperties.h>
#include <mitkRegVisColorStyleProperty.h>
#include <mitkRegVisDirectionProperty.h>
#include <mitkRegVisHelper.h>
#include <mitkRegVisPropertyTags.h>

class mitkRegVisHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegVisHelperTestSuite);
  MITK_TEST(InitializeRegVisProperties_Defaults);
  MITK_TEST(InitializeRegVisProperties_KeepsExistingValues);
  MITK_TEST(DeriveRegVisFieldOfView_CoversReference);
  MITK_TEST(DeriveRegVisFieldOfView_CapsGridCells);
  CPPUNIT_TEST_SUITE_END();

  static mitk::Geometry3D::Pointer CreateGeometry(const mitk::Vector3D& cells, const mitk::Vector3D& spacing)
  {
    auto geometry = mitk::Geometry3D::New();
    mitk::Geometry3D::BoundsArrayType bounds;
    bounds[0] = 0;
    bounds[1] = cells[0];
    bounds[2] = 0;
    bounds[3] = cells[1];
    bounds[4] = 0;
    bounds[5] = cells[2];
    geometry->SetBounds(bounds);
    geometry->SetSpacing(spacing);

    mitk::Point3D origin;
    mitk::FillVector3D(origin, 1.0, -2.0, 3.0);
    geometry->SetOrigin(origin);

    return geometry;
  }

  static double GetDouble(const mitk::DataNode* node, const char* name)
  {
    double value = -1.0;
    CPPUNIT_ASSERT_MESSAGE(name, node->GetPropertyValue(name, value));
    return value;
  }

  static mitk::Color GetColor(const mitk::DataNode* node, const char* name)
  {
    const auto* property = dynamic_cast<const mitk::ColorProperty*>(node->GetProperty(name));
    CPPUNIT_ASSERT_MESSAGE(name, nullptr != property);
    return property->GetColor();
  }

  static mitk::Color MakeColor(float r, float g, float b)
  {
    mitk::Color color;
    color.Set(r, g, b);
    return color;
  }

public:
  void InitializeRegVisProperties_Defaults()
  {
    auto node = mitk::DataNode::New();
    mitk::InitializeRegVisProperties(node);

    bool flag = false;
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisGrid, flag) && flag);
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisGlyph, flag) && !flag);
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisPoints, flag) && !flag);
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisGridShowStart, flag) && !flag);
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisColorInterpolate, flag) && flag);

    mitk::RegVisDirectionProperty* direction = nullptr;
    CPPUNIT_ASSERT(node->GetProperty(direction, mitk::nodeProp_RegVisDirection));
    CPPUNIT_ASSERT_EQUAL(std::string("Inverse"), direction->GetValueAsString());

    mitk::RegVisColorStyleProperty* colorStyle = nullptr;
    CPPUNIT_ASSERT(node->GetProperty(colorStyle, mitk::nodeProp_RegVisColorStyle));
    CPPUNIT_ASSERT_EQUAL(mitk::RegVisColorStyleProperty::IdType(1), colorStyle->GetValueAsId());

    int frequency = 0;
    CPPUNIT_ASSERT(node->GetIntProperty(mitk::nodeProp_RegVisGridFrequence, frequency));
    CPPUNIT_ASSERT_EQUAL(3, frequency);

    CPPUNIT_ASSERT_EQUAL(1.0, GetDouble(node, mitk::nodeProp_RegVisColor2Magnitude));
    CPPUNIT_ASSERT_EQUAL(5.0, GetDouble(node, mitk::nodeProp_RegVisColor3Magnitude));
    CPPUNIT_ASSERT_EQUAL(15.0, GetDouble(node, mitk::nodeProp_RegVisColor4Magnitude));

    CPPUNIT_ASSERT(MakeColor(0.f, 0.f, 0.5f) == GetColor(node, mitk::nodeProp_RegVisColor1Value));
    CPPUNIT_ASSERT(MakeColor(0.f, 0.7f, 0.f) == GetColor(node, mitk::nodeProp_RegVisColor2Value));
    CPPUNIT_ASSERT(MakeColor(1.f, 1.f, 0.f) == GetColor(node, mitk::nodeProp_RegVisColor3Value));
    CPPUNIT_ASSERT(MakeColor(1.f, 0.f, 0.f) == GetColor(node, mitk::nodeProp_RegVisColor4Value));
    CPPUNIT_ASSERT(MakeColor(0.f, 0.5f, 0.f) == GetColor(node, mitk::nodeProp_RegVisColorUni));
    CPPUNIT_ASSERT(MakeColor(0.5f, 0.f, 0.f) == GetColor(node, mitk::nodeProp_RegVisGridStartColor));

    mitk::Vector3D vector;
    CPPUNIT_ASSERT(node->GetPropertyValue(mitk::nodeProp_RegVisFOVSize, vector));
    CPPUNIT_ASSERT(mitk::Equal(mitk::Vector3D(100.0), vector));
    CPPUNIT_ASSERT(node->GetPropertyValue(mitk::nodeProp_RegVisFOVSpacing, vector));
    CPPUNIT_ASSERT(mitk::Equal(mitk::Vector3D(5.0), vector));

    mitk::Point3D origin;
    CPPUNIT_ASSERT(node->GetPropertyValue(mitk::nodeProp_RegVisFOVOrigin, origin));
    mitk::Point3D worldOrigin;
    worldOrigin.Fill(0.0);
    CPPUNIT_ASSERT(mitk::Equal(worldOrigin, origin));

    const char* orientationNames[3] = {
      mitk::nodeProp_RegVisFOVOrientation1, mitk::nodeProp_RegVisFOVOrientation2, mitk::nodeProp_RegVisFOVOrientation3
    };

    for (unsigned int row = 0; row < 3; ++row)
    {
      mitk::Vector3D expected(0.0);
      expected[row] = 1.0;
      CPPUNIT_ASSERT(node->GetPropertyValue(orientationNames[row], vector));
      CPPUNIT_ASSERT(mitk::Equal(expected, vector));
    }
  }

  void InitializeRegVisProperties_KeepsExistingValues()
  {
    auto node = mitk::DataNode::New();
    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, 7);
    node->SetBoolProperty(mitk::nodeProp_RegVisGlyph, true);

    mitk::InitializeRegVisProperties(node);

    int frequency = 0;
    CPPUNIT_ASSERT(node->GetIntProperty(mitk::nodeProp_RegVisGridFrequence, frequency));
    CPPUNIT_ASSERT_EQUAL(7, frequency);

    bool glyph = false;
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisGlyph, glyph) && glyph);
  }

  void DeriveRegVisFieldOfView_CoversReference()
  {
    mitk::Vector3D cells;
    mitk::FillVector3D(cells, 10.0, 20.0, 5.0);
    mitk::Vector3D spacing;
    mitk::FillVector3D(spacing, 2.0, 0.5, 3.0);
    const auto geometry = CreateGeometry(cells, spacing);

    const auto fov = mitk::DeriveRegVisFieldOfView(geometry);

    mitk::Vector3D expectedSize;
    mitk::FillVector3D(expectedSize, 20.0, 10.0, 15.0);
    CPPUNIT_ASSERT(mitk::Equal(expectedSize, fov.m_Size));
    CPPUNIT_ASSERT(mitk::Equal(spacing, fov.m_Spacing));
    CPPUNIT_ASSERT(mitk::Equal(geometry->GetOrigin(), fov.m_Origin));
    CPPUNIT_ASSERT(mitk::MatrixEqualElementWise(geometry->GetIndexToWorldTransform()->GetMatrix(), fov.m_Orientation));
  }

  void DeriveRegVisFieldOfView_CapsGridCells()
  {
    mitk::Vector3D cells;
    mitk::FillVector3D(cells, 100.0, 40.0, 20.0);
    mitk::Vector3D spacing;
    mitk::FillVector3D(spacing, 1.0, 2.0, 1.0);

    const auto fov = mitk::DeriveRegVisFieldOfView(CreateGeometry(cells, spacing));

    mitk::Vector3D expectedSpacing;
    mitk::FillVector3D(expectedSpacing, 5.0, 4.0, 1.0);
    CPPUNIT_ASSERT(mitk::Equal(expectedSpacing, fov.m_Spacing));

    mitk::Vector3D expectedSize;
    mitk::FillVector3D(expectedSize, 100.0, 80.0, 20.0);
    CPPUNIT_ASSERT(mitk::Equal(expectedSize, fov.m_Size));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegVisHelper)
