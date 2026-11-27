/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRotationTestSupport_h
#define QmitkRotationTestSupport_h

#include <mitkBaseRenderer.h>
#include <mitkDispatcher.h>
#include <mitkDisplayActionEventBroadcast.h>
#include <mitkInteractionEvent.h>
#include <mitkMouseMoveEvent.h>
#include <mitkMousePressEvent.h>
#include <mitkMouseReleaseEvent.h>
#include <mitkPlaneGeometry.h>
#include <mitkSliceNavigationController.h>

#include <mitkTestingMacros.h>

#include <string>
#include <vector>

/**
 * The rotation drag of Core's display interaction, driven either through its actions on a broadcast of its own
 * (DragRotation; such a broadcast belongs to no editor and reaches every registered window) or through a
 * renderer's dispatcher (DispatchRotation), where every editor's broadcast reacts in its own interaction scheme.
 */
namespace QmitkRotationTest
{
  /** Exposes the rotation actions, which the state machine normally calls. */
  class RotatingBroadcast : public mitk::DisplayActionEventBroadcast
  {
  public:
    mitkClassMacro(RotatingBroadcast, mitk::DisplayActionEventBroadcast);
    itkFactorylessNewMacro(Self);

    using Superclass::CheckRotationPossible;
    using Superclass::Rotate;
  };

  /** A broadcast in Core's rotation scheme: a drag turns the grabbed line, and with 'coupled' every other line too. */
  inline RotatingBroadcast::Pointer MakeRotatingBroadcast(bool coupled)
  {
    auto broadcast = RotatingBroadcast::New();
    broadcast->SetEventConfig("DisplayConfigMITKBase.xml");
    broadcast->AddEventConfig("DisplayConfigRotation.xml");
    if (coupled)
    {
      broadcast->AddEventConfig("DisplayConfigActivateCoupling.xml");
    }
    return broadcast;
  }

  inline mitk::MouseMoveEvent::Pointer MoveTo(mitk::BaseRenderer* sender, const mitk::Point3D& world)
  {
    mitk::Point2D display;
    sender->WorldToDisplay(world, display);
    return mitk::MouseMoveEvent::New(sender, display, mitk::InteractionEvent::LeftMouseButton,
                                     mitk::InteractionEvent::NoKey);
  }

  /**
   * Grabs a line of 'sender' at 'grab' and drags it to each of 'drags' in turn (world points shown in 'sender'),
   * calling 'afterEachStep' with a description of the step after each.
   */
  template <typename Check>
  void DragRotation(RotatingBroadcast* broadcast, mitk::BaseRenderer* sender, const mitk::Point3D& grab,
                    const std::vector<mitk::Point3D>& drags, Check afterEachStep)
  {
    CPPUNIT_ASSERT_MESSAGE("Fixture: a line can be turned at the grab point",
                           broadcast->CheckRotationPossible(MoveTo(sender, grab)));
    for (std::size_t step = 0; step < drags.size(); ++step)
    {
      broadcast->Rotate(nullptr, MoveTo(sender, drags[step]));
      afterEachStep(" after drag step " + std::to_string(step + 1));
    }
  }

  /**
   * The same drag sent through the dispatcher of 'sender', as the application sends it: the pointer rests on
   * 'grab', the left button goes down there, moves to each of 'drags' in turn and is released. 'afterEachStep'
   * is called after each move with a description of the step.
   */
  template <typename Check>
  void DispatchRotation(mitk::BaseRenderer* sender, const mitk::Point3D& grab, const std::vector<mitk::Point3D>& drags,
                        Check afterEachStep)
  {
    const auto display = [sender](const mitk::Point3D& world)
    {
      mitk::Point2D point;
      sender->WorldToDisplay(world, point);
      return point;
    };
    auto* dispatcher = sender->GetDispatcher().GetPointer();
    dispatcher->ProcessEvent(mitk::MouseMoveEvent::New(sender, display(grab), mitk::InteractionEvent::NoButton,
                                                       mitk::InteractionEvent::NoKey));
    dispatcher->ProcessEvent(mitk::MousePressEvent::New(sender, display(grab), mitk::InteractionEvent::LeftMouseButton,
                                                        mitk::InteractionEvent::NoKey,
                                                        mitk::InteractionEvent::LeftMouseButton));
    for (std::size_t step = 0; step < drags.size(); ++step)
    {
      dispatcher->ProcessEvent(mitk::MouseMoveEvent::New(sender, display(drags[step]),
                                                         mitk::InteractionEvent::LeftMouseButton,
                                                         mitk::InteractionEvent::NoKey));
      afterEachStep(" after drag step " + std::to_string(step + 1));
    }
    dispatcher->ProcessEvent(mitk::MouseReleaseEvent::New(sender, display(drags.back()),
                                                          mitk::InteractionEvent::NoButton, mitk::InteractionEvent::NoKey,
                                                          mitk::InteractionEvent::LeftMouseButton));
  }

  /** The distance of 'point' from the plane 'controller' shows. */
  inline double DistanceFromShownPlane(mitk::SliceNavigationController* controller, const mitk::Point3D& point)
  {
    const auto* plane = controller->GetCurrentPlaneGeometry();
    CPPUNIT_ASSERT_MESSAGE("The window shows a plane", nullptr != plane);
    return plane->DistanceFromPlane(point);
  }
}

#endif
