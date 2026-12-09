/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkExtractFromMultiLabelSegmentationWidget.h>
#include <ui_QmitkExtractFromMultiLabelSegmentationWidgetControls.h>

#include <mitkDataStorage.h>
#include <mitkException.h>
#include <mitkExceptionMacro.h>
#include <mitkProgressTask.h>
#include <mitkProperties.h>
#include <mitkLabelSetImage.h>
#include <mitkMultiLabelPredicateHelper.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkLabelSetImageConverter.h>
#include <mitkRenderingManager.h>

#include <QmitkNodeSelectionDialog.h>

QmitkExtractFromMultiLabelSegmentationWidget::QmitkExtractFromMultiLabelSegmentationWidget(mitk::DataStorage* dataStorage, QWidget* parent)
  : QWidget(parent), m_DataStorage(dataStorage)
{
  m_Controls = std::make_unique<Ui::QmitkExtractFromMultiLabelSegmentationWidgetControls>();
  m_Controls->setupUi(this);

  m_Controls->segNodeSelector->SetDataStorage(dataStorage);
  m_Controls->segNodeSelector->SetNodePredicate(mitk::GetMultiLabelSegmentationPredicate());
  m_Controls->segNodeSelector->SetSelectionIsOptional(false);
  m_Controls->segNodeSelector->SetInvalidInfo(QStringLiteral("Please select segmentation for extraction."));
  m_Controls->segNodeSelector->SetPopUpTitel(QStringLiteral("Select segmentation"));
  m_Controls->segNodeSelector->SetPopUpHint(QStringLiteral("Select the segmentation that should be used as source for extraction."));

  m_Controls->labelInspector->SetMultiSelectionMode(true);

  m_Controls->checkExtractSelected->setChecked(false);

  m_Controls->checkClassMap->setChecked(false);
  m_Controls->checkInstanceMap->setChecked(true);
  m_Controls->checkInstanceMask->setChecked(true);

  this->ConfigureWidgets();

  connect (m_Controls->btnExtract, &QAbstractButton::clicked, this, &QmitkExtractFromMultiLabelSegmentationWidget::OnExtractPressed);
  connect (m_Controls->btnRemoveResult, &QAbstractButton::clicked, this, &QmitkExtractFromMultiLabelSegmentationWidget::OnRemoveResultPressed);

  connect(m_Controls->segNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged,
    this, &QmitkExtractFromMultiLabelSegmentationWidget::OnSegSelectionChanged);

  auto widget = this;
  connect(m_Controls->checkInstanceMap, &QCheckBox::toggled,
    this, [widget](bool) {widget->ConfigureWidgets(); });
  connect(m_Controls->checkClassMap, &QCheckBox::toggled,
    this, [widget](bool) {widget->ConfigureWidgets(); });
  connect(m_Controls->checkInstanceMask, &QCheckBox::toggled,
    this, [widget](bool) {widget->ConfigureWidgets(); });
  connect(m_Controls->checkExtractSelected, &QCheckBox::toggled,
    this, [widget](bool) {widget->ConfigureWidgets(); });
  connect(m_Controls->labelInspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
    this, [widget](mitk::MultiLabelSegmentation::LabelValueVectorType) {widget->ConfigureWidgets(); });

  m_Controls->segNodeSelector->SetAutoSelectNewNodes(true);
}

QmitkExtractFromMultiLabelSegmentationWidget::~QmitkExtractFromMultiLabelSegmentationWidget()
{
  m_Controls->labelInspector->SetMultiLabelNode(nullptr);
}

void QmitkExtractFromMultiLabelSegmentationWidget::ConfigureWidgets()
{
  m_InternalEvent = true;
  m_Controls->labelInspector->setVisible(m_Controls->checkExtractSelected->isChecked());

  const bool hasOutput = m_Controls->checkInstanceMap->isChecked() || m_Controls->checkInstanceMask->isChecked() || m_Controls->checkClassMap->isChecked();
  const bool hasSource = m_Controls->segNodeSelector->GetSelectedNode().IsNotNull()
    && (!m_Controls->checkExtractSelected->isChecked() || !m_Controls->labelInspector->GetSelectedLabels().empty());
  m_Controls->btnExtract->setEnabled(hasOutput && hasSource);

  this->UpdateRemoveResultButton();
  m_InternalEvent = false;
}

void QmitkExtractFromMultiLabelSegmentationWidget::OnSegSelectionChanged(QmitkAbstractNodeSelectionWidget::NodeList /*nodes*/)
{
  if (!m_InternalEvent)
  {
    m_Controls->labelInspector->SetMultiLabelNode(m_Controls->segNodeSelector->GetSelectedNode());
    this->ConfigureWidgets();
  }
}

