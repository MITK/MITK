/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackScanCache_h
#define mitkLongiTrackScanCache_h

#include <mitkLongiTrackBackend.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkDataNode.h>
#include <mitkFileSystem.h>
#include <mitkImage.h>

#include <MitkLongiTrackExports.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief The order in which a session's timepoints are written ahead.
   *
   * The active pair's two timepoints first, then the later timepoints in
   * order, then the earlier ones, nearest first.
   *
   * \throw mitk::Exception if the case has no such pair.
   */
  MITKLONGITRACK_EXPORT std::vector<std::size_t> GetWriteAheadOrder(std::size_t numberOfTimepoints, std::size_t activePair);

  /** \brief The scan files of a session's timepoints, and which of them the backend holds.
   *
   * A file is written when Get() asks for it, or one at a time by
   * WriteNextAhead() once StartWritingAhead() found room on the temp drive
   * for all files not written yet. The files go into a ScanFolder under the
   * base directory; destroying the cache removes all files and the folder.
   *
   * All methods except Stop() are called on one thread, the session thread;
   * the cache does no locking of its own. Nodes only identify timepoints and
   * are never dereferenced. The cache keeps the images of its files alive,
   * and reads from them only what a write and its size estimate need.
   */
  class MITKLONGITRACK_EXPORT ScanCache
  {
  public:
    /** \brief A timepoint as the UI thread hands it over. */
    struct Timepoint
    {
      const DataNode* Node = nullptr;

      // Qualified, because the member's name would otherwise change the
      // meaning of Image within the struct, which GCC rejects.
      mitk::Image::ConstPointer Image;

      /** \brief The image's modification time, read after its time geometry was brought up to date. */
      itk::ModifiedTimeType MTime = 0;

      /** \brief How progress messages and the log name the timepoint, e.g. "TP2 2024-03-12". */
      std::string Label;
    };

    /** \brief Free bytes on the drive that holds the path. */
    using FreeSpaceQuery = std::function<std::uintmax_t(const fs::path& path)>;

    /** \brief Writes an image into a folder. */
    using Writer = std::function<std::shared_ptr<const ScanFile>(const Image* image, const fs::path& folder)>;

    /**
     * \param base Where the scan folder is created and abandoned scan
     *        folders are swept. Empty means IOUtil::GetTempPath(), determined
     *        on first use; if that fails, nothing is swept or written ahead,
     *        and Get() throws its error.
     * \param freeSpace Defaults to the available space that std::filesystem::space() reports.
     * \param writer Defaults to constructing a ScanFile.
     */
    explicit ScanCache(const fs::path& base = {}, FreeSpaceQuery freeSpace = {}, Writer writer = {});

    /** \brief Removes all files, then the folder. */
    ~ScanCache();

    ScanCache(const ScanCache&) = delete;
    ScanCache& operator=(const ScanCache&) = delete;

    /** \brief Removes the scan folders under the base directory that no running session owns. Never throws. */
    void SweepAbandonedFolders();

    /** \brief Sets the order in which timepoints are written ahead, after a pair switch or changed timepoints. */
    void UpdateWritingAhead(const std::vector<Timepoint>& order);

    /** \brief Turns writing ahead on, if the temp drive has room for every file of the order not written yet.
     *
     * Only the first call has an effect. If the files do not fit, nothing is
     * written ahead for the rest of the cache's life, and the reason is
     * logged.
     */
    void StartWritingAhead();

    /** \brief Writes the next timepoint of the order that has no file.
     *
     * Before each file the room is checked again; without room, writing
     * ahead stops for the rest of the cache's life. A timepoint whose write
     * failed is not written ahead again; Get() writes it. A timepoint whose
     * image changed after its file was written is left to Get(), too.
     *
     * \return False if there is nothing more to write ahead, writing ahead
     *         is off, or the cache was stopped.
     */
    bool WriteNextAhead();

    /** \brief The timepoint's scan file, written now if there is none or the image changed since.
     *
     * Reports "Preparing <label> for analysis" through the callback before
     * it writes.
     *
     * \throw CancelledException once Stop() was called.
     * \throw mitk::Exception if the write fails; the next Get() tries again.
     */
    std::shared_ptr<const ScanFile> Get(const Timepoint& timepoint, const ProgressCallback& progress);

    /** \brief Ends the cache's writing; may be called on any thread.
     *
     * A write in flight completes. From then on, Get() throws
     * CancelledException and WriteNextAhead() returns false.
     */
    void Stop();

    /** \brief Makes the backend hold every scan of a call before the call.
     *
     * A node whose file is not the one the backend prepared, because it was
     * written anew, counts as unprepared; its old file is released first.
     */
    void Prepare(Backend& backend, const std::vector<std::pair<const DataNode*, const ScanFile*>>& scans,
      const ProgressCallback& progress);

    /** \brief Releases every prepared scan except those of the given nodes. */
    void ReleaseExcept(Backend& backend, const std::set<const DataNode*>& keep);

    /** \brief A different backend holds none of the scans the previous one prepared. */
    void ForgetPrepared();

  private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
  };
}

#endif
