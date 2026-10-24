/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackPreferencePage.h"

#include "QmitkLongiTrackPreferences.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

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

  m_AutoConnect = new QCheckBox(tr("Connect when LongiTrack opens"), m_Control);
  m_AutoConnect->setToolTip(tr("Connects when the LongiTrack view opens, if a host is set. A failure shows in the view's backend status only."));
  form->addRow(QString(), m_AutoConnect);

  m_TestButton = new QPushButton(tr("Test connection"), m_Control);
  m_TestButton->setEnabled(false);
  m_TestButton->setToolTip(tr("Not available yet: this build has no backend client"));
  layout->addWidget(m_TestButton, 0, Qt::AlignLeft);

  auto* note = new QLabel(tr("The connection to the backend is authenticated but not encrypted. "
    "Use an SSH tunnel or a trusted network."), m_Control);
  note->setWordWrap(true);
  layout->addWidget(note);

  auto* timepoints = new QGroupBox(tr("New timepoints"), m_Control);
  m_WindowForm = new QFormLayout(timepoints);

  m_InitialWindow = new QComboBox(timepoints);
  m_InitialWindow->addItem(tr("MITK default (as loaded)"), static_cast<int>(QmitkLongiTrackPreferences::InitialWindow::AsLoaded));
  m_InitialWindow->addItem(tr("CT soft-tissue lesion (W 200, L 50)"),
    static_cast<int>(QmitkLongiTrackPreferences::InitialWindow::CTSoftTissueLesion));
  m_InitialWindow->addItem(tr("Custom"), static_cast<int>(QmitkLongiTrackPreferences::InitialWindow::Custom));
  m_InitialWindow->setToolTip(tr("The window an image gets when it becomes a timepoint of a new case or is appended. "
    "Opening a saved case keeps its windows."));
  connect(m_InitialWindow, qOverload<int>(&QComboBox::currentIndexChanged), this, &QmitkLongiTrackPreferencePage::OnInitialWindowSelected);
  m_WindowForm->addRow(tr("Window"), m_InitialWindow);

  m_WindowWidth = new QDoubleSpinBox(timepoints);
  m_WindowWidth->setRange(1.0, 10000.0);
  m_WindowWidth->setDecimals(0);
  m_WindowForm->addRow(tr("Width"), m_WindowWidth);

  m_WindowLevel = new QDoubleSpinBox(timepoints);
  m_WindowLevel->setRange(-10000.0, 10000.0);
  m_WindowLevel->setDecimals(0);
  m_WindowForm->addRow(tr("Level"), m_WindowLevel);

  layout->addWidget(timepoints);

  auto* plate = new QGroupBox(tr("Decision plate"), m_Control);
  auto* plateForm = new QFormLayout(plate);
  m_PlateGhostOpacity = new QSpinBox(plate);
  m_PlateGhostOpacity->setRange(0, 100);
  m_PlateGhostOpacity->setSuffix(tr(" %"));
  m_PlateGhostOpacity->setToolTip(tr("Shift announces a Shift+click that sets the point, and a drag moves it, so the "
    "plate beside the point fades meanwhile and lets clicks through. 0 hides it."));
  plateForm->addRow(tr("Ghost opacity (Shift held, point dragged)"), m_PlateGhostOpacity);
  layout->addWidget(plate);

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
  preferences->PutBool(QmitkLongiTrackPreferences::AutoConnectKey, m_AutoConnect->isChecked());
  preferences->PutInt(QmitkLongiTrackPreferences::PlateGhostOpacityKey, m_PlateGhostOpacity->value());

  const auto window = static_cast<QmitkLongiTrackPreferences::InitialWindow>(m_InitialWindow->currentData().toInt());
  preferences->Put(QmitkLongiTrackPreferences::InitialWindowKey, QmitkLongiTrackPreferences::ToString(window));
  if (QmitkLongiTrackPreferences::InitialWindow::Custom == window)
  {
    preferences->PutDouble(QmitkLongiTrackPreferences::InitialWindowWidthKey, m_WindowWidth->value());
    preferences->PutDouble(QmitkLongiTrackPreferences::InitialWindowLevelKey, m_WindowLevel->value());
  }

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
  m_AutoConnect->setChecked(preferences->GetBool(QmitkLongiTrackPreferences::AutoConnectKey, true));
  m_PlateGhostOpacity->setValue(static_cast<int>(std::lround(100.0 * QmitkLongiTrackPreferences::GetPlateGhostOpacity())));

  m_InitialWindow->setCurrentIndex(m_InitialWindow->findData(static_cast<int>(QmitkLongiTrackPreferences::GetInitialWindow())));
  this->OnInitialWindowSelected();
}

void QmitkLongiTrackPreferencePage::OnInitialWindowSelected()
{
  using QmitkLongiTrackPreferences::InitialWindow;
  const auto window = static_cast<InitialWindow>(m_InitialWindow->currentData().toInt());

  // The fields show the window a choice sets; only Custom lets them be edited.
  const auto setting = InitialWindow::Custom == window
    ? QmitkLongiTrackPreferences::WindowSetting{
        QmitkLongiTrackPreferences::Get()->GetDouble(QmitkLongiTrackPreferences::InitialWindowWidthKey, QmitkLongiTrackPreferences::SoftTissueLesionWidth),
        QmitkLongiTrackPreferences::Get()->GetDouble(QmitkLongiTrackPreferences::InitialWindowLevelKey, QmitkLongiTrackPreferences::SoftTissueLesionLevel) }
    : QmitkLongiTrackPreferences::WindowSetting{ QmitkLongiTrackPreferences::SoftTissueLesionWidth, QmitkLongiTrackPreferences::SoftTissueLesionLevel };

  m_WindowWidth->setValue(setting.Width);
  m_WindowLevel->setValue(setting.Level);
  m_WindowWidth->setEnabled(InitialWindow::Custom == window);
  m_WindowLevel->setEnabled(InitialWindow::Custom == window);
  m_WindowForm->setRowVisible(m_WindowWidth, InitialWindow::AsLoaded != window);
  m_WindowForm->setRowVisible(m_WindowLevel, InitialWindow::AsLoaded != window);
}

void QmitkLongiTrackPreferencePage::OnBrowseKeyFile()
{
  const auto file = QFileDialog::getOpenFileName(m_Control, tr("Private key file"), m_KeyFile->text());
  if (!file.isEmpty())
    m_KeyFile->setText(file);
}
