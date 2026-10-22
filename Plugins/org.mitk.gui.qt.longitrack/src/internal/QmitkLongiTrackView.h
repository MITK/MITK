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

#include <mitkLongiTrackPairOverview.h>

#include <map>
#include <memory>
#include <optional>

class QComboBox;
class QLabel;
class QListWidget;
class QMenu;
class QmitkButtonOverlayWidget;
class QmitkInfoCard;
class QmitkLongiTrackActiveCase;
class QmitkLongiTrackDecisionPlates;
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
class QmitkLongiTrackView : public QmitkAbstractView, public berry::IPartListener, public berry::IWorkbenchListener
{
  Q_OBJECT

public:
  static const std::string VIEW_ID;
  static const QString EDITOR_ID;

  QmitkLongiTrackView();
  ~QmitkLongiTrackView() override;

  void CreateQtPartControl(QWidget* parent) override;
  void SetFocus() override;

  Events::Types GetPartEventTypes() const override;
  void PartOpened(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartClosed(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartVisible(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartHidden(const berry::IWorkbenchPartReference::Pointer& partRef) override;

  /** \brief Offers to save the active case, and keeps the application open on Cancel. */
  bool PreShutdown(berry::IWorkbench* workbench, bool forced) override;

  /** \brief Opens the tracking display, or brings it to the front, if a case is active. */
  void ShowTrackingDisplay();

protected:
  void NodeAdded(const mitk::DataNode* node) override;
  void NodeRemoved(const mitk::DataNode* node) override;

private:
  QWidget* CreateCaseGroup();
  QWidget* CreateBackendGroup();
  QWidget* CreatePairGroup();
  QWidget* CreatePhaseGroup();
  QWidget* CreateLesionGroup();
  void CreateShortcuts();

  void OnCaseChanged();
  void Refresh();
  void RefreshCases();
  void RefreshTimepoints();
  void RefreshBackend();
  void RefreshPair();
  void RefreshPhase();
  void RefreshLesions();
  void RefreshActions();
  void ShowTaskListOverlay(bool show);
  void RefreshDisplayOverlay();
  void OnTrackingDisplayChanged();

  /** \brief Shows the focused lesion's verification options beside its point in the tracking display, or removes them. */
  void RefreshDecisionPlate();

  /** \brief Jumps the column of the timepoint back to the focused lesion's point. */
  void ReturnToDecisionPoint(std::size_t timepoint);

  void OnCaseSelected(int index);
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

  /** \brief Closes the active case and removes the nodes that exist for it alone. */
  void DiscardCase();
  void OnMoveTimepoint(int delta);
  void OnAppendTimepoint();

  /** \brief Connects the backend. Quietly, a failure shows in the backend's status line only. */
  void Connect(bool quietly);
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
   *  both. A verification action that succeeds moves the focus on to the next lesion to verify. */
  void OnAction(mitk::LongiTrack::LesionAction action, std::optional<std::size_t> timepoint = std::nullopt);

  /** \brief The timepoints the action applies to for the focused lesion; empty while the action is not possible. */
  std::vector<std::size_t> GetActionTimepoints(mitk::LongiTrack::LesionAction action) const;
  void FillActionMenu(QMenu* menu, const std::vector<mitk::LongiTrack::LesionAction>& actions);

  /** \brief Focuses the first lesion with verification work, or the next one after the focused lesion. */
  void FocusVerificationWork(bool next);
  void LeavePromptMode();

  void Correct(const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint);
  void CloseTaskListView();

  /** \brief Runs a case action, telling the user if it was refused; true if it was done. */
  template <class TAction>
  bool Run(TAction action);

  bool Confirm(const QString& question);
  QString LesionName(const mitk::LongiTrack::LesionUID& lesion) const;

  QmitkLongiTrackActiveCase* m_ActiveCase;
  QWidget* m_Parent = nullptr;
  bool m_Refreshing = false;
  std::vector<mitk::DataNode*> m_CaseNodes;
  std::vector<mitk::LongiTrack::LesionRow> m_Rows;
  std::vector<QMetaObject::Connection> m_CaseConnections;

  QmitkButtonOverlayWidget* m_TaskListOverlay = nullptr;
  QmitkButtonOverlayWidget* m_DisplayOverlay = nullptr;

  /** The plates of the open tracking display; none while it is closed. */
  std::unique_ptr<QmitkLongiTrackDecisionPlates> m_DecisionPlates;

  /** The tracking display is open and not hidden behind another editor. */
  bool m_DisplayShown = false;

  QComboBox* m_CaseCombo = nullptr;
  QmitkInfoCard* m_WorkingDirectoryPlate = nullptr;
  QPushButton* m_ChooseDirectoryButton = nullptr;
  QLabel* m_WorkingDirectoryLabel = nullptr;
  QPushButton* m_SaveCaseButton = nullptr;
  QListWidget* m_Timepoints = nullptr;
  QPushButton* m_TimepointUp = nullptr;
  QPushButton* m_TimepointDown = nullptr;
  QPushButton* m_AppendTimepoint = nullptr;

  QLabel* m_BackendStatus = nullptr;
  QPushButton* m_ConnectButton = nullptr;
  QmitkInfoCard* m_MockPlate = nullptr;
  QString m_ConnectError;
  QComboBox* m_Quality = nullptr;
  QWidget* m_ActivityRow = nullptr;
  QLabel* m_ProgressMessage = nullptr;
  QPushButton* m_CancelButton = nullptr;

  QWidget* m_PairGroup = nullptr;
  QToolButton* m_PreviousPair = nullptr;
  QToolButton* m_NextPair = nullptr;
  QComboBox* m_PairCombo = nullptr;
  QLabel* m_PairProgress = nullptr;

  QLabel* m_PhaseSteps = nullptr;
  QmitkInfoCard* m_NotConnectedPlate = nullptr;
  QPushButton* m_PhaseConnectButton = nullptr;
  QPushButton* m_PromptMode = nullptr;
  QPushButton* m_Propagate = nullptr;
  QPushButton* m_Segment = nullptr;

  QTableWidget* m_LesionTable = nullptr;
  std::map<mitk::LongiTrack::LesionAction, QPushButton*> m_ActionButtons;
  QToolButton* m_MoreButton = nullptr;
  QLabel* m_Hint = nullptr;

  QShortcut* m_EscapeShortcut = nullptr;
};

#endif
