/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkRigidRegistrationHelper.h"

#include <mapPreCachedRegistrationKernel.h>
#include <mapRegistrationCombinator.h>
#include <mapRegistrationKernel.h>
#include <mapRegistrationManipulator.h>

#include <itkEuler3DTransform.h>
#include <itkMatrixOffsetTransformBase.h>

#include <vnl/vnl_det.h>

#include <cmath>
#include <numbers>

namespace
{
  using EulerTransformType = itk::Euler3DTransform<::map::core::continuous::ScalarType>;
  using MatrixOffsetTransformType = itk::MatrixOffsetTransformBase<::map::core::continuous::ScalarType, 3, 3>;
  using KernelType = ::map::core::RegistrationKernel<3, 3>;
  using MatrixType = mitk::MatrixKernelDecomposition::MatrixType;

  constexpr double DegToRad = std::numbers::pi / 180.0;
  constexpr double RadToDeg = 180.0 / std::numbers::pi;

  bool IsRotation(const MatrixType& matrix)
  {
    const auto product = matrix.GetVnlMatrix().transpose() * matrix.GetVnlMatrix();

    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
      {
        const double expected = row == column ? 1.0 : 0.0;

        if (std::abs(product(row, column) - expected) > mitk::RigidRegistrationHelper::RigidityTolerance)
          return false;
      }
    }

    return std::abs(vnl_det(matrix.GetVnlMatrix()) - 1.0) <= mitk::RigidRegistrationHelper::RigidityTolerance;
  }

  ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer CreateKernel(EulerTransformType* transform)
  {
    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);
    return kernel;
  }
}

mitk::RigidRegistrationHelper::RegistrationType::Pointer mitk::RigidRegistrationHelper::GenerateRigidRegistration(
  const RigidTransformParameters& parameters,
  const Vector3D& startOffset,
  RigidTransformCenterSpace centerSpace,
  const RegistrationType* baseRegistration)
{
  EulerTransformType::InputPointType center;
  EulerTransformType::OutputVectorType translation;

  for (unsigned int i = 0; i < 3; ++i)
  {
    center[i] = RigidTransformCenterSpace::Target == centerSpace ? parameters.m_Center[i] - startOffset[i]
                                                                  : parameters.m_Center[i];
    translation[i] = startOffset[i] + parameters.m_Translation[i];
  }

  auto directTransform = EulerTransformType::New();
  directTransform->SetCenter(center);
  directTransform->SetRotation(parameters.m_RotationDeg[0] * DegToRad,
                               parameters.m_RotationDeg[1] * DegToRad,
                               parameters.m_RotationDeg[2] * DegToRad);
  directTransform->SetTranslation(translation);

  auto inverseTransform = EulerTransformType::New();
  directTransform->GetInverse(inverseTransform);

  auto registration = RegistrationType::New();
  ::map::core::RegistrationManipulator<RegistrationType> manipulator(registration);
  manipulator.setDirectMapping(CreateKernel(directTransform));
  manipulator.setInverseMapping(CreateKernel(inverseTransform));

  if (nullptr != baseRegistration)
  {
    using CombinatorType = ::map::core::RegistrationCombinator<RegistrationType, RegistrationType>;
    auto combinator = CombinatorType::New();
    registration = combinator->process(*baseRegistration, *registration);
  }

  return registration;
}

std::optional<mitk::MatrixKernelDecomposition> mitk::RigidRegistrationHelper::DecomposeMatrixKernel(
  const KernelBaseType& kernel)
{
  const auto* modelKernel = dynamic_cast<const KernelType*>(&kernel);

  // Asking a lazy kernel for its transform model would generate it.
  if (nullptr == modelKernel || !modelKernel->transformExists())
    return std::nullopt;

  KernelType::MatrixType matrix;
  KernelType::OutputVectorType offset;

  if (!modelKernel->getAffineMatrixDecomposition(matrix, offset))
    return std::nullopt;

  MatrixKernelDecomposition result;
  result.m_Matrix = matrix;

  for (unsigned int i = 0; i < 3; ++i)
    result.m_Offset[i] = offset[i];

  if (!IsRotation(matrix))
    return result;

  Point3D center(0.0);

  if (const auto* matrixOffsetTransform = dynamic_cast<const MatrixOffsetTransformType*>(modelKernel->getTransformModel());
      nullptr != matrixOffsetTransform)
  {
    const auto transformCenter = matrixOffsetTransform->GetCenter();

    for (unsigned int i = 0; i < 3; ++i)
      center[i] = transformCenter[i];
  }

  auto euler = EulerTransformType::New();
  euler->SetMatrix(matrix, RigidityTolerance);

  RigidTransformParameters rigid;
  rigid.m_RotationDeg[0] = euler->GetAngleX() * RadToDeg;
  rigid.m_RotationDeg[1] = euler->GetAngleY() * RadToDeg;
  rigid.m_RotationDeg[2] = euler->GetAngleZ() * RadToDeg;
  rigid.m_Center = center;

  for (unsigned int i = 0; i < 3; ++i)
  {
    const double rotatedCenter = matrix[i][0] * center[0] + matrix[i][1] * center[1] + matrix[i][2] * center[2];
    rigid.m_Translation[i] = offset[i] - center[i] + rotatedCenter;
  }

  result.m_Rigid = rigid;
  return result;
}
