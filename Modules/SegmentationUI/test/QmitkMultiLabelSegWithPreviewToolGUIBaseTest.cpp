/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkGrowCutToolGUI.h>

#include "QmitkTestQApplication.h"

#include <mitkGrowCutTool.h>
#include <mitkImageGenerator.h>
#include <mitkLabelSetImage.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkToolManager.h>

#include <memory>

class QmitkMultiLabelSegWithPreviewToolGUIBaseTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMultiLabelSegWithPreviewToolGUIBaseTestSuite);
  MITK_TEST(NewGUI_ToolWithSelectionOfEarlierGUI_ClearsSelection);
  CPPUNIT_TEST_SUITE_END();

public:
  void setUp() override
  {
    EnsureQApplication();
  }

  /**
   * The tool outlives its GUI, which the tool box builds anew for every
   * activation. A selection made in the label list of an earlier GUI must not
   * survive in the tool while the list of the new GUI shows none, or Confirm
   * would transfer labels that are not selected.
   */
  void NewGUI_ToolWithSelectionOfEarlierGUI_ClearsSelection()
  {
    auto dataStorage = mitk::StandaloneDataStorage::New();

    auto image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f);
    auto imageNode = mitk::DataNode::New();
    imageNode->SetData(image);
    dataStorage->Add(imageNode);

    auto segmentation = mitk::MultiLabelSegmentation::New();
    segmentation->Initialize(image);
    mitk::Color color;
    color.Set(1.0f, 0.0f, 0.0f);
    const auto labelValue = segmentation->AddLabel("Label", color, 0)->GetValue();
    auto segmentationNode = mitk::DataNode::New();
    segmentationNode->SetData(segmentation);
    dataStorage->Add(segmentationNode, imageNode);

    auto toolManager = mitk::ToolManager::New(dataStorage);
    toolManager->InitializeTools();
    toolManager->SetReferenceData(imageNode);
    toolManager->SetWorkingData(segmentationNode);

    auto* tool = dynamic_cast<mitk::SegWithPreviewTool*>(
      toolManager->GetToolById(toolManager->GetToolIdByToolType<mitk::GrowCutTool>()));
    CPPUNIT_ASSERT(nullptr != tool);

    tool->SetSelectedLabels({ labelValue });

    // Tool GUIs ignore reference counting, their smart pointer does not own them.
    std::unique_ptr<QmitkToolGUI> gui(QmitkGrowCutToolGUI::New().GetPointer());
    gui->SetTool(tool);

    CPPUNIT_ASSERT(tool->GetSelectedLabels().empty());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMultiLabelSegWithPreviewToolGUIBase)
