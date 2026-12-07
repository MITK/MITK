/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/


#include <QmitkDataGeneratorBase.h>

#include <QmitkDataGenerationJobBase.h>
#include <mitkDataNode.h>
#include <mitkProperties.h>
#include <mitkImageStatisticsContainerManager.h>

#include <QThreadPool>

QmitkDataGeneratorBase::QmitkDataGeneratorBase(mitk::DataStorage::Pointer storage, QObject* parent)
  : QmitkDataGeneratorBase(parent)
{
  this->SetDataStorage(storage);
}

QmitkDataGeneratorBase::QmitkDataGeneratorBase(QObject* parent): QObject(parent)
{
  m_RecheckTimer.setSingleShot(true);
  m_RecheckTimer.setInterval(250);
  connect(&m_RecheckTimer, &QTimer::timeout, this, [this]() {
    // Auto update may have been switched off while the timer was pending.
    if (m_AutoUpdate)
      this->EnsureRecheckingAndGeneration();
  });
}

QmitkDataGeneratorBase::~QmitkDataGeneratorBase()
{
  auto dataStorage = m_Storage.Lock();
  if (dataStorage.IsNotNull())
  {
    // remove "change node listener" from data storage
    dataStorage->ChangedNodeEvent.RemoveListener(
      mitk::MessageDelegate1<QmitkDataGeneratorBase, const mitk::DataNode*>(this, &QmitkDataGeneratorBase::NodeAddedOrModified));
    dataStorage->RemoveNodeEvent.RemoveListener(
      mitk::MessageDelegate1<QmitkDataGeneratorBase, const mitk::DataNode*>(this, &QmitkDataGeneratorBase::NodeRemoved));
  }
}

mitk::DataStorage::Pointer QmitkDataGeneratorBase::GetDataStorage() const
{
  return m_Storage.Lock();
}

bool QmitkDataGeneratorBase::GetAutoUpdate() const
{
  return m_AutoUpdate;
}

bool QmitkDataGeneratorBase::IsGenerating() const
{
  return m_WIP;
}

void QmitkDataGeneratorBase::SetDataStorage(mitk::DataStorage* storage)
{
  if (storage == m_Storage) return;

  std::lock_guard<std::mutex> mutexguard(m_DataMutex);

  auto oldStorage = m_Storage.Lock();
  if (oldStorage.IsNotNull())
  {
    // remove "change node listener" from old data storage
    oldStorage->ChangedNodeEvent.RemoveListener(
      mitk::MessageDelegate1<QmitkDataGeneratorBase, const mitk::DataNode*>(this, &QmitkDataGeneratorBase::NodeAddedOrModified));
    oldStorage->RemoveNodeEvent.RemoveListener(
      mitk::MessageDelegate1<QmitkDataGeneratorBase, const mitk::DataNode*>(this, &QmitkDataGeneratorBase::NodeRemoved));
  }

  m_Storage = storage;

  auto newStorage = m_Storage.Lock();

  if (newStorage.IsNotNull())
  {
    // add change node listener for new data storage
    newStorage->ChangedNodeEvent.AddListener(
      mitk::MessageDelegate1<QmitkDataGeneratorBase, const mitk::DataNode*>(this, &QmitkDataGeneratorBase::NodeAddedOrModified));
    newStorage->RemoveNodeEvent.AddListener(
      mitk::MessageDelegate1<QmitkDataGeneratorBase, const mitk::DataNode*>(this, &QmitkDataGeneratorBase::NodeRemoved));
  }
}

void QmitkDataGeneratorBase::SetAutoUpdate(bool autoUpdate)
{
  m_AutoUpdate = autoUpdate;
}

