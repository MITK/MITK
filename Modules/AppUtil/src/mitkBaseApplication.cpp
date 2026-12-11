/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkBaseApplication.h>

#include <mitkCoreServices.h>
#include <mitkIPreferencesService.h>
#include <mitkIPreferences.h>
#include <mitkExceptionMacro.h>
#include <mitkLog.h>
#include "mitkProvisioningInfo.h"

#include <QmitkSafeApplication.h>
#include <QmitkSingleApplication.h>

#ifdef MITK_HAS_CRASHHANDLING
#include <mitkCrashDumpFacility.h>
#include <mitkCrashDumpSessionOptions.h>
#include <mitkVersion.h>

#include "mitkCrashDumpSessionOptionsRecord.h"

#include <QmitkUiFreezeWatchdog.h>

#include <chrono>
#endif

#include <Poco/Util/HelpFormatter.h>
#include <Poco/Util/OptionException.h>

#include <ctkPluginFramework.h>
#include <ctkPluginFramework_global.h>
#include <ctkPluginFrameworkLauncher.h>

#include <usModuleSettings.h>

#include <vtkLogger.h>
#include <vtkOpenGLRenderWindow.h>
#include <QVTKOpenGLNativeWidget.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QRunnable>
#include <QSplashScreen>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTime>

#include <cstdlib>
#include <exception>
#include <fstream>
#include <sstream>

#include <QMainWindow>
#include <QTimer>

namespace
{
  void outputImportantQtMessage(QtMsgType type, const QMessageLogContext&, const QString& msg)
  {
    auto message = msg.toStdString();

    switch (type)
    {
    case QtWarningMsg:
      MITK_WARN << message;
      break;

    case QtCriticalMsg:
      MITK_ERROR << message;
      break;

    case QtFatalMsg:
      MITK_ERROR << message;
      abort();

    default:
      break;
    }
  }

  void outputQtMessage(QtMsgType type, const QMessageLogContext& context, const QString& msg)
  {
    auto message = msg.toStdString();

    switch (type)
    {
      case QtDebugMsg:
        MITK_DEBUG << message;
        break;

      case QtInfoMsg:
        MITK_INFO << message;
        break;

      case QtWarningMsg:
        [[fallthrough]];

      case QtCriticalMsg:
        [[fallthrough]];

      case QtFatalMsg:
        outputImportantQtMessage(type, context, msg);
        break;

      default:
        MITK_INFO << message;
        break;
    }
  }

  void defineQtOptions(Poco::Util::OptionSet& options)
  {
    // Manage Qt options as array of pairs, consisting of argument name and argument value requirement.
    // Qt command-line options: https://doc.qt.io/qt-6/qguiapplication.html#supported-command-line-options

    std::array<std::pair<std::string, bool>, 13> qtOptions {{
      { "platform", true },
      { "platformpluginpath", true },
      { "platformtheme", true },
      { "plugin", true },
      { "qmljsdebugger", true },
      { "qwindowgeometry", true },
      { "qwindowicon", true },
      { "qwindowtitle", true },
      { "reverse", false },
      { "session", true },
      { "display", true },
      { "geometry", true },
      { "style", true }
    }};

    for (const auto& qtOption : qtOptions)
    {
      // Qt uses short name syntax (-arg), while Poco requires a full name (--arg) in addition.
      // Hence, set both to the same value. Always set description to "qt" for easy distinction
      // between regular arguments and Qt arguments.

      Poco::Util::Option option(qtOption.first, qtOption.first, "qt");

      if (qtOption.second)
        option.argument("<arg>"); // A short generic string as we don't care but Poco requires a non-empty string.

      options.addOption(option);
    }
  }

  Poco::Util::OptionSet excludeQtOptions(const Poco::Util::OptionSet& options)
  {
    Poco::Util::OptionSet remainingOptions;

    for (const auto& option : options)
    {
      if (option.description() != "qt") // All Qt options have "qt" as description (see above).
        remainingOptions.addOption(option);
    }

    return remainingOptions;
  }

  std::string ResolvePreferencesXMLFromCLIArg(const QString& arg, const char* kind)
  {
    if (arg.startsWith('@'))
    {
      const auto filePath = arg.mid(1).toStdString();
      if (filePath.empty())
        mitkThrow() << "Cannot open preferences " << kind << " file. \"@\" indicates file reference, but has no file path following.";

      std::ifstream file(filePath);

      if (!file.is_open())
        mitkThrow() << "Cannot open preferences " << kind << " file: \"" << filePath << "\".";

      std::ostringstream buffer;
      buffer << file.rdbuf();
      return buffer.str();
    }

    return arg.toStdString();
  }

  void ApplyPreferencesOverridesFromCLI(const QStringList& overrides, mitk::IPreferences* rootPrefs)
  {
    for (const auto& override : overrides)
      mitk::ApplyPreferencesOverrides(ResolvePreferencesXMLFromCLIArg(override, "override"), rootPrefs);
  }

  void ApplyPreferencesPatchesFromCLI(const QStringList& patches, mitk::IPreferences* rootPrefs)
  {
    for (const auto& patch : patches)
      mitk::ApplyPreferencesPatches(ResolvePreferencesXMLFromCLIArg(patch, "patch"), rootPrefs);

    rootPrefs->Flush();
  }

  /**
   * Appends the full paths of all keys below the given key that have no
   * sub-keys. An empty key stands for the root of the configuration.
   */
  void CollectLeafKeys(const Poco::Util::AbstractConfiguration& configuration, const std::string& key,
    Poco::Util::AbstractConfiguration::Keys& leafKeys)
  {
    Poco::Util::AbstractConfiguration::Keys subKeys;
    configuration.keys(key, subKeys);

    if (subKeys.empty())
    {
      if (!key.empty())
        leafKeys.push_back(key);

      return;
    }

    for (const auto& subKey : subKeys)
      CollectLeafKeys(configuration, key.empty() ? subKey : key + '.' + subKey, leafKeys);
  }

