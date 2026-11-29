/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackPreferencePage.h"

#include "QmitkLongiTrackClientInstall.h"
#include "QmitkLongiTrackPreferences.h"

#include <mitkLongiTrackClient.h>
#include <mitkLongiTrackWorkerBackend.h>
#include <mitkPythonHelper.h>

#include <QmitkInfoCard.h>
#include <QmitkRun.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>
#include <memory>

QmitkLongiTrackPreferencePage::QmitkLongiTrackPreferencePage() = default;

QmitkLongiTrackPreferencePage::~QmitkLongiTrackPreferencePage() = default;

void QmitkLongiTrackPreferencePage::Init(berry::IWorkbench::Pointer)
{
}

void QmitkLongiTrackPreferencePage::CreateQtControl(QWidget* parent)
{
  m_Control = new QWidget(parent);
  auto* layout = new QVBoxLayout(m_Control);

  auto* backend = new QGroupBox(tr("Backend"), m_Control);
  auto* backendLayout = new QVBoxLayout(backend);
  auto* form = new QFormLayout;
  backendLayout->addLayout(form);

  m_Host = new QLineEdit(backend);
  m_Host->setPlaceholderText(tr("IP address or host name of the backend"));
  form->addRow(tr("Host"), m_Host);

  m_Port = new QSpinBox(backend);
  m_Port->setRange(1, 65535);
  form->addRow(tr("Port"), m_Port);

  auto* keyRow = new QHBoxLayout;
  m_KeyFile = new QLineEdit(backend);
  m_KeyFile->setToolTip(tr("The Ed25519 private key file the backend knows this workstation by"));
  auto* browse = new QPushButton(tr("Browse..."), backend);
  connect(browse, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnBrowseKeyFile);
  keyRow->addWidget(m_KeyFile);
  keyRow->addWidget(browse);
  form->addRow(tr("Private key file"), keyRow);

  m_ModelLocation = new QLineEdit(backend);
  m_ModelLocation->setPlaceholderText(tr("newest LongiTrack model"));
  m_ModelLocation->setToolTip(tr("Which model the backend loads. Empty: the newest LongiTrack model, or the one the server "
    "is set up with. Otherwise a folder on the backend's machine or a Hugging Face Hub repository (owner/name); add "
    "@version to pick a version, e.g. @1.1."));
  form->addRow(tr("Model location"), m_ModelLocation);

  m_Quality = new QComboBox(backend);
  for (const auto quality : mitk::LongiTrack::GetQualities())
    m_Quality->addItem(QString::fromStdString(mitk::LongiTrack::ToString(quality)));
  form->addRow(tr("Quality"), m_Quality);

  m_AutoConnect = new QCheckBox(tr("Connect when LongiTrack opens"), backend);
  m_AutoConnect->setToolTip(tr("Connects when the LongiTrack view opens, if a host is set. A failure shows in the view's backend status only."));
  form->addRow(QString(), m_AutoConnect);

  m_TestButton = new QPushButton(tr("Test connection"), backend);
  connect(m_TestButton, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnTestConnection);
  backendLayout->addWidget(m_TestButton, 0, Qt::AlignLeft);

  m_TestResult = new QLabel(backend);
  m_TestResult->setWordWrap(true);
  m_TestResult->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_TestResult->setVisible(false);
  backendLayout->addWidget(m_TestResult);

  auto* unencrypted = new QmitkInfoCard(backend);
  unencrypted->SetMessage(tr("The connection to the backend is authenticated but not encrypted. "
    "Use an SSH tunnel or a trusted network."), QmitkInfoCard::Severity::Warning);
  backendLayout->addWidget(unencrypted);

  layout->addWidget(backend);

  auto* timepoints = new QGroupBox(tr("New timepoints"), m_Control);
  m_WindowForm = new QFormLayout(timepoints);

  m_InitialWindow = new QComboBox(timepoints);
  m_InitialWindow->addItem(tr("MITK default (as loaded)"), static_cast<int>(QmitkLongiTrackPreferences::InitialWindow::AsLoaded));
  m_InitialWindow->addItem(tr("CT soft-tissue lesion (W 200, L 50)"),
    static_cast<int>(QmitkLongiTrackPreferences::InitialWindow::CTSoftTissueLesion));
  m_InitialWindow->addItem(tr("Custom"), static_cast<int>(QmitkLongiTrackPreferences::InitialWindow::Custom));
  m_InitialWindow->setToolTip(tr("The window an image gets when it becomes a timepoint of a new case or is appended. "
    "Opening a saved case does not apply it."));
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

  auto* maintenance = new QGroupBox(tr("Maintenance"), m_Control);
  auto* maintenanceLayout = new QHBoxLayout(maintenance);

  m_CheckForUpdatesButton = new QPushButton(tr("Check for updates"), maintenance);
  m_CheckForUpdatesButton->setToolTip(tr("Checks whether the installed LongiTrack client is the one this version of MITK "
    "uses, and updates it if not."));
  connect(m_CheckForUpdatesButton, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnCheckForUpdates);
  maintenanceLayout->addWidget(m_CheckForUpdatesButton);

  m_UninstallButton = new QPushButton(tr("Uninstall LongiTrack client"), maintenance);
  m_UninstallButton->setToolTip(tr("Removes the environment of the LongiTrack client."));
  connect(m_UninstallButton, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnUninstall);
  maintenanceLayout->addWidget(m_UninstallButton);
  maintenanceLayout->addStretch();

  layout->addWidget(maintenance);

  layout->addStretch();

  m_StatusLabel = new QLabel(m_Control);
  m_StatusLabel->setWordWrap(true);
  layout->addWidget(m_StatusLabel);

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
  this->RefreshState();
}

