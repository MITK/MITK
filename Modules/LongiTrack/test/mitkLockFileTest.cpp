/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLockFile.h>

#include <mitkIOUtil.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <fstream>
#include <utility>

/** The lock holds within one process, too, which is where these tests take it twice. */
class mitkLockFileTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLockFileTestSuite);
  MITK_TEST(TryLockCreatesTheFileAndHoldsIt);
  MITK_TEST(ASecondLockOnTheSamePathFails);
  MITK_TEST(ReleaseRemovesTheFileAndFreesTheLock);
  MITK_TEST(AFileLeftWithoutOwnerIsLockedAgain);
  MITK_TEST(MovedLockStaysHeld);
  MITK_TEST(GetPathReturnsThePath);
  MITK_TEST(MissingDirectoryThrows);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_Directory;
  fs::path m_Path;

public:
  void setUp() override
  {
    m_Directory = mitk::IOUtil::CreateTemporaryDirectory("mitk-LockFileTest-XXXXXX");
    m_Path = m_Directory / "owner.lock";
  }

  void tearDown() override
  {
    std::error_code error;
    fs::remove_all(m_Directory, error);
  }

  void TryLockCreatesTheFileAndHoldsIt()
  {
    const auto lock = mitk::LockFile::TryLock(m_Path);
    CPPUNIT_ASSERT(lock.has_value());
    CPPUNIT_ASSERT(fs::exists(m_Path));
    CPPUNIT_ASSERT(!mitk::LockFile::TryLock(m_Path).has_value());
  }

  void ASecondLockOnTheSamePathFails()
  {
    const auto first = mitk::LockFile::TryLock(m_Path);
    CPPUNIT_ASSERT(first.has_value());

    const auto second = mitk::LockFile::TryLock(m_Path);
    CPPUNIT_ASSERT(!second.has_value());
    CPPUNIT_ASSERT_MESSAGE("the failed attempt leaves the holder's file", fs::exists(m_Path));
  }

  void ReleaseRemovesTheFileAndFreesTheLock()
  {
    {
      const auto lock = mitk::LockFile::TryLock(m_Path);
      CPPUNIT_ASSERT(lock.has_value());
    }

    CPPUNIT_ASSERT(!fs::exists(m_Path));
    CPPUNIT_ASSERT(mitk::LockFile::TryLock(m_Path).has_value());
  }

  void AFileLeftWithoutOwnerIsLockedAgain()
  {
    std::ofstream(m_Path) << "left by an owner that ended";
    CPPUNIT_ASSERT(fs::exists(m_Path));

    {
      const auto lock = mitk::LockFile::TryLock(m_Path);
      CPPUNIT_ASSERT(lock.has_value());
      CPPUNIT_ASSERT(!mitk::LockFile::TryLock(m_Path).has_value());
    }

    CPPUNIT_ASSERT(!fs::exists(m_Path));
  }

  void MovedLockStaysHeld()
  {
    const auto otherPath = m_Directory / "other.lock";

    {
      auto lock = mitk::LockFile::TryLock(m_Path);
      CPPUNIT_ASSERT(lock.has_value());

      auto moved = std::move(*lock);
      lock.reset();
      CPPUNIT_ASSERT_MESSAGE("the moved-from object released nothing", fs::exists(m_Path));
      CPPUNIT_ASSERT(!mitk::LockFile::TryLock(m_Path).has_value());

      auto other = mitk::LockFile::TryLock(otherPath);
      CPPUNIT_ASSERT(other.has_value());

      *other = std::move(moved);
      CPPUNIT_ASSERT_MESSAGE("the target's old lock is released", !fs::exists(otherPath));
      CPPUNIT_ASSERT(mitk::LockFile::TryLock(otherPath).has_value());
      CPPUNIT_ASSERT(m_Path == other->GetPath());
      CPPUNIT_ASSERT(!mitk::LockFile::TryLock(m_Path).has_value());
    }

    CPPUNIT_ASSERT(!fs::exists(m_Path));
    CPPUNIT_ASSERT(mitk::LockFile::TryLock(m_Path).has_value());
  }

  void GetPathReturnsThePath()
  {
    const auto lock = mitk::LockFile::TryLock(m_Path);
    CPPUNIT_ASSERT(lock.has_value());
    CPPUNIT_ASSERT(m_Path == lock->GetPath());
  }

  void MissingDirectoryThrows()
  {
    CPPUNIT_ASSERT_THROW(mitk::LockFile::TryLock(m_Directory / "missing" / "owner.lock"), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLockFile)
