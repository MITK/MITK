/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRenderingManager_h
#define mitkRenderingManager_h

#include <MitkCoreExports.h>

#include <vtkCallbackCommand.h>

#include <itkObject.h>
#include <itkObjectFactory.h>

#include <mitkProperties.h>
#include <mitkPropertyList.h>
#include <mitkTimeGeometry.h>
#include <mitkAntiAliasing.h>

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

class vtkRenderWindow;
class vtkObject;

namespace mitk
{
  class RenderingManagerFactory;
  class BaseGeometry;
  class TimeNavigationController;
  class BaseRenderer;
  class DataStorage;
  class GlobalPosition;

  /** \brief A window whose view geometry changed, as reported by ViewGeometryChangedEvent. */
  struct ViewGeometryChange
  {
    /** \brief What gave the window its new geometry. */
    enum class Kind
    {
      Kept,   /**< an initialization without fit, or without a valid geometry: the positions are kept */
      Fitted, /**< an initialization that centered the slices and fitted the camera */
      Turned  /**< a rotation of the window's plane by the user: the slice it shows now is chosen */
    };

    const vtkRenderWindow* renderWindow;
    Kind kind;
  };

  /**
   * \brief Manager for coordinating the rendering process.
   *
   * RenderingManager is a central instance retrieving and executing
   * RenderWindow update requests. Its main purpose is to coordinate
   * distributed requests which cannot be aware of each other - lacking the
   * knowledge of whether they are really necessary or not. For example, two
   * objects might determine that a specific RenderWindow needs to be updated.
   * This would result in one unnecessary update, if both executed the update
   * on their own.
   *
   * The RenderingManager addresses this by letting each such object
   * <em>request</em> an update, and waiting for other objects to possibly
   * issue the same request. The actual update will then only be executed at a
   * well-defined point in the main event loop (this may be each time after
   * event processing is done).
   *
   * Convenience methods for updating all RenderWindows which have been
   * registered with the RenderingManager exist. If these methods are not
   * used, it is not required to register (add) RenderWindows prior to using
   * the RenderingManager.
   *
   * The methods #ForceImmediateUpdate() and #ForceImmediateUpdateAll() can
   * be used to force the RenderWindow update execution without any delay,
   * bypassing the request functionality.
   *
   * Animations are driven by an animation clock that ticks at most at the
   * animation frame rate, and only while anything animates: a render window
   * that asked for an animation frame, see #RequestAnimationFrame(), or an
   * animation frame observer, see #AddAnimationFrameObserver(). Otherwise it
   * is stopped and costs nothing.
   *
   * The interface of RenderingManager is platform independent. Platform
   * specific subclasses have to be implemented, though, to supply an
   * appropriate event issuing for controlling the update execution process.
   * See method documentation for a description of how this can be done.
   *
   * \sa TestingRenderingManager An "empty" RenderingManager implementation which
   * can be used in tests etc.
   *
   */
  class MITKCORE_EXPORT RenderingManager : public itk::Object
  {
  public:
    mitkClassMacroItkParent(RenderingManager, itk::Object);

    typedef std::vector<vtkRenderWindow *> RenderWindowVector;
    typedef std::vector<float> FloatVector;
    typedef std::vector<bool> BoolVector;

    typedef itk::SmartPointer<DataStorage> DataStoragePointer;

    /**
     * \brief Enumeration of update request types.
     */
    enum RequestType
    {
      REQUEST_UPDATE_ALL = 0,       ///< Update all render windows.
      REQUEST_UPDATE_2DWINDOWS,     ///< Update only 2D render windows.
      REQUEST_UPDATE_3DWINDOWS      ///< Update only 3D render windows.
    };

    /**
     * \brief Create a new RenderingManager instance via the registered factory.
     * \return Smart pointer to the newly created instance, or nullptr if no factory is set.
     */
    static Pointer New();

    /**
     * \brief Set the factory that produces platform-specific RenderingManager instances.
     * \param[in] factory The factory to use.
     */
    static void SetFactory(RenderingManagerFactory *factory);

    /**
     * \brief Get the factory that produces platform-specific RenderingManager instances.
     * \return Pointer to the current factory.
     */
    static const RenderingManagerFactory *GetFactory();

    /**
     * \brief Check whether a factory has already been set.
     * \return True if a factory is registered.
     */
    static bool HasFactory();

