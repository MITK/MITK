/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNCellOverlay_h
#define QmitkMxNCellOverlay_h

#include <MitkQtWidgetsExports.h>

#include <mitkMxNSliceAxis.h>
#include <QmitkMxNSyncDimension.h>
#include <QmitkOverlayWidget.h>
#include <QmitkRenderWindowProximity.h>

#include <mitkDataNode.h>
#include <mitkLevelWindow.h>
#include <mitkVector.h>

#include <vtkSmartPointer.h>
#include <vtkType.h>

#include <QColor>
#include <QEvent>
#include <QImage>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <array>
#include <optional>
#include <utility>
#include <vector>

class QmitkMxNMultiWidget;
enum class QmitkMxNLayoutLock;
class QmitkRenderWindowWidget;
class QFont;
class QFontMetrics;
class QMenu;
class QPropertyAnimation;
class vtkRenderWindow;

/**
 * \brief The composite viewport-furniture overlay of one MxN cell.
 *
 * One Qt overlay per cell paints all furniture over the render window and
 * owns its sub-region hit testing (rather than stacking one full-rect
 * overlay per surface, which would multiply z-order and hit-test ambiguity).
 *
 * The two concerns are split by side so that no fact shares a spot with an
 * unrelated one and no readout reads as belonging to the wrong control
 * (Gestalt proximity):
 *
 *   - Navigation lives bottom-left: line 1 is the view-plane label (drawn
 *     here, in the same layer as the slice readout, so the two align; the
 *     VTK corner annotation is blanked at the cell), tracking the cell's
 *     current view direction; line 2 is `slice N/max` and, for time-resolved
 *     data, the Time axis glyph and `t n/m`.
 *   - Intensity lives on the right edge and bottom-right: the colorbar (the
 *     cell's actual LUT) is a 2 px passive strip that widens into a legend +
 *     control on reveal (a value tick scale, an on-bar colormap picker), and
 *     the `W <window> L <level>` readout sits bottom-right beside it, with
 *     the name of the image they act on above it while revealed. Dragging
 *     the colorbar body shifts the level and dragging its ends moves the
 *     window bounds, routed through the editor's synchronized per-renderer
 *     level-window path so group members follow; clicking the W/L readout
 *     opens numeric entry (the by-value setter).
 *   - The bottom hairline carries the slice-position tick (a solid bar); for
 *     time-resolved data the time-step position rides the same hairline as a
 *     distinct triangle marker.
 *
 * A value of the cell's groups that the cell cannot show is marked in the
 * warning red (QmitkMxNWarningColor): every such axis stands as a red glyph in
 * the warning stack above the navigator band, with its reason once the frame
 * reveals. A parked slice, where the image itself is not at the group's
 * position, adds the veil (QmitkPaintVeil), a chip under the title, and a red slice number,
 * navigator knob and hairline tick. The
 * veil is the one piece painted outside this overlay, on a layer under it that
 * never takes input: it covers the whole image, which the input mask described
 * below, clipping painting as well, could not cover without taking the image's
 * input.
 *
 * A 3D cell has no slice and no image plane: line 1 reads `3D | <name>`,
 * line 2 shows the time alone, the colorbar and the `W/L` readout are
 * absent, and the hairline carries only the time marker (when the data has
 * more than one time step). The navigator keeps just the time row.
 *
 * Passive readouts are always-on and faint (the level/window readout honors
 * the MxN preference and every readout honors clean-view). The interactive
 * furniture reveals as one coordinated frame when the pointer nears any piece
 * of it or the top edge, so the centre of the image stays uncovered. It is
 * quiet and translucent at rest, fully opaque and expressive under the
 * pointer, and eases in and collapses together (opacity + offset) rather
 * than region by region.
 *
 * The overlay is mouse-transparent while idle. While a furniture region is
 * active it takes input only over the visible furniture bounds (widget
 * mask), so VTK interaction is never shadowed elsewhere; it feeds the
 * proximity controller as an event source, keeping reveal state alive while
 * the pointer is over the furniture itself. The navigator is a band of
 * painted slider rows above the bottom-left readouts (compact: slice, plus
 * time for time-resolved data; expanded: depth, in-plane horizontal and
 * vertical, a click-to-edit coordinate line, plus time); it shows while the
 * frame is revealed. While the frame is collapsed, a thin strip along the top
 * edge marks the auto-hidden utility toolbar, which reveals and collapses
 * with the frame. A right-click (without drag - the zoom/windowing gestures
 * stay untouched) opens the cell's context menu.
 *
 * Values refresh on the cell's VTK render-end events, coalesced to the next
 * event-loop cycle - not on a timer.
 *
 * This is a Qt layer on top of the VTK scene: the colorbar, readouts, and
 * plane label are deliberately not VTK annotations, keeping one code path for
 * the passive and active layers.
 */
