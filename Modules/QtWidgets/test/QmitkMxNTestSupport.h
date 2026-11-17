/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNTestSupport_h
#define QmitkMxNTestSupport_h

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>

#include <mitkBaseGeometry.h>
#include <mitkBaseRenderer.h>
#include <mitkGlobalPosition.h>
#include <mitkInteractionEvent.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStepper.h>

#include <mitkTestingMacros.h>

#include <algorithm>
#include <string>
#include <utility>

/** Helpers shared by the MxN editor's test suites. */
namespace QmitkMxNTest
{
  /** The id of the editor's cell 'index' as SetLayout creates it. */
  inline QString CellId(std::size_t index, const QString& editorName = QStringLiteral("mxn"))
  {
    return editorName + QStringLiteral("__widget") + QString::number(index);
  }

  inline mitk::BaseRenderer* Renderer(const QmitkMxNMultiWidget& editor, std::size_t index)
  {
    const auto cell = editor.GetRenderWindowWidget(CellId(index, editor.GetMultiWidgetName()));
    CPPUNIT_ASSERT(nullptr != cell);
    return mitk::BaseRenderer::GetInstance(cell->GetRenderWindow()->GetVtkRenderWindow());
  }

  inline mitk::Stepper* SliceStepper(const QmitkMxNMultiWidget& editor, std::size_t index)
  {
    auto* stepper = Renderer(editor, index)->GetSliceNavigationController()->GetStepper();
    CPPUNIT_ASSERT(nullptr != stepper);
    return stepper;
  }

  /** Fire a display action event from 'sender' through the editor's broadcast, as an interaction would. */
  template <typename TDisplayEvent, typename... TArgs>
  void Fire(QmitkMxNMultiWidget& editor, mitk::BaseRenderer* sender, TArgs&&... args)
  {
    auto interactionEvent = mitk::InteractionEvent::New(sender);
    editor.GetInteractionEventHandler()->InvokeEvent(TDisplayEvent(interactionEvent, std::forward<TArgs>(args)...));
  }

  /**
   * Put the application's global position, cut point and cursor, at the centre of 'geometry'.
   *
   * New cells show the global position, which lives as long as the rendering manager, i.e. for
   * every test of a process; a suite whose cells must show its own data sets it first.
   */
  inline void SetGlobalPositionInto(const mitk::BaseGeometry* geometry)
  {
    CPPUNIT_ASSERT(nullptr != geometry);
    const auto centre = geometry->GetCenter();
    mitk::RenderingManager::GetInstance()->GetGlobalPosition()->Set(centre, centre);
  }

  /** Take every cell out of 'global' on slice and crosshair: each becomes a group of one. */
  inline void UnlinkFromGlobal(QmitkMxNMultiWidget& editor)
  {
    for (const auto& descriptor : editor.ListWindowDescriptors())
    {
      editor.ClearSyncLink(descriptor.id, QmitkMxNSyncDimension::Slice);
      editor.ClearSyncLink(descriptor.id, QmitkMxNSyncDimension::Crosshair);
    }
  }

  /** The displayed slice of 'renderer' through 'point', by Core's slice selection, clamped. */
  inline unsigned int DisplayedSliceThrough(mitk::BaseRenderer* renderer, const mitk::Point3D& point)
  {
    auto* controller = renderer->GetSliceNavigationController();
    const unsigned int last = controller->GetStepper()->GetSteps() - 1;
    const unsigned int slice =
      std::min(mitk::SliceNavigationHelper::SelectSliceByPoint(controller->GetCreatedWorldGeometry(), point), last);
    return mitk::SliceNavigationHelper::IsDisplayedSliceInverted(renderer) ? last - slice : slice;
  }

  /** The displayed slice index of 'renderer': the one the navigator shows and slice offsets count. */
  inline unsigned int ShownSlice(mitk::BaseRenderer* renderer)
  {
    const auto* stepper = renderer->GetSliceNavigationController()->GetStepper();
    const unsigned int last = stepper->GetSteps() - 1;
    return mitk::SliceNavigationHelper::IsDisplayedSliceInverted(renderer) ? last - stepper->GetPos()
                                                                          : stepper->GetPos();
  }

  /**
   * Every cell shows its groups' values: a cell that shows slices of its slice group is on the
   * slice its projection selects (parked at an edge slice where it must), and every cell's
   * crosshair point is its crosshair group's cursor.
   */
  inline void AssertGroupInvariant(const QmitkMxNMultiWidget& editor)
  {
    for (const auto& descriptor : editor.ListWindowDescriptors())
    {
      const auto cell = editor.GetRenderWindowWidget(descriptor.id);
      CPPUNIT_ASSERT(nullptr != cell);
      const std::string where = " of window " + descriptor.id.toStdString();

      const auto projection = editor.GetSliceProjection(descriptor.id);
      if (projection.has_value())
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE("The slice the group's cut point selects" + where, projection->stepperPosition,
                                     cell->GetSliceNavigationController()->GetStepper()->GetPos());
      }

      const auto cursor = editor.GetSelectedPosition(mitk::SelectedPositionScope::Window, descriptor.id);
      CPPUNIT_ASSERT_MESSAGE("The crosshair point is the group's cursor" + where, cursor == cell->GetCrosshairPosition());
    }
  }
}

#endif