void QmitkLongiTrackPreferencePage::RefreshState()
{
  const bool installed = mitk::PythonHelper::VirtualEnvExists(mitk::LongiTrack::CLIENT_VENV_NAME);

  m_TestButton->setEnabled(installed);
  m_TestButton->setToolTip(installed
    ? tr("Connects with the settings above, without saving them: checks that the backend is a LongiTrack backend and "
         "accepts the key. Does not load the model.")
    : tr("Needs the LongiTrack client"));
  m_CheckForUpdatesButton->setEnabled(installed);
  m_UninstallButton->setEnabled(installed);

  m_StatusLabel->setText(installed
    ? tr("The LongiTrack client is installed.")
    : tr("The LongiTrack client is not installed. Install it from the LongiTrack view."));
}

void QmitkLongiTrackPreferencePage::OnTestConnection()
{
  const auto host = m_Host->text().trimmed();
  const auto port = m_Port->value();

  QString result;

  if (host.isEmpty())
  {
    result = tr("Enter the backend's host first.");
  }
  else
  {
    const mitk::LongiTrack::ConnectionSettings settings{ host.toStdString(), port,
      fs::path(m_KeyFile->text().trimmed().toStdU16String()) };

    // Cancel is the only way out when the endpoint accepts the connection but never answers.
    const auto backend = std::make_shared<mitk::LongiTrack::WorkerBackend>(mitk::LongiTrack::GetClientPython(),
      mitk::LongiTrack::GetClientCacheFolder(), settings);

    result = QmitkRunAsyncBlocking<QString>(m_Control, tr("Test connection"), tr("Connecting to the LongiTrack backend..."),
      [backend, host, port]()
      {
        try
        {
          backend->Connect({});
          backend->Close();
          return QString("Connected to %1:%2: a LongiTrack backend that accepted the key.").arg(host, QString::number(port));
        }
        catch (const mitk::Exception& e)
        {
          return QString::fromStdString(e.GetDescription());
        }
        catch (const std::exception& e)
        {
          return QString::fromStdString(e.what());
        }
      },
      [backend]() { backend->Cancel(); });
  }

  m_TestResult->setText(result);
  m_TestResult->setVisible(true);
}

void QmitkLongiTrackPreferencePage::OnCheckForUpdates()
{
  const auto status = QmitkRunAsyncBlocking<mitk::LongiTrack::ClientStatus>(m_Control, tr("LongiTrack client"),
    tr("Checking the LongiTrack client..."), []() { return mitk::LongiTrack::CheckClient(); });

  switch (status.State)
  {
    case mitk::LongiTrack::ClientState::Installed:
      QMessageBox::information(m_Control, tr("LongiTrack client"), tr("The LongiTrack client is the one this version of MITK uses."));
      break;
    case mitk::LongiTrack::ClientState::NotInstalled:
      QMessageBox::information(m_Control, tr("LongiTrack client"), tr("The LongiTrack client is not installed. Install it from the LongiTrack view."));
      break;
    default:
      QmitkLongiTrackClientInstall::Update(m_Control, status);
      break;
  }

  this->RefreshState();
}

void QmitkLongiTrackPreferencePage::OnUninstall()
{
  QmitkLongiTrackClientInstall::Uninstall(m_Control);
  this->RefreshState();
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
