/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitknnInteractiveTool_h
#define mitknnInteractiveTool_h

#include <mitkSegWithPreviewTool.h>
#include <mitknnInteractiveEnums.h>

#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mitk::nnInteractive
{
  class Interactor;
}

namespace mitk
{
  class ProgressTask;

  /** \brief Segmentation tool integrating the nnInteractive deep learning model.
   *
   * This tool extends SegWithPreviewTool to provide AI-assisted interactive
   * segmentation powered by the nnInteractive Python package. Users can
   * provide prompts through various interaction types (points, boxes,
   * scribbles, contours) to guide the segmentation model.
   *
   * The tool manages:
   * - A set of Interactor instances (one per InteractionType) for user input
   * - An inference session, hosted by a PythonWorker process that runs the
   *   interpreter of the tool's virtual environment
   * - Backend selection (CUDA GPU or CPU)
   *
   * The typical lifecycle is:
   * -# Check the installation of the virtual environment (GetVirtualEnvName())
   *    with a PythonPackage::PackageProbe
   * -# Start a session via StartSession() (downloads and loads the model)
   * -# Enable an interactor via EnableInteractor() for user interaction
   * -# The tool automatically updates the preview segmentation on each interaction
   * -# End the session via EndSession() or tool deactivation
   *
   * \sa SegWithPreviewTool, PythonWorker, nnInteractive::Interactor,
   *     QmitknnInteractiveToolGUI
   */
  class MITKPYTHONSEGMENTATION_EXPORT nnInteractiveTool : public SegWithPreviewTool
  {
  public:
    /** \brief Which interaction types the running session's model checkpoint
     *         supports.
     *
     * Populated from the session's capability metadata
     * (\c supported_interactions and \c supports_initial_label). Used by the
     * GUI to enable or disable the interaction buttons. Applies to both local
     * and remote sessions; a remote server may host a checkpoint with
     * different capabilities than the local default.
     *
     * \sa GetSupportedInteractions()
     */
    struct SupportedInteractions
    {
      bool Point = true;    /**< \brief Point ("points") interaction supported. */
      bool Box = true;      /**< \brief Box ("bbox2d"/"bbox3d") interaction supported. */
      bool Scribble = true; /**< \brief Scribble ("scribble") interaction supported. */
      bool Lasso = true;    /**< \brief Lasso ("lasso") interaction supported. */
      bool Mask = true;     /**< \brief Initial-segmentation mask ("initial_label") supported. */
    };

    /** \brief Why a running session was lost.
     *
     * \sa SessionLostEvent
     */
    struct SessionLoss
    {
      enum class Cause
      {
        RemoteConnection, /**< \brief The lease expired, or the server is at capacity or unreachable. */
        WorkerExited,     /**< \brief The worker process that hosted the session ended unexpectedly. */
        Cancelled         /**< \brief A prompt was canceled, which ended the worker process of the session. */
      };

      Cause Reason;
      std::string Details; /**< \brief What was reported, e.g. the exit code and last output of the worker. */
      bool ByProgram = false; /**< \brief A program canceled its own work, like a prompt of AddPrompt() or the update that seeds a session it started; false if the user or another program canceled it. */
    };

    mitkClassMacro(nnInteractiveTool, SegWithPreviewTool)
    itkFactorylessNewMacro(Self)

    /** \brief Returns the display name of this tool.
     *
     * \return The string "nnInteractive".
     */
    const char* GetName() const override;

    std::vector<Citation> GetCitations() const override;

    /** \brief Returns the icon resource for this tool.
     *
     * Loads the "AI.svg" icon from the MitkSegmentation module resources.
     *
     * \return The icon as a us::ModuleResource.
     */
    us::ModuleResource GetIconResource() const override;

    /** \brief Called when the tool is deactivated.
     *
     * Disables any active interactor, resets all interactions, and ends the
     * Python session. Emits DeactivatedEvent at the end so observers can
     * run cleanup that must not happen from the destructor path (e.g.
     * removing unused auto-created labels in the GUI).
     *
     * While a prompt computes, the session ends only once the prompt has
     * stopped, after DeactivatedEvent. While StartSession() runs, the start
     * ends itself, and DeactivatedEvent is not emitted.
     *
     * \sa DeactivatedEvent
     */
    void Deactivated() override;