mitk::DataNode::Pointer QmitkExtractFromMultiLabelSegmentationWidget::StoreToDataStorage(mitk::Image* image, const std::string& name, mitk::DataNode* parent)
{
  auto dataStorage = m_DataStorage.Lock();
  if (dataStorage.IsNull())
  {
    mitkThrow() << "QmitkExtractFromMultiLabelSegmentationWidget is in invalid state. No datastorage is set.";
  }

  mitk::DataNode::Pointer outNode = mitk::DataNode::New();
  outNode->SetName(name);
  outNode->SetData(image);

  dataStorage->Add(outNode, parent);

  return outNode;
}

void QmitkExtractFromMultiLabelSegmentationWidget::OnExtractPressed()
{
  auto selectedNodes = m_Controls->segNodeSelector->GetSelectedNodes();
  if (selectedNodes.empty())
  {
    return;
  }

  QApplication::setOverrideCursor(QCursor(Qt::BusyCursor));

  auto node = selectedNodes.front();

  m_LastResultNodes.clear();

  auto seg = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());

  auto selectedLabelValues = seg->GetAllLabelValues();
  if (m_Controls->checkExtractSelected->isChecked())
    selectedLabelValues = m_Controls->labelInspector->GetSelectedLabels();

  auto groupLabelValueMap = mitk::LabelSetImageHelper::SplitLabelValuesByGroup(seg,selectedLabelValues);

  unsigned int numSteps = 0;
  if (m_Controls->checkInstanceMap->isChecked()) numSteps += groupLabelValueMap.size();
  if (m_Controls->checkInstanceMask->isChecked()) numSteps += selectedLabelValues.size();
  if (m_Controls->checkClassMap->isChecked()) numSteps += groupLabelValueMap.size();

  mitk::ProgressTask task("Extracting from segmentation", numSteps);

  for (auto& [groupID, labelValues] : groupLabelValueMap)
  {
    if (m_Controls->checkInstanceMap->isChecked())
    {
      auto image = seg->GetGroupImage(groupID)->Clone();
      if (m_Controls->checkExtractSelected->isChecked())
      {
        image = mitk::CreateFilteredGroupImage(seg, groupID, labelValues);
      }

      std::string name = "InstanceMap " + mitk::LabelSetImageHelper::CreateDisplayGroupName(seg, groupID);
      m_LastResultNodes.emplace_back(this->StoreToDataStorage(image, name, node).GetPointer());
      task.Progress();
    }
    if (m_Controls->checkClassMap->isChecked())
    {
      auto [image,lookup] = mitk::CreateLabelClassMap(seg, groupID, labelValues);
      std::string name = "ClassMap " + mitk::LabelSetImageHelper::CreateDisplayGroupName(seg, groupID);
      m_LastResultNodes.emplace_back(this->StoreToDataStorage(image, name, node).GetPointer());
      task.Progress();
    }
    if (m_Controls->checkInstanceMask->isChecked())
    {
      for (auto& labelValue : labelValues)
      {
        auto image = mitk::CreateLabelMask(seg,labelValue,false);
        std::string name = "LabelMask " + seg->GetLabel(labelValue)->GetName() + " [" + std::to_string(labelValue) + "]";
        m_LastResultNodes.emplace_back(this->StoreToDataStorage(image, name, node).GetPointer());
        task.Progress();
      }
    }
  }
  QList<mitk::DataNode::Pointer> resultNodes;
  for (const auto& weakNode : m_LastResultNodes)
  {
    auto resultNode = weakNode.Lock();
    if (resultNode.IsNotNull())
      resultNodes.append(resultNode);
  }

  this->UpdateRemoveResultButton();

  if (!resultNodes.empty())
    emit NewResultsReady(resultNodes);

  QApplication::restoreOverrideCursor();
}

void QmitkExtractFromMultiLabelSegmentationWidget::OnRemoveResultPressed()
{
  auto dataStorage = m_DataStorage.Lock();
  if (dataStorage.IsNotNull())
  {
    for (const auto& weakNode : m_LastResultNodes)
    {
      auto node = weakNode.Lock();
      if (node.IsNotNull() && dataStorage->Exists(node))
        dataStorage->Remove(node);
    }
  }

  m_LastResultNodes.clear();
  this->UpdateRemoveResultButton();
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkExtractFromMultiLabelSegmentationWidget::UpdateRemoveResultButton()
{
  auto dataStorage = m_DataStorage.Lock();
  bool canRemove = false;
  if (dataStorage.IsNotNull())
  {
    for (const auto& weakNode : m_LastResultNodes)
    {
      auto node = weakNode.Lock();
      if (node.IsNotNull() && dataStorage->Exists(node))
      {
        canRemove = true;
        break;
      }
    }
  }
  m_Controls->btnRemoveResult->setEnabled(canRemove);
}
