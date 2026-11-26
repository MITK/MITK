/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackActiveCase_h
#define QmitkLongiTrackActiveCase_h

#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackPointSetInteraction.h>
#include <mitkLongiTrackSession.h>
#include <mitkLongiTrackVolumes.h>
#include <mitkLongiTrackWorkerBackend.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <memory>
#include <optional>
#include <utility>

class QThread;

class QmitkLongiTrackCellNotices;
class QmitkMxNMultiWidget;

/** \brief The case the LongiTrack views work on, and what they share about it.
 *
 * One case is active at a time. With it go its session, its interaction
 * point sets, its volumes, the active pair and the focused lesion. While the
 * tracking display is open, it shows the active pair: whenever the case, its
 * timepoints, the pair or the display's layout change, the display is bound
 * again, its cells are refitted, and the display jumps to the focused lesion.
 * The refit comes first, because it puts the crosshair back on the plane's
 * centre.
 *
 * A window of either display that does not show the focused lesion at a
 * point of its own says why, see mitk::LongiTrack::GetCellNotice(). The
 * exploration display also veils the windows where the lesion has no state;
 * the tracking display never does, as the pair's work, such as prompting
 * new lesions, goes on in its windows.
 */
class QmitkLongiTrackActiveCase : public QObject
{
  Q_OBJECT

public:
  QmitkLongiTrackActiveCase();
  ~QmitkLongiTrackActiveCase() override;

  /** \brief Makes the case active, closing the previous one. */
  void Open(std::unique_ptr<mitk::LongiTrack::Case> aCase);
  void Close();

  mitk::LongiTrack::Case* GetCase() const;
  mitk::LongiTrack::Session* GetSession() const;
  mitk::LongiTrack::PointSetInteraction* GetPointSets() const;
  mitk::LongiTrack::Volumes* GetVolumes() const;

  std::size_t GetPair() const;

  /** \throw mitk::LongiTrack::CaseBusyException while a backend call runs. */
  void SetPair(std::size_t pair);

  std::optional<mitk::LongiTrack::LesionUID> GetFocusedLesion() const;

  /** \brief Focuses the lesion and jumps the tracking and exploration displays to it. */
  void SetFocusedLesion(const std::optional<mitk::LongiTrack::LesionUID>& lesion,
    mitk::LongiTrack::JumpMode mode = mitk::LongiTrack::JumpMode::Centre);

  /** \brief Jumps the displays to the focused lesion again, for its changed points or masks; SetFocusedLesion() does
   *  not jump for the lesion that has the focus already. */
  void JumpToFocusedLesion(mitk::LongiTrack::JumpMode mode = mitk::LongiTrack::JumpMode::Centre);

  /** \brief The backend every case's session uses; it outlives the cases.
   *  \throw mitk::LongiTrack::CaseBusyException while a backend call runs. */
  void SetBackend(std::shared_ptr<mitk::LongiTrack::Backend> backend);
  std::shared_ptr<mitk::LongiTrack::Backend> GetBackend() const;

  /** \brief Connects to the backend the preferences name, in the background, unless there is a backend or a connect
   *  runs. ConnectionChanged() tells when it starts and ends, ConnectFailed() why it failed. */
  void Connect();

  /** \brief Ends a connect that runs; there is no backend afterwards. */
  void CancelConnect();

  bool IsConnecting() const;

  /** \brief The backend a running connect connects to. */
  std::optional<mitk::LongiTrack::ConnectionSettings> GetConnectingTo() const;

  /** \brief Drops the backend, which ends its client, and ends a connect that runs.
   *  \throw mitk::LongiTrack::CaseBusyException while a backend call runs. */
  void Disconnect();

  /** \brief Brings the backend in line with changed preferences.
   *
   * A new model location applies to later calls; the backend loads the
   * model anew with the next one. A new host, port or key drops the
   * connection and, if LongiTrack connects on its own, connects anew. Both
   * wait while a backend call or a connect runs, and apply after its end.
   */
  void ApplyBackendPreferences();

