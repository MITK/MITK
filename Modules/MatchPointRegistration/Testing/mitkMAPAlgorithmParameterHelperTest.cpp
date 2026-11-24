/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkMultiModalRigidDefaultRegistrationAlgorithm.h>
#include <mitkProperties.h>
#include <mitkPropertyList.h>
#include <mitkStringProperty.h>
#include <mitkVectorProperty.h>

#include <mapMetaProperty.h>
#include <mapMetaPropertyAccessor.h>
#include <mapMetaPropertyAlgorithmBase.h>

#include <itkArray.h>

#include <nlohmann/json.hpp>

#include <limits>

namespace
{
  using DoubleArrayType = ::itk::Array<double>;

  /** One parameter of each supported type, plus a read-only and an unsupported one. */
  class TestParameterAlgorithm : public ::map::algorithm::MetaPropertyAlgorithmBase
  {
  public:
    bool m_Flag = true;
    int m_Count = -3;
    unsigned int m_Level = 4;
    long m_Offset = -7;
    unsigned long m_Iterations = 100;
    float m_Factor = 0.5f;
    double m_StepLength = 4.0;
    ::map::core::String m_Label = "rigid";
    DoubleArrayType m_Scales = DoubleArrayType(3);
    int m_ReadOnly = 42;

    /** Makes the algorithm give "Count" as double although it declares int, as a broken algorithm would. */
    bool m_CountGetterBreaksType = false;

    TestParameterAlgorithm()
    {
      m_Scales.Fill(1.0);
    }

    using MetaPropertyAlgorithmBase::configureAlgorithmByMetaProperties;

  protected:
    void compileInfos(MetaPropertyVectorType& infos) const override
    {
      using ::map::algorithm::MetaPropertyInfo;
      infos.push_back(MetaPropertyInfo::New("Flag", typeid(bool), true, true));
      infos.push_back(MetaPropertyInfo::New("Count", typeid(int), true, true));
      infos.push_back(MetaPropertyInfo::New("Level", typeid(unsigned int), true, true));
      infos.push_back(MetaPropertyInfo::New("Offset", typeid(long), true, true));
      infos.push_back(MetaPropertyInfo::New("Iterations", typeid(unsigned long), true, true));
      infos.push_back(MetaPropertyInfo::New("Factor", typeid(float), true, true));
      infos.push_back(MetaPropertyInfo::New("StepLength", typeid(double), true, true));
      infos.push_back(MetaPropertyInfo::New("Label", typeid(::map::core::String), true, true));
      infos.push_back(MetaPropertyInfo::New("Scales", typeid(DoubleArrayType), true, true));
      infos.push_back(MetaPropertyInfo::New("ReadOnly", typeid(int), true, false));
      infos.push_back(MetaPropertyInfo::New("Pointer", typeid(void*), true, true));
    }

    MetaPropertyPointer doGetProperty(const MetaPropertyNameType& name) const override
    {
      if (name == "Flag")
        return ::map::core::MetaProperty<bool>::New(m_Flag).GetPointer();
      if (name == "Count" && m_CountGetterBreaksType)
        return ::map::core::MetaProperty<double>::New(m_Count).GetPointer();
      if (name == "Count")
        return ::map::core::MetaProperty<int>::New(m_Count).GetPointer();
      if (name == "Level")
        return ::map::core::MetaProperty<unsigned int>::New(m_Level).GetPointer();
      if (name == "Offset")
        return ::map::core::MetaProperty<long>::New(m_Offset).GetPointer();
      if (name == "Iterations")
        return ::map::core::MetaProperty<unsigned long>::New(m_Iterations).GetPointer();
      if (name == "Factor")
        return ::map::core::MetaProperty<float>::New(m_Factor).GetPointer();
      if (name == "StepLength")
        return ::map::core::MetaProperty<double>::New(m_StepLength).GetPointer();
      if (name == "Label")
        return ::map::core::MetaProperty<::map::core::String>::New(m_Label).GetPointer();
      if (name == "Scales")
        return ::map::core::MetaProperty<DoubleArrayType>::New(m_Scales).GetPointer();
      if (name == "ReadOnly")
        return ::map::core::MetaProperty<int>::New(m_ReadOnly).GetPointer();

      return nullptr;
    }

