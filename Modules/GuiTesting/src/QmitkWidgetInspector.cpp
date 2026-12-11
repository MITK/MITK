/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkWidgetInspector.h>

#include <QmitkLevelWindowWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkSliderLevelWindowWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkLevelWindowManager.h>
#include <mitkSliceNavigationController.h>

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTableView>
#include <QTextDocumentFragment>
#include <QTextEdit>
#include <QToolBar>
#include <QToolBox>
#include <QToolButton>
#include <QTreeView>
#include <QWidgetAction>

#include <algorithm>
#include <functional>

namespace
{
  // BlueBerry's object names for the widgets that make up a view folder.
  const QString ViewFormName = "ViewForm";
  const QString ViewFormContentName = "ViewFormContentFrame";
  const QString PartPaneName = "PartPaneControl";
  const QString TabCloseButtonName = "TabCloseButton";

  constexpr int MaxTreeLines = 400;
  constexpr int MaxListedItems = 200;
  constexpr int MaxSnapshotItems = 40;
  constexpr int MaxSnapshotLength = 400;
  constexpr int MaxFingerprintItems = 1000;
  constexpr int MaxColumns = 8;

  /**
   * One line of at most the given length. Runs of spaces stay as they are:
   * a name with two spaces in a row is something a listing has to show, and
   * an item is found by its name as listed.
   */
  QString Abbreviate(const QString& text, qsizetype maxLength)
  {
    auto line = text;
    line.replace(QRegularExpression("[\\r\\n\\t]+"), " ");
    line = line.trimmed();

    return line.size() > maxLength
      ? line.left(maxLength) + "..."
      : line;
  }

  QString PlainText(const QString& text)
  {
    if (!Qt::mightBeRichText(text))
      return text;

    // What is left of an image is no text.
    return QTextDocumentFragment::fromHtml(text).toPlainText().remove(QChar::ObjectReplacementCharacter);
  }

  QString Quote(const QString& text, qsizetype maxLength = 120)
  {
    return '"' + Abbreviate(text, maxLength).replace('"', '\'') + '"';
  }

  QString GetKind(const QWidget* widget)
  {
    if (qobject_cast<const QFileDialog*>(widget) != nullptr)
      return "file dialog";

    if (qobject_cast<const QDialog*>(widget) != nullptr)
      return "dialog";

    if (qobject_cast<const QMenu*>(widget) != nullptr)
      return "menu";

    if (qobject_cast<const QMenuBar*>(widget) != nullptr)
      return "menu bar";

    if (qobject_cast<const QToolBar*>(widget) != nullptr)
      return "tool bar";

    if (qobject_cast<const QCheckBox*>(widget) != nullptr)
      return "checkbox";

    if (qobject_cast<const QRadioButton*>(widget) != nullptr)
      return "radio button";

    if (qobject_cast<const QAbstractButton*>(widget) != nullptr)
      return "button";

    if (qobject_cast<const QComboBox*>(widget) != nullptr)
      return "dropdown";

    if (qobject_cast<const QAbstractSpinBox*>(widget) != nullptr)
      return "number field";

    if (qobject_cast<const QAbstractSlider*>(widget) != nullptr && qobject_cast<const QScrollBar*>(widget) == nullptr)
      return "slider";

    if (qobject_cast<const QLineEdit*>(widget) != nullptr)
      return "text field";

    if (const auto* textEdit = qobject_cast<const QTextEdit*>(widget); textEdit != nullptr)
      return textEdit->isReadOnly() ? "text" : "text area";

    if (const auto* plainTextEdit = qobject_cast<const QPlainTextEdit*>(widget); plainTextEdit != nullptr)
      return plainTextEdit->isReadOnly() ? "text" : "text area";

    if (qobject_cast<const QTabBar*>(widget) != nullptr)
      return "tabs";

    if (qobject_cast<const QGroupBox*>(widget) != nullptr)
      return "group";

    if (const auto* label = qobject_cast<const QLabel*>(widget); label != nullptr && !PlainText(label->text()).trimmed().isEmpty())
      return "label";

    if (qobject_cast<const QProgressBar*>(widget) != nullptr)
      return "progress bar";

    if (qobject_cast<const QTreeView*>(widget) != nullptr)
      return "tree";

    if (qobject_cast<const QTableView*>(widget) != nullptr)
      return "table";

    if (qobject_cast<const QAbstractItemView*>(widget) != nullptr)
      return "list";

    if (qobject_cast<const QmitkRenderWindow*>(widget) != nullptr)
      return "render window";

    if (qobject_cast<const QmitkSliderLevelWindowWidget*>(widget) != nullptr)
      return "level window";

    // A container or picture is no control, but what its tool tip says is for the user.
    if (!widget->isWindow() && !widget->toolTip().isEmpty())
      return "area";

    return QString();
  }

