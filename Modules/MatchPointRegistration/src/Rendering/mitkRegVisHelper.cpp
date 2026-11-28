/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/


//VTK
#include <vtkPolyLine.h>
#include <vtkIdList.h>
#include <vtkCellArray.h>
#include <vtkFloatArray.h>
#include <vtkPointData.h>
#include <vtkWarpVector.h>
#include <vtkCleanPolyData.h>
#include <vtkVectorNorm.h>
#include <vtkGlyph3D.h>
#include <vtkArrowSource.h>

//MITK
#include <mitkColorProperty.h>
#include <mitkProperties.h>

//MITK
#include <mitkRegVisHelper.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkRegVisDirectionProperty.h>
#include <mitkRegVisColorStyleProperty.h>
#include <mitkMAPRegistrationWrapper.h>

//MAP
#include <mapRegistration.h>

#include <cmath>
#include <sstream>
#include <typeinfo>

namespace
{
  const char* const MagnitudeColorKeys[4] = {
    mitk::nodeProp_RegVisColor1Value, mitk::nodeProp_RegVisColor2Value, mitk::nodeProp_RegVisColor3Value, mitk::nodeProp_RegVisColor4Value
  };

  /** The first band has no magnitude property: the mappers always start it at 0 mm. */
  const char* const MagnitudeKeys[4] = {
    nullptr, mitk::nodeProp_RegVisColor2Magnitude, mitk::nodeProp_RegVisColor3Magnitude, mitk::nodeProp_RegVisColor4Magnitude
  };

  const char* const OrientationKeys[3] = {
    mitk::nodeProp_RegVisFOVOrientation1, mitk::nodeProp_RegVisFOVOrientation2, mitk::nodeProp_RegVisFOVOrientation3
  };

  template <typename TProperty>
  const TProperty& GetRequiredProperty(const mitk::DataNode* regNode, const char* key)
  {
    const auto* property = dynamic_cast<const TProperty*>(regNode->GetProperty(key));

    if (nullptr == property)
    {
      mitkThrow() << "The registration node lacks the visualization property " << key << " of type "
        << TProperty::GetStaticNameOfClass() << ".";
    }

    return *property;
  }

  bool IsColor(const mitk::Color& color)
  {
    for (unsigned int i = 0; i < 3; ++i)
    {
      if (!(color[i] >= 0.f && color[i] <= 1.f))
        return false;
    }

    return true;
  }

  bool IsPositive(const mitk::Vector3D& vector)
  {
    for (unsigned int i = 0; i < 3; ++i)
    {
      if (!(vector[i] > 0.0 && std::isfinite(vector[i])))
        return false;
    }

    return true;
  }

  /** The setting as the Registration Visualizer view labels it; the violation messages do not name it. */
  std::string GetRegVisSettingLabel(mitk::RegVisSetting setting)
  {
    switch (setting)
    {
      case mitk::RegVisSetting::Style: return "Style";
      case mitk::RegVisSetting::GridFrequency: return "Grid frequency";
      case mitk::RegVisSetting::StartGridColor: return "Start grid color";
      case mitk::RegVisSetting::UniformColor: return "Uni color";
      case mitk::RegVisSetting::MagnitudeColors: return "Color coding";
      case mitk::RegVisSetting::FieldOfViewSize: return "FOV size";
      case mitk::RegVisSetting::FieldOfViewSpacing: return "FOV spacing";
    }

    return "Setting";
  }

  bool HasOwnPropertyOfType(const mitk::DataNode* regNode, const char* key, const mitk::BaseProperty* property)
  {
    const auto* stored = regNode->GetPropertyList()->GetProperty(key);

    if (nullptr == stored)
      return false;

    const auto& storedProperty = *stored;
    const auto& typedProperty = *property;
    return typeid(storedProperty) == typeid(typedProperty);
  }

  /**
   * DataNode::SetProperty() keeps a stored property of another type, which a node of an old scene
   * can have. Replacing only then keeps the modification time of unchanged properties.
   */
  void SetRegVisProperty(mitk::DataNode* regNode, const char* key, mitk::BaseProperty* property)
  {
    if (HasOwnPropertyOfType(regNode, key, property))
      regNode->SetProperty(key, property);
    else
      regNode->ReplaceProperty(key, property);
  }

