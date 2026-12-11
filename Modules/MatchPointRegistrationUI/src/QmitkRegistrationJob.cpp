/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkRegistrationJob.h>

#include "QmitkRegistrationRunCount.h"

// Mitk
#include <mitkMAPAlgorithmHelper.h>
#include <mitkImageAccessByItk.h>
#include <mitkImageMappingHelper.h>
#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkMaskedAlgorithmHelper.h>
#include <mitkMatchPointPropertyTags.h>

// Qt
#include <QThreadPool>

// MatchPoint
#include <mapAlgorithmEvents.h>
#include <mapAlgorithmWrapperEvent.h>
#include <mapExceptionObjectMacros.h>
#include <mapImageRegistrationAlgorithmInterface.h>
#include <mapRegistrationAlgorithmInterface.h>
#include <mapStoppableAlgorithmInterface.h>

#include <algorithm>

namespace
{
  using StoppableAlgorithmType = ::map::algorithm::facet::StoppableAlgorithmInterface;

  std::atomic<std::size_t> LiveRunCount{0};

  bool IsStoppable(const map::algorithm::RegistrationAlgorithmBase* algorithm)
  {
    const auto* stoppable = dynamic_cast<const StoppableAlgorithmType*>(algorithm);
    return nullptr != stoppable && stoppable->isStoppable();
  }
}

void QmitkRegistrationRunCount::Increase()
{
  ++LiveRunCount;
}

void QmitkRegistrationRunCount::Decrease()
{
  --LiveRunCount;
}

std::size_t QmitkRegistrationJob::GetLiveRunCount()
{
  return LiveRunCount;
}

mitk::ProgressTaskId QmitkRegistrationJob::GetTaskId() const
{
  return m_TaskId;
}

bool QmitkRegistrationJob::IsCanceledBeforeResult() const
{
  return m_CanceledBeforeResult;
}

std::string QmitkRegistrationJob::GetCancelOrigin() const
{
  return nullptr != m_Task ? m_Task->GetCancelOrigin() : std::string();
}

QmitkRegistrationJob::RunProgress QmitkRegistrationJob::GetRunProgress() const
{
  std::lock_guard<std::mutex> lock(m_ReportMutex);
  return m_RunProgress;
}

std::string QmitkRegistrationJob::GetStopCondition() const
{
  std::lock_guard<std::mutex> lock(m_ReportMutex);
  return m_StopCondition;
}

void QmitkRegistrationJob::UpdateTask()
{
  const auto* iterative = dynamic_cast<const IIterativeAlgorithm*>(m_spLoadedAlgorithm.GetPointer());
  const auto* multiRes = dynamic_cast<const IMultiResAlgorithm*>(m_spLoadedAlgorithm.GetPointer());
  const bool hasLevels = nullptr != multiRes && multiRes->hasLevelCount();

  // The maximum iterations are final only once the algorithm runs: parameters set through
  // its meta properties take effect when the registration starts.
  if (mitk::ProgressTask::Indeterminate == m_Task->GetStepsToDo() && nullptr != iterative &&
      iterative->hasMaxIterationCount())
  {
    m_IterationsPerLevel = iterative->getMaxIterations();
    const unsigned long levels = hasLevels ? multiRes->getResolutionLevels() : 1;
    m_Task->AddStepsToDo(static_cast<unsigned int>(levels * m_IterationsPerLevel));
  }

  RunProgress progress;

  if (hasLevels)
  {
    progress.m_Level = multiRes->getCurrentLevel() + 1;
    progress.m_Levels = multiRes->getResolutionLevels();
  }

  if (nullptr != iterative && iterative->hasIterationCount())
    progress.m_Iteration = iterative->getCurrentIteration();

  if (nullptr != iterative && iterative->hasMaxIterationCount())
    progress.m_MaxIterations = iterative->getMaxIterations();

  if (const auto steps = m_Task->GetStepsToDo(); mitk::ProgressTask::Indeterminate != steps)
  {
    const unsigned long level = hasLevels ? multiRes->getCurrentLevel() : 0;
    const unsigned long iteration = iterative->hasIterationCount() ? iterative->getCurrentIteration() : 0;
    const auto done = std::min<unsigned long>(level * m_IterationsPerLevel + iteration, steps);
    m_Task->SetProgress(static_cast<unsigned int>(done));
    progress.m_Fraction = static_cast<double>(done) / steps;
  }

  {
    std::lock_guard<std::mutex> lock(m_ReportMutex);
    m_RunProgress = progress;
  }

  if (!m_StopRequested && m_Task->IsCancelRequested())
  {
    m_StopRequested = true;

    if (auto* stoppable = dynamic_cast<StoppableAlgorithmType*>(m_spLoadedAlgorithm.GetPointer());
        nullptr != stoppable)
    {
      stoppable->stopAlgorithm();
    }
  }
}

