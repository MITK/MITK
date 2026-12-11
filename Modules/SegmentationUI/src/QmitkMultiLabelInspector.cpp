/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMultiLabelInspector.h>

// mitk
#include <mitkRenderingManager.h>
#include <mitkTimeNavigationController.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkDICOMSegmentationPropertyHelper.h>

#include <mitkSegChangeOperationApplier.h>

// Qmitk
#include <QmitkCopyLabelToGroupDialog.h>
#include <QmitkMultiLabelTreeModel.h>
#include "QmitkFlatLabelInstanceProxyModel.h"
#include <QmitkLabelColorItemDelegate.h>
#include <QmitkLabelToggleItemDelegate.h>
#include <QmitkIconTheme.h>

// Qt
#include <QMenu>
#include <QLabel>
#include <QWidgetAction>
#include <QMessageBox>
#include <QKeyEvent>
#include <QCompleter>
#include <QTimer>

#include <QInputDialog>

#include <ui_QmitkMultiLabelInspectorControls.h>

QmitkMultiLabelInspector::QmitkMultiLabelInspector(QWidget* parent/* = nullptr*/)
  : QWidget(parent), m_Controls(std::make_unique<Ui::QmitkMultiLabelInspector>()), m_SegmentationNodeDataMTime(0), m_Completer(nullptr)
{
  m_Controls->setupUi(this);

  m_Model = new QmitkMultiLabelTreeModel(this);

  m_Controls->view->setModel(m_Model);

  m_ColorItemDelegate = new QmitkLabelColorItemDelegate(this);

  auto visibleIcon = QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/visible.svg"));
  auto invisibleIcon = QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/invisible.svg"));
  m_VisibilityItemDelegate = new QmitkLabelToggleItemDelegate(visibleIcon, invisibleIcon, this);

  auto lockIcon = QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/lock.svg"));
  auto unlockIcon = QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/unlock.svg"));
  m_LockItemDelegate = new QmitkLabelToggleItemDelegate(lockIcon, unlockIcon, this);

  auto* view = this->m_Controls->view;
  view->setItemDelegateForColumn(1, m_LockItemDelegate);
  view->setItemDelegateForColumn(2, m_ColorItemDelegate);
  view->setItemDelegateForColumn(3, m_VisibilityItemDelegate);

  auto* header = view->header();
  header->setSectionResizeMode(0,QHeaderView::Stretch);
  header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  header->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  header->setSectionResizeMode(3, QHeaderView::ResizeToContents);
  view->setContextMenuPolicy(Qt::CustomContextMenu);

  m_Completer = new QCompleter(this);
  this->RefreshCompleter();

  auto labelSearchBox = m_Controls->labelSearchBox;
  labelSearchBox->setCompleter(m_Completer);

  connect(m_Model, &QAbstractItemModel::modelReset, this, &QmitkMultiLabelInspector::OnModelReset);
  connect(m_Model, &QAbstractItemModel::dataChanged, this, &QmitkMultiLabelInspector::OnDataChanged);
  connect(m_Model, &QmitkMultiLabelTreeModel::modelChanged, this, &QmitkMultiLabelInspector::OnModelChanged);
  connect(view->selectionModel(), SIGNAL(selectionChanged(const QItemSelection&, const QItemSelection&)), SLOT(OnChangeModelSelection(const QItemSelection&, const QItemSelection&)));
  connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this, &QmitkMultiLabelInspector::CurrentItemChanged);
  connect(view, &QAbstractItemView::customContextMenuRequested, this, &QmitkMultiLabelInspector::OnContextMenuRequested);
  connect(view, &QAbstractItemView::doubleClicked, this, &QmitkMultiLabelInspector::OnItemDoubleClicked);
  connect(view, &QAbstractItemView::entered, this, &QmitkMultiLabelInspector::OnEntered);
  connect(view, &QmitkMultiLabelTreeView::MouseLeave, this, &QmitkMultiLabelInspector::OnMouseLeave);

  connect(labelSearchBox, &QLineEdit::returnPressed, this, &QmitkMultiLabelInspector::OnSearchLabel);
  connect(m_Completer, qOverload<const QModelIndex&>(&QCompleter::activated), this, &QmitkMultiLabelInspector::OnCompleterActivated);
}

void QmitkMultiLabelInspector::RefreshCompleter()
{
  if (!m_Model || !m_Completer) return;

  auto proxy = new QmitkFlatLabelInstanceProxyModel(this);
  proxy->setSourceModel(m_Model);
  m_Completer->setModel(nullptr);
  m_Completer->setModel(proxy);
  m_Completer->setCaseSensitivity(Qt::CaseInsensitive);
  m_Completer->setCompletionColumn(0);
  m_Completer->setCompletionMode(QCompleter::PopupCompletion);
  m_Completer->setFilterMode(Qt::MatchContains);
}

QmitkMultiLabelInspector::~QmitkMultiLabelInspector()
{
}

void QmitkMultiLabelInspector::Initialize()
{
  m_LastValidSelectedLabels = {};
  m_ModelManipulationOngoing = false;

  // Single selection mode preselects the active label, so that consumers that write the selection
  // back as active label keep it. It is read before the model reset, as consumers may react to the
  // selection signals of the reset already.
  const auto* activeLabel = m_Segmentation.IsNotNull() ? m_Segmentation->GetActiveLabel() : nullptr;
  const auto activeLabelValue = nullptr != activeLabel
    ? activeLabel->GetValue()
    : mitk::MultiLabelSegmentation::UNLABELED_VALUE;

  m_Model->SetSegmentation(m_Segmentation);
  m_Controls->view->expandAll();

  if (m_Segmentation.IsNotNull() && !this->GetMultiSelectionMode() && m_Segmentation->GetTotalNumberOfLabels() > 0)
  {
    auto labelIndex = m_Model->indexOfLabel(activeLabelValue);

    if (!labelIndex.isValid())
      labelIndex = m_Model->FirstLabelInstanceIndex(QModelIndex());

    const auto labelVariant = labelIndex.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole);

    if (labelVariant.isValid())
    {
      this->SetSelectedLabel(labelVariant.value<LabelValueType>());
      m_Controls->view->selectionModel()->setCurrentIndex(labelIndex, QItemSelectionModel::NoUpdate);
    }
  }
  else if (m_Segmentation.IsNotNull() && m_Segmentation->GetTotalNumberOfLabels() == 0)
  {
    //Without labels nothing can be selected, as groups are not selectable. Focussing the first
    //group still gives group wide operations (e.g. removing a group) a defined target.
    auto firstIndex = m_Model->indexOfGroup(0);

    if (firstIndex.isValid())
      m_Controls->view->selectionModel()->setCurrentIndex(firstIndex, QItemSelectionModel::NoUpdate);
  }

  this->RefreshCompleter();
  m_Controls->labelSearchBox->setEnabled(m_Segmentation.IsNotNull());
}

void QmitkMultiLabelInspector::SetMultiSelectionMode(bool multiMode)
{
  m_Controls->view->setSelectionMode(multiMode
     ? QAbstractItemView::SelectionMode::MultiSelection
     : QAbstractItemView::SelectionMode::SingleSelection);
}

bool QmitkMultiLabelInspector::GetMultiSelectionMode() const
{
  return QAbstractItemView::SelectionMode::MultiSelection == m_Controls->view->selectionMode();
}

void QmitkMultiLabelInspector::SetAllowVisibilityModification(bool visibilityMod)
{
  m_AllowVisibilityModification = visibilityMod;
  this->m_Model->SetAllowVisibilityModification(visibilityMod);
}

void QmitkMultiLabelInspector::SetAllowLabelModification(bool labelMod)
{
  m_AllowLabelModification = labelMod;
}

bool QmitkMultiLabelInspector::GetAllowVisibilityModification() const
{
  return m_AllowVisibilityModification;
}

void QmitkMultiLabelInspector::SetAllowLockModification(bool lockMod)
{
  m_AllowLockModification = lockMod;
  this->m_Model->SetAllowLockModification(lockMod);
}

bool QmitkMultiLabelInspector::GetAllowLockModification() const
{
  return m_AllowLockModification;
}

bool QmitkMultiLabelInspector::GetAllowLabelModification() const
{
  return m_AllowLabelModification;
}

void QmitkMultiLabelInspector::SetDefaultLabelNaming(bool defaultLabelNaming)
{
  m_DefaultLabelNaming = defaultLabelNaming;
}

void QmitkMultiLabelInspector::SetMultiLabelSegmentation(mitk::MultiLabelSegmentation* segmentation)
{
  if (segmentation != m_Segmentation)
  {
    m_Segmentation = segmentation;
    this->Initialize();
    emit SegmentationChanged();
  }
}

mitk::MultiLabelSegmentation* QmitkMultiLabelInspector::GetMultiLabelSegmentation() const
{
  return m_Segmentation;
}