    /**
     * \brief Get the RenderingManager singleton instance.
     *
     * If no instance exists yet, one is created using the registered factory.
     *
     * \return Pointer to the singleton RenderingManager.
     */
    static RenderingManager *GetInstance();

    /**
     * \brief Check whether the singleton instance already exists.
     * \return True if the singleton is instantiated.
     */
    static bool IsInstantiated();

    /**
     * \brief Register a vtkRenderWindow with this RenderingManager.
     *
     * Required for using RequestUpdateAll() and ForceImmediateUpdateAll().
     * Also sets up VTK rendering callbacks for the LOD abort mechanism.
     *
     * \param[in] renderWindow The render window to register.
     */
    void AddRenderWindow(vtkRenderWindow *renderWindow);

    /**
     * \brief Unregister a vtkRenderWindow from this RenderingManager.
     * \param[in] renderWindow The render window to remove.
     */
    void RemoveRenderWindow(vtkRenderWindow *renderWindow);

    /**
     * \brief Get all registered vtkRenderWindows.
     * \return Const reference to the vector of registered render windows.
     */
    const RenderWindowVector &GetAllRegisteredRenderWindows();

    /**
     * \brief Request a deferred update for the specified render window.
     *
     * The update is executed at the next event loop iteration. Multiple
     * requests for the same window are coalesced.
     *
     * \param[in] renderWindow The render window to update.
     */
    void RequestUpdate(vtkRenderWindow *renderWindow);

    /**
     * \brief Immediately execute a synchronous update of the specified render window.
     * \param[in] renderWindow The render window to update.
     */
    void ForceImmediateUpdate(vtkRenderWindow *renderWindow);

    /**
     * \brief Suspend or resume the execution of update requests for the specified render window.
     *
     * Meant for render windows that cannot be seen, e.g. while hidden. Requests for a suspended
     * render window stay pending and are executed once it is resumed. ForceImmediateUpdate()
     * and ForceImmediateUpdateAll() still render a suspended render window.
     *
     * \param[in] renderWindow The render window to suspend or resume.
     * \param[in] suspended Whether to suspend the execution of update requests.
     */
    void SetRenderingSuspended(vtkRenderWindow *renderWindow, bool suspended);

    /**
     * \brief Whether the execution of update requests is suspended for the specified render window.
     * \sa SetRenderingSuspended()
     */
    bool IsRenderingSuspended(vtkRenderWindow *renderWindow) const;

    /**
     * \brief Whether an update of the specified render window was requested but not executed yet.
     *
     * Lets a caller that needs the next frame on screen right away, e.g. to read back the depth
     * buffer, force an update only when one is due anyway.
     *
     * \sa RequestUpdate(), ForceImmediateUpdate()
     */
    bool IsUpdateRequested(vtkRenderWindow *renderWindow) const;

    /**
     * \brief Mark one step of a short interaction, such as a turn of the mouse wheel.
     *
     * Until no further step has come for a moment, IsInteracting() is true, so expensive mappers
     * may render a reduced version and ask for the full one with RequestUpdateAfterInteraction().
     * Without a timer to end the interaction, e.g. in tests, this does nothing.
     */
    void ContinueInteraction();

    /**
     * \brief Whether a short interaction marked by ContinueInteraction() is ongoing.
     */
    bool IsInteracting() const;

    /**
     * \brief Request an update of the specified render window once the interaction marked by
     * ContinueInteraction() has ended.
     *
     * For a mapper that rendered a reduced version while IsInteracting() is true, so that the
     * full version follows when the interaction rests. Outside such an interaction, this does
     * nothing.
     */
    void RequestUpdateAfterInteraction(vtkRenderWindow *renderWindow);

    /**
     * \brief Request a deferred update for all registered render windows.
     * \param[in] type Filter to update only specific window types (default: all).
     */
    void RequestUpdateAll(RequestType type = REQUEST_UPDATE_ALL);

    /**
     * \brief Immediately execute a synchronous update for all registered render windows.
     * \param[in] type Filter to update only specific window types (default: all).
     */
    void ForceImmediateUpdateAll(RequestType type = REQUEST_UPDATE_ALL);

    /**
     * \brief Called on every animation frame with the seconds since the previous one.
     */
    using AnimationFrameObserver = std::function<void(double)>;