  /** Whether a listing shows the widget together with what is inside it. */
  bool IsListedWithContent(const QWidget* widget)
  {
    // Render windows hold their menu bars while the mouse is over them.
    return qobject_cast<const QGroupBox*>(widget) != nullptr
      || qobject_cast<const QToolBar*>(widget) != nullptr
      || qobject_cast<const QmitkRenderWindow*>(widget) != nullptr
      || GetKind(widget) == "area";
  }

  /** Whether listings and snapshots leave the widget and its content out. */
  bool IsLeftOut(const QWidget* widget)
  {
    // The status bar follows the mouse, so the application would never look settled.
    return qobject_cast<const QStatusBar*>(widget) != nullptr;
  }

  /**
   * The label of the row that holds the widget in a form of the layout or of
   * the layouts inside it, or nullptr. In a grid, that is a label directly
   * left of the widget, which is how forms are built that are not form
   * layouts.
   */
  const QLabel* FindRowLabel(const QLayout* layout, QWidget* widget)
  {
    if (layout == nullptr)
      return nullptr;

    if (const auto* form = qobject_cast<const QFormLayout*>(layout); form != nullptr)
    {
      if (const auto* label = qobject_cast<const QLabel*>(form->labelForField(widget)); label != nullptr)
        return label;
    }
    else if (const auto* grid = qobject_cast<const QGridLayout*>(layout); grid != nullptr)
    {
      if (const auto index = grid->indexOf(widget); index >= 0)
      {
        int row = 0;
        int column = 0;
        [[maybe_unused]] int rowSpan = 0;
        [[maybe_unused]] int columnSpan = 0;
        grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);

        const auto* left = column > 0 ? grid->itemAtPosition(row, column - 1) : nullptr;

        // A label that names another widget is not the label of this one.
        if (const auto* label = left != nullptr ? qobject_cast<const QLabel*>(left->widget()) : nullptr;
            label != nullptr && label->buddy() == nullptr)
        {
          return label;
        }
      }
    }

    for (int i = 0; i < layout->count(); ++i)
    {
      if (const auto* label = FindRowLabel(layout->itemAt(i)->layout(), widget); label != nullptr)
        return label;
    }

