/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNLayoutEditorWidget_h
#define QmitkMxNLayoutEditorWidget_h

#include <MitkQtWidgetsExports.h>

#include <QmitkMxNDynamicLayout.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkMxNGroupJoinMode.h>
#include <QmitkMxNSyncDimension.h>

#include <mitkWeakPointer.h>

#include <QPointer>
#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>
#include <iosfwd>
#include <map>

class QmitkInfoCard;
class QmitkMultiWidgetLayoutSelectionWidget;
class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QToolButton;
class QVBoxLayout;

/**
 * \brief The MxN editor's authoritative layout and synchronization editor.
 *
 * One structural surface for both jobs the layout document describes: the
 * cell arrangement (presets, load and save in the header row; grid size and
 * the way to a dynamic layout behind "Edit grid...") and the per-dimension
 * synchronization groups.
 *
 * The windows themselves are arranged in the display: while the hosting view
 * is visible, the editor is in arrange mode (QmitkMxNArrangeMode) and every
 * window's peek plate is where cells are selected and assigned. This widget
 * follows that selection. Two mutually exclusive configuration faces share a
 * tab widget, so only one is up at a time.
 *
 * "Sync groups" is the default face: one card per group (hue, display name,
 * a strip of axis glyphs that toggle the group's dimensions, and a menu with
 * rename, color, membership, link navigation, fit views and delete). Cells join a group by selecting them on their plates and using the
 * card's menu, or by drag and drop in either direction. Joining a group that synchronizes
 * nothing yet links the navigation bundle (pan/zoom/slice/crosshair) as the
 * common-case default, unless axes were already toggled on the empty group's
 * card; those then apply exactly.
 *
 * "Advanced" is the power-user face: the full per-dimension matrix with
 * offset editors, the complete v3-layout link model.
 *
 * The widget drives the multi widget's public sync API directly (a peer in
 * the same module; no delegate interface until a second consumer exists) and
 * follows the engine's change signals, so it doubles as a live legend while
 * docked. It also owns the layout document's own actions - the preset, load
 * and save controls in its header row, and the grid-shape picker behind "Edit
 * grid..." - and reports them as signals for the hosting view to apply to its
 * editor part, which is where the destructive paths are gated.
 *
 * UI-handler mutations are exposed as public methods so tests can drive the
 * widget against a real multi widget headlessly.
 */
class MITKQTWIDGETS_EXPORT QmitkMxNLayoutEditorWidget : public QWidget
{
  Q_OBJECT

public:

  explicit QmitkMxNLayoutEditorWidget(QWidget* parent = nullptr);
  ~QmitkMxNLayoutEditorWidget() override;

  /**
   * \brief Attach to (or detach from, with nullptr) the MxN editor whose
   *        layout and sync state this widget edits.
   */
  void SetMultiWidget(QmitkMxNMultiWidget* multiWidget);
  QmitkMxNMultiWidget* GetMultiWidget() const;

  /**
   * \brief Takes a modifier-held press on one of the matrix's header viewports.
   *        Qt selects a whole line on a header press but resolves the selection
   *        command without the mouse event, so Ctrl would replace the selection
   *        rather than add to it. Plain presses are left to Qt, which keeps
   *        section drag-resize working.
   */
  bool eventFilter(QObject* watched, QEvent* event) override;

protected:
  /** \brief Refreshes the cards and the matrix on a style or palette change: the
   *         reserved group is drawn in the icon color, which the widget also follows when
   *         the icon theme changes. */
  void changeEvent(QEvent* event) override;

public:
  /**
   * \brief The data storage the dynamic layout dialog chooses its data from.
   *        Without it, "Dynamic layout..." opens no dialog.
   */
  void SetDataStorage(mitk::DataStorage* dataStorage);

  /**
   * \brief What the dynamic layout dialog starts from: the nodes it fills
   *        its slots with, asked for each time the dialog opens. Without a
   *        provider, the dialog starts empty.
   */
  void SetDataManagerSelectionProvider(std::function<QList<mitk::DataNode::Pointer>()> provider);

