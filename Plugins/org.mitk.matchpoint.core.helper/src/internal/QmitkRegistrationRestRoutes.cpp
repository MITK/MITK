/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkRegistrationRestRoutes.h"

#include <QmitkMappingJob.h>
#include <QmitkRegistrationJob.h>

#include <mitkCoreServices.h>
#include <mitkDataMappingHelper.h>
#include <mitkErrorResponse.h>
#include <mitkException.h>
#include <mitkExceptionMacro.h>
#include <mitkIProgressService.h>
#include <mitkIRestServerService.h>
#include <mitkImageTimeSelector.h>
#include <mitkLabelSetImage.h>
#include <mitkLabelSetImageConverter.h>
#include <mitkLog.h>
#include <mitkMAPAlgorithmCatalog.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMAPAlgorithmProfile.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkMaskedAlgorithmHelper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkMultiLabelPredicateHelper.h>
#include <mitkNodePredicateDataType.h>
#include <mitkPointSet.h>
#include <mitkProgressTask.h>
#include <mitkProperties.h>
#include <mitkRegEvalStyleProperty.h>
#include <mitkRegEvalWipeStyleProperty.h>
#include <mitkRegEvaluationObject.h>
#include <mitkRegVisHelper.h>
#include <mitkRegVisPropertyTags.h>
#include <mitkRegistrationHelper.h>
#include <mitkRegistrationKernelHelper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkRegistrationTimeSelection.h>
#include <mitkRelationDestinationResolver.h>
#include <mitkRenderWindowBridge.h>
#include <mitkRenderingManager.h>
#include <mitkRestGuiThread.h>
#include <mitkRestHelpers.h>
#include <mitkRestPagination.h>
#include <mitkRestPoints.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkTimeNavigationController.h>
#include <mitkUIDHelper.h>

#include <mapMetaPropertyAlgorithmInterface.h>
#include <mapRegistration.h>

#include <QThreadPool>

#include <vnl/vnl_det.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <sstream>
#include <string_view>

using mitk::ErrorResponse;
using mitk::MAPAlgorithmCatalog;
using mitk::MAPRegistrationWrapper;
using mitk::RestException;
using mitk::RestJob;
using mitk::RestRequest;
using mitk::RestResponse;
using mitk::RestRoute;

namespace
{
  const std::string ClosingMessage = "The application is closing; the result is discarded.";