    /**
     * \brief Request that the specified render window renders again on the next animation frame.
     *
     * Meant for mappers, which call it in every render in which they animate. The request is
     * used up by the frame it schedules, so an animation ends one frame after its mapper stops
     * asking. A render window that rendered for another reason since its last animation frame
     * skips the next one and keeps the request.
     *
     * The animation shown is derived from GetAnimationTime(), never from properties or data
     * changed on every frame.
     *
     * Requests for render windows that are not registered are ignored.
     */
    void RequestAnimationFrame(vtkRenderWindow *renderWindow);

    /**
     * \brief Seconds on a steady clock, the time from which all animations are derived.
     */
    double GetAnimationTime() const;

    /**
     * \brief Register an observer that is called on every animation frame, before the frame renders.
     *
     * Meant for animations that are not drawn by mappers, like an orbiting camera. The animation
     * clock keeps ticking while any observer is registered, regardless of whether a render window
     * asked for an animation frame. An observer may remove itself while it is called.
     *
     * \return The tag for RemoveAnimationFrameObserver(), never 0.
     */
    unsigned long AddAnimationFrameObserver(AnimationFrameObserver observer);

    /**
     * \brief Unregister an animation frame observer. Unknown tags are ignored.
     */
    void RemoveAnimationFrameObserver(unsigned long tag);

    /**
     * \brief Set the maximum number of animation frames per second.
     *
     * Throws if the frame rate is 0.
     */
    void SetAnimationFrameRate(unsigned int framesPerSecond);
    itkGetConstMacro(AnimationFrameRate, unsigned int);

    /**
     * \brief Execute one animation frame: call the observers, then request updates for the render
     * windows that asked for an animation frame.
     *
     * Must be called by the platform specific animation timer, see StartAnimationTimer().
     */
    void ExecuteAnimationFrame();

    /**
    * @brief Initialize the render windows by the aggregated geometry of all objects that are held in
    *        the data storage.
    *
    * @param dataStorage       The data storage from which the bounding object can be retrieved
    */
    virtual void InitializeViewsByBoundingObjects(const DataStorage* dataStorage);

    /**
    * @brief Initialize the given render window by the aggregated geometry of all objects that are held in
    *        the data storage.
    *
    * @param renderWindow     The specified render window to update
    * @param dataStorage      The data storage from which the bounding object can be retrieved
    * @param resetCamera      If this parameter is set to true, the camera controller will be
    *                         set / fit to the center of the rendered image. If set to false, only the
    *                         the slice navigation controller is reset to the geometry without changing
    *                         the camera view / position.
    */

    virtual void InitializeViewByBoundingObjects(vtkRenderWindow* renderWindow,
                                                 const DataStorage* dataStorage,
                                                 bool resetCamera = true);

    /**
    * @brief Initialize the render windows specified by "type" to the given geometry.
    *
    * Throws an exception if bounding box has 0 extent due to exceeding double precision range.
    *
    * @param geometry              The geometry to be used to initialize / update a
    *                              render window's time and slice navigation controller
    * @param type                  The type of update request:
    *                                - REQUEST_UPDATE_ALL will initialize / update the
    *                                    time and slice navigation controller of all retrieved render windows
    *                                - REQUEST_UPDATE_2DWINDOWS will only initialize / update the
    *                                    time and slice navigation controller of 2D render windows
    *                                - REQUEST_UPDATE_3DWINDOWS will only initialize / update the
    *                                    time and slice navigation controller of 3D render windows
    * @param resetCamera           If this parameter is set to true, the camera controller will be
    *                              set / fit to the center of the rendered image. If set to false, only the
    *                              the slice navigation controller is reset to the geometry without changing
    *                              the camera view / position.
    */
    virtual bool InitializeViews(const BaseGeometry *geometry,
                                 RequestType type = REQUEST_UPDATE_ALL,
                                 bool resetCamera = true);

