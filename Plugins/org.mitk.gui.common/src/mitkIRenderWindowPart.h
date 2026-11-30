/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkIRenderWindowPart_h
#define mitkIRenderWindowPart_h

#include <QString>
#include <QStringList>
#include <QHash>
#include <QtPlugin>

#include <mitkBaseRenderer.h>
#include <mitkNumericTypes.h>
#include <mitkRenderingManager.h>
#include <mitkSelectedPositionScope.h>

#include <org_mitk_gui_common_Export.h>

class QmitkRenderWindow;

namespace mitk {

struct IRenderingManager;
class TimeNavigationController;

/**
 * \ingroup org_mitk_gui_common
 *
 * \brief Interface for a MITK Workbench Part providing a render window.
 *
 * This interface allows generic access to Workbench parts which provide some
 * kind of render window. The interface is intended to be implemented by
 * subclasses of berry::IWorkbenchPart. Usually, the interface is implemented
 * by a Workbench editor.
 *
 * A IRenderWindowPart provides zero or more QmitkRenderWindow instances which can
 * be controlled via this interface. QmitkRenderWindow instances have an associated
 * \e id, which is implementation specific.
 * Additionally the defined values Axial, Sagittal, Coronal and Original from mitk::AnatomicalPlane
 * can be used to retrieve a specific QmitkRenderWindow.
 *
 * \see ILinkedRenderWindowPart
 * \see IRenderWindowPartListener
 * \see QmitkAbstractRenderEditor
 */
struct MITK_GUI_COMMON_PLUGIN IRenderWindowPart {

  static const QString DECORATION_BORDER; // = "border"
  static const QString DECORATION_LOGO; // = "logo"
  static const QString DECORATION_MENU; // = "menu"
  static const QString DECORATION_BACKGROUND; // = "background"
  static const QString DECORATION_CORNER_ANNOTATION; // = "corner annotation"

  virtual ~IRenderWindowPart();

  /**
   * Get the currently active (focused) render window.
   * Focus handling is implementation specific.
   *
   * \return The active QmitkRenderWindow instance; <code>nullptr</code>
   *         if no render window is active.
   */
  virtual QmitkRenderWindow* GetActiveQmitkRenderWindow() const = 0;

  /**
   * Get all render windows with their ids.
   *
   * \return A hash map mapping the render window id to the QmitkRenderWindow instance.
   */
  virtual QHash<QString,QmitkRenderWindow*> GetQmitkRenderWindows() const  = 0;

  /**
   * Get a render window with a specific id.
   *
   * \param id The render window id.
   * \return The QmitkRenderWindow instance for <code>id</code>
   */
  virtual QmitkRenderWindow* GetQmitkRenderWindow(const QString& id) const = 0;

  /**
  * Get a render window with a specific plane orientation.
  *
  * \param orientation The render window plane orientation.
  * \return The QmitkRenderWindow instance for <code>orientation</code>
  */
  virtual QmitkRenderWindow* GetQmitkRenderWindow(const mitk::AnatomicalPlane& orientation) const = 0;

  /**
   * Get the rendering manager used by this render window part.
   *
   * \return The current IRenderingManager instance or <code>nullptr</code>
   *         if no rendering manager is used.
   */
  virtual mitk::IRenderingManager* GetRenderingManager() const = 0;

  /**
   * Request an update of all render windows.
   *
   * \param requestType Specifies the type of render windows for which an update
   *        will be requested.
   */
  virtual void RequestUpdate(mitk::RenderingManager::RequestType requestType = mitk::RenderingManager::REQUEST_UPDATE_ALL) = 0;

  /**
   * Force an immediate update of all render windows.
   *
   * \param requestType Specifies the type of render windows for which an immediate update
   *        will be requested.
   */
  virtual void ForceImmediateUpdate(mitk::RenderingManager::RequestType requestType = mitk::RenderingManager::REQUEST_UPDATE_ALL) = 0;

   /**
   * @brief Initialize the render windows of this render window part to the given geometry.
    *
   * @param geometry      The geometry to be used to initialize / update a
    *                     render window's time and slice navigation controller.
   * @param resetCamera   If true, the views are fitted to the geometry: the slice position moves to its center
   *                      and the cameras show all of it. If false, the slice position, zoom and pan are kept
   *                      and shown on the new geometry. Where the new geometry does not contain the slice
   *                      position, a render window part either moves its outside coordinates to the geometry's
   *                      middle, possibly fitting the cameras of the views that then show it, or keeps it and
   *                      shows the nearest slice; the concrete part documents which. The cursor (the selected
   *                      position) is kept either way once it was set; an initialization may start one nobody
   *                      has set yet at the slice position.
   */
  virtual void InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera) = 0;

