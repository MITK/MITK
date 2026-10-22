/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackCase.h>

#include <mitkLongiTrackExceptions.h>

#include <mitkDICOMSegmentationPropertyHelper.h>
#include <mitkIOUtil.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkNodePredicateDataProperty.h>
#include <mitkNodePredicateDataType.h>
#include <mitkProperties.h>
#include <mitkPropertyNameHelper.h>
#include <mitkSceneIO.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>

#include <algorithm>
#include <limits>
#include <map>
#include <set>

namespace
{
  const std::string CaseUIDKey = "org.mitk.longitrack.caseUID";
  const std::string TaskIndexKey = "org.mitk.longitrack.taskIndex";
  const std::string NextLesionNumberKey = "org.mitk.longitrack.nextLesionNumber";

  const mitk::MultiLabelSegmentation::GroupIndexType LesionGroup = 0;

  // A third of a label's default opacity of 0.6: still visible, but plainly not current.
  constexpr float StaleMaskOpacity = 0.2f;

  /** YYYYMMDD, or empty. The Study Date may be empty by the DICOM standard, so the image's other dates stand in. */
  std::string ReadDate(const mitk::DataNode* imageNode)
  {
    const auto* data = imageNode->GetData();
    if (nullptr == data)
      return {};

    // Study, Series, Acquisition and Content Date.
    for (const unsigned int element : { 0x0020u, 0x0021u, 0x0022u, 0x0023u })
    {
      std::string date;
      if (!mitk::GetDICOMPropertyValue(0x0008, element, data->GetPropertyList(), date))
        continue;

      date.erase(0, date.find_first_not_of(' '));
      date.erase(date.find_last_not_of(' ') + 1);
      if (8 == date.size())
        return date;
    }

    return {};
  }

  std::string TaskName(std::size_t timepoint)
  {
    return "TP" + std::to_string(timepoint + 1);
  }

  std::string LesionName(unsigned int number)
  {
    return "Lesion " + std::to_string(number);
  }

  fs::path ScenePath(unsigned int number)
  {
    return fs::path("images") / (std::to_string(number) + ".mitk");
  }

  fs::path ResultPath(unsigned int number)
  {
    return fs::path("results") / (std::to_string(number) + ".nrrd");
  }

  /** The image alone, on a node of its own: the scene keeps the image's data
   *  properties, such as its DICOM tags, but none of the views' node properties. */
  mitk::SegmentationTaskList::Task::Scene WriteImageScene(const mitk::DataNode* imageNode, const fs::path& directory,
    unsigned int number)
  {
    auto node = mitk::DataNode::New();
    node->SetName(imageNode->GetName().empty() ? TaskName(number - 1) : imageNode->GetName());
    node->SetData(imageNode->GetData());

    auto storage = mitk::StandaloneDataStorage::New();
    storage->Add(node);

    const auto path = directory / ScenePath(number);
    if (!mitk::SceneIO::New()->SaveScene(storage->GetAll(), storage, path.string()))
      mitkThrowException(mitk::LongiTrack::Exception) << "The image \"" << node->GetName() << "\" could not be written to " << path.string() << ".";

    return { ScenePath(number), node->GetName(), {} };
  }

  void ValidateImages(const mitk::DataStorage* storage, const std::vector<mitk::DataNode*>& imageNodes)
  {
    std::set<const mitk::DataNode*> seen;

    for (const auto* node : imageNodes)
    {
      if (!mitk::LongiTrack::Case::IsValidTimepointImage(node))
        mitkThrowException(mitk::LongiTrack::InvalidCaseException) << "Every timepoint must be a 3D image with one time step.";

      if (!seen.insert(node).second)
        mitkThrowException(mitk::LongiTrack::InvalidCaseException) << "The image \"" << node->GetName() << "\" is part of the case twice.";

      if (!storage->Exists(node))
        mitkThrowException(mitk::LongiTrack::InvalidCaseException) << "The image \"" << node->GetName() << "\" is not in the data storage.";
    }
  }
}

std::unique_ptr<mitk::LongiTrack::Case> mitk::LongiTrack::Case::Create(DataStorage* storage,
  const std::vector<DataNode*>& imageNodes, const std::string& name)
{
  if (nullptr == storage)
    mitkThrowException(InvalidCaseException) << "A case needs a data storage.";

  if (imageNodes.size() < 2)
    mitkThrowException(InvalidCaseException) << "A case needs at least two timepoints.";

  ValidateImages(storage, imageNodes);

  auto taskList = SegmentationTaskList::New();
  taskList->SetProperty("name", StringProperty::New(name));
  taskList->SetProperty(CaseUIDKey, StringProperty::New(DICOMSegmentationPropertyHelper::MintSyntheticUID("longitrack-case")));
  taskList->SetProperty(NextLesionNumberKey, IntProperty::New(1));

  auto taskListNode = DataNode::New();
  taskListNode->SetName(name);
  taskListNode->SetData(taskList);
  taskListNode->SetBoolProperty("helper object", true);
  storage->Add(taskListNode);

  std::unique_ptr<Case> result(new Case(storage, taskListNode));

  for (auto* imageNode : imageNodes)
    result->AddTimepoint(imageNode);

  return result;
}