    return nullptr;
  }

  /** The text of a label as it shows: only a label that names a buddy has a mnemonic. */
  QString GetLabelText(const QLabel* label)
  {
    const auto text = PlainText(label->text());

    return label->buddy() != nullptr
      ? QmitkWidgetInspector::StripMnemonic(text)
      : text;
  }

  /** The text of the label that names the widget in a form, or that has it as its buddy. */
  QString GetFormLabel(QWidget* widget)
  {
    const auto* parent = widget->parentWidget();

    if (parent == nullptr)
      return QString();

    if (const auto* label = FindRowLabel(parent->layout(), widget); label != nullptr)
      return GetLabelText(label);

    for (const auto* label : parent->findChildren<QLabel*>(QString(), Qt::FindDirectChildrenOnly))
    {
      if (label->buddy() == widget)
        return GetLabelText(label);
    }

    return QString();
  }

  QString GetLabel(QWidget* widget)
  {
    QString label;

    if (const auto* button = qobject_cast<const QAbstractButton*>(widget); button != nullptr)
    {
      label = QmitkWidgetInspector::StripMnemonic(button->text());
    }
    else if (const auto* groupBox = qobject_cast<const QGroupBox*>(widget); groupBox != nullptr)
    {
      label = QmitkWidgetInspector::StripMnemonic(groupBox->title());
    }
    else if (const auto* textLabel = qobject_cast<const QLabel*>(widget); textLabel != nullptr)
    {
      label = GetLabelText(textLabel);
    }
    else if (const auto* lineEdit = qobject_cast<const QLineEdit*>(widget); lineEdit != nullptr)
    {
      label = lineEdit->placeholderText();
    }
    else if (const auto* menu = qobject_cast<const QMenu*>(widget); menu != nullptr)
    {
      label = QmitkWidgetInspector::StripMnemonic(menu->title());
    }
    else if (widget->isWindow() || qobject_cast<const QToolBar*>(widget) != nullptr)
    {
      label = widget->windowTitle();
    }

    if (label.trimmed().isEmpty())
      label = widget->accessibleName();

    if (label.trimmed().isEmpty() && qobject_cast<const QLabel*>(widget) == nullptr)
      label = GetFormLabel(widget);

    // An area has nothing else to be named by, and its tool tip is listed anyway.
    if (label.trimmed().isEmpty() && GetKind(widget) != "area")
      label = PlainText(widget->toolTip());

    // The button Qt adds to a tool bar that is too narrow for all of its buttons.
    if (label.trimmed().isEmpty() && widget->objectName() == "qt_toolbar_ext_button")
      label = "Buttons that do not fit into the tool bar";

    // Containers without a kind are left out of the listing, so the controls
    // of a composite widget, like the spin box and slider of a slice
    // navigation widget, carry its name instead.
    for (auto* ancestor = widget->parentWidget(); label.trimmed().isEmpty() && ancestor != nullptr && !ancestor->isWindow() && GetKind(ancestor).isEmpty(); ancestor = ancestor->parentWidget())
      label = ancestor->accessibleName();

    return label.trimmed();
  }

  /** The columns of an item view that a listing shows. */
  std::vector<int> GetListedColumns(const QAbstractItemView* itemView)
  {
    const auto* model = itemView->model();
    const auto columnCount = model->columnCount(itemView->rootIndex());
    std::vector<int> columns;

    if (const auto* tableView = qobject_cast<const QTableView*>(itemView); tableView != nullptr)
    {
      for (int column = 0; column < columnCount && static_cast<int>(columns.size()) < MaxColumns; ++column)
      {
        if (!tableView->isColumnHidden(column))
          columns.push_back(column);
      }
    }
    else if (const auto* treeView = qobject_cast<const QTreeView*>(itemView); treeView != nullptr)
    {
      // Without a header, further columns mostly hold icons, not text.
      const auto shownColumns = treeView->isHeaderHidden() ? 1 : columnCount;

      for (int column = 0; column < shownColumns && static_cast<int>(columns.size()) < MaxColumns; ++column)
      {
        if (!treeView->isColumnHidden(column))
          columns.push_back(column);
      }
    }
    else if (const auto* listView = qobject_cast<const QListView*>(itemView); listView != nullptr)
    {
      columns.push_back(listView->modelColumn());
    }

    if (columns.empty())
      columns.push_back(0);

    return columns;
  }

  bool IsRowHidden(const QAbstractItemView* itemView, int row, const QModelIndex& parent)
  {
    if (const auto* treeView = qobject_cast<const QTreeView*>(itemView); treeView != nullptr)
      return treeView->isRowHidden(row, parent);

    if (const auto* tableView = qobject_cast<const QTableView*>(itemView); tableView != nullptr)
      return tableView->isRowHidden(row);

    if (const auto* listView = qobject_cast<const QListView*>(itemView); listView != nullptr)
      return listView->isRowHidden(row);

    return false;
  }

  QString GetRowText(const QAbstractItemModel* model, int row, const QModelIndex& parent, const std::vector<int>& columns)
  {
    QStringList cells;

    for (const auto column : columns)
    {
      const auto cell = model->index(row, column, parent);
      auto text = cell.data(Qt::DisplayRole).toString();
      const auto checkState = cell.data(Qt::CheckStateRole);

      // As the view draws it: models also answer with a bool, which reads as partially checked.
      if (checkState.isValid())
      {
        const auto state = checkState.toInt();
        text = (state == Qt::Checked ? "[x] " : state == Qt::PartiallyChecked ? "[-] " : "[ ] ") + text;
      }

      cells << Abbreviate(text, 120);
    }

    return cells.join(" | ");
  }

  /** What a row shows that draws itself with a widget instead of the text of its item. */
  QString GetItemWidgetText(const QAbstractItemView* itemView, const QModelIndex& index)
  {
    const auto* widget = itemView->indexWidget(index);

    if (widget == nullptr)
      return QString();

    auto labels = widget->findChildren<const QLabel*>();

    if (const auto* label = qobject_cast<const QLabel*>(widget); label != nullptr)
      labels.prepend(label);

    QStringList texts;

    for (const auto* label : labels)
    {
      if (const auto text = PlainText(label->text()).trimmed(); !text.isEmpty())
        texts << text;
    }

    return Abbreviate(texts.join(" "), 120);
  }

  /** The column titles of a table, or of a tree that shows them; empty otherwise. */
  QString GetHeaderText(const QAbstractItemView* itemView, const std::vector<int>& columns)
  {
    const QHeaderView* header = nullptr;

    if (const auto* tableView = qobject_cast<const QTableView*>(itemView); tableView != nullptr)
    {
      header = tableView->horizontalHeader();
    }
    else if (const auto* treeView = qobject_cast<const QTreeView*>(itemView); treeView != nullptr)
    {
      header = treeView->header();
    }

    if (header == nullptr || header->isHidden() || (columns.size() < 2 && qobject_cast<const QTreeView*>(itemView) != nullptr))
      return QString();

    QStringList titles;

    for (const auto column : columns)
    {
      auto title = Abbreviate(itemView->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString(), 60);

      if (const auto toolTip = PlainText(itemView->model()->headerData(column, Qt::Horizontal, Qt::ToolTipRole).toString()); !toolTip.isEmpty())
        title += " (tooltip: " + Quote(toolTip) + ')';

      titles << title;
    }

    return titles.join(" | ");
  }

  /** What the row header of a table shows for a row, if it shows more than the number of the row. */
  QString GetRowHeaderText(const QAbstractItemView* itemView, int row, const QModelIndex& parent)
  {
    const auto* tableView = qobject_cast<const QTableView*>(itemView);

    if (tableView == nullptr || parent.isValid() || tableView->verticalHeader()->isHidden())
      return QString();

    const auto* model = itemView->model();
    QString text;

    if (const auto title = model->headerData(row, Qt::Vertical, Qt::DisplayRole).toString(); title != QString::number(row + 1))
      text += " row header: " + Quote(title, 60);

    if (const auto toolTip = PlainText(model->headerData(row, Qt::Vertical, Qt::ToolTipRole).toString()); !toolTip.isEmpty())
      text += " row header tooltip: " + Quote(toolTip);

    return text;
  }

  void DescribeItems(const QWidget* view, int depth, QStringList& lines, int maxItems)
  {
    const auto* itemView = qobject_cast<const QAbstractItemView*>(view);
    const auto* model = itemView != nullptr ? itemView->model() : nullptr;

    if (model == nullptr)
      return;

    const auto* treeView = qobject_cast<const QTreeView*>(view);
    const auto* selection = itemView->selectionModel();
    const auto columns = GetListedColumns(itemView);
    int count = 0;

    if (const auto header = GetHeaderText(itemView, columns); !header.isEmpty())
      lines << QString(2 * depth, ' ') + "columns: " + header;

    std::function<void(const QModelIndex&, int)> addRows = [&](const QModelIndex& parent, int level) {
      for (int row = 0; row < model->rowCount(parent) && count < maxItems; ++row)
      {
        if (IsRowHidden(itemView, row, parent))
          continue;

        ++count;

        const auto index = model->index(row, 0, parent);
        auto rowText = GetRowText(model, row, parent, columns);

        if (rowText.trimmed().isEmpty())
          rowText = GetItemWidgetText(itemView, index);

        auto line = QString(2 * level, ' ') + "- " + rowText + GetRowHeaderText(itemView, row, parent);

        // Views mark items by their font, like the open views in the View Navigator.
        if (const auto font = index.data(Qt::FontRole); font.canConvert<QFont>() && font.value<QFont>().bold())
          line += " (bold)";

        if (selection != nullptr && selection->rowIntersectsSelection(row, parent))
          line += " (selected)";

        const bool isExpanded = treeView != nullptr && treeView->isExpanded(index);

        if (treeView != nullptr && !isExpanded && model->hasChildren(index))
          line += " (collapsed)";

        // What hovering over the item shows, unless it only repeats the item.
        if (const auto toolTip = PlainText(index.data(Qt::ToolTipRole).toString());
            !toolTip.isEmpty() && toolTip != index.data(Qt::DisplayRole).toString())
        {
          line += QString(" tooltip: \"%1\"").arg(Abbreviate(toolTip, 120));
        }

        lines << line;

        if (isExpanded)
          addRows(index, level + 1);
      }
    };

    addRows(itemView->rootIndex(), depth);

    if (count >= maxItems)
      lines << QString(2 * depth, ' ') + "- ...";
  }

  /**
   * BlueBerry does not put a view into its tab group but places it over the
   * group's content area, so the group is found by position.
   */
  QWidget* GetViewForm(const QWidget* pane)
  {
    const auto* mainWindow = pane->window();
    const auto center = pane->mapToGlobal(pane->rect().center());

    for (auto* form : mainWindow->findChildren<QWidget*>(ViewFormName))
    {
      if (!form->isVisible())
        continue;

      const auto* frame = form->findChild<QWidget*>(ViewFormContentName, Qt::FindDirectChildrenOnly);

      if (frame != nullptr && QRect(frame->mapToGlobal(QPoint(0, 0)), frame->size()).contains(center))
        return form;
    }

    return nullptr;
  }

  /** The edit fields an item view opened over its items. */
  std::vector<QWidget*> GetItemEditors(const QAbstractItemView* itemView)
  {
    std::vector<QWidget*> editors;

    for (auto* child : itemView->viewport()->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
    {
      if (child->isVisible() && !GetKind(child).isEmpty())
        editors.push_back(child);
    }

    return editors;
  }

  /** The widget that shows a widget action in the menu, like a slider, or nullptr. */
  QWidget* GetActionWidget(const QMenu* menu, QAction* action)
  {
    if (qobject_cast<const QWidgetAction*>(action) == nullptr)
      return nullptr;

    auto* widget = menu->childAt(menu->actionGeometry(action).center());

    while (widget != nullptr && widget->parentWidget() != menu)
      widget = widget->parentWidget();

    return widget;
  }

  QString DescribeRenderWindow(QmitkRenderWindow* renderWindow)
  {
    auto* renderer = renderWindow->GetRenderer();

    if (renderer == nullptr)
      return QString();

    const auto direction = renderer->GetMapperID() == mitk::BaseRenderer::Standard3D
      ? QString("3D")
      : QString(renderWindow->GetSliceNavigationController()->GetViewDirectionAsString());

    return QString("%1, %2").arg(QString::fromStdString(renderer->GetName()), direction);
  }

  /** The close button of a tab, or nullptr. */
  QWidget* GetCloseButton(const QTabBar* tabBar, int tab)
  {
    for (const auto side : { QTabBar::RightSide, QTabBar::LeftSide })
    {
      auto* button = tabBar->tabButton(tab, side);

      if (button != nullptr && button->isVisible() && button->objectName() == TabCloseButtonName)
        return button;
    }

    return nullptr;
  }

  QString DescribeLevelWindow(const mitk::LevelWindowManager* manager)
  {
    const auto* node = manager->GetCurrentNode();

    if (node == nullptr || manager->GetLevelWindowProperty().IsNull())
      return " (no image)";

    const auto& levelWindow = manager->GetLevelWindow();

    auto text = QString(" %1 center=%2 span=%3 range=%4..%5")
      .arg(Quote(QString::fromStdString(node->GetName())))
      .arg(levelWindow.GetLevel())
      .arg(levelWindow.GetWindow())
      .arg(levelWindow.GetRangeMin())
      .arg(levelWindow.GetRangeMax());

    switch (manager->GetMode())
    {
      case mitk::LevelWindowManager::Mode::TopMostImage:
        text += " (follows the topmost visible image";
        break;

      case mitk::LevelWindowManager::Mode::SelectedImage:
        text += " (follows the selected image";
        break;

      case mitk::LevelWindowManager::Mode::ExplicitImage:
        text += " (pinned to this image";
        break;
    }

    if (levelWindow.IsFixed())
      text += ", slider fixed";

    return text + ')';
  }

  bool IsPopup(const QWidget* widget)
  {
    const auto type = widget->windowType();
    return type == Qt::Popup || type == Qt::ToolTip;
  }

  /** Where the window is on screen with its frame, which the window system draws. */
  QString DescribeFrame(const QWidget* window)
  {
    const auto frame = window->frameGeometry();
    auto text = QString(" frame: %1 x %2 at (%3, %4)").arg(frame.width()).arg(frame.height()).arg(frame.x()).arg(frame.y());

    if (window->isFullScreen())
    {
      text += " (full screen)";
    }
    else if (window->isMaximized())
    {
      text += " (maximized)";
    }
    else if (window->isMinimized())
    {
      text += " (minimized)";
    }

    return text;
  }

  QStringList GetEntries(const QMenuBar* menuBar)
  {
    QStringList entries;

    for (const auto* action : menuBar->actions())
    {
      if (!action->isSeparator() && action->isVisible())
        entries << QmitkWidgetInspector::StripMnemonic(action->text()) + (action->isEnabled() ? "" : " (disabled)");
    }

    return entries;
  }
}

