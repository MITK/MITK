/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRigidRegistrationHelper_h
#define mitkRigidRegistrationHelper_h

#include <mitkExceptionMacro.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkPoint.h>
#include <mitkVector.h>

#include <mapRegistration.h>
#include <mapRegistrationKernelBase.h>

#include <itkMatrix.h>

#include <optional>
#include <string>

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
     * \brief The center of the kernel's ITK transform where it has one, else the world origin.
     *
     * It does not change how the kernel maps; it is the center of rotation of m_Rigid.
     */
    Point3D m_Center = Point3D(0.0);
    /**
     * \brief Euler angles, translation and center of the kernel, if the matrix is orthonormal
     *        with determinant +1.
     *
     * The center is m_Center; the translation follows from it as t = offset - c + R c. For a
     * matrix that is a rotation only within RigidityTolerance, R is m_Matrix, not the rotation of
     * the angles: GenerateRigidRegistration() with these parameters maps m_Center exactly as the
     * kernel does, and another point p within about RigidityTolerance |p - c|.
     */
    std::optional<RigidTransformParameters> m_Rigid;
  };

  /** \brief How a rigid transform changes; what is not set stays as it is. */
  struct MITKMATCHPOINTREGISTRATION_EXPORT RigidTransformChange
  {
    /** \brief New rotation angles around the x, y and z axis in degrees. */
    std::optional<Vector3D> m_RotationDeg;
    /** \brief New translation in mm. */
    std::optional<Vector3D> m_Translation;
    /** \brief New center of rotation, in the space m_CenterSpace names. */
    std::optional<Point3D> m_Center;
    RigidTransformCenterSpace m_CenterSpace = RigidTransformCenterSpace::Moving;
  };

  /**
   * \brief Thrown for a transform whose matrix or offset, or whose inverse's matrix or offset, has a
   *        value that is not finite, so that it cannot be stored as registration kernels.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT NonFiniteTransformException : public Exception
  {
  public:
    mitkExceptionClassMacro(NonFiniteTransformException, Exception);
  };

  /** \brief Thrown for a transform whose matrix cannot be inverted: its determinant is 0. */
  class MITKMATCHPOINTREGISTRATION_EXPORT SingularTransformException : public Exception
  {
  public:
    mitkExceptionClassMacro(SingularTransformException, Exception);
  };

  /**
   * \brief Creates rigid and matrix registrations from parameters, decomposes matrix kernels into
   *        them, and replaces the transform of a registration in place.
   */
  namespace RigidRegistrationHelper
  {
    using RegistrationType = ::map::core::Registration<3, 3>;
    using KernelBaseType = ::map::core::RegistrationKernelBase<3, 3>;
    using MatrixType = MatrixKernelDecomposition::MatrixType;

    /** \brief Tolerance of the rigidity check of a matrix M, element-wise on M M^T - I and on det(M) - 1. */
    constexpr double RigidityTolerance = 1e-6;

    /** \brief Whether the matrix is a rotation: orthonormal with determinant +1, within RigidityTolerance. */
    MITKMATCHPOINTREGISTRATION_EXPORT bool IsRigid(const MatrixType& matrix);

    /**
     * \brief Creates a rigid registration.
     *
     * Without a base registration, its direct kernel maps a point p to R (p - c) + c + startOffset + t,
     * with R, c and t from parameters, and its inverse kernel maps back; both are concrete matrix kernels.
     *
     * \param[in] parameters Euler angles, translation and center of the transform.
     * \param[in] startOffset Offset the transform starts from, e.g. the one that moves the center of the
     *            moving data onto the center of the target data.
     * \param[in] centerSpace Target: parameters.m_Center lies in the target space of the start offset and
     *            is moved into moving space by subtracting the start offset.
     * \param[in] baseRegistration Optional registration the result builds on: the result is the base
     *            followed by the transform, so the transform acts in the base's target space, where
     *            its center lies. Where the result's direct kernel is a matrix and an offset, the
     *            center DecomposeMatrixKernel() reports for it is the point of moving space that the
     *            base maps onto that center, so that turning around the reported center turns
     *            around the same point.
     * \return The registration.
     * \throw NonFiniteTransformException if the transform or its inverse has a value that is not
     *        finite, e.g. an offset that overflows for finite but huge parameters; with a base
     *        registration also if the combination does where it is a matrix and an offset (a
     *        combination with a deformable base is not checked).
     * \throw SingularTransformException if the base's direct kernel is a matrix that cannot be
     *        inverted.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT RegistrationType::Pointer GenerateRigidRegistration(
      const RigidTransformParameters& parameters,
      const Vector3D& startOffset = Vector3D(0.0),
      RigidTransformCenterSpace centerSpace = RigidTransformCenterSpace::Moving,
      const RegistrationType* baseRegistration = nullptr);

    /**
     * \brief Where a base registration places a point of its moving space: the point mapped by
     *        its direct kernel.
     *
     * A transform that GenerateRigidRegistration() builds on a base acts in the base's target
     * space, so a center of rotation meant as a point of the moving data has to be placed there
     * first; rotating around the unplaced point would also shift the data.
     *
     * Never generates a lazy kernel.
     *
     * \return The placed point, or nothing if the direct kernel is missing, lazy and not generated
     *         yet, or reports that it cannot map the point.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::optional<Point3D> MapThroughBase(const Point3D& point,
                                                                            const RegistrationType& baseRegistration);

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

    /**
     * \brief Changes the parameters of a rigid transform.
     *
     * A new center comes first and keeps the mapping: the translation follows it, so that the
     * transform maps every point as before. Then a new rotation or translation replaces the
     * current one. So a new center with a new rotation and without translation rotates around
     * the new center, which stays where the transform mapped it. A change that repeats the
     * current values changes nothing, and applying a change twice gives what applying it once
     * gives.
     *
     * \param[in] current The transform as it is.
     * \param[in] change What changes. A center in target space is moved into moving space by
     *            the current transform.
     * \return The changed transform.
     * \throw mitk::Exception if a center in target space comes with a translation: the center is
     *        moved into moving space by the translation the change replaces, so that applying the
     *        change again would move it.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT RigidTransformParameters ChangeRigidTransform(
      const RigidTransformParameters& current, const RigidTransformChange& change);

    /**
     * \brief Creates a registration from a matrix and an offset.
     *
     * Without a base registration, its direct kernel maps a point p to matrix p + offset, and its
     * inverse kernel maps back; both are concrete matrix kernels. A rigid matrix (IsRigid()) is replaced by the rotation of
     * its Euler angles, so that the parameters DecomposeMatrixKernel() reports give exactly this
     * registration again.
     *
     * \param[in] matrix The matrix of the direct transform.
     * \param[in] offset The offset of the direct transform.
     * \param[in] center Center of the kernels' transform in moving space, also with a base
     *            registration. It does not change the mapping; it is the center
     *            DecomposeMatrixKernel() reports for the direct kernel and rotates around.
     * \param[in] baseRegistration Optional registration the result builds on: the result is the base
     *            followed by the transform, so the transform acts in the base's target space.
     * \return The registration.
     * \throw NonFiniteTransformException if the transform or its inverse has a value that is not
     *        finite, e.g. the inverse of a matrix with a determinant close to 0; with a base
     *        registration also if the combination does where it is a matrix and an offset (a
     *        combination with a deformable base is not checked).
     * \throw SingularTransformException if the matrix cannot be inverted.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT RegistrationType::Pointer GenerateMatrixRegistration(
      const MatrixType& matrix,
      const Vector3D& offset,
      const Point3D& center,
      const RegistrationType* baseRegistration = nullptr);

    /**
     * \brief The direct transform of a registration whose transform ReplaceTransform() can
     *        replace: its direct kernel decomposes into matrix and offset, and its inverse kernel,
     *        where it is available, does too. A missing or not yet generated inverse is accepted.
     *
     * Never generates a lazy kernel.
     *
     * \return The decomposition of the direct kernel, or nothing for other registrations.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT std::optional<MatrixKernelDecomposition> GetReplaceableTransform(
      const RegistrationType& registration);

    /**
     * \brief Replaces the transform of a registration in place by a rigid transform.
     *
     * Both kernels become concrete matrix kernels: the direct one maps a point p to
     * R (p - c) + c + t, the inverse one maps back. The registration keeps its UID and its other
     * tags, so that relations to it hold. Its algorithm, Prop_RegAlgUsed and MatchPoint's
     * AlgorithmUID tag, becomes algorithmUID; the parameter values it stores of the former
     * algorithm are removed. The kernels are replaced through MAPRegistrationWrapper::ReplaceKernels(),
     * which refuses while running work holds a use guard and never waits for it. The transform is
     * checked first, so a singular or non-finite one is refused also then. Call in the thread that
     * renders the registration.
     *
     * \param[in,out] registration The registration to change.
     * \param[in] parameters The new direct transform.
     * \param[in] algorithmUID What produced the new transform.
     * \throw RegistrationInUseException if running work reads the kernels (MAPRegistrationWrapper::AcquireUse()).
     * \throw NonFiniteTransformException if the transform or its inverse has a value that is not
     *        finite; the registration stays as it was.
     * \throw mitk::Exception if the wrapper holds no 3D registration.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT void ReplaceTransform(MAPRegistrationWrapper& registration,
                                                            const RigidTransformParameters& parameters,
                                                            const std::string& algorithmUID);

    /**
     * \brief Replaces the transform of a registration in place by a matrix and an offset.
     *
     * As the other overload, with the kernels GenerateMatrixRegistration() makes of matrix,
     * offset and center.
     *
     * \throw RegistrationInUseException if running work reads the kernels (MAPRegistrationWrapper::AcquireUse()).
     * \throw NonFiniteTransformException as GenerateMatrixRegistration(); the registration is not changed then.
     * \throw SingularTransformException as GenerateMatrixRegistration(); the registration is not changed then.
     * \throw mitk::Exception if the wrapper holds no 3D registration.
     */
    MITKMATCHPOINTREGISTRATION_EXPORT void ReplaceTransform(MAPRegistrationWrapper& registration,
                                                            const MatrixType& matrix,
                                                            const Vector3D& offset,
                                                            const Point3D& center,
                                                            const std::string& algorithmUID);
  }
}

#endif
