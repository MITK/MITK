/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkMitkWorkbenchIntroPart.h"

#include "QmitkWelcomeContributePage.h"
#include "QmitkWelcomePalette.h"
#include "QmitkWelcomePersonalizationPage.h"
#include "QmitkWelcomeRecentDataPage.h"
#include "QmitkWelcomeText.h"
#include "QmitkWelcomeTipsPage.h"

#include <berryIWorkbenchWindow.h>

#include <QmitkIconTheme.h>

#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSizePolicy>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
  // The header, tabs, and cards are native widgets. The dark theme sets
  // "QWidget { background-color: #2d2d30 }", which would tint every container
  // in this subtree, so reset all descendants to transparent (they then show
  // the #welcomeContent background) and repaint only the panels via two-ID
  // selectors that outrank both the reset and the theme rule.
  QString CreateStyleSheet(const QmitkWelcomePalette& palette)
  {
    return QString(
      "#welcomeContent { background-color: %1; }"
      "#welcomeContent QWidget { background-color: transparent; }"
      "#welcomeContent QLabel, #welcomeContent QRadioButton { color: %3; font-size: 16px; }"
      "#welcomeContent #mutedLabel { color: %4; }"
      "QLabel#welcomeH1 { font-size: 32px; font-weight: bold; }"
      "#welcomeContent #cardTitle { font-size: 20px; font-weight: bold; }"
      "#welcomeContent #tipsBox, #welcomeContent #welcomeCard { background-color: %2; border-radius: 16px; }"
      "#welcomeContent #optionList { background-color: %6; border-radius: 8px; }"
      "#welcomeContent #nextTipButton, #welcomeContent #cardButton { background-color: %2; border: 2px solid %3;"
      " border-radius: 8px; color: %3; font-size: 18px; padding: 6px 14px; }"
      "#welcomeContent #nextTipButton:hover, #welcomeContent #cardButton:hover { background-color: %3; color: %2; }"
      // Inverting the colors on hover like the other buttons would put the
      // accent-colored icon on a background it barely stands out from.
      "#welcomeContent #openFileButton { background-color: %2; border: 2px solid %3; border-radius: 8px;"
      " color: %3; font-size: 20px; icon-size: 24px; padding: 10px 20px; }"
      "#welcomeContent #openFileButton[large=\"true\"] { border-radius: 12px; font-size: 30px; icon-size: 36px;"
      " padding: 15px 30px; }"
      "#welcomeContent #openFileButton:hover { background-color: %6; border-color: %5; }"
      "#welcomeContent #clearButton { border: 1px solid %4; border-radius: 4px; color: %4;"
      " font-size: 14px; padding: 2px 10px; }"
      "#welcomeContent #clearButton:hover { border-color: %3; color: %3; }"
      "#welcomeContent #clearButton:disabled { border-color: transparent; }"
      "#welcomeContent QListWidget { font-size: 16px; }"
      "#welcomeContent QTabWidget::pane { border: none; }"
      "#welcomeContent QTabWidget::tab-bar { alignment: center; }"
      "#welcomeContent QTabBar::tab { background-color: transparent; border: none;"
      " border-bottom: 3px solid transparent; color: %4; font-size: 18px; padding: 6px 4px; margin: 0 12px; }"
      "#welcomeContent QTabBar::tab:selected { border-bottom-color: %5; color: %3; }"
      "#welcomeContent QTabBar::tab:!selected:hover { color: %3; }")
      .arg(palette.Page.name(), palette.Card.name(), palette.Text.name(), palette.MutedText.name(), palette.Accent.name(), palette.Cell.name());
  }

  // MITK has no themed-link helper and the default anchor color is a blue that
  // reads poorly on the dark panel, so color the link text via an inline span
  // (setting QPalette::Link is overridden by the global theme style sheet).
  QString CreateLinksText(const QmitkWelcomePalette& palette)
  {
    return QmitkWelcomeTextWithLineHeight(QString(
      "<small>The MITK Workbench is developed at the "
      "<a href=\"https://www.dkfz.de\"><span style=\"color:%1;\">&#8618; German Cancer Research Center (DKFZ)</span></a>.<br>"
      "It is based on the free open source "
      "<a href=\"https://www.mitk.org\"><span style=\"color:%1;\">&#8618; Medical Imaging Interaction Toolkit (MITK)</span></a>."
      "</small>")
      .arg(palette.Text.name()));
  }

  QLabel* CreateLabel(const QString& text, const QString& objectName = QString())
  {
    auto* label = new QLabel(text);
    label->setWordWrap(true);

    if (!objectName.isEmpty())
      label->setObjectName(objectName);

    return label;
  }

  // The names of the pages for SelectPage(), in the order of their tabs.
  const QStringList PageNames = { "recent", "personalization", "contribute", "tips" };

  // The icons of the tabs before the tips, in the order of their tabs.
  const QStringList TabIconPaths = {
    ":/org.mitk.gui.qt.welcomescreen/img/tabs/recent.svg",
    ":/org.mitk.gui.qt.welcomescreen/img/tabs/personalization.svg",
    ":/org.mitk.gui.qt.welcomescreen/img/tabs/contribute.svg"
  };
}

QmitkMitkWorkbenchIntroPart::QmitkMitkWorkbenchIntroPart()
  : m_Content(nullptr),
    m_Links(nullptr),
    m_TipsPage(nullptr),
    m_RecentDataPage(nullptr),
    m_ContributePage(nullptr)
{
}

