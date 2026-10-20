/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRegistrationKernelHelper_h
#define mitkRegistrationKernelHelper_h

#include <mitkGeometry3D.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkRigidRegistrationHelper.h>

#include <mapRegistrationKernelBase.h>

#include <optional>
#include <string>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /** \brief How a registration kernel maps. */
  enum class RegistrationKernelModel
  {
    Matrix, /**< \brief By a matrix and an offset. */
    Field   /**< \brief By anything else, e.g. a displacement field. */
  };

  /** \brief What can be told about a registration kernel without generating it. */
  struct MITKMATCHPOINTREGISTRATION_EXPORT RegistrationKernelFacts
  {
    MAPRegistrationWrapper::KernelStatus m_Status = MAPRegistrationWrapper::KernelStatus::Missing;

    /** \brief The model; absent for a missing kernel and for a lazy kernel, whose model is known only once generated. */
    std::optional<RegistrationKernelModel> m_Model;

    /** \brief MatchPoint's name of the model, the class name of the kernel's transform; absent where m_Model is. */
    std::optional<std::string> m_ModelName;

    /** \brief Matrix and offset, and the rigid parameters if the matrix is a rotation; only for the matrix model. */
    std::optional<MatrixKernelDecomposition> m_Decomposition;

    /** \brief The grid of a displacement field kernel; nullptr for other kernels and where it is not known yet. */
    Geometry3D::Pointer m_Field;

    /** \brief The region a limited kernel is defined in; nullptr if the kernel is unlimited. */
    Geometry3D::Pointer m_LimitedTo;
  };

  /**
   * \brief Tells the status and the facts of registration kernels, without ever generating a lazy kernel.
   *
   * A kernel is missing if it is a null kernel, lazy if it is generated on first use and that has
   * not happened yet, and available otherwise. MatchPoint creates lazy kernels when it inverts a
   * kernel that has no analytic inverse (DefaultKernelInverter), when it combines kernels that do
   * not combine into a matrix (LazyFieldKernelCombinator), and when it loads a field kernel from a
   * file lazily.
   */
  namespace RegistrationKernelHelper
  {
    using KernelBaseType = ::map::core::RegistrationKernelBase<3, 3>;

    /** \brief The status of a kernel. */
    MITKMATCHPOINTREGISTRATION_EXPORT MAPRegistrationWrapper::KernelStatus GetKernelStatus(const KernelBaseType& kernel);

    /** \brief The facts about a kernel. */
    MITKMATCHPOINTREGISTRATION_EXPORT RegistrationKernelFacts GetKernelFacts(const KernelBaseType& kernel);

    /** \brief The region a limited kernel is defined in; nullptr if the kernel is unlimited. */
    MITKMATCHPOINTREGISTRATION_EXPORT Geometry3D::Pointer GetLimitedRepresentation(const KernelBaseType& kernel);
  }
}

#endif
