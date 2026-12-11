/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackActiveCase.h"

#include "QmitkLongiTrackMockBackend.h"
#include "QmitkLongiTrackPreferences.h"

#include <QmitkLongiTrackCellNotices.h>
#include <QmitkMxNMultiWidget.h>

#include <berryPlatformUI.h>

#include <mitkCoreServices.h>
#include <mitkDataStorage.h>
#include <mitkIProgressService.h>
#include <mitkLog.h>
#include <mitkLongiTrackClient.h>
#include <mitkLongiTrackPairOverview.h>

#include <QApplication>
#include <QFileDialog>
#include <QMessageBox>
#include <QScopeGuard>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <utility>

namespace
{
  QString TimepointName(std::size_t timepoint)
  {
    return QString("TP%1").arg(timepoint + 1);
  }

  /**
   * Calls a function once the event loop at a level runs again: once the close
   * that asked from there has ended, with the questions of its further parts,
   * which run event loops of their own, and the Workbench is not closing. Not
   * if the context is destroyed first.
   */
  void WhenLoopRunsAgain(QObject* context, int level, std::function<void()> function, int delay = 0)
  {
    QTimer::singleShot(delay, context, [context, level, function = std::move(function)]() mutable {
      const bool closing = berry::PlatformUI::IsWorkbenchRunning() && berry::PlatformUI::GetWorkbench()->IsClosing();

      if (closing || QThread::currentThread()->loopLevel() > level)
        WhenLoopRunsAgain(context, level, std::move(function), 100);
      else
        function();
    });
  }
}

QmitkLongiTrackActiveCase::QmitkLongiTrackActiveCase()
  : m_Quality(QmitkLongiTrackPreferences::GetDefaultQuality())
{
  // A cancel from the task's card goes the way of the view's.
  m_ConnectCancelPoll.setInterval(100);
  connect(&m_ConnectCancelPoll, &QTimer::timeout, this, [this]()
    {
      if (m_ConnectTask.has_value() && m_ConnectTask->IsCancelRequested())
        this->CancelConnect();
    });
}

QmitkLongiTrackActiveCase::~QmitkLongiTrackActiveCase()
{
  this->StopConnecting();
  this->SetTrackingDisplay(nullptr);
  this->SetExplorationDisplay(nullptr);
  this->Close();
}

void QmitkLongiTrackActiveCase::Open(std::unique_ptr<mitk::LongiTrack::Case> aCase)
{
  this->Close();

  m_Session = std::make_unique<mitk::LongiTrack::Session>(std::move(aCase));
  m_Session->SetQuality(m_Quality);
  if (nullptr != m_Backend)
    m_Session->SetBackend(m_Backend);

  // Queued: the session reports the end of a call from within its own call
  // stack, where its backend must not change.
  connect(m_Session.get(), &mitk::LongiTrack::Session::BusyChanged, this, [this](bool busy)
    {
      if (!busy && m_PreferencesPending)
        this->ApplyBackendPreferences();
    }, Qt::QueuedConnection);
  m_PointSets = std::make_unique<mitk::LongiTrack::PointSetInteraction>(m_Session->GetCase());
  m_Volumes = std::make_unique<mitk::LongiTrack::Volumes>(m_Session->GetCase());
  m_Pair = 0;
  m_FocusedLesion.reset();

  // Queued: the session emits this from within its own call stack, often
  // inside the data storage's removal of a node. It must not be destroyed
  // there, and the message for the user must not open a modal event loop
  // there either.
  connect(m_Session.get(), &mitk::LongiTrack::Session::Closed, this, [this](const QString& reason)
    {
      this->Close();
      emit CaseClosed(reason);
    }, Qt::QueuedConnection);

  connect(m_Session->GetCase(), &mitk::LongiTrack::Case::Changed, this, [this]()
    {
      if (m_FocusedLesion.has_value())
      {
        const auto lesions = m_Session->GetCase()->GetLesions();
        if (std::find(lesions.begin(), lesions.end(), *m_FocusedLesion) == lesions.end())
          this->SetFocusedLesion(std::nullopt);
      }

      // A decision can end the focused lesion's chain or reopen it.
      this->RefreshNotices();
    });

  // A reorder changes the images of the active pair, and an append the
  // number of exploration cells. Rebinding refits the cells, so it must not
  // run on every lesion edit.
  connect(m_Session->GetCase(), &mitk::LongiTrack::Case::TimepointsChanged, this, &QmitkLongiTrackActiveCase::Rebind);
  connect(m_Session->GetCase(), &mitk::LongiTrack::Case::TimepointsChanged, this, &QmitkLongiTrackActiveCase::RebindExploration);
  connect(m_PointSets.get(), &mitk::LongiTrack::PointSetInteraction::ModeChanged, this, &QmitkLongiTrackActiveCase::RefreshNotices);

  // Only now: GetColumns() needs the point sets, whose creation adds helper nodes.
  m_Session->GetCase()->GetDataStorage()->AddNodeEvent.AddListener(
    mitk::MessageDelegate1<QmitkLongiTrackActiveCase, const mitk::DataNode*>(this, &QmitkLongiTrackActiveCase::OnNodeAdded));

  this->Rebind();
  this->RebindExploration();
  emit CaseChanged();
}