  /**
   * \brief Add every given cell to 'group' on the group's currently
   *        synchronized dimensions (or, when the group synchronizes nothing
   *        yet, the axes toggled on its card, else the navigation bundle), per
   *        the join 'mode'. Replace (the default) first returns each cell's
   *        ties to other groups to where they rest
   *        (QmitkMxNMultiWidget::RestSyncLink; a tie already there stays), so
   *        it wholly joins the target; FillEmpty sets only its currently-unlinked axes;
   *        MergeOverwriteCollisions overwrites the group's axes but keeps the
   *        cell's links on axes the group does not cover.
   *
   *        Joining is a fresh start: an axis the cell newly links to 'group'
   *        carries no offset, whatever offset it had in its previous group. An
   *        axis already linked to 'group' keeps its offset. Moving a single link
   *        while keeping its offset is SetCellAxisGroup.
   *
   *        A no-op for the reserved group in any spelling (see
   *        QmitkMxNMultiWidget::NamesReservedGroup): a window rests on it on
   *        slice and crosshair and returns there by leaving a named group;
   *        the Advanced matrix puts one axis back (SetCellAxisGroup).
   */
  void AssignCellsToGroup(const QStringList& windowIds, const std::string& group,
                          QmitkMxNGroupJoinMode mode = QmitkMxNGroupJoinMode::Replace);

  /**
   * \brief Link or unlink every current member cell of 'group' on one
   *        dimension. Switching a dimension off returns the members' ties to
   *        the group to where they rest (QmitkMxNMultiWidget::GetRestSyncGroup),
   *        and unlinks them on the group a dimension rests on. Membership is
   *        defined by the engine's links: a no-op for a group without members.
   *        A no-op for the reserved group in any spelling, whose card changes
   *        no link.
   */
  void ApplyDimensionToGroup(const std::string& group, QmitkMxNSyncDimension dimension, bool enabled);

  /**
   * \brief Link or unlink the data-selection axis for every current member
   *        cell of 'group'. Selection is single-valued per cell, so enabling
   *        moves each member's selection group to this group (last-writer-wins
   *        if a member already had a different one); disabling returns each
   *        member to the default selection group. A no-op for the reserved
   *        group in any spelling, which takes no selection.
   */
  void ApplySelectionToGroup(const std::string& group, bool enabled);

  /**
   * \brief Handle an axis-glyph click on a group's header barcode. An empty
   *        group toggles a per-group intent cache (applied to the first windows
   *        assigned, then cleared) and does not touch the engine, whatever is
   *        selected; a non-empty group homogenizes the axis over its members
   *        (link all / unlink all, as ApplyDimensionToGroup, or
   *        ApplySelectionToGroup for the selection axis).
   *        Public so tests can drive the axis interaction directly. A no-op on
   *        Time and for the reserved group in any spelling, whose card changes
   *        no link. It never asks; the card's axis strip asks before a click
   *        that would take every window out of the group.
   */
  void ToggleGroupAxis(const std::string& groupId, QmitkMxNSyncAxis axis);

  /**
   * \brief Take every given cell out of 'group': its ties to the group
   *        return to where a new window rests
   *        (QmitkMxNMultiWidget::GetRestSyncGroup), and unlink on the group a
   *        dimension rests on (windowing and LUT on the default group); a
   *        selection on the group returns to the default group, and stays there
   *        on the default group. Links to other groups are kept. The sync
   *        furniture is notified once for the whole batch. A no-op for the
   *        reserved group in any spelling: a window leaves it by joining a
   *        named group or by an explicit unlink.
   */
  void RemoveCellsFromGroup(const QStringList& windowIds, const std::string& group);

  /** \brief Link pan+zoom+slice+crosshair for every member cell of 'group'. A
   *         no-op for the reserved group in any spelling, whose card changes no
   *         link. */
  void LinkNavigationBundle(const std::string& group);

  /**
   * \brief Reinit the geometry-authority component of the group's first
   *        member cell (no-op for a group without members). A no-op for the
   *        reserved group in any spelling: the reserved group ties no
   *        geometries.
   */
  void ReinitGroupGeometry(const std::string& group);

  /** \brief Create a fresh synchronization group and return its id. */
  std::string CreateGroup();

  /**
   * \brief Link one cell on one axis to 'group'. An existing offset on the axis
   *        is carried over, so re-grouping a cell keeps the relationship the user
   *        authored. Public so the advanced matrix's edits are testable
   *        headlessly. A link the engine refuses on any other axis is logged and
   *        not made.
   *
   * \throws QmitkMxNReservedGroupException for QmitkMxNSyncAxis::Time, whatever
   *         'group' is (QmitkMxNGlobalGroupId included), before any change:
   *         every window follows the application's time through the reserved
   *         group and stores no Time link.
   */
  void SetCellAxisGroup(const QString& windowId, QmitkMxNSyncAxis axis, const std::string& group);

