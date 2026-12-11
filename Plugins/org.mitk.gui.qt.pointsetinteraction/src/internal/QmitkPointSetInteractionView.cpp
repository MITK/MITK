/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkPointSetInteractionView.h"

#include <QInputDialog>

#include <mitkIRenderWindowPart.h>
#include <mitkNodePredicateAnd.h>
#include <mitkNodePredicateDataType.h>
#include <mitkNodePredicateNot.h>
#include <mitkNodePredicateOr.h>
#include <mitkNodePredicateProperty.h>

#include <QmitkPointListWidget.h>

#include <ui_QmitkPointSetInteractionViewControls.h>

const std::string QmitkPointSetInteractionView::VIEW_ID = "org.mitk.views.pointsetinteraction";

QmitkPointSetInteractionView::QmitkPointSetInteractionView()
{
}

QmitkPointSetInteractionView::~QmitkPointSetInteractionView()
{
}

void QmitkPointSetInteractionView::CreateQtPartControl(QWidget *parent)
{
  m_Controls = std::make_unique<Ui::QmitkPointSetInteractionViewControls>();
  m_Controls->setupUi(parent);

  m_Controls->selectedPointSetWidget->SetDataStorage(GetDataStorage());
  m_Controls->selectedPointSetWidget->SetNodePredicate(mitk::NodePredicateAnd::New(
    mitk::TNodePredicateDataType<mitk::PointSet>::New(),
    mitk::NodePredicateNot::New(mitk::NodePredicateOr::New(
      mitk::NodePredicateProperty::New("helper object"),
      mitk::NodePredicateProperty::New("hidden object")))));

  m_Controls->selectedPointSetWidget->SetSelectionIsOptional(true);
  m_Controls->selectedPointSetWidget->SetAutoSelectNewNodes(true);
  m_Controls->selectedPointSetWidget->SetEmptyInfo(QString("Please select a point set"));
  m_Controls->selectedPointSetWidget->SetPopUpTitel(QString("Select point set"));

  connect(m_Controls->selectedPointSetWidget, &QmitkSingleNodeSelectionWidget::CurrentSelectionChanged,
    this, &QmitkPointSetInteractionView::OnCurrentSelectionChanged);

  connect(m_Controls->addPointSetPushButton, &QPushButton::clicked,
    this, &QmitkPointSetInteractionView::OnAddPointSetClicked);

  connect(m_Controls->poinSetListWidget, &QmitkPointListWidget::PointSelectedInList,
    this, &QmitkPointSetInteractionView::OnPointSelectedInList);

  this->OnCurrentSelectionChanged(m_Controls->selectedPointSetWidget->GetSelectedNodes());
}

void QmitkPointSetInteractionView::SetFocus()
{
  m_Controls->addPointSetPushButton->setFocus();
}

void QmitkPointSetInteractionView::OnCurrentSelectionChanged(QmitkSingleNodeSelectionWidget::NodeList /*nodes*/)
{
  m_Controls->poinSetListWidget->SetPointSetNode(m_Controls->selectedPointSetWidget->GetSelectedNode());
}

void QmitkPointSetInteractionView::OnPointSelectedInList(const mitk::Point3D& point)
{
  if (auto* renderWindowPart = this->GetRenderWindowPart(); nullptr != renderWindowPart)
  {
    try
    {
      renderWindowPart->SetSelectedPosition(point, mitk::SelectedPositionScope::ActiveWindow);
    }
    catch (const mitk::NoRenderWindowException& e)
    {
      MITK_WARN << "Cannot go to the point: " << e.GetDescription();
    }
  }
}

void QmitkPointSetInteractionView::OnAddPointSetClicked()
{
  // ask for the name of the point set
  bool ok = false;
  QString name = QInputDialog::getText(QApplication::activeWindow(),
    tr("Add point set..."), tr("Enter name for the new point set"), QLineEdit::Normal, tr("PointSet"), &ok);
  if (!ok || name.isEmpty())
  {
    return;
  }

  mitk::PointSet::Pointer pointSet = mitk::PointSet::New();
  mitk::DataNode::Pointer pointSetNode = mitk::DataNode::New();
  pointSetNode->SetData(pointSet);
  pointSetNode->SetProperty("name", mitk::StringProperty::New(name.toStdString()));
  pointSetNode->SetProperty("opacity", mitk::FloatProperty::New(1));
  pointSetNode->SetColor(1.0, 1.0, 0.0);
  this->GetDataStorage()->Add(pointSetNode);

  m_Controls->selectedPointSetWidget->SetCurrentSelectedNode(pointSetNode);
}
