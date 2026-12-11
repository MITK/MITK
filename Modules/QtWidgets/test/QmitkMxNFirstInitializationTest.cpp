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
#include <QmitkRenderWindowWidget.h>

#include <mitkGlobalPosition.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingManager.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itkCommand.h>

#include <cmath>
#include <memory>

/**
 * The first initialization of an MxN editor while nothing has set the application's global
 * position yet. The global position lives as long as the rendering manager and cannot be
 * unset, so this suite runs in a process of its own and holds a single test.
 */
class QmitkMxNFirstInitializationTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNFirstInitializationTestSuite);
  MITK_TEST(FirstOwnFit_StartsTheGlobalPositionOnceWithTheCursorOnIt);
  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  std::unique_ptr<QmitkMxNMultiWidget> m_Editor;
  unsigned int m_Notifications = 0;

public:
  void setUp() override
  {
    EnsureQApplication();
    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_Editor = std::make_unique<QmitkMxNMultiWidget>();
    m_Editor->SetDataStorage(m_DataStorage);
    m_Editor->InitializeMultiWidget();
    m_Editor->SetLayout(1, 1);
  }

  void tearDown() override
  {
    m_Editor.reset();
    m_DataStorage = nullptr;
  }

  void OnGlobalPositionModified()
  {
    ++m_Notifications;
  }

  void FirstOwnFit_StartsTheGlobalPositionOnceWithTheCursorOnIt()
  {
    const auto cellId = QmitkMxNTest::CellId(0);
    m_Editor->SetViewDirection(cellId, mitk::AnatomicalPlane::Axial);
    const auto sliceLink = m_Editor->GetSyncLink(cellId, QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the only cell is an axial member of 'global'",
                           sliceLink.has_value() && "global" == sliceLink->group);

    // An even column and row count puts the geometry's center between two sagittal and two
    // coronal slices; an axial-only fit snaps it in z alone. The origin keeps the never-set cut
    // point (the world origin) off the middle slice.
    auto image = mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 12, 1.0f, 2.0f, 3.0f);
    mitk::Point3D origin;
    origin[0] = -20.0;
    origin[1] = 35.0;
    origin[2] = 100.0;
    image->GetGeometry()->SetOrigin(origin);

    auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
    CPPUNIT_ASSERT_MESSAGE("Fixture: nothing has set the global position yet", !globalPosition->IsSet());

    auto command = itk::SimpleMemberCommand<QmitkMxNFirstInitializationTestSuite>::New();
    command->SetCallbackFunction(this, &QmitkMxNFirstInitializationTestSuite::OnGlobalPositionModified);
    const auto tag = globalPosition->AddObserver(itk::ModifiedEvent(), command);
    struct RemoveObserver
    {
      mitk::GlobalPosition* position;
      unsigned long tag;
      ~RemoveObserver() { position->RemoveObserver(tag); }
    } removeObserver{ globalPosition, tag };
    m_Notifications = 0;

    m_Editor->SetActiveRenderWindowWidget(m_Editor->GetRenderWindowWidget(cellId));
    m_Editor->InitializeViews(image->GetTimeGeometry(), true);

    CPPUNIT_ASSERT_MESSAGE("The first fit starts the global position", globalPosition->IsSet());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The start notifies once", 1u, m_Notifications);
    CPPUNIT_ASSERT_MESSAGE("The first initialization puts the cursor on the cut point",
                           globalPosition->GetCursor() == globalPosition->GetCutPoint());

    mitk::Point3D index;
    image->GetGeometry()->WorldToIndex(globalPosition->GetCutPoint(), index);
    for (int axis = 0; axis < 3; ++axis)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cut point lies on a slice centre on every axis",
                                           std::round(index[axis]), index[axis], 1e-6);
    }
    QmitkMxNTest::AssertGroupInvariant(*m_Editor);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNFirstInitialization)
