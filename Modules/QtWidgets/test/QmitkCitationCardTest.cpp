/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkCitationCard.h>
#include <QmitkLinkHandler.h>

#include <mitkException.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QCoreApplication>
#include <QToolButton>

#include <memory>

/**
 * The closed keys are process-wide, so every test uses keys of its own.
 */
class QmitkCitationCardTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkCitationCardTestSuite);

  MITK_TEST(Create_AsksToCiteTheNamedMethod);
  MITK_TEST(Create_ListsSeveralCitations);
  MITK_TEST(Create_EscapesTheName);
  MITK_TEST(CreateWithRequest_ShowsTheRequest);
  MITK_TEST(Card_IsAClosableHint);
  MITK_TEST(Create_AfterTheCardWasClosed_GivesNoCardForItsKey);
  MITK_TEST(Card_OpensItsLinksInTheApplication);
  MITK_TEST(Create_WithoutCitation_Throws);
  MITK_TEST(CreateWithRequest_WithoutRequest_Throws);

  CPPUNIT_TEST_SUITE_END();

  static std::unique_ptr<QmitkCitationCard> CreateCard(const QString& key, const std::vector<QmitkCitationCard::Citation>& citations)
  {
    return std::unique_ptr<QmitkCitationCard>(QmitkCitationCard::Create(key, QStringLiteral("Method"), citations));
  }

  static QmitkCitationCard::Citation MakeCitation(int number)
  {
    return { QStringLiteral("Author%1 et al., 2026").arg(number), QStringLiteral("https://doi.org/10.0/%1").arg(number) };
  }

public:
  void setUp() override
  {
    // The module activator installs the link handler, so it is not installed here.
    EnsureQApplication();
  }

  void tearDown() override
  {
    QmitkLinkHandler::RemoveRoute("test");
  }

  void Create_AsksToCiteTheNamedMethod()
  {
    const auto card = CreateCard("asks", { MakeCitation(1) });
    const auto message = card->GetMessage();

    CPPUNIT_ASSERT_MESSAGE(message.toStdString(), message.contains(
      "If you use Method in a publication, please cite "
      "<a href=\"https://doi.org/10.0/1\" title=\"Author1 et al., 2026: doi.org/10.0/1\">[1]</a>."));
    CPPUNIT_ASSERT_MESSAGE(message.toStdString(), message.contains(
      "Also, please follow MITK's <a href=\"mitk:welcome/contribute\""));
  }

  void Create_ListsSeveralCitations()
  {
    const auto two = CreateCard("two", { MakeCitation(1), MakeCitation(2) })->GetMessage();
    CPPUNIT_ASSERT_MESSAGE(two.toStdString(), two.contains("[1]</a> and <a href=\"https://doi.org/10.0/2\""));

    const auto three = CreateCard("three", { MakeCitation(1), MakeCitation(2), MakeCitation(3) })->GetMessage();
    CPPUNIT_ASSERT_MESSAGE(three.toStdString(), three.contains("[1]</a>, <a href=\"https://doi.org/10.0/2\""));
    CPPUNIT_ASSERT_MESSAGE(three.toStdString(), three.contains("[2]</a>, and <a href=\"https://doi.org/10.0/3\""));
  }

  void Create_EscapesTheName()
  {
    const std::unique_ptr<QmitkCitationCard> card(QmitkCitationCard::Create("escapes", "A<B>", { MakeCitation(1) }));
    const auto message = card->GetMessage();

    CPPUNIT_ASSERT_MESSAGE(message.toStdString(), message.contains("If you use A&lt;B&gt; in a publication"));
  }

  void CreateWithRequest_ShowsTheRequest()
  {
    const QString request("Please cite <a href=\"https://example.org\">this</a> and that.");
    const std::unique_ptr<QmitkCitationCard> card(QmitkCitationCard::CreateWithRequest("request", request));
    const auto message = card->GetMessage();

    CPPUNIT_ASSERT_MESSAGE(message.toStdString(), message.contains(request));
    CPPUNIT_ASSERT_MESSAGE(message.toStdString(), !message.contains("If you use"));
    CPPUNIT_ASSERT_MESSAGE(message.toStdString(), message.contains("Also, please follow MITK's"));
  }

  void Card_IsAClosableHint()
  {
    const auto card = CreateCard("hint", { MakeCitation(1) });

    CPPUNIT_ASSERT(QmitkInfoCard::Severity::Hint == card->GetSeverity());
    CPPUNIT_ASSERT(card->IsClosable());
  }

  void Create_AfterTheCardWasClosed_GivesNoCardForItsKey()
  {
    auto card = CreateCard("closed", { MakeCitation(1) });
    CPPUNIT_ASSERT(nullptr != card);

    auto* closeButton = card->findChild<QToolButton*>();
    CPPUNIT_ASSERT(nullptr != closeButton);
    closeButton->click();

    CPPUNIT_ASSERT_MESSAGE("a closed card is not created again", nullptr == CreateCard("closed", { MakeCitation(1) }));
    CPPUNIT_ASSERT_MESSAGE("nor with a request", nullptr == QmitkCitationCard::CreateWithRequest("closed", "Please cite it."));
    CPPUNIT_ASSERT_MESSAGE("another key still gets its card", nullptr != CreateCard("open", { MakeCitation(1) }));
  }

  void Card_OpensItsLinksInTheApplication()
  {
    QString argument;
    QmitkLinkHandler::AddRoute("test", [&argument](const QString& value) {
      argument = value;
      return true;
    });

    const auto card = CreateCard("links", { MakeCitation(1) });
    emit card->LinkActivated("mitk:test/argument");
    QCoreApplication::processEvents();

    CPPUNIT_ASSERT_EQUAL(std::string("argument"), argument.toStdString());
  }

  void Create_WithoutCitation_Throws()
  {
    CPPUNIT_ASSERT_THROW(CreateCard("none", {}), mitk::Exception);
  }

  void CreateWithRequest_WithoutRequest_Throws()
  {
    CPPUNIT_ASSERT_THROW(QmitkCitationCard::CreateWithRequest("empty", QString()), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkCitationCard)