    /**
    * @brief Initialize the render windows specified by "type" to the given geometry.
    *
    * Throws an exception if bounding box has 0 extent due to exceeding double precision range.
    *
    * @param geometry              The geometry to be used to initialize / update a
    *                              render window's time- and slice navigation controller
    * @param type                  The type of update request:
    *                                - REQUEST_UPDATE_ALL will initialize / update the
    *                                    time- and slice navigation controller of all retrieved render windows
    *                                - REQUEST_UPDATE_2DWINDOWS will only initialize / update the
    *                                    time- and slice navigation controller of 2D render windows
    *                                - REQUEST_UPDATE_3DWINDOWS will only initialize / update the
    *                                    time- and slice navigation controller of 3D render windows
    * @param resetCamera           If this parameter is set to true, the camera controller will be
    *                              set / fit to the center of the rendered image. If set to false, only the
    *                              the slice navigation controller is reset to the geometry without changing
    *                              the camera view / position.
    */
    virtual bool InitializeViews(const TimeGeometry *geometry,
                                 RequestType type = REQUEST_UPDATE_ALL,
                                 bool resetCamera = true);

    /**
    * @brief Initialize the render windows specified by "type" to the default viewing direction
    *        without updating the geometry information.
    *
    * @param type                  The type of update request:
    *                                - REQUEST_UPDATE_ALL will initialize the
    *                                    slice navigation controller of all retrieved render windows
    *                                - REQUEST_UPDATE_2DWINDOWS will only initialize the
    *                                    slice navigation controller of 2D render windows
    *                                - REQUEST_UPDATE_3DWINDOWS will only initialize the
    *                                    slice navigation controller of 3D render windows
    */
    virtual bool InitializeViews(RequestType type = REQUEST_UPDATE_ALL);

    /**
    * @brief Initialize the specified render window to the given geometry.
    *
    * While the global position was never set, an initialization with a geometry also sets it
    * (see GetGlobalPosition()); otherwise it leaves the global position as it is.
    *
    * Throws an exception if bounding box has 0 extent due to exceeding double precision range.
    *
    * @param renderWindow          The specific render window to update
    * @param geometry              The geometry to be used to initialize / update the
    *                              render window's time- and slice navigation controller
    * @param resetCamera           If this parameter is set to true, the camera controller will be
    *                              set / fit to the center of the rendered image. If set to false, only the
    *                              the slice navigation controller is reset to the geometry without changing
    *                              the camera view / position.
    */
    virtual bool InitializeView(vtkRenderWindow *renderWindow,
                                const BaseGeometry *geometry,
                                bool resetCamera = true);

    /**
    * @brief Initialize the specified render window to the given geometry.
    *
    * While the global position was never set, an initialization with a geometry also sets it
    * (see GetGlobalPosition()); otherwise it leaves the global position as it is.
    *
    * Throws an exception if bounding box has 0 extent due to exceeding double precision range.
    *
    * @param renderWindow          The specific render window to update
    * @param geometry              The geometry to be used to initialize / update the
    *                              render window's time- and slice navigation controller
    * @param resetCamera           If this parameter is set to true, the camera controller will be
    *                              set / fit to the center of the rendered image. If set to false, only the
    *                              the slice navigation controller is reset to the geometry without changing
    *                              the camera view / position.
    */
    virtual bool InitializeView(vtkRenderWindow *renderWindow,
                                const TimeGeometry *geometry,
                                bool resetCamera = true);

    /**
    * @brief Initialize the specified render window to the default viewing direction
    *        without updating the geometry information.
    *
    * @param renderWindow          The specific render window to update
    */
    virtual bool InitializeView(vtkRenderWindow *renderWindow);

    /** Gets the (global) TimeNavigationController responsible for
     * time-slicing. */
    const TimeNavigationController* GetTimeNavigationController() const;

    /** Gets the (global) TimeNavigationController responsible for
     * time-slicing. */
    TimeNavigationController* GetTimeNavigationController();

    /**
     * \brief The application's global position (cut point and cursor).
     *
     * Initializations of all 2D windows set its cut point (see InitializeViews()): a fit moves it
     * to the point the centered windows show, a re-initialization without fit moves only the
     * coordinates the new geometry no longer contains to the geometry's middle
     * (SliceNavigationHelper::MoveOutsideCoordinatesToMiddle). The cursor is kept. A position
     * never set (GlobalPosition::IsSet()) starts as a fit of the initialized geometry would set
     * it, with the cursor on the cut point, also on the initialization of a single window or of
     * the 3D windows. The position is set once, when the outermost view geometry change ends,
     * just before ViewGeometryChangedEvent is sent.
     */
    GlobalPosition* GetGlobalPosition();
    const GlobalPosition* GetGlobalPosition() const;

