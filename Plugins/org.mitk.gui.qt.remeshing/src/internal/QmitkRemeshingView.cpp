/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkRemeshingView.h"

#include <ui_QmitkRemeshingViewControls.h>

#include <QmitkIconTheme.h>

#include <mitkCoreServices.h>
#include <mitkException.h>
#include <mitkIProgressService.h>
#include <mitkMemoryUtilities.h>
#include <mitkNodePredicateAnd.h>
#include <mitkNodePredicateDataType.h>
#include <mitkNodePredicateNot.h>
#include <mitkNodePredicateOr.h>
#include <mitkNodePredicateProperty.h>
#include <mitkProgressTask.h>
#include <mitkProportionalTimeGeometry.h>
#include <mitkRemeshing.h>
#include <mitkRenderingManager.h>
#include <mitkScopedProgressTask.h>
#include <mitkTimeNavigationController.h>
#include <mitkVtkRepresentationProperty.h>

#include <itkCommand.h>
#include <itkMacro.h>

#include <vtkPolyData.h>
#include <vtkProperty.h>
#include <vtkSmartPointer.h>

#include <QColor>
#include <QLocale>
#include <QMessageBox>
#include <QStyle>
#include <QtConcurrentRun>

#include <mutex>
#include <new>
#include <set>
#include <string>
#include <vector>

const std::string QmitkRemeshingView::VIEW_ID = "org.mitk.views.remeshing";

namespace
{
  QColor GetMemoryColor(double fractionOfAvailableMemory)
  {
    if (fractionOfAvailableMemory <= 0.5)
      return QColor(76, 175, 80);

    if (fractionOfAvailableMemory <= 0.85)
      return QColor(255, 152, 0);

    return QColor(244, 67, 54);
  }

  /** \brief The surface that remeshing works on, or nullptr if there is none. */
  const mitk::Surface* GetSurface(const mitk::DataNode* node)
  {
    return nullptr != node
      ? static_cast<const mitk::Surface*>(node->GetData())
      : nullptr;
  }

  /** \brief The time step of the surface at the time point selected in MITK, if it has one there. */
  std::optional<mitk::TimeStepType> GetCurrentTimeStep(const mitk::Surface* surface)
  {
    const auto timePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
    const auto* timeGeometry = surface->GetTimeGeometry();

    if (!timeGeometry->IsValidTimePoint(timePoint))
      return std::nullopt;

    return timeGeometry->TimePointToTimeStep(timePoint);
  }

  /**
   * \brief A surface of a single time step of the given one.
   *
   * Like other surfaces without time steps, it is shown at every time point,
   * unless it keeps the time of the time step.
   */
  mitk::Surface::Pointer ExtractTimeStep(const mitk::Surface* surface, mitk::TimeStepType timeStep, bool copy, bool keepTime)
  {
    vtkSmartPointer<vtkPolyData> polyData = surface->GetVtkPolyData(timeStep);

    if (copy && nullptr != polyData)
    {
      auto polyDataCopy = vtkSmartPointer<vtkPolyData>::New();
      polyDataCopy->DeepCopy(polyData);
      polyData = polyDataCopy;
    }

    auto timeGeometry = mitk::ProportionalTimeGeometry::New();
    timeGeometry->Initialize(surface->GetGeometry(timeStep), 1);

    if (keepTime)
    {
      const auto timeBounds = surface->GetTimeGeometry()->GetTimeBounds(timeStep);
      timeGeometry->SetFirstTimePoint(timeBounds[0]);
      timeGeometry->SetStepDuration(timeBounds[1] - timeBounds[0]);
    }

    auto timeStepSurface = mitk::Surface::New();
    timeStepSurface->SetTimeGeometry(timeGeometry);
    timeStepSurface->SetVtkPolyData(polyData);

    return timeStepSurface;
  }

  void SetPulsing(mitk::DataNode* node, bool pulsing)
  {
    node->SetBoolProperty("animated.pulse", pulsing);

    // The first frame of the pulse, or the surface without it.
    mitk::RenderingManager::GetInstance()->RequestUpdateAll(mitk::RenderingManager::REQUEST_UPDATE_3DWINDOWS);
  }

