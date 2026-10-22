/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackView.h"

#include "QmitkLongiTrackActiveCase.h"
#include "QmitkLongiTrackDisplays.h"
#include "QmitkLongiTrackExplorationView.h"
#include "QmitkLongiTrackMockBackend.h"
#include "QmitkLongiTrackPreferences.h"
#include "mitkPluginActivator.h"

#include <QmitkButtonOverlayWidget.h>
#include <QmitkIconTheme.h>
#include <QmitkInfoCard.h>
#include <QmitkLongiTrackDecisionPlates.h>
#include <QmitkLongiTrackGlyphs.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkNodeSelectionDialog.h>
#include <QmitkPreferencesDialog.h>

#include <berryIWorkbenchPage.h>
#include <berryPlatformUI.h>

#include <mitkCoreServices.h>
#include <mitkINodeSelectionService.h>
#include <mitkLevelWindow.h>
#include <mitkNodePredicateFunction.h>
#include <mitkPropertyNameHelper.h>

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>

const std::string QmitkLongiTrackView::VIEW_ID = "org.mitk.views.longitrack";
const QString QmitkLongiTrackView::EDITOR_ID = "org.mitk.editors.longitrack";

namespace
{
  using mitk::LongiTrack::LesionAction;
  using mitk::LongiTrack::PointState;

  const QString TaskListViewId = "org.mitk.views.segmentationtasklist";
  const QString SegmentationViewId = "org.mitk.views.segmentation";

  using mitk::LongiTrack::EntryGlyph;
  using mitk::LongiTrack::NextStep;

  enum TableColumn
  {
    LesionColumn,
    BaselineColumn,
    FollowupColumn,
    NextColumn,
    ColumnCount
  };

  enum GlyphRoles
  {
    GlyphRole = Qt::UserRole,
    CompleteRole,
    InactiveRole
  };

  constexpr int GlyphSize = 16;
  constexpr int GlyphColumnWidth = 24;

  /** The theme's colour of a lesion with nothing left in the pair. The values beside it stay neutral: green or red on a
   *  volume change would read as response or progression. */
  const QColor CompleteColor(0x6C, 0xC5, 0x7A);

  /** Paints the BL and FU columns' glyphs over the cell's normal background and selection. */
  class GlyphDelegate : public QStyledItemDelegate
  {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
      QStyleOptionViewItem cell(option);
      this->initStyleOption(&cell, index);
      cell.text.clear();
      cell.icon = QIcon();
      const auto* style = nullptr != cell.widget ? cell.widget->style() : QApplication::style();
      style->drawControl(QStyle::CE_ItemViewItem, &cell, painter, cell.widget);

      const auto glyph = static_cast<EntryGlyph>(index.data(GlyphRole).toInt());
      const bool selected = option.state.testFlag(QStyle::State_Selected);

      // A not-assessable lesion has no value, so its bar stays grey when the lesion is complete.
      QColor ink = option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
      if (index.data(InactiveRole).toBool())
        ink = option.palette.color(QPalette::Disabled, QPalette::Text);
      else if (!selected && index.data(CompleteRole).toBool() && EntryGlyph::NotAssessable != glyph)
        ink = CompleteColor;

      const QRectF box(option.rect.center().x() - GlyphSize / 2.0 + 0.5, option.rect.center().y() - GlyphSize / 2.0 + 0.5, GlyphSize, GlyphSize);
      QmitkLongiTrackGlyphs::Paint(painter, box, glyph, ink);
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
      return QSize(GlyphColumnWidth, std::max(GlyphSize + 4, QStyledItemDelegate::sizeHint(option, index).height()));
    }
  };

  /** Labels, keys and placement of the lesion actions. The keys match the
   *  Segmentation Task List view where an action means the same there. The
   *  verification actions get buttons; the others are in the More menu. */
  struct ActionInfo
  {
    LesionAction Action;
    const char* Label;
    QKeySequence Keys;
    bool Button;
  };

  const std::vector<ActionInfo>& Actions()
  {
    static const std::vector<ActionInfo> actions = {
      { LesionAction::Accept, "Accept", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_A), true },
      { LesionAction::Absent, "Absent", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R), true },
      { LesionAction::NotAssessable, "Not assessable", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_X), true },
      { LesionAction::Unskip, "Un-skip", QKeySequence(), false },
      { LesionAction::Unlock, "Unlock", QKeySequence(), false },
      { LesionAction::Repropagate, "Re-propagate", QKeySequence(), false },
      { LesionAction::Resegment, "Re-segment", QKeySequence(), false },
      { LesionAction::Correct, "Correct", QKeySequence(), false },
      { LesionAction::Delete, "Delete", QKeySequence(), false }
    };
    return actions;
  }

  bool NeedsBackend(LesionAction action)
  {
    return LesionAction::Repropagate == action || LesionAction::Resegment == action;
  }

  bool IsVerification(LesionAction action)
  {
    return LesionAction::Accept == action || LesionAction::Absent == action || LesionAction::NotAssessable == action;
  }

  QString StateText(const std::optional<mitk::LongiTrack::LesionEntry>& entry)
  {
    if (!entry.has_value())
      return "-";

    switch (entry->State)
    {
      case PointState::Prompted:
        return entry->Unlocked ? QObject::tr("Prompted (unlocked)") : QObject::tr("Prompted");
      case PointState::Proposed:
        return QObject::tr("Proposed");
      case PointState::NoProposal:
        return entry->Point.has_value() ? QObject::tr("No proposal, point set") : QObject::tr("No proposal");
      case PointState::Accepted:
        return QObject::tr("Accepted");
      case PointState::Absent:
        return QObject::tr("Absent");
      default:
        return QObject::tr("Not assessable");
    }
  }

  /** A BL or FU cell. GlyphDelegate paints the glyph; the tooltip names the timepoint and spells the state out. */
  QTableWidgetItem* GlyphItem(EntryGlyph glyph, const std::optional<mitk::LongiTrack::LesionEntry>& entry, const QString& side,
    std::size_t timepoint, const mitk::LongiTrack::LesionRow& row)
  {
    auto* item = new QTableWidgetItem;
    item->setData(GlyphRole, static_cast<int>(glyph));
    item->setData(CompleteRole, mitk::LongiTrack::IsComplete(row));
    item->setData(InactiveRole, row.Inactive);

    const auto where = QObject::tr("%1 (TP%2)").arg(side).arg(timepoint + 1);
    if (!entry.has_value())
    {
      if (EntryGlyph::Undefined == glyph)
        item->setToolTip(QObject::tr("%1: no point yet").arg(where));
      return item;
    }

    QStringList lines = { QObject::tr("%1: %2").arg(where, StateText(entry)) };
    if (entry->IsClippedProposal())
      lines << QObject::tr("The proposal lies outside the follow-up's field of view.");
    if (entry->PointStale)
      lines << QObject::tr("An earlier point changed since.");
    if (entry->Basis.has_value())
      lines << (entry->MaskStale ? QObject::tr("The mask is outdated.") : QObject::tr("Segmented."));
    item->setToolTip(lines.join("\n"));

    return item;
  }

  /** One timepoint's part of the volume cell. */
  QString VolumeText(const mitk::LongiTrack::Volumes::Cell& cell, const std::optional<mitk::LongiTrack::LesionEntry>& entry)
  {
    using Kind = mitk::LongiTrack::Volumes::Cell::Kind;

    switch (cell.State)
    {
      case Kind::Pending:
        return "...";
      case Kind::Failed:
        return QObject::tr("error");
      case Kind::Value:
        return QString::number(cell.Milliliters, 'f', 2);
      default:
        return entry.has_value() && PointState::NotAssessable == entry->State ? "n/a" : "-";
    }
  }

  /** The Next / result cell: the lesion's next step, with the hint as tooltip. Once nothing is left in the pair, its
   *  values, "<baseline> -> <follow-up> ml (<change>%)": "..." while computing, the failure as tooltip, in italics while
   *  a side is outdated, and an asterisk after a side whose mask was edited by hand. */
  QTableWidgetItem* NextItem(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionRow& row, std::size_t pair,
    const mitk::LongiTrack::Volumes::Cell& baseline, const mitk::LongiTrack::Volumes::Cell& followup)
  {
    using Kind = mitk::LongiTrack::Volumes::Cell::Kind;

    const auto step = mitk::LongiTrack::GetNextStep(row);
    if (NextStep::None != step)
    {
      auto* item = new QTableWidgetItem(QString::fromStdString(mitk::LongiTrack::ToString(step, pair)));
      item->setToolTip(QString::fromStdString(mitk::LongiTrack::GetHint(aCase, row.Lesion, pair)));
      return item;
    }

    QStringList notes;
    const auto sideText = [&](const mitk::LongiTrack::Volumes::Cell& cell, const std::optional<mitk::LongiTrack::LesionEntry>& entry,
      std::size_t timepoint, const QString& side)
      {
        auto text = VolumeText(cell, entry);
        if (aCase.IsEditedByHand(row.Lesion, timepoint))
        {
          text += "*";
          notes << QObject::tr("* The %1 mask (TP%2) was edited by hand.").arg(side).arg(timepoint + 1);
        }
        return text;
      };

    auto text = sideText(baseline, row.Baseline, pair, QObject::tr("baseline"));
    if (Kind::Value == baseline.State && Kind::Value != followup.State)
      text += " ml";
    text += " -> " + sideText(followup, row.Followup, pair + 1, QObject::tr("follow-up"));
    if (Kind::Value == followup.State)
      text += " ml";
    if (Kind::Value == baseline.State && Kind::Value == followup.State && baseline.Milliliters > 0.0)
      text += QString::asprintf(" (%+.1f%%)", 100.0 * (followup.Milliliters - baseline.Milliliters) / baseline.Milliliters);

    auto* item = new QTableWidgetItem(text);

    for (const auto& [cell, side] : { std::pair{ &baseline, QObject::tr("baseline") }, std::pair{ &followup, QObject::tr("follow-up") } })
    {
      if (Kind::Pending == cell->State)
        notes << QObject::tr("The %1 volume is being computed.").arg(side);
      else if (Kind::Failed == cell->State)
        notes << QObject::tr("The %1 volume failed: %2").arg(side, QString::fromStdString(cell->Error));
      else if (Kind::Value == cell->State && cell->Outdated)
        notes << QObject::tr("The %1 volume is outdated: the mask changed since it was computed. "
          "It is updated with the next computation.").arg(side);
    }

    if ((Kind::Value == baseline.State && baseline.Outdated) || (Kind::Value == followup.State && followup.Outdated))
    {
      auto font = item->font();
      font.setItalic(true);
      item->setFont(font);
    }

    item->setToolTip(notes.join("\n"));
    return item;
  }

  bool HasOpenWork(const mitk::LongiTrack::LesionRow& row)
  {
    if (row.Inactive)
      return false;

    return !row.Followup.has_value() || row.PointStale || row.MaskStale || row.NeedsSegmentation ||
      mitk::LongiTrack::HasVerificationWork(row);
  }

  /** Gives a node that just became a timepoint the window of the preferences, if they name one. */
  void ApplyNewTimepointWindow(mitk::DataNode* node)
  {
    const auto setting = QmitkLongiTrackPreferences::GetNewTimepointWindow();
    if (!setting.has_value())
      return;

    // Starting from the node's own window keeps its range; SetLevelWindow widens it where needed.
    mitk::LevelWindow levelWindow;
    if (!node->GetLevelWindow(levelWindow))
      levelWindow.SetAuto(static_cast<const mitk::Image*>(node->GetData()));

    levelWindow.SetLevelWindow(setting->Level, setting->Width);
    node->SetLevelWindow(levelWindow);
  }

  QString PatientName(const mitk::DataNode* node)
  {
    std::string name;
    if (nullptr != node->GetData() && mitk::GetDICOMPropertyValue(0x0010, 0x0010, node->GetData()->GetPropertyList(), name))
      return QString::fromStdString(name);

    return {};
  }

  /** Offers only images a case can take as timepoints, and none it already has. */
  std::vector<mitk::DataNode*> PickTimepointImages(QWidget* parent, mitk::DataStorage* storage, const QString& caption,
    const QString& hint, std::size_t minimum, const std::set<const mitk::DataNode*>& excluded)
  {
    QmitkNodeSelectionDialog dialog(parent, caption, hint);
    dialog.SetDataStorage(storage);
    dialog.SetNodePredicate(mitk::NodePredicateFunction::New([excluded](const mitk::DataNode* node)
      {
        return mitk::LongiTrack::Case::IsValidTimepointImage(node) && 0 == excluded.count(node);
      }));
    dialog.SetSelectionMode(minimum > 1 ? QAbstractItemView::MultiSelection : QAbstractItemView::SingleSelection);
    dialog.SetSelectionCheckFunction([minimum](const QmitkNodeSelectionDialog::NodeList& nodes)
      {
        if (static_cast<std::size_t>(nodes.size()) >= minimum)
          return std::string();

        return 1 == minimum ? std::string("Choose an image.") : "Choose at least " + std::to_string(minimum) + " images.";
      });
    dialog.SetCurrentSelection({});

    if (QDialog::Accepted != dialog.exec())
      return {};

    std::vector<mitk::DataNode*> nodes;
    for (const auto& node : dialog.GetSelectedNodes())
      nodes.push_back(node);

    return nodes;
  }
}