class MITKQTWIDGETS_EXPORT QmitkMxNCellOverlay : public QmitkOverlayWidget
{
  Q_OBJECT

  // 0 = interactive frame collapsed, 1 = fully revealed. Animated by
  // QPropertyAnimation so the reveal eases in / out as one coordinated frame.
  Q_PROPERTY(qreal revealProgress READ RevealProgress WRITE SetRevealProgress)

  // 0 = the sync peek plate is down, 1 = fully faded in.
  Q_PROPERTY(qreal peekProgress READ PeekProgress WRITE SetPeekProgress)

public:

  /**
   * \brief Attach the overlay to a cell.
   *
   * \param cell       The cell to decorate; also the Qt parent (the overlay
   *                   dies with it). Must not be null and must already hold
   *                   its render window.
   * \param editor     The owning editor, used for the synchronized
   *                   level-window / lookup-table writes and group lookups.
   *                   Must not be null and must outlive the cell.
   * \param proximity  The cell's proximity controller; the overlay registers
   *                   its furniture regions and follows the emitted states.
   *                   Must not be null. If it outlives the overlay, the
   *                   overlay's regions are removed from it on destruction.
   *
   * \throws mitk::Exception on a null argument or a cell without a render
   *         window.
   */
  QmitkMxNCellOverlay(QmitkRenderWindowWidget* cell,
                      QmitkMxNMultiWidget* editor,
                      QmitkRenderWindowProximity* proximity);

  ~QmitkMxNCellOverlay() override;

  /**
   * \brief Preference-controlled default visibility of the corner readout.
   *        When off, the readout follows the proximity reveal like all other
   *        furniture instead of being always-on.
   */
  void SetReadoutVisible(bool visible);

  /** \brief Follows 'QmitkMxNMultiWidget::SetWindowTitlesVisible'. */
  void SetTitleVisible(bool visible);

  /**
  * \brief Where the collapsed-strip title is painted; invalid while it is
  *        not painted (no name, revealed strip, clean view, titles off, or
  *        less room than the minimum width). Public for headless tests, like
  *        the other furniture rects.
  */
  QRect TitleRect() const;

  /**
  * \brief The font of the window title in both of its places, under the
  *        collapsed strip and in the revealed utility strip: the readout font
  *        of a widget whose font is 'baseFont'. One font for both keeps the
  *        title from changing size when the strip reveals.
  */
  static QFont TitleFont(const QFont& baseFont);

  /** \brief A title shows only where at least this many average characters
   *         of its font fit. */
  static constexpr int TitleMinimumCharacters = 4;

  /** \brief Clean-view mode: while set, the overlay paints none of the viewport
   *         furniture. In arrange mode the sync peek plate and the bumped frame
   *         still paint: they belong to the arrangement, not the furniture. */
  void SetCleanView(bool cleanView);

  /**
   * \brief Navigator mode for this cell: compact (the slice slider, plus
   *        time for time-resolved data) or expanded (the full 3D crosshair
   *        as three axis sliders plus the coordinate entry). Mirrored
   *        editor-wide by the owning editor.
   */
  void SetNavigatorExpanded(bool expanded);
  bool IsNavigatorExpanded() const;

  /**
   * \brief Programmatic navigator drives, also used by the painted sliders and
   *        the coordinate entry, through the editor: NavigatorSetSlice moves
   *        the cell's slice group so that the cell shows the slice (absolute,
   *        also back from a parked edge); NavigatorSetCrosshair and
   *        NavigatorSetVoxelIndex act as a click at the point;
   *        NavigatorMoveInPlane moves the cursor within the shown slice. A
   *        linked cell moves its groups, an unlinked cell moves alone. A move
   *        the editor refuses (a cell it no longer knows, a cell that shows
   *        no slices) moves nothing and is logged as a warning. Exposed
   *        for headless verification.
   *
   *        NavigatorSetSlice takes the displayed slice index, which follows
   *        the slice axis of the cell's reference (slice navigation input)
   *        geometry for the view direction; it is converted
   *        to the stepper position, which can run the opposite way
   *        (see mitk::SliceNavigationHelper::IsDisplayedSliceInverted).
   */
  void NavigatorSetSlice(int position);
  void NavigatorSetCrosshair(const mitk::Point3D& worldPosition);
  void NavigatorSetVoxelIndex(const mitk::Point3D& voxelIndex);
  void NavigatorMoveInPlane(double rightMm, double upMm);

