/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkLongiTrackLogCapture.h"
#include "mitkLongiTrackStubBackend.h"

#include <mitkLongiTrackScanCache.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>

namespace
{
  using mitk::LongiTrack::ScanCache;
  using mitk::LongiTrack::ScanFile;

  constexpr unsigned int SizeX = 12;
  constexpr unsigned int SizeY = 10;
  constexpr unsigned int SizeZ = 8;

  // What the cache estimates for one timepoint, and what it keeps free.
  constexpr std::uintmax_t Estimate = SizeX * SizeY * SizeZ * sizeof(short) / 2;
  constexpr std::uintmax_t Reserve = std::uintmax_t(5) << 30;
  constexpr std::uintmax_t Plenty = 4 * Reserve;

  mitk::Image::Pointer MakeImage()
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { SizeX, SizeY, SizeZ };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<short*>(accessor.GetData()), SizeX * SizeY * SizeZ, short(0));
    }

    return image;
  }

  /** Stands in for the scan file writer: records each write and can fail it, then writes a real scan file. */
  class WriteRecorder
  {
  public:
    void Name(const mitk::Image* image, const std::string& name)
    {
      m_Names[image] = name;
    }

    /** The timepoint's next writes throw, as many times as given. */
    void Fail(const std::string& name, unsigned int times)
    {
      m_Failures[name] = times;
    }

    const std::vector<std::string>& GetWritten() const
    {
      return m_Written;
    }

    std::size_t Count(const std::string& name) const
    {
      return static_cast<std::size_t>(std::count(m_Written.begin(), m_Written.end(), name));
    }

    std::shared_ptr<const ScanFile> Write(const mitk::Image* image, const fs::path& folder)
    {
      const auto& name = m_Names.at(image);
      m_Written.push_back(name);

      auto& failures = m_Failures[name];
      if (failures > 0)
      {
        --failures;
        mitkThrow() << "Writing " << name << " failed on purpose.";
      }

      return std::make_shared<const ScanFile>(image, folder);
    }

  private:
    std::map<const mitk::Image*, std::string> m_Names;
    std::map<std::string, unsigned int> m_Failures;
    std::vector<std::string> m_Written;
  };

  /** Stands in for the free-space query. */
  struct FreeSpace
  {
    std::uintmax_t Bytes = Plenty;
    std::size_t Calls = 0;
  };
}

/** Scan files are written ahead where the disk allows, and when a call needs them. */
class mitkLongiTrackScanCacheTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackScanCacheTestSuite);
  MITK_TEST(GetWriteAheadOrderPutsTheActivePairFirst);
  MITK_TEST(WritesAheadInOrder);
  MITK_TEST(GetUsesAFileWrittenAhead);
  MITK_TEST(GetWritesAMissingFileAndSaysSo);
  MITK_TEST(NoWritingAheadWithoutSpace);
  MITK_TEST(WritingAheadStopsWhenTheCheckBeforeAFileFails);
  MITK_TEST(OffStaysOffForAppendedTimepoints);
  MITK_TEST(UpdateWritingAheadChangesTheOrder);
  MITK_TEST(AppendedTimepointsAreWrittenAhead);
  MITK_TEST(NothingIsWrittenAheadBeforeTheStart);
  MITK_TEST(StartWritingAheadHasEffectOnlyOnce);
  MITK_TEST(ChangedImageGetsANewFile);
  MITK_TEST(ReplacedImageGetsANewFile);
  MITK_TEST(AChangedImageIsNotRewrittenAhead);
  MITK_TEST(PrepareReleasesTheOldPathOfARewrittenFile);
  MITK_TEST(AFailedWriteAheadIsLeftToGet);
  MITK_TEST(AFolderThatCannotBeCreatedStopsWritingAhead);
  MITK_TEST(StopEndsWritingAheadAndGet);
  MITK_TEST(SweepRemovesAbandonedFolders);
  MITK_TEST(DestructionRemovesFilesAndFolder);
  CPPUNIT_TEST_SUITE_END();

  // Its name does not start with mitk-LongiTrack-, so sweeps of the real
  // temp path by tests running at the same time leave it alone.
  fs::path m_Base;

  std::vector<mitk::DataNode::Pointer> m_Nodes;
  std::vector<mitk::Image::Pointer> m_Images;
  WriteRecorder m_Writes;
  FreeSpace m_FreeSpace;
  std::unique_ptr<mitk::LongiTrack::Test::LogCapture> m_Log;
  std::unique_ptr<ScanCache> m_Cache;

  void MakeCache(const fs::path& base = {})
  {
    m_Cache = std::make_unique<ScanCache>(base.empty() ? m_Base : base,
      [this](const fs::path&) { ++m_FreeSpace.Calls; return m_FreeSpace.Bytes; },
      [this](const mitk::Image* image, const fs::path& folder) { return m_Writes.Write(image, folder); });
  }

  ScanCache::Timepoint MakeTimepoint(std::size_t index) const
  {
    return { m_Nodes[index].GetPointer(), m_Images[index].GetPointer(), m_Images[index]->GetMTime(), m_Nodes[index]->GetName() };
  }

  std::vector<ScanCache::Timepoint> MakeOrder(std::initializer_list<std::size_t> indices) const
  {
    std::vector<ScanCache::Timepoint> order;
    for (const auto index : indices)
      order.push_back(this->MakeTimepoint(index));

    return order;
  }

  /** Writes ahead until nothing is left; returns the number of steps that returned true. */
  std::size_t WriteAllAhead()
  {
    std::size_t steps = 0;
    while (m_Cache->WriteNextAhead())
      ++steps;

    return steps;
  }

  std::size_t CountLogLines(const std::string& containing) const
  {
    return m_Log->Count(containing);
  }