    /** \brief Returns whether unconfirmed results would be lost on deactivation.
     *
     * Honors the RequestDeactivationConfirmation flag like the base class, but
     * takes pending interactions instead of unconfirmed preview content as the
     * signal: DoUpdatePreview() defines the preview label on every call, which
     * keeps the base class flag set even for an empty preview.
     *
     * \return \c true if any interaction or initial mask awaits confirmation.
     *
     * \sa HasInteractions()
     */
    bool ConfirmBeforeDeactivation() override;

    /** \brief Map type associating InteractionType keys to Interactor instances.
     */
    using InteractorMap = std::unordered_map<nnInteractive::InteractionType, std::unique_ptr<nnInteractive::Interactor>>;

    /** \brief Returns a reference to the map of all interactors.
     *
     * \return A const reference to the InteractorMap containing all
     *         registered interactors.
     */
    const InteractorMap& GetInteractors() const;

    /** \brief Returns the interactor for a specific interaction type.
     *
     * \param[in] interactionType The interaction type to look up.
     *
     * \return Pointer to the corresponding Interactor.
     *
     * \throw std::out_of_range if the interaction type is not registered.
     */
    const nnInteractive::Interactor* GetInteractor(nnInteractive::InteractionType interactionType) const;

    /** \brief Enables an interactor for the given interaction and prompt type.
     *
     * Any other currently enabled interactor is automatically disabled first.
     * Only one interactor may be active at a time.
     *
     * \param[in] nextInteractionType The interaction type to enable.
     * \param[in] promptType The prompt type (positive or negative) for the
     *                       interaction.
     *
     * \sa DisableInteractor()
     */
    void EnableInteractor(nnInteractive::InteractionType nextInteractionType, nnInteractive::PromptType promptType);

    /** \brief Disables an interactor.
     *
     * If a specific interaction type is provided, that interactor is disabled.
     * Otherwise, the currently enabled interactor (if any) is disabled.
     *
     * \param[in] interactionType The interaction type to disable. If
     *            \c std::nullopt, the currently enabled interactor is disabled.
     *
     * \sa EnableInteractor()
     */
    void DisableInteractor(std::optional<nnInteractive::InteractionType> interactionType = std::nullopt);

    /** \brief Resets all interactors and clears the current preview.
     *
     * All interaction data (points, boxes, scribbles, contours) is removed
     * and the Python session's interaction state is reset. Also clears any
     * initial segmentation mask. The enabled interactor, if any, is
     * disabled.
     */
    void ResetInteractions();

    /** \brief Checks whether any interactor has recorded interactions.
     *
     * Also returns \c true if an initial segmentation mask has been set via
     * InitializeSessionWithMask().
     *
     * \return \c true if any interactions or initial mask exist,
     *         \c false otherwise.
     */
    bool HasInteractions() const;

    /** \brief Tells that a session runs and has interactions, whose result can be confirmed. */
    bool HasResultToConfirm() const override;

    /** \brief Reverts the most recent interaction.
     *
     * Calls the nnInteractive session's \c undo(), which restores the
     * prediction to the state before the last interaction (point, box,
     * scribble, lasso, or initial-segmentation mask). On success, the
     * visualization of the undone prompt is removed and the preview is
     * refreshed from the restored target buffer.
     *
     * Call it again to go further back, as long as CanUndo() is \c true. The
     * session decides how many of its last interactions it keeps for that:
     * ten by default since nnInteractive 2.8, a number set by the server of a
     * remote session, and only the last one before nnInteractive 2.8. A reset
     * of the interactions empties that history. This is a no-op when no
     * session is running or CanUndo() is \c false.
     *
     * \sa CanUndo(), SupportsUndo()
     */
    void UndoLastInteraction();

