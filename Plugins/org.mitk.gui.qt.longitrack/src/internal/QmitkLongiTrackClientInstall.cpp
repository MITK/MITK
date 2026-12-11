/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackClientInstall.h"

#include "QmitkLongiTrackActiveCase.h"
#include "mitkPluginActivator.h"

#include <mitkPythonHelper.h>
#include <mitkVirtualEnvUse.h>

#include <QmitkPipInstallDialog.h>
#include <QmitkRun.h>

#include <QCoreApplication>
#include <QMessageBox>

namespace
{
  const QString Title = "LongiTrack client";

  /** Tells the user why the environment cannot change now; false if it is in use. */
  bool EnsureNotInUse(QWidget* parent, const QString& action)
  {
    const auto use = mitk::GetVirtualEnvUse(mitk::LongiTrack::CLIENT_VENV_NAME);

    if (mitk::VirtualEnvUse::None == use)
      return true;

    const auto appName = QCoreApplication::applicationName().isEmpty() ? QString("the application") : QCoreApplication::applicationName();
    const auto howToFree = mitk::VirtualEnvUse::Worker == use
      ? QString("A LongiTrack client still runs. Try again once it has ended.")
      : QString("Modules of the LongiTrack client are loaded into %1. Restart %1 and try again.").arg(appName);

    QMessageBox::information(parent, Title,
      QString("<p>The LongiTrack client cannot be %1 while it is in use.</p><p>%2</p>").arg(action, howToFree));
    return false;
  }

  /** Ends LongiTrack's connection, whose client runs from the environment; false while a backend call runs. */
  bool Disconnect(QWidget* parent, const QString& action)
  {
    auto* activeCase = mitk::PluginActivator::GetActiveCase();

    if (nullptr == activeCase)
      return true;

    try
    {
      activeCase->Disconnect();
      return true;
    }
    catch (const mitk::LongiTrack::CaseBusyException&)
    {
      QMessageBox::information(parent, Title,
        QString("<p>The LongiTrack client cannot be %1 while a backend call runs.</p><p>Try again once it has ended.</p>").arg(action));
      return false;
    }
  }

  /** Disconnects and checks that nothing else uses the environment; false if it stays in use. */
  bool FreeEnvironment(QWidget* parent, const QString& action)
  {
    // Only a restart unloads the modules, so dropping the connection would not free the environment.
    if (mitk::VirtualEnvUse::LoadedModules == mitk::GetVirtualEnvUse(mitk::LongiTrack::CLIENT_VENV_NAME))
      return EnsureNotInUse(parent, action);

    return Disconnect(parent, action) && EnsureNotInUse(parent, action);
  }

  bool RemoveEnvironment(QWidget* parent)
  {
    const bool removed = QmitkRunAsyncBlocking<bool>(parent, Title, "Removing the environment of the LongiTrack client...",
      []() { return mitk::PythonHelper::RemoveVirtualEnv(mitk::LongiTrack::CLIENT_VENV_NAME); });

    if (!removed)
    {
      QMessageBox::critical(parent, Title,
        "Failed to remove the environment of the LongiTrack client. Make sure no process is using it and try again.");
    }

    return removed;
  }
}

bool QmitkLongiTrackClientInstall::Install(QWidget* parent)
{
  QmitkPipInstallDialog dialog(mitk::LongiTrack::BuildClientInstallSpec(), parent);
  return QDialog::Accepted == dialog.exec();
}

bool QmitkLongiTrackClientInstall::Update(QWidget* parent, const mitk::LongiTrack::ClientStatus& status)
{
  QMessageBox question(QMessageBox::Question, Title,
    "<p>The LongiTrack client is installed anew, from the versions this version of MITK uses. "
    "Its environment is removed first.</p><p>Update it now?</p>",
    QMessageBox::Yes | QMessageBox::No, parent);
  question.setDefaultButton(QMessageBox::Yes);
  question.setDetailedText(QString::fromStdString(status.Details));

  if (QMessageBox::Yes != question.exec())
    return false;

  if (!FreeEnvironment(parent, "updated"))
    return false;

  // pip keeps a package of the same version, and both packages carry the
  // same version for every revision; a fresh environment gets the pinned ones.
  if (mitk::PythonHelper::VirtualEnvExists(mitk::LongiTrack::CLIENT_VENV_NAME) && !RemoveEnvironment(parent))
    return false;

  return Install(parent);
}

bool QmitkLongiTrackClientInstall::Uninstall(QWidget* parent)
{
  const auto answer = QMessageBox::warning(parent, "Uninstall LongiTrack client",
    "Are you sure you want to remove the environment of the LongiTrack client? Without it, LongiTrack cannot connect "
    "to its backend.", QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

  if (QMessageBox::Yes != answer)
    return false;

  if (!FreeEnvironment(parent, "uninstalled") || !RemoveEnvironment(parent))
    return false;

  QMessageBox::information(parent, Title, "The LongiTrack client was uninstalled.");
  return true;
}

QString QmitkLongiTrackClientInstall::DescribeStatus(const mitk::LongiTrack::ClientStatus& status)
{
  switch (status.State)
  {
    case mitk::LongiTrack::ClientState::NotInstalled:
      return "The LongiTrack client is not installed. LongiTrack needs it to connect to its backend.";
    case mitk::LongiTrack::ClientState::Unusable:
      return "The LongiTrack client cannot be loaded. Update it to install it anew.";
    case mitk::LongiTrack::ClientState::Outdated:
      return "The installed LongiTrack client does not match this version of MITK. Update it.";
    default:
      return {};
  }
}