    /**
     * \brief True inside a view geometry change: InitializeView(s), including the stepper and camera
     *        writes after the slice controllers' update, and a rotation of slice planes
     *        (see ViewGeometryChangeScope).
     *
     * Slice changes in this span are not gestures. Observers that tell a user's slice change from a
     * geometry change ignore them and act on ViewGeometryChangedEvent instead.
     */
    bool IsChangingViewGeometry() const;

    /** \brief Destructor. Unregisters all render windows and removes callbacks. */
    ~RenderingManager() override;

    /**
     * \brief Execute all pending rendering requests.
     *
     * Must be called by the system whenever a RenderingManager-induced
     * request event occurs in the system pipeline.
     */
    virtual void ExecutePendingRequests();

    /**
     * \brief Check whether any registered render window is currently rendering.
     * \return True if rendering is in progress.
     */
    bool IsRendering() const;

    /**
     * \brief Abort all in-progress renderings by setting the abort flag on active render windows.
     */
    void AbortRendering();

    /** \brief Set whether LOD increase is blocked globally. */
    itkSetMacro(LODIncreaseBlocked, bool);
    /** \brief Get whether LOD increase is blocked globally. */
    itkGetMacro(LODIncreaseBlocked, bool);
    /** \brief Toggle LOD increase blocking. */
    itkBooleanMacro(LODIncreaseBlocked);

    /** \brief Set whether the LOD abort mechanism is enabled. */
    itkSetMacro(LODAbortMechanismEnabled, bool);
    /** \brief Get whether the LOD abort mechanism is enabled. */
    itkGetMacro(LODAbortMechanismEnabled, bool);
    /** \brief Toggle the LOD abort mechanism. */
    itkBooleanMacro(LODAbortMechanismEnabled);

    /** \brief Start or reset a timer for a pending high-resolution rendering request. Subclasses should override. */
    virtual void StartOrResetTimer(){};

    /** \brief Execute any pending high-resolution rendering requests. Called from a timer callback in subclasses. */
    void ExecutePendingHighResRenderingRequest();

    /** \brief Hook called when rendering starts. Override in subclasses. */
    virtual void DoStartRendering(){};
    /** \brief Hook called to monitor rendering progress. Override in subclasses. */
    virtual void DoMonitorRendering(){};
    /** \brief Hook called when rendering abort is finished. Override in subclasses. */
    virtual void DoFinishAbortRendering(){};

    /**
     * \brief Get the next LOD level for the given renderer.
     * \param[in] renderer The renderer to query (nullptr returns 0).
     * \return The next LOD level.
     */
    int GetNextLOD(BaseRenderer *renderer);

    /**
     * \brief Set the maximum LOD level.
     * \param[in] max The maximum LOD value.
     */
    void SetMaximumLOD(unsigned int max);

    /**
     * \brief Enable or disable shading for a specific LOD level.
     * \param[in] state True to enable, false to disable.
     * \param[in] lod The LOD level.
     */
    void SetShading(bool state, unsigned int lod);

    /**
     * \brief Get the shading state for a specific LOD level.
     * \param[in] lod The LOD level.
     * \return True if shading is enabled for the given LOD.
     */
    bool GetShading(unsigned int lod);

    /**
     * \brief Enable or disable the clipping plane.
     * \param[in] status True to enable, false to disable.
     */
    void SetClippingPlaneStatus(bool status);

    /**
     * \brief Get the clipping plane status.
     * \return True if the clipping plane is enabled.
     */
    bool GetClippingPlaneStatus();

    /**
     * \brief Set the shading values for rendering.
     * \param[in] ambient Ambient coefficient.
     * \param[in] diffuse Diffuse coefficient.
     * \param[in] specular Specular coefficient.
     * \param[in] specpower Specular power.
     */
    void SetShadingValues(float ambient, float diffuse, float specular, float specpower);

    /**
     * \brief Get the current shading values.
     * \return Reference to the vector of shading values [ambient, diffuse, specular, specpower].
     */
    FloatVector &GetShadingValues();

    /**
     * \brief Get the internal property list used for global rendering settings.
     * \return Smart pointer to the PropertyList.
     */
    PropertyList::Pointer GetPropertyList() const;

    /**
     * \brief Get a property from the internal property list.
     * \param[in] propertyKey The property key to look up.
     * \return Pointer to the property, or nullptr if not found.
     */
    BaseProperty *GetProperty(const char *propertyKey) const;

