/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkDispatcherTestSupport_h
#define QmitkDispatcherTestSupport_h

#include <mitkBaseRenderer.h>
#include <mitkDispatcher.h>
#include <mitkInteractionEvent.h>
#include <mitkInteractionKeyEvent.h>
#include <mitkMouseMoveEvent.h>
#include <mitkMousePressEvent.h>
#include <mitkMouseReleaseEvent.h>
#include <mitkMouseWheelEvent.h>

/**
 * Mouse and key input sent through a renderer's dispatcher, the way the application sends it, so the
 * interaction configuration and the state machines of the observers are part of a test.
 * Positions are display coordinates of the renderer.
 */
namespace QmitkDispatcherTest
{
  /** A drag upwards; with the default configuration a right drag this way zooms in. */
  inline mitk::Vector2D Up()
  {
    mitk::Vector2D up;
    up[0] = 0.0;
    up[1] = 40.0;
    return up;
  }

  /** A drag to the right. */
  inline mitk::Vector2D Right()
  {
    mitk::Vector2D right;
    right[0] = 30.0;
    right[1] = 0.0;
    return right;
  }

  /** A left click at 'at'. */
  inline void Click(mitk::BaseRenderer* renderer, const mitk::Point2D& at)
  {
    auto* dispatcher = renderer->GetDispatcher().GetPointer();
    dispatcher->ProcessEvent(mitk::MousePressEvent::New(renderer, at, mitk::InteractionEvent::LeftMouseButton,
                                                        mitk::InteractionEvent::NoKey,
                                                        mitk::InteractionEvent::LeftMouseButton));
    dispatcher->ProcessEvent(mitk::MouseReleaseEvent::New(renderer, at, mitk::InteractionEvent::NoButton,
                                                          mitk::InteractionEvent::NoKey,
                                                          mitk::InteractionEvent::LeftMouseButton));
  }

  /** A wheel step of 'delta' (120 is one notch) at 'at'. */
  inline void Wheel(mitk::BaseRenderer* renderer, const mitk::Point2D& at, int delta)
  {
    renderer->GetDispatcher()->ProcessEvent(mitk::MouseWheelEvent::New(renderer, at, mitk::InteractionEvent::NoButton,
                                                                       mitk::InteractionEvent::NoKey, delta));
  }

  /** A drag with 'button' from 'from' by 'by', in four moves. */
  inline void Drag(mitk::BaseRenderer* renderer, mitk::InteractionEvent::MouseButtons button,
                   const mitk::Point2D& from, const mitk::Vector2D& by)
  {
    auto* dispatcher = renderer->GetDispatcher().GetPointer();
    dispatcher->ProcessEvent(mitk::MousePressEvent::New(renderer, from, button, mitk::InteractionEvent::NoKey, button));
    mitk::Point2D at = from;
    for (int step = 1; step <= 4; ++step)
    {
      at = from + by * (step / 4.0);
      dispatcher->ProcessEvent(mitk::MouseMoveEvent::New(renderer, at, button, mitk::InteractionEvent::NoKey));
    }
    dispatcher->ProcessEvent(mitk::MouseReleaseEvent::New(renderer, at, mitk::InteractionEvent::NoButton,
                                                          mitk::InteractionEvent::NoKey, button));
  }

  /** A press of 'key' (an mitk::InteractionEvent key constant) while the renderer has the focus. */
  inline void Key(mitk::BaseRenderer* renderer, const std::string& key)
  {
    renderer->GetDispatcher()->ProcessEvent(mitk::InteractionKeyEvent::New(renderer, key, mitk::InteractionEvent::NoKey));
  }
}

#endif
