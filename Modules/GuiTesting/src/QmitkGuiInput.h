/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkGuiInput_h
#define QmitkGuiInput_h

#include <QKeySequence>
#include <QPoint>
#include <QString>

#include <optional>
#include <vector>

class QMimeData;
class QWidget;

/**
 * \brief Mouse and keyboard input for the application, handed to Qt where
 *        the window system hands it over.
 *
 * The input therefore takes the way of a user's input: the window finds the
 * widget under the mouse, an open popup gets the input first, a disabled
 * widget gets none, a click moves the keyboard focus, and shortcuts apply.
 * The mouse pointer and the keyboard of the user are not touched.
 *
 * Positions are in the coordinates of the given widget. Use only in the GUI
 * thread. The functions return after the application has handled the input,
 * so a click that opens a modal dialog returns when the dialog is closed.
 */
class QmitkGuiInput
{
public:
  /**
   * \brief Make Qt treat the window of the widget as the active one.
   *
   * Qt delivers no focus changes and no shortcuts in a window that is not
   * active. The window system is not asked, so the window of the application
   * the user works in keeps the user's keyboard. For a popup or without a
   * widget, a window is only made active if none is: the modal dialog, or
   * else the main window.
   */
  static void Activate(QWidget* widget);

  /**
   * \brief Ask the window system to show the window of the widget in front
   *        of the windows of all applications and to give it the keyboard.
   *
   * Unlike Activate(), this takes the keyboard from whatever the user works
   * in. Input does not need it, but what the window system itself does for
   * the window in front does: it shows tool tips there, for example. On
   * Windows, the window that was in front may see the Alt key go down.
   *
   * \return IsInForeground() afterwards.
   */
  static std::optional<bool> BringToForeground(QWidget* widget);

  /**
   * \brief Whether a window of the application is the one in front for the
   *        window system, or no value where that cannot be told apart from
   *        what Activate() makes Qt believe: everywhere but on Windows, and
   *        there with the minimal or offscreen platform.
   */
  static std::optional<bool> IsInForeground();

  static void MoveMouse(QWidget* widget, const QPoint& position, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
  static void PressMouse(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
  static void ReleaseMouse(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers = Qt::NoModifier);

  /** \brief Press and release, twice for a double-click. The window of the widget becomes the active one. */
  static void Click(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers = Qt::NoModifier, bool doubleClick = false);

  /** \brief Tell the window of the widget that the mouse left it. */
  static void LeaveWindow(QWidget* widget);

  /**
   * \brief Drag the data over the window of the widget to the position and
   *        drop it there, the way the window system delivers a drag from
   *        another application: without a drag loop of its own, which would
   *        wait for the real mouse.
   *
   * \return The action the target performed, or Qt::IgnoreAction if it did
   *         not accept the data there, in which case nothing is dropped.
   */
  static Qt::DropAction Drop(QWidget* widget, const QPoint& position, const QMimeData* data, Qt::DropActions actions);

  /** \brief Turn the mouse wheel by notches; positive ones turn it away from the user. */
  static void TurnWheel(QWidget* widget, const QPoint& position, int steps, Qt::KeyboardModifiers modifiers = Qt::NoModifier);

  /** \brief Type text into whatever has the keyboard focus; a line break presses Return. */
  static void TypeText(const QString& text);

  /** \brief Press the keys one after the other, like Ctrl+Z, for whatever has the keyboard focus. */
  static void PressKeys(const QKeySequence& keys);

  /**
   * \brief Press a key and keep it down, for whatever has the keyboard focus.
   *
   * A modifier key that is down goes with all later input, like a held Ctrl
   * goes with the clicks of a user, until ReleaseKey().
   */
  static void HoldKey(Qt::Key key);

  static void ReleaseKey(Qt::Key key);

  /** \brief The keys that HoldKey() keeps down, in the order they went down. */
  static std::vector<Qt::Key> GetHeldKeys();

  /** \brief The mouse buttons that are down. */
  static Qt::MouseButtons GetHeldButtons();
};

#endif
