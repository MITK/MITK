/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackPreferencePage.h"

#include "QmitkLongiTrackPreferences.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

QmitkLongiTrackPreferencePage::QmitkLongiTrackPreferencePage() = default;

QmitkLongiTrackPreferencePage::~QmitkLongiTrackPreferencePage() = default;

void QmitkLongiTrackPreferencePage::Init(berry::IWorkbench::Pointer)
{
}

void QmitkLongiTrackPreferencePage::CreateQtControl(QWidget* parent)
{
  m_Control = new QWidget(parent);
  auto* layout = new QVBoxLayout(m_Control);
  auto* form = new QFormLayout;
  layout->addLayout(form);

  m_Host = new QLineEdit(m_Control);
  m_Host->setPlaceholderText(tr("e.g. gpu-server.example.org"));
  form->addRow(tr("Host"), m_Host);

  m_Port = new QSpinBox(m_Control);
  m_Port->setRange(1, 65535);
  form->addRow(tr("Port"), m_Port);

  auto* keyRow = new QHBoxLayout;
  m_KeyFile = new QLineEdit(m_Control);
  m_KeyFile->setToolTip(tr("The Ed25519 private key file the backend knows this workstation by"));
  auto* browse = new QPushButton(tr("Browse..."), m_Control);
  connect(browse, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnBrowseKeyFile);
  keyRow->addWidget(m_KeyFile);
  keyRow->addWidget(browse);
  form->addRow(tr("Private key file"), keyRow);

  m_ModelLocation = new QLineEdit(m_Control);
  m_ModelLocation->setPlaceholderText(tr("backend default"));
  m_ModelLocation->setToolTip(tr("A Hugging Face Hub repository (owner/name) or a folder on the backend, optionally with @version"));
  form->addRow(tr("Model location"), m_ModelLocation);

  m_Quality = new QComboBox(m_Control);
  for (const auto quality : mitk::LongiTrack::GetQualities())
    m_Quality->addItem(QString::fromStdString(mitk::LongiTrack::ToString(quality)));
  form->addRow(tr("Quality"), m_Quality);

  m_TestButton = new QPushButton(tr("Test connection"), m_Control);
  m_TestButton->setEnabled(false);
  m_TestButton->setToolTip(tr("Not available yet: this build has no backend client"));
  layout->addWidget(m_TestButton, 0, Qt::AlignLeft);

  auto* note = new QLabel(tr("The connection to the backend is authenticated but not encrypted. "
    "Use an SSH tunnel or a trusted network."), m_Control);
  note->setWordWrap(true);
  layout->addWidget(note);
  layout->addStretch();

  this->Update();
}

QWidget* QmitkLongiTrackPreferencePage::GetQtControl() const
{
  return m_Control;
}

bool QmitkLongiTrackPreferencePage::PerformOk()
{
  auto* preferences = QmitkLongiTrackPreferences::Get();
  preferences->Put(QmitkLongiTrackPreferences::HostKey, m_Host->text().trimmed().toStdString());
  preferences->PutInt(QmitkLongiTrackPreferences::PortKey, m_Port->value());
  preferences->Put(QmitkLongiTrackPreferences::PrivateKeyFileKey, m_KeyFile->text().trimmed().toStdString());
  preferences->Put(QmitkLongiTrackPreferences::ModelLocationKey, m_ModelLocation->text().trimmed().toStdString());
  preferences->Put(QmitkLongiTrackPreferences::QualityKey, m_Quality->currentText().toStdString());
  preferences->Flush();
  return true;
}

void QmitkLongiTrackPreferencePage::PerformCancel()
{
}

void QmitkLongiTrackPreferencePage::Update()
{
  const auto* preferences = QmitkLongiTrackPreferences::Get();
  m_Host->setText(QString::fromStdString(preferences->Get(QmitkLongiTrackPreferences::HostKey, "")));
  m_Port->setValue(preferences->GetInt(QmitkLongiTrackPreferences::PortKey, QmitkLongiTrackPreferences::DefaultPort));
  m_KeyFile->setText(QString::fromStdString(preferences->Get(QmitkLongiTrackPreferences::PrivateKeyFileKey, "")));
  m_ModelLocation->setText(QString::fromStdString(preferences->Get(QmitkLongiTrackPreferences::ModelLocationKey, "")));
  m_Quality->setCurrentText(QString::fromStdString(mitk::LongiTrack::ToString(QmitkLongiTrackPreferences::GetQuality())));
}

void QmitkLongiTrackPreferencePage::OnBrowseKeyFile()
{
  const auto file = QFileDialog::getOpenFileName(m_Control, tr("Private key file"), m_KeyFile->text());
  if (!file.isEmpty())
    m_KeyFile->setText(file);
}
