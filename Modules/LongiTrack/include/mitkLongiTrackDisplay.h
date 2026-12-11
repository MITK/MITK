/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackDisplay_h
#define mitkLongiTrackDisplay_h

#include <mitkLongiTrackCase.h>

#include <nlohmann/json.hpp>

#include <QPointF>
#include <QRect>
#include <QString>

#include <array>
#include <optional>
#include <vector>

class QmitkMxNMultiWidget;

namespace mitk
{
  class BaseGeometry;
  class BaseRenderer;
  class PlaneGeometry;
}

namespace mitk::LongiTrack
{
  /** \brief The columns of the tracking editor: the active pair's baseline and follow-up. */
  enum class Column
  {
    Baseline,
    Followup
  };

  /** \brief The cells of a tracking column: the large primary cell, and the two cells under it. */
  enum class CellRole
  {
    Primary,
    FirstSub,
    SecondSub
  };

  /** \brief What a tracking cell shows: a plane, or 3D. */
  enum class CellView
  {
    Axial,
    Sagittal,
    Coronal,
    ThreeD
  };

  /** \brief What the cells of both tracking columns show. */
  struct MITKLONGITRACK_EXPORT TrackingArrangement
  {
    /** A plane. The column's crosshair and the decision plate live in this cell. */
    CellView Primary = CellView::Axial;

    CellView FirstSub = CellView::Sagittal;
    CellView SecondSub = CellView::Coronal;

    /** Whether 3D cells volume-render the image; costly for large images. */
    bool VolumeRendering = false;

    CellView GetView(CellRole role) const;

    bool operator==(const TrackingArrangement&) const = default;
  };

  /** \brief The two planes other than the given one, in the order axial, sagittal, coronal. */
  MITKLONGITRACK_EXPORT std::array<CellView, 2> GetOtherPlanes(CellView primary);

  /** \brief The plane of the image's slices as stored: the plane its first two index axes span, named by the world
   *  axis closest to its third. */
  MITKLONGITRACK_EXPORT CellView GetSliceView(const BaseGeometry& geometry);

  /** \brief The full window id of a tracking cell, "<widgetName>__bl_primary" and so on. */
  MITKLONGITRACK_EXPORT QString GetTrackingWindowId(const QString& widgetName, Column column, CellRole role);

  /** \brief The layout document of the tracking editor.
   *
   * Two columns of equal width, each with a large primary cell over the two
   * sub cells, all as the arrangement says. Selection, slice and crosshair
   * are linked within a column; zoom, windowing and colormap across the 2D cells
   * of both columns, zoom across the 3D cells. The selection groups show no
   * data on their own (select_all false); BindColumns() decides what each
   * cell shows.
   *
   * \throw mitk::LongiTrack::Exception if the primary cell is no plane.
   */
  MITKLONGITRACK_EXPORT nlohmann::json CreateTrackingLayout(const std::string& widgetName, const TrackingArrangement& arrangement = {});

  /** \brief Whether the widget's cells are those CreateTrackingLayout() makes for the arrangement: the same ids, view
   *  directions and render modes. */
  MITKLONGITRACK_EXPORT bool ShowsTrackingLayout(const QmitkMxNMultiWidget& widget, const TrackingArrangement& arrangement);

  /** \brief The cells that show one timepoint, and what they show besides its image and segmentation. */
  struct DisplayColumn
  {
    std::size_t Timepoint = 0;

    /** Every cell of the column. */
    std::vector<QString> WindowIds;

    /** The cell whose crosshair link the column's crosshair follows. */
    QString CrosshairWindowId;

    /** The 2D cells a jump centres on its point and zooms, see ZoomToLesion(). */
    std::vector<QString> CentredWindowIds;

    /** The column's selection group, which carries the timepoint's display name. */
    std::string SelectionGroup;

    /** Nodes only this column shows, e.g. interaction point sets, over the segmentation in this order: the last on
     *  top. */
    std::vector<DataNode*> ExtraNodes;

    /** Whether the column's 3D cells volume-render its image. */
    bool VolumeRendering = false;
  };

  /** \brief The two columns of the tracking editor for a pair, with the cells of the arrangement. */
  MITKLONGITRACK_EXPORT std::vector<DisplayColumn> GetTrackingColumns(const QString& widgetName, std::size_t pair,
    const TrackingArrangement& arrangement = {});

