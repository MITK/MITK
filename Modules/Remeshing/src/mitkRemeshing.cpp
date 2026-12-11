/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkRemeshing.h>
#include <mitkExceptionMacro.h>
#include <mitkProgressTask.h>

#include <itkMacro.h>

#include <vtkCellArray.h>
#include <vtkCleanPolyData.h>
#include <vtkFeatureEdges.h>
#include <vtkIdList.h>
#include <vtkIntArray.h>
#include <vtkIsotropicDiscreteRemeshing.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkPolyDataNormals.h>
#include <vtkQuadricTools.h>
#include <vtkSMPTools.h>
#include <vtkSmartPointer.h>
#include <vtkSurface.h>

#include <algorithm>
#include <array>
#include <vector>

namespace
{
  // ACVD runs its connectivity-constrained clustering phase until not a single
  // item changes its cluster anymore. Its last loops move a handful of items
  // each, at the cost of a full loop, and can take most of the clustering time
  // without changing the triangle quality or the distance to the input. The
  // phase ends once a loop moves no more than this fraction of the items.
  constexpr double MinimumMovedItemsRatio = 1e-4;

  /** \brief ACVD's isotropic remeshing, ending its clustering early once it
   * has practically converged or a cancel has been requested.
   */
  class Remesher : public vtkIsotropicDiscreteRemeshing
  {
  public:
    static Remesher* New()
    {
      auto* remesher = new Remesher;
      remesher->InitializeObjectBase();
      return remesher;
    }

    void SetProgressTask(const mitk::ProgressTask* task)
    {
      m_ProgressTask = task;
    }

    bool IsCancelRequested() const
    {
      return nullptr != m_ProgressTask && m_ProgressTask->IsCancelRequested();
    }

  protected:
    Remesher()
      : m_ProgressTask(nullptr),
        m_LoopBudget(this->MaxNumberOfLoops)
    {
    }

    ~Remesher() override = default;

    void Init() override
    {
      // ACVD splits the items into PoolingRatio regions per thread to cluster
      // them in parallel. It counts the regions in its array of cluster sizes,
      // past whose end it writes if there are more regions than clusters, so
      // when few output vertices are asked for, whatever the input size.
      this->NumberOfThreads = std::min(this->NumberOfThreads, std::max(1, this->NumberOfClusters / this->PoolingRatio));
      this->PoolingRatio = std::min(this->PoolingRatio, std::max(1, this->NumberOfClusters / this->NumberOfThreads));

      vtkIsotropicDiscreteRemeshing::Init();
    }

    void MinimizeEnergy() override
    {
      // A manifold output makes ACVD minimize again after each round of
      // topology fixes. ProcessOneLoop() ends a run by exhausting its loop
      // budget, so every run starts with a full one.
      if (!this->IsCancelRequested())
        this->MaxNumberOfLoops = this->NumberOfLoops + m_LoopBudget;

      vtkIsotropicDiscreteRemeshing::MinimizeEnergy();
    }

    int ProcessOneLoop() override
    {
      const int movedItems = vtkIsotropicDiscreteRemeshing::ProcessOneLoop();

      const bool converged = this->ConnexityConstraint &&
        movedItems <= MinimumMovedItemsRatio * this->GetNumberOfItems();

      // Exhausting the loop budget ends the clustering through its own exit,
      // which still reconnects split clusters. Throwing from here instead would
      // leave the clustering half done and leak what ACVD allocated.
      if (converged || this->IsCancelRequested())
        this->MaxNumberOfLoops = this->NumberOfLoops;

      return movedItems;
    }

    // Clustering is ACVD's longest phase, and setting it up takes seconds on
    // a large input; what follows it builds the mesh only for it to be thrown
    // away. Throwing is safe outside the base call only: inside, it would skip
    // the deletion of a timer that ProcessClustering() keeps in a local.
    vtkIntArray* ProcessClustering(vtkIdList* list = nullptr) override
    {
      if (this->IsCancelRequested())
        throw itk::ProcessAborted(__FILE__, __LINE__);

      auto* clustering = vtkIsotropicDiscreteRemeshing::ProcessClustering(list);

      if (this->IsCancelRequested())
        throw itk::ProcessAborted(__FILE__, __LINE__);

      return clustering;
    }