void QmitkLongiTrackActiveCase::Close()
{
  // A wait for the end of a call, and a Discard agreed to, belong to the case that goes.
  QObject::disconnect(m_CloseWhenIdle);
  m_CloseWhenIdle = {};
  m_DiscardWithLastView = false;

  if (nullptr == m_Session)
    return;

  m_Session->GetCase()->GetDataStorage()->AddNodeEvent.RemoveListener(
    mitk::MessageDelegate1<QmitkLongiTrackActiveCase, const mitk::DataNode*>(this, &QmitkLongiTrackActiveCase::OnNodeAdded));

  if (nullptr != m_Display)
    mitk::LongiTrack::UnbindColumns(*m_Session->GetCase(), this->GetColumns());

  if (nullptr != m_ExplorationDisplay)
    mitk::LongiTrack::UnbindColumns(*m_Session->GetCase(), this->GetExplorationColumns());

  m_Volumes.reset();
  m_PointSets.reset();
  m_Session.reset();
  m_FocusedLesion.reset();
  m_Pair = 0;
  this->RefreshNotices();

  emit CaseChanged();
}

mitk::LongiTrack::Case* QmitkLongiTrackActiveCase::GetCase() const
{
  return nullptr != m_Session ? m_Session->GetCase() : nullptr;
}

mitk::LongiTrack::Session* QmitkLongiTrackActiveCase::GetSession() const
{
  return m_Session.get();
}

mitk::LongiTrack::PointSetInteraction* QmitkLongiTrackActiveCase::GetPointSets() const
{
  return m_PointSets.get();
}

mitk::LongiTrack::Volumes* QmitkLongiTrackActiveCase::GetVolumes() const
{
  return m_Volumes.get();
}

mitk::LongiTrack::Quality QmitkLongiTrackActiveCase::GetQuality() const
{
  return m_Quality;
}

void QmitkLongiTrackActiveCase::SetQuality(mitk::LongiTrack::Quality quality)
{
  m_Quality = quality;

  if (nullptr != m_Session)
    m_Session->SetQuality(quality);
}

std::size_t QmitkLongiTrackActiveCase::GetPair() const
{
  return m_Pair;
}

void QmitkLongiTrackActiveCase::SetPair(std::size_t pair)
{
  if (nullptr == m_Session || pair == m_Pair)
    return;

  m_Session->SetActivePair(pair);
  m_PointSets->SetPair(pair);
  m_Pair = pair;

  this->Rebind();
  emit PairChanged();
}

std::optional<mitk::LongiTrack::LesionUID> QmitkLongiTrackActiveCase::GetFocusedLesion() const
{
  return m_FocusedLesion;
}

void QmitkLongiTrackActiveCase::SetFocusedLesion(const std::optional<mitk::LongiTrack::LesionUID>& lesion,
  mitk::LongiTrack::JumpMode mode)
{
  if (nullptr == m_Session || lesion == m_FocusedLesion)
    return;

  m_FocusedLesion = lesion;
  m_PointSets->SetFocusedLesion(lesion);

  if (lesion.has_value())
    mitk::LongiTrack::ActivateLesionLabels(*m_Session->GetCase(), *lesion);

  this->JumpToFocusedLesion(mode);

  emit FocusChanged();
}

void QmitkLongiTrackActiveCase::SetBackend(std::shared_ptr<mitk::LongiTrack::Backend> backend)
{
  // A closed session is about to be dropped; the backend stays for the next case.
  if (nullptr != m_Session && !m_Session->IsClosed())
    m_Session->SetBackend(backend);

  m_Backend = backend;
}

std::shared_ptr<mitk::LongiTrack::Backend> QmitkLongiTrackActiveCase::GetBackend() const
{
  return m_Backend;
}

