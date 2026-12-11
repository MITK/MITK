/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkRenderWindow.h>

#include <mitkExceptionMacro.h>
#include <mitkInteractionKeyEvent.h>
#include <mitkInteractionKeyReleaseEvent.h>
#include <mitkInternalEvent.h>
#include <mitkMouseDoubleClickEvent.h>
#include <mitkMouseMoveEvent.h>
#include <mitkMousePressEvent.h>
#include <mitkMouseReleaseEvent.h>
#include <mitkMouseWheelEvent.h>
#include <mitkRenderingManager.h>
#include <mitkStatusBar.h>

#include <QApplication>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QResizeEvent>
#include <QSurfaceFormat>
#include <QTimer>
#include <QWheelEvent>
#include <QWindow>

#include <QmitkMimeTypes.h>
#include <QmitkRenderWindowMenu.h>
#include <QmitkIconTheme.h>

namespace
{
  // The modifier bit represented by a modifier key itself (NoKey for any other key)
  mitk::InteractionEvent::ModifierKeys GetOwnModifier(int key)
  {
    switch (key)
    {
      case Qt::Key_Control:
        return mitk::InteractionEvent::ControlKey;
      case Qt::Key_Shift:
        return mitk::InteractionEvent::ShiftKey;
      case Qt::Key_Alt:
        return mitk::InteractionEvent::AltKey;
      default:
        return mitk::InteractionEvent::NoKey;
    }
  }

  QmitkRenderWindow *GetRenderWindowUnderCursor()
  {
    auto widget = QApplication::widgetAt(QCursor::pos());

    while (widget != nullptr)
    {
      if (auto renderWindow = qobject_cast<QmitkRenderWindow *>(widget); renderWindow != nullptr)
        return renderWindow;

      widget = widget->parentWidget();
    }

    return nullptr;
  }

  /* Qt delivers key events to the focused widget only, but the effect of a held
   * modifier key (e.g. an inverted segmentation tool) is expected wherever the
   * mouse is. This filter additionally forwards modifier key presses and releases
   * to the render window under the cursor when it does not have the focus. The
   * event is never consumed, so the focused widget still receives it.
   */
  class ModifierKeyForwarder : public QObject
  {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
      if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return false;

      // Qt sends a key event to the QWindow first and then to every widget in the
      // propagation chain. Acting on the QWindow delivery only forwards it once.
      if (!watched->isWindowType())
        return false;

      auto keyEvent = static_cast<QKeyEvent *>(event);

      if (keyEvent->isAutoRepeat() || GetOwnModifier(keyEvent->key()) == mitk::InteractionEvent::NoKey)
        return false;

      auto renderWindow = GetRenderWindowUnderCursor();

      // A focused descendant (render window menu, overlay button) lets the event
      // reach the render window by propagation already, so forwarding it here
      // would deliver the same key twice.
      if (renderWindow == nullptr || renderWindow->isAncestorOf(QApplication::focusWidget()))
        return false;

      // A copy keeps the accepted state of the original event untouched for the
      // platform layer, which reads it after the delivery.
      QKeyEvent copy(keyEvent->type(), keyEvent->key(), keyEvent->modifiers(), keyEvent->text(), false,
                     static_cast<quint16>(keyEvent->count()));
      QCoreApplication::sendEvent(renderWindow, &copy);

      return false;
    }
  };

  /**
   * The events that QWidget::event() drops while a widget is disabled, and
   * the hover events, which Qt still sends then and VTK takes for mouse moves.
   */
  bool IsInputEvent(QEvent::Type type)
  {
    switch (type)
    {
      case QEvent::HoverEnter:
      case QEvent::HoverLeave:
      case QEvent::HoverMove:
      case QEvent::MouseButtonPress:
      case QEvent::MouseButtonRelease:
      case QEvent::MouseButtonDblClick:
      case QEvent::MouseMove:
      case QEvent::Wheel:
      case QEvent::KeyPress:
      case QEvent::KeyRelease:
      case QEvent::TouchBegin:
      case QEvent::TouchUpdate:
      case QEvent::TouchEnd:
      case QEvent::TouchCancel:
      case QEvent::TabletPress:
      case QEvent::TabletRelease:
      case QEvent::TabletMove:
      case QEvent::ContextMenu:
        return true;

      default:
        return false;
    }
  }

  void EnsureModifierKeyForwarder()
  {
    static QPointer<ModifierKeyForwarder> forwarder;

    if (forwarder.isNull())
    {
      forwarder = new ModifierKeyForwarder(qApp);
      qApp->installEventFilter(forwarder);
    }
  }
}

