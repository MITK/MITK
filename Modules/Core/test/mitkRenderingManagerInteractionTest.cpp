/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkRenderingManager.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <vtkRenderWindow.h>
#include <vtkSmartPointer.h>

namespace
{
  class InteractionTestingRenderingManager : public mitk::RenderingManager
  {
  public:
    mitkClassMacro(InteractionTestingRenderingManager, mitk::RenderingManager);
    itkFactorylessNewMacro(Self);

    using mitk::RenderingManager::EndInteraction;

    void SetHasInteractionTimer(bool hasInteractionTimer)
    {
      m_HasInteractionTimer = hasInteractionTimer;
    }

  protected:
    void GenerateRenderingRequestEvent() override
    {
    }

    bool RestartInteractionTimer() override
    {
      return m_HasInteractionTimer;
    }

  private:
    bool m_HasInteractionTimer = true;
  };
}

class mitkRenderingManagerInteractionTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRenderingManagerInteractionTestSuite);
  MITK_TEST(ContinueInteraction_NoTimer_NotInteracting);
  MITK_TEST(ContinueInteraction_Timer_Interacting);
  MITK_TEST(EndInteraction_WindowQueued_UpdateRequested);
  MITK_TEST(EndInteraction_NothingQueued_NoUpdateRequested);
  MITK_TEST(RequestUpdateAfterInteraction_NotInteracting_NothingQueued);
  MITK_TEST(RequestUpdateAfterInteraction_UnregisteredWindow_NothingQueued);
  MITK_TEST(RemoveRenderWindow_WindowQueued_NoUpdateAfterReAdd);
  CPPUNIT_TEST_SUITE_END();

  InteractionTestingRenderingManager::Pointer m_RenderingManager;
  vtkSmartPointer<vtkRenderWindow> m_RenderWindow;

public:
  void setUp() override
  {
    m_RenderingManager = InteractionTestingRenderingManager::New();
    m_RenderWindow = vtkSmartPointer<vtkRenderWindow>::New();
    m_RenderingManager->AddRenderWindow(m_RenderWindow);
  }

  void tearDown() override
  {
    m_RenderingManager->RemoveRenderWindow(m_RenderWindow);
    m_RenderingManager = nullptr;
    m_RenderWindow = nullptr;
  }

  void ContinueInteraction_NoTimer_NotInteracting()
  {
    m_RenderingManager->SetHasInteractionTimer(false);
    m_RenderingManager->ContinueInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsInteracting());

    m_RenderingManager->RequestUpdateAfterInteraction(m_RenderWindow);
    m_RenderingManager->EndInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsUpdateRequested(m_RenderWindow));
  }

  void ContinueInteraction_Timer_Interacting()
  {
    m_RenderingManager->ContinueInteraction();

    CPPUNIT_ASSERT(m_RenderingManager->IsInteracting());
  }

  void EndInteraction_WindowQueued_UpdateRequested()
  {
    m_RenderingManager->ContinueInteraction();
    m_RenderingManager->RequestUpdateAfterInteraction(m_RenderWindow);

    CPPUNIT_ASSERT(!m_RenderingManager->IsUpdateRequested(m_RenderWindow));

    m_RenderingManager->EndInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsInteracting());
    CPPUNIT_ASSERT(m_RenderingManager->IsUpdateRequested(m_RenderWindow));
  }

  void EndInteraction_NothingQueued_NoUpdateRequested()
  {
    m_RenderingManager->ContinueInteraction();
    m_RenderingManager->EndInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsInteracting());
    CPPUNIT_ASSERT(!m_RenderingManager->IsUpdateRequested(m_RenderWindow));
  }

  void RequestUpdateAfterInteraction_NotInteracting_NothingQueued()
  {
    m_RenderingManager->RequestUpdateAfterInteraction(m_RenderWindow);
    m_RenderingManager->ContinueInteraction();
    m_RenderingManager->EndInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsUpdateRequested(m_RenderWindow));
  }

  void RequestUpdateAfterInteraction_UnregisteredWindow_NothingQueued()
  {
    auto renderWindow = vtkSmartPointer<vtkRenderWindow>::New();

    m_RenderingManager->ContinueInteraction();
    m_RenderingManager->RequestUpdateAfterInteraction(renderWindow);

    // Registered afterwards, as a new window at a reused address would be.
    m_RenderingManager->AddRenderWindow(renderWindow);
    m_RenderingManager->EndInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsUpdateRequested(renderWindow));

    m_RenderingManager->RemoveRenderWindow(renderWindow);
  }

  void RemoveRenderWindow_WindowQueued_NoUpdateAfterReAdd()
  {
    m_RenderingManager->ContinueInteraction();
    m_RenderingManager->RequestUpdateAfterInteraction(m_RenderWindow);
    m_RenderingManager->RemoveRenderWindow(m_RenderWindow);
    m_RenderingManager->AddRenderWindow(m_RenderWindow);
    m_RenderingManager->EndInteraction();

    CPPUNIT_ASSERT(!m_RenderingManager->IsUpdateRequested(m_RenderWindow));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRenderingManagerInteraction)
