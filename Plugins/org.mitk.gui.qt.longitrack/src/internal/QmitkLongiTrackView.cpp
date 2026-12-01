/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackView.h"

#include "QmitkLongiTrackActiveCase.h"
#include "QmitkLongiTrackClientInstall.h"
#include "QmitkLongiTrackDisplays.h"
#include "QmitkLongiTrackExplorationView.h"
#include "QmitkLongiTrackPreferences.h"
#include "QmitkLongiTrackTimepointsDialog.h"
#include "QmitkLongiTrackViewIcons.h"
#include "QmitkLongiTrackViewSwitch.h"
#include "mitkPluginActivator.h"

#include <QmitkButtonOverlayWidget.h>
#include <QmitkIconTheme.h>
#include <QmitkInfoCard.h>
#include <QmitkLongiTrackDecisionPlates.h>
#include <QmitkLongiTrackGlyphs.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkNodeSelectionDialog.h>
#include <QmitkPreferencesDialog.h>
#include <QmitkSingleNodeSelectionWidget.h>

#include <berryIWorkbenchPage.h>
#include <berryPlatformUI.h>

#include <mitkCoreServices.h>
#include <mitkINodeSelectionService.h>
#include <mitkLevelWindow.h>
#include <mitkLongiTrackExploration.h>
#include <mitkNodePredicateFunction.h>
#include <mitkPropertyNameHelper.h>
#include <mitkToolManagerProvider.h>

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QThread>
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

      // A not-assessable lesion has no value, so its bar is not turned green when the lesion is complete.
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
   *  verification actions get buttons, with a label short enough for the
   *  narrow view; the others are in the More menu. */
  struct ActionInfo
  {
    LesionAction Action;
    const char* Label;
    QKeySequence Keys;

    /** Null for an action in the More menu. */
    const char* ButtonLabel;

    /** The key on the decision plate, if the plate offers the action. The
     *  plate keys are plain letters around Shift, for the left hand while
     *  the right one holds the mouse. None of them may be a key of a
     *  Segmentation tool, such as nnInteractive's R, U, C, T, P, B, S, L
     *  and V: Qt fires neither of two shortcuts on one key, so both would
     *  stop working. Ask-again actions share W; they never meet on one
     *  plate. */
    QKeySequence PlateKey;
  };

  const std::vector<ActionInfo>& Actions()
  {
    static const std::vector<ActionInfo> actions = {
      { LesionAction::Accept, "Accept", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_A), "Accept", QKeySequence(Qt::Key_A) },
      { LesionAction::AcceptMask, "Accept mask", QKeySequence(), nullptr, QKeySequence(Qt::Key_A) },
      { LesionAction::Absent, "Absent", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R), "Absent", QKeySequence(Qt::Key_Q) },
      { LesionAction::NotAssessable, "Not assessable", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_X), "N/A", QKeySequence(Qt::Key_X) },
      { LesionAction::Unskip, "Un-skip", QKeySequence(), nullptr, QKeySequence() },
      { LesionAction::Unlock, "Unlock", QKeySequence(), nullptr, QKeySequence() },
      { LesionAction::Repropagate, "Re-propagate", QKeySequence(), nullptr, QKeySequence(Qt::Key_W) },
      { LesionAction::Resegment, "Re-segment", QKeySequence(), nullptr, QKeySequence(Qt::Key_W) },
      { LesionAction::Correct, "Correct", QKeySequence(), nullptr, QKeySequence(Qt::Key_E) },
      { LesionAction::Delete, "Delete", QKeySequence(), nullptr, QKeySequence() }
    };
    return actions;
  }

  QKeySequence PlateKeyOf(LesionAction action)
  {
    const auto info = std::find_if(Actions().begin(), Actions().end(), [action](const ActionInfo& candidate) { return candidate.Action == action; });
    return Actions().end() != info ? info->PlateKey : QKeySequence();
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
  QString VolumeText(const std::optional<double>& milliliters, const std::optional<mitk::LongiTrack::LesionEntry>& entry)
  {
    if (milliliters.has_value())
      return QString::number(*milliliters, 'f', 2);

    if (entry.has_value() && PointState::NotAssessable == entry->State)
      return "n/a";

    return entry.has_value() && entry->MaskStale ? QObject::tr("stale") : "-";
  }

  /** The Next / result cell: the lesion's next step, with the hint as tooltip. Once the masks are computed, its
   *  values, "<baseline> -> <follow-up> ml (<change>%)": "stale" for a side whose mask is outdated, and an asterisk
   *  after a side whose mask was edited by hand. While masks wait for review, the row is not green and the hint leads
   *  the tooltip. */
  QTableWidgetItem* NextItem(const mitk::LongiTrack::Case& aCase, const std::vector<mitk::LongiTrack::LesionRow>& rows,
    const mitk::LongiTrack::LesionRow& row, std::size_t pair, const std::optional<double>& baseline, const std::optional<double>& followup)
  {
    const auto step = mitk::LongiTrack::GetNextStep(row);
    if (!mitk::LongiTrack::ShowsVolumes(row))
    {
      auto* item = new QTableWidgetItem(QString::fromStdString(mitk::LongiTrack::ToString(step, pair)));
      item->setToolTip(QString::fromStdString(mitk::LongiTrack::GetHint(aCase, rows, row.Lesion, pair)));
      return item;
    }

    QStringList notes;
    if (NextStep::None != step)
      notes << QString::fromStdString(mitk::LongiTrack::GetHint(aCase, rows, row.Lesion, pair));
    const auto sideText = [&](const std::optional<double>& milliliters, const std::optional<mitk::LongiTrack::LesionEntry>& entry,
      std::size_t timepoint, const QString& side)
      {
        auto text = VolumeText(milliliters, entry);
        if (entry.has_value() && entry->MaskStale)
          notes << QObject::tr("The %1 mask (TP%2) is outdated.").arg(side).arg(timepoint + 1);
        if (aCase.IsEditedByHand(row.Lesion, timepoint))
        {
          text += "*";
          notes << QObject::tr("* The %1 mask (TP%2) was edited by hand.").arg(side).arg(timepoint + 1);
        }
        return text;
      };

    auto text = sideText(baseline, row.Baseline, pair, QObject::tr("baseline"));
    if (baseline.has_value() && !followup.has_value())
      text += " ml";
    text += " -> " + sideText(followup, row.Followup, pair + 1, QObject::tr("follow-up"));
    if (followup.has_value())
      text += " ml";
    if (baseline.has_value() && followup.has_value())
    {
      if (const auto change = mitk::LongiTrack::GetPercentChange(*baseline, *followup); change.has_value())
        text += QString::asprintf(" (%+.1f%%)", *change);
    }

    auto* item = new QTableWidgetItem(text);
    item->setToolTip(notes.join("\n"));
    return item;
  }

  /** "TP1 2024-03-12 -> TP2 2024-09-01", without the dates the images lack, and where the pair's work stands: lesions
   *  with open work, else lesions whose start waits in an earlier pair, else "done" once the pair has lesions to
   *  track. */
  QString PairLabel(const mitk::LongiTrack::Case& aCase, std::size_t pair, std::size_t open, const mitk::LongiTrack::PairProgress& progress)
  {
    const auto label = QString("%1 -> %2").arg(QString::fromStdString(aCase.GetShortTimepointLabel(pair)),
      QString::fromStdString(aCase.GetShortTimepointLabel(pair + 1)));

    if (open > 0)
      return QObject::tr("%1: %2 open").arg(label).arg(open);

    if (progress.Pending > 0)
      return QObject::tr("%1: %2 pending").arg(label).arg(progress.Pending);

    // With nothing open, each active lesion is complete, which counts it as verified.
    return progress.Verified > 0 ? QObject::tr("%1: done").arg(label) : label;
  }

  QString PairProgressText(const mitk::LongiTrack::PairProgress& progress)
  {
    return QObject::tr("%1 verified, %2 segmented, %3 reviewed, %4 stale, %5 pending")
      .arg(progress.Verified).arg(progress.Segmented).arg(progress.Reviewed).arg(progress.Stale).arg(progress.Pending);
  }

  /** Gives a node that just became a timepoint the window of the preferences, if they name one. */
  void ApplyNewTimepointWindow(mitk::DataNode* node)
  {
    const auto setting = QmitkLongiTrackPreferences::GetWindow(QmitkLongiTrackPreferences::GetInitialWindow());
    if (!setting.has_value())
      return;

    // Starting from the node's own window keeps its range; SetLevelWindow widens it where needed.
    mitk::LevelWindow levelWindow;
    if (!node->GetLevelWindow(levelWindow))
      levelWindow.SetAuto(static_cast<const mitk::Image*>(node->GetData()));

    levelWindow.SetLevelWindow(setting->Level, setting->Width);
    node->SetLevelWindow(levelWindow);
  }

  /** The DICOM attribute's value if every image has it and all agree; empty otherwise. */
  QString CommonDicomValue(const std::vector<const mitk::DataNode*>& imageNodes, unsigned int group, unsigned int element)
  {
    QString common;

    for (std::size_t i = 0; i < imageNodes.size(); ++i)
    {
      const auto* data = imageNodes[i]->GetData();
      std::string value;
      if (nullptr == data || !mitk::GetDICOMPropertyValue(group, element, data->GetPropertyList(), value))
        return {};

      const auto trimmed = QString::fromStdString(value).trimmed();
      if (trimmed.isEmpty() || (0 != i && trimmed != common))
        return {};

      common = trimmed;
    }

    return common;
  }

  /** "Family, Given Middle" from a DICOM person name, "Family^Given^Middle^Prefix^Suffix". */
  QString FormatPersonName(const QString& name)
  {
    auto parts = name.split('^');
    for (auto& part : parts)
      part = part.trimmed();

    const auto family = parts.takeFirst();
    parts.removeAll(QString());
    return parts.isEmpty() ? family : QString("%1, %2").arg(family, parts.join(' '));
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

  /** "host:port, connected", and the model and where it runs once a call has reported it. */
  QString DescribeConnection(const mitk::LongiTrack::WorkerBackend& backend)
  {
    const auto& settings = backend.GetSettings();
    auto text = QObject::tr("%1:%2, connected").arg(QString::fromStdString(settings.Host), QString::number(settings.Port));

    if (const auto model = backend.GetModelInfo(); model.has_value())
    {
      const auto& name = model->Name.empty() ? model->Folder : model->Name;
      text += QObject::tr(", %1 on %2").arg(QString::fromStdString(name), QString::fromStdString(model->Device));
    }

    return text;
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

  // The plate goes with the view, so the column's notice must show again.
  // Through the activator, not m_ActiveCase: that pointer is taken at
  // construction, while GetActiveCase() is null once the case is gone.
  if (auto* activeCase = mitk::PluginActivator::GetActiveCase(); nullptr != activeCase)
    activeCase->SetPlateSubject(std::nullopt);
}

void QmitkLongiTrackView::CreateQtPartControl(QWidget* parent)
{
  m_Parent = parent;
  auto* layout = new QVBoxLayout(parent);

  auto* viewSwitch = new QmitkLongiTrackViewSwitch(QmitkLongiTrackViewSwitch::View::Tracking, parent);
  connect(viewSwitch, &QmitkLongiTrackViewSwitch::OtherViewRequested, this, [this]()
    {
      const auto view = this->GetSite()->GetPage()->ShowView(QString::fromStdString(QmitkLongiTrackExplorationView::VIEW_ID));
      if (auto* exploration = dynamic_cast<QmitkLongiTrackExplorationView*>(view.GetPointer()); nullptr != exploration)
        exploration->ShowExplorationDisplay();
    });
  layout->addWidget(viewSwitch, 0, Qt::AlignRight);

  layout->addWidget(this->CreateCaseGroup());
  layout->addWidget(this->CreateBackendGroup());

  auto* pairArea = new QWidget(parent);
  auto* pairLayout = new QVBoxLayout(pairArea);
  pairLayout->setContentsMargins(0, 0, 0, 0);
  pairLayout->addWidget(this->CreatePairGroup());
  pairLayout->addWidget(this->CreateLesionGroup(), 1);
  layout->addWidget(pairArea, 1);

  // The pair's work happens in the tracking display; without it, these
  // controls would act on what nobody sees. The view switch, the case and
  // the backend stay usable. The overlay's parent is never disabled, which
  // would disable its button, too.
  m_DisplayOverlay = new QmitkButtonOverlayWidget(pairArea);
  m_DisplayOverlay->SetButtonIcon(QmitkLongiTrackViewIcons::Get(VIEW_ID));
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
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::PairChanged, this, [this]() { m_Correction.reset(); });
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::FocusChanged, this, [this]()
    {
      if (m_Correction.has_value() && m_ActiveCase->GetFocusedLesion() != m_Correction->Lesion)
        m_Correction.reset();

      this->SelectFocusInSegmentationView();
    });
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::CaseClosed, this, [this](const QString& reason)
    {
      QMessageBox::information(m_Parent, tr("LongiTrack"), reason);
    });
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::TrackingDisplayChanged, this, &QmitkLongiTrackView::RefreshDisplayOverlay);
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::TrackingDisplayChanged, this, &QmitkLongiTrackView::OnTrackingDisplayChanged);
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::ConnectFailed, this, [this](const QString& message)
    {
      m_ConnectError = message;

      // Queued: a message box runs an event loop, which must not run inside the end of the connect.
      if (m_ConnectRequested)
      {
        QMetaObject::invokeMethod(this, [this, message]()
          {
            QMessageBox::warning(m_Parent, tr("LongiTrack"), message);
          }, Qt::QueuedConnection);
      }
    });
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::ConnectionChanged, this, [this]()
    {
      if (!m_ActiveCase->IsConnecting())
        m_ConnectRequested = false;

      if (m_ActiveCase->IsConnecting() || nullptr != m_ActiveCase->GetBackend())
        m_ConnectError.clear();

      this->Refresh();
    });

  // The glyph icons are painted in the theme's text colour.
  connect(QmitkIconTheme::GetInstance(), &QmitkIconTheme::Changed, this, &QmitkLongiTrackView::Refresh, Qt::QueuedConnection);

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
  this->CheckClient();

  // Preference changes reach the session and the backend only through this view's listener, so those made while the
  // view was closed apply now.
  if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
    session->SetQuality(QmitkLongiTrackPreferences::GetQuality());
  m_ActiveCase->ApplyBackendPreferences();

  // The backend outlives this view, so a reopened view finds it connected.
  if (nullptr == m_ActiveCase->GetBackend() && QmitkLongiTrackPreferences::ConnectsOnItsOwn())
    this->Connect(true);
}