  private:
    const mitk::ProgressTask* m_ProgressTask;
    int m_LoopBudget;
  };

  bool HasPolygons(const mitk::Surface* surface, mitk::TimeStepType t)
  {
    if (t >= surface->GetSizeOfPolyDataSeries())
      return false;

    auto* polyData = surface->GetVtkPolyData(t);
    return polyData != nullptr && polyData->GetNumberOfPolys() != 0;
  }

  struct PolygonPointCounter : public vtkCellArray::DispatchUtilities
  {
    template <class OffsetsT, class ConnectivityT>
    void operator()(OffsetsT*, ConnectivityT* connectivity, std::vector<bool>& isUsed, vtkIdType& numUsed) const
    {
      for (const vtkIdType pointId : GetRange(connectivity))
      {
        if (!isUsed[pointId])
        {
          isUsed[pointId] = true;
          ++numUsed;
        }
      }
    }
  };

  /** \brief The number of points that polygons use, the only points remeshing takes from the input. */
  vtkIdType CountPolygonPoints(vtkPolyData* polyData)
  {
    std::vector<bool> isUsed(polyData->GetNumberOfPoints(), false);
    vtkIdType numUsed = 0;
    polyData->GetPolys()->Dispatch(PolygonPointCounter{}, isUsed, numUsed);
    return numUsed;
  }

  /** \brief The number of triangles ACVD splits the polygons into. */
  double CountTriangles(vtkPolyData* polyData)
  {
    auto* polys = polyData->GetPolys();
    return static_cast<double>(polys->GetNumberOfConnectivityIds() - 2 * polys->GetNumberOfCells());
  }

  /** \brief A copy of the polygons and the points they use. */
  vtkSmartPointer<vtkPolyData> CopyPolygons(vtkPolyData* polyData)
  {
    auto polygons = vtkSmartPointer<vtkPolyData>::New();
    polygons->SetPoints(polyData->GetPoints());
    polygons->SetPolys(polyData->GetPolys());

    auto cleaner = vtkSmartPointer<vtkCleanPolyData>::New();
    cleaner->SetInputData(polygons);
    cleaner->PointMergingOff();
    cleaner->ConvertPolysToLinesOff();
    cleaner->Update();

    return cleaner->GetOutput();
  }

  bool HasBoundaryEdges(vtkPolyData* polyData)
  {
    auto boundaryEdges = vtkSmartPointer<vtkFeatureEdges>::New();
    boundaryEdges->SetInputData(polyData);
    boundaryEdges->BoundaryEdgesOn();
    boundaryEdges->FeatureEdgesOff();
    boundaryEdges->ManifoldEdgesOff();
    boundaryEdges->NonManifoldEdgesOff();
    boundaryEdges->ColoringOff();
    boundaryEdges->Update();

    return boundaryEdges->GetOutput()->GetNumberOfLines() != 0;
  }

  int GetNumVertices(vtkIdType numInputVertices, double density, int minNumVertices)
  {
    return std::max(minNumVertices, static_cast<int>(numInputVertices * density));
  }

  size_t EstimatePeakMemory(double numInputVertices, double numTriangles, double numOutputVertices, int subsampling)
  {
    // ACVD triangulates the input and subdivides it until there are enough
    // vertices to cluster. A subdivision adds a vertex on every edge and splits
    // every triangle into four.
    double numEdges = 1.5 * numTriangles; // Exact for a closed surface
    double numItems = numInputVertices;

    while (numItems < subsampling * numOutputVertices && numEdges > 0.0)
    {
      numItems += numEdges;
      numEdges = 2.0 * numEdges + 3.0 * numTriangles;
      numTriangles *= 4.0;
    }

    // Fitted to the peak memory of 200 remeshings of surfaces with 10k to 4M
    // vertices, on 64-bit Windows. Above 300 MB the estimate was 2% off on
    // average and at most 8% too low.
    constexpr double BytesPerItem = 450.0;
    constexpr double BytesPerInputVertex = 340.0;
    constexpr double BytesPerOutputVertex = 1000.0;

    return static_cast<size_t>(BytesPerItem * numItems +
                               BytesPerInputVertex * numInputVertices +
                               BytesPerOutputVertex * numOutputVertices);
  }

