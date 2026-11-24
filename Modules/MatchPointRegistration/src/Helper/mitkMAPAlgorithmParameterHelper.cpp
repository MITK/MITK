/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkMAPAlgorithmParameterHelper.h"

#include <mitkLog.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkProperties.h>
#include <mitkStringProperty.h>
#include <mitkVectorProperty.h>

#include <mapMetaProperty.h>
#include <mapMetaPropertyAccessor.h>

#include <itkArray.h>
#include <itkOptimizerParameters.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace
{
  using mitk::MAPAlgorithmParameterHelper::ParameterInfoType;
  using mitk::MAPAlgorithmParameterHelper::ParameterType;

  using DoubleArrayType = ::itk::Array<double>;
  /** The transform parameters of ITK based algorithms; derives from DoubleArrayType but is a type of its own. */
  using OptimizerParametersType = ::itk::OptimizerParameters<double>;

  bool IsOptimizerParameters(const ParameterInfoType& info)
  {
    return info.getTypeInfo() == typeid(OptimizerParametersType);
  }

  /** The number of values an array parameter holds now; none if it holds none or cannot be read. */
  std::optional<std::size_t> GetCurrentArrayLength(const mitk::MAPAlgorithmParameterHelper::AlgorithmType& algorithm,
                                                   const ParameterInfoType& info)
  {
    if (!info.isReadable())
      return std::nullopt;

    try
    {
      const auto current = mitk::MAPAlgorithmParameterHelper::GetParameterValue(algorithm, info);
      const auto* array = dynamic_cast<const mitk::DoubleVectorProperty*>(current.GetPointer());

      if (nullptr == array || array->GetValue().empty())
        return std::nullopt;

      return array->GetValue().size();
    }
    catch (const mitk::MAPAlgorithmParameterException&)
    {
      return std::nullopt;
    }
  }

  template <typename TArray>
  TArray MakeArray(const std::vector<double>& numbers)
  {
    TArray array(static_cast<typename TArray::SizeValueType>(numbers.size()));
    std::copy(numbers.begin(), numbers.end(), array.begin());
    return array;
  }

  std::string GetPropertyClassName(ParameterType type)
  {
    switch (type)
    {
      case ParameterType::Bool:
        return "BoolProperty";
      case ParameterType::Int:
      case ParameterType::Long:
        return "IntProperty";
      case ParameterType::UnsignedInt:
      case ParameterType::UnsignedLong:
        return "UIntProperty";
      case ParameterType::Float:
        return "FloatProperty";
      case ParameterType::Double:
        return "DoubleProperty";
      case ParameterType::String:
        return "StringProperty";
      case ParameterType::DoubleArray:
        return "DoubleVectorProperty";
    }

    mitkThrow() << "Unknown parameter type.";
  }

  ParameterType GetSupportedParameterType(const ParameterInfoType& info)
  {
    const auto type = mitk::MAPAlgorithmParameterHelper::GetParameterType(info);

    if (!type.has_value())
    {
      mitkThrowException(mitk::MAPAlgorithmParameterException)
        << "Parameter \"" << info.getName() << "\" has the unsupported type " << info.getTypeName() << ".";
    }

    return *type;
  }

  template <typename TValue>
  TValue UnwrapValue(const ParameterInfoType& info, const ::map::core::MetaPropertyBase* metaProperty)
  {
    TValue value{};

    if (!::map::core::unwrapMetaProperty(metaProperty, value))
    {
      mitkThrowException(mitk::MAPAlgorithmParameterException)
        << "Cannot read the value of parameter \"" << info.getName() << "\".";
    }

    return value;
  }

  template <typename TTarget, typename TValue>
  TTarget CheckedNarrow(const ParameterInfoType& info, TValue value)
  {
    if (std::cmp_less(value, std::numeric_limits<TTarget>::lowest()) ||
        std::cmp_greater(value, std::numeric_limits<TTarget>::max()))
    {
      mitkThrowException(mitk::MAPAlgorithmParameterException)
        << "Value " << value << " of parameter \"" << info.getName() << "\" is out of range ["
        << std::numeric_limits<TTarget>::lowest() << ", " << std::numeric_limits<TTarget>::max() << "].";
    }

    return static_cast<TTarget>(value);
  }

  template <typename TProperty>
  const TProperty& CastProperty(const ParameterInfoType& info, ParameterType type, const mitk::BaseProperty& property)
  {
    const auto* result = dynamic_cast<const TProperty*>(&property);

    if (nullptr == result)
    {
      mitkThrowException(mitk::MAPAlgorithmParameterException)
        << "Parameter \"" << info.getName() << "\" takes a " << GetPropertyClassName(type) << ", not a "
        << property.GetNameOfClass() << ".";
    }

    return *result;
  }

  template <typename TValue>
  ::map::core::MetaPropertyBase::Pointer Wrap(const TValue& value)
  {
    return ::map::core::MetaProperty<TValue>::New(value).GetPointer();
  }

  [[noreturn]] void ThrowWrongJsonType(const ParameterInfoType& info, const std::string& expected, const nlohmann::json& value)
  {
    mitkThrowException(mitk::MAPAlgorithmParameterException)
      << "Parameter \"" << info.getName() << "\" takes " << expected << ", not " << value.dump() << ".";
  }

  template <typename TInteger>
  TInteger ConvertJsonInteger(const ParameterInfoType& info, const nlohmann::json& value)
  {
    if (!value.is_number_integer())
      ThrowWrongJsonType(info, "an integer", value);

    if (value.is_number_unsigned())
      return CheckedNarrow<TInteger>(info, value.get<std::uint64_t>());

    return CheckedNarrow<TInteger>(info, value.get<std::int64_t>());
  }

  double ConvertJsonNumber(const ParameterInfoType& info, const nlohmann::json& value)
  {
    if (!value.is_number())
      ThrowWrongJsonType(info, "a number", value);

    return value.get<double>();
  }

  mitk::BaseProperty::Pointer ConvertPlainJson(const ParameterInfoType& info, ParameterType type, const nlohmann::json& value)
  {
    switch (type)
    {
      case ParameterType::Bool:
        if (!value.is_boolean())
          ThrowWrongJsonType(info, "a boolean", value);
        return mitk::BoolProperty::New(value.get<bool>()).GetPointer();

      case ParameterType::Int:
      case ParameterType::Long:
        return mitk::IntProperty::New(ConvertJsonInteger<int>(info, value)).GetPointer();

      case ParameterType::UnsignedInt:
      case ParameterType::UnsignedLong:
        return mitk::UIntProperty::New(ConvertJsonInteger<unsigned int>(info, value)).GetPointer();

      case ParameterType::Float:
      {
        const auto number = ConvertJsonNumber(info, value);

        if (std::abs(number) > std::numeric_limits<float>::max())
        {
          mitkThrowException(mitk::MAPAlgorithmParameterException)
            << "Value " << number << " of parameter \"" << info.getName() << "\" is out of the range of float.";
        }

        return mitk::FloatProperty::New(static_cast<float>(number)).GetPointer();
      }

      case ParameterType::Double:
        return mitk::DoubleProperty::New(ConvertJsonNumber(info, value)).GetPointer();

      case ParameterType::String:
        if (!value.is_string())
          ThrowWrongJsonType(info, "a string", value);
        return mitk::StringProperty::New(value.get<std::string>()).GetPointer();

      case ParameterType::DoubleArray:
      {
        if (!value.is_array())
          ThrowWrongJsonType(info, "an array of numbers", value);

        std::vector<double> numbers;

        for (const auto& element : value)
          numbers.push_back(ConvertJsonNumber(info, element));

        return mitk::DoubleVectorProperty::New(numbers).GetPointer();
      }
    }

    mitkThrow() << "Unknown parameter type.";
  }
}

