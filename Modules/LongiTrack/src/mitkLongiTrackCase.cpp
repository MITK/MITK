/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackCase.h>

#include <mitkLongiTrackExceptions.h>

#include "mitkLongiTrackErrorMessage.h"

#include <mitkDICOMSegmentationPropertyHelper.h>
#include <mitkIOUtil.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkLog.h>
#include <mitkNodePredicateDataProperty.h>
#include <mitkNodePredicateDataType.h>
#include <mitkNodePredicateGeometry.h>
#include <mitkOperationEvent.h>
#include <mitkProperties.h>
#include <mitkPropertyNameHelper.h>
#include <mitkSceneIO.h>
#include <mitkSegChangeOperationApplier.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>
#include <mitkUndoController.h>

#include <QStringList>

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace
{
  const std::string CaseUIDKey = "org.mitk.longitrack.caseUID";
  const std::string TaskIndexKey = "org.mitk.longitrack.taskIndex";
  const std::string NextLesionNumberKey = "org.mitk.longitrack.nextLesionNumber";

  const mitk::MultiLabelSegmentation::GroupIndexType LesionGroup = 0;

  // A third of a label's default opacity of 0.6: still visible, but plainly not current.
  constexpr float StaleMaskOpacity = 0.2f;

  // DICOM SEG exports a label's description as Segment Description (LO, at most 64 characters).
  const std::string DescriptionPrefix = "LongiTrack:";
  const std::string AcceptedDescription = DescriptionPrefix + " mask accepted";
  const std::string NotReviewedDescription = DescriptionPrefix + " mask not reviewed";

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

  // Masks are transferred onto the image's grid; a segmentation off it would fail only then, or show them shifted.
  bool LiesOnGridOf(const mitk::BaseGeometry& segmentation, const mitk::BaseGeometry& image)
  {
    return mitk::Equal(image, segmentation, mitk::NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION,
      mitk::NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_DIRECTION_PRECISION, true);
  }

  // The case file is a case's only identity across sessions: two task lists of one file would save into one folder.
  const mitk::DataNode* FindTaskListOf(const mitk::DataStorage* storage, const fs::path& caseFile, const mitk::DataNode* except)
  {
    const auto taskListNodes = storage->GetSubset(mitk::TNodePredicateDataType<mitk::SegmentationTaskList>::New());
    for (const auto& node : *taskListNodes)
    {
      if (node == except)
        continue;

      const auto location = static_cast<const mitk::SegmentationTaskList*>(node->GetData())->GetInputLocation();
      std::error_code error;
      if (!location.empty() && fs::equivalent(location, caseFile, error))
        return node;
    }

    return nullptr;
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

  result->Observe();
  return result;
}

std::unique_ptr<mitk::LongiTrack::Case> mitk::LongiTrack::Case::Open(DataStorage* storage, DataNode* taskListNode)
{
  if (nullptr == storage || !IsCaseNode(taskListNode))
    mitkThrowException(InvalidCaseException) << "The node is not a LongiTrack case.";

  const auto caseFile = static_cast<const SegmentationTaskList*>(taskListNode->GetData())->GetInputLocation();
  if (!caseFile.empty())
  {
    if (const auto* other = FindTaskListOf(storage, caseFile, taskListNode); nullptr != other)
      mitkThrowException(InvalidCaseException) << "The case file " << caseFile.string() << " also belongs to the task list \""
        << other->GetName() << "\" in the Data Manager. Remove one of them to open the other.";
  }

  std::unique_ptr<Case> result(new Case(storage, taskListNode));
  const auto numberOfTasks = result->GetTaskList()->GetNumberOfTasks();

  if (numberOfTasks < 2)
    mitkThrowException(InvalidCaseException) << "A case needs at least two timepoints.";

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

    if (!LiesOnGridOf(*iter->second->GetData()->GetGeometry(), *parents->front()->GetData()->GetGeometry()))
      mitkThrowException(InvalidCaseException) << "The segmentation for task " << task << " does not lie on its image's voxel grid.";

    result->m_ImageNodes.push_back(parents->front());
    result->m_SegmentationNodes.push_back(iter->second);
    result->m_Images.push_back(static_cast<Image*>(parents->front()->GetData()));
    result->m_Segmentations.push_back(static_cast<MultiLabelSegmentation*>(iter->second->GetData()));
    result->m_KnownEntries.push_back(result->GetLesionsOn(task));
  }

  if (segmentationsByTask.size() != numberOfTasks)
    mitkThrowException(InvalidCaseException) << "The case has segmentations for tasks it does not contain.";

  result->ValidateRecords();

  if (result->GetWorkingDirectory().has_value())
    result->MarkSaved();

  // Masks edited while the case was closed are no longer accepted; their
  // descriptions follow, which leaves the case unsaved.
  for (std::size_t timepoint = 0; timepoint < result->GetNumberOfTimepoints(); ++timepoint)
  {
    for (const auto& lesion : result->GetLesionsOn(timepoint))
      result->UpdateDescription(result->FindLabel(lesion, timepoint), result->GetExistingEntry(lesion, timepoint), lesion, timepoint);
  }

  result->Observe();
  return result;
}