void QmitkMultiLabelInspector::SetMultiLabelNode(mitk::DataNode* node)
{
  if (node != this->m_SegmentationNode.GetPointer())
  {
    m_SegmentationObserver.Reset();
    m_SegmentationNode = node;
    m_LabelHighlightGuard.SetSegmentationNode(m_SegmentationNode);
    m_SegmentationNodeDataMTime = 0;

    if (m_SegmentationNode.IsNotNull())
    {
      auto& widget = *this;
      auto checkAndSetSeg = [&widget, node](const itk::EventObject&)
        {
          if (widget.m_SegmentationNodeDataMTime < node->GetDataReferenceChangedTime())
          {
            auto newSeg = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());
            if (nullptr == newSeg) mitkThrow() << "Invalid usage. Node set does not contain a segmentation.";

            widget.m_SegmentationNodeDataMTime = node->GetDataReferenceChangedTime();
            widget.SetMultiLabelSegmentation(newSeg);
          }
        };

      m_SegmentationObserver.Reset(node, itk::ModifiedEvent(), checkAndSetSeg);
      checkAndSetSeg(itk::ModifiedEvent());
    }
    else
    {
      this->SetMultiLabelSegmentation(nullptr);
    }
  }
}

mitk::DataNode* QmitkMultiLabelInspector::GetMultiLabelNode() const
{
  return m_SegmentationNode;
}


bool QmitkMultiLabelInspector::GetModelManipulationOngoing() const
{
  return m_ModelManipulationOngoing;
}

const mitk::LabelSuggestionHelper* QmitkMultiLabelInspector::GetLabelSuggestionHelper() const
{
  return m_SuggestionHelper;
}

void QmitkMultiLabelInspector::SetLabelSuggestionHelper(const mitk::LabelSuggestionHelper* suggestionHelper)
{
  m_SuggestionHelper = suggestionHelper;
}


void QmitkMultiLabelInspector::OnModelReset()
{
  m_LastValidSelectedLabels = {};
  m_ModelManipulationOngoing = false;
}

QmitkMultiLabelInspector::LabelValueVectorType FilterValidLabels(QmitkMultiLabelInspector::LabelValueVectorType labelValues, mitk::MultiLabelSegmentation* segmentation)
{
  mitk::MultiLabelSegmentation::LabelValueVectorType validLabels;
  std::copy_if(labelValues.cbegin(), labelValues.cend(),
    std::back_inserter(validLabels),
    [segmentation](mitk::MultiLabelSegmentation::LabelValueType x) { return segmentation->ExistLabel(x); });

  return validLabels;
}

void QmitkMultiLabelInspector::OnModelChanged()
{
  // A highlighted label that is gone, e.g. by undo, would leave all other labels dimmed.
  if (m_Segmentation.IsNotNull())
  {
    const auto highlightedLabels = m_LabelHighlightGuard.GetHighlightedLabels();
    const auto existingLabels = FilterValidLabels(highlightedLabels, m_Segmentation);

    if (existingLabels.size() != highlightedLabels.size())
      m_LabelHighlightGuard.SetHighlightedLabels(existingLabels);
  }

  if (!m_ModelManipulationOngoing)
  { //the model was changed externally and not by this instance
    //ensure that selection state is still valid
    //If this instance is manipulating it, it will take care of direct selection directly

    QmitkMultiLabelInspector::LabelValueVectorType validLabels;

    if (m_CheckSelectionDueToExternalModelChange)
    { //selection model tried an update while label model was still updating.
      //check selection now for validity and use it if appropriated.
      m_CheckSelectionDueToExternalModelChange = false;
      validLabels = FilterValidLabels(GetSelectedLabelsFromSelectionModel(), this->GetMultiLabelSegmentation());
    }

    if (validLabels.empty())
    {
      //empty selections are not allowed by UI interactions, there should always be at least one valid label selected.
      //but selections are e.g. also cleared if the model is updated (e.g. due to addition of labels).
      //In this case all valid elements of m_LastValidSelectedLabels should be used.
      validLabels = FilterValidLabels(m_LastValidSelectedLabels, this->GetMultiLabelSegmentation());
    }

    if (validLabels.empty() && m_Model->GetNearestLabelValueToLastChange() != mitk::MultiLabelSegmentation::UNLABELED_VALUE)
    {
      //we use the nearest existing label as valid value, like we do it in DeletLabelInternal
      validLabels = { m_Model->GetNearestLabelValueToLastChange() };
    }

    if (!validLabels.empty())
    {
      UpdateSelectionModel(validLabels);

      // The selection model reports no change if the view already shows exactly these labels,
      // e.g. after an undo removed one of several selected labels. The nearest label may be gone
      // from the segmentation already, while its own removal is still to be signaled.
      const auto existingLabels = FilterValidLabels(validLabels, this->GetMultiLabelSegmentation());

      if (!existingLabels.empty() && existingLabels != m_LastValidSelectedLabels)
      {
        m_LastValidSelectedLabels = existingLabels;
        emit CurrentSelectionChanged(GetSelectedLabels());
      }
    }
    else
    {
      m_LastValidSelectedLabels = {};
      emit CurrentSelectionChanged(GetSelectedLabels());
    }
  }
}

void QmitkMultiLabelInspector::OnDataChanged(const QModelIndex& topLeft, const QModelIndex& /*bottomRight*/,
  const QList<int>& /*roles*/)
{
  if (!m_ModelManipulationOngoing && topLeft.isValid())
    m_Controls->view->expand(topLeft);
}

void QmitkMultiLabelInspector::SetSelectedLabels(const LabelValueVectorType& selectedLabels)
{
  if (mitk::Equal(this->GetSelectedLabels(), selectedLabels))
  {
    return;
  }

  this->UpdateSelectionModel(selectedLabels);
  m_LastValidSelectedLabels = selectedLabels;
}

void QmitkMultiLabelInspector::UpdateSelectionModel(const LabelValueVectorType& selectedLabels)
{
  // create new selection by retrieving the corresponding indexes of the labels
  QItemSelection newCurrentSelection;
  for (const auto& labelID : selectedLabels)
  {
    QModelIndexList matched = m_Model->match(m_Model->index(0, 0), QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole, QVariant(labelID), 1, Qt::MatchRecursive);
    if (!matched.empty())
    {
      newCurrentSelection.select(matched.front(), matched.front());
    }
  }

  m_Controls->view->selectionModel()->select(newCurrentSelection, QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Current);

  // Removed rows can take the current index with them, e.g. both instance rows when a label is down to
  // one instance. Keyboard and context menu actions work on the current index.
  if (!m_Controls->view->currentIndex().isValid() && !newCurrentSelection.isEmpty())
    m_Controls->view->selectionModel()->setCurrentIndex(newCurrentSelection.indexes().front(), QItemSelectionModel::NoUpdate);
}

void QmitkMultiLabelInspector::SetSelectedLabel(mitk::MultiLabelSegmentation::LabelValueType selectedLabel)
{
  this->SetSelectedLabels({ selectedLabel });
}

QmitkMultiLabelInspector::LabelValueVectorType QmitkMultiLabelInspector::GetSelectedLabelsFromSelectionModel() const
{
  LabelValueVectorType result;
  QModelIndexList selectedIndexes = m_Controls->view->selectionModel()->selectedIndexes();
  for (const auto& index : std::as_const(selectedIndexes))
  {
    QVariant qvariantDataNode = m_Model->data(index, QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole);
    if (qvariantDataNode.canConvert<mitk::MultiLabelSegmentation::LabelValueType>())
    {
      result.push_back(qvariantDataNode.value<mitk::MultiLabelSegmentation::LabelValueType>());
    }
  }
  return result;
}

QmitkMultiLabelInspector::LabelValueVectorType QmitkMultiLabelInspector::GetSelectedLabels() const
{
  return m_LastValidSelectedLabels;
}

mitk::Label* QmitkMultiLabelInspector::GetFirstSelectedLabelObject() const
{
  if (m_LastValidSelectedLabels.empty() || m_Segmentation.IsNull())
    return nullptr;

  return m_Segmentation->GetLabel(m_LastValidSelectedLabels.front());
}