void QmitkLongiTrackView::SetFocus()
{
  m_CaseSelector->setFocus();
}

void QmitkLongiTrackView::OnPreferencesChanged(const mitk::IPreferences*)
{
  // Each key a page writes reports a change of its own. Applied key by key,
  // a new host would connect with the old port.
  if (m_PreferencesQueued)
    return;

  m_PreferencesQueued = true;
  QMetaObject::invokeMethod(this, [this]()
    {
      m_PreferencesQueued = false;

      if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
        session->SetQuality(QmitkLongiTrackPreferences::GetQuality());

      m_ActiveCase->ApplyBackendPreferences();
      this->Refresh();
    }, Qt::QueuedConnection);
}

QWidget* QmitkLongiTrackView::CreateCaseGroup()
{
  auto* group = new QGroupBox(tr("Case"), m_Parent);
  auto* layout = new QVBoxLayout(group);

  auto* selectionRow = new QHBoxLayout;
  m_CaseSelector = new QmitkSingleNodeSelectionWidget(group);
  m_CaseSelector->SetDataStorage(this->GetDataStorage());
  m_CaseSelector->SetNodePredicate(mitk::NodePredicateFunction::New([](const mitk::DataNode* node)
    {
      return mitk::LongiTrack::Case::IsCaseNode(node);
    }));
  m_CaseSelector->SetSelectionIsOptional(true);
  m_CaseSelector->SetEmptyInfo(tr("Select a case, or create one"));
  m_CaseSelector->SetPopUpTitel(tr("Select a LongiTrack case"));
  m_CaseSelector->SetPopUpHint(tr("The case LongiTrack works on. Cases come from New case and Open case, "
    "or from a project saved with a case."));
  m_CaseSelector->setMinimumHeight(40);
  connect(m_CaseSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkLongiTrackView::OnCaseSelectionChanged);
  selectionRow->addWidget(m_CaseSelector, 1);

  const auto toolButton = [group](const QString& icon, const QString& toolTip)
    {
      auto* button = new QToolButton(group);
      button->setIcon(QmitkIconTheme::GetIcon(icon));
      button->setIconSize(QSize(28, 28));
      button->setAutoRaise(true);
      button->setToolTip(toolTip);
      return button;
    };

  m_NewCaseButton = toolButton(QStringLiteral(":/LongiTrack/NewCase.svg"), tr("New case: choose the images of all timepoints"));
  m_OpenCaseButton = toolButton(QStringLiteral(":/org_mitk_icons/icons/awesome/scalable/actions/document-open.svg"),
    tr("Open a saved case: its case.json"));
  connect(m_NewCaseButton, &QToolButton::clicked, this, &QmitkLongiTrackView::OnNewCase);
  connect(m_OpenCaseButton, &QToolButton::clicked, this, &QmitkLongiTrackView::OnOpenCase);
  selectionRow->addWidget(m_NewCaseButton);
  selectionRow->addWidget(m_OpenCaseButton);
  layout->addLayout(selectionRow);

  auto* profileRow = new QHBoxLayout;
  m_CaseProfile = new QLabel(group);
  m_CaseProfile->setWordWrap(true);
  m_TimepointsButton = new QPushButton(tr("Timepoints..."), group);
  m_TimepointsButton->setToolTip(tr("Lists the timepoints; reorders them until the first lesion is prompted, and appends new ones"));
  connect(m_TimepointsButton, &QPushButton::clicked, this, &QmitkLongiTrackView::OnShowTimepoints);
  profileRow->addWidget(m_CaseProfile, 1);
  profileRow->addWidget(m_TimepointsButton, 0, Qt::AlignTop);
  layout->addLayout(profileRow);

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

  return group;
}

