/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitknnInteractiveTool.h>

#include <mitkLabelSetImage.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkToolManagerProvider.h>

class mitknnInteractiveToolTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitknnInteractiveToolTestSuite);
  MITK_TEST(RemovingTheWorkingNodeDeactivatesTheTool);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::ToolManager* m_ToolManager = nullptr;
  mitk::DataNode::Pointer m_ReferenceNode;
  mitk::DataNode::Pointer m_WorkingNode;

public:
  void setUp() override
  {
    const unsigned int dimensions[3] = { 10, 10, 10 };

    auto image = mitk::Image::New();
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dimensions);
    image->AllocateZeroedVolume();

    m_ReferenceNode = mitk::DataNode::New();
    m_ReferenceNode->SetData(image);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(image);
    mitk::Color color;
    color.Set(1.0f, 0.0f, 0.0f);
    segmentation->AddLabel("label", color, 0);

    m_WorkingNode = mitk::DataNode::New();
    m_WorkingNode->SetData(segmentation);

    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_DataStorage->Add(m_ReferenceNode);
    m_DataStorage->Add(m_WorkingNode, m_ReferenceNode);

    // Only the tool managers of the provider deactivate their tools.
    m_ToolManager = mitk::ToolManagerProvider::GetInstance()->GetToolManager("mitknnInteractiveToolTest");
    m_ToolManager->SetDataStorage(*m_DataStorage);
    m_ToolManager->InitializeTools();
    m_ToolManager->RegisterClient();
    m_ToolManager->SetReferenceData(m_ReferenceNode);
    m_ToolManager->SetWorkingData(m_WorkingNode);
  }

  void tearDown() override
  {
    m_ToolManager->ActivateTool(-1);
    m_ToolManager->UnregisterClient();
    m_ToolManager->SetWorkingData(mitk::ToolManager::DataVectorType());
    m_ToolManager->SetReferenceData(mitk::ToolManager::DataVectorType());
    m_ToolManager->ReleaseTools();
    m_ToolManager = nullptr;
    m_DataStorage = nullptr;
    m_WorkingNode = nullptr;
    m_ReferenceNode = nullptr;
  }

  void RemovingTheWorkingNodeDeactivatesTheTool()
  {
    const auto toolId = m_ToolManager->GetToolIdByToolType<mitk::nnInteractiveTool>();
    CPPUNIT_ASSERT(toolId >= 0);

    CPPUNIT_ASSERT(m_ToolManager->ActivateTool(toolId));
    CPPUNIT_ASSERT(m_ToolManager->GetActiveTool() != nullptr);

    // The tool manager replaces the working data before it deactivates the
    // tool, so the tool must not need it while deactivating.
    m_DataStorage->Remove(m_WorkingNode);

    CPPUNIT_ASSERT(m_ToolManager->GetActiveTool() == nullptr);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitknnInteractiveTool)
