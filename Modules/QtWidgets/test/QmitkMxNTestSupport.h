/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNTestSupport_h
#define QmitkMxNTestSupport_h

#include <QmitkIconTheme.h>
#include <QmitkMxN3DCamera.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>

#include <QApplication>

#include <mitkBaseGeometry.h>
#include <mitkBaseRenderer.h>
#include <mitkCameraController.h>
#include <mitkGlobalPosition.h>
#include <mitkInteractionEvent.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkSliceNavigationHelper.h>
#include <mitkStepper.h>

#include <mitkTestingMacros.h>

#include <vtkCamera.h>
#include <vtkCommand.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <variant>

/** Helpers shared by the MxN editor's test suites. */
namespace QmitkMxNTest
{
  /**
   * Applies an application style sheet as the Workbench's style manager does, so the icon
   * theme reads its colors from it, and restores the unstyled application on destruction.
   */
  struct ScopedStyleSheet
  {
    explicit ScopedStyleSheet(const QString& styleSheet)
    {
      qApp->setStyleSheet(styleSheet);
      QmitkIconTheme::Refresh();
    }

    ~ScopedStyleSheet()
    {
      qApp->setStyleSheet(QString());
      QmitkIconTheme::Refresh();
    }

    ScopedStyleSheet(const ScopedStyleSheet&) = delete;
    ScopedStyleSheet& operator=(const ScopedStyleSheet&) = delete;
  };

  /** A style sheet that declares only the icon color, as the Workbench style sheets do. */
  inline QString IconColorStyleSheet(const QString& color)
  {
    return QStringLiteral("/*\n  iconColor = %1\n*/\n").arg(color);
  }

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

  /** A camera gesture in a 3D cell as its interactor style reports it, with 'move' as the camera change. */
  template <typename Move>
  void ThreeDGesture(mitk::BaseRenderer* renderer, Move move)
  {
    auto* interactor = renderer->GetRenderWindow()->GetInteractor();
    auto* style = nullptr != interactor ? QmitkMxN3DInteractorStyle::SafeDownCast(interactor->GetInteractorStyle())
                                        : nullptr;
    CPPUNIT_ASSERT_MESSAGE("A 3D cell has the MxN interactor style", nullptr != style);
    style->InvokeEvent(vtkCommand::StartInteractionEvent);
    move(renderer->GetVtkRenderer()->GetActiveCamera());
    style->InvokeEvent(vtkCommand::EndInteractionEvent);
  }

  /**
   * Put the application's global position, cut point and cursor, at the center of 'geometry'.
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

  /** The group 'id' is linked to on 'dimension'; empty when it is not linked. */
  inline std::string GroupOf(const QmitkMxNMultiWidget& editor, const QString& id, QmitkMxNSyncDimension dimension)
  {
    const auto link = editor.GetSyncLink(id, dimension);
    return link.has_value() ? link->group : std::string();
  }

  /**
   * 2D windows that assume one plane turn together. A pan is applied in the axes of each 2D
   * window's own plane, so 2D windows sharing a pan group only stay consistent while they show
   * one plane. A slice offset counts the slices of each window's own plane: windows of one plane
   * in one slice group at different offsets form a stack of neighbouring slices, which only
   * stays one while they turn together. Such windows must share an orientation group.
   */
  inline void AssertSharedPlanesTurnTogether(const QmitkMxNMultiWidget& editor, const std::string& where)
  {
    using Dimension = QmitkMxNSyncDimension;
    const auto descriptors = editor.ListWindowDescriptors();
    for (std::size_t a = 0; a < descriptors.size(); ++a)
    {
      for (std::size_t b = a + 1; b < descriptors.size(); ++b)
      {
        const auto& idA = descriptors[a].id;
        const auto& idB = descriptors[b].id;
        if (QmitkMxNMultiWidget::RenderMode::TwoD != editor.GetRenderMode(idA)
            || QmitkMxNMultiWidget::RenderMode::TwoD != editor.GetRenderMode(idB))
        {
          continue;
        }

        const auto panA = GroupOf(editor, idA, Dimension::Pan);
        const bool sharePan = !panA.empty() && panA == GroupOf(editor, idB, Dimension::Pan);
        const auto sliceA = editor.GetSyncLink(idA, Dimension::Slice);
        const auto sliceB = editor.GetSyncLink(idB, Dimension::Slice);
        const bool stacked = sliceA.has_value() && sliceB.has_value() && sliceA->group == sliceB->group
                             && std::get<int>(sliceA->offset) != std::get<int>(sliceB->offset)
                             && editor.GetViewDirection(idA) == editor.GetViewDirection(idB);
        if (!sharePan && !stacked)
        {
          continue;
        }

        const auto orientationA = GroupOf(editor, idA, Dimension::Orientation);
        CPPUNIT_ASSERT_MESSAGE("Windows " + std::to_string(a) + " and " + std::to_string(b)
                                 + " share one orientation group" + where,
                               !orientationA.empty() && orientationA == GroupOf(editor, idB, Dimension::Orientation));
      }
    }
  }

  /**
   * Every cell shows its groups' values: a cell that shows slices of its slice group is on the
   * slice its projection selects (parked at an edge slice where it must; a slice-locked cell
   * keeps its own), every cell's
   * crosshair point is its crosshair group's cursor, and every cell shows its zoom and pan
   * groups' values or, where a 2D cell cannot (its zoom-out limit, its panning range), the
   * nearest view it can.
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

      const auto camera = editor.GetCameraProjection(descriptor.id);
      if (!camera.has_value())
      {
        continue;
      }
      // A 2D cell that cannot show a value shows the nearest view Core's own constraints allow,
      // checked against Core rather than against the editor's account of it.
      auto* renderer = cell->GetRenderWindow()->GetRenderer();
      auto* controller = renderer->GetCameraController();
      const bool twoD = mitk::BaseRenderer::Standard2D == renderer->GetMapperID();
      const bool constrained = twoD && renderer->GetConstrainZoomingAndPanning();
      if (camera->requestedHalfHeight > 0.0)
      {
        const double expected = constrained ? std::min(camera->requestedHalfHeight, controller->ComputeMaxParallelScale())
                                            : camera->requestedHalfHeight;
        CPPUNIT_ASSERT_MESSAGE("The zoom group's half-height" + where + ": asked " + std::to_string(camera->requestedHalfHeight)
                                 + ", expected " + std::to_string(expected) + ", shown "
                                 + std::to_string(camera->shownHalfHeight),
                               std::abs(camera->shownHalfHeight - expected) <= 1e-6 * camera->requestedHalfHeight);
      }
      if (twoD && camera->requestedPosition.has_value())
      {
        const auto expected = constrained ? controller->ComputeConstrainedCameraPosition(
                                              *camera->requestedPosition,
                                              renderer->GetVtkRenderer()->GetActiveCamera()->GetParallelScale())
                                          : *camera->requestedPosition;
        CPPUNIT_ASSERT_MESSAGE("The pan group's position" + where + ", or the nearest one the cell can pan to",
                               (expected - controller->GetCameraPositionOnPlane()).GetNorm() <= 1e-6);
      }
    }
  }
}

#endif