void QmitkLongiTrackActiveCase::Connect()
{
  if (nullptr != m_Backend || this->IsConnecting())
    return;

  if (QmitkLongiTrackMockBackend::IsRequested())
  {
    this->SetBackend(std::make_shared<QmitkLongiTrackMockBackend>());
    emit ConnectionChanged();
    return;
  }

  // Finding the environment can fail as well, e.g. on a folder the user may not list.
  fs::path python;
  fs::path cacheFolder;
  try
  {
    python = mitk::LongiTrack::GetClientPython();
    cacheFolder = mitk::LongiTrack::GetClientCacheFolder();
  }
  catch (const std::exception& e)
  {
    emit ConnectFailed(tr("The LongiTrack client cannot be found: %1").arg(QString::fromStdString(e.what())));
    emit ConnectionChanged();
    return;
  }

  if (python.empty())
  {
    emit ConnectFailed(tr("The LongiTrack client is not installed."));
    emit ConnectionChanged();
    return;
  }

  const auto backend = std::make_shared<mitk::LongiTrack::WorkerBackend>(python, cacheFolder,
    QmitkLongiTrackPreferences::GetConnectionSettings());
  backend->SetModelLocation(QmitkLongiTrackPreferences::GetModelLocation());

  struct Outcome
  {
    bool Connected = false;

    /** Empty for a cancelled connect. */
    QString Error;
  };

  // Written on the thread, read once it has finished.
  const auto outcome = std::make_shared<Outcome>();

  m_Connecting = backend;
  m_ConnectThread = QThread::create([backend, outcome]()
    {
      try
      {
        backend->Connect({});
        outcome->Connected = true;
      }
      catch (const mitk::LongiTrack::CancelledException&)
      {
      }
      catch (const mitk::Exception& e)
      {
        outcome->Error = QString::fromStdString(e.GetDescription());
      }
      catch (const std::exception& e)
      {
        outcome->Error = QString::fromStdString(e.what());
      }
    });

  connect(m_ConnectThread, &QThread::finished, this, [this, backend, outcome]()
    {
      // StopConnecting() has dropped this connect already.
      if (backend != m_Connecting)
        return;

      m_ConnectThread->deleteLater();
      m_ConnectThread = nullptr;
      m_Connecting.reset();
      m_ConnectCancelPoll.stop();
      m_ConnectTask.reset();

      if (outcome->Connected)
        this->SetBackend(backend);
      else if (!outcome->Error.isEmpty())
        emit ConnectFailed(outcome->Error);

      emit ConnectionChanged();

      if (m_PreferencesPending)
        this->ApplyBackendPreferences();
    });

  m_ConnectTask.emplace("LongiTrack: Connecting to the backend", mitk::ProgressTask::Indeterminate, true);
  m_ConnectCancelPoll.start();
  m_ConnectThread->start();
  emit ConnectionChanged();
}

void QmitkLongiTrackActiveCase::CancelConnect()
{
  if (nullptr == m_Connecting)
    return;

  m_ConnectCancelPoll.stop();
  m_Connecting->Cancel();

  // The card shows the cancel, too, whichever side it came from.
  if (m_ConnectTask.has_value() && !m_ConnectTask->IsCancelRequested())
  {
    if (mitk::CoreServicePointer<mitk::IProgressService> service(mitk::CoreServices::GetProgressService()); service)
      service->RequestCancel(m_ConnectTask->GetId());
  }
}

bool QmitkLongiTrackActiveCase::IsConnecting() const
{
  return nullptr != m_Connecting;
}

std::optional<mitk::LongiTrack::ConnectionSettings> QmitkLongiTrackActiveCase::GetConnectingTo() const
{
  if (nullptr == m_Connecting)
    return std::nullopt;

  return m_Connecting->GetSettings();
}

void QmitkLongiTrackActiveCase::Disconnect()
{
  if (nullptr != m_Session && m_Session->IsBusy())
    mitkThrowException(mitk::LongiTrack::CaseBusyException) << "The backend cannot change while a call runs.";

  if (nullptr == m_Backend && !this->IsConnecting())
    return;

  this->StopConnecting();
  this->SetBackend(nullptr);
  emit ConnectionChanged();
}

void QmitkLongiTrackActiveCase::StopConnecting()
{
  if (nullptr == m_ConnectThread)
    return;

  // The connect forgets an abort that comes before it starts, so the abort
  // repeats until the thread has ended.
  do
    m_Connecting->Abort();
  while (!m_ConnectThread->wait(100));

  delete m_ConnectThread;
  m_ConnectThread = nullptr;
  m_Connecting.reset();
  m_ConnectCancelPoll.stop();
  m_ConnectTask.reset();
}