    void doSetProperty(const MetaPropertyNameType& name, const MetaPropertyType* pProperty) override
    {
      if (name == "Count")
        ::map::core::unwrapMetaProperty(pProperty, m_Count);
      else if (name == "Iterations")
        ::map::core::unwrapMetaProperty(pProperty, m_Iterations);
      else if (name == "StepLength")
        ::map::core::unwrapMetaProperty(pProperty, m_StepLength);
      else if (name == "Scales")
        ::map::core::unwrapMetaProperty(pProperty, m_Scales);
    }
  };
}

class mitkMAPAlgorithmParameterHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMAPAlgorithmParameterHelperTestSuite);
  MITK_TEST(GetParameterType_DeclaredTypes);
  MITK_TEST(GetParameterValue_EachTypeToItsProperty);
  MITK_TEST(SetParameterValue_EachTypeFromItsProperty);
  MITK_TEST(SetParameterValue_ReachesTheAlgorithm);
  MITK_TEST(GetParameterValue_LongOutOfIntRange);
  MITK_TEST(GetParameterValue_UnsignedLongOutOfUIntRange);
  MITK_TEST(GetParameterValue_GetterBreaksDeclaredType);
  MITK_TEST(UnsupportedType_Refused);
  MITK_TEST(UnknownParameter_Refused);
  MITK_TEST(ReadOnlyParameter_Refused);
  MITK_TEST(SetParameterValue_WrongPropertyType);
  MITK_TEST(ConvertJson_ByDeclaredType);
  MITK_TEST(ConvertJson_TypedForm);
  MITK_TEST(ConvertJson_TypedFormWithWrongType);
  MITK_TEST(ConvertJson_WrongJsonType);
  MITK_TEST(ConvertJson_OutOfRange);
  MITK_TEST(TransformParameters_ReadAndSet);
  MITK_TEST(SetParameterValue_ArrayOfOtherLength_Refused);
  MITK_TEST(TransformParameters_OtherLength_Refused);
  MITK_TEST(SetParameterValue_EmptyCurrentArray_AnyLength);
  MITK_TEST(GetParameterValues_ReadableSupportedParameters);
  MITK_TEST(GetParameterValues_LeavesOutValuesOutOfRange);
  MITK_TEST(GetParameterValues_LeavesOutValuesTheAlgorithmCannotGive);
  MITK_TEST(StoredParameterValues_RoundTrip);
  MITK_TEST(SetStoredParameterValues_ReplacesTheStoredValues);
  CPPUNIT_TEST_SUITE_END();

  TestParameterAlgorithm m_Algorithm;

  ::map::algorithm::MetaPropertyInfo::Pointer Info(const std::string& name) const
  {
    return mitk::MAPAlgorithmParameterHelper::GetParameterInfo(m_Algorithm, name);
  }

  mitk::BaseProperty::Pointer Get(const std::string& name) const
  {
    return mitk::MAPAlgorithmParameterHelper::GetParameterValue(m_Algorithm, *this->Info(name));
  }

  void Set(const std::string& name, const mitk::BaseProperty& value)
  {
    mitk::MAPAlgorithmParameterHelper::SetParameterValue(m_Algorithm, *this->Info(name), value);
  }

  mitk::BaseProperty::Pointer FromJson(const std::string& name, const nlohmann::json& value) const
  {
    return mitk::MAPAlgorithmParameterHelper::ConvertJsonToParameterValue(*this->Info(name), value);
  }

  template <typename TProperty>
  static const TProperty* As(const mitk::BaseProperty::Pointer& property)
  {
    const auto* result = dynamic_cast<const TProperty*>(property.GetPointer());
    CPPUNIT_ASSERT_MESSAGE("Property has the expected type", nullptr != result);
    return result;
  }

