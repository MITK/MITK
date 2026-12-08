/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkSegChangeOperationApplier.h>

#include <mitkSegLabelPropModifyOperation.h>
#include <mitkSegGroupModifyOperation.h>
#include <mitkSegGroupInsertOperation.h>
#include <mitkSegGroupRemoveOperation.h>
#include <mitkSegSliceOperation.h>

#include <mitkSegTool2D.h>
#include <mitkRenderingManager.h>

#include <mitkUndoController.h>

// VTK
#include <vtkSmartPointer.h>


namespace
{
  /** Lock and visibility are view state and never undone on their own. A step that restores whole
   * labels keeps them as they are now, so that e.g. undoing a color change does not unlock a label
   * that was locked afterwards. Labels whose lock or visibility the step changed itself (e.g. by a
   * label preset), and labels that do not exist anymore, get the stored state. */
  mitk::MultiLabelSegmentation::ConstLabelVectorType KeepCurrentLockAndVisibility(
    const mitk::MultiLabelSegmentation::ConstLabelVectorType& labels,
    const mitk::SegGroupModifyOperation::LabelValueSetType& labelsWithChangedLockOrVisibility,
    const mitk::MultiLabelSegmentation* segmentation)
  {
    mitk::MultiLabelSegmentation::ConstLabelVectorType result;
    result.reserve(labels.size());

    for (const auto& label : labels)
    {
      mitk::Label::ConstPointer currentLabel;

      if (segmentation->ExistLabel(label->GetValue()) && 0 == labelsWithChangedLockOrVisibility.count(label->GetValue()))
        currentLabel = segmentation->GetLabel(label->GetValue());

      if (currentLabel.IsNull()
        || (currentLabel->GetLocked() == label->GetLocked() && currentLabel->GetVisible() == label->GetVisible()))
      {
        result.push_back(label);
        continue;
      }

      auto adaptedLabel = label->Clone();
      adaptedLabel->SetLocked(currentLabel->GetLocked());
      adaptedLabel->SetVisible(currentLabel->GetVisible());
      result.push_back(adaptedLabel.GetPointer());
    }

    return result;
  }

  /** The labels whose lock or visibility differs between the snapshots before and after a step. */
  mitk::SegGroupModifyOperation::LabelValueSetType GetLabelsWithChangedLockOrVisibility(
    const mitk::SegGroupModifyOperation& before, const mitk::SegGroupModifyOperation& after)
  {
    std::map<mitk::MultiLabelSegmentation::LabelValueType, mitk::Label::ConstPointer> labelsAfter;

    for (const auto groupID : after.GetLabelGroupIDs())
    {
      for (const auto& label : after.GetModifiedLabels(groupID))
        labelsAfter.emplace(label->GetValue(), label);
    }

    mitk::SegGroupModifyOperation::LabelValueSetType result;

    for (const auto groupID : before.GetLabelGroupIDs())
    {
      for (const auto& label : before.GetModifiedLabels(groupID))
      {
        const auto labelAfter = labelsAfter.find(label->GetValue());

        if (labelAfter != labelsAfter.end()
          && (labelAfter->second->GetLocked() != label->GetLocked() || labelAfter->second->GetVisible() != label->GetVisible()))
        {
          result.insert(label->GetValue());
        }
      }
    }

    return result;
  }