void QmitkMultiLabelInspector::OnChangeModelSelection(const QItemSelection& /*selected*/, const QItemSelection& /*deselected*/)
{
  if (!m_ModelManipulationOngoing)
  {
    if(!m_Model->GetModelUpdateOngoing())
    {
      auto internallySelectedLabels = this->GetSelectedLabelsFromSelectionModel();
      auto validLabels = FilterValidLabels(internallySelectedLabels, this->GetMultiLabelSegmentation());

      if (internallySelectedLabels.size() == validLabels.size())
      { //all labels selected by the selection model are valid
        //set the state of this instance accordingly
        m_LastValidSelectedLabels = validLabels;
        emit CurrentSelectionChanged(GetSelectedLabels());
      }
      else if (!validLabels.empty())
      { //only a part of the selection model is valid. Update it accordingly, this will
        //lead to a re-triggering of this function
        UpdateSelectionModel(validLabels);
      }
      else
      {
        //empty selections are not allowed by UI interactions, there should always be at least one valid label selected.
        //but selections are e.g. also cleared if the model is updated (e.g. due to addition of labels).
        //In this case all valid elements of m_LastValidSelectedLabels should be used.
        validLabels = FilterValidLabels(m_LastValidSelectedLabels, this->GetMultiLabelSegmentation());

        if (validLabels.empty() && m_Model->GetNearestLabelValueToLastChange() != mitk::MultiLabelSegmentation::UNLABELED_VALUE)
        {
          //we use the nearest existing label as valid value, like we do it in DeletLabelInternal
          validLabels = { m_Model->GetNearestLabelValueToLastChange() };
        }

        if (!validLabels.empty())
        {
          UpdateSelectionModel(validLabels);
        }
        else
        {
          m_LastValidSelectedLabels = {};
          emit CurrentSelectionChanged(GetSelectedLabels());
        }
      }
    }
    else
    { //the model is changed by an external source (not by this instance; e.g. an undo operation or another instance)
      //need to check the selection after the model change is needed
      m_CheckSelectionDueToExternalModelChange = true;
    }
  }
}

void QmitkMultiLabelInspector::WaitCursorOn() const
{
  QApplication::setOverrideCursor(QCursor(Qt::WaitCursor));
}

void QmitkMultiLabelInspector::WaitCursorOff() const
{
  this->RestoreOverrideCursor();
}

void QmitkMultiLabelInspector::RestoreOverrideCursor() const
{
  QApplication::restoreOverrideCursor();
}

mitk::Label* QmitkMultiLabelInspector::GetCurrentLabel() const
{
  auto currentIndex = this->m_Controls->view->currentIndex();
  auto labelVariant = currentIndex.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelDataRole);
  mitk::Label::Pointer currentIndexLabel = nullptr;

  if (labelVariant.isValid())
  {
    auto uncastedLabel = labelVariant.value<void*>();
    currentIndexLabel = static_cast<mitk::Label*>(uncastedLabel);
  }
  return currentIndexLabel;
}

QmitkMultiLabelInspector::IndexLevelType QmitkMultiLabelInspector::GetCurrentLevelType() const
{
  auto currentIndex = this->m_Controls->view->currentIndex();
  auto labelInstanceVariant = currentIndex.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceDataRole);
  auto labelVariant = currentIndex.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelDataRole);

  if (labelInstanceVariant.isValid() )
  {
    return IndexLevelType::LabelInstance;
  }
  else if (labelVariant.isValid())
  {
    return IndexLevelType::LabelClass;
  }

  return IndexLevelType::Group;
}

QmitkMultiLabelInspector::LabelValueVectorType QmitkMultiLabelInspector::GetCurrentlyAffactedLabelInstances() const
{
  auto currentIndex = m_Controls->view->currentIndex();
  return m_Model->GetLabelsInSubTree(currentIndex);
}

std::optional<mitk::MultiLabelSegmentation::GroupIndexType> QmitkMultiLabelInspector::GetCurrentGroupID() const
{
  const auto groupIDVariant = m_Controls->view->currentIndex().data(QmitkMultiLabelTreeModel::ItemModelRole::GroupIDRole);

  if (!groupIDVariant.isValid())
    return std::nullopt;

  return groupIDVariant.value<mitk::MultiLabelSegmentation::GroupIndexType>();
}

std::optional<mitk::MultiLabelSegmentation::GroupIndexType> QmitkMultiLabelInspector::GetGroupIDForRemoval() const
{
  if (m_Segmentation.IsNull())
    return std::nullopt;

  const auto* selectedLabel = this->GetFirstSelectedLabelObject();

  if (nullptr != selectedLabel)
    return m_Segmentation->GetGroupIndexOfLabel(selectedLabel->GetValue());

  return this->GetCurrentGroupID();
}

QmitkMultiLabelInspector::LabelValueVectorType QmitkMultiLabelInspector::GetLabelInstancesOfSelectedFirstLabel() const
{
  if (m_Segmentation.IsNull())
    return {};

  if (this->GetSelectedLabels().empty())
    return {};

  const auto index = m_Model->indexOfLabel(this->GetSelectedLabels().front());
  return m_Model->GetLabelInstancesOfSameLabelClass(index);
}

mitk::Label* QmitkMultiLabelInspector::AddNewLabelInstanceInternal(mitk::Label* templateLabel)
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of AddNewLabelInstance.";

  if (nullptr == templateLabel)
    mitkThrow() << "QmitkMultiLabelInspector is in an invalid state. AddNewLabelInstanceInternal was called with a non existing label as template";

  if (m_SuggestionHelper.IsNotNull())
  {
    auto suggestionPrefs = mitk::LabelSuggestionHelper::GetSuggestionPreferences();
    if (suggestionPrefs.enforceSuggestions && !m_SuggestionHelper->IsNewInstanceAllowed(m_Segmentation, templateLabel->GetName()))
      mitkThrow() << "QmitkMultiLabelInspector is in an invalid state. AddNewLabelInstanceInternal was called for a template label that is not allowed to have (further) instances.";
  }
  auto groupID = m_Segmentation->GetGroupIndexOfLabel(templateLabel->GetValue());

  mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, { groupID },
    false, 0, false, true, true);

  m_ModelManipulationOngoing = true;
  auto newLabel = m_Segmentation->AddLabel(templateLabel, groupID, true);
  //remove properties that where copied by the template but are instance specific
  newLabel->ResetCenterOfMass();
  // Reset provenance to the fresh, undeclared construction state so first-use detection works on the
  // duplicate: Undefined type and no algorithm_name property (both setters remove the property on an
  // empty/Undefined value, so GetAlgorithmName() falls back to the "MITK Segmentation" prefix). This
  // runs before RegisterUndoRedoOperationEvent below, so undo/redo capture the reset state.
  newLabel->SetAlgorithmType(mitk::Label::AlgorithmType::Undefined);
  newLabel->SetAlgorithmName("");

  m_Segmentation->SetActiveLabel(newLabel->GetValue());
  m_ModelManipulationOngoing = false;

  undoRedoGenerator.RegisterUndoRedoOperationEvent("Add label instance \"" + mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, newLabel) + "\"");

  this->SetSelectedLabel(newLabel->GetValue());

  auto index = m_Model->indexOfLabel(newLabel->GetValue());
  if (index.isValid())
  {
    m_Controls->view->expand(index.parent());
  }
  else
  {
    mitkThrow() << "Segmentation or QmitkMultiLabelTreeModel is in an invalid state. Label is not present in the model after adding it to the segmentation. Label value: " << newLabel->GetValue();
  }

  emit ModelUpdated();
  return newLabel;
}

mitk::Label* QmitkMultiLabelInspector::AddNewLabelInstance()
{
  auto currentLabel = this->GetFirstSelectedLabelObject();
  if (nullptr == currentLabel)
    return nullptr;

  auto result = this->AddNewLabelInstanceInternal(currentLabel);

  // this is needed as workaround for (T27307). It circumvents the fact that modifications
  // of data (here the segmentation) does not directly trigger the modification of the
  // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
  // listens to the datastorage for modification would not get notified.
  if (m_SegmentationNode.IsNotNull())
  {
    m_SegmentationNode->Modified();
  }

  return result;
}

mitk::Label* QmitkMultiLabelInspector::AddNewLabelInternal(const mitk::MultiLabelSegmentation::GroupIndexType& containingGroup,
  bool skipNamingPrompt, bool registerUndoStep)
{
  auto newLabel = mitk::LabelSetImageHelper::CreateNewLabel(m_Segmentation);

  bool canceled = false;
  if (!skipNamingPrompt)
  {
    auto suggestionPref = mitk::LabelSuggestionHelper::GetSuggestionPreferences();
    if (!m_DefaultLabelNaming || suggestionPref.enforceSuggestions)
      emit LabelRenameRequested(newLabel, false, canceled);
  }

  if (canceled) return nullptr;

  // A label named like a class of its group is another instance of that class.
  mitk::LabelSetImageHelper::ApplyLabelClassProperties(newLabel, m_Segmentation, containingGroup);

  std::optional<mitk::SegGroupModifyUndoRedoHelper> undoRedoGenerator;
  if (registerUndoStep)
  {
    undoRedoGenerator.emplace(m_Segmentation, mitk::SegGroupModifyUndoRedoHelper::GroupIndexSetType{ containingGroup },
      false, 0, false, true, true);
  }

  m_ModelManipulationOngoing = true;
  m_Segmentation->AddLabel(newLabel, containingGroup, false);
  m_Segmentation->SetActiveLabel(newLabel->GetValue());
  m_ModelManipulationOngoing = false;

  if (undoRedoGenerator.has_value())
    undoRedoGenerator->RegisterUndoRedoOperationEvent("Add label \""+ mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, newLabel)+"\"");

  this->SetSelectedLabel(newLabel->GetValue());

  auto index = m_Model->indexOfLabel(newLabel->GetValue());

  if (!index.isValid())
    mitkThrow() << "Segmentation or QmitkMultiLabelTreeModel is in an invalid state. Label is not present in the "
                   "model after adding it to the segmentation. Label value: " << newLabel->GetValue();

  m_Controls->view->expand(index.parent());

  emit ModelUpdated();

  return newLabel;
}

