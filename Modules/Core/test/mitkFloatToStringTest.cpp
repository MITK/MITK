/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkLexicalCast.h>

#include <mitkEqual.h>
#include <cmath>

#include <mitkLog.h>

#include <functional>
#include <limits>
#include <locale>

namespace
{
  // mimics locales like de_DE where '.' groups thousands and ',' is the
  // decimal separator
  struct GroupingNumpunct : std::numpunct<char>
  {
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
  };

  struct GlobalLocaleGuard
  {
    explicit GlobalLocaleGuard(const std::locale& newLocale) : m_Previous(std::locale::global(newLocale)) {}
    ~GlobalLocaleGuard() { std::locale::global(m_Previous); }
    std::locale m_Previous;
  };
}

//!
//! Verifies mitk::LexicalCast / mitk::ToString for MITK's serialization purposes
//!
//! Verifies:
//! - special numbers behavior:
//!   - infinity converted to "inf", parsed from "inf" or "infinity" (case-independent)
//!   - not-a-number converted to "nan", parsed from "nan" (case-independent)
//! - Default round-trip conversion double-to-string-to-double compares equal given
//!   the MITK default epsilon value (mitk::Equal)
//! - mitk::ToShortestString writes few digits and reads back exactly
//!
class mitkFloatToStringTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkFloatToStringTestSuite);
  MITK_TEST(ConfirmStringValues<float>);
  MITK_TEST(ConfirmStringValues<double>);
  MITK_TEST(TestConversions<float>);
  MITK_TEST(TestConversions<double>);
  MITK_TEST(RejectsInvalidInput<float>);
  MITK_TEST(RejectsInvalidInput<double>);
  MITK_TEST(LocaleIndependence<float>);
  MITK_TEST(LocaleIndependence<double>);
  MITK_TEST(ShortestString<float>);
  MITK_TEST(ShortestString<double>);
  CPPUNIT_TEST_SUITE_END();