  const std::string AlgorithmsPath = "/registration/algorithms";
  const std::string RegistrationsPath = "/registration/registrations";
  const std::string MappingsPath = "/registration/mappings";
  const std::string RelationsPath = "/registration/relations";
  const std::string EvaluationsPath = "/registration/evaluations";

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
    nlohmann::json Get(MAPAlgorithmCatalog& catalog, const std::string& id, const std::string& path)
    {
      const auto scanCount = catalog.GetScanCount();
      const auto entry = catalog.FindEntry(id);

      if (!entry.has_value())
      {
        mitk::ThrowRestError("ALGORITHM_NOT_FOUND", "Not Found", "The catalogue has no algorithm " + id +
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
        mitk::ThrowRestError("REGISTRATION_FAILED", "Unprocessable Entity", "Cannot load the algorithm " + entry->m_Id + ": " +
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

  using KernelStatus = MAPRegistrationWrapper::KernelStatus;
  using Registration3DType = ::map::core::Registration<3, 3>;

  [[noreturn]] void ThrowValidationErrors(const nlohmann::json& errors, const std::string& path)
  {
    std::string message = "The request is invalid.";

    for (const auto& error : errors)
      message += " " + error["field"].get<std::string>() + ": " + error["message"].get<std::string>();

    auto response = ErrorResponse::InvalidRequest(message, path);
    response["error"]["validation_errors"] = errors;
    throw RestException(response);
  }

  void AddValidationError(nlohmann::json& errors, const std::string& field, const std::string& message)
  {
    errors.push_back({ { "field", field }, { "message", message } });
  }

  /** \param fields How the request names the fields that gave the transform, for the validation errors.
      \param fallback The field named if fields is empty. */
  [[noreturn]] void ThrowNonFiniteTransform(const std::vector<std::string>& fields, const std::string& fallback, const std::string& path)
  {
    nlohmann::json errors = nlohmann::json::array();

    for (const auto& field : fields.empty() ? std::vector<std::string>{ fallback } : fields)
      AddValidationError(errors, field, "Gives a transform or an inverse with values that are not finite.");

    ThrowValidationErrors(errors, path);
  }

  /** \param reason details.reason. */
  [[noreturn]] void ThrowUnsupportedData(const std::string& detail, const std::string& reason, const std::string& path)
  {
    auto response = ErrorResponse::Create("UNSUPPORTED_DATA", "Unprocessable Entity", detail, 422, path);
    response["error"]["details"] = { { "reason", reason } };
    throw RestException(response);
  }

  mitk::DataStorage::Pointer GetDataStorage(const mitk::IRestServerService& server, const std::string& path)
  {
    auto storage = server.GetDataStorage();

    if (storage.IsNull())
      throw RestException(ErrorResponse::DataStorageNotAvailable(path));

    return storage;
  }

  /** \param name How the request names the field, like "moving_mask.segmentation". */
  mitk::DataNodeHandle FindNode(const mitk::IRestServerService& server, const nlohmann::json& object, const std::string& key,
    const std::string& name, const std::string& path)
  {
    if (!object.contains(key) || !object[key].is_string())
      throw RestException(ErrorResponse::InvalidRequest("\"" + name + "\" must be the uid of a node.", path));

    return mitk::FindRestNode(server, object[key].get<std::string>(), path);
  }

  /** The registration of a node of a registration path. Call in the GUI thread. */
  MAPRegistrationWrapper* GetRegistration(mitk::DataNode* node, const std::string& uid, const std::string& path)
  {
    auto* registration = dynamic_cast<MAPRegistrationWrapper*>(node->GetData());

    if (nullptr == registration)
    {
      mitk::ThrowRestError("REGISTRATION_NOT_FOUND", "Not Found", "The node " + uid + " (\"" + node->GetName() + "\") holds no registration.",
        404, path);
    }

    return registration;
  }

  const Registration3DType* Get3DRegistration(const MAPRegistrationWrapper& registration)
  {
    return dynamic_cast<const Registration3DType*>(registration.GetRegistration());
  }

  std::string ToJson(KernelStatus status)
  {
    switch (status)
    {
      case KernelStatus::Available: return "available";
      case KernelStatus::Lazy: return "lazy";
      case KernelStatus::Missing: return "missing";
    }

    mitkThrow() << "Unknown kernel status " << static_cast<int>(status) << ".";
  }

  std::string ToJson(mitk::MappingDirection direction)
  {
    switch (direction)
    {
      case mitk::MappingDirection::Direct: return "direct";
      case mitk::MappingDirection::Inverse: return "inverse";
    }

    mitkThrow() << "Unknown mapping direction " << static_cast<int>(direction) << ".";
  }

  /**
   * Call in the GUI thread, where the kernels are replaced. A mapping or precompute job may generate a lazy kernel
   * meanwhile, so that a lazy status can be outdated.
   */
  KernelStatus GetKernelStatus(const MAPRegistrationWrapper& registration, mitk::MappingDirection direction)
  {
    return mitk::MappingDirection::Direct == direction ? registration.GetDirectKernelStatus() : registration.GetInverseKernelStatus();
  }

  /** A node's UID as answers give it: null once the node is no longer in the data storage, where it has none. */
  nlohmann::json UidOrNull(const mitk::IRestServerService& server, mitk::DataNode* node)
  {
    const auto uid = server.GetNodeUid(node);
    return uid.empty() ? nlohmann::json() : nlohmann::json(uid);
  }

  /**
   * How an error names a node: by the UID the request gave for it, which names it also once the user
   * removed it meanwhile; a node the route found itself by its UID now.
   */
  std::string NameInError(const std::optional<std::string>& requestUid, mitk::DataNode* node, const mitk::IRestServerService& server)
  {
    return requestUid.has_value() ? *requestUid : server.GetNodeUid(node);
  }

  /** \param uid The node uid of the registration, for the precompute endpoint a lazy kernel needs. */
  [[noreturn]] void ThrowKernelNotAvailable(const std::string& uid, mitk::MappingDirection direction, KernelStatus status,
    const std::string& path)
  {
    const auto name = ToJson(direction);
    const auto precompute = "/api/v1" + RegistrationsPath + "/" + uid + "/precompute";
    const bool lazy = KernelStatus::Lazy == status;

    auto error = ErrorResponse::Create("KERNEL_NOT_AVAILABLE", "Conflict", lazy
      ? "The " + name + " mapping of the registration is generated on first use, which can take minutes. Generate it "
        "first with POST " + precompute + " and {\"direction\": \"" + name + "\"}."
      : "The registration has no " + name + " kernel, and nothing to generate one from.", 409, path);
    error["error"]["details"] = { { "direction", name }, { "status", ToJson(status) },
      { "precompute", lazy ? nlohmann::json(precompute) : nlohmann::json() } };
    throw RestException(error);
  }

  /** Refuses a 3D registration whose kernel of the direction is not available. Call in the GUI thread. */
  void RequireKernel(const std::string& uid, const MAPRegistrationWrapper& registration, mitk::MappingDirection direction,
    const std::string& path)
  {
    if (const auto status = GetKernelStatus(registration, direction); KernelStatus::Available != status)
      ThrowKernelNotAvailable(uid, direction, status, path);
  }

  std::string ToJson(mitk::RelationLayer layer)
  {
    switch (layer)
    {
      case mitk::RelationLayer::Complete: return "complete";
      case mitk::RelationLayer::ID: return "id";
      case mitk::RelationLayer::Data: return "data";
      case mitk::RelationLayer::Legacy: return "legacy";
    }

    mitkThrow() << "Unknown relation layer " << static_cast<int>(layer) << ".";
  }

  template <typename TVector>
  nlohmann::json ToArray(const TVector& vector)
  {
    return { vector[0], vector[1], vector[2] };
  }

  template <typename TMatrix>
  nlohmann::json ToRows(const TMatrix& matrix)
  {
    auto rows = nlohmann::json::array();

    for (unsigned int row = 0; row < 3; ++row)
      rows.push_back({ matrix[row][0], matrix[row][1], matrix[row][2] });

    return rows;
  }

  nlohmann::json DescribeGeometry(const mitk::Geometry3D* geometry)
  {
    if (nullptr == geometry)
      return nullptr;

    const auto spacing = geometry->GetSpacing();
    auto direction = geometry->GetIndexToWorldTransform()->GetMatrix();

    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
        direction[row][column] /= spacing[column];
    }

    return {
      { "origin_mm", ToArray(geometry->GetOrigin()) },
      { "spacing_mm", ToArray(spacing) },
      { "size", { std::lround(geometry->GetExtent(0)), std::lround(geometry->GetExtent(1)), std::lround(geometry->GetExtent(2)) } },
      { "direction", ToRows(direction) }
    };
  }

  /** \param complete Whether to describe the kernel completely, or only by status and model. */
  nlohmann::json DescribeKernel(const mitk::RegistrationKernelFacts& facts, bool complete)
  {
    nlohmann::json model = nullptr;

    if (facts.m_Model.has_value())
      model = mitk::RegistrationKernelModel::Matrix == *facts.m_Model ? "matrix" : "field";

    nlohmann::json json = { { "status", ToJson(facts.m_Status) }, { "model", model } };

    if (!complete)
      return json;

    nlohmann::json affine = nullptr;

    if (facts.m_Decomposition.has_value())
    {
      const auto& decomposition = *facts.m_Decomposition;
      affine = {
        { "matrix", ToRows(decomposition.m_Matrix) },
        { "offset_mm", ToArray(decomposition.m_Offset) },
        { "rigid", decomposition.m_Rigid.has_value() }
      };

      if (decomposition.m_Rigid.has_value())
      {
        affine["center_mm"] = ToArray(decomposition.m_Rigid->m_Center);
        affine["translation_mm"] = ToArray(decomposition.m_Rigid->m_Translation);
        affine["rotation_deg"] = ToArray(decomposition.m_Rigid->m_RotationDeg);
      }
    }

    json["model_name"] = ToJson(facts.m_ModelName);
    json["affine"] = affine;
    json["field"] = DescribeGeometry(facts.m_Field);
    json["limited_to"] = DescribeGeometry(facts.m_LimitedTo);
    return json;
  }

  nlohmann::json DescribeNode(mitk::DataNode* node, const mitk::IRestServerService& server)
  {
    const auto* data = node->GetData();

    return {
      { "uid", UidOrNull(server, node) },
      { "name", node->GetName() },
      { "data_type", nullptr != data ? nlohmann::json(data->GetNameOfClass()) : nlohmann::json() }
    };
  }

  /** A NodeRef: the node a relation points to, or why there is none. */
  nlohmann::json DescribeNodeRef(const mitk::RelationDestination& destination, const mitk::IRestServerService& server)
  {
    using Status = mitk::RelationDestination::Status;

    switch (destination.status)
    {
      case Status::NoRelation:
        return nullptr;

      case Status::Resolved:
      {
        auto json = DescribeNode(destination.node, server);
        json["relation"] = ToJson(destination.layer);
        return json;
      }

      case Status::Ambiguous:
      {
        auto candidates = nlohmann::json::array();

        for (const auto& candidate : destination.candidates)
          candidates.push_back({ { "uid", UidOrNull(server, candidate) }, { "name", candidate->GetName() } });

        return { { "uid", nullptr }, { "ambiguous", true }, { "candidates", candidates } };
      }

      case Status::Unresolved:
      {
        const auto& stored = destination.reference;
        auto reference = nlohmann::json::object();

        if (!stored.dataUID.empty())
          reference["data_uid"] = stored.dataUID;
        if (!stored.sopInstanceUIDs.empty())
          reference["sop_instance_uids"] = stored.sopInstanceUIDs;
        if (!stored.seriesInstanceUID.empty())
          reference["series_instance_uid"] = stored.seriesInstanceUID;

        return { { "uid", nullptr }, { "loaded", false }, { "reference", reference } };
      }
    }

    mitkThrow() << "Unknown relation status " << static_cast<int>(destination.status) << ".";
  }

  struct RegistrationRelations
  {
    mitk::RelationDestination m_Moving;
    mitk::RelationDestination m_Target;
  };

  /** Call in the GUI thread, which owns the data storage. */
  RegistrationRelations ResolveRegistrationRelations(const MAPRegistrationWrapper& registration, const mitk::DataStorage& storage)
  {
    return {
      mitk::ResolveRelationDestination(*mitk::RegistrationMovingDataRelationRule::New(), &registration, storage),
      mitk::ResolveRelationDestination(*mitk::RegistrationTargetDataRelationRule::New(), &registration, storage)
    };
  }

  /** How the node is related through registrations, in both directions. Call in the GUI thread, which owns the data storage. */
  nlohmann::json DescribeRelations(const mitk::DataNode* node, const mitk::DataStorage& storage, const mitk::IRestServerService& server)
  {
    auto relations = nlohmann::json::array();
    const auto* data = node->GetData();

    if (nullptr == data)
      return relations;

    const std::array<mitk::PropertyRelationRuleBase::ConstPointer, 4> rules = {
      mitk::RegistrationMovingDataRelationRule::New(),
      mitk::RegistrationTargetDataRelationRule::New(),
      mitk::MappingInputRelationRule::New(),
      mitk::MappingRegistrationRelationRule::New()
    };

    for (const auto& rule : rules)
    {
      const auto makeRelation = [&rule](bool nodeIsSource, const nlohmann::json& other) {
        return nlohmann::json{
          { "rule", rule->GetDisplayName() },
          { "role", nodeIsSource ? rule->GetSourceRoleName() : rule->GetDestinationRoleName() },
          { "other_role", nodeIsSource ? rule->GetDestinationRoleName() : rule->GetSourceRoleName() },
          { "other", other }
        };
      };

      if (rule->IsSourceCandidate(data))
      {
        const auto destination = mitk::ResolveRelationDestination(*rule, data, storage);

        if (mitk::RelationDestination::Status::NoRelation != destination.status)
          relations.push_back(makeRelation(true, DescribeNodeRef(destination, server)));
      }

      for (const auto& source : mitk::FindRelationSources(*rule, node, storage))
      {
        auto other = DescribeNode(source.node, server);
        other["relation"] = ToJson(source.layer);
        auto relation = makeRelation(false, other);

        if (source.ambiguous)
          relation["ambiguous"] = true;

        relations.push_back(relation);
      }
    }

    return relations;
  }

  /** The stored algorithm UID: MatchPoint's AlgorithmUID tag, which .mapr files keep, else the property MITK writes. */
  std::optional<std::string> GetAlgorithmUID(const MAPRegistrationWrapper& registration)
  {
    std::string uid;

    if (registration.GetTagValue(::map::tags::AlgorithmUID, uid) && !uid.empty())
      return uid;

    if (const auto property = registration.GetConstProperty(mitk::Prop_RegAlgUsed); property.IsNotNull())
    {
      uid = property->GetValueAsString();

      if (!uid.empty())
        return uid;
    }

    return std::nullopt;
  }

  /** Looks the algorithm up in the catalogue, which may scan the search locations first; hence not in the GUI thread. */
  nlohmann::json DescribeAlgorithm(MAPAlgorithmCatalog& catalog, const std::optional<std::string>& uid)
  {
    if (!uid.has_value())
      return nullptr;

    const auto text = mitk::MAPAlgorithmUIDText::Parse(*uid);
    const auto entry = catalog.FindEntry(text.m_Id);

    return {
      { "id", text.m_Id },
      { "name", text.m_Name },
      { "build_tag", text.m_BuildTag.empty() ? nlohmann::json() : nlohmann::json(text.m_BuildTag) },
      { "location", entry.has_value() ? GetLocation(entry->m_Id) : nlohmann::json() }
    };
  }

  /** A registration as clients see it, but for its algorithm, which DescribeAlgorithm() adds outside the GUI thread. */
  struct RegistrationDescription
  {
    nlohmann::json m_Json;
    std::optional<std::string> m_AlgorithmUID;

    nlohmann::json Complete(MAPAlgorithmCatalog& catalog) const
    {
      auto json = m_Json;
      json["algorithm"] = DescribeAlgorithm(catalog, m_AlgorithmUID);
      return json;
    }
  };

  /**
   * Call in the GUI thread, where the kernels are replaced; a mapping or precompute job may generate a lazy kernel
   * meanwhile, so that a lazy status can be outdated. Never generates a kernel.
   *
   * \param complete Whether to describe everything, or only what the list of registrations shows.
   */
  RegistrationDescription DescribeRegistration(mitk::DataNode* node, const MAPRegistrationWrapper& registration,
    const RegistrationRelations& relations, const mitk::IRestServerService& server, bool complete)
  {
    nlohmann::json json = {
      { "uid", UidOrNull(server, node) },
      { "name", node->GetName() },
      { "moving", DescribeNodeRef(relations.m_Moving, server) },
      { "target", DescribeNodeRef(relations.m_Target, server) },
      { "direct", nullptr },
      { "inverse", nullptr }
    };

    if (const auto* registration3D = Get3DRegistration(registration); nullptr != registration3D)
    {
      json["direct"] = DescribeKernel(mitk::RegistrationKernelHelper::GetKernelFacts(registration3D->getDirectMapping()), complete);
      json["inverse"] = DescribeKernel(mitk::RegistrationKernelHelper::GetKernelFacts(registration3D->getInverseMapping()), complete);
    }

    if (complete)
    {
      nlohmann::json parameters = nullptr;

      for (const auto& [name, value] : mitk::MAPAlgorithmParameterHelper::GetStoredParameterValues(registration))
      {
        if (parameters.is_null())
          parameters = nlohmann::json::object();

        parameters[name] = mitk::ConvertPropertyToSelfContainedJson(value);
      }

      json["registration_uid"] = registration.GetRegistration()->getRegistrationUID();
      json["dimensions"] = { { "moving", registration.GetMovingDimensions() }, { "target", registration.GetTargetDimensions() } };
      json["parameters"] = parameters;
      json["tags"] = registration.GetTags();
    }

    return { json, GetAlgorithmUID(registration) };
  }

  struct MaskRequest
  {
    /** \brief How the request names the mask, "moving_mask" or "target_mask". */
    std::string m_Field;
    mitk::DataNodeHandle m_Segmentation;
    mitk::MultiLabelSegmentation::LabelValueType m_Label = 0;
  };

  std::optional<MaskRequest> GetMaskRequest(const mitk::IRestServerService& server, const nlohmann::json& body,
    const std::string& field, const std::string& path)
  {
    if (!body.contains(field) || body[field].is_null())
      return std::nullopt;

    const auto& mask = body[field];

    if (!mask.is_object() || !mask.contains("label") || !mask["label"].is_number_unsigned() ||
        mask["label"].get<std::uint64_t>() > std::numeric_limits<mitk::MultiLabelSegmentation::LabelValueType>::max())
    {
      throw RestException(ErrorResponse::InvalidRequest(
        "\"" + field + "\" must be {\"segmentation\": uid of a segmentation, \"label\": label value}.", path));
    }

    return MaskRequest{ field, FindNode(server, mask, "segmentation", field + ".segmentation", path),
      mask["label"].get<mitk::MultiLabelSegmentation::LabelValueType>() };
  }

  std::optional<mitk::TimeStepType> GetTimeStep(const nlohmann::json& body, const std::string& field, const std::string& path)
  {
    if (!body.contains(field) || body[field].is_null())
      return std::nullopt;

    if (!body[field].is_number_unsigned())
      throw RestException(ErrorResponse::InvalidRequest("\"" + field + "\" must be a time step: a whole number from 0.", path));

    return body[field].get<mitk::TimeStepType>();
  }

  /** Sets the overrides of a run body on the algorithm, by the type each parameter declares. */
  void SetParameters(MAPAlgorithmCatalog::AlgorithmType& algorithm, const nlohmann::json& parameters, const std::string& path)
  {
    namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

    if (!parameters.is_object())
      throw RestException(ErrorResponse::InvalidRequest("\"parameters\" must be an object of parameter values by name.", path));

    auto* metaAlgorithm = dynamic_cast<ParameterHelper::AlgorithmType*>(&algorithm);
    auto errors = nlohmann::json::array();

    for (const auto& [name, value] : parameters.items())
    {
      if (nullptr == metaAlgorithm)
      {
        AddValidationError(errors, "parameters." + name, "The algorithm has no parameters.");
        continue;
      }

      try
      {
        const auto info = ParameterHelper::GetParameterInfo(*metaAlgorithm, name);
        ParameterHelper::SetParameterValue(*metaAlgorithm, *info, *ParameterHelper::ConvertJsonToParameterValue(*info, value));
      }
      catch (const mitk::MAPAlgorithmParameterException& e)
      {
        AddValidationError(errors, "parameters." + name, e.GetDescription());
      }
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);
  }

  /** What a registration run of POST /registration/registrations shares with the signal handlers of its job. */
  struct RegistrationRun
  {
    mitk::IRestServerService* m_Server = nullptr;
    std::shared_ptr<QmitkRegistrationRouteState> m_State;
    std::shared_ptr<RestJob> m_Job;
    mitk::DataStorage::Pointer m_Storage;
    /** \brief The data of the request, whose time step the job registers; the result is related to them. */
    mitk::BaseData::Pointer m_MovingData;
    mitk::BaseData::Pointer m_TargetData;
    std::string m_Name;
    std::string m_AlgorithmUID;
    mitk::RegistrationTimeSteps m_TimeSteps;
    bool m_Casted = false;

    /** \brief Set by the signal handlers, which all run in the job's thread. */
    double m_Fraction = -1.0;
    MAPRegistrationWrapper::Pointer m_Result;
    std::string m_Error;
  };

  std::string DescribeProgress(const QmitkRegistrationJob::RunProgress& progress)
  {
    std::ostringstream text;

    if (progress.m_Level.has_value() && progress.m_Levels.has_value())
      text << "Level " << *progress.m_Level << " of " << *progress.m_Levels;

    if (progress.m_Iteration.has_value())
    {
      text << (text.tellp() > 0 ? ", iteration " : "Iteration ") << *progress.m_Iteration;

      if (progress.m_MaxIterations.has_value())
        text << " of " << *progress.m_MaxIterations;
    }

    return text.str();
  }

  /**
   * Hands the end of work that ended outside a request, like a job's worker, to the GUI thread
   * without waiting for it. complete stores what the work gave and ends the job; what it throws
   * fails the job with failure and the description of the error. The worker needs no answer, so a
   * stopping server can neither hold the worker nor discard its result, and the closing
   * application cannot hold it.
   */
  void PostCompletion(const std::shared_ptr<QmitkRegistrationRouteState>& state, const mitk::IRestServerService& server,
    const std::shared_ptr<RestJob>& job, const std::string& failure, std::function<void()> complete)
  {
    // The closing application processes no events any more: the job would read running until the process ends.
    if (state->m_Stopped)
    {
      job->Fail(ClosingMessage);
      return;
    }

    server.Post([state, job, failure, complete = std::move(complete)]() {
      // Ended already: canceled through DELETE /api/v1/jobs/{id} meanwhile.
      if (job->HasEnded())
        return;

      // Once the data storage service is gone, Post() runs this in the worker's thread.
      if (state->m_Stopped)
      {
        job->Fail(ClosingMessage);
        return;
      }

      try
      {
        complete();
      }
      catch (const mitk::Exception& e)
      {
        job->Fail(failure + e.GetDescription());
      }
      catch (const std::exception& e)
      {
        job->Fail(failure + e.what());
      }
      catch (...)
      {
        job->Fail(failure + "unknown error.");
      }
    });
  }

  /** Ends the REST job of a run once its registration job has finished. Runs in the registration job's thread. */
  void FinishRun(const std::shared_ptr<RegistrationRun>& run, const QmitkRegistrationJob& job)
  {
    auto& restJob = *run->m_Job;

    // Ended already: canceled through DELETE /api/v1/jobs/{id}. Whatever the run gave is discarded.
    if (restJob.HasEnded())
      return;

    // The registration job delivers no registration after a cancel, also not one the algorithm completed.
    // Whether the job has ended cannot tell who canceled: RestJob::Cancel() requests the task's cancel
    // before it ends the job. A cancel the user gave in the Workbench fails the job, as the segmentation
    // routes do, so that a client does not take it for its own and start the work again.
    if (job.IsCanceledBeforeResult())
    {
      if (job.GetCancelOrigin().empty())
        restJob.Fail("The registration run was canceled in the Workbench. No registration was stored.");
      else
        restJob.Cancel();

      return;
    }

    if (run->m_Result.IsNull())
    {
      restJob.Fail(run->m_Error.empty() ? "The algorithm gave no registration." : run->m_Error);
      return;
    }

    nlohmann::json algorithm;
    try
    {
      // The writer tags the registration with the algorithm UID only if the algorithm did not.
      algorithm = DescribeAlgorithm(*run->m_State->m_Catalog, GetAlgorithmUID(*run->m_Result).value_or(run->m_AlgorithmUID));
    }
    catch (const mitk::Exception& e)
    {
      restJob.Fail(e.GetDescription());
      return;
    }
    catch (const std::exception& e)
    {
      restJob.Fail(e.what());
      return;
    }

    const auto stopCondition = job.GetStopCondition();

    PostCompletion(run->m_State, *run->m_Server, run->m_Job, "Cannot store the registration: ",
      [run, algorithm = std::move(algorithm), stopCondition]() {
        auto& restJob = *run->m_Job;
        auto node = mitk::generateRegistrationResultNode(run->m_Name, run->m_Result, run->m_AlgorithmUID, run->m_MovingData, run->m_TargetData);
        run->m_Storage->Add(node);

        try
        {
          auto registration = DescribeRegistration(node, *run->m_Result, ResolveRegistrationRelations(*run->m_Result, *run->m_Storage),
            *run->m_Server, true).m_Json;
          registration["algorithm"] = algorithm;

          restJob.Succeed({
            { "node", { { "uid", registration["uid"] }, { "name", node->GetName() }, { "data_type", run->m_Result->GetNameOfClass() } } },
            { "registration", registration },
            { "time_steps", { { "moving", run->m_TimeSteps.m_Moving }, { "target", run->m_TimeSteps.m_Target } } },
            { "stop_condition", stopCondition.empty() ? nlohmann::json() : nlohmann::json(stopCondition) },
            { "casted", run->m_Casted }
          });
        }
        catch (...)
        {
          run->m_Storage->Remove(node);
          throw;
        }

        // RestJob::Cancel() can end the job between the HasEnded() check and Succeed(), which then
        // changes nothing. A canceled job must not leave a result behind, so the node goes again.
        if (RestJob::State::Canceled == restJob.GetState())
          run->m_Storage->Remove(node);

        mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      });
  }

  /**
   * Starts the registration job of a run whose request is valid, unless a run is live. Call in
   * the GUI thread: the views construct their registration jobs there, so the check of the live
   * runs and the construction of this one cannot interleave with theirs.
   */
  std::shared_ptr<RestJob> StartRun(const std::shared_ptr<RegistrationRun>& run, MAPAlgorithmCatalog::AlgorithmType::Pointer algorithm,
    mitk::BaseData::ConstPointer movingInput, mitk::BaseData::ConstPointer targetInput, mitk::Image::ConstPointer movingMask,
    mitk::Image::ConstPointer targetMask, const std::string& description, const std::string& path)
  {
    if (QmitkRegistrationJob::GetLiveRunCount() > 0)
    {
      mitk::ThrowRestError("BUSY", "Conflict", "A registration run is in progress, started through REST or in a view, or a canceled "
        "run is still stopping. Wait until it has ended.", 409, path);
    }

    // The writers copy these into the deprecated legacy relation properties, as for runs of the views.
    mitk::EnsureUID(run->m_MovingData);
    mitk::EnsureUID(run->m_TargetData);

    const bool stoppable = mitk::MAPAlgorithmCapabilities::Get(*algorithm).m_Stoppable;

    // A constructed job counts as a live run until it is deleted, so it is held until it is started.
    auto job = std::make_unique<QmitkRegistrationJob>(algorithm, description);
    job->m_spMovingData = movingInput;
    job->m_spTargetData = targetInput;
    job->m_spMovingMask = movingMask;
    job->m_spTargetMask = targetMask;
    job->m_JobName = run->m_Name;

    // Without a context object, the handlers run directly in the job's thread, which has no event loop.
    auto* const pJob = job.get();
    const auto reportProgress = [run, pJob]() {
      const auto progress = pJob->GetRunProgress();
      run->m_Fraction = progress.m_Fraction.value_or(-1.0);
      run->m_Job->SetProgress(run->m_Fraction, DescribeProgress(progress));
    };

    QObject::connect(pJob, &QmitkRegistrationJob::AlgorithmIterated, reportProgress);
    QObject::connect(pJob, &QmitkRegistrationJob::LevelChanged, reportProgress);
    QObject::connect(pJob, &QmitkRegistrationJob::AlgorithmStatusChanged,
      [run](QString status) { run->m_Job->SetProgress(run->m_Fraction, status.toStdString()); });
    QObject::connect(pJob, &QmitkRegistrationJob::RegResultIsAvailable,
      [run](MAPRegistrationWrapper::Pointer result, const QmitkRegistrationJob*) { run->m_Result = result; });
    QObject::connect(pJob, &QmitkRegistrationJob::Error, [run](QString error) { run->m_Error = error.toStdString(); });
    QObject::connect(pJob, &QmitkRegistrationJob::Finished, [run, pJob]() { FinishRun(run, *pJob); });

    // The REST job comes last: once it exists, only the started job ends it.
    run->m_Job = run->m_Server->CreateJob(description, job->GetTaskId());

    // Captures only the task id: RestJob calls the handler also after the job object has deleted itself.
    if (const auto taskId = job->GetTaskId(); 0 != taskId && stoppable)
      run->m_Job->SetCancelHandler([taskId]() { mitk::CoreServices::GetProgressService()->RequestCancel(taskId); });

    job->setAutoDelete(true);
    QThreadPool::globalInstance()->start(job.release());
    return run->m_Job;
  }

  /** The body of POST /registration/registrations, checked as far as it can be outside the GUI thread. */
  struct RunRequest
  {
    MAPAlgorithmCatalog::AlgorithmType::Pointer m_Algorithm;
    mitk::DataNodeHandle m_MovingNode;
    mitk::DataNodeHandle m_TargetNode;
    std::string m_MovingUid;
    std::string m_TargetUid;
    std::optional<MaskRequest> m_MovingMask;
    std::optional<MaskRequest> m_TargetMask;
    std::optional<mitk::TimeStepType> m_MovingTimeStep;
    std::optional<mitk::TimeStepType> m_TargetTimeStep;
    std::optional<mitk::TimePointType> m_TimePoint;
    std::optional<std::string> m_Name;
  };

  /**
   * The mask volume of a mask request, at the time step of the mask that covers the start of its
   * image's time step. Adds what is wrong with the request to errors. Call in the GUI thread.
   */
  mitk::Image::ConstPointer SelectMask(const std::optional<MaskRequest>& request, const mitk::BaseData* data,
    mitk::TimeStepType timeStep, mitk::TimePointType timePoint, nlohmann::json& errors, const std::string& path)
  {
    if (!request.has_value())
      return nullptr;

    const auto* image = dynamic_cast<const mitk::Image*>(data);

    if (nullptr == image)
    {
      AddValidationError(errors, request->m_Field, "Masks are only for images.");
      return nullptr;
    }

    const auto& segmentationNode = request->m_Segmentation;
    const auto* segmentation = dynamic_cast<const mitk::MultiLabelSegmentation*>(segmentationNode->GetData());

    if (nullptr == segmentation)
    {
      AddValidationError(errors, request->m_Field + ".segmentation", "The node \"" + segmentationNode->GetName() + "\" is no segmentation.");
      return nullptr;
    }

    if (!mitk::GetMultiLabelSegmentationPredicate(image->GetGeometry())->CheckNode(segmentationNode.get()))
    {
      AddValidationError(errors, request->m_Field + ".segmentation",
        "The segmentation \"" + segmentationNode->GetName() + "\" does not have the geometry of its image.");
      return nullptr;
    }

    if (!segmentation->ExistLabel(request->m_Label))
    {
      AddValidationError(errors, request->m_Field + ".label",
        "The segmentation \"" + segmentationNode->GetName() + "\" has no label " + std::to_string(request->m_Label) + ".");
      return nullptr;
    }

    try
    {
      const auto maskTimeStep =
        mitk::SelectMaskTimeStep(*image->GetTimeGeometry(), timeStep, *segmentation->GetTimeGeometry(), timePoint);
      return mitk::SelectImageByTimeStep(mitk::CreateLabelMask(segmentation, request->m_Label), maskTimeStep).GetPointer();
    }
    catch (const mitk::NoDataAtTimePointException& e)
    {
      mitk::ThrowRestError("NO_DATA_AT_TIME_POINT", "Unprocessable Entity", e.GetDescription(), 422, path);
    }
  }

  /** Checks the data, time and masks of a run request and starts the run. Call in the GUI thread. */
  std::shared_ptr<RestJob> PrepareRun(const RunRequest& request, const std::shared_ptr<RegistrationRun>& run, const std::string& path)
  {
    auto* movingData = request.m_MovingNode->GetData();
    auto* targetData = request.m_TargetNode->GetData();

    for (const auto& [node, uid] : { std::pair(request.m_MovingNode, request.m_MovingUid), std::pair(request.m_TargetNode, request.m_TargetUid) })
    {
      const auto* data = node->GetData();

      if (nullptr == data)
        throw RestException(ErrorResponse::NoData(uid, path));

      if (nullptr == dynamic_cast<const mitk::Image*>(data) && nullptr == dynamic_cast<const mitk::PointSet*>(data))
      {
        ThrowUnsupportedData("The node \"" + node->GetName() + "\" holds a " + data->GetNameOfClass() +
          "; registrations take images and point sets.", "unsupported_type", path);
      }
    }

    const auto selectedTimePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();

    try
    {
      run->m_TimeSteps = mitk::SelectRegistrationTimeSteps(*movingData->GetTimeGeometry(), *targetData->GetTimeGeometry(),
        request.m_MovingTimeStep, request.m_TargetTimeStep, request.m_TimePoint, selectedTimePoint);
    }
    catch (const mitk::AmbiguousTimeSelectionException& e)
    {
      auto errors = nlohmann::json::array();
      AddValidationError(errors, "timepoint_ms", e.GetDescription());
      ThrowValidationErrors(errors, path);
    }
    catch (const mitk::InvalidTimeStepException& e)
    {
      throw RestException(ErrorResponse::InvalidRequest(e.GetDescription(), path));
    }
    catch (const mitk::NoDataAtTimePointException& e)
    {
      mitk::ThrowRestError("NO_DATA_AT_TIME_POINT", "Unprocessable Entity",
        std::string(e.GetDescription()) + " Select its time step with moving_time_step or target_time_step, or give timepoint_ms.", 422, path);
    }

    // Registering data onto itself gives nothing, and the helpers cannot access one image twice at once.
    if (request.m_MovingNode == request.m_TargetNode && run->m_TimeSteps.m_Moving == run->m_TimeSteps.m_Target)
    {
      throw RestException(ErrorResponse::InvalidRequest("Moving and target are the same data: the node \"" +
        request.m_MovingNode->GetName() + "\" at time step " + std::to_string(run->m_TimeSteps.m_Moving) + ".", path));
    }

    const auto movingInput = mitk::SelectRegistrationTimeStepData(*movingData, run->m_TimeSteps.m_Moving);
    const auto targetInput = mitk::SelectRegistrationTimeStepData(*targetData, run->m_TimeSteps.m_Target);

    auto check = mitk::MAPAlgorithmHelper::CheckError::none;
    mitk::MAPAlgorithmHelper(request.m_Algorithm).CheckData(movingInput, targetInput, check);

    if (mitk::MAPAlgorithmHelper::CheckError::wrongDimension == check)
      ThrowUnsupportedData("The algorithm does not register data of these dimensions.", "wrong_dimension", path);

    if (mitk::MAPAlgorithmHelper::CheckError::unsupportedDataType == check)
      ThrowUnsupportedData("The algorithm does not register data of these types.", "unsupported_type", path);

    run->m_Casted = mitk::MAPAlgorithmHelper::CheckError::onlyByCasting == check;

    const auto maskTimePoint = request.m_TimePoint.value_or(selectedTimePoint);
    auto errors = nlohmann::json::array();
    const auto movingMask = SelectMask(request.m_MovingMask, movingData, run->m_TimeSteps.m_Moving, maskTimePoint, errors, path);
    const auto targetMask = SelectMask(request.m_TargetMask, targetData, run->m_TimeSteps.m_Target, maskTimePoint, errors, path);

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    if ((movingMask.IsNotNull() || targetMask.IsNotNull()) &&
        !mitk::MaskedAlgorithmHelper(request.m_Algorithm).CheckSupport(movingMask, targetMask))
    {
      ThrowUnsupportedData("The algorithm does not take masks of these dimensions.", "wrong_dimension", path);
    }

    run->m_MovingData = movingData;
    run->m_TargetData = targetData;
    run->m_Name = request.m_Name.has_value() ? *request.m_Name : mitk::DataMappingHelper::GenerateRegistrationName(*run->m_Storage);

    const auto description = "Register '" + request.m_MovingNode->GetName() + "' onto '" + request.m_TargetNode->GetName() +
      "' as '" + run->m_Name + "'";

    return StartRun(run, request.m_Algorithm, movingInput, targetInput, movingMask, targetMask, description, path);
  }

  /** The registration a body field names. Call in the GUI thread. */
  MAPRegistrationWrapper* GetBodyRegistration(mitk::DataNode* node, const std::string& field, const std::string& path)
  {
    auto* registration = dynamic_cast<MAPRegistrationWrapper*>(node->GetData());

    if (nullptr == registration)
    {
      mitk::ThrowRestError("NOT_A_REGISTRATION", "Unprocessable Entity", "\"" + field + "\" names the node \"" + node->GetName() +
        "\", which holds no registration.", 422, path);
    }

    return registration;
  }

  /** Whether image-based data is 3D in space, with one or several time steps, as MITK images count dimensions. */
  bool IsSpatially3D(const mitk::BaseData& data)
  {
    const auto dimensions = mitk::DetermineImageDimensionsFromTimeGeometry(data.GetTimeGeometry());
    return dimensions.size() >= 3 && dimensions[2] > 1;
  }

  std::optional<std::string> GetName(const nlohmann::json& body, const std::string& path)
  {
    if (!body.contains("name"))
      return std::nullopt;

    if (!body["name"].is_string() || body["name"].get<std::string>().empty())
      throw RestException(ErrorResponse::InvalidRequest("\"name\" must be a text that is not empty.", path));

    return body["name"].get<std::string>();
  }

  /**
   * The node of a relation that gives the default of a request field.
   *
   * \param what Where the default comes from, like "The target data of the registration \"Reg #1\" gives the default reference".
   * \param remedy What the client does instead, like "Name the reference explicitly."
   */
  mitk::DataNode::Pointer GetResolvedDefault(const mitk::RelationDestination& destination, const std::string& what,
    const std::string& remedy, const mitk::IRestServerService& server, const std::string& path)
  {
    using Status = mitk::RelationDestination::Status;

    if (Status::Resolved == destination.status)
      return destination.node;

    auto error = ErrorResponse::Create("RELATION_UNRESOLVED", "Conflict", what + ", but it is " +
      (Status::Ambiguous == destination.status ? "ambiguous" : Status::Unresolved == destination.status ? "not loaded" : "not recorded") +
      ". " + remedy, 409, path);
    error["error"]["details"] = DescribeNodeRef(destination, server);
    throw RestException(error);
  }

  /** The body of POST /registration/mappings, checked as far as it can be without its data. */
  struct MappingRequest
  {
    mitk::DataNodeHandle m_InputNode;
    std::string m_InputUid;
    /** \brief nullptr for an identity mapping. */
    mitk::DataNodeHandle m_RegistrationNode;
    std::optional<std::string> m_RegistrationUid;
    std::optional<std::string> m_ReferenceUid;
    std::optional<mitk::ImageMappingInterpolator::Type> m_Interpolator;
    bool m_RefineGeometry = false;
    std::optional<double> m_PaddingValue;
    std::optional<double> m_ErrorValue;
    std::optional<mitk::Vector3D> m_SuperSampling;
    std::optional<std::string> m_Name;
  };

  std::optional<std::string> GetOptionalUid(const nlohmann::json& body, const std::string& field, const std::string& path)
  {
    if (!body.contains(field) || body[field].is_null())
      return std::nullopt;

    if (!body[field].is_string())
      throw RestException(ErrorResponse::InvalidRequest("\"" + field + "\" must be the uid of a node.", path));

    return body[field].get<std::string>();
  }

  MappingRequest GetMappingRequest(const mitk::IRestServerService& server, const nlohmann::json& body, const std::string& path)
  {
    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    MappingRequest request;
    request.m_InputNode = FindNode(server, body, "input", "input", path);
    request.m_InputUid = body["input"].get<std::string>();
    request.m_RegistrationUid = GetOptionalUid(body, "registration", path);

    if (request.m_RegistrationUid.has_value())
      request.m_RegistrationNode = mitk::FindRestNode(server, *request.m_RegistrationUid, path);

    request.m_ReferenceUid = GetOptionalUid(body, "reference", path);
    request.m_Name = GetName(body, path);

    auto errors = nlohmann::json::array();

    if (body.contains("interpolator"))
    {
      try
      {
        if (!body["interpolator"].is_string())
          mitkThrow() << "Not a text.";

        request.m_Interpolator = mitk::DataMappingHelper::InterpolatorFromName(body["interpolator"].get<std::string>());
      }
      catch (const mitk::Exception&)
      {
        AddValidationError(errors, "interpolator", "Must be nearest, linear, bspline3, wsinc_hamming or wsinc_welch.");
      }
    }

    if (body.contains("refine_geometry"))
    {
      if (body["refine_geometry"].is_boolean())
        request.m_RefineGeometry = body["refine_geometry"].get<bool>();
      else
        AddValidationError(errors, "refine_geometry", "Must be true or false.");
    }

    for (const auto& [field, value] : { std::pair{ "padding_value", &request.m_PaddingValue }, std::pair{ "error_value", &request.m_ErrorValue } })
    {
      if (!body.contains(field))
        continue;

      if (body[field].is_number())
        *value = body[field].get<double>();
      else
        AddValidationError(errors, field, "Must be a number.");
    }

    if (body.contains("super_sampling"))
    {
      const auto& sampling = body["super_sampling"];
      const auto isFactor = [](const nlohmann::json& factor) { return factor.is_number() && factor.get<double>() > 0.0; };

      if (isFactor(sampling))
      {
        request.m_SuperSampling = mitk::Vector3D(sampling.get<double>());
      }
      else if (sampling.is_array() && 3 == sampling.size() && std::all_of(sampling.begin(), sampling.end(), isFactor))
      {
        mitk::Vector3D factors;
        mitk::FillVector3D(factors, sampling[0].get<double>(), sampling[1].get<double>(), sampling[2].get<double>());
        request.m_SuperSampling = factors;
      }
      else
      {
        AddValidationError(errors, "super_sampling", "Must be a factor above 0, or [x, y, z] of such factors.");
      }
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    return request;
  }

  /** What a mapping of POST /registration/mappings shares with the signal handlers of its job. */
  struct MappingRun
  {
    mitk::IRestServerService* m_Server = nullptr;
    std::shared_ptr<QmitkRegistrationRouteState> m_State;
    std::shared_ptr<RestJob> m_Job;
    mitk::DataStorage::Pointer m_Storage;
    mitk::BaseData::Pointer m_InputData;
    /** \brief nullptr for an identity mapping, which relates the result to no registration. */
    MAPRegistrationWrapper::Pointer m_Registration;
    /** \brief nullptr where the mapping takes no grid from a reference. */
    mitk::DataNodeHandle m_Reference;
    std::string m_Name;
    bool m_RefineGeometry = false;
    mitk::ImageMappingInterpolator::Type m_Interpolator = mitk::ImageMappingInterpolator::Linear;
    bool m_Interpolated = false;
  };

  /** Ends the REST job of a mapping with its stored result. Runs in the mapping job's thread. */
  void FinishMapping(const std::shared_ptr<MappingRun>& mapping, mitk::BaseData::Pointer mappedData)
  {
    PostCompletion(mapping->m_State, *mapping->m_Server, mapping->m_Job, "Cannot store the mapped data: ", [mapping, mappedData]() {
      auto node = mitk::generateMappedResultNode(mapping->m_Name, mappedData, mapping->m_Registration, mapping->m_InputData,
        mapping->m_RefineGeometry, mapping->m_Interpolator);
      mapping->m_Storage->Add(node);

      try
      {
        const auto& server = *mapping->m_Server;
        nlohmann::json reference = nullptr;

        if (nullptr != mapping->m_Reference)
        {
          const auto* referenceData = mapping->m_Reference->GetData();
          reference = {
            { "uid", UidOrNull(server, mapping->m_Reference.get()) },
            { "name", mapping->m_Reference->GetName() },
            { "data_type", nullptr != referenceData ? nlohmann::json(referenceData->GetNameOfClass()) : nlohmann::json() }
          };
        }

        mapping->m_Job->Succeed({
          { "node", { { "uid", UidOrNull(server, node) }, { "name", node->GetName() }, { "data_type", mappedData->GetNameOfClass() } } },
          { "input", DescribeNodeRef(mitk::ResolveRelationDestination(*mitk::MappingInputRelationRule::New(), mappedData, *mapping->m_Storage), server) },
          { "registration", mapping->m_Registration.IsNull() ? nlohmann::json() : DescribeNodeRef(mitk::ResolveRelationDestination(
            *mitk::MappingRegistrationRelationRule::New(), mappedData, *mapping->m_Storage), server) },
          { "reference", reference },
          { "interpolator", mapping->m_Interpolated ? nlohmann::json(mitk::DataMappingHelper::InterpolatorToName(mapping->m_Interpolator)) : nlohmann::json() },
          { "refined_geometry", mapping->m_RefineGeometry }
        });
      }
      catch (...)
      {
        mapping->m_Storage->Remove(node);
        throw;
      }

      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    });
  }

  /** Checks the data of a mapping request against each other and starts the mapping. Call in the GUI thread. */
  std::shared_ptr<RestJob> PrepareMapping(const MappingRequest& request, const std::shared_ptr<MappingRun>& run, const std::string& path)
  {
    auto& server = *run->m_Server;
    const auto& inputNode = request.m_InputNode;
    auto* inputData = inputNode->GetData();

    if (nullptr == inputData)
      throw RestException(ErrorResponse::NoData(request.m_InputUid, path));

    mitk::DataMappingUse use;

    try
    {
      use = mitk::DataMappingHelper::GetDataMappingUse(*inputData, request.m_RefineGeometry);
    }
    catch (const mitk::UnmappableDataException&)
    {
      ThrowUnsupportedData("The node \"" + inputNode->GetName() + "\" holds a " + inputData->GetNameOfClass() +
        "; mappings take images, segmentations and point sets.", "unsupported_type", path);
    }
    catch (const mitk::UnrefinableDataException& e)
    {
      auto errors = nlohmann::json::array();
      AddValidationError(errors, "refine_geometry", e.GetDescription());
      ThrowValidationErrors(errors, path);
    }

    const bool isPointSet = nullptr != dynamic_cast<const mitk::PointSet*>(inputData);
    const bool isSegmentation = nullptr != dynamic_cast<const mitk::MultiLabelSegmentation*>(inputData);
    const std::string what = request.m_RefineGeometry ? "refining a geometry"
      : isPointSet ? "mapping a point set" : isSegmentation ? "mapping a segmentation" : "mapping an image";

    auto errors = nlohmann::json::array();
    const auto refuseUnused = [&](bool given, bool used, const std::string& field) {
      if (given && !used)
        AddValidationError(errors, field, "Does not apply when " + what + ".");
    };

    refuseUnused(request.m_Interpolator.has_value(), use.m_Interpolator, "interpolator");
    refuseUnused(request.m_PaddingValue.has_value(), use.m_PaddingValue, "padding_value");
    refuseUnused(request.m_ErrorValue.has_value(), use.m_ErrorValue, "error_value");
    refuseUnused(request.m_SuperSampling.has_value(), use.m_ReferenceGeometry, "super_sampling");

    using LabelValueType = mitk::MultiLabelSegmentation::LabelValueType;

    if (isSegmentation && request.m_ErrorValue.has_value() && use.m_ErrorValue &&
        (*request.m_ErrorValue < 0.0 || *request.m_ErrorValue > std::numeric_limits<LabelValueType>::max() ||
         std::floor(*request.m_ErrorValue) != *request.m_ErrorValue))
    {
      AddValidationError(errors, "error_value", "The error value of a segmentation is a label value, a whole number from 0 to " +
        std::to_string(std::numeric_limits<LabelValueType>::max()) + ".");
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    if (!isPointSet && !IsSpatially3D(*inputData))
      ThrowUnsupportedData("The node \"" + inputNode->GetName() + "\" holds no 3D data; registrations map 3D data.", "wrong_dimension", path);

    // As in the mapper view, which offers refinement only with a registration.
    if (request.m_RefineGeometry && nullptr == request.m_RegistrationNode)
      throw RestException(ErrorResponse::InvalidRequest("Refining a geometry needs \"registration\".", path));

    MAPRegistrationWrapper* registration = nullptr;

    if (nullptr != request.m_RegistrationNode)
    {
      registration = GetBodyRegistration(request.m_RegistrationNode.get(), "registration", path);

      if (nullptr == Get3DRegistration(*registration))
        ThrowUnsupportedData("Only 3D registrations map data.", "wrong_dimension", path);

      RequireKernel(NameInError(request.m_RegistrationUid, request.m_RegistrationNode.get(), server), *registration,
        use.m_Direction, path);

      if (request.m_RefineGeometry &&
          !mitk::RigidRegistrationHelper::DecomposeMatrixKernel(Get3DRegistration(*registration)->getDirectMapping()).has_value())
      {
        ThrowUnsupportedData("Refining a geometry takes a registration whose direct kernel is a matrix, rigid or affine; "
          "the registration \"" + request.m_RegistrationNode->GetName() + "\" is a deformation field.", "not_matrix", path);
      }
    }

    if (use.m_ReferenceGeometry)
    {
      // Empty if the client named the reference.
      std::string defaultOrigin;

      if (request.m_ReferenceUid.has_value())
      {
        run->m_Reference = mitk::FindRestNode(server, *request.m_ReferenceUid, path);
      }
      else if (nullptr == registration)
      {
        throw RestException(ErrorResponse::InvalidRequest("A mapping without registration needs \"reference\", the node whose "
          "grid the result gets.", path));
      }
      else
      {
        defaultOrigin = "The target data of the registration \"" + request.m_RegistrationNode->GetName() + "\" gives the default reference";
        run->m_Reference = server.HoldNode(GetResolvedDefault(
          mitk::ResolveRelationDestination(*mitk::RegistrationTargetDataRelationRule::New(), registration, *run->m_Storage),
          defaultOrigin, "Name the reference explicitly.", server, path));
      }

      const auto* referenceData = run->m_Reference->GetData();

      if (nullptr == referenceData)
        throw RestException(ErrorResponse::NoData(NameInError(request.m_ReferenceUid, run->m_Reference.get(), server), path));

      // A client that named no reference learns where the refused one came from and what to do instead.
      const auto describeRefusal = [&defaultOrigin, &run](const std::string& what) {
        const auto name = "\"" + run->m_Reference->GetName() + "\"";
        return defaultOrigin.empty() ? "The reference " + name + " " + what + "."
          : defaultOrigin + ", but " + name + " " + what + ". Name the reference explicitly: an image or segmentation in target space.";
      };

      if (nullptr == dynamic_cast<const mitk::Image*>(referenceData) && nullptr == dynamic_cast<const mitk::MultiLabelSegmentation*>(referenceData))
      {
        ThrowUnsupportedData(describeRefusal(std::string("holds a ") + referenceData->GetNameOfClass() +
          "; references are images or segmentations"), "unsupported_type", path);
      }

      if (!IsSpatially3D(*referenceData))
        ThrowUnsupportedData(describeRefusal("holds no 3D data"), "wrong_dimension", path);
    }

    auto settings = mitk::DataMappingHelper::GetDefaultSettings(inputData);
    settings.m_RefineGeometry = request.m_RefineGeometry;
    settings.m_Interpolator = request.m_Interpolator.value_or(settings.m_Interpolator);
    settings.m_PaddingValue = request.m_PaddingValue.value_or(settings.m_PaddingValue);
    settings.m_ErrorValue = request.m_ErrorValue.value_or(settings.m_ErrorValue);

    run->m_InputData = inputData;
    run->m_Registration = registration;
    run->m_RefineGeometry = request.m_RefineGeometry;
    run->m_Interpolator = settings.m_Interpolator;
    run->m_Interpolated = use.m_Interpolator;
    run->m_Name = request.m_Name.has_value() ? *request.m_Name : mitk::DataMappingHelper::GenerateMappedDataName(inputNode->GetName(),
      nullptr != request.m_RegistrationNode ? std::optional<std::string>(request.m_RegistrationNode->GetName()) : std::nullopt);

    // The writer copies it into the deprecated legacy relation property, as for mappings of the views.
    mitk::EnsureUID(inputData);

    const auto description = "Map '" + inputNode->GetName() + "' as '" + run->m_Name + "'";

    // The job reads only the registration of its node; a node of the storage must not die in the job's thread.
    auto regNode = mitk::DataNode::New();

    if (nullptr != registration)
      regNode->SetData(registration);
    else
      regNode->SetData(mitk::GenerateIdentityRegistration3D());

    mitk::BaseGeometry::Pointer refGeometry;

    if (nullptr != run->m_Reference)
    {
      refGeometry = run->m_Reference->GetData()->GetGeometry()->Clone().GetPointer();

      if (request.m_SuperSampling.has_value())
      {
        const auto& factors = *request.m_SuperSampling;
        refGeometry = mitk::ImageMappingHelper::GenerateSuperSampledGeometry(refGeometry, factors[0], factors[1], factors[2]);
      }
    }

    // A constructed job shows a task card until it is deleted, so it is held until it is started.
    auto job = std::make_unique<QmitkMappingJob>(description);
    job->m_spInputData = inputData;
    job->m_MappedName = run->m_Name;
    job->m_MappingSettings = settings;
    job->m_spRegNode = regNode;
    job->m_spRefGeometry = refGeometry;

    // Without a context object, the handlers run directly in the job's thread, which has no event loop.
    QObject::connect(job.get(), &QmitkMappingJob::MapResultIsAvailable,
      [run](mitk::BaseData::Pointer mappedData, const QmitkMappingJob*) { FinishMapping(run, mappedData); });
    QObject::connect(job.get(), &QmitkMappingJob::Error, [run](QString error) { run->m_Job->Fail(error.toStdString()); });

    // The REST job comes last: once it exists, only the started job ends it.
    run->m_Job = server.CreateJob(description, job->GetTaskId());

    job->setAutoDelete(true);
    QThreadPool::globalInstance()->start(job.release());
    return run->m_Job;
  }

  const std::string ManualRegistrationAlgorithmUID = "org.mitk::manual_registration";

  using MatrixType = mitk::RigidRegistrationHelper::MatrixType;

  bool IsGiven(const nlohmann::json& object, const std::string& key)
  {
    return object.contains(key) && !object[key].is_null();
  }

  /** \param field How the request names the value, for its validation error. */
  std::optional<mitk::Vector3D> GetVector(const nlohmann::json& object, const std::string& key, const std::string& field,
    nlohmann::json& errors)
  {
    if (!IsGiven(object, key))
      return std::nullopt;

    const auto& value = object[key];

    if (!value.is_array() || 3 != value.size() || !std::all_of(value.begin(), value.end(), [](const nlohmann::json& c) { return c.is_number(); }))
    {
      AddValidationError(errors, field, "Must be [x, y, z], three numbers.");
      return std::nullopt;
    }

    mitk::Vector3D vector;
    mitk::FillVector3D(vector, value[0].get<double>(), value[1].get<double>(), value[2].get<double>());
    return vector;
  }

  std::optional<MatrixType> GetMatrix(const nlohmann::json& object, const std::string& key, const std::string& field, nlohmann::json& errors)
  {
    if (!IsGiven(object, key))
      return std::nullopt;

    const auto& rows = object[key];
    const auto isRow = [](const nlohmann::json& row) {
      return row.is_array() && 3 == row.size() && std::all_of(row.begin(), row.end(), [](const nlohmann::json& c) { return c.is_number(); });
    };

    if (!rows.is_array() || 3 != rows.size() || !std::all_of(rows.begin(), rows.end(), isRow))
    {
      AddValidationError(errors, field, "Must be [[3 numbers], [3 numbers], [3 numbers]], the rows of a 3x3 matrix.");
      return std::nullopt;
    }

    MatrixType matrix;

    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
        matrix[row][column] = rows[row][column].get<double>();
    }

    if (0.0 == vnl_det(matrix.GetVnlMatrix()))
    {
      AddValidationError(errors, field, "Cannot be inverted.");
      return std::nullopt;
    }

    return matrix;
  }

  /** The RigidTransform fields of a manual registration body or a PATCH transform. */
  struct TransformRequest
  {
    mitk::RigidTransformChange m_Rigid;
    std::optional<MatrixType> m_Matrix;
    /** \brief Only with m_Matrix. */
    mitk::Vector3D m_Offset = mitk::Vector3D(0.0);
  };

  const std::vector<std::string> RigidTransformKeys = { "rotation_deg", "translation_mm", "center_mm", "center_target_mm" };

  /** \param prefix As for GetTransformRequest. */
  std::vector<std::string> GetGivenTransformFields(const TransformRequest& transform, const std::string& prefix)
  {
    if (transform.m_Matrix.has_value())
      return { prefix + "matrix", prefix + "offset_mm" };

    std::vector<std::string> fields;

    if (transform.m_Rigid.m_RotationDeg.has_value())
      fields.push_back(prefix + "rotation_deg");

    if (transform.m_Rigid.m_Translation.has_value())
      fields.push_back(prefix + "translation_mm");

    if (transform.m_Rigid.m_Center.has_value())
      fields.push_back(prefix + (mitk::RigidTransformCenterSpace::Moving == transform.m_Rigid.m_CenterSpace ? "center_mm" : "center_target_mm"));

    return fields;
  }

  /** \param prefix How the request names the object holding the fields, like "transform.", for validation errors. */
  TransformRequest GetTransformRequest(const nlohmann::json& object, const std::string& prefix, nlohmann::json& errors)
  {
    TransformRequest request;
    request.m_Rigid.m_RotationDeg = GetVector(object, "rotation_deg", prefix + "rotation_deg", errors);
    request.m_Rigid.m_Translation = GetVector(object, "translation_mm", prefix + "translation_mm", errors);

    const auto center = GetVector(object, "center_mm", prefix + "center_mm", errors);
    const auto targetCenter = GetVector(object, "center_target_mm", prefix + "center_target_mm", errors);

    if (IsGiven(object, "center_mm") && IsGiven(object, "center_target_mm"))
    {
      AddValidationError(errors, prefix + "center_target_mm", "Cannot be combined with center_mm.");
    }
    else if (center.has_value() || targetCenter.has_value())
    {
      const auto& vector = center.has_value() ? *center : *targetCenter;
      mitk::Point3D point;
      mitk::FillVector3D(point, vector[0], vector[1], vector[2]);
      request.m_Rigid.m_Center = point;
      request.m_Rigid.m_CenterSpace = center.has_value() ? mitk::RigidTransformCenterSpace::Moving : mitk::RigidTransformCenterSpace::Target;
    }

    request.m_Matrix = GetMatrix(object, "matrix", prefix + "matrix", errors);
    const auto offset = GetVector(object, "offset_mm", prefix + "offset_mm", errors);

    if (IsGiven(object, "matrix"))
    {
      if (std::any_of(RigidTransformKeys.begin(), RigidTransformKeys.end(), [&object](const std::string& key) { return IsGiven(object, key); }))
        AddValidationError(errors, prefix + "matrix", "Cannot be combined with rotation_deg, translation_mm, center_mm or center_target_mm.");

      if (!IsGiven(object, "offset_mm"))
        AddValidationError(errors, prefix + "offset_mm", "Is required with matrix.");
    }
    else if (IsGiven(object, "offset_mm"))
    {
      AddValidationError(errors, prefix + "offset_mm", "Applies only with matrix.");
    }

    request.m_Offset = offset.value_or(mitk::Vector3D(0.0));
    return request;
  }

  /** Refuses data a registration cannot relate: no images, segmentations or point sets, or not 3D. Call in the GUI thread. */
  void RequireRegistrableData(mitk::DataNode* node, const std::string& uid, const std::string& path)
  {
    const auto* data = node->GetData();

    if (nullptr == data)
      throw RestException(ErrorResponse::NoData(uid, path));

    const bool isPointSet = nullptr != dynamic_cast<const mitk::PointSet*>(data);

    if (!isPointSet && nullptr == dynamic_cast<const mitk::Image*>(data) && nullptr == dynamic_cast<const mitk::MultiLabelSegmentation*>(data))
    {
      ThrowUnsupportedData("The node \"" + node->GetName() + "\" holds a " + data->GetNameOfClass() +
        "; registrations relate images, segmentations and point sets.", "unsupported_type", path);
    }

    if (!isPointSet && !IsSpatially3D(*data))
      ThrowUnsupportedData("The node \"" + node->GetName() + "\" holds no 3D data; registrations relate 3D data.", "wrong_dimension", path);
  }

  /** Where a manual registration starts without base and matrix. */
  enum class ManualStart
  {
    Centers,
    Identity
  };

  /** The center of rotation of a manual registration without center_mm and center_target_mm. */
  enum class ManualCenter
  {
    MovingCenter,
    WorldOrigin
  };

  /** The body of POST /registration/registrations/manual. */
  struct ManualRequest
  {
    /** \brief nullptr: the moving data of the base. */
    mitk::DataNodeHandle m_MovingNode;
    /** \brief nullptr: the target data of the base. */
    mitk::DataNodeHandle m_TargetNode;
    mitk::DataNodeHandle m_BaseNode;
    std::optional<std::string> m_MovingUid;
    std::optional<std::string> m_TargetUid;
    ManualStart m_Start = ManualStart::Centers;
    ManualCenter m_Center = ManualCenter::MovingCenter;
    TransformRequest m_Transform;
    std::optional<std::string> m_Name;
  };

  ManualRequest GetManualRequest(const mitk::IRestServerService& server, const nlohmann::json& body, const std::string& path)
  {
    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    const auto movingUid = GetOptionalUid(body, "moving", path);
    const auto targetUid = GetOptionalUid(body, "target", path);
    const auto baseUid = GetOptionalUid(body, "base", path);

    if (!baseUid.has_value() && (!movingUid.has_value() || !targetUid.has_value()))
      throw RestException(ErrorResponse::InvalidRequest("\"moving\" and \"target\" are required without \"base\".", path));

    ManualRequest request;
    request.m_Name = GetName(body, path);

    auto errors = nlohmann::json::array();
    request.m_Transform = GetTransformRequest(body, "", errors);

    if (IsGiven(body, "initialize"))
    {
      const auto& start = body["initialize"];

      if (baseUid.has_value())
        AddValidationError(errors, "initialize", "Does not apply with base: the transform starts from the base.");
      else if (IsGiven(body, "matrix"))
        AddValidationError(errors, "initialize", "Does not apply with matrix, which replaces the start.");
      else if (start.is_string() && "centers" == start.get<std::string>())
        request.m_Start = ManualStart::Centers;
      else if (start.is_string() && "none" == start.get<std::string>())
        request.m_Start = ManualStart::Identity;
      else
        AddValidationError(errors, "initialize", "Must be centers or none.");
    }

    if (IsGiven(body, "center"))
    {
      const auto& center = body["center"];

      if (IsGiven(body, "center_mm") || IsGiven(body, "center_target_mm"))
        AddValidationError(errors, "center", "Cannot be combined with center_mm or center_target_mm.");
      else if (center.is_string() && "moving_center" == center.get<std::string>())
        request.m_Center = ManualCenter::MovingCenter;
      else if (center.is_string() && "world_origin" == center.get<std::string>())
        request.m_Center = ManualCenter::WorldOrigin;
      else
        AddValidationError(errors, "center", "Must be moving_center or world_origin.");
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    request.m_MovingUid = movingUid;
    request.m_TargetUid = targetUid;

    if (movingUid.has_value())
      request.m_MovingNode = mitk::FindRestNode(server, *movingUid, path);

    if (targetUid.has_value())
      request.m_TargetNode = mitk::FindRestNode(server, *targetUid, path);

    if (baseUid.has_value())
      request.m_BaseNode = mitk::FindRestNode(server, *baseUid, path);

    if (request.m_Transform.m_Matrix.has_value() && !mitk::RigidRegistrationHelper::IsRigid(*request.m_Transform.m_Matrix))
    {
      ThrowUnsupportedData("matrix is no rotation, but a manual registration is rigid; PATCH a copy to make it affine.",
        "not_rigid", path);
    }

    return request;
  }

  /** Creates the registration of a manual request and adds its node. Call in the GUI thread. */
  RegistrationDescription CreateManualRegistration(const ManualRequest& request, const mitk::IRestServerService& server,
    mitk::DataStorage& storage, const std::string& path)
  {
    const MAPRegistrationWrapper* baseRegistration = nullptr;
    const Registration3DType* base = nullptr;
    mitk::DataNode::Pointer movingNode = request.m_MovingNode.get();
    mitk::DataNode::Pointer targetNode = request.m_TargetNode.get();

    if (nullptr != request.m_BaseNode)
    {
      baseRegistration = GetBodyRegistration(request.m_BaseNode.get(), "base", path);
      base = Get3DRegistration(*baseRegistration);

      if (nullptr == base)
        ThrowUnsupportedData("Only 3D registrations can be built on.", "wrong_dimension", path);

      const auto relations = ResolveRegistrationRelations(*baseRegistration, storage);
      const auto baseName = "\"" + request.m_BaseNode->GetName() + "\"";

      if (movingNode.IsNull())
      {
        movingNode = GetResolvedDefault(relations.m_Moving, "The moving data of the base " + baseName + " gives the default of moving",
          "Name moving explicitly.", server, path);
      }

      if (targetNode.IsNull())
      {
        targetNode = GetResolvedDefault(relations.m_Target, "The target data of the base " + baseName + " gives the default of target",
          "Name target explicitly.", server, path);
      }
    }

    RequireRegistrableData(movingNode, NameInError(request.m_MovingUid, movingNode, server), path);
    RequireRegistrableData(targetNode, NameInError(request.m_TargetUid, targetNode, server), path);

    auto* movingData = movingNode->GetData();
    auto* targetData = targetNode->GetData();
    const auto& transform = request.m_Transform;

    mitk::Point3D center(0.0);
    auto centerSpace = mitk::RigidTransformCenterSpace::Moving;

    if (transform.m_Rigid.m_Center.has_value())
    {
      center = *transform.m_Rigid.m_Center;
      centerSpace = transform.m_Rigid.m_CenterSpace;
    }
    else if (ManualCenter::MovingCenter == request.m_Center)
    {
      center = movingData->GetTimeGeometry()->GetCenterInWorld();

      // The transform acts in the base's target space, and the result reports its center mapped back through the
      // base: an unplaced center would be reported away from the data, and a rotation around it would also shift the
      // data. Without a rotation the center changes no mapping, so a base that cannot place it is no reason to refuse.
      // A matrix sets its center in moving space itself.
      if (nullptr != base && !transform.m_Matrix.has_value())
      {
        const bool rotates = transform.m_Rigid.m_RotationDeg.has_value();

        if (rotates)
          RequireKernel(server.GetNodeUid(request.m_BaseNode.get()), *baseRegistration, mitk::MappingDirection::Direct, path);

        const auto placed = mitk::RigidRegistrationHelper::MapThroughBase(center, *base);

        if (placed.has_value())
        {
          center = *placed;
        }
        else if (rotates)
        {
          ThrowUnsupportedData("The base \"" + request.m_BaseNode->GetName() + "\" cannot map the center of the moving data, "
            "which is the default center of rotation. Give center_mm or center: world_origin.", "center_not_mapped", path);
        }
      }
    }

    mitk::RigidRegistrationHelper::RegistrationType::Pointer generated;

    try
    {
      if (transform.m_Matrix.has_value())
      {
        generated = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(*transform.m_Matrix, transform.m_Offset, center, base);
      }
      else
      {
        mitk::Vector3D start(0.0);

        if (nullptr == base && ManualStart::Centers == request.m_Start)
          start = targetData->GetTimeGeometry()->GetCenterInWorld() - movingData->GetTimeGeometry()->GetCenterInWorld();

        mitk::RigidTransformParameters parameters;
        parameters.m_RotationDeg = transform.m_Rigid.m_RotationDeg.value_or(mitk::Vector3D(0.0));
        parameters.m_Translation = transform.m_Rigid.m_Translation.value_or(mitk::Vector3D(0.0));
        parameters.m_Center = center;
        generated = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters, start, centerSpace, base);
      }
    }
    catch (const mitk::NonFiniteTransformException&)
    {
      // With a base, the values can be finite each and overflow only in their combination.
      auto fields = GetGivenTransformFields(transform, "");

      if (nullptr != base)
        fields.push_back("base");

      ThrowNonFiniteTransform(fields, "initialize", path);
    }

    // The writer copies these into the deprecated legacy relation properties, as for registrations of the views.
    mitk::EnsureUID(movingData);
    mitk::EnsureUID(targetData);

    const auto name = request.m_Name.has_value() ? *request.m_Name : mitk::DataMappingHelper::GenerateManualRegistrationName(
      nullptr != request.m_BaseNode ? std::optional<std::string>(request.m_BaseNode->GetName()) : std::nullopt);

    auto registration = MAPRegistrationWrapper::New(generated.GetPointer());
    auto node = mitk::generateRegistrationResultNode(name, registration, ManualRegistrationAlgorithmUID, movingData, targetData);
    storage.Add(node);

    try
    {
      auto description = DescribeRegistration(node, *registration, ResolveRegistrationRelations(*registration, storage), server, true);
      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      return description;
    }
    catch (...)
    {
      storage.Remove(node);
      throw;
    }
  }

  /** Replaces the transform of a registration as a PATCH asks. Call in the GUI thread, where the mappers read the kernels. */
  void PatchTransform(MAPRegistrationWrapper& registration, const std::string& name, const TransformRequest& transform,
    const std::string& algorithmUID, const std::string& path)
  {
    const auto* registration3D = Get3DRegistration(registration);

    if (nullptr == registration3D)
      ThrowUnsupportedData("Only the transform of a 3D registration can be changed.", "wrong_dimension", path);

    const auto current = mitk::RigidRegistrationHelper::GetReplaceableTransform(*registration3D);

    if (!current.has_value())
    {
      ThrowUnsupportedData("The registration \"" + name + "\" takes no transform: its direct kernel is no matrix (rigid or "
        "affine), or its inverse kernel is a deformation field.", "not_matrix", path);
    }

    if (!transform.m_Matrix.has_value() && !current->m_Rigid.has_value())
    {
      ThrowUnsupportedData("The registration \"" + name + "\" is affine; send its new transform as matrix and offset_mm.",
        "not_rigid", path);
    }

    try
    {
      if (transform.m_Matrix.has_value())
      {
        mitk::RigidRegistrationHelper::ReplaceTransform(registration, *transform.m_Matrix, transform.m_Offset, current->m_Center, algorithmUID);
      }
      else
      {
        mitk::RigidRegistrationHelper::ReplaceTransform(registration,
          mitk::RigidRegistrationHelper::ChangeRigidTransform(*current->m_Rigid, transform.m_Rigid), algorithmUID);
      }
    }
    catch (const mitk::RegistrationInUseException&)
    {
      mitk::ThrowRestError("REGISTRATION_IN_USE", "Conflict", "A mapping or precompute job reads the registration \"" + name + "\", started "
        "through REST or in a view. PATCH its transform once the job has ended.", 409, path);
    }
    catch (const mitk::NonFiniteTransformException&)
    {
      ThrowNonFiniteTransform(GetGivenTransformFields(transform, "transform."), "transform", path);
    }
  }

  /** By the ids of mitk::RegEvalStyleProperty. */
  const std::vector<std::string> EvaluationStyleNames = { "blend", "color_blend", "checkerboard", "wipe", "difference", "contour" };

  /** By the ids of mitk::RegEvalWipeStyleProperty. */
  const std::vector<std::string> WipeStyleNames = { "cross", "horizontal", "vertical" };

  /** Like "a, b or c". */
  std::string DescribeChoice(const std::vector<std::string>& names)
  {
    std::string text;

    for (std::size_t index = 0; index < names.size(); ++index)
      text += (0 == index ? "" : index + 1 == names.size() ? " or " : ", ") + names[index];

    return text;
  }

  /** The id of a named value of the field, if it is one of the names; else a validation error. */
  std::optional<std::size_t> GetChoice(const nlohmann::json& object, const std::string& key, const std::vector<std::string>& names,
    nlohmann::json& errors)
  {
    if (!IsGiven(object, key))
      return std::nullopt;

    const auto& value = object[key];
    const auto position = value.is_string() ? std::find(names.begin(), names.end(), value.get<std::string>()) : names.end();

    if (names.end() == position)
    {
      AddValidationError(errors, key, "Must be " + DescribeChoice(names) + ".");
      return std::nullopt;
    }

    return static_cast<std::size_t>(position - names.begin());
  }

  std::optional<bool> GetBool(const nlohmann::json& object, const std::string& key, nlohmann::json& errors)
  {
    if (!IsGiven(object, key))
      return std::nullopt;

    if (!object[key].is_boolean())
    {
      AddValidationError(errors, key, "Must be true or false.");
      return std::nullopt;
    }

    return object[key].get<bool>();
  }

  std::optional<int> GetInteger(const nlohmann::json& object, const std::string& key, int minimum, int maximum,
    const std::string& rule, nlohmann::json& errors)
  {
    if (!IsGiven(object, key))
      return std::nullopt;

    const auto& value = object[key];

    if (!value.is_number_integer() || value.get<std::int64_t>() < minimum || value.get<std::int64_t>() > maximum)
    {
      AddValidationError(errors, key, rule);
      return std::nullopt;
    }

    return value.get<int>();
  }

  std::optional<mitk::Point3D> GetPoint(const nlohmann::json& object, const std::string& key, const std::string& field,
    nlohmann::json& errors)
  {
    const auto vector = GetVector(object, key, field, errors);

    if (!vector.has_value())
      return std::nullopt;

    mitk::Point3D point;
    mitk::FillVector3D(point, (*vector)[0], (*vector)[1], (*vector)[2]);
    return point;
  }

  /** A color written as "#rrggbb", as every dedicated endpoint takes it; a validation error naming field otherwise. */
  std::optional<mitk::Color> GetColor(const nlohmann::json& object, const std::string& key, const std::string& field,
    nlohmann::json& errors)
  {
    if (!IsGiven(object, key))
      return std::nullopt;

    const auto& value = object[key];
    const auto color = value.is_string() ? mitk::ParseRestColor(value.get<std::string>()) : std::nullopt;

    if (!color.has_value())
      AddValidationError(errors, field, "Must be written like \"#ff8800\".");

    return color;
  }

  /** The evaluation settings a POST or PATCH body gives. */
  struct EvaluationSettingsRequest
  {
    std::optional<std::size_t> m_Style;
    std::optional<int> m_BlendFactor;
    std::optional<int> m_CheckerCount;
    std::optional<std::size_t> m_WipeStyle;
    std::optional<mitk::Point3D> m_WipePosition;
    std::optional<bool> m_TargetContour;
  };

  EvaluationSettingsRequest GetEvaluationSettingsRequest(const nlohmann::json& body, nlohmann::json& errors)
  {
    EvaluationSettingsRequest request;
    request.m_Style = GetChoice(body, "style", EvaluationStyleNames, errors);
    request.m_BlendFactor = GetInteger(body, "blend_factor", 0, 100, "Must be a whole number from 0 to 100.", errors);
    request.m_CheckerCount = GetInteger(body, "checker_count", 1, std::numeric_limits<int>::max(), "Must be a whole number of at least 1.", errors);
    request.m_WipeStyle = GetChoice(body, "wipe_style", WipeStyleNames, errors);
    request.m_WipePosition = GetPoint(body, "wipe_position", "wipe_position", errors);
    request.m_TargetContour = GetBool(body, "target_contour", errors);
    return request;
  }

  void ApplyEvaluationSettings(mitk::DataNode& node, const EvaluationSettingsRequest& settings)
  {
    if (settings.m_Style.has_value())
      node.SetProperty(mitk::nodeProp_RegEvalStyle, mitk::RegEvalStyleProperty::New(static_cast<mitk::RegEvalStyleProperty::IdType>(*settings.m_Style)));

    if (settings.m_BlendFactor.has_value())
      node.SetIntProperty(mitk::nodeProp_RegEvalBlendFactor, *settings.m_BlendFactor);

    if (settings.m_CheckerCount.has_value())
      node.SetIntProperty(mitk::nodeProp_RegEvalCheckerCount, *settings.m_CheckerCount);

    if (settings.m_WipeStyle.has_value())
    {
      node.SetProperty(mitk::nodeProp_RegEvalWipeStyle,
        mitk::RegEvalWipeStyleProperty::New(static_cast<mitk::RegEvalWipeStyleProperty::IdType>(*settings.m_WipeStyle)));
    }

    if (settings.m_WipePosition.has_value())
      node.SetProperty(mitk::nodeProp_RegEvalCurrentPosition, mitk::Point3dProperty::New(*settings.m_WipePosition));

    if (settings.m_TargetContour.has_value())
      node.SetBoolProperty(mitk::nodeProp_RegEvalTargetContour, *settings.m_TargetContour);
  }

  /** The evaluation of a node of an evaluation path. Call in the GUI thread. */
  mitk::RegEvaluationObject* GetEvaluation(mitk::DataNode* node, const std::string& uid, const std::string& path)
  {
    auto* evaluation = dynamic_cast<mitk::RegEvaluationObject*>(node->GetData());

    if (nullptr == evaluation)
    {
      mitk::ThrowRestError("EVALUATION_NOT_FOUND", "Not Found", "The node " + uid + " (\"" + node->GetName() + "\") holds no evaluation.",
        404, path);
    }

    return evaluation;
  }

  /** The node of the storage that is the given one; the storage hands it out modifiable. Call in the GUI thread. */
  mitk::DataNode::Pointer FindStorageNode(const mitk::DataStorage& storage, const mitk::DataNode* node)
  {
    if (nullptr == node)
      return nullptr;

    const auto nodes = storage.GetAll();

    for (const auto& candidate : *nodes)
    {
      if (candidate.GetPointer() == node)
        return candidate;
    }

    return nullptr;
  }

  /** Call in the GUI thread, which owns the data storage. */
  nlohmann::json DescribeEvaluation(mitk::DataNode* node, const mitk::RegEvaluationObject& evaluation, const mitk::DataStorage& storage,
    const mitk::IRestServerService& server)
  {
    const auto describe = [&server](mitk::DataNode* related) {
      return nullptr != related ? DescribeNode(related, server) : nlohmann::json();
    };

    // The evaluation holds the registration itself; an identity of its own is held by no node.
    mitk::DataNode::Pointer registrationNode;

    if (const auto* registration = evaluation.GetRegistration(); nullptr != registration)
    {
      const auto registrations = storage.GetSubset(mitk::MITKRegistrationHelper::RegNodePredicate());

      for (const auto& candidate : *registrations)
      {
        if (candidate->GetData() == registration)
        {
          registrationNode = candidate;
          break;
        }
      }
    }

    const auto nameOf = [](const std::vector<std::string>& names, mitk::EnumerationProperty* property) {
      return nullptr != property && property->GetValueAsId() < names.size() ? nlohmann::json(names[property->GetValueAsId()]) : nlohmann::json();
    };

    mitk::RegEvalStyleProperty* style = nullptr;
    node->GetProperty(style, mitk::nodeProp_RegEvalStyle);
    mitk::RegEvalWipeStyleProperty* wipeStyle = nullptr;
    node->GetProperty(wipeStyle, mitk::nodeProp_RegEvalWipeStyle);

    int blendFactor = 0;
    int checkerCount = 0;
    bool targetContour = false;
    bool helper = false;
    mitk::Point3D wipePosition;
    nlohmann::json wipePositionJson = nullptr;

    if (node->GetPropertyValue(mitk::nodeProp_RegEvalCurrentPosition, wipePosition))
      wipePositionJson = mitk::ToRestJson(wipePosition);

    return {
      { "uid", UidOrNull(server, node) },
      { "name", node->GetName() },
      { "registration", describe(registrationNode) },
      { "moving", describe(FindStorageNode(storage, evaluation.GetMovingNode())) },
      { "target", describe(FindStorageNode(storage, evaluation.GetTargetNode())) },
      { "style", nameOf(EvaluationStyleNames, style) },
      { "blend_factor", node->GetIntProperty(mitk::nodeProp_RegEvalBlendFactor, blendFactor) ? nlohmann::json(blendFactor) : nlohmann::json() },
      { "checker_count", node->GetIntProperty(mitk::nodeProp_RegEvalCheckerCount, checkerCount) ? nlohmann::json(checkerCount) : nlohmann::json() },
      { "wipe_style", nameOf(WipeStyleNames, wipeStyle) },
      { "wipe_position", wipePositionJson },
      { "target_contour", node->GetBoolProperty(mitk::nodeProp_RegEvalTargetContour, targetContour) ? nlohmann::json(targetContour) : nlohmann::json() },
      { "helper", node->GetBoolProperty("helper object", helper) && helper }
    };
  }

  /** The body of POST /registration/evaluations. */
  struct EvaluationRequest
  {
    /** \brief nullptr for the identity. */
    mitk::DataNodeHandle m_RegistrationNode;
    /** \brief nullptr: the moving data of the registration. */
    mitk::DataNodeHandle m_MovingNode;
    /** \brief nullptr: the target data of the registration. */
    mitk::DataNodeHandle m_TargetNode;
    std::optional<std::string> m_RegistrationUid;
    std::optional<std::string> m_MovingUid;
    std::optional<std::string> m_TargetUid;
    EvaluationSettingsRequest m_Settings;
    bool m_Helper = false;
    std::optional<std::string> m_Name;
  };

  EvaluationRequest GetEvaluationRequest(const mitk::IRestServerService& server, const nlohmann::json& body, const std::string& path)
  {
    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    const auto registrationUid = GetOptionalUid(body, "registration", path);
    const auto movingUid = GetOptionalUid(body, "moving", path);
    const auto targetUid = GetOptionalUid(body, "target", path);

    if (!registrationUid.has_value() && (!movingUid.has_value() || !targetUid.has_value()))
      throw RestException(ErrorResponse::InvalidRequest("\"moving\" and \"target\" are required without \"registration\".", path));

    EvaluationRequest request;
    request.m_Name = GetName(body, path);

    auto errors = nlohmann::json::array();
    request.m_Settings = GetEvaluationSettingsRequest(body, errors);
    request.m_Helper = GetBool(body, "helper", errors).value_or(false);

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    request.m_RegistrationUid = registrationUid;
    request.m_MovingUid = movingUid;
    request.m_TargetUid = targetUid;

    if (registrationUid.has_value())
      request.m_RegistrationNode = mitk::FindRestNode(server, *registrationUid, path);

    if (movingUid.has_value())
      request.m_MovingNode = mitk::FindRestNode(server, *movingUid, path);

    if (targetUid.has_value())
      request.m_TargetNode = mitk::FindRestNode(server, *targetUid, path);

    return request;
  }

  /** Refuses nodes without an image, the only data the evaluation mapper shows. */
  void RequireImage(mitk::DataNode* node, const std::string& field, const std::string& uid, const std::string& path)
  {
    const auto* data = node->GetData();

    if (nullptr == data)
      throw RestException(ErrorResponse::NoData(uid, path));

    if (nullptr == dynamic_cast<const mitk::Image*>(data))
    {
      ThrowUnsupportedData("\"" + field + "\" names the node \"" + node->GetName() + "\", which holds a " + data->GetNameOfClass() +
        "; evaluations show images.", "unsupported_type", path);
    }
  }

  /** The selected position, if the Workbench shows one. Not in the GUI thread: the bridge dispatches there itself. */
  std::optional<mitk::Point3D> GetSelectedPosition(mitk::IRestServerService& server)
  {
    const auto* bridge = server.GetRenderWindowBridge();

    if (nullptr == bridge)
      return std::nullopt;

    try
    {
      return bridge->GetSelectedPosition().position;
    }
    catch (const std::exception&)
    {
      return std::nullopt;
    }
  }

  /**
   * Creates the evaluation of a request and adds its node. Call in the GUI thread.
   *
   * \param selectedPosition The default wipe position, if any.
   */
  nlohmann::json CreateEvaluation(const EvaluationRequest& request, const std::optional<mitk::Point3D>& selectedPosition,
    const mitk::IRestServerService& server, mitk::DataStorage& storage, QmitkRegistrationEvaluationCleanup& cleanup,
    const std::string& path)
  {
    mitk::DataNode::Pointer movingNode = request.m_MovingNode.get();
    mitk::DataNode::Pointer targetNode = request.m_TargetNode.get();
    MAPRegistrationWrapper::Pointer registration;

    if (nullptr != request.m_RegistrationNode)
    {
      registration = GetBodyRegistration(request.m_RegistrationNode.get(), "registration", path);

      if (nullptr == Get3DRegistration(*registration))
        ThrowUnsupportedData("Only 3D registrations can be evaluated.", "wrong_dimension", path);

      const auto relations = ResolveRegistrationRelations(*registration, storage);
      const auto registrationName = "\"" + request.m_RegistrationNode->GetName() + "\"";

      if (movingNode.IsNull())
      {
        movingNode = GetResolvedDefault(relations.m_Moving, "The moving data of the registration " + registrationName +
          " gives the default of moving", "Name moving explicitly.", server, path);
      }

      if (targetNode.IsNull())
      {
        targetNode = GetResolvedDefault(relations.m_Target, "The target data of the registration " + registrationName +
          " gives the default of target", "Name target explicitly.", server, path);
      }
    }

    RequireImage(movingNode, "moving", NameInError(request.m_MovingUid, movingNode, server), path);
    RequireImage(targetNode, "target", NameInError(request.m_TargetUid, targetNode, server), path);

    if (registration.IsNotNull())
    {
      RequireKernel(NameInError(request.m_RegistrationUid, request.m_RegistrationNode.get(), server), *registration,
        mitk::MappingDirection::Inverse, path);
    }

    std::string name;

    if (request.m_Name.has_value())
      name = *request.m_Name;
    else if (nullptr != request.m_RegistrationNode)
      name = "Evaluation of " + request.m_RegistrationNode->GetName();
    else
      name = "Evaluation of " + movingNode->GetName() + " on " + targetNode->GetName();

    // Without registration, the data is compared as the MatchPoint Registration Evaluator view does.
    mitk::DataNode::Pointer node;

    try
    {
      node = mitk::generateRegEvaluationNode(name, registration, movingNode, targetNode);
    }
    catch (const mitk::Exception& e)
    {
      // RequireImage() has ruled out the other reasons, so the registration cannot map the moving image.
      ThrowUnsupportedData(e.GetDescription(), "wrong_dimension", path);
    }
    auto* evaluation = static_cast<mitk::RegEvaluationObject*>(node->GetData());

    if (request.m_Helper)
      node->SetBoolProperty("helper object", true);

    auto settings = request.m_Settings;

    if (!settings.m_WipePosition.has_value())
      settings.m_WipePosition = selectedPosition.value_or(targetNode->GetData()->GetTimeGeometry()->GetCenterInWorld());

    ApplyEvaluationSettings(*node, settings);

    cleanup.Watch(&storage);
    storage.Add(node);

    try
    {
      auto description = DescribeEvaluation(node, *evaluation, storage, server);
      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      return description;
    }
    catch (...)
    {
      storage.Remove(node);
      throw;
    }
  }

  /** A field of view a PATCH gives explicitly; the mappers do not use an orientation. */
  struct FieldOfViewRequest
  {
    mitk::Point3D m_Origin;
    mitk::Vector3D m_Size;
    mitk::Vector3D m_Spacing;
  };

  /** The body of PATCH /registration/registrations/{uid}/visualization. */
  struct VisualizationRequest
  {
    std::optional<bool> m_Visible;
    std::optional<mitk::RegVisStyle> m_Style;
    std::optional<mitk::MappingDirection> m_Direction;
    std::optional<int> m_GridFrequency;
    std::optional<bool> m_ShowStartGrid;
    std::optional<mitk::Color> m_StartGridColor;
    std::optional<mitk::RegVisColorStyle> m_ColorStyle;
    std::optional<mitk::Color> m_UniformColor;
    std::optional<std::array<mitk::RegVisMagnitudeColor, 4>> m_MagnitudeColors;
    std::optional<bool> m_InterpolateColors;
    /** \brief The uid of the data whose geometry gives the field of view. */
    std::optional<std::string> m_FieldOfViewReference;
    std::optional<FieldOfViewRequest> m_FieldOfView;

    /** Whether the request gives a setting besides m_Visible. A new member belongs here too. */
    bool ChangesSettings() const
    {
      return m_Style.has_value() || m_Direction.has_value() || m_GridFrequency.has_value() || m_ShowStartGrid.has_value() ||
        m_StartGridColor.has_value() || m_ColorStyle.has_value() || m_UniformColor.has_value() || m_MagnitudeColors.has_value() ||
        m_InterpolateColors.has_value() || m_FieldOfViewReference.has_value() || m_FieldOfView.has_value();
    }
  };

  const std::vector<std::string> VisualizationStyleNames = { "grid", "glyph" };
  const std::vector<std::string> DirectionNames = { "direct", "inverse" };
  const std::vector<std::string> ColorStyleNames = { "uniform", "magnitude" };

  std::optional<std::array<mitk::RegVisMagnitudeColor, 4>> GetMagnitudeColors(const nlohmann::json& body, nlohmann::json& errors)
  {
    if (!IsGiven(body, "magnitude_colors"))
      return std::nullopt;

    const auto& bands = body["magnitude_colors"];

    if (!bands.is_array() || 4 != bands.size())
    {
      AddValidationError(errors, "magnitude_colors", "Must be four bands [{magnitude_mm, color}, ...].");
      return std::nullopt;
    }

    const auto errorCount = errors.size();
    std::array<mitk::RegVisMagnitudeColor, 4> result;

    for (std::size_t index = 0; index < bands.size(); ++index)
    {
      const auto& band = bands[index];
      const auto field = "magnitude_colors[" + std::to_string(index) + "]";

      if (!band.is_object())
      {
        AddValidationError(errors, field, "Must be {magnitude_mm, color}.");
        continue;
      }

      if (IsGiven(band, "magnitude_mm"))
      {
        if (band["magnitude_mm"].is_number())
          result[index].m_Magnitude = band["magnitude_mm"].get<double>();
        else
          AddValidationError(errors, field + ".magnitude_mm", "Must be a number in mm.");
      }
      else if (0 == index)
      {
        result[index].m_Magnitude = 0.0;
      }
      else
      {
        AddValidationError(errors, field + ".magnitude_mm", "Is required.");
      }

      if (const auto color = GetColor(band, "color", field + ".color", errors); color.has_value())
        result[index].m_Color = *color;
      else if (!IsGiven(band, "color"))
        AddValidationError(errors, field + ".color", "Is required.");
    }

    return errors.size() == errorCount ? std::optional(result) : std::nullopt;
  }

  void GetFieldOfViewRequest(const nlohmann::json& body, VisualizationRequest& request, nlohmann::json& errors)
  {
    if (!IsGiven(body, "fov"))
      return;

    const auto& fov = body["fov"];
    const std::array<std::string, 3> keys = { "origin_mm", "size_mm", "spacing_mm" };

    if (!fov.is_object())
    {
      AddValidationError(errors, "fov", "Must be {reference} or {origin_mm, size_mm, spacing_mm}.");
    }
    else if (IsGiven(fov, "reference"))
    {
      if (std::any_of(keys.begin(), keys.end(), [&fov](const std::string& key) { return IsGiven(fov, key); }))
        AddValidationError(errors, "fov.reference", "Cannot be combined with origin_mm, size_mm and spacing_mm.");
      else if (!fov["reference"].is_string())
        AddValidationError(errors, "fov.reference", "Must be the uid of a node.");
      else
        request.m_FieldOfViewReference = fov["reference"].get<std::string>();
    }
    else
    {
      const auto origin = GetPoint(fov, "origin_mm", "fov.origin_mm", errors);
      const auto size = GetVector(fov, "size_mm", "fov.size_mm", errors);
      const auto spacing = GetVector(fov, "spacing_mm", "fov.spacing_mm", errors);

      for (const auto& key : keys)
      {
        if (!IsGiven(fov, key))
          AddValidationError(errors, "fov." + key, "Is required without reference.");
      }

      if (origin.has_value() && size.has_value() && spacing.has_value())
        request.m_FieldOfView = FieldOfViewRequest{ *origin, *size, *spacing };
    }
  }

  VisualizationRequest GetVisualizationRequest(const nlohmann::json& body, const std::string& path)
  {
    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    auto errors = nlohmann::json::array();
    VisualizationRequest request;
    request.m_Visible = GetBool(body, "visible", errors);

    if (const auto style = GetChoice(body, "style", VisualizationStyleNames, errors); style.has_value())
      request.m_Style = 0 == *style ? mitk::RegVisStyle::Grid : mitk::RegVisStyle::Glyph;

    if (const auto direction = GetChoice(body, "direction", DirectionNames, errors); direction.has_value())
      request.m_Direction = 0 == *direction ? mitk::MappingDirection::Direct : mitk::MappingDirection::Inverse;

    // The rule "at least 1" is mitk::CheckRegVisSettings()'s; here only the type.
    request.m_GridFrequency = GetInteger(body, "grid_frequency", std::numeric_limits<int>::min(), std::numeric_limits<int>::max(),
      "Must be a whole number of at least 1.", errors);
    request.m_ShowStartGrid = GetBool(body, "show_start_grid", errors);
    request.m_StartGridColor = GetColor(body, "start_grid_color", "start_grid_color", errors);

    if (const auto colorStyle = GetChoice(body, "color_style", ColorStyleNames, errors); colorStyle.has_value())
      request.m_ColorStyle = 0 == *colorStyle ? mitk::RegVisColorStyle::Uniform : mitk::RegVisColorStyle::Magnitude;

    request.m_UniformColor = GetColor(body, "uniform_color", "uniform_color", errors);
    request.m_MagnitudeColors = GetMagnitudeColors(body, errors);
    request.m_InterpolateColors = GetBool(body, "interpolate_colors", errors);
    GetFieldOfViewRequest(body, request, errors);

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    return request;
  }

  /** Call in the GUI thread. Has no side effects, also not on a registration whose visualization was never set. */
  nlohmann::json DescribeVisualization(const mitk::DataNode* node)
  {
    bool visible = true;
    node->GetVisibility(visible, nullptr);

    nlohmann::json json = {
      { "initialized", false },
      { "visible", visible },
      { "style", nullptr },
      { "direction", nullptr },
      { "grid_frequency", nullptr },
      { "show_start_grid", nullptr },
      { "start_grid_color", nullptr },
      { "color_style", nullptr },
      { "uniform_color", nullptr },
      { "magnitude_colors", nullptr },
      { "interpolate_colors", nullptr },
      { "fov", nullptr }
    };

    if (!mitk::HasRegVisProperties(node))
      return json;

    const auto settings = mitk::GetRegVisSettings(node);
    auto bands = nlohmann::json::array();

    for (const auto& band : settings.m_MagnitudeColors)
      bands.push_back({ { "magnitude_mm", band.m_Magnitude }, { "color", mitk::ToRestColor(band.m_Color) } });

    json["initialized"] = true;

    if (settings.m_Style.has_value())
      json["style"] = mitk::RegVisStyle::Grid == *settings.m_Style ? "grid" : "glyph";

    json["direction"] = ToJson(settings.m_Direction);
    json["grid_frequency"] = settings.m_GridFrequency;
    json["show_start_grid"] = settings.m_ShowStartGrid;
    json["start_grid_color"] = mitk::ToRestColor(settings.m_StartGridColor);
    json["color_style"] = mitk::RegVisColorStyle::Uniform == settings.m_ColorStyle ? "uniform" : "magnitude";
    json["uniform_color"] = mitk::ToRestColor(settings.m_UniformColor);
    json["magnitude_colors"] = bands;
    json["interpolate_colors"] = settings.m_InterpolateColors;
    json["fov"] = {
      { "origin_mm", ToArray(settings.m_FieldOfView.m_Origin) },
      { "size_mm", ToArray(settings.m_FieldOfView.m_Size) },
      { "spacing_mm", ToArray(settings.m_FieldOfView.m_Spacing) }
    };

    return json;
  }

  std::string GetVisualizationField(mitk::RegVisSetting setting)
  {
    switch (setting)
    {
      case mitk::RegVisSetting::Style: return "style";
      case mitk::RegVisSetting::GridFrequency: return "grid_frequency";
      case mitk::RegVisSetting::StartGridColor: return "start_grid_color";
      case mitk::RegVisSetting::UniformColor: return "uniform_color";
      case mitk::RegVisSetting::MagnitudeColors: return "magnitude_colors";
      case mitk::RegVisSetting::FieldOfViewSize: return "fov.size_mm";
      case mitk::RegVisSetting::FieldOfViewSpacing: return "fov.spacing_mm";
    }

    mitkThrow() << "Unknown visualization setting " << static_cast<int>(setting) << ".";
  }

  /**
   * Changes the visualization of a registration as a PATCH asks; a refused PATCH changes nothing. Call in the GUI thread.
   *
   * \param fovReference The node a PATCH names as fov.reference, else nullptr.
   */
  nlohmann::json PatchVisualization(mitk::DataNode* node, const std::string& uid, const VisualizationRequest& request,
    mitk::DataNode* fovReference, const mitk::DataStorage& storage, const mitk::IRestServerService& server, const std::string& path)
  {
    auto* registration = GetRegistration(node, uid, path);

    if (nullptr == Get3DRegistration(*registration))
      ThrowUnsupportedData("Only 3D registrations can be visualized.", "wrong_dimension", path);

    const bool onlyHides = request.m_Visible.has_value() && !*request.m_Visible && !request.ChangesSettings();

    // Hiding needs no settings: a node without them is not drawn either, having no grid geometry yet.
    if (onlyHides)
    {
      node->SetVisibility(false);
      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      return DescribeVisualization(node);
    }

    // Missing or mistyped settings get the view's defaults, on a copy, so that a refused PATCH leaves the node as it is.
    auto current = mitk::DataNode::New();
    current->ConcatenatePropertyList(node->GetPropertyList()->Clone());
    mitk::InitializeRegVisProperties(current);
    auto settings = mitk::GetRegVisSettings(current);

    if (request.m_Style.has_value())
      settings.m_Style = *request.m_Style;
    if (request.m_Direction.has_value())
      settings.m_Direction = *request.m_Direction;
    if (request.m_GridFrequency.has_value())
      settings.m_GridFrequency = *request.m_GridFrequency;
    if (request.m_ShowStartGrid.has_value())
      settings.m_ShowStartGrid = *request.m_ShowStartGrid;
    if (request.m_StartGridColor.has_value())
      settings.m_StartGridColor = *request.m_StartGridColor;
    if (request.m_ColorStyle.has_value())
      settings.m_ColorStyle = *request.m_ColorStyle;
    if (request.m_UniformColor.has_value())
      settings.m_UniformColor = *request.m_UniformColor;
    if (request.m_MagnitudeColors.has_value())
      settings.m_MagnitudeColors = *request.m_MagnitudeColors;
    if (request.m_InterpolateColors.has_value())
      settings.m_InterpolateColors = *request.m_InterpolateColors;

    mitk::DataNode::Pointer fovNode = fovReference;

    if (request.m_FieldOfView.has_value())
    {
      settings.m_FieldOfView.m_Origin = request.m_FieldOfView->m_Origin;
      settings.m_FieldOfView.m_Size = request.m_FieldOfView->m_Size;
      settings.m_FieldOfView.m_Spacing = request.m_FieldOfView->m_Spacing;
    }
    else if (fovNode.IsNull() && !mitk::HasRegVisFieldOfView(node))
    {
      // As the visualizer view: the data the drawn direction maps from; later direction changes keep the field of view.
      const auto relations = ResolveRegistrationRelations(*registration, storage);
      const bool direct = mitk::MappingDirection::Direct == settings.m_Direction;
      fovNode = GetResolvedDefault(direct ? relations.m_Moving : relations.m_Target, "The " + std::string(direct ? "moving" : "target") +
        " data of the registration \"" + node->GetName() + "\" gives the default fov", "Give fov explicitly.", server, path);
    }

    if (fovNode.IsNotNull())
    {
      auto* data = fovNode->GetData();

      if (nullptr == data)
        throw RestException(ErrorResponse::NoData(NameInError(request.m_FieldOfViewReference, fovNode, server), path));

      const auto* geometry = data->GetUpdatedGeometry();

      if (nullptr == geometry)
      {
        ThrowUnsupportedData("The node \"" + fovNode->GetName() + "\" holds a " + data->GetNameOfClass() + " without "
          "geometry, which gives no fov; give fov as data with a geometry, or as origin_mm, size_mm and spacing_mm.",
          "unsupported_type", path);
      }

      settings.m_FieldOfView = mitk::DeriveRegVisFieldOfView(geometry);
    }

    auto errors = nlohmann::json::array();

    for (const auto& violation : mitk::CheckRegVisSettings(settings))
    {
      const bool derivedFieldOfView = fovNode.IsNotNull() && (mitk::RegVisSetting::FieldOfViewSize == violation.m_Setting ||
        mitk::RegVisSetting::FieldOfViewSpacing == violation.m_Setting);

      if (derivedFieldOfView)
        AddValidationError(errors, "fov", "The field of view derived from \"" + fovNode->GetName() + "\" is invalid: " + violation.m_Message);
      else
        AddValidationError(errors, GetVisualizationField(violation.m_Setting), violation.m_Message);
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    bool visible = true;
    node->GetVisibility(visible, nullptr);

    // Drawing a lazy direction would generate it in the GUI thread; a hidden node is not drawn.
    if (request.m_Visible.value_or(visible))
      RequireKernel(uid, *registration, settings.m_Direction, path);

    mitk::SetRegVisSettings(node, settings);

    if (request.m_Visible.has_value())
      node->SetVisibility(*request.m_Visible);

    mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    return DescribeVisualization(node);
  }
}

QmitkRegistrationEvaluationCleanup::~QmitkRegistrationEvaluationCleanup()
{
  this->Detach();
}

void QmitkRegistrationEvaluationCleanup::Watch(mitk::DataStorage* storage)
{
  std::lock_guard<std::mutex> lock(m_Mutex);

  if (m_Storage.Lock().GetPointer() == storage)
    return;

  if (auto watched = m_Storage.Lock(); watched.IsNotNull())
  {
    watched->RemoveNodeEvent.RemoveListener(
      mitk::MessageDelegate1<QmitkRegistrationEvaluationCleanup, const mitk::DataNode*>(this, &QmitkRegistrationEvaluationCleanup::OnNodeRemoved));
  }

  m_Storage = storage;

  if (nullptr != storage)
  {
    storage->RemoveNodeEvent.AddListener(
      mitk::MessageDelegate1<QmitkRegistrationEvaluationCleanup, const mitk::DataNode*>(this, &QmitkRegistrationEvaluationCleanup::OnNodeRemoved));
  }
}

void QmitkRegistrationEvaluationCleanup::Detach()
{
  this->Watch(nullptr);
}

void QmitkRegistrationEvaluationCleanup::OnNodeRemoved(const mitk::DataNode* node)
{
  mitk::DataStorage::Pointer storage;

  {
    std::lock_guard<std::mutex> lock(m_Mutex);
    storage = m_Storage.Lock();
  }

  if (storage.IsNull())
    return;

  // Removing an evaluation calls this again, for a node no evaluation refers to.
  const auto evaluations = storage->GetSubset(mitk::TNodePredicateDataType<mitk::RegEvaluationObject>::New());

  for (const auto& evaluationNode : *evaluations)
  {
    const auto* evaluation = dynamic_cast<const mitk::RegEvaluationObject*>(evaluationNode->GetData());

    if (evaluationNode.GetPointer() != node && nullptr != evaluation && evaluation->RefersTo(node))
      storage->Remove(evaluationNode);
  }
}

std::vector<RestRoute> CreateRegistrationRoutes(mitk::IRestServerService* server,
  std::shared_ptr<QmitkRegistrationEvaluationCleanup> evaluationCleanup, std::shared_ptr<QmitkRegistrationRouteState> state)
{
  std::vector<RestRoute> routes;

  RestRoute listAlgorithms;
  listAlgorithms.Method = "GET";
  listAlgorithms.Path = AlgorithmsPath;
  listAlgorithms.Summary = "List the registration algorithms that MITK finds, with their profiles";
  listAlgorithms.Description =
    "The algorithms of the MatchPoint Algorithm Browser view: the algorithm DLLs in the search locations of the user's "
    "preferences. Reads their profiles; no algorithm is instantiated. Query parameters, all optional and combined: "
    "data_type, image or point_set; transform_model, like rigid, translation, affine or deformable; dimension, which "
    "moving and target dimension both equal; modality, like CT or MR, which matches algorithms that name it or take any "
    "modality; keyword, which equals one of the keywords; search, text in the name, description or keywords; limit "
    "(default 50, at most 1000) and offset. Text comparisons ignore case. Returns {data: [algorithm], meta: "
    "{total_count, returned_count, limit, offset, links: {prev, next}, only where there is such a page}}, one entry "
    "per algorithm id: {id, location, namespace, name, "
    "version, build_tag, description, data_type, dimensions: {moving, target}, modality: {moving, target}, subject, "
    "object, transform_model, transform_domain, metric, optimization, resolution_style, deterministic, "
    "computation_style, keywords}. The profile fields are lists of what the profile states, null if it states "
    "nothing, in the profile's own words (like Image); description is a text, empty if not stated, and the dimensions "
    "are numbers or null; deterministic is true or null (not stated). id is namespace::name::version and stays the same across "
    "builds of an algorithm: remember algorithms by it and reach them through location, which is null for ids with a "
    "slash. build_tag is the one of the build in use. If MITK finds no algorithm at all, whatever the filter, meta.hint "
    "says where the user sets the search locations. Errors: 400 INVALID_REQUEST for an invalid query parameter.";
  listAlgorithms.Handler = [state](const RestRequest& request) {
    const auto filter = GetFilter(request);
    const auto page = mitk::RestPage::FromRequest(request);
    auto& catalog = *state->m_Catalog;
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
      std::string hint = "MITK found no registration algorithms. The user sets where MITK searches for them on the "
        "MatchPoint page of the preferences.";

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
    "canceled; iterative, null or {max_iterations}, the maximum of a resolution level, null if not known; "
    "multi_resolution, null or {levels, "
    "moving_schedule, target_schedule}, the scaling factors per level and dimension}. parameters holds the default "
    "value of each readable parameter by name, in the property JSON of node properties: plain JSON for the bool, int, "
    "long, float and string parameters, {type, value} with the MITK property type for the others; a default that its "
    "MITK property cannot hold (long and unsigned_long beyond 32 bits) is left out, the parameter is still listed in "
    "parameter_info and can be set. parameter_info gives "
    "per parameter {value_type: bool, int, unsigned_int, long, unsigned_long, float, double, string or double_array; "
    "readable; writable}. unsupported_parameters lists {name, type_name} of parameters of other types, which cannot "
    "be set. MatchPoint gives parameters no description, unit or range; their meaning comes from the profile and the "
    "names. TransformParameters are raw ITK values (Euler3D: the rotations around x, y and z in radians, then the "
    "translation in mm). Algorithms built sealed expose no parameters. Errors: 404 ALGORITHM_NOT_FOUND, the catalogue "
    "has no algorithm with the id; 422 REGISTRATION_FAILED, the DLL cannot be loaded or gives no algorithm.";
  getAlgorithm.Handler = [details, state](const RestRequest& request) {
    return RestResponse::FromData(details->Get(*state->m_Catalog, request.PathParams.at("id"), request.Path));
  };
  routes.push_back(getAlgorithm);

  const std::string nodeRefDescription =
    "NodeRef: {uid, name, data_type, relation}, relation being where the relation was found: complete (by id and DICOM), "
    "id, data (DICOM only) or legacy (properties of older MITK versions); {uid: null, loaded: false, reference: "
    "{data_uid, sop_instance_uids, series_instance_uid}} if the data is not loaded, with what the relation stores; "
    "{uid: null, ambiguous: true, candidates: [{uid, name}]} if several nodes match, like clones sharing DICOM UIDs; "
    "null without relation.";

  const std::string kernelDescription =
    "direct maps moving to target space (points, point sets), inverse target to moving space (resampling images); "
    "each is {status, model, model_name, affine, field, limited_to}, or null for a registration that is not 3D. status: "
    "available; lazy, generated on first use, which can take minutes for a deformation field, so that endpoints "
    "needing it answer 409 KERNEL_NOT_AVAILABLE and POST /api/v1/registration/registrations/{uid}/precompute "
    "generates it; missing, the direction cannot be mapped. model: matrix or field, null where not known without "
    "generating. affine, for the matrix model: {matrix (3x3 rows), offset_mm, rigid, and for rigid ones center_mm, "
    "translation_mm, rotation_deg}. The direct transform maps a moving point p to R (p - c) + c + t, with c the center "
    "of rotation in moving space (the center of the kernel's transform where it has one, else the world origin), t the "
    "translation in mm, and R from rotation_deg in the convention of itk::Euler3DTransform: R = Rz Rx Ry, i.e. rotation "
    "around y first, then x, then z. The matrix and offset relate to them by t = offset - c + R c. field: the grid "
    "{origin_mm, spacing_mm, size, direction} of a deformation field, null if none or not known without generating; "
    "limited_to: the region a limited kernel is defined in, same shape, null if unlimited.";

  RestRoute runRegistration;
  runRegistration.Method = "POST";
  runRegistration.Path = RegistrationsPath;
  runRegistration.Summary = "Compute a registration of moving onto target data with an algorithm, as the MatchPoint Algorithm Control view does";
  runRegistration.Description =
    "Runs as a job: query parameter wait (seconds, at most 120) waits for it; follow it at GET /api/v1/jobs/{id}. Body: "
    "{algorithm: an id of GET /api/v1/registration/algorithms (a full UID is taken too; the build in use runs), moving, "
    "target: uids of images or point sets as the algorithm's inputs allow, moving_mask, target_mask (optional, images "
    "only, for algorithms with masks): {segmentation: uid of a segmentation with the geometry of the image, label: label "
    "value}, parameters (optional): values of writable parameters by name, plain JSON or {type, value} as the algorithm "
    "resource shows them, converted by the parameter's value_type; a double_array has as many values as the algorithm "
    "resource shows unless that shows none, timepoint_ms (optional), moving_time_step, "
    "target_time_step (optional, counted from 0), name (optional, default \"Reg #N\")}. Registrations are 3D, so data "
    "with several time steps contributes one: its explicit time step, else the one covering timepoint_ms, else the one "
    "covering the selected time point; timepoint_ms together with both time steps is refused. A mask uses the time step "
    "of its segmentation that covers the start of its image's step. Masks have to cover a sizeable region on many "
    "slices: a mask that misses every sample point of a coarse resolution level, like a thin label on a few slices, can "
    "keep the algorithm in its first iteration forever (seen with MultiModal.rigid.default), so that the run never "
    "ends: a DELETE of a cancelable run ends its job as canceled, but the algorithm does not stop, and further runs "
    "answer BUSY until MITK restarts. Images are cast to the algorithm's pixel "
    "type where needed. Point sets go to the algorithm in ascending order of their point ids, without gaps. "
    "RigidClosedForm pairs the n-th points of moving and target and fails for sets of unequal size. "
    "TransformParameters, where an algorithm has them, set the transform the run starts from, as "
    "ITK parameters of the transform from target to moving space (the inverse direction; rigid: the rotations around "
    "x, y and z in radians, then the translation in mm). MITK's rigid, affine and translation algorithms then "
    "initialize center and translation by the image geometries, keeping the rotation, unless PreinitTransform is "
    "false; with false, the run starts exactly from TransformParameters, rotating around the world origin. One run at "
    "a time: 409 BUSY while a run is in progress, also one the user started in a view "
    "or a canceled one that is still stopping; wait, or ask the user. Right after a run ended, BUSY can still come for "
    "a moment; retry then. The job's id is the id of the run's progress task, which GET "
    "/api/v1/workbench/tasks lists and the user sees as a card. progress is the share of resolution levels times "
    "iterations done, null before the first iteration and if the algorithm tells no maximum; message names level and "
    "iteration, or what the algorithm does, like initializing or stopping. A run of a stoppable "
    "algorithm is cancelable, with DELETE /api/v1/jobs/{id}, which ends the job canceled, or by the user on the card, which "
    "fails it as canceled in the Workbench; a canceled run stores nothing. "
    "DELETE of a run that has ended answers 409 JOB_NOT_CANCELABLE; if the run succeeds while the cancel is on its way, "
    "the answer shows succeeded and the registration stays. On success the "
    "job's result is {node: {uid, name, data_type}, registration: as GET /api/v1/registration/registrations/{uid} "
    "gives it, time_steps: {moving, target}, stop_condition: why the algorithm stopped, or null, casted: whether images "
    "were cast}. The registration node is added without parent, related to moving and target data, and stores the "
    "parameter values the run started with, as far as MITK properties can hold them. Errors: 400 INVALID_REQUEST "
    "(malformed body; moving and target the same node at the same time step; a time step the data does not have; with "
    "validation_errors [{field, message}] for parameters, masks and a time selected "
    "twice); 404 NODE_NOT_FOUND, NO_DATA, ALGORITHM_NOT_FOUND; 409 BUSY; 422 UNSUPPORTED_DATA (details.reason wrong_dimension or unsupported_type; no_masks for masks given to an algorithm without masks), "
    "NO_DATA_AT_TIME_POINT, REGISTRATION_FAILED (the algorithm cannot be loaded); 503 DATASTORAGE_NOT_AVAILABLE. A "
    "failing algorithm ends the job as failed, with its message.";
  runRegistration.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;

    // A malformed wait is refused before any work starts; Respond() reads it again.
    RestJob::GetWait(request);
    const auto storage = GetDataStorage(*server, path);
    const auto body = request.GetJsonBody();

    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    if (!body.contains("algorithm") || !body["algorithm"].is_string())
      throw RestException(ErrorResponse::InvalidRequest("\"algorithm\" must be the id of an algorithm.", path));

    RunRequest runRequest;
    runRequest.m_MovingNode = FindNode(*server, body, "moving", "moving", path);
    runRequest.m_TargetNode = FindNode(*server, body, "target", "target", path);
    runRequest.m_MovingUid = body["moving"].get<std::string>();
    runRequest.m_TargetUid = body["target"].get<std::string>();
    runRequest.m_MovingMask = GetMaskRequest(*server, body, "moving_mask", path);
    runRequest.m_TargetMask = GetMaskRequest(*server, body, "target_mask", path);
    runRequest.m_MovingTimeStep = GetTimeStep(body, "moving_time_step", path);
    runRequest.m_TargetTimeStep = GetTimeStep(body, "target_time_step", path);

    if (body.contains("timepoint_ms") && !body["timepoint_ms"].is_null())
    {
      if (!body["timepoint_ms"].is_number())
        throw RestException(ErrorResponse::InvalidRequest("\"timepoint_ms\" must be a time point in milliseconds.", path));

      runRequest.m_TimePoint = body["timepoint_ms"].get<mitk::TimePointType>();
    }

    runRequest.m_Name = GetName(body, path);

    auto run = std::make_shared<RegistrationRun>();
    run->m_Server = server;
    run->m_State = state;
    run->m_Storage = storage;

    auto& catalog = *state->m_Catalog;
    const auto entry = catalog.FindEntry(body["algorithm"].get<std::string>());

    if (!entry.has_value())
    {
      mitk::ThrowRestError("ALGORITHM_NOT_FOUND", "Not Found", "The catalogue has no algorithm " + body["algorithm"].get<std::string>() +
        ". GET /api/v1/registration/algorithms lists the algorithms.", 404, path);
    }

    try
    {
      runRequest.m_Algorithm = catalog.CreateAlgorithm(*entry);
    }
    catch (const mitk::Exception& e)
    {
      mitk::ThrowRestError("REGISTRATION_FAILED", "Unprocessable Entity", "Cannot load the algorithm " + entry->m_Id + ": " + e.GetDescription(), 422, path);
    }

    run->m_AlgorithmUID = runRequest.m_Algorithm->getUID()->toStr();

    if ((runRequest.m_MovingMask.has_value() || runRequest.m_TargetMask.has_value()) &&
        !mitk::MaskedAlgorithmHelper::HasMaskedRegistrationAlgorithmInterface(runRequest.m_Algorithm))
    {
      ThrowUnsupportedData("The algorithm " + entry->m_Id + " takes no masks.", "no_masks", path);
    }

    if (body.contains("parameters"))
      SetParameters(*runRequest.m_Algorithm, body["parameters"], path);

    return RestJob::Respond(request, mitk::CallInGuiThread(*server, [&]() { return PrepareRun(runRequest, run, path); }));
  };
  routes.push_back(runRegistration);

  RestRoute listRegistrations;
  listRegistrations.Method = "GET";
  listRegistrations.Path = RegistrationsPath;
  listRegistrations.Summary = "List the registrations with their moving and target data";
  listRegistrations.Description =
    "Registrations are the nodes holding a MAPRegistrationWrapper. Query parameters, all optional: moving, target, "
    "involving: a node uid, to list only registrations with that node as moving data, as target data, or as either; "
    "a node counts also as one of the candidates of an ambiguous relation; limit (default 50, at most 1000) and offset. "
    "Returns {data: [{uid, name, algorithm, moving, target, direct: {status, model}, inverse: {status, model}}], meta: "
    "{total_count, returned_count, limit, offset, links: {prev, next}, only where there is such a page}}, the fields "
    "as GET /api/v1/registration/registrations/{uid} "
    "gives them. " + nodeRefDescription + " Never generates a kernel. Errors: 400 INVALID_REQUEST; 404 NODE_NOT_FOUND for "
    "an unknown filter node; 503 DATASTORAGE_NOT_AVAILABLE.";
  listRegistrations.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto findFilterNode = [&](const std::string& name) {
      const auto uid = GetText(request, name);
      return uid.has_value() ? mitk::FindRestNode(*server, *uid, path) : mitk::DataNodeHandle();
    };

    const auto moving = findFilterNode("moving");
    const auto target = findFilterNode("target");
    const auto involving = findFilterNode("involving");
    const auto page = mitk::RestPage::FromRequest(request);

    std::size_t totalCount = 0;
    const auto descriptions = mitk::CallInGuiThread(*server, [&]() {
      std::vector<RegistrationDescription> pageDescriptions;
      const auto nodes = storage->GetSubset(mitk::MITKRegistrationHelper::RegNodePredicate());

      for (const auto& node : *nodes)
      {
        const auto* registration = dynamic_cast<const MAPRegistrationWrapper*>(node->GetData());
        const auto relations = ResolveRegistrationRelations(*registration, *storage);

        if ((nullptr != moving && !relations.m_Moving.Refers(moving.get())) ||
            (nullptr != target && !relations.m_Target.Refers(target.get())) ||
            (nullptr != involving && !relations.m_Moving.Refers(involving.get()) && !relations.m_Target.Refers(involving.get())))
        {
          continue;
        }

        if (totalCount >= page.Offset && pageDescriptions.size() < page.Limit)
          pageDescriptions.push_back(DescribeRegistration(node, *registration, relations, *server, false));

        ++totalCount;
      }

      return pageDescriptions;
    });

    auto data = nlohmann::json::array();

    for (const auto& description : descriptions)
      data.push_back(description.Complete(*state->m_Catalog));

    return RestResponse::FromDataWithMeta(data, page.MakeMeta(request, totalCount));
  };
  routes.push_back(listRegistrations);

  RestRoute getRegistration;
  getRegistration.Method = "GET";
  getRegistration.Path = RegistrationsPath + "/:uid";
  getRegistration.Summary = "Describe a registration: algorithm, moving and target data, and what each mapping direction is";
  getRegistration.Description =
    "Path parameter: the uid of a registration node. Never generates a kernel. Returns {data: {uid, name, "
    "registration_uid, algorithm, dimensions: {moving, target}, moving, target, direct, inverse, parameters, tags}}. "
    "algorithm: {id, name, build_tag, location} from the algorithm UID the registration stores, build_tag null if the "
    "UID names none, location null unless the catalogue has the id; registrations made in the MatchPoint Registration "
    "Manipulator view or with POST "
    "/api/v1/registration/registrations/manual have id org.mitk::manual_registration, those whose transform was PATCHed "
    "the id the PATCH named; null if unknown. moving, target: the data the registration relates, as NodeRef. " +
    nodeRefDescription + " " + kernelDescription + " parameters: the parameter values the run started with, in the "
    "property JSON of node properties, null if the registration stores none (made before MITK stored them, not computed "
    "by an algorithm, or its transform was PATCHed). tags: MatchPoint's registration tags. Errors: 404 NODE_NOT_FOUND, "
    "REGISTRATION_NOT_FOUND (the node holds no registration); 503 DATASTORAGE_NOT_AVAILABLE.";
  getRegistration.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto& uid = request.PathParams.at("uid");
    const auto node = mitk::FindRestNode(*server, uid, path);

    const auto description = mitk::CallInGuiThread(*server, [&]() {
      const auto* registration = GetRegistration(node.get(), uid, path);
      return DescribeRegistration(node.get(), *registration, ResolveRegistrationRelations(*registration, *storage), *server, true);
    });

    return RestResponse::FromData(description.Complete(*state->m_Catalog));
  };
  routes.push_back(getRegistration);

  const std::string rigidTransformDescription =
    "The direct transform maps a moving point p to R (p - c) + c + t, with c the center of rotation, t the translation "
    "in mm, and R from rotation_deg, Euler angles in degrees in the convention of itk::Euler3DTransform: R = Rz Rx Ry, "
    "i.e. rotation around y first, then x, then z.";

  RestRoute createManual;
  createManual.Method = "POST";
  createManual.Path = RegistrationsPath + "/manual";
  createManual.Summary = "Create a rigid registration from a translation and rotation";
  createManual.Description =
    "For initial alignment where algorithms fail (data far apart or flipped), corrections of a result by a few mm or "
    "degrees, and transforms known from elsewhere. Synchronous. Body: {moving, target: uids of the images, "
    "segmentations or point sets the registration relates, required without base, with base defaulting to the base's "
    "moving and target data; base (optional): uid of a registration to build on: the result is the base followed by "
    "this transform, which then acts in the base's target space, on the moving data as the base places it; base "
    "alone, without transform fields, copies the registration; initialize (optional, not with base or matrix): "
    "centers (default), starting from the offset that moves the center of the moving data onto the center of the "
    "target data, or none, starting from the identity; rotation_deg: [x, y, z] in degrees; translation_mm: [x, y, z], "
    "added to the start; center_mm: [x, y, z], the center of rotation in moving space (with base: in the base's target "
    "space), or center_target_mm: a point in target space, like one read off a screenshot of the aligned data, moved "
    "into moving space by the start; center (optional, instead of these two): moving_center (default), the center of "
    "the moving data's own geometry, with base where the base places it, or world_origin; matrix: "
    "[[3 rows of 3 numbers]] with offset_mm: [x, y, z], the direct transform p -> matrix p + offset_mm, as GET reports "
    "direct.affine, instead of rotation_deg, translation_mm "
    "and the center fields, must be a rotation; center then gives the center of rotation the registration reports; "
    "name (optional, default \"ManualRegistration\", with base \"<base name> manual refined\")}. " +
    rigidTransformDescription + " Without base and matrix, t is the start offset plus translation_mm, and GET reports "
    "their sum as translation_mm. With base, GET reports the combined transform: rotation_deg and translation_mm of "
    "base and transform together, and as center_mm the point of moving space that the base maps onto the center of "
    "rotation. Both directions are concrete matrices, unless base contributes a direction that is "
    "generated on first use. The registration's algorithm is org.mitk::manual_registration; to tune it, PATCH it. "
    "Returns 201 with {data: registration as GET /api/v1/registration/registrations/{uid} gives it, meta: {location}}. "
    "The node is added without parent, related to moving and target data. Errors: 400 INVALID_REQUEST (malformed body; "
    "moving or target missing without base; with validation_errors [{field, message}] for invalid values, matrix "
    "combined with the other transform fields, options that do not apply); 404 NODE_NOT_FOUND, NO_DATA; 409 "
    "RELATION_UNRESOLVED (with base and without moving or target: the base's moving or target data is not loaded, "
    "ambiguous or not recorded; details is its NodeRef), KERNEL_NOT_AVAILABLE (moving_center with base and "
    "rotation_deg while the base's direct mapping is not generated yet or missing; details as map-points gives them, "
    "precompute naming the base; or give center_mm or center: world_origin); 422 NOT_A_REGISTRATION (base), "
    "UNSUPPORTED_DATA (details.reason not_rigid for a matrix that is no rotation, wrong_dimension for data or a base "
    "that is not 3D, unsupported_type, center_not_mapped if, with rotation_deg, the base cannot map the center of "
    "the moving data); 503 "
    "DATASTORAGE_NOT_AVAILABLE.";
  createManual.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto manualRequest = GetManualRequest(*server, request.GetJsonBody(), path);

    const auto description = mitk::CallInGuiThread(*server, [&]() {
      return CreateManualRegistration(manualRequest, *server, *storage, path);
    });

    const auto location = "/api/v1" + RegistrationsPath + "/" + description.m_Json.at("uid").get<std::string>();
    return RestResponse::FromDataWithMeta(description.Complete(*state->m_Catalog), { { "location", location } }, 201);
  };
  routes.push_back(createManual);

  RestRoute patchRegistration;
  patchRegistration.Method = "PATCH";
  patchRegistration.Path = RegistrationsPath + "/:uid";
  patchRegistration.Summary = "Rename a registration, or change the transform of a rigid or affine registration in place";
  patchRegistration.Description =
    "Path parameter: the uid of a registration node. Body, all optional: {name: the new name; transform: the new direct "
    "transform, absolute, never a delta: rotation_deg, translation_mm and center_mm or center_target_mm as GET reports "
    "them in direct.affine, or matrix with offset_mm instead; algorithm (only with transform): what produced the new "
    "transform, stored as the registration's algorithm, default org.mitk::manual_registration; name another origin "
    "here, like an external tool}. Changes the registration in place, so that evaluations, the field visualization "
    "and relations to it stay and show the change at once. " + rigidTransformDescription + " Fields of transform that "
    "are left out keep their values: a new center (center_mm in moving space, or center_target_mm, a point in target "
    "space moved into moving space by the registration as it is) keeps the mapping, the translation follows it; then "
    "rotation_deg and translation_mm replace the current values. So writing back what GET reports changes nothing, and "
    "{rotation_deg, center_target_mm} rotates around that target point, which stays where it is. center_target_mm "
    "does not come with translation_mm: PATCH the center first, then the translation. matrix is [[3 rows "
    "of 3 numbers]] with offset_mm, the transform p -> matrix p + offset_mm, as direct.affine reports them, and may be "
    "affine; the registration keeps its center of rotation. Only registrations whose direct kernel is a matrix (rigid "
    "or affine) and whose inverse kernel is no deformation field take a transform, and an affine one only as matrix. "
    "A transform replaces the algorithm and removes the stored run parameters, which belong to the former one. Data "
    "mapped with the registration before is out of date then, and nothing tracks that: GET "
    "/api/v1/registration/relations/{uid} lists it (other_role mapped data); map it again if it is still needed. "
    "Registrations made earlier with this one as base keep the former transform, and the relations do not list them. There "
    "is no undo: to keep the original, copy it first with POST /api/v1/registration/registrations/manual and only "
    "base, and PATCH the copy. Returns {data: registration as GET gives it}. Errors: 400 INVALID_REQUEST (malformed "
    "body; with validation_errors [{field, message}] for invalid values, matrix combined with the other transform "
    "fields, center_target_mm with translation_mm, algorithm without transform); 404 NODE_NOT_FOUND, "
    "REGISTRATION_NOT_FOUND (the node holds no "
    "registration); 409 REGISTRATION_IN_USE (a mapping or precompute job reads the registration, started through REST "
    "or in a view; PATCH once it has ended); 422 UNSUPPORTED_DATA (details.reason not_matrix; not_rigid for "
    "rotation_deg, translation_mm or a center on an affine registration, which takes matrix; wrong_dimension for a "
    "registration that is not 3D); 503 DATASTORAGE_NOT_AVAILABLE.";
  patchRegistration.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto& uid = request.PathParams.at("uid");
    const auto body = request.GetJsonBody();

    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    const auto name = GetName(body, path);
    auto errors = nlohmann::json::array();
    std::optional<TransformRequest> transform;

    if (IsGiven(body, "transform"))
    {
      const auto& fields = body["transform"];
      const auto isGiven = [&fields](const std::string& key) { return IsGiven(fields, key); };

      if (!fields.is_object())
        AddValidationError(errors, "transform", "Must be an object.");
      else if (std::none_of(RigidTransformKeys.begin(), RigidTransformKeys.end(), isGiven) && !isGiven("matrix") && !isGiven("offset_mm"))
        AddValidationError(errors, "transform", "Must hold rotation_deg, translation_mm, center_mm or center_target_mm, or matrix with offset_mm.");
      else
      {
        transform = GetTransformRequest(fields, "transform.", errors);

        // The translation this request replaces would move the center.
        if (isGiven("center_target_mm") && isGiven("translation_mm"))
          AddValidationError(errors, "transform.translation_mm", "Cannot be combined with center_target_mm; PATCH the center first, then the translation.");
      }
    }

    auto algorithm = ManualRegistrationAlgorithmUID;

    if (IsGiven(body, "algorithm"))
    {
      if (!IsGiven(body, "transform"))
        AddValidationError(errors, "algorithm", "Applies only with transform.");
      else if (!body["algorithm"].is_string() || body["algorithm"].get<std::string>().empty())
        AddValidationError(errors, "algorithm", "Must be a text that is not empty.");
      else
        algorithm = body["algorithm"].get<std::string>();
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    const auto node = mitk::FindRestNode(*server, uid, path);

    const auto description = mitk::CallInGuiThread(*server, [&]() {
      auto* registration = GetRegistration(node.get(), uid, path);

      if (transform.has_value())
        PatchTransform(*registration, node->GetName(), *transform, algorithm, path);

      if (name.has_value())
        node->SetName(*name);

      if (transform.has_value() || name.has_value())
        mitk::RenderingManager::GetInstance()->RequestUpdateAll();

      return DescribeRegistration(node.get(), *registration, ResolveRegistrationRelations(*registration, *storage), *server, true);
    });

    return RestResponse::FromData(description.Complete(*state->m_Catalog));
  };
  routes.push_back(patchRegistration);

  RestRoute precompute;
  precompute.Method = "POST";
  precompute.Path = RegistrationsPath + "/:uid/precompute";
  precompute.Summary = "Generate a mapping direction of a registration that is computed on first use, like the inversion of a deformation field";
  precompute.Description =
    "Path parameter: the uid of a registration node. Body: {direction: direct or inverse}. MatchPoint computes the "
    "direction an algorithm did not compute: rigid and affine registrations get both at once, deformation fields are "
    "inverted on first use, which can take minutes. Requests that need a lazy direction answer 409 "
    "KERNEL_NOT_AVAILABLE instead of waiting; this endpoint generates it as a job: query parameter wait (seconds, at "
    "most 120) waits for it. The job is not cancelable; its id is the id of its progress task. Its result is "
    "{registration: as GET /api/v1/registration/registrations/{uid} gives it}, with the direction available. A "
    "direction that is available already gives a job that has ended, with an id of its own and no progress task. A "
    "failing generation ends the job as failed, with its message. Errors: 400 INVALID_REQUEST; 404 NODE_NOT_FOUND, "
    "REGISTRATION_NOT_FOUND; 409 KERNEL_NOT_AVAILABLE if the direction is missing, so that there is nothing to "
    "generate it from; 422 UNSUPPORTED_DATA (wrong_dimension) for a registration that is not 3D; 503 "
    "DATASTORAGE_NOT_AVAILABLE.";
  precompute.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;

    // A malformed wait is refused before any work starts; Respond() reads it again.
    RestJob::GetWait(request);
    const auto storage = GetDataStorage(*server, path);
    const auto& uid = request.PathParams.at("uid");
    const auto body = request.GetJsonBody();

    const auto directionName = body.is_object() && body.contains("direction") && body["direction"].is_string()
      ? body["direction"].get<std::string>()
      : std::string();

    if ("direct" != directionName && "inverse" != directionName)
      throw RestException(ErrorResponse::InvalidRequest("\"direction\" must be direct or inverse.", path));

    const auto direction = "direct" == directionName ? mitk::MappingDirection::Direct : mitk::MappingDirection::Inverse;
    const auto node = mitk::FindRestNode(*server, uid, path);

    struct Target
    {
      MAPRegistrationWrapper::Pointer m_Registration;
      std::optional<RegistrationDescription> m_Available;
      std::string m_Description;
      std::optional<std::string> m_AlgorithmUID;
    };

    const auto target = mitk::CallInGuiThread(*server, [&]() {
      auto* registration = GetRegistration(node.get(), uid, path);

      if (nullptr == Get3DRegistration(*registration))
        ThrowUnsupportedData("Only directions of 3D registrations can be generated.", "wrong_dimension", path);

      const auto status = GetKernelStatus(*registration, direction);

      if (KernelStatus::Missing == status)
        ThrowKernelNotAvailable(uid, direction, status, path);

      Target result{ registration, std::nullopt, "Precompute the " + ToJson(direction) + " mapping of '" + node->GetName() + "'",
        GetAlgorithmUID(*registration) };

      if (KernelStatus::Available == status)
        result.m_Available = DescribeRegistration(node.get(), *registration, ResolveRegistrationRelations(*registration, *storage), *server, true);

      return result;
    });

    const auto& description = target.m_Description;

    if (target.m_Available.has_value())
    {
      auto job = server->CreateJob(description);
      job->Succeed({ { "registration", target.m_Available->Complete(*state->m_Catalog) } });
      return RestJob::Respond(request, job);
    }

    auto task = std::make_shared<mitk::ProgressTask>(description);
    auto job = server->CreateJob(description, task->GetId());

    QThreadPool::globalInstance()->start([server, state, job, task = std::move(task), registration = target.m_Registration, node, storage, direction,
      algorithmUID = target.m_AlgorithmUID]() {
      try
      {
        {
          // Generating only reads the kernels, as a mapping does; whoever replaces them has to wait.
          const auto use = registration->AcquireUse();

          if (mitk::MappingDirection::Direct == direction)
            registration->PrecomputeDirectMapping();
          else
            registration->PrecomputeInverseMapping();
        }

        // Describing the algorithm can scan the catalogue, which is no work for the GUI thread.
        auto algorithm = DescribeAlgorithm(*state->m_Catalog, algorithmUID);

        PostCompletion(state, *server, job, "The mapping was generated but cannot be described: ",
          [server, job, registration, node, storage, algorithm = std::move(algorithm)]() {
            auto generated = DescribeRegistration(node.get(), *registration, ResolveRegistrationRelations(*registration, *storage), *server, true).m_Json;
            generated["algorithm"] = algorithm;
            job->Succeed({ { "registration", generated } });
          });
      }
      catch (const mitk::Exception& e)
      {
        job->Fail(e.GetDescription());
      }
      catch (const std::exception& e)
      {
        job->Fail(e.what());
      }

      task->Finish();
    });

    return RestJob::Respond(request, job);
  };
  routes.push_back(precompute);

  RestRoute mapPoints;
  mapPoints.Method = "POST";
  mapPoints.Path = RegistrationsPath + "/:uid/map-points";
  mapPoints.Summary = "Map points with a registration, from moving to target space or back";
  mapPoints.Description =
    "Path parameter: the uid of a registration node. Body: {direction: moving_to_target, by the direct kernel, or "
    "target_to_moving, by the inverse kernel; and the points, either points: [[x, y, z], ...] in world mm, or pixels: "
    "[[x, y], ...] of a screenshot of a 2D render window with window (the window id), image_size and view_state, as "
    "the header X-MITK-Screenshot of GET /api/v1/rendering/windows/{id}/screenshot gives them}. Points of the moving data reach target space with moving_to_target; resampling an image onto "
    "the target pulls its values the other way, target_to_moving. Returns {data: {direction, points: [{input, output, "
    "mapped}]}}, input and output in world mm; output is null and mapped false where the kernel cannot map the point, "
    "like outside a limited deformation field. PUT /api/v1/rendering/selected-position shows a mapped point. Never "
    "generates a kernel: a lazy direction answers 409 KERNEL_NOT_AVAILABLE with details {direction, status, precompute}, "
    "direction being direct or inverse as the precompute body takes it, precompute the endpoint that generates the "
    "direction (null if the direction is missing). Errors: 400 "
    "INVALID_REQUEST; 404 NODE_NOT_FOUND, REGISTRATION_NOT_FOUND (the node holds no registration), "
    "RENDER_WINDOW_NOT_FOUND (pixels of an unknown window); 409 KERNEL_NOT_AVAILABLE, VIEW_CHANGED (the window shows "
    "another view than the screenshot: take a new one); 422 UNSUPPORTED_DATA "
    "(wrong_dimension) for a registration that is not 3D; 503 RENDER_WINDOW_NOT_AVAILABLE (pixels while the window "
    "does not exist).";
  mapPoints.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto& uid = request.PathParams.at("uid");
    const auto body = request.GetJsonBody();

    const auto directionName = body.is_object() && body.contains("direction") && body["direction"].is_string()
      ? body["direction"].get<std::string>()
      : std::string();

    if ("moving_to_target" != directionName && "target_to_moving" != directionName)
      throw RestException(ErrorResponse::InvalidRequest("\"direction\" must be moving_to_target or target_to_moving.", path));

    const auto direction = "moving_to_target" == directionName ? mitk::MappingDirection::Direct : mitk::MappingDirection::Inverse;
    const auto node = mitk::FindRestNode(*server, uid, path);

    const auto points = mitk::CallInGuiThread(*server, [&]() {
      const auto* registration = GetRegistration(node.get(), uid, path);

      if (nullptr == Get3DRegistration(*registration))
        ThrowUnsupportedData("Only 3D registrations map points.", "wrong_dimension", path);

      RequireKernel(uid, *registration, direction, path);

      auto result = nlohmann::json::array();

      for (const auto& point : mitk::GetRestWorldPoints(body, path))
      {
        mitk::Point3D output;
        const bool mapped = mitk::MappingDirection::Direct == direction
          ? registration->MapPoint<3, 3>(point, output)
          : registration->MapPointInverse<3, 3>(point, output);

        result.push_back({
          { "input", mitk::ToRestJson(point) },
          { "output", mapped ? mitk::ToRestJson(output) : nlohmann::json() },
          { "mapped", mapped }
        });
      }

      return result;
    });

    return RestResponse::FromData({ { "direction", directionName }, { "points", points } });
  };
  routes.push_back(mapPoints);

