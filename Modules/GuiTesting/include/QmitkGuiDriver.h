/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkGuiDriver_h
#define QmitkGuiDriver_h

#include <MitkGuiTestingExports.h>

#include <QmitkWidgetInspector.h>

#include <mitkDataStorage.h>
#include <mitkWeakPointer.h>

#include <QImage>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * \brief Operates the widgets of the application like a user, for tests.
 *
 * Widgets are named by the ids of a QmitkWidgetInspector. An action checks
 * that the application would take the input from a user, and then posts it
 * to the event loop instead of running it: a dialog that the input opens
 * would otherwise block the caller. What an action returns says what exactly
 * was done; what it led to shows in the states taken before and after.
 *
 * The input goes the way of a user's input, see QmitkGuiInput: values are
 * set by clicking, dragging and typing. Where the mouse cannot do it, a
 * widget is told its new value directly, and what the action returns says
 * so: a slider that is none of QSlider or whose value lies between two
 * positions of the mouse, a check box whose position the style does not
 * tell, and the size of a window.
 *
 * While a driver exists, the application shows Qt's own dialogs instead of
 * those of the system, whose widgets a driver cannot reach, and the lists
 * of dropdowns and tool tips show without an animation.
 *
 * Use only in the GUI thread.
 *
 * \throw mitk::GuiWidgetNotFoundException, mitk::GuiActionRefusedException,
 *        and mitk::GuiInvalidInputException from all actions.
 */
class MITKGUITESTING_EXPORT QmitkGuiDriver
{
public:
  /** \brief What a client can observe of the application at one moment. */
  struct State
  {
    /** \brief Widget id to its window id and description. */
    std::map<int, std::pair<int, QString>> Widgets;

    /** \brief Id to description of the dialogs and menus. */
    std::map<int, QString> Dialogs;

    /**
     * \brief Data node to its name and the modification time of its data.
     *
     * A node is named by a number that no other node of the driver had,
     * unlike its address, which a later node can get.
     */
    std::map<unsigned long, std::pair<std::string, itk::ModifiedTimeType>> Data;

    QStringList Tasks;

    /** \brief The mouse cursor that the application set for all of its windows, see DescribeCursor(). */
    QString Cursor;

    /** \brief Whether a dialog waits for an answer, and running tasks may wait with it. */
    bool HasModalDialog = false;

    /** \brief Whether input of an action has not reached the application yet. */
    bool HasPendingInput = false;

    /** \brief The keys and mouse buttons that are held down, as text, or empty. */
    QString HeldInput;

    bool operator==(const State& other) const = default;
  };

  /** \brief A path of the mouse over a widget, in the pixel coordinates of its screenshot. */
  struct Gesture
  {
    int WidgetId = 0;

    /**
   * \brief One point is a click; with more, the button is held from the first to the last.
   *
   * A button that an earlier gesture holds stays down, so two buttons can be down at once.
   */
    std::vector<QPointF> Points;

    Qt::MouseButton Button = Qt::LeftButton;
    Qt::KeyboardModifiers Modifiers = Qt::NoModifier;

    /** \brief End with a double-click at the last point. */
    bool DoubleClick = false;

    /**
     * \brief Press the button at the first point. Without, the mouse only
     *        moves: over the widget, or on with a button that an earlier
     *        gesture left pressed.
     */
    bool Press = true;

    /**
     * \brief Release the button at the last point. Without, it stays pressed,
     *        so that the application can be looked at in the middle of a
     *        drag; a later gesture releases it.
     */
    bool Release = true;
  };

  /** \brief What the clipboard of the system holds. */
  struct ClipboardContent
  {
    /** \brief The formats, as MIME types, each with its data. */
    std::vector<std::pair<QString, QByteArray>> Formats;

    /** \brief The image of the clipboard, or a null image if it holds none. */
    QImage Image;

    /** \brief The plain text of the clipboard, as an application pastes it; a format of its own when written. */
    QString Text;
  };

  QmitkGuiDriver();
  ~QmitkGuiDriver();

