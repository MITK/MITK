/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/


#ifndef QmitkMitkWorkbenchIntroPart_h
#define QmitkMitkWorkbenchIntroPart_h

#include <berryQtIntroPart.h>

#include <QPointer>

class QLabel;
class QTabWidget;
class QWidget;
class QmitkWelcomeContributePage;
class QmitkWelcomeRecentDataPage;
class QmitkWelcomeTipsPage;

/**
 * \ingroup org_mitk_gui_qt_welcomescreen_internal
 * \brief Welcome screen shown in the editor area of the MITK Workbench.
 *
 * Introduces the Workbench with a short description above four tabs:
 * recently opened data, the most common settings, ways to contribute to
 * MITK, and usage tips. The recent data is shown first. The screen follows
 * the application theme at runtime.
 */
class QmitkMitkWorkbenchIntroPart : public berry::QtIntroPart
{

// this is needed for all Qt objects that should have a MOC object (everything that derives from QObject)
  Q_OBJECT

public:

  QmitkMitkWorkbenchIntroPart();

  void CreateQtPartControl(QWidget *parent) override;
  void StandbyStateChanged(bool) override;
  void SetFocus() override;

  /**
   * \brief Selects the tab "recent", "personalization", "contribute", or "tips",
   *        and tells whether the name is one of them.
   *
   * Links like "mitk:welcome/contribute" call it by name. Before the tabs are
   * created, the tab is selected once they are.
   */
  Q_INVOKABLE bool SelectPage(const QString& name);

private:
  void ApplyTheme();
  void UpdateTabIcons();

  // Root of all widgets below, which the workbench may destroy before the part.
  QPointer<QWidget> m_Content;
  QPointer<QTabWidget> m_Tabs;
  int m_PendingPage = -1;
  QLabel* m_Links;
  QmitkWelcomeTipsPage* m_TipsPage;
  QmitkWelcomeRecentDataPage* m_RecentDataPage;
  QmitkWelcomeContributePage* m_ContributePage;
};

#endif