  /** \brief The depth (slice) row label, "Slice": the bottom-left plane label
   *         already names the orientation. Exposed for verification. */
  QString NavigatorDepthLabel() const;

  /**
   * \brief The plane label shown bottom-left: the cell's current view direction
   *        ("Axial", "Coronal", "Sagittal", "Original", "Free"); for a 3D cell
   *        "3D | <direction>", suffixed " (locked)" while its rotation is
   *        locked. Always reflects the current state; empty while the editor
   *        does not know the cell. Exposed for verification.
   */
  QString PlaneLabel() const;

  /** \brief The tooltip of the plane label: why a 3D cell does not rotate,
   *         empty when it does. Exposed for verification. */
  QString PlaneLabelToolTip() const;

  qreal RevealProgress() const;
  void SetRevealProgress(qreal progress);

  /** \brief The number of synchronization axes a peek plate shows, matching the
   *         sync barcode's slot count. */
  static constexpr int PeekAxisCount = QmitkMxNSyncAxisCount;

  /** \brief The legible range of a peek plate's glyph box side. */
  static constexpr int PeekGlyphBoxMin = 20;
  static constexpr int PeekGlyphBoxMax = 40;

  /**
  * \brief Show or hide this cell's sync peek plate at the layout-wide 'glyphBox'
  *        side, emphasising 'axis' - or none of them without one, which is how
  *        the plate looks while the pointer rests on the barcode between two
  *        glyphs. The geometry is handed in rather than derived here: every
  *        plate in the layout must share one, or the plates stop being
  *        comparable. The plate of 'namingWindowId', the window the pointed-at
  *        element belongs to, names the axis in its top line; every other plate
  *        keeps its window's name there.
  */
  void SetSyncPeek(bool visible, std::optional<QmitkMxNSyncAxis> axis, int glyphBox,
                   const QString& namingWindowId = QString());

  /** \brief Whether this cell's peek plate is up. Exposed for verification. */
  bool IsSyncPeekVisible() const;

  /** \brief The axis this cell's peek emphasises, if any. Exposed for
   *         verification. */
  std::optional<QmitkMxNSyncAxis> SyncPeekAxis() const;

  /** \brief The glyph box this cell's peek was given, or 0. Exposed for
   *         verification. */
  int SyncPeekGlyphBox() const;

  /** \brief What the plate's top line says: the pointed-at axis's label and,
   *         if this window is offset on it, the offset - on the plate that names
   *         the axis; otherwise the window's name, with no offset. An offset
   *         wider than the line is left out; the pointed-at glyph's ribbon
   *         shows it. */
  struct PeekLineContent
  {
    QString text;
    QString offset;
  };

  /** \brief This cell's top line as it is painted now. Exposed for
   *         verification. */
  PeekLineContent SyncPeekLine() const;

  /** \brief Where a peek plate and its parts land in a cell of 'cellSize'. */
  struct PeekPlateLayout
  {
    QRect plate;                              // invalid when the cell cannot host a plate
    std::array<QRect, PeekAxisCount> glyphs;  // slot order; the pumped one is the large rect
    QRect line;                               // the top line, above the glyph grid
  };

  /**
  * \brief The plate geometry for one cell: the plate centred in 'cellSize', the
  *        glyph rects for 'glyphBox' in a 3x3 grid - one family per row, in
  *        slot order - with 'pumpedAxis' enlarged around its own slot, and the
  *        top line. Every other glyph keeps its slot, so the pumped one may
  *        overlap its neighbours. A negative 'pumpedAxis' lays the grid out with
  *        nothing emphasised. Returns an invalid plate when the cell cannot host
  *        one. Static so the geometry is testable without a realized overlay.
  *
  *   The plate reserves the pumped glyph's overhang whatever the pumped axis
  *   is, so its rect depends only on 'cellSize', 'glyphBox' and
  *   'textLineHeight': switching axes while the peek is up moves and resizes
  *   nothing. One text line, and offsets carried by ribbons on their glyphs
  *   instead of value lines, keep the plate short enough for the narrow and
  *   short windows of a lightbox to host one.
  */
  static PeekPlateLayout ComputePeekPlate(const QSize& cellSize, int glyphBox, int pumpedAxis,
                                          int textLineHeight);

  /**
  * \brief The largest glyph box a cell of 'cellSize' can host within the plate's
  *        share of the cell, or 0 below the legible floor. The multi widget calls
  *        this per cell to derive the one geometry the whole layout uses.
  */
  static int MaxPeekGlyphBox(const QSize& cellSize, int textLineHeight);

