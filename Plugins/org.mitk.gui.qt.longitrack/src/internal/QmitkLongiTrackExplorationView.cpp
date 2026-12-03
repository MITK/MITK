/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackExplorationView.h"

#include "QmitkLongiTrackActiveCase.h"
#include "QmitkLongiTrackDisplays.h"
#include "QmitkLongiTrackView.h"
#include "QmitkLongiTrackViewIcons.h"
#include "QmitkLongiTrackViewSwitch.h"
#include "mitkPluginActivator.h"

#include <QmitkButtonOverlayWidget.h>
#include <QmitkPlotWidget.h>

#include <berryIWorkbenchPage.h>
#include <berryPlatformUI.h>

#include <qwt_date.h>
#include <qwt_date_scale_draw.h>
#include <qwt_date_scale_engine.h>
#include <qwt_legend.h>
#include <qwt_picker_machine.h>
#include <qwt_plot.h>
#include <qwt_plot_curve.h>
#include <qwt_plot_picker.h>
#include <qwt_scale_draw.h>
#include <qwt_scale_engine.h>
#include <qwt_symbol.h>

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <limits>

const std::string QmitkLongiTrackExplorationView::VIEW_ID = "org.mitk.views.longitrack.exploration";
const QString QmitkLongiTrackExplorationView::EDITOR_ID = "org.mitk.editors.longitrack.exploration";

namespace
{
  using mitk::LongiTrack::ExplorationCell;

  QString WorkText(ExplorationCell::OpenWork work)
  {
    switch (work)
    {
      case ExplorationCell::OpenWork::Proposed:
        return QObject::tr("open: proposed");
      case ExplorationCell::OpenWork::NoProposal:
        return QObject::tr("open: no proposal");
      case ExplorationCell::OpenWork::NotSegmented:
        return QObject::tr("open: not segmented");
      case ExplorationCell::OpenWork::Stale:
        return QObject::tr("open: stale");
      default:
        return QObject::tr("open: not propagated");
    }
  }

  QTableWidgetItem* CellItem(const ExplorationCell& cell)
  {
    using Kind = ExplorationCell::Kind;
    auto* item = new QTableWidgetItem;
    item->setTextAlignment(Qt::AlignCenter);

    switch (cell.State)
    {
      case Kind::Volume:
      {
        auto text = QString::number(cell.Milliliters, 'f', 2);
        if (cell.PercentFromPrevious.has_value())
          text += "\n" + QString::asprintf("%+.1f %%", *cell.PercentFromPrevious);
        item->setText(text);

        if (cell.Unreviewed)
        {
          item->setForeground(QApplication::palette().color(QPalette::Disabled, QPalette::Text));
          item->setToolTip(QObject::tr("Mask not reviewed yet"));
        }
        break;
      }
      case Kind::Absent:
        item->setText("0");
        item->setToolTip(QObject::tr("Absent"));
        break;
      case Kind::NotAssessable:
        item->setText("n/a");
        item->setToolTip(QObject::tr("Not assessable"));
        break;
      case Kind::Blank:
        item->setBackground(QColor(128, 128, 128, 60));
        break;
      case Kind::Open:
        item->setText(WorkText(cell.Work));
        item->setBackground(QColor(255, 191, 0, 90));
        break;
    }

    return item;
  }

  QColor ColorOf(const mitk::Color& color)
  {
    return QColor::fromRgbF(color.GetRed(), color.GetGreen(), color.GetBlue());
  }

  QwtPlotCurve* AddCurve(QwtPlot* plot, const QVector<double>& x, const QVector<double>& y, const QPen& pen, bool filled, const QString& title)
  {
    auto* curve = new QwtPlotCurve(title);
    curve->setPen(pen);
    curve->setSymbol(new QwtSymbol(QwtSymbol::Ellipse, filled ? QBrush(pen.color()) : QBrush(Qt::NoBrush), QPen(pen.color(), 1.5), QSize(8, 8)));
    curve->setSamples(x, y);
    curve->setItemAttribute(QwtPlotItem::Legend, !title.isEmpty());
    curve->setRenderHint(QwtPlotItem::RenderAntialiased, true);
    curve->attach(plot);
    return curve;
  }
}

