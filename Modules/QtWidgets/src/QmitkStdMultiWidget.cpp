/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#define SMW_INFO MITK_INFO("widget.stdmulti")

#include <QmitkStdMultiWidget.h>
#include <QmitkRenderWindowWidget.h>

// mitk core
#include <mitkCameraController.h>
#include <mitkDisplayActionEventFunctions.h>
#include <mitkDisplayActionEvents.h>
#include <mitkExceptionMacro.h>
#include <mitkGlobalPosition.h>
#include <mitkImage.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkInteractionConst.h>
#include <mitkLine.h>
#include <mitkNodePredicateBase.h>
#include <mitkNodePredicateDataType.h>
#include <mitkNodePredicateNot.h>
#include <mitkNodePredicateProperty.h>
#include <mitkPixelTypeMultiplex.h>
#include <mitkPlaneGeometryDataMapper2D.h>
#include <mitkPointSet.h>
#include <mitkProperties.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStatusBar.h>
#include <mitkStepper.h>
#include <mitkVtkLayerController.h>

// qt
#include <QList>
#include <QMouseEvent>
#include <QTimer>

// vtk
#include <vtkSmartPointer.h>

// itk
#include <itkCommand.h>

// c++
#include <algorithm>
#include <array>
#include <iomanip>
#include <optional>
#include <vector>

namespace
{
  /**
   * The display actions of the StdMultiWidget: a click sets the application's global position,
   * which the widget follows; moving, zooming, scrolling and level-window act on the sender only.
   */
  class GlobalPositionDisplayActionEventHandler : public mitk::DisplayActionEventHandler
  {
  protected:
    void InitActionsImpl(const std::string& prefixFilter) override
    {
      auto setGlobalPosition = [prefixFilter](const itk::EventObject& event)
      {
        const auto* crosshairEvent = dynamic_cast<const mitk::DisplaySetCrosshairEvent*>(&event);
        if (nullptr == crosshairEvent)
        {
          return;
        }

        const auto* sender = crosshairEvent->GetSender();
        if (nullptr == sender || 0 != std::string(sender->GetName()).rfind(prefixFilter, 0))
        {
          return;
        }

        const auto& position = crosshairEvent->GetPosition();
        mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(position, position);
      };
      this->ConnectDisplayActionEvent(mitk::DisplaySetCrosshairEvent(nullptr, mitk::Point3D()), setGlobalPosition);

      this->ConnectDisplayActionEvent(mitk::DisplayMoveEvent(nullptr, mitk::Vector2D()),
                                      mitk::DisplayActionEventFunctions::MoveSenderCameraAction(prefixFilter));
      this->ConnectDisplayActionEvent(mitk::DisplayZoomEvent(nullptr, 0.0, mitk::Point2D()),
                                      mitk::DisplayActionEventFunctions::ZoomSenderCameraAction(prefixFilter));
      this->ConnectDisplayActionEvent(mitk::DisplayScrollEvent(nullptr, 0, true),
                                      mitk::DisplayActionEventFunctions::ScrollSliceStepperAction(prefixFilter));
      this->ConnectDisplayActionEvent(mitk::DisplaySetLevelWindowEvent(nullptr, mitk::ScalarType(), mitk::ScalarType()),
                                      mitk::DisplayActionEventFunctions::SetLevelWindowAction(prefixFilter));
    }
  };

  /** Counts the widget's own slice writes for the duration of a scope. */
  class OwnWrite
  {
  public:
    explicit OwnWrite(unsigned int& depth) : m_Depth(depth) { ++m_Depth; }
    ~OwnWrite() { --m_Depth; }

    OwnWrite(const OwnWrite&) = delete;
    OwnWrite& operator=(const OwnWrite&) = delete;

  private:
    unsigned int& m_Depth;
  };

  /** Where the planes the controllers show cross; empty unless they cross in exactly one point. */
  std::optional<mitk::Point3D> CrossingOf(const std::array<mitk::SliceNavigationController*, 3>& controllers)
  {
    const auto* first = controllers[0]->GetCurrentPlaneGeometry();
    const auto* second = controllers[1]->GetCurrentPlaneGeometry();
    const auto* third = controllers[2]->GetCurrentPlaneGeometry();
    mitk::Line3D line;
    mitk::Point3D crossing;
    if (nullptr == first || nullptr == second || nullptr == third || !first->IntersectionLine(second, line)
        || !third->IntersectionPoint(line, crossing))
    {
      return std::nullopt;
    }
    return crossing;
  }
}

QmitkStdMultiWidget::QmitkStdMultiWidget(QWidget *parent,
                                         Qt::WindowFlags f/* = 0*/,
                                         const QString &name/* = "stdmulti"*/)
  : QmitkAbstractMultiWidget(parent, f, name)
{
}

QmitkStdMultiWidget::~QmitkStdMultiWidget()
{
  this->StopObservingGlobalPosition();
}