QmitkLongiTrackView::QmitkLongiTrackView()
  : m_ActiveCase(mitk::PluginActivator::GetActiveCase())
{
  berry::PlatformUI::GetWorkbench()->AddWorkbenchListener(this);
}

QmitkLongiTrackView::~QmitkLongiTrackView()
{
  berry::PlatformUI::GetWorkbench()->RemoveWorkbenchListener(this);

  if (nullptr != m_Parent)
    this->GetSite()->GetPage()->RemovePartListener(this);

  for (const auto& connection : m_CaseConnections)
    QObject::disconnect(connection);
}

void QmitkLongiTrackView::CreateQtPartControl(QWidget* parent)
{
  m_Parent = parent;
  auto* layout = new QVBoxLayout(parent);
  layout->addWidget(this->CreateCaseGroup());
  layout->addWidget(this->CreateBackendGroup());

  auto* pairArea = new QWidget(parent);
  auto* pairLayout = new QVBoxLayout(pairArea);
  pairLayout->setContentsMargins(0, 0, 0, 0);
  pairLayout->addWidget(this->CreatePairGroup());
  pairLayout->addWidget(this->CreatePhaseGroup());
  pairLayout->addWidget(this->CreateLesionGroup(), 1);
  layout->addWidget(pairArea, 1);

  auto* openExploration = new QPushButton(tr("Open exploration"), parent);
  openExploration->setToolTip(tr("Opens the LongiTrack Exploration view and its display: every timepoint and its lesions together"));
  connect(openExploration, &QPushButton::clicked, this, [this]()
    {
      const auto view = this->GetSite()->GetPage()->ShowView(QString::fromStdString(QmitkLongiTrackExplorationView::VIEW_ID));
      if (auto* exploration = dynamic_cast<QmitkLongiTrackExplorationView*>(view.GetPointer()); nullptr != exploration)
        exploration->ShowExplorationDisplay();
    });
  layout->addWidget(openExploration, 0, Qt::AlignRight);

  // The pair's work happens in the tracking display; without it, these
  // controls would act on what nobody sees. The case and the backend stay
  // usable. The overlay's parent is never disabled, which would disable
  // its button, too.
  m_DisplayOverlay = new QmitkButtonOverlayWidget(pairArea);
  m_DisplayOverlay->SetButtonIcon(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/mwLayout.svg")));
  m_DisplayOverlay->setOpacity(200);
  m_DisplayOverlay->setVisible(false);
  connect(m_DisplayOverlay, &QmitkButtonOverlayWidget::Clicked, this, &QmitkLongiTrackView::ShowTrackingDisplay);

  // Both views claim the same shortcuts, and Qt fires neither of two
  // ambiguous shortcuts, so LongiTrack steps aside while the other is
  // visible. Qt matches no shortcut of a hidden widget, so a task list in a
  // background tab does not clash.
  m_TaskListOverlay = new QmitkButtonOverlayWidget(parent);
  m_TaskListOverlay->SetOverlayText(tr("The Segmentation Task List view is shown. It uses the same keyboard shortcuts "
    "as LongiTrack, so neither view's shortcuts work while both are shown."));
  m_TaskListOverlay->SetButtonText(tr("Close Segmentation Task List"));
  m_TaskListOverlay->setVisible(false);
  connect(m_TaskListOverlay, &QmitkButtonOverlayWidget::Clicked, this, &QmitkLongiTrackView::CloseTaskListView);

  this->CreateShortcuts();

  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::CaseChanged, this, &QmitkLongiTrackView::OnCaseChanged);
  // Queued: both arrive while the pair combo or the lesion table is still
  // inside the signal that caused them, and the refresh rebuilds that widget.
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::PairChanged, this, &QmitkLongiTrackView::Refresh, Qt::QueuedConnection);
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::FocusChanged, this, &QmitkLongiTrackView::Refresh, Qt::QueuedConnection);
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::CaseClosed, this, [this](const QString& reason)
    {
      QMessageBox::information(m_Parent, tr("LongiTrack"), reason);
    });
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::TrackingDisplayChanged, this, &QmitkLongiTrackView::RefreshDisplayOverlay);
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::TrackingDisplayChanged, this, &QmitkLongiTrackView::OnTrackingDisplayChanged);

  auto page = this->GetSite()->GetPage();
  page->AddPartListener(this);
  m_ActiveCase->SetTrackingDisplay(QmitkLongiTrackDisplays::Find(page.GetPointer(), EDITOR_ID));
  m_DisplayShown = QmitkLongiTrackDisplays::IsShown(page.GetPointer(), EDITOR_ID);

  // The display may have been set before this view existed, without a change to signal.
  this->OnTrackingDisplayChanged();

  // Without restoring it: a view never shown has no shortcuts yet.
  const auto taskListReference = page->FindViewReference(TaskListViewId);
  const auto taskList = taskListReference.IsNotNull() ? taskListReference->GetPart(false) : berry::IWorkbenchPart::Pointer();
  this->ShowTaskListOverlay(taskList.IsNotNull() && page->IsPartVisible(taskList));

  this->OnCaseChanged();

  // The backend outlives this view, so a reopened view finds it connected.
  const auto* preferences = QmitkLongiTrackPreferences::Get();
  if (nullptr == m_ActiveCase->GetBackend() && preferences->GetBool(QmitkLongiTrackPreferences::AutoConnectKey, true) &&
      !preferences->Get(QmitkLongiTrackPreferences::HostKey, "").empty())
    this->Connect(true);
}

void QmitkLongiTrackView::SetFocus()
{
  m_CaseCombo->setFocus();
}

