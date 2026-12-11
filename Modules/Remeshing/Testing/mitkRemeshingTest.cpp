/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkCoreServices.h>
#include <mitkGeometry3D.h>
#include <mitkIProgressService.h>
#include <mitkProgressTask.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkRemeshing.h>
#include <mitkSurface.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkCellArray.h>
#include <vtkCleanPolyData.h>
#include <vtkCubeSource.h>
#include <vtkMath.h>
#include <vtkMultiThreader.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkReverseSense.h>
#include <vtkSmartPointer.h>
#include <vtkSphereSource.h>

#include <algorithm>
#include <vector>

class mitkRemeshingTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRemeshingTestSuite);
  MITK_TEST(Remesh_DefaultCellStorage_ProducesPolygons);
  MITK_TEST(Remesh_FixedSize32BitCellStorage_ProducesPolygons);
  MITK_TEST(RemeshFilter_TimeSteps_EachRemeshedToItsOwnDensity);
  MITK_TEST(RemeshFilter_NoPolygons_Throws);
  MITK_TEST(RemeshFilter_UnusedPoints_LeftOut);
  MITK_TEST(Remesh_Specks_NoVerticesWithoutTriangles);
  MITK_TEST(Remesh_FewerVerticesThanThreadRegions_DoesNotCrash);
  MITK_TEST(Remesh_OpenSurface_KeepsOrientation);
  MITK_TEST(Remesh_ClosedSurfaceFacingInward_FacesOutward);
  MITK_TEST(EstimateMemory_TimeSteps_CoversMostDemandingTimeStep);
  MITK_TEST(EstimateMemory_UnusedPoints_SameAsWithout);
  MITK_TEST(EstimateMemory_Densities_SameAsOneByOne);
  MITK_TEST(SetInput_TimeSteps_InputNotCopied);
  MITK_TEST(Remesh_CancelRequested_AbortsBeforeTouchingInput);
  CPPUNIT_TEST_SUITE_END();