mitk::Label* QmitkMultiLabelInspector::AddNewLabel(bool skipNamingPrompt)
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of AddNewLabel.";

  if (m_Segmentation.IsNull())
  {
    return nullptr;
  }

  auto currentLabel = this->GetFirstSelectedLabelObject();
  mitk::MultiLabelSegmentation::GroupIndexType groupID = nullptr != currentLabel
    ? m_Segmentation->GetGroupIndexOfLabel(currentLabel->GetValue())
    : this->GetCurrentGroupID().value_or(0);

  auto result = AddNewLabelInternal(groupID, skipNamingPrompt);

  // this is needed as workaround for (T27307). It circumvents the fact that modifications
  // of data (here the segmentation) does not directly trigger the modification of the
  // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
  // listens to the datastorage for modification would not get notified.
  if (m_SegmentationNode.IsNotNull())
  {
    m_SegmentationNode->Modified();
  }

  return result;
}

void QmitkMultiLabelInspector::DeleteLabelInstance()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of DeleteLabelInstance.";

  if (m_Segmentation.IsNull())
    return;

  auto label = this->GetFirstSelectedLabelObject();

  if (nullptr == label)
    return;

  auto index = m_Model->indexOfLabel(label->GetValue());
  auto instanceName = index.data(Qt::DisplayRole);

  auto question = "Do you really want to delete label instance \"" + instanceName.toString() + "\"?";
  auto answer = QMessageBox::question(this->window(), QString("Delete label instances"), question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answer == QMessageBox::Yes)
  {
    this->DeleteLabelInternal({ label->GetValue() });

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
}

void QmitkMultiLabelInspector::DeleteLabel()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of DeleteLabel.";

  if (m_Segmentation.IsNull())
    return;

  const auto label = this->GetFirstSelectedLabelObject();

  if (nullptr == label)
    return;

  const auto relevantLabels = this->GetLabelInstancesOfSelectedFirstLabel();

  if (relevantLabels.empty())
    return;

  auto question = "Do you really want to delete label \"" + QString::fromStdString(label->GetName());
  question = relevantLabels.size()==1 ? question + "\"?" : question + "\" with all "+QString::number(relevantLabels.size()) +" instances?";

  auto answer = QMessageBox::question(this->window(), QString("Delete label"), question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answer == QMessageBox::Yes)
  {
    this->DeleteLabelInternal(relevantLabels);

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
}

void QmitkMultiLabelInspector::DeleteLabelInternal(const LabelValueVectorType& labelValues)
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of DeleteLabelInternal.";

  if (m_Segmentation.IsNull() || labelValues.empty())
  {
    return;
  }

  this->WaitCursorOn();

  mitk::SegGroupModifyUndoRedoHelper::GroupIndexSetType containingGroups;
  for (const auto label : labelValues) containingGroups.insert(m_Segmentation->GetGroupIndexOfLabel(label));
  auto deletedLabelName = mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, m_Segmentation->GetLabel(labelValues.front()));
  mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, containingGroups, true);

  m_ModelManipulationOngoing = true;

  m_Segmentation->RemoveLabels(labelValues);

  m_ModelManipulationOngoing = false;

  std::ostringstream stream;
  stream << "Remove labels \"" << deletedLabelName << "\"";
  if (labelValues.size() > 1)
  {
    stream << "and " << labelValues.size() - 1 << "other labels";
  }
  undoRedoGenerator.RegisterUndoRedoOperationEvent(stream.str());

  this->WaitCursorOff();

  auto validSelectedLabels = FilterValidLabels(m_LastValidSelectedLabels, this->GetMultiLabelSegmentation());
  if (validSelectedLabels.empty())
  {
    auto newLabelValue = m_Model->GetNearestLabelValueToLastChange();
    if (newLabelValue != mitk::MultiLabelSegmentation::UNLABELED_VALUE)
    {
      this->SetSelectedLabel(newLabelValue);

      auto index = m_Model->indexOfLabel(newLabelValue); //we have to get index again, because it could have changed due to remove operation.
      if (index.isValid())
      {
        m_Controls->view->expand(index.parent());
      }
      else
      {
        mitkThrow() << "Segmentation or QmitkMultiLabelTreeModel is in an invalid state. Label is not present in the model after adding it to the segmentation. Label value: " << newLabelValue;
      }
    }
    else
    {
      this->SetSelectedLabels({});
    }
  }

  emit ModelUpdated();
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

mitk::Label* QmitkMultiLabelInspector::AddNewGroup()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of AddNewLabel.";

  if (m_Segmentation.IsNull())
  {
    return nullptr;
  }

  mitk::MultiLabelSegmentation::GroupIndexType groupID = 0;
  mitk::Label* newLabel = nullptr;
  m_ModelManipulationOngoing = true;
  try
  {
    this->WaitCursorOn();

    groupID = m_Segmentation->AddGroup();

    // The group and its first label are one undo step, so the step is registered once the label is
    // there and redo restores both. If naming the label is canceled, the step is the group alone.
    mitk::SegGroupInsertUndoRedoHelper undoRedoGenerator(m_Segmentation, { groupID }, false, true);

    this->WaitCursorOff();

    newLabel = this->AddNewLabelInternal(groupID, false, false);

    undoRedoGenerator.RegisterUndoRedoOperationEvent("Insert new group \"" + mitk::LabelSetImageHelper::CreateDisplayGroupName(m_Segmentation, groupID) + "\"");
  }
  catch (mitk::Exception& e)
  {
    this->WaitCursorOff();
    m_ModelManipulationOngoing = false;
    MITK_ERROR << "Exception caught: " << e.GetDescription();
    QMessageBox::information(this->window(), "Add group", "Could not add a new group. See error log for details.");
  }
  m_ModelManipulationOngoing = false;

  emit ModelUpdated();

  // this is needed as workaround for (T27307). It circumvents the fact that modifications
  // of data (here the segmentation) does not directly trigger the modification of the
  // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
  // listens to the datastorage for modification would not get notified.
  if (m_SegmentationNode.IsNotNull())
  {
    m_SegmentationNode->Modified();
  }

  return newLabel;
}

void QmitkMultiLabelInspector::RemoveGroupInternal(const mitk::MultiLabelSegmentation::GroupIndexType& groupID)
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of RemoveLabel.";

  if (m_Segmentation.IsNull())
    return;

  if (m_Segmentation->GetNumberOfGroups() < 2)
    return;

  try
  {
    this->WaitCursorOn();
    mitk::SegGroupRemoveUndoRedoHelper undoRedoGenerator(m_Segmentation, { groupID });
    auto deletedGroupName = mitk::LabelSetImageHelper::CreateDisplayGroupName(m_Segmentation, groupID);

    m_ModelManipulationOngoing = true;
    m_Segmentation->RemoveGroup(groupID);
    m_ModelManipulationOngoing = false;

    undoRedoGenerator.RegisterUndoRedoOperationEvent("Remove group \"" + deletedGroupName + "\"");
    this->WaitCursorOff();
  }
  catch (mitk::Exception& e)
  {
    m_ModelManipulationOngoing = false;
    this->WaitCursorOff();
    MITK_ERROR << "Exception caught: " << e.GetDescription();
    QMessageBox::information(this->window(), "Delete group", "Could not delete the currently active group. See error log for details.");
    return;
  }

  auto validSelectedLabels = FilterValidLabels(m_LastValidSelectedLabels, this->GetMultiLabelSegmentation());
  if (validSelectedLabels.empty())
  {
    auto newLabelValue = m_Model->GetNearestLabelValueToLastChange();
    if (newLabelValue != mitk::MultiLabelSegmentation::UNLABELED_VALUE)
    {
      this->SetSelectedLabel(newLabelValue);

      auto index = m_Model->indexOfLabel(newLabelValue); //we have to get index again, because it could have changed due to remove operation.
      if (index.isValid())
      {
        m_Controls->view->expand(index.parent());
      }
      else
      {
        mitkThrow() << "Segmentation or QmitkMultiLabelTreeModel is in an invalid state. Label is not present in the model after adding it to the segmentation. Label value: " << newLabelValue;
      }
    }
    else
    {
      this->SetSelectedLabels({});
    }
  }

  emit ModelUpdated();
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkMultiLabelInspector::RemoveGroupWithConfirmation(mitk::MultiLabelSegmentation::GroupIndexType groupID)
{
  auto groupName = QString::fromStdString(mitk::LabelSetImageHelper::CreateDisplayGroupName(m_Segmentation, groupID));

  auto question = QStringLiteral("Do you really want to delete group \"%1\" including all of its labels?").arg(groupName);
  auto answer = QMessageBox::question(this->window(), QString("Delete group \"%1\"").arg(groupName), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

  if (answer != QMessageBox::Yes)
    return;

  this->RemoveGroupInternal(groupID);

  // this is needed as workaround for (T27307). It circumvents the fact that modifications
  // of data (here the segmentation) does not directly trigger the modification of the
  // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
  // listens to the datastorage for modification would not get notified.
  if (m_SegmentationNode.IsNotNull())
  {
    m_SegmentationNode->Modified();
  }
}

void QmitkMultiLabelInspector::RemoveGroup()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of RemoveLabel.";

  if (m_Segmentation.IsNull())
    return;

  if (m_Segmentation->GetNumberOfGroups() < 2)
  {
    QMessageBox::information(this->window(), "Delete group", "Cannot delete last remaining group. A segmentation must contain at least a single group.");
    return;
  }

  const auto groupID = this->GetGroupIDForRemoval();

  if (!groupID.has_value())
    return;

  this->RemoveGroupWithConfirmation(groupID.value());
}