QmitkLongiTrackExplorationView::QmitkLongiTrackExplorationView()
  : m_ActiveCase(mitk::PluginActivator::GetActiveCase())
{
  berry::PlatformUI::GetWorkbench()->AddWorkbenchListener(this);
  m_ActiveCase->AttachView();
}

QmitkLongiTrackExplorationView::~QmitkLongiTrackExplorationView()
{
  berry::PlatformUI::GetWorkbench()->RemoveWorkbenchListener(this);

  if (nullptr != m_Parent)
    this->GetSite()->GetPage()->RemovePartListener(this);

  for (const auto& connection : m_CaseConnections)
    QObject::disconnect(connection);

  // Through the activator: GetActiveCase() is null once the application quits.
  if (auto* activeCase = mitk::PluginActivator::GetActiveCase(); nullptr != activeCase)
  {
    // Detaching the last view closes the case, whose signals must not reach this view any more.
    QObject::disconnect(activeCase, nullptr, this, nullptr);
    activeCase->DetachView();
  }
}

bool QmitkLongiTrackExplorationView::IsDirty() const
{
  return m_ActiveCase->IsLeftUnsavedByTheLastView();
}

berry::ISaveablePart::CloseAnswer QmitkLongiTrackExplorationView::PromptToSaveOnClose()
{
  return m_ActiveCase->ConfirmClosingTheLastView(m_Parent) ? CloseAnswer::Discard : CloseAnswer::Cancel;
}

bool QmitkLongiTrackExplorationView::PreShutdown(berry::IWorkbench*, bool)
{
  // The LongiTrack view asks when it is open, so that the user is asked once.
  if (m_ActiveCase->GetNumberOfViews() > 1)
    return true;

  return m_ActiveCase->ConfirmLeavingCase(m_Parent, tr("Application shutdown"), false);
}

