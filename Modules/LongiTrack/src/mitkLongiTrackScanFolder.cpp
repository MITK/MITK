/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackScanFolder.h>

#include <mitkExceptionMacro.h>
#include <mitkIOUtil.h>
#include <mitkLog.h>

#include <chrono>
#include <exception>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace
{
  constexpr const char* FolderPrefix = "mitk-LongiTrack-";
  constexpr const char* LockFileName = "owner.lock";

  bool HasFolderPrefix(const fs::path& path)
  {
    // Compared natively, so that a name the narrow encoding cannot hold
    // does not throw.
    static const fs::path prefix = FolderPrefix;
    return 0 == path.filename().native().rfind(prefix.native(), 0);
  }

  void RemoveIfAbandoned(const fs::path& folder)
  {
    const auto lockPath = folder / LockFileName;

    if (fs::exists(lockPath))
    {
      {
        const auto lock = mitk::LockFile::TryLock(lockPath);
        if (!lock.has_value())
          return;

        // Released before the removal, because on Windows the open handle
        // would keep the lock file from being deleted. Deleting it updates
        // the folder's write time, so a sweep in another process that finds
        // the folder lock-less now leaves it alone for an hour.
      }

      fs::remove_all(folder);
      return;
    }

    // Not LockFile::TryLock(): it would create the lock file and could take
    // a folder whose creator has not locked it yet.
    if (fs::file_time_type::clock::now() - fs::last_write_time(folder) > std::chrono::hours(1))
      fs::remove_all(folder);
  }

  void ReportSkipped(const fs::path& folder, const std::exception_ptr& error)
  {
    std::error_code existsError;
    if (!fs::exists(folder, existsError) && !existsError)
      return; // Another process removed it meanwhile.

    try
    {
      std::rethrow_exception(error);
    }
    catch (const fs::filesystem_error& e)
    {
      // On a shared temp path, such a folder belongs to another user.
      if (std::errc::permission_denied == e.code())
        MITK_DEBUG << "LongiTrack scan files: the scan folder " << folder.string() << " was skipped: " << e.what();
      else
        MITK_WARN << "LongiTrack scan files: the abandoned scan folder " << folder.string() << " was not removed: " << e.what();
    }
    catch (const mitk::Exception& e)
    {
      MITK_WARN << "LongiTrack scan files: the abandoned scan folder " << folder.string() << " was not removed: " << e.GetDescription();
    }
    catch (const std::exception& e)
    {
      MITK_WARN << "LongiTrack scan files: the abandoned scan folder " << folder.string() << " was not removed: " << e.what();
    }
    catch (...)
    {
      MITK_WARN << "LongiTrack scan files: the abandoned scan folder " << folder.string() << " was not removed.";
    }
  }
}

mitk::LongiTrack::ScanFolder::ScanFolder(const fs::path& base)
  : m_Path(IOUtil::CreateTemporaryDirectory(std::string(FolderPrefix) + "XXXXXX", base.string()))
{
  std::string error;

  try
  {
    m_Lock = LockFile::TryLock(m_Path / LockFileName);

    if (!m_Lock.has_value())
      error = "another process holds its lock";
  }
  catch (const mitk::Exception& e)
  {
    error = e.GetDescription();
  }

  if (!error.empty())
  {
    std::error_code ignored;
    fs::remove_all(m_Path, ignored);
    mitkThrow() << "The scan folder " << m_Path.string() << " cannot be locked: " << error;
  }
}

mitk::LongiTrack::ScanFolder::~ScanFolder()
{
  m_Lock.reset();

  std::error_code error;
  fs::remove_all(m_Path, error);

  if (!error)
    return;

  std::error_code existsError;
  if (!fs::exists(m_Path, existsError) && !existsError)
    return; // A sweep removed it meanwhile.

  MITK_WARN << "LongiTrack scan files: the scan folder " << m_Path.string() << " could not be removed and is left to a later sweep: "
    << error.message();
}

const fs::path& mitk::LongiTrack::ScanFolder::GetPath() const
{
  return m_Path;
}

void mitk::LongiTrack::SweepAbandonedScanFolders(const fs::path& base)
{
  // Two sweeps would race over removing the same lock-less folder and log
  // errors that mean nothing.
  static std::mutex sweepMutex;
  std::lock_guard<std::mutex> lock(sweepMutex);

  std::vector<fs::path> folders;

  try
  {
    for (const auto& entry : fs::directory_iterator(base))
    {
      // A symbolic link is skipped even if it points to a directory: the
      // folder it names is not this base's to remove.
      if (HasFolderPrefix(entry.path()) && fs::is_directory(entry.symlink_status()))
        folders.push_back(entry.path());
    }
  }
  catch (const std::exception& e)
  {
    MITK_WARN << "LongiTrack scan files: abandoned scan folders under " << base.string() << " were not looked for: " << e.what();
    return;
  }
  catch (...)
  {
    MITK_WARN << "LongiTrack scan files: abandoned scan folders under " << base.string() << " were not looked for.";
    return;
  }

  for (const auto& folder : folders)
  {
    try
    {
      RemoveIfAbandoned(folder);
    }
    catch (...)
    {
      ReportSkipped(folder, std::current_exception());
    }
  }
}
