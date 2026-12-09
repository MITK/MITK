/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkBooleanOperationsWidget.h>
#include <ui_QmitkBooleanOperationsWidgetControls.h>

#include <QmitkIconTheme.h>

#include <mitkDataStorage.h>
#include <mitkException.h>
#include <mitkImageReadAccessor.h>
#include <mitkRenderingManager.h>
#include <mitkMultiLabelPredicateHelper.h>
#include <mitkBooleanOperation.h>
#include <mitkProgressTask.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkSegChangeOperationApplier.h>

#include <QMessageBox>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>

namespace
{
  /** Maps the fraction a boolean operation reports onto its task. */
  std::function<void(float)> MakeProgressCallback(mitk::ProgressTask& task)
  {
    return [&task](float progress)
      {
        task.SetProgress(static_cast<unsigned int>(progress * task.GetStepsToDo()));
      };
  }

  bool HasLabeledVoxels(const mitk::Image* mask)
  {
    const std::size_t voxelCount = static_cast<std::size_t>(mask->GetDimension(0)) * mask->GetDimension(1) * mask->GetDimension(2);

    for (mitk::TimeStepType t = 0; t < mask->GetTimeSteps(); ++t)
    {
      mitk::ImageReadAccessor accessor(mask, mask->GetVolumeData(t));
      const auto* voxels = static_cast<const mitk::MultiLabelSegmentation::LabelValueType*>(accessor.GetData());

      const bool hasLabeledVoxel = std::any_of(voxels, voxels + voxelCount,
        [](mitk::MultiLabelSegmentation::LabelValueType value) { return mitk::MultiLabelSegmentation::UNLABELED_VALUE != value; });

      if (hasLabeledVoxel)
        return true;
    }

    return false;
  }
}


QmitkBooleanOperationsWidget::QmitkBooleanOperationsWidget(mitk::DataStorage* dataStorage, QWidget* parent)
  : QWidget(parent)
{
  m_Controls = std::make_unique<Ui::QmitkBooleanOperationsWidgetControls>();
  m_Controls->setupUi(this);

  m_Controls->label1st->setText("<img width=16 height=16 src=\":/Qmitk/BooleanLabelA_32x32.png\"/>");
  m_Controls->label1st->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
  m_Controls->line1stLabel->SetEmptyInfo(QStringLiteral("<font class=\"warning\">Select 1st label to proceed.</font>"));
  m_Controls->line1stLabel->SetHighlightingActivated(true);

  m_Controls->label2nd->setText("<img width=16 height=16 src=\":/Qmitk/BooleanLabelB_32x32.png\"/>");
  m_Controls->label2nd->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
  m_Controls->lineOtherLabels->SetEmptyInfo(QStringLiteral("<font class=\"warning\">Select secondary label(s) to proceed.</font>"));
  m_Controls->lineOtherLabels->SetHighlightingActivated(true);

  m_Controls->segNodeSelector->SetDataStorage(dataStorage);
  m_Controls->segNodeSelector->SetNodePredicate(mitk::GetMultiLabelSegmentationPredicate());
  m_Controls->segNodeSelector->SetSelectionIsOptional(false);
  m_Controls->segNodeSelector->SetInvalidInfo(QStringLiteral("Please select segmentation for boolean operations."));
  m_Controls->segNodeSelector->SetPopUpTitel(QStringLiteral("Select segmentation"));
  m_Controls->segNodeSelector->SetPopUpHint(QStringLiteral("Select the segmentation that should be used as source for boolean operations."));

  m_Controls->labelInspector->SetMultiSelectionMode(true);

  m_Controls->clearSelectionButton->setIcon(QmitkIconTheme::GetIcon(QStringLiteral(":/Qmitk/times.svg")));

  connect(m_Controls->segNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged,
    this, &QmitkBooleanOperationsWidget::OnSegSelectionChanged);

  connect(m_Controls->labelInspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
    this, &QmitkBooleanOperationsWidget::OnLabelSelectionChanged);

  connect(m_Controls->clearSelectionButton, &QPushButton::clicked, this, &QmitkBooleanOperationsWidget::OnClearSelectionButtonClicked);

  connect(m_Controls->differenceButton, &QToolButton::clicked, this, &QmitkBooleanOperationsWidget::OnDifferenceButtonClicked);
  connect(m_Controls->intersectionButton, &QToolButton::clicked, this, &QmitkBooleanOperationsWidget::OnIntersectionButtonClicked);
  connect(m_Controls->unionButton, &QToolButton::clicked, this, &QmitkBooleanOperationsWidget::OnUnionButtonClicked);

  m_Controls->segNodeSelector->SetAutoSelectNewNodes(true);
  this->ConfigureWidgets();
}

