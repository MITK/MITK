/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkAbstractMultiWidget_h
#define QmitkAbstractMultiWidget_h

// mitk qt widgets module
#include <MitkQtWidgetsExports.h>
#include <QmitkCrosshairRotationMode.h>

// mitk core
#include <mitkBaseRenderer.h>
#include <mitkDisplayActionEventHandler.h>
#include <mitkInteractionSchemeSwitcher.h>
#include <mitkPoint.h>
#include <mitkSelectedPositionScope.h>

// qt
#include <QWidget>

// c++
#include <map>
#include <memory>

class QmitkMultiWidgetLayoutManager;
class QmitkRenderWindow;
class QmitkRenderWindowWidget;

namespace mitk
{
  class DataStorage;
  class InteractionEventHandler;
}

/**
* \brief Abstract base widget for displaying multiple render windows at once.
*
* QmitkAbstractMultiWidget is a QWidget that can be subclassed to display multiple
* render windows at once. Render windows can dynamically be added and removed to
* change the layout of the multi widget. A subclass of this multi widget can be
* used inside a QmitkAbstractMultiWidgetEditor.
*
* The class uses the DisplayActionEventBroadcast and DisplayActionEventHandler
* classes to load a state machine and set an event configuration.
*
* Its windows navigate together through the application's global position
* (mitk::GlobalPosition) and, in the MxN editor, through the links of its
* windows; Synchronize() is deprecated and does nothing in either.
*
* \sa DisplayActionEventFunctions
* \sa QmitkStdMultiWidget
* \sa QmitkMxNMultiWidget
*/
class MITKQTWIDGETS_EXPORT QmitkAbstractMultiWidget : public QWidget
{
  Q_OBJECT

public:

  /** \brief Convenience type alias for a shared pointer to a render window widget. */
  using RenderWindowWidgetPointer = std::shared_ptr<QmitkRenderWindowWidget>;
  /** \brief Convenience type alias for a map of render window widgets keyed by name. */
  using RenderWindowWidgetMap = std::map<QString, std::shared_ptr<QmitkRenderWindowWidget>>;
  /** \brief Convenience type alias for a hash of render windows keyed by name. */
  using RenderWindowHash = QHash<QString, QmitkRenderWindow*>;

  QmitkAbstractMultiWidget(QWidget* parent = 0,
                           Qt::WindowFlags f = {},
                           const QString& multiWidgetName = "multiwidget");

  virtual ~QmitkAbstractMultiWidget();

  /** \brief Initialize the multi widget. Must be implemented by subclasses. */
  virtual void InitializeMultiWidget() = 0;
  /** \brief Called when the multi widget is opened. Default implementation does nothing. */
  virtual void MultiWidgetOpened() { }
  /** \brief Called when the multi widget is closed. Default implementation does nothing. */
  virtual void MultiWidgetClosed() { }

  /**
   * \brief Sets the data storage for all render window widgets.
   * \param[in] dataStorage Pointer to the data storage. May be nullptr.
   */
  virtual void SetDataStorage(mitk::DataStorage* dataStorage);
  /**
   * \brief Returns the current data storage.
   * \return Pointer to the data storage, or nullptr if none is set.
   */
  mitk::DataStorage* GetDataStorage() const;

  /**
   * \brief Returns the row count of the last `SetLayout(r, c)` call, or 0 if
   *        a non-grid layout has been loaded since (e.g. via `ApplyLayout`).
   *
   *        Callers that need to enumerate cells should use
   *        `GetNumberOfRenderWindowWidgets()` / `GetRenderWindowWidgets()`
   *        rather than this row/column pair, which only describes the regular
   *        grid set by `SetLayout` and is invalidated to 0 when a layout that
   *        is not a regular grid takes over.
   */
  int GetRowCount() const;
  /**
   * \brief Returns the column count of the last `SetLayout(r, c)` call, or 0
   *        if a non-grid layout has been loaded since.
   *
   *        See `GetRowCount` for the full semantics.
   */
  int GetColumnCount() const;
  /**
   * \brief Sets the layout to the given number of rows and columns.
   * \param[in] row    Number of rows.
   * \param[in] column Number of columns.
   */
  virtual void SetLayout(int row, int column);