    /**
     * \brief Set or add a property in the internal property list.
     * \param[in] propertyKey The property key.
     * \param[in] propertyValue The property value to set.
     */
    void SetProperty(const char *propertyKey, BaseProperty *propertyValue);

    /**
    * \brief Setter for internal DataStorage
    *
    * Sets the DataStorage that is used internally. This instance holds all DataNodes that are
    * rendered by the registered BaseRenderers.
    *
    * If this DataStorage is changed at runtime by calling SetDataStorage(),
    * all currently registered BaseRenderers are automatically given the correct instance.
    * When a new BaseRenderer is added, it is automatically initialized with the currently active DataStorage.
    */
    void SetDataStorage(DataStorage *storage);

    /**
    * \brief Getter for internal DataStorage
    *
    * Returns the DataStorage that is used internally. This instance holds all DataNodes that are
    * rendered by the registered BaseRenderers.
    */
    itkGetMacro(DataStorage, DataStorage*);
    itkGetConstMacro(DataStorage, DataStorage*);

    /**
     * @brief Sets a flag to the given renderwindow to indicated that it has the focus e.g. has been clicked recently.
     * @param focusWindow
     */
    void SetRenderWindowFocus(vtkRenderWindow *focusWindow);
    itkGetMacro(FocusedRenderWindow, vtkRenderWindow *);

    void SetConstrainedPanningZooming(bool constrain);
    itkGetConstMacro(ConstrainedPanningZooming, bool);

    void SetAntiAliasing(AntiAliasing antiAliasing);
    itkGetConstMacro(AntiAliasing, AntiAliasing);

  protected:
    enum
    {
      RENDERING_INACTIVE = 0,
      RENDERING_REQUESTED,
      RENDERING_INPROGRESS
    };

    RenderingManager();

    /** Abstract method for generating a system specific event for rendering
     * request. This method is called whenever an update is requested */
    virtual void GenerateRenderingRequestEvent() = 0;

    /** Starts the platform specific timer that calls ExecuteAnimationFrame() at the given interval,
     * or changes the interval of the running timer. */
    virtual void StartAnimationTimer([[maybe_unused]] std::chrono::milliseconds interval) {}

    virtual void StopAnimationTimer() {}

    /** Restarts the platform specific timer that calls EndInteraction() once no interaction step
     * has come for a moment. Returns false if there is no such timer or it could not be started. */
    virtual bool RestartInteractionTimer() { return false; }

    /** Ends the interaction marked by ContinueInteraction() and updates the render windows passed
     * to RequestUpdateAfterInteraction() during it. */
    void EndInteraction();

    /** Called whenever a registered render window finished rendering. */
    void OnRenderWindowRendered(vtkRenderWindow *renderWindow);

    virtual void InitializePropertyList();

    bool m_UpdatePending;

    typedef std::map<BaseRenderer *, unsigned int> RendererIntMap;
    typedef std::map<BaseRenderer *, bool> RendererBoolMap;

    RendererBoolMap m_RenderingAbortedMap;

    RendererIntMap m_NextLODMap;

    unsigned int m_MaxLOD;

    bool m_LODIncreaseBlocked;

    bool m_LODAbortMechanismEnabled;

    BoolVector m_ShadingEnabled;

    bool m_ClippingPlaneEnabled;

    FloatVector m_ShadingValues;

    static void RenderingStartCallback(vtkObject *caller, unsigned long eid, void *clientdata, void *calldata);
    static void RenderingProgressCallback(vtkObject *caller, unsigned long eid, void *clientdata, void *calldata);
    static void RenderingEndCallback(vtkObject *caller, unsigned long eid, void *clientdata, void *calldata);

    typedef std::map<vtkRenderWindow *, int> RenderWindowList;

    RenderWindowList m_RenderWindowList;
    RenderWindowVector m_AllRenderWindows;
    std::set<vtkRenderWindow *> m_SuspendedRenderWindows;

    struct RenderWindowCallbacks
    {
      vtkCallbackCommand *commands[3u];
    };

    typedef std::map<vtkRenderWindow *, RenderWindowCallbacks> RenderWindowCallbacksList;

    RenderWindowCallbacksList m_RenderWindowCallbacksList;

