/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMorphologicalOperationsWidget.h>
#include <ui_QmitkMorphologicalOperationsWidgetControls.h>

#include <mitkMultiLabelPredicateHelper.h>
#include <mitkProgressTask.h>
#include <mitkLabelSetImageConverter.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkSegChangeOperationApplier.h>

namespace
{
  constexpr int CROSS_RADIUS = 1;
}

QmitkMorphologicalOperationsWidget::QmitkMorphologicalOperationsWidget(mitk::DataStorage* dataStorage, QWidget* parent)
  : QWidget(parent)
{
  m_Controls = std::make_unique<Ui::QmitkMorphologicalOperationsWidgetControls>();
  m_Controls->setupUi(this);

  m_Controls->segNodeSelector->SetDataStorage(dataStorage);
  m_Controls->segNodeSelector->SetNodePredicate(mitk::GetMultiLabelSegmentationPredicate());
  m_Controls->segNodeSelector->SetSelectionIsOptional(false);
  m_Controls->segNodeSelector->SetInvalidInfo(QStringLiteral("Please select segmentation"));
  m_Controls->segNodeSelector->SetPopUpTitel(QStringLiteral("Select segmentation"));
  m_Controls->segNodeSelector->SetPopUpHint(QStringLiteral("Select the segmentation that should be modified."));

  connect(m_Controls->btnClosing, SIGNAL(clicked()), this, SLOT(OnClosingButtonClicked()));
  connect(m_Controls->btnOpening, SIGNAL(clicked()), this, SLOT(OnOpeningButtonClicked()));
  connect(m_Controls->btnDilatation, SIGNAL(clicked()), this, SLOT(OnDilatationButtonClicked()));
  connect(m_Controls->btnErosion, SIGNAL(clicked()), this, SLOT(OnErosionButtonClicked()));
  connect(m_Controls->btnFillHoles, SIGNAL(clicked()), this, SLOT(OnFillHolesButtonClicked()));
  connect(m_Controls->radioButtonMorphoCross, SIGNAL(clicked()), this, SLOT(OnRadioButtonsClicked()));
  connect(m_Controls->radioButtonMorphoBall, SIGNAL(clicked()), this, SLOT(OnRadioButtonsClicked()));
  connect(m_Controls->segNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged,
    this, &QmitkMorphologicalOperationsWidget::OnSelectionChanged);

  connect(m_Controls->labelInspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
    this, [this](mitk::MultiLabelSegmentation::LabelValueVectorType /*labels*/) {this->ConfigureButtons(); });

  m_Controls->segNodeSelector->SetAutoSelectNewNodes(true);
}

QmitkMorphologicalOperationsWidget::~QmitkMorphologicalOperationsWidget()
{
  m_Controls->labelInspector->SetMultiLabelNode(nullptr);
}

void QmitkMorphologicalOperationsWidget::OnSelectionChanged(QmitkAbstractNodeSelectionWidget::NodeList /*nodes*/)
{
  auto node = m_Controls->segNodeSelector->GetSelectedNode();
  m_Controls->labelInspector->SetMultiLabelNode(node);

  this->ConfigureButtons();
}

void QmitkMorphologicalOperationsWidget::ConfigureButtons()
{
  auto node = m_Controls->segNodeSelector->GetSelectedNode();

  bool enable = node.IsNotNull() && !m_Controls->labelInspector->GetSelectedLabels().empty();

  m_Controls->btnClosing->setEnabled(enable);
  m_Controls->btnDilatation->setEnabled(enable);
  m_Controls->btnErosion->setEnabled(enable);
  m_Controls->btnFillHoles->setEnabled(enable);
  m_Controls->btnOpening->setEnabled(enable);
}