  /**
   * \brief Does nothing in the StdMultiWidget and the MxN editor.
   *
   * Their windows follow the application's global position; in the MxN editor, windows are
   * coupled by their links (QmitkMxNMultiWidget::SetSyncLink). A subclass may still use it.
   *
   * \deprecated Couple MxN windows with QmitkMxNMultiWidget::SetSyncLink; the windows of the
   *             StdMultiWidget always follow the global position (mitk::GlobalPosition).
   */
  virtual void Synchronize(bool) { };
  /**
   * \brief Sets the interaction scheme for the multi widget.
   *
   * Applies the matching event configuration to the interaction event handler
   * and emits InteractionSchemeChanged() and NotifyCrosshairRotationModeChanged().
   * Does nothing if the scheme is already the active one.
   *
   * \param[in] scheme The interaction scheme to use.
   */
  virtual void SetInteractionScheme(mitk::InteractionSchemeSwitcher::InteractionScheme scheme);
  /**
   * \brief Returns the interaction scheme that is currently applied.
   */
  mitk::InteractionSchemeSwitcher::InteractionScheme GetInteractionScheme() const;
  /**
   * \brief Returns whether the given scheme belongs to the PACS family.
   *
   * The PACS and the MITK schemes are mutually exclusive. Callers that
   * only mean to change something within the MITK family (the crosshair
   * rotation mode, for example) use this to leave a PACS scheme alone.
   */
  static bool IsPACSScheme(mitk::InteractionSchemeSwitcher::InteractionScheme scheme);

  /**
   * \brief Returns the interaction event handler.
   * \return Pointer to the interaction event handler.
   */
  mitk::InteractionEventHandler* GetInteractionEventHandler();
  /**
   * \brief Sets the display action event handler.
   * \param[in] displayActionEventHandler The event handler to use (ownership is transferred).
   */
  void SetDisplayActionEventHandler(std::unique_ptr<mitk::DisplayActionEventHandler> displayActionEventHandler);
  /**
   * \brief Returns the display action event handler.
   * \return Pointer to the display action event handler.
   */
  mitk::DisplayActionEventHandler* GetDisplayActionEventHandler();

  /** \brief Returns all render window widgets. */
  RenderWindowWidgetMap GetRenderWindowWidgets() const;
  /** \brief Returns all 2D render window widgets. */
  RenderWindowWidgetMap Get2DRenderWindowWidgets() const;
  /** \brief Returns all 3D render window widgets. */
  RenderWindowWidgetMap Get3DRenderWindowWidgets() const;
  /**
   * \brief Returns the render window widget at the given row and column.
   * \param[in] row    Row index.
   * \param[in] column Column index.
   * \return Shared pointer to the widget, or nullptr if not found.
   */
  RenderWindowWidgetPointer GetRenderWindowWidget(int row, int column) const;
  /**
   * \brief Returns the render window widget with the given name.
   * \param[in] widgetName The widget name.
   * \return Shared pointer to the widget, or nullptr if not found.
   */
  RenderWindowWidgetPointer GetRenderWindowWidget(const QString& widgetName) const;
  /**
   * \brief Returns the render window widget that owns the given render window.
   * \param[in] renderWindow The render window to search for.
   * \return Shared pointer to the widget, or nullptr if not found.
   */
  RenderWindowWidgetPointer GetRenderWindowWidget(const QmitkRenderWindow* renderWindow) const;
  /** \brief Returns a hash of all render windows keyed by name. */
  RenderWindowHash GetRenderWindows() const;
  /**
   * \brief Returns the render window at the given row and column.
   * \param[in] row    Row index.
   * \param[in] column Column index.
   * \return Pointer to the render window, or nullptr if not found.
   */
  QmitkRenderWindow* GetRenderWindow(int row, int column) const;
  /**
   * \brief Returns the render window with the given widget name.
   * \param[in] widgetName The widget name.
   * \return Pointer to the render window, or nullptr if not found.
   */
  virtual QmitkRenderWindow* GetRenderWindow(const QString& widgetName) const;
  /**
   * \brief Returns the render window that shows the given anatomical orientation.
   * \param[in] orientation The anatomical plane orientation.
   * \return Pointer to the render window, or nullptr if not found.
   */
  virtual QmitkRenderWindow* GetRenderWindow(const mitk::AnatomicalPlane& orientation) const = 0;

