/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkSegmentationView.h"
#include "mitkPluginActivator.h"

// blueberry
#include <berryIWorkbenchPage.h>

// mitk
#include <mitkBaseApplication.h>
#include <mitkCameraController.h>
#include <mitkCoreServices.h>
#include <mitkINodeSelectionService.h>
#include <mitkLabelSetImage.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkMultiLabelIOHelper.h>
#include <mitkManualPlacementAnnotationRenderer.h>
#include <mitkNodePredicateSubGeometry.h>
#include <mitkNodePredicateProperty.h>
#include <mitkRenderWindowPartHelper.h>
#include <mitkSegTool2D.h>
#include <mitkStatusBar.h>
#include <mitkToolManagerProvider.h>
#include <mitkVtkResliceInterpolationProperty.h>
#include <mitkWorkbenchUtil.h>
#include <mitkIPreferences.h>
#include <mitkIPreferencesService.h>
#include <mitkMultiLabelPredicateHelper.h>

// Qmitk
#include <QmitkRenderWindow.h>
#include <QmitkStaticDynamicSegmentationDialog.h>
#include "QmitkNewSegmentationDialog.h"
#include <QmitkMultiLabelManager.h>
#include <QmitkIconTheme.h>

// us
#include <usModuleResource.h>
#include <usModuleResourceStream.h>

// Qt
#include <QMessageBox>
#include <QShortcut>
#include <QDir>

// vtk
#include <vtkQImageToImageSource.h>

#include <regex>

#include <mitkSegmentationPluginConfig.h>

#if MITK_HAS_PYTHON
  #include <mitkPythonSegmentationUI.h>
#endif

#include <ui_QmitkSegmentationViewControls.h>

namespace
{
  QList<QmitkRenderWindow*> Get2DWindows(const QList<QmitkRenderWindow*> allWindows)
  {
    QList<QmitkRenderWindow*> all2DWindows;
    for (auto* window : allWindows)
    {
      if (window->GetRenderer()->GetMapperID() == mitk::BaseRenderer::Standard2D)
      {
        all2DWindows.append(window);
      }
    }
    return all2DWindows;
  }

  QString BuildWorkingNodeHint(unsigned int hiddenCount)
  {
    QString hint = QStringLiteral(
      "<p>Select a segmentation that should be modified. Only segmentations with the same geometry "
      "and within the bounds of the reference image are shown.</p>");

    if (hiddenCount > 0)
    {
      hint += QStringLiteral("<p style=\"color:%1;\">%2 segmentation%3 hidden: geometry does not match the selected image.</p>")
        .arg(QmitkIconTheme::GetAccentColor())
        .arg(hiddenCount)
        .arg(hiddenCount == 1 ? QString() : QStringLiteral("s"));
    }

    return hint;
  }
}

const std::string QmitkSegmentationView::VIEW_ID = "org.mitk.views.segmentation";

QmitkSegmentationView::QmitkSegmentationView()
  : m_Parent(nullptr)
  , m_RenderWindowPart(nullptr)
  , m_ToolManager(nullptr)
  , m_ReferenceNode(nullptr)
  , m_WorkingNode(nullptr)
  , m_DrawOutline(true)
  , m_SelectionMode(false)
  , m_MouseCursorSet(false)
  , m_DefaultLabelNaming(true)
  , m_SelectionChangeIsAlreadyBeingHandled(false)
  , m_GeometryViolationOverlay(nullptr)
  , m_VisibleSegViolationOverlay(nullptr)
{
#if MITK_HAS_PYTHON
  mitk::PythonSegmentationUI::EnforceLinkage();
#endif

  m_SegmentationPredicate = mitk::GetMultiLabelSegmentationPredicate();

  m_ReferencePredicate = mitk::GetSegmentationReferenceImagePredicate();
  m_LabelSuggestionHelper = mitk::LabelSuggestionHelper::New();
}

QmitkSegmentationView::~QmitkSegmentationView()
{
  if (nullptr != m_Controls)
  {
    // Before deactivating the tools: the widgets may be gone already.
    m_ToolManager->ActiveToolChanged -=
      mitk::MessageDelegate<Self>(this, &Self::ShowActiveToolTab);

    // deactivate all tools
    m_ToolManager->ActivateTool(-1);

    // removing all observers from working data
    for (NodeTagMapType::iterator dataIter = m_WorkingDataObserverTags.begin(); dataIter != m_WorkingDataObserverTags.end(); ++dataIter)
    {
      (*dataIter).first->GetProperty("visible")->RemoveObserver((*dataIter).second);
    }
    m_WorkingDataObserverTags.clear();

    this->RemoveObserversFromWorkingImage();

    // removing all observers from reference data
    for (NodeTagMapType::iterator dataIter = m_ReferenceDataObserverTags.begin(); dataIter != m_ReferenceDataObserverTags.end(); ++dataIter)
    {
      (*dataIter).first->GetProperty("visible")->RemoveObserver((*dataIter).second);
    }
    m_ReferenceDataObserverTags.clear();

    auto nodeSelectionService = mitk::CoreServices::GetNodeSelectionService();
    nodeSelectionService->RemoveListener(VIEW_ID + "/referenceNode", m_Controls->referenceNodeSelector);
    nodeSelectionService->RemoveListener(VIEW_ID + "/workingNode", m_Controls->workingNodeSelector);

    mitk::RenderingManager::GetInstance()->RemoveObserver(m_RenderingManagerObserverTag);

    ctkPluginContext* context = mitk::PluginActivator::getContext();
    ctkServiceReference ppmRef = context->getServiceReference<mitk::PlanePositionManagerService>();
    mitk::PlanePositionManagerService* service = context->getService<mitk::PlanePositionManagerService>(ppmRef);
    service->RemoveAllPlanePositions();
    context->ungetService(ppmRef);

    m_ToolManager->SetReferenceData(nullptr);
    m_ToolManager->SetWorkingData(nullptr);

    // Released by the view that initialized them, as the provider would keep
    // them until static destruction, when the services they use are gone.
    m_ToolManager->ReleaseTools();
  }

  m_ToolManager->ActiveToolChanged -=
    mitk::MessageDelegate<Self>(this, &Self::OnActiveToolChanged);
  m_ToolManager->ActiveWorkingLabelChanged -=
    mitk::MessageDelegate<Self>(this, &Self::OnActiveWorkingLabelSelectionChanged);

}

/**********************************************************************/
/* private Q_SLOTS                                                    */
/**********************************************************************/
void QmitkSegmentationView::OnReferenceSelectionChanged(QList<mitk::DataNode::Pointer>)
{
  this->OnAnySelectionChanged();
}

void QmitkSegmentationView::OnSegmentationSelectionChanged(QList<mitk::DataNode::Pointer>)
{
  this->OnAnySelectionChanged();
}