QmitkRenderWindow::QmitkRenderWindow(QWidget *parent, const QString &name, mitk::VtkPropRenderer *)
  : QVTKOpenGLNativeWidget(parent)
  , m_ResendQtEvents(true)
  , m_MenuWidget(nullptr)
  , m_MenuWidgetActivated(false)
  , m_LayoutIndex(QmitkRenderWindowMenu::LayoutIndex::Axial)
  , m_GeometryViolationWarningOverlay(nullptr)
{
  m_InternalRenderWindow = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
  m_InternalRenderWindow->SetMultiSamples(0);

  setRenderWindow(m_InternalRenderWindow);

  Initialize(name.toStdString().c_str());

  setFocusPolicy(Qt::StrongFocus);
  setMouseTracking(true);

  // VTK grabs it for a long tap event that nothing handles. Qt recognizes it when the mouse button
  // is held still and then logs that it could not find a target for the gesture.
  ungrabGesture(Qt::TapAndHoldGesture);

  QSizePolicy sizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setSizePolicy(sizePolicy);

  EnsureModifierKeyForwarder();

  // setup overlay widget to show a warning message with a button
  m_GeometryViolationWarningOverlay = new QmitkButtonOverlayWidget(this);
  m_GeometryViolationWarningOverlay->setVisible(false);
  m_GeometryViolationWarningOverlay->SetOverlayText(
    QStringLiteral("<font color=\"red\"><p style=\"text-align:center\">Interaction is not possible because the "
                   "render window geometry<br>does not match the interaction reference geometry.</p></center></font>"));
  m_GeometryViolationWarningOverlay->SetButtonText("Align view to image");
  m_GeometryViolationWarningOverlay->SetButtonIcon(QmitkIconTheme::GetIcon(QLatin1String(":/Qmitk/reset.svg")));

  connect(m_GeometryViolationWarningOverlay, &QmitkButtonOverlayWidget::Clicked,
          this, &QmitkRenderWindow::ResetGeometry);
}

QmitkRenderWindow::~QmitkRenderWindow()
{
  Destroy(); // Destroy mitkRenderWindowBase
}

void QmitkRenderWindow::SetResendQtEvents(bool resend)
{
  m_ResendQtEvents = resend;
}

void QmitkRenderWindow::SetLayoutIndex(QmitkRenderWindowMenu::LayoutIndex layoutIndex)
{
  m_LayoutIndex = layoutIndex;
  if (nullptr != m_MenuWidget)
  {
    m_MenuWidget->SetLayoutIndex(layoutIndex);
  }
}

QmitkRenderWindowMenu::LayoutIndex QmitkRenderWindow::GetLayoutIndex()
{
  if (nullptr != m_MenuWidget)
  {
    return m_MenuWidget->GetLayoutIndex();
  }
  else
  {
    return QmitkRenderWindowMenu::LayoutIndex::Axial;
  }
}

void QmitkRenderWindow::UpdateLayoutDesignList(QmitkRenderWindowMenu::LayoutDesign layoutDesign)
{
  if (nullptr != m_MenuWidget)
  {
    m_MenuWidget->UpdateLayoutDesignList(layoutDesign);
  }
}

void QmitkRenderWindow::UpdateCrosshairVisibility(bool visible)
{
  // These mirror state into the menu, so a window without one has nothing to
  // mirror; only a multi widget that shows the menu connects them at all.
  if (nullptr != m_MenuWidget)
  {
    m_MenuWidget->UpdateCrosshairVisibility(visible);
  }
}

