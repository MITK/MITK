/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLockFile_h
#define mitkLockFile_h

#include <mitkFileSystem.h>

#include <MitkLongiTrackExports.h>

#include <cstdint>
#include <optional>

namespace mitk
{
  /** \brief An exclusive lock between processes, held through a file.
   *
   * Holding the lock means holding the file open with an operating-system
   * lock: a share mode that admits no other handle on Windows, flock() on
   * Linux and macOS. The operating system drops the lock when its owner
   * ends, also by a crash or a kill, so a lock never outlives its owner.
   * Whether the file exists says nothing; a file left behind by an ended
   * owner is simply locked again.
   *
   * Two LockFile objects on the same path exclude each other also within
   * one process. Child processes do not inherit the lock.
   *
   * Not reliable on network file systems.
   */
  class MITKLONGITRACK_EXPORT LockFile
  {
  public:
    /** \brief Takes the lock on the file at the path, creating the file if needed.
     *
     * \return The held lock, or no value if another owner holds it.
     * \throw mitk::Exception if the file cannot be created or opened for
     *        another reason, e.g. a missing directory or no permission.
     */
    static std::optional<LockFile> TryLock(const fs::path& path);

    /** \brief Releases the lock and removes the file, unless another owner took it meanwhile. */
    ~LockFile();

    LockFile(LockFile&& other) noexcept;
    LockFile& operator=(LockFile&& other) noexcept;
    LockFile(const LockFile&) = delete;
    LockFile& operator=(const LockFile&) = delete;

    const fs::path& GetPath() const;

  private:
    explicit LockFile(const fs::path& path);

    fs::path m_Path;

    // A HANDLE on Windows, a file descriptor elsewhere; kept out of the
    // header so that it pulls in no platform headers.
    std::intptr_t m_Handle;
  };
}

#endif