  /**
  * \brief The ribbon that carries an axis's offset 'text' on the plate: a tab
  *        at the lower-right corner of 'glyph', sized for the resting
  *        'glyphBox', a little larger on an enlarged glyph, and growing to the
  *        left for longer text. It moves with the drawn glyph's corner. Static
  *        so it is testable without a realized overlay.
  */
  static QRect PeekRibbonRect(const QRect& glyph, int glyphBox, const QString& text, const QFont& baseFont);

  /**
  * \brief The height of one peek text line for a widget whose font is
  *        'baseFont'. The plate's line is set one step above the peripheral
  *        readout font, which the multi widget cannot measure on its own: it
  *        passes its own font, the one every cell inherits.
  */
  static int PeekTextLineHeight(const QFont& baseFont);

  qreal PeekProgress() const;
  void SetPeekProgress(qreal progress);

  /** \brief The peek plate's rect in overlay coordinates, invalid once the
   *         plate is down and its fade-out has finished. Exposed for
   *         verification. */
  QRect SyncPeekPlateRect() const;

  /** \brief The plate's close button in overlay coordinates: valid in arrange
   *         mode whenever the plate shows, hovered or not. Exposed for
   *         verification. */
  QRect PlateCloseButtonRect() const;

  /** \brief The plate's menu button, left of the close button, valid under
   *         the same condition. Exposed for verification. */
  QRect PlateMenuButtonRect() const;

  /** \brief The rect the plate's top line is elided and centred into, in
   *         overlay coordinates: the grid's width, narrowed on both sides in
   *         arrange mode to keep clear of the plate's buttons. Invalid
   *         without a plate. Exposed for verification. */
  QRect SyncPeekLineRect() const;

  /** \brief Whether this cell's frame is bumped: arrange mode is on and the
   *         cell shares the pointed-at synchronization, or a group drag hovers
   *         it. Exposed for verification. */
  bool IsArrangeFrameBumped() const;

  /** \brief The view-plane label, bottom-left line 1 (navigation); a click on
   *         it opens the direction picker. Exposed for verification. */
  QRect PlaneLabelRect() const;

  /** \brief The `W <window> L <level>` readout, bottom-right beside the
   *         colorbar. Exposed for verification. */
  QRect WindowLevelRect() const;

  /** \brief The name of the image the level/window furniture acts on (see
   *         LevelWindowNode), directly above the W/L readout and right-aligned
   *         with it, elided in the middle to at most half the window's width
   *         and to the room right of the plane label on the same line.
   *         Painted only while the furniture is revealed, and invalid
   *         otherwise or without room. Exposed for verification. */
  QRect ImageNameRect() const;

  /** \brief The `slice N/max` readout, followed by the Time glyph and the time
   *         readout when there is more than one time step; bottom-left line 2.
   *         A 3D cell has no slice, so it shows the time alone, and nothing
   *         without several time steps. Exposed for verification. */
  QRect SliceReadoutRect() const;

  /** \brief The bottom band the navigator sliders occupy; a 3D cell has only
   *         the time row, so it has no band without several time steps.
   *         Exposed for verification. */
  QRect NavigatorBandRect() const;

  /** \brief The interactive (revealed, inset) colorbar rect used for the drag,
   *         tick scale, and colormap-chip anchor. Exposed for verification. */
  QRect RibbonRect() const;

  /** \brief Whether the bottom hairline is painted: a 2D cell with a slice
   *         bar, or a 3D cell with several time steps (the time marker alone).
   *         Exposed for verification. */
  bool ShowsHairline() const;

  /**
  * \brief The chip under the title that says the image is not at its slice
  *        group's position: the cell is parked on an edge slice. The
  *        veil over the image goes with it, and the slice number, the
  *        navigator knob and the hairline tick turn red. Invalid while the
  *        cell is not parked and in clean view. Exposed for verification.
  */
  QRect OutOfRangeChipRect() const;

  /**
  * \brief The warning stack at the lower left, above the navigator band: one
  *        red axis glyph per axis on which the cell cannot show its group's
  *        value (see QmitkMxNMultiWidget::GetOutOfRange), in slot order, each
  *        followed by its reason while the frame is revealed. It does not move
  *        when the navigator reveals, and takes no input. Invalid without a
  *        warning and in clean view. Exposed for verification.
  */
  QRect WarningStackRect() const;

  /**
  * \brief The warning badge of a plate glyph: in the upper-right corner of the
  *        drawn glyph, sized for the resting 'glyphBox' (see
  *        QmitkMxNWarningBadgeRect), pinned to the drawn corner like the
  *        offset's ribbon. Static so it is testable without a realized overlay.
  */
  static QRect PeekBadgeRect(const QRect& glyph, int glyphBox);

