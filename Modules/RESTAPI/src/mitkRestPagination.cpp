/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkRestPagination.h>

#include <mitkErrorResponse.h>

#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#define CPPHTTPLIB_OPENSSL_SUPPORT
#endif
#include <httplib.h>

#include <algorithm>
#include <cctype>
#include <charconv>

namespace
{
  std::size_t ParseCount(const mitk::RestRequest& request, const std::string& name, std::size_t defaultValue)
  {
    const auto text = request.GetQueryParam(name);

    if (!text.has_value())
      return defaultValue;

    if (text->empty() || !std::all_of(text->begin(), text->end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
    {
      throw mitk::RestException(mitk::ErrorResponse::InvalidRequest(
        name + " must be a whole number that is not negative, not \"" + *text + "\".", request.Path));
    }

    // Saturates instead of overflowing, below what a JSON number holds exactly; no collection comes near this size.
    constexpr std::size_t Saturated = 999999999;
    std::size_t value = 0;
    const auto result = std::from_chars(text->data(), text->data() + text->size(), value);
    return std::errc::result_out_of_range == result.ec ? Saturated : std::min(value, Saturated);
  }

  std::string EncodePath(const std::string& path)
  {
    std::string result;
    std::size_t start = 0;

    while (start <= path.size())
    {
      const auto end = std::min(path.find('/', start), path.size());
      result += httplib::encode_path_component(path.substr(start, end - start));

      if (end < path.size())
        result += '/';

      start = end + 1;
    }

    return result;
  }

  std::string MakeLink(const mitk::RestRequest& request, std::size_t offset)
  {
    std::string link = EncodePath(request.Path) + "?";

    for (const auto& [name, value] : request.QueryParams)
    {
      if (name != "offset")
        link += httplib::encode_query_component(name) + "=" + httplib::encode_query_component(value) + "&";
    }

    return link + "offset=" + std::to_string(offset);
  }
}

mitk::RestPage mitk::RestPage::FromRequest(const RestRequest& request)
{
  RestPage page;
  page.Limit = std::clamp<std::size_t>(ParseCount(request, "limit", DefaultLimit), 1, MaxLimit);
  page.Offset = ParseCount(request, "offset", 0);
  return page;
}

std::size_t mitk::RestPage::GetCount(std::size_t totalCount) const
{
  return Offset < totalCount ? std::min(Limit, totalCount - Offset) : 0;
}

nlohmann::json mitk::RestPage::MakeMeta(const RestRequest& request, std::size_t totalCount) const
{
  const auto returnedCount = this->GetCount(totalCount);

  nlohmann::json meta = {
    { "total_count", totalCount },
    { "returned_count", returnedCount },
    { "limit", Limit },
    { "offset", Offset }
  };

  auto links = nlohmann::json::object();

  if (Offset > 0)
    links["prev"] = MakeLink(request, Offset > Limit ? Offset - Limit : 0);

  if (Offset + returnedCount < totalCount)
    links["next"] = MakeLink(request, Offset + Limit);

  if (!links.empty())
    meta["links"] = links;

  return meta;
}