QmitkWidgetInspector::QmitkWidgetInspector()
  : m_NextId(1)
{
}

QString QmitkWidgetInspector::GetPlainText(const QString& text)
{
  return PlainText(text);
}

QString QmitkWidgetInspector::StripMnemonic(const QString& text)
{
  QString stripped;
  stripped.reserve(text.size());

  for (qsizetype i = 0; i < text.size(); ++i)
  {
    if (text[i] != '&')
    {
      stripped += text[i];
    }
    else if (i + 1 < text.size() && text[i + 1] == '&')
    {
      stripped += '&';
      ++i;
    }
  }

  return stripped;
}

QWidget* QmitkWidgetInspector::GetMainWindow()
{
  for (auto* widget : QApplication::topLevelWidgets())
  {
    if (qobject_cast<QMainWindow*>(widget) != nullptr && widget->isVisible())
      return widget;
  }

  return nullptr;
}

int QmitkWidgetInspector::GetId(QWidget* widget)
{
  if (const auto existing = m_Ids.find(widget); existing != m_Ids.end())
    return existing.value();

  const auto id = m_NextId++;
  m_Ids[widget] = id;
  m_Widgets[id] = widget;

  // Also keeps a later widget at the same address from taking over the id.
  QObject::connect(widget, &QObject::destroyed, &m_Context, [this, widget, id]() {
    m_Ids.remove(widget);
    m_Widgets.erase(id);
  });

  return id;
}