  /** \brief Makes each column's cells show exactly their timepoint's image and segmentation, plus the column's extra nodes.
   *
   * The binding writes the renderer-specific "visible" of the case's nodes
   * and the extra nodes of all columns, for every cell of every column. It
   * also writes the renderer-specific "layer" of what a cell shows: the
   * segmentation over the image, the extra nodes over both. The global
   * layers do not matter there, as a cell keeps the layer it copied when it
   * first saw a node. It
   * does not go through the cells' selection model: switching a pair then
   * only flips properties, and a refit of a cell sees the same visibility as
   * its rendering. A cell rebuilt by ApplyLayout or a reopened editor has
   * lost these properties, so the binding must be repeated then. It also
   * binds the tool nodes, see BindToolNodes().
   *
   * A column's 3D cells volume-render its image through the renderer-specific
   * "volumerendering" if the column says so, and switch it off otherwise. An
   * image to volume-render without transfer function gets the default preset
   * of mitk::TransferFunctionPresets on the node, as the Volume Visualization
   * view would give it.
   *
   * The nodes must already be in the data storage. A node that carries a
   * renderer-specific "visible" true when it is added would enter the cell's
   * selection model instead.
   *
   * Cells the widget does not have are skipped. Each column's selection
   * group gets the timepoint's label, see Case::GetTimepointLabel().
   */
  MITKLONGITRACK_EXPORT void BindColumns(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns);

  /** \brief Shows the nodes a tool adds under a timepoint's image or segmentation only in the cells of the column
   *  that shows that timepoint.
   *
   * Tool nodes are those the cells' data selection leaves alone: nodes with
   * a "helper object" or "hidden object" property, whatever its value, under
   * one of the case's images or segmentations at any depth, such as a
   * Segmentation tool's preview, prompts and contour feedback. The case's
   * images and segmentations and the columns' extra nodes are no tool nodes.
   *
   * In the cells of every other column tool nodes get a renderer-specific
   * "visible" false. In the cells of their own column only the binding's own
   * hiding is undone, so a tool's own per-window hiding stays, and the tool
   * still shows and hides them through their global "visible". A tool node
   * of a timepoint that no column shows is hidden in every cell. Windows
   * without a renderer are skipped.
   */
  MITKLONGITRACK_EXPORT void BindToolNodes(const Case& aCase, const std::vector<DisplayColumn>& columns);

  /** \brief Hides the case's nodes and the columns' extra nodes in every cell of the columns, e.g. before another case is bound.
   *
   * The tool nodes are hidden there, too, see BindToolNodes(); a later
   * binding of the case shows them in their column again.
   */
  MITKLONGITRACK_EXPORT void UnbindColumns(const Case& aCase, const std::vector<DisplayColumn>& columns);

