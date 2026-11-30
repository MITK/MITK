/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRenderWindowPartHelper_h
#define mitkRenderWindowPartHelper_h

#include <org_mitk_gui_common_Export.h>

namespace mitk
{
  class TimeGeometry;
  struct IRenderWindowPart;

  /**
   * \brief Helper functions related to IRenderWindowPart geometry alignment.
   */
  namespace RenderWindowPartHelper
  {
    /**
     * \brief Test if the render windows of the given part are aligned with the given time geometry.
     *
     * The test applies to parts with coupled render windows only, which share the world
     * geometry they were initialized with. That world geometry counts as aligned if it is
     * on the voxel grid of the given time geometry at the time point of the render windows,
     * clamped to its valid time steps, whatever the extents of both (see
     * BaseRendererHelper::IsRendererGeometryAlignedWithGeometry). Every slice then passes
     * through the voxel centers of the given geometry.
     *
     * The function returns true whenever there is nothing to check: no part, no geometry,
     * a part with decoupled render windows (each renderer tracks its own alignment, see
     * BaseRenderer::GetReferenceGeometryAligned), no 3D render window, or no world
     * geometry yet.
     *
     * \note The test is anchored to the world geometry the render windows slice, not to the
     *       orientation of the individual planes. Rotating the planes with the crosshair or
     *       reorienting them via SliceNavigationController::ReorientSlices leaves that world
     *       geometry untouched, so oblique slices of the given geometry count as aligned.
     *       This is deliberate: placing data on a tilted slice stays possible for users who
     *       ask for it.
     *
     * \param[in] renderWindowPart  The render window part whose world geometry is compared. May be nullptr.
     * \param[in] timeGeometry      The time geometry to compare against. May be nullptr.
     * \return False if the part has coupled render windows whose world geometry is not on the
     *         voxel grid of the given time geometry; true otherwise.
     * \throw mitk::NoTimeStepsException  If the time geometry has no time steps.
     */
    MITK_GUI_COMMON_PLUGIN bool IsRenderWindowPartAlignedWithGeometry(const IRenderWindowPart* renderWindowPart, const TimeGeometry* timeGeometry);

    /**
     * \brief Test if the given time geometry lies inside the world geometry the coupled render
     *        windows of the given part slice.
     *
     * Unlike IsRenderWindowPartAlignedWithGeometry, this compares extents, not voxel grids:
     * the bounding box of the given time geometry at the time point of the render windows,
     * clamped to its valid time steps, in world coordinates and whatever the order and sign
     * of its axes, must lie inside the one of the render windows' world geometry,
     * up to NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION in mm. Then every
     * part of the given geometry can be reached by navigating the render windows.
     *
     * Returns true whenever there is nothing to check, under the same conditions as
     * IsRenderWindowPartAlignedWithGeometry.
     *
     * \param[in] renderWindowPart  The render window part whose world geometry is compared. May be nullptr.
     * \param[in] timeGeometry      The time geometry to test. May be nullptr.
     * \return False if the part has coupled render windows whose world geometry does not
     *         contain the given time geometry; true otherwise.
     * \throw mitk::NoTimeStepsException  If the time geometry has no time steps.
     */
    MITK_GUI_COMMON_PLUGIN bool IsGeometryInsideRenderWindowPart(const IRenderWindowPart* renderWindowPart, const TimeGeometry* timeGeometry);

  } // namespace RenderWindowPartHelper
} // namespace mitk

#endif
