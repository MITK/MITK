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

#include <QObject>
#include <QThread>

#include <functional>
#include <memory>

namespace mitk::LongiTrack
{
  /** \brief Works on a case with a backend, without blocking the UI.
   *
   * Backend calls run one at a time on a thread the session owns. Writing a
   * timepoint's scan file and converting points through it happen there,
   * too. Results are applied to the case on the UI thread when the call
   * returns.
   *
   * While a call runs, the session is busy, and so is its case: every action
   * that would change the case throws mitk::LongiTrack::CaseBusyException,
   * including a pair switch. Navigation stays possible. If a node of the case
   * leaves the data storage, or the case becomes invalid, during a call, the
   * call's result is discarded on return and the session closes; without a
   * call it closes at once.
   *
   * All methods are called on the UI thread.
   */
  class MITKLONGITRACK_EXPORT Session : public QObject
  {
    Q_OBJECT

  public:
    explicit Session(std::unique_ptr<Case> aCase, QObject* parent = nullptr);

    /** \brief Cancels a running call and waits for it to return. */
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
     * Confirming overwrites of manual edits is up to the caller. After a
     * cancel, the masks computed so far are applied.
     */
    void Segment(const std::vector<SegmentationRequest>& requests);

    /** \brief Stops waiting for the running call. */
    void Cancel();

  signals:
    void BusyChanged(bool busy);

    /** \brief The newest progress message of the running call. */
    void Progress(const QString& message);

    /** \brief Propagate's outcomes are in the case; Re-propagate does not send it. */
    void Propagated();

    /** \brief The masks of a Segment call are in the case, as far as they could be transferred. */
    void Segmented();

    void Failed(const QString& message);

    void Closed(const QString& reason);

  private:
    using Finisher = std::function<void()>;

    /** Runs on the session thread and returns what to do on the UI thread. */
    using Job = std::function<Finisher()>;

    struct ScanCache;

    void EnsureUsable() const;
    void EnsureBackend() const;
    void Start(Job job);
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
    QThread m_Thread;
    QObject* m_Worker;
  };
}

#endif
