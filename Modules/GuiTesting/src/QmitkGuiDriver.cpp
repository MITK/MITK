/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkGuiDriver.h>

#include "QmitkGuiInput.h"

#include <mitkGuiTestingExceptions.h>

#include <QmitkRenderWindow.h>

#include <mitkCoreServices.h>
#include <mitkIProgressService.h>
#include <mitkLog.h>
#include <mitkNodePredicateNot.h>
#include <mitkNodePredicateProperty.h>
#include <mitkRenderingManager.h>

#include <QAbstractButton>
#include <QAbstractEventDispatcher>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QHelpEvent>
#include <QLineEdit>
#include <QLineF>
#include <QListView>
#include <QMenu>
#include <QMenuBar>
#include <QMetaEnum>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QStyleHints>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionGroupBox>
#include <QStyleOptionSlider>
#include <QStyleOptionViewItem>
#include <QTabBar>
#include <QTableView>
#include <QTextEdit>
#include <QTimer>
#include <QToolTip>
#include <QTreeView>

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <memory>
#include <utility>

namespace
{
  constexpr int MaxReportedChanges = 40;
  constexpr int MaxScreenshotSize = 1280;

  /** How long the mouse of a gesture rests on its first point before it presses. */
  constexpr int HoverMilliseconds = 50;

  [[noreturn]] void Refuse(const QString& reason)
  {
    mitkThrowException(mitk::GuiActionRefusedException) << reason.toStdString();
  }

  [[noreturn]] void RejectInput(const QString& reason)
  {
    mitkThrowException(mitk::GuiInvalidInputException) << reason.toStdString();
  }

  void RefuseIfBlockedByDialog(const QWidget* widget)
  {
    auto* modal = QApplication::activeModalWidget();

    if (modal == nullptr)
      return;

    // Popups and tool tip windows are not modal, but they belong to whatever opened them.
    const auto type = widget->window()->windowType();
    const bool isPopup = type == Qt::Popup || type == Qt::ToolTip;

    if (modal != widget->window() && !isPopup && !modal->isAncestorOf(widget))
      Refuse(QString("The dialog \"%1\" blocks the rest of the application. Answer it first.").arg(modal->windowTitle()));
  }

  // Both belong to the one event queue of the application, like the input
  // they describe, and are used in the GUI thread only.

  /** Inputs that are posted and have not started yet. */
  int NumberOfPendingInputs = 0;

  /** What went differently than an action announced. The next report hands it on. */
  QStringList Remarks;

  /** The widget of the running action, outside of which popups close before its first input. */
  std::optional<QPointer<const QWidget>> PopupsToCloseOutside;

  /**
   * Close the open popups that the target is not part of, or all without a
   * target. A click outside a popup would close it as well, but whether the
   * click then still reaches what is under it differs between platforms.
   */
  void ClosePopupsOutside(const QWidget* target)
  {
    // Bounded, in case a popup refuses to close.
    for (int i = 0; i < 10; ++i)
    {
      auto* popup = QApplication::activePopupWidget();

      if (popup == nullptr || (target != nullptr && popup == target->window()))
        return;

      popup->close();
    }
  }

  /**
   * Has the popups outside a widget close when the action posts its first
   * input, which comes after all of its checks: an action that is refused
   * leaves open popups open.
   */
  class PopupsClosingOnInput
  {
  public:
    explicit PopupsClosingOnInput(const QWidget* widget)
    {
      PopupsToCloseOutside = widget;
    }

    ~PopupsClosingOnInput()
    {
      PopupsToCloseOutside.reset();
    }

    PopupsClosingOnInput(const PopupsClosingOnInput&) = delete;
    PopupsClosingOnInput& operator=(const PopupsClosingOnInput&) = delete;
  };

  /**
   * Run later in the GUI thread, like an event from the user would. Nothing
   * may leave the function: it runs below the event loop.
   */
  void Post(QObject* context, std::function<void()> function, int delayInMilliseconds = 0)
  {
    if (PopupsToCloseOutside.has_value())
      ClosePopupsOutside(std::exchange(PopupsToCloseOutside, std::nullopt)->data());

    ++NumberOfPendingInputs;

    // Released when the input starts, or with the timer if the context is gone by then.
    // Not const: the copy in the lambda would be const as well.
    std::shared_ptr<void> pending(nullptr, [](void*) { --NumberOfPendingInputs; });

    QTimer::singleShot(delayInMilliseconds, context, [function = std::move(function), pending]() mutable {
      pending.reset();

      try
      {
        function();
      }
      catch (const std::exception& e)
      {
        MITK_ERROR << "Input for the application failed: " << e.what();
        Remarks << QString("The input failed: %1").arg(e.what());
      }

      // Input that ends an event loop, as of a dialog, and then processes
      // events itself, as QTest does, can take the wake-up from that loop on
      // some platforms (macOS). It would then wait for the next event, which
      // may never come.
      QAbstractEventDispatcher::instance()->interrupt();
    });
  }

  QSize GetDeviceSize(const QWidget* widget)
  {
    const auto ratio = widget->devicePixelRatioF();
    return QSize(qRound(widget->width() * ratio), qRound(widget->height() * ratio));
  }

  /** How much a screenshot of a widget of the given size in device pixels is scaled down. */
  double GetScreenshotScale(const QSize& size)
  {
    const auto longest = std::max(size.width(), size.height());

    return longest > MaxScreenshotSize
      ? static_cast<double>(MaxScreenshotSize) / longest
      : 1.0;
  }

  /** A point of the screenshot of a widget in the coordinates of the widget. */
  QPointF FromScreenshot(const QWidget* widget, int id, const QPointF& point)
  {
    const auto deviceSize = GetDeviceSize(widget);
    const auto scale = GetScreenshotScale(deviceSize);
    const auto x = point.x() / scale;
    const auto y = point.y() / scale;

    if (x < 0 || y < 0 || x >= deviceSize.width() || y >= deviceSize.height())
    {
      RejectInput(QString("The point (%1, %2) is outside of [%3], whose screenshot is %4 x %5 pixels.")
        .arg(point.x()).arg(point.y()).arg(id)
        .arg(qRound(deviceSize.width() * scale)).arg(qRound(deviceSize.height() * scale)));
    }

    const auto ratio = widget->devicePixelRatioF();
    return QPointF(x / ratio, y / ratio);
  }

  void DrawGrid(QImage& image)
  {
    QPainter painter(&image);
    auto font = painter.font();
    font.setPixelSize(11);
    painter.setFont(font);

    const QColor faint(255, 255, 0, 40);
    const QColor label(255, 255, 0, 220);

    for (int x = 50; x < image.width(); x += 50)
    {
      painter.setPen(faint);
      painter.drawLine(x, 0, x, image.height());

      if (x % 100 == 0)
      {
        painter.setPen(label);
        painter.drawText(x + 2, 12, QString::number(x));
      }
    }

    for (int y = 50; y < image.height(); y += 50)
    {
      painter.setPen(faint);
      painter.drawLine(0, y, image.width(), y);

      if (y % 100 == 0)
      {
        painter.setPen(label);
        painter.drawText(2, y - 2, QString::number(y));
      }
    }
  }

  /**
   * The number of rows the view shows below an item. Only trees show rows
   * below an item. Many table and list models answer that question with
   * the number of all their rows, as no view asks them, so going down there
   * never ends.
   */
  int GetShownRowCount(const QAbstractItemView* itemView, const QModelIndex& parent)
  {
    const auto* model = itemView->model();

    if (parent.isValid() && (qobject_cast<const QTreeView*>(itemView) == nullptr || !model->hasChildren(parent)))
      return 0;

    return model->rowCount(parent);
  }

  QModelIndex FindItem(const QAbstractItemView* itemView, const QModelIndex& parent, const QString& text, bool exact)
  {
    for (int row = 0; row < GetShownRowCount(itemView, parent); ++row)
    {
      const auto index = itemView->model()->index(row, 0, parent);
      const auto itemText = index.data(Qt::DisplayRole).toString();

      if (exact ? itemText == text : itemText.contains(text, Qt::CaseInsensitive))
        return index;

      if (const auto child = FindItem(itemView, index, text, exact); child.isValid())
        return child;
    }

    return QModelIndex();
  }

  /**
   * The item at a path like "Parent/Child" below the given item. The names in
   * a path are not split at slashes up front, as a name can hold one itself.
   */
  QModelIndex FindItemAtPath(const QAbstractItemView* itemView, const QModelIndex& parent, const QString& path)
  {
    for (int row = 0; row < GetShownRowCount(itemView, parent); ++row)
    {
      const auto index = itemView->model()->index(row, 0, parent);
      const auto name = index.data(Qt::DisplayRole).toString();

      if (name == path)
        return index;

      if (name.isEmpty() || !path.startsWith(name + '/'))
        continue;

      if (const auto found = FindItemAtPath(itemView, index, path.mid(name.size() + 1)); found.isValid())
        return found;
    }

    return QModelIndex();
  }

  /** The item at a path that starts at the given item or anywhere below it. */
  QModelIndex FindItemAtPathBelow(const QAbstractItemView* itemView, const QModelIndex& parent, const QString& path)
  {
    if (const auto found = FindItemAtPath(itemView, parent, path); found.isValid())
      return found;

    for (int row = 0; row < GetShownRowCount(itemView, parent); ++row)
    {
      if (const auto found = FindItemAtPathBelow(itemView, itemView->model()->index(row, 0, parent), path); found.isValid())
        return found;
    }

    return QModelIndex();
  }

  /**
   * The item with exactly this text, the item at a path like "Parent/Child",
   * or else the first item that contains the text.
   */
  QModelIndex FindItem(const QAbstractItemView* itemView, const QString& text)
  {
    if (itemView->model() == nullptr)
      return QModelIndex();

    const auto root = itemView->rootIndex();

    if (const auto index = FindItem(itemView, root, text, true); index.isValid())
      return index;

    // A path tells apart items of the same name, like a category and a view.
    if (text.contains('/'))
    {
      if (const auto index = FindItemAtPathBelow(itemView, root, text); index.isValid())
        return index;
    }

    return FindItem(itemView, root, text, false);
  }

  QString GetItemPath(const QModelIndex& index)
  {
    QStringList path;

    for (auto current = index; current.isValid(); current = current.parent())
      path.prepend(current.data(Qt::DisplayRole).toString());

    return path.join('/');
  }

