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

#include <algorithm>

QmitkLongiTrackActiveCase::QmitkLongiTrackActiveCase() = default;

QmitkLongiTrackActiveCase::~QmitkLongiTrackActiveCase()
{
  this->SetTrackingDisplay(nullptr);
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

  // A reorder changes the images of the active pair. Rebinding refits the
  // cells, so it must not run on every lesion edit.
  connect(m_Session->GetCase(), &mitk::LongiTrack::Case::TimepointsChanged, this, &QmitkLongiTrackActiveCase::Rebind);

  this->Rebind();
  emit CaseChanged();
}

void QmitkLongiTrackActiveCase::Close()
{
  if (nullptr == m_Session)
    return;

  if (nullptr != m_Display)
    mitk::LongiTrack::UnbindColumns(*m_Session->GetCase(), this->GetColumns());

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

void QmitkLongiTrackActiveCase::SetFocusedLesion(const std::optional<mitk::LongiTrack::LesionUID>& lesion)
{
  if (nullptr == m_Session || lesion == m_FocusedLesion)
    return;

  m_FocusedLesion = lesion;
  m_PointSets->SetFocusedLesion(lesion);
  this->JumpToFocusedLesion();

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

std::vector<mitk::LongiTrack::DisplayColumn> QmitkLongiTrackActiveCase::GetColumns() const
{
  auto columns = mitk::LongiTrack::GetTrackingColumns(m_Display->GetMultiWidgetName(), m_Pair);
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

void QmitkLongiTrackActiveCase::JumpToFocusedLesion()
{
  if (nullptr == m_Display || nullptr == m_Session || !m_FocusedLesion.has_value())
    return;

  for (const auto& column : this->GetColumns())
  {
    // A column whose timepoint has no point for the lesion stays where it is.
    const auto entry = m_Session->GetCase()->GetEntry(*m_FocusedLesion, column.Timepoint);
    if (entry.has_value() && entry->Point.has_value())
      mitk::LongiTrack::JumpColumn(m_Display, column, *entry->Point);
  }
}