  QString CreateTemporaryStorageDir()
  {
    auto baseName = QCoreApplication::applicationName();

    if (baseName.isEmpty())
      baseName = "mitk_temp";

    QTemporaryDir storageDir(QDir::tempPath() + '/' + baseName + "-XXXXXX");
    storageDir.setAutoRemove(false);

    if (!storageDir.isValid())
      mitkThrow() << "Could not create a temporary storage directory for the new application instance.";

    return storageDir.path();
  }

  std::terminate_handler previousTerminateHandler = nullptr;

  // An exception that leaves a slot passes Qt frames, which on some platforms (macOS arm64) carry
  // no unwind information, so it terminates the process instead of reaching QmitkSafeNotify. The
  // log is then the only place besides a crash dump that tells what happened.
  [[noreturn]] void logUncaughtException()
  {
    if (const auto exception = std::current_exception(); nullptr != exception)
    {
      try
      {
        std::rethrow_exception(exception);
      }
      catch (const std::exception& e)
      {
        MITK_ERROR << "Terminating due to an uncaught exception: " << e.what();
      }
      catch (...)
      {
        MITK_ERROR << "Terminating due to an uncaught exception of unknown type.";
      }
    }
    else
    {
      // Also when a foreign exception, like an Objective-C NSException, escapes.
      MITK_ERROR << "Terminating without an active C++ exception.";
    }

    if (nullptr != previousTerminateHandler)
      previousTerminateHandler();

    std::abort();
  }
}

namespace mitk
{
  const QString BaseApplication::ARG_APPLICATION = "BlueBerry.application";
  const QString BaseApplication::ARG_CLEAN = "BlueBerry.clean";
  const QString BaseApplication::ARG_CONSOLELOG = "BlueBerry.consoleLog";
  const QString BaseApplication::ARG_DEBUG = "BlueBerry.debug";
  const QString BaseApplication::ARG_FORCE_PLUGIN_INSTALL = "BlueBerry.forcePlugins";
  const QString BaseApplication::ARG_HOME = "BlueBerry.home";
  const QString BaseApplication::ARG_NEWINSTANCE = "BlueBerry.newInstance";
  const QString BaseApplication::ARG_NO_LAZY_REGISTRY_CACHE_LOADING = "BlueBerry.noLazyRegistryCacheLoading";
  const QString BaseApplication::ARG_NO_REGISTRY_CACHE = "BlueBerry.noRegistryCache";
  const QString BaseApplication::ARG_PLUGIN_CACHE = "BlueBerry.plugin_cache_dir";
  const QString BaseApplication::ARG_PLUGIN_DIRS = "BlueBerry.plugin_dirs";
  const QString BaseApplication::ARG_PRELOAD_LIBRARY = "BlueBerry.preloadLibrary";
  const QString BaseApplication::ARG_PRODUCT = "BlueBerry.product";
  const QString BaseApplication::ARG_PROVISIONING = "BlueBerry.provisioning";
  const QString BaseApplication::ARG_REGISTRY_MULTI_LANGUAGE = "BlueBerry.registryMultiLanguage";
  const QString BaseApplication::ARG_SPLASH_IMAGE = "BlueBerry.splashscreen";
  const QString BaseApplication::ARG_STORAGE_DIR = "BlueBerry.storageDir";
  const QString BaseApplication::ARG_XARGS = "xargs";
  const QString BaseApplication::ARG_LOG_QT_MESSAGES = "Qt.logMessages";
  const QString BaseApplication::ARG_SEGMENTATION_LABELSET_PRESET = "Segmentation.labelSetPreset";
  const QString BaseApplication::ARG_FULL_SCREEN_MODE = "MITK.fullscreen";
  const QString BaseApplication::ARG_PREFERENCES_OVERRIDE = "MITK.preferences-override";
  const QString BaseApplication::ARG_PREFERENCES_PATCH = "MITK.preferences-patch";
  const QString BaseApplication::ARG_NO_CRASH_DUMPS = "MITK.no-crash-dumps";
  const QString BaseApplication::ARG_UI_WATCHDOG = "MITK.ui-watchdog";

  const QString BaseApplication::PROP_APPLICATION = "blueberry.application";
  const QString BaseApplication::PROP_FORCE_PLUGIN_INSTALL = BaseApplication::ARG_FORCE_PLUGIN_INSTALL;
  const QString BaseApplication::PROP_NEWINSTANCE = BaseApplication::ARG_NEWINSTANCE;
  const QString BaseApplication::PROP_NO_LAZY_REGISTRY_CACHE_LOADING = BaseApplication::ARG_NO_LAZY_REGISTRY_CACHE_LOADING;
  const QString BaseApplication::PROP_NO_REGISTRY_CACHE = BaseApplication::ARG_NO_REGISTRY_CACHE;
  const QString BaseApplication::PROP_PRODUCT = "blueberry.product";
  const QString BaseApplication::PROP_REGISTRY_MULTI_LANGUAGE = BaseApplication::ARG_REGISTRY_MULTI_LANGUAGE;

  class SplashCloserCallback : public QRunnable
  {
  public:
    SplashCloserCallback(QSplashScreen* splashscreen)
      : m_Splashscreen(splashscreen)
    {
    }

    void run() override
    {
      this->m_Splashscreen->close();
    }

  private:
    QSplashScreen *m_Splashscreen; // Owned by BaseApplication::Impl
  };

  struct BaseApplication::Impl
  {
    ctkProperties m_FWProps;

    QCoreApplication *m_QApp;

    int m_Argc;
    char **m_Argv;

#ifdef Q_OS_MACOS
    std::vector<char*> m_Argv_macOS;
#endif

    QString m_AppName;
    QString m_OrgaName;
    QString m_OrgaDomain;

    bool m_SingleMode;
    bool m_SafeMode;

    QSplashScreen *m_Splashscreen;
    SplashCloserCallback *m_SplashscreenClosingCallback;

#ifdef MITK_HAS_CRASHHANDLING
    QmitkUiFreezeWatchdog *m_UiWatchdog = nullptr;
    CrashDumpOptionOverrides m_CrashDumpOverrides;
#endif

    bool m_LogQtMessages;
    bool m_FullScreenMode;