  /** \brief The base name, or the base name with the first number from 2 on that no child of the parent is called.
   *
   * Without a parent, no node of the storage may be called like that.
   */
  std::string GetUniqueChildName(const mitk::DataStorage* storage, const mitk::DataNode* parent, const std::string& baseName)
  {
    const auto nodes = nullptr != parent
      ? storage->GetDerivations(parent)
      : storage->GetAll();

    std::set<std::string> takenNames;

    for (const auto& node : *nodes)
      takenNames.insert(node->GetName());

    auto name = baseName;

    for (int number = 2; takenNames.count(name) != 0; ++number)
      name = baseName + "-" + std::to_string(number);

    return name;
  }

  void ReportRemeshingError(const std::exception_ptr& error)
  {
    try
    {
      std::rethrow_exception(error);
    }
    catch (const std::bad_alloc&)
    {
      MITK_ERROR << "Not enough memory to remesh the surface.";
      QMessageBox::warning(nullptr, "Remeshing", "There is not enough memory to remesh the surface. Try a lower density or quality.");
    }
    catch (const itk::ExceptionObject& e)
    {
      // GetDescription() is the plain message; what() prepends source file and line.
      MITK_ERROR << e.what();
      QMessageBox::warning(nullptr, "Remeshing", QString::fromUtf8(e.GetDescription()));
    }
    catch (const std::exception& e)
    {
      MITK_ERROR << e.what();
      QMessageBox::warning(nullptr, "Remeshing", QString::fromUtf8(e.what()));
    }
    catch (...)
    {
      MITK_ERROR << "Remeshing failed.";
      QMessageBox::warning(nullptr, "Remeshing", "Remeshing failed.");
    }
  }
}

struct QmitkRemeshingView::RemeshingRun
{
  // A cancel can be requested before the worker has created the task to
  // cancel, so whichever of the two comes second acts on it.
  std::mutex Mutex;
  mitk::ProgressTaskId TaskId = 0;
  bool CancelRequested = false;
};

QmitkRemeshingView::QmitkRemeshingView()
  : m_Controls(std::make_unique<Ui::QmitkRemeshingViewControls>()),
    m_Parent(nullptr),
    m_OriginalColor({ 1.0f, 1.0f, 1.0f }),
    m_OriginalWasPulsing(false)
{
}

QmitkRemeshingView::~QmitkRemeshingView()
{
  if (m_TimeObserverTag.has_value())
    mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->RemoveObserver(*m_TimeObserverTag);

  // Without the view, a result would have nowhere to go.
  this->CancelRemeshing();

  if (auto original = m_Original.Lock(); original.IsNotNull())
    SetPulsing(original, m_OriginalWasPulsing);
}

