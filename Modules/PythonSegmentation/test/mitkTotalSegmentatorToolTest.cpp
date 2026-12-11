/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTotalSegmentatorTool.h>

#include <mitkImagePixelReadAccessor.h>
#include <mitkImagePixelWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkToolManagerProvider.h>

class mitkTotalSegmentatorToolTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkTotalSegmentatorToolTestSuite);
  MITK_TEST(Activated_SegmentationWithContent_StartsWithEmptyPreview);
  CPPUNIT_TEST_SUITE_END();

  const itk::Index<3> m_PaintedIndex = {{ 5, 5, 5 }};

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
    const auto* label = segmentation->AddLabel("label", color, 0);

    {
      mitk::ImagePixelWriteAccessor<mitk::Label::PixelType, 3> writeAccessor(segmentation->GetGroupImage(0));
      writeAccessor.SetPixelByIndex(m_PaintedIndex, label->GetValue());
    }

    m_WorkingNode = mitk::DataNode::New();
    m_WorkingNode->SetData(segmentation);

    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_DataStorage->Add(m_ReferenceNode);
    m_DataStorage->Add(m_WorkingNode, m_ReferenceNode);

    // Without a registered client, ActivateTool() does not call Activated().
    m_ToolManager = mitk::ToolManagerProvider::GetInstance()->GetToolManager("mitkTotalSegmentatorToolTest");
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

  void Activated_SegmentationWithContent_StartsWithEmptyPreview()
  {
    const auto toolId = m_ToolManager->GetToolIdByToolType<mitk::TotalSegmentatorTool>();
    CPPUNIT_ASSERT(toolId >= 0);
    CPPUNIT_ASSERT(m_ToolManager->ActivateTool(toolId));

    const auto* tool = dynamic_cast<const mitk::TotalSegmentatorTool*>(m_ToolManager->GetActiveTool());
    CPPUNIT_ASSERT(nullptr != tool);
    CPPUNIT_ASSERT(!tool->HasResultToConfirm());

    const auto* preview = tool->GetPreviewSegmentation();
    CPPUNIT_ASSERT(nullptr != preview);
    CPPUNIT_ASSERT(preview->GetAllLabelValues().empty());

    mitk::ImagePixelReadAccessor<mitk::Label::PixelType, 3> readAccessor(preview->GetGroupImage(0));
    CPPUNIT_ASSERT_EQUAL(mitk::Label::PixelType(0), readAccessor.GetPixelByIndex(m_PaintedIndex));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkTotalSegmentatorTool)
