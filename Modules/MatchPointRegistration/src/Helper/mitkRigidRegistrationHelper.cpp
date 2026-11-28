/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkRigidRegistrationHelper.h"

#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkProperties.h>
#include <mitkRegistrationKernelHelper.h>
#include <mitkStringProperty.h>

#include <mapPreCachedRegistrationKernel.h>
#include <mapRegistrationCombinator.h>
#include <mapRegistrationKernel.h>
#include <mapRegistrationManipulator.h>

#include <itkAffineTransform.h>
#include <itkEuler3DTransform.h>
#include <itkMatrixOffsetTransformBase.h>

#include <vnl/vnl_det.h>

#include <cmath>
#include <mutex>
#include <numbers>
#include <shared_mutex>

namespace
{
  using ScalarType = ::map::core::continuous::ScalarType;
  using EulerTransformType = itk::Euler3DTransform<ScalarType>;
  using AffineTransformType = itk::AffineTransform<ScalarType, 3>;
  using MatrixOffsetTransformType = itk::MatrixOffsetTransformBase<ScalarType, 3, 3>;
  using KernelType = ::map::core::RegistrationKernel<3, 3>;
  using RegistrationType = mitk::RigidRegistrationHelper::RegistrationType;
  using MatrixType = mitk::RigidRegistrationHelper::MatrixType;

  constexpr double DegToRad = std::numbers::pi / 180.0;
  constexpr double RadToDeg = 180.0 / std::numbers::pi;

  EulerTransformType::Pointer CreateEulerTransform(const mitk::RigidTransformParameters& parameters)
  {
    EulerTransformType::InputPointType center;
    EulerTransformType::OutputVectorType translation;

    for (unsigned int i = 0; i < 3; ++i)
    {
      center[i] = parameters.m_Center[i];
      translation[i] = parameters.m_Translation[i];
    }

    auto transform = EulerTransformType::New();
    transform->SetCenter(center);
    transform->SetRotation(parameters.m_RotationDeg[0] * DegToRad,
                           parameters.m_RotationDeg[1] * DegToRad,
                           parameters.m_RotationDeg[2] * DegToRad);
    transform->SetTranslation(translation);
    return transform;
  }

  ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer CreateKernel(MatrixOffsetTransformType* transform)
  {
    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);
    return kernel;
  }

  template <typename TMatrix, typename TVector>
  bool IsFinite(const TMatrix& matrix, const TVector& offset)
  {
    for (unsigned int row = 0; row < 3; ++row)
    {
      if (!std::isfinite(offset[row]))
        return false;

      for (unsigned int column = 0; column < 3; ++column)
      {
        if (!std::isfinite(matrix[row][column]))
          return false;
      }
    }

    return true;
  }

  bool IsFinite(const MatrixOffsetTransformType& transform)
  {
    return IsFinite(transform.GetMatrix(), transform.GetOffset());
  }

  /** A kernel that is no matrix and offset, like one of a field, is not generated for the check and counts as finite. */
  bool IsFinite(const mitk::RigidRegistrationHelper::KernelBaseType& kernel)
  {
    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(kernel);
    return !decomposition.has_value() || IsFinite(decomposition->m_Matrix, decomposition->m_Offset);
  }

  struct KernelPair
  {
    mitk::MAPRegistrationWrapper::Kernel3DType::Pointer m_Direct;
    mitk::MAPRegistrationWrapper::Kernel3DType::Pointer m_Inverse;
  };

  /**
   * Concrete kernels of the transform and of its inverse; throws if the transform cannot be
   * inverted or it or its inverse is not finite.
   */
  template <typename TTransform>
  KernelPair CreateKernels(TTransform* directTransform)
  {
    auto inverseTransform = TTransform::New();

    if (!directTransform->GetInverse(inverseTransform))
      mitkThrowException(mitk::SingularTransformException) << "The transform cannot be inverted: its matrix is singular.";

    // A matrix with a determinant close to 0 inverts, but its inverse can exceed the range of double.
    if (!IsFinite(*directTransform) || !IsFinite(*inverseTransform))
    {
      mitkThrowException(mitk::NonFiniteTransformException)
        << "The transform or its inverse has a value that is not finite.";
    }

    return { CreateKernel(directTransform).GetPointer(), CreateKernel(inverseTransform).GetPointer() };
  }

  void SetKernels(RegistrationType& registration, const KernelPair& kernels)
  {
    ::map::core::RegistrationManipulator<RegistrationType> manipulator(&registration);
    manipulator.setDirectMapping(kernels.m_Direct);
    manipulator.setInverseMapping(kernels.m_Inverse);
  }

  KernelPair CreateMatrixKernels(const MatrixType& matrix, const mitk::Vector3D& offset, const mitk::Point3D& center)
  {
    MatrixOffsetTransformType::InputPointType transformCenter;
    MatrixOffsetTransformType::OutputVectorType transformOffset;

    for (unsigned int i = 0; i < 3; ++i)
    {
      transformCenter[i] = center[i];
      transformOffset[i] = offset[i];
    }

    if (mitk::RigidRegistrationHelper::IsRigid(matrix))
    {
      // itk::Euler3DTransform keeps the rotation of the Euler angles it derives from the matrix, not
      // the matrix, which may be a rotation only within the tolerance. So writing back the angles
      // the kernel reports reproduces it exactly.
      auto euler = EulerTransformType::New();
      euler->SetCenter(transformCenter);
      euler->SetMatrix(matrix, mitk::RigidRegistrationHelper::RigidityTolerance);
      euler->SetOffset(transformOffset);
      return CreateKernels(euler.GetPointer());
    }

    auto affine = AffineTransformType::New();
    affine->SetCenter(transformCenter);
    affine->SetMatrix(matrix);
    affine->SetOffset(transformOffset);
    return CreateKernels(affine.GetPointer());
  }

  RegistrationType::Pointer CombineWithBase(RegistrationType::Pointer registration, const RegistrationType& baseRegistration)
  {
    using CombinatorType = ::map::core::RegistrationCombinator<RegistrationType, RegistrationType>;
    auto combinator = CombinatorType::New();
    auto combined = combinator->process(baseRegistration, *registration);

    // Base and transform are finite each, but their product can exceed the range of double.
    if (!IsFinite(combined->getDirectMapping()) || !IsFinite(combined->getInverseMapping()))
    {
      mitkThrowException(mitk::NonFiniteTransformException)
        << "Combined with the base, the transform or its inverse has a value that is not finite.";
    }

    return combined;
  }

  /**
   * The point of moving space that the base's direct kernel maps onto the given point, or nothing
   * if that kernel is no matrix and offset. Never generates a lazy kernel.
   */
  std::optional<mitk::Point3D> MapBackThroughBase(const mitk::Point3D& point, const RegistrationType& baseRegistration)
  {
    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(baseRegistration.getDirectMapping());

    if (!decomposition.has_value())
      return std::nullopt;

    AffineTransformType::OutputVectorType offset;

    for (unsigned int i = 0; i < 3; ++i)
      offset[i] = decomposition->m_Offset[i];

    auto transform = AffineTransformType::New();
    transform->SetMatrix(decomposition->m_Matrix);
    transform->SetOffset(offset);

    auto inverse = AffineTransformType::New();

    if (!transform->GetInverse(inverse))
    {
      mitkThrowException(mitk::SingularTransformException)
        << "The direct matrix of the base cannot be inverted, so no point of moving space maps onto the center of rotation.";
    }

    AffineTransformType::InputPointType input;

    for (unsigned int i = 0; i < 3; ++i)
      input[i] = point[i];

    const auto output = inverse->TransformPoint(input);
    mitk::Point3D result;

    for (unsigned int i = 0; i < 3; ++i)
      result[i] = output[i];

    return result;
  }

  /**
   * Gives the direct kernel of a registration, where it is a matrix and an offset, the center it
   * reports; the mapping stays. Needed after CombineWithBase(): MatchPoint leaves the combination
   * with the center of the transform's own kernel, which lies in the base's target space, while
   * the combination's center is read in moving space.
   */
  void SetDirectCenter(RegistrationType& registration, const mitk::Point3D& center)
  {
    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(registration.getDirectMapping());

    if (!decomposition.has_value())
      return;

    AffineTransformType::InputPointType transformCenter;
    AffineTransformType::OutputVectorType offset;

    for (unsigned int i = 0; i < 3; ++i)
    {
      transformCenter[i] = center[i];
      offset[i] = decomposition->m_Offset[i];
    }

    auto transform = AffineTransformType::New();
    transform->SetCenter(transformCenter);
    transform->SetMatrix(decomposition->m_Matrix);
    transform->SetOffset(offset);

    ::map::core::RegistrationManipulator<RegistrationType> manipulator(&registration);
    manipulator.setDirectMapping(CreateKernel(transform.GetPointer()).GetPointer());
  }

  void ReplaceKernels(mitk::MAPRegistrationWrapper& wrapper, const KernelPair& kernels, const std::string& algorithmUID)
  {
    wrapper.ReplaceKernels(kernels.m_Direct, kernels.m_Inverse, algorithmUID);

    // Parameters of the algorithm that made the kernels before; they no longer describe them.
    mitk::MAPAlgorithmParameterHelper::SetStoredParameterValues(wrapper, {});
  }
}

bool mitk::RigidRegistrationHelper::IsRigid(const MatrixType& matrix)
{
  // M M^T, as itk::Rigid3DTransform checks orthogonality, so that a matrix rigid here is accepted there.
  const auto product = matrix.GetVnlMatrix() * matrix.GetVnlMatrix().transpose();

  for (unsigned int row = 0; row < 3; ++row)
  {
    for (unsigned int column = 0; column < 3; ++column)
    {
      const double expected = row == column ? 1.0 : 0.0;

      if (std::abs(product(row, column) - expected) > RigidityTolerance)
        return false;
    }
  }

  return std::abs(vnl_det(matrix.GetVnlMatrix()) - 1.0) <= RigidityTolerance;
}

mitk::RigidRegistrationHelper::RegistrationType::Pointer mitk::RigidRegistrationHelper::GenerateRigidRegistration(
  const RigidTransformParameters& parameters,
  const Vector3D& startOffset,
  RigidTransformCenterSpace centerSpace,
  const RegistrationType* baseRegistration)
{
  auto movingSpaceParameters = parameters;

  for (unsigned int i = 0; i < 3; ++i)
  {
    if (RigidTransformCenterSpace::Target == centerSpace)
      movingSpaceParameters.m_Center[i] -= startOffset[i];

    movingSpaceParameters.m_Translation[i] += startOffset[i];
  }

  auto registration = RegistrationType::New();
  SetKernels(*registration, CreateKernels(CreateEulerTransform(movingSpaceParameters).GetPointer()));

  if (nullptr == baseRegistration)
    return registration;

  auto combined = CombineWithBase(registration, *baseRegistration);

  if (const auto center = MapBackThroughBase(movingSpaceParameters.m_Center, *baseRegistration); center.has_value())
    SetDirectCenter(*combined, *center);

  return combined;
}

