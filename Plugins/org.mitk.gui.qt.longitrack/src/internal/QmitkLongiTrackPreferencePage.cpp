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
#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackWorkerBackend.h>
#include <mitkPythonHelper.h>

#include <QmitkInfoCard.h>
#include <QmitkRun.h>

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QSysInfo>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>
#include <memory>
#include <optional>
#include <system_error>

namespace
{
  /** Never throws: the key field may hold a half-typed path. */
  bool HasPublicKey(const fs::path& keyFile)
  {
    if (keyFile.empty())
      return false;

    auto publicKeyFile = keyFile;
    publicKeyFile += ".pub";
    std::error_code error;
    return fs::exists(publicKeyFile, error);
  }
}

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
  m_CreateKeyButton = new QPushButton(tr("Create..."), backend);
  connect(m_CreateKeyButton, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnCreateKey);
  keyRow->addWidget(m_KeyFile);
  keyRow->addWidget(browse);
  keyRow->addWidget(m_CreateKeyButton);
  form->addRow(tr("Private key file"), keyRow);

  auto* handOverRow = new QHBoxLayout;
  m_CopyPublicKeyButton = new QPushButton(tr("Copy public key"), backend);
  connect(m_CopyPublicKeyButton, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnCopyPublicKey);
  m_ShowKeyFolderButton = new QPushButton(tr("Show in folder"), backend);
  connect(m_ShowKeyFolderButton, &QPushButton::clicked, this, &QmitkLongiTrackPreferencePage::OnShowKeyFolder);
  handOverRow->addWidget(m_CopyPublicKeyButton);
  handOverRow->addWidget(m_ShowKeyFolderButton);
  handOverRow->addStretch();
  form->addRow(QString(), handOverRow);
  connect(m_KeyFile, &QLineEdit::editingFinished, this, &QmitkLongiTrackPreferencePage::RefreshKeyButtons);

  m_ModelLocation = new QLineEdit(backend);
  m_ModelLocation->setPlaceholderText(tr("newest LongiTrack model"));
  form->addRow(tr("Model location"), m_ModelLocation);
  auto* modelHelp = new QLabel(tr("Empty: the newest model, or the one the server is set up with. Otherwise a folder "
    "on the backend's computer or a Hugging Face repository owner/name, optionally @version."), backend);
  modelHelp->setWordWrap(true);
  // A form row without a label item gets more height than its wrapped text needs; an empty label avoids the gap.
  form->addRow(new QLabel(backend), modelHelp);

  m_Quality = new QComboBox(backend);
  for (const auto quality : mitk::LongiTrack::GetQualities())
    m_Quality->addItem(QString::fromStdString(mitk::LongiTrack::ToString(quality)));
  form->addRow(tr("Default quality"), m_Quality);
  auto* qualityHelp = new QLabel(tr("Applies when the Workbench starts. The quality of the running session is set in "
    "the LongiTrack view."), backend);
  qualityHelp->setWordWrap(true);
  // A form row without a label item gets more height than its wrapped text needs; an empty label avoids the gap.
  form->addRow(new QLabel(backend), qualityHelp);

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
  m_WindowForm->addRow(tr("Initial window"), m_InitialWindow);

  m_WindowWidth = new QDoubleSpinBox(timepoints);
  m_WindowWidth->setRange(1.0, 10000.0);
  m_WindowWidth->setDecimals(0);
  m_WindowForm->addRow(tr("Width"), m_WindowWidth);

  m_WindowLevel = new QDoubleSpinBox(timepoints);
  m_WindowLevel->setRange(-10000.0, 10000.0);
  m_WindowLevel->setDecimals(0);
  m_WindowForm->addRow(tr("Level"), m_WindowLevel);
  auto* windowHelp = new QLabel(tr("Applies when an image becomes a timepoint, not to the images of an open case."),
    timepoints);
  windowHelp->setWordWrap(true);
  // A form row without a label item gets more height than its wrapped text needs; an empty label avoids the gap.
  m_WindowForm->addRow(new QLabel(timepoints), windowHelp);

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
  m_Quality->setCurrentText(QString::fromStdString(mitk::LongiTrack::ToString(QmitkLongiTrackPreferences::GetDefaultQuality())));
  m_AutoConnect->setChecked(preferences->GetBool(QmitkLongiTrackPreferences::AutoConnectKey, true));
  m_PlateGhostOpacity->setValue(static_cast<int>(std::lround(100.0 * QmitkLongiTrackPreferences::GetPlateGhostOpacity())));

  m_InitialWindow->setCurrentIndex(m_InitialWindow->findData(static_cast<int>(QmitkLongiTrackPreferences::GetInitialWindow())));
  this->OnInitialWindowSelected();
  this->RefreshState();

  // The text may not have changed while the files did.
  this->RefreshKeyButtons();
}