  /**
  * \brief The text of the colorbar's tick label for 'value' in a column 'width'
  *        pixels wide in 'metrics': the rounded value, or a shorter exponent form
  *        where that is too wide. Static so it is testable without a realized
  *        overlay.
  */
  static QString TickLabelText(double value, const QFontMetrics& metrics, int width);

  /** \brief Whether the furniture is laid out for a 3D cell, as of the last
   *         value refresh. Exposed for verification. */
  bool IsThreeD() const;

  /** \brief The node the level/window readout, the colorbar and its colormap
   *         picker act on, as of the last value refresh; null in a 3D cell or
   *         while the cell shows no such image. Exposed for verification. */
  mitk::DataNode* LevelWindowNode() const;

  /**
  * \brief Add the direction picker's entries to 'menu': the standard planes,
  *        'Free' for a 3D cell (disabled with the reason where the cell's
  *        orientation link forbids it), and the switch to the other render
  *        mode. Shared by the plane-label picker and the context menu;
  *        exposed for verification.
  */
  void PopulateDirectionMenu(QMenu* menu);

  /**
  * \brief Add the context menu's entries for this cell to 'menu'; entries
  *        whose axis has no meaning for the cell's render mode are left out.
  *        'globalPosition' is where the menu opens, which the entries that
  *        open a popup of their own reuse. Exposed for verification.
  */
  void PopulateContextMenu(QMenu* menu, const QPoint& globalPosition);

  /**
  * \brief Add the plate menu's entries for this cell to 'menu'; leaves it
  *        empty while the editor cannot report its groups (a layout change
  *        in progress), and 'OpenPlateMenu' then shows nothing. Exposed for
  *        verification.
  */
  void PopulatePlateMenu(QMenu* menu);

protected:

  void paintEvent(QPaintEvent* event) override;
  /** \brief A press the furniture and the plate do not take is forwarded to
   *         the render window, with the moves and the release that follow. */
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;

  /** \brief Forwarded to the render window: no furniture scrolls. */
  void wheelEvent(QWheelEvent* event) override;

  /** \brief Adds render-window context-menu handling (the menu opens from a
   *         right release without drag, never from Qt's mouse-reason request)
   *         to the base's parent-resize tracking. */
  bool eventFilter(QObject* watched, QEvent* event) override;

  /** \brief Clears the hovered element when the pointer leaves the furniture. */
  void leaveEvent(QEvent* event) override;

  /** \brief A resize in arrange mode re-resolves the layout's shared glyph box. */
  void resizeEvent(QResizeEvent* event) override;

  /** \brief Consumes mouse-reason requests: the menus open from the release
   *         of a right click instead. */
  void contextMenuEvent(QContextMenuEvent* event) override;

  /** \brief The plate button tooltips while the plate is in the mask and the
   *         overlay, not the render window, gets the pointer. */
  bool event(QEvent* event) override;

private:

  enum class DragMode
  {
    None,
    Level,       // ribbon body: shift the level
    UpperBound,  // ribbon top end: move the upper window bound
    LowerBound   // ribbon bottom end: move the lower window bound
  };

  /**
   * \brief The interactive element under the pointer, if any. Reveal is driven
   *        by proximity (the frame eases in when the pointer nears the
   *        furniture), but an element only *highlights* - turns opaque and
   *        offers interaction - while the pointer is actually over it, so the
   *        cue never lands on an element the pointer is merely near.
   */
  enum class HoverTarget
  {
    None,
    Ribbon,
    Colormap,
    WindowLevel,
    PlaneLabel,
    Coordinate
  };

  /** \brief The interactive element currently under the pointer. */
  HoverTarget HoverAt(const QPoint& pos) const;

  /** \brief The render window's rect in cell (== overlay) coordinates. */
  QRect RenderWindowRect() const;

  /** \brief The width of the tick-label column left of the colorbar: the widest label the
   *         level window's range can give, bounded; 0 without a level window. */
  int TickLabelWidth() const;

  /** \brief The text ImageNameRect holds; empty while it is invalid. */
  QString ElidedImageName() const;

  /** \brief The colormap picker chip of the colorbar (active layer only),
   *         beneath the shortened bar, beside the image name. */
  QRect ColormapChipRect() const;

  /** \brief Hot region along the cell's top edge revealing the toolbar. */
  QRect TopStripRect() const;

  /** \brief The plane label for the cell's current view direction and render
   *         mode, resolved live from the editor ("Axial", "Original",
   *         "3D | Free", ...; empty while the editor does not know the cell). */
  QString ResolvePlaneLabel() const;