    QStringList m_PreloadLibs;
    QString m_ProvFile;
    QStringList m_PreferencesOverrides;
    QStringList m_PreferencesPatches;

    Impl(int argc, char **argv)
      : m_QApp(nullptr),
        m_Argc(argc),
        m_Argv(argv),
#ifdef Q_OS_MACOS
        m_Argv_macOS(),
#endif
        m_SingleMode(false),
        m_SafeMode(true),
        m_Splashscreen(nullptr),
        m_SplashscreenClosingCallback(nullptr),
        m_LogQtMessages(false),
        m_FullScreenMode(false)
    {
#ifdef Q_OS_MACOS
      /* On macOS the process serial number is passed as an command line argument (-psn_<NUMBER>)
         in certain circumstances. This option causes a Poco exception. We remove it, if present. */

      m_Argv_macOS.reserve(argc + 1);

      const char psn[] = "-psn";

      for (int i = 0; i < argc; ++i)
      {
        if (0 == strncmp(argv[i], psn, sizeof(psn) - 1))
          continue;

        m_Argv_macOS.push_back(argv[i]);
      }

      m_Argv_macOS.push_back(nullptr);

      m_Argc = static_cast<decltype(m_Argc)>(m_Argv_macOS.size() - 1);
      m_Argv = m_Argv_macOS.data();
#endif
    }

    ~Impl()
    {
      delete m_SplashscreenClosingCallback;
      delete m_Splashscreen;
      delete m_QApp;
    }

    QVariant getProperty(const QString &property) const
    {
      auto iter = m_FWProps.find(property);

      return m_FWProps.end() != iter
        ? iter.value()
        : QVariant();
    }

    void handleBooleanOption(const std::string &name, const std::string &)
    {
      if (ARG_LOG_QT_MESSAGES.toStdString() == name)
      {
        m_LogQtMessages = true;
        return;
      }

      if (ARG_FULL_SCREEN_MODE.toStdString() == name)
      {
        m_FullScreenMode = true;
        return;
      }

      auto fwKey = QString::fromStdString(name);

      // Translate some keys to proper framework properties
      if (ARG_CONSOLELOG == fwKey)
        fwKey = ctkPluginFrameworkLauncher::PROP_CONSOLE_LOG;

      // For all other options we use the command line option name as the
      // framework property key.
      m_FWProps[fwKey] = true;
    }

    void handlePreloadLibraryOption(const std::string &, const std::string &value)
    {
      m_PreloadLibs.push_back(QString::fromStdString(value));
    }

    void handlePreferencesOverrideOption(const std::string &, const std::string &value)
    {
      m_PreferencesOverrides.push_back(QString::fromStdString(value));
    }

    void handlePreferencesPatchOption(const std::string &, const std::string &value)
    {
      m_PreferencesPatches.push_back(QString::fromStdString(value));
    }

    void handleClean(const std::string &, const std::string &)
    {
      m_FWProps[ctkPluginConstants::FRAMEWORK_STORAGE_CLEAN] = ctkPluginConstants::FRAMEWORK_STORAGE_CLEAN_ONFIRSTINIT;
    }

    void initializeCTKPluginFrameworkProperties(Poco::Util::LayeredConfiguration &configuration)
    {
      // Add all configuration key/value pairs as framework properties
      Poco::Util::LayeredConfiguration::Keys keys;
      CollectLeafKeys(configuration, "", keys);

      for (const auto& key : keys)
      {
        if (configuration.hasProperty(key))
        {
          // .ini and command line options overwrite already inserted keys
          auto qKey = QString::fromStdString(key);
          m_FWProps[qKey] = QString::fromStdString(configuration.getString(key));
        }
      }
    }

    void parseProvisioningFile(const QString &filePath)
    {
      // Skip parsing if the file path is empty
      if (filePath.isEmpty())
        return;

      auto consoleLog = this->getProperty(ctkPluginFrameworkLauncher::PROP_CONSOLE_LOG).toBool();

      // Read initial plugins from a provisioning file
      QFileInfo provFile(filePath);
      QStringList pluginsToStart;

      if (provFile.exists())
      {
        MITK_INFO(consoleLog) << "Using provisioning file: " << qPrintable(provFile.absoluteFilePath());
        ProvisioningInfo provInfo(provFile.absoluteFilePath());

        // It can still happen that the encoding is not compatible with the fromUtf8 function (i.e. when
        // manipulating the LANG variable). The QStringList in provInfo is empty then.
        if (provInfo.getPluginDirs().empty())
        {
          MITK_ERROR << "Cannot search for provisioning file, the retrieved directory list is empty.\n"
                     << "This can happen if there are some special non-ASCII characters in the install path.";
        }
        else
        {
          for(const auto& pluginPath : provInfo.getPluginDirs())
            ctkPluginFrameworkLauncher::addSearchPath(pluginPath);

          auto pluginUrlsToStart = provInfo.getPluginsToStart();

          for (const auto& url : std::as_const(pluginUrlsToStart))
            pluginsToStart.push_back(url.toString());
        }
      }
      else
      {
        MITK_INFO(consoleLog) << "Provisionig file does not exist.";
      }

      if (!pluginsToStart.isEmpty())
      {
        m_FWProps[ctkPluginFrameworkLauncher::PROP_PLUGINS] = pluginsToStart;

        // Use transient start with declared activation policy (this helps when the provisioning file
        // changes and some plug-ins should not be installed in the application any more).
        ctkPlugin::StartOptions startOptions(ctkPlugin::START_TRANSIENT | ctkPlugin::START_ACTIVATION_POLICY);
        m_FWProps[ctkPluginFrameworkLauncher::PROP_PLUGINS_START_OPTIONS] = static_cast<int>(startOptions);
      }
    }
  };

  BaseApplication::BaseApplication(int argc, char **argv)
    : Application(),
      d(new Impl(argc, argv))
  {
  }

  BaseApplication::~BaseApplication()
  {
    delete d;
  }

  void BaseApplication::printHelp(const std::string &, const std::string &)
  {
    const auto remainingOptions = excludeQtOptions(this->options());

    Poco::Util::HelpFormatter help(remainingOptions);
    help.setAutoIndent();
    help.setCommand(this->commandName());
    help.format(std::cout);

    exit(EXIT_OK);
  }