QWidget* QmitkWidgetInspector::Find(int id) const
{
  const auto entry = m_Widgets.find(id);

  if (entry == m_Widgets.end() || entry->second == nullptr)
    return nullptr;

  QWidget* widget = entry->second;

  return widget->isVisible()
    ? widget
    : nullptr;
}

QString QmitkWidgetInspector::Describe(QWidget* widget)
{
  auto kind = GetKind(widget);

  if (kind.isEmpty())
    kind = widget->isWindow() ? (IsPopup(widget) ? "popup" : "window") : "widget";

  QString text = QString("[%1] %2").arg(this->GetId(widget)).arg(kind);

  // Named after the image it adjusts, as its tool tip follows the mouse.
  if (auto* levelWindow = qobject_cast<QmitkSliderLevelWindowWidget*>(widget); levelWindow != nullptr)
    return text + DescribeLevelWindow(levelWindow->GetManager());

  const auto label = GetLabel(widget);

  // Labels carry messages, like the question of a message box, so keep more of them.
  if (!label.isEmpty())
    text += ' ' + Quote(label, qobject_cast<const QLabel*>(widget) != nullptr ? 500 : 120);

  QStringList states;

  if (const auto* comboBox = qobject_cast<const QComboBox*>(widget); comboBox != nullptr)
  {
    text += " value=" + Quote(comboBox->currentText());

    QStringList options;

    for (int i = 0; i < std::min(comboBox->count(), 15); ++i)
      options << comboBox->itemText(i);

    if (comboBox->count() > 15)
      options << "...";

    text += " options: " + Abbreviate(options.join(", "), 300);

    if (comboBox->isEditable())
      states << "editable";
  }
  else if (const auto* doubleSpinBox = qobject_cast<const QDoubleSpinBox*>(widget); doubleSpinBox != nullptr)
  {
    text += QString(" value=%1 range=%2..%3").arg(doubleSpinBox->value()).arg(doubleSpinBox->minimum()).arg(doubleSpinBox->maximum());
  }
  else if (const auto* spinBox = qobject_cast<const QSpinBox*>(widget); spinBox != nullptr)
  {
    text += QString(" value=%1 range=%2..%3").arg(spinBox->value()).arg(spinBox->minimum()).arg(spinBox->maximum());
  }
  else if (const auto* otherSpinBox = qobject_cast<const QAbstractSpinBox*>(widget); otherSpinBox != nullptr)
  {
    text += " value=" + Quote(otherSpinBox->text());
  }
  else if (const auto* slider = qobject_cast<const QAbstractSlider*>(widget); slider != nullptr)
  {
    text += QString(" value=%1 range=%2..%3").arg(slider->value()).arg(slider->minimum()).arg(slider->maximum());
  }
  else if (const auto* lineEdit = qobject_cast<const QLineEdit*>(widget); lineEdit != nullptr)
  {
    text += " value=" + Quote(lineEdit->echoMode() == QLineEdit::Normal ? lineEdit->text() : QString("(hidden)"));

    if (lineEdit->isReadOnly())
      states << "read-only";
  }
  else if (const auto* textEdit = qobject_cast<const QTextEdit*>(widget); textEdit != nullptr)
  {
    text += " value=" + Quote(textEdit->toPlainText());
  }
  else if (const auto* plainTextEdit = qobject_cast<const QPlainTextEdit*>(widget); plainTextEdit != nullptr)
  {
    text += " value=" + Quote(plainTextEdit->toPlainText());
  }
  else if (const auto* tabBar = qobject_cast<const QTabBar*>(widget); tabBar != nullptr)
  {
    QStringList tabs;

    for (int i = 0; i < tabBar->count(); ++i)
    {
      auto tab = (i == tabBar->currentIndex() ? "*" : "") + StripMnemonic(tabBar->tabText(i));

      if (auto* closeButton = GetCloseButton(tabBar, i); closeButton != nullptr)
        tab += QString(" [close: %1]").arg(this->GetId(closeButton));

      tabs << tab;
    }

    text += ": " + tabs.join(", ");

    // For a tab group of views, the content of the shown view, so that a
    // report about switching tabs tells where to look next.
    if (const auto* form = widget->parentWidget(); form != nullptr && form->objectName() == ViewFormName)
    {
      for (auto* pane : widget->window()->findChildren<QWidget*>(PartPaneName))
      {
        if (pane->isVisible() && GetViewForm(pane) == form)
          text += QString(" -> content [%1]").arg(this->GetId(pane));
      }
    }
  }
  else if (const auto* menuBar = qobject_cast<const QMenuBar*>(widget); menuBar != nullptr)
  {
    text += ": " + GetEntries(menuBar).join(", ");
  }
  else if (const auto* progressBar = qobject_cast<const QProgressBar*>(widget); progressBar != nullptr)
  {
    text += QString(" value=%1 of %2").arg(progressBar->value()).arg(progressBar->maximum());
  }
  else if (auto* renderWindow = qobject_cast<QmitkRenderWindow*>(widget); renderWindow != nullptr)
  {
    text += " (" + DescribeRenderWindow(renderWindow) + ')';
  }

  if (const auto* checkBox = qobject_cast<const QCheckBox*>(widget); checkBox != nullptr && checkBox->checkState() == Qt::PartiallyChecked)
  {
    states << "partially checked";
  }
  else if (const auto* button = qobject_cast<const QAbstractButton*>(widget); button != nullptr && button->isCheckable())
  {
    states << (button->isChecked() ? "checked" : "unchecked");
  }

  if (const auto* toolButton = qobject_cast<const QToolButton*>(widget); toolButton != nullptr && toolButton->menu() != nullptr)
    states << "has a menu";

  // The headers of a tool box are buttons that it keeps to itself, so the one of the open page is told by its text.
  if (const auto* toolBox = qobject_cast<const QToolBox*>(widget->parentWidget()); toolBox != nullptr && widget->inherits("QToolBoxButton"))
    states << (toolBox->itemText(toolBox->currentIndex()) == qobject_cast<const QAbstractButton*>(widget)->text() ? "open" : "closed");

  if (const auto* groupBox = qobject_cast<const QGroupBox*>(widget); groupBox != nullptr && groupBox->isCheckable())
    states << (groupBox->isChecked() ? "checked" : "unchecked");

  if (widget->isWindow() && widget->isModal())
    states << "modal";

  if (!widget->isEnabled())
    states << "disabled";

  if (!states.isEmpty())
    text += " (" + states.join(", ") + ')';

  // Also if it only repeats the label: a button without text is named after
  // its tool tip, and a listing has to tell whether a control has one at all.
  if (const auto toolTip = Abbreviate(PlainText(widget->toolTip()), 120); !toolTip.isEmpty())
    text += " tooltip: " + Quote(toolTip);

  return text;
}