  void ApplyGroupModification(mitk::SegGroupModifyOperation* modOperation, mitk::MultiLabelSegmentation* segmentation)
  {
    bool modified = false;

    for (auto modifiedImageGroupID : modOperation->GetImageGroupIDs())
    {
      for (auto timeStep : modOperation->GetImageTimeSteps(modifiedImageGroupID))
      {
        auto modifiedImage = modOperation->GetModifiedGroupImage(modifiedImageGroupID, timeStep);
        segmentation->UpdateGroupImage(modifiedImageGroupID, modifiedImage, timeStep);
        modified = true;
      }
    }
    if (modified)
    {
      segmentation->Modified();
    }

    std::map<mitk::MultiLabelSegmentation::GroupIndexType, mitk::MultiLabelSegmentation::ConstLabelVectorType> replaceMap;

    for (auto modifiedGroupID : modOperation->GetLabelGroupIDs())
    {
      replaceMap.insert(std::make_pair(modifiedGroupID, KeepCurrentLockAndVisibility(modOperation->GetModifiedLabels(modifiedGroupID),
        modOperation->GetLabelsWithChangedLockOrVisibility(), segmentation)));
    }
    segmentation->ReplaceGroupLabels(replaceMap);

    for (auto modifiedGroupID : modOperation->GetNameGroupIDs())
    {
      segmentation->SetGroupName(modifiedGroupID, modOperation->GetModifiedName(modifiedGroupID));
    }
  }

  void ApplyGroupInsert(mitk::SegGroupInsertOperation* insertOperation, mitk::MultiLabelSegmentation* segmentation)
  {
    for (auto groupID : insertOperation->GetGroupIDs())
    {
      auto groupImage = insertOperation->GetGroupImage(groupID);
      if (groupImage.IsNull())
      {
        segmentation->InsertGroup(groupID, insertOperation->GetGroupLabels(groupID));
      }
      else
      {
        segmentation->InsertGroup(groupID, insertOperation->GetGroupImage(groupID), insertOperation->GetGroupLabels(groupID));
      }
    }
  }

  void ApplyGroupRemove(mitk::SegGroupRemoveOperation* removeOperation, mitk::MultiLabelSegmentation* segmentation)
  {
    // Highest index first: removing a group moves the groups behind it forward.
    const auto groupIDs = removeOperation->GetGroupIDs();

    for (auto groupID = groupIDs.rbegin(); groupID != groupIDs.rend(); ++groupID)
    {
      segmentation->RemoveGroup(*groupID);
    }
  }

  void ApplySliceOperation(mitk::SegSliceOperation* sliceOperation, mitk::MultiLabelSegmentation* segmentation)
  {
    auto relevantGroupImage = segmentation->GetGroupImage(sliceOperation->GetGroupID());
    mitk::SegTool2D::WriteSliceToVolume(relevantGroupImage, sliceOperation->GetSlicePlaneGeometry(), sliceOperation->GetSlice(), sliceOperation->GetTimeStep());
    mitk::SegTool2D::UpdateAllSurfaceInterpolations(segmentation, sliceOperation->GetTimeStep(), sliceOperation->GetSlicePlaneGeometry(), true);
  }

  void ApplyPropertyModification(mitk::SegLabelPropModifyOperation* labelPropModOperation, mitk::MultiLabelSegmentation* segmentation)
  {
    segmentation->ReplaceLabels(KeepCurrentLockAndVisibility(labelPropModOperation->GetModifiedLabels(), {}, segmentation));
  }
}


mitk::SegChangeOperationApplier::SegChangeOperationApplier()
{
}

mitk::SegChangeOperationApplier::~SegChangeOperationApplier()
{
}

void mitk::SegChangeOperationApplier::ExecuteOperation(Operation *operation)
{
  auto segOperation = dynamic_cast<SegChangeOperationBase*>(operation);

  // check if the operation is valid
  if (nullptr == segOperation || !segOperation->IsValid())
    return;

  auto segmentation = segOperation->GetSegmentation();

  if (auto modOperation = dynamic_cast<SegGroupModifyOperation*>(operation); nullptr != modOperation)
  {
    ApplyGroupModification(modOperation, segmentation);
  }
  else if (auto insertOperation = dynamic_cast<SegGroupInsertOperation*>(operation); nullptr != insertOperation)
  {
    ApplyGroupInsert(insertOperation, segmentation);
  }
  else if (auto removeOperation = dynamic_cast<SegGroupRemoveOperation*>(operation); nullptr != removeOperation)
  {
    ApplyGroupRemove(removeOperation, segmentation);
  }
  else if (auto sliceOperation = dynamic_cast<SegSliceOperation*>(operation); nullptr != sliceOperation)
  {
    ApplySliceOperation(sliceOperation, segmentation);
  }
  else if (auto labelPropModOperation = dynamic_cast<SegLabelPropModifyOperation*>(operation); nullptr != labelPropModOperation)
  {
    ApplyPropertyModification(labelPropModOperation, segmentation);
  }
}

