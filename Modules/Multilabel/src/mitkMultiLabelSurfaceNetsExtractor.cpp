/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMultiLabelSurfaceNetsExtractor.h>

#include <mitkBaseGeometry.h>

#include <vtkCellData.h>
#include <vtkImageConstantPad.h>
#include <vtkImageData.h>
#include <vtkMatrix4x4.h>
#include <vtkPartitionedDataSetCollection.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataNormals.h>
#include <vtkSMPTools.h>
#include <vtkSurfaceNets3D.h>
#include <vtkSurfaceNetsAtlas.h>

#include <iterator>
#include <unordered_set>
#include <utility>

namespace
{
  void PrepareInput(vtkImageData* groupImage)
  {
    // The vtkImageData wraps an MITK-owned buffer via SetVoidArray; in-place edits do
    // not bump the wrapper's MTime. Force VTK to treat the data as modified so the
    // pipeline re-executes against the current contents.
    if (auto* scalars = groupImage->GetPointData()->GetScalars())
      scalars->Modified();

    groupImage->Modified();
  }

  // vtkSurfaceNets3D refuses input that is a single sample wide along any axis, yet a
  // segmentation of a 2D reference image is a legitimate 3D image with one slice. The
  // filter already treats the volume border as background, so padding a degenerate
  // axis by one background sample yields the same closed one-voxel slab that a
  // single-slice label inside a full volume produces.
  vtkSmartPointer<vtkImageData> PadDegenerateAxes(vtkImageData* groupImage, double backgroundLabel)
  {
    int extent[6];
    groupImage->GetExtent(extent);

    bool degenerate = false;
    for (int axis = 0; axis < 3; ++axis)
    {
      if (extent[2 * axis] == extent[2 * axis + 1])
      {
        ++extent[2 * axis + 1];
        degenerate = true;
      }
    }

    if (!degenerate)
      return groupImage;

    auto padFilter = vtkSmartPointer<vtkImageConstantPad>::New();
    padFilter->SetInputData(groupImage);
    padFilter->SetOutputWholeExtent(extent);
    padFilter->SetConstant(backgroundLabel);
    padFilter->Update();
    return padFilter->GetOutput();
  }

  // The normals follow the winding of the triangles. Orienting them consistently instead is a
  // serial traversal of the whole mesh, which on a group surface of a hundred million
  // triangles takes well over a minute, the rest a few seconds.
  vtkSmartPointer<vtkPolyData> ComputeNormals(vtkPolyData* mesh)
  {
    auto normalsFilter = vtkSmartPointer<vtkPolyDataNormals>::New();
    normalsFilter->SplittingOn();
    normalsFilter->ConsistencyOff();
    normalsFilter->AutoOrientNormalsOff();
    normalsFilter->ComputePointNormalsOn();
    normalsFilter->ComputeCellNormalsOff();
    normalsFilter->SetFeatureAngle(30.0);
    normalsFilter->SetInputData(mesh);
    normalsFilter->Update();

    return normalsFilter->GetOutput();
  }
}

mitk::MultiLabelSurfaceNetsExtractor::MultiLabelSurfaceNetsExtractor()
  : m_SurfaceNets(vtkSmartPointer<vtkSurfaceNets3D>::New()),
    m_Smoothing(true)
{
  m_SurfaceNets->SetOutputMeshTypeToTriangles();
}

mitk::MultiLabelSurfaceNetsExtractor::~MultiLabelSurfaceNetsExtractor() = default;

void mitk::MultiLabelSurfaceNetsExtractor::SetSmoothing(bool smoothing)
{
  m_Smoothing = smoothing;
}

bool mitk::MultiLabelSurfaceNetsExtractor::GetSmoothing() const
{
  return m_Smoothing;
}

void mitk::MultiLabelSurfaceNetsExtractor::UpdateSurfaceNets(
  vtkImageData* groupImage,
  const std::vector<LabelValueType>& labelValues)
{
  PrepareInput(groupImage);

  const auto input = PadDegenerateAxes(groupImage, m_SurfaceNets->GetBackgroundLabel());

  m_SurfaceNets->SetInputData(input);
  m_SurfaceNets->SetSmoothing(m_Smoothing);
  m_SurfaceNets->SetNumberOfLabels(static_cast<int>(labelValues.size()));
  for (size_t i = 0; i < labelValues.size(); ++i)
    m_SurfaceNets->SetLabel(static_cast<int>(i), static_cast<double>(labelValues[i]));

  // vtkSurfaceNets3D reuses its boundary cache unless its own MTime advanced, but
  // SetLabel and SetInputData only touch the contour values and the input producer.
  // A reused cache skips the "BoundaryLabels" allocation and TransformMeshType then
  // dereferences null in the smoothed path (still the case in VTK 9.7).
  m_SurfaceNets->Modified();
  m_SurfaceNets->Update();
}

