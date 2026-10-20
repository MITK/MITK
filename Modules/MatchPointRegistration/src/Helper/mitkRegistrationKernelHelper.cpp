/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkRegistrationKernelHelper.h"

#include <mapFieldDecomposer.h>
#include <mapFieldRepresentationDescriptor.h>
#include <mapNullRegistrationKernel.h>
#include <mapRegistrationKernel.h>

#include <cmath>

namespace
{
  using KernelType = ::map::core::RegistrationKernel<3, 3>;
  using KernelStatus = mitk::MAPRegistrationWrapper::KernelStatus;

  mitk::Geometry3D::Pointer ToGeometry(const ::map::core::FieldRepresentationDescriptor<3>& descriptor)
  {
    const auto origin = descriptor.getOrigin();
    const auto spacing = descriptor.getSpacing();
    const auto direction = descriptor.getDirection();
    const auto size = descriptor.getSize();

    mitk::AffineTransform3D::MatrixType matrix;
    mitk::Vector3D offset;
    mitk::Geometry3D::BoundsArrayType bounds;

    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
        matrix[row][column] = direction[row][column] * spacing[column];

      offset[row] = origin[row];

      // The descriptor's size is the continuous extent, the samples times the spacing.
      bounds[2 * row] = 0.0;
      bounds[2 * row + 1] = std::round(size[row] / spacing[row]);
    }

    auto indexToWorld = mitk::AffineTransform3D::New();
    indexToWorld->SetMatrix(matrix);
    indexToWorld->SetOffset(offset);

    auto geometry = mitk::Geometry3D::New();
    geometry->SetImageGeometry(true);
    geometry->SetIndexToWorldTransform(indexToWorld);
    geometry->SetBounds(bounds);
    return geometry;
  }
}

mitk::MAPRegistrationWrapper::KernelStatus mitk::RegistrationKernelHelper::GetKernelStatus(const KernelBaseType& kernel)
{
  if (nullptr != dynamic_cast<const ::map::core::NullRegistrationKernel<3, 3>*>(&kernel))
    return KernelStatus::Missing;

  // Every lazy MatchPoint kernel is a model kernel whose transform exists only once generated.
  if (const auto* modelKernel = dynamic_cast<const KernelType*>(&kernel); nullptr != modelKernel)
    return modelKernel->transformExists() ? KernelStatus::Available : KernelStatus::Lazy;

  return KernelStatus::Available;
}

mitk::Geometry3D::Pointer mitk::RegistrationKernelHelper::GetLimitedRepresentation(const KernelBaseType& kernel)
{
  const auto representation = kernel.getLargestPossibleRepresentation();

  if (representation.IsNull())
    return nullptr;

  return ToGeometry(*representation);
}

mitk::RegistrationKernelFacts mitk::RegistrationKernelHelper::GetKernelFacts(const KernelBaseType& kernel)
{
  RegistrationKernelFacts facts;
  facts.m_Status = GetKernelStatus(kernel);

  if (KernelStatus::Missing == facts.m_Status)
    return facts;

  facts.m_LimitedTo = GetLimitedRepresentation(kernel);

  if (KernelStatus::Lazy == facts.m_Status)
    return facts;

  facts.m_Decomposition = RigidRegistrationHelper::DecomposeMatrixKernel(kernel);
  facts.m_Model = facts.m_Decomposition.has_value() ? RegistrationKernelModel::Matrix : RegistrationKernelModel::Field;

  const auto* modelKernel = dynamic_cast<const KernelType*>(&kernel);

  if (nullptr == modelKernel)
    return facts;

  facts.m_ModelName = modelKernel->getModelName();

  ::map::core::FieldDecomposer<3, 3>::FieldConstPointer field;

  if (RegistrationKernelModel::Field == *facts.m_Model &&
      ::map::core::FieldDecomposer<3, 3>::decomposeTransform(modelKernel->getTransformModel(), field))
  {
    facts.m_Field = ToGeometry(*::map::core::createFieldRepresentation(*field));
  }

  return facts;
}