  void BaseApplication::setApplicationName(const QString &name)
  {
    if (nullptr != qApp)
      qApp->setApplicationName(name);

    d->m_AppName = name;
  }

  QString BaseApplication::getApplicationName() const
  {
    return nullptr != qApp
      ? qApp->applicationName()
      : d->m_AppName;
  }

  void BaseApplication::setOrganizationName(const QString &name)
  {
    if (nullptr != qApp)
      qApp->setOrganizationName(name);

    d->m_OrgaName = name;
  }

  QString BaseApplication::getOrganizationName() const
  {
    return nullptr != qApp
      ? qApp->organizationName()
      : d->m_OrgaName;
  }

  void BaseApplication::setOrganizationDomain(const QString &domain)
  {
    if (nullptr != qApp)
      qApp->setOrganizationDomain(domain);

    d->m_OrgaDomain = domain;
  }

  QString BaseApplication::getOrganizationDomain() const
  {
    return nullptr != qApp
      ? qApp->organizationDomain()
      : d->m_OrgaDomain;
  }

  void BaseApplication::setSingleMode(bool singleMode)
  {
    if (nullptr != qApp)
      return;

    d->m_SingleMode = singleMode;
  }

  bool BaseApplication::getSingleMode() const
  {
    return d->m_SingleMode;
  }

  void BaseApplication::setSafeMode(bool safeMode)
  {
    if (nullptr != qApp && nullptr == d->m_QApp)
      return;

    d->m_SafeMode = safeMode;

    nullptr == d->m_QApp && getSingleMode()
      ? static_cast<QmitkSingleApplication *>(d->m_QApp)->setSafeMode(safeMode)
      : static_cast<QmitkSafeApplication *>(d->m_QApp)->setSafeMode(safeMode);
  }

  bool BaseApplication::getSafeMode() const
  {
    return d->m_SafeMode;
  }

  void BaseApplication::setFullScreenMode(bool fullscreenMode)
  {
    if (nullptr != qApp)
      return;

    d->m_FullScreenMode = fullscreenMode;
  }

  bool BaseApplication::getFullScreenMode() const
  {
    return d->m_FullScreenMode;
  }

  void BaseApplication::setPreloadLibraries(const QStringList &libraryBaseNames)
  {
    d->m_PreloadLibs = libraryBaseNames;
  }

  QStringList BaseApplication::getPreloadLibraries() const
  {
    return d->m_PreloadLibs;
  }

  void BaseApplication::setProvisioningFilePath(const QString &filePath)
  {
    d->m_ProvFile = filePath;
  }

  QString BaseApplication::getProvisioningFilePath() const
  {
    auto provFilePath = d->m_ProvFile;

    // A null QString means look up a default provisioning file
    if (provFilePath.isNull() && nullptr != qApp)
    {
      QFileInfo appFilePath(QCoreApplication::applicationFilePath());
      QDir basePath(QCoreApplication::applicationDirPath());

      auto provFileName = appFilePath.baseName() + ".provisioning";

      QFileInfo provFile(basePath.absoluteFilePath(provFileName));

#ifdef Q_OS_MACOS
      /*
       * On macOS, if started from the build directory, the .provisioning file is located at:
       * <MITK-build/bin/MitkWorkbench.provisioning>
       * The executable path is:
       * <MITK-build/bin/MitkWorkbench.app/Contents/MacOS/MitkWorkbench>
       * In this case we have to cdUp threetimes.
       *
       * During packaging the MitkWorkbench.provisioning file is placed at the same
       * level like the executable. Nothing has to be done.
       */

      if (!provFile.exists())
      {
        basePath.cdUp();
        basePath.cdUp();
        basePath.cdUp();
        provFile.setFile(basePath.absoluteFilePath(provFileName));
      }
#endif

      if (provFile.exists())
      {
        provFilePath = provFile.absoluteFilePath();
      }
#ifdef CMAKE_INTDIR
      else
      {
        basePath.cdUp();
        provFile.setFile(basePath.absoluteFilePath(provFileName));

        if (provFile.exists())
          provFilePath = provFile.absoluteFilePath();
      }
#endif
    }

    return provFilePath;
  }

  void BaseApplication::initializeQt()
  {
    if (nullptr != qApp)
      return;

#ifdef Q_OS_LINUX
    const auto& argv = this->argv();

    if (std::find(argv.cbegin(), argv.cend(), "-platform") == argv.cend())
    {
      // If not set explicitly otherwise, prefer xcb as platform on Linux, as we had issues
      // with wayland in combination with VTK and GLEW. Note that the shell scripts for
      // executables in our installers also set the platform to xcb.
      if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb");
    }

    // qputenv("QTWEBENGINE_CHROMIUM_FLAGS", "--single-process"); // See T29332
#endif

#ifdef Q_OS_MACOS
    // macOS reports 72 logical DPI, so point-based font sizes render about
    // 25% smaller than on Windows and Linux (96 DPI). Pin the font DPI to 96
    // for a consistent cross-platform text size. Respect an explicit user
    // override. Qt also derives its high-DPI scale factor from QT_FONT_DPI
    // (QT_FONT_DPI / 72 on macOS), which would enlarge the whole UI; the
    // rounding policy set in getQApplication() prevents that.
    if (qEnvironmentVariableIsEmpty("QT_FONT_DPI"))
      qputenv("QT_FONT_DPI", "96");

    // Force the Fusion style on macOS. The native macOS style uses larger
    // toolbar icons and layout spacing and does not fully honor our style
    // sheet, so the Workbench looks inconsistent with Windows and Linux.
    // Fusion is built into Qt Widgets, so no style plugin has to be deployed.
    // A -style command-line argument still takes precedence.
    if (qEnvironmentVariableIsEmpty("QT_STYLE_OVERRIDE"))
      qputenv("QT_STYLE_OVERRIDE", "Fusion");
#endif

#ifdef Q_OS_WIN
    // Force the Windows Vista style. Qt's default windows11 style does not play
    // well with our UI (for example, it miscalculates spin box size hints,
    // QTBUG-124150, so the spin buttons occlude the value). windowsvista is
    // built into Qt Widgets, so no style plugin has to be deployed. A -style
    // command-line argument still takes precedence.
    if (qEnvironmentVariableIsEmpty("QT_STYLE_OVERRIDE"))
      qputenv("QT_STYLE_OVERRIDE", "windowsvista");
#endif

    // If parameters have been set before, we have to store them to hand them
    // through to the application
    auto appName = this->getApplicationName();
    auto orgName = this->getOrganizationName();
    auto orgDomain = this->getOrganizationDomain();

    // Create a QCoreApplication instance
    this->getQApplication();

    // Provide parameters to QCoreApplication
    this->setApplicationName(appName);
    this->setOrganizationName(orgName);
    this->setOrganizationDomain(orgDomain);

    qInstallMessageHandler(!d->m_LogQtMessages
      ? outputImportantQtMessage
      : outputQtMessage);
  }