void QmitkMultiLabelInspector::OnDeleteGroup()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of RemoveGroupInternal.";

  if (m_Segmentation.IsNull())
    return;

  const auto groupID = this->GetCurrentGroupID();

  if (groupID.has_value())
    this->RemoveGroupWithConfirmation(groupID.value());
}


void QmitkMultiLabelInspector::OnContextMenuRequested(const QPoint& /*pos*/)
{
  if (m_Segmentation.IsNull() || !this->isEnabled())
    return;

  const auto indexLevel = this->GetCurrentLevelType();

  QMenu* menu = new QMenu(this);

  if (IndexLevelType::Group == indexLevel)
  {
    if (m_AllowLabelModification)
    {
      QAction* addInstanceAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_add.svg")), "&Add label", menu);
      QObject::connect(addInstanceAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnAddLabel);
      menu->addAction(addInstanceAction);

      QAction* renameAction = new QAction("Rename group", menu);
      QObject::connect(renameAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnRenameGroup);
      menu->addAction(renameAction);

      if (m_Segmentation->GetNumberOfGroups() > 1)
      {
        QAction* removeAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_group_delete.svg")), "Delete group", menu);
        QObject::connect(removeAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnDeleteGroup);
        menu->addAction(removeAction);
      }
    }

    if (m_AllowLockModification)
    {
      menu->addSeparator();
      QAction* lockAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/lock.svg")), "Lock group", menu);
      QObject::connect(lockAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnLockAffectedLabels);
      menu->addAction(lockAllAction);

      QAction* unlockAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/unlock.svg")), "Unlock group", menu);
      QObject::connect(unlockAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnUnlockAffectedLabels);
      menu->addAction(unlockAllAction);
    }

    if (m_AllowVisibilityModification)
    {
      menu->addSeparator();

      QAction* viewAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/visible.svg")), "Show group", menu);
      QObject::connect(viewAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnSetAffectedLabelsVisible);
      menu->addAction(viewAllAction);

      QAction* hideAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/invisible.svg")), "Hide group", menu);
      QObject::connect(hideAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnSetAffectedLabelsInvisible);
      menu->addAction(hideAllAction);

      menu->addSeparator();

      auto opacityAction = this->CreateOpacityAction(menu);
      if (nullptr != opacityAction)
        menu->addAction(opacityAction);
    }
  }
  else if (IndexLevelType::LabelClass == indexLevel)
  {
    if (m_AllowLabelModification)
    {
      bool instanceIsAllowed = true;
      if (m_SuggestionHelper.IsNotNull())
      {
        auto label = this->GetFirstSelectedLabelObject();
        auto suggestionPrefs = mitk::LabelSuggestionHelper::GetSuggestionPreferences();
        instanceIsAllowed = !suggestionPrefs.enforceSuggestions || m_SuggestionHelper->IsNewInstanceAllowed(m_Segmentation, label->GetName());
      }

      QAction* addInstanceAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_add_instance.svg")), "Add label instance", menu);
      addInstanceAction->setEnabled(instanceIsAllowed);
      QObject::connect(addInstanceAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnAddLabelInstance);
      menu->addAction(addInstanceAction);

      QAction* renameAction = new QAction(QIcon(":/Qmitk/RenameLabel.png"), "&Rename label", menu);
      QObject::connect(renameAction, SIGNAL(triggered(bool)), this, SLOT(OnRenameLabel(bool)));
      menu->addAction(renameAction);

      QAction* removeAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_delete.svg")), "&Delete label", menu);
      QObject::connect(removeAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnDeleteAffectedLabel);
      menu->addAction(removeAction);
    }

    if (m_AllowLockModification)
    {
      menu->addSeparator();
      QAction* lockAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/lock.svg")), "Lock label instances", menu);
      QObject::connect(lockAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnLockAffectedLabels);
      menu->addAction(lockAllAction);

      QAction* unlockAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/unlock.svg")), "Unlock label instances", menu);
      QObject::connect(unlockAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnUnlockAffectedLabels);
      menu->addAction(unlockAllAction);
    }

    if (m_AllowVisibilityModification)
    {
      menu->addSeparator();

      QAction* viewAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/visible.svg")), "Show label instances", menu);
      QObject::connect(viewAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnSetAffectedLabelsVisible);
      menu->addAction(viewAllAction);

      QAction* hideAllAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/invisible.svg")), "Hide label instances", menu);
      QObject::connect(hideAllAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnSetAffectedLabelsInvisible);
      menu->addAction(hideAllAction);

      menu->addSeparator();

      auto opacityAction = this->CreateOpacityAction(menu);
      if (nullptr!=opacityAction)
        menu->addAction(opacityAction);
    }
  }
  else
  {
    auto selectedLabelValues = this->GetSelectedLabels();
    if (selectedLabelValues.empty())
    {
      delete menu;
      return;
    }

    if (this->GetMultiSelectionMode() && selectedLabelValues.size() > 1)
    {
      if (m_AllowLabelModification)
      {
        QAction* mergeAction = new QAction(QIcon(":/Qmitk/MergeLabels.png"), "Merge selection on current label", menu);
        QObject::connect(mergeAction, SIGNAL(triggered(bool)), this, SLOT(OnMergeLabels(bool)));
        menu->addAction(mergeAction);

        QAction* removeLabelsAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_delete_instance.svg")), "&Delete selected labels", menu);
        QObject::connect(removeLabelsAction, SIGNAL(triggered(bool)), this, SLOT(OnDeleteLabels(bool)));
        menu->addAction(removeLabelsAction);

        QAction* clearLabelsAction = new QAction(QIcon(":/Qmitk/EraseLabel.png"), "&Clear selected labels", menu);
        QObject::connect(clearLabelsAction, SIGNAL(triggered(bool)), this, SLOT(OnClearLabels(bool)));
        menu->addAction(clearLabelsAction);
      }

      if (m_AllowVisibilityModification)
      {
        if (m_AllowLabelModification) menu->addSeparator();

        QAction* viewOnlyAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/visible.svg")), "Hide everything but this", menu);
        QObject::connect(viewOnlyAction, SIGNAL(triggered(bool)), this, SLOT(OnSetOnlyActiveLabelVisible(bool)));
        menu->addAction(viewOnlyAction);

        menu->addSeparator();

        auto opacityAction = this->CreateOpacityAction(menu);
        if (nullptr != opacityAction)
          menu->addAction(opacityAction);
      }
    }
    else
    {
      if (m_AllowLabelModification)
      {
        bool instanceIsAllowed = true;
        if (m_SuggestionHelper.IsNotNull())
        {
          auto label = this->GetFirstSelectedLabelObject();
          auto suggestionPrefs = mitk::LabelSuggestionHelper::GetSuggestionPreferences();
          instanceIsAllowed = !suggestionPrefs.enforceSuggestions || m_SuggestionHelper->IsNewInstanceAllowed(m_Segmentation, label->GetName());
        }

        QAction* addInstanceAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_add_instance.svg")), "&Add label instance", menu);
        addInstanceAction->setEnabled(instanceIsAllowed);
        QObject::connect(addInstanceAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnAddLabelInstance);
        menu->addAction(addInstanceAction);

        QAction* splitAction = new QAction("&Split into instances", menu);
        splitAction->setEnabled(instanceIsAllowed);
        QObject::connect(splitAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnSplitLabel);
        menu->addAction(splitAction);

        const auto selectedLabelIndex = m_Model->indexOfLabel(selectedLabelValues.front());

        if (m_Model->GetLabelInstancesOfSameLabelClass(selectedLabelIndex).size() > 1) // Only labels that actually appear as instance (having additional instances)
        {
          QAction* renameAction = new QAction(QIcon(":/Qmitk/RenameLabel.png"), "&Rename label instance", menu);
          QObject::connect(renameAction, SIGNAL(triggered(bool)), this, SLOT(OnRenameLabel(bool)));
          menu->addAction(renameAction);

          QAction* removeInstanceAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_delete_instance.svg")), "&Delete label instance", menu);
          QObject::connect(removeInstanceAction, &QAction::triggered, this, &QmitkMultiLabelInspector::DeleteLabelInstance);
          menu->addAction(removeInstanceAction);
        }
        else
        {
          QAction* renameAction = new QAction(QIcon(":/Qmitk/RenameLabel.png"), "&Rename label", menu);
          QObject::connect(renameAction, SIGNAL(triggered(bool)), this, SLOT(OnRenameLabel(bool)));
          menu->addAction(renameAction);
        }

        QAction* removeLabelAction = new QAction(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/icon_label_delete.svg")), "Delete &label", menu);
        QObject::connect(removeLabelAction, &QAction::triggered, this, &QmitkMultiLabelInspector::DeleteLabel);
        menu->addAction(removeLabelAction);

        QAction* clearAction = new QAction(QIcon(":/Qmitk/EraseLabel.png"), "&Clear content", menu);
        QObject::connect(clearAction, SIGNAL(triggered(bool)), this, SLOT(OnClearLabel(bool)));
        menu->addAction(clearAction);
      }

      auto copyLabelToGroupAction = new QAction("&Copy to group...", menu);
      QObject::connect(copyLabelToGroupAction, &QAction::triggered, this, &QmitkMultiLabelInspector::OnCopyToGroup);
      menu->addAction(copyLabelToGroupAction);

      if (m_AllowVisibilityModification)
      {
        if (m_AllowLabelModification) menu->addSeparator();

        QAction* viewOnlyAction = new QAction(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/visible.svg")), "Hide everything but this", menu);
        QObject::connect(viewOnlyAction, SIGNAL(triggered(bool)), this, SLOT(OnSetOnlyActiveLabelVisible(bool)));
        menu->addAction(viewOnlyAction);

        menu->addSeparator();

        auto opacityAction = this->CreateOpacityAction(menu);
        if (nullptr != opacityAction)
          menu->addAction(opacityAction);
      }
    }
  }

  // The labels the menu acts on stay highlighted while it is open, also when it was opened by keyboard
  // or while another menu was open.
  const auto currentIndex = m_Controls->view->currentIndex();
  if (currentIndex.isValid())
    this->OnEntered(currentIndex);

  m_ContextMenuOpen = true;

  QObject::connect(menu, &QMenu::aboutToHide, this, &QmitkMultiLabelInspector::OnContextMenuHidden);
  QObject::connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
  menu->popup(QCursor::pos());
}

void QmitkMultiLabelInspector::OnCopyToGroup()
{
  auto selectedLabels = this->GetSelectedLabels();

  if (selectedLabels.empty())
    return;

  QmitkCopyLabelToGroupDialog dialog(m_Segmentation, m_Segmentation->GetLabel(selectedLabels.front()), this->window());

  if (dialog.exec() == QDialog::Accepted)
    this->SetSelectedLabel(dialog.GetDestinationLabel()->GetValue());
}

QWidgetAction* QmitkMultiLabelInspector::CreateOpacityAction(QObject* parent)
{
  auto selectedLabelValues = this->GetSelectedLabels();

  auto relevantLabelValues = !this->GetMultiSelectionMode() || selectedLabelValues.size() <= 1
    ? this->GetCurrentlyAffactedLabelInstances()
    : selectedLabelValues;

  std::vector<mitk::Label*> relevantLabels;

  if (!relevantLabelValues.empty())
  {
    for (auto value : relevantLabelValues)
    {
      auto label = this->m_Segmentation->GetLabel(value);
      if (label.IsNull())
        mitkThrow() << "Invalid state. Internal model returned a label value that does not exist in segmentation. Invalid value:" << value;
      relevantLabels.emplace_back(label);
    }

    auto* opacitySlider = new QSlider;
    opacitySlider->setMinimum(0);
    opacitySlider->setMaximum(100);
    opacitySlider->setOrientation(Qt::Horizontal);

    auto opacity = relevantLabels.front()->GetOpacity();
    opacitySlider->setValue(static_cast<int>(opacity * 100));
    auto segmentation = m_Segmentation;
    auto guard = &m_LabelHighlightGuard;

    auto onChangeLambda = [segmentation, relevantLabels](const int value)
      {
        auto opacity = static_cast<float>(value) / 100.0f;
        for (auto label : relevantLabels)
        {
          label->SetOpacity(opacity);
          segmentation->UpdateLookupTable(label->GetValue());
        }
        segmentation->GetLookupTable()->Modified();
        mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      };
    QObject::connect(opacitySlider, &QSlider::valueChanged, this, onChangeLambda);

    auto onPressedLambda = [guard]()
      {
        guard->SetHighlightedLabels({});
      };
    QObject::connect(opacitySlider, &QSlider::sliderPressed, this, onPressedLambda);

    auto onReleasedLambda = [relevantLabelValues, guard]()
      {
        guard->SetHighlightedLabels(relevantLabelValues);
      };
    QObject::connect(opacitySlider, &QSlider::sliderReleased, this, onReleasedLambda);

    QLabel* opacityLabel = new QLabel("Opacity: ");
    QVBoxLayout* opacityWidgetLayout = new QVBoxLayout;
    opacityWidgetLayout->setContentsMargins(4, 4, 4, 4);
    opacityWidgetLayout->addWidget(opacityLabel);
    opacityWidgetLayout->addWidget(opacitySlider);
    QWidget* opacityWidget = new QWidget;
    opacityWidget->setLayout(opacityWidgetLayout);
    QWidgetAction* opacityAction = new QWidgetAction(parent);
    opacityAction->setDefaultWidget(opacityWidget);

    return opacityAction;
  }

  return nullptr;
}

void QmitkMultiLabelInspector::OnClearLabels(bool /*value*/)
{
  QString question = "Do you really want to clear the selected labels?";

  QMessageBox::StandardButton answerButton = QMessageBox::question(
    this->window(), "Clear selected labels", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answerButton == QMessageBox::Yes)
  {
    this->WaitCursorOn();

    auto labelValues = this->GetSelectedLabels();
    mitk::SegGroupModifyUndoRedoHelper::GroupIndexSetType containingGroups;
    for (const auto label : labelValues) containingGroups.insert(m_Segmentation->GetGroupIndexOfLabel(label));
    auto clearedLabelName = mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, m_Segmentation->GetLabel(labelValues.front()));
    mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, containingGroups, true, 0, true, false, true);

    m_Segmentation->EraseLabels(labelValues);

    std::ostringstream stream;
    stream << "Clear labels \"" << clearedLabelName << "\"";
    if (labelValues.size() > 1)
    {
      stream << "and " << labelValues.size() - 1 << "other labels";
    }
    undoRedoGenerator.RegisterUndoRedoOperationEvent(stream.str());

    this->WaitCursorOff();
    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    }
  }
}