std::unique_ptr<mitk::LongiTrack::Case> mitk::LongiTrack::Case::Open(DataStorage* storage, DataNode* taskListNode)
{
  if (nullptr == storage || !IsCaseNode(taskListNode))
    mitkThrowException(InvalidCaseException) << "The node is not a LongiTrack case.";

  std::unique_ptr<Case> result(new Case(storage, taskListNode));
  const auto numberOfTasks = result->GetTaskList()->GetNumberOfTasks();

  auto isCaseSegmentation = NodePredicateDataProperty::New(CaseUIDKey.c_str(), StringProperty::New(result->GetUID()));
  std::map<int, DataNode::Pointer> segmentationsByTask;

  const auto caseNodes = storage->GetSubset(isCaseSegmentation);

  for (const auto& node : *caseNodes)
  {
    if (node == taskListNode)
      continue;

    // A project loaded twice would otherwise give two task lists the same segmentations.
    if (IsCaseNode(node))
      mitkThrowException(InvalidCaseException) << "The case \"" << taskListNode->GetName() << "\" is open already.";

    int taskIndex = -1;
    const auto* segmentation = dynamic_cast<MultiLabelSegmentation*>(node->GetData());

    if (nullptr == segmentation || !segmentation->GetPropertyList()->GetIntProperty(TaskIndexKey.c_str(), taskIndex))
      mitkThrowException(InvalidCaseException) << "The case node \"" << node->GetName() << "\" is no LongiTrack segmentation.";

    if (!segmentationsByTask.emplace(taskIndex, node).second)
      mitkThrowException(InvalidCaseException) << "The case has two segmentations for task " << taskIndex << ".";
  }

  for (std::size_t task = 0; task < numberOfTasks; ++task)
  {
    const auto iter = segmentationsByTask.find(static_cast<int>(task));
    if (segmentationsByTask.end() == iter)
      mitkThrowException(InvalidCaseException) << "The case has no segmentation for task " << task << ".";

    const auto parents = storage->GetSources(iter->second, nullptr, true);
    if (1 != parents->Size() || !IsValidTimepointImage(parents->front()))
      mitkThrowException(InvalidCaseException) << "The segmentation for task " << task << " is not the child of a 3D image with one time step.";

    result->m_ImageNodes.push_back(parents->front());
    result->m_SegmentationNodes.push_back(iter->second);
  }

  if (segmentationsByTask.size() != numberOfTasks)
    mitkThrowException(InvalidCaseException) << "The case has segmentations for tasks it does not contain.";

  if (result->GetWorkingDirectory().has_value())
    result->MarkSaved();

  return result;
}

std::unique_ptr<mitk::LongiTrack::Case> mitk::LongiTrack::Case::OpenFile(DataStorage* storage, const fs::path& caseFile)
{
  if (nullptr == storage)
    mitkThrowException(InvalidCaseException) << "A case needs a data storage.";

  const auto taskListNodes = storage->GetSubset(TNodePredicateDataType<SegmentationTaskList>::New());
  for (const auto& node : *taskListNodes)
  {
    const auto location = static_cast<const SegmentationTaskList*>(node->GetData())->GetInputLocation();
    std::error_code error;
    if (!location.empty() && fs::equivalent(location, caseFile, error))
      mitkThrowException(InvalidCaseException) << "The case " << caseFile.string() << " is open already.";
  }

  SegmentationTaskList::Pointer taskList;
  try
  {
    taskList = IOUtil::Load<SegmentationTaskList>(caseFile.string());
  }
  catch (const mitk::Exception& e)
  {
    mitkThrowException(InvalidCaseException) << "The case " << caseFile.string() << " cannot be read: " << e.GetDescription();
  }

  if (taskList.IsNull())
    mitkThrowException(InvalidCaseException) << caseFile.string() << " is no segmentation task list.";

  if (taskList->GetNumberOfTasks() < 2)
    mitkThrowException(InvalidCaseException) << "A case needs at least two timepoints.";

  const auto uid = StringProperty::New(DICOMSegmentationPropertyHelper::MintSyntheticUID("longitrack-case"));
  std::vector<DataNode::Pointer> added;
  Label::PixelType highestLesionNumber = 0;

  try
  {
    for (std::size_t task = 0; task < taskList->GetNumberOfTasks(); ++task)
    {
      if (!taskList->HasScene(task))
        mitkThrowException(InvalidCaseException) << "Task " << task << " of " << caseFile.string() << " names no scene.";

      const auto& scene = taskList->GetScene(task);
      const auto sceneStorage = SceneIO::New()->LoadScene(taskList->GetAbsolutePath(scene.Path).string());
      auto imageNode = sceneStorage->GetNamedNode(scene.Image);

      if (!IsValidTimepointImage(imageNode))
        mitkThrowException(InvalidCaseException) << "The scene of task " << task << " holds no 3D image with one time step named \"" << scene.Image << "\".";

      storage->Add(imageNode);
      added.push_back(imageNode);

      const auto* image = static_cast<const Image*>(imageNode->GetData());
      const auto resultPath = taskList->GetAbsolutePath(taskList->GetResult(task));
      MultiLabelSegmentation::Pointer segmentation;

      if (fs::exists(resultPath))
      {
        segmentation = IOUtil::Load<MultiLabelSegmentation>(resultPath.string());
        if (segmentation.IsNull())
          mitkThrowException(InvalidCaseException) << "The result of task " << task << " is no segmentation.";
      }
      else
      {
        segmentation = MultiLabelSegmentation::New();
        segmentation->Initialize(image);
      }

      LabelSetImageHelper::SetupDerivedSegmentation(segmentation, image);
      segmentation->SetProperty(CaseUIDKey, uid);
      segmentation->SetProperty(TaskIndexKey, IntProperty::New(static_cast<int>(task)));

      for (const auto& label : segmentation->GetLabels())
      {
        if (HasLesionEntry(label))
          highestLesionNumber = std::max(highestLesionNumber, label->GetValue());
      }

      auto segmentationNode = LabelSetImageHelper::CreateEmptySegmentationNode(imageNode->GetName() + " LongiTrack");
      segmentationNode->SetData(segmentation);
      storage->Add(segmentationNode, imageNode);
      added.push_back(segmentationNode);
    }

    taskList->SetProperty(CaseUIDKey, uid);
    taskList->SetProperty(NextLesionNumberKey, IntProperty::New(highestLesionNumber + 1));

    // The writer requires a name, which a hand-made file may lack.
    if (taskList->GetProperty("name").IsNull())
      taskList->SetProperty("name", StringProperty::New(caseFile.parent_path().filename().string()));

    auto taskListNode = DataNode::New();
    taskListNode->SetName(taskList->GetProperty("name")->GetValueAsString());
    taskListNode->SetData(taskList);
    storage->Add(taskListNode);
    added.push_back(taskListNode);

    auto aCase = Open(storage, taskListNode);
    for (const auto& imageNode : aCase->m_ImageNodes)
      aCase->m_LoadedImages.insert(imageNode);

    return aCase;
  }
  catch (...)
  {
    for (const auto& node : added)
      storage->Remove(node);

    throw;
  }
}