  void BaseApplication::initialize(Poco::Util::Application &self)
  {
    // 1. Call the super-class method
    Poco::Util::Application::initialize(self);

    // 2. Initialize the Qt framework (by creating a QCoreApplication)
    this->initializeQt();

    // 3. Load the "default" configuration, which involves parsing
    //    an optional <executable-name>.ini file and parsing any
    //    command line arguments
    this->loadConfiguration();

    // 4. Add configuration data from the command line and the
    //    optional <executable-name>.ini file as CTK plugin
    //    framework properties.
    d->initializeCTKPluginFrameworkProperties(this->config());

    // 5. Initialize splash screen if an image path is provided
    //    in the .ini file
    this->initializeSplashScreen(qApp);

    // 6. Set the custom CTK Plugin Framework storage directory
    QString storageDir = this->getCTKFrameworkStorageDir();

    if (!storageDir.isEmpty())
    {
      d->m_FWProps[ctkPluginConstants::FRAMEWORK_STORAGE] = storageDir;

      if (!(storageDir.endsWith('/') || storageDir.endsWith('\\')))
        storageDir.append('/');

      // Initialize core service preferences at the exact same location as their predecessor BlueBerry preferences
      mitk::CoreServicePointer preferencesService(mitk::CoreServices::GetPreferencesService());
      preferencesService->InitializeStorage(storageDir.toStdString() + "data/3/prefs.xml");

      if (!d->m_PreferencesPatches.isEmpty())
        ApplyPreferencesPatchesFromCLI(d->m_PreferencesPatches, preferencesService->GetSystemPreferences());

      if (!d->m_PreferencesOverrides.isEmpty())
        ApplyPreferencesOverridesFromCLI(d->m_PreferencesOverrides, preferencesService->GetSystemPreferences());
    }
    else
    {
      if (!d->m_PreferencesPatches.isEmpty())
        MITK_WARN << "Preferences patches were supplied but could not be applied because the storage directory was not initialized (e.g. another instance is already running).";

      if (!d->m_PreferencesOverrides.isEmpty())
        MITK_WARN << "Preferences overrides were supplied but could not be applied because the storage directory was not initialized (e.g. another instance is already running).";
    }

    // 7. Set the library search paths and the pre-load library property
    this->initializeLibraryPaths();

    auto preloadLibs = this->getPreloadLibraries();

    if (!preloadLibs.isEmpty())
      d->m_FWProps[ctkPluginConstants::FRAMEWORK_PRELOAD_LIBRARIES] = preloadLibs;

    // 8. Initialize the CppMicroServices library.
    //    The initializeCppMicroServices() method reuses the
    //    FRAMEWORK_STORAGE property, so we call it after the
    //    getCTKFrameworkStorageDir method.
    this->initializeCppMicroServices();

    // 9. Parse the (optional) provisioning file and set the
    //     correct framework properties.
    d->parseProvisioningFile(this->getProvisioningFilePath());

    // 10. Never unload plug-in libraries. Static data of a plug-in can outlive
    //     its library, most notably Qt's registry of static plugins: Qt Print
    //     Support is registered once per plug-in that indirectly depends on it
    //     and the registry keeps referencing the freed meta data.
    d->m_FWProps[ctkPluginConstants::FRAMEWORK_PLUGIN_LOAD_HINTS] =
      QVariant::fromValue<QLibrary::LoadHints>(QLibrary::PreventUnloadHint);

    // 11. Set the CTK Plugin Framework properties
    ctkPluginFrameworkLauncher::setFrameworkProperties(d->m_FWProps);
  }

  void BaseApplication::uninitialize()
  {
#ifdef MITK_HAS_CRASHHANDLING
    // The UI thread stopped beating when the event loop ended, so from here on
    // the monitor would read an ordinary teardown as a freeze. Retire it before
    // the framework shutdown below, which on its own may take ten seconds.
    delete d->m_UiWatchdog;
    d->m_UiWatchdog = nullptr;
#endif

    auto pfw = this->getFramework();

    if (pfw)
    {
      pfw->stop();
      // Wait for up to 10 seconds for the CTK plugin framework to stop
      pfw->waitForStop(10000);
    }

    Poco::Util::Application::uninitialize();

#ifdef MITK_HAS_CRASHHANDLING
    CrashDumpFacility::Shutdown();
#endif
  }

  int BaseApplication::getArgc() const
  {
    return d->m_Argc;
  }

  char **BaseApplication::getArgv() const
  {
    return d->m_Argv;
  }