public:
  void GetParameterType_DeclaredTypes()
  {
    using mitk::MAPAlgorithmParameterHelper::GetParameterType;
    using mitk::MAPAlgorithmParameterHelper::ParameterType;

    CPPUNIT_ASSERT(ParameterType::Bool == GetParameterType(*this->Info("Flag")));
    CPPUNIT_ASSERT(ParameterType::Int == GetParameterType(*this->Info("Count")));
    CPPUNIT_ASSERT(ParameterType::UnsignedInt == GetParameterType(*this->Info("Level")));
    CPPUNIT_ASSERT(ParameterType::Long == GetParameterType(*this->Info("Offset")));
    CPPUNIT_ASSERT(ParameterType::UnsignedLong == GetParameterType(*this->Info("Iterations")));
    CPPUNIT_ASSERT(ParameterType::Float == GetParameterType(*this->Info("Factor")));
    CPPUNIT_ASSERT(ParameterType::Double == GetParameterType(*this->Info("StepLength")));
    CPPUNIT_ASSERT(ParameterType::String == GetParameterType(*this->Info("Label")));
    CPPUNIT_ASSERT(ParameterType::DoubleArray == GetParameterType(*this->Info("Scales")));
    CPPUNIT_ASSERT(!GetParameterType(*this->Info("Pointer")).has_value());
  }

  void GetParameterValue_EachTypeToItsProperty()
  {
    CPPUNIT_ASSERT_EQUAL(true, As<mitk::BoolProperty>(this->Get("Flag"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(-3, As<mitk::IntProperty>(this->Get("Count"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(4u, As<mitk::UIntProperty>(this->Get("Level"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(-7, As<mitk::IntProperty>(this->Get("Offset"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(100u, As<mitk::UIntProperty>(this->Get("Iterations"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(0.5f, As<mitk::FloatProperty>(this->Get("Factor"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(4.0, As<mitk::DoubleProperty>(this->Get("StepLength"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(std::string("rigid"), std::string(As<mitk::StringProperty>(this->Get("Label"))->GetValue()));
    CPPUNIT_ASSERT(std::vector<double>({1.0, 1.0, 1.0}) == As<mitk::DoubleVectorProperty>(this->Get("Scales"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(42, As<mitk::IntProperty>(this->Get("ReadOnly"))->GetValue());
  }

  void SetParameterValue_EachTypeFromItsProperty()
  {
    this->Set("Flag", *mitk::BoolProperty::New(false));
    this->Set("Count", *mitk::IntProperty::New(12));
    this->Set("Level", *mitk::UIntProperty::New(2));
    this->Set("Offset", *mitk::IntProperty::New(-20));
    this->Set("Iterations", *mitk::UIntProperty::New(250));
    this->Set("Factor", *mitk::FloatProperty::New(0.25f));
    this->Set("StepLength", *mitk::DoubleProperty::New(2.0));
    this->Set("Label", *mitk::StringProperty::New("affine"));
    this->Set("Scales", *mitk::DoubleVectorProperty::New(std::vector<double>({1.0, 1000.0, 0.5})));

    CPPUNIT_ASSERT_EQUAL(false, As<mitk::BoolProperty>(this->Get("Flag"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(12, As<mitk::IntProperty>(this->Get("Count"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(2u, As<mitk::UIntProperty>(this->Get("Level"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(-20, As<mitk::IntProperty>(this->Get("Offset"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(250u, As<mitk::UIntProperty>(this->Get("Iterations"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(0.25f, As<mitk::FloatProperty>(this->Get("Factor"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(2.0, As<mitk::DoubleProperty>(this->Get("StepLength"))->GetValue());
    CPPUNIT_ASSERT_EQUAL(std::string("affine"), std::string(As<mitk::StringProperty>(this->Get("Label"))->GetValue()));
    CPPUNIT_ASSERT(std::vector<double>({1.0, 1000.0, 0.5}) == As<mitk::DoubleVectorProperty>(this->Get("Scales"))->GetValue());
  }

  void SetParameterValue_ReachesTheAlgorithm()
  {
    this->Set("Iterations", *mitk::UIntProperty::New(250));
    this->Set("StepLength", *mitk::DoubleProperty::New(2.0));
    this->Set("Scales", *mitk::DoubleVectorProperty::New(std::vector<double>({1.0, 1000.0, 0.5})));
    m_Algorithm.configureAlgorithmByMetaProperties();

    CPPUNIT_ASSERT_EQUAL(250ul, m_Algorithm.m_Iterations);
    CPPUNIT_ASSERT_EQUAL(2.0, m_Algorithm.m_StepLength);
    CPPUNIT_ASSERT_EQUAL(3u, static_cast<unsigned int>(m_Algorithm.m_Scales.GetSize()));
    CPPUNIT_ASSERT_EQUAL(1000.0, m_Algorithm.m_Scales[1]);
  }

  void GetParameterValue_LongOutOfIntRange()
  {
    if constexpr (sizeof(long) > sizeof(int))
    {
      m_Algorithm.m_Offset = static_cast<long>(std::numeric_limits<int>::max()) + 1;
      CPPUNIT_ASSERT_THROW(this->Get("Offset"), mitk::MAPAlgorithmParameterException);
    }

    m_Algorithm.m_Offset = std::numeric_limits<int>::min();
    CPPUNIT_ASSERT_EQUAL(std::numeric_limits<int>::min(), As<mitk::IntProperty>(this->Get("Offset"))->GetValue());
  }

  void GetParameterValue_UnsignedLongOutOfUIntRange()
  {
    if constexpr (sizeof(unsigned long) > sizeof(unsigned int))
    {
      m_Algorithm.m_Iterations = static_cast<unsigned long>(std::numeric_limits<unsigned int>::max()) + 1;
      CPPUNIT_ASSERT_THROW(this->Get("Iterations"), mitk::MAPAlgorithmParameterException);
    }

    m_Algorithm.m_Iterations = std::numeric_limits<unsigned int>::max();
    CPPUNIT_ASSERT_EQUAL(std::numeric_limits<unsigned int>::max(),
                         As<mitk::UIntProperty>(this->Get("Iterations"))->GetValue());
  }

  void GetParameterValue_GetterBreaksDeclaredType()
  {
    m_Algorithm.m_CountGetterBreaksType = true;

    CPPUNIT_ASSERT_THROW(this->Get("Count"), mitk::MAPAlgorithmParameterException);
  }

  void UnsupportedType_Refused()
  {
    CPPUNIT_ASSERT_THROW(this->Get("Pointer"), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->Set("Pointer", *mitk::IntProperty::New(1)), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Pointer", 1), mitk::MAPAlgorithmParameterException);
  }

  void UnknownParameter_Refused()
  {
    CPPUNIT_ASSERT_THROW(this->Info("NoSuchParameter"), mitk::MAPAlgorithmParameterException);
  }

  void ReadOnlyParameter_Refused()
  {
    CPPUNIT_ASSERT_THROW(this->Set("ReadOnly", *mitk::IntProperty::New(1)), mitk::MAPAlgorithmParameterException);
  }

  void SetParameterValue_WrongPropertyType()
  {
    CPPUNIT_ASSERT_THROW(this->Set("StepLength", *mitk::FloatProperty::New(2.0f)), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->Set("Iterations", *mitk::IntProperty::New(2)), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->Set("Scales", *mitk::DoubleProperty::New(2.0)), mitk::MAPAlgorithmParameterException);
  }

  void ConvertJson_ByDeclaredType()
  {
    CPPUNIT_ASSERT_EQUAL(2.0, As<mitk::DoubleProperty>(this->FromJson("StepLength", 2.0))->GetValue());
    CPPUNIT_ASSERT_EQUAL(3.0, As<mitk::DoubleProperty>(this->FromJson("StepLength", 3))->GetValue());
    CPPUNIT_ASSERT_EQUAL(200u, As<mitk::UIntProperty>(this->FromJson("Iterations", 200))->GetValue());
    CPPUNIT_ASSERT_EQUAL(-5, As<mitk::IntProperty>(this->FromJson("Offset", -5))->GetValue());
    CPPUNIT_ASSERT_EQUAL(1.5f, As<mitk::FloatProperty>(this->FromJson("Factor", 1.5))->GetValue());
    CPPUNIT_ASSERT_EQUAL(false, As<mitk::BoolProperty>(this->FromJson("Flag", false))->GetValue());
    CPPUNIT_ASSERT_EQUAL(std::string("x"), std::string(As<mitk::StringProperty>(this->FromJson("Label", "x"))->GetValue()));
    CPPUNIT_ASSERT(std::vector<double>({0.0, 1.5, 2.0}) ==
                   As<mitk::DoubleVectorProperty>(this->FromJson("Scales", nlohmann::json::array({0, 1.5, 2})))->GetValue());
  }

  void ConvertJson_TypedForm()
  {
    const nlohmann::json typedDouble = {{"type", "DoubleProperty"}, {"value", 2.0}};
    CPPUNIT_ASSERT_EQUAL(2.0, As<mitk::DoubleProperty>(this->FromJson("StepLength", typedDouble))->GetValue());

    const nlohmann::json typedUInt = {{"type", "UIntProperty"}, {"value", 200}};
    CPPUNIT_ASSERT_EQUAL(200u, As<mitk::UIntProperty>(this->FromJson("Iterations", typedUInt))->GetValue());

    const nlohmann::json typedArray = {{"type", "DoubleVectorProperty"}, {"value", {1, 2}}};
    CPPUNIT_ASSERT(std::vector<double>({1.0, 2.0}) ==
                   As<mitk::DoubleVectorProperty>(this->FromJson("Scales", typedArray))->GetValue());
  }

  void ConvertJson_TypedFormWithWrongType()
  {
    const nlohmann::json typedFloat = {{"type", "FloatProperty"}, {"value", 2.0}};
    CPPUNIT_ASSERT_THROW(this->FromJson("StepLength", typedFloat), mitk::MAPAlgorithmParameterException);

    const nlohmann::json withoutValue = {{"type", "DoubleProperty"}};
    CPPUNIT_ASSERT_THROW(this->FromJson("StepLength", withoutValue), mitk::MAPAlgorithmParameterException);
  }

  void ConvertJson_WrongJsonType()
  {
    CPPUNIT_ASSERT_THROW(this->FromJson("Iterations", 2.0), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Iterations", "200"), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("StepLength", true), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Flag", 1), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Label", 1), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Scales", 1.0), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Scales", nlohmann::json::array({1, "a"})), mitk::MAPAlgorithmParameterException);
  }

  void ConvertJson_OutOfRange()
  {
    CPPUNIT_ASSERT_THROW(this->FromJson("Iterations", -1), mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Iterations", static_cast<std::uint64_t>(std::numeric_limits<unsigned int>::max()) + 1),
                         mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Offset", static_cast<std::int64_t>(std::numeric_limits<int>::max()) + 1),
                         mitk::MAPAlgorithmParameterException);
    CPPUNIT_ASSERT_THROW(this->FromJson("Factor", 1e300), mitk::MAPAlgorithmParameterException);
  }

  void TransformParameters_ReadAndSet()
  {
    // The transform parameters of ITK based algorithms are itk::OptimizerParameters, which
    // derive from itk::Array but are a type of their own.
    using RigidAlgorithmType =
      mitk::MultiModalRigidDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto algorithm = RigidAlgorithmType::New();
    const auto info = ParameterHelper::GetParameterInfo(*algorithm, "TransformParameters");

    CPPUNIT_ASSERT(ParameterHelper::ParameterType::DoubleArray == ParameterHelper::GetParameterType(*info));

    const auto initial = ParameterHelper::GetParameterValue(*algorithm, *info);
    CPPUNIT_ASSERT_EQUAL(std::size_t(6), As<mitk::DoubleVectorProperty>(initial)->GetValue().size());

    const std::vector<double> parameters = { 0.1, 0.0, -0.2, 1.0, 2.0, 3.0 };
    ParameterHelper::SetParameterValue(*algorithm, *info, *mitk::DoubleVectorProperty::New(parameters));

    CPPUNIT_ASSERT(parameters == As<mitk::DoubleVectorProperty>(ParameterHelper::GetParameterValue(*algorithm, *info))->GetValue());
  }

  void SetParameterValue_ArrayOfOtherLength_Refused()
  {
    for (const auto& values : { std::vector<double>({ 1.0, 2.0 }), std::vector<double>(), std::vector<double>({ 1.0, 2.0, 3.0, 4.0 }) })
    {
      CPPUNIT_ASSERT_THROW_MESSAGE("An array of " + std::to_string(values.size()) + " values for 3 is refused",
                                   this->Set("Scales", *mitk::DoubleVectorProperty::New(values)),
                                   mitk::MAPAlgorithmParameterException);
    }

    CPPUNIT_ASSERT_MESSAGE("A refused value leaves the parameter as it was",
                           std::vector<double>({ 1.0, 1.0, 1.0 }) == As<mitk::DoubleVectorProperty>(this->Get("Scales"))->GetValue());
  }

  void TransformParameters_OtherLength_Refused()
  {
    // ITK's Euler transform reads six parameters without checking how many it got.
    using RigidAlgorithmType =
      mitk::MultiModalRigidDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto algorithm = RigidAlgorithmType::New();
    const auto info = ParameterHelper::GetParameterInfo(*algorithm, "TransformParameters");

    for (const auto& values : { std::vector<double>(), std::vector<double>({ 1.0, 2.0 }), std::vector<double>(7, 0.0) })
    {
      CPPUNIT_ASSERT_THROW_MESSAGE("Transform parameters of " + std::to_string(values.size()) + " values are refused",
                                   ParameterHelper::SetParameterValue(*algorithm, *info, *mitk::DoubleVectorProperty::New(values)),
                                   mitk::MAPAlgorithmParameterException);
    }
  }

  void SetParameterValue_EmptyCurrentArray_AnyLength()
  {
    // An algorithm that has not sized an array yet names no length to hold a value to.
    m_Algorithm.m_Scales.SetSize(0);

    this->Set("Scales", *mitk::DoubleVectorProperty::New(std::vector<double>({ 1.0, 2.0 })));

    CPPUNIT_ASSERT(std::vector<double>({ 1.0, 2.0 }) == As<mitk::DoubleVectorProperty>(this->Get("Scales"))->GetValue());
  }

  void GetParameterValues_ReadableSupportedParameters()
  {
    const auto values = mitk::MAPAlgorithmParameterHelper::GetParameterValues(m_Algorithm);

    std::vector<std::string> names;
    for (const auto& [name, value] : values)
      names.push_back(name);

    const std::vector<std::string> expected = { "Count", "Factor", "Flag", "Iterations", "Label", "Level", "Offset",
                                                "ReadOnly", "Scales", "StepLength" };
    CPPUNIT_ASSERT(expected == names);
    CPPUNIT_ASSERT_EQUAL(-3, As<mitk::IntProperty>(values.at("Count"))->GetValue());
    CPPUNIT_ASSERT(std::vector<double>({1.0, 1.0, 1.0}) == As<mitk::DoubleVectorProperty>(values.at("Scales"))->GetValue());
  }

  void GetParameterValues_LeavesOutValuesOutOfRange()
  {
    if constexpr (sizeof(long) > sizeof(int))
    {
      m_Algorithm.m_Offset = static_cast<long>(std::numeric_limits<int>::max()) + 1;
      const auto values = mitk::MAPAlgorithmParameterHelper::GetParameterValues(m_Algorithm);

      CPPUNIT_ASSERT(values.end() == values.find("Offset"));
      CPPUNIT_ASSERT(values.end() != values.find("Count"));
    }
  }

  void GetParameterValues_LeavesOutValuesTheAlgorithmCannotGive()
  {
    m_Algorithm.m_CountGetterBreaksType = true;
    std::map<std::string, mitk::BaseProperty::Pointer> values;

    CPPUNIT_ASSERT_NO_THROW(values = mitk::MAPAlgorithmParameterHelper::GetParameterValues(m_Algorithm));
    CPPUNIT_ASSERT(values.end() == values.find("Count"));
    CPPUNIT_ASSERT(values.end() != values.find("Flag"));
  }

  void StoredParameterValues_RoundTrip()
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto owner = mitk::PropertyList::New();
    owner->SetProperty("name", mitk::StringProperty::New("Reg #1"));

    ParameterHelper::SetStoredParameterValues(*owner, ParameterHelper::GetParameterValues(m_Algorithm));
    const auto stored = ParameterHelper::GetStoredParameterValues(*owner);

    CPPUNIT_ASSERT_EQUAL(std::size_t(10), stored.size());
    CPPUNIT_ASSERT_EQUAL(100u, dynamic_cast<const mitk::UIntProperty*>(stored.at("Iterations").GetPointer())->GetValue());
    CPPUNIT_ASSERT(nullptr != owner->GetProperty(std::string(mitk::Prop_RegAlgParameters) + ".StepLength"));
    CPPUNIT_ASSERT(stored.end() == stored.find("name"));
  }

  void SetStoredParameterValues_ReplacesTheStoredValues()
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto owner = mitk::PropertyList::New();
    owner->SetProperty("name", mitk::StringProperty::New("Reg #1"));
    ParameterHelper::SetStoredParameterValues(*owner, ParameterHelper::GetParameterValues(m_Algorithm));

    ParameterHelper::SetStoredParameterValues(*owner, { { "Other", mitk::BoolProperty::New(true).GetPointer() } });
    const auto stored = ParameterHelper::GetStoredParameterValues(*owner);

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), stored.size());
    CPPUNIT_ASSERT(stored.end() != stored.find("Other"));
    CPPUNIT_ASSERT(nullptr != owner->GetProperty("name"));

    ParameterHelper::SetStoredParameterValues(*owner, {});
    CPPUNIT_ASSERT(ParameterHelper::GetStoredParameterValues(*owner).empty());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPAlgorithmParameterHelper)
