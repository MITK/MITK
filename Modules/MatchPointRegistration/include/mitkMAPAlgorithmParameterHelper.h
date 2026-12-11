/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMAPAlgorithmParameterHelper_h
#define mitkMAPAlgorithmParameterHelper_h

#include <mitkBaseProperty.h>
#include <mitkExceptionMacro.h>
#include <mitkIPropertyOwner.h>

#include <mapMetaPropertyAlgorithmInterface.h>
#include <mapMetaPropertyInfo.h>

#include <nlohmann/json_fwd.hpp>

#include <map>
#include <optional>
#include <string>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief Thrown when a value cannot be read from or set as an algorithm parameter.
   *
   * Reasons: the parameter is unknown, not readable or not writable, or of an unsupported
   * type; or the value has the wrong type, lies outside the range the parameter or its MITK
   * property can hold, or is an array of another length than the parameter holds; or the
   * algorithm cannot give the parameter's value or refuses the new one. The message
   * names the parameter and the reason.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT MAPAlgorithmParameterException : public Exception
  {
  public:
    mitkExceptionClassMacro(MAPAlgorithmParameterException, Exception);
  };

  /**
   * \brief Converts the parameters (MatchPoint meta properties) of a registration algorithm
   * from and to typed MITK properties, by the type each parameter declares.
   *
   * Parameter types and the MITK properties they map onto:
   * - bool: BoolProperty
   * - int, long: IntProperty
   * - unsigned int, unsigned long: UIntProperty
   * - float: FloatProperty
   * - double: DoubleProperty
   * - map::core::String: StringProperty
   * - itk::Array<double> and itk::OptimizerParameters<double> (e.g. TransformParameters):
   *   DoubleVectorProperty
   *
   * MITK has no 64 bit integer properties, so long and unsigned long values are
   * range-checked against the property they map onto.
   */
  namespace MAPAlgorithmParameterHelper
  {
    using AlgorithmType = ::map::algorithm::facet::MetaPropertyAlgorithmInterface;
    using ParameterInfoType = ::map::algorithm::MetaPropertyInfo;

    /** \brief The parameter types the helper supports. */
    enum class ParameterType
    {
      Bool,
      Int,
      UnsignedInt,
      Long,
      UnsignedLong,
      Float,
      Double,
      String,
      DoubleArray
    };

    /**
     * \brief The type the parameter declares.
     * \return The type, or nothing if the helper does not support it.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::optional<ParameterType> GetParameterType(const ParameterInfoType& info);

    /**
     * \brief The info of the parameter with the given name.
     * \throw MAPAlgorithmParameterException if the algorithm has no parameter of that name.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT ParameterInfoType::Pointer GetParameterInfo(const AlgorithmType& algorithm,
                                                                                 const std::string& name);

    /**
     * \brief The current value of a parameter as MITK property.
     * \throw MAPAlgorithmParameterException if the parameter is not readable or of an unsupported
     *        type, if its value lies outside the range of the MITK property, or if the algorithm
     *        cannot give its value.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT BaseProperty::Pointer GetParameterValue(const AlgorithmType& algorithm,
                                                                             const ParameterInfoType& info);

    /**
     * \brief Sets a parameter to the value of a MITK property.
     * \throw MAPAlgorithmParameterException if the parameter is not writable or of an unsupported
     *        type, if the property is not the one the parameter maps onto, if an array has another
     *        length than the parameter's current value (unless that is empty or cannot be read),
     *        or if the algorithm refuses the value.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT void SetParameterValue(AlgorithmType& algorithm,
                                                             const ParameterInfoType& info,
                                                             const BaseProperty& value);

    /**
     * \brief Converts a JSON value into the MITK property of a parameter.
     *
     * Accepts plain JSON for every type, and the {"type", "value"} form of
     * ConvertPropertyToSelfContainedJson() if "type" names the property the parameter maps onto.
     * Integer types accept only integral numbers; float, double and arrays accept any number.
     * The conversion goes by the declared type, not by the JSON type: 2.0 for a double parameter
     * gives a DoubleProperty, where ConvertPropertyFromSelfContainedJson() would give a FloatProperty.
     * \throw MAPAlgorithmParameterException if the parameter is of an unsupported type, or the
     *        value has the wrong type or lies outside the range.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT BaseProperty::Pointer ConvertJsonToParameterValue(const ParameterInfoType& info,
                                                                                       const nlohmann::json& value);

    /**
     * \brief The current values of all parameters that can be read, by name.
     *
     * Leaves out parameters of unsupported types, values outside the range of their MITK
     * property and values the algorithm cannot give, with a warning for the latter two.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::map<std::string, BaseProperty::Pointer> GetParameterValues(
      const AlgorithmType& algorithm);

    /**
     * \brief Stores parameter values on a registration as the properties
     *        Prop_RegAlgParameters + "." + name, replacing the parameter values it had.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT void SetStoredParameterValues(IPropertyOwner& owner,
                                                                    const std::map<std::string, BaseProperty::Pointer>& values);

    /** \brief The parameter values stored by SetStoredParameterValues(), by name; empty if there are none. */
    MITKMATCHPOINTREGISTRATION_EXPORT std::map<std::string, BaseProperty::ConstPointer> GetStoredParameterValues(
      const IPropertyProvider& provider);
  }
}

#endif
