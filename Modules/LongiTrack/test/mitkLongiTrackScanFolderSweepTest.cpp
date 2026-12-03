/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackScanFolder.h>

#include <mitkIOUtil.h>
#include <mitkLog.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <chrono>
#include <fstream>

namespace
{
  void SetAge(const fs::path& path, std::chrono::hours age)
  {
    fs::last_write_time(path, fs::file_time_type::clock::now() - age);
  }
}

/** Scan folders of ended sessions go, folders of running sessions and everything else stay. */
class mitkLongiTrackScanFolderSweepTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackScanFolderSweepTestSuite);
  MITK_TEST(AScanFolderIsCreatedLockedAndRemovedAtTheEnd);
  MITK_TEST(SweepRemovesAFolderWhoseLockIsFree);
  MITK_TEST(SweepRemovesAnOldLockLessFolder);
  MITK_TEST(SweepKeepsAYoungLockLessFolder);
  MITK_TEST(SweepKeepsALockedFolder);
  MITK_TEST(SweepKeepsOtherDirectories);
  MITK_TEST(SweepSkipsSymbolicLinks);
  MITK_TEST(SweepOfAMissingBaseDoesNotThrow);
  CPPUNIT_TEST_SUITE_END();

  // Its name does not start with mitk-LongiTrack-, so sweeps of the real
  // temp path by tests running at the same time leave it alone.
  fs::path m_Base;
  fs::path m_LinkTarget;

  /** A folder with a file in it, as a session leaves it, last written now. */
  fs::path MakeFolder(const std::string& name, bool withLockFile)
  {
    const auto folder = m_Base / name;
    fs::create_directory(folder);
    std::ofstream(folder / "scan.nrrd") << "scan";

    if (withLockFile)
      std::ofstream(folder / "owner.lock");

    return folder;
  }

public:
  void setUp() override
  {
    m_Base = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackScanFolderSweepTest-XXXXXX");
  }

  void tearDown() override
  {
    std::error_code error;
    fs::remove_all(m_Base, error);

    if (!m_LinkTarget.empty())
      fs::remove_all(m_LinkTarget, error);
  }

  void AScanFolderIsCreatedLockedAndRemovedAtTheEnd()
  {
    fs::path path;

    {
      const mitk::LongiTrack::ScanFolder folder(m_Base);
      path = folder.GetPath();

      CPPUNIT_ASSERT(fs::is_directory(path));
      CPPUNIT_ASSERT(fs::equivalent(m_Base, path.parent_path()));
      CPPUNIT_ASSERT_EQUAL(std::string::size_type(0), path.filename().string().rfind("mitk-LongiTrack-", 0));
      CPPUNIT_ASSERT(fs::exists(path / "owner.lock"));
      CPPUNIT_ASSERT(!mitk::LockFile::TryLock(path / "owner.lock").has_value());

      std::ofstream(path / "scan.nrrd") << "scan";
    }

    CPPUNIT_ASSERT(!fs::exists(path));
  }

  void SweepRemovesAFolderWhoseLockIsFree()
  {
    const auto folder = this->MakeFolder("mitk-LongiTrack-ended1", true);
    mitk::LongiTrack::SweepAbandonedScanFolders(m_Base);
    CPPUNIT_ASSERT(!fs::exists(folder));
  }

  void SweepRemovesAnOldLockLessFolder()
  {
    const auto folder = this->MakeFolder("mitk-LongiTrack-old123", false);
    SetAge(folder, std::chrono::hours(2));

    mitk::LongiTrack::SweepAbandonedScanFolders(m_Base);
    CPPUNIT_ASSERT(!fs::exists(folder));
  }

  void SweepKeepsAYoungLockLessFolder()
  {
    const auto folder = this->MakeFolder("mitk-LongiTrack-young1", false);
    mitk::LongiTrack::SweepAbandonedScanFolders(m_Base);
    CPPUNIT_ASSERT(fs::exists(folder / "scan.nrrd"));
  }

  void SweepKeepsALockedFolder()
  {
    const mitk::LongiTrack::ScanFolder folder(m_Base);
    std::ofstream(folder.GetPath() / "scan.nrrd") << "scan";

    // Only the lock can keep it then.
    SetAge(folder.GetPath(), std::chrono::hours(24));

    mitk::LongiTrack::SweepAbandonedScanFolders(m_Base);
    CPPUNIT_ASSERT(fs::exists(folder.GetPath() / "scan.nrrd"));
    CPPUNIT_ASSERT(fs::exists(folder.GetPath() / "owner.lock"));
  }

  void SweepKeepsOtherDirectories()
  {
    const auto other = this->MakeFolder("other-folder", false);
    const auto similar = this->MakeFolder("mitk-LongiTrackScanFileTest-abc123", false);
    SetAge(other, std::chrono::hours(2));
    SetAge(similar, std::chrono::hours(2));

    mitk::LongiTrack::SweepAbandonedScanFolders(m_Base);
    CPPUNIT_ASSERT(fs::exists(other / "scan.nrrd"));
    CPPUNIT_ASSERT(fs::exists(similar / "scan.nrrd"));
  }

  void SweepSkipsSymbolicLinks()
  {
    m_LinkTarget = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackScanFolderSweepTestTarget-XXXXXX");
    std::ofstream(m_LinkTarget / "scan.nrrd") << "scan";

    const auto link = m_Base / "mitk-LongiTrack-link01";
    std::error_code error;
    fs::create_directory_symlink(m_LinkTarget, link, error);

    if (error)
    {
      // Windows needs developer mode or elevation for symbolic links.
      MITK_INFO << "A symbolic link cannot be created here, so skipping links was not checked: " << error.message();
      return;
    }

    SetAge(m_LinkTarget, std::chrono::hours(2));

    mitk::LongiTrack::SweepAbandonedScanFolders(m_Base);
    CPPUNIT_ASSERT(fs::is_symlink(fs::symlink_status(link)));
    CPPUNIT_ASSERT(fs::exists(m_LinkTarget / "scan.nrrd"));
  }

  void SweepOfAMissingBaseDoesNotThrow()
  {
    CPPUNIT_ASSERT_NO_THROW(mitk::LongiTrack::SweepAbandonedScanFolders(m_Base / "missing"));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackScanFolderSweep)
