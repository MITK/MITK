/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackPointSetInteraction_h
#define mitkLongiTrackPointSetInteraction_h

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackDisplay.h>

#include <mitkDisplayActionEventBroadcast.h>
#include <mitkExclusiveInteraction.h>
#include <mitkPointSet.h>
#include <mitkPointSetDataInteractor.h>

#include <QObject>

#include <array>
#include <map>
#include <optional>

namespace mitk::LongiTrack
{
  /** \brief Shows the active pair's lesion points and turns edits of them into case actions.
   *
   * The points are display and interaction nodes only. They are rebuilt from
   * the case's labels whenever the case changes, so they are never saved.
   * Each column has two point sets and a focus marker:
   * - the confirmed set (yellow, no interaction): Prompted and Accepted points,
   *   except those a current mask covers, because the mask then shows the
   *   lesion, unless SetShowPointsUnderMasks() asks for them;
   * - the editable set (cyan): Proposed points, points the user set for a
   *   NoProposal entry, unlocked Prompted points, and Accepted points under
   *   review (see Case::IsUnderReview()), which can be dragged;
   * - the focus marker (no interaction): the focused lesion's point, selected,
   *   while one of the sets shows it.
   *
   * A point's id is its lesion's number, and every point of the two sets
   * reads "L<n>". Only the editable set's interactor selects points: it
   * selects the point under the pointer and drags the selected ones, which is
   * why the focus has a marker of its own. A move the case refuses unselects
   * them to end the drag, and a case change that changes the set's points
   * rebuilds it unselected. Points are never removed by interaction.
   *
   * In Prompt mode a click on the baseline adds a lesion. The mode takes the
   * exclusive interaction slot, so arming a Segmentation tool ends it, and
   * starting it disarms the tool; like a tool, it keeps left clicks from
   * moving the crosshair. If the armed tool keeps the slot, for example
   * because the user keeps its unconfirmed results, the mode stays None.
   * Outside a mode, a Shift+click in a column whose timepoint holds an
   * editable point of the focused lesion, or its NoProposal entry without a
   * point yet, sets the lesion's point to the click, so plain clicks keep
   * navigating.
   *
   * While another component holds the exclusive interaction slot, for
   * example an armed Segmentation tool, the editable sets take no hover,
   * press or Shift+click, so the tool gets them.
   *
   * The point set nodes are helper objects with a global "visible" false, so
   * other editors do not show them. They are in the data storage from
   * construction on; DisplayColumn::ExtraNodes takes them per column.
   */
  class MITKLONGITRACK_EXPORT PointSetInteraction : public QObject
  {
    Q_OBJECT

  public:
    enum class Mode
    {
      None,
      Prompt
    };

    explicit PointSetInteraction(Case* aCase, QObject* parent = nullptr);

    /** \brief Removes the point set nodes from the data storage. */
    ~PointSetInteraction() override;

    void SetPair(std::size_t pair);

    void SetFocusedLesion(const std::optional<LesionUID>& lesion);

    /** \brief Whether confirmed points show also while a current mask covers them; off by default. A change
     *  rebuilds both columns. */
    void SetShowPointsUnderMasks(bool show);

    Mode GetMode() const;
    void SetMode(Mode mode);

    /** \brief The confirmed set, the editable set and the focus marker of a column, in this order, which is also the
     *  order they stack in the display: the focus marker on top. */
    std::vector<DataNode*> GetNodes(Column column) const;

    /** \brief Rebuilds the points from the case. */
    void Update();

  signals:
    void ModeChanged(Mode mode);

    /** \brief A click in Prompt mode created this lesion. */
    void LesionPrompted(const QString& lesion);

    /** \brief An edit could not be applied to the case and was reverted. */
    void ActionFailed(const QString& message);

    /** \brief The user drags an editable point; sent on every move of the drag. */
    void PointDragged();

  private:
    struct ColumnSets
    {
      DataNode::Pointer Confirmed;
      DataNode::Pointer Editable;
      DataNode::Pointer Focus;
      PointSetDataInteractor::Pointer Interactor;
      std::string EventConfig;
      unsigned long Observer = 0;
    };

    void CreateColumn(Column column);
    void ConfigureInteractors();

    /** \brief Whether a Shift+click in the column sets the focused lesion's point: the column's timepoint holds an
     *  editable point of it, or its NoProposal entry without one. */
    bool HasEditableFocus(Column column) const;

    void OnPointAdded(Column column);
    void OnPointMoved(Column column);
    void FlushMoves();
    std::size_t TimepointOf(Column column) const;
    std::optional<LesionUID> LesionOfNumber(unsigned int number) const;

    Case* m_Case;
    std::size_t m_Pair = 0;
    std::optional<LesionUID> m_FocusedLesion;
    bool m_ShowPointsUnderMasks = false;
    Mode m_Mode = Mode::None;
    ExclusiveInteraction::Claim m_Claim;
    DisplayActionEventBroadcast::LeftButtonBlock m_LeftButtonBlock;
    std::array<ColumnSets, 2> m_Columns;
    bool m_Updating = false;
    std::map<std::pair<Column, unsigned int>, Point3D> m_PendingMoves;
    bool m_FlushScheduled = false;
  };
}

#endif
