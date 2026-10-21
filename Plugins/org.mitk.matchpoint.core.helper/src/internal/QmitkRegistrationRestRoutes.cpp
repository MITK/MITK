/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkRegistrationRestRoutes.h"

#include <mitkErrorResponse.h>
#include <mitkException.h>
#include <mitkExceptionMacro.h>
#include <mitkIRestServerService.h>
#include <mitkLog.h>
#include <mitkMAPAlgorithmCatalog.h>
#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMAPAlgorithmProfile.h>
#include <mitkRestPagination.h>

#include <mapMetaPropertyAlgorithmInterface.h>

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string_view>

using mitk::ErrorResponse;
using mitk::MAPAlgorithmCatalog;
using mitk::RestException;
using mitk::RestRequest;
using mitk::RestResponse;
using mitk::RestRoute;

namespace
{
  const std::string AlgorithmsPath = "/registration/algorithms";

  [[noreturn]] void Throw(const std::string& code, const std::string& title, const std::string& detail, int status, const std::string& path)
  {
    throw RestException(ErrorResponse::Create(code, title, detail, status, path));
  }

  nlohmann::json ToJson(const std::vector<std::string>& values)
  {
    return values.empty() ? nlohmann::json(nullptr) : nlohmann::json(values);
  }

  template <typename T>
  nlohmann::json ToJson(const std::optional<T>& value)
  {
    return value.has_value() ? nlohmann::json(*value) : nlohmann::json(nullptr);
  }

  /** Percent-encodes what a path segment cannot hold as it is; MITK's algorithm ids need nothing. */
  std::string EncodePathSegment(const std::string& text)
  {
    std::ostringstream result;

    for (const auto c : text)
    {
      const auto u = static_cast<unsigned char>(c);

      if (std::isalnum(u) != 0 || std::string_view("-._~!$&'()*+,;=:@").find(c) != std::string_view::npos)
        result << c;
      else
        result << '%' << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(u) << std::nouppercase << std::dec;
    }

    return result.str();
  }

  /** The router decodes a path before it splits it into segments, so an id with a slash cannot be addressed. */
  nlohmann::json GetLocation(const std::string& id)
  {
    if (std::string::npos != id.find('/'))
      return nullptr;

    return "/api/v1" + AlgorithmsPath + "/" + EncodePathSegment(id);
  }

  mitk::MAPAlgorithmProfile GetProfile(const MAPAlgorithmCatalog::DLLInfoType& info)
  {
    return mitk::MAPAlgorithmProfile::Parse(info.getAlgorithmUID(), info.getAlgorithmProfileStr());
  }

  nlohmann::json DescribeProfile(const mitk::MAPAlgorithmProfile& profile, bool complete)
  {
    nlohmann::json json = {
      { "id", profile.m_Id },
      { "location", GetLocation(profile.m_Id) },
      { "namespace", profile.m_Namespace },
      { "name", profile.m_Name },
      { "version", profile.m_Version },
      { "build_tag", profile.m_BuildTag },
      { "description", profile.m_Description },
      { "data_type", ToJson(profile.m_DataType) },
      { "dimensions", { { "moving", ToJson(profile.m_MovingDimensions) }, { "target", ToJson(profile.m_TargetDimensions) } } },
      { "modality", { { "moving", ToJson(profile.m_MovingModality) }, { "target", ToJson(profile.m_TargetModality) } } },
      { "subject", ToJson(profile.m_Subject) },
      { "object", ToJson(profile.m_Object) },
      { "transform_model", ToJson(profile.m_TransformModel) },
      { "transform_domain", ToJson(profile.m_TransformDomain) },
      { "metric", ToJson(profile.m_Metric) },
      { "optimization", ToJson(profile.m_Optimization) },
      { "resolution_style", ToJson(profile.m_ResolutionStyle) },
      { "deterministic", ToJson(profile.m_Deterministic) },
      { "computation_style", ToJson(profile.m_ComputationStyle) },
      { "keywords", ToJson(profile.m_Keywords) }
    };

    if (complete)
    {
      json["contact"] = ToJson(profile.m_Contact);
      json["terms"] = ToJson(profile.m_Terms);
      json["citation"] = ToJson(profile.m_Citation);
    }

    return json;
  }

