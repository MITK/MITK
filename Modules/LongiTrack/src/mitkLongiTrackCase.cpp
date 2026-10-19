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
#include <mitkLabelSetImageHelper.h>
#include <mitkNodePredicateDataProperty.h>
#include <mitkProperties.h>
#include <mitkPropertyNameHelper.h>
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

  std::string GetStudyDate(const mitk::DataNode* imageNode)
  {
    std::string date;
    const auto* data = imageNode->GetData();

    if (nullptr == data || !mitk::GetDICOMPropertyValue(0x0008, 0x0020, data->GetPropertyList(), date))
      return {};

    return date;
  }

  std::string TaskName(std::size_t timepoint)
  {
    return "TP" + std::to_string(timepoint + 1);
  }

  std::string LesionName(unsigned int number)
  {
    return "Lesion " + std::to_string(number);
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

  return result;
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

std::vector<mitk::DataNode*> mitk::LongiTrack::Case::OrderByStudyDate(std::vector<DataNode*> imageNodes)
{
  const bool everyImageHasDate = std::all_of(imageNodes.begin(), imageNodes.end(),
    [](const DataNode* node) { return nullptr != node && !GetStudyDate(node).empty(); });

  if (everyImageHasDate)
  {
    // DICOM dates are YYYYMMDD, so their string order is their chronological order.
    std::stable_sort(imageNodes.begin(), imageNodes.end(),
      [](const DataNode* a, const DataNode* b) { return GetStudyDate(a) < GetStudyDate(b); });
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

std::string mitk::LongiTrack::Case::GetDisplayName(std::size_t timepoint) const
{
  const auto* imageNode = this->GetImageNode(timepoint);
  const auto date = GetStudyDate(imageNode);

  if (8 == date.size())
    return date.substr(0, 4) + "-" + date.substr(4, 2) + "-" + date.substr(6, 2);

  return imageNode->GetName();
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

  for (const auto oldIndex : order)
  {
    imageNodes.push_back(m_ImageNodes[oldIndex]);
    segmentationNodes.push_back(m_SegmentationNodes[oldIndex]);
  }

  m_ImageNodes = imageNodes;
  m_SegmentationNodes = segmentationNodes;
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

  this->AddTimepoint(imageNode);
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
    const bool needsProposal = !followup.has_value() || PointState::NoProposal == followup->State ||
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
    followup.Point = outcome.Proposal;
    followup.PointStale = false;

    this->SetEntry(outcome.Lesion, pair + 1, followup);
  }

  emit Changed();
}

void mitk::LongiTrack::Case::Accept(const LesionUID& lesion, std::size_t timepoint)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (PointState::Proposed == entry.State)
  {
    entry.State = PointState::Accepted;
    entry.PointStale = false;
  }
  else if (PointState::Prompted == entry.State && entry.Unlocked)
  {
    entry.Unlocked = false;
  }
  else
  {
    mitkThrowException(InvalidActionException) << "Only a Proposed or an unlocked Prompted point can be accepted.";
  }

  this->SetEntry(lesion, timepoint, entry);
  emit Changed();
}

void mitk::LongiTrack::Case::MovePoint(const LesionUID& lesion, std::size_t timepoint, const Point3D& point)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (PointState::Proposed != entry.State && !(PointState::Prompted == entry.State && entry.Unlocked))
    mitkThrowException(InvalidActionException) << "Only a Proposed or an unlocked Prompted point can be moved.";

  entry.Point = point;
  this->SetEntry(lesion, timepoint, entry);
  emit Changed();
}

void mitk::LongiTrack::Case::Place(const LesionUID& lesion, std::size_t timepoint, const Point3D& point)
{
  this->EnsureNotBusy();
  auto entry = this->GetExistingEntry(lesion, timepoint);

  if (PointState::NoProposal != entry.State)
    mitkThrowException(InvalidActionException) << "A point can only be placed for an entry without proposal.";

  entry.State = PointState::Accepted;
  entry.Point = point;
  entry.PointStale = false;
  this->SetEntry(lesion, timepoint, entry);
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

  if (PointState::Proposed != entry.State && PointState::NoProposal != entry.State)
    mitkThrowException(InvalidActionException) << "Only a Proposed or NoProposal entry can end a chain.";

  const auto number = static_cast<Label::PixelType>(this->GetLesionNumber(lesion));

  // Absent means volume 0 and NotAssessable no volume, so a mask left from
  // before an Unlock must not survive as a stale volume.
  entry.State = state;
  entry.Point.reset();
  entry.Basis.reset();
  entry.MaskStale = false;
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
  emit Changed();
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

    if (!baseline.has_value() || !baseline->IsConfirmed() || !followup.has_value() || PointState::Accepted != followup->State)
      continue;

    if (followup->Basis.has_value() && !followup->MaskStale)
      continue;

    const bool baselineMaskNeeded = !baseline->Basis.has_value() || baseline->MaskStale;
    requests.push_back({ lesion, pair, baseline->Point.value(), followup->Point.value(),
      this->GetStart(lesion) == pair && baselineMaskNeeded });
  }

  return requests;
}

mitk::LongiTrack::SegmentationRequest mitk::LongiTrack::Case::GetResegmentationRequest(const LesionUID& lesion, std::size_t pair) const
{
  this->EnsurePair(pair);
  const auto baseline = this->GetEntry(lesion, pair);
  const auto followup = this->GetEntry(lesion, pair + 1);

  if (!baseline.has_value() || !baseline->IsConfirmed() || !followup.has_value() || PointState::Accepted != followup->State)
    mitkThrowException(InvalidActionException) << "Only a lesion confirmed on the baseline and Accepted on the follow-up can be segmented.";

  return { lesion, pair, baseline->Point.value(), followup->Point.value(), this->GetStart(lesion) == pair };
}

bool mitk::LongiTrack::Case::WouldOverwriteManualEdits(const SegmentationRequest& request) const
{
  if (this->IsEditedByHand(request.Lesion, request.Pair + 1))
    return true;

  return request.SegmentBaseline && this->IsEditedByHand(request.Lesion, request.Pair);
}

void mitk::LongiTrack::Case::ApplySegmentation(const SegmentationRequest& request, const TimepointMask& followup,
  const std::optional<TimepointMask>& baseline, const MaskProvenance& provenance)
{
  this->EnsureNotBusy();
  this->EnsurePair(request.Pair);

  const auto baselineEntry = this->GetEntry(request.Lesion, request.Pair);
  const auto followupEntry = this->GetEntry(request.Lesion, request.Pair + 1);

  if (!baselineEntry.has_value() || !baselineEntry->IsConfirmed() || !followupEntry.has_value() || PointState::Accepted != followupEntry->State)
    mitkThrowException(InvalidActionException) << "Lesion " << request.Lesion << " changed since its segmentation was requested.";

  if (request.SegmentBaseline != baseline.has_value())
    mitkThrowException(InvalidActionException) << "The masks do not match the request.";

  this->TransferAndRecord(request, request.Pair + 1, followup, provenance);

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
    this->AddLesionLabel(lesion, timepoint, entry);
  else
    WriteLesionEntry(entry, label);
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