  /**
   * \brief Unlink one cell on one axis. Data selection has no unlinked state,
   *        so the selection axis returns the cell to the default group instead.
   *
   * \throws QmitkMxNReservedGroupException for QmitkMxNSyncAxis::Time, before
   *         any change: no window can leave the reserved group
   *         QmitkMxNGlobalGroupId on Time.
   */
  void ClearCellAxis(const QString& windowId, QmitkMxNSyncAxis axis);

  /**
   * \brief Set one cell's offset relative to its group's value on an
   *        offset-bearing dimension, keeping its group. A no-op for a cell that
   *        is not linked on the dimension: an offset needs a group to be
   *        relative to.
   */
  void SetCellDimensionOffset(const QString& windowId, QmitkMxNSyncDimension dimension,
                              const QmitkMxNMultiWidget::SyncOffset& offset);

  /**
   * \brief Spread slice offsets over the given cells in the order they are
   *        passed: the first gets 'from', each following one 'step' more. This is
   *        how a movie-frame layout showing slices -1 / 0 / +1 is authored.
   *        Restricted to slice because zoom composes multiplicatively and a pan
   *        ramp has no unambiguous direction in two dimensions.
   */
  void ApplySliceOffsetRamp(const QStringList& windowIds, int from, int step);

  /** \brief What the advanced matrix shows for one cell: the linked group's id
   *         (empty when the cell is unlinked on the axis), the offset exactly as
   *         the chip renders it (empty when the offset is the neutral one) and the
   *         chip's tooltip. Read-only; public so the matrix's rendering is
   *         testable headlessly. */
  struct MatrixCellContent
  {
    std::string group;
    QString offset;
    bool highlighted = false;
    bool applicable = true;  // false: the axis has no meaning for the window (n/a chip)
    QString toolTip;
  };
  MatrixCellContent AdvancedMatrixCell(const QString& windowId, QmitkMxNSyncAxis axis) const;

  /**
   * \brief Remove a synchronization group entirely, as
   *        QmitkMxNMultiWidget::RemoveSynchronizationGroup has it: its windows'
   *        ties return to where they rest. A no-op for the default group, which
   *        every cell falls back to and which is never removable, and for the
   *        reserved group in any spelling, which always exists. Public so tests
   *        and the card menu can drive it.
   */
  void DeleteGroup(const std::string& group);

  /**
   * \brief The group-perspective barcode slots for a group's header: one per
   *        axis, in slot order. Each axis is tri-state over the group's member
   *        cells - a solid hue when all members link this group on that axis, a
   *        gap when none do, and the partial (dashed) state when only some do
   *        (reachable via per-cell edits or the advanced matrix). Distinct from
   *        the multiwidget's per-cell, binary BuildBarcodeSlots.
   *
   *   Time is struck through on a user group's card: only the reserved group
   *   'global' holds windows on it. That group's card has Time lit for every
   *   window and strikes through every axis QmitkMxNSyncAxisAcceptsGlobal
   *   refuses.
   */
  QList<QmitkMxNSyncBarcodeWidget::AxisSlot> BuildGroupBarcodeSlots(const std::string& group) const;

  /**
   * \brief Whether the current sync configuration is more than the trivial
   *        default. False only in the fresh-window state: the default group
   *        is the only group, and every window rests its data selection on it
   *        and links each dimension to where it rests
   *        (QmitkMxNMultiWidget::GetRestSyncGroup: windowing and LUT to the
   *        default group, slice and crosshair to the reserved group 'global')
   *        without an offset, and links nothing else.
   *        True once a second group exists (an empty one included), any window
   *        links pan, zoom or orientation (also on the default group), links
   *        slice or crosshair elsewhere, unlinks them or gives 'global' a slice
   *        offset, or a window is detached from the default group's windowing
   *        or LUT. A loaded document that
   *        declares no windowing or LUT links therefore counts as non-trivial.
   *        The window arrangement itself is not considered. The hosting view
   *        uses this to warn before a layout replace discards a configuration
   *        the user built; public so it is testable headlessly.
   */
  bool HasNonTrivialSyncConfig() const;