  /** \brief The time steps of the surface that have polygons to remesh. */
  std::vector<mitk::TimeStepType> GetTimeStepsToRemesh(const mitk::Surface* surface)
  {
    if (surface == nullptr)
      mitkThrow() << "Input surface is nullptr!";

    std::vector<mitk::TimeStepType> timeSteps;

    for (mitk::TimeStepType t = 0; t < surface->GetSizeOfPolyDataSeries(); ++t)
    {
      if (HasPolygons(surface, t))
        timeSteps.push_back(t);
    }

    if (timeSteps.empty())
      mitkThrow() << "Input surface has no polygons!";

    return timeSteps;
  }

  void ValidateSurface(const mitk::Surface* surface, mitk::TimeStepType t)
  {
    if (surface == nullptr)
      mitkThrow() << "Input surface is nullptr!";

    if (t >= surface->GetSizeOfPolyDataSeries())
      mitkThrow() << "Input surface doesn't have data at time step " << t << "!";

    auto* polyData = surface->GetVtkPolyData(t);

    if (polyData == nullptr)
      mitkThrow() << "PolyData of input surface at time step " << t << " is nullptr!";

    if (polyData->GetNumberOfPolys() == 0)
      mitkThrow() << "Input surface has no polygons at time step " << t << "!";
  }

  /** \brief Moves every vertex of the remeshed surface to the minimum of the
   * quadric of the input triangles around its cluster.
   */
  void OptimizeVertexPositions(Remesher* remesher, int optimizationLevel)
  {
    vtkIntArray* clustering = remesher->GetClustering();
    vtkSurface* input = remesher->GetInput();
    vtkSurface* output = remesher->GetOutput();
    const vtkIdType numItems = remesher->GetNumberOfItems();
    const int numClusters = remesher->GetNumberOfClusters();

    // Items grouped by cluster, so that every quadric is summed up by a single
    // thread: items of cluster c are clusterItems[clusterBegin[c]] up to
    // clusterItems[clusterBegin[c + 1]].
    std::vector<vtkIdType> clusterBegin(numClusters + 1, 0);
    vtkIdType numUnclusteredItems = 0;

    for (vtkIdType i = 0; i < numItems; ++i)
    {
      const int cluster = clustering->GetValue(i);

      if (cluster >= 0 && cluster < numClusters)
        ++clusterBegin[cluster + 1];
      else
        ++numUnclusteredItems;
    }

    if (numUnclusteredItems != 0)
      MITK_INFO << numUnclusteredItems << " vertices of the input, counted after any subdivision, belong to separate "
                   "pieces too small to get a vertex";

    for (int cluster = 0; cluster < numClusters; ++cluster)
      clusterBegin[cluster + 1] += clusterBegin[cluster];

    std::vector<vtkIdType> clusterItems(clusterBegin.back());
    std::vector<vtkIdType> nextSlot(clusterBegin.begin(), clusterBegin.end() - 1);

    for (vtkIdType i = 0; i < numItems; ++i)
    {
      const int cluster = clustering->GetValue(i);

      if (cluster >= 0 && cluster < numClusters)
        clusterItems[nextSlot[cluster]++] = i;
    }

    std::vector<std::array<double, 3>> points(numClusters);

    vtkSMPTools::For(0, numClusters, [&](vtkIdType begin, vtkIdType end) {
      vtkNew<vtkIdList> faceList;

      for (vtkIdType cluster = begin; cluster < end; ++cluster)
      {
        std::array<double, 9> quadric{};

        for (vtkIdType i = clusterBegin[cluster]; i < clusterBegin[cluster + 1]; ++i)
        {
          input->GetVertexNeighbourFaces(clusterItems[i], faceList);
          const vtkIdType numFaces = faceList->GetNumberOfIds();

          for (vtkIdType j = 0; j < numFaces; ++j)
            vtkQuadricTools::AddTriangleQuadric(quadric.data(), input, faceList->GetId(j), false);
        }

        auto& point = points[cluster];
        output->GetPoint(cluster, point.data());
        vtkQuadricTools::ComputeRepresentativePoint(quadric.data(), point.data(), optimizationLevel);
      }
    });

    for (int cluster = 0; cluster < numClusters; ++cluster)
      output->SetPointCoordinates(cluster, points[cluster].data());
  }
}

