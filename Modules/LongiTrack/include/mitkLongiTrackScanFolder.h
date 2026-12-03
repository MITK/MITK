/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackScanFolder_h
#define mitkLongiTrackScanFolder_h

#include <mitkLockFile.h>

#include <mitkFileSystem.h>

#include <MitkLongiTrackExports.h>

#include <optional>

namespace mitk::LongiTrack
{
  /** \brief A session's folder for its scan files, marked as in use for as long as the object lives.
   *
   * The folder is created under the base directory as mitk-LongiTrack-XXXXXX
   * and holds owner.lock through a mitk::LockFile.
   * SweepAbandonedScanFolders() leaves a folder alone while that lock is
   * held, also by another process.
   */
  class MITKLONGITRACK_EXPORT ScanFolder
  {
  public:
    /** \brief Creates and locks a new folder.
     *
     * \throw mitk::Exception if the folder cannot be created or locked.
     */
    explicit ScanFolder(const fs::path& base);

    /** \brief Releases the lock, then removes the folder with everything in it.
     *
     * A folder that cannot be removed completely, e.g. because a file in it
     * is still open, is left to a later sweep.
     */
    ~ScanFolder();

    ScanFolder(const ScanFolder&) = delete;
    ScanFolder& operator=(const ScanFolder&) = delete;

    const fs::path& GetPath() const;

  private:
    fs::path m_Path;
    std::optional<LockFile> m_Lock;
  };

  /** \brief Removes the scan folders under the base directory that no running session owns.
   *
   * A folder with owner.lock is removed if its lock can be taken, that is,
   * if its owner has ended. A folder without one is removed only if it was
   * last written more than an hour ago: it comes from a build without the
   * lock, or its creator ended between creating and locking it, and a
   * younger one may be in exactly that step right now. Symbolic links are
   * skipped.
   *
   * Sweeps in one process run one after another. A folder that is gone by
   * the time it is removed counts as removed. Errors are logged and the
   * folder is skipped; the function never throws.
   */
  MITKLONGITRACK_EXPORT void SweepAbandonedScanFolders(const fs::path& base);
}

#endif
