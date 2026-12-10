/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitknnInteractiveToolGUI_h
#define QmitknnInteractiveToolGUI_h

#include <QmitkSegWithPreviewToolGUIBase.h>
#include <mitkExclusiveInteraction.h>
#include <mitkIPreferences.h>
#include <mitkLabelSetImage.h>
#include <mitknnInteractiveTool.h>
#include <mitkWeakPointer.h>
#include <MitkPythonSegmentationUIExports.h>

#include <QString>

#include <memory>
#include <optional>
#include <vector>

class QAbstractButton;
class QButtonGroup;
class QPushButton;

namespace Ui
{
  class QmitknnInteractiveToolGUI;
}

/** \brief GUI widget for the nnInteractiveTool segmentation tool.
 *
 * This class provides the user interface for the nnInteractive segmentation
 * tool. It extends QmitkSegWithPreviewToolGUIBase and manages:
 *
 * - Session initialization and settings (initialize button, settings)
 * - Prompt type selection (positive / negative)
 * - Interactor mode buttons (point, box, scribble, lasso)
 * - Auto-zoom and auto-refine options
 * - Mask-based session initialization
 * - Automation modes (auto-confirm after a single interaction;
 *   auto-create-next-label on confirm, with an optional bypass of the
 *   global label-naming preferences)
 * - Optional shortcut hints in button labels
 * - Keyboard shortcuts for common actions (R: reset, U: undo, C: confirm,
 *   T: toggle prompt type, P/B/S/L: toggle interactors, V: toggle preview
 *   visibility)
 *
 * \sa mitk::nnInteractiveTool, QmitkSegWithPreviewToolGUIBase,
 *     QmitkPipInstallDialog
 */
class MITKPYTHONSEGMENTATIONUI_EXPORT QmitknnInteractiveToolGUI : public QmitkSegWithPreviewToolGUIBase
{
  Q_OBJECT

public:
  mitkClassMacro(QmitknnInteractiveToolGUI, QmitkSegWithPreviewToolGUIBase);
  itkFactorylessNewMacro(Self);

protected:
  /** \brief Alias for mitk::nnInteractive::InteractionType. */
  using InteractionType = mitk::nnInteractive::InteractionType;

  /** \brief Alias for mitk::nnInteractive::PromptType. */
  using PromptType = mitk::nnInteractive::PromptType;

  /** \brief Constructs the GUI with confirm segmentation button disabled by default.
   */
  QmitknnInteractiveToolGUI();

  /** \brief Destructor. Restores any override cursors and disconnects events.
   */
  ~QmitknnInteractiveToolGUI() override;

  /** \brief Initializes the UI widgets and connects signals.
   *
   * Sets up the form from the .ui file, initializes icons, prompt type
   * buttons, interactor buttons, checkboxes, keyboard shortcuts, and
   * connects all signal/slot connections.
   *
   * \param[in] mainLayout The parent layout to add the GUI widgets to.
   */
  void InitializeUI(QBoxLayout* mainLayout) override;

  void ConnectNewTool(mitk::SegWithPreviewTool* newTool) override;
  void DisconnectOldTool(mitk::SegWithPreviewTool* oldTool) override;

  /** \brief Disables the panel while a prompt computes and catches up on a
   *         label change made meanwhile once it has ended.
   */
  void BusyStateChanged(bool isBusy) override;

  /** \brief Shows an installation or uninstallation made elsewhere, like in
   *         the preferences, once the window is active again. */
  bool event(QEvent* event) override;

  /** \brief Initializes the prompt type button group and shortcut.
   */
  void InitializePromptType();

  /** \brief Initializes the interactor toggle buttons with icons and shortcuts.
   */
  void InitializeInteractorButtons();

  /** \brief Enables or disables the initialize and settings buttons.
   *
   * \param[in] enabled Whether the buttons should be enabled.
   */
  void EnableInitializeButtons(bool enabled);

  /** \brief Tells the user that the session of this GUI's Initialize button
   *         runs on the CPU, which is slow, and how to do better.
   *
   * Shown once per run of the application, and not at all if the CPU was
   * chosen in the preferences.
   */
  void WarnAboutCpuBackend();