QWidget* QmitkLongiTrackView::CreateBackendGroup()
{
  auto* group = new QGroupBox(tr("Backend"), m_Parent);
  auto* layout = new QVBoxLayout(group);

  auto* statusRow = new QHBoxLayout;
  m_BackendStatus = new QLabel(group);
  m_BackendStatus->setWordWrap(true);
  m_ConnectButton = new QPushButton(tr("Connect"), group);
  m_ConnectButton->setToolTip(tr("Connects to the backend that the LongiTrack preferences name"));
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

  m_ClientPlate = new QmitkInfoCard(group);
  m_ClientPlate->setVisible(false);
  layout->addWidget(m_ClientPlate);

  m_ClientButton = new QPushButton(group);
  m_ClientButton->setVisible(false);
  connect(m_ClientButton, &QPushButton::clicked, this, &QmitkLongiTrackView::OnClientButtonClicked);
  layout->addWidget(m_ClientButton, 0, Qt::AlignLeft);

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
      if (m_ActiveCase->IsConnecting())
        m_ActiveCase->CancelConnect();
      else if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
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
  m_PreviousPair->setArrowType(Qt::LeftArrow);
  m_PreviousPair->setToolTip(tr("Previous pair"));
  m_NextPair = new QToolButton(group);
  m_NextPair->setArrowType(Qt::RightArrow);
  m_NextPair->setToolTip(tr("Next pair"));
  m_PairCombo = new QComboBox(group);
  // The entries carry their pair's state; the closed combo must not widen the view for the longest of them.
  m_PairCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_PairCombo->setMinimumContentsLength(12);
  navigation->addWidget(m_PreviousPair);
  navigation->addWidget(m_PairCombo, 1);
  navigation->addWidget(m_NextPair);
  layout->addLayout(navigation);

  m_OtherPairsRow = new QWidget(group);
  auto* otherPairs = new QHBoxLayout(m_OtherPairsRow);
  otherPairs->setContentsMargins(0, 0, 0, 0);
  m_OtherPairsLabel = new QLabel(m_OtherPairsRow);
  m_OtherPairsLabel->setWordWrap(true);
  m_EarliestPairButton = new QPushButton(m_OtherPairsRow);
  m_EarliestPairButton->setToolTip(tr("A later pair's start waits for the earlier pair's decision on its follow-up"));
  connect(m_EarliestPairButton, &QPushButton::clicked, this, [this]() { this->OnPairSelected(static_cast<int>(m_EarliestOpenPair)); });
  otherPairs->addWidget(m_OtherPairsLabel, 1);
  otherPairs->addWidget(m_EarliestPairButton);
  m_OtherPairsRow->setVisible(false);
  layout->addWidget(m_OtherPairsRow);

  connect(m_PairCombo, qOverload<int>(&QComboBox::activated), this, &QmitkLongiTrackView::OnPairSelected);
  connect(m_PreviousPair, &QToolButton::clicked, this, [this]() { this->OnPairSelected(m_PairCombo->currentIndex() - 1); });
  connect(m_NextPair, &QToolButton::clicked, this, [this]() { this->OnPairSelected(m_PairCombo->currentIndex() + 1); });

  // Here rather than in the backend group: this is where a disabled Propagate
  // or Segment leaves the user wondering why.
  m_NotConnectedPlate = new QmitkInfoCard(group);
  m_NotConnectedPlate->SetMessage(tr("Not connected: Propagate and Segment need the backend. Connect it in the "
    "Backend box above."), QmitkInfoCard::Severity::Warning);
  layout->addWidget(m_NotConnectedPlate);

  auto* buttons = new QGridLayout;
  buttons->setVerticalSpacing(2);
  m_PromptMode = new QPushButton(tr("Prompt mode"), group);
  m_PromptMode->setCheckable(true);
  m_PromptMode->setToolTip(tr("Click new lesions on the pair's baseline. The crosshair stays put while the mode is on; "
    "Escape, Propagate and Segment leave it."));
  m_Propagate = new QPushButton(tr("Propagate"), group);
  m_Segment = new QPushButton(tr("Segment"), group);
  m_PropagateStatus = CreateStepStatus(group);
  m_SegmentStatus = CreateStepStatus(group);
  buttons->addWidget(m_PromptMode, 0, 0);
  buttons->addWidget(m_Propagate, 0, 1);
  buttons->addWidget(m_Segment, 0, 2);
  buttons->addWidget(m_PropagateStatus.Row, 1, 1, Qt::AlignHCenter);
  buttons->addWidget(m_SegmentStatus.Row, 1, 2, Qt::AlignHCenter);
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
    tr("The lesion's next step in the pair; once its masks are computed, baseline -> follow-up volume and the change, "
       "provisional until the row is green. * marks a mask edited by hand."));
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
    if (nullptr == info.ButtonLabel)
    {
      moreActions.push_back(info.Action);
      continue;
    }

    auto* button = new QPushButton(tr(info.ButtonLabel), group);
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
      // As the action shortcuts: only when the shown save button would act.
      const auto canSave = [](const QPushButton* button) { return !button->isHidden() && button->isEnabled(); };
      if (canSave(m_SaveCaseButton) || canSave(m_ChooseDirectoryButton))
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

void QmitkLongiTrackView::OnCaseChanged()
{
  for (const auto& connection : m_CaseConnections)
    QObject::disconnect(connection);
  m_CaseConnections.clear();
  m_Correction.reset();

  if (auto* session = m_ActiveCase->GetSession(); nullptr != session)
  {
    m_CaseConnections.push_back(connect(session->GetCase(), &mitk::LongiTrack::Case::Changed, this, &QmitkLongiTrackView::Refresh));
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::BusyChanged, this, &QmitkLongiTrackView::Refresh));
    // The results move the lesions' points and masks: the displays go to the
    // focused lesion again, also when the focus stays where it is.
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::Propagated, this, [this]()
      {
        const auto focused = m_ActiveCase->GetFocusedLesion();
        this->FocusWork(false, &mitk::LongiTrack::HasVerificationWork);

        if (m_ActiveCase->GetFocusedLesion() == focused)
          m_ActiveCase->JumpToFocusedLesion();
      }));
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::Repropagated, this, [this](const QString& lesion)
      {
        // Only while the lesion has the focus: if it moved on during the call, the user looks elsewhere.
        if (m_ActiveCase->GetFocusedLesion() == lesion.toStdString())
          m_ActiveCase->JumpToFocusedLesion();
      }));
    m_CaseConnections.push_back(connect(session, &mitk::LongiTrack::Session::Segmented, this, [this]()
      {
        // A Re-segment leaves the focus on its lesion, whose new mask waits for review.
        const auto* aCase = m_ActiveCase->GetCase();
        const auto focused = m_ActiveCase->GetFocusedLesion();
        const auto rows = mitk::LongiTrack::GetLesionRows(*aCase, m_ActiveCase->GetPair());
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& candidate) { return candidate.Lesion == focused; });
        if (rows.end() == row || !mitk::LongiTrack::HasReviewWork(*row))
          this->FocusWork(false, &mitk::LongiTrack::HasReviewWork);

        if (m_ActiveCase->GetFocusedLesion() == focused)
          m_ActiveCase->JumpToFocusedLesion();
      }));
    m_CaseConnections.push_back(connect(session->GetCase(), &mitk::LongiTrack::Case::Notice, this, [this](const QString& message)
      {
        QMessageBox::information(m_Parent, tr("LongiTrack"), message);
      }, Qt::QueuedConnection));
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
        // The user clicked where the lesion is; recentring would make them look for it again.
        m_ActiveCase->SetFocusedLesion(lesion.toStdString(), mitk::LongiTrack::JumpMode::CrosshairOnly);
      }));
    m_CaseConnections.push_back(connect(points, &mitk::LongiTrack::PointSetInteraction::PointDragged, this, [this]()
      {
        if (nullptr != m_DecisionPlates)
          m_DecisionPlates->NotePointDrag();
      }));

  }

  this->RefreshCases();
  this->Refresh();
}

