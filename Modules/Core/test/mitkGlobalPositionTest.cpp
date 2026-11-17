/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkGlobalPosition.h>
#include <mitkRenderingManager.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkCommand.h>

class mitkGlobalPositionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkGlobalPositionTestSuite);
  MITK_TEST(New_BothPointsAtOrigin);
  MITK_TEST(Set_OriginValues_SetWithoutNotification);
  MITK_TEST(Set_NewValues_StoredAndNotifiedOnce);
  MITK_TEST(Set_EqualValues_NotNotified);
  MITK_TEST(Set_OnlyCursorChanged_Notified);
  MITK_TEST(Set_OnlyCutPointChanged_Notified);
  MITK_TEST(RenderingManager_OwnsOneInstance);
  CPPUNIT_TEST_SUITE_END();

  mitk::GlobalPosition::Pointer m_Position;
  unsigned int m_Notifications = 0;

public:
  void setUp() override
  {
    m_Position = mitk::GlobalPosition::New();
    m_Notifications = 0;

    auto command = itk::SimpleMemberCommand<mitkGlobalPositionTestSuite>::New();
    command->SetCallbackFunction(this, &mitkGlobalPositionTestSuite::OnModified);
    m_Position->AddObserver(itk::ModifiedEvent(), command);
  }

  void tearDown() override
  {
    m_Position = nullptr;
  }

  void OnModified()
  {
    ++m_Notifications;
  }

  static mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  void New_BothPointsAtOrigin()
  {
    const auto origin = MakePoint(0.0, 0.0, 0.0);

    CPPUNIT_ASSERT(origin == m_Position->GetCutPoint());
    CPPUNIT_ASSERT(origin == m_Position->GetCursor());
    CPPUNIT_ASSERT_MESSAGE("Nobody has set it yet", !m_Position->IsSet());
  }

  void Set_OriginValues_SetWithoutNotification()
  {
    const auto origin = MakePoint(0.0, 0.0, 0.0);

    m_Position->Set(origin, origin);

    CPPUNIT_ASSERT_MESSAGE("Set, although the values did not change", m_Position->IsSet());
    CPPUNIT_ASSERT_EQUAL(0u, m_Notifications);
  }

  void Set_NewValues_StoredAndNotifiedOnce()
  {
    const auto cutPoint = MakePoint(1.0, 2.0, 3.0);
    const auto cursor = MakePoint(4.0, 5.0, 6.0);

    m_Position->Set(cutPoint, cursor);

    CPPUNIT_ASSERT(cutPoint == m_Position->GetCutPoint());
    CPPUNIT_ASSERT(cursor == m_Position->GetCursor());
    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
  }

  void Set_EqualValues_NotNotified()
  {
    const auto cutPoint = MakePoint(1.0, 2.0, 3.0);
    const auto cursor = MakePoint(4.0, 5.0, 6.0);
    m_Position->Set(cutPoint, cursor);
    m_Notifications = 0;

    m_Position->Set(cutPoint, cursor);

    CPPUNIT_ASSERT_EQUAL(0u, m_Notifications);
  }

  void Set_OnlyCursorChanged_Notified()
  {
    const auto cutPoint = MakePoint(1.0, 2.0, 3.0);
    m_Position->Set(cutPoint, cutPoint);
    m_Notifications = 0;

    const auto cursor = MakePoint(1.0, 2.0, 3.5);
    m_Position->Set(cutPoint, cursor);

    CPPUNIT_ASSERT(cutPoint == m_Position->GetCutPoint());
    CPPUNIT_ASSERT(cursor == m_Position->GetCursor());
    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
  }

  void Set_OnlyCutPointChanged_Notified()
  {
    const auto cursor = MakePoint(1.0, 2.0, 3.0);
    m_Position->Set(cursor, cursor);
    m_Notifications = 0;

    const auto cutPoint = MakePoint(1.0, 2.0, 6.0);
    m_Position->Set(cutPoint, cursor);

    CPPUNIT_ASSERT(cutPoint == m_Position->GetCutPoint());
    CPPUNIT_ASSERT(cursor == m_Position->GetCursor());
    CPPUNIT_ASSERT_EQUAL(1u, m_Notifications);
  }

  void RenderingManager_OwnsOneInstance()
  {
    auto* renderingManager = mitk::RenderingManager::GetInstance();
    auto* globalPosition = renderingManager->GetGlobalPosition();

    CPPUNIT_ASSERT(nullptr != globalPosition);
    CPPUNIT_ASSERT(globalPosition == renderingManager->GetGlobalPosition());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkGlobalPosition)