void QmitkRemeshingView::CreateQtPartControl(QWidget* parent)
{
  m_Controls->setupUi(parent);
  m_Parent = parent;

  m_Controls->remeshPushButton->setIcon(QmitkIconTheme::GetIcon(QStringLiteral(":/Remeshing/RemeshingIcon.svg")));
  m_Controls->densityMemoryBar->SetSlider(m_Controls->densitySlider);

  m_Controls->infoCard->setVisible(false);
  this->SetUpHoverInfo(parent);

  // The sub-option lines up with the text of the option it belongs to.
  auto* currentTimeStepCheckBox = m_Controls->currentTimeStepCheckBox;
  const auto* style = currentTimeStepCheckBox->style();
  m_Controls->keepTimeLayout->setContentsMargins(
    style->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, currentTimeStepCheckBox) +
      style->pixelMetric(QStyle::PM_CheckBoxLabelSpacing, nullptr, currentTimeStepCheckBox),
    0, 0, 0);

  m_Controls->selectionWidget->SetDataStorage(this->GetDataStorage());
  m_Controls->selectionWidget->SetSelectionIsOptional(true);
  m_Controls->selectionWidget->SetEmptyInfo(QStringLiteral("Select a surface"));
  m_Controls->selectionWidget->SetAutoSelectNewNodes(true);

  auto predicate = mitk::NodePredicateAnd::New(
    mitk::TNodePredicateDataType<mitk::Surface>::New(),
    mitk::NodePredicateNot::New(mitk::NodePredicateOr::New(
      mitk::NodePredicateProperty::New("helper object"),
      mitk::NodePredicateProperty::New("hidden object"))));

  m_Controls->selectionWidget->SetNodePredicate(predicate);

  // Auto selection takes the first surface in the data storage, which need
  // not be the one selected in the Data Manager.
  for (const auto& node : this->GetDataManagerSelection())
  {
    if (predicate->CheckNode(node))
    {
      m_Controls->selectionWidget->SetCurrentSelection({ node });
      break;
    }
  }

  connect(&m_Watcher, &QFutureWatcher<RemeshingResult>::finished, this, &QmitkRemeshingView::OnRemeshingFinished);
  connect(m_Controls->selectionWidget, &QmitkSingleNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkRemeshingView::OnSurfaceChanged);
  connect(m_Controls->densitySlider, SIGNAL(valueChanged(int)), this, SLOT(OnDensityChanged(int)));
  connect(m_Controls->densitySpinBox, SIGNAL(valueChanged(int)), this, SLOT(OnDensityChanged(int)));
  connect(m_Controls->qualityComboBox, &QComboBox::currentIndexChanged, this, &QmitkRemeshingView::UpdateMemoryEstimate);
  connect(m_Controls->remeshPushButton, SIGNAL(clicked()), this, SLOT(OnRemeshButtonClicked()));

  // A replaced original has nothing left to hide.
  connect(m_Controls->replaceCheckBox, &QCheckBox::toggled, this, [this]() {
    this->EnableWidgets(nullptr != GetSurface(m_Controls->selectionWidget->GetSelectedNode()));
  });

  connect(m_Controls->currentTimeStepCheckBox, &QCheckBox::toggled, this, [this]() {
    this->EnableWidgets(nullptr != GetSurface(m_Controls->selectionWidget->GetSelectedNode()));
    this->UpdateMemoryEstimate();
  });

  auto timeCommand = itk::SimpleMemberCommand<QmitkRemeshingView>::New();
  timeCommand->SetCallbackFunction(this, &QmitkRemeshingView::OnTimeChanged);
  m_TimeObserverTag = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->AddObserver(
    mitk::TimeNavigationController::TimeEvent(0), timeCommand);

  this->OnSurfaceChanged(m_Controls->selectionWidget->GetSelectedNodes());
}

void QmitkRemeshingView::OnTimeChanged()
{
  const auto* surface = GetSurface(m_Controls->selectionWidget->GetSelectedNode());

  // Only the current time step on its own depends on the time point.
  if (nullptr == surface || !this->IsCurrentTimeStepOnly(surface))
    return;

  this->EnableWidgets(true);
  this->UpdateMemoryEstimate();
}

bool QmitkRemeshingView::IsCurrentTimeStepOnly(const mitk::Surface* surface) const
{
  return m_Controls->currentTimeStepCheckBox->isChecked() && surface->GetTimeSteps() > 1;
}

mitk::Surface::ConstPointer QmitkRemeshingView::GetRemeshingInput(const mitk::Surface* surface, bool copy) const
{
  if (!this->IsCurrentTimeStepOnly(surface))
  {
    return copy
      ? surface->Clone().GetPointer()
      : surface;
  }

  const auto timeStep = GetCurrentTimeStep(surface);

  if (!timeStep.has_value())
    return nullptr;

  // A time step that replaces its original has the time of the original, and
  // so has the result if it ends up in a new node because the original changed.
  const bool keepTime = m_Controls->replaceCheckBox->isChecked() || m_Controls->keepTimeCheckBox->isChecked();

  return ExtractTimeStep(surface, *timeStep, copy, keepTime).GetPointer();
}