  /**
   * \brief Sync-highlight-on-hover. Resolve the cells sharing (group, axis),
   *        mark them in the matrix and hand them to the arrange mode, which
   *        bumps their frames in the display; ClearSyncHighlight removes the highlight.
   *        Driven by a group card's glyph hover and a matrix chip's hover.
   *        'namingWindowId' is the window the hovered element belongs to - a
   *        matrix chip's row - whose plate names the axis; a card's glyph
   *        belongs to no window and names the axis itself. Public so the
   *        resolution is testable headlessly.
   */
  void HighlightGroupAxis(const QString& group, QmitkMxNSyncAxis axis, const QString& namingWindowId = QString());
  void ClearSyncHighlight();

public Q_SLOTS:

  /** \brief Coalesced full refresh from the engine state. */
  void ScheduleRebuild();

Q_SIGNALS:

  /**
   * \brief The layout actions the user asked for, for the hosting view to apply
   *        to its editor part; the widget itself never applies them.
   *        LayoutSet changes the grid size: the windows are re-flowed into a
   *        plain grid, windows beyond the new size are removed, and the others
   *        keep their synchronization links. DynamicLayoutRequested and
   *        LoadLayout rebuild every window and replace the synchronization
   *        groups, so a host is expected to confirm them; a dynamic layout is
   *        applied with QmitkMxNMultiWidget::ApplyDynamicLayout. A handler
   *        reports its own failures and must not throw through the emit.
   */
  void LayoutSet(int row, int column);
  void DynamicLayoutRequested(const QmitkMxNDynamicLayout& layout);
  void LoadLayout(const nlohmann::json* jsonData);

  /** \brief Write the current layout into the given stream. Connect directly:
   *         the stream is only valid for the duration of the emit. */
  void SaveLayout(std::ostream* outStream);

private:

  /**
   * \brief Refresh the group cards in place, or rebuild them, depending on what
   *        changed. A card never depends on the grid arrangement, so a link or
   *        membership change (the common case, e.g. a glyph toggle) only updates
   *        each existing card's contents - no widget teardown, no flicker. When
   *        the set of groups changes (a group added or removed, a layout loaded
   *        or pushed), the cards are reconciled: only the affected ones are
   *        created or removed, the others keep their widgets.
   */
  void RefreshOrRebuild();

  /** \brief Run the refresh ScheduleRebuild deferred, or, while the multi
   *         widget is busy, try again a little later. */
  void RunPendingRebuild();

  /** \brief Update every existing card's contents from the current engine state
   *         (glyph strip, member count, name, hue) without recreating widgets. */
  void RefreshCards();

  /** \brief Enable the add/remove row and column buttons only for a rectangular
   *         grid layout (the shape the trailing-edge grid ops can grow or shrink
   *         in place), gating on the tree-derived ResolveGridShape rather than
   *         the stored counts, and explain in the tooltip why they are off
   *         otherwise. */
  void UpdateGridButtons();

  /** \brief Select the multi widget's active render window, so the selection
   *         follows the editor's focus. */
  void SelectActiveWindow();

  /** \brief Say where windows are arranged, or why they cannot be while one
   *         is maximized. */
  void UpdateArrangeHint();

  /** \brief The arrange mode's window selection; empty without a multi widget. */
  QStringList SelectedWindowIds() const;

  /** \brief Drop every card and the matrix's contents: the state without an
   *         attached multi widget. */
  void ClearCardsAndMatrix();

  /** \brief Open the grid-shape picker (a grid size, or the way to a
   *         dynamic layout) in an on-demand modal dialog, re-parenting the
   *         shared picker into it and resetting its transient state so it
   *         opens fresh. */
  void ShowGridDialog();

  /** \brief Choose a dynamic layout for the bound widget, starting from the
   *         template chosen last, and emit DynamicLayoutRequested on accept. */
  void OpenDynamicLayoutDialog();

  /** \brief Rebuild the advanced matrix from the current engine state: headers,
   *         rows, and the column widths measured from the content. Restores the
   *         selection onto the cells that survive. */
  void RebuildMatrixNow();

  /** \brief Build the matrix's action bar: the selection description, the group
   *         picker, and the offset and ramp editors. */
  QWidget* BuildMatrixActionBar();

  /** \brief Repaint the matrix's chips from the engine without touching its
   *         structure, so an edit does not shift the grid under the pointer
   *         and the selection survives. A column only grows, when a chip
   *         outgrew it, never shrinks. */
  void RefreshMatrixCells();