  /** \brief One painted navigator slider row. */
  struct NavRow
  {
    enum class Kind
    {
      Slice,          // depth: the cell's slice stepper
      InPlaneRight,   // in-plane horizontal crosshair move
      InPlaneUp,      // in-plane vertical crosshair move
      Time            // the global time stepper
    };
    Kind kind = Kind::Slice;
    QString label;
    double normalized = 0.0;  // current knob position, 0..1
    QRect track{};
    QRect labelRect{};        // the row's label column, left of its track
  };

  /** \brief The navigator rows for the current mode and data (compact = slice
   *         [+ time]; expanded = depth, in-plane H, in-plane V [+ time]; a 3D
   *         cell has only [time]), with their tracks laid out and knob
   *         positions resolved. */
  std::vector<NavRow> NavigatorRows() const;

  /** \brief The click-to-edit coordinate line, expanded mode only; empty for
   *         a 3D cell. */
  QRect CoordinateLineRect() const;

  /**
   * \brief The cell's current in-plane frame: plane origin, unit right / up
   *        axes (oblique-safe, from the current world plane geometry), the
   *        in-plane extents (mm), and the crosshair's current in-plane
   *        coordinates. Returns false when no plane geometry is available.
   */
  bool NavigatorInPlaneState(mitk::Point3D& origin, mitk::Vector3D& rightUnit,
                             mitk::Vector3D& upUnit, double& extentRight, double& extentUp,
                             double& rightCoord, double& upCoord) const;

  /** \brief Apply a knob drag on a row: map the normalized position to the
   *         row's action (slice step, in-plane move, or time step). */
  void ApplyNavigatorRow(const NavRow& row, double normalized);

  /** \brief The world point the cell's crosshair marks: its cursor. */
  mitk::Point3D CrosshairWorld() const;

  /** \brief Opens the coordinate entry above the coordinate line, or at
   *         'globalPosition' when given (the context menu passes where it
   *         was opened, which is where the user is looking). */
  void OpenCoordinateEntry(std::optional<QPoint> globalPosition = std::nullopt);

  void OpenContextMenu(const QPoint& globalPosition);

  /** \brief Whether a passive readout paints: always-on items honor only
   *         clean-view; the level/window readout additionally honors its
   *         preference (following the reveal when the preference is off). */
  bool IsPassiveVisible(bool honorReadoutPreference) const;

  /** \brief True outside clean view while any furniture region or the top
   *         strip is Active, i.e. the pointer is within its proximity zone:
   *         the trigger for the one coordinated interactive reveal. */
  bool IsFrameRevealed() const;

  /** \brief (Re)drive the reveal animation from the current frame state. */
  void UpdateReveal();

  /** \brief Style-driven reduced-motion check; false falls back to instant. */
  bool AnimationsEnabled() const;

  void OnProximityStateChanged(QmitkRenderWindowProximity::RegionId id,
                               QmitkRenderWindowProximity::State state);

  /**
   * \brief Sync mouse transparency and the input/paint mask with the current
   *        reveal state: input only over visible furniture while active,
   *        fully transparent otherwise. A running drag pins the interactive
   *        state so a mid-drag collapse cannot break the implicit grab.
   */
  void UpdateInteractivity();

  /** \brief Whether the editor locks 'lock' for users; read per event, so a
   *         live lock change needs no cached state here. */
  bool IsLocked(QmitkMxNLayoutLock lock) const;

  /**
   * \brief End every gesture still marked as running: one whose release went
   *        elsewhere (a lost grab) must neither keep the overlay interactive
   *        nor let a plain hover drag. A pending plate press is cancelled, not
   *        completed as a click. 'refreshInteractivity' re-evaluates the mask
   *        when a colorbar or navigator drag was pinning it.
   */
  void EndLostGesture(bool refreshInteractivity);

  /**
   * \brief Paint the sync peek plate over the image. Deliberately not routed
   *        through QmitkMxNSyncBarcodeWidget::PaintInto: that renderer lays out
   *        a uniform row, while the plate enlarges one glyph in place. The
   *        artwork stays shared through QmitkMxNRenderAxisGlyph.
   */
  void PaintSyncPeek(QPainter& painter);

  bool IsArranging() const;

  /** \brief Drop the plate's paint geometry once nothing of it shows. */
  void ClearPeekPaintGeometry();

  /** \brief The cell frame, bumped to bold for a cell sharing the pointed-at
   *         synchronization or targeted by a group drag; painted in clean view
   *         too. */
  void PaintArrangeFrame(QPainter& painter);

  /** \brief The colour this theme marks selections with. */
  QColor SelectionColor() const;

