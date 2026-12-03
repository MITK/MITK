/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackScanCache.h>

#include <mitkLongiTrackScanFolder.h>

#include <mitkExceptionMacro.h>
#include <mitkIOUtil.h>
#include <mitkLog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <iomanip>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>

namespace
{
  constexpr const char* LogPrefix = "LongiTrack scan files: ";

  // Stays free on the temp drive after the files written ahead.
  constexpr std::uintmax_t Reserve = std::uintmax_t(5) << 30;

  /** Half the raw size; CT at the scan files' gzip level comes to about a third. */
  std::uintmax_t EstimateSize(const mitk::Image* image)
  {
    std::uintmax_t voxels = 1;
    for (unsigned int d = 0; d < image->GetDimension(); ++d)
      voxels *= image->GetDimension(d);

    return voxels * image->GetPixelType().GetSize() / 2;
  }

  std::string ToGiB(std::uintmax_t bytes)
  {
    std::ostringstream text;
    text << std::fixed << std::setprecision(1) << static_cast<double>(bytes) / static_cast<double>(std::uintmax_t(1) << 30) << " GiB";
    return text.str();
  }

  std::string SecondsSince(std::chrono::steady_clock::time_point start)
  {
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;

    std::ostringstream text;
    text << std::fixed << std::setprecision(1) << elapsed.count() << " s";
    return text.str();
  }

  std::string Describe(const std::exception_ptr& error)
  {
    try
    {
      std::rethrow_exception(error);
    }
    catch (const mitk::Exception& e)
    {
      return e.GetDescription();
    }
    catch (const std::exception& e)
    {
      return e.what();
    }
    catch (...)
    {
      return "an unknown error";
    }
  }
}

struct mitk::LongiTrack::ScanCache::Impl
{
  enum class WriteAhead
  {
    NotStarted,
    On,
    Off
  };

  struct Entry
  {
    /** The timepoint as its file was written from it. */
    Timepoint Source;

    std::shared_ptr<const ScanFile> File;
  };

  fs::path Base;
  bool BaseResolved = false;
  std::exception_ptr BaseError;
  FreeSpaceQuery FreeSpace;
  Writer Write;

  std::map<const DataNode*, Entry> Entries;
  std::set<const DataNode*> FailedAhead;
  std::vector<Timepoint> Order;
  WriteAhead WritingAhead = WriteAhead::NotStarted;
  std::map<const DataNode*, fs::path> Prepared;
  std::optional<ScanFolder> Folder;
  std::atomic<bool> Stopped{ false };

  /** False if the base cannot be determined; its error is kept for Get(). */
  bool ResolveBase()
  {
    if (!BaseResolved)
    {
      BaseResolved = true;

      if (Base.empty())
      {
        try
        {
          Base = IOUtil::GetTempPath();
        }
        catch (...)
        {
          BaseError = std::current_exception();
          MITK_WARN << LogPrefix << "the temp path is unknown: " << Describe(BaseError);
        }
      }
    }

    return nullptr == BaseError;
  }

  void CreateFolder()
  {
    if (Folder.has_value())
      return;

    if (!this->ResolveBase())
      std::rethrow_exception(BaseError);

    Folder.emplace(Base);
  }

  /** Why the timepoints' files do not fit on the temp drive, or nothing if they do. */
  std::string CheckRoom(const std::vector<Timepoint>& timepoints)
  {
    if (timepoints.empty())
      return {};

    if (!this->ResolveBase())
      return "the temp path is unknown: " + Describe(BaseError);

    std::uintmax_t estimate = 0;
    for (const auto& timepoint : timepoints)
      estimate += EstimateSize(timepoint.Image);

    std::uintmax_t free = 0;

    try
    {
      free = FreeSpace(Base);
    }
    catch (...)
    {
      return "the free space on " + Base.string() + " is unknown: " + Describe(std::current_exception());
    }

    if (free >= estimate + Reserve)
      return {};

    std::ostringstream why;
    why << timepoints.size() << (1 == timepoints.size() ? " file needs" : " files need") << " about " << ToGiB(estimate) << ", plus the "
      << ToGiB(Reserve) << " reserve, but " << Base.string() << " has " << ToGiB(free) << " free";
    return why.str();
  }