void QmitkMorphologicalOperationsWidget::OnRadioButtonsClicked()
{
  const bool isBall = m_Controls->radioButtonMorphoBall->isChecked();

  // A cross is always applied with radius 1. Its disabled controls show that radius instead of the
  // one of the ball, which is kept for the way back.
  if (isBall)
  {
    if (m_BallRadius.has_value())
    {
      m_Controls->spinBoxMorphFactor->setValue(m_BallRadius.value());
      m_BallRadius.reset();
    }
  }
  else if (!m_BallRadius.has_value())
  {
    m_BallRadius = m_Controls->spinBoxMorphFactor->value();
    m_Controls->spinBoxMorphFactor->setValue(CROSS_RADIUS);
  }

  m_Controls->sliderMorphFactor->setEnabled(isBall);
  m_Controls->spinBoxMorphFactor->setEnabled(isBall);
}

void QmitkMorphologicalOperationsWidget::OnClosingButtonClicked()
{
  this->Processing(mitk::MorphologicalOperations::Closing, "Closing");
}

void QmitkMorphologicalOperationsWidget::OnOpeningButtonClicked()
{
  this->Processing(mitk::MorphologicalOperations::Opening, "Opening");
}

void QmitkMorphologicalOperationsWidget::OnDilatationButtonClicked()
{
  this->Processing(mitk::MorphologicalOperations::Dilate, "Dilate");
}

void QmitkMorphologicalOperationsWidget::OnErosionButtonClicked()
{
  this->Processing(mitk::MorphologicalOperations::Erode, "Erode");
}

void QmitkMorphologicalOperationsWidget::OnFillHolesButtonClicked()
{
  auto wrapper = [](mitk::Image::Pointer& image, int,
    mitk::MorphologicalOperations::StructuralElementType)
    {
      mitk::MorphologicalOperations::FillHoles(image);
    };

  this->Processing(wrapper, "FillHoles", false);
}

mitk::MorphologicalOperations::StructuralElementType QmitkMorphologicalOperationsWidget::CreateStructerElement_UI() const
{
  bool isBall = m_Controls->radioButtonMorphoBall->isChecked();
  int accum_flag = 0;
  if(isBall){
   if(m_Controls->planeSelectionComboBox->currentIndex() == 0) accum_flag = mitk::MorphologicalOperations::Ball; // 3D Operation
   if(m_Controls->planeSelectionComboBox->currentIndex() == 1) accum_flag = mitk::MorphologicalOperations::Ball_Axial; // 2D Operation - Axial plane
   if(m_Controls->planeSelectionComboBox->currentIndex() == 2) accum_flag = mitk::MorphologicalOperations::Ball_Sagittal; // 2D Operation - Sagittal plane
   if(m_Controls->planeSelectionComboBox->currentIndex() == 3) accum_flag = mitk::MorphologicalOperations::Ball_Coronal; // 2D Operation - Coronal plane
  }else{
    if(m_Controls->planeSelectionComboBox->currentIndex() == 0) accum_flag = mitk::MorphologicalOperations::Cross;
    if(m_Controls->planeSelectionComboBox->currentIndex() == 1) accum_flag = mitk::MorphologicalOperations::Cross_Axial;
    if(m_Controls->planeSelectionComboBox->currentIndex() == 2) accum_flag = mitk::MorphologicalOperations::Cross_Sagittal;
    if(m_Controls->planeSelectionComboBox->currentIndex() == 3) accum_flag = mitk::MorphologicalOperations::Cross_Coronal;
  }
  return (mitk::MorphologicalOperations::StructuralElementType)accum_flag;
}

mitk::Image::Pointer QmitkMorphologicalOperationsWidget::GetSelectedLabelMask() const
{
  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation(); 
  if (seg == nullptr) mitkThrow() << "Widget is in invalid state. Processing was triggered with no segmentation selected.";

  auto labels = m_Controls->labelInspector->GetSelectedLabels();
  if (labels.empty()) mitkThrow() << "Widget is in invalid state. Processing was triggered with no label selected.";

  return mitk::CreateLabelMask(seg, labels.front(), true);
}