  /**
  * @brief Define the reference geometry for interaction within a render window.
  *
  *        The concrete implementation is subclass-specific, no default implementation is provided here.
  *        An implementation can be found in 'QmitkAbstractMultiWidgetEditor' and will just
  *        forward the argument to the contained multi widget.
  *
  * @param referenceGeometry  The interaction reference geometry for the concrete multi widget.
  *                           For more details, see 'BaseRenderer::SetInteractionReferenceGeometry'.
  */
  virtual void SetInteractionReferenceGeometry(const mitk::TimeGeometry* referenceGeometry) = 0;

  /**
  * @brief Returns true if the render windows are coupled; false if not.
  *
  * Render windows are coupled if the slice navigation controller of the render windows
  * are connected which means that always the same geometry is used for the render windows.
  */
  virtual bool HasCoupledRenderWindows() const = 0;

  /**
   * Get the TimeNavigationController for controlling time positions.
   *
   * \return A TimeNavigationController if the render window supports this
   *         operation; otherwise returns <code>nullptr</code>.
   */
  virtual mitk::TimeNavigationController* GetTimeNavigationController() const = 0;

  /**
   * \brief The selected position (the point the user picked, the cursor) of 'scope'.
   *
   * The caller states what it means: the active window, a named window, or the application's
   * global position (see mitk::SelectedPositionScope).
   *
   * \param scope    Whose cursor to read. AllWindows has no single point.
   * \param windowId Names the window for SelectedPositionScope::Window; must be empty otherwise.
   * \return The cursor in world coordinates.
   *
   * \throws mitk::UnknownRenderWindowException for an unknown window id.
   * \throws mitk::NoRenderWindowException if the part has no window to serve 'scope' right now
   *         (no multi widget for a window scope, or no active window while its layout is rebuilt).
   * \throws mitk::Exception for SelectedPositionScope::AllWindows and for a scope/id mismatch.
   */
  virtual mitk::Point3D GetSelectedPosition(SelectedPositionScope scope, const QString& windowId = QString()) const = 0;

  /**
   * \brief Moves 'scope' to 'pos' as a click at 'pos' would: the cursor and the slice position.
   *
   * SelectedPositionScope::Global moves the application's position; the part's windows move with
   * it only if they follow it (see mitk::GlobalPosition).
   *
   * \param pos      The position in world coordinates.
   * \param scope    Which windows move (see mitk::SelectedPositionScope).
   * \param windowId Names the window for SelectedPositionScope::Window; must be empty otherwise.
   *
   * \throws mitk::UnknownRenderWindowException for an unknown window id.
   * \throws mitk::NoRenderWindowException if the part has no window to serve 'scope' right now
   *         (no multi widget for a window scope, or no active window while its layout is rebuilt).
   * \throws mitk::Exception for a scope/id mismatch.
   */
  virtual void SetSelectedPosition(const mitk::Point3D& pos, SelectedPositionScope scope,
                                   const QString& windowId = QString()) = 0;

  /**
   * Get the time point selected in the render window with id <code>id</code>
   * or in the active render window if <code>id</code> is an empty string.
   *
   * \param id The render window id.
   * \return The currently selected position in world coordinates.
   */
  virtual TimePointType GetSelectedTimePoint(const QString& id = QString()) const = 0;

  /**
   * Enable \e decorations like colored borders, menu widgets, logos, text annotations, etc.
   *
   * Decorations are implementation specific. A set of standardized decoration names is listed
   * in GetDecorations().
   *
   * \param enable If <code>true</code> enable the decorations specified in <code>decorations</code>,
   *        otherwise disable them.
   * \param decorations A list of decoration names. If empty, all supported decorations are affected.
   *
   * \see GetDecorations()
   */
  virtual void EnableDecorations(bool enable, const QStringList& decorations = QStringList()) = 0;

  /**
   * Return if a specific decoration is enabled.
   *
   * \return <code>true</code> if the decoration is enabled, <code>false</code> if it is disabled
   *         or unknown.
   *
   * \see GetDecorations()
   */
  virtual bool IsDecorationEnabled(const QString& decoration) const = 0;

  /**
   * Get a list of supported decorations.
   *
   * The following decoration names are standardized and should not be used for other decoration types:
   * <ul>
   * <li>\e DECORATION_BORDER Any border decorations like colored rectangles, etc.
   * <li>\e DECORATION_MENU Menus associated with render windows
   * <li>\e DECORATION_BACKGROUND All kinds of backgrounds (patterns, gradients, etc.) except for solid colored backgrounds
   * <li>\e DECORATION_LOGO Any kind of logo overlayed on the rendered scene
   * </ul>
   *
   * \return A list of supported decoration names.
   */
  virtual QStringList GetDecorations() const = 0;
};

}

Q_DECLARE_INTERFACE(mitk::IRenderWindowPart, "org.mitk.ui.IRenderWindowPart")

#endif