std::optional<mitk::MAPAlgorithmParameterHelper::ParameterType> mitk::MAPAlgorithmParameterHelper::GetParameterType(
  const ParameterInfoType& info)
{
  const auto& typeInfo = info.getTypeInfo();

  if (typeInfo == typeid(bool))
    return ParameterType::Bool;
  if (typeInfo == typeid(int))
    return ParameterType::Int;
  if (typeInfo == typeid(unsigned int))
    return ParameterType::UnsignedInt;
  if (typeInfo == typeid(long))
    return ParameterType::Long;
  if (typeInfo == typeid(unsigned long))
    return ParameterType::UnsignedLong;
  if (typeInfo == typeid(float))
    return ParameterType::Float;
  if (typeInfo == typeid(double))
    return ParameterType::Double;
  if (typeInfo == typeid(::map::core::String))
    return ParameterType::String;
  if (typeInfo == typeid(DoubleArrayType) || typeInfo == typeid(OptimizerParametersType))
    return ParameterType::DoubleArray;

  return std::nullopt;
}

mitk::MAPAlgorithmParameterHelper::ParameterInfoType::Pointer mitk::MAPAlgorithmParameterHelper::GetParameterInfo(
  const AlgorithmType& algorithm, const std::string& name)
{
  auto info = algorithm.getPropertyInfo(name);

  if (info.IsNull())
  {
    mitkThrowException(MAPAlgorithmParameterException) << "The algorithm has no parameter \"" << name << "\".";
  }

  return info;
}

