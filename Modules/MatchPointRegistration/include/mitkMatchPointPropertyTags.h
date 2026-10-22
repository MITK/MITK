/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMatchPointPropertyTags_h
#define mitkMatchPointPropertyTags_h

// MITK
#include <MitkMatchPointRegistrationExports.h>

/**
 * \brief Property tag constants used by the MatchPoint registration framework in MITK.
 *
 * These string constants define the property keys that are attached to DataNode and BaseData
 * objects to store MatchPoint-related metadata such as registration algorithm UIDs,
 * input data references, mapping parameters, and unique identifiers.
 *
 * \sa mitk::MAPRegistrationWrapper, mitk::MITKRegistrationHelper
 */
namespace mitk
{
  /** \brief Property key storing the UID of the algorithm that was used to determine a registration. */
  const char* const Prop_RegAlgUsed = "matchpoint.Registration.Algorithm.UID";
  /** \brief Prefix of the property keys storing the parameter values of the run that determined a
   * registration: "<prefix>.<parameter name>". Persisted in .mapr files with their property type;
   * names with characters other than letters, digits, '-' and ' ' are not persisted. */
  const char* const Prop_RegAlgParameters = "matchpoint.Registration.Algorithm.Parameter";
  /** \brief Property key storing the UID(s) of the data object(s) used as target for determining the registration.
   *
   * \deprecated RegistrationTargetDataRelationRule keeps the relation. The property is still
   * written next to it for older readers and will be removed. */
  const char* const Prop_RegAlgTargetData = "matchpoint.Registration.Algorithm.UsedData.target";
  /** \brief Property key storing the UID(s) of the data object(s) used as moving objects for determining the registration.
   *
   * \deprecated RegistrationMovingDataRelationRule keeps the relation. The property is still
   * written next to it for older readers and will be removed. */
  const char* const Prop_RegAlgMovingData = "matchpoint.Registration.Algorithm.UsedData.moving";
  /** \brief Property key storing the UID of the registration instance.
   *
   * \deprecated On mapped data, as relation to the registration used for the mapping:
   * MappingRegistrationRelationRule keeps that relation. The property is still written next to
   * it for older readers and will be removed. */
  const char* const Prop_RegUID = "matchpoint.Registration.UID";
  /** \brief Property key for the input section that specifies what was mapped. */
  const char* const Prop_MappingInput = "matchpoint.Mapping.Input";
  /** \brief Property key storing the UID of the data object that was mapped (the source) by
   * the specified registration to generate the current instance.
   *
   * \deprecated MappingInputRelationRule keeps the relation. The property is still written next
   * to it for older readers and will be removed. */
  const char* const Prop_MappingInputData = "matchpoint.Mapping.Input.Data";
  /** \brief Property key storing the interpolator that was used to map the object.
   *
   * The name as DataMappingHelper::InterpolatorToName() gives it, like "linear", or "none" if the
   * mapping needed no interpolation (refined geometry, segmentations, point sets). Data mapped by
   * older MITK versions may hold a display label instead, like "Linear". */
  const char* const Prop_MappingInterpolator = "matchpoint.Mapping.Interpolator";
  /** \brief Property key indicating that the data was not mapped (resampled) but only had its geometry refined. */
  const char* const Prop_MappingRefinedGeometry = "matchpoint.Mapping.RefinedGeometry";
  /** \brief Property key for the MatchPoint UID used to uniquely identify a data object.
   *
   * \deprecated Only the deprecated relation properties refer to it; the registration relation
   * rules use the data's Identifiable UID. Will be removed with them. */
  const char* const Prop_UID = "data.UID";
  /** \brief Property key for the MatchPoint UID used to uniquely identify a data node.
   *
   * \deprecated Unused; will be removed. */
  const char* const nodeProp_UID = "matchpoint.UID";
}


#endif
