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

#include <QObject>
#include <QPointer>

#include <memory>
#include <optional>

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

  /** \brief The backend every case's session uses; it outlives the cases.
   *  \throw mitk::LongiTrack::CaseBusyException while a backend call runs. */
  void SetBackend(std::shared_ptr<mitk::LongiTrack::Backend> backend);
  std::shared_ptr<mitk::LongiTrack::Backend> GetBackend() const;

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

signals:
  /** \brief Another case is active, or none. */
  void CaseChanged();

  /** \brief The active case was closed for a reason the user must learn. */
  void CaseClosed(const QString& reason);

  void PairChanged();
  void FocusChanged();
  void TrackingDisplayChanged();
  void ExplorationDisplayChanged();

private:
  std::vector<mitk::LongiTrack::DisplayColumn> GetColumns() const;
  std::vector<mitk::LongiTrack::DisplayColumn> GetExplorationColumns() const;
  void RebindExploration();
  void JumpToFocusedLesion(mitk::LongiTrack::JumpMode mode = mitk::LongiTrack::JumpMode::Centre);

  std::unique_ptr<mitk::LongiTrack::Session> m_Session;
  std::unique_ptr<mitk::LongiTrack::PointSetInteraction> m_PointSets;
  std::unique_ptr<mitk::LongiTrack::Volumes> m_Volumes;
  std::shared_ptr<mitk::LongiTrack::Backend> m_Backend;
  std::size_t m_Pair = 0;
  std::optional<mitk::LongiTrack::LesionUID> m_FocusedLesion;
  QPointer<QmitkMxNMultiWidget> m_Display;
  bool m_ApplyingLayout = false;
  QMetaObject::Connection m_LayoutConnection;
  QPointer<QmitkMxNMultiWidget> m_ExplorationDisplay;
  QMetaObject::Connection m_ExplorationLayoutConnection;
};

#endif