std::unique_ptr<mitk::LongiTrack::Case> mitk::LongiTrack::Case::OpenFile(DataStorage* storage, const fs::path& caseFile)
{
  if (nullptr == storage)
    mitkThrowException(InvalidCaseException) << "A case needs a data storage.";

  if (const auto* other = FindTaskListOf(storage, caseFile, nullptr); nullptr != other)
    mitkThrowException(InvalidCaseException) << "The case file " << caseFile.string() << " belongs to the task list \""
      << other->GetName() << "\" in the Data Manager already.";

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

struct mitk::LongiTrack::Case::PendingUndo
{
  std::string Description;
  bool JoinPrevious = false;
  std::optional<std::pair<LesionUID, std::size_t>> MovedPoint;

  /** Per timepoint: whether its labels and its group image are kept. */
  std::map<std::size_t, std::pair<bool, bool>> Kept;

  /** In the order taken; registered in that order. */
  std::vector<std::unique_ptr<SegGroupModifyUndoRedoHelper>> Snapshots;
};

mitk::LongiTrack::Case::UndoStep::UndoStep(Case* aCase, const std::string& description)
  : UndoStep(aCase, description, std::nullopt)
{
}

mitk::LongiTrack::Case::UndoStep::UndoStep(Case* aCase, const std::string& description,
  const std::optional<std::pair<LesionUID, std::size_t>>& movedPoint)
  : m_Case(aCase),
    m_Owner(nullptr == aCase->m_PendingUndo)
{
  if (!m_Owner)
    return;

  // The Workbench's interactors create the stack; a case without them must not register into nothing.
  if (nullptr == UndoController::GetCurrentUndoModel())
  {
    [[maybe_unused]] const UndoController controller(UndoController::DEFAULTUNDOMODEL);
  }

  auto pending = std::make_unique<PendingUndo>();
  pending->Description = description;
  pending->MovedPoint = movedPoint;

  const auto& last = m_Case->m_LastMove;
  pending->JoinPrevious = movedPoint.has_value() && last.has_value() && last->Lesion == movedPoint->first &&
    last->Timepoint == movedPoint->second && last->ObjectEventId == UndoStackItem::GetCurrObjectEventId();

  m_Case->m_PendingUndo = std::move(pending);
}

mitk::LongiTrack::Case::UndoStep::~UndoStep()
{
  try
  {
    this->Commit();
  }
  catch (const std::exception& e)
  {
    MITK_WARN << "LongiTrack could not register an undo step: " << ToMessage(e);
  }
  catch (...)
  {
    MITK_WARN << "LongiTrack could not register an undo step.";
  }
}

void mitk::LongiTrack::Case::UndoStep::Commit()
{
  if (!m_Owner || nullptr == m_Case->m_PendingUndo)
    return;

  const auto pending = std::move(m_Case->m_PendingUndo);
  if (pending->Snapshots.empty())
    return;

  bool join = pending->JoinPrevious;
  for (const auto& snapshot : pending->Snapshots)
  {
    snapshot->RegisterUndoRedoOperationEvent(pending->Description, join);
    join = true;
  }

  if (pending->MovedPoint.has_value())
    m_Case->m_LastMove = LastMove{ pending->MovedPoint->first, pending->MovedPoint->second, UndoStackItem::GetCurrObjectEventId() };
  else
    m_Case->m_LastMove.reset();
}

mitk::LongiTrack::Case::Case(DataStorage* storage, DataNode* taskListNode)
  : m_DataStorage(storage),
    m_TaskListNode(taskListNode),
    m_TaskList(static_cast<SegmentationTaskList*>(taskListNode->GetData()))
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
  this->EnsureTimepoint(timepoint);
  return m_Segmentations[timepoint];
}

