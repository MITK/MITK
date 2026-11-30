/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkMAPAlgorithmHelper.h>
#include <mitkRegEvaluationObject.h>

class mitkRegEvaluationObjectTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegEvaluationObjectTestSuite);
  MITK_TEST(RefersTo_MovingTargetAndRegistrationNodes);
  MITK_TEST(RefersTo_NotToOtherNodes);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataNode::Pointer m_MovingNode;
  mitk::DataNode::Pointer m_TargetNode;
  mitk::DataNode::Pointer m_RegistrationNode;
  mitk::RegEvaluationObject::Pointer m_Evaluation;

public:
  void setUp() override
  {
    m_MovingNode = mitk::DataNode::New();
    m_TargetNode = mitk::DataNode::New();
    m_RegistrationNode = mitk::DataNode::New();
    m_RegistrationNode->SetData(mitk::GenerateIdentityRegistration3D());

    m_Evaluation = mitk::RegEvaluationObject::New();
    m_Evaluation->SetRegistration(dynamic_cast<mitk::MAPRegistrationWrapper*>(m_RegistrationNode->GetData()));
    m_Evaluation->SetMovingNode(m_MovingNode);
    m_Evaluation->SetTargetNode(m_TargetNode);
  }

  void tearDown() override
  {
    m_Evaluation = nullptr;
    m_RegistrationNode = nullptr;
    m_TargetNode = nullptr;
    m_MovingNode = nullptr;
  }

  void RefersTo_MovingTargetAndRegistrationNodes()
  {
    CPPUNIT_ASSERT(m_Evaluation->RefersTo(m_MovingNode));
    CPPUNIT_ASSERT(m_Evaluation->RefersTo(m_TargetNode));
    CPPUNIT_ASSERT(m_Evaluation->RefersTo(m_RegistrationNode));
  }

  void RefersTo_NotToOtherNodes()
  {
    CPPUNIT_ASSERT(!m_Evaluation->RefersTo(nullptr));
    CPPUNIT_ASSERT(!m_Evaluation->RefersTo(mitk::DataNode::New()));

    auto otherRegistrationNode = mitk::DataNode::New();
    otherRegistrationNode->SetData(mitk::GenerateIdentityRegistration3D());
    CPPUNIT_ASSERT(!m_Evaluation->RefersTo(otherRegistrationNode));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegEvaluationObject)