void QmitkWidgetInspector::DescribeTree(QWidget* widget, int depth, QStringList& lines, int& budget)
{
  for (auto* child : widget->children())
  {
    auto* childWidget = qobject_cast<QWidget*>(child);

    if (childWidget == nullptr || childWidget->isWindow() || !childWidget->isVisible() || IsLeftOut(childWidget))
      continue;

    if (budget <= 0)
      return;

    if (GetKind(childWidget).isEmpty())
    {
      this->DescribeTree(childWidget, depth, lines, budget);
      continue;
    }

    lines << QString(2 * depth, ' ') + this->Describe(childWidget);
    --budget;

    if (const auto* itemView = qobject_cast<QAbstractItemView*>(childWidget); itemView != nullptr)
    {
      DescribeItems(childWidget, depth + 1, lines, MaxListedItems);

      for (auto* editor : GetItemEditors(itemView))
        lines << QString(2 * (depth + 1), ' ') + "edit field over an item: " + this->Describe(editor);
    }
    else if (IsListedWithContent(childWidget))
    {
      this->DescribeTree(childWidget, depth + 1, lines, budget);
    }
  }
}

void QmitkWidgetInspector::DescribeMenu(QMenu* menu, QStringList& lines, int& budget)
{
  for (auto* action : menu->actions())
  {
    if (action->isSeparator() || !action->isVisible())
      continue;

    // Controls in the menu, like a slider, are listed with ids to act on them.
    if (auto* widget = GetActionWidget(menu, action); widget != nullptr)
    {
      this->DescribeTree(widget, 1, lines, budget);
      continue;
    }

    auto line = "  - " + StripMnemonic(action->text());
    QStringList states;

    if (action->isCheckable())
      states << (action->isChecked() ? "checked" : "unchecked");

    if (!action->isEnabled())
      states << "disabled";

    if (!states.isEmpty())
      line += " (" + states.join(", ") + ')';

    if (action->menu() != nullptr)
      line += " (opens a submenu)";

    if (!action->shortcut().isEmpty())
      line += " shortcut: " + action->shortcut().toString(QKeySequence::PortableText);

    // Without a tool tip of its own, an action answers with its text.
    if (const auto toolTip = PlainText(action->toolTip()); !toolTip.isEmpty() && toolTip != StripMnemonic(action->text()).remove("...").trimmed())
      line += " tooltip: " + Quote(toolTip);

    lines << line;
  }
}