  /** \brief Draw the matrix's column-header glyphs in the current text color,
   *         so a style switch that leaves the structure alone recolors them. */
  void RefreshMatrixHeaderGlyphs();

  /** \brief The selected matrix cells as (window id, axis) pairs, in row then
   *         column order - row order being the layout's pre-order, which is the
   *         order a slice ramp spreads over. */
  std::vector<std::pair<QString, QmitkMxNSyncAxis>> MatrixSelection() const;

  /** \brief The groups the matrix's picker and context menu offer for the selection: the
   *         reserved group first when every selected axis accepts it
   *         (QmitkMxNSyncAxisAcceptsGlobal), then the user's groups.
   *  \throws mitk::Exception if the editor cannot list its groups. */
  std::vector<QmitkMxNMultiWidget::SyncGroupInfo> MatrixGroupChoices() const;

  /** \brief Re-describe the selection in the action bar and offer exactly the
   *         controls that apply to it: the group picker always, the offset editors
   *         only for a selection wholly on one offset-bearing dimension whose cells
   *         are all linked, the ramp only for slice. */
  void UpdateMatrixActionBar();

  /** \brief Assign every selected matrix cell to 'group', or unlink them all when
   *         it is empty. */
  void ApplyGroupToMatrixSelection(const std::string& group);

  /** \brief Re-read the offsets the ramp would write, in the order it writes
   *         them, into its preview. */
  void UpdateRampPreview();

  /** \brief Mark the matrix cells of 'windowIds' in 'column' as sharing the
   *         hovered synchronization; a negative column clears the marking. Driven
   *         from HighlightGroupAxis, so the display's frames and the matrix always
   *         show the same set. */
  void SetMatrixHighlight(const QStringList& windowIds, int column);

  /**
   * \brief The write half of SetCellAxisGroup / ClearCellAxis /
   *        SetCellDimensionOffset. These do not notify: the sync furniture
   *        (per-cell barcodes, frame colors, cell overlays) must not repaint a
   *        half-applied batch, so the caller calls RefreshSyncControls once when
   *        its batch is done - the same contract QmitkMxNMultiWidget's own
   *        mutators keep.
   */
  void WriteCellAxisGroup(const QString& windowId, QmitkMxNSyncAxis axis, const std::string& group);
  void WriteCellAxisCleared(const QString& windowId, QmitkMxNSyncAxis axis);
  void WriteCellDimensionOffset(const QString& windowId, QmitkMxNSyncDimension dimension,
                                const QmitkMxNMultiWidget::SyncOffset& offset);

  /** \brief Select a whole matrix row ('wholeRow') or column under a modifier:
   *         Ctrl adds the line, or takes it away when it is already wholly
   *         selected; Shift takes the block from the current line to this one. */
  void SelectMatrixLine(int section, bool wholeRow, Qt::KeyboardModifiers modifiers);

  /** \brief The group picker as a popup at the pointer, for editing the selection
   *         without travelling to the action bar. */
  void ShowMatrixGroupMenu(const QPoint& globalPos);

  /** \brief Select the rows of 'windowIds' in the matrix, mirroring the window
   *         selection. Guarded against the echo of its own mirroring. */
  void MirrorSelectionToMatrix(const QStringList& windowIds);

  /** \brief Whether the "Advanced" face is the raised tab. Independent of widget
   *         visibility, which a docked-away view would also report as false. */
  bool AdvancedFaceIsCurrent() const;

  /** \brief Rebuild the advanced matrix only while its face is up. Called from the
   *         structural rebuild paths and when the tab is raised, never from the
   *         routine card refresh, so an editable combo the user is interacting with
   *         is not recreated mid-edit. */
  void RefreshAdvancedMatrixIfVisible();

