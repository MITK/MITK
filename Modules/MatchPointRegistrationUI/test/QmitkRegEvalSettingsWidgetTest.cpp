/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkRegEvalSettingsWidget.h>

#include "QmitkTestQApplication.h"

#include <mitkRegEvalWipeStyleProperty.h>
#include <mitkRegVisPropertyTags.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QRadioButton>

#include <memory>

namespace
{
  mitk::DataNode::Pointer CreateNode(unsigned int wipeStyle)
  {
    auto node = mitk::DataNode::New();
    node->SetProperty(mitk::nodeProp_RegEvalWipeStyle, mitk::RegEvalWipeStyleProperty::New(wipeStyle));
    return node;
  }

  unsigned int GetWipeStyle(const mitk::DataNode& node)
  {
    mitk::RegEvalWipeStyleProperty* property = nullptr;
    CPPUNIT_ASSERT(node.GetProperty(property, mitk::nodeProp_RegEvalWipeStyle));
    return property->GetValueAsId();
  }
}

class QmitkRegEvalSettingsWidgetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkRegEvalSettingsWidgetTestSuite);
  MITK_TEST(HorizontalWipeNode_SetNode_ChecksHorizontal);
  MITK_TEST(VerticalWipeNode_SetAfterHorizontalNode_ChecksVerticalAndKeepsBoth);
  CPPUNIT_TEST_SUITE_END();

  std::unique_ptr<QmitkRegEvalSettingsWidget> m_Widget;

  QRadioButton* GetRadio(const char* name) const
  {
    auto* radio = m_Widget->findChild<QRadioButton*>(name);
    CPPUNIT_ASSERT_MESSAGE(std::string("The widget has the radio button ") + name, nullptr != radio);
    return radio;
  }

public:
  void setUp() override
  {
    EnsureQApplication();
    m_Widget = std::make_unique<QmitkRegEvalSettingsWidget>();
  }

  void tearDown() override
  {
    m_Widget.reset();
  }

  void HorizontalWipeNode_SetNode_ChecksHorizontal()
  {
    const auto node = CreateNode(1);
    m_Widget->SetNode(node);

    CPPUNIT_ASSERT_MESSAGE("The radios show the wipe style of the node", this->GetRadio("radioWipeH")->isChecked());
    CPPUNIT_ASSERT_EQUAL(1u, GetWipeStyle(*node));
  }

  void VerticalWipeNode_SetAfterHorizontalNode_ChecksVerticalAndKeepsBoth()
  {
    const auto horizontalNode = CreateNode(1);
    const auto verticalNode = CreateNode(2);

    m_Widget->SetNode(horizontalNode);
    m_Widget->SetNode(verticalNode);

    CPPUNIT_ASSERT_MESSAGE("The radios show the wipe style of the new node", this->GetRadio("radioWipeV")->isChecked());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The new node keeps its wipe style", 2u, GetWipeStyle(*verticalNode));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The former node keeps its wipe style", 1u, GetWipeStyle(*horizontalNode));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkRegEvalSettingsWidget)
