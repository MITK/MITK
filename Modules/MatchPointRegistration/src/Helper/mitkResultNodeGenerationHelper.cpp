/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkResultNodeGenerationHelper.h>

#include <mitkDataMappingHelper.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkProperties.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkImage.h>
#include <mitkRegEvaluationMapper2D.h>
#include <mitkRegEvaluationObject.h>
#include <mitkRegistrationHelper.h>
#include <mitkPropertyNameHelper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkUIDHelper.h>

#include <mapRegistrationManipulator.h>

namespace
{
  const char* const NoInterpolatorName = "none";

  void WriteLegacyRelation(mitk::BaseData* source, const char* legacyKey, const mitk::IPropertyProvider* destination)
  {
    const auto uidProp = destination->GetConstProperty(mitk::Prop_UID);
    if (uidProp.IsNotNull())
    {
      source->SetProperty(legacyKey, mitk::StringProperty::New(uidProp->GetValueAsString()));
    }
  }

  /**
   * Mapped data made by cloning its input (geometry refinement, point set mapping, frame
   * correction) carries the input's properties. Its input's relations do not hold for data in
   * another space, and a shared data.UID would make the legacy layer ambiguous. The Source Image
   * Sequence is the DICOM data layer of every source image relation; left alone, it would keep
   * the input's relations alive on that layer.
   */
  void RemoveInheritedRelations(mitk::BaseData* mappedData)
  {
    const std::string relationsPrefix = mitk::PropertyKeyPathToPropertyName(mitk::PropertyRelationRuleBase::GetRootKeyPath()) + ".";
    const std::string sourceImageSequencePrefix = mitk::GeneratePropertyNameForDICOMTag(0x0008, 0x2112) + ".";

    for (const auto& key : mappedData->GetPropertyKeys())
    {
      if (key.starts_with(relationsPrefix) || key.starts_with(sourceImageSequencePrefix))
        mappedData->RemoveProperty(key);
    }

    for (const auto* legacyKey : { mitk::Prop_RegAlgMovingData, mitk::Prop_RegAlgTargetData, mitk::Prop_MappingInputData, mitk::Prop_RegUID, mitk::Prop_UID })
    {
      mappedData->RemoveProperty(legacyKey);
    }
  }
}

mitk::DataNode::Pointer
  mitk::generateRegistrationResultNode(const std::string& nodeName, mitk::MAPRegistrationWrapper::Pointer resultReg, const std::string& algorithmUID,
    const mitk::IPropertyProvider* movingData, const mitk::IPropertyProvider* targetData)
{
  if (resultReg.IsNull())
  {
    mitkThrow() << "Cannot generate registration result node. Passed registration wrapper points to nullptr.";
  }
  if (nullptr == movingData || nullptr == targetData)
  {
    mitkThrow() << "Cannot generate registration result node. Passed moving or target data points to nullptr.";
  }

  mitk::RegistrationMovingDataRelationRule::New()->Connect(resultReg, movingData);
  mitk::RegistrationTargetDataRelationRule::New()->Connect(resultReg, targetData);

  WriteLegacyRelation(resultReg, mitk::Prop_RegAlgMovingData, movingData);
  WriteLegacyRelation(resultReg, mitk::Prop_RegAlgTargetData, targetData);
  resultReg->SetProperty(mitk::Prop_RegAlgUsed, mitk::StringProperty::New(algorithmUID));
  resultReg->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(resultReg->GetRegistration()->getRegistrationUID()));

  // Registrations not made by an algorithm (manual ones) have no AlgorithmUID tag, and .mapr
  // files keep the algorithm only as tag.
  std::string existingAlgorithmUID;
  if (!resultReg->GetTagValue(::map::tags::AlgorithmUID, existingAlgorithmUID))
  {
    ::map::core::RegistrationBaseManipulator manipulator(resultReg->GetRegistration());
    manipulator.getTagValues()[::map::tags::AlgorithmUID] = algorithmUID;
  }

  mitk::DataNode::Pointer m_spRegNode = mitk::DataNode::New();
  m_spRegNode->SetData(resultReg);
  m_spRegNode->SetName(nodeName);

  return m_spRegNode;
};