    /** \brief Returns whether an interaction is currently available to undo.
     *
     * \c true after a new interaction has been applied, until the session has
     * no further interaction to go back to or the interactions are reset.
     * Cheap (no Python call); reflects the tool's record of the interactions
     * that the session can undo.
     *
     * \return \c true if UndoLastInteraction() would revert something.
     *
     * \sa UndoLastInteraction(), SupportsUndo()
     */
    bool CanUndo() const;

    /** \brief A prompt as AddPrompt() takes it, without its points.
     */
    struct Prompt
    {
      nnInteractive::InteractionType InteractionType;
      nnInteractive::PromptType PromptType;
    };

    /** \brief Returns the prompt of AddPrompt() that was the last interaction,
     *         while it is.
     *
     * Lets a GUI tell the prompts of a program from those of the user.
     * Empty after a prompt of an interactor or an initial mask, after a
     * reset, and after the session has ended. An undo makes the interaction
     * before the undone one the last interaction again, as far as the session
     * keeps interactions for undo.
     *
     * \sa InteractionsChangedEvent
     */
    std::optional<Prompt> GetLastProgramPrompt() const;

    /** \brief Returns whether the running session's backend supports undo.
     *
     * The session's \c supports_undo capability (present on both local and
     * remote sessions). Older nnInteractive versions without undo report
     * \c false, letting the GUI keep the Undo control disabled. Returns
     * \c false when no session is running.
     *
     * \sa UndoLastInteraction()
     */
    bool SupportsUndo() const;

    /** \brief Returns whether auto-zoom is enabled.
     *
     * When auto-zoom is enabled, the nnInteractive model automatically
     * zooms into the region of interest during inference.
     *
     * This is the chosen option. A session on the CPU runs without auto-zoom
     * but leaves the option as it is for later sessions.
     *
     * \return \c true if auto-zoom is enabled, \c false otherwise.
     *
     * \sa SetAutoZoom(), IsAutoZoomAvailable()
     */
    bool GetAutoZoom() const;

    /** \brief Enables or disables auto-zoom.
     *
     * If a session is currently running and auto-zoom is available, the
     * setting is applied immediately to the Python session.
     *
     * \param[in] autoZoom \c true to enable auto-zoom, \c false to disable.
     *
     * \sa GetAutoZoom(), IsAutoZoomAvailable()
     */
    void SetAutoZoom(bool autoZoom);

    /** \brief Returns whether the session can apply auto-zoom.
     *
     * \return \c false while a session runs on the CPU, \c true otherwise.
     */
    bool IsAutoZoomAvailable() const;

    /** \brief Returns whether auto-refine is enabled.
     *
     * When auto-refine is enabled, predictions are automatically run on
     * initial segmentation masks provided via InitializeSessionWithMask().
     *
     * \return \c true if auto-refine is enabled, \c false otherwise.
     *
     * \sa SetAutoRefine()
     */
    bool GetAutoRefine() const;

    /** \brief Enables or disables auto-refine.
     *
     * If the initial mask is all a running session has, the mask is applied
     * again, so the change takes effect right away. Otherwise it applies to
     * the next initial mask.
     *
     * \param[in] autoRefine \c true to enable auto-refine, \c false to
     *                       disable.
     *
     * \sa GetAutoRefine()
     */
    void SetAutoRefine(bool autoRefine);

    /** \brief Returns the currently active computation backend.
     *
     * The backend is determined during StartSession() based on hardware
     * availability and user preferences.
     *
     * \return The active Backend, or \c std::nullopt if no session has been
     *         started.
     */
    std::optional<nnInteractive::Backend> GetBackend() const;

    /** \brief Returns the name of the Python virtual environment used.
     *
     * The virtual environment name matches the tool's display name
     * ("nnInteractive").
     *
     * \return The virtual environment name as a string.
     */
    std::string GetVirtualEnvName() const;

