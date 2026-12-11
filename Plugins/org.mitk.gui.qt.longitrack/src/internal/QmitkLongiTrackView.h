/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackView_h
#define QmitkLongiTrackView_h

#include <QmitkAbstractView.h>

#include <berryIPartListener.h>
#include <berryIWorkbenchListener.h>

#include <QmitkAbstractNodeSelectionWidget.h>
#include <QmitkLongiTrackDecisionPlates.h>

#include <mitkLongiTrackClient.h>
#include <mitkLongiTrackPairOverview.h>
#include <mitkProgressTask.h>

#include <QColor>

#include <map>
#include <memory>
#include <optional>

class QComboBox;
class QLabel;
class QMenu;
class QmitkButtonOverlayWidget;
class QmitkInfoCard;
class QmitkLongiTrackActiveCase;
class QmitkSingleNodeSelectionWidget;
class QProgressBar;
class QPushButton;
class QShortcut;
class QTableWidget;
class QToolButton;

/** \brief Tracks a patient's lesions pair by pair: prompt, propagate, verify, segment, review.
 *
 * The view works on the plugin's active case and shows its active pair in
 * the LongiTrack tracking display, which it opens on demand. Everything it
 * shows about lesions comes from the case; the view only renders it.
 */
class QmitkLongiTrackView : public QmitkAbstractView, public berry::IPartListener, public berry::IWorkbenchListener,
  public berry::ISaveablePart
{
  Q_OBJECT

public:
  static const std::string VIEW_ID;
  static const QString EDITOR_ID;

  QmitkLongiTrackView();
  ~QmitkLongiTrackView() override;

  void CreateQtPartControl(QWidget* parent) override;
  void SetFocus() override;

  berry::IPartListener::Events::Types GetPartEventTypes() const override;
  void PartOpened(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartClosed(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartVisible(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartHidden(const berry::IWorkbenchPartReference::Pointer& partRef) override;

  /** \brief Offers to save the active case, and keeps the application open on Cancel. */
  bool PreShutdown(berry::IWorkbench* workbench, bool forced) override;

  /** \brief Opens the tracking display, or brings it to the front, if a case is active.
   *
   *  Opening it can run queued calls, among them the close of the case, which destroys the session, the case and the
   *  point sets, and a refresh, which rebuilds the lesion rows. Callers hold what they use afterwards in a QPointer or
   *  by value. */
  void ShowTrackingDisplay();

private:
  /** \brief Applies the backend settings, once for all keys a preference page writes. */
  void OnPreferencesChanged(const mitk::IPreferences* preferences) override;

  QWidget* CreateCaseGroup();
  QWidget* CreateBackendGroup();
  QWidget* CreatePairGroup();
  QWidget* CreateLesionGroup();
  void CreateShortcuts();

  void OnCaseChanged();
  void Refresh();

  /** \brief Shows the active case in the case selector. */
  void RefreshCases();

  void RefreshCaseProfile();
  void RefreshBackend();

  /** \brief Shows the message on one line in the activity row, elided to the label's width at that moment and at
   *  least 200 px; the tooltip has it in full. */
  void ShowProgressMessage(const QString& message);

  void RefreshPair();

  /** \brief Prompt mode, Propagate and Segment: their counts, why they are disabled, and which one is next. */
  void RefreshPairSteps();
  void RefreshLesions();
  void RefreshActions();

  /** \brief Paints the glyph icons of the decision and step buttons again when the theme's text colour changed. */
  void RefreshGlyphIcons();
  void ShowTaskListOverlay(bool show);
  void RefreshDisplayOverlay();
  void OnTrackingDisplayChanged();

  /** \brief Shows the focused lesion's verification options beside its point in the tracking display, or removes them. */
  void RefreshDecisionPlate();

  /** \brief Jumps the column of the timepoint back to the focused lesion's point. */
  void ReturnToDecisionPoint(std::size_t timepoint);

  void OnCaseSelectionChanged(QmitkAbstractNodeSelectionWidget::NodeList nodes);

  /** \brief Makes the case of the task-list node active, or closes the active case for none, after asking to save. */
  void SelectCase(mitk::DataNode* node);
  void OnNewCase();
  void OnOpenCase();
  void RefreshSaveState();

  /** \brief The working directory dialog; true once the case is written there. */
  bool ChooseWorkingDirectory();

  /** \brief Saves the active case, asking for a working directory first if it has none. */
  bool SaveCase();

  /** \brief Asks to save unsaved changes of the active case; false if the user cancels.
   *
   * Discard closes the case and, unless the application is shutting down,
   * removes it from the data storage, see mitk::LongiTrack::Case::GetOwnNodes().
   */
  bool ConfirmLeavingCase(const QString& title, bool removeOnDiscard = true);

  /** \brief Whether closing this view, the last LongiTrack view, would close a case with unsaved changes. */
  bool IsDirty() const override;

  /** \brief Asks as before another case becomes active; a yes closes the view and with it the case. */
  CloseAnswer PromptToSaveOnClose() override;
  void OnShowTimepoints();
  void OnMoveTimepoint(std::size_t timepoint, int delta);
  void OnAppendTimepoint(QWidget* dialogParent);

  /** \brief Connects the backend in the background. Quietly, a failure shows in the backend's status line only. */
  void Connect(bool quietly);

  /** \brief Checks the client's environment off the UI thread; the plate shows the outcome. */
  void CheckClient();
  void OnClientButtonClicked();

  void OnQualitySelected(int index);
  void OnOpenSettings();
  void OnPairSelected(int index);
  void OnPromptModeToggled(bool checked);
  void OnPropagate();
  void OnSegmentAccepted();
  void OnLesionSelected();
  void OnFocusStep(int delta, bool openWorkOnly);
  void OnTableContextMenu(const QPoint& position);

  /** \brief Runs the action on the focused lesion, on the given timepoint or on one the user picks if it applies to
   *  both. A verification action that succeeds moves the focus on to the next lesion to verify, an accepted mask on
   *  to the next mask to review. Accept accepts the mask once no point waits for it. */
  void OnAction(mitk::LongiTrack::LesionAction action, std::optional<std::size_t> timepoint = std::nullopt);

  /** \brief The timepoints the action applies to for the focused lesion; empty while the action is not possible. */
  std::vector<std::size_t> GetActionTimepoints(mitk::LongiTrack::LesionAction action) const;
  void FillActionMenu(QMenu* menu, const std::vector<mitk::LongiTrack::LesionAction>& actions);

  /** \brief Focuses the first lesion with the work, or the next one after the focused lesion. */
  void FocusWork(bool next, bool (*hasWork)(const mitk::LongiTrack::LesionRow&));
  void LeavePromptMode();

  /** \brief The plate's decision on the focused lesion's mask: the first one to review, or the one being corrected. */
  std::optional<QmitkLongiTrackDecisionPlates::Decision> GetMaskDecision() const;

  /** \brief Puts the window's notice line under the decision's note, as the plate stands where the notice would. */
  void AppendNoticeLine(QmitkLongiTrackDecisionPlates::Decision& decision) const;

  /** \brief "12.34 ml (+5.2% since TP1)", or the state of the computation. */
  QString GetVolumeLine(const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint) const;

  /** \brief Hands the mask to the Segmentation view and keeps the plate on it until it is accepted or segmented
   *  again, or the focus or the pair changes. */
  void Correct(const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint);

  /** For a Correct entry: where a mask that another pair owns is corrected, e.g. ", in TP1 -> TP2"; empty for a mask
   *  of the current pair. */
  QString CorrectedElsewhere(std::size_t timepoint) const;

  /** \brief Selects the focused lesion's label in the Segmentation view while that works on one of the case's
   *  segmentations. */
  void SelectFocusInSegmentationView();

  /** \brief Deactivates the Segmentation view's tool if it works on the segmentation of one of the timepoints. */
  void DeactivateSegmentationTool(const std::vector<std::size_t>& timepoints);

  /** Under a step's button: the lesions it would work on, the decisions waiting after it, and a check once both are
   *  done. */
  struct StepStatus
  {
    QWidget* Row = nullptr;
    QLabel* Work = nullptr;
    QLabel* DecisionGlyph = nullptr;
    QLabel* Decisions = nullptr;
    QLabel* Done = nullptr;
  };

  static StepStatus CreateStepStatus(QWidget* parent);
  static void ShowStepStatus(const StepStatus& status, std::size_t work, std::size_t decisions, bool done,
    const QString& workToolTip, const QString& decisionsToolTip, const QString& doneToolTip);
  void CloseTaskListView();

  /** \brief Runs a case action, telling the user if it was refused; true if it was done. */
  template <class TAction>
  bool Run(TAction action);

  /** \brief Asks a yes/no question in a modal box. The case can close while it is open; see ShowTrackingDisplay(). */
  bool Confirm(const QString& question);
  QString LesionName(const mitk::LongiTrack::LesionUID& lesion) const;

  QmitkLongiTrackActiveCase* m_ActiveCase;
  QWidget* m_Parent = nullptr;
  bool m_Refreshing = false;
  std::vector<mitk::LongiTrack::LesionRow> m_Rows;
  std::vector<QMetaObject::Connection> m_CaseConnections;

  QmitkButtonOverlayWidget* m_TaskListOverlay = nullptr;
  QmitkButtonOverlayWidget* m_DisplayOverlay = nullptr;

  /** The plates of the open tracking display; none while it is closed. */
  std::unique_ptr<QmitkLongiTrackDecisionPlates> m_DecisionPlates;

  /** The tracking display is open and not hidden behind another editor. */
  bool m_DisplayShown = false;

  /** A mask the user corrects in the Segmentation view. */
  struct Correction
  {
    mitk::LongiTrack::LesionUID Lesion;
    std::size_t Timepoint = 0;

    /** The pair the user asked for the correction in, when another pair owns the mask; the display returns to it
     *  once the mask is accepted. */
    std::optional<std::size_t> ReturnPair = std::nullopt;
  };

  std::optional<Correction> m_Correction;

  QmitkSingleNodeSelectionWidget* m_CaseSelector = nullptr;
  QToolButton* m_NewCaseButton = nullptr;
  QToolButton* m_OpenCaseButton = nullptr;
  QLabel* m_CaseProfile = nullptr;
  QPushButton* m_TimepointsButton = nullptr;
  QmitkInfoCard* m_WorkingDirectoryPlate = nullptr;
  QPushButton* m_ChooseDirectoryButton = nullptr;
  QLabel* m_WorkingDirectoryLabel = nullptr;
  QPushButton* m_SaveCaseButton = nullptr;

  QLabel* m_BackendStatus = nullptr;
  QPushButton* m_ConnectButton = nullptr;
  QmitkInfoCard* m_MockPlate = nullptr;
  QmitkInfoCard* m_ClientPlate = nullptr;
  QPushButton* m_ClientButton = nullptr;
  QString m_ConnectError;

  /** The running connect is the user's, who learns of a failure in a message box. */
  bool m_ConnectRequested = false;

  bool m_PreferencesQueued = false;

  /** The outcome of the latest check of the client's environment; none before it ends. */
  std::optional<mitk::LongiTrack::ClientStatus> m_ClientStatus;

  /** Exists while a check runs; ends with the view, whose context drops the check's result. */
  std::optional<mitk::ProgressTask> m_ClientCheck;
  bool m_ClientRecheck = false;
  QComboBox* m_Quality = nullptr;
  QWidget* m_ActivityRow = nullptr;
  QLabel* m_ProgressMessage = nullptr;
  QPushButton* m_CancelButton = nullptr;

  QWidget* m_PairGroup = nullptr;
  QToolButton* m_PreviousPair = nullptr;
  QToolButton* m_NextPair = nullptr;
  QComboBox* m_PairCombo = nullptr;
  QWidget* m_OtherPairsRow = nullptr;
  QLabel* m_OtherPairsLabel = nullptr;
  QPushButton* m_EarliestPairButton = nullptr;
  std::size_t m_EarliestOpenPair = 0;

  QmitkInfoCard* m_NotConnectedPlate = nullptr;
  QPushButton* m_PromptMode = nullptr;
  QPushButton* m_Propagate = nullptr;
  QPushButton* m_Segment = nullptr;
  StepStatus m_PropagateStatus;
  StepStatus m_SegmentStatus;

  QTableWidget* m_LesionTable = nullptr;
  std::map<mitk::LongiTrack::LesionAction, QPushButton*> m_ActionButtons;
  QToolButton* m_MoreButton = nullptr;
  QLabel* m_Hint = nullptr;

  /** The colour the buttons' glyph icons are painted in. */
  QColor m_GlyphInk;

  QShortcut* m_EscapeShortcut = nullptr;
};

#endif