  /** Make an item visible, like the user would by scrolling, and get where to click it. */
  std::optional<QPoint> RevealItem(QAbstractItemView* itemView, const QModelIndex& index)
  {
    if (auto* treeView = qobject_cast<QTreeView*>(itemView); treeView != nullptr)
    {
      for (auto parent = index.parent(); parent.isValid(); parent = parent.parent())
        treeView->expand(parent);
    }

    itemView->scrollTo(index);
    const auto rect = itemView->visualRect(index);

    if (!rect.isValid() || !itemView->viewport()->rect().contains(rect.center()))
      return std::nullopt;

    return rect.center();
  }

  /** Scroll the areas the widget is in so that it shows, like the user would. */
  void RevealWidget(QWidget* widget)
  {
    for (auto* ancestor = widget->parentWidget(); ancestor != nullptr && !ancestor->isWindow(); ancestor = ancestor->parentWidget())
    {
      if (auto* scrollArea = qobject_cast<QScrollArea*>(ancestor); scrollArea != nullptr)
        scrollArea->ensureWidgetVisible(widget);
    }
  }

  /** Where a click operates the widget: for check boxes and radio buttons only their mark and text do. */
  QPoint GetPreferredPoint(const QWidget* widget)
  {
    const bool isRadioButton = qobject_cast<const QRadioButton*>(widget) != nullptr;

    if (isRadioButton || qobject_cast<const QCheckBox*>(widget) != nullptr)
    {
      QStyleOptionButton option;
      option.initFrom(widget);

      return widget->style()->subElementRect(isRadioButton ? QStyle::SE_RadioButtonIndicator : QStyle::SE_CheckBoxIndicator, &option, widget).center();
    }

    return widget->rect().center();
  }

  /** A point of the widget that shows, or no value if it is scrolled out of sight or clipped away. */
  std::optional<QPoint> FindVisiblePoint(const QWidget* widget)
  {
    const auto region = widget->visibleRegion();
    const auto preferred = GetPreferredPoint(widget);

    if (region.contains(preferred))
      return preferred;

    if (region.isEmpty())
      return std::nullopt;

    return region.begin()->center();
  }

  QAction* FindAction(const QList<QAction*>& actions, const QString& item)
  {
    QAction* found = nullptr;

    for (auto* candidate : actions)
    {
      if (candidate->isSeparator() || !candidate->isVisible())
        continue;

      const auto text = QmitkWidgetInspector::StripMnemonic(candidate->text());

      if (text.compare(item, Qt::CaseInsensitive) == 0)
        return candidate;

      if (found == nullptr && text.contains(item, Qt::CaseInsensitive))
        found = candidate;
    }

    return found;
  }

  /**
   * Context menus are often placed at QCursor::pos(), where the mouse of the
   * user is, not where the click went. Move a menu that the click opens to
   * the click. The timer also fires while a menu runs its own event loop.
   */
  void MoveNextMenuTo(const QPoint& globalPosition)
  {
    const QPointer<QWidget> previousPopup(QApplication::activePopupWidget());

    QTimer::singleShot(0, qApp, [previousPopup, globalPosition]() {
      auto* popup = QApplication::activePopupWidget();

      if (popup == nullptr || popup == previousPopup || qobject_cast<QMenu*>(popup) == nullptr)
        return;

      auto position = globalPosition;

      if (const auto* screen = QGuiApplication::screenAt(globalPosition); screen != nullptr)
      {
        const auto available = screen->availableGeometry();
        position.setX(std::min(position.x(), available.right() - popup->width()));

        if (position.y() + popup->height() > available.bottom())
          position.setY(position.y() - popup->height());
      }

      popup->move(position);
    });
  }

  void PostClick(QWidget* widget, const QPoint& position, Qt::MouseButton button, Qt::KeyboardModifiers modifiers, bool doubleClick)
  {
    const QPointer<QWidget> target(widget);

    Post(widget, [target, position, button, modifiers, doubleClick]() {
      if (target == nullptr)
        return;

      if (button == Qt::RightButton)
        MoveNextMenuTo(target->mapToGlobal(position));

      QmitkGuiInput::Click(target, position, button, modifiers, doubleClick);
    });
  }

  /**
   * Click a check box, and once more if the first click did not give it the
   * wanted state: a box with three states can take two clicks, as from a user.
   */
  void PostCheckBoxClicks(QWidget* widget, const QPoint& position, std::function<bool()> hasWantedState, const QString& name)
  {
    PostClick(widget, position, Qt::LeftButton, Qt::NoModifier, false);

    const QPointer<QWidget> target(widget);
    const QPointer<QWidget> modalBefore(QApplication::activeModalWidget());

    Post(widget, [target, modalBefore, position, hasWantedState, name]() {
      if (target == nullptr || hasWantedState())
        return;

      // The dialog waits for its answer, as it would for a user.
      if (auto* modal = QApplication::activeModalWidget(); modal != nullptr && modal != modalBefore)
      {
        Remarks << QString("%1 opened the dialog \"%2\" with the first click and takes no second click while it is open.")
          .arg(name).arg(modal->windowTitle());
        return;
      }

      QmitkGuiInput::Click(target, position, Qt::LeftButton);
      Remarks << QString("%1 took a second click to get there.").arg(name);
    });
  }

  /**
   * Click into a field, replace what it holds by the text, and press Return
   * if asked to; then run what checks the outcome.
   */
  void PostTyping(QWidget* field, const QPoint& position, const QString& text, bool pressReturn, std::function<void()> check = {})
  {
    const QPointer<QWidget> target(field);

    Post(field, [target, position, text, pressReturn, check]() {
      if (target == nullptr)
        return;

      QmitkGuiInput::Click(target, position, Qt::LeftButton);

      if (target == nullptr)
        return;

      // Fields that take the focus late or not by a click would leave the typing to the field that has it.
      // hasFocus() follows the focus proxy, like the one of the line edit of a dropdown.
      if (!target->hasFocus() && !target->isAncestorOf(QApplication::focusWidget()))
      {
        target->setFocus(Qt::MouseFocusReason);
        Remarks << "The click did not give the field the keyboard focus, so the focus was moved there directly.";
      }

      QmitkGuiInput::PressKeys(QKeySequence(QKeySequence::SelectAll));

      if (text.isEmpty())
      {
        QmitkGuiInput::PressKeys(QKeySequence(Qt::Key_Delete));
      }
      else
      {
        QmitkGuiInput::TypeText(text);
      }

      if (pressReturn && target != nullptr)
        QmitkGuiInput::PressKeys(QKeySequence(Qt::Key_Return));

      if (check)
        check();
    });
  }

  /**
   * What checks that a number field took the typed number, to the precision
   * it shows. Return is what makes many of them take it.
   */
  std::function<void()> CheckNumberField(QAbstractSpinBox* spinBox, int id, double number, bool pressReturn)
  {
    const QPointer<QAbstractSpinBox> field(spinBox);

    return [field, id, number, pressReturn]() {
      double value = 0.0;
      double tolerance = 0.0;

      if (const auto* doubleSpinBox = qobject_cast<const QDoubleSpinBox*>(field); doubleSpinBox != nullptr)
      {
        value = doubleSpinBox->value();
        tolerance = 0.5 * std::pow(10.0, -doubleSpinBox->decimals());
      }
      else if (const auto* spinBox = qobject_cast<const QSpinBox*>(field); spinBox != nullptr)
      {
        value = spinBox->value();
      }
      else
      {
        // Gone, like a dialog that Return closed, or no field of numbers.
        return;
      }

      if (std::abs(value - number) > tolerance)
      {
        Remarks << QString("The number field [%1] holds %2 instead of %3: it did not take the typed number%4.")
          .arg(id).arg(value).arg(number).arg(pressReturn ? "" : " (some fields take it only with Return)");
      }
    };
  }

  /** Where a click opens the list of a dropdown: an editable one takes clicks elsewhere as clicks into its text. */
  QPoint GetDropdownButtonPoint(const QComboBox* comboBox)
  {
    QStyleOptionComboBox option;
    option.initFrom(comboBox);
    option.editable = comboBox->isEditable();
    option.subControls = QStyle::SC_All;

    const auto arrow = comboBox->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, comboBox);

