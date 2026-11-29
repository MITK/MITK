/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackDecisionPlates_h
#define QmitkLongiTrackDecisionPlates_h

#include <MitkLongiTrackExports.h>

#include <QmitkLongiTrackDecisionPlate.h>
#include <mitkLongiTrackDisplay.h>

#include <QDeadlineTimer>
#include <QObject>
#include <QPointer>

#include <map>
#include <optional>
#include <vector>

class QmitkMxNMultiWidget;
class QShortcut;

/** \brief The decision plate of the tracking display, and the keys of its options.
 *
 * The plate stands in the primary cell of the decision's column. A new layout
 * rebuilds the cells, and the plate with them.
 *
 * An option's key acts exactly while it shows on the plate: while the
 * keyboard focus is inside one of the shortcut scopes and the plate offers
 * its options. While Shift is held, which announces a Shift+click that sets
 * the point, and while the point is dragged, the plate is a ghost.
 */
class MITKLONGITRACK_EXPORT QmitkLongiTrackDecisionPlates : public QObject
{
  Q_OBJECT

public:
  struct Decision
  {
    mitk::LongiTrack::Column Column = mitk::LongiTrack::Column::Followup;
    std::size_t Timepoint = 0;
    QString Lesion;
    QColor Color;
    QString Title;
    std::vector<QmitkLongiTrackDecisionPlate::Option> Options;
    QString Note;

    /** The point the plate stands beside; without one, it docks in the window's corner. */
    std::optional<mitk::Point3D> Anchor;

    /** The corners of the lesion's mask on the timepoint, see mitk::LongiTrack::GetMaskCorners(); a plate beside the
     *  point keeps clear of them. */
    std::vector<mitk::Point3D> MaskCorners;

    /** The distance from the plane within which the point is drawn, in mm. */
    double VisibleDistance = 4.0;
  };

  /** \param display The tracking display.
   *  \param shortcutScopes The widgets inside which the keyboard focus makes the keys act.
   *  \param parent The Qt parent. */
  QmitkLongiTrackDecisionPlates(QmitkMxNMultiWidget* display, const std::vector<QWidget*>& shortcutScopes, QObject* parent = nullptr);
  ~QmitkLongiTrackDecisionPlates() override;

  /** \brief None removes the plate.
   *
   * A new lesion or timepoint ignores clicks for a moment, so that a second
   * click does not decide the next lesion, too: the walk centres every
   * lesion, so the next plate appears where the last one was.
   */
  void SetDecision(const std::optional<Decision>& decision);

  /** \brief The plate's opacity as a ghost, 0 to 1; at 0 it is hidden then. */
  void SetGhostOpacity(double opacity);

  /** \brief The point is being moved; see QmitkLongiTrackDecisionPlate::NotePointDrag(). */
  void NotePointDrag();

  /** \brief The plate unless its form is Hidden, or null: a panel, a compact plate or a chip. It can still be out of
   *  sight, during a drag in its window, as a ghost at opacity 0, or while the display is covered. Exposed for
   *  verification. */
  QmitkLongiTrackDecisionPlate* GetShownPlate() const;

  bool AreKeysActive() const;

signals:
  void ActionTriggered(mitk::LongiTrack::LesionAction action, std::size_t timepoint);

  /** \brief The chip was clicked: the column should show the decision's point again. */
  void ReturnRequested(std::size_t timepoint);

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  QmitkRenderWindow* RenderWindowOf(mitk::LongiTrack::Column column) const;

  void EnsurePlate();
  void ApplyDecision();
  void RemovePlate();
  void Choose();
  void UpdateKeys();
  void SetShiftHeld(bool held);
  void Trigger(mitk::LongiTrack::LesionAction action);

  QPointer<QmitkMxNMultiWidget> m_Display;
  std::vector<QPointer<QWidget>> m_Scopes;
  std::optional<Decision> m_Decision;
  QPointer<QmitkLongiTrackDecisionPlate> m_Plate;
  std::map<std::pair<std::size_t, mitk::LongiTrack::LesionAction>, QPointer<QShortcut>> m_Shortcuts;
  QDeadlineTimer m_DisarmedUntil;
  double m_GhostOpacity = 0.2;
  bool m_ShiftHeld = false;
  bool m_KeysActive = false;
};

#endif
