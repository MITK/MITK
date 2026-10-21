/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRestPagination_h
#define mitkRestPagination_h

#include <mitkRestRoute.h>

#include <MitkRESTAPIExports.h>

#include <nlohmann/json.hpp>

#include <cstddef>

namespace mitk
{
  /**
   * \brief The page of a collection that a request asks for, for routes that answer with
   *        collections as the API's own collection endpoints do.
   *
   * Requests choose the page with the query parameters limit (default 50, at most 1000) and
   * offset (default 0).
   */
  struct MITKRESTAPI_EXPORT RestPage
  {
    static constexpr std::size_t DefaultLimit = 50;
    static constexpr std::size_t MaxLimit = 1000;

    std::size_t Limit = DefaultLimit;
    std::size_t Offset = 0;

    /**
     * \brief The page a request asks for.
     *
     * A limit outside 1 to MaxLimit is clamped, as the API's own collection endpoints do.
     *
     * \throw RestException with status 400 if limit or offset is no whole number, or offset is negative.
     */
    static RestPage FromRequest(const RestRequest& request);

    /** \brief The number of items of a collection of totalCount items that are on the page. */
    std::size_t GetCount(std::size_t totalCount) const;

    /**
     * \brief The meta object of a collection answer.
     *
     * Holds total_count, returned_count, limit, offset and, if there are items before or after
     * the page, links with prev and next: the request's path and query with another offset.
     */
    nlohmann::json MakeMeta(const RestRequest& request, std::size_t totalCount) const;
  };
}

#endif