    return arrow.isValid() && comboBox->rect().contains(arrow.center())
      ? arrow.center()
      : comboBox->rect().center();
  }

  void ChooseOptionDirectly(QComboBox* comboBox, int option)
  {
    comboBox->setCurrentIndex(option);

    // Code often reacts only to the signals that a choice of the user emits.
    emit comboBox->activated(option);
    emit comboBox->textActivated(comboBox->itemText(option));
  }

  /** Open the list of a dropdown with a click, and click an option in it. */
  void PostOptionChoice(QComboBox* comboBox, const QPoint& position, int option)
  {
    const QPointer<QComboBox> target(comboBox);

    Post(comboBox, [target, position, option]() {
      if (target == nullptr)
        return;

      QmitkGuiInput::Click(target, position, Qt::LeftButton);

      if (target == nullptr)
        return;

      auto chooseOption = [target, option]() {
        if (target == nullptr)
          return;

        auto* view = target->view();
        const auto index = target->model()->index(option, target->modelColumn(), target->rootModelIndex());

        if (view != nullptr && view->isVisible() && index.isValid())
        {
          view->scrollTo(index);

          if (const auto point = view->visualRect(index).center(); view->viewport()->rect().contains(point))
          {
            // The list follows the mouse, and a click chooses the option the mouse was moved onto.
            QmitkGuiInput::MoveMouse(view->viewport(), point);
            QmitkGuiInput::Click(view->viewport(), point, Qt::LeftButton);
            return;
          }
        }

        ClosePopupsOutside(nullptr);
        ChooseOptionDirectly(target, option);
        Remarks << "The dropdown showed no list to click in, so the option was set without the mouse.";
      };

      // For this long the list ignores the release of a mouse button, so that
      // the click that opened it does not choose an option right away.
      Post(target, chooseOption, QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
    });
  }

  /**
   * Where to press the handle of a slider and where to drag it to for a
   * value, or no value if no position of the mouse gives exactly that value.
   */
  std::optional<std::pair<QPoint, QPoint>> FindSliderDrag(const QSlider* slider, int value)
  {
    const bool isHorizontal = slider->orientation() == Qt::Horizontal;

    // As QSlider fills it in for itself.
    QStyleOptionSlider option;
    option.initFrom(slider);
    option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
    option.orientation = slider->orientation();
    option.minimum = slider->minimum();
    option.maximum = slider->maximum();
    option.tickPosition = slider->tickPosition();
    option.tickInterval = slider->tickInterval();
    option.upsideDown = isHorizontal
      ? slider->invertedAppearance() != (option.direction == Qt::RightToLeft)
      : !slider->invertedAppearance();
    option.direction = Qt::LeftToRight;
    option.sliderPosition = slider->sliderPosition();
    option.sliderValue = slider->value();
    option.singleStep = slider->singleStep();
    option.pageStep = slider->pageStep();

    if (isHorizontal)
      option.state |= QStyle::State_Horizontal;

    const auto groove = slider->style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, slider);
    const auto handle = slider->style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, slider);

    if (!groove.isValid() || !handle.isValid())
      return std::nullopt;

    // How QSlider turns a position of the mouse into a value.
    const auto length = isHorizontal ? handle.width() : handle.height();
    const auto first = isHorizontal ? groove.x() : groove.y();
    const auto span = (isHorizontal ? groove.right() : groove.bottom()) - length + 1 - first;
    const auto offset = QStyle::sliderPositionFromValue(option.minimum, option.maximum, value, span, option.upsideDown);

    if (QStyle::sliderValueFromPosition(option.minimum, option.maximum, offset, span, option.upsideDown) != value)
      return std::nullopt;

    const auto from = handle.center();
    auto to = from;

    // The handle keeps the distance to the mouse that it had when it was pressed.
    if (isHorizontal)
    {
      to.setX(first + offset + from.x() - handle.x());
    }
    else
    {
      to.setY(first + offset + from.y() - handle.y());
    }

    return std::make_pair(from, to);
  }

  /** Press the handle of a slider, drag it, and release it where the slider has the value. */
  void PostSliderDrag(QSlider* slider, const QPoint& from, const QPoint& to, int value)
  {
    const QPointer<QSlider> target(slider);

    Post(slider, [target, from, to, value]() {
      if (target == nullptr)
        return;

      QmitkGuiInput::PressMouse(target, from, Qt::LeftButton);

      // In steps, as a moving mouse reports its way.
      const auto steps = std::clamp((to - from).manhattanLength() / 10, 1, 20);
      auto position = from;

      for (int step = 1; step <= steps && target != nullptr; ++step)
      {
        position = from + (to - from) * step / steps;
        QmitkGuiInput::MoveMouse(target, position);
      }

      // Styles differ by a pixel in where the handle holds on to the mouse.
      for (const auto nudge : { 1, -1, 2, -2 })
      {
        if (target == nullptr || target->sliderPosition() == value)
          break;

        position = to + (target->orientation() == Qt::Horizontal ? QPoint(nudge, 0) : QPoint(0, nudge));
        QmitkGuiInput::MoveMouse(target, position);
      }

      if (target == nullptr)
        return;

      QmitkGuiInput::ReleaseMouse(target, position, Qt::LeftButton);

      if (target != nullptr && target->value() != value)
        Remarks << QString("The slider came to rest at %1 instead of %2.").arg(target->value()).arg(value);
    });
  }

  /** Where a click toggles the check box of a checkable group, or no value if the style does not say. */
  std::optional<QPoint> FindGroupCheckBoxPoint(const QGroupBox* groupBox)
  {
    // As QGroupBox fills it in for itself.
    QStyleOptionGroupBox option;
    option.initFrom(groupBox);
    option.text = groupBox->title();
    option.lineWidth = 1;
    option.midLineWidth = 0;
    option.textAlignment = Qt::Alignment(groupBox->alignment());
    option.subControls = QStyle::SC_GroupBoxFrame | QStyle::SC_GroupBoxCheckBox;
    option.features = groupBox->isFlat() ? QStyleOptionFrame::Flat : QStyleOptionFrame::None;
    option.state |= groupBox->isChecked() ? QStyle::State_On : QStyle::State_Off;

    if (!option.text.isEmpty())
      option.subControls |= QStyle::SC_GroupBoxLabel;

    const auto rect = groupBox->style()->subControlRect(QStyle::CC_GroupBox, &option, QStyle::SC_GroupBoxCheckBox, groupBox);

    if (!rect.isValid() || !groupBox->visibleRegion().contains(rect.center()))
      return std::nullopt;

    return rect.center();
  }

  /** Where a click toggles the check box of an item that shows, or no value if the style does not say. */
  std::optional<QPoint> FindItemCheckBoxPoint(const QAbstractItemView* itemView, const QModelIndex& index)
  {
    QStyleOptionViewItem option;
    option.initFrom(itemView);
    option.rect = itemView->visualRect(index);
    option.features |= QStyleOptionViewItem::HasCheckIndicator;
    option.checkState = static_cast<Qt::CheckState>(index.data(Qt::CheckStateRole).toInt());
    option.index = index;

    const auto rect = itemView->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &option, itemView);

    if (!rect.isValid() || !itemView->viewport()->rect().contains(rect.center()))
      return std::nullopt;

    return rect.center();
  }

  /**
   * The cursor the mouse has over the widget: the one the application set for
   * all of its windows, or else the one of the widget. Without a widget,
   * only the former.
   */
  std::optional<QCursor> GetCursor(const QWidget* widget)
  {
    if (const auto* overrideCursor = QApplication::overrideCursor(); overrideCursor != nullptr)
      return *overrideCursor;

    if (widget != nullptr)
      return widget->cursor();

    return std::nullopt;
  }

  /**
   * Move the mouse to the position so that the widget sees it move there.
   * Qt passes on no move to where the mouse is already, like the position
   * where it entered the window, so a neighboring pixel comes first.
   */
  void MoveMouseOnto(QWidget* widget, const QPoint& position, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
  {
    const QPointer<QWidget> guard(widget);

    QmitkGuiInput::MoveMouse(widget, position + QPoint(position.x() > 0 ? -1 : 1, 0), modifiers);

    if (guard != nullptr)
      QmitkGuiInput::MoveMouse(widget, position, modifiers);
  }

  /** The item that a press at the position of the widget would drag, or an invalid index. */
  QModelIndex FindDraggableItem(QWidget* widget, const QPoint& position)
  {
    auto* hit = widget->childAt(position);

    if (hit == nullptr)
      hit = widget;

    for (auto* ancestor = hit; ancestor != nullptr && !ancestor->isWindow(); ancestor = ancestor->parentWidget())
    {
      auto* itemView = qobject_cast<QAbstractItemView*>(ancestor);

      if (itemView == nullptr || (hit != itemView->viewport() && !itemView->viewport()->isAncestorOf(hit)))
        continue;

      const auto index = itemView->indexAt(itemView->viewport()->mapFrom(widget, position));

      return itemView->dragEnabled() && index.flags().testFlag(Qt::ItemIsDragEnabled)
        ? index
        : QModelIndex();
    }

    return QModelIndex();
  }

  /** Whether the view leaves a selected index out, as its selectedIndexes() does, which is protected. */
  bool IsLeftOutOfSelection(const QAbstractItemView* itemView, const QModelIndex& index)
  {
    if (const auto* treeView = qobject_cast<const QTreeView*>(itemView); treeView != nullptr)
    {
      for (auto current = index; current.isValid(); current = current.parent())
      {
        if (treeView->isColumnHidden(current.column()) || treeView->isRowHidden(current.row(), current.parent()))
          return true;
      }

      return false;
    }

    if (const auto* tableView = qobject_cast<const QTableView*>(itemView); tableView != nullptr)
      return index.parent() != tableView->rootIndex() || tableView->isRowHidden(index.row()) || tableView->isColumnHidden(index.column());

    if (const auto* listView = qobject_cast<const QListView*>(itemView); listView != nullptr)
      return index.parent() != listView->rootIndex() || index.column() != listView->modelColumn() || listView->isRowHidden(index.row());

    return false;
  }

  /** The items a drag from the view carries: those of the selection that can be dragged. */
  QModelIndexList GetSelectedDraggableItems(const QAbstractItemView* itemView)
  {
    QModelIndexList items;

    if (const auto* selection = itemView->selectionModel(); selection != nullptr)
    {
      for (const auto& index : selection->selectedIndexes())
      {
        if (index.flags().testFlag(Qt::ItemIsDragEnabled) && !IsLeftOutOfSelection(itemView, index))
          items << index;
      }
    }

    return items;
  }

  QString GetDropActionName(Qt::DropAction action)
  {
    switch (action)
    {
      case Qt::CopyAction:
        return "copy";

      case Qt::MoveAction:
        return "move";

      default:
        return "link";
    }
  }

  /**
   * Remove the tool tip that shows, at once: QToolTip::hideText() lets it
   * linger with its text for a while.
   */
  void RemoveToolTip()
  {
    for (auto* widget : QApplication::topLevelWidgets())
    {
      if (widget->inherits("QTipLabel"))
        delete widget;
    }
  }

  QString GetKeyName(Qt::Key key)
  {
    switch (key)
    {
      case Qt::Key_Control:
        return "Ctrl";

      case Qt::Key_Shift:
        return "Shift";

      case Qt::Key_Alt:
        return "Alt";

      case Qt::Key_Meta:
        return "Meta";

      default:
        return QKeySequence(key).toString(QKeySequence::PortableText);
    }
  }

  /** A single key by its name, like "Ctrl" or "Space", or Qt::Key_unknown. */
  Qt::Key ParseSingleKey(const QString& name)
  {
    const auto lowerName = name.trimmed().toLower();

    if (lowerName == "ctrl" || lowerName == "control")
      return Qt::Key_Control;

    if (lowerName == "shift")
      return Qt::Key_Shift;

    if (lowerName == "alt")
      return Qt::Key_Alt;

    if (lowerName == "meta")
      return Qt::Key_Meta;

    const auto sequence = QKeySequence::fromString(name.trimmed(), QKeySequence::PortableText);

    if (sequence.count() != 1 || sequence[0].keyboardModifiers() != Qt::NoModifier)
      return Qt::Key_unknown;

    return sequence[0].key();
  }

  /** The keys and mouse buttons that are held down, or an empty text. */
  QString DescribeHeldInput()
  {
    QStringList parts;
    QStringList keys;

    for (const auto key : QmitkGuiInput::GetHeldKeys())
      keys << GetKeyName(key);

    if (!keys.isEmpty())
      parts << "keys " + keys.join(", ");

    const auto buttons = QmitkGuiInput::GetHeldButtons();
    QStringList buttonNames;

    if (buttons.testFlag(Qt::LeftButton))
      buttonNames << "left";

    if (buttons.testFlag(Qt::RightButton))
      buttonNames << "right";

    if (buttons.testFlag(Qt::MiddleButton))
      buttonNames << "middle";

    if (!buttonNames.isEmpty())
      parts << "mouse buttons " + buttonNames.join(", ");

    return parts.join("; ");
  }

  QString GetClickName(Qt::MouseButton button, bool doubleClick)
  {
    if (doubleClick)
      return "Double-clicked";

    switch (button)
    {
      case Qt::RightButton:
        return "Right-clicked";

      case Qt::MiddleButton:
        return "Middle-clicked";

      default:
        return "Clicked";
    }
  }
}