private:
  static mitk::Surface::Pointer MakeSphere(bool fixedSize32BitCells, int resolution = 32)
  {
    vtkNew<vtkSphereSource> source;
    source->SetThetaResolution(resolution);
    source->SetPhiResolution(resolution);
    source->Update();

    auto polyData = vtkSmartPointer<vtkPolyData>::New();
    polyData->DeepCopy(source->GetOutput());

    // The cell layout vtkSurfaceNets3D and other VTK 9.7 filters emit for
    // triangle meshes. ACVD reads polygons through raw 64-bit pointers and
    // crashed on it before converting the storage in CreateFromPolyData().
    if (fixedSize32BitCells)
      CPPUNIT_ASSERT(polyData->GetPolys()->ConvertToFixedSize32BitStorage());

    auto surface = mitk::Surface::New();
    surface->SetVtkPolyData(polyData);
    return surface;
  }

  // Points that no polygon uses, as some filters leave them behind, away from
  // the sphere of MakeSphere().
  static mitk::Surface::Pointer AddUnusedPoints(const mitk::Surface* surface, vtkIdType numUnusedPoints)
  {
    auto polyData = vtkSmartPointer<vtkPolyData>::New();
    polyData->DeepCopy(surface->GetVtkPolyData());

    for (vtkIdType i = 0; i < numUnusedPoints; ++i)
      polyData->GetPoints()->InsertNextPoint(2.0 + 0.01 * i, 0.0, 0.0);

    auto result = mitk::Surface::New();
    result->SetVtkPolyData(polyData);
    return result;
  }

  // Tiny triangles away from the sphere of MakeSphere(), like the specks of a
  // noisy segmentation.
  static mitk::Surface::Pointer AddSpecks(const mitk::Surface* surface, int numSpecks)
  {
    auto polyData = vtkSmartPointer<vtkPolyData>::New();
    polyData->DeepCopy(surface->GetVtkPolyData());

    auto polys = vtkSmartPointer<vtkCellArray>::New();
    polys->DeepCopy(polyData->GetPolys());

    auto* points = polyData->GetPoints();

    for (int i = 0; i < numSpecks; ++i)
    {
      const double x = 2.0 + 0.1 * i;
      const vtkIdType speck[] = { points->InsertNextPoint(x, 0.0, 0.0),
                                  points->InsertNextPoint(x + 0.01, 0.0, 0.0),
                                  points->InsertNextPoint(x, 0.01, 0.0) };
      polys->InsertNextCell(3, speck);
    }

    polyData->SetPolys(polys);

    auto result = mitk::Surface::New();
    result->SetVtkPolyData(polyData);
    return result;
  }

  // A box of eight points with flat faces.
  static mitk::Surface::Pointer MakeThinBox()
  {
    vtkNew<vtkCubeSource> source;
    source->SetXLength(245.0);
    source->SetYLength(34.0);
    source->SetZLength(3.0);

    // vtkCubeSource gives each face points of its own.
    vtkNew<vtkCleanPolyData> cleaner;
    cleaner->SetInputConnection(source->GetOutputPort());
    cleaner->Update();

    auto surface = mitk::Surface::New();
    surface->SetVtkPolyData(cleaner->GetOutput());
    return surface;
  }

  // The half of the sphere of MakeSphere() at x >= 0, with outward normals.
  static mitk::Surface::Pointer MakeHalfSphere()
  {
    vtkNew<vtkSphereSource> source;
    source->SetThetaResolution(32);
    source->SetPhiResolution(32);
    source->SetStartTheta(0.0);
    source->SetEndTheta(180.0);
    source->Update();

    auto polyData = vtkSmartPointer<vtkPolyData>::New();
    polyData->DeepCopy(source->GetOutput());

    // The source makes the half at y >= 0. A rotation keeps the normals outward.
    auto* points = polyData->GetPoints();

    for (vtkIdType i = 0; i < points->GetNumberOfPoints(); ++i)
    {
      double point[3];
      points->GetPoint(i, point);
      points->SetPoint(i, point[1], -point[0], point[2]);
    }

    auto surface = mitk::Surface::New();
    surface->SetVtkPolyData(polyData);
    return surface;
  }

  // Triangles of a surface around the origin that face it.
  static vtkIdType CountInwardTriangles(vtkPolyData* polyData)
  {
    auto* polys = polyData->GetPolys();
    vtkIdType numInward = 0;
    vtkIdType numPoints = 0;
    const vtkIdType* pointIds = nullptr;

    for (polys->InitTraversal(); polys->GetNextCell(numPoints, pointIds);)
    {
      double p0[3], p1[3], p2[3];
      polyData->GetPoint(pointIds[0], p0);
      polyData->GetPoint(pointIds[1], p1);
      polyData->GetPoint(pointIds[2], p2);

      double e1[3], e2[3], normal[3];
      vtkMath::Subtract(p1, p0, e1);
      vtkMath::Subtract(p2, p0, e2);
      vtkMath::Cross(e1, e2, normal);

      if (vtkMath::Dot(normal, p0) < 0.0)
        ++numInward;
    }

    return numInward;
  }

  static vtkIdType CountPolygonPoints(vtkPolyData* polyData)
  {
    std::vector<bool> isUsed(polyData->GetNumberOfPoints(), false);
    auto* polys = polyData->GetPolys();
    vtkIdType numPoints = 0;
    const vtkIdType* pointIds = nullptr;

    for (polys->InitTraversal(); polys->GetNextCell(numPoints, pointIds);)
    {
      for (vtkIdType i = 0; i < numPoints; ++i)
        isUsed[pointIds[i]] = true;
    }

    return static_cast<vtkIdType>(std::count(isUsed.begin(), isUsed.end(), true));
  }

  static size_t EstimateMemoryAtHalfDensity(const mitk::Surface* surface)
  {
    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(surface);
    remesher->SetDensity(0.5);
    return remesher->EstimateMemory();
  }

  static void RemeshAndCheck(const mitk::Surface* surface)
  {
    auto result = mitk::Remesh(surface, 0, 200, 1.0, 10, 0.0, 1, false, false);

    CPPUNIT_ASSERT(result.IsNotNull());
    auto* polyData = result->GetVtkPolyData();
    CPPUNIT_ASSERT(polyData != nullptr);
    CPPUNIT_ASSERT(polyData->GetNumberOfPoints() > 0);
    CPPUNIT_ASSERT(polyData->GetNumberOfPolys() > 0);
  }

  // A small and a large sphere with an empty time step in between, the way
  // polygon models of segmentations look when a label is absent at a time step.
  static mitk::Surface::Pointer MakeTimeResolvedSphere()
  {
    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(mitk::Geometry3D::New(), 3);
    timeGeometry->SetFirstTimePoint(10.0);
    timeGeometry->SetStepDuration(5.0);

    auto surface = mitk::Surface::New();
    surface->SetTimeGeometry(timeGeometry);
    surface->Expand(3);
    surface->SetVtkPolyData(MakeSphere(false, 32)->GetVtkPolyData(), 0);
    surface->SetVtkPolyData(vtkSmartPointer<vtkPolyData>::New(), 1);
    surface->SetVtkPolyData(MakeSphere(false, 64)->GetVtkPolyData(), 2);
    return surface;
  }