  /** \brief The plate's menu: add the window (or the selection it belongs to)
   *         to a group, remove it from one of the groups it is on, rename it,
   *         or clear the selection. */
  void OpenPlateMenu(const QPoint& globalPosition);

  /** \brief The collapsed-strip title as painted, elided to its room, and its
   *         rect; empty and invalid while it is not painted (see TitleRect). */
  std::pair<QString, QRect> TitleLayout() const;

  /** \brief Asks for a new display name for this cell, once the menu that
   *         offered it has closed. */
  void OpenRenameDialog();

  /** \brief Send a copy of the mouse or wheel 'event' (overlay coordinates)
   *         to the render window, mapped into its coordinates. */
  void ForwardToRenderWindow(QEvent* event);

  /** \brief Show the tooltip of the plate button at 'position', if any. */
  bool ShowPlateButtonToolTip(const QPoint& position, const QPoint& globalPosition);

  /** \brief Show the plane label's tooltip when 'position' is on it and it has one. */
  bool ShowPlaneLabelToolTip(const QPoint& position, const QPoint& globalPosition);

  /** \brief Show the tooltip of the plate glyph at 'position', the one its
   *         strip slot carries, out-of-range reason included. */
  bool ShowPlateGlyphToolTip(const QPoint& position, const QPoint& globalPosition);

  /** \brief The two lines of the parked-slice chip. */
  QStringList OutOfRangeChipLines() const;

  /** \brief Paint the warning stack (see WarningStackRect). */
  void PaintWarningStack(QPainter& painter);

  /** \brief Show the veil over the image while the cell is parked, outside clean view. */
  void UpdateVeil();

  /**
  * \brief Arrange-mode input on the plate, from wherever it arrives: the render
  *        window's event filter while the overlay is mouse-transparent, the
  *        overlay's own handlers while other furniture makes it take input and
  *        the plate is in its mask. Returns whether the event was consumed.
  *
  *   Presses that start on the plate are taken, with the moves and the release
  *   that follow them; a press anywhere else passes through untouched, and so
  *   does every button-less move - those only update which glyph is pointed at.
  */
  bool HandlePlateInput(QEvent::Type type, QMouseEvent* event, const QPoint& position);

  /** \brief The slot of the plate glyph under 'position' (overlay coordinates):
   *         the pumped glyph first, as it lies over its neighbours, then the
   *         resting ones; -1 over no glyph. */
  int PlateGlyphAt(const QPoint& position) const;

  /** \brief Track the pointer on the plate: which glyph it points at (latched
   *         across the gaps) and whether it is on the plate at all. */
  void UpdatePlateHover(const QPoint& position);
  void ClearPlateHover();

  /** \brief Group drags onto the cell in arrange mode; every other drag is
   *         left to propagate as if the cell accepted none. */
  bool HandleCellDrag(QEvent* event);


  /** \brief Coalesce VTK render-end notifications into one refresh per cycle. */
  void ScheduleValueRefresh();

  /** \brief Re-read node, level/window, and LUT; repaint on change. */
  void RefreshValues();

  /** \brief Topmost image visible in this cell's renderer that is not binary
   *         and has a level/window, or null. */
  mitk::DataNode::Pointer ResolveTopImageNode() const;

  void RebuildLutStrip();

  /** \brief Opens the level/window entry above the readout, or at
   *         'globalPosition' when given (see 'OpenCoordinateEntry'). */
  void OpenNumericEntry(std::optional<QPoint> globalPosition = std::nullopt);
  void OpenColormapMenu();

  /** \brief Hold the furniture revealed until the non-modal 'popup', opened
   *         from the furniture, is destroyed (it deletes itself on close). */
  void PinWhileOpen(QWidget* popup);

  /** \brief The direction picker opened by clicking the plane label (see
   *         PopulateDirectionMenu). */
  void OpenDirectionPicker(const QPoint& globalPosition);

  /** \brief World value per dragged pixel, from the drag-start window. */
  double DragScale() const;

  /**
   * \brief Present this cell's render window synchronously during a drag.
   *        A QVTKOpenGLNativeWidget only schedules its on-screen paint on a
   *        VTK render, and the coalesced render request is starved by a
   *        continuous drag's move stream - so a live drag must both regenerate
   *        (ForceImmediateUpdate) and force the widget to repaint now.
   */
  void RenderCellNow();

  static void OnVtkRenderEnd(vtkObject* caller, unsigned long eventId,
                             void* clientData, void* callData);

  QmitkRenderWindowWidget* m_Cell;
  QmitkMxNMultiWidget* m_Editor;
  QPointer<QmitkRenderWindowProximity> m_Proximity;
  vtkSmartPointer<vtkRenderWindow> m_VtkRenderWindow;
  unsigned long m_VtkObserverTag = 0;