void QmitkLongiTrackActiveCase::ApplyBackendPreferences()
{
  if (this->IsConnecting() || (nullptr != m_Session && m_Session->IsBusy()))
  {
    m_PreferencesPending = true;
    return;
  }

  m_PreferencesPending = false;
  const auto worker = std::dynamic_pointer_cast<mitk::LongiTrack::WorkerBackend>(m_Backend);

  if (nullptr == worker)
    return;

  worker->SetModelLocation(QmitkLongiTrackPreferences::GetModelLocation());

  if (worker->GetSettings() == QmitkLongiTrackPreferences::GetConnectionSettings())
    return;

  this->SetBackend(nullptr);
  emit ConnectionChanged();

  if (QmitkLongiTrackPreferences::ConnectsOnItsOwn())
    this->Connect();
}

void QmitkLongiTrackActiveCase::SetTrackingDisplay(QmitkMxNMultiWidget* display)
{
  if (display == m_Display)
    return;

  disconnect(m_LayoutConnection);
  m_TrackingNotices.reset();
  m_Display = display;

  if (nullptr != display)
  {
    m_TrackingNotices = std::make_unique<QmitkLongiTrackCellNotices>(display);

    // ApplyLayout rebuilds every cell, and a rebuilt cell has forgotten the binding.
    m_LayoutConnection = connect(display, &QmitkMxNMultiWidget::LayoutChanged, this, &QmitkLongiTrackActiveCase::Rebind);
    this->Rebind();
  }

  emit TrackingDisplayChanged();
}

QmitkMxNMultiWidget* QmitkLongiTrackActiveCase::GetTrackingDisplay() const
{
  return m_Display;
}

void QmitkLongiTrackActiveCase::SetExplorationDisplay(QmitkMxNMultiWidget* display)
{
  if (display == m_ExplorationDisplay)
    return;

  disconnect(m_ExplorationLayoutConnection);
  m_ExplorationNotices.reset();
  m_ExplorationDisplay = display;

  if (nullptr != display)
  {
    m_ExplorationNotices = std::make_unique<QmitkLongiTrackCellNotices>(display);
    m_ExplorationLayoutConnection = connect(display, &QmitkMxNMultiWidget::LayoutChanged, this, &QmitkLongiTrackActiveCase::RebindExploration);
    this->RebindExploration();
  }

  emit ExplorationDisplayChanged();
}

QmitkMxNMultiWidget* QmitkLongiTrackActiveCase::GetExplorationDisplay() const
{
  return m_ExplorationDisplay;
}

std::vector<mitk::LongiTrack::DisplayColumn> QmitkLongiTrackActiveCase::GetExplorationColumns() const
{
  return mitk::LongiTrack::GetExplorationColumns(m_ExplorationDisplay->GetMultiWidgetName(), m_Session->GetCase()->GetNumberOfTimepoints());
}

void QmitkLongiTrackActiveCase::RebindExploration()
{
  if (nullptr == m_ExplorationDisplay || nullptr == m_Session)
    return;

  const auto* aCase = m_Session->GetCase();

  try
  {
    // One cell per timepoint. The new layout's LayoutChanged comes back
    // here, with the cells to bind.
    if (m_ExplorationDisplay->ListWindowDescriptors().size() != aCase->GetNumberOfTimepoints())
    {
      m_ExplorationDisplay->ApplyLayout(mitk::LongiTrack::CreateExplorationLayout(
        m_ExplorationDisplay->GetMultiWidgetName().toStdString(), aCase->GetNumberOfTimepoints()));
      return;
    }

    const auto columns = this->GetExplorationColumns();
    mitk::LongiTrack::BindColumns(m_ExplorationDisplay, *aCase, columns);

    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_ExplorationDisplay, column);
  }
  catch (const std::exception& e)
  {
    MITK_ERROR << "The exploration display could not show the case: " << e.what();
    return;
  }

  if (m_FocusedLesion.has_value())
    mitk::LongiTrack::JumpToLesion(m_ExplorationDisplay, *aCase, this->GetExplorationColumns(), *m_FocusedLesion);

  this->RefreshNotices();
}

