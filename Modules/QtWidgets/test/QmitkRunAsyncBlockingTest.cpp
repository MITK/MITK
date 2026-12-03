/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkRun.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QApplication>
#include <QProgressDialog>
#include <QPushButton>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <stdexcept>

namespace
{
  QProgressDialog* FindProgressDialog()
  {
    for (auto* widget : QApplication::topLevelWidgets())
    {
      if (auto* dialog = qobject_cast<QProgressDialog*>(widget); nullptr != dialog && dialog->isVisible())
        return dialog;
    }

    return nullptr;
  }
}

class QmitkRunAsyncBlockingTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkRunAsyncBlockingTestSuite);
  MITK_TEST(Cancel_AsksTheTaskOnceAndWaitsForIt_Success);
  MITK_TEST(TaskThatEnds_IsNotAskedToCancel_Success);
  MITK_TEST(WithoutCancel_DialogHasNoCancelButton_Success);
  CPPUNIT_TEST_SUITE_END();

public:
  void setUp() override { EnsureQApplication(); }

  void Cancel_AsksTheTaskOnceAndWaitsForIt_Success()
  {
    std::atomic<int> asked = 0;
    auto clicked = false;
    auto stayedUp = false;

    // Fires from inside the wait. A second click must not ask again.
    QTimer::singleShot(100, qApp, [&]()
      {
        auto* dialog = FindProgressDialog();
        auto* button = nullptr != dialog ? dialog->findChild<QPushButton*>() : nullptr;

        if (nullptr == button)
          return;

        clicked = true;
        button->click();
        button->click();
        stayedUp = dialog->isVisible();
      });

    const auto task = [&asked]()
      {
        // Gives up after 10 s, so that a cancel that never arrives fails the
        // test instead of hanging it.
        for (int i = 0; i < 1000 && 0 == asked; ++i)
          QThread::msleep(10);

        QThread::msleep(100);
        throw std::runtime_error("Cancelled.");
      };

    CPPUNIT_ASSERT_THROW(QmitkRunAsyncBlocking(nullptr, "Test", "Working...", task, [&asked]() { ++asked; }),
                         std::runtime_error);

    CPPUNIT_ASSERT_MESSAGE("The dialog has to have a Cancel button", clicked);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Cancel asks the task once", 1, asked.load());
    CPPUNIT_ASSERT_MESSAGE("The dialog has to stay up until the task has ended", stayedUp);
  }

  void TaskThatEnds_IsNotAskedToCancel_Success()
  {
    auto asked = 0;

    QmitkRunAsyncBlocking(nullptr, "Test", "Working...", []() { QThread::msleep(100); }, [&asked]() { ++asked; });

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Closing the dialog after the task must not ask it to cancel", 0, asked);
  }

  void WithoutCancel_DialogHasNoCancelButton_Success()
  {
    auto found = false;
    auto hasButton = true;

    QTimer::singleShot(50, qApp, [&]()
      {
        auto* dialog = FindProgressDialog();
        found = nullptr != dialog;
        hasButton = found && nullptr != dialog->findChild<QPushButton*>();
      });

    QmitkRunAsyncBlocking(nullptr, "Test", "Working...", []() { QThread::msleep(200); });

    CPPUNIT_ASSERT_MESSAGE("The dialog has to be up during the task", found);
    CPPUNIT_ASSERT_MESSAGE("A task that cannot be cancelled gets no Cancel button", !hasButton);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkRunAsyncBlocking)
