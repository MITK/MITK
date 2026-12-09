/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMAPAlgorithmLoader_h
#define mitkMAPAlgorithmLoader_h

#include <mapDeploymentDLLHandle.h>
#include <mapRegistrationAlgorithmBase.h>

#include <string>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief A registration algorithm and the deployment library it comes from.
   *
   * The code of the algorithm lives in the library, so the library has to stay open for as
   * long as the algorithm is in use.
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT LoadedMAPAlgorithm
  {
    ::map::deployment::DLLHandle::Pointer m_Library;
    ::map::algorithm::RegistrationAlgorithmBase::Pointer m_Algorithm;
  };

  /**
   * \brief Creates a new instance of the registration algorithm of a deployment library.
   *
   * \param libraryPath File of the deployment library.
   * \param openLibrary Handle of this library if the caller holds it open already. Without
   *        it the library is opened.
   * \return The algorithm, never null, and the handle of its library.
   * \throws mitk::Exception if the library cannot be opened, e.g. because the file is gone or
   *         is no deployment library, or if it gives no algorithm.
   */
  MITKMATCHPOINTREGISTRATION_EXPORT LoadedMAPAlgorithm LoadMAPAlgorithm(const std::string& libraryPath,
    ::map::deployment::DLLHandle* openLibrary = nullptr);
}

#endif
