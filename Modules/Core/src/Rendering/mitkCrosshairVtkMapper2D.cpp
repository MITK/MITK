/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkCrosshairVtkMapper2D.h>

// mitk includes
#include <mitkAbstractTransformGeometry.h>
#include <mitkCrosshairDisplay.h>
#include <mitkDataNode.h>
#include <mitkProperties.h>

// vtk includes
#include <mitkIPropertyAliases.h>
#include <vtkActor2D.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkLine.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper2D.h>
#include <vtkProperty2D.h>

#include <algorithm>
#include <vector>

namespace
{
  constexpr double ShadowDashLength = 6.0;
  constexpr double ShadowDashSpace = 4.0;
  constexpr double ShadowOpacityFactor = 0.5;

  /** The dashes of the shadow style along 'segment', in display units. */
  std::vector<mitk::CrosshairDisplay::Segment> Dashes(const mitk::CrosshairDisplay::Segment& segment)
  {
    std::vector<mitk::CrosshairDisplay::Segment> dashes;
    const mitk::Vector2D direction = segment.end - segment.start;
    const double length = direction.GetNorm();
    if (length <= 0.0)
    {
      return dashes;
    }
    const mitk::Vector2D unit = direction / length;
    for (double from = 0.0; from < length; from += ShadowDashLength + ShadowDashSpace)
    {
      mitk::CrosshairDisplay::Segment dash;
      dash.start = segment.start + unit * from;
      dash.end = segment.start + unit * std::min(from + ShadowDashLength, length);
      dashes.push_back(dash);
    }
    return dashes;
  }
}

const mitk::CrosshairData* mitk::CrosshairVtkMapper2D::GetInput() const
{
  return static_cast<CrosshairData*>(this->GetDataNode()->GetData());
}

mitk::CrosshairVtkMapper2D::CrosshairVtkMapper2D()
  : defaultGapSize(32)
{
}

mitk::CrosshairVtkMapper2D::~CrosshairVtkMapper2D()
{
}

void mitk::CrosshairVtkMapper2D::Update(mitk::BaseRenderer* renderer)
{
  const auto* node = this->GetDataNode();
  if (nullptr == node)
  {
    return;
  }

  bool visible = true;
  node->GetVisibility(visible, renderer, "visible");
  if (!visible)
  {
    // Do not render crosshair for base renderer, if the
    // crosshair data node is not visible in that base renderer.
    return;
  }

  const auto* data = static_cast<mitk::CrosshairData*>(node->GetData());
  if (nullptr == data)
  {
    // Do not render crosshair for base renderer, if the
    // base data node is no crosshair data.
    return;
  }

  this->GenerateDataForRenderer(renderer);
}

vtkProp* mitk::CrosshairVtkMapper2D::GetVtkProp(BaseRenderer* renderer)
{
  LocalStorage* ls = m_LSH.GetLocalStorage(renderer);
  return ls->m_CrosshairAssembly;
}

void mitk::CrosshairVtkMapper2D::SetDefaultProperties(DataNode* node,
                                                      BaseRenderer* renderer,
                                                      bool overwrite)
{
  CoreServicePointer<IPropertyAliases> aliases(CoreServices::GetPropertyAliases());
  node->AddProperty("Line width", FloatProperty::New(1), renderer, overwrite);
  aliases->AddAlias("Line width", "Crosshair.Line Width", "CrosshairData");
  node->AddProperty("Crosshair.Gap Size", IntProperty::New(32), renderer, overwrite);

  Superclass::SetDefaultProperties(node, renderer, overwrite);
}

void mitk::CrosshairVtkMapper2D::GenerateDataForRenderer(BaseRenderer* renderer)
{
  LocalStorage* ls = m_LSH.GetLocalStorage(renderer);
  ls->UpdateGenerateDataTime();

  this->CreateVtkCrosshair(renderer);

  this->ApplyAllProperties(renderer);
}