  QString BaseApplication::getCTKFrameworkStorageDir() const
  {
    // If an instance is already running, this call does not return unless a new
    // instance was forced with the BlueBerry.newInstance command line argument:
    // the command line arguments are sent to the running instance instead.
    const bool isAdditionalInstance = this->getSingleMode() && handleNewAppInstance(
      static_cast<QtSingleApplication *>(d->m_QApp), d->m_Argc, d->m_Argv, ARG_NEWINSTANCE);

    auto storageDir = this->getProperty(ctkPluginConstants::FRAMEWORK_STORAGE).toString();

    if (!storageDir.isEmpty())
    {
      storageDir = QDir(storageDir).absolutePath();
    }
    else if (isAdditionalInstance)
    {
      // The default storage directory is in use by the running instance.
      MITK_WARN << "Forcing new application instance. The application data will be written to a temporary directory.";
      storageDir = CreateTemporaryStorageDir();
    }
    else
    {
      // This is a new instance and no other instance is already running. We specify the
      // storage directory here (this is the same code as in berryInternalPlatform.cpp)
      // so that we can re-use the location for the persistent data location of the
      // the CppMicroServices library.

      // Append a hash value of the absolute path of the executable to the data location.
      // This allows to start the same application from different build or install trees.
      storageDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/" +
                   this->getOrganizationName() + "/" + this->getApplicationName() + '_';
      storageDir += QString::number(qHash(QCoreApplication::applicationDirPath()));
    }

    // Sub-paths are appended to the directory without a separator.
    if (!storageDir.endsWith('/'))
      storageDir += '/';

    return storageDir;
  }

  void BaseApplication::initializeCppMicroServices()
  {
    auto storageDir = this->getProperty(ctkPluginConstants::FRAMEWORK_STORAGE).toString();

    if (!storageDir.isEmpty())
      us::ModuleSettings::SetStoragePath((storageDir + "us" + QDir::separator()).toStdString());
  }

  QCoreApplication *BaseApplication::getQApplication() const
  {
    if (nullptr == qApp)
    {
      vtkLogger::SetStderrVerbosity(vtkLogger::VERBOSITY_WARNING);

      vtkOpenGLRenderWindow::SetGlobalMaximumNumberOfMultiSamples(0);

      auto defaultFormat = QVTKOpenGLNativeWidget::defaultFormat();
      defaultFormat.setSamples(0);
      QSurfaceFormat::setDefaultFormat(defaultFormat);

#ifdef Q_OS_MACOS
      QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);

      // Round the scale factor of 96 / 72 that results from QT_FONT_DPI (see
      // initializeQt()) down to 1. The UI keeps its native size and Qt applies
      // the remainder to the font DPI only. Retina scaling is done by macOS
      // itself and is not affected.
      QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::Floor);
#else
      QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif

      QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);

      d->m_QApp = this->getSingleMode()
        ? static_cast<QCoreApplication*>(new QmitkSingleApplication(d->m_Argc, d->m_Argv, this->getSafeMode()))
        : static_cast<QCoreApplication*>(new QmitkSafeApplication(d->m_Argc, d->m_Argv, this->getSafeMode()));

#ifdef MITK_HAS_CRASHHANDLING
      // UI-freeze watchdog. Options are already parsed at this point. It is
      // created here rather than once preferences exist, which is why its
      // persistent setting lives in the crash-dump settings file.
      const auto watchdogArgValue =
        QString::fromStdString(this->config().getString(ARG_UI_WATCHDOG.toStdString(), ""));

      if (!watchdogArgValue.isEmpty())
        d->m_CrashDumpOverrides.WatchdogFlagSeconds = watchdogArgValue.toInt();

      if (!qEnvironmentVariableIsEmpty("MITK_UI_WATCHDOG"))
        d->m_CrashDumpOverrides.WatchdogEnvironmentSeconds = qEnvironmentVariable("MITK_UI_WATCHDOG").toInt();

      const auto crashDumpOptions =
        ResolveCrashDumpSessionOptions(d->m_CrashDumpOverrides, CrashDumpFacility::GetSettings());
      RecordCrashDumpSessionOptions(crashDumpOptions);

      const auto watchdogSeconds = crashDumpOptions.WatchdogTimeoutSeconds;

      if (watchdogSeconds > 0)
      {
        if (CrashDumpFacility::IsActive())
        {
          const char* watchdogSource = "crash-dump settings";
          if (CrashDumpOptionSource::CommandLine == crashDumpOptions.WatchdogSource)
            watchdogSource = "--MITK.ui-watchdog";
          else if (CrashDumpOptionSource::EnvironmentVariable == crashDumpOptions.WatchdogSource)
            watchdogSource = "MITK_UI_WATCHDOG";

          // An armed watchdog is otherwise silent until it fires, which makes
          // "did it even arm?" unanswerable from a session's output.
          MITK_INFO << "UI-freeze watchdog armed with a timeout of " << watchdogSeconds
                    << " s (from " << watchdogSource << ").";

          // Parented to the application: it lives for the session and its
          // QTimer runs on the UI thread once the event loop starts.
          d->m_UiWatchdog = new QmitkUiFreezeWatchdog(std::chrono::seconds(watchdogSeconds), d->m_QApp);
        }
        else if (crashDumpOptions.Arm || CrashDumpOptionSource::Settings != crashDumpOptions.WatchdogSource)
        {
          // Not worth a warning when the settings disable crash dumps and the
          // watchdog alike merely stays configured.
          MITK_WARN << "UI-freeze watchdog not armed: the crash-dump facility is inactive, "
                       "so a freeze could not be captured anyway.";
        }
      }