void QmitkLongiTrackView::Refresh()
{
  if (nullptr == m_Parent)
    return;

  m_Refreshing = true;
  this->RefreshCaseProfile();
  this->RefreshBackend();
  this->RefreshPair();
  this->RefreshPairSteps();
  this->RefreshLesions();
  this->RefreshActions();
  this->RefreshGlyphIcons();
  this->RefreshDisplayOverlay();
  this->RefreshDecisionPlate();
  m_Refreshing = false;
}

void QmitkLongiTrackView::RefreshCases()
{
  const auto* aCase = m_ActiveCase->GetCase();

  const bool wasRefreshing = m_Refreshing;
  m_Refreshing = true;
  m_CaseSelector->SetCurrentSelectedNode(nullptr != aCase ? aCase->GetTaskListNode() : nullptr);
  m_Refreshing = wasRefreshing;
}

void QmitkLongiTrackView::RefreshCaseProfile()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const bool busy = nullptr != session && session->IsBusy();

  m_CaseSelector->setEnabled(!busy);
  m_NewCaseButton->setEnabled(!busy);
  m_OpenCaseButton->setEnabled(!busy);
  m_CaseProfile->setVisible(nullptr != aCase);
  m_TimepointsButton->setVisible(nullptr != aCase);

  this->RefreshSaveState();

  if (nullptr == aCase)
    return;

  const auto timepoints = aCase->GetNumberOfTimepoints();
  const auto lesions = aCase->GetLesions().size();
  auto profile = tr("%1 timepoints, %2 to %3, %4").arg(QString::number(timepoints),
    QString::fromStdString(aCase->GetDisplayName(0)), QString::fromStdString(aCase->GetDisplayName(timepoints - 1)),
    1 == lesions ? tr("1 lesion") : tr("%1 lesions").arg(lesions));

  // Only what every timepoint agrees on: a value of one image would claim it for the whole case.
  std::vector<const mitk::DataNode*> images;
  for (std::size_t timepoint = 0; timepoint < timepoints; ++timepoint)
    images.push_back(aCase->GetImageNode(timepoint));

  QStringList patient;
  if (const auto name = CommonDicomValue(images, 0x0010, 0x0010); !name.isEmpty())
    patient << FormatPersonName(name);
  if (const auto id = CommonDicomValue(images, 0x0010, 0x0020); !id.isEmpty())
    patient << tr("ID %1").arg(id);

  if (!patient.isEmpty())
    profile = patient.join(", ") + "\n" + profile;

  m_CaseProfile->setText(profile);
}

void QmitkLongiTrackView::RefreshBackend()
{
  const auto* session = m_ActiveCase->GetSession();
  const auto backend = m_ActiveCase->GetBackend();
  const auto worker = std::dynamic_pointer_cast<mitk::LongiTrack::WorkerBackend>(backend);
  const auto connectingTo = m_ActiveCase->GetConnectingTo();

  if (nullptr != worker)
    m_BackendStatus->setText(DescribeConnection(*worker));
  else if (nullptr != backend)
    m_BackendStatus->setText(tr("mock backend"));
  else if (connectingTo.has_value())
    m_BackendStatus->setText(tr("%1:%2, connecting").arg(QString::fromStdString(connectingTo->Host), QString::number(connectingTo->Port)));
  else
    m_BackendStatus->setText(m_ConnectError.isEmpty() ? tr("not connected") : tr("not connected: %1").arg(m_ConnectError));

  m_ConnectButton->setVisible(nullptr == backend && !connectingTo.has_value());
  m_ConnectButton->setEnabled(nullptr == session || !session->IsBusy());
  m_MockPlate->setVisible(nullptr != backend && nullptr == worker);

  const auto clientMessage = m_ClientStatus.has_value() ? QmitkLongiTrackClientInstall::DescribeStatus(*m_ClientStatus) : QString();
  m_ClientPlate->setVisible(!clientMessage.isEmpty());
  m_ClientButton->setVisible(!clientMessage.isEmpty());

  if (!clientMessage.isEmpty())
  {
    const bool notInstalled = mitk::LongiTrack::ClientState::NotInstalled == m_ClientStatus->State;
    const bool unusable = mitk::LongiTrack::ClientState::Unusable == m_ClientStatus->State;
    m_ClientPlate->SetMessage(clientMessage.toHtmlEscaped(), unusable ? QmitkInfoCard::Severity::Error : QmitkInfoCard::Severity::Warning);
    m_ClientPlate->setToolTip(QString::fromStdString(m_ClientStatus->Details));
    m_ClientButton->setText(notInstalled ? tr("Install LongiTrack client...") : tr("Update LongiTrack client..."));
    m_ClientButton->setEnabled(!m_CheckingClient);
  }

  m_Quality->setCurrentText(QString::fromStdString(mitk::LongiTrack::ToString(QmitkLongiTrackPreferences::GetQuality())));

  const bool busy = (nullptr != session && session->IsBusy()) || connectingTo.has_value();
  if (busy == m_ActivityRow->isHidden())
  {
    m_ProgressMessage->clear();
    m_ActivityRow->setVisible(busy);
  }

  if (connectingTo.has_value())
    m_ProgressMessage->setText(tr("Connecting to the backend..."));
}

void QmitkLongiTrackView::RefreshPair()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const bool idle = nullptr != session && !session->IsBusy();

  m_PairGroup->setEnabled(nullptr != aCase);
  m_PairCombo->clear();
  m_PairCombo->setToolTip(QString());
  m_OtherPairsRow->setVisible(false);

  if (nullptr == aCase)
    return;

  const auto active = m_ActiveCase->GetPair();
  std::vector<std::size_t> otherOpenPairs;

  for (std::size_t pair = 0; pair < aCase->GetNumberOfPairs(); ++pair)
  {
    const auto open = mitk::LongiTrack::GetOpenWorkCount(*aCase, pair);
    const auto progress = mitk::LongiTrack::GetPairProgress(*aCase, pair);

    m_PairCombo->addItem(PairLabel(*aCase, pair, open, progress));
    m_PairCombo->setItemData(static_cast<int>(pair), PairProgressText(progress), Qt::ToolTipRole);

    if (pair != active && open > 0)
      otherOpenPairs.push_back(pair);
  }

  m_PairCombo->setCurrentIndex(static_cast<int>(active));
  m_PairCombo->setToolTip(m_PairCombo->itemData(static_cast<int>(active), Qt::ToolTipRole).toString());
  m_PairCombo->setEnabled(idle);
  m_PreviousPair->setEnabled(idle && active > 0);
  m_NextPair->setEnabled(idle && active + 1 < aCase->GetNumberOfPairs());

  if (otherOpenPairs.empty())
    return;

  m_EarliestOpenPair = otherOpenPairs.front();
  m_OtherPairsLabel->setText(1 == otherOpenPairs.size() ? tr("Open in 1 other pair.")
    : tr("Open in %1 other pairs.").arg(otherOpenPairs.size()));
  m_EarliestPairButton->setText(tr("Go to earliest: TP%1 -> TP%2").arg(m_EarliestOpenPair + 1).arg(m_EarliestOpenPair + 2));
  m_EarliestPairButton->setEnabled(idle);
  m_OtherPairsRow->setVisible(true);
}