mitk::Image* mitk::LongiTrack::Case::GetImage(std::size_t timepoint) const
{
  this->EnsureTimepoint(timepoint);
  return m_Images[timepoint];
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

std::string mitk::LongiTrack::Case::GetShortTimepointLabel(std::size_t timepoint) const
{
  const auto date = this->GetDate(timepoint);
  return date.empty() ? TaskName(timepoint) : TaskName(timepoint) + " " + date;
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

    mitkThrowException(Exception) << "The case could not be written to " << directory.string() << ": " << ToMessage(e);
  }

  written->SetProperty(CaseUIDKey, this->GetTaskList()->GetProperty(CaseUIDKey.c_str()));
  written->SetProperty(NextLesionNumberKey, this->GetTaskList()->GetProperty(NextLesionNumberKey.c_str()));

  // Held first, so that the node's replaced data is the case's own.
  m_TaskList = written;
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

mitk::LongiTrack::Case::ModificationStamp mitk::LongiTrack::Case::GetModificationStamp(std::size_t timepoint) const
{
  // Not the segmentation's own time, nor its time geometry's: they also move
  // for what the file does not hold, such as the active label, or the
  // bounding box that rendering brings up to date after a load. The step
  // geometries hold the saved origin, spacing and direction.
  const auto stepTime = [](const BaseData* data)
    {
      itk::ModifiedTimeType time = 0;
      const auto* timeGeometry = data->GetTimeGeometry();
      for (TimeStepType step = 0; step < timeGeometry->CountTimeSteps(); ++step)
        time = std::max(time, timeGeometry->GetGeometryForTimeStep(step)->GetMTime());

      return time;
    };

  const auto* segmentation = this->GetSegmentation(timepoint);
  ModificationStamp stamp;
  stamp.Time = stepTime(segmentation);

  for (MultiLabelSegmentation::GroupIndexType group = 0; group < segmentation->GetNumberOfGroups(); ++group)
  {
    const auto* groupImage = segmentation->GetGroupImage(group);
    stamp.Time = std::max({ stamp.Time, groupImage->itk::Object::GetMTime(), stepTime(groupImage) });
    stamp.Groups.emplace_back(segmentation->GetGroupName(group), segmentation->GetLabelValuesByGroup(group));
  }

  // Not Label::GetMTime(): PropertyList::GetMTime() catches the label up with
  // a property changed without it, such as the centre of mass, by modifying
  // the label, which modifies the segmentation and makes the case handle a
  // change. The label's own time and its properties' times give the same
  // stamp without writing.
  for (const auto& label : segmentation->GetLabels())
  {
    stamp.Time = std::max(stamp.Time, label->itk::Object::GetMTime());
    for (const auto& [key, property] : *label->GetMap())
      stamp.Time = std::max(stamp.Time, property->GetMTime());
  }

  return stamp;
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
  std::vector<Image::Pointer> images;
  std::vector<MultiLabelSegmentation::Pointer> segmentations;
  std::vector<std::set<LesionUID>> knownEntries;
  std::vector<SegmentationTaskList::Task> tasks;

  for (const auto oldIndex : order)
  {
    imageNodes.push_back(m_ImageNodes[oldIndex]);
    segmentationNodes.push_back(m_SegmentationNodes[oldIndex]);
    images.push_back(m_Images[oldIndex]);
    segmentations.push_back(m_Segmentations[oldIndex]);
    knownEntries.push_back(m_KnownEntries[oldIndex]);
    tasks.push_back(*this->GetTaskList()->GetTask(oldIndex));
  }

  m_ImageNodes = imageNodes;
  m_SegmentationNodes = segmentationNodes;
  m_Images = images;
  m_Segmentations = segmentations;
  m_KnownEntries = knownEntries;

  // A saved timepoint keeps its files.
  for (std::size_t timepoint = 0; timepoint < tasks.size(); ++timepoint)
    *this->GetTaskList()->GetTask(timepoint) = tasks[timepoint];

  this->UpdateTaskIndices();

  emit TimepointsChanged();
  this->NotifyChanged();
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

  this->Observe();

  emit TimepointsChanged();
  this->NotifyChanged();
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
  m_Images.push_back(static_cast<Image*>(imageNode->GetData()));
  m_Segmentations.push_back(segmentation);
  m_KnownEntries.emplace_back();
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

  mitkThrowException(InvalidActionException) << "The lesion no longer exists in the case.";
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

bool mitk::LongiTrack::Case::IsMaskAccepted(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = this->GetEntry(lesion, timepoint);
  return entry.has_value() && entry->Basis.has_value() && !entry->MaskStale && entry->AcceptedMask.has_value() &&
    *entry->AcceptedMask == this->GetCurrentSnapshot(lesion, timepoint);
}

bool mitk::LongiTrack::Case::IsMaskChangedSinceAcceptance(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = this->GetEntry(lesion, timepoint);
  return entry.has_value() && entry->Basis.has_value() && !entry->MaskStale && entry->AcceptedMask.has_value() &&
    *entry->AcceptedMask != this->GetCurrentSnapshot(lesion, timepoint);
}

bool mitk::LongiTrack::Case::IsMaskEmpty(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto entry = this->GetEntry(lesion, timepoint);
  return entry.has_value() && entry->Basis.has_value() && !entry->MaskStale && 0 == this->GetCurrentSnapshot(lesion, timepoint).Voxels;
}

void mitk::LongiTrack::Case::AcceptMask(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (!entry.Basis.has_value() || entry.MaskStale)
    mitkThrowException(InvalidActionException) << "Only a current mask can be accepted.";

  entry.AcceptedMask = this->GetCurrentSnapshot(lesion, timepoint);

  UndoStep step(this, "LongiTrack: Accept the mask of " + this->DescribeEntry(lesion, timepoint));
  this->SetEntry(lesion, timepoint, entry);
  step.Commit();
  this->NotifyChanged();
}

std::optional<itk::ImageRegion<3>> mitk::LongiTrack::Case::GetMaskRegion(const LesionUID& lesion, std::size_t timepoint) const
{
  this->EnsureTimepoint(timepoint);

  // Without the lesion's label, a label from outside may hold its value there.
  if (nullptr == this->FindLabel(lesion, timepoint))
    return std::nullopt;

  const auto* scan = this->FindCurrentScan(lesion, timepoint);
  return nullptr != scan ? std::optional<itk::ImageRegion<3>>(scan->Box) : std::nullopt;
}

mitk::LongiTrack::MaskSnapshot mitk::LongiTrack::Case::GetCurrentSnapshot(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto* scan = this->FindCurrentScan(lesion, timepoint);
  return nullptr != scan ? scan->Snapshot : MaskSnapshot{};
}

const mitk::LongiTrack::MaskScan* mitk::LongiTrack::Case::FindCurrentScan(const LesionUID& lesion, std::size_t timepoint) const
{
  const auto* segmentation = this->GetSegmentation(timepoint);
  const auto groupImageTime = segmentation->GetGroupImage(LesionGroup)->GetMTime();

  auto& cached = m_ScanCache[segmentation];
  if (cached.GroupImageTime != groupImageTime)
  {
    cached.Scans = ScanMasks(segmentation, LesionGroup);
    cached.GroupImageTime = groupImageTime;
  }

  const auto iter = cached.Scans.find(static_cast<Label::PixelType>(this->GetLesionNumber(lesion)));
  return cached.Scans.end() != iter ? &iter->second : nullptr;
}

mitk::LongiTrack::LesionUID mitk::LongiTrack::Case::Prompt(std::size_t pair, const Point3D& point)
{
  this->EnsureNotBusy();
  this->EnsurePair(pair);

  auto* taskList = this->GetTaskList();
  int number = 0;
  taskList->GetPropertyList()->GetIntProperty(NextLesionNumberKey.c_str(), number);

  // A label added outside LongiTrack may hold the next number already.
  const auto inUse = [this](int value)
    {
      return std::any_of(m_Segmentations.begin(), m_Segmentations.end(),
        [value](const MultiLabelSegmentation::Pointer& segmentation) { return segmentation->ExistLabel(static_cast<Label::PixelType>(value)); });
    };

  while (number >= 1 && number <= std::numeric_limits<Label::PixelType>::max() && inUse(number))
    ++number;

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

  UndoStep step(this, "LongiTrack: Prompt L" + std::to_string(number) + " on " + TaskName(pair));
  this->SnapshotBeforeWrite(pair, false);
  this->GetSegmentation(pair)->AddLabel(label, LesionGroup, false, false);
  m_KnownEntries[pair].insert(label->GetTrackingUID());
  taskList->SetProperty(NextLesionNumberKey, IntProperty::New(number + 1));

  step.Commit();
  this->NotifyChanged();
  return label->GetTrackingUID();
}

void mitk::LongiTrack::Case::DeleteLesion(const LesionUID& lesion)
{
  this->EnsureNotBusy();
  this->GetStart(lesion);

  UndoStep step(this, "LongiTrack: Delete L" + std::to_string(this->GetLesionNumber(lesion)));
  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
    this->RemoveLesionLabel(lesion, timepoint);

  step.Commit();
  this->NotifyChanged();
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

  // The outcomes write the follow-up, the start's entry on the baseline and
  // the lesion's later entries; a replacement is taken over only after the
  // call, without them.
  if (const auto replaced = m_ReplacedSegmentations.lower_bound(pair); replaced != m_ReplacedSegmentations.end())
    mitkThrowException(SegmentationReplacedException) << "The segmentation of " << this->GetShortTimepointLabel(*replaced)
      << " was replaced during the call; propagate again.";

  UndoStep step(this, "LongiTrack: Propagate " + TaskName(pair) + " -> " + TaskName(pair + 1));

  for (const auto& outcome : outcomes)
  {
    const auto baseline = this->GetEntry(outcome.Lesion, pair);
    if (!baseline.has_value() || !baseline->IsConfirmed())
      mitkThrowException(InvalidActionException) << "On the pair's baseline, " << this->DescribeLesion(outcome.Lesion) << " is no longer confirmed.";

    auto followup = this->GetEntry(outcome.Lesion, pair + 1).value_or(LesionEntry{});
    followup.State = outcome.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;
    followup.Proposal = outcome.Proposal;
    followup.ProposalOutOfBounds = outcome.Proposal.has_value() && outcome.OutOfBounds;
    followup.Point = outcome.Proposal;
    followup.PointStale = false;

    this->SetEntry(outcome.Lesion, pair + 1, followup);
    this->MarkDerivedFromPointStale(outcome.Lesion, pair + 1);
  }

  step.Commit();
  this->NotifyChanged();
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

  UndoStep step(this, "LongiTrack: Accept " + this->DescribeEntry(lesion, timepoint));
  this->SetEntry(lesion, timepoint, entry);
  step.Commit();
  this->NotifyChanged();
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

  // The decision reopens and waits for Accept, as after Unlock or Un-skip.
  if (underReview)
    entry.State = entry.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;

  // The point the user set is newer than any earlier point that changed.
  entry.PointStale = false;
  entry.Point = point;

  // A drag moves the point once per event loop pass; the drag is one step.
  UndoStep step(this, "LongiTrack: Move " + this->DescribeEntry(lesion, timepoint), std::make_pair(lesion, timepoint));
  this->SetEntry(lesion, timepoint, entry);
  this->MarkDerivedFromPointStale(lesion, timepoint);

  step.Commit();
  this->NotifyChanged();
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

  UndoStep step(this, std::string("LongiTrack: Mark ") + (PointState::Absent == state ? "absent " : "not assessable ") +
    this->DescribeEntry(lesion, timepoint));
  this->SnapshotBeforeWrite(timepoint, true);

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
    this->RemoveLesionLabel(lesion, later);

  this->MarkDerivedFromPointStale(lesion, timepoint);
  step.Commit();
  this->NotifyChanged();
}

void mitk::LongiTrack::Case::Unskip(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (!entry.EndsChain())
    mitkThrowException(InvalidActionException) << "Only an Absent or NotAssessable entry can be un-skipped.";

  entry.State = entry.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;
  entry.Point = entry.Proposal;

  UndoStep step(this, "LongiTrack: Un-skip " + this->DescribeEntry(lesion, timepoint));
  this->SetEntry(lesion, timepoint, entry);
  this->MarkDerivedFromPointStale(lesion, timepoint);
  step.Commit();
  this->NotifyChanged();
}

void mitk::LongiTrack::Case::MarkDerivedFromPointStale(const LesionUID& lesion, std::size_t timepoint)
{
  const auto entry = this->GetExistingEntry(lesion, timepoint);

  if (entry.Basis.has_value() && !entry.MaskStale)
  {
    auto changed = entry;
    changed.MaskStale = true;
    this->SetEntry(lesion, timepoint, changed);
  }

  // A lesion's mask on its first timepoint is predicted with the next
  // timepoint as context: the follow-up's point, or none where the chain
  // ends there.
  if (timepoint > 0 && this->GetStart(lesion) == timepoint - 1)
  {
    auto start = this->GetExistingEntry(lesion, timepoint - 1);
    if (start.Basis.has_value() && !start.MaskStale)
    {
      const bool contextHolds = entry.EndsChain()
        ? !start.Basis->FollowupPoint.has_value()
        : start.Basis->FollowupPoint.has_value() && *start.Basis->FollowupPoint == entry.Point;

      if (!contextHolds)
      {
        start.MaskStale = true;
        this->SetEntry(lesion, timepoint - 1, start);
      }
    }
  }

  this->MarkLaterEntriesStale(lesion, timepoint);
}

void mitk::LongiTrack::Case::Unlock(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (!entry.IsConfirmed())
    mitkThrowException(InvalidActionException) << "Only a confirmed point can be unlocked.";

  // Without a proposal the point is the user's own, which a propagation must not replace.
  if (PointState::Accepted == entry.State)
    entry.State = entry.Proposal.has_value() ? PointState::Proposed : PointState::NoProposal;
  else
    entry.Unlocked = true;

  // Stale only matters for a mask that exists; a missing one is "not segmented" anyway.
  entry.MaskStale = entry.Basis.has_value();

  UndoStep step(this, "LongiTrack: Unlock " + this->DescribeEntry(lesion, timepoint));
  this->SetEntry(lesion, timepoint, entry);
  this->MarkLaterEntriesAsAfterUnlock(lesion, timepoint);

  step.Commit();
  this->NotifyChanged();
}

void mitk::LongiTrack::Case::MarkLaterEntriesAsAfterUnlock(const LesionUID& lesion, std::size_t timepoint)
{
  // A lesion's mask on its first timepoint is predicted with the next
  // timepoint as context, so it depends on the point of this timepoint.
  if (timepoint > 0 && this->GetStart(lesion) == timepoint - 1)
  {
    auto previous = this->GetExistingEntry(lesion, timepoint - 1);
    if (previous.MaskStale != previous.Basis.has_value())
    {
      previous.MaskStale = previous.Basis.has_value();
      this->SetEntry(lesion, timepoint - 1, previous);
    }
  }

  this->MarkLaterEntriesStale(lesion, timepoint);
}

void mitk::LongiTrack::Case::MarkLaterEntriesStale(const LesionUID& lesion, std::size_t timepoint)
{
  for (auto later = timepoint + 1; later < m_SegmentationNodes.size(); ++later)
  {
    if (nullptr == this->FindLabel(lesion, later))
      continue;

    auto laterEntry = this->GetExistingEntry(lesion, later);
    const bool maskStale = laterEntry.Basis.has_value();
    if (laterEntry.PointStale && maskStale == laterEntry.MaskStale)
      continue;

    laterEntry.PointStale = true;
    laterEntry.MaskStale = maskStale;
    this->SetEntry(lesion, later, laterEntry);
  }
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
        requests.push_back(this->WithMasksBefore({ lesion, pair, baseline->Point.value(), std::nullopt, true }));
      continue;
    }

    if (PointState::Accepted != followup->State || (followup->Basis.has_value() && !followup->MaskStale))
      continue;

    requests.push_back(this->WithMasksBefore({ lesion, pair, baseline->Point.value(), followup->Point.value(), baselineMaskNeeded }));
  }

  return requests;
}