void QmitkLongiTrackExplorationView::CreateQtPartControl(QWidget* parent)
{
  m_Parent = parent;
  auto* layout = new QVBoxLayout(parent);

  auto* viewSwitch = new QmitkLongiTrackViewSwitch(QmitkLongiTrackViewSwitch::View::Exploration, parent);
  connect(viewSwitch, &QmitkLongiTrackViewSwitch::OtherViewRequested, this, [this]()
    {
      const auto view = this->GetSite()->GetPage()->ShowView(QString::fromStdString(QmitkLongiTrackView::VIEW_ID));
      if (auto* tracking = dynamic_cast<QmitkLongiTrackView*>(view.GetPointer()); nullptr != tracking)
        tracking->ShowTrackingDisplay();
    });
  layout->addWidget(viewSwitch, 0, Qt::AlignRight);

  auto* header = new QHBoxLayout;
  m_CaseName = new QLabel(parent);
  auto font = m_CaseName->font();
  font.setBold(true);
  m_CaseName->setFont(font);

  auto* tableButton = new QToolButton(parent);
  tableButton->setText(tr("Table"));
  tableButton->setCheckable(true);
  tableButton->setChecked(true);
  auto* chartButton = new QToolButton(parent);
  chartButton->setText(tr("Chart"));
  chartButton->setCheckable(true);
  m_PageButtons = new QButtonGroup(parent);
  m_PageButtons->addButton(tableButton, 0);
  m_PageButtons->addButton(chartButton, 1);

  header->addWidget(m_CaseName, 1);
  header->addWidget(tableButton);
  header->addWidget(chartButton);
  layout->addLayout(header);

  m_Pages = new QStackedWidget(parent);

  m_Table = new QTableWidget(parent);
  m_Table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_Table->setSelectionMode(QAbstractItemView::SingleSelection);
  m_Table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_Table->verticalHeader()->setVisible(false);
  connect(m_Table, &QTableWidget::itemSelectionChanged, this, &QmitkLongiTrackExplorationView::OnRowSelected);
  m_Pages->addWidget(m_Table);

  auto* chartPage = new QWidget(parent);
  auto* chartLayout = new QVBoxLayout(chartPage);
  chartLayout->setContentsMargins(0, 0, 0, 0);
  auto* axisRow = new QHBoxLayout;
  axisRow->addWidget(new QLabel(tr("Axis"), chartPage));
  m_Axis = new QComboBox(chartPage);
  m_Axis->addItem(tr("Volume (ml)"));
  m_Axis->addItem(tr("% since first"));
  connect(m_Axis, qOverload<int>(&QComboBox::activated), this, &QmitkLongiTrackExplorationView::RefreshChart);
  axisRow->addWidget(m_Axis, 1);
  chartLayout->addLayout(axisRow);

  m_Plot = new QmitkPlotWidget(chartPage);
  m_Plot->GetPlot()->insertLegend(new QwtLegend, QwtPlot::RightLegend);
  m_Picker = new QwtPlotPicker(m_Plot->GetPlot()->canvas());
  m_Picker->setStateMachine(new QwtPickerClickPointMachine);
  connect(m_Picker, qOverload<const QPointF&>(&QwtPlotPicker::selected), this, &QmitkLongiTrackExplorationView::OnPlotClicked);
  chartLayout->addWidget(m_Plot, 1);
  m_Pages->addWidget(chartPage);

  connect(m_PageButtons, &QButtonGroup::idClicked, m_Pages, &QStackedWidget::setCurrentIndex);

  // The overlay needs a parent of its own: QStackedWidget would treat it as a page.
  auto* pagesArea = new QWidget(parent);
  auto* pagesLayout = new QVBoxLayout(pagesArea);
  pagesLayout->setContentsMargins(0, 0, 0, 0);
  pagesLayout->addWidget(m_Pages);
  layout->addWidget(pagesArea, 1);

  // Selecting a lesion jumps the exploration display; without it, the table
  // and the chart would act on what nobody sees. The view switch and the
  // header stay usable.
  m_DisplayOverlay = new QmitkButtonOverlayWidget(pagesArea);
  m_DisplayOverlay->SetButtonIcon(QmitkLongiTrackViewIcons::Get(VIEW_ID));
  m_DisplayOverlay->setOpacity(200);
  m_DisplayOverlay->setVisible(false);
  connect(m_DisplayOverlay, &QmitkButtonOverlayWidget::Clicked, this, &QmitkLongiTrackExplorationView::ShowExplorationDisplay);

  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::CaseChanged, this, &QmitkLongiTrackExplorationView::OnCaseChanged);
  // Queued: focus changes arrive while the table is still inside the selection signal that caused them.
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::FocusChanged, this, &QmitkLongiTrackExplorationView::Refresh, Qt::QueuedConnection);
  connect(m_ActiveCase, &QmitkLongiTrackActiveCase::ExplorationDisplayChanged, this, &QmitkLongiTrackExplorationView::RefreshDisplayOverlay);

  const auto page = this->GetSite()->GetPage();
  page->AddPartListener(this);
  m_ActiveCase->SetExplorationDisplay(QmitkLongiTrackDisplays::Find(page.GetPointer(), EDITOR_ID));
  m_DisplayShown = QmitkLongiTrackDisplays::IsShown(page.GetPointer(), EDITOR_ID);

  this->OnCaseChanged();
}

void QmitkLongiTrackExplorationView::SetFocus()
{
  m_Table->setFocus();
}

berry::IPartListener::Events::Types QmitkLongiTrackExplorationView::GetPartEventTypes() const
{
  using PartEvents = berry::IPartListener::Events;
  return PartEvents::OPENED | PartEvents::CLOSED | PartEvents::VISIBLE | PartEvents::HIDDEN;
}

void QmitkLongiTrackExplorationView::PartOpened(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
    m_ActiveCase->SetExplorationDisplay(QmitkLongiTrackDisplays::Find(this->GetSite()->GetPage().GetPointer(), EDITOR_ID));
}

void QmitkLongiTrackExplorationView::PartClosed(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
  {
    // The closing editor is still listed while it closes.
    m_DisplayShown = false;
    m_ActiveCase->SetExplorationDisplay(nullptr);
    this->RefreshDisplayOverlay();
  }
}

void QmitkLongiTrackExplorationView::PartVisible(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
  {
    m_DisplayShown = true;
    m_ActiveCase->SetExplorationDisplay(QmitkLongiTrackDisplays::Find(this->GetSite()->GetPage().GetPointer(), EDITOR_ID));
    this->RefreshDisplayOverlay();
  }
}

void QmitkLongiTrackExplorationView::PartHidden(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (EDITOR_ID == partRef->GetId())
  {
    m_DisplayShown = false;
    this->RefreshDisplayOverlay();
  }
}

void QmitkLongiTrackExplorationView::RefreshDisplayOverlay()
{
  if (nullptr == m_DisplayOverlay)
    return;

  const bool closed = nullptr == m_ActiveCase->GetExplorationDisplay();
  const bool show = nullptr != m_ActiveCase->GetCase() && (closed || !m_DisplayShown);

  if (closed)
  {
    m_DisplayOverlay->SetOverlayText(tr("<b>The exploration display is closed.</b><br/>LongiTrack shows every timepoint "
      "of the case in a display of its own. Open it to explore the case."));
    m_DisplayOverlay->SetButtonText(tr(" Open exploration display"));
  }
  else
  {
    m_DisplayOverlay->SetOverlayText(tr("<b>The exploration display is behind another display.</b><br/>Show it to "
      "explore the case."));
    m_DisplayOverlay->SetButtonText(tr(" Show exploration display"));
  }

  m_DisplayOverlay->setVisible(show);
  if (show)
    m_DisplayOverlay->raise();
}

void QmitkLongiTrackExplorationView::OnCaseChanged()
{
  for (const auto& connection : m_CaseConnections)
    QObject::disconnect(connection);
  m_CaseConnections.clear();

  if (auto* aCase = m_ActiveCase->GetCase(); nullptr != aCase)
  {
    m_CaseConnections.push_back(connect(aCase, &mitk::LongiTrack::Case::Changed, this, &QmitkLongiTrackExplorationView::Refresh));
  }

  this->Refresh();
}

void QmitkLongiTrackExplorationView::Refresh()
{
  if (nullptr == m_Parent)
    return;

  const auto* aCase = m_ActiveCase->GetCase();
  m_CaseName->setText(nullptr != aCase
    ? QString::fromStdString(aCase->GetTaskListNode()->GetName())
    : tr("No case. Choose one in the LongiTrack view."));

  m_Rows.clear();
  if (nullptr != aCase)
  {
    const auto* volumes = m_ActiveCase->GetVolumes();
    m_Rows = mitk::LongiTrack::GetExplorationRows(*aCase, [volumes](const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint)
      {
        return volumes->GetMilliliters(lesion, timepoint);
      });
  }

  this->RefreshTable();
  this->RefreshChart();
  this->RefreshDisplayOverlay();
}