QmitkGuiDriver::QmitkGuiDriver()
  : m_UsedNativeDialogs(!QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs)),
    m_AnimatedDropdowns(QApplication::isEffectEnabled(Qt::UI_AnimateCombo)),
    m_FadingToolTips(QApplication::isEffectEnabled(Qt::UI_FadeTooltip)),
    m_AnimatedToolTips(QApplication::isEffectEnabled(Qt::UI_AnimateTooltip))
{
  QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);

  // While the list of a dropdown rolls out or a tool tip fades in, a picture
  // of it covers it, and it does not count as shown yet.
  QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
  QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
}

QmitkGuiDriver::~QmitkGuiDriver()
{
  this->StopObservingDataStorage();

  if (m_UsedNativeDialogs)
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, false);

  QApplication::setEffectEnabled(Qt::UI_AnimateCombo, m_AnimatedDropdowns);
  QApplication::setEffectEnabled(Qt::UI_FadeTooltip, m_FadingToolTips);
  QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, m_AnimatedToolTips);
}

unsigned long QmitkGuiDriver::GetNodeNumber(const mitk::DataStorage* dataStorage, const mitk::DataNode* node)
{
  if (dataStorage != m_ObservedDataStorage.Lock().GetPointer())
  {
    this->StopObservingDataStorage();
    m_ObservedDataStorage = dataStorage;
    dataStorage->RemoveNodeEvent.AddListener(mitk::MessageDelegate1<QmitkGuiDriver, const mitk::DataNode*>(this, &QmitkGuiDriver::ForgetNode));
  }

  const auto [entry, isNew] = m_NodeNumbers.try_emplace(node, m_NextNodeNumber);

  if (isNew)
    ++m_NextNodeNumber;

  return entry->second;
}

void QmitkGuiDriver::ForgetNode(const mitk::DataNode* node)
{
  m_NodeNumbers.erase(node);
}

void QmitkGuiDriver::StopObservingDataStorage()
{
  if (const auto dataStorage = m_ObservedDataStorage.Lock(); dataStorage.IsNotNull())
    dataStorage->RemoveNodeEvent.RemoveListener(mitk::MessageDelegate1<QmitkGuiDriver, const mitk::DataNode*>(this, &QmitkGuiDriver::ForgetNode));

  m_ObservedDataStorage = nullptr;
  m_NodeNumbers.clear();
}

QmitkWidgetInspector& QmitkGuiDriver::GetInspector()
{
  return m_Inspector;
}

QWidget* QmitkGuiDriver::GetWidget(int id) const
{
  auto* widget = m_Inspector.Find(id);

  if (widget == nullptr)
    mitkThrowException(mitk::GuiWidgetNotFoundException) << "There is no visible widget with id " << id << ".";

  return widget;
}

QWidget* QmitkGuiDriver::GetWidgetForInput(int id) const
{
  auto* widget = this->GetWidget(id);
  RefuseIfBlockedByDialog(widget);

  if (!widget->isEnabled())
    Refuse(QString("[%1] is disabled.").arg(id));

  return widget;
}

QPoint QmitkGuiDriver::GetClickPosition(QWidget* widget, int id, std::optional<QPoint> preferred)
{
  RevealWidget(widget);

  const auto position = preferred.has_value() && widget->visibleRegion().contains(*preferred)
    ? preferred
    : FindVisiblePoint(widget);

  if (!position.has_value())
    Refuse(QString("[%1] does not show: it is scrolled out of sight or has no size.").arg(id));

  // Something else can lie on top, like an overlay.
  auto* window = widget->window();
  auto* hit = window->childAt(widget->mapTo(window, *position));

  if (hit != nullptr && hit != widget && !widget->isAncestorOf(hit))
    Refuse(QString("[%1] is covered by %2.").arg(id).arg(m_Inspector.Describe(hit)));

  return *position;
}

QStringList QmitkGuiDriver::GetRunningTasks() const
{
  QStringList tasks;
  mitk::CoreServicePointer<mitk::IProgressService> service(mitk::CoreServices::GetProgressService());

  for (const auto& task : service->GetActiveTasks())
  {
    auto text = QString::fromStdString(task.Name);

    if (task.StepsToDo > 0)
      text += QString(" (%1 %)").arg(static_cast<int>(100.0 * task.Progress / task.StepsToDo));

    if (task.CancelRequested)
    {
      text += " (canceling)";
    }
    else if (task.Cancelable)
    {
      text += " (cancelable)";
    }

    tasks << text;
  }

  return tasks;
}

QString QmitkGuiDriver::DescribeWorkbench()
{
  auto text = m_Inspector.DescribeWorkbench();
  const auto tasks = this->GetRunningTasks();

  text += "\nRunning tasks: " + (tasks.isEmpty() ? QString("none") : tasks.join("; "));
  text += "\nMouse cursor set for the whole application: " + this->DescribeCursor(std::nullopt);

  const auto isInForeground = QmitkGuiInput::IsInForeground();

  text += QString("\nIn the foreground: ") + (!isInForeground.has_value()
    ? "cannot be told on this platform"
    : *isInForeground ? "yes" : "no");

  if (const auto heldInput = DescribeHeldInput(); !heldInput.isEmpty())
    text += "\nHeld down: " + heldInput;

  return text;
}

QString QmitkGuiDriver::DescribeTree(std::optional<int> id)
{
  auto* root = id.has_value()
    ? this->GetWidget(*id)
    : QmitkWidgetInspector::GetMainWindow();

  if (root == nullptr)
    Refuse("The application has no main window.");

  return m_Inspector.DescribeTree(root);
}

QmitkGuiDriver::State QmitkGuiDriver::TakeState(const mitk::DataStorage* dataStorage)
{
  State state;

  auto addWindow = [&](QWidget* window) {
    const auto windowId = m_Inspector.GetId(window);

    for (const auto& [id, description] : m_Inspector.Snapshot(window))
      state.Widgets[id] = { windowId, description };
  };

  if (auto* mainWindow = QmitkWidgetInspector::GetMainWindow(); mainWindow != nullptr)
    addWindow(mainWindow);

  for (auto* dialog : m_Inspector.GetDialogs())
  {
    state.Dialogs[m_Inspector.GetId(dialog)] = m_Inspector.Describe(dialog);
    addWindow(dialog);
  }

  // Confirming a segmentation, for example, changes no widget, only the data.
  if (dataStorage != nullptr)
  {
    const auto isHelper = mitk::NodePredicateProperty::New("helper object", mitk::BoolProperty::New(true));
    const auto nodes = dataStorage->GetSubset(mitk::NodePredicateNot::New(isHelper));

    for (const auto& node : *nodes)
    {
      const auto* data = node->GetData();
      state.Data[this->GetNodeNumber(dataStorage, node)] = { node->GetName(), data != nullptr ? data->GetMTime() : 0 };
    }
  }

  state.Tasks = this->GetRunningTasks();
  state.Cursor = this->DescribeCursor(std::nullopt);
  state.HasModalDialog = QApplication::activeModalWidget() != nullptr;
  state.HasPendingInput = NumberOfPendingInputs > 0;
  state.HeldInput = DescribeHeldInput();
  return state;
}

QString QmitkGuiDriver::Report(const State& before, const State& after, bool settled, double timeoutSeconds)
{
  QStringList lines;

  if (!settled)
    lines << QString("The application did not settle within %1 s.").arg(timeoutSeconds);

  for (const auto& [id, description] : after.Dialogs)
  {
    if (before.Dialogs.count(id) != 0)
      continue;

    if (auto* dialog = m_Inspector.Find(id); dialog != nullptr)
    {
      lines << "Opened: " + m_Inspector.DescribeTree(dialog);
    }
    else
    {
      lines << "Opened: " + description;
    }
  }

  for (const auto& [id, description] : before.Dialogs)
  {
    if (after.Dialogs.count(id) == 0)
      lines << "Closed: " + description;
  }

  QStringList dataChanges;

  for (const auto& [node, entry] : after.Data)
  {
    const auto previous = before.Data.find(node);
    const auto name = QString::fromStdString(entry.first);

    if (previous == before.Data.end())
    {
      dataChanges << QString("\"%1\" added").arg(name);
      continue;
    }

    if (previous->second.first != entry.first)
      dataChanges << QString("\"%1\" renamed to \"%2\"").arg(QString::fromStdString(previous->second.first), name);

    if (previous->second.second != entry.second)
      dataChanges << QString("\"%1\" changed").arg(name);
  }

  for (const auto& [node, entry] : before.Data)
  {
    if (after.Data.count(node) == 0)
      dataChanges << QString("\"%1\" removed").arg(QString::fromStdString(entry.first));
  }

  if (!dataChanges.isEmpty())
    lines << "Data: " + dataChanges.join("; ");

  QStringList changes;

  for (const auto& [id, entry] : after.Widgets)
  {
    // The controls of new dialogs are listed with the dialog.
    if (before.Dialogs.count(entry.first) == 0 && after.Dialogs.count(entry.first) != 0)
      continue;

    const auto previous = before.Widgets.find(id);

    if (previous == before.Widgets.end())
    {
      changes << "+ " + entry.second;
    }
    else if (previous->second.second != entry.second)
    {
      changes << "~ " + entry.second;
    }
  }

  auto* mainWindow = QmitkWidgetInspector::GetMainWindow();
  const auto mainWindowId = mainWindow != nullptr ? m_Inspector.GetId(mainWindow) : 0;

  for (const auto& [id, entry] : before.Widgets)
  {
    // The controls of closed dialogs went with the dialog.
    const bool windowRemains = entry.first == mainWindowId || after.Dialogs.count(entry.first) != 0;

    if (windowRemains && after.Widgets.count(id) == 0)
      changes << "- " + entry.second;
  }

  if (!changes.isEmpty())
  {
    lines << "Changed widgets (+ appeared, ~ changed, - disappeared):";

    for (int i = 0; i < std::min<int>(changes.size(), MaxReportedChanges); ++i)
      lines << "  " + changes[i];

    if (changes.size() > MaxReportedChanges)
      lines << QString("  ... and %1 more. List the widgets to see the current state.").arg(changes.size() - MaxReportedChanges);
  }

  if (before.Cursor != after.Cursor)
    lines << QString("Mouse cursor set for the whole application: %1 (was: %2)").arg(after.Cursor, before.Cursor);

  if (before.HeldInput != after.HeldInput)
  {
    lines << QString("Held down: %1 (was: %2)")
      .arg(after.HeldInput.isEmpty() ? QString("nothing") : after.HeldInput)
      .arg(before.HeldInput.isEmpty() ? QString("nothing") : before.HeldInput);
  }

  if (lines.isEmpty() || (lines.size() == 1 && !settled))
    lines << "No widget changed. What a widget paints is not compared: take a screenshot to see that.";

  lines << "Running tasks: " + (after.Tasks.isEmpty() ? QString("none") : after.Tasks.join("; "));

  // Last, and in the words of what happened: they correct the note of the action.
  for (const auto& remark : std::exchange(Remarks, QStringList()))
    lines << "Mind: " + remark;

  return lines.join('\n');
}