  /** \brief Re-initialises the column's cells to what they show (QmitkMxNMultiWidget::ReinitSyncGroupGeometry()),
   *  which moves the column's slices to the centre of its data.
   *
   * It is a fit whose zoom groups take the fitted values, and those groups
   * span the columns ("all2d" and "3d" in the tracking layout, "all" in the
   * exploration layout). The column reinitialised last therefore sets the
   * zoom of every cell in those groups; another column shows that height as
   * far as its zoom-out limit allows, so a larger scan is cropped.
   */
  MITKLONGITRACK_EXPORT void ReinitColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column);

  /** \brief How a jump moves the cells. */
  enum class JumpMode
  {
    /** The crosshair goes to the point, and the cells are centred on it. */
    Centre,

    /** Only the crosshair goes to the point; the view stays where it is. For a point the user just clicked, where
     *  the user looks already. */
    CrosshairOnly
  };

  /** \brief Puts the column's crosshair on the point and, with JumpMode::Centre, centres the column's cells on it,
   *  keeping their zoom.
   *
   * The 2D cells are centred through QmitkMxNMultiWidget::SetCameraPosition(),
   * so the editor keeps their camera positions as the values of their pan
   * groups and shows them again after a resize; their zoom group keeps its
   * value, also where a cell stands at its zoom-out limit. The 3D cells keep
   * their orientation, too. Moving their cameras here reaches no other cell: MxN
   * relays only camera changes made by the user, so the other column's 3D
   * cell stays on its own point.
   *
   * The point is set as a click in the column's crosshair cell would set it
   * (QmitkMxNMultiWidget::SetSelectedPosition() for that window), so it
   * reaches exactly the cells linked to that cell and leaves the other
   * column, which shows another timepoint, alone.
   *
   * Call it after any reinit, which moves the column's slices back to the
   * centre of its data.
   */
  MITKLONGITRACK_EXPORT void JumpColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column, const Point3D& point,
    JumpMode mode = JumpMode::Centre);

  /** \brief Where the display looks for the lesion on the timepoint.
   *
   * The entry's point. For an entry without one (no proposal, Absent, Not
   * assessable) it is the point of the nearest earlier entry that has one,
   * searched back over entries without a point but not past a timepoint
   * without entry (a gap left by an entry removed from outside), taken at the
   * same world position, which finds the lesion only if the scans share a
   * frame. None without an entry, without such an earlier point, or if the
   * timepoint's image does not contain the position. There is a target
   * exactly where GetCellNotice() gives none or
   * CellNoticeKind::BorrowedPosition.
   */
  MITKLONGITRACK_EXPORT std::optional<Point3D> GetJumpTarget(const Case& aCase, const LesionUID& lesion, std::size_t timepoint);

  /** \brief Why a display window does not show the focused lesion at a point of its own on the window's timepoint. */
  enum class CellNoticeKind
  {
    /** No entry; the timepoint lies before the lesion's start. */
    BeforeStart,

    /** No entry; the lesion's nearest earlier entry ends its chain: Absent or Not assessable. */
    AfterEnd,

    /** No entry; the lesion's nearest earlier entry does not end its chain, so it was not propagated here yet. */
    NotPropagated,

    /** An entry without a point of its own; the window shows an earlier entry's point, see GetJumpTarget(). */
    BorrowedPosition,

    /** An entry, and no point the window could show: the entry's own point lies outside the timepoint's scan, or it
     *  has none and the earlier point found lies outside, or there is none. */
    NoPosition
  };

  /** \brief Why a window does not show the lesion at a point of its own, see GetCellNotice(). */
  struct MITKLONGITRACK_EXPORT CellNotice
  {
    CellNoticeKind Kind = CellNoticeKind::NotPropagated;

    /** BeforeStart: the lesion's start. AfterEnd: the timepoint whose entry ends the chain. BorrowedPosition: the
     *  timepoint whose point the window shows. NoPosition: the timepoint whose point lies outside the scan, the
     *  window's own for an own point; none if no entry with a point is reachable. NotPropagated: none. */
    std::optional<std::size_t> Timepoint = std::nullopt;

    /** AfterEnd only: PointState::Absent or PointState::NotAssessable. */
    std::optional<PointState> EndState = std::nullopt;

    /** BeforeStart and AfterEnd: the lesion has no state on the timepoint at all. */
    bool IsVeiled() const;
  };

  /** \brief Why the window of the timepoint does not show the lesion at a point of its own; none where it does.
   *
   * GetJumpTarget() gives a target exactly where this gives none or
   * BorrowedPosition. The exploration table classifies timepoints without an
   * entry through this function: BeforeStart and AfterEnd are its Blank
   * cells, NotPropagated its open NotPropagated cells.
   *
   * \throw mitk::LongiTrack::InvalidActionException if the lesion is not in the case.
   * \throw mitk::LongiTrack::Exception if the timepoint is not one of the case's.
   */
  MITKLONGITRACK_EXPORT std::optional<CellNotice> GetCellNotice(const Case& aCase, const LesionUID& lesion, std::size_t timepoint);

  /** \brief The corners of a region of the geometry's index space, at the outer edges of its voxels, in world
   *  coordinates. */
  MITKLONGITRACK_EXPORT std::array<Point3D, 8> GetRegionCorners(const BaseGeometry& geometry, const itk::ImageRegion<3>& region);

  /** \brief The corners of the lesion's mask on the timepoint, see Case::GetMaskRegion() and GetRegionCorners(); none
   *  without voxels. */
  MITKLONGITRACK_EXPORT std::vector<Point3D> GetMaskCorners(const Case& aCase, const LesionUID& lesion, std::size_t timepoint);

  /** \brief The visible half-height, in mm, at which a 2D cell centred on the target shows the box with 30 mm around
   *  it, and at least 80 mm in either direction.
   *
   * The box reaches from the target to its farthest corner along each of
   * the plane's axes. Without corners, the 80 mm alone count.
   *
   * \param plane The cell's plane.
   * \param target The point the cell is centred on.
   * \param corners The box's corners in world coordinates.
   * \param width The cell's width; positive.
   * \param height The cell's height, in the unit of the width; positive.
   */
  MITKLONGITRACK_EXPORT double GetFitHalfHeight(const PlaneGeometry& plane, const Point3D& target, const std::vector<Point3D>& corners,
    double width, double height);

  /** \brief The one visible half-height, in mm, that shows the lesion's mask in each 2D cell of the columns; none
   *  without any jump target.
   *
   * The height is the largest GetFitHalfHeight() of the cells of the columns
   * that have a jump target (see GetJumpTarget()), each with its column's
   * mask (see GetMaskCorners()). It is at most the smallest height at which
   * a cell fits its whole plane, as a reinit does: a cell's centring clamps
   * its zoom to that, which would leave the cells at different heights. The
   * height keeps the timepoints comparable, and MxN's zoom link relates the
   * cells by it. Cells without a size do not count.
   */
  MITKLONGITRACK_EXPORT std::optional<double> GetLesionFitHalfHeight(const Case& aCase, const std::vector<DisplayColumn>& columns,
    const LesionUID& lesion);

  /** \brief Zooms the 2D cells of all columns to GetLesionFitHalfHeight().
   *
   * Every 2D cell with a size gets the height, a column's without jump
   * target, too; see GetCellNotice() for why such a column has none.
   * Without any jump target nothing changes. The cameras keep their
   * position. The zoom goes through QmitkMxNMultiWidget::SetCamera(), so
   * the editor keeps it as the value of the cells' zoom groups and shows it
   * again after a resize.
   */
  MITKLONGITRACK_EXPORT void ZoomToLesion(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns,
    const LesionUID& lesion);

  /** \brief Jumps each column to the lesion's jump target on its timepoint, see GetJumpTarget(); a column without one
   *  stays where it is, see GetCellNotice() for why.
   *
   * With JumpMode::Centre the cells are zoomed by ZoomToLesion() first, so
   * that the centring is clamped at the new zoom, not the old.
   */
  MITKLONGITRACK_EXPORT void JumpToLesion(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns,
    const LesionUID& lesion, JumpMode mode = JumpMode::Centre);

  /** \brief Where a world point appears in a 2D cell, see GetWindowAnchor(). */
  struct WindowAnchor
  {
    /** The point projected onto the shown plane, in the render window's widget coordinates (logical pixels, origin top
     *  left). It may lie outside the window. */
    QPointF Position;

    /** The point's distance from the shown plane, in mm. */
    double PlaneDistance = 0.0;

    /** The distance between two slices of the cell, in mm. */
    double SliceThickness = 0.0;

    /** The cell's zoom, in logical pixels per mm. */
    double PixelsPerMillimeter = 0.0;
  };

  /** \brief Where the point appears in the 2D renderer's window, whose widget has the given device pixel ratio.
   *
   * None for a 3D renderer or one without a plane or a size yet.
   */
  MITKLONGITRACK_EXPORT std::optional<WindowAnchor> GetWindowAnchor(const BaseRenderer* renderer, const Point3D& point,
    double devicePixelRatio);

  /** \brief A rect of the size inside the area, the gap right of the anchor, or left of it if it does not fit there;
   *  with \c preferLeft the other way round.
   *
   * The rect is centred on the anchor vertically and moved into the area
   * where needed. None if it fits on neither side.
   */
  MITKLONGITRACK_EXPORT std::optional<QRect> PlaceBeside(const QRect& area, const QPointF& anchor, const QSize& size, int gap,
    bool preferLeft = false);

  /** \brief How far a plate beside the anchor stays from it, in logical pixels, see PlaceBeside().
   *
   * 12 mm and at least 48 px: the image around the point stays visible, and
   * the point's label free. With a box, also 4 mm beyond the farther of its
   * left and right edges, as the window shows them.
   *
   * \param renderer The 2D renderer the anchor is from, see GetWindowAnchor().
   * \param anchor The anchor.
   * \param boxCorners The corners of the lesion's mask, see GetMaskCorners(); none without one.
   * \param devicePixelRatio The device pixel ratio of the renderer's widget.
   */
  MITKLONGITRACK_EXPORT int GetPlateGap(const BaseRenderer* renderer, const WindowAnchor& anchor, const std::vector<Point3D>& boxCorners,
    double devicePixelRatio);

  /** \brief Makes the lesion's label the active label of every timepoint's segmentation that has it.
   *
   * The multi-label mapper outlines the active label, so the lesion's masks
   * stand out in every display. The active label is state of the
   * segmentation, which the case file does not hold, so changing it leaves a
   * saved case saved.
   */
  MITKLONGITRACK_EXPORT void ActivateLesionLabels(const Case& aCase, const LesionUID& lesion);

  /** \brief The full window id of an exploration cell, "<widgetName>__tp<k>", with k counted from 1. */
  MITKLONGITRACK_EXPORT QString GetExplorationWindowId(const QString& widgetName, std::size_t timepoint);

  /** \brief The layout document of the exploration editor.
   *
   * One axial cell per timepoint in chain order, at most four per row,
   * spread evenly over the rows: 5 timepoints give 3 + 2, 7 give 4 + 3.
   * Selection, slice and crosshair are linked per cell only, and its
   * selection group shows no data on its own (select_all false). Zoom,
   * windowing and colormap are linked across all cells; orientation and pan
   * are not.
   */
  MITKLONGITRACK_EXPORT nlohmann::json CreateExplorationLayout(const std::string& widgetName, std::size_t numberOfTimepoints);

  /** \brief One column per timepoint of the exploration editor, each a single cell, without extra nodes. */
  MITKLONGITRACK_EXPORT std::vector<DisplayColumn> GetExplorationColumns(const QString& widgetName, std::size_t numberOfTimepoints);
}

#endif
