/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkBaseRendererHelper_h
#define mitkBaseRendererHelper_h

#include <mitkBaseRenderer.h>
#include <mitkTimeGeometry.h>

namespace mitk
{
  /**
   * \brief Helper functions related to BaseRenderer geometry alignment.
   */
  namespace BaseRendererHelper
  {
    /**
     * \brief Test if the given time geometry aligns with the world geometry the given base
     *        renderer was initialized with.
     *
     * The function compares the input world geometry of the renderer's slice navigation
     * controller, at the time selected in the global time navigation controller (the one the
     * displayed slices are built from), with the given time geometry at the renderer's time
     * point. Time steps are clamped to the valid time steps of each geometry. They count as
     * aligned if they are on the same voxel grid (see IsSameVoxelGrid), which ignores the view
     * direction of the renderer and the extents of both geometries.
     *
     * If the given time geometry is nullptr, the function returns true, since nullptr
     * implies that no requirements on the geometry exist.
     *
     * \note Rotating the slices with the crosshair or reorienting them via
     *       SliceNavigationController::ReorientSlices leaves the input world geometry
     *       untouched, so oblique slices of the given geometry count as aligned.
     *
     * \param[in] renderer      The base renderer whose world geometry is compared.
     * \param[in] timeGeometry  The time geometry to compare against. May be nullptr.
     * \return False if there is no renderer or the renderer has no input world geometry. True if
     *         the geometries are aligned or if timeGeometry is nullptr, false otherwise.
     * \throw mitk::NoTimeStepsException  If the time geometry has no time steps.
     */
    MITKCORE_EXPORT bool IsRendererGeometryAlignedWithGeometry(BaseRenderer* renderer, const TimeGeometry* timeGeometry);

  } // namespace BaseRendererHelper
} // namespace mitk

#endif