bool mitk::LongiTrack::Case::IsCaseNode(const DataNode* node)
{
  return nullptr != node && nullptr != dynamic_cast<const SegmentationTaskList*>(node->GetData()) &&
    node->GetData()->GetProperty(CaseUIDKey.c_str()).IsNotNull();
}

bool mitk::LongiTrack::Case::IsValidTimepointImage(const DataNode* node)
{
  if (nullptr == node)
    return false;

  const auto* image = dynamic_cast<const Image*>(node->GetData());

  // A segmentation is an image, too, but never a timepoint.
  return nullptr != image && nullptr == dynamic_cast<const MultiLabelSegmentation*>(image) &&
    3 == image->GetDimension() && 1 == image->GetTimeSteps();
}

std::vector<mitk::DataNode*> mitk::LongiTrack::Case::OrderByDate(std::vector<DataNode*> imageNodes)
{
  const bool everyImageHasDate = std::all_of(imageNodes.begin(), imageNodes.end(),
    [](const DataNode* node) { return nullptr != node && !ReadDate(node).empty(); });

  if (everyImageHasDate)
  {
    // DICOM dates are YYYYMMDD, so their string order is their chronological order.
    std::stable_sort(imageNodes.begin(), imageNodes.end(),
      [](const DataNode* a, const DataNode* b) { return ReadDate(a) < ReadDate(b); });
  }

  return imageNodes;
}

mitk::LongiTrack::Case::Case(DataStorage* storage, DataNode* taskListNode)
  : m_DataStorage(storage),
    m_TaskListNode(taskListNode)
{
}

mitk::LongiTrack::Case::~Case() = default;

mitk::DataStorage* mitk::LongiTrack::Case::GetDataStorage() const
{
  return m_DataStorage;
}

mitk::DataNode* mitk::LongiTrack::Case::GetTaskListNode() const
{
  return m_TaskListNode;
}

std::string mitk::LongiTrack::Case::GetUID() const
{
  return this->GetTaskList()->GetProperty(CaseUIDKey.c_str())->GetValueAsString();
}

std::size_t mitk::LongiTrack::Case::GetNumberOfTimepoints() const
{
  return m_ImageNodes.size();
}

std::size_t mitk::LongiTrack::Case::GetNumberOfPairs() const
{
  return m_ImageNodes.size() - 1;
}

mitk::DataNode* mitk::LongiTrack::Case::GetImageNode(std::size_t timepoint) const
{
  this->EnsureTimepoint(timepoint);
  return m_ImageNodes[timepoint];
}

mitk::DataNode* mitk::LongiTrack::Case::GetSegmentationNode(std::size_t timepoint) const
{
  this->EnsureTimepoint(timepoint);
  return m_SegmentationNodes[timepoint];
}

mitk::MultiLabelSegmentation* mitk::LongiTrack::Case::GetSegmentation(std::size_t timepoint) const
{
  return static_cast<MultiLabelSegmentation*>(this->GetSegmentationNode(timepoint)->GetData());
}

std::string mitk::LongiTrack::Case::GetDate(std::size_t timepoint) const
{
  const auto date = ReadDate(this->GetImageNode(timepoint));
  return date.empty() ? date : date.substr(0, 4) + "-" + date.substr(4, 2) + "-" + date.substr(6, 2);
}

std::string mitk::LongiTrack::Case::GetDisplayName(std::size_t timepoint) const
{
  const auto date = this->GetDate(timepoint);
  return date.empty() ? this->GetImageNode(timepoint)->GetName() : date;
}

std::string mitk::LongiTrack::Case::GetTimepointLabel(std::size_t timepoint) const
{
  return TaskName(timepoint) + " (" + this->GetDisplayName(timepoint) + ")";
}

std::vector<mitk::DataNode*> mitk::LongiTrack::Case::GetNodes() const
{
  std::vector<DataNode*> nodes = { m_TaskListNode };

  for (std::size_t timepoint = 0; timepoint < m_ImageNodes.size(); ++timepoint)
  {
    nodes.push_back(m_ImageNodes[timepoint]);
    nodes.push_back(m_SegmentationNodes[timepoint]);
  }

  return nodes;
}

std::vector<mitk::DataNode*> mitk::LongiTrack::Case::GetOwnNodes() const
{
  std::vector<DataNode*> nodes(m_SegmentationNodes.begin(), m_SegmentationNodes.end());

  for (const auto& imageNode : m_ImageNodes)
  {
    if (m_LoadedImages.count(imageNode) > 0)
      nodes.push_back(imageNode);
  }

  nodes.push_back(m_TaskListNode);
  return nodes;
}

std::optional<fs::path> mitk::LongiTrack::Case::GetWorkingDirectory() const
{
  const auto location = this->GetTaskList()->GetInputLocation();
  if (location.empty())
    return std::nullopt;

  return location.parent_path();
}

void mitk::LongiTrack::Case::SetWorkingDirectory(const fs::path& directory)
{
  this->EnsureNotBusy();

  if (this->GetWorkingDirectory().has_value())
    mitkThrowException(InvalidActionException) << "The case has a working directory already.";

  const bool existed = fs::exists(directory);
  if (existed && (!fs::is_directory(directory) || !fs::is_empty(directory)))
    mitkThrowException(InvalidActionException) << "The working directory must be a new or empty folder: " << directory.string();

  SegmentationTaskList::Pointer written;

  try
  {
    fs::create_directories(directory / "images");
    fs::create_directories(directory / "results");

    auto taskList = SegmentationTaskList::New();
    taskList->SetProperty("name", StringProperty::New(this->GetTaskList()->GetProperty("name")->GetValueAsString()));

    for (std::size_t timepoint = 0; timepoint < m_ImageNodes.size(); ++timepoint)
    {
      const auto number = static_cast<unsigned int>(timepoint + 1);

      SegmentationTaskList::Task task;
      task.SetName(TaskName(timepoint));
      task.SetScene(WriteImageScene(m_ImageNodes[timepoint], directory, number));
      task.SetResult(ResultPath(number));
      taskList->AddTask(task);
    }

    const auto caseFile = directory / CaseFileName;
    IOUtil::Save(taskList, caseFile.string());

    // Only a list read from its file resolves the results against the
    // working directory; SaveTask on the list written would write relative
    // to the process's working directory.
    written = IOUtil::Load<SegmentationTaskList>(caseFile.string());
    if (written.IsNull())
      mitkThrowException(Exception) << caseFile.string() << " does not read back as a task list.";

    for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
      written->SaveTask(timepoint, this->GetSegmentation(timepoint));
  }
  catch (const std::exception& e)
  {
    std::error_code error;
    if (existed)
    {
      for (const auto& entry : fs::directory_iterator(directory, error))
        fs::remove_all(entry.path(), error);
    }
    else
    {
      fs::remove_all(directory, error);
    }

    mitkThrowException(Exception) << "The case could not be written to " << directory.string() << ": " << e.what();
  }

  written->SetProperty(CaseUIDKey, this->GetTaskList()->GetProperty(CaseUIDKey.c_str()));
  written->SetProperty(NextLesionNumberKey, this->GetTaskList()->GetProperty(NextLesionNumberKey.c_str()));
  m_TaskListNode->SetData(written);
  m_TaskListNode->SetBoolProperty("helper object", false);
  this->MarkSaved();
}