mitk::LongiTrack::SegmentationRequest mitk::LongiTrack::Case::WithMasksBefore(SegmentationRequest request) const
{
  if (request.FollowupPoint.has_value())
    request.FollowupMaskBefore = this->GetCurrentSnapshot(request.Lesion, request.Pair + 1);

  if (request.SegmentBaseline)
    request.BaselineMaskBefore = this->GetCurrentSnapshot(request.Lesion, request.Pair);

  return request;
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
    return this->WithMasksBefore({ lesion, pair, baseline->Point.value(), std::nullopt, true });
  }

  if (!baseline.has_value() || !baseline->IsConfirmed() || !followup.has_value() || PointState::Accepted != followup->State)
    mitkThrowException(InvalidActionException) << "Only a lesion confirmed on the baseline and Accepted on the follow-up, or a "
      "segmented start whose chain ends on the follow-up, can be segmented again.";

  return this->WithMasksBefore({ lesion, pair, baseline->Point.value(), followup->Point.value(), startsHere });
}

bool mitk::LongiTrack::Case::WouldOverwriteManualEdits(const SegmentationRequest& request) const
{
  if (request.FollowupPoint.has_value() && this->IsEditedByHand(request.Lesion, request.Pair + 1))
    return true;

  return request.SegmentBaseline && this->IsEditedByHand(request.Lesion, request.Pair);
}

std::vector<std::size_t> mitk::LongiTrack::Case::ApplySegmentation(const SegmentationRequest& request,
  const std::optional<TimepointMask>& followup, const std::optional<TimepointMask>& baseline, const MaskProvenance& provenance)
{
  this->EnsureNotBusy();
  this->EnsurePair(request.Pair);

  // A segmentation replaced from outside meanwhile is taken over only after
  // the call; the masks would go into the one it replaced.
  for (const auto timepoint : { request.Pair, request.Pair + 1 })
  {
    if (0 != m_ReplacedSegmentations.count(timepoint))
      mitkThrowException(SegmentationReplacedException) << "The segmentation of " << this->GetShortTimepointLabel(timepoint)
        << " was replaced during the call; segment " << this->DescribeLesion(request.Lesion) << " again.";
  }

  if (!request.FollowupPoint.has_value() && !request.SegmentBaseline)
    mitkThrowException(InvalidActionException) << "A request without follow-up point must segment the baseline.";

  const auto baselineEntry = this->GetEntry(request.Lesion, request.Pair);
  const auto followupEntry = this->GetEntry(request.Lesion, request.Pair + 1);
  const bool followupAsRequested = followupEntry.has_value() &&
    (request.FollowupPoint.has_value() ? PointState::Accepted == followupEntry->State : followupEntry->EndsChain());

  // A lesion's labels can change outside LongiTrack while the backend
  // computes, for example removed, or restored by undo with an older
  // record; masks from the old points would no longer match them.
  const bool pointsAsRequested = baselineEntry.has_value() && baselineEntry->Point == request.BaselinePoint &&
    (!request.FollowupPoint.has_value() || (followupEntry.has_value() && followupEntry->Point == request.FollowupPoint));

  if (!baselineEntry.has_value() || !baselineEntry->IsConfirmed() || !followupAsRequested || !pointsAsRequested)
    mitkThrowException(InvalidActionException) << "The segmentation request of " << this->DescribeLesion(request.Lesion)
      << " no longer applies: the lesion changed since.";

  if (request.SegmentBaseline != baseline.has_value() || request.FollowupPoint.has_value() != followup.has_value())
    mitkThrowException(InvalidActionException) << "The masks do not match the request.";

  // A mask the user edited during the call is kept: the edit is newer than the result.
  const auto editedSince = [&](std::size_t timepoint, const std::optional<MaskSnapshot>& before)
    {
      return before.has_value() && *before != this->GetCurrentSnapshot(request.Lesion, timepoint);
    };

  std::vector<std::size_t> kept;

  // Within the session's step for the whole call, this joins it.
  UndoStep step(this, "LongiTrack: Segment L" + std::to_string(this->GetLesionNumber(request.Lesion)));

  if (followup.has_value())
  {
    if (editedSince(request.Pair + 1, request.FollowupMaskBefore))
      kept.push_back(request.Pair + 1);
    else
      this->TransferAndRecord(request, request.Pair + 1, *followup, provenance);
  }

  if (baseline.has_value())
  {
    if (editedSince(request.Pair, request.BaselineMaskBefore))
      kept.push_back(request.Pair);
    else
      this->TransferAndRecord(request, request.Pair, *baseline, provenance);
  }

  step.Commit();
  this->NotifyChanged();
  return kept;
}

void mitk::LongiTrack::Case::TransferAndRecord(const SegmentationRequest& request, std::size_t timepoint,
  const TimepointMask& mask, const MaskProvenance& provenance)
{
  if (mask.Mask.IsNull() || nullptr == mask.Scan)
    mitkThrowException(Exception) << "A mask without image or scan cannot be transferred.";

  auto* segmentation = this->GetSegmentation(timepoint);
  const auto number = static_cast<Label::PixelType>(this->GetLesionNumber(request.Lesion));

  this->SnapshotBeforeWrite(timepoint, true);
  TransferMask(mask.Mask, mask.Bounds, *mask.Scan, segmentation, number);

  // A new mask is not yet reviewed, even if it equals the accepted one.
  auto entry = this->GetExistingEntry(request.Lesion, timepoint);
  entry.Basis = MaskBasis{ request.BaselinePoint, request.FollowupPoint, this->GetCurrentSnapshot(request.Lesion, timepoint) };
  entry.MaskStale = false;
  entry.AcceptedMask.reset();
  this->SetEntry(request.Lesion, timepoint, entry);

  auto* label = this->FindLabel(request.Lesion, timepoint);
  label->AddToolUse(Label::AlgorithmType::SEMIAUTOMATIC, "LongiTrack");
  WriteMaskProvenance(provenance, label);

  // Writers modify the segmentation's node, as the Segmentation tools do: views such as Image Statistics follow the node, not the data.
  m_SegmentationNodes[timepoint]->Modified();
}

