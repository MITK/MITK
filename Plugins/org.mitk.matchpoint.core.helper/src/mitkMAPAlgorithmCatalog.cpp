/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkMAPAlgorithmCatalog.h"

#include "MatchPointBrowserConstants.h"
#include "internal/org_mitk_matchpoint_core_helper_Activator.h"

#include <mitkCoreServices.h>
#include <mitkExceptionMacro.h>
#include <mitkIPreferences.h>
#include <mitkIPreferencesService.h>
#include <mitkLog.h>
#include <mitkMAPAlgorithmProfile.h>

#include <mapDeploymentDLLAccess.h>
#include <mapDeploymentEvents.h>

#include <itkCommand.h>

#include <QCoreApplication>
#include <QDir>
#include <QStringList>

#include <algorithm>
#include <cstdlib>

mitk::MAPAlgorithmCatalog& mitk::MAPAlgorithmCatalog::GetInstance()
{
  auto* catalog = org_mitk_matchpoint_core_helper_Activator::GetAlgorithmCatalog();

  if (nullptr == catalog)
    mitkThrow() << "The registration algorithm catalogue is not available. The MatchPoint core helper plugin is not started.";

  return *catalog;
}

mitk::MAPAlgorithmCatalog::MAPAlgorithmCatalog()
  : m_Preferences(CoreServices::GetPreferencesService()->GetSystemPreferences()->Node(MatchPointBrowserConstants::VIEW_ID)),
    m_ScanCount(0)
{
  m_SearchLocations = ReadSearchLocations(m_Preferences);
  m_Preferences->OnChanged.AddListener(
    MessageDelegate1<MAPAlgorithmCatalog, const IPreferences*>(this, &MAPAlgorithmCatalog::OnPreferencesChanged));
}

mitk::MAPAlgorithmCatalog::~MAPAlgorithmCatalog()
{
  m_Preferences->OnChanged.RemoveListener(
    MessageDelegate1<MAPAlgorithmCatalog, const IPreferences*>(this, &MAPAlgorithmCatalog::OnPreferencesChanged));
}

mitk::MAPAlgorithmCatalog::SearchLocationsType mitk::MAPAlgorithmCatalog::ReadSearchLocations(const IPreferences* preferences)
{
  QStringList paths;

  if (preferences->GetBool(MatchPointBrowserConstants::LOAD_FROM_APPLICATION_DIR, true))
    paths << QCoreApplication::applicationDirPath();

  if (preferences->GetBool(MatchPointBrowserConstants::LOAD_FROM_HOME_DIR, false))
    paths << QDir::homePath();

  if (preferences->GetBool(MatchPointBrowserConstants::LOAD_FROM_CURRENT_DIR, false))
    paths << QDir::currentPath();

  if (preferences->GetBool(MatchPointBrowserConstants::LOAD_FROM_AUTO_LOAD_DIR, false))
  {
    if (const char* loadPath = std::getenv("MAP_MDRA_LOAD_PATH"); nullptr != loadPath)
    {
#ifdef Q_OS_WIN32
      const QString pathSeparator(";");
#else
      const QString pathSeparator(":");
#endif

      for (const auto& path : QString(loadPath).split(pathSeparator, Qt::SkipEmptyParts))
        paths << QDir(path).absolutePath();
    }
  }

  paths << QString::fromStdString(preferences->Get(MatchPointBrowserConstants::MDAR_DIRECTORIES_NODE_NAME, ""))
             .split(";", Qt::SkipEmptyParts);
  paths << QString::fromStdString(preferences->Get(MatchPointBrowserConstants::MDAR_FILES_NODE_NAME, ""))
             .split(";", Qt::SkipEmptyParts);

  SearchLocationsType locations;

  for (const auto& path : paths)
    locations.push_back(path.toStdString());

  return locations;
}

void mitk::MAPAlgorithmCatalog::OnPreferencesChanged(const IPreferences* preferences)
{
  auto locations = ReadSearchLocations(preferences);

  std::lock_guard<std::mutex> lock(m_LocationsMutex);
  m_SearchLocations = std::move(locations);
}

void mitk::MAPAlgorithmCatalog::Scan()
{
  const auto locations = ReadSearchLocations(m_Preferences);

  std::lock_guard<std::mutex> lock(m_Mutex);

  {
    std::lock_guard<std::mutex> locationsLock(m_LocationsMutex);
    m_SearchLocations = locations;
  }

  this->ScanLocked(locations);
}

void mitk::MAPAlgorithmCatalog::ScanIfNeeded()
{
  SearchLocationsType locations;

  {
    std::lock_guard<std::mutex> locationsLock(m_LocationsMutex);
    locations = m_SearchLocations;
  }

  if (!m_ScannedLocations.has_value() || *m_ScannedLocations != locations)
    this->ScanLocked(locations);
}