    /** \brief The preferences baked into a session at initialization, each paired
     *         with its default value (as stored).
     *
     * Single source of truth shared by the tool and its GUI:
     * - StartSession() seeds these so the stored values match what the session
     *   actually uses. Otherwise the first preferences "OK" after a fresh install
     *   writes a default into a never-stored key, which mitk::Preferences reports
     *   as a value change and which the GUI would act on by ending the session.
     * - The GUI ends a running session whenever one of these keys changes, since
     *   the session can no longer match the new settings.
     *
     * Live or GUI-only settings (auto-zoom, auto-refine, automation, shortcut
     * labels, install mode) are deliberately excluded.
     */
    static const std::vector<std::pair<std::string, std::string>>& GetSessionDefiningPreferences();

    /** \brief Starts an nnInteractive inference session in the configured mode.
     *
     * Starts a worker process with the interpreter of the virtual environment.
     * In local mode it downloads/loads the model checkpoint and initializes the
     * inference session on a CUDA or CPU backend (determined from CUDA device
     * availability and user preferences). In remote mode it claims a session on
     * the configured nninteractive-server, which provides the model and compute.
     * In both modes the reference image is bound to the session.
     *
     * If a session is already running, it is ended first.
     *
     * The worker downloads and loads off the GUI thread, so this returns before
     * the session has started. A deactivation of the tool or an AbortSession()
     * meanwhile ends the start, and so does cancelling \p task, which kills the
     * worker right away.
     *
     * \param[in] task A cancelable task the user sees, kept until \p done.
     * \param[in] done Receives null once the session runs, or a mitk::Exception
     *            if the session setup fails (local or remote), was cancelled or
     *            was aborted. Runs on the GUI thread, before this returns if
     *            the start fails right away, e.g. while the tool is busy or
     *            no server is configured. Not called if the tool is destroyed
     *            first.
     *
     * \pre nnInteractive must be installed in the virtual environment.
     * \pre A reference image must be available through the ToolManager.
     *
     * \sa EndSession(), IsSessionRunning(), IsRemoteSession()
     */
    void StartSession(std::shared_ptr<ProgressTask> task, std::function<void(std::exception_ptr error)> done);

    /** \brief Ends the current nnInteractive inference session.
     *
     * For a remote session it first releases the server lease (best-effort) so
     * the slot frees up for other users. Then it ends the worker process, which
     * frees the model and all memory of the session. This is a no-op if no
     * session is running.
     *
     * \sa StartSession(), IsSessionRunning()
     */
    void EndSession();

    /** \brief Tears down a session that was lost.
     *
     * Disables the active interactor, ends the (now dead) session, clears all
     * interactions/prompts and the preview, and refreshes the render windows.
     * SessionEndedEvent (emitted by the internal EndSession) lets the GUI
     * revert its session-dependent controls so the user only has to click
     * Initialize to start over.
     *
     * While StartSession() runs or a prompt computes, this only asks them to
     * stop. The teardown follows once they have.
     *
     * \warning Must be called from a clean call stack (e.g. deferred from the
     *          GUI), never from within an interactor's event handling, because
     *          it disables and resets the interactors.
     *
     * \sa SessionLostEvent, EndSession()
     */
    void AbortSession();

    /** \brief Checks whether an nnInteractive session is currently running.
     *
     * Stays \c true for a session whose worker has died until the session is
     * ended, so that AbortSession() can clean up.
     */
    bool IsSessionRunning() const;

    /** \brief Returns whether StartSession() has not ended yet.
     *
     * AbortSession() meanwhile ends the start once its work has stopped.
     */
    bool IsSessionStarting() const;

    /** \brief Whether the session was asked to end, by AbortSession() or a
     *         deactivation, while work still used it.
     *
     * IsSessionRunning() stays \c true until the teardown, which follows the
     * work, in a call posted to the GUI thread.
     */
    bool IsSessionEnding() const;

    /** \brief Why the session that StartSession() started last was lost, if it was.
     *
     * Set with SessionLostEvent, also when no GUI listens, and kept until the
     * next StartSession().
     */
    std::optional<SessionLoss> GetLastSessionLoss() const;

    /** \brief Tells that a prompt can be cancelled, which ends the session. */
    bool IsCancelable() const override;

