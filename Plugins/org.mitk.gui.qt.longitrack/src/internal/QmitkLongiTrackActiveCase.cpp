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

#include <mitkLog.h>
#include <mitkLongiTrackClient.h>
#include <mitkLongiTrackPairOverview.h>

#include <QScopeGuard>
#include <QThread>

#include <algorithm>

namespace
{
  QString TimepointName(std::size_t timepoint)
  {
    return QString("TP%1").arg(timepoint + 1);
  }
}

QmitkLongiTrackActiveCase::QmitkLongiTrackActiveCase() = default;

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
  m_Session->SetQuality(QmitkLongiTrackPreferences::GetQuality());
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

  this->Rebind();
  this->RebindExploration();
  emit CaseChanged();
}

void QmitkLongiTrackActiveCase::Close()
{
  if (nullptr == m_Session)
    return;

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
  auto outcome = std::make_shared<Outcome>();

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

      if (outcome->Connected)
        this->SetBackend(backend);
      else if (!outcome->Error.isEmpty())
        emit ConnectFailed(outcome->Error);

      emit ConnectionChanged();

      if (m_PreferencesPending)
        this->ApplyBackendPreferences();
    });

  m_ConnectThread->start();
  emit ConnectionChanged();
}

void QmitkLongiTrackActiveCase::CancelConnect()
{
  if (nullptr != m_Connecting)
    m_Connecting->Cancel();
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

      if (nullptr != m_TrackingNotices && nullptr != m_Display)
      {
        const auto plateTimepoint = m_PlateSubject.has_value() && lesion == m_PlateSubject->first
          ? std::optional<std::size_t>(m_PlateSubject->second)
          : std::nullopt;

        // No veil here: the focus survives a pair step, so a veil would cover
        // the windows where the user prompts the pair's new lesions.
        tracking = noticesOf(this->GetColumns(), false, plateTimepoint);
      }

      if (nullptr != m_ExplorationNotices && nullptr != m_ExplorationDisplay)
        exploration = noticesOf(this->GetExplorationColumns(), true, std::nullopt);
    }
  }
  catch (const std::exception& e)
  {
    MITK_ERROR << "The LongiTrack displays could not say why they do not show the focused lesion: " << e.what();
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