void mitk::MAPAlgorithmCatalog::ScanLocked(const SearchLocationsType& locations)
{
  m_DLLInfos.clear();
  m_ScanErrors.clear();
  m_ScannedLocations = locations;
  ++m_ScanCount;

  if (locations.empty())
  {
    this->AddScanError(
      "No search folder selected for MatchPoint algorithm browser! Please set search paths in the MatchPoint preference page.");
    return;
  }

  auto browser = ::map::deployment::DLLDirectoryBrowser::New();

  auto validCommand = itk::MemberCommand<MAPAlgorithmCatalog>::New();
  validCommand->SetCallbackFunction(this, &MAPAlgorithmCatalog::OnValidDLL);
  browser->AddObserver(::map::events::ValidDLLEvent(), validCommand);

  auto invalidCommand = itk::MemberCommand<MAPAlgorithmCatalog>::New();
  invalidCommand->SetCallbackFunction(this, &MAPAlgorithmCatalog::OnInvalidDLL);
  browser->AddObserver(::map::events::InvalidDLLEvent(), invalidCommand);

  for (const auto& location : locations)
    browser->addDLLSearchLocation(location);

  browser->update();
  m_DLLInfos = browser->getLibraryInfos();
}

void mitk::MAPAlgorithmCatalog::AddScanError(const std::string& error)
{
  // Scans run whenever the catalogue is used, e.g. by REST requests, so a log is the one place that
  // always shows what they found.
  MITK_ERROR << error;
  m_ScanErrors.push_back(error);
}

void mitk::MAPAlgorithmCatalog::OnInvalidDLL(const itk::Object*, const itk::EventObject& event)
{
  const auto* deployEvent = dynamic_cast<const ::map::events::InvalidDLLEvent*>(&event);

  if (nullptr != deployEvent)
    this->AddScanError("Error when try to inspect deployed registration algorithm. Details: " + deployEvent->getComment());
}

void mitk::MAPAlgorithmCatalog::OnValidDLL(const itk::Object*, const itk::EventObject& event)
{
  const auto* deployEvent = dynamic_cast<const ::map::events::ValidDLLEvent*>(&event);
  const auto* info = nullptr != deployEvent ? static_cast<const DLLInfoType*>(deployEvent->getData()) : nullptr;

  if (nullptr != info)
  {
    MITK_INFO << "Successfully inspected deployed registration algorithm. UID: " << info->getAlgorithmUID().toStr()
              << ". Path: " << info->getLibraryFilePath();
  }
}

mitk::MAPAlgorithmCatalog::DLLInfoListType mitk::MAPAlgorithmCatalog::GetDLLInfos()
{
  std::lock_guard<std::mutex> lock(m_Mutex);
  this->ScanIfNeeded();
  return m_DLLInfos;
}

std::vector<mitk::MAPAlgorithmCatalog::Entry> mitk::MAPAlgorithmCatalog::GetEntries()
{
  std::lock_guard<std::mutex> lock(m_Mutex);
  this->ScanIfNeeded();

  std::vector<Entry> entries;

  for (const auto& info : m_DLLInfos)
  {
    const auto id = MAPAlgorithmProfile::GetId(info->getAlgorithmUID());
    auto pos = std::find_if(entries.begin(), entries.end(), [&id](const Entry& entry) { return entry.m_Id == id; });

    if (pos == entries.end())
    {
      entries.push_back({ id, { info.GetPointer() } });
    }
    else
    {
      pos->m_Builds.push_back(info.GetPointer());
    }
  }

  return entries;
}

std::optional<mitk::MAPAlgorithmCatalog::Entry> mitk::MAPAlgorithmCatalog::FindEntry(const std::string& idOrUID)
{
  for (auto& entry : this->GetEntries())
  {
    if (entry.m_Id == idOrUID || idOrUID.starts_with(entry.m_Id + "::"))
      return std::move(entry);
  }

  return std::nullopt;
}

mitk::MAPAlgorithmCatalog::AlgorithmType::Pointer mitk::MAPAlgorithmCatalog::CreateAlgorithm(const Entry& entry)
{
  if (entry.m_Builds.empty())
    mitkThrow() << "Cannot create algorithm " << entry.m_Id << ". The entry has no DLL.";

  const auto& path = entry.m_Builds.front()->getLibraryFilePath();
  ::map::deployment::DLLHandle::Pointer handle;

  {
    std::lock_guard<std::mutex> lock(m_Mutex);

    if (const auto pos = m_LoadedDLLs.find(path); pos != m_LoadedDLLs.end())
      handle = pos->second;
  }

  AlgorithmType::Pointer algorithm;

  try
  {
    // Outside the lock: opening a DLL runs its static initializers.
    if (handle.IsNull())
      handle = ::map::deployment::openDeploymentDLL(path);

    algorithm = ::map::deployment::getRegistrationAlgorithm(handle);
  }
  catch (const std::exception& e)
  {
    mitkThrow() << "Cannot load algorithm " << entry.m_Id << " from " << path << ". Details: " << e.what();
  }

  if (algorithm.IsNull())
    mitkThrow() << "Cannot load algorithm " << entry.m_Id << " from " << path << ". The DLL gives no algorithm.";

  std::lock_guard<std::mutex> lock(m_Mutex);
  m_LoadedDLLs.try_emplace(path, handle);

  return algorithm;
}

std::vector<std::string> mitk::MAPAlgorithmCatalog::GetScanErrors() const
{
  std::lock_guard<std::mutex> lock(m_Mutex);
  return m_ScanErrors;
}

unsigned long mitk::MAPAlgorithmCatalog::GetScanCount() const
{
  std::lock_guard<std::mutex> lock(m_Mutex);
  return m_ScanCount;
}
