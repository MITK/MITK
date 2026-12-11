/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLockFile.h>

#include <mitkExceptionMacro.h>

#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
  // INVALID_HANDLE_VALUE on Windows, an invalid descriptor elsewhere.
  constexpr std::intptr_t NoHandle = -1;

  void Release(const fs::path& path, std::intptr_t handle)
  {
    if (NoHandle == handle)
      return;

#ifdef _WIN32
    // Closed first, so that the delete fails with a sharing violation
    // exactly when another owner took the lock in between; the file then
    // stays with its new owner.
    CloseHandle(reinterpret_cast<HANDLE>(handle));
    DeleteFileW(path.c_str());
#else
    // Unlinked while still locked: whoever opens the path from now on gets
    // a new file, and a lock taken on the old one meanwhile fails the
    // fstat/stat check in TryLock().
    unlink(path.c_str());
    close(static_cast<int>(handle));
#endif
  }
}

std::optional<mitk::LockFile> mitk::LockFile::TryLock(const fs::path& path)
{
  LockFile lock(path);

#ifdef _WIN32
  // Without security attributes, the handle is not inherited by child
  // processes.
  const auto handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

  if (INVALID_HANDLE_VALUE == handle)
  {
    const auto error = GetLastError();

    if (ERROR_SHARING_VIOLATION == error)
      return std::nullopt;

    mitkThrow() << "The lock file " << path.string() << " cannot be opened: " << std::system_category().message(static_cast<int>(error));
  }

  lock.m_Handle = reinterpret_cast<std::intptr_t>(handle);
#else
  // MITK spawns processes; an inherited descriptor would keep an ended
  // owner's lock for as long as the child lives.
  const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);

  if (-1 == fd)
    mitkThrow() << "The lock file " << path.string() << " cannot be opened: " << std::generic_category().message(errno);

  if (0 != flock(fd, LOCK_EX | LOCK_NB))
  {
    const int error = errno;
    close(fd);

    if (EWOULDBLOCK == error)
      return std::nullopt;

    mitkThrow() << "The lock file " << path.string() << " cannot be locked: " << std::generic_category().message(error);
  }

  // An owner that released the lock meanwhile has unlinked the file this
  // descriptor refers to, while the path may already name a new file that
  // someone else locked.
  struct stat opened;
  struct stat current;

  if (0 != fstat(fd, &opened) || 0 != stat(path.c_str(), &current) || opened.st_dev != current.st_dev || opened.st_ino != current.st_ino)
  {
    close(fd);
    return std::nullopt;
  }

  lock.m_Handle = fd;
#endif

  return std::optional<LockFile>(std::move(lock));
}

mitk::LockFile::LockFile(const fs::path& path)
  : m_Path(path),
    m_Handle(NoHandle)
{
}

mitk::LockFile::~LockFile()
{
  Release(m_Path, m_Handle);
}

mitk::LockFile::LockFile(LockFile&& other) noexcept
  : m_Path(std::move(other.m_Path)),
    m_Handle(std::exchange(other.m_Handle, NoHandle))
{
}

mitk::LockFile& mitk::LockFile::operator=(LockFile&& other) noexcept
{
  if (this != &other)
  {
    Release(m_Path, m_Handle);
    m_Path = std::move(other.m_Path);
    m_Handle = std::exchange(other.m_Handle, NoHandle);
  }

  return *this;
}

const fs::path& mitk::LockFile::GetPath() const
{
  return m_Path;
}