const mitk::Image *QmitkRegistrationJob::GetTargetDataAsImage() const
{
  return dynamic_cast<const mitk::Image *>(m_spTargetData.GetPointer());
}

const mitk::Image *QmitkRegistrationJob::GetMovingDataAsImage() const
{
  return dynamic_cast<const mitk::Image *>(m_spMovingData.GetPointer());
}

const map::algorithm::RegistrationAlgorithmBase *QmitkRegistrationJob::GetLoadedAlgorithm() const
{
  return m_spLoadedAlgorithm;
}

void QmitkRegistrationJob::OnMapAlgorithmEvent(::itk::Object *, const itk::EventObject &event)
{
  const map::events::AlgorithmEvent *pAlgEvent = dynamic_cast<const map::events::AlgorithmEvent *>(&event);
  const map::events::AlgorithmIterationEvent *pIterationEvent =
    dynamic_cast<const map::events::AlgorithmIterationEvent *>(&event);
  const map::events::AlgorithmWrapperEvent *pWrapEvent =
    dynamic_cast<const map::events::AlgorithmWrapperEvent *>(&event);
  const map::events::AlgorithmResolutionLevelEvent *pLevelEvent =
    dynamic_cast<const map::events::AlgorithmResolutionLevelEvent *>(&event);

  const map::events::InitializingAlgorithmEvent *pInitEvent =
    dynamic_cast<const map::events::InitializingAlgorithmEvent *>(&event);
  const map::events::StartingAlgorithmEvent *pStartEvent =
    dynamic_cast<const map::events::StartingAlgorithmEvent *>(&event);
  const map::events::StoppingAlgorithmEvent *pStoppingEvent =
    dynamic_cast<const map::events::StoppingAlgorithmEvent *>(&event);
  const map::events::StoppedAlgorithmEvent *pStoppedEvent =
    dynamic_cast<const map::events::StoppedAlgorithmEvent *>(&event);
  const map::events::FinalizingAlgorithmEvent *pFinalizingEvent =
    dynamic_cast<const map::events::FinalizingAlgorithmEvent *>(&event);
  const map::events::FinalizedAlgorithmEvent *pFinalizedEvent =
    dynamic_cast<const map::events::FinalizedAlgorithmEvent *>(&event);

  if (pInitEvent)
  {
    emit AlgorithmStatusChanged(QString("Initializing algorithm ..."));
  }
  else if (pStartEvent)
  {
    emit AlgorithmStatusChanged(QString("Starting algorithm ..."));
  }
  else if (pStoppingEvent)
  {
    emit AlgorithmStatusChanged(QString("Stopping algorithm ..."));
  }
  else if (pStoppedEvent)
  {
    {
      std::lock_guard<std::mutex> lock(m_ReportMutex);
      m_StopCondition = pStoppedEvent->getComment();
    }

    emit AlgorithmStatusChanged(QString("Stopped algorithm ..."));

    if (!pStoppedEvent->getComment().empty())
    {
      emit AlgorithmInfo(QString("Stopping condition: ") + QString::fromStdString(pStoppedEvent->getComment()));
    }
  }
  else if (pFinalizingEvent)
  {
    emit AlgorithmStatusChanged(QString("Finalizing algorithm and results ..."));
  }
  else if (pFinalizedEvent)
  {
    emit AlgorithmStatusChanged(QString("Finalized algorithm ..."));
  }
  else if (pIterationEvent)
  {
    const IIterativeAlgorithm *pIterative =
      dynamic_cast<const IIterativeAlgorithm *>(this->m_spLoadedAlgorithm.GetPointer());

    map::algorithm::facet::IterativeAlgorithmInterface::IterationCountType count = 0;
    bool hasCount = false;

    if (pIterative && pIterative->hasIterationCount())
    {
      hasCount = true;
      count = pIterative->getCurrentIteration();
    }

    this->UpdateTask();

    emit AlgorithmIterated(QString::fromStdString(pIterationEvent->getComment()), hasCount, count);
  }
  else if (pLevelEvent)
  {
    const IMultiResAlgorithm *pResAlg =
      dynamic_cast<const IMultiResAlgorithm *>(this->m_spLoadedAlgorithm.GetPointer());

    map::algorithm::facet::MultiResRegistrationAlgorithmInterface::ResolutionLevelCountType count = 0;
    bool hasCount = false;
    QString info = QString::fromStdString(pLevelEvent->getComment());

    if (pResAlg && pResAlg->hasLevelCount())
    {
      count = pResAlg->getCurrentLevel() + 1;
      hasCount = true;
      info = QString("Level #") + QString::number(pResAlg->getCurrentLevel() + 1) + QString(" ") + info;
    }

    this->UpdateTask();

    emit LevelChanged(info, hasCount, count);
  }
  else if (pAlgEvent && !pWrapEvent)
  {
    emit AlgorithmInfo(QString::fromStdString(pAlgEvent->getComment()));
  }
}