void QmitkSegmentationView::OnAnySelectionChanged()
{
  // When only a segmentation has been selected and the method is then called by a reference image selection,
  // the already selected segmentation may not match the geometry predicate of the new reference image anymore.
  // This will trigger a recursive call of this method further below. While it would be resolved gracefully, we
  // can spare the extra call with an early-out. The original call of this method will handle the segmentation
  // selection change afterwards anyway.

  if (m_SelectionChangeIsAlreadyBeingHandled)
    return;

  auto selectedReferenceNode = m_Controls->referenceNodeSelector->GetSelectedNode();
  bool referenceNodeChanged = false;

  m_ToolManager->ActivateTool(-1);

  if (m_ReferenceNode != selectedReferenceNode)
  {
    referenceNodeChanged = true;

    // Remove visibility observer for the current reference node
    if (m_ReferenceDataObserverTags.find(m_ReferenceNode) != m_ReferenceDataObserverTags.end())
    {
      m_ReferenceNode->GetProperty("visible")->RemoveObserver(m_ReferenceDataObserverTags[m_ReferenceNode]);
      m_ReferenceDataObserverTags.erase(m_ReferenceNode);
    }

    // Set new reference node
    m_ReferenceNode = selectedReferenceNode;
    m_ToolManager->SetReferenceData(m_ReferenceNode);

    // Prepare for a potential recursive call when changing node predicates of the working node selector
    m_SelectionChangeIsAlreadyBeingHandled = true;

    if (m_ReferenceNode.IsNull())
    {
      // Without a reference image, allow all segmentations to be selected
      m_Controls->workingNodeSelector->SetNodePredicate(m_SegmentationPredicate);
      m_SelectionChangeIsAlreadyBeingHandled = false;
    }
    else
    {
      // With a reference image, only allow segmentations that fit the geometry of the reference image to be selected.
      m_Controls->workingNodeSelector->SetNodePredicate(mitk::GetMultiLabelSegmentationPredicate(m_ReferenceNode->GetData()->GetGeometry()));

      m_SelectionChangeIsAlreadyBeingHandled = false;

      this->ApplySelectionModeOnReferenceNode();

      // Add visibility observer for the new reference node
      auto command = itk::SimpleMemberCommand<Self>::New();
      command->SetCallbackFunction(this, &Self::ValidateSelectionInput);

      m_ReferenceDataObserverTags[m_ReferenceNode] =
        m_ReferenceNode->GetProperty("visible")->AddObserver(itk::ModifiedEvent(), command);
    }

    const mitk::BaseGeometry* refGeometry = m_ReferenceNode.IsNull()
      ? nullptr
      : m_ReferenceNode->GetData()->GetGeometry();
    const auto hiddenSegmentations =
      mitk::GetGeometryMismatchedSegmentationCount(this->GetDataStorage(), refGeometry);
    m_Controls->workingNodeSelector->SetPopUpHint(BuildWorkingNodeHint(hiddenSegmentations));
  }

  auto selectedWorkingNode = m_Controls->workingNodeSelector->GetSelectedNode();
  bool workingNodeChanged = false;

  if (m_WorkingNode != selectedWorkingNode)
  {
    workingNodeChanged = true;

    m_WorkingNodeObserver.Reset();
    this->RemoveObserversFromWorkingImage();

    // Remove visibility observer for the current working node
    if (m_WorkingDataObserverTags.find(m_WorkingNode) != m_WorkingDataObserverTags.end())
    {
      m_WorkingNode->GetProperty("visible")->RemoveObserver(m_WorkingDataObserverTags[m_WorkingNode]);
      m_WorkingDataObserverTags.erase(m_WorkingNode);
    }

    // Set new working node
    m_WorkingNode = selectedWorkingNode;
    m_ToolManager->SetWorkingData(m_WorkingNode);

    if (m_WorkingNode.IsNotNull())
    {
      this->ApplySelectionModeOnWorkingNode();

      // Add visibility observer for the new segmentation node
      auto command = itk::SimpleMemberCommand<Self>::New();
      command->SetCallbackFunction(this, &Self::ValidateSelectionInput);

      m_WorkingDataObserverTags[m_WorkingNode] =
        m_WorkingNode->GetProperty("visible")->AddObserver(itk::ModifiedEvent(), command);

      this->AddObserversToWorkingImage();
      m_WorkingNodeObserver.Reset(m_WorkingNode, itk::ModifiedEvent(), [this](const itk::EventObject&)
        {
          this->OnWorkingNodeModified();
        });
    }
  }

  // Initialize the views if any selection changed but only if both reference node and working node are set
  if ((referenceNodeChanged || workingNodeChanged) && (m_ReferenceNode.IsNotNull() && m_WorkingNode.IsNotNull()))
  {
    if (nullptr != m_RenderWindowPart)
    {
      const auto* geometry = m_ReferenceNode->GetData()->GetTimeGeometry();

      // Zoom and pan stay as long as the reference image lies inside what the views show.
      // Kept for an image that does not, they would show it cropped or off center.
      const bool resetCamera = !mitk::RenderWindowPartHelper::IsGeometryInsideRenderWindowPart(m_RenderWindowPart, geometry);

      m_RenderWindowPart->InitializeViews(geometry, resetCamera);
    }
  }

  this->UpdateGUI();
}

void QmitkSegmentationView::OnLabelAdded(mitk::MultiLabelSegmentation::LabelValueType)
{
  this->UpdateControlsOnLabelChanges();
}

void QmitkSegmentationView::OnLabelRemoved(mitk::MultiLabelSegmentation::LabelValueType)
{
  this->UpdateControlsOnLabelChanges();
}

void QmitkSegmentationView::OnGroupAdded(mitk::MultiLabelSegmentation::GroupIndexType)
{
  this->UpdateControlsOnLabelChanges();
}

void QmitkSegmentationView::OnGroupRemoved(mitk::MultiLabelSegmentation::GroupIndexType)
{
  this->UpdateControlsOnLabelChanges();
}

mitk::MultiLabelSegmentation* QmitkSegmentationView::GetWorkingImage()
{
  if (m_WorkingNode.IsNull())
    return nullptr;

  return dynamic_cast<mitk::MultiLabelSegmentation*>(m_WorkingNode->GetData());
}

void QmitkSegmentationView::AddObserversToWorkingImage()
{
  auto* workingImage = this->GetWorkingImage();
  m_ObservedSegmentation = workingImage;

  if (workingImage != nullptr)
  {
    auto& widget = *this;
    m_LabelAddedObserver.Reset(workingImage, mitk::LabelAddedEvent(), [&widget](const itk::EventObject& event)
      {
        auto labelEvent = dynamic_cast<const mitk::AnyLabelEvent*>(&event);
        widget.OnLabelAdded(labelEvent->GetLabelValue());
      });
    m_LabelRemovedObserver.Reset(workingImage, mitk::LabelRemovedEvent(), [&widget](const itk::EventObject& event)
      {
        auto labelEvent = dynamic_cast<const mitk::AnyLabelEvent*>(&event);
        widget.OnLabelRemoved(labelEvent->GetLabelValue());
      });

    m_GroupAddedObserver.Reset(workingImage, mitk::GroupAddedEvent(), [&widget](const itk::EventObject& event)
      {
        auto groupEvent = dynamic_cast<const mitk::AnyGroupEvent*>(&event);
        widget.OnGroupAdded(groupEvent->GetGroupID());
      });
    m_GroupRemovedObserver.Reset(workingImage, mitk::GroupRemovedEvent(), [&widget](const itk::EventObject& event)
      {
        auto groupEvent = dynamic_cast<const mitk::AnyGroupEvent*>(&event);
        widget.OnGroupRemoved(groupEvent->GetGroupID());
      });
  }
}

