/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

// Blueberry
#include <berryISelectionService.h>
#include <ui_QmitkMatchPointRegistrationEvaluator.h>
#include <berryIWorkbenchWindow.h>

// Mitk
#include <mitkStatusBar.h>
#include <mitkRelationDestinationResolver.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkNodePredicateAnd.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkRegistrationHelper.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkProperties.h>
#include <mitkGlobalPosition.h>
#include <mitkRenderingManager.h>
#include <mitkTimeNavigationController.h>

// Qmitk
#include <QmitkRenderWindow.h>
#include "QmitkMatchPointRegistrationEvaluator.h"

// Qt
#include <QMessageBox>
#include <QErrorMessage>
#include <QTimer>


const std::string QmitkMatchPointRegistrationEvaluator::VIEW_ID =
    "org.mitk.views.matchpoint.registration.evaluator";

const std::string QmitkMatchPointRegistrationEvaluator::HelperNodeName =
    "RegistrationEvaluationHelper";

QmitkMatchPointRegistrationEvaluator::QmitkMatchPointRegistrationEvaluator()
  : m_Controls(std::make_unique<Ui::MatchPointRegistrationEvaluatorControls>()),
    m_Parent(nullptr),
    m_activeEvaluation(false),
    m_currentSelectedTimePoint(0.0)
{
  m_currentSelectedPosition.Fill(0.0);
}