public:
  void Remesh_DefaultCellStorage_ProducesPolygons()
  {
    RemeshAndCheck(MakeSphere(false));
  }

  void Remesh_FixedSize32BitCellStorage_ProducesPolygons()
  {
    RemeshAndCheck(MakeSphere(true));
  }

  void RemeshFilter_TimeSteps_EachRemeshedToItsOwnDensity()
  {
    const auto input = MakeTimeResolvedSphere();
    mitk::ProgressTask task("Remeshing");

    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(input);
    remesher->SetDensity(0.5);
    remesher->SetProgressTask(&task);
    remesher->Update();

    const auto* output = remesher->GetOutput();
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(3), output->GetTimeGeometry()->CountTimeSteps());
    CPPUNIT_ASSERT_EQUAL(15.0, output->GetTimeGeometry()->GetTimeBounds(1)[0]);

    // The spheres are closed, so remeshing hits the vertex count exactly.
    for (const auto timeStep : { mitk::TimeStepType(0), mitk::TimeStepType(2) })
    {
      const auto numInputVertices = input->GetVtkPolyData(timeStep)->GetNumberOfPoints();
      CPPUNIT_ASSERT_EQUAL(numInputVertices / 2, output->GetVtkPolyData(timeStep)->GetNumberOfPoints());
    }

    CPPUNIT_ASSERT_EQUAL(vtkIdType(0), output->GetVtkPolyData(1)->GetNumberOfPoints());
    CPPUNIT_ASSERT_EQUAL(2u, task.GetStepsToDo());
  }

  void RemeshFilter_UnusedPoints_LeftOut()
  {
    const auto sphere = MakeSphere(false);
    const auto numUsedPoints = sphere->GetVtkPolyData()->GetNumberOfPoints();

    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(AddUnusedPoints(sphere, 2 * numUsedPoints));
    remesher->SetDensity(0.5);
    remesher->Update();

    // ACVD would turn every unused point into a vertex outside the remeshed
    // surface, at the expense of the vertices on it.
    auto* output = remesher->GetOutput()->GetVtkPolyData();
    CPPUNIT_ASSERT_EQUAL(numUsedPoints / 2, output->GetNumberOfPoints());
    CPPUNIT_ASSERT_EQUAL(output->GetNumberOfPoints(), CountPolygonPoints(output));
  }

  void Remesh_Specks_NoVerticesWithoutTriangles()
  {
    auto result = mitk::Remesh(AddSpecks(MakeSphere(false), 100), 0, 200, 0.5, 10, 0.0, 1, false, false);
    auto* output = result->GetVtkPolyData();

    // ACVD gives some of the vertices to the specks, which are too small for a
    // triangle.
    CPPUNIT_ASSERT(output->GetNumberOfPoints() > 0);
    CPPUNIT_ASSERT_EQUAL(output->GetNumberOfPoints(), CountPolygonPoints(output));
  }

  void Remesh_FewerVerticesThanThreadRegions_DoesNotCrash()
  {
    // Restores the thread count even when Remesh throws, as later tests in this
    // process would otherwise run with it.
    struct ThreadCountGuard
    {
      const int Saved = vtkMultiThreader::GetGlobalDefaultNumberOfThreads();
      ~ThreadCountGuard() { vtkMultiThreader::SetGlobalDefaultNumberOfThreads(this->Saved); }
    } threadCountGuard;

    // ACVD splits the input into five regions per thread and wrote past the end
    // of its cluster sizes when there were more regions than clusters, that
    // is, output vertices. With the most threads VTK supports, that holds on
    // any machine. The box only gets its first region, as gradation weighs its
    // flat faces zero, and remeshes to nothing for the same reason.
    vtkMultiThreader::SetGlobalDefaultNumberOfThreads(vtkMultiThreader::GetGlobalStaticMaximumNumberOfThreads());

    const auto result = mitk::Remesh(MakeThinBox(), 0, 100, 0.5, 10, 0.0, 1, false, true);
    CPPUNIT_ASSERT(result.IsNotNull());
  }

  void Remesh_OpenSurface_KeepsOrientation()
  {
    const auto input = MakeHalfSphere();
    CPPUNIT_ASSERT_EQUAL(vtkIdType(0), CountInwardTriangles(input->GetVtkPolyData()));

    // The leftmost triangles of the half sphere face right, so guessing the
    // facing from them turns the surface inside out.
    for (const bool boundaryFixing : { false, true })
    {
      const auto result = mitk::Remesh(input, 0, 200, 0.5, 10, 0.0, 1, false, boundaryFixing);
      CPPUNIT_ASSERT_EQUAL(vtkIdType(0), CountInwardTriangles(result->GetVtkPolyData()));
    }
  }

  void Remesh_ClosedSurfaceFacingInward_FacesOutward()
  {
    vtkNew<vtkReverseSense> reverser;
    reverser->SetInputData(MakeSphere(false)->GetVtkPolyData());
    reverser->ReverseCellsOn();
    reverser->Update();

    auto input = mitk::Surface::New();
    input->SetVtkPolyData(reverser->GetOutput());
    CPPUNIT_ASSERT_EQUAL(input->GetVtkPolyData()->GetNumberOfPolys(), CountInwardTriangles(input->GetVtkPolyData()));

    const auto result = mitk::Remesh(input, 0, 200, 0.5, 10, 0.0, 1, false, false);
    CPPUNIT_ASSERT_EQUAL(vtkIdType(0), CountInwardTriangles(result->GetVtkPolyData()));
  }

  void RemeshFilter_NoPolygons_Throws()
  {
    auto input = mitk::Surface::New();
    input->SetVtkPolyData(vtkSmartPointer<vtkPolyData>::New());

    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(input);

    CPPUNIT_ASSERT_THROW(remesher->Update(), mitk::Exception);
    CPPUNIT_ASSERT_THROW(remesher->EstimateMemory(), mitk::Exception);
  }

  void EstimateMemory_TimeSteps_CoversMostDemandingTimeStep()
  {
    const auto input = MakeTimeResolvedSphere();

    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(input);
    remesher->SetDensity(0.5);

    const auto numVertices = static_cast<int>(input->GetVtkPolyData(2)->GetNumberOfPoints() / 2);
    CPPUNIT_ASSERT(remesher->EstimateMemory() > mitk::EstimateRemeshingMemory(input, 2, numVertices));

    // The time steps are remeshed one after another, so their estimates do not add up.
    const auto numVerticesOfFirst = static_cast<int>(input->GetVtkPolyData(0)->GetNumberOfPoints() / 2);
    CPPUNIT_ASSERT(remesher->EstimateMemory() < mitk::EstimateRemeshingMemory(input, 0, numVerticesOfFirst) +
                                                  mitk::EstimateRemeshingMemory(input, 2, numVertices));
  }

  void EstimateMemory_UnusedPoints_SameAsWithout()
  {
    const auto sphere = MakeSphere(false);
    const auto input = AddUnusedPoints(sphere, 2 * sphere->GetVtkPolyData()->GetNumberOfPoints());

    CPPUNIT_ASSERT_EQUAL(mitk::EstimateRemeshingMemory(sphere, 0, 0), mitk::EstimateRemeshingMemory(input, 0, 0));
    CPPUNIT_ASSERT_EQUAL(EstimateMemoryAtHalfDensity(sphere), EstimateMemoryAtHalfDensity(input));
  }

  void EstimateMemory_Densities_SameAsOneByOne()
  {
    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(MakeTimeResolvedSphere());

    const std::vector<double> densities = { 1.0, 0.01, 0.5 };
    const auto estimates = remesher->EstimateMemory(densities);
    CPPUNIT_ASSERT_EQUAL(densities.size(), estimates.size());

    for (size_t i = 0; i < densities.size(); ++i)
    {
      remesher->SetDensity(densities[i]);
      CPPUNIT_ASSERT_EQUAL(remesher->EstimateMemory(), estimates[i]);
    }
  }

  void SetInput_TimeSteps_InputNotCopied()
  {
    // The Remeshing view sets the input for every memory estimate. The output
    // stays the empty surface the filter starts with; asking it for poly data
    // would run the filter.
    auto remesher = mitk::RemeshFilter::New();
    remesher->SetInput(MakeTimeResolvedSphere());

    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(1), remesher->GetOutput()->GetSizeOfPolyDataSeries());
  }

  void Remesh_CancelRequested_AbortsBeforeTouchingInput()
  {
    auto* progressService = mitk::CoreServices::GetProgressService();
    CPPUNIT_ASSERT(nullptr != progressService);

    mitk::ProgressTask task("Remeshing", mitk::ProgressTask::Indeterminate, true);
    progressService->RequestCancel(task.GetId());
    mitk::CoreServices::Unget(progressService);

    // Without polygons, an input that remeshing looked at would be refused
    // with an mitk::Exception.
    auto input = mitk::Surface::New();
    input->SetVtkPolyData(vtkSmartPointer<vtkPolyData>::New());

    CPPUNIT_ASSERT_THROW(mitk::Remesh(input, 0, 100, 0.5, 10, 0.0, 1, false, false, &task), itk::ProcessAborted);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRemeshing)