  /**
   * \brief Reconcile the displayed cards against the current group set instead of
   *        tearing them all down: delete cards for groups that are gone, build and
   *        insert cards for new groups, and re-order the survivors to match - each
   *        surviving card keeps its widget (a move, not a recreate), so adding or
   *        removing one group does not flicker or discard the others' state. The
   *        secondary advanced matrix is still fully rebuilt. */
  void ReconcileGroupCards(const std::vector<std::string>& currentIds,
                           const std::vector<QmitkMxNMultiWidget::SyncGroupInfo>& infos);
  QWidget* BuildGroupCard(const QmitkMxNMultiWidget::SyncGroupInfo& info);
  /** \brief The card of the reserved group 'global', first in the list: no
   *         menu, no drag and drop, and its axes are not toggled from it. */
  QWidget* BuildGlobalCard();
  /** \brief Show in the notice card why a rename or recolour was refused for
   *         the reserved name or colour. */
  void ShowRefusedGroupEdit(const QString& reason);
  /** \brief Lay out the matrix's headers and its empty items for the current
   *         window set. RefreshMatrixCells fills the chips. */
  void RebuildMatrix(const std::vector<QmitkMxNMultiWidget::SyncGroupInfo>& infos,
                     const std::vector<QmitkMxNMultiWidget::WindowDescriptor>& descriptors);

  /** \brief Whether the group has a cache entry with at least one axis toggled
   *         on, so assigning windows should apply exactly the cache rather than
   *         the navigation-bundle default. */
  bool HasCachedGroupIntent(const std::string& group) const;

  /** \brief All member cells of the group over every dimension, pre-order;
   *         every window for the reserved group, so a public action that
   *         changes a group returns early for it. */
  std::vector<QString> GroupMembers(const std::string& group) const;

  /** \brief What ToggleGroupAxis does to the links of a group's members on one axis. */
  enum class AxisToggleEffect
  {
    None,  /**< changes no link: the reserved group, a group without members, Time, or an
                axis that does not apply to the members */
    Link,  /**< links the axis for all of them */
    Unlink /**< unlinks the axis for all of them */
  };

  /** \brief What ToggleGroupAxis does to the links of the members of 'groupId' on 'axis'. */
  AxisToggleEffect GroupAxisToggleEffect(const std::string& groupId, QmitkMxNSyncAxis axis) const;

  /** \brief Whether ToggleGroupAxis on 'axis' unlinks the only axis that ties the members
   *         to 'groupId', which takes them all out of the group (see GroupMembers). */
  bool GroupAxisToggleEmptiesGroup(const std::string& groupId, QmitkMxNSyncAxis axis) const;

  /** \brief Ask before ToggleGroupAxis takes every window out of 'groupId', and toggle on
   *         Yes if the toggle still unlinks; nothing while the editor is busy (see
   *         QmitkMxNMultiWidget::IsBusy). */
  void ConfirmGroupAxisToggleThatEmptiesGroup(const std::string& groupId, QmitkMxNSyncAxis axis);

  /** \brief Dimensions the group currently links for at least one cell. */
  std::vector<QmitkMxNSyncDimension> GroupDimensions(const std::string& group) const;

  /** \brief Whether at least one member cell's selection group is this group. */
  bool GroupSelectionEnabled(const std::string& group) const;

  /** \brief Apply a group's axes to one cell per the join mode: Replace clears
   *         the cell's other ties first (selection reverts to the default),
   *         FillEmpty sets only currently-unlinked axes (and adopts the group's
   *         selection only for a cell resting on the default), Merge overwrites
   *         the given axes and keeps the rest. Does not refresh - the batch
   *         caller (AssignCellsToGroup) refreshes once. */
  void ApplyGroupAxesToCell(const QString& windowId, const std::string& group,
                            const std::vector<QmitkMxNSyncDimension>& dimensions,
                            bool includeSelection, QmitkMxNGroupJoinMode mode);

  /** \brief Note that 'windowId' was not linked on orientation because the
   *         group's direction is 'Free'; ShowOrientationConflicts reports it. */
  void NoteOrientationConflict(const QString& windowId, const QmitkMxNOrientationConflictException& e);

  /** \brief Tell the user which windows of the batch just applied to 'group'
   *         were not linked on orientation, if any. Called after the batch's
   *         RefreshSyncControls, which hides the previous notice. */
  void ShowOrientationConflicts(const std::string& group);

  static QString CellLabel(const QmitkMxNMultiWidget::WindowDescriptor& descriptor);

  QPointer<QmitkMxNMultiWidget> m_MultiWidget;

  QmitkMultiWidgetLayoutSelectionWidget* m_LayoutSelection;
  QLabel* m_ArrangeHint = nullptr;
  QmitkInfoCard* m_ConflictNotice = nullptr;
  QStringList m_OrientationConflicts;  // windows noted since the last ShowOrientationConflicts
  QVBoxLayout* m_GroupsLayout;    // card list inside the scrollable lower pane
  QTableWidget* m_Matrix;         // the advanced link matrix, inside m_MatrixPane
  QTabWidget* m_FacesTab = nullptr;     // hosts the "Sync groups" and "Advanced" faces
  QWidget* m_MatrixPane = nullptr;      // the "Advanced" face's page