void QmitkLongiTrackPreferencePage::RefreshState()
{
  const bool installed = mitk::PythonHelper::VirtualEnvExists(mitk::LongiTrack::CLIENT_VENV_NAME);

  m_TestButton->setEnabled(installed);
  m_TestButton->setToolTip(installed
    ? tr("Connects with the settings above, without saving them: checks that the backend is a LongiTrack backend and "
         "accepts the key. Does not load the model.")
    : tr("Needs the LongiTrack client"));
  m_CreateKeyButton->setEnabled(installed);
  m_CreateKeyButton->setToolTip(installed
    ? tr("Creates a key for this workstation with the LongiTrack client and puts its private key file into the field. "
         "Send its public key to the backend's administrator.")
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

  this->ShowResult(result);
}

void QmitkLongiTrackPreferencePage::ShowResult(const QString& text)
{
  m_TestResult->setText(text);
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
  if (const auto setting = QmitkLongiTrackPreferences::GetWindow(window); setting.has_value())
  {
    m_WindowWidth->setValue(setting->Width);
    m_WindowLevel->setValue(setting->Level);
  }

  m_WindowWidth->setEnabled(InitialWindow::Custom == window);
  m_WindowLevel->setEnabled(InitialWindow::Custom == window);
  m_WindowForm->setRowVisible(m_WindowWidth, InitialWindow::AsLoaded != window);
  m_WindowForm->setRowVisible(m_WindowLevel, InitialWindow::AsLoaded != window);
}

void QmitkLongiTrackPreferencePage::OnBrowseKeyFile()
{
  const auto file = QFileDialog::getOpenFileName(m_Control, tr("Private key file"), m_KeyFile->text());
  if (!file.isEmpty())
  {
    m_KeyFile->setText(file);
    this->RefreshKeyButtons();
  }
}

QString QmitkLongiTrackPreferencePage::AskKeyName() const
{
  QDialog dialog(m_Control);
  dialog.setWindowTitle(tr("Create key"));
  auto* layout = new QVBoxLayout(&dialog);

  auto* label = new QLabel(tr("Name of the new key: letters, digits, dots, underscores and hyphens, starting and "
    "ending with a letter or digit, not ending in .pub, and no device name such as CON or NUL."), &dialog);
  label->setWordWrap(true);
  layout->addWidget(label);

  auto* name = new QLineEdit(QStringLiteral("mitk-") + QSysInfo::machineHostName(), &dialog);
  layout->addWidget(name);

  auto* problemCard = new QmitkInfoCard(&dialog);
  layout->addWidget(problemCard);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);

  auto* ok = buttons->button(QDialogButtonBox::Ok);
  const auto checkName = [&dialog, name, problemCard, ok]()
  {
    const auto problem = mitk::LongiTrack::GetRemoteIdentityNameProblem(name->text().toStdString());

    if (problem.has_value())
      problemCard->SetMessage(QString::fromStdString(*problem).toHtmlEscaped(), QmitkInfoCard::Severity::Warning);

    problemCard->setVisible(problem.has_value());
    ok->setEnabled(!problem.has_value());

    // A shown dialog keeps its size when the card appears, which would clip the card and the label.
    dialog.adjustSize();
  };
  connect(name, &QLineEdit::textChanged, &dialog, checkName);
  checkName();

  return QDialog::Accepted == dialog.exec() ? name->text() : QString();
}