void QmitkRemeshingView::SetUpHoverInfo(QWidget* parent)
{
  const QString quality = "<b>Quality:</b> High suits nearly every surface. Higher settings make triangles a little "
                          "more uniform, but take much longer and need far more memory.";

  const QString density = "<b>Density:</b> Vertex count of the result relative to the input, in each time step. 50% "
                          "halves it, and overly dense surfaces often do well with 1-10%.";

  const QString remeshing = "<b>Remeshing:</b> Adaptive places more vertices where the surface bends and fewer where "
                            "it is flat, which keeps fine details even at low density. Regular spreads them evenly.";

  const QString keepBorders = "<b>Keep borders of open surfaces:</b> Adds vertices along the borders so that they "
                              "stay in place, at the cost of more vertices than the density sets and uneven triangles "
                              "there. Otherwise, borders shrink irregularly.";

  const QString replace = "<b>Replace original surface:</b> The remeshed surface takes the place of the original in "
                          "its node, which keeps all its properties. The original surface is gone afterwards.";

  const QString hide = "<b>Hide original surface:</b> Once the remeshed surface is added, the original is hidden so "
                       "that it does not cover the result.";

  const QString wireframe = "<b>Show remeshed surface as wireframe:</b> Shows the edges of the triangles instead of "
                            "a closed surface.";

  const QString currentTimeStep = "<b>Remesh current time step only:</b> Of a surface with several time steps, only "
                                  "the one at the current time point is remeshed. The result is a surface without time "
                                  "steps, or replaces just that time step of the original.";

  const QString keepTime = "<b>Keep time of the time step:</b> The remeshed time step is shown only at its time, as in "
                           "the original, instead of at every time point.";

  m_HoverInfo = {
    { parent, QString() },
    { m_Controls->surfaceLabel, QString() },
    { m_Controls->selectionWidget, QString() },
    { m_Controls->qualityLabel, quality },
    { m_Controls->qualityComboBox, quality },
    { m_Controls->densityLabel, density },
    { m_Controls->densitySlider, density },
    { m_Controls->densitySpinBox, density },
    { m_Controls->densityMemoryBar, density },
    { m_Controls->remeshingLabel, remeshing },
    { m_Controls->adaptiveButton, remeshing },
    { m_Controls->regularButton, remeshing },
    { m_Controls->remeshPushButton, QString() },
    { m_Controls->optionsGroupBox, QString() },
    { m_Controls->keepBordersCheckBox, keepBorders },
    { m_Controls->replaceCheckBox, replace },
    { m_Controls->hideCheckBox, hide },
    { m_Controls->wireframeCheckBox, wireframe },
    { m_Controls->currentTimeStepCheckBox, currentTimeStep },
    { m_Controls->keepTimeCheckBox, keepTime }
  };

  for (const auto& [widget, info] : m_HoverInfo)
    widget->installEventFilter(this);
}

bool QmitkRemeshingView::eventFilter(QObject* watched, QEvent* event)
{
  if (event->type() == QEvent::Enter)
  {
    if (auto info = m_HoverInfo.find(watched); info != m_HoverInfo.end())
    {
      m_Controls->infoCard->SetMessage(info->second);
      m_Controls->infoCard->setVisible(!info->second.isEmpty());
    }
  }
  else if (event->type() == QEvent::Leave && watched == m_Parent)
  {
    // Only here: crossing the gaps between the widgets of a row keeps what is
    // shown, which would otherwise flicker.
    m_Controls->infoCard->SetMessage(QString());
    m_Controls->infoCard->setVisible(false);
  }

  return QmitkAbstractView::eventFilter(watched, event);
}

void QmitkRemeshingView::OnSurfaceChanged(const QmitkSingleNodeSelectionWidget::NodeList& nodes)
{
  this->EnableWidgets(!nodes.empty() && nullptr != GetSurface(nodes.front()));
  this->UpdateMemoryEstimate();
}

void QmitkRemeshingView::OnDensityChanged(int density)
{
  if (density != m_Controls->densitySlider->value())
    m_Controls->densitySlider->setValue(density);

  if (density != m_Controls->densitySpinBox->value())
    m_Controls->densitySpinBox->setValue(density);

  this->ShowMemoryEstimate();
}

int QmitkRemeshingView::GetSubsampling() const
{
  switch (m_Controls->qualityComboBox->currentIndex())
  {
    case 1: // Very high
      return 50;

    case 2: // Maximum
      return 500;

    default: // High
      return 10;
  }
}

void QmitkRemeshingView::UpdateMemoryEstimate()
{
  m_MemoryEstimates.clear();

  auto* memoryBar = m_Controls->densityMemoryBar;

  memoryBar->SetColors({});
  memoryBar->SetCaption(QString());

  const auto* surface = GetSurface(m_Controls->selectionWidget->GetSelectedNode());

  if (nullptr == surface)
    return;

  const auto input = this->GetRemeshingInput(surface, false);

  if (input.IsNull())
  {
    memoryBar->SetCaption(QStringLiteral("No time step at the current time point"));
    return;
  }

  auto estimator = mitk::RemeshFilter::New();
  estimator->SetInput(input);
  estimator->SetSubsampling(this->GetSubsampling());

  const auto* densitySlider = m_Controls->densitySlider;
  std::vector<double> densities;

  for (int density = densitySlider->minimum(); density <= densitySlider->maximum(); ++density)
    densities.push_back(density * 0.01);

  try
  {
    m_MemoryEstimates = estimator->EstimateMemory(densities);
  }
  catch (const mitk::Exception&)
  {
    // Remeshing will refuse this surface and say why.
    return;
  }

  this->ShowMemoryEstimate();
}