void QmitkLongiTrackView::RefreshPairSteps()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const auto* points = m_ActiveCase->GetPointSets();
  const bool idle = nullptr != session && !session->IsBusy();

  const bool promptMode = nullptr != points && mitk::LongiTrack::PointSetInteraction::Mode::Prompt == points->GetMode();
  {
    const QSignalBlocker blocker(m_PromptMode);
    m_PromptMode->setChecked(promptMode);
  }
  m_PromptMode->setEnabled(idle);
  m_EscapeShortcut->setEnabled(nullptr != points && mitk::LongiTrack::PointSetInteraction::Mode::None != points->GetMode());

  const bool hasBackend = nullptr != session && session->HasBackend();
  const auto pair = m_ActiveCase->GetPair();
  const auto inputs = nullptr != aCase ? aCase->GetPropagationInputs(pair).size() : 0;
  const auto requests = nullptr != aCase ? aCase->GetSegmentationRequests(pair).size() : 0;

  using mitk::LongiTrack::Phase;
  const auto phase = nullptr != aCase ? std::optional<Phase>(mitk::LongiTrack::GetPhase(*aCase, pair)) : std::nullopt;

  // What a step leads to waits for the user's decision: the proposals it
  // brought, the masks it computed. A check before those are decided would
  // read as "done here".
  std::size_t toVerify = 0;
  std::size_t toReview = 0;
  if (nullptr != aCase)
  {
    for (const auto& row : mitk::LongiTrack::GetLesionRows(*aCase, pair))
    {
      toVerify += mitk::LongiTrack::HasVerificationWork(row) ? 1 : 0;
      toReview += row.Inactive ? 0 : row.MasksToReview.size();
    }
  }

  // A pair without active lesions is in Prompt, with nothing done.
  ShowStepStatus(m_PropagateStatus, inputs, toVerify, 0 == inputs && 0 == toVerify && phase.has_value() && Phase::Prompt != *phase,
    1 == inputs ? tr("1 lesion to propagate") : tr("%1 lesions to propagate").arg(inputs),
    1 == toVerify ? tr("1 lesion waits for the verification of its points") : tr("%1 lesions wait for the verification of their points").arg(toVerify),
    tr("Every lesion of the pair has its follow-up point, and every point is decided"));
  ShowStepStatus(m_SegmentStatus, requests, toReview, 0 == requests && 0 == toReview && Phase::Done == phase,
    1 == requests ? tr("1 lesion to segment") : tr("%1 lesions to segment").arg(requests),
    1 == toReview ? tr("1 mask waits for review") : tr("%1 masks wait for review").arg(toReview),
    tr("Every mask of the pair is computed and accepted"));

  m_Propagate->setEnabled(idle && hasBackend && inputs > 0);
  m_Segment->setEnabled(idle && hasBackend && requests > 0);

  // The first reason that holds: connecting does not help a pair without
  // work, and a running call ends by itself.
  const auto whyDisabled = [&](std::size_t count, const QString& nothing)
    {
      if (0 == count)
        return nothing;
      if (!idle)
        return tr("A backend call is running");
      return hasBackend ? QString() : tr("Connect a backend first");
    };
  m_Propagate->setToolTip(whyDisabled(inputs, tr("Nothing to propagate")));
  m_Segment->setToolTip(whyDisabled(requests, tr("Nothing to segment")));

  // Only while the pair has work for them; otherwise nothing is held up.
  m_NotConnectedPlate->setVisible(nullptr != aCase && !hasBackend && (inputs > 0 || requests > 0));

  // The pair's next step. Verify and Review are work on single lesions, which
  // the lesion table, Next and the plate in the display lead through; Done
  // has none.
  QPushButton* next = nullptr;
  if (phase.has_value())
  {
    switch (*phase)
    {
      case Phase::Prompt:
        next = m_PromptMode;
        break;
      case Phase::Propagate:
        next = m_Propagate;
        break;
      case Phase::Segment:
        next = m_Segment;
        break;
      default:
        break;
    }
  }

  // Default alone does not show: the Workbench's style sheet gives default buttons no look of their own.
  for (auto* button : { m_PromptMode, m_Propagate, m_Segment })
  {
    button->setDefault(button == next);
    auto font = button->font();
    font.setBold(button == next);
    button->setFont(font);
  }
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
    m_LesionTable->setItem(row, NextColumn, NextItem(*aCase, m_Rows, lesion, pair, volumes->GetMilliliters(lesion.Lesion, pair), volumes->GetMilliliters(lesion.Lesion, pair + 1)));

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

  // Accept also accepts the mask once no point waits for it, and the mask under correction, reviewed before or not.
  const auto* session = m_ActiveCase->GetSession();
  const bool correcting = m_Correction.has_value() && focused.has_value() && m_Correction->Lesion == *focused &&
    nullptr != session && !session->IsBusy();
  for (const auto& [action, button] : m_ActionButtons)
  {
    button->setEnabled(!this->GetActionTimepoints(action).empty() ||
      (LesionAction::Accept == action && (correcting || !this->GetActionTimepoints(LesionAction::AcceptMask).empty())));
  }

  const bool anyMore = std::any_of(Actions().begin(), Actions().end(), [this](const ActionInfo& info)
    {
      return nullptr == info.ButtonLabel && !this->GetActionTimepoints(info.Action).empty();
    });
  m_MoreButton->setEnabled(anyMore);

  if (nullptr == aCase || !focused.has_value())
  {
    m_Hint->clear();
    return;
  }

  auto hint = m_Correction.has_value()
    ? tr("Correct the mask of TP%1 with the Segmentation tools, then Accept it.").arg(m_Correction->Timepoint + 1)
    : QString::fromStdString(mitk::LongiTrack::GetHint(*aCase, m_Rows, *focused, m_ActiveCase->GetPair()));

  const auto row = std::find_if(m_Rows.begin(), m_Rows.end(), [&](const auto& candidate) { return candidate.Lesion == *focused; });
  if (m_Rows.end() != row && mitk::LongiTrack::IsBackendStep(mitk::LongiTrack::GetNextStep(*row)) &&
      (nullptr == session || !session->HasBackend()))
    hint += tr(" Connect the backend first.");

  m_Hint->setText(hint);
}

void QmitkLongiTrackView::RefreshGlyphIcons()
{
  // The active colour group: a disabled button reports its greyed colour,
  // and the style greys a disabled icon itself. Polished first, so that the
  // colour is the style sheet's, also before the view is shown.
  m_PromptMode->ensurePolished();
  const auto ink = m_PromptMode->palette().color(QPalette::Active, QPalette::ButtonText);
  if (ink == m_GlyphInk)
    return;

  m_GlyphInk = ink;

  for (const auto& [action, button] : m_ActionButtons)
    button->setIcon(QmitkLongiTrackGlyphs::GetIcon(QmitkLongiTrackGlyphs::GetResultGlyph(action), ink));

  using mitk::LongiTrack::Phase;
  for (const auto& [step, button] : { std::pair{ Phase::Prompt, m_PromptMode }, std::pair{ Phase::Propagate, m_Propagate }, std::pair{ Phase::Segment, m_Segment } })
    button->setIcon(QmitkLongiTrackGlyphs::GetStepIcon(step, ink));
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

  menu->ensurePolished();
  const auto ink = menu->palette().color(QPalette::Active, QPalette::Text);

  for (const auto action : actions)
  {
    const auto info = std::find_if(Actions().begin(), Actions().end(), [action](const ActionInfo& candidate) { return candidate.Action == action; });
    const auto label = tr(info->Label);
    const auto timepoints = this->GetActionTimepoints(action);

    // Only what can be done now: a list of mostly disabled entries reads as a wall of text.
    if (timepoints.empty())
      continue;

    // Unlock and Correct can mean either timepoint of the pair; the menu lets
    // the user pick, or names the one it acts on.
    if (LesionAction::Unlock == action || LesionAction::Correct == action)
    {
      const auto where = [this, pair, action](std::size_t timepoint)
        {
          return tr("%1 (TP%2)").arg(timepoint == pair ? tr("baseline") : tr("follow-up")).arg(timepoint + 1) +
            (LesionAction::Correct == action ? this->CorrectedElsewhere(timepoint) : QString());
        };

      if (1 == timepoints.size())
      {
        const auto timepoint = timepoints.front();
        menu->addAction(tr("%1 %2").arg(label, where(timepoint)), this, [this, action, timepoint]() { this->OnAction(action, timepoint); });
        continue;
      }

      auto* submenu = menu->addMenu(label);
      for (const auto timepoint : timepoints)
        submenu->addAction(where(timepoint), this, [this, action, timepoint]() { this->OnAction(action, timepoint); });
      continue;
    }

    // A null icon for actions without a resulting state: a glyph would claim one.
    auto* item = menu->addAction(label, this, [this, action]() { this->OnAction(action); });
    item->setIcon(QmitkLongiTrackGlyphs::GetIcon(QmitkLongiTrackGlyphs::GetResultGlyph(action), ink));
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

void QmitkLongiTrackView::FocusWork(bool next, bool (*hasWork)(const mitk::LongiTrack::LesionRow&))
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
    if (hasWork(row))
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
  // Without a plate, the column's notice shows.
  if (nullptr == m_DecisionPlates)
  {
    m_ActiveCase->SetPlateSubject(std::nullopt);
    return;
  }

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
        options.push_back({ info.Action, tr(info.Label), info.PlateKey });
    }
  }

  if (options.empty())
  {
    auto maskDecision = this->GetMaskDecision();
    if (maskDecision.has_value())
    {
      this->AppendNoticeLine(*maskDecision);
      m_ActiveCase->SetPlateSubject(std::make_pair(*focused, maskDecision->Timepoint));
    }
    else
    {
      m_ActiveCase->SetPlateSubject(std::nullopt);
    }

    m_DecisionPlates->SetGhostOpacity(QmitkLongiTrackPreferences::GetPlateGhostOpacity());
    m_DecisionPlates->SetDecision(maskDecision);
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
      options.push_back({ LesionAction::Repropagate, tr("New proposal"), PlateKeyOf(LesionAction::Repropagate) });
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
    decision.Note = tr("No proposal: Shift+click the lesion where you find it");

  // Only the entry's own point: the column's jump target for a lesion
  // without one is a guess, and the plate docks instead, on every slice the
  // user searches.
  if (entry->Point.has_value())
  {
    decision.Anchor = mitk::LongiTrack::GetJumpTarget(*aCase, lesion, *timepoint);
    decision.MaskCorners = mitk::LongiTrack::GetMaskCorners(*aCase, lesion, *timepoint);
  }

  // Shown exactly where the point mapper draws the point.
  float visibleDistance = 4.0f;
  points->GetNodes(column)[1]->GetFloatProperty("Pointset.2D.distance to plane", visibleDistance);
  decision.VisibleDistance = visibleDistance;

  this->AppendNoticeLine(decision);
  m_ActiveCase->SetPlateSubject(std::make_pair(lesion, *timepoint));

  m_DecisionPlates->SetGhostOpacity(QmitkLongiTrackPreferences::GetPlateGhostOpacity());
  m_DecisionPlates->SetDecision(decision);
}

