/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkRestPagination.h>

class mitkRestPaginationTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRestPaginationTestSuite);
  MITK_TEST(Defaults);
  MITK_TEST(LimitIsClamped);
  MITK_TEST(InvalidValuesAreRefused);
  MITK_TEST(LeadingZerosAreIgnored);
  MITK_TEST(CountOfThePage);
  MITK_TEST(MetaWithLinks);
  MITK_TEST(MetaWithoutLinks);
  MITK_TEST(ResponseWithMeta);
  CPPUNIT_TEST_SUITE_END();

  static mitk::RestRequest MakeRequest(const std::string& target)
  {
    mitk::RestRequest request;
    request.Method = "GET";
    request.SetTarget(target);
    return request;
  }

public:
  void Defaults()
  {
    const auto page = mitk::RestPage::FromRequest(MakeRequest("/api/v1/things"));

    CPPUNIT_ASSERT_EQUAL(std::size_t(50), page.Limit);
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), page.Offset);
  }

  void LimitIsClamped()
  {
    CPPUNIT_ASSERT_EQUAL(std::size_t(1000), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?limit=5000")).Limit);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1000), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?limit=99999999999999999999")).Limit);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?limit=0")).Limit);
    CPPUNIT_ASSERT_EQUAL(std::size_t(7), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?limit=7&offset=3")).Limit);
    CPPUNIT_ASSERT_EQUAL(std::size_t(3), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?limit=7&offset=3")).Offset);
  }

  void InvalidValuesAreRefused()
  {
    for (const auto* target : { "/api/v1/things?limit=ten", "/api/v1/things?limit=", "/api/v1/things?limit=-5",
                                "/api/v1/things?offset=-1", "/api/v1/things?offset=1.5" })
    {
      try
      {
        mitk::RestPage::FromRequest(MakeRequest(target));
        CPPUNIT_FAIL(std::string("No error for ") + target);
      }
      catch (const mitk::RestException& e)
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(target, 400, e.GetError()["error"]["status"].get<int>());
      }
    }
  }

  void LeadingZerosAreIgnored()
  {
    CPPUNIT_ASSERT_EQUAL(std::size_t(5), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?limit=0000000005")).Limit);
    CPPUNIT_ASSERT_EQUAL(std::size_t(5), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?offset=0000000005")).Offset);
    CPPUNIT_ASSERT_EQUAL(std::size_t(999999999), mitk::RestPage::FromRequest(MakeRequest("/api/v1/things?offset=99999999999999999999")).Offset);
  }

  void CountOfThePage()
  {
    mitk::RestPage page;
    page.Limit = 10;

    page.Offset = 0;
    CPPUNIT_ASSERT_EQUAL(std::size_t(10), page.GetCount(25));
    page.Offset = 20;
    CPPUNIT_ASSERT_EQUAL(std::size_t(5), page.GetCount(25));
    page.Offset = 30;
    CPPUNIT_ASSERT_EQUAL(std::size_t(0), page.GetCount(25));
  }

  void MetaWithLinks()
  {
    const auto request = MakeRequest("/api/v1/things?search=two%20words&limit=10&offset=15");
    const auto meta = mitk::RestPage::FromRequest(request).MakeMeta(request, 40);

    CPPUNIT_ASSERT_EQUAL(40, meta["total_count"].get<int>());
    CPPUNIT_ASSERT_EQUAL(10, meta["returned_count"].get<int>());
    CPPUNIT_ASSERT_EQUAL(10, meta["limit"].get<int>());
    CPPUNIT_ASSERT_EQUAL(15, meta["offset"].get<int>());

    // The other query parameters stay, encoded again; the order is the request's, sorted by name.
    CPPUNIT_ASSERT_EQUAL(std::string("/api/v1/things?limit=10&search=two+words&offset=5"), meta["links"]["prev"].get<std::string>());
    CPPUNIT_ASSERT_EQUAL(std::string("/api/v1/things?limit=10&search=two+words&offset=25"), meta["links"]["next"].get<std::string>());

    auto followed = MakeRequest(meta["links"]["next"].get<std::string>());
    CPPUNIT_ASSERT_EQUAL(std::string("two words"), followed.GetQueryParam("search").value());
  }

  void MetaWithoutLinks()
  {
    const auto request = MakeRequest("/api/v1/things");
    const auto meta = mitk::RestPage::FromRequest(request).MakeMeta(request, 3);

    CPPUNIT_ASSERT_EQUAL(3, meta["returned_count"].get<int>());
    CPPUNIT_ASSERT(!meta.contains("links"));
  }

  void ResponseWithMeta()
  {
    const auto response = mitk::RestResponse::FromDataWithMeta(nlohmann::json::array({ 1, 2 }), { { "total_count", 2 } }, 201);
    const auto body = nlohmann::json::parse(response.Body);

    CPPUNIT_ASSERT_EQUAL(201, response.Status);
    CPPUNIT_ASSERT_EQUAL(std::string("application/json"), response.ContentType);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), body["data"].size());
    CPPUNIT_ASSERT_EQUAL(2, body["meta"]["total_count"].get<int>());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRestPagination)