void QmitkLongiTrackExplorationView::RefreshTable()
{
  m_Refreshing = true;
  const QSignalBlocker blocker(m_Table);

  const auto* aCase = m_ActiveCase->GetCase();
  const auto numberOfTimepoints = nullptr != aCase ? aCase->GetNumberOfTimepoints() : 0;
  const auto openCounts = mitk::LongiTrack::GetOpenCounts(m_Rows, numberOfTimepoints);

  m_Table->clear();
  m_Table->setColumnCount(static_cast<int>(numberOfTimepoints) + 2);
  m_Table->setRowCount(static_cast<int>(m_Rows.size()));

  QStringList headers = { tr("Lesion") };
  for (std::size_t timepoint = 0; timepoint < numberOfTimepoints; ++timepoint)
  {
    headers << QString("TP%1\n%2\n%3").arg(QString::number(timepoint + 1),
      QString::fromStdString(aCase->GetDisplayName(timepoint)), tr("%1 open").arg(openCounts[timepoint]));
  }
  headers << tr("Change since first");
  m_Table->setHorizontalHeaderLabels(headers);

  const auto focused = m_ActiveCase->GetFocusedLesion();

  for (std::size_t row = 0; row < m_Rows.size(); ++row)
  {
    const auto& lesion = m_Rows[row];
    const int tableRow = static_cast<int>(row);

    QPixmap swatch(12, 12);
    swatch.fill(ColorOf(aCase->GetLesionColor(lesion.Lesion)));
    m_Table->setItem(tableRow, 0, new QTableWidgetItem(QIcon(swatch), QString("L%1").arg(lesion.Number)));

    for (std::size_t timepoint = 0; timepoint < lesion.Cells.size(); ++timepoint)
      m_Table->setItem(tableRow, static_cast<int>(timepoint) + 1, CellItem(lesion.Cells[timepoint]));

    QString change;
    if (lesion.PercentSinceFirst.has_value())
      change = QString::asprintf("%+.1f %%", *lesion.PercentSinceFirst);
    if (lesion.HasOpenWork && !change.isEmpty())
      change += tr(" (open)");

    auto* changeItem = new QTableWidgetItem(change);
    changeItem->setTextAlignment(Qt::AlignCenter);
    if (lesion.HasOpenWork)
      changeItem->setToolTip(tr("Work is left on this lesion, so the change may still change."));
    m_Table->setItem(tableRow, static_cast<int>(numberOfTimepoints) + 1, changeItem);

    if (focused == lesion.Lesion)
      m_Table->selectRow(tableRow);
  }

  m_Table->resizeColumnsToContents();
  m_Table->resizeRowsToContents();
  m_Refreshing = false;
}

