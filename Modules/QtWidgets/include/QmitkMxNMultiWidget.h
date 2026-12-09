/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNMultiWidget_h
#define QmitkMxNMultiWidget_h

#include <MitkQtWidgetsExports.h>

// qt widgets module
#include <QmitkAbstractMultiWidget.h>
#include <mitkMxNSliceAxis.h>
#include <QmitkMxNSyncBarcodeWidget.h>
#include <QmitkMxNSyncDimension.h>
#include <QmitkSynchronizedNodeSelectionWidget.h>
#include <QmitkSynchronizedWidgetConnector.h>

// mitk core
#include <mitkAnatomicalPlanes.h>
#include <mitkDisplayActionEventFunctions.h>
#include <mitkException.h>
#include <mitkTimeGeometry.h>
#include <mitkVector.h>

#include <nlohmann/json.hpp>

#include <QColor>
#include <QKeySequence>
#include <QPointer>
#include <QRectF>

#include <array>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

class QmitkMxNArrangeMode;
struct QmitkMxNDynamicLayout;
class QmitkRenderWindowProximity;
struct QmitkMxN3DCameraState;
class QDialog;
class QLabel;
class QProgressBar;
class QShowEvent;
class QSplitter;
class QTimer;
class vtkRenderWindow;

namespace itk
{
  class EventObject;
}

namespace mitk
{
  class BaseRenderer;
  class DisplayActionEvent;
  class LevelWindow;
  class LookupTable;
}

/**
* \brief Thrown by 'QmitkMxNMultiWidget::ApplyLayout' when it is called while
*        another 'ApplyLayout' on the same editor is still in progress.
*
*   The condition is transient: the same call succeeds once the running apply
*   has returned.
*/
class MITKQTWIDGETS_EXPORT QmitkMxNLayoutBusyException : public mitk::Exception
{
public:
  mitkExceptionClassMacro(QmitkMxNLayoutBusyException, mitk::Exception);
};

/**
* \brief Thrown when a view direction or an orientation link would give an
*        orientation group a direction that one of its members cannot take,
*        e.g. 'free' (a rotated 3D camera) in a group that a 2D cell shares.
*/
class MITKQTWIDGETS_EXPORT QmitkMxNOrientationConflictException : public mitk::Exception
{
public:
  mitkExceptionClassMacro(QmitkMxNOrientationConflictException, mitk::Exception);
};

/**
* \brief Thrown when a call would create, join, remove or restyle the reserved
*        group 'global' (QmitkMxNGlobalGroupId) on an axis that does not accept
*        it, would give a window another group or no group on an axis that only
*        'global' holds (Time), or would give a user group the reserved display
*        name "Global" or a colour that cannot be told apart from the reserved
*        group's.
*/
class MITKQTWIDGETS_EXPORT QmitkMxNReservedGroupException : public mitk::Exception
{
public:
  mitkExceptionClassMacro(QmitkMxNReservedGroupException, mitk::Exception);
};

/**
* \brief Thrown by the 'QmitkMxNMultiWidget' constructor when another MxN widget
*        with the same name is alive: render-window IDs derive from the name,
*        so the two would share cell IDs and per-cell renderer properties.
*/
class MITKQTWIDGETS_EXPORT QmitkMxNWidgetNameInUseException : public mitk::Exception
{
public:
  mitkExceptionClassMacro(QmitkMxNWidgetNameInUseException, mitk::Exception);
};

/**
* \brief A user-facing interaction that can be locked on an MxN widget.
*
*   'Direction', 'Proportions' and 'Content' gate only the widget's own chrome.
*   'Structure' also keeps the MxN Layout Editor view away; without it, the view
*   replaces whole layouts and so still changes what the other locks cover.
*   Programmatic calls ('ApplyLayout', 'SetSyncLink', 'SetViewDirection', node
*   selection, ...) are never blocked, so the plugin that owns a locked widget
*   keeps full control.
*/
enum class QmitkMxNLayoutLock
{
  /** Grid shape, synchronization and selection groups, sync links, and layout
      load: everything the Layout Editor view and arrange mode change. The view
      does not bind to the widget and the widget does not request it. */
  Structure = 0x1,
  /** A cell's view direction through the cell's own chrome (context menu and
      plane label). Without 'Structure', the Layout Editor view can still change
      directions through a grid change, a dynamic layout or a layout load. */
  Direction = 0x2,
  /** The proportions between cells through the splitter handles. Without
      'Structure', the Layout Editor view can still change them through a grid
      change, a dynamic layout or a layout load. */
  Proportions = 0x4,
  /** The data a cell shows through the cell's own chrome (its node selection,
      which propagates to its selection group). Without 'Structure', the Layout
      Editor view can still change content through a dynamic layout or a
      layout load. */
  Content = 0x8
};
Q_DECLARE_FLAGS(QmitkMxNLayoutLocks, QmitkMxNLayoutLock)
Q_DECLARE_OPERATORS_FOR_FLAGS(QmitkMxNLayoutLocks)

/**
* \brief Parses a comma-separated list of lock tokens ('structure', 'direction',
*        'proportions', 'content').
*
*   Tokens are trimmed and case-sensitive; an empty or blank string yields no
*   lock.
*
* \throws mitk::Exception on an unknown or empty token (e.g. "structure,,").
*/
MITKQTWIDGETS_EXPORT QmitkMxNLayoutLocks QmitkMxNParseLayoutLocks(const QString& tokens);

/**
* \brief True if 'name' is accepted as an MxN multi-widget name, i.e. it matches
*        '^[A-Za-z][A-Za-z0-9.-]*$'. The same check the 'QmitkMxNMultiWidget'
*        constructor enforces.
*/
MITKQTWIDGETS_EXPORT bool QmitkMxNIsValidMultiWidgetName(const QString& name);

/**
* \brief The 'QmitkMxNMultiWidget' is a 'QmitkAbstractMultiWidget' that is used to display multiple render windows at once.
*        Render windows can dynamically be added and removed to change the layout of the multi widget. This
*        is done by using the 'SetLayout'-function to define a layout. This will automatically add or remove
*        the appropriate number of render window widgets.
*
*        In addition to layout management, the widget owns the lifecycle of selection
*        synchronization groups: see 'AddSynchronizationGroup', 'SetSynchronizationGroup',
*        and the 'SyncGroupAdded' signal. Layout configurations can be persisted and
*        restored via 'SaveLayout' / 'LoadLayout'.
*/
class MITKQTWIDGETS_EXPORT QmitkMxNMultiWidget : public QmitkAbstractMultiWidget
{
  Q_OBJECT

public:

  /**
  * \param parent Parent widget.
  * \param f Window flags, as for QWidget.
  * \param multiWidgetName Prefix of every render-window ID of this widget; must
  *        satisfy 'QmitkMxNIsValidMultiWidgetName' and be unique among the MxN
  *        widgets alive at the same time.
  * \throws mitk::Exception if 'multiWidgetName' is not a valid name.
  * \throws QmitkMxNWidgetNameInUseException if another live MxN widget already
  *         uses 'multiWidgetName'.
  */
  QmitkMxNMultiWidget(QWidget* parent = nullptr,
                      Qt::WindowFlags f = {},
                      const QString& multiWidgetName = "mxn");

  ~QmitkMxNMultiWidget();

  void InitializeMultiWidget() override;

  using QmitkAbstractMultiWidget::RemoveRenderWindowWidget;

  /**
  * \brief Remove the cell, and with it the renderer-specific level/window and
  *        lookup table this editor wrote for it (see
  *        'RemoveCellRendererProperties').
  */
  void RemoveRenderWindowWidget(const QString& widgetName) override;

  QmitkRenderWindow* GetRenderWindow(const QString& widgetName) const override;
  QmitkRenderWindow* GetRenderWindow(const mitk::AnatomicalPlane& orientation) const override;

  void SetActiveRenderWindowWidget(RenderWindowWidgetPointer activeRenderWindowWidget) override;