  QmitkGuiDriver(const QmitkGuiDriver&) = delete;
  QmitkGuiDriver& operator=(const QmitkGuiDriver&) = delete;

  QmitkWidgetInspector& GetInspector();

  /** \brief The overview of QmitkWidgetInspector::DescribeWorkbench() with the running tasks. */
  QString DescribeWorkbench();

  /** \brief The widgets inside the one with the given id, or inside the main window. */
  QString DescribeTree(std::optional<int> id);

  /** \param dataStorage May be null. */
  State TakeState(const mitk::DataStorage* dataStorage);

  /** \brief What changed between two states, as text. */
  QString Report(const State& before, const State& after, bool settled, double timeoutSeconds);

  /**
   * \brief Click a widget, or with \p item an item of a list, tree or table,
   *        an entry of a menu or menu bar, or a tab.
   *
   * "Parent/Child" tells apart items of the same name.
   */
  QString Click(int id, const QString& item, Qt::MouseButton button, bool doubleClick, Qt::KeyboardModifiers modifiers);

  /**
   * \brief Change the value of a control: a dropdown (an option's text), a
   *        number field or slider (a number), a text field or text area
   *        (text), a checkbox, checkable button or group (true or false),
   *        tabs (a tab's text), or a list or tree (an item's text, which
   *        selects it; or, with \p item, true or false for its check box).
   *
   * As a user would: an option is clicked in the opened list of the
   * dropdown, the handle of a slider is dragged, check boxes are clicked,
   * and a field is clicked into before all it holds is replaced by typing.
   *
   * \param pressReturn Press Return after typing into a text or number
   *        field, which is what makes many fields apply their value. In a
   *        dialog, it also presses the default button.
   */
  QString SetValue(int id, const QString& value, const QString& item, bool pressReturn);

  /**
   * \brief Have the window system show a window in front of all others and
   *        give it the keyboard, which input by this class does not need.
   *
   * \param id A widget of the window; without one, the dialog that waits
   *        for an answer, or else the main window.
   */
  QString BringToForeground(std::optional<int> id);

  /** \brief Give the window of the widget a new size, in the pixels of the widgets. */
  QString ResizeWindow(int id, const QSize& size);

  /**
   * \brief The mouse cursor over a widget: its shape in words like "arrow"
   *        or "pointing hand", or that it is an image.
   *
   * The cursor that the application set for all of its windows comes first,
   * as on screen. Without \p id, only that one is described, "none" if
   * there is none.
   */
  QString DescribeCursor(std::optional<int> id) const;

  /** \brief The image of the cursor that DescribeCursor() calls an image, or else a null image. */
  QImage TakeCursorImage(std::optional<int> id) const;

  /**
   * \brief Release the keys \p up, type text, press keys like "Ctrl+Z" or
   *        "Delete", and press the keys \p down and hold them, in this order.
   *
   * Nothing of it happens unless all of it can, see HoldKeys() for held keys.
   *
   * \param id The widget that gets the keyboard focus before the typing;
   *        without one, the input goes to whatever has the focus.
   * \param keys Key sequences in the portable text format of QKeySequence.
   */
  QString PressKeys(std::optional<int> id, const QString& text, const QStringList& keys, const QStringList& down = {}, const QStringList& up = {});

  /**
   * \brief Release keys that are held down, then press keys and hold them
   *        down, for whatever has the keyboard focus.
   *
   * A held modifier key like Ctrl goes with all later input, also with the
   * mouse, until it is released, like a key that a user holds down while
   * clicking.
   *
   * \param down Single keys like "Ctrl", "Shift" or "Space".
   */
  QString HoldKeys(const QStringList& down, const QStringList& up);

  /**
   * \brief Refuses a drag that would start the drag and drop of the system,
   *        which waits for the real mouse: one that starts on an item that
   *        can be dragged, or one inside a popup. Drop() stands in for the
   *        former.
   */
  QString PerformGesture(const Gesture& gesture);

  /** \brief Where on an item of a list, tree or table something is dropped. */
  enum class DropPlace
  {
    On,
    Above,
    Below
  };

