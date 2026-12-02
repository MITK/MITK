/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkGuiInput.h"

#include <QmitkWidgetInspector.h>

#include <mitkExceptionMacro.h>

#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QPointer>
#include <QStyleHints>
#include <QWidget>
#include <QWindow>

#include <QtTest/qtestkeyboard.h>
#include <QtTest/qtestmouse.h>

#include <private/qhighdpiscaling_p.h>
#include <qpa/qplatformdrag.h>
#include <qpa/qwindowsysteminterface.h>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <utility>

namespace
{
  struct WindowPosition
  {
    QWindow* Window;
    QPoint Position;
  };

  /** The window that gets the input of the window system for the widget. */
  WindowPosition MapToWindow(QWidget* widget, QPoint position)
  {
    auto* native = widget;

    while (native->windowHandle() == nullptr && !native->isWindow() && native->parentWidget() != nullptr)
      native = native->parentWidget();

    auto* window = native->windowHandle();

    if (window == nullptr)
      mitkThrow() << "The widget is in no window that the window system knows.";

    position = widget->mapTo(native, position);

    // QTest reads this position as "none" and uses the center of the window.
    if (position.isNull())
      position = QPoint(1, 1);

    return { window, position };
  }

  bool IsBlockedByDialog(const QWidget* window)
  {
    const auto* modal = QApplication::activeModalWidget();

    // Windows that the dialog owns take input along with it.
    for (const auto* owner = window; owner != nullptr; owner = owner->parentWidget())
    {
      if (owner == modal)
        return false;
    }

    return modal != nullptr;
  }

  /** The window that the mouse of this class is in. */
  QPointer<QWindow> g_MouseWindow;

  /** The keys that QmitkGuiInput::HoldKey() keeps down. */
  std::vector<Qt::Key> g_HeldKeys;

  constexpr std::pair<Qt::KeyboardModifier, Qt::Key> ModifierKeys[] = {
    { Qt::ShiftModifier, Qt::Key_Shift },
    { Qt::ControlModifier, Qt::Key_Control },
    { Qt::AltModifier, Qt::Key_Alt },
    { Qt::MetaModifier, Qt::Key_Meta }
  };

  Qt::KeyboardModifiers GetHeldModifiers()
  {
    Qt::KeyboardModifiers modifiers = Qt::NoModifier;

    for (const auto& [modifier, key] : ModifierKeys)
    {
      if (std::find(g_HeldKeys.begin(), g_HeldKeys.end(), key) != g_HeldKeys.end())
        modifiers |= modifier;
    }

    return modifiers;
  }