QWidget* QmitkLongiTrackView::CreateCaseGroup()
{
  auto* group = new QGroupBox(tr("Case"), m_Parent);
  auto* layout = new QVBoxLayout(group);

  m_CaseCombo = new QComboBox(group);
  connect(m_CaseCombo, qOverload<int>(&QComboBox::activated), this, &QmitkLongiTrackView::OnCaseSelected);
  layout->addWidget(m_CaseCombo);

  m_WorkingDirectoryPlate = new QmitkInfoCard(group);
  m_WorkingDirectoryPlate->SetMessage(tr("This case is not saved yet. Choose a working directory to save it."),
    QmitkInfoCard::Severity::Warning);
  layout->addWidget(m_WorkingDirectoryPlate);

  m_ChooseDirectoryButton = new QPushButton(tr("Choose working directory..."), group);
  m_ChooseDirectoryButton->setToolTip(tr("A new or empty folder. The case is written there and saved there from then on."));
  connect(m_ChooseDirectoryButton, &QPushButton::clicked, this, [this]() { this->ChooseWorkingDirectory(); });
  layout->addWidget(m_ChooseDirectoryButton, 0, Qt::AlignLeft);

  auto* savedRow = new QHBoxLayout;
  m_WorkingDirectoryLabel = new QLabel(group);
  m_WorkingDirectoryLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  m_SaveCaseButton = new QPushButton(tr("Save case"), group);
  m_SaveCaseButton->setToolTip(tr("Ctrl+Alt+S"));
  connect(m_SaveCaseButton, &QPushButton::clicked, this, [this]() { this->SaveCase(); });
  savedRow->addWidget(m_WorkingDirectoryLabel, 1);
  savedRow->addWidget(m_SaveCaseButton);
  layout->addLayout(savedRow);

  auto* timepointRow = new QHBoxLayout;
  m_Timepoints = new QListWidget(group);
  m_Timepoints->setMaximumHeight(110);
  timepointRow->addWidget(m_Timepoints);

  auto* timepointButtons = new QVBoxLayout;
  m_TimepointUp = new QPushButton(tr("Up"), group);
  m_TimepointDown = new QPushButton(tr("Down"), group);
  m_TimepointUp->setToolTip(tr("Timepoints can be reordered until the first lesion is prompted"));
  m_TimepointDown->setToolTip(m_TimepointUp->toolTip());
  timepointButtons->addWidget(m_TimepointUp);
  timepointButtons->addWidget(m_TimepointDown);
  timepointButtons->addStretch();
  timepointRow->addLayout(timepointButtons);
  layout->addLayout(timepointRow);

  connect(m_TimepointUp, &QPushButton::clicked, this, [this]() { this->OnMoveTimepoint(-1); });
  connect(m_TimepointDown, &QPushButton::clicked, this, [this]() { this->OnMoveTimepoint(1); });
  connect(m_Timepoints, &QListWidget::currentRowChanged, this, &QmitkLongiTrackView::RefreshTimepoints);

  m_AppendTimepoint = new QPushButton(tr("Append timepoint..."), group);
  connect(m_AppendTimepoint, &QPushButton::clicked, this, &QmitkLongiTrackView::OnAppendTimepoint);
  layout->addWidget(m_AppendTimepoint, 0, Qt::AlignLeft);

  return group;
}

QWidget* QmitkLongiTrackView::CreateBackendGroup()
{
  auto* group = new QGroupBox(tr("Backend"), m_Parent);
  auto* layout = new QVBoxLayout(group);

  auto* statusRow = new QHBoxLayout;
  m_BackendStatus = new QLabel(group);
  m_BackendStatus->setWordWrap(true);
  // Until this build has a backend client, Connect connects to a mock.
  m_ConnectButton = new QPushButton(tr("Connect"), group);
  m_ConnectButton->setToolTip(tr("Connects to a mock backend with random results: this build has no backend client yet"));
  connect(m_ConnectButton, &QPushButton::clicked, this, [this]() { this->Connect(false); });
  auto* settings = new QPushButton(tr("Settings..."), group);
  connect(settings, &QPushButton::clicked, this, &QmitkLongiTrackView::OnOpenSettings);
  statusRow->addWidget(m_BackendStatus, 1);
  statusRow->addWidget(m_ConnectButton);
  statusRow->addWidget(settings);
  layout->addLayout(statusRow);

  m_MockPlate = new QmitkInfoCard(group);
  m_MockPlate->SetMessage(tr("Mock backend: proposals and masks are random, not computed by LongiTrack."),
    QmitkInfoCard::Severity::Warning);
  m_MockPlate->setVisible(false);
  layout->addWidget(m_MockPlate);

  auto* qualityRow = new QHBoxLayout;
  qualityRow->addWidget(new QLabel(tr("Quality"), group));
  m_Quality = new QComboBox(group);
  for (const auto quality : mitk::LongiTrack::GetQualities())
    m_Quality->addItem(QString::fromStdString(mitk::LongiTrack::ToString(quality)));
  m_Quality->setToolTip(tr("Applies to later backend calls"));
  connect(m_Quality, qOverload<int>(&QComboBox::activated), this, &QmitkLongiTrackView::OnQualitySelected);
  qualityRow->addWidget(m_Quality, 1);
  layout->addLayout(qualityRow);

  m_ActivityRow = new QWidget(group);
  auto* activity = new QHBoxLayout(m_ActivityRow);
  activity->setContentsMargins(0, 0, 0, 0);
  auto* busy = new QProgressBar(m_ActivityRow);
  busy->setRange(0, 0);
  busy->setMaximumWidth(80);
  m_ProgressMessage = new QLabel(m_ActivityRow);
  m_CancelButton = new QPushButton(tr("Cancel"), m_ActivityRow);
  activity->addWidget(busy);
  activity->addWidget(m_ProgressMessage, 1);
  activity->addWidget(m_CancelButton);
  m_ActivityRow->setVisible(false);
  layout->addWidget(m_ActivityRow);

  connect(m_CancelButton, &QPushButton::clicked, this, [this]()
    {
      if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
        session->Cancel();
    });

  return group;
}

QWidget* QmitkLongiTrackView::CreatePairGroup()
{
  auto* group = new QGroupBox(tr("Pair"), m_Parent);
  m_PairGroup = group;
  auto* layout = new QVBoxLayout(group);

  auto* navigation = new QHBoxLayout;
  m_PreviousPair = new QToolButton(group);
  m_PreviousPair->setIcon(group->style()->standardIcon(QStyle::SP_ArrowLeft));
  m_PreviousPair->setToolTip(tr("Previous pair"));
  m_NextPair = new QToolButton(group);
  m_NextPair->setIcon(group->style()->standardIcon(QStyle::SP_ArrowRight));
  m_NextPair->setToolTip(tr("Next pair"));
  m_PairCombo = new QComboBox(group);
  navigation->addWidget(m_PreviousPair);
  navigation->addWidget(m_PairCombo, 1);
  navigation->addWidget(m_NextPair);
  layout->addLayout(navigation);

  m_PairProgress = new QLabel(group);
  layout->addWidget(m_PairProgress);

  connect(m_PairCombo, qOverload<int>(&QComboBox::activated), this, &QmitkLongiTrackView::OnPairSelected);
  connect(m_PreviousPair, &QToolButton::clicked, this, [this]() { this->OnPairSelected(m_PairCombo->currentIndex() - 1); });
  connect(m_NextPair, &QToolButton::clicked, this, [this]() { this->OnPairSelected(m_PairCombo->currentIndex() + 1); });

  return group;
}

QWidget* QmitkLongiTrackView::CreatePhaseGroup()
{
  auto* group = new QGroupBox(tr("Phase"), m_Parent);
  auto* layout = new QVBoxLayout(group);

  m_PhaseSteps = new QLabel(group);
  m_PhaseSteps->setTextFormat(Qt::RichText);
  layout->addWidget(m_PhaseSteps);

  // Here rather than in the backend group: this is where a disabled Propagate
  // or Segment leaves the user wondering why.
  m_NotConnectedPlate = new QmitkInfoCard(group);
  m_NotConnectedPlate->SetMessage(tr("Not connected: Propagate and Segment need the backend."), QmitkInfoCard::Severity::Warning);
  layout->addWidget(m_NotConnectedPlate);

  m_PhaseConnectButton = new QPushButton(tr("Connect"), group);
  m_PhaseConnectButton->setToolTip(tr("Connects to a mock backend with random results: this build has no backend client yet"));
  connect(m_PhaseConnectButton, &QPushButton::clicked, this, [this]() { this->Connect(false); });
  layout->addWidget(m_PhaseConnectButton, 0, Qt::AlignLeft);

  auto* buttons = new QHBoxLayout;
  m_PromptMode = new QPushButton(tr("Prompt mode"), group);
  m_PromptMode->setCheckable(true);
  m_PromptMode->setToolTip(tr("Click new lesions on the pair's baseline. The crosshair stays put while the mode is on; "
    "Escape, Propagate and Segment leave it."));
  m_Propagate = new QPushButton(tr("Propagate"), group);
  m_Segment = new QPushButton(tr("Segment"), group);
  buttons->addWidget(m_PromptMode);
  buttons->addWidget(m_Propagate);
  buttons->addWidget(m_Segment);
  layout->addLayout(buttons);

  connect(m_PromptMode, &QPushButton::toggled, this, &QmitkLongiTrackView::OnPromptModeToggled);
  connect(m_Propagate, &QPushButton::clicked, this, &QmitkLongiTrackView::OnPropagate);
  connect(m_Segment, &QPushButton::clicked, this, &QmitkLongiTrackView::OnSegmentAccepted);

  return group;
}

