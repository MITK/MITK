/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkWelcomeRecentDataPage.h"

#include <mitkWorkbenchUtil.h>

#include <QmitkFileOpenAction.h>
#include <QmitkIOUtil.h>
#include <QmitkIconTheme.h>

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QHoverEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPromise>
#include <QPushButton>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QToolTip>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <optional>

namespace
{
  constexpr int PATH_ROLE = Qt::UserRole;
  constexpr int FOLDER_ROLE = Qt::UserRole + 1;
  constexpr int AVAILABLE_ROLE = Qt::UserRole + 2;
  constexpr int MARGIN = 6;
  constexpr int BUTTON_SPACING = 4;
  constexpr int BUTTON_PADDING = 4;

  // Buttons of missing entries, lined up from the right in this order.
  enum class Button
  {
    Remove,
    Locate
  };

  QRect GetContentRect(const QRect& itemRect)
  {
    return itemRect.adjusted(MARGIN, MARGIN, -MARGIN, -MARGIN);
  }

  int GetIconSize(const QStyleOptionViewItem& option)
  {
    return QFontMetrics(option.font).height();
  }

  QRect GetButtonRect(const QStyleOptionViewItem& option, Button button)
  {
    const QRect contentRect = GetContentRect(option.rect);
    const int size = GetIconSize(option) + 2 * BUTTON_PADDING;
    const int number = static_cast<int>(button);
    const int left = contentRect.left() + contentRect.width() - (number + 1) * size - number * BUTTON_SPACING;

    return QRect(left, contentRect.top() + (contentRect.height() - size) / 2, size, size);
  }

  std::optional<Button> GetButtonAt(const QStyleOptionViewItem& option, const QPoint& pos)
  {
    for (const auto button : { Button::Remove, Button::Locate })
    {
      if (GetButtonRect(option, button).contains(pos))
        return button;
    }

    return std::nullopt;
  }

  QFont GetFolderFont(const QFont& font)
  {
    QFont folderFont(font);

    if (font.pixelSize() > 0)
    {
      folderFont.setPixelSize(font.pixelSize() * 7 / 8);
    }
    else
    {
      folderFont.setPointSizeF(font.pointSizeF() * 7 / 8);
    }

    return folderFont;
  }

  // The tool bar's icon for opening files, in the accent color.
  QIcon CreateOpenFileIcon()
  {
    QFile file(QStringLiteral(":/org_mitk_icons/icons/awesome/scalable/actions/document-open.svg"));

    return file.open(QIODevice::ReadOnly)
      ? QmitkIconTheme::GetIcon(file.readAll(), QmitkIconTheme::GetAccentColor())
      : QIcon();
  }