QmitkMatchPointRegistrationEvaluator::~QmitkMatchPointRegistrationEvaluator()
{
  if (this->m_selectedEvalNode.IsNotNull())
  {
    this->RemoveEvalNode();
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkMatchPointRegistrationEvaluator::SetFocus()
{

}

void QmitkMatchPointRegistrationEvaluator::Error(QString msg)
{
	mitk::StatusBar::GetInstance()->DisplayErrorText(msg.toLatin1());
	MITK_ERROR << msg.toStdString().c_str();
}

void QmitkMatchPointRegistrationEvaluator::CreateQtPartControl(QWidget* parent)
{
	// create GUI widgets from the Qt Designer's .ui file
	m_Controls->setupUi(parent);

	m_Parent = parent;

  this->m_Controls->registrationNodeSelector->SetDataStorage(this->GetDataStorage());
  this->m_Controls->registrationNodeSelector->SetSelectionIsOptional(true);
  this->m_Controls->movingNodeSelector->SetDataStorage(this->GetDataStorage());
  this->m_Controls->movingNodeSelector->SetSelectionIsOptional(false);
  this->m_Controls->targetNodeSelector->SetDataStorage(this->GetDataStorage());
  this->m_Controls->targetNodeSelector->SetSelectionIsOptional(false);

  this->m_Controls->registrationNodeSelector->SetInvalidInfo("Select valid registration.");
  this->m_Controls->registrationNodeSelector->SetEmptyInfo("Assuming identity. Select registration to change.");
  this->m_Controls->registrationNodeSelector->SetPopUpTitel("Select registration.");
  this->m_Controls->registrationNodeSelector->SetPopUpHint("Select a registration object that should be evaluated. If no registration is selected, identity will be assumed for evaluation.");

  this->m_Controls->movingNodeSelector->SetInvalidInfo("Select moving image.");
  this->m_Controls->movingNodeSelector->SetPopUpTitel("Select moving image.");
  this->m_Controls->movingNodeSelector->SetPopUpHint("Select the moving image for the evaluation. This is the image that will be mapped by the registration.");
  this->m_Controls->targetNodeSelector->SetInvalidInfo("Select target image.");
  this->m_Controls->targetNodeSelector->SetPopUpTitel("Select target image.");
  this->m_Controls->targetNodeSelector->SetPopUpHint("Select the target image for the evaluation.");
  this->m_Controls->checkAutoSelect->setChecked(true);

  this->ConfigureNodePredicates();

  connect(m_Controls->pbEval, SIGNAL(clicked()), this, SLOT(OnEvalBtnPushed()));
  connect(m_Controls->pbStop, SIGNAL(clicked()), this, SLOT(OnStopBtnPushed()));
  connect(m_Controls->evalSettings, SIGNAL(SettingsChanged(mitk::DataNode*)), this, SLOT(OnSettingsChanged(mitk::DataNode*)));

  connect(m_Controls->registrationNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointRegistrationEvaluator::OnNodeSelectionChanged);
  connect(m_Controls->movingNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointRegistrationEvaluator::OnNodeSelectionChanged);
  connect(m_Controls->targetNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointRegistrationEvaluator::OnNodeSelectionChanged);

  connect(&m_SliceChangeListener, &QmitkSliceNavigationListener::SelectedPositionChanged, this, &QmitkMatchPointRegistrationEvaluator::OnSliceChanged);
  connect(&m_SliceChangeListener, &QmitkSliceNavigationListener::SelectedTimePointChanged, this, &QmitkMatchPointRegistrationEvaluator::OnSliceChanged);

  m_selectedEvalNode = this->GetDataStorage()->GetNamedNode(HelperNodeName);

  this->CheckInputs();
	this->ConfigureControls();
}

void QmitkMatchPointRegistrationEvaluator::ConfigureNodePredicates()
{
  this->m_Controls->registrationNodeSelector->SetNodePredicate(mitk::MITKRegistrationHelper::RegNodePredicate());

  // Evaluations show 3D registrations only, so both slots take images with 3D time steps.
  const auto imagePredicate = mitk::NodePredicateAnd::New(mitk::MITKRegistrationHelper::ImageNodePredicate(),
    mitk::MITKRegistrationHelper::TimeStepDimensionNodePredicate(3));
  this->m_Controls->movingNodeSelector->SetNodePredicate(imagePredicate);
  this->m_Controls->targetNodeSelector->SetNodePredicate(imagePredicate);
}

void QmitkMatchPointRegistrationEvaluator::CheckInputs()
{
  if (!m_activeEvaluation)
  {
    bool autoSelectInput = m_Controls->checkAutoSelect->isChecked() && this->m_spSelectedRegNode != this->m_Controls->registrationNodeSelector->GetSelectedNode();
    this->m_spSelectedRegNode = this->m_Controls->registrationNodeSelector->GetSelectedNode();
    this->m_spSelectedMovingNode = this->m_Controls->movingNodeSelector->GetSelectedNode();
    this->m_spSelectedTargetNode = this->m_Controls->targetNodeSelector->GetSelectedNode();

    if (this->m_spSelectedRegNode.IsNotNull() && (this->m_spSelectedMovingNode.IsNull() || autoSelectInput))
    {
      const auto moving = mitk::ResolveRelationDestination(*mitk::RegistrationMovingDataRelationRule::New(),
        this->m_spSelectedRegNode, *this->GetDataStorage());
      // A preselection the user can change, so an ambiguous relation preselects a candidate too.
      mitk::DataNode::Pointer movingNode = mitk::RelationDestination::Status::Ambiguous == moving.status ? moving.candidates.front() : moving.node;
      if (movingNode.IsNotNull())
      {
        QmitkSingleNodeSelectionWidget::NodeList selection({ movingNode });
        this->m_Controls->movingNodeSelector->SetCurrentSelection(selection);
        this->m_spSelectedMovingNode = this->m_Controls->movingNodeSelector->GetSelectedNode();
      }
    }

    if (this->m_spSelectedRegNode.IsNotNull() && (this->m_spSelectedTargetNode.IsNull() || autoSelectInput))
    {
      const auto target = mitk::ResolveRelationDestination(*mitk::RegistrationTargetDataRelationRule::New(),
        this->m_spSelectedRegNode, *this->GetDataStorage());
      mitk::DataNode::Pointer targetNode = mitk::RelationDestination::Status::Ambiguous == target.status ? target.candidates.front() : target.node;
      if (targetNode.IsNotNull())
      {
        QmitkSingleNodeSelectionWidget::NodeList selection({ targetNode });
        this->m_Controls->targetNodeSelector->SetCurrentSelection(selection);
        this->m_spSelectedTargetNode = this->m_Controls->targetNodeSelector->GetSelectedNode();
      }
    }
  }
}

void QmitkMatchPointRegistrationEvaluator::OnNodeSelectionChanged(QList<mitk::DataNode::Pointer> /*nodes*/)
{
  this->CheckInputs();
	this->ConfigureControls();
}

void QmitkMatchPointRegistrationEvaluator::NodeRemoved(const mitk::DataNode* node)
{
  if (node == this->m_spSelectedMovingNode
    || node == this->m_spSelectedRegNode
    || node == this->m_spSelectedTargetNode
    || node == this->m_selectedEvalNode)
  {
    if (node == this->m_selectedEvalNode)
    {
      this->m_selectedEvalNode = nullptr;
    }
    if (this->m_activeEvaluation)
    {
      MITK_INFO << "Stopped current MatchPoint evaluation session, because at least one relevant node was removed from storage.";
    }
    this->OnStopBtnPushed();
  }
}

void QmitkMatchPointRegistrationEvaluator::ConfigureControls()
{
  //config settings widget
  this->m_Controls->evalSettings->setVisible(m_activeEvaluation);
  this->m_Controls->pbEval->setEnabled(this->m_spSelectedMovingNode.IsNotNull()
    && this->m_spSelectedTargetNode.IsNotNull());
  this->m_Controls->pbEval->setVisible(!m_activeEvaluation);
  this->m_Controls->pbStop->setVisible(m_activeEvaluation);
  this->m_Controls->registrationNodeSelector->setEnabled(!m_activeEvaluation);
  this->m_Controls->movingNodeSelector->setEnabled(!m_activeEvaluation);
  this->m_Controls->targetNodeSelector->setEnabled(!m_activeEvaluation);
  this->m_Controls->checkAutoSelect->setEnabled(!m_activeEvaluation);
}


void QmitkMatchPointRegistrationEvaluator::OnSliceChanged()
{
  const auto currentSelectedPosition = m_SliceChangeListener.GetCurrentSelectedPosition();
  const auto currentTimePoint = m_SliceChangeListener.GetCurrentSelectedTimePoint();

  if (m_currentSelectedPosition != currentSelectedPosition
    || m_currentSelectedTimePoint != currentTimePoint)
  {
    m_currentSelectedPosition = currentSelectedPosition;
    m_currentSelectedTimePoint = currentTimePoint;

    if (this->m_selectedEvalNode.IsNotNull())
    {
      this->m_selectedEvalNode->SetProperty(mitk::nodeProp_RegEvalCurrentPosition, mitk::Point3dProperty::New(currentSelectedPosition));
    }
  }
}

void QmitkMatchPointRegistrationEvaluator::OnSettingsChanged(mitk::DataNode*)
{
  auto* renderWindowPart = this->GetRenderWindowPart();

  if (nullptr != renderWindowPart)
    renderWindowPart->RequestUpdate();
}

void QmitkMatchPointRegistrationEvaluator::OnEvalBtnPushed()
{
  // Without a selected registration, the data is compared without registration. The selection
  // predicate admits only registration nodes, so the cast does not turn a selection into that.
  auto* reg = m_spSelectedRegNode.IsNotNull()
    ? dynamic_cast<mitk::MAPRegistrationWrapper*>(this->m_spSelectedRegNode->GetData())
    : nullptr;

  mitk::DataNode::Pointer evalNode;

  try
  {
    evalNode = mitk::generateRegEvaluationNode(HelperNodeName, reg, this->m_spSelectedMovingNode, this->m_spSelectedTargetNode);
  }
  catch (const mitk::Exception& e)
  {
    QMessageBox::warning(m_Parent, "Cannot start evaluation", QString::fromStdString(e.GetDescription()));
    return;
  }

  //reinit view
  mitk::RenderingManager::GetInstance()->InitializeViews(m_spSelectedTargetNode->GetData()->GetTimeGeometry());

  this->RemoveEvalNode();

  this->m_selectedEvalNode = evalNode;
  this->m_selectedEvalNode->SetBoolProperty("helper object", true);
  this->GetDataStorage()->Add(this->m_selectedEvalNode);

  this->m_Controls->evalSettings->SetNode(this->m_selectedEvalNode);

  // Written unconditionally, as the new node starts at the origin. Not read from
  // m_SliceChangeListener: it takes over a change one event-loop turn later, so right after
  // InitializeViews() it can still hold the cursor from before.
  const auto* renderingManager = mitk::RenderingManager::GetInstance();
  m_currentSelectedPosition = renderingManager->GetGlobalPosition()->GetCursor();
  m_currentSelectedTimePoint = renderingManager->GetTimeNavigationController()->GetSelectedTimePoint();
  this->m_selectedEvalNode->SetProperty(mitk::nodeProp_RegEvalCurrentPosition, mitk::Point3dProperty::New(m_currentSelectedPosition));

  auto* renderWindowPart = this->GetRenderWindowPart();

  if (nullptr != renderWindowPart)
    renderWindowPart->RequestUpdate();

  this->m_activeEvaluation = true;
  this->CheckInputs();
  this->ConfigureControls();
}

void QmitkMatchPointRegistrationEvaluator::OnStopBtnPushed()
{
  this->m_activeEvaluation = false;

  this->RemoveEvalNode();

  this->m_Controls->evalSettings->SetNode(this->m_selectedEvalNode);

  this->CheckInputs();
  this->ConfigureControls();
  if (nullptr != this->GetRenderWindowPart())
  {
    this->GetRenderWindowPart()->RequestUpdate();
  }
}

void QmitkMatchPointRegistrationEvaluator::RemoveEvalNode()
{
  // Released before the removal, so that NodeRemoved() does not take the view's own removal for a
  // node removed by the user.
  const auto evalNode = this->m_selectedEvalNode;
  this->m_selectedEvalNode = nullptr;

  if (evalNode.IsNotNull() && this->GetDataStorage().IsNotNull())
  {
    this->GetDataStorage()->Remove(evalNode);
  }
}