mitk::BaseProperty::Pointer mitk::MAPAlgorithmParameterHelper::GetParameterValue(const AlgorithmType& algorithm,
                                                                                const ParameterInfoType& info)
{
  const auto type = GetSupportedParameterType(info);

  if (!info.isReadable())
  {
    mitkThrowException(MAPAlgorithmParameterException) << "Parameter \"" << info.getName() << "\" is not readable.";
  }

  AlgorithmType::MetaPropertyPointer metaProperty;

  try
  {
    metaProperty = algorithm.getProperty(&info);
  }
  catch (const std::exception& e)
  {
    mitkThrowException(MAPAlgorithmParameterException)
      << "The algorithm cannot give the value of parameter \"" << info.getName() << "\": " << e.what();
  }

  if (metaProperty.IsNull())
  {
    mitkThrowException(MAPAlgorithmParameterException)
      << "The algorithm gives no value for parameter \"" << info.getName() << "\".";
  }

  switch (type)
  {
    case ParameterType::Bool:
      return BoolProperty::New(UnwrapValue<bool>(info, metaProperty)).GetPointer();
    case ParameterType::Int:
      return IntProperty::New(UnwrapValue<int>(info, metaProperty)).GetPointer();
    case ParameterType::Long:
      return IntProperty::New(CheckedNarrow<int>(info, UnwrapValue<long>(info, metaProperty))).GetPointer();
    case ParameterType::UnsignedInt:
      return UIntProperty::New(UnwrapValue<unsigned int>(info, metaProperty)).GetPointer();
    case ParameterType::UnsignedLong:
      return UIntProperty::New(CheckedNarrow<unsigned int>(info, UnwrapValue<unsigned long>(info, metaProperty)))
        .GetPointer();
    case ParameterType::Float:
      return FloatProperty::New(UnwrapValue<float>(info, metaProperty)).GetPointer();
    case ParameterType::Double:
      return DoubleProperty::New(UnwrapValue<double>(info, metaProperty)).GetPointer();
    case ParameterType::String:
      return StringProperty::New(UnwrapValue<::map::core::String>(info, metaProperty)).GetPointer();
    case ParameterType::DoubleArray:
    {
      const auto array = IsOptimizerParameters(info) ? DoubleArrayType(UnwrapValue<OptimizerParametersType>(info, metaProperty))
                                                     : UnwrapValue<DoubleArrayType>(info, metaProperty);
      return DoubleVectorProperty::New(std::vector<double>(array.begin(), array.end())).GetPointer();
    }
  }

  mitkThrow() << "Unknown parameter type.";
}