void QmitkMultiLabelInspector::OnDeleteAffectedLabel()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of RemoveLabel.";

  if (m_Segmentation.IsNull())
  {
    return;
  }

  auto affectedLabels = GetCurrentlyAffactedLabelInstances();
  auto currentLabel = m_Segmentation->GetLabel(affectedLabels.front());

  if (currentLabel.IsNull())
  {
    MITK_WARN << "Ignore operation. Try to delete non-existing label. Invalid ID: " << affectedLabels.front();
    return;
  }

  QString question = "Do you really want to delete all instances of label \"" + QString::fromStdString(currentLabel->GetName()) + "\"?";

  QMessageBox::StandardButton answerButton =
    QMessageBox::question(this->window(), "Delete label", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answerButton == QMessageBox::Yes)
  {
    this->DeleteLabelInternal(affectedLabels);

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
}

void QmitkMultiLabelInspector::OnDeleteLabels(bool /*value*/)
{
  QString question = "Do you really want to remove the selected labels?";
  QMessageBox::StandardButton answerButton = QMessageBox::question(
    this->window(), "Remove selected labels", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answerButton == QMessageBox::Yes)
  {
    auto labelValues = this->GetSelectedLabels();

    if (labelValues.empty()) return;

    this->WaitCursorOn();

    mitk::SegGroupModifyUndoRedoHelper::GroupIndexSetType containingGroups;
    for (const auto label : labelValues) containingGroups.insert(m_Segmentation->GetGroupIndexOfLabel(label));
    auto deletedLabelName = mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, m_Segmentation->GetLabel(labelValues.front()));
    mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, containingGroups, true);

    m_Segmentation->RemoveLabels(this->GetSelectedLabels());

    std::ostringstream stream;
    stream << "Remove labels \"" << deletedLabelName << "\"";
    if (labelValues.size() > 1)
    {
      stream << "and " << labelValues.size() - 1 << "other labels";
    }
    undoRedoGenerator.RegisterUndoRedoOperationEvent(stream.str());

    this->WaitCursorOff();

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
}