void QmitkRenderWindow::UpdateCrosshair3DVisibility(bool visible)
{
  if (nullptr != m_MenuWidget)
  {
    m_MenuWidget->UpdateCrosshair3DVisibility(visible);
  }
}

void QmitkRenderWindow::UpdateCrosshairRotationMode(QmitkCrosshairRotationMode mode)
{
  if (nullptr != m_MenuWidget)
  {
    m_MenuWidget->UpdateCrosshairRotationMode(mode);
  }
}

mitk::VtkPropRenderer::LightingMode QmitkRenderWindow::GetPreferredLightingMode() const
{
  // The menu is built on demand, so a window whose menu was never activated has
  // no selection to report and the renderer's own default is the answer.
  return nullptr != m_MenuWidget
    ? m_MenuWidget->GetPreferredLightingMode()
    : mitk::VtkPropRenderer::LightingMode::Studio;
}

bool QmitkRenderWindow::IsFullScreen() const
{
  return nullptr != m_MenuWidget && m_MenuWidget->IsFullScreen();
}

void QmitkRenderWindow::SetFullScreen(bool fullScreen)
{
  // The menu remembers the layout to return to, so only it can toggle.
  if (nullptr == m_MenuWidget)
    mitkThrow() << "The render window has no menu to toggle full screen with.";

  // A deactivated menu reaches no layout: it would only remember a full screen that never happened.
  if (!m_MenuWidgetActivated)
    mitkThrow() << "The layout cannot change while the editor of the render window is hidden. Bring the editor to the front first.";

  m_MenuWidget->SetFullScreen(fullScreen);
}

void QmitkRenderWindow::ActivateMenuWidget(bool state)
{
  if (nullptr == m_MenuWidget)
  {
    if (!state)
    {
      // Nothing to deactivate. Constructing the menu here would give the window
      // one for the rest of its life, which is all a hover needs to show it.
      m_MenuWidgetActivated = false;
      return;
    }

    m_MenuWidget = new QmitkRenderWindowMenu(this, m_Renderer);
    m_MenuWidget->SetLayoutIndex(m_LayoutIndex);
  }

  if (m_MenuWidgetActivated == state)
  {
    // no new state; nothing to do
    return;
  }

  m_MenuWidgetActivated = state;

  if (m_MenuWidgetActivated)
  {
    connect(m_MenuWidget, &QmitkRenderWindowMenu::LayoutDesignChanged, this, &QmitkRenderWindow::LayoutDesignChanged);
    connect(m_MenuWidget, &QmitkRenderWindowMenu::ResetView, this, &QmitkRenderWindow::ResetView);
    connect(m_MenuWidget, &QmitkRenderWindowMenu::CrosshairVisibilityChanged, this, &QmitkRenderWindow::CrosshairVisibilityChanged);
    connect(m_MenuWidget, &QmitkRenderWindowMenu::Crosshair3DVisibilityChanged, this, &QmitkRenderWindow::Crosshair3DVisibilityChanged);
    connect(m_MenuWidget, &QmitkRenderWindowMenu::CrosshairRotationModeChanged, this, &QmitkRenderWindow::CrosshairRotationModeChanged);
    connect(m_MenuWidget, &QmitkRenderWindowMenu::LightingModeChanged, this, &QmitkRenderWindow::LightingModeChanged);
    connect(m_MenuWidget, &QmitkRenderWindowMenu::LightingMenuAboutToShow, this, &QmitkRenderWindow::LightingMenuAboutToShow);
  }
  else
  {
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::LayoutDesignChanged, this, &QmitkRenderWindow::LayoutDesignChanged);
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::ResetView, this, &QmitkRenderWindow::ResetView);
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::CrosshairVisibilityChanged, this, &QmitkRenderWindow::CrosshairVisibilityChanged);
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::Crosshair3DVisibilityChanged, this, &QmitkRenderWindow::Crosshair3DVisibilityChanged);
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::CrosshairRotationModeChanged, this, &QmitkRenderWindow::CrosshairRotationModeChanged);
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::LightingModeChanged, this, &QmitkRenderWindow::LightingModeChanged);
    disconnect(m_MenuWidget, &QmitkRenderWindowMenu::LightingMenuAboutToShow, this, &QmitkRenderWindow::LightingMenuAboutToShow);

    m_MenuWidget->HideMenu();
  }
}