bool mitk::LongiTrack::Case::IsBusy() const
{
  return m_Busy;
}

void mitk::LongiTrack::Case::SetBusy(bool busy)
{
  m_Busy = busy;

  // Queued: the call's results are applied first.
  if (!busy && m_ReconcileDeferred)
  {
    m_ReconcileDeferred = false;
    this->ScheduleReconcile();
  }
}

QString mitk::LongiTrack::Case::GetInvalidReason() const
{
  return m_InvalidReason;
}

mitk::SegmentationTaskList* mitk::LongiTrack::Case::GetTaskList() const
{
  return m_TaskList;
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
    mitkThrowException(InvalidActionException) << "There is no entry of " << this->DescribeLesion(lesion) << " on " << this->GetTimepointLabel(timepoint) << ".";

  return *entry;
}

void mitk::LongiTrack::Case::SetEntry(const LesionUID& lesion, std::size_t timepoint, const LesionEntry& entry)
{
  this->SnapshotBeforeWrite(timepoint, false);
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

  // Only a current mask can be accepted.
  if (!written.Basis.has_value() || written.MaskStale)
    written.AcceptedMask.reset();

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
  this->UpdateDescription(label, written, lesion, timepoint);

  if (opacityChanged)
    this->GetSegmentation(timepoint)->UpdateLookupTable(label->GetValue());
}

mitk::Label* mitk::LongiTrack::Case::AddLesionLabel(const LesionUID& lesion, std::size_t timepoint, const LesionEntry& entry)
{
  const auto* existing = this->FindLabel(lesion, this->GetStart(lesion));
  auto* segmentation = this->GetSegmentation(timepoint);

  // A label added outside LongiTrack can hold the lesion's value on another timepoint.
  if (segmentation->ExistLabel(existing->GetValue()))
    mitkThrowException(InvalidActionException) << this->GetTimepointLabel(timepoint) << " has a label \"" << segmentation->GetLabel(existing->GetValue())->GetName()
      << "\" with the value " << existing->GetValue() << " of " << this->DescribeLesion(lesion) << ". Remove or renumber it to continue the lesion there.";

  auto label = Label::New(existing->GetValue(), existing->GetName());
  label->SetTrackingID(existing->GetTrackingID());
  label->SetTrackingUID(lesion);
  label->SetColor(existing->GetColor());
  WriteLesionEntry(entry, label);

  auto* added = segmentation->AddLabel(label, LesionGroup, false, false);
  m_KnownEntries[timepoint].insert(lesion);
  return added;
}

void mitk::LongiTrack::Case::RemoveLesionLabel(const LesionUID& lesion, std::size_t timepoint)
{
  const auto* label = this->FindLabel(lesion, timepoint);
  m_KnownEntries[timepoint].erase(lesion);

  if (nullptr == label)
    return;

  // Removing a label erases its voxels.
  this->SnapshotBeforeWrite(timepoint, true);
  this->GetSegmentation(timepoint)->RemoveLabel(label->GetValue());
  m_SegmentationNodes[timepoint]->Modified();
}

void mitk::LongiTrack::Case::SnapshotBeforeWrite(std::size_t timepoint, bool groupImage)
{
  if (nullptr == m_PendingUndo)
    return;

  auto& [labels, image] = m_PendingUndo->Kept[timepoint];
  auto* segmentation = this->GetSegmentation(timepoint);

  if (!labels)
  {
    m_PendingUndo->Snapshots.push_back(std::make_unique<SegGroupModifyUndoRedoHelper>(segmentation,
      SegGroupModifyUndoRedoHelper::GroupIndexSetType{ LesionGroup }, false, 0, false, !groupImage, true));
    labels = true;
    image = groupImage;
  }
  else if (groupImage && !image)
  {
    m_PendingUndo->Snapshots.push_back(std::make_unique<SegGroupModifyUndoRedoHelper>(segmentation,
      SegGroupModifyUndoRedoHelper::GroupIndexSetType{ LesionGroup }, false, 0, true, false, true));
    image = true;
  }
}

std::string mitk::LongiTrack::Case::DescribeEntry(const LesionUID& lesion, std::size_t timepoint) const
{
  return "L" + std::to_string(this->GetLesionNumber(lesion)) + " on " + TaskName(timepoint);
}

std::string mitk::LongiTrack::Case::DescribeLesion(const LesionUID& lesion) const
{
  for (std::size_t timepoint = 0; timepoint < m_Segmentations.size(); ++timepoint)
  {
    if (const auto* label = this->FindLabel(lesion, timepoint); nullptr != label)
      return "L" + std::to_string(label->GetValue());
  }

  return "a lesion that no longer exists";
}

void mitk::LongiTrack::Case::RaiseNextLesionNumber()
{
  int next = 0;
  this->GetTaskList()->GetPropertyList()->GetIntProperty(NextLesionNumberKey.c_str(), next);

  int highest = 0;
  for (const auto& segmentation : m_Segmentations)
  {
    for (const auto& label : segmentation->GetLabels())
    {
      if (HasLesionEntry(label))
        highest = std::max(highest, static_cast<int>(label->GetValue()));
    }
  }

  if (highest > 0 && highest >= next)
    this->GetTaskList()->SetProperty(NextLesionNumberKey, IntProperty::New(highest + 1));
}

void mitk::LongiTrack::Case::UpdateDescription(Label* label, const LesionEntry& entry, const LesionUID& lesion, std::size_t timepoint)
{
  std::string description;

  if (entry.Basis.has_value())
  {
    const bool accepted = !entry.MaskStale && entry.AcceptedMask.has_value() && *entry.AcceptedMask == this->GetCurrentSnapshot(lesion, timepoint);
    description = accepted ? AcceptedDescription : NotReviewedDescription;
  }
  else if (0 != label->GetDescription().rfind(DescriptionPrefix, 0))
  {
    // Without a mask there is nothing to decide about; a description the user wrote stays.
    return;
  }

  if (description != label->GetDescription())
    label->SetDescription(description);
}