void QmitkMorphologicalOperationsWidget::SaveResultLabelMask(
  const mitk::Image* resultMask, const std::string& labelName, const std::string& provenanceOpName) const
{
  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation();
  if (seg == nullptr) mitkThrow() << "Widget is in invalid state. Processing was triggered with no segmentation selected.";

  auto labels = m_Controls->labelInspector->GetSelectedLabels();
  if (labels.empty()) mitkThrow() << "Widget is in invalid state. Processing was triggered with no label selected.";

  if (m_Controls->checkNewLabel->isChecked())
  {
    auto groupID = seg->AddGroup();
    mitk::SegGroupInsertUndoRedoHelper undoRedoGenerator(seg, { groupID });

    auto newLabel = mitk::LabelSetImageHelper::CreateNewLabel(seg, labelName, true);
    // Stamp before AddLabelWithContent (clone carries it) and before RegisterUndoRedoOperationEvent
    // so undo/redo capture the provenance.
    newLabel->AddToolUse(mitk::Label::AlgorithmType::SEMIAUTOMATIC, provenanceOpName);
    seg->AddLabelWithContent(newLabel, resultMask, groupID, 1);

    undoRedoGenerator.RegisterUndoRedoOperationEvent("Add morphologic operation result \"" + labelName + "\" in new group");
  }
  else
  {
    auto groupID = seg->GetGroupIndexOfLabel(labels.front());

    mitk::SegGroupModifyUndoRedoHelper undoRedoGenerator(seg, { groupID }, true);

    mitk::TransferLabelContent(resultMask, seg->GetGroupImage(groupID), seg->GetConstLabelsByValue(seg->GetLabelValuesByGroup(groupID)),
      mitk::MultiLabelSegmentation::UNLABELED_VALUE, mitk::MultiLabelSegmentation::UNLABELED_VALUE, false, { {1, labels.front()} },
      mitk::MultiLabelSegmentation::MergeStyle::Replace, mitk::MultiLabelSegmentation::OverwriteStyle::RegardLocks);

    // Stamp the in-place modified label before RegisterUndoRedoOperationEvent so undo/redo capture it.
    if (auto affectedLabel = seg->GetLabel(labels.front()))
      affectedLabel->AddToolUse(mitk::Label::AlgorithmType::SEMIAUTOMATIC, provenanceOpName);

    undoRedoGenerator.RegisterUndoRedoOperationEvent("Update \"" + labelName + "\" by morphologic operation result");
  }

  m_Controls->labelInspector->GetMultiLabelSegmentation()->Modified();
  m_Controls->labelInspector->GetMultiLabelNode()->Modified();
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkMorphologicalOperationsWidget::Processing(std::function<MorphFunctionType> morphFunction, const std::string& opsName,
  bool usesStructuringElement) const
{
  QApplication::setOverrideCursor(QCursor(Qt::BusyCursor));

  mitk::ProgressTask task("Morphological " + opsName, 3);

  mitk::Image::Pointer image = this->GetSelectedLabelMask();
  task.Progress();

  mitk::MorphologicalOperations::StructuralElementType structuralElement = CreateStructerElement_UI();

  const int factor = m_Controls->radioButtonMorphoBall->isChecked()
    ? m_Controls->spinBoxMorphFactor->value()
    : CROSS_RADIUS;

  try
  {
    morphFunction(image, factor, structuralElement);
  }
  catch (const itk::ExceptionObject& exception)
  {
    MITK_WARN << "Exception caught: " << exception.GetDescription();

    QApplication::restoreOverrideCursor();
    return;
  }
  task.Progress();

  auto seg = m_Controls->labelInspector->GetMultiLabelSegmentation();
  auto labels = m_Controls->labelInspector->GetSelectedLabels();

  std::stringstream labelName;
  labelName << opsName;
  if (usesStructuringElement)
    labelName << " (r=" << factor << ")";
  labelName << " " << seg->GetLabel(labels.front())->GetName();

  this->SaveResultLabelMask(image, labelName.str(), "Morphological " + opsName);
  task.Progress();

  QApplication::restoreOverrideCursor();
}