QWidget* QmitkLongiTrackView::CreateLesionGroup()
{
  auto* group = new QGroupBox(tr("Lesions"), m_Parent);
  auto* layout = new QVBoxLayout(group);

  m_LesionTable = new QTableWidget(0, ColumnCount, group);
  m_LesionTable->setHorizontalHeaderLabels({ tr("Lesion"), tr("BL"), tr("FU"), tr("Next / result") });
  m_LesionTable->horizontalHeaderItem(NextColumn)->setToolTip(
    tr("The lesion's next step in the pair; once nothing is left, baseline -> follow-up volume and the change. "
       "* marks a mask edited by hand."));
  m_LesionTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_LesionTable->setSelectionMode(QAbstractItemView::SingleSelection);
  m_LesionTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_LesionTable->verticalHeader()->setVisible(false);
  m_LesionTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  m_LesionTable->horizontalHeader()->setStretchLastSection(true);

  for (const auto column : { BaselineColumn, FollowupColumn })
  {
    m_LesionTable->setItemDelegateForColumn(column, new GlyphDelegate(m_LesionTable));
    m_LesionTable->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    m_LesionTable->setColumnWidth(column, GlyphColumnWidth);
  }
  m_LesionTable->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_LesionTable, &QTableWidget::itemSelectionChanged, this, &QmitkLongiTrackView::OnLesionSelected);
  connect(m_LesionTable, &QTableWidget::customContextMenuRequested, this, &QmitkLongiTrackView::OnTableContextMenu);
  layout->addWidget(m_LesionTable, 1);

  auto* actions = new QHBoxLayout;
  std::vector<LesionAction> moreActions;
  for (const auto& info : Actions())
  {
    if (!info.Button)
    {
      moreActions.push_back(info.Action);
      continue;
    }

    auto* button = new QPushButton(tr(info.Label), group);
    if (!info.Keys.isEmpty())
      button->setToolTip(tr("%1 (%2)").arg(tr(info.Label), info.Keys.toString(QKeySequence::NativeText)));

    connect(button, &QPushButton::clicked, this, [this, action = info.Action]() { this->OnAction(action); });
    actions->addWidget(button);
    m_ActionButtons[info.Action] = button;
  }

  // Filled when it opens, so that every entry is enabled for the focused lesion as it is then.
  m_MoreButton = new QToolButton(group);
  m_MoreButton->setText(tr("More"));
  m_MoreButton->setPopupMode(QToolButton::InstantPopup);
  auto* moreMenu = new QMenu(m_MoreButton);
  connect(moreMenu, &QMenu::aboutToShow, this, [this, moreMenu, moreActions]()
    {
      moreMenu->clear();
      this->FillActionMenu(moreMenu, moreActions);
    });
  m_MoreButton->setMenu(moreMenu);
  actions->addWidget(m_MoreButton);
  layout->addLayout(actions);

  m_Hint = new QLabel(group);
  m_Hint->setWordWrap(true);
  layout->addWidget(m_Hint);

  return group;
}

void QmitkLongiTrackView::CreateShortcuts()
{
  for (const auto& info : Actions())
  {
    if (info.Keys.isEmpty())
      continue;

    auto* shortcut = new QShortcut(info.Keys, m_Parent);
    shortcut->setContext(Qt::WindowShortcut);
    connect(shortcut, &QShortcut::activated, this, [this, action = info.Action]()
      {
        auto* button = m_ActionButtons[action];
        if (button->isEnabled())
          this->OnAction(action);
      });
  }

  const std::vector<std::tuple<QKeySequence, int, bool>> steps = {
    { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N), 1, false },
    { QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P), -1, false },
    { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), 1, true },
    { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P), -1, true }
  };

  for (const auto& [keys, delta, openWorkOnly] : steps)
  {
    auto* shortcut = new QShortcut(keys, m_Parent);
    shortcut->setContext(Qt::WindowShortcut);
    connect(shortcut, &QShortcut::activated, this, [this, delta, openWorkOnly]() { this->OnFocusStep(delta, openWorkOnly); });
  }

  auto* saveShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S), m_Parent);
  saveShortcut->setContext(Qt::WindowShortcut);
  connect(saveShortcut, &QShortcut::activated, this, [this]()
    {
      if (nullptr != m_ActiveCase->GetCase())
        this->SaveCase();
    });

  m_EscapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), m_Parent);
  m_EscapeShortcut->setContext(Qt::WindowShortcut);
  m_EscapeShortcut->setEnabled(false);
  connect(m_EscapeShortcut, &QShortcut::activated, this, [this]()
    {
      if (auto* points = m_ActiveCase->GetPointSets(); nullptr != points)
        points->SetMode(mitk::LongiTrack::PointSetInteraction::Mode::None);
    });
}

berry::IPartListener::Events::Types QmitkLongiTrackView::GetPartEventTypes() const
{
  return Events::OPENED | Events::CLOSED | Events::VISIBLE | Events::HIDDEN;
}

void QmitkLongiTrackView::PartOpened(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
    m_ActiveCase->SetTrackingDisplay(QmitkLongiTrackDisplays::Find(this->GetSite()->GetPage().GetPointer(), EDITOR_ID));
}

void QmitkLongiTrackView::PartClosed(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
  {
    // The closing editor is still listed while it closes.
    m_DisplayShown = false;
    m_ActiveCase->SetTrackingDisplay(nullptr);
    this->RefreshDisplayOverlay();
  }
  else if (TaskListViewId == partRef->GetId())
  {
    this->ShowTaskListOverlay(false);
  }
}

void QmitkLongiTrackView::PartVisible(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
  {
    m_DisplayShown = true;
    m_ActiveCase->SetTrackingDisplay(QmitkLongiTrackDisplays::Find(this->GetSite()->GetPage().GetPointer(), EDITOR_ID));
    this->RefreshDisplayOverlay();
  }
  else if (TaskListViewId == partRef->GetId())
  {
    this->ShowTaskListOverlay(true);
  }
}

void QmitkLongiTrackView::PartHidden(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
  {
    m_DisplayShown = false;
    this->RefreshDisplayOverlay();
  }
  else if (TaskListViewId == partRef->GetId())
  {
    this->ShowTaskListOverlay(false);
  }
}

void QmitkLongiTrackView::NodeAdded(const mitk::DataNode* node)
{
  if (mitk::LongiTrack::Case::IsCaseNode(node))
    this->RefreshCases();
}

void QmitkLongiTrackView::NodeRemoved(const mitk::DataNode* node)
{
  if (mitk::LongiTrack::Case::IsCaseNode(node))
    QMetaObject::invokeMethod(this, [this]() { this->RefreshCases(); }, Qt::QueuedConnection);
}

void QmitkLongiTrackView::OnCaseChanged()
{
  for (const auto& connection : m_CaseConnections)
    QObject::disconnect(connection);
  m_CaseConnections.clear();

  if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
  {
    m_CaseConnections.push_back(connect(session->GetCase(), &mitk::LongiTrack::Case::Changed, this, &QmitkLongiTrackView::Refresh));
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::BusyChanged, this, &QmitkLongiTrackView::Refresh));
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::Propagated, this, [this]()
      {
        this->FocusVerificationWork(false);
      }));
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::Progress, this, [this](const QString& message)
      {
        m_ProgressMessage->setText(message);
      }));
    // Queued: a message box runs an event loop, which must not run inside
    // the session's or the point sets' own call stack.
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::Failed, this, [this](const QString& message)
      {
        QMessageBox::warning(m_Parent, tr("LongiTrack"), message);
      }, Qt::QueuedConnection));

    auto* points = m_ActiveCase->GetPointSets();
    m_CaseConnections.push_back(connect(points, &mitk::LongiTrack::PointSetInteraction::ModeChanged, this, &QmitkLongiTrackView::Refresh));
    m_CaseConnections.push_back(connect(points, &mitk::LongiTrack::PointSetInteraction::ActionFailed, this, [this](const QString& message)
      {
        QMessageBox::warning(m_Parent, tr("LongiTrack"), message);
      }, Qt::QueuedConnection));
    m_CaseConnections.push_back(connect(points, &mitk::LongiTrack::PointSetInteraction::LesionPrompted, this, [this](const QString& lesion)
      {
        m_ActiveCase->SetFocusedLesion(lesion.toStdString());
      }));

    m_CaseConnections.push_back(connect(m_ActiveCase->GetVolumes(), &mitk::LongiTrack::Volumes::Changed, this, &QmitkLongiTrackView::RefreshLesions));
    // Volumes follow every change of a segmentation, also edits with the
    // Segmentation tools, which the case does not signal.
    m_CaseConnections.push_back(connect(m_ActiveCase->GetVolumes(), &mitk::LongiTrack::Volumes::Changed, this, &QmitkLongiTrackView::RefreshSaveState));
  }

  this->RefreshCases();
  this->Refresh();
}

void QmitkLongiTrackView::Refresh()
{
  if (nullptr == m_Parent)
    return;

  m_Refreshing = true;
  this->RefreshTimepoints();
  this->RefreshBackend();
  this->RefreshPair();
  this->RefreshPhase();
  this->RefreshLesions();
  this->RefreshActions();
  this->RefreshDisplayOverlay();
  this->RefreshDecisionPlate();
  m_Refreshing = false;
}

void QmitkLongiTrackView::RefreshCases()
{
  const bool wasRefreshing = m_Refreshing;
  m_Refreshing = true;

  m_CaseNodes.clear();
  m_CaseCombo->clear();

  const auto allNodes = this->GetDataStorage()->GetAll();
  for (const auto& node : *allNodes)
  {
    if (mitk::LongiTrack::Case::IsCaseNode(node))
    {
      m_CaseNodes.push_back(node);
      m_CaseCombo->addItem(QString::fromStdString(node->GetName()));
    }
  }

  m_CaseCombo->addItem(tr("New case..."));
  m_CaseCombo->addItem(tr("Open case..."));

  const auto* aCase = m_ActiveCase->GetCase();
  const auto active = nullptr != aCase ? std::find(m_CaseNodes.begin(), m_CaseNodes.end(), aCase->GetTaskListNode()) : m_CaseNodes.end();

  if (m_CaseNodes.end() != active)
  {
    m_CaseCombo->setCurrentIndex(static_cast<int>(std::distance(m_CaseNodes.begin(), active)));
  }
  else
  {
    m_CaseCombo->insertItem(0, tr("No case"));
    m_CaseCombo->setCurrentIndex(0);
    m_CaseNodes.insert(m_CaseNodes.begin(), nullptr);
  }

  m_Refreshing = wasRefreshing;
}

void QmitkLongiTrackView::RefreshTimepoints()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const bool idle = nullptr != session && !session->IsBusy();
  const int current = m_Timepoints->currentRow();

  this->RefreshSaveState();

  const QSignalBlocker blocker(m_Timepoints);
  m_Timepoints->clear();

  if (nullptr != aCase)
  {
    for (std::size_t tp = 0; tp < aCase->GetNumberOfTimepoints(); ++tp)
    {
      m_Timepoints->addItem(QString("TP%1  %2  (%3)").arg(tp + 1)
        .arg(QString::fromStdString(aCase->GetDisplayName(tp)))
        .arg(QString::fromStdString(aCase->GetImageNode(tp)->GetName())));
    }
    m_Timepoints->setCurrentRow(std::min(current, m_Timepoints->count() - 1));
  }

  const bool canReorder = nullptr != aCase && aCase->CanReorder();
  const int row = m_Timepoints->currentRow();
  m_TimepointUp->setVisible(canReorder);
  m_TimepointDown->setVisible(canReorder);
  m_TimepointUp->setEnabled(idle && row > 0);
  m_TimepointDown->setEnabled(idle && row >= 0 && row + 1 < m_Timepoints->count());
  m_AppendTimepoint->setEnabled(idle);
  m_CaseCombo->setEnabled(nullptr == session || !session->IsBusy());
}

