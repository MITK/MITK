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
   * Each column has two point sets:
   * - the confirmed set (yellow, no interaction): Prompted and Accepted points;
   * - the editable set (cyan): Proposed points and unlocked Prompted points,
   *   which can be dragged.
   *
   * A point's id is its lesion's number, and every point reads "L<n>". The
   * focused lesion's point is selected. Points are never removed by
   * interaction.
   *
   * In Prompt mode a click on the baseline adds a lesion. In Place mode a
   * click on the follow-up places the focused lesion's point, after which the
   * mode ends. Both modes take the exclusive interaction slot, so arming a
   * Segmentation tool ends them, and starting them disarms the tool.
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
      Prompt,
      Place
    };

    explicit PointSetInteraction(Case* aCase, QObject* parent = nullptr);

    /** \brief Removes the point set nodes from the data storage. */
    ~PointSetInteraction() override;

    std::size_t GetPair() const;
    void SetPair(std::size_t pair);

    std::optional<LesionUID> GetFocusedLesion() const;
    void SetFocusedLesion(const std::optional<LesionUID>& lesion);

    Mode GetMode() const;

    /** \brief Place needs a focused lesion without proposal on the follow-up.
     *  \throw mitk::LongiTrack::InvalidActionException otherwise. */
    void SetMode(Mode mode);

    /** \brief The confirmed and the editable set of a column. */
    std::vector<DataNode*> GetNodes(Column column) const;

    /** \brief Rebuilds the points from the case. */
    void Update();

  signals:
    void ModeChanged(Mode mode);

    /** \brief A click in Prompt mode created this lesion. */
    void LesionPrompted(const QString& lesion);

    /** \brief An edit could not be applied to the case and was reverted. */
    void ActionFailed(const QString& message);

  private:
    struct ColumnSets
    {
      DataNode::Pointer Confirmed;
      DataNode::Pointer Editable;
      PointSetDataInteractor::Pointer Interactor;
      unsigned long Observer = 0;
    };

    void CreateColumn(Column column);
    void ConfigureInteractors();
    void OnPointAdded(Column column);
    void OnPointMoved(Column column);
    void FlushMoves();
    std::size_t TimepointOf(Column column) const;
    std::optional<LesionUID> LesionOfNumber(unsigned int number) const;

    Case* m_Case;
    std::size_t m_Pair = 0;
    std::optional<LesionUID> m_FocusedLesion;
    Mode m_Mode = Mode::None;
    ExclusiveInteraction::Claim m_Claim;
    std::array<ColumnSets, 2> m_Columns;
    bool m_Updating = false;
    std::map<std::pair<Column, unsigned int>, Point3D> m_PendingMoves;
    bool m_FlushScheduled = false;
  };
}

#endif
