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

#include <QApplication>
#include <QPointer>
#include <QStyleHints>
#include <QWidget>
#include <QWindow>

#include <QtTest/qtestkeyboard.h>
#include <QtTest/qtestmouse.h>
#include <QtTest/qtestwheel.h>

#include <qpa/qwindowsysteminterface.h>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <cstdlib>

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

  /** The window that the mouse of this class is in. */
  QPointer<QWindow> g_MouseWindow;

  void SendMouseEvent(QTest::MouseAction action, QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
  {
    const auto [window, windowPosition] = MapToWindow(widget, position);

    // A window system tells a window that the mouse comes in before it sends
    // what the mouse does there. Qt derives the enter event of the widget
    // under the mouse from that, and views show controls on it.
    if (window != g_MouseWindow)
    {
      if (g_MouseWindow != nullptr)
        QWindowSystemInterface::handleLeaveEvent<QWindowSystemInterface::SynchronousDelivery>(g_MouseWindow);

      QWindowSystemInterface::handleEnterEvent<QWindowSystemInterface::SynchronousDelivery>(
        window, windowPosition, window->mapToGlobal(windowPosition));

      g_MouseWindow = window;
    }

    QTest::mouseEvent(action, window, button, modifiers, windowPosition);
  }

  /** The window that takes the keyboard input, or nullptr if the application has none. */
  QWindow* GetKeyboardWindow()
  {
    QmitkGuiInput::Activate(nullptr);
    return QGuiApplication::focusWindow();
  }

  /**
   * Press and release a key. Not QTest::keyClick(): it ends the process for
   * a key it has no character for.
   */
  void ClickKey(QWindow* window, Qt::Key key, Qt::KeyboardModifiers modifiers)
  {
    QString text;

    if (key == Qt::Key_Return || key == Qt::Key_Enter)
    {
      text = "\r";
    }
    else if (key == Qt::Key_Tab)
    {
      text = "\t";
    }
    else if (key >= Qt::Key_Space && key <= Qt::Key_AsciiTilde && !(modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
    {
      const QChar character(static_cast<char16_t>(key));
      text = modifiers.testFlag(Qt::ShiftModifier) ? character : character.toLower();
    }

    QTest::sendKeyEvent(QTest::Click, window, key, text, modifiers);
  }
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
  const auto window = reinterpret_cast<HWND>(topLevel->winId());

  // The first: share the input state of the window in front for a moment.
  if (const auto front = GetForegroundWindow(); front != nullptr && front != window)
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
  if (GetForegroundWindow() != window)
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
  SendMouseEvent(doubleClick ? QTest::MouseDClick : QTest::MouseClick, widget, position, button, modifiers);
  QTest::lastMouseTimestamp += QGuiApplication::styleHints()->mouseDoubleClickInterval();
}

void QmitkGuiInput::LeaveWindow(QWidget* widget)
{
  if (auto* window = MapToWindow(widget, QPoint()).Window; window != nullptr)
    QWindowSystemInterface::handleLeaveEvent<QWindowSystemInterface::SynchronousDelivery>(window);

  g_MouseWindow = nullptr;
}

void QmitkGuiInput::TurnWheel(QWidget* widget, const QPoint& position, int steps, Qt::KeyboardModifiers modifiers)
{
  const QPointer<QWidget> guard(widget);
  const QPoint notch(0, steps > 0 ? QWheelEvent::DefaultDeltasPerStep : -QWheelEvent::DefaultDeltasPerStep);

  for (int i = 0; i < std::abs(steps) && guard != nullptr; ++i)
  {
    const auto [window, windowPosition] = MapToWindow(widget, position);
    QTest::wheelEvent(window, QPointF(windowPosition), notch, QPoint(), modifiers);

    // Unlike the mouse and the keyboard, QTest queues the wheel, and not
    // every platform delivers what is queued by itself.
    QWindowSystemInterface::flushWindowSystemEvents();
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
      QTest::keyClick(window, character.toLatin1());
    }
    else if (character.isHighSurrogate() && i + 1 < text.size())
    {
      QTest::sendKeyEvent(QTest::Click, window, Qt::Key_unknown, text.mid(i, 2), Qt::NoModifier);
      ++i;
    }
    else if (character.isPrint())
    {
      QTest::sendKeyEvent(QTest::Click, window, Qt::Key_unknown, QString(character), Qt::NoModifier);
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