void QmitkLongiTrackView::RefreshBackend()
{
  const auto* session = m_ActiveCase->GetSession();
  const bool connected = nullptr != m_ActiveCase->GetBackend();
  if (connected)
    m_BackendStatus->setText(tr("mock backend"));
  else
    m_BackendStatus->setText(m_ConnectError.isEmpty() ? tr("not connected") : tr("not connected: %1").arg(m_ConnectError));

  m_ConnectButton->setVisible(!connected);
  m_ConnectButton->setEnabled(nullptr == session || !session->IsBusy());
  m_MockPlate->setVisible(connected);

  m_Quality->setCurrentText(QString::fromStdString(mitk::LongiTrack::ToString(QmitkLongiTrackPreferences::GetQuality())));

  const bool busy = nullptr != session && session->IsBusy();
  if (busy != m_ActivityRow->isVisible())
  {
    m_ProgressMessage->clear();
    m_ActivityRow->setVisible(busy);
  }
}

void QmitkLongiTrackView::RefreshPair()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const bool idle = nullptr != session && !session->IsBusy();

  m_PairGroup->setEnabled(nullptr != aCase);
  m_PairCombo->clear();

  if (nullptr == aCase)
  {
    m_PairProgress->clear();
    return;
  }

  for (std::size_t pair = 0; pair < aCase->GetNumberOfPairs(); ++pair)
    m_PairCombo->addItem(QString("TP%1 -> TP%2").arg(pair + 1).arg(pair + 2));

  const auto pair = m_ActiveCase->GetPair();
  m_PairCombo->setCurrentIndex(static_cast<int>(pair));
  m_PairCombo->setEnabled(idle);
  m_PreviousPair->setEnabled(idle && pair > 0);
  m_NextPair->setEnabled(idle && pair + 1 < aCase->GetNumberOfPairs());

  const auto progress = mitk::LongiTrack::GetPairProgress(*aCase, pair);
  m_PairProgress->setText(tr("%1 verified, %2 segmented, %3 stale, %4 pending")
    .arg(progress.Verified).arg(progress.Segmented).arg(progress.Stale).arg(progress.Pending));
}

void QmitkLongiTrackView::RefreshPhase()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const auto* points = m_ActiveCase->GetPointSets();
  const bool idle = nullptr != session && !session->IsBusy();

  const QStringList names = { tr("Prompt"), tr("Propagate"), tr("Verify"), tr("Segment"), tr("Review") };
  QStringList steps;
  const int current = nullptr != aCase ? static_cast<int>(mitk::LongiTrack::GetPhase(*aCase, m_ActiveCase->GetPair())) : -1;
  for (int i = 0; i < names.size(); ++i)
    steps << (i == current ? QString("<b>%1</b>").arg(names[i]) : names[i]);
  m_PhaseSteps->setText(steps.join(" &gt; "));

  const bool promptMode = nullptr != points && mitk::LongiTrack::PointSetInteraction::Mode::Prompt == points->GetMode();
  {
    const QSignalBlocker blocker(m_PromptMode);
    m_PromptMode->setChecked(promptMode);
  }
  m_PromptMode->setEnabled(idle);
  m_EscapeShortcut->setEnabled(nullptr != points && mitk::LongiTrack::PointSetInteraction::Mode::None != points->GetMode());

  const bool hasBackend = nullptr != session && session->HasBackend();
  const auto pair = m_ActiveCase->GetPair();
  const bool canPropagate = nullptr != aCase && !aCase->GetPropagationInputs(pair).empty();
  const bool canSegment = nullptr != aCase && !aCase->GetSegmentationRequests(pair).empty();
  m_Propagate->setEnabled(idle && hasBackend && canPropagate);
  m_Segment->setEnabled(idle && hasBackend && canSegment);

  const auto noBackend = hasBackend ? QString() : tr("Connect a backend first");
  m_Propagate->setToolTip(noBackend);
  m_Segment->setToolTip(noBackend);

  // Only while the pair has work for them; otherwise nothing is held up.
  const bool blocked = nullptr != aCase && !hasBackend && (canPropagate || canSegment);
  m_NotConnectedPlate->setVisible(blocked);
  m_PhaseConnectButton->setVisible(blocked);
  m_PhaseConnectButton->setEnabled(idle);
}

void QmitkLongiTrackView::RefreshLesions()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* volumes = m_ActiveCase->GetVolumes();

  const QSignalBlocker blocker(m_LesionTable);
  m_LesionTable->setRowCount(0);
  m_Rows.clear();

  if (nullptr == aCase || nullptr == volumes)
    return;

  const auto pair = m_ActiveCase->GetPair();
  m_Rows = mitk::LongiTrack::GetLesionRows(*aCase, pair);
  m_LesionTable->setRowCount(static_cast<int>(m_Rows.size()));

  const auto greyed = m_LesionTable->palette().color(QPalette::Disabled, QPalette::Text);
  const auto focused = m_ActiveCase->GetFocusedLesion();

  for (int row = 0; row < static_cast<int>(m_Rows.size()); ++row)
  {
    const auto& lesion = m_Rows[row];

    QPixmap swatch(12, 12);
    const auto color = aCase->GetLesionColor(lesion.Lesion);
    swatch.fill(QColor::fromRgbF(color.GetRed(), color.GetGreen(), color.GetBlue()));

    auto* name = new QTableWidgetItem(QIcon(swatch), QString("L%1").arg(lesion.Number));
    m_LesionTable->setItem(row, LesionColumn, name);
    m_LesionTable->setItem(row, BaselineColumn, GlyphItem(mitk::LongiTrack::GetBaselineGlyph(lesion), lesion.Baseline, tr("Baseline"), pair, lesion));
    m_LesionTable->setItem(row, FollowupColumn, GlyphItem(mitk::LongiTrack::GetFollowupGlyph(lesion), lesion.Followup, tr("Follow-up"), pair + 1, lesion));
    m_LesionTable->setItem(row, NextColumn, NextItem(*aCase, lesion, pair, volumes->Get(lesion.Lesion, pair), volumes->Get(lesion.Lesion, pair + 1)));

    if (lesion.Inactive)
    {
      for (int column = 0; column < ColumnCount; ++column)
        m_LesionTable->item(row, column)->setForeground(greyed);
    }

    if (focused == lesion.Lesion)
      m_LesionTable->selectRow(row);
  }
}

void QmitkLongiTrackView::RefreshActions()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto focused = m_ActiveCase->GetFocusedLesion();

  for (const auto& [action, button] : m_ActionButtons)
    button->setEnabled(!this->GetActionTimepoints(action).empty());

  const bool anyMore = std::any_of(Actions().begin(), Actions().end(), [this](const ActionInfo& info)
    {
      return !info.Button && !this->GetActionTimepoints(info.Action).empty();
    });
  m_MoreButton->setEnabled(anyMore);

  if (nullptr == aCase || !focused.has_value())
  {
    m_Hint->clear();
    return;
  }

  auto hint = QString::fromStdString(mitk::LongiTrack::GetHint(*aCase, *focused, m_ActiveCase->GetPair()));

  const auto row = std::find_if(m_Rows.begin(), m_Rows.end(), [&](const auto& candidate) { return candidate.Lesion == *focused; });
  const auto* session = m_ActiveCase->GetSession();
  if (m_Rows.end() != row && mitk::LongiTrack::IsBackendStep(mitk::LongiTrack::GetNextStep(*row)) &&
      (nullptr == session || !session->HasBackend()))
    hint += tr(" Connect the backend first.");

  m_Hint->setText(hint);
}

std::vector<std::size_t> QmitkLongiTrackView::GetActionTimepoints(LesionAction action) const
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const auto focused = m_ActiveCase->GetFocusedLesion();
  const bool idle = nullptr != session && !session->IsBusy();
  const bool hasBackend = nullptr != session && session->HasBackend();

  if (nullptr == aCase || !focused.has_value() || !idle || (NeedsBackend(action) && !hasBackend))
    return {};

  return mitk::LongiTrack::GetActionTimepoints(*aCase, *focused, m_ActiveCase->GetPair(), action);
}

void QmitkLongiTrackView::FillActionMenu(QMenu* menu, const std::vector<LesionAction>& actions)
{
  const auto pair = m_ActiveCase->GetPair();

  for (const auto action : actions)
  {
    const auto info = std::find_if(Actions().begin(), Actions().end(), [action](const ActionInfo& candidate) { return candidate.Action == action; });
    const auto label = tr(info->Label);
    const auto timepoints = this->GetActionTimepoints(action);

    // Only what can be done now: a list of mostly disabled entries reads as a wall of text.
    if (timepoints.empty())
      continue;

    // Unlock and Correct can mean either timepoint of the pair; the menu lets the user pick.
    if (timepoints.size() > 1 && (LesionAction::Unlock == action || LesionAction::Correct == action))
    {
      auto* submenu = menu->addMenu(label);
      for (const auto timepoint : timepoints)
      {
        const auto role = timepoint == pair ? tr("baseline") : tr("follow-up");
        submenu->addAction(tr("%1 (TP%2)").arg(role).arg(timepoint + 1), this, [this, action, timepoint]() { this->OnAction(action, timepoint); });
      }
      continue;
    }

    auto* item = menu->addAction(label, this, [this, action]() { this->OnAction(action); });
    if (!info->Keys.isEmpty())
      item->setShortcut(info->Keys);
  }
}