QmitkBooleanOperationsWidget::~QmitkBooleanOperationsWidget()
{
  m_Controls->labelInspector->SetMultiLabelNode(nullptr);
}

void QmitkBooleanOperationsWidget::OnSegSelectionChanged(QmitkAbstractNodeSelectionWidget::NodeList /*nodes*/)
{
  auto node = m_Controls->segNodeSelector->GetSelectedNode();

  // Setting the node on the inspector emits CurrentSelectionChanged synchronously while it recovers
  // a selection during the model reset. If that reaches ConfigureWidgets before line1stLabel /
  // lineOtherLabels have their segmentation, they receive a selection with no segmentation set. Assign
  // all three nodes with the inspector's signals blocked, then configure once from the settled state.
  {
    QSignalBlocker blockInspectorSignals(m_Controls->labelInspector);
    m_Controls->labelInspector->SetMultiLabelNode(node);
    m_Controls->line1stLabel->SetMultiLabelNode(node);
    m_Controls->lineOtherLabels->SetMultiLabelNode(node);
  }

  this->ConfigureWidgets();
}

void QmitkBooleanOperationsWidget::OnLabelSelectionChanged(mitk::MultiLabelSegmentation::LabelValueVectorType /*labels*/)
{
  this->ConfigureWidgets();
}

void QmitkBooleanOperationsWidget::ConfigureWidgets()
{
  auto selectedLabelValues = m_Controls->labelInspector->GetSelectedLabels();

  if (selectedLabelValues.empty())
  {
    m_Controls->line1stLabel->SetSelectedLabels({});
  }
  else
  {
    m_Controls->line1stLabel->SetSelectedLabel(selectedLabelValues.front());
  }

  if (selectedLabelValues.size() < 2)
  {
    m_Controls->lineOtherLabels->SetSelectedLabels({});
  }
  else
  {
    decltype(selectedLabelValues) otherLabelValues(selectedLabelValues.begin() + 1, selectedLabelValues.end());
    m_Controls->lineOtherLabels->SetSelectedLabels(otherLabelValues);
  }

  m_Controls->clearSelectionButton->setEnabled(!selectedLabelValues.empty());
  m_Controls->differenceButton->setEnabled(selectedLabelValues.size()>1);
  m_Controls->intersectionButton->setEnabled(selectedLabelValues.size() > 1);
  m_Controls->unionButton->setEnabled(selectedLabelValues.size() > 1);
}

void QmitkBooleanOperationsWidget::OnClearSelectionButtonClicked()
{
  m_Controls->labelInspector->SetSelectedLabels({});
  this->ConfigureWidgets();
}

void QmitkBooleanOperationsWidget::OnDifferenceButtonClicked()
{
  QApplication::setOverrideCursor(QCursor(Qt::BusyCursor));

  const std::string opsName = "Difference";

  mitk::ProgressTask task("Boolean " + opsName, 100);
  auto progressCallback = MakeProgressCallback(task);

  auto selectedLabelValues = m_Controls->labelInspector->GetSelectedLabels();
  auto minuend = selectedLabelValues.front();
  auto subtrahends = mitk::MultiLabelSegmentation::LabelValueVectorType(selectedLabelValues.begin() + 1, selectedLabelValues.end());

  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation();

  auto resultMask = mitk::BooleanOperation::GenerateDifference(seg, minuend, subtrahends, progressCallback);

  std::stringstream name;
  name << opsName << " " << seg->GetLabel(minuend)->GetName() << " -";
  for (auto label : subtrahends)
  {
    name << " " << seg->GetLabel(label)->GetName();
  }

  this->SaveResultLabelMask(resultMask, name.str(), "Boolean " + opsName);

  QApplication::restoreOverrideCursor();
}