  void InitializeRegVisProperty(mitk::DataNode* regNode, const char* key, mitk::BaseProperty* property)
  {
    if (!HasOwnPropertyOfType(regNode, key, property))
      regNode->ReplaceProperty(key, property);
  }

  mitk::Geometry3D::Pointer CreateGridGeometry(const mitk::Point3D& origin, const mitk::Vector3D& size, const mitk::Vector3D& spacing)
  {
    auto grid = mitk::Geometry3D::New();
    mitk::Geometry3D::BoundsArrayType bounds = grid->GetBounds();
    bounds[0] = 0;
    bounds[1] = size[0] / spacing[0];
    bounds[2] = 0;
    bounds[3] = size[1] / spacing[1];
    bounds[4] = 0;
    bounds[5] = size[2] / spacing[2];
    grid->SetBounds(bounds);
    grid->SetSpacing(spacing);
    grid->SetOrigin(origin);
    return grid;
  }
}

namespace mitk
{

  void InitializeRegVisProperties(mitk::DataNode* regNode)
  {
    if (nullptr == regNode)
      mitkThrow() << "Cannot initialize the visualization settings: no registration node.";

    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisGrid, mitk::BoolProperty::New(true));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisGlyph, mitk::BoolProperty::New(false));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisPoints, mitk::BoolProperty::New(false));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisDirection, mitk::RegVisDirectionProperty::New());
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColorStyle, mitk::RegVisColorStyleProperty::New(1));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColorUni, mitk::ColorProperty::New(0.f, 0.5f, 0.f));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisGridFrequence, mitk::IntProperty::New(3));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisGridShowStart, mitk::BoolProperty::New(false));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisGridStartColor, mitk::ColorProperty::New(0.5f, 0.f, 0.f));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisFOVSize, mitk::Vector3DProperty::New(mitk::Vector3D(100.0)));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisFOVSpacing, mitk::Vector3DProperty::New(mitk::Vector3D(5.0)));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor1Value, mitk::ColorProperty::New(0.f, 0.f, 0.5f));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor2Value, mitk::ColorProperty::New(0.f, 0.7f, 0.f));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor2Magnitude, mitk::DoubleProperty::New(1));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor3Value, mitk::ColorProperty::New(1.f, 1.f, 0.f));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor3Magnitude, mitk::DoubleProperty::New(5));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor4Value, mitk::ColorProperty::New(1.f, 0.f, 0.f));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColor4Magnitude, mitk::DoubleProperty::New(15));
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisColorInterpolate, mitk::BoolProperty::New(true));

    mitk::Point3D origin;
    origin.Fill(0.0);
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisFOVOrigin, mitk::Point3dProperty::New(origin));

    mitk::Vector3D axis(0.0);
    axis.SetElement(0, 1.0);
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisFOVOrientation1, mitk::Vector3DProperty::New(axis));
    axis.Fill(0.0);
    axis.SetElement(1, 1.0);
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisFOVOrientation2, mitk::Vector3DProperty::New(axis));
    axis.Fill(0.0);
    axis.SetElement(2, 1.0);
    InitializeRegVisProperty(regNode, mitk::nodeProp_RegVisFOVOrientation3, mitk::Vector3DProperty::New(axis));
  }

  RegVisFieldOfView DeriveRegVisFieldOfView(const mitk::BaseGeometry* reference)
  {
    if (nullptr == reference)
      mitkThrow() << "Cannot derive a field of view: no reference geometry.";

    constexpr mitk::ScalarType maxGridCells = 20;

    const auto spacing = reference->GetSpacing();
    const auto bounds = reference->GetBounds();

    // Point sets and surfaces have their bounds where their data is; only images start at 0.
    mitk::Point3D boundsMinimum;

    for (unsigned int i = 0; i < 3; ++i)
      boundsMinimum[i] = bounds[2 * i];

    RegVisFieldOfView fov;
    fov.m_Origin = reference->GetIndexToWorldTransform()->TransformPoint(boundsMinimum);
    fov.m_Orientation = reference->GetIndexToWorldTransform()->GetMatrix();

    for (unsigned int i = 0; i < 3; ++i)
    {
      const auto cells = bounds[2 * i + 1] - bounds[2 * i];
      fov.m_Size[i] = cells * spacing[i];
      fov.m_Spacing[i] = cells > maxGridCells ? spacing[i] * cells / maxGridCells : spacing[i];
    }

    return fov;
  }

  bool HasRegVisProperties(const mitk::DataNode* regNode)
  {
    // The settings leave out the point style, but the mappers read its property too.
    if (nullptr == regNode || nullptr == dynamic_cast<const mitk::BoolProperty*>(regNode->GetProperty(mitk::nodeProp_RegVisPoints)))
      return false;

    try
    {
      GetRegVisSettings(regNode);
      return true;
    }
    catch (const mitk::Exception&)
    {
      return false;
    }
  }

  bool HasRegVisFieldOfView(const mitk::DataNode* regNode)
  {
    return nullptr != regNode
      && nullptr != dynamic_cast<const mitk::Point3dProperty*>(regNode->GetProperty(mitk::nodeProp_RegVisFOVOrigin))
      && nullptr != dynamic_cast<const mitk::Vector3DProperty*>(regNode->GetProperty(mitk::nodeProp_RegVisFOVSize))
      && nullptr != dynamic_cast<const mitk::Vector3DProperty*>(regNode->GetProperty(mitk::nodeProp_RegVisFOVSpacing));
  }

  RegVisSettings GetRegVisSettings(const mitk::DataNode* regNode)
  {
    if (nullptr == regNode)
      mitkThrow() << "Cannot read the visualization settings: no registration node.";

    RegVisSettings settings;

    // Both are read: the mappers read both properties, whichever style is on.
    const bool grid = GetRequiredProperty<mitk::BoolProperty>(regNode, mitk::nodeProp_RegVisGrid).GetValue();
    const bool glyph = GetRequiredProperty<mitk::BoolProperty>(regNode, mitk::nodeProp_RegVisGlyph).GetValue();

    if (grid)
      settings.m_Style = RegVisStyle::Grid;
    else if (glyph)
      settings.m_Style = RegVisStyle::Glyph;

    settings.m_Direction = 0 == GetRequiredProperty<mitk::RegVisDirectionProperty>(regNode, mitk::nodeProp_RegVisDirection).GetValueAsId()
      ? MappingDirection::Direct
      : MappingDirection::Inverse;
    settings.m_GridFrequency = GetRequiredProperty<mitk::IntProperty>(regNode, mitk::nodeProp_RegVisGridFrequence).GetValue();
    settings.m_ShowStartGrid = GetRequiredProperty<mitk::BoolProperty>(regNode, mitk::nodeProp_RegVisGridShowStart).GetValue();
    settings.m_StartGridColor = GetRequiredProperty<mitk::ColorProperty>(regNode, mitk::nodeProp_RegVisGridStartColor).GetColor();
    settings.m_ColorStyle = 0 == GetRequiredProperty<mitk::RegVisColorStyleProperty>(regNode, mitk::nodeProp_RegVisColorStyle).GetValueAsId()
      ? RegVisColorStyle::Uniform
      : RegVisColorStyle::Magnitude;
    settings.m_UniformColor = GetRequiredProperty<mitk::ColorProperty>(regNode, mitk::nodeProp_RegVisColorUni).GetColor();

    for (std::size_t band = 0; band < settings.m_MagnitudeColors.size(); ++band)
    {
      settings.m_MagnitudeColors[band].m_Magnitude = nullptr != MagnitudeKeys[band]
        ? GetRequiredProperty<mitk::DoubleProperty>(regNode, MagnitudeKeys[band]).GetValue()
        : 0.0;
      settings.m_MagnitudeColors[band].m_Color = GetRequiredProperty<mitk::ColorProperty>(regNode, MagnitudeColorKeys[band]).GetColor();
    }

    settings.m_InterpolateColors = GetRequiredProperty<mitk::BoolProperty>(regNode, mitk::nodeProp_RegVisColorInterpolate).GetValue();

    auto& fov = settings.m_FieldOfView;
    fov.m_Origin = GetRequiredProperty<mitk::Point3dProperty>(regNode, mitk::nodeProp_RegVisFOVOrigin).GetValue();
    fov.m_Size = GetRequiredProperty<mitk::Vector3DProperty>(regNode, mitk::nodeProp_RegVisFOVSize).GetValue();
    fov.m_Spacing = GetRequiredProperty<mitk::Vector3DProperty>(regNode, mitk::nodeProp_RegVisFOVSpacing).GetValue();

    for (unsigned int row = 0; row < 3; ++row)
    {
      const auto& axis = GetRequiredProperty<mitk::Vector3DProperty>(regNode, OrientationKeys[row]).GetValue();
      fov.m_Orientation.GetVnlMatrix().set_row(row, axis.GetVnlVector());
    }

    return settings;
  }

  std::vector<RegVisSettingsViolation> CheckRegVisSettings(const RegVisSettings& settings)
  {
    std::vector<RegVisSettingsViolation> violations;

    if (!settings.m_Style.has_value())
      violations.push_back({ RegVisSetting::Style, "Neither grid nor glyph is chosen." });

    if (settings.m_GridFrequency < 1)
      violations.push_back({ RegVisSetting::GridFrequency, "Must be at least 1." });

    if (!IsColor(settings.m_StartGridColor))
      violations.push_back({ RegVisSetting::StartGridColor, "Color components must be in [0, 1]." });

    if (!IsColor(settings.m_UniformColor))
      violations.push_back({ RegVisSetting::UniformColor, "Color components must be in [0, 1]." });

    const auto& bands = settings.m_MagnitudeColors;

    if (0.0 != bands.front().m_Magnitude)
    {
      violations.push_back({ RegVisSetting::MagnitudeColors, "The first band must start at 0 mm." });
    }
    else
    {
      for (std::size_t band = 1; band < bands.size(); ++band)
      {
        if (!(bands[band].m_Magnitude > bands[band - 1].m_Magnitude && std::isfinite(bands[band].m_Magnitude)))
        {
          violations.push_back({ RegVisSetting::MagnitudeColors, "The magnitudes of the bands must ascend strictly." });
          break;
        }
      }
    }

    for (const auto& band : bands)
    {
      if (!IsColor(band.m_Color))
      {
        violations.push_back({ RegVisSetting::MagnitudeColors, "Color components must be in [0, 1]." });
        break;
      }
    }

    if (!IsPositive(settings.m_FieldOfView.m_Size))
      violations.push_back({ RegVisSetting::FieldOfViewSize, "Must be positive along every axis." });

    if (!IsPositive(settings.m_FieldOfView.m_Spacing))
    {
      violations.push_back({ RegVisSetting::FieldOfViewSpacing, "Must be positive along every axis." });
    }
    else if (IsPositive(settings.m_FieldOfView.m_Size))
    {
      // The 3D mapper maps every point of the grid through the kernel, ceil(size / spacing) + 1 per axis.
      double gridPoints = 1.0;

      for (unsigned int i = 0; i < 3; ++i)
        gridPoints *= std::ceil(settings.m_FieldOfView.m_Size[i] / settings.m_FieldOfView.m_Spacing[i]) + 1.0;

      if (!(gridPoints <= RegVisMaxGridPoints))
      {
        violations.push_back({ RegVisSetting::FieldOfViewSpacing, "Gives more than " + std::to_string(RegVisMaxGridPoints) +
          " grid points; a coarser spacing or a smaller size is needed." });
      }
    }

    return violations;
  }

  void SetRegVisSettings(mitk::DataNode* regNode, const RegVisSettings& settings)
  {
    if (nullptr == regNode)
      mitkThrow() << "Cannot set the visualization settings: no registration node.";

    auto* registration = dynamic_cast<mitk::MAPRegistrationWrapper*>(regNode->GetData());

    if (nullptr == registration)
      mitkThrow() << "Cannot set the visualization settings: the node holds no registration.";

    const auto violations = CheckRegVisSettings(settings);

    if (!violations.empty())
    {
      std::ostringstream message;
      message << "The registration visualization cannot be drawn with these settings:";

      for (const auto& violation : violations)
        message << " " << GetRegVisSettingLabel(violation.m_Setting) << ": " << violation.m_Message;

      mitkThrowException(InvalidRegVisSettingsException) << message.str();
    }

    const auto& fov = settings.m_FieldOfView;
    const auto grid = CreateGridGeometry(fov.m_Origin, fov.m_Size, fov.m_Spacing);

    SetRegVisProperty(regNode, mitk::nodeProp_RegVisGrid, mitk::BoolProperty::New(RegVisStyle::Grid == *settings.m_Style));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisGlyph, mitk::BoolProperty::New(RegVisStyle::Glyph == *settings.m_Style));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisPoints, mitk::BoolProperty::New(false));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisDirection,
      mitk::RegVisDirectionProperty::New(MappingDirection::Direct == settings.m_Direction ? 0 : 1));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisGridFrequence, mitk::IntProperty::New(settings.m_GridFrequency));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisGridShowStart, mitk::BoolProperty::New(settings.m_ShowStartGrid));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisGridStartColor, mitk::ColorProperty::New(settings.m_StartGridColor));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisColorStyle,
      mitk::RegVisColorStyleProperty::New(RegVisColorStyle::Uniform == settings.m_ColorStyle ? 0 : 1));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisColorUni, mitk::ColorProperty::New(settings.m_UniformColor));

    for (std::size_t band = 0; band < settings.m_MagnitudeColors.size(); ++band)
    {
      SetRegVisProperty(regNode, MagnitudeColorKeys[band], mitk::ColorProperty::New(settings.m_MagnitudeColors[band].m_Color));

      if (nullptr != MagnitudeKeys[band])
        SetRegVisProperty(regNode, MagnitudeKeys[band], mitk::DoubleProperty::New(settings.m_MagnitudeColors[band].m_Magnitude));
    }

    SetRegVisProperty(regNode, mitk::nodeProp_RegVisColorInterpolate, mitk::BoolProperty::New(settings.m_InterpolateColors));

    SetRegVisProperty(regNode, mitk::nodeProp_RegVisFOVOrigin, mitk::Point3dProperty::New(fov.m_Origin));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisFOVSize, mitk::Vector3DProperty::New(fov.m_Size));
    SetRegVisProperty(regNode, mitk::nodeProp_RegVisFOVSpacing, mitk::Vector3DProperty::New(fov.m_Spacing));

    for (unsigned int row = 0; row < 3; ++row)
    {
      mitk::Vector3D axis;
      axis.SetVnlVector(fov.m_Orientation.GetVnlMatrix().get_row(row).as_ref());
      SetRegVisProperty(regNode, OrientationKeys[row], mitk::Vector3DProperty::New(axis));
    }

    // A new geometry modifies the registration, and its mappers and evaluations then map again.
    const auto* current = registration->GetGeometry();

    if (nullptr == current || !mitk::Equal(*grid, *current, mitk::eps, false))
      registration->SetGeometry(grid);
  }

  void GetGridGeometryFromNode(const mitk::DataNode* regNode, mitk::Geometry3D::Pointer& gridDesc, unsigned int& gridFrequ)
  {

    int internalFrequ = 1;

    if(!regNode->GetIntProperty(mitk::nodeProp_RegVisGridFrequence,internalFrequ))
    {
      mitkThrow() << "Cannot configure node correctly. Node property "<<mitk::nodeProp_RegVisGridFrequence<<" is not correctly defined.";
    }

    mitk::Vector3DProperty* valueProp = nullptr;
    mitk::Vector3D size;
    mitk::Vector3D spacing;

    if (regNode->GetProperty(valueProp, mitk::nodeProp_RegVisFOVSize))
    {
      size = valueProp->GetValue();
    }
    else
    {
      mitkThrow() << "Cannot configure node correctly. Node property "<<mitk::nodeProp_RegVisFOVSize<<" is not correctly defined.";
    }

    if (regNode->GetProperty(valueProp, mitk::nodeProp_RegVisFOVSpacing))
    {
      spacing = valueProp->GetValue();
    }
    else
    {
      mitkThrow() << "Cannot configure node correctly. Node property "<<mitk::nodeProp_RegVisFOVSpacing<<" is not correctly defined.";
    }

    mitk::Point3dProperty* originProp = nullptr;
    mitk::Point3D origin;
    if (regNode->GetProperty(originProp, mitk::nodeProp_RegVisFOVOrigin))
    {
      origin = originProp->GetValue();
    }
    else
    {
      mitkThrow() << "Cannot configure node correctly. Node property "<<mitk::nodeProp_RegVisFOVOrigin<<" is not correctly defined.";
    }

    gridDesc = CreateGridGeometry(origin, size, spacing);

    gridFrequ = internalFrequ;
  }


  vtkSmartPointer<vtkPolyData> Generate3DDeformationGlyph(const mitk::BaseGeometry* gridDesc, const map::core::RegistrationKernelBase<3,3>* regKernel)
  {
    assert(gridDesc);

    vtkSmartPointer<vtkPoints>  points = vtkSmartPointer<vtkPoints>::New();
    vtkSmartPointer<vtkFloatArray> vectors = vtkSmartPointer<vtkFloatArray>::New();
    vectors->SetNumberOfComponents(3);
    vectors->SetName("DeformationVectors");

    long xExtend = itk::Math::Ceil<long,mitk::ScalarType>(gridDesc->GetExtent(0));
    long yExtend = itk::Math::Ceil<long,mitk::ScalarType>(gridDesc->GetExtent(1));
    long zExtend = itk::Math::Ceil<long,mitk::ScalarType>(gridDesc->GetExtent(2));

    mitk::Geometry3D::BoundsArrayType bounds = gridDesc->GetBounds();

    //Generate Points
    mitk::Point3D pos;
    for (pos[2] = bounds[4] ; pos[2]< bounds[4]+zExtend; ++(pos[2]))
    {
      for (pos[1] = bounds[2]; pos[1]< bounds[2]+yExtend; ++(pos[1]))
      {
        for (pos[0] = bounds[0]; pos[0]< bounds[0]+xExtend; ++(pos[0]))
        {
          mitk::Point3D worldPos;
          gridDesc->IndexToWorld(pos,worldPos);
          points->InsertNextPoint(worldPos[0],worldPos[1],worldPos[2]);

          if(regKernel)
          {
            map::core::RegistrationKernelBase<3,3>::InputPointType regInput(worldPos);
            map::core::RegistrationKernelBase<3,3>::OutputPointType regOutput;

            bool mapped = regKernel->mapPoint(regInput,regOutput);
            mitk::Vector3D vector(regOutput-regInput);
            if (!mapped)
            {
              vector.Fill(0.0);
            }

            vectors->InsertNextTuple(vector.GetDataPointer());
          }
        }
      }
    }

    vtkSmartPointer<vtkPolyData> input = vtkSmartPointer<vtkPolyData>::New();
    vtkSmartPointer<vtkFloatArray> vectorMagnitude;

    input->SetPoints(points);

    if(regKernel)
    {
      input->GetPointData()->SetVectors(vectors);
      input->GetPointData()->SetActiveVectors(vectors->GetName());

      vtkSmartPointer<vtkVectorNorm> norm = vtkSmartPointer<vtkVectorNorm>::New();
      norm->SetInputData(input);
      norm->SetAttributeModeToUsePointData();
      norm->Update();

      vectorMagnitude = vtkFloatArray::SafeDownCast(norm->GetOutput()->GetPointData()->GetScalars());
      vectorMagnitude->SetName("VectorMagnitude");
      input->GetPointData()->SetScalars(vectorMagnitude);
      input->GetPointData()->SetActiveScalars(vectorMagnitude->GetName());
    }

    vtkSmartPointer<vtkGlyph3D> glyphFilter = vtkSmartPointer<vtkGlyph3D>::New();
    glyphFilter->ScalingOn();
    glyphFilter->OrientOn();
    glyphFilter->SetVectorModeToUseVector();
    glyphFilter->SetScaleModeToScaleByVector();
    glyphFilter->SetInputData(input);

    vtkSmartPointer<vtkArrowSource> arrowSource = vtkSmartPointer<vtkArrowSource>::New();
    arrowSource->SetTipLength(0.2);

    glyphFilter->SetSourceConnection(arrowSource->GetOutputPort());

    glyphFilter->Update();

    vtkSmartPointer<vtkPolyData> output = glyphFilter->GetOutput();

    return output;
  }

  vtkSmartPointer<vtkPolyData> MITKMATCHPOINTREGISTRATION_EXPORT Generate3DDeformationGrid( const mitk::BaseGeometry* gridDesc, unsigned int gridFrequence, const map::core::RegistrationKernelBase<3,3>* regKernel /*= nullptr*/ )
  {
    assert(gridDesc);

    if (0 == gridFrequence)
    {
      mitkThrowException(InvalidRegVisSettingsException) << "Cannot generate a deformation grid with grid frequency 0.";
    }

    vtkSmartPointer<vtkPoints>  points = vtkSmartPointer<vtkPoints>::New();
    vtkSmartPointer<vtkFloatArray> vectors = vtkSmartPointer<vtkFloatArray>::New();
    vectors->SetNumberOfComponents(3);
    vectors->SetName("DeformationVectors");

    long xExtend = itk::Math::Ceil<long,mitk::ScalarType>(gridDesc->GetExtent(0))+1;
    long yExtend = itk::Math::Ceil<long,mitk::ScalarType>(gridDesc->GetExtent(1))+1;
    long zExtend = itk::Math::Ceil<long,mitk::ScalarType>(gridDesc->GetExtent(2))+1;
    long zOffset = xExtend*yExtend;

    mitk::Geometry3D::BoundsArrayType bounds = gridDesc->GetBounds();

    //Generate Points
    mitk::Point3D pos;
    for (pos[2] = bounds[4] ; pos[2]< bounds[4]+zExtend; ++(pos[2]))
    {
      for (pos[1] = bounds[2]; pos[1]< bounds[2]+yExtend; ++(pos[1]))
      {
        for (pos[0] = bounds[0]; pos[0]< bounds[0]+xExtend; ++(pos[0]))
        {
          mitk::Point3D worldPos;
          gridDesc->IndexToWorld(pos,worldPos);
          points->InsertNextPoint(worldPos[0],worldPos[1],worldPos[2]);

          if(regKernel)
          {
            map::core::RegistrationKernelBase<3,3>::InputPointType regInput(worldPos);
            map::core::RegistrationKernelBase<3,3>::OutputPointType regOutput;

            bool mapped = regKernel->mapPoint(regInput,regOutput);
            mitk::Vector3D vector(regOutput-regInput);
            if (!mapped)
            {
              vector.Fill(0.0);
            }

            vectors->InsertNextTuple(vector.GetDataPointer());
          }
        }
      }
    }

    vtkSmartPointer<vtkCellArray> gridLinesCell = vtkSmartPointer<vtkCellArray>::New();
    vtkSmartPointer<vtkPolyLine> gridLine = vtkSmartPointer<vtkPolyLine>::New();
    gridLine->GetPointIds()->SetNumberOfIds(2);

    //generate the gridlines between the points
    for (long zPos = 0; zPos< zExtend-1; ++zPos)
    {
      for (long yPos = 0; yPos< yExtend-1; ++yPos)
      {
        for (long xPos = 0; xPos< xExtend-1; ++xPos)
        {
          gridLine->GetPointIds()->SetId(0, xPos+yPos*xExtend+zPos*zOffset);

          if ((yPos%gridFrequence == 0) && (zPos%gridFrequence == 0))
          {
            gridLine->GetPointIds()->SetId(1, (xPos+1)+yPos*xExtend+zPos*zOffset);
            gridLinesCell->InsertNextCell(gridLine);
          }

          if ((xPos%gridFrequence == 0) && (zPos%gridFrequence == 0))
          {
            gridLine->GetPointIds()->SetId(1, xPos+(yPos+1)*xExtend+zPos*zOffset);
            gridLinesCell->InsertNextCell(gridLine);
          }

          if ((xPos%gridFrequence == 0) && (yPos%gridFrequence == 0))
          {
            gridLine->GetPointIds()->SetId(1, xPos+yPos*xExtend+(zPos+1)*zOffset);
            gridLinesCell->InsertNextCell(gridLine);
          }
        }
      }
    }

    vtkSmartPointer<vtkPolyData> grid = vtkSmartPointer<vtkPolyData>::New();
    vtkSmartPointer<vtkFloatArray> vectorMagnitude;

    grid->SetPoints(points);
    grid->SetLines(gridLinesCell);

    if(regKernel)
    {
      grid->GetPointData()->SetVectors(vectors);
      grid->GetPointData()->SetActiveVectors(vectors->GetName());

      vtkSmartPointer<vtkVectorNorm> norm = vtkSmartPointer<vtkVectorNorm>::New();
      norm->SetInputData(grid);
      norm->SetAttributeModeToUsePointData();
      norm->Update();

      vectorMagnitude = vtkFloatArray::SafeDownCast(norm->GetOutput()->GetPointData()->GetScalars());
      vectorMagnitude->SetName("VectorMagnitude");
    }

    vtkSmartPointer<vtkPolyData> input = grid;

    if(regKernel)
    {
      vtkSmartPointer<vtkWarpVector> warp = vtkSmartPointer<vtkWarpVector>::New();

      warp->SetInputData(input);
      warp->SetScaleFactor(1);
      warp->Update();

      input = warp->GetPolyDataOutput();

      input->GetPointData()->SetScalars(vectorMagnitude);
      input->GetPointData()->SetActiveScalars(vectorMagnitude->GetName());
    }

    return input;
  }

  double CountRegVisGridPoints(const mitk::BaseGeometry& gridDesc)
  {
    double points = 1.0;

    for (unsigned int i = 0; i < 3; ++i)
      points *= std::ceil(gridDesc.GetExtent(i)) + 1.0;

    return points;
  }

  bool GridIsOutdated(const mitk::DataNode* regNode, const itk::TimeStamp& reference)
  {

    if (PropertyIsOutdated(regNode,mitk::nodeProp_RegVisGridFrequence,reference))
    {
      return true;
    }

    if (PropertyIsOutdated(regNode,mitk::nodeProp_RegVisFOVSize,reference))
    {
      return true;
    }

    if (PropertyIsOutdated(regNode,mitk::nodeProp_RegVisFOVSpacing,reference))
    {
      return true;
    }

    if (PropertyIsOutdated(regNode,mitk::nodeProp_RegVisFOVOrigin,reference))
    {
      return true;
    }

    if (PropertyIsOutdated(regNode,mitk::nodeProp_RegVisDirection,reference))
    {
      return true;
    }

    return false;
  }

  bool PropertyIsOutdated(const mitk::DataNode* regNode, const std::string& propName, const itk::TimeStamp& reference)
  {
    if (!regNode)
    {
      mitkThrow() << "Cannot check for outdated property. Passed regNode is null.";
    }

    bool result = false;

    mitk::BaseProperty* prop = regNode->GetProperty(propName.c_str());
    if (prop)
    {
      result = reference < prop->GetMTime();
    }
    else
    {
      mitkThrow() << "Cannot check for outdated property. Property not defined in passed regNode. Property name: "<<propName;
    }

    return result;
  }

  const map::core::RegistrationKernelBase<3,3>* GetRelevantRegKernelOfNode(const mitk::DataNode* regNode)
  {
    const map::core::RegistrationKernelBase<3,3>* regKernel = nullptr;

    if (!regNode) return regKernel;

    const mitk::MAPRegistrationWrapper* regWrapper = dynamic_cast<const mitk::MAPRegistrationWrapper*>(regNode->GetData());

    if (!regWrapper) return regKernel;

    const map::core::Registration<3,3>* reg = dynamic_cast<const map::core::Registration<3,3>*>(regWrapper->GetRegistration());

    if (reg)
    {
      mitk::RegVisDirectionProperty* directionProp = nullptr;
      if (regNode->GetProperty(directionProp, mitk::nodeProp_RegVisDirection))
      {
        if (directionProp->GetValueAsId()==0)
        {
          regKernel = &(reg->getDirectMapping());
        }
        else
        {
          regKernel = &(reg->getInverseMapping());
        }
      }
    }
    return regKernel;
  }

}