void QmitkRenderWindow::ShowOverlayMessage(bool show)
{
  m_GeometryViolationWarningOverlay->setVisible(show);
}

void QmitkRenderWindow::moveEvent(QMoveEvent *event)
{
  QVTKOpenGLNativeWidget::moveEvent(event);

  // after a move the overlays need to be positioned
  emit moved();
}

void QmitkRenderWindow::showEvent(QShowEvent *event)
{
  QVTKOpenGLNativeWidget::showEvent(event);

  mitk::RenderingManager::GetInstance()->SetRenderingSuspended(this->GetVtkRenderWindow(), false);

  // this singleshot is necessary to have the overlays positioned correctly after initial show
  // simple call of moved() is no use here!!
  QTimer::singleShot(0, this, SIGNAL(moved()));
}

void QmitkRenderWindow::hideEvent(QHideEvent *event)
{
  QVTKOpenGLNativeWidget::hideEvent(event);

  mitk::RenderingManager::GetInstance()->SetRenderingSuspended(this->GetVtkRenderWindow(), true);
}

bool QmitkRenderWindow::event(QEvent* e)
{
  // QWidget::event() drops the input of a disabled widget, but this override
  // and the one of QVTKOpenGLNativeWidget would handle it before.
  if (!this->isEnabled() && IsInputEvent(e->type()))
    return QWidget::event(e);

  mitk::InteractionEvent::Pointer mitkEvent = nullptr;
  mitk::Point2D mousePosition;
  bool updateStatusBar = false;
  switch (e->type())
  {
    case QEvent::TouchBegin:
      // Starting with Qt 6, using the touchpad on a MacBook for example results in mouse move events with the
      // left mouse button pressed. Hence, hovering over the 3-d render window will already result in rotating the
      // scene. In theory, this can be prevented by either disabling the WA_AcceptTouchEvents attribute for this widget
      // or by globally disabling the AA_SynthesizeMouseForUnhandledTouchEvents attribute for the whole application.
      // Yet, here we are as a last resort, acknowledging touch events just to reject them.
      return false;

    case QEvent::TouchCancel:
      return true;

    case QEvent::MouseMove:
    {
      auto me = static_cast<QMouseEvent *>(e);
      mousePosition = this->GetMousePosition(me);
      mitkEvent = mitk::MouseMoveEvent::New(m_Renderer, mousePosition, GetButtonState(me), GetModifiers(me));
      updateStatusBar = true;
      break;
    }
    case QEvent::MouseButtonPress:
    {
      auto me = static_cast<QMouseEvent *>(e);
      mitkEvent = mitk::MousePressEvent::New( m_Renderer, GetMousePosition(me), GetButtonState(me), GetModifiers(me), GetEventButton(me));
      break;
    }
    case QEvent::MouseButtonRelease:
    {
      auto me = static_cast<QMouseEvent *>(e);
      mitkEvent = mitk::MouseReleaseEvent::New( m_Renderer, GetMousePosition(me), GetButtonState(me), GetModifiers(me), GetEventButton(me));
      break;
    }
    case QEvent::MouseButtonDblClick:
    {
      auto me = static_cast<QMouseEvent *>(e);
      mitkEvent = mitk::MouseDoubleClickEvent::New( m_Renderer, GetMousePosition(me), GetButtonState(me), GetModifiers(me), GetEventButton(me));
      break;
    }
    case QEvent::Wheel:
    {
      // A wheel turn arrives as a series of steps. Let expensive mappers keep up until it rests.
      mitk::RenderingManager::GetInstance()->ContinueInteraction();

      auto we = static_cast<QWheelEvent *>(e);
      mousePosition = this->GetMousePosition(we);
      mitkEvent = mitk::MouseWheelEvent::New(m_Renderer, mousePosition, GetButtonState(we), GetModifiers(we), GetDelta(we));
      updateStatusBar = true;
      break;
    }
    case QEvent::KeyPress:
    {
      auto ke = static_cast<QKeyEvent*>(e);
      mitkEvent = mitk::InteractionKeyEvent::New(m_Renderer, GetKeyLetter(ke), GetModifiers(ke));
      break;
    }
    case QEvent::KeyRelease:
    {
      auto ke = static_cast<QKeyEvent*>(e);

      // X11 reports a held key as a stream of release/press pairs. Only a real release is of interest.
      if (!ke->isAutoRepeat())
        mitkEvent = mitk::InteractionKeyReleaseEvent::New(m_Renderer, GetKeyLetter(ke), GetModifiers(ke));

      break;
    }
    case QEvent::Resize:
    {
      if (nullptr != m_MenuWidget)
        m_MenuWidget->MoveWidgetToCorrectPos();
    }
    default:
    {
      break;
    }
  }

  if (mitkEvent != nullptr)
  {
    if (this->HandleEvent(mitkEvent.GetPointer())) {
      return m_ResendQtEvents ? false : true;
    }
  }

  // The status bar reads the position after VTK has handled the event, e.g. moved the camera
  // for a 3D wheel zoom.
  const bool handled = QVTKOpenGLNativeWidget::event(e);

  if (updateStatusBar)
  {
    this->UpdateStatusBar(mousePosition);
  }

  return handled;
}