void QmitkLongiTrackExplorationView::RefreshChart()
{
  auto* plot = m_Plot->GetPlot();
  plot->detachItems(QwtPlotItem::Rtti_PlotCurve, true);
  m_PlottedPoints.clear();

  const auto* aCase = m_ActiveCase->GetCase();
  if (nullptr == aCase)
  {
    plot->replot();
    return;
  }

  const auto axis = 0 == m_Axis->currentIndex() ? mitk::LongiTrack::ChartAxis::Milliliters : mitk::LongiTrack::ChartAxis::PercentSinceFirst;
  const auto dates = mitk::LongiTrack::GetDates(*aCase);
  const auto numberOfTimepoints = aCase->GetNumberOfTimepoints();

  if (dates.empty())
  {
    plot->setAxisScaleDraw(QwtPlot::xBottom, new QwtScaleDraw);
    plot->setAxisScaleEngine(QwtPlot::xBottom, new QwtLinearScaleEngine);
    plot->setAxisScale(QwtPlot::xBottom, 0.5, static_cast<double>(numberOfTimepoints) + 0.5, 1.0);
    m_Plot->SetAxisTitle(QwtPlot::xBottom, tr("Timepoint").toUtf8().constData());
  }
  else
  {
    plot->setAxisScaleDraw(QwtPlot::xBottom, new QwtDateScaleDraw);
    plot->setAxisScaleEngine(QwtPlot::xBottom, new QwtDateScaleEngine);
    plot->setAxisAutoScale(QwtPlot::xBottom);
    m_Plot->SetAxisTitle(QwtPlot::xBottom, tr("Date").toUtf8().constData());
  }

  m_Plot->SetAxisTitle(QwtPlot::yLeft, m_Axis->currentText().toUtf8().constData());

  const auto xOf = [&dates](std::size_t timepoint)
    {
      return dates.empty() ? static_cast<double>(timepoint + 1) : QwtDate::toDouble(dates[timepoint].startOfDay());
    };

  const auto focused = m_ActiveCase->GetFocusedLesion();

  for (const auto& series : mitk::LongiTrack::GetChartSeries(m_Rows, axis))
  {
    auto color = ColorOf(aCase->GetLesionColor(series.Lesion));
    const bool isFocused = focused == series.Lesion;
    if (focused.has_value() && !isFocused)
      color.setAlpha(110);

    const auto width = isFocused ? 3.0 : 1.5;
    auto title = QString("L%1").arg(aCase->GetLesionNumber(series.Lesion));

    for (const auto& run : series.Runs)
    {
      QVector<double> finalX;
      QVector<double> finalY;
      QVector<double> openX;
      QVector<double> openY;

      for (const auto& point : run)
      {
        const auto x = xOf(point.Timepoint);
        m_PlottedPoints.push_back({ series.Lesion, x, point.Value });

        if (point.Final)
        {
          finalX << x;
          finalY << point.Value;
        }
        else
        {
          // The dashed part starts at the last final value it carries forward.
          if (openX.isEmpty() && !finalX.isEmpty())
          {
            openX << finalX.back();
            openY << finalY.back();
          }
          openX << x;
          openY << point.Value;
        }
      }

      if (!finalX.isEmpty())
      {
        AddCurve(plot, finalX, finalY, QPen(color, width), true, title);
        title.clear();
      }

      if (!openX.isEmpty())
        AddCurve(plot, openX, openY, QPen(color, width, Qt::DashLine), false, QString());
    }
  }

  plot->replot();
}

void QmitkLongiTrackExplorationView::OnRowSelected()
{
  if (m_Refreshing)
    return;

  const auto selected = m_Table->selectionModel()->selectedRows();
  if (selected.isEmpty() || selected.front().row() >= static_cast<int>(m_Rows.size()))
    return;

  this->Focus(m_Rows[selected.front().row()].Lesion);
}

void QmitkLongiTrackExplorationView::OnPlotClicked(const QPointF& position)
{
  const auto* plot = m_Plot->GetPlot();
  const QPointF clicked(plot->transform(QwtPlot::xBottom, position.x()), plot->transform(QwtPlot::yLeft, position.y()));

  const PlottedPoint* nearest = nullptr;
  double nearestDistance = std::numeric_limits<double>::max();

  for (const auto& point : m_PlottedPoints)
  {
    const QPointF onScreen(plot->transform(QwtPlot::xBottom, point.X), plot->transform(QwtPlot::yLeft, point.Y));
    const auto distance = QLineF(clicked, onScreen).length();
    if (distance < nearestDistance)
    {
      nearest = &point;
      nearestDistance = distance;
    }
  }

  // A click must land on a point, not just near a curve.
  if (nullptr != nearest && nearestDistance <= 10.0)
    this->Focus(nearest->Lesion);
}

void QmitkLongiTrackExplorationView::Focus(mitk::LongiTrack::LesionUID lesion)
{
  this->ShowExplorationDisplay();
  m_ActiveCase->SetFocusedLesion(lesion);
}

void QmitkLongiTrackExplorationView::ShowExplorationDisplay()
{
  if (nullptr == m_ActiveCase->GetCase())
    return;

  try
  {
    m_ActiveCase->SetExplorationDisplay(QmitkLongiTrackDisplays::Show(this->GetSite()->GetPage().GetPointer(), EDITOR_ID));
  }
  catch (const mitk::Exception& e)
  {
    QMessageBox::warning(m_Parent, tr("LongiTrack"), tr("The exploration display could not be opened: %1").arg(QString::fromStdString(e.GetDescription())));
  }
}
