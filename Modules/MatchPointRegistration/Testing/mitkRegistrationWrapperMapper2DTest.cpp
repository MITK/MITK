/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLog.h>
#include <mitkLogBackendBase.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkPointSet.h>
#include <mitkRegVisHelper.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkRegistrationWrapperMapper2D.h>
#include <mitkRenderingTestHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkSliceNavigationController.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkPolyData.h>

#include <string>

namespace
{
  /** Counts the warnings that name a node while registered. */
  class NodeWarningCounter : public mitk::LogBackendBase
  {
  public:
    explicit NodeWarningCounter(const std::string& nodeName) : m_NodeName(nodeName) {}

    void ProcessMessage(const mitk::LogMessage& message) override
    {
      if (mitk::LogLevel::Warn == message.Level && std::string::npos != message.Message.find(m_NodeName))
        ++m_Count;
    }

    OutputType GetOutputType() const override { return OutputType::Other; }

    unsigned int GetCount() const { return m_Count; }

  private:
    std::string m_NodeName;
    unsigned int m_Count = 0;
  };
}

class mitkRegistrationWrapperMapper2DTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationWrapperMapper2DTestSuite);
  MITK_TEST(FinePlaneGrid_IsBounded);
  MITK_TEST(CoarsePlaneGrid_IsDrawn);
  MITK_TEST(OverBoundGrid_WarnsOncePerWindow);
  MITK_TEST(GlyphsWithGridFrequencyZero_AreDrawn);
  MITK_TEST(GridFrequencyBelowOne_IsNotDrawn);
  MITK_TEST(GridFrequencyZero_IsNotDrawnAndWarnsOncePerWindow);
  CPPUNIT_TEST_SUITE_END();

  /** A registration node with a field of view of 1 mm at the given spacing. */
  static mitk::DataNode::Pointer CreateRegistrationNode(double spacing)
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(
      mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters()));

    auto node = mitk::DataNode::New();
    node->SetData(wrapper);
    mitk::InitializeRegVisProperties(node);

    auto settings = mitk::GetRegVisSettings(node);
    settings.m_FieldOfView.m_Origin.Fill(0.0);
    settings.m_FieldOfView.m_Size.Fill(1.0);
    settings.m_FieldOfView.m_Spacing.Fill(spacing);
    mitk::SetRegVisSettings(node, settings);

    return node;
  }

  /** A scene 200 mm wide: the 2D mapper grids the renderer's whole plane. */
  static mitk::DataNode::Pointer CreateSceneNode()
  {
    auto points = mitk::PointSet::New();
    mitk::Point3D corner;
    mitk::FillVector3D(corner, 0.0, 0.0, 0.0);
    points->InsertPoint(0, corner);
    mitk::FillVector3D(corner, 200.0, 200.0, 200.0);
    points->InsertPoint(1, corner);

    auto pointsNode = mitk::DataNode::New();
    pointsNode->SetData(points);
    return pointsNode;
  }

  /** The number of grid points the 2D mapper draws for the registration node over the scene. */
  static vtkIdType CountDrawnGridPoints(mitk::DataNode* node)
  {
    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(CreateSceneNode());
    renderingHelper.AddNodeToStorage(node);

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper2D*>(node->GetMapper(mitk::BaseRenderer::Standard2D));
    CPPUNIT_ASSERT(nullptr != mapper);

    renderingHelper.Render();

    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    CPPUNIT_ASSERT_MESSAGE("Fixture: the plane spans the scene, not the field of view",
      renderer->GetCurrentWorldPlaneGeometry()->GetExtentInMM(0) > 150.0);

    auto* storage = mapper->m_LSH.GetLocalStorage(renderer);
    CPPUNIT_ASSERT_MESSAGE("The mapper generated its data", nullptr != storage->m_DeformedGridData);
    return storage->m_DeformedGridData->GetNumberOfPoints();
  }