std::set<mitk::LongiTrack::LesionUID> mitk::LongiTrack::Case::GetLesionsOn(std::size_t timepoint) const
{
  std::set<LesionUID> lesions;

  for (const auto& label : this->GetSegmentation(timepoint)->GetLabels())
  {
    if (HasLesionEntry(label))
      lesions.insert(label->GetTrackingUID());
  }

  return lesions;
}

void mitk::LongiTrack::Case::NotifyChanged()
{
  // The data events of the case's own writes need no handling of their own.
  m_ChangePending = false;
  emit Changed();
}

void mitk::LongiTrack::Case::Observe()
{
  m_Observers.clear();

  // Most modifications of a node are its properties, which are presentation;
  // only data the case does not hold is a change of the case.
  const auto onNode = [this](const itk::EventObject&) { this->OnNodeModified(); };
  const auto onData = [this](const itk::EventObject&) { this->OnDataChanged(); };

  m_Observers.emplace_back(m_TaskListNode, itk::ModifiedEvent(), onNode);

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    m_Observers.emplace_back(m_ImageNodes[timepoint], itk::ModifiedEvent(), onNode);
    m_Observers.emplace_back(m_SegmentationNodes[timepoint], itk::ModifiedEvent(), onNode);

    // Labels report through their segmentation; voxels only through their group image.
    const auto* segmentation = m_Segmentations[timepoint].GetPointer();
    m_Observers.emplace_back(segmentation, LabelAddedEvent(), onData);
    m_Observers.emplace_back(segmentation, LabelModifiedEvent(), onData);
    m_Observers.emplace_back(segmentation, LabelRemovedEvent(), onData);
    m_Observers.emplace_back(segmentation, GroupAddedEvent(), onData);
    m_Observers.emplace_back(segmentation, GroupModifiedEvent(), onData);
    m_Observers.emplace_back(segmentation, GroupRemovedEvent(), onData);

    const auto onVoxels = [this, timepoint](const itk::EventObject&)
      {
        m_VoxelsChanged.insert(timepoint);
        this->OnDataChanged();
      };

    for (MultiLabelSegmentation::GroupIndexType group = 0; group < segmentation->GetNumberOfGroups(); ++group)
      m_Observers.emplace_back(segmentation->GetGroupImage(group), itk::ModifiedEvent(), onVoxels);
  }
}

void mitk::LongiTrack::Case::OnNodeModified()
{
  if (!m_InvalidReason.isEmpty())
    return;

  if (m_TaskListNode->GetData() != m_TaskList)
  {
    this->Invalidate(QString("The case's task list \"%1\" was replaced.").arg(QString::fromStdString(m_TaskListNode->GetName())));
    return;
  }

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
  {
    const auto timepointLabel = QString::fromStdString(this->GetTimepointLabel(timepoint));

    if (m_ImageNodes[timepoint]->GetData() != m_Images[timepoint])
    {
      this->Invalidate(QString("The image of %1 was replaced.").arg(timepointLabel));
      return;
    }

    if (m_SegmentationNodes[timepoint]->GetData() == m_Segmentations[timepoint])
      continue;

    const auto* replacement = dynamic_cast<MultiLabelSegmentation*>(m_SegmentationNodes[timepoint]->GetData());
    if (nullptr == replacement)
    {
      this->Invalidate(QString("The segmentation of %1 was replaced by data that is no segmentation.").arg(timepointLabel));
      return;
    }

    // Open rejects a result off its image's grid, so a case that took one over could not be opened again.
    if (!LiesOnGridOf(*replacement->GetGeometry(), *m_Images[timepoint]->GetGeometry()))
    {
      this->Invalidate(QString("The segmentation of %1 was replaced by one that does not lie on its image's voxel grid.").arg(timepointLabel));
      return;
    }

    m_ReplacedSegmentations.insert(timepoint);
    this->OnDataChanged();
  }
}

void mitk::LongiTrack::Case::OnDataChanged()
{
  if (!m_InvalidReason.isEmpty())
    return;

  m_ChangePending = true;

  // The reconcile's own writes are part of the change it handles.
  if (!m_Reconciling)
    this->ScheduleReconcile();
}

void mitk::LongiTrack::Case::ScheduleReconcile()
{
  if (m_ReconcileScheduled)
    return;

  // Once per event loop pass: a single edit fires many events, and the
  // handling must not run inside the code that is still editing.
  m_ReconcileScheduled = true;
  QMetaObject::invokeMethod(this, [this]()
    {
      m_ReconcileScheduled = false;
      this->Reconcile();
    }, Qt::QueuedConnection);
}

void mitk::LongiTrack::Case::Reconcile()
{
  if (!m_InvalidReason.isEmpty())
    return;

  // An undo or another view may change voxels without modifying the node, but views such as Image Statistics
  // follow the node, not the data.
  for (const auto timepoint : std::exchange(m_VoxelsChanged, {}))
    m_SegmentationNodes[timepoint]->Modified();

  if (m_Busy)
  {
    // The writes wait for the call's end, but views show the change now.
    try
    {
      this->ValidateRecords();
    }
    catch (const std::exception& e)
    {
      this->Invalidate(QString::fromStdString(ToMessage(e)));
      return;
    }

    m_ReconcileDeferred = true;
    if (m_ChangePending)
      this->NotifyChanged();
    return;
  }

  m_Reconciling = true;
  QStringList notices;

  try
  {
    const auto replaced = std::exchange(m_ReplacedSegmentations, {});
    for (const auto timepoint : replaced)
      this->AdoptSegmentation(timepoint);

    this->ValidateRecords();
    this->RaiseNextLesionNumber();

    for (const auto timepoint : replaced)
    {
      for (const auto& lesion : this->GetLesionsOn(timepoint))
        this->TreatAsUnlocked(lesion, timepoint);
    }

    for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
    {
      const auto current = this->GetLesionsOn(timepoint);
      const auto known = m_KnownEntries[timepoint];

      for (const auto& lesion : known)
      {
        if (0 != current.count(lesion))
          continue;

        const auto notice = this->HandleRemovedEntry(lesion, timepoint);
        if (!notice.isEmpty())
          notices << notice;
      }
    }

    for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
    {
      for (const auto& lesion : this->GetLesionsOn(timepoint))
        this->UpdateDescription(this->FindLabel(lesion, timepoint), this->GetExistingEntry(lesion, timepoint), lesion, timepoint);
    }
  }
  catch (const std::exception& e)
  {
    m_Reconciling = false;
    this->Invalidate(QString::fromStdString(ToMessage(e)));
    return;
  }

  for (std::size_t timepoint = 0; timepoint < m_SegmentationNodes.size(); ++timepoint)
    m_KnownEntries[timepoint] = this->GetLesionsOn(timepoint);

  // A replaced segmentation or a group added from outside has new objects to observe.
  this->Observe();
  m_Reconciling = false;

  if (m_ChangePending)
    this->NotifyChanged();

  for (const auto& notice : notices)
    emit Notice(notice);
}