  /** \brief Handles the initialize button toggle event.
   *
   * When checked, creates the virtual environment, Python context, and
   * installs nnInteractive if needed, then starts the inference session.
   *
   * When unchecked, ends the current inference session.
   *
   * \param[in] checked Whether the button is checked.
   */
  void OnInitializeButtonToggled(bool checked);

  /** \brief Opens the nnInteractive preferences dialog.
   */
  void OnSettingsButtonClicked();

  /** \brief Resets all interactions and switches to positive prompt type.
   *
   * Also clears the auto-created-label tracking via
   * InvalidateAutoCreatedLabel() so the next deactivation does not try to
   * remove a label the user has effectively re-claimed by resetting.
   */
  void OnResetInteractionsButtonClicked();

  /** \brief Undoes the last interaction.
   *
   * Delegates to nnInteractiveTool::UndoLastInteraction(), which reverts the
   * most recent interaction and removes its prompt visualization.
   */
  void OnUndoButtonClicked();

  /** \brief Handles auto-refine checkbox toggle.
   *
   * \param[in] checked Whether auto-refine should be enabled.
   */
  void OnAutoRefineCheckBoxToggled(bool checked);

  /** \brief Handles auto-zoom checkbox toggle.
   *
   * \param[in] checked Whether auto-zoom should be enabled.
   */
  void OnAutoZoomCheckBoxToggled(bool checked);

  /** \brief Handles prompt type changes between positive and negative.
   *
   * Re-enables the currently active interactor with the new prompt type
   * and updates the cursor accordingly.
   */
  void OnPromptTypeChanged();

  /** \brief Handles toggling of an interactor button.
   *
   * When checked, enables the corresponding interactor and sets an
   * appropriate cursor. When unchecked, disables the interactor and
   * restores the default cursor.
   *
   * \param[in] interactionType The interaction type being toggled.
   * \param[in] checked Whether the interactor should be enabled.
   */
  void OnInteractorToggled(mitk::nnInteractive::InteractionType interactionType, bool checked);

  /** \brief Reacts to a change of the selected label in the host's label
   *         inspector while a session is running.
   *
   * Acts only on a single-label selection and delegates to
   * MaybeInitializeWithLabelMask(), which seeds the session from the selected
   * label if it has content.
   *
   * \param[in] labels The now-selected label values.
   */
  void OnActiveLabelChanged(const mitk::MultiLabelSegmentation::LabelValueVectorType& labels);

  /** \brief Handles cleanup confirmation from the tool.
   *
   * Resets the interactions after any confirm. Only a confirm with the
   * Confirm button of this GUI, by the user or auto-confirm, continues with
   * the automations: auto-create-next-label and re-enabling the last
   * interactor. Other callers, like the REST API, choose the next label
   * themselves.
   *
   * \param[in] isConfirmed Whether the cleanup was confirmed.
   */
  void OnConfirmCleanUp(bool isConfirmed);

  /** \brief Handles the tool's PreviewUpdatedEvent.
   *
   * When "auto-confirm" is enabled, schedules an auto-click of the Confirm
   * button on the next event-loop tick, unless the prompt came from a
   * program instead of the user. No-op otherwise.
   */
  void OnPreviewUpdated();

  /** \brief Handles the tool's InteractionsChangedEvent.
   *
   * Refreshes the Undo button and tells which prompt a program made last,
   * as the interactor buttons only show the prompts of the user.
   */
  void OnInteractionsChanged();

  /** \brief Shows the auto-zoom and auto-refine options of the tool, whoever
   *         set them.
   */
  void OnToolOptionsChanged();

  /** \brief Handles the tool's DeactivatedEvent.
   *
   * Runs on a proper user-initiated tool deactivation (as opposed to the
   * GUI's Qt destructor, which may fire during application shutdown when
   * observers and widgets are partially destroyed). Performs the unused-
   * auto-label cleanup here so we never touch the segmentation from the
   * destructor path.
   */
  void OnToolDeactivated();