void QmitkBooleanOperationsWidget::OnIntersectionButtonClicked()
{
  QApplication::setOverrideCursor(QCursor(Qt::BusyCursor));

  const std::string opsName = "Intersection";

  mitk::ProgressTask task("Boolean " + opsName, 100);
  auto progressCallback = MakeProgressCallback(task);

  auto selectedLabelValues = m_Controls->labelInspector->GetSelectedLabels();

  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation();

  auto resultMask = mitk::BooleanOperation::GenerateIntersection(seg, selectedLabelValues, progressCallback);

  std::stringstream name;
  name << opsName;
  for (auto label : selectedLabelValues)
  {
    name << " " << seg->GetLabel(label)->GetName();
  }
  this->SaveResultLabelMask(resultMask, name.str(), "Boolean " + opsName);

  QApplication::restoreOverrideCursor();
}

void QmitkBooleanOperationsWidget::OnUnionButtonClicked()
{
  QApplication::setOverrideCursor(QCursor(Qt::BusyCursor));

  const std::string opsName = "Union";

  mitk::ProgressTask task("Boolean " + opsName, 100);
  auto progressCallback = MakeProgressCallback(task);

  auto selectedLabelValues = m_Controls->labelInspector->GetSelectedLabels();

  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation();

  auto resultMask = mitk::BooleanOperation::GenerateUnion(seg, selectedLabelValues, progressCallback);

  std::stringstream name;
  name << opsName;
  for (auto label : selectedLabelValues)
  {
    name << " " << seg->GetLabel(label)->GetName();
  }

  this->SaveResultLabelMask(resultMask, name.str(), "Boolean " + opsName);

  QApplication::restoreOverrideCursor();
}

void QmitkBooleanOperationsWidget::SaveResultLabelMask(
  const mitk::Image* resultMask, const std::string& labelName, const std::string& provenanceOpName) const
{
  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation();
  if (seg == nullptr) mitkThrow() << "Widget is in invalid state. Processing was triggered with no segmentation selected.";

  auto labels = m_Controls->labelInspector->GetSelectedLabels();
  if (labels.empty()) mitkThrow() << "Widget is in invalid state. Processing was triggered with no label selected.";

  if (!HasLabeledVoxels(resultMask))
  {
    // Shown once the operation has returned, as it still holds the busy cursor and its progress task.
    QTimer::singleShot(0, this, [this]()
      {
        QMessageBox::information(this->window(), QStringLiteral("Boolean Operations"),
          QStringLiteral("The result is empty. No label was added."));
      });
    return;
  }

  auto groupID = seg->AddGroup();

  mitk::SegGroupInsertUndoRedoHelper undoRedoGenerator(seg, { groupID });

  auto newLabel = mitk::LabelSetImageHelper::CreateNewLabel(seg, labelName, true);
  // Stamp before AddLabelWithContent: the default addAsClone copies these properties into the stored
  // label, and the stamp lands before RegisterUndoRedoOperationEvent so undo/redo capture it.
  newLabel->AddToolUse(mitk::Label::AlgorithmType::SEMIAUTOMATIC, provenanceOpName);
  seg->AddLabelWithContent(newLabel, resultMask, groupID, 1);

  undoRedoGenerator.RegisterUndoRedoOperationEvent("Add boolean operation result as new group \""
    + mitk::LabelSetImageHelper::CreateDisplayGroupName(seg, groupID) + "\".");

  m_Controls->labelInspector->GetMultiLabelSegmentation()->Modified();
  m_Controls->labelInspector->GetMultiLabelNode()->Modified();
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}