  /**
   * \brief Drag items of a list, tree or table and drop them on a widget,
   *        without the drag and drop loop of the system, which would wait for
   *        the real mouse.
   *
   * The data is what the source would drag: with \p item, that item, or the
   * whole selection if the item is part of it, as a press on it would drag;
   * without, the selection. The target gets the drag over it and the drop
   * as from the window system, with the action it accepts. A view whose
   * drag and drop mode is InternalMove is refused as the target: it takes
   * only drags that it started itself, which only a drag of the system can
   * tell it.
   *
   * \param targetItem An item of the target, if that is a list, tree or table.
   * \param point Where on the target, in the pixels of its screenshot;
   *        without it and without \p targetItem, the middle of the target.
   * \param actions What the drag offers; without, what the source offers.
   */
  QString Drop(int sourceId, const QString& item, int targetId, const QString& targetItem, std::optional<QPointF> point,
               DropPlace place, Qt::DropActions actions);

  /**
   * \brief Move the mouse onto the widget, with \p item onto an item of a
   *        list, tree or table, or with \p leave out of its window.
   */
  QString Hover(int id, bool leave, const QString& item = QString());

  /**
   * \brief The tool tip that shows where the mouse rests: on the widget, with
   *        \p item on an item of a list, tree or table, or with \p point at
   *        that point of the widget's screenshot.
   *
   * The mouse is moved there and the widget under it is asked for its tool
   * tip as Qt asks it when the mouse rests, also if it is disabled. What the
   * tool tip then shows is read and the tool tip hidden again. Views that
   * compute their tool tips while the mouse moves are covered that way.
   */
  QString ShowToolTip(int id, const QString& item, std::optional<QPointF> point);

  /** \brief Turn the mouse wheel over the widget; positive steps turn it away from the user. */
  QString Scroll(int id, int steps, Qt::KeyboardModifiers modifiers);

  /**
   * \brief What the clipboard holds, which belongs to the whole computer, not
   *        only to the application.
   */
  ClipboardContent ReadClipboard() const;

  /**
   * \brief Put the formats and the image on the clipboard instead of what it
   *        holds; with neither, empty it. Meant to give back what
   *        ReadClipboard() found before a test copied something.
   */
  QString WriteClipboard(const ClipboardContent& content);

  /**
   * \brief A picture of the widget as it looks on screen, at most 1280 pixels
   *        wide and high.
   *
   * \param grid Draw faint lines every 50 pixels, labeled every 100, to read
   *        off the coordinates that a Gesture expects.
   */
  QImage TakeScreenshot(int id, bool grid);

private:
  QWidget* GetWidget(int id) const;
  QWidget* GetWidgetForInput(int id) const;
  QStringList GetRunningTasks() const;

  /**
   * Where a click reaches the widget: the preferred position if it shows,
   * or else any that does. Scrolls the widget into sight like a user would.
   *
   * \throw mitk::GuiActionRefusedException if no position shows or something lies on top.
   */
  QPoint GetClickPosition(QWidget* widget, int id, std::optional<QPoint> preferred = std::nullopt);

  /**
   * Click into a field of the widget with the given id and replace what it
   * holds; then run \p check, which says in a remark what went wrong.
   */
  QString TypeInto(QWidget* field, int id, const QString& text, bool pressReturn, std::function<void()> check = {});

  /** The number of the node for State::Data, which it keeps until it is removed from the data storage. */
  unsigned long GetNodeNumber(const mitk::DataStorage* dataStorage, const mitk::DataNode* node);

  void ForgetNode(const mitk::DataNode* node);
  void StopObservingDataStorage();

  QmitkWidgetInspector m_Inspector;
  mitk::WeakPointer<const mitk::DataStorage> m_ObservedDataStorage;
  std::map<const mitk::DataNode*, unsigned long> m_NodeNumbers;
  unsigned long m_NextNodeNumber = 0;
  bool m_UsedNativeDialogs;
  bool m_AnimatedDropdowns;
  bool m_FadingToolTips;
  bool m_AnimatedToolTips;
};

#endif