public:
  template <typename DATATYPE>
  void ConfirmNumberToString(DATATYPE number, const std::string &s)

  {
    CPPUNIT_ASSERT_EQUAL(mitk::ToString(number), s);
  }

  template <typename DATATYPE>
  void ConfirmStringToNumber(const std::string &s, DATATYPE number)

  {
    CPPUNIT_ASSERT_EQUAL(number, mitk::LexicalCast<DATATYPE>(s));
  }

  template <typename DATATYPE>
  void ConfirmStringValues()
  {
    // we want to make sure that the following strings will be accepted and returned
    // by our conversion functions. This must not change in the future to ensure compatibility
    auto nan = mitk::LexicalCast<DATATYPE>("nan");
    CPPUNIT_ASSERT_MESSAGE("nan==nan must be false", !(nan == nan));
    nan = mitk::LexicalCast<DATATYPE>("NAN");
    CPPUNIT_ASSERT_MESSAGE("NAN==NAN must be false", !(nan == nan));

    std::string s_nan = mitk::ToString(nan);
    CPPUNIT_ASSERT_EQUAL(std::string("nan"), s_nan);

    ConfirmStringToNumber("inf", std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("INF", std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("infinity", std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("INFINITY", std::numeric_limits<DATATYPE>::infinity());

    ConfirmStringToNumber("-inf", -std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("-INF", -std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("-infinity", -std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("-INFINITY", -std::numeric_limits<DATATYPE>::infinity());

    ConfirmNumberToString(std::numeric_limits<DATATYPE>::infinity(), "inf");
    ConfirmNumberToString(-std::numeric_limits<DATATYPE>::infinity(), "-inf");

    // An overflow, which libstdc++ alone reads as the largest finite value.
    ConfirmStringToNumber("1e999", std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("-1e999", -std::numeric_limits<DATATYPE>::infinity());
  }

  template <typename DATATYPE>
  void CheckRoundTrip(DATATYPE number, DATATYPE tolerance)
  {
    std::string s = mitk::ToString(number);
    auto number2 = mitk::LexicalCast<DATATYPE>(s);

    CPPUNIT_ASSERT_MESSAGE(std::string("Must not parse string ") + s + " as NaN", number2 == number2);
    if (tolerance == 0)
    {
      CPPUNIT_ASSERT_EQUAL(number, number2);
    }
    else // mitk::Equal cannot take 0 as tolerance
    {
      CPPUNIT_ASSERT(mitk::Equal(number, number2, tolerance));
    }
  }

  template <typename DATATYPE>
  void CheckRoundTrip(const std::string &input)
  {
    auto number = mitk::LexicalCast<DATATYPE>(input);
    std::string result = mitk::ToString(number);

    // There are normal imprecisions when converting to string
    // We do only compare if the numeric values match "close enough"
    auto number2 = mitk::LexicalCast<DATATYPE>(result);
    CPPUNIT_ASSERT(mitk::Equal(number, number2));
  }

  template <typename DATATYPE>
  void RejectsInvalidInput()
  {
    // The conversion contract is to throw on anything that is not a complete,
    // valid number: pure garbage, a valid prefix with trailing characters, and
    // the empty string.
    CPPUNIT_ASSERT_THROW(mitk::LexicalCast<DATATYPE>("abc"), mitk::BadLexicalCast);
    CPPUNIT_ASSERT_THROW(mitk::LexicalCast<DATATYPE>("1.5 and more"), mitk::BadLexicalCast);
    CPPUNIT_ASSERT_THROW(mitk::LexicalCast<DATATYPE>(""), mitk::BadLexicalCast);
  }

  template <typename DATATYPE>
  void LocaleIndependence()
  {
    // The documented contract is locale-INDEPENDENT conversion: results must
    // not change when a host application installs a global locale whose
    // numpunct groups thousands with '.' (de_DE style). Expected values are
    // computed under the classic locale first.
    const auto expectedGrouped = mitk::LexicalCast<DATATYPE>("1.234");
    const auto expectedSmall = mitk::LexicalCast<DATATYPE>("0.001");
    const auto expectedExponent = mitk::LexicalCast<DATATYPE>("1.234e2");
    const auto number = static_cast<DATATYPE>(1234.5);
    const std::string expectedString = mitk::ToString(number);

    GlobalLocaleGuard guard(std::locale(std::locale::classic(), new GroupingNumpunct));

    CPPUNIT_ASSERT_EQUAL(expectedGrouped, mitk::LexicalCast<DATATYPE>("1.234"));
    CPPUNIT_ASSERT_EQUAL(expectedSmall, mitk::LexicalCast<DATATYPE>("0.001"));
    CPPUNIT_ASSERT_EQUAL(expectedExponent, mitk::LexicalCast<DATATYPE>("1.234e2"));
    CPPUNIT_ASSERT_EQUAL(expectedString, mitk::ToString(number));
    CPPUNIT_ASSERT_EQUAL(number, mitk::LexicalCast<DATATYPE>(mitk::ToString(number)));
    CPPUNIT_ASSERT_EQUAL(std::string("1234.5"), mitk::ToShortestString(number));

    // the special values from ConfirmStringValues must work under any locale
    ConfirmStringToNumber("inf", std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("-INFINITY", -std::numeric_limits<DATATYPE>::infinity());
    ConfirmStringToNumber("1e999", std::numeric_limits<DATATYPE>::infinity());
    const auto nan = mitk::LexicalCast<DATATYPE>("nan");
    CPPUNIT_ASSERT_MESSAGE("nan==nan must be false", !(nan == nan));
    ConfirmNumberToString(std::numeric_limits<DATATYPE>::infinity(), "inf");
  }

  template <typename DATATYPE>
  void TestConversions()
  {
    // we cannot test the NaN roundtrip because nan == nan will never be true
    CheckRoundTrip<DATATYPE>(std::numeric_limits<DATATYPE>::infinity(), 0.0);
    CheckRoundTrip<DATATYPE>(-std::numeric_limits<DATATYPE>::infinity(), 0.0);

    CheckRoundTrip<DATATYPE>(std::numeric_limits<DATATYPE>::denorm_min(), mitk::eps);
    CheckRoundTrip<DATATYPE>(std::numeric_limits<DATATYPE>::epsilon(), mitk::eps);
    CheckRoundTrip<DATATYPE>(std::numeric_limits<DATATYPE>::lowest(), mitk::eps);
    CheckRoundTrip<DATATYPE>(std::numeric_limits<DATATYPE>::min(), mitk::eps);
    CheckRoundTrip<DATATYPE>(std::numeric_limits<DATATYPE>::max(), mitk::eps);
    CheckRoundTrip<DATATYPE>(sqrt(2), mitk::eps);
    CheckRoundTrip<DATATYPE>(0.000000042, mitk::eps);
    CheckRoundTrip<DATATYPE>(422345678.2345678, mitk::eps);
    CheckRoundTrip<DATATYPE>(0.0, 0);
    CheckRoundTrip<DATATYPE>(-0.0, 0);

    CheckRoundTrip<DATATYPE>("1");
    CheckRoundTrip<DATATYPE>("1.1");
    CheckRoundTrip<DATATYPE>("1.12121212");
    CheckRoundTrip<DATATYPE>("1.1e-2");
  }

  template <typename DATATYPE>
  void ShortestString()
  {
    CPPUNIT_ASSERT_EQUAL(std::string("0.7"), mitk::ToShortestString(static_cast<DATATYPE>(0.7)));
    CPPUNIT_ASSERT_EQUAL(std::string("100"), mitk::ToShortestString(static_cast<DATATYPE>(100)));
    CPPUNIT_ASSERT_EQUAL(std::string("-0"), mitk::ToShortestString(static_cast<DATATYPE>(-0.0)));
    CPPUNIT_ASSERT_EQUAL(std::string("inf"), mitk::ToShortestString(std::numeric_limits<DATATYPE>::infinity()));
    CPPUNIT_ASSERT_EQUAL(std::string("-inf"), mitk::ToShortestString(-std::numeric_limits<DATATYPE>::infinity()));
    CPPUNIT_ASSERT_EQUAL(std::string("nan"), mitk::ToShortestString(mitk::LexicalCast<DATATYPE>("nan")));

    using Limits = std::numeric_limits<DATATYPE>;
    const DATATYPE numbers[] = { Limits::lowest(), Limits::max(), Limits::min(), Limits::denorm_min(),
      Limits::epsilon(), static_cast<DATATYPE>(1) / 3, static_cast<DATATYPE>(std::sqrt(2.0)) };

    for (const auto number : numbers)
    {
      const auto text = mitk::ToShortestString(number);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(text, number, mitk::LexicalCast<DATATYPE>(text));
    }
  }

}; // class

MITK_TEST_SUITE_REGISTRATION(mitkFloatToString)