  /**
   * \brief Sets the active render window widget.
   * \param[in] activeRenderWindowWidget The widget to set as active.
   */
  virtual void SetActiveRenderWindowWidget(RenderWindowWidgetPointer activeRenderWindowWidget);
  /** \brief Returns the currently active render window widget. */
  RenderWindowWidgetPointer GetActiveRenderWindowWidget() const;
  /** \brief Returns the first render window widget. */
  RenderWindowWidgetPointer GetFirstRenderWindowWidget() const;
  /** \brief Returns the last render window widget. */
  RenderWindowWidgetPointer GetLastRenderWindowWidget() const;

  /** \brief Returns the name of this multi widget. */
  QString GetMultiWidgetName() const;
  /**
   * \brief Returns the widget name for the given row and column.
   * \param[in] row    Row index.
   * \param[in] column Column index.
   * \return The widget name string.
   */
  virtual QString GetNameFromIndex(int row, int column) const;
  /**
   * \brief Returns the qualified widget name for the given linear index.
   *
   *   For 'index' < current cell count: returns the i-th registered qualified
   *   name in map (sorted-by-key) order. Works under any naming scheme,
   *   including v2 layouts with custom names.
   *
   *   For 'index' == current cell count: returns the legacy positional name
   *   `<multiWidgetName>.widget<index>`. The call does not register or create
   *   anything. This look-ahead is what the configuration toolbar uses to
   *   predict the next cell's name.
   *
   *   For 'index' > current cell count: returns an empty QString.
   *
   *   Superseded for new code: the MxN editor's v2 layout pipeline registers
   *   render windows by the explicit 'name' field carried in the layout
   *   document (see 'QmitkMxNMultiWidget::CreateRenderWindowWidget(const
   *   QString&, mitk::AnatomicalPlane)'). New consumers should look up windows by the registered
   *   qualified name (via 'GetRenderWindowWidget(const QString&)') rather than
   *   reconstructing it from a positional index.
   *
   * \param[in] index The linear index.
   * \return The qualified widget name string, or an empty string if out of range.
   */
  virtual QString GetNameFromIndex(size_t index) const;

  /** \brief Returns the number of render window widgets. */
  unsigned int GetNumberOfRenderWindowWidgets() const;

  /**
   * \brief Requests an update of the render window with the given name.
   * \param[in] widgetName The widget name.
   */
  void RequestUpdate(const QString& widgetName);
  /** \brief Requests an update of all render windows. */
  void RequestUpdateAll();
  /**
   * \brief Forces an immediate update of the render window with the given name.
   * \param[in] widgetName The widget name.
   */
  void ForceImmediateUpdate(const QString& widgetName);
  /** \brief Forces an immediate update of all render windows. */
  void ForceImmediateUpdateAll();