void mitk::LongiTrack::Case::Save()
{
  this->EnsureNotBusy();

  const auto directory = this->GetWorkingDirectory();
  if (!directory.has_value())
    mitkThrowException(InvalidActionException) << "The case has no working directory yet.";

  IOUtil::Save(this->GetTaskList(), (*directory / CaseFileName).string());

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    const bool saved = timepoint < m_SavedState.size() && m_SavedState[timepoint].first == m_SegmentationNodes[timepoint] &&
      m_SavedState[timepoint].second == this->GetModificationStamp(timepoint);

    if (!saved)
      this->GetTaskList()->SaveTask(timepoint, this->GetSegmentation(timepoint));
  }

  this->MarkSaved();
}

bool mitk::LongiTrack::Case::HasUnsavedChanges() const
{
  if (!this->GetWorkingDirectory().has_value() || m_SavedState.size() != m_SegmentationNodes.size())
    return true;

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    if (m_SavedState[timepoint].first != m_SegmentationNodes[timepoint] ||
        m_SavedState[timepoint].second != this->GetModificationStamp(timepoint))
      return true;
  }

  return false;
}

itk::ModifiedTimeType mitk::LongiTrack::Case::GetModificationStamp(std::size_t timepoint) const
{
  // A label catches up with its changed records only when its time is read
  // (PropertyList::GetMTime() modifies it then), and that modifies the
  // segmentation, too. So the labels come first, and the segmentation's
  // time, which covers its group images, last.
  const auto* segmentation = this->GetSegmentation(timepoint);
  itk::ModifiedTimeType stamp = 0;

  for (const auto& label : segmentation->GetLabels())
    stamp = std::max(stamp, label->GetMTime());

  return std::max(stamp, segmentation->GetMTime());
}

void mitk::LongiTrack::Case::MarkSaved()
{
  m_SavedState.clear();

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
    m_SavedState.emplace_back(m_SegmentationNodes[timepoint], this->GetModificationStamp(timepoint));
}

bool mitk::LongiTrack::Case::CanReorder() const
{
  int nextLesionNumber = 0;
  this->GetTaskList()->GetPropertyList()->GetIntProperty(NextLesionNumberKey.c_str(), nextLesionNumber);
  return 1 == nextLesionNumber;
}

void mitk::LongiTrack::Case::Reorder(const std::vector<std::size_t>& order)
{
  this->EnsureNotBusy();

  if (!this->CanReorder())
    mitkThrowException(InvalidActionException) << "Timepoints cannot be reordered once a lesion was prompted.";

  auto sorted = order;
  std::sort(sorted.begin(), sorted.end());
  bool isPermutation = sorted.size() == m_ImageNodes.size();
  for (std::size_t i = 0; isPermutation && i < sorted.size(); ++i)
    isPermutation = sorted[i] == i;

  if (!isPermutation)
    mitkThrowException(InvalidActionException) << "The new order is not a permutation of the timepoints.";

  std::vector<DataNode::Pointer> imageNodes;
  std::vector<DataNode::Pointer> segmentationNodes;
  std::vector<SegmentationTaskList::Task> tasks;

  for (const auto oldIndex : order)
  {
    imageNodes.push_back(m_ImageNodes[oldIndex]);
    segmentationNodes.push_back(m_SegmentationNodes[oldIndex]);
    tasks.push_back(*this->GetTaskList()->GetTask(oldIndex));
  }

  m_ImageNodes = imageNodes;
  m_SegmentationNodes = segmentationNodes;

  // A saved timepoint keeps its files.
  for (std::size_t timepoint = 0; timepoint < tasks.size(); ++timepoint)
    *this->GetTaskList()->GetTask(timepoint) = tasks[timepoint];

  this->UpdateTaskIndices();

  emit TimepointsChanged();
  emit Changed();
}

void mitk::LongiTrack::Case::AppendTimepoint(DataNode* imageNode)
{
  this->EnsureNotBusy();

  auto imageNodes = std::vector<DataNode*>(m_ImageNodes.begin(), m_ImageNodes.end());
  imageNodes.push_back(imageNode);
  ValidateImages(m_DataStorage, imageNodes);

  // In a saved case the task must name its files at once, and the image is
  // written first, so that a failure leaves the case as it was. The result
  // follows with the next Save().
  std::optional<SegmentationTaskList::Task::Scene> scene;
  unsigned int number = static_cast<unsigned int>(m_ImageNodes.size() + 1);

  if (const auto directory = this->GetWorkingDirectory(); directory.has_value())
  {
    while (fs::exists(*directory / ScenePath(number)) || fs::exists(*directory / ResultPath(number)))
      ++number;

    scene = WriteImageScene(imageNode, *directory, number);
  }

  this->AddTimepoint(imageNode);

  if (scene.has_value())
  {
    auto* task = this->GetTaskList()->GetTask(m_ImageNodes.size() - 1);
    task->SetScene(*scene);
    task->SetResult(ResultPath(number));
  }

  emit TimepointsChanged();
  emit Changed();
}