    itk::SmartPointer<TimeNavigationController> m_TimeNavigationController;

    itk::SmartPointer<GlobalPosition> m_GlobalPosition;

    static RenderingManager::Pointer s_Instance;
    static RenderingManagerFactory *s_RenderingManagerFactory;

    PropertyList::Pointer m_PropertyList;

    DataStoragePointer m_DataStorage;

    bool m_ConstrainedPanningZooming;

  private:
    friend class ViewGeometryChangeScope;

    void BeginViewGeometryChange();

    /** Closes one level; when the outermost closes, sets the pending global cut point and sends
     * ViewGeometryChangedEvent, unless 'notify' is false (the change ends by an exception). */
    void EndViewGeometryChange(bool notify);

    /** Records a window of the open view geometry change. A window recorded twice counts as fitted if
     * either change fitted it, else as kept if either initialized it: an initialization resets a
     * turned plane. */
    void AddViewGeometryChange(const vtkRenderWindow* renderWindow, ViewGeometryChange::Kind kind);

    /** Records the global cut point after an initialization of all 2D windows, or of any window
     * while nobody chose the position yet, to be set when the outermost view geometry change ends.
     * 'fittedTwoDWindows' are the 2D windows the initialization centered; they are empty without a
     * fit. */
    void UpdatePendingGlobalCutPoint(bool fitted, const std::vector<BaseRenderer*>& fittedTwoDWindows);

    /** Whether the global position was set, or an initialization of the current view geometry
     * change will set it. */
    bool IsGlobalPositionChosen() const;

    unsigned int m_ViewGeometryChangeDepth;
    std::vector<ViewGeometryChange> m_ViewGeometryChanges;
    std::optional<Point3D> m_PendingGlobalCutPoint;

    /**
    * @brief Initialize the specified renderer to the given geometry.
    *
    * @param baseRenderer            The specific renderer to update
    * @param geometry                The geometry to be used to initialize / update the
    *                                render window's slice navigation controller
    * @param boundingBoxInitialized  If this parameter is set to true, the slice navigation controller will be
    *                                initialized / updated with the given geometry. If set to false, the geometry
    *                                of the slice navigation controller is not updated.
    * @param mapperID                The mapper ID is used to define if the given renderer is a 2D or a 3D renderer.
    *                                In case of a 2D renderer and if "boundingBoxInitialized" is set to true (slice
    *                                navigation controller will be updated with a new geometry), the position of the
    *                                slice navigation controller is set to the center slice.
    * @param resetCamera             If this parameter is set to true, the camera controller will be
    *                                set / fit to the center of the rendered image. If set to false, only the
    *                                the slice navigation controller is reset to the geometry without changing
    *                                the camera view / position.
    */
    void InternalViewInitialization(BaseRenderer *baseRenderer,
                                    const TimeGeometry *geometry,
                                    bool boundingBoxInitialized,
                                    int mapperID,
                                    bool resetCamera);

    /**
    * @brief Extend the bounding box of the given geometry to make sure the bounding box has an extent bigger than
    *        zero in any direction.
    *
    * @param originalGeometry        The original geometry to be extended
    * @param modifiedGeometry        The modified geometry where the new bounds (extended bounding box) are used / set
    */
    bool ExtendGeometryForBoundingBox(const TimeGeometry* originalGeometry, TimeGeometry::Pointer& modifiedGeometry);

    void StartAnimationClock();

    std::chrono::milliseconds GetAnimationFrameInterval() const;

    vtkRenderWindow *m_FocusedRenderWindow;
    AntiAliasing m_AntiAliasing;

    const std::chrono::steady_clock::time_point m_AnimationEpoch;
    std::chrono::steady_clock::time_point m_LastAnimationFrame;
    unsigned int m_AnimationFrameRate;
    bool m_AnimationClockRunning;

    std::set<vtkRenderWindow *> m_AnimationFrameRequests;

    /** Render windows whose animation frame is requested but not rendered yet. Their next render
     * is that frame and must not count as a render for another reason. */
    std::set<vtkRenderWindow *> m_ScheduledAnimationFrames;

    /** Render windows that rendered for another reason since the previous animation frame. */
    std::set<vtkRenderWindow *> m_RenderedBetweenAnimationFrames;

    std::map<unsigned long, AnimationFrameObserver> m_AnimationFrameObservers;
    unsigned long m_LastAnimationFrameObserverTag;