  /** \brief Handles the tool's SessionStartedEvent.
   *
   * Enables the session-dependent UI controls and seeds the session from the
   * selected label, whether the Initialize button or another caller started
   * the session. A session on the CPU gets no auto-zoom.
   */
  void OnSessionStarted();

  /** \brief Handles the tool's SessionEndedEvent.
   *
   * Reverts the session-dependent UI controls (interactor toggles, prompt
   * type, reset, settings) back to their pre-init state and re-enables the
   * Initialize button. Fires when the user changes the time step during a
   * 4D session, and also as part of a normal tool deactivation (where the
   * extra UI revert is harmless because the GUI is being torn down).
   */
  void OnSessionEnded();

  /** \brief Handles the tool's SessionLostEvent.
   *
   * A remote session was lost server-side (idle timeout, server restart, or
   * the server is at capacity / unreachable), the worker process hosting
   * the session ended, or the user cancelled a prompt, which ends the worker
   * process. The session is still nominally running when this
   * fires: it defers teardown to the next event-loop tick (AbortSession(),
   * which ends the session and clears the interactions and preview), then
   * informs the user that they need to re-initialize. Deferring both the
   * teardown and the dialog avoids re-entrancy when the event fires from
   * within an interaction. A guard ensures a second loss event cannot stack a
   * duplicate teardown or dialog.
   */
  void OnSessionLost(const mitk::nnInteractiveTool::SessionLoss& loss);

  /** \brief Shows the model checkpoint license below the Initialize button, or
   *         clears it when passed \c std::nullopt.
   *
   * Mirrors the napari plugin: a normal license string is shown as
   * "Model license: <value>", the "!!MISSING!!" sentinel is shown as a red
   * "Model license: UNKNOWN (warning!)", and an empty/absent license hides the
   * label. Driven by the session lifecycle, so it works for local and remote
   * sessions alike.
   */
  void UpdateModelLicenseDisplay(const std::optional<std::string>& license);

  /** \brief Returns the connected nnInteractiveTool.
   *
   * \return Pointer to the connected nnInteractiveTool.
   */
  mitk::nnInteractiveTool* GetTool();

  /** \brief Unchecks all interactor buttons except the specified one.
   *
   * \param[in] interactorButton The button to keep checked, or \c nullptr
   *                             to uncheck all.
   */
  void UncheckOtherInteractorButtons(QPushButton* interactorButton);

  /** \brief Checks if nnInteractive is installed and shows the install dialog if not.
   *
   * Creates the virtual environment and installs all required packages.
   *
   * \return \c true if nnInteractive is installed (or was successfully
   *         installed), \c false otherwise.
   */
  bool Install();

private:
  /** \brief Removes the subscriptions that ConnectNewTool() made. Does nothing for \c nullptr. */
  void UnsubscribeFromTool(mitk::nnInteractiveTool* tool);

  /** \brief Reads the "auto-create next label" preference. Not cached. */
  bool IsAutoCreateNextLabelEnabled() const;

  /** \brief Reads the "auto-confirm after single interaction" preference. Not cached. */
  bool IsAutoConfirmEnabled() const;

  /** \brief Reads the "skip naming prompt on auto-create" sub-preference. Not cached.
   *
   * When true, AutoCreateAndSelectNewLabel() bypasses the global "default
   * label naming" and "enforce suggestions" preferences for this flow only.
   */
  bool IsNamingPromptSkippedOnAutoCreate() const;

  /** \brief Reads the "show shortcuts in button labels" preference. Not cached. */
  bool AreShortcutsShownInLabels() const;

  /** \brief Decorates each shortcut-bound widget's text with its key, or
   *         restores the plain base text, based on the current preference.
   *
   * Idempotent: labels are always derived from the cached base text in
   * \c m_ShortcutLabels, never from the widget's current text.
   */
  void ApplyShortcutLabels();

  /** \brief Reacts to preference node changes and refreshes shortcut labels
   *         when the relevant key changes. Other keys are ignored.
   */
  void OnPreferenceChangedEvent(const mitk::IPreferences::ChangeEvent& event);