QString QmitkGuiDriver::Click(int id, const QString& item, Qt::MouseButton button, bool doubleClick, Qt::KeyboardModifiers modifiers)
{
  auto* widget = this->GetWidgetForInput(id);
  const auto clickName = GetClickName(button, doubleClick);
  const PopupsClosingOnInput popupsClosing(widget);

  if (auto* menu = qobject_cast<QMenu*>(widget); menu != nullptr)
  {
    if (item.isEmpty())
      RejectInput(QString("[%1] is a menu. Name the entry to click.").arg(id));

    auto* action = FindAction(menu->actions(), item);

    if (action == nullptr)
      Refuse(QString("[%1] has no entry \"%2\".").arg(id).arg(item));

    const auto text = QmitkWidgetInspector::StripMnemonic(action->text());

    if (!action->isEnabled())
      Refuse(QString("The entry \"%1\" is disabled.").arg(text));

    const auto position = menu->actionGeometry(action).center();

    if (menu->rect().contains(position))
    {
      PostClick(menu, position, button, modifiers, doubleClick);
    }
    else
    {
      // The entry is scrolled out of a menu that is taller than the screen.
      const QPointer<QMenu> target(menu);
      const QPointer<QAction> entry(action);

      Post(menu, [target, entry]() {
        if (target == nullptr || entry == nullptr)
          return;

        target->setActiveAction(entry);
        QmitkGuiInput::PressKeys(QKeySequence(entry->menu() != nullptr ? Qt::Key_Right : Qt::Key_Return));
      });
    }

    return QString("%1 the entry \"%2\".").arg(clickName, text);
  }

  if (auto* menuBar = qobject_cast<QMenuBar*>(widget); menuBar != nullptr)
  {
    if (item.isEmpty())
      RejectInput(QString("[%1] is a menu bar. Name the menu to click.").arg(id));

    auto* action = FindAction(menuBar->actions(), item);

    if (action == nullptr)
      Refuse(QString("[%1] has no menu \"%2\".").arg(id).arg(item));

    const auto text = QmitkWidgetInspector::StripMnemonic(action->text());

    if (!action->isEnabled())
      Refuse(QString("The menu \"%1\" is disabled.").arg(text));

    const auto position = menuBar->actionGeometry(action).center();

    if (!menuBar->rect().contains(position))
      Refuse(QString("The menu \"%1\" does not show in the menu bar.").arg(text));

    PostClick(menuBar, position, button, modifiers, doubleClick);
    return QString("%1 the menu \"%2\".").arg(clickName, text);
  }

  if (auto* itemView = qobject_cast<QAbstractItemView*>(widget); itemView != nullptr)
  {
    if (item.isEmpty())
      RejectInput(QString("[%1] is a list, tree or table. Name the item to click.").arg(id));

    const auto index = FindItem(itemView, item);

    if (!index.isValid())
      Refuse(QString("[%1] has no item \"%2\".").arg(id).arg(item));

    const auto position = RevealItem(itemView, index);
    const auto path = GetItemPath(index);

    if (!position.has_value())
      Refuse(QString("The item \"%1\" cannot be shown in [%2].").arg(path).arg(id));

    PostClick(itemView->viewport(), *position, button, modifiers, doubleClick);
    return QString("%1 the item \"%2\".").arg(clickName, path);
  }

  if (auto* tabBar = qobject_cast<QTabBar*>(widget); tabBar != nullptr)
  {
    if (item.isEmpty())
      RejectInput(QString("[%1] are tabs. Name the tab to click.").arg(id));

    for (int i = 0; i < tabBar->count(); ++i)
    {
      const auto text = QmitkWidgetInspector::StripMnemonic(tabBar->tabText(i));

      if (text.compare(item, Qt::CaseInsensitive) != 0)
        continue;

      // The scroll buttons of the tabs lie over the tabs, and a tab has its close button.
      QRegion uncovered(tabBar->tabRect(i) & tabBar->rect());

      for (const auto* child : tabBar->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
      {
        if (child->isVisible())
          uncovered -= child->geometry();
      }

      if (uncovered.isEmpty())
        Refuse(QString("The tab \"%1\" is scrolled out of sight.").arg(text));

      const auto largest = std::max_element(uncovered.begin(), uncovered.end(), [](const QRect& a, const QRect& b) {
        return a.width() * a.height() < b.width() * b.height();
      });

      PostClick(tabBar, largest->center(), button, modifiers, doubleClick);
      return QString("%1 the tab \"%2\".").arg(clickName, text);
    }

    Refuse(QString("[%1] has no tab \"%2\".").arg(id).arg(item));
  }

  PostClick(widget, this->GetClickPosition(widget, id), button, modifiers, doubleClick);
  return QString("%1 [%2].").arg(clickName).arg(id);
}

QString QmitkGuiDriver::SetValue(int id, const QString& value, const QString& item, bool pressReturn)
{
  auto* widget = this->GetWidgetForInput(id);
  const PopupsClosingOnInput popupsClosing(widget);

  const auto lowerValue = value.trimmed().toLower();
  const bool isTrue = lowerValue == "true" || lowerValue == "1" || lowerValue == "on" || lowerValue == "checked";
  const bool isFalse = lowerValue == "false" || lowerValue == "0" || lowerValue == "off" || lowerValue == "unchecked";

  if (auto* button = qobject_cast<QAbstractButton*>(widget); button != nullptr)
  {
    if (!button->isCheckable())
      RejectInput(QString("[%1] is not checkable. Click it instead.").arg(id));

    if (!isTrue && !isFalse)
      RejectInput("Expected true or false.");

    auto* checkBox = qobject_cast<QCheckBox*>(button);

    // isChecked() holds for a partially checked box as well.
    const bool hasWantedState = checkBox != nullptr
      ? checkBox->checkState() == (isTrue ? Qt::Checked : Qt::Unchecked)
      : button->isChecked() == isTrue;

    if (hasWantedState)
      return QString("[%1] is %2 already.").arg(id).arg(isTrue ? "checked" : "unchecked");

    if (!isTrue && button->isChecked() && (button->autoExclusive() || (button->group() != nullptr && button->group()->exclusive())))
      Refuse(QString("[%1] is the chosen one of several exclusive options, which a click cannot uncheck. Choose another option instead.").arg(id));

    if (checkBox == nullptr)
      return this->Click(id, QString(), Qt::LeftButton, false, Qt::NoModifier);

    const QPointer<QCheckBox> target(checkBox);
    const auto wanted = isTrue ? Qt::Checked : Qt::Unchecked;

    PostCheckBoxClicks(checkBox, this->GetClickPosition(checkBox, id), [target, wanted]() {
      return target == nullptr || target->checkState() == wanted;
    }, QString("[%1]").arg(id));

    return QString("Clicked [%1].").arg(id);
  }

  if (auto* groupBox = qobject_cast<QGroupBox*>(widget); groupBox != nullptr && groupBox->isCheckable())
  {
    if (!isTrue && !isFalse)
      RejectInput("Expected true or false.");

    if (groupBox->isChecked() == isTrue)
      return QString("[%1] is %2 already.").arg(id).arg(isTrue ? "checked" : "unchecked");

    RevealWidget(groupBox);

    if (const auto position = FindGroupCheckBoxPoint(groupBox); position.has_value())
    {
      PostClick(groupBox, *position, Qt::LeftButton, Qt::NoModifier, false);
      return QString("Clicked the check box of [%1].").arg(id);
    }

    const QPointer<QGroupBox> target(groupBox);

    Post(groupBox, [target, isTrue]() {
      if (target == nullptr || target->isChecked() == isTrue)
        return;

      target->setChecked(isTrue);
      emit target->clicked(isTrue);
    });

    return QString("Set the check box of [%1] without the mouse: it does not show, or its style does not say where it is.").arg(id);
  }

  if (auto* comboBox = qobject_cast<QComboBox*>(widget); comboBox != nullptr)
  {
    const bool isEditable = comboBox->isEditable() && comboBox->lineEdit() != nullptr;
    auto index = comboBox->findText(value, Qt::MatchFixedString);

    // Into an editable dropdown, any text can be typed, a part of an option too.
    if (index < 0 && !isEditable && !value.isEmpty())
      index = comboBox->findText(value, Qt::MatchContains);

    if (index < 0 && isEditable)
      return this->TypeInto(comboBox->lineEdit(), id, value, pressReturn);

    if (index < 0)
      Refuse(QString("[%1] has no option \"%2\".").arg(id).arg(value));

    if (!comboBox->model()->index(index, comboBox->modelColumn(), comboBox->rootModelIndex()).flags().testFlag(Qt::ItemIsEnabled))
      Refuse(QString("The option \"%1\" is disabled.").arg(comboBox->itemText(index)));

    PostOptionChoice(comboBox, this->GetClickPosition(comboBox, id, GetDropdownButtonPoint(comboBox)), index);
    return QString("Opened the dropdown [%1] and clicked the option \"%2\".").arg(id).arg(comboBox->itemText(index));
  }

  if (auto* doubleSpinBox = qobject_cast<QDoubleSpinBox*>(widget); doubleSpinBox != nullptr)
  {
    bool ok = false;
    const auto number = value.toDouble(&ok);

    if (!ok)
      RejectInput("Expected a number.");

    // As the field writes numbers, which is how it reads them.
    return this->TypeInto(doubleSpinBox, id, doubleSpinBox->textFromValue(number), pressReturn, CheckNumberField(doubleSpinBox, id, number, pressReturn));
  }

  if (auto* spinBox = qobject_cast<QSpinBox*>(widget); spinBox != nullptr)
  {
    bool ok = false;
    const auto number = value.toInt(&ok);

    if (!ok)
      RejectInput("Expected an integer.");

    const auto text = spinBox->displayIntegerBase() == 10
      ? spinBox->locale().toString(number).remove(spinBox->locale().groupSeparator())
      : QString::number(number, spinBox->displayIntegerBase());

    return this->TypeInto(spinBox, id, text, pressReturn, CheckNumberField(spinBox, id, number, pressReturn));
  }

  if (qobject_cast<QAbstractSpinBox*>(widget) != nullptr)
    return this->TypeInto(widget, id, value, pressReturn);

  if (auto* slider = qobject_cast<QAbstractSlider*>(widget); slider != nullptr)
  {
    bool ok = false;
    const auto number = value.toInt(&ok);

    if (!ok)
      RejectInput("Expected an integer.");

    if (number < slider->minimum() || number > slider->maximum())
      Refuse(QString("[%1] ranges from %2 to %3.").arg(id).arg(slider->minimum()).arg(slider->maximum()));

    RevealWidget(slider);

    // A slider with two handles is one for a gesture.
    auto* plainSlider = slider->inherits("ctkRangeSlider") ? nullptr : qobject_cast<QSlider*>(slider);

    if (plainSlider != nullptr)
    {
      const auto drag = FindSliderDrag(plainSlider, number);

      if (drag.has_value() && slider->visibleRegion().contains(drag->first) && slider->rect().contains(drag->second))
      {
        PostSliderDrag(plainSlider, drag->first, drag->second, number);
        return QString("Dragged the handle of the slider [%1] to %2.").arg(id).arg(number);
      }
    }

    const QPointer<QAbstractSlider> target(slider);

    // The signals of a drag, which code often reacts to instead of the value.
    Post(slider, [target, number]() {
      if (target == nullptr)
        return;

      target->setSliderDown(true);
      target->setSliderPosition(number);
      target->setSliderDown(false);
    });

    return QString("Moved the slider [%1] to %2 without the mouse: %3.").arg(id).arg(number).arg(plainSlider != nullptr
      ? "its handle does not show, or no position of the mouse gives exactly that value"
      : "it is no plain slider");
  }

  if (auto* lineEdit = qobject_cast<QLineEdit*>(widget); lineEdit != nullptr)
  {
    if (lineEdit->isReadOnly())
      Refuse(QString("[%1] is read-only.").arg(id));

    return this->TypeInto(lineEdit, id, value, pressReturn);
  }

  if (auto* textEdit = qobject_cast<QTextEdit*>(widget); textEdit != nullptr && !textEdit->isReadOnly())
    return this->TypeInto(textEdit->viewport(), id, value, false);

  if (auto* plainTextEdit = qobject_cast<QPlainTextEdit*>(widget); plainTextEdit != nullptr && !plainTextEdit->isReadOnly())
    return this->TypeInto(plainTextEdit->viewport(), id, value, false);

  if (qobject_cast<QTabBar*>(widget) != nullptr)
    return this->Click(id, value, Qt::LeftButton, false, Qt::NoModifier);

  if (auto* itemView = qobject_cast<QAbstractItemView*>(widget); itemView != nullptr && !item.isEmpty())
  {
    const auto index = FindItem(itemView, item);

    if (!index.isValid())
      Refuse(QString("[%1] has no item \"%2\".").arg(id).arg(item));

    const auto path = GetItemPath(index);

    if (!index.flags().testFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled) || !index.data(Qt::CheckStateRole).isValid())
      Refuse(QString("The item \"%1\" has no check box that can be set.").arg(path));

    if (!isTrue && !isFalse)
      RejectInput("Expected true or false.");

    const auto wanted = isTrue ? Qt::Checked : Qt::Unchecked;

    if (index.data(Qt::CheckStateRole).toInt() == wanted)
      return QString("The item \"%1\" is %2 already.").arg(path).arg(isTrue ? "checked" : "unchecked");

    if (!RevealItem(itemView, index).has_value())
      Refuse(QString("The item \"%1\" does not show.").arg(path));

    if (const auto position = FindItemCheckBoxPoint(itemView, index); position.has_value())
    {
      const QPersistentModelIndex target(index);

      PostCheckBoxClicks(itemView->viewport(), *position, [target, wanted]() {
        return !target.isValid() || target.data(Qt::CheckStateRole).toInt() == wanted;
      }, QString("The check box of the item \"%1\"").arg(path));

      return QString("Clicked the check box of the item \"%1\".").arg(path);
    }

    // What the item view does when the user clicks the check box.
    const QPointer<QAbstractItemModel> model(itemView->model());
    const QPersistentModelIndex target(index);

    Post(itemView, [model, target, isTrue]() {
      if (model != nullptr && target.isValid())
        model->setData(target, isTrue ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
    });

    return QString("Set the check box of the item \"%1\" without the mouse: its style does not say where it is.").arg(path);
  }

  if (qobject_cast<QAbstractItemView*>(widget) != nullptr)
    return this->Click(id, value, Qt::LeftButton, false, Qt::NoModifier);

  RejectInput(QString("[%1] has no value that can be set.").arg(id));
}

QString QmitkGuiDriver::TypeInto(QWidget* field, int id, const QString& text, bool pressReturn, std::function<void()> check)
{
  // The text of a number field is a field of its own inside it; a click elsewhere steps the number.
  if (qobject_cast<QAbstractSpinBox*>(field) != nullptr)
  {
    if (auto* lineEdit = field->findChild<QLineEdit*>(); lineEdit != nullptr)
      field = lineEdit;
  }

  PostTyping(field, this->GetClickPosition(field, id), text, pressReturn, std::move(check));

  const auto typed = text.size() > 60 || text.contains('\n')
    ? QString("the text")
    : QString("\"%1\"").arg(text);

  return QString("Clicked into [%1], typed %2%3.").arg(id).arg(typed).arg(pressReturn ? " and pressed Return" : "");
}

QString QmitkGuiDriver::BringToForeground(std::optional<int> id)
{
  auto* widget = id.has_value() ? this->GetWidget(*id) : QApplication::activeModalWidget();

  if (widget == nullptr)
    widget = QmitkWidgetInspector::GetMainWindow();

  if (widget == nullptr)
    Refuse("The application has no window.");

  const auto title = widget->window()->windowTitle();
  const auto isInForeground = QmitkGuiInput::BringToForeground(widget);

  if (!isInForeground.has_value())
    return QString("Asked the system to bring the window \"%1\" to the foreground. Whether it did cannot be told on this platform.").arg(title);

  return *isInForeground
    ? QString("The window \"%1\" is in the foreground.").arg(title)
    : QString("The system did not bring the window \"%1\" to the foreground.").arg(title);
}

QString QmitkGuiDriver::ResizeWindow(int id, const QSize& size)
{
  auto* widget = this->GetWidget(id);
  RefuseIfBlockedByDialog(widget);

  auto* window = widget->window();

  if (size.width() < 1 || size.height() < 1)
    RejectInput("Width and height are at least 1.");

  if (window->isMaximized() || window->isFullScreen())
    window->showNormal();

  // The frame of a window belongs to the window system, so there is nothing to drag.
  window->resize(size);

  return QString("Resized the window \"%1\" to %2 x %3 without the mouse; it is %4 x %5 now.")
    .arg(window->windowTitle()).arg(size.width()).arg(size.height()).arg(window->width()).arg(window->height());
}

QString QmitkGuiDriver::DescribeCursor(std::optional<int> id) const
{
  const auto cursor = GetCursor(id.has_value() ? this->GetWidget(*id) : nullptr);

  if (!cursor.has_value())
    return "none";

  if (cursor->shape() == Qt::BitmapCursor)
  {
    const auto size = cursor->pixmap().size();
    return QString("an image of %1 x %2 pixels").arg(size.width()).arg(size.height());
  }

  // "PointingHandCursor" reads as "pointing hand".
  QString name = QMetaEnum::fromType<Qt::CursorShape>().valueToKey(cursor->shape());
  name.remove("Cursor");
  name.replace(QRegularExpression("([a-z])([A-Z])"), "\\1 \\2");

  return name.toLower();
}

QImage QmitkGuiDriver::TakeCursorImage(std::optional<int> id) const
{
  const auto cursor = GetCursor(id.has_value() ? this->GetWidget(*id) : nullptr);

  if (!cursor.has_value() || cursor->shape() != Qt::BitmapCursor)
    return QImage();

  return cursor->pixmap().toImage();
}

QString QmitkGuiDriver::PressKeys(std::optional<int> id, const QString& text, const QStringList& keys, const QStringList& down, const QStringList& up)
{
  std::vector<QKeySequence> sequences;

  for (const auto& key : keys)
  {
    const auto sequence = QKeySequence::fromString(key, QKeySequence::PortableText);
    bool isValid = !sequence.isEmpty();

    for (int i = 0; i < sequence.count(); ++i)
      isValid = isValid && sequence[i].key() != Qt::Key_unknown;

    if (!isValid)
      RejectInput(QString("\"%1\" names no key. Write keys like \"Ctrl+Z\", \"Delete\" or \"Return\".").arg(key));

    sequences.push_back(sequence);
  }

  const bool types = !text.isEmpty() || !sequences.empty();

  if (!types && down.isEmpty() && up.isEmpty())
    RejectInput("Neither text nor keys are given.");

  const auto held = QmitkGuiInput::GetHeldKeys();
  auto isHeld = [&held](Qt::Key key) { return std::find(held.begin(), held.end(), key) != held.end(); };

  auto parse = [](const QString& name, const std::vector<Qt::Key>& before) {
    const auto key = ParseSingleKey(name);

    if (key == Qt::Key_unknown)
      RejectInput(QString("\"%1\" names no single key. Write keys like \"Ctrl\", \"Shift\" or \"Space\".").arg(name));

    if (std::find(before.begin(), before.end(), key) != before.end())
      RejectInput(QString("%1 is named twice.").arg(GetKeyName(key)));

    return key;
  };

  std::vector<Qt::Key> upKeys;
  QStringList upNames;

  for (const auto& name : up)
  {
    const auto key = parse(name, upKeys);

    if (!isHeld(key))
      Refuse(QString("%1 is not held down.").arg(GetKeyName(key)));

    upKeys.push_back(key);
    upNames << GetKeyName(key);
  }

  std::vector<Qt::Key> downKeys;
  QStringList downNames;

  for (const auto& name : down)
  {
    const auto key = parse(name, downKeys);

    if (isHeld(key) && std::find(upKeys.begin(), upKeys.end(), key) == upKeys.end())
      Refuse(QString("%1 is held down already.").arg(GetKeyName(key)));

    downKeys.push_back(key);
    downNames << GetKeyName(key);
  }

  const bool takesFocus = types && id.has_value();
  const QPointer<QWidget> target(takesFocus ? this->GetWidgetForInput(*id) : nullptr);

  // All checks are done: nothing of it happens if any of them fails.
  Post(qApp, [target, takesFocus, types, text, sequences, downKeys, upKeys]() {
    for (const auto key : upKeys)
      QmitkGuiInput::ReleaseKey(key);

    if (types && (!takesFocus || target != nullptr))
    {
      if (takesFocus)
      {
        QmitkGuiInput::Activate(target);
        target->setFocus(Qt::OtherFocusReason);
      }

      QmitkGuiInput::TypeText(text);

      for (const auto& sequence : sequences)
        QmitkGuiInput::PressKeys(sequence);
    }

    for (const auto key : downKeys)
      QmitkGuiInput::HoldKey(key);
  });

  QStringList notes;

  if (!upNames.isEmpty())
    notes << QString("Released %1.").arg(upNames.join(", "));

  if (types)
  {
    QStringList done;

    if (!text.isEmpty())
      done << QString("typed \"%1\"").arg(text);

    if (!keys.isEmpty())
      done << "pressed " + keys.join(", ");

    auto note = done.join(" and ");
    note[0] = note[0].toUpper();

    notes << (takesFocus
      ? QString("%1 in [%2].").arg(note).arg(*id)
      : note + " for whatever has the keyboard focus.");
  }

  if (!downNames.isEmpty())
    notes << QString("Pressed %1 and %2 down; the keys go with all input until they are released.").arg(downNames.join(", ")).arg(downNames.size() == 1 ? "holds it" : "holds them");

  return notes.join(' ');
}

QString QmitkGuiDriver::HoldKeys(const QStringList& down, const QStringList& up)
{
  return this->PressKeys(std::nullopt, QString(), {}, down, up);
}

QString QmitkGuiDriver::PerformGesture(const Gesture& gesture)
{
  auto* widget = this->GetWidgetForInput(gesture.WidgetId);

  if (gesture.Points.empty())
    RejectInput("A gesture needs at least one point.");

  if (gesture.DoubleClick && !(gesture.Press && gesture.Release))
    RejectInput("A double-click presses and releases the mouse button itself.");

  const PopupsClosingOnInput popupsClosing(widget);

  const auto ratio = widget->devicePixelRatioF();

  // Positions in the widget as the mouse reports them.
  std::vector<QPoint> path;
  QPointF previous;

  for (const auto& point : gesture.Points)
  {
    const auto position = FromScreenshot(widget, gesture.WidgetId, point);

    // Follow the path in steps of at most two device pixels, as a moving mouse reports it.
    if (!path.empty())
    {
      const auto steps = static_cast<int>(std::ceil(QLineF(previous, position).length() * ratio / 2.0));

      for (int step = 1; step < steps; ++step)
      {
        const auto between = (previous + (position - previous) * (static_cast<double>(step) / steps)).toPoint();

        if (between != path.back())
          path.push_back(between);
      }
    }

    if (path.empty() || position.toPoint() != path.back())
      path.push_back(position.toPoint());

    previous = position;
  }

  // A drag of the system waits for the real mouse, and the application with it.
  const bool startsDrag = gesture.Press && (!gesture.Release || std::any_of(path.begin(), path.end(), [&path](const QPoint& point) {
    return (point - path.front()).manhattanLength() >= QApplication::startDragDistance();
  }));

  if (startsDrag)
  {
    if (const auto item = FindDraggableItem(widget, path.front()); item.isValid())
    {
      Refuse(QString("A drag from the item \"%1\" would start the drag and drop of the system, which waits for the real "
        "mouse and keeps the application from answering. Use drop (POST /gui/drop) to drop items of a list, tree "
        "or table.").arg(GetItemPath(item)));
    }

    if (widget->window()->windowType() == Qt::Popup && qobject_cast<QAbstractSlider*>(widget->childAt(path.front())) == nullptr && qobject_cast<QAbstractSlider*>(widget) == nullptr)
    {
      Refuse(QString("A drag inside a popup may start the drag and drop of the system, which waits for the real mouse "
        "and keeps the application from answering. Use drop (POST /gui/drop) for items of a list, tree or table; "
        "other things cannot be dragged there."));
    }
  }

  const QPointer<QWidget> target(widget);
  const auto button = gesture.Button;
  const auto modifiers = gesture.Modifiers;
  const auto doubleClick = gesture.DoubleClick;
  const auto press = gesture.Press;

  // A gesture that only moves the mouse has no button to release.
  const auto release = gesture.Release && (press || QmitkGuiInput::GetHeldButtons().testFlag(button));

  // Like the hand of a user, the mouse arrives before it presses, and the
  // application has a moment to react to it: controls decide by the position
  // of the mouse what a press will do, like a border that resizes.
  Post(widget, [target, path, modifiers]() {
    if (target != nullptr)
      MoveMouseOnto(target, path.front(), modifiers);
  });

  Post(widget, [target, path, button, modifiers, doubleClick, press, release]() {
    if (target == nullptr)
      return;

    if (press && button == Qt::RightButton)
      MoveNextMenuTo(target->mapToGlobal(path.back()));

    if (press && release && path.size() == 1)
    {
      if (target != nullptr)
        QmitkGuiInput::Click(target, path.front(), button, modifiers, doubleClick);

      return;
    }

    if (press && target != nullptr)
      QmitkGuiInput::PressMouse(target, path.front(), button, modifiers);

    for (std::size_t i = 1; i < path.size() && target != nullptr; ++i)
      QmitkGuiInput::MoveMouse(target, path[i], modifiers);

    if (release && target != nullptr)
      QmitkGuiInput::ReleaseMouse(target, path.back(), button, modifiers);

    if (doubleClick && target != nullptr)
      QmitkGuiInput::Click(target, path.back(), button, modifiers, true);
  }, HoverMilliseconds);

  const auto first = QString("(%1, %2)").arg(gesture.Points.front().x()).arg(gesture.Points.front().y());
  const auto last = QString("(%1, %2)").arg(gesture.Points.back().x()).arg(gesture.Points.back().y());

  if (press && !release)
    return QString("Pressed the mouse button on [%1] at %2 and hold it at %3.").arg(gesture.WidgetId).arg(first, last);

  if (!press && release)
    return QString("Moved the mouse over [%1] to %2 and released the mouse button there.").arg(gesture.WidgetId).arg(last);

  if (!press)
    return QString("Moved the mouse over [%1] to %2.").arg(gesture.WidgetId).arg(last);

  return gesture.Points.size() == 1
    ? QString("%1 [%2] at %3.").arg(GetClickName(button, doubleClick)).arg(gesture.WidgetId).arg(first)
    : QString("Dragged over [%1] along %2 points.").arg(gesture.WidgetId).arg(gesture.Points.size());
}

QString QmitkGuiDriver::Drop(int sourceId, const QString& item, int targetId, const QString& targetItem, std::optional<QPointF> point,
                             DropPlace place, Qt::DropActions actions)
{
  auto* source = qobject_cast<QAbstractItemView*>(this->GetWidgetForInput(sourceId));

  if (source == nullptr)
    Refuse(QString("[%1] is no list, tree or table. Dragging anything else is not supported.").arg(sourceId));

  if (!source->dragEnabled() || source->model() == nullptr)
    Refuse(QString("[%1] does not let its items be dragged.").arg(sourceId));

  // A press on an item drags the selection if the item is part of it, else the item alone.
  auto indexes = GetSelectedDraggableItems(source);
  QString dragged = "the selected items";

  if (!item.isEmpty())
  {
    const auto index = FindItem(source, item);

    if (!index.isValid())
      Refuse(QString("[%1] has no item \"%2\".").arg(sourceId).arg(item));

    if (!index.flags().testFlag(Qt::ItemIsDragEnabled))
      Refuse(QString("The item \"%1\" cannot be dragged.").arg(GetItemPath(index)));

    if (source->selectionModel() == nullptr || !source->selectionModel()->isSelected(index))
    {
      indexes.clear();

      for (int column = 0; column < source->model()->columnCount(index.parent()); ++column)
      {
        if (const auto cell = index.siblingAtColumn(column); cell.flags().testFlag(Qt::ItemIsDragEnabled))
          indexes << cell;
      }

      dragged = QString("the item \"%1\"").arg(GetItemPath(index));
    }
  }

  if (indexes.isEmpty())
    Refuse(QString("Nothing to drag: [%1] has no selected item that can be dragged.").arg(sourceId));

  const auto offered = actions != Qt::IgnoreAction
    ? source->model()->supportedDragActions() & actions
    : source->model()->supportedDragActions();

  if (offered == Qt::IgnoreAction)
    Refuse(QString("[%1] does not offer to drag its items that way.").arg(sourceId));

  const std::shared_ptr<QMimeData> data(source->model()->mimeData(indexes));

  if (data == nullptr)
    Refuse(QString("[%1] has no data for %2.").arg(sourceId).arg(dragged));

  auto* target = this->GetWidgetForInput(targetId);

  // Without a drag of the system, a drop comes from no source that such a view could tell is itself.
  if (const auto* targetView = qobject_cast<QAbstractItemView*>(target); targetView != nullptr && targetView->dragDropMode() == QAbstractItemView::InternalMove)
  {
    Refuse(QString("[%1] takes only items that it drags itself, which only the drag and drop of the system can tell "
      "it. That waits for the real mouse, so these items cannot be moved here.").arg(targetId));
  }

  QWidget* receiver = target;
  QPoint position;
  QString destination = QString("on [%1]").arg(targetId);

  if (!targetItem.isEmpty())
  {
    auto* targetView = qobject_cast<QAbstractItemView*>(target);

    if (targetView == nullptr)
      RejectInput(QString("[%1] has no items.").arg(targetId));

    const auto index = FindItem(targetView, targetItem);

    if (!index.isValid())
      Refuse(QString("[%1] has no item \"%2\".").arg(targetId).arg(targetItem));

    if (!RevealItem(targetView, index).has_value())
      Refuse(QString("The item \"%1\" does not show.").arg(GetItemPath(index)));

    // A view tells a drop between two items from one onto an item by the distance to the border.
    const auto rect = targetView->visualRect(index);
    receiver = targetView->viewport();
    position = place == DropPlace::Above ? QPoint(rect.center().x(), rect.top() + 1)
      : place == DropPlace::Below ? QPoint(rect.center().x(), rect.bottom() - 1)
      : rect.center();

    destination = QString("%1 the item \"%2\"")
      .arg(place == DropPlace::Above ? "above" : place == DropPlace::Below ? "below" : "on")
      .arg(GetItemPath(index));
  }
  else if (point.has_value())
  {
    position = FromScreenshot(target, targetId, *point).toPoint();
    destination = QString("on [%1] at (%2, %3)").arg(targetId).arg(point->x()).arg(point->y());
  }
  else
  {
    position = this->GetClickPosition(target, targetId);
  }

  ClosePopupsOutside(receiver);

  const QPointer<QWidget> guard(receiver);

  Post(receiver, [guard, position, data, offered]() {
    if (guard == nullptr)
      return;

    const auto action = QmitkGuiInput::Drop(guard, position, data.get(), offered);

    if (action == Qt::IgnoreAction)
    {
      Remarks << "The target did not accept the drop there, so nothing was dropped.";
    }
    else if (action == Qt::MoveAction)
    {
      Remarks << "The target took the drop as a move. After a drag of the system, a list, tree or table removes "
        "the items it moved away, unless the target moved them itself; that is not done here.";
    }
    else
    {
      Remarks << QString("The target took the drop as a %1.").arg(GetDropActionName(action));
    }
  });

  QStringList offeredNames;

  for (const auto action : { Qt::CopyAction, Qt::MoveAction, Qt::LinkAction })
  {
    if (offered.testFlag(action))
      offeredNames << GetDropActionName(action);
  }

  return QString("Dragged %1 of [%2] and dropped %3 %4, offering to %5.")
    .arg(dragged).arg(sourceId).arg(dragged == "the selected items" ? "them" : "it").arg(destination)
    .arg(offeredNames.join(" or "));
}

QString QmitkGuiDriver::Hover(int id, bool leave, const QString& item)
{
  auto* widget = this->GetWidget(id);

  // The mouse can leave a window that a dialog blocks, but nothing there notices it coming in.
  if (!leave)
    RefuseIfBlockedByDialog(widget);

  auto position = FindVisiblePoint(widget);
  QString itemPath;

  if (!item.isEmpty())
  {
    auto* itemView = qobject_cast<QAbstractItemView*>(widget);

    if (itemView == nullptr)
      RejectInput(QString("[%1] has no items.").arg(id));

    const auto index = FindItem(itemView, item);

    if (!index.isValid())
      Refuse(QString("[%1] has no item \"%2\".").arg(id).arg(item));

    itemPath = GetItemPath(index);
    position = RevealItem(itemView, index);
    widget = itemView->viewport();

    if (!position.has_value())
      Refuse(QString("The item \"%1\" does not show.").arg(itemPath));
  }

  if (!leave && !position.has_value())
    Refuse(QString("[%1] does not show: it is scrolled out of sight or has no size.").arg(id));

  // While a menu is open, it has the mouse to itself.
  ClosePopupsOutside(widget);

  const QPointer<QWidget> target(widget);

  Post(widget, [target, leave, position]() {
    if (target == nullptr)
      return;

    if (leave)
    {
      QmitkGuiInput::LeaveWindow(target);
    }
    else
    {
      MoveMouseOnto(target, *position);
    }
  });

  if (leave)
    return QString("Moved the mouse out of the window of [%1].").arg(id);

  return itemPath.isEmpty()
    ? QString("Moved the mouse onto [%1].").arg(id)
    : QString("Moved the mouse onto the item \"%1\".").arg(itemPath);
}

QString QmitkGuiDriver::ShowToolTip(int id, const QString& item, std::optional<QPointF> point)
{
  // Not GetWidgetForInput(): tool tips show on disabled widgets too.
  auto* widget = this->GetWidget(id);
  RefuseIfBlockedByDialog(widget);

  QWidget* target = widget;
  QPoint position;
  QString place = QString("[%1]").arg(id);

  if (!item.isEmpty())
  {
    auto* itemView = qobject_cast<QAbstractItemView*>(widget);

    if (itemView == nullptr)
      RejectInput(QString("[%1] has no items.").arg(id));

    const auto index = FindItem(itemView, item);

    if (!index.isValid())
      Refuse(QString("[%1] has no item \"%2\".").arg(id).arg(item));

    place = QString("the item \"%1\"").arg(GetItemPath(index));
    const auto itemPosition = RevealItem(itemView, index);

    if (!itemPosition.has_value())
      Refuse(QString("%1 does not show.").arg(place));

    target = itemView->viewport();
    position = *itemPosition;
  }
  else if (point.has_value())
  {
    position = FromScreenshot(widget, id, *point).toPoint();
    place = QString("[%1] at (%2, %3)").arg(id).arg(point->x()).arg(point->y());

    // The mouse rests on the innermost widget there, a disabled one included.
    if (auto* child = widget->childAt(position); child != nullptr)
    {
      position = child->mapFrom(widget, position);
      target = child;
    }
  }
  else
  {
    const auto visiblePoint = FindVisiblePoint(widget);

    if (!visiblePoint.has_value())
      Refuse(QString("[%1] does not show: it is scrolled out of sight or has no size.").arg(id));

    position = *visiblePoint;
  }

  ClosePopupsOutside(target);

  // Some widgets set their tool tip while the mouse moves over them.
  MoveMouseOnto(target, position);
  RemoveToolTip();

  // Not posted: a tool tip opens no dialog, and it shows only until the mouse moves on.
  QHelpEvent event(QEvent::ToolTip, position, target->mapToGlobal(position));
  QApplication::sendEvent(target, &event);

  // Not QToolTip::isVisible(): a tool tip can be on its way to the screen yet.
  const auto text = QmitkWidgetInspector::GetPlainText(QToolTip::text());

  RemoveToolTip();

  return text.isEmpty()
    ? QString("Moved the mouse onto %1. No tool tip shows there.").arg(place)
    : QString("Moved the mouse onto %1. The tool tip reads: \"%2\"").arg(place).arg(text);
}

QString QmitkGuiDriver::Scroll(int id, int steps, Qt::KeyboardModifiers modifiers)
{
  auto* widget = this->GetWidgetForInput(id);

  if (steps == 0)
    RejectInput("Expected a number of steps other than 0.");

  const auto position = FindVisiblePoint(widget);

  if (!position.has_value())
    Refuse(QString("[%1] does not show: it is scrolled out of sight or has no size.").arg(id));

  ClosePopupsOutside(widget);

  const QPointer<QWidget> target(widget);

  Post(widget, [target, position, steps, modifiers]() {
    if (target != nullptr)
      QmitkGuiInput::TurnWheel(target, *position, steps, modifiers);
  });

  return QString("Turned the mouse wheel over [%1] by %2 %3.").arg(id).arg(steps).arg(std::abs(steps) == 1 ? "step" : "steps");
}

QmitkGuiDriver::ClipboardContent QmitkGuiDriver::ReadClipboard() const
{
  ClipboardContent content;
  const auto* mimeData = QGuiApplication::clipboard()->mimeData();

  if (mimeData == nullptr)
    return content;

  for (const auto& format : mimeData->formats())
    content.Formats.emplace_back(format, mimeData->data(format));

  if (mimeData->hasImage())
    content.Image = qvariant_cast<QImage>(mimeData->imageData());

  content.Text = mimeData->text();
  return content;
}

QString QmitkGuiDriver::WriteClipboard(const ClipboardContent& content)
{
  auto* clipboard = QGuiApplication::clipboard();

  if (content.Formats.empty() && content.Image.isNull())
  {
    clipboard->clear();
    return "Emptied the clipboard.";
  }

  auto mimeData = std::make_unique<QMimeData>();

  for (const auto& [format, data] : content.Formats)
    mimeData->setData(format, data);

  // Last, as the image is one of the formats, in a form of its own.
  if (!content.Image.isNull())
    mimeData->setImageData(content.Image);

  clipboard->setMimeData(mimeData.release());

  return QString("Put %1 %2 on the clipboard%3.")
    .arg(content.Formats.size())
    .arg(content.Formats.size() == 1 ? "format" : "formats")
    .arg(content.Image.isNull() ? "" : " and an image");
}

QImage QmitkGuiDriver::TakeScreenshot(int id, bool grid)
{
  auto* widget = this->GetWidget(id);

  // A pending update would show the scene as it was before the last action.
  if (auto* renderWindow = qobject_cast<QmitkRenderWindow*>(widget); renderWindow != nullptr)
    mitk::RenderingManager::GetInstance()->ForceImmediateUpdate(renderWindow->GetVtkRenderWindow());

  auto image = widget->grab().toImage();
  image.setDevicePixelRatio(1.0);
  const auto scale = GetScreenshotScale(image.size());

  if (scale < 1.0)
    image = image.scaled(qRound(image.width() * scale), qRound(image.height() * scale), Qt::KeepAspectRatio, Qt::SmoothTransformation);

  if (grid)
    DrawGrid(image);

  return image;
}