void mitk::MAPAlgorithmParameterHelper::SetParameterValue(AlgorithmType& algorithm,
                                                          const ParameterInfoType& info,
                                                          const BaseProperty& value)
{
  const auto type = GetSupportedParameterType(info);

  if (!info.isWritable())
  {
    mitkThrowException(MAPAlgorithmParameterException) << "Parameter \"" << info.getName() << "\" is not writable.";
  }

  ::map::core::MetaPropertyBase::Pointer metaProperty;

  switch (type)
  {
    case ParameterType::Bool:
      metaProperty = Wrap(CastProperty<BoolProperty>(info, type, value).GetValue());
      break;
    case ParameterType::Int:
      metaProperty = Wrap(CastProperty<IntProperty>(info, type, value).GetValue());
      break;
    case ParameterType::Long:
      metaProperty = Wrap(static_cast<long>(CastProperty<IntProperty>(info, type, value).GetValue()));
      break;
    case ParameterType::UnsignedInt:
      metaProperty = Wrap(CastProperty<UIntProperty>(info, type, value).GetValue());
      break;
    case ParameterType::UnsignedLong:
      metaProperty = Wrap(static_cast<unsigned long>(CastProperty<UIntProperty>(info, type, value).GetValue()));
      break;
    case ParameterType::Float:
      metaProperty = Wrap(CastProperty<FloatProperty>(info, type, value).GetValue());
      break;
    case ParameterType::Double:
      metaProperty = Wrap(CastProperty<DoubleProperty>(info, type, value).GetValue());
      break;
    case ParameterType::String:
      metaProperty = Wrap(::map::core::String(CastProperty<StringProperty>(info, type, value).GetValue()));
      break;
    case ParameterType::DoubleArray:
    {
      const auto& numbers = CastProperty<DoubleVectorProperty>(info, type, value).GetValue();

      // MatchPoint passes arrays on as they are, and ITK's transforms read as many parameters as they
      // have without checking how many they got.
      if (const auto length = GetCurrentArrayLength(algorithm, info); length.has_value() && *length != numbers.size())
      {
        mitkThrowException(MAPAlgorithmParameterException) << "Parameter \"" << info.getName() << "\" takes "
                                                            << *length << " values, not " << numbers.size() << ".";
      }

      // MatchPoint unwraps a meta property by the exact type the parameter declares.
      metaProperty = IsOptimizerParameters(info) ? Wrap(MakeArray<OptimizerParametersType>(numbers))
                                                 : Wrap(MakeArray<DoubleArrayType>(numbers));
      break;
    }
  }

  bool accepted = false;

  try
  {
    accepted = algorithm.setProperty(&info, metaProperty);
  }
  catch (const std::exception& e)
  {
    mitkThrowException(MAPAlgorithmParameterException)
      << "The algorithm refused the value of parameter \"" << info.getName() << "\": " << e.what();
  }

  if (!accepted)
  {
    mitkThrowException(MAPAlgorithmParameterException)
      << "The algorithm refused the value of parameter \"" << info.getName() << "\".";
  }
}

mitk::BaseProperty::Pointer mitk::MAPAlgorithmParameterHelper::ConvertJsonToParameterValue(const ParameterInfoType& info,
                                                                                          const nlohmann::json& value)
{
  const auto type = GetSupportedParameterType(info);

  if (!value.is_object())
    return ConvertPlainJson(info, type, value);

  const auto expectedClassName = GetPropertyClassName(type);

  if (!value.contains("type") || !value.at("type").is_string() || !value.contains("value"))
    ThrowWrongJsonType(info, "a value or {\"type\": \"" + expectedClassName + "\", \"value\": ...}", value);

  if (value.at("type").get<std::string>() != expectedClassName)
    ThrowWrongJsonType(info, "a " + expectedClassName, value);

  if (value.at("value").is_object())
    ThrowWrongJsonType(info, "a plain value inside {\"type\", \"value\"}", value);

  return ConvertPlainJson(info, type, value.at("value"));
}

std::map<std::string, mitk::BaseProperty::Pointer> mitk::MAPAlgorithmParameterHelper::GetParameterValues(
  const AlgorithmType& algorithm)
{
  std::map<std::string, BaseProperty::Pointer> values;

  for (const auto& info : algorithm.getPropertyInfos())
  {
    if (!info->isReadable() || !GetParameterType(*info).has_value())
      continue;

    try
    {
      values[info->getName()] = GetParameterValue(algorithm, *info);
    }
    catch (const MAPAlgorithmParameterException& e)
    {
      MITK_WARN << "Leaving out parameter " << info->getName() << ": " << e.GetDescription();
    }
  }

  return values;
}

void mitk::MAPAlgorithmParameterHelper::SetStoredParameterValues(IPropertyOwner& owner,
                                                                 const std::map<std::string, BaseProperty::Pointer>& values)
{
  const std::string prefix = std::string(Prop_RegAlgParameters) + ".";

  for (const auto& key : owner.GetPropertyKeys())
  {
    if (key.starts_with(prefix))
      owner.RemoveProperty(key);
  }

  for (const auto& [name, value] : values)
    owner.SetProperty(prefix + name, value);
}

std::map<std::string, mitk::BaseProperty::ConstPointer> mitk::MAPAlgorithmParameterHelper::GetStoredParameterValues(
  const IPropertyProvider& provider)
{
  const std::string prefix = std::string(Prop_RegAlgParameters) + ".";
  std::map<std::string, BaseProperty::ConstPointer> values;

  for (const auto& key : provider.GetPropertyKeys())
  {
    if (key.starts_with(prefix))
      values[key.substr(prefix.size())] = provider.GetConstProperty(key);
  }

  return values;
}