    /** \brief Returns whether the running session is a remote (server) session.
     *
     * \return \c true if the current session was started in remote mode (i.e.
     *         it talks to an nninteractive-server), \c false for a local
     *         session or when no session is running.
     *
     * \sa StartSession()
     */
    bool IsRemoteSession() const;

    /** \brief Returns which interaction types the running session supports.
     *
     * Reads the session's capability metadata. If no session is running, all
     * interactions are reported as supported (the defaults).
     *
     * \return A SupportedInteractions struct.
     *
     * \sa SupportedInteractions
     */
    SupportedInteractions GetSupportedInteractions() const;

    /** \brief Returns the running session's model checkpoint license, if any.
     *
     * The nnInteractive session reports it identically for local sessions
     * (first line of the checkpoint's LICENSE file, or a fallback for the
     * official model) and remote sessions (mirrored from the server's
     * /capabilities response). The special value "!!MISSING!!" means the
     * license is unknown. Returns \c std::nullopt when no session is running or
     * no license is reported.
     *
     * \sa GetSupportedInteractions()
     */
    std::optional<std::string> GetModelLicense() const;

    /** \brief Initializes or reinitializes the session with an existing mask.
     *
     * Provides an existing segmentation mask as an initial segmentation to
     * the nnInteractive model, allowing users to refine an existing
     * segmentation. The mask replaces any previous initial segmentation and
     * triggers a preview update.
     *
     * The mask is taken to be the content of the active label of the target
     * segmentation, which Confirm replaces with the preview. Once the mask is
     * in the preview, that label is hidden while the preview is visible, until
     * the interactions are reset, the result is confirmed or the session ends.
     *
     * \param[in] mask Pointer to the mask Image to use as initial
     *                 segmentation. If \c nullptr, this is a no-op. A mask
     *                 with several time steps is read at the time step of
     *                 the segmentation that the session works on.
     *
     * \sa ResetInteractions()
     */
    void InitializeSessionWithMask(Image* mask);

    /** \brief Also shows the label of the initial mask while the preview is
     *         hidden, so the two can be compared.
     *
     * \sa InitializeSessionWithMask()
     */
    void SetPreviewVisibility(bool visible) override;

    /** \brief Also shows the label of the initial mask while the preview is
     *         fully transparent, as if it were hidden.
     *
     * \sa SetPreviewVisibility()
     */
    void SetPreviewOpacity(float opacity) override;

    /** \brief Prompts the model as an interactor does, from points instead
     *         of mouse input, and updates the preview.
     *
     * For programs that know where to prompt, like scripts or an AI agent.
     * The interactor of the interaction type draws the prompt as if the
     * mouse had drawn it in a render window that shows \p plane, and the
     * model gets what that drawing gives. UndoLastInteraction() undoes it
     * like any other.
     *
     * \param[in] interactionType What the points describe:
     *            - Point: one point, in or outside the structure;
     *            - Box: two opposite corners of a box around the structure;
     *            - Scribble: a line of at least two and at most 100 points,
     *              painted with the brush of the scribble interactor;
     *            - Lasso: a closed contour of at least three and at most 100
     *              points, whose inside is the prompt.
     * \param[in] points In world coordinates, inside the reference image.
     * \param[in] promptType Whether the prompt marks the structure or what
     *            does not belong to it.
     * \param[in] plane The plane the points were drawn in, like that of a
     *            render window, onto which they are projected. Without it,
     *            the points must lie in one slice of the reference image,
     *            as a render window lays it out.
     * \param[in] done Receives null once the prediction is in the preview, or
     *            a mitk::Exception if it failed. Runs on the GUI thread once
     *            the update has ended, which is after this returns unless the
     *            prompt failed right away. Not called if this throws or if
     *            the tool is destroyed first. The tool keeps it until then,
     *            so it must not own the tool.
     *
     * \throw mitk::Exception if no session runs, a prompt still computes, the
     *        model does not support the interaction, or the points do not
     *        fit it.
     */
    void AddPrompt(nnInteractive::InteractionType interactionType,
                   const std::vector<Point3D>& points,
                   nnInteractive::PromptType promptType,
                   const PlaneGeometry* plane,
                   std::function<void(std::exception_ptr error)> done);