void QmitkDataGeneratorBase::OnJobError(const QString& error, const QmitkDataGenerationJobBase* failedJob, mitk::DataNode* placeholderNode) const
{
  // A failed placeholder settles its pair, so the job is not restarted over and over.
  // Its data keeps the modification time: if the inputs changed while the job ran, the
  // placeholder has to stay outdated instead of passing off a stale failure as current.
  auto* placeholder = placeholderNode->GetData();
  placeholder->SetProperty(mitk::STATS_GENERATION_STATUS_PROPERTY_NAME.c_str(), mitk::StringProperty::New(mitk::STATS_GENERATION_STATUS_VALUE_FAILED));

  // The passed error only wraps the message of the job into a generic introduction.
  const auto reason = failedJob->GetLastErrorMessage();
  placeholder->SetProperty(mitk::STATS_GENERATION_FAILURE_REASON_PROPERTY_NAME.c_str(),
    mitk::StringProperty::New(reason.empty() ? error.toStdString() : reason));

  // Only the node itself is observed by the data storage.
  placeholderNode->Modified();

  emit JobError(error, failedJob);

  this->EnsureRecheckingAndGeneration();
}

void QmitkDataGeneratorBase::OnFinalResultsAvailable(JobResultMapType results, const QmitkDataGenerationJobBase *job) const
{
  auto resultnodes = mitk::DataStorage::SetOfObjects::New();

  for (const auto &pos : results)
  {
    auto resultNode = this->PrepareResultForStorage(pos.first, pos.second, job);

    if (resultNode.IsNotNull())
      resultnodes->push_back(resultNode);
  }

  {
    std::lock_guard<std::mutex> mutexguard(m_DataMutex);
    auto storage = m_Storage.Lock();
    if (storage.IsNotNull())
    {
      m_AddingToStorage = true;
      for (auto pos = resultnodes->Begin(); pos != resultnodes->End(); ++pos)
      {
        storage->Add(pos->Value());
      }
      m_AddingToStorage = false;
    }
  }

  if (resultnodes->empty())
  {
    // Not every change of the inputs modifies a node (an undo restores voxels without), so the change that
    // discarded the results may have started no recheck. Delayed as for node changes, so that the discards of an
    // interactive edit still end in a single computation. Runs on the generator's thread, which owns the timer.
    m_RecheckTimer.start();
    return;
  }

  emit NewDataAvailable(resultnodes.GetPointer());
  this->EnsureRecheckingAndGeneration();
}

void QmitkDataGeneratorBase::NodeAddedOrModified(const mitk::DataNode* node)
{
  if (!m_AddingToStorage)
  {
    if (this->ChangedNodeIsRelevant(node))
    {
      // Each change restarts the delay. Changes may arrive from worker threads,
      // and a timer can only be started from its own thread.
      QMetaObject::invokeMethod(&m_RecheckTimer, [this]() { m_RecheckTimer.start(); });
    }
  }
}

void QmitkDataGeneratorBase::NodeRemoved(const mitk::DataNode* node)
{
  const mitk::BaseData::ConstPointer data = node->GetData();

  if (data.IsNull())
    return;

  // Deferred, so that the storage is not modified from within its own remove event. The pointer
  // keeps the data alive, whose identity selects the results to remove.
  QMetaObject::invokeMethod(this, [this, data]() { this->RemoveResultsOfSource(data); }, Qt::QueuedConnection);
}

void QmitkDataGeneratorBase::RemoveResultsOfSource(const mitk::BaseData* /*source*/) const
{
}

void QmitkDataGeneratorBase::EnsureRecheckingAndGeneration() const
{
  m_RestartGeneration = true;
  if (!m_InGenerate)
  {
    this->Generate();
  }
}

bool QmitkDataGeneratorBase::Generate() const
{
  bool everythingValid = false;
  if (m_InGenerate)
  {
    m_RestartGeneration = true;
  }
  else
  {
    m_InGenerate = true;
    m_RestartGeneration = true;
    while (m_RestartGeneration)
    {
      m_RestartGeneration = false;
      everythingValid = DoGenerate();
    }

    m_InGenerate = false;
  }
  return everythingValid;
}

mitk::DataNode::Pointer QmitkDataGeneratorBase::CreateWIPDataNode(mitk::BaseData* dataDummy, const std::string& nodeName)
{
  if (!dataDummy) {
    mitkThrow() << "data is nullptr";
  }

  auto interimResultNode = mitk::DataNode::New();
  interimResultNode->SetProperty("helper object", mitk::BoolProperty::New(true));
  dataDummy->SetProperty(mitk::STATS_GENERATION_STATUS_PROPERTY_NAME.c_str(), mitk::StringProperty::New(mitk::STATS_GENERATION_STATUS_VALUE_PENDING));
  interimResultNode->SetVisibility(false);
  interimResultNode->SetData(dataDummy);
  if (!nodeName.empty())
  {
    interimResultNode->SetName(nodeName);
  }
  return interimResultNode;
}