void mitk::LongiTrack::Case::AddTimepoint(DataNode* imageNode)
{
  const auto timepoint = m_ImageNodes.size();
  const auto* image = static_cast<const Image*>(imageNode->GetData());

  SegmentationTaskList::Task task;
  task.SetName(TaskName(timepoint));
  this->GetTaskList()->AddTask(task);

  auto segmentationNode = LabelSetImageHelper::CreateNewSegmentationNode(imageNode, image,
    imageNode->GetName() + " LongiTrack", m_DataStorage);

  auto* segmentation = static_cast<MultiLabelSegmentation*>(segmentationNode->GetData());
  segmentation->SetProperty(CaseUIDKey, StringProperty::New(this->GetUID()));
  segmentation->SetProperty(TaskIndexKey, IntProperty::New(static_cast<int>(timepoint)));

  m_DataStorage->Add(segmentationNode, imageNode);

  m_ImageNodes.push_back(imageNode);
  m_SegmentationNodes.push_back(segmentationNode);
}

void mitk::LongiTrack::Case::UpdateTaskIndices()
{
  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    this->GetSegmentation(timepoint)->SetProperty(TaskIndexKey, IntProperty::New(static_cast<int>(timepoint)));
    this->GetTaskList()->GetTask(timepoint)->SetName(TaskName(timepoint));
  }
}

std::vector<mitk::LongiTrack::LesionUID> mitk::LongiTrack::Case::GetLesions() const
{
  std::map<Label::PixelType, LesionUID> lesionsByNumber;

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    for (const auto& label : this->GetSegmentation(timepoint)->GetLabels())
    {
      if (HasLesionEntry(label))
        lesionsByNumber.emplace(label->GetValue(), label->GetTrackingUID());
    }
  }

  std::vector<LesionUID> lesions;
  for (const auto& [number, lesion] : lesionsByNumber)
    lesions.push_back(lesion);

  return lesions;
}

unsigned int mitk::LongiTrack::Case::GetLesionNumber(const LesionUID& lesion) const
{
  return this->FindLabel(lesion, this->GetStart(lesion))->GetValue();
}

mitk::Color mitk::LongiTrack::Case::GetLesionColor(const LesionUID& lesion) const
{
  return this->FindLabel(lesion, this->GetStart(lesion))->GetColor();
}

std::optional<mitk::LongiTrack::LesionEntry> mitk::LongiTrack::Case::GetEntry(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto* label = this->FindLabel(lesion, timepoint);
  return nullptr != label ? std::optional<LesionEntry>(ReadLesionEntry(label)) : std::nullopt;
}

std::size_t mitk::LongiTrack::Case::GetStart(const LesionUID& lesion) const
{
  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    if (nullptr != this->FindLabel(lesion, timepoint))
      return timepoint;
  }

  mitkThrowException(InvalidActionException) << "The case has no lesion " << lesion << ".";
}

std::size_t mitk::LongiTrack::Case::GetNumberOfLaterEntries(const LesionUID& lesion, std::size_t timepoint) const
{
  std::size_t count = 0;

  for (auto later = timepoint + 1; later < m_SegmentationNodes.size(); ++later)
  {
    if (nullptr != this->FindLabel(lesion, later))
      ++count;
  }

  return count;
}

bool mitk::LongiTrack::Case::IsPending(const LesionUID& lesion, std::size_t pair) const
{
  this->EnsurePair(pair);
  const auto baseline = this->GetEntry(lesion, pair);
  return baseline.has_value() && !baseline->IsConfirmed() && !baseline->EndsChain();
}

bool mitk::LongiTrack::Case::IsEditedByHand(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = this->GetEntry(lesion, timepoint);
  if (!entry.has_value() || !entry->Basis.has_value())
    return false;

  return this->GetCurrentSnapshot(lesion, timepoint) != entry->Basis->Snapshot;
}

bool mitk::LongiTrack::Case::IsPointCoveredByMask(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = this->GetEntry(lesion, timepoint);
  if (!entry.has_value() || !entry->Point.has_value() || !entry->Basis.has_value() || entry->MaskStale)
    return false;

  const auto* groupImage = this->GetSegmentation(timepoint)->GetGroupImage(LesionGroup);
  const auto* geometry = groupImage->GetGeometry();
  if (!geometry->IsInside(*entry->Point))
    return false;

  itk::Index<3> index;
  geometry->WorldToIndex(*entry->Point, index);

  ImagePixelReadAccessor<Label::PixelType, 3> accessor(groupImage);
  return static_cast<Label::PixelType>(this->GetLesionNumber(lesion)) == accessor.GetPixelByIndex(index);
}

mitk::LongiTrack::MaskSnapshot mitk::LongiTrack::Case::GetCurrentSnapshot(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto* segmentation = this->GetSegmentation(timepoint);
  const auto groupImageTime = segmentation->GetGroupImage(LesionGroup)->GetMTime();

  auto& cached = m_SnapshotCache[segmentation];
  if (cached.GroupImageTime != groupImageTime)
  {
    cached.Snapshots = ComputeMaskSnapshots(segmentation, LesionGroup);
    cached.GroupImageTime = groupImageTime;
  }

  const auto iter = cached.Snapshots.find(static_cast<Label::PixelType>(this->GetLesionNumber(lesion)));
  return cached.Snapshots.end() != iter ? iter->second : MaskSnapshot{};
}

mitk::LongiTrack::LesionUID mitk::LongiTrack::Case::Prompt(std::size_t pair, const Point3D& point)
{
  this->EnsureNotBusy();
  this->EnsurePair(pair);

  auto* taskList = this->GetTaskList();
  int number = 0;
  taskList->GetPropertyList()->GetIntProperty(NextLesionNumberKey.c_str(), number);

  if (number < 1 || number > std::numeric_limits<Label::PixelType>::max())
    mitkThrowException(InvalidActionException) << "The case cannot hold another lesion.";

  std::vector<Color> usedColors;
  for (const auto& lesion : this->GetLesions())
    usedColors.push_back(this->GetLesionColor(lesion));

  auto label = Label::New(static_cast<Label::PixelType>(number), LesionName(number));
  label->SetTrackingID(LesionName(number));
  label->SetTrackingUID(DICOMSegmentationPropertyHelper::MintSyntheticUID("TrackingUID"));
  label->SetColor(LabelSetImageHelper::SuggestNewLabelColor(usedColors));

  LesionEntry entry;
  entry.State = PointState::Prompted;
  entry.Point = point;
  WriteLesionEntry(entry, label);

  this->GetSegmentation(pair)->AddLabel(label, LesionGroup, false, false);
  taskList->SetProperty(NextLesionNumberKey, IntProperty::New(number + 1));

  emit Changed();
  return label->GetTrackingUID();
}