void QmitkMultiLabelInspector::OnMergeLabels(bool /*value*/)
{
  auto currentLabel = GetCurrentLabel();
  QString question = "Do you really want to merge selected labels into \"" + QString::fromStdString(currentLabel->GetName())+"\"?";

  QMessageBox::StandardButton answerButton = QMessageBox::question(
    this->window(), "Merge selected label", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answerButton == QMessageBox::Yes)
  {
    this->WaitCursorOn();

    mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, { m_Segmentation->GetGroupIndexOfLabel(currentLabel->GetValue()) }, true);

    m_Segmentation->MergeLabels(currentLabel->GetValue(), this->GetSelectedLabels());

    // Propagate the source labels' provenance into the merge target so its algorithm type/name reflect
    // the (possibly algorithmic) content it now contains. Done before RegisterUndoRedoOperationEvent so
    // the property change is captured in the same undo group as the pixel merge.
    for (const auto sourceValue : this->GetSelectedLabels())
    {
      if (sourceValue == currentLabel->GetValue())
        continue;
      if (const mitk::Label* sourceLabel = m_Segmentation->GetLabel(sourceValue))
        currentLabel->MergeToolUses(sourceLabel);
    }

    undoRedoGenerator.RegisterUndoRedoOperationEvent("Merge into label \"" + mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, currentLabel) + "\"");

    this->WaitCursorOff();

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
}

