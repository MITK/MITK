/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackTimepointsDialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

QmitkLongiTrackTimepointsDialog::QmitkLongiTrackTimepointsDialog(mitk::LongiTrack::Session* session, QWidget* parent)
  : QDialog(parent),
    m_Session(session),
    m_Case(session->GetCase())
{
  this->setWindowTitle(tr("LongiTrack timepoints"));

  auto* layout = new QVBoxLayout(this);
  auto* listRow = new QHBoxLayout;
  m_Timepoints = new QListWidget(this);
  listRow->addWidget(m_Timepoints, 1);

  auto* moveButtons = new QVBoxLayout;
  m_Up = new QPushButton(tr("Up"), this);
  m_Down = new QPushButton(tr("Down"), this);
  m_Up->setToolTip(tr("Timepoints can be reordered until the first lesion is prompted"));
  m_Down->setToolTip(m_Up->toolTip());
  moveButtons->addWidget(m_Up);
  moveButtons->addWidget(m_Down);
  moveButtons->addStretch();
  listRow->addLayout(moveButtons);
  layout->addLayout(listRow);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  m_Append = buttons->addButton(tr("Append timepoint..."), QDialogButtonBox::ActionRole);
  layout->addWidget(buttons);

  // Return in the list must close the dialog, not move or append a timepoint.
  for (auto* button : { m_Up, m_Down, m_Append })
    button->setAutoDefault(false);
  buttons->button(QDialogButtonBox::Close)->setDefault(true);

  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(m_Append, &QPushButton::clicked, this, &QmitkLongiTrackTimepointsDialog::AppendRequested);
  connect(m_Timepoints, &QListWidget::currentRowChanged, this, &QmitkLongiTrackTimepointsDialog::RefreshButtons);

  for (const auto& [button, delta] : { std::pair{ m_Up, -1 }, std::pair{ m_Down, 1 } })
  {
    connect(button, &QPushButton::clicked, this, [this, delta]()
      {
        const int row = m_Timepoints->currentRow();
        if (row >= 0)
          emit MoveRequested(static_cast<std::size_t>(row), delta);
      });
  }

  connect(m_Case, &mitk::LongiTrack::Case::Changed, this, &QmitkLongiTrackTimepointsDialog::Refresh);
  connect(m_Session, &mitk::LongiTrack::Session::BusyChanged, this, &QmitkLongiTrackTimepointsDialog::RefreshButtons);
  connect(m_Case, &QObject::destroyed, this, &QDialog::reject);

  this->Refresh();
  m_Timepoints->setCurrentRow(0);
}

void QmitkLongiTrackTimepointsDialog::Refresh()
{
  if (nullptr == m_Case)
    return;

  const int row = m_Timepoints->currentRow();
  const auto selected = row >= 0 && row < static_cast<int>(m_Images.size()) ? m_Images[row] : nullptr;

  {
    const QSignalBlocker blocker(m_Timepoints);
    m_Timepoints->clear();
    m_Images.clear();

    for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
    {
      const auto* image = m_Case->GetImageNode(tp);
      m_Timepoints->addItem(QString("TP%1  %2  (%3)").arg(tp + 1)
        .arg(QString::fromStdString(m_Case->GetDisplayName(tp)))
        .arg(QString::fromStdString(image->GetName())));
      m_Images.push_back(image);
    }

    const auto current = std::find(m_Images.begin(), m_Images.end(), selected);
    if (m_Images.end() != current)
      m_Timepoints->setCurrentRow(static_cast<int>(std::distance(m_Images.begin(), current)));
    else
      m_Timepoints->setCurrentRow(std::min(row, m_Timepoints->count() - 1));
  }

  this->RefreshButtons();
}

void QmitkLongiTrackTimepointsDialog::RefreshButtons()
{
  const bool idle = nullptr != m_Session && !m_Session->IsBusy();
  const bool canReorder = nullptr != m_Case && m_Case->CanReorder();
  const int row = m_Timepoints->currentRow();

  m_Up->setVisible(canReorder);
  m_Down->setVisible(canReorder);
  m_Up->setEnabled(idle && row > 0);
  m_Down->setEnabled(idle && row >= 0 && row + 1 < m_Timepoints->count());
  m_Append->setEnabled(idle);
}
