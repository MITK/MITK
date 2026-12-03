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
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkPointSet.h>
#include <mitkProperties.h>
#include <mitkRegVisColorStyleProperty.h>
#include <mitkRegVisDirectionProperty.h>
#include <mitkRegVisHelper.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkStringProperty.h>

#include <algorithm>

class mitkRegVisHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegVisHelperTestSuite);
  MITK_TEST(InitializeRegVisProperties_Defaults);
  MITK_TEST(InitializeRegVisProperties_KeepsExistingValues);
  MITK_TEST(InitializeRegVisProperties_ThrowsWithoutNode);
  MITK_TEST(InitializeRegVisProperties_ReplacesMistypedProperty);
  MITK_TEST(InitializeRegVisProperties_KeepsSettingsOfClonedProperties);
  MITK_TEST(DeriveRegVisFieldOfView_CoversReference);
  MITK_TEST(DeriveRegVisFieldOfView_CapsGridCells);
  MITK_TEST(DeriveRegVisFieldOfView_CoversBoundsNotAtZero);
  MITK_TEST(DeriveRegVisFieldOfView_SinglePointHasPositiveSize);
  MITK_TEST(DeriveRegVisFieldOfView_ThrowsWithoutGeometry);
  MITK_TEST(HasRegVisProperties_OnlyAfterInitialization);
  MITK_TEST(HasRegVisProperties_FalseWithoutPointStyle);
  MITK_TEST(HasRegVisProperties_FalseWithoutGlyphStyle);
  MITK_TEST(HasRegVisFieldOfView_OnlyWithTypedFieldOfView);
  MITK_TEST(GetRegVisSettings_ReadsDefaults);
  MITK_TEST(GetRegVisSettings_ThrowsWithoutProperties);
  MITK_TEST(GetRegVisSettings_StyleFromGridAndGlyph);
  MITK_TEST(SetRegVisSettings_RoundTrip);
  MITK_TEST(SetRegVisSettings_RefusesAndLeavesNodeUnchanged);
  MITK_TEST(SetRegVisSettings_RefusalNamesTheSettings);
  MITK_TEST(SetRegVisSettings_SetsGridAsRegistrationGeometry);
  MITK_TEST(SetRegVisSettings_ThrowsWithoutRegistration);
  MITK_TEST(SetRegVisSettings_ReplacesMistypedGridProperty);
  MITK_TEST(SetRegVisSettings_ReplacesMistypedColorProperty);
  MITK_TEST(SetRegVisSettings_ModifiesRegistrationOnlyForGridChange);
  MITK_TEST(CheckRegVisSettings_AcceptsDefaults);
  MITK_TEST(CheckRegVisSettings_AcceptsFlatAndFineFields);
  MITK_TEST(CheckRegVisSettings_RefusesEachRule);
  MITK_TEST(Generate3DDeformationGrid_ThrowsForFrequencyZero);
  CPPUNIT_TEST_SUITE_END();

  static mitk::DataNode::Pointer CreateInitializedNode()
  {
    auto node = mitk::DataNode::New();
    mitk::InitializeRegVisProperties(node);
    return node;
  }

  /** A registration node as the visualization is set on: an identity registration that has no geometry yet. */
  static mitk::DataNode::Pointer CreateRegistrationNode()
  {
    auto node = CreateInitializedNode();
    node->SetData(mitk::GenerateIdentityRegistration3D());
    return node;
  }

  static unsigned int CountRegistrationTimeSteps(const mitk::DataNode* node)
  {
    return node->GetData()->GetTimeGeometry()->CountTimeSteps();
  }

  static bool HasViolation(const mitk::RegVisSettings& settings, mitk::RegVisSetting setting)
  {
    const auto violations = mitk::CheckRegVisSettings(settings);
    return std::any_of(violations.begin(), violations.end(),
      [setting](const mitk::RegVisSettingsViolation& violation) { return setting == violation.m_Setting; });
  }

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

  void InitializeRegVisProperties_ThrowsWithoutNode()
  {
    CPPUNIT_ASSERT_THROW(mitk::InitializeRegVisProperties(nullptr), mitk::Exception);
  }

  void InitializeRegVisProperties_ReplacesMistypedProperty()
  {
    auto node = mitk::DataNode::New();
    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, 7);
    node->SetBoolProperty(mitk::nodeProp_RegVisGlyph, true);
    node->SetProperty(mitk::nodeProp_RegVisColorUni, mitk::StringProperty::New("green"));

    mitk::InitializeRegVisProperties(node);

    CPPUNIT_ASSERT_MESSAGE("The node has all visualization settings", mitk::HasRegVisProperties(node));
    CPPUNIT_ASSERT_MESSAGE("The mistyped color has its default", MakeColor(0.f, 0.5f, 0.f) == GetColor(node, mitk::nodeProp_RegVisColorUni));

    int frequency = 0;
    CPPUNIT_ASSERT(node->GetIntProperty(mitk::nodeProp_RegVisGridFrequence, frequency));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Readable values are kept", 7, frequency);

    bool glyph = false;
    CPPUNIT_ASSERT_MESSAGE("Readable values are kept", node->GetBoolProperty(mitk::nodeProp_RegVisGlyph, glyph) && glyph);
  }

  void InitializeRegVisProperties_KeepsSettingsOfClonedProperties()
  {
    auto node = CreateRegistrationNode();
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_Style = mitk::RegVisStyle::Glyph;
    settings.m_Direction = mitk::MappingDirection::Direct;
    settings.m_ColorStyle = mitk::RegVisColorStyle::Uniform;
    mitk::SetRegVisSettings(node, settings);

    auto copy = mitk::DataNode::New();
    copy->ConcatenatePropertyList(node->GetPropertyList()->Clone());
    mitk::InitializeRegVisProperties(copy);

    const auto copied = mitk::GetRegVisSettings(copy);
    CPPUNIT_ASSERT(copied.m_Style.has_value() && mitk::RegVisStyle::Glyph == *copied.m_Style);
    CPPUNIT_ASSERT_MESSAGE("The direction is kept", mitk::MappingDirection::Direct == copied.m_Direction);
    CPPUNIT_ASSERT_MESSAGE("The color style is kept", mitk::RegVisColorStyle::Uniform == copied.m_ColorStyle);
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

  void DeriveRegVisFieldOfView_CoversBoundsNotAtZero()
  {
    // Unlike the bounds of an image, those of a point set start at its points, not at index 0.
    mitk::Point3D points[2];
    mitk::FillVector3D(points[0], 100.0, -50.0, 10.0);
    mitk::FillVector3D(points[1], 200.0, -30.0, 20.0);

    auto pointSet = mitk::PointSet::New();
    pointSet->InsertPoint(points[0]);
    pointSet->InsertPoint(points[1]);

    const auto fov = mitk::DeriveRegVisFieldOfView(pointSet->GetUpdatedGeometry());

    for (const auto& point : points)
    {
      for (unsigned int i = 0; i < 3; ++i)
      {
        CPPUNIT_ASSERT(point[i] >= fov.m_Origin[i] - mitk::eps);
        CPPUNIT_ASSERT(point[i] <= fov.m_Origin[i] + fov.m_Size[i] + mitk::eps);
      }
    }
  }

  void DeriveRegVisFieldOfView_SinglePointHasPositiveSize()
  {
    // The updated geometry of a point set extends at least 1 mm along every axis, so that a
    // single landmark gives a field of view that can be drawn. Away from the origin: Core does not
    // update the bounds of a point set whose points all lie at index (0, 0, 0).
    mitk::Point3D point;
    mitk::FillVector3D(point, 100.0, -50.0, 10.0);

    auto pointSet = mitk::PointSet::New();
    pointSet->InsertPoint(point);

    const auto fov = mitk::DeriveRegVisFieldOfView(pointSet->GetUpdatedGeometry());

    mitk::Vector3D expectedSize;
    mitk::FillVector3D(expectedSize, 1.0, 1.0, 1.0);
    CPPUNIT_ASSERT(mitk::Equal(expectedSize, fov.m_Size));

    for (unsigned int i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT(point[i] >= fov.m_Origin[i] - mitk::eps);
      CPPUNIT_ASSERT(point[i] <= fov.m_Origin[i] + fov.m_Size[i] + mitk::eps);
    }

    auto settings = mitk::GetRegVisSettings(CreateInitializedNode());
    settings.m_FieldOfView = fov;
    CPPUNIT_ASSERT(mitk::CheckRegVisSettings(settings).empty());
  }

  void DeriveRegVisFieldOfView_ThrowsWithoutGeometry()
  {
    auto registration = mitk::GenerateIdentityRegistration3D();
    const auto* geometry = registration->GetUpdatedGeometry();
    CPPUNIT_ASSERT_MESSAGE("Fixture: data without a time step has no geometry", nullptr == geometry);

    CPPUNIT_ASSERT_THROW(mitk::DeriveRegVisFieldOfView(geometry), mitk::Exception);
  }

  void HasRegVisProperties_OnlyAfterInitialization()
  {
    auto node = mitk::DataNode::New();
    CPPUNIT_ASSERT(!mitk::HasRegVisProperties(node));
    CPPUNIT_ASSERT(!mitk::HasRegVisProperties(nullptr));

    mitk::InitializeRegVisProperties(node);
    CPPUNIT_ASSERT(mitk::HasRegVisProperties(node));
  }

  void HasRegVisProperties_FalseWithoutPointStyle()
  {
    auto node = CreateInitializedNode();
    node->GetPropertyList()->DeleteProperty(mitk::nodeProp_RegVisPoints);

    CPPUNIT_ASSERT(!mitk::HasRegVisProperties(node));
    // The settings leave out the point style, so they can still be read.
    CPPUNIT_ASSERT_NO_THROW(mitk::GetRegVisSettings(node));
  }

  void HasRegVisProperties_FalseWithoutGlyphStyle()
  {
    // With the grid on, the glyph property does not decide the style, but the mappers read it.
    auto node = CreateInitializedNode();
    node->GetPropertyList()->DeleteProperty(mitk::nodeProp_RegVisGlyph);

    CPPUNIT_ASSERT(!mitk::HasRegVisProperties(node));
    CPPUNIT_ASSERT_THROW(mitk::GetRegVisSettings(node), mitk::Exception);
  }

  void HasRegVisFieldOfView_OnlyWithTypedFieldOfView()
  {
    CPPUNIT_ASSERT(!mitk::HasRegVisFieldOfView(nullptr));
    CPPUNIT_ASSERT(!mitk::HasRegVisFieldOfView(mitk::DataNode::New()));

    auto node = CreateInitializedNode();
    CPPUNIT_ASSERT(mitk::HasRegVisFieldOfView(node));

    node->GetPropertyList()->DeleteProperty(mitk::nodeProp_RegVisColorUni);
    CPPUNIT_ASSERT_MESSAGE("Settings outside the field of view do not count",
      !mitk::HasRegVisProperties(node) && mitk::HasRegVisFieldOfView(node));

    node->ReplaceProperty(mitk::nodeProp_RegVisFOVSpacing, mitk::StringProperty::New("5"));
    CPPUNIT_ASSERT_MESSAGE("A mistyped spacing is no field of view", !mitk::HasRegVisFieldOfView(node));
  }

  void GetRegVisSettings_ReadsDefaults()
  {
    const auto settings = mitk::GetRegVisSettings(CreateInitializedNode());

    CPPUNIT_ASSERT(settings.m_Style.has_value() && mitk::RegVisStyle::Grid == *settings.m_Style);
    CPPUNIT_ASSERT(mitk::MappingDirection::Inverse == settings.m_Direction);
    CPPUNIT_ASSERT_EQUAL(3, settings.m_GridFrequency);
    CPPUNIT_ASSERT(!settings.m_ShowStartGrid);
    CPPUNIT_ASSERT(MakeColor(0.5f, 0.f, 0.f) == settings.m_StartGridColor);
    CPPUNIT_ASSERT(mitk::RegVisColorStyle::Magnitude == settings.m_ColorStyle);
    CPPUNIT_ASSERT(MakeColor(0.f, 0.5f, 0.f) == settings.m_UniformColor);
    CPPUNIT_ASSERT(settings.m_InterpolateColors);

    const double magnitudes[4] = { 0.0, 1.0, 5.0, 15.0 };
    const mitk::Color colors[4] = {
      MakeColor(0.f, 0.f, 0.5f), MakeColor(0.f, 0.7f, 0.f), MakeColor(1.f, 1.f, 0.f), MakeColor(1.f, 0.f, 0.f)
    };

    for (std::size_t band = 0; band < 4; ++band)
    {
      CPPUNIT_ASSERT_EQUAL(magnitudes[band], settings.m_MagnitudeColors[band].m_Magnitude);
      CPPUNIT_ASSERT(colors[band] == settings.m_MagnitudeColors[band].m_Color);
    }

    mitk::Point3D worldOrigin;
    worldOrigin.Fill(0.0);
    CPPUNIT_ASSERT(mitk::Equal(worldOrigin, settings.m_FieldOfView.m_Origin));
    CPPUNIT_ASSERT(mitk::Equal(mitk::Vector3D(100.0), settings.m_FieldOfView.m_Size));
    CPPUNIT_ASSERT(mitk::Equal(mitk::Vector3D(5.0), settings.m_FieldOfView.m_Spacing));

    mitk::AffineTransform3D::MatrixType identity;
    identity.SetIdentity();
    CPPUNIT_ASSERT(mitk::MatrixEqualElementWise(identity, settings.m_FieldOfView.m_Orientation));
  }

  void GetRegVisSettings_ThrowsWithoutProperties()
  {
    CPPUNIT_ASSERT_THROW(mitk::GetRegVisSettings(mitk::DataNode::New()), mitk::Exception);

    auto node = CreateInitializedNode();
    node->GetPropertyList()->DeleteProperty(mitk::nodeProp_RegVisColor3Magnitude);
    CPPUNIT_ASSERT_THROW(mitk::GetRegVisSettings(node), mitk::Exception);
  }

  void GetRegVisSettings_StyleFromGridAndGlyph()
  {
    auto node = CreateInitializedNode();

    node->SetBoolProperty(mitk::nodeProp_RegVisGrid, false);
    node->SetBoolProperty(mitk::nodeProp_RegVisGlyph, true);
    auto settings = mitk::GetRegVisSettings(node);
    CPPUNIT_ASSERT(settings.m_Style.has_value() && mitk::RegVisStyle::Glyph == *settings.m_Style);

    // The mappers draw the grid if both are on.
    node->SetBoolProperty(mitk::nodeProp_RegVisGrid, true);
    settings = mitk::GetRegVisSettings(node);
    CPPUNIT_ASSERT(settings.m_Style.has_value() && mitk::RegVisStyle::Grid == *settings.m_Style);

    node->SetBoolProperty(mitk::nodeProp_RegVisGrid, false);
    node->SetBoolProperty(mitk::nodeProp_RegVisGlyph, false);
    settings = mitk::GetRegVisSettings(node);
    CPPUNIT_ASSERT(!settings.m_Style.has_value());
  }

  void SetRegVisSettings_RoundTrip()
  {
    auto node = CreateRegistrationNode();
    node->SetBoolProperty(mitk::nodeProp_RegVisPoints, true);

    auto settings = mitk::GetRegVisSettings(node);
    settings.m_Style = mitk::RegVisStyle::Glyph;
    settings.m_Direction = mitk::MappingDirection::Direct;
    settings.m_GridFrequency = 7;
    settings.m_ShowStartGrid = true;
    settings.m_StartGridColor = MakeColor(0.1f, 0.2f, 0.3f);
    settings.m_ColorStyle = mitk::RegVisColorStyle::Uniform;
    settings.m_UniformColor = MakeColor(0.4f, 0.5f, 0.6f);
    settings.m_MagnitudeColors = { {
      { 0.0, MakeColor(0.f, 0.f, 1.f) }, { 2.0, MakeColor(0.f, 1.f, 0.f) },
      { 4.0, MakeColor(1.f, 1.f, 0.f) }, { 8.0, MakeColor(1.f, 0.f, 1.f) }
    } };
    settings.m_InterpolateColors = false;
    mitk::FillVector3D(settings.m_FieldOfView.m_Origin, -10.0, 20.0, 30.0);
    mitk::FillVector3D(settings.m_FieldOfView.m_Size, 50.0, 60.0, 70.0);
    mitk::FillVector3D(settings.m_FieldOfView.m_Spacing, 2.0, 3.0, 4.0);
    settings.m_FieldOfView.m_Orientation.Fill(0.0);
    settings.m_FieldOfView.m_Orientation[0][1] = 1.0;
    settings.m_FieldOfView.m_Orientation[1][0] = 1.0;
    settings.m_FieldOfView.m_Orientation[2][2] = 1.0;

    mitk::SetRegVisSettings(node, settings);
    const auto read = mitk::GetRegVisSettings(node);

    CPPUNIT_ASSERT(read.m_Style.has_value() && mitk::RegVisStyle::Glyph == *read.m_Style);
    bool flag = true;
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisGrid, flag) && !flag);
    CPPUNIT_ASSERT(node->GetBoolProperty(mitk::nodeProp_RegVisPoints, flag) && !flag);
    CPPUNIT_ASSERT(mitk::MappingDirection::Direct == read.m_Direction);
    CPPUNIT_ASSERT_EQUAL(7, read.m_GridFrequency);
    CPPUNIT_ASSERT(read.m_ShowStartGrid);
    CPPUNIT_ASSERT(settings.m_StartGridColor == read.m_StartGridColor);
    CPPUNIT_ASSERT(mitk::RegVisColorStyle::Uniform == read.m_ColorStyle);
    CPPUNIT_ASSERT(settings.m_UniformColor == read.m_UniformColor);

    for (std::size_t band = 0; band < 4; ++band)
    {
      CPPUNIT_ASSERT_EQUAL(settings.m_MagnitudeColors[band].m_Magnitude, read.m_MagnitudeColors[band].m_Magnitude);
      CPPUNIT_ASSERT(settings.m_MagnitudeColors[band].m_Color == read.m_MagnitudeColors[band].m_Color);
    }

    CPPUNIT_ASSERT(!read.m_InterpolateColors);
    CPPUNIT_ASSERT(mitk::Equal(settings.m_FieldOfView.m_Origin, read.m_FieldOfView.m_Origin));
    CPPUNIT_ASSERT(mitk::Equal(settings.m_FieldOfView.m_Size, read.m_FieldOfView.m_Size));
    CPPUNIT_ASSERT(mitk::Equal(settings.m_FieldOfView.m_Spacing, read.m_FieldOfView.m_Spacing));
    CPPUNIT_ASSERT(mitk::MatrixEqualElementWise(settings.m_FieldOfView.m_Orientation, read.m_FieldOfView.m_Orientation));

    mitk::Geometry3D::Pointer grid;
    unsigned int frequency = 0;
    mitk::GetGridGeometryFromNode(node, grid, frequency);
    CPPUNIT_ASSERT_EQUAL(7u, frequency);
    CPPUNIT_ASSERT(mitk::Equal(settings.m_FieldOfView.m_Origin, grid->GetOrigin()));
  }

  void SetRegVisSettings_RefusesAndLeavesNodeUnchanged()
  {
    auto node = CreateRegistrationNode();
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_ShowStartGrid = true;
    settings.m_GridFrequency = 0;

    CPPUNIT_ASSERT_THROW(mitk::SetRegVisSettings(node, settings), mitk::InvalidRegVisSettingsException);

    const auto read = mitk::GetRegVisSettings(node);
    CPPUNIT_ASSERT_EQUAL(3, read.m_GridFrequency);
    CPPUNIT_ASSERT(!read.m_ShowStartGrid);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A refused setting leaves the registration undrawn", 0u, CountRegistrationTimeSteps(node));
  }

  void SetRegVisSettings_RefusalNamesTheSettings()
  {
    auto node = CreateRegistrationNode();
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_GridFrequency = 0;
    mitk::FillVector3D(settings.m_FieldOfView.m_Size, 100.0, 100.0, 100.0);
    mitk::FillVector3D(settings.m_FieldOfView.m_Spacing, 0.5, 0.5, 0.5);

    std::string message;

    try
    {
      mitk::SetRegVisSettings(node, settings);
    }
    catch (const mitk::InvalidRegVisSettingsException& e)
    {
      message = e.GetDescription();
    }

    CPPUNIT_ASSERT_MESSAGE("The settings are refused", !message.empty());
    CPPUNIT_ASSERT_MESSAGE("The message names the grid frequency: " + message,
                           std::string::npos != message.find("Grid frequency: Must be at least 1."));
    CPPUNIT_ASSERT_MESSAGE("The message names the FOV spacing: " + message,
                           std::string::npos != message.find("FOV spacing: Gives more than"));
  }

  void SetRegVisSettings_SetsGridAsRegistrationGeometry()
  {
    auto node = CreateRegistrationNode();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: a registration without geometry is not drawn", 0u, CountRegistrationTimeSteps(node));

    auto settings = mitk::GetRegVisSettings(node);
    mitk::FillVector3D(settings.m_FieldOfView.m_Origin, -10.0, 20.0, 30.0);
    mitk::FillVector3D(settings.m_FieldOfView.m_Size, 50.0, 60.0, 70.0);
    mitk::FillVector3D(settings.m_FieldOfView.m_Spacing, 2.0, 3.0, 4.0);
    mitk::SetRegVisSettings(node, settings);

    // Checked first: without a time step there is no geometry to compare.
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The registration has the grid as its geometry", 1u, CountRegistrationTimeSteps(node));
    CPPUNIT_ASSERT_MESSAGE("Drawn at every time point", node->GetData()->GetTimeGeometry()->IsValidTimePoint(5000.0));

    mitk::Geometry3D::Pointer grid;
    unsigned int frequency = 0;
    mitk::GetGridGeometryFromNode(node, grid, frequency);
    CPPUNIT_ASSERT(mitk::Equal(*grid, *node->GetData()->GetGeometry(), mitk::eps, true));
  }

  void SetRegVisSettings_ThrowsWithoutRegistration()
  {
    auto node = CreateInitializedNode();
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_GridFrequency = 7;

    CPPUNIT_ASSERT_THROW(mitk::SetRegVisSettings(node, settings), mitk::Exception);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A refused setting changes nothing", 3, mitk::GetRegVisSettings(node).m_GridFrequency);
  }

  void SetRegVisSettings_ReplacesMistypedGridProperty()
  {
    auto node = CreateRegistrationNode();
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_GridFrequency = 7;
    node->ReplaceProperty(mitk::nodeProp_RegVisGridFrequence, mitk::DoubleProperty::New(3.0));
    CPPUNIT_ASSERT_MESSAGE("Fixture: a mistyped property leaves the node uninitialized", !mitk::HasRegVisProperties(node));

    CPPUNIT_ASSERT_NO_THROW(mitk::SetRegVisSettings(node, settings));
    CPPUNIT_ASSERT(mitk::HasRegVisProperties(node));
    CPPUNIT_ASSERT_EQUAL(7, mitk::GetRegVisSettings(node).m_GridFrequency);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The registration has the grid as its geometry", 1u, CountRegistrationTimeSteps(node));
  }

  void SetRegVisSettings_ReplacesMistypedColorProperty()
  {
    auto node = CreateRegistrationNode();
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_UniformColor = MakeColor(0.4f, 0.5f, 0.6f);
    node->ReplaceProperty(mitk::nodeProp_RegVisColorUni, mitk::StringProperty::New("green"));
    CPPUNIT_ASSERT_MESSAGE("Fixture: a mistyped property leaves the node uninitialized", !mitk::HasRegVisProperties(node));

    CPPUNIT_ASSERT_NO_THROW(mitk::SetRegVisSettings(node, settings));
    CPPUNIT_ASSERT(mitk::HasRegVisProperties(node));
    CPPUNIT_ASSERT(settings.m_UniformColor == mitk::GetRegVisSettings(node).m_UniformColor);
  }

  void SetRegVisSettings_ModifiesRegistrationOnlyForGridChange()
  {
    auto node = CreateRegistrationNode();
    auto settings = mitk::GetRegVisSettings(node);
    mitk::SetRegVisSettings(node, settings);
    const auto configured = node->GetData()->GetMTime();
    itk::TimeStamp drawn;
    drawn.Modified();

    // The registration mappers and evaluations map again whenever the registration is modified.
    settings.m_UniformColor = MakeColor(0.4f, 0.5f, 0.6f);
    mitk::SetRegVisSettings(node, settings);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A colour change leaves the registration unmodified", configured, node->GetData()->GetMTime());
    CPPUNIT_ASSERT_MESSAGE("A colour change leaves the grid properties unmodified", !mitk::GridIsOutdated(node, drawn));

    settings.m_FieldOfView.m_Spacing[0] *= 2.0;
    mitk::SetRegVisSettings(node, settings);
    CPPUNIT_ASSERT_MESSAGE("A grid change modifies the registration", configured < node->GetData()->GetMTime());

    mitk::Geometry3D::Pointer grid;
    unsigned int frequency = 0;
    mitk::GetGridGeometryFromNode(node, grid, frequency);
    CPPUNIT_ASSERT(mitk::Equal(*grid, *node->GetData()->GetGeometry(), mitk::eps, true));
  }

  void CheckRegVisSettings_AcceptsDefaults()
  {
    CPPUNIT_ASSERT(mitk::CheckRegVisSettings(mitk::GetRegVisSettings(CreateInitializedNode())).empty());
  }

  void CheckRegVisSettings_AcceptsFlatAndFineFields()
  {
    const auto valid = mitk::GetRegVisSettings(CreateInitializedNode());

    // 100 grid points along each axis, 1'000'000 in total: the most the mappers are allowed to compute.
    auto settings = valid;
    settings.m_FieldOfView.m_Size = mitk::Vector3D(49.5);
    settings.m_FieldOfView.m_Spacing = mitk::Vector3D(0.5);
    CPPUNIT_ASSERT(mitk::CheckRegVisSettings(settings).empty());

    // The limit is on the total, not per axis: 1000 x 499 x 2 points, as an axis thinner than
    // its spacing still has a grid plane on either side.
    settings = valid;
    mitk::FillVector3D(settings.m_FieldOfView.m_Size, 999.0, 498.0, 0.5);
    settings.m_FieldOfView.m_Spacing = mitk::Vector3D(1.0);
    CPPUNIT_ASSERT(mitk::CheckRegVisSettings(settings).empty());
  }

  void CheckRegVisSettings_RefusesEachRule()
  {
    const auto valid = mitk::GetRegVisSettings(CreateInitializedNode());

    auto settings = valid;
    settings.m_Style.reset();
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::Style));

    settings = valid;
    settings.m_GridFrequency = 0;
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::GridFrequency));

    settings = valid;
    settings.m_StartGridColor = MakeColor(0.f, 1.5f, 0.f);
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::StartGridColor));

    settings = valid;
    settings.m_UniformColor = MakeColor(-0.1f, 0.f, 0.f);
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::UniformColor));

    settings = valid;
    settings.m_MagnitudeColors[0].m_Magnitude = 0.5;
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::MagnitudeColors));

    settings = valid;
    settings.m_MagnitudeColors[2].m_Magnitude = settings.m_MagnitudeColors[1].m_Magnitude;
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::MagnitudeColors));

    settings = valid;
    settings.m_MagnitudeColors[3].m_Magnitude = 2.0;
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::MagnitudeColors));

    settings = valid;
    settings.m_MagnitudeColors[1].m_Color = MakeColor(0.f, 0.f, 2.f);
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::MagnitudeColors));

    settings = valid;
    settings.m_FieldOfView.m_Size[1] = 0.0;
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::FieldOfViewSize));

    settings = valid;
    settings.m_FieldOfView.m_Spacing[2] = -1.0;
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::FieldOfViewSpacing));

    settings = valid;
    settings.m_FieldOfView.m_Size = mitk::Vector3D(500.0);
    settings.m_FieldOfView.m_Spacing = mitk::Vector3D(0.5);
    CPPUNIT_ASSERT(HasViolation(settings, mitk::RegVisSetting::FieldOfViewSpacing));
  }

  void Generate3DDeformationGrid_ThrowsForFrequencyZero()
  {
    mitk::Geometry3D::Pointer grid;
    unsigned int frequency = 0;
    mitk::GetGridGeometryFromNode(CreateInitializedNode(), grid, frequency);

    CPPUNIT_ASSERT_THROW(mitk::Generate3DDeformationGrid(grid, 0), mitk::InvalidRegVisSettingsException);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegVisHelper)