QString QmitkWidgetInspector::DescribeTree(QWidget* root)
{
  QStringList lines = { this->Describe(root) };
  int budget = MaxTreeLines;

  // The children of a control, like the scroll arrows of tabs, are its own business.
  if (auto* menu = qobject_cast<QMenu*>(root); menu != nullptr)
  {
    this->DescribeMenu(menu, lines, budget);
  }
  else if (const auto* itemView = qobject_cast<QAbstractItemView*>(root); itemView != nullptr)
  {
    DescribeItems(root, 1, lines, MaxListedItems);

    for (auto* editor : GetItemEditors(itemView))
      lines << "  edit field over an item: " + this->Describe(editor);
  }
  else if (GetKind(root).isEmpty() || IsListedWithContent(root) || root->isWindow())
  {
    this->DescribeTree(root, 1, lines, budget);
  }

  if (budget <= 0)
    lines << "(The list is cut off. List a widget further down to see more.)";

  return lines.join('\n');
}

std::map<int, QString> QmitkWidgetInspector::Snapshot(QWidget* root)
{
  std::map<int, QString> snapshot;

  std::function<void(QWidget*)> add = [&](QWidget* widget) {
    for (auto* child : widget->children())
    {
      auto* childWidget = qobject_cast<QWidget*>(child);

      if (childWidget == nullptr || childWidget->isWindow() || !childWidget->isVisible() || IsLeftOut(childWidget))
        continue;

      if (!GetKind(childWidget).isEmpty())
      {
        auto description = this->Describe(childWidget);
        const auto* itemView = qobject_cast<QAbstractItemView*>(childWidget);

        // Include the items, so that a new label in a list counts as a change.
        if (itemView != nullptr)
        {
          QStringList items;
          DescribeItems(childWidget, 0, items, MaxFingerprintItems);

          if (!items.isEmpty())
          {
            const auto shown = Abbreviate(items.mid(0, MaxSnapshotItems).join("; "), MaxSnapshotLength);
            description += " items: " + shown;

            // A change of an item that is not shown has to count as a change, too.
            if (const auto all = items.join("; "); all != shown)
            {
              description += QString(" (%1 items listed in all, fingerprint %2: it changes with any of them)")
                .arg(items.size()).arg(qHash(all) & 0xffff, 4, 16, QChar('0'));
            }
          }
        }

        snapshot[this->GetId(childWidget)] = description;

        if (itemView != nullptr)
        {
          for (auto* editor : GetItemEditors(itemView))
            snapshot[this->GetId(editor)] = "edit field over an item: " + this->Describe(editor);

          continue;
        }

        if (!IsListedWithContent(childWidget))
          continue;
      }

      add(childWidget);
    }
  };

  add(root);
  return snapshot;
}