void QmitkRenderWindow::enterEvent(QEnterEvent *e)
{
  auto internalEvent = mitk::InternalEvent::New(m_Renderer, nullptr, "EnterRenderWindow");
  this->HandleEvent(internalEvent);

  auto* baseRenderer = mitk::BaseRenderer::GetInstance(this->GetVtkRenderWindow());
  this->ShowOverlayMessage(!baseRenderer->GetReferenceGeometryAligned());

  // Deactivating the menu must outlast the hide() that switched it off;
  // otherwise the next hover brings a menu back that its owner disabled.
  if (nullptr != m_MenuWidget && m_MenuWidgetActivated)
    m_MenuWidget->ShowMenu();

  QVTKOpenGLNativeWidget::enterEvent(e);
}

void QmitkRenderWindow::leaveEvent(QEvent *e)
{
  auto statusBar = mitk::StatusBar::GetInstance();
  statusBar->DisplayGreyValueText("");

  auto internalEvent = mitk::InternalEvent::New(m_Renderer, nullptr, "LeaveRenderWindow");
  this->HandleEvent(internalEvent);

  this->ShowOverlayMessage(false);

  if (nullptr != m_MenuWidget)
    m_MenuWidget->HideMenu();

  QVTKOpenGLNativeWidget::leaveEvent(e);
}

void QmitkRenderWindow::resizeGL(int w, int h)
{
  QVTKOpenGLNativeWidget::resizeGL(w, h);
  mitk::RenderingManager::GetInstance()->ForceImmediateUpdate(renderWindow());
}

void QmitkRenderWindow::dragEnterEvent(QDragEnterEvent *event)
{
  if (event->mimeData()->hasFormat("application/x-mitk-datanodes"))
  {
    event->accept();
  }
}

void QmitkRenderWindow::dropEvent(QDropEvent *event)
{
  QList<mitk::DataNode *> dataNodeList = QmitkMimeTypes::ToDataNodePtrList(event->mimeData());
  if (!dataNodeList.empty())
  {
    std::vector dataNodes(dataNodeList.begin(), dataNodeList.end());
    emit NodesDropped(this, dataNodes);
  }
}

void QmitkRenderWindow::DeferredHideMenu()
{
  MITK_DEBUG << "QmitkRenderWindow::DeferredHideMenu";

  if (nullptr != m_MenuWidget)
  {
    m_MenuWidget->HideMenu();
  }
}

mitk::Point2D QmitkRenderWindow::GetMousePosition(QMouseEvent *me) const
{
  mitk::Point2D point;
  const auto scale = this->devicePixelRatioF();
  const auto position = me->position();
  point[0] = position.x()*scale;
  // We need to convert the y component, as the display and vtk have other definitions for the y direction
  point[1] = m_Renderer->GetSizeY() - position.y()*scale;
  return point;
}