QmitkRegistrationJob::QmitkRegistrationJob(map::algorithm::RegistrationAlgorithmBase *pAlgorithm,
                                           const std::string &taskName)
  : m_Task(std::make_unique<mitk::ProgressTask>(taskName, mitk::ProgressTask::Indeterminate, IsStoppable(pAlgorithm))),
    m_TaskId(m_Task->GetId()),
    m_CanceledBeforeResult(false),
    m_StopRequested(false),
    m_IterationsPerLevel(0)
{
  QmitkRegistrationRunCount::Increase();

  m_MapEntity = false;
  m_StoreReg = false;
  m_ErrorOccured = false;
  m_spLoadedAlgorithm = pAlgorithm;
  m_JobName = "Unnamed RegJob";

  m_spTargetMask = nullptr;
  m_spMovingMask = nullptr;

  m_spCommand = ::itk::MemberCommand<QmitkRegistrationJob>::New();
  m_spCommand->SetCallbackFunction(this, &QmitkRegistrationJob::OnMapAlgorithmEvent);
  m_ObserverID = m_spLoadedAlgorithm->AddObserver(::map::events::AlgorithmEvent(), m_spCommand);
}

QmitkRegistrationJob::~QmitkRegistrationJob()
{
  m_spLoadedAlgorithm->RemoveObserver(m_ObserverID);
  QmitkRegistrationRunCount::Decrease();
}

void QmitkRegistrationJob::run()
{
  if (m_Task->IsCancelRequested())
  {
    m_CanceledBeforeResult = true;
    emit Finished();
    return;
  }

  try
  {
    mitk::MAPAlgorithmHelper helper(m_spLoadedAlgorithm);
    mitk::MaskedAlgorithmHelper maskedHelper(m_spLoadedAlgorithm);

    //*@TODO Data Check and failure handle
    helper.SetData(this->m_spMovingData, this->m_spTargetData);
    maskedHelper.SetMasks(this->m_spMovingMask, this->m_spTargetMask);

    // Read before the run, so that the registration stores the values the run started with,
    // whatever the algorithm does with its parameters while it runs.
    std::map<std::string, mitk::BaseProperty::Pointer> parameters;
    if (const auto* metaAlgorithm = dynamic_cast<const mitk::MAPAlgorithmParameterHelper::AlgorithmType*>(m_spLoadedAlgorithm.GetPointer());
        nullptr != metaAlgorithm)
    {
      parameters = mitk::MAPAlgorithmParameterHelper::GetParameterValues(*metaAlgorithm);
    }

    // perform registration
    m_spResultRegistration = helper.GetRegistration();
    m_CanceledBeforeResult = m_Task->IsCancelRequested();

    if (m_spResultRegistration.IsNull())
    {
      emit Error(QString("Error. No registration was determined. No results to store."));
    }
    else if (m_CanceledBeforeResult)
    {
      // The algorithm hears of a cancel only at its next iteration or level event, so a cancel after
      // the last one still leaves a registration. The cancel discards it all the same.
      emit AlgorithmInfo(QString("The run was canceled; its registration is discarded."));
    }
    else
    {
      auto spRegWrapper = mitk::MAPRegistrationWrapper::New(m_spResultRegistration);
      mitk::MAPAlgorithmParameterHelper::SetStoredParameterValues(*spRegWrapper, parameters);

      emit RegResultIsAvailable(spRegWrapper, this);
    }
  }
  catch (::std::exception &e)
  {
    emit Error(QString("Error while registering data. Details: ") + QString::fromLatin1(e.what()));
  }
  catch (...)
  {
    emit Error(QString("Unknown error when registering data."));
  }

  emit Finished();
}