mitk::DataNode::Pointer
  mitk::generateMappedResultNode(const std::string& nodeName, mitk::BaseData::Pointer mappedData, const mitk::MAPRegistrationWrapper* registration,
    const mitk::IPropertyProvider* inputData, const bool refinedGeometry, ImageMappingInterpolator::Type interpolator)
{
  if (mappedData.IsNull())
  {
    mitkThrow() << "Cannot generate mapping result node. Passed mapped data points to nullptr.";
  }
  if (nullptr == inputData)
  {
    mitkThrow() << "Cannot generate mapping result node. Passed input data points to nullptr.";
  }

  RemoveInheritedRelations(mappedData);
  mitk::EnsureUID(mappedData);

  mitk::MappingInputRelationRule::New()->Connect(mappedData, inputData);
  WriteLegacyRelation(mappedData, mitk::Prop_MappingInputData, inputData);

  if (nullptr != registration)
  {
    mitk::MappingRegistrationRelationRule::New()->Connect(mappedData, registration);
    mappedData->SetProperty(mitk::Prop_RegUID, mitk::StringProperty::New(registration->GetUID()));
  }

  mitk::DataNode::Pointer mappedDataNode = mitk::DataNode::New();

  mappedDataNode->SetData(mappedData);
  mappedDataNode->SetName(nodeName);
  if (refinedGeometry)
  {
    mappedData->SetProperty(mitk::Prop_MappingInterpolator, mitk::StringProperty::New(NoInterpolatorName));
    mappedData->SetProperty(mitk::Prop_MappingRefinedGeometry, mitk::BoolProperty::New(true));
  }
  else
  {
    mitk::Image* image = dynamic_cast<mitk::Image*>(mappedData.GetPointer());

    if(image)
    {
      mappedData->SetProperty(mitk::Prop_MappingInterpolator,
        mitk::StringProperty::New(mitk::DataMappingHelper::InterpolatorToName(interpolator)));
    }
    else
    {
      mappedData->SetProperty(mitk::Prop_MappingInterpolator, mitk::StringProperty::New(NoInterpolatorName));
      mappedDataNode->SetColor(0.0, 0.0, 1.0);
    }
  }

  return mappedDataNode;
};

mitk::DataNode::Pointer mitk::generateRegEvaluationNode(const std::string& nodeName,
  mitk::MAPRegistrationWrapper* registration, const mitk::DataNode* movingNode, const mitk::DataNode* targetNode)
{
  if (nullptr == movingNode || nullptr == dynamic_cast<const mitk::Image*>(movingNode->GetData()))
    mitkThrow() << "Cannot generate the evaluation node. The moving node holds no image.";

  if (nullptr == targetNode || nullptr == dynamic_cast<const mitk::Image*>(targetNode->GetData()))
    mitkThrow() << "Cannot generate the evaluation node. The target node holds no image.";

  mitk::MAPRegistrationWrapper::Pointer evaluatedRegistration = registration;

  if (evaluatedRegistration.IsNull())
    evaluatedRegistration = mitk::GenerateIdentityRegistration3D();

  // The mapper maps the moving image only while rendering, where the caller cannot handle an
  // exception, so what it cannot show is refused here.
  if (!mitk::MITKRegistrationHelper::is3D(evaluatedRegistration))
  {
    mitkThrowException(mitk::RegEvaluationDimensionException) << "Cannot generate the evaluation node. The registration maps "
      << evaluatedRegistration->GetMovingDimensions() << "D onto " << evaluatedRegistration->GetTargetDimensions()
      << "D data; evaluations show 3D registrations only.";
  }

  const auto movingDimension = mitk::MITKRegistrationHelper::GetTimeStepDimension(*movingNode->GetData());

  if (movingDimension != evaluatedRegistration->GetMovingDimensions())
  {
    mitkThrowException(mitk::RegEvaluationDimensionException) << "Cannot generate the evaluation node. The moving node \""
      << movingNode->GetName() << "\" holds " << movingDimension << "D data; the registration maps "
      << evaluatedRegistration->GetMovingDimensions() << "D data.";
  }

  const auto targetDimension = mitk::MITKRegistrationHelper::GetTimeStepDimension(*targetNode->GetData());

  if (targetDimension != evaluatedRegistration->GetTargetDimensions())
  {
    mitkThrowException(mitk::RegEvaluationDimensionException) << "Cannot generate the evaluation node. The target node \""
      << targetNode->GetName() << "\" holds " << targetDimension << "D data; the registration maps onto "
      << evaluatedRegistration->GetTargetDimensions() << "D data.";
  }

  auto evaluation = mitk::RegEvaluationObject::New();
  evaluation->SetRegistration(evaluatedRegistration);
  evaluation->SetTargetNode(targetNode);
  evaluation->SetMovingNode(movingNode);

  auto node = mitk::DataNode::New();
  node->SetData(evaluation);
  node->SetName(nodeName);
  mitk::RegEvaluationMapper2D::SetDefaultProperties(node);

  return node;
}