  // Draws the file name above its folder, which is elided in the middle so
  // that both the drive or root and the innermost folders stay visible.
  // Missing entries get buttons instead of being clickable themselves.
  class RecentDataItemDelegate : public QStyledItemDelegate
  {
  public:
    RecentDataItemDelegate(const QmitkWelcomePalette& palette, std::function<void(Button, const QString&)> onButtonClicked, QAbstractItemView* view)
      : QStyledItemDelegate(view),
        m_Palette(palette),
        m_OnButtonClicked(std::move(onButtonClicked)),
        m_RemoveIcon(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/times.svg"))),
        m_LocateIcon(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_find.svg"))),
        m_View(view)
    {
      m_View->viewport()->installEventFilter(this);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
      if (watched != m_View->viewport())
        return QStyledItemDelegate::eventFilter(watched, event);

      // The list reacts to single clicks only. A click may rebuild the list
      // and move another entry under the mouse, and Qt would turn the second
      // click of a double-click into a fresh click on that entry.
      if (event->type() == QEvent::MouseButtonPress)
      {
        m_IgnoreNextRelease = false;
      }
      else if (event->type() == QEvent::MouseButtonDblClick)
      {
        m_IgnoreNextRelease = true;
        return true;
      }
      else if (event->type() == QEvent::MouseButtonRelease && m_IgnoreNextRelease)
      {
        m_IgnoreNextRelease = false;
        return true;
      }

      if (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove)
      {
        m_HoverPos = static_cast<const QHoverEvent*>(event)->position().toPoint();

        // The view repaints an entry only when the mouse enters or leaves it,
        // not when it moves between the text and the buttons of a missing one.
        const auto index = m_View->indexAt(m_HoverPos);

        if (index.isValid() && !index.data(AVAILABLE_ROLE).toBool())
          m_View->viewport()->update(m_View->visualRect(index));
      }

      return false;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
      const bool isAvailable = index.data(AVAILABLE_ROLE).toBool();
      const QFontMetrics nameMetrics(option.font);
      const QFont folderFont = GetFolderFont(option.font);
      const QFontMetrics folderMetrics(folderFont);
      const QRect contentRect = GetContentRect(option.rect);
      QRect textRect = contentRect;

      QString name = index.data(Qt::DisplayRole).toString();

      if (!isAvailable)
        name += " (not found)";

      painter->save();

      if (isAvailable && option.state.testFlag(QStyle::State_MouseOver))
        painter->fillRect(option.rect, m_Palette.Cell);

      if (!isAvailable)
      {
        const QRect locateRect = GetButtonRect(option, Button::Locate);
        const int iconSize = GetIconSize(option);
        const auto hoveredButton = option.state.testFlag(QStyle::State_MouseOver)
          ? GetButtonAt(option, m_HoverPos)
          : std::nullopt;

        this->PaintButton(painter, locateRect, m_LocateIcon, iconSize, hoveredButton == Button::Locate);
        this->PaintButton(painter, GetButtonRect(option, Button::Remove), m_RemoveIcon, iconSize, hoveredButton == Button::Remove);

        textRect.setRight(locateRect.left() - MARGIN);
      }

      painter->setFont(option.font);
      painter->setPen(isAvailable ? m_Palette.Text : m_Palette.MutedText);
      painter->drawText(QRect(textRect.left(), textRect.top(), textRect.width(), nameMetrics.height()),
        Qt::AlignLeft | Qt::AlignVCenter, nameMetrics.elidedText(name, Qt::ElideRight, textRect.width()));

      painter->setFont(folderFont);
      painter->setPen(m_Palette.MutedText);
      painter->drawText(QRect(textRect.left(), textRect.top() + nameMetrics.height(), textRect.width(), folderMetrics.height()),
        Qt::AlignLeft | Qt::AlignVCenter, folderMetrics.elidedText(index.data(FOLDER_ROLE).toString(), Qt::ElideMiddle, textRect.width()));

      painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override
    {
      const QFontMetrics nameMetrics(option.font);
      const QFontMetrics folderMetrics(GetFolderFont(option.font));

      return QSize(0, nameMetrics.height() + folderMetrics.height() + 2 * MARGIN);
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index) override
    {
      if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)
      {
        const auto* mouseEvent = static_cast<const QMouseEvent*>(event);
        std::optional<Button> button;

        if (mouseEvent->button() == Qt::LeftButton && !index.data(AVAILABLE_ROLE).toBool())
          button = GetButtonAt(option, mouseEvent->position().toPoint());

        // Like real buttons, they only fire if the mouse was also pressed on them.
        if (event->type() == QEvent::MouseButtonPress)
        {
          m_PressedButton = button;
          m_PressedIndex = index;
        }
        else if (button.has_value() && button == m_PressedButton && index == m_PressedIndex)
        {
          m_PressedButton.reset();
          m_OnButtonClicked(*button, index.data(PATH_ROLE).toString());
          return true;
        }
      }

      return QStyledItemDelegate::editorEvent(event, model, option, index);
    }

    bool helpEvent(QHelpEvent* event, QAbstractItemView* view, const QStyleOptionViewItem& option, const QModelIndex& index) override
    {
      if (event->type() == QEvent::ToolTip && !index.data(AVAILABLE_ROLE).toBool())
      {
        if (const auto button = GetButtonAt(option, event->pos()))
        {
          const QString text = *button == Button::Remove
            ? "Remove from list"
            : "Locate moved or renamed file...";

          QToolTip::showText(event->globalPos(), text, view->viewport(), GetButtonRect(option, *button));
          return true;
        }
      }

      return QStyledItemDelegate::helpEvent(event, view, option, index);
    }

  private:
    void PaintButton(QPainter* painter, const QRect& rect, const QIcon& icon, int iconSize, bool isHovered) const
    {
      painter->setRenderHint(QPainter::Antialiasing);
      painter->setPen(QColor(QmitkIconTheme::GetColor()));
      painter->setBrush(isHovered ? QBrush(m_Palette.Cell) : QBrush());
      painter->drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);

      QRect iconRect(0, 0, iconSize, iconSize);
      iconRect.moveCenter(rect.center());
      icon.paint(painter, iconRect);
    }

    const QmitkWelcomePalette& m_Palette;
    std::function<void(Button, const QString&)> m_OnButtonClicked;
    QIcon m_RemoveIcon;
    QIcon m_LocateIcon;
    QAbstractItemView* m_View;
    QPoint m_HoverPos;
    std::optional<Button> m_PressedButton;
    QPersistentModelIndex m_PressedIndex;
    bool m_IgnoreNextRelease = false;
  };
}

QmitkWelcomeRecentDataPage::QmitkWelcomeRecentDataPage(berry::IWorkbenchWindow::Pointer window, const QmitkWelcomePalette& palette, QWidget* parent)
  : QWidget(parent),
    m_Window(window),
    m_Palette(palette),
    m_OpenFileButton(nullptr),
    m_Projects{ mitk::RecentData::Kind::Project, nullptr, nullptr, nullptr },
    m_Files{ mitk::RecentData::Kind::File, nullptr, nullptr, nullptr },
    m_IsAvailabilityCheckPending(false)
{
  // The action of the tool bar and the File menu, so that files are opened
  // the same way from everywhere.
  auto* openFileAction = new QmitkFileOpenAction(window);
  openFileAction->setParent(this);

  // The leading space separates the text from the icon.
  m_OpenFileButton = new QPushButton(" Open File...");
  m_OpenFileButton->setObjectName("openFileButton");
  m_OpenFileButton->setCursor(Qt::PointingHandCursor);
  m_OpenFileButton->setToolTip(openFileAction->toolTip());
  m_OpenFileButton->setIcon(CreateOpenFileIcon());

  connect(m_OpenFileButton, &QPushButton::clicked, openFileAction, &QAction::trigger);

  auto* cards = new QHBoxLayout;
  cards->setSpacing(16);
  cards->addWidget(this->CreateCard("Recent files", "Files you open appear here.", m_Files), 1);
  cards->addWidget(this->CreateCard("Recent projects", "Projects you open or save appear here.", m_Projects), 1);

  // The tabs are as high as their highest page, which the cards would fill.
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(16);
  layout->addWidget(m_OpenFileButton, 0, Qt::AlignHCenter);
  layout->addLayout(cards);
  layout->addStretch(1);

  connect(&m_AvailabilityCheck, &QFutureWatcherBase::finished, this, &QmitkWelcomeRecentDataPage::OnAvailabilityChecked);
  connect(&m_LocateFolderSearch, &QFutureWatcherBase::finished, this, &QmitkWelcomeRecentDataPage::OnLocateFolderFound);

  mitk::RecentData::OnChanged().AddListener(
    mitk::MessageDelegate<QmitkWelcomeRecentDataPage>(this, &QmitkWelcomeRecentDataPage::OnRecentDataChanged));
}

QmitkWelcomeRecentDataPage::~QmitkWelcomeRecentDataPage()
{
  mitk::RecentData::OnChanged().RemoveListener(
    mitk::MessageDelegate<QmitkWelcomeRecentDataPage>(this, &QmitkWelcomeRecentDataPage::OnRecentDataChanged));
}

void QmitkWelcomeRecentDataPage::SetPalette(const QmitkWelcomePalette& palette)
{
  m_Palette = palette;

  // An icon in a custom color does not follow theme switches by itself.
  m_OpenFileButton->setIcon(CreateOpenFileIcon());

  m_Projects.List->viewport()->update();
  m_Files.List->viewport()->update();
}

void QmitkWelcomeRecentDataPage::showEvent(QShowEvent* event)
{
  // Catch up on recent data that changed while the page was hidden, and on
  // files that appeared or vanished in the meantime.
  this->UpdateLists();
  QWidget::showEvent(event);
}

QWidget* QmitkWelcomeRecentDataPage::CreateCard(const QString& title, const QString& hint, RecentList& recentList)
{
  auto* card = new QWidget;
  card->setObjectName("welcomeCard");
  card->setAttribute(Qt::WA_StyledBackground, true);

  auto* titleLabel = new QLabel(title);
  titleLabel->setObjectName("cardTitle");

  recentList.ClearButton = new QPushButton("Clear");
  recentList.ClearButton->setObjectName("clearButton");
  recentList.ClearButton->setCursor(Qt::PointingHandCursor);
  recentList.ClearButton->setToolTip("Clear the list");

  const auto kind = recentList.Kind;

  connect(recentList.ClearButton, &QPushButton::clicked, this, [kind]()
  {
    mitk::RecentData::Clear(kind);
  });

  auto* titleRow = new QHBoxLayout;
  titleRow->addWidget(titleLabel, 1);
  titleRow->addWidget(recentList.ClearButton);

  auto onButtonClicked = [this](Button button, const QString& path)
  {
    if (button == Button::Remove)
    {
      mitk::RecentData::Remove(path);
    }
    else
    {
      this->Locate(path);
    }
  };

  recentList.List = new QListWidget;
  recentList.List->setItemDelegate(new RecentDataItemDelegate(m_Palette, onButtonClicked, recentList.List));
  recentList.List->setSelectionMode(QAbstractItemView::NoSelection);
  recentList.List->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  recentList.List->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
  recentList.List->setFrameShape(QFrame::NoFrame);
  recentList.List->setMouseTracking(true);
  recentList.List->viewport()->setAttribute(Qt::WA_Hover);
  recentList.List->setCursor(Qt::PointingHandCursor);
  recentList.List->setContextMenuPolicy(Qt::CustomContextMenu);

  connect(recentList.List, &QListWidget::itemClicked, this, &QmitkWelcomeRecentDataPage::OnItemClicked);

  auto* list = recentList.List;

  connect(list, &QListWidget::customContextMenuRequested, this, [this, list](const QPoint& pos)
  {
    this->OnContextMenuRequested(list, pos);
  });

  recentList.Hint = new QLabel(hint);
  recentList.Hint->setObjectName("mutedLabel");
  recentList.Hint->setWordWrap(true);

  auto* layout = new QVBoxLayout(card);
  layout->setContentsMargins(16, 12, 16, 16);
  layout->setSpacing(8);
  layout->addLayout(titleRow);
  layout->addWidget(recentList.List);
  layout->addWidget(recentList.Hint);
  layout->addStretch(1);

  return card;
}

void QmitkWelcomeRecentDataPage::UpdateList(const RecentList& recentList)
{
  const auto paths = mitk::RecentData::Get(recentList.Kind);

  recentList.List->clear();

  for (const auto& path : paths)
  {
    const QFileInfo fileInfo(path);

    auto* item = new QListWidgetItem(fileInfo.fileName());
    item->setData(PATH_ROLE, path);
    item->setData(FOLDER_ROLE, QDir::toNativeSeparators(fileInfo.absolutePath()));
    item->setToolTip(QDir::toNativeSeparators(path));

    recentList.List->addItem(item);
  }

  this->UpdateAvailability(recentList);

  recentList.List->setVisible(!paths.isEmpty());
  recentList.Hint->setVisible(paths.isEmpty());
  recentList.ClearButton->setEnabled(!paths.isEmpty());
}

void QmitkWelcomeRecentDataPage::UpdateLists()
{
  this->UpdateList(m_Projects);
  this->UpdateList(m_Files);
  this->CheckAvailability();

  // With nothing to pick up, opening a file is all there is to do here.
  const bool isLarge = m_Projects.List->count() == 0 && m_Files.List->count() == 0;

  if (m_OpenFileButton->property("large").toBool() != isLarge)
  {
    m_OpenFileButton->setProperty("large", isLarge);

    // Style sheets do not follow changes of dynamic properties by themselves.
    m_OpenFileButton->style()->unpolish(m_OpenFileButton);
    m_OpenFileButton->style()->polish(m_OpenFileButton);
  }
}

void QmitkWelcomeRecentDataPage::UpdateAvailability(const RecentList& recentList)
{
  // Entries count as available until a check finds them missing.
  for (int i = 0; i < recentList.List->count(); ++i)
  {
    auto* item = recentList.List->item(i);
    item->setData(AVAILABLE_ROLE, !m_MissingPaths.contains(item->data(PATH_ROLE).toString()));
  }
}

void QmitkWelcomeRecentDataPage::CheckAvailability()
{
  // A check of an unreachable network path may block for a long time, so
  // further checks wait for it instead of tying up more pool threads.
  if (m_AvailabilityCheck.isRunning())
  {
    m_IsAvailabilityCheckPending = true;
    return;
  }

  const auto paths = mitk::RecentData::Get(mitk::RecentData::Kind::Project) + mitk::RecentData::Get(mitk::RecentData::Kind::File);

  // Started here, so that the check counts as running before the thread pool
  // picks it up.
  auto promise = std::make_shared<QPromise<QSet<QString>>>();
  promise->start();
  m_AvailabilityCheck.setFuture(promise->future());

  QThreadPool::globalInstance()->start([promise, paths]()
  {
    QSet<QString> missingPaths;

    for (const auto& path : paths)
    {
      if (!QFileInfo::exists(path))
        missingPaths.insert(path);
    }

    promise->addResult(missingPaths);
    promise->finish();
  });
}

void QmitkWelcomeRecentDataPage::Locate(const QString& path)
{
  m_PathToLocate = path;

  auto promise = std::make_shared<QPromise<QString>>();
  promise->start();
  m_LocateFolderSearch.setFuture(promise->future());

  // Like the availability check, the search for the innermost existing folder
  // may block for a long time on unreachable network paths.
  QThreadPool::globalInstance()->start([promise, path]()
  {
    QString folder = QFileInfo(path).absolutePath();

    while (!QFileInfo::exists(folder))
    {
      const QString parentFolder = QFileInfo(folder).absolutePath();

      if (parentFolder == folder)
      {
        folder.clear();
        break;
      }

      folder = parentFolder;
    }

    promise->addResult(folder);
    promise->finish();
  });
}

void QmitkWelcomeRecentDataPage::OnItemClicked(const QListWidgetItem* item)
{
  if (item == nullptr || !item->data(AVAILABLE_ROLE).toBool())
    return;

  auto window = m_Window.Lock();

  if (window.IsNull())
    return;

  mitk::WorkbenchUtil::LoadFiles({ item->data(PATH_ROLE).toString() }, window);
}

void QmitkWelcomeRecentDataPage::OnContextMenuRequested(QListWidget* list, const QPoint& pos)
{
  const auto* item = list->itemAt(pos);

  if (item == nullptr)
    return;

  const QString path = item->data(PATH_ROLE).toString();

  QMenu menu(this);

  connect(menu.addAction("Remove from list"), &QAction::triggered, this, [path]()
  {
    mitk::RecentData::Remove(path);
  });

  menu.exec(list->viewport()->mapToGlobal(pos));
}

void QmitkWelcomeRecentDataPage::OnRecentDataChanged()
{
  // Hidden pages catch up in showEvent(). The update is queued, since clicking
  // an entry changes the recent data while its list still handles the click.
  if (this->isVisible())
    QMetaObject::invokeMethod(this, &QmitkWelcomeRecentDataPage::UpdateLists, Qt::QueuedConnection);
}

void QmitkWelcomeRecentDataPage::OnAvailabilityChecked()
{
  if (m_AvailabilityCheck.future().resultCount() > 0)
  {
    m_MissingPaths = m_AvailabilityCheck.result();

    this->UpdateAvailability(m_Projects);
    this->UpdateAvailability(m_Files);
  }

  if (m_IsAvailabilityCheckPending)
  {
    m_IsAvailabilityCheckPending = false;
    this->CheckAvailability();
  }
}

void QmitkWelcomeRecentDataPage::OnLocateFolderFound()
{
  auto window = m_Window.Lock();

  if (window.IsNull() || m_LocateFolderSearch.future().resultCount() == 0)
    return;

  // An empty folder means that not even the root of the path exists.
  const QString folder = m_LocateFolderSearch.result();
  const QString fileName = QFileInfo(m_PathToLocate).fileName();
  const QString newPath = QFileDialog::getOpenFileName(this, "Locate " + fileName,
    QDir(folder.isEmpty() ? QDir::homePath() : folder).filePath(fileName), QmitkIOUtil::GetFileOpenFilterString());

  if (newPath.isEmpty() || mitk::WorkbenchUtil::LoadFiles({ newPath }, window).isEmpty())
    return;

  mitk::RecentData::Remove(m_PathToLocate);
  mitk::RecentData::Add({ newPath });
}