void mitk::LongiTrack::Case::ValidateRecords() const
{
  std::set<LesionUID> known;
  for (const auto& lesions : m_KnownEntries)
    known.insert(lesions.begin(), lesions.end());

  std::map<LesionUID, Label::PixelType> values;
  std::map<Label::PixelType, LesionUID> lesionsByValue;

  for (std::size_t timepoint = 0; timepoint < m_Segmentations.size(); ++timepoint)
  {
    for (const auto& label : m_Segmentations[timepoint]->GetLabels())
    {
      if (!HasLesionEntry(label))
        continue;

      const auto where = this->GetTimepointLabel(timepoint) + ", label \"" + label->GetName() + "\"";

      LesionEntry entry;
      try
      {
        entry = ReadLesionEntry(label);
      }
      catch (const mitk::LongiTrack::Exception& e)
      {
        mitkThrowException(InvalidCaseException) << "The LongiTrack record of " << where << " cannot be read: " << e.GetDescription();
      }

      const auto lesion = label->GetTrackingUID();
      const auto [value, first] = values.emplace(lesion, label->GetValue());
      if (!first && value->second != label->GetValue())
        mitkThrowException(InvalidCaseException) << "The label value of " << where << " differs from its lesion's other labels.";

      const auto [owner, unowned] = lesionsByValue.emplace(label->GetValue(), lesion);
      if (!unowned && owner->second != lesion)
        mitkThrowException(InvalidCaseException) << where << " has the label value " << label->GetValue() << " of another lesion.";

      // A lesion the case does not know, as an undo brings back, is taken
      // over if it has the shape of a lesion: it starts with a prompt.
      if (first && 0 == known.count(lesion) && PointState::Prompted != entry.State)
        mitkThrowException(InvalidCaseException) << where << " carries the LongiTrack record of an unknown lesion that does not start there.";
    }
  }
}

void mitk::LongiTrack::Case::AdoptSegmentation(std::size_t timepoint)
{
  auto* segmentation = dynamic_cast<MultiLabelSegmentation*>(m_SegmentationNodes[timepoint]->GetData());
  if (nullptr == segmentation)
    mitkThrowException(InvalidCaseException) << "The segmentation of " << this->GetTimepointLabel(timepoint) << " was replaced by data that is no segmentation.";

  // Data from elsewhere lacks the case's identity, without which the case
  // would not be found again in a saved project.
  segmentation->SetProperty(CaseUIDKey, StringProperty::New(this->GetUID()));
  segmentation->SetProperty(TaskIndexKey, IntProperty::New(static_cast<int>(timepoint)));

  m_ScanCache.erase(m_Segmentations[timepoint]);
  m_Segmentations[timepoint] = segmentation;

  // The views last read the old segmentation, and nothing observes the new
  // one yet, so the writes onto it report nothing.
  m_ChangePending = true;
}

void mitk::LongiTrack::Case::TreatAsUnlocked(const LesionUID& lesion, std::size_t timepoint)
{
  auto entry = this->GetExistingEntry(lesion, timepoint);

  // As after Unlock, except that the entry's mask needs review instead of
  // turning stale: the replacement may hold the corrected mask.
  if (PointState::Prompted == entry.State)
    entry.Unlocked = true;
  else if (PointState::Accepted == entry.State || entry.EndsChain())
    entry.PointStale = true;

  entry.AcceptedMask.reset();
  this->SetEntry(lesion, timepoint, entry);
  this->MarkLaterEntriesAsAfterUnlock(lesion, timepoint);
}

QString mitk::LongiTrack::Case::HandleRemovedEntry(const LesionUID& lesion, std::size_t timepoint)
{
  bool earlierEntry = false;
  bool anyEntry = false;
  for (std::size_t other = 0; other < m_SegmentationNodes.size(); ++other)
  {
    const bool present = nullptr != this->FindLabel(lesion, other);
    anyEntry = anyEntry || present;
    earlierEntry = earlierEntry || (present && other < timepoint);
  }

  if (!anyEntry)
    return {};

  if (earlierEntry)
  {
    this->MarkLaterEntriesAsAfterUnlock(lesion, timepoint);
    return {};
  }

  // Every later entry was derived from the start.
  std::optional<Label::PixelType> number;
  for (std::size_t later = timepoint + 1; later < m_SegmentationNodes.size(); ++later)
  {
    if (const auto* label = this->FindLabel(lesion, later); nullptr != label)
    {
      number = label->GetValue();
      this->RemoveLesionLabel(lesion, later);
    }
  }

  if (!number.has_value())
    return {};

  return QString("The start of lesion L%1 on %2 was removed outside LongiTrack, so L%1 was deleted on every timepoint.")
    .arg(*number).arg(QString::fromStdString(this->GetTimepointLabel(timepoint)));
}

void mitk::LongiTrack::Case::Invalidate(const QString& reason)
{
  if (!m_InvalidReason.isEmpty())
    return;

  m_InvalidReason = reason;
  emit Invalidated(reason);
}
