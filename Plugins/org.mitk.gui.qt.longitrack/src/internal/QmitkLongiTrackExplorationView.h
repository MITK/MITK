/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackExplorationView_h
#define QmitkLongiTrackExplorationView_h

#include <QmitkAbstractView.h>

#include <berryIPartListener.h>
#include <berryISaveablePart.h>
#include <berryIWorkbenchListener.h>

#include <mitkLongiTrackExploration.h>

class QButtonGroup;
class QComboBox;
class QLabel;
class QmitkButtonOverlayWidget;
class QmitkLongiTrackActiveCase;
class QmitkPlotWidget;
class QStackedWidget;
class QTableWidget;
class QwtPlotPicker;

/** \brief Every timepoint of the active case and its lesions together: a lesion-by-timepoint table and a volume chart.
 *
 * The view works on the plugin's active case, which the tracking view
 * chooses, and shows it in the LongiTrack exploration display, one cell per
 * timepoint, which it opens on demand. Selecting a lesion, in the table or
 * on its curve, focuses it for both views and jumps every cell to it.
 */
class QmitkLongiTrackExplorationView : public QmitkAbstractView, public berry::IPartListener, public berry::IWorkbenchListener,
  public berry::ISaveablePart
{
  Q_OBJECT

public:
  static const std::string VIEW_ID;
  static const QString EDITOR_ID;

  QmitkLongiTrackExplorationView();
  ~QmitkLongiTrackExplorationView() override;

  void CreateQtPartControl(QWidget* parent) override;
  void SetFocus() override;

  berry::IPartListener::Events::Types GetPartEventTypes() const override;
  void PartOpened(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartClosed(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartVisible(const berry::IWorkbenchPartReference::Pointer& partRef) override;
  void PartHidden(const berry::IWorkbenchPartReference::Pointer& partRef) override;

  /** \brief Whether closing this view, the last LongiTrack view, would close a case with unsaved changes. */
  bool IsDirty() const override;

  /** \brief Asks as the LongiTrack view does before another case becomes active; a yes closes the view and the case. */
  CloseAnswer PromptToSaveOnClose() override;

  /** \brief Asks to save the case, unless the LongiTrack view is open, which asks then. */
  bool PreShutdown(berry::IWorkbench* workbench, bool forced) override;

  /** \brief Opens the exploration display, or brings it to the front, if a case is active.
   *
   *  Opening it can run queued calls, among them a refresh, which rebuilds the rows and the plotted points. */
  void ShowExplorationDisplay();

private:
  /** One lesion's point on the chart, where a click can find it. */
  struct PlottedPoint
  {
    mitk::LongiTrack::LesionUID Lesion;
    double X = 0.0;
    double Y = 0.0;
  };

  void OnCaseChanged();
  void Refresh();
  void RefreshTable();
  void RefreshChart();
  void OnRowSelected();
  void OnPlotClicked(const QPointF& position);
  /** \brief By value: callers pass a lesion out of the rows or the plotted points, which ShowExplorationDisplay() can
   *  rebuild. */
  void Focus(mitk::LongiTrack::LesionUID lesion);
  void RefreshDisplayOverlay();

  QmitkLongiTrackActiveCase* m_ActiveCase;
  QWidget* m_Parent = nullptr;
  bool m_Refreshing = false;
  std::vector<QMetaObject::Connection> m_CaseConnections;
  std::vector<mitk::LongiTrack::ExplorationRow> m_Rows;
  std::vector<PlottedPoint> m_PlottedPoints;

  QLabel* m_CaseName = nullptr;
  QButtonGroup* m_PageButtons = nullptr;
  QStackedWidget* m_Pages = nullptr;
  QTableWidget* m_Table = nullptr;
  QComboBox* m_Axis = nullptr;
  QmitkPlotWidget* m_Plot = nullptr;
  QwtPlotPicker* m_Picker = nullptr;

  QmitkButtonOverlayWidget* m_DisplayOverlay = nullptr;

  /** The exploration display is open and not hidden behind another editor. */
  bool m_DisplayShown = false;
};

#endif