std::optional<size_t> QmitkRemeshingView::GetMemoryEstimate() const
{
  if (m_MemoryEstimates.empty())
    return std::nullopt;

  const auto* densitySlider = m_Controls->densitySlider;
  return m_MemoryEstimates[densitySlider->value() - densitySlider->minimum()];
}

bool QmitkRemeshingView::ConfirmMemory()
{
  const auto needed = this->GetMemoryEstimate();
  const size_t available = mitk::MemoryUtilities::GetAvailableSizeOfPhysicalRam();

  if (!needed.has_value() || available == 0 || *needed <= available)
    return true;

  // The estimate may be off, and swap may make up for missing memory, so the
  // user has the last word.
  const QLocale locale;
  const auto answer = QMessageBox::warning(m_Parent, "Remeshing",
    QString("Remeshing needs about %1, but only %2 of memory is available. It may fail or end MITK.\n\nRemesh anyway?")
      .arg(locale.formattedDataSize(static_cast<qint64>(*needed), 1, QLocale::DataSizeTraditionalFormat))
      .arg(locale.formattedDataSize(static_cast<qint64>(available), 1, QLocale::DataSizeTraditionalFormat)),
    QMessageBox::Yes | QMessageBox::No,
    QMessageBox::No);

  return answer == QMessageBox::Yes;
}

void QmitkRemeshingView::ShowMemoryEstimate()
{
  const auto estimate = this->GetMemoryEstimate();

  if (!estimate.has_value())
    return;

  auto* memoryBar = m_Controls->densityMemoryBar;
  const size_t needed = *estimate;
  const QLocale locale;
  const size_t available = mitk::MemoryUtilities::GetAvailableSizeOfPhysicalRam();

  if (available == 0)
  {
    memoryBar->SetCaption(QString("Needs about %1 of memory")
      .arg(locale.formattedDataSize(static_cast<qint64>(needed), 1, QLocale::DataSizeTraditionalFormat)));
  }
  else
  {
    const double fraction = static_cast<double>(needed) / available;
    const double percentage = 100.0 * fraction;

    memoryBar->SetCaption(QString("Needs %1 of %2 RAM available")
        .arg(percentage < 1.0 ? QStringLiteral("<1%") : QString("%1%").arg(qRound(percentage)))
        .arg(locale.formattedDataSize(static_cast<qint64>(available), 1, QLocale::DataSizeTraditionalFormat)),
      fraction > 0.85 ? GetMemoryColor(fraction) : QColor());

    std::vector<QColor> colors;

    for (const auto estimate : m_MemoryEstimates)
      colors.push_back(GetMemoryColor(static_cast<double>(estimate) / available));

    memoryBar->SetColors(colors);
  }
}

