/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRegistrationTimeSelection_h
#define mitkRegistrationTimeSelection_h

#include <mitkBaseData.h>
#include <mitkExceptionMacro.h>
#include <mitkTimeGeometry.h>

#include <optional>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief Thrown when a time point is given together with explicit time steps for both
   *        moving and target data, so that it would select nothing.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT AmbiguousTimeSelectionException : public Exception
  {
  public:
    mitkExceptionClassMacro(AmbiguousTimeSelectionException, Exception);
  };

  /** \brief Thrown when an explicit time step does not exist in its data. */
  class MITKMATCHPOINTREGISTRATION_EXPORT InvalidTimeStepException : public Exception
  {
  public:
    mitkExceptionClassMacro(InvalidTimeStepException, Exception);
  };

  /** \brief Thrown when data has no time step at the time point that selects its step. */
  class MITKMATCHPOINTREGISTRATION_EXPORT NoDataAtTimePointException : public Exception
  {
  public:
    mitkExceptionClassMacro(NoDataAtTimePointException, Exception);
  };

  /** \brief The time steps of moving and target data a registration run uses. */
  struct MITKMATCHPOINTREGISTRATION_EXPORT RegistrationTimeSteps
  {
    TimeStepType m_Moving = 0;
    TimeStepType m_Target = 0;
  };

  /**
   * \brief Selects the time step of moving and target data for a registration run.
   *
   * Registrations are 3D, so data with several time steps contributes one of them. Per data:
   * its explicit time step if given, else the step covering timePoint if given, else the step
   * covering selectedTimePoint.
   *
   * \param[in] moving The time geometry of the moving data.
   * \param[in] target The time geometry of the target data.
   * \param[in] movingTimeStep Explicit time step of the moving data.
   * \param[in] targetTimeStep Explicit time step of the target data.
   * \param[in] timePoint Time point for the data without an explicit time step.
   * \param[in] selectedTimePoint The time point selected in the application; used where neither
   *            an explicit time step nor timePoint is given.
   * \throw AmbiguousTimeSelectionException if timePoint comes with both explicit time steps.
   * \throw InvalidTimeStepException if an explicit time step does not exist in its data.
   * \throw NoDataAtTimePointException if data has no time step at the time point that selects it.
   */
  MITKMATCHPOINTREGISTRATION_EXPORT RegistrationTimeSteps SelectRegistrationTimeSteps(
    const TimeGeometry& moving,
    const TimeGeometry& target,
    std::optional<TimeStepType> movingTimeStep,
    std::optional<TimeStepType> targetTimeStep,
    std::optional<TimePointType> timePoint,
    TimePointType selectedTimePoint);

  /**
   * \brief Selects the time step of a mask for the selected time step of its image: the step of
   *        the mask that covers the time point at which the image's step starts.
   *
   * A step without start, as the single step of static data has, covers every time point;
   * the mask then uses its step covering timePoint.
   *
   * \param[in] image The time geometry of the image the mask belongs to.
   * \param[in] imageTimeStep The selected time step of the image.
   * \param[in] mask The time geometry of the mask.
   * \param[in] timePoint The time point of the run, as SelectRegistrationTimeSteps() uses it.
   * \throw InvalidTimeStepException if imageTimeStep does not exist in the image.
   * \throw NoDataAtTimePointException if the mask has no time step at the time point.
   */
  MITKMATCHPOINTREGISTRATION_EXPORT TimeStepType SelectMaskTimeStep(const TimeGeometry& image,
                                                                    TimeStepType imageTimeStep,
                                                                    const TimeGeometry& mask,
                                                                    TimePointType timePoint);

  /**
   * \brief The data of one time step of registration input, as a registration algorithm takes it.
   *
   * Images without a fourth dimension are returned as they are; of other images, the volume of
   * the time step, also if it is their only one. Point sets with a single time step are returned
   * as they are; of other point sets, a point set with the points of the time step as its only
   * step, in world coordinates with an identity geometry.
   *
   * \param[in] data An image or a point set.
   * \param[in] timeStep The time step to select.
   * \throw InvalidTimeStepException if the data has no such time step.
   * \throw mitk::Exception if the data is neither image nor point set.
   */
  MITKMATCHPOINTREGISTRATION_EXPORT BaseData::ConstPointer SelectRegistrationTimeStepData(const BaseData& data,
                                                                                         TimeStepType timeStep);
}

#endif