mitk::Surface::Pointer mitk::Remesh(const Surface* surface,
                                    TimeStepType t,
                                    int numVertices,
                                    double gradation,
                                    int subsampling,
                                    double edgeSplitting,
                                    int optimizationLevel,
                                    bool forceManifold,
                                    bool boundaryFixing,
                                    ProgressTask* progressTask)
{
  // ACVD polls for a cancel only once it clusters, after subsampling the
  // input, which takes long and much memory for a cancelled time step.
  if (progressTask != nullptr && progressTask->IsCancelRequested())
    throw itk::ProcessAborted(__FILE__, __LINE__);

  ValidateSurface(surface, t);

  // ACVD clusters every point, and a point that no polygon uses forms a
  // cluster of its own, which ends up as a vertex outside the remeshed surface.
  auto surfacePolyData = CopyPolygons(surface->GetVtkPolyData(t));

  auto mesh = vtkSmartPointer<vtkSurface>::New();

  mesh->CreateFromPolyData(surfacePolyData);
  mesh->GetCellData()->Initialize();
  mesh->GetPointData()->Initialize();

  if (numVertices == 0)
    numVertices = surfacePolyData->GetNumberOfPoints();

  if (edgeSplitting != 0.0)
    mesh->SplitLongEdges(edgeSplitting);

  auto remesher = vtkSmartPointer<Remesher>::New();

  remesher->GetMetric()->SetGradation(gradation);
  remesher->SetBoundaryFixing(boundaryFixing);
  remesher->SetForceManifold(forceManifold);
  remesher->SetInput(mesh);
  remesher->SetNumberOfClusters(numVertices);
  remesher->SetSubsamplingThreshold(subsampling);
  remesher->SetProgressTask(progressTask);

  // Converting the input takes seconds on a large surface.
  if (remesher->IsCancelRequested())
    throw itk::ProcessAborted(__FILE__, __LINE__);

  remesher->Remesh();

  if (remesher->IsCancelRequested())
    throw itk::ProcessAborted(__FILE__, __LINE__);

  // Optimization: Minimize distance between input surface and remeshed surface
  if (optimizationLevel != 0)
    OptimizeVertexPositions(remesher, optimizationLevel);

  // A piece that got fewer than three clusters leaves vertices without a triangle.
  const auto remeshedPolyData = CopyPolygons(remesher->GetOutput());

  auto normals = vtkSmartPointer<vtkPolyDataNormals>::New();
  normals->SetInputData(remeshedPolyData);

  // ACVD builds each triangle in the vertex order of an input triangle, so the
  // consistency traversal, which starts each piece from its first triangle,
  // keeps the facing of the input. It also turns the triangles that boundary
  // fixing appends in arbitrary order to match the rest of their piece; a
  // piece of such triangles alone keeps an arbitrary facing. Auto orientation
  // instead turns each piece outward, judged from its leftmost point. That
  // only holds for closed pieces, but there it also corrects input that faces
  // inward or is wound inconsistently.
  normals->SetAutoOrientNormals(!HasBoundaryEdges(remeshedPolyData));
  normals->ComputeCellNormalsOff();
  normals->ComputePointNormalsOn();
  normals->ConsistencyOn();
  normals->FlipNormalsOff();
  normals->NonManifoldTraversalOff();
  normals->SplittingOff();

  normals->Update();

  auto remeshedSurface = Surface::New();
  remeshedSurface->SetVtkPolyData(normals->GetOutput());

  return remeshedSurface;
}

size_t mitk::EstimateRemeshingMemory(const Surface* surface, TimeStepType t, int numVertices, int subsampling)
{
  ValidateSurface(surface, t);

  auto* polyData = surface->GetVtkPolyData(t);
  const auto numInputVertices = static_cast<double>(CountPolygonPoints(polyData));

  const double numOutputVertices = numVertices != 0
    ? numVertices
    : numInputVertices;

  return EstimatePeakMemory(numInputVertices, CountTriangles(polyData), numOutputVertices, subsampling);
}

mitk::RemeshFilter::RemeshFilter()
  : m_Density(1.0),
    m_MinNumVertices(100),
    m_Gradation(0.5),
    m_Subsampling(10),
    m_EdgeSplitting(0.0),
    m_OptimizationLevel(1),
    m_ForceManifold(false),
    m_BoundaryFixing(false),
    m_ProgressTask(nullptr)
{
  Surface::Pointer output = Surface::New();
  this->SetNthOutput(0, output);
}

