/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/


#ifndef mitkPointSetMappingHelper_h
#define mitkPointSetMappingHelper_h

#include <mapRegistrationBase.h>
#include <mitkPointSet.h>

#include <mitkMAPRegistrationWrapper.h>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{

  /**
   * \brief Namespace providing helper functions for mapping MITK point sets using MatchPoint registrations.
   *
   * \sa mitk::ImageMappingHelper, mitk::MAPRegistrationWrapper
   */
  namespace PointSetMappingHelper
  {
    /** \brief MatchPoint registration base type. */
    typedef ::map::core::RegistrationBase RegistrationType;
    /** \brief MITK wrapper type for MatchPoint registrations. */
    typedef ::mitk::MAPRegistrationWrapper MITKRegistrationType;

    /**
     * \brief Converts an MITK point set to the MatchPoint internal point set type.
     *
     * \param[in] mitkSet Pointer to the ITK point set data underlying the MITK PointSet.
     * \return Smart pointer to the converted MatchPoint internal point set.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT ::map::core::continuous::Elements<3>::InternalPointSetType::Pointer ConvertPointSetMITKtoMAP(const mitk::PointSet::DataType* mitkSet);

    /**
     * \brief Converts one time step of an MITK point set to the MatchPoint internal point set type, in
     *        world coordinates.
     *
     * The ITK point set of a PointSet stores its points in index coordinates of the time step's
     * geometry; registrations map world coordinates. The points keep their ids.
     *
     * \param[in] pointSet The point set to convert.
     * \param[in] timeStep The time step to convert.
     * \return Smart pointer to the converted MatchPoint internal point set.
     * \throw map::core::ExceptionObject if \p pointSet is null or has no time step \p timeStep.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT ::map::core::continuous::Elements<3>::InternalPointSetType::Pointer ConvertPointSetMITKtoMAP(const mitk::PointSet* pointSet, TimeStepType timeStep);

    /**
     * \brief Maps a given input point set using a MatchPoint registration.
     *
     * The points are mapped in world coordinates, each time step's points through that step's
     * geometry, and keep their ids.
     *
     * \param[in] input Point set that should be mapped.
     * \param[in] registration Pointer to the MatchPoint registration to use.
     * \param[in] timeStep The time step to map (TIMESTEP_INVALID, the default, maps all time steps).
     *            Other time steps are copied unmodified.
     * \param[in] throwOnMappingError If true, throws an exception when a point cannot be mapped.
     *            If false, unmappable points are transferred without mapping and tagged with \p errorPointValue.
     * \param[in] errorPointValue Point data value assigned to unmappable points (when not throwing).
     * \return Smart pointer to the resulting mapped point set.
     * \pre \p input must be valid.
     * \pre \p registration must be valid.
     * \pre \p timeStep must be a valid time step of \p input or TIMESTEP_INVALID.
     * \pre Dimensionality of the registration must match the point set (3D).
     */
    MITKMATCHPOINTREGISTRATION_EXPORT ::mitk::PointSet::Pointer map(const ::mitk::PointSet* input, const RegistrationType* registration,
      ::mitk::TimeStepType timeStep = ::mitk::TIMESTEP_INVALID,
      bool throwOnMappingError = true, const ::mitk::PointSet::PointDataType& errorPointValue = ::mitk::PointSet::PointDataType());

    /**
     * \brief Maps a given input point set using a MITK registration wrapper.
     * \overload
     */
    MITKMATCHPOINTREGISTRATION_EXPORT ::mitk::PointSet::Pointer map(const ::mitk::PointSet* input, const MITKRegistrationType* registration,
      ::mitk::TimeStepType timeStep = ::mitk::TIMESTEP_INVALID,
      bool throwOnMappingError = true, const ::mitk::PointSet::PointDataType& errorPointValue = ::mitk::PointSet::PointDataType());
  }

}

#endif