void QmitkLongiTrackActiveCase::OnNodeAdded(const mitk::DataNode* node)
{
  if (nullptr == node->GetProperty("helper object") && nullptr == node->GetProperty("hidden object"))
    return;

  try
  {
    const auto* aCase = m_Session->GetCase();

    if (nullptr != m_Display)
      mitk::LongiTrack::BindToolNodes(*aCase, this->GetColumns());

    if (nullptr != m_ExplorationDisplay)
      mitk::LongiTrack::BindToolNodes(*aCase, this->GetExplorationColumns());
  }
  catch (const std::exception& e)
  {
    // Inside another component's Add: an exception must abort neither that
    // Add nor the storage's other listeners.
    MITK_ERROR << "The LongiTrack displays could not bind a tool's node: " << e.what();
  }
}

std::vector<mitk::LongiTrack::DisplayColumn> QmitkLongiTrackActiveCase::GetColumns() const
{
  auto columns = mitk::LongiTrack::GetTrackingColumns(m_Display->GetMultiWidgetName(), m_Pair,
    QmitkLongiTrackPreferences::GetTrackingArrangement(m_Session->GetCase()));
  columns[0].ExtraNodes = m_PointSets->GetNodes(mitk::LongiTrack::Column::Baseline);
  columns[1].ExtraNodes = m_PointSets->GetNodes(mitk::LongiTrack::Column::Followup);
  return columns;
}

void QmitkLongiTrackActiveCase::Rebind()
{
  if (nullptr == m_Display || nullptr == m_Session)
    return;

  try
  {
    // The point sets show only in the tracking display, which rebinds when it
    // opens, so a change made while it was closed arrives then. Inside the try,
    // so that a failing rebuild is logged like a failing bind.
    m_PointSets->SetShowPointsUnderMasks(QmitkLongiTrackPreferences::ShowsPointsUnderMasks());

    // The arrangement follows the preferences and the case's first scan. The
    // new layout's LayoutChanged comes back here, with the cells to bind.
    const auto arrangement = QmitkLongiTrackPreferences::GetTrackingArrangement(m_Session->GetCase());
    if (!mitk::LongiTrack::ShowsTrackingLayout(*m_Display, arrangement))
    {
      if (m_ApplyingLayout)
        mitkThrowException(mitk::LongiTrack::Exception) << "The layout applied does not show the arrangement asked for.";

      m_ApplyingLayout = true;
      const auto reset = qScopeGuard([this]() { m_ApplyingLayout = false; });
      m_Display->ApplyLayout(mitk::LongiTrack::CreateTrackingLayout(m_Display->GetMultiWidgetName().toStdString(), arrangement));
      return;
    }

    const auto columns = this->GetColumns();
    mitk::LongiTrack::BindColumns(m_Display, *m_Session->GetCase(), columns);

    for (const auto& column : columns)
      mitk::LongiTrack::ReinitColumn(m_Display, column);
  }
  catch (const std::exception& e)
  {
    MITK_ERROR << "The tracking display could not show the pair: " << e.what();
    return;
  }

  this->JumpToFocusedLesion();
}

void QmitkLongiTrackActiveCase::JumpToFocusedLesion(mitk::LongiTrack::JumpMode mode)
{
  if (nullptr != m_Session && m_FocusedLesion.has_value())
  {
    if (nullptr != m_Display)
      mitk::LongiTrack::JumpToLesion(m_Display, *m_Session->GetCase(), this->GetColumns(), *m_FocusedLesion, mode);

    if (nullptr != m_ExplorationDisplay)
      mitk::LongiTrack::JumpToLesion(m_ExplorationDisplay, *m_Session->GetCase(), this->GetExplorationColumns(), *m_FocusedLesion, mode);
  }

  // Also without a focused lesion: the notices of the one before must go.
  this->RefreshNotices();
}

void QmitkLongiTrackActiveCase::SetPlateSubject(const std::optional<std::pair<mitk::LongiTrack::LesionUID, std::size_t>>& subject)
{
  // The view sets the subject on every change of the case, during a drag, too.
  if (subject == m_PlateSubject)
    return;

  m_PlateSubject = subject;
  this->RefreshNotices();
}

QString QmitkLongiTrackActiveCase::GetPlateNoticeLine(std::size_t timepoint) const
{
  const auto* aCase = this->GetCase();
  if (nullptr == aCase || !m_FocusedLesion.has_value())
    return {};

  const auto notice = mitk::LongiTrack::GetCellNotice(*aCase, *m_FocusedLesion, timepoint);
  if (!notice.has_value())
    return {};

  switch (notice->Kind)
  {
    case mitk::LongiTrack::CellNoticeKind::BorrowedPosition:
      return tr("Shown at %1's position").arg(TimepointName(*notice->Timepoint));

    case mitk::LongiTrack::CellNoticeKind::NoPosition:
      if (!notice->Timepoint.has_value())
        return tr("No earlier position to show");

      if (timepoint == *notice->Timepoint)
        return tr("The point lies outside this scan");

      return tr("%1's position lies outside this scan").arg(TimepointName(*notice->Timepoint));

    default:
      return {};
  }
}