  void StopWritingAhead(const std::string& why)
  {
    if (WriteAhead::Off == WritingAhead)
      return;

    WritingAhead = WriteAhead::Off;
    MITK_INFO << LogPrefix << "not writing ahead: " << why;
  }
};

std::vector<std::size_t> mitk::LongiTrack::GetWriteAheadOrder(std::size_t numberOfTimepoints, std::size_t activePair)
{
  if (activePair + 1 >= numberOfTimepoints)
    mitkThrow() << "A case of " << numberOfTimepoints << " timepoints has no pair " << activePair << ".";

  std::vector<std::size_t> order = { activePair, activePair + 1 };

  for (auto timepoint = activePair + 2; timepoint < numberOfTimepoints; ++timepoint)
    order.push_back(timepoint);

  for (auto timepoint = activePair; timepoint > 0; --timepoint)
    order.push_back(timepoint - 1);

  return order;
}

mitk::LongiTrack::ScanCache::ScanCache(const fs::path& base, FreeSpaceQuery freeSpace, Writer writer)
  : m_Impl(std::make_unique<Impl>())
{
  m_Impl->Base = base;

  if (freeSpace)
    m_Impl->FreeSpace = std::move(freeSpace);
  else
    m_Impl->FreeSpace = [](const fs::path& path) { return fs::space(path).available; };

  if (writer)
    m_Impl->Write = std::move(writer);
  else
    m_Impl->Write = [](const Image* image, const fs::path& folder) { return std::make_shared<const ScanFile>(image, folder); };
}

mitk::LongiTrack::ScanCache::~ScanCache()
{
  // Each file deletes itself, before its folder goes.
  m_Impl->Entries.clear();
  m_Impl->Folder.reset();
}

void mitk::LongiTrack::ScanCache::SweepAbandonedFolders()
{
  if (m_Impl->ResolveBase())
    SweepAbandonedScanFolders(m_Impl->Base);
}

void mitk::LongiTrack::ScanCache::UpdateWritingAhead(const std::vector<Timepoint>& order)
{
  m_Impl->Order = order;
}

void mitk::LongiTrack::ScanCache::StartWritingAhead()
{
  auto& impl = *m_Impl;

  if (Impl::WriteAhead::NotStarted != impl.WritingAhead)
    return;

  std::vector<Timepoint> missing;
  std::copy_if(impl.Order.begin(), impl.Order.end(), std::back_inserter(missing),
    [&impl](const Timepoint& timepoint) { return 0 == impl.Entries.count(timepoint.Node); });

  const auto why = impl.CheckRoom(missing);

  if (why.empty())
    impl.WritingAhead = Impl::WriteAhead::On;
  else
    impl.StopWritingAhead(why);
}

bool mitk::LongiTrack::ScanCache::WriteNextAhead()
{
  auto& impl = *m_Impl;

  if (impl.Stopped || Impl::WriteAhead::On != impl.WritingAhead)
    return false;

  const auto next = std::find_if(impl.Order.begin(), impl.Order.end(), [&impl](const Timepoint& timepoint)
    {
      return 0 == impl.Entries.count(timepoint.Node) && 0 == impl.FailedAhead.count(timepoint.Node);
    });

  if (impl.Order.end() == next)
    return false;

  const auto timepoint = *next;

  // Another process may have used the space since the start.
  const auto why = impl.CheckRoom({ timepoint });
  if (!why.empty())
  {
    impl.StopWritingAhead(why);
    return false;
  }

  const auto started = std::chrono::steady_clock::now();

  try
  {
    impl.CreateFolder();
  }
  catch (...)
  {
    // Every further write ahead would fail the same way.
    const auto what = Describe(std::current_exception());
    MITK_INFO << LogPrefix << "writing " << timepoint.Label << " (ahead) failed: " << what;
    impl.StopWritingAhead("the scan folder cannot be created: " + what);
    return false;
  }

  try
  {
    auto file = impl.Write(timepoint.Image, impl.Folder->GetPath());
    impl.Entries[timepoint.Node] = { timepoint, std::move(file) };
  }
  catch (...)
  {
    MITK_INFO << LogPrefix << "writing " << timepoint.Label << " (ahead) failed: " << Describe(std::current_exception());
    impl.FailedAhead.insert(timepoint.Node);
    return true;
  }

  MITK_INFO << LogPrefix << "wrote " << timepoint.Label << " (ahead) in " << SecondsSince(started);
  return true;
}