  /** What a keyboard types with the key. */
  QString GetKeyText(Qt::Key key, Qt::KeyboardModifiers modifiers)
  {
    if (key == Qt::Key_Return || key == Qt::Key_Enter)
      return "\r";

    if (key == Qt::Key_Tab)
      return "\t";

    if (key >= Qt::Key_Space && key <= Qt::Key_AsciiTilde && !(modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
    {
      const QChar character(static_cast<char16_t>(key));
      return modifiers.testFlag(Qt::ShiftModifier) ? character : character.toLower();
    }

    return QString();
  }

  /**
   * A window system tells a window that the mouse comes in before it sends
   * what the mouse does there. Qt derives the enter event of the widget
   * under the mouse from that, and views show controls on it.
   */
  void EnterWindow(QWindow* window, const QPoint& windowPosition)
  {
    if (window == g_MouseWindow)
      return;

    if (g_MouseWindow != nullptr)
      QWindowSystemInterface::handleLeaveEvent<QWindowSystemInterface::SynchronousDelivery>(g_MouseWindow);

    QWindowSystemInterface::handleEnterEvent<QWindowSystemInterface::SynchronousDelivery>(window,
      QHighDpi::toNativeLocalPosition(windowPosition, window),
      QHighDpi::toNativeGlobalPosition(window->mapToGlobal(windowPosition), window));

    g_MouseWindow = window;
  }

  void SendMouseEvent(QTest::MouseAction action, QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
  {
    const auto [window, windowPosition] = MapToWindow(widget, position);
    EnterWindow(window, windowPosition);
    QTest::mouseEvent(action, window, button, modifiers | GetHeldModifiers(), windowPosition);
  }

  /**
   * Press or release a mouse button as QTest does, but without processing
   * the pending events afterwards, which can hold input of their own.
   */
  void SendButtonEvent(QWindow* window, const QPoint& windowPosition, Qt::MouseButton button, Qt::KeyboardModifiers modifiers, bool press)
  {
    QTestPrivate::qtestMouseButtons.setFlag(button, press);

    // The button comes up also if the window is gone, as far as this class is concerned.
    if (window == nullptr)
      return;

    qt_handleMouseEvent(window, windowPosition, window->mapToGlobal(QPointF(windowPosition)), QTestPrivate::qtestMouseButtons, button,
      press ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease, modifiers | GetHeldModifiers(), ++QTest::lastMouseTimestamp);
  }

  /**
   * Press and release a mouse button. The press can start an event loop
   * that waits for the user, such as that of a context menu that opens on
   * the press, as on Linux and macOS, or of a dialog that a double-click
   * opens. A user lets go of the button meanwhile, so then the release is
   * sent in that loop.
   */
  void ClickButton(QWindow* window, const QPoint& windowPosition, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
  {
    if (window == nullptr)
      return;

    const QPointer<QWindow> guard(window);
    const auto isReleased = std::make_shared<bool>(false);

    const auto release = [guard, windowPosition, button, modifiers, isReleased]() {
      if (!std::exchange(*isReleased, true))
        SendButtonEvent(guard, windowPosition, button, modifiers, false);
    };

    const auto waiting = QObject::connect(QAbstractEventDispatcher::instance(), &QAbstractEventDispatcher::aboutToBlock, qApp, [release]() {
      QMetaObject::invokeMethod(qApp, release, Qt::QueuedConnection);
    }, Qt::SingleShotConnection);

    EnterWindow(window, windowPosition);
    SendButtonEvent(window, windowPosition, button, modifiers, true);
    QObject::disconnect(waiting);
    release();
  }

  /** The window that takes the keyboard input, or nullptr if the application has none. */
  QWindow* GetKeyboardWindow()
  {
    QmitkGuiInput::Activate(nullptr);
    return QGuiApplication::focusWindow();
  }

  /**
   * Press and release a key, with the modifier keys that are not held down
   * already pressed around it. Not QTest::keyClick(): it ends the process
   * for a key it has no character for, and it would press and release the
   * modifier keys that are held down.
   *
   * \param text What the key types; without, what GetKeyText() says.
   */
  void ClickKey(QWindow* window, Qt::Key key, Qt::KeyboardModifiers modifiers, std::optional<QString> text = std::nullopt)
  {
    const QPointer<QWindow> guard(window);
    const auto held = GetHeldModifiers();
    auto current = held;

    for (const auto& [modifier, modifierKey] : ModifierKeys)
    {
      if (modifiers.testFlag(modifier) && !held.testFlag(modifier) && guard != nullptr)
      {
        current |= modifier;
        QTest::simulateEvent(window, true, modifierKey, current, QString(), false);
      }
    }

    const auto keyText = text.has_value() && !(current & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
      ? *text
      : GetKeyText(key, current);

    if (guard != nullptr)
      QTest::simulateEvent(window, true, key, current, keyText, false);

    if (guard != nullptr)
      QTest::simulateEvent(window, false, key, current, keyText, false);

    for (auto entry = std::rbegin(ModifierKeys); entry != std::rend(ModifierKeys); ++entry)
    {
      if (current.testFlag(entry->first) && !held.testFlag(entry->first) && guard != nullptr)
      {
        current &= ~Qt::KeyboardModifiers(entry->first);
        QTest::simulateEvent(window, false, entry->second, current, QString(), false);
      }
    }
  }

#ifdef Q_OS_WIN
  /** Whether the windows of Qt are those of Windows, which they are not on the minimal or offscreen platform. */
  bool HasWindowsOfTheSystem()
  {
    return QGuiApplication::platformName() == "windows";
  }
#endif
}

void QmitkGuiInput::Activate(QWidget* widget)
{
  auto* topLevel = widget != nullptr ? widget->window() : nullptr;

  if (topLevel == nullptr || topLevel->windowType() == Qt::Popup || topLevel->windowType() == Qt::ToolTip)
  {
    if (QGuiApplication::focusWindow() != nullptr)
      return;

    topLevel = QApplication::activeModalWidget();

    if (topLevel == nullptr)
      topLevel = QmitkWidgetInspector::GetMainWindow();
  }
  else if (IsBlockedByDialog(topLevel))
  {
    // Input that was posted before the dialog opened must not take the focus from it.
    topLevel = QApplication::activeModalWidget();
  }

  auto* window = topLevel != nullptr ? topLevel->windowHandle() : nullptr;

  if (window != nullptr && window != QGuiApplication::focusWindow())
    QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(window, Qt::ActiveWindowFocusReason);
}

std::optional<bool> QmitkGuiInput::BringToForeground(QWidget* widget)
{
  auto* topLevel = widget->window();

  if (topLevel->isMinimized())
    topLevel->showNormal();

  topLevel->raise();

#ifdef Q_OS_WIN
  // Windows lets an application take the foreground only if it has it or the
  // user just gave it input; for others it merely flashes the entry in the
  // task bar. Two ways around that are in common use.
  const auto window = HasWindowsOfTheSystem() ? reinterpret_cast<HWND>(topLevel->winId()) : nullptr;

  // The first: share the input state of the window in front for a moment.
  if (const auto front = GetForegroundWindow(); window != nullptr && front != nullptr && front != window)
  {
    const auto frontThread = GetWindowThreadProcessId(front, nullptr);
    const auto thisThread = GetCurrentThreadId();
    const bool isAttached = frontThread != thisThread && AttachThreadInput(frontThread, thisThread, TRUE) != FALSE;

    BringWindowToTop(window);
    SetForegroundWindow(window);

    if (isAttached)
      AttachThreadInput(frontThread, thisThread, FALSE);
  }

  // The second, if that was not enough: while the Alt key is down, the
  // system lets any application take the foreground. The window in front
  // sees the key go down, which by itself does nothing in an application.
  if (window != nullptr && GetForegroundWindow() != window)
  {
    INPUT key = {};
    key.type = INPUT_KEYBOARD;
    key.ki.wVk = VK_MENU;

    SendInput(1, &key, sizeof(INPUT));
    SetForegroundWindow(window);

    key.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &key, sizeof(INPUT));
  }
#endif

  topLevel->activateWindow();

  return IsInForeground();
}

std::optional<bool> QmitkGuiInput::IsInForeground()
{
#ifdef Q_OS_WIN
  if (!HasWindowsOfTheSystem())
    return std::nullopt;

  DWORD processId = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &processId);
  return processId == GetCurrentProcessId();
#else
  return std::nullopt;
#endif
}

void QmitkGuiInput::MoveMouse(QWidget* widget, const QPoint& position, Qt::KeyboardModifiers modifiers)
{
  SendMouseEvent(QTest::MouseMove, widget, position, Qt::NoButton, modifiers);
}

void QmitkGuiInput::PressMouse(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
{
  Activate(widget);
  SendMouseEvent(QTest::MousePress, widget, position, button, modifiers);
}

void QmitkGuiInput::ReleaseMouse(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
{
  SendMouseEvent(QTest::MouseRelease, widget, position, button, modifiers);

  // QTest keeps the next press apart from this one by the default
  // double-click interval, but the interval of the system can be longer.
  QTest::lastMouseTimestamp += QGuiApplication::styleHints()->mouseDoubleClickInterval();
}

void QmitkGuiInput::Click(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers, bool doubleClick)
{
  Activate(widget);

  const auto [window, windowPosition] = MapToWindow(widget, position);
  const QPointer<QWindow> guard(window);

  if (doubleClick)
    ClickButton(window, windowPosition, button, modifiers);

  ClickButton(guard, windowPosition, button, modifiers);

  // Keeps the next press apart from this click, also one from the pending events.
  QTest::lastMouseTimestamp += QGuiApplication::styleHints()->mouseDoubleClickInterval();

  // As QTest does after its input.
  QApplication::processEvents();
}

void QmitkGuiInput::LeaveWindow(QWidget* widget)
{
  if (auto* window = MapToWindow(widget, QPoint()).Window; window != nullptr)
    QWindowSystemInterface::handleLeaveEvent<QWindowSystemInterface::SynchronousDelivery>(window);

  g_MouseWindow = nullptr;
}

Qt::DropAction QmitkGuiInput::Drop(QWidget* widget, const QPoint& position, const QMimeData* data, Qt::DropActions actions)
{
  Activate(widget);

  const auto [window, logicalPosition] = MapToWindow(widget, position);
  const QPointer<QWindow> guard(window);
  const auto modifiers = GetHeldModifiers();

  // Unlike QTest, QWindowSystemInterface takes the pixels of the window
  // system, which differ from those of the widgets on scaled screens.
  const auto windowPosition = QHighDpi::toNativeLocalPosition(logicalPosition, window);

  // Entering the window and moving to the position, in one.
  const auto dragResponse = QWindowSystemInterface::handleDrag(window, data, windowPosition, actions, Qt::LeftButton, modifiers);

  if (guard == nullptr)
    return Qt::IgnoreAction;

  if (!dragResponse.isAccepted())
  {
    // Without data, the drag leaves the window.
    QWindowSystemInterface::handleDrag(window, nullptr, windowPosition, actions, Qt::LeftButton, modifiers);
    return Qt::IgnoreAction;
  }

  const auto dropResponse = QWindowSystemInterface::handleDrop(window, data, windowPosition, actions, Qt::LeftButton, modifiers);

  return dropResponse.isAccepted()
    ? dropResponse.acceptedAction()
    : Qt::IgnoreAction;
}

void QmitkGuiInput::TurnWheel(QWidget* widget, const QPoint& position, int steps, Qt::KeyboardModifiers modifiers)
{
  const QPointer<QWidget> guard(widget);
  const QPoint notch(0, steps > 0 ? QWheelEvent::DefaultDeltasPerStep : -QWheelEvent::DefaultDeltasPerStep);

  for (int i = 0; i < std::abs(steps) && guard != nullptr; ++i)
  {
    const auto [window, windowPosition] = MapToWindow(widget, position);
    const QPointF logicalPosition(windowPosition);

    // Not QTest: unlike the mouse, it hands the wheel position to the
    // window system unscaled, which misses on scaled screens.
    QWindowSystemInterface::handleWheelEvent(window, QHighDpi::toNativeLocalPosition(logicalPosition, window),
      QHighDpi::toNativeGlobalPosition(window->mapToGlobal(logicalPosition), window), QPoint(), notch, modifiers | GetHeldModifiers());

    // The wheel is queued, and not every platform delivers what is queued by itself.
    QWindowSystemInterface::flushWindowSystemEvents();

    // As QTest does after its input.
    QApplication::processEvents();
  }
}

void QmitkGuiInput::TypeText(const QString& text)
{
  for (qsizetype i = 0; i < text.size(); ++i)
  {
    // Typing can close the window that had the focus.
    auto* window = GetKeyboardWindow();

    if (window == nullptr)
      return;

    const auto character = text[i];

    if (character == '\n')
    {
      ClickKey(window, Qt::Key_Return, Qt::NoModifier);
    }
    else if (character == '\t')
    {
      ClickKey(window, Qt::Key_Tab, Qt::NoModifier);
    }
    else if (character.unicode() >= 32 && character.unicode() < 127)
    {
      ClickKey(window, QTest::asciiToKey(character.toLatin1()), Qt::NoModifier, QString(character));
    }
    else if (character.isHighSurrogate() && i + 1 < text.size())
    {
      ClickKey(window, Qt::Key_unknown, Qt::NoModifier, text.mid(i, 2));
      ++i;
    }
    else if (character.isPrint())
    {
      ClickKey(window, Qt::Key_unknown, Qt::NoModifier, QString(character));
    }
  }
}

void QmitkGuiInput::PressKeys(const QKeySequence& keys)
{
  for (int i = 0; i < keys.count(); ++i)
  {
    auto* window = GetKeyboardWindow();

    if (window == nullptr)
      return;

    ClickKey(window, keys[i].key(), keys[i].keyboardModifiers());
  }
}

void QmitkGuiInput::HoldKey(Qt::Key key)
{
  if (std::find(g_HeldKeys.begin(), g_HeldKeys.end(), key) != g_HeldKeys.end())
    return;

  auto* window = GetKeyboardWindow();

  if (window == nullptr)
    mitkThrow() << "The application has no window that takes the keyboard.";

  g_HeldKeys.push_back(key);

  // As on Windows, a modifier key goes down with its own modifier set.
  const auto modifiers = GetHeldModifiers();
  QTest::simulateEvent(window, true, key, modifiers, GetKeyText(key, modifiers), false);
}

void QmitkGuiInput::ReleaseKey(Qt::Key key)
{
  const auto held = std::find(g_HeldKeys.begin(), g_HeldKeys.end(), key);

  if (held == g_HeldKeys.end())
    return;

  g_HeldKeys.erase(held);

  // The key comes up also if the window is gone, as far as this class is concerned.
  if (auto* window = GetKeyboardWindow(); window != nullptr)
  {
    const auto modifiers = GetHeldModifiers();
    QTest::simulateEvent(window, false, key, modifiers, GetKeyText(key, modifiers), false);
  }
}

std::vector<Qt::Key> QmitkGuiInput::GetHeldKeys()
{
  return g_HeldKeys;
}

Qt::MouseButtons QmitkGuiInput::GetHeldButtons()
{
  return QTestPrivate::qtestMouseButtons;
}
