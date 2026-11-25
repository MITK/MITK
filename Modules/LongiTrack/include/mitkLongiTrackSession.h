/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackSession_h
#define mitkLongiTrackSession_h

#include <mitkLongiTrackBackend.h>
#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackQuality.h>

#include <mitkProgressTask.h>

#include <QObject>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace mitk::LongiTrack
{
  class ScanCache;

  /** \brief Works on a case with a backend, without blocking the UI.
   *
   * Backend calls run one at a time on a thread the session owns.
   * Scan files are written there, too, and points are converted through
   * them: once a backend is set, all files are written ahead, one per job
   * between calls, if the temp drive has room, active pair first;
   * otherwise a call writes the files it needs. Results are applied to
   * the case on the UI thread when the call returns. Each call shows as a
   * cancelable mitk::ProgressTask, named by its latest progress message;
   * cancelling the task is a Cancel().
   *
   * While a call runs, the session is busy, and so is its case: every action
   * that would change the case throws mitk::LongiTrack::CaseBusyException,
   * including a pair switch. Navigation stays possible. If a node of the case
   * leaves the data storage, or the case becomes invalid, during a call, the
   * call is cancelled, its result is discarded and the session closes when it
   * returns; without a call it closes at once.
   *
   * All methods are called on the UI thread.
   */
  class MITKLONGITRACK_EXPORT Session : public QObject
  {
    Q_OBJECT

  public:
    explicit Session(std::unique_ptr<Case> aCase, QObject* parent = nullptr);

    /** \brief Ends a running call through Backend::Abort() and waits for the session's thread to end.
     *
     * Between calls, a release the backend may still run is cancelled
     * instead. A scan file being written is finished first; no further one
     * is started.
     */
    ~Session() override;

    Case* GetCase() const;

    /** \brief Without a backend, every call that needs one throws mitk::LongiTrack::Exception. */
    void SetBackend(std::shared_ptr<Backend> backend);
    bool HasBackend() const;

    /** \brief Applies to calls started later. */
    void SetQuality(Quality quality);
    Quality GetQuality() const;

    /** \brief The model location the backend was initialized with, recorded with every mask. */
    void SetModelLocation(const std::string& modelLocation);

    bool IsBusy() const;

    /** \brief A closed session does nothing anymore; its owner discards it. */
    bool IsClosed() const;

    std::size_t GetActivePair() const;

    /** \brief Switches the pair; the backend releases each scan that leaves the pair. */
    void SetActivePair(std::size_t pair);

    /** \brief Propagates every lesion of the active pair that Case::GetPropagationInputs() lists. */
    void Propagate();

    /** \brief Propagates one lesion again; see Case::CanRepropagate(). */
    void Repropagate(const LesionUID& lesion);

    /** \brief Segments the requests one after another.
     *
     * Confirming overwrites of manual edits is up to the caller. A request
     * the backend rejects is skipped, and the others go on. After a cancel or
     * any other failure, the masks computed so far are applied; Failed()
     * reports the rejections and the failure.
     */
    void Segment(const std::vector<SegmentationRequest>& requests);

    /** \brief Cancels the running call.
     *
     * A backend method running now ends, and the call starts no further one.
     * A scan file being written is finished first.
     */
    void Cancel();

  signals:
    void BusyChanged(bool busy);

    /** \brief The newest progress message of the running call. */
    void Progress(const QString& message);

    /** \brief Propagate's outcomes are in the case; Re-propagate does not send it. */
    void Propagated();

    /** \brief Re-propagate's outcome for the lesion is in the case. */
    void Repropagated(const QString& lesion);

    /** \brief The masks of a Segment call are in the case, as far as they could be transferred. */
    void Segmented();

    void Failed(const QString& message);

    void Closed(const QString& reason);

  private:
    using Finisher = std::function<void()>;

    /** Runs on the session thread and returns what to do on the UI thread. */
    using Job = std::function<Finisher()>;

    void EnsureUsable() const;
    void EnsureBackend() const;

    /** Makes the session busy and shows the call as a cancelable task named "LongiTrack: <name>". */
    void Start(const std::string& name, Job job);

    /** Runs a job on the session thread that is not a call: it makes nothing busy and has no finisher. */
    void Post(std::function<void()> job);

    void ScheduleWritingAhead(bool start);

    /** On the session thread: queues the next write-ahead job unless one is queued. */
    void ContinueWritingAhead();

    /** On the session thread: throws CancelledException once the running call was cancelled. */
    void ThrowIfCancelled() const;

    void Finish(const Finisher& finisher, std::exception_ptr error);
    void Close(const QString& reason);
    void OnNodeRemoved(const DataNode* node);
    void CloseOrDiscard(const QString& reason);
    void StartPropagation(const std::vector<PropagationInput>& inputs, bool announce);
    ProgressCallback MakeProgressCallback();

    std::unique_ptr<Case> m_Case;
    std::shared_ptr<Backend> m_Backend;
    std::shared_ptr<ScanCache> m_ScanCache;
    Quality m_Quality = Quality::Balanced;
    std::string m_ModelLocation;
    std::size_t m_ActivePair = 0;
    bool m_Busy = false;
    bool m_Closed = false;
    QString m_DiscardReason;

    // Touched on the session thread only.
    bool m_WriteAheadQueued = false;

    // The backend sees a cancel only during one of its methods; this keeps
    // it for the rest of the call, e.g. while the call waits behind a file
    // being written ahead.
    std::atomic<bool> m_CancelRequested{ false };

    /** The running call as the Workbench shows it. Touched on the UI thread only. */
    std::optional<ProgressTask> m_Task;

    /** A task's cancel is a flag nobody pushes; this polls it while a call runs. */
    QTimer m_CancelPoll;

    QThread m_Thread;
    QObject* m_Worker;
  };
}

#endif