  /**
  * \brief Initialize the render windows of the concrete multi widget to the given geometry.
  *
  * The concrete implementation is subclass-specific, no default implementation is provided here.
  *
  * \param[in] geometry      The geometry to be used to initialize / update the
  *                           render window's time and slice navigation controller.
  * \param[in] resetCamera   If true, the views are fitted to the geometry: the slice position moves to its
  *                           center and the cameras show all of it. If false, the slice position, zoom and pan
  *                           are kept and shown on the new geometry. Where the new geometry does not contain
  *                           the slice position, a multi widget either moves its outside coordinates to the
  *                           geometry's middle, possibly fitting the cameras of the views that then show it, or
  *                           keeps it and shows the nearest slice; the concrete widget documents which. The
  *                           cursor is kept either way once it was set; an initialization may start one nobody
  *                           has set yet at the slice position.
  */
  virtual void InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera) = 0;

  /**
  * \brief Define the reference geometry for interaction within a render window.
  *
  * The concrete implementation is subclass-specific, no default implementation is provided here.
  *
  * \param[in] referenceGeometry  The interaction reference geometry for the base renderer of the concrete multi widget.
  *                                For more details, see BaseRenderer::SetInteractionReferenceGeometry.
  */
  virtual void SetInteractionReferenceGeometry(const mitk::TimeGeometry* referenceGeometry) = 0;

  /**
  * \brief Returns true if the render windows are coupled; false if not.
  *
  * Render windows are coupled if the slice navigation controllers of the render windows
  * are connected, meaning the same geometry is used for the render windows.
  */
  virtual bool HasCoupledRenderWindows() const = 0;

  /**
   * \brief Moves 'scope' to 'newPosition' as a click there would: the cursor and the slice position.
   * \param[in] newPosition The position in world coordinates.
   * \param[in] scope       Which windows move (see mitk::SelectedPositionScope).
   * \param[in] widgetName  Names the window for SelectedPositionScope::Window; must be empty otherwise.
   * \throws mitk::UnknownRenderWindowException for an unknown window name.
   * \throws mitk::NoRenderWindowException if no window serves 'scope' right now (no active window
   *         while the layout is rebuilt).
   * \throws mitk::Exception for a scope/name mismatch.
   */
  virtual void SetSelectedPosition(const mitk::Point3D& newPosition,
                                   mitk::SelectedPositionScope scope,
                                   const QString& widgetName = QString()) = 0;
  /**
   * \brief The cursor of 'scope'.
   * \param[in] scope      Whose cursor to read (see mitk::SelectedPositionScope); AllWindows has no
   *                       single point.
   * \param[in] widgetName Names the window for SelectedPositionScope::Window; must be empty otherwise.
   * \throws mitk::UnknownRenderWindowException for an unknown window name.
   * \throws mitk::NoRenderWindowException if no window serves 'scope' right now (no active window
   *         while the layout is rebuilt).
   * \throws mitk::Exception for SelectedPositionScope::AllWindows and for a scope/name mismatch.
   */
  virtual mitk::Point3D GetSelectedPosition(mitk::SelectedPositionScope scope,
                                            const QString& widgetName = QString()) const = 0;

  /**
   * \brief Sets the crosshair visibility.
   * \param[in] visible True to show the crosshair, false to hide it.
   */
  virtual void SetCrosshairVisibility(bool visible) = 0;
  /** \brief Returns whether the crosshair is currently visible. */
  virtual bool GetCrosshairVisibility() const = 0;
  /**
   * \brief Sets the gap size of the crosshair.
   * \param[in] gapSize The gap size in pixels.
   */
  virtual void SetCrosshairGap(unsigned int gapSize) = 0;

  /** \brief Fits the views to all data ("Fit views to all data"): the slice position moves to the
   *         center of the data and the cameras show all of it; the cursor stays where it is, and one
   *         nobody has set yet starts at the slice position. */
  virtual void ResetCrosshair() = 0;

  /**
   * \brief Selects how the left mouse button manipulates the crosshair planes.
   *
   * The rotation modes are realized by the MITK interaction schemes, so
   * this leaves a PACS scheme if one is active.
   *
   * \param[in] mode The crosshair rotation mode to use.
   */
  virtual void SetWidgetPlaneMode(QmitkCrosshairRotationMode mode) = 0;

  /**
   * \brief Activates or deactivates the render window menu widget.
   * \param[in] state True to activate, false to deactivate.
   */
  virtual void ActivateMenuWidget(bool state);
  /** \brief Returns whether the render window menu widget is enabled. */
  virtual bool IsMenuWidgetEnabled() const;

  /** \brief Returns the layout manager for this multi widget. */
  QmitkMultiWidgetLayoutManager* GetMultiWidgetLayoutManager() const;