  RestRoute mapData;
  mapData.Method = "POST";
  mapData.Path = MappingsPath;
  mapData.Summary = "Map an image, segmentation or point set with a registration, as the MatchPoint Mapper view does";
  mapData.Description =
    "Runs as a job: query parameter wait (seconds, at most 120) waits for it; follow it at GET /api/v1/jobs/{id}. The "
    "job is not cancelable; its id is the id of its progress task. Body: {input: uid of an image, segmentation or "
    "point set; registration (optional): uid of a registration, without it the identity, which resamples input onto "
    "the grid of reference; reference (optional): uid of an image or segmentation whose grid (of its first time step) "
    "the result gets, default the registration's target data (refused as reference if that is a point set: name an "
    "image then), required without registration where a grid is needed (images and segmentations); refine_geometry "
    "(optional, default false): instead of resampling, copy the input (image or segmentation) and compose its geometry "
    "with the registration's direct kernel, which has to be a matrix (rigid or affine); needs a registration; "
    "interpolator (optional, images only): nearest, linear (default), bspline3, wsinc_hamming or wsinc_welch; "
    "padding_value (optional, images only, default 0): the value of result pixels outside the input; error_value "
    "(optional, default 0): the value of result pixels the registration cannot map, for segmentations a label value; "
    "super_sampling (optional): a factor or [x, y, z] factors for the reference grid, 2 doubles the resolution, 0.5 "
    "halves it; name (optional, default mapped_<input>_by_<registration>, without registration resampled_<input>)}. "
    "Options the mapping does not use are refused with validation_errors: interpolator, padding_value, error_value "
    "and super_sampling when refining a geometry or mapping a point set, interpolator and padding_value when mapping a "
    "segmentation; reference is ignored where no grid is needed. Resampling images and segmentations reads the "
    "registration's inverse direction, point sets and refinement read the direct one; a lazy direction answers 409 "
    "KERNEL_NOT_AVAILABLE, whose details.precompute names the endpoint that generates it, a missing one the same with "
    "details.precompute null. All time steps of the input "
    "are mapped. On success the job's result is {node: {uid, name, data_type}, input: NodeRef, registration: NodeRef, "
    "null for the identity, reference: {uid, name, data_type}, null where no grid was used, interpolator: its name, "
    "null where none applies, refined_geometry}. The mapped node is added without parent and related to input and, "
    "unless the identity was used, to the registration. " + nodeRefDescription + " Errors: 400 INVALID_REQUEST "
    "(malformed body; refine_geometry without registration; a mapping onto a grid without registration and reference; "
    "with validation_errors [{field, message}] for the options); 404 NODE_NOT_FOUND, NO_DATA; 409 KERNEL_NOT_AVAILABLE, RELATION_UNRESOLVED "
    "(the default reference is not loaded, ambiguous or not recorded: name it; details is its NodeRef); 422 "
    "NOT_A_REGISTRATION, UNSUPPORTED_DATA (details.reason unsupported_type, wrong_dimension for data or registrations "
    "that are not 3D, not_matrix for refining with a deformation field); 503 DATASTORAGE_NOT_AVAILABLE. A failing "
    "mapping ends the job as failed, with its message.";
  mapData.Handler = [server, state](const RestRequest& request) {
    const auto& path = request.Path;

    // A malformed wait is refused before any work starts; Respond() reads it again.
    RestJob::GetWait(request);
    const auto storage = GetDataStorage(*server, path);
    const auto mappingRequest = GetMappingRequest(*server, request.GetJsonBody(), path);

    auto run = std::make_shared<MappingRun>();
    run->m_Server = server;
    run->m_State = state;
    run->m_Storage = storage;

    return RestJob::Respond(request, mitk::CallInGuiThread(*server, [&]() { return PrepareMapping(mappingRequest, run, path); }));
  };
  routes.push_back(mapData);