void QmitkLongiTrackView::OnTableContextMenu(const QPoint& position)
{
  const auto row = m_LesionTable->rowAt(position.y());
  if (row < 0 || row >= static_cast<int>(m_Rows.size()))
    return;

  // The menu acts on the focused lesion, so the row under the cursor becomes it.
  m_LesionTable->selectRow(row);

  std::vector<LesionAction> actions;
  for (const auto& info : Actions())
    actions.push_back(info.Action);

  QMenu menu(m_LesionTable);
  this->FillActionMenu(&menu, actions);
  if (!menu.isEmpty())
    menu.exec(m_LesionTable->viewport()->mapToGlobal(position));
}

void QmitkLongiTrackView::FocusVerificationWork(bool next)
{
  const auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  const auto rows = mitk::LongiTrack::GetLesionRows(*aCase, m_ActiveCase->GetPair());
  if (rows.empty())
    return;

  std::size_t start = 0;
  if (next)
  {
    const auto focused = m_ActiveCase->GetFocusedLesion();
    const auto current = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.Lesion == focused; });
    start = rows.end() != current ? static_cast<std::size_t>(current - rows.begin()) + 1 : 0;
  }

  for (std::size_t step = 0; step < rows.size(); ++step)
  {
    const auto& row = rows[(start + step) % rows.size()];
    if (mitk::LongiTrack::HasVerificationWork(row))
    {
      m_ActiveCase->SetFocusedLesion(row.Lesion);
      return;
    }
  }
}

void QmitkLongiTrackView::LeavePromptMode()
{
  if (auto* points = m_ActiveCase->GetPointSets(); nullptr != points)
    points->SetMode(mitk::LongiTrack::PointSetInteraction::Mode::None);
}

void QmitkLongiTrackView::ShowTaskListOverlay(bool show)
{
  m_TaskListOverlay->setVisible(show);
  if (show)
    m_TaskListOverlay->raise();
}

void QmitkLongiTrackView::RefreshDisplayOverlay()
{
  if (nullptr == m_DisplayOverlay)
    return;

  const bool closed = nullptr == m_ActiveCase->GetTrackingDisplay();
  const bool show = nullptr != m_ActiveCase->GetCase() && (closed || !m_DisplayShown);

  if (closed)
  {
    m_DisplayOverlay->SetOverlayText(tr("<b>The tracking display is closed.</b><br/>LongiTrack shows the active pair "
      "in a display of its own. Open it to work on the pair."));
    m_DisplayOverlay->SetButtonText(tr(" Open tracking display"));
  }
  else
  {
    m_DisplayOverlay->SetOverlayText(tr("<b>The tracking display is behind another display.</b><br/>Show it to work on "
      "the active pair."));
    m_DisplayOverlay->SetButtonText(tr(" Show tracking display"));
  }

  m_DisplayOverlay->setVisible(show);
  if (show)
    m_DisplayOverlay->raise();
}

void QmitkLongiTrackView::OnTrackingDisplayChanged()
{
  m_DecisionPlates.reset();

  if (auto* display = m_ActiveCase->GetTrackingDisplay(); nullptr != display)
  {
    // The keys act while the focus is in the display or in this view, which shows the same lesion.
    m_DecisionPlates = std::make_unique<QmitkLongiTrackDecisionPlates>(display, std::vector<QWidget*>{ display, m_Parent });

    // Queued: the action changes the case, whose refresh may remove the plate
    // while its click or key handler still runs.
    connect(m_DecisionPlates.get(), &QmitkLongiTrackDecisionPlates::ActionTriggered, this, [this](LesionAction action, std::size_t timepoint)
      {
        QMetaObject::invokeMethod(this, [this, action, timepoint]() { this->OnAction(action, timepoint); }, Qt::QueuedConnection);
      });

    connect(m_DecisionPlates.get(), &QmitkLongiTrackDecisionPlates::ReturnRequested, this, [this](std::size_t timepoint)
      {
        QMetaObject::invokeMethod(this, [this, timepoint]() { this->ReturnToDecisionPoint(timepoint); }, Qt::QueuedConnection);
      });
  }

  this->RefreshDecisionPlate();
}

void QmitkLongiTrackView::RefreshDecisionPlate()
{
  if (nullptr == m_DecisionPlates)
    return;

  const auto* aCase = m_ActiveCase->GetCase();
  const auto* points = m_ActiveCase->GetPointSets();
  const auto focused = m_ActiveCase->GetFocusedLesion();
  const auto pair = m_ActiveCase->GetPair();

  // The plate decides about one timepoint: Accept's, which prefers an
  // unlocked baseline, otherwise the follow-up that Absent and Not
  // assessable end. Actions on the other timepoint stay in the view.
  std::optional<std::size_t> timepoint;
  std::vector<QmitkLongiTrackDecisionPlate::Option> options;

  if (nullptr != aCase && focused.has_value() && mitk::LongiTrack::PointSetInteraction::Mode::None == points->GetMode())
  {
    for (const auto& info : Actions())
    {
      if (!IsVerification(info.Action))
        continue;

      const auto timepoints = this->GetActionTimepoints(info.Action);
      if (timepoints.empty())
        continue;

      if (!timepoint.has_value())
        timepoint = timepoints.front();

      if (std::find(timepoints.begin(), timepoints.end(), *timepoint) != timepoints.end())
        options.push_back({ info.Action, tr(info.Label), QKeySequence(info.Keys[0].key()) });
    }
  }

  if (options.empty())
  {
    m_DecisionPlates->SetDecision(std::nullopt);
    return;
  }

  const auto lesion = *focused;
  const auto entry = aCase->GetEntry(lesion, *timepoint);
  const auto column = *timepoint == pair ? mitk::LongiTrack::Column::Baseline : mitk::LongiTrack::Column::Followup;
  const auto color = aCase->GetLesionColor(lesion);
  const bool underReview = aCase->IsUnderReview(lesion, *timepoint);

  if (underReview)
  {
    // The decision made before the start moved: its own key keeps it.
    const auto current = PointState::Accepted == entry->State ? LesionAction::Accept
      : (PointState::Absent == entry->State ? LesionAction::Absent : LesionAction::NotAssessable);
    for (auto& option : options)
    {
      if (option.Action == current)
        option.Label = tr("%1 (as before)").arg(option.Label);
    }

    const auto repropagate = this->GetActionTimepoints(LesionAction::Repropagate);
    if (std::find(repropagate.begin(), repropagate.end(), *timepoint) != repropagate.end())
      options.push_back({ LesionAction::Repropagate, tr("New proposal"), QKeySequence(Qt::Key_P) });
  }

  QmitkLongiTrackDecisionPlates::Decision decision;
  decision.Column = column;
  decision.Timepoint = *timepoint;
  decision.Lesion = this->LesionName(lesion);
  decision.Color = QColor::fromRgbF(color.GetRed(), color.GetGreen(), color.GetBlue());
  const auto role = mitk::LongiTrack::Column::Baseline == column ? tr("baseline") : tr("follow-up");
  decision.Title = tr("%1 %2 (TP%3)").arg(this->LesionName(lesion), role).arg(*timepoint + 1);
  decision.Options = options;

  if (underReview)
    decision.Note = tr("Decided before the start moved: keep or change it");
  else if (entry->IsClippedProposal())
    decision.Note = tr("Outside the follow-up's field of view");
  else if (entry->Point.has_value())
    decision.Note = tr("Shift+click or drag to move");
  else
    decision.Note = tr("Shift+click the lesion to set its point");

  // Without a point of its own, the plate stands where the column looks for the lesion.
  decision.Anchor = mitk::LongiTrack::GetJumpTarget(*aCase, lesion, *timepoint);

  // Shown exactly where the point mapper draws the point.
  float visibleDistance = 4.0f;
  points->GetNodes(column).back()->GetFloatProperty("Pointset.2D.distance to plane", visibleDistance);
  decision.VisibleDistance = visibleDistance;

  m_DecisionPlates->SetShiftOpacity(QmitkLongiTrackPreferences::GetPlateShiftOpacity());
  m_DecisionPlates->SetDecision(decision);
}

void QmitkLongiTrackView::ReturnToDecisionPoint(std::size_t timepoint)
{
  auto* display = m_ActiveCase->GetTrackingDisplay();
  const auto* aCase = m_ActiveCase->GetCase();
  const auto lesion = m_ActiveCase->GetFocusedLesion();
  if (nullptr == display || nullptr == aCase || !lesion.has_value())
    return;

  const auto target = mitk::LongiTrack::GetJumpTarget(*aCase, *lesion, timepoint);
  if (!target.has_value())
    return;

  for (const auto& column : mitk::LongiTrack::GetTrackingColumns(display->GetMultiWidgetName(), m_ActiveCase->GetPair()))
  {
    if (column.Timepoint == timepoint)
      mitk::LongiTrack::JumpColumn(display, column, *target);
  }
}

void QmitkLongiTrackView::OnCaseSelected(int index)
{
  if (m_Refreshing || index < 0)
    return;

  if (index >= static_cast<int>(m_CaseNodes.size()))
  {
    if (index == static_cast<int>(m_CaseNodes.size()))
      this->OnNewCase();
    else
      this->OnOpenCase();

    this->RefreshCases();
    return;
  }

  auto* node = m_CaseNodes[index];
  const auto* active = m_ActiveCase->GetCase();
  if (nullptr == node || (nullptr != active && active->GetTaskListNode() == node))
    return;

  if (!this->ConfirmLeavingCase(tr("Switch case")))
  {
    this->RefreshCases();
    return;
  }

  try
  {
    m_ActiveCase->Open(mitk::LongiTrack::Case::Open(this->GetDataStorage(), node));
    this->ShowTrackingDisplay();
  }
  catch (const mitk::Exception& e)
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The case cannot be opened: %1").arg(QString::fromStdString(e.GetDescription())));
    this->RefreshCases();
  }
}