  std::optional<std::string> GetText(const RestRequest& request, const std::string& name)
  {
    const auto value = request.GetQueryParam(name);

    if (value.has_value() && value->empty())
      throw RestException(ErrorResponse::InvalidRequest(name + " must not be empty.", request.Path));

    return value;
  }

  mitk::MAPAlgorithmFilter GetFilter(const RestRequest& request)
  {
    mitk::MAPAlgorithmFilter filter;

    if (const auto dataType = request.GetQueryParam("data_type"); dataType.has_value())
    {
      if (*dataType == "image")
        filter.m_DataType = mitk::MAPAlgorithmFilter::DataType::Image;
      else if (*dataType == "point_set")
        filter.m_DataType = mitk::MAPAlgorithmFilter::DataType::PointSet;
      else
        throw RestException(ErrorResponse::InvalidRequest("data_type must be image or point_set.", request.Path));
    }

    if (const auto dimension = request.GetQueryParam("dimension"); dimension.has_value())
    {
      if (dimension->empty() || dimension->size() > 2 || !std::all_of(dimension->begin(), dimension->end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        throw RestException(ErrorResponse::InvalidRequest("dimension must be a whole number, like 3.", request.Path));

      filter.m_Dimension = static_cast<unsigned int>(std::stoul(*dimension));
    }

    filter.m_TransformModel = GetText(request, "transform_model");
    filter.m_Modality = GetText(request, "modality");
    filter.m_Keyword = GetText(request, "keyword");
    filter.m_Search = GetText(request, "search");

    return filter;
  }

  std::string GetValueTypeName(mitk::MAPAlgorithmParameterHelper::ParameterType type)
  {
    using ParameterType = mitk::MAPAlgorithmParameterHelper::ParameterType;

    switch (type)
    {
      case ParameterType::Bool: return "bool";
      case ParameterType::Int: return "int";
      case ParameterType::UnsignedInt: return "unsigned_int";
      case ParameterType::Long: return "long";
      case ParameterType::UnsignedLong: return "unsigned_long";
      case ParameterType::Float: return "float";
      case ParameterType::Double: return "double";
      case ParameterType::String: return "string";
      case ParameterType::DoubleArray: return "double_array";
    }

    mitkThrow() << "Unknown parameter type " << static_cast<int>(type) << ".";
  }

  nlohmann::json DescribeCapabilities(const mitk::MAPAlgorithmCapabilities& capabilities)
  {
    auto inputs = nlohmann::json::array();

    if (capabilities.m_ImageInput)
      inputs.push_back("image");
    if (capabilities.m_PointSetInput)
      inputs.push_back("point_set");

    nlohmann::json iterative = nullptr;
    if (capabilities.m_Iterative.has_value())
      iterative = { { "max_iterations", ToJson(capabilities.m_Iterative->m_MaxIterations) } };

    nlohmann::json multiResolution = nullptr;
    if (capabilities.m_MultiResolution.has_value())
    {
      multiResolution = {
        { "levels", capabilities.m_MultiResolution->m_Levels },
        { "moving_schedule", capabilities.m_MultiResolution->m_MovingSchedule },
        { "target_schedule", capabilities.m_MultiResolution->m_TargetSchedule }
      };
    }

    return {
      { "inputs", inputs },
      { "masks", capabilities.m_Masks },
      { "stoppable", capabilities.m_Stoppable },
      { "iterative", iterative },
      { "multi_resolution", multiResolution }
    };
  }

  /** Adds parameters, parameter_info and unsupported_parameters of the algorithm to json. */
  void DescribeParameters(const MAPAlgorithmCatalog::AlgorithmType& algorithm, nlohmann::json& json)
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    auto parameters = nlohmann::json::object();
    auto parameterInfo = nlohmann::json::object();
    auto unsupported = nlohmann::json::array();

    if (const auto* metaAlgorithm = dynamic_cast<const ParameterHelper::AlgorithmType*>(&algorithm))
    {
      for (const auto& info : metaAlgorithm->getPropertyInfos())
      {
        const auto type = ParameterHelper::GetParameterType(*info);

        if (!type.has_value())
        {
          unsupported.push_back({ { "name", info->getName() }, { "type_name", info->getTypeName() } });
          continue;
        }

        parameterInfo[info->getName()] = {
          { "value_type", GetValueTypeName(*type) },
          { "readable", info->isReadable() },
          { "writable", info->isWritable() }
        };

        if (info->isReadable())
        {
          // A value outside the range of its MITK property cannot be shown, but the
          // parameter can still be set; parameter_info lists it.
          try
          {
            parameters[info->getName()] = mitk::ConvertPropertyToSelfContainedJson(ParameterHelper::GetParameterValue(*metaAlgorithm, *info));
          }
          catch (const mitk::MAPAlgorithmParameterException& e)
          {
            MITK_WARN << "Cannot show the default of parameter " << info->getName() << ": " << e.GetDescription();
          }
        }
      }
    }

    json["parameters"] = parameters;
    json["parameter_info"] = parameterInfo;
    json["unsupported_parameters"] = unsupported;
  }

  /**
   * Answers for GET /registration/algorithms/{id}. Each answer instantiates the algorithm, so
   * answers are kept until the catalogue is scanned again; a scan may give an id another build.
   */
  class AlgorithmDetails
  {
  public:
    nlohmann::json Get(const std::string& id, const std::string& path)
    {
      auto& catalog = MAPAlgorithmCatalog::GetInstance();
      const auto scanCount = catalog.GetScanCount();
      const auto entry = catalog.FindEntry(id);

      if (!entry.has_value())
      {
        Throw("ALGORITHM_NOT_FOUND", "Not Found", "The catalogue has no algorithm " + id +
          ". GET /api/v1/registration/algorithms lists the algorithms.", 404, path);
      }

      const auto buildTag = entry->m_Builds.front()->getAlgorithmUID().getBuildTag();

      {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto cached = m_Cache.find(entry->m_Id);

        if (m_Cache.end() != cached && cached->second.m_ScanCount == scanCount && cached->second.m_BuildTag == buildTag)
          return cached->second.m_Details;
      }

      MAPAlgorithmCatalog::AlgorithmType::Pointer algorithm;

      try
      {
        algorithm = catalog.CreateAlgorithm(*entry);
      }
      catch (const mitk::Exception& e)
      {
        Throw("REGISTRATION_FAILED", "Unprocessable Entity", "Cannot load the algorithm " + entry->m_Id + ": " +
          e.GetDescription(), 422, path);
      }

      auto builds = nlohmann::json::array();
      bool inUse = true;
      for (const auto& build : entry->m_Builds)
      {
        builds.push_back({ { "build_tag", build->getAlgorithmUID().getBuildTag() }, { "in_use", inUse } });
        inUse = false;
      }

      nlohmann::json details = {
        { "algorithm", DescribeProfile(GetProfile(*entry->m_Builds.front()), true) },
        { "builds", builds },
        { "capabilities", DescribeCapabilities(mitk::MAPAlgorithmCapabilities::Get(*algorithm)) }
      };
      DescribeParameters(*algorithm, details);

      std::lock_guard<std::mutex> lock(m_Mutex);
      m_Cache[entry->m_Id] = { scanCount, buildTag, details };
      return details;
    }

  private:
    struct CachedDetails
    {
      unsigned long m_ScanCount = 0;
      std::string m_BuildTag;
      nlohmann::json m_Details;
    };

    std::mutex m_Mutex;
    std::map<std::string, CachedDetails> m_Cache;
  };
}

std::vector<RestRoute> CreateRegistrationRoutes([[maybe_unused]] mitk::IRestServerService* server)
{
  std::vector<RestRoute> routes;

  RestRoute listAlgorithms;
  listAlgorithms.Method = "GET";
  listAlgorithms.Path = AlgorithmsPath;
  listAlgorithms.Summary = "List the registration algorithms that MITK finds, with their profiles";
  listAlgorithms.Description =
    "The algorithms of the Registration Algorithm Browser: the algorithm DLLs in the search locations of the user's "
    "preferences. Reads their profiles; no algorithm is instantiated. Query parameters, all optional and combined: "
    "data_type, image or point_set; transform_model, like rigid, translation, affine or deformable; dimension, which "
    "moving and target dimension both equal; modality, like CT or MR, which matches algorithms that name it or take any "
    "modality; keyword, which equals one of the keywords; search, text in the name, description or keywords; limit "
    "(default 50, at most 1000) and offset. Text comparisons ignore case. Returns {data: [algorithm], meta: "
    "{total_count, returned_count, limit, offset, links}}, one entry per algorithm id: {id, location, namespace, name, "
    "version, build_tag, description, data_type, dimensions: {moving, target}, modality: {moving, target}, subject, "
    "object, transform_model, transform_domain, metric, optimization, resolution_style, deterministic, "
    "computation_style, keywords}. The profile fields are lists of what the profile states, null if it states "
    "nothing; deterministic is true or null (not stated). id is namespace::name::version and stays the same across "
    "builds of an algorithm: remember algorithms by it and reach them through location, which is null for ids with a "
    "slash. build_tag is the one of the build in use. If no algorithm is found, meta.hint says where the user sets the "
    "search locations. Errors: 400 INVALID_REQUEST for an invalid query parameter.";
  listAlgorithms.Handler = [](const RestRequest& request) {
    const auto filter = GetFilter(request);
    const auto page = mitk::RestPage::FromRequest(request);
    auto& catalog = MAPAlgorithmCatalog::GetInstance();
    const auto entries = catalog.GetEntries();

    std::vector<nlohmann::json> matches;
    for (const auto& entry : entries)
    {
      const auto profile = GetProfile(*entry.m_Builds.front());

      if (filter.Matches(profile))
        matches.push_back(DescribeProfile(profile, false));
    }

    auto data = nlohmann::json::array();
    const auto count = page.GetCount(matches.size());
    for (std::size_t index = page.Offset; index < page.Offset + count; ++index)
      data.push_back(matches[index]);

    auto meta = page.MakeMeta(request, matches.size());

    if (entries.empty())
    {
      std::string hint = "MITK found no registration algorithms. The user sets where MITK searches for them in the "
        "preferences of the Registration Algorithm Browser.";

      for (const auto& error : catalog.GetScanErrors())
        hint += " " + error;

      meta["hint"] = hint;
    }

    return RestResponse::FromDataWithMeta(data, meta);
  };
  routes.push_back(listAlgorithms);

  auto details = std::make_shared<AlgorithmDetails>();

  RestRoute getAlgorithm;
  getAlgorithm.Method = "GET";
  getAlgorithm.Path = AlgorithmsPath + "/:id";
  getAlgorithm.Summary = "Get the profile, capabilities and parameters of a registration algorithm";
  getAlgorithm.Description =
    "Path parameter: the algorithm id, namespace::name::version; use the location that GET "
    "/api/v1/registration/algorithms gives. The algorithm is instantiated once per scan of the catalogue to read what "
    "it can do. Returns {data: {algorithm, builds, capabilities, parameters, parameter_info, unsupported_parameters}}. "
    "algorithm is the entry of the list plus contact, terms and citation. builds lists the DLLs that provide the id, "
    "in search order, as {build_tag, in_use}; the first is in use for details and runs. capabilities is {inputs, a list "
    "of image and point_set; masks, whether runs take masks; stoppable, whether a run can be stopped, and only then "
    "cancelled; iterative, null or {max_iterations}, the maximum of a resolution level, null if not known; "
    "multi_resolution, null or {levels, "
    "moving_schedule, target_schedule}, the scaling factors per level and dimension}. parameters holds the default "
    "value of each readable parameter by name, in the property JSON of node properties: plain JSON for the bool, int, "
    "long, float and string parameters, {type, value} with the MITK property type for the others. parameter_info gives "
    "per parameter {value_type: bool, int, unsigned_int, long, unsigned_long, float, double, string or double_array; "
    "readable; writable}. unsupported_parameters lists {name, type_name} of parameters of other types, which cannot "
    "be set. MatchPoint gives parameters no description, unit or range; their meaning comes from the profile and the "
    "names. TransformParameters are raw ITK values (Euler3D: the rotations around x, y and z in radians, then the "
    "translation in mm). Algorithms built sealed expose no parameters. Errors: 404 ALGORITHM_NOT_FOUND, the catalogue "
    "has no algorithm with the id; 422 REGISTRATION_FAILED, the DLL cannot be loaded or gives no algorithm.";
  getAlgorithm.Handler = [details](const RestRequest& request) {
    return RestResponse::FromData(details->Get(request.PathParams.at("id"), request.Path));
  };
  routes.push_back(getAlgorithm);

  return routes;
}
