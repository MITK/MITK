/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMultiLabelSegWithPreviewToolGUIBase.h>
#include <mitkSegWithPreviewTool.h>

#include <QRadioButton>
#include <QBoxLayout>

QmitkMultiLabelSegWithPreviewToolGUIBase::QmitkMultiLabelSegWithPreviewToolGUIBase() : QmitkSegWithPreviewToolGUIBase(false)
{
  auto enableMLSelectedDelegate = [this](bool enabled)
  {
    auto tool = this->GetConnectedToolAs<mitk::SegWithPreviewTool>();
    return nullptr != tool
      ? (tool->GetLabelTransferScope() == mitk::SegWithPreviewTool::LabelTransferScope::AllLabels || !tool->GetSelectedLabels().empty()) && enabled
      : false;
  };

  m_EnableConfirmSegBtnFnc = enableMLSelectedDelegate;
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::InitializeUI(QBoxLayout* mainLayout)
{
  auto radioTransferAll = new QRadioButton("Transfer all labels", this);
  radioTransferAll->setToolTip("Transfer all preview labels when confirmed.");
  radioTransferAll->setChecked(true);
  connect(radioTransferAll, &QAbstractButton::toggled, this, &QmitkMultiLabelSegWithPreviewToolGUIBase::OnRadioTransferAllClicked);
  mainLayout->addWidget(radioTransferAll);
  m_RadioTransferAll = radioTransferAll;

  auto radioTransferSelected = new QRadioButton("Transfer selected labels", this);
  radioTransferSelected->setToolTip("Transfer the selected preview labels when confirmed.");
  radioTransferSelected->setChecked(false);
  mainLayout->addWidget(radioTransferSelected);
  m_RadioTransferSelected = radioTransferSelected;

  m_LabelSelectionList = new QmitkSimpleLabelSetListWidget(this);
  m_LabelSelectionList->setObjectName(QString::fromUtf8("m_LabelSelectionList"));
  QSizePolicy sizePolicy2(QSizePolicy::Minimum, QSizePolicy::MinimumExpanding);
  sizePolicy2.setHorizontalStretch(0);
  sizePolicy2.setVerticalStretch(0);
  sizePolicy2.setHeightForWidth(m_LabelSelectionList->sizePolicy().hasHeightForWidth());
  m_LabelSelectionList->setSizePolicy(sizePolicy2);
  m_LabelSelectionList->setMaximumSize(QSize(10000000, 10000000));
  m_LabelSelectionList->setVisible(false);

  mainLayout->addWidget(m_LabelSelectionList);
  connect(m_LabelSelectionList, &QmitkSimpleLabelSetListWidget::SelectedLabelsChanged, this, &QmitkMultiLabelSegWithPreviewToolGUIBase::OnLabelSelectionChanged);

  this->OnRadioTransferAllClicked(true);

  Superclass::InitializeUI(mainLayout);
}

namespace
{
  mitk::SegWithPreviewTool::SelectedLabelVectorType ToLabelValues(const QmitkSimpleLabelSetListWidget::LabelVectorType& labels)
  {
    mitk::SegWithPreviewTool::SelectedLabelVectorType labelValues;

    for (const auto& label : labels)
      labelValues.push_back(label->GetValue());

    return labelValues;
  }
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::ConnectNewTool(mitk::SegWithPreviewTool* newTool)
{
  // The tool outlives this GUI and would otherwise keep the labels selected in an earlier one.
  // Before the superclass, whose EnableWidgets() decides about the Confirm button.
  newTool->SetSelectedLabels(nullptr != m_LabelSelectionList
    ? ToLabelValues(m_LabelSelectionList->SelectedLabels())
    : mitk::SegWithPreviewTool::SelectedLabelVectorType());

  Superclass::ConnectNewTool(newTool);
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::OnLabelSelectionChanged(const QmitkSimpleLabelSetListWidget::LabelVectorType& selectedLabels)
{
  auto tool = this->GetConnectedToolAs<mitk::SegWithPreviewTool>();
  if (nullptr != tool)
  {
    tool->SetSelectedLabels(ToLabelValues(selectedLabels));
    this->ActualizePreviewLabelVisibility();

    // Re-evaluates the Confirm button through its delegate. The selection also
    // changes while a tool whose update computes off the GUI thread replaces
    // the labels of the preview; the controls must stay disabled then.
    this->EnableWidgets(!tool->IsUpdating());
  }
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::ActualizePreviewLabelVisibility()
{
  auto tool = this->GetConnectedToolAs<mitk::SegWithPreviewTool>();
  if (nullptr != tool)
  {
    auto preview = tool->GetPreviewSegmentation();
    if (nullptr != preview)
    {
      auto labels = tool->GetTransfersAllPreviewGroups()
        ? preview->GetLabels()
        : preview->GetLabelsByValue(preview->GetLabelValuesByGroup(preview->GetActiveLayer()));
      auto selectedLabels = tool->GetSelectedLabels();

      for (auto label : labels)
      {
        bool isVisible = tool->GetLabelTransferScope() == mitk::SegWithPreviewTool::LabelTransferScope::AllLabels
          || (std::find(selectedLabels.begin(), selectedLabels.end(), label->GetValue()) != selectedLabels.end());
        label->SetVisible(isVisible);
        preview->UpdateLookupTable(label->GetValue());
      }
      preview->GetLookupTable()->Modified();
    }
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::OnRadioTransferAllClicked(bool checked)
{
  m_LabelSelectionList->setVisible(!checked);

  auto tool = this->GetConnectedToolAs<mitk::SegWithPreviewTool>();
  if (nullptr != tool)
  {
    if (checked)
    {
      tool->SetLabelTransferScope(mitk::SegWithPreviewTool::LabelTransferScope::AllLabels);
    }
    else
    {
      tool->SetLabelTransferScope(mitk::SegWithPreviewTool::LabelTransferScope::SelectedLabels);
    }
  }
  this->ActualizePreviewLabelVisibility();
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::EnableWidgets(bool enabled)
{
  Superclass::EnableWidgets(enabled);
  if (nullptr != m_LabelSelectionList)
  {
    m_LabelSelectionList->setEnabled(enabled);
  }

  if (nullptr != m_RadioTransferAll)
  {
    m_RadioTransferAll->setEnabled(enabled);
  }

  if (nullptr != m_RadioTransferSelected)
  {
    m_RadioTransferSelected->setEnabled(enabled);
  }
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::SetLabelSetPreview(const mitk::MultiLabelSegmentation* preview)
{
  if (nullptr != m_LabelSelectionList)
  {
    // Offers exactly the labels that "Transfer all labels" would transfer.
    auto tool = this->GetConnectedToolAs<mitk::SegWithPreviewTool>();
    m_LabelSelectionList->SetShowsAllLayers(nullptr != tool && tool->GetTransfersAllPreviewGroups());
    m_LabelSelectionList->SetLabelSetImage(preview);
  }
}

void QmitkMultiLabelSegWithPreviewToolGUIBase::DisplayTransferWidgets(bool enabled)
{
  if (nullptr != m_RadioTransferAll)
  {
    m_RadioTransferAll->setVisible(enabled);
  }

  if (nullptr != m_RadioTransferSelected)
  {
    m_RadioTransferSelected->setVisible(enabled);
  }
}
