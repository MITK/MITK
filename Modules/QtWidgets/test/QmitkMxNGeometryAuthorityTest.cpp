/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkMxNTestSupport.h"
#include "QmitkTestQApplication.h"

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStepper.h>
#include <mitkTimeNavigationController.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkCamera.h>
#include <vtkRenderer.h>

#include <cstdlib>

/**
 * Tests orientation synchronization and the geometry-authority model:
 *   - A plane change on an orientation-linked cell is relayed to its group
 *     exactly once per member (no re-entrant propagation) and leaves
 *     unlinked cells alone.
 *   - Joining an orientation group aligns the joining cell's plane to the
 *     group's, wherever the joining cell sits in the layout.
 *   - After a plane change, even without an orientation link, the changed
 *     cell shows its slice group's cut point in its new plane, and the
 *     group does not move.
 *   - Aligning a cell's geometry keeps its camera and slice position.
 *   - The MxN group reinit re-initializes the connected component of the
 *     slice/orientation link graph (the A-slice-B, B-orientation-C chain
 *     converges as one) to a shared geometry, leaves singletons untouched,
 *     and keeps the component's slice offsets.
 *   - An application-global reinit still resets every cell (the documented
 *     Data-Manager quirk).
 */
class QmitkMxNGeometryAuthorityTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNGeometryAuthorityTestSuite);

  MITK_TEST(Orientation_PropagatesToGroup_ExactlyOncePerMember);
  MITK_TEST(Orientation_UnlinkedCellDoesNotPropagate);
  MITK_TEST(Orientation_MixedGroup_TurnsThreeDCameraInPlace);
  MITK_TEST(GeometryComponent_ThreeDSliceLinkConnectsNothing);
  MITK_TEST(GeometryComponent_GlobalSliceLinkConnectsNothing);
  MITK_TEST(OrientationLink_AlignsJoiningCellToSeedPlane);
  MITK_TEST(OrientationLink_JoinFromEarlierCell_AdoptsGroupPlane);
  MITK_TEST(OrientationLink_JoinOnSamePlane_KeepsSliceOffset);
  MITK_TEST(OrientationLink_JoinAdoptingPlane_ShowsTheCutPointWithItsOffset);
  MITK_TEST(PlaneChange_UnlinkedOrientation_ShowsTheCutPointWithItsOffset);
  MITK_TEST(PlaneChange_UnlinkedOrientationOnSeed_KeepsGroup);
  MITK_TEST(OrientationTurn_CellsShowingOtherData_KeepTheComponentGrid);
  MITK_TEST(SliceLink_GeometryAlignment_KeepsMemberZoom);
  MITK_TEST(SliceLink_GeometryAlignment_KeepsTimeStep);
  MITK_TEST(SliceLink_GeometryAlignment_TimeOutsideReference);
  MITK_TEST(GroupReinit_ChainConvergesComponentOnly);
  MITK_TEST(GroupReinit_KeepsSliceOffsets);
  MITK_TEST(GlobalReinit_StillResetsAllCells);

  CPPUNIT_TEST_SUITE_END();

  class TestableEditor : public QmitkMxNMultiWidget
  {
  public:
    using QmitkMxNMultiWidget::QmitkMxNMultiWidget;
    using QmitkMxNMultiWidget::GetOrientationApplyCount;
  };

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::Image::Pointer m_Image;
  mitk::DataNode::Pointer m_ImageNode;
  std::unique_ptr<TestableEditor> m_Editor;

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_Image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f);

    // A real image node so the group reinit has bounding content; explicit
    // layer for the node-table-model comparator workaround (see
    // QmitkMxNSyncGroupApiTest).
    m_ImageNode = mitk::DataNode::New();
    m_ImageNode->SetName("image");
    m_ImageNode->SetData(m_Image);
    m_ImageNode->SetIntProperty("layer", 0);
    m_DataStorage->Add(m_ImageNode);

    m_Editor = std::make_unique<TestableEditor>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 4); // cells: mxn__widget0 .. mxn__widget3
    // Components come from the links under test only: new cells would share
    // the global slice group, and with it one geometry component.
    QmitkMxNTest::UnlinkFromGlobal(*m_Editor);

    for (const auto& [name, cell] : m_Editor->GetRenderWindowWidgets())
    {
      mitk::RenderingManager::GetInstance()->InitializeView(
        cell->GetRenderWindow()->GetVtkRenderWindow(), m_Image->GetTimeGeometry());
    }
  }

  void tearDown() override
  {
    m_Editor.reset();
    m_ImageNode = nullptr;
    m_Image = nullptr;
    m_DataStorage = nullptr;
  }

  static QString CellId(std::size_t index)
  {
    return QStringLiteral("mxn__widget") + QString::number(index);
  }

  mitk::SliceNavigationController* Snc(std::size_t index) const
  {
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(index));
    CPPUNIT_ASSERT(nullptr != cell);
    return cell->GetSliceNavigationController();
  }

  mitk::AnatomicalPlane Plane(std::size_t index) const
  {
    return Snc(index)->GetDefaultViewDirection();
  }

  mitk::BaseRenderer* Renderer(std::size_t index) const
  {
    const auto cell = m_Editor->GetRenderWindowWidget(CellId(index));
    CPPUNIT_ASSERT(nullptr != cell);
    return mitk::BaseRenderer::GetInstance(cell->GetRenderWindow()->GetVtkRenderWindow());
  }

  /** The displayed slice index: the one the navigator shows and slice offsets count. */
  unsigned int ShownSlice(std::size_t index) const
  {
    auto* renderer = Renderer(index);
    const auto* stepper = Snc(index)->GetStepper();
    const unsigned int last = stepper->GetSteps() - 1;
    const bool inverted = mitk::SliceNavigationHelper::IsSliceIndexInverted(
      Snc(index)->GetInputWorldTimeGeometry()->GetGeometryForTimeStep(0),
      renderer->GetCurrentWorldGeometry(), Snc(index)->GetViewDirection());
    return inverted ? last - stepper->GetPos() : stepper->GetPos();
  }

  /** Re-initialize every cell from the bounding geometry of the data, as a
   *  global reinit does. A plane change re-initializes from the same geometry,
   *  so the cells then share it and are not re-aligned to each other. */
  void InitializeCellsByBoundingObjects() const
  {
    for (const auto& [name, cell] : m_Editor->GetRenderWindowWidgets())
    {
      mitk::RenderingManager::GetInstance()->InitializeViewByBoundingObjects(
        cell->GetRenderWindow()->GetVtkRenderWindow(), m_DataStorage);
    }
  }

  /** A plane different from every cell's current default, so a change is observable. */
  mitk::AnatomicalPlane OtherPlane() const
  {
    return (mitk::AnatomicalPlane::Axial == Plane(0)) ? mitk::AnatomicalPlane::Coronal
                                                      : mitk::AnatomicalPlane::Axial;
  }

  void Orientation_PropagatesToGroup_ExactlyOncePerMember()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");

    const auto before = Plane(2);
    const auto target = OtherPlane();
    const auto applyCountBefore = m_Editor->GetOrientationApplyCount();

    m_Editor->SetViewDirection(CellId(0), target);

    CPPUNIT_ASSERT_EQUAL(target, Plane(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Group member follows the plane change", target, Plane(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Unlinked cell keeps its plane", before, Plane(2));
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "One change with one group member applies exactly once (no re-entrant propagation)",
      applyCountBefore + 1, m_Editor->GetOrientationApplyCount());
  }

  void Orientation_UnlinkedCellDoesNotPropagate()
  {
    const auto target = OtherPlane();
    const auto planeBefore = Plane(1);

    m_Editor->SetViewDirection(CellId(0), target);

    CPPUNIT_ASSERT_EQUAL(target, Plane(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Without an orientation link nothing propagates",
                                 planeBefore, Plane(1));
    CPPUNIT_ASSERT_EQUAL(0u, m_Editor->GetOrientationApplyCount());
  }

  void Orientation_MixedGroup_TurnsThreeDCameraInPlace()
  {
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Axial);
    m_Editor->SetViewDirection(CellId(2), mitk::AnatomicalPlane::Axial);
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");

    // A camera a reset would refit, set as a client sets one.
    auto* camera = Renderer(1)->GetVtkRenderer()->GetActiveCamera();
    m_Editor->SetCamera(CellId(1), [](mitk::BaseRenderer* renderer)
                        { renderer->GetVtkRenderer()->GetActiveCamera()->Dolly(1.5); });
    const double distance = camera->GetDistance();
    mitk::Point3D focalPoint;
    camera->GetFocalPoint(focalPoint.GetDataPointer());

    unsigned int viewsInitialized = 0;
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    const auto tag = renderingManager->AddObserver(mitk::RenderingManagerViewsInitializedEvent(),
                                                   [&viewsInitialized](const itk::EventObject&) { ++viewsInitialized; });
    const auto applyCountBefore = m_Editor->GetOrientationApplyCount();

    // Sagittal: coronal coincides with the anterior view a reset produces.
    m_Editor->SetViewDirection(CellId(0), mitk::AnatomicalPlane::Sagittal);
    const auto linkedEvents = viewsInitialized;

    // The same flip on a cell without group members.
    viewsInitialized = 0;
    m_Editor->SetViewDirection(CellId(2), mitk::AnatomicalPlane::Sagittal);
    const auto aloneEvents = viewsInitialized;
    renderingManager->RemoveObserver(tag);

    CPPUNIT_ASSERT_EQUAL(mitk::AnatomicalPlane::Sagittal, Plane(1));
    auto normal = Snc(0)->GetCurrentPlaneGeometry()->GetNormal();
    normal.Normalize();
    mitk::Vector3D directionOfProjection;
    camera->GetDirectionOfProjection(directionOfProjection.GetDataPointer());
    CPPUNIT_ASSERT_MESSAGE("The 3D member looks along the group's plane normal",
                           (directionOfProjection + normal).GetNorm() < 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The 3D member turns, it is not refit", distance, camera->GetDistance(), 1e-6);
    mitk::Point3D focalPointAfter;
    camera->GetFocalPoint(focalPointAfter.GetDataPointer());
    CPPUNIT_ASSERT_MESSAGE("The 3D member turns about its focal point", focalPoint.EuclideanDistanceTo(focalPointAfter) < 1e-6);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("One member, one apply", applyCountBefore + 1, m_Editor->GetOrientationApplyCount());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The 3D member initializes no view", aloneEvents, linkedEvents);
  }

  void GeometryComponent_ThreeDSliceLinkConnectsNothing()
  {
    // A geometry of its own, so an alignment to the 2D peer would show.
    const auto other = mitk::ImageGenerator::GenerateGradientImage<short>(10, 10, 10, 2.0f, 2.0f, 2.0f);
    mitk::RenderingManager::GetInstance()->InitializeView(Renderer(1)->GetRenderWindow(), other->GetTimeGeometry());
    m_Editor->SetRenderMode(CellId(1), QmitkMxNMultiWidget::RenderMode::ThreeD);
    const mitk::TimeGeometry* threeDGeometry = Snc(1)->GetInputWorldTimeGeometry();
    const mitk::TimeGeometry* twoDGeometry = Snc(0)->GetInputWorldTimeGeometry();

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "slices");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "slices");

    CPPUNIT_ASSERT_MESSAGE("The 3D cell keeps its geometry", threeDGeometry == Snc(1)->GetInputWorldTimeGeometry());
    CPPUNIT_ASSERT_MESSAGE("The 2D cell keeps its geometry", twoDGeometry == Snc(0)->GetInputWorldTimeGeometry());
  }

  void GeometryComponent_GlobalSliceLinkConnectsNothing()
  {
    // A geometry of its own, so an alignment to the other cell would show.
    const auto other = mitk::ImageGenerator::GenerateGradientImage<short>(10, 10, 10, 2.0f, 2.0f, 2.0f);
    mitk::RenderingManager::GetInstance()->InitializeView(Renderer(1)->GetRenderWindow(), other->GetTimeGeometry());
    const mitk::TimeGeometry* firstGeometry = Snc(0)->GetInputWorldTimeGeometry();
    const mitk::TimeGeometry* secondGeometry = Snc(1)->GetInputWorldTimeGeometry();

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, QmitkMxNGlobalGroupId);

    CPPUNIT_ASSERT_MESSAGE("The global group shares a point, not a grid: the first cell keeps its geometry",
                           firstGeometry == Snc(0)->GetInputWorldTimeGeometry());
    CPPUNIT_ASSERT_MESSAGE("...and so does the second", secondGeometry == Snc(1)->GetInputWorldTimeGeometry());
  }

  void OrientationLink_AlignsJoiningCellToSeedPlane()
  {
    const auto target = OtherPlane();
    m_Editor->SetViewDirection(CellId(0), target); // unlinked: local only
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes"); // seed

    CPPUNIT_ASSERT(target != Plane(1));
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Joining an orientation group adopts the seed's plane",
                                 target, Plane(1));
  }

  void OrientationLink_JoinFromEarlierCell_AdoptsGroupPlane()
  {
    const auto target = OtherPlane();
    m_Editor->SetViewDirection(CellId(2), target); // unlinked: local only
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "planes");

    CPPUNIT_ASSERT(target != Plane(0));
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "planes");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A joiner earlier in the layout adopts the group's plane",
                                 target, Plane(0));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group keeps its plane", target, Plane(2));
  }

  void OrientationLink_JoinOnSamePlane_KeepsSliceOffset()
  {
    InitializeCellsByBoundingObjects();
    // Off the middle slice, so a reset is told apart.
    Snc(0)->GetStepper()->SetPos(5);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 1);
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "o");
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the joiner already shows the group's plane", Plane(2), Plane(1));
    const unsigned int anchorPos = Snc(0)->GetStepper()->GetPos();

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "o");

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The slice group does not move for a member's orientation join",
                                 anchorPos, Snc(0)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The joiner keeps its slice offset",
                                 ShownSlice(0) + 1, ShownSlice(1));
  }

  void OrientationLink_JoinAdoptingPlane_ShowsTheCutPointWithItsOffset()
  {
    InitializeCellsByBoundingObjects();
    // Off the middle slice, so a reset is told apart.
    Snc(0)->GetStepper()->SetPos(5);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 1);
    const auto target = OtherPlane();
    m_Editor->SetViewDirection(CellId(2), target); // unlinked: local only
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "o");
    const unsigned int anchorPos = Snc(0)->GetStepper()->GetPos();
    const auto cutPoint = m_Editor->GetCutPoint(CellId(0));

    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "o");

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the joiner adopted the group's plane", target, Plane(1));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The slice group does not move for a member's orientation join",
                                 anchorPos, Snc(0)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_MESSAGE("The group's cut point stays", cutPoint == m_Editor->GetCutPoint(CellId(0)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The joiner shows the cut point in its new plane, with its offset",
                                 QmitkMxNTest::DisplayedSliceThrough(Renderer(1), cutPoint) + 1, ShownSlice(1));
  }

  void PlaneChange_UnlinkedOrientation_ShowsTheCutPointWithItsOffset()
  {
    // Off the middle slice, so a plane change's reset is told apart.
    Snc(0)->GetStepper()->SetPos(5);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 1);
    const unsigned int anchorPos = Snc(0)->GetStepper()->GetPos();
    const auto cutPoint = m_Editor->GetCutPoint(CellId(0));

    m_Editor->SetViewDirection(CellId(1), OtherPlane());

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group does not move for a member's plane change",
                                 anchorPos, Snc(0)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_MESSAGE("The group's cut point stays", cutPoint == m_Editor->GetCutPoint(CellId(0)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The member shows the cut point in its new plane, with its offset",
                                 QmitkMxNTest::DisplayedSliceThrough(Renderer(1), cutPoint) + 1, ShownSlice(1));
  }

  void PlaneChange_UnlinkedOrientationOnSeed_KeepsGroup()
  {
    // Off the middle slice, so a plane change's reset is told apart.
    Snc(0)->GetStepper()->SetPos(5);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 1);
    const unsigned int memberPos = Snc(1)->GetStepper()->GetPos();
    const auto cutPoint = m_Editor->GetCutPoint(CellId(0));

    m_Editor->SetViewDirection(CellId(0), OtherPlane());

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The group is not pulled to the first window's reset state",
                                 memberPos, Snc(1)->GetStepper()->GetPos());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The first window shows the group's cut point in its new plane",
                                 QmitkMxNTest::DisplayedSliceThrough(Renderer(0), cutPoint), ShownSlice(0));
  }

  /**
   * Turning windows that turn together re-initializes each from the data it shows. In a column of
   * "Same data, two looks" with a second dataset, or a row of "Fusion pair", that is different data
   * per window; the windows must keep the grid they share, not take one window's data extent.
   */
  void OrientationTurn_CellsShowingOtherData_KeepTheComponentGrid()
  {
    auto other = mitk::ImageGenerator::GenerateGradientImage<short>(10, 10, 10, 2.0f, 2.0f, 2.0f);
    mitk::Point3D origin;
    origin.Fill(30.0);
    other->GetGeometry()->SetOrigin(origin);
    auto otherNode = mitk::DataNode::New();
    otherNode->SetName("other");
    otherNode->SetData(other);
    otherNode->SetIntProperty("layer", 1);
    m_DataStorage->Add(otherNode);
    m_ImageNode->SetVisibility(false, Renderer(1));
    otherNode->SetVisibility(false, Renderer(0));

    const auto shared = m_DataStorage->ComputeBoundingGeometry3D(m_DataStorage->GetAll());
    for (const std::size_t i : { std::size_t(0), std::size_t(1) })
    {
      mitk::RenderingManager::GetInstance()->InitializeView(
        m_Editor->GetRenderWindowWidget(CellId(i))->GetRenderWindow()->GetVtkRenderWindow(), shared);
    }
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Orientation, "o");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "o");
    CPPUNIT_ASSERT_MESSAGE("Fixture: the windows share the grid of both datasets",
                           mitk::Equal(*shared, *Snc(0)->GetInputWorldTimeGeometry(), mitk::eps, false)
                           && mitk::Equal(*shared, *Snc(1)->GetInputWorldTimeGeometry(), mitk::eps, false));

    const auto target = OtherPlane();
    m_Editor->SetViewDirection(CellId(0), target);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: the group turned", target, Plane(1));
    CPPUNIT_ASSERT_MESSAGE("The turned window keeps the shared grid",
                           mitk::Equal(*shared, *Snc(0)->GetInputWorldTimeGeometry(), mitk::eps, false));
    CPPUNIT_ASSERT_MESSAGE("The window turned with it keeps the shared grid",
                           mitk::Equal(*shared, *Snc(1)->GetInputWorldTimeGeometry(), mitk::eps, false));
  }

  void SliceLink_GeometryAlignment_KeepsMemberZoom()
  {
    // Cells 2 and 3 show a larger image; 3 is coupled to 2 by orientation only.
    // Linking 2 into the slice group of cell 0 aligns the whole component to
    // cell 0's geometry, which must not cost 2 its zoom or 3 its slice.
    const auto larger = mitk::ImageGenerator::GenerateGradientImage<short>(32, 32, 8, 1.0f, 1.0f, 1.0f);
    for (const std::size_t i : { std::size_t(2), std::size_t(3) })
    {
      mitk::RenderingManager::GetInstance()->InitializeView(
        m_Editor->GetRenderWindowWidget(CellId(i))->GetRenderWindow()->GetVtkRenderWindow(),
        larger->GetTimeGeometry());
    }
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "o");
    m_Editor->SetSyncLink(CellId(3), QmitkMxNSyncDimension::Orientation, "o");
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");

    auto* camera = Renderer(2)->GetVtkRenderer()->GetActiveCamera();
    const double zoomedScale = camera->GetParallelScale() / 4.0;
    m_Editor->SetCamera(CellId(2), [zoomedScale](mitk::BaseRenderer* renderer)
                        { renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(zoomedScale); });
    Snc(3)->GetStepper()->SetPos(1);
    const auto* slicePlane = Snc(3)->GetCurrentPlaneGeometry();
    mitk::Point3D slicePoint;
    slicePlane->Project(slicePlane->GetCenter(), slicePoint);

    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Slice, "s");

    const auto* reference = Snc(0)->GetInputWorldTimeGeometry();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the linked member is aligned to the group geometry",
                           mitk::Equal(*reference, *Snc(2)->GetInputWorldTimeGeometry(), mitk::eps, false));
    CPPUNIT_ASSERT_MESSAGE("Fixture: the orientation-coupled cell is aligned as well",
                           mitk::Equal(*reference, *Snc(3)->GetInputWorldTimeGeometry(), mitk::eps, false));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A slice-only member keeps its zoom through the alignment",
      zoomedScale, Renderer(2)->GetVtkRenderer()->GetActiveCamera()->GetParallelScale(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("An orientation-only member keeps its slice world position",
      0.0, Snc(3)->GetCurrentPlaneGeometry()->DistanceFromPlane(slicePoint), 1e-3);
  }

  /** Global time step after linking cell 1 (a 3-step image) into the slice
   *  group of cell 0 (showing 'reference'), with time step 2 selected. */
  mitk::TimeStepType TimeStepAfterAlignment(const mitk::Image* reference)
  {
    const auto member = mitk::ImageGenerator::GenerateRandomImage<short>(32, 32, 8, 3);
    mitk::RenderingManager::GetInstance()->InitializeView(
      m_Editor->GetRenderWindowWidget(CellId(0))->GetRenderWindow()->GetVtkRenderWindow(),
      reference->GetTimeGeometry());
    mitk::RenderingManager::GetInstance()->InitializeView(
      m_Editor->GetRenderWindowWidget(CellId(1))->GetRenderWindow()->GetVtkRenderWindow(),
      member->GetTimeGeometry());
    auto* timeNavigation = mitk::RenderingManager::GetInstance()->GetTimeNavigationController();
    timeNavigation->GetStepper()->SetPos(2);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Fixture: time step 2 is selected", mitk::TimeStepType(2),
                                 timeNavigation->GetSelectedTimeStep());

    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s");
    CPPUNIT_ASSERT_MESSAGE("Fixture: the member was aligned to the reference geometry",
      mitk::Equal(*Snc(0)->GetInputWorldTimeGeometry(), *Snc(1)->GetInputWorldTimeGeometry(), mitk::eps, false));
    return timeNavigation->GetSelectedTimeStep();
  }

  void SliceLink_GeometryAlignment_KeepsTimeStep()
  {
    const auto reference = mitk::ImageGenerator::GenerateRandomImage<short>(16, 16, 8, 3);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Aligning a member keeps the selected time step",
                                 mitk::TimeStepType(2), this->TimeStepAfterAlignment(reference));
  }

  void SliceLink_GeometryAlignment_TimeOutsideReference()
  {
    // The reference covers no time point beyond its single step, so there is
    // no step to restore; the time stays where the re-initialization left it.
    const auto reference = mitk::ImageGenerator::GenerateRandomImage<short>(16, 16, 8, 1);
    CPPUNIT_ASSERT_EQUAL(mitk::TimeStepType(0), this->TimeStepAfterAlignment(reference));
  }

  void GroupReinit_ChainConvergesComponentOnly()
  {
    // A-slice-B and B-orientation-C force A, B, C onto one geometry
    // (connected component); D stays a singleton.
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Orientation, "o");
    m_Editor->SetSyncLink(CellId(2), QmitkMxNSyncDimension::Orientation, "o");

    const auto* singletonGeometryBefore = Snc(3)->GetInputWorldTimeGeometry();

    m_Editor->ReinitSyncGroupGeometry(CellId(0));

    const auto* geometryA = Snc(0)->GetInputWorldTimeGeometry();
    const auto* geometryB = Snc(1)->GetInputWorldTimeGeometry();
    const auto* geometryC = Snc(2)->GetInputWorldTimeGeometry();
    CPPUNIT_ASSERT(nullptr != geometryA && nullptr != geometryB && nullptr != geometryC);
    CPPUNIT_ASSERT_MESSAGE("Chain member B shares the component geometry",
                           mitk::Equal(*geometryA, *geometryB, mitk::eps, false));
    CPPUNIT_ASSERT_MESSAGE("Transitively coupled C shares the component geometry",
                           mitk::Equal(*geometryA, *geometryC, mitk::eps, false));
    CPPUNIT_ASSERT_MESSAGE("The singleton cell is not touched by a component reinit",
                           singletonGeometryBefore == Snc(3)->GetInputWorldTimeGeometry());
  }

  void GroupReinit_KeepsSliceOffsets()
  {
    Snc(0)->GetStepper()->SetPos(4);
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s", 1);
    // The offset counts displayed slices, so its stepper sign depends on the
    // view's inversion; what must hold is that the reinit keeps it.
    auto stepperDelta = [this]()
    {
      return static_cast<int>(Snc(1)->GetStepper()->GetPos()) - static_cast<int>(Snc(0)->GetStepper()->GetPos());
    };
    const int linkedDelta = stepperDelta();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The member sits one slice from the seed", 1, std::abs(linkedDelta));

    m_Editor->ReinitSyncGroupGeometry(CellId(0));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("The declared offset survives a component reinit",
      linkedDelta, stepperDelta());
  }

  void GlobalReinit_StillResetsAllCells()
  {
    m_Editor->SetSyncLink(CellId(0), QmitkMxNSyncDimension::Slice, "s");
    m_Editor->SetSyncLink(CellId(1), QmitkMxNSyncDimension::Slice, "s");

    const auto* singletonGeometryBefore = Snc(3)->GetInputWorldTimeGeometry();

    // The Data Manager's global reinit path: initializes ALL registered
    // render windows, collapsing per-component scoping. Documented quirk,
    // remedied by the MxN group reinit.
    mitk::RenderingManager::GetInstance()->InitializeViews(m_Image->GetTimeGeometry());

    CPPUNIT_ASSERT_MESSAGE("A global reinit reaches even unlinked singleton cells",
                           singletonGeometryBefore != Snc(3)->GetInputWorldTimeGeometry());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNGeometryAuthority)