#endif
    }

    return qApp;
  }

  void BaseApplication::initializeLibraryPaths()
  {
    QStringList suffixes;
    suffixes << "plugins";

#ifdef Q_OS_WINDOWS
    suffixes << "bin/plugins";
  #ifdef CMAKE_INTDIR
    suffixes << "bin/" CMAKE_INTDIR "/plugins";
  #endif
#else
    suffixes << "lib/plugins";
  #ifdef CMAKE_INTDIR
    suffixes << "lib/" CMAKE_INTDIR "/plugins";
  #endif
#endif

#ifdef Q_OS_MACOS
    suffixes << "../../plugins";
#endif

    // We add a couple of standard library search paths for plug-ins
    QDir appDir(QCoreApplication::applicationDirPath());

    // Walk one directory up and add bin and lib sub-dirs; this might be redundant
    appDir.cdUp();

    for (const auto& suffix : std::as_const(suffixes))
      ctkPluginFrameworkLauncher::addSearchPath(appDir.absoluteFilePath(suffix));
  }

  int BaseApplication::main(const std::vector<std::string> &args)
  {
    // Start the plugin framework and all installed plug-ins according to their auto-start setting
    QStringList arguments;

    for (auto const &arg : args)
      arguments.push_back(QString::fromStdString(arg));

    if (nullptr != d->m_Splashscreen)
    {
      // A splash screen is displayed. Create the closing callback.
      d->m_SplashscreenClosingCallback = new SplashCloserCallback(d->m_Splashscreen);
    }

    return ctkPluginFrameworkLauncher::run(d->m_SplashscreenClosingCallback, QVariant::fromValue(arguments)).toInt();
  }

  void BaseApplication::defineOptions(Poco::Util::OptionSet &options)
  {
    Poco::Util::Option helpOption("help", "h", "print this help text");
    helpOption.callback(Poco::Util::OptionCallback<BaseApplication>(this, &BaseApplication::printHelp));
    options.addOption(helpOption);

    Poco::Util::Option newInstanceOption(ARG_NEWINSTANCE.toStdString(), "", "forces a new instance of this application");
    newInstanceOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(newInstanceOption);

    Poco::Util::Option cleanOption(ARG_CLEAN.toStdString(), "", "cleans the plugin cache");
    cleanOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleClean));
    options.addOption(cleanOption);

    Poco::Util::Option productOption(ARG_PRODUCT.toStdString(), "", "the id of the product to be launched");
    productOption.argument("<id>").binding(PROP_PRODUCT.toStdString());
    options.addOption(productOption);

    Poco::Util::Option appOption(ARG_APPLICATION.toStdString(), "", "the id of the application extension to be executed");
    appOption.argument("<id>").binding(PROP_APPLICATION.toStdString());
    options.addOption(appOption);

    Poco::Util::Option provOption(ARG_PROVISIONING.toStdString(), "", "the location of a provisioning file");
    provOption.argument("<prov file>").binding(ARG_PROVISIONING.toStdString());
    options.addOption(provOption);

    Poco::Util::Option storageDirOption(ARG_STORAGE_DIR.toStdString(), "", "the location for storing persistent application data");
    storageDirOption.argument("<dir>").binding(ctkPluginConstants::FRAMEWORK_STORAGE.toStdString());
    options.addOption(storageDirOption);

    Poco::Util::Option consoleLogOption(ARG_CONSOLELOG.toStdString(), "", "log messages to the console");
    consoleLogOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(consoleLogOption);

    Poco::Util::Option debugOption(ARG_DEBUG.toStdString(), "", "enable debug mode");
    debugOption.argument("<options file>", false).binding(ctkPluginFrameworkLauncher::PROP_DEBUG.toStdString());
    options.addOption(debugOption);

    Poco::Util::Option forcePluginOption(ARG_FORCE_PLUGIN_INSTALL.toStdString(), "", "force installing plug-ins with same symbolic name");
    forcePluginOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(forcePluginOption);

    Poco::Util::Option preloadLibsOption(ARG_PRELOAD_LIBRARY.toStdString(), "", "preload a library");
    preloadLibsOption.argument("<library>")
      .repeatable(true)
      .callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handlePreloadLibraryOption));
    options.addOption(preloadLibsOption);

    Poco::Util::Option noRegistryCacheOption(ARG_NO_REGISTRY_CACHE.toStdString(), "", "do not use a cache for the registry");
    noRegistryCacheOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(noRegistryCacheOption);

    Poco::Util::Option noLazyRegistryCacheLoadingOption(ARG_NO_LAZY_REGISTRY_CACHE_LOADING.toStdString(), "", "do not use lazy cache loading for the registry");
    noLazyRegistryCacheLoadingOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(noLazyRegistryCacheLoadingOption);

    Poco::Util::Option registryMultiLanguageOption(ARG_REGISTRY_MULTI_LANGUAGE.toStdString(), "", "enable multi-language support for the registry");
    registryMultiLanguageOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(registryMultiLanguageOption);

    Poco::Util::Option splashScreenOption(ARG_SPLASH_IMAGE.toStdString(), "", "optional picture to use as a splash screen");
    splashScreenOption.argument("<filename>").binding(ARG_SPLASH_IMAGE.toStdString());
    options.addOption(splashScreenOption);

    Poco::Util::Option xargsOption(ARG_XARGS.toStdString(), "", "Extended argument list");
    xargsOption.argument("<args>").binding(ARG_XARGS.toStdString());
    options.addOption(xargsOption);

    Poco::Util::Option logQtMessagesOption(ARG_LOG_QT_MESSAGES.toStdString(), "", "log Qt messages");
    logQtMessagesOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(logQtMessagesOption);

    Poco::Util::Option labelSetPresetOption(ARG_SEGMENTATION_LABELSET_PRESET.toStdString(), "", "use this label set preset for new segmentations");
    labelSetPresetOption.argument("<filename>").binding(ARG_SEGMENTATION_LABELSET_PRESET.toStdString());
    options.addOption(labelSetPresetOption);

    Poco::Util::Option fullscreenOption(ARG_FULL_SCREEN_MODE.toStdString(), "", "use this flag to start the application in full screen mode w/o window frame");
    fullscreenOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(fullscreenOption);

    Poco::Util::Option preferencesOverrideOption(ARG_PREFERENCES_OVERRIDE.toStdString(), "",
      "temporarily override preferences for this session; use @<file> to read XML content from a file;"
      "nodes referenced in the XML must already exist (use --MITK.preferences-patch to create them first)");
    preferencesOverrideOption.argument("<xml-or-@file>")
      .repeatable(true)
      .callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handlePreferencesOverrideOption));
    options.addOption(preferencesOverrideOption);

    Poco::Util::Option preferencesPatchOption(ARG_PREFERENCES_PATCH.toStdString(), "",
      "permanently patch preferences before this session starts; use @<file> to read XML content from a file");
    preferencesPatchOption.argument("<xml-or-@file>")
      .repeatable(true)
      .callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handlePreferencesPatchOption));
    options.addOption(preferencesPatchOption);

    Poco::Util::Option noCrashDumpsOption(ARG_NO_CRASH_DUMPS.toStdString(), "",
      "disable the crash-dump facility for this session");
    noCrashDumpsOption.callback(Poco::Util::OptionCallback<Impl>(d, &Impl::handleBooleanOption));
    options.addOption(noCrashDumpsOption);

    // Registered unconditionally, like the option above: a build without crash
    // handling ignores it rather than refusing to start on an unknown option.
    Poco::Util::Option uiWatchdogOption(ARG_UI_WATCHDOG.toStdString(), "",
      "enable the UI-freeze watchdog with the given timeout in seconds (opt-in)");
    uiWatchdogOption.argument("<seconds>").binding(ARG_UI_WATCHDOG.toStdString());
    options.addOption(uiWatchdogOption);

    // Make Poco aware of QGuiApplication command-line options, even though they are only parsed by
    // Qt. Otherwise, Poco would throw exceptions for unknown options.
    defineQtOptions(options);

    Poco::Util::Application::defineOptions(options);
  }

  QSharedPointer<ctkPluginFramework> BaseApplication::getFramework() const
  {
    return ctkPluginFrameworkLauncher::getPluginFramework();
  }

  ctkPluginContext *BaseApplication::getFrameworkContext() const
  {
    auto framework = getFramework();

    return framework
      ? framework->getPluginContext()
      : nullptr;
  }

  void BaseApplication::initializeSplashScreen(QCoreApplication * application) const
  {
    auto pixmapFileNameProp = d->getProperty(ARG_SPLASH_IMAGE);

    if (!pixmapFileNameProp.isNull())
    {
      auto pixmapFileName = pixmapFileNameProp.toString();
      QFileInfo checkFile(pixmapFileName);

      if (checkFile.exists() && checkFile.isFile())
      {
        QPixmap pixmap(checkFile.absoluteFilePath());

        d->m_Splashscreen = new QSplashScreen(pixmap, Qt::WindowStaysOnTopHint);
        d->m_Splashscreen->show();

        application->processEvents();
      }
    }
  }

  QHash<QString, QVariant> BaseApplication::getFrameworkProperties() const
  {
    return d->m_FWProps;
  }