void QmitkSegmentationView::RemoveObserversFromWorkingImage()
{
  m_LabelAddedObserver.Reset();
  m_LabelRemovedObserver.Reset();
  m_GroupAddedObserver.Reset();
  m_GroupRemovedObserver.Reset();

  m_ObservedSegmentation = nullptr;
}

void QmitkSegmentationView::OnWorkingNodeModified()
{
  // Property changes fire the same event; only a data replacement matters here.
  if (this->GetWorkingImage() == m_ObservedSegmentation.GetPointer())
    return;

  this->RemoveObserversFromWorkingImage();
  this->AddObserversToWorkingImage();
  this->UpdateGUI();
}

void QmitkSegmentationView::OnVisibilityShortcutActivated()
{
  if (m_WorkingNode.IsNull())
  {
    return;
  }

  bool isVisible = false;
  m_WorkingNode->GetBoolProperty("visible", isVisible);
  m_WorkingNode->SetVisibility(!isVisible);

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkSegmentationView::OnLabelToggleShortcutActivated()
{
  if (m_WorkingNode.IsNull())
  {
    return;
  }

  auto workingImage = dynamic_cast<mitk::MultiLabelSegmentation*>(m_WorkingNode->GetData());
  if (nullptr == workingImage)
  {
    return;
  }

  const auto* activeLabel = workingImage->GetActiveLabel();
  if (nullptr == activeLabel)
  {
    return;
  }

  this->WaitCursorOn();
  auto labels = workingImage->GetLabelValuesByGroup(workingImage->GetActiveLayer());
  auto it = std::find(labels.begin(), labels.end(), activeLabel->GetValue());

  if (it != labels.end())
    ++it;

  if (it == labels.end())
  {
    it = labels.begin();
  }

  workingImage->SetActiveLabel(*it);
  m_Controls->multiLabelWidget->SetSelectedLabel(*it);
  this->WaitCursorOff();

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkSegmentationView::OnNewSegmentation()
{
  m_ToolManager->ActivateTool(-1);

  if (m_ReferenceNode.IsNull())
  {
    MITK_ERROR << "'Create new segmentation' button should never be clickable unless a reference image is selected.";
    return;
  }

  mitk::Image::ConstPointer referenceImage = dynamic_cast<mitk::Image*>(m_ReferenceNode->GetData());
  if (referenceImage.IsNull())
  {
    QMessageBox::information(
      m_Parent->window(), "New segmentation", "Please load and select an image before starting some action.");
    return;
  }

  if (referenceImage->GetDimension() <= 1)
  {
    QMessageBox::information(
      m_Parent->window(), "New segmentation", "Segmentation is not supported for 1-dimensional images.");
    return;
  }

  auto segTemplateImage = referenceImage;
  if (referenceImage->GetDimension() > 3)
  {
    QmitkStaticDynamicSegmentationDialog dialog(m_Parent->window());
    dialog.SetReferenceImage(referenceImage.GetPointer());
    dialog.exec();
    segTemplateImage = dialog.GetSegmentationTemplate();
  }

  mitk::DataNode::Pointer newSegmentationNode;
  try
  {
    this->WaitCursorOn();
    newSegmentationNode = mitk::LabelSetImageHelper::CreateNewSegmentationNode(m_ReferenceNode, segTemplateImage, "", this->GetDataStorage());
    this->WaitCursorOff();
  }
  catch (mitk::Exception& e)
  {
    this->WaitCursorOff();
    MITK_ERROR << "Exception caught: " << e.GetDescription();
    QMessageBox::warning(m_Parent->window(), "New segmentation", "Could not create a new segmentation.");
    return;
  }

  auto newLabelSetImage = dynamic_cast<mitk::MultiLabelSegmentation*>(newSegmentationNode->GetData());
  if (nullptr == newLabelSetImage)
  {
    // something went wrong
    return;
  }

  const auto labelSetPreset = m_LabelSetPresetPreference.toStdString();

  if (labelSetPreset.empty() || !mitk::MultiLabelIOHelper::LoadMultiLabelSegmentationPreset(labelSetPreset, newLabelSetImage))
  {
    auto newLabel = mitk::LabelSetImageHelper::CreateNewLabel(newLabelSetImage);

    auto suggestionPref = mitk::LabelSuggestionHelper::GetSuggestionPreferences();
    if (!m_DefaultLabelNaming || suggestionPref.enforceSuggestions)
    {
      auto success = QmitkNewSegmentationDialog::DoRenameLabel(newLabel, newLabelSetImage, m_Parent->window(), QmitkNewSegmentationDialog::Mode::NewLabel);
      if (!success && suggestionPref.enforceSuggestions && !m_LabelSuggestionHelper->IsNewInstanceAllowed(newLabelSetImage, newLabel->GetName()))
        return; //we have to enforce label suggestions but no valid label name is selected -> cancel segmentation creation.
    }

    newLabelSetImage->AddLabel(newLabel, newLabelSetImage->GetActiveLayer());
    newLabelSetImage->SetActiveLabel(newLabel->GetValue());
  }

  if (!this->GetDataStorage()->Exists(newSegmentationNode))
  {
    this->GetDataStorage()->Add(newSegmentationNode, m_ReferenceNode);
  }

  if (m_ToolManager->GetWorkingData(0))
  {
    m_ToolManager->GetWorkingData(0)->SetSelected(false);
  }

  newSegmentationNode->SetSelected(true);
  m_Controls->workingNodeSelector->SetCurrentSelectedNode(newSegmentationNode);
}

void QmitkSegmentationView::OnManualTool2DSelected(int id)
{
  mitk::StatusBar::GetInstance()->DisplayText("");

  if (id >= 0)
  {
    std::string text = "Active Tool: \"";
    text += m_ToolManager->GetToolById(id)->GetName();
    text += "\"";
    mitk::StatusBar::GetInstance()->DisplayText(text.c_str());
  }
}

void QmitkSegmentationView::OnShowMarkerNodes(bool state)
{
  mitk::SegTool2D::Pointer manualSegmentationTool;

  unsigned int numberOfExistingTools = m_ToolManager->GetTools().size();

  for (unsigned int i = 0; i < numberOfExistingTools; i++)
  {
    manualSegmentationTool = dynamic_cast<mitk::SegTool2D*>(m_ToolManager->GetToolById(i));
    if (nullptr == manualSegmentationTool)
    {
      continue;
    }

    manualSegmentationTool->SetShowMarkerNodes(state);
  }
}

void QmitkSegmentationView::OnCurrentLabelSelectionChanged(QmitkMultiLabelManager::LabelValueVectorType labels)
{
  auto segmentation = this->GetCurrentSegmentation();

  const auto labelValue = labels.front();
  if (nullptr == segmentation->GetActiveLabel() || labelValue != segmentation->GetActiveLabel()->GetValue())
  {
    segmentation->SetActiveLabel(labelValue);
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
  m_Controls->slicesInterpolator->SetActiveLabelValue(labelValue);

  // The tool manager only reports changes of its copy of the active label: one
  // left behind by a click here would swallow a later request for its label.
  m_ToolManager->SetActiveWorkingLabel(labelValue);
}

void QmitkSegmentationView::OnGoToLabel(mitk::MultiLabelSegmentation::LabelValueType /*label*/, const mitk::Point3D& pos)
{
  if (m_RenderWindowPart)
  {
    try
    {
      m_RenderWindowPart->SetSelectedPosition(pos, mitk::SelectedPositionScope::ActiveWindow);
    }
    catch (const mitk::NoRenderWindowException& e)
    {
      MITK_WARN << "Cannot go to the label: " << e.GetDescription();
    }
  }
}

void QmitkSegmentationView::OnLabelRenameRequested(mitk::Label* label, bool rename, bool& canceled) const
{
  auto segmentation = this->GetCurrentSegmentation();

  if (rename)
  {
    canceled = !QmitkNewSegmentationDialog::DoRenameLabel(label, segmentation, this->m_Parent->window(), QmitkNewSegmentationDialog::Mode::RenameLabel);
    return;
  }

  canceled = !QmitkNewSegmentationDialog::DoRenameLabel(label, segmentation, this->m_Parent->window(), QmitkNewSegmentationDialog::Mode::NewLabel);
}

mitk::MultiLabelSegmentation* QmitkSegmentationView::GetCurrentSegmentation() const
{
  auto workingNode = m_Controls->workingNodeSelector->GetSelectedNode();
  if (workingNode.IsNull()) mitkThrow() << "Segmentation view is in an invalid state. Working node is null, but a label selection change has been triggered.";

  auto segmentation = dynamic_cast<mitk::MultiLabelSegmentation*>(workingNode->GetData());
  if (nullptr == segmentation) mitkThrow() << "Segmentation view is in an invalid state. Working node contains no segmentation, but a label selection change has been triggered.";

  return segmentation;
}

/**********************************************************************/
/* private                                                            */
/**********************************************************************/
void QmitkSegmentationView::CreateQtPartControl(QWidget* parent)
{
   m_Parent = parent;

   m_Controls = std::make_unique<Ui::QmitkSegmentationViewControls>();
   m_Controls->setupUi(parent);

   // setup overlay widget to show a warning message with a button
   m_GeometryViolationOverlay = new QmitkButtonOverlayWidget(m_Controls->tabWidgetSegmentationTools);
   m_GeometryViolationOverlay->setVisible(false);
   m_GeometryViolationOverlay->SetOverlayText(QStringLiteral(
     "<p style=\"color:red; text-align:center\">"
       "The views are not aligned to the segmentation slices.<br>"
       "Align the views to use the segmentation tools."
     "</p>"));
   m_GeometryViolationOverlay->SetButtonText(" Align views");
   m_GeometryViolationOverlay->setOpacity(200);
   m_GeometryViolationOverlay->SetButtonIcon(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/reset.svg")));

   m_VisibleSegViolationOverlay = new QmitkButtonOverlayWidget(m_Controls->tabWidgetSegmentationTools);
   m_VisibleSegViolationOverlay->setVisible(false);
   m_VisibleSegViolationOverlay->SetOverlayText(QStringLiteral(
     "<p style=\"color:red; text-align:center\">"
       "The selected segmentation is currently invisible.<br>"
       "Make it visible to use the segmentation tools."
     "</p>"));
   m_VisibleSegViolationOverlay->SetButtonText(" Show segmentation");
   m_VisibleSegViolationOverlay->setOpacity(200);
   m_VisibleSegViolationOverlay->SetButtonIcon(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/visible.svg")));

   // *------------------------
   // * SHORTCUTS
   // *------------------------
   QShortcut* visibilityShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key::Key_H), parent);
   connect(visibilityShortcut, &QShortcut::activated, this, &Self::OnVisibilityShortcutActivated);
   QShortcut* labelToggleShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key::Key_L, Qt::CTRL | Qt::Key::Key_N), parent);
   connect(labelToggleShortcut, &QShortcut::activated, this, &Self::OnLabelToggleShortcutActivated);

   // *------------------------
   // * DATA SELECTION WIDGETS
   // *------------------------
   m_Controls->referenceNodeSelector->SetDataStorage(GetDataStorage());
   m_Controls->referenceNodeSelector->SetNodePredicate(m_ReferencePredicate);
   m_Controls->referenceNodeSelector->SetInvalidInfo("Select an image");
   m_Controls->referenceNodeSelector->SetPopUpTitel("Select an image");
   m_Controls->referenceNodeSelector->SetPopUpHint("Select an image that should be used to define the geometry and bounds of the segmentation.");

   m_Controls->workingNodeSelector->SetDataStorage(GetDataStorage());
   m_Controls->workingNodeSelector->SetNodePredicate(m_SegmentationPredicate);
   m_Controls->workingNodeSelector->SetInvalidInfo("Select a segmentation");
   m_Controls->workingNodeSelector->SetPopUpTitel("Select a segmentation");
   m_Controls->workingNodeSelector->SetPopUpHint(BuildWorkingNodeHint(0));

   connect(m_Controls->referenceNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged,
           this, &Self::OnReferenceSelectionChanged);
   connect(m_Controls->workingNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged,
           this, &Self::OnSegmentationSelectionChanged);

   auto nodeSelectionService = mitk::CoreServices::GetNodeSelectionService();
   nodeSelectionService->AddListener(VIEW_ID + "/referenceNode", m_Controls->referenceNodeSelector);
   nodeSelectionService->AddListener(VIEW_ID + "/workingNode", m_Controls->workingNodeSelector);

   // *------------------------
   // * TOOLMANAGER
   // *------------------------
   m_ToolManager = mitk::ToolManagerProvider::GetInstance()->GetToolManager();
   m_ToolManager->SetDataStorage(*(this->GetDataStorage()));
   m_ToolManager->InitializeTools();

   QString segTools2D = tr("Add Subtract Lasso Fill Erase Close Paint Wipe 'Region Growing' 'Live Wire' Selection");
   QString segTools3D = tr("nnInteractive VoxTell TotalSegmentator Threshold 'UL Threshold' Otsu 'Region Growing 3D' Picking GrowCut Selection");

   std::regex extSegTool2DRegEx("SegTool2D$");
   std::regex extSegTool3DRegEx("SegTool3D$");

   auto tools = m_ToolManager->GetTools();
   for (const auto &tool : tools)
   {
     if (std::regex_search(tool->GetNameOfClass(), extSegTool2DRegEx))
     {
       segTools2D.append(QString(" '%1'").arg(tool->GetName()));
     }
     else if (std::regex_search(tool->GetNameOfClass(), extSegTool3DRegEx))
     {
       segTools3D.append(QString(" '%1'").arg(tool->GetName()));
     }
   }

   // Forward the label inspector so tool GUIs can interact with the host's label-management widget.
   auto* multiLabelInspector = m_Controls->multiLabelWidget->GetMultiLabelInspector();

   // setup 2D tools
   m_Controls->toolSelectionBox2D->SetToolManager(*m_ToolManager);
   m_Controls->toolSelectionBox2D->SetGenerateAccelerators(false); // TODO: Doesn't work for buttons with same initial letter and blocks shortcuts for tools.
   m_Controls->toolSelectionBox2D->SetToolGUIArea(m_Controls->toolGUIArea2D);
   m_Controls->toolSelectionBox2D->SetDisplayedToolGroups(segTools2D.toStdString());
   m_Controls->toolSelectionBox2D->SetMultiLabelInspector(multiLabelInspector);
   connect(m_Controls->toolSelectionBox2D, &QmitkToolSelectionBox::ToolSelected,
           this, &Self::OnManualTool2DSelected);

   // setup 3D Tools
   m_Controls->toolSelectionBox3D->SetToolManager(*m_ToolManager);
   m_Controls->toolSelectionBox3D->SetGenerateAccelerators(false); // TODO: Doesn't work for buttons with same initial letter and blocks shortcuts for tools.
   m_Controls->toolSelectionBox3D->SetToolGUIArea(m_Controls->toolGUIArea3D);
   m_Controls->toolSelectionBox3D->SetDisplayedToolGroups(segTools3D.toStdString());
   m_Controls->toolSelectionBox3D->SetMultiLabelInspector(multiLabelInspector);

   m_ToolManager->ActiveToolChanged +=
     mitk::MessageDelegate<Self>(this, &Self::ShowActiveToolTab);

   m_Controls->slicesInterpolator->SetDataStorage(this->GetDataStorage());

   this->UpdateLabelSuggestions();
   m_Controls->multiLabelWidget->SetLabelSuggestionHelper(m_LabelSuggestionHelper);

   // create general signal / slot connections
   connect(m_Controls->newSegmentationButton, &QToolButton::clicked, this, &Self::OnNewSegmentation);
   connect(m_Controls->createInitialSegmentationBtn, &QPushButton::clicked, this, &Self::OnNewSegmentation);

   connect(m_Controls->slicesInterpolator, &QmitkSlicesInterpolator::SignalShowMarkerNodes, this, &Self::OnShowMarkerNodes);

   connect(m_Controls->multiLabelWidget, &QmitkMultiLabelManager::CurrentSelectionChanged, this, &Self::OnCurrentLabelSelectionChanged);
   connect(m_Controls->multiLabelWidget, &QmitkMultiLabelManager::GoToLabel, this, &Self::OnGoToLabel);
   connect(m_Controls->multiLabelWidget, &QmitkMultiLabelManager::LabelRenameRequested, this, &Self::OnLabelRenameRequested);

   connect(m_GeometryViolationOverlay, &QmitkButtonOverlayWidget::Clicked, this, [this]()
     {
     auto node = this->m_Controls->workingNodeSelector->GetSelectedNode();
     if (node.IsNull())
       return;
     auto seg = node->GetData();
     if (nullptr == seg)
       return;

     mitk::RenderingManager::GetInstance()->InitializeViews(seg->GetTimeGeometry());
     this->ValidateSelectionInput();
     });

   connect(m_VisibleSegViolationOverlay, &QmitkButtonOverlayWidget::Clicked, this, [this]()
     {
       auto node = this->m_Controls->workingNodeSelector->GetSelectedNode();
       if (node.IsNull())
         return;
       node->SetVisibility(true);
       mitk::RenderingManager::GetInstance()->RequestUpdateAll();
       this->ValidateSelectionInput();
     });

   auto command = itk::SimpleMemberCommand<Self>::New();
   command->SetCallbackFunction(this, &Self::ValidateSelectionInput);
   m_RenderingManagerObserverTag =
     mitk::RenderingManager::GetInstance()->AddObserver(mitk::RenderingManagerViewsInitializedEvent(), command);

   // Put m_Parent into a known-enabled state. When the view is restored from a
   // perspective before the render window editor opens (e.g., CLI startup with
   // a data argument), GetRenderWindowPart() returns null; the coordinator will
   // call RenderWindowPartActivated once the editor becomes visible.
   auto* renderWindowPart = this->GetRenderWindowPart();
   if (nullptr != renderWindowPart)
   {
     this->RenderWindowPartActivated(renderWindowPart);
   }
   else if (nullptr != m_Parent)
   {
     m_Parent->setEnabled(true);
   }

   // Make sure the GUI notices if appropriate data is already present on creation.
   // Should be done last, if everything else is configured because it triggers the autoselection of data.
   m_Controls->referenceNodeSelector->SetAutoSelectNewNodes(true);
   m_Controls->workingNodeSelector->SetAutoSelectNewNodes(true);

   m_Controls->splitter->setObjectName("QmitkSegmentationViewSplitter");
   m_Controls->splitter->setHandleWidth(2);

   // Apply command-line argument as a session-only override so all preference
   // consumers transparently see the value without manual bypass logic.
   auto labelSetPreset = mitk::BaseApplication::instance().config().getString(
     mitk::BaseApplication::ARG_SEGMENTATION_LABELSET_PRESET.toStdString(), "");

   if (!labelSetPreset.empty())
   {
     auto* prefs = this->GetPreferences();
     prefs->Override("label set preset", labelSetPreset);
   }

   this->UpdateGUI();
}

void QmitkSegmentationView::OnActiveToolChanged()
{
  if (nullptr == m_RenderWindowPart)
  {
    return;
  }

  mitk::TimeGeometry* interactionReferenceGeometry = nullptr;
  auto activeTool = m_ToolManager->GetActiveTool();
  if (nullptr != activeTool && m_ReferenceNode.IsNotNull())
  {
    mitk::Image::ConstPointer referenceImage = dynamic_cast<mitk::Image *>(m_ReferenceNode->GetData());
    if (referenceImage.IsNotNull())
    {
      // tool activated, reference image available: set reference geometry
      interactionReferenceGeometry = m_ReferenceNode->GetData()->GetTimeGeometry();
    }
  }

  // set the interaction reference geometry for the render window part (might be nullptr)
  m_RenderWindowPart->SetInteractionReferenceGeometry(interactionReferenceGeometry);
}

void QmitkSegmentationView::ShowActiveToolTab()
{
  const auto id = m_ToolManager->GetActiveToolID();
  const bool is2D = m_Controls->toolSelectionBox2D->HasTool(id);
  const bool is3D = m_Controls->toolSelectionBox3D->HasTool(id);
  const bool isCurrent2D = m_Controls->tabWidgetSegmentationTools->currentWidget() == m_Controls->tab2DTools;

  // A tool of both tabs, like Selection, stays where the user activated it.
  if (isCurrent2D ? is2D : is3D)
    return;

  if (is2D)
  {
    m_Controls->tabWidgetSegmentationTools->setCurrentWidget(m_Controls->tab2DTools);
  }
  else if (is3D)
  {
    m_Controls->tabWidgetSegmentationTools->setCurrentWidget(m_Controls->tab3DTools);
  }
}

void QmitkSegmentationView::OnActiveWorkingLabelSelectionChanged()
{
  auto segmentation = this->GetCurrentSegmentation();

  if (nullptr == segmentation || nullptr == m_ToolManager)
  {
    return;
  }

  auto tmLabel = m_ToolManager->GetActiveWorkingLabel();
  m_Controls->multiLabelWidget->SetSelectedLabel(tmLabel);
}

void QmitkSegmentationView::RenderWindowPartActivated(mitk::IRenderWindowPart* renderWindowPart)
{
  if (m_RenderWindowPart != renderWindowPart)
  {
    m_RenderWindowPart = renderWindowPart;
  }

  if (nullptr != m_Parent)
  {
    m_Parent->setEnabled(true);
  }

  if (nullptr == m_Controls)
  {
    return;
  }

  // Re-enables the tool boxes that RenderWindowPartDeactivated() disabled.
  this->UpdateControlsOnLabelChanges();

  if (nullptr != m_RenderWindowPart)
  {
    auto all2DWindows = Get2DWindows(m_RenderWindowPart->GetQmitkRenderWindows().values());
    m_Controls->slicesInterpolator->Initialize(m_ToolManager, all2DWindows);

    if (!m_RenderWindowPart->HasCoupledRenderWindows())
    {
      // react if the active tool changed, only if a render window part with decoupled render windows is used
      m_ToolManager->ActiveToolChanged +=
        mitk::MessageDelegate<Self>(this, &Self::OnActiveToolChanged);
    }
    m_ToolManager->ActiveWorkingLabelChanged +=
      mitk::MessageDelegate<Self>(this, &Self::OnActiveWorkingLabelSelectionChanged);

    // Without a render window part, the inspector and the interpolator did not
    // follow the active label, which the REST API sets on the segmentation then.
    // Selecting it in the inspector updates the interpolator, too.
    const auto workingNode = m_Controls->workingNodeSelector->GetSelectedNode();
    const auto* segmentation = workingNode.IsNotNull()
      ? dynamic_cast<const mitk::MultiLabelSegmentation*>(workingNode->GetData())
      : nullptr;

    if (nullptr != segmentation && nullptr != segmentation->GetActiveLabel())
      m_Controls->multiLabelWidget->SetSelectedLabel(segmentation->GetActiveLabel()->GetValue());
  }
}

void QmitkSegmentationView::RenderWindowPartDeactivated(mitk::IRenderWindowPart* /*renderWindowPart*/)
{
  m_RenderWindowPart = nullptr;
  if (nullptr != m_Parent)
  {
    m_Parent->setEnabled(false);
  }

  // Disabling the parent does not reach the tool boxes, as QWidget::setEnabled()
  // is not virtual. Disabled boxes deactivate the active tool.
  m_Controls->toolSelectionBox2D->setEnabled(false);
  m_Controls->toolSelectionBox3D->setEnabled(false);

  // remove message-connection to make sure no message is processed if no render window part is available
  m_ToolManager->ActiveToolChanged -=
    mitk::MessageDelegate<Self>(this, &Self::OnActiveToolChanged);
  m_ToolManager->ActiveWorkingLabelChanged -=
    mitk::MessageDelegate<Self>(this, &Self::OnActiveWorkingLabelSelectionChanged);

  m_Controls->slicesInterpolator->Uninitialize();
}

void QmitkSegmentationView::RenderWindowPartInputChanged(mitk::IRenderWindowPart* /*renderWindowPart*/)
{
  if (nullptr == m_RenderWindowPart)
  {
    return;
  }

  m_Controls->slicesInterpolator->Uninitialize();
  auto all2DWindows = Get2DWindows(m_RenderWindowPart->GetQmitkRenderWindows().values());
  m_Controls->slicesInterpolator->Initialize(m_ToolManager, all2DWindows);
}

void QmitkSegmentationView::UpdateLabelSuggestions()
{
  auto suggestionPref = mitk::LabelSuggestionHelper::GetSuggestionPreferences();

  m_LabelSuggestionHelper->LoadStandardSuggestions(); // this does not only ensure suggestions to be loaded, but
  // also that the helper indicates modified, if any preference
  // is changed (e.g. the "enforce suggestions") and reflected
  // in the LabelManager widget that listens to the modify event.

  if (!suggestionPref.externalLabelSuggestionFile.empty())
  {
    m_LabelSuggestionHelper->ParseSuggestions(suggestionPref.externalLabelSuggestionFile, suggestionPref.replaceStandardSuggestions);
  }
}

void QmitkSegmentationView::OnPreferencesChanged(const mitk::IPreferences* prefs)
{
  m_DefaultLabelNaming = prefs->GetBool("default label naming", true);

  if (nullptr != m_Controls)
  {
    m_Controls->multiLabelWidget->SetDefaultLabelNaming(m_DefaultLabelNaming);

    bool compactView = prefs->GetBool("compact view", false);
    int numberOfColumns = compactView ? 6 : 4;

    m_Controls->toolSelectionBox2D->SetLayoutColumns(numberOfColumns);
    m_Controls->toolSelectionBox2D->SetShowNames(!compactView);

    m_Controls->toolSelectionBox3D->SetLayoutColumns(numberOfColumns);
    m_Controls->toolSelectionBox3D->SetShowNames(!compactView);
  }

  m_DrawOutline = prefs->GetBool("draw outline", true);
  m_SelectionMode = prefs->GetBool("selection mode", false);

  m_LabelSetPresetPreference = QString::fromStdString(prefs->Get("label set preset", ""));

  this->UpdateLabelSuggestions();

  this->ApplyDisplayOptions();
  this->ApplySelectionMode();
}

void QmitkSegmentationView::NodeAdded(const mitk::DataNode* node)
{
  if (m_SegmentationPredicate->CheckNode(node))
    this->ApplyDisplayOptions(const_cast<mitk::DataNode*>(node));

  this->ApplySelectionMode();
  this->UpdateGUI();
}

void QmitkSegmentationView::NodeRemoved(const mitk::DataNode* node)
{
  if (!m_SegmentationPredicate->CheckNode(node))
  {
    return;
  }

  // Remove all contour markers of the segmentation, but keep their plane positions in the
  // PlanePositionManagerService: markers address positions by list index, so removing one
  // would shift the positions of all later markers. Markers of different segmentations can
  // also share a position.
  mitk::DataStorage::SetOfObjects::ConstPointer allContourMarkers = this->GetDataStorage()->GetDerivations(
    node, mitk::NodePredicateProperty::New("isContourMarker", mitk::BoolProperty::New(true)));

  for (mitk::DataStorage::SetOfObjects::ConstIterator it = allContourMarkers->Begin(); it != allContourMarkers->End(); ++it)
  {
    this->GetDataStorage()->Remove(it->Value());
  }

  auto image = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());
  mitk::SurfaceInterpolationController::GetInstance()->RemoveInterpolationSession(image);

  this->UpdateGUI();
}

