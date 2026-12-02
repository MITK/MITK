/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkGuiDriver.h>
#include <mitkGuiTestingExceptions.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDataStream>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyleHints>
#include <QTabBar>
#include <QTableView>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <functional>
#include <memory>
#include <vector>

namespace
{
  /** Keeps what the mouse did over it. */
  class Canvas : public QWidget
  {
  public:
    std::vector<QPoint> Presses;
    std::vector<QPoint> Releases;
    int Moves = 0;
    int MovesWhilePressed = 0;
    int DoubleClicks = 0;
    int WheelDelta = 0;
    int Enters = 0;
    int Leaves = 0;

    /** Whether the application had handled a move of the mouse to where the last press went before it. */
    bool PressedAfterHover = false;
    QString PressDebug;
    Qt::KeyboardModifiers PressModifiers = Qt::NoModifier;
    Qt::MouseButtons PressButtons = Qt::NoButton;
    Qt::KeyboardModifiers WheelModifiers = Qt::NoModifier;

    Canvas()
    {
      this->setFixedSize(200, 100);
      this->setMouseTracking(true);
    }

  protected:
    void mousePressEvent(QMouseEvent* event) override
    {
      Presses.push_back(event->position().toPoint());
      PressModifiers = event->modifiers();
      PressButtons = event->buttons();
      PressedAfterHover = m_HoverHandled && m_HoverPosition == event->position().toPoint();
      PressDebug = QString("handled %1 hover %2,%3 press %4,%5 moves %6").arg(m_HoverHandled).arg(m_HoverPosition.x()).arg(m_HoverPosition.y()).arg(event->position().x()).arg(event->position().y()).arg(Moves);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
      Releases.push_back(event->position().toPoint());
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
      ++Moves;

      // Like widgets whose tool tip depends on the part under the mouse.
      this->setToolTip(event->position().x() < 100 ? "Left half" : "Right half");

      // Like controls that react to the hover position a moment later.
      if (event->buttons() == Qt::NoButton)
      {
        m_HoverHandled = false;
        m_HoverPosition = event->position().toPoint();
        QTimer::singleShot(0, this, [this]() { m_HoverHandled = true; });
      }

      if (event->buttons().testFlag(Qt::LeftButton))
        ++MovesWhilePressed;
    }

    void mouseDoubleClickEvent(QMouseEvent*) override
    {
      ++DoubleClicks;
    }

    void wheelEvent(QWheelEvent* event) override
    {
      WheelDelta += event->angleDelta().y();
      WheelModifiers = event->modifiers();
    }

    void enterEvent(QEnterEvent*) override
    {
      ++Enters;
    }

    void leaveEvent(QEvent*) override
    {
      ++Leaves;
    }

  private:
    bool m_HoverHandled = false;
    QPoint m_HoverPosition;
  };

  /** Waits for the user on a press, like a context menu that opens on the press, as on Linux and macOS. */
  class WaitingOnPress : public QWidget
  {
  public:
    int Releases = 0;
    int ReleasesWhileWaiting = -1;
    std::function<void()> AfterWaiting;

    WaitingOnPress()
    {
      this->setFixedSize(60, 30);
    }

  protected:
    void mousePressEvent(QMouseEvent*) override
    {
      QEventLoop loop;
      QTimer::singleShot(100, &loop, &QEventLoop::quit);
      loop.exec();

      ReleasesWhileWaiting = Releases;

      if (AfterWaiting)
        AfterWaiting();
    }

    void mouseReleaseEvent(QMouseEvent*) override
    {
      ++Releases;
    }
  };

  /** Keeps what was dropped on it. */
  class DropTarget : public QWidget
  {
  public:
    bool Accepts = true;
    int Drops = 0;
    int Cells = 0;
    QStringList Formats;
    QPoint Position;
    Qt::DropAction Action = Qt::IgnoreAction;

    DropTarget()
    {
      this->setAcceptDrops(true);
      this->setFixedSize(120, 60);
    }

  protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
      if (Accepts)
        event->acceptProposedAction();
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
      if (Accepts)
      {
        event->acceptProposedAction();
      }
      else
      {
        event->ignore();
      }
    }

    void dropEvent(QDropEvent* event) override
    {
      ++Drops;
      Formats = event->mimeData()->formats();
      Cells = 0;

      // The format of QAbstractItemModel::mimeData(): row, column and data of each cell.
      QDataStream stream(event->mimeData()->data("application/x-qabstractitemmodeldatalist"));

      while (!stream.atEnd())
      {
        int row = 0;
        int column = 0;
        QMap<int, QVariant> data;
        stream >> row >> column >> data;
        ++Cells;
      }

      Position = event->position().toPoint();
      event->acceptProposedAction();
      Action = event->dropAction();
    }
  };

  /**
   * Answers the number of rows below any item with the number of all of its
   * rows, as many table models of the application do.
   */
  class ParentIgnoringTableModel : public QAbstractTableModel
  {
  public:
    int rowCount(const QModelIndex&) const override
    {
      return 3;
    }

    int columnCount(const QModelIndex&) const override
    {
      return 2;
    }

    QVariant data(const QModelIndex& index, int role) const override
    {
      if (role != Qt::DisplayRole)
        return QVariant();

      return QString("Preset %1 %2").arg(index.row()).arg(index.column() == 0 ? "name" : "value");
    }
  };

  /** Let the application handle what the driver posted. */
  void HandleInput()
  {
    for (int i = 0; i < 5; ++i)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  }
}

/**
 * The driver stands in for a user in tests of the application, so its input
 * has to do what the same input of a user does, no more: reach the widget
 * through the window, and not reach what a user could not operate.
 */
class QmitkGuiDriverTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkGuiDriverTestSuite);

  MITK_TEST(Click_PressesAButton);
  MITK_TEST(Click_OnADisabledWidget_IsRefused);
  MITK_TEST(Click_OnACoveredWidget_IsRefused);
  MITK_TEST(Click_OnAnUnknownWidget_IsNotFound);
  MITK_TEST(Click_OnAnItem_SelectsIt);
  MITK_TEST(Click_OnAnItemAtAPath_TakesASlashInANameAsPartOfTheName);
  MITK_TEST(Click_OnATabWithAnAmpersand_FindsItByItsShownText);
  MITK_TEST(Click_OnARowOfATableWhoseModelIgnoresTheParent_SelectsIt);
  MITK_TEST(Hover_OnAnItem_MovesTheMouseThere);
  MITK_TEST(Hover_AfterLeavingTheWindow_EntersTheWidgetAgain);
  MITK_TEST(ShowToolTip_ReadsWhatShowsWhereTheMouseRests);
  MITK_TEST(Click_Twice_IsNoDoubleClick);
  MITK_TEST(DoubleClick_OnAnItem_ActivatesIt);
  MITK_TEST(Click_ThatOpensAModalDialog_DoesNotBlock);
  MITK_TEST(Click_ThatWaitsForTheUserOnThePress_ReleasesTheButtonMeanwhile);
  MITK_TEST(SetValue_TypesIntoATextField);
  MITK_TEST(SetValue_WithoutReturn_DoesNotFinishEditing);
  MITK_TEST(SetValue_TypesNumbers);
  MITK_TEST(SetValue_ForANumberField_RejectsText);
  MITK_TEST(SetValue_ForANumberField_SaysWhenTheNumberDidNotArrive);
  MITK_TEST(SetValue_ForAFieldThatTakesNoFocusByAClick_TypesIntoItAnyway);
  MITK_TEST(SetValue_ForAFieldInAContainerWithTheFocus_TypesIntoTheField);
  MITK_TEST(SetValue_ClicksIntoTheField);
  MITK_TEST(SetValue_ChoosesAnOptionInTheOpenedList);
  MITK_TEST(SetValue_ForAnEditableDropdown_TypesTextThatIsOnlyPartOfAnOption);
  MITK_TEST(Click_OnAnOptionOfAnOpenDropdown_ChoosesIt);
  MITK_TEST(SetValue_ChecksABox);
  MITK_TEST(SetValue_ForCheckBoxesWithThreeStates_ClicksUntilTheStateIsReached);
  MITK_TEST(SetValue_ForACheckBoxWhoseClickOpensADialog_ClicksOnlyOnce);
  MITK_TEST(SetValue_UncheckingTheChosenOption_IsRefused);
  MITK_TEST(SetValue_ClicksTheCheckBoxOfAGroup);
  MITK_TEST(SetValue_ClicksTheCheckBoxOfAnItem);
  MITK_TEST(SetValue_DragsASlider);
  MITK_TEST(SetValue_ForASliderValueBetweenTwoPixels_SaysThatItUsedNoMouse);
  MITK_TEST(PressKeys_TriggersAShortcut);
  MITK_TEST(PressKeys_RejectsWhatIsNoKey);
  MITK_TEST(HoldKeys_HoldsAModifierForTheClicksThatFollow);
  MITK_TEST(PressKeys_WithKeysToReleaseAndHold_DoesNothingUnlessAllCanBeDone);
  MITK_TEST(HoldKeys_TypesWithAHeldShift);
  MITK_TEST(PerformGesture_WhileAnotherButtonIsHeld_PressesBoth);
  MITK_TEST(PerformGesture_DragsAlongThePath);
  MITK_TEST(PerformGesture_WithOnePoint_Clicks);
  MITK_TEST(PerformGesture_OutsideTheWidget_IsRejected);
  MITK_TEST(PerformGesture_CanHoldTheButtonBetweenTwoGestures);
  MITK_TEST(PerformGesture_WithoutPressAndRelease_OnlyMovesTheMouse);
  MITK_TEST(Drop_HandsTheDataOfAnItemToTheTarget);
  MITK_TEST(Drop_FromATableWithAHiddenColumn_LeavesItsCellsOut);
  MITK_TEST(Drop_AboveAnItem_InsertsBetweenItems);
  MITK_TEST(PerformGesture_ThatWouldStartADragOfTheSystem_IsRefused);
  MITK_TEST(Actions_ThatAreRefused_LeaveAnOpenMenuOpen);
  MITK_TEST(DescribeCursor_NamesTheCursorOverAWidget);
  MITK_TEST(ResizeWindow_ResizesTheWindowOfTheWidget);
  MITK_TEST(BringToForeground_SaysWhatCameOfIt);
  MITK_TEST(Scroll_TurnsTheWheel);
  MITK_TEST(TakeScreenshot_ShowsTheWidget);
  MITK_TEST(Report_NamesWhatChanged);
  MITK_TEST(Report_TellsANewNodeFromARemovedOne);

  CPPUNIT_TEST_SUITE_END();

  std::unique_ptr<QmitkGuiDriver> m_Driver;
  std::unique_ptr<QDialog> m_Dialog;
  QLabel* m_Status = nullptr;
  QLineEdit* m_Name = nullptr;
  QSpinBox* m_Count = nullptr;
  QDoubleSpinBox* m_Size = nullptr;
  QComboBox* m_Method = nullptr;
  QCheckBox* m_Smooth = nullptr;
  QSlider* m_Level = nullptr;
  QGroupBox* m_Options = nullptr;
  QListWidget* m_List = nullptr;
  QPushButton* m_Apply = nullptr;
  QPushButton* m_Disabled = nullptr;
  Canvas* m_Canvas = nullptr;
  int m_ApplyClicks = 0;

  int Id(QWidget* widget)
  {
    return m_Driver->GetInspector().GetId(widget);
  }

  /** The point of the screenshot of the canvas that shows the given point of the canvas. */
  QPointF OnCanvasShot(double x, double y) const
  {
    return QPointF(x, y) * m_Canvas->devicePixelRatioF();
  }

  void Click(QWidget* widget, const QString& item = QString(), bool doubleClick = false)
  {
    m_Driver->Click(this->Id(widget), item, Qt::LeftButton, doubleClick, Qt::NoModifier);
    HandleInput();
  }

  /** Also for input that the driver delays, like the click into the list of a dropdown. */
  void HandleAllInput()
  {
    QElapsedTimer timer;
    timer.start();

    while (m_Driver->TakeState(nullptr).HasPendingInput && timer.elapsed() < 5000)
    {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

      // Handling events returns at once when there are none yet.
      QThread::msleep(5);
    }

    HandleInput();
  }

  QString SetValue(QWidget* widget, const QString& value, bool pressReturn = true, const QString& item = QString())
  {
    const auto note = m_Driver->SetValue(this->Id(widget), value, item, pressReturn);
    this->HandleAllInput();
    return note;
  }

