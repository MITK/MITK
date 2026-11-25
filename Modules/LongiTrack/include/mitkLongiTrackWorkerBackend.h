/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackWorkerBackend_h
#define mitkLongiTrackWorkerBackend_h

#include <mitkLongiTrackBackend.h>

#include <mitkPythonWorker.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief Where the backend runs and how this workstation authenticates. */
  struct ConnectionSettings
  {
    std::string Host;
    int Port = 8765;

    /** \brief The Ed25519 private key file in PEM format. */
    fs::path PrivateKeyFile;

    bool operator==(const ConnectionSettings&) const = default;
  };

  /** \brief The model the backend was initialized with. */
  struct ModelInfo
  {
    /** \brief As the model's dataset names it. */
    std::string Name;

    /** \brief The model's folder on the backend. */
    std::string Folder;

    /** \brief Where the backend runs the model, e.g. "cuda" or "cpu". */
    std::string Device;
  };

  /** \brief The LongiTrack backend through its Python client, which runs in a mitk::PythonWorker.
   *
   * A call except ReleaseScan() starts a worker and connects it when there
   * is none. Connect() does so up front, replacing a running worker, so that
   * an unreachable or incompatible backend shows before the first call. The
   * backend's model is initialized before the first call that needs it, and
   * again after SetModelLocation() changed the location, but never after a
   * cancel: every initialize rebuilds the backend's engine and clears what
   * all its clients had loaded.
   *
   * A session the backend no longer knows, after an idle expiry or a server
   * restart, is opened anew once per call, and the call's scans are uploaded
   * and loaded again. If the worker ended, the next call except ReleaseScan()
   * starts a new one, which connects and initializes anew.
   *
   * To keep the backend's scan cache small, it holds the scans of the latest
   * preparation only, plus those a later call loads on demand.
   */
  class MITKLONGITRACK_EXPORT WorkerBackend : public Backend
  {
  public:
    /**
     * \param python The interpreter of the client's environment.
     * \param cacheFolder Where the client's package creates its cache folders.
     * \param settings The backend to connect to.
     * \param extraModules Run before the worker module, e.g. a stand-in for the client in tests.
     */
    WorkerBackend(const fs::path& python, const fs::path& cacheFolder, const ConnectionSettings& settings,
      const std::vector<PythonWorker::Module>& extraModules = {});

    ~WorkerBackend() override;

    /** \brief Starts the worker and opens a session on the backend; does not initialize the model.
     *
     * \throw mitk::LongiTrack::ConnectionException if the backend cannot be reached or rejects the key.
     * \throw mitk::LongiTrack::IncompatibleBackendException if the server speaks another protocol.
     * \throw mitk::LongiTrack::CancelledException if cancelled.
     */
    void Connect(const ProgressCallback& progress);

    /** \brief Ends the session on the backend, best effort. */
    void Close();

    const ConnectionSettings& GetSettings() const;

    /** \brief Empty means the backend's default; applies from the next call on. May be called from any thread. */
    void SetModelLocation(const std::string& location);

    /** \brief The model of the latest initialize; empty before, and after one that was cancelled or ran in a worker
     *  that has ended. May be called from any thread. */
    std::optional<ModelInfo> GetModelInfo() const;

    void PrepareScans(const std::vector<fs::path>& scans, const ProgressCallback& progress) override;

    std::vector<PointProposal> Propagate(const fs::path& baseline, const fs::path& followup,
      const std::vector<ScanIndex>& points, const ScanShape& followupShape, std::optional<unsigned int> refinementSteps,
      const ProgressCallback& progress) override;

    /** \brief The worker writes each mask into shared memory of its scan's full grid; the result holds the box
     *  of its bounds, copied out on the calling thread, which also releases the shared memory. */
    TrackResult Track(const fs::path& baseline, const ScanShape& baselineShape, const ScanIndex& baselinePoint,
      const fs::path& followup, const ScanShape& followupShape, const ScanIndex& followupPoint, bool segmentBaseline,
      bool disableTestTimeAugmentation, const ProgressCallback& progress) override;

    void ReleaseScan(const fs::path& scan) override;

    void Cancel() override;

    /** \brief Ends the worker, and with it the call; the next call starts a new worker. */
    void Abort() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
  };
}

#endif