void QmitkLongiTrackView::AppendNoticeLine(QmitkLongiTrackDecisionPlates::Decision& decision) const
{
  // Under the note, which keeps the instruction the user acts on.
  const auto line = m_ActiveCase->GetPlateNoticeLine(decision.Timepoint);
  if (!line.isEmpty())
    decision.Note = decision.Note.isEmpty() ? line : decision.Note + '\n' + line;
}

std::optional<QmitkLongiTrackDecisionPlates::Decision> QmitkLongiTrackView::GetMaskDecision() const
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* session = m_ActiveCase->GetSession();
  const auto* points = m_ActiveCase->GetPointSets();
  const auto focused = m_ActiveCase->GetFocusedLesion();

  if (nullptr == aCase || !focused.has_value() || session->IsBusy() || mitk::LongiTrack::PointSetInteraction::Mode::None != points->GetMode())
    return std::nullopt;

  const auto lesion = *focused;
  const auto pair = m_ActiveCase->GetPair();
  const bool correcting = m_Correction.has_value() && m_Correction->Lesion == lesion;

  std::optional<std::size_t> timepoint;
  if (correcting)
  {
    timepoint = m_Correction->Timepoint;
  }
  else
  {
    const auto masks = this->GetActionTimepoints(LesionAction::AcceptMask);
    if (!masks.empty())
      timepoint = masks.front();
  }

  if (!timepoint.has_value())
    return std::nullopt;

  // While correcting, Correct is what the user does already.
  std::vector<QmitkLongiTrackDecisionPlate::Option> options = { { LesionAction::AcceptMask, tr("Accept"), PlateKeyOf(LesionAction::AcceptMask) } };
  if (!correcting)
    options.push_back({ LesionAction::Correct, tr("Correct"), PlateKeyOf(LesionAction::Correct) });
  if (!this->GetActionTimepoints(LesionAction::Resegment).empty())
    options.push_back({ LesionAction::Resegment, tr("Re-segment"), PlateKeyOf(LesionAction::Resegment) });

  QmitkLongiTrackDecisionPlates::Decision decision;
  decision.Column = *timepoint == pair ? mitk::LongiTrack::Column::Baseline : mitk::LongiTrack::Column::Followup;
  decision.Timepoint = *timepoint;
  decision.Lesion = this->LesionName(lesion);
  const auto color = aCase->GetLesionColor(lesion);
  decision.Color = QColor::fromRgbF(color.GetRed(), color.GetGreen(), color.GetBlue());
  const auto role = *timepoint == pair ? tr("baseline") : tr("follow-up");
  decision.Title = tr("%1 %2 mask (TP%3)").arg(this->LesionName(lesion), role).arg(*timepoint + 1);
  decision.Options = options;

  // The notes give the decision its substance; the lesion itself is centred in the display.
  QStringList notes = { this->GetVolumeLine(lesion, *timepoint) };
  if (correcting)
    notes << tr("Correct it in the Segmentation view, then Accept");

  const auto entry = aCase->GetEntry(lesion, *timepoint);
  if (aCase->IsMaskEmpty(lesion, *timepoint))
    notes << tr("The mask is empty");
  else if (entry.has_value() && entry->Point.has_value() && !aCase->IsPointCoveredByMask(lesion, *timepoint))
    notes << tr("The mask does not cover the point");

  if (aCase->IsMaskChangedSinceAcceptance(lesion, *timepoint))
    notes << tr("Changed after acceptance: review it again");
  else if (aCase->IsEditedByHand(lesion, *timepoint))
    notes << tr("Edited by hand");

  // Without an anchor the plate docks in the window's corner, so it never covers the mask or the painting.
  decision.Note = notes.join("\n");
  return decision;
}