public:
  void FinePlaneGrid_IsBounded()
  {
    // The settings check passes 6 x 6 x 6 points; the 200 mm plane would need about 1000 x 1000 x 2.
    const auto points = CountDrawnGridPoints(CreateRegistrationNode(0.2));
    CPPUNIT_ASSERT_MESSAGE("The mapper drew " + std::to_string(points) + " grid points", points <= 1'000'000);
  }

  void CoarsePlaneGrid_IsDrawn()
  {
    CPPUNIT_ASSERT(CountDrawnGridPoints(CreateRegistrationNode(2.0)) > 0);
  }

  void OverBoundGrid_WarnsOncePerWindow()
  {
    auto node = CreateRegistrationNode(0.2);
    node->SetName("over-bound registration");

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(CreateSceneNode());
    renderingHelper.AddNodeToStorage(node);

    NodeWarningCounter firstRender(node->GetName());
    mitk::RegisterBackend(&firstRender);
    renderingHelper.Render();
    mitk::UnregisterBackend(&firstRender);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the grid is over the bound and not drawn", firstRender.GetCount() >= 1u);

    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    const auto planeUpdateTime = renderer->GetCurrentWorldPlaneGeometryUpdateTime();
    renderer->GetSliceNavigationController()->GetStepper()->Next();

    NodeWarningCounter nextSlice(node->GetName());
    mitk::RegisterBackend(&nextSlice);
    renderingHelper.Render();
    mitk::UnregisterBackend(&nextSlice);

    CPPUNIT_ASSERT_MESSAGE("Fixture: the step changed the plane", planeUpdateTime != renderer->GetCurrentWorldPlaneGeometryUpdateTime());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A slice change does not repeat the warning", 0u, nextSlice.GetCount());
  }

  void GlyphsWithGridFrequencyZero_AreDrawn()
  {
    auto node = CreateRegistrationNode(2.0);
    auto settings = mitk::GetRegVisSettings(node);
    settings.m_Style = mitk::RegVisStyle::Glyph;
    mitk::SetRegVisSettings(node, settings);

    // Glyphs do not use the grid frequency.
    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, 0);

    CPPUNIT_ASSERT(CountDrawnGridPoints(node) > 0);
  }

  void GridFrequencyBelowOne_IsNotDrawn()
  {
    // Written as a property, as generic property clients do, the frequency skips the settings check.
    auto node = CreateRegistrationNode(2.0);
    node->SetName("negative frequency registration");
    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, -1);

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(CreateSceneNode());
    renderingHelper.AddNodeToStorage(node);

    NodeWarningCounter warnings(node->GetName());
    mitk::RegisterBackend(&warnings);
    renderingHelper.Render();
    mitk::UnregisterBackend(&warnings);

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper2D*>(node->GetMapper(mitk::BaseRenderer::Standard2D));
    CPPUNIT_ASSERT(nullptr != mapper);
    auto* storage = mapper->m_LSH.GetLocalStorage(mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow()));
    CPPUNIT_ASSERT(nullptr != storage->m_DeformedGridData);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("No grid is drawn", vtkIdType(0), storage->m_DeformedGridData->GetNumberOfPoints());
    CPPUNIT_ASSERT_MESSAGE("The mapper warns that it does not draw the grid", warnings.GetCount() >= 1u);
  }

  void GridFrequencyZero_IsNotDrawnAndWarnsOncePerWindow()
  {
    auto node = CreateRegistrationNode(2.0);
    node->SetName("frequency 0 registration");
    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, 0);

    mitk::RenderingTestHelper renderingHelper(300, 300);
    renderingHelper.AddNodeToStorage(CreateSceneNode());
    renderingHelper.AddNodeToStorage(node);

    NodeWarningCounter firstRender(node->GetName());
    mitk::RegisterBackend(&firstRender);
    renderingHelper.Render();
    mitk::UnregisterBackend(&firstRender);

    auto* mapper = dynamic_cast<mitk::MITKRegistrationWrapperMapper2D*>(node->GetMapper(mitk::BaseRenderer::Standard2D));
    CPPUNIT_ASSERT(nullptr != mapper);
    auto* renderer = mitk::BaseRenderer::GetInstance(renderingHelper.GetVtkRenderWindow());
    auto* storage = mapper->m_LSH.GetLocalStorage(renderer);
    CPPUNIT_ASSERT(nullptr != storage->m_DeformedGridData);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("No grid is drawn", vtkIdType(0), storage->m_DeformedGridData->GetNumberOfPoints());
    CPPUNIT_ASSERT_MESSAGE("The mapper warns that it does not draw the grid", firstRender.GetCount() >= 1u);

    const auto planeUpdateTime = renderer->GetCurrentWorldPlaneGeometryUpdateTime();
    renderer->GetSliceNavigationController()->GetStepper()->Next();

    NodeWarningCounter nextSlice(node->GetName());
    mitk::RegisterBackend(&nextSlice);
    renderingHelper.Render();
    mitk::UnregisterBackend(&nextSlice);

    CPPUNIT_ASSERT_MESSAGE("Fixture: the step changed the plane", planeUpdateTime != renderer->GetCurrentWorldPlaneGeometryUpdateTime());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A slice change does not repeat the warning", 0u, nextSlice.GetCount());

    node->SetIntProperty(mitk::nodeProp_RegVisGridFrequence, 3);
    renderingHelper.Render();
    CPPUNIT_ASSERT_MESSAGE("A valid frequency draws the grid again", storage->m_DeformedGridData->GetNumberOfPoints() > 0);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationWrapperMapper2D)
