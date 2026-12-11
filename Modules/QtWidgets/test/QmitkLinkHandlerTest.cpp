/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkLinkHandler.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QUrl>

/**
 * Links of the "mitk" scheme reach their route through QDesktopServices, like
 * the links of labels, or through QmitkLinkHandler::Open(), like the buttons
 * that wait for a dialog of the route. None of them may end up at the
 * operating system, which does not know the scheme.
 */
class QmitkLinkHandlerTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkLinkHandlerTestSuite);

  MITK_TEST(OpenUrl_PassesTheRestOfThePathAsArgument);
  MITK_TEST(OpenUrl_WithoutArgument_PassesAnEmptyArgument);
  MITK_TEST(OpenUrl_WithoutRoute_StaysInTheApplication);
  MITK_TEST(OpenUrl_WhileARouteRuns_ReachesTheRoute);
  MITK_TEST(Open_OpensRightAway);
  MITK_TEST(RemoveRoute_StopsOpeningItsLinks);

  CPPUNIT_TEST_SUITE_END();

  QString m_Argument;
  int m_Calls = 0;

  void AddTestRoute()
  {
    QmitkLinkHandler::AddRoute("test", [this](const QString& argument) {
      m_Argument = argument;
      ++m_Calls;
      return true;
    });
  }

  /** The route opens the link once the call returned and the application processes its events. */
  static bool OpenUrl(const QString& url)
  {
    const auto handled = QDesktopServices::openUrl(QUrl(url));
    QCoreApplication::processEvents();
    return handled;
  }

public:
  void setUp() override
  {
    // The module activator installs the handler, so it is not installed here.
    EnsureQApplication();

    m_Argument.clear();
    m_Calls = 0;
  }

  void tearDown() override
  {
    QmitkLinkHandler::RemoveRoute("test");
    QmitkLinkHandler::RemoveRoute("dialog");
  }

  /** Preference page IDs are mixed case and contain dots, which a host of a URL would not keep. */
  void OpenUrl_PassesTheRestOfThePathAsArgument()
  {
    this->AddTestRoute();

    CPPUNIT_ASSERT(OpenUrl("mitk:test/org.mitk.SomePage/More"));
    CPPUNIT_ASSERT_EQUAL(1, m_Calls);
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk.SomePage/More"), m_Argument.toStdString());
  }

  void OpenUrl_WithoutArgument_PassesAnEmptyArgument()
  {
    this->AddTestRoute();

    CPPUNIT_ASSERT(OpenUrl("mitk:test"));
    CPPUNIT_ASSERT_EQUAL(1, m_Calls);
    CPPUNIT_ASSERT(m_Argument.isEmpty());
  }

  /** The handler takes the link, so that it is not passed on to the operating system. */
  void OpenUrl_WithoutRoute_StaysInTheApplication()
  {
    CPPUNIT_ASSERT(OpenUrl("mitk:unknown/argument"));
  }

  /**
   * A route that opens a modal dialog runs an event loop, in which the dialog
   * may open another link. QDesktopServices passes links to the operating
   * system while a handler runs, so the handler must have returned by then.
   */
  void OpenUrl_WhileARouteRuns_ReachesTheRoute()
  {
    this->AddTestRoute();

    QmitkLinkHandler::AddRoute("dialog", [](const QString&) {
      const auto handled = QDesktopServices::openUrl(QUrl("mitk:test/from-dialog"));
      QCoreApplication::processEvents();
      return handled;
    });

    CPPUNIT_ASSERT(OpenUrl("mitk:dialog"));
    CPPUNIT_ASSERT_EQUAL(1, m_Calls);
    CPPUNIT_ASSERT_EQUAL(std::string("from-dialog"), m_Argument.toStdString());
  }

  /** Callers that wait for a dialog of the route rely on it being closed on return. */
  void Open_OpensRightAway()
  {
    this->AddTestRoute();

    QmitkLinkHandler::Open(QUrl("mitk:test/argument"));

    CPPUNIT_ASSERT_EQUAL(1, m_Calls);
    CPPUNIT_ASSERT_EQUAL(std::string("argument"), m_Argument.toStdString());
  }

  void RemoveRoute_StopsOpeningItsLinks()
  {
    this->AddTestRoute();
    QmitkLinkHandler::RemoveRoute("test");

    CPPUNIT_ASSERT(OpenUrl("mitk:test/argument"));
    CPPUNIT_ASSERT_EQUAL(0, m_Calls);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkLinkHandler)