void QmitkLongiTrackView::OnNewCase()
{
  if (!this->ConfirmLeavingCase(tr("New case")))
    return;

  const auto nodes = mitk::LongiTrack::Case::OrderByStudyDate(PickTimepointImages(m_Parent, this->GetDataStorage(),
    tr("New LongiTrack case"),
    tr("Choose the images of all timepoints. If every image has a DICOM Study Date, the case orders them by it. "
       "Until the first lesion is prompted, Up and Down change the order."),
    2, {}));
  if (nodes.empty())
    return;

  const auto patient = PatientName(nodes.front());
  const auto name = patient.isEmpty() ? tr("LongiTrack case") : tr("LongiTrack %1").arg(patient);

  try
  {
    m_ActiveCase->Open(mitk::LongiTrack::Case::Create(this->GetDataStorage(), nodes, name.toStdString()));

    const auto* aCase = m_ActiveCase->GetCase();
    for (std::size_t timepoint = 0; timepoint < aCase->GetNumberOfTimepoints(); ++timepoint)
      ApplyNewTimepointWindow(aCase->GetImageNode(timepoint));

    this->ShowTrackingDisplay();
  }
  catch (const mitk::Exception& e)
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The case cannot be created: %1").arg(QString::fromStdString(e.GetDescription())));
  }
}

void QmitkLongiTrackView::OnOpenCase()
{
  if (!this->ConfirmLeavingCase(tr("Open case")))
    return;

  const auto file = QFileDialog::getOpenFileName(m_Parent, tr("Open LongiTrack case"), QString(),
    tr("LongiTrack case (%1)").arg(mitk::LongiTrack::CaseFileName));
  if (file.isEmpty())
    return;

  std::unique_ptr<mitk::LongiTrack::Case> opened;
  QString error;

  QApplication::setOverrideCursor(Qt::WaitCursor);
  try
  {
    opened = mitk::LongiTrack::Case::OpenFile(this->GetDataStorage(), QFile::encodeName(file).toStdString());
  }
  catch (const mitk::Exception& e)
  {
    error = QString::fromStdString(e.GetDescription());
  }
  QApplication::restoreOverrideCursor();

  if (nullptr == opened)
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The case cannot be opened: %1").arg(error));
    return;
  }

  m_ActiveCase->Open(std::move(opened));
  this->ShowTrackingDisplay();
}

void QmitkLongiTrackView::RefreshSaveState()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const bool idle = nullptr != session && !session->IsBusy();
  const auto directory = nullptr != aCase ? aCase->GetWorkingDirectory() : std::nullopt;

  m_WorkingDirectoryPlate->setVisible(nullptr != aCase && !directory.has_value());
  m_ChooseDirectoryButton->setVisible(nullptr != aCase && !directory.has_value());
  m_ChooseDirectoryButton->setEnabled(idle);
  m_WorkingDirectoryLabel->setVisible(directory.has_value());
  m_SaveCaseButton->setVisible(directory.has_value());

  if (!directory.has_value())
    return;

  const bool unsaved = aCase->HasUnsavedChanges();
  const auto path = QFile::decodeName(QByteArray::fromStdString(directory->string()));
  const auto suffix = unsaved ? tr(" (unsaved changes)") : QString();
  const auto width = std::max(m_WorkingDirectoryLabel->width(), 200) - m_WorkingDirectoryLabel->fontMetrics().horizontalAdvance(suffix);

  m_WorkingDirectoryLabel->setText(m_WorkingDirectoryLabel->fontMetrics().elidedText(path, Qt::ElideMiddle, width) + suffix);
  m_WorkingDirectoryLabel->setToolTip(path);
  m_SaveCaseButton->setEnabled(idle && unsaved);
}

bool QmitkLongiTrackView::ChooseWorkingDirectory()
{
  auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return false;

  const auto directory = QFileDialog::getExistingDirectory(m_Parent, tr("Choose a new or empty folder for the case"));
  if (directory.isEmpty())
    return false;

  QString error;

  QApplication::setOverrideCursor(Qt::WaitCursor);
  try
  {
    aCase->SetWorkingDirectory(QFile::encodeName(directory).toStdString());
  }
  catch (const mitk::Exception& e)
  {
    error = QString::fromStdString(e.GetDescription());
  }
  QApplication::restoreOverrideCursor();

  this->Refresh();

  if (!error.isEmpty())
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The case cannot be saved there: %1").arg(error));
    return false;
  }

  return true;
}

bool QmitkLongiTrackView::SaveCase()
{
  auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return false;

  if (!aCase->GetWorkingDirectory().has_value())
    return this->ChooseWorkingDirectory();

  QString error;

  QApplication::setOverrideCursor(Qt::WaitCursor);
  try
  {
    aCase->Save();
  }
  catch (const mitk::Exception& e)
  {
    error = QString::fromStdString(e.GetDescription());
  }
  QApplication::restoreOverrideCursor();

  this->Refresh();

  if (!error.isEmpty())
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The case could not be saved: %1").arg(error));
    return false;
  }

  return true;
}

bool QmitkLongiTrackView::ConfirmLeavingCase(const QString& title, bool removeOnDiscard)
{
  const auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase || !aCase->HasUnsavedChanges())
    return true;

  const auto name = QString::fromStdString(aCase->GetTaskListNode()->GetName());
  const bool saved = aCase->GetWorkingDirectory().has_value();

  QMessageBox question(QMessageBox::Question, title,
    saved ? tr("The case \"%1\" has unsaved changes.").arg(name) : tr("The case \"%1\" is not saved yet.").arg(name),
    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, m_Parent);
  question.setDefaultButton(QMessageBox::Cancel);

  if (removeOnDiscard)
  {
    // The images the case loaded itself go, too; images picked for New case are the user's and stay.
    const bool loadedImages = aCase->GetOwnNodes().size() > aCase->GetNumberOfTimepoints() + 1;
    auto details = loadedImages
      ? tr("Discard removes the case from the Data Manager: its segmentations, its task list and the images it loaded.")
      : tr("Discard removes the case's segmentations and task list from the Data Manager. The images stay.");
    details += saved ? tr(" The case can be reopened from its working directory as last saved.")
                     : tr(" Its work is lost.");
    question.setInformativeText(details);
  }

  switch (question.exec())
  {
    case QMessageBox::Save:
      return this->SaveCase();
    case QMessageBox::Discard:
      if (removeOnDiscard)
        this->DiscardCase();
      return true;
    default:
      return false;
  }
}

void QmitkLongiTrackView::DiscardCase()
{
  auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  mitk::DataStorage::Pointer storage = aCase->GetDataStorage();
  std::vector<mitk::DataNode::Pointer> nodes;

  // The volumes' statistics first: their masks are the case's segmentations.
  if (const auto* volumes = m_ActiveCase->GetVolumes(); nullptr != volumes)
  {
    for (auto* node : volumes->GetResultNodes())
      nodes.push_back(node);
  }

  for (auto* node : aCase->GetOwnNodes())
    nodes.push_back(node);

  // Closed first: removing a node of the open case would close it with a
  // message for the user that the case was closed.
  m_ActiveCase->Close();

  for (const auto& node : nodes)
    storage->Remove(node);
}

bool QmitkLongiTrackView::PreShutdown(berry::IWorkbench*, bool)
{
  return this->ConfirmLeavingCase(tr("Application shutdown"), false);
}

void QmitkLongiTrackView::OnMoveTimepoint(int delta)
{
  auto* aCase = m_ActiveCase->GetCase();
  const int row = m_Timepoints->currentRow();
  if (nullptr == aCase || row < 0)
    return;

  std::vector<std::size_t> order(aCase->GetNumberOfTimepoints());
  std::iota(order.begin(), order.end(), std::size_t(0));
  std::swap(order[row], order[row + delta]);

  this->Run([&]() { aCase->Reorder(order); });
  m_Timepoints->setCurrentRow(row + delta);
}

void QmitkLongiTrackView::OnAppendTimepoint()
{
  auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  std::set<const mitk::DataNode*> excluded;
  for (std::size_t tp = 0; tp < aCase->GetNumberOfTimepoints(); ++tp)
    excluded.insert(aCase->GetImageNode(tp));

  const auto nodes = PickTimepointImages(m_Parent, this->GetDataStorage(), tr("Append timepoint"),
    tr("Choose the image of the new last timepoint."), 1, excluded);
  if (!nodes.empty() && this->Run([&]() { aCase->AppendTimepoint(nodes.front()); }))
    ApplyNewTimepointWindow(aCase->GetImageNode(aCase->GetNumberOfTimepoints() - 1));
}

void QmitkLongiTrackView::Connect(bool quietly)
{
  m_ConnectError.clear();

  if (quietly)
  {
    try
    {
      m_ActiveCase->SetBackend(std::make_shared<QmitkLongiTrackMockBackend>());
    }
    catch (const mitk::Exception& e)
    {
      m_ConnectError = QString::fromStdString(e.GetDescription());
    }

    this->Refresh();
    return;
  }

  this->Run([this]() { m_ActiveCase->SetBackend(std::make_shared<QmitkLongiTrackMockBackend>()); });
}

void QmitkLongiTrackView::OnQualitySelected(int index)
{
  const auto quality = mitk::LongiTrack::GetQualities().at(index);
  QmitkLongiTrackPreferences::SetQuality(quality);

  if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
    session->SetQuality(quality);
}

void QmitkLongiTrackView::OnOpenSettings()
{
  QmitkPreferencesDialog dialog(m_Parent);
  dialog.SetSelectedPage("org.mitk.LongiTrackPreferencePage");
  dialog.exec();

  if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
  {
    session->SetQuality(QmitkLongiTrackPreferences::GetQuality());
    session->SetModelLocation(QmitkLongiTrackPreferences::Get()->Get(QmitkLongiTrackPreferences::ModelLocationKey, ""));
  }

  this->Refresh();
}