    /**
     * \brief Tells whether a prompt of AddPrompt() has not reported to its \p done yet.
     *
     * Also for a moment after the update of the prompt has ended, until the
     * report runs on the GUI thread. AddPrompt() refuses another prompt
     * meanwhile.
     */
    bool IsPromptPending() const;

    /** \brief Event triggered when a session has started, by StartSession()
     *         from whatever caller.
     */
    Message<> SessionStartedEvent;

    /** \brief Event triggered when the tool requests cleanup confirmation.
     *
     * Emitted when the segmentation is confirmed and the tool needs to
     * clean up interactor data. The boolean parameter indicates whether the
     * cleanup was confirmed.
     */
    Message1<bool> ConfirmCleanUpEvent;

    /** \brief Event triggered after the preview has been updated from a prompt.
     *
     * Emitted on the GUI thread once the prediction of an update driven by an
     * enabled interactor (i.e., the user placed a point/box/scribble/lasso) or
     * by AddPrompt() has been written to the preview image. That is after
     * DoUpdatePreview() has returned, as the prediction runs off the GUI
     * thread. GetLastProgramPrompt() tells the two apart.
     *
     * Not emitted for initial-mask-based updates or reset operations.
     */
    Message<> PreviewUpdatedEvent;

    /** \brief Event triggered when the interactions have changed, by whatever
     *         caller: a prompt or an initial mask was added, the last
     *         interaction was undone, the interactions were reset, or the
     *         teardown of the session cleared them.
     *
     * \sa CanUndo(), GetLastProgramPrompt()
     */
    Message<> InteractionsChangedEvent;

    /** \brief Event triggered when auto-zoom or auto-refine has changed, by
     *         whatever caller.
     */
    Message<> OptionsChangedEvent;

    /** \brief Event triggered at the end of Deactivated().
     *
     * Emitted after the tool has released interactors and ended its Python
     * session, or before the session ends if a prompt still computes (see
     * Deactivated()). GUI code can subscribe to run teardown logic that must happen
     * on a proper user-initiated deactivation (as opposed to the GUI's Qt
     * destructor, which may run during application shutdown when observers
     * and widgets are in a partially-destructed state).
     */
    Message<> DeactivatedEvent;

    /** \brief Event triggered when the session has ended.
     *
     * Emitted from EndSession() after the session has been torn down.
     * Fires both on a normal Deactivated() (in which case DeactivatedEvent
     * follows, or precedes it if a prompt still computed) and when the session is auto-ended because the current image
     * or segmentation time step changed during a 4D session. GUI code can
     * subscribe to revert session-dependent UI controls to their pre-init
     * state.
     */
    Message<> SessionEndedEvent;

    /** \brief Event triggered when a running session was lost.
     *
     * Emitted while the (now dead) session is still nominally running, when an
     * operation failed because the remote lease expired, the server is at
     * capacity or unreachable, the worker process ended, or the user cancelled
     * a prompt, which ends the worker process as well. Teardown has NOT
     * happened yet: the GUI must defer it, calling AbortSession() on the next
     * event-loop tick (teardown must not run inside an interactor's event
     * handling), which then ends the session and fires SessionEndedEvent. Do
     * not assume the session is already ended when this fires.
     *
     * A loss is noticed only by the next operation: nothing watches an idle
     * session, so a remote lease that expires meanwhile is reported when the
     * user interacts again.
     *
     * \sa SessionEndedEvent, AbortSession()
     */
    Message1<const SessionLoss&> SessionLostEvent;

  protected:
    /** \brief Default constructor. Initializes interactors and connects events.
     */
    nnInteractiveTool();

    /** \brief Destructor. Disconnects interactor events.
     */
    ~nnInteractiveTool() override;

    /** \brief Sets the ToolManager and forwards it to all interactors.
     *
     * \param[in] toolManager Pointer to the ToolManager to associate with
     *                        this tool and its interactors.
     */
    void SetToolManager(ToolManager* toolManager) override;