mitk::SegChangeOperationApplier *mitk::SegChangeOperationApplier::GetInstance()
{
  static SegChangeOperationApplier s_Instance;
  return &s_Instance;
}

mitk::SegGroupModifyUndoRedoHelper::SegGroupModifyUndoRedoHelper(MultiLabelSegmentation* segmentation,
  const GroupIndexSetType& relevantGroupIDs, bool coverAllTimeSteps, TimeStepType timeStep,
  bool noLabels, bool noGroupImages, bool noNames) :
  m_Segmentation(segmentation), m_RelevantGroupIDs(relevantGroupIDs),
  m_CoverAllTimeSteps(coverAllTimeSteps), m_TimeStep(timeStep), m_NoLabels(noLabels), m_NoGroupImages(noGroupImages),
  m_NoNames(noNames), m_UndoOperation(nullptr)
{
  m_UndoOperation = SegGroupModifyOperation::CreatFromSegmentation(m_Segmentation, m_RelevantGroupIDs, m_CoverAllTimeSteps, m_TimeStep, m_NoLabels, m_NoGroupImages, m_NoNames);
}

mitk::SegGroupModifyUndoRedoHelper::~SegGroupModifyUndoRedoHelper()
{
  delete m_UndoOperation;
};

void mitk::SegGroupModifyUndoRedoHelper::RegisterUndoRedoOperationEvent(const std::string& description, bool joinPreviousStep)
{
  if (nullptr == m_UndoOperation)
    mitkThrow() << "Invalid usage of SegGroupModifyUndoRedoHelper. You can only call RegisterUndoRedoOperationEvent once.";

  // The undo stack undoes all operations of an event ID in one step.
  if (!joinPreviousStep)
  {
    UndoStackItem::IncCurrGroupEventId();
    UndoStackItem::IncCurrObjectEventId();
  }

  auto redoOperation =
    SegGroupModifyOperation::CreatFromSegmentation(m_Segmentation, m_RelevantGroupIDs, m_CoverAllTimeSteps, m_TimeStep,
      m_NoLabels, m_NoGroupImages, m_NoNames);

  const auto labelsWithChangedLockOrVisibility = GetLabelsWithChangedLockOrVisibility(*m_UndoOperation, *redoOperation);
  m_UndoOperation->SetLabelsWithChangedLockOrVisibility(labelsWithChangedLockOrVisibility);
  redoOperation->SetLabelsWithChangedLockOrVisibility(labelsWithChangedLockOrVisibility);

  OperationEvent* undoStackItem =
    new OperationEvent(SegChangeOperationApplier::GetInstance(), redoOperation, m_UndoOperation, description);
  m_UndoOperation = nullptr; //Ownership is now at undoStackItem

  UndoController::GetCurrentUndoModel()->SetOperationEvent(undoStackItem);
}


mitk::SegGroupInsertUndoRedoHelper::SegGroupInsertUndoRedoHelper(MultiLabelSegmentation* segmentation,
  const GroupIndexSetType& relevantGroupIDs, bool noLabels, bool noGroupImages) :
  m_Segmentation(segmentation), m_RelevantGroupIDs(relevantGroupIDs), m_NoLabels(noLabels), m_NoGroupImages(noGroupImages), m_UndoOperation(nullptr)
{
  m_UndoOperation = new SegGroupRemoveOperation(m_Segmentation, m_RelevantGroupIDs);
}

mitk::SegGroupInsertUndoRedoHelper::~SegGroupInsertUndoRedoHelper()
{
  delete m_UndoOperation;
};

