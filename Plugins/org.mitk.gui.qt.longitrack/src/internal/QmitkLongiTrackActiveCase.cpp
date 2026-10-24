/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackActiveCase.h"

#include "QmitkLongiTrackPreferences.h"

#include <QmitkMxNMultiWidget.h>

#include <mitkLog.h>

#include <QScopeGuard>

#include <algorithm>

QmitkLongiTrackActiveCase::QmitkLongiTrackActiveCase() = default;

QmitkLongiTrackActiveCase::~QmitkLongiTrackActiveCase()
{
  this->SetTrackingDisplay(nullptr);
  this->SetExplorationDisplay(nullptr);
  this->Close();
}

void QmitkLongiTrackActiveCase::Open(std::unique_ptr<mitk::LongiTrack::Case> aCase)
{
  this->Close();

  m_Session = std::make_unique<mitk::LongiTrack::Session>(std::move(aCase));
  m_Session->SetQuality(QmitkLongiTrackPreferences::GetQuality());
  m_Session->SetModelLocation(QmitkLongiTrackPreferences::Get()->Get(QmitkLongiTrackPreferences::ModelLocationKey, ""));
  if (nullptr != m_Backend)
    m_Session->SetBackend(m_Backend);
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
      if (!m_FocusedLesion.has_value())
        return;

      const auto lesions = m_Session->GetCase()->GetLesions();
      if (std::find(lesions.begin(), lesions.end(), *m_FocusedLesion) == lesions.end())
        this->SetFocusedLesion(std::nullopt);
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
  if (nullptr != m_Session)
    m_Session->SetBackend(backend);

  m_Backend = backend;
}

std::shared_ptr<mitk::LongiTrack::Backend> QmitkLongiTrackActiveCase::GetBackend() const
{
  return m_Backend;
}

void QmitkLongiTrackActiveCase::SetTrackingDisplay(QmitkMxNMultiWidget* display)
{
  if (display == m_Display)
    return;

  disconnect(m_LayoutConnection);
  m_Display = display;

  if (nullptr != display)
  {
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
  m_ExplorationDisplay = display;

  if (nullptr != display)
  {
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
  catch (const mitk::Exception& e)
  {
    MITK_ERROR << "The exploration display could not show the case: " << e.GetDescription();
    return;
  }

  if (m_FocusedLesion.has_value())
    mitk::LongiTrack::JumpToLesion(m_ExplorationDisplay, *aCase, this->GetExplorationColumns(), *m_FocusedLesion);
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
  catch (const mitk::Exception& e)
  {
    MITK_ERROR << "The tracking display could not show the pair: " << e.GetDescription();
    return;
  }

  this->JumpToFocusedLesion();
}

void QmitkLongiTrackActiveCase::JumpToFocusedLesion(mitk::LongiTrack::JumpMode mode)
{
  if (nullptr == m_Session || !m_FocusedLesion.has_value())
    return;

  if (nullptr != m_Display)
    mitk::LongiTrack::JumpToLesion(m_Display, *m_Session->GetCase(), this->GetColumns(), *m_FocusedLesion, mode);

  if (nullptr != m_ExplorationDisplay)
    mitk::LongiTrack::JumpToLesion(m_ExplorationDisplay, *m_Session->GetCase(), this->GetExplorationColumns(), *m_FocusedLesion, mode);
}