mitk::Point2D QmitkRenderWindow::GetMousePosition(QWheelEvent *we) const
{
  mitk::Point2D point;
  const auto scale = this->devicePixelRatioF();
  const auto position = we->position();
  point[0] = position.x()*scale;
  // We need to convert the y component, as the display and vtk have other definitions for the y direction
  point[1] = m_Renderer->GetSizeY() - position.y()*scale;
  return point;
}

mitk::InteractionEvent::MouseButtons QmitkRenderWindow::GetEventButton(QMouseEvent *me) const
{
  mitk::InteractionEvent::MouseButtons eventButton;
  switch (me->button())
  {
  case Qt::LeftButton:
    eventButton = mitk::InteractionEvent::LeftMouseButton;
    break;
  case Qt::RightButton:
    eventButton = mitk::InteractionEvent::RightMouseButton;
    break;
  case Qt::MiddleButton:
    eventButton = mitk::InteractionEvent::MiddleMouseButton;
    break;
  default:
    eventButton = mitk::InteractionEvent::NoButton;
    break;
  }
  return eventButton;
}

mitk::InteractionEvent::MouseButtons QmitkRenderWindow::GetButtonState(QMouseEvent *me) const
{
  mitk::InteractionEvent::MouseButtons buttonState = mitk::InteractionEvent::NoButton;

  if (me->buttons() & Qt::LeftButton)
  {
    buttonState = buttonState | mitk::InteractionEvent::LeftMouseButton;
  }
  if (me->buttons() & Qt::RightButton)
  {
    buttonState = buttonState | mitk::InteractionEvent::RightMouseButton;
  }
  if (me->buttons() & Qt::MiddleButton)
  {
    buttonState = buttonState | mitk::InteractionEvent::MiddleMouseButton;
  }
  return buttonState;
}

mitk::InteractionEvent::ModifierKeys QmitkRenderWindow::GetModifiers(QInputEvent *me) const
{
  mitk::InteractionEvent::ModifierKeys modifiers = mitk::InteractionEvent::NoKey;

  if (me->modifiers() & Qt::ALT)
  {
    modifiers = modifiers | mitk::InteractionEvent::AltKey;
  }
  if (me->modifiers() & Qt::CTRL)
  {
    modifiers = modifiers | mitk::InteractionEvent::ControlKey;
  }
  if (me->modifiers() & Qt::SHIFT)
  {
    modifiers = modifiers | mitk::InteractionEvent::ShiftKey;
  }
  return modifiers;
}

mitk::InteractionEvent::ModifierKeys QmitkRenderWindow::GetModifiers(QKeyEvent *ke) const
{
  // Qt reports the modifier state of a modifier key's own press or release
  // inconsistently across platforms (after the event on Windows, before it on
  // X11). Excluding the key itself makes the modifiers consistently describe the
  // other modifier keys held, for the press as well as for the release.
  const auto modifiers = this->GetModifiers(static_cast<QInputEvent *>(ke));
  const auto ownModifier = GetOwnModifier(ke->key());

  return static_cast<mitk::InteractionEvent::ModifierKeys>(modifiers & ~ownModifier);
}

mitk::InteractionEvent::MouseButtons QmitkRenderWindow::GetButtonState(QWheelEvent *we) const
{
  mitk::InteractionEvent::MouseButtons buttonState = mitk::InteractionEvent::NoButton;

  if (we->buttons() & Qt::LeftButton)
  {
    buttonState = buttonState | mitk::InteractionEvent::LeftMouseButton;
  }
  if (we->buttons() & Qt::RightButton)
  {
    buttonState = buttonState | mitk::InteractionEvent::RightMouseButton;
  }
  if (we->buttons() & Qt::MiddleButton)
  {
    buttonState = buttonState | mitk::InteractionEvent::MiddleMouseButton;
  }
  return buttonState;
}