void mitk::CrosshairVtkMapper2D::CreateVtkCrosshair(BaseRenderer* renderer)
{
  LocalStorage* ls = m_LSH.GetLocalStorage(renderer);
  ls->m_CrosshairActor->SetVisibility(0);

  int gapSize = defaultGapSize;
  this->GetDataNode()->GetPropertyValue("Crosshair.Gap Size", gapSize, nullptr);

  const auto layout = CrosshairDisplay::ComputeLayout(this->GetInput()->GetPosition(), renderer, gapSize);
  ls->m_ShadowStyle = CrosshairDisplay::Style::Shadow == layout.style;
  if (CrosshairDisplay::Style::None == layout.style || layout.segments.empty())
  {
    return;
  }

  vtkSmartPointer<vtkCellArray> lines = vtkSmartPointer<vtkCellArray>::New();
  vtkSmartPointer<vtkPoints> points = vtkSmartPointer<vtkPoints>::New();
  vtkSmartPointer<vtkPolyData> linesPolyData = vtkSmartPointer<vtkPolyData>::New();

  // The layout is in display coordinates, the actor draws world coordinates. Dashes are cut in
  // display units, so they keep their length under zoom.
  for (const auto& segment : layout.segments)
  {
    for (const auto& piece : ls->m_ShadowStyle ? Dashes(segment) : std::vector<CrosshairDisplay::Segment>{ segment })
    {
      Point3D worldStart;
      Point3D worldEnd;
      renderer->DisplayToWorld(piece.start, worldStart);
      renderer->DisplayToWorld(piece.end, worldEnd);
      this->DrawLine(worldStart, worldEnd, lines, points);
    }
  }

  // set vtk data with the created points and lines
  linesPolyData->SetPoints(points);
  linesPolyData->SetLines(lines);
  ls->m_Mapper->SetInputData(linesPolyData);
  ls->m_CrosshairActor->SetMapper(ls->m_Mapper);
  ls->m_CrosshairActor->SetVisibility(1);
}

void mitk::CrosshairVtkMapper2D::DrawLine(Point3D p0, Point3D p1, vtkCellArray* lines, vtkPoints* points)
{
  vtkIdType pidStart = points->InsertNextPoint(p0[0], p0[1], p0[2]);
  vtkIdType pidEnd = points->InsertNextPoint(p1[0], p1[1], p1[2]);

  vtkSmartPointer<vtkLine> lineVtk = vtkSmartPointer<vtkLine>::New();
  lineVtk->GetPointIds()->SetId(0, pidStart);
  lineVtk->GetPointIds()->SetId(1, pidEnd);

  lines->InsertNextCell(lineVtk);
}

void mitk::CrosshairVtkMapper2D::ApplyAllProperties(BaseRenderer* renderer)
{
  LocalStorage* ls = m_LSH.GetLocalStorage(renderer);
  ApplyColorAndOpacityProperties2D(renderer, ls->m_CrosshairActor);

  float thickness = 1.0f;
  this->GetDataNode()->GetFloatProperty("Line width", thickness, renderer);
  ls->m_CrosshairActor->GetProperty()->SetLineWidth(thickness);
}

void mitk::CrosshairVtkMapper2D::ApplyColorAndOpacityProperties2D(BaseRenderer* renderer, vtkActor2D* actor)
{
  float rgba[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
  DataNode* node = GetDataNode();

  // check for color prop and use it for rendering if it exists
  node->GetColor(rgba, renderer, "color");
  // check for opacity prop and use it for rendering if it exists
  node->GetOpacity(rgba[3], renderer, "opacity");

  double drgba[4] = { rgba[0], rgba[1], rgba[2], rgba[3] };
  if (m_LSH.GetLocalStorage(renderer)->m_ShadowStyle)
  {
    drgba[3] *= ShadowOpacityFactor;
  }
  actor->GetProperty()->SetColor(drgba);
  actor->GetProperty()->SetOpacity(drgba[3]);
}

mitk::CrosshairVtkMapper2D::LocalStorage::LocalStorage()
{
  m_CrosshairAssembly = vtkSmartPointer<vtkPropAssembly>::New();
  m_CrosshairActor = vtkSmartPointer<vtkActor2D>::New();
  m_Mapper = vtkSmartPointer<vtkPolyDataMapper2D>::New();

  m_CrosshairActor->SetMapper(m_Mapper);
  m_CrosshairActor->SetVisibility(0);
  m_CrosshairAssembly->AddPart(m_CrosshairActor);

  vtkCoordinate *tcoord = vtkCoordinate::New();
  tcoord->SetCoordinateSystemToWorld();
  m_Mapper->SetTransformCoordinate(tcoord);
  tcoord->Delete();
}

mitk::CrosshairVtkMapper2D::LocalStorage::~LocalStorage()
{
}