public:
  void setUp() override
  {
    m_Base = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackScanCacheTest-XXXXXX");
    m_Writes = WriteRecorder();
    m_FreeSpace = FreeSpace();
    m_Log = std::make_unique<mitk::LongiTrack::Test::LogCapture>();

    for (const auto* name : { "A", "B", "C", "D", "E", "F" })
    {
      auto image = MakeImage();
      auto node = mitk::DataNode::New();
      node->SetName(name);
      node->SetData(image);

      m_Writes.Name(image, name);
      m_Images.push_back(image);
      m_Nodes.push_back(node);
    }
  }

  void tearDown() override
  {
    m_Cache.reset();
    m_Log.reset();

    m_Nodes.clear();
    m_Images.clear();

    std::error_code error;
    fs::remove_all(m_Base, error);
  }

  void GetWriteAheadOrderPutsTheActivePairFirst()
  {
    using Order = std::vector<std::size_t>;

    CPPUNIT_ASSERT(Order({ 2, 3, 4, 5, 1, 0 }) == mitk::LongiTrack::GetWriteAheadOrder(6, 2));
    CPPUNIT_ASSERT(Order({ 0, 1 }) == mitk::LongiTrack::GetWriteAheadOrder(2, 0));
    CPPUNIT_ASSERT(Order({ 0, 1, 2, 3 }) == mitk::LongiTrack::GetWriteAheadOrder(4, 0));
    CPPUNIT_ASSERT_MESSAGE("the last pair", Order({ 4, 5, 3, 2, 1, 0 }) == mitk::LongiTrack::GetWriteAheadOrder(6, 4));
    CPPUNIT_ASSERT_THROW(mitk::LongiTrack::GetWriteAheadOrder(4, 3), mitk::Exception);
  }

  void WritesAheadInOrder()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 1, 2, 3, 0 }));
    m_Cache->StartWritingAhead();

    CPPUNIT_ASSERT_EQUAL(std::size_t(4), this->WriteAllAhead());
    CPPUNIT_ASSERT(std::vector<std::string>({ "B", "C", "D", "A" }) == m_Writes.GetWritten());

    const auto lines = m_Log->Get("wrote ");
    CPPUNIT_ASSERT_EQUAL(std::size_t(4), lines.size());
    CPPUNIT_ASSERT_MESSAGE(lines.front(), 0 == lines.front().rfind("LongiTrack scan files: wrote B (ahead) in ", 0));
  }

  void GetUsesAFileWrittenAhead()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT(m_Cache->WriteNextAhead());

    std::vector<std::string> progress;
    const auto file = m_Cache->Get(this->MakeTimepoint(0), [&progress](const std::string& message) { progress.push_back(message); });

    CPPUNIT_ASSERT(fs::exists(file->GetPath()));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Writes.Count("A"));
    CPPUNIT_ASSERT_MESSAGE("nothing to write", progress.empty());
  }

  void GetWritesAMissingFileAndSaysSo()
  {
    this->MakeCache();

    std::vector<std::string> progress;
    const auto file = m_Cache->Get(this->MakeTimepoint(0), [&progress](const std::string& message) { progress.push_back(message); });

    CPPUNIT_ASSERT(fs::exists(file->GetPath()));
    CPPUNIT_ASSERT(std::vector<std::string>({ "Preparing A for analysis" }) == progress);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("wrote A (on demand)"));
  }

  void NoWritingAheadWithoutSpace()
  {
    m_FreeSpace.Bytes = 2 * Estimate + Reserve - 1;
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();

    const auto reasons = m_Log->Get("not writing ahead");
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), reasons.size());
    CPPUNIT_ASSERT_MESSAGE(reasons.front(), std::string::npos != reasons.front().find("2 files need about"));
    CPPUNIT_ASSERT_MESSAGE(reasons.front(), std::string::npos != reasons.front().find(m_Base.string() + " has"));

    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    m_Cache->Get(this->MakeTimepoint(0), {});
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("wrote A (on demand)"));
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), this->CountLogLines("(ahead)"));

    m_FreeSpace.Bytes = 2 * Estimate + Reserve;
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT_MESSAGE("exactly enough room", m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("(ahead)"));
  }

  void WritingAheadStopsWhenTheCheckBeforeAFileFails()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1, 2 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT(m_Cache->WriteNextAhead());

    m_FreeSpace.Bytes = Estimate + Reserve - 1;
    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("not writing ahead: 1 file needs about"));

    m_FreeSpace.Bytes = Plenty;
    CPPUNIT_ASSERT_MESSAGE("writing ahead stays off", !m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT(std::vector<std::string>({ "A" }) == m_Writes.GetWritten());

    m_Cache->Get(this->MakeTimepoint(1), {});
    CPPUNIT_ASSERT_MESSAGE("the remaining files are written on demand", 1 == this->CountLogLines("wrote B (on demand)"));
  }

  void OffStaysOffForAppendedTimepoints()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT(m_Cache->WriteNextAhead());

    m_FreeSpace.Bytes = 0;
    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());

    m_FreeSpace.Bytes = Plenty;
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1, 2 }));
    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), m_Writes.Count("C"));
  }

  void UpdateWritingAheadChangesTheOrder()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1, 2, 3 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT(m_Cache->WriteNextAhead());

    m_Cache->UpdateWritingAhead(this->MakeOrder({ 2, 3, 1, 0 }));
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), this->WriteAllAhead());
    CPPUNIT_ASSERT(std::vector<std::string>({ "A", "C", "D", "B" }) == m_Writes.GetWritten());
  }

  void AppendedTimepointsAreWrittenAhead()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), this->WriteAllAhead());

    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1, 2 }));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->WriteAllAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("wrote C (ahead)"));
  }

  void NothingIsWrittenAheadBeforeTheStart()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));

    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT(m_Writes.GetWritten().empty());
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), m_FreeSpace.Calls);
  }

  void StartWritingAheadHasEffectOnlyOnce()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_FreeSpace.Calls);

    m_FreeSpace.Bytes = 0;
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_FreeSpace.Calls);

    m_FreeSpace.Bytes = Plenty;
    CPPUNIT_ASSERT_MESSAGE("still on", m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), this->CountLogLines("not writing ahead"));
  }

  void ChangedImageGetsANewFile()
  {
    this->MakeCache();
    const auto first = m_Cache->Get(this->MakeTimepoint(0), {});

    m_Images[0]->Modified();
    const auto second = m_Cache->Get(this->MakeTimepoint(0), {});
    CPPUNIT_ASSERT(first->GetPath() != second->GetPath());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("wrote A (image changed)"));

    CPPUNIT_ASSERT(second == m_Cache->Get(this->MakeTimepoint(0), {}));
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), m_Writes.Count("A"));
  }

  void ReplacedImageGetsANewFile()
  {
    this->MakeCache();
    const auto first = m_Cache->Get(this->MakeTimepoint(0), {});

    auto replacement = MakeImage();
    m_Writes.Name(replacement, "A");

    // Not newer than the file, so only the other image can tell.
    auto timepoint = this->MakeTimepoint(0);
    timepoint.Image = replacement.GetPointer();

    const auto second = m_Cache->Get(timepoint, {});
    CPPUNIT_ASSERT(first->GetPath() != second->GetPath());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("wrote A (image changed)"));
  }

  void AChangedImageIsNotRewrittenAhead()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0 }));
    m_Cache->StartWritingAhead();
    CPPUNIT_ASSERT(m_Cache->WriteNextAhead());

    m_Images[0]->Modified();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0 }));
    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), m_Writes.Count("A"));
  }

  void PrepareReleasesTheOldPathOfARewrittenFile()
  {
    this->MakeCache();
    mitk::LongiTrack::Test::StubBackend backend;

    const auto a = m_Cache->Get(this->MakeTimepoint(0), {});
    const auto b = m_Cache->Get(this->MakeTimepoint(1), {});

    m_Cache->Prepare(backend, { { m_Nodes[0].GetPointer(), a.get() }, { m_Nodes[1].GetPointer(), b.get() } }, {});
    m_Cache->Prepare(backend, { { m_Nodes[0].GetPointer(), a.get() }, { m_Nodes[1].GetPointer(), b.get() } }, {});
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), backend.GetCalls().size());

    const auto oldPath = a->GetPath();
    m_Images[0]->Modified();
    const auto rewritten = m_Cache->Get(this->MakeTimepoint(0), {});
    m_Cache->Prepare(backend, { { m_Nodes[0].GetPointer(), rewritten.get() }, { m_Nodes[1].GetPointer(), b.get() } }, {});

    auto calls = backend.GetCalls();
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), calls.size());
    CPPUNIT_ASSERT_EQUAL(std::string("ReleaseScan"), calls[1].Method);
    CPPUNIT_ASSERT(oldPath == calls[1].Scans.front());
    CPPUNIT_ASSERT_EQUAL(std::string("PrepareScans"), calls[2].Method);
    CPPUNIT_ASSERT(std::vector<fs::path>({ rewritten->GetPath(), b->GetPath() }) == calls[2].Scans);

    m_Cache->ReleaseExcept(backend, { m_Nodes[1].GetPointer() });
    calls = backend.GetCalls();
    CPPUNIT_ASSERT_EQUAL(std::size_t(4), calls.size());
    CPPUNIT_ASSERT(rewritten->GetPath() == calls[3].Scans.front());

    m_Cache->ForgetPrepared();
    m_Cache->Prepare(backend, { { m_Nodes[1].GetPointer(), b.get() } }, {});
    CPPUNIT_ASSERT_EQUAL(std::string("PrepareScans"), backend.GetCalls().back().Method);
  }

  void AFailedWriteAheadIsLeftToGet()
  {
    m_Writes.Fail("A", 2);
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A fails, B is written, A is not tried again", std::size_t(2), this->WriteAllAhead());
    CPPUNIT_ASSERT(std::vector<std::string>({ "A", "B" }) == m_Writes.GetWritten());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("writing A (ahead) failed"));

    std::string error;
    try
    {
      m_Cache->Get(this->MakeTimepoint(0), {});
    }
    catch (const mitk::Exception& e)
    {
      error = e.GetDescription();
    }

    CPPUNIT_ASSERT_MESSAGE(error, std::string::npos != error.find("failed on purpose"));
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("writing A (on demand) failed"));

    const auto file = m_Cache->Get(this->MakeTimepoint(0), {});
    CPPUNIT_ASSERT_MESSAGE("the next Get tries again", fs::exists(file->GetPath()));
  }

  void AFolderThatCannotBeCreatedStopsWritingAhead()
  {
    this->MakeCache(m_Base / "missing");
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();

    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), this->CountLogLines("not writing ahead: the scan folder cannot be created"));
    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());

    CPPUNIT_ASSERT_THROW(m_Cache->Get(this->MakeTimepoint(0), {}), mitk::Exception);
    CPPUNIT_ASSERT(m_Writes.GetWritten().empty());
  }

  void StopEndsWritingAheadAndGet()
  {
    this->MakeCache();
    m_Cache->UpdateWritingAhead(this->MakeOrder({ 0, 1 }));
    m_Cache->StartWritingAhead();
    m_Cache->Stop();

    CPPUNIT_ASSERT(!m_Cache->WriteNextAhead());
    CPPUNIT_ASSERT_THROW(m_Cache->Get(this->MakeTimepoint(0), {}), mitk::LongiTrack::CancelledException);
    CPPUNIT_ASSERT(m_Writes.GetWritten().empty());
  }

  void SweepRemovesAbandonedFolders()
  {
    const auto abandoned = m_Base / "mitk-LongiTrack-old123";
    fs::create_directory(abandoned);
    std::ofstream(abandoned / "scan.nrrd") << "scan";
    fs::last_write_time(abandoned, fs::file_time_type::clock::now() - std::chrono::hours(2));

    this->MakeCache();
    m_Cache->SweepAbandonedFolders();
    CPPUNIT_ASSERT(!fs::exists(abandoned));
  }

  void DestructionRemovesFilesAndFolder()
  {
    this->MakeCache();
    const auto path = m_Cache->Get(this->MakeTimepoint(0), {})->GetPath();
    const auto folder = path.parent_path();
    CPPUNIT_ASSERT(fs::exists(path));

    m_Cache.reset();
    CPPUNIT_ASSERT(!fs::exists(path));
    CPPUNIT_ASSERT(!fs::exists(folder));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackScanCache)