void QmitkLongiTrackActiveCase::RefreshNotices()
{
  std::vector<QmitkLongiTrackCellNotices::WindowNotice> tracking;
  std::vector<QmitkLongiTrackCellNotices::WindowNotice> exploration;

  try
  {
    const auto* aCase = this->GetCase();
    const auto lesions = nullptr != aCase ? aCase->GetLesions() : std::vector<mitk::LongiTrack::LesionUID>();

    const bool showsTracking = nullptr != m_PointSets && nullptr != m_TrackingNotices && nullptr != m_Display;
    const auto trackingColumns = showsTracking ? this->GetColumns() : std::vector<mitk::LongiTrack::DisplayColumn>();
    const bool prompting = showsTracking && mitk::LongiTrack::PointSetInteraction::Mode::Prompt == m_PointSets->GetMode();

    if (m_FocusedLesion.has_value() && std::find(lesions.begin(), lesions.end(), *m_FocusedLesion) != lesions.end())
    {
      const auto& lesion = *m_FocusedLesion;
      const auto color = aCase->GetLesionColor(lesion);

      const auto noticesOf = [&](const std::vector<mitk::LongiTrack::DisplayColumn>& columns, bool veils,
        const std::optional<std::size_t>& plateTimepoint)
        {
          std::vector<QmitkLongiTrackCellNotices::WindowNotice> notices;

          for (const auto& column : columns)
          {
            // The decision plate carries the notice's line under its own note.
            if (plateTimepoint == column.Timepoint)
              continue;

            const auto notice = mitk::LongiTrack::GetCellNotice(*aCase, lesion, column.Timepoint);
            if (!notice.has_value())
              continue;

            notices.push_back({ column.CrosshairWindowId, this->GetNoticeText(*notice, column.Timepoint),
              QColor::fromRgbF(color.GetRed(), color.GetGreen(), color.GetBlue()), veils && notice->IsVeiled() });
          }

          return notices;
        };

      if (showsTracking)
      {
        const auto plateTimepoint = m_PlateSubject.has_value() && lesion == m_PlateSubject->first
          ? std::optional<std::size_t>(m_PlateSubject->second)
          : std::nullopt;

        // The mode's notice takes the follow-up's crosshair window. After a
        // prompt the new lesion has the focus, and its notice there would
        // only say that it is not propagated yet.
        auto columns = trackingColumns;
        if (prompting)
          columns.resize(1);

        // No veil for the lesion: the focus survives a pair step, so a veil
        // would cover the baseline's windows, where the user prompts the
        // pair's new lesions.
        tracking = noticesOf(columns, false, plateTimepoint);
      }

      if (nullptr != m_ExplorationNotices && nullptr != m_ExplorationDisplay)
        exploration = noticesOf(this->GetExplorationColumns(), true, std::nullopt);
    }

    // Only the baseline takes prompts. Unmarked, a click on a lesion in the
    // follow-up would do nothing and say nothing. Without a lesion, too: the
    // mode is on before the first prompt.
    if (prompting)
    {
      const auto& followup = trackingColumns[1];
      for (const auto& windowId : followup.WindowIds)
      {
        const auto text = windowId == followup.CrosshairWindowId ? this->GetPromptNoticeText() : QString();
        tracking.push_back({ windowId, text, QColor(), true });
      }
    }
  }
  catch (const std::exception& e)
  {
    MITK_ERROR << "The LongiTrack displays could not put up their notices: " << e.what();
    tracking.clear();
    exploration.clear();
  }

  if (nullptr != m_TrackingNotices)
    m_TrackingNotices->SetNotices(tracking);

  if (nullptr != m_ExplorationNotices)
    m_ExplorationNotices->SetNotices(exploration);
}

