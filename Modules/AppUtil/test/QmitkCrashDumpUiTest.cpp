/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkCrashDumpDialog.h>
#include <QmitkCrashDumpListWidget.h>
#include <QmitkCrashDumpManagerDialog.h>

#include <mitkCrashDumpFacility.h>
#include <mitkICrashReportService.h>
#include <mitkIOUtil.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <usGetModuleContext.h>
#include <usModuleContext.h>
#include <usServiceRegistration.h>

#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>

namespace
{
  class TestReportService : public mitk::ICrashReportService
  {
  public:
    void FileReport(const std::vector<mitk::CrashDumpInfo>& dumps, QWidget* parent) override
    {
      Received = dumps;
      ++Calls;

      if (DeleteReceived)
      {
        for (const auto& dump : dumps)
          mitk::CrashDumpFacility::DeleteDump(dump.Path);

        QmitkCrashDumpManagerDialog::RefreshIfOpen();
      }

      if (OnReport)
        OnReport(parent);
    }

    std::vector<mitk::CrashDumpInfo> Received;
    int Calls = 0;

    /** Like a report flow whose user asked to delete the reported dumps: it
     *  deletes them and refreshes an open manager, as QmitkRunFeedbackDialog does. */
    bool DeleteReceived = false;

    /** Runs at the end of FileReport() with the widget the caller passed as
     *  parent; stands in for a report flow that opens a dialog of its own. */
    std::function<void(QWidget*)> OnReport;
  };

  std::vector<QWidget*> VisibleManagers()
  {
    std::vector<QWidget*> managers;

    for (auto* widget : QApplication::topLevelWidgets())
    {
      if (widget->objectName() == "QmitkCrashDumpManagerDialog" && widget->isVisible())
        managers.push_back(widget);
    }

    return managers;
  }

  /** Runs \p action on the next modal dialog, from inside its exec(). */
  QTimer* WhenModalDialogShows(std::function<void(QWidget*)> action)
  {
    auto* timer = new QTimer;
    timer->setInterval(20);

    QObject::connect(timer, &QTimer::timeout, [timer, action] {
      if (auto* modal = QApplication::activeModalWidget())
      {
        timer->stop();
        action(modal);
      }
    });

    timer->start();
    return timer;
  }
}

class QmitkCrashDumpUiTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkCrashDumpUiTestSuite);
  MITK_TEST(ListWidgetShowsColumnsAndSelection);
  MITK_TEST(ListWidgetCheckableMode);
  MITK_TEST(ListWidgetFocusFollowsInteraction);
  MITK_TEST(ListWidgetKeyboardTogglesWithoutSelection);
  MITK_TEST(ListWidgetArrowKeysMoveTheCurrentRowWithoutSelection);
  MITK_TEST(NoReportServiceMeansNoReportButton);
  MITK_TEST(ManagerIsSingleInstanceAndReportsTheSelection);
  MITK_TEST(ManagerReturnsToItsParentWhenTheModalFinishes);
  MITK_TEST(ManagerIsNotReparentedUnderItsOwnReportDialog);
  MITK_TEST(ManagerRefreshesWhenTheReportFlowDeletes);
  MITK_TEST(ManagerKeepsItsSelectionWhenTheReportDeletesNothing);
  MITK_TEST(RefreshIfOpenUpdatesAnOpenManager);
  MITK_TEST(NextStartDialogKeepAcknowledges);
  MITK_TEST(NextStartDialogCloseRemoves);
  MITK_TEST(NextStartDialogFileReportKeepsTheDumps);
  CPPUNIT_TEST_SUITE_END();

  std::filesystem::path m_DatabaseDirectory;
  std::filesystem::path m_CrashDump;
  std::filesystem::path m_OnDemandDump;
  std::filesystem::path m_FreezeDump;
  TestReportService m_Service;
  us::ServiceRegistration<mitk::ICrashReportService> m_Registration;

  std::filesystem::path CreateDump(const std::string& relativePath, int ageInSeconds)
  {
    const auto path = m_DatabaseDirectory / relativePath;

    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path) << "minidump placeholder";
    std::filesystem::last_write_time(path,
      std::filesystem::file_time_type::clock::now() - std::chrono::seconds(ageInSeconds));

    return path;
  }

  /** A run-info file as the facility keeps it with a dump. Temporary
   *  directory paths are plain ASCII, so no JSON escaping is needed. */
  static void WriteRunInfo(const std::filesystem::path& file, const std::string& release,
    const std::filesystem::path& logFile)
  {
    std::ofstream(file)
      << "{ \"release\": \"" << release << "\", \"installDirectory\": \"\", \"logFile\": \""
      << logFile.generic_string() << "\" }";
  }

  void RegisterService()
  {
    m_Registration = us::GetModuleContext()->RegisterService<mitk::ICrashReportService>(&m_Service);
  }

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DatabaseDirectory = mitk::IOUtil::CreateTemporaryDirectory("QmitkCrashDumpUiTest_XXXXXX");
    m_Service = TestReportService();

    const auto log = m_DatabaseDirectory / "session.log";
    std::ofstream(log) << "log";

    m_CrashDump = this->CreateDump("reports/crash.dmp", 30);
    m_OnDemandDump = this->CreateDump("mitk-snapshots/ondemand.dmp", 20);
    m_FreezeDump = this->CreateDump("mitk-pending-freeze/freeze.dmp", 10);

    // The files of a crash dump are kept out of Crashpad's folders, those of
    // a snapshot next to it.
    const auto crashSidecars = m_DatabaseDirectory / "mitk-crash-sidecars";
    std::filesystem::create_directories(crashSidecars);
    WriteRunInfo(crashSidecars / "crash.dmp.json", "MITK Test 1.0", log);
    std::ofstream(crashSidecars / "crash.dmp.log") << "kept log";
    WriteRunInfo(std::filesystem::path(m_OnDemandDump) += ".json", "", m_DatabaseDirectory / "rotated-away.log");

    mitk::CrashDumpFacility::Config config;
    config.DatabaseDirectory = m_DatabaseDirectory;
    config.ApplicationName = "QmitkCrashDumpUiTest";
    config.ApplicationVersion = "1.0";
    config.Arm = false;
    mitk::CrashDumpFacility::Initialize(config);
  }

  void tearDown() override
  {
    for (auto* manager : VisibleManagers())
      manager->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    if (m_Registration)
      m_Registration.Unregister();
    m_Registration = {};

    std::error_code error;
    std::filesystem::remove_all(m_DatabaseDirectory, error);
  }

  void ListWidgetShowsColumnsAndSelection()
  {
    QmitkCrashDumpListWidget widget;
    widget.SetDumps(mitk::CrashDumpFacility::ListAllDumps());

    auto* tree = widget.findChild<QTreeWidget*>("crashDumpTree");
    CPPUNIT_ASSERT(tree != nullptr);
    CPPUNIT_ASSERT_EQUAL(3, tree->topLevelItemCount());

    using Column = QmitkCrashDumpListWidget::Column;
    const auto text = [tree](int row, Column column) { return tree->topLevelItem(row)->text(column).toStdString(); };

    CPPUNIT_ASSERT_EQUAL(std::string("Unresponsive (terminated)"), text(0, Column::KindColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("Captured on request"), text(1, Column::KindColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("Crash"), text(2, Column::KindColumn));

    CPPUNIT_ASSERT_EQUAL(std::string("unknown"), text(0, Column::VersionColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("unknown"), text(1, Column::VersionColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("MITK Test 1.0"), text(2, Column::VersionColumn));

    CPPUNIT_ASSERT_EQUAL(std::string("unknown"), text(0, Column::LogColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("not available"), text(1, Column::LogColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("available"), text(2, Column::LogColumn));

    CPPUNIT_ASSERT_EQUAL(std::string("new"), text(0, Column::StatusColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("kept"), text(1, Column::StatusColumn));
    CPPUNIT_ASSERT_EQUAL(std::string("new"), text(2, Column::StatusColumn));

    CPPUNIT_ASSERT(widget.GetSelectedDumps().empty());

    tree->topLevelItem(2)->setSelected(true);
    tree->topLevelItem(0)->setSelected(true);

    const auto selected = widget.GetSelectedDumps();
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), selected.size());
    CPPUNIT_ASSERT(m_FreezeDump == selected[0].Path);
    CPPUNIT_ASSERT(m_CrashDump == selected[1].Path);
  }

  void ListWidgetCheckableMode()
  {
    QmitkCrashDumpListWidget widget;
    widget.SetDumps(mitk::CrashDumpFacility::ListAllDumps());
    CPPUNIT_ASSERT_MESSAGE("not checkable by default", widget.GetCheckedDumps().empty());

    int checkedChanges = 0;
    QObject::connect(&widget, &QmitkCrashDumpListWidget::CheckedChanged, [&checkedChanges] { ++checkedChanges; });

    widget.SetCheckable(true);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), widget.GetCheckedDumps().size());

    auto* tree = widget.findChild<QTreeWidget*>("crashDumpTree");
    checkedChanges = 0;
    tree->topLevelItem(1)->setCheckState(QmitkCrashDumpListWidget::KindColumn, Qt::Unchecked);
    CPPUNIT_ASSERT_EQUAL(1, checkedChanges);

    const auto checked = widget.GetCheckedDumps();
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), checked.size());
    CPPUNIT_ASSERT(m_FreezeDump == checked[0].Path);
    CPPUNIT_ASSERT(m_CrashDump == checked[1].Path);

    widget.SetDumps(mitk::CrashDumpFacility::ListAllDumps());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("new dumps start checked", std::size_t(3), widget.GetCheckedDumps().size());

    checkedChanges = 0;
    widget.SetAllChecked(false);
    CPPUNIT_ASSERT(widget.GetCheckedDumps().empty());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("one notification for all rows", 1, checkedChanges);
    widget.SetAllChecked(true);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), widget.GetCheckedDumps().size());

    CPPUNIT_ASSERT_EQUAL(std::string("Crash"), QmitkCrashDumpListWidget::KindLabel(mitk::DumpKind::Crash).toStdString());
  }

  void ListWidgetFocusFollowsInteraction()
  {
    // A checkable list is operated from the keyboard (the arrow keys move
    // between the rows, Space toggles a check box), so it takes focus even
    // when it does not select.
    const auto focusPolicy = [](const QmitkCrashDumpListWidget& widget) {
      return static_cast<int>(widget.findChild<QTreeWidget*>("crashDumpTree")->focusPolicy());
    };
    const int strongFocus = static_cast<int>(Qt::StrongFocus);
    const int noFocus = static_cast<int>(Qt::NoFocus);

    const QmitkCrashDumpListWidget selectable;
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a selectable list takes focus", strongFocus, focusPolicy(selectable));

    QmitkCrashDumpListWidget readOnly;
    readOnly.SetSelectionEnabled(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a read-only list takes no focus", noFocus, focusPolicy(readOnly));

    QmitkCrashDumpListWidget checkableThenReadOnly;
    checkableThenReadOnly.SetCheckable(true);
    checkableThenReadOnly.SetSelectionEnabled(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("checkable, then selection disabled", strongFocus, focusPolicy(checkableThenReadOnly));

    QmitkCrashDumpListWidget readOnlyThenCheckable;
    readOnlyThenCheckable.SetSelectionEnabled(false);
    readOnlyThenCheckable.SetCheckable(true);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("selection disabled, then checkable", strongFocus, focusPolicy(readOnlyThenCheckable));

    readOnlyThenCheckable.SetCheckable(false);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a list that is neither selectable nor checkable takes no focus", noFocus,
      focusPolicy(readOnlyThenCheckable));
  }

  void ListWidgetKeyboardTogglesWithoutSelection()
  {
    QmitkCrashDumpListWidget widget;
    widget.SetCheckable(true);
    widget.SetSelectionEnabled(false);
    widget.SetDumps(mitk::CrashDumpFacility::ListAllDumps());
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), widget.GetCheckedDumps().size());

    auto* tree = widget.findChild<QTreeWidget*>("crashDumpTree");
    tree->setCurrentItem(tree->topLevelItem(0));

    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QApplication::sendEvent(tree, &down);
    CPPUNIT_ASSERT_MESSAGE("the arrow keys move the current row", tree->currentItem() == tree->topLevelItem(1));

    QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(tree, &space);

    const auto checked = widget.GetCheckedDumps();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Space unchecks the current row only", std::size_t(2), checked.size());
    CPPUNIT_ASSERT(m_FreezeDump == checked[0].Path);
    CPPUNIT_ASSERT(m_CrashDump == checked[1].Path);

    // As after a click on the Time column.
    tree->setCurrentItem(tree->topLevelItem(2), 1);
    QApplication::sendEvent(tree, &space);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Space toggles the row in any column", std::size_t(1), widget.GetCheckedDumps().size());

    CPPUNIT_ASSERT_MESSAGE("operating the check boxes selects nothing", tree->selectedItems().isEmpty());
  }

  void ListWidgetArrowKeysMoveTheCurrentRowWithoutSelection()
  {
    QmitkCrashDumpListWidget widget;
    widget.SetCheckable(true);
    widget.SetSelectionEnabled(false);
    widget.SetDumps(mitk::CrashDumpFacility::ListAllDumps());

    auto* tree = widget.findChild<QTreeWidget*>("crashDumpTree");
    CPPUNIT_ASSERT_EQUAL(3, tree->topLevelItemCount());
    tree->setCurrentItem(nullptr);

    const auto press = [tree](Qt::Key key) {
      QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
      QApplication::sendEvent(tree, &event);
    };

    press(Qt::Key_Down);
    CPPUNIT_ASSERT_MESSAGE("Down without a current row goes to the first", tree->currentItem() == tree->topLevelItem(0));

    press(Qt::Key_Down);
    CPPUNIT_ASSERT_MESSAGE("Down", tree->currentItem() == tree->topLevelItem(1));

    press(Qt::Key_Up);
    CPPUNIT_ASSERT_MESSAGE("Up", tree->currentItem() == tree->topLevelItem(0));

    press(Qt::Key_End);
    CPPUNIT_ASSERT_MESSAGE("End", tree->currentItem() == tree->topLevelItem(2));

    press(Qt::Key_Home);
    CPPUNIT_ASSERT_MESSAGE("Home", tree->currentItem() == tree->topLevelItem(0));

    CPPUNIT_ASSERT_MESSAGE("moving the current row selects nothing", tree->selectedItems().isEmpty());
  }

  void NoReportServiceMeansNoReportButton()
  {
    CPPUNIT_ASSERT(!mitk::IsCrashReportServiceAvailable());

    QmitkCrashDumpManagerDialog::ShowManager();
    const auto managers = VisibleManagers();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), managers.size());

    auto* button = managers.front()->findChild<QPushButton*>("fileReportButton");
    CPPUNIT_ASSERT(button != nullptr);
    CPPUNIT_ASSERT(!button->isVisible());
  }

  void ManagerIsSingleInstanceAndReportsTheSelection()
  {
    this->RegisterService();
    CPPUNIT_ASSERT(mitk::IsCrashReportServiceAvailable());

    QmitkCrashDumpManagerDialog::ShowManager();
    QmitkCrashDumpManagerDialog::ShowManager();

    const auto managers = VisibleManagers();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a second request raises the same instance", std::size_t(1), managers.size());

    auto* tree = managers.front()->findChild<QTreeWidget*>("crashDumpTree");
    tree->topLevelItem(1)->setSelected(true);

    auto* button = managers.front()->findChild<QPushButton*>("fileReportButton");
    CPPUNIT_ASSERT(button->isVisible());
    button->click();

    CPPUNIT_ASSERT_EQUAL(1, m_Service.Calls);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Service.Received.size());
    CPPUNIT_ASSERT(m_OnDemandDump == m_Service.Received.front().Path);
    CPPUNIT_ASSERT_MESSAGE("filing a report must not delete the dump", std::filesystem::exists(m_OnDemandDump));
  }

  void ManagerReturnsToItsParentWhenTheModalFinishes()
  {
    QWidget mainWindow;
    mainWindow.show();

    QmitkCrashDumpManagerDialog::ShowManager(&mainWindow);
    auto managers = VisibleManagers();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), managers.size());
    const QPointer<QWidget> manager = managers.front();
    CPPUNIT_ASSERT(manager->parentWidget() == &mainWindow);

    QDialog modal;
    modal.setModal(true);
    modal.show();
    QCoreApplication::processEvents();
    CPPUNIT_ASSERT(QApplication::activeModalWidget() == &modal);

    QmitkCrashDumpManagerDialog::ShowManager();
    CPPUNIT_ASSERT_MESSAGE("the same instance serves the modal dialog", manager == VisibleManagers().front());
    CPPUNIT_ASSERT(manager->parentWidget() == &modal);

    modal.done(0);

    CPPUNIT_ASSERT_MESSAGE("the manager outlives the modal dialog", !manager.isNull());
    CPPUNIT_ASSERT(manager->parentWidget() == &mainWindow);
    CPPUNIT_ASSERT(manager->isVisible());

    manager->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void ManagerIsNotReparentedUnderItsOwnReportDialog()
  {
    bool becameChild = false;

    // The report dialog is a child of the manager that started it.
    m_Service.OnReport = [&becameChild](QWidget* parent) {
      QDialog reportDialog(parent);

      auto* timer = WhenModalDialogShows([&](QWidget*) {
        QmitkCrashDumpManagerDialog::ShowManager();
        becameChild = parent->parentWidget() == &reportDialog;

        // A parent cycle would delete the manager together with the dialog.
        // Breaking it makes the assertion below fail instead of crashing the
        // test driver; the manager is shown again for tearDown to close it.
        if (becameChild)
        {
          parent->setParent(nullptr, parent->windowFlags());
          parent->show();
        }

        reportDialog.close();
      });

      reportDialog.exec();
      delete timer;
    };

    this->RegisterService();

    QmitkCrashDumpManagerDialog::ShowManager();
    auto* manager = VisibleManagers().front();

    auto* tree = manager->findChild<QTreeWidget*>("crashDumpTree");
    tree->topLevelItem(1)->setSelected(true);

    manager->findChild<QPushButton*>("fileReportButton")->click();

    CPPUNIT_ASSERT_EQUAL(1, m_Service.Calls);
    CPPUNIT_ASSERT_MESSAGE("the manager must not become a child of the dialog it opened", !becameChild);
  }

  void ManagerRefreshesWhenTheReportFlowDeletes()
  {
    m_Service.DeleteReceived = true;
    this->RegisterService();

    QmitkCrashDumpManagerDialog::ShowManager();
    auto* manager = VisibleManagers().front();

    auto* tree = manager->findChild<QTreeWidget*>("crashDumpTree");
    CPPUNIT_ASSERT_EQUAL(3, tree->topLevelItemCount());
    tree->topLevelItem(1)->setSelected(true);

    manager->findChild<QPushButton*>("fileReportButton")->click();

    CPPUNIT_ASSERT(!std::filesystem::exists(m_OnDemandDump));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("dumps the report flow deleted leave the open manager", 2, tree->topLevelItemCount());
  }

  void ManagerKeepsItsSelectionWhenTheReportDeletesNothing()
  {
    m_Service.DeleteReceived = false;
    this->RegisterService();

    QmitkCrashDumpManagerDialog::ShowManager();
    auto* manager = VisibleManagers().front();

    auto* tree = manager->findChild<QTreeWidget*>("crashDumpTree");
    CPPUNIT_ASSERT_EQUAL(3, tree->topLevelItemCount());
    tree->topLevelItem(1)->setSelected(true);

    auto* reportButton = manager->findChild<QPushButton*>("fileReportButton");
    auto* deleteButton = manager->findChild<QPushButton*>("deleteButton");
    CPPUNIT_ASSERT(reportButton->isEnabled());
    CPPUNIT_ASSERT(deleteButton->isEnabled());

    reportButton->click();

    CPPUNIT_ASSERT_EQUAL(1, m_Service.Calls);
    CPPUNIT_ASSERT_EQUAL(3, tree->topLevelItemCount());
    CPPUNIT_ASSERT_MESSAGE("a report that deleted nothing leaves the selection", tree->topLevelItem(1)->isSelected());
    CPPUNIT_ASSERT_MESSAGE("the selection keeps the report button enabled", reportButton->isEnabled());
    CPPUNIT_ASSERT_MESSAGE("the selection keeps the delete button enabled", deleteButton->isEnabled());
  }

  void RefreshIfOpenUpdatesAnOpenManager()
  {
    CPPUNIT_ASSERT_MESSAGE("no manager is open", VisibleManagers().empty());
    QmitkCrashDumpManagerDialog::RefreshIfOpen();
    CPPUNIT_ASSERT(VisibleManagers().empty());

    QmitkCrashDumpManagerDialog::ShowManager();
    auto* tree = VisibleManagers().front()->findChild<QTreeWidget*>("crashDumpTree");
    CPPUNIT_ASSERT_EQUAL(3, tree->topLevelItemCount());

    CPPUNIT_ASSERT(mitk::CrashDumpFacility::DeleteDump(m_OnDemandDump));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("the list is not live", 3, tree->topLevelItemCount());

    QmitkCrashDumpManagerDialog::RefreshIfOpen();
    CPPUNIT_ASSERT_EQUAL(2, tree->topLevelItemCount());
  }

  void NextStartDialogKeepAcknowledges()
  {
    bool hadReportButton = true;
    QString subtitle;
    QString deletion;
    auto* timer = WhenModalDialogShows([&](QWidget* dialog) {
      hadReportButton = dialog->findChild<QPushButton*>("fileReportButton") != nullptr;
      subtitle = dialog->findChild<QLabel*>("crashDumpHeaderSubtitle")->text();
      deletion = dialog->findChild<QLabel*>("deletionLabel")->text();
      dialog->findChild<QPushButton*>("keepButton")->click();
    });

    QmitkCrashDumpDialog::ShowIfCrashedLastRun();
    delete timer;

    CPPUNIT_ASSERT(!hadReportButton);
    CPPUNIT_ASSERT_MESSAGE("a crash and a terminated freeze are both named",
      subtitle.contains("MITK closed unexpectedly or stopped responding."));
    CPPUNIT_ASSERT(deletion.contains("these crash dumps are deleted now"));
    CPPUNIT_ASSERT(std::filesystem::exists(m_CrashDump));
    CPPUNIT_ASSERT(std::filesystem::exists(m_FreezeDump));
    CPPUNIT_ASSERT(mitk::CrashDumpFacility::ListUnacknowledgedDumps().empty());

    bool shownAgain = false;
    timer = WhenModalDialogShows([&shownAgain](QWidget* dialog) {
      shownAgain = true;
      dialog->close();
    });

    QmitkCrashDumpDialog::ShowIfCrashedLastRun();
    QCoreApplication::processEvents();
    delete timer;

    CPPUNIT_ASSERT_MESSAGE("kept dumps must never trigger the dialog again", !shownAgain);
  }

  void NextStartDialogCloseRemoves()
  {
    auto* timer = WhenModalDialogShows([](QWidget* dialog) { dialog->close(); });

    QmitkCrashDumpDialog::ShowIfCrashedLastRun();
    delete timer;

    CPPUNIT_ASSERT(!std::filesystem::exists(m_CrashDump));
    CPPUNIT_ASSERT(!std::filesystem::exists(m_FreezeDump));
    CPPUNIT_ASSERT_MESSAGE("on-demand snapshots are not the dialog's to remove", std::filesystem::exists(m_OnDemandDump));
  }

  void NextStartDialogFileReportKeepsTheDumps()
  {
    this->RegisterService();

    auto* timer = WhenModalDialogShows([](QWidget* dialog) {
      dialog->findChild<QPushButton*>("fileReportButton")->click();
    });

    QmitkCrashDumpDialog::ShowIfCrashedLastRun();
    delete timer;

    CPPUNIT_ASSERT_EQUAL(1, m_Service.Calls);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), m_Service.Received.size());
    CPPUNIT_ASSERT(std::filesystem::exists(m_CrashDump));
    CPPUNIT_ASSERT(std::filesystem::exists(m_FreezeDump));
    CPPUNIT_ASSERT(mitk::CrashDumpFacility::ListUnacknowledgedDumps().empty());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkCrashDumpUi)