void QmitkMultiLabelInspector::OnAddLabel()
{
  const auto groupID = this->GetCurrentGroupID();

  if (groupID.has_value())
  {
    this->AddNewLabelInternal(groupID.value());

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
}

void QmitkMultiLabelInspector::OnAddLabelInstance()
{
  auto currentLabel = this->GetCurrentLabel();
  if (nullptr == currentLabel)
    return;

  this->AddNewLabelInstanceInternal(currentLabel);

  // this is needed as workaround for (T27307). It circumvents the fact that modifications
  // of data (here the segmentation) does not directly trigger the modification of the
  // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
  // listens to the datastorage for modification would not get notified.
  if (m_SegmentationNode.IsNotNull())
  {
    m_SegmentationNode->Modified();
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkMultiLabelInspector::OnSplitLabel()
{
  auto currentLabel = this->GetFirstSelectedLabelObject();
  if (nullptr == currentLabel)
    return;

  const auto labelValue = currentLabel->GetValue();
  mitk::TimeStepType timeStep = 0;

  if (1 < m_Segmentation->GetTimeSteps())
  {
    const auto* timeGeometry = m_Segmentation->GetTimeGeometry();
    const auto timePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();

    if (!timeGeometry->IsValidTimePoint(timePoint))
    {
      QMessageBox::information(this->window(), "Split into instances",
        "The segmentation has no data at the selected time point. There is nothing to split.");
      return;
    }

    timeStep = timeGeometry->TimePointToTimeStep(timePoint);
  }

  const auto labelName = mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, currentLabel);
  mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, { m_Segmentation->GetGroupIndexOfLabel(labelValue) },
    false, timeStep, false, false, true);

  mitk::MultiLabelSegmentation::LabelValueVectorType instances;

  this->WaitCursorOn();
  m_ModelManipulationOngoing = true;

  try
  {
    instances = mitk::LabelSetImageHelper::SplitLabelIntoConnectedComponents(m_Segmentation, labelValue, timeStep);
  }
  catch (const std::exception& e)
  {
    m_ModelManipulationOngoing = false;
    this->WaitCursorOff();
    MITK_ERROR << "Exception caught: " << e.what();
    QMessageBox::information(this->window(), "Split into instances", "Could not split the label. See error log for details.");
    return;
  }

  m_ModelManipulationOngoing = false;
  this->WaitCursorOff();

  if (instances.size() < 2)
  {
    QMessageBox::information(this->window(), "Split into instances",
      "Label \"" + QString::fromStdString(labelName) + "\" does not consist of separate parts. There is nothing to split.");
    return;
  }

  undoRedoGenerator.RegisterUndoRedoOperationEvent("Split label \"" + labelName + "\" into " + std::to_string(instances.size()) + " instances");

  // Not SetSelectedLabel(), which does nothing for an unchanged value: the
  // value is still selected, but its row is a new one if the label had no
  // other instance, as its label row stood for the instance until now.
  this->UpdateSelectionModel({ labelValue });
  m_LastValidSelectedLabels = { labelValue };

  auto index = m_Model->indexOfLabel(labelValue);
  if (index.isValid())
  {
    m_Controls->view->expand(index.parent());
    m_Controls->view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
  }

  emit ModelUpdated();

  // this is needed as workaround for (T27307). It circumvents the fact that modifications
  // of data (here the segmentation) does not directly trigger the modification of the
  // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
  // listens to the datastorage for modification would not get notified.
  if (m_SegmentationNode.IsNotNull())
  {
    m_SegmentationNode->Modified();
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkMultiLabelInspector::OnClearLabel(bool /*value*/)
{
  auto currentLabel = GetFirstSelectedLabelObject();
  QString question = "Do you really want to clear the contents of label \"" + QString::fromStdString(currentLabel->GetName())+"\"?";

  QMessageBox::StandardButton answerButton =
    QMessageBox::question(this->window(), "Clear label", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);

  if (answerButton == QMessageBox::Yes)
  {
    this->WaitCursorOn();

    mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, { m_Segmentation->GetGroupIndexOfLabel(currentLabel->GetValue()) }, true, 0, true, false, true);

    m_Segmentation->EraseLabel(currentLabel->GetValue());

    undoRedoGenerator.RegisterUndoRedoOperationEvent("Clear label \"" + mitk::LabelSetImageHelper::CreateDisplayLabelName(m_Segmentation, currentLabel) + "\"");

    this->WaitCursorOff();

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    }
  }
}

void QmitkMultiLabelInspector::OnRenameGroup()
{
  if (!m_AllowLabelModification)
    mitkThrow() << "QmitkMultiLabelInspector is configured incorrectly. Set AllowLabelModification to true to allow the usage of RenameGroup.";

  if (m_Segmentation.IsNull())
    return;

  const auto currentGroupID = this->GetCurrentGroupID();

  if (currentGroupID.has_value())
  {
    const auto groupID = currentGroupID.value();

    bool dlgOK;
    auto groupName = mitk::LabelSetImageHelper::CreateDisplayGroupName(m_Segmentation, groupID);
    auto newName = QInputDialog::getText(this->window(), "Change name of the group", "Group name:", QLineEdit::Normal, QString::fromStdString(groupName), &dlgOK);
    if (dlgOK)
    {
      mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(m_Segmentation, { groupID }, true, 0, true, true);

      m_Segmentation->SetGroupName(groupID, newName.toStdString());
      // this is needed as workaround for (T27307). It circumvents the fact that modifications
      // of data (here the segmentation) does not directly trigger the modification of the
      // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
      // listens to the datastorage for modification would not get notified.

      undoRedoGenerator.RegisterUndoRedoOperationEvent("Rename group #" + std::to_string(groupID));

      if (m_SegmentationNode.IsNotNull())
      {
        m_SegmentationNode->Modified();
      }

    }
  }
}

void QmitkMultiLabelInspector::OnRenameLabel(bool /*value*/)
{
  auto relevantLabelValues = this->GetCurrentlyAffactedLabelInstances();
  auto currentLabel = this->GetCurrentLabel();
  auto selectedLabels = this->GetSelectedLabels();

  mitk::SegLabelPropModifyUndoRedoHelper undoRedoHelper(m_Segmentation, relevantLabelValues);

  bool canceled = false;
  emit LabelRenameRequested(currentLabel, true, canceled);

  if (canceled) return;

  // Renamed like another class of the group, the labels become instances of that class.
  const auto groupID = m_Segmentation->GetGroupIndexOfLabel(currentLabel->GetValue());

  if (mitk::LabelSetImageHelper::ApplyLabelClassProperties(currentLabel, m_Segmentation, groupID, relevantLabelValues))
    m_Segmentation->UpdateLookupTable(currentLabel->GetValue());

  // The other renamed labels follow currentLabel, which carries what the dialog set or what it took
  // from the class it joined. So it counts as a member of their class, they themselves do not.
  auto otherRenamedLabels = relevantLabelValues;
  std::erase(otherRenamedLabels, currentLabel->GetValue());

  for (auto value : otherRenamedLabels)
  {
    auto label = this->m_Segmentation->GetLabel(value);
    if (nullptr == label)
      mitkThrow() << "Invalid state. Internal model returned a label value that does not exist in segmentation. Invalid value:" << value;

    label->SetName(currentLabel->GetName());
    mitk::LabelSetImageHelper::ApplyLabelClassProperties(label, m_Segmentation, groupID, otherRenamedLabels);
    m_Segmentation->UpdateLookupTable(label->GetValue());

    // this is needed as workaround for (T27307). It circumvents the fact that modifications
    // of data (here the segmentation) does not directly trigger the modification of the
    // owning node (see T27307). Therefore other code (like renderers or model views) that e.g.
    // listens to the datastorage for modification would not get notified.
    if (m_SegmentationNode.IsNotNull())
    {
      m_SegmentationNode->Modified();
    }
  }
  m_Segmentation->GetLookupTable()->Modified();

  undoRedoHelper.RegisterUndoRedoOperationEvent("Change label(s) name/color");

  // ensure that the labels that where selected before renaming are also selected afterwards
  // it can differ as renaming might change the location in the view, but the selected index in the view is kept
  this->SetSelectedLabels(selectedLabels);

  emit ModelUpdated();
}


void QmitkMultiLabelInspector::SetLockOfAffectedLabels(bool locked) const
{
  auto relevantLabelValues = this->GetCurrentlyAffactedLabelInstances();

  if (!relevantLabelValues.empty())
  {
    for (auto value : relevantLabelValues)
    {
      auto label = this->m_Segmentation->GetLabel(value);
      if (label.IsNull())
        mitkThrow() << "Invalid state. Internal model returned a label value that does not exist in segmentation. Invalid value:" << value;
      label->SetLocked(locked);
    }
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkMultiLabelInspector::OnUnlockAffectedLabels()
{
  this->SetLockOfAffectedLabels(false);
}

void QmitkMultiLabelInspector::OnLockAffectedLabels()
{
  this->SetLockOfAffectedLabels(true);
}

void QmitkMultiLabelInspector::SetVisibilityOfAffectedLabels(bool visible) const
{
  auto relevantLabelValues = this->GetCurrentlyAffactedLabelInstances();

  if (!relevantLabelValues.empty())
  {
    for (auto value : relevantLabelValues)
    {
      auto label = this->m_Segmentation->GetLabel(value);
      if (label.IsNull())
        mitkThrow() << "Invalid state. Internal model returned a label value that does not exist in segmentation. Invalid value:" << value;
      label->SetVisible(visible);
      m_Segmentation->UpdateLookupTable(label->GetValue());
    }
    m_Segmentation->GetLookupTable()->Modified();
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkMultiLabelInspector::OnSetAffectedLabelsVisible()
{
  this->SetVisibilityOfAffectedLabels(true);
}

void QmitkMultiLabelInspector::OnSetAffectedLabelsInvisible()
{
  this->SetVisibilityOfAffectedLabels(false);
}

void QmitkMultiLabelInspector::OnSetOnlyActiveLabelVisible(bool /*value*/)
{
  auto selectedLabelValues = this->GetSelectedLabels();

  if (selectedLabelValues.empty()) return;

  m_Segmentation->SetAllLabelsVisible(false);

  for (auto selectedValue : selectedLabelValues)
  {
    auto currentLabel = m_Segmentation->GetLabel(selectedValue);
    currentLabel->SetVisible(true);
    m_Segmentation->UpdateLookupTable(selectedValue);
  }
  m_Segmentation->GetLookupTable()->Modified();

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  this->PrepareGoToLabel(selectedLabelValues.front());
}

void QmitkMultiLabelInspector::OnItemDoubleClicked(const QModelIndex& index)
{
  if (!index.isValid()) return;
  if (index.column() > 0) return;

  auto labelVariant = index.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole);

  if (!labelVariant.isValid()) return;

  const auto labelID = labelVariant.value<mitk::Label::PixelType>();

  if (QApplication::queryKeyboardModifiers().testFlag(Qt::AltModifier))
  {
    this->OnRenameLabel(false);
    return;
  }

  this->PrepareGoToLabel(labelID);
}

void QmitkMultiLabelInspector::PrepareGoToLabel(mitk::Label::PixelType labelID) const
{
  const auto currentLabel = m_Segmentation->GetLabel(labelID);
  if (currentLabel.IsNull())
    return;

  const auto* timeGeometry = m_Segmentation->GetTimeGeometry();
  const auto timePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();

  if (!timeGeometry->IsValidTimePoint(timePoint))
    return;

  this->WaitCursorOn();
  m_Segmentation->UpdateCenterOfMass(labelID, timeGeometry->TimePointToTimeStep(timePoint));
  this->WaitCursorOff();

  const auto pos = currentLabel->GetCenterOfMassIndex();

  if (pos.GetVnlVector().max_value() > 0.0)
  {
    emit GoToLabel(currentLabel->GetValue(), currentLabel->GetCenterOfMassCoordinates());
  }
}

void QmitkMultiLabelInspector::OnEntered(const QModelIndex& index)
{
  if (m_SegmentationNode.IsNotNull())
  {
    auto highlightedValues = m_Model->GetLabelsInSubTree(index);

    m_LabelHighlightGuard.SetHighlightedLabels(highlightedValues);
  }
}

void QmitkMultiLabelInspector::OnMouseLeave()
{
  if (m_SegmentationNode.IsNotNull() && !m_ContextMenuOpen)
  {
    m_LabelHighlightGuard.SetHighlightedLabels({});
  }
}

void QmitkMultiLabelInspector::OnContextMenuHidden()
{
  // Also when the mouse never left the tree, e.g. for a pick by keyboard.
  m_ContextMenuOpen = false;
  m_LabelHighlightGuard.SetHighlightedLabels({});
}

void QmitkMultiLabelInspector::keyPressEvent(QKeyEvent* event)
{
  if (event->key() == Qt::Key_Shift)
  {
    m_LabelHighlightGuard.SetHighlightInvisibleLabels(true);
  }

  QWidget::keyPressEvent(event);
}

void QmitkMultiLabelInspector::keyReleaseEvent(QKeyEvent* event)
{
  if (event->key() == Qt::Key_Shift)
  {
    m_LabelHighlightGuard.SetHighlightInvisibleLabels(false);
  }

  QWidget::keyReleaseEvent(event);
}

void QmitkMultiLabelInspector::OnSearchLabel()
{
  if (!m_Completer || !m_Model)
    return;

  // The completer forwards Return to the line edit before it activates the highlighted entry of its
  // popup. That entry is the one to go to, see OnCompleterActivated().
  const auto* popup = m_Completer->popup();
  if (popup->isVisible() && popup->currentIndex().isValid())
    return;

  const QString text = m_Controls->labelSearchBox->text().trimmed();
  if (text.isEmpty())
    return;

  auto flatProxy = qobject_cast<QmitkFlatLabelInstanceProxyModel*>(m_Completer->model());
  if (!flatProxy)
    return;

  // A label named exactly like the text wins over the first label whose name merely contains it.
  // Both searches ignore case.
  auto matches = flatProxy->match(flatProxy->index(0, 0), Qt::DisplayRole, text, 1, Qt::MatchFixedString | Qt::MatchWrap);

  if (matches.isEmpty())
    matches = flatProxy->match(flatProxy->index(0, 0), Qt::DisplayRole, text, 1, Qt::MatchContains | Qt::MatchWrap);

  if (matches.isEmpty())
    return; // nothing matched -> do nothing

  const auto labelVariant = matches.first().data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole);

  if (!labelVariant.isValid() ||
    !labelVariant.canConvert<mitk::MultiLabelSegmentation::LabelValueType>())
    return;

  this->SelectSearchedLabel(labelVariant.value<mitk::MultiLabelSegmentation::LabelValueType>());
}

void QmitkMultiLabelInspector::OnCompleterActivated(const QModelIndex& index)
{
  // The label is read right away. Going to it can change the models of the completer, which the
  // completer is not prepared for while it activates an entry, so that is done afterwards. By then the
  // line edit has also got the text of the entry, which the search box is cleared of.
  const auto labelVariant = index.data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole);

  QTimer::singleShot(0, this, [this, labelVariant]()
    {
      if (labelVariant.isValid() && labelVariant.canConvert<mitk::MultiLabelSegmentation::LabelValueType>())
      {
        this->SelectSearchedLabel(labelVariant.value<mitk::MultiLabelSegmentation::LabelValueType>());
      }
      else
      {
        // Without an entry the completer activated the typed text.
        this->OnSearchLabel();
      }
    });
}

void QmitkMultiLabelInspector::SelectSearchedLabel(LabelValueType labelValue)
{
  const auto index = m_Model->indexOfLabel(labelValue);

  if (this->GetMultiSelectionMode())
  {
    // A click adds a label to the selection in this mode, and so does the search. Replacing the
    // selection would make it impossible to search for more than one label.
    m_Controls->view->selectionModel()->select(index, QItemSelectionModel::Select);
  }
  else
  {
    this->SetSelectedLabel(labelValue);
  }

  // Expands the groups above the label as well, so a label of a collapsed group is shown as selected.
  m_Controls->view->scrollTo(index);

  // Also for a label that is selected already, as its location may be out of view.
  this->PrepareGoToLabel(labelValue);

  m_Controls->labelSearchBox->clear();
}