  /**
  * \brief Initialize the active cell of the MxNMultiWidget to the given geometry. If the active
  *        cell renders 3D, the first 2D cell in layout order is initialized as well. Other cells
  *        keep their geometry unless linked.
  *
  * \param geometry       The geometry to be used to initialize / update the
  *                       time and slice navigation controllers of the initialized cells.
  * \param resetCamera    If true, the cells are fitted: their slice groups move to the center,
  *                       their cameras are fitted, the cursor stays (one nobody has set yet starts
  *                       at the cut point). If false, the slice position
  *                       (the cut points of the cells' slice groups), the camera zoom and pan
  *                       and the selected time step are kept and shown on the new geometry,
  *                       except that a slice group other than 'global' whose cut point none of
  *                       its members' new geometries contains moves the cut point's outside
  *                       coordinates to the middle, and its members fit their cameras (their
  *                       zoom and pan groups take the fitted values). The global cut point
  *                       stays; a cell in 'global' that cannot show it shows its edge slice.
  */
  void InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera) override;

  /**
  * \brief Forward the given time geometry to all base renderers, so that they can store it as their
  *        interaction reference geometry.
  *        This will update the alignment status of the reference geometry for each base renderer.
  *        For more details, see 'BaseRenderer::SetInteractionReferenceGeometry'.
  *        Overridden from 'QmitkAbstractMultiWidget'.
  */
  void SetInteractionReferenceGeometry(const mitk::TimeGeometry* referenceGeometry) override;

  /**
  * \brief Returns true if the render windows are coupled; false if not.
  *
  * For the MxNMultiWidget the render windows are typically decoupled.
  */
  bool HasCoupledRenderWindows() const override;

  /**
   * \brief Moves 'scope' to 'newPosition' as a click there would.
   *
   * Window acts as a click in the named cell: the cursor of its crosshair group goes to the
   * point, the cut point of its slice group moves so that the cell shows it (offsets kept);
   * a 3D cell sets only its crosshair group's cursor. An alias (axial, sagittal, coronal, 3d)
   * names the cell GetRenderWindow resolves it to. ActiveWindow does the same for the
   * active cell, or for the first 2D cell in layout order while the active cell is 3D.
   * Global sets the application's global position. AllWindows gives every slice and
   * crosshair group of this editor the point, groups of one and 'global' included; through
   * 'global', the windows that follow the global position in other editors move too.
   */
  void SetSelectedPosition(const mitk::Point3D& newPosition,
                           mitk::SelectedPositionScope scope,
                           const QString& widgetName = QString()) override;
  /**
   * \brief The cursor of 'scope': of the named cell's crosshair group (Window); of the active
   *        cell's, or of the first 2D cell's in layout order while the active cell is 3D
   *        (ActiveWindow); the application's global cursor (Global).
   */
  mitk::Point3D GetSelectedPosition(mitk::SelectedPositionScope scope,
                                    const QString& widgetName = QString()) const override;

  /**
   * \brief Moves the slice group of 'windowId' so that the cell shows the displayed slice
   *        'displayedSlice' (absolute: a parked group comes back); the cursor follows as on a
   *        scroll (see mitk::SliceNavigationHelper::DragCursor).
   *
   * \throws mitk::Exception for an unknown window, a cell that shows no slices (3D, no
   *         geometry yet), a slice outside its stack and a cell whose slice is locked.
   */
  void SetShownSlice(const QString& windowId, unsigned int displayedSlice);

  /**
   * \brief Sets the cursor of the crosshair group of 'windowId'; no slice moves.
   *
   * \throws mitk::Exception for an unknown window.
   */
  void SetCursor(const QString& windowId, const mitk::Point3D& cursor);

  /**
   * \brief The cut point of the slice group of 'windowId', the application's global cut point
   *        for 'global'.
   *
   * \throws mitk::Exception for an unknown window and while no member of the group shows
   *         slices yet.
   */
  mitk::Point3D GetCutPoint(const QString& windowId) const;

  /**
   * \brief Where the cell shows its slice group's cut point, including whether it is parked;
   *        empty for a cell that does not follow its group's cut point: one that shows no
   *        slices of its group (3D, no geometry yet) or a slice-locked one, which keeps its own
   *        slice.
   *
   * \throws mitk::Exception for an unknown window.
   */
  std::optional<mitk::MxNSliceProjection> GetSliceProjection(const QString& windowId) const;

  /**
   * \brief How a cell shows its zoom and pan groups' values. A 2D cell cannot
   *        zoom out beyond the extent of its plane, nor pan beyond it; it then
   *        shows the nearest view it can, and the group keeps its value.
   */
  struct CameraProjection
  {
    /** \brief The visible half-height the zoom group asks for (its value divided by the
     *         cell's zoom factor), in mm; 0 while the group has no value. */
    double requestedHalfHeight = 0.0;
    /** \brief The visible half-height the cell shows, in mm. */
    double shownHalfHeight = 0.0;
    /** \brief Whether the cell shows less than it is asked to zoom out to. */
    bool zoomLimited = false;
    /** \brief The camera position the pan group asks for (its value plus the cell's pan
     *         offset), on the cell's plane; empty for a cell without a pan value (3D, or a
     *         group without one). */
    std::optional<mitk::Point2D> requestedPosition;
    /** \brief How far the cell's camera position is from 'requestedPosition', in mm on its
     *         plane; 0 without one. */
    double panMissMm = 0.0;
  };

  /**
   * \brief How the cell shows its zoom and pan groups' values; empty for a cell without a
   *        world geometry yet.
   *
   * \throws mitk::Exception for an unknown window.
   */
  std::optional<CameraProjection> GetCameraProjection(const QString& windowId) const;

  /** \brief An axis on which a cell cannot show its group's value, and why. */
  struct OutOfRange
  {
    QmitkMxNSyncAxis axis = QmitkMxNSyncAxis::Slice;
    /** \brief What is off and by how much, e.g. "Slice 12.5 mm past the last slice". */
    QString reason;

    bool operator==(const OutOfRange&) const = default;
  };

  /**
   * \brief The axes on which the cell cannot show its group's value, in slot order: a parked
   *        slice, and a crosshair that is drawn, but nothing of it in the view (see
   *        mitk::CrosshairDisplay::IsOutsideView). A crosshair switched off for the cell warns
   *        of nothing, and a slice-locked cell, which keeps its own slice, warns of no slice.
   *        A zoom or pan the cell cannot reach is no entry: the cell then shows the
   *        nearest view it can (see GetCameraProjection). Empty for an unknown window.
   */
  std::vector<OutOfRange> GetOutOfRange(const QString& windowId) const;

  /**
   * \brief Rebuild the barcode slots of 'windowId', so its badges and tooltips follow
   *        GetOutOfRange. The cell's overlay calls it when they change. A no-op for an unknown
   *        window.
   */
  void RefreshOutOfRangeIndicators(const QString& windowId);

  void SetCrosshairVisibility(bool visible) override;
  bool GetCrosshairVisibility() const override;
  void SetCrosshairGap(unsigned int gapSize) override;

  /**
   * \brief "Fit views to all data" for the cell that asked (the sender): fits it to the data.
   *        Its slice group moves to the fitted center, the cursor stays (one nobody has set yet
   *        starts at the cut point).
   */
  void ResetCrosshair() override;

  void SetWidgetPlaneMode(QmitkCrosshairRotationMode mode) override;

  mitk::SliceNavigationController* GetTimeNavigationController();

  void EnableCrosshair();
  void DisableCrosshair();

  using GroupSyncIndexType = int;

  /**
  * \brief Create a new selection synchronization group with the given index.
  *
  *   Idempotent: calling twice with the same index is a no-op (the existing
  *   connector is preserved, no signal is re-emitted).
  *   On creation the connector's selection is seeded from the data storage's
  *   non-helper, non-hidden nodes and 'SyncGroupAdded(index)' is emitted once.
  *
  *   This is the canonical creation API; callers should go through it rather
  *   than mutating 'm_SynchronizedWidgetConnectors' directly.
  *
  * \param index   The 1-based group index. Must be >= 1.
  * \param name    Optional bare group label to record in the engine's group-
  *                name registry. When empty (the default), the registry
  *                receives the conventional auto-generated label: 'main' for
  *                index 1, otherwise 'g_<index>' - or, if a group already uses
  *                that name, 'g_<n>' with the next unused n. A group created
  *                under such a derived name starts without display name and
  *                color, whatever an earlier group of that name left behind.
  *                Idempotent calls (the group already exists) leave the
  *                previously recorded name in place and skip the name
  *                preconditions below.
  *
  * \pre  'name' is not the reserved id QmitkMxNGlobalGroupId in any spelling,
  *       also on an idempotent call   (otherwise QmitkMxNReservedGroupException)
  * \pre  index >= 1                       (otherwise mitk::Exception)
  * \pre  A non-empty 'name' matches the layout format's group-name pattern
  *       '^[A-Za-z0-9_.-]+$'               (otherwise mitk::Exception)
  * \pre  A non-empty 'name' is not registered under another index
  *                                        (otherwise mitk::Exception)
  * \pre  GetDataStorage() != nullptr      (otherwise mitk::Exception)
  *
  * \throws mitk::Exception on precondition violation.
  */
  void AddSynchronizationGroup(const GroupSyncIndexType index, const std::string& name = std::string());

  /**
  * \brief Remove a synchronization group entirely, by its string id.
  *
  *   Returns every cell's ties to the group to where a new window rests - each
  *   dimension link naming it (see RestSyncLink) and any cell whose data
  *   selection names it (those cells revert to the default group) - and drops a
  *   leftover registry entry, so a group created empty via
  *   the layout editor's "+ Group" button (which the per-member reclaim leaves
  *   in place) also disappears. The group's display name and color are
  *   dropped as well, so a later group created with the same id starts clean. The default group
  *   (engine index 1, see GetDefaultSyncGroupName) is never removable: the
  *   call is a no-op for it.
  *   A no-op as well for an id that names no group. Emits SyncLinksChanged
  *   once.
  *
  * \throws QmitkMxNReservedGroupException for the reserved id
  *         QmitkMxNGlobalGroupId in any spelling: that group always exists, so
  *         a caller that removes it has a bug.
  */
  void RemoveSynchronizationGroup(const std::string& id);

  /**
  * \brief Move a synchronized node selection widget to the group with the given index.
  *
  *   The group is auto-created via 'AddSynchronizationGroup' if it does not
  *   yet exist. After the call, 'synchronizedWidget' is connected to (and only
  *   to) the connector for 'index'. Calling with the widget's current group
  *   does not double-Connect; it only re-runs 'SynchronizeWidget' so cached
  *   state propagates to the widget.
  *
  *   This is the canonical move API; callers should not bypass it.
  *
  * \param synchronizedWidget    The widget to move. Must not be null.
  * \param index                 The 1-based target group index. Must be >= 1.
  *
  * \pre  synchronizedWidget != nullptr           (otherwise mitk::Exception)
  * \pre  index >= 1                              (otherwise mitk::Exception, propagated from Add)
  * \pre  GetDataStorage() != nullptr             (otherwise mitk::Exception, propagated from Add
  *                                                 when the auto-create path triggers)
  *
  * \throws mitk::Exception on precondition violation.
  */
  void SetSynchronizationGroup(QmitkSynchronizedNodeSelectionWidget* synchronizedWidget, const GroupSyncIndexType index);

  /**
  * \brief Move a cell's data-selection group to the group named 'group',
  *        addressing selection by the same string id the other axes use.
  *
  *   Selection is single-valued per cell, so this is a move: the cell leaves
  *   its previous selection group. A selection connector for 'group' is
  *   allocated on first use (mapping the string id to a free engine index) and
  *   reclaimed once its last member leaves - unless it came from a layout
  *   document or the default seed, which persist. No-op for an unknown cell.
  *
  * \throws QmitkMxNReservedGroupException when 'group' is the reserved id
  *         QmitkMxNGlobalGroupId in any spelling, which data selection does
  *         not accept (QmitkMxNSyncAxisAcceptsGlobal).
  */
  void SetCellSelectionGroup(const QString& windowId, const std::string& group);

  /**
  * \brief Move a cell back to the default data-selection group (clearing a
  *        deliberate assignment). No-op for an unknown cell.
  */
  void ClearCellSelectionGroup(const QString& windowId);

  /**
  * \brief The string id of a cell's current data-selection group (empty for an
  *        unknown cell or an unregistered index).
  */
  std::string GetCellSelectionGroup(const QString& windowId) const;

  /**
  * \brief Returns the smallest positive index not already used by an existing
  *        synchronization group.
  *
  *   Useful for callers that want to allocate a fresh group without colliding
  *   with the set of existing groups (e.g. the layout editor's "+ Group"
  *   button, or external automation).
  */
  GroupSyncIndexType NextFreeSyncGroupIndex() const;

  /**
  * \brief Offset modifier of a synchronization link, typed per dimension:
  *        `int` displayed slices for `Slice` (the index the navigator shows,
  *        which can run opposite to the stepper), a multiplicative factor
  *        (`double`, > 0) for `Zoom`, an in-plane world-mm vector for `Pan`.
  *        `std::monostate` means "no offset" (the dimension's identity).
  *        Pan offsets and pan moves are in the axes of each cell's own plane,
  *        so they mean the same direction only across cells showing the same
  *        plane; across planes the in-plane vector is applied as is.
  */
  using SyncOffset = std::variant<std::monostate, int, double, mitk::Vector2D>;

  /** \brief Group membership and offset of one cell for one dimension. */
  struct SyncLinkState
  {
    std::string group;
    SyncOffset offset;
  };

  /**
  * \brief Link a cell to a named synchronization group for one dimension.
  *
  *   Cells linked to the same group for the same dimension are synchronized
  *   on that dimension only.
  *
  *   A `Slice` group holds a cut point, a `Crosshair` group a cursor, both
  *   world points; every member shows the cut point on the slice nearest to
  *   it plus its offset (parked at its edge slice when that lies outside its
  *   stack), and the cursor as its crosshair point. A cell joining such a
  *   group takes the group's value; a group it creates starts from what the
  *   cell showed, and a named slice group takes the joiner's position along
  *   the directions no other member's slices constrain. Joining 'global'
  *   never moves the application's position. A cell that leaves keeps what
  *   it showed.
  *
  *   A `Zoom` group holds a visible half-height, a `Pan` group a camera
  *   position on the plane; every member shows the half-height divided by
  *   its zoom factor and a 2D member the position plus its pan offset, as far
  *   as its zoom-out limit and panning range allow. A joining cell takes the
  *   group's value; a group it creates starts from its camera, with its
  *   offset taken out; a cell that leaves keeps its camera. A 3D member of a
  *   pan group moves along with the group's gestures instead.
  *
  *   An `Orientation` join adopts the group's plane unless the cell already
  *   shows it; a 3D cell joining a group whose direction is 'Free' turns
  *   'Free' and takes the group's camera direction. A `Slice` or
  *   `Orientation` link to a named group also aligns the cell's
  *   geometry-authority component to one reference geometry: members whose
  *   geometry differs are re-initialized to it, keeping their values. The
  *   reserved group 'global' shares a world point, not a grid, and aligns no
  *   geometry. `Windowing` / `Lut` joins do not converge: the cell keeps its
  *   own value until the group's next change propagates.
  *
  * \param windowId   Canonical window id of the cell. Must name an existing cell.
  * \param dimension  The synchronization dimension to link.
  * \param group      Group name (URL-segment-safe pattern, shared namespace
  *                   across all dimensions).
  * \param offset     Offset modifier; must match the dimension's offset type
  *                   (or `std::monostate` for the identity offset). Only
  *                   `Slice`, `Zoom`, and `Pan` accept an offset.
  *
  * \throws mitk::Exception on an unknown window, a malformed group name, or
  *         an offset that the dimension does not accept.
  * \throws QmitkMxNReservedGroupException when 'group' is the reserved id
  *         QmitkMxNGlobalGroupId in any spelling and the dimension's axis does
  *         not accept it (QmitkMxNSyncAxisAcceptsGlobal). Where it is
  *         accepted, the link stores the canonical id whatever the spelling.
  * \throws QmitkMxNOrientationConflictException when a 2D cell would join an
  *         `Orientation` group whose direction is 'Free'.
  */
  void SetSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension,
                   const std::string& group, const SyncOffset& offset = {});

  /**
  * \brief Remove a cell's link for one dimension (back to the unsynced
  *        singleton default). No-op if the cell is not linked.
  *
  * \throws mitk::Exception on an unknown window.
  */
  void ClearSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension);

  /**
  * \brief The group a new window links 'dimension' to: the reserved group for slice and
  *        crosshair (QmitkMxNSyncDimensionRestsOnGlobal), the default group
  *        (GetDefaultSyncGroupName) for windowing and LUT, where they keep a window's level/window
  *        and LUT changes per renderer instead of on the node; empty where a new window is
  *        unlinked. Data selection, which is no dimension, always rests on the default group
  *        (ClearCellSelectionGroup).
  *
  * \throws mitk::Exception for windowing and LUT while no group is registered at index 1.
  */
  std::optional<std::string> GetRestSyncGroup(QmitkMxNSyncDimension dimension) const;

  /**
  * \brief Return a cell's link for one dimension to where a new window rests (GetRestSyncGroup),
  *        or unlink it where a new window is unlinked. A link already on its rest group is kept
  *        as it is, offset included; a link moved there starts without an offset, as a new
  *        window's does.
  *
  * \throws mitk::Exception on an unknown window.
  */
  void RestSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension);

  /**
  * \brief The cell's link state for one dimension; empty if unlinked.
  *        For linked `Slice` / `Zoom` / `Pan` the offset always carries the
  *        dimension's typed value (identity when never set).
  */
  std::optional<SyncLinkState> GetSyncLink(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /**
  * \brief Notify the sync furniture (per-cell barcodes, frame colors, the
  *        layout editor) of a link-state change by emitting 'SyncLinksChanged'.
  *        The mutators ('SetSyncLink' / 'ClearSyncLink' / 'SetCellSelectionGroup'
  *        ...) stay silent so a batch can settle first; the caller invokes this
  *        once when the batch is done (as 'ApplyLayout' and the layout editor do).
  */
  void RefreshSyncControls();

  /**
  * \brief One cell's offset on one dimension in words: slice in signed
  *        displayed slices, zoom as a factor, pan as whole millimetres. Empty
  *        for the neutral offset and for a dimension that carries none, so a
  *        surface shows an offset only where one was actually authored.
  *        Static and public so every surface that shows offsets - the
  *        barcodes, the sync peek, the layout editor's matrix - words them
  *        identically.
  */
  static QString FormatSyncOffset(QmitkMxNSyncDimension dimension, const SyncOffset& offset);

  /** \brief Sorted names of all groups any live cell links for the dimension. */
  std::vector<std::string> GetSyncGroupNames(QmitkMxNSyncDimension dimension) const;

  /** \brief Whether a cell shows a 2D slice or a 3D view of its data. */
  enum class RenderMode
  {
    TwoD,
    ThreeD
  };

  /**
  * \brief The direction a cell looks from, in both render modes.
  *
  *   For a 2D cell it is the slice plane. A 3D cell looks along the normal of
  *   the plane a 2D cell with the same direction and reference geometry
  *   shows, with the same view-up. 'Free' is 3D only: the camera keeps
  *   whatever rotation the user gave it. 'Original' is the reference
  *   geometry's own slicing; it comes only from a layout document.
  */
  enum class ViewDirection
  {
    Axial,
    Sagittal,
    Coronal,
    Original,
    Free
  };

  /**
  * \brief Switch a cell between 2D and 3D rendering.
  *
  *   The cell keeps its view direction and is re-initialized on its
  *   reference geometry; the application-global time point is kept. A 3D
  *   cell with the direction 'Free' turns 2D with the standard plane nearest
  *   to its camera direction; when it was linked on `Orientation`, it leaves
  *   that group, which stays 'Free'. Applicability of the cell's links
  *   follows the new mode (see IsAxisApplicable); links that become
  *   applicable converge the cell like a cell joining the group. Back in
  *   2D, the cell shows its groups' values, its groups of one included; a
  *   cell alone in its slice group shows the slice through its cursor.
  *   Emits 'SyncLinksChanged'.
  *
  * \throws mitk::Exception on an unknown window.
  */
  void SetRenderMode(const QString& windowId, RenderMode mode);

  /** \throws mitk::Exception on an unknown window. */
  RenderMode GetRenderMode(const QString& windowId) const;

  /**
  * \brief Set a cell's view direction and relay it to the cell's
  *        `Orientation` group (if linked).
  *
  *   Members receive the plane through the silent programmatic path, so a
  *   relayed change never re-triggers propagation. A flip changes no slice
  *   or zoom value; a pan value is kept while another 2D member of its group
  *   still shows its plane (the flipped cells show it as is), otherwise the
  *   group starts over from the fitted view. 'Free' keeps the camera of a 3D cell as it
  *   is; on an orientation-linked cell it turns every member of the group
  *   'Free' (they share one camera direction from then on).
  *
  * \throws mitk::Exception on an unknown window, on 'Original' (the
  *         reference geometry's own slicing comes only from a layout
  *         document), and on 'Free' for a 2D cell.
  * \throws QmitkMxNOrientationConflictException on 'Free' for a cell whose
  *         orientation group has a 2D member (see IsFreeViewDirectionAllowed).
  */
  void SetViewDirection(const QString& windowId, ViewDirection viewDirection);

  /**
  * \brief Overload for the standard anatomical planes.
  *
  * \throws mitk::Exception on an unknown window or a plane other than
  *         Axial / Coronal / Sagittal.
  */
  void SetViewDirection(const QString& windowId, mitk::AnatomicalPlane viewDirection);

  /** \throws mitk::Exception on an unknown window. */
  ViewDirection GetViewDirection(const QString& windowId) const;

  /**
  * \brief Whether the cell's camera may not rotate: a 3D cell linked on
  *        `Orientation` shows its group's standard direction. The members
  *        of a 'Free' group rotate, and together.
  *
  * \throws mitk::Exception on an unknown window.
  */
  bool IsRotationLocked(const QString& windowId) const;

  /**
  * \brief Whether the cell may take the view direction 'Free': it renders
  *        3D, and its orientation group (if linked) has no 2D member, since
  *        the whole group turns 'Free' with it.
  *
  * \throws mitk::Exception on an unknown window.
  */
  bool IsFreeViewDirectionAllowed(const QString& windowId) const;

  /**
  * \brief Whether linking the cell to the `Orientation` group would succeed:
  *        false exactly when SetSyncLink would throw
  *        QmitkMxNOrientationConflictException, i.e. a 2D cell joining a
  *        group whose direction is 'Free'. A 3D cell can always link.
  *
  * \throws mitk::Exception on an unknown window.
  */
  bool IsOrientationLinkAllowed(const QString& windowId, const std::string& group) const;

  /**
  * \brief Whether the axis has a meaning for the cell in its current render
  *        mode.
  *
  *   A 3D cell synchronizes pan, zoom, orientation and data selection, and
  *   follows the application's time like every cell; it has no slice, and
  *   without image planes in 3D no level/window or lookup table. Links on an
  *   axis that is not applicable are kept but inactive:
  *   they neither relay nor seed a group, the cell does not show their
  *   group's value, and they take effect again once the cell returns to 2D.
  *   One exception: the crosshair link keeps carrying the cell's selected
  *   position. SetSelectedPosition with Window and SetCursor on the cell set
  *   its crosshair group's cursor, and a crosshair group it creates starts
  *   from that cursor.
  *
  * \throws mitk::Exception on an unknown window.
  */
  bool IsAxisApplicable(const QString& windowId, QmitkMxNSyncAxis axis) const;

  /**
  * \brief Whether the cell shows its group's value for 'dimension' and can
  *        seed that value.
  *
  *   Requires the axis to be applicable. Pan is relative for 3D cells: they
  *   follow pan gestures but neither show nor seed a pan group's value,
  *   since an absolute focal point would pull a 3D view onto a 2D slice
  *   plane.
  *
  * \throws mitk::Exception on an unknown window.
  */
  bool IsConvergenceApplicable(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /**
  * \brief Set a node's lookup table on the cell and on every member of the
  *        cell's `Lut` group.
  *
  *   Members share the given lookup table instance as their
  *   renderer-specific "LookupTable" property; renderers outside the group
  *   (and the node-global property) stay untouched. The mapper prefers the
  *   renderer-specific property, so grouped cells detach from node-global
  *   colormap changes by design. An unlinked cell falls back to the classic
  *   node-global write, keeping it coupled to the global colormap controls;
  *   unlinking a cell from its `Lut` group removes its renderer-specific
  *   lookup table for the same reason. Members whose axis is not applicable
  *   (3D cells, see IsAxisApplicable) are skipped.
  *
  * \throws mitk::Exception on an unknown window, a null node, a null
  *         lookup table, or a window on which the axis is not applicable.
  */
  void SetLookupTable(const QString& windowId, mitk::DataNode* node, mitk::LookupTable* lookupTable);

  /**
  * \brief Set a node's level/window by value on the cell and on every member
  *        of the cell's `Windowing` group.
  *
  *   Grouped cells receive the value as their renderer-specific "levelwindow"
  *   property (all members end up on the same absolute value); renderers
  *   outside the group and the node-global property stay untouched. An
  *   unlinked cell falls back to the classic node-global write, keeping it
  *   coupled to the global level/window controls. Members whose axis is not
  *   applicable (3D cells, see IsAxisApplicable) are skipped.
  *
  *   This is the absolute-set companion of the gesture-driven synchronized
  *   level-window path; use 'AdjustLevelWindow' for deltas that must preserve
  *   the members' relative differences.
  *
  * \throws mitk::Exception on an unknown window, a null node, or a window on
  *         which the axis is not applicable.
  */
  void SetLevelWindow(const QString& windowId, mitk::DataNode* node, const mitk::LevelWindow& levelWindow);

  /**
  * \brief Apply a level/window delta on the cell and on every member of the
  *        cell's `Windowing` group.
  *
  *   Mirrors the synchronized gesture semantics: the delta is applied to each
  *   member's own current value (renderer-specific, falling back to
  *   node-global) and written renderer-specific, so members keep their
  *   relative differences. An unlinked cell falls back to the classic
  *   node-global write. Members whose axis is not applicable (3D cells, see
  *   IsAxisApplicable) are skipped.
  *
  * \throws mitk::Exception on an unknown window, a null node, or a window on
  *         which the axis is not applicable.
  */
  void AdjustLevelWindow(const QString& windowId, mitk::DataNode* node,
                         mitk::ScalarType levelDelta, mitk::ScalarType windowDelta);

  /**
  * \brief The hue that identifies the group across all furniture surfaces.
  *
  *   Assigned from a fixed palette by first-registration order (creation of a
  *   selection group or first link of a navigation/windowing/lut group), so
  *   the assignment is stable for the lifetime of the current layout and
  *   identical for every cell. The palette wraps when more groups exist than
  *   palette entries.
  *
  *   The reserved group QmitkMxNGlobalGroupId takes no palette entry: its
  *   color is the icon color of the current Workbench style
  *   (QmitkIconTheme::GetColor). Surfaces that are dark in every style draw
  *   it in the Dark style's icon color instead; see GetSyncGroupOverlayColor.
  *
  * \throws mitk::Exception on a group that was never registered.
  */
  QColor GetSyncGroupColor(const std::string& group) const;

  /**
  * \brief The color of 'group' on the furniture over the render windows: the
  *        barcodes of the utility strips, the sync peek plates and the
  *        arrange-mode frames.
  *
  *   That furniture is dark in every style, so the reserved group
  *   QmitkMxNGlobalGroupId takes the Dark style's icon color, the gray
  *   \#c7c7c7, there. Every other group takes GetSyncGroupColor.
  *
  * \throws mitk::Exception on a group that was never registered.
  */
  QColor GetSyncGroupOverlayColor(const std::string& group) const;

  /**
  * \brief The window-perspective sync-barcode slots for one cell: the nine
  *        axes of QmitkMxNAllSyncAxes in slot order, each carrying the group
  *        hue when the cell is linked on that axis and an invalid color (a gap)
  *        otherwise, plus the axis glyph and a per-slot tooltip.
  *
  *   Binary per axis - a cell is linked or not; the heterogeneous group state
  *   is a group-perspective concern, not a cell's. Every cell always carries a
  *   selection group (the default group), and a fresh cell also links Windowing
  *   and LUT to the default group, so a cell at rest paints three slots in its
  *   hue (Windowing, LUT, selection) and Slice and Crosshair in the color of
  *   the reserved group 'global', not gaps. Time is always that group. Slots
  *   take GetSyncGroupOverlayColor, the colors on furniture that is dark in
  *   every style. Shared by the per-cell utility-strip barcode and the
  *   sync peek plates so both surfaces tell the same story. For an unknown cell
  *   every slot but Time is a gap.
  */
  QList<QmitkMxNSyncBarcodeWidget::AxisSlot> BuildBarcodeSlots(const QString& windowId) const;

  /**
  * \brief A cell's name for display: its layout-document display name, or, for
  *        a layout that never named it, the bare tail of its id after the
  *        editor prefix.
  */
  QString CellLabel(const QString& windowId) const;

  /**
  * \brief Set or clear the display name of a window.
  *
  *   The name is the window's role in the layout; it is shown as the
  *   window's title, on its sync plate and in the advanced matrix, and is
  *   written back by 'SerializeLayout'. Leading and trailing white space is
  *   removed; an empty result clears the name. Emits 'SyncLinksChanged' when
  *   the name changes, so the sync surfaces refresh as for any other layout
  *   cosmetic.
  *
  * \throws mitk::Exception on an unknown window.
  */
  void SetCellDisplayName(const QString& windowId, const QString& name);

  /**
  * \brief Raise or lower the sync peek in every visible cell that can host it,
  *        emphasising 'axis' - or none of them without one, which is what the
  *        pointer resting on a barcode between two glyphs shows.
  *        Applies immediately, without the pointer dwell the hover path uses.
  *        Public so the peek is testable without a pointer.
  *
  *   The state is held even in a layout where no cell can host a plate (nothing
  *   is shown then, which is a documented limit), so the gesture reads the same
  *   whatever the geometry.
  */
  void SetSyncPeek(bool visible, std::optional<QmitkMxNSyncAxis> axis);

  /** \brief Whether the hover peek is up. Arrange mode keeps the plates up on
   *         its own and does not count here. */
  bool IsSyncPeekVisible() const;

  /** \brief The axis the sync peek emphasises, if any. */
  std::optional<QmitkMxNSyncAxis> GetSyncPeekAxis() const;

  /**
  * \brief Override the pointer dwell and the teardown grace, in milliseconds.
  *        Defaults are 250 and 150. Exposed so a test can collapse both to zero
  *        and drive the gesture deterministically instead of against the clock.
  */
  void SetSyncPeekTimings(int dwellMs, int graceMs);

  /** \brief The one plate geometry every cell of a layout shares. */
  struct PeekGeometry
  {
    int glyphBox = 0;  // 0 when no visible cell can host a plate
  };

  /**
  * \brief The plate geometry of this layout: the smallest desirable glyph box
  *        across the visible cells that can host a plate, clamped to the
  *        legible range. A zero box, when no cell can host a plate, is how the
  *        peek stays down in a layout of slivers.
  *
  *   A cell too small for a plate shows none rather than dragging every other
  *   window down to its size: the comparison survives a missing member better
  *   than it survives differently sized plates.
  */
  PeekGeometry ResolvePeekGeometry() const;

  /**
  * \brief Pointer report from one cell's barcode: starts the dwell when the peek
  *        is down, changes the emphasised axis immediately when it is up, and
  *        starts the teardown grace once the pointer is off the strip.
  *
  *   The peek's lifetime is the pointer's stay on the barcode, not on one glyph:
  *   the strip is a single surface, and the answer must survive the gaps between
  *   its glyphs and its inert trailing space. The emphasis latches for the same
  *   reason - it moves when another glyph claims it and is dropped when the
  *   pointer leaves, never by the gap in between.
  */
  void OnSyncPeekHovered(bool overStrip, std::optional<QmitkMxNSyncAxis> axis);

  /**
  * \brief This editor's arrange mode. While it is on, every visible cell that
  *        can host a peek plate shows one, whatever the hover peek does: a
  *        plate is up while arrange mode is on OR the hover peek is up, and
  *        lowering the hover peek clears only its own term.
  */
  QmitkMxNArrangeMode* GetArrangeMode() const;

  /**
  * \brief Re-resolve the shared glyph box and re-raise the plates on the next
  *        event-loop pass. Cells call this when they resize; requests within
  *        one pass coalesce into one refresh.
  */
  void RequestSyncPeekRefresh();

  /**
  * \brief The window ids that share one synchronization: the members of
  *        'group' on 'axis'. Empty for an unknown group, an axis the group
  *        links for no cell, or a transient mid-layout-change state. A kept
  *        link on an axis that does not apply to the cell (see
  *        IsAxisApplicable) synchronizes nothing and is not counted. On Time,
  *        the reserved group 'global' holds every live window, in pre-order,
  *        and every other group none.
  */
  QStringList CellsSharingAxis(const QString& group, QmitkMxNSyncAxis axis) const;

  /**
  * \brief The group 'windowId' is on for 'axis' - the per-dimension link, the
  *        selection connector for the selection axis, or the reserved group
  *        'global' on Time; empty for an unknown window and when the cell
  *        synchronizes nothing there, including a kept link on an axis that
  *        does not apply to the cell (see IsAxisApplicable).
  */
  std::string ResolveCellAxisGroup(const QString& windowId, QmitkMxNSyncAxis axis) const;

  /** \brief Which single group identity, if any, to paint on a cell's frame. */
  enum class CellGroupIdentityKind
  {
    None,     // the cell has no group on any axis (not normally reachable)
    Mono,     // every axis the cell is tied on names one group
    Complex   // the cell's tied axes span more than one group
  };

  struct CellGroupIdentity
  {
    CellGroupIdentityKind kind = CellGroupIdentityKind::None;
    QColor hue;  // valid only when kind == Mono
  };

  /**
  * \brief Resolve a cell's frame identity from its navigation/intensity
  *        membership.
  *
  *   Resolves over the axes that apply to the cell's render mode - the
  *   'QmitkMxNSyncDimension' links plus the cell's data-selection group; a 3D
  *   cell's kept but inactive links do not count, nor do links to the
  *   reserved group QmitkMxNGlobalGroupId, which follow the application, not
  *   a group of windows. 'Mono' when they all name
  *   one group (the hue is that group's color); 'Complex' (gray) when they
  *   span more than one;
  *   'None' only when the cell has no group at all (not reachable in normal
  *   operation, since every cell has a selection group). A fresh cell is
  *   'Mono' in the default group - it links Windowing, LUT, and selection to
  *   it. A cell
  *   whose navigation/intensity axes name one group while its selection stays on
  *   another (or vice versa) is an honest split and reads 'Complex'; there is no
  *   "navigation wins" tiebreak. A group color that throws mid-layout-change
  *   downgrades the result to 'None' for that pass. Consumed by
  *   'RefreshFrameColors'.
  *
  *   The reserved group 'global' does not count: once every window follows
  *   the application's value on an axis, counting it would turn every frame
  *   'Complex'. Time, on which every window is in 'global', is no input here;
  *   an axis that lets 'global' join a dimension link or the selection has
  *   to skip it.
  */
  CellGroupIdentity ResolveCellGroupIdentity(const QString& windowId) const;

  /**
  * \brief Read-only description of one synchronization group, for the sync
  *        editor and other furniture surfaces to render.
  */
  struct SyncGroupInfo
  {
    std::string id;           // URL-safe group id (the `groups` dict key)
    std::string displayName;  // groups.<id>.name; equals the id when unset
    QColor color;             // explicit groups.<id>.color, or the default hue
    bool hasExplicitColor = false;
    std::vector<QString> selectionMembers;  // cells whose links.selection names this group
    std::map<QmitkMxNSyncDimension, std::vector<QString>> members;  // per-dimension membership
  };

  /**
  * \brief The editor's current groups: every registered selection group plus
  *        every group a live cell links on any dimension, in stable
  *        first-registration order. Member lists are in cell pre-order.
  *
  *   These are the user's groups; the reserved group QmitkMxNGlobalGroupId,
  *   which always exists, is not among them.
  */
  std::vector<SyncGroupInfo> GetSyncGroupInfos() const;

  /**
  * \brief The group's display name (`groups.<id>.name`), falling back to the
  *        id when none is set. The id itself never changes in-app; the
  *        display name carries all human-facing identity. The reserved group
  *        QmitkMxNGlobalGroupId is always "Global".
  */
  std::string GetSyncGroupDisplayName(const std::string& id) const;

  /** \brief Display name of the selection group with the given engine index. */
  QString GetSyncGroupDisplayName(GroupSyncIndexType index) const;

  /**
  * \brief Whether 'text' names the reserved group QmitkMxNGlobalGroupId: its
  *        id in any letter case, or its display name "Global", with
  *        surrounding whitespace ignored. Calls that create, join or rename a
  *        group refuse every text this accepts.
  */
  static bool NamesReservedGroup(const std::string& text);

  /**
  * \brief The group id of the selection group with the given engine index.
  *
  * \throws mitk::Exception on an unregistered index.
  */
  std::string GetSyncGroupName(GroupSyncIndexType index) const;

  /**
  * \brief The id of the default selection group (engine index 1), which
  *        every fresh cell joins and every unlinked selection reverts to.
  *
  * \throws mitk::Exception while no group is registered at index 1.
  */
  std::string GetDefaultSyncGroupName() const;

  /**
  * \brief Set the group's display name (cosmetic write to `groups.<id>.name`
  *        only; links, engine indices, and the id itself stay untouched).
  *        An empty name reverts the display name to the id.
  *
  * \throws mitk::Exception on a group that does not exist (neither
  *         registered nor linked by a live cell).
  * \throws QmitkMxNReservedGroupException for the reserved id
  *         QmitkMxNGlobalGroupId in any spelling, and for the reserved group's
  *         display name "Global", compared case-insensitively after trimming,
  *         so that no second group reads "Global".
  */
  void SetSyncGroupDisplayName(const std::string& id, const std::string& displayName);

  /**
  * \brief Set the group's hue (cosmetic write to `groups.<id>.color` only).
  *        The color is persisted with the layout and honored verbatim.
  *
  * \throws mitk::Exception on a group that does not exist (neither
  *         registered nor linked by a live cell) or an invalid color.
  * \throws QmitkMxNReservedGroupException for the reserved id
  *         QmitkMxNGlobalGroupId in any spelling, and for a color that could
  *         not be told apart from the colours the reserved group takes: a
  *         CIE76 distance below 15 to \#c7c7c7 or to \#424242, in either style,
  *         or to the current style's icon color. A later style switch does
  *         not re-check colors already set.
  */
  void SetSyncGroupColor(const std::string& id, const QColor& color);

  /**
  * \brief Clean-view mode: suppress all viewport furniture in every cell
  *        (readouts, ribbons, proximity reveals), e.g. for taking clean
  *        screenshots with external tools. Sticky until switched off;
  *        applies to cells created later as well. Emits 'CleanViewChanged'
  *        so per-cell toggles can mirror the state.
  */
  void SetCleanView(bool cleanView);
  bool IsCleanView() const;

  /**
  * \brief The key that toggles clean view while focus is inside the editor;
  *        shared with the menus and tooltips that advertise it.
  */
  static QKeySequence CleanViewShortcut();

  /**
  * \brief Default visibility of the per-cell level/window corner readout
  *        (preference-controlled). When off, the readout follows the
  *        proximity reveal instead of being always-on.
  */
  void SetLevelWindowReadoutVisible(bool visible);

  /**
  * \brief Show or hide the window titles of every cell, including cells
  *        created later. On by default. Clean view hides them regardless.
  */
  void SetWindowTitlesVisible(bool visible);

  /**
  * \brief Per-cell navigator mode, mirrored editor-wide: compact (the slice
  *        slider only, the frequent action) or expanded (the full 3D
  *        crosshair as three axis sliders plus coordinate entry). "Show
  *        everything" is an acute working mode, not per-window state, so the
  *        live toggle is editor-wide like clean-view; the persisted default
  *        comes from the MxN preference. Applies to cells created later as
  *        well and emits 'NavigatorExpandedChanged' so per-cell affordances
  *        can mirror the state.
  */
  void SetNavigatorExpanded(bool expanded);
  bool IsNavigatorExpanded() const;

  /**
  * \brief Give one cell the whole editor area, hiding its siblings; an empty
  *        or unknown id restores the grid.
  *
  *        Purely transient view state, deliberately implemented by toggling
  *        widget visibility: the splitter structure is untouched, so a
  *        maximized cell is invisible to 'SerializeLayout' and cannot be
  *        persisted. A layout change restores the grid first, because the cell
  *        set it was maximizing out of no longer exists afterwards.
  */
  void SetMaximizedCell(const QString& windowId);

  /** \brief The maximized cell's window id, empty when the grid is shown. */
  QString GetMaximizedCell() const;

  /**
  * \brief Each cell's rectangle within the editor, as a fraction of the whole,
  *        keyed by window id.
  *
  *        Read from the splitter proportions rather than from on-screen
  *        widget geometry. They are faithful once each splitter has a real
  *        extent; before that, Qt reports roughly even sizes whatever was
  *        set. While a cell is maximized the proportions captured on the way
  *        in are used, so the map describes the grid rather than the one
  *        visible cell - the same source 'SerializeLayout' reports.
  */
  std::vector<std::pair<QString, QRectF>> GetNormalizedCellRects() const;

  /**
  * \brief Raise a modal "loading layout" dialog, or take it down.
  *
  *   A dialog rather than an overlay widget, deliberately. The editor's cells
  *   are 'QVTKOpenGLNativeWidget's, and a raster widget stacked above nested
  *   render-to-texture widgets is not composited on top of them - an overlay
  *   covering the editor is painted and simply never seen. A dialog is a window
  *   of its own, with no compositing relationship to the editor's cells.
  *
  *   The caller must raise it, return to the event loop once so it is presented,
  *   and only then apply the layout: 'ApplyLayout' blocks the UI thread, and a
  *   thread that pumps no messages gets nothing composited, so anything raised
  *   after the rebuild starts stays invisible until it ends. Nothing is shown
  *   for a hidden editor.
  *
  *   The dialog is modal and the pumping excludes user input, but posted
  *   events and queued cross-thread calls are still delivered while it is up.
  *   'ApplyLayout' is guarded against being re-entered from there.
  *
  *   From Show until Hide the editor counts as busy ('IsBusy'),
  *   including the gap before the deferred apply starts, so the caller must
  *   always pair the two.
  */
  void ShowLayoutLoadFeedback();
  void HideLayoutLoadFeedback();

  /** \brief How a layout-editor request treats the layout editor: Toggle
   *         hides a visible one and shows a hidden one, Show only ever brings it
   *         up, Hide only ever takes it down. */
  enum class LayoutEditorRequest
  {
    Toggle,
    Show,
    Hide
  };

  /**
  * \brief Ask the hosting layer for the layout editor (emits
  *        'LayoutEditorRequested'). Entry point for furniture that cannot
  *        emit the editor's signal itself (e.g. a cell's context menu).
  */
  void RequestLayoutEditor(LayoutEditorRequest request);

  /**
  * \brief Re-initialize the geometry of the cell's geometry-authority
  *        component: every cell reachable from `windowId` over shared
  *        `Slice` or `Orientation` groups (the connected component of the
  *        slice/orientation link graph).
  *
  *   All component members are initialized to one shared geometry - the
  *   bounding geometry of the data storage's nodes as visible in the
  *   triggering cell ("last reinit wins") - via per-window initialization;
  *   cells outside the component (and other editors) are untouched, unlike
  *   the application-global Data Manager reinit. That reinit is left global:
  *   it is the rendering manager's path shared by every editor, so scoping it
  *   would change all of them; this call is the MxN-local way back to
  *   per-group geometry after it. It is a fit: the component's groups take
  *   the fitted values, and their offsets are kept.
  *
  * \throws mitk::Exception on an unknown window or when no data storage is set.
  */
  void ReinitSyncGroupGeometry(const QString& windowId);

  /**
  * \brief Construct a render-window widget with a caller-supplied id.
  *
  *   The id is the canonical, fully-qualified window name in the form
  *   `<multiWidgetName>__<bareSegment>`. It is registered with
  *   `RenderingManager` verbatim and is the same string that appears in the
  *   layout document's per-window 'id' field, in REST URLs, and in
  *   per-renderer DataNode property context keys. The editor neither
  *   prepends nor strips a prefix.
  *
  *   This is the canonical creation API; callers that need a deterministic
  *   id (e.g. the layout applier) should go through it. Internal positional
  *   creation (used by 'SetLayout(r, c)') uses a private nullary overload that
  *   delegates here with a collision-free `<multiWidgetName>__widget<i>` id.
  *
  *   The new cell is not placed in the splitter tree, and no 'SyncLinksChanged'
  *   is emitted for it: a caller placing cells refreshes the furniture once,
  *   when the cell set is complete ('LayoutChanged' or 'RefreshSyncControls').
  *
  * \param id  The fully-qualified window id (e.g. "mxn__widget0",
  *            "mxn__alpha"). Must be non-empty, must start with
  *            `<multiWidgetName>__`, and must not collide with an existing
  *            render-window in this editor.
  * \param viewDirection  The view direction the cell is created and initialized
  *            in.
  *
  * \return  Shared pointer to the newly constructed render-window widget.
  *
  * \pre  id is non-empty                                  (otherwise mitk::Exception)
  * \pre  id starts with `<multiWidgetName>__`             (otherwise mitk::Exception)
  * \pre  no existing render-window uses the same id       (otherwise mitk::Exception)
  *
  * \throws mitk::Exception on precondition violation.
  */
  RenderWindowWidgetPointer CreateRenderWindowWidget(const QString& id, mitk::AnatomicalPlane viewDirection);

  /**
  * \brief Serialize the current layout tree to a v3.0 JSON document
  *        (always strict mode).
  *
  *   Groups are emitted under their registered names: the name a loaded
  *   document gave them, or for a group created without one "main" at engine
  *   index 1 and otherwise `g_<n>`, where `<n>` is the engine index unless a
  *   loaded group already uses that name. Same engine state in produces the
  *   same group names out (round-trip stable).
  *
  *   Per-cell synchronization links are emitted for every linked dimension;
  *   `slice` / `zoom` / `pan` links carrying a non-identity offset use the
  *   object form (`{"target": ..., "offset": ...}`), all other links the
  *   string shorthand. Every window carries `"time": "global"`, so the output
  *   always meets ApplyLayout's v3.0 time requirement. Every registered group
  *   is declared in the top-level `groups` dict with its `select_all`,
  *   including one no cell references yet; a group that is not registered and
  *   only navigation links name is declared as an empty entry.
  *
  *   See 'mxn-layout-v3.schema.json' for the document shape this method emits.
  *
  * \pre  Must be called on the UI thread.
  * \pre  The root layout contains exactly one QSplitter (canonical post-load
  *       shape).
  *
  * \throws mitk::Exception if the layout-tree invariant is violated.
  */
  nlohmann::json SerializeLayout() const;

  /**
  * \brief Replace the layout with a dynamic layout and bind its data.
  *
  *   Validates the whole layout first, against the document and the data
  *   storage, and throws before anything changes:
  *   - the document passes the structural checks 'ApplyLayout' runs;
  *   - every 'groupNodes' entry names a group a window of the document
  *     links on selection;
  *   - every assignment and fit names a window of the document;
  *   - lookup tables only go to windows the document links on LUT;
  *   - volume renderings only go to 3D windows;
  *   - every volume rendering carries a transfer function;
  *   - every node is in the data storage.
  *
  *   Then it loads 'layout.document' as 'ApplyLayout' does. It makes every
  *   bound group show exactly its nodes, drawn bottom to top in the given
  *   order, writes the lookup tables (through 'SetLookupTable'), opacities
  *   and volume renderings for the named windows' renderers, and runs the
  *   fits. The global time range then covers all data the display shows, and
  *   the selected time point stays where it lies in it. 'IsBusy' is
  *   true throughout. Only renderer-specific properties are written. Nothing
  *   throws after the document is loaded.
  *
  * \throws QmitkMxNLayoutBusyException and mitk::Exception as 'ApplyLayout'
  *         does (from validation or loading), with the current layout
  *         untouched by validation failures.
  */
  void ApplyDynamicLayout(const QmitkMxNDynamicLayout& layout);

  /**
  * \brief Plain-data summary of one cell leaf in the layout tree.
  *
  *   Holds the per-cell fields that the layout document persists for a
  *   window besides its links -- identity (id), optional display label, view
  *   direction, render mode, and selection-group label -- without dragging
  *   the JSON or QSplitter shape across the API boundary. The view direction
  *   is carried in the document's vocabulary as a string; the render mode is
  *   the engine's RenderMode. The other dimensions' links are read through
  *   GetSyncLink.
  *
  *   Identity vs. display label: 'id' is the layout schema's required `id`
  *   field -- the fully-qualified, URL-segment-safe canonical window name
  *   (`<multiWidgetName>__<bareSegment>`), unique within the document, used
  *   verbatim as the engine-side render-window name and as the URL path
  *   segment for REST sub-resources. 'displayName' is the optional `name`
  *   field -- a free-form human-readable label, empty when absent.
  */
  struct WindowDescriptor
  {
    QString id;              // canonical fully-qualified window id
    QString displayName;     // optional human-readable label, empty when absent
    QString viewDirection;   // "axial" | "sagittal" | "coronal" | "original" | "free"
    RenderMode renderMode = RenderMode::TwoD;
    QString selectionGroup;  // links.selection group label
  };

  /**
  * \brief List all cell leaves in the current layout tree, in pre-order
  *        traversal order.
  *
  *   This is the engine query that the REST bridge layer (and any other
  *   consumer that needs to know which windows the editor currently has)
  *   should use. Returns plain structs - no JSON, no Qt widget pointers.
  *   The returned descriptors carry the canonical fully-qualified window
  *   id (`<multiWidgetName>__<bareSegment>`), the same string the bridge
  *   layer receives from REST URLs.
  *
  *   `SerializeLayout` shares the per-cell descriptor logic via
  *   `MakeWindowDescriptor` but performs its own splitter-tree walk to
  *   emit topology + sizes; both walks therefore agree on per-cell
  *   field values by construction.
  *
  * \pre  Must be called on the UI thread.
  * \pre  The root layout contains exactly one QSplitter (canonical
  *       post-load shape).
  *
  * \throws mitk::Exception if the layout-tree invariant is violated, or
  *         if a cell references a sync-group index with no entry in the
  *         engine's group-name registry.
  */
  std::vector<WindowDescriptor> ListWindowDescriptors() const;

  /**
  * \brief Apply a v2.0 or v3.0 JSON document.
  *
  *   Tears down all existing render windows and rebuilds from scratch (no
  *   positional reuse). On failure during construction, rolls back to a
  *   single default cell and rethrows.
  *
  *   See 'mxn-layout-v3.schema.json' for the accepted document shape. In a
  *   v2.0 document missing `links` keys default to unsynced per-cell
  *   singletons, and unknown link keys stay tolerated (silently ignored), so
  *   existing v2 files load unchanged unless they name a group 'global'. For a
  *   v3.0 document the `links` object is closed: an unknown link key, an
  *   unknown modifier, or an `offset` on a dimension that does not accept it
  *   (or of the wrong type) is rejected, and every window must carry
  *   `"time": "global"`.
  *
  *   The reserved group QmitkMxNGlobalGroupId always exists and takes no
  *   `groups` entry, also in strict mode; a link may target it only on an
  *   axis QmitkMxNSyncAxisAcceptsGlobal accepts (time, slice, crosshair) and
  *   is stored under the canonical id in any spelling. A group color or display name that the
  *   reserved group keeps to itself is ignored with a warning, like a
  *   malformed one.
  *
  *   Id contract: every window's `id` MUST already be in the canonical
  *   fully-qualified form `<multiWidgetName>__<bareSegment>` matching this
  *   editor's `multiWidgetName`. The loader does NOT prepend or strip a
  *   prefix; what the document holds is what the engine uses. Documents
  *   written for a different editor instance are rejected up-front with a
  *   message naming the offending id.
  *
  *   Group seeding: after the new cell tree is built, each group's runtime
  *   synchronized state (per-renderer 'visible' / 'layer') is seeded from
  *   the cell that appears first in document order whose links.selection
  *   names that group; remaining members are normalised to the seed. See
  *   the canonical rule on the schema's `groups` description.
  *
  *   Not re-entrant. The rebuild pumps the event loop to keep its progress
  *   dialog moving, so posted events and queued calls can run in the middle of
  *   it; a call made from there, while this one is still in progress, is
  *   rejected with 'QmitkMxNLayoutBusyException' and leaves the running apply
  *   untouched. See 'IsBusy'.
  *
  * \param doc  A parsed v2.0 or v3.0 layout document.
  *
  * \pre  Must be called on the UI thread.
  *
  * \throws QmitkMxNLayoutBusyException if another 'ApplyLayout' on this editor
  *         is still in progress.
  * \throws mitk::Exception on: version neither "2.0" nor "3.0"; structural
  *         shape violation; id not starting with `<multiWidgetName>__`;
  *         duplicate window ids; unknown view_direction; missing group
  *         reference in strict mode; v3 links-closure violation (unknown
  *         link key / modifier, misplaced or mistyped offset); a v3 window
  *         without `links.time` or with a time target other than 'global';
  *         the reserved group 'global' as a link target where it is not
  *         accepted, or as a `groups` key; nlohmann parse / type errors (rewrapped from
  *         'nlohmann::json::exception' subtypes).
  */
  void ApplyLayout(const nlohmann::json& doc);

  /**
  * \brief True while an 'ApplyLayout' or 'ApplyDynamicLayout' is in progress,
  *        including its rollback on failure, while a grid change ('SetLayout',
  *        'AddGridRow', 'AddGridColumn') or the fit of cells built while the
  *        editor was hidden lets the event loop lay out the cells, and while
  *        a layout load announced by
  *        'ShowLayoutLoadFeedback' has not yet been closed by
  *        'HideLayoutLoadFeedback'.
  *
  *   The cell tree is torn down and half rebuilt during that time. Code that
  *   can run from the event loop the rebuild pumps (posted events, queued
  *   cross-thread calls) must check this and leave the editor alone while it
  *   is true.
  */
  bool IsBusy() const;

  /**
  * \brief Changes the camera of window 'windowId' by running 'change' on its
  *        renderer.
  *
  *   The camera the cell shows afterwards becomes the value of its zoom and
  *   pan groups (a 3D cell's only of its zoom group), so every member of
  *   those groups follows. Callers that set a cell's camera explicitly (e.g.
  *   over REST) go through this, because the display may be hidden: cells
  *   built while it is hidden are fitted to their size once it is shown, and
  *   such a cell runs 'change' again after that and passes its camera to its
  *   groups once more. Such a cell keeps every change, in call order,
  *   until its fit has run or it is removed, so memory and the time to show
  *   the display grow with the calls made in between.
  *
  * \throws mitk::Exception if 'windowId' names no window with a renderer.
  *         Whatever 'change' throws on its first run reaches the caller.
  */
  void SetCamera(const QString& windowId, const std::function<void(mitk::BaseRenderer*)>& change);

  /**
  * \brief Moves the camera of 2D window 'windowId' to 'position' on its plane,
  *        as mitk::CameraController::MoveCameraToPoint() takes it.
  *
  *   The position the cell shows afterwards, within its panning range at the
  *   zoom it shows, becomes the value of its pan group, so the group's
  *   members follow. Its zoom group keeps its value: unlike SetCamera(), a
  *   cell at its zoom-out limit does not pass that limit on. A cell whose fit
  *   waits for the display to be shown moves again after that fit, as with
  *   SetCamera().
  *
  * \throws mitk::Exception if 'windowId' names no window with a renderer, or a
  *         3D window.
  */
  void SetCameraPosition(const QString& windowId, const mitk::Point2D& position);

  /**
  * \brief Sets the interactions users cannot perform on this widget.
  *
  *   Takes effect at once in every existing cell and in cells created later;
  *   may be called at any time, before or after 'InitializeMultiWidget'. Emits
  *   'LayoutLocksChanged' only if the set changes.
  */
  void SetLayoutLocks(QmitkMxNLayoutLocks locks);

  /** \brief The interactions currently locked for users on this widget. */
  QmitkMxNLayoutLocks GetLayoutLocks() const;

  /**
  * \brief True (and 'rows' / 'columns' filled) when the current layout is a
  *        rectangular grid.
  *
  *   A rectangular grid is: the root splitter is vertical, every child is a
  *   horizontal splitter, each holds only 'QmitkRenderWindowWidget' cells, and
  *   all rows have the same non-zero cell count. Derived from the actual
  *   splitter tree, so it is correct even when the stored 'GetRowCount()' is 0
  *   (a loaded layout) or otherwise does not match the tree. The grid-op
  *   guards and the layout editor's grid buttons read this rather than the
  *   stored counts.
  */
  bool ResolveGridShape(int& rows, int& columns) const;

  /**
  * \brief Append one fresh, empty cell to the right of every row of a
  *        rectangular grid (r x c -> r x (c+1)).
  *
  *   Existing cells keep their widgets, ids, sync links, node selection, and
  *   tree positions untouched; only the trailing column is new. New cells come
  *   from the nullary 'CreateRenderWindowWidget()' (collision-free id, default
  *   sync group 1, all data shown), then are added to the right of each row.
  *   Cell ids are no longer row-major after this call (they carry uniqueness
  *   only); the splitter tree, not the id, is the authority on cell position.
  *   No-op (with a 'MITK_WARN') when the current layout is not a rectangular
  *   grid.
  */
  void AddGridColumn();

  /**
  * \brief Remove the rightmost cell of every row of a rectangular grid
  *        (requires >= 2 columns; otherwise a no-op).
  *
  *   Survivors are untouched. Each removed cell is torn down in the order the
  *   surrounding ownership rules require: its selection-group index is captured
  *   before removal (removal can destroy the cell and its utility widget, so
  *   reading the index afterwards would be use-after-free), the active render
  *   window is repointed to a surviving cell first if it is among those removed
  *   (the active pointer is a strong reference, so an unreset active cell would
  *   outlive the map erase and linger as a ghost), then the cell is removed, its
  *   'm_CellSyncLinks' entry erased, and its former selection group reclaimed if
  *   it is now empty.
  */
  void RemoveGridColumn();

  /**
  * \brief Append a fresh, empty bottom row (a new horizontal row-split of
  *        'columnCount' fresh cells). Existing cells untouched. No-op (with a
  *        'MITK_WARN') when the current layout is not a rectangular grid.
  */
  void AddGridRow();

  /**
  * \brief Remove the bottom row of a rectangular grid (requires >= 2 rows;
  *        otherwise a no-op) and its cells (same per-cell teardown as
  *        'RemoveGridColumn'), then delete the emptied bottom row-splitter -
  *        destroying a row's cells does not delete their parent 'QSplitter', and
  *        a leftover childless split node would break 'ResolveGridShape' and the
  *        'SerializeLayout' tree walk.
  */
  void RemoveGridRow();

public Q_SLOTS:

  // mouse events
  void wheelEvent(QWheelEvent* e) override;
  void mousePressEvent(QMouseEvent* e) override;
  void moveEvent(QMoveEvent* e) override;

  /**
  * \brief Slot wrapper around 'ApplyLayout'. Loads a v2.0 or v3.0 layout
  *        document (replaces the current cell tree).
  *
  * \param jsonData  Pointer to a parsed layout document. Must not be null
  *                  and must not represent a JSON null value.
  *
  * \pre   jsonData != nullptr                            (otherwise mitk::Exception)
  * \pre   !jsonData->is_null()                           (otherwise mitk::Exception)
  *
  * \throws mitk::Exception (rethrown from 'ApplyLayout') on null pointer,
  *         JSON null value, or any of the 'ApplyLayout' failure conditions.
  */
  void LoadLayout(const nlohmann::json* jsonData);

  /**
  * \brief Slot wrapper around 'SerializeLayout'. Writes the current layout
  *        as a v3.0 JSON document (pretty-printed) to 'outStream'.
  *
  *   No-op if 'outStream' is null. Otherwise emits the JSON returned by
  *   'SerializeLayout' followed by a newline.
  *
  * \param outStream  Output stream. May be null (no-op).
  *
  * \throws mitk::Exception (rethrown from 'SerializeLayout') if the layout
  *         tree is in an invariant-violating state (e.g. no top-level
  *         splitter).
  */
  void SaveLayout(std::ostream* outStream);


Q_SIGNALS:

  void WheelMoved(QWheelEvent *);
  void Moved();
  void LayoutChanged();
  void SyncGroupAdded(const GroupSyncIndexType index, const QString& label);
  void CleanViewChanged(bool cleanView);
  void NavigatorExpandedChanged(bool expanded);

  /** \brief The maximized cell changed; empty id means the grid is back. */
  void MaximizedCellChanged(const QString& windowId);

  /** \brief Editor-wide crosshair visibility changed, so per-cell affordances
   *         can mirror it. */
  void CrosshairVisibilityChanged(bool visible);

  /**
  * \brief A divider was dragged, so the cells still are what they were but no
  *        longer where. Surfaces the splitters' own 'splitterMoved' without
  *        exposing the tree, for anything mirroring the layout's proportions.
  */
  void LayoutProportionsChanged();

  /**
  * \brief A selection group's display label changed (cosmetic rename);
  *        per-cell group selectors update their row text.
  */
  void SyncGroupLabelChanged(const GroupSyncIndexType index, const QString& label);

  /**
  * \brief Something about the per-dimension links or the group cosmetics
  *        changed; structural furniture (layout editor, barcodes, frames,
  *        plates) re-reads the engine state.
  */
  void SyncLinksChanged();

  /**
  * \brief The cells were moved to show their groups' values. A cell that could
  *        not follow does not move, so this is the moment its GetOutOfRange may
  *        have changed although it did not render.
  */
  void GroupValuesProjected();

  /**
  * \brief The view direction of a cell (see GetViewDirection) changed.
  *
  *   Emitted once per changed cell when the operation that changed it is
  *   complete, also for the members an orientation group relays to. A
  *   direction can change without the camera moving (a 'Free' group turned
  *   back to the direction it still shows), so a render is no reliable sign
  *   of it. Not emitted while a layout is applied ('LayoutChanged' covers
  *   that).
  */
  void ViewDirectionChanged(const QString& windowId);

  /**
  * \brief A cell asked for the layout editor: its sync barcode toggles the
  *        view, its context menu shows it. The hosting layer (the BlueBerry
  *        editor part) acts on the request; the module only relays it.
  */
  void LayoutEditorRequested(QmitkMxNMultiWidget::LayoutEditorRequest request);

  /** \brief The lock set changed; 'locks' is the new set. */
  void LayoutLocksChanged(QmitkMxNLayoutLocks locks);

protected:

  /**
  * \brief Look up the connector backing the synchronization group with the
  *        given index. Returns nullptr if no group with that index exists.
  *
  *   Internal accessor that all in-class code goes through (rather than
  *   reaching into 'm_SynchronizedWidgetConnectors' directly), keeping the
  *   map encapsulated. Exposed as 'protected' so a test-only subclass can
  *   surface it for white-box assertions on connector identity / state
  *   preservation; production code outside the class hierarchy must not
  *   depend on this.
  */
  QmitkSynchronizedWidgetConnector* GetSyncGroupConnector(const GroupSyncIndexType index) const;

  /** \brief Number of currently registered synchronization groups. */
  std::size_t GetSyncGroupCount() const;

  /**
  * \brief Number of member applications performed by orientation
  *        propagation since construction.
  *
  *   Test seam (surfaced by a test-only subclass, like
  *   'GetSyncGroupConnector'): one plane change relayed to N group members
  *   increments this by exactly N; a propagation cycle would inflate it.
  */
  unsigned int GetOrientationApplyCount() const;

  /** \brief Fits the cells whose fit was deferred while the editor was hidden. */
  void showEvent(QShowEvent* event) override;

private:

  void SetLayoutImpl() override;

  /**
  * \brief Positional convenience overload used by 'SetLayout(r, c)' (and so by
  *        'InitializeMultiWidget') and by the grid operations.
  *
  *   Picks the smallest non-negative `i` such that
  *   `<multiWidgetName>__widget<i>` is not already used as an id in this
  *   editor, then delegates to the explicit-id overload. This replaces the
  *   old `widget<count>` form, which silently collided when custom-id'd
  *   cells already used the same index.
  */
  QmitkAbstractMultiWidget::RenderWindowWidgetPointer CreateRenderWindowWidget();

  QmitkAbstractMultiWidget::RenderWindowWidgetPointer GetWindowFromIndex(size_t index);

  /**
  * \brief The root vertical splitter of the cell tree
  *        ('layout()->itemAt(0)->widget()' as a 'QSplitter'), or nullptr when
  *        the editor has no splitter-based layout. The single access point the
  *        grid ops and 'ResolveGridShape' share with 'SerializeLayout' /
  *        'ListWindowDescriptors'.
  */
  QSplitter* RootSplitter() const;

  /**
  * \brief Replace the splitter tree with a GetRowCount() x GetColumnCount()
  *        grid filled row by row from 'readingOrder'.
  *
  * \throws mitk::Exception if an id in 'readingOrder' names no cell of this
  *         editor.
  */
  void BuildGridTree(const std::vector<QString>& readingOrder);

  /** \brief The top-left cell of the tree (first in reading order), or nullptr
  *          without a tree. */
  QmitkAbstractMultiWidget::RenderWindowWidgetPointer FirstCellInReadingOrder() const;

  /**
  * \brief Configure every layout splitter: relay its 'splitterMoved' to
  *        'LayoutProportionsChanged' and make its children non-collapsible.
  *
  *        Splitters are created in several places (grid builder, layout
  *        loader, grid operations), so the tree is walked
  *        after a structural change instead of wiring each construction
  *        site. The connection is unique, which makes re-walking idempotent,
  *        and the walk is by child index rather than findChildren so
  *        splitters that belong to a render window rather than the layout
  *        stay out of it.
  *
  *        A collapsed window looks like a missing one and the layout format
  *        cannot express it, so a divider stops at the window's minimum size.
  *        The shared layout manager keeps Qt's default for the other
  *        multi-widget editors.
  */
  void ConfigureLayoutSplitters();

  /**
  * \brief Applies the current layout locks to one cell's chrome (sync barcode
  *        click, Data button).
  *
  *   Cell creation and 'SetLayoutLocks' both go through here, so a cell
  *   created later and a cell re-gated by a live change end up alike.
  */
  void ApplyLayoutLocksToCell(QmitkRenderWindowWidget& cell);

  /**
  * \brief Tear down a single cell during grid surgery: capture its selection
  *        group index (before removal, see below), remove it from the
  *        render-window registry, erase its 'm_CellSyncLinks' entry, and reclaim
  *        its former selection group if that group is now empty. The index must
  *        be read before 'RemoveRenderWindowWidget' because that call can drop
  *        the cell's last owning reference and destroy it (and its utility
  *        widget). Does not repoint the active render window - the caller does
  *        that once, before removing any cell, so it can pick a survivor.
  */
  void DetachAndDestroyCell(QmitkRenderWindowWidget* cell);

  /**
  * \brief If the active render window is among 'removalSet', repoint it to the
  *        surviving top-left cell (tree row 0, column 0) before any removal.
  *        Neither trailing-edge removal touches that cell, and the active
  *        pointer is a strong reference: leaving it on a doomed cell would keep
  *        that cell alive and visible after its registry entry is erased.
  */
  void ResetActiveIfRemoved(const std::vector<QmitkRenderWindowWidget*>& removalSet);

  /**
  * \brief Common tail of the four grid ops: re-derive the grid shape from the
  *        mutated tree, store it via 'SetGridDimensions' (keeping the
  *        rows*columns == cell-count invariant), and emit 'LayoutChanged' so the
  *        group cards, the plates and other furniture refresh. Counts are set
  *        before the signal so no listener observes a counts-vs-tree mismatch.
  */
  void FinalizeGridSurgery();

  /**
  * \brief Recursive serializer for a 'split' subtree. Emits a v3 JSON node.
  *
  *   The root's 'size' field is omitted not by a flag but structurally:
  *   the parent loop attaches 'size' to each child before pushing into
  *   the children array; the root, having no parent loop, never gets one.
  *
  *   The 'groupNames' map provides the bare group name for each engine-
  *   internal sync-group index encountered in the cell tree. It must be
  *   pre-populated by the caller before recursing.
  */
  nlohmann::json SerializeSplitter(const QSplitter* splitter,
                                   const std::map<GroupSyncIndexType, std::string>& groupNames) const;

  /**
  * \brief Build a 'WindowDescriptor' for a single cell.
  *
  *   Centralizes the per-cell field lookup: id from the cell's render-window
  *   name (used verbatim, no prefix translation), display name from the
  *   cell's own state, view-direction from the slice-navigation controller's
  *   default direction, selection group label from the engine's group-name
  *   registry. Both 'ListWindowDescriptors' and 'SerializeSplitter' use this
  *   so the per-cell descriptor logic lives in one place.
  *
  * \pre  cell != nullptr
  * \pre  cell's sync-group index has an entry in 'm_GroupNameByIndex'
  *
  * \throws mitk::Exception on precondition violation.
  */
  WindowDescriptor MakeWindowDescriptor(const QmitkRenderWindowWidget* cell) const;

  /**
  * \brief Recursive constructor for a 'split' subtree. Returns a freshly
  *        allocated QSplitter with the cell tree below.
  *
  *   Window leaves are created via 'CreateRenderWindowWidget(id, viewDirection)' using the
  *   document's id verbatim, then re-parented to the new splitter and moved
  *   into their target sync group via 'SetSynchronizationGroup'.
  */
  QSplitter* BuildSplitterFromJson(const nlohmann::json& splitNode,
                                   const std::map<std::string, GroupSyncIndexType>& nameToInt,
                                   QSplitter* parentSplitter);

  /**
  * \brief Group seeding pass for ApplyLayout.
  *
  *        Runs after the new cell tree has been constructed (so cells are
  *        registered under their qualified names). For each referenced
  *        group, the cell that appears first in document order in
  *        'seedingOrder' becomes that group's seed. Its per-renderer node
  *        properties (visible, layer) are written into the connector via
  *        'SeedFromMember', then propagated to every other member of the
  *        group via 'SynchronizeWidget'. Pre-seeding divergence between the
  *        seed and other members is reported via 'MITK_WARN', capped to a
  *        small budget.
  *
  *        Group-scoped state in the layout document's 'groups' dict
  *        (e.g. 'select_all') is set by the caller before this method runs
  *        and is not touched here.
  *
  * \note  Cost of the propagation pass on a group is O(N_nodes * N_members^2):
  *        for each of the N_members cells, 'SynchronizeWidget' iterates the
  *        selected node list and writes per-cell visibility, which fans
  *        back through the connector to each of the (N_members - 1) other
  *        already-connected widgets. Acceptable for typical layouts (a few
  *        cells, hundreds of nodes); worth re-checking for groups with
  *        many members and very large data storages.
  *
  * \param seedingOrder  Pre-order (windowId, groupName) pairs captured
  *                      during PrewalkValidate.
  * \param nameToInt     Resolved layout group-label to engine-internal
  *                      sync-group index mapping.
  */
  void SeedAndNormalizeGroups(
    const std::vector<std::pair<std::string, std::string>>& seedingOrder,
    const std::map<std::string, GroupSyncIndexType>& nameToInt);

  /**
  * \brief Tear down the current cell set: drop strong refs (cells
  *        self-destruct), delete the layout/splitter tree, clear sync-group
  *        connectors, null the active-widget pointer.
  *
  *   Used by 'ApplyLayout' before construction and by 'RollBackToSingleDefaultCell'.
  */
  void TearDownAllCells();

  /**
  * \brief Restyle every cell's frame from its group identity, and be the single
  *        authoritative MxN writer of the border stylesheet. The border color is
  *        the cell's mono group hue, or a neutral gray when it is ungrouped or
  *        heterogeneous - carried by every cell, active or not, so an active
  *        grouped cell keeps its hue. Active-ness is marked by white corner
  *        brackets the cell overlay paints on top. Connected to
  *        'SyncLinksChanged' and 'LayoutChanged', and invoked on the active-cell
  *        change (which repaints the overlays). Never routes through the shared
  *        'SetDecorationColor' (which would leak to StdMultiWidget).
  */
  void RefreshFrameColors();

  /**
  * \brief The engine index of the selection connector for the string group
  *        'group', allocating (and tracking for later reclaim) one when the
  *        group has no connector yet.
  */
  GroupSyncIndexType EnsureSelectionGroupIndex(const std::string& group);

  /**
  * \brief Deregister a selection connector once its last member has left, but
  *        only if this class allocated it (see 'EnsureSelectionGroupIndex');
  *        document- and default-seed connectors persist even when empty.
  */
  void ReclaimSelectionGroupIfEmpty(GroupSyncIndexType index);

  /**
  * \brief Push each cell's per-dimension group membership to its utility-strip
  *        sync barcode (one hue per linked dimension, a gap otherwise).
  *        Connected to 'LayoutChanged' and 'SyncLinksChanged'.
  */
  void RefreshSyncBarcodes();

  /**
  * \brief Recovery path when 'ApplyLayout' construction fails part-way.
  *        Drains whatever was partially built and re-runs the default
  *        single-cell initialisation so the editor stays in a usable state.
  *        The rolled-back single-cell state has no preset name to claim,
  *        so 'm_LayoutName' is cleared (via 'TearDownAllCells'); a
  *        subsequent 'SerializeLayout' emits no top-level 'name' field.
  */
  void RollBackToSingleDefaultCell();

  /**
  * \brief Install the display-action handler: the editor's own scroll,
  *        click, move and zoom, which step its groups' values, and Core's
  *        synchronized level-window with the editor's membership predicates.
  *
  *   Everything reads 'm_CellSyncLinks' live at event time, so link changes
  *   take effect without re-wiring.
  */
  void InstallSynchronizedHandler();

  /**
  * \brief Membership predicate: do 'sender' and 'target' share their group
  *        for 'dimension'?
  *
  *   Both renderers must be cells of this editor (qualified-name prefix);
  *   foreign senders and targets are always rejected, which keeps several
  *   editors' broadcasts (each observes every interaction event
  *   application-wide) from double-handling each other's windows.
  */
  bool IsNavTarget(QmitkMxNSyncDimension dimension,
                   const mitk::BaseRenderer* sender,
                   const mitk::BaseRenderer* target) const;

  /**
  * \brief Sender classification for the level-window gesture: foreign for a
  *        renderer that is not a cell of this editor (so that several
  *        editors' broadcasts do not double-handle each other's windows),
  *        ungrouped for a cell without a windowing link (the node-global
  *        write keeps it coupled to the global level/window controls),
  *        grouped otherwise.
  */
  mitk::DisplayActionEventFunctions::LevelWindowScope WindowingScopeOf(const mitk::BaseRenderer* sender) const;

  /**
  * \brief Membership predicate for a grouped sender's level-window gesture:
  *        both renderers are cells of this editor sharing a windowing group.
  */
  bool IsWindowingTarget(const mitk::BaseRenderer* sender, const mitk::BaseRenderer* target) const;

  /**
  * \brief The group's seed cell for a dimension: the pre-order first cell
  *        linking the group that can seed its value (see
  *        IsConvergenceApplicable), skipping the cells in 'excluded'. Empty
  *        string if no other cell qualifies.
  */
  QString FindSyncGroupSeed(QmitkMxNSyncDimension dimension, const std::string& group,
                            const std::set<QString>& excluded = {}) const;

  /**
  * \brief Record 'group' in the hue-assignment order if it is new
  *        (see GetSyncGroupColor).
  */
  void RegisterGroupForHue(const std::string& group);

  /**
  * \brief Whether the group exists: it is registered, or a live cell links it
  *        on any dimension.
  */
  bool SyncGroupExists(const std::string& id) const;

  /**
  * \brief Remove the renderer-specific 'propertyKeys' of cell 'windowId' from
  *        every node. Cell ids are reused and a renderer-specific value
  *        outranks the node-global one, so a leftover would restyle whichever
  *        cell next takes the id - or keep an unlinked cell detached from the
  *        global controls.
  */
  void RemoveCellRendererProperties(const QString& windowId, std::initializer_list<const char*> propertyKeys);

  /**
  * \brief Clear the whole renderer-specific property list of cell 'windowId'
  *        on every node, for a cell that goes away: whatever was written for
  *        its renderer would otherwise restyle the next cell under its id.
  */
  void ClearCellRendererProperties(const QString& windowId);

  /**
  * \brief Shared member loop of 'SetLevelWindow' / 'AdjustLevelWindow':
  *        validate, resolve the cell's `Windowing` group, and run 'modify'
  *        on the level window of every target (renderer-specific for group
  *        members, node-global for an unlinked cell).
  */
  void ApplyLevelWindow(const QString& windowId, mitk::DataNode* node,
                        const std::function<void(mitk::LevelWindow&)>& modify);

  /**
  * \brief Relay a plane change of 'sourceId' to its `Orientation` group; the
  *        affected cells return to 'componentGeometry', the reference
  *        geometry of the source's component from before the change, and
  *        show their groups' values in the new plane.
  *
  *   A plane change re-initializes each turned cell from the data it shows;
  *   the turned members of a component would otherwise converge to one of
  *   them, narrowing the others to that cell's data. Members are set through
  *   the silent utility-widget path (no signal re-emission); the depth guard
  *   additionally drops any change that arrives while a relay is in flight,
  *   so propagation can never cycle.
  */
  void PropagateOrientation(const QString& sourceId, mitk::AnatomicalPlane viewDirection,
                            const mitk::TimeGeometry* componentGeometry);

  /**
  * \brief Whether the axis applies to the renderer's current render mode
  *        (see IsAxisApplicable).
  */
  static bool IsAxisApplicableTo(const mitk::BaseRenderer* renderer, QmitkMxNSyncAxis axis);

  /**
  * \brief The window the name-based lookups ("axial", "3d", ...) resolve to:
  *        the active cell if it renders in 'mode', else the first cell in
  *        document order that does, else the active cell. Null only while no
  *        cell is active.
  */
  QmitkRenderWindow* RenderWindowForMode(RenderMode mode) const;

  /** The cell a selected position in the ActiveWindow scope reads and moves:
   * RenderWindowForMode(RenderMode::TwoD).
   * \throws mitk::NoRenderWindowException while no cell is active. */
  RenderWindowWidgetPointer SelectedPositionCell() const;

  /** The id of the cell a selected position in the Window scope names: 'widgetName' itself, or
   * the cell an alias ("axial", "3d", ...) resolves to, as GetRenderWindow resolves it.
   * Expects arguments CheckSelectedPositionArguments accepted. */
  QString SelectedPositionWindowId(const QString& widgetName) const;

  /** \brief IsAxisApplicable for a live cell id; false for an unknown one. */
  bool IsDimensionApplicable(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /** \brief IsConvergenceApplicable for a renderer. */
  static bool IsConvergenceApplicableTo(const mitk::BaseRenderer* renderer, QmitkMxNSyncDimension dimension);

  /** \brief IsConvergenceApplicable for a live cell id; false for an unknown one. */
  bool ConvergesOn(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /**
  * \brief The other live cells that share the group of 'windowId' for
  *        'dimension' and to which the dimension applies; empty while
  *        'windowId' is unlinked or the dimension does not apply to it.
  */
  std::vector<QString> ActiveGroupPeers(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /**
  * \brief One step of a camera interaction in a 3D cell: its zoom sets the
  *        zoom group's value; its pan and (for a 'Free' cell) its turn are
  *        relayed to its pan and orientation groups. Both values are stored
  *        first and shown once.
  *
  *   A 3D camera has no zoom limit, so the half-height it shows after the
  *   step, times its zoom factor, is the zoom group's value. A pan group holds
  *   plane coordinates, which a 3D camera cannot show: the other 3D members
  *   move by the focal point's world translation, and the group's value by
  *   that translation's part in the plane its value was taken on, measured in
  *   a 2D member that shows it; without such a member the value stays. No 2D
  *   member's camera is read back. The turn relays the camera direction and
  *   view-up.
  */
  void OnThreeDCameraStep(const QString& windowId, const QmitkMxN3DCameraState& from,
                          const QmitkMxN3DCameraState& to);

  /**
  * \brief Relay the pan of a 2D cell's gesture to the 3D members of its pan
  *        group, which cannot show the group's plane coordinates.
  *
  * \param sender     The gesture's 2D cell.
  * \param panVector  The step the gesture made the pan group's value take, in
  *                   the sender's plane coordinates (see
  *                   QmitkMxN3DCamera::PlaneToWorld).
  */
  void RelayTwoDPanToThreeD(const mitk::BaseRenderer* sender, const mitk::Vector2D& panVector);

  /** \brief The body of 'ApplyLayout'; the caller holds the busy flag. */
  void LoadLayoutDocument(const nlohmann::json& doc);

  /** \brief The checks 'ApplyDynamicLayout' runs before it changes anything. */
  void ValidateDynamicLayout(const QmitkMxNDynamicLayout& layout) const;

  /** \brief The bounding geometry, time included, of the data visible in
  *          any cell; null when none is. */
  mitk::TimeGeometry::ConstPointer ComputeShownTimeGeometry() const;

  /** \brief Fit one cell, alone, to the data visible in it. */
  void FitCellToVisibleData(const QString& windowId);

  /**
  * \brief Initialize every cell of the geometry-authority component of
  *        'windowId' (see 'ReinitSyncGroupGeometry') to 'geometry', as a fit
  *        (see InitializeCells).
  */
  void InitializeGeometryComponent(const QString& windowId, const mitk::TimeGeometry* geometry);

  /**
  * \brief Lay out the editor, then fit the camera of each cell of
  *        'windowIds' to the size it is laid out to: a 2D cell's camera to
  *        its plane, a 3D cell's view to its geometry.
  *
  *   For cells created since the event loop last ran. A fitted camera gives
  *   the cell's zoom and pan groups their values only while they have none
  *   (a new cell's own groups, a new group); otherwise the cell shows the
  *   groups' values. While the editor is hidden, nothing can be laid out: the
  *   fit is deferred until it is shown. That holds as well when a call
  *   delivered by the event pass that lays the cells out hides the editor.
  *   The global time range and step are kept.
  */
  void FitNewCellsToTheirSize(const std::vector<QString>& windowIds);

  /** \brief The deferred part of 'FitNewCellsToTheirSize', run once the
  *          editor is shown. */
  void FitCellsDeferredWhileHidden();

  /**
  * \brief Turn the members of an orientation group whose direction is 'Free'
  *        to the camera direction of its anchor, the first member in layout
  *        order. A view initialization that turned the anchor anterior thus
  *        turns the whole group anterior, while any other member it turned
  *        returns to the group's direction.
  */
  void ConvergeFreeOrientationGroup(const std::string& group);

  /**
  * \brief Give every 3D cell the camera direction it is meant to have after
  *        a view initialization turned it anterior: its canonical direction,
  *        or for a 'Free' orientation group the group anchor's.
  */
  void RestoreThreeDViewDirections();

  /**
  * \brief Put a cell into 3D rendering: mapper, camera setup and the MxN
  *        interactor style. Does not initialize the view.
  */
  void SwitchCellToThreeD(QmitkRenderWindowWidget* cell);

  /**
  * \brief Install the MxN interactor style on a cell whose mapper is already
  *        3D. A no-op for a cell without an interactor.
  */
  void InstallThreeDInteractorStyle(QmitkRenderWindowWidget* cell);

  /**
  * \brief Take a cell out of the 'free' state before it renders 2D: leave its
  *        orientation group, whose camera it cannot follow, and drop it from
  *        the free cells.
  * \return Whether the cell was free.
  */
  bool ReleaseFreeCellForTwoD(const QString& windowId);

  /** \brief Steps after a cell started rendering 2D: the 2D-only links are active again. */
  void FinishTwoDAdoption(const QString& windowId);

  /** \brief Steps after a cell started rendering 3D and its view was initialized. */
  void FinishThreeDAdoption(const QString& windowId);

  /**
  * \brief Bring cells whose renderer mapper was switched by someone else
  *        (e.g. the Render Window Manager) in line with this editor's 3D
  *        bookkeeping: a cell whose mapper differs from m_SeenRenderModes, a
  *        2D cell still marked free, and a 3D cell that lost the MxN
  *        interactor style. Such a switch never goes through SetRenderMode,
  *        whose early return on an unchanged mode is why this cannot reuse it.
  */
  void ReconcileExternalRenderModes();

  /**
  * \brief Point a 3D cell's camera along its canonical view direction
  *        (see ViewDirection). No-op for a 2D cell, a 'Free' cell and a
  *        cell without geometry yet.
  */
  void ApplyThreeDViewDirection(const QString& windowId);

  /** \brief Re-apply the view direction of this editor's 3D cells after a
   *         view initialization turned them anterior. */
  void OnViewsInitialized();

  /** \brief A rotation of a 3D cell's camera by the user. */
  void OnThreeDCameraRotated(const QString& windowId);

  /**
  * \brief Cells reachable from 'windowId' over shared `Slice` or
  *        `Orientation` groups other than 'global' (the geometry-authority
  *        component, always including 'windowId' itself), in pre-order.
  */
  std::vector<QString> ComputeGeometryComponent(const QString& windowId) const;

  /**
  * \brief The reference geometry of the geometry-authority component of
  *        'windowId': that of the component's pre-order first member other
  *        than 'windowId'. Null for a cell alone in its component, and
  *        without a realized geometry.
  */
  const mitk::TimeGeometry* ComponentReferenceGeometry(const QString& windowId) const;

  /**
  * \brief Align every member of the geometry-authority component of
  *        'windowId' to its ComponentReferenceGeometry(): the cell that
  *        changed adapts to the rest.
  */
  void EnforceComponentGeometry(const QString& windowId);

  /**
  * \brief Align every member of the geometry-authority component of
  *        'windowId' to 'referenceGeometry'. Members whose geometry already
  *        matches are left alone; without a reference geometry nothing
  *        happens (deferred to the next reinit). A re-initialized member
  *        keeps its groups' values and the time step; only a member that had
  *        no geometry yet is fitted. The caller shows the groups' values
  *        afterwards.
  */
  void EnforceComponentGeometry(const QString& windowId, const mitk::TimeGeometry* referenceGeometry);

  /**
  * \brief Per-cell synchronization links (all dimensions except selection,
  *        which lives in the connector registry). Groups indexed by the
  *        dimension's position in 'QmitkMxNAllSyncDimensions'; the typed
  *        offsets are meaningful only while the matching dimension is
  *        linked.
  */
  struct CellSyncLinks
  {
    std::array<std::optional<std::string>, QmitkMxNAllSyncDimensions.size()> groups;
    int sliceOffset = 0;
    double zoomOffset = 1.0;
    mitk::Vector2D panOffset = mitk::Vector2D(0.0);
  };

  std::map<QString, CellSyncLinks> m_CellSyncLinks;

  // ----- Slice and crosshair state -----
  //
  // A slice group holds a cut point P, a crosshair group a cursor C, both in
  // world coordinates. Every member shows them: a 2D member the slice nearest
  // to P plus its offset (parked at its edge slice when that lies outside its
  // stack), every member C as its crosshair point. Gestures and writers set
  // the values; projections only read them, so linked windows cannot drift.
  // The values of 'global' live in mitk::GlobalPosition and are shared with
  // every other editor; a cell without a link is a group of one.

  /** \brief Marks the editor's own projections; slice changes inside one are not gestures. */
  class NavigationWrite;

  /** \brief The values of the named slice and crosshair groups, by group id. */
  std::map<std::string, mitk::Point3D> m_GroupCutPoints;
  std::map<std::string, mitk::Point3D> m_GroupCursors;

  /** \brief The values of the groups of one (unlinked cells), by window id. */
  std::map<QString, mitk::Point3D> m_CellCutPoints;
  std::map<QString, mitk::Point3D> m_CellCursors;

  /** \brief Depth of 'NavigationWrite'. */
  unsigned int m_NavigationWriteDepth = 0;
  /** \brief The global position changed while a 'NavigationWrite' was open. */
  bool m_GlobalPositionChangedDuringWrite = false;
  /** \brief Cells whose slice changed while a 'NavigationWrite' was open. */
  std::set<QString> m_SliceChangesDuringWrite;

  /** \brief Windows this editor initialized itself in the view geometry change it opened
   *         (see RunOwnInitialization); their entries of ViewGeometryChangedEvent are done. */
  std::set<const vtkRenderWindow*> m_OwnInitializedWindows;
  /** \brief An own initialization that opened the view geometry change is running. */
  bool m_InOwnViewGeometryChange = false;
  /** \brief The time point selected when the running own view geometry change opened. */
  mitk::TimePointType m_OwnChangeTimePoint = 0.0;

  std::map<QString, unsigned long> m_SliceObserverTags;
  unsigned long m_GlobalPositionObserverTag = 0;
  unsigned long m_ViewGeometryObserverTag = 0;

  /** \brief The effect of an initialization this editor runs on its own cells. */
  enum class InitEffect
  {
    Fit,       /**< the cells' slice groups take the fitted center */
    KeepValues /**< the cells get a new geometry; every value stays and is shown on it, the
                    selected time point included where the new time geometry covers it */
  };

  /**
  * \brief Initialize the cells 'windowIds' to 'geometry' with a camera fit, and give their
  *        slice groups the fitted center (see TakeFittedValues).
  */
  void InitializeCells(const std::vector<QString>& windowIds, const mitk::TimeGeometry* geometry);

  /**
  * \brief Run 'initialize', which initializes the views of 'windowIds', as a view geometry
  *        change of this editor with the effect 'effect', then show every value.
  *
  *   Several initializations reset slices although they must not change any value (a plane
  *   flip, a render-mode switch), so the editor states the effect instead of reading it from
  *   ViewGeometryChangedEvent. In a view geometry change this editor opened, in this call or
  *   in an own initialization it is nested in, the event's entries for these windows are
  *   skipped; nested in someone else's change (a global re-initialization), the event decides,
  *   as for any window.
  */
  void RunOwnInitialization(const std::vector<QString>& windowIds, InitEffect effect,
                            const std::function<void()>& initialize);

  /** \brief The linked group of 'windowId' on 'dimension'; empty for its group of one. */
  std::optional<std::string> NavigationGroupOf(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /** \brief The displayed-slice offset of 'windowId' in its slice group. */
  int SliceOffsetOf(const QString& windowId) const;

  /**
  * \brief The slice axis of 'windowId' while the cell shows slices of its slice group:
  *        a 2D cell with a sliced geometry; empty otherwise.
  */
  std::optional<mitk::MxNSliceAxis> SliceAxisOf(const QString& windowId) const;

  /**
  * \brief The cut point of the slice group of 'windowId'. A group that has none stored yet
  *        takes the one its seed member (FindSyncGroupSeed; the cell itself for a group of
  *        one) shows; empty while no member shows slices.
  */
  std::optional<mitk::Point3D> CutPointOf(const QString& windowId) const;

  /** \brief The cursor of the crosshair group of 'windowId'. A group that has none stored yet
   *         starts at the cut point of its first member whose slice group has one (the cell itself
   *         for a group of one), else at the cell's crosshair point. */
  mitk::Point3D CursorOf(const QString& windowId) const;

  /**
  * \brief Give the slice group of 'windowId' the cut point 'cutPoint' and its crosshair group
  *        the cursor 'cursor' (either may be empty), both 'global' ones with one write of the
  *        global position, then show every value.
  */
  void WriteNavigationValues(const QString& windowId, const std::optional<mitk::Point3D>& cutPoint,
                             const std::optional<mitk::Point3D>& cursor);

  /** \brief Every cell shows the values of its groups: its slice for its slice group's cut
   *         point, its crosshair point for its crosshair group's cursor. */
  void ProjectNavigation();

  /** \brief Store the values groups take from their seed members (see CutPointOf, CursorOf),
   *         so that later changes of those members are measured against them. */
  void EnsureNavigationValues();

  /** \brief The cut point the slice the cell shows stands for: the center of its current plane,
   *         moved back by its offset; empty for a cell without slices. */
  std::optional<mitk::Point3D> CutPointShownBy(const QString& windowId) const;

  /** \brief The member cells of the slice group of 'windowId' in this editor that show
   *         slices, 'windowId' included if it does. */
  std::vector<QString> SliceGroupMembers(const QString& windowId) const;

  /**
  * \brief A slice gesture of 'windowId' from its stepper position 'fromPosition' to
  *        'toPosition': its slice group's cut point moves onto that slice.
  *
  * The cursor follows if it lay in a slice an unlocked member showed before: by the slice step
  * when one of those slices moves along with the sender's, so the cursor stays on it, and with
  * the cut point when it lay only in slices across it.
  *
  * \throws mitk::Exception if 'windowId' shows no slices of a group.
  */
  void MoveSliceGroup(const QString& windowId, long fromPosition, long toPosition);

  /**
  * \brief The cells 'windowIds' were fitted: their slice groups take the point the fitted
  *        cells show (the geometry's center, on the centered slice of every member that slices
  *        that geometry). A 'global' group is written only when the global position was set and
  *        the fitted cells do not show its cut point already; Core starts a position nobody has
  *        set (see mitk::RenderingManager::GetGlobalPosition).
  */
  void TakeFittedValues(const std::vector<QString>& windowIds);

  /**
  * \brief The cells 'windowIds' were turned by this editor's own rotation (its rotation modes,
  *        see SetWidgetPlaneMode; another editor's rotation turns no cell): as on a slice
  *        gesture, each keeps the slice it shows now, the one through the rotation centre. A
  *        slice group whose cut point a turned member no longer shows takes it onto that slice,
  *        along the member's normal; each group is written once, after all its turned members
  *        are taken into account, since a write re-projects the members not taken yet. The
  *        cursor moves along if it showed as the cut point and stays otherwise (see
  *        mitk::SliceNavigationHelper::CursorAfterTurn).
  *
  *        Two limits, since the rotation modes are not offered in the editor's UI: when a
  *        coupled rotation turns several members of one group, the member taken last decides
  *        the group's cut point and the others show it with their offsets, not the slice through
  *        the centre; and Core takes the centre from the last far plane among the cells, which
  *        can be one shown with a slice offset.
  */
  void TakeTurnedValues(const std::vector<QString>& windowIds);

  /** \brief A pan value: a camera position in the coordinates of the plane it was taken on.
   *         It means nothing on another plane, so it is dropped once no 2D member of its group
   *         shows that plane (see EnsureCameraValues). */
  struct PanValue
  {
    mitk::Point2D position;
    mitk::AnatomicalPlane plane = mitk::AnatomicalPlane::Original;
  };

  /** \brief The navigation values a cell shows: its slice group's cut point (empty while no
   *         member shows slices), its cursor, and its zoom and pan groups' values with its
   *         offsets applied (empty while no member has a camera). */
  struct ShownNavigationValues
  {
    std::optional<mitk::Point3D> cutPoint;
    mitk::Point3D cursor;
    std::optional<double> halfHeight;
    std::optional<PanValue> pan;
  };

  /** \brief What 'windowId' shows; read before a link change, so the change can keep it. */
  ShownNavigationValues NavigationValuesShownBy(const QString& windowId) const;

  /**
  * \brief Join or leave on a dimension that holds a navigation value (Slice, Crosshair, Zoom,
  *        Pan): called after the link of 'windowId' on 'dimension' changed from 'previousGroup'
  *        (empty: the group of one); 'previous' is what the cell showed before. The cell keeps
  *        what it showed when it leaves, and drops a value of its own when it joins; a group it
  *        joins keeps its value, except that a named slice group takes the joiner's position along
  *        the directions none of its other members constrains; a new group starts from what the
  *        cell showed, its offset taken out. A cell that shows no slices seeds no slice group.
  */
  void UpdateNavigationValuesForLink(const QString& windowId, QmitkMxNSyncDimension dimension,
                                     const std::optional<std::string>& previousGroup,
                                     const ShownNavigationValues& previous);

  /** \brief Forget the values of named groups no live cell links any more. */
  void PruneNavigationValues();

  void OnGlobalPositionModified();
  void OnViewGeometryChanged(const itk::EventObject& event);

  /**
  * \brief For each slice group of 'windowIds' other than 'global' (a named group, or a cell's
  *        group of one) whose cut point none of its members' geometries contains: move the
  *        coordinates outside to the middle and fit the members' cameras. Shows nothing.
  *
  *   Meant for windows that got a new geometry and kept their values; members that merely
  *   cannot show a cut point another member contains park.
  */
  void MoveCutPointsOntoTheData(const std::vector<QString>& windowIds);

  /**
  * \brief The catch-all: a slice change of 'windowId' that is neither this editor's own write
  *        nor part of a view geometry change, and that leaves the cell off its projection, is a
  *        slice gesture of the cell (a stepper set by REST, a plugin, undo, ...).
  */
  void OnCellSliceChanged(const QString& windowId);

  /** \brief Called when the outermost 'NavigationWrite' closes: follow what changed meanwhile. */
  void FinishNavigationWrite();

  /** \brief The MxN-owned scroll gesture (see InstallSynchronizedHandler). */
  void OnScrollGesture(const itk::EventObject& event);

  /** \brief The MxN-owned click gesture (see InstallSynchronizedHandler). */
  void OnClickGesture(const itk::EventObject& event);

  /**
  * \brief The MxN-owned move gesture of a 2D cell (see InstallSynchronizedHandler): the
  *        value of its pan group steps by the event's move vector (StepPanValue), every
  *        cell shows it, and the step is relayed to the 3D members of the group.
  */
  void OnMoveGesture(const itk::EventObject& event);

  /**
  * \brief The MxN-owned zoom gesture of a 2D cell (see InstallSynchronizedHandler): the
  *        value of its zoom group is divided by the event's factor (StepZoomValue); the pan
  *        that keeps the point under the pointer where it is in the sender steps the
  *        sender's pan group only (StepPanValue), while the other members of the zoom
  *        group zoom about their own center. Both values are shown together, once.
  */
  void OnZoomGesture(const itk::EventObject& event);

  /** \brief The id of the 2D cell of this editor whose camera gesture 'event' is; empty for
   *         any other sender (a 3D cell, another editor's window, a cell without a camera). */
  std::optional<QString> CameraGestureSenderId(const mitk::DisplayActionEvent* event) const;

  /** \brief A click at 'point' in the cell 'windowId' (see SetSelectedPosition, scope Window). */
  void ClickAt(const QString& windowId, const mitk::Point3D& point);

  // ----- Zoom and pan state -----
  //
  // A zoom group holds a visible half-height in mm, a pan group a camera
  // position on the plane (2D plane coordinates). Every member shows the
  // half-height divided by its zoom factor, about its own center, and a 2D
  // member the position plus its pan offset; a member that cannot (a 2D
  // zoom-out limit, the panning range) shows the nearest view it can, and the
  // group keeps its value. A gesture changes a value by the gesture's own step
  // (StepZoomValue, StepPanValue, OnThreeDCameraStep). A member's zoom limit
  // enters the zoom value only where no member can follow the step; a pan
  // step is the sender's own, within its panning range. A 3D camera cannot
  // show plane coordinates, so 3D members of a pan group are moved relatively
  // (see OnThreeDCameraStep). Zoom and pan have no 'global' group; a cell
  // without a link is a group of one.

  std::map<std::string, double> m_GroupHalfHeights;
  std::map<std::string, PanValue> m_GroupCameraPositions;
  std::map<QString, double> m_CellHalfHeights;
  std::map<QString, PanValue> m_CellCameraPositions;

  /** \brief A re-projection of the cameras after a resize is queued. */
  bool m_CameraProjectionQueued = false;

  /** \brief The zoom factor of 'windowId' in its zoom group; 1 for a group of one. */
  double ZoomFactorOf(const QString& windowId) const;

  /** \brief The pan offset of 'windowId' in its pan group; none for a group of one. */
  mitk::Vector2D PanOffsetOf(const QString& windowId) const;

  /** \brief Whether the cell has a world geometry, so its camera means something. */
  bool HasRealizedCamera(const QString& windowId) const;

  /** \brief The visible half-height the cell shows: a 2D cell's parallel scale, a 3D cell's
   *         QmitkMxN3DCamera::VisibleHalfHeight. */
  double ShownHalfHeight(const QString& windowId) const;

  /** \brief The camera position a 2D cell shows on its plane. */
  mitk::Point2D ShownCameraPosition(const QString& windowId) const;

  /**
  * \brief The value of the zoom group of 'windowId'. A group that has none stored yet
  *        takes it from its seed member (FindSyncGroupSeed; the cell itself for a group of
  *        one); empty while no member has a camera.
  */
  std::optional<double> HalfHeightOf(const QString& windowId) const;

  /** \brief The value of the pan group of 'windowId'. A group that has none stored yet starts
   *         from the fitted camera position of its first 2D member, its offset taken out; empty
   *         for a group without a 2D member with a camera. */
  std::optional<PanValue> PanValueOf(const QString& windowId) const;

  /** \brief The position of PanValueOf. */
  std::optional<mitk::Point2D> CameraPositionOf(const QString& windowId) const;

  /** \brief The plane a 2D cell shows, which its camera position is measured on. */
  mitk::AnatomicalPlane PanPlaneOf(const QString& windowId) const;

  /** \brief Drop the pan values whose plane no 2D member of their group shows any more (a
   *         flip, a return to 2D on another plane), then store the values zoom and pan groups
   *         take from their seed members. */
  void EnsureCameraValues();

  /** \brief Give the zoom group of 'windowId' the value 'halfHeight' and its pan group the
   *         value 'panValue' (either may be empty), its own values for a group of one;
   *         shows nothing. */
  void StoreCameraValues(const QString& windowId, const std::optional<double>& halfHeight,
                         const std::optional<PanValue>& panValue);

  /**
  * \brief Give the zoom group of 'windowId' the value for which the cell shows the
  *        half-height 'shownHalfHeight', and its pan group the value for which the cell
  *        shows the camera position 'shownPosition' (either may be empty), then show every
  *        value. For a camera set from outside the gestures (SetCamera, a change re-applied
  *        after a deferred fit); gestures step their values instead (StepZoomValue,
  *        StepPanValue, OnThreeDCameraStep).
  */
  void WriteCameraValues(const QString& windowId, const std::optional<double>& shownHalfHeight,
                         const std::optional<mitk::Point2D>& shownPosition);

  /** \brief The cells of the zoom or pan group of 'windowId' that show its value: those with
   *         a camera to which 'dimension' converges, 'windowId' included if it does. */
  std::vector<QString> CameraGroupMembers(const QString& windowId, QmitkMxNSyncDimension dimension) const;

  /** \brief The largest zoom group value the cell shows: its zoom-out limit
   *         (mitk::CameraController::ComputeMaxParallelScale) times its zoom factor; unbounded
   *         for a 3D cell and while its renderer does not constrain zooming. */
  double ZoomOutLimitOf(const QString& windowId) const;

  /** \brief The parallel scale a 2D cell's camera takes when it shows its zoom group's value:
   *         the value divided by the cell's zoom factor, within its zoom-out limit. */
  double ProjectedScaleOf(const QString& windowId) const;

  /** \brief The pan group value a 2D cell shows for the value 'position', at the scale its
   *         zoom group's value gives it (ProjectedScaleOf): 'position' where its panning range
   *         allows (mitk::CameraController::ComputeConstrainedCameraPosition). */
  mitk::Point2D ShownPanValueOf(const QString& windowId, const mitk::Point2D& position) const;

  /**
  * \brief A zoom gesture of 'senderId' divides its zoom group's value by 'factor' (above 1
  *        zooms in). Stores the value without showing it; returns whether it changed.
  *
  *   The step starts from the group's value while a member shows it. A zoom-out of a value
  *   no member shows changes nothing; a zoom-in starts from what the sender shows of it. A
  *   step no member can follow stops at the farthest a member shows, its zoom-out limit;
  *   when that is the value already, nothing changes. A zoom-in and a group with a 3D
  *   member are never stopped.
  */
  bool StepZoomValue(const QString& senderId, double factor);

  /**
  * \brief A pan gesture of 'senderId' moves its pan group's value as Core pans a lone
  *        window: by 'step' (sender's plane coordinates) from what the sender shows, within
  *        its panning range at the zoom its zoom group's value now gives it. Stores the value
  *        without showing it; returns how far the value moved.
  *
  *   The value moves by what the sender moves, so a sender that shows the value keeps
  *   showing it, and one that cannot (an offset beyond its range) keeps its distance.
  *   Other members do not widen the step: a value kept beyond the sender's range would
  *   take the sender to the middle of its range and back where that range shrinks to a
  *   single position partway through a zoom.
  */
  mitk::Vector2D StepPanValue(const QString& senderId, const mitk::Vector2D& step);

  /** \brief Every cell shows its zoom and pan groups' values. */
  void ProjectCameras();

  /**
  * \brief The cells 'windowIds' fitted their cameras: their zoom and pan groups take the
  *        values the fitted cells show, from a fitted 2D member where the group has one. A
  *        group with 2D members takes nothing from fitted 3D members.
  */
  void TakeFittedCameraValues(const std::vector<QString>& windowIds);

  /** \brief Re-project the cameras once the cells have their new size (see eventFilter). */
  void QueueCameraProjection();

protected:
  /** \brief A resized cell shows its groups' zoom and pan again, so that a limit it met while
   *         small does not outlive the resize. */
  bool eventFilter(QObject* watched, QEvent* event) override;

private:


  /** \brief Re-entrancy guard for orientation propagation (see PropagateOrientation). */
  unsigned int m_OrientationPropagationDepth = 0;

  /** \brief Re-entrancy guard for camera relays (see OnThreeDCameraStep). */
  unsigned int m_CameraRelayDepth = 0;

  /**
  * \brief Held by every operation that can change view directions; the
  *        outermost one emits 'ViewDirectionChanged' for each cell whose
  *        direction differs at its end from its start.
  */
  class ViewDirectionNotifier;

  /** \brief Nesting depth of ViewDirectionNotifier. */
  unsigned int m_ViewDirectionNotifierDepth = 0;

  /** \brief GetViewDirection of every live cell. */
  std::map<QString, ViewDirection> SnapshotViewDirections() const;

  unsigned int m_OrientationApplyCount = 0;

  /**
  * \brief The 3D cells whose view direction is 'Free'. Every other cell's
  *        direction is its slice navigation controller's default direction,
  *        and its render mode is its renderer's mapper id.
  */
  std::set<QString> m_FreeCells;

  /**
  * \brief The render mode this editor last put each cell into or brought it
  *        in line with. It differs from a cell's mapper only after someone
  *        else switched the mapper; GetRenderMode always reads the mapper.
  */
  std::map<QString, RenderMode> m_SeenRenderModes;

  /** \brief Tag of this editor's observer of the rendering manager's
   *         views-initialized event. */
  unsigned long m_ViewsInitializedObserverTag = 0;

  std::map < GroupSyncIndexType, std::unique_ptr<QmitkSynchronizedWidgetConnector> > m_SynchronizedWidgetConnectors;

  /**
  * \brief Selection-connector indices this class lazily allocated for a link
  *        group's selection axis (see 'SetCellSelectionGroup'). Only these are
  *        reclaimed when they empty; document- and default-seed connectors are
  *        not tracked here and persist.
  */
  std::set<GroupSyncIndexType> m_SelectionGroupsAllocatedForLinks;

  /**
  * \brief Engine-internal group-name registry keyed by sync-group index.
  *
  *        Group names live nowhere else in memory: the connector map
  *        ('m_SynchronizedWidgetConnectors') is integer-keyed, and layout
  *        documents are not retained after load. This registry is populated
  *        by 'AddSynchronizationGroup' for every group the editor creates
  *        (whether from a layout document, from runtime "+ new group"
  *        actions, or from default initialization), and cleared by
  *        'TearDownAllCells'. 'SerializeLayout' reads from here directly, so
  *        a load -> save round-trip preserves the layout-document labels
  *        (e.g. a doc that uses 'alpha' for engine index 1 round-trips as
  *        'alpha', not the convention default 'main').
  */
  std::map<GroupSyncIndexType, std::string> m_GroupNameByIndex;

  /**
  * \brief Group names in first-registration order; positions index the
  *        default hue palette (see GetSyncGroupColor). Cleared by
  *        'TearDownAllCells' together with the group registry. Palette order
  *        only, not a record of which groups exist (see SyncGroupExists): an
  *        entry outlives its group so that other groups' hues do not shift.
  */
  std::vector<std::string> m_GroupHueOrder;

  /**
  * \brief Cosmetic per-group state from the layout document's `groups` dict:
  *        display names (`name`) and hues (`color`, kept as the verbatim hex
  *        string for byte-stable round-trips). Populated by ApplyLayout and
  *        the set-display-name / set-color writes; cleared by
  *        'TearDownAllCells'. Only groups present here emit the fields on
  *        serialization, so documents stay minimal.
  *
  *        An entry can outlive its group: a group that only links define goes
  *        with its last link. Only existing groups are written, and a group
  *        created under a derived name drops the entry. A group that comes
  *        back under its explicit name (re-linked by a caller) finds its
  *        cosmetics as they were.
  */
  std::map<std::string, std::string> m_GroupDisplayNames;
  std::map<std::string, std::string> m_GroupColors;

  /** \brief Sticky clean-view state; applied to cells created later, too. */
  bool m_CleanView = false;

  QmitkMxNLayoutLocks m_LayoutLocks;

  /** \brief Window id of the maximized cell, empty while the grid is shown. */
  QString m_MaximizedCell;

  /** \brief Set while a layout operation lets the event loop run; see
  *          'IsBusy'. */
  bool m_Busy = false;
  /** \brief Cells 'FitNewCellsToTheirSize' could not fit because the editor
  *          was hidden; they are fitted once it is shown, unless they are
  *          removed first. */
  std::vector<QString> m_CellsToFitWhenShown;
  /** \brief A 'SetCamera' or 'SetCameraPosition' change of a cell whose fit
  *          waits, and whether it sets the cell's zoom group, too. */
  struct DeferredCameraChange
  {
    std::function<void(mitk::BaseRenderer*)> change;
    bool setsZoom = true;
  };
  /** \brief The camera changes of cells in 'm_CellsToFitWhenShown', in call
  *          order; they run again after the cell's fit, once it shows its
  *          groups' values. */
  std::map<QString, std::vector<DeferredCameraChange>> m_CameraChangesAfterFit;
  /** \brief Set from 'ShowLayoutLoadFeedback' to 'HideLayoutLoadFeedback';
  *          see 'IsBusy'. */
  bool m_LayoutLoadPending = false;

  /**
  * \brief Splitter proportions as they were before maximizing, restored on the
  *        way out and serialized in place of the live ones while maximized.
  *        Empty exactly when no cell is maximized.
  */
  std::vector<std::pair<QPointer<QSplitter>, QList<int>>> m_PreMaximizeSizes;

  /** \brief Preference-backed default for the per-cell W/L corner readout. */
  bool m_LevelWindowReadoutVisible = true;

  /** \brief Preference-backed visibility of the window titles. */
  bool m_WindowTitlesVisible = true;

  /** \brief Editor-wide navigator mode (compact vs. expanded); the preference
   *         sets the default, the top-chrome toggle flips it live. Applied to
   *         cells created later, too. */
  bool m_NavigatorExpanded = false;

  /**
  * \brief Stashed layout-document `name` so it survives a load -> save
  *        round-trip. Empty when the source document had no `name` field;
  *        cleared by 'TearDownAllCells'.
  */
  std::string m_LayoutName;

  /** \brief Crosshair state every cell is created with, so a cell added after
   *         the editor configured its crosshairs matches the others. */
  bool m_CrosshairVisibility;
  bool m_CrosshairEnabled = false;
  unsigned int m_CrosshairGap = 32;

  /** \brief Whether the peek is up, which axis it emphasises, and the axis a
   *         started dwell will raise with. */
  bool m_SyncPeekVisible = false;
  std::optional<QmitkMxNSyncAxis> m_SyncPeekAxis;
  std::optional<QmitkMxNSyncAxis> m_SyncPeekPendingAxis;

  /** \brief The cell whose barcode the pointer was last on. */
  QString m_SyncPeekHoverCell;

  /** \brief The pointer rest that raises the peek, and the window a pointer off
   *         the strip must survive before it lowers again. */
  QTimer* m_SyncPeekDwell = nullptr;
  QTimer* m_SyncPeekGrace = nullptr;
  int m_SyncPeekDwellMs = 250;
  int m_SyncPeekGraceMs = 150;

  /** \brief Lower the hover peek and forget any pending dwell. */
  void LowerSyncPeek();

  /** \brief Push the plate state - up while arrange mode or the hover peek is,
   *         with the emphasis of whichever drives it - into every cell. */
  void RefreshSyncPeekPlates();

  QmitkMxNArrangeMode* m_ArrangeMode = nullptr;
  bool m_SyncPeekRefreshPending = false;

  /**
  * \brief The border colour each cell's stylesheet was last set to.
  *
  *   'QWidget::setStyleSheet' has no early-out on an unchanged string and
  *   repolishes the whole cell subtree, so 'RefreshFrameColors' consults this
  *   and writes only on a real change. Entries are dropped as cells are
  *   created and torn down, so a rebuilt cell that reuses an id always gets
  *   its first write.
  */
  std::map<QString, QColor> m_CellBorderColors;

  /** \brief The "loading layout" dialog and its two contents, null whenever
   *         none is up, and the cell count its bar is scaled against.
   *
   *   Deliberately a plain dialog rather than a QProgressDialog: that one owns
   *   the decision of when to make itself visible, through an internal
   *   estimation timer that 'setValue' restarts, and the whole difficulty here
   *   has been getting something on screen before the UI thread stops
   *   answering. This one shows when it is told to.
   */
  QPointer<QDialog> m_LoadDialog;
  QPointer<QLabel> m_LoadLabel;
  QPointer<QProgressBar> m_LoadBar;
  int m_LoadCellTarget = 0;
  int m_LoadCellsDone = 0;

  /** \brief Move the load dialog's bar to 'percent' under 'label'. */
  void StepLayoutLoadFeedback(int percent, const QString& label);

  /** \brief Account for one more cell built, and caption it. */
  void TickLayoutLoadFeedbackCell();

};

#endif