void QmitkRemeshingView::OnRemeshButtonClicked()
{
  // The question runs an event loop, so look at the state only after it.
  if (!this->ConfirmMemory() || this->IsRemeshing())
    return;

  auto selectedNode = m_Controls->selectionWidget->GetSelectedNode();
  const auto* selectedSurface = GetSurface(selectedNode);

  if (nullptr == selectedSurface)
    return;

  // A copy, as the original stays on display and open to changes while the
  // worker reads it. The memory estimate includes it.
  const auto input = this->GetRemeshingInput(selectedSurface, true);

  if (input.IsNull())
    return;

  // A stronger gradation follows sharp bends more closely but turns a growing
  // share of the triangles into slivers.
  double gradation = m_Controls->adaptiveButton->isChecked()
    ? 0.5
    : 0.0;

  int subsampling = this->GetSubsampling();

  auto remesher = mitk::RemeshFilter::New();
  remesher->SetInput(input);
  remesher->SetDensity(m_Controls->densitySpinBox->value() * 0.01);
  remesher->SetGradation(gradation);
  remesher->SetSubsampling(subsampling);
  remesher->SetEdgeSplitting(0.0);
  remesher->SetOptimizationLevel(1.0);
  remesher->SetForceManifold(false);
  remesher->SetBoundaryFixing(m_Controls->keepBordersCheckBox->isChecked());

  // What the result takes from the original, in case the original is gone
  // by the time the result is ready.
  m_Original = selectedNode;
  m_OriginalData = selectedNode->GetData();
  m_OriginalName = selectedNode->GetName();
  m_OriginalColor = { 1.0f, 1.0f, 1.0f };
  selectedNode->GetColor(m_OriginalColor.data());

  m_ResultOptions.ReplaceOriginal = m_Controls->replaceCheckBox->isChecked();
  m_ResultOptions.HideOriginal = m_Controls->hideCheckBox->isChecked();
  m_ResultOptions.Wireframe = m_Controls->wireframeCheckBox->isChecked();
  m_ResultOptions.TimeStep = this->IsCurrentTimeStepOnly(selectedSurface)
    ? GetCurrentTimeStep(selectedSurface)
    : std::nullopt;

  // The original pulses until remeshing ends, however it ends.
  m_OriginalWasPulsing = false;
  selectedNode->GetBoolProperty("animated.pulse", m_OriginalWasPulsing);
  SetPulsing(selectedNode, true);

  m_Run = std::make_shared<RemeshingRun>();

  // Everything the worker uses is its own, so that the view stays usable and
  // may even be closed while it runs. The task is created there, since a
  // task belongs to the thread that reports into it.
  auto future = QtConcurrent::run([remesher, run = m_Run]()
    {
      RemeshingResult result;
      mitk::ProgressTask task("Remeshing surface", mitk::ProgressTask::Indeterminate, true);

      {
        std::lock_guard<std::mutex> lock(run->Mutex);
        run->TaskId = task.GetId();
        result.Canceled = run->CancelRequested;
      }

      if (result.Canceled)
        return result;

      mitk::ScopedProgressTask<mitk::RemeshFilter> scopedTask(remesher.GetPointer(), &task);

      try
      {
        remesher->Update();

        // Remeshing polls for a cancel only while it clusters, and one
        // requested while it finishes the result is still a cancel.
        result.Canceled = task.IsCancelRequested();

        if (!result.Canceled)
        {
          result.Surface = remesher->GetOutput();
          result.Surface->DisconnectPipeline();
        }
      }
      catch (const itk::ProcessAborted&)
      {
        result.Canceled = true;
      }
      catch (...)
      {
        result.Error = std::current_exception();
      }

      return result;
    });

  m_Watcher.setFuture(future);

  // All controls are disabled while remeshing runs. Qt would pass the focus
  // on to the close button of the view's tab, where Space or Return closes
  // the view and so cancels the remeshing.
  if (m_Parent->isAncestorOf(m_Parent->window()->focusWidget()))
    m_Parent->setFocus();

  this->EnableWidgets(false);
}

bool QmitkRemeshingView::IsRemeshing() const
{
  return nullptr != m_Run;
}

void QmitkRemeshingView::CancelRemeshing()
{
  if (!this->IsRemeshing())
    return;

  mitk::ProgressTaskId taskId = 0;

  {
    std::lock_guard<std::mutex> lock(m_Run->Mutex);
    m_Run->CancelRequested = true;
    taskId = m_Run->TaskId;
  }

  if (taskId == 0)
    return;

  if (auto* progressService = mitk::CoreServices::GetProgressService(); nullptr != progressService)
  {
    progressService->RequestCancel(taskId);
    mitk::CoreServices::Unget(progressService);
  }
}

