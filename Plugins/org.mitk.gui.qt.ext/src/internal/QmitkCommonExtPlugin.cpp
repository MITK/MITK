/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkCommonExtPlugin.h"

#include <QtWidgetsExtRegisterClasses.h>

#include "QmitkAboutHandler.h"
#include "QmitkAppInstancesPreferencePage.h"
#include "QmitkCrashDumpsPreferencePage.h"
#include "QmitkReportsAndDiagnosticsPreferencePage.h"

#include "QmitkModuleView.h"

#include <mitkIDataStorageService.h>
#include <mitkSceneIO.h>
#include <mitkRenderingManager.h>
#include <mitkIOUtil.h>
#include <mitkCoreServices.h>
#include <mitkIPreferencesService.h>
#include <mitkIPreferences.h>
#include <mitkRecentData.h>
#include <mitkWorkbenchUtil.h>

#include <mitkBaseApplication.h>

#include <berryPlatformUI.h>
#include <berryPlatform.h>
#include <berryUIException.h>

#include <Poco/Util/OptionProcessor.h>

#include <QApplication>
#include <QProcess>
#include <QMainWindow>

#include <usModuleInitialization.h>

#ifdef MITK_HAS_CRASHHANDLING
#include "QmitkCrashReportService.h"

#include <usGetModuleContext.h>
#include <usModuleContext.h>
#endif

US_INITIALIZE_MODULE

namespace
{
  // Like opening files from the File menu, brings the display of the data
  // storage to the front, which the welcome screen might cover.
  void ShowDisplay(const mitk::IDataStorageService* dsService, const mitk::DataStorage* dataStorage)
  {
    const auto label = dsService->GetLabel(dataStorage);

    if (!label.has_value())
      return;

    const auto dsRef = dsService->GetDataStorageReference(*label);
    const auto window = berry::PlatformUI::GetWorkbench()->GetActiveWorkbenchWindow();

    if (!dsRef.has_value() || window.IsNull() || window->GetActivePage().IsNull())
      return;

    try
    {
      const mitk::DataStorageEditorInput::Pointer input(new mitk::DataStorageEditorInput(*dsRef));
      mitk::WorkbenchUtil::OpenEditor(window->GetActivePage(), input, true);
    }
    catch (const berry::PartInitException& e)
    {
      MITK_ERROR << "Cannot show the display: " << e.message().toStdString();
    }
  }
}

ctkPluginContext* QmitkCommonExtPlugin::_context = nullptr;

void QmitkCommonExtPlugin::start(ctkPluginContext* context)
{
  this->_context = context;

  QtWidgetsExtRegisterClasses();

  BERRY_REGISTER_EXTENSION_CLASS(QmitkAboutHandler, context)
  BERRY_REGISTER_EXTENSION_CLASS(QmitkAppInstancesPreferencePage, context)
  BERRY_REGISTER_EXTENSION_CLASS(QmitkReportsAndDiagnosticsPreferencePage, context)
  BERRY_REGISTER_EXTENSION_CLASS(QmitkCrashDumpsPreferencePage, context)

  BERRY_REGISTER_EXTENSION_CLASS(QmitkModuleView, context)

#ifdef MITK_HAS_CRASHHANDLING
  // Registered before any window advisor runs PostWindowOpen, so that the
  // next-start crash dialog already offers "File report...".
  m_CrashReportService = std::make_unique<QmitkCrashReportService>();
  m_CrashReportRegistration =
    us::GetModuleContext()->RegisterService<mitk::ICrashReportService>(m_CrashReportService.get());
#endif

  if (qApp->metaObject()->indexOfSignal("messageReceived(QByteArray)") > -1)
  {
    connect(qApp, SIGNAL(messageReceived(QByteArray)), this, SLOT(handleIPCMessage(QByteArray)));
  }

  // This is a potentially long running operation.
  loadDataFromDisk(berry::Platform::GetApplicationArgs(), true);
}

void QmitkCommonExtPlugin::stop(ctkPluginContext* context)
{
  Q_UNUSED(context)

#ifdef MITK_HAS_CRASHHANDLING
  if (m_CrashReportRegistration)
    m_CrashReportRegistration.Unregister();

  m_CrashReportRegistration = {};
  m_CrashReportService.reset();
#endif

  this->_context = nullptr;
}

ctkPluginContext* QmitkCommonExtPlugin::getContext()
{
  return _context;
}