QmitkLongiTrackView::StepStatus QmitkLongiTrackView::CreateStepStatus(QWidget* parent)
{
  StepStatus status;
  status.Row = new QWidget(parent);
  auto* layout = new QHBoxLayout(status.Row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(2);

  status.Work = new QLabel(status.Row);
  status.DecisionGlyph = new QLabel(status.Row);
  status.Decisions = new QLabel(status.Row);
  status.Done = new QLabel(status.Row);

  layout->addWidget(status.Work);
  layout->addSpacing(6);
  layout->addWidget(status.DecisionGlyph);
  layout->addWidget(status.Decisions);
  layout->addWidget(status.Done);
  return status;
}

void QmitkLongiTrackView::ShowStepStatus(const StepStatus& status, std::size_t work, std::size_t decisions, bool done,
  const QString& workToolTip, const QString& decisionsToolTip, const QString& doneToolTip)
{
  status.Work->setText(QString::number(work));
  status.Work->setToolTip(workToolTip);
  status.Work->setVisible(work > 0);

  // The open circle is the lesion table's "waits for a decision".
  status.Decisions->ensurePolished();
  const auto ink = status.Decisions->palette().color(QPalette::Active, QPalette::WindowText);
  const auto open = QmitkLongiTrackGlyphs::GetIcon(EntryGlyph::Open, ink);
  status.DecisionGlyph->setPixmap(open.pixmap(QSize(GlyphSize, GlyphSize), status.DecisionGlyph->devicePixelRatioF()));
  status.Decisions->setText(QString::number(decisions));
  for (auto* label : { status.DecisionGlyph, status.Decisions })
  {
    label->setToolTip(decisionsToolTip);
    label->setVisible(decisions > 0);
  }

  const auto check = QmitkLongiTrackGlyphs::GetIcon(EntryGlyph::Accepted, CompleteColor);
  status.Done->setPixmap(check.pixmap(QSize(GlyphSize, GlyphSize), status.Done->devicePixelRatioF()));
  status.Done->setToolTip(doneToolTip);
  status.Done->setVisible(done);

  status.Row->setVisible(work > 0 || decisions > 0 || done);
}

QString QmitkLongiTrackView::GetVolumeLine(const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint) const
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto* volumes = m_ActiveCase->GetVolumes();
  const auto milliliters = volumes->GetMilliliters(lesion, timepoint);
  if (!milliliters.has_value())
    return tr("No volume");

  auto line = tr("%1 ml").arg(*milliliters, 0, 'f', 2);

  // A lesion's start has nothing to compare with.
  if (aCase->GetStart(lesion) < timepoint)
  {
    const auto previous = volumes->GetMilliliters(lesion, timepoint - 1);
    if (previous.has_value())
    {
      if (const auto change = mitk::LongiTrack::GetPercentChange(*previous, *milliliters); change.has_value())
        line += tr(" (%1% since TP%2)").arg(QString::asprintf("%+.1f", *change), QString::number(timepoint));
    }
  }

  return line;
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

void QmitkLongiTrackView::OnCaseSelectionChanged(QmitkAbstractNodeSelectionWidget::NodeList nodes)
{
  if (m_Refreshing)
    return;

  // Queued: the question may discard the active case, whose nodes must not
  // leave the storage while the selector is still emitting.
  mitk::DataNode::Pointer node = nodes.empty() ? nullptr : nodes.front();
  QMetaObject::invokeMethod(this, [this, node]() { this->SelectCase(node); }, Qt::QueuedConnection);
}

void QmitkLongiTrackView::SelectCase(mitk::DataNode* node)
{
  const auto* session = m_ActiveCase->GetSession();
  const auto* active = m_ActiveCase->GetCase();

  if (nullptr == active ? nullptr == node : active->GetTaskListNode() == node)
    return;

  // A case whose node left the storage closes by itself, also when the
  // closing waits for a backend call. The selector's empty selection that
  // follows is no choice of the user.
  if (nullptr != active && (session->IsClosed() || !active->GetDataStorage()->Exists(active->GetTaskListNode())))
    return;

  if (!this->ConfirmLeavingCase(nullptr == node ? tr("Close case") : tr("Switch case")))
  {
    this->RefreshCases();
    return;
  }

  if (nullptr == node)
  {
    // After Discard, nothing is left to close.
    m_ActiveCase->Close();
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

  const auto nodes = mitk::LongiTrack::Case::OrderByDate(PickTimepointImages(m_Parent, this->GetDataStorage(),
    tr("New LongiTrack case"),
    tr("Choose the images of all timepoints. If every image has a date (DICOM Study, Series, Acquisition or Content "
       "Date), the case orders them by it. Until the first lesion is prompted, Up and Down change the order."),
    2, {}));
  if (nodes.empty())
    return;

  // As in the case profile, only a name all images agree on.
  const auto patient = FormatPersonName(CommonDicomValue(std::vector<const mitk::DataNode*>(nodes.begin(), nodes.end()), 0x0010, 0x0010));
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
  const auto file = QFileDialog::getOpenFileName(m_Parent, tr("Open LongiTrack case"), QString(),
    tr("LongiTrack case (%1)").arg(mitk::LongiTrack::CaseFileName));
  if (file.isEmpty())
    return;

  // Asked once the file is chosen, so that cancelling the dialog keeps the
  // case; still before OpenFile, which refuses the open case's own file.
  if (!this->ConfirmLeavingCase(tr("Open case")))
    return;

  std::unique_ptr<mitk::LongiTrack::Case> opened;
  QString error;

  QApplication::setOverrideCursor(Qt::WaitCursor);
  try
  {
    opened = mitk::LongiTrack::Case::OpenFile(this->GetDataStorage(), fs::path(file.toStdU16String()));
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
  const auto path = QString::fromStdU16String(directory->u16string());
  const auto suffix = unsaved ? tr(" (unsaved changes)") : QString();
  const auto width = std::max(m_WorkingDirectoryLabel->width(), 200) - m_WorkingDirectoryLabel->fontMetrics().horizontalAdvance(suffix);

  m_WorkingDirectoryLabel->setText(m_WorkingDirectoryLabel->fontMetrics().elidedText(path, Qt::ElideMiddle, width) + suffix);
  m_WorkingDirectoryLabel->setToolTip(path);
  m_SaveCaseButton->setEnabled(idle && unsaved);
}

bool QmitkLongiTrackView::ChooseWorkingDirectory()
{
  // The dialog can close the case.
  const QPointer<mitk::LongiTrack::Session> session = m_ActiveCase->GetSession();
  if (session.isNull())
    return false;

  const auto directory = QFileDialog::getExistingDirectory(m_Parent, tr("Choose a new or empty folder for the case"));
  if (directory.isEmpty() || session.isNull())
    return false;

  auto* aCase = session->GetCase();

  QString error;

  QApplication::setOverrideCursor(Qt::WaitCursor);
  try
  {
    aCase->SetWorkingDirectory(fs::path(directory.toStdU16String()));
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

void QmitkLongiTrackView::OnShowTimepoints()
{
  auto* session = m_ActiveCase->GetSession();
  if (nullptr == session)
    return;

  QmitkLongiTrackTimepointsDialog dialog(session, m_Parent);
  connect(&dialog, &QmitkLongiTrackTimepointsDialog::MoveRequested, this, &QmitkLongiTrackView::OnMoveTimepoint);
  connect(&dialog, &QmitkLongiTrackTimepointsDialog::AppendRequested, this, [this, &dialog]() { this->OnAppendTimepoint(&dialog); });
  dialog.exec();
}

void QmitkLongiTrackView::OnMoveTimepoint(std::size_t timepoint, int delta)
{
  auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  const auto target = static_cast<std::ptrdiff_t>(timepoint) + delta;
  if (timepoint >= aCase->GetNumberOfTimepoints() || target < 0 || target >= static_cast<std::ptrdiff_t>(aCase->GetNumberOfTimepoints()))
    return;

  std::vector<std::size_t> order(aCase->GetNumberOfTimepoints());
  std::iota(order.begin(), order.end(), std::size_t(0));
  std::swap(order[timepoint], order[static_cast<std::size_t>(target)]);

  this->Run([&]() { aCase->Reorder(order); });
}

void QmitkLongiTrackView::OnAppendTimepoint(QWidget* dialogParent)
{
  auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  std::set<const mitk::DataNode*> excluded;
  for (std::size_t tp = 0; tp < aCase->GetNumberOfTimepoints(); ++tp)
    excluded.insert(aCase->GetImageNode(tp));

  const auto nodes = PickTimepointImages(dialogParent, this->GetDataStorage(), tr("Append timepoint"),
    tr("Choose the image of the new last timepoint."), 1, excluded);

  // The case may have closed while the picker was open.
  aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  if (!nodes.empty() && this->Run([&]() { aCase->AppendTimepoint(nodes.front()); }))
    ApplyNewTimepointWindow(aCase->GetImageNode(aCase->GetNumberOfTimepoints() - 1));
}

void QmitkLongiTrackView::Connect(bool quietly)
{
  m_ConnectError.clear();
  m_ConnectRequested = !quietly;
  m_ActiveCase->Connect();
  this->Refresh();
}

void QmitkLongiTrackView::CheckClient()
{
  // The running check may predate the change that asks for this one.
  if (m_CheckingClient)
  {
    m_ClientRecheck = true;
    return;
  }

  m_CheckingClient = true;
  this->RefreshBackend();
  auto status = std::make_shared<mitk::LongiTrack::ClientStatus>();

  // The check runs the client's interpreter, which takes about a second.
  // The thread outlives a closed view; the view as context drops the result then.
  auto* thread = QThread::create([status]() { *status = mitk::LongiTrack::CheckClient(); });
  connect(thread, &QThread::finished, this, [this, status]()
    {
      m_CheckingClient = false;
      m_ClientStatus = *status;
      this->RefreshBackend();

      if (m_ClientRecheck)
      {
        m_ClientRecheck = false;
        this->CheckClient();
      }
    });
  connect(thread, &QThread::finished, thread, &QObject::deleteLater);
  thread->start();
}

void QmitkLongiTrackView::OnClientButtonClicked()
{
  if (!m_ClientStatus.has_value())
    return;

  const bool changed = mitk::LongiTrack::ClientState::NotInstalled == m_ClientStatus->State
    ? QmitkLongiTrackClientInstall::Install(m_Parent)
    : QmitkLongiTrackClientInstall::Update(m_Parent, *m_ClientStatus);

  if (changed)
    this->CheckClient();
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

  // The page can update or remove the client.
  this->CheckClient();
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
  const QPointer<mitk::LongiTrack::PointSetInteraction> points = m_ActiveCase->GetPointSets();
  if (m_Refreshing || points.isNull())
    return;

  if (checked)
    this->ShowTrackingDisplay();

  if (points.isNull())
    return;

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
  const QPointer<mitk::LongiTrack::Session> session = m_ActiveCase->GetSession();
  if (session.isNull())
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

    if (QMessageBox::Cancel == answer || session.isNull())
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
    const auto lesion = m_Rows[row].Lesion;
    this->ShowTrackingDisplay();
    m_ActiveCase->SetFocusedLesion(lesion);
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
    if (!openWorkOnly || mitk::LongiTrack::HasOpenWork(m_Rows[candidate]))
    {
      m_ActiveCase->SetFocusedLesion(m_Rows[candidate].Lesion);
      return;
    }
  }
}

void QmitkLongiTrackView::OnAction(LesionAction action, std::optional<std::size_t> chosenTimepoint)
{
  // The menu and the questions below can close the case. The session owns the case, so aCase lives while the
  // session does.
  const QPointer<mitk::LongiTrack::Session> session = m_ActiveCase->GetSession();
  const auto focused = m_ActiveCase->GetFocusedLesion();
  if (session.isNull() || !focused.has_value())
    return;

  auto* aCase = session->GetCase();
  const auto lesion = *focused;
  const auto pair = m_ActiveCase->GetPair();

  if (LesionAction::Accept == action && !chosenTimepoint.has_value() &&
      mitk::LongiTrack::GetActionTimepoints(*aCase, lesion, pair, LesionAction::Accept).empty())
  {
    action = LesionAction::AcceptMask;

    // As the correction's plate: the button accepts the mask under correction.
    if (m_Correction.has_value() && m_Correction->Lesion == lesion)
      chosenTimepoint = m_Correction->Timepoint;
  }

  auto timepoints = mitk::LongiTrack::GetActionTimepoints(*aCase, lesion, pair, action);

  // The plate of a correction accepts the mask as it is, reviewed before or not.
  if (LesionAction::AcceptMask == action && chosenTimepoint.has_value())
    timepoints = { *chosenTimepoint };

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
      const auto elsewhere = LesionAction::Correct == action ? this->CorrectedElsewhere(tp) : QString();
      menu.addAction(tr("%1 (TP%2)").arg(role).arg(tp + 1) + elsewhere)->setData(static_cast<qulonglong>(tp));
    }

    const auto* chosen = menu.exec(QCursor::pos());
    if (nullptr == chosen || session.isNull())
      return;

    timepoint = static_cast<std::size_t>(chosen->data().toULongLong());
  }

  bool done = false;

  switch (action)
  {
    case LesionAction::Accept:
      done = this->Run([&]() { aCase->Accept(lesion, timepoint); });
      break;

    case LesionAction::AcceptMask:
      done = this->Run([&]() { aCase->AcceptMask(lesion, timepoint); });
      if (done)
      {
        // Accepting another mask leaves the correction open.
        if (m_Correction.has_value() && m_Correction->Lesion == lesion && m_Correction->Timepoint == timepoint)
        {
          const auto returnPair = m_Correction->ReturnPair;
          m_Correction.reset();
          if (returnPair.has_value())
            this->Run([&]() { m_ActiveCase->SetPair(*returnPair); });
        }
        this->DeactivateSegmentationTool({ timepoint });
      }
      break;

    case LesionAction::Absent:
    case LesionAction::NotAssessable:
    {
      const auto later = aCase->GetNumberOfLaterEntries(lesion, timepoint);
      if (later > 0 && !this->Confirm(tr("%1 has entries on %2 later timepoint(s). Ending its chain here removes them. Continue?")
          .arg(this->LesionName(lesion)).arg(later)))
        return;

      if (session.isNull())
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
      if (this->Confirm(tr("Propagate %1 again? Its decision on the follow-up is replaced by the new proposal.").arg(this->LesionName(lesion)))
          && !session.isNull())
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

      if (this->Confirm(question.arg(this->LesionName(lesion))) && !session.isNull())
      {
        this->LeavePromptMode();
        if (this->Run([&]() { session->Segment({ request }); }))
        {
          m_Correction.reset();

          std::vector<std::size_t> replaced;
          if (request.FollowupPoint.has_value())
            replaced.push_back(pair + 1);
          if (request.SegmentBaseline)
            replaced.push_back(pair);
          this->DeactivateSegmentationTool(replaced);
        }
      }
      break;
    }

    case LesionAction::Correct:
      this->Correct(lesion, timepoint);
      break;

    case LesionAction::Delete:
      if (this->Confirm(tr("Delete %1 on all timepoints?").arg(this->LesionName(lesion))) && !session.isNull())
        this->Run([&]() { aCase->DeleteLesion(lesion); });
      break;
  }

  if (!done || (!IsVerification(action) && LesionAction::AcceptMask != action))
    return;

  // A start that was just accepted again may leave its follow-up to verify again, and a lesion that starts on the
  // baseline has its follow-up's mask to review after its own: the walk stays then.
  const auto hasWork = LesionAction::AcceptMask == action ? &mitk::LongiTrack::HasReviewWork : &mitk::LongiTrack::HasVerificationWork;
  // The current pair: accepting a corrected mask can return the display to the pair the correction came from.
  const auto rows = mitk::LongiTrack::GetLesionRows(*aCase, m_ActiveCase->GetPair());
  const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& candidate) { return candidate.Lesion == lesion; });
  if (rows.end() == row || !hasWork(*row))
    this->FocusWork(true, hasWork);
}