std::shared_ptr<const mitk::LongiTrack::ScanFile> mitk::LongiTrack::ScanCache::Get(const Timepoint& timepoint, const ProgressCallback& progress)
{
  auto& impl = *m_Impl;

  if (impl.Stopped)
    mitkThrowException(CancelledException) << "Scan files are no longer written.";

  const auto iter = impl.Entries.find(timepoint.Node);
  const bool replacing = impl.Entries.end() != iter;

  if (replacing && iter->second.Source.Image == timepoint.Image && timepoint.MTime <= iter->second.Source.MTime)
    return iter->second.File;

  const std::string reason = replacing ? "image changed" : "on demand";

  if (progress)
    progress("Preparing " + timepoint.Label + " for analysis");

  const auto started = std::chrono::steady_clock::now();
  std::shared_ptr<const ScanFile> file;

  try
  {
    impl.CreateFolder();
    file = impl.Write(timepoint.Image, impl.Folder->GetPath());
  }
  catch (...)
  {
    MITK_INFO << LogPrefix << "writing " << timepoint.Label << " (" << reason << ") failed: " << Describe(std::current_exception());
    throw;
  }

  impl.Entries[timepoint.Node] = { timepoint, file };
  MITK_INFO << LogPrefix << "wrote " << timepoint.Label << " (" << reason << ") in " << SecondsSince(started);
  return file;
}

void mitk::LongiTrack::ScanCache::Stop()
{
  m_Impl->Stopped = true;
}

void mitk::LongiTrack::ScanCache::Prepare(Backend& backend, const std::vector<std::pair<const DataNode*, const ScanFile*>>& scans,
  const ProgressCallback& progress)
{
  auto& prepared = m_Impl->Prepared;

  const bool allPrepared = std::all_of(scans.begin(), scans.end(), [&prepared](const auto& scan)
    {
      const auto iter = prepared.find(scan.first);
      return prepared.end() != iter && iter->second == scan.second->GetPath();
    });

  if (allPrepared)
    return;

  for (const auto& [node, file] : scans)
  {
    const auto iter = prepared.find(node);

    if (prepared.end() != iter && iter->second != file->GetPath())
    {
      backend.ReleaseScan(iter->second);
      prepared.erase(iter);
    }
  }

  std::vector<fs::path> paths;
  for (const auto& [node, file] : scans)
    paths.push_back(file->GetPath());

  backend.PrepareScans(paths, progress);

  for (const auto& [node, file] : scans)
    prepared[node] = file->GetPath();
}

void mitk::LongiTrack::ScanCache::ReleaseExcept(Backend& backend, const std::set<const DataNode*>& keep)
{
  auto& prepared = m_Impl->Prepared;

  for (auto iter = prepared.begin(); iter != prepared.end();)
  {
    if (keep.count(iter->first) > 0)
    {
      ++iter;
      continue;
    }

    backend.ReleaseScan(iter->second);
    iter = prepared.erase(iter);
  }
}

void mitk::LongiTrack::ScanCache::ForgetPrepared()
{
  m_Impl->Prepared.clear();
}