void QmitkCommonExtPlugin::loadDataFromDisk(const QStringList &arguments, bool atStartup)
{
  if (!arguments.empty())
  {
    mitk::CoreServicePointer<mitk::IDataStorageService> dsService(mitk::CoreServices::GetDataStorageService());
    if (dsService)
    {
       mitk::DataStorage::Pointer dataStorage = dsService->GetDefaultDataStorage();

       // Unzipped scenes (.mitksceneindex) are left out since they can only be
       // loaded from the command line.
       QStringList recentData;

       int argumentsAdded = 0;
       for (int i = 0; i < arguments.size(); ++i)
       {
         if (mitk::WorkbenchUtil::IsSceneFile(arguments[i]))
         {
           mitk::SceneIO::Pointer sceneIO = mitk::SceneIO::New();

           bool clearDataStorageFirst(false);
           const auto nodeCount = dataStorage->GetAll()->Size();
           dataStorage = sceneIO->LoadScene( arguments[i].toLocal8Bit().constData(), dataStorage, clearDataStorageFirst );
           argumentsAdded++;

           // LoadScene only logs its errors, so a scene that adds no nodes failed.
           if (dataStorage->GetAll()->Size() > nodeCount)
             recentData.append(arguments[i]);
         }
         else if (arguments[i].right(15) == ".mitksceneindex")
         {
           mitk::SceneIO::Pointer sceneIO = mitk::SceneIO::New();

           bool clearDataStorageFirst(false);
           dataStorage = sceneIO->LoadSceneUnzipped(arguments[i].toLocal8Bit().constData(), dataStorage, clearDataStorageFirst);
           argumentsAdded++;
         }
         else
         {
           try
           {
             const std::string path(arguments[i].toStdString());
             auto addedNodes = mitk::IOUtil::Load(path, *dataStorage);

             // At startup the Data Manager does not exist yet and later orders the
             // nodes it finds by layer. Later loads are left to the Data Manager, as
             // with File > Open; with the Data Manager closed, they keep their default
             // layer.
             if (atStartup)
             {
               for (const auto& node : *addedNodes)
               {
                 node->SetIntProperty("layer", argumentsAdded);
               }
             }

             argumentsAdded++;
             recentData.append(arguments[i]);
           }
           catch(...)
           {
             MITK_WARN << "Failed to load command line argument: " << arguments[i].toStdString();
           }
         }
       } // end for each command line argument

       mitk::RecentData::Add(recentData);

       if (argumentsAdded > 0 && atStartup)
       {
         // calculate bounding geometry
         mitk::RenderingManager::GetInstance()->InitializeViews(dataStorage->ComputeBoundingGeometry3D());
       }
       else if (argumentsAdded > 0)
       {
         // At startup, the window opens later and keeps the display in front itself.
         ShowDisplay(dsService.Get(), dataStorage);
       }
    }
    else
    {
      MITK_ERROR << "IDataStorageService not available. Unable to load files.";
    }
  }
}

void QmitkCommonExtPlugin::startNewInstance(const QStringList &args, const QStringList& files)
{
  QStringList newArgs(args);
#ifdef Q_OS_UNIX
  newArgs << QString("--") + mitk::BaseApplication::ARG_NEWINSTANCE;
#else
  newArgs << QString("/") + mitk::BaseApplication::ARG_NEWINSTANCE;
#endif
  newArgs << files;
  QProcess::startDetached(qApp->applicationFilePath(), newArgs);
}

void QmitkCommonExtPlugin::handleIPCMessage(const QByteArray& msg)
{
  QDataStream ds(msg);
  QString msgType;
  ds >> msgType;

  // we only handle messages containing command line arguments
  if (msgType != "$cmdLineArgs") return;

  // activate the current workbench window
  berry::IWorkbenchWindow::Pointer window =
      berry::PlatformUI::GetWorkbench()->GetActiveWorkbenchWindow();

  QMainWindow* mainWindow =
   static_cast<QMainWindow*> (window->GetShell()->GetControl());

  mainWindow->setWindowState(mainWindow->windowState() & ~Qt::WindowMinimized);
  mainWindow->raise();
  mainWindow->activateWindow();

  // Get the preferences for the instantiation behavior
  auto* prefService = mitk::CoreServices::GetPreferencesService();
  auto* prefs = prefService->GetSystemPreferences()->Node("/General");
  bool newInstanceAlways = prefs->GetBool("newInstance.always", false);
  bool newInstanceScene = prefs->GetBool("newInstance.scene", true);

  QStringList args;
  ds >> args;

  QStringList fileArgs;
  QStringList sceneArgs;

  foreach (QString arg, args)
  {
    if (mitk::WorkbenchUtil::IsSceneFile(arg))
    {
      sceneArgs << arg;
    }
    else
    {
      fileArgs << arg;
    }
  }

  if (newInstanceAlways)
  {
    if (newInstanceScene)
    {
      startNewInstance(args, fileArgs);

      foreach(QString sceneFile, sceneArgs)
      {
        startNewInstance(args, QStringList(sceneFile));
      }
    }
    else
    {
      fileArgs.append(sceneArgs);
      startNewInstance(args, fileArgs);
    }
  }
  else
  {
    if (newInstanceScene)
    {
      loadDataFromDisk(fileArgs, false);

      foreach(QString sceneFile, sceneArgs)
      {
        startNewInstance(args, QStringList(sceneFile));
      }
    }
    else
    {
      // Scenes first, so that closing the current project keeps the other files.
      mitk::WorkbenchUtil::LoadFiles(sceneArgs, window);
      loadDataFromDisk(fileArgs, false);
    }
  }

}