signals:

  void ActiveRenderWindowChanged();
  void InteractionSchemeChanged(mitk::InteractionSchemeSwitcher::InteractionScheme scheme);
  /**
   * \brief Reports the crosshair rotation mode that the applied scheme realizes.
   *
   * The rotation modes are one of the ways to look at the interaction scheme,
   * so they are reported from where the scheme is owned rather than from
   * SetWidgetPlaneMode(). Switching to a PACS scheme, which binds no rotation
   * at all, therefore leaves no crosshair menu claiming one.
   */
  void NotifyCrosshairRotationModeChanged(QmitkCrosshairRotationMode mode);

private slots:

  void OnFocusChanged(itk::Object*, const itk::EventObject& event);

protected:

  /**
   * \brief Adds a render window widget with the given name.
   * \param[in] widgetName          The name for the new widget.
   * \param[in] renderWindowWidget  The render window widget to add.
   */
  virtual void AddRenderWindowWidget(const QString& widgetName, RenderWindowWidgetPointer renderWindowWidget);
  /**
   * \brief Removes the last render window widget by reverse map order.
   *
   *   The map is keyed by qualified name (sorted lexicographically), so
   *   "removes the last" here means the lexicographically last name. This
   *   keeps the call point-free with respect to positional naming, which
   *   is what makes it safe for layouts that mix custom and `widget<i>`
   *   names.
   */
  virtual void RemoveRenderWindowWidget();
  /**
   * \brief Removes the render window widget registered under the given
   *        qualified name. No-op if no such widget is registered.
   * \param[in] widgetName  The qualified widget name (as registered via
   *                        AddRenderWindowWidget).
   */
  virtual void RemoveRenderWindowWidget(const QString& widgetName);

  /**
   * \brief Reset the grid-layout sentinel: row/column counts to 0 and the
   *        active render-window pointer to nullptr.
   *
   *        Called by subclasses immediately before they tear down the
   *        existing cell tree (e.g. `QmitkMxNMultiWidget::ApplyLayout`).
   *        After this call, `GetRowCount()` and
   *        `GetColumnCount()` both return 0 to signal that the current cell
   *        set is no longer a regular grid; subsequent `SetLayout(r, c)`
   *        calls restore both fields.
   */
  void ResetGridState();

  /**
   * \brief Set the stored grid dimensions without rebuilding the layout.
   *
   *        `SetLayout(r, c)` both stores the dimensions and rebuilds the cell
   *        tree row-major. A subclass that mutates the tree in place (adding or
   *        removing a trailing row/column) uses this to keep `GetRowCount()` /
   *        `GetColumnCount()` in step with the new shape without a rebuild; this
   *        setter does only that, with no side effects. The caller must preserve
   *        the invariant `GetRowCount() * GetColumnCount()` == number of cells;
   *        0/0 marks "not a regular grid", like the reset paths.
   */
  void SetGridDimensions(int rows, int columns);

  /**
   * \brief Throws for selected-position arguments no implementation can serve: a window name
   *        that is missing for SelectedPositionScope::Window or given for another scope, and a
   *        window this multi widget doesn't have.
   * \throws mitk::UnknownRenderWindowException for an unknown window name.
   * \throws mitk::Exception for a scope/name mismatch.
   */
  void CheckSelectedPositionArguments(mitk::SelectedPositionScope scope, const QString& widgetName) const;

private:

  /**
  * \brief Called by SetLayout() and can be customized in subclasses.
  */
  virtual void SetLayoutImpl() = 0;

  struct Impl;
  std::unique_ptr<Impl> m_Impl;

};

#endif
