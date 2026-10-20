/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMappingJob.h>

// Mitk
#include <mitkDataMappingHelper.h>
#include <mitkImageAccessByItk.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkProperties.h>

// Qt
#include <QThreadPool>

#include <mapEvents.h>

QmitkMappingJobSettings::QmitkMappingJobSettings()
{
  m_doGeometryRefinement = false;
  m_MappedName = "";
  m_allowUndefPixels = true;
  m_paddingValue = 0;
  m_allowUnregPixels = true;
  m_errorValue = 0;
  m_InterpolatorType = mitk::ImageMappingInterpolator::Linear;
};

const mitk::Image *QmitkMappingJob::GetInputDataAsImage() const
{
  return dynamic_cast<const mitk::Image *>(m_spInputData.GetPointer());
};

const mitk::PointSet *QmitkMappingJob::GetInputDataAsPointSet() const
{
  return dynamic_cast<const mitk::PointSet *>(m_spInputData.GetPointer());
};

const map::core::RegistrationBase *QmitkMappingJob::GetRegistration() const
{
  const mitk::MAPRegistrationWrapper *wrapper =
    dynamic_cast<const mitk::MAPRegistrationWrapper *>(m_spRegNode->GetData());

  return dynamic_cast<const map::core::RegistrationBase *>(wrapper->GetRegistration());
};

void QmitkMappingJob::OnMapAlgorithmEvent(::itk::Object *, const itk::EventObject &event)
{
  const map::events::AnyMatchPointEvent *pMAPEvent = dynamic_cast<const map::events::AnyMatchPointEvent *>(&event);

  if (pMAPEvent)
  {
    emit AlgorithmInfo(QString::fromStdString(pMAPEvent->getComment()));
  }
}

QmitkMappingJob::QmitkMappingJob(const std::string &taskName)
  : m_Task(std::make_unique<mitk::ProgressTask>(taskName)), m_TaskId(m_Task->GetId())
{
  m_spRefGeometry = nullptr;

  m_spCommand = ::itk::MemberCommand<QmitkMappingJob>::New();
  m_spCommand->SetCallbackFunction(this, &QmitkMappingJob::OnMapAlgorithmEvent);
};

QmitkMappingJob::~QmitkMappingJob(){};

mitk::ProgressTaskId QmitkMappingJob::GetTaskId() const
{
  return m_TaskId;
}

void QmitkMappingJob::run()
{
  m_spMappedData = nullptr;

  mitk::DataMappingSettings settings;
  settings.m_RefineGeometry = m_doGeometryRefinement;
  settings.m_AllowUndefinedPixels = m_allowUndefPixels;
  settings.m_PaddingValue = m_paddingValue;
  settings.m_AllowUnregisteredPixels = m_allowUnregPixels;
  settings.m_ErrorValue = m_errorValue;
  settings.m_Interpolator = m_InterpolatorType;

  const QString errorContext = m_doGeometryRefinement ? QString("refining image geometry") : QString("mapping data");

  const auto* wrapper = dynamic_cast<const mitk::MAPRegistrationWrapper *>(m_spRegNode->GetData());

  try
  {
    {
      std::shared_lock<std::shared_mutex> useLock;

      if (nullptr != wrapper)
      {
        useLock = std::shared_lock<std::shared_mutex>(wrapper->GetUseLock());
      }

      m_spMappedData = mitk::DataMappingHelper::Map(m_spInputData, this->GetRegistration(), m_spRefGeometry, settings);
    }

    if (m_spMappedData.IsNotNull())
    {
      emit MapResultIsAvailable(m_spMappedData, this);
    }
    else
    {
      emit Error(QString("Error when ") + errorContext + QString(". No result was generated."));
    }
  }
  catch (std::exception &e)
  {
    emit Error(QString("Error when ") + errorContext + QString(". Error description: ") + QString::fromLatin1(e.what()));
  }
  catch (...)
  {
    emit Error(QString("Unknown error when ") + errorContext + QString("."));
  }
};