  /** \brief Creates a new label in the working segmentation and selects it.
   *
   * The new label is placed into the group of the previously-active label.
   * Tracks the new label value and segmentation so it can be removed on
   * tool deactivation if it remains unused.
   *
   * \return \c true if a new label was created, \c false otherwise (a
   *         precondition was not met, or the user canceled the rename
   *         dialog when "Ignore label naming preferences" is off).
   */
  bool AutoCreateAndSelectNewLabel();

  /** \brief Stops tracking the auto-created label without removing it. */
  void InvalidateAutoCreatedLabel();

  /** \brief Callback fired via itk::DeleteEvent when the tracked segmentation
   *         is destroyed. Clears the tracking state so we never dereference a
   *         dangling pointer in the destructor.
   */
  void OnAutoCreatedSegmentationDeleted();

  /** \brief Re-checks the last-active interactor button, if any. */
  void ReEnableLastInteractor();

  /** \brief Enables or disables the interaction buttons based on the running
   *         session's reported capabilities.
   *
   * Applies to both local and remote sessions. A remote server may host a
   * checkpoint that supports a different set of interactions than the local
   * default, so unsupported interactions are disabled in the GUI.
   */
  void ApplyCapabilityGating();

  /** \brief Enables the Undo button only when the running session supports
   *         undo and an interaction is currently undoable.
   *
   * The button is enabled right after a new interaction and disabled again
   * once the session has no further interaction to go back to or the
   * interactions are reset. Cached m_SupportsUndo keeps it disabled on
   * nnInteractive versions without undo.
   */
  void UpdateUndoButtonState();

  /** \brief Rebases the running session on the given label.
   *
   * No-op unless a session is running and the model advertises the mask
   * interaction, and also if the session works on the label already.
   * Otherwise resets the current interactions and preview (so a
   * mask seeded from the previously selected label does not linger when
   * switching labels) and, if the label has content, seeds the session from it.
   * No confirmation: the selection has already changed, so the next Confirm
   * would write into the new label regardless. Shared by the selection-change
   * handler and the session-start path.
   *
   * \param[in] labelValue The working-segmentation label to rebase on.
   */
  void MaybeInitializeWithLabelMask(mitk::MultiLabelSegmentation::LabelValueType labelValue);

  /** \brief Notices changes of the segmentation that the session works on,
   *         like an Undo, while the session runs. */
  void ObserveTargetSegmentation();

  void StopObservingTargetSegmentation();

  /** \brief Checks the session label, once the event loop has handled the
   *         change, see RebaseIfSessionLabelChanged(). */
  void OnTargetSegmentationModified();

  /** \brief Rebases the session on the content of its label if that changed
   *         since the session took it, like by an Undo.
   *
   * The session took the content when it started to work on the label, or
   * wrote it with a confirmation. Otherwise its preview could bring back what
   * the user undid. Waits for a prompt that computes, see BusyStateChanged().
   */
  void RebaseIfSessionLabelChanged();

  /** \brief Records the content of the session label as the one the session
   *         has, see RebaseIfSessionLabelChanged(). */
  void RecordSessionLabelContentTime();

  /** \brief Refreshes the Confirm button to reflect the active target label.
   *
   * While a session runs, shows the label the next Confirm writes into as
   * `Confirm "<name>"` with a color swatch matching the label; otherwise shows
   * the plain base text. Appends the keyboard-shortcut suffix per the
   * "show shortcuts in labels" preference. Called on session start/end,
   * active-label changes, after auto-create-next-label, and on the
   * shortcut-preference change.
   */
  void UpdateConfirmButtonLabel();

  /** \brief Updates the Initialize button label to reflect the current state:
   *         "Uninitialize" while a session is running, otherwise the action the
   *         next click performs for the configured inference mode ("Initialize"
   *         for local, "Initialize (remote server)" for remote). Reads the
   *         preference fresh; called on init, on session start/end, and whenever
   *         the inference-mode preference changes.
   */
  void UpdateInitializeButtonText();