QString QmitkLongiTrackActiveCase::GetNoticeText(const mitk::LongiTrack::CellNotice& notice, std::size_t timepoint) const
{
  const auto& aCase = *m_Session->GetCase();
  const auto& lesion = *m_FocusedLesion;
  const auto name = QString("L%1").arg(aCase.GetLesionNumber(lesion));
  const auto here = TimepointName(timepoint);

  switch (notice.Kind)
  {
    case mitk::LongiTrack::CellNoticeKind::BeforeStart:
      return tr("%1 starts on %2").arg(name, TimepointName(*notice.Timepoint));

    case mitk::LongiTrack::CellNoticeKind::AfterEnd:
    {
      const auto end = *notice.Timepoint;
      const auto state = mitk::LongiTrack::PointState::Absent == notice.EndState ? tr("absent") : tr("not assessable");
      const auto ended = tr("%1 ended on %2: %3").arg(name, TimepointName(end), state);

      // Only where the LongiTrack view offers Un-skip: not while the pair's
      // baseline is unlocked, for example. A chain never ends on its start,
      // so the end has a pair before it.
      if (mitk::LongiTrack::GetActionTimepoints(aCase, lesion, end - 1, mitk::LongiTrack::LesionAction::Unskip).empty())
        return ended;

      return tr("%1\nUn-skip it there to go on").arg(ended);
    }

    case mitk::LongiTrack::CellNoticeKind::NotPropagated:
      return tr("%1 not propagated to %2 yet").arg(name, here);

    case mitk::LongiTrack::CellNoticeKind::BorrowedPosition:
      return tr("%1 has no point on %2\nShown at %3's position").arg(name, here, TimepointName(*notice.Timepoint));

    default:
      if (!notice.Timepoint.has_value())
        return tr("%1 has no point on %2\nNo earlier position to show").arg(name, here);

      if (timepoint == *notice.Timepoint)
        return tr("%1's point on %2\nlies outside this scan").arg(name, here);

      return tr("%1 has no point on %2\n%3's position lies outside this scan").arg(name, here, TimepointName(*notice.Timepoint));
  }
}

QString QmitkLongiTrackActiveCase::GetPromptNoticeText() const
{
  const auto baseline = TimepointName(m_Pair);
  const auto followup = TimepointName(m_Pair + 1);

  if (m_Pair + 2 == m_Session->GetCase()->GetNumberOfTimepoints())
    return tr("Prompts go to %1\nNew on %2: cannot be prompted in this beta version (sorry)").arg(baseline, followup);

  return tr("Prompts go to %1\nNew on %2: prompt it in %2 -> %3").arg(baseline, followup, TimepointName(m_Pair + 2));
}

void QmitkLongiTrackActiveCase::AttachView()
{
  ++m_Views;
}

void QmitkLongiTrackActiveCase::DetachView()
{
  if (0 == m_Views)
    return;

  --m_Views;

  if (0 != m_Views)
    return;

  // Taken now: the answer is forgotten once the loop that asked runs again, which may come before the queued call.
  const bool discardAgreed = std::exchange(m_DiscardWithLastView, false);

  // At shutdown the case goes with the application, after the views asked. Queued: a view's destructor calls this,
  // and the question must not run inside it.
  if (!berry::PlatformUI::GetWorkbench()->IsClosing())
    QMetaObject::invokeMethod(this, [this, discardAgreed]() { this->CloseWithoutViews(discardAgreed); }, Qt::QueuedConnection);
}

void QmitkLongiTrackActiveCase::CloseWithoutViews(bool discardAgreed)
{
  // A view may have opened meanwhile.
  if (0 != m_Views || nullptr == m_Session)
    return;

  if (m_Session->IsBusy())
  {
    if (!m_CloseWhenIdle)
    {
      m_CloseWhenIdle = connect(m_Session.get(), &mitk::LongiTrack::Session::BusyChanged, this, [this, discardAgreed](bool busy)
        {
          if (busy)
            return;

          QObject::disconnect(m_CloseWhenIdle);

          // Queued: the session emits this from within the end of its call.
          QMetaObject::invokeMethod(this, [this, discardAgreed]() { this->CloseWithoutViews(discardAgreed); }, Qt::QueuedConnection);
        });
    }
    return;
  }

  if (discardAgreed)
  {
    this->DiscardCase();
    return;
  }

  const auto name = QString::fromStdString(this->GetCase()->GetTaskListNode()->GetName());

  // No view is left to show the case, so the question comes back until the changes are saved or discarded. The
  // dialog runs an event loop: the case can close, or a view open, meanwhile.
  while (nullptr != this->GetCase() && 0 == m_Views && this->GetCase()->HasUnsavedChanges())
  {
    QMessageBox question(QMessageBox::Question, tr("Close LongiTrack"),
      tr("The LongiTrack views were closed, which closes the case \"%1\". It has unsaved changes.").arg(name),
      QMessageBox::Save | QMessageBox::Discard);
    question.setDefaultButton(QMessageBox::Save);

    if (QMessageBox::Discard == question.exec())
    {
      this->DiscardCase();
      return;
    }

    this->SaveCase(nullptr);
  }

  if (0 == m_Views)
    this->Close();
}