  QmitkRenderWindowProximity::RegionId m_RibbonRegion = -1;
  QmitkRenderWindowProximity::RegionId m_WindowLevelRegion = -1;
  QmitkRenderWindowProximity::RegionId m_PlaneLabelRegion = -1;
  QmitkRenderWindowProximity::RegionId m_BottomRegion = -1;
  QmitkRenderWindowProximity::RegionId m_TopRegion = -1;
  QmitkRenderWindowProximity::State m_RibbonState = QmitkRenderWindowProximity::State::Idle;
  QmitkRenderWindowProximity::State m_WindowLevelState = QmitkRenderWindowProximity::State::Idle;
  QmitkRenderWindowProximity::State m_PlaneLabelState = QmitkRenderWindowProximity::State::Idle;
  QmitkRenderWindowProximity::State m_BottomState = QmitkRenderWindowProximity::State::Idle;
  QmitkRenderWindowProximity::State m_TopState = QmitkRenderWindowProximity::State::Idle;

  // 0 collapsed .. 1 fully revealed, driven by m_RevealAnimation.
  qreal m_RevealProgress = 0.0;
  QPointer<QPropertyAnimation> m_RevealAnimation;
  bool m_FrameRevealed = false;

  // The sync peek: whether the plate is up, which axis it emphasises (-1 for
  // none), whether this plate names that axis, the layout-wide glyph box it was
  // handed, and the fade driven by m_PeekAnimation.
  bool m_SyncPeekVisible = false;
  int m_SyncPeekAxis = -1;
  bool m_SyncPeekNamesAxis = false;
  int m_SyncPeekGlyphBox = 0;
  qreal m_PeekProgress = 0.0;
  // The geometry the plate is painted at: the request's while it is up, kept
  // through the fade-out after it is lowered.
  int m_PeekPaintAxis = -1;
  bool m_PeekPaintNamesAxis = false;
  int m_PeekPaintBox = 0;
  QPointer<QPropertyAnimation> m_PeekAnimation;

  bool m_ReadoutVisible = true;
  bool m_TitleVisible = true;
  bool m_CleanView = false;
  bool m_RefreshPending = false;

  mitk::DataNode::Pointer m_TopNode;
  QString m_TopNodeName;
  mitk::LevelWindow m_LevelWindow;
  bool m_HasLevelWindow = false;
  QImage m_LutStrip;
  vtkMTimeType m_LutMTime = 0;

  DragMode m_DragMode = DragMode::None;
  QPoint m_LastDragPosition;
  double m_DragScale = 1.0;

  HoverTarget m_Hover = HoverTarget::None;
  int m_HoverNavRow = -1;   // navigator slider row under the pointer, or -1

  unsigned int m_SlicePosition = 0;  // displayed index along the image axis, not the stepper position
  unsigned int m_SliceSteps = 0;
  unsigned int m_TimePosition = 0;
  unsigned int m_TimeSteps = 0;

  // The cell renders 3D: no slice, no level/window, no colormap to show,
  // although the slice navigation controller of a 3D cell still has steps.
  bool m_ThreeD = false;

  // What the cell cannot show of its groups' values, as of the last value
  // refresh: the axes with their reasons, and the parked slice, if any.
  std::vector<std::pair<QmitkMxNSyncAxis, QString>> m_OutOfRange;
  std::optional<mitk::MxNSliceProjection> m_ParkedSlice;

  // The veil over a parked image: a sibling layer under this overlay, which the
  // input mask cannot clip and which takes no input.
  QPointer<QmitkOverlayWidget> m_Veil;

  bool m_NavigatorExpanded = false;
  int m_NavDragRow = -1;                    // index into NavigatorRows() while dragging
  // A right press on the render window: where it started, and whether its
  // release is still to come (the release decides whether it was a click).
  QPoint m_RightPressPosition;
  bool m_RightPressArmed = false;
  bool m_ForwardingGesture = false;         // a press went to the render window, its stream follows

  // Arrange mode on the plate: a press that started there (and may grow into a
  // drag), the pointer's stay on the plate with its latched glyph, and a group
  // drag hovering the cell.
  bool m_PlatePressActive = false;
  bool m_PlateDragArmed = false;
  QPoint m_PlatePressPosition;
  Qt::MouseButton m_PlatePressButton = Qt::NoButton;
  bool m_PlateHovered = false;
  int m_PlateHoverAxis = -1;
  bool m_DropTarget = false;
  enum class PlateButton
  {
    None,
    Close,
    Menu
  };
  PlateButton m_PlateHoverButton = PlateButton::None;

};

#endif