void mitk::LongiTrack::Case::DeleteLesion(const LesionUID& lesion)
{
  this->EnsureNotBusy();
  const auto number = static_cast<Label::PixelType>(this->GetLesionNumber(lesion));

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    if (nullptr != this->FindLabel(lesion, timepoint))
    {
      this->GetSegmentation(timepoint)->RemoveLabel(number);
      m_SegmentationNodes[timepoint]->Modified();
    }
  }

  emit Changed();
}

std::vector<mitk::LongiTrack::PropagationInput> mitk::LongiTrack::Case::GetPropagationInputs(std::size_t pair) const
{
  this->EnsurePair(pair);
  std::vector<PropagationInput> inputs;

  for (const auto& lesion : this->GetLesions())
  {
    const auto baseline = this->GetEntry(lesion, pair);
    if (!baseline.has_value() || !baseline->IsConfirmed())
      continue;

    const auto followup = this->GetEntry(lesion, pair + 1);
    const bool needsProposal = !followup.has_value() ||
      (PointState::NoProposal == followup->State && !followup->Point.has_value()) ||
      (PointState::Proposed == followup->State && followup->PointStale);

    if (needsProposal)
      inputs.push_back({ lesion, baseline->Point.value() });
  }

  return inputs;
}

bool mitk::LongiTrack::Case::CanRepropagate(const LesionUID& lesion, std::size_t pair) const
{
  this->EnsurePair(pair);
  const auto baseline = this->GetEntry(lesion, pair);
  const auto followup = this->GetEntry(lesion, pair + 1);

  return baseline.has_value() && baseline->IsConfirmed() && followup.has_value() && followup->PointStale &&
    (PointState::Accepted == followup->State || followup->EndsChain());
}

mitk::LongiTrack::PropagationInput mitk::LongiTrack::Case::GetRepropagationInput(const LesionUID& lesion, std::size_t pair) const
{
  if (!this->CanRepropagate(lesion, pair))
    mitkThrowException(InvalidActionException) << "Only a stale Accepted, Absent or NotAssessable entry can be propagated again.";

  return { lesion, this->GetEntry(lesion, pair)->Point.value() };
}

void mitk::LongiTrack::Case::ApplyPropagation(std::size_t pair, const std::vector<PropagationOutcome>& outcomes)
{
  this->EnsureNotBusy();
  this->EnsurePair(pair);

  for (const auto& outcome : outcomes)
  {
    const auto baseline = this->GetEntry(outcome.Lesion, pair);
    if (!baseline.has_value() || !baseline->IsConfirmed())
      mitkThrowException(InvalidActionException) << "Lesion " << outcome.Lesion << " is no longer confirmed on the pair's baseline.";

    auto followup = this->GetEntry(outcome.Lesion, pair + 1).value_or(LesionEntry{});
    followup.State = outcome.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;
    followup.Proposal = outcome.Proposal;
    followup.ProposalOutOfBounds = outcome.Proposal.has_value() && outcome.OutOfBounds;
    followup.Point = outcome.Proposal;
    followup.PointStale = false;

    this->SetEntry(outcome.Lesion, pair + 1, followup);

    // Re-propagate can reopen a chain that ended on this follow-up.
    this->MarkStartMaskStaleIfComputedAlone(outcome.Lesion, pair + 1);
  }

  emit Changed();
}

bool mitk::LongiTrack::Case::IsUnderReview(const LesionUID& lesion, std::size_t timepoint) const
{
  if (0 == timepoint)
    return false;

  const auto entry = this->GetEntry(lesion, timepoint);
  const auto previous = this->GetEntry(lesion, timepoint - 1);

  return entry.has_value() && previous.has_value() && entry->PointStale &&
    (PointState::Accepted == entry->State || entry->EndsChain()) && previous->IsConfirmed();
}

void mitk::LongiTrack::Case::Accept(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (PointState::Proposed == entry.State || (PointState::NoProposal == entry.State && entry.Point.has_value()))
  {
    entry.State = PointState::Accepted;
    entry.PointStale = false;
  }
  else if (PointState::Prompted == entry.State && entry.Unlocked)
  {
    entry.Unlocked = false;
  }
  else if (PointState::Accepted == entry.State && this->IsUnderReview(lesion, timepoint))
  {
    // Kept: the point still fits the moved start. Its mask stays stale.
    entry.PointStale = false;
  }
  else
  {
    mitkThrowException(InvalidActionException) << "Only a Proposed point, a point set for a NoProposal entry, an unlocked Prompted point "
      "or an Accepted point under review can be accepted.";
  }

  this->SetEntry(lesion, timepoint, entry);
  emit Changed();
}

void mitk::LongiTrack::Case::MovePoint(const LesionUID& lesion, std::size_t timepoint, const Point3D& point)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);
  const bool underReview = this->IsUnderReview(lesion, timepoint);

  const bool movable = PointState::Proposed == entry.State || PointState::NoProposal == entry.State ||
    (PointState::Prompted == entry.State && entry.Unlocked) || underReview;
  if (!movable)
    mitkThrowException(InvalidActionException) << "Only a Proposed, a NoProposal, an unlocked Prompted point or a decision under review can be moved.";

  if (underReview)
  {
    // The decision reopens and waits for Accept, as after Unlock or Un-skip.
    if (entry.EndsChain())
      entry.State = entry.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;
    else
      entry.State = PointState::Proposed;

    entry.MaskStale = entry.Basis.has_value();
    entry.PointStale = false;
  }

  entry.Point = point;
  this->SetEntry(lesion, timepoint, entry);

  if (underReview)
    this->MarkStartMaskStaleIfComputedAlone(lesion, timepoint);

  emit Changed();
}

void mitk::LongiTrack::Case::MarkAbsent(const LesionUID& lesion, std::size_t timepoint)
{
  this->EndChain(lesion, timepoint, PointState::Absent);
}