std::size_t QmitkLongiTrackActiveCase::GetNumberOfViews() const
{
  return m_Views;
}

bool QmitkLongiTrackActiveCase::IsLeftUnsavedByTheLastView() const
{
  const auto* aCase = this->GetCase();
  const auto* session = this->GetSession();
  return m_Views <= 1 && nullptr != aCase && (aCase->HasUnsavedChanges() || (nullptr != session && session->IsBusy()));
}

bool QmitkLongiTrackActiveCase::ConfirmClosingTheLastView(QWidget* parent)
{
  const auto* session = this->GetSession();
  if (nullptr != session && session->IsBusy())
  {
    QMessageBox::information(parent, tr("LongiTrack"),
      tr("LongiTrack is working. Cancel the backend call or wait for its end before closing the last LongiTrack view."));
    return false;
  }

  const auto level = QThread::currentThread()->loopLevel();
  const auto answer = this->AskLeavingCase(parent, tr("Close LongiTrack"), true);

  if (LeavingAnswer::Discard == answer)
  {
    m_DiscardWithLastView = true;

    // A close that goes ahead takes the last view, and with it the answer, first.
    WhenLoopRunsAgain(this, level, [this]() { m_DiscardWithLastView = false; });
  }

  return LeavingAnswer::Cancel != answer;
}

bool QmitkLongiTrackActiveCase::ChooseWorkingDirectory(QWidget* parent)
{
  // The dialog can close the case.
  const QPointer<mitk::LongiTrack::Session> session = this->GetSession();
  if (session.isNull())
    return false;

  const auto directory = QFileDialog::getExistingDirectory(parent, tr("Choose a new or empty folder for the case"));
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

  if (!error.isEmpty())
  {
    QMessageBox::warning(parent, tr("LongiTrack"), tr("The case cannot be saved there: %1").arg(error));
    return false;
  }

  return true;
}

bool QmitkLongiTrackActiveCase::SaveCase(QWidget* parent)
{
  auto* aCase = this->GetCase();
  if (nullptr == aCase)
    return false;

  if (!aCase->GetWorkingDirectory().has_value())
    return this->ChooseWorkingDirectory(parent);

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

  if (!error.isEmpty())
  {
    QMessageBox::warning(parent, tr("LongiTrack"), tr("The case could not be saved: %1").arg(error));
    return false;
  }

  return true;
}

bool QmitkLongiTrackActiveCase::ConfirmLeavingCase(QWidget* parent, const QString& title, bool removeOnDiscard)
{
  const auto answer = this->AskLeavingCase(parent, title, removeOnDiscard);

  if (LeavingAnswer::Discard == answer && removeOnDiscard)
    this->DiscardCase();

  return LeavingAnswer::Cancel != answer;
}

QmitkLongiTrackActiveCase::LeavingAnswer QmitkLongiTrackActiveCase::AskLeavingCase(QWidget* parent, const QString& title,
  bool describeRemoval)
{
  const auto* aCase = this->GetCase();
  if (nullptr == aCase || !aCase->HasUnsavedChanges())
    return LeavingAnswer::Saved;

  const auto name = QString::fromStdString(aCase->GetTaskListNode()->GetName());
  const bool saved = aCase->GetWorkingDirectory().has_value();

  QMessageBox question(QMessageBox::Question, title,
    saved ? tr("The case \"%1\" has unsaved changes.").arg(name) : tr("The case \"%1\" is not saved yet.").arg(name),
    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, parent);
  question.setDefaultButton(QMessageBox::Cancel);

  if (describeRemoval)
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
      return this->SaveCase(parent) ? LeavingAnswer::Saved : LeavingAnswer::Cancel;
    case QMessageBox::Discard:
      return LeavingAnswer::Discard;
    default:
      return LeavingAnswer::Cancel;
  }
}

void QmitkLongiTrackActiveCase::DiscardCase()
{
  auto* aCase = this->GetCase();
  if (nullptr == aCase)
    return;

  mitk::DataStorage::Pointer storage = aCase->GetDataStorage();
  std::vector<mitk::DataNode::Pointer> nodes;

  for (auto* node : aCase->GetOwnNodes())
    nodes.push_back(node);

  // Closed first: removing a node of the open case would close it with a
  // message for the user that the case was closed.
  this->Close();

  for (const auto& node : nodes)
    storage->Remove(node);
}