void QmitkLongiTrackView::OnPairSelected(int index)
{
  const auto* aCase = m_ActiveCase->GetCase();
  if (m_Refreshing || nullptr == aCase || index < 0 || index >= static_cast<int>(aCase->GetNumberOfPairs()))
    return;

  this->ShowTrackingDisplay();
  this->Run([&]() { m_ActiveCase->SetPair(static_cast<std::size_t>(index)); });
}

void QmitkLongiTrackView::OnPromptModeToggled(bool checked)
{
  auto* points = m_ActiveCase->GetPointSets();
  if (m_Refreshing || nullptr == points)
    return;

  if (checked)
    this->ShowTrackingDisplay();

  this->Run([&]() { points->SetMode(checked ? mitk::LongiTrack::PointSetInteraction::Mode::Prompt : mitk::LongiTrack::PointSetInteraction::Mode::None); });
}

void QmitkLongiTrackView::OnPropagate()
{
  auto* session = m_ActiveCase->GetSession();
  if (nullptr == session)
    return;

  // A click after Propagate must not prompt a lesion by accident.
  this->LeavePromptMode();
  this->Run([&]() { session->Propagate(); });
}

void QmitkLongiTrackView::OnSegmentAccepted()
{
  auto* session = m_ActiveCase->GetSession();
  if (nullptr == session)
    return;

  this->LeavePromptMode();
  auto requests = session->GetCase()->GetSegmentationRequests(m_ActiveCase->GetPair());

  QStringList edited;
  for (const auto& request : requests)
  {
    if (session->GetCase()->WouldOverwriteManualEdits(request))
      edited << this->LesionName(request.Lesion);
  }

  if (!edited.isEmpty())
  {
    const auto answer = QMessageBox::question(m_Parent, tr("LongiTrack"),
      tr("The masks of %1 were edited by hand. Overwrite them?").arg(edited.join(", ")),
      QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::No);

    if (QMessageBox::Cancel == answer)
      return;

    if (QMessageBox::No == answer)
    {
      requests.erase(std::remove_if(requests.begin(), requests.end(),
        [&](const auto& request) { return session->GetCase()->WouldOverwriteManualEdits(request); }), requests.end());
    }
  }

  this->Run([&]() { session->Segment(requests); });
}

void QmitkLongiTrackView::OnLesionSelected()
{
  if (m_Refreshing)
    return;

  const auto selected = m_LesionTable->selectionModel()->selectedRows();
  if (selected.isEmpty())
    return;

  const auto row = selected.front().row();
  if (row >= 0 && row < static_cast<int>(m_Rows.size()))
  {
    this->ShowTrackingDisplay();
    m_ActiveCase->SetFocusedLesion(m_Rows[row].Lesion);
  }
}

void QmitkLongiTrackView::OnFocusStep(int delta, bool openWorkOnly)
{
  if (m_Rows.empty())
    return;

  const auto focused = m_ActiveCase->GetFocusedLesion();
  int row = -1;
  for (int i = 0; i < static_cast<int>(m_Rows.size()); ++i)
  {
    if (focused == m_Rows[i].Lesion)
      row = i;
  }

  const int count = static_cast<int>(m_Rows.size());
  for (int step = 1; step <= count; ++step)
  {
    const int candidate = ((row < 0 ? (delta > 0 ? -1 : 0) : row) + delta * step + count * step) % count;
    if (!openWorkOnly || HasOpenWork(m_Rows[candidate]))
    {
      m_ActiveCase->SetFocusedLesion(m_Rows[candidate].Lesion);
      return;
    }
  }
}

void QmitkLongiTrackView::OnAction(LesionAction action, std::optional<std::size_t> chosenTimepoint)
{
  auto* aCase = m_ActiveCase->GetCase();
  auto* session = m_ActiveCase->GetSession();
  const auto focused = m_ActiveCase->GetFocusedLesion();
  if (nullptr == aCase || !focused.has_value())
    return;

  const auto lesion = *focused;
  const auto pair = m_ActiveCase->GetPair();
  const auto timepoints = mitk::LongiTrack::GetActionTimepoints(*aCase, lesion, pair, action);
  if (timepoints.empty())
    return;

  auto timepoint = chosenTimepoint.value_or(timepoints.front());

  // Unlock and Correct can mean either timepoint of the pair; the user picks,
  // unless a menu entry did already.
  if (!chosenTimepoint.has_value() && timepoints.size() > 1 && (LesionAction::Unlock == action || LesionAction::Correct == action))
  {
    QMenu menu(m_Parent);
    for (const auto tp : timepoints)
    {
      const auto role = tp == pair ? tr("baseline") : tr("follow-up");
      menu.addAction(tr("%1 (TP%2)").arg(role).arg(tp + 1))->setData(static_cast<qulonglong>(tp));
    }

    const auto* chosen = menu.exec(QCursor::pos());
    if (nullptr == chosen)
      return;

    timepoint = static_cast<std::size_t>(chosen->data().toULongLong());
  }

  bool done = false;

  switch (action)
  {
    case LesionAction::Accept:
      done = this->Run([&]() { aCase->Accept(lesion, timepoint); });
      break;

    case LesionAction::Absent:
    case LesionAction::NotAssessable:
    {
      const auto later = aCase->GetNumberOfLaterEntries(lesion, timepoint);
      if (later > 0 && !this->Confirm(tr("%1 has entries on %2 later timepoint(s). Ending its chain here removes them. Continue?")
          .arg(this->LesionName(lesion)).arg(later)))
        return;

      if (LesionAction::Absent == action)
        done = this->Run([&]() { aCase->MarkAbsent(lesion, timepoint); });
      else
        done = this->Run([&]() { aCase->MarkNotAssessable(lesion, timepoint); });
      break;
    }

    case LesionAction::Unskip:
      this->Run([&]() { aCase->Unskip(lesion, timepoint); });
      break;

    case LesionAction::Unlock:
      this->Run([&]() { aCase->Unlock(lesion, timepoint); });
      break;

    case LesionAction::Repropagate:
      if (this->Confirm(tr("Propagate %1 again? Its decision on the follow-up is replaced by the new proposal.").arg(this->LesionName(lesion))))
      {
        this->LeavePromptMode();
        this->Run([&]() { session->Repropagate(lesion); });
      }
      break;

    case LesionAction::Resegment:
    {
      const auto request = aCase->GetResegmentationRequest(lesion, pair);
      const auto question = aCase->WouldOverwriteManualEdits(request)
        ? tr("%1 has a mask edited by hand. Segment it again and overwrite its masks of this pair?")
        : tr("Segment %1 again? This replaces its masks of this pair.");

      if (this->Confirm(question.arg(this->LesionName(lesion))))
      {
        this->LeavePromptMode();
        this->Run([&]() { session->Segment({ request }); });
      }
      break;
    }

    case LesionAction::Correct:
      this->Correct(lesion, timepoint);
      break;

    case LesionAction::Delete:
      if (this->Confirm(tr("Delete %1 on all timepoints?").arg(this->LesionName(lesion))))
        this->Run([&]() { aCase->DeleteLesion(lesion); });
      break;
  }

  if (!done || !IsVerification(action))
    return;

  // A start that was just accepted again may leave its follow-up to verify again: the walk stays then.
  const auto rows = mitk::LongiTrack::GetLesionRows(*aCase, pair);
  const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& candidate) { return candidate.Lesion == lesion; });
  if (rows.end() == row || !mitk::LongiTrack::HasVerificationWork(*row))
    this->FocusVerificationWork(true);
}

void QmitkLongiTrackView::Correct(const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint)
{
  auto* aCase = m_ActiveCase->GetCase();
  this->ShowTrackingDisplay();
  m_ActiveCase->SetFocusedLesion(lesion);

  aCase->GetSegmentation(timepoint)->SetActiveLabel(static_cast<mitk::Label::PixelType>(aCase->GetLesionNumber(lesion)));

  // The Segmentation view listens on these channels only once it exists.
  this->GetSite()->GetPage()->ShowView(SegmentationViewId);

  auto* selectionService = mitk::CoreServices::GetNodeSelectionService();
  selectionService->SendSelection("org.mitk.views.segmentation/referenceNode", { aCase->GetImageNode(timepoint) });
  selectionService->SendSelection("org.mitk.views.segmentation/workingNode", { aCase->GetSegmentationNode(timepoint) });
}

void QmitkLongiTrackView::CloseTaskListView()
{
  auto view = this->GetSite()->GetPage()->FindView(TaskListViewId);
  if (view.IsNotNull())
    this->GetSite()->GetPage()->HideView(view);
}

void QmitkLongiTrackView::ShowTrackingDisplay()
{
  if (nullptr == m_ActiveCase->GetCase())
    return;

  try
  {
    m_ActiveCase->SetTrackingDisplay(QmitkLongiTrackDisplays::Show(this->GetSite()->GetPage().GetPointer(), EDITOR_ID));
  }
  catch (const mitk::Exception& e)
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The tracking display could not be opened: %1").arg(QString::fromStdString(e.GetDescription())));
  }
}

template <class TAction>
bool QmitkLongiTrackView::Run(TAction action)
{
  bool done = false;

  try
  {
    action();
    done = true;
  }
  catch (const mitk::LongiTrack::CaseBusyException&)
  {
    QMessageBox::information(m_Parent, tr("LongiTrack"), tr("The case cannot change while a backend call runs."));
  }
  catch (const mitk::Exception& e)
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), QString::fromStdString(e.GetDescription()));
  }

  // Actions start from combo boxes, too, which the refresh rebuilds.
  QMetaObject::invokeMethod(this, [this]() { this->Refresh(); }, Qt::QueuedConnection);
  return done;
}

bool QmitkLongiTrackView::Confirm(const QString& question)
{
  return QMessageBox::Yes == QMessageBox::question(m_Parent, tr("LongiTrack"), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
}

QString QmitkLongiTrackView::LesionName(const mitk::LongiTrack::LesionUID& lesion) const
{
  const auto* aCase = m_ActiveCase->GetCase();
  return nullptr != aCase ? QString("L%1").arg(aCase->GetLesionNumber(lesion)) : QString();
}
