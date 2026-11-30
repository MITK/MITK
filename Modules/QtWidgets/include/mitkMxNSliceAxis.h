/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMxNSliceAxis_h
#define mitkMxNSliceAxis_h

#include <MitkQtWidgetsExports.h>

#include <mitkPoint.h>
#include <mitkVector.h>

#include <optional>
#include <vector>

namespace mitk
{
  class BaseRenderer;

  /**
   * \brief Where a 2D window of the MxN editor shows a slice group's cut point.
   *
   * A member of a slice group shows the slice nearest to the group's cut point,
   * moved by the member's offset (in displayed slices). When that slice lies
   * outside the member's stack, the member shows its edge slice instead: it is
   * parked.
   */
  struct MxNSliceProjection
  {
    /** \brief The stepper position the cut point plus the offset selects, unclamped. */
    long unclampedPosition = 0;

    /** \brief The stepper position the window shows: 'unclampedPosition' clamped to the stack. */
    unsigned int stepperPosition = 0;

    /** \brief Whether the cut point plus the offset lies outside the stack. */
    bool parked = false;

    /** \brief While parked: whether it lies past the last displayed slice (else before the first). */
    bool pastLastSlice = false;

    /** \brief While parked: how far it lies outside, along the window's normal, in mm. */
    double distanceMm = 0.0;
  };

  /**
   * \brief The slices a 2D window steps through, as positions along its normal.
   *
   * The MxN editor relates a slice group's cut point to each member's slices
   * through this one definition: the projection that shows the cut point, its
   * inverse that turns a slice the window was moved to back into a cut point,
   * and the parking of a member that cannot show it. Slice offsets count
   * displayed slices (see mitk::SliceNavigationHelper::IsDisplayedSliceInverted),
   * so a positive offset shows a later displayed slice whichever way the
   * window's stepper runs.
   *
   * Positions outside the stack are extrapolated with the spacing of the edge
   * slices, so the projection can tell how far a parked member is off.
   */
  class MITKQTWIDGETS_EXPORT MxNSliceAxis
  {
  public:
    /**
     * \brief The slice axis of 'renderer' at the selected time point; empty while
     *        the renderer has no sliced world geometry (not set up yet, or no slices).
     */
    static std::optional<MxNSliceAxis> Of(mitk::BaseRenderer* renderer);

    /** \brief The unit normal, pointing towards increasing stepper positions. */
    const mitk::Vector3D& GetNormal() const;

    unsigned int GetSteps() const;

    /** \brief Whether the displayed slice index runs opposite to the stepper position. */
    bool IsDisplayInverted() const;

    /** \brief The position of 'point' along the normal, measured from the first slice. */
    double Coordinate(const mitk::Point3D& point) const;

    /** \brief The coordinate of the slice at 'stepperPosition', also outside the stack. */
    double SliceCoordinate(long stepperPosition) const;

    /** \brief The stepper position of the slice nearest to 'coordinate', also outside the stack. */
    long NearestSlice(double coordinate) const;

    /** \brief An offset in displayed slices as an offset in stepper positions. */
    long StepperOffset(int displayedOffset) const;

    /** \brief Where the window shows 'cutPoint' with the offset 'displayedOffset'. */
    MxNSliceProjection Project(const mitk::Point3D& cutPoint, int displayedOffset) const;

    /**
     * \brief The cut point for which the window, with the offset 'displayedOffset', shows the
     *        slice at 'stepperPosition' (which may lie outside the stack).
     *
     * The result is 'cutPoint' moved along the normal onto that slice minus the offset; its
     * components across the normal stay.
     */
    mitk::Point3D CutPointForSlice(const mitk::Point3D& cutPoint, long stepperPosition, int displayedOffset) const;

    /**
     * \brief The cut point for which the window, with the offset 'displayedOffset', shows the
     *        slice through 'point': 'point' moved back by the offset along the normal.
     *
     * Without an offset this is 'point' itself, so a click leaves the cut point exactly where
     * it was picked.
     */
    mitk::Point3D CutPointShowing(const mitk::Point3D& point, int displayedOffset) const;

  private:
    MxNSliceAxis() = default;

    mitk::Point3D m_Origin;
    mitk::Vector3D m_Normal;
    unsigned int m_Steps = 0;
    bool m_DisplayInverted = false;
    bool m_EvenlySpaced = true;
    double m_Spacing = 1.0;
    /** Slice coordinates of an unevenly spaced stack; empty for an evenly spaced one. */
    std::vector<double> m_SliceCoordinates;
  };
}

#endif