  // The matrix's action bar: the only place the matrix is edited, so the table
  // itself stays a read surface and nothing covers the grid being worked on.
  QLabel* m_MatrixAxisIconLabel = nullptr;
  QLabel* m_MatrixSelectionLabel = nullptr;
  QComboBox* m_MatrixGroupPicker = nullptr;
  QToolButton* m_MatrixClearButton = nullptr;
  QWidget* m_MatrixOffsetRow = nullptr;
  QLabel* m_MatrixOffsetLabel = nullptr;
  QSpinBox* m_SliceOffsetEdit = nullptr;
  QDoubleSpinBox* m_ZoomOffsetEdit = nullptr;
  QLabel* m_PanOffsetLabel = nullptr;
  QDoubleSpinBox* m_PanOffsetXEdit = nullptr;
  QDoubleSpinBox* m_PanOffsetYEdit = nullptr;
  QLabel* m_RampLabel = nullptr;
  QSpinBox* m_RampFromEdit = nullptr;
  QLabel* m_RampStepLabel = nullptr;
  QSpinBox* m_RampStepEdit = nullptr;
  QToolButton* m_RampApplyButton = nullptr;
  QLabel* m_RampPreviewLabel = nullptr;

  // The matrix cells currently marked as sharing the hovered synchronization, so
  // a hover move repaints only what changes rather than the whole grid.
  std::vector<std::pair<int, int>> m_MatrixHighlighted;

  // Guards the window <-> matrix selection mirroring against its own echo: each
  // side emits on change, so an unguarded round trip would widen a column
  // selection in the matrix back to whole rows.
  bool m_MirroringSelection = false;

  // Whether the user changed an offset editor since it was last seeded; a commit
  // without a change writes nothing.
  bool m_OffsetEdited = false;
  QDialog* m_GridDialog = nullptr;      // on-demand modal grid-shape picker host
  mitk::WeakPointer<mitk::DataStorage> m_DataStorage;
  std::function<QList<mitk::DataNode::Pointer>()> m_SelectionProvider;
  QmitkMxNDynamicTemplate m_LastDynamicTemplate = QmitkMxNDynamicTemplate::DatasetsByPlanes;
  bool m_DynamicLayoutRequested = false;  // set by the picker, acted on once its dialog has closed
  QToolButton* m_AddGroupButton;
  QToolButton* m_MatrixAddGroupButton = nullptr;
  QToolButton* m_EditGridButton;
  QToolButton* m_AddRowButton;
  QToolButton* m_RemoveRowButton;
  QToolButton* m_AddColumnButton;
  QToolButton* m_RemoveColumnButton;

  // In-place refresh bookkeeping: one refresher per displayed card (keyed by
  // group id) and the group-id order currently shown, so RefreshOrRebuild can
  // tell a content change from a group-set change.
  std::map<std::string, std::function<void()>> m_CardRefreshers;
  // The card widget per group id, so the incremental reconcile can move, delete,
  // or keep individual cards (a QPointer so a card destroyed elsewhere reads back
  // as null rather than dangling).
  std::map<std::string, QPointer<QWidget>> m_CardsById;
  std::vector<std::string> m_DisplayedGroupIds;

  // The cell and group sets the advanced matrix currently reflects. The matrix is
  // rebuilt when either changes (a grid resize changes the cells / rows; a group
  // added or removed changes the columns' group dropdowns) but not on a pure
  // link-or-selection edit, which would tear down an open combo mid-edit.
  std::vector<QString> m_MatrixCellIds;
  std::vector<std::string> m_MatrixGroupIds;

  // Per-group, empty-group-only intent buffer, indexed by slot: which axes the
  // user toggled on while the group had no members. Applied to the first
  // windows assigned. Editor-held (not card-bound) so the const
  // BuildGroupBarcodeSlots can render from it and it survives the card
  // reconcile. Erased once the group has a member by any route, when the group
  // leaves the set or is deleted, and on a SetMultiWidget swap.
  using AxisIntent = std::array<bool, QmitkMxNSyncAxisCount>;
  std::map<std::string, AxisIntent> m_EmptyGroupAxisCache;

  bool m_RebuildPending = false;

};

#endif