QmitkDataGeneratorBase::InputPairVectorType QmitkDataGeneratorBase::FilterImageROICombinations(InputPairVectorType&& imageROICombinations) const
{
  std::lock_guard<std::mutex> mutexguard(m_DataMutex);

  InputPairVectorType filteredImageROICombinations;

  auto storage = m_Storage.Lock();
  if (storage.IsNotNull())
  {
    for (auto inputPair : imageROICombinations)
    {
      if (storage->Exists(inputPair.first) && (inputPair.second.IsNull() || storage->Exists(inputPair.second)))
      {
        filteredImageROICombinations.emplace_back(inputPair);
      }
      else
      {
        MITK_DEBUG << "Ignore pair because at least one of the nodes is not in storage. Pair: " << GetPairDescription(inputPair);
      }
    }
  }
  return filteredImageROICombinations;
}

std::string QmitkDataGeneratorBase::GetPairDescription(const InputPairVectorType::value_type& imageAndSeg) const
{
  if (imageAndSeg.second.IsNotNull())
  {
    return imageAndSeg.first->GetName() + " and ROI " + imageAndSeg.second->GetName();
  }
  else
  {
    return imageAndSeg.first->GetName();
  }
}

bool QmitkDataGeneratorBase::DoGenerate() const
{
  auto filteredImageROICombinations = FilterImageROICombinations(this->GetAllImageROICombinations());

  QThreadPool* threadPool = QThreadPool::globalInstance();

  bool everythingValid = true;

  for (const auto& imageAndSeg : filteredImageROICombinations)
  {
    MITK_DEBUG << "checking node " << GetPairDescription(imageAndSeg);

    if (!this->IsValidResultAvailable(imageAndSeg.first.GetPointer(), imageAndSeg.second.GetPointer()))
    {
      this->IndicateFutureResults(imageAndSeg.first.GetPointer(), imageAndSeg.second.GetPointer());

      MITK_DEBUG << "No valid result available. Requesting next necessary job." << imageAndSeg.first->GetName();
      auto nextJob = this->GetNextMissingGenerationJob(imageAndSeg.first.GetPointer(), imageAndSeg.second.GetPointer());

      // Without a placeholder the pair is settled, e.g. because its generation failed.
      if (nextJob.second.IsNotNull())
      {
        if (everythingValid)
        {
          m_WIP = true;
          everythingValid = false;
        }

        //other jobs are pending, nothing has to be done
        if (nextJob.first == nullptr)
        {
          MITK_DEBUG << "Last generation job still running, pass on till job is finished...";
        }
        else
        {
          MITK_DEBUG << "Next generation job started...";
          nextJob.first->setAutoDelete(true);
          nextJob.second->GetData()->SetProperty(mitk::STATS_GENERATION_STATUS_PROPERTY_NAME.c_str(), mitk::StringProperty::New(mitk::STATS_GENERATION_STATUS_VALUE_WORK_IN_PROGRESS));
          connect(nextJob.first, &QmitkDataGenerationJobBase::Error, this,
            [this, placeholderNode = nextJob.second](QString error, const QmitkDataGenerationJobBase* failedJob)
            {
              this->OnJobError(error, failedJob, placeholderNode);
            }, Qt::BlockingQueuedConnection);
          connect(nextJob.first, &QmitkDataGenerationJobBase::ResultsAvailable, this, &QmitkDataGeneratorBase::OnFinalResultsAvailable, Qt::BlockingQueuedConnection);
          emit DataGenerationStarted(imageAndSeg.first.GetPointer(), imageAndSeg.second.GetPointer(), nextJob.first);
          threadPool->start(nextJob.first);
        }

        continue;
      }
    }

    this->RemoveObsoleteDataNodes(imageAndSeg.first.GetPointer(), imageAndSeg.second.GetPointer());
  }

  if (everythingValid && m_WIP)
  {
    m_WIP = false;
    emit GenerationFinished();
  }

  if (everythingValid) m_GenerationTime.Modified();

  return everythingValid;
}