void mitk::LongiTrack::Case::MarkNotAssessable(const LesionUID& lesion, std::size_t timepoint)
{
  this->EndChain(lesion, timepoint, PointState::NotAssessable);
}

void mitk::LongiTrack::Case::EndChain(const LesionUID& lesion, std::size_t timepoint, PointState state)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (PointState::Proposed != entry.State && PointState::NoProposal != entry.State && !this->IsUnderReview(lesion, timepoint))
    mitkThrowException(InvalidActionException) << "Only a Proposed or NoProposal entry, or a decision under review, can end a chain.";

  const auto number = static_cast<Label::PixelType>(this->GetLesionNumber(lesion));

  // Absent means volume 0 and NotAssessable no volume, so a mask left from
  // before an Unlock must not survive as a stale volume. Deciding is the
  // check a stale point asks for.
  entry.State = state;
  entry.Point.reset();
  entry.Basis.reset();
  entry.MaskStale = false;
  entry.PointStale = false;
  this->SetEntry(lesion, timepoint, entry);
  this->GetSegmentation(timepoint)->EraseLabel(number);
  m_SegmentationNodes[timepoint]->Modified();

  for (auto later = timepoint + 1; later < m_SegmentationNodes.size(); ++later)
  {
    if (nullptr != this->FindLabel(lesion, later))
    {
      this->GetSegmentation(later)->RemoveLabel(number);
      m_SegmentationNodes[later]->Modified();
    }
  }

  emit Changed();
}

void mitk::LongiTrack::Case::Unskip(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (!entry.EndsChain())
    mitkThrowException(InvalidActionException) << "Only an Absent or NotAssessable entry can be un-skipped.";

  entry.State = entry.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;
  entry.Point = entry.Proposal;
  this->SetEntry(lesion, timepoint, entry);
  this->MarkStartMaskStaleIfComputedAlone(lesion, timepoint);
  emit Changed();
}

void mitk::LongiTrack::Case::MarkStartMaskStaleIfComputedAlone(const LesionUID& lesion, std::size_t timepoint)
{
  if (0 == timepoint || this->GetStart(lesion) != timepoint - 1)
    return;

  auto start = this->GetExistingEntry(lesion, timepoint - 1);
  if (start.Basis.has_value() && !start.Basis->FollowupPoint.has_value() && !start.MaskStale)
  {
    start.MaskStale = true;
    this->SetEntry(lesion, timepoint - 1, start);
  }
}

void mitk::LongiTrack::Case::Unlock(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (!entry.IsConfirmed())
    mitkThrowException(InvalidActionException) << "Only a confirmed point can be unlocked.";

  if (PointState::Accepted == entry.State)
    entry.State = PointState::Proposed;
  else
    entry.Unlocked = true;

  // Stale only matters for a mask that exists; a missing one is "not segmented" anyway.
  const auto markMaskStale = [](LesionEntry& target) { target.MaskStale = target.Basis.has_value(); };

  markMaskStale(entry);
  this->SetEntry(lesion, timepoint, entry);

  // A lesion's mask on its first timepoint is predicted with the next
  // timepoint as context, so it depends on the point unlocked here.
  if (timepoint > 0 && this->GetStart(lesion) == timepoint - 1)
  {
    auto previous = this->GetExistingEntry(lesion, timepoint - 1);
    markMaskStale(previous);
    this->SetEntry(lesion, timepoint - 1, previous);
  }

  for (auto later = timepoint + 1; later < m_SegmentationNodes.size(); ++later)
  {
    if (nullptr == this->FindLabel(lesion, later))
      continue;

    auto laterEntry = this->GetExistingEntry(lesion, later);
    laterEntry.PointStale = true;
    markMaskStale(laterEntry);
    this->SetEntry(lesion, later, laterEntry);
  }

  emit Changed();
}

std::vector<mitk::LongiTrack::SegmentationRequest> mitk::LongiTrack::Case::GetSegmentationRequests(std::size_t pair) const
{
  this->EnsurePair(pair);
  std::vector<SegmentationRequest> requests;

  for (const auto& lesion : this->GetLesions())
  {
    const auto baseline = this->GetEntry(lesion, pair);
    const auto followup = this->GetEntry(lesion, pair + 1);

    if (!baseline.has_value() || !baseline->IsConfirmed() || !followup.has_value())
      continue;

    const bool baselineMaskNeeded = this->GetStart(lesion) == pair && (!baseline->Basis.has_value() || baseline->MaskStale);

    if (followup->EndsChain())
    {
      if (baselineMaskNeeded)
        requests.push_back({ lesion, pair, baseline->Point.value(), std::nullopt, true });
      continue;
    }

    if (PointState::Accepted != followup->State || (followup->Basis.has_value() && !followup->MaskStale))
      continue;

    requests.push_back({ lesion, pair, baseline->Point.value(), followup->Point.value(), baselineMaskNeeded });
  }

  return requests;
}

mitk::LongiTrack::SegmentationRequest mitk::LongiTrack::Case::GetResegmentationRequest(const LesionUID& lesion, std::size_t pair) const
{
  this->EnsurePair(pair);
  const auto baseline = this->GetEntry(lesion, pair);
  const auto followup = this->GetEntry(lesion, pair + 1);

  const bool startsHere = this->GetStart(lesion) == pair;
  if (baseline.has_value() && baseline->IsConfirmed() && baseline->Basis.has_value() && startsHere &&
      followup.has_value() && followup->EndsChain())
  {
    return { lesion, pair, baseline->Point.value(), std::nullopt, true };
  }

  if (!baseline.has_value() || !baseline->IsConfirmed() || !followup.has_value() || PointState::Accepted != followup->State)
    mitkThrowException(InvalidActionException) << "Only a lesion confirmed on the baseline and Accepted on the follow-up, or a "
      "segmented start whose chain ends on the follow-up, can be segmented again.";

  return { lesion, pair, baseline->Point.value(), followup->Point.value(), startsHere };
}

bool mitk::LongiTrack::Case::WouldOverwriteManualEdits(const SegmentationRequest& request) const
{
  if (request.FollowupPoint.has_value() && this->IsEditedByHand(request.Lesion, request.Pair + 1))
    return true;

  return request.SegmentBaseline && this->IsEditedByHand(request.Lesion, request.Pair);
}