vtkSmartPointer<vtkPolyData> mitk::MultiLabelSurfaceNetsExtractor::Extract(
  vtkImageData* groupImage,
  const std::vector<LabelValueType>& labelValues)
{
  if (groupImage == nullptr || labelValues.empty())
    return vtkSmartPointer<vtkPolyData>::New();

  this->UpdateSurfaceNets(groupImage, labelValues);

  return ComputeNormals(m_SurfaceNets->GetOutput());
}

std::map<mitk::MultiLabelSurfaceNetsExtractor::LabelValueType, vtkSmartPointer<vtkPolyData>>
mitk::MultiLabelSurfaceNetsExtractor::ExtractPerLabel(
  vtkImageData* groupImage,
  const std::vector<LabelValueType>& labelValues)
{
  if (groupImage == nullptr || labelValues.empty())
    return {};

  this->UpdateSurfaceNets(groupImage, labelValues);

  // The atlas splits the shared surface net into per-label regions without re-running
  // the extraction, so the smoothing stays consistent across adjacent labels. It winds
  // each region so that its normals point out of the label. All regions come from a
  // single update, as every update allocates scratch buffers the size of the whole net.
  auto atlas = vtkSmartPointer<vtkSurfaceNetsAtlas>::New();
  atlas->SetInputConnection(m_SurfaceNets->GetOutputPort());
  atlas->SetBackgroundLabel(static_cast<vtkIdType>(m_SurfaceNets->GetBackgroundLabel()));
  atlas->SetExtractionModeToAll();
  atlas->SetOutputStyleToAll();
  atlas->GeneratePatchesOff();
  atlas->Update();

  const std::unordered_set<LabelValueType> requested(labelValues.cbegin(), labelValues.cend());
  std::vector<std::pair<LabelValueType, vtkSmartPointer<vtkPolyData>>> regions;

  auto* atlasOutput = atlas->GetOutput();
  for (unsigned int i = 0; i < atlasOutput->GetNumberOfPartitionedDataSets(); ++i)
  {
    if (atlasOutput->GetNumberOfPartitions(i) == 0)
      continue;

    auto* region = vtkPolyData::SafeDownCast(atlasOutput->GetPartitionAsDataObject(i, 0));
    if (region == nullptr || region->GetNumberOfCells() == 0)
      continue;

    const auto label = static_cast<LabelValueType>(region->GetCellData()->GetArray("Label")->GetTuple1(0));
    if (requested.contains(label))
      regions.emplace_back(label, region);
  }

  // Each region is small next to the whole net, so the parallelism is across them.
  vtkSMPTools::For(0, static_cast<vtkIdType>(regions.size()), [&regions](vtkIdType begin, vtkIdType end)
    {
      for (auto i = begin; i < end; ++i)
      {
        auto polyData = ComputeNormals(regions[i].second);

        // Atlas bookkeeping that is not part of this class's output contract. The
        // boundary labels only hold the label itself and its neighbors here, which
        // nothing uses, and a time step remeshed later would lack them.
        polyData->GetCellData()->RemoveArray("Label");
        polyData->GetCellData()->RemoveArray("LID");
        polyData->GetCellData()->RemoveArray("BoundaryLabels");
        polyData->GetFieldData()->RemoveArray("AdjacentLabels");
        polyData->GetFieldData()->RemoveArray("PatchIDs");

        regions[i].second = polyData;
      }
    });

  return { std::make_move_iterator(regions.begin()), std::make_move_iterator(regions.end()) };
}

vtkSmartPointer<vtkMatrix4x4> mitk::MultiLabelSurfaceNetsExtractor::GetImageToWorldMatrix(const BaseGeometry* geometry)
{
  auto matrix = vtkSmartPointer<vtkMatrix4x4>::New();
  matrix->Identity();
  if (geometry == nullptr)
    return matrix;

  // GetVtkMatrix() returns the index-to-world matrix where the rotation columns are
  // pre-scaled by spacing. vtkSurfaceNets3D consumes a vtkImageData whose spacing is
  // already applied (origin (0,0,0), identity direction), so the polydata it emits is
  // in mm-scaled image-local coordinates. Strip the spacing here to leave a pure
  // [direction | origin] transform that maps those coordinates into world space.
  matrix->DeepCopy(geometry->GetVtkMatrix());
  const auto spacing = geometry->GetSpacing();
  for (int i = 0; i < 3; ++i)
  {
    matrix->SetElement(i, 0, matrix->GetElement(i, 0) / spacing[0]);
    matrix->SetElement(i, 1, matrix->GetElement(i, 1) / spacing[1]);
    matrix->SetElement(i, 2, matrix->GetElement(i, 2) / spacing[2]);
  }
  return matrix;
}