void QmitkMitkWorkbenchIntroPart::CreateQtPartControl(QWidget* parent)
{
  const auto palette = QmitkWelcomePalette::GetCurrent();

  m_Content = new QWidget;
  m_Content->setObjectName("welcomeContent");
  m_Content->setAttribute(Qt::WA_StyledBackground, true);

  auto* column = new QWidget;
  column->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  column->setMaximumWidth(1000);

  auto* centering = new QHBoxLayout(m_Content);
  centering->setContentsMargins(16, 16, 16, 16);
  centering->addStretch(1);
  centering->addWidget(column, 1000);
  centering->addStretch(1);

  auto* columnLayout = new QVBoxLayout(column);
  columnLayout->setContentsMargins(0, 0, 0, 0);
  columnLayout->setSpacing(16);

  columnLayout->addWidget(CreateLabel("Welcome to the MITK Workbench!", "welcomeH1"));
  auto* description = CreateLabel(QmitkWelcomeTextWithLineHeight(
    "Load and view medical images from all kinds of imaging modalities like X-ray, US, CT, "
    "MRI, and many more. Use our tools to efficiently create segmentations, measure anatomical "
    "structures, inspect image statistics, or register multiple images to each other."));
  description->setTextFormat(Qt::RichText);
  columnLayout->addWidget(description);

  m_Links = CreateLabel(QString());
  m_Links->setTextFormat(Qt::RichText);
  m_Links->setOpenExternalLinks(true);
  QmitkWelcomeShowLinkTargets(m_Links);
  columnLayout->addWidget(m_Links);

  m_TipsPage = new QmitkWelcomeTipsPage(palette);
  auto* personalizationPage = new QmitkWelcomePersonalizationPage;
  m_RecentDataPage = new QmitkWelcomeRecentDataPage(this->GetIntroSite()->GetWorkbenchWindow(), palette);
  m_ContributePage = new QmitkWelcomeContributePage(palette);

  auto* tabs = new QTabWidget;
  tabs->setIconSize(QSize(20, 20));
  m_Tabs = tabs;

  for (auto* page : std::initializer_list<QWidget*>{ m_RecentDataPage, personalizationPage, m_ContributePage, m_TipsPage })
    page->setContentsMargins(0, 16, 0, 0);

  // The first tab is the one shown when no link asks for another.
  tabs->addTab(m_RecentDataPage, "Recent data");
  tabs->addTab(personalizationPage, "Personalization");
  tabs->addTab(m_ContributePage, "Feedback && Contribution");

  // The tips are never shown first, so only their tab icon has the accent color.
  tabs->addTab(m_TipsPage, QmitkIconTheme::GetIcon(QStringLiteral(":/org.mitk.gui.qt.welcomescreen/img/tips/lightbulb.svg")), "Tips");

  if (m_PendingPage != -1)
  {
    tabs->setCurrentIndex(m_PendingPage);
    m_PendingPage = -1;
  }

  this->UpdateTabIcons();
  connect(tabs, &QTabWidget::currentChanged, this, &QmitkMitkWorkbenchIntroPart::UpdateTabIcons);

  columnLayout->addWidget(tabs);
  columnLayout->addStretch(1);

  // Only kicks in for windows too small to show everything at once.
  auto* scrollArea = new QScrollArea;
  scrollArea->setFrameShape(QFrame::NoFrame);
  scrollArea->setWidgetResizable(true);
  scrollArea->setWidget(m_Content);

  auto* layout = new QVBoxLayout(parent);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(scrollArea);

  m_Content->setStyleSheet(CreateStyleSheet(palette));
  m_Links->setText(CreateLinksText(palette));

  connect(QmitkIconTheme::GetInstance(), &QmitkIconTheme::Changed, this, &QmitkMitkWorkbenchIntroPart::ApplyTheme);
}

void QmitkMitkWorkbenchIntroPart::StandbyStateChanged(bool /*standby*/)
{
}

void QmitkMitkWorkbenchIntroPart::SetFocus()
{
}

bool QmitkMitkWorkbenchIntroPart::SelectPage(const QString& name)
{
  const auto index = PageNames.indexOf(name);

  if (index == -1)
    return false;

  if (m_Tabs.isNull())
  {
    m_PendingPage = index;
  }
  else
  {
    m_Tabs->setCurrentIndex(index);
  }

  return true;
}

void QmitkMitkWorkbenchIntroPart::ApplyTheme()
{
  if (m_Content.isNull())
    return;

  const auto palette = QmitkWelcomePalette::GetCurrent();

  m_Content->setStyleSheet(CreateStyleSheet(palette));
  m_Links->setText(CreateLinksText(palette));
  m_TipsPage->SetPalette(palette);
  m_RecentDataPage->SetPalette(palette);
  m_ContributePage->SetPalette(palette);
  this->UpdateTabIcons();
}

void QmitkMitkWorkbenchIntroPart::UpdateTabIcons()
{
  const auto palette = QmitkWelcomePalette::GetCurrent();
  const auto currentIndex = m_Tabs->currentIndex();

  // The icons take the color of their tab name, which the style sheet mutes
  // unless the tab is selected.
  for (int i = 0; i < TabIconPaths.size(); ++i)
  {
    QFile file(TabIconPaths[i]);

    if (!file.open(QIODevice::ReadOnly))
      continue;

    const auto& color = i == currentIndex
      ? palette.Text
      : palette.MutedText;

    m_Tabs->setTabIcon(i, QmitkIconTheme::GetIcon(file.readAll(), color.name()));
  }
}