std::string QmitkRenderWindow::GetKeyLetter(QKeyEvent *ke) const
{
  // Converting Qt Key Event to string element.
  std::string key = "";
  int tkey = ke->key();
  if (tkey < 128)
  { // standard ascii letter
    key = (char)toupper(tkey);
  }
  else
  { // special keys
    switch (tkey)
    {
    case Qt::Key_Return:
      key = mitk::InteractionEvent::KeyReturn;
      break;
    case Qt::Key_Enter:
      key = mitk::InteractionEvent::KeyEnter;
      break;
    case Qt::Key_Escape:
      key = mitk::InteractionEvent::KeyEsc;
      break;
    case Qt::Key_Delete:
      key = mitk::InteractionEvent::KeyDelete;
      break;
    case Qt::Key_Backspace:
      key = mitk::InteractionEvent::KeyBackspace;
      break;
    case Qt::Key_Up:
      key = mitk::InteractionEvent::KeyArrowUp;
      break;
    case Qt::Key_Down:
      key = mitk::InteractionEvent::KeyArrowDown;
      break;
    case Qt::Key_Left:
      key = mitk::InteractionEvent::KeyArrowLeft;
      break;
    case Qt::Key_Right:
      key = mitk::InteractionEvent::KeyArrowRight;
      break;

    case Qt::Key_F1:
      key = mitk::InteractionEvent::KeyF1;
      break;
    case Qt::Key_F2:
      key = mitk::InteractionEvent::KeyF2;
      break;
    case Qt::Key_F3:
      key = mitk::InteractionEvent::KeyF3;
      break;
    case Qt::Key_F4:
      key = mitk::InteractionEvent::KeyF4;
      break;
    case Qt::Key_F5:
      key = mitk::InteractionEvent::KeyF5;
      break;
    case Qt::Key_F6:
      key = mitk::InteractionEvent::KeyF6;
      break;
    case Qt::Key_F7:
      key = mitk::InteractionEvent::KeyF7;
      break;
    case Qt::Key_F8:
      key = mitk::InteractionEvent::KeyF8;
      break;
    case Qt::Key_F9:
      key = mitk::InteractionEvent::KeyF9;
      break;
    case Qt::Key_F10:
      key = mitk::InteractionEvent::KeyF10;
      break;
    case Qt::Key_F11:
      key = mitk::InteractionEvent::KeyF11;
      break;
    case Qt::Key_F12:
      key = mitk::InteractionEvent::KeyF12;
      break;

    case Qt::Key_End:
      key = mitk::InteractionEvent::KeyEnd;
      break;
    case Qt::Key_Home:
      key = mitk::InteractionEvent::KeyPos1;
      break;
    case Qt::Key_Insert:
      key = mitk::InteractionEvent::KeyInsert;
      break;
    case Qt::Key_PageDown:
      key = mitk::InteractionEvent::KeyPageDown;
      break;
    case Qt::Key_PageUp:
      key = mitk::InteractionEvent::KeyPageUp;
      break;
    case Qt::Key_Space:
      key = mitk::InteractionEvent::KeySpace;
      break;

    case Qt::Key_Control:
      key = mitk::InteractionEvent::KeyControl;
      break;
    case Qt::Key_Shift:
      key = mitk::InteractionEvent::KeyShift;
      break;
    case Qt::Key_Alt:
      key = mitk::InteractionEvent::KeyAlt;
      break;
    }
  }
  return key;
}

int QmitkRenderWindow::GetDelta(QWheelEvent *we) const
{
  return we->angleDelta().y();
}

void QmitkRenderWindow::UpdateStatusBar(mitk::Point2D pointerPositionOnScreen)
{
  mitk::Point3D worldPosition;
  // The position is read from the last frame: a 2D camera follows a slice step only when the next
  // frame is prepared, and the 3D pick reads the depth of what was drawn.
  if (mitk::RenderingManager::GetInstance()->IsUpdateRequested(m_Renderer->GetRenderWindow()))
    m_Renderer->ForceImmediateUpdate();

  // The 3D pick leaves the position unset until the first frame.
  if (m_Renderer->GetRenderWindow()->GetNeverRendered())
    return;

  m_Renderer->DisplayToWorld(pointerPositionOnScreen, worldPosition);
  auto statusBar = mitk::StatusBar::GetInstance();
  statusBar->DisplayRendererInfo(worldPosition, m_Renderer->GetTime());
}