  RestRoute getRelations;
  getRelations.Method = "GET";
  getRelations.Path = RelationsPath + "/:uid";
  getRelations.Summary = "List how data is related through registrations: as moving or target data, as mapped data or its input";
  getRelations.Description =
    "Path parameter: the uid of any node. Lists the relations of the node through registrations, in both directions: "
    "a registration relates to its moving and target data, mapped data to its input and to the registration it was "
    "mapped with. Returns {data: {node: {uid, name, data_type}, relations: [{rule, role, other_role, other}]}}. rule: "
    "registration moving data, registration target data, mapping input or mapping registration; role: the node's "
    "role, registration, moving data, target data, mapped data or mapping input; other_role: the role of other, the "
    "related node. For a registration, the relations with other_role mapped data are the data mapped with it, which "
    "a PATCH of its transform puts out of date. Where the node is the registration or the mapped data, other is a "
    "NodeRef, which says when the related data is not loaded or was removed. Where another node relates to this one, "
    "other is {uid, name, data_type, relation}; it is listed if its relation resolves to this node, and also if its "
    "relation matches this node among others, which ambiguous: true on the entry then says (the relations of the "
    "other node name the candidates). " + nodeRefDescription + " Order: by rule as listed above, per rule the node's "
    "own relation first, then those of other nodes in no particular order. Errors: 404 NODE_NOT_FOUND; 503 "
    "DATASTORAGE_NOT_AVAILABLE.";
  getRelations.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto node = mitk::FindRestNode(*server, request.PathParams.at("uid"), path);