std::vector<QWidget*> QmitkWidgetInspector::GetDialogs() const
{
  std::vector<QWidget*> dialogs;
  const auto* mainWindow = GetMainWindow();

  for (auto* widget : QApplication::topLevelWidgets())
  {
    if (widget == mainWindow || !widget->isVisible())
      continue;

    const auto type = widget->windowType();

    if (IsPopup(widget) || type == Qt::Dialog || type == Qt::Window || type == Qt::Tool || type == Qt::Sheet)
      dialogs.push_back(widget);
  }

  return dialogs;
}

QString QmitkWidgetInspector::DescribeWorkbench()
{
  auto* mainWindow = GetMainWindow();
  QStringList lines;

  if (mainWindow != nullptr)
  {
    lines << "Main window: " + this->Describe(mainWindow) + DescribeFrame(mainWindow);

    if (auto* menuBar = mainWindow->findChild<QMenuBar*>(); menuBar != nullptr && menuBar->isVisible())
      lines << "Menu bar: " + this->Describe(menuBar);

    QStringList toolBars;

    for (auto* toolBar : mainWindow->findChildren<QToolBar*>())
    {
      if (toolBar->isVisible())
        toolBars << "  " + this->Describe(toolBar);
    }

    if (!toolBars.isEmpty())
      lines << "Tool bars (list one to see its buttons):" << toolBars;
  }
  else
  {
    lines << "Main window: none";
  }

  const auto dialogs = this->GetDialogs();

  if (dialogs.empty())
  {
    lines << "Dialogs, menus and popups: none";
  }
  else
  {
    lines << "Dialogs, menus and popups (list one to see its content):";

    for (auto* dialog : dialogs)
      lines << "  " + this->Describe(dialog) + DescribeFrame(dialog);
  }

  auto* focusWidget = QApplication::focusWidget();
  lines << "Keyboard focus: " + (focusWidget != nullptr ? this->Describe(focusWidget) : QString("none"));

  if (mainWindow == nullptr)
    return lines.join('\n');

  lines << "Views (each tab group shows one view; * marks it; list its content id to see its widgets):";

  for (auto* form : mainWindow->findChildren<QWidget*>(ViewFormName))
  {
    if (!form->isVisible())
      continue;

    auto* tabBar = form->findChild<QTabBar*>(QString(), Qt::FindDirectChildrenOnly);

    if (tabBar != nullptr)
      lines << "  " + this->Describe(tabBar);
  }

  lines << "Render windows:";

  for (auto* renderWindow : mainWindow->findChildren<QmitkRenderWindow*>())
  {
    if (renderWindow->isVisible())
      lines << "  " + this->Describe(renderWindow);
  }

  for (auto* levelWindow : mainWindow->findChildren<QmitkLevelWindowWidget*>())
  {
    if (!levelWindow->isVisible())
      continue;

    // Its controls are hidden while no image has a level window.
    QStringList controls;
    int budget = MaxSnapshotItems;
    this->DescribeTree(levelWindow, 1, controls, budget);

    if (!controls.isEmpty())
      lines << "Level window:" << controls;
  }

  for (auto* widget : mainWindow->findChildren<QWidget*>())
  {
    if (widget->inherits("QmitkProgressNotificationOverlay") && widget->isVisible())
      lines << QString("Progress notifications: [%1] (list it to find the cancel buttons)").arg(this->GetId(widget));
  }

  if (auto* statusBar = mainWindow->findChild<QStatusBar*>(); statusBar != nullptr && statusBar->isVisible())
  {
    auto line = QString("Status bar: [%1]").arg(this->GetId(statusBar));

    if (!statusBar->currentMessage().isEmpty())
      line += ' ' + Quote(statusBar->currentMessage());

    lines << line;
  }

  return lines.join('\n');
}