public:
  void setUp() override
  {
    EnsureQApplication();

    m_Driver = std::make_unique<QmitkGuiDriver>();
    m_Dialog = std::make_unique<QDialog>();
    m_Dialog->setWindowTitle("Driver test");
    m_ApplyClicks = 0;

    auto* layout = new QVBoxLayout(m_Dialog.get());

    m_Status = new QLabel("Idle");
    layout->addWidget(m_Status);

    m_Name = new QLineEdit("first");
    layout->addWidget(m_Name);

    m_Count = new QSpinBox;
    m_Count->setRange(0, 100);
    layout->addWidget(m_Count);

    m_Size = new QDoubleSpinBox;
    m_Size->setRange(0.0, 10.0);
    m_Size->setDecimals(2);
    layout->addWidget(m_Size);

    m_Method = new QComboBox;
    m_Method->addItems({ "Fast", "Exact", "Exact with smoothing" });
    layout->addWidget(m_Method);

    m_Smooth = new QCheckBox("Smooth");
    layout->addWidget(m_Smooth);

    m_Level = new QSlider(Qt::Horizontal);
    m_Level->setRange(0, 20);
    layout->addWidget(m_Level);

    m_Options = new QGroupBox("Options");
    m_Options->setCheckable(true);
    (new QVBoxLayout(m_Options))->addWidget(new QLabel("Nothing to choose"));
    layout->addWidget(m_Options);

    m_List = new QListWidget;
    m_List->addItems({ "Alpha", "Beta", "Gamma" });
    layout->addWidget(m_List);

    m_Canvas = new Canvas;
    layout->addWidget(m_Canvas);

    m_Apply = new QPushButton("Apply");
    m_Apply->setAutoDefault(false);
    QObject::connect(m_Apply, &QPushButton::clicked, [this]() { ++m_ApplyClicks; });
    layout->addWidget(m_Apply);

    m_Disabled = new QPushButton("Not now");
    m_Disabled->setEnabled(false);
    layout->addWidget(m_Disabled);

    m_Dialog->show();
    QCoreApplication::processEvents();
  }

  void tearDown() override
  {
    m_Dialog.reset();
    m_Driver.reset();
  }

  void Click_PressesAButton()
  {
    const auto note = m_Driver->Click(this->Id(m_Apply), QString(), Qt::LeftButton, false, Qt::NoModifier);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The click is posted, not made", 0, m_ApplyClicks);
    CPPUNIT_ASSERT(!note.isEmpty());

    HandleInput();
    CPPUNIT_ASSERT_EQUAL(1, m_ApplyClicks);
  }

  void Click_OnADisabledWidget_IsRefused()
  {
    CPPUNIT_ASSERT_THROW(this->Click(m_Disabled), mitk::GuiActionRefusedException);
  }

  void Click_OnACoveredWidget_IsRefused()
  {
    QWidget overlay(m_Dialog.get());
    overlay.setGeometry(m_Apply->geometry());
    overlay.show();
    overlay.raise();
    QCoreApplication::processEvents();

    CPPUNIT_ASSERT_THROW(this->Click(m_Apply), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_EQUAL(0, m_ApplyClicks);
  }

  void Click_OnAnUnknownWidget_IsNotFound()
  {
    CPPUNIT_ASSERT_THROW(m_Driver->Click(4711, QString(), Qt::LeftButton, false, Qt::NoModifier), mitk::GuiWidgetNotFoundException);

    m_Apply->hide();
    CPPUNIT_ASSERT_THROW(this->Click(m_Apply), mitk::GuiWidgetNotFoundException);
  }

  void Click_OnAnItem_SelectsIt()
  {
    this->Click(m_List, "Beta");

    CPPUNIT_ASSERT(m_List->currentItem() != nullptr);
    CPPUNIT_ASSERT(m_List->currentItem()->text() == "Beta");

    CPPUNIT_ASSERT_THROW(this->Click(m_List, "Delta"), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_THROW(this->Click(m_List), mitk::GuiInvalidInputException);
  }

  void Click_OnARowOfATableWhoseModelIgnoresTheParent_SelectsIt()
  {
    ParentIgnoringTableModel model;
    auto* table = new QTableView;
    table->setModel(&model);
    m_Dialog->layout()->addWidget(table);
    QCoreApplication::processEvents();

    // Looking for the item below the rows of the first one never ended.
    this->Click(table, "Preset 2 name");

    CPPUNIT_ASSERT_EQUAL(2, table->currentIndex().row());

    delete table;
  }

  void Click_OnATabWithAnAmpersand_FindsItByItsShownText()
  {
    auto* tabs = new QTabBar;
    tabs->addTab("&General");
    tabs->addTab("Feedback && Contribution");
    m_Dialog->layout()->addWidget(tabs);
    QCoreApplication::processEvents();

    // Too narrow for both tabs, so that the scroll buttons lie over the second one.
    tabs->setMaximumWidth(tabs->tabRect(0).width() + tabs->tabRect(1).width() / 2);
    QCoreApplication::processEvents();

    const auto note = m_Driver->Click(this->Id(tabs), "Feedback & Contribution", Qt::LeftButton, false, Qt::NoModifier);
    HandleInput();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.contains("\"Feedback & Contribution\""));
    CPPUNIT_ASSERT_EQUAL(1, tabs->currentIndex());

    delete tabs;
  }

  void Click_Twice_IsNoDoubleClick()
  {
    this->Click(m_Canvas);
    this->Click(m_Canvas);

    CPPUNIT_ASSERT_EQUAL(std::size_t(2), m_Canvas->Presses.size());
    CPPUNIT_ASSERT_EQUAL(0, m_Canvas->DoubleClicks);
  }

  void DoubleClick_OnAnItem_ActivatesIt()
  {
    QString activated;
    QObject::connect(m_List, &QListWidget::itemDoubleClicked, [&activated](QListWidgetItem* item) { activated = item->text(); });

    this->Click(m_List, "Gamma", true);
    CPPUNIT_ASSERT(activated == "Gamma");
  }

  void Click_ThatOpensAModalDialog_DoesNotBlock()
  {
    int answered = 0;

    QPushButton open("Ask", m_Dialog.get());
    m_Dialog->layout()->addWidget(&open);
    QCoreApplication::processEvents();

    QObject::connect(&open, &QPushButton::clicked, [&]() {
      QDialog question(m_Dialog.get());
      question.setWindowTitle("Really?");
      auto* yes = new QPushButton("Yes", &question);
      QObject::connect(yes, &QPushButton::clicked, &question, &QDialog::accept);
      question.exec();
      ++answered;
    });

    // Returns although the dialog is not answered yet.
    m_Driver->Click(this->Id(&open), QString(), Qt::LeftButton, false, Qt::NoModifier);

    // Accepted before the dialog opens, but runs after.
    m_Driver->Click(this->Id(m_Apply), QString(), Qt::LeftButton, false, Qt::NoModifier);

    bool wasBlocked = false;
    bool hadTheFocus = false;
    QStringList notBlocked;
    QString opened;

    QTimer::singleShot(100, [&]() {
      auto* question = QApplication::activeModalWidget();

      if (question == nullptr)
        return;

      hadTheFocus = QGuiApplication::focusWindow() == question->windowHandle();

      const auto state = m_Driver->TakeState(nullptr);

      if (state.HasModalDialog && state.Dialogs.count(this->Id(question)) != 0)
        opened = state.Dialogs.at(this->Id(question));

      try
      {
        m_Driver->Click(this->Id(m_Apply), QString(), Qt::LeftButton, false, Qt::NoModifier);
      }
      catch (const mitk::GuiActionRefusedException&)
      {
        wasBlocked = true;
      }

      const std::vector<std::pair<QString, std::function<void()>>> actions = {
        { "tool tip", [&]() { m_Driver->ShowToolTip(this->Id(m_Apply), QString(), std::nullopt); } },
        { "hover", [&]() { m_Driver->Hover(this->Id(m_Apply), false, QString()); } },
        { "resize", [&]() { m_Driver->ResizeWindow(this->Id(m_Apply), QSize(300, 300)); } }
      };

      for (const auto& [name, action] : actions)
      {
        try
        {
          action();
          notBlocked << name;
        }
        catch (const mitk::GuiActionRefusedException&)
        {
        }
      }

      m_Driver->Click(this->Id(question->findChild<QPushButton*>()), QString(), Qt::LeftButton, false, Qt::NoModifier);
    });

    QEventLoop loop;
    QTimer::singleShot(500, &loop, &QEventLoop::quit);
    loop.exec();

    CPPUNIT_ASSERT_MESSAGE("The state lists the dialog", opened.contains("dialog \"Really?\""));
    CPPUNIT_ASSERT_MESSAGE("What the dialog blocks takes no input", wasBlocked);
    CPPUNIT_ASSERT_MESSAGE("Not refused: " + notBlocked.join(", ").toStdString(), notBlocked.isEmpty());
    CPPUNIT_ASSERT_MESSAGE("Input posted before the dialog opened leaves it the focus", hadTheFocus);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The dialog was answered through its button", 1, answered);
    CPPUNIT_ASSERT_EQUAL(0, m_ApplyClicks);
  }

  void Click_ThatWaitsForTheUserOnThePress_ReleasesTheButtonMeanwhile()
  {
    WaitingOnPress waiting;
    m_Dialog->layout()->addWidget(&waiting);
    QCoreApplication::processEvents();

    QString heldWhileWaiting;
    waiting.AfterWaiting = [&]() { heldWhileWaiting = m_Driver->TakeState(nullptr).HeldInput; };

    this->Click(&waiting);

    CPPUNIT_ASSERT_EQUAL(1, waiting.ReleasesWhileWaiting);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Released once", 1, waiting.Releases);
    CPPUNIT_ASSERT_MESSAGE(heldWhileWaiting.toStdString(), heldWhileWaiting.isEmpty());
  }

  void SetValue_TypesIntoATextField()
  {
    int finished = 0;
    QStringList edits;

    // Ends the connections with the test: tearDown() hides the dialog, which finishes the editing.
    QObject context;
    QObject::connect(m_Name, &QLineEdit::editingFinished, &context, [&finished]() { ++finished; });
    QObject::connect(m_Name, &QLineEdit::textEdited, &context, [&edits](const QString& text) { edits << text; });

    this->SetValue(m_Name, "Liver 2");

    CPPUNIT_ASSERT(m_Name->text() == "Liver 2");
    CPPUNIT_ASSERT_MESSAGE("The text arrives key by key, as typed", edits.size() == 7 && edits.front() == "L");
    CPPUNIT_ASSERT_EQUAL(1, finished);

    this->SetValue(m_Name, "");
    CPPUNIT_ASSERT(m_Name->text().isEmpty());
  }

  void SetValue_WithoutReturn_DoesNotFinishEditing()
  {
    int finished = 0;

    // Ends the connection with the test: tearDown() hides the dialog, which finishes the editing.
    QObject context;
    QObject::connect(m_Name, &QLineEdit::editingFinished, &context, [&finished]() { ++finished; });

    this->SetValue(m_Name, "second", false);

    CPPUNIT_ASSERT(m_Name->text() == "second");
    CPPUNIT_ASSERT_EQUAL(0, finished);
  }

  void SetValue_TypesNumbers()
  {
    this->SetValue(m_Count, "42");
    CPPUNIT_ASSERT_EQUAL(42, m_Count->value());

    this->SetValue(m_Size, "2.5");
    CPPUNIT_ASSERT_DOUBLES_EQUAL(2.5, m_Size->value(), 1e-9);
  }

  void SetValue_ForANumberField_SaysWhenTheNumberDidNotArrive()
  {
    const auto note = this->SetValue(m_Count, "250");
    const auto report = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), m_Count->value() == 25);
    CPPUNIT_ASSERT_MESSAGE(report.toStdString(), report.contains(QString("The number field [%1] holds 25 instead of 250").arg(this->Id(m_Count))));

    this->SetValue(m_Count, "42");
    const auto fine = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);
    CPPUNIT_ASSERT_MESSAGE(fine.toStdString(), !fine.contains("Mind:"));
  }

  void SetValue_ForAFieldThatTakesNoFocusByAClick_TypesIntoItAnyway()
  {
    m_Name->setFocus();
    m_Count->setFocusPolicy(Qt::NoFocus);
    m_Count->findChild<QLineEdit*>()->setFocusPolicy(Qt::NoFocus);

    this->SetValue(m_Count, "42");
    const auto report = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);

    CPPUNIT_ASSERT_EQUAL(42, m_Count->value());
    CPPUNIT_ASSERT_MESSAGE("The field that had the focus got nothing", m_Name->text() == "first");
    CPPUNIT_ASSERT_MESSAGE(report.toStdString(), report.contains("did not give the field the keyboard focus"));
  }

  void SetValue_ForAFieldInAContainerWithTheFocus_TypesIntoTheField()
  {
    auto* container = new QWidget;
    container->setFocusPolicy(Qt::StrongFocus);
    auto* field = new QLineEdit;
    field->setFocusPolicy(Qt::NoFocus);
    (new QVBoxLayout(container))->addWidget(field);
    m_Dialog->layout()->addWidget(container);
    QCoreApplication::processEvents();
    container->setFocus();

    this->SetValue(field, "typed");

    CPPUNIT_ASSERT_EQUAL(std::string("typed"), field->text().toStdString());
  }

  void SetValue_ForANumberField_RejectsText()
  {
    CPPUNIT_ASSERT_THROW(this->SetValue(m_Count, "many"), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(this->SetValue(m_Canvas, "1"), mitk::GuiInvalidInputException);
  }

  void Click_OnAnItemAtAPath_TakesASlashInANameAsPartOfTheName()
  {
    auto* tree = new QTreeWidget;
    tree->setHeaderHidden(true);
    auto* utilities = new QTreeWidgetItem(tree, { "Utilities" });
    auto* inspector = new QTreeWidgetItem(utilities, { "Undo/Redo Inspector" });
    auto* other = new QTreeWidgetItem(tree, { "Undo" });
    new QTreeWidgetItem(other, { "Redo Inspector" });
    m_Dialog->layout()->addWidget(tree);
    QCoreApplication::processEvents();

    const auto note = m_Driver->Click(this->Id(tree), "Utilities/Undo/Redo Inspector", Qt::LeftButton, false, Qt::NoModifier);
    HandleInput();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), tree->currentItem() == inspector);

    this->Click(tree, "Undo/Redo Inspector");
    CPPUNIT_ASSERT_MESSAGE("An item of exactly that name wins over a path", tree->currentItem() == inspector);

    CPPUNIT_ASSERT_THROW(
      m_Driver->Click(this->Id(tree), "Undo/Redo Inspector/Nothing", Qt::LeftButton, false, Qt::NoModifier),
      mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_MESSAGE("A path that leads nowhere selects nothing else", tree->currentItem() == inspector);
  }

  void Hover_OnAnItem_MovesTheMouseThere()
  {
    m_List->setMouseTracking(true);
    QString entered;
    QObject::connect(m_List, &QListWidget::itemEntered, [&entered](QListWidgetItem* item) { entered = item->text(); });

    const auto note = m_Driver->Hover(this->Id(m_List), false, "Beta");
    HandleInput();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.contains("\"Beta\""));
    CPPUNIT_ASSERT_MESSAGE(entered.toStdString(), entered == "Beta");
    CPPUNIT_ASSERT(m_List->selectedItems().isEmpty());

    CPPUNIT_ASSERT_THROW(m_Driver->Hover(this->Id(m_List), false, "Delta"), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_THROW(m_Driver->Hover(this->Id(m_Apply), false, "Beta"), mitk::GuiInvalidInputException);
  }

  void ShowToolTip_ReadsWhatShowsWhereTheMouseRests()
  {
    m_Disabled->setToolTip("Only after Apply");
    m_List->item(1)->setToolTip("The second letter");

    const auto disabled = m_Driver->ShowToolTip(this->Id(m_Disabled), QString(), std::nullopt);
    const auto item = m_Driver->ShowToolTip(this->Id(m_List), "Beta", std::nullopt);
    const auto right = m_Driver->ShowToolTip(this->Id(m_Canvas), QString(), this->OnCanvasShot(150.0, 50.0));
    const auto left = m_Driver->ShowToolTip(this->Id(m_Canvas), QString(), this->OnCanvasShot(20.0, 50.0));
    const auto none = m_Driver->ShowToolTip(this->Id(m_Apply), QString(), std::nullopt);

    const auto all = QStringList({ disabled, item, right, left, none }).join("\n").toStdString();
    CPPUNIT_ASSERT_MESSAGE(all, disabled.endsWith("The tool tip reads: \"Only after Apply\""));
    CPPUNIT_ASSERT_MESSAGE(item.toStdString(), item.contains("\"Beta\"") && item.endsWith("\"The second letter\""));
    CPPUNIT_ASSERT_MESSAGE(right.toStdString(), right.endsWith("\"Right half\""));
    CPPUNIT_ASSERT_MESSAGE(left.toStdString(), left.endsWith("\"Left half\""));
    CPPUNIT_ASSERT_MESSAGE(none.toStdString(), none.endsWith("No tool tip shows there."));

    // A point on the dialog finds the control under it.
    const auto center = m_Disabled->mapTo(m_Dialog.get(), m_Disabled->rect().center()) * m_Dialog->devicePixelRatioF();
    const auto byPoint = m_Driver->ShowToolTip(this->Id(m_Dialog.get()), QString(), QPointF(center));
    CPPUNIT_ASSERT_MESSAGE(byPoint.toStdString(), byPoint.endsWith("\"Only after Apply\""));

    CPPUNIT_ASSERT_THROW(m_Driver->ShowToolTip(this->Id(m_Canvas), QString(), QPointF(500.0, 5.0)), mitk::GuiInvalidInputException);
  }

  void Hover_AfterLeavingTheWindow_EntersTheWidgetAgain()
  {
    m_Driver->Hover(this->Id(m_Canvas), false);
    HandleInput();
    CPPUNIT_ASSERT_EQUAL(1, m_Canvas->Enters);

    m_Driver->Hover(this->Id(m_Canvas), true);
    HandleInput();
    CPPUNIT_ASSERT_EQUAL(1, m_Canvas->Leaves);

    // Views show controls when the mouse enters, like the menu of a render window.
    m_Driver->Hover(this->Id(m_Canvas), false);
    HandleInput();
    CPPUNIT_ASSERT_EQUAL(2, m_Canvas->Enters);
  }

  void SetValue_ClicksIntoTheField()
  {
    m_Apply->setFocus();

    const auto note = this->SetValue(m_Name, "second", false);

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.startsWith("Clicked into"));
    CPPUNIT_ASSERT_MESSAGE("As after the click of a user, the field has the keyboard", m_Name->hasFocus());
  }

  void SetValue_ChoosesAnOptionInTheOpenedList()
  {
    QStringList activated;
    QObject::connect(m_Method, &QComboBox::textActivated, [&activated](const QString& text) { activated << text; });

    const auto note = m_Driver->SetValue(this->Id(m_Method), "Exact", QString(), true);
    HandleInput();

    CPPUNIT_ASSERT_MESSAGE("The first click opens the list", m_Method->view()->isVisible());
    CPPUNIT_ASSERT(m_Driver->TakeState(nullptr).HasPendingInput);

    this->HandleAllInput();

    const auto report = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);
    const auto outcome = QString("chosen: \"%1\", activated: \"%2\", list %3, report: %4")
      .arg(m_Method->currentText(), activated.join(", "), m_Method->view()->isVisible() ? "open" : "closed", report)
      .toStdString();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.startsWith("Opened the dropdown"));
    CPPUNIT_ASSERT_MESSAGE("The option of that very text wins over one that only contains it. " + outcome, m_Method->currentText() == "Exact");
    CPPUNIT_ASSERT_MESSAGE(outcome, activated == QStringList{ "Exact" });
    CPPUNIT_ASSERT_MESSAGE("The second click closes the list. " + outcome, !m_Method->view()->isVisible());
    CPPUNIT_ASSERT_MESSAGE(outcome, !report.contains("without the mouse"));

    CPPUNIT_ASSERT_THROW(this->SetValue(m_Method, "Slow"), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_THROW(this->SetValue(m_Method, ""), mitk::GuiActionRefusedException);
  }

  void SetValue_ForAnEditableDropdown_TypesTextThatIsOnlyPartOfAnOption()
  {
    auto* unit = new QComboBox;
    unit->setEditable(true);
    unit->addItems({ "10 mm", "100 mm" });
    unit->setCurrentIndex(1);
    m_Dialog->layout()->addWidget(unit);
    QCoreApplication::processEvents();

    this->SetValue(unit, "0 mm");
    CPPUNIT_ASSERT_EQUAL(std::string("0 mm"), unit->currentText().toStdString());

    this->SetValue(unit, "");
    CPPUNIT_ASSERT_EQUAL(std::string(), unit->currentText().toStdString());
  }

  void Click_OnAnOptionOfAnOpenDropdown_ChoosesIt()
  {
    m_Method->showPopup();
    QCoreApplication::processEvents();

    auto* list = m_Method->view();
    const auto popupId = this->Id(list->window());
    const auto state = m_Driver->TakeState(nullptr);
    const auto screenshot = m_Driver->TakeScreenshot(popupId, false);

    // The list ignores a release of the mouse right after it opened.
    QElapsedTimer timer;
    timer.start();

    while (timer.elapsed() < QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

    m_Driver->Click(this->Id(list), "Exact", Qt::LeftButton, false, Qt::NoModifier);
    HandleInput();

    CPPUNIT_ASSERT_MESSAGE("The open list is listed like a dialog", state.Dialogs.count(popupId) == 1);
    CPPUNIT_ASSERT(!screenshot.isNull());
    CPPUNIT_ASSERT(m_Method->currentText() == "Exact");
    CPPUNIT_ASSERT(!list->isVisible());
  }

  void SetValue_ChecksABox()
  {
    this->SetValue(m_Smooth, "true");
    CPPUNIT_ASSERT(m_Smooth->isChecked());

    this->SetValue(m_Smooth, "true");
    CPPUNIT_ASSERT_MESSAGE("A box that is checked already stays checked", m_Smooth->isChecked());

    this->SetValue(m_Smooth, "false");
    CPPUNIT_ASSERT(!m_Smooth->isChecked());

    CPPUNIT_ASSERT_THROW(this->SetValue(m_Smooth, "maybe"), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(this->SetValue(m_Apply, "true"), mitk::GuiInvalidInputException);
  }

  void SetValue_ForCheckBoxesWithThreeStates_ClicksUntilTheStateIsReached()
  {
    m_Smooth->setTristate(true);
    QCoreApplication::processEvents();

    int clicks = 0;
    QObject::connect(m_Smooth, &QCheckBox::clicked, [&clicks]() { ++clicks; });

    this->SetValue(m_Smooth, "true");
    CPPUNIT_ASSERT(m_Smooth->checkState() == Qt::Checked);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Unchecked, partially checked, checked", 2, clicks);

    m_Smooth->setCheckState(Qt::PartiallyChecked);
    const auto note = this->SetValue(m_Smooth, "true");
    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), m_Smooth->checkState() == Qt::Checked);

    auto* beta = m_List->item(1);
    beta->setFlags(beta->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsUserTristate);
    beta->setCheckState(Qt::Unchecked);
    QCoreApplication::processEvents();

    this->SetValue(m_List, "true", true, "Beta");
    CPPUNIT_ASSERT(beta->checkState() == Qt::Checked);

    beta->setCheckState(Qt::PartiallyChecked);
    this->SetValue(m_List, "false", true, "Beta");
    CPPUNIT_ASSERT(beta->checkState() == Qt::Unchecked);
  }

  void SetValue_ForACheckBoxWhoseClickOpensADialog_ClicksOnlyOnce()
  {
    // Takes two clicks to get from unchecked to checked.
    m_Smooth->setTristate(true);
    QCoreApplication::processEvents();

    int clicks = 0;

    QObject::connect(m_Smooth, &QCheckBox::clicked, [&]() {
      ++clicks;

      QDialog question(m_Dialog.get());
      question.setWindowTitle("Really?");
      auto* yes = new QPushButton("Yes", &question);
      QObject::connect(yes, &QPushButton::clicked, &question, &QDialog::accept);
      question.exec();
    });

    QString report;

    QTimer::singleShot(100, [&]() {
      auto* question = QApplication::activeModalWidget();

      if (question == nullptr)
        return;

      report = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);
      m_Driver->Click(this->Id(question->findChild<QPushButton*>()), QString(), Qt::LeftButton, false, Qt::NoModifier);
    });

    m_Driver->SetValue(this->Id(m_Smooth), "true", QString(), true);

    QEventLoop loop;
    QTimer::singleShot(500, &loop, &QEventLoop::quit);
    loop.exec();

    CPPUNIT_ASSERT_EQUAL(1, clicks);
    CPPUNIT_ASSERT(m_Smooth->checkState() == Qt::PartiallyChecked);
    CPPUNIT_ASSERT_MESSAGE(report.toStdString(), report.contains("opened the dialog \"Really?\""));
  }

  void SetValue_UncheckingTheChosenOption_IsRefused()
  {
    auto* axial = new QRadioButton("Axial");
    auto* sagittal = new QRadioButton("Sagittal");
    m_Dialog->layout()->addWidget(axial);
    m_Dialog->layout()->addWidget(sagittal);
    axial->setChecked(true);
    QCoreApplication::processEvents();

    CPPUNIT_ASSERT_THROW(this->SetValue(axial, "false"), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT(axial->isChecked());

    this->SetValue(sagittal, "true");
    CPPUNIT_ASSERT(sagittal->isChecked() && !axial->isChecked());
  }

  void SetValue_ClicksTheCheckBoxOfAGroup()
  {
    QList<bool> clicks;
    QObject::connect(m_Options, &QGroupBox::clicked, [&clicks](bool checked) { clicks << checked; });

    const auto note = this->SetValue(m_Options, "false");

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.startsWith("Clicked the check box"));
    CPPUNIT_ASSERT(!m_Options->isChecked());
    CPPUNIT_ASSERT(clicks == QList<bool>{ false });

    this->SetValue(m_Options, "false");
    CPPUNIT_ASSERT_MESSAGE("A group that is unchecked already is left alone", clicks.size() == 1);
  }

  void SetValue_ClicksTheCheckBoxOfAnItem()
  {
    auto* beta = m_List->item(1);
    beta->setFlags(beta->flags() | Qt::ItemIsUserCheckable);
    beta->setCheckState(Qt::Unchecked);
    QCoreApplication::processEvents();

    int clicks = 0;
    QObject::connect(m_List, &QListWidget::itemClicked, [&clicks]() { ++clicks; });

    const auto note = this->SetValue(m_List, "true", true, "Beta");

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.startsWith("Clicked the check box"));
    CPPUNIT_ASSERT(beta->checkState() == Qt::Checked);
    CPPUNIT_ASSERT_MESSAGE("The list saw a click, as it does from a user", clicks == 1);

    CPPUNIT_ASSERT_THROW(this->SetValue(m_List, "true", true, "Alpha"), mitk::GuiActionRefusedException);
  }

  void SetValue_DragsASlider()
  {
    QList<int> moves;
    int presses = 0;
    int releases = 0;
    QObject::connect(m_Level, &QSlider::sliderMoved, [&moves](int position) { moves << position; });
    QObject::connect(m_Level, &QSlider::sliderPressed, [&presses]() { ++presses; });
    QObject::connect(m_Level, &QSlider::sliderReleased, [&releases]() { ++releases; });

    const auto note = this->SetValue(m_Level, "12");

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.startsWith("Dragged the handle"));
    CPPUNIT_ASSERT_EQUAL(12, m_Level->value());
    CPPUNIT_ASSERT_MESSAGE("The handle passes the values on its way", moves.size() > 1 && moves.last() == 12);
    CPPUNIT_ASSERT(presses == 1 && releases == 1);

    CPPUNIT_ASSERT_THROW(this->SetValue(m_Level, "21"), mitk::GuiActionRefusedException);
  }

  void SetValue_ForASliderValueBetweenTwoPixels_SaysThatItUsedNoMouse()
  {
    m_Level->setRange(0, 100000);

    const auto note = this->SetValue(m_Level, "12345");

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.contains("without the mouse"));
    CPPUNIT_ASSERT_EQUAL(12345, m_Level->value());
  }

  void PressKeys_TriggersAShortcut()
  {
    int triggered = 0;
    auto* action = new QAction("Test", m_Dialog.get());
    action->setShortcut(QKeySequence("Ctrl+T"));
    QObject::connect(action, &QAction::triggered, [&triggered]() { ++triggered; });
    m_Dialog->addAction(action);

    m_Driver->PressKeys(this->Id(m_List), QString(), { "Ctrl+T" });
    HandleInput();

    CPPUNIT_ASSERT_EQUAL(1, triggered);

    // Without a widget, the keys go to what has the focus: the list.
    m_Driver->PressKeys(std::nullopt, QString(), { "Down", "Down" });
    HandleInput();

    CPPUNIT_ASSERT(m_List->currentRow() >= 1);
  }

  void PressKeys_RejectsWhatIsNoKey()
  {
    CPPUNIT_ASSERT_THROW(m_Driver->PressKeys(std::nullopt, QString(), { "Ctrl+Nonsense" }), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(m_Driver->PressKeys(std::nullopt, QString(), {}), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(m_Driver->HoldKeys({ "Ctrl", "Ctrl" }, {}), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT(QmitkGuiDriver::State().HeldInput == m_Driver->TakeState(nullptr).HeldInput);
  }

  void HoldKeys_HoldsAModifierForTheClicksThatFollow()
  {
    const auto note = m_Driver->HoldKeys({ "Ctrl" }, {});
    HandleInput();

    const auto state = m_Driver->TakeState(nullptr);
    const auto modifiersWhileHeld = QGuiApplication::keyboardModifiers();

    this->Click(m_Canvas);
    const auto clickModifiers = m_Canvas->PressModifiers;

    CPPUNIT_ASSERT_THROW(m_Driver->HoldKeys({ "Ctrl" }, {}), mitk::GuiActionRefusedException);

    m_Driver->HoldKeys({}, { "ctrl" });
    HandleInput();

    this->Click(m_Canvas);

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.contains("Ctrl"));
    CPPUNIT_ASSERT_MESSAGE(state.HeldInput.toStdString(), state.HeldInput == "keys Ctrl");
    CPPUNIT_ASSERT_MESSAGE("The application sees the key down before any click", modifiersWhileHeld == Qt::ControlModifier);
    CPPUNIT_ASSERT(clickModifiers == Qt::ControlModifier);
    CPPUNIT_ASSERT_MESSAGE("A released key goes with no click", m_Canvas->PressModifiers == Qt::NoModifier);
    CPPUNIT_ASSERT(m_Driver->TakeState(nullptr).HeldInput.isEmpty());

    CPPUNIT_ASSERT_THROW(m_Driver->HoldKeys({}, { "Shift" }), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_THROW(m_Driver->HoldKeys({ "Ctrl+Z" }, {}), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(m_Driver->HoldKeys({}, {}), mitk::GuiInvalidInputException);
  }

  void PressKeys_WithKeysToReleaseAndHold_DoesNothingUnlessAllCanBeDone()
  {
    m_Driver->HoldKeys({ "Shift" }, {});
    HandleInput();

    CPPUNIT_ASSERT_THROW(m_Driver->PressKeys(this->Id(m_Name), "x", { "Bogus" }, {}, { "Shift" }), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(m_Driver->PressKeys(this->Id(m_Name), "x", {}, { "Shift" }, {}), mitk::GuiActionRefusedException);
    this->HandleAllInput();

    CPPUNIT_ASSERT_MESSAGE("Nothing was typed", m_Name->text() == "first");
    CPPUNIT_ASSERT_MESSAGE("Nothing was released", m_Driver->TakeState(nullptr).HeldInput == "keys Shift");

    // A key that is released first can be held again last.
    m_Driver->PressKeys(this->Id(m_Name), "x", {}, { "Shift" }, { "Shift" });
    this->HandleAllInput();

    CPPUNIT_ASSERT_EQUAL(std::string("firstx"), m_Name->text().toStdString());
    CPPUNIT_ASSERT(m_Driver->TakeState(nullptr).HeldInput == "keys Shift");

    m_Driver->HoldKeys({}, { "Shift" });
    HandleInput();
  }

  void HoldKeys_TypesWithAHeldShift()
  {
    m_Driver->HoldKeys({ "Shift" }, {});
    HandleInput();

    m_Driver->PressKeys(this->Id(m_Name), QString(), { "End", "Home" });
    HandleInput();

    m_Driver->HoldKeys({}, { "Shift" });
    HandleInput();

    CPPUNIT_ASSERT_MESSAGE("Shift with End and Home selects", m_Name->selectedText() == "first");
  }

  void PerformGesture_DragsAlongThePath()
  {
    QmitkGuiDriver::Gesture gesture;
    gesture.WidgetId = this->Id(m_Canvas);
    gesture.Points = { this->OnCanvasShot(10.0, 10.0), this->OnCanvasShot(110.0, 60.0), this->OnCanvasShot(150.0, 20.0) };
    gesture.Modifiers = Qt::ShiftModifier;

    m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Canvas->Presses.size());
    CPPUNIT_ASSERT(m_Canvas->Presses.front() == QPoint(10, 10));
    CPPUNIT_ASSERT(m_Canvas->PressModifiers == Qt::ShiftModifier);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Canvas->Releases.size());
    CPPUNIT_ASSERT(m_Canvas->Releases.front() == QPoint(150, 20));
    CPPUNIT_ASSERT_MESSAGE("The mouse moves in small steps, not in jumps", m_Canvas->MovesWhilePressed > 50);
    CPPUNIT_ASSERT_MESSAGE(m_Canvas->PressDebug.toStdString(), m_Canvas->PressedAfterHover);
  }

  void PerformGesture_WithOnePoint_Clicks()
  {
    QmitkGuiDriver::Gesture gesture;
    gesture.WidgetId = this->Id(m_Canvas);
    gesture.Points = { this->OnCanvasShot(30.0, 40.0) };

    m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Canvas->Presses.size());
    CPPUNIT_ASSERT(m_Canvas->Presses.front() == QPoint(30, 40));
    CPPUNIT_ASSERT_EQUAL(0, m_Canvas->DoubleClicks);

    gesture.DoubleClick = true;
    m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT_EQUAL(1, m_Canvas->DoubleClicks);
  }

  void PerformGesture_OutsideTheWidget_IsRejected()
  {
    QmitkGuiDriver::Gesture gesture;
    gesture.WidgetId = this->Id(m_Canvas);
    gesture.Points = { { 10.0, 10.0 }, { 500.0, 10.0 } };

    CPPUNIT_ASSERT_THROW(m_Driver->PerformGesture(gesture), mitk::GuiInvalidInputException);

    gesture.Points.clear();
    CPPUNIT_ASSERT_THROW(m_Driver->PerformGesture(gesture), mitk::GuiInvalidInputException);
  }

  void PerformGesture_CanHoldTheButtonBetweenTwoGestures()
  {
    QmitkGuiDriver::Gesture gesture;
    gesture.WidgetId = this->Id(m_Canvas);
    gesture.Points = { this->OnCanvasShot(10.0, 10.0), this->OnCanvasShot(60.0, 40.0) };
    gesture.Release = false;

    m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Canvas->Presses.size());
    CPPUNIT_ASSERT_MESSAGE("The button stays pressed", m_Canvas->Releases.empty());

    const auto movesOfTheFirstPart = m_Canvas->MovesWhilePressed;

    gesture.Points = { this->OnCanvasShot(150.0, 20.0) };
    gesture.Press = false;
    gesture.Release = true;

    m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT_MESSAGE("The second part presses nothing", m_Canvas->Presses.size() == 1);
    CPPUNIT_ASSERT_MESSAGE("The drag goes on", m_Canvas->MovesWhilePressed > movesOfTheFirstPart);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Canvas->Releases.size());
    CPPUNIT_ASSERT(m_Canvas->Releases.front() == QPoint(150, 20));

    gesture.DoubleClick = true;
    CPPUNIT_ASSERT_THROW(m_Driver->PerformGesture(gesture), mitk::GuiInvalidInputException);
  }

  void PerformGesture_WhileAnotherButtonIsHeld_PressesBoth()
  {
    QmitkGuiDriver::Gesture hold;
    hold.WidgetId = this->Id(m_Canvas);
    hold.Points = { { 10.0, 10.0 } };
    hold.Release = false;

    m_Driver->PerformGesture(hold);
    this->HandleAllInput();

    QmitkGuiDriver::Gesture click = hold;
    click.Button = Qt::RightButton;
    click.Release = true;

    m_Driver->PerformGesture(click);
    this->HandleAllInput();

    const auto buttons = m_Canvas->PressButtons;
    const auto heldInput = m_Driver->TakeState(nullptr).HeldInput;

    hold.Press = false;
    hold.Release = true;
    m_Driver->PerformGesture(hold);
    this->HandleAllInput();

    CPPUNIT_ASSERT(buttons == (Qt::LeftButton | Qt::RightButton));
    CPPUNIT_ASSERT_MESSAGE(heldInput.toStdString(), heldInput == "mouse buttons left");
    CPPUNIT_ASSERT(m_Driver->TakeState(nullptr).HeldInput.isEmpty());
  }

  void PerformGesture_WithoutPressAndRelease_OnlyMovesTheMouse()
  {
    QmitkGuiDriver::Gesture gesture;
    gesture.WidgetId = this->Id(m_Canvas);
    gesture.Points = { { 30.0, 40.0 } };
    gesture.Press = false;
    gesture.Release = false;

    m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT(m_Canvas->Moves > 0);
    CPPUNIT_ASSERT(m_Canvas->Presses.empty() && m_Canvas->Releases.empty() && m_Canvas->MovesWhilePressed == 0);

    // A view takes a release as the end of a click, so none may come without a press.
    gesture.Release = true;
    const auto note = m_Driver->PerformGesture(gesture);
    this->HandleAllInput();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), m_Canvas->Releases.empty() && !note.contains("released"));
  }

  void Drop_HandsTheDataOfAnItemToTheTarget()
  {
    m_List->setDragEnabled(true);
    auto* target = new DropTarget;
    m_Dialog->layout()->addWidget(target);
    QCoreApplication::processEvents();

    const auto note = m_Driver->Drop(this->Id(m_List), "Beta", this->Id(target), QString(), QPointF(30.0, 20.0), QmitkGuiDriver::DropPlace::On, Qt::IgnoreAction);
    HandleInput();
    const auto report = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.startsWith("Dragged the item \"Beta\""));
    CPPUNIT_ASSERT_EQUAL(1, target->Drops);
    CPPUNIT_ASSERT(target->Formats.contains("application/x-qabstractitemmodeldatalist"));
    CPPUNIT_ASSERT(target->Position == (QPointF(30.0, 20.0) / target->devicePixelRatioF()).toPoint());
    CPPUNIT_ASSERT_MESSAGE(report.toStdString(), report.contains("took the drop as a copy"));

    target->Accepts = false;
    m_Driver->Drop(this->Id(m_List), "Beta", this->Id(target), QString(), std::nullopt, QmitkGuiDriver::DropPlace::On, Qt::IgnoreAction);
    HandleInput();
    const auto refused = m_Driver->Report(QmitkGuiDriver::State(), QmitkGuiDriver::State(), true, 1.0);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("What the target does not accept is not dropped", 1, target->Drops);
    CPPUNIT_ASSERT_MESSAGE(refused.toStdString(), refused.contains("did not accept the drop"));

    CPPUNIT_ASSERT_THROW(m_Driver->Drop(this->Id(m_Apply), QString(), this->Id(target), QString(), std::nullopt, QmitkGuiDriver::DropPlace::On, Qt::IgnoreAction), mitk::GuiActionRefusedException);

    m_List->setDragEnabled(false);
    CPPUNIT_ASSERT_THROW(m_Driver->Drop(this->Id(m_List), "Beta", this->Id(target), QString(), std::nullopt, QmitkGuiDriver::DropPlace::On, Qt::IgnoreAction), mitk::GuiActionRefusedException);

    delete target;
  }

  void Drop_FromATableWithAHiddenColumn_LeavesItsCellsOut()
  {
    QStandardItemModel model(1, 2);
    model.setItem(0, 0, new QStandardItem("Liver"));
    model.setItem(0, 1, new QStandardItem("hidden"));

    auto* table = new QTableView;
    table->setModel(&model);
    table->setDragEnabled(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->hideColumn(1);
    table->selectRow(0);

    auto* target = new DropTarget;
    m_Dialog->layout()->addWidget(table);
    m_Dialog->layout()->addWidget(target);
    QCoreApplication::processEvents();

    m_Driver->Drop(this->Id(table), QString(), this->Id(target), QString(), std::nullopt, QmitkGuiDriver::DropPlace::On, Qt::IgnoreAction);
    HandleInput();

    CPPUNIT_ASSERT_EQUAL(1, target->Drops);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Only the cell that shows", 1, target->Cells);

    delete target;
    delete table;
  }

  void Drop_AboveAnItem_InsertsBetweenItems()
  {
    QStandardItemModel model;

    for (const auto& name : { "Liver", "Spleen", "Kidney" })
      model.appendRow(new QStandardItem(name));

    auto* tree = new QTreeView;
    tree->setHeaderHidden(true);
    tree->setModel(&model);
    tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_Dialog->layout()->addWidget(tree);
    QCoreApplication::processEvents();

    const auto note = m_Driver->Drop(this->Id(tree), "Kidney", this->Id(tree), "Liver", std::nullopt, QmitkGuiDriver::DropPlace::Above, Qt::IgnoreAction);
    HandleInput();

    QStringList names;

    for (int row = 0; row < model.rowCount(); ++row)
      names << model.item(row)->text();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString() + "\n" + names.join(", ").toStdString(), names.startsWith("Kidney") && names.size() == 4);

    // Only a drag of the system tells such a view that the drop comes from itself.
    tree->setDragDropMode(QAbstractItemView::InternalMove);
    CPPUNIT_ASSERT_THROW(m_Driver->Drop(this->Id(tree), "Spleen", this->Id(tree), "Liver", std::nullopt, QmitkGuiDriver::DropPlace::Above, Qt::IgnoreAction), mitk::GuiActionRefusedException);

    delete tree;
  }

  void PerformGesture_ThatWouldStartADragOfTheSystem_IsRefused()
  {
    m_List->setDragEnabled(true);
    const auto beta = QPointF(m_List->viewport()->mapTo(m_List, m_List->visualItemRect(m_List->item(1)).center())) * m_List->devicePixelRatioF();

    QmitkGuiDriver::Gesture drag;
    drag.WidgetId = this->Id(m_List);
    drag.Points = { beta, beta + QPointF(30.0, 0.0) };

    CPPUNIT_ASSERT_THROW(m_Driver->PerformGesture(drag), mitk::GuiActionRefusedException);

    // A click is no drag.
    drag.Points.resize(1);
    m_Driver->PerformGesture(drag);
    this->HandleAllInput();
    CPPUNIT_ASSERT(m_List->currentRow() == 1);

    m_List->setDragEnabled(false);
    drag.Points.push_back(drag.Points.front() + QPointF(30.0, 0.0));
    m_Driver->PerformGesture(drag);
    this->HandleAllInput();

    QMenu menu;
    menu.addAction("Large entry to drag over");
    menu.popup(m_Dialog->mapToGlobal(QPoint(0, 0)));
    QCoreApplication::processEvents();

    QmitkGuiDriver::Gesture menuDrag;
    menuDrag.WidgetId = this->Id(&menu);
    menuDrag.Points = { { 5.0, 5.0 }, { 40.0, 5.0 } };

    CPPUNIT_ASSERT_THROW(m_Driver->PerformGesture(menuDrag), mitk::GuiActionRefusedException);
    menu.close();
  }

  void Actions_ThatAreRefused_LeaveAnOpenMenuOpen()
  {
    QMenu menu;
    menu.addAction("Entry");
    menu.popup(m_Dialog->mapToGlobal(QPoint(0, 0)));
    QCoreApplication::processEvents();

    QmitkGuiDriver::Gesture gesture;
    gesture.WidgetId = this->Id(m_Canvas);
    gesture.Points = { { 10.0, 10.0 } };
    gesture.DoubleClick = true;
    gesture.Release = false;

    CPPUNIT_ASSERT_THROW(this->Click(m_List, "Delta"), mitk::GuiActionRefusedException);
    CPPUNIT_ASSERT_THROW(this->SetValue(m_Smooth, "maybe"), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT_THROW(m_Driver->PerformGesture(gesture), mitk::GuiInvalidInputException);
    CPPUNIT_ASSERT(menu.isVisible());

    this->Click(m_Apply);
    CPPUNIT_ASSERT_MESSAGE("Input outside of the menu closes it", !menu.isVisible());
    CPPUNIT_ASSERT_EQUAL(1, m_ApplyClicks);
  }

  void DescribeCursor_NamesTheCursorOverAWidget()
  {
    CPPUNIT_ASSERT(m_Driver->DescribeCursor(std::nullopt) == "none");

    m_Apply->setCursor(Qt::CrossCursor);
    CPPUNIT_ASSERT(m_Driver->DescribeCursor(this->Id(m_Apply)) == "cross");
    CPPUNIT_ASSERT(m_Driver->TakeCursorImage(this->Id(m_Apply)).isNull());

    // What the application sets for all of its windows hides the cursor of a widget.
    QApplication::setOverrideCursor(Qt::PointingHandCursor);
    const auto shape = m_Driver->DescribeCursor(this->Id(m_Apply));
    QApplication::restoreOverrideCursor();
    CPPUNIT_ASSERT_MESSAGE(shape.toStdString(), shape == "pointing hand");

    QPixmap pixmap(24, 16);
    pixmap.fill(Qt::red);
    QApplication::setOverrideCursor(QCursor(pixmap));
    const auto description = m_Driver->DescribeCursor(std::nullopt);
    const auto image = m_Driver->TakeCursorImage(std::nullopt);
    QApplication::restoreOverrideCursor();

    CPPUNIT_ASSERT_MESSAGE(description.toStdString(), description == "an image of 24 x 16 pixels");
    CPPUNIT_ASSERT(image.size() == QSize(24, 16));
  }

  void ResizeWindow_ResizesTheWindowOfTheWidget()
  {
    const auto note = m_Driver->ResizeWindow(this->Id(m_Apply), QSize(640, 900));
    QCoreApplication::processEvents();

    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), m_Dialog->size() == QSize(640, 900));
    CPPUNIT_ASSERT_THROW(m_Driver->ResizeWindow(this->Id(m_Apply), QSize(0, 100)), mitk::GuiInvalidInputException);
  }

  void BringToForeground_SaysWhatCameOfIt()
  {
    // Whether the system complies is its own affair, and tests run without a window system.
    const auto note = m_Driver->BringToForeground(this->Id(m_Apply));
    CPPUNIT_ASSERT(note.contains(m_Dialog->windowTitle()));

    // The windows of the minimal platform are none of the system, which
    // would otherwise be asked about the windows of other applications.
    CPPUNIT_ASSERT_MESSAGE(note.toStdString(), note.contains("cannot be told"));
    CPPUNIT_ASSERT_THROW(m_Driver->BringToForeground(4711), mitk::GuiWidgetNotFoundException);
  }

  void Scroll_TurnsTheWheel()
  {
    m_Driver->Scroll(this->Id(m_Canvas), -3, Qt::NoModifier);
    HandleInput();

    CPPUNIT_ASSERT_EQUAL(-3 * QWheelEvent::DefaultDeltasPerStep, m_Canvas->WheelDelta);
    CPPUNIT_ASSERT(m_Canvas->WheelModifiers == Qt::NoModifier);

    m_Driver->Scroll(this->Id(m_Canvas), 1, Qt::ControlModifier);
    HandleInput();

    CPPUNIT_ASSERT(m_Canvas->WheelModifiers == Qt::ControlModifier);
  }

  void TakeScreenshot_ShowsTheWidget()
  {
    const auto image = m_Driver->TakeScreenshot(this->Id(m_Canvas), true);
    CPPUNIT_ASSERT(image.size() == m_Canvas->size() * m_Canvas->devicePixelRatioF());

    const auto plain = m_Driver->TakeScreenshot(this->Id(m_Canvas), false);
    CPPUNIT_ASSERT_MESSAGE("The grid counts the pixels of the screenshot", image.pixel(50, 25) != plain.pixel(50, 25));
    CPPUNIT_ASSERT(image.pixel(40, 25) == plain.pixel(40, 25));
  }

  void Report_NamesWhatChanged()
  {
    const auto before = m_Driver->TakeState(nullptr);

    m_Status->setText("Done");
    m_Disabled->hide();

    const auto after = m_Driver->TakeState(nullptr);
    CPPUNIT_ASSERT(!(before == after));

    const auto report = m_Driver->Report(before, after, true, 20.0);

    CPPUNIT_ASSERT(report.contains(QString("~ [%1] label \"Done\"").arg(this->Id(m_Status))));
    CPPUNIT_ASSERT(report.contains(QString("- [%1] button \"Not now\"").arg(this->Id(m_Disabled))));
    CPPUNIT_ASSERT_MESSAGE("What stayed the same is not reported", !report.contains("Apply"));

    CPPUNIT_ASSERT(m_Driver->Report(after, after, true, 20.0).contains("No widget changed."));
  }

  void Report_TellsANewNodeFromARemovedOne()
  {
    auto dataStorage = mitk::StandaloneDataStorage::New();
    auto preview = mitk::DataNode::New();
    preview->SetName("Preview");
    dataStorage->Add(preview);
    auto kept = mitk::DataNode::New();
    kept->SetName("Kept");
    dataStorage->Add(kept);

    const auto before = m_Driver->TakeState(dataStorage);

    // The new node is likely to get the address of the removed one.
    dataStorage->Remove(preview);
    preview = nullptr;
    auto result = mitk::DataNode::New();
    result->SetName("Result");
    dataStorage->Add(result);
    kept->SetName("Renamed");

    const auto after = m_Driver->TakeState(dataStorage);
    const auto report = m_Driver->Report(before, after, true, 1.0);

    CPPUNIT_ASSERT_MESSAGE(report.toStdString(), report.contains("\"Result\" added") && report.contains("\"Preview\" removed"));
    CPPUNIT_ASSERT_MESSAGE(report.toStdString(), report.contains("\"Kept\" renamed to \"Renamed\""));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkGuiDriver)