void QmitkStdMultiWidget::InitializeMultiWidget()
{
  // yellow is default color for widget4
  m_DecorationColorWidget4[0] = 1.0f;
  m_DecorationColorWidget4[1] = 1.0f;
  m_DecorationColorWidget4[2] = 0.0f;

  SetLayout(2, 2);

  // transfer colors in WorldGeometry-Nodes of the associated Renderer
  // of widget 1
  m_PlaneNode1 =
    mitk::BaseRenderer::GetInstance(GetRenderWindow1()->renderWindow())->GetCurrentWorldPlaneGeometryNode();
  m_PlaneNode1->SetColor(GetDecorationColor(0));

  // of widget 2
  m_PlaneNode2 =
    mitk::BaseRenderer::GetInstance(GetRenderWindow2()->renderWindow())->GetCurrentWorldPlaneGeometryNode();
  m_PlaneNode2->SetColor(GetDecorationColor(1));

  // of widget 3
  m_PlaneNode3 =
    mitk::BaseRenderer::GetInstance(GetRenderWindow3()->renderWindow())->GetCurrentWorldPlaneGeometryNode();
  m_PlaneNode3->SetColor(GetDecorationColor(2));

  // the parent node
  m_ParentNodeForGeometryPlanes =
    mitk::BaseRenderer::GetInstance(GetRenderWindow4()->renderWindow())->GetCurrentWorldPlaneGeometryNode();

  AddDisplayPlaneSubTree();

  this->SetDisplayActionEventHandler(std::make_unique<GlobalPositionDisplayActionEventHandler>());

  auto displayActionEventHandler = GetDisplayActionEventHandler();
  if (nullptr != displayActionEventHandler)
  {
    displayActionEventHandler->InitActions(this->GetMultiWidgetName().toStdString());
  }

  this->ObserveGlobalPosition();
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow(const QString& widgetName) const
{
  if ("axial" == widgetName || "Axial" == widgetName)
  {
    return GetRenderWindow1();
  }

  if ("sagittal" == widgetName || "Sagittal" == widgetName)
  {
    return GetRenderWindow2();
  }

  if ("coronal" == widgetName || "Coronal" == widgetName)
  {
    return GetRenderWindow3();
  }

  if ("3d" == widgetName || "3D" == widgetName)
  {
    return GetRenderWindow4();
  }


  return QmitkAbstractMultiWidget::GetRenderWindow(widgetName);
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow(const mitk::AnatomicalPlane& orientation) const
{
  return GetRenderWindow(static_cast<unsigned int>(orientation));
}

void QmitkStdMultiWidget::InitializeViews(const mitk::TimeGeometry* geometry, bool resetCamera)
{
  auto* renderingManager = mitk::RenderingManager::GetInstance();
  mitk::TimeStepType imageTimeStep = 0;
  if (!resetCamera)
  {
    // store the current time step to set it again later, if the camera should not be reset
    const mitk::TimePointType currentTimePoint = renderingManager->GetTimeNavigationController()->GetSelectedTimePoint();
    if (geometry->IsValidTimePoint(currentTimePoint))
    {
      imageTimeStep = geometry->TimePointToTimeStep(currentTimePoint);
    }
  }

  // initialize render windows
  renderingManager->InitializeViews(geometry, mitk::RenderingManager::REQUEST_UPDATE_ALL, resetCamera);

  if (!resetCamera)
  {
    renderingManager->GetTimeNavigationController()->GetStepper()->SetPos(static_cast<unsigned int>(imageTimeStep));
  }
}

void QmitkStdMultiWidget::SetInteractionReferenceGeometry(const mitk::TimeGeometry* /*referenceGeometry*/)
{
  // not implemented on purpose
}

bool QmitkStdMultiWidget::HasCoupledRenderWindows() const
{
  return true;
}

void QmitkStdMultiWidget::SetSelectedPosition(const mitk::Point3D& newPosition,
                                              mitk::SelectedPositionScope scope,
                                              const QString& widgetName)
{
  this->CheckSelectedPositionArguments(scope, widgetName);

  mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(newPosition, newPosition);
}

mitk::Point3D QmitkStdMultiWidget::GetSelectedPosition(mitk::SelectedPositionScope scope,
                                                      const QString& widgetName) const
{
  this->CheckSelectedPositionArguments(scope, widgetName);

  if (mitk::SelectedPositionScope::AllWindows == scope)
  {
    mitkThrow() << "The selected position of all windows is not a single point.";
  }

  return mitk::RenderingManager::GetInstance()->GetGlobalPosition()->GetCursor();
}

std::array<mitk::SliceNavigationController*, 3> QmitkStdMultiWidget::TwoDControllers() const
{
  return { this->GetRenderWindow1()->GetSliceNavigationController(),
           this->GetRenderWindow2()->GetSliceNavigationController(),
           this->GetRenderWindow3()->GetSliceNavigationController() };
}

void QmitkStdMultiWidget::ObserveGlobalPosition()
{
  if (m_ObservingGlobalPosition)
  {
    return;
  }

  auto* renderingManager = mitk::RenderingManager::GetInstance();

  auto positionCommand = itk::SimpleMemberCommand<QmitkStdMultiWidget>::New();
  positionCommand->SetCallbackFunction(this, &QmitkStdMultiWidget::OnGlobalPositionModified);
  m_GlobalPositionObserverTag = renderingManager->GetGlobalPosition()->AddObserver(itk::ModifiedEvent(), positionCommand);

  auto geometryCommand = itk::FunctionCommand::New();
  geometryCommand->SetCallback([this](const itk::EventObject& event) { this->OnViewGeometryChanged(event); });
  m_ViewGeometryObserverTag = renderingManager->AddObserver(mitk::ViewGeometryChangedEvent(), geometryCommand);

  const auto controllers = this->TwoDControllers();
  for (std::size_t i = 0; i < controllers.size(); ++i)
  {
    auto sliceCommand = itk::FunctionCommand::New();
    sliceCommand->SetCallback([this, i](const itk::EventObject&) { this->OnSliceChanged(i); });
    m_SliceObserverTags[i] =
      controllers[i]->AddObserver(mitk::SliceNavigationController::GeometrySliceEvent(nullptr, 0), sliceCommand);
  }

  m_ObservingGlobalPosition = true;

  if (renderingManager->GetGlobalPosition()->IsSet())
  {
    this->FollowGlobalPosition();
  }
}

void QmitkStdMultiWidget::StopObservingGlobalPosition()
{
  if (!m_ObservingGlobalPosition)
  {
    return;
  }

  auto* renderingManager = mitk::RenderingManager::GetInstance();
  renderingManager->GetGlobalPosition()->RemoveObserver(m_GlobalPositionObserverTag);
  renderingManager->RemoveObserver(m_ViewGeometryObserverTag);

  const auto controllers = this->TwoDControllers();
  for (std::size_t i = 0; i < controllers.size(); ++i)
  {
    controllers[i]->RemoveObserver(m_SliceObserverTags[i]);
  }

  m_ObservingGlobalPosition = false;
}

void QmitkStdMultiWidget::OnGlobalPositionModified()
{
  // A change made while the widget writes its slices is followed once that write is done.
  if (0 < m_OwnWriteDepth)
  {
    m_GlobalPositionChangedDuringOwnWrite = true;
    return;
  }

  this->FollowGlobalPosition();
}

void QmitkStdMultiWidget::FollowGlobalPosition()
{
  const auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();

  do
  {
    m_GlobalPositionChangedDuringOwnWrite = false;
    OwnWrite ownWrite(m_OwnWriteDepth);

    const auto cutPoint = globalPosition->GetCutPoint();
    for (auto* controller : this->TwoDControllers())
    {
      controller->SelectSliceByPoint(cutPoint);
    }
  } while (m_GlobalPositionChangedDuringOwnWrite);

  this->RequestUpdateAll();
}

void QmitkStdMultiWidget::OnViewGeometryChanged(const itk::EventObject& event)
{
  const auto* viewGeometryEvent = dynamic_cast<const mitk::ViewGeometryChangedEvent*>(&event);
  if (nullptr == viewGeometryEvent)
  {
    return;
  }

  const auto controllers = this->TwoDControllers();
  bool changed = false;
  bool turned = false;
  std::vector<mitk::SliceNavigationController*> fitted;

  for (const auto& change : viewGeometryEvent->GetChanges())
  {
    for (auto* controller : controllers)
    {
      if (controller->GetRenderer()->GetRenderWindow() == change.renderWindow)
      {
        changed = true;
        if (mitk::ViewGeometryChange::Kind::Fitted == change.kind)
        {
          fitted.push_back(controller);
        }
        else if (mitk::ViewGeometryChange::Kind::Turned == change.kind)
        {
          turned = true;
        }
      }
    }
  }

  if (!changed)
  {
    return;
  }

  auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  const auto cutPoint = globalPosition->GetCutPoint();

  // Fitting a window of the global group is a gesture in it: the cut point moves to the point the
  // fitted windows show. A global fit has set it already (Core does so), and writing it again with
  // other rounding would notify twice; so only a fitted window that misses the cut point moves it.
  const bool fitMissesCutPoint = std::any_of(fitted.cbegin(), fitted.cend(), [&cutPoint](auto* controller) {
    return controller->GetStepper()->GetPos() != mitk::SliceNavigationHelper::ProjectedSlice(controller, cutPoint);
  });

  if (fitMissesCutPoint)
  {
    const auto* timeGeometry = fitted.front()->GetInputWorldTimeGeometry();
    const auto timePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
    auto fittedCutPoint = timeGeometry->GetGeometryForTimeStep(timeGeometry->TimePointToClampedTimeStep(timePoint))->GetCenter();
    for (auto* controller : fitted)
    {
      fittedCutPoint = controller->GetCurrentPlaneGeometry()->ProjectPointOntoPlane(fittedCutPoint);
    }

    if (fittedCutPoint != cutPoint)
    {
      globalPosition->Set(fittedCutPoint, globalPosition->GetCursor());
      return;
    }
  }

  // Turning a window is a gesture in it: the window keeps the slice through the point it was
  // turned around, where the planes cross (the widget's rotation takes its centre from its own
  // planes). Following the cut point would select the slice nearest to it instead, up to half a
  // slice off, and the turned line would hop. So when a window no longer shows the cut point, the
  // cut point moves to the crossing, which lies on every plane.
  const bool turnMissesCutPoint = turned
    && std::any_of(controllers.cbegin(), controllers.cend(), [&cutPoint](auto* controller) {
         return nullptr != controller->GetCreatedWorldGeometry()
                && controller->GetStepper()->GetPos() != mitk::SliceNavigationHelper::ProjectedSlice(controller, cutPoint);
       });

  if (turnMissesCutPoint)
  {
    if (const auto crossing = CrossingOf(controllers); crossing.has_value())
    {
      std::vector<const mitk::PlaneGeometry*> planes;
      for (auto* controller : controllers)
      {
        planes.push_back(controller->GetCurrentPlaneGeometry());
      }
      globalPosition->Set(*crossing,
                          mitk::SliceNavigationHelper::CursorAfterTurn(globalPosition->GetCursor(), cutPoint, *crossing,
                                                                       planes));
      return;
    }
  }

  // The windows got a new geometry and stepper: show the kept cut point on it.
  this->FollowGlobalPosition();
}

void QmitkStdMultiWidget::OnSliceChanged(std::size_t windowIndex)
{
  // Geometry changes and the widget's own writes move steppers too; neither is a gesture.
  if (0 < m_OwnWriteDepth || mitk::RenderingManager::GetInstance()->IsChangingViewGeometry())
  {
    return;
  }

  const auto controllers = this->TwoDControllers();
  auto* controller = controllers[windowIndex];
  std::vector<const mitk::PlaneGeometry*> unmovedPlanes;
  for (auto* other : controllers)
  {
    if (other != controller && nullptr != other->GetCurrentPlaneGeometry())
    {
      unmovedPlanes.push_back(other->GetCurrentPlaneGeometry());
    }
  }

  auto* globalPosition = mitk::RenderingManager::GetInstance()->GetGlobalPosition();
  const auto step = mitk::SliceNavigationHelper::StepCutPoint(
    globalPosition->GetCutPoint(), globalPosition->GetCursor(), controller, unmovedPlanes);
  if (step.has_value())
  {
    globalPosition->Set(step->cutPoint, step->cursor);
  }
}

void QmitkStdMultiWidget::SetCrosshairVisibility(bool visible)
{
  std::array<const mitk::BaseRenderer*, 4> renderers;

  for (unsigned int i = 0; i < renderers.size(); ++i)
  {
    auto renderWindow = this->GetRenderWindow(i);
    renderers[i] = renderWindow->GetRenderer();
  }

  for (const auto& planeNode : { m_PlaneNode1, m_PlaneNode2, m_PlaneNode3 })
  {
    for (auto renderer : renderers)
      planeNode->SetVisibility(visible, renderer);
  }

  emit NotifyCrosshairVisibilityChanged(visible);

  // The global toggle also writes the 3D renderer's property list, so keep
  // the 3D-only menu entry in sync with the master.
  emit NotifyCrosshair3DVisibilityChanged(visible);

  this->RequestUpdateAll();
}

bool QmitkStdMultiWidget::GetCrosshairVisibility() const
{
  bool crosshairVisibility = true;

  if (m_PlaneNode1.IsNotNull())
  {
    bool visibilityProperty = false;
    m_PlaneNode1->GetVisibility(visibilityProperty, nullptr);
    crosshairVisibility &= visibilityProperty;
  }

  if (m_PlaneNode2.IsNotNull())
  {
    bool visibilityProperty = false;
    m_PlaneNode2->GetVisibility(visibilityProperty, nullptr);
    crosshairVisibility &= visibilityProperty;
  }

  if (m_PlaneNode3.IsNotNull())
  {
    bool visibilityProperty = false;
    m_PlaneNode3->GetVisibility(visibilityProperty, nullptr);
    crosshairVisibility &= visibilityProperty;
  }

  return crosshairVisibility;
}

void QmitkStdMultiWidget::SetCrosshair3DVisibility(bool visible)
{
  auto* renderWindow4 = this->GetRenderWindow4();
  if (nullptr == renderWindow4)
  {
    return;
  }

  const mitk::BaseRenderer* renderer = renderWindow4->GetRenderer();

  for (const auto& planeNode : { m_PlaneNode1, m_PlaneNode2, m_PlaneNode3 })
  {
    if (planeNode.IsNotNull())
    {
      planeNode->SetVisibility(visible, renderer);
    }
  }

  emit NotifyCrosshair3DVisibilityChanged(visible);

  mitk::RenderingManager::GetInstance()->RequestUpdate(renderer->GetRenderWindow());
}

void QmitkStdMultiWidget::SetCrosshairGap(unsigned int gapSize)
{
  m_PlaneNode1->SetIntProperty("Crosshair.Gap Size", gapSize);
  m_PlaneNode2->SetIntProperty("Crosshair.Gap Size", gapSize);
  m_PlaneNode3->SetIntProperty("Crosshair.Gap Size", gapSize);
}

void QmitkStdMultiWidget::ResetCrosshair()
{
  auto dataStorage = GetDataStorage();
  if (nullptr == dataStorage)
  {
    return;
  }

  mitk::RenderingManager::GetInstance()->InitializeViewsByBoundingObjects(dataStorage);

  // Resetting the rotation mode would switch to a MITK scheme, so PACS mode
  // is left alone here.
  if (!IsPACSScheme(this->GetInteractionScheme()))
  {
    this->SetWidgetPlaneMode(QmitkCrosshairRotationMode::None);
  }
}

void QmitkStdMultiWidget::SetWidgetPlaneMode(QmitkCrosshairRotationMode mode)
{
  switch (mode)
  {
  case QmitkCrosshairRotationMode::None:
    this->SetInteractionScheme(mitk::InteractionSchemeSwitcher::MITKStandard);
    break;
  case QmitkCrosshairRotationMode::Single:
    this->SetInteractionScheme(mitk::InteractionSchemeSwitcher::MITKRotationUncoupled);
    break;
  case QmitkCrosshairRotationMode::Coupled:
    this->SetInteractionScheme(mitk::InteractionSchemeSwitcher::MITKRotationCoupled);
    break;
  }
}

void QmitkStdMultiWidget::AddPlanesToDataStorage()
{
  auto dataStorage = GetDataStorage();
  if (nullptr == dataStorage)
  {
    return;
  }

  if (m_PlaneNode1.IsNotNull() && m_PlaneNode2.IsNotNull()
   && m_PlaneNode3.IsNotNull() && m_ParentNodeForGeometryPlanes.IsNotNull())
  {
    dataStorage->Add(m_ParentNodeForGeometryPlanes);
    dataStorage->Add(m_PlaneNode1, m_ParentNodeForGeometryPlanes);
    dataStorage->Add(m_PlaneNode2, m_ParentNodeForGeometryPlanes);
    dataStorage->Add(m_PlaneNode3, m_ParentNodeForGeometryPlanes);
  }
}

void QmitkStdMultiWidget::RemovePlanesFromDataStorage()
{
  auto dataStorage = GetDataStorage();
  if (nullptr == dataStorage)
  {
    return;
  }

  if (m_PlaneNode1.IsNotNull() && m_PlaneNode2.IsNotNull()
   && m_PlaneNode3.IsNotNull() && m_ParentNodeForGeometryPlanes.IsNotNull())
  {
    dataStorage->Remove(m_PlaneNode1);
    dataStorage->Remove(m_PlaneNode2);
    dataStorage->Remove(m_PlaneNode3);
    dataStorage->Remove(m_ParentNodeForGeometryPlanes);
  }
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow(unsigned int number) const
{
  switch (number)
  {
  case 0:
    return GetRenderWindow1();
  case 1:
    return GetRenderWindow2();
  case 2:
    return GetRenderWindow3();
  case 3:
    return GetRenderWindow4();
  default:
    MITK_ERROR << "Requested unknown render window";
    break;
  }

  return nullptr;
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow1() const
{
  return QmitkAbstractMultiWidget::GetRenderWindow(GetNameFromIndex(0, 0));
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow2() const
{
  return QmitkAbstractMultiWidget::GetRenderWindow(GetNameFromIndex(0, 1));
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow3() const
{
  return QmitkAbstractMultiWidget::GetRenderWindow(GetNameFromIndex(1, 0));
}

QmitkRenderWindow* QmitkStdMultiWidget::GetRenderWindow4() const
{
  return QmitkAbstractMultiWidget::GetRenderWindow(GetNameFromIndex(1, 1));
}

mitk::DataNode::Pointer QmitkStdMultiWidget::GetWidgetPlane1() const
{
  return m_PlaneNode1;
}

mitk::DataNode::Pointer QmitkStdMultiWidget::GetWidgetPlane2() const
{
  return m_PlaneNode2;
}

mitk::DataNode::Pointer QmitkStdMultiWidget::GetWidgetPlane3() const
{
  return m_PlaneNode3;
}

mitk::DataNode::Pointer QmitkStdMultiWidget::GetWidgetPlane(unsigned number) const
{
  switch (number)
  {
  case 1:
    return m_PlaneNode1;
  case 2:
    return m_PlaneNode2;
  case 3:
    return m_PlaneNode3;
  default:
    MITK_ERROR << "Requested unknown render window";
    break;
  }

  return nullptr;
}

void QmitkStdMultiWidget::SetDecorationColor(unsigned int widgetNumber, mitk::Color color)
{
  switch (widgetNumber)
  {
  case 0:
    if (m_PlaneNode1.IsNotNull())
    {
      m_PlaneNode1->SetColor(color);
    }
    break;
  case 1:
    if (m_PlaneNode2.IsNotNull())
    {
      m_PlaneNode2->SetColor(color);
    }
    break;
  case 2:
    if (m_PlaneNode3.IsNotNull())
    {
      m_PlaneNode3->SetColor(color);
    }
    break;
  case 3:
    m_DecorationColorWidget4 = color;
    break;
  default:
    MITK_ERROR << "Decoration color for unknown widget!";
    break;
  }
}

mitk::Color QmitkStdMultiWidget::GetDecorationColor(unsigned int widgetNumber)
{
  // The implementation looks a bit messy here, but it avoids
  // synchronization of the color of the geometry nodes and an
  // internal member here.
  // Default colors were chosen for decent visibility.
  // Feel free to change your preferences in the workbench.
  float tmp[3] = { 0.0f, 0.0f, 0.0f };
  switch (widgetNumber)
  {
  case 0:
  {
    if (m_PlaneNode1.IsNotNull())
    {
      if (m_PlaneNode1->GetColor(tmp))
      {
        return dynamic_cast<mitk::ColorProperty *>(m_PlaneNode1->GetProperty("color"))->GetColor();
      }
    }
    float red[3] = { 0.753f, 0.0f, 0.0f }; // This is #C00000 in hex
    return mitk::Color(red);
  }
  case 1:
  {
    if (m_PlaneNode2.IsNotNull())
    {
      if (m_PlaneNode2->GetColor(tmp))
      {
        return dynamic_cast<mitk::ColorProperty *>(m_PlaneNode2->GetProperty("color"))->GetColor();
      }
    }
    float green[3] = { 0.0f, 0.69f, 0.0f }; // This is #00B000 in hex
    return mitk::Color(green);
  }
  case 2:
  {
    if (m_PlaneNode3.IsNotNull())
    {
      if (m_PlaneNode3->GetColor(tmp))
      {
        return dynamic_cast<mitk::ColorProperty *>(m_PlaneNode3->GetProperty("color"))->GetColor();
      }
    }
    float blue[3] = { 0.0, 0.502f, 1.0f }; // This is #0080FF in hex
    return mitk::Color(blue);
  }
  case 3:
  {
    return m_DecorationColorWidget4;
  }
  default:
    MITK_ERROR << "Decoration color for unknown widget!";
    float black[3] = { 0.0f, 0.0f, 0.0f };
    return mitk::Color(black);
  }
}

void QmitkStdMultiWidget::mousePressEvent(QMouseEvent*)
{
  // nothing here, but necessary for mouse interactions (.xml-configuration files)
}

void QmitkStdMultiWidget::moveEvent(QMoveEvent* e)
{
  QWidget::moveEvent(e);

  // it is necessary to readjust the position of the Annotation as the StdMultiWidget has moved
  // unfortunately it's not done by QmitkRenderWindow::moveEvent -> must be done here
  emit Moved();
}

void QmitkStdMultiWidget::wheelEvent(QWheelEvent* e)
{
  emit WheelMoved(e);
}

void QmitkStdMultiWidget::Fit()
{
  vtkSmartPointer<vtkRenderer> vtkrenderer;
  vtkrenderer = mitk::BaseRenderer::GetInstance(GetRenderWindow1()->renderWindow())->GetVtkRenderer();
  if (nullptr != vtkrenderer)
  {
    vtkrenderer->ResetCamera();
  }

  vtkrenderer = mitk::BaseRenderer::GetInstance(GetRenderWindow2()->renderWindow())->GetVtkRenderer();
  if (nullptr != vtkrenderer)
  {
    vtkrenderer->ResetCamera();
  }

  vtkrenderer = mitk::BaseRenderer::GetInstance(GetRenderWindow3()->renderWindow())->GetVtkRenderer();
  if (nullptr != vtkrenderer)
  {
    vtkrenderer->ResetCamera();
  }

  vtkrenderer = mitk::BaseRenderer::GetInstance(GetRenderWindow4()->renderWindow())->GetVtkRenderer();
  if (nullptr != vtkrenderer)
  {
    vtkrenderer->ResetCamera();
  }

  mitk::BaseRenderer::GetInstance(GetRenderWindow1()->renderWindow())->GetCameraController()->Fit();
  mitk::BaseRenderer::GetInstance(GetRenderWindow2()->renderWindow())->GetCameraController()->Fit();
  mitk::BaseRenderer::GetInstance(GetRenderWindow3()->renderWindow())->GetCameraController()->Fit();
  mitk::BaseRenderer::GetInstance(GetRenderWindow4()->renderWindow())->GetCameraController()->Fit();

  int w = vtkObject::GetGlobalWarningDisplay();
  vtkObject::GlobalWarningDisplayOff();

  vtkObject::SetGlobalWarningDisplay(w);
}

void QmitkStdMultiWidget::AddDisplayPlaneSubTree()
{
  // add the displayed planes of the multiwidget to a node to which the subtree
  // @a planesSubTree points ...

  mitk::PlaneGeometryDataMapper2D::Pointer mapper;

  // ... of widget 1
  mitk::BaseRenderer* renderer1 = mitk::BaseRenderer::GetInstance(GetRenderWindow1()->renderWindow());
  m_PlaneNode1 = renderer1->GetCurrentWorldPlaneGeometryNode();
  m_PlaneNode1->SetProperty("visible", mitk::BoolProperty::New(false));
  m_PlaneNode1->SetProperty("name", mitk::StringProperty::New(std::string(renderer1->GetName()) + ".plane"));
  m_PlaneNode1->SetProperty("includeInBoundingBox", mitk::BoolProperty::New(false));
  m_PlaneNode1->SetProperty("helper object", mitk::BoolProperty::New(true));
  mapper = mitk::PlaneGeometryDataMapper2D::New();
  m_PlaneNode1->SetMapper(mitk::BaseRenderer::Standard2D, mapper);

  // ... of widget 2
  mitk::BaseRenderer* renderer2 = mitk::BaseRenderer::GetInstance(GetRenderWindow2()->renderWindow());
  m_PlaneNode2 = renderer2->GetCurrentWorldPlaneGeometryNode();
  m_PlaneNode2->SetProperty("visible", mitk::BoolProperty::New(false));
  m_PlaneNode2->SetProperty("name", mitk::StringProperty::New(std::string(renderer2->GetName()) + ".plane"));
  m_PlaneNode2->SetProperty("includeInBoundingBox", mitk::BoolProperty::New(false));
  m_PlaneNode2->SetProperty("helper object", mitk::BoolProperty::New(true));
  mapper = mitk::PlaneGeometryDataMapper2D::New();
  m_PlaneNode2->SetMapper(mitk::BaseRenderer::Standard2D, mapper);

  // ... of widget 3
  mitk::BaseRenderer *renderer3 = mitk::BaseRenderer::GetInstance(GetRenderWindow3()->renderWindow());
  m_PlaneNode3 = renderer3->GetCurrentWorldPlaneGeometryNode();
  m_PlaneNode3->SetProperty("visible", mitk::BoolProperty::New(false));
  m_PlaneNode3->SetProperty("name", mitk::StringProperty::New(std::string(renderer3->GetName()) + ".plane"));
  m_PlaneNode3->SetProperty("includeInBoundingBox", mitk::BoolProperty::New(false));
  m_PlaneNode3->SetProperty("helper object", mitk::BoolProperty::New(true));
  mapper = mitk::PlaneGeometryDataMapper2D::New();
  m_PlaneNode3->SetMapper(mitk::BaseRenderer::Standard2D, mapper);

  m_ParentNodeForGeometryPlanes = mitk::DataNode::New();
  m_ParentNodeForGeometryPlanes->SetProperty("name", mitk::StringProperty::New("Widgets"));
  m_ParentNodeForGeometryPlanes->SetProperty("helper object", mitk::BoolProperty::New(true));

  mitk::BaseRenderer* renderer4 = mitk::BaseRenderer::GetInstance(GetRenderWindow4()->renderWindow());
  for (auto&& renderer : { renderer1, renderer2, renderer3, renderer4 })
  {
    for (auto&& planeNode : { m_PlaneNode1, m_PlaneNode2, m_PlaneNode3 })
    {
      planeNode->SetBoolProperty("visible", true, renderer);
    }
  }
}

void QmitkStdMultiWidget::EnsureDisplayContainsPoint(mitk::BaseRenderer *renderer, const mitk::Point3D &p)
{
  mitk::Point2D pointOnDisplay;
  renderer->WorldToDisplay(p, pointOnDisplay);

  if (pointOnDisplay[0] < renderer->GetVtkRenderer()->GetOrigin()[0] ||
    pointOnDisplay[1] < renderer->GetVtkRenderer()->GetOrigin()[1] ||
    pointOnDisplay[0] > renderer->GetVtkRenderer()->GetOrigin()[0] + renderer->GetViewportSize()[0] ||
    pointOnDisplay[1] > renderer->GetVtkRenderer()->GetOrigin()[1] + renderer->GetViewportSize()[1])
  {
    mitk::Point2D pointOnPlane;
    renderer->GetCurrentWorldPlaneGeometry()->Map(p, pointOnPlane);
    renderer->GetCameraController()->MoveCameraToPoint(pointOnPlane);
  }
}

void QmitkStdMultiWidget::SetWidgetPlaneVisibility(const char *widgetName, bool visible, mitk::BaseRenderer *renderer)
{
  auto dataStorage = GetDataStorage();
  if (nullptr != dataStorage)
  {
    mitk::DataNode* dataNode = dataStorage->GetNamedNode(widgetName);
    if (dataNode != nullptr)
    {
      dataNode->SetVisibility(visible, renderer);
    }
  }
}

void QmitkStdMultiWidget::SetWidgetPlanesVisibility(bool visible, mitk::BaseRenderer *renderer)
{
  if (m_PlaneNode1.IsNotNull())
  {
    m_PlaneNode1->SetVisibility(visible, renderer);
  }
  if (m_PlaneNode2.IsNotNull())
  {
    m_PlaneNode2->SetVisibility(visible, renderer);
  }
  if (m_PlaneNode3.IsNotNull())
  {
    m_PlaneNode3->SetVisibility(visible, renderer);
  }
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

//////////////////////////////////////////////////////////////////////////
// PRIVATE
//////////////////////////////////////////////////////////////////////////
void QmitkStdMultiWidget::SetLayoutImpl()
{
  CreateRenderWindowWidgets();
  GetMultiWidgetLayoutManager()->SetLayoutDesign(QmitkMultiWidgetLayoutManager::LayoutDesign::DEFAULT);

  // Each window fitted itself to all data when it was created; a single window's initialization
  // moves no position anybody chose (one nobody chose starts there). So opening the widget changes
  // neither other editors' windows nor the application's position: its windows show that position
  // (ObserveGlobalPosition).
}

void QmitkStdMultiWidget::CreateRenderWindowWidgets()
{
  // create axial render window (widget)
  QString renderWindowWidgetName = GetNameFromIndex(0, 0);
  RenderWindowWidgetPointer renderWindowWidget1 = std::make_shared<QmitkRenderWindowWidget>(this, renderWindowWidgetName, GetDataStorage(), mitk::AnatomicalPlane::Axial);
  auto renderWindow1 = renderWindowWidget1->GetRenderWindow();
  renderWindowWidget1->SetDecorationColor(GetDecorationColor(0));
  renderWindowWidget1->SetCornerAnnotationText("Axial");
  AddRenderWindowWidget(renderWindowWidgetName, renderWindowWidget1);

  // create sagittal render window (widget)
  renderWindowWidgetName = GetNameFromIndex(0, 1);
  RenderWindowWidgetPointer renderWindowWidget2 = std::make_shared<QmitkRenderWindowWidget>(this, renderWindowWidgetName, GetDataStorage(), mitk::AnatomicalPlane::Sagittal);
  auto renderWindow2 = renderWindowWidget2->GetRenderWindow();
  renderWindowWidget2->SetDecorationColor(GetDecorationColor(1));
  renderWindowWidget2->setStyleSheet("border: 0px");
  renderWindowWidget2->SetCornerAnnotationText("Sagittal");
  AddRenderWindowWidget(renderWindowWidgetName, renderWindowWidget2);

  // create coronal render window (widget)
  renderWindowWidgetName = GetNameFromIndex(1, 0);
  RenderWindowWidgetPointer renderWindowWidget3 = std::make_shared<QmitkRenderWindowWidget>(this, renderWindowWidgetName, GetDataStorage(), mitk::AnatomicalPlane::Coronal);
  auto renderWindow3 = renderWindowWidget3->GetRenderWindow();
  renderWindowWidget3->SetDecorationColor(GetDecorationColor(2));
  renderWindowWidget3->SetCornerAnnotationText("Coronal");
  AddRenderWindowWidget(renderWindowWidgetName, renderWindowWidget3);

  // create 3D render window (widget)
  renderWindowWidgetName = GetNameFromIndex(1, 1);
  RenderWindowWidgetPointer renderWindowWidget4 = std::make_shared<QmitkRenderWindowWidget>(this, renderWindowWidgetName, GetDataStorage(), mitk::AnatomicalPlane::Original);
  auto renderWindow4 = renderWindowWidget4->GetRenderWindow();
  renderWindowWidget4->SetDecorationColor(GetDecorationColor(3));
  renderWindowWidget4->SetCornerAnnotationText("3D");
  mitk::BaseRenderer::GetInstance(renderWindowWidget4->GetRenderWindow()->renderWindow())->SetMapperID(mitk::BaseRenderer::Standard3D);
  AddRenderWindowWidget(renderWindowWidgetName, renderWindowWidget4);

  SetActiveRenderWindowWidget(renderWindowWidget1);

  auto layoutManager = GetMultiWidgetLayoutManager();
  connect(renderWindow1, &QmitkRenderWindow::ResetView, this, &QmitkStdMultiWidget::ResetCrosshair);
  connect(renderWindow1, &QmitkRenderWindow::CrosshairVisibilityChanged, this, &QmitkStdMultiWidget::SetCrosshairVisibility);
  connect(renderWindow1, &QmitkRenderWindow::CrosshairRotationModeChanged, this, &QmitkStdMultiWidget::SetWidgetPlaneMode);
  connect(renderWindow1, &QmitkRenderWindow::LayoutDesignChanged, layoutManager, &QmitkMultiWidgetLayoutManager::SetLayoutDesign);
  connect(this, &QmitkStdMultiWidget::NotifyCrosshairVisibilityChanged, renderWindow1, &QmitkRenderWindow::UpdateCrosshairVisibility);
  connect(this, &QmitkAbstractMultiWidget::NotifyCrosshairRotationModeChanged, renderWindow1, &QmitkRenderWindow::UpdateCrosshairRotationMode);

  connect(renderWindow2, &QmitkRenderWindow::ResetView, this, &QmitkStdMultiWidget::ResetCrosshair);
  connect(renderWindow2, &QmitkRenderWindow::CrosshairVisibilityChanged, this, &QmitkStdMultiWidget::SetCrosshairVisibility);
  connect(renderWindow2, &QmitkRenderWindow::CrosshairRotationModeChanged, this, &QmitkStdMultiWidget::SetWidgetPlaneMode);
  connect(renderWindow2, &QmitkRenderWindow::LayoutDesignChanged, layoutManager, &QmitkMultiWidgetLayoutManager::SetLayoutDesign);
  connect(this, &QmitkStdMultiWidget::NotifyCrosshairVisibilityChanged, renderWindow2, &QmitkRenderWindow::UpdateCrosshairVisibility);
  connect(this, &QmitkAbstractMultiWidget::NotifyCrosshairRotationModeChanged, renderWindow2, &QmitkRenderWindow::UpdateCrosshairRotationMode);

  connect(renderWindow3, &QmitkRenderWindow::ResetView, this, &QmitkStdMultiWidget::ResetCrosshair);
  connect(renderWindow3, &QmitkRenderWindow::CrosshairVisibilityChanged, this, &QmitkStdMultiWidget::SetCrosshairVisibility);
  connect(renderWindow3, &QmitkRenderWindow::CrosshairRotationModeChanged, this, &QmitkStdMultiWidget::SetWidgetPlaneMode);
  connect(renderWindow3, &QmitkRenderWindow::LayoutDesignChanged, layoutManager, &QmitkMultiWidgetLayoutManager::SetLayoutDesign);
  connect(this, &QmitkStdMultiWidget::NotifyCrosshairVisibilityChanged, renderWindow3, &QmitkRenderWindow::UpdateCrosshairVisibility);
  connect(this, &QmitkAbstractMultiWidget::NotifyCrosshairRotationModeChanged, renderWindow3, &QmitkRenderWindow::UpdateCrosshairRotationMode);

  connect(renderWindow4, &QmitkRenderWindow::ResetView, this, &QmitkStdMultiWidget::ResetCrosshair);
  connect(renderWindow4, &QmitkRenderWindow::CrosshairVisibilityChanged, this, &QmitkStdMultiWidget::SetCrosshairVisibility);
  connect(renderWindow4, &QmitkRenderWindow::Crosshair3DVisibilityChanged, this, &QmitkStdMultiWidget::SetCrosshair3DVisibility);
  connect(renderWindow4, &QmitkRenderWindow::CrosshairRotationModeChanged, this, &QmitkStdMultiWidget::SetWidgetPlaneMode);
  connect(renderWindow4, &QmitkRenderWindow::LayoutDesignChanged, layoutManager, &QmitkMultiWidgetLayoutManager::SetLayoutDesign);
  connect(this, &QmitkStdMultiWidget::NotifyCrosshairVisibilityChanged, renderWindow4, &QmitkRenderWindow::UpdateCrosshairVisibility);
  connect(this, &QmitkStdMultiWidget::NotifyCrosshair3DVisibilityChanged, renderWindow4, &QmitkRenderWindow::UpdateCrosshair3DVisibility);
  connect(this, &QmitkAbstractMultiWidget::NotifyCrosshairRotationModeChanged, renderWindow4, &QmitkRenderWindow::UpdateCrosshairRotationMode);
}