void QmitkLongiTrackView::Correct(const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint)
{
  const QPointer<mitk::LongiTrack::Session> session = m_ActiveCase->GetSession();
  if (session.isNull())
    return;

  // A mask is reviewed and corrected in the pair that computed it, beside the scan it was computed from.
  const auto owner = mitk::LongiTrack::GetOwningPair(*session->GetCase(), lesion, timepoint);
  if (owner.has_value() && *owner != m_ActiveCase->GetPair())
  {
    const auto returnPair = m_ActiveCase->GetPair();
    if (!this->Run([&]() { m_ActiveCase->SetPair(*owner); }))
      return;

    // Queued after the pair change's own handling, which ends any correction.
    QMetaObject::invokeMethod(this, [this, lesion, timepoint, returnPair]()
      {
        this->Correct(lesion, timepoint);
        if (m_Correction.has_value() && m_Correction->Lesion == lesion && m_Correction->Timepoint == timepoint)
          m_Correction->ReturnPair = returnPair;
      }, Qt::QueuedConnection);
    return;
  }

  this->ShowTrackingDisplay();
  if (session.isNull())
    return;

  auto* aCase = session->GetCase();
  m_ActiveCase->SetFocusedLesion(lesion);
  m_Correction = Correction{ lesion, timepoint };

  aCase->GetSegmentation(timepoint)->SetActiveLabel(static_cast<mitk::Label::PixelType>(aCase->GetLesionNumber(lesion)));

  // The Segmentation view listens on these channels only once it exists.
  this->GetSite()->GetPage()->ShowView(SegmentationViewId);
  if (session.isNull())
    return;

  auto* selectionService = mitk::CoreServices::GetNodeSelectionService();
  selectionService->SendSelection("org.mitk.views.segmentation/referenceNode", { aCase->GetImageNode(timepoint) });
  selectionService->SendSelection("org.mitk.views.segmentation/workingNode", { aCase->GetSegmentationNode(timepoint) });

  // Queued, after the Segmentation view took the selection: its label
  // inspector selects a new segmentation's first label, and it reinitializes
  // the display, which puts both columns on one world point.
  QMetaObject::invokeMethod(this, [this]()
    {
      this->SelectFocusInSegmentationView();
      m_ActiveCase->Rebind();
      this->Refresh();
    }, Qt::QueuedConnection);

  this->Refresh();
}

QString QmitkLongiTrackView::CorrectedElsewhere(std::size_t timepoint) const
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto focused = m_ActiveCase->GetFocusedLesion();
  if (nullptr == aCase || !focused.has_value())
    return {};

  const auto owner = mitk::LongiTrack::GetOwningPair(*aCase, *focused, timepoint);
  if (!owner.has_value() || *owner == m_ActiveCase->GetPair())
    return {};

  return tr(", in TP%1 -> TP%2").arg(*owner + 1).arg(*owner + 2);
}

void QmitkLongiTrackView::DeactivateSegmentationTool(const std::vector<std::size_t>& timepoints)
{
  const auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
    return;

  // A decision on a mask ends its editing: a tool left armed would paint into
  // the decided mask with the next click. A tool on other data is the user's.
  auto* toolManager = mitk::ToolManagerProvider::GetInstance()->GetToolManager();
  const auto* working = toolManager->GetWorkingData(0);

  for (const auto timepoint : timepoints)
  {
    if (working == aCase->GetSegmentationNode(timepoint))
    {
      toolManager->ActivateTool(-1);
      return;
    }
  }
}

void QmitkLongiTrackView::SelectFocusInSegmentationView()
{
  const auto* aCase = m_ActiveCase->GetCase();
  const auto focused = m_ActiveCase->GetFocusedLesion();
  if (nullptr == aCase || !focused.has_value())
    return;

  // The Segmentation view selects the label the tool manager names.
  auto* toolManager = mitk::ToolManagerProvider::GetInstance()->GetToolManager();
  const auto* working = toolManager->GetWorkingData(0);

  for (std::size_t timepoint = 0; timepoint < aCase->GetNumberOfTimepoints(); ++timepoint)
  {
    if (working == aCase->GetSegmentationNode(timepoint) && aCase->GetEntry(*focused, timepoint).has_value())
    {
      toolManager->SetActiveWorkingLabel(static_cast<mitk::Label::PixelType>(aCase->GetLesionNumber(*focused)));
      return;
    }
  }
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