void QmitkSegmentationView::ApplyDisplayOptions()
{
  if (nullptr == m_Parent)
  {
    return;
  }

  if (nullptr == m_Controls)
  {
    return; // might happen on initialization (preferences loaded)
  }

  mitk::DataStorage::SetOfObjects::ConstPointer allImages = this->GetDataStorage()->GetSubset(m_SegmentationPredicate);
  for (mitk::DataStorage::SetOfObjects::const_iterator iter = allImages->begin(); iter != allImages->end(); ++iter)
  {
    this->ApplyDisplayOptions(*iter);
  }

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkSegmentationView::ApplyDisplayOptions(mitk::DataNode* node)
{
  if (nullptr == node)
  {
    return;
  }

  auto labelSetImage = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());
  if (nullptr == labelSetImage)
  {
    return;
  }

  // the outline property can be set in the segmentation preference page
  node->SetProperty("labelset.contour.active", mitk::BoolProperty::New(m_DrawOutline));

  // force render window update to show outline
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkSegmentationView::ApplySelectionMode()
{
  if (!m_SelectionMode)
    return;

  this->ApplySelectionModeOnReferenceNode();
  this->ApplySelectionModeOnWorkingNode();
}

void QmitkSegmentationView::ApplySelectionModeOnReferenceNode()
{
  this->ApplySelectionMode(m_ReferenceNode, m_ReferencePredicate);
}

void QmitkSegmentationView::ApplySelectionModeOnWorkingNode()
{
  this->ApplySelectionMode(m_WorkingNode, m_SegmentationPredicate);
}

void QmitkSegmentationView::ApplySelectionMode(mitk::DataNode* node, mitk::NodePredicateBase* predicate)
{
  if (!m_SelectionMode || node == nullptr || predicate == nullptr)
    return;

  auto nodes = this->GetDataStorage()->GetSubset(predicate);

  for (auto iter = nodes->begin(); iter != nodes->end(); ++iter)
    (*iter)->SetVisibility(*iter == node);
}

void QmitkSegmentationView::OnContourMarkerSelected(const mitk::DataNode* node)
{
  QmitkRenderWindow* selectedRenderWindow = nullptr;
  auto* renderWindowPart = this->GetRenderWindowPart(mitk::WorkbenchUtil::OPEN);
  auto* axialRenderWindow = renderWindowPart->GetQmitkRenderWindow("axial");
  auto* sagittalRenderWindow = renderWindowPart->GetQmitkRenderWindow("sagittal");
  auto* coronalRenderWindow = renderWindowPart->GetQmitkRenderWindow("coronal");
  auto* threeDRenderWindow = renderWindowPart->GetQmitkRenderWindow("3d");
  bool PlanarFigureInitializedWindow = false;

  // find initialized renderwindow
  if (node->GetBoolProperty("PlanarFigureInitializedWindow",
    PlanarFigureInitializedWindow, axialRenderWindow->GetRenderer()))
  {
    selectedRenderWindow = axialRenderWindow;
  }
  if (!selectedRenderWindow && node->GetBoolProperty(
    "PlanarFigureInitializedWindow", PlanarFigureInitializedWindow,
    sagittalRenderWindow->GetRenderer()))
  {
    selectedRenderWindow = sagittalRenderWindow;
  }
  if (!selectedRenderWindow && node->GetBoolProperty(
    "PlanarFigureInitializedWindow", PlanarFigureInitializedWindow,
    coronalRenderWindow->GetRenderer()))
  {
    selectedRenderWindow = coronalRenderWindow;
  }
  if (!selectedRenderWindow && node->GetBoolProperty(
    "PlanarFigureInitializedWindow", PlanarFigureInitializedWindow,
    threeDRenderWindow->GetRenderer()))
  {
    selectedRenderWindow = threeDRenderWindow;
  }

  // make node visible
  if (nullptr != selectedRenderWindow)
  {
    std::string nodeName = node->GetName();
    unsigned int t = nodeName.find_last_of(" ");
    unsigned int id = atof(nodeName.substr(t + 1).c_str()) - 1;

    ctkPluginContext* context = mitk::PluginActivator::getContext();
    ctkServiceReference ppmRef = context->getServiceReference<mitk::PlanePositionManagerService>();
    mitk::PlanePositionManagerService* service = context->getService<mitk::PlanePositionManagerService>(ppmRef);
    selectedRenderWindow->GetSliceNavigationController()->ExecuteOperation(service->GetPlanePosition(id));
    context->ungetService(ppmRef);

    selectedRenderWindow->GetRenderer()->GetCameraController()->Fit();
    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
  }
}

void QmitkSegmentationView::OnSelectionChanged(berry::IWorkbenchPart::Pointer /*part*/, const QList<mitk::DataNode::Pointer>& nodes)
{
  if (0 == nodes.size())
  {
    return;
  }

  std::string markerName = "Position";
  unsigned int numberOfNodes = nodes.size();
  std::string nodeName = nodes.at(0)->GetName();
  if ((numberOfNodes == 1) && (nodeName.find(markerName) == 0))
  {
    this->OnContourMarkerSelected(nodes.at(0));
    return;
  }
}

void QmitkSegmentationView::UpdateGUI()
{
  mitk::DataNode* referenceNode = m_ToolManager->GetReferenceData(0);
  const bool hasReferenceNode = referenceNode != nullptr;

  mitk::DataNode* workingNode = m_ToolManager->GetWorkingData(0);
  const bool hasWorkingNode = workingNode != nullptr;

  m_Controls->newSegmentationButton->setEnabled(hasReferenceNode);

  if (hasWorkingNode && hasReferenceNode)
  {
    int layer = -1;
    referenceNode->GetIntProperty("layer", layer);
    workingNode->SetIntProperty("layer", layer + 1);
  }

  this->ValidateSelectionInput();
}

void QmitkSegmentationView::UpdateControlsOnLabelChanges()
{
  auto referenceNode = m_Controls->referenceNodeSelector->GetSelectedNode();
  auto workingNode = m_Controls->workingNodeSelector->GetSelectedNode();

  auto labelSetImage = dynamic_cast<mitk::MultiLabelSegmentation*>(workingNode.IsNotNull() ? workingNode->GetData() : nullptr);
  unsigned int numberOfLabels = labelSetImage ? labelSetImage->GetTotalNumberOfLabels() : 0;

  // Enable the tool boxes only if we have both nodes and no visibility warnings.
  // Whether a tool needs existing labels is decided per tool via CanHandle().
  bool toolSelectionBoxesEnabled = referenceNode.IsNotNull() && workingNode.IsNotNull() && !m_VisibleSegViolationOverlay->isVisible() && !m_GeometryViolationOverlay->isVisible();

  m_Controls->toolSelectionBox2D->setEnabled(toolSelectionBoxesEnabled);
  m_Controls->toolSelectionBox3D->setEnabled(toolSelectionBoxesEnabled);
  m_Controls->slicesInterpolator->setEnabled(toolSelectionBoxesEnabled && numberOfLabels > 0);

  auto* activeTool = m_ToolManager->GetActiveTool();
  if (activeTool != nullptr)
  {
    const auto referenceDataNode = m_ToolManager->GetReferenceData(0);
    const auto workingDataNode = m_ToolManager->GetWorkingData(0);
    const mitk::BaseData* referenceData = referenceDataNode != nullptr ? referenceDataNode->GetData() : nullptr;
    const mitk::BaseData* workingData = workingDataNode != nullptr ? workingDataNode->GetData() : nullptr;

    if (!activeTool->CanHandle(referenceData, workingData))
      m_ToolManager->ActivateTool(-1);
  }

  m_Controls->toolSelectionBox2D->UpdateButtonsEnabledState();
  m_Controls->toolSelectionBox3D->UpdateButtonsEnabledState();
}

void QmitkSegmentationView::CheckForReferenceVisibilityWarnings() const
{
  auto referenceNode = m_Controls->referenceNodeSelector->GetSelectedNode();
  auto workingNode = m_Controls->workingNodeSelector->GetSelectedNode();

  if (referenceNode.IsNotNull() && nullptr != m_RenderWindowPart && m_RenderWindowPart->HasCoupledRenderWindows() && !referenceNode->IsVisible(nullptr))
  {
    m_Controls->visibilityRefWarningLabel->setText("<font color=\"#FFC107\">" + tr("Warning: The selected reference image is currently not visible!") + "</font>");
    m_Controls->visibilityRefWarningLabel->show();
  }
  else
  {
    m_Controls->visibilityRefWarningLabel->hide();
  }
}

std::string QmitkSegmentationView::GetToolsUnusableReason() const
{
  if (nullptr == m_Controls)
    return "The Segmentation view is not set up yet.";

  // A box registers as client of the tool manager while it is enabled by itself,
  // so that state is the gate. A disabled parent, like the lock of the view while
  // the agent works, leaves it open. The overlays only tell why it is closed.
  const auto isEnabledByItself = [](const QWidget* widget) { return !widget->testAttribute(Qt::WA_ForceDisabled); };

  if (isEnabledByItself(m_Controls->toolSelectionBox2D) || isEnabledByItself(m_Controls->toolSelectionBox3D))
    return {};

  if (nullptr == m_RenderWindowPart)
    return "The render windows are not available, for example while their editor is hidden. Bring the editor to the front first.";

  // Hidden, not invisible: the overlays are invisible while the view is.
  if (!m_GeometryViolationOverlay->isHidden())
    return "The render windows are not aligned to the slices of the segmentation. Reinit them on the image of the session alone.";

  if (!m_VisibleSegViolationOverlay->isHidden())
    return "The segmentation is invisible. Set its visible property to true.";

  return "The Segmentation view needs an image and a segmentation.";
}

void QmitkSegmentationView::CheckForToolViolations() const
{
  auto referenceNode = m_Controls->referenceNodeSelector->GetSelectedNode();
  auto workingNode = m_Controls->workingNodeSelector->GetSelectedNode();

  // Segmenting requires the views to use the working image geometry. Only parts with
  // coupled render windows are checked here; with decoupled render windows the user
  // reinitializes each render window individually (see QmitkRenderWindow::ShowOverlayMessage).
  const bool hasGeometryViolation = referenceNode.IsNotNull() && workingNode.IsNotNull()
    && !mitk::RenderWindowPartHelper::IsRenderWindowPartAlignedWithGeometry(m_RenderWindowPart, workingNode->GetData()->GetTimeGeometry());

  const bool hasVisibilitViolation = workingNode.IsNotNull()
    && nullptr != m_RenderWindowPart
    && m_RenderWindowPart->HasCoupledRenderWindows()
    && !workingNode->IsVisible(nullptr);

  this->m_GeometryViolationOverlay->setVisible(hasGeometryViolation);
  this->m_VisibleSegViolationOverlay->setVisible(hasVisibilitViolation && !hasGeometryViolation); // We only show this overlay,
                                                                                                  // if the geometry violation is not already shown.
}

void QmitkSegmentationView::ValidateSelectionInput()
{
  auto referenceNode = m_Controls->referenceNodeSelector->GetSelectedNode();
  auto workingNode = m_Controls->workingNodeSelector->GetSelectedNode();

  const bool hasReferenceNode = referenceNode.IsNotNull();
  const bool hasWorkingNode = workingNode.IsNotNull();

  if (hasWorkingNode)
  {
    m_Controls->workingNodeStackedLayout->setCurrentWidget(m_Controls->workingNodeSelector);
  }
  else
  {
    m_Controls->workingNodeStackedLayout->setCurrentWidget(m_Controls->createInitialSegmentationBtn);
  }
  m_Controls->createInitialSegmentationBtn->setEnabled(hasReferenceNode);
  m_Controls->newSegmentationButton->setVisible(hasWorkingNode);
  m_Controls->multiLabelWidget->setVisible(hasWorkingNode);
  m_Controls->tabWidgetSegmentationTools->setVisible(hasWorkingNode);

  m_ToolManager->SetReferenceData(referenceNode);
  m_ToolManager->SetWorkingData(workingNode);

  if (hasWorkingNode)
  {
    m_Controls->multiLabelWidget->SetMultiLabelNode(workingNode);

    if (!m_Controls->multiLabelWidget->GetSelectedLabels().empty())
    {
      m_Controls->slicesInterpolator->SetActiveLabelValue(m_Controls->multiLabelWidget->GetSelectedLabels().front());
    }
  }
  else
  {
    m_Controls->multiLabelWidget->SetMultiLabelNode(nullptr);
  }

  this->CheckForReferenceVisibilityWarnings();
  this->CheckForToolViolations();
  this->UpdateControlsOnLabelChanges();
}