std::optional<mitk::Point3D> mitk::RigidRegistrationHelper::MapThroughBase(const Point3D& point,
                                                                         const RegistrationType& baseRegistration)
{
  const auto& kernel = baseRegistration.getDirectMapping();

  // Mapping with a lazy kernel would generate it, which can take minutes for a field.
  if (MAPRegistrationWrapper::KernelStatus::Available != RegistrationKernelHelper::GetKernelStatus(kernel))
    return std::nullopt;

  KernelBaseType::InputPointType input;
  KernelBaseType::OutputPointType output;

  for (unsigned int i = 0; i < 3; ++i)
    input[i] = point[i];

  if (!kernel.mapPoint(input, output))
    return std::nullopt;

  Point3D result;

  for (unsigned int i = 0; i < 3; ++i)
    result[i] = output[i];

  return result;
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

  if (const auto* matrixOffsetTransform = dynamic_cast<const MatrixOffsetTransformType*>(modelKernel->getTransformModel());
      nullptr != matrixOffsetTransform)
  {
    const auto transformCenter = matrixOffsetTransform->GetCenter();

    for (unsigned int i = 0; i < 3; ++i)
      result.m_Center[i] = transformCenter[i];
  }

  if (!IsRigid(matrix))
    return result;

  const auto& center = result.m_Center;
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

mitk::RigidTransformParameters mitk::RigidRegistrationHelper::ChangeRigidTransform(
  const RigidTransformParameters& current, const RigidTransformChange& change)
{
  if (change.m_Center.has_value() && RigidTransformCenterSpace::Target == change.m_CenterSpace &&
      change.m_Translation.has_value())
  {
    mitkThrow() << "A center in target space cannot come with a translation: the current transform, whose "
                   "translation the change replaces, moves it into moving space.";
  }

  auto result = current;

  if (change.m_Center.has_value())
  {
    auto transform = CreateEulerTransform(current);
    EulerTransformType::InputPointType center;

    for (unsigned int i = 0; i < 3; ++i)
      center[i] = (*change.m_Center)[i];

    if (RigidTransformCenterSpace::Target == change.m_CenterSpace)
    {
      auto inverse = EulerTransformType::New();
      transform->GetInverse(inverse);
      center = inverse->TransformPoint(center);
    }

    const auto offset = transform->GetOffset();
    transform->SetCenter(center);
    transform->SetOffset(offset);

    const auto translation = transform->GetTranslation();

    for (unsigned int i = 0; i < 3; ++i)
    {
      result.m_Center[i] = center[i];
      result.m_Translation[i] = translation[i];
    }
  }

  if (change.m_RotationDeg.has_value())
    result.m_RotationDeg = *change.m_RotationDeg;

  if (change.m_Translation.has_value())
    result.m_Translation = *change.m_Translation;

  return result;
}

mitk::RigidRegistrationHelper::RegistrationType::Pointer mitk::RigidRegistrationHelper::GenerateMatrixRegistration(
  const MatrixType& matrix,
  const Vector3D& offset,
  const Point3D& center,
  const RegistrationType* baseRegistration)
{
  auto registration = RegistrationType::New();
  SetKernels(*registration, CreateMatrixKernels(matrix, offset, center));

  if (nullptr == baseRegistration)
    return registration;

  auto combined = CombineWithBase(registration, *baseRegistration);
  SetDirectCenter(*combined, center);
  return combined;
}

std::optional<mitk::MatrixKernelDecomposition> mitk::RigidRegistrationHelper::GetReplaceableTransform(
  const RegistrationType& registration)
{
  auto direct = DecomposeMatrixKernel(registration.getDirectMapping());

  if (!direct.has_value())
    return std::nullopt;

  const auto& inverse = registration.getInverseMapping();

  if (MAPRegistrationWrapper::KernelStatus::Available == RegistrationKernelHelper::GetKernelStatus(inverse) &&
      !DecomposeMatrixKernel(inverse).has_value())
  {
    return std::nullopt;
  }

  return direct;
}

void mitk::RigidRegistrationHelper::ReplaceTransform(MAPRegistrationWrapper& registration,
                                                     const RigidTransformParameters& parameters,
                                                     const std::string& algorithmUID)
{
  ReplaceKernels(registration, CreateKernels(CreateEulerTransform(parameters).GetPointer()), algorithmUID);
}

void mitk::RigidRegistrationHelper::ReplaceTransform(MAPRegistrationWrapper& registration,
                                                     const MatrixType& matrix,
                                                     const Vector3D& offset,
                                                     const Point3D& center,
                                                     const std::string& algorithmUID)
{
  ReplaceKernels(registration, CreateMatrixKernels(matrix, offset, center), algorithmUID);
}