    /** \brief Updates the preview segmentation based on the latest interaction.
     *
     * Dispatches the latest interaction data to the nnInteractive Python
     * model and writes the prediction result into the preview image. The model
     * predicts off the GUI thread.
     *
     * \param[in] inputAtTimeStep The input image at the current time step.
     * \param[in] oldSegAtTimeStep The previous segmentation at the current
     *                             time step (unused).
     * \param[in,out] previewImage The preview segmentation to update with
     *                             the prediction result.
     * \param[in] timeStep The current time step.
     */
    void DoUpdatePreview(const Image* inputAtTimeStep, const Image* oldSegAtTimeStep, MultiLabelSegmentation* previewImage, TimeStepType timeStep) override;

    /** \brief Tears the running session down when the current time step no
     *         longer matches the time step the session was bound to.
     *
     * The Python inference model is intrinsically 3D, so each session is
     * bound to a single 3D slice extracted at the time step that was active
     * when StartSession() ran. If the current image or segmentation time
     * step diverges from that bound time step, all unconfirmed interactions
     * are discarded, the preview is cleared, and the session is ended. This
     * override deliberately does not chain to the base implementation, whose
     * lazy-preview UpdatePreview() call would invoke DoUpdatePreview()
     * against a stale Python binding.
     */
    void OnTimePointChanged() override;

    /** \brief Forwards unhandled interaction events to the enabled interactor.
     *
     * \param[in] event The interaction event to process.
     * \param[in] isHandled Whether the event has already been handled.
     */
    void Notify(InteractionEvent* event, bool isHandled) override;

    /** \brief Called when a confirmed segmentation needs cleanup.
     *
     * Emits the ConfirmCleanUpEvent to notify the GUI.
     */
    void ConfirmCleanUp() override;

    /** \brief Configures a label in the preview segmentation with a given
     *         value and color.
     *
     * Creates the label if it does not yet exist, updates its color, and
     * sets it as the active label.
     *
     * \param[in] value The label pixel value.
     * \param[in] color The color to assign to the label.
     */
    void SetPreviewLabel(MultiLabelSegmentation::LabelValueType value, const Color& color);

    /** \brief Suspends the input of the interactors, so a prompt made while
     *         this one computes is ignored.
     */
    void UpdatePrepare() override;

    /** \brief Resumes the input of the interactors, and ends the session
     *         once a prompt has stopped, if it was asked for meanwhile.
     *
     * The tool can be deactivated, the session aborted or the time point
     * changed while a prompt computes off the GUI thread, which uses the worker.
     */
    void UpdateCleanUp() override;

  private:
    /** \brief Ends the session and clears the interactions and the preview.
     *
     * Runs through AbortSession() once nothing uses the worker: right away, or
     * once a prompt that used it has stopped, also for a deactivation of the
     * tool.
     */
    void TearDownSession();

    /** \brief Reports why a prompt failed: a lost or cancelled session goes to
     *         SessionLostEvent, any other error is rethrown.
     *
     * Runs in the scope of the origin of the update, see RunOffGUIThread().
     */
    void EndFailedPrompt(std::exception_ptr error, const ProgressTask* task);

    /** \brief Records the loss and sends SessionLostEvent. */
    void ReportSessionLoss(const SessionLoss& loss);

    /** \brief Tells the caller of AddPrompt() what became of its prompt. */
    void EndProgramPrompt();

    /** \brief If an error means the session is lost, request teardown and
     *         report it as handled.
     *
     * Emits SessionLostEvent (the GUI then tears the session down on the next
     * event-loop tick via AbortSession(), since teardown must not run while an
     * interactor is mid-event) and returns \c true so the caller can swallow
     * the error. Returns \c false for any other error, which the caller should
     * rethrow.
     */
    bool HandleSessionError(const Exception& error);

    /** \brief Hides the label of an applied initial mask while the preview is
     *         visible and not fully transparent, and shows it otherwise.
     */
    void UpdateSeedLabelVisibility();

    class Impl;
    std::unique_ptr<Impl> m_Impl;
  };
}

#endif