    bool m_Interacting;

    /** Render windows to update once the interaction has ended. */
    std::set<vtkRenderWindow *> m_UpdateAfterInteraction;
  };

#ifdef __GNUC__
#pragma GCC visibility push(default)
#endif

  itkEventMacroDeclaration(RenderingManagerEvent, itk::AnyEvent);
  itkEventMacroDeclaration(RenderingManagerViewsInitializedEvent, RenderingManagerEvent);

#ifdef __GNUC__
#pragma GCC visibility pop
#endif

  itkEventMacroDeclaration(FocusChangedEvent, itk::AnyEvent);

  /**
   * \brief Sent when the outermost view geometry change ends (see ViewGeometryChangeScope).
   *
   * Names every window whose view geometry changed in that span, once, and what changed it (see
   * ViewGeometryChange::Kind). A global re-initialization with nested re-initializations (for
   * example by observers of RenderingManagerViewsInitializedEvent, which is still sent at the end of
   * each initialization, inside the span) therefore ends in one event.
   *
   * Initializations without a geometry or with an invalid bounding box name their windows as kept:
   * they still reset the view direction and the slice stepper. Windows whose plane the rotation drag
   * turned are named as turned: each shows the slice through the point it was turned around.
   *
   * When an initialization of all 2D windows set the global position, it is already set when this
   * event is sent.
   */
  class MITKCORE_EXPORT ViewGeometryChangedEvent : public RenderingManagerEvent
  {
  public:
    using Self = ViewGeometryChangedEvent;
    using Superclass = RenderingManagerEvent;
    using Change = ViewGeometryChange;

    ViewGeometryChangedEvent() = default;
    explicit ViewGeometryChangedEvent(std::vector<Change> changes);
    ViewGeometryChangedEvent(const Self& other);
    ~ViewGeometryChangedEvent() override = default;

    /** \brief Every window whose view geometry changed in the span, once, in the order of the first
     *         change. */
    const std::vector<Change>& GetChanges() const;

    const char* GetEventName() const override;
    bool CheckEvent(const itk::EventObject* e) const override;
    itk::EventObject* MakeObject() const override;

  private:
    std::vector<Change> m_Changes;
  };

  /**
   * \brief Marks a view geometry change: while one is open,
   *        RenderingManager::IsChangingViewGeometry() is true.
   *
   * RenderingManager opens one around InitializeView(s); DisplayActionEventBroadcast opens one
   * around the rotation of slice planes. Scopes nest; when the outermost closes,
   * ViewGeometryChangedEvent names the windows recorded by all of them.
   *
   * A scope closed by an exception closes without notifying. When the outermost scope closes
   * normally, the observers run in its destructor; an exception they throw leaves the destructor
   * to the caller, as it would leave InitializeView(s).
   */
  class MITKCORE_EXPORT ViewGeometryChangeScope
  {
  public:
    /** \brief Opens a scope on RenderingManager::GetInstance(). */
    ViewGeometryChangeScope();
    explicit ViewGeometryChangeScope(RenderingManager& renderingManager);
    ~ViewGeometryChangeScope() noexcept(false);

    ViewGeometryChangeScope(const ViewGeometryChangeScope&) = delete;
    ViewGeometryChangeScope& operator=(const ViewGeometryChangeScope&) = delete;

    /** \brief Records a window whose geometry this change set, and what set it. */
    void AddWindow(const vtkRenderWindow* renderWindow, ViewGeometryChange::Kind kind);

  private:
    itk::SmartPointer<RenderingManager> m_RenderingManager;
    int m_UncaughtExceptions;
  };

  /**
    * Generic RenderingManager implementation for "non-rendering-platform",
    * e.g. for tests. Its factory (TestingRenderingManagerFactory) is
    * automatically on start-up and is used by default if not other
    * RenderingManagerFactory is instantiated explicitly thereafter.
    * (see mitkRenderingManager.cpp)
    */
  class MITKCORE_EXPORT TestingRenderingManager : public RenderingManager
  {
  public:
    mitkClassMacro(TestingRenderingManager, RenderingManager);
    itkFactorylessNewMacro(Self);
    itkCloneMacro(Self);

  protected:
    
    void GenerateRenderingRequestEvent() override {};
  };

} // namespace mitk

#endif