mitk::RemeshFilter::~RemeshFilter()
{
}

void mitk::RemeshFilter::CreateOutputForInput(unsigned int)
{
}

void mitk::RemeshFilter::SetProgressTask(ProgressTask* task)
{
  m_ProgressTask = task;
}

mitk::ProgressTask* mitk::RemeshFilter::GetProgressTask() const
{
  return m_ProgressTask;
}

size_t mitk::RemeshFilter::EstimateMemory() const
{
  return this->EstimateMemory(std::vector<double>{ m_Density }).front();
}

std::vector<size_t> mitk::RemeshFilter::EstimateMemory(const std::vector<double>& densities) const
{
  const auto* input = dynamic_cast<const Surface*>(this->itk::ProcessObject::GetInput(0));
  const auto timeStepsToRemesh = GetTimeStepsToRemesh(input);

  size_t inputSize = 0;

  for (TimeStepType t = 0; t < input->GetSizeOfPolyDataSeries(); ++t)
  {
    if (auto* polyData = input->GetVtkPolyData(t); polyData != nullptr)
      inputSize += static_cast<size_t>(polyData->GetActualMemorySize()) * 1024;
  }

  struct TimeStep
  {
    vtkIdType NumInputVertices;
    double NumTriangles;
    size_t Size;
  };

  std::vector<TimeStep> timeSteps;

  for (const auto t : timeStepsToRemesh)
  {
    auto* polyData = input->GetVtkPolyData(t);
    timeSteps.push_back({ CountPolygonPoints(polyData),
                          CountTriangles(polyData),
                          static_cast<size_t>(polyData->GetActualMemorySize()) * 1024 });
  }

  std::vector<size_t> estimates;
  estimates.reserve(densities.size());

  for (const auto density : densities)
  {
    size_t peak = 0;
    size_t peakTimeStepSize = 0;

    for (const auto& timeStep : timeSteps)
    {
      const auto numOutputVertices = GetNumVertices(timeStep.NumInputVertices, density, m_MinNumVertices);
      const auto needed = EstimatePeakMemory(static_cast<double>(timeStep.NumInputVertices),
                                             timeStep.NumTriangles,
                                             numOutputVertices,
                                             m_Subsampling);

      if (needed > peak)
      {
        peak = needed;
        peakTimeStepSize = timeStep.Size;
      }
    }

    // The estimate of a time step includes its own copy of the input.
    estimates.push_back(peak + inputSize - peakTimeStepSize);
  }

  return estimates;
}

void mitk::RemeshFilter::GenerateData()
{
  const auto* input = this->GetInput();
  const auto timeStepsToRemesh = GetTimeStepsToRemesh(input);
  const auto timeSteps = input->GetSizeOfPolyDataSeries();

  if (m_ProgressTask != nullptr && timeStepsToRemesh.size() > 1)
    m_ProgressTask->AddStepsToDo(static_cast<unsigned int>(timeStepsToRemesh.size()));

  // The remeshed points stay in the coordinates of the input points, so the
  // geometries of the input apply to them as well.
  auto output = Surface::New();
  output->SetTimeGeometry(input->GetTimeGeometry()->Clone());
  output->Expand(timeSteps);

  // Time steps without polygons stay empty, but get poly data like the others.
  for (TimeStepType t = 0; t < timeSteps; ++t)
    output->SetVtkPolyData(vtkSmartPointer<vtkPolyData>::New(), t);

  for (const auto t : timeStepsToRemesh)
  {
    const auto numVertices = GetNumVertices(CountPolygonPoints(input->GetVtkPolyData(t)), m_Density, m_MinNumVertices);

    auto remeshedSurface = Remesh(input,
                                  t,
                                  numVertices,
                                  m_Gradation,
                                  m_Subsampling,
                                  m_EdgeSplitting,
                                  m_OptimizationLevel,
                                  m_ForceManifold,
                                  m_BoundaryFixing,
                                  m_ProgressTask);

    output->SetVtkPolyData(remeshedSurface->GetVtkPolyData(), t);

    if (m_ProgressTask != nullptr)
      m_ProgressTask->Progress();
  }

  this->SetNthOutput(0, output);
}