void QmitkLongiTrackPreferencePage::OnCreateKey()
{
  const auto name = this->AskKeyName();
  if (name.isEmpty())
    return;

  const auto create = [this, name](bool replace)
  {
    const auto text = name.toStdString();
    return QmitkRunAsyncBlocking<mitk::LongiTrack::RemoteIdentity>(m_Control, tr("Create key"), tr("Creating the key..."),
      [text, replace]() { return mitk::LongiTrack::CreateRemoteIdentity(text, replace); });
  };

  QString result;

  try
  {
    std::optional<mitk::LongiTrack::RemoteIdentity> identity;
    bool replaced = false;

    try
    {
      identity = create(false);
    }
    catch (const mitk::LongiTrack::RemoteIdentityExistsException&)
    {
      // Looked up only here: a worker takes about a second to start, too long for every opening of the page.
      const auto folder = QmitkRunAsyncBlocking<fs::path>(m_Control, tr("Create key"), tr("Looking for the key..."),
        []() { return mitk::LongiTrack::GetRemoteIdentityFolder(); });

      // The tooling also counts a key as existing when only its public key is there.
      const auto existing = folder / fs::path(name.toStdU16String());
      std::error_code error;
      const bool usable = fs::is_regular_file(existing, error);

      QMessageBox question(QMessageBox::Question, tr("Create key"), usable
          ? tr("A key named %1 already exists.").arg(name)
          : tr("A key named %1 already exists, but its private key file is missing, so it cannot be used.").arg(name),
        QMessageBox::NoButton, m_Control);
      auto* use = usable ? question.addButton(tr("Use the existing key"), QMessageBox::AcceptRole) : nullptr;
      auto* replace = question.addButton(tr("Replace it"), QMessageBox::DestructiveRole);
      question.addButton(QMessageBox::Cancel);
      question.exec();

      if (nullptr != use && use == question.clickedButton())
      {
        m_KeyFile->setText(QString::fromStdU16String(existing.u16string()));
        this->RefreshKeyButtons();
        this->ShowResult(HasPublicKey(existing)
          ? tr("The field names the existing key. If the backend does not know it yet, send its public key to the "
               "backend's administrator (Copy public key). Never send the private key file.")
          : tr("The field names the existing key, but its public key file is missing, so it cannot be copied. A "
               "backend that already knows this key still accepts it. Otherwise press Create... again with the same "
               "name, choose Replace it, and send the new public key to the backend's administrator. Never send the "
               "private key file."));
        return;
      }

      if (replace != question.clickedButton())
        return;

      identity = create(true);
      replaced = true;
    }

    m_KeyFile->setText(QString::fromStdU16String(identity->PrivateKeyFile.u16string()));
    this->RefreshKeyButtons();

    result = tr("Created the key %1.\nFingerprint: sha256:%2\nSend the public key to the backend's administrator "
      "(Copy public key). Never send the private key file.")
      .arg(m_KeyFile->text(), QString::fromStdString(identity->Fingerprint));

    if (replaced)
    {
      result += tr("\nThe new public key has to be sent to the administrator again. The old key stays authorized on "
        "servers until an administrator removes it.");
    }
  }
  catch (const mitk::Exception& e)
  {
    result = QString::fromStdString(e.GetDescription());
  }
  catch (const std::exception& e)
  {
    result = QString::fromStdString(e.what());
  }

  this->ShowResult(result);
}

void QmitkLongiTrackPreferencePage::OnCopyPublicKey()
{
  auto publicKeyFile = fs::path(m_KeyFile->text().trimmed().toStdU16String());
  publicKeyFile += ".pub";

  try
  {
    QGuiApplication::clipboard()->setText(QString::fromStdString(mitk::LongiTrack::ReadPublicKey(publicKeyFile)));
    this->ShowResult(tr("The public key is on the clipboard. Send it to the backend's administrator."));
  }
  catch (const mitk::Exception& e)
  {
    this->ShowResult(QString::fromStdString(e.GetDescription()));
  }
}

void QmitkLongiTrackPreferencePage::OnShowKeyFolder() const
{
  const auto folder = fs::path(m_KeyFile->text().trimmed().toStdU16String()).parent_path();
  QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdU16String(folder.u16string())));
}

void QmitkLongiTrackPreferencePage::RefreshKeyButtons()
{
  // A half-typed path is normal here, so no check may throw.
  const auto keyFile = fs::path(m_KeyFile->text().trimmed().toStdU16String());
  const auto folder = keyFile.parent_path();

  std::error_code error;
  const bool hasPublicKey = HasPublicKey(keyFile);
  const bool hasFolder = !folder.empty() && fs::is_directory(folder, error);

  m_CopyPublicKeyButton->setEnabled(hasPublicKey);
  m_CopyPublicKeyButton->setToolTip(hasPublicKey
    ? tr("Copies the public key, the .pub file next to the key file, to the clipboard, to send it to the backend's "
         "administrator.")
    : tr("No .pub file lies next to the key file."));

  m_ShowKeyFolderButton->setEnabled(hasFolder);
  m_ShowKeyFolderButton->setToolTip(hasFolder
    ? tr("Opens the key file's folder in the file manager.")
    : tr("The key file's folder does not exist."));
}