    const auto data = mitk::CallInGuiThread(*server, [&]() {
      return nlohmann::json{ { "node", DescribeNode(node.get(), *server) }, { "relations", DescribeRelations(node.get(), *storage, *server) } };
    });

    return RestResponse::FromData(data);
  };
  routes.push_back(getRelations);

  const std::string evaluationDescription =
    "Evaluation: {uid, name, registration, moving, target: {uid, name, data_type} of what it shows, registration null "
    "for the identity; style; blend_factor; checker_count; wipe_style; wipe_position: [x, y, z] in world mm; "
    "target_contour; helper}.";

  const std::string evaluationSettingsDescription =
    "style: blend, color_blend, checkerboard, wipe, difference or contour; blend_factor: 0-100, the share of the moving "
    "image in blend; checker_count: at least 1, checkers per side in checkerboard; wipe_style: cross, horizontal or "
    "vertical; wipe_position: [x, y, z] in world mm where wipe splits the view; unlike in the MatchPoint Registration "
    "Evaluator view it does not follow the crosshair; target_contour: whether contour outlines the target image too";

  RestRoute createEvaluation;
  createEvaluation.Method = "POST";
  createEvaluation.Path = EvaluationsPath;
  createEvaluation.Summary = "Show moving data mapped by a registration over the target data as blend, checkerboard, wipe, "
    "difference or contour, as the MatchPoint Registration Evaluator view does";
  createEvaluation.Description =
    "Synchronous. Body: {registration (optional): uid of a registration, without it the identity, comparing the data as "
    "they are; moving, target: uids of images, with registration defaulting to its moving and target data; the "
    "settings, all optional: " + evaluationSettingsDescription + "; defaults: style blend, blend_factor 50, "
    "checker_count 3, wipe_style cross, wipe_position the selected position (the center of the target image without "
    "render window), target_contour true; helper (optional, default false): true hides the node in the Data Manager, "
    "as the view's own evaluation is hidden; name (optional, default \"Evaluation of <registration>\", for the "
    "identity \"Evaluation of <moving> on <target>\")}. The new node shows the moving image mapped onto the target "
    "image in the 2D render windows; it is added without parent, and the render windows keep their geometry (the "
    "rendering endpoints re-initialize them). Mapping moving onto target reads the registration's inverse direction: "
    "a lazy one answers 409 KERNEL_NOT_AVAILABLE, whose details.precompute names the endpoint that generates it, a "
    "missing one the same with details.precompute null. A registration of point sets can be evaluated with moving and "
    "target images named explicitly. The "
    "evaluation shows changes of the registration, like a PATCH of its transform, at once. It stays until its node is "
    "removed with DELETE /api/v1/datastorage/nodes/{uid}; removing its registration, moving or target data removes it "
    "too. Returns 201 with {data: evaluation, meta: {location}}. " + evaluationDescription + " Errors: 400 "
    "INVALID_REQUEST (malformed body; moving or target missing without registration; with validation_errors [{field, "
    "message}] for invalid settings); 404 NODE_NOT_FOUND, NO_DATA; 409 KERNEL_NOT_AVAILABLE, RELATION_UNRESOLVED (the "
    "registration's moving or target data is not loaded, ambiguous or not recorded: name it; details is its NodeRef); "
    "422 NOT_A_REGISTRATION, UNSUPPORTED_DATA (details.reason unsupported_type for data that is no image, "
    "wrong_dimension for a registration that is not 3D or a moving image it cannot map, like a 2D image); 503 "
    "DATASTORAGE_NOT_AVAILABLE.";
  createEvaluation.Handler = [server, evaluationCleanup](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto evaluationRequest = GetEvaluationRequest(*server, request.GetJsonBody(), path);

    const auto selectedPosition = evaluationRequest.m_Settings.m_WipePosition.has_value()
      ? std::optional<mitk::Point3D>()
      : GetSelectedPosition(*server);

    const auto evaluation = mitk::CallInGuiThread(*server, [&]() {
      return CreateEvaluation(evaluationRequest, selectedPosition, *server, *storage, *evaluationCleanup, path);
    });

    const auto location = "/api/v1" + EvaluationsPath + "/" + evaluation.at("uid").get<std::string>();
    return RestResponse::FromDataWithMeta(evaluation, { { "location", location } }, 201);
  };
  routes.push_back(createEvaluation);

  RestRoute listEvaluations;
  listEvaluations.Method = "GET";
  listEvaluations.Path = EvaluationsPath;
  listEvaluations.Summary = "List the evaluations";
  listEvaluations.Description =
    "All evaluation nodes, also those the MatchPoint Registration Evaluator view made. Query parameters, all optional: "
    "registration: a node uid, to list only evaluations of that registration; limit (default 50, at most 1000) and "
    "offset. Returns {data: [evaluation], meta: {total_count, returned_count, limit, offset, links: {prev, next}, only "
    "where there is such a page}}. " +
    evaluationDescription + " Errors: 400 INVALID_REQUEST; 404 NODE_NOT_FOUND for an unknown filter node; 503 "
    "DATASTORAGE_NOT_AVAILABLE.";
  listEvaluations.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto registrationUid = GetText(request, "registration");
    const auto registrationNode = registrationUid.has_value() ? mitk::FindRestNode(*server, *registrationUid, path) : mitk::DataNodeHandle();
    const auto page = mitk::RestPage::FromRequest(request);

    std::size_t totalCount = 0;
    const auto data = mitk::CallInGuiThread(*server, [&]() {
      auto pageData = nlohmann::json::array();
      const auto nodes = storage->GetSubset(mitk::TNodePredicateDataType<mitk::RegEvaluationObject>::New());

      for (const auto& node : *nodes)
      {
        const auto* evaluation = dynamic_cast<const mitk::RegEvaluationObject*>(node->GetData());

        if (nullptr != registrationNode &&
            (nullptr == registrationNode->GetData() || registrationNode->GetData() != evaluation->GetRegistration()))
        {
          continue;
        }

        if (totalCount >= page.Offset && pageData.size() < page.Limit)
          pageData.push_back(DescribeEvaluation(node, *evaluation, *storage, *server));

        ++totalCount;
      }

      return pageData;
    });

    return RestResponse::FromDataWithMeta(data, page.MakeMeta(request, totalCount));
  };
  routes.push_back(listEvaluations);

  RestRoute getEvaluation;
  getEvaluation.Method = "GET";
  getEvaluation.Path = EvaluationsPath + "/:uid";
  getEvaluation.Summary = "Get an evaluation";
  getEvaluation.Description =
    "Path parameter: the uid of an evaluation node. Returns {data: evaluation}. " + evaluationDescription + " Errors: "
    "404 NODE_NOT_FOUND, EVALUATION_NOT_FOUND (the node holds no evaluation); 503 DATASTORAGE_NOT_AVAILABLE.";
  getEvaluation.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto& uid = request.PathParams.at("uid");
    const auto node = mitk::FindRestNode(*server, uid, path);

    const auto data = mitk::CallInGuiThread(*server, [&]() {
      return DescribeEvaluation(node.get(), *GetEvaluation(node.get(), uid, path), *storage, *server);
    });

    return RestResponse::FromData(data);
  };
  routes.push_back(getEvaluation);

  RestRoute patchEvaluation;
  patchEvaluation.Method = "PATCH";
  patchEvaluation.Path = EvaluationsPath + "/:uid";
  patchEvaluation.Summary = "Change the style of an evaluation";
  patchEvaluation.Description =
    "Path parameter: the uid of an evaluation node. Body, all optional: {" + evaluationSettingsDescription + "; name}. "
    "What an evaluation shows cannot change: registration, moving, target and helper are refused; create a new "
    "evaluation instead. Returns {data: evaluation}. " + evaluationDescription + " Errors: 400 INVALID_REQUEST "
    "(malformed body; with validation_errors [{field, message}] for invalid values); 404 NODE_NOT_FOUND, "
    "EVALUATION_NOT_FOUND (the node holds no evaluation); 503 DATASTORAGE_NOT_AVAILABLE.";
  patchEvaluation.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto& uid = request.PathParams.at("uid");
    const auto body = request.GetJsonBody();

    if (!body.is_object())
      throw RestException(ErrorResponse::InvalidRequest("The body must be a JSON object.", path));

    const auto name = GetName(body, path);
    auto errors = nlohmann::json::array();
    const auto settings = GetEvaluationSettingsRequest(body, errors);

    for (const auto* key : { "registration", "moving", "target", "helper" })
    {
      if (body.contains(key))
        AddValidationError(errors, key, "Cannot be changed; create a new evaluation instead.");
    }

    if (!errors.empty())
      ThrowValidationErrors(errors, path);

    const auto node = mitk::FindRestNode(*server, uid, path);

    const auto data = mitk::CallInGuiThread(*server, [&]() {
      const auto* evaluation = GetEvaluation(node.get(), uid, path);

      ApplyEvaluationSettings(*node, settings);

      if (name.has_value())
        node->SetName(*name);

      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      return DescribeEvaluation(node.get(), *evaluation, *storage, *server);
    });

    return RestResponse::FromData(data);
  };
  routes.push_back(patchEvaluation);

  const std::string visualizationDescription =
    "Visualization: {initialized: whether the registration has all visualization settings, each with its expected "
    "type (a PATCH or the MatchPoint Registration Visualizer view completes them); visible: the node's visibility; "
    "style: grid or glyph, null if the stored settings enable neither (a PATCH must then give it); direction: direct, the moving to target mapping, drawn over the moving data, or inverse, the target to "
    "moving mapping, drawn over the target data; grid_frequency: every how many grid cells a line is drawn; "
    "show_start_grid, start_grid_color: the undeformed grid; color_style: uniform, in uniform_color, or magnitude, "
    "coloured by the displacement in mm through magnitude_colors, four bands [{magnitude_mm, color}] from 0 mm on; "
    "interpolate_colors: whether colours blend between the bands; fov: {origin_mm, size_mm, spacing_mm}, the region "
    "drawn, along the world axes, with a grid point or glyph every spacing_mm}. Colours are \"#rrggbb\". Before "
    "initialized, all but initialized and visible are null.";

  RestRoute getVisualization;
  getVisualization.Method = "GET";
  getVisualization.Path = RegistrationsPath + "/:uid/visualization";
  getVisualization.Summary = "Get how a registration is drawn as deformation grid or glyphs";
  getVisualization.Description =
    "Path parameter: the uid of a registration node. Has no side effects. Returns {data: visualization}. " +
    visualizationDescription + " Errors: 404 NODE_NOT_FOUND, REGISTRATION_NOT_FOUND (the node holds no "
    "registration).";
  getVisualization.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto& uid = request.PathParams.at("uid");
    const auto node = mitk::FindRestNode(*server, uid, path);

    const auto data = mitk::CallInGuiThread(*server, [&]() {
      GetRegistration(node.get(), uid, path);
      return DescribeVisualization(node.get());
    });

    return RestResponse::FromData(data);
  };
  routes.push_back(getVisualization);

  RestRoute patchVisualization;
  patchVisualization.Method = "PATCH";
  patchVisualization.Path = RegistrationsPath + "/:uid/visualization";
  patchVisualization.Summary = "Draw a registration as deformation grid or glyphs, as the MatchPoint Registration Visualizer view does";
  patchVisualization.Description =
    "Path parameter: the uid of a registration node. Body, all optional: {visible, style, direction, grid_frequency "
    "(at least 1), show_start_grid, start_grid_color, color_style, uniform_color, magnitude_colors (all four bands, "
    "the first at magnitude_mm 0, the others strictly ascending), interpolate_colors, fov: {reference: uid of data "
    "with a geometry, which gives origin, size and spacing, the spacing coarsened to at most 20 grid cells per axis} "
    "or {origin_mm, size_mm, spacing_mm}}. The first PATCH initializes the settings with the defaults of the view: "
    "grid, inverse, grid_frequency 3, magnitude colours with bands at 0, 1, 5 and 15 mm, and fov from the moving data "
    "for direct, the target data for inverse, unless the PATCH gives fov; later PATCHes keep fov, also when direction "
    "changes. A registration with only some settings, or some of another type as older scenes can have them, keeps "
    "the readable ones and gets the defaults for the others; it keeps a stored fov only as a whole, when origin, size "
    "and spacing are all readable, and otherwise gets fov as on the first PATCH. Magnitude colours make "
    "deformable registrations plausible at a glance. Drawing reads the registration's direct or inverse direction: "
    "while the node is visible after the PATCH, a lazy one answers 409 KERNEL_NOT_AVAILABLE, whose details.precompute "
    "names the endpoint that generates it, a missing one the same with details.precompute null; hiding is always "
    "possible. "
    "A PATCH that only hides, {visible: false}, changes no settings, also before the first initialization. "
    "The drawing follows changes of the registration, like a PATCH of its transform, at once. A 2D window grids its "
    "whole plane at the fov spacing and draws nothing where that gives more than 1000000 grid points. Returns {data: "
    "visualization}. " + visualizationDescription + " Errors: 400 INVALID_REQUEST (malformed body; with "
    "validation_errors [{field, message}] for invalid values, like a degenerate fov or one of more than 1000000 grid "
    "points, ceil(size_mm / spacing_mm) + 1 per axis, as fov.spacing_mm); 404 NODE_NOT_FOUND, NO_DATA, "
    "REGISTRATION_NOT_FOUND (the node holds no registration); 409 KERNEL_NOT_AVAILABLE, RELATION_UNRESOLVED (the data "
    "giving the default fov is not loaded, ambiguous or not recorded: give fov; details is its NodeRef); 422 "
    "UNSUPPORTED_DATA (details.reason wrong_dimension for a registration that is not 3D, unsupported_type for a fov "
    "reference without geometry, like a registration that was never drawn); 503 DATASTORAGE_NOT_AVAILABLE.";
  patchVisualization.Handler = [server](const RestRequest& request) {
    const auto& path = request.Path;
    const auto storage = GetDataStorage(*server, path);
    const auto& uid = request.PathParams.at("uid");
    const auto visualizationRequest = GetVisualizationRequest(request.GetJsonBody(), path);
    const auto node = mitk::FindRestNode(*server, uid, path);
    const auto fovReference = visualizationRequest.m_FieldOfViewReference.has_value()
      ? mitk::FindRestNode(*server, *visualizationRequest.m_FieldOfViewReference, path)
      : mitk::DataNodeHandle();

    const auto data = mitk::CallInGuiThread(*server, [&]() {
      return PatchVisualization(node.get(), uid, visualizationRequest, fovReference.get(), *storage, *server, path);
    });

    return RestResponse::FromData(data);
  };
  routes.push_back(patchVisualization);

  return routes;
}