  /** \brief The tracking editor's display while it is open, otherwise null. */
  void SetTrackingDisplay(QmitkMxNMultiWidget* display);
  QmitkMxNMultiWidget* GetTrackingDisplay() const;

  /** \brief The exploration editor's display while it is open, otherwise null.
   *
   * It shows every timepoint in a cell of its own; its layout follows the
   * number of timepoints. */
  void SetExplorationDisplay(QmitkMxNMultiWidget* display);
  QmitkMxNMultiWidget* GetExplorationDisplay() const;

  /** \brief Shows the active pair in the tracking display again: gives it the cells the preferences ask for, binds it,
   *  refits its cells, and jumps to the focused lesion. For after something else moved its cells, or the preferences
   *  changed. */
  void Rebind();

  /** \brief The lesion and timepoint of the decision plate the tracking display shows, or none. The tracking
   *  display then shows no notice for that lesion in that timepoint's column, as the plate carries its line, see
   *  GetPlateNoticeLine(). The subject stays until the next call; a changed one refreshes the notices. */
  void SetPlateSubject(const std::optional<std::pair<mitk::LongiTrack::LesionUID, std::size_t>>& subject);

  /** \brief The focused lesion's notice on the timepoint as a line under the decision plate's note; empty without a
   *  notice, and for kinds without a plate line (BeforeStart, AfterEnd, NotPropagated), which never meet a plate. */
  QString GetPlateNoticeLine(std::size_t timepoint) const;

signals:
  /** \brief Another case is active, or none. */
  void CaseChanged();

  /** \brief The active case was closed for a reason the user must learn. */
  void CaseClosed(const QString& reason);

  void PairChanged();
  void FocusChanged();
  void TrackingDisplayChanged();
  void ExplorationDisplayChanged();

  /** \brief A connect started or ended, or the backend changed. */
  void ConnectionChanged();

  /** \brief Sent before ConnectionChanged() when a connect failed; the message is for the user. */
  void ConnectFailed(const QString& message);

private:
  /** Aborts a running connect and waits for its end; its outcome is dropped. */
  void StopConnecting();

  std::vector<mitk::LongiTrack::DisplayColumn> GetColumns() const;
  std::vector<mitk::LongiTrack::DisplayColumn> GetExplorationColumns() const;
  void RebindExploration();

  /** \brief Puts the focused lesion's notices into the open displays, or clears them. Never throws: the case
   *  changes while the focus still names a lesion that is gone. */
  void RefreshNotices();

  /** \brief The focused lesion's notice in the window of the timepoint. */
  QString GetNoticeText(const mitk::LongiTrack::CellNotice& notice, std::size_t timepoint) const;

  std::unique_ptr<mitk::LongiTrack::Session> m_Session;
  std::unique_ptr<mitk::LongiTrack::PointSetInteraction> m_PointSets;
  std::unique_ptr<mitk::LongiTrack::Volumes> m_Volumes;
  std::shared_ptr<mitk::LongiTrack::Backend> m_Backend;

  /** The backend of a running connect, and the thread it connects on; both null otherwise. */
  std::shared_ptr<mitk::LongiTrack::WorkerBackend> m_Connecting;
  QThread* m_ConnectThread = nullptr;

  /** Preferences changed while a call or a connect ran. */
  bool m_PreferencesPending = false;

  std::size_t m_Pair = 0;
  std::optional<mitk::LongiTrack::LesionUID> m_FocusedLesion;
  QPointer<QmitkMxNMultiWidget> m_Display;
  bool m_ApplyingLayout = false;
  QMetaObject::Connection m_LayoutConnection;
  QPointer<QmitkMxNMultiWidget> m_ExplorationDisplay;
  QMetaObject::Connection m_ExplorationLayoutConnection;

  std::unique_ptr<QmitkLongiTrackCellNotices> m_TrackingNotices;
  std::unique_ptr<QmitkLongiTrackCellNotices> m_ExplorationNotices;
  std::optional<std::pair<mitk::LongiTrack::LesionUID, std::size_t>> m_PlateSubject;
};

#endif
