/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/


#ifndef mitkResultNodeGenerationHelper_h
#define mitkResultNodeGenerationHelper_h

#include <mitkDataNode.h>
#include <mitkExceptionMacro.h>
#include <mitkImageMappingHelper.h>
#include <mitkMAPRegistrationWrapper.h>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
    /**
     * \brief Thrown by generateRegEvaluationNode() for a registration that is not 3D, or for a
     *        moving or target image whose time steps do not have the dimension of the
     *        registration's moving or target space (see MITKRegistrationHelper::GetTimeStepDimension()).
     */
    class MITKMATCHPOINTREGISTRATION_EXPORT RegEvaluationDimensionException : public Exception
    {
    public:
      mitkExceptionClassMacro(RegEvaluationDimensionException, Exception);
    };

    /**
     * \brief Generate a result data node for a registration wrapper and connect it to its
     *        moving and target data by the registration relation rules.
     *
     * Also writes the deprecated legacy relation properties, from the destinations' data.UID
     * where they have one, and sets the registration's AlgorithmUID tag to algorithmUID if the
     * registration has none.
     *
     * \param[in] nodeName Name of the result node.
     * \param[in] resultReg The registration (must not be nullptr).
     * \param[in] algorithmUID UID string of the algorithm that computed the registration.
     * \param[in] movingData The data used as moving input (must not be nullptr).
     * \param[in] targetData The data used as target input (must not be nullptr).
     * \return Pointer to a data node with all properties properly set.
     * \throw mitk::Exception if a pointer is nullptr or the data are no candidates of the rules.
     * \sa RegistrationMovingDataRelationRule, RegistrationTargetDataRelationRule
     */
    MITKMATCHPOINTREGISTRATION_EXPORT mitk::DataNode::Pointer generateRegistrationResultNode(const std::string& nodeName,
      mitk::MAPRegistrationWrapper::Pointer resultReg, const std::string& algorithmUID,
      const mitk::IPropertyProvider* movingData, const mitk::IPropertyProvider* targetData);

    /**
     * \brief Generate a result data node for mapped data and connect it to its input and
     *        registration by the mapping relation rules.
     *
     * First removes what mapped data made by cloning the input inherited from it: the relations
     * of all rules (ID layer and Source Image Sequence), the legacy relation properties and
     * data.UID; a fresh data.UID is set. The DICOM identity of a clone stays. Also writes the
     * deprecated legacy relation properties.
     *
     * Prop_MappingInterpolator gets the name of the interpolator as
     * DataMappingHelper::InterpolatorToName() gives it if the data is a resampled image, "none"
     * otherwise: no selectable interpolator was used for a refined geometry, a point set, or a
     * segmentation, which is always resampled nearest neighbor.
     *
     * \param[in] nodeName Name of the result node.
     * \param[in] mappedData Pointer to the mapped data (must not be nullptr).
     * \param[in] registration The registration used, or nullptr for an identity mapping, which
     *            makes no registration relation.
     * \param[in] inputData The data used as input for the mapping (must not be nullptr).
     * \param[in] refinedGeometry True if the geometry was refined rather than fully mapped.
     * \param[in] interpolator The interpolator the mapping used; stored only for resampled images.
     * \return Pointer to a data node with all properties properly set.
     * \throw mitk::Exception if a pointer is nullptr, the data are no candidates of the rules, or
     *        a resampled image names ImageMappingInterpolator::UserDefined, which has no name.
     * \sa MappingInputRelationRule, MappingRegistrationRelationRule
     */
    MITKMATCHPOINTREGISTRATION_EXPORT mitk::DataNode::Pointer generateMappedResultNode(const std::string& nodeName,
      mitk::BaseData::Pointer mappedData, const mitk::MAPRegistrationWrapper* registration,
      const mitk::IPropertyProvider* inputData, const bool refinedGeometry,
      ImageMappingInterpolator::Type interpolator);

    /**
     * \brief Generate a data node holding a registration evaluation of moving onto target data,
     *        with the default properties of mitk::RegEvaluationMapper2D.
     *
     * The node is not marked as helper object; callers that want it hidden set "helper object"
     * themselves.
     *
     * \param[in] nodeName Name of the evaluation node.
     * \param[in] registration The registration to evaluate, or nullptr to compare the data without
     *            registration (an identity registration).
     * \param[in] movingNode The node of the moving image.
     * \param[in] targetNode The node of the target image.
     * \return Pointer to a data node holding a mitk::RegEvaluationObject.
     * \throw mitk::Exception if movingNode or targetNode is nullptr or holds no image.
     * \throw RegEvaluationDimensionException if the registration is not 3D, or if the time steps of
     *        the moving or the target image do not have the dimension of the registration's moving
     *        or target space (see MITKRegistrationHelper::GetTimeStepDimension()), e.g. a plain
     *        2D image. Images with time steps, also a single one, and 3D images with a single slice
     *        are accepted.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT mitk::DataNode::Pointer generateRegEvaluationNode(const std::string& nodeName,
      mitk::MAPRegistrationWrapper* registration, const mitk::DataNode* movingNode, const mitk::DataNode* targetNode);

}

#endif
