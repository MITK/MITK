/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRigidRegistrationHelper_h
#define mitkRigidRegistrationHelper_h

#include <mitkPoint.h>
#include <mitkVector.h>

#include <mapRegistration.h>
#include <mapRegistrationKernelBase.h>

#include <itkMatrix.h>

#include <optional>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief A rigid transform given by Euler angles, translation and center of rotation.
   *
   * It maps a point p to R (p - c) + c + t, where c is the center, t the translation and R
   * the rotation of the Euler angles in the convention of itk::Euler3DTransform with
   * ComputeZYX off: R = Rz Rx Ry, i.e. rotation around y first, then x, then z.
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT RigidTransformParameters
  {
    /** \brief Rotation angles around the x, y and z axis in degrees. */
    Vector3D m_RotationDeg = Vector3D(0.0);
    /** \brief Translation in mm. */
    Vector3D m_Translation = Vector3D(0.0);
    /** \brief Center of rotation in world coordinates (mm). */
    Point3D m_Center = Point3D(0.0);
  };

  /** \brief In which space the center of a rigid transform is given. */
  enum class RigidTransformCenterSpace
  {
    Moving, /**< \brief The space the transform maps from. */
    Target  /**< \brief The space the transform maps to, before the transform changes. */
  };

  /**
   * \brief A kernel decomposed into matrix and offset, and, if the matrix is a rotation, into
   *        the parameters of a rigid transform.
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT MatrixKernelDecomposition
  {
    using MatrixType = itk::Matrix<double, 3, 3>;

    /** \brief The kernel maps a point p to m_Matrix p + m_Offset. */
    MatrixType m_Matrix;
    /** \brief See m_Matrix. */
    Vector3D m_Offset;
    /**
     * \brief Euler angles, translation and center of the kernel, if the matrix is orthonormal
     *        with determinant +1.
     *
     * The center is the center of the kernel's ITK transform where it has one, else the
     * world origin; the translation follows from it as t = offset - c + R c.
     */
    std::optional<RigidTransformParameters> m_Rigid;
  };

  /**
   * \brief Creates rigid registrations from parameters and decomposes matrix kernels into them.
   */
  namespace RigidRegistrationHelper
  {
    using RegistrationType = ::map::core::Registration<3, 3>;
    using KernelBaseType = ::map::core::RegistrationKernelBase<3, 3>;

    /** \brief Tolerance of the rigidity check of a matrix, element-wise on R^T R - I and on det(R) - 1. */
    constexpr double RigidityTolerance = 1e-6;

    /**
     * \brief Creates a rigid registration.
     *
     * Its direct kernel maps a point p to R (p - c) + c + startOffset + t, with R, c and t from
     * parameters, and its inverse kernel maps back; both are concrete matrix kernels.
     *
     * \param[in] parameters Euler angles, translation and center of the transform.
     * \param[in] startOffset Offset the transform starts from, e.g. the one that moves the center of the
     *            moving data onto the center of the target data.
     * \param[in] centerSpace Target: parameters.m_Center lies in the target space of the start offset and
     *            is moved into moving space by subtracting the start offset.
     * \param[in] baseRegistration Optional registration the result builds on: the result is the base
     *            followed by the transform, so the transform acts in the base's target space.
     * \return The registration.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT RegistrationType::Pointer GenerateRigidRegistration(
      const RigidTransformParameters& parameters,
      const Vector3D& startOffset = Vector3D(0.0),
      RigidTransformCenterSpace centerSpace = RigidTransformCenterSpace::Moving,
      const RegistrationType* baseRegistration = nullptr);

    /**
     * \brief Decomposes a kernel into matrix and offset, and into the parameters of a rigid
     *        transform if the matrix is a rotation.
     *
     * Never generates a lazy kernel: one that has not been generated yet does not decompose.
     *
     * \return The decomposition, or nothing if the kernel does not decompose into matrix and offset.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::optional<MatrixKernelDecomposition> DecomposeMatrixKernel(
      const KernelBaseType& kernel);
  }
}

#endif