void mitk::SegGroupInsertUndoRedoHelper::RegisterUndoRedoOperationEvent(const std::string& description, bool joinPreviousStep)
{
  if (nullptr == m_UndoOperation)
    mitkThrow() << "Invalid usage of SegGroupInsertUndoRedoHelper. You can only call RegisterUndoRedoOperationEvent once.";

  // The undo stack undoes all operations of an event ID in one step.
  if (!joinPreviousStep)
  {
    UndoStackItem::IncCurrGroupEventId();
    UndoStackItem::IncCurrObjectEventId();
  }

  auto redoOperation =
    SegGroupInsertOperation::CreateFromSegmentation(m_Segmentation, m_RelevantGroupIDs, m_NoLabels, m_NoGroupImages);

  OperationEvent* undoStackItem =
    new OperationEvent(SegChangeOperationApplier::GetInstance(), redoOperation, m_UndoOperation, description);
  m_UndoOperation = nullptr; //Ownership is now at undoStackItem

  UndoController::GetCurrentUndoModel()->SetOperationEvent(undoStackItem);
}


mitk::SegGroupRemoveUndoRedoHelper::SegGroupRemoveUndoRedoHelper(MultiLabelSegmentation* segmentation,
  const GroupIndexSetType& relevantGroupIDs, bool noLabels, bool noGroupImages) :
  m_Segmentation(segmentation), m_RelevantGroupIDs(relevantGroupIDs), m_UndoOperation(nullptr)
{
  m_UndoOperation = SegGroupInsertOperation::CreateFromSegmentation(m_Segmentation, m_RelevantGroupIDs, noLabels, noGroupImages);
}

mitk::SegGroupRemoveUndoRedoHelper::~SegGroupRemoveUndoRedoHelper()
{
  delete m_UndoOperation;
};

void mitk::SegGroupRemoveUndoRedoHelper::RegisterUndoRedoOperationEvent(const std::string& description)
{
  if (nullptr == m_UndoOperation)
    mitkThrow() << "Invalid usage of SegGroupRemoveUndoRedoHelper. You can only call RegisterUndoRedoOperationEvent once.";

  UndoStackItem::IncCurrGroupEventId();
  UndoStackItem::IncCurrObjectEventId();

  auto redoOperation = new SegGroupRemoveOperation(m_Segmentation, m_RelevantGroupIDs);

  OperationEvent* undoStackItem =
    new OperationEvent(SegChangeOperationApplier::GetInstance(), redoOperation, m_UndoOperation, description);
  m_UndoOperation = nullptr; //Ownership is now at undoStackItem

  UndoController::GetCurrentUndoModel()->SetOperationEvent(undoStackItem);
}

mitk::SegLabelPropModifyUndoRedoHelper::SegLabelPropModifyUndoRedoHelper(MultiLabelSegmentation* segmentation,
  const MultiLabelSegmentation::LabelValueVectorType& relevantLabels) :
  m_Segmentation(segmentation), m_RelevantLabels(relevantLabels), m_UndoOperation(nullptr)
{
  m_UndoOperation = SegLabelPropModifyOperation::CreatFromSegmentation(m_Segmentation, m_RelevantLabels);
}

mitk::SegLabelPropModifyUndoRedoHelper::~SegLabelPropModifyUndoRedoHelper()
{
  delete m_UndoOperation;
};

void mitk::SegLabelPropModifyUndoRedoHelper::RegisterUndoRedoOperationEvent(const std::string& description)
{
  if (nullptr == m_UndoOperation)
    mitkThrow() << "Invalid usage of SegLabelPropModifyUndoRedoHelper. You can only call RegisterUndoRedoOperationEvent once.";

  UndoStackItem::IncCurrGroupEventId();
  UndoStackItem::IncCurrObjectEventId();

  auto redoOperation = SegLabelPropModifyOperation::CreatFromSegmentation(m_Segmentation, m_RelevantLabels);

  OperationEvent* undoStackItem =
    new OperationEvent(SegChangeOperationApplier::GetInstance(), redoOperation, m_UndoOperation, description);
  m_UndoOperation = nullptr; //Ownership is now at undoStackItem

  UndoController::GetCurrentUndoModel()->SetOperationEvent(undoStackItem);
}