#ifdef MITK_HAS_CRASHHANDLING
  namespace
  {
    bool hasNoCrashDumpsFlag(int argc, char** argv)
    {
      // Poco parses options later, during init(); the raw argv is all that
      // is available this early. Consequently, an application .ini file
      // cannot disable the facility.
      const auto flag = "--" + BaseApplication::ARG_NO_CRASH_DUMPS;

      for (int i = 1; i < argc; ++i)
      {
        if (flag == QLatin1String(argv[i]))
          return true;
      }

      return false;
    }

    void initializeCrashDumpFacility(const QString& organizationName, const QString& applicationName, bool arm)
    {
      if (organizationName.isEmpty() || applicationName.isEmpty())
      {
        MITK_WARN << "Crash-dump facility not armed: organization and application name must be set.";
        return;
      }

      const auto dataLocation = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);

      if (dataLocation.isEmpty())
      {
        MITK_WARN << "Crash-dump facility not armed: no writable generic data location.";
        return;
      }

      // Follows the getCTKFrameworkStorageDir() convention, minus its
      // per-install hash: the hash needs QCoreApplication, which must not
      // exist yet - arming before Qt is what covers startup crashes.
      const auto databaseDirectory = dataLocation + "/" + organizationName + "/" + applicationName + "/CrashDumps";

      CrashDumpFacility::Config config;
      config.DatabaseDirectory = std::filesystem::path(databaseDirectory.toStdWString());
      config.ApplicationName = applicationName.toStdString();
      config.ApplicationVersion = MITK_REVISION_DESC;

      if (config.ApplicationVersion.empty())
        config.ApplicationVersion = MITK_VERSION_STRING;

      // Initialized even when disabled for this session, so that the dumps
      // already on disk stay manageable.
      config.Arm = arm;

      CrashDumpFacility::Initialize(config);
    }
  }
#endif

  int BaseApplication::run()
  {
    previousTerminateHandler = std::set_terminate(logUncaughtException);

#ifdef MITK_HAS_CRASHHANDLING
    d->m_CrashDumpOverrides.NoCrashDumpsFlag = hasNoCrashDumpsFlag(d->m_Argc, d->m_Argv);
    d->m_CrashDumpOverrides.NoCrashDumpsEnvironment = qEnvironmentVariableIsSet("MITK_NO_CRASH_DUMPS");

    initializeCrashDumpFacility(this->getOrganizationName(), this->getApplicationName(),
      !d->m_CrashDumpOverrides.NoCrashDumpsFlag && !d->m_CrashDumpOverrides.NoCrashDumpsEnvironment);

    RecordCrashDumpSessionOptions(
      ResolveCrashDumpSessionOptions(d->m_CrashDumpOverrides, CrashDumpFacility::GetSettings()));
#endif

    try
    {
      this->setUnixOptions(true);
      this->init(d->m_Argc, d->m_Argv);
    }
    catch (const Poco::Util::OptionException& e)
    {
      MITK_ERROR << e.name() << ": " << e.message();
      return EXIT_FAILURE;
    }
    catch (const mitk::Exception& e)
    {
      MITK_ERROR << e.GetDescription();
      return EXIT_FAILURE;
    }

    return Application::run();
  }

  void BaseApplication::setProperty(const QString &property, const QVariant &value)
  {
    d->m_FWProps[property] = value;
  }

  QVariant BaseApplication::getProperty(const QString &property) const
  {
    return d->getProperty(property);
  }

  void BaseApplication::installTranslator(QTranslator* translator)
  {
    this->getQApplication()->installTranslator(translator);
  }

  bool BaseApplication::isRunning()
  {
    auto app = dynamic_cast<QtSingleApplication*>(this->getQApplication());

    if (nullptr != app)
      app->isRunning();

    mitkThrow() << "Method not implemented.";
  }

  void BaseApplication::sendMessage(const QByteArray msg)
  {
    auto app = dynamic_cast<QtSingleApplication*>(this->getQApplication());

    if (nullptr != app)
      app->sendMessage(msg);

    mitkThrow() << "Method not implemented.";
  }
}