void mitk::LongiTrack::Case::ApplySegmentation(const SegmentationRequest& request, const std::optional<TimepointMask>& followup,
  const std::optional<TimepointMask>& baseline, const MaskProvenance& provenance)
{
  this->EnsureNotBusy();
  this->EnsurePair(request.Pair);

  if (!request.FollowupPoint.has_value() && !request.SegmentBaseline)
    mitkThrowException(InvalidActionException) << "A request without follow-up point must segment the baseline.";

  const auto baselineEntry = this->GetEntry(request.Lesion, request.Pair);
  const auto followupEntry = this->GetEntry(request.Lesion, request.Pair + 1);
  const bool followupAsRequested = followupEntry.has_value() &&
    (request.FollowupPoint.has_value() ? PointState::Accepted == followupEntry->State : followupEntry->EndsChain());

  if (!baselineEntry.has_value() || !baselineEntry->IsConfirmed() || !followupAsRequested)
    mitkThrowException(InvalidActionException) << "Lesion " << request.Lesion << " changed since its segmentation was requested.";

  if (request.SegmentBaseline != baseline.has_value() || request.FollowupPoint.has_value() != followup.has_value())
    mitkThrowException(InvalidActionException) << "The masks do not match the request.";

  if (followup.has_value())
    this->TransferAndRecord(request, request.Pair + 1, *followup, provenance);

  if (baseline.has_value())
    this->TransferAndRecord(request, request.Pair, *baseline, provenance);

  emit Changed();
}

void mitk::LongiTrack::Case::TransferAndRecord(const SegmentationRequest& request, std::size_t timepoint,
  const TimepointMask& mask, const MaskProvenance& provenance)
{
  if (mask.Mask.IsNull() || nullptr == mask.Scan)
    mitkThrowException(Exception) << "A mask without image or scan cannot be transferred.";

  auto* segmentation = this->GetSegmentation(timepoint);
  const auto number = static_cast<Label::PixelType>(this->GetLesionNumber(request.Lesion));

  TransferMask(mask.Mask, mask.Bounds, *mask.Scan, segmentation, number);

  auto entry = this->GetExistingEntry(request.Lesion, timepoint);
  entry.Basis = MaskBasis{ request.BaselinePoint, request.FollowupPoint, this->GetCurrentSnapshot(request.Lesion, timepoint) };
  entry.MaskStale = false;
  this->SetEntry(request.Lesion, timepoint, entry);

  auto* label = this->FindLabel(request.Lesion, timepoint);
  label->AddToolUse(Label::AlgorithmType::SEMIAUTOMATIC, "LongiTrack");
  WriteMaskProvenance(provenance, label);

  // The statistics generators update on the node's modification, not on the data's.
  m_SegmentationNodes[timepoint]->Modified();
}

bool mitk::LongiTrack::Case::IsBusy() const
{
  return m_Busy;
}

void mitk::LongiTrack::Case::SetBusy(bool busy)
{
  m_Busy = busy;
}

mitk::SegmentationTaskList* mitk::LongiTrack::Case::GetTaskList() const
{
  return static_cast<SegmentationTaskList*>(m_TaskListNode->GetData());
}

void mitk::LongiTrack::Case::EnsureNotBusy() const
{
  if (m_Busy)
    mitkThrowException(CaseBusyException) << "The case cannot change while a backend call runs.";
}

void mitk::LongiTrack::Case::EnsureTimepoint(std::size_t timepoint) const
{
  if (timepoint >= m_ImageNodes.size())
    mitkThrowException(Exception) << "The case has no timepoint " << timepoint << ".";
}

void mitk::LongiTrack::Case::EnsurePair(std::size_t pair) const
{
  if (pair + 1 >= m_ImageNodes.size())
    mitkThrowException(Exception) << "The case has no pair " << pair << ".";
}

mitk::Label* mitk::LongiTrack::Case::FindLabel(const LesionUID& lesion, std::size_t timepoint) const
{
  for (const auto& label : this->GetSegmentation(timepoint)->GetLabels())
  {
    if (HasLesionEntry(label) && label->GetTrackingUID() == lesion)
      return label;
  }

  return nullptr;
}

mitk::LongiTrack::LesionEntry mitk::LongiTrack::Case::GetExistingEntry(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = this->GetEntry(lesion, timepoint);
  if (!entry.has_value())
    mitkThrowException(InvalidActionException) << "Lesion " << lesion << " has no entry on timepoint " << timepoint << ".";

  return *entry;
}

void mitk::LongiTrack::Case::SetEntry(const LesionUID& lesion, std::size_t timepoint, const LesionEntry& entry)
{
  auto* label = this->FindLabel(lesion, timepoint);

  if (nullptr == label)
  {
    this->AddLesionLabel(lesion, timepoint, entry);
    return;
  }

  // The faded opacity is part of the saved result, as the stale flag is.
  const auto previous = ReadLesionEntry(label);
  auto written = entry;
  written.OpacityBeforeStale = previous.OpacityBeforeStale;
  bool opacityChanged = false;

  if (written.MaskStale && !previous.MaskStale)
  {
    written.OpacityBeforeStale = label->GetOpacity();
    label->SetOpacity(StaleMaskOpacity);
    opacityChanged = true;
  }
  else if (!written.MaskStale && previous.MaskStale)
  {
    if (previous.OpacityBeforeStale.has_value())
    {
      label->SetOpacity(*previous.OpacityBeforeStale);
      opacityChanged = true;
    }
    written.OpacityBeforeStale.reset();
  }

  WriteLesionEntry(written, label);

  if (opacityChanged)
    this->GetSegmentation(timepoint)->UpdateLookupTable(label->GetValue());
}

mitk::Label* mitk::LongiTrack::Case::AddLesionLabel(const LesionUID& lesion, std::size_t timepoint, const LesionEntry& entry)
{
  const auto* existing = this->FindLabel(lesion, this->GetStart(lesion));

  auto label = Label::New(existing->GetValue(), existing->GetName());
  label->SetTrackingID(existing->GetTrackingID());
  label->SetTrackingUID(lesion);
  label->SetColor(existing->GetColor());
  WriteLesionEntry(entry, label);

  return this->GetSegmentation(timepoint)->AddLabel(label, LesionGroup, false, false);
}