  /** \brief Unchecks the Initialize button without re-triggering
   *         OnInitializeButtonToggled.
   *
   * Used on the paths that abort an initialize (unsupported platform, install
   * declined, session start failed) so the toggle does not stay stuck in the
   * checked state.
   */
  void UncheckInitializeButton();

  /** \brief Once per run, offers to switch to a newer recommended model checkpoint.
   *
   * No-op unless local inference is available and the configured model source is
   * the managed (Hugging Face) source in local mode. Compares the model in use
   * against the library's recommended default (see
   * mitk::nnInteractive::CheckModelUpdate()) and, when they differ, offers the
   * switch. The answer goes into the \c nnInteractive/modelCheckpoint
   * preference: the recommended model, or the one in use.
   *
   * \param[in] localAvailable Whether local inference is available (full install).
   */
  void MaybePromptModelSwitch(bool localAvailable);

  struct ShortcutLabel
  {
    QPushButton* button;
    Qt::Key key;
    QString baseText;
  };

  std::unique_ptr<Ui::QmitknnInteractiveToolGUI> m_Ui;
  QWidget* m_Panel = nullptr;
  QButtonGroup* m_PromptTypeButtonGroup;
  PromptType m_PromptType;
  std::unordered_map<InteractionType, QPushButton*> m_InteractorButtons;

  // Active while an interactor button is checked, so a revocation only switches
  // off the prompt and keeps the session.
  mitk::ExclusiveInteraction::Claim m_ExclusiveInteractionClaim;

  std::optional<mitk::MultiLabelSegmentation::LabelValueType> m_AutoCreatedLabelValue;
  std::optional<mitk::MultiLabelSegmentation::LabelValueType> m_PreviousActiveLabelValue;
  mitk::WeakPointer<mitk::MultiLabelSegmentation> m_AutoCreatedLabelSegmentation;
  QAbstractButton* m_LastInteractorButton = nullptr;
  bool m_AutoConfirmInProgress = false;

  // Set while AutoCreateAndSelectNewLabel() drives the inspector's selection.
  // The inspector emits CurrentSelectionChanged synchronously, which would
  // otherwise re-enter OnActiveLabelChanged and reset/re-seed the session
  // mid-confirm. The slot honours this guard and stays a no-op.
  bool m_SuppressActiveLabelChanged = false;

  // The label the running session works on. The inspector reports the
  // selection again after changes of its labels, like a rename through the
  // REST API, which must not discard the prompts for that label.
  std::optional<mitk::MultiLabelSegmentation::LabelValueType> m_SessionLabelValue;

  // The modification time of the group image of m_SessionLabelValue when the
  // session last took or wrote its content. The time covers the whole group.
  itk::ModifiedTimeType m_SessionLabelContentTime = 0;

  mitk::WeakPointer<mitk::MultiLabelSegmentation> m_ObservedSegmentation;
  unsigned long m_SegmentationModifiedTag = 0;
  bool m_SessionLabelCheckPending = false;

  // Set while the Confirm button of this GUI confirms, as opposed to other
  // callers like the REST API.
  bool m_ConfirmingFromPanel = false;

  // Whether the running session reports undo support (nnInteractive >= 2.3.3).
  // Cached at session start (ApplyCapabilityGating) and used to gate the Undo
  // button; older versions report no support and the button stays disabled.
  bool m_SupportsUndo = false;

  // A label selected while a prompt computed. The session is rebased on it
  // once the prompt has ended.
  std::optional<mitk::MultiLabelSegmentation::LabelValueType> m_PendingActiveLabel;

  // Set when a lost session is being torn down so a second SessionLostEvent
  // cannot queue a duplicate teardown/dialog. Cleared in OnSessionEnded once
  // teardown completes.
  bool m_SessionLossHandled = false;

  // Set when a change of a session-defining setting aborted a start, which
  // then ends without an error message.
  bool m_StartAbortedBySettings = false;

  mitk::IPreferences* m_Preferences = nullptr;
  std::vector<ShortcutLabel> m_ShortcutLabels;
  QString m_PromptTypeBaseTitle;
  QString m_PreviewLabelBaseText;
};

#endif