void QmitkRemeshingView::OnRemeshingFinished()
{
  const auto result = m_Watcher.result();
  m_Run.reset();

  auto original = m_Original.Lock();
  m_Original = nullptr;

  const auto originalData = m_OriginalData.Lock();
  m_OriginalData = nullptr;

  if (original.IsNotNull())
    SetPulsing(original, m_OriginalWasPulsing);

  this->EnableWidgets(nullptr != GetSurface(m_Controls->selectionWidget->GetSelectedNode()));

  if (m_Parent->window()->focusWidget() == m_Parent)
    this->SetFocus();

  if (result.Error)
  {
    ReportRemeshingError(result.Error);
    return;
  }

  if (result.Canceled || result.Surface.IsNull())
    return;

  auto* dataStorage = this->GetDataStorage().GetPointer();

  // The original may have been removed while the remeshing ran.
  if (original.IsNotNull() && !dataStorage->Exists(original))
    original = nullptr;

  const auto& options = m_ResultOptions;

  // Only the surface the result was made from is replaced. A node that got
  // other data in the meantime keeps it, and the result is added below it.
  auto* originalSurface = original.IsNotNull() && original->GetData() == originalData.GetPointer()
    ? dynamic_cast<mitk::Surface*>(original->GetData())
    : nullptr;

  const bool replace = options.ReplaceOriginal && nullptr != originalSurface &&
    (!options.TimeStep.has_value() || *options.TimeStep < originalSurface->GetTimeSteps());

  if (replace)
  {
    if (options.TimeStep.has_value())
    {
      // The other time steps stay as they are. The remeshed points are in the
      // coordinates of the geometry that the time step keeps.
      originalSurface->SetVtkPolyData(result.Surface->GetVtkPolyData(), *options.TimeStep);
    }
    else
    {
      // The node keeps everything else it had, its opacity and its children included.
      original->SetData(result.Surface);
    }

    if (options.Wireframe)
      original->SetProperty("material.representation", mitk::VtkRepresentationProperty::New(VTK_WIREFRAME));

    // Unlike an added node, this changes no selection that would update the
    // vertex count the density and the memory estimate are based on.
    this->OnSurfaceChanged(m_Controls->selectionWidget->GetSelectedNodes());
  }
  else
  {
    auto newNode = mitk::DataNode::New();
    newNode->SetName(GetUniqueChildName(dataStorage, original, m_OriginalName + "-remeshed"));
    newNode->SetColor(m_OriginalColor.data());
    newNode->SetData(result.Surface);

    if (options.Wireframe)
      newNode->SetProperty("material.representation", mitk::VtkRepresentationProperty::New(VTK_WIREFRAME));

    if (original.IsNotNull())
    {
      dataStorage->Add(newNode, original);

      // Replacing offers no option to hide the original.
      if (options.HideOriginal && !options.ReplaceOriginal)
        original->SetVisibility(false);
    }
    else
    {
      dataStorage->Add(newNode);
    }
  }

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkRemeshingView::EnableWidgets(bool enable)
{
  // A setting changed during a remeshing would not be the one it remeshes with.
  const bool remeshing = this->IsRemeshing();
  enable = enable && !remeshing;

  const auto* surface = GetSurface(m_Controls->selectionWidget->GetSelectedNode());
  const bool hasTimeSteps = nullptr != surface && surface->GetTimeSteps() > 1;
  const bool hasInput = nullptr != surface && this->GetRemeshingInput(surface, false).IsNotNull();

  m_Controls->selectionWidget->setEnabled(!remeshing);
  m_Controls->densitySlider->setEnabled(enable);
  m_Controls->densitySpinBox->setEnabled(enable);
  m_Controls->densityMemoryBar->setEnabled(enable);
  m_Controls->adaptiveButton->setEnabled(enable);
  m_Controls->regularButton->setEnabled(enable);
  m_Controls->qualityComboBox->setEnabled(enable);
  m_Controls->remeshPushButton->setEnabled(enable && hasInput);
  m_Controls->keepBordersCheckBox->setEnabled(enable);
  m_Controls->replaceCheckBox->setEnabled(enable);
  m_Controls->hideCheckBox->setEnabled(enable && !m_Controls->replaceCheckBox->isChecked());
  m_Controls->wireframeCheckBox->setEnabled(enable);
  m_Controls->currentTimeStepCheckBox->setEnabled(enable && hasTimeSteps);

  // A time step that replaces its original has the time of the original anyway.
  m_Controls->keepTimeCheckBox->setEnabled(enable && hasTimeSteps &&
    m_Controls->currentTimeStepCheckBox->isChecked() && !m_Controls->replaceCheckBox->isChecked());
}

void QmitkRemeshingView::SetFocus()
{
  // The selection widget is disabled while remeshing runs and would not take
  // the focus, which could then stay on the close button of the view's tab.
  if (this->IsRemeshing())
    m_Parent->setFocus();
  else
    m_Controls->selectionWidget->setFocus();
}
